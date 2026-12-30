// LeakD Env Logger - by Prostone - leakd.fr
#include "core/json.h"

#include "core/text.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace rbx::json {

static constexpr int kMaxDepthCap = 1024;

const Value* Value::find(std::string_view key) const {
    for (auto it = object.rbegin(); it != object.rend(); ++it)
        if (it->first == key) return &it->second;
    return nullptr;
}

std::string Value::getString(std::string_view key, std::string def) const {
    const Value* v = find(key);
    return v && v->type == Type::String ? v->string : def;
}

double Value::getNumber(std::string_view key, double def) const {
    const Value* v = find(key);
    return v && v->type == Type::Number ? v->number : def;
}

long long Value::getInt(std::string_view key, long long def) const {
    const Value* v = find(key);
    if (!v || v->type != Type::Number) return def;
    const char* first = v->string.data();
    const char* last = first + v->string.size();
    long long exact = 0;
    auto [end, ec] = std::from_chars(first, last, exact);
    if (end == last && ec == std::errc()) return exact;
    if (end == last && ec == std::errc::result_out_of_range) return def;
    double d = std::trunc(v->number);
    return d >= -9223372036854775808.0 && d < 9223372036854775808.0 ? static_cast<long long>(d) : def;
}

bool Value::getBool(std::string_view key, bool def) const {
    const Value* v = find(key);
    return v && v->type == Type::Bool ? v->boolean : def;
}

// made by Prostone - leakd.fr
namespace {

struct Parser {
    std::string_view s;
    int maxDepth;
    size_t pos = 0;
    const char* message = nullptr;

    bool fail(const char* m) {
        if (!message) message = m;
        return false;
    }
    char peek() const { return pos < s.size() ? s[pos] : '\0'; }
    bool eat(char c) {
        if (pos >= s.size() || s[pos] != c) return false;
        ++pos;
        return true;
    }
    void space() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos;
    }
    bool digit() const { return peek() >= '0' && peek() <= '9'; }

    bool value(Value& out, int depth) {
        space();
        switch (peek()) {
        case '{': return object(out, depth + 1);
        case '[': return array(out, depth + 1);
        case '"': out.type = Value::Type::String; return string(out.string);
        case 't': out.type = Value::Type::Bool; out.boolean = true; return word("true");
        case 'f': out.type = Value::Type::Bool; return word("false");
        case 'n': return word("null");
        default: return number(out);
        }
    }

    bool word(std::string_view w) {
        if (s.substr(pos, w.size()) != w) return fail("invalid literal");
        pos += w.size();
        return true;
    }

    bool object(Value& out, int depth) {
        if (depth > maxDepth) return fail("nesting too deep");
        out.type = Value::Type::Object;
        ++pos;
        space();
        if (eat('}')) return true;
        do {
            space();
            if (peek() != '"') return fail("expected a string key");
            auto& member = out.object.emplace_back();
            if (!string(member.first)) return false;
            space();
            if (!eat(':')) return fail("expected ':'");
            if (!value(member.second, depth)) return false;
            space();
        } while (eat(','));
        return eat('}') || fail("expected ',' or '}'");
    }

// LeakD Env Logger
    bool array(Value& out, int depth) {
        if (depth > maxDepth) return fail("nesting too deep");
        out.type = Value::Type::Array;
        ++pos;
        space();
        if (eat(']')) return true;
        do {
            if (!value(out.array.emplace_back(), depth)) return false;
            space();
        } while (eat(','));
        return eat(']') || fail("expected ',' or ']'");
    }

