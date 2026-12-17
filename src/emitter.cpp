#include "semantic.hpp"
#include <algorithm>
#include <cctype>
#include <functional>
#include <limits>
#include <sstream>

namespace less {
static std::string id(const std::string &s) {
    return "ls_" + s;
}
static std::string operatorName(D method) {
    if (!method->errors.empty()) {
        while (method->origin)
            method = method->origin;
        auto spelling = method->name == "as" ? "as " + typeName(method->type) : method->name;
        std::string name = "__lr_throwing_operator";
        for (unsigned char c : spelling)
            name += "_" + std::to_string(c);
        return name;
    }
    if (method->name == "^")
        return id("__power");
    if (method->name == "^=")
        return id("__power_assign");
    if (method->name == "=")
        return id("__assign");
    if (method->name == "[]" && method->params.size() != 1)
        return id("__index");
    if (method->name == "^^" || method->name == "^^=")
        return "operator" + method->name.substr(1);
    return "operator" + method->name;
}
static std::string join(const std::vector<std::string> &xs, const std::string &sep = ", ") {
    std::string out;
    for (const auto &x : xs) {
        if (!out.empty())
            out += sep;
        out += x;
    }
    return out;
}
static std::string quoted(const std::string &s) {
    std::string r = "\"";
    for (char c : s) {
        if (c == '\\' || c == '"')
            r += '\\';
        if (c == '\n')
            r += "\\n";
        else
            r += c;
    }
    return r + '"';
}
static std::string cppLiteral(const std::string &literal) {
    // Less hex escapes contain exactly two digits; C++ hex escapes are unbounded.
    // Fixed-width octal escapes also prevent Less '\0' + digit becoming C++ octal.
    std::string out;
    for (std::size_t i = 0; i < literal.size(); ++i) {
        char c = literal[i];
        out += c;
        if (c != '\\' || i + 1 >= literal.size())
            continue;
        char escape = literal[++i];
        if (escape == 'x') {
            unsigned value = static_cast<unsigned>(std::stoul(literal.substr(i + 1, 2), nullptr, 16));
            i += 2;
            out += static_cast<char>('0' + ((value >> 6) & 7));
            out += static_cast<char>('0' + ((value >> 3) & 7));
            out += static_cast<char>('0' + (value & 7));
        } else if (escape == '0')
            out += "000";
        else
            out += escape;
    }
    return out;
}
static std::string line(const Location &p) {
    return "\n#line " + std::to_string(p.line) + " " + quoted(p.file) + "\n";
}
static Type named(const std::string &s) {
    Type t;
    t.name = s;
    return t;
}
static bool terminates(S s) {
    if (!s)
        return false;
    if (s->kind == Statement::Unsafe)
        return terminates(s->children[0]);
    if (s->kind == Statement::Return || s->kind == Statement::Throw)
        return true;
    if (s->kind == Statement::Expression && !s->expressions.empty() &&
        s->expressions[0]->kind == Expr::Call) {
        auto target = s->expressions[0]->resolved;
        return target && target->nativeModule == "core" && target->nativeName() == "panic";
    }
    if (s->kind == Statement::Block)
        return !s->children.empty() && terminates(s->children.back());
    if (s->kind == Statement::Try)
        return terminates(s->children[0]) &&
               std::all_of(s->children.begin() + 1, s->children.end(),
                           [](S handler) { return terminates(handler->children[0]); });
    return s->kind == Statement::If && s->children.size() == 2 && terminates(s->children[0]) &&
           terminates(s->children[1]);
}
Symbol *Emitter::symbol(const std::string &s) {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        auto found = it->find(s);
        if (found != it->end())
            return &found->second;
    }
    return nullptr;
}
D Emitter::typeDecl(const std::string &s) const {
    auto owner = currentClass;
    while (!owner.empty()) {
        auto here = types.find(owner);
        if (here == types.end())
            break;
        if (here->second->name == s && !ambiguousRecords.contains(s))
            return here->second;
        auto child = types.find(owner + "::" + s);
        if (child != types.end())
            return child->second;
        owner = here->second->owner;
    }
    if (auto scoped = recordInModule(s, currentModule))
        return scoped;
    auto it = types.find(s);
    if (it != types.end())
        return it->second;
    if (auto alias = aliasDecl(s); alias && alias->generics.empty()) {
        Type use;
        use.name = s;
        return typeRecord(expandAlias(use));
    }
    return nullptr;
}
D Emitter::recordInModule(const std::string &name, const std::string &moduleName) const {
    auto matches = ambiguousRecords.find(name);
    if (matches == ambiguousRecords.end())
        return {};
    auto module = std::find_if(modules.begin(), modules.end(),
                               [&](const Module &m) { return m.name == moduleName; });
    if (module == modules.end())
        return {};
    for (auto d : matches->second)
        if (d->loc.file == module->path)
            return d;
    for (auto import : module->declarations) {
        if (import->kind != Decl::Import ||
            (!import->importedNames.empty() &&
             std::find(import->importedNames.begin(), import->importedNames.end(), name) ==
                 import->importedNames.end()))
            continue;
        auto dependency = std::find_if(modules.begin(), modules.end(),
                                       [&](const Module &m) { return m.name == import->name; });
        if (dependency != modules.end())
            for (auto d : matches->second)
                if (d->exported && d->loc.file == dependency->path)
                    return d;
    }
    return {};
}
D Emitter::typeRecord(const Type &t) const {
    if (!t.recordFile.empty())
        if (auto matches = ambiguousRecords.find(t.name); matches != ambiguousRecords.end())
            for (auto d : matches->second)
                if (d->loc.file == t.recordFile)
                    return d;
    return typeDecl(t.name);
}
bool Emitter::fieldNeedsInitialization(D field) const {
    if (field->kind != Decl::Variable || field->has("static") ||
        field->initializer || !field->constructorArgs.empty())
        return false;
    auto type = field->type;
    if (type.reference || type.pointer)
        return false;
    for (const auto &extent : type.arrays)
        if (extent.empty() || extent == ".." || extent == "0")
            return false;
    if (type.nullable)
        return false;
    const auto record = typeRecord(type);
    if (!record)
        return false;
    bool hasConstructor = false;
    for (const auto &member : record->members)
        if (member->kind == Decl::Constructor) {
            hasConstructor = true;
            if (std::all_of(member->params.begin(), member->params.end(),
                            [](D parameter) { return bool(parameter->initializer); }))
                return false;
        }
    return hasConstructor;
}
D Emitter::baseClass(D derived) const {
    if (!derived || derived->base.empty())
        return {};
    auto enclosing = derived->owner;
    while (!enclosing.empty()) {
        if (auto sibling = types.find(enclosing + "::" + derived->base); sibling != types.end())
            return sibling->second;
        auto outer = types.find(enclosing);
        if (outer == types.end())
            break;
        enclosing = outer->second->owner;
    }
    if (ambiguousRecords.contains(derived->base))
        for (const auto &module : modules)
            if (module.path == derived->loc.file)
                return recordInModule(derived->base, module.name);
    if (auto base = types.find(derived->base); base != types.end())
        return base->second;
    return typeDecl(derived->base);
}
int Emitter::classBaseDistance(const Type &actual, const Type &target) const {
    auto from = expandAlias(actual), to = expandAlias(target);
    if (!classType(from) || !classType(to) || !to.args.empty())
        return -1;
    auto destination = typeRecord(to);
    std::set<const Decl *> seen;
    auto derived = typeRecord(from);
    seen.insert(derived.get());
    int distance = 1;
    for (auto base = baseClass(derived); base && seen.insert(base.get()).second;
         base = baseClass(base), ++distance)
        if (base == destination)
            return distance;
    return -1;
}
D Emitter::moduleImport(const std::string &qualifier) const {
    if (qualifier.empty())
        return {};
    for (const auto &module : modules)
        if (module.name == currentModule)
            for (auto d : module.declarations)
                if (d->kind == Decl::Import && d->importQualifier == qualifier)
                    return d;
    return {};
}
D Emitter::moduleImport(E e) {
    const auto path = [&](auto &&self, E part) -> std::string {
        if (part->kind == Expr::Name && part->typeArgs.empty() && !symbol(part->text))
            return part->text;
        if (part->kind == Expr::Member && !part->flag && !part->scopeAccess && part->typeArgs.empty()) {
            auto prefix = self(self, part->children[0]);
            if (!prefix.empty())
                return prefix + "." + part->text;
        }
        return {};
    };
    return moduleImport(path(path, e));
}
D Emitter::moduleExport(D import, const std::string &name) const {
    if (!import || (!import->importedNames.empty() &&
                    std::find(import->importedNames.begin(), import->importedNames.end(), name) ==
                    import->importedNames.end()))
        return {};
    for (const auto &module : modules)
        if (module.name == import->name)
            for (auto d : module.declarations) {
                if (d->name == name && d->exported)
                    return d;
                if (d->kind == Decl::Extern)
                    for (auto function : d->members)
                        if (function->name == name && function->exported)
                            return function;
            }
    return {};
}
D Emitter::typeQualifier(E e) {
    if (e->kind == Expr::Name) {
        if (symbol(e->text))
            return {};
        if (auto alias = aliasDecl(e->text); alias && !alias->generics.empty())
            return typeDecl(infer(e).name);
        return typeDecl(e->text);
    }
    if (e->kind != Expr::Member || !e->resolved)
        return {};
    auto d = e->resolved;
    if (d->kind == Decl::Class || d->kind == Decl::Struct || d->kind == Decl::Enum ||
        d->kind == Decl::Interface)
        return d;
    return d->kind == Decl::TypeAlias ? typeDecl(d->type.name) : D{};
}
std::string Emitter::typeKey(D d) const {
    return d->owner.empty() ? d->name : d->owner + "::" + d->name;
}
bool Emitter::classType(const Type &t) const {
    auto d = typeRecord(t);
    return t.arrays.empty() && !t.pointer && d && d->kind == Decl::Class && !d->has("static");
}
bool Emitter::nullableClassBorrow(const Type &t) const {
    return t.nullable && t.reference && !t.ownerReference && classType(t);
}
Type Emitter::parameterType(D parameter) const {
    auto t = parameter->type;
    if (parameter->has("__resolved_parameter"))
        return t;
    const auto record = typeDecl(t.name);
    const bool valueType = t.arrays.empty() && !t.pointer &&
        (t.name == "string" || classType(t) ||
         (record && record->kind == Decl::Struct && record->nativeModule != "coroutines" &&
          t.name != "Task"));
    if (!t.reference && !parameter->has("new") && !parameter->has("__extern") && valueType) {
        t.reference = true;
        t.constant = true;
    }
    return t;
}
D Emitter::findMember(const Type &receiver, const std::string &name) const {
    if (!receiver.arrays.empty() || receiver.pointer)
        return {};
    std::vector<std::string> pendingTypes{receiver.name};
    std::set<std::string> visited;
    for (std::size_t i = 0; i < pendingTypes.size(); ++i) {
        auto record = typeDecl(pendingTypes[i]);
        if (!record || !visited.insert(record->name).second)
            continue;
        D found;
        for (const auto &member : record->members)
            if (member->name == name && member->kind != Decl::Constructor && member->kind != Decl::Destructor)
                found = member;
        if (found)
            return found;
        if (!record->base.empty())
            pendingTypes.push_back(record->base);
        pendingTypes.insert(pendingTypes.end(), record->interfaces.begin(), record->interfaces.end());
    }
    return {};
}
Type Emitter::thisReturnType(D method, const Type &receiver) const {
    if (method->owner.empty())
        throw Diagnostic(method->loc, "'this' return type requires an instance method");
    Type result = named(method->owner);
    result.reference = true;
    result.constant = method->has("__const_method") || receiver.constant;
    if (receiver.name == method->owner)
        result.args = receiver.args;
    else if (auto owner = typeDecl(method->owner))
        for (const auto &parameter : owner->generics)
            result.args.push_back(named(parameter));
    return result;
}
[[noreturn]] void Emitter::unsupported(Location p, const std::string &feature) {
    throw Diagnostic(p, feature + " is not implemented in this compiler version");
}
void Emitter::bind(const std::string &name, Symbol s, Location loc) {
    if (scopes.empty())
        scopes.emplace_back();
    if (scopes.back().contains(name))
        throw Diagnostic(loc, "duplicate declaration of '" + name + "'");
    s.depth = static_cast<int>(scopes.size());
    scopes.back()[name] = std::move(s);
}
std::string Emitter::taskCppType(const std::string &payload) {
    usesTaskRuntime = true;
    return "less_game::task::ls_Task<" + payload + ">";
}
std::string Emitter::cppType(Type t, bool object) {
    if (nullableClassBorrow(t)) {
        t.reference = t.nullable = false;
        return "less_rt::NullableRef<" + cppType(t, true) + ">";
    }
    if (t.name == "function" || t.name == "unknown" || t.name == "range")
        return "auto";
    static const std::map<std::string, std::string> primitive = {{"void", "void"},
                                                                 {"bool", "bool"},
                                                                 {"char", "less_rt::u8"},
                                                                 {"byte", "less_rt::u8"},
                                                                 {"short", "less_rt::i16"},
                                                                 {"int", "less_rt::i32"},
                                                                 {"long", "less_rt::i64"},
                                                                 {"i8", "less_rt::i8"},
                                                                 {"i16", "less_rt::i16"},
                                                                 {"i32", "less_rt::i32"},
                                                                 {"i64", "less_rt::i64"},
                                                                 {"u8", "less_rt::u8"},
                                                                 {"u16", "less_rt::u16"},
                                                                 {"u32", "less_rt::u32"},
                                                                 {"u64", "less_rt::u64"},
                                                                 {"float", "float"},
                                                                 {"double", "double"},
                                                                 {"f32", "float"},
                                                                 {"f64", "double"},
                                                                 {"usize", "less_rt::usize"},
                                                                 {"isize", "less_rt::isize"},
                                                                 {"string", "less_rt::String"},
                                                                 {"var", "auto"}};
    std::string base;
    auto p = primitive.find(t.name);
    if (p != primitive.end())
        base = p->second;
    else if (t.name == "tuple" || t.name == "map") {
        std::vector<std::string> args;
        for (auto &a : t.args)
            args.push_back(cppType(a));
        base = (t.name == "tuple" ? "std::tuple<" : "less_rt::Map<") + join(args) + ">";
    } else if (t.name == "type")
        throw std::runtime_error("first-class 'type' values are not implemented");
    else {
        auto declaration = typeRecord(t);
        base = id(declaration ? declaration->name : t.name);
        if (declaration && declaration->owner.empty()) {
            for (std::size_t index = 0; index < modules.size(); ++index)
                if (modules[index].path == declaration->loc.file) {
                    base = "__lr_module_" + std::to_string(index) + "::" + base;
                    break;
                }
        }
        if (!declaration)
            for (auto it = nativeGenerics.rbegin(); it != nativeGenerics.rend(); ++it)
                if (it->contains(t.name)) {
                    base = it->at(t.name);
                    break;
                }
        bool genericPointer =
            currentFunction && std::find(currentFunction->generics.begin(), currentFunction->generics.end(),
                                         t.name) != currentFunction->generics.end();
        for (const auto &scope : nativeGenerics)
            genericPointer |= scope.contains(t.name);
        if (t.pointer && genericPointer)
            base = "less_rt::object_type_t<" + base + ">";
        if (!t.args.empty()) {
            std::vector<std::string> args;
            for (auto &a : t.args)
                args.push_back(cppType(a));
            base += "<" + join(args) + ">";
        }
        auto element = t;
        element.arrays.clear();
        if (classType(element) && !t.object && (!object || !t.arrays.empty()) &&
            (!t.reference || t.ownerReference || !t.arrays.empty()))
            base = "less_rt::Owner<" + base + ">";
    }
    if (t.name == "InstanceHandle" && t.args.size() == 1)
        base = "less_rt::InstanceHandle<" + cppType(t.args[0], true) + ">";
    if (t.name == "Task" && t.args.size() == 1 && t.taskErrors.empty())
        base = taskCppType(cppType(t.args[0]));
    if (t.name == "Task" && !t.taskErrors.empty()) {
        std::vector<std::string> errors;
        for (auto error : t.taskErrors)
            errors.push_back(errorTypeKey(error));
        auto value = t.args[0].name == "void" ? "less_rt::Unit" : cppType(t.args[0]);
        base = taskCppType("less_rt::Result<" + value + ", std::variant<" + join(errors) + ">>");
    }
    if (t.pointer)
        base += "*";
    if (t.nullable)
        base = "std::optional<" + base + ">";
    for (const auto &dim : t.arrays) {
        if (dim.empty())
            base = "less_rt::Vector<" + base + ">";
        else if (dim == "..")
            base = std::string("less_rt::Slice<") + (t.constant ? "const " : "") + base + ">";
        else {
            std::string n = dim;
            base = "less_rt::Array<" + base + ", " + n + ">";
        }
    }
    if (t.constant)
        base = "const " + base;
    if (t.reference)
        base += "&";
    return base;
}
std::string Emitter::errorTypeKey(Type t) {
    t.reference = false;
    if (!t.pointer && t.arrays.empty())
        t.constant = false;
    return cppType(t);
}
Type Emitter::infer(E e) {
    if (!e)
        return {};
    if (e->typeChecked && (analyzing || (e->kind != Expr::Name && !e->checkedType.empty() &&
                                         e->checkedType.name != "unknown" && e->checkedType.name != "var")))
        return e->checkedType;
    if (!e->type.empty())
        return e->type;
    if (e->kind == Expr::Name) {
        if (!symbol(e->text) && aliasDecl(e->text)) {
            Type use;
            use.name = e->text;
            use.loc = e->loc;
            use.args = e->typeArgs;
            return expandAlias(use);
        }
        if (auto s = symbol(e->text)) {
            auto t = s->type;
            if (nonnull.contains(e->text))
                t.nullable = false;
            return t;
        }
        if (e->text == "this") {
            if (currentFunction && currentFunction->has("__extension"))
                return currentFunction->params[0]->type;
            auto result = named(currentClass);
            result.reference = true;
            result.constant = currentFunction &&
                              (currentFunction->has("__const_method") ||
                               (currentFunction->kind == Decl::Operator && currentFunction->name == "as"));
            if (auto owner = typeDecl(currentClass))
                for (const auto &parameter : owner->generics)
                    result.args.push_back(named(parameter));
            return result;
        }
        if (auto d = typeQualifier(e)) {
            auto t = named(aliasDecl(e->text) ? e->text : typeKey(d));
            t.args = e->typeArgs;
            if (ambiguousRecords.contains(t.name))
                t.recordFile = d->loc.file;
            return expandAlias(t);
        }
        if (e->resolved && e->resolved->kind == Decl::Property)
            return e->resolved->type;
        return {};
    }
    if (e->kind == Expr::Literal) {
        if (e->text == "null")
            return named("null");
        if (e->text == "true" || e->text == "false")
            return named("bool");
        if (e->literalKind == TokenKind::String || e->literalKind == TokenKind::Interpolation)
            return named("string");
        if (e->literalKind == TokenKind::Character)
            return named("char");
        if (e->text.ends_with('f') && !e->text.starts_with("0x"))
            return named("float");
        if (!e->text.starts_with("0x") && !e->text.starts_with("0b") &&
            e->text.find_first_of(".eE") != std::string::npos)
            return named("double");
        return named("int");
    }
    if (e->kind == Expr::New)
        return e->type;
    if (e->kind == Expr::Conditional) {
        auto left = infer(e->children[1]), right = infer(e->children[2]);
        if (left.empty() || right.empty())
            return named("var");
        auto a = left, b = right;
        a.reference = a.constant = b.reference = b.constant = false;
        if (cppType(a) == cppType(b)) {
            left.reference = left.reference && right.reference;
            left.constant = left.constant || right.constant;
            return left;
        }
        if (left.name == "null" || right.name == "null") {
            auto result = left.name == "null" ? right : left;
            result.reference = false;
            result.nullable = !result.pointer;
            return result;
        }
        const std::set<std::string> numbers = {"bool",  "char",  "byte",  "short",  "int", "long", "i8",
                                               "u8",    "i16",   "u16",   "i32",    "u32", "i64",  "u64",
                                               "usize", "isize", "float", "double", "f32", "f64"};
        if (a.arrays.empty() && b.arrays.empty() && !a.pointer && !b.pointer && !a.nullable && !b.nullable &&
            numbers.contains(a.name) && numbers.contains(b.name)) {
            auto either = [&](const std::set<std::string> &names) {
                return names.contains(a.name) || names.contains(b.name);
            };
            if (either({"double", "f64"}))
                return named("double");
            if (either({"float", "f32"}))
                return named("float");
            if (either({"u64", "usize"}))
                return named("u64");
            if (either({"long", "i64", "isize"}))
                return named("i64");
            if (either({"u32"}))
                return named("u32");
            return named("int");
        }
        throw Diagnostic(e->loc, "incompatible types in conditional expression: '" + left.name + "' and '" +
                                     right.name + "'");
    }
    if (e->kind == Expr::Cast)
        return e->type;
    if (e->kind == Expr::Member) {
        auto t = infer(e->children[0]);
        if (auto d = typeDecl(t.name); d && d->kind == Decl::Enum)
            return t;
        if (!e->text.empty() && std::isdigit(static_cast<unsigned char>(e->text[0])) && t.name == "tuple") {
            auto index = std::stoul(e->text);
            if (index >= t.args.size())
                throw Diagnostic(e->loc, "tuple member is out of range");
            return t.args[index];
        }
        if (auto m = findMember(t, e->text)) {
            auto d = typeDecl(m->owner.empty() ? t.name : m->owner);
            auto r = m->type;
            if (r.name == "this")
                return thisReturnType(m, t);
            std::map<std::string, Type> replacements;
            for (std::size_t i = 0; d && i < d->generics.size() && i < t.args.size(); ++i)
                replacements[d->generics[i]] = t.args[i];
            std::function<Type(Type)> substitute = [&](Type value) {
                for (auto &a : value.args)
                    a = substitute(a);
                if (auto it = replacements.find(value.name); it != replacements.end()) {
                    auto concrete = it->second;
                    concrete.arrays.insert(concrete.arrays.end(), value.arrays.begin(), value.arrays.end());
                    concrete.reference = value.reference;
                    concrete.constant = value.constant;
                    concrete.nullable = value.nullable;
                    return concrete;
                }
                return value;
            };
            r = substitute(r);
            if (e->flag)
                r.nullable = true;
            return r;
        }
        return {};
    }
    if (e->kind == Expr::Call) {
        auto target = e->children[0];
        if (target->kind == Expr::Name) {
            if ((typeDecl(target->text) != nullptr))
                return infer(target);
            if (auto selected = resolveCall(e))
                return selected->type;
        }
        if (target->kind == Expr::Member) {
            if (auto selected = resolveCall(e)) {
                auto result = selected->type;
                if (target->flag)
                    result.nullable = true;
                return result;
            }
            if (target->text == "length" || target->text == "size" || target->text == "capacity")
                return named("usize");
            if (target->text == "takeLast") {
                auto t = infer(target->children[0]);
                if (!t.arrays.empty() && t.arrays.back().empty()) {
                    t.arrays.pop_back();
                    t.reference = false;
                    return t;
                }
            }
            if (target->text == "contains")
                return named("bool");
            return infer(target);
        }
    }
    if (e->kind == Expr::Index) {
        auto t = infer(e->children[0]);
        if (t.arrays.empty() && typeDecl(t.name) && !memberFunctions(t, "[]").empty()) {
            std::vector<E> indices(e->children.begin() + 1, e->children.end());
            if (auto selected = selectOverload(memberFunctions(t, "[]"), indices, {}, t, e->loc))
                return selected->type;
        }
        if (t.pointer) {
            t.pointer = false;
            t.nullable = false;
            t.reference = true;
        } else if (!t.arrays.empty())
            t.arrays.pop_back();
        else if (t.name == "string")
            t = named("char");
        else if (t.name == "map")
            t = t.args.at(1);
        return t;
    }
    if (e->kind == Expr::Slice) {
        auto t = infer(e->children[0]);
        if (!t.arrays.empty())
            t.arrays.back() = "..";
        else if (t.name == "string") {
            bool readOnly = t.constant;
            t = named("char");
            t.constant = readOnly;
            t.arrays = {".."};
        }
        return t;
    }
    if (e->kind == Expr::Tuple) {
        Type t = named("tuple");
        for (auto &c : e->children)
            t.args.push_back(infer(c));
        return t;
    }
    if (e->kind == Expr::Unary) {
        if (e->text == "unsafe") {
            UnsafeScope scope(unsafeDepth);
            if (e->typeChecked && !e->checkedType.empty() && e->checkedType.name != "unknown")
                return e->checkedType;
            return infer(e->children[0]);
        }
        auto t = infer(e->children[0]);
        if (e->text == "await" && t.name == "Task" && t.args.size() == 1)
            return t.args[0];
        if (e->text == "&") {
            t.reference = unsafeDepth == 0;
            t.pointer = unsafeDepth != 0;
        }
        if (e->text == "!")
            return named("bool");
        return t;
    }
    if (e->kind == Expr::Sizeof || e->kind == Expr::Offsetof)
        return named("usize");
    if (e->kind == Expr::Binary) {
        if (e->text == "==" || e->text == "!=" || e->text == "<" || e->text == ">" || e->text == "<=" ||
            e->text == ">=" || e->text == "&&" || e->text == "||")
            return named("bool");
        auto t = infer(e->children[0]);
        if (e->text == "??")
            t.nullable = false;
        return t;
    }
    return {};
}
static std::string rootName(E e) {
    if (!e)
        return {};
    if (e->kind == Expr::Name)
        return e->text;
    if (e->kind == Expr::Conditional) {
        auto yes = rootName(e->children[1]), no = rootName(e->children[2]);
        return yes == no ? yes : "";
    }
    if (e->kind == Expr::Call && e->resolved) {
        auto d = borrowDeclaration(e->resolved);
        std::string common;
        bool found = false;
        for (int index : d->borrowedParameters) {
            auto source = borrowArgument(e, index);
            if (!source)
                continue;
            auto root = rootName(source);
            if (found && root != common)
                return {};
            common = root;
            found = true;
        }
        if (found)
            return common;
    }
    if (e->kind == Expr::Call && !e->children.empty() && e->children[0]->kind == Expr::Member)
        return rootName(e->children[0]->children[0]);
    if (e->kind == Expr::Member || e->kind == Expr::Slice || e->kind == Expr::Index || e->kind == Expr::Unary)
        return rootName(e->children[0]);
    return {};
}
std::set<std::string> Emitter::storageRoots(E value, const LocalBorrowOrigins *locals) {
    if (!value)
        return {};
    if (value->kind == Expr::Name) {
        if (locals) {
            const auto local = locals->find(value->resolved.get());
            if (local != locals->end())
                return local->second;
        }
        if (auto binding = symbol(value->text); binding && !binding->borrowSources.empty())
            return binding->borrowSources;
        return {value->text};
    }
    std::set<std::string> roots;
    const auto add = [&](E expression) {
        auto sources = storageRoots(expression, locals);
        roots.insert(sources.begin(), sources.end());
    };
    if (value->kind == Expr::Conditional) {
        add(value->children[1]);
        add(value->children[2]);
    } else if (value->kind == Expr::Binary && value->text == "??") {
        add(value->children[0]);
        add(value->children[1]);
    } else if (value->kind == Expr::Call ||
               (value->resolved && value->resolved->kind == Decl::Operator)) {
        if (auto function = borrowDeclaration(value->resolved);
            function && !function->borrowedParameters.empty()) {
            for (int parameter : function->borrowedParameters)
                add(borrowArgument(value, parameter));
        } else if (!value->children.empty() && value->children[0]->kind == Expr::Member)
            add(value->children[0]->children[0]);
    } else if (value->kind == Expr::Member || value->kind == Expr::Slice || value->kind == Expr::Index ||
               value->kind == Expr::Unary || value->kind == Expr::Cast)
        add(value->children[0]);
    return roots;
}
void Emitter::mergePossibleBorrowAssignments(S region) {
    // A loop entry can observe a view rebound on a previous iteration.
    LocalBorrowOrigins locals;
    std::vector<std::pair<std::set<std::string> *, E>> assignments;
    const auto visitExpression = [&](auto &&self, E expression) -> void {
        if (!expression)
            return;
        if (expression->kind == Expr::Binary && expression->text == "=") {
            const auto &lhs = expression->children[0];
            if (lhs->kind == Expr::Name && lhs->resolved) {
                auto local = locals.find(lhs->resolved.get());
                if (local != locals.end())
                    assignments.emplace_back(&local->second, expression->children[1]);
                else if (auto binding = symbol(lhs->text); binding && binding->declaration == lhs->resolved &&
                         (nullableClassBorrow(binding->type) ||
                          (!binding->type.reference && std::find(binding->type.arrays.begin(),
                                binding->type.arrays.end(), "..") != binding->type.arrays.end())))
                    assignments.emplace_back(&binding->borrowSources, expression->children[1]);
            }
        }
        for (auto argument : expression->children)
            self(self, argument);
    };
    const auto visitStatement = [&](auto &&self, S statement) -> void {
        if (!statement)
            return;
        if (statement->kind == Statement::Variable && statement->declaration) {
            const auto &declaration = statement->declaration;
            auto &origins = locals[declaration.get()];
            if (declaration->initializer) {
                assignments.emplace_back(&origins, declaration->initializer);
                visitExpression(visitExpression, declaration->initializer);
            }
        }
        for (auto expression : statement->expressions)
            visitExpression(visitExpression, expression);
        for (auto child : statement->children)
            self(self, child);
    };
    for (auto child : region->children)
        if (region->kind != Statement::For || child != region->children[0])
            visitStatement(visitStatement, child);
    if (region->kind != Statement::ForEach)
        for (auto expression : region->expressions)
            visitExpression(visitExpression, expression);
    bool changed;
    do {
        changed = false;
        for (const auto &[origins, source] : assignments)
            for (const auto &root : storageRoots(source, &locals))
                changed |= origins->insert(root).second;
    } while (changed);
}
bool Emitter::temporaryNullableBorrow(E value) {
    if (!value)
        return false;
    if (value->kind == Expr::Conditional)
        return temporaryNullableBorrow(value->children[1]) || temporaryNullableBorrow(value->children[2]);
    if (value->kind == Expr::Cast && !value->resolved)
        return temporaryNullableBorrow(value->children[0]);
    if (value->kind == Expr::Member || value->kind == Expr::Index)
        return temporaryNullableBorrow(value->children[0]);
    const auto type = infer(value);
    return classType(type) && !type.reference && value->kind != Expr::Name;
}
bool Emitter::borrowMayBeUsed(const Symbol &view) const {
    if (!view.local || !view.declaration)
        return true;
    for (auto frame = borrowUses.rbegin(); frame != borrowUses.rend(); ++frame)
        if (frame->locals.contains(view.declaration.get()))
            return frame->remaining.contains(view.declaration.get()) ||
                   frame->pinned.contains(view.declaration.get()) ||
                   frame->capturedNames.contains(view.declaration->name);
    return true;
}
bool directSelfReference(const D &field) {
    return field->type.reference && !field->type.pointer &&
           !field->type.nullable && field->type.arrays.empty() && field->initializer &&
           field->initializer->kind == Expr::Name && field->initializer->text == "this";
}
void Emitter::checkBorrowedOwner(const std::string &root, Location loc, const std::string &operation) {
    for (const auto &scope : scopes)
        for (const auto &[name, view] : scope)
            if (name != root && (view.borrowSources.contains(root) || view.origin == root) &&
                borrowMayBeUsed(view)) {
                std::vector<DiagnosticNote> notes;
                if (auto owner = symbol(root); owner && owner->declaration)
                    notes.push_back({owner->declaration->nameLoc, "Owner '" + root + "' is declared here"});
                if (!view.borrowLocation.file.empty())
                    notes.push_back({view.borrowLocation, "Borrow '" + name + "' originates here"});
                throw Diagnostic(loc, "cannot " + operation + " '" + root + "' while borrowed by '" +
                                          name + "'", "S_BORROW_CONFLICT", std::move(notes));
            }
}
void Emitter::checkStorageMutation(E receiver, Location loc) {
    const auto receiverName = rootName(receiver);
    for (const auto &root : storageRoots(receiver))
        for (const auto &scope : scopes)
            for (const auto &[name, ref] : scope) {
                if (!(ref.borrowSources.contains(root) || ref.origin == root) ||
                    symbol(receiverName) == &ref || !borrowMayBeUsed(ref))
                    continue;
                auto owner = symbol(root);
                // A reference to the container object survives storage relocation.
                if (ref.type.reference && !ref.type.ownerReference && !ref.borrowed) {
                    auto viewType = ref.type;
                    auto container = owner ? owner->type : infer(receiver);
                    viewType.reference = viewType.constant = viewType.nullable = false;
                    container.reference = container.constant = container.nullable = false;
                    if (cppType(viewType, true) == cppType(container, true) ||
                        classBaseDistance(container, viewType) > 0)
                        continue;
                }
                std::vector<DiagnosticNote> notes;
                if (owner && owner->declaration)
                    notes.push_back({owner->declaration->nameLoc, "Owner '" + root + "' is declared here"});
                if (!ref.borrowLocation.file.empty())
                    notes.push_back({ref.borrowLocation, "Borrow '" + name + "' originates here"});
                throw Diagnostic(loc, "cannot resize or replace storage of '" + root +
                                          "' while borrowed by '" + name + "'",
                                 "S_BORROW_CONFLICT", std::move(notes));
            }
}
bool Emitter::temporaryThisBorrow(E e) {
    if (!e)
        return false;
    if (e->kind == Expr::Conditional)
        return temporaryThisBorrow(e->children[1]) || temporaryThisBorrow(e->children[2]);
    std::function<bool(E)> temporary = [&](E value) {
        if (!value || value->kind == Expr::Name ||
            (value->kind == Expr::Literal && value->text == "null"))
            return false;
        if (value->kind == Expr::New)
            return true;
        if (value->kind == Expr::Member || value->kind == Expr::Index || value->kind == Expr::Unary ||
            value->kind == Expr::Slice)
            return temporary(value->children[0]);
        auto type = infer(value);
        if (value->kind == Expr::Call && value->children[0]->kind == Expr::Member && type.reference)
            return temporary(value->children[0]->children[0]);
        return !type.reference && type.name != "void" && type.name != "module" && type.name != "unknown";
    };
    if (e->kind == Expr::Index && infer(e).reference &&
        ((e->resolved && e->resolved->kind == Decl::Operator) || classType(infer(e->children[0]))))
        return temporary(e->children[0]);
    if (e->kind == Expr::Call && e->resolved) {
        auto function = borrowDeclaration(e->resolved);
        for (int index : function->borrowedParameters)
            if (temporary(borrowArgument(e, index)))
                return true;
    }
    if (e->kind == Expr::Call && e->children[0]->kind == Expr::Member) {
        auto target = e->children[0];
        auto member = resolveCall(e);
        if (member && (member->has("__returns_this") || member->type.reference ||
                       std::find(member->type.arrays.begin(), member->type.arrays.end(), "..") !=
                           member->type.arrays.end()))
            return temporary(target->children[0]);
        return temporaryThisBorrow(target->children[0]);
    }
    if (e->kind == Expr::Member || e->kind == Expr::Index || e->kind == Expr::Unary)
        return temporaryThisBorrow(e->children[0]);
    return false;
}
static std::pair<std::string, bool> nullGuard(E e) {
    if (e && e->kind == Expr::Binary && (e->text == "==" || e->text == "!=")) {
        auto a = e->children[0], b = e->children[1];
        if (a->text == "null")
            std::swap(a, b);
        if (a->kind == Expr::Name && b->text == "null")
            return {a->text, e->text == "!="};
    }
    return {{}, false};
}
static std::set<std::string> nonnullOn(E e, bool truth) {
    if (!e)
        return {};
    if (e->kind == Expr::Unary && e->text == "!")
        return nonnullOn(e->children[0], !truth);
    if (e->kind == Expr::Binary && ((truth && e->text == "&&") || (!truth && e->text == "||"))) {
        auto a = nonnullOn(e->children[0], truth), b = nonnullOn(e->children[1], truth);
        a.insert(b.begin(), b.end());
        return a;
    }
    auto guard = nullGuard(e);
    if (!guard.first.empty() && guard.second == truth)
        return {guard.first};
    return {};
}
void Emitter::checkEscapes(E e, Location loc) {
    if (e && e->kind == Expr::Conditional) {
        checkEscapes(e->children[1], loc);
        checkEscapes(e->children[2], loc);
    }
    auto t = infer(e);
    if (auto s = symbol(rootName(e)); s && s->origin == "__closure")
        throw Diagnostic(loc, "a reference-capturing lambda cannot escape its scope");
    if (e && e->kind == Expr::Lambda) {
        bool owned = !e->captures.empty();
        for (auto &c : e->captures)
            if (!c.starts_with("new "))
                owned = false;
        if (!owned)
            throw Diagnostic(loc, "a reference-capturing lambda cannot escape its scope");
    }
    bool view = t.reference || std::find(t.arrays.begin(), t.arrays.end(), "..") != t.arrays.end();
    if (currentFunction && !currentFunction->type.reference && t.reference && !classType(t) &&
        std::find(t.arrays.begin(), t.arrays.end(), "..") == t.arrays.end())
        view = false;
    if (currentFunction &&
        (currentFunction->type.reference ||
         std::find(currentFunction->type.arrays.begin(), currentFunction->type.arrays.end(), "..") !=
             currentFunction->type.arrays.end()))
        view = true;
    if (!view)
        return;
    if (temporaryThisBorrow(e))
        throw Diagnostic(loc, "cannot return a reference or slice to a temporary object");
    auto root = rootName(e);
    auto s = symbol(root);
    if (s && s->origin == "__closure")
        throw Diagnostic(loc, "a reference-capturing lambda cannot escape its scope");
    // The graph checks the binding at the return and can account for multiple owners.
    if (e->checkedReturnProvenance)
        return;
    if (s && s->type.reference && !s->origin.empty())
        s = symbol(s->origin);
    if (s && s->local && (!s->parameter || (!s->type.reference && !classType(s->type))))
        throw Diagnostic(loc, "reference or slice to local storage cannot escape this function");
}
std::string Emitter::consume(E e, const Type &target) {
    if (e && target.name == "Task" && !target.reference && e->kind == Expr::Name) {
        auto value = expression(e);
        if (auto source = symbol(e->text))
            source->moved = true;
        return "std::move(" + value + ")";
    }

    if (e && e->kind == Expr::InitializerList)
        return initializerList(e, target);
    if (nullableClassBorrow(target)) {
        const auto source = infer(e);
        auto value = expression(e);
        if (source.nullable && !nullableClassBorrow(source))
            return "less_rt::borrow_optional<" + cppType(target) + ">(" + value + ")";
        if (classType(source) && !source.nullable && (!source.reference || source.ownerReference))
            value = "less_rt::deref(" + value + ")";
        return cppType(target) + "(" + value + ")";
    }
    if (e && e->kind == Expr::Tuple && target.name != "tuple" && target.name != "var") {
        auto object = target;
        object.reference = object.constant = false;
        auto args = constructorArguments(object, e->children);
        if (classType(object)) {
            auto value = cppType(object) + "::make(" + join(args) + ")";
            return target.reference && !target.ownerReference ? "less_rt::deref(" + value + ")" : value;
        }
        return cppType(object) + "(" + join(args) + ")";
    }
    if (target.reference) {
        if (!target.constant && infer(e).constant)
            throw Diagnostic(e->loc, "cannot bind a mutable reference to a constant");
        auto r = expression(e);
        if (classType(infer(e)) && (!infer(e).reference || infer(e).ownerReference) && !target.ownerReference)
            r = "less_rt::deref(" + r + ")";
        return r;
    }
    if (e && classBaseDistance(infer(e), target) > 0)
        return cppType(target) + "(" + expression(e, true) + ")";
    if (e && e->kind == Expr::Name) {
        auto source = symbol(e->text);
        const auto owner = typeDecl(currentClass);
        bool generic =
            currentFunction && std::find(currentFunction->generics.begin(), currentFunction->generics.end(),
                                         target.name) != currentFunction->generics.end();
        generic |= owner && std::find(owner->generics.begin(), owner->generics.end(), target.name) !=
                                owner->generics.end();
        if (generic && source && source->parameter && !source->type.reference && !source->type.constant) {
            auto value = expression(e);
            return "less_rt::pass_value(" + value + ")";
        }
    }
    return expression(e, classType(target) || classType(infer(e)));
}
std::string Emitter::initializerList(E e, Type target) {
    if (target.arrays.empty() || target.pointer)
        throw Diagnostic(e->loc, "initializer list requires an explicit array type");
    if (target.reference && !target.constant)
        throw Diagnostic(e->loc, "cannot bind a mutable reference to a temporary initializer list");
    auto dimension = target.arrays.back();
    if (dimension == "..")
        throw Diagnostic(e->loc, "cannot initialize a non-owning slice from a temporary list");
    target.reference = false;
    target.constant = false;
    Type element = target;
    element.arrays.pop_back();
    std::size_t capacity = e->children.size();
    if (!dimension.empty()) {
        dimension.erase(std::remove(dimension.begin(), dimension.end(), '_'), dimension.end());
        std::string digits = dimension;
        int base = 10;
        if (digits.starts_with("0x")) {
            base = 16;
            digits = digits.substr(2);
        } else if (digits.starts_with("0b")) {
            base = 2;
            digits = digits.substr(2);
        }
        try {
            std::size_t used = 0;
            auto size = std::stoull(digits, &used, base);
            if (used != digits.size() || size > std::numeric_limits<std::size_t>::max())
                throw std::out_of_range("array length");
            capacity = static_cast<std::size_t>(size);
        } catch (const std::exception &) {
            throw Diagnostic(e->loc, "fixed array length must be a non-negative integer");
        }
        if (e->children.size() > capacity)
            throw Diagnostic(e->loc, "too many initializer elements for fixed array of length " +
                                         std::to_string(capacity));
        // Use the same decimal extent in the wrapper and its std::array storage.
        target.arrays.back() = std::to_string(capacity);
    }
    auto outerPending = std::move(pending);
    pending.clear();
    std::vector<std::string> values, preparation;
    bool needsStaging = false;
    for (auto &child : e->children) {
        values.push_back("less_rt::array_element<" + cppType(element) + ">(" + consume(child, element) + ")");
        preparation.push_back(std::move(pending));
        pending.clear();
        needsStaging = needsStaging || !preparation.back().empty();
    }
    pending = std::move(outerPending);
    if (needsStaging) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            auto temp = "__lr_element_" + std::to_string(unique++);
            pending += preparation[i] + "auto " + temp + " = " + values[i] + ";\n";
            values[i] = "std::move(" + temp + ")";
        }
    }
    auto storage =
        "std::array<" + cppType(element) + ", " + std::to_string(capacity) + ">{" + join(values) + "}";
    if (dimension.empty())
        return cppType(target) + "::from_array(" + storage + ")";
    return cppType(target) + "{" + storage + "}";
}
std::vector<std::string> Emitter::constructorArguments(Type target, const std::vector<E> &arguments) {
    auto owner = typeRecord(target);
    std::vector<D> constructors, fields;
    if (owner)
        for (auto d : owner->members) {
            if (d->kind == Decl::Constructor)
                constructors.push_back(d);
            if (d->kind == Decl::Variable && !d->has("static"))
                fields.push_back(d);
        }
    D selected;
    if (!constructors.empty())
        selected = selectOverload(constructors, arguments, {}, target, target.loc);
    std::map<std::string, Type> bindings;
    if (owner)
        for (std::size_t i = 0; i < owner->generics.size() && i < target.args.size(); ++i)
            bindings[owner->generics[i]] = target.args[i];
    std::function<Type(Type)> substitute = [&](Type type) {
        for (auto &arg : type.args)
            arg = substitute(arg);
        if (auto i = bindings.find(type.name); i != bindings.end()) {
            auto value = i->second;
            value.reference |= type.reference;
            value.constant |= type.constant;
            value.pointer |= type.pointer;
            value.nullable |= type.nullable;
            value.arrays.insert(value.arrays.end(), type.arrays.begin(), type.arrays.end());
            return value;
        }
        return type;
    };
    std::vector<std::string> result;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (selected && i < selected->params.size()) {
            auto p = selected->params[i];
            if (p->has("new"))
                result.push_back(classType(p->type) ? "less_rt::clone_owner(less_rt::deref(" +
                                                          expression(arguments[i]) + "))"
                                                    : "less_rt::clone(" + expression(arguments[i]) + ")");
            else
                result.push_back(consume(arguments[i], p->type));
        } else if (i < fields.size())
            result.push_back(consume(arguments[i], substitute(fields[i]->type)));
        else
            result.push_back(constructorArgument(arguments[i]));
    }
    return result;
}
std::string Emitter::constructorArgument(E e) {
    if (e->kind != Expr::Tuple)
        return expression(e);
    std::vector<std::string> args;
    for (auto &child : e->children)
        args.push_back(constructorArgument(child));
    return "less_rt::target_tuple(" + join(args) + ")";
}
std::string Emitter::expression(E e, bool move) {
    if (!e)
        return {};
    if (auto import = moduleImport(e))
        for (std::size_t index = 0; index < modules.size(); ++index)
            if (modules[index].name == import->name)
                return "__lr_module_" + std::to_string(index);
    switch (e->kind) {
    case Expr::Name: {
        if (e->text == "this")
            return thisExpression;
        if (e->text == "super")
            unsupported(e->loc, "super constructor chaining");
        auto s = symbol(e->text);
        if (s && s->moved)
            throw Diagnostic(e->loc, "use of moved value '" + e->text + "'");
        if (move && s && s->borrowed && classType(s->type))
            throw Diagnostic(e->loc, "partial moves from a pattern or collection element are forbidden");
        auto out = !e->typeArgs.empty() && typeQualifier(e) ? cppType(infer(e), true) : id(e->text);
        if (!s) {
            auto visible = visibleFunctions(e->text);
            if (visible.size() == 1 && visible[0]->has("__extern"))
                out = e->text;
        }
        if (s && s->type.nullable && nonnull.contains(e->text))
            out = "less_rt::unwrap(" + out + ")";
        if (!s && !currentClass.empty()) {
            auto member = findMember(named(currentClass), e->text);
            if (member && member->kind == Decl::Property)
                out = id("__get_" + e->text) + "()";
        }
        if (move && s && classType(s->type) && !s->type.reference) {
            if (s->declaration && s->declaration->has("static"))
                throw Diagnostic(e->loc, "cannot move a static variable; clone it to obtain an owned value");
            if (s->type.constant || s->parameter)
                throw Diagnostic(e->loc, "cannot move an immutable or borrowed value");
            checkBorrowedOwner(e->text, e->loc, "move");
            s->moved = true;
            out = "std::move(" + out + ")";
        }
        return out;
    }
    case Expr::Literal: {
        if (e->text == "null")
            return "less_rt::null";
        if (e->literalKind == TokenKind::String)
            return "less_rt::String(" + cppLiteral(e->text) + ", sizeof(" + cppLiteral(e->text) + ")-1)";
        if (e->literalKind == TokenKind::Character)
            return "static_cast<less_rt::u8>(" + cppLiteral(e->text) + ")";
        if (e->literalKind == TokenKind::Interpolation) {
            std::vector<std::string> parts;
            std::string literal;
            auto flush = [&] {
                if (!literal.empty()) {
                    auto q = cppLiteral("\"" + literal + "\"");
                    parts.push_back("less_rt::String(" + q + ", sizeof(" + q + ")-1)");
                    literal.clear();
                }
            };
            auto text = e->text.substr(2, e->text.size() - 3);
            for (std::size_t i = 0; i < text.size();) {
                if (text[i] == '\\' && i + 1 < text.size()) {
                    literal += text.substr(i, 2);
                    i += 2;
                    continue;
                }
                if (text[i] == '{' && i + 1 < text.size() && text[i + 1] == '{') {
                    literal += '{';
                    i += 2;
                    continue;
                }
                if (text[i] == '}' && i + 1 < text.size() && text[i + 1] == '}') {
                    literal += '}';
                    i += 2;
                    continue;
                }
                if (text[i] == '{') {
                    flush();
                    auto start = ++i;
                    int depth = 1;
                    while (i < text.size() && depth) {
                        if (text[i] == '{')
                            ++depth;
                        else if (text[i] == '}')
                            --depth;
                        if (depth)
                            ++i;
                    }
                    if (depth)
                        throw Diagnostic(e->loc, "unterminated interpolation expression");
                    auto embedded = Parser(lex(text.substr(start, i - start), e->loc.file)).parseExpression();
                    auto t = infer(embedded);
                    auto formatter = t.name == "char" && t.arrays.empty() && !t.pointer && !t.nullable
                                         ? "less_rt::char_to_string("
                                         : "less_rt::to_string(";
                    parts.push_back(formatter + expression(embedded) + ")");
                    ++i;
                } else if (text[i] == '}')
                    throw Diagnostic(e->loc, "unmatched interpolation brace");
                else
                    literal += text[i++];
            }
            flush();
            return parts.empty() ? "less_rt::String{}" : "(" + join(parts, " + ") + ")";
        }
        auto text = e->text;
        text.erase(std::remove(text.begin(), text.end(), '_'), text.end());
        if (e->literalKind == TokenKind::Number && !text.starts_with("0x") && !text.starts_with("0b") &&
            text.find_first_of(".eEf") == std::string::npos)
            while (text.size() > 1 && text.front() == '0')
                text.erase(text.begin());
        if (e->literalKind == TokenKind::Number && infer(e).name == "float" &&
            text.find_first_of(".eE") == std::string::npos)
            text.insert(text.size() - 1, ".0");
        return text;
    }
    case Expr::Unary: {
        if (e->resolved && e->resolved->kind == Decl::Operator)
            return operatorCall(e->resolved, e->children[0], {}, e->loc);
        if (e->text == "unsafe") {
            UnsafeScope scope(unsafeDepth);
            return "(" + expression(e->children[0], move) + ")";
        }
        if (e->text == "await") {
            if (!currentFunction || !currentFunction->has("async"))
                throw Diagnostic(e->loc, "await requires an async function");
            auto operand = expression(e->children[0]);
            auto type = infer(e->children[0]);
            if (type.reference)
                throw Diagnostic(e->loc, "await must consume an owned Task");
            if (e->children[0]->kind == Expr::Name)
                if (auto value = symbol(e->children[0]->text))
                    value->moved = true;
            auto awaited = "(co_await std::move(" + operand + "))";
            if (type.taskErrors.empty())
                return awaited;
            auto temp = "__lr_await_" + std::to_string(unique++);
            pending += "auto " + temp + " = " + awaited + ";\nif (" + temp + ".error) {\n" +
                       errorTransfer("*" + temp + ".error", e->loc) + "}\n";
            return "std::move(*" + temp + ".value)";
        }
        if (e->text == "comptime")
            return "([]() consteval { return " + expression(e->children[0]) + "; }())";
        if (e->text == "&") {
            auto value = expression(e->children[0]);
            if (unsafeDepth && classType(infer(e->children[0])))
                value = "less_rt::deref(" + value + ")";
            return (unsafeDepth ? "std::addressof(" : "less_rt::deref(") + value + ")";
        }
        if (e->text == "*" && unsafeDepth == 0)
            throw Diagnostic(e->loc, "raw pointer dereference requires unsafe block");
        return e->flag ? "(" + expression(e->children[0]) + e->text + ")"
                       : "(" + e->text + expression(e->children[0]) + ")";
    }
    case Expr::Conditional: {
        auto condition = expression(e->children[0]);
        auto conditionPending = std::move(pending);
        pending.clear();
        auto savedNonnull = nonnull;
        auto before = scopes;
        auto result = infer(e);
        const bool nullableBorrow = nullableClassBorrow(result);
        auto yesRefined = nonnullOn(e->children[0], true);
        nonnull.insert(yesRefined.begin(), yesRefined.end());
        auto yes = nullableBorrow ? consume(e->children[1], result) : expression(e->children[1], move);
        auto yesPending = std::move(pending);
        pending.clear();
        auto yesScopes = scopes;
        auto yesNonnull = nonnull;
        scopes = before;
        nonnull = savedNonnull;
        auto noRefined = nonnullOn(e->children[0], false);
        nonnull.insert(noRefined.begin(), noRefined.end());
        auto no = nullableBorrow ? consume(e->children[2], result) : expression(e->children[2], move);
        auto noPending = std::move(pending);
        pending = conditionPending;
        for (auto it = nonnull.begin(); it != nonnull.end();) {
            if (!yesNonnull.contains(*it))
                it = nonnull.erase(it);
            else
                ++it;
        }
        for (std::size_t i = 0; i < scopes.size(); ++i)
            for (auto &[name, symbol] : scopes[i])
                symbol.mergeFlow(yesScopes[i][name]);
        if (result.nullable && !nullableBorrow) {
            yes = cppType(result) + "(" + yes + ")";
            no = cppType(result) + "(" + no + ")";
        }
        if (yesPending.empty() && noPending.empty())
            return "(" + condition + " ? " + yes + " : " + no + ")";
        auto temp = "__lr_conditional_" + std::to_string(unique++);
        if (result.name == "void") {
            pending +=
                "if (" + condition + ") {\n" + yesPending + yes + ";\n} else {\n" + noPending + no + ";\n}\n";
            return "less_rt::Unit{}";
        }
        if (result.name == "var")
            throw Diagnostic(e->loc,
                             "conditional expression with throwing branches needs known result types");
        auto storage = result;
        storage.reference = false;
        storage.constant = result.reference && result.constant;
        auto storageType = nullableBorrow ? cppType(result) : result.reference
                               ? "std::reference_wrapper<" + cppType(storage, !result.ownerReference) + ">"
                               : cppType(storage);
        if (result.reference && !nullableBorrow) {
            yes = "std::ref(" + yes + ")";
            no = "std::ref(" + no + ")";
        }
        pending += "std::optional<" + storageType + "> " + temp + ";\nif (" + condition + ") {\n" +
                   yesPending + temp + ".emplace(" + yes + ");\n} else {\n" + noPending + temp + ".emplace(" +
                   no + ");\n}\n";
        return result.reference && !nullableBorrow ? temp + "->get()" : "std::move(*" + temp + ")";
    }
    case Expr::Binary: {
        auto a = e->children[0], b = e->children[1];
        auto op = e->text;
        if (e->resolved && e->resolved->kind == Decl::Operator)
            return operatorCall(e->resolved, a, {b}, e->loc);
        if (op == "=" || op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" || op == "^=" ||
            op == "^^=" || op == "&=" || op == "|=" || op == "<<=" || op == ">>=") {
            auto root = rootName(a);
            auto s = symbol(root);
            if (s && s->type.constant)
                throw Diagnostic(e->loc, "cannot assign to constant '" + root + "'");
            if (s && s->parameter && classType(s->type) && !s->type.reference)
                throw Diagnostic(e->loc, "class parameters are immutable borrows");
            if (op == "=" && a->kind == Expr::Name)
                checkBorrowedOwner(root, e->loc, "replace");
            auto parent = a->kind == Expr::Member ? a->children[0] : E{};
            auto m = parent ? findMember(infer(parent), a->text) : a->resolved;
            if (m && m->kind == Decl::Property) {
                bool setter = false, getter = false;
                for (auto accessor : m->members) {
                    setter |= accessor->name == "set";
                    getter |= accessor->name == "get";
                }
                if (!setter)
                    throw Diagnostic(e->loc, "property is read-only");
                if (op != "=" && !getter)
                    throw Diagnostic(e->loc, "compound assignment requires a getter");
                std::string access;
                if (parent && typeQualifier(parent))
                    access = expression(parent) + "::";
                else if (parent) {
                    auto receiver = "__lr_property_" + std::to_string(unique++);
                    pending += "auto&& " + receiver + " = less_rt::deref(" + expression(parent) + ");\n";
                    access = receiver + ".";
                }
                std::string old;
                if (op != "=") {
                    old = "__lr_previous_" + std::to_string(unique++);
                    pending += "auto " + old + " = " + access + id("__get_" + a->text) + "();\n";
                }
                auto propertyType = infer(a);
                auto right = consume(b, propertyType);
                auto value = right;
                if (op != "=") {
                    auto binary = op.substr(0, op.size() - 1);
                    if (binary == "/" || binary == "%" || binary == "^")
                        value = "less_rt::" +
                                std::string(binary == "/"   ? "divide"
                                            : binary == "%" ? "modulo"
                                                            : "power") +
                                "(" + old + ", " + right + ")";
                    else if (binary == "<<" || binary == ">>")
                        value = "less_rt::shift(" + old + ", " + right + ", " +
                                (binary == "<<" ? "true" : "false") + ")";
                    else
                        value = "(" + old + " " + (binary == "^^" ? "^" : binary) + " " + right + ")";
                }
                auto assigned = "__lr_assigned_" + std::to_string(unique++);
                pending += cppType(propertyType) + " " + assigned + " = " + value + ";\n";
                pending += access + id("__set_" + a->text) + "(" +
                           (classType(propertyType) ? "less_rt::deref(" + assigned + ")" : assigned) + ");\n";
                return assigned;
            }
            std::string left;
            if (op == "=" && a->kind == Expr::Name && s) {
                s->moved = false;
                left = id(a->text);
            } else
                left = expression(a);
            auto target = a->kind == Expr::Name && s && s->type.nullable ? s->type : infer(a);
            const bool rebindsView = nullableClassBorrow(target) ||
                (!target.reference && std::find(target.arrays.begin(), target.arrays.end(), "..") !=
                                          target.arrays.end());
            if (op == "=" && rebindsView && !unsafeDepth &&
                (a->kind != Expr::Name || !s || !s->local) && !storageRoots(b).empty())
                throw Diagnostic(b->loc, "cannot store a borrowed view in untracked storage", "S_LIFETIME");
            if (op == "=" && ((!rebindsView && !target.arrays.empty()) ||
                             (a->kind == Expr::Member && typeRecord(target))))
                checkStorageMutation(a, e->loc);
            if ((target.ownerReference && a->kind == Expr::Name) ||
                ((op == "=" || op == "+=") && target.name == "string" && target.arrays.empty() &&
                 !target.pointer))
                checkStorageMutation(a, e->loc);
            if (a->kind == Expr::Index) {
                if (classType(target))
                    checkStorageMutation(a->children[0], e->loc);
                if (target.ownerReference) {
                    target.reference = false;
                    target.ownerReference = false;
                }
            }
            auto right = consume(b, target);
            if (op == "=") {
                if (auto binding = symbol(root))
                    binding->moved = false;
                if (auto view = symbol(root); a->kind == Expr::Name && view && rebindsView) {
                    auto sources = storageRoots(b);
                    for (const auto &name : sources)
                        if (auto owner = symbol(name); owner && owner->depth > view->depth)
                            throw Diagnostic(b->loc, "borrowed storage cannot outlive '" + name + "'", "S_LIFETIME");
                    if (temporaryThisBorrow(b) || (nullableClassBorrow(target) && temporaryNullableBorrow(b)))
                        throw Diagnostic(b->loc, "cannot bind a reference or slice to a temporary object", "S_LIFETIME");
                    view->borrowSources = std::move(sources);
                    view->origin.clear();
                    view->borrowLocation = b->loc;
                }
            }
            nonnull.erase(root);
            if (op == "^=")
                return "less_rt::power_assign(" + left + ", " + right + ")";
            if (op == "/=" || op == "%=")
                return std::string("less_rt::") + (op == "/=" ? "divide_assign(" : "modulo_assign(") + left +
                       ", " + right + ")";
            if (op == "^^=")
                op = "^=";
            return "(" + left + " " + op + " " + right + ")";
        }
        if ((op == "==" || op == "!=") && (a->text == "null" || b->text == "null")) {
            auto operand = a->text == "null" ? b : a;
            auto saved = nonnull;
            nonnull.erase(rootName(operand));
            auto x = expression(operand);
            nonnull = saved;
            return (op == "!=" ? "!" : "") + std::string("less_rt::is_null(") + x + ")";
        }
        if (op == "&&" || op == "||" || op == "??") {
            auto beforeLeft = nonnull;
            if (op == "??")
                nonnull.erase(rootName(a));
            const bool borrowed = op == "??" && nullableClassBorrow(infer(a));
            if (borrowed && (temporaryNullableBorrow(b) || temporaryThisBorrow(b)))
                throw Diagnostic(b->loc, "a nullable reference fallback cannot borrow a temporary object",
                                 "S_LIFETIME");
            auto left = expression(a);
            nonnull = beforeLeft;
            auto saved = nonnull;
            auto refined = nonnullOn(a, op == "&&");
            nonnull.insert(refined.begin(), refined.end());
            auto leftPending = std::move(pending);
            pending.clear();
            auto right = borrowed ? consume(b, infer(e)) : expression(b);
            nonnull = saved;
            auto rightPending = std::move(pending);
            pending = leftPending;
            if (rightPending.empty()) {
                if (op == "??")
                    return "less_rt::coalesce(" + left + ", [&]" +
                           (borrowed ? " -> " + cppType(infer(e)) : std::string{}) +
                           " { return " + right + "; })";
                return "(" + left + " " + op + " " + right + ")";
            }
            auto temp = "__lr_short_" + std::to_string(unique++);
            if (op == "??") {
                auto optional = temp + "_optional";
                pending += "auto " + optional + " = " + left + ";\n";
                if (borrowed) {
                    auto type = infer(e);
                    type.nullable = true;
                    auto wrapper = cppType(type);
                    pending += wrapper + " " + temp + ";\nif (" + optional + ") { " + temp +
                               " = " + optional + "; } else {\n" + rightPending + temp +
                               " = " + wrapper + "(" + right + ");\n}\n";
                    return "less_rt::unwrap(" + temp + ")";
                }
                pending += "std::remove_cvref_t<decltype(*" + optional + ")> " + temp + "{};\nif (" +
                           optional + ") { " + temp + " = *" + optional + "; } else {\n" + rightPending +
                           temp + " = " + right + ";\n}\n";
            } else {
                pending += "bool " + temp + " = static_cast<bool>(" + left + ");\nif (" +
                           (op == "||" ? "!" : "") + temp + ") {\n" + rightPending + temp +
                           " = static_cast<bool>(" + right + ");\n}\n";
            }
            return temp;
        }
        auto left = expression(a), right = expression(b);
        if (op == "/" || op == "%")
            return std::string("less_rt::") + (op == "/" ? "divide(" : "modulo(") + left + ", " + right + ")";
        if (op == "<<" || op == ">>")
            return "less_rt::shift(" + left + ", " + right + ", " + (op == "<<" ? "true" : "false") + ")";
        if (op == "^")
            return "less_rt::power(" + left + ", " + right + ")";
        if (op == ".." || op == "..=")
            return "less_rt::range(" + left + ", " + right + ", " + (op == "..=" ? "true" : "false") + ")";
        if (op == "^^")
            op = "^";
        return "(" + left + " " + op + " " + right + ")";
    }
    case Expr::Call:
        return call(e);
    case Expr::Member: {
        if (move && classType(infer(e)))
            throw Diagnostic(e->loc, "partial moves of fields are forbidden");
        auto parent = e->children[0];
        auto t = infer(parent);
        auto p = expression(parent);
        if (!e->text.empty() && std::isdigit(static_cast<unsigned char>(e->text[0])))
            return "std::get<" + e->text + ">(" + p + ")";
        std::string field = id(e->text);
        if (e->resolved && e->resolved->has("__extern"))
            field = e->resolved->name;
        if (t.name == "string" || !t.arrays.empty() || t.name == "map")
            field = e->text;
        if (auto m = findMember(t, e->text)) {
            if (m->kind == Decl::Property)
                field = id("__get_" + e->text) + "()";
            else if (!m->nativeModule.empty())
                field = id(m->nativeName());
        }
        if (typeQualifier(e) && !e->typeArgs.empty()) {
            std::vector<std::string> arguments;
            for (auto &argument : e->typeArgs)
                arguments.push_back(cppType(argument));
            field += "<" + join(arguments) + ">";
        }
        if (auto decl = typeQualifier(parent)) {
            if (decl->kind == Decl::Enum) {
                bool payload = false;
                for (auto &v : decl->members)
                    if (v->name == e->text)
                        payload = !v->params.empty();
                return p + "::" + field + (payload ? "" : "()");
            }
            return p + "::" + field;
        }
        if (moduleImport(parent))
            return p + "::" + field;
        if (e->flag)
            return "less_rt::safe_map(" + p + ", [&](auto& __lr_value) { return less_rt::deref(__lr_value)." +
                   field + "; })";
        if (t.nullable && t.arrays.empty())
            throw Diagnostic(e->loc, "nullable value requires a null check or safe navigation '?.'");
        return "less_rt::deref(" + p + ")." + field;
    }
    case Expr::Index: {
        std::vector<E> indices(e->children.begin() + 1, e->children.end());
        if (move && classType(infer(e))) {
            auto indexed = infer(e->children[0]);
            auto operation = e->resolved;
            if (!operation && indexed.arrays.empty() && typeDecl(indexed.name))
                operation = selectOverload(memberFunctions(indexed, "[]"), indices, {}, indexed, e->loc);
            if (!operation || !operation->has("__owned_this"))
                throw Diagnostic(
                    e->loc, "partial moves of collection elements are forbidden; use pop to transfer ownership");
        }
        if (e->resolved && e->resolved->kind == Decl::Operator)
            return operatorCall(e->resolved, e->children[0], indices, e->loc);
        auto parent = expression(e->children[0]);
        if (auto type = infer(e->children[0]); type.arrays.empty() && typeDecl(type.name))
            parent = "less_rt::deref(" + parent + ")";
        if (indices.size() > 1) {
            std::vector<std::string> values;
            for (auto index : indices)
                values.push_back(expression(index));
            return "less_rt::deref(" + parent + ")." + id("__index") + "(" + join(values) + ")";
        }
        auto fixed = infer(e->children[0]);
        if (!fixed.arrays.empty() && !fixed.pointer) {
            const auto &extent = fixed.arrays.back();
            if (!extent.empty() && extent != ".." && !inferredExtent(extent))
                if (auto index = integerLiteral(e->children[1]);
                    index && !index->negative && index->magnitude < std::stoull(extent))
                    return "std::get<" + std::to_string(index->magnitude) + ">((" + parent + ").storage)";
        }
        return "(" + parent + ")[" + expression(e->children[1]) + "]";
    }
    case Expr::Slice: {
        auto a = expression(e->children[0]);
        auto first = e->children[1] ? expression(e->children[1]) : "0";
        auto end = e->children[2] ? "std::optional<std::size_t>(" + expression(e->children[2]) + ")"
                                  : "std::nullopt";
        return "less_rt::slice(" + a + ", " + first + ", " + end + ", " + (e->flag ? "true" : "false") + ")";
    }
    case Expr::Tuple: {
        std::vector<std::string> args;
        for (auto &a : e->children)
            args.push_back(expression(a));
        return "std::make_tuple(" + join(args) + ")";
    }
    case Expr::InitializerList:
        throw Diagnostic(e->loc, "initializer list requires an explicit array type");
    case Expr::New: {
        if (e->flag)
            unsupported(e->loc, "placement allocation");
        auto d = typeDecl(e->type.name);
        if (d && d->has("static"))
            throw Diagnostic(e->loc, "cannot instantiate a static class");
        auto args = constructorArguments(e->type, e->children);
        return cppType(e->type) + (classType(e->type) ? "::make(" : "(") + join(args) + ")";
    }
    case Expr::Cast: {
        auto source = infer(e->children[0]);
        if ((source.pointer || e->type.pointer) && unsafeDepth == 0)
            throw Diagnostic(e->loc, "pointer casts require unsafe block");
        if (e->resolved && !e->resolved->errors.empty())
            return operatorCall(e->resolved, e->children[0], {}, e->loc);
        const auto &target = e->type;
        const auto to = expandAlias(target);
        if (nullableClassBorrow(to))
            return consume(e->children[0], target);
        if (!to.reference && classBaseDistance(source, to) > 0)
            return consume(e->children[0], target);
        auto value = expression(e->children[0]);
        if (target.name == "string" && target.arrays.empty() && !target.pointer && !target.nullable &&
            !target.reference) {
            if (source.pointer || source.nullable)
                throw Diagnostic(e->loc, "as string requires a non-null value, not a raw pointer");
            auto formatter = source.name == "char" && source.arrays.empty() ? "less_rt::char_to_string("
                                                                            : "less_rt::to_string(";
            return formatter + value + ")";
        }
        if (auto d = typeDecl(source.name); d && source.arrays.empty() && !source.pointer &&
                                            (d->kind == Decl::Class || d->kind == Decl::Struct)) {
            if (source.nullable)
                throw Diagnostic(e->loc, "check a nullable value before using operator as");
            return "static_cast<" + cppType(target) + ">(less_rt::deref(" + value + "))";
        }
        const auto from = expandAlias(source);
        auto floating = [](const Type &type) {
            return type.name == "float" || type.name == "double" ||
                   type.name == "f32" || type.name == "f64";
        };
        if (numericType(from) && floating(from) && numericType(to) && !floating(to) &&
            !to.reference && to.name != "bool")
            return "less_rt::float_to_integer<" + cppType(target) + ">(" + value + ")";
        return std::string(source.pointer || e->type.pointer ? "reinterpret_cast<" : "static_cast<") +
               cppType(e->type) + ">(" + value + ")";
    }
    case Expr::Sizeof: {
        auto t = e->type;
        // sizeof(identifier) is parsed as a type first; distinguish known variables here.
        if (!t.empty() && symbol(t.name))
            return "sizeof(" + id(t.name) + ")";
        return "sizeof(" + (t.empty() ? expression(e->children[0]) : cppType(t, true)) + ")";
    }
    case Expr::Offsetof:
        return "offsetof(" + cppType(e->type, true) + ", " + id(e->text) + ")";
    case Expr::Lambda: {
        std::vector<std::string> caps;
        bool explicitCaps = !e->captures.empty();
        if (!explicitCaps)
            caps.push_back("&");
        for (auto &c : e->captures) {
            if (c == "this" || c == "&this") {
                caps.push_back("this");
                continue;
            }
            if (c.starts_with("new ")) {
                auto name = c.substr(4);
                auto x = std::make_shared<Expr>();
                x->kind = Expr::Name;
                x->loc = e->loc;
                x->text = name;
                auto captureValue = expression(x);
                caps.push_back(id(name) + " = " +
                               (classType(infer(x))
                                    ? "less_rt::clone_owner(less_rt::deref(" + captureValue + "))"
                                    : "less_rt::clone(" + captureValue + ")"));
            } else
                caps.push_back("&" + id(c.starts_with('&') ? c.substr(1) : c));
        }
        scopes.emplace_back();
        std::vector<std::string> params;
        for (auto &p : e->params) {
            auto t = parameterType(p);
            bind(p->name, {t, false, !p->has("new")}, p->loc);
            params.push_back(cppType(t) + " " + id(p->name));
        }
        auto saved = currentFunction;
        auto lambdaFunction = std::make_shared<Decl>();
        lambdaFunction->kind = Decl::Function;
        lambdaFunction->type = named("var");
        if (saved && saved->has("static"))
            lambdaFunction->modifiers.push_back("static");
        currentFunction = lambdaFunction;
        auto b = e->body ? block(e->body) : "{ return " + expression(e->children[0]) + "; }";
        currentFunction = saved;
        scopes.pop_back();
        return "[" + join(caps) + "](" + join(params) + ") mutable " + b;
    }
    case Expr::Switch:
        return "([&]() " + switchCode(e->body, true) + "())";
    }
    throw Diagnostic(e->loc, "invalid expression node");
}
std::string Emitter::operatorCall(D method, E receiver, const std::vector<E> &arguments, Location loc) {
    auto member = std::make_shared<Expr>();
    member->kind = Expr::Member;
    member->text = method->name;
    member->children = {receiver};
    member->loc = loc;
    auto invocation = std::make_shared<Expr>();
    invocation->kind = Expr::Call;
    invocation->children = {member};
    invocation->children.insert(invocation->children.end(), arguments.begin(), arguments.end());
    invocation->resolved = method;
    invocation->typeChecked = true;
    invocation->loc = loc;
    return call(invocation);
}
std::string Emitter::call(E e) {
    if (!e->reflection.empty())
        return reflectionCall(e);
    if (e->resolved && e->resolved->has("__memory_intrinsic"))
        return memoryCall(e);
    auto target = e->children[0];
    if (e->resolved && e->resolved->kind == Decl::Operator && e->resolved->name == "()" &&
        !(target->kind == Expr::Member && target->text == "()"))
        return operatorCall(e->resolved, target, {e->children.begin() + 1, e->children.end()}, e->loc);
    D f;
    std::string callee;
    bool extension = false;
    if (target->kind == Expr::Name || target->kind == Expr::Member) {
        if (auto d = typeQualifier(target)) {
            auto t = infer(target);
            if (d->has("static"))
                throw Diagnostic(e->loc, "cannot instantiate a static class");
            std::vector<E> values(e->children.begin() + 1, e->children.end());
            auto args = constructorArguments(t, values);
            return cppType(t) + (classType(t) ? "::make(" : "(") + join(args) + ")";
        }
    }
    if (target->kind == Expr::Name || target->kind == Expr::Member)
        f = resolveCall(e, &extension);
    if (f)
        for (const auto &storage : f->invalidates) {
            const auto record = typeRecord(storage);
            for (auto &scope : scopes)
                for (auto &[name, value] : scope)
                    if (value.type.arrays.empty() && !value.type.pointer && symbol(name) == &value &&
                        typeRecord(value.type) == record) {
                        auto affected = std::make_shared<Expr>();
                        affected->kind = Expr::Name;
                        affected->text = name;
                        affected->loc = e->loc;
                        checkStorageMutation(affected, e->loc);
                    }
        }
    if (f) {
        const std::size_t offset = extension ? 1 : 0;
        for (std::size_t i = 1; i < e->children.size() && i - 1 + offset < f->params.size(); ++i) {
            const auto parameter = parameterType(f->params[i - 1 + offset]);
            if (parameter.reference && !parameter.constant)
                checkStorageMutation(e->children[i], e->loc);
        }
    }
    if (target->kind == Expr::Member) {
        auto t = infer(target->children[0]);
        // A mutable receiver can invalidate views regardless of the method's name.
        // Built-in arrays lack a declaration, so model their storage operations here.
        static const std::set<std::string> arrayMutators = {
            "push", "pushBack", "pop", "takeLast", "resize", "reserve", "insert", "removeAt", "clear"};
        if ((extension && f && f->params[0]->type.reference && !f->params[0]->type.constant) ||
            (f && !extension && !f->owner.empty() && !f->has("static") && !f->has("__const_method") &&
             !(f->kind == Decl::Operator && f->name == "[]")) ||
            (!t.arrays.empty() && arrayMutators.contains(target->text)) ||
            (t.name == "map" && target->text == "erase"))
            checkStorageMutation(target->children[0], e->loc);
        if (target->flag) {
            if (f && f->has("__returns_this"))
                throw Diagnostic(e->loc,
                                 "use a null check before calling a 'this' method on a nullable object");
            if (f && (!f->errors.empty() || f->type.reference || f->type.name == "void"))
                throw Diagnostic(
                    e->loc, "use a null check before calling a throwing, reference-returning or void method");
            auto outerPending = std::move(pending);
            pending.clear();
            std::vector<std::string> args;
            if (extension)
                args.push_back("less_rt::deref(__lr_value)");
            for (std::size_t i = 1; i < e->children.size(); ++i) {
                auto argument = e->children[i];
                if (f) {
                    auto parameter = f->params[i - 1 + static_cast<int>(extension)];
                    if (parameter->has("new"))
                        args.push_back(std::string(classType(parameter->type)
                                                       ? "less_rt::clone_owner(less_rt::deref("
                                                       : "less_rt::clone(") +
                                       expression(argument) + (classType(parameter->type) ? "))" : ")"));
                    else
                        args.push_back(consume(argument, parameter->type));
                } else
                    args.push_back(expression(argument));
            }
            if (!pending.empty())
                throw Diagnostic(e->loc, "use a null check before safe navigation with throwing arguments");
            pending = outerPending;
            std::string suffix;
            if (f && !f->resolvedTypeArgs.empty()) {
                std::vector<std::string> names;
                for (auto type : f->resolvedTypeArgs)
                    names.push_back(cppType(type));
                suffix = "<" + join(names) + ">";
            }
            auto invocation = extension ? id(f->name) :
                              "less_rt::deref(__lr_value)." + id(f ? f->nativeName() : target->text);
            if (f && args.size() == f->params.size() && !extension && !f->has("static")) {
                Type owner;
                owner.name = f->owner;
                if (owner.name == t.name)
                    owner.args = t.args;
                std::vector<std::string> parameters;
                for (auto parameter : f->params)
                    parameters.push_back(cppType(parameter->type));
                auto ownerName = cppType(owner, true);
                invocation = "(less_rt::deref(__lr_value).*static_cast<" + resultType(f) + " (" + ownerName +
                             "::*)(" + join(parameters) + ")" + (f->has("__const_method") ? " const" : "") +
                             ">(&" + ownerName + "::" + id(f->nativeName()) + suffix + "))";
                suffix.clear();
            }
            return "less_rt::safe_map(" + expression(target->children[0]) +
                   ", [&](auto& __lr_value) { return " + invocation + suffix + "(" + join(args) + "); })";
        }
    }

    std::string templateSuffix;
    auto appliedTypes = f && !f->resolvedTypeArgs.empty() ? f->resolvedTypeArgs : target->typeArgs;
    if (!appliedTypes.empty()) {
        std::vector<std::string> names;
        for (auto &t : appliedTypes) {
            if (t.name == "function" || t.name == "unknown")
                break;
            names.push_back(cppType(t));
        }
        if (!names.empty())
            templateSuffix = "<" + join(names) + ">";
    }
    const bool opaque = std::any_of(appliedTypes.begin(), appliedTypes.end(), [](const Type &t) {
        return t.name == "function" || t.name == "unknown";
    });
    const bool complete =
        f && !opaque && e->children.size() - 1 + static_cast<int>(extension) == f->params.size();
    if (complete && !f->has("comptime")) {
        std::vector<std::string> parameterTypes;
        for (auto p : f->params)
            parameterTypes.push_back(cppType(p->type));
        const bool instance =
            !extension && !f->owner.empty() && !f->has("static") && !types[f->owner]->has("static");
        if (instance) {
            Type owner;
            owner.name = f->owner;
            if (target->kind == Expr::Member) {
                auto receiver = infer(target->children[0]);
                if (receiver.name == owner.name)
                    owner.args = receiver.args;
                owner.taskErrors = receiver.taskErrors;
            } else if (auto declaration = typeDecl(owner.name)) {
                for (auto generic : declaration->generics)
                    owner.args.push_back(named(generic));
            }
            auto ownerName = cppType(owner, true);
            auto receiver = target->kind == Expr::Member
                                ? "less_rt::deref(" + expression(target->children[0]) + ")"
                                : thisExpression;
            auto pointerType = resultType(f) + " (" + ownerName + "::*)(" + join(parameterTypes) + ")" +
                               (f->has("__const_method") ? " const" : "");
            auto methodName = f->kind == Decl::Operator ? operatorName(f) : id(f->nativeName());
            callee = "(" + receiver + ".*static_cast<" + pointerType + ">(&" + ownerName +
                     "::" + (templateSuffix.empty() ? "" : "template ") + methodName + templateSuffix + "))";
        } else {
            auto name = extension ? id(f->name) : expression(target);
            callee = "(static_cast<" + resultType(f) + " (*)(" + join(parameterTypes) + ")>(&" + name +
                     templateSuffix + "))";
        }
    } else if (f && f->kind == Decl::Operator) {
        callee = "less_rt::deref(" + expression(target->children[0]) + ")." + operatorName(f);
    } else {
        callee = (extension && f ? id(f->name) : expression(target)) + templateSuffix;
    }
    std::vector<std::string> args;
    if (extension)
        args.push_back("less_rt::deref(" + expression(target->children[0]) + ")");
    for (std::size_t i = 1; i < e->children.size(); ++i) {
        auto a = e->children[i];
        if (f && i + static_cast<int>(extension) <= f->params.size()) {
            auto p = f->params[i - 1 + static_cast<int>(extension)];
            if (p->has("new"))
                args.push_back(std::string(classType(p->type) ? "less_rt::clone_owner(less_rt::deref("
                                                              : "less_rt::clone(") +
                               expression(a) + (classType(p->type) ? "))" : ")"));
            else
                args.push_back(consume(a, p->type));
        } else {
            auto signature = infer(target);
            if (signature.name == "function" && i < signature.args.size()) {
                E lambda = target->kind == Expr::Lambda ? target : E{};
                if (target->kind == Expr::Name)
                    if (auto source = symbol(target->text); source && source->declaration)
                        lambda = source->declaration->initializer;
                bool copy = lambda && lambda->kind == Expr::Lambda && i <= lambda->params.size() &&
                            lambda->params[i - 1]->has("new");
                if (copy)
                    args.push_back(classType(signature.args[i - 1])
                                       ? "less_rt::clone_owner(less_rt::deref(" + expression(a) + "))"
                                       : "less_rt::clone(" + expression(a) + ")");
                else
                    args.push_back(consume(a, signature.args[i - 1]));
                continue;
            }
            auto receiver = target->kind == Expr::Member ? infer(target->children[0]) : Type{};
            bool element = !receiver.arrays.empty() && receiver.arrays.back().empty() &&
                           (((target->text == "push" || target->text == "pushBack") && i == 1) ||
                            (target->text == "insert" && i == 2));
            if (element) {
                receiver.arrays.pop_back();
                receiver.reference = receiver.constant = false;
                args.push_back(consume(a, receiver));
            } else
                args.push_back(expression(a));
        }
    }
    auto result = callee + "(" + join(args) + ")";
    if (!f && target->kind == Expr::Name && symbol(target->text) && infer(target).name != "function")
        result = "less_rt::invoke(" + callee + (args.empty() ? "" : ", " + join(args)) + ")";
    if (target->kind == Expr::Member && (target->text == "get" || target->text == "cancel") &&
        infer(target->children[0]).name == "Task" && target->children[0]->kind == Expr::Name)
        if (auto value = symbol(target->children[0]->text))
            value->moved = true;
    if (f && !f->has("async") && !f->errors.empty()) {
        if (f->has("__returns_this") && temporaryThisBorrow(e))
            throw Diagnostic(e->loc,
                             "bind the temporary object to a local before calling a throwing 'this' method");
        for (auto &error : f->errors) {
            const auto key = errorTypeKey(error);
            bool handled = false;
            for (auto &handler : catches)
                if (errorTypeKey(handler.second->declaration->type) == key)
                    handled = true;
            if (currentFunction)
                for (auto &declared : currentFunction->errors)
                    if (errorTypeKey(declared) == key)
                        handled = true;
            if (!handled)
                throw Diagnostic(e->loc,
                                 "a throwing call requires a matching catch or a throws signature for '" +
                                     typeName(error) + "'", "S_UNHANDLED_ERROR");
        }
        auto temp = "__lr_result_" + std::to_string(unique++);
        pending += "auto " + temp + " = " + result + ";\nif (" + temp + ".error) {\n" +
                   errorTransfer("*" + temp + ".error", e->loc) + "}\n";
        if (f->has("__returns_this") || f->type.reference)
            return temp + ".value->get()";
        return "std::move(*" + temp + ".value)";
    }
    return result;
}
std::string Emitter::templatePrefix(D d) {
    if (d->generics.empty() && d->extentParameters.empty())
        return {};
    std::vector<std::string> p;
    for (auto &n : d->generics) {
        auto name = id(n);
        if (!d->owner.empty()) {
            auto key = typeKey(d);
            std::replace(key.begin(), key.end(), ':', '_');
            name += "__" + key;
        }
        p.push_back("typename " + name);
    }
    for (const auto &extent : d->extentParameters)
        p.push_back("std::size_t " + extent);
    return "template<" + join(p) + ">\n";
}
std::string Emitter::payloadResultType(D d) {
    auto logical = d->has("async") ? d->type.args[0] : d->type;
    auto result = cppType(logical.name == "this" ? thisReturnType(d) : logical);
    if (d->errors.empty())
        return result;
    std::vector<std::string> errors;
    for (auto &t : d->errors)
        errors.push_back(errorTypeKey(t));
    return "less_rt::Result<" + (logical.name == "void" ? "less_rt::Unit" : result) + ", std::variant<" +
           join(errors) + ">>";
}
std::string Emitter::resultType(D d) {
    auto result = payloadResultType(d);
    return d->has("async") ? taskCppType(result) : result;
}
std::string Emitter::parameters(D d, bool defaults) {
    std::vector<std::string> params;
    for (auto &p : d->params) {
        auto t = d->has("__extern") ? p->type : parameterType(p);
        auto out = cppType(t);
        out += " " + id(p->name);
        if (defaults && p->initializer)
            out += " = " + consume(p->initializer, t);
        params.push_back(out);
    }
    return join(params);
}
std::string Emitter::errorTransfer(const std::string &error, const Location &loc) {
    // Capture bindings before control leaves the throwing expression. Local
    // aliases in the protected block still resolve to their underlying owners.
    for (auto &handler : exceptionalScopes)
        for (std::size_t i = 0; i < handler.size(); ++i)
            for (auto &[name, binding] : handler[i])
                if (auto current = scopes[i].find(name); current != scopes[i].end())
                    binding.mergeFlow(current->second);
    std::string out;
    auto handlers = catches;
    for (auto it = handlers.rbegin(); it != handlers.rend(); ++it) {
        auto handler = it->second;
        auto t = handler->declaration->type;
        auto temp = "__lr_error_" + std::to_string(unique++);
        out += "if (auto* " + temp + " = less_rt::get_error<" + errorTypeKey(t) + ">(&(" + error + "))) {\n";
        if (!it->first.empty()) {
            out += it->first + "_value.emplace(std::move(*" + temp + ")); goto " + it->first + ";\n}\n";
            continue;
        }
        scopes.emplace_back();
        bind(handler->declaration->name, {t, false, false}, handler->loc);
        auto saved = catches;
        catches.assign(handlers.begin(), it.base() - 1);
        out +=
            "auto& " + id(handler->declaration->name) + " = *" + temp + ";\n" + block(handler->children[0]);
        catches = saved;
        scopes.pop_back();
        out += "}\n";
    }
    if (!currentFunction || currentFunction->errors.empty()) {
        if (catches.empty())
            throw Diagnostic(loc, "a throwing call requires a matching catch or a throws signature");
        out += "less_rt::panic(\"unhandled error\");\n";
        return out;
    }
    auto result = payloadResultType(currentFunction);
    out += std::string(currentFunction->has("async") ? "co_return " : "return ") +
           "std::visit([](auto&& __lr_e) -> " + result + " {\n";
    out += "if constexpr (requires { " + result + "::failure(std::forward<decltype(__lr_e)>(__lr_e)); }) {\n";
    out += "return " + result +
           "::failure(std::forward<decltype(__lr_e)>(__lr_e));\n} else { less_rt::panic(\"error not listed "
           "in throws\"); }\n}, " +
           error + ");\n";
    return out;
}
std::string Emitter::block(S s, bool scope) {
    if (scope)
        scopes.emplace_back();
    auto savedCatches = catches;
    std::string out = "{\n";
    BorrowUses uses;
    std::vector<std::set<const Decl *>> usesByStatement;
    std::set<const Decl *> *currentUses = nullptr;
    const auto visitStatement = [&](auto &&self, S stmt, bool escapes) -> void {
        const auto visitExpression = [&](auto &&visit, E expr, bool mayEscape) -> void {
            if (!expr)
                return;
            if (expr->kind == Expr::Name && expr->resolved) {
                currentUses->insert(expr->resolved.get());
                if (mayEscape)
                    uses.pinned.insert(expr->resolved.get());
            } else if (expr->kind == Expr::Name)
                uses.capturedNames.insert(expr->text);
            if (expr->kind == Expr::Lambda) {
                for (const auto &capture : expr->captures)
                    uses.capturedNames.insert(capture.starts_with("new ") ? capture.substr(4) : capture);
                if (expr->body)
                    self(self, expr->body, true);
            }
            const bool aggregate = expr->kind == Expr::Tuple || expr->kind == Expr::InitializerList ||
                                   expr->kind == Expr::New;
            const bool storesIndirectly = expr->kind == Expr::Binary && expr->text == "=" &&
                                          expr->children[0]->kind != Expr::Name;
            for (std::size_t i = 0; i < expr->children.size(); ++i)
                visit(visit, expr->children[i], mayEscape || aggregate ||
                      (i > 0 && (expr->kind == Expr::Call || storesIndirectly)));
        };
        escapes |= stmt->kind == Statement::Defer || stmt->kind == Statement::Catch;
        if (stmt->declaration) {
            visitExpression(visitExpression, stmt->declaration->initializer, escapes);
            for (auto arg : stmt->declaration->constructorArgs)
                visitExpression(visitExpression, arg, true);
        }
        for (auto expr : stmt->expressions)
            visitExpression(visitExpression, expr, escapes);
        for (auto child : stmt->children)
            if (child)
                self(self, child, escapes);
    };
    for (auto child : s->children) {
        if (child->kind == Statement::Variable)
            uses.locals.insert(child->declaration.get());
        currentUses = &usesByStatement.emplace_back();
        visitStatement(visitStatement, child, false);
        for (auto declaration : *currentUses)
            ++uses.remaining[declaration];
    }
    borrowUses.push_back(std::move(uses));
    for (std::size_t i = 0; i < s->children.size(); ++i) {
        out += statement(s->children[i]);
        auto &remaining = borrowUses.back().remaining;
        for (auto declaration : usesByStatement[i])
            if (--remaining.at(declaration) == 0)
                remaining.erase(declaration);
    }
    borrowUses.pop_back();
    catches = savedCatches;
    out += "}\n";
    if (scope)
        scopes.pop_back();
    return out;
}
std::string Emitter::statement(S s) {
    std::string out = line(s->loc);
    auto flush = [&](std::string value) {
        auto prefix = std::move(pending);
        pending.clear();
        return out + prefix + value;
    };
    switch (s->kind) {
    case Statement::Block:
        if (s->flag) {
            std::string code;
            for (auto &child : s->children)
                code += statement(child);
            return code;
        }
        return out + block(s);
    case Statement::Variable:
        return out + declaration(s->declaration);
    case Statement::Expression: {
        std::string code;
        for (auto &value : s->expressions) {
            auto x = expression(value);
            code += pending + "(void)(" + x + ");\n";
            pending.clear();
        }
        return out + code;
    }
    case Statement::Return: {
        if (!currentFunction)
            throw Diagnostic(s->loc, "return outside function");
        if (currentFunction->type.name == "this") {
            if (!s->expressions.empty() &&
                (s->expressions[0]->kind != Expr::Name || s->expressions[0]->text != "this"))
                throw Diagnostic(s->loc, "a 'this' method may only use 'return;' or 'return this;'");
            return out + "return " + thisExpression + ";\n";
        }
        const auto keyword = currentFunction->has("async") ? "co_return " : "return ";
        if (s->expressions.empty())
            return out +
                   (currentFunction->has("async")
                        ? (currentFunction->errors.empty() ? "co_return;\n" : "co_return less_rt::Unit{};\n")
                    : currentFunction->errors.empty() ? "return;\n"
                                                      : "return less_rt::Unit{};\n");
        auto e = s->expressions[0];
        checkEscapes(e, s->loc);
        auto target = currentFunction->has("async") ? currentFunction->type.args[0] : currentFunction->type;
        auto x = consume(e, target);
        return flush(keyword + x + ";\n");
    }
    case Statement::If: {
        auto condition = expression(s->expressions[0]);
        auto prefix = std::move(pending);
        pending.clear();
        auto before = scopes;
        auto beforeNonnull = nonnull;
        auto guard = nullGuard(s->expressions[0]);
        auto yesRefined = nonnullOn(s->expressions[0], true);
        nonnull.insert(yesRefined.begin(), yesRefined.end());
        auto yes = statement(s->children[0]);
        auto afterYes = scopes;
        scopes = before;
        nonnull = beforeNonnull;
        auto noRefined = nonnullOn(s->expressions[0], false);
        nonnull.insert(noRefined.begin(), noRefined.end());
        std::string no;
        if (s->children.size() == 2)
            no = statement(s->children[1]);
        nonnull = beforeNonnull;
        if (!guard.second && !guard.first.empty() && terminates(s->children[0]))
            nonnull.insert(guard.first);
        for (std::size_t i = 0; i < scopes.size(); ++i)
            for (auto &[name, sym] : scopes[i])
                sym.mergeFlow(afterYes[i][name]);
        return out + prefix + "if (" + condition + ") " + yes + (no.empty() ? "" : "else " + no);
    }
    case Statement::While: {
        mergePossibleBorrowAssignments(s);
        auto c = expression(s->expressions[0]);
        auto conditionCode = std::move(pending);
        pending.clear();
        auto before = scopes;
        ++loopDepth;
        continueTargets.push_back("");
        auto b = statement(s->children[0]);
        continueTargets.pop_back();
        --loopDepth;
        for (std::size_t i = 0; i < scopes.size(); ++i)
            for (auto &[n, v] : scopes[i]) {
                if (v.moved && !before[i][n].moved)
                    throw Diagnostic(
                        s->loc,
                        "moving an outer owner in a loop is not supported; reinitialize it each iteration");
                v.mergeFlow(before[i][n]);
            }
        if (conditionCode.empty())
            return out + "while (" + c + ") " + b;
        return out + "for (;;) {\n" + conditionCode + "if (!(" + c + ")) break;\n" + b + "}\n";
    }
    case Statement::For: {
        scopes.emplace_back();
        auto init = statement(s->children[0]);
        mergePossibleBorrowAssignments(s);
        auto c = s->expressions[0] ? expression(s->expressions[0]) : "true";
        auto conditionCode = std::move(pending);
        pending.clear();
        auto step = s->expressions[1] ? expression(s->expressions[1]) : "";
        auto stepCode = std::move(pending);
        pending.clear();
        auto label = "__lr_continue_" + std::to_string(unique++);
        continueTargets.push_back(label);
        auto beforeBody = scopes;
        ++loopDepth;
        auto b = statement(s->children[1]);
        --loopDepth;
        continueTargets.pop_back();
        for (std::size_t i = 0; i < scopes.size(); ++i)
            for (auto &[name, v] : scopes[i]) {
                if (v.moved && !beforeBody[i][name].moved)
                    throw Diagnostic(
                        s->loc,
                        "moving an outer owner in a loop requires reinitialization before iteration ends");
                v.mergeFlow(beforeBody[i][name]);
            }
        scopes.pop_back();
        return out + "{\n" + init + "for (;;) {\n{\n" + conditionCode + "if (!(" + c + ")) break;\n}\n" + b +
               label + ": {\n" + stepCode + step + ";\n}\n}\n}\n";
    }
    case Statement::ForEach: {
        mergePossibleBorrowAssignments(s);
        auto iterable = s->expressions[0];
        auto type = infer(iterable);
        if (temporaryThisBorrow(iterable) || (classType(type) && !type.reference &&
                                              (iterable->kind == Expr::New || iterable->kind == Expr::Call)))
            throw Diagnostic(s->loc, "bind the temporary collection to a local before iteration");
        bool cursorMode = type.arrays.empty() && !memberFunctions(type, "iterate").empty();
        if (cursorMode || (type.arrays.empty() && !memberFunctions(type, "values").empty())) {
            auto method = std::make_shared<Expr>();
            method->kind = Expr::Member;
            method->loc = s->loc;
            method->text = cursorMode ? "iterate" : "values";
            method->children = {iterable};
            auto call = std::make_shared<Expr>();
            call->kind = Expr::Call;
            call->loc = s->loc;
            call->children = {method};
            iterable = call;
        }
        auto iterableType = infer(iterable);
        bool indexed = iterableType.arrays.empty() && !memberFunctions(iterableType, "size").empty() &&
                       !memberFunctions(iterableType, "at").empty();
        auto collection = expression(iterable);
        auto prefix = std::move(pending);
        pending.clear();
        scopes.emplace_back();
        auto t = infer(iterable);
        auto collectionName = "__lr_collection_" + std::to_string(unique++);
        prefix += "auto&& " + collectionName + " = " + collection + ";\n";
        collection = cursorMode ? "less_rt::cursor(" + collectionName + ")"
                     : indexed  ? "less_rt::indexed(less_rt::deref(" + collectionName + "))"
                                : collectionName;
        if (!t.arrays.empty())
            t.arrays.pop_back();
        else if (t.name == "string")
            t = named("char");
        else
            t = named("var");
        std::string item;
        if (s->names.size() == 1) {
            item = "auto&& " + id(s->names[0]);
            bind(s->names[0], {t, false, false, true, true, rootName(s->expressions[0])}, s->loc);
        } else if (s->names.size() == 2) {
            item = "auto [" + id(s->names[0]) + ", " + id(s->names[1]) + "]";
            bind(s->names[0], {named("usize")}, s->loc);
            bind(s->names[1], {t, false, false, true, true, rootName(s->expressions[0])}, s->loc);
            collection = "less_rt::enumerate(" + collection + ")";
        } else
            throw Diagnostic(s->loc, "indexed iteration expects exactly two names");
        ++loopDepth;
        continueTargets.push_back("");
        auto beforeBody = scopes;
        auto b = statement(s->children[0]);
        continueTargets.pop_back();
        --loopDepth;
        for (std::size_t i = 0; i < scopes.size(); ++i)
            for (auto &[name, v] : scopes[i]) {
                if (v.moved && !beforeBody[i][name].moved)
                    throw Diagnostic(
                        s->loc,
                        "moving an outer owner in a loop requires reinitialization before iteration ends");
                v.mergeFlow(beforeBody[i][name]);
            }
        scopes.pop_back();
        return out + "{\n" + prefix + "for (" + item + " : " + collection + ") " + b + "}\n";
    }
    case Statement::Break:
        if (!loopDepth)
            throw Diagnostic(s->loc, "break outside loop");
        return out + "break;\n";
    case Statement::Continue:
        if (!loopDepth)
            throw Diagnostic(s->loc, "continue outside loop");
        return out + (continueTargets.empty() || continueTargets.back().empty()
                          ? "continue;\n"
                          : "goto " + continueTargets.back() + ";\n");
    case Statement::Unsafe: {
        UnsafeScope scope(unsafeDepth);
        out += statement(s->children[0]);
        return out;
    }
    case Statement::Defer: {
        auto saved = currentFunction;
        auto savedCatches = catches;
        auto before = scopes;
        currentFunction = std::make_shared<Decl>();
        currentFunction->kind = Decl::Function;
        currentFunction->type.name = "void";
        catches.clear();
        auto code = statement(s->children[0]);
        currentFunction = saved;
        catches = savedCatches;
        scopes = before;
        std::set<std::string> roots;
        std::function<void(E)> visitExpression = [&](E e) {
            if (!e)
                return;
            if (e->kind == Expr::Name && symbol(e->text))
                roots.insert(e->text);
            for (auto child : e->children)
                visitExpression(child);
            if (e->body) {
                // The deferred lambda itself remains inside its lexical scope.
            }
        };
        std::function<void(S)> visit = [&](S body) {
            for (auto e : body->expressions)
                visitExpression(e);
            if (body->declaration)
                visitExpression(body->declaration->initializer);
            for (auto child : body->children)
                visit(child);
        };
        visit(s->children[0]);
        for (auto &root : roots) {
            auto t = symbol(root)->type;
            if (!classType(t))
                continue;
            t.reference = t.constant = true;
            bind("__defer_borrow_" + std::to_string(unique++), {t, false, false, true, true, root}, s->loc);
        }
        return out + "auto __lr_defer_" + std::to_string(unique++) + " = less_rt::ScopeExit([&]() {\n" +
               code + "});\n";
    }
    case Statement::Switch: {
        auto code = switchCode(s, false);
        return flush(code);
    }
    case Statement::Throw: {
        if (!currentFunction || (currentFunction->errors.empty() && catches.empty()))
            throw Diagnostic(s->loc, "throw requires a throws signature or a matching catch");
        const auto error = errorTypeKey(infer(s->expressions[0]));
        auto value = expression(s->expressions[0]);
        auto name = "__lr_thrown_" + std::to_string(unique++);
        return flush("std::variant<" + error + "> " + name + "{std::in_place_index<0>, " + value + "};\n" +
                     errorTransfer(name, s->loc));
    }
    case Statement::Catch:
        if (!terminates(s->children[0]))
            throw Diagnostic(s->loc, "scope catch must terminate with return, throw or panic on every path");
        catches.push_back({{}, s});
        return {};
    case Statement::Try: {
        const auto done = "__lr_try_done_" + std::to_string(unique++);
        std::vector<std::pair<std::string, S>> handlers;
        out += "{\n";
        for (auto it = s->children.begin() + 1; it != s->children.end(); ++it) {
            auto label = "__lr_try_" + std::to_string(unique++);
            out += "std::optional<" + errorTypeKey((*it)->declaration->type) + "> " + label + "_value;\n";
            handlers.emplace_back(label, *it);
        }
        const auto outer = catches.size();
        catches.insert(catches.end(), handlers.rbegin(), handlers.rend());
        const auto priorNonnull = nonnull;
        exceptionalScopes.push_back(scopes);
        auto body = statement(s->children[0]);
        auto exceptional = std::move(exceptionalScopes.back());
        exceptionalScopes.pop_back();
        catches.resize(outer);
        auto merged = scopes;
        out += body + "goto " + done + ";\n";
        for (const auto &[label, handler] : handlers) {
            scopes = exceptional;
            nonnull = priorNonnull;
            const auto declaration = handler->declaration;
            scopes.emplace_back();
            bind(declaration->name, {declaration->type}, declaration->loc);
            out += label + ": {\nauto " + id(declaration->name) + " = std::move(*" + label + "_value);\n" +
                   statement(handler->children[0]) + "}\ngoto " + done + ";\n";
            scopes.pop_back();
            for (std::size_t i = 0; i < scopes.size(); ++i)
                for (const auto &[name, symbol] : scopes[i])
                    merged[i][name].mergeFlow(symbol);
        }
        scopes = std::move(merged);
        nonnull = priorNonnull;
        return out + done + ":;\n}\n";
    }
    }
    return out;
}
std::string Emitter::switchCode(S s, bool expressionMode) {
    auto subject = expression(s->expressions[0]);
    auto name = "__lr_switch_" + std::to_string(unique++);
    auto t = infer(s->expressions[0]);
    auto d = typeDecl(t.name);
    std::string out = "{\nauto&& " + name + " = " + subject + ";\n";
    auto beforeSwitch = scopes, merged = scopes;
    bool first = true, hasDefault = false;
    std::set<std::string> covered;
    for (auto &arm : s->children) {
        scopes = beforeSwitch;
        std::string condition, bindings;
        scopes.emplace_back();
        if (arm->flag) {
            hasDefault = true;
            condition = "true";
        } else {
            auto p = arm->expressions[0];
            if (p->kind == Expr::Name && p->text == "_") {
                condition = "true";
                hasDefault = true;
            } else if (d && d->kind == Decl::Enum) {
                E member = p;
                std::vector<E> names;
                if (p->kind == Expr::Call) {
                    member = p->children[0];
                    names.assign(p->children.begin() + 1, p->children.end());
                }
                if (member->kind != Expr::Member)
                    throw Diagnostic(p->loc, "enum pattern must name an enum variant");
                D variant;
                std::size_t index = 0;
                for (; index < d->members.size(); ++index)
                    if (d->members[index]->name == member->text) {
                        variant = d->members[index];
                        break;
                    }
                if (!variant)
                    throw Diagnostic(p->loc, "unknown enum variant");
                if (names.size() != variant->params.size())
                    throw Diagnostic(p->loc, "wrong number of enum payload bindings");
                condition = name + ".__lr_payload.index() == " + std::to_string(index);
                covered.insert(member->text);
                for (std::size_t n = 0; n < names.size(); ++n) {
                    if (names[n]->kind != Expr::Name)
                        throw Diagnostic(names[n]->loc, "enum payload pattern must be an identifier");
                    if (names[n]->text == "_")
                        continue;
                    bind(names[n]->text, {variant->params[n]->type, false, false, true}, names[n]->loc);
                    bindings += "auto& " + id(names[n]->text) + " = std::get<" + std::to_string(index) +
                                ">(" + name + ".__lr_payload)." + id(variant->params[n]->name) + ";\n";
                }
            } else
                condition = name + " == " + expression(p);
            if (arm->expressions.size() > 1) {
                auto guard = expression(arm->expressions[1]);
                condition = "(" + condition + ") && ([&] {\n" + bindings + "return " + guard + "; }())";
                if (d && d->kind == Decl::Enum)
                    covered.erase((p->kind == Expr::Call ? p->children[0] : p)->text);
            }
        }
        out += (first ? "if (" : "else if (") + condition + ") {\n" + bindings;
        first = false;
        auto body = arm->children[0];
        if (expressionMode && body->kind == Statement::Expression) {
            auto v = expression(body->expressions[0]);
            out += pending;
            pending.clear();
            out += "return " + v + ";\n";
        } else
            out += statement(body);
        out += "}\n";
        scopes.pop_back();
        for (std::size_t i = 0; i < scopes.size(); ++i)
            for (auto &[n, v] : scopes[i])
                merged[i][n].mergeFlow(v);
    }
    scopes = merged;
    if (d && d->kind == Decl::Enum && !hasDefault && covered.size() != d->members.size())
        throw Diagnostic(s->loc, "non-exhaustive enum switch");
    if (expressionMode && !hasDefault && (!d || d->kind != Decl::Enum))
        throw Diagnostic(s->loc, "switch expression requires a default arm");
    if (expressionMode)
        out += "less_rt::panic(\"unreachable switch\");\n";
    return out + "}\n";
}
std::string Emitter::declaration(D d, bool member, bool prototype) {
    if (d->has("__memory_intrinsic"))
        return {};
    if (!d->nativeModule.empty() && d->kind == Decl::Function) {
        std::string args;
        for (auto p : d->params) {
            if (!args.empty())
                args += ", ";
            args += "std::forward<decltype(" + id(p->name) + ")>(" + id(p->name) + ")";
        }
        std::string generics;
        for (auto &g : d->generics) {
            if (!generics.empty())
                generics += ", ";
            generics += id(g);
        }
        auto signature = templatePrefix(d) + "inline " + resultType(d) + " " + id(d->name) + "(" +
                         parameters(d, prototype) + ")";
        if (prototype)
            return signature + ";\n";
        return signature + " { return less_game::" + d->nativeModule + "::" + id(d->nativeName()) +
               (generics.empty() ? "" : "<" + generics + ">") + "(" + args + "); }\n";
    }
    if (!d->nativeModule.empty() && d->kind == Decl::Struct)
        return {};
    if (d->kind == Decl::TypeAlias)
        return templatePrefix(d) + "using " + id(d->name) + " = " + cppType(d->type, true) + ";\n";
    if (d->type.name == "this" && (d->kind != Decl::Function || !member || d->has("static") ||
                                   currentClass.empty() || types[currentClass]->has("static")))
        throw Diagnostic(d->loc, "'this' return type requires a non-static instance method");
    if (d->has("async") && (d->type.name != "Task" || d->type.args.size() != 1))
        throw Diagnostic(d->loc, "async function must return Task<T>");
    if (d->kind == Decl::Variable) {
        if (prototype)
            return {};
        auto t = d->type;
        if (t.name == "var") {
            if (!d->initializer)
                throw Diagnostic(d->loc, "inferred variable requires an initializer");
            bool constant = t.constant;
            t = unsafeDepth && d->initializer->typeChecked && !d->initializer->checkedType.empty() &&
                        d->initializer->checkedType.name != "unknown"
                    ? d->initializer->checkedType
                    : infer(d->initializer);
            if (t.empty())
                t.name = "var";
            const bool view =
                t.reference || std::find(t.arrays.begin(), t.arrays.end(), "..") != t.arrays.end();
            t.constant = constant || (view && t.constant);
        }
        if (auto td = typeDecl(t.name); td && td->has("static"))
            throw Diagnostic(d->loc, "cannot instantiate a static class");
        if (t.reference && !d->initializer)
            throw Diagnostic(d->loc, "reference requires an initializer");
        if ((t.reference || std::find(t.arrays.begin(), t.arrays.end(), "..") != t.arrays.end()) &&
            temporaryThisBorrow(d->initializer))
            throw Diagnostic(d->loc, "cannot bind a reference or slice to a temporary object");
        if (nullableClassBorrow(t) && temporaryNullableBorrow(d->initializer))
            throw Diagnostic(d->loc, "cannot bind a nullable reference to a temporary object", "S_LIFETIME");
        if (t.reference && d->initializer && d->initializer->kind == Expr::Conditional &&
            storageRoots(d->initializer).empty() && !nullableClassBorrow(t))
            throw Diagnostic(
                d->loc, "a stored conditional reference needs a known storage origin");
        const auto savedInitializer = staticFieldInitializer;
        staticFieldInitializer |= member && d->has("static");
        auto init = d->initializer ? consume(d->initializer, t) : "";
        if (!d->constructorArgs.empty()) {
            auto args = constructorArguments(t, d->constructorArgs);
            init = cppType(t) + (classType(t) ? "::make(" : "(") + join(args) + ")";
        }
        staticFieldInitializer = savedInitializer;
        if (init.empty() && t.name == "var")
            throw Diagnostic(d->loc, "cannot infer initializer type");
        std::string origin;
        if (d->initializer &&
            (t.reference || std::find(t.arrays.begin(), t.arrays.end(), "..") != t.arrays.end() ||
             d->initializer->kind == Expr::Lambda))
            origin = rootName(d->initializer);
        if (d->initializer && d->initializer->kind == Expr::Lambda) {
            bool borrowed = d->initializer->captures.empty();
            for (auto &capture : d->initializer->captures)
                if (!capture.starts_with("new "))
                    borrowed = true;
            if (borrowed)
                origin = "__closure";
        }
        const bool tracksBorrow = d->initializer &&
            (t.reference || std::find(t.arrays.begin(), t.arrays.end(), "..") != t.arrays.end());
        auto sources = tracksBorrow ? storageRoots(d->initializer) : std::set<std::string>{};
        bind(d->name, {t, false, false, false, !member && currentFunction && !d->has("static"), origin}, d->loc);
        auto binding = symbol(d->name);
        binding->declaration = d;
        if (tracksBorrow) {
            binding->borrowSources = std::move(sources);
            binding->borrowLocation = d->initializer->loc;
        }
        std::string out;
        if (d->has("static") && (member || currentFunction))
            out += member ? "inline static " : "static ";
        out += cppType(t) + " " + id(d->name);
        if (!init.empty())
            out += " = " + init;
        else if (!member || !fieldNeedsInitialization(d))
            out += "{}";
        out += ";\n";
        auto prefix = std::move(pending);
        pending.clear();
        return prefix + out;
    }
    if (d->kind == Decl::Struct || d->kind == Decl::Class || d->kind == Decl::Interface)
        return record(d);
    if (d->kind == Decl::Enum)
        return enumeration(d);
    if (d->kind == Decl::Property) {
        std::string out;
        for (auto &accessor : d->members) {
            auto f = std::make_shared<Decl>(*accessor);
            f->kind = Decl::Function;
            if (d->has("static"))
                f->modifiers.push_back("static");
            bool getter = f->name == "get";
            f->name = (getter ? "__get_" : "__set_") + d->name;
            f->type = getter ? d->type : named("void");
            if (getter && !d->has("static"))
                f->modifiers.push_back("__const_method");
            if (!getter) {
                auto p = std::make_shared<Decl>();
                p->kind = Decl::Variable;
                p->loc = d->loc;
                p->name = f->alias.empty() ? "value" : f->alias;
                p->type = d->type;
                f->params.push_back(p);
            }
            if (f->initializer) {
                auto body = std::make_shared<Statement>();
                body->kind = Statement::Block;
                body->loc = f->loc;
                auto stmt = std::make_shared<Statement>();
                stmt->kind = getter ? Statement::Return : Statement::Expression;
                stmt->loc = f->loc;
                stmt->expressions.push_back(f->initializer);
                body->children.push_back(stmt);
                f->body = body;
                f->initializer = nullptr;
            }
            out += declaration(f, true);
        }
        return out;
    }
    if (d->kind == Decl::Extension)
        unsupported(d->loc, "extension declarations");
    if (d->kind == Decl::Import)
        return {};
    if (d->kind == Decl::Extern) {
        std::string out;
        for (auto &f : d->members)
            if (prototype || f->body)
                out += line(f->loc) + "extern \"C\" " + declaration(f, false, prototype);
        return out;
    }
    auto saved = currentFunction;
    auto savedThis = thisExpression;
    if (d->has("__extension"))
        thisExpression = id("__self");
    auto savedNonnull = nonnull;
    nonnull.clear();
    currentFunction = d;
    std::map<std::string, std::string> bindings;
    for (auto &n : d->generics) {
        auto key = typeKey(d);
        std::replace(key.begin(), key.end(), ':', '_');
        bindings[n] = id(n) + (d->owner.empty() ? "" : "__" + key);
    }
    nativeGenerics.push_back(bindings);
    std::string out = templatePrefix(d);
    bool constructor = d->kind == Decl::Constructor, destructor = d->kind == Decl::Destructor;
    if (d->has("comptime"))
        out += "consteval ";
    else if (d->has("inline"))
        out += "inline ";
    if (d->has("static") || (member && types[currentClass]->has("static")))
        out += "static ";
    if (d->has("virtual") || d->has("abstract") || (member && types[currentClass]->kind == Decl::Interface) ||
        (destructor && owningBaseClasses.contains(typeDecl(currentClass).get())))
        out += "virtual ";
    const bool conversion = d->kind == Decl::Operator && d->name == "as" && d->errors.empty();
    if (!constructor && !destructor && !conversion)
        out += resultType(d) + " ";
    if (d->kind == Decl::Operator) {
        if (conversion)
            out += "explicit operator " + cppType(d->type);
        else
            out += operatorName(d);
    } else if (d->has("__extern"))
        out += d->name;
    else
        out += (destructor ? "~" : "") + id(constructor || destructor ? types[currentClass]->name : d->name);
    out += "(" + parameters(d, prototype || member) + ")";
    if (prototype && d->has("__extern") && !d->nativeSymbol.empty())
        out += " __asm__(" + less::quoted(d->nativeSymbol) + ")";
    if (conversion || d->has("__const_method"))
        out += " const";
    if (d->has("override"))
        out += " override";
    if (d->has("final"))
        out += " final";
    if (prototype || !d->body) {
        if (member && (d->has("abstract") || types[currentClass]->kind == Decl::Interface))
            out += " = 0";
        currentFunction = saved;
        thisExpression = savedThis;
        nonnull = savedNonnull;
        nativeGenerics.pop_back();
        return out + ";\n";
    }
    scopes.emplace_back();
    for (auto &p : d->params) {
        auto t = parameterType(p);
        bind(p->name, {t, false, !p->has("new")}, p->loc);
        symbol(p->name)->declaration = p;
    }
    auto savedCatches = catches;
    catches.clear();
    auto body = d->body;
    std::vector<std::string> initializers;
    if (constructor && !body->children.empty()) {
        auto first = body->children[0];
        if (first->kind == Statement::Expression) {
            auto call = first->expressions[0];
            if (call->kind == Expr::Call && call->children[0]->kind == Expr::Name &&
                call->children[0]->text == "super") {
                auto base = types[currentClass]->base;
                if (base.empty())
                    throw Diagnostic(first->loc, "super requires a base class");
                std::vector<std::string> args;
                for (std::size_t i = 1; i < call->children.size(); ++i)
                    args.push_back(expression(call->children[i]));
                initializers.push_back(id(base) + "(" + join(args) + ")");
                body = std::make_shared<Statement>(*body);
                body->children.erase(body->children.begin());
            }
        }
    }
    if (!d->fieldInitializers.empty()) {
        for (const auto &[field, value] : d->fieldInitializers) {
            auto initialized = consume(value, field->type);
            if (!pending.empty())
                throw Diagnostic(value->loc, "field initializer requires a value without deferred effects",
                                 "S_FIELD_INITIALIZATION");
            initializers.push_back(id(field->name) + "(" + initialized + ")");
        }
        body = std::make_shared<Statement>(*body);
        body->children.erase(body->children.begin(), body->children.begin() + d->fieldInitializers.size());
    }
    if (!initializers.empty())
        out += " : " + join(initializers);
    auto generatedBody = block(body, false);
    if ((constructor || destructor) && types[currentClass]->has("__track_instances"))
        generatedBody.insert(2, constructor
            ? "typename decltype(__lr_instance)::Activation __lr_activation{__lr_instance};\n"
            : "__lr_instance.deactivate();\n");
    if (d->has("async"))
        generatedBody.insert(2, "co_await std::suspend_never{};\n");
    if (d->has("async") && d->type.args[0].name == "void")
        generatedBody.insert(generatedBody.size() - 2,
                             d->errors.empty() ? "co_return;\n" : "co_return less_rt::Unit{};\n");
    if (!d->has("async") && d->type.name == "void" && !d->errors.empty())
        generatedBody.insert(generatedBody.size() - 2, "return less_rt::Unit{};\n");
    if (d->type.name == "this")
        generatedBody.insert(generatedBody.size() - 2, "return " + thisExpression + ";\n");
    out += " " + generatedBody;
    catches = savedCatches;
    scopes.pop_back();
    currentFunction = saved;
    thisExpression = savedThis;
    nonnull = savedNonnull;
    nativeGenerics.pop_back();
    return out;
}
std::string Emitter::record(D d) {
    auto saved = currentClass;
    currentClass = typeKey(d);
    std::map<std::string, std::string> bindings;
    for (auto &n : d->generics) {
        auto key = typeKey(d);
        std::replace(key.begin(), key.end(), ':', '_');
        bindings[n] = id(n) + (d->owner.empty() ? "" : "__" + key);
    }
    nativeGenerics.push_back(bindings);
    if (d->has("static")) {
        if (!d->generics.empty() || !d->base.empty() || !d->interfaces.empty())
            throw Diagnostic(d->loc, "static class cannot be generic or inherit");
        for (auto &m : d->members)
            if (m->kind == Decl::Constructor || m->kind == Decl::Destructor ||
                (!m->has("static") && !m->has("const")))
                throw Diagnostic(m->loc, "static class members must be static or const");
    }
    std::string out = templatePrefix(d);
    if (d->has("packed"))
        out += "#pragma pack(push, 1)\n";
    out += "struct ";
    if (!d->alignment.empty())
        out += "alignas(" + d->alignment + ") ";
    out += id(d->name);
    if (d->has("final"))
        out += " final";
    std::vector<std::string> bases;
    if (!d->base.empty())
        bases.push_back("public " + id(d->base));
    for (auto &b : d->interfaces)
        bases.push_back("public " + id(b));
    if (!bases.empty())
        out += " : " + join(bases);
    out += " {\n";
    scopes.emplace_back();
    // Sibling types are visible throughout the containing record, including pointer fields.
    for (auto &m : d->members)
        if (m->kind == Decl::Class || m->kind == Decl::Struct || m->kind == Decl::Interface ||
            m->kind == Decl::Enum) {
            out += m->has("private") ? "private:\n" : m->has("protected") ? "protected:\n" : "public:\n";
            out += templatePrefix(m) + "struct " + id(m->name) + ";\n";
        }
    // Register fields before methods so unqualified member reads have type information.
    for (auto &m : d->members)
        if (m->kind == Decl::Variable)
            bind(m->name, {m->type, false, false, false, false}, m->loc);
    bool hasCtor = false;
    std::set<std::string> conversionTargets;
    for (auto &m : d->members) {
        if (m->kind == Decl::Operator && m->name == "as") {
            auto target = m->type;
            target.constant = false;
            if (!conversionTargets.insert(cppType(target)).second)
                throw Diagnostic(m->loc, "duplicate operator as for the same target type");
        }
        if (m->kind == Decl::Constructor)
            hasCtor = true;
        out += line(m->loc);
        if (m->has("private"))
            out += "private:\n";
        else if (m->has("protected"))
            out += "protected:\n";
        else
            out += "public:\n";
        if (m->kind == Decl::Variable) {
            scopes.back().erase(m->name);
            out += declaration(m, true);
        } else
            out += declaration(m, true);
    }
    if (d->has("__track_instances"))
        out += "private:\nless_rt::InstanceRegistration<" + id(d->name) + "> __lr_instance{this};\n";
    if (d->has("static"))
        out += id(d->name) + "() = delete;\n";
    else if (d->kind == Decl::Interface)
        out += "virtual ~" + id(d->name) + "() = default;\n";
    else if (d->kind == Decl::Class) {
        out += "public:\n";
        const bool tracked = d->has("__track_instances");
        if (!hasCtor)
            out += id(d->name) + (tracked ? "() { __lr_instance.activate(); }\n" : "() = default;\n");
        const bool polymorphicOwner = owningBaseClasses.contains(d.get());
        if ((polymorphicOwner || tracked) &&
            std::none_of(d->members.begin(), d->members.end(),
                         [](D member) { return member->kind == Decl::Destructor; }))
            out += std::string(polymorphicOwner ? "virtual ~" : "~") + id(d->name) + "()" +
                   (tracked ? " { __lr_instance.deactivate(); }\n" : " = default;\n");
        std::vector<std::string> copies;
        if (!d->base.empty())
            copies.push_back(id(d->base) + "(__lr_copy)");
        for (auto &m : d->members)
            if (m->kind == Decl::Variable && !m->has("static")) {
                auto value = "__lr_copy.template get<" + id(d->name) + ">()." + id(m->name);
                auto initializer = directSelfReference(m) ? "(*this)" :
                                   m->type.reference ? value : "less_rt::clone(" + value + ")";
                copies.push_back(id(m->name) + "(" + initializer + ")");
            }
        bool explicitCopy = std::any_of(d->members.begin(), d->members.end(), [&](D ctor) {
            return ctor->kind == Decl::Constructor && ctor->params.size() == 1 &&
                   ctor->params[0]->type.reference && ctor->params[0]->type.constant &&
                   (ctor->params[0]->type.name == d->name || ctor->params[0]->type.name == "this");
        });
        if (!explicitCopy)
            out += "using __lr_deep_copy = " + id(d->name) + ";\n"
                   "template<class __lr_source_type>\n"
                   "requires std::is_base_of_v<" + id(d->name) + ", __lr_source_type>\n" +
                   id(d->name) + "(less_rt::CopySource<__lr_source_type> __lr_copy)" +
                   (copies.empty() ? "" : " : " + join(copies)) +
                   (tracked ? " { __lr_instance.activate(); }\n" : " {}\n");
    }
    // C++20 aggregate initialization handles structs without constructors.
    (void)hasCtor;
    out += "};\n";
    if (d->has("packed"))
        out += "#pragma pack(pop)\n";
    scopes.pop_back();
    currentClass = saved;
    nativeGenerics.pop_back();
    return out;
}
std::string Emitter::enumeration(D d) {
    std::string out = "struct " + id(d->name) + " {\n";
    std::vector<std::string> variants;
    for (auto &v : d->members) {
        if (v->initializer)
            unsupported(v->loc, "explicit enum discriminants");
        auto n = "__lr_variant_" + v->name;
        variants.push_back(n);
        out += "struct " + n + " {\n";
        for (auto &p : v->params)
            out += cppType(p->type) + " " + id(p->name) + "{};\n";
        out += "};\n";
    }
    if (variants.empty())
        throw Diagnostic(d->loc, "enum must have at least one variant");
    out += "std::variant<" + join(variants) + "> __lr_payload;\n";
    for (std::size_t i = 0; i < d->members.size(); ++i) {
        auto v = d->members[i];
        std::vector<std::string> args;
        for (auto &p : v->params)
            args.push_back("std::move(" + id(p->name) + ")");
        out += "static " + id(d->name) + " " + id(v->name) + "(" + parameters(v) + ") { return " +
               id(d->name) + "{std::variant<" + join(variants) + ">{std::in_place_index<" +
               std::to_string(i) + ">, " + variants[i] + "{" + join(args) + "}}}; }\n";
    }
    return out + "};\n";
}
void Emitter::prepare() {
    if (prepared)
        return;
    prepared = true;
    static const std::set<std::string> memoryNames = {
        "sizeOf", "alignmentOf", "allocate", "deallocate", "construct", "destroy", "create", "dispose"};
    for (auto &module : modules)
        for (auto d : module.declarations)
            if (d->nativeModule == "memory") {
                if (d->kind != Decl::Function || !memoryNames.contains(d->nativeName()))
                    throw Diagnostic(d->loc, "unknown memory runtime primitive");
                d->modifiers.push_back("__memory_intrinsic");
            }
    for (auto &module : modules) {
        std::vector<D> expanded;
        for (auto &d : module.declarations) {
            if (d->kind != Decl::Extension) {
                expanded.push_back(d);
                continue;
            }
            for (auto &m : d->members) {
                if (m->kind != Decl::Function)
                    throw Diagnostic(m->loc, "extension members must be functions");
                auto f = std::make_shared<Decl>(*m);
                f->origin = m;
                f->exported = d->exported || m->exported;
                f->name = "__extension_" + d->type.name + "_" + m->name;
                f->modifiers.push_back("__extension");
                f->generics = d->generics;
                f->extensionGenericCount = d->generics.size();
                for (const auto &generic : m->generics) {
                    if (std::find(f->generics.begin(), f->generics.end(), generic) != f->generics.end())
                        throw Diagnostic(m->loc,
                                         "extension method generic parameter '" + generic +
                                             "' shadows an extension parameter; use a different name");
                    f->generics.push_back(generic);
                }
                if (m->has("static"))
                    throw Diagnostic(m->loc, "extension methods cannot be static");
                auto self = std::make_shared<Decl>();
                self->kind = Decl::Variable;
                self->loc = d->loc;
                self->name = "__self";
                self->type = d->type;
                self->type.reference = true;
                f->params.insert(f->params.begin(), self);
                expanded.push_back(f);
                extensions[d->type.name + "." + m->name] = f;
            }
        }
        module.declarations = std::move(expanded);
    }
    prepareTypes();
    const auto markOwningBase = [&](D record) {
        if (record->kind == Decl::Class)
            if (auto base = baseClass(record); base && base->kind == Decl::Class)
                owningBaseClasses.insert(base.get());
    };
    for (const auto &[name, record] : types)
        markOwningBase(record);
    for (const auto &[name, records] : ambiguousRecords)
        for (auto record : records)
            markOwningBase(record);
    if (!types.contains("Task")) {
        auto task = Parser(lex("struct Task<T> { bool ready() const; void start(); T get(); void cancel(); };",
                               "<runtime Task>")).program().front();
        task->nativeModule = "coroutines";
        for (auto method : task->members)
            method->owner = task->name;
        types.emplace(task->name, task);
    }
    prepareComposition();
    std::set<std::string> cDefinitions;
    for (auto &module : modules)
        for (auto &d : module.declarations) {
            if (d->kind == Decl::Struct || d->kind == Decl::Class || d->kind == Decl::Interface ||
                d->kind == Decl::Enum)
                types[d->name] = d;
            if (d->kind == Decl::Function)
                functions.insert(d->name);
            if (d->kind == Decl::Extern)
                for (auto &f : d->members) {
                    if (f->body && !cDefinitions.insert(f->nativeName()).second)
                        throw Diagnostic(f->loc, "duplicate extern C definition '" + f->nativeName() + "'");
                    f->modifiers.push_back("__extern");
                    functions.insert(f->nativeName());
                }
        }
    for (auto &module : modules) {
        std::vector<D> group;
        for (auto d : module.declarations) {
            if (d->kind == Decl::Function)
                group.push_back(d);
            if (d->kind == Decl::Extern)
                group.insert(group.end(), d->members.begin(), d->members.end());
            if (d->kind == Decl::Class || d->kind == Decl::Struct || d->kind == Decl::Interface)
                validateOverloads(d->members);
        }
        validateOverloads(group);
    }
}
std::string Emitter::emit() {
    prepare();
    std::string out = "#include \"less_runtime.hpp\"\n#include \"less_control.hpp\"\n";
    if (usesInstances)
        out += "#include \"less_instances.hpp\"\n";
    usesTaskRuntime = false;
    std::set<std::string> runtimeGroups;
    for (const auto &module : modules)
        for (auto d : module.declarations)
            if (!d->nativeModule.empty())
                runtimeGroups.insert(d->nativeModule);
    if (runtimeGroups.contains("core") || runtimeGroups.contains("numeric"))
        out += "#include \"less_intrinsics.hpp\"\n";
    if (runtimeGroups.contains("platform"))
        out += "#include \"less_platform.hpp\"\n";
    if (runtimeGroups.contains("memory"))
        out += "#include \"less_memory.hpp\"\n";
    if (runtimeGroups.contains("console"))
        out += "#include \"less_console.hpp\"\n";
    if (runtimeGroups.contains("text"))
        out += "#include \"less_text.hpp\"\n";
    for (std::size_t mi = 0; mi < modules.size(); ++mi) {
        auto &module = modules[mi];
        currentModule = module.name;
        scopes.clear();
        scopes.emplace_back();
        auto ns = "__lr_module_" + std::to_string(mi);
        out += "namespace " + ns + " {\n";
        for (auto &d : module.declarations)
            if (d->kind == Decl::Import) {
                std::size_t dep = 0;
                for (; dep < mi; ++dep)
                    if (modules[dep].name == d->name)
                        break;
                if (dep == mi)
                    throw Diagnostic(d->loc, "module was not loaded: " + d->name);
                auto depns = "__lr_module_" + std::to_string(dep);
                std::string unqualifiedExports;
                std::set<std::string> available;
                const auto importSymbol = [&](D ex) {
                    if (ex->exported) {
                        available.insert(ex->name);
                        if (ex->has("__memory_intrinsic"))
                            return;
                        if (d->importedNames.empty() ||
                            std::find(d->importedNames.begin(), d->importedNames.end(), ex->name) !=
                                d->importedNames.end()) {
                            auto name = ex->has("__extern") ? ex->name : id(ex->name);
                            auto usingDeclaration = "using " + depns + "::" + name + ";\n";
                            bool hidden = ex->kind == Decl::Function &&
                                          std::any_of(module.declarations.begin(), module.declarations.end(),
                                                      [&](D local) {
                                                          return local->kind == Decl::Function &&
                                                                 local->name == ex->name;
                                                      });
                            if (!hidden)
                                unqualifiedExports += usingDeclaration;
                        }
                    }
                };
                for (auto &ex : modules[dep].declarations)
                    if (ex->kind == Decl::Extern)
                        for (auto function : ex->members)
                            importSymbol(function);
                    else
                        importSymbol(ex);
                out += unqualifiedExports;
                for (auto &n : d->importedNames)
                    if (!available.contains(n))
                        throw Diagnostic(d->loc, "module does not export '" + n + "'");
            }
        for (auto &d : module.declarations)
            if (d->kind == Decl::Struct || d->kind == Decl::Class || d->kind == Decl::Enum ||
                d->kind == Decl::Interface) {
                if (d->nativeModule.empty())
                    out += templatePrefix(d) + "struct " + id(d->name) + ";\n";
                else {
                    std::vector<std::string> args;
                    for (auto &g : d->generics)
                        args.push_back(id(g));
                    out += templatePrefix(d) + "using " + id(d->name) + " = less_game::" + d->nativeModule +
                           "::" + id(d->name) + (args.empty() ? "" : "<" + join(args) + ">") + ";\n";
                }
            }
        for (auto &d : module.declarations)
            if (d->kind == Decl::TypeAlias)
                out += line(d->loc) + declaration(d);
        for (auto &d : module.declarations)
            if (d->kind == Decl::Variable && d->type.name != "var")
                out += std::string(d->has("static") ? "namespace { extern " : "extern ") +
                       cppType(d->type) + " " + id(d->name) + (d->has("static") ? "; }\n" : ";\n");
        for (auto &d : module.declarations)
            if (d->kind == Decl::Extern)
                out += declaration(d, false, true);
        for (auto &d : module.declarations)
            if (d->kind == Decl::Function)
                out += line(d->loc) + declaration(d, false, true);
        // Method bodies can refer to globals declared later in this module.
        for (auto &d : module.declarations)
            if (d->kind == Decl::Variable && d->type.name != "var") {
                bind(d->name, {d->type, false, false, false, false}, d->loc);
                symbol(d->name)->declaration = d;
            }
        for (auto &d : module.declarations)
            if (d->kind == Decl::Struct || d->kind == Decl::Class || d->kind == Decl::Enum ||
                d->kind == Decl::Interface)
                out += line(d->loc) + declaration(d);
        for (auto &d : module.declarations)
            if (d->kind != Decl::Struct && d->kind != Decl::Class && d->kind != Decl::Enum &&
                d->kind != Decl::Interface && d->kind != Decl::TypeAlias) {
                if (d->kind == Decl::Variable && d->type.name != "var")
                    scopes.front().erase(d->name);
                if (d->kind == Decl::Variable && d->has("static"))
                    out += "namespace {\n" + line(d->loc) + declaration(d) + "}\n";
                else
                    out += line(d->loc) + declaration(d);
            }
        out += "}\n";
    }
    // An object-only module need not contain main; the driver controls whether to link it.
    if (testMode) {
        out += "\nint main(int argc, char** argv) { if (argc != 2) return 2; int index = std::atoi(argv[1]); "
               "switch(index) {\n";
        int index = 0;
        for (std::size_t i = 0; i < modules.size(); ++i)
            for (auto d : modules[i].declarations)
                if (d->has("__test"))
                    out += "case " + std::to_string(index++) + ": __lr_module_" + std::to_string(i) +
                           "::" + id(d->name) + "(); return 0;\n";
        out += "default: return 2; } }\n";
    }
    if (!testMode && !modules.empty())
        for (auto &d : modules.back().declarations)
            if (d->kind == Decl::Function && d->name == "main") {
                if (d->type.name != "int" && d->type.name != "i32" &&
                    !(d->has("async") && d->type.args[0].name == "int"))
                    throw Diagnostic(d->loc, "main must return int");
                if (!d->params.empty() || !d->errors.empty())
                    throw Diagnostic(d->loc, "main must take no parameters and cannot declare throws");
                out += "\nint main() { return __lr_module_" + std::to_string(modules.size() - 1) +
                       "::ls_main()" + (d->has("async") ? ".ls_get()" : "") + "; }\n";
            }
    if (usesTaskRuntime || runtimeGroups.contains("coroutines"))
        out.insert(0, "#include \"less_async.hpp\"\n");
    return out;
}
} // namespace less
