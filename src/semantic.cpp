#include "semantic.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <limits>
#include <utility>

namespace less {
static Type namedType(const std::string &name) {
    Type t;
    t.name = name;
    return t;
}
bool numericType(const Type &t) {
    static const std::set<std::string> names = {"bool",  "char",  "byte",  "short",  "int", "long", "i8",
                                                "i16",   "i32",   "i64",   "u8",     "u16", "u32",  "u64",
                                                "usize", "isize", "float", "double", "f32", "f64"};
    return t.arrays.empty() && !t.pointer && !t.nullable && names.contains(t.name);
}
std::optional<IntegerLiteral> integerLiteral(E expression) {
    const bool negative = expression->kind == Expr::Unary && expression->text == "-";
    const auto &literal = negative ? expression->children.front() : expression;
    if (literal->kind != Expr::Literal || literal->literalKind != TokenKind::Number)
        return std::nullopt;
    std::string digits = literal->text;
    std::erase(digits, '_');
    int base = 10;
    if (digits.starts_with("0x") || digits.starts_with("0b")) {
        base = digits[1] == 'x' ? 16 : 2;
        digits.erase(0, 2);
    }
    unsigned long long magnitude = 0;
    const auto [end, status] = std::from_chars(digits.data(), digits.data() + digits.size(), magnitude, base);
    if (end != digits.data() + digits.size() || status == std::errc::invalid_argument)
        return std::nullopt;
    if (status == std::errc::result_out_of_range)
        magnitude = std::numeric_limits<unsigned long long>::max();
    return IntegerLiteral{magnitude, negative && magnitude != 0};
}
Type commonNumericType(const Type &a, const Type &b) {
    auto either = [&](std::initializer_list<const char *> names) {
        for (auto n : names)
            if (a.name == n || b.name == n)
                return true;
        return false;
    };
    if (either({"double", "f64"}))
        return namedType("double");
    if (either({"float", "f32"}))
        return namedType("float");
    if (either({"u64", "usize"}))
        return namedType("u64");
    if (either({"long", "i64", "isize"}))
        return namedType("i64");
    if (either({"u32"}))
        return namedType("u32");
    return namedType("int");
}
static D original(D d) {
    while (d && d->origin)
        d = d->origin;
    return d;
}
static bool callable(D d) {
    return d && (d->kind == Decl::Function || d->kind == Decl::Constructor || d->kind == Decl::Operator);
}
static bool record(D d) {
    return d && (d->kind == Decl::Class || d->kind == Decl::Struct || d->kind == Decl::Interface ||
                 d->kind == Decl::Enum);
}
static bool usesConstructorReceiver(E e, S s = {}) {
    if (s) {
        if (s->declaration &&
            (usesConstructorReceiver(s->declaration->initializer) ||
             std::any_of(s->declaration->constructorArgs.begin(), s->declaration->constructorArgs.end(),
                         [](E argument) { return usesConstructorReceiver(argument); })))
            return true;
        return std::any_of(s->expressions.begin(), s->expressions.end(),
                           [](E value) { return usesConstructorReceiver(value); }) ||
               std::any_of(s->children.begin(), s->children.end(),
                           [](S child) { return usesConstructorReceiver({}, child); });
    }
    if (!e)
        return false;
    if (e->kind == Expr::Name) {
        auto d = e->resolved;
        if (e->text == "this" || (d && !d->owner.empty() && !d->has("static") &&
            (d->kind == Decl::Variable || d->kind == Decl::Property || d->kind == Decl::Function)))
            return true;
    }
    return std::any_of(e->captures.begin(), e->captures.end(), [](const auto &capture) {
               return capture == "this" || capture == "&this" || capture == "new this";
           }) || usesConstructorReceiver({}, e->body) ||
           std::any_of(e->children.begin(), e->children.end(),
                       [](E child) { return usesConstructorReceiver(child); });
}
template <class T> class ScopedState {
    T &slot;
    T previous;

  public:
    explicit ScopedState(T &value, T replacement = {})
        : slot(value), previous(std::exchange(value, std::move(replacement))) {}
    ~ScopedState() { slot = std::move(previous); }
    ScopedState(const ScopedState &) = delete;
    ScopedState &operator=(const ScopedState &) = delete;
};
static bool panics(S s) {
    if (s->kind != Statement::Expression || s->expressions.empty() ||
        s->expressions[0]->kind != Expr::Call)
        return false;
    auto d = s->expressions[0]->resolved;
    return d && d->nativeModule == "core" && d->nativeName() == "panic";
}
static bool ends(S s) {
    if (!s)
        return false;
    if (s->kind == Statement::Unsafe)
        return ends(s->children[0]);
    if (s->kind == Statement::Return || s->kind == Statement::Throw || panics(s))
        return true;
    if (s->kind == Statement::Block)
        return !s->children.empty() && ends(s->children.back());
    if (s->kind == Statement::Try)
        return ends(s->children[0]) &&
               std::all_of(s->children.begin() + 1, s->children.end(),
                           [](S handler) { return ends(handler->children[0]); });
    return s->kind == Statement::If && s->children.size() == 2 && ends(s->children[0]) &&
           ends(s->children[1]);
}
static std::set<std::string> refined(E e, bool truth) {
    if (!e)
        return {};
    if (e->kind == Expr::Unary && e->text == "!")
        return refined(e->children[0], !truth);
    if (e->kind == Expr::Binary && ((truth && e->text == "&&") || (!truth && e->text == "||"))) {
        auto left = refined(e->children[0], truth), right = refined(e->children[1], truth);
        left.insert(right.begin(), right.end());
        return left;
    }
    if (e->kind == Expr::Binary && (e->text == "==" || e->text == "!=")) {
        auto left = e->children[0], right = e->children[1];
        if (left->text == "null")
            std::swap(left, right);
        if (left->kind == Expr::Name && right->text == "null" && (e->text == "!=") == truth)
            return {left->text};
    }
    return {};
}
void SemanticAnalyzer::recover(Location loc, const std::function<void()> &body) {
    auto scopes = context.scopes;
    auto nonnull = context.nonnull;
    auto fn = context.currentFunction;
    auto owner = context.currentClass;
    auto savedParent = parent;
    auto depth = context.unsafeDepth;
    auto unsafeCount = unsafeUses.size();
    auto genericDepth = generics.size();
    auto loops = loopDepth;
    auto savedCaught = caught;
    auto savedStatement = enclosingStatement;
    auto savedTry = protectedTry;
    auto savedInitializer = context.staticFieldInitializer;
    try {
        body();
    } catch (const Diagnostic &error) {
        result.error(error.location, error.what(), error.code.empty() ? "S_TYPE" : error.code,
                     {}, 1, error.notes);
        result.complete = false;
        context.scopes = scopes;
        context.nonnull = nonnull;
        context.currentFunction = fn;
        context.currentClass = owner;
        parent = savedParent;
        context.unsafeDepth = depth;
        unsafeUses.resize(unsafeCount);
        generics.resize(genericDepth);
        loopDepth = loops;
        caught = savedCaught;
        enclosingStatement = savedStatement;
        protectedTry = savedTry;
        context.staticFieldInitializer = savedInitializer;
    }
    (void)loc;
}
void SemanticAnalyzer::withUnsafe(Location loc, const std::function<void()> &body) {
    if (denyUnsafe)
        throw Diagnostic(loc, "unsafe is disabled by --deny-unsafe", "S_UNSAFE_FORBIDDEN");
    const auto previousIssues = result.diagnostics.size();
    UnsafeScope scope(context.unsafeDepth);
    unsafeUses.push_back(false);
    body();
    const bool used = unsafeUses.back();
    unsafeUses.pop_back();
    if (!used && context.currentModule == "__root" &&
        std::none_of(result.diagnostics.begin() + previousIssues, result.diagnostics.end(),
                     [](const SemanticIssue &issue) { return issue.severity == 1; }))
        result.warning(loc, "unsafe is unnecessary for this operation", "W_REDUNDANT_UNSAFE");
}
void SemanticAnalyzer::requireUnsafe(Location loc, const std::string &message) {
    if (!context.unsafeDepth) {
        if (enclosingStatement && enclosingStatement->loc.file == loc.file &&
            (enclosingStatement->kind == Statement::Expression || enclosingStatement->kind == Statement::Variable ||
             enclosingStatement->kind == Statement::Return || enclosingStatement->kind == Statement::Throw)) {
            ErrorFix fix;
            fix.beforeStatement = enclosingStatement->loc;
            result.error(loc, message, "S_UNSAFE_REQUIRED", std::move(fix));
        }
        throw Diagnostic(loc, message, "S_UNSAFE_REQUIRED");
    }
    if (!unsafeUses.empty())
        unsafeUses.back() = true;
}
void SemanticAnalyzer::checkErrors(const std::vector<Type> &errors, Location loc, std::size_t width,
                                   const std::string &operation, E site) {
    const auto function = context.currentFunction;
    std::set<std::string> missing;
    std::vector<Type> unhandled;
    if (site)
        site->errorEffects.clear();
    for (const auto &error : errors) {
        auto key = context.errorTypeKey(error);
        if (site)
            site->errorEffects.push_back({key, typeName(error)});
        if (caught.contains(key) ||
            (function && std::any_of(function->errors.begin(), function->errors.end(),
                                     [&](const Type &declared) {
                                         return context.errorTypeKey(declared) == key;
                                     })))
            continue;
        if (missing.insert(key).second)
            unhandled.push_back(error);
    }
    if (unhandled.empty())
        return;
    std::string message = operation + " requires a matching catch or a throws signature for ";
    for (std::size_t i = 0; i < unhandled.size(); ++i) {
        if (i)
            message += ", ";
        message += "'" + typeName(unhandled[i]) + "'";
        if (!unhandled[i].recordFile.empty())
            for (const auto &module : context.modules)
                if (module.path == unhandled[i].recordFile && module.name != "__root")
                    message += " from " + module.name;
    }
    ErrorFix fix;
    std::function<bool(Type &)> resolveSpelling = [&](Type &error) {
        if (error.empty() || error.name == "var" || error.name == "unknown" || error.name == "null" ||
            error.name == "function" || error.name == "map" || error.name == "tuple")
            return false;
        // A type parameter in this scope is directly spellable.
        auto visible = typeDeclaration(error.name);
        if (!visible || !visible->has("__type_parameter")) {
            if (auto record = context.typeRecord(error)) {
                auto named = typeDeclaration(record->name);
                if (named != record) {
                    if (named || context.aliasDecl(record->name) || !record->exported || !record->owner.empty())
                        return false;
                    auto module = std::find_if(context.modules.begin(), context.modules.end(),
                                               [&](const Module &m) { return m.path == record->loc.file; });
                    if (module == context.modules.end() || module->name == "__root")
                        return false;
                    fix.imports[module->name].insert(record->name);
                }
                error.name = record->name;
            }
        }
        return std::all_of(error.args.begin(), error.args.end(), resolveSpelling);
    };
    for (auto error : unhandled) {
        error.reference = false;
        if (!error.pointer && error.arrays.empty())
            error.constant = false;
        if (!resolveSpelling(error)) {
            fix.types.clear();
            break;
        }
        fix.types.push_back(typeName(error));
    }
    // Two new imports with the same short name cannot be used together.
    std::set<std::string> importedNames;
    for (const auto &[module, names] : fix.imports)
        for (const auto &name : names)
            if (!importedNames.insert(name).second)
                fix.types.clear();
    if (enclosingStatement && enclosingStatement->kind != Statement::Catch &&
        enclosingStatement->loc.file == loc.file)
        fix.beforeStatement = enclosingStatement->loc;
    if (protectedTry && protectedTry->loc.file == loc.file)
        fix.afterTryHandler = protectedTry->children.back()->children[0]->closingBrace;
    if (function && (function->kind == Decl::Function || function->kind == Decl::Operator) &&
        function->body && function->name != "main" &&
        !function->has("virtual") && !function->has("override") && !function->has("abstract") &&
        function->nameLoc.file == loc.file)
        fix.functionName = function->nameLoc;
    result.error(loc, message, "S_UNHANDLED_ERROR", std::move(fix), width);
    result.complete = false;
}
D SemanticAnalyzer::moduleAlias(const std::string &alias) const {
    return context.moduleImport(alias);
}
D SemanticAnalyzer::moduleMember(const std::string &alias, const std::string &member) const {
    return context.moduleExport(moduleAlias(alias), member);
}
D SemanticAnalyzer::name(const std::string &value) const {
    if (auto symbol = context.symbol(value); symbol && symbol->declaration)
        return symbol->declaration;
    if (!context.currentClass.empty())
        if (auto d = context.findMember(namedType(context.currentClass), value))
            return d;
    for (auto &module : context.modules)
        if (module.name == context.currentModule) {
            for (auto d : module.declarations)
                if (d->name == value && d->kind != Decl::Import)
                    return d;
            for (auto import : module.declarations)
                if (import->kind == Decl::Import)
                    for (auto &dependency : context.modules)
                        if (dependency.name == import->name)
                            for (auto d : dependency.declarations)
                                if (d->exported && d->name == value &&
                                    (import->importedNames.empty() ||
                                     std::find(import->importedNames.begin(), import->importedNames.end(),
                                               value) != import->importedNames.end()))
                                    return d;
        }
    return {};
}
D SemanticAnalyzer::typeDeclaration(const std::string &value) const {
    for (auto it = generics.rbegin(); it != generics.rend(); ++it)
        if (it->contains(value))
            return it->at(value);
    if (value == context.currentClass)
        return context.typeDecl(value);
    if (auto nested = context.typeDecl(value); nested && !nested->owner.empty()) {
        auto scope = context.typeDecl(context.currentClass);
        while (scope) {
            if (context.typeKey(scope) == context.typeKey(nested) || context.typeKey(scope) == nested->owner)
                return nested;
            scope = context.typeDecl(scope->owner);
        }
    }
    for (auto &module : context.modules)
        if (module.name == context.currentModule) {
            for (auto d : module.declarations)
                if (d->name == value && record(d))
                    return d;
            for (auto import : module.declarations)
                if (import->kind == Decl::Import)
                    for (auto &dependency : context.modules)
                        if (dependency.name == import->name)
                            for (auto d : dependency.declarations)
                                if (d->name == value && record(d) && d->exported &&
                                    (import->importedNames.empty() ||
                                     std::find(import->importedNames.begin(), import->importedNames.end(),
                                               value) != import->importedNames.end()))
                                    return d;
        }
    return value == "Task" ? context.typeDecl(value) : D{};
}
bool SemanticAnalyzer::dependent(const Type &t) const {
    if (t.empty() || t.name == "var" || t.name == "unknown")
        return true;
    for (const auto &scope : generics)
        if (scope.contains(t.name))
            return true;
    for (const auto &arg : t.args)
        if (dependent(arg))
            return true;
    return false;
}
void SemanticAnalyzer::registerSymbol(D d, Type t, const std::string &kind) {
    auto canonical = original(d);
    if (!canonical || !registered.insert(canonical.get()).second)
        return;
    Location first = parent && parent->body ? parent->body->loc : d->loc;
    Location last{d->loc.file, 1, 1};
    if (auto found = result.sources.find(d->loc.file); found != result.sources.end()) {
        last.line = static_cast<int>(std::count(found->second.begin(), found->second.end(), '\n')) + 1;
        auto newline = found->second.find_last_of('\n');
        last.column = static_cast<int>(newline == std::string::npos ? found->second.size() + 1
                                                                    : found->second.size() - newline);
    }
    result.symbols.push_back(
        {d, t, result.symbolId(d), result.symbolId(parent), context.currentModule, kind, first, last});
}
void SemanticAnalyzer::bind(D d, Type t, bool parameter) {
    validateAnnotations(d);
    context.bind(d->name, {t, false, parameter, false, parameter || (context.currentFunction && !d->has("static"))},
                 d->loc);
    context.symbol(d->name)->declaration = d;
    registerSymbol(d, t, parameter ? "parameter" : d->owner.empty() ? "variable" : "field");
}
void SemanticAnalyzer::reference(E e, D d, Type t, bool deferred) {
    if (e && d)
        e->resolved = d;
    if (!e)
        return;
    auto [position, inserted] = expressionIndices.try_emplace(e.get(), result.expressions.size());
    if (inserted)
        result.expressions.push_back({e, t, result.symbolId(d), deferred});
    else {
        auto &entry = result.expressions[position->second];
        entry.type = t;
        if (d)
            entry.target = result.symbolId(d);
        entry.deferred = deferred;
    }
}
bool SemanticAnalyzer::containsBorrow(const Type &value) const {
    std::set<const Decl *> visited;
    std::function<bool(const Type &)> check = [&](const Type &t) {
        if (t.pointer)
            return false;
        if (t.reference || std::find(t.arrays.begin(), t.arrays.end(), "..") != t.arrays.end())
            return true;
        for (const auto &arg : t.args)
            if (check(arg))
                return true;
        for (const auto &scope : generics)
            if (scope.contains(t.name))
                return false;
        auto d = context.typeRecord(t);
        if (!d || !visited.insert(d.get()).second)
            return false;
        if (!d->base.empty() && check(namedType(d->base)))
            return true;
        if (d->kind == Decl::Enum) {
            for (auto variant : d->members)
                for (auto payload : variant->params)
                    if (check(payload->type))
                        return true;
        }
        for (auto field : d->members)
            if (field->kind == Decl::Variable && !field->has("static") && check(field->type))
                return true;
        return false;
    };
    return check(value);
}
void SemanticAnalyzer::type(const Type &t, Location loc, bool allowStaticClass) {
    static const std::set<std::string> builtin = {
        "void", "bool",  "char",  "byte", "short", "int",   "long", "float",    "double", "string",
        "type", "i8",    "i16",   "i32",  "i64",   "u8",    "u16",  "u32",      "u64",    "f32",
        "f64",  "usize", "isize", "var",  "this",  "tuple", "map",  "function", "unknown"};
    if (t.empty())
        return;
    if (std::find(t.arrays.begin(), t.arrays.end(), "_") != t.arrays.end())
        throw Diagnostic(loc, "T[_] requires an initializer list or a deduced parameter", "S_ARRAY_EXTENT");
    if (t.name == "Task" && t.args.size() == 1 && containsBorrow(t.args[0]))
        throw Diagnostic(loc, "Task payload must own its storage; references, slices and borrowed aggregates "
                              "are not supported");
    if (t.name == "InstanceHandle") {
        if (t.args.size() != 1 || !context.classType(t.args.front()))
            throw Diagnostic(loc, "InstanceHandle requires one class type argument", "S_REFLECTION");
        context.usesInstances = true;
    } else if (!builtin.contains(t.name)) {
        auto d = t.recordFile.empty() ? typeDeclaration(t.name) : context.typeRecord(t);
        if (!d && !t.aliasModule.empty()) {
            auto savedModule = context.currentModule;
            auto savedClass = context.currentClass;
            context.currentModule = t.aliasModule;
            context.currentClass.clear();
            d = typeDeclaration(t.name);
            context.currentModule = savedModule;
            context.currentClass = savedClass;
        }
        if (!d)
            throw Diagnostic(t.loc.file.empty() ? loc : t.loc,
                             "unknown type '" + t.name + "' (not declared or exported by an import)");
        if (d->has("static") && !allowStaticClass)
            throw Diagnostic(loc, "cannot instantiate or use a static class as a value type");
        if (!d->has("__type_parameter") && d->generics.size() != t.args.size())
            throw Diagnostic(loc, "wrong number of generic arguments for type '" + t.name + "'");
        if (!t.loc.file.empty()) {
            auto use = std::make_shared<Expr>();
            use->kind = Expr::Name;
            use->loc = t.loc;
            use->text = t.name;
            // Canonical nested/self names differ from the token written in the source.
            if (auto found = result.sources.find(t.loc.file); found != result.sources.end()) {
                const auto &source = found->second;
                std::size_t start = 0;
                for (int row = 1; row < t.loc.line; ++row) {
                    auto next = source.find('\n', start);
                    if (next == std::string::npos)
                        break;
                    start = next + 1;
                }
                start += static_cast<std::size_t>(std::max(0, t.loc.column - 1));
                auto end = start;
                while (end < source.size() &&
                       (std::isalnum(static_cast<unsigned char>(source[end])) || source[end] == '_'))
                    ++end;
                if (end > start)
                    use->text = source.substr(start, end - start);
            }
            auto alias = t.aliasName.empty() ? D{} : context.aliasDecl(t.aliasName);
            reference(use, alias ? alias : d, t);
        }
    }
    for (const auto &arg : t.args)
        type(arg, loc);
    if (builtin.contains(t.name) && !t.aliasName.empty() && !t.loc.file.empty()) {
        auto use = std::make_shared<Expr>();
        use->kind = Expr::Name;
        use->loc = t.loc;
        use->text = t.aliasName;
        reference(use, context.aliasDecl(t.aliasName), t);
    }
}
void SemanticAnalyzer::access(D d, Location loc) {
    if (!d || d->owner.empty() || (!d->has("private") && !d->has("protected")))
        return;
    if (context.currentClass == d->owner)
        return;
    if (d->has("protected")) {
        auto owner = context.typeDecl(context.currentClass);
        std::set<std::string> seen;
        while (owner && seen.insert(owner->name).second) {
            if (owner->base == d->owner)
                return;
            owner = context.typeDecl(owner->base);
        }
    }
    throw Diagnostic(loc, "member '" + d->name + "' is " + (d->has("private") ? "private" : "protected"));
}
bool SemanticAnalyzer::assignable(const Type &actual, const Type &expected, E value) {
    if (dependent(actual) || dependent(expected)) {
        result.complete = false;
        return true;
    }
    if (actual.name == "null")
        return expected.nullable || expected.pointer;
    if (actual.nullable && !expected.nullable)
        return false;
    if (actual.pointer && expected.pointer && actual.constant && !expected.constant)
        return false;
    auto a = actual, b = expected;
    a.reference = b.reference = false;
    a.constant = b.constant = false;
    a.object = b.object = a.ownerReference = b.ownerReference = false;
    if (b.nullable && !a.nullable)
        b.nullable = false;
    if (context.cppType(a) == context.cppType(b))
        return true;
    if (numericType(a) && numericType(b))
        return !expected.reference || expected.constant;
    if (a.name == "tuple" && b.name == "tuple" && a.args.size() == b.args.size()) {
        for (std::size_t i = 0; i < a.args.size(); ++i)
            if (!assignable(a.args[i], b.args[i]))
                return false;
        return true;
    }
    if (a.name == "tuple" && context.typeDecl(b.name))
        return true; // Contextual aggregate/constructor tuple, checked at its constructor boundary.
    if (a.pointer && b.pointer && (!actual.constant || expected.constant)) {
        a.constant = b.constant = false;
        return a.name == b.name || b.name == "void";
    }
    if (context.classBaseDistance(a, b) > 0)
        return true;
    if (context.typeDecl(a.name) && context.typeDecl(b.name)) {
        auto d = context.typeDecl(a.name);
        std::set<std::string> seen;
        while (d && seen.insert(d->name).second) {
            if (d->base == b.name ||
                std::find(d->interfaces.begin(), d->interfaces.end(), b.name) != d->interfaces.end())
                return true;
            d = context.typeDecl(d->base);
        }
    }
    (void)value;
    return false;
}
void SemanticAnalyzer::requireAssignment(const Type &actual, const Type &expected, E value,
                                         const std::string &purpose) {
    if (!expected.reference && context.classBaseDistance(actual, expected) > 0 &&
        (actual.reference || actual.constant || actual.object))
        throw Diagnostic(value->loc, purpose + ": an owning upcast requires a movable class owner");
    if (expected.reference && !expected.constant && actual.constant)
        throw Diagnostic(value->loc, "cannot bind a mutable reference to a constant");
    if (expected.reference && !expected.constant && !actual.reference &&
        !(expected.nullable && actual.name == "null") && value && value->kind != Expr::Name &&
        value->kind != Expr::Member && value->kind != Expr::Index &&
        !(value->kind == Expr::Unary && (value->text == "*" || value->text == "&")))
        throw Diagnostic(value->loc, "cannot bind mutable reference to a temporary; an lvalue is required");
    if (!assignable(actual, expected, value))
        throw Diagnostic(value->loc, purpose + ": cannot convert '" + typeName(actual) + "' to '" +
                                         typeName(expected) + "'");
    if (value && numericType(expected) && (expected.name == "int" || expected.name == "i32")) {
        if (auto number = integerLiteral(value)) {
            const auto maximum = std::numeric_limits<std::int32_t>::max();
            if (number->magnitude > static_cast<unsigned long long>(maximum) + number->negative)
                result.warning(value->loc, "integer literal does not fit in a signed 32-bit value",
                               "W_INTEGER_NARROWING");
        }
    }
}
void SemanticAnalyzer::withGenerics(D d, const std::function<void()> &body) {
    if (d->generics.empty()) {
        body();
        return;
    }
    generics.emplace_back();
    std::vector<Token> tokens;
    if (auto found = result.sources.find(d->loc.file); found != result.sources.end())
        tokens = lex(found->second, d->loc.file);
    auto nameLoc = d->nameLoc.file.empty() ? d->loc : d->nameLoc;
    for (const auto &name : d->generics) {
        auto parameter = std::make_shared<Decl>();
        parameter->kind = Decl::Variable;
        parameter->name = name;
        parameter->loc = d->loc;
        parameter->type = namedType(name);
        parameter->modifiers.push_back("__type_parameter");
        for (const auto &token : tokens)
            if (token.text == name &&
                (token.loc.line > nameLoc.line ||
                 (token.loc.line == nameLoc.line && token.loc.column > nameLoc.column))) {
                parameter->nameLoc = token.loc;
                break;
            }
        generics.back()[name] = parameter;
        registerSymbol(parameter, parameter->type, "typeParameter");
    }
    body();
    generics.pop_back();
}
Type SemanticAnalyzer::constructor(Type target, const std::vector<E> &arguments, Location loc) {
    type(target, loc);
    auto d = context.typeRecord(target);
    for (auto arg : arguments)
        expression(arg);
    if (!d)
        return target;
    if (d->has("static"))
        throw Diagnostic(loc, "cannot instantiate a static class");
    std::vector<D> candidates;
    for (auto member : d->members)
        if (member->kind == Decl::Constructor)
            candidates.push_back(member);
    if (!candidates.empty()) {
        auto chosen = context.selectOverload(candidates, arguments, {}, target, loc);
        if (chosen) {
            access(chosen, loc);
            for (std::size_t i = 0; i < arguments.size(); ++i)
                requireAssignment(expression(arguments[i]), chosen->params[i]->type, arguments[i],
                                  "constructor argument");
        }
    } else if (d->kind == Decl::Struct) {
        std::vector<D> fields;
        for (auto field : d->members)
            if (field->kind == Decl::Variable && !field->has("static"))
                fields.push_back(field);
        if (arguments.size() > fields.size())
            throw Diagnostic(loc, "too many aggregate constructor arguments");
        for (std::size_t i = arguments.size(); i < fields.size(); ++i)
            if (context.fieldNeedsInitialization(fields[i]))
                throw Diagnostic(loc, "aggregate initialization must supply field '" + fields[i]->name + "'",
                                 "S_FIELD_INITIALIZATION");
        std::map<std::string, Type> bindings;
        for (std::size_t i = 0; i < d->generics.size() && i < target.args.size(); ++i)
            bindings[d->generics[i]] = target.args[i];
        std::function<Type(Type)> substitute = [&](Type t) {
            if (bindings.contains(t.name)) {
                auto replacement = bindings[t.name];
                replacement.arrays.insert(replacement.arrays.end(), t.arrays.begin(), t.arrays.end());
                replacement.reference |= t.reference;
                replacement.constant |= t.constant;
                replacement.nullable |= t.nullable;
                replacement.pointer |= t.pointer;
                return replacement;
            }
            for (auto &arg : t.args)
                arg = substitute(arg);
            return t;
        };
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            auto field = substitute(fields[i]->type);
            const auto actual = expression(arguments[i]);
            if (!context.unsafeDepth && containsBorrow(field) && actual.name != "null")
                throw Diagnostic(arguments[i]->loc, "cannot store a borrowed value in an aggregate field",
                                 "S_LIFETIME", {{fields[i]->nameLoc, "Borrowed field is declared here"}});
            requireAssignment(actual, field, arguments[i], "aggregate argument");
        }
    } else if (!arguments.empty())
        throw Diagnostic(loc, "no matching constructor for '" + target.name + "'");
    else
        for (auto field : d->members)
            if (context.fieldNeedsInitialization(field))
                throw Diagnostic(loc, "class requires a constructor to initialize field '" + field->name + "'",
                                 "S_FIELD_INITIALIZATION");
    return target;
}
Type SemanticAnalyzer::builtin(E value, Type receiver, const std::vector<E> &arguments) {
    const auto method = value->children[0]->text;
    bool collection = !receiver.arrays.empty(), dynamic = collection && receiver.arrays.back().empty();
    auto arity = [&](std::size_t size) {
        if (arguments.size() != size)
            throw Diagnostic(value->loc, "wrong number of arguments for '" + method + "'");
    };
    if (receiver.name == "InstanceHandle" && receiver.args.size() == 1 && !collection &&
        (method == "alive" || method == "with")) {
        arity(method == "with" ? 1 : 0);
        if (method == "with") {
            requireUnsafe(value->loc, "visiting a globally tracked instance requires unsafe");
            const auto invalid = [&] {
                throw Diagnostic(arguments.front()->loc, "with requires a void callback borrowing the instance",
                                 "S_REFLECTION");
            };
            auto callback = expression(arguments.front());
            if (callback.name != "function" || callback.args.size() != 2 ||
                !callback.args.front().reference || callback.args.back().name != "void")
                invalid();
            auto parameter = callback.args.front();
            parameter.reference = parameter.constant = false;
            if (context.cppType(parameter, true) != context.cppType(receiver.args[0], true))
                invalid();
        }
        return namedType("bool");
    }
    if ((method == "size" || method == "length") &&
        (collection || receiver.name == "string" || receiver.name == "map")) {
        arity(0);
        return namedType("usize");
    }
    if (method == "capacity" && dynamic) {
        arity(0);
        return namedType("usize");
    }
    if (dependent(receiver)) {
        result.complete = false;
        return namedType("unknown");
    }
    if ((method == "data" || method == "begin" || method == "end") &&
        (collection || receiver.name == "string")) {
        arity(0);
        auto element = receiver;
        if (collection)
            element.arrays.pop_back();
        else
            element = namedType("byte");
        element.pointer = true;
        element.reference = false;
        element.constant = receiver.constant;
        return element;
    }
    if (receiver.name == "map" && receiver.args.size() == 2 && (method == "contains" || method == "erase")) {
        arity(1);
        requireAssignment(expression(arguments[0]), receiver.args[0], arguments[0], "map key");
        if (method == "erase" && receiver.constant)
            throw Diagnostic(value->loc, "cannot mutate a constant map");
        return namedType(method == "contains" ? "bool" : "void");
    }
    if (dynamic) {
        auto element = receiver;
        element.arrays.pop_back();
        element.reference = false;
        element.constant = false;
        const std::set<std::string> mutation = {"push", "pushBack", "insert", "resize",  "reserve",
                                                "pop",  "takeLast", "clear",  "removeAt"};
        if (mutation.contains(method) && receiver.constant)
            throw Diagnostic(value->loc, "cannot mutate a constant collection");
        if (method == "push" || method == "pushBack") {
            arity(1);
            requireAssignment(expression(arguments[0]), element, arguments[0], "element");
            return namedType("void");
        }
        if (method == "insert") {
            arity(2);
            requireAssignment(expression(arguments[0]), namedType("usize"), arguments[0], "index");
            requireAssignment(expression(arguments[1]), element, arguments[1], "element");
            return namedType("void");
        }
        if (method == "resize" || method == "reserve" || method == "removeAt") {
            arity(1);
            requireAssignment(expression(arguments[0]), namedType("usize"), arguments[0], "size/index");
            return namedType("void");
        }
        if (method == "pop" || method == "takeLast" || method == "clear") {
            arity(0);
            return method == "takeLast" ? element : namedType("void");
        }
    }
    throw Diagnostic(value->loc, "unknown member '" + method + "' of '" + typeName(receiver) + "'");
}
bool SemanticAnalyzer::instanceContext() const {
    return !context.staticFieldInitializer &&
           !(context.currentFunction && context.currentFunction->has("static")) &&
           (!context.currentClass.empty() ||
            (context.currentFunction && context.currentFunction->has("__extension")));
}
void SemanticAnalyzer::checkMemberReceiver(D d, E receiver, Location loc) {
    if (d->owner.empty() || d->has("static"))
        return;
    auto owner = context.typeDecl(d->owner);
    if (!owner || owner->kind == Decl::Enum || record(d))
        return;
    if (receiver ? context.typeQualifier(receiver) != nullptr : !instanceContext())
        throw Diagnostic(loc, "instance member '" + d->name + "' requires an object");
}
D SemanticAnalyzer::resolveOperator(E e, const std::string &op, const Type &receiver, const std::vector<E> &arguments) {
    auto candidates = context.memberFunctions(receiver, op);
    if (candidates.empty())
        return {};
    if (receiver.nullable)
        throw Diagnostic(e->loc, "nullable value requires a null check before operator " + op);
    auto selected = context.selectOverload(candidates, arguments, {}, receiver, e->loc);
    if (!selected)
        return {};
    access(selected, e->loc);
    if (selected->has("unsafe"))
        requireUnsafe(e->loc, "operator " + op + " requires unsafe");
    for (std::size_t i = 0; i < arguments.size(); ++i)
        requireAssignment(expression(arguments[i], &selected->params[i]->type), selected->params[i]->type,
                          arguments[i], "operator argument");
    e->resolved = selected;
    if (!selected->has("async"))
        checkErrors(selected->errors, e->loc, op == "[]" || op == "()" ? 1 : op.size(),
                    "operator " + op, e);
    return selected;
}
Type SemanticAnalyzer::call(E e, const Type *expected) {
    auto target = e->children[0];
    if (target->scopeAccess)
        if (auto reflected = reflectionCall(e); !reflected.empty())
            return reflected;
    std::vector<E> args(e->children.begin() + 1, e->children.end());
    if (target->kind == Expr::Name && !context.symbol(target->text) && context.aliasDecl(target->text)) {
        Type use;
        use.name = target->text;
        use.args = target->typeArgs;
        use.loc = target->loc;
        auto actual = context.expandAlias(use);
        reference(target, context.aliasDecl(target->text), actual);
        return constructor(actual, args, e->loc);
    }
    if (target->kind == Expr::Name && target->text == "super") {
        if (!instanceContext())
            throw Diagnostic(e->loc, "super requires an instance context");
        auto owner = context.typeDecl(context.currentClass);
        if (!owner || owner->base.empty())
            throw Diagnostic(e->loc, "super requires a base class");
        constructor(namedType(owner->base), args, e->loc);
        return namedType("void");
    }
    if (target->kind == Expr::Name && !context.symbol(target->text) && record(typeDeclaration(target->text))) {
        auto t = context.infer(target);
        reference(target, typeDeclaration(target->text), t);
        return constructor(t, args, e->loc);
    }
    Type receiver;
    if (target->kind == Expr::Member) {
        auto base = target->children[0];
        if (auto import = context.moduleImport(base)) {
            reference(base, import, namedType("module"));
            auto member = context.moduleExport(import, target->text);
            if (!member)
                throw Diagnostic(target->loc, "module does not export '" + target->text + "'");
            if (target->flag || target->scopeAccess)
                throw Diagnostic(target->loc, "module members use '.'");
            if (record(member) || member->kind == Decl::TypeAlias)
                return constructor(expression(target, nullptr, true), args, e->loc);
        } else {
            receiver = expression(base, nullptr, true);
            if (target->flag && context.typeQualifier(base))
                throw Diagnostic(target->loc, "safe navigation requires an object");
        }
        if (auto recordType = context.typeDecl(receiver.name); recordType && recordType->kind == Decl::Enum) {
            auto variant = context.findMember(receiver, target->text);
            if (!variant)
                throw Diagnostic(e->loc, "unknown enum variant '" + target->text + "'");
            if (variant->params.size() != args.size())
                throw Diagnostic(e->loc, "wrong number of enum payload arguments");
            for (std::size_t i = 0; i < args.size(); ++i)
                requireAssignment(expression(args[i]), variant->params[i]->type, args[i], "enum payload");
            reference(target, variant, receiver);
            return receiver;
        }
    }
    if (auto intrinsic = context.memoryFunction(target))
        return memoryCall(e, intrinsic);
    for (auto arg : args)
        if (arg->kind != Expr::InitializerList)
            expression(arg);
    bool extension = false;
    auto selected = context.resolveCall(e, &extension, expected);
    if (selected) {
        if (selected->type.name == "var") {
            inferReturnType(selected->origin, target->loc);
            selected = context.resolveCall(e, &extension, expected);
        }
        checkMemberReceiver(selected, target->kind == Expr::Member ? target->children[0] : E{}, target->loc);
        access(selected, target->loc);
        if (selected->has("__extern") &&
            (selected->type.pointer || std::any_of(selected->params.begin(), selected->params.end(),
                                                   [](D parameter) { return parameter->type.pointer; })))
            requireUnsafe(e->loc, "extern C calls with raw pointers require unsafe");
        else if (selected->has("unsafe"))
            requireUnsafe(e->loc, "call to '" + selected->name + "' requires unsafe");
        if (selected->has("async")) {
            if (containsBorrow(selected->type.args[0]))
                throw Diagnostic(e->loc, "Task payload must own its storage");
            for (auto parameter : selected->params)
                if (containsBorrow(parameter->type))
                    throw Diagnostic(e->loc, "async arguments must own their storage; borrowed aggregates "
                                             "cannot escape into a task");
        }
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (!selected->params[i + static_cast<int>(extension)]->has("escapes"))
                continue;
            auto callback = args[i];
            std::set<const Decl *> visited;
            while (callback->kind == Expr::Name && callback->resolved && callback->resolved->initializer &&
                   visited.insert(callback->resolved.get()).second)
                callback = callback->resolved->initializer;
            if (callback->kind == Expr::Name && callback->resolved && context.currentFunction &&
                std::find(context.currentFunction->params.begin(), context.currentFunction->params.end(),
                          callback->resolved) != context.currentFunction->params.end() &&
                !callback->resolved->has("escapes"))
                throw Diagnostic(callback->loc, "forwarding an escaping callback requires an escapes parameter");
            if (callback->kind == Expr::Lambda) {
                std::set<std::string> owned;
                for (const auto &capture : callback->captures)
                    if (capture.starts_with("new "))
                        owned.insert(capture.substr(4));
                std::function<void(E)> checkExpression;
                std::function<void(S)> checkStatement;
                checkStatement = [&](S body) {
                    if (!body)
                        return;
                    for (auto e : body->expressions)
                        checkExpression(e);
                    if (body->declaration)
                        checkExpression(body->declaration->initializer);
                    for (auto child : body->children)
                        checkStatement(child);
                };
                checkExpression = [&](E e) {
                    if (!e)
                        return;
                    if (e->kind == Expr::Name && !owned.contains(e->text)) {
                        auto local = context.symbol(e->text);
                        const bool borrowedLocal = local && local->local && local->declaration == e->resolved;
                        const bool borrowedReceiver = !owned.contains("this") &&
                            ((e->resolved && !e->resolved->owner.empty()) || e->text == "this");
                        if (borrowedLocal || borrowedReceiver)
                            throw Diagnostic(e->loc, "escaping callbacks cannot borrow local "
                                                     "state; use explicit new captures");
                    }
                    for (auto child : e->children)
                        checkExpression(child);
                    checkStatement(e->body);
                };
                checkStatement(callback->body);
                for (auto child : callback->children)
                    checkExpression(child);
            }
        }
        if (receiver.name == "Task" && target->text == "get" && !receiver.taskErrors.empty())
            selected->errors = receiver.taskErrors;
        if (receiver.name == "Task" && target->text == "get" && context.currentFunction &&
            context.currentFunction->has("async")) {
            ErrorFix fix;
            auto operand = target->children[0];
            if (!target->flag && args.empty() && !receiver.reference && operand->kind == Expr::Name)
                fix.awaitReceiver = operand->loc;
            result.warning(target->nameLoc.file.empty() ? target->loc : target->nameLoc,
                           "Task.get() may block the scheduler; use await in an async function",
                           "W_BLOCKING_TASK_GET", std::move(fix));
        }
        if (!selected->has("async"))
            checkErrors(selected->errors, target->loc, target->text.size(), "a throwing call", e);
        for (std::size_t i = 0; i < args.size(); ++i) {
            auto parameter = selected->params[i + static_cast<int>(extension)];
            auto actual = expression(args[i], &parameter->type);
            requireAssignment(actual, parameter->type, args[i], "argument '" + parameter->name + "'");
        }
        reference(target, selected, selected->type);
        target->resolved = selected;
        e->resolved = selected;
        e->resolvedExtension = extension;
        auto t = selected->type;
        if (selected->has("async"))
            t.taskErrors = selected->errors;
        if (target->flag)
            t.nullable = true;
        return t;
    }
    if (target->kind != Expr::Member || (!receiver.empty() && context.findMember(receiver, target->text))) {
        auto callableType = target->kind == Expr::Name && !context.symbol(target->text)
                                ? Type{} : expression(target);
        if (auto op = resolveOperator(e, "()", callableType, args))
            return op->type;
    }
    if (target->kind == Expr::Member) {
        if (receiver.empty()) {
            result.complete = false;
            return namedType("unknown");
        }
        return builtin(e, receiver, args);
    }
    if (target->kind == Expr::Name) {
        auto symbol = context.symbol(target->text);
        if (symbol) {
            reference(target, symbol->declaration, symbol->type);
            auto t = symbol->type;
            if (t.name == "function") {
                if (t.args.empty() || t.args.size() != args.size() + 1)
                    throw Diagnostic(e->loc, "wrong number of lambda arguments");
                for (std::size_t i = 0; i < args.size(); ++i)
                    requireAssignment(expression(args[i]), t.args[i], args[i], "lambda argument");
                return t.args.back();
            }
            if (dependent(t)) {
                result.complete = false;
                return namedType("unknown");
            }
            throw Diagnostic(e->loc, "'" + target->text + "' is not callable");
        }
        if (!context.visibleFunctions(target->text).empty()) {
            result.complete = false;
            return namedType("unknown");
        }
        for (const auto &module : context.modules)
            if (module.name == context.currentModule)
                for (auto import : module.declarations)
                    if (import->kind == Decl::Import)
                        for (const auto &dependency : context.modules)
                            if (dependency.name == import->name)
                                for (auto d : dependency.declarations)
                                    if (d->name == target->text && !d->exported)
                                        throw Diagnostic(target->loc, "module '" + import->name +
                                                                          "' does not export '" +
                                                                          target->text + "'");
        throw Diagnostic(target->loc, "unknown function '" + target->text + "'");
    }
    auto t = expression(target);
    if (t.name == "function" && t.args.size() == args.size() + 1)
        return t.args.back();
    result.complete = false;
    return namedType("unknown");
}
Type SemanticAnalyzer::expression(E e, const Type *expected, bool allowTypeReceiver) {
    if (!e)
        return namedType("void");
    if (e->typeChecked)
        return e->checkedType;
    Type t;
    D target;
    switch (e->kind) {
    case Expr::Name: {
        if (e->text == "this") {
            if (!instanceContext())
                throw Diagnostic(e->loc, "this requires an instance context");
            t = context.infer(e);
            break;
        }
        target = name(e->text);
        if (auto symbol = context.symbol(e->text)) {
            t = symbol->type;
            target = symbol->declaration;
            if (context.nonnull.contains(e->text))
                t.nullable = false;
            if (target && !target->owner.empty() && !target->has("static") && context.currentFunction &&
                (context.currentFunction->has("__const_method") ||
                 (context.currentFunction->kind == Decl::Operator && context.currentFunction->name == "as")))
                t.constant = true;
        } else if (target) {
            access(target, e->loc);
            t = record(target) ? context.infer(e) : target->type;
        } else if (auto alias = context.aliasDecl(e->text)) {
            target = alias;
            t = context.infer(e);
        } else if (auto declaration = typeDeclaration(e->text); record(declaration)) {
            target = declaration;
            access(target, e->loc);
            t = context.infer(e);
        } else if (auto module = moduleAlias(e->text)) {
            target = module;
            t = namedType("module");
        } else
            throw Diagnostic(e->loc, "unknown identifier '" + e->text + "'");
        if (target)
            checkMemberReceiver(target, {}, e->loc);
        break;
    }
    case Expr::Literal:
        t = context.infer(e);
        break;
    case Expr::Call:
        t = call(e, expected);
        break;
    case Expr::New:
        t = constructor(e->type, e->children, e->loc);
        break;
    case Expr::Member: {
        auto base = e->children[0];
        if (auto import = context.moduleImport(base)) {
            reference(base, import, namedType("module"));
            if (e->flag || e->scopeAccess)
                throw Diagnostic(e->loc, "module members use '.'");
            target = context.moduleExport(import, e->text);
            if (!target)
                throw Diagnostic(e->loc, "module does not export '" + e->text + "'");
            if (record(target)) {
                t = namedType(context.typeKey(target));
                t.args = e->typeArgs;
                t.recordFile = target->loc.file;
                t.loc = e->nameLoc;
            } else if (target->kind == Decl::TypeAlias) {
                t = namedType(target->name);
                t.args = e->typeArgs;
                t.loc = e->nameLoc;
                t = context.expandAlias(t, {}, import->name);
            } else
                t = target->type;
        } else {
            auto receiver = expression(base, nullptr, true);
            if (e->flag && context.typeQualifier(base))
                throw Diagnostic(e->loc, "safe navigation requires an object");
            if (receiver.nullable && receiver.arrays.empty() && !e->flag)
                throw Diagnostic(e->loc, "nullable value requires a null check or safe navigation '?.'");
            target = context.findMember(receiver, e->text);
            if (target) {
                checkMemberReceiver(target, base, e->loc);
                access(target, e->loc);
                if (record(target)) {
                    t = namedType(context.typeKey(target));
                    t.args = e->typeArgs;
                } else
                    t = context.infer(e);
                if (receiver.constant && !target->has("static"))
                    t.constant = true;
            } else if (receiver.name == "tuple")
                t = context.infer(e);
            else if (dependent(receiver)) {
                result.complete = false;
                t = namedType("unknown");
            } else
                throw Diagnostic(e->loc, "unknown member '" + e->text + "' of '" + typeName(receiver) + "'");
        }
        break;
    }
    case Expr::Index:
    case Expr::Slice: {
        auto receiver = expression(e->children[0]);
        if (e->kind == Expr::Index && !context.memberFunctions(receiver, "[]").empty()) {
            std::vector<E> indices(e->children.begin() + 1, e->children.end());
            for (auto index : indices)
                expression(index);
            auto selected = resolveOperator(e, "[]", receiver, indices);
            t = selected ? selected->type : namedType("unknown");
            break;
        }
        if (e->kind == Expr::Index && e->children.size() != 2 && !dependent(receiver))
            throw Diagnostic(e->loc, "multiple indices require an overload of operator []");
        if (e->kind == Expr::Index && receiver.pointer)
            requireUnsafe(e->loc, "raw pointer indexing requires unsafe");
        for (std::size_t i = 1; i < e->children.size(); ++i)
            if (e->children[i]) {
                auto index = expression(e->children[i]);
                if (receiver.name != "map" && !dependent(index) &&
                    (!numericType(index) || index.name == "float" || index.name == "f32" ||
                     index.name == "double" || index.name == "f64"))
                    throw Diagnostic(e->children[i]->loc, "index must be an integer");
            }
        if (e->kind == Expr::Index && !receiver.arrays.empty() && !receiver.pointer) {
            const auto &extent = receiver.arrays.back();
            if (!extent.empty() && extent != ".." && !inferredExtent(extent))
                if (auto index = integerLiteral(e->children[1]);
                    index && (index->negative || index->magnitude >= std::stoull(extent)))
                    throw Diagnostic(e->children[1]->loc, "fixed array index is outside its extent",
                                     "S_ARRAY_BOUNDS");
        }
        if (e->kind == Expr::Slice && !receiver.arrays.empty() && !receiver.pointer) {
            const auto &extent = receiver.arrays.back();
            if (!extent.empty() && extent != ".." && !inferredExtent(extent)) {
                const auto length = std::stoull(extent);
                const auto first = e->children[1] ? integerLiteral(e->children[1]) :
                                                   std::optional<IntegerLiteral>(IntegerLiteral{0, false});
                const auto end = e->children[2] ? integerLiteral(e->children[2]) :
                                                 std::optional<IntegerLiteral>(IntegerLiteral{length, false});
                if ((first && (first->negative || first->magnitude > length)) ||
                    (end && (end->negative || (e->flag ? end->magnitude >= length : end->magnitude > length))) ||
                    (first && end && first->magnitude > end->magnitude))
                    throw Diagnostic(e->loc, "fixed array slice is outside its extent", "S_ARRAY_BOUNDS");
            }
        }
        if (receiver.nullable && receiver.arrays.empty())
            throw Diagnostic(e->loc, "nullable value requires a null check");
        if (receiver.name == "map" && e->kind == Expr::Index)
            requireAssignment(expression(e->children[1]), receiver.args[0], e->children[1], "map key");
        if (receiver.arrays.empty() && !(e->kind == Expr::Index && receiver.pointer) &&
            receiver.name != "map" && receiver.name != "string" && !dependent(receiver))
            throw Diagnostic(e->loc, "type '" + typeName(receiver) + "' cannot be indexed");
        t = context.infer(e);
        if (receiver.constant)
            t.constant = true;
        break;
    }
    case Expr::InitializerList: {
        if (!expected) {
            Type element;
            for (auto child : e->children) {
                auto actual = expression(child);
                if (actual.reference && context.classType(actual))
                    throw Diagnostic(child->loc, "an inferred array needs owned class elements");
                actual.reference = actual.ownerReference = false;
                if (!actual.pointer)
                    actual.constant = false;
                element = element.empty() ? actual : joinTypes(element, actual);
                if (element.empty())
                    throw Diagnostic(child->loc, "initializer elements have no common type; specify an array type");
            }
            if (element.empty() || element.name == "null" || element.name == "var" ||
                element.name == "unknown" || element.name == "void" || element.name == "function" ||
                element.name == "range")
                throw Diagnostic(e->loc, "initializer list requires an explicit array type");
            t = element;
            t.arrays.push_back("");
            break;
        }
        if (expected->arrays.empty())
            throw Diagnostic(e->loc, "initializer list requires an array type");
        auto element = *expected;
        element.arrays.pop_back();
        element.reference = false;
        if (!expected->arrays.back().empty() && expected->arrays.back() != ".." &&
            !inferredExtent(expected->arrays.back())) {
            auto limit = std::stoull(expected->arrays.back());
            if (e->children.size() > limit)
                throw Diagnostic(e->loc, "too many initializer elements");
        }
        for (auto child : e->children)
            requireAssignment(expression(child, &element), element, child, "initializer element");
        t = *expected;
        t.reference = false;
        break;
    }
    case Expr::Tuple:
        t = namedType("tuple");
        for (auto child : e->children)
            t.args.push_back(expression(child));
        break;
    case Expr::Unary: {
        if (e->text == "unsafe") {
            withUnsafe(e->loc, [&] { t = expression(e->children[0]); });
            break;
        }
        auto value = expression(e->children[0]);
        t = value;
        if (e->text == "&") {
            if (context.unsafeDepth)
                requireUnsafe(e->loc, "taking a raw address requires unsafe");
            t.reference = context.unsafeDepth == 0;
            t.pointer = context.unsafeDepth != 0;
        } else if (e->text == "*") {
            requireUnsafe(e->loc, "raw pointer dereference requires unsafe");
            if (!value.pointer && !dependent(value))
                throw Diagnostic(e->loc, "dereference requires a pointer");
            t.pointer = false;
            t.reference = true;
        } else if (e->text == "await") {
            if (!context.currentFunction || !context.currentFunction->has("async"))
                throw Diagnostic(e->loc, "await requires an async function");
            if (value.name != "Task" || value.args.size() != 1)
                throw Diagnostic(e->loc, "await requires Task<T>");
            if (value.reference)
                throw Diagnostic(e->loc, "await must consume an owned Task");
            checkErrors(value.taskErrors, e->loc, 5, "await", e);
            t = value.args[0];
        } else if (auto selected = resolveOperator(e, e->text, value, {}))
            t = selected->type;
        else if (e->text == "++" || e->text == "--") {
            auto target = e->children.front();
            if (value.constant || (target->kind != Expr::Name && target->kind != Expr::Member &&
                target->kind != Expr::Index && !(target->kind == Expr::Unary && target->text == "*")))
                throw Diagnostic(e->loc, "increment and decrement require writable storage", "S_MUTATION");
            if ((value.name == "bool" || !numericType(value)) && !dependent(value))
                throw Diagnostic(e->loc, "increment and decrement require a numeric value", "S_MUTATION");
        }
        else if (e->text == "!")
            t = namedType("bool");
        else if (e->text != "comptime" && !numericType(value) && !dependent(value))
            throw Diagnostic(e->loc, "numeric unary operator requires a number");
        break;
    }
    case Expr::Binary: {
        auto a = e->children[0], b = e->children[1];
        auto left = expression(a);
        auto saved = context.nonnull;
        if (e->text == "&&" || e->text == "||") {
            auto names = refined(a, e->text == "&&");
            context.nonnull.insert(names.begin(), names.end());
        }
        Type right;
        bool assignment = e->text == "=" || e->text == "+=" || e->text == "-=" || e->text == "*=" ||
                          e->text == "/=" || e->text == "%=" || e->text == "^=" || e->text == "^^=" ||
                          e->text == "|=" || e->text == "&=" || e->text == "<<=" || e->text == ">>=";
        if (assignment && a->kind == Expr::Name)
            if (auto variable = context.symbol(a->text))
                left = variable->type;
        right = expression(b, assignment ? &left : nullptr);
        context.nonnull = saved;
        if (assignment) {
            if (left.constant)
                throw Diagnostic(e->loc, "cannot assign to constant");
            const bool referenceResult = left.reference && !left.nullable;
            const bool referenceInvocation = referenceResult &&
                (a->kind == Expr::Call || (a->resolved && a->resolved->kind == Decl::Operator));
            if ((a->kind == Expr::Index && a->resolved && !referenceResult) ||
                (!referenceInvocation && a->kind != Expr::Name && a->kind != Expr::Member && a->kind != Expr::Index &&
                 !(a->kind == Expr::Unary && a->text == "*")))
                throw Diagnostic(e->loc, "assignment requires an lvalue");
            if (a->resolved && a->resolved->kind == Decl::Property &&
                std::none_of(a->resolved->members.begin(), a->resolved->members.end(),
                             [](D d) { return d->name == "set"; }))
                throw Diagnostic(e->loc, "property is read-only");
            if (auto selected = resolveOperator(e, e->text, left, {b})) {
                t = selected->type;
                break;
            }
            auto destination = left;
            destination.reference = context.nullableClassBorrow(destination);
            requireAssignment(right, destination, b, "assignment");
            if (a->kind == Expr::Name)
                context.nonnull.erase(a->text);
            t = left;
            break;
        }
        if (e->text == "??") {
            bool nullable = left.nullable;
            if (a->kind == Expr::Name)
                if (auto variable = context.symbol(a->text))
                    nullable |= variable->type.nullable;
            if (!nullable && !dependent(left))
                throw Diagnostic(e->loc, "left operand of ?? must be nullable");
            auto inner = left;
            inner.nullable = false;
            requireAssignment(right, inner, b, "coalesce fallback");
            t = inner;
            break;
        }
        if (e->text == ".." || e->text == "..=") {
            if ((!numericType(left) || !numericType(right)) && !dependent(left) && !dependent(right))
                throw Diagnostic(e->loc, "range bounds must be numeric");
            t = namedType("range");
            t.args = {commonNumericType(left, right)};
            break;
        }
        const bool comparison = e->text == "==" || e->text == "!=" || e->text == "<" || e->text == ">" ||
                                e->text == "<=" || e->text == ">=";
        if (e->text != "&&" && e->text != "||" && left.name != "null" && right.name != "null")
            if (auto selected = resolveOperator(e, e->text, left, {b})) {
                t = selected->type;
                break;
            }
        if (comparison || e->text == "&&" || e->text == "||") {
            if (!(left.name == "null" || right.name == "null") && !assignable(left, right) &&
                !assignable(right, left) && !dependent(left) && !dependent(right))
                throw Diagnostic(e->loc, "incompatible operands for '" + e->text + "'");
            t = namedType("bool");
            break;
        }
        if (numericType(left) && numericType(right))
            t = commonNumericType(left, right);
        else if (e->text == "+" && left.name == "string" && right.name == "string")
            t = namedType("string");
        else if (left.pointer && numericType(right) && (e->text == "+" || e->text == "-")) {
            requireUnsafe(e->loc, "pointer arithmetic requires unsafe");
            t = left;
        } else {
            if (dependent(left) || dependent(right)) {
                result.complete = false;
                t = namedType("unknown");
            } else
                throw Diagnostic(e->loc, "operator '" + e->text + "' is not defined for '" + typeName(left) +
                                             "' and '" + typeName(right) + "'");
        }
        break;
    }
    case Expr::Conditional: {
        expression(e->children[0]);
        auto saved = context.nonnull;
        auto yesNames = refined(e->children[0], true);
        context.nonnull.insert(yesNames.begin(), yesNames.end());
        auto yes = expression(e->children[1]);
        auto afterYes = context.nonnull;
        context.nonnull = saved;
        auto noNames = refined(e->children[0], false);
        context.nonnull.insert(noNames.begin(), noNames.end());
        auto no = expression(e->children[2]);
        auto afterNo = context.nonnull;
        context.nonnull.clear();
        for (const auto &name : afterYes)
            if (afterNo.contains(name))
                context.nonnull.insert(name);
        t = joinTypes(yes, no);
        if (t.empty() && (dependent(yes) || dependent(no)))
            t = context.infer(e);
        if (t.empty())
            throw Diagnostic(e->loc, "incompatible types in conditional expression: '" + typeName(yes) +
                                         "' and '" + typeName(no) + "'");
        break;
    }
    case Expr::Cast: {
        auto source = expression(e->children[0]);
        type(e->type, e->loc);
        t = e->type;
        if (source.pointer || t.pointer)
            requireUnsafe(e->loc, "pointer casts require unsafe");
        if (t.name == "string" && (source.pointer || source.nullable))
            throw Diagnostic(e->loc, "as string requires a non-null value, not a raw pointer");
        if (dependent(source) || dependent(t)) {
            result.complete = false;
            break;
        }
        if (numericType(source) && numericType(t))
            break;
        if (context.nullableClassBorrow(t) || context.classBaseDistance(source, t) > 0) {
            requireAssignment(source, t, e->children[0], "class upcast");
            e->owningUpcast = !t.reference;
            break;
        }
        if (source.pointer || t.pointer || assignable(source, t))
            break;
        if (t.name == "string" && numericType(source))
            break;
        auto owner = context.typeRecord(source);
        D conversion;
        if (owner && owner->kind == Decl::Enum && numericType(t))
            break;
        std::set<std::string> seen;
        while (owner && seen.insert(owner->name).second && !conversion) {
            for (auto member : owner->members)
                if (member->kind == Decl::Operator && member->name == "as") {
                    auto candidate = context.selectOverload({member}, {}, {}, source, e->loc);
                    if (candidate && context.cppType(candidate->type) == context.cppType(t)) {
                        conversion = candidate;
                        break;
                    }
                }
            owner = context.typeDecl(owner->base);
        }
        if (conversion) {
            if (source.nullable)
                throw Diagnostic(e->loc, "check a nullable value before using operator as");
            if (conversion->has("unsafe"))
                requireUnsafe(e->loc, "operator as requires unsafe");
            e->resolved = conversion;
            checkErrors(conversion->errors, e->loc, 2, "operator as", e);
            try {
                access(conversion, e->loc);
            } catch (const Diagnostic &error) {
                if (t.name == "string")
                    throw Diagnostic(e->loc, "no conversion to string: " + std::string(error.what()));
                throw;
            }
        } else {
            if (t.name == "string")
                throw Diagnostic(e->loc, "no conversion to string for '" + typeName(source) + "'");
            throw Diagnostic(e->loc, "invalid cast from '" + typeName(source) + "' to '" + typeName(t) + "'");
        }
        break;
    }
    case Expr::Sizeof:
    case Expr::Offsetof:
        if (!e->children.empty())
            expression(e->children[0]);
        else if (context.symbol(e->type.name)) {
            auto symbol = context.symbol(e->type.name);
            reference(e, symbol->declaration, symbol->type);
        } else
            type(e->type, e->loc);
        t = namedType("usize");
        break;
    case Expr::Switch:
        t = switchStatement(e->body, true);
        break;
    case Expr::Lambda: {
        if (!instanceContext() && std::any_of(e->captures.begin(), e->captures.end(), [](const auto &capture) {
                return capture == "this" || capture == "&this" || capture == "new this";
            }))
            throw Diagnostic(e->loc, "capturing this requires an instance context");
        for (const auto &capture : e->captures) {
            auto name = capture.starts_with("new ") ? capture.substr(4) :
                        capture.starts_with('&') ? capture.substr(1) : capture;
            if (auto captured = context.symbol(name); captured && captured->declaration)
                explicitlyCaptured.insert(captured->declaration.get());
        }
        auto savedFn = context.currentFunction;
        auto savedParent = parent;
        auto savedLambda = lambdaBody;
        auto savedReturns = lambdaReturns;
        auto savedCaught = std::move(caught);
        auto savedStatement = std::move(enclosingStatement);
        auto savedTry = std::exchange(protectedTry, {});
        caught.clear();
        auto fn = std::make_shared<Decl>();
        fn->kind = Decl::Function;
        fn->type = namedType("unknown");
        fn->params = e->params;
        fn->loc = e->loc;
        if (savedFn && savedFn->has("static"))
            fn->modifiers.push_back("static");
        context.currentFunction = fn;
        context.scopes.emplace_back();
        lambdaBody = true;
        lambdaReturns.clear();
        t = namedType("function");
        for (auto p : e->params) {
            type(p->type, p->loc);
            auto parameter = context.parameterType(p);
            bind(p, parameter, true);
            t.args.push_back(parameter);
        }
        if (e->body) {
            statement(e->body);
            t.args.push_back(lambdaReturns.empty() ? namedType("void") : lambdaReturns[0]);
        } else
            t.args.push_back(expression(e->children[0]));
        context.scopes.pop_back();
        context.currentFunction = savedFn;
        parent = savedParent;
        lambdaBody = savedLambda;
        lambdaReturns = savedReturns;
        caught = std::move(savedCaught);
        enclosingStatement = std::move(savedStatement);
        protectedTry = std::move(savedTry);
        break;
    }
    }
    if (!allowTypeReceiver && target && (record(target) || target->kind == Decl::TypeAlias)) {
        auto owner = context.typeDecl(t.name);
        if (owner && owner->has("static"))
            throw Diagnostic(e->loc, "a static class can only qualify access to a member");
    }
    e->checkedType = t;
    e->typeChecked = true;
    bool deferred = dependent(t);
    if (deferred) {
        result.complete = false;
        if (!unsafeUses.empty())
            unsafeUses.back() = true;
    }
    if (!target && e->resolved && e->resolved->kind == Decl::Operator)
        target = e->resolved;
    reference(e, target, t, deferred);
    return t;
}

