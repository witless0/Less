#pragma once
#include "compiler.hpp"
#include <array>
#include <iosfwd>

namespace less {
struct IRInstruction {
    std::string op, target, type;
    std::vector<int> operands;
    Location loc;
    int result = -1;
    std::array<int, 2> predecessors{-1, -1};
};
struct IRBorrowEvent {
    const Decl *destination;
    E source;
    Location loc;
};
struct IRBlock {
    std::vector<IRInstruction> code;
    std::vector<IRBorrowEvent> borrows;
    std::vector<int> successors;
    // Type labels for the exceptional suffix of successors.
    std::vector<std::string> errors;
    std::string terminator;
    int operand = -1;
};
struct LLVMFunction {
    D declaration;
    std::string name;
    std::vector<std::string> parameters;
};
void emitLLVMFunction(std::ostream &out, const LLVMFunction &function, const std::vector<IRBlock> &blocks,
                      const std::map<std::string, LLVMFunction> &functions,
                      const std::set<std::string> &staticVariables, std::set<std::string> &arithmetic);
void emitLLVMDeclaration(std::ostream &out, const LLVMFunction &function);
void emitLLVMArithmetic(std::ostream &out, const std::set<std::string> &arithmetic, bool declareAbort);
} // namespace less
