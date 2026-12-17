#include "semantic.hpp"
#include "ir.hpp"
#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <sstream>
namespace less {
namespace {
bool isSlice(const Type &type) {
    return std::find(type.arrays.begin(), type.arrays.end(), "..") != type.arrays.end();
}
bool isView(const Type &type) {
    return type.reference || isSlice(type);
}
struct IRContext {
    Analysis &analysis;
    std::map<const Expr *, std::string> symbols;
    std::map<const Decl *, Type> declarations;
    std::set<const Decl *> locals;
    std::map<std::string, D> types;
    explicit IRContext(Analysis &a) : analysis(a) {
        for (const auto &entry : a.expressions)
            symbols.emplace(entry.expression.get(), entry.target);
        for (const auto &entry : a.symbols) {
            declarations.emplace(entry.declaration.get(), entry.type);
            if (!entry.parent.empty() && !entry.declaration->has("static"))
                locals.insert(entry.declaration.get());
            if (entry.declaration->kind == Decl::Class)
                types.emplace(entry.declaration->name, entry.declaration);
        }
    }
};
class FunctionIR {
    const IRContext &context;
    Analysis &analysis;
    D function;
    std::vector<IRBlock> blocks{1};
    int current = 0, nextValue = 0;
    bool hasCleanupOrExceptionEdges = false;
    std::vector<std::pair<int, int>> loops;
    std::vector<std::pair<std::string, int>> handlers;
    int propagate = -1;
    int block() {
        blocks.emplace_back();
        return static_cast<int>(blocks.size() - 1);
    }
    void edge(std::string op, std::vector<int> targets, int operand = -1) {
        blocks[current].terminator = std::move(op);
        blocks[current].successors = std::move(targets);
        blocks[current].operand = operand;
    }
    void jump(int target) {
        if (blocks[current].terminator.empty())
            edge("jump", {target});
    }
    int errorTarget(const ErrorEffect &error) {
        for (auto it = handlers.rbegin(); it != handlers.rend(); ++it)
            if (it->first == error.key)
                return it->second;
        if (propagate < 0) {
            propagate = block();
            blocks[propagate].terminator = "error.propagate";
        }
        return propagate;
    }
    void errorEdge(std::string operation, int operand, const std::vector<ErrorEffect> &errors,
                   int success = -1) {
        hasCleanupOrExceptionEdges = true;
        std::vector<int> targets;
        if (success >= 0)
            targets.push_back(success);
        for (const auto &error : errors) {
            targets.push_back(errorTarget(error));
            blocks[current].errors.push_back(error.display);
        }
        edge(std::move(operation), std::move(targets), operand);
    }
    bool owns(Type t) const {
        auto i = context.types.find(t.name);
        return !t.reference && !t.pointer && t.arrays.empty() &&
               ((i != context.types.end() && i->second->kind == Decl::Class) || t.name == "Task");
    }
    std::string symbol(E e) const {
        auto i = context.symbols.find(e.get());
        return i == context.symbols.end() ? "" : i->second;
    }
    const Type &declaredType(const Decl *declaration) const {
        auto found = context.declarations.find(declaration);
        return found == context.declarations.end() ? declaration->type : found->second;
    }
    void bindView(const Decl *destination, E source) {
        if (isView(function->type) && source)
            blocks[current].borrows.push_back({destination, source, source->loc});
    }
    int value(E e, bool move = false) {
        if (!e)
            return -1;
        const auto scalarLocal = [&](E node) {
            const auto &type = node->checkedType;
            return node->kind == Expr::Name && node->resolved && context.locals.contains(node->resolved.get()) &&
                   (type.name == "int" || type.name == "i32") && !type.reference && numericType(type);
        };
        if (e->kind == Expr::Unary && !e->resolved && (e->text == "++" || e->text == "--") &&
            scalarLocal(e->children.front())) {
            auto target = e->children.front();
            const auto previous = value(target);
            const auto one = nextValue++;
            const auto updated = nextValue++;
            blocks[current].code.push_back({"literal", "1", "int", {}, e->loc, one});
            blocks[current].code.push_back({e->text == "++" ? "eval +" : "eval -", "", "int",
                                            {previous, one}, e->loc, updated});
            blocks[current].code.push_back({"write", symbol(target), "int", {updated}, e->loc});
            return e->flag ? previous : updated;
        }
        static const std::set<std::string> arithmeticAssignments{
            "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^^=", "<<=", ">>=", "^="};
        if (e->kind == Expr::Binary && !e->resolved && arithmeticAssignments.contains(e->text) &&
            scalarLocal(e->children.front()) && numericType(e->children[1]->checkedType) &&
            (e->children[1]->checkedType.name == "int" || e->children[1]->checkedType.name == "i32")) {
            auto target = e->children.front();
            const auto old = value(target);
            const auto operand = value(e->children[1]);
            const auto updated = nextValue++;
            blocks[current].code.push_back({"eval " + e->text.substr(0, e->text.size() - 1), "", "int",
                                            {old, operand}, e->loc, updated});
            blocks[current].code.push_back({"write", symbol(target), "int", {updated}, e->loc});
            return updated;
        }
        if (e->kind == Expr::Conditional ||
            (e->kind == Expr::Binary && (e->text == "&&" || e->text == "||" || e->text == "??"))) {
            int condition = value(e->children[0]);
            int yes = block(), no = block(), join = block();
            const bool coalesce = e->text == "??";
            const auto mergedType = typeName(e->checkedType);
            const auto coerce = [&](int operand) {
                if (coalesce)
                    return operand;
                int converted = nextValue++;
                blocks[current].code.push_back({"convert", "", mergedType, {operand}, e->loc, converted});
                return converted;
            };
            edge(coalesce ? "branch.present" : "branch", {yes, no}, condition);
            current = yes;
            int a = e->kind == Expr::Conditional ? value(e->children[1], move)
                    : e->text == "&&"            ? value(e->children[1], move)
                                                 : condition;
            a = coerce(a);
            int fromYes = current;
            jump(join);
            current = no;
            int b = e->kind == Expr::Conditional ? value(e->children[2], move)
                    : e->text == "&&"            ? condition
                                                 : value(e->children[1], move);
            b = coerce(b);
            int fromNo = current;
            jump(join);
            current = join;
            int id = nextValue++;
            blocks[current].code.push_back({"phi", "", mergedType, {a, b}, e->loc, id, {fromYes, fromNo}});
            return id;
        }
        if (e->kind == Expr::Binary && e->text == "=" &&
            !(e->resolved && e->resolved->kind == Decl::Operator)) {
            int rhs = value(e->children[1], owns(e->children[0]->checkedType));
            auto left = e->children[0];
            if (left->kind == Expr::Name) {
                blocks[current].code.push_back({"write", symbol(left), typeName(e->checkedType), {rhs}, e->loc});
                if (left->resolved) {
                    const auto &target = declaredType(left->resolved.get());
                    if ((!target.reference && isSlice(target)) || (target.reference && target.nullable))
                        bindView(left->resolved.get(), e->children[1]);
                }
            } else
                value(left);
            return rhs;
        }
        std::vector<int> args;
        if (e->kind == Expr::Call) {
            auto f = e->resolved;
            // A callee is represented by its resolved symbol, not a runtime variable read.
            if (f && f->kind == Decl::Operator)
                args.push_back(value(e->children[0]));
            else if (e->children[0]->kind == Expr::Member &&
                (!f || !f->owner.empty() || e->resolvedExtension))
                args.push_back(value(e->children[0]->children[0]));
            for (std::size_t i = 1; i < e->children.size(); ++i) {
                auto offset = e->resolvedExtension ? 1u : 0u;
                auto p = f && i - 1 + offset < f->params.size() ? f->params[i - 1 + offset] : D{};
                args.push_back(value(e->children[i], p && !p->has("new") && owns(p->type)));
            }
        } else
            for (auto child : e->children)
                args.push_back(value(child, e->owningUpcast || (e->kind == Expr::Unary && e->text == "await")));
        std::string op = e->kind == Expr::Name      ? "read"
                         : e->kind == Expr::Call    ? "call"
                         : e->kind == Expr::Literal ? "literal"
                                                    : "eval " + e->text;
        if (e->kind == Expr::Unary && e->text == "await")
            op = "await";
        int id = nextValue++;
        blocks[current].code.push_back({op,
                                        e->kind == Expr::Name ? symbol(e)
                                        : e->resolved         ? analysis.symbolId(e->resolved)
                                                              : e->text,
                                        typeName(e->checkedType), args, e->loc, id});
        if (move && e->kind == Expr::Name && owns(e->checkedType))
            blocks[current].code.push_back({"move", symbol(e), typeName(e->checkedType), {id}, e->loc});
        if (!e->errorEffects.empty()) {
            const int next = block();
            errorEdge("invoke", id, e->errorEffects, next);
            current = next;
        }
        return id;
    }
    void statement(S s) {
        if (!s)
            return;
        if (!blocks[current].terminator.empty())
            current = block();
        switch (s->kind) {
        case Statement::Block: {
            const auto outer = handlers.size();
            for (auto c : s->children)
                statement(c);
            handlers.resize(outer);
            break;
        }
        case Statement::Variable: {
            auto d = s->declaration;
            const auto &t = declaredType(d.get());
            int init = value(d->initializer, owns(t));
            for (auto a : d->constructorArgs) {
                auto argument = value(a);
                if (d->constructorArgs.size() == 1 && (t.name == "int" || t.name == "i32" || t.name == "bool"))
                    init = argument;
            }
            blocks[current].code.push_back({"write", analysis.symbolId(d), typeName(t), {init}, s->loc});
            if (isView(t))
                bindView(d.get(), d->initializer);
            break;
        }
        case Statement::Return: {
            int result = -1;
            for (auto e : s->expressions) {
                result = value(e, owns(function->has("async") ? function->type.args[0] : function->type));
                bindView(nullptr, e);
            }
            edge("return", {}, result);
            break;
        }
        case Statement::Throw: {
            const auto thrown = value(s->expressions[0]);
            errorEdge("throw", thrown, {s->errorEffect});
            break;
        }
        case Statement::If: {
            int condition = value(s->expressions[0]), yes = block(), no = block(), join = block();
            edge("branch", {yes, no}, condition);
            current = yes;
            statement(s->children[0]);
            jump(join);
            current = no;
            if (s->children.size() > 1)
                statement(s->children[1]);
            jump(join);
            current = join;
            break;
        }
        case Statement::While:
        case Statement::For:
        case Statement::ForEach: {
            if (s->kind == Statement::For)
                statement(s->children[0]);
            if (s->kind == Statement::ForEach)
                value(s->expressions[0]);
            int header = block(), body = block(), step = block(), exit = block();
            jump(header);
            current = header;
            int condition = s->kind == Statement::ForEach || s->expressions.empty() ? -1
                                                                                  : value(s->expressions[0]);
            edge(s->kind == Statement::ForEach ? "loop.iterator" : "loop", {body, exit}, condition);
            loops.push_back({exit, step});
            current = body;
            statement(s->children[s->kind == Statement::For ? 1 : 0]);
            jump(step);
            current = step;
            if (s->kind == Statement::For && s->expressions.size() > 1)
                value(s->expressions[1]);
            jump(header);
            loops.pop_back();
            current = exit;
            break;
        }
        case Statement::Break:
        case Statement::Continue:
            if (!loops.empty())
                edge("jump", {s->kind == Statement::Break ? loops.back().first : loops.back().second});
            break;
        case Statement::Defer:
            hasCleanupOrExceptionEdges = true;
            blocks[current].code.push_back({"defer.register", "", "void", {}, s->loc});
            break;
        case Statement::Catch: {
            hasCleanupOrExceptionEdges = true;
            const int handler = block(), resume = current;
            blocks[current].code.push_back({"catch.register", "", s->errorEffect.display, {}, s->loc});
            current = handler;
            statement(s->children[0]);
            current = resume;
            handlers.emplace_back(s->errorEffect.key, handler);
            break;
        }
        case Statement::Try: {
            hasCleanupOrExceptionEdges = true;
            const auto outer = handlers.size();
            std::vector<int> paths;
            for (std::size_t i = 1; i < s->children.size(); ++i)
                paths.push_back(block());
            const int join = block();
            for (std::size_t i = paths.size(); i > 0; --i)
                handlers.emplace_back(s->children[i]->errorEffect.key, paths[i - 1]);
            statement(s->children[0]);
            jump(join);
            handlers.resize(outer);
            for (std::size_t i = 0; i < paths.size(); ++i) {
                current = paths[i];
                statement(s->children[i + 1]->children[0]);
                jump(join);
            }
            current = join;
            break;
        }
        case Statement::Switch: {
            for (auto e : s->expressions)
                value(e);
            int dispatch = current, join = block();
            std::vector<int> arms;
            bool fallback = false;
            const auto outer = handlers.size();
            for (auto arm : s->children) {
                int b = block();
                arms.push_back(b);
                current = b;
                for (auto e : arm->expressions)
                    value(e);
                for (auto c : arm->children)
                    statement(c);
                handlers.resize(outer);
                jump(join);
                fallback |= arm->flag;
            }
            if (!fallback)
                arms.push_back(join);
            current = dispatch;
            edge("switch", arms);
            current = join;
            break;
        }
        default:
            for (auto e : s->expressions)
                value(e);
            for (auto c : s->children)
                statement(c);
            break;
        }
    }

