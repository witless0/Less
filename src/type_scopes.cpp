#include "compiler.hpp"
#include <functional>

namespace less {
static bool isRecord(D d) {
    return d && (d->kind == Decl::Class || d->kind == Decl::Struct || d->kind == Decl::Interface ||
                 d->kind == Decl::Enum);
}
void Emitter::prepareTypes() {
    Type extensionSelf;
    std::vector<std::set<std::string>> genericScopes;
    for (auto &module : modules)
        for (auto d : module.declarations)
            if (d->kind == Decl::TypeAlias) {
                for (auto other : module.declarations)
                    if (other != d && other->kind != Decl::Import && other->name == d->name)
                        throw Diagnostic(d->loc, "type alias name '" + d->name + "' is already declared");
                for (auto &[origin, existing] : aliases)
                    if (origin == module.name && existing->name == d->name)
                        throw Diagnostic(d->loc, "duplicate type alias '" + d->name + "'");
                aliases.emplace_back(module.name, d);
            }
    std::function<void(D, std::string)> index = [&](D d, std::string owner) {
        if (!isRecord(d))
            return;
        d->owner = owner;
        auto key = typeKey(d);
        if (types.contains(key) && !owner.empty())
            throw Diagnostic(d->loc, "duplicate nested type '" + d->name + "'");
        if (auto previous = types.find(key); previous != types.end()) {
            auto &matches = ambiguousRecords[key];
            if (matches.empty())
                matches.push_back(previous->second);
            matches.push_back(d);
        }
        types[key] = d;
        for (auto member : d->members) {
            member->owner = key;
            if (d->has("static") && member->kind == Decl::Variable && member->has("const") &&
                !member->has("static"))
                member->modifiers.push_back("static");
            if (isRecord(member))
                index(member, key);
        }
    };
    for (auto &module : modules)
        for (auto d : module.declarations)
            index(d, "");

    std::function<void(Type &, bool)> normalizeType = [&](Type &t, bool keepThis) {
        const auto dot = t.name.find_last_of('.');
        if (dot != std::string::npos) {
            auto import = moduleImport(t.name.substr(0, dot));
            auto qualified = moduleExport(import, t.name.substr(dot + 1));
            if (!isRecord(qualified) && (!qualified || qualified->kind != Decl::TypeAlias))
                throw Diagnostic(t.loc, "unknown qualified type '" + t.name + "'", "S_MODULE_QUALIFIER");
            for (auto &arg : t.args)
                normalizeType(arg, false);
            t.name = typeKey(qualified);
            if (qualified->kind == Decl::TypeAlias)
                t = expandAlias(t, {}, import->name);
            else
                t.recordFile = qualified->loc.file;
            return;
        }
        bool generic = false;
        for (const auto &scope : genericScopes)
            generic |= scope.contains(t.name);
        if (!generic && aliasDecl(t.name)) {
            std::set<std::string> parameters;
            for (const auto &scope : genericScopes)
                parameters.insert(scope.begin(), scope.end());
            t = expandAlias(t, parameters);
        }
        if (t.name == "this") {
            if (!t.args.empty())
                throw Diagnostic(t.loc, "'this' already includes the current generic arguments");
            if (!keepThis) {
                auto owner = typeDecl(currentClass);
                if (!owner && extensionSelf.empty())
                    throw Diagnostic(t.loc, "'this' type requires a class or struct context");
                t.name = owner ? typeKey(owner) : extensionSelf.name;
                if (!owner)
                    t.args = extensionSelf.args;
                for (const auto &name : owner ? owner->generics : std::vector<std::string>{}) {
                    Type argument;
                    argument.name = name;
                    t.args.push_back(argument);
                }
            }
        } else if (!generic) {
            if (auto owner = typeRecord(t)) {
                if (!owner->owner.empty())
                    t.name = typeKey(owner);
                else if (ambiguousRecords.contains(t.name))
                    t.recordFile = owner->loc.file;
            }
        }
        for (auto &arg : t.args)
            normalizeType(arg, false);
    };
    std::function<void(D)> declaration;
    std::function<void(S)> statement;
    std::function<void(E)> expression;
    expression = [&](E e) {
        if (!e)
            return;
        normalizeType(e->type, false);
        for (auto &arg : e->typeArgs)
            normalizeType(arg, false);
        for (auto p : e->params)
            declaration(p);
        for (auto child : e->children)
            expression(child);
        statement(e->body);
    };
    statement = [&](S s) {
        if (!s)
            return;
        if (s->declaration)
            declaration(s->declaration);
        for (auto e : s->expressions)
            expression(e);
        for (auto child : s->children)
            statement(child);
    };
    declaration = [&](D d) {
        auto saved = currentClass;
        auto savedExtension = extensionSelf;
        if (d->has("__extension"))
            extensionSelf = d->params[0]->type;
        if (isRecord(d))
            currentClass = typeKey(d);
        if (d->kind == Decl::TypeAlias && !d->owner.empty())
            throw Diagnostic(d->loc, "type aliases currently require module scope");
        genericScopes.emplace_back(d->generics.begin(), d->generics.end());
        auto &t = d->type;
        if (d->has("__owned_this")) {
            auto owner = typeDecl(currentClass);
            if (!owner || owner->kind != Decl::Class || owner->has("static"))
                throw Diagnostic(d->loc, "'new this' return type requires an instantiable class type");
        }
        bool fluent = !d->has("__owned_this") && d->kind == Decl::Function && t.name == "this" && !t.reference && !t.pointer &&
                      !t.nullable && !t.constant && t.arrays.empty();
        normalizeType(t, fluent);
        if (d->kind == Decl::Function && d->has("async") && t.name != "Task") {
            if (t.name == "var")
                throw Diagnostic(d->loc, "async functions need an explicit result type");
            Type task;
            task.name = "Task";
            task.args.push_back(std::move(t));
            t = std::move(task);
        }
        for (auto &error : d->errors)
            normalizeType(error, false);
        for (auto &storage : d->invalidates)
            normalizeType(storage, false);
        for (auto p : d->params)
            declaration(p);
        expression(d->initializer);
        for (auto e : d->constructorArgs)
            expression(e);
        statement(d->body);
        for (auto member : d->members)
            declaration(member);
        if (isRecord(d))
            validateOverloads(d->members);
        currentClass = saved;
        extensionSelf = savedExtension;
        genericScopes.pop_back();
    };
    for (auto &module : modules) {
        currentModule = module.name;
        for (auto d : module.declarations)
            declaration(d);
    }
    currentModule.clear();
}
} // namespace less
