#include "compiler.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace less {
bool reserved(const std::string &name) {
    static const std::set<std::string> words = {
        "import",    "from",     "export",   "as",        "extern",   "void",    "bool",       "char",
        "byte",      "short",    "int",      "long",      "float",    "double",  "string",     "type",
        "i8",        "i16",      "i32",      "i64",       "u8",       "u16",     "u32",        "u64",
        "f32",       "f64",      "usize",    "isize",     "var",      "struct",  "class",      "enum",
        "interface", "this",     "super",    "static",    "operator", "extends", "implements", "virtual",
        "override",  "final",    "abstract", "extension",                       "public",     "private",
        "protected", "new",      "mut",      "const",     "unsafe",   "inline",  "sizeof",     "alignas",
        "packed",    "offsetof", "if",       "else",      "while",    "for",     "in",         "break",
        "continue",  "return",   "switch",   "case",      "default",  "try",     "catch",      "throw",
        "throws",    "async",    "await",    "comptime",  "true",     "false",   "null", "defer", "test", "delegate",
        "exception", "escapes", "invalidates", "annotation"};
    return words.contains(name);
}
bool Decl::has(const std::string &s) const {
    return std::find(modifiers.begin(), modifiers.end(), s) != modifiers.end();
}
std::string Decl::nativeName() const {
    const auto &symbol = nativeSymbol.empty() ? name : nativeSymbol;
    if (nativeModule.empty())
        return symbol;
    // Runtime declarations use three underscores. Keep two-underscore bindings valid.
    if (symbol.starts_with("___"))
        return symbol.substr(3);
    return symbol.starts_with("__") ? symbol.substr(2) : symbol;
}
std::string readFile(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("cannot open file: " + pathText(path));
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static void validateUTF8(const std::string &s, const std::string &file) {
    int line = 1, col = 1;
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        std::size_t n = 1;
        std::uint32_t v = c;
        if (c >= 0x80) {
            if (c >= 0xC2 && c <= 0xDF) {
                n = 2;
                v = c & 31;
            } else if (c >= 0xE0 && c <= 0xEF) {
                n = 3;
                v = c & 15;
            } else if (c >= 0xF0 && c <= 0xF4) {
                n = 4;
                v = c & 7;
            } else
                throw Diagnostic({file, line, col}, "invalid UTF-8 source");
            if (i + n > s.size())
                throw Diagnostic({file, line, col}, "truncated UTF-8 sequence");
            for (std::size_t j = 1; j < n; ++j) {
                unsigned char b = s[i + j];
                if ((b & 0xC0) != 0x80)
                    throw Diagnostic({file, line, col}, "invalid UTF-8 continuation");
                v = (v << 6) | (b & 63);
            }
            if ((n == 3 && v < 0x800) || (n == 4 && v < 0x10000) || (v >= 0xD800 && v <= 0xDFFF) ||
                v > 0x10FFFF)
                throw Diagnostic({file, line, col}, "invalid UTF-8 code point");
        }
        if (c == '\n') {
            ++line;
            col = 1;
        } else
            ++col;
        i += n;
    }
}
std::vector<Token> lex(const std::string &source, const std::string &file) {
    validateUTF8(source, file);
    std::vector<Token> result;
    std::size_t p = 0;
    int line = 1, col = 1;
    if (source.starts_with("\xEF\xBB\xBF"))
        p = 3;
    auto step = [&]() {
        char c = source[p++];
        if (c == '\n') {
            ++line;
            col = 1;
        } else
            ++col;
        return c;
    };
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    auto nameStart = [](unsigned char c) { return std::isalpha(c) || c == '_'; };
    auto namePart = [&](unsigned char c) { return nameStart(c) || digit(c); };
    while (p < source.size()) {
        unsigned char c = source[p];
        if (std::isspace(c)) {
            step();
            continue;
        }
        if (c == '#') {
            while (p < source.size() && source[p] != '\n')
                step();
            continue;
        }
        Location loc{file, line, col};
        std::size_t start = p;
        if (nameStart(c)) {
            while (p < source.size() && namePart(source[p]))
                step();
            result.push_back({TokenKind::Name, source.substr(start, p - start), loc});
            continue;
        }
        if (digit(c)) {
            bool floating = false;
            if (c == '0' && p + 1 < source.size() && (source[p + 1] == 'x' || source[p + 1] == 'b')) {
                char base = source[p + 1];
                step();
                step();
                std::size_t digits = 0;
                while (
                    p < source.size() &&
                    (source[p] == '_' || (base == 'x' ? std::isxdigit(static_cast<unsigned char>(source[p]))
                                                      : (source[p] == '0' || source[p] == '1')))) {
                    if (source[p] != '_')
                        ++digits;
                    step();
                }
                if (!digits)
                    throw Diagnostic(loc, "expected digits after base prefix");
            } else {
                while (p < source.size() && (digit(source[p]) || source[p] == '_'))
                    step();
                if (p + 1 < source.size() && source[p] == '.' && digit(source[p + 1])) {
                    floating = true;
                    step();
                    while (p < source.size() && (digit(source[p]) || source[p] == '_'))
                        step();
                }
                if (p < source.size() && (source[p] == 'e' || source[p] == 'E')) {
                    floating = true;
                    step();
                    if (p < source.size() && (source[p] == '+' || source[p] == '-'))
                        step();
                    if (p == source.size() || !digit(source[p]))
                        throw Diagnostic(loc, "expected exponent digits");
                    while (p < source.size() && digit(source[p]))
                        step();
                }
                if (p < source.size() && source[p] == 'f') {
                    floating = true;
                    step();
                }
            }
            if (p < source.size() && nameStart(source[p]))
                throw Diagnostic(loc, "invalid numeric literal suffix");
            (void)floating;
            auto text = source.substr(start, p - start);
            if (text.ends_with('_') || text.find("__") != std::string::npos || text.starts_with("0x_") ||
                text.starts_with("0b_"))
                throw Diagnostic(loc, "misplaced digit separator");
            result.push_back({TokenKind::Number, text, loc});
            continue;
        }
        bool interpolated = c == '$' && p + 1 < source.size() && source[p + 1] == '"';
        if (c == '"' || c == '\'' || interpolated) {
            if (interpolated)
                step();
            char quote = step();
            bool closed = false;
            int units = 0;
            while (p < source.size()) {
                char ch = step();
                if (ch == quote) {
                    closed = true;
                    break;
                }
                if (ch == '\n' || ch == '\r')
                    throw Diagnostic(loc, "newline inside literal");
                if (ch == '\\') {
                    if (p == source.size())
                        break;
                    char escape = step();
                    if (escape == 'x') {
                        for (int k = 0; k < 2; ++k) {
                            if (p == source.size() || !std::isxdigit(static_cast<unsigned char>(source[p])))
                                throw Diagnostic(loc, "expected two hex escape digits");
                            step();
                        }
                    } else if (std::string("ntr\\\"'0").find(escape) == std::string::npos)
                        throw Diagnostic(loc, "unknown escape sequence");
                } else if (quote == '\'' && static_cast<unsigned char>(ch) >= 128)
                    throw Diagnostic(loc, "char literal must contain one ASCII byte");
                ++units;
            }
            if (!closed)
                throw Diagnostic(loc, "unterminated literal");
            if (quote == '\'' && units != 1)
                throw Diagnostic(loc, "char literal must contain exactly one byte");
            result.push_back({interpolated    ? TokenKind::Interpolation
                              : quote == '\'' ? TokenKind::Character
                                              : TokenKind::String,
                              source.substr(start, p - start), loc});
            continue;
        }
        static const std::vector<std::string> operators = {
            "..=", "^^=", "<<=", ">>=", "?.", "::", "??", "->", "..", "==", "!=", "<=", ">=", "&&", "||",
            "^^",  "<<",  ">>",  "+=",  "-=", "*=", "/=", "%=", "^=", "&=", "|=", "++", "--"};
        bool matched = false;
        for (const auto &op : operators)
            if (source.compare(p, op.size(), op) == 0) {
                for (std::size_t n = 0; n < op.size(); ++n)
                    step();
                result.push_back({TokenKind::Symbol, op, loc});
                matched = true;
                break;
            }
        if (matched)
            continue;
        if (std::string("(){}[];,:.?+-*/%~!&|^=<>@$").find(c) != std::string::npos) {
            step();
            result.push_back({TokenKind::Symbol, std::string(1, c), loc});
            continue;
        }
        throw Diagnostic(loc, "unexpected character in source");
    }
    result.push_back({TokenKind::End, "<eof>", {file, line, col}});
    return result;
}
} // namespace less
