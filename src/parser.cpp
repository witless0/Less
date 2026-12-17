#include "compiler.hpp"
#include <charconv>
#include <algorithm>

namespace less {
bool inferredExtent(std::string_view dimension) {
    return dimension == "_" || dimension.starts_with("__lr_extent_");
}
static void inferVariableExtent(D declaration) {
    auto &dimensions = declaration->type.arrays;
    const auto count = std::count(dimensions.begin(), dimensions.end(), "_");
    if (!count)
        return;
    if (count != 1 || dimensions.back() != "_" || declaration->type.reference)
        throw Diagnostic(declaration->loc, "only the outer extent of an owning array can be inferred");
    if (!declaration->initializer || declaration->initializer->kind != Expr::InitializerList ||
        declaration->initializer->children.empty())
        throw Diagnostic(declaration->loc, "T[_] requires a nonempty initializer list", "S_ARRAY_EXTENT");
    dimensions.back() = std::to_string(declaration->initializer->children.size());
}
const Token &Parser::peek(std::size_t ahead) const {
    return tokens[std::min(pos + ahead, tokens.size() - 1)];
}
bool Parser::at(const std::string &s) const {
    return peek().text == s;
}
Token Parser::take() {
    auto t = peek();
    if (t.kind != TokenKind::End)
        ++pos;
    return t;
}
bool Parser::accept(const std::string &s) {
    if (!at(s))
        return false;
    take();
    return true;
}
Token Parser::expect(const std::string &s) {
    if (!at(s))
        fail("expected '" + s + "', found '" + peek().text + "'");
    return take();
}
Token Parser::identifier() {
    if (peek().kind != TokenKind::Name || reserved(peek().text))
        fail("expected identifier, found '" + peek().text + "'");
    auto t = take();
    if (t.text.starts_with("__less_") || t.text.starts_with("__lr_") || t.text == "less_rt")
        throw Diagnostic(t.loc, "identifier uses a compiler-reserved prefix");
    return t;
}
void Parser::greater() {
    if (at(">>") || at(">=") || at(">>=")) {
        splitTokens.emplace_back(pos, tokens[pos].text);
        tokens[pos].text.erase(0, 1);
        ++tokens[pos].loc.column;
        return;
    }
    expect(">");
}
void Parser::rewind(std::size_t position, std::size_t splits) {
    // Generic lookahead can split a compound token. Restore its original spelling.
    while (splitTokens.size() > splits) {
        auto [index, spelling] = std::move(splitTokens.back());
        splitTokens.pop_back();
        tokens[index].text = std::move(spelling);
        --tokens[index].loc.column;
    }
    pos = position;
}
[[noreturn]] void Parser::fail(const std::string &s) const {
    throw Diagnostic(peek().loc, s);
}
std::vector<std::string> Parser::modifiers() {
    static const std::set<std::string> names = {"public",   "private", "protected", "static", "virtual",
                                                "override", "final",   "abstract",  "inline", "comptime",
                                                "async",    "packed",  "const",     "mut",    "export"};
    std::vector<std::string> result;
    while (names.contains(peek().text)) {
        auto t = take();
        if (std::find(result.begin(), result.end(), t.text) != result.end())
            throw Diagnostic(t.loc, "duplicate modifier '" + t.text + "'");
        result.push_back(t.text);
    }
    if (std::find(result.begin(), result.end(), "mut") != result.end() &&
        std::find(result.begin(), result.end(), "const") != result.end())
        fail("'mut' and 'const' cannot be combined");
    return result;
}
std::vector<Type> Parser::typeArguments() {
    expect("<");
    std::vector<Type> result;
    do {
        result.push_back(type());
    } while (accept(","));
    greater();
    return result;
}
Type Parser::type(bool allowPostfixReference) {
    Type t;
    bool raw = accept("unsafe");
    t.constant = accept("const");
    t.reference = accept("&");
    if (accept("[")) {
        t.name = "map";
        t.args.push_back(type());
        expect(":");
        t.args.push_back(type());
        expect("]");
    } else if (accept("(")) {
        t.name = "tuple";
        if (!at(")")) {
            do {
                t.args.push_back(type());
            } while (accept(",") && !at(")"));
        }
        expect(")");
    } else {
        static const std::set<std::string> basic = {
            "void",   "bool", "char", "byte",  "short", "int", "long", "float", "double",
            "string", "type", "i8",   "i16",   "i32",   "i64", "u8",   "u16",   "u32",
            "u64",    "f32",  "f64",  "usize", "isize", "var", "this"};
        const bool local = accept(".");
        if (peek().kind != TokenKind::Name || (!basic.contains(peek().text) && reserved(peek().text)))
            fail("expected type");
        auto typeToken = take();
        t.name = (local ? "." : "") + typeToken.text;
        t.loc = typeToken.loc;
        while (at(".") && peek(1).kind == TokenKind::Name) {
            take();
            auto part = identifier();
            t.name += "." + part.text;
            t.loc = part.loc;
        }
        if (at("<"))
            t.args = typeArguments();
    }
    t.pointer = accept("*");
    if (raw && !t.pointer)
        fail("'unsafe' type qualifier requires a raw pointer");
    t.nullable = accept("?");
    while (accept("[")) {
        std::string dimension;
        if (accept(".."))
            dimension = "..";
        else if (accept("_"))
            dimension = "_";
        else if (!at("]")) {
            if (peek().kind != TokenKind::Number)
                fail("fixed array length must be an integer literal");
            auto literal = take();
            auto digits = literal.text;
            std::erase(digits, '_');
            int base = 10;
            if (digits.starts_with("0x") || digits.starts_with("0b")) {
                base = digits[1] == 'x' ? 16 : 2;
                digits.erase(0, 2);
            }
            std::uint64_t size = 0;
            const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), size, base);
            if (end != digits.data() + digits.size() || error != std::errc{})
                throw Diagnostic(literal.loc, "fixed array length must be a nonnegative integer", "S_ARRAY_EXTENT");
            dimension = std::to_string(size);
        }
        expect("]");
        t.arrays.push_back(dimension);
    }
    if (allowPostfixReference && accept("&")) {
        if (t.reference)
            fail("duplicate reference marker");
        t.reference = true;
    }
    return t;
}
std::vector<Type> Parser::throwsClause() {
    if (!accept("throws"))
        return {};
    if (!accept("("))
        return {type()};
    std::vector<Type> errors;
    do {
        errors.push_back(type());
    } while (accept(","));
    expect(")");
    return errors;
}
std::vector<Type> Parser::invalidationClause() {
    if (!accept("invalidates"))
        return {};
    expect("(");
    std::vector<Type> result;
    do {
        Type storage;
        auto token = identifier();
        storage.loc = token.loc;
        storage.name = token.text;
        result.push_back(storage);
    } while (accept(","));
    expect(")");
    return result;
}
std::vector<std::string> Parser::genericParameters() {
    std::vector<std::string> names;
    if (!accept("<"))
        return names;
    do {
        names.push_back(identifier().text);
    } while (accept(","));
    greater();
    return names;
}
std::vector<D> Parser::parameters() {
    expect("(");
    std::vector<D> params;
    if (!at(")"))
        do {
            auto p = std::make_shared<Decl>();
            p->kind = Decl::Variable;
            p->loc = peek().loc;
            p->annotations = annotations();
            if (!p->annotations.empty())
                p->modifiers.push_back("__parameter_annotation");
            if (accept("escapes"))
                p->modifiers.push_back("escapes");
            if (accept("new"))
                p->modifiers.push_back("new");
            p->type = type();
            {
                auto token = identifier();
                p->name = token.text;
                p->nameLoc = token.loc;
            }
            if (accept("="))
                p->initializer = expression();
            params.push_back(p);
        } while (accept(","));
    expect(")");
    return params;
}
std::vector<AnnotationUse> Parser::annotations() {
    std::vector<AnnotationUse> result;
    while (accept("@")) {
        auto name = identifier();
        AnnotationUse use{name.loc, name.text, "", {}, {}, {}};
        if (accept(".")) {
            use.qualifier = use.name;
            use.name = identifier().text;
        }
        if (accept("("))
            use.arguments = arguments();
        result.push_back(std::move(use));
    }
    return result;
}
D Parser::declaration(const std::string &enclosing, bool cAbi) {
    auto d = std::make_shared<Decl>();
    d->owner = enclosing;
    d->loc = peek().loc;
    d->annotations = annotations();
    if (accept("test")) {
        if (!enclosing.empty())
            fail("test declarations must be at module scope");
        auto label = take();
        if (label.kind != TokenKind::String)
            throw Diagnostic(label.loc, "test requires a string name");
        d->kind = Decl::Function;
        d->name = "__test_" + std::to_string(pos);
        d->nameLoc = label.loc;
        d->alias = label.text;
        d->type.name = "void";
        d->modifiers.push_back("__test");
        d->body = block();
        return d;
    }
    d->modifiers = modifiers();
    d->exported = d->has("export");
    if (accept("annotation")) {
        if (!enclosing.empty() || cAbi)
            fail("annotation declarations require module scope");
        d->kind = Decl::Struct;
        d->modifiers.push_back("__annotation");
        auto name = identifier();
        d->name = name.text;
        d->nameLoc = name.loc;
        if (accept("targets")) {
            expect("(");
            do {
                static const std::set<std::string> targets = {
                    "function", "method", "field", "type", "variable", "parameter", "constructor", "annotation"};
                auto target = take();
                if (!targets.contains(target.text))
                    throw Diagnostic(target.loc, "unknown annotation target '" + target.text + "'");
                d->annotationTargets.push_back(target.text);
            } while (accept(","));
            expect(")");
        }
        expect("{");
        while (!at("}")) {
            auto field = variable();
            field->owner = d->name;
            d->members.push_back(field);
        }
        expect("}");
        accept(";");
        return d;
    }
    if (accept("delegate")) {
        if (enclosing.empty())
            fail("delegate requires a class or struct");
        d->kind = Decl::Delegation;
        auto token = identifier();
        d->name = token.text;
        d->nameLoc = token.loc;
        if (accept(".")) {
            auto method = identifier();
            d->delegatedMethod = method.text;
            d->nameLoc = method.loc;
            if (accept("as")) {
                auto alias = identifier();
                d->alias = alias.text;
                d->nameLoc = alias.loc;
            }
        }
        expect(";");
        return d;
    }
    if (at("type") && peek(1).kind == TokenKind::Name && (peek(2).text == "=" || peek(2).text == "<")) {
        take();
        auto token = identifier();
        d->kind = Decl::TypeAlias;
        d->name = token.text;
        d->nameLoc = token.loc;
        d->generics = genericParameters();
        expect("=");
        d->type = type();
        expect(";");
        return d;
    }
    if (accept("alignas")) {
        expect("(");
        if (peek().kind != TokenKind::Number)
            fail("expected alignment");
        d->alignment = take().text;
        expect(")");
    }
    if (at("class") || at("struct") || at("interface") || at("exception")) {
        auto kind = take().text;
        d->kind = kind == "class" ? Decl::Class : kind == "interface" ? Decl::Interface : Decl::Struct;
        {
            auto token = identifier();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        d->generics = genericParameters();
        if (accept("extends"))
            d->base = identifier().text;
        if (accept("implements"))
            do {
                d->interfaces.push_back(identifier().text);
            } while (accept(","));
        expect("{");
        while (!at("}")) {
            if (peek().kind == TokenKind::End)
                fail("unterminated type declaration");
            if ((at("public") || at("private") || at("protected")) && peek(1).text == ":") {
                std::string access = take().text;
                expect(":");
                expect("{");
                while (!at("}")) {
                    auto m = declaration(d->name, cAbi);
                    m->modifiers.push_back(access);
                    d->members.push_back(m);
                }
                expect("}");
                accept(";");
            } else
                d->members.push_back(declaration(d->name, cAbi));
        }
        expect("}");
        expect(";");
        return d;
    }
    if (accept("enum")) {
        d->kind = Decl::Enum;
        {
            auto token = identifier();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        expect("{");
        while (!at("}")) {
            auto v = std::make_shared<Decl>();
            v->kind = Decl::Variable;
            v->loc = peek().loc;
            v->name = identifier().text;
            if (accept("(")) {
                int n = 0;
                if (!at(")"))
                    do {
                        auto p = std::make_shared<Decl>();
                        p->kind = Decl::Variable;
                        p->loc = peek().loc;
                        p->type = type();
                        p->name = (peek().kind == TokenKind::Name && !reserved(peek().text))
                                      ? take().text
                                      : "value" + std::to_string(n);
                        ++n;
                        v->params.push_back(p);
                    } while (accept(","));
                expect(")");
            }
            if (accept("=")) {
                auto x = std::make_shared<Expr>();
                x->kind = Expr::Literal;
                x->loc = peek().loc;
                x->text = take().text;
                v->initializer = x;
            }
            d->members.push_back(v);
            if (!accept(",") && !at("}"))
                fail("expected ',' between enum variants");
        }
        expect("}");
        expect(";");
        return d;
    }
    if (accept("import")) {
        d->kind = Decl::Import;
        if (accept("*")) {
            d->wildcard = true;
            expect("from");
        } else if (accept("{")) {
            do {
                d->importedNames.push_back(identifier().text);
            } while (accept(","));
            expect("}");
            expect("from");
        }
        {
            auto token = identifier();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        while (accept("."))
            d->name += "." + identifier().text;
        if (accept("as"))
            d->alias = identifier().text;
        expect(";");
        return d;
    }
    if (accept("extern")) {
        d->kind = Decl::Extern;
        if (peek().kind != TokenKind::String)
            fail("expected ABI string");
        {
            auto token = take();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        const bool cAbi = d->name == "\"C\"";
        const auto runtime = d->name.starts_with("\"runtime.") ? d->name.substr(9, d->name.size() - 10) : "";
        static const std::set<std::string> runtimeGroups = {
            "core", "numeric", "platform", "coroutines", "console", "text", "memory"};
        if (!cAbi && !runtimeGroups.contains(runtime))
            fail("expected extern \"C\" or a supported extern \"runtime.*\" ABI");
        expect("{");
        while (!at("}")) {
            auto f = declaration("", true);
            if (cAbi && (f->kind != Decl::Function || (f->body && !f->exported)))
                throw Diagnostic(f->loc, "extern C definitions require export on the function");
            if (!cAbi) {
                if (f->kind != Decl::Struct && (f->kind != Decl::Function || f->body || !f->name.starts_with("__")))
                    throw Diagnostic(f->loc, "runtime extern requires a struct or a bodyless function prefixed with '__'");
                f->nativeModule = runtime;
                if (!f->nativeSymbol.empty()) {
                    if (runtime != "memory")
                        throw Diagnostic(f->loc, "only runtime.memory supports a Less alias in a runtime extern");
                    std::swap(f->name, f->nativeSymbol);
                    f->nameLoc = f->nativeSymbolLoc;
                }
                const bool task = runtime == "coroutines" && f->name == "Task";
                for (auto member : f->members) {
                    if (member->body || (member->kind != Decl::Constructor &&
                        (member->kind != Decl::Function || !member->name.starts_with("__"))))
                        throw Diagnostic(member->loc, "runtime structs require bodyless methods prefixed with '__'");
                    member->nativeModule = runtime;
                    if (!member->nativeSymbol.empty()) {
                        if (!task)
                            throw Diagnostic(member->loc, "runtime method aliases are reserved for Task compatibility");
                        std::swap(member->name, member->nativeSymbol);
                        member->nameLoc = member->nativeSymbolLoc;
                    }
                }
            }
            d->members.push_back(f);
        }
        expect("}");
        accept(";");
        return d;
    }
    if (accept("extension")) {
        d->kind = Decl::Extension;
        d->generics = genericParameters();
        d->type = type();
        expect("{");
        while (!at("}"))
            d->members.push_back(declaration());
        expect("}");
        accept(";");
        return d;
    }
    if (!enclosing.empty() && at(enclosing) && peek(1).text == "(") {
        d->kind = Decl::Constructor;
        {
            auto token = take();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        d->params = parameters();
        if (accept("const"))
            throw Diagnostic(d->loc, "constructors cannot be const methods");
        if (accept(";"))
            return d;
        d->body = block();
        accept(";");
        return d;
    }
    if (!enclosing.empty() && accept("~")) {
        d->kind = Decl::Destructor;
        {
            auto token = identifier();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        if (d->name != enclosing)
            fail("destructor name must match enclosing type");
        expect("(");
        expect(")");
        d->body = block();
        accept(";");
        return d;
    }
    const bool unsafeDeclaration = accept("unsafe");
    const bool ownedThis = at("new") && peek(1).text == "this";
    if (ownedThis) {
        take();
        d->modifiers.push_back("__owned_this");
    }
    bool inferred = (d->has("const") || d->has("mut")) && peek().kind == TokenKind::Name &&
                    (peek(1).text == "=" || peek(1).text == ";");
    if (inferred)
        d->type.name = "var";
    else
        d->type = type(true);
    if (d->has("const"))
        d->type.constant = true;
    if (ownedThis && (enclosing.empty() || d->type.reference || d->type.pointer ||
                      d->type.nullable || d->type.constant || !d->type.arrays.empty() ||
                      !d->type.args.empty()))
        throw Diagnostic(d->loc, "'new this' requires a plain owning return type on a class member");
    if (accept("operator")) {
        if (unsafeDeclaration)
            d->modifiers.push_back("unsafe");
        if (d->type.name == "this" && !ownedThis)
            throw Diagnostic(d->loc, "'this' return type is only supported on ordinary instance methods");
        d->kind = Decl::Operator;
        {
            auto token = take();
            d->name = token.text;
            d->nameLoc = token.loc;
        }
        if (d->name == "[" || d->name == "(") {
            const auto close = d->name == "[" ? "]" : ")";
            expect(close);
            d->name += close;
        }
        d->params = parameters();
        if (d->name != "as") {
            if (enclosing.empty() || d->has("static"))
                throw Diagnostic(d->loc, "operator overloads require an instance method");
            static const std::set<std::string> unaryOrBinary = {"+", "-"};
            static const std::set<std::string> unary = {"!", "~"};
            static const std::set<std::string> binary = {
                "*", "/", "%", "^", "^^", "&", "|", "<<", ">>", "==", "!=", "<", "<=", ">", ">=",
                "=", "+=", "-=", "*=", "/=", "%=", "^=", "^^=", "&=", "|=", "<<=", ">>="};
            auto count = d->params.size();
            if (d->name != "()" && !(d->name == "[]" && count > 0) &&
                !(unaryOrBinary.contains(d->name) && count <= 1) &&
                !(unary.contains(d->name) && count == 0) && !(binary.contains(d->name) && count == 1))
                throw Diagnostic(d->loc, "invalid overload or parameter count for operator " + d->name);
            if (d->name != "()" && std::any_of(d->params.begin(), d->params.end(), [](D parameter) {
                    return parameter->initializer != nullptr;
                }))
                throw Diagnostic(d->loc, "only operator () can use default arguments");
        }
        if (accept("const"))
            d->modifiers.push_back("__const_method");
        if (ownedThis && (d->name == "==" || d->name == "!=" || d->name == "<" || d->name == ">" ||
                          d->name == "<=" || d->name == ">=" || d->name == "!" ||
                          d->name == "=" || d->name == "+=" || d->name == "-=" ||
                          d->name == "*=" || d->name == "/=" || d->name == "%=" ||
                          d->name == "^=" || d->name == "^^=" || d->name == "&=" ||
                          d->name == "|=" || d->name == "<<=" || d->name == ">>="))
            throw Diagnostic(d->loc, "'new this' is not supported on comparison or assignment operators");
        if (d->name == "as") {
            if (!d->has("__const_method"))
                d->modifiers.push_back("__const_method");
            if (enclosing.empty())
                throw Diagnostic(d->loc, "operator as must be declared inside a class or struct");
            if (d->has("static"))
                throw Diagnostic(d->loc, "operator as must be an instance operator");
            if (!d->params.empty())
                throw Diagnostic(d->loc, "operator as takes no parameters; its source is this");
            if (d->type.name == "void" || d->type.name == "var" || d->type.name == "type" ||
                d->type.reference || d->type.pointer)
                throw Diagnostic(d->loc, "operator as requires a concrete value return type");
        }
        d->errors = throwsClause();
        d->body = block();
        return d;
    }
    {
        auto token = identifier();
        d->name = token.text;
        d->nameLoc = token.loc;
    }
    if (at("<"))
        d->generics = genericParameters(); // small extension: generic free functions.
    if (at("(")) {
        auto save = pos;
        auto savedSplits = splitTokens.size();
        bool function = false;
        try {
            d->params = parameters();
            function = at("{") || at(";") || at("throws") || at("invalidates") || at("const") || (cAbi && at("as"));
        } catch (const Diagnostic &) {
            function = false;
        }
        if (function) {
            d->kind = Decl::Function;
            for (auto parameter : d->params)
                for (auto &dimension : parameter->type.arrays)
                    if (dimension == "_") {
                        if (cAbi || parameter->initializer || parameter->has("new") ||
                            parameter->type.pointer || parameter->type.nullable ||
                            d->has("virtual") || d->has("override") || d->has("abstract"))
                            throw Diagnostic(parameter->loc, "this parameter cannot infer a fixed array extent",
                                             "S_ARRAY_EXTENT");
                        dimension = "__lr_extent_" + std::to_string(d->extentParameters.size());
                        d->extentParameters.push_back(dimension);
                        if (!parameter->type.reference)
                            parameter->type.reference = parameter->type.constant = true;
                    }
            if (unsafeDeclaration)
                d->modifiers.push_back("unsafe");
            if (!ownedThis && d->type.name == "this" && !d->type.reference && !d->type.pointer && !d->type.nullable &&
                !d->type.constant && d->type.arrays.empty()) {
                if (enclosing.empty() || d->has("static"))
                    throw Diagnostic(d->loc, "'this' return type requires a non-static instance method");
            }
            if (accept("const")) {
                if (enclosing.empty() || d->has("static"))
                    throw Diagnostic(d->loc, "const methods require a non-static class or struct member");
                d->modifiers.push_back("__const_method");
            }
            d->errors = throwsClause();
            d->invalidates = invalidationClause();
            if (cAbi && accept("as")) {
                if (peek().kind != TokenKind::Name)
                    fail("expected C linker symbol");
                auto symbol = take();
                d->nativeSymbol = symbol.text;
                d->nativeSymbolLoc = symbol.loc;
            }
            if (accept(";"))
                return d;
            d->body = block();
            accept(";");
            return d;
        }
        rewind(save, savedSplits);
        d->params.clear();
        expect("(");
        d->constructorArgs = arguments();
    }
    if (ownedThis)
        throw Diagnostic(d->loc, "'new this' is a method or operator return type");
    if (unsafeDeclaration && !d->type.pointer)
        throw Diagnostic(d->loc, "'unsafe' declarations require a function or raw pointer");
    if (at("{")) {
        d->kind = Decl::Property;
        expect("{");
        while (!at("}")) {
            auto a = std::make_shared<Decl>();
            a->kind = Decl::Function;
            a->loc = peek().loc;
            a->name = take().text;
            if (a->name != "get" && a->name != "set")
                fail("expected get or set accessor");
            if (a->name == "set" && accept("(")) {
                a->alias = identifier().text;
                expect(")");
            }
            if (accept("->")) {
                a->initializer = expression();
                expect(";");
            } else
                a->body = block();
            d->members.push_back(a);
        }
        expect("}");
        accept(";");
        return d;
    }
    d->kind = Decl::Variable;
    if (accept("="))
        d->initializer = expression();
    inferVariableExtent(d);
    expect(";");
    return d;
}
D Parser::variable(bool semicolon) {
    auto d = std::make_shared<Decl>();
    d->kind = Decl::Variable;
    d->loc = peek().loc;
    d->annotations = annotations();
    d->modifiers = modifiers();
    bool inferred = (d->has("const") || d->has("mut")) && peek().kind == TokenKind::Name &&
                    (peek(1).text == "=" || peek(1).text == ";");
    if (inferred)
        d->type.name = "var";
    else
        d->type = type();
    if (d->has("const"))
        d->type.constant = true;
    {
        auto token = identifier();
        d->name = token.text;
        d->nameLoc = token.loc;
    }
    if (accept("="))
        d->initializer = expression();
    else if (accept("("))
        d->constructorArgs = arguments();
    inferVariableExtent(d);
    if (semicolon)
        expect(";");
    return d;
}
bool Parser::looksLikeVariable() {
    if (at("@"))
        return true;
    if (at("var") || at("const") || at("mut") || at("static"))
        return true;
    auto save = pos;
    auto savedSplits = splitTokens.size();
    try {
        type();
        bool yes = peek().kind == TokenKind::Name && !reserved(peek().text);
        rewind(save, savedSplits);
        return yes;
    } catch (const Diagnostic &) {
        rewind(save, savedSplits);
        return false;
    }
}
S Parser::block() {
    auto s = std::make_shared<Statement>();
    s->kind = Statement::Block;
    s->loc = expect("{").loc;
    while (!at("}")) {
        if (peek().kind == TokenKind::End)
            fail("unterminated block");
        s->children.push_back(statement());
    }
    s->closingBrace = expect("}").loc;
    return s;
}
S Parser::switchBody(E subject) {
    auto s = std::make_shared<Statement>();
    s->kind = Statement::Switch;
    s->loc = subject->loc;
    s->expressions.push_back(subject);
    expect("{");
    bool seenDefault = false;
    while (!at("}")) {
        auto arm = std::make_shared<Statement>();
        arm->kind = Statement::Block;
        arm->loc = peek().loc;
        if (accept("case")) {
            arm->expressions.push_back(expression());
            if (accept("if"))
                arm->expressions.push_back(expression());
        } else {
            expect("default");
            if (seenDefault)
                fail("duplicate default arm");
            seenDefault = true;
            arm->flag = true;
        }
        expect(":");
        arm->children.push_back(at("{") ? block() : statement());
        s->children.push_back(arm);
    }
    expect("}");
    return s;
}
S Parser::catchClause() {
    auto handler = std::make_shared<Statement>();
    handler->kind = Statement::Catch;
    handler->loc = expect("catch").loc;
    expect("(");
    auto p = std::make_shared<Decl>();
    p->kind = Decl::Variable;
    p->loc = peek().loc;
    p->type = type();
    auto name = identifier();
    p->name = name.text;
    p->nameLoc = name.loc;
    handler->declaration = p;
    expect(")");
    handler->children.push_back(block());
    return handler;
}
S Parser::statement() {
    if (at("{"))
        return block();
    auto s = std::make_shared<Statement>();
    s->loc = peek().loc;
    if (accept("defer")) {
        s->kind = Statement::Defer;
        s->children.push_back(statement());
        return s;
    }
    if (accept("if")) {
        s->kind = Statement::If;
        s->expressions.push_back(expression());
        s->children.push_back(block());
        if (accept("else"))
            s->children.push_back(at("if") ? statement() : block());
        return s;
    }
    if (accept("while")) {
        s->kind = Statement::While;
        s->expressions.push_back(expression());
        s->children.push_back(block());
        return s;
    }
    if (accept("for")) {
        auto save = pos;
        auto savedSplits = splitTokens.size();
        bool collection = true;
        if (accept("(")) {
            int depth = 1;
            while (peek().kind != TokenKind::End && depth) {
                if (depth == 1 && at(";")) {
                    collection = false;
                    break;
                }
                if (at("("))
                    ++depth;
                if (at(")"))
                    --depth;
                take();
            }
        }
        rewind(save, savedSplits);
        if (!collection) {
            s->kind = Statement::For;
            expect("(");
            auto init = std::make_shared<Statement>();
            init->kind = Statement::Block;
            init->flag = true;
            if (!at(";")) {
                if (looksLikeVariable()) {
                    do {
                        auto item = std::make_shared<Statement>();
                        item->kind = Statement::Variable;
                        item->loc = peek().loc;
                        item->declaration = variable(false);
                        init->children.push_back(item);
                    } while (accept(","));
                } else {
                    init->kind = Statement::Expression;
                    do {
                        init->expressions.push_back(expression());
                    } while (accept(","));
                }
            }
            s->children.push_back(init);
            expect(";");
            s->expressions.push_back(at(";") ? nullptr : expression());
            expect(";");
            s->expressions.push_back(at(")") ? nullptr : expression());
            expect(")");
            s->children.push_back(block());
            return s;
        }
        s->kind = Statement::ForEach;
        bool paren = accept("(");
        s->typeIteration = accept("type");
        if (!s->typeIteration)
            accept("var");
        {
            auto token = identifier();
            s->names.push_back(token.text);
            s->nameLocations.push_back(token.loc);
        }
        while (accept(",")) {
            if (s->typeIteration)
                fail("a type loop binds exactly one type");
            auto token = identifier();
            s->names.push_back(token.text);
            s->nameLocations.push_back(token.loc);
        }
        const bool parenthesizedLoop = paren && at("in");
        if (paren && !parenthesizedLoop)
            expect(")");
        expect("in");
        s->expressions.push_back(expression());
        if (parenthesizedLoop)
            expect(")");
        s->children.push_back(block());
        return s;
    }
    if (accept("return")) {
        s->kind = Statement::Return;
        if (!at(";"))
            s->expressions.push_back(expression());
        expect(";");
        return s;
    }
    if (accept("break")) {
        s->kind = Statement::Break;
        expect(";");
        return s;
    }
    if (accept("continue")) {
        s->kind = Statement::Continue;
        expect(";");
        return s;
    }
    if (accept("throw")) {
        s->kind = Statement::Throw;
        s->expressions.push_back(expression());
        expect(";");
        return s;
    }
    if (at("unsafe")) {
        take();
        s->kind = Statement::Unsafe;
        s->children.push_back(statement());
        return s;
    }
    if (accept("switch"))
        return switchBody(expression());
    if (at("catch")) {
        auto handler = catchClause();
        expect(";");
        return handler;
    }
    if (accept("try")) {
        s->kind = Statement::Try;
        s->children.push_back(block());
        s->children.push_back(catchClause());
        while (at("catch")) {
            const auto start = pos;
            const auto splits = splitTokens.size();
            auto handler = catchClause();
            // A semicolon identifies an independent scope catch for later statements.
            if (at(";")) {
                rewind(start, splits);
                break;
            }
            s->children.push_back(handler);
        }
        return s;
    }
    if (looksLikeVariable()) {
        s->kind = Statement::Variable;
        s->declaration = variable();
        return s;
    }
    s->kind = Statement::Expression;
    s->expressions.push_back(expression());
    expect(";");
    return s;
}
static int precedence(const std::string &s) {
    if (s == "=" || s == "+=" || s == "-=" || s == "*=" || s == "/=" || s == "%=" || s == "^=" ||
        s == "^^=" || s == "&=" || s == "|=" || s == "<<=" || s == ">>=")
        return 1;
    if (s == "??")
        return 3;
    if (s == "||")
        return 4;
    if (s == "&&")
        return 5;
    if (s == "|")
        return 6;
    if (s == "^^")
        return 7;
    if (s == "&")
        return 8;
    if (s == "==" || s == "!=")
        return 9;
    if (s == "<" || s == "<=" || s == ">" || s == ">=" || s == "as")
        return 10;
    if (s == ".." || s == "..=")
        return 11;
    if (s == "<<" || s == ">>")
        return 12;
    if (s == "+" || s == "-")
        return 13;
    if (s == "*" || s == "/" || s == "%")
        return 14;
    if (s == "^")
        return 16;
    return -1;
}
E Parser::expression(int minimum) {
    auto left = prefix();
    while (true) {
        auto op = peek();
        if (op.text == "?" && minimum <= 2) {
            take();
            auto node = std::make_shared<Expr>();
            node->kind = Expr::Conditional;
            node->loc = op.loc;
            auto yes = expression();
            expect(":");
            node->children = {left, yes, expression(1)};
            left = node;
            continue;
        }
        int p = precedence(op.text);
        if (p < minimum)
            break;
        take();
        auto n = std::make_shared<Expr>();
        n->loc = op.loc;
        n->text = op.text;
        if (op.text == "as") {
            n->kind = Expr::Cast;
            n->children = {left};
            // A following & in an expression is the bitwise operator.
            n->type = type(false);
            left = n;
            continue;
        }
        n->kind = Expr::Binary;
        n->children.push_back(left);
        bool right = p == 1 || op.text == "^" || op.text == "??";
        n->children.push_back(expression(right ? p : p + 1));
        left = n;
    }
    return left;
}
E Parser::prefix() {
    if (at("unsafe")) {
        auto token = take();
        auto n = std::make_shared<Expr>();
        n->kind = Expr::Unary;
        n->loc = token.loc;
        n->text = "unsafe";
        n->children.push_back(expression());
        return n;
    }
    static const std::set<std::string> ops = {"!", "~", "-", "+", "*", "&", "await", "comptime"};
    if (ops.contains(peek().text)) {
        auto t = take();
        auto n = std::make_shared<Expr>();
        n->kind = Expr::Unary;
        n->loc = t.loc;
        n->text = t.text;
        n->children.push_back(expression(15));
        return n;
    }
    return postfix(primary());
}
std::vector<E> Parser::arguments(const std::string &end) {
    std::vector<E> args;
    if (!at(end))
        do {
            args.push_back(expression());
        } while (accept(",") && !at(end));
    expect(end);
    return args;
}
E Parser::lambda(std::vector<std::string> captures) {
    auto n = std::make_shared<Expr>();
    n->kind = Expr::Lambda;
    n->loc = peek().loc;
    n->captures = std::move(captures);
    n->params = parameters();
    expect("->");
    if (at("{"))
        n->body = block();
    else
        n->children.push_back(expression());
    return n;
}
E Parser::primary() {
    auto t = peek();
    auto n = std::make_shared<Expr>();
    n->loc = t.loc;
    if (accept(".")) {
        n->kind = Expr::Name;
        n->text = "." + identifier().text;
        return n;
    }
    if (accept("{")) {
        n->kind = Expr::InitializerList;
        n->children = arguments("}");
        return n;
    }
    if (t.kind == TokenKind::Number || t.kind == TokenKind::String || t.kind == TokenKind::Character ||
        t.kind == TokenKind::Interpolation || at("true") || at("false") || at("null")) {
        take();
        n->kind = Expr::Literal;
        n->text = t.text;
        n->literalKind = t.kind;
        return n;
    }
    if (accept("new")) {
        n->kind = Expr::New;
        if (accept("(")) {
            n->flag = true;
            n->children.push_back(expression());
            expect(")");
        }
        n->type = type();
        expect("(");
        auto args = arguments();
        n->children.insert(n->children.end(), args.begin(), args.end());
        return n;
    }
    if (accept("sizeof")) {
        n->kind = Expr::Sizeof;
        expect("(");
        auto save = pos;
        auto savedSplits = splitTokens.size();
        try {
            n->type = type();
            expect(")");
        } catch (const Diagnostic &) {
            rewind(save, savedSplits);
            n->type = {};
            n->children.push_back(expression());
            expect(")");
        }
        return n;
    }
    if (accept("offsetof")) {
        n->kind = Expr::Offsetof;
        expect("(");
        n->type = type();
        expect(",");
        {
            auto token = identifier();
            n->text = token.text;
            n->nameLoc = token.loc;
        }
        expect(")");
        return n;
    }
    if (accept("switch")) {
        n->kind = Expr::Switch;
        n->body = switchBody(expression());
        return n;
    }
    if (at("[")) {
        take();
        std::vector<std::string> captures;
        if (!at("]"))
            do {
                std::string prefix;
                if (accept("new"))
                    prefix = "new ";
                else if (accept("&"))
                    prefix = "&";
                if (at("this")) {
                    captures.push_back(prefix + take().text);
                } else
                    captures.push_back(prefix + identifier().text);
            } while (accept(","));
        expect("]");
        return lambda(captures);
    }
    if (at("(")) {
        auto save = pos;
        auto savedSplits = splitTokens.size();
        try {
            auto pars = parameters();
            if (at("->")) {
                rewind(save, savedSplits);
                return lambda({});
            }
        } catch (const Diagnostic &) {
        }
        rewind(save, savedSplits);
        expect("(");
        if (accept(")")) {
            n->kind = Expr::Tuple;
            return n;
        }
        auto first = expression();
        if (!accept(",")) {
            expect(")");
            return first;
        }
        n->kind = Expr::Tuple;
        n->children.push_back(first);
        if (!at(")"))
            do {
                n->children.push_back(expression());
            } while (accept(",") && !at(")"));
        expect(")");
        return n;
    }
    if (t.kind == TokenKind::Name && (!reserved(t.text) || t.text == "this" || t.text == "super")) {
        take();
        n->kind = Expr::Name;
        n->text = t.text;
        if (at("<")) {
            auto save = pos;
            auto savedSplits = splitTokens.size();
            try {
                n->typeArgs = typeArguments();
                if (!at("(") && !at(".") && !at("::")) {
                    rewind(save, savedSplits);
                    n->typeArgs.clear();
                }
            } catch (const Diagnostic &) {
                rewind(save, savedSplits);
                n->typeArgs.clear();
            }
        }
        return n;
    }
    fail("expected expression, found '" + t.text + "'");
}
E Parser::postfix(E left) {
    while (true) {
        auto n = std::make_shared<Expr>();
        n->loc = peek().loc;
        n->children.push_back(left);
        if (accept("(")) {
            n->kind = Expr::Call;
            auto args = arguments();
            n->children.insert(n->children.end(), args.begin(), args.end());
        } else if (at(".") || at("?.") || at("::")) {
            n->kind = Expr::Member;
            const auto separator = take().text;
            n->flag = separator == "?.";
            n->scopeAccess = separator == "::";
            if (peek().kind == TokenKind::Number)
                n->text = take().text;
            else {
                auto token = identifier();
                n->text = token.text;
                n->nameLoc = token.loc;
            }
            if (at("<")) {
                auto save = pos;
                auto savedSplits = splitTokens.size();
                try {
                    n->typeArgs = typeArguments();
                    if (!at("(") && !at(".") && !at("::")) {
                        rewind(save, savedSplits);
                        n->typeArgs.clear();
                    }
                } catch (const Diagnostic &) {
                    rewind(save, savedSplits);
                    n->typeArgs.clear();
                }
            }
        } else if (accept("[")) {
            n->kind = Expr::Index;
            E first;
            if (!at("..") && !at("..="))
                first = expression(12);
            if (at("..") || at("..=")) {
                n->kind = Expr::Slice;
                n->flag = take().text == "..=";
                n->children.push_back(first);
                n->children.push_back(at("]") ? nullptr : expression());
                if (n->flag && !n->children[2])
                    fail("inclusive slice requires an explicit end index");
            } else {
                if (!first)
                    fail("expected index");
                n->children.push_back(first);
                while (accept(","))
                    n->children.push_back(expression(12));
            }
            expect("]");
        } else if (at("++") || at("--")) {
            n->kind = Expr::Unary;
            n->text = take().text;
            n->flag = true;
        } else
            break;
        left = n;
    }
    return left;
}
std::vector<D> Parser::program() {
    std::vector<D> result;
    while (peek().kind != TokenKind::End) {
        auto d = declaration();
        if (d->kind == Decl::Extern && d->name.starts_with("\"runtime."))
            result.insert(result.end(), d->members.begin(), d->members.end());
        else
            result.push_back(d);
    }
    return result;
}
E Parser::parseExpression() {
    auto e = expression();
    if (peek().kind != TokenKind::End)
        fail("unexpected token after expression");
    return e;
}
} // namespace less
