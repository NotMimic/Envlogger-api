// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include "core/text.h"

#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>

namespace rbx::recon {
namespace {

bool isLetter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

bool isHidden(uint32_t cp) {
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || cp == 0xAD || (cp >= 0x200B && cp <= 0x200F) ||
           (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F) || cp == 0xFEFF ||
           (cp >= 0xFFF9 && cp <= 0xFFFB) || (cp >= 0xE0000 && cp <= 0xE007F);
}

void escape(std::string& out, std::string_view s, bool quoted) {
    auto decimal = [&](unsigned char c) {
        out += '\\';
        out += char('0' + c / 100);
        out += char('0' + c / 10 % 10);
        out += char('0' + c % 10);
    };
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = 0;
        size_t n = text::utf8Sequence(s, i, cp);
        if (!n) {
            decimal(static_cast<unsigned char>(s[i++]));
            continue;
        }
        if (cp == '\n')
            out += "\\n";
        else if (cp == '\r')
            out += "\\r";
        else if (cp == '\t')
            out += "\\t";
        else if (quoted && (cp == '\\' || cp == '"')) {
            out += '\\';
            out += char(cp);
        } else if (!isHidden(cp))
            out.append(s.substr(i, n));
        else if (cp < 0x80)
            decimal(static_cast<unsigned char>(cp));
        else {
            static constexpr char hex[] = "0123456789ABCDEF";
            out += "\\u{";
            for (int shift = cp > 0xFFFF ? 16 : 12; shift >= 0; shift -= 4)
                out += hex[(cp >> shift) & 0xF];
            out += '}';
        }
        i += n;
    }
}

// Discord: prostone_hel - leakd.fr
bool fitsLongBrackets(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = 0;
        size_t n = text::utf8Sequence(s, i, cp);
        if (!n || (cp != '\n' && cp != '\t' && isHidden(cp)))
            return false;
        i += n;
    }
    return true;
}

}