  public:
    FunctionIR(const IRContext &c, D f) : context(c), analysis(c.analysis), function(f) {
        statement(f->body);
    }
    const std::vector<IRBlock> &controlFlow() const { return blocks; }
    void validate() {
        using Set = std::set<std::string>;
        std::vector<Set> incoming(blocks.size()), outgoing(blocks.size());
        std::vector<bool> reachable(blocks.size());
        reachable[0] = true;
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t b = 0; b < blocks.size(); ++b)
                if (reachable[b]) {
                    auto state = incoming[b];
                    for (auto &i : blocks[b].code) {
                        if (i.op == "move")
                            state.insert(i.target);
                        if (i.op == "write")
                            state.erase(i.target);
                    }
                    if (state != outgoing[b]) {
                        outgoing[b] = state;
                        changed = true;
                    }
                    for (auto to : blocks[b].successors) {
                        auto before = incoming[to].size();
                        incoming[to].insert(state.begin(), state.end());
                        if (!reachable[to]) {
                            reachable[to] = true;
                            changed = true;
                        }
                        changed |= before != incoming[to].size();
                    }
                }
        }
        for (std::size_t b = 0; b < blocks.size(); ++b)
            if (reachable[b]) {
                auto state = incoming[b];
                for (auto &i : blocks[b].code) {
                    if (i.op == "read" && !i.target.empty() && state.contains(i.target))
                        analysis.error(i.loc,
                                       "a moved value may reach this expression; check branches and outer "
                                       "owner moves in loops",
                                       "S_MOVE");
                    if (i.op == "move")
                        state.insert(i.target);
                    if (i.op == "write")
                        state.erase(i.target);
                }
            }
    }
    using Origins = std::set<int>;
    struct BorrowSummary {
        Origins sources;
        std::vector<Location> escapingReturns;
        std::vector<E> provenReturns;
    };
    BorrowSummary summarize() const {
        using State = std::map<const Decl *, Origins>;
        constexpr int receiver = -1, localStorage = -2;
        std::map<const Decl *, int> parameters;
        for (std::size_t i = 0; i < function->params.size(); ++i)
            parameters.emplace(function->params[i].get(), static_cast<int>(i));

        const auto origins = [&](auto &&self, E expression, const State &state) -> Origins {
            if (!expression)
                return {};
            if (expression->kind == Expr::Literal && expression->text == "null")
                return {};
            if (expression->kind == Expr::Name) {
                if (expression->text == "this")
                    return {receiver};
                auto declaration = expression->resolved.get();
                if (!declaration)
                    return {};
                if (auto found = state.find(declaration); found != state.end())
                    return found->second;
                if (!declaration->owner.empty() && declaration->kind == Decl::Variable && !declaration->has("static"))
                    return {receiver};
                if (auto param = parameters.find(declaration); param != parameters.end())
                    return {isView(declaredType(declaration)) ? param->second : localStorage};
                return context.locals.contains(declaration) ? Origins{localStorage} : Origins{};
            }
            if (expression->kind == Expr::Conditional) {
                auto result = self(self, expression->children[1], state);
                auto alternative = self(self, expression->children[2], state);
                result.insert(alternative.begin(), alternative.end());
                return result;
            }
            if (expression->kind == Expr::Binary && expression->text == "??") {
                auto result = self(self, expression->children[0], state);
                auto other = self(self, expression->children[1], state);
                result.insert(other.begin(), other.end());
                return result;
            }
            if (expression->kind == Expr::Call ||
                (expression->resolved && expression->resolved->kind == Decl::Operator)) {
                // Raw pointer lifetimes belong to the caller's unsafe contract.
                if (expression->checkedType.pointer)
                    return {};
                auto callee = borrowDeclaration(expression->resolved);
                if (!isView(expression->checkedType))
                    return {localStorage};
                Origins result;
                if (callee) {
                    if (callee->has("__returns_this"))
                        return self(self, borrowArgument(expression, receiver), state);
                    for (int index : callee->borrowedParameters) {
                        auto argument = borrowArgument(expression, index);
                        auto source = index == localStorage ? Origins{localStorage} :
                                      index == receiver && !argument && !callee->has("static")
                                          ? Origins{receiver}
                                          : self(self, argument, state);
                        result.insert(source.begin(), source.end());
                    }
                } else if (expression->kind == Expr::Call &&
                           expression->children[0]->kind == Expr::Member) {
                    return self(self, expression->children[0]->children[0], state);
                }
                return result;
            }
            if (expression->kind == Expr::Member || expression->kind == Expr::Index ||
                expression->kind == Expr::Slice || expression->kind == Expr::Unary ||
                expression->kind == Expr::Cast)
                return self(self, expression->children[0], state);
            return {localStorage};
        };

        // Each block receives the union of all reaching origins. A write replaces
        // the previous binding on that path. Loops revisit blocks until stable.
        std::vector<State> incoming(blocks.size());
        std::vector<bool> reached(blocks.size(), false), scheduled(blocks.size(), false);
        std::deque<int> work{0};
        reached[0] = scheduled[0] = true;
        while (!work.empty()) {
            const auto block = work.front();
            work.pop_front();
            scheduled[block] = false;
            auto state = incoming[block];
            for (const auto &event : blocks[block].borrows)
                if (event.destination)
                    state[event.destination] = origins(origins, event.source, state);
            for (int successor : blocks[block].successors) {
                bool changed = !reached[successor];
                reached[successor] = true;
                for (const auto &[declaration, values] : state) {
                    auto [entry, inserted] = incoming[successor].try_emplace(declaration);
                    auto previous = entry->second.size();
                    entry->second.insert(values.begin(), values.end());
                    changed |= inserted || previous != entry->second.size();
                }
                if (changed && !scheduled[successor]) {
                    scheduled[successor] = true;
                    work.push_back(successor);
                }
            }
        }

        BorrowSummary summary;
        for (std::size_t block = 0; block < blocks.size(); ++block) {
            if (!reached[block])
                continue;
            auto state = incoming[block];
            for (const auto &event : blocks[block].borrows) {
                auto source = origins(origins, event.source, state);
                if (event.destination)
                    state[event.destination] = std::move(source);
                else {
                    if (source.contains(localStorage))
                        summary.escapingReturns.push_back(event.loc);
                    else if (!source.empty() && !hasCleanupOrExceptionEdges)
                        summary.provenReturns.push_back(event.source);
                    summary.sources.insert(source.begin(), source.end());
                }
            }
        }
        return summary;
    }
    void print(std::ostream &out) {
        out << "fn " << analysis.symbolId(function) << " -> " << typeName(function->type) << " {\n";
        for (std::size_t b = 0; b < blocks.size(); ++b) {
            out << "  bb" << b << ":\n";
            for (auto &i : blocks[b].code) {
                out << "    ";
                if (i.result >= 0)
                    out << "%" << i.result << " = ";
                out << i.op << " " << i.target << " : " << i.type;
                for (std::size_t n = 0; n < i.operands.size(); ++n)
                    if (i.operands[n] >= 0) {
                        out << " %" << i.operands[n];
                        if (i.op == "phi")
                            out << " from bb" << i.predecessors[n];
                    }
                out << "\n";
            }
            out << "    " << (blocks[b].terminator.empty() ? "fallthrough" : blocks[b].terminator);
            if (blocks[b].operand >= 0)
                out << " %" << blocks[b].operand;
            const auto &successors = blocks[b].successors;
            const auto &errors = blocks[b].errors;
            const auto firstError = successors.size() - errors.size();
            for (std::size_t i = 0; i < successors.size(); ++i) {
                out << " bb" << successors[i];
                if (i >= firstError)
                    out << " [" << errors[i - firstError] << "]";
            }
            out << "\n";
        }
        out << "}\n";
    }
};
} // namespace

