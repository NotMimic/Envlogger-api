// LeakD Env Logger - by Prostone - leakd.fr
#include "core/secrets.h"
#include "recon/ir.h"

#include <algorithm>
#include <set>
#include <string_view>

namespace rbx::recon {
namespace {

size_t longEnd(const std::string& s, size_t at, size_t& level) {
    size_t i = at + 1;
    while (i < s.size() && s[i] == '=')
        ++i;
    if (i >= s.size() || s[i] != '[')
        return std::string::npos;
    level = i - at - 1;
    const size_t end = s.find("]" + std::string(level, '=') + "]", i + 1);
    return end == std::string::npos ? s.size() : end + level + 2;
}

std::string concatenation(std::string_view inside, const std::string& open, const std::string& close, bool operand, std::set<std::string>& read) {
    std::vector<std::string> parts;
    std::string piece;
    auto flush = [&] {
        if (piece.empty())
            return;
        const bool eaten = open[0] == '[' && !parts.empty() && piece[0] == '\n';
        parts.push_back(open + (eaten ? "\n" : "") + piece + close);
        piece.clear();
    };
    for (size_t at = 0; at < inside.size();) {
        const secrets::Form* found = nullptr;
        if (inside[at] == '<')
            for (const secrets::Form& f : secrets::forms())
                if (!f.expression.empty() && inside.substr(at).starts_with(f.shown))
                    found = &f;
        if (!found) {
            piece += inside[at++];
            continue;
        }
        flush();
        parts.push_back(found->expression);
        if (!found->global.empty())
            read.insert(found->global);
        at += found->shown.size();
    }
    flush();
    std::string out;
    for (const std::string& part : parts)
        out += (out.empty() ? "" : " .. ") + part;
    return parts.size() > 1 && operand ? "(" + out + ")" : out;
}

// by LeakD
}

std::string readSecrets(std::string s) {
    if (secrets::forms().empty() ||
        std::none_of(secrets::forms().begin(), secrets::forms().end(), [&](const secrets::Form& f) { return !f.expression.empty() && s.find(f.shown) != std::string::npos; }))
        return s;
    std::set<std::string> read;
    std::string out;
    size_t level = 0;
    char before = 0;
    auto place = [&](size_t from, size_t to, size_t quotes) {
        std::string_view whole = std::string_view(s).substr(from, to - from);
        size_t next = s.find_first_not_of(" \n", to);
        const bool operand = before == '#' || before == '^' || (next != std::string::npos && (s[next] == ':' || s[next] == '^'));
        const std::string_view inside = whole.size() >= 2 * quotes ? whole.substr(quotes, whole.size() - 2 * quotes) : std::string_view();
        std::string made = inside.find('<') == std::string_view::npos
                               ? std::string(whole)
                               : concatenation(inside, std::string(whole.substr(0, quotes)), std::string(whole.substr(whole.size() - quotes)), operand, read);
        out += made;
        before = '"';
        return to;
    };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
            size_t end = i + 2 < s.size() && s[i + 2] == '[' ? longEnd(s, i + 2, level) : std::string::npos;
            if (end == std::string::npos)
                end = std::min(s.find('\n', i), s.size());
            out.append(s, i, end - i);
            i = end;
        } else if (c == '"' || c == '\'' || c == '`') {
            size_t end = i + 1;
            while (end < s.size() && s[end] != c)
                end += s[end] == '\\' ? 2 : 1;
            end = std::min(end + 1, s.size());
            if (c == '`') {
                out.append(s, i, end - i);
                i = end;
                before = c;
            } else {
                i = place(i, end, 1);
            }
        } else if (size_t end = c == '[' ? longEnd(s, i, level) : std::string::npos; end != std::string::npos) {
            i = place(i, end, level + 2);
        } else {
            if (c != ' ' && c != '\n' && c != '\t')
                before = c;
            out += c;
            ++i;
        }
    }
    if (read.empty())
        return out;
    std::string names;
    for (const std::string& name : read)
        names += (names.empty() ? "" : ", ") + name;
    return "-- set first: " + names + "\n" + out;
}

// Discord: prostone_hel - leakd.fr
}