Type SemanticAnalyzer::switchStatement(S s, bool expressionMode) {
    auto subject = expression(s->expressions[0]);
    auto owner = context.typeDecl(subject.name);
    Type resultType;
    for (auto arm : s->children) {
        context.scopes.emplace_back();
        recover(arm->loc, [&] {
            if (!arm->flag && !arm->expressions.empty()) {
                auto pattern = arm->expressions[0];
                if (owner && owner->kind == Decl::Enum && pattern->text != "_") {
                    auto member = pattern->kind == Expr::Call ? pattern->children[0] : pattern;
                    D variant;
                    for (auto candidate : owner->members)
                        if (candidate->name == member->text)
                            variant = candidate;
                    if (!variant)
                        throw Diagnostic(pattern->loc, "unknown enum variant");
                    reference(member, variant, subject);
                    const std::size_t count = pattern->kind == Expr::Call ? pattern->children.size() - 1 : 0;
                    if (count != variant->params.size())
                        throw Diagnostic(pattern->loc, "wrong number of enum payload bindings");
                    for (std::size_t i = 0; i < count; ++i) {
                        auto binding = pattern->children[i + 1];
                        if (binding->text == "_")
                            continue;
                        auto d = std::make_shared<Decl>();
                        d->kind = Decl::Variable;
                        d->name = binding->text;
                        d->loc = d->nameLoc = binding->loc;
                        d->type = variant->params[i]->type;
                        bind(d, d->type);
                        reference(binding, d, d->type);
                    }
                } else if (pattern->text != "_")
                    expression(pattern);
                if (arm->expressions.size() > 1)
                    expression(arm->expressions[1]);
            }
            if (expressionMode && arm->children[0]->kind == Statement::Expression) {
                auto actual = expression(arm->children[0]->expressions[0]);
                if (resultType.empty())
                    resultType = actual;
                else
                    requireAssignment(actual, resultType, arm->children[0]->expressions[0], "switch arm");
            } else
                statement(arm->children[0]);
        });
        context.scopes.pop_back();
    }
    return expressionMode ? resultType : namedType("void");
}
void SemanticAnalyzer::statement(S s, bool newScope) {
    if (!s)
        return;
    switch (s->kind) {
    case Statement::Block: {
        bool push = newScope && !s->flag;
        auto savedCaught = caught;
        if (push)
            context.scopes.emplace_back();
        auto savedStatement = enclosingStatement;
        for (auto child : s->children) {
            if (!s->flag)
                enclosingStatement = child;
            recover(child->loc, [&] { statement(child); });
        }
        enclosingStatement = savedStatement;
        if (push)
            context.scopes.pop_back();
        caught = savedCaught;
        break;
    }
    case Statement::Variable:
        declaration(s->declaration);
        if (context.currentModule == "__root" && !s->declaration->name.starts_with('_'))
            if (const auto variable = context.symbol(s->declaration->name); variable && numericType(variable->type))
                unusedCandidates.push_back(s->declaration);
        break;
    case Statement::Expression:
        for (auto e : s->expressions)
            expression(e);
        break;
    case Statement::Return: {
        if (!lambdaBody && context.currentFunction &&
            pendingReturnTypes.contains(context.currentFunction.get())) {
            observeReturn(context.currentFunction, s->expressions.empty() ? E{} : s->expressions[0], s->loc);
            break;
        }
        auto expected = context.currentFunction ? context.currentFunction->type : namedType("void");
        if (context.currentFunction && context.currentFunction->has("async") && expected.args.size() == 1)
            expected = expected.args[0];
        if (context.currentFunction && (context.currentFunction->kind == Decl::Constructor ||
                                        context.currentFunction->kind == Decl::Destructor))
            expected = namedType("void");
        if (expected.name == "this") {
            if (!s->expressions.empty() &&
                (s->expressions[0]->kind != Expr::Name || s->expressions[0]->text != "this"))
                throw Diagnostic(s->loc, "a 'this' method may only use 'return;' or 'return this;'");
            if (!s->expressions.empty())
                expression(s->expressions[0]);
            break;
        }
        if (s->expressions.empty()) {
            if (!lambdaBody && (expected.name != "void" || expected.pointer || !expected.arrays.empty()))
                throw Diagnostic(s->loc, "non-void function must return a value");
            if (lambdaBody)
                lambdaReturns.push_back(namedType("void"));
        } else {
            auto actual = expression(s->expressions[0], expected.name == "unknown" ? nullptr : &expected);
            if (lambdaBody)
                lambdaReturns.push_back(actual);
            else {
                if (expected.name == "void" && !expected.pointer && expected.arrays.empty())
                    throw Diagnostic(s->loc, "void function cannot return a value");
                if (context.currentFunction && context.currentFunction->has("__owned_this") &&
                    (actual.reference || (s->expressions[0]->kind == Expr::Name &&
                                          s->expressions[0]->text == "this")))
                    throw Diagnostic(s->loc, "'new this' must return an owned object");
                requireAssignment(actual, expected, s->expressions[0], "return value");
            }
        }
        break;
    }
    case Statement::If: {
        auto condition = expression(s->expressions[0]);
        if (!condition.nullable && !numericType(condition) && !dependent(condition))
            throw Diagnostic(s->loc, "condition must be boolean or numeric");
        auto saved = context.nonnull;
        auto yes = refined(s->expressions[0], true);
        context.nonnull.insert(yes.begin(), yes.end());
        statement(s->children[0]);
        auto afterYes = context.nonnull;
        context.nonnull = saved;
        auto no = refined(s->expressions[0], false);
        context.nonnull.insert(no.begin(), no.end());
        if (s->children.size() > 1)
            statement(s->children[1]);
        auto afterNo = context.nonnull;
        context.nonnull.clear();
        if (ends(s->children[0]))
            context.nonnull = afterNo;
        else if (s->children.size() > 1 && ends(s->children[1]))
            context.nonnull = afterYes;
        else
            for (const auto &name : afterYes)
                if (afterNo.contains(name))
                    context.nonnull.insert(name);
        break;
    }
    case Statement::While:
        expression(s->expressions[0]);
        ++loopDepth;
        statement(s->children[0]);
        --loopDepth;
        break;
    case Statement::For:
        context.scopes.emplace_back();
        statement(s->children[0], false);
        for (auto e : s->expressions)
            if (e)
                expression(e);
        ++loopDepth;
        statement(s->children[1]);
        --loopDepth;
        context.scopes.pop_back();
        break;
    case Statement::ForEach: {
        if (s->typeIteration) {
            expandTypeLoop(s);
            statement(s);
            break;
        }
        auto collection = expression(s->expressions[0]);
        Type cursorElement;
        if (collection.arrays.empty() && !context.memberFunctions(collection, "iterate").empty()) {
            auto iterator=context.selectOverload(context.memberFunctions(collection,"iterate"),{},{},collection,s->loc);
            if(iterator) {
                auto item=context.selectOverload(context.memberFunctions(iterator->type,"next"),{},{},iterator->type,s->loc);
                if(item) cursorElement=item->type;
            }
        }
        if (cursorElement.empty() && collection.arrays.empty() && !context.memberFunctions(collection, "values").empty()) {
            auto selected = context.selectOverload(context.memberFunctions(collection, "values"), {}, {},
                                                   collection, s->loc);
            if (selected)
                collection = selected->type;
        }
        auto element = collection;
        if (!cursorElement.empty()) element=cursorElement;
        else if (!element.arrays.empty())
            element.arrays.pop_back();
        else if (element.name == "string")
            element = namedType("char");
        else if (!context.memberFunctions(collection, "size").empty() &&
                 !context.memberFunctions(collection, "at").empty()) {
            auto index = std::make_shared<Expr>();
            index->kind = Expr::Literal;
            index->literalKind = TokenKind::Number;
            index->text = "0";
            index->loc = s->loc;
            auto selected = context.selectOverload(context.memberFunctions(collection, "at"), {index}, {},
                                                   collection, s->loc);
            element = selected ? selected->type : namedType("unknown");
            element.reference = element.constant = false;
        } else if (element.name == "range" && !element.args.empty())
            element = element.args[0];
        else if (dependent(element)) {
            element = namedType("unknown");
            result.complete = false;
        } else
            throw Diagnostic(s->loc, "type '" + typeName(collection) + "' is not iterable");
        context.scopes.emplace_back();
        for (std::size_t i = 0; i < s->names.size(); ++i) {
            auto d = std::make_shared<Decl>();
            d->kind = Decl::Variable;
            d->loc = s->loc;
            d->name = s->names[i];
            d->nameLoc = i < s->nameLocations.size() ? s->nameLocations[i] : s->loc;
            d->type = s->names.size() == 2 && i == 0 ? namedType("usize") : element;
            bind(d, d->type);
        }
        ++loopDepth;
        statement(s->children[0]);
        --loopDepth;
        context.scopes.pop_back();
        break;
    }
    case Statement::Break:
    case Statement::Continue:
        if (!loopDepth)
            throw Diagnostic(s->loc, "break/continue outside loop");
        break;
    case Statement::Unsafe:
        withUnsafe(s->loc, [&] { statement(s->children[0]); });
        break;
    case Statement::Defer: {
        std::function<void(S)> validate = [&](S body) {
            if (body->kind == Statement::Return || body->kind == Statement::Throw)
                throw Diagnostic(body->loc, "defer cannot return or throw");
            for (auto child : body->children)
                validate(child);
        };
        validate(s->children[0]);
        auto savedFunction = context.currentFunction;
        auto savedCaught = caught;
        auto savedStatement = std::move(enclosingStatement);
        auto savedTry = std::exchange(protectedTry, {});
        auto savedLoop = loopDepth;
        context.currentFunction = std::make_shared<Decl>();
        context.currentFunction->kind = Decl::Function;
        context.currentFunction->type.name = "void";
        caught.clear();
        loopDepth = 0;
        statement(s->children[0]);
        context.currentFunction = savedFunction;
        caught = savedCaught;
        enclosingStatement = std::move(savedStatement);
        protectedTry = std::move(savedTry);
        loopDepth = savedLoop;
        break;
    }
    case Statement::Switch:
        switchStatement(s, false);
        break;
    case Statement::Throw: {
        auto actual = expression(s->expressions[0]);
        s->errorEffect = {context.errorTypeKey(actual), typeName(actual)};
        checkErrors({actual}, s->loc, 5, "throw");
        break;
    }
    case Statement::Try: {
        auto before = caught;
        std::set<std::string> handled;
        for (auto it = s->children.begin() + 1; it != s->children.end(); ++it) {
            const auto &error = (*it)->declaration->type;
            type(error, (*it)->loc);
            (*it)->errorEffect = {context.errorTypeKey(error), typeName(error)};
            if (!handled.insert((*it)->errorEffect.key).second)
                throw Diagnostic((*it)->loc, "duplicate catch for error type '" + typeName(error) + "'",
                                 "S_DUPLICATE_CATCH");
        }
        caught.insert(handled.begin(), handled.end());
        auto savedTry = std::exchange(protectedTry, s);
        statement(s->children[0]);
        protectedTry = std::move(savedTry);
        caught = before;
        for (auto it = s->children.begin() + 1; it != s->children.end(); ++it) {
            auto handler = *it;
            recover(handler->loc, [&] {
                context.scopes.emplace_back();
                bind(handler->declaration, handler->declaration->type, true);
                statement(handler->children[0]);
                context.scopes.pop_back();
            });
        }
        break;
    }
    case Statement::Catch: {
        type(s->declaration->type, s->loc);
        context.scopes.emplace_back();
        bind(s->declaration, s->declaration->type, true);
        statement(s->children[0]);
        context.scopes.pop_back();
        s->errorEffect = {context.errorTypeKey(s->declaration->type), typeName(s->declaration->type)};
        caught.insert(s->errorEffect.key);
        break;
    }
    }
}
void SemanticAnalyzer::inferReturnType(D d, Location callSite) {
    if (pendingReturnTypes.contains(d.get()))
        throw Diagnostic(callSite, "recursive return type inference for '" + d->name +
                                      "'; specify an explicit return type");
    if (!d->body)
        throw Diagnostic(d->loc, "a function with an inferred return type requires a body");

    auto owner = d->owner.empty() ? D{} : context.typeDecl(d->owner);
    // An inferred function can be called from another function, a lambda, or
    // an unsafe scope. Its body must be checked in its own lexical context.
    ScopedState globals(context.scopes, {context.scopes.front()});
    ScopedState currentClass(context.currentClass, owner ? context.typeKey(owner) : std::string{});
    ScopedState function(context.currentFunction);
    ScopedState enclosing(parent, owner);
    ScopedState refinedValues(context.nonnull);
    ScopedState handlers(caught);
    ScopedState genericScopes(generics);
    ScopedState unsafeDepth(context.unsafeDepth);
    ScopedState unsafeMarkers(unsafeUses);
    ScopedState initializer(context.staticFieldInitializer);
    ScopedState loops(loopDepth);
    ScopedState lambda(lambdaBody);
    ScopedState tryBlock(protectedTry);
    ScopedState statementContext(enclosingStatement);
    if (owner) {
        context.scopes.emplace_back();
        for (auto field : owner->members)
            if (field->kind == Decl::Variable) {
                context.bind(field->name, {field->type, false, false, false, false}, field->loc);
                context.symbol(field->name)->declaration = field;
            }
        withGenerics(owner, [&] { declaration(d, true); });
    } else
        declaration(d);
}