D borrowDeclaration(D declaration) {
    while (declaration && declaration->origin &&
           (!declaration->has("__extension") || declaration->origin->has("__extension")))
        declaration = declaration->origin;
    return declaration;
}

E borrowArgument(const E &call, int parameter) {
    if (parameter == -1 || (call->resolvedExtension && parameter == 0)) {
        const auto &callee = call->children[0];
        if (call->resolved && call->resolved->kind == Decl::Operator)
            return callee;
        return callee->kind == Expr::Member ? callee->children[0] : E{};
    }
    if (parameter < 0)
        return {};
    const auto index = static_cast<std::size_t>(parameter) + (call->resolvedExtension ? 0 : 1);
    if (index < call->children.size())
        return call->children[index];
    if (call->resolved && static_cast<std::size_t>(parameter) < call->resolved->params.size())
        return call->resolved->params[parameter]->initializer;
    return {};
}

static void summarizeBorrows(Analysis &analysis, const IRContext &context) {
    std::vector<std::pair<D, std::unique_ptr<FunctionIR>>> functions;
    const auto collect = [&](auto &&self, D declaration) -> void {
        if ((declaration->kind == Decl::Function || declaration->kind == Decl::Operator) &&
            isView(declaration->type)) {
            if (declaration->body)
                functions.emplace_back(declaration, std::make_unique<FunctionIR>(context, declaration));
            else if (!declaration->owner.empty())
                declaration->borrowedParameters = {-1};
            else
                for (std::size_t i = 0; i < declaration->params.size(); ++i)
                    if (isView(declaration->params[i]->type))
                        declaration->borrowedParameters.push_back(static_cast<int>(i));
        }
        for (auto member : declaration->members)
            self(self, member);
    };
    for (auto &module : *analysis.modules)
        for (auto declaration : module.declarations)
            collect(collect, declaration);

    bool changed;
    do {
        changed = false;
        for (const auto &[declaration, ir] : functions) {
            auto summary = ir->summarize();
            std::vector<int> sources(summary.sources.begin(), summary.sources.end());
            if (sources != declaration->borrowedParameters) {
                declaration->borrowedParameters = std::move(sources);
                changed = true;
            }
        }
    } while (changed);
    for (const auto &[declaration, ir] : functions) {
        auto summary = ir->summarize();
        for (auto expression : summary.provenReturns)
            expression->checkedReturnProvenance = true;
        for (auto location : summary.escapingReturns)
            analysis.error(location,
                "reference or slice to local storage or a temporary object cannot escape this function",
                "S_LIFETIME");
    }
}

