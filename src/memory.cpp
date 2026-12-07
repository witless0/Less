#include "semantic.hpp"
#include <algorithm>
#include <functional>

namespace less {
static Type memoryType(std::string name) {
    Type t;
    t.name = std::move(name);
    return t;
}
D Emitter::memoryFunction(E target) const {
    std::vector<D> candidates;
    if (target->kind == Expr::Name && !const_cast<Emitter *>(this)->symbol(target->text))
        candidates = visibleFunctions(target->text);
    if (target->kind == Expr::Member && target->children[0]->kind == Expr::Name &&
        !const_cast<Emitter *>(this)->symbol(target->children[0]->text) &&
        !typeDecl(target->children[0]->text))
        candidates = visibleFunctions(target->text, target->children[0]->text);
    for (auto d : candidates)
        if (d->has("__memory_intrinsic"))
            return d;
    return {};
}
Type SemanticAnalyzer::memoryCall(E e, D declaration) {
    auto callee = e->children[0];
    std::vector<E> args(e->children.begin() + 1, e->children.end());
    const auto operation = declaration->nativeName();
    bool query = operation == "sizeOf" || operation == "alignmentOf";
    bool construction = operation == "create" || operation == "construct";
    if (!query)
        requireUnsafe(e->loc, declaration->name + " requires unsafe");
    if (callee->typeArgs.size() > 1)
        throw Diagnostic(e->loc, "wrong number of memory type arguments");
    auto resolved = std::make_shared<Decl>(*declaration);
    resolved->origin = declaration;
    resolved->params.clear();
    auto addParameter = [&](std::string name, Type t) {
        auto d = std::make_shared<Decl>();
        d->kind = Decl::Variable;
        d->name = std::move(name);
        d->type = t;
        d->modifiers.push_back("__resolved_parameter");
        resolved->params.push_back(d);
    };
    Type target;
    {
        if (!callee->typeArgs.empty())
            target = callee->typeArgs[0];
        else if (!args.empty() && (operation == "destroy" || operation == "dispose" ||
                                   operation == "deallocate" || operation == "construct")) {
            target = expression(args[0]);
            if (!target.pointer || target.name == "void")
                throw Diagnostic(e->loc, "specify the object type with <T>");
            target.pointer = false;
            target.reference = false;
        } else
            throw Diagnostic(e->loc, declaration->name + " requires an explicit <T> object type");
        type(target, e->loc);
        if (target.empty() || target.name == "void" || target.name == "var" || target.name == "unknown" ||
            target.name == "function" || target.reference || target.pointer || target.nullable ||
            target.constant || !target.arrays.empty())
            throw Diagnostic(e->loc, declaration->name + " requires a non-const object type without pointer, "
                                     "reference, nullable or array suffixes");
        if (dependent(target))
            result.complete = false;
        if (auto d = context.typeDecl(target.name); d && d->has("static") && !query)
            throw Diagnostic(e->loc, "cannot allocate a static class");
        resolved->resolvedTypeArgs = {target};
    }
    auto count = [&](std::size_t minimum, std::size_t maximum) {
        if (args.size() < minimum || args.size() > maximum)
            throw Diagnostic(e->loc, "wrong number of arguments for " + declaration->name);
    };
    auto integer = memoryType("usize");
    auto voidPointer = memoryType("void");
    voidPointer.pointer = true;
    auto pointer = target;
    pointer.pointer = true;
    pointer.reference = false;
    Type returned;
    if (query) {
        count(0, 0);
        returned = integer;
    } else if (operation == "allocate") {
        count(0, 1);
        if (!args.empty()) {
            requireAssignment(expression(args[0]), integer, args[0], "object count");
            addParameter("count", integer);
        }
        returned = pointer;
    } else if (construction) {
        std::size_t offset = operation == "construct" ? 1 : 0;
        if (args.size() < offset)
            throw Diagnostic(e->loc, "construct requires a storage pointer");
        if (offset) {
            auto storage = expression(args[0]);
            if (!storage.pointer || storage.constant ||
                (storage.name != "void" && !assignable(storage, pointer)))
                throw Diagnostic(args[0]->loc,
                                 "construct requires writable void* or a matching T* storage pointer");
            addParameter("storage", voidPointer);
        }
        std::vector<E> values(args.begin() + offset, args.end());
        auto owner = context.typeDecl(target.name);
        if (owner && owner->kind == Decl::Interface)
            throw Diagnostic(e->loc, "cannot construct an interface");
        constructor(target, values, e->loc);
        std::vector<D> constructors;
        if (owner)
            for (auto member : owner->members)
                if (member->kind == Decl::Constructor)
                    constructors.push_back(member);
        D selected;
        if (!constructors.empty())
            selected = context.selectOverload(constructors, values, {}, target, e->loc);
        std::vector<D> fields;
        if (owner)
            for (auto member : owner->members)
                if (member->kind == Decl::Variable && !member->has("static"))
                    fields.push_back(member);
        std::map<std::string, Type> bindings;
        if (owner)
            for (std::size_t i = 0; i < owner->generics.size() && i < target.args.size(); ++i)
                bindings[owner->generics[i]] = target.args[i];
        std::function<Type(Type)> substitute = [&](Type t) {
            if (bindings.contains(t.name))
                return bindings[t.name];
            for (auto &a : t.args)
                a = substitute(a);
            return t;
        };
        if (!owner && !dependent(target) && values.size() > 1)
            throw Diagnostic(e->loc, "scalar construction accepts at most one value");
        for (std::size_t i = 0; i < values.size(); ++i) {
            Type expected;
            std::string name = "argument" + std::to_string(i + 1);
            if (selected) {
                expected = selected->params[i]->type;
                name = selected->params[i]->name;
            } else if (owner && i < fields.size()) {
                access(fields[i], e->loc);
                expected = substitute(fields[i]->type);
                name = fields[i]->name;
            } else
                expected = dependent(target) ? expression(values[i]) : target;
            requireAssignment(expression(values[i], &expected), expected, values[i], "construction argument");
            addParameter(name, expected);
            if (selected && selected->params[i]->has("new"))
                resolved->params.back()->modifiers.push_back("new");
        }
        returned = pointer;
    } else {
        count(1, operation == "destroy" ? 2 : 1);
        requireAssignment(expression(args[0]), pointer, args[0], "object pointer");
        addParameter("object", pointer);
        if (args.size() == 2) {
            requireAssignment(expression(args[1]), integer, args[1], "object count");
            addParameter("count", integer);
        }
        if (operation != "deallocate")
            if (auto owner = context.typeDecl(target.name))
                for (auto member : owner->members)
                    if (member->kind == Decl::Destructor)
                        access(member, e->loc);
        returned = memoryType("void");
    }
    resolved->type = returned;
    reference(callee, resolved, returned);
    callee->resolved = resolved;
    e->resolved = resolved;
    return returned;
}
std::string Emitter::memoryCall(E e) {
    auto d = e->resolved;
    const auto operation = d->nativeName();
    std::string target;
    if (!d->resolvedTypeArgs.empty())
        target = cppType(d->resolvedTypeArgs[0], true);
    if (operation == "sizeOf")
        return "sizeof(less_rt::object_type_t<" + target + ">)";
    if (operation == "alignmentOf")
        return "alignof(less_rt::object_type_t<" + target + ">)";
    std::string arguments;
    // Stage each argument in source order, keeping Result propagation in the enclosing function.
    for (std::size_t i = 1; i < e->children.size(); ++i) {
        auto parameter = d->params[i - 1];
        auto value = parameter->has("new")
                         ? (classType(parameter->type)
                                ? "less_rt::clone_owner(less_rt::deref(" + expression(e->children[i]) + "))"
                                : "less_rt::clone(" + expression(e->children[i]) + ")")
                         : consume(e->children[i], parameter->type);
        auto temporary = "__lr_memory_arg_" + std::to_string(unique++);
        pending += (parameter->type.reference ? "auto&& " : "auto ") + temporary + " = " + value + ";\n";
        if (!arguments.empty())
            arguments += ", ";
        arguments += "std::forward<decltype(" + temporary + ")>(" + temporary + ")";
    }
    std::string memoryNamespace;
    for (std::size_t i = 0; i < modules.size(); ++i)
        if (modules[i].path == d->loc.file)
            memoryNamespace = "__lr_module_" + std::to_string(i) + "::";
    auto suffix = target.empty() ? "" : "<" + target + ">";
    if (operation == "allocate")
        return memoryNamespace + "ls_allocateStorage" + suffix + "(" + arguments + ")";
    if (operation == "deallocate")
        return memoryNamespace + "ls_releaseStorage" + suffix + "(" + arguments + ")";
    if (operation == "create")
        return "([&]() -> less_rt::object_type_t<" + target + ">* {auto* __p=" + memoryNamespace +
               "ls_allocateStorage" + suffix + "(1); if (!__p) return nullptr; return less_rt::memory_construct" +
               suffix + "(__p" + (arguments.empty() ? "" : ", " + arguments) + ");})()";
    if (operation == "dispose")
        return "([&]() {less_rt::object_type_t<" + target + ">* __p=" + arguments +
               "; if (__p) {less_rt::memory_destroy" + suffix + "(__p);" + memoryNamespace + "ls_releaseStorage" +
               suffix + "(__p);}})()";
    return "less_rt::memory_" + operation + suffix + "(" + arguments + ")";
}
} // namespace less
