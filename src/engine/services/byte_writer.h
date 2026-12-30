// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

namespace rbx::services {

class ByteWriter {
public:
    ByteWriter& byte(int v) {
        bytes_ += char(v);
        return *this;
    }
    ByteWriter& integer(int32_t v) { return raw(v); }
    ByteWriter& number(float v) { return raw(v); }
    ByteWriter& text(const std::string& v) {
        bytes_ += v;
        bytes_ += '\0';
        return *this;
    }
    std::string take() { return std::move(bytes_); }

private:
    template <class T>
    ByteWriter& raw(T v) {
        char data[sizeof(T)];
        std::memcpy(data, &v, sizeof(T));
        bytes_.append(data, sizeof(T));
        return *this;
    }
    std::string bytes_;
};

}