bool isIdentifier(std::string_view s) {
    static constexpr std::string_view keywords[] = {"and", "break", "do", "else", "elseif", "end", "false", "for",
        "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    if (s.empty() || !isLetter(s[0]))
        return false;
    if (!std::all_of(s.begin(), s.end(), [](char c) { return isLetter(c) || isDigit(c); }))
        return false;
    return std::find(std::begin(keywords), std::end(keywords), s) == std::end(keywords);
}

std::string quote(std::string_view bytes) {
    std::string out = "\"";
    escape(out, bytes, true);
    out += '"';
    return out;
}

std::string stringLiteral(std::string_view bytes) {
    size_t newlines = size_t(std::count(bytes.begin(), bytes.end(), '\n'));
    if (bytes.size() < 120 || newlines < 2 || !fitsLongBrackets(bytes))
        return quote(bytes);
    std::string level;
    for (;;) {
        std::string close = "]" + level + "]";
        std::string_view start(close.data(), close.size() - 1);
        bool endsWithStart = bytes.size() >= start.size() && bytes.substr(bytes.size() - start.size()) == start;
        if (bytes.find(close) == std::string_view::npos && !endsWithStart)
            break;
        level += '=';
        if (level.size() > 16)
            return quote(bytes);
    }
    std::string out = "[" + level + "[";
    if (bytes[0] == '\n')
        out += '\n';
    out += bytes;
    out += "]" + level + "]";
    return out;
}

// by LeakD - leakd.fr
std::string numberText(double n) {
    if (std::isnan(n))
        return "0/0";
    if (std::isinf(n))
        return n > 0 ? "math.huge" : "-math.huge";
    char buf[32];
    return std::string(buf, std::to_chars(buf, buf + sizeof buf, n).ptr);
}

size_t ownChunk(std::string_view message, bool anywhere) {
    size_t at = 0;
    while (at + 3 <= message.size() && message[at] == '\xe2' &&
           ((message[at + 1] == '\x80' && message[at + 2] >= '\x8b' && message[at + 2] <= '\x8d') ||
               (message[at + 1] == '\x81' && message[at + 2] == '\xa0')))
        at += 3;
    return at >= 12 && (anywhere || (at < message.size() && message[at] == ':')) ? at : 0;
}

std::string commentText(std::string_view s, size_t max) {
    std::string readable;
    for (size_t i = 0; i < s.size();) {
        size_t name = ownChunk(s.substr(i), true);
        if (name) {
            readable += "script";
            i += name;
        } else {
            readable += s[i++];
        }
    }
    s = readable;
    std::string out;
    std::string_view shown = text::prefix(s, max);
    escape(out, shown, false);
    if (shown.size() < s.size())
        out += "...";
    for (size_t at = out.find("]]"); at != std::string::npos; at = out.find("]]", at))
        out.insert(at + 1, 1, ' ');
    if (!out.empty() && out.back() == ']')
        out += ' ';
    return out;
}

std::string identifierFrom(std::string_view words, std::string_view fallback, bool keepCase) {
    std::string out;
    bool boundary = false;
    for (char c : words) {
        if (!isLetter(c) && !isDigit(c)) {
            boundary = !out.empty();
            continue;
        }
        if (boundary && c >= 'a' && c <= 'z')
            c = char(c - 'a' + 'A');
        boundary = false;
        out += c;
        if (out.size() >= 32)
            break;
    }
    if (!keepCase) {
        for (size_t i = 0; i < out.size() && out[i] >= 'A' && out[i] <= 'Z'; ++i) {
            if (i > 0 && i + 1 < out.size() && out[i + 1] >= 'a' && out[i + 1] <= 'z')
                break;
            out[i] = char(out[i] - 'A' + 'a');
        }
    }
    if (out.empty() || isDigit(out[0]) || !isIdentifier(out))
        return std::string(fallback);
    return out;
}

// leakd.fr
Path parsePath(std::string_view s) {
    Path path;
    size_t i = 0;
    auto name = [&] {
        size_t start = i;
        while (i < s.size() && (isLetter(s[i]) || isDigit(s[i])))
            ++i;
        return std::string(s.substr(start, i - start));
    };
    auto quoted = [&](std::string& out) {
        if (i >= s.size() || s[i] != '"')
            return false;
        for (++i; i < s.size() && s[i] != '"'; ++i) {
            if (s[i] != '\\') {
                out += s[i];
                continue;
            }
            if (++i >= s.size())
                return false;
            char c = s[i];
            if (c == 'n')
                out += '\n';
            else if (c == 'r')
                out += '\r';
            else if (c == 't')
                out += '\t';
            else if (c == '\\' || c == '"')
                out += c;
            else if (isDigit(c)) {
                int v = 0;
                for (int k = 0; k < 3 && i < s.size() && isDigit(s[i]); ++k)
                    v = v * 10 + (s[i++] - '0');
                --i;
                out += char(v);
            } else if (c == 'u' && i + 1 < s.size() && s[i + 1] == '{') {
                uint32_t cp = 0;
                const char* first = s.data() + i + 2;
                auto [end, ec] = std::from_chars(first, s.data() + s.size(), cp, 16);
                if (ec != std::errc() || end == s.data() + s.size() || *end != '}' || cp > 0x10FFFF)
                    return false;
                i = size_t(end - s.data());
                if (cp < 0x80)
                    out += char(cp);
                else {
                    int more = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
                    out += char((0xF00 >> (more + 1)) | (cp >> (6 * more)));
                    while (more--)
                        out += char(0x80 | ((cp >> (6 * more)) & 0x3F));
                }
            } else
                return false;
        }
        if (i >= s.size())
            return false;
        ++i;
        return true;
    };

// by Prostone
    path.root = name();
    if (path.root.empty() || isDigit(path.root[0]))
        return {};
    while (i < s.size()) {
        if (s[i] == '.') {
            ++i;
            std::string n = name();
            if (n.empty())
                return {};
            path.names.push_back(std::move(n));
        } else if (s[i] == '[') {
            ++i;
            std::string n;
            if (!quoted(n) || i >= s.size() || s[i] != ']')
                return {};
            ++i;
            path.names.push_back(std::move(n));
        } else {
            return {};
        }
    }
    path.rooted = path.root == "game" || path.root == "workspace";
    return path;
}

namespace {

bool plainExpression(const std::string& text) {
    if (text.empty() || text.size() > 8192)
        return false;
    int depth = 0, operators = 0;
    for (char c : text) {
        depth += (c == '(' || c == '{' || c == '[') - (c == ')' || c == '}' || c == ']');
        operators += c == '-' || c == '^' || c == '#';
        if (depth > 32 || operators > 256)
            return false;
    }
    if (text.find("function") != std::string::npos)
        return false;
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    std::string source = "return " + text;
    Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator, Luau::ParseOptions());
    if (!result.errors.empty() || !result.root || result.root->body.size != 1)
        return false;
    Luau::AstStatReturn* ret = result.root->body.data[0]->as<Luau::AstStatReturn>();
    return ret && ret->list.size == 1;
}

// made by Prostone - leakd.fr
}

