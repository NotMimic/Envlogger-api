// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "datatypes/vecmath.h"

#include <cmath>

namespace rbx::dt {
namespace {

Vector2& self(lua_State* L) { return checkUD<Vector2>(L, 1, kTagVector2, "Vector2"); }
Vector2& arg(lua_State* L, int idx) { return checkUD<Vector2>(L, idx, kTagVector2, "Vector2"); }
int ret(lua_State* L, Vector2 v) {
    pushUD(L, kTagVector2, v);
    return 1;
}
template <class F>
int map(lua_State* L, F f) {
    Vector2 v = self(L);
    return ret(L, {f(v.x), f(v.y)});
}
float magnitudeOf(Vector2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

int getX(lua_State* L) { return lua_pushnumber(L, self(L).x), 1; }
int getY(lua_State* L) { return lua_pushnumber(L, self(L).y), 1; }
int getMagnitude(lua_State* L) { return lua_pushnumber(L, magnitudeOf(self(L))), 1; }
int getUnit(lua_State* L) {
    float s = 1.0f / magnitudeOf(self(L));
    return map(L, [s](float f) { return f * s; });
}

int absMethod(lua_State* L) { return map(L, [](float f) { return std::fabs(f); }); }
int ceilMethod(lua_State* L) { return map(L, [](float f) { return std::ceil(f); }); }
int floorMethod(lua_State* L) { return map(L, [](float f) { return std::floor(f); }); }
int signMethod(lua_State* L) { return map(L, [](float f) { return f > 0 ? 1.0f : f < 0 ? -1.0f : 0.0f; }); }

int dot(lua_State* L) {
    Vector2 a = reflectUD<Vector2>(L, 1, kTagVector2, "Vector2");
    Vector2 b = reflectUD<Vector2>(L, 2, kTagVector2, "Vector2");
    return lua_pushnumber(L, a.x * b.x + a.y * b.y), 1;
}
int cross(lua_State* L) {
    Vector2 b = reflectUD<Vector2>(L, 2, kTagVector2, "Vector2");
    Vector2 a = reflectUD<Vector2>(L, 1, kTagVector2, "Vector2");
    return lua_pushnumber(L, a.x * b.y - a.y * b.x), 1;
}
int lerp(lua_State* L) {
    Vector2 a = reflectUD<Vector2>(L, 1, kTagVector2, "Vector2");
    float t = float(reflectNumber(L, 3));
    Vector2 b = reflectUD<Vector2>(L, 2, kTagVector2, "Vector2");
    return ret(L, {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
}

// by LeakD
int angle(lua_State* L) {
    int top = lua_gettop(L);
    if (top < 2 || top > 3)
        rawError(L, "Invalid number of arguments: " + std::to_string(top) + ", Vector2.Angle expects 2 or 3.");
    Vector2 a = self(L);
    Vector2 b = arg(L, 2);
    bool isSigned = false;
    if (top == 3) {
        luaL_checktype(L, 3, LUA_TBOOLEAN);
        isSigned = lua_toboolean(L, 3) != 0;
    }
    float c = a.x * b.y - a.y * b.x;
    float d = a.x * b.x + a.y * b.y;
    double result = math::angle(std::fabs(c), d);
    if (isSigned && (c < 0 || (c == 0 && d < 0 && std::signbit(c))))
        result = -result;
    lua_pushnumber(L, result);
    return 1;
}

int fuzzyEq(lua_State* L) {
    int top = lua_gettop(L);
    if (top < 2 || top > 3)
        rawError(L, "Invalid number of arguments: " + std::to_string(top) + ", Vector2.FuzzyEq expects 2 or 3.");
    Vector2 a = self(L);
    Vector2 b = arg(L, 2);
    float eps = 1e-5f;
    if (top == 3) {
        double e = luaL_checknumber(L, 3);
        if (e > 0.1 || e < 0)
            rawError(L, "The eps value provided to FuzzyEq should be a small positive value <= 0.1");
        eps = float(e);
    }
    lua_pushboolean(L, math::fuzzyEq(a.x, b.x, eps) && math::fuzzyEq(a.y, b.y, eps));
    return 1;
}

template <bool IsMax>
int extreme(lua_State* L) {
    Vector2 out = self(L);
    int top = lua_gettop(L);
    for (int i = 2; i <= top; ++i) {
        Vector2 v = arg(L, i);
        auto pick = [](float a, float b) { return (IsMax ? a > b : a < b) ? a : b; };
        out = {pick(out.x, v.x), pick(out.y, v.y)};
    }
    return ret(L, out);
}

// Discord: prostone_hel - leakd.fr
int create(lua_State* L) { return ret(L, {float(numberOrZero(L, 1)), float(numberOrZero(L, 2))}); }

int eq(lua_State* L) {
    const Vector2* a = testUD<Vector2>(L, 1, kTagVector2);
    const Vector2* b = testUD<Vector2>(L, 2, kTagVector2);
    lua_pushboolean(L, a && b && a->x == b->x && a->y == b->y);
    return 1;
}
int add(lua_State* L) {
    Vector2 a = arg(L, 1), b = arg(L, 2);
    return ret(L, {a.x + b.x, a.y + b.y});
}
int sub(lua_State* L) {
    Vector2 a = arg(L, 1), b = arg(L, 2);
    return ret(L, {a.x - b.x, a.y - b.y});
}
int unm(lua_State* L) {
    return map(L, [](float f) { return -f; });
}

struct Operand {
    Vector2 v;
    bool scalar;
};
Operand operand(lua_State* L, int idx, const char* verb) {
    if (const Vector2* v = testUD<Vector2>(L, idx, kTagVector2))
        return {*v, false};
    if (lua_isnumber(L, idx)) {
        float f = float(lua_tonumber(L, idx));
        return {{f, f}, true};
    }
    rawError(L, std::string("attempt to ") + verb + " a Vector2 with an incompatible value type or nil");
}
int mul(lua_State* L) {
    Operand a = operand(L, 1, "multiply"), b = operand(L, 2, "multiply");
    return ret(L, {a.v.x * b.v.x, a.v.y * b.v.y});
}
int divide(lua_State* L) {
    Operand a = operand(L, 1, "divide"), b = operand(L, 2, "divide");
    if (b.scalar && !a.scalar) {
        float inv = 1.0f / b.v.x;
        return ret(L, {a.v.x * inv, a.v.y * inv});
    }
    return ret(L, {a.v.x / b.v.x, a.v.y / b.v.y});
}
int idivide(lua_State* L) {
    Operand a = operand(L, 1, "floor divide"), b = operand(L, 2, "floor divide");
    return ret(L, {std::floor(a.v.x / b.v.x), std::floor(a.v.y / b.v.y)});
}

// by LeakD - leakd.fr
int toStringMeta(lua_State* L) {
    std::string s = toString(Variant(self(L)));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

const Member kProps[] = {{"X", getX}, {"Y", getY}, {"x", getX}, {"y", getY}, {"Magnitude", getMagnitude},
    {"magnitude", getMagnitude}, {"Unit", getUnit}, {"unit", getUnit}};
const Member kMethods[] = {{"Abs", absMethod}, {"Angle", angle}, {"Ceil", ceilMethod}, {"Cross", cross}, {"Dot", dot},
    {"Floor", floorMethod}, {"FuzzyEq", fuzzyEq}, {"Lerp", lerp}, {"lerp", lerp}, {"Max", extreme<true>},
    {"Min", extreme<false>}, {"Sign", signMethod}};

}

void openVector2(lua_State* L, int env) {
    static const TypeDef def{.tag = kTagVector2, .name = "Vector2", .props = kProps, .methods = kMethods, .eq = eq,
        .add = add, .sub = sub, .mul = mul, .div = divide, .idiv = idivide, .unm = unm, .tostring = toStringMeta};
    registerType(L, def);

    static const Member functions[] = {{"new", create}, {"max", extreme<true>}, {"min", extreme<false>}};
    beginLib(L, functions);
    const std::pair<const char*, Vector2> constants[] = {{"zero", {0, 0}}, {"one", {1, 1}}, {"xAxis", {1, 0}}, {"yAxis", {0, 1}}};
    for (const auto& [name, value] : constants) {
        ret(L, value);
        lua_setfield(L, -2, name);
    }
    endLib(L, env, "Vector2");
}

}
