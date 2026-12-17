#include "semantic.hpp"
#include <algorithm>

namespace less {
namespace {
Type named(std::string name) {
    Type type;
    type.name = std::move(name);
    return type;
}
bool annotationLiteral(E value) {
    return value && ((value->kind == Expr::Literal && value->literalKind != TokenKind::Interpolation &&
                      value->text != "null") || static_cast<bool>(integerLiteral(value)) ||
                     (value->kind == Expr::Unary && value->text == "-" && value->children.size() == 1 &&
                      value->children[0]->kind == Expr::Literal &&
                      value->children[0]->literalKind == TokenKind::Number));
}
std::string annotationTarget(D declaration) {
    if (declaration->has("__annotation"))
        return "annotation";
    switch (declaration->kind) {
    case Decl::Class:
    case Decl::Struct:
    case Decl::Interface:
    case Decl::Enum:
    case Decl::TypeAlias:
        return "type";
    case Decl::Function:
    case Decl::Operator:
        return declaration->owner.empty() ? "function" : "method";
    case Decl::Constructor:
        return "constructor";
    case Decl::Property:
    case Decl::Variable:
        return declaration->has("__parameter_annotation") ? "parameter" :
               declaration->owner.empty() ? "variable" : "field";
    default:
        return "";
    }
}
} // namespace

void SemanticAnalyzer::validateAnnotations(D declaration) {
    if (declaration->has("__annotation")) {
        std::set<std::string> names;
        for (auto field : declaration->members) {
            const auto &value = field->type;
            if ((!numericType(value) && value.name != "string") || value.pointer || value.reference ||
                value.nullable || !value.arrays.empty() || !field->modifiers.empty() ||
                !field->constructorArgs.empty() || !names.insert(field->name).second)
                throw Diagnostic(field->loc, "annotation fields require unique names and scalar or string types",
                                 "S_ANNOTATION");
            if (field->initializer && !annotationLiteral(field->initializer))
                throw Diagnostic(field->loc, "annotation defaults must be constant literals", "S_ANNOTATION");
        }
    }
    std::set<const Decl *> seen;
    for (auto &use : declaration->annotations) {
        auto schema = use.qualifier.empty() ? typeDeclaration(use.name) : moduleMember(use.qualifier, use.name);
        if (!schema || !schema->has("__annotation"))
            throw Diagnostic(use.loc, "unknown annotation '@" + use.name + "'", "S_ANNOTATION");
        if (!seen.insert(schema.get()).second)
            throw Diagnostic(use.loc, "duplicate annotation '@" + use.name + "'", "S_ANNOTATION");
        const auto target = annotationTarget(declaration);
        if (target.empty() || (!schema->annotationTargets.empty() &&
            std::find(schema->annotationTargets.begin(), schema->annotationTargets.end(), target) ==
                schema->annotationTargets.end()))
            throw Diagnostic(use.loc, "annotation '@" + use.name + "' does not allow this target", "S_ANNOTATION");
        use.declaration = schema;
        use.values.assign(schema->members.size(), {});
        for (std::size_t i = 0; i < use.arguments.size(); ++i) {
            auto argument = use.arguments[i];
            auto index = i;
            if (argument->kind == Expr::Binary && argument->text == "=" &&
                argument->children[0]->kind == Expr::Name) {
                auto found = std::find_if(schema->members.begin(), schema->members.end(), [&](D field) {
                    return field->name == argument->children[0]->text;
                });
                index = static_cast<std::size_t>(found - schema->members.begin());
                argument = argument->children[1];
            } else if (use.arguments.size() == 1) {
                auto found = std::find_if(schema->members.begin(), schema->members.end(),
                                          [](D field) { return field->name == "value"; });
                if (found != schema->members.end())
                    index = static_cast<std::size_t>(found - schema->members.begin());
            }
            if (index >= use.values.size() || use.values[index])
                throw Diagnostic(argument->loc, "invalid or duplicate annotation argument", "S_ANNOTATION");
            use.values[index] = argument;
        }
        for (std::size_t i = 0; i < use.values.size(); ++i) {
            auto field = schema->members[i];
            auto &value = use.values[i];
            if (!value)
                value = field->initializer;
            if (!annotationLiteral(value))
                throw Diagnostic(use.loc, "annotation field '" + field->name + "' needs a constant literal",
                                 "S_ANNOTATION");
            auto actual = expression(value, &field->type);
            requireAssignment(actual, field->type, value, "annotation argument");
        }
    }
}

std::vector<D> Emitter::visibleReflectionDeclarations() const {
    std::set<std::string> visible{currentModule};
    for (auto it = modules.rbegin(); it != modules.rend(); ++it)
        if (visible.contains(it->name))
            for (auto d : it->declarations)
                if (d->kind == Decl::Import)
                    visible.insert(d->name);
    std::vector<D> declarations;
    for (const auto &module : modules)
        if (visible.contains(module.name))
            declarations.insert(declarations.end(), module.declarations.begin(), module.declarations.end());
    return declarations;
}

Type SemanticAnalyzer::reflectionCall(E value) {
    auto query = value->children.front();
    auto owner = query->children.front();
    const auto &operation = query->text;
    if (operation != "Name" && operation != "Instances" && operation != "DerivedTypes" &&
        operation != "GetAnnotation" && operation != "HasAnnotation" && operation != "Dispatch")
        return {};
    D declaration;
    if (owner->kind == Expr::Name && !context.symbol(owner->text)) {
        declaration = owner->resolved ? owner->resolved : typeDeclaration(owner->text);
        if (!declaration && operation == "Name")
            declaration = context.aliasDecl(owner->text);
    } else if (owner->kind == Expr::Member && context.moduleImport(owner->children.front()))
        declaration = context.moduleExport(context.moduleImport(owner->children.front()), owner->text);
    else
        throw Diagnostic(owner->loc, "reflection queries require a type name", "S_REFLECTION");
    if (!declaration)
        throw Diagnostic(owner->loc, "unknown reflected type '" + owner->text + "'", "S_REFLECTION");
    if (annotationTarget(declaration) != "type" && !declaration->has("__annotation"))
        throw Diagnostic(owner->loc, "reflection queries require a type declaration", "S_REFLECTION");
    auto receiver = named(declaration->name);
    receiver.args = owner->typeArgs;
    receiver.recordFile = declaration->loc.file;
    if (operation == "Name" && declaration->kind == Decl::TypeAlias) {
        if (!owner->typeArgs.empty())
            throw Diagnostic(owner->loc, "Name does not accept generic arguments on a type alias", "S_REFLECTION");
        receiver = declaration->type;
    }
    type(receiver, owner->loc, true);
    reference(owner, declaration, receiver);
    value->reflection = operation;
    const auto requireArgs = [&](std::size_t values, std::size_t types) {
        if (value->children.size() != values + 1 || query->typeArgs.size() != types)
            throw Diagnostic(query->loc, "incorrect number of reflection query arguments", "S_REFLECTION");
    };
    if (operation == "Name") {
        requireArgs(0, 0);
        auto record = declaration;
        if (declaration->kind == Decl::TypeAlias) {
            const auto &target = declaration->type;
            record = !target.pointer && !target.reference && !target.nullable && target.arrays.empty()
                         ? context.typeRecord(target) : D{};
        }
        if (!record || (record->kind != Decl::Class && record->kind != Decl::Enum))
            throw Diagnostic(query->loc, "Name requires a class or enum type", "S_REFLECTION");
        value->reflectedDeclarations = {record};
        return named("string");
    }
    if (operation == "Instances") {
        requireArgs(0, 0);
        if (declaration->kind != Decl::Class || declaration->has("static") || !declaration->nativeModule.empty())
            throw Diagnostic(query->loc, "Instances requires a Less instance class", "S_REFLECTION");
        if (!declaration->has("__track_instances"))
            declaration->modifiers.push_back("__track_instances");
        context.usesInstances = true;
        auto resultType = named("InstanceHandle");
        resultType.args = {receiver};
        resultType.arrays = {""};
        value->reflectedDeclarations = {declaration};
        return resultType;
    }
    if (operation == "DerivedTypes") {
        requireArgs(0, 0);
        if (declaration->kind != Decl::Class && declaration->kind != Decl::Interface)
            throw Diagnostic(query->loc, "DerivedTypes requires a class or interface", "S_REFLECTION");
        const auto resolveBase = [&](D record, const std::string &name) {
            for (const auto &module : context.modules)
                if (module.path == record->loc.file)
                    if (auto scoped = context.recordInModule(name, module.name))
                        return scoped;
            return context.typeDecl(name);
        };
        for (auto candidate : context.visibleReflectionDeclarations()) {
            if (candidate == declaration || candidate->kind != Decl::Class)
                continue;
            std::set<const Decl *> seen;
            for (auto base = candidate; base && seen.insert(base.get()).second;
                 base = base->base.empty() ? D{} : resolveBase(base, base->base))
                if ((!base->base.empty() && resolveBase(base, base->base) == declaration) ||
                    std::any_of(base->interfaces.begin(), base->interfaces.end(), [&](const auto &name) {
                        return resolveBase(base, name) == declaration;
                    })) {
                    value->reflectedDeclarations.push_back(candidate);
                    break;
                }
        }
        auto names = named("string");
        names.arrays = {""};
        return names;
    }
    if (operation == "Dispatch") {
        requireArgs(1, 0);
        if (!declaration->has("__annotation"))
            throw Diagnostic(query->loc, "Dispatch requires an annotation type", "S_REFLECTION");
        const auto event = expression(value->children[1]);
        if (value->children[1]->kind != Expr::Name && value->children[1]->kind != Expr::Member &&
            value->children[1]->kind != Expr::Index && !event.reference)
            throw Diagnostic(value->children[1]->loc, "Dispatch requires an existing event object", "S_REFLECTION");
        const auto sameValue = [&](Type left, Type right) {
            left.reference = left.constant = right.reference = right.constant = false;
            return context.cppType(left) == context.cppType(right);
        };
        for (auto handler : context.visibleReflectionDeclarations()) {
            if (handler->kind != Decl::Function || !handler->body)
                continue;
            const auto tagged = std::any_of(handler->annotations.begin(), handler->annotations.end(),
                                            [&](const auto &use) { return use.name == declaration->name; });
            if (!tagged)
                continue;
            if (std::any_of(handler->annotations.begin(), handler->annotations.end(),
                            [](const auto &use) { return !use.declaration; }))
                validateAnnotations(handler);
            if (std::none_of(handler->annotations.begin(), handler->annotations.end(),
                             [&](const auto &use) { return use.declaration == declaration; }))
                continue;
            if (handler->params.size() != 1 || handler->type.name != "void" || handler->has("unsafe") ||
                handler->has("async") || handler->has("comptime") || handler->params.front()->has("new") ||
                !handler->generics.empty() || !handler->errors.empty())
                throw Diagnostic(handler->loc, "a dispatched handler needs one parameter and a safe synchronous void body",
                                 "S_REFLECTION");
            auto parameter = context.parameterType(handler->params[0]);
            if (sameValue(parameter, event)) {
                requireAssignment(event, parameter, value->children[1], "event argument");
                value->reflectedDeclarations.push_back(handler);
            }
        }
        return named("void");
    }
    requireArgs(0, 1);
    auto schema = typeDeclaration(query->typeArgs[0].name);
    if (!schema || !schema->has("__annotation"))
        throw Diagnostic(query->loc, "expected an annotation type argument", "S_REFLECTION");
    if (std::any_of(declaration->annotations.begin(), declaration->annotations.end(),
                    [](const auto &use) { return !use.declaration; }))
        validateAnnotations(declaration);
    for (const auto &use : declaration->annotations)
        if (use.declaration == schema) {
            value->reflectedDeclarations = {schema};
            value->reflectedValues = use.values;
            break;
        }
    if (operation == "HasAnnotation")
        return named("bool");
    auto resultType = query->typeArgs[0];
    resultType.nullable = true;
    return resultType;
}

void SemanticAnalyzer::expandTypeLoop(S loop) {
    const auto query = loop->expressions.front();
    expression(query);
    if (query->reflection != "DerivedTypes")
        throw Diagnostic(loop->loc, "a type loop requires Type::DerivedTypes()", "S_REFLECTION");
    const auto variable = loop->names.front();
    const auto templateBody = loop->children.front();
    std::vector<S> bodies;
    for (auto candidate : query->reflectedDeclarations) {
        if (!candidate->generics.empty())
            throw Diagnostic(loop->loc, "type loop requires concrete derived types; '" + candidate->name +
                             "' is generic", "S_REFLECTION");
        const auto rewriteType = [&](auto &&self, Type &type) -> void {
            if (type.name == variable) {
                type.name = candidate->name;
                type.recordFile = candidate->loc.file;
            }
            for (auto &arg : type.args)
                self(self, arg);
        };
        std::function<S(S)> cloneStatement;
        std::function<E(E)> cloneExpression;
        const auto cloneDeclaration = [&](D source) -> D {
            if (!source)
                return {};
            auto result = std::make_shared<Decl>(*source);
            rewriteType(rewriteType, result->type);
            result->initializer = cloneExpression(source->initializer);
            for (auto &argument : result->constructorArgs)
                argument = cloneExpression(argument);
            return result;
        };
        cloneExpression = [&](E source) -> E {
            if (!source)
                return {};
            auto result = std::make_shared<Expr>(*source);
            if (result->kind == Expr::Name && result->text == variable) {
                result->text = candidate->name;
                result->resolved = candidate;
            }
            rewriteType(rewriteType, result->type);
            for (auto &type : result->typeArgs)
                rewriteType(rewriteType, type);
            for (auto &parameter : result->params)
                parameter = cloneDeclaration(parameter);
            for (auto &child : result->children)
                child = cloneExpression(child);
            result->body = cloneStatement(source->body);
            return result;
        };
        cloneStatement = [&](S source) -> S {
            if (!source)
                return {};
            auto result = std::make_shared<Statement>(*source);
            if ((result->declaration && result->declaration->name == variable) ||
                std::find(result->names.begin(), result->names.end(), variable) != result->names.end())
                throw Diagnostic(source->loc, "cannot shadow the type loop variable '" + variable + "'",
                                 "S_REFLECTION");
            result->declaration = cloneDeclaration(source->declaration);
            for (auto &child : result->expressions)
                child = cloneExpression(child);
            for (auto &child : result->children)
                child = cloneStatement(child);
            return result;
        };
        bodies.push_back(cloneStatement(templateBody));
    }
    loop->kind = Statement::Block;
    loop->typeIteration = false;
    loop->children = std::move(bodies);
    loop->expressions.clear();
    loop->names.clear();
}

std::string Emitter::reflectionCall(E value) {
    const auto &operation = value->reflection;
    if (operation == "Name")
        return "less_rt::String(\"" + value->reflectedDeclarations.front()->name + "\")";
    if (operation == "Instances") {
        auto receiver = value->checkedType.args.front();
        return "less_rt::InstanceRegistration<" + cppType(receiver, true) + ">::snapshot()";
    }
    if (operation == "HasAnnotation")
        return value->reflectedDeclarations.empty() ? "false" : "true";
    if (operation == "GetAnnotation") {
        if (value->reflectedDeclarations.empty())
            return cppType(value->checkedType) + "{}";
        auto schema = value->checkedType;
        schema.nullable = false;
        std::string result = cppType(value->checkedType) + "{" + cppType(schema) + "{";
        for (std::size_t i = 0; i < value->reflectedValues.size(); ++i) {
            const auto &type = value->reflectedDeclarations.front()->members[i]->type;
            result += (i ? ", " : "") + std::string("static_cast<") + cppType(type) + ">(" +
                      expression(value->reflectedValues[i]) + ")";
        }
        return result + "}}";
    }
    if (operation == "DerivedTypes") {
        std::string result = "([] { less_rt::Vector<less_rt::String> __lr_names; ";
        for (auto declaration : value->reflectedDeclarations)
            for (const auto &module : modules)
                if (module.path == declaration->loc.file) {
                    const auto name = module.name == "__root" ? declaration->name :
                                      module.name + "." + declaration->name;
                    result += "__lr_names.push(less_rt::String(\"" + name + "\")); ";
                    break;
                }
        return result + "return __lr_names; })()";
    }
    std::string result = "([&](auto& __lr_event) { ";
    for (auto handler : value->reflectedDeclarations)
        for (std::size_t i = 0; i < modules.size(); ++i)
            if (modules[i].path == handler->loc.file) {
                const auto parameter = parameterType(handler->params[0]);
                result += "(static_cast<void (*)(" + cppType(parameter) + ")>(&__lr_module_" +
                          std::to_string(i) + "::ls_" + handler->name + "))(" +
                          (classType(parameter) ? "less_rt::deref(__lr_event)" : "__lr_event") + "); ";
                break;
            }
    return result + "})(" + expression(value->children[1]) + ")";
}
} // namespace less
