#pragma once
#include "compiler.hpp"
#include <functional>
#include <optional>

namespace less {
struct SemanticSymbol {
    D declaration;
    Type type;
    std::string id, parent, module, kind;
    Location scopeStart, scopeEnd;
};
struct SemanticExpression {
    E expression;
    Type type;
    std::string target;
    bool deferred = false;
};
struct ErrorFix {
    std::vector<std::string> types;
    std::map<std::string, std::set<std::string>> imports;
    Location beforeStatement, functionName, afterTryHandler, awaitReceiver;
};
struct SemanticIssue {
    Location loc;
    std::string message, code;
    int severity = 1;
    ErrorFix errorFix;
    std::size_t width = 1;
    std::vector<DiagnosticNote> notes;
};
struct Analysis {
    std::vector<Module> *modules = nullptr;
    std::vector<SemanticSymbol> symbols;
    std::vector<SemanticExpression> expressions;
    std::vector<SemanticIssue> diagnostics;
    std::map<std::string, std::string> sources;
    bool complete = true;
    std::string symbolId(D declaration) const;
    void error(Location loc, const std::string &message, const std::string &code = "S_TYPE",
               ErrorFix fix = {}, std::size_t width = 1, std::vector<DiagnosticNote> notes = {});
    void warning(Location loc, const std::string &message, const std::string &code, ErrorFix fix = {});
    bool hasErrors() const;
    std::string json() const;

  private:
    void issue(Location loc, const std::string &message, const std::string &code, int severity,
               ErrorFix fix = {}, std::size_t width = 1, std::vector<DiagnosticNote> notes = {});
};
std::string typeName(const Type &type);
bool numericType(const Type &type);
struct IntegerLiteral {
    unsigned long long magnitude;
    bool negative;
};
std::optional<IntegerLiteral> integerLiteral(E expression);
Type commonNumericType(const Type &left, const Type &right);

std::string typedIR(Analysis &analysis, bool serialize);
std::string llvmIR(Analysis &analysis, bool optimize = true);
std::string dependencyJson(const std::vector<Module> &modules);
void diagnoseWarnings(Analysis &analysis, const Module &module);

class SemanticAnalyzer {
    Emitter &context;
    Analysis &result;
    std::vector<std::map<std::string, D>> generics;
    std::set<const Decl *> registered;
    std::unordered_map<const Expr *, std::size_t> expressionIndices;
    std::vector<bool> unsafeUses;
    std::vector<D> unusedCandidates;
    std::set<const Decl *> explicitlyCaptured;
    std::map<const Decl *, Type> pendingReturnTypes;
    std::set<const Decl *> analyzedReturnTypes;
    D parent;
    bool lambdaBody = false;
    bool denyUnsafe;
    std::vector<Type> lambdaReturns;
    int loopDepth = 0;
    std::set<std::string> caught;
    S enclosingStatement, protectedTry;
    void checkErrors(const std::vector<Type> &, Location, std::size_t width, const std::string &operation,
                     E site = {});
    Type expression(E value, const Type *expected = nullptr, bool allowTypeReceiver = false);
    void statement(S value, bool newScope = true);
    void declaration(D value, bool member = false);
    void inferReturnType(D declaration, Location callSite);
    void observeReturn(D declaration, E value, Location loc);
    Type joinTypes(Type left, Type right);
    void registerSymbol(D declaration, Type type, const std::string &kind = "");
    void bind(D declaration, Type type, bool parameter = false);
    void type(const Type &type, Location loc, bool allowStaticClass = false);
    bool instanceContext() const;
    void checkMemberReceiver(D declaration, E receiver, Location loc);
    bool dependent(const Type &type) const;
    bool containsBorrow(const Type &type) const;
    bool assignable(const Type &actual, const Type &expected, E value = nullptr);
    void requireAssignment(const Type &actual, const Type &expected, E value, const std::string &purpose);
    D name(const std::string &name) const;
    D typeDeclaration(const std::string &name) const;
    D moduleMember(const std::string &alias, const std::string &name) const;
    D moduleAlias(const std::string &alias) const;
    void access(D declaration, Location loc);
    void reference(E expression, D declaration, Type type, bool deferred = false);
    Type call(E value, const Type *expected);
    Type reflectionCall(E value);
    void validateAnnotations(D declaration);
    void expandTypeLoop(S statement);
    D resolveOperator(E value, const std::string &op, const Type &receiver, const std::vector<E> &arguments);
    Type memoryCall(E value, D declaration);
    Type constructor(Type type, const std::vector<E> &arguments, Location loc);
    Type builtin(E value, Type receiver, const std::vector<E> &arguments);
    Type switchStatement(S value, bool expressionMode);
    void withGenerics(D declaration, const std::function<void()> &body);
    void recover(Location loc, const std::function<void()> &body);
    void withUnsafe(Location loc, const std::function<void()> &body);
    void requireUnsafe(Location loc, const std::string &message);

  public:
    SemanticAnalyzer(Emitter &context, Analysis &result, bool denyUnsafe = false)
        : context(context), result(result), denyUnsafe(denyUnsafe) {}
    void run();
};
} // namespace less
