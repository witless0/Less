#include "ir.hpp"
#include "semantic.hpp"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <ostream>

namespace less {
namespace {
std::string scalarType(std::string_view type, Location loc) {
    if (type.starts_with("const "))
        type.remove_prefix(6);
    if (type == "int" || type == "i32")
        return "i32";
    if (type == "bool")
        return "i1";
    if (type == "void")
        return "void";
    throw Diagnostic(loc, "LLVM backend does not support type '" + std::string(type) + "'");
}
bool zeroExtend(D declaration, const std::string &type) {
    return declaration->has("__extern") && type == "i1";
}

std::string integerLiteral(std::string text, Location loc) {
    std::erase(text, '_');
    std::string_view digits(text);
    int base = 10;
    if (digits.starts_with("0x") || digits.starts_with("0b")) {
        base = digits[1] == 'x' ? 16 : 2;
        digits.remove_prefix(2);
    }
    std::int32_t value = 0;
    auto end = digits.data() + digits.size();
    auto parsed = std::from_chars(digits.data(), end, value, base);
    if (parsed.ptr != end || parsed.ec != std::errc())
        throw Diagnostic(loc, "LLVM backend requires an integer literal in the signed 32-bit range");
    return std::to_string(value);
}

struct Value {
    std::string type, name;
    std::string typed() const {
        return type + " " + name;
    }
};

class ScalarEmitter {
    std::ostream &out;
    const LLVMFunction &function;
    const std::map<std::string, LLVMFunction> &functions;
    std::set<std::string> &arithmetic;
    std::map<std::string, Value> slots;
    std::map<int, Value> values;
    int next = 0;

