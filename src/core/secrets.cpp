// LeakD Env Logger - by Prostone - leakd.fr
#include "core/secrets.h"

#include "core/config.h"
#include "core/json.h"
#include "core/log.h"

#include <algorithm>
#include <string_view>

namespace rbx::secrets {
namespace {

using log::Value;

bool alphanumeric(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string hex(std::string_view s, const char* digits) {
    std::string out;
    for (unsigned char c : s) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::string urlEncoded(std::string_view s, std::string_view kept, const char* digits) {
    std::string out;
    for (char c : s) {
        if (alphanumeric(c) || kept.find(c) != std::string_view::npos)
            out += c;
        else
            out += "%" + hex(std::string_view(&c, 1), digits);
    }
    return out;
}

std::string base64(std::string_view s) {
    static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    unsigned bits = 0, held = 0;
    for (unsigned char c : s) {
        bits = bits << 8 | c;
        for (held += 8; held >= 6; held -= 6)
            out += kDigits[bits >> (held - 6) & 63];
        bits &= 0xFF;
    }
    if (held)
        out += kDigits[bits << (6 - held) & 63];
    return out;
}

// Discord: prostone_hel - leakd.fr
void add(std::string bytes, const std::string& shown, const std::string& expression, const std::string& global) {
    std::vector<Form>& list = forms();
    if (bytes.size() >= kShortest && std::none_of(list.begin(), list.end(), [&](const Form& f) { return f.bytes == bytes; }))
        list.push_back({std::move(bytes), shown, expression, global});
}

void addText(const std::string& text, std::string name, const std::string& global) {
    if (text.size() < kShortest)
        return;
    for (char& c : name)
        if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E || c == '"' || c == '\\' || c == '<' || c == '>')
            c = '_';
    static constexpr char kUpper[] = "0123456789ABCDEF", kLower[] = "0123456789abcdef";
    add(text, "<" + name + ">", global, global);
    const std::string encoded = "<" + name + ", url-encoded>";
    const std::string encode = global.empty() ? std::string() : "game:GetService(\"HttpService\"):UrlEncode(" + global + ")";
    for (const char* digits : {kUpper, kLower})
        for (std::string_view kept : {"", "-_.~"})
            add(urlEncoded(text, kept, digits), encoded, encode, global);
    add(base64(text), "<" + name + ", base64>", "", global);
    for (const char* digits : {kUpper, kLower})
        add(hex(text, digits), "<" + name + ", hexadecimal>", "", global);
    std::string escaped;
    for (char c : text)
        escaped += (c == '"' || c == '\\' ? "\\" : "") + std::string(1, c);
    add(escaped, "<" + name + ">", "", global);
}

void addGlobal(const json::Value& value, const std::string& name, int depth) {
    using Type = json::Value::Type;
    if (depth > 32)
        return;
    if (value.type == Type::String)
        addText(value.string, name, name);
    for (size_t i = 0; i < value.array.size(); ++i)
        addGlobal(value.array[i], name + "[" + std::to_string(i + 1) + "]", depth + 1);
    for (const auto& [key, item] : value.object) {
        const bool plain = !key.empty() && !(key[0] >= '0' && key[0] <= '9') &&
                           std::all_of(key.begin(), key.end(), [](char c) { return alphanumeric(c) || c == '_'; });
        std::string path = name + (plain ? "." : "[");
        if (plain)
            path += key;
        else
            json::escapeString(path, key);
        addGlobal(item, plain ? path : path + "]", depth + 1);
    }
}

// by LeakD - leakd.fr
template <class From, class To>
bool replaceAll(std::string& text, From from, To to) {
    const std::vector<Form>& list = forms();
    std::vector<size_t> next(list.size(), 0);
    std::string out;
    size_t at = 0;
    for (;;) {
        size_t best = std::string::npos, which = 0;
        for (size_t i = 0; i < list.size(); ++i) {
            if (next[i] != std::string::npos && (next[i] < at || at == 0))
                next[i] = text.find(from(list[i]), at);
            if (next[i] < best) {
                best = next[i];
                which = i;
            }
        }
        if (best == std::string::npos)
            break;
        out.append(text, at, best - at);
        out += to(list[which]);
        at = best + from(list[which]).size();
        if (at >= text.size())
            break;
    }
    if (!at)
        return false;
    out.append(text, at, std::string::npos);
    text = std::move(out);
    return true;
}

bool change(std::string& text) {
    return !text.empty() && replaceAll(text, [](const Form& f) -> const std::string& { return f.bytes; }, [](const Form& f) -> const std::string& { return f.shown; });
}

void hideIn(Value& v) {
    if (change(v.str) && !v.truncated)
        v.length = v.str.size();
    if (v.truncated)
        for (const Form& f : forms()) {
            size_t n = std::min(f.bytes.size() - 1, v.str.size());
            while (n >= 4 && !v.str.ends_with(std::string_view(f.bytes).substr(0, n)))
                --n;
            if (n >= 4) {
                v.str.replace(v.str.size() - n, n, f.shown);
                break;
            }
        }
    if (change(v.text) && v.type == Value::Type::Number) {
        v.type = Value::Type::String;
        v.str = std::move(v.text);
        v.text.clear();
        v.length = v.str.size();
        v.number = 0;
    }
    change(v.recipe);
    if (v.entries.held() && v.entries.held()->settled)
        return;
    for (auto& [key, item] : v.entries) {
        hideIn(key);
        hideIn(item);
    }
}

// leakd.fr
}

void take(const Config& config) {
    std::vector<Form>& list = forms();
    list.clear();
    for (const auto& [name, value] : config.globals)
        addGlobal(value, name, 0);
    for (const auto& [box, text] : config.typed)
        addText(text, box.empty() ? "typed" : "typed in " + box, "");
    std::stable_sort(list.begin(), list.end(), [](const Form& a, const Form& b) { return a.bytes.size() > b.bytes.size(); });
}

void hide(std::string& text) { change(text); }

void hide(log::Event& e) {
    if (forms().empty())
        return;
    change(e.target);
    change(e.member);
    change(e.message);
    hideIn(e.receiver);
    for (std::vector<Value>* list : {&e.args, &e.results})
        for (Value& v : *list)
            hideIn(v);
}

void hide(log::Value& v) {
    if (!forms().empty())
        hideIn(v);
}

void reveal(std::string& text) {
    if (!text.empty())
        replaceAll(text, [](const Form& f) -> const std::string& { return f.shown; }, [](const Form& f) -> const std::string& { return f.bytes; });
}

}
