// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace web {

std::string sanitizeUtf8(std::string_view bytes);

std::wstring widen(std::string_view utf8);
std::string narrow(std::wstring_view wide);

std::string randomHex(size_t bytes);

int64_t fileTimeMs(const std::filesystem::path& path);

class Json {
public:
    Json& beginObject() { return open('{'); }
    Json& endObject() { return close('}'); }
    Json& beginArray() { return open('['); }
    Json& endArray() { return close(']'); }
    Json& key(std::string_view name);
    Json& value(std::string_view text);
    Json& value(const char* text) { return value(std::string_view(text)); }
    Json& value(const std::string& text) { return value(std::string_view(text)); }
    Json& value(bool b) { return raw(b ? "true" : "false"); }
    Json& value(int n) { return raw(std::to_string(n)); }
    Json& value(long n) { return raw(std::to_string(n)); }
    Json& value(long long n) { return raw(std::to_string(n)); }
    Json& value(unsigned n) { return raw(std::to_string(n)); }
    Json& value(unsigned long n) { return raw(std::to_string(n)); }
    Json& value(unsigned long long n) { return raw(std::to_string(n)); }
    Json& value(double n);
    Json& null() { return raw("null"); }
    template <class T>
    Json& field(std::string_view name, const T& v) {
        key(name);
        return value(v);
    }
    const std::string& str() const { return out_; }
    std::string take() { return std::move(out_); }

private:
    Json& open(char c);
    Json& close(char c);
    Json& raw(std::string_view text);
    void separate();
    std::string out_;
    bool comma_ = false;
};

// by LeakD - leakd.fr
}
