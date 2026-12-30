// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/model/document.h"

#include <bit>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>

namespace rbx::model::detail {

struct Malformed : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Budget {
public:
    explicit Budget(size_t bytes) : left_(bytes) {}
    void take(size_t bytes) {
        if (bytes > left_)
            throw Malformed("the contents are too large");
        left_ -= bytes;
    }
    size_t left() const { return left_; }
    void restore(size_t left) { left_ = left; }

private:
    size_t left_;
};

class Input {
public:
    explicit Input(std::string_view data) : data_(data) {}
    size_t left() const { return data_.size() - at_; }
    std::string_view take(size_t count) {
        if (count > left())
            throw Malformed("unexpected end of data");
        std::string_view out = data_.substr(at_, count);
        at_ += count;
        return out;
    }
    std::string_view take(size_t count, size_t size) {
        if (count > left() / size)
            throw Malformed("unexpected end of data");
        return take(count * size);
    }
    template <class T>
    T number() {
        static_assert(std::endian::native == std::endian::little);
        T out;
        std::memcpy(&out, take(sizeof(T)).data(), sizeof(T));
        return out;
    }
    uint8_t byte() { return number<uint8_t>(); }
    uint32_t u32() { return number<uint32_t>(); }
    float f32() { return number<float>(); }
    std::string_view string() { return take(u32()); }

// by Prostone
private:
    std::string_view data_;
    size_t at_ = 0;
};

template <class T>
void put(std::string& out, T value) {
    char bytes[sizeof(T)];
    std::memcpy(bytes, &value, sizeof(T));
    out.append(bytes, sizeof(T));
}
inline void putString(std::string& out, std::string_view text) {
    put(out, uint32_t(text.size()));
    out += text;
}

size_t heapOf(const Variant& value);
void add(Document& document, Budget& budget, size_t item, uint32_t name, Value value);
void checkTree(const Document& document);

}
namespace rbx::model {
bool writeAnyValue(const Variant& value, std::string& out);
Variant readAnyValue(detail::Input& in, uint8_t kind);
}
namespace rbx::model::detail {

std::string base64(std::string_view data);
bool fromBase64(std::string_view text, std::string& out);

std::string unpack(std::string_view body, size_t size, Budget& budget);
std::string pack(std::string_view data);

}
