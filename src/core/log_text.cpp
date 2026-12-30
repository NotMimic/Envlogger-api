// LeakD Env Logger - by Prostone - leakd.fr
#include "core/log_text.h"

#include "core/text.h"
#include "datatypes/datatypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

namespace rbx::log {
namespace {

constexpr size_t kRecipeBudget = 1u << 30;
constexpr size_t kMaxPeriod = 64;
constexpr size_t kMinRepeat = 64;

std::atomic<size_t> recipeScanned{0};

bool isHidden(uint32_t cp) {
    return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F) || cp == 0xAD || (cp >= 0x200B && cp <= 0x200F) ||
           (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F) || cp == 0xFEFF ||
           (cp >= 0xFFF9 && cp <= 0xFFFB) || (cp >= 0xE0000 && cp <= 0xE007F);
}

size_t matching(const char* a, const char* b, size_t n) {
    size_t k = 0;
    while (k + 4096 <= n && std::memcmp(a + k, b + k, 4096) == 0) k += 4096;
    while (k < n && a[k] == b[k]) ++k;
    return k;
}

}

std::atomic<size_t> stringLimit{kMaxString};

void escape(std::string& out, std::string_view s, Escape mode) {
    static constexpr char hex[] = "0123456789ABCDEF";
    auto decimal = [&](unsigned char c) {
        out += '\\';
        out += static_cast<char>('0' + c / 100);
        out += static_cast<char>('0' + c / 10 % 10);
        out += static_cast<char>('0' + c % 10);
    };
    for (size_t i = 0; i < s.size();) {
        if (size_t run = text::plainRun(s, i)) {
            out.append(s, i, run);
            i += run;
            continue;
        }
        uint32_t cp = 0;
        size_t n = text::utf8Sequence(s, i, cp);
        if (!n) {
            decimal(static_cast<unsigned char>(s[i++]));
            continue;
        }
        if (cp == '\n') out += "\\n";
        else if (cp == '\r') out += "\\r";
        else if (cp == '\t') out += "\\t";
        else if (cp == '\\' && mode != Escape::Code) out += "\\\\";
        else if (cp == '"' && mode == Escape::Quoted) out += "\\\"";
        else if (!isHidden(cp)) out.append(s.substr(i, n));
        else if (cp < 0x80) decimal(static_cast<unsigned char>(cp));
        else {
            out += "\\u{";
            for (int shift = cp > 0xFFFF ? 16 : 12; shift >= 0; shift -= 4) out += hex[(cp >> shift) & 0xF];
            out += '}';
        }
        i += n;
    }
}

// LeakD Env Logger
void appendQuoted(std::string& out, std::string_view s) {
    out += '"';
    escape(out, s, Escape::Quoted);
    out += '"';
}

std::string quote(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    appendQuoted(out, s);
    return out;
}

std::string bufferText(std::string_view bytes) { return "buffer.fromstring(" + quote(bytes) + ")"; }

bool isIdentifier(std::string_view s) {
    static constexpr std::string_view keywords[] = {"and", "break", "do", "else", "elseif", "end", "false", "for",
        "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    if (s.empty() || !letter(s[0])) return false;
    if (!std::all_of(s.begin(), s.end(), [&](char c) { return letter(c) || (c >= '0' && c <= '9'); })) return false;
    if (s.size() > 8 || (s[0] >= 'A' && s[0] <= 'Z')) return true;
    return std::find(std::begin(keywords), std::end(keywords), s) == std::end(keywords);
}

void appendMember(std::string& path, std::string_view name) {
    if (isIdentifier(name)) {
        path += '.';
        path += name;
    } else {
        path += '[';
        appendQuoted(path, name);
        path += ']';
    }
}

std::string numberText(double n) {
    if (std::isnan(n)) return "0/0";
    if (std::isinf(n)) return n > 0 ? "math.huge" : "-math.huge";
    return dt::formatNumber(n);
}

void forgetRecipes() { recipeScanned = 0; }

std::string stringRecipe(std::string_view s) {
    if (recipeScanned > kRecipeBudget) return {};
    struct Scanned {
        size_t bytes = 0;
        ~Scanned() { recipeScanned += bytes; }
    } scanned;
    std::vector<std::string> parts;
    std::string literal;
    size_t size = 0;
    auto flush = [&] {
        if (literal.empty()) return;
        parts.push_back(quote(literal));
        size += parts.back().size();
        literal.clear();
    };
    std::array<size_t, kMaxPeriod + 1> from{};
    auto repeats = [&](size_t p, size_t i) {
        const size_t least = std::max(kMinRepeat, 4 * p) - p;
        if (i + p + least > s.size()) {
            from[p] = s.size();
            return false;
        }
        for (size_t k = least; k > 0; --k)
            if (s[i + k - 1] != s[i + k - 1 + p]) {
                from[p] = i + k;
                return false;
            }
        return true;
    };
    for (size_t i = 0; i < s.size();) {
        size_t period = 0, next = s.size();
        for (size_t p = 1; p <= kMaxPeriod && !period; ++p) {
            if (from[p] <= i && repeats(p, i)) period = p;
            else next = std::min(next, from[p]);
        }
        if (!period) {
            literal.append(s, i, next - i);
            scanned.bytes += next - i;
            i = next;
        } else {
            const size_t length = period + matching(s.data() + i, s.data() + i + period, s.size() - i - period);
            flush();
            std::string part = "string.rep(" + quote(s.substr(i, period)) + ", " + std::to_string(length / period) + ")";
            size += part.size();
            parts.push_back(std::move(part));
            literal = s.substr(i, length % period);
            scanned.bytes += length / 16;
            i += length;
        }
        if (size + literal.size() > kMaxRecipe) return {};
    }
    flush();
    if (size > kMaxRecipe) return {};
    if (parts.size() == 1) return parts[0];
    bool many = parts.size() > 8;
    std::string out = many ? "table.concat({" : "(";
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? many ? ", " : " .. " : "") + parts[i];
    return out + (many ? "})" : ")");
}

// by LeakD
bool alike(const Value& a, const Value& b) {
    if (a.type != b.type || a.id != b.id || a.whole != b.whole || a.length != b.length || a.levels != b.levels || a.width != b.width ||
        a.closure != b.closure || a.stringable != b.stringable || a.truncated != b.truncated ||
        std::memcmp(&a.number, &b.number, sizeof a.number) != 0 || a.text != b.text || a.str != b.str || a.recipe != b.recipe)
        return false;
    if (a.entries.held() == b.entries.held()) return true;
    const Entries::List &x = a.entries.list(), &y = b.entries.list();
    return std::equal(x.begin(), x.end(), y.begin(), y.end(),
        [](const auto& p, const auto& q) { return alike(p.first, q.first) && alike(p.second, q.second); });
}

}
