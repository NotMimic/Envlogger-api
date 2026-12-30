// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <cmath>
#include <optional>
#include <random>
#include <utility>

namespace rbx::dt {
namespace {

struct Generator {
    uint64_t state = 0;

    uint32_t next() {
        uint64_t old = state;
        state = old * 6364136223846793005ULL + (105 | 1);
        uint32_t shifted = uint32_t(((old >> 18u) ^ old) >> 27u);
        uint32_t rot = uint32_t(old >> 59u);
        return (shifted >> rot) | (shifted << ((0u - rot) & 31));
    }
    void seed(uint64_t value) {
        state = 0;
        next();
        state += value;
        next();
    }
    double nextUnit() {
        uint64_t low = next();
        uint64_t high = next();
        return std::ldexp(double(low | (high << 32)), -64);
    }
    int64_t nextRange(int64_t low, int64_t high) {
        const uint64_t count = uint64_t(high) - uint64_t(low) + 1;
        if (count - 1 < 0xfffffffeULL)
            return low + int64_t(count * next() >> 32);
        const uint64_t few = next(), many = next(), part = count & 0xffffffff, whole = count >> 32;
        return int64_t(uint64_t(low) + whole * many + (whole * few >> 32) + (part * many >> 32));
    }
};

uint64_t seedOf(double v) { return std::fabs(v) >= 9007199254740992.0 ? 0 : uint64_t(toInt64(v)); }

Generator& self(lua_State* L) { return checkUD<Generator>(L, 1, kTagRandom, "Random"); }

int nextNumber(lua_State* L) {
    Generator& g = self(L);
    const int top = lua_gettop(L);
    if (top < 2)
        return lua_pushnumber(L, g.nextUnit()), 1;
    if (top == 2)
        luaL_error(L, "Random:NextNumber requires 0 or 2 arguments");
    double low = luaL_checknumber(L, 2);
    double high = luaL_checknumber(L, 3);
    if (high < low)
        std::swap(low, high);
    const double u = g.nextUnit();
    lua_pushnumber(L, low == high ? low : u * high + (1 - u) * low);
    return 1;
}

// LeakD Env Logger
int nextInteger(lua_State* L) {
    Generator& g = self(L);
    int64_t low = toInt64(luaL_checknumber(L, 2));
    int64_t high = toInt64(luaL_checknumber(L, 3));
    if (high < low)
        std::swap(low, high);
    lua_pushnumber(L, double(g.nextRange(low, high)));
    return 1;
}

int nextUnitVector(lua_State* L) {
    Generator& g = self(L);
    float angle = 6.2831853f * (float(g.next()) / 4294967296.0f);
    float z = 2.0f * (float(g.next()) / 4294967296.0f) - 1.0f;
    float r = std::sqrt(1.0f - z * z);
    lua_pushvector(L, r * std::cos(angle), r * std::sin(angle), z);
    return 1;
}

int shuffle(lua_State* L) {
    Generator& g = self(L);
    luaL_checktype(L, 2, LUA_TTABLE);
    if (lua_getreadonly(L, 2))
        rawError(L, "attempt to modify a readonly table");
    int n = lua_objlen(L, 2);
    for (int i = 1; i <= n; ++i) {
        if (lua_rawgeti(L, 2, i) == LUA_TNIL)
            rawError(L, "Attempted to shuffle table containing nil values. This is not allowed because the table length "
                        "may change.");
        lua_pop(L, 1);
    }
    for (int i = n; i > 1; --i) {
        int j = int(g.nextRange(1, i));
        lua_rawgeti(L, 2, i);
        lua_rawgeti(L, 2, j);
        lua_rawseti(L, 2, i);
        lua_rawseti(L, 2, j);
    }
    return 0;
}

int clone(lua_State* L) {
    Generator copy = self(L);
    pushUD(L, kTagRandom, copy);
    return 1;
}

// by LeakD
thread_local std::optional<std::mt19937_64> gEntropy;

int create(lua_State* L) {
    Generator g;
    if (lua_isnoneornil(L, 1)) {
        g.seed(entropy());
    } else {
        g.seed(seedOf(luaL_checknumber(L, 1)));
    }
    pushUD(L, kTagRandom, g);
    return 1;
}

int eq(lua_State* L) {
    const Generator* a = testUD<Generator>(L, 1, kTagRandom);
    const Generator* b = testUD<Generator>(L, 2, kTagRandom);
    lua_pushboolean(L, a && b && a->state == b->state);
    return 1;
}

int toStringMeta(lua_State* L) { return lua_pushliteral(L, "Random"), 1; }

const Member kMethods[] = {{"NextNumber", nextNumber}, {"NextInteger", nextInteger}, {"NextUnitVector", nextUnitVector},
    {"Shuffle", shuffle}, {"Clone", clone}};

}

void seedEntropy(uint64_t seed) {
    if (seed)
        gEntropy.emplace(seed);
    else
        gEntropy.reset();
}

uint64_t entropy() {
    if (!gEntropy) {
        std::random_device device;
        gEntropy.emplace(uint64_t(device()) << 32 | device());
    }
    return (*gEntropy)();
}

void openRandom(lua_State* L, int env) {
    static const TypeDef def{.tag = kTagRandom, .name = "Random", .methods = kMethods, .eq = eq, .tostring = toStringMeta};
    registerType(L, def);
    static const Member functions[] = {{"new", create}};
    beginLib(L, functions);
    endLib(L, env, "Random");
}

// Discord: prostone_hel - leakd.fr
bool copyRandom(lua_State* L, int idx) {
    const Generator* from = testUD<Generator>(L, idx, kTagRandom);
    if (from)
        pushUD(L, kTagRandom, Generator(*from));
    return from;
}

}
