#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace less {
struct Location {
    std::string file;
    int line = 1, column = 1;
};
struct DiagnosticNote {
    Location location;
    std::string message;
};
struct Diagnostic : std::runtime_error {
    Location location;
    std::string code;
    std::vector<DiagnosticNote> notes;
    Diagnostic(Location p, const std::string &message, std::string diagnosticCode = {},
               std::vector<DiagnosticNote> related = {})
        : std::runtime_error(message), location(std::move(p)), code(std::move(diagnosticCode)),
          notes(std::move(related)) {}
};
enum class TokenKind { Name, Number, String, Character, Interpolation, Symbol, End };
struct UnsafeScope {
    int &depth;
    explicit UnsafeScope(int &value) : depth(value) {
        ++depth;
    }
    ~UnsafeScope() {
        --depth;
    }
    UnsafeScope(const UnsafeScope &) = delete;
    UnsafeScope &operator=(const UnsafeScope &) = delete;
};
struct Token {
    TokenKind kind;
    std::string text;
    Location loc;
};
std::vector<Token> lex(const std::string &source, const std::string &path);
bool reserved(const std::string &name);
bool inferredExtent(std::string_view dimension);
struct Type {
    Location loc;
    std::string name;
    std::string aliasModule, aliasName;
    // Only needed when modules declare distinct records with the same name.
    std::string recordFile;
    std::vector<Type> args;
    std::vector<Type> taskErrors;
    // From inner to outer: empty = vector, ".." = slice, number = fixed array.
    std::vector<std::string> arrays;
    bool reference = false, constant = false, nullable = false, pointer = false;
    // Native template substitutions distinguish an owner reference from its object.
    bool object = false, ownerReference = false;
    bool empty() const {
        return name.empty();
    }
};
struct Expr;
struct Statement;
struct Decl;
using E = std::shared_ptr<Expr>;
using S = std::shared_ptr<Statement>;
using D = std::shared_ptr<Decl>;
struct ErrorEffect {
    std::string key, display;
};
struct AnnotationUse {
    Location loc;
    std::string name, qualifier;
    std::vector<E> arguments, values;
    D declaration;
};
struct Expr {
    enum Kind {
        Literal,
        Name,
        Unary,
        Binary,
        Conditional,
        Call,
        Member,
        Index,
        Slice,
        Tuple,
        InitializerList,
        Lambda,
        New,
        Cast,
        Sizeof,
        Offsetof,
        Switch
    } kind;
    Location loc;
    Location nameLoc;
    std::string text;
    TokenKind literalKind = TokenKind::Number;
    std::vector<E> children;
    Type type;
    Type checkedType;
    std::vector<ErrorEffect> errorEffects;
    std::vector<D> reflectedDeclarations;
    std::vector<E> reflectedValues;
    std::string reflection;
    D resolved;
    bool checkedReturnProvenance = false;
    bool typeChecked = false, resolvedExtension = false;
    bool owningUpcast = false;
    std::vector<Type> typeArgs;
    std::vector<D> params;
    std::vector<std::string> captures;
    S body;
    bool flag = false, scopeAccess = false;
};
// Borrow summaries belong to the lowered declaration that owns the body.
D borrowDeclaration(D declaration);
E borrowArgument(const E &call, int parameter);
bool directSelfReference(const D &field);

