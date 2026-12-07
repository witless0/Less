#include "compiler.hpp"
#include <algorithm>
#include <functional>
namespace less {
void Emitter::prepareComposition() {
    std::set<const Decl *> visiting, done;
    std::function<void(D)> expand = [&](D owner) {
        if (done.contains(owner.get()))
            return;
        if (!visiting.insert(owner.get()).second)
            throw Diagnostic(owner->loc, "cyclic component delegation");
        std::vector<D> wrappers;
        for (auto delegate : owner->members)
            if (delegate->kind == Decl::Delegation) {
                auto field = std::find_if(owner->members.begin(), owner->members.end(), [&](D d) {
                    return d->kind == Decl::Variable && d->name == delegate->name;
                });
                if (field == owner->members.end())
                    throw Diagnostic(delegate->loc,
                                     "delegate names an unknown field '" + delegate->name + "'");
                auto component = typeDecl((*field)->type.name);
                if (!component)
                    throw Diagnostic(delegate->loc, "delegated field requires a known component type");
                expand(component);
                std::map<std::string, Type> bindings;
                for (std::size_t i = 0; i < component->generics.size() && i < (*field)->type.args.size(); ++i)
                    bindings[component->generics[i]] = (*field)->type.args[i];
                std::function<Type(Type)> substitute = [&](Type t) {
                    for (auto &a : t.args)
                        a = substitute(a);
                    if (auto i = bindings.find(t.name); i != bindings.end()) {
                        auto value = i->second;
                        value.reference |= t.reference;
                        value.constant |= t.constant;
                        value.pointer |= t.pointer;
                        value.nullable |= t.nullable;
                        value.arrays.insert(value.arrays.end(), t.arrays.begin(), t.arrays.end());
                        return value;
                    }
                    return t;
                };
                bool matched = false;
                for (auto method : component->members)
                    if (method->kind == Decl::Function && !method->has("static") && !method->has("private") &&
                        !method->has("protected") &&
                        (delegate->delegatedMethod.empty() || delegate->delegatedMethod == method->name)) {
                        matched = true;
                        if (method->has("async"))
                            throw Diagnostic(delegate->loc, "async methods cannot be delegated");
                        auto f = std::make_shared<Decl>(*method);
                        if (!delegate->alias.empty())
                            f->name = delegate->alias;
                        f->origin.reset();
                        f->nativeModule.clear();
                        f->owner = typeKey(owner);
                        f->loc = delegate->loc;
                        f->nameLoc = delegate->delegatedMethod.empty() ? delegate->loc : delegate->nameLoc;
                        f->modifiers = {"public"};
                        if (method->has("__const_method"))
                            f->modifiers.push_back("__const_method");
                        f->type = substitute(method->type);
                        f->params.clear();
                        if (f->type.name == "this") {
                            f->type = (*field)->type;
                            f->type.reference = true;
                            f->type.constant = method->has("__const_method");
                        }
                        for (auto p : method->params) {
                            auto parameter = std::make_shared<Decl>(*p);
                            parameter->type = substitute(p->type);
                            f->params.push_back(parameter);
                        }
                        auto self = std::make_shared<Expr>();
                        self->kind = Expr::Name;
                        self->text = "this";
                        self->loc = delegate->loc;
                        auto receiver = std::make_shared<Expr>();
                        receiver->kind = Expr::Member;
                        receiver->text = delegate->name;
                        receiver->loc = delegate->loc;
                        receiver->children = {self};
                        auto member = std::make_shared<Expr>();
                        member->kind = Expr::Member;
                        member->text = method->name;
                        member->loc = delegate->loc;
                        member->children = {receiver};
                        for (auto &generic : f->generics) {
                            Type t;
                            t.name = generic;
                            member->typeArgs.push_back(t);
                        }
                        auto call = std::make_shared<Expr>();
                        call->kind = Expr::Call;
                        call->loc = delegate->loc;
                        call->children = {member};
                        for (auto p : f->params) {
                            auto argument = std::make_shared<Expr>();
                            argument->kind = Expr::Name;
                            argument->loc = delegate->loc;
                            argument->text = p->name;
                            call->children.push_back(argument);
                        }
                        auto statement = std::make_shared<Statement>();
                        statement->kind = f->type.name == "void" ? Statement::Expression : Statement::Return;
                        statement->loc = delegate->loc;
                        statement->expressions = {call};
                        f->body = std::make_shared<Statement>();
                        f->body->kind = Statement::Block;
                        f->body->loc = delegate->loc;
                        f->body->children = {statement};
                        wrappers.push_back(f);
                    }
                if (!matched && !delegate->delegatedMethod.empty())
                    throw Diagnostic(delegate->loc, "unknown public component method '" +
                                                       delegate->delegatedMethod + "'");
            }
        std::erase_if(owner->members, [](D d) { return d->kind == Decl::Delegation; });
        owner->members.insert(owner->members.end(), wrappers.begin(), wrappers.end());
        for (auto nested : owner->members)
            if (nested->kind == Decl::Struct || nested->kind == Decl::Class)
                expand(nested);
        visiting.erase(owner.get());
        done.insert(owner.get());
    };
    for (auto &module : modules)
        for (auto d : module.declarations)
            if (d->kind == Decl::Struct || d->kind == Decl::Class)
                expand(d);
}
} // namespace less