    std::string temporary() {
        return "%t" + std::to_string(next++);
    }
    [[noreturn]] void unsupported(Location loc, const std::string &feature) const {
        throw Diagnostic(loc, "LLVM backend does not support " + feature);
    }
    Value operand(int id, Location loc) const {
        auto found = values.find(id);
        if (found == values.end())
            unsupported(loc, "this value");
        return found->second;
    }
    Value convert(Value value, const std::string &type, Location loc) {
        if (value.type == type)
            return value;
        auto name = temporary();
        if (value.type == "i32" && type == "i1")
            out << "  " << name << " = icmp ne " << value.typed() << ", 0\n";
        else if (value.type == "i1" && type == "i32")
            out << "  " << name << " = zext " << value.typed() << " to i32\n";
        else
            unsupported(loc, "conversion from " + value.type + " to " + type);
        return {type, name};
    }
    const Value &slot(const std::string &key, Location loc) const {
        auto found = slots.find(key);
        if (found == slots.end())
            unsupported(loc, "non-local storage");
        return found->second;
    }
    void addSlot(const std::string &key, const std::string &type, Location loc) {
        if (key.empty() || type == "void")
            unsupported(loc, "this variable");
        auto [position, added] = slots.try_emplace(key, Value{type, "%s" + std::to_string(slots.size())});
        if (added)
            out << "  " << position->second.name << " = alloca " << type << '\n';
    }
    void store(const Value &destination, Value value, Location loc) {
        value = convert(std::move(value), destination.type, loc);
        out << "  store " << value.typed() << ", ptr " << destination.name << '\n';
    }
    void instruction(const IRInstruction &i) {
        const auto type = scalarType(i.type, i.loc);
        const auto result = "%v" + std::to_string(i.result);
        if (i.op == "literal") {
            auto literal = type == "i1" ? i.target : integerLiteral(i.target, i.loc);
            values.emplace(i.result, Value{type, literal});
            return;
        }
        if (i.op == "convert") {
            values.emplace(i.result, convert(operand(i.operands.front(), i.loc), type, i.loc));
            return;
        }
        if (i.op == "phi") {
            const auto left = operand(i.operands[0], i.loc);
            const auto right = operand(i.operands[1], i.loc);
            if (left.type != type || right.type != type || type == "void")
                unsupported(i.loc, "these conditional operands");
            out << "  " << result << " = phi " << type << " [ " << left.name << ", %bb"
                << i.predecessors[0] << " ], [ " << right.name << ", %bb" << i.predecessors[1] << " ]\n";
            values.emplace(i.result, Value{type, result});
            return;
        }
        if (i.op == "write") {
            const auto &destination = slot(i.target, i.loc);
            auto value =
                i.operands.front() < 0 ? Value{destination.type, "0"} : operand(i.operands.front(), i.loc);
            store(destination, value, i.loc);
            return;
        }
        if (i.op == "read") {
            const auto &source = slot(i.target, i.loc);
            out << "  " << result << " = load " << source.type << ", ptr " << source.name << '\n';
        } else if (i.op == "call") {
            auto found = functions.find(i.target);
            if (found == functions.end() || i.operands.size() != found->second.parameters.size())
                unsupported(i.loc, "this call or its default arguments");
            const auto &callee = found->second;
            std::vector<Value> args;
            for (std::size_t n = 0; n < i.operands.size(); ++n) {
                auto p = callee.declaration->params[n];
                args.push_back(
                    convert(operand(i.operands[n], i.loc), scalarType(typeName(p->type), p->loc), i.loc));
            }
            out << "  ";
            if (type != "void")
                out << result << " = ";
            out << "call " << (zeroExtend(callee.declaration, type) ? "zeroext " : "") << type << " @"
                << callee.name << '(';
            for (std::size_t n = 0; n < args.size(); ++n)
                out << (n ? ", " : "") << args[n].type
                    << (zeroExtend(callee.declaration, args[n].type) ? " zeroext " : " ") << args[n].name;
            out << ")\n";
        } else if (i.op.starts_with("eval ") && i.operands.size() == 1) {
            auto argument = operand(i.operands.front(), i.loc);
            if (i.op == "eval !") {
                argument = convert(argument, "i1", i.loc);
                out << "  " << result << " = xor " << argument.typed() << ", true\n";
            } else if ((i.op == "eval +" || i.op == "eval -" || i.op == "eval ~") && type == "i32") {
                argument = convert(argument, type, i.loc);
                const auto operation = i.op == "eval ~" ? "xor i32 -1, " : i.op == "eval +" ? "add i32 0, " : "sub i32 0, ";
                out << "  " << result << " = " << operation
                    << argument.name << '\n';
            } else
                unsupported(i.loc, i.op);
        } else if (i.op.starts_with("eval ") && i.operands.size() == 2) {
            static const std::map<std::string, std::string> operators{
                {"+", "add"},      {"-", "sub"},       {"*", "mul"},      {"&", "and"},
                {"|", "or"},       {"^^", "xor"},      {"==", "icmp eq"}, {"!=", "icmp ne"},
                {"<", "icmp slt"}, {"<=", "icmp sle"}, {">", "icmp sgt"}, {">=", "icmp sge"},
                {"/", "sdiv"}, {"%", "srem"}, {"<<", "shl"}, {">>", "ashr"}, {"^", "pow"}};
            auto operation = operators.find(i.op.substr(5));
            if (operation == operators.end())
                unsupported(i.loc, i.op);
            auto left = convert(operand(i.operands[0], i.loc), "i32", i.loc);
            auto right = convert(operand(i.operands[1], i.loc), "i32", i.loc);
            const bool comparison = operation->second.starts_with("icmp");
            if (type != (comparison ? "i1" : "i32"))
                unsupported(i.loc, i.op + " for " + type);
            if (operation->second == "pow" && (right.name == "0" || right.name == "1")) {
                values.emplace(i.result, Value{type, right.name == "0" ? "1" : left.name});
                return;
            }
            if (operation->second == "pow" && (right.name == "2" || right.name == "3")) {
                const auto square = right.name == "2" ? result : temporary();
                out << "  " << square << " = mul " << left.typed() << ", " << left.name << '\n';
                if (right.name == "3")
                    out << "  " << result << " = mul " << left.typed() << ", " << square << '\n';
                values.emplace(i.result, Value{type, result});
                return;
            }
            static const std::set<std::string> checked{"sdiv", "srem", "shl", "ashr", "pow"};
            if (checked.contains(operation->second)) {
                arithmetic.insert(operation->second);
                out << "  " << result << " = call i32 @less." << operation->second
                    << '(' << left.typed() << ", " << right.typed() << ")\n";
            } else
                out << "  " << result << " = " << operation->second << ' ' << left.typed() << ", "
                    << right.name << '\n';
        } else
            unsupported(i.loc, i.op);
        if (type != "void")
            values.emplace(i.result, Value{type, result});
    }

  public:
    ScalarEmitter(std::ostream &out, const LLVMFunction &function,
                  const std::map<std::string, LLVMFunction> &functions, std::set<std::string> &arithmetic)
        : out(out), function(function), functions(functions), arithmetic(arithmetic) {}