Type SemanticAnalyzer::joinTypes(Type left, Type right) {
    if (left.name == "null" || right.name == "null") {
        auto other = left.name == "null" ? right : left;
        if (other.name == "null")
            return other;
        if (!other.arrays.empty() || other.name == "void" || other.name == "unknown" || other.name == "var" ||
            other.name == "range" || other.name == "function")
            return {};
        other.nullable = !other.pointer;
        if (!context.nullableClassBorrow(other))
            other.reference = other.ownerReference = false;
        return other;
    }
    auto a = left, b = right;
    a.reference = b.reference = a.ownerReference = b.ownerReference = false;
    a.constant = b.constant = a.nullable = b.nullable = false;
    if (!left.empty() && !right.empty() && context.cppType(a) == context.cppType(b) &&
        (left.arrays.empty() || left.nullable == right.nullable)) {
        left.nullable |= right.nullable;
        left.reference &= right.reference;
        left.ownerReference &= right.ownerReference;
        left.constant = (left.reference || left.pointer) && (left.constant || right.constant);
        return left;
    }
    if (numericType(left) && numericType(right))
        return commonNumericType(left, right);
    return {};
}

void SemanticAnalyzer::observeReturn(D d, E value, Location loc) {
    auto actual = value ? expression(value) : namedType("void");
    auto concrete = [](const auto &self, const Type &t) -> bool {
        if (t.empty() || t.name == "unknown" || t.name == "var" ||
            t.name == "function" || t.name == "range")
            return false;
        return std::all_of(t.args.begin(), t.args.end(), [&](const Type &arg) { return self(self, arg); });
    };
    if (!concrete(concrete, actual))
        throw Diagnostic(loc, "cannot infer the type of this return value; specify an explicit return type");
    if (!actual.reference && !actual.pointer)
        actual.constant = false;
    auto &inferred = pendingReturnTypes.at(d.get());
    if (inferred.empty())
        inferred = actual;
    else {
        auto joined = joinTypes(inferred, actual);
        if (joined.empty() || (joined.reference != inferred.reference && inferred.name != "null") ||
            (joined.reference != actual.reference && actual.name != "null"))
            throw Diagnostic(loc, "incompatible inferred return types '" + typeName(inferred) + "' and '" +
                                      typeName(actual) + "'; specify an explicit return type");
        inferred = joined;
    }
}

