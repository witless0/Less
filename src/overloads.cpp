#include "semantic.hpp"
#include <algorithm>
#include <functional>
#include <sstream>

namespace less {
std::vector<D> Emitter::visibleFunctions(const std::string &name, const std::string &alias) const {
    const Module *local = nullptr;
    for (const auto &module : modules)
        if (module.name == currentModule)
            local = &module;
    if (!local)
        return {};
    auto collect = [&](const Module &module, bool exported) {
        std::vector<D> found;
        for (auto d : module.declarations) {
            if (d->kind == Decl::Function && d->name == name && (!exported || d->exported))
                found.push_back(d);
            if (d->kind == Decl::Extern)
                for (auto f : d->members)
                    if (f->name == name && (!exported || f->exported))
                        found.push_back(f);
        }
        return found;
    };
    if (alias.empty()) {
        auto own = collect(*local, false);
        if (!own.empty())
            return own;
    }
    std::vector<D> found;
    for (auto import : local->declarations) {
        if (import->kind != Decl::Import)
            continue;
        if (!alias.empty() && import->importQualifier != alias)
            continue;
        if (!import->importedNames.empty() &&
            std::find(import->importedNames.begin(), import->importedNames.end(), name) ==
                import->importedNames.end())
            continue;
        for (const auto &module : modules)
            if (module.name == import->name)
                for (auto f : collect(module, true))
                    if (std::find(found.begin(), found.end(), f) == found.end())
                        found.push_back(f);
    }
    return found;
}

std::vector<D> Emitter::memberFunctions(const Type &receiver, const std::string &name) const {
    if (!receiver.arrays.empty() || receiver.pointer)
        return {};
    std::vector<std::string> queue{receiver.name};
    std::set<std::string> visited;
    for (std::size_t i = 0; i < queue.size(); ++i) {
        auto record = typeDecl(queue[i]);
        if (!record || !visited.insert(record->name).second)
            continue;
        std::vector<D> found;
        for (auto member : record->members)
            if ((member->kind == Decl::Function || member->kind == Decl::Operator) && member->name == name)
                found.push_back(member);
        // Like the emitted object model, declarations in the derived class hide the base set.
        if (!found.empty())
            return found;
        if (!record->base.empty())
            queue.push_back(record->base);
        queue.insert(queue.end(), record->interfaces.begin(), record->interfaces.end());
    }
    return {};
}

void Emitter::validateOverloads(const std::vector<D> &declarations) {
    std::map<std::string, D> signatures;
    std::map<std::string, D> cNames;
    for (auto d : declarations) {
        if (d->kind != Decl::Function && !(d->kind == Decl::Operator && d->name != "as"))
            continue;
        std::map<std::string, std::string> generic;
        for (std::size_t i = 0; i < d->generics.size(); ++i)
            generic[d->generics[i]] = "__generic_" + std::to_string(i);
        std::function<Type(Type)> normalize = [&](Type t) {
            if (generic.contains(t.name))
                t.name = generic[t.name];
            for (auto &a : t.args)
                a = normalize(a);
            return t;
        };
        std::string key = d->name + "<" + std::to_string(d->generics.size()) + ">(";
        bool defaultSeen = false;
        for (auto p : d->params) {
            if (defaultSeen && !p->initializer)
                throw Diagnostic(p->loc, "a parameter after a default argument also needs a default");
            defaultSeen |= static_cast<bool>(p->initializer);
            auto t = d->has("__extern") ? p->type : parameterType(p);
            if (!t.reference && !t.pointer)
                t.constant = false;
            key += cppType(normalize(t)) + ",";
        }
        key += d->has("__const_method") ? ") const" : ")";
        if (auto it = signatures.find(key); it != signatures.end()) {
            auto previous = it->second;
            if (cppType(previous->type) != cppType(d->type) || previous->has("static") != d->has("static") ||
                previous->has("unsafe") != d->has("unsafe") ||
                previous->errors.size() != d->errors.size() || (previous->body && d->body))
                throw Diagnostic(d->loc, "conflicting overload of '" + d->name +
                                             "': parameter signature is already declared");
            for (std::size_t i = 0; i < d->errors.size(); ++i)
                if (errorTypeKey(previous->errors[i]) != errorTypeKey(d->errors[i]))
                    throw Diagnostic(d->loc, "overloads cannot differ only in throws");
            if (d->body)
                it->second = d;
        } else
            signatures[key] = d;
        if (d->has("__extern")) {
            auto name = d->nativeName();
            if (cNames.contains(name) && cNames[name] != signatures[key])
                throw Diagnostic(d->loc, "extern C functions cannot be overloaded");
            cNames[name] = d;
        }
    }
}

D Emitter::selectOverload(const std::vector<D> &candidates, const std::vector<E> &arguments,
                          const std::vector<Type> &explicitTypes, const Type &receiver, Location loc,
                          const Type *expected) {
    if (candidates.empty())
        return {};
    struct Match {
        D original, resolved;
        std::vector<int> ranks;
        int genericPenalty;
    };
    std::vector<Match> viable;
    std::set<std::string> undeduced;
    auto valueKey = [&](Type t) {
        t.reference = false;
        t.object = t.ownerReference = false;
        if (!t.pointer)
            t.constant = false;
        return cppType(t);
    };
    auto numeric = [&](Type t) {
        static const std::set<std::string> names = {"bool",  "char",  "byte",  "short",  "int", "long", "i8",
                                                    "i16",   "i32",   "i64",   "u8",     "u16", "u32",  "u64",
                                                    "usize", "isize", "float", "double", "f32", "f64"};
        return t.arrays.empty() && !t.nullable && !t.pointer && names.contains(t.name);
    };
    std::function<bool(Type)> dependent = [&](Type t) {
        if (t.empty() || t.name == "var" || t.name == "unknown")
            return true;
        for (const auto &arg : t.args)
            if (dependent(arg))
                return true;
        if (currentFunction && std::find(currentFunction->generics.begin(), currentFunction->generics.end(),
                                         t.name) != currentFunction->generics.end())
            return true;
        auto owner = typeDecl(currentClass);
        while (owner) {
            if (std::find(owner->generics.begin(), owner->generics.end(), t.name) != owner->generics.end())
                return true;
            owner = typeDecl(owner->owner);
        }
        return false;
    };
    bool hasDependentArgument = false, rejectedConstReference = false;
    for (auto argument : arguments)
        if (argument->kind != Expr::InitializerList && argument->kind != Expr::Tuple)
            hasDependentArgument |= dependent(infer(argument));
    for (auto d : candidates) {
        auto genericOffset = d->has("__extension") ? d->extensionGenericCount : 0;
        if (arguments.size() > d->params.size() || explicitTypes.size() > d->generics.size() - genericOffset)
            continue;
        if (!explicitTypes.empty() && d->generics.empty())
            continue;
        bool valid = true;
        for (std::size_t i = arguments.size(); i < d->params.size(); ++i)
            valid &= static_cast<bool>(d->params[i]->initializer);
        if (!d->owner.empty() && receiver.constant && !d->has("__const_method") && !d->has("static"))
            valid = false;
        if (!valid)
            continue;
        std::map<std::string, Type> bindings;
        std::map<std::string, std::string> extents;
        if (auto owner = typeDecl(d->owner); owner && receiver.name == typeKey(owner))
            for (std::size_t i = 0; i < owner->generics.size() && i < receiver.args.size(); ++i)
                bindings[owner->generics[i]] = receiver.args[i];
        for (std::size_t i = 0; i < explicitTypes.size(); ++i)
            bindings[d->generics[genericOffset + i]] = explicitTypes[i];
        bool fromResult = false;
        std::function<bool(Type, Type)> deduce = [&](Type pattern, Type actual) {
            for (std::size_t i = 0; i < pattern.arrays.size(); ++i) {
                auto &dimension = pattern.arrays[pattern.arrays.size() - 1 - i];
                if (!inferredExtent(dimension))
                    continue;
                if (i >= actual.arrays.size())
                    return false;
                const auto &length = actual.arrays[actual.arrays.size() - 1 - i];
                if (length.empty() || length == "..")
                    return false;
                extents[dimension] = length;
                dimension = length;
            }
            bool variable =
                std::find(d->generics.begin(), d->generics.end(), pattern.name) != d->generics.end();
            if (variable) {
                if (actual.name == "null")
                    return !fromResult;
                const bool borrowedObject =
                    actual.arrays.empty() && classType(actual) && actual.reference && !actual.ownerReference;
                if (actual.arrays.size() < pattern.arrays.size())
                    return false;
                for (std::size_t i = 0; i < pattern.arrays.size(); ++i)
                    if (pattern.arrays[pattern.arrays.size() - 1 - i] !=
                        actual.arrays[actual.arrays.size() - 1 - i])
                        return false;
                actual.arrays.resize(actual.arrays.size() - pattern.arrays.size());
                if (pattern.pointer) {
                    if (!actual.pointer)
                        return false;
                    actual.pointer = false;
                }
                if (pattern.nullable) {
                    if (fromResult && !actual.nullable)
                        return false;
                    actual.nullable = false;
                }
                actual.object |= borrowedObject;
                actual.reference = actual.constant = false;
                if (auto it = bindings.find(pattern.name); it != bindings.end())
                    return fromResult || valueKey(it->second) == valueKey(actual) ||
                           std::find(d->generics.begin() + genericOffset,
                                     d->generics.begin() + genericOffset + explicitTypes.size(),
                                     pattern.name) !=
                               d->generics.begin() + genericOffset + explicitTypes.size();
                bindings[pattern.name] = actual;
                return !actual.empty() && actual.name != "null";
            }
            if (pattern.name != actual.name || pattern.args.size() != actual.args.size())
                return true;
            for (std::size_t i = 0; i < pattern.args.size(); ++i)
                if (!deduce(pattern.args[i], actual.args[i]))
                    return false;
            return true;
        };
        for (std::size_t i = 0; valid && i < arguments.size(); ++i) {
            auto pattern = d->params[i]->type;
            auto actual = infer(arguments[i]);
            if (arguments[i]->kind == Expr::InitializerList && !pattern.arrays.empty() &&
                inferredExtent(pattern.arrays.back()) && !arguments[i]->children.empty() && d->generics.empty()) {
                actual = pattern;
                actual.arrays.back() = std::to_string(arguments[i]->children.size());
            }
            valid = deduce(pattern, actual);
        }
        if (valid && candidates.size() == 1 && expected && !dependent(*expected) &&
            std::any_of(d->generics.begin(), d->generics.end(),
                        [&](const auto &name) { return !bindings.contains(name); })) {
            // Context can fill missing type arguments, but cannot break an overload tie.
            auto fromArguments = bindings;
            fromResult = true;
            if (!deduce(d->type, *expected))
                bindings = std::move(fromArguments);
        }
        if (valid)
            for (const auto &g : d->generics)
                if (!bindings.contains(g)) {
                    undeduced.insert(g);
                    valid = false;
                }
        if (!valid)
            continue;
        std::function<Type(Type)> substitute = [&](Type t) {
            for (auto &dimension : t.arrays)
                if (auto length = extents.find(dimension); length != extents.end())
                    dimension = length->second;
            for (auto &a : t.args)
                a = substitute(a);
            if (auto it = bindings.find(t.name); it != bindings.end()) {
                auto replacement = it->second;
                if (t.reference && classType(replacement) && !replacement.object)
                    replacement.ownerReference = true;
                replacement.arrays.insert(replacement.arrays.end(), t.arrays.begin(), t.arrays.end());
                replacement.reference |= t.reference;
                replacement.constant |= t.constant;
                replacement.nullable |= t.nullable;
                replacement.pointer |= t.pointer;
                return replacement;
            }
            return t;
        };
        auto result = std::make_shared<Decl>(*d);
        result->origin = d;
        result->params.clear();
        for (auto p : d->params) {
            auto resolved = std::make_shared<Decl>(*p);
            resolved->type = substitute(d->has("__extern") ? p->type : parameterType(p));
            resolved->modifiers.push_back("__resolved_parameter");
            result->params.push_back(resolved);
        }
        result->type = d->type.name == "this" ? thisReturnType(d, receiver) : substitute(d->type);
        if (classType(result->type) && result->type.object && !result->type.reference)
            continue;
        for (const auto &generic : d->generics)
            result->resolvedTypeArgs.push_back(bindings[generic]);
        // Preserve the marker needed by the identity-return and Result lowering.
        if (d->type.name == "this")
            result->modifiers.push_back("__returns_this");
        for (auto &error : result->errors)
            error = substitute(error);
        std::vector<int> ranks;
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            auto actual = infer(arguments[i]);
            auto target = d->has("__extern") ? result->params[i]->type : parameterType(result->params[i]);
            auto argument = arguments[i];
            bool lvalue = actual.reference || argument->kind == Expr::Name ||
                          argument->kind == Expr::Member || argument->kind == Expr::Index ||
                          (argument->kind == Expr::Unary && (argument->text == "&" || argument->text == "*"));
            if (target.reference && !target.constant && (!lvalue || actual.constant) &&
                !(target.nullable && actual.name == "null")) {
                rejectedConstReference |= actual.constant;
                valid = false;
                break;
            }
            int rank = -1;
            if (valueKey(actual) == valueKey(target))
                rank = 0;
            else if (target.pointer && actual.pointer && target.constant && !actual.constant) {
                auto unqualified = target;
                unqualified.constant = false;
                if (valueKey(unqualified) == valueKey(actual))
                    rank = 1;
            } else if (actual.name == "null" && (target.nullable || target.pointer))
                rank = 2;
            else if (dependent(actual) || argument->kind == Expr::InitializerList ||
                     argument->kind == Expr::Tuple)
                rank = 8;
            else if (int distance = classBaseDistance(actual, target);
                     distance > 0 && (!actual.nullable || target.nullable))
                rank = distance + (target.nullable && !actual.nullable ? 2 : 0);
            else if (!target.pointer && target.nullable && !actual.nullable) {
                auto inner = target;
                inner.nullable = false;
                if (valueKey(inner) == valueKey(actual))
                    rank = 2;
            } else if (numeric(actual) && numeric(target) && !(target.reference && !target.constant)) {
                bool promotion = (target.name == "int" || target.name == "i32") &&
                                 (actual.name == "bool" || actual.name == "char" || actual.name == "byte" ||
                                  actual.name == "short" || actual.name == "i8" || actual.name == "u8" ||
                                  actual.name == "i16" || actual.name == "u16");
                promotion |= (actual.name == "float" || actual.name == "f32") &&
                             (target.name == "double" || target.name == "f64");
                rank = promotion ? 1 : 2;
            }
            if (rank < 0) {
                valid = false;
                break;
            }
            // A const binding loses to an otherwise identical mutable reference.

            ranks.push_back(rank);
        }
        if (!valid)
            continue;
        ranks.push_back(((!d->owner.empty() && !d->has("static") && d->has("__const_method")) ||
                         (d->has("__extension") && d->params[0]->type.constant)) &&
                                !receiver.constant
                            ? 1
                            : 0);
        int penalty = d->generics.empty() && d->extentParameters.empty() ? 0 : 1;
        for (auto p : d->params)
            if (std::find(d->generics.begin(), d->generics.end(), p->type.name) != d->generics.end() &&
                p->type.arrays.empty() && !p->type.pointer)
                ++penalty;
        viable.push_back({d, result, ranks, penalty});
    }
    auto better = [&](const Match &a, const Match &b) {
        bool strictly = false;
        for (std::size_t i = 0; i < a.ranks.size(); ++i) {
            if (a.ranks[i] > b.ranks[i])
                return false;
            strictly |= a.ranks[i] < b.ranks[i];
        }
        if (strictly)
            return true;
        bool constBetter = false;
        for (std::size_t i = 0; i < arguments.size(); ++i) {
            auto x = parameterType(a.resolved->params[i]), y = parameterType(b.resolved->params[i]);
            if (x.reference && y.reference && x.constant != y.constant) {
                if (x.constant)
                    return false;
                constBetter = true;
            }
        }
        if (constBetter)
            return true;
        if (a.genericPenalty != b.genericPenalty)
            return a.genericPenalty < b.genericPenalty;
        const bool extensions = a.original->has("__extension") && b.original->has("__extension");
        if (!extensions && (a.original->generics.empty() || b.original->generics.empty() ||
                            a.original->params.size() != b.original->params.size()))
            return false;
        // A specialization must accept fewer patterns in at least one parameter.
        auto accepts = [&](D patternDecl, D actualDecl) {
            std::map<std::string, std::string> bound;
            std::function<bool(Type, Type)> match = [&](Type pattern, Type actual) {
                bool variable = std::find(patternDecl->generics.begin(), patternDecl->generics.end(),
                                          pattern.name) != patternDecl->generics.end();
                if (variable) {
                    if (pattern.pointer && !actual.pointer)
                        return false;
                    if (pattern.nullable && !actual.nullable)
                        return false;
                    if (pattern.arrays.size() > actual.arrays.size())
                        return false;
                    for (std::size_t i = 0; i < pattern.arrays.size(); ++i)
                        if (pattern.arrays[pattern.arrays.size() - 1 - i] !=
                            actual.arrays[actual.arrays.size() - 1 - i])
                            return false;
                    if (pattern.pointer)
                        actual.pointer = false;
                    if (pattern.nullable)
                        actual.nullable = false;
                    actual.arrays.resize(actual.arrays.size() - pattern.arrays.size());
                    auto key = valueKey(actual);
                    if (bound.contains(pattern.name))
                        return bound[pattern.name] == key;
                    bound[pattern.name] = key;
                    return true;
                }
                if (pattern.name != actual.name || pattern.pointer != actual.pointer ||
                    pattern.nullable != actual.nullable || pattern.arrays != actual.arrays ||
                    pattern.args.size() != actual.args.size())
                    return false;
                for (std::size_t i = 0; i < pattern.args.size(); ++i)
                    if (!match(pattern.args[i], actual.args[i]))
                        return false;
                return true;
            };
            const auto count = extensions ? std::size_t{1} : patternDecl->params.size();
            for (std::size_t i = 0; i < count; ++i)
                if (!match(patternDecl->params[i]->type, actualDecl->params[i]->type))
                    return false;
            return true;
        };
        return accepts(b.original, a.original) && !accepts(a.original, b.original);
    };
    std::vector<std::size_t> best;
    for (std::size_t i = 0; i < viable.size(); ++i) {
        bool dominated = false;
        for (std::size_t j = 0; j < viable.size(); ++j)
            if (i != j && better(viable[j], viable[i]))
                dominated = true;
        if (!dominated)
            best.push_back(i);
    }
    // Dependent calls are instantiated by the C++ template backend.
    if (best.size() > 1 && hasDependentArgument)
        return {};
    if (best.size() == 1)
        return viable[best[0]].resolved;
    std::ostringstream message;
    auto list = [](std::ostream &out, const auto &items) {
        bool first = true;
        for (const auto &item : items) {
            if (!first)
                out << ", ";
            out << item;
            first = false;
        }
    };
    message << (best.empty() ? "no matching overload for '" : "ambiguous call to '")
            << candidates.front()->name << "'; candidates:";
    if (rejectedConstReference)
        message << " cannot bind a mutable reference to a constant";
    if (best.empty() && !undeduced.empty()) {
        message << " could not infer ";
        list(message, undeduced);
        message << ". Supply explicit type arguments.";
    }
    std::vector<DiagnosticNote> notes;
    auto describe = [&](D d, D signature) {
        std::ostringstream label;
        label << d->name;
        if (!signature->resolvedTypeArgs.empty()) {
            std::vector<std::string> types;
            for (const auto &type : signature->resolvedTypeArgs)
                types.push_back(typeName(type));
            label << "<";
            list(label, types);
            label << ">";
        } else if (!d->generics.empty()) {
            label << "<";
            list(label, d->generics);
            label << ">";
        }
        label << "(";
        for (std::size_t i = 0; i < d->params.size(); ++i) {
            if (i)
                label << ", ";
            label << typeName(signature->params[i]->type);
        }
        label << ")";
        message << "\n  " << label.str() << " at " << d->loc.file << ":" << d->loc.line;
        notes.push_back({d->nameLoc.file.empty() ? d->loc : d->nameLoc, label.str()});
    };
    if (best.empty())
        for (auto d : candidates)
            describe(d, d);
    else
        for (auto index : best)
            describe(viable[index].original, viable[index].resolved);
    throw Diagnostic(loc, message.str(), best.empty() ? "S_NO_MATCHING_OVERLOAD" : "S_AMBIGUOUS_OVERLOAD",
                     std::move(notes));
}

