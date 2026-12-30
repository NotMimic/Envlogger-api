// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#ifdef _WIN32
#include <filesystem>
#include <wchar.h>
#endif
#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#endif

namespace rbx::text {

inline size_t utf8Sequence(std::string_view s, size_t i, uint32_t& cp) {
    auto byte = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    unsigned char lead = byte(i);
    if (lead < 0x80) {
        cp = lead;
        return 1;
    }
    size_t n = lead >= 0xC2 && lead <= 0xDF ? 2 : lead >= 0xE0 && lead <= 0xEF ? 3 : lead >= 0xF0 && lead <= 0xF4 ? 4 : 0;
    if (!n || s.size() - i < n) return 0;
    cp = lead & (0x7F >> n);
    for (size_t k = 1; k < n; ++k) {
        if ((byte(i + k) & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (byte(i + k) & 0x3F);
    }
    if ((n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    return n;
}

inline size_t plainRun(std::string_view s, size_t i) {
    size_t n = i;
#if defined(_M_X64) || defined(__x86_64__)
    for (; n + 16 <= s.size(); n += 16) {
        const __m128i bytes = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s.data() + n));
        const __m128i other = _mm_or_si128(_mm_or_si128(_mm_cmplt_epi8(bytes, _mm_set1_epi8(0x20)), _mm_cmpeq_epi8(bytes, _mm_set1_epi8(0x7F))),
            _mm_or_si128(_mm_cmpeq_epi8(bytes, _mm_set1_epi8('"')), _mm_cmpeq_epi8(bytes, _mm_set1_epi8('\\'))));
        if (const unsigned found = unsigned(_mm_movemask_epi8(other))) return n - i + size_t(std::countr_zero(found));
    }
#endif
    while (n < s.size() && s[n] >= 0x20 && s[n] < 0x7F && s[n] != '"' && s[n] != '\\') ++n;
    return n - i;
}

// Discord: prostone_hel - leakd.fr
inline bool validUtf8(std::string_view s) {
    uint32_t cp = 0;
    for (size_t i = 0; i < s.size();) {
        if (size_t run = plainRun(s, i)) {
            i += run;
            continue;
        }
        size_t n = utf8Sequence(s, i, cp);
        if (!n) return false;
        i += n;
    }
    return true;
}

inline std::string_view prefix(std::string_view s, size_t max) {
    if (s.size() <= max) return s;
    size_t n = max;
    while (n > 0 && max - n < 3 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

inline std::FILE* openFile(const std::string& path, const char* mode) {
    if (path.empty() || path.find('\0') != std::string::npos) {
        errno = EINVAL;
        return nullptr;
    }
#ifdef _WIN32
    if (validUtf8(path)) {
        std::wstring wide = std::filesystem::path(std::u8string(path.begin(), path.end())).wstring();
        std::wstring wideMode(mode, mode + std::char_traits<char>::length(mode));
        return _wfopen(wide.c_str(), wideMode.c_str());
    }
#endif
    return std::fopen(path.c_str(), mode);
}

}