bool isRecipe(std::string_view text) {
    if (text.empty())
        return false;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '"') {
            for (++i; i < text.size() && text[i] != '"' && text[i] != '\n' && text[i] != '\r'; ++i)
                i += text[i] == '\\' ? 1 : 0;
            if (i >= text.size() || text[i] != '"')
                return false;
            ++i;
            continue;
        }
        size_t word = 0;
        for (std::string_view token : {"string.rep(", "table.concat({", "})", " .. ", ", ", "(", ")"})
            if (!word && text.substr(i).starts_with(token))
                word = token.size();
        while (!word && i + word < text.size() && isDigit(text[i + word]))
            ++word;
        if (!word)
            return false;
        i += word;
    }
    return true;
}

bool isDefinition(std::string_view declarations, std::string_view name, std::string_view rest) {
    if (rest.empty() || (rest[0] != '(' && rest[0] != '<') || (!name.empty() && !isIdentifier(name)))
        return false;
    std::string source(declarations);
    source += "local function definition";
    source += rest;
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator, Luau::ParseOptions());
    if (!result.errors.empty() || !result.root || result.root->body.size == 0)
        return false;
    for (size_t i = 0; i < result.root->body.size; ++i) {
        Luau::AstStat* stat = result.root->body.data[i];
        bool last = i + 1 == result.root->body.size;
        if (!stat->is<Luau::AstStatLocalFunction>() && (last || !stat->is<Luau::AstStatLocal>()))
            return false;
    }
    Luau::Location end = result.root->body.data[result.root->body.size - 1]->location;
    size_t line = 0, at = 0;
    while (line < end.end.line && at < source.size())
        line += source[at++] == '\n';
    return at + end.end.column == source.size();
}

// LeakD Env Logger
static std::string keyWithTangents(const std::string& text) {
    static constexpr std::string_view kWith = " with ";
    const size_t at = text.rfind(kWith);
    if (at == std::string::npos || text.find("CurveKey.new(") == std::string::npos || !plainExpression(text.substr(0, at)))
        return {};
    std::string body = "(function() local key = " + text.substr(0, at);
    std::string_view rest = std::string_view(text).substr(at + kWith.size());
    while (!rest.empty()) {
        const std::string_view name = rest.starts_with("LeftTangent = ")    ? "LeftTangent"
                                      : rest.starts_with("RightTangent = ") ? "RightTangent"
                                                                            : "";
        if (name.empty())
            return {};
        rest.remove_prefix(name.size() + 3);
        const std::string value(rest.substr(0, rest.find(", ")));
        if (value.find_first_not_of("0123456789.+-/enilmathug") != std::string::npos || !plainExpression(value))
            return {};
        body += " key." + std::string(name) + " = " + value;
        rest.remove_prefix(std::min(rest.size(), value.size() + 2));
    }
    return body + " return key end)()";
}

Expr datatypeExpr(const std::string& text) {
    if (std::string key = keyWithTangents(text); !key.empty())
        return Expr::code(key);
    if (!plainExpression(text))
        return Expr::missing("value " + commentText(text, 80));
    const size_t open = text.find('('), dot = text.find('.');
    if (open == std::string::npos || dot >= open || text.back() != ')' || !isIdentifier(std::string_view(text).substr(0, dot)))
        return Expr::code(text);
    if (const std::string_view maker = std::string_view(text).substr(dot + 1, open - dot - 1); maker != "new" && maker != "fromRGB")
        return Expr::code(text);
    Expr e;
    e.op = Expr::Op::Construct;
    e.text = text.substr(0, open);
    for (std::string_view rest = std::string_view(text).substr(open + 1, text.size() - open - 2); !rest.empty();) {
        size_t end = 0;
        for (int depth = 0; end < rest.size() && !(depth == 0 && rest[end] == ','); ++end)
            depth += rest[end] == '(' ? 1 : rest[end] == ')' ? -1 : 0;
        const std::string_view one = rest.substr(0, end);
        rest.remove_prefix(std::min(rest.size(), one.size() + 2));
        double n = 0;
        if (one == "true" || one == "false" || (one.starts_with("Enum.") && std::all_of(one.begin(), one.end(), [](char c) { return c == '.' || c == '_' || isalnum(static_cast<unsigned char>(c)); }))) {
            e.kids.push_back(Expr::code(std::string(one)));
        } else if (const auto [next, ec] = std::from_chars(one.data(), one.data() + one.size(), n); ec == std::errc() && next == one.data() + one.size() && std::isfinite(n)) {
            e.kids.push_back(Expr::number(n));
        } else if (one.ends_with(')') && one.find(".new(") != std::string_view::npos) {
            Expr inner = datatypeExpr(std::string(one));
            if (inner.op != Expr::Op::Construct)
                return Expr::code(text);
            e.kids.push_back(std::move(inner));
        } else {
            return Expr::code(text);
        }
    }
    return e;
}

// by LeakD
}
