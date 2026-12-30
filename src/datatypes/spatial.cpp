// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "datatypes/vecmath.h"

#include <algorithm>
#include <cmath>

namespace rbx::dt {
namespace {

template <class T>
int ret(lua_State* L, int tag, T value) {
    pushUD(L, tag, value);
    return 1;
}
int retVec(lua_State* L, const Vector3& v) {
    pushVec(L, v);
    return 1;
}
template <class T, int Tag>
int toStringMeta(lua_State* L) {
    if (const T* v = testUD<T>(L, 1, Tag)) {
        std::string s = toString(Variant(*v));
        lua_pushlstring(L, s.data(), s.size());
        return 1;
    }
    luaL_typeerrorL(L, 1, "userdata");
}

Vector3int16& v3i(lua_State* L, int idx) { return checkUD<Vector3int16>(L, idx, kTagVector3int16, "Vector3int16"); }
Vector2int16& v2i(lua_State* L, int idx) { return checkUD<Vector2int16>(L, idx, kTagVector2int16, "Vector2int16"); }
int retV3i(lua_State* L, Vector3int16 v) { return ret(L, kTagVector3int16, v); }
int retV2i(lua_State* L, Vector2int16 v) { return ret(L, kTagVector2int16, v); }

int v3iX(lua_State* L) { return lua_pushinteger(L, v3i(L, 1).x), 1; }
int v3iY(lua_State* L) { return lua_pushinteger(L, v3i(L, 1).y), 1; }
int v3iZ(lua_State* L) { return lua_pushinteger(L, v3i(L, 1).z), 1; }
int v2iX(lua_State* L) { return lua_pushinteger(L, v2i(L, 1).x), 1; }
int v2iY(lua_State* L) { return lua_pushinteger(L, v2i(L, 1).y), 1; }

int v3iNew(lua_State* L) {
    return retV3i(L, {toInt16(numberOrZero(L, 1)), toInt16(numberOrZero(L, 2)), toInt16(numberOrZero(L, 3))});
}
int v2iNew(lua_State* L) { return retV2i(L, {toInt16(numberOrZero(L, 1)), toInt16(numberOrZero(L, 2))}); }

double scalarArg(lua_State* L, int idx) {
    int ok = 0;
    const double v = lua_tonumberx(L, idx, &ok);
    return ok ? v : 0.0;
}

// leakd.fr
template <int Sign>
int v3iSum(lua_State* L) {
    Vector3int16 a = v3i(L, 1), b = v3i(L, 2);
    return retV3i(L, {toInt16(a.x + Sign * b.x), toInt16(a.y + Sign * b.y), toInt16(a.z + Sign * b.z)});
}
template <int Sign>
int v2iSum(lua_State* L) {
    Vector2int16 a = v2i(L, 1), b = v2i(L, 2);
    return retV2i(L, {toInt16(a.x + Sign * b.x), toInt16(a.y + Sign * b.y)});
}
const Vector3int16* try3(lua_State* L, int idx) { return testUD<Vector3int16>(L, idx, kTagVector3int16); }
const Vector2int16* try2(lua_State* L, int idx) { return testUD<Vector2int16>(L, idx, kTagVector2int16); }

int v3iMul(lua_State* L) {
    const Vector3int16 *a = try3(L, 1), *b = try3(L, 2);
    if (a && b)
        return retV3i(L, {toInt16(a->x * b->x), toInt16(a->y * b->y), toInt16(a->z * b->z)});
    if (!a && !b)
        v3i(L, 1);
    const Vector3int16 v = a ? *a : *b;
    const uint32_t k = uint32_t(toInt32(scalarArg(L, a ? 2 : 1)));
    auto times = [k](int16_t x) { return int16_t(uint16_t(uint32_t(int32_t(x)) * k)); };
    return retV3i(L, {times(v.x), times(v.y), times(v.z)});
}
int v2iMul(lua_State* L) {
    const Vector2int16 *a = try2(L, 1), *b = try2(L, 2);
    if (a && b)
        return retV2i(L, {toInt16(a->x * b->x), toInt16(a->y * b->y)});
    if (!a && !b)
        v2i(L, 1);
    const Vector2int16 v = a ? *a : *b;
    const float k = float(scalarArg(L, a ? 2 : 1));
    return retV2i(L, {toInt16(float(v.x) * k), toInt16(float(v.y) * k)});
}
int v3iDiv(lua_State* L) {
    if (!try3(L, 1) && !try3(L, 2))
        v3i(L, 1);
    float a[3], b[3];
    auto read = [L](int i, float (&out)[3]) {
        if (const Vector3int16* v = try3(L, i)) {
            out[0] = v->x, out[1] = v->y, out[2] = v->z;
        } else {
            out[0] = out[1] = out[2] = float(scalarArg(L, i));
        }
    };
    read(1, a);
    read(2, b);
    return retV3i(L, {toInt16(a[0] / b[0]), toInt16(a[1] / b[1]), toInt16(a[2] / b[2])});
}
int v2iDiv(lua_State* L) {
    if (!try2(L, 1) && !try2(L, 2))
        v2i(L, 1);
    float a[2], b[2];
    auto read = [L](int i, float (&out)[2]) {
        if (const Vector2int16* v = try2(L, i)) {
            out[0] = v->x, out[1] = v->y;
        } else {
            out[0] = out[1] = float(scalarArg(L, i));
        }
    };
    read(1, a);
    read(2, b);
    if (b[0] == 0 || b[1] == 0)
        rawError(L, "Divide by zero exception");
    return retV2i(L, {toInt16(a[0] / b[0]), toInt16(a[1] / b[1])});
}
int v3iUnm(lua_State* L) {
    Vector3int16 a = v3i(L, 1);
    return retV3i(L, {toInt16(-a.x), toInt16(-a.y), toInt16(-a.z)});
}
int v2iUnm(lua_State* L) {
    Vector2int16 a = v2i(L, 1);
    return retV2i(L, {toInt16(-a.x), toInt16(-a.y)});
}
int v3iEq(lua_State* L) {
    const Vector3int16* a = testUD<Vector3int16>(L, 1, kTagVector3int16);
    const Vector3int16* b = testUD<Vector3int16>(L, 2, kTagVector3int16);
    lua_pushboolean(L, a && b && a->x == b->x && a->y == b->y && a->z == b->z);
    return 1;
}
int v2iEq(lua_State* L) {
    const Vector2int16* a = testUD<Vector2int16>(L, 1, kTagVector2int16);
    const Vector2int16* b = testUD<Vector2int16>(L, 2, kTagVector2int16);
    lua_pushboolean(L, a && b && a->x == b->x && a->y == b->y);
    return 1;
}

// by Prostone
Ray& ray(lua_State* L) { return checkUD<Ray>(L, 1, kTagRay, "Ray"); }
int rayOrigin(lua_State* L) { return retVec(L, ray(L).origin); }
int rayDirection(lua_State* L) { return retVec(L, ray(L).direction); }
int rayUnit(lua_State* L) {
    Ray r = ray(L);
    return ret(L, kTagRay, Ray{r.origin, math::unit(r.direction)});
}
struct Point {
    double x, y, z;
};
Point closestOnRay(const Ray& r, const Vector3& p) {
    const Point o{r.origin.x, r.origin.y, r.origin.z}, d{r.direction.x, r.direction.y, r.direction.z};
    const double dot = (p.x - o.x) * d.x + (p.y - o.y) * d.y + (p.z - o.z) * d.z;
    const double t = dot > 0 ? dot / (d.x * d.x + d.y * d.y + d.z * d.z) : 0.0;
    return {o.x + d.x * t, o.y + d.y * t, o.z + d.z * t};
}
int rayClosestPoint(lua_State* L) {
    Ray r = ray(L);
    const Point c = closestOnRay(r, toVec(checkVector3(L, 2)));
    return retVec(L, {float(c.x), float(c.y), float(c.z)});
}
int rayDistance(lua_State* L) {
    Ray r = ray(L);
    const Vector3 p = toVec(checkVector3(L, 2));
    const Point c = closestOnRay(r, p);
    const double x = p.x - c.x, y = p.y - c.y, z = p.z - c.z;
    lua_pushnumber(L, std::sqrt(x * x + y * y + z * z));
    return 1;
}
int rayNew(lua_State* L) {
    auto vec = [L](int i) { return lua_isnone(L, i) ? Vector3{} : toVec(checkVector3(L, i)); };
    const Vector3 origin = vec(1);
    return ret(L, kTagRay, Ray{origin, vec(2)});
}
int rayEq(lua_State* L) {
    const Ray* a = testUD<Ray>(L, 1, kTagRay);
    const Ray* b = testUD<Ray>(L, 2, kTagRay);
    lua_pushboolean(L, a && b && std::memcmp(a, b, sizeof(Ray)) == 0);
    return 1;
}

Region3& region(lua_State* L) { return checkUD<Region3>(L, 1, kTagRegion3, "Region3"); }
int regionCFrame(lua_State* L) { return ret(L, kTagCFrame, region(L).cframe); }
int regionSize(lua_State* L) { return retVec(L, region(L).size); }
int regionNew(lua_State* L) {
    Vector3 low = lua_isnone(L, 1) ? Vector3{} : toVec(checkVector3(L, 1));
    Vector3 high = lua_isnone(L, 2) ? Vector3{} : toVec(checkVector3(L, 2));
    Region3 r;
    r.cframe.position = math::scale(math::add(low, high), 0.5f);
    r.size = math::sub(high, low);
    return ret(L, kTagRegion3, r);
}
int regionExpandToGrid(lua_State* L) {
    Region3 r = region(L);
    float grid = float(reflectNumber(L, 2));
    if (!(grid > 0 && std::isfinite(grid)))
        rawError(L, "Resolution has to be a positive number");
    Vector3 half = math::scale(r.size, 0.5f);
    Vector3 low = math::sub(r.cframe.position, half), high = math::add(r.cframe.position, half);
    auto down = [grid](float v) { return std::floor(v / grid) * grid; };
    auto up = [grid](float v) { return std::ceil(v / grid) * grid; };
    low = {down(low.x), down(low.y), down(low.z)};
    high = {up(high.x), up(high.y), up(high.z)};
    r.cframe.position = math::scale(math::add(low, high), 0.5f);
    r.size = math::sub(high, low);
    return ret(L, kTagRegion3, r);
}

// made by Prostone - leakd.fr
Region3int16& region16(lua_State* L) {
    return checkUD<Region3int16>(L, 1, kTagRegion3int16, "Region3int16");
}
int region16Min(lua_State* L) { return retV3i(L, region16(L).min); }
int region16Max(lua_State* L) { return retV3i(L, region16(L).max); }
int region16New(lua_State* L) {
    Vector3int16 low = lua_isnone(L, 1) ? Vector3int16{} : v3i(L, 1);
    Vector3int16 high = lua_isnone(L, 2) ? Vector3int16{} : v3i(L, 2);
    return ret(L, kTagRegion3int16, Region3int16{low, high});
}

int regionEq(lua_State* L) {
    const Region3* a = testUD<Region3>(L, 1, kTagRegion3);
    const Region3* b = testUD<Region3>(L, 2, kTagRegion3);
    lua_pushboolean(L, a && b && std::memcmp(a, b, sizeof(Region3)) == 0);
    return 1;
}
int region16Eq(lua_State* L) {
    const Region3int16* a = testUD<Region3int16>(L, 1, kTagRegion3int16);
    const Region3int16* b = testUD<Region3int16>(L, 2, kTagRegion3int16);
    lua_pushboolean(L, a && b && std::memcmp(a, b, sizeof(Region3int16)) == 0);
    return 1;
}

Faces& faces(lua_State* L) { return checkUD<Faces>(L, 1, kTagFaces, "Faces"); }
Axes& axes(lua_State* L) { return checkUD<Axes>(L, 1, kTagAxes, "Axes"); }

template <int Bit>
int faceBit(lua_State* L) {
    return lua_pushboolean(L, (faces(L).bits >> Bit) & 1), 1;
}
template <int Bit>
int axisBit(lua_State* L) {
    return lua_pushboolean(L, (axes(L).bits >> Bit) & 1), 1;
}
template <int A, int B>
int axisSide(lua_State* L) {
    return lua_pushboolean(L, (axes(L).bits >> A) & 1 || (axes(L).bits >> B) & 1), 1;
}

int facesNew(lua_State* L) {
    Faces f;
    for (int i = 1, top = lua_gettop(L); i <= top; ++i) {
        const EnumValue* e = testEnumItem(L, i);
        if (!e)
            continue;
        if (std::string_view(e->type->name) != "NormalId")
            rawError(L, "Faces.new expects Enum.NormalId inputs");
        f.bits |= uint8_t(1u << (e->item->value & 7));
    }
    return ret(L, kTagFaces, f);
}
int axesNew(lua_State* L) {
    Axes a;
    for (int i = 1, top = lua_gettop(L); i <= top; ++i) {
        const EnumValue* e = testEnumItem(L, i);
        if (!e)
            continue;
        if (std::string_view(e->type->name) == "Axis")
            a.bits |= uint8_t(1u << (e->item->value & 7));
        else if (std::string_view(e->type->name) == "NormalId")
            a.bits |= uint8_t(1u << (e->item->value % 3));
        else
            rawError(L, "Axes.new expects Enum.Axis or Enum.NormalId inputs");
    }
    return ret(L, kTagAxes, a);
}
int facesEq(lua_State* L) {
    const Faces* a = testUD<Faces>(L, 1, kTagFaces);
    const Faces* b = testUD<Faces>(L, 2, kTagFaces);
    lua_pushboolean(L, a && b && a->bits == b->bits);
    return 1;
}
int axesEq(lua_State* L) {
    const Axes* a = testUD<Axes>(L, 1, kTagAxes);
    const Axes* b = testUD<Axes>(L, 2, kTagAxes);
    lua_pushboolean(L, a && b && a->bits == b->bits);
    return 1;
}

// LeakD Env Logger
const Member kV3iProps[] = {{"X", v3iX}, {"Y", v3iY}, {"Z", v3iZ}, {"x", v3iX}, {"y", v3iY}, {"z", v3iZ}};
const Member kV2iProps[] = {{"X", v2iX}, {"Y", v2iY}, {"x", v2iX}, {"y", v2iY}};
const Member kRayProps[] = {{"Origin", rayOrigin}, {"Direction", rayDirection}, {"Unit", rayUnit}, {"unit", rayUnit}};
const Member kRayMethods[] = {{"ClosestPoint", rayClosestPoint}, {"Distance", rayDistance}};
const Member kRegionProps[] = {{"CFrame", regionCFrame}, {"Size", regionSize}};
const Member kRegionMethods[] = {{"ExpandToGrid", regionExpandToGrid}};
const Member kRegion16Props[] = {{"Min", region16Min}, {"Max", region16Max}};
const Member kFacesProps[] = {{"Right", faceBit<0>}, {"Top", faceBit<1>}, {"Back", faceBit<2>}, {"Left", faceBit<3>},
    {"Bottom", faceBit<4>}, {"Front", faceBit<5>}};
const Member kAxesProps[] = {{"X", axisBit<0>}, {"Y", axisBit<1>}, {"Z", axisBit<2>}, {"Right", axisBit<0>},
    {"Left", axisBit<0>}, {"Top", axisBit<1>}, {"Bottom", axisBit<1>}, {"Back", axisBit<2>}, {"Front", axisBit<2>}};

}

void openSpatial(lua_State* L, int env) {
    static const TypeDef v3iDef{.tag = kTagVector3int16, .name = "Vector3int16", .props = kV3iProps, .eq = v3iEq,
        .add = v3iSum<1>, .sub = v3iSum<-1>, .mul = v3iMul, .div = v3iDiv, .unm = v3iUnm,
        .tostring = toStringMeta<Vector3int16, kTagVector3int16>, .quoted = true};
    static const TypeDef v2iDef{.tag = kTagVector2int16, .name = "Vector2int16", .props = kV2iProps, .eq = v2iEq,
        .add = v2iSum<1>, .sub = v2iSum<-1>, .mul = v2iMul, .div = v2iDiv, .unm = v2iUnm,
        .tostring = toStringMeta<Vector2int16, kTagVector2int16>, .quoted = true};
    static const TypeDef rayDef{.tag = kTagRay, .name = "Ray", .props = kRayProps, .methods = kRayMethods, .eq = rayEq,
        .tostring = toStringMeta<Ray, kTagRay>};
    static const TypeDef regionDef{.tag = kTagRegion3, .name = "Region3", .props = kRegionProps,
        .methods = kRegionMethods, .eq = regionEq, .tostring = toStringMeta<Region3, kTagRegion3>};
    static const TypeDef region16Def{.tag = kTagRegion3int16, .name = "Region3int16", .props = kRegion16Props,
        .eq = region16Eq, .tostring = toStringMeta<Region3int16, kTagRegion3int16>, .quoted = true};
    static const TypeDef facesDef{.tag = kTagFaces, .name = "Faces", .props = kFacesProps, .eq = facesEq,
        .tostring = toStringMeta<Faces, kTagFaces>, .quoted = true};
    static const TypeDef axesDef{.tag = kTagAxes, .name = "Axes", .props = kAxesProps, .eq = axesEq,
        .tostring = toStringMeta<Axes, kTagAxes>, .quoted = true};
    for (const TypeDef* def : {&v3iDef, &v2iDef, &rayDef, &regionDef, &region16Def, &facesDef, &axesDef})
        registerType(L, *def);

    const std::pair<const char*, lua_CFunction> libs[] = {{"Vector3int16", v3iNew}, {"Vector2int16", v2iNew},
        {"Ray", rayNew}, {"Region3", regionNew}, {"Region3int16", region16New}, {"Faces", facesNew}, {"Axes", axesNew}};
    for (const auto& [name, fn] : libs) {
        const Member functions[] = {{"new", fn}};
        beginLib(L, functions);
        endLib(L, env, name);
    }
}

}

// by LeakD