struct Statement {
    enum Kind {
        Block,
        Variable,
        Expression,
        If,
        While,
        For,
        ForEach,
        Return,
        Break,
        Continue,
        Unsafe,
        Defer,
        Switch,
        Throw,
        Try,
        Catch
    } kind;
    Location loc, closingBrace;
    std::vector<S> children;
    std::vector<E> expressions;
    D declaration;
    ErrorEffect errorEffect;
    std::vector<std::string> names;
    std::vector<Location> nameLocations;
    // try: children[0] is the protected block, remaining children are catch clauses.
    // switch: expressions[0] is subject; children are arms, each has patterns in expressions.
    bool flag = false, typeIteration = false;
};
struct Decl {
    enum Kind {
        Variable,
        Function,
        Struct,
        Class,
        Interface,
        Enum,
        Import,
        Extern,
        Extension,
        Constructor,
        Destructor,
        Operator,
        Property,
        TypeAlias,
        Delegation
    } kind;
    Location loc;
    Location nameLoc;
    Location nativeSymbolLoc;
    D origin;
    std::string name, base, alias, owner, nativeModule, nativeSymbol;
    std::string importQualifier;
    std::string nativeName() const;
    std::string delegatedMethod;
    Type type;
    std::vector<std::string> modifiers, generics, interfaces, importedNames;
    std::vector<Type> errors, invalidates;
    std::vector<Type> resolvedTypeArgs;
    std::vector<std::string> extentParameters;
    std::vector<std::string> annotationTargets;
    std::vector<AnnotationUse> annotations;
    std::vector<int> borrowedParameters;
    std::size_t extensionGenericCount = 0;
    std::vector<D> params, members;
    E initializer;
    std::vector<E> constructorArgs;
    std::vector<std::pair<D, E>> fieldInitializers;
    S body;
    bool exported = false, wildcard = false;
    std::string alignment;
    bool has(const std::string &s) const;
};
struct Module {
    std::string path, name;
    std::vector<D> declarations;
};

class Parser {
    std::vector<Token> tokens;
    std::size_t pos = 0; 
    std::vector<std::pair<std::size_t, std::string>> splitTokens;
    void rewind(std::size_t position, std::size_t splits);
    const Token &peek(std::size_t ahead = 0) const;
    bool at(const std::string &) const;
    Token take();
    bool accept(const std::string &);
    Token expect(const std::string &);
    Token identifier();
    void greater();
    [[noreturn]] void fail(const std::string &) const;
    std::vector<std::string> modifiers();
    Type type(bool allowPostfixReference = true);
    std::vector<Type> typeArguments();
    std::vector<std::string> genericParameters();
    std::vector<Type> throwsClause();
    std::vector<Type> invalidationClause();
    std::vector<D> parameters();
    std::vector<AnnotationUse> annotations();
    D declaration(const std::string &enclosing = "", bool cAbi = false);
    D variable(bool semicolon = true);
    bool looksLikeVariable();
    S block();
    S catchClause();
    S statement();
    S switchBody(E subject);
    E expression(int minimum = 0);
    E prefix();
    E postfix(E);
    E primary();
    E lambda(std::vector<std::string> captures);
    std::vector<E> arguments(const std::string &end = ")");

  public:
    explicit Parser(std::vector<Token> t) : tokens(std::move(t)) {}
    std::vector<D> program();
    E parseExpression();
};