std::string typedIR(Analysis &analysis, bool serialize) {
    const IRContext context(analysis);
    summarizeBorrows(analysis, context);
    std::ostringstream out;
    if (serialize)
        out << "less.ir 1\n";
    std::function<void(D)> walk = [&](D d) {
        if (d->body && (d->kind == Decl::Function || d->kind == Decl::Operator ||
                        d->kind == Decl::Constructor || d->kind == Decl::Destructor)) {
            FunctionIR ir(context, d);
            ir.validate();
            if (serialize)
                ir.print(out);
        }
        for (auto m : d->members)
            walk(m);
    };
    if (analysis.modules)
        for (auto &m : *analysis.modules)
            for (auto d : m.declarations)
                walk(d);
    return out.str();
}
static bool emitLLVMReduction(std::ostream &out, const LLVMFunction &function) {
    auto d = function.declaration;
    const auto i32 = [](const Type &type) {
        return (type.name == "int" || type.name == "i32") && numericType(type) && !type.reference;
    };
    if (!i32(d->type) || d->params.size() != 1 || !i32(d->params.front()->type) ||
        d->body->kind != Statement::Block || d->body->children.size() != 3)
        return false;
    const auto &body = d->body->children;
    const auto local = [&](S statement) -> D {
        return statement->kind == Statement::Variable && i32(statement->declaration->type)
                   ? statement->declaration : D{};
    };
    auto accumulator = local(body[0]);
    auto loop = body[1];
    auto result = body[2];
    if (!accumulator || !accumulator->initializer || loop->kind != Statement::For ||
        loop->children.size() != 2 || loop->expressions.size() != 2 ||
        result->kind != Statement::Return || result->expressions.size() != 1 ||
        result->expressions.front()->kind != Expr::Name || result->expressions.front()->resolved != accumulator)
        return false;
    auto initial = integerLiteral(accumulator->initializer);
    const auto &setup = loop->children[0]->children;
    const auto &steps = loop->children[1]->children;
    if (!initial || initial->magnitude != 0 || setup.size() != 1 || steps.size() != 1 ||
        steps[0]->kind != Statement::Expression || steps[0]->expressions.size() != 1)
        return false;
    auto counter = local(setup.front());
    if (!counter || !counter->initializer)
        return false;
    auto first = integerLiteral(counter->initializer);
    auto condition = loop->expressions[0];
    auto update = loop->expressions[1];
    auto accumulate = steps.front()->expressions.front();
    const auto boundTo = [](E expression, D declaration) {
        return expression->kind == Expr::Name && expression->resolved == declaration;
    };
    if (!first || first->negative || first->magnitude > 2147483647 ||
        !condition || condition->kind != Expr::Binary || condition->resolved ||
        (condition->text != "<" && condition->text != "<=") ||
        !boundTo(condition->children[0], counter) || !boundTo(condition->children[1], d->params[0]) ||
        !update || update->kind != Expr::Unary || update->resolved || update->text != "++" ||
        !boundTo(update->children.front(), counter) || accumulate->kind != Expr::Binary ||
        accumulate->resolved || accumulate->text != "+=" ||
        !boundTo(accumulate->children[0], accumulator) || !boundTo(accumulate->children[1], counter))
        return false;
    const bool inclusive = condition->text == "<=";
    out << "define " << (d->has("__extern") ? "" : "internal ") << "i32 @" << function.name
        << "(i32 %bound) {\nentry:\n";
    if (inclusive) {
        // The original counter wraps at INT_MAX and the inclusive comparison never exits.
        out << "  %wraps = icmp eq i32 %bound, 2147483647\n"
               "  br i1 %wraps, label %spin, label %range\n"
               "spin:\n  br label %spin\nrange:\n";
    }
    out << "  %empty = icmp " << (inclusive ? "slt" : "sle") << " i32 %bound, " << first->magnitude
        << "\n  br i1 %empty, label %zero, label %sum\n"
           "zero:\n  ret i32 0\nsum:\n  %end = sext i32 %bound to i64\n";
    const auto last = inclusive ? "%end" : "%last";
    if (!inclusive)
        out << "  %last = sub i64 %end, 1\n";
    out << "  %delta = sub i64 " << last << ", " << first->magnitude
        << "\n  %count = add i64 %delta, 1\n  %endpoints = add i64 " << last << ", " << first->magnitude
        << "\n  %product = mul i64 %count, %endpoints\n  %half = lshr i64 %product, 1\n"
           "  %result = trunc i64 %half to i32\n  ret i32 %result\n}\n";
    return true;
}

