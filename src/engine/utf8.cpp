// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/internal.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rbx {
namespace {

constexpr size_t kMaxText = 4u << 20;

size_t decode(const char* s, size_t n, size_t i, uint32_t& cp) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    int extra = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
    cp = 0xFFFD;
    if (extra < 0 || i + size_t(extra) >= n)
        return 1;
    uint32_t value = extra == 0 ? c : c & (0x3F >> extra);
    for (int k = 1; k <= extra; ++k) {
        unsigned char next = static_cast<unsigned char>(s[i + k]);
        if ((next & 0xC0) != 0x80)
            return 1;
        value = (value << 6) | (next & 0x3F);
    }
    static constexpr uint32_t minimum[] = {0, 0x80, 0x800, 0x10000};
    if (value < minimum[extra] || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
        return 1;
    cp = value;
    return size_t(extra) + 1;
}

void encode(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

// leakd.fr
#ifdef _WIN32
std::wstring toWide(uint32_t cp) {
    std::wstring w;
    if (cp < 0x10000) {
        w += wchar_t(cp);
    } else {
        cp -= 0x10000;
        w += wchar_t(0xD800 + (cp >> 10));
        w += wchar_t(0xDC00 + (cp & 0x3FF));
    }
    return w;
}

#endif

struct Pair { uint32_t first, second, joined; };
constexpr Pair kPairs[] = {
#include "engine/utf8_pairs.inc"
};

uint32_t composePair(uint32_t a, uint32_t b) {
    if (b < 0x300)
        return 0;
    if (a >= 0x1100 && a < 0x1113 && b >= 0x1161 && b < 0x1176)
        return 0xAC00 + ((a - 0x1100) * 21 + (b - 0x1161)) * 28;
    if (a >= 0xAC00 && a < 0xD7A4 && (a - 0xAC00) % 28 == 0 && b > 0x11A7 && b < 0x11C3)
        return a + (b - 0x11A7);
    const Pair* at = std::lower_bound(std::begin(kPairs), std::end(kPairs), std::pair(a, b),
        [](const Pair& p, const std::pair<uint32_t, uint32_t>& key) { return std::pair(p.first, p.second) < key; });
    return at != std::end(kPairs) && at->first == a && at->second == b ? at->joined : 0;
}

void checkText(lua_State* L, const char* s, size_t n) {
    if (n > kMaxText)
        luaL_error(L, "string too long");
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        size_t len = decode(s, n, i, cp);
        if (len == 1 && static_cast<unsigned char>(s[i]) >= 0x80)
            luaL_error(L, "String contains invalid UTF-8");
        i += len;
    }
}

int nfcNormalize(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    checkText(L, s, n);
    std::vector<uint32_t> out;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        i += decode(s, n, i, cp);
        if (!out.empty()) {
            if (uint32_t composed = composePair(out.back(), cp)) {
                out.back() = composed;
                continue;
            }
        }
        out.push_back(cp);
    }
    std::string result;
    for (uint32_t cp : out)
        encode(result, cp);
    lua_pushlstring(L, result.data(), result.size());
    return 1;
}

// by Prostone
struct Parts { uint32_t whole, first, second; };
constexpr Parts kParts[] = {
#include "engine/utf8_parts.inc"
};

void comeApart(std::string& out, uint32_t cp) {
    if (cp >= 0xAC00 && cp < 0xD7A4) {
        const uint32_t at = cp - 0xAC00;
        encode(out, 0x1100 + at / 588);
        encode(out, 0x1161 + at % 588 / 28);
        if (at % 28)
            encode(out, 0x11A7 + at % 28);
        return;
    }
    const Parts* at = cp < 0xC0 ? std::end(kParts)
                                : std::lower_bound(std::begin(kParts), std::end(kParts), cp, [](const Parts& p, uint32_t whole) { return p.whole < whole; });
    if (at == std::end(kParts) || at->whole != cp)
        return encode(out, cp);
    comeApart(out, at->first);
    comeApart(out, at->second);
}

int nfdNormalize(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    checkText(L, s, n);
    std::string result;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        i += decode(s, n, i, cp);
        comeApart(result, cp);
    }
    lua_pushlstring(L, result.data(), result.size());
    return 1;
}

