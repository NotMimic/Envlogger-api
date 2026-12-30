// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>

namespace rbx::dt {
namespace {

template <class T>
int ret(lua_State* L, int tag, T value) {
    pushUD(L, tag, value);
    return 1;
}
int retUDim(lua_State* L, UDim u) { return ret(L, kTagUDim, u); }
int retUDim2(lua_State* L, UDim2 u) { return ret(L, kTagUDim2, u); }
int retVector2(lua_State* L, Vector2 v) { return ret(L, kTagVector2, v); }

UDim& udim(lua_State* L, int idx) { return checkUD<UDim>(L, idx, kTagUDim, "UDim"); }
UDim2& udim2(lua_State* L, int idx) { return checkUD<UDim2>(L, idx, kTagUDim2, "UDim2"); }
Rect& rect(lua_State* L) { return checkUD<Rect>(L, 1, kTagRect, "Rect"); }

int32_t wrapAdd(int32_t a, int32_t b) { return int32_t(uint32_t(a) + uint32_t(b)); }
UDim add(UDim a, UDim b) { return {a.scale + b.scale, wrapAdd(a.offset, b.offset)}; }
UDim negate(UDim a) { return {-a.scale, int32_t(0u - uint32_t(a.offset))}; }

template <class T>
int toStringMeta(lua_State* L, int tag, const char* name) {
    std::string s = toString(Variant(checkUD<T>(L, 1, tag, name)));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

int udimScale(lua_State* L) { return lua_pushnumber(L, udim(L, 1).scale), 1; }
int udimOffset(lua_State* L) { return lua_pushinteger(L, udim(L, 1).offset), 1; }

int udimNew(lua_State* L) { return retUDim(L, {float(numberOrZero(L, 1)), toInt32(numberOrZero(L, 2))}); }
int udimEq(lua_State* L) {
    const UDim* a = testUD<UDim>(L, 1, kTagUDim);
    const UDim* b = testUD<UDim>(L, 2, kTagUDim);
    lua_pushboolean(L, a && b && a->scale == b->scale && a->offset == b->offset);
    return 1;
}
int udimAdd(lua_State* L) {
    UDim a = udim(L, 1), b = udim(L, 2);
    return retUDim(L, add(a, b));
}
int udimSub(lua_State* L) {
    UDim a = udim(L, 1), b = udim(L, 2);
    return retUDim(L, add(a, negate(b)));
}
int udimUnm(lua_State* L) { return retUDim(L, negate(udim(L, 1))); }
int udimString(lua_State* L) { return toStringMeta<UDim>(L, kTagUDim, "UDim"); }

// made by Prostone - leakd.fr
int udim2X(lua_State* L) { return retUDim(L, udim2(L, 1).x); }
int udim2Y(lua_State* L) { return retUDim(L, udim2(L, 1).y); }

int udim2New(lua_State* L) {
    if (const UDim* x = testUD<UDim>(L, 1, kTagUDim)) {
        const UDim* y = testUD<UDim>(L, 2, kTagUDim);
        return retUDim2(L, {*x, y ? *y : UDim{}});
    }
    return retUDim2(L, {{float(numberOrZero(L, 1)), toInt32(numberOrZero(L, 2))},
                           {float(numberOrZero(L, 3)), toInt32(numberOrZero(L, 4))}});
}
int udim2FromScale(lua_State* L) {
    return retUDim2(L, {{float(numberOrZero(L, 1)), 0}, {float(numberOrZero(L, 2)), 0}});
}
int udim2FromOffset(lua_State* L) {
    return retUDim2(L, {{0, toInt32(numberOrZero(L, 1))}, {0, toInt32(numberOrZero(L, 2))}});
}

int udim2Lerp(lua_State* L) {
    UDim2 a = reflectUD<UDim2>(L, 1, kTagUDim2, "UDim2");
    float t = float(reflectNumber(L, 3));
    UDim2 b = reflectUD<UDim2>(L, 2, kTagUDim2, "UDim2");
    auto mix = [t](UDim from, UDim to) {
        auto between = [t](float x, float y) { return x + (y - x) * t; };
        return UDim{between(from.scale, to.scale), toInt32(std::round(between(float(from.offset), float(to.offset))))};
    };
    return retUDim2(L, {mix(a.x, b.x), mix(a.y, b.y)});
}

int udim2Eq(lua_State* L) {
    const UDim2* a = testUD<UDim2>(L, 1, kTagUDim2);
    const UDim2* b = testUD<UDim2>(L, 2, kTagUDim2);
    lua_pushboolean(L, a && b && a->x.scale == b->x.scale && a->x.offset == b->x.offset && a->y.scale == b->y.scale &&
                           a->y.offset == b->y.offset);
    return 1;
}
int udim2Add(lua_State* L) {
    UDim2 a = udim2(L, 1), b = udim2(L, 2);
    return retUDim2(L, {add(a.x, b.x), add(a.y, b.y)});
}
int udim2Sub(lua_State* L) {
    UDim2 a = udim2(L, 1), b = udim2(L, 2);
    return retUDim2(L, {add(a.x, negate(b.x)), add(a.y, negate(b.y))});
}
int udim2Unm(lua_State* L) {
    UDim2 a = udim2(L, 1);
    return retUDim2(L, {negate(a.x), negate(a.y)});
}
int udim2String(lua_State* L) { return toStringMeta<UDim2>(L, kTagUDim2, "UDim2"); }

// LeakD Env Logger
int rectMin(lua_State* L) { return retVector2(L, rect(L).min); }
int rectMax(lua_State* L) { return retVector2(L, rect(L).max); }
int rectWidth(lua_State* L) {
    Rect r = rect(L);
    return lua_pushnumber(L, r.max.x - r.min.x), 1;
}
int rectHeight(lua_State* L) {
    Rect r = rect(L);
    return lua_pushnumber(L, r.max.y - r.min.y), 1;
}

int rectNew(lua_State* L) {
    switch (lua_gettop(L)) {
    case 0: return ret(L, kTagRect, Rect{});
    case 2: {
        const Vector2 a = checkUD<Vector2>(L, 1, kTagVector2, "Vector2");
        const Vector2 b = checkUD<Vector2>(L, 2, kTagVector2, "Vector2");
        auto low = [](float x, float y) { return x < y ? x : y; };
        auto high = [](float x, float y) { return x > y ? x : y; };
        return ret(L, kTagRect, Rect{{low(a.x, b.x), low(a.y, b.y)}, {high(a.x, b.x), high(a.y, b.y)}});
    }
    case 4: {
        const Vector2 a{float(numberOrZero(L, 1)), float(numberOrZero(L, 2))};
        const Vector2 b{float(numberOrZero(L, 3)), float(numberOrZero(L, 4))};
        return ret(L, kTagRect, Rect{{std::min(a.x, b.x), std::min(a.y, b.y)}, {std::max(a.x, b.x), std::max(a.y, b.y)}});
    }
    default: rawError(L, "Invalid number of arguments: " + std::to_string(lua_gettop(L)));
    }
}

int rectEq(lua_State* L) {
    const Rect* a = testUD<Rect>(L, 1, kTagRect);
    const Rect* b = testUD<Rect>(L, 2, kTagRect);
    lua_pushboolean(L, a && b && a->min.x == b->min.x && a->min.y == b->min.y && a->max.x == b->max.x && a->max.y == b->max.y);
    return 1;
}
int rectString(lua_State* L) { return toStringMeta<Rect>(L, kTagRect, "Rect"); }

const Member kUDimProps[] = {{"Scale", udimScale}, {"Offset", udimOffset}};
const Member kUDim2Props[] = {{"X", udim2X}, {"Y", udim2Y}, {"Width", udim2X}, {"Height", udim2Y}};
const Member kUDim2Methods[] = {{"Lerp", udim2Lerp}, {"lerp", udim2Lerp}};
const Member kRectProps[] = {{"Min", rectMin}, {"Max", rectMax}, {"Width", rectWidth}, {"Height", rectHeight}};

}

// by LeakD
void openUDim(lua_State* L, int env) {
    static const TypeDef udimDef{.tag = kTagUDim, .name = "UDim", .props = kUDimProps, .eq = udimEq, .add = udimAdd,
        .sub = udimSub, .unm = udimUnm, .tostring = udimString, .quoted = true};
    static const TypeDef udim2Def{.tag = kTagUDim2, .name = "UDim2", .props = kUDim2Props, .methods = kUDim2Methods,
        .eq = udim2Eq, .add = udim2Add, .sub = udim2Sub, .unm = udim2Unm, .tostring = udim2String};
    static const TypeDef rectDef{.tag = kTagRect, .name = "Rect", .props = kRectProps, .eq = rectEq,
        .tostring = rectString, .quoted = true};
    registerType(L, udimDef);
    registerType(L, udim2Def);
    registerType(L, rectDef);

    static const Member udimLib[] = {{"new", udimNew}};
    static const Member udim2Lib[] = {{"new", udim2New}, {"fromScale", udim2FromScale}, {"fromOffset", udim2FromOffset}};
    static const Member rectLib[] = {{"new", rectNew}};
    beginLib(L, udimLib);
    endLib(L, env, "UDim");
    beginLib(L, udim2Lib);
    endLib(L, env, "UDim2");
    beginLib(L, rectLib);
    endLib(L, env, "Rect");
}

}
