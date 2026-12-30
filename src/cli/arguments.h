// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::cli {

inline std::vector<std::wstring> splitArguments(std::wstring_view line) {
    const auto blank = [](wchar_t c) { return c == L' ' || c == L'\t'; };
    const size_t end = line.size();
    std::vector<std::wstring> out;
    size_t at = 0;
    if (end && line[0] == L'"') {
        const size_t close = std::min(line.find(L'"', 1), end);
        out.emplace_back(line.substr(1, close - 1));
        at = std::min(close + 1, end);
    } else {
        while (at < end && line[at] > L' ')
            ++at;
        out.emplace_back(line.substr(0, at));
        at += at < end;
    }
    const auto skip = [&] {
        while (at < end && blank(line[at]))
            ++at;
    };
    skip();
    if (at >= end)
        return out;
    std::wstring now;
    int quotes = 0;
    size_t slashes = 0;
    while (at < end) {
        const wchar_t c = line[at];
        if (blank(c) && quotes == 0) {
            out.push_back(std::move(now));
            now.clear();
            slashes = 0;
            skip();
            if (at >= end)
                return out;
        } else if (c == L'"') {
            now.resize(now.size() - (slashes + 1) / 2);
            if (slashes % 2)
                now += L'"';
            else
                ++quotes;
            slashes = 0;
            for (++at; at < end && line[at] == L'"'; ++at)
                if (++quotes == 3) {
                    now += L'"';
                    quotes = 0;
                }
            if (quotes == 2)
                quotes = 0;
        } else {
            slashes = c == L'\\' ? slashes + 1 : 0;
            now += c;
            ++at;
        }
    }
    out.push_back(std::move(now));
    return out;
}

// made by Prostone - leakd.fr
}
