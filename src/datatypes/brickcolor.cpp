// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rbx::dt {
namespace {

struct Entry {
    uint16_t number;
    const char* name;
    uint8_t r, g, b;
};
#include "datatypes/brickcolor_data.inc"

constexpr uint16_t kDefault = 194;

const Entry* find(int number) {
    for (const Entry& e : kColors)
        if (e.number == number)
            return &e;
    return nullptr;
}
const Entry& entry(int number) {
    const Entry* e = find(number);
    return e ? *e : *find(kDefault);
}
int byName(std::string_view name) {
    constexpr uint16_t kOtherDeepOrange = 1017;
    int found = kDefault;
    for (const Entry& e : kColors)
        if (name == e.name && e.number != kOtherDeepOrange)
            found = e.number;
    return found;
}
float channel(uint8_t byte) { return float(byte) * (1.0f / 255.0f); }

int nearest(float r, float g, float b) {
    int best = kDefault;
    float distance = INFINITY;
    for (const Entry& e : kColors) {
        const float d = std::fabs(r - channel(e.r)) + std::fabs(g - channel(e.g)) + std::fabs(b - channel(e.b));
        if (d < distance) {
            distance = d;
            best = e.number;
        }
    }
    return best;
}

// made by Prostone - leakd.fr
int ret(lua_State* L, int number) {
    pushUD(L, kTagBrickColor, BrickColor{uint16_t(number)});
    return 1;
}
const Entry& self(lua_State* L) { return entry(checkUD<BrickColor>(L, 1, kTagBrickColor, "BrickColor").number); }

int getNumber(lua_State* L) { return lua_pushinteger(L, self(L).number), 1; }
int getName(lua_State* L) { return lua_pushstring(L, self(L).name), 1; }
int getR(lua_State* L) { return lua_pushnumber(L, channel(self(L).r)), 1; }
int getG(lua_State* L) { return lua_pushnumber(L, channel(self(L).g)), 1; }
int getB(lua_State* L) { return lua_pushnumber(L, channel(self(L).b)), 1; }
int getColor(lua_State* L) {
    pushUD(L, kTagColor3, brickColorColor(uint16_t(self(L).number)));
    return 1;
}

int create(lua_State* L) {
    int top = lua_gettop(L);
    if (top != 1)
        return ret(L, nearest(float(numberOrZero(L, 1)), float(numberOrZero(L, 2)), float(numberOrZero(L, 3))));
    if (lua_type(L, 1) == LUA_TSTRING)
        return ret(L, byName(lua_tostring(L, 1)));
    if (const Color3* c = testUD<Color3>(L, 1, kTagColor3))
        return ret(L, nearest(c->r, c->g, c->b));
    if (lua_type(L, 1) != LUA_TNUMBER)
        luaL_typeerrorL(L, 1, "Color3");
    return ret(L, entry(toInt32(lua_tonumber(L, 1))).number);
}

int palette(lua_State* L) {
    const double value = reflectNumber(L, 1, "int");
    const int index = value > -2147483648.0 && value < 2147483647.0 ? int(std::round(value)) : INT32_MIN;
    if (index < 0 || index >= int(std::size(kPalette)))
        rawError(L, "palette index out of bounds (" + std::to_string(index) + ")");
    return ret(L, kPalette[index]);
}

int randomColor(lua_State* L) {
    return ret(L, kPalette[entropy() % std::size(kPalette)]);
}

template <int Number>
int fixed(lua_State* L) {
    return ret(L, Number);
}

// LeakD Env Logger
int eq(lua_State* L) {
    const BrickColor* a = testUD<BrickColor>(L, 1, kTagBrickColor);
    const BrickColor* b = testUD<BrickColor>(L, 2, kTagBrickColor);
    lua_pushboolean(L, a && b && a->number == b->number);
    return 1;
}

int toStringMeta(lua_State* L) { return lua_pushstring(L, self(L).name), 1; }

const Member kProps[] = {{"Number", getNumber}, {"number", getNumber}, {"Name", getName}, {"name", getName},
    {"Color", getColor}, {"r", getR}, {"g", getG}, {"b", getB}};

}

std::string brickColorName(uint16_t number) { return entry(number).name; }
Color3 brickColorColor(uint16_t number) {
    const Entry& e = entry(number);
    return {channel(e.r), channel(e.g), channel(e.b)};
}
BrickColor nearestBrickColor(const Color3& color) { return {uint16_t(nearest(color.r, color.g, color.b))}; }
bool brickColorExists(int number) { return find(number) != nullptr; }

void openBrickColor(lua_State* L, int env) {
    static const TypeDef def{.tag = kTagBrickColor, .name = "BrickColor", .props = kProps, .eq = eq,
        .tostring = toStringMeta, .quoted = true};
    registerType(L, def);

    static const Member functions[] = {{"new", create}, {"New", create}, {"palette", palette}, {"Random", randomColor},
        {"random", randomColor}, {"White", fixed<1>}, {"Gray", fixed<194>}, {"DarkGray", fixed<199>},
        {"Black", fixed<26>}, {"Red", fixed<21>}, {"Yellow", fixed<24>}, {"Green", fixed<28>}, {"Blue", fixed<23>}};
    beginLib(L, functions);
    endLib(L, env, "BrickColor");
}

}