D Emitter::resolveCall(E call, bool *extension, const Type *expected) {
    if (call->typeChecked && call->resolved) {
        if (extension)
            *extension = call->resolvedExtension;
        return call->resolved;
    }
    if (extension)
        *extension = false;
    auto target = call->children[0];
    std::vector<D> candidates;
    Type receiver;
    std::vector<E> arguments(call->children.begin() + 1, call->children.end());
    if (target->kind == Expr::Name) {
        if (symbol(target->text) || (typeDecl(target->text) != nullptr))
            return {};
        if (!currentClass.empty()) {
            auto self = std::make_shared<Expr>();
            self->kind = Expr::Name;
            self->text = "this";
            self->loc = target->loc;
            receiver = infer(self);
            candidates = memberFunctions(receiver, target->text);
            if (staticFieldInitializer || (currentFunction && currentFunction->has("static"))) {
                auto count = candidates.size();
                std::erase_if(candidates, [](D method) { return !method->has("static"); });
                if (count && candidates.empty())
                    throw Diagnostic(target->loc, "an instance method requires an object");
            }
        }
        if (candidates.empty())
            candidates = visibleFunctions(target->text);
    } else if (target->kind == Expr::Member) {
        auto parent = target->children[0];
        receiver = infer(parent);
        candidates = memberFunctions(receiver, target->text);
        const bool qualified = typeQualifier(parent) != nullptr;
        if (qualified) {
            auto count = candidates.size();
            std::erase_if(candidates, [](D method) { return !method->has("static"); });
            if (count && candidates.empty())
                throw Diagnostic(call->loc, "an instance method requires an object");
        }
        if (candidates.empty() && !qualified)
            if (auto import = moduleImport(parent))
                candidates = visibleFunctions(target->text, import->importQualifier);
        auto key = receiver.name + "." + target->text;
        if (candidates.empty() && !qualified && extensions.contains(key)) {
            candidates = visibleFunctions(extensions[key]->name);
            if (!candidates.empty()) {
                auto argument = parent;
                if (target->flag && receiver.nullable) {
                    argument = std::make_shared<Expr>(*parent);
                    argument->checkedType = receiver;
                    argument->checkedType.nullable = false;
                    argument->typeChecked = true;
                }
                arguments.insert(arguments.begin(), argument);
                if (extension)
                    *extension = true;
            }
        }
    }
    // Collapse a matching prototype/definition pair into one candidate.
    std::vector<D> unique;
    for (auto candidate : candidates) {
        bool duplicate = false;
        for (auto previous : unique) {
            if (candidate->loc.file != previous->loc.file ||
                candidate->params.size() != previous->params.size() ||
                candidate->generics != previous->generics ||
                candidate->has("__const_method") != previous->has("__const_method"))
                continue;
            bool same = true;
            for (std::size_t i = 0; i < candidate->params.size(); ++i)
                same &= cppType(parameterType(candidate->params[i])) ==
                        cppType(parameterType(previous->params[i]));
            if (same)
                duplicate = true;
        }
        if (!duplicate)
            unique.push_back(candidate);
    }
    return selectOverload(unique, arguments, target->typeArgs, receiver, call->loc, expected);
}
} // namespace less