std::string llvmIR(Analysis &analysis, bool optimize) {
    const IRContext context(analysis);
    std::map<std::string, LLVMFunction> functions;
    std::set<std::string> staticVariables;
    std::vector<std::string> order;
    std::set<std::string> externNames;
    for (const auto &entry : analysis.symbols)
        if (entry.declaration->kind == Decl::Variable && entry.declaration->has("static"))
            staticVariables.insert(entry.id);
    bool hasMain = false;
    const auto checkExpression = [](auto &&self, E e, bool statementAssignment) -> void {
        if (!e)
            return;
        if (e->kind == Expr::Binary && e->text == "=" &&
            (!statementAssignment || e->children[0]->kind != Expr::Name))
            throw Diagnostic(e->loc, "LLVM backend supports assignment only as a statement to a local variable");
        for (auto child : e->children)
            self(self, child, false);
    };
    const auto checkBody = [&](auto &&self, S s) -> void {
        for (std::size_t i = 0; i < s->expressions.size(); ++i)
            checkExpression(checkExpression, s->expressions[i],
                            s->kind == Statement::Expression || (s->kind == Statement::For && i == 1));
        if (s->declaration) {
            checkExpression(checkExpression, s->declaration->initializer, false);
            if (s->declaration->constructorArgs.size() > 1)
                throw Diagnostic(s->loc, "LLVM backend does not support aggregate initialization");
            for (auto e : s->declaration->constructorArgs)
                checkExpression(checkExpression, e, false);
        }
        for (auto child : s->children)
            self(self, child);
    };
    const auto isScalar = [](const Type &t, bool allowBool) {
        return !t.reference && !t.pointer && !t.nullable && t.arrays.empty() &&
            (t.name == "int" || t.name == "i32" || (allowBool && t.name == "bool"));
    };
    const auto addFunction = [&](D d, bool rootModule) {
        const bool external = d->has("__extern");
        if (d->kind != Decl::Function || (!d->body && !external) || !d->generics.empty() || !d->errors.empty() ||
            d->has("async") || d->has("comptime") || d->has("unsafe"))
            throw Diagnostic(d->loc, "LLVM backend supports only non-generic scalar functions");
        LLVMFunction function{d, "less.f" + std::to_string(order.size()), {}};
        if (external) {
            if ((!isScalar(d->type, true) && typeName(d->type) != "void") ||
                std::any_of(d->params.begin(), d->params.end(),
                            [&](D p) { return !isScalar(p->type, true) || p->initializer; }))
                throw Diagnostic(d->loc, "LLVM extern C signatures support i32 and bool parameters and i32, bool or void results");
            auto symbol = d->nativeName();
            if (symbol == "main" || !externNames.insert(symbol).second ||
                (symbol == "abort" && (d->body || typeName(d->type) != "void" || !d->params.empty())))
                throw Diagnostic(d->loc, "invalid or duplicate LLVM extern C name '" + symbol + "'");
            function.name = std::move(symbol);
        } else if (d->name == "main" && rootModule) {
            if (hasMain || !d->params.empty() || !isScalar(d->type, false))
                throw Diagnostic(d->loc, "LLVM entry point must be a single int main()");
            function.name = "main";
            hasMain = true;
        }
        if (d->body)
            checkBody(checkBody, d->body);
        for (auto p : d->params)
            function.parameters.push_back(analysis.symbolId(p));
        order.push_back(analysis.symbolId(d));
        functions.emplace(order.back(), std::move(function));
    };
    for (const auto &module : *analysis.modules)
        for (auto d : module.declarations) {
            if (d->kind == Decl::Extern) {
                for (auto f : d->members)
                    addFunction(f, false);
            } else if (d->kind != Decl::Import && d->kind != Decl::TypeAlias)
                addFunction(d, module.name == "__root");
        }
    std::ostringstream out;
    out << "; Less scalar backend\n";
    std::set<std::string> arithmetic;
    for (const auto &key : order) {
        const auto &function = functions.at(key);
        if (!function.declaration->body) {
            emitLLVMDeclaration(out, function);
            continue;
        }
        if (optimize && emitLLVMReduction(out, function))
            continue;
        FunctionIR ir(context, function.declaration);
        emitLLVMFunction(out, function, ir.controlFlow(), functions, staticVariables, arithmetic);
    }
    emitLLVMArithmetic(out, arithmetic, !externNames.contains("abort"));
    return out.str();
}
void diagnoseWarnings(Analysis &analysis, const Module &module) {
    const auto inspectExpression = [&](auto &&self, E expression, const auto &visitStatement) -> void {
        if (!expression)
            return;
        if (expression->kind == Expr::Binary && !expression->resolved &&
            (expression->text == "^" || expression->text == "^=")) {
            const auto &left = expression->children[0]->checkedType;
            const auto &right = expression->children[1];
            if ((left.name == "int" || left.name == "i32") && numericType(left))
                if (auto exponent = integerLiteral(right); exponent && exponent->negative)
                    analysis.warning(right->loc, "negative exponent is invalid for integer power",
                                     "W_NEGATIVE_EXPONENT");
        }
        if (expression->kind == Expr::Binary && !expression->resolved &&
            (expression->text == "<<" || expression->text == ">>" ||
             expression->text == "<<=" || expression->text == ">>=")) {
            const auto &left = expression->children[0]->checkedType;
            const auto &right = expression->children[1];
            if ((left.name == "int" || left.name == "i32") && numericType(left)) {
                auto count = integerLiteral(right);
                if (count && (count->negative || count->magnitude >= 32))
                    analysis.warning(right->loc, "shift count must be between 0 and 31 for a 32-bit integer",
                                     "W_SHIFT_COUNT");
            }
        }
        if (expression->kind == Expr::Binary &&
            (expression->text == "/" || expression->text == "%" ||
             expression->text == "/=" || expression->text == "%=")) {
            const auto &left = expression->children[0]->checkedType;
            const auto &right = expression->children[1];
            // An integer zero literal is enough to establish the runtime trap.
            // Floats have different semantics, including division by zero.
            std::string digits = right->text;
            if (digits.starts_with("0x") || digits.starts_with("0b"))
                digits.erase(0, 2);
            if (right->kind == Expr::Literal && right->literalKind == TokenKind::Number &&
                numericType(left) && left.name != "float" && left.name != "double" &&
                left.name != "f32" && left.name != "f64" &&
                !digits.empty() && digits.find_first_not_of("0_") == std::string::npos)
                analysis.warning(right->loc, "integer divisor is zero", "W_ZERO_DIVISOR");
        }
        for (auto child : expression->children)
            self(self, child, visitStatement);
        visitStatement(expression->body);
    };
    const auto visit = [&](auto &&self, S statement) -> bool {
        if (!statement)
            return false;
        const auto visitNested = [&](S body) { self(self, body); };
        for (auto expression : statement->expressions)
            inspectExpression(inspectExpression, expression, visitNested);
        if (auto declaration = statement->declaration) {
            inspectExpression(inspectExpression, declaration->initializer, visitNested);
            for (auto argument : declaration->constructorArgs)
                inspectExpression(inspectExpression, argument, visitNested);
        }
        if (statement->kind == Statement::Block) {
            bool terminated = false;
            for (auto child : statement->children) {
                if (terminated) {
                    analysis.warning(child->loc, "statement is unreachable", "W_UNREACHABLE");
                    break;
                }
                terminated = self(self, child);
            }
            return terminated;
        }
        if (statement->kind == Statement::Return || statement->kind == Statement::Throw ||
            statement->kind == Statement::Break || statement->kind == Statement::Continue)
            return true;
        if (statement->kind == Statement::Unsafe)
            return self(self, statement->children[0]);
        bool allTerminate = !statement->children.empty();
        for (auto child : statement->children)
            allTerminate &= self(self, child);
        return statement->kind == Statement::If && statement->children.size() == 2 && allTerminate;
    };
    const auto walk = [&](auto &&self, D declaration) -> void {
        visit(visit, declaration->body);
        for (auto member : declaration->members)
            self(self, member);
    };
    for (auto declaration : module.declarations)
        walk(walk, declaration);
}
} // namespace less
