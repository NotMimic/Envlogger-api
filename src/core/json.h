// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::json {

struct Value;
using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>;

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::string string;
    Array array;
    Object object;

    bool isNull() const { return type == Type::Null; }
    const Value* find(std::string_view key) const;
    std::string getString(std::string_view key, std::string def = {}) const;
    double getNumber(std::string_view key, double def = 0) const;
    long long getInt(std::string_view key, long long def = 0) const;
    bool getBool(std::string_view key, bool def = false) const;
};

std::optional<Value> parse(std::string_view text, std::string* error = nullptr, int maxDepth = 512);

void escapeString(std::string& out, std::string_view s);
std::string stringify(const Value& v);

}
