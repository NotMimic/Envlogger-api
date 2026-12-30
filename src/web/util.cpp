// LeakD Env Logger - by Prostone - leakd.fr
#include "web/util.h"

#include "core/json.h"
#include "core/text.h"

#include <charconv>
#include <cmath>
#include <random>

#include <windows.h>

namespace web {

std::string sanitizeUtf8(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size();) {
        uint32_t cp = 0;
        size_t n = rbx::text::utf8Sequence(bytes, i, cp);
        if (!n) {
            out += "\xEF\xBF\xBD";
            ++i;
        } else {
            out.append(bytes.substr(i, n));
            i += n;
        }
    }
    return out;
}

std::wstring widen(std::string_view utf8) {
    if (utf8.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring out(size > 0 ? size : 0, L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), size);
    return out;
}

std::string narrow(std::wstring_view wide) {
    if (wide.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? size : 0, '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// Discord: prostone_hel - leakd.fr
std::string randomHex(size_t bytes) {
    static constexpr char hex[] = "0123456789abcdef";
    std::random_device rd;
    std::string out;
    out.reserve(bytes * 2);
    unsigned pool = 0;
    for (size_t i = 0; i < bytes; ++i) {
        if (i % 4 == 0) pool = rd();
        unsigned char b = static_cast<unsigned char>(pool >> (8 * (i % 4)));
        out += hex[b >> 4];
        out += hex[b & 0xF];
    }
    return out;
}

int64_t fileTimeMs(const std::filesystem::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    uint64_t ticks = (uint64_t(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
    return int64_t(ticks / 10'000) - 11'644'473'600'000LL;
}

void Json::separate() {
    if (comma_) out_ += ',';
    comma_ = true;
}

Json& Json::open(char c) {
    separate();
    out_ += c;
    comma_ = false;
    return *this;
}

Json& Json::close(char c) {
    out_ += c;
    comma_ = true;
    return *this;
}

Json& Json::raw(std::string_view text) {
    separate();
    out_ += text;
    return *this;
}

// by LeakD - leakd.fr
Json& Json::key(std::string_view name) {
    separate();
    rbx::json::escapeString(out_, name);
    out_ += ':';
    comma_ = false;
    return *this;
}

Json& Json::value(std::string_view text) {
    separate();
    rbx::json::escapeString(out_, sanitizeUtf8(text));
    return *this;
}

Json& Json::value(double n) {
    if (!std::isfinite(n)) return null();
    char buf[64];
    auto [end, ec] = std::to_chars(buf, buf + sizeof buf, n, std::chars_format::fixed, 3);
    if (ec != std::errc()) return null();
    return raw(std::string_view(buf, size_t(end - buf)));
}

}
