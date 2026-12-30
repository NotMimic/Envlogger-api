// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "datatypes/vecmath.h"

#include <cmath>

namespace rbx::dt {
namespace {

const float* self(lua_State* L) { return checkVector3(L, 1); }
int ret(lua_State* L, const Vector3& v) {
    pushVec(L, v);
    return 1;
}
template <class F>
int map(lua_State* L, F f) {
    const float* v = self(L);
    return ret(L, {f(v[0]), f(v[1]), f(v[2])});
}

int getX(lua_State* L) { return lua_pushnumber(L, self(L)[0]), 1; }
int getY(lua_State* L) { return lua_pushnumber(L, self(L)[1]), 1; }
int getZ(lua_State* L) { return lua_pushnumber(L, self(L)[2]), 1; }
int getMagnitude(lua_State* L) { return lua_pushnumber(L, math::magnitude(toVec(self(L)))), 1; }
int getUnit(lua_State* L) { return ret(L, math::unit(toVec(self(L)))); }

int absMethod(lua_State* L) { return map(L, [](float f) { return std::fabs(f); }); }
int ceilMethod(lua_State* L) { return map(L, [](float f) { return std::ceil(f); }); }
int floorMethod(lua_State* L) { return map(L, [](float f) { return std::floor(f); }); }
int signMethod(lua_State* L) { return map(L, [](float f) { return f > 0 ? 1.0f : f < 0 ? -1.0f : 0.0f; }); }

int cross(lua_State* L) {
    const float* a = self(L);
    return ret(L, math::cross(toVec(a), toVec(checkVector3(L, 2))));
}
int dot(lua_State* L) {
    const float* a = self(L);
    return lua_pushnumber(L, math::dot(toVec(a), toVec(checkVector3(L, 2)))), 1;
}
int angle(lua_State* L) {
    const int top = lua_gettop(L);
    if (top < 2 || top > 3)
        rawError(L, "Invalid number of arguments: " + std::to_string(top) + ", Vector3.Angle expect 2 or 3");
    Vector3 a = toVec(self(L));
    Vector3 b = toVec(checkVector3(L, 2));
    Vector3 c = math::cross(a, b);
    double result = math::angle(math::magnitude(c), math::dot(a, b));
    if (top == 3 && math::dot(c, toVec(checkVector3(L, 3))) < 0)
        result = -result;
    lua_pushnumber(L, result);
    return 1;
}
int fuzzyEq(lua_State* L) {
    const float* a = self(L);
    const float* b = checkVector3(L, 2);
    float eps = lua_isnumber(L, 3) ? float(lua_tonumber(L, 3)) : 1e-5f;
    lua_pushboolean(L, math::fuzzyEq(a[0], b[0], eps) && math::fuzzyEq(a[1], b[1], eps) && math::fuzzyEq(a[2], b[2], eps));
    return 1;
}
int lerp(lua_State* L) {
    Vector3 a = toVec(self(L));
    Vector3 b = toVec(checkVector3(L, 2));
    return ret(L, math::lerp(a, b, float(luaL_checknumber(L, 3))));
}

// Discord: prostone_hel - leakd.fr
template <bool IsMax>
int extreme(lua_State* L) {
    Vector3 out = toVec(self(L));
    int top = lua_gettop(L);
    for (int i = 2; i <= top; ++i) {
        const float* v = checkVector3(L, i);
        auto pick = [](float a, float b) { return (IsMax ? a > b : a < b) ? a : b; };
        out = {pick(out.x, v[0]), pick(out.y, v[1]), pick(out.z, v[2])};
    }
    return ret(L, out);
}

int create(lua_State* L) {
    lua_pushvector(L, float(numberOrZero(L, 1)), float(numberOrZero(L, 2)), float(numberOrZero(L, 3)));
    return 1;
}

int fromNormalId(lua_State* L) {
    static const Vector3 normals[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
    int id = looseEnum(L, 1, "NormalId")->value;
    return ret(L, normals[id >= 0 && id < 6 ? id : 0]);
}

int fromAxis(lua_State* L) {
    int id = looseEnum(L, 1, "Axis")->value;
    return ret(L, {id == 0 ? 1.f : 0.f, id == 1 ? 1.f : 0.f, id == 2 ? 1.f : 0.f});
}

const Member kProps[] = {{"X", getX}, {"Y", getY}, {"Z", getZ}, {"x", getX}, {"y", getY}, {"z", getZ},
    {"Magnitude", getMagnitude}, {"magnitude", getMagnitude},
    {"Unit", getUnit}, {"unit", getUnit}};
const Member kMethods[] = {{"Abs", absMethod}, {"Angle", angle}, {"Ceil", ceilMethod}, {"Cross", cross}, {"Dot", dot},
    {"Floor", floorMethod}, {"FuzzyEq", fuzzyEq}, {"isClose", fuzzyEq}, {"Lerp", lerp}, {"lerp", lerp},
    {"Max", extreme<true>}, {"Min", extreme<false>}, {"Sign", signMethod}};

}

void openVector3(lua_State* L, int env) {
    static const TypeDef def{.name = "Vector3", .props = kProps, .methods = kMethods};
    registerType(L, def);

    static const Member functions[] = {{"new", create}, {"max", extreme<true>}, {"min", extreme<false>},
        {"FromNormalId", fromNormalId}, {"fromNormalId", fromNormalId}, {"FromAxis", fromAxis}, {"fromAxis", fromAxis}};
    beginLib(L, functions);
    const std::pair<const char*, Vector3> constants[] = {
        {"zero", {0, 0, 0}}, {"one", {1, 1, 1}}, {"xAxis", {1, 0, 0}}, {"yAxis", {0, 1, 0}}, {"zAxis", {0, 0, 1}}};
    for (const auto& [name, value] : constants) {
        pushVec(L, value);
        lua_setfield(L, -2, name);
    }
    endLib(L, env, "Vector3");
}

// by LeakD - leakd.fr
}
