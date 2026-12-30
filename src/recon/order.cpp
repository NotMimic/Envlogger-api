// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include "lua.h"
#include "luacode.h"

#include <algorithm>
#include <cstdlib>
#include <numeric>
#include <random>

namespace rbx::recon {
namespace {

using log::Value;

constexpr size_t kMaxKeys = 64;
constexpr int kMaxTries = 1500;

std::string literal(const Value& v) {
    switch (v.type) {
    case Value::Type::String: return quote(v.str);
    case Value::Type::Number: return numberText(v.number);
    case Value::Type::Table: return "{}";
    case Value::Type::Boolean: return v.number != 0 ? "true" : "false";
    default: return "(...)";
    }
}

std::string keyText(const Value& k) {
    return k.type == Value::Type::String ? "s" + k.str : "n" + numberText(k.number);
}

std::vector<std::string> iterate(lua_State* L, const std::string& source) {
    std::vector<std::string> keys;
    size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), nullptr, &size);
    int status = bytecode ? luau_load(L, "=order", bytecode, size, 0) : 1;
    std::free(bytecode);
    if (status == 0) {
        lua_pushboolean(L, true);
        if (lua_pcall(L, 1, 1, 0) == 0 && lua_istable(L, -1)) {
            for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0;) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    size_t len = 0;
                    const char* s = lua_tolstring(L, -2, &len);
                    keys.push_back("s" + std::string(s, len));
                } else {
                    keys.push_back("n" + numberText(lua_tonumber(L, -2)));
                }
                lua_pop(L, 2);
            }
        }
    }
    lua_settop(L, 0);
    return keys;
}

// Discord: prostone_hel - leakd.fr
void* allocate(void*, void* p, size_t, size_t size) {
    if (size)
        return std::realloc(p, size);
    std::free(p);
    return nullptr;
}

}

std::optional<std::vector<size_t>> listingOrder(const std::vector<std::pair<Value, Value>>& entries) {
    std::vector<size_t> items, keyed;
    std::vector<std::string> recorded;
    double next = 1;
    for (size_t i = 0; i < entries.size(); ++i) {
        const Value& k = entries[i].first;
        if (k.type == Value::Type::Number && k.number == next) {
            next += 1;
            items.push_back(i);
        } else if ((k.type == Value::Type::String && !k.truncated) || (k.type == Value::Type::Number && k.number == k.number)) {
            keyed.push_back(i);
        } else {
            return std::nullopt;
        }
        recorded.push_back(keyText(k));
    }
    if (entries.size() > kMaxKeys)
        return std::nullopt;

    lua_State* L = lua_newstate(allocate, nullptr);
    if (!L)
        return std::nullopt;
    std::mt19937 shuffle(1);
    std::vector<size_t> order = keyed;
    std::optional<std::vector<size_t>> found;
    for (int tried = 0; tried < kMaxTries && !found; ++tried) {
        std::string source = "return {";
        for (size_t i : items)
            source += literal(entries[i].second) + ",";
        for (size_t i : order) {
            const Value& k = entries[i].first;
            source += (k.type == Value::Type::String && isIdentifier(k.str)
                              ? k.str
                              : "[" + (k.type == Value::Type::String ? quote(k.str) : numberText(k.number)) + "]") +
                      "=" + literal(entries[i].second) + ",";
        }
        source += "}";
        if (iterate(L, source) == recorded) {
            found = items;
            found->insert(found->end(), order.begin(), order.end());
        } else if (tried == 0) {
            std::reverse(order.begin(), order.end());
        } else {
            std::shuffle(order.begin(), order.end(), shuffle);
        }
    }
    lua_close(L);
    return found;
}

// by LeakD - leakd.fr
}