void SemanticAnalyzer::declaration(D d, bool member) {
    if (analyzedReturnTypes.contains(d.get()))
        return;
    if (denyUnsafe && d->has("unsafe"))
        throw Diagnostic(d->loc, "unsafe declarations are disabled by --deny-unsafe", "S_UNSAFE_FORBIDDEN");
    validateAnnotations(d);
    if (d->has("static")) {
        if (d->exported && d->kind != Decl::Class)
            throw Diagnostic(d->loc, "static functions and variables cannot be exported");
        if (d->kind != Decl::Class && d->kind != Decl::Function && d->kind != Decl::Variable &&
            !(member && d->kind == Decl::Property))
            throw Diagnostic(d->loc, "static requires a class, function, variable or member property");
        auto owner = context.typeDecl(context.currentClass);
        if (member && owner && owner->kind == Decl::Interface)
            throw Diagnostic(d->loc, "interface members cannot be static");
        if (d->has("__extern") || d->has("virtual") || d->has("override") || d->has("abstract") ||
            (d->kind == Decl::Function && d->has("final")))
            throw Diagnostic(d->loc, "static is incompatible with extern or virtual dispatch modifiers");
    }
    if (d->kind == Decl::TypeAlias) {
        registerSymbol(d, d->type, "typeAlias");
        auto savedParent = parent;
        parent = d;
        withGenerics(d, [&] { type(d->type, d->loc, true); });
        parent = savedParent;
        return;
    }
    if (d->kind == Decl::Import) {
        if (!d->has("__implicit_import"))
            registerSymbol(d, namedType("module"), "module");
        return;
    }
    if (d->kind == Decl::Extern) {
        for (auto f : d->members) {
            if (f->body) {
                const auto abiType = [](Type t, bool result) {
                    if (t.reference || t.nullable || !t.arrays.empty() || !t.args.empty())
                        return false;
                    bool pointer = t.pointer;
                    t.pointer = false;
                    return numericType(t) || (t.name == "void" && (result || pointer));
                };
                if (!f->generics.empty() || !f->errors.empty() || f->has("async") || f->has("inline") ||
                    f->has("comptime") || f->name == "main")
                    throw Diagnostic(f->loc, "extern C definitions require a non-generic native function signature");
                if (!abiType(f->type, true))
                    throw Diagnostic(f->loc, "extern C result must be void, a C scalar or a raw pointer");
                for (auto p : f->params)
                    if (!abiType(p->type, false) || p->initializer || p->has("new"))
                        throw Diagnostic(p->loc, "extern C parameters require C scalars or raw pointers");
            }
            declaration(f);
        }
        return;
    }
    if (record(d)) {
        if (d->has("static")) {
            if (!d->generics.empty() || !d->base.empty() || !d->interfaces.empty())
                throw Diagnostic(d->loc, "static class cannot be generic or inherit");
            for (auto child : d->members)
                if (!child->has("static") && !(child->kind == Decl::Variable && child->has("const")))
                    result.error(child->loc, "static class members must be static or const");
        }
        Type value = namedType(d->name);
        for (auto generic : d->generics)
            value.args.push_back(namedType(generic));
        registerSymbol(d, value);
        auto savedClass = context.currentClass;
        auto savedParent = parent;
        parent = d;
        context.currentClass = context.typeKey(d);
        context.scopes.emplace_back();
        withGenerics(d, [&] {
            const auto checkBase = [&](const std::string &name, const std::string &kind) {
                auto base = typeDeclaration(name);
                if (!record(base))
                    throw Diagnostic(d->loc, "unknown " + kind + " '" + name + "'");
                if (base->has("static"))
                    throw Diagnostic(d->loc, "cannot inherit from a static class");
            };
            if (!d->base.empty())
                checkBase(d->base, "base type");
            for (const auto &interface : d->interfaces)
                checkBase(interface, "interface");
            if (d->kind == Decl::Enum) {
                for (auto variant : d->members) {
                    registerSymbol(variant, value, "enumMember");
                    for (auto p : variant->params)
                        type(p->type, p->loc);
                }
            } else {
                for (auto field : d->members)
                    if (field->kind == Decl::Variable)
                        bind(field, field->type);
                for (auto child : d->members)
                    recover(child->loc, [&] { declaration(child, true); });
            }
        });
        context.scopes.pop_back();
        context.currentClass = savedClass;
        parent = savedParent;
        return;
    }
    if (d->kind == Decl::Variable) {
        type(d->type, d->loc);
        auto value = d->type;
        auto savedInitializer = context.staticFieldInitializer;
        context.staticFieldInitializer |= member && d->has("static");
        if (d->initializer) {
            auto actual = expression(d->initializer, value.name == "var" ? nullptr : &value);
            if (value.name == "var") {
                value = actual;
                if (d->type.constant)
                    value.constant = true;
            } else
                requireAssignment(actual, value, d->initializer, "initializer");
            const auto owner = member ? context.typeDecl(context.currentClass) : D{};
            const bool self = owner && owner->kind == Decl::Class && directSelfReference(d);
            if (member && !self && !context.unsafeDepth && containsBorrow(value) && actual.name != "null")
                throw Diagnostic(d->initializer->loc, "cannot initialize a borrowed field in safe code",
                                 "S_LIFETIME");
        } else if (!d->constructorArgs.empty())
            constructor(value, d->constructorArgs, d->loc);
        else if (record(context.typeDecl(value.name)) && !value.reference && !value.pointer &&
                 !value.nullable && value.arrays.empty() && !(member && context.fieldNeedsInitialization(d)))
            constructor(value, {}, d->loc);
        context.staticFieldInitializer = savedInitializer;
        if (d->has("static") && (containsBorrow(value) || value.name == "function"))
            throw Diagnostic(d->loc, "static variables require owned storage; references, slices and closures are unsupported");
        if (auto declaredType = context.typeDecl(value.name); declaredType && declaredType->has("static"))
            throw Diagnostic(d->loc, "cannot instantiate a static class");
        if (member && context.scopes.back().contains(d->name) &&
            context.scopes.back()[d->name].declaration == d)
            context.scopes.back()[d->name].type = value;
        else
            bind(d, value);
        for (auto &symbol : result.symbols)
            if (symbol.id == result.symbolId(d))
                symbol.type = value;
        return;
    }
    if (d->kind == Decl::Property) {
        type(d->type, d->loc);
        registerSymbol(d, d->type, "property");
        for (auto accessor : d->members) {
            auto f = std::make_shared<Decl>(*accessor);
            f->kind = Decl::Function;
            f->owner = d->owner;
            if (d->has("static"))
                f->modifiers.push_back("static");
            bool getter = f->name == "get";
            f->type = getter ? d->type : namedType("void");
            if (getter && !d->has("static"))
                f->modifiers.push_back("__const_method");
            if (!getter) {
                auto p = std::make_shared<Decl>();
                p->kind = Decl::Variable;
                p->name = f->alias.empty() ? "value" : f->alias;
                p->loc = f->loc;
                p->type = d->type;
                f->params.push_back(p);
            }
            if (f->initializer) {
                auto saved = context.currentFunction;
                context.currentFunction = f;
                context.scopes.emplace_back();
                for (auto p : f->params)
                    bind(p, context.parameterType(p), true);
                auto value = expression(f->initializer);
                if (getter)
                    requireAssignment(value, d->type, f->initializer, "property getter");
                context.scopes.pop_back();
                context.currentFunction = saved;
            } else
                declaration(f, true);
        }
        return;
    }
    if (!callable(d) && d->kind != Decl::Destructor)
        return;
    const bool inferResult = d->type.name == "var";
    if (inferResult && (d->kind != Decl::Function || !d->body || d->has("__extern") ||
                        d->type.reference || d->type.pointer || d->type.constant ||
                        d->type.nullable || !d->type.arrays.empty() || !d->type.args.empty()))
        throw Diagnostic(d->loc, "an inferred return type requires bare 'var' on a Less function definition");
    registerSymbol(d, d->type);
    auto saved = context.currentFunction;
    auto savedParent = parent;
    auto savedNonNull = context.nonnull;
    auto savedCaught = caught;
    context.currentFunction = d;
    parent = d;
    context.nonnull.clear();
    caught.clear();
    context.scopes.emplace_back();
    withGenerics(d, [&] {
        struct PendingReturn {
            std::map<const Decl *, Type> &types;
            const Decl *function;
            ~PendingReturn() {
                if (function)
                    types.erase(function);
            }
        } pending{pendingReturnTypes, inferResult ? d.get() : nullptr};
        if (inferResult)
            pendingReturnTypes.emplace(d.get(), Type{});
        type(d->type, d->loc);
        for (const auto &storage : d->invalidates)
            if (!record(typeDeclaration(storage.name)))
                throw Diagnostic(storage.loc, "invalidates requires a visible record type");
        if (d->has("async")) {
            if (d->type.name != "Task" || d->type.args.size() != 1 || d->type.reference || d->type.pointer)
                throw Diagnostic(d->loc, "async function must return Task<T>");
            if (member && !d->has("static"))
                throw Diagnostic(
                    d->loc, "async instance methods require an explicit owned receiver; use a free function");
            for (auto p : d->params)
                if (containsBorrow(context.parameterType(p)))
                    throw Diagnostic(
                        p->loc, "async parameters must own their values; use new for strings and classes");
        }
        std::set<std::string> errorTypes;
        for (const auto &error : d->errors) {
            type(error, d->loc);
            if (!errorTypes.insert(context.errorTypeKey(error)).second)
                throw Diagnostic(error.loc.file.empty() ? d->loc : error.loc,
                                 "duplicate error type in throws: " + typeName(error));
        }
        if (d->type.name == "this" && (!member || d->has("static")))
            throw Diagnostic(d->loc, "'this' return type requires a non-static instance method");
        for (auto parameter : d->params) {
            type(parameter->type, parameter->loc);
            auto actual = context.parameterType(parameter);
            if (parameter->initializer)
                requireAssignment(expression(parameter->initializer, &actual), actual, parameter->initializer,
                                  "default argument");
            bind(parameter, actual, true);
        }
        if (d->body) {
            auto body = d->body;
            if (d->kind == Decl::Constructor) {
                const auto owner = context.typeDecl(context.currentClass);
                std::size_t prefix = 0;
                if (!body->children.empty()) {
                    auto first = body->children.front();
                    if (first->kind == Statement::Expression && first->expressions.front()->kind == Expr::Call &&
                        first->expressions.front()->children.front()->text == "super")
                        prefix = 1;
                }
                for (auto field : owner->members) {
                    if (!context.fieldNeedsInitialization(field))
                        continue;
                    const auto invalid = [&] {
                        return Diagnostic(d->nameLoc, "initialize field '" + field->name +
                                          "' at the start of this constructor, in field declaration order",
                                          "S_FIELD_INITIALIZATION",
                                          {{field->nameLoc, "Field has no default initializer"}});
                    };
                    if (prefix >= body->children.size())
                        throw invalid();
                    auto item = body->children[prefix];
                    if (item->kind != Statement::Expression)
                        throw invalid();
                    auto assignment = item->expressions.front();
                    if (assignment->kind != Expr::Binary || assignment->text != "=")
                        throw invalid();
                    auto left = assignment->children[0];
                    const bool direct = left->kind == Expr::Name ||
                        (left->kind == Expr::Member && left->children[0]->kind == Expr::Name &&
                         left->children[0]->text == "this");
                    if (!direct || left->text != field->name)
                        throw invalid();
                    expression(left);
                    if (left->resolved != field)
                        throw invalid();
                    auto value = assignment->children[1];
                    requireAssignment(expression(value, &field->type), field->type, value, "field initializer");
                    if (usesConstructorReceiver(value))
                        throw Diagnostic(value->loc, "field initialization cannot use the partially constructed object",
                                         "S_FIELD_INITIALIZATION");
                    d->fieldInitializers.emplace_back(field, value);
                    ++prefix;
                }
                if (!d->fieldInitializers.empty()) {
                    body = std::make_shared<Statement>(*body);
                    const auto first = prefix - d->fieldInitializers.size();
                    body->children.erase(body->children.begin() + first, body->children.begin() + prefix);
                }
            }
            statement(body, false);
            if (inferResult) {
                auto &inferred = pendingReturnTypes.at(d.get());
                if (inferred.name == "null")
                    throw Diagnostic(d->loc, "cannot infer a return type from null alone; specify an explicit return type");
                d->type = inferred.empty() ? namedType("void") : inferred;
                analyzedReturnTypes.insert(d.get());
                for (auto &symbol : result.symbols)
                    if (symbol.declaration == d)
                        symbol.type = d->type;
            }
            auto returned = d->has("async") ? d->type.args[0] : d->type;
            if (!returned.empty() && returned.name != "void" && returned.name != "this" &&
                !d->has("__returns_this") && d->kind != Decl::Constructor && d->kind != Decl::Destructor) {
                std::function<bool(S)> breaks = [&](S s) {
                    if (s->kind == Statement::Break)
                        return true;
                    if (s->kind == Statement::While || s->kind == Statement::For ||
                        s->kind == Statement::ForEach)
                        return false;
                    for (auto child : s->children)
                        if (breaks(child))
                            return true;
                    return false;
                };
                std::function<bool(S)> falls = [&](S s) {
                    if (s->kind == Statement::Return || s->kind == Statement::Throw || panics(s))
                        return false;
                    if (s->kind == Statement::Block) {
                        for (auto child : s->children)
                            if (!falls(child))
                                return false;
                        return true;
                    }
                    if (s->kind == Statement::Unsafe)
                        return falls(s->children[0]);
                    if (s->kind == Statement::If)
                        return s->children.size() != 2 || falls(s->children[0]) || falls(s->children[1]);
                    if (s->kind == Statement::Try)
                        return falls(s->children[0]) ||
                               std::any_of(s->children.begin() + 1, s->children.end(),
                                           [&](S handler) { return falls(handler->children[0]); });
                    if (s->kind == Statement::While || s->kind == Statement::For) {
                        auto condition = s->expressions.empty() ? E{} : s->expressions[0];
                        bool forever = !condition || (condition->kind == Expr::Literal &&
                                                      (condition->text == "true" || condition->text == "1"));
                        auto body = s->children[s->kind == Statement::For ? 1 : 0];
                        return !forever || breaks(body);
                    }
                    if (s->kind == Statement::Switch) {
                        bool exhaustive = false;
                        std::set<std::string> variants;
                        for (auto arm : s->children) {
                            if (arm->flag)
                                exhaustive = true;
                            else if (arm->expressions.size() == 1) {
                                auto pattern = arm->expressions[0];
                                if (pattern->kind == Expr::Call)
                                    pattern = pattern->children[0];
                                variants.insert(pattern->text);
                            }
                            for (auto body : arm->children)
                                if (falls(body))
                                    return true;
                        }
                        auto type = context.typeDecl(s->expressions[0]->checkedType.name);
                        if (type && type->kind == Decl::Enum) {
                            bool covered = true;
                            for (auto member : type->members)
                                covered &= variants.contains(member->name);
                            exhaustive |= covered;
                        }
                        return !exhaustive;
                    }
                    return true;
                };
                if (falls(d->body))
                    throw Diagnostic(
                        d->loc, "control reaches end of a non-void function; return a value on every path");
            }
        }
    });
    context.scopes.pop_back();
    context.currentFunction = saved;
    parent = savedParent;
    context.nonnull = savedNonNull;
    caught = savedCaught;
}
void SemanticAnalyzer::run() {
    result.modules = &context.modules;
    context.prepare();
    context.analyzing = true;
    for (auto &module : context.modules) {
        context.currentModule = module.name;
        context.currentClass.clear();
        context.currentFunction.reset();
        context.nonnull.clear();
        context.scopes.clear();
        context.scopes.emplace_back();
        for (auto d : module.declarations)
            if (d->kind == Decl::Variable) {
                context.bind(d->name, {d->type, false, false, false, false}, d->loc);
                context.symbol(d->name)->declaration = d;
            }
        for (auto d : module.declarations)
            recover(d->loc, [&] {
                if (d->kind == Decl::Variable) {
                    context.scopes.back().erase(d->name);
                    declaration(d);
                } else
                    declaration(d);
            });
    }
    context.scopes.clear();
    context.currentClass.clear();
    context.currentFunction.reset();
    context.nonnull.clear();
    context.analyzing = false;
    if (!result.hasErrors()) {
        std::set<std::string> used;
        for (const auto &reference : result.expressions)
            if (!reference.target.empty())
                used.insert(reference.target);
        for (auto d : unusedCandidates)
            if (!explicitlyCaptured.contains(d.get()) && !used.contains(result.symbolId(d)))
                result.warning(d->nameLoc, "unused local variable '" + d->name + "'", "W_UNUSED_LOCAL");
    }
}
} // namespace less