    void emit(const std::vector<IRBlock> &blocks, const std::set<std::string> &staticVariables) {
        const auto d = function.declaration;
        const auto result = scalarType(typeName(d->type), d->loc);
        out << "define " << (function.name == "main" || d->has("__extern") ? "" : "internal ")
            << (zeroExtend(d, result) ? "zeroext " : "") << result << " @" << function.name
            << '(';
        for (std::size_t n = 0; n < d->params.size(); ++n) {
            auto p = d->params[n];
            auto type = scalarType(typeName(p->type), p->loc);
            if (type == "void")
                unsupported(p->loc, "void parameters");
            out << (n ? ", " : "") << type << (zeroExtend(d, type) ? " zeroext" : "") << " %p" << n;
        }
        out << ") {\nentry:\n";
        for (std::size_t n = 0; n < d->params.size(); ++n) {
            auto p = d->params[n];
            addSlot(function.parameters[n], scalarType(typeName(p->type), p->loc), p->loc);
        }
        // Emit definitions from both arms before their merge, including nested conditionals.
        std::vector<bool> seen(blocks.size(), false);
        std::vector<int> pending{0}, order;
        while (!pending.empty()) {
            const int entry = pending.back();
            pending.pop_back();
            if (entry < 0) {
                order.push_back(~entry);
                continue;
            }
            if (seen[entry])
                continue;
            seen[entry] = true;
            pending.push_back(~entry);
            const auto &b = blocks[entry];
            if (b.terminator == "loop" && b.operand < 0)
                pending.push_back(b.successors.front());
            else
                pending.insert(pending.end(), b.successors.begin(), b.successors.end());
        }
        std::reverse(order.begin(), order.end());
        for (int n : order)
            for (const auto &i : blocks[n].code)
                if (i.op == "write") {
                    if (staticVariables.contains(i.target))
                        unsupported(i.loc, "static variables");
                    addSlot(i.target, scalarType(i.type, i.loc), i.loc);
                }
        for (std::size_t n = 0; n < d->params.size(); ++n) {
            const auto &p = slot(function.parameters[n], d->loc);
            store(p, {p.type, "%p" + std::to_string(n)}, d->loc);
        }
        out << "  br label %bb0\n";
        for (int n : order) {
            const auto &b = blocks[n];
            out << "bb" << n << ":\n";
            for (const auto &i : b.code)
                instruction(i);
            if (b.terminator == "jump" || (b.terminator == "loop" && b.operand < 0))
                out << "  br label %bb" << b.successors.front() << '\n';
            else if (b.terminator == "branch" || b.terminator == "loop") {
                auto condition = convert(operand(b.operand, d->loc), "i1", d->loc);
                out << "  br " << condition.typed() << ", label %bb" << b.successors[0] << ", label %bb"
                    << b.successors[1] << '\n';
            } else if (b.terminator == "return" && b.operand >= 0) {
                auto returned = convert(operand(b.operand, d->loc), result, d->loc);
                out << "  ret " << returned.typed() << '\n';
            } else if (result == "void" && (b.terminator == "return" || b.terminator.empty()))
                out << "  ret void\n";
            else
                unsupported(d->loc, b.terminator.empty() ? "a non-void fallthrough" : b.terminator);
        }
        out << "}\n";
    }
};
} // namespace

void emitLLVMFunction(std::ostream &out, const LLVMFunction &function, const std::vector<IRBlock> &blocks,
                      const std::map<std::string, LLVMFunction> &functions,
                      const std::set<std::string> &staticVariables, std::set<std::string> &arithmetic) {
    ScalarEmitter(out, function, functions, arithmetic).emit(blocks, staticVariables);
}
void emitLLVMDeclaration(std::ostream &out, const LLVMFunction &function) {
    const auto d = function.declaration;
    const auto result = scalarType(typeName(d->type), d->loc);
    out << "declare " << (zeroExtend(d, result) ? "zeroext " : "") << result << " @" << function.name << '(';
    for (std::size_t i = 0; i < d->params.size(); ++i) {
        const auto p = d->params[i];
        const auto type = scalarType(typeName(p->type), p->loc);
        out << (i ? ", " : "") << type << (zeroExtend(d, type) ? " zeroext" : "");
    }
    out << ")\n";
}
void emitLLVMArithmetic(std::ostream &out, const std::set<std::string> &arithmetic, bool declareAbort) {
    if (arithmetic.empty())
        return;
    if (declareAbort)
        out << "declare void @abort() noreturn\n";
    for (const auto &operation : arithmetic) {
        const bool shift = operation == "shl" || operation == "ashr";
        const auto check = shift ? "icmp uge i32 %right, 32" :
                           operation == "pow" ? "icmp slt i32 %right, 0" : "icmp eq i32 %right, 0";
        out << "define internal i32 @less." << operation << "(i32 %left, i32 %right) {\n"
            << "entry:\n  %invalid = " << check << "\n  br i1 %invalid, label %trap, label %valid\n"
            << "trap:\n  call void @abort()\n  unreachable\nvalid:\n";
        if (shift) {
            out << "  %result = " << operation << " i32 %left, %right\n  ret i32 %result\n}\n";
            continue;
        }
        if (operation == "pow") {
            out << "  br label %loop\nloop:\n"
                   "  %exp = phi i32 [ %right, %valid ], [ %half, %body ]\n"
                   "  %base = phi i32 [ %left, %valid ], [ %square, %body ]\n"
                   "  %acc = phi i32 [ 1, %valid ], [ %next, %body ]\n"
                   "  %done = icmp eq i32 %exp, 0\n  br i1 %done, label %exit, label %body\n"
                   "body:\n  %odd = trunc i32 %exp to i1\n  %product = mul i32 %acc, %base\n"
                   "  %next = select i1 %odd, i32 %product, i32 %acc\n"
                   "  %square = mul i32 %base, %base\n  %half = lshr i32 %exp, 1\n"
                   "  br label %loop\nexit:\n  ret i32 %acc\n}\n";
            continue;
        }
        // Widening also defines MIN / -1 and MIN % -1 before narrowing to i32.
        out << "  %a = sext i32 %left to i64\n  %b = sext i32 %right to i64\n  %wide = "
            << operation << " i64 %a, %b\n  %result = trunc i64 %wide to i32\n  ret i32 %result\n}\n";
    }
}
} // namespace less