std::vector<std::pair<int, int>> clusters(const char* s, size_t n) {
    std::vector<size_t> starts;
    std::vector<int> units;
    std::wstring wide;
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        size_t len = decode(s, n, i, cp);
        starts.push_back(i);
        units.push_back(int(wide.size()));
#ifdef _WIN32
        wide += toWide(cp);
#else
        wide += wchar_t(cp);
#endif
        i += len;
    }
    std::vector<size_t> breaks;
#ifdef _WIN32
    using Open = void* (*)(int, const char*, const wchar_t*, int32_t, int*);
    using Next = int32_t (*)(void*);
    using Close = void (*)(void*);
    static HMODULE icu = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static Open open = icu ? reinterpret_cast<Open>(GetProcAddress(icu, "ubrk_open")) : nullptr;
    static Next first = icu ? reinterpret_cast<Next>(GetProcAddress(icu, "ubrk_first")) : nullptr;
    static Next next = icu ? reinterpret_cast<Next>(GetProcAddress(icu, "ubrk_next")) : nullptr;
    static Close close = icu ? reinterpret_cast<Close>(GetProcAddress(icu, "ubrk_close")) : nullptr;
    if (open && first && next && close) {
        int status = 0;
        void* iterator = open(0 , "", wide.data(), int32_t(wide.size()), &status);
        if (iterator && status <= 0) {
            size_t at = 0;
            for (int32_t b = first(iterator); b >= 0 && b < int32_t(wide.size()); b = next(iterator)) {
                while (at < units.size() && units[at] < b)
                    ++at;
                breaks.push_back(at);
            }
        }
        if (iterator)
            close(iterator);
    }
#endif
    if (breaks.empty())
        for (size_t k = 0; k < starts.size(); ++k)
            breaks.push_back(k);
    std::vector<std::pair<int, int>> out;
    for (size_t k = 0; k < breaks.size(); ++k) {
        size_t begin = starts[breaks[k]];
        size_t end = k + 1 < breaks.size() ? starts[breaks[k + 1]] : n;
        out.emplace_back(int(begin) + 1, int(end));
    }
    return out;
}

// made by Prostone - leakd.fr
int graphemeStep(lua_State* L) {
    size_t size = 0;
    const int* data = static_cast<const int*>(lua_tobuffer(L, lua_upvalueindex(1), &size));
    int index = int(lua_tointeger(L, lua_upvalueindex(2)));
    if (!data || size_t(index) * 2 * sizeof(int) >= size)
        return 0;
    lua_pushinteger(L, index + 1);
    lua_replace(L, lua_upvalueindex(2));
    lua_pushinteger(L, data[index * 2]);
    lua_pushinteger(L, data[index * 2 + 1]);
    return 2;
}

int graphemes(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    int i = luaL_optinteger(L, 2, 1);
    int j = luaL_optinteger(L, 3, -1);
    if (n > kMaxText)
        luaL_error(L, "string too long");
    if (i < 0)
        i = std::max(int(n) + i + 1, 1);
    if (j < 0)
        j = int(n) + j + 1;
    std::vector<int> kept;
    for (auto [first, last] : clusters(s, n))
        if (last >= i && first <= j) {
            kept.push_back(first);
            kept.push_back(last);
        }
    void* memory = lua_newbuffer(L, kept.size() * sizeof(int));
    std::copy(kept.begin(), kept.end(), static_cast<int*>(memory));
    lua_pushinteger(L, 0);
    lua_pushcclosure(L, graphemeStep, "graphemes_iterator", 2);
    return 1;
}

}

void openRobloxUtf8(lua_State* L) {
    lua_getglobal(L, "utf8");
    lua_setreadonly(L, -1, false);
    lua_pushcfunction(L, graphemes, "graphemes");
    lua_setfield(L, -2, "graphemes");
    lua_pushcfunction(L, nfcNormalize, "nfcnormalize");
    lua_setfield(L, -2, "nfcnormalize");
    lua_pushcfunction(L, nfdNormalize, "nfdnormalize");
    lua_setfield(L, -2, "nfdnormalize");
    lua_pop(L, 1);
}

// LeakD Env Logger
}