struct Symbol {
    Type type;
    bool moved = false, parameter = false, borrowed = false, local = true;
    std::string origin;
    int depth = 0;
    D declaration;
    std::set<std::string> borrowSources;
    Location borrowLocation;
    void mergeFlow(const Symbol &other) {
        moved |= other.moved;
        borrowSources.insert(other.borrowSources.begin(), other.borrowSources.end());
        if (borrowLocation.file.empty())
            borrowLocation = other.borrowLocation;
    }
    Symbol(Type t = {}, bool m = false, bool p = false, bool b = false, bool l = true, std::string o = "",
           int d = 0)
        : type(std::move(t)), moved(m), parameter(p), borrowed(b), local(l), origin(std::move(o)), depth(d) {}
};
class Emitter {
    friend class SemanticAnalyzer;
    std::vector<Module> &modules;
    std::vector<D> visibleReflectionDeclarations() const;
    std::string reflectionCall(E);
    bool usesInstances = false;
    std::set<const Decl *> owningBaseClasses;
    std::unordered_map<std::string, D> types;
    std::unordered_map<std::string, std::vector<D>> ambiguousRecords;
    std::vector<std::pair<std::string, D>> aliases;
    std::set<std::string> functions;
    std::unordered_map<std::string, D> extensions;
    using ScopeState = std::vector<std::unordered_map<std::string, Symbol>>;
    ScopeState scopes;
    std::vector<ScopeState> exceptionalScopes;
    struct BorrowUses {
        std::unordered_map<const Decl *, std::size_t> remaining;
        std::set<const Decl *> locals;
        std::set<const Decl *> pinned;
        std::set<std::string> capturedNames;
    };
    std::vector<BorrowUses> borrowUses;
    std::string currentClass, currentModule;
    D currentFunction;
    int unique = 0, unsafeDepth = 0, loopDepth = 0;
    bool usesTaskRuntime = false;
    std::vector<std::string> continueTargets;
    std::vector<std::string> genericNames;
    std::vector<std::map<std::string, std::string>> nativeGenerics;
    std::vector<std::pair<std::string, S>> catches;
    std::set<std::string> nonnull;
    std::string thisExpression = "(*this)";
    std::string pending;
    bool prepared = false;
    bool analyzing = false;
    bool staticFieldInitializer = false;
    void prepare();
    void prepareTypes();
    std::string typeKey(D) const;
    D aliasDecl(const std::string &, const std::string &module = "") const;
    Type expandAlias(Type, const std::set<std::string> &parameters = {}, const std::string &module = "") const;
    D memoryFunction(E);
    D moduleImport(const std::string &) const;
    D moduleImport(E);
    D moduleExport(D, const std::string &) const;
    std::string memoryCall(E);
    Symbol *symbol(const std::string &);
    D typeDecl(const std::string &) const;
    D recordInModule(const std::string &name, const std::string &module) const;
    D typeRecord(const Type &) const;
    bool fieldNeedsInitialization(D) const;
    D baseClass(D) const;
    int classBaseDistance(const Type &actual, const Type &target) const;
    D typeQualifier(E);
    bool classType(const Type &) const;
    bool nullableClassBorrow(const Type &) const;
    Type parameterType(D parameter) const;
    std::vector<D> visibleFunctions(const std::string &, const std::string &alias = "") const;
    std::vector<D> memberFunctions(const Type &, const std::string &) const;
    D resolveCall(E, bool *extension = nullptr, const Type *expected = nullptr);
    D selectOverload(const std::vector<D> &, const std::vector<E> &, const std::vector<Type> &, const Type &,
                     Location, const Type *expected = nullptr);
    void validateOverloads(const std::vector<D> &);
    void prepareComposition();
    D findMember(const Type &receiver, const std::string &name) const;
    Type thisReturnType(D method, const Type &receiver = {}) const;
    bool temporaryThisBorrow(E);
    bool temporaryNullableBorrow(E);
    Type infer(E);
    std::string cppType(Type, bool object = false);
    std::string errorTypeKey(Type);
    std::string taskCppType(const std::string &payload);
    std::string expression(E, bool consume = false);
    std::string call(E);
    std::string operatorCall(D method, E receiver, const std::vector<E> &arguments, Location loc);
    std::string statement(S);
    std::string block(S, bool scope = true);
    std::string declaration(D, bool member = false, bool prototype = false);
    std::string record(D);
    std::string enumeration(D);
    std::string parameters(D, bool defaults = true);
    std::string resultType(D);
    std::string payloadResultType(D);
    std::string templatePrefix(D);
    std::string errorTransfer(const std::string &error, const Location &);
    std::string switchCode(S, bool expressionMode);
    void bind(const std::string &, Symbol, Location);
    void checkEscapes(E, Location);
    void checkStorageMutation(E, Location);
    bool borrowMayBeUsed(const Symbol &) const;
    using LocalBorrowOrigins = std::unordered_map<const Decl *, std::set<std::string>>;
    std::set<std::string> storageRoots(E, const LocalBorrowOrigins *locals = nullptr);
    void mergePossibleBorrowAssignments(S);
    void checkBorrowedOwner(const std::string &, Location, const std::string &operation);
    std::string consume(E, const Type &target);
    std::string initializerList(E, Type target);
    std::string constructorArgument(E);
    std::vector<std::string> constructorArguments(Type, const std::vector<E> &);
    [[noreturn]] void unsupported(Location, const std::string &);

  public:
    explicit Emitter(std::vector<Module> &m) : modules(m) {}
    bool testMode = false;
    std::string emit();
};
std::string readFile(const std::filesystem::path &path);
inline std::string pathText(const std::filesystem::path &path) {
    auto value = path.u8string();
    return {reinterpret_cast<const char *>(value.data()), value.size()};
}
inline std::filesystem::path textPath(const std::string &text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}
} // namespace less
