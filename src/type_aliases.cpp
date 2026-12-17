#include "compiler.hpp"
#include <algorithm>
#include <functional>

namespace less {
D Emitter::aliasDecl(const std::string &name, const std::string &moduleName) const {
    auto module = moduleName.empty() ? currentModule : moduleName;
    for (auto &[origin, alias] : aliases)
        if (origin == module && alias->name == name)
            return alias;
    for (const auto &source : modules)
        if (source.name == module)
            for (auto import : source.declarations)
                if (import->kind == Decl::Import &&
                    (import->importedNames.empty() ||
                     std::find(import->importedNames.begin(), import->importedNames.end(), name) !=
                         import->importedNames.end()))
                    for (auto &[origin, alias] : aliases)
                        if (origin == import->name && alias->exported && alias->name == name)
                            return alias;
    return {};
}
Type Emitter::expandAlias(Type input, const std::set<std::string> &parameters, const std::string &module) const {
    using Bindings = std::map<std::string, Type>;
    const auto qualify = [](Type target, const Type &use) {
        if (use.pointer && (target.pointer || !target.arrays.empty()))
            throw Diagnostic(use.loc, "pointer to an aliased pointer or array is not supported yet");
        target.pointer |= use.pointer;
        target.reference |= use.reference;
        target.constant |= use.constant;
        target.nullable |= use.nullable;
        target.arrays.insert(target.arrays.end(), use.arrays.begin(), use.arrays.end());
        target.loc = use.loc;
        return target;
    };
    std::set<const Decl *> active;
    std::function<Type(Type, const std::string &, const Bindings &)> expand =
        [&](Type use, const std::string &module, const Bindings &bindings) {
        if (auto parameter = bindings.find(use.name); parameter != bindings.end()) {
            if (!use.args.empty())
                throw Diagnostic(use.loc, "type parameter '" + use.name + "' does not take generic arguments");
            return qualify(parameter->second, use);
        }
        for (auto &arg : use.args)
            arg = expand(arg, module, bindings);
        auto alias = aliasDecl(use.name, module);
        if (!alias) {
            if (use.recordFile.empty())
                if (auto record = recordInModule(use.name, module))
                    use.recordFile = record->loc.file;
            return use;
        }
        if (use.args.size() != alias->generics.size())
            throw Diagnostic(use.loc, "wrong number of generic arguments for type alias '" + use.name + "'");
        if (!active.insert(alias.get()).second)
            throw Diagnostic(use.loc, "cyclic type alias '" + use.name + "'");
        std::string origin;
        for (auto &[source, d] : aliases)
            if (d == alias)
                origin = source;
        Bindings arguments;
        for (std::size_t i = 0; i < use.args.size(); ++i)
            arguments.emplace(alias->generics[i], use.args[i]);
        auto target = qualify(expand(alias->type, origin, arguments), use);
        active.erase(alias.get());
        target.aliasModule = target.aliasModule.empty() ? origin : target.aliasModule;
        target.aliasName = use.name;
        return target;
    };
    Bindings unbound;
    for (const auto &name : parameters) {
        Type type;
        type.name = name;
        unbound.emplace(name, std::move(type));
    }
    return expand(input, module.empty() ? currentModule : module, unbound);
}
} // namespace less
