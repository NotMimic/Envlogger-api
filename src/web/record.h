// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <charconv>
#include <cstdint>
#include <string_view>

namespace web {

inline size_t valueEnd(std::string_view json, size_t at) {
    int depth = 0;
    for (size_t i = at; i < json.size(); ++i) {
        const char c = json[i];
        if (c == '"') {
            for (++i; i < json.size() && json[i] != '"'; ++i)
                if (json[i] == '\\') ++i;
            if (i >= json.size()) return std::string_view::npos;
            if (!depth) return i + 1;
        } else if (c == '{' || c == '[') {
            ++depth;
        } else if (c == '}' || c == ']') {
            if (!depth) return i;
            if (!--depth) return i + 1;
        } else if (c == ',' && !depth) {
            return i;
        }
    }
    return depth ? std::string_view::npos : json.size();
}

template <class F>
void members(std::string_view object, F&& member) {
    if (object.size() < 2 || object.front() != '{') return;
    for (size_t at = 1; at < object.size() && object[at] == '"';) {
        const size_t name = object.find('"', at + 1);
        if (name == std::string_view::npos || name + 1 >= object.size() || object[name + 1] != ':') return;
        const size_t end = valueEnd(object, name + 2);
        if (end == std::string_view::npos) return;
        member(object.substr(at + 1, name - at - 1), object.substr(name + 2, end - name - 2));
        if (end >= object.size() || object[end] != ',') return;
        at = end + 1;
    }
}

inline std::string_view firstElement(std::string_view array) {
    if (array.size() < 3 || array.front() != '[') return {};
    const size_t end = valueEnd(array, 1);
    return end == std::string_view::npos ? std::string_view() : array.substr(1, end - 1);
}

// leakd.fr
inline uint64_t wholeNumber(std::string_view text) {
    uint64_t out = 0;
    std::from_chars(text.data(), text.data() + text.size(), out);
    return out;
}

}