    bool hex4(unsigned& cp) {
        if (s.size() - pos < 4) return fail("invalid \\u escape");
        const char* first = s.data() + pos;
        auto [end, ec] = std::from_chars(first, first + 4, cp, 16);
        if (ec != std::errc() || end != first + 4) return fail("invalid \\u escape");
        pos += 4;
        return true;
    }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
            return;
        }
        int extra = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
        static constexpr unsigned char lead[] = {0, 0xC0, 0xE0, 0xF0};
        out += static_cast<char>(lead[extra] | (cp >> (6 * extra)));
        while (extra--) out += static_cast<char>(0x80 | ((cp >> (6 * extra)) & 0x3F));
    }

    bool string(std::string& out) {
        ++pos;
        for (;;) {
            size_t start = pos;
            while (pos < s.size() && s[pos] != '"' && s[pos] != '\\' && static_cast<unsigned char>(s[pos]) >= 0x20) ++pos;
            out.append(s.data() + start, pos - start);
            if (pos >= s.size()) return fail("unterminated string");
            if (eat('"')) return true;
            if (!eat('\\')) return fail("control character in string");
            char c = peek();
            ++pos;
            switch (c) {
            case '"': case '\\': case '/': out += c; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    unsigned low = 0;
                    if (!eat('\\') || !eat('u') || !hex4(low) || low < 0xDC00 || low > 0xDFFF)
                        return fail("unpaired surrogate");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return fail("unpaired surrogate");
                }
                utf8(out, cp);
                break;
            }
            default: return fail("invalid escape");
            }
        }
    }

// by LeakD
    bool digits() {
        if (!digit()) return fail("invalid value");
        while (digit()) ++pos;
        return true;
    }

    bool number(Value& out) {
        size_t start = pos;
        eat('-');
        if (!eat('0') && !digits()) return false;
        if (eat('.') && !digits()) return false;
        if (eat('e') || eat('E')) {
            if (!eat('+')) eat('-');
            if (!digits()) return false;
        }
        out.type = Value::Type::Number;
        out.string.assign(s.substr(start, pos - start));
        auto [end, ec] = std::from_chars(out.string.data(), out.string.data() + out.string.size(), out.number);
        if (ec == std::errc::result_out_of_range) out.number = std::strtod(out.string.c_str(), nullptr);
        return true;
    }
};

void write(std::string& out, const Value& v) {
    switch (v.type) {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += v.boolean ? "true" : "false"; break;
    case Value::Type::Number:
        if (!v.string.empty()) {
            out += v.string;
        } else if (std::isfinite(v.number)) {
            char buf[32];
            out.append(buf, std::to_chars(buf, buf + sizeof buf, v.number).ptr);
        } else {
            out += "null";
        }
        break;
    case Value::Type::String: escapeString(out, v.string); break;
    case Value::Type::Array:
        out += '[';
        for (size_t i = 0; i < v.array.size(); ++i) {
            if (i) out += ',';
            write(out, v.array[i]);
        }
        out += ']';
        break;
    case Value::Type::Object:
        out += '{';
        for (size_t i = 0; i < v.object.size(); ++i) {
            if (i) out += ',';
            escapeString(out, v.object[i].first);
            out += ':';
            write(out, v.object[i].second);
        }
        out += '}';
        break;
    }
}

// Discord: prostone_hel - leakd.fr
}

std::optional<Value> parse(std::string_view text, std::string* error, int maxDepth) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    Parser p{text, std::min(maxDepth, kMaxDepthCap)};
    std::optional<Value> result(std::in_place);
    if (p.value(*result, 0)) {
        p.space();
        if (p.pos == text.size()) return result;
        p.fail("trailing characters");
    }
    if (error) *error = "JSON: " + std::string(p.message) + " at byte " + std::to_string(p.pos);
    return std::nullopt;
}

void escapeString(std::string& out, std::string_view s) {
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (size_t i = 0; i < s.size(); ++i) {
        if (size_t run = text::plainRun(s, i)) {
            out.append(s, i, run);
            i += run;
            if (i == s.size()) break;
        }
        const char c = s[i];
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += "\\u00";
                out += hex[(c >> 4) & 0xF];
                out += hex[c & 0xF];
            } else {
                out += c;
            }
        }
    }
    out += '"';
}

// by LeakD - leakd.fr
std::string stringify(const Value& v) {
    std::string out;
    write(out, v);
    return out;
}

}
