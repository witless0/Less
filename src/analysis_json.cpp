#include "semantic.hpp"
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace less {
static std::string quote(const std::string &value) {
    std::ostringstream out;
    out << '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\')
            out << '\\' << c;
        else if (c < 0x20)
            out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c) << std::dec;
        else
            out << c;
    }
    return out.str() + '"';
}
std::string dependencyJson(const std::vector<Module> &modules) {
    std::string result = "{\"schemaVersion\":1,\"modules\":[";
    for (std::size_t i = 0; i < modules.size(); ++i) {
        const auto &module = modules[i];
        if (i)
            result += ',';
        result += "{\"name\":" + quote(module.name) + ",\"path\":" + quote(module.path) + ",\"imports\":[";
        bool first = true;
        for (auto declaration : module.declarations)
            if (declaration->kind == Decl::Import) {
                if (!first)
                    result += ',';
                first = false;
                result += quote(declaration->name);
            }
        result += "]}";
    }
    return result + "]}\n";
}
std::string typeName(const Type &t) {
    if (t.empty())
        return "unknown";
    if (t.name == "function") {
        std::string value = "fn(";
        for (std::size_t i = 0; i + 1 < t.args.size(); ++i) {
            if (i)
                value += ", ";
            value += typeName(t.args[i]);
        }
        return value + ") -> " + (t.args.empty() ? "unknown" : typeName(t.args.back()));
    }
    std::string result = (t.constant ? "const " : "") + t.name;
    if (!t.args.empty()) {
        result += '<';
        for (std::size_t i = 0; i < t.args.size(); ++i) {
            if (i)
                result += ", ";
            result += typeName(t.args[i]);
        }
        result += '>';
    }
    if (t.pointer)
        result += '*';
    if (t.nullable)
        result += '?';
    for (const auto &dimension : t.arrays)
        result += '[' + (inferredExtent(dimension) ? std::string("_") : dimension) + ']';
    if (t.reference)
        result += '&';
    if (!t.taskErrors.empty()) {
        result += " throws(";
        for (std::size_t i = 0; i < t.taskErrors.size(); ++i) {
            if (i)
                result += ", ";
            result += typeName(t.taskErrors[i]);
        }
        result += ")";
    }
    return result;
}
static std::string typeJson(const Type &t) {
    std::string result = "{\"name\":" + quote(t.empty() ? "unknown" : t.name) +
                         ",\"display\":" + quote(typeName(t)) + ",\"args\":[";
    for (std::size_t i = 0; i < t.args.size(); ++i) {
        if (i)
            result += ',';
        result += typeJson(t.args[i]);
    }
    result += "],\"taskErrors\":[";
    for (std::size_t i = 0; i < t.taskErrors.size(); ++i) {
        if (i)
            result += ',';
        result += typeJson(t.taskErrors[i]);
    }
    result += "],\"arrays\":[";
    for (std::size_t i = 0; i < t.arrays.size(); ++i) {
        if (i)
            result += ',';
        result += quote(inferredExtent(t.arrays[i]) ? "_" : t.arrays[i]);
    }
    return result + "],\"reference\":" + (t.reference ? "true" : "false") +
           ",\"constant\":" + (t.constant ? "true" : "false") +
           ",\"nullable\":" + (t.nullable ? "true" : "false") +
           ",\"pointer\":" + (t.pointer ? "true" : "false") +
           ",\"ownerReference\":" + (t.ownerReference ? "true" : "false") + '}';
}
static D original(D d) {
    while (d && d->origin)
        d = d->origin;
    return d;
}
static Location nameLocation(D d) {
    d = original(d);
    return !d->nameLoc.file.empty() ? d->nameLoc : d->loc;
}
static std::string throwsSignature(const std::vector<Type> &errors) {
    if (errors.empty())
        return {};
    if (errors.size() == 1)
        return " throws " + typeName(errors[0]);
    std::string list = " throws (";
    for (std::size_t i = 0; i < errors.size(); ++i) {
        if (i)
            list += ", ";
        list += typeName(errors[i]);
    }
    return list + ')';
}
std::string Analysis::symbolId(D declaration) const {
    if (!declaration)
        return "";
    auto d = original(declaration);
    auto loc = nameLocation(d);
    return loc.file + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.column) + ":" + d->name;
}
void Analysis::error(Location loc, const std::string &message, const std::string &code, ErrorFix fix,
                     std::size_t width, std::vector<DiagnosticNote> notes) {
    issue(std::move(loc), message, code, 1, std::move(fix), width, std::move(notes));
}
void Analysis::warning(Location loc, const std::string &message, const std::string &code, ErrorFix fix) {
    issue(std::move(loc), message, code, 2, std::move(fix));
}
bool Analysis::hasErrors() const {
    return std::any_of(diagnostics.begin(), diagnostics.end(), [](const auto &entry) {
        return entry.severity == 1;
    });
}
void Analysis::issue(Location loc, const std::string &message, const std::string &code, int severity,
                     ErrorFix fix, std::size_t width, std::vector<DiagnosticNote> notes) {
    if (diagnostics.size() >= 100)
        return;
    for (const auto &issue : diagnostics)
        if (issue.loc.file == loc.file && issue.loc.line == loc.line && issue.loc.column == loc.column &&
            issue.message == message)
            return;
    diagnostics.push_back({loc, message, code, severity, std::move(fix), width, std::move(notes)});
}
static std::string kindName(D d) {
    if (d->has("__annotation"))
        return "annotation";
    if (d->has("__type_parameter"))
        return "typeParameter";
    switch (d->kind) {
    case Decl::TypeAlias:
        return "typeAlias";
    case Decl::Function:
        return d->has("__extension") || !d->owner.empty() ? "method" : "function";
    case Decl::Class:
        return "class";
    case Decl::Struct:
        return "struct";
    case Decl::Interface:
        return "interface";
    case Decl::Enum:
        return "enum";
    case Decl::Constructor:
        return "constructor";
    case Decl::Destructor:
        return "destructor";
    case Decl::Operator:
        return "operator";
    case Decl::Property:
        return "property";
    case Decl::Import:
        return "module";
    default:
        return "variable";
    }
}
std::string Analysis::json() const {
    std::map<std::string, std::vector<std::size_t>> lineStarts;
    for (const auto &[file, source] : sources) {
        auto &starts = lineStarts[file];
        starts.push_back(source.starts_with("\xEF\xBB\xBF") ? 3 : 0);
        for (auto end = source.find('\n', starts.front()); end != std::string::npos;
             end = source.find('\n', end + 1))
            starts.push_back(end + 1);
    }
    auto point = [&](const Location &loc, std::size_t extra) {
        int line = std::max(0, loc.line - 1), column = std::max(0, loc.column - 1);
        std::size_t utf16 = 0;
        auto it = sources.find(loc.file);
        if (it != sources.end()) {
            const auto &source = it->second;
            const auto &starts = lineStarts.at(loc.file);
            auto row = static_cast<std::size_t>(line);
            auto start = row < starts.size() ? starts[row] : source.size();
            auto end = std::min(source.size(), start + static_cast<std::size_t>(column) + extra);
            for (auto offset = start; offset < end && source[offset] != '\n' && source[offset] != '\r';
                 ++offset) {
                auto c = static_cast<unsigned char>(source[offset]);
                if ((c & 0xC0) != 0x80)
                    utf16 += c >= 0xF0 ? 2 : 1;
            }
        } else
            utf16 = static_cast<std::size_t>(column) + extra;
        return "{\"line\":" + std::to_string(line) + ",\"character\":" + std::to_string(utf16) + '}';
    };
    auto range = [&](const Location &loc, std::size_t length) {
        return "{\"start\":" + point(loc, 0) + ",\"end\":" + point(loc, std::max<std::size_t>(length, 1)) +
               '}';
    };
    std::string output = "{\"schemaVersion\":1,\"positionEncoding\":\"utf-16\",\"success\":" +
                         std::string(!hasErrors() ? "true" : "false") +
                         ",\"complete\":" + (complete ? "true" : "false") + ",\"files\":[";
    bool first = true;
    for (const auto &[file, source] : sources) {
        if (!first)
            output += ',';
        first = false;
        std::uint64_t hash = 14695981039346656037ull;
        for (std::size_t i = source.starts_with("\xEF\xBB\xBF") ? 3 : 0; i < source.size(); ++i) {
            hash ^= static_cast<unsigned char>(source[i]);
            hash *= 1099511628211ull;
        }
        std::ostringstream hex;
        hex << std::hex << std::setw(16) << std::setfill('0') << hash;
        output += "{\"path\":" + quote(file) + ",\"contentHash\":" + quote(hex.str()) + '}';
    }
    output += "],\"symbols\":[";
    first = true;
    for (const auto &symbol : symbols) {
        auto d = symbol.declaration, origin = original(d);
        if (!first)
            output += ',';
        first = false;
        auto loc = nameLocation(d);
        std::string signature = typeName(symbol.type) + " " +
                                (d->kind == Decl::Operator ? "operator " : "") + origin->name;
        if (d->kind == Decl::TypeAlias)
            signature = "type " + origin->name;
        if (!d->generics.empty()) {
            signature += '<';
            for (std::size_t i = 0; i < d->generics.size(); ++i) {
                if (i)
                    signature += ", ";
                signature += d->generics[i];
            }
            signature += '>';
        }
        if (d->kind == Decl::TypeAlias)
            signature += " = " + typeName(symbol.type);
        if (d->kind == Decl::Function || d->kind == Decl::Constructor || d->kind == Decl::Operator) {
            signature += '(';
            bool firstParam = true;
            for (auto p : d->params) {
                if (p->name == "__self")
                    continue;
                if (!firstParam)
                    signature += ", ";
                firstParam = false;
                signature += typeName(p->type) + " " + p->name;
                if (p->initializer)
                    signature += " = ...";
            }
            signature += ')';
            if (d->has("__const_method"))
                signature += " const";
            signature += throwsSignature(d->errors);
        }
        output += "{\"id\":" + quote(symbol.id) + ",\"name\":" + quote(origin->name) +
                  ",\"kind\":" + quote(symbol.kind.empty() ? kindName(d) : symbol.kind) +
                  ",\"path\":" + quote(loc.file) + ",\"range\":" + range(loc, origin->name.size()) +
                  ",\"type\":" + typeJson(symbol.type) + ",\"signature\":" + quote(signature) +
                  ",\"module\":" + quote(symbol.module) + ",\"parent\":" + quote(symbol.parent) +
                  ",\"exported\":" + (d->exported ? "true" : "false") +
                  ",\"static\":" + (d->has("static") ? "true" : "false") + ",\"access\":" +
                  quote(d->has("private")     ? "private"
                        : d->has("protected") ? "protected"
                                              : "public") +
                  ",\"annotations\":[";
        for (std::size_t i = 0; i < d->annotations.size(); ++i) {
            const auto &use = d->annotations[i];
            if (i)
                output += ',';
            output += "{\"name\":" + quote(use.name) + ",\"target\":" + quote(symbolId(use.declaration)) +
                      ",\"values\":{";
            for (std::size_t j = 0; use.declaration && j < use.values.size(); ++j) {
                if (j)
                    output += ',';
                auto value = use.values[j];
                const auto text = value ? value->text + (value->kind == Expr::Unary ? value->children[0]->text : "")
                                        : "";
                output += quote(use.declaration->members[j]->name) + ':' + quote(text);
            }
            output += "}}";
        }
        output += "],\"parameters\":[";
        bool firstParam = true;
        for (auto p : d->params) {
            if (p->name == "__self")
                continue;
            if (!firstParam)
                output += ',';
            firstParam = false;
            output += "{\"name\":" + quote(p->name) + ",\"type\":" + typeJson(p->type) +
                      ",\"optional\":" + (p->initializer ? "true" : "false") + '}';
        }
        output += "],\"scopeRange\":{\"start\":" + point(symbol.scopeStart, 0) +
                  ",\"end\":" + point(symbol.scopeEnd, 0) + "}}";
    }
    output += "],\"expressions\":[";
    first = true;
    for (const auto &info : expressions) {
        auto e = info.expression;
        auto loc = e->nameLoc.file.empty() ? e->loc : e->nameLoc;
        if (!first)
            output += ',';
        first = false;
        output += "{\"path\":" + quote(loc.file) +
                  ",\"range\":" + range(loc, e->text.empty() ? 1 : e->text.size()) +
                  ",\"type\":" + typeJson(info.type) + ",\"target\":" + quote(info.target) +
                  ",\"deferred\":" + (info.deferred ? "true" : "false") +
                  ",\"kind\":" + std::to_string(e->kind);
        if (e->resolved) {
            auto d = e->resolved;
            std::string signature = typeName(info.type) + " " +
                                    (d->kind == Decl::Operator ? "operator " : "") + original(d)->name + '(';
            output += ",\"parameters\":[";
            bool firstParam = true;
            for (auto p : d->params) {
                if (p->name == "__self")
                    continue;
                if (!firstParam) {
                    output += ',';
                    signature += ", ";
                }
                firstParam = false;
                signature += typeName(p->type) + " " + p->name;
                if (p->initializer)
                    signature += " = ...";
                output += "{\"name\":" + quote(p->name) + ",\"type\":" + typeJson(p->type) +
                          ",\"optional\":" + (p->initializer ? "true" : "false") + '}';
            }
            signature += ')';
            if (d->has("__const_method"))
                signature += " const";
            signature += throwsSignature(d->errors);
            output += "],\"signature\":" + quote(signature);
        }
        output += '}';
    }
    output += "],\"diagnostics\":[";
    first = true;
    for (const auto &issue : diagnostics) {
        if (!first)
            output += ',';
        first = false;
        output += "{\"path\":" + quote(issue.loc.file) + ",\"range\":" + range(issue.loc, issue.width) +
                  ",\"severity\":" + std::to_string(issue.severity) + ",\"code\":" + quote(issue.code) +
                  ",\"message\":" + quote(issue.message);
        if (!issue.notes.empty()) {
            output += ",\"relatedInformation\":[";
            bool firstNote = true;
            for (const auto &note : issue.notes) {
                if (!firstNote)
                    output += ',';
                firstNote = false;
                output += "{\"path\":" + quote(note.location.file) + ",\"range\":" +
                          range(note.location, 1) + ",\"message\":" + quote(note.message) + '}';
            }
            output += ']';
        }
        const auto &fix = issue.errorFix;
        if (!fix.types.empty() || !fix.awaitReceiver.file.empty() ||
            (issue.code == "S_UNSAFE_REQUIRED" && !fix.beforeStatement.file.empty())) {
            output += ",\"data\":{\"errorTypes\":[";
            for (std::size_t i = 0; i < fix.types.size(); ++i) {
                if (i)
                    output += ',';
                output += quote(fix.types[i]);
            }
            output += ']';
            if (!fix.beforeStatement.file.empty())
                output += ",\"beforeStatement\":" + point(fix.beforeStatement, 0);
            if (!fix.functionName.file.empty())
                output += ",\"functionName\":" + point(fix.functionName, 0);
            if (!fix.types.empty() && !fix.afterTryHandler.file.empty())
                output += ",\"afterTryHandler\":" + point(fix.afterTryHandler, 0);
            if (!fix.awaitReceiver.file.empty())
                output += ",\"awaitReceiver\":" + point(fix.awaitReceiver, 0);
            if (!fix.imports.empty()) {
                output += ",\"imports\":{";
                bool firstModule = true;
                for (const auto &[module, names] : fix.imports) {
                    if (!firstModule)
                        output += ',';
                    firstModule = false;
                    output += quote(module) + ":[";
                    bool firstName = true;
                    for (const auto &name : names) {
                        if (!firstName)
                            output += ',';
                        firstName = false;
                        output += quote(name);
                    }
                    output += ']';
                }
                output += '}';
            }
            output += '}';
        }
        output += '}';
    }
    return output + "]}\n";
}
} // namespace less
