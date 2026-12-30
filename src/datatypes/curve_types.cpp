// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/curve_types.h"

#include "datatypes/internal.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace rbx::dt {
namespace {

constexpr int kConstant = 0, kCubic = 2;

constexpr int tagOf(CurveKind kind) {
    return kind == CurveKind::Float ? kTagFloatCurveKey : kind == CurveKind::Rotation ? kTagRotationCurveKey : kTagValueCurveKey;
}
constexpr const char* nameOf(CurveKind kind) {
    return kind == CurveKind::Float ? "FloatCurveKey" : kind == CurveKind::Rotation ? "RotationCurveKey" : "ValueCurveKey";
}

int retString(lua_State* L, const std::string& s) {
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

const char* modeName(int value) {
    const api::Enum* e = api::findEnum("KeyInterpolationMode");
    const api::EnumItem* item = e ? e->byValue(value) : nullptr;
    return item ? item->name : "";
}

size_t ownedBytes(const Variant& v) {
    if (auto s = std::get_if<std::string>(&v))
        return s->size();
    if (auto s = std::get_if<NumberSequence>(&v))
        return s->keypoints.size() * sizeof(NumberSequenceKeypoint);
    if (auto s = std::get_if<ColorSequence>(&v))
        return s->keypoints.size() * sizeof(ColorSequenceKeypoint);
    if (auto s = std::get_if<Content>(&v))
        return s->uri.size();
    return 0;
}

template <CurveKind Kind>
CurveKey& key(lua_State* L) {
    return checkUD<CurveKey>(L, 1, tagOf(Kind), "CurveKey");
}

// by LeakD
int pushMeasure(lua_State* L, double v) {
    if (std::isnan(v))
        lua_pushnil(L);
    else
        lua_pushnumber(L, v);
    return 1;
}
template <CurveKind Kind>
int keyTime(lua_State* L) {
    return pushMeasure(L, key<Kind>(L).time);
}

char keptValues;
void keepValue(lua_State* L, int keyIdx, int valueIdx) {
    keyIdx = lua_absindex(L, keyIdx);
    valueIdx = lua_absindex(L, valueIdx);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &keptValues);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_createtable(L, 0, 1);
        lua_pushliteral(L, "k");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &keptValues);
    }
    lua_pushvalue(L, keyIdx);
    lua_pushvalue(L, valueIdx);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

Variant shownValue(const CurveKey& k, CurveKind kind) {
    return kind == CurveKind::Rotation ? Variant(CFrame{{}, math::quatMatrix(k.rotation)}) : k.value;
}

template <CurveKind Kind>
int keyValue(lua_State* L) {
    const CurveKey& k = key<Kind>(L);
    if (Kind == CurveKind::Float)
        return pushMeasure(L, std::get<double>(k.value));
    if (k.kept) {
        lua_rawgetp(L, LUA_REGISTRYINDEX, &keptValues);
        lua_pushvalue(L, 1);
        lua_rawget(L, -2);
        return 1;
    }
    push(L, shownValue(k, Kind));
    return 1;
}
template <CurveKind Kind>
int keyInterpolation(lua_State* L) {
    pushEnumByValue(L, "KeyInterpolationMode", key<Kind>(L).interpolation);
    return 1;
}
int pushTangent(lua_State* L, const std::optional<float>& tangent) {
    if (tangent)
        lua_pushnumber(L, *tangent);
    else
        lua_pushnil(L);
    return 1;
}
template <CurveKind Kind>
int keyLeft(lua_State* L) {
    return pushTangent(L, key<Kind>(L).leftTangent);
}
template <CurveKind Kind>
int keyRight(lua_State* L) {
    return pushTangent(L, key<Kind>(L).rightTangent);
}

// Discord: prostone_hel - leakd.fr
float looseFloat(lua_State* L, int idx, float other) {
    int isNumber = 0;
    const double v = lua_tonumberx(L, idx, &isNumber);
    return isNumber ? float(v) : other;
}

void readValue(lua_State* L, int idx, CurveKind kind, float otherNumber, CurveKey& k) {
    k.kept = false;
    if (kind == CurveKind::Rotation) {
        CFrame rotation;
        if (const CFrame* given = testUD<CFrame>(L, idx, kTagCFrame))
            rotation = *given;
        rotation.position = {};
        k.rotation = math::toQuat(rotation.r);
        k.value = rotation;
    } else if (kind == CurveKind::Float) {
        k.value = double(looseFloat(L, idx, otherNumber));
    } else if (std::optional<Variant> v = toVariant(L, idx)) {
        k.value = std::move(*v);
    } else {
        k.value = {};
        k.kept = true;
    }
}

template <CurveKind Kind>
int keyNew(lua_State* L) {
    const int count = lua_gettop(L);
    if (count != 2 && count != 3)
        rawError(L, std::string(nameOf(Kind)) + ".new expects 2 or 3 input arguments");
    if (Kind == CurveKind::Value && lua_isnil(L, 2))
        rawError(L, "Failed to get value for second argument in ValueCurveKey");
    CurveKey k;
    k.time = looseFloat(L, 1, 0);
    readValue(L, 2, Kind, 0, k);
    if (Kind == CurveKind::Rotation)
        k.leftTangent = k.rightTangent = 0.0f;
    k.interpolation = count == 3 ? strictEnum(L, 3, "KeyInterpolationMode")->value : Kind == CurveKind::Value ? kConstant : kCubic;
    pushCurveKey(L, Kind, k);
    if (k.kept)
        keepValue(L, -1, 2);
    return 1;
}

template <CurveKind Kind>
int keyString(lua_State* L) {
    const CurveKey& k = key<Kind>(L);
    if (Kind == CurveKind::Value)
        return retString(L, "");
    std::string value;
    const Variant shown = shownValue(k, Kind);
    if (const CFrame* cf = std::get_if<CFrame>(&shown)) {
        value = "0, 0, 0";
        for (float v : cf->r)
            value += ", " + fmt9(v);
    } else {
        value = fmt9(std::get<double>(k.value));
    }
    auto tangent = [](const std::optional<float>& t) { return t ? fmt9(*t) : std::string("nil"); };
    return retString(L, std::string("{") + modeName(k.interpolation) + ", " + fmt9(k.time) + ", " + value + ", " +
                            tangent(k.leftTangent) + ", " + tangent(k.rightTangent) + "}");
}

// by LeakD - leakd.fr
template <CurveKind Kind>
int keyEq(lua_State* L) {
    const CurveKey* a = testUD<CurveKey>(L, 1, tagOf(Kind));
    const CurveKey* b = testUD<CurveKey>(L, 2, tagOf(Kind));
    lua_pushboolean(L, a && b && a->time == b->time && a->interpolation == b->interpolation &&
                           a->leftTangent == b->leftTangent && a->rightTangent == b->rightTangent &&
                           toString(shownValue(*a, Kind)) == toString(shownValue(*b, Kind)));
    return 1;
}

template <CurveKind Kind>
void readTangent(lua_State* L, int idx, std::optional<float>& tangent) {
    if (!lua_isnoneornil(L, idx))
        tangent = looseFloat(L, idx, std::numeric_limits<float>::quiet_NaN());
    else if (Kind == CurveKind::Rotation)
        tangent.reset();
}

template <CurveKind Kind>
int keyNewIndex(lua_State* L) {
    CurveKey& k = key<Kind>(L);
    std::string_view name = textKey(L, 2);
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    if (name == "Time") {
        k.time = looseFloat(L, 3, kNaN);
    } else if (name == "Value") {
        if (Kind == CurveKind::Value && lua_isnil(L, 3))
            rawError(L, "Failed to get input value for setValue of ValueCurveKey");
        readValue(L, 3, Kind, kNaN, k);
        charge(L, 1, 1, ownedBytes(k.value));
        if (k.kept)
            keepValue(L, 1, 3);
    } else if (name == "Interpolation") {
        k.interpolation = strictEnum(L, 3, "KeyInterpolationMode")->value;
        if (k.interpolation != kCubic)
            k.rightTangent.reset();
    } else if (name == "LeftTangent") {
        readTangent<Kind>(L, 3, k.leftTangent);
    } else if (name == "RightTangent") {
        if (k.interpolation != kCubic && !lua_isnil(L, 3))
            rawError(L, std::string("Attempting to set a right tangent value on a curve key ") +
                            (Kind == CurveKind::Rotation ? "but the" : "for which the") + " interpolation mode is not Cubic");
        readTangent<Kind>(L, 3, k.rightTangent);
    } else {
        rawError(L, std::string(name) + " is not a valid member of " + nameOf(Kind));
    }
    return 0;
}

// leakd.fr
template <CurveKind Kind>
void registerKey(lua_State* L, int env) {
    static const Member props[] = {{"Time", keyTime<Kind>}, {"Value", keyValue<Kind>}, {"Interpolation", keyInterpolation<Kind>},
        {"LeftTangent", keyLeft<Kind>}, {"RightTangent", keyRight<Kind>}};
    static const TypeDef def{.tag = tagOf(Kind), .name = nameOf(Kind), .props = props, .eq = keyEq<Kind>,
        .tostring = keyString<Kind>, .newindex = keyNewIndex<Kind>, .dtor = destroyUD<CurveKey>, .quoted = true};
    registerType(L, def);
    static const Member functions[] = {{"new", keyNew<Kind>}};
    beginLib(L, functions);
    endLib(L, env, nameOf(Kind));
}

ControlPoint& point(lua_State* L) {
    return checkUD<ControlPoint>(L, 1, kTagPath2DControlPoint, "Path2DControlPoint");
}
template <UDim2 ControlPoint::*Field>
int pointField(lua_State* L) {
    pushUD(L, kTagUDim2, point(L).*Field);
    return 1;
}
int pointNew(lua_State* L) {
    const int count = lua_gettop(L);
    if (count != 0 && count != 1 && count != 3)
        rawError(L, "Trying to create a Path2DControlPoint with wrong number of arguments");
    ControlPoint p;
    UDim2* fields[] = {&p.position, &p.left, &p.right};
    for (int i = 0; i < count; ++i)
        *fields[i] = checkUD<UDim2>(L, i + 1, kTagUDim2, "UDim2");
    pushControlPoint(L, p);
    return 1;
}
int pointNewIndex(lua_State* L) {
    ControlPoint& p = point(L);
    const std::string_view name = textKey(L, 2);
    UDim2* field = name == "Position" ? &p.position : name == "LeftTangent" ? &p.left : name == "RightTangent" ? &p.right : nullptr;
    if (!field)
        rawError(L, std::string(name.substr(0, 1024)) + " is not a valid member of Path2DControlPoint");
    *field = checkUD<UDim2>(L, 3, kTagUDim2, "UDim2");
    return 0;
}
int pointString(lua_State* L) {
    const ControlPoint& p = point(L);
    return retString(L, "Path2DControlPoint { Position = " + toString(Variant(p.position)) + ", LeftTangent = " +
                            toString(Variant(p.left)) + ", RightTangent = " + toString(Variant(p.right)) + " }");
}
int pointEq(lua_State* L) {
    const ControlPoint* a = testControlPoint(L, 1);
    const ControlPoint* b = testControlPoint(L, 2);
    lua_pushboolean(L, a && b && std::memcmp(a, b, sizeof(ControlPoint)) == 0);
    return 1;
}

// by Prostone
}

const CurveKey* testCurveKey(lua_State* L, int idx, CurveKind kind) {
    return testUD<CurveKey>(L, idx, tagOf(kind));
}
const ControlPoint* testControlPoint(lua_State* L, int idx) {
    return testUD<ControlPoint>(L, idx, kTagPath2DControlPoint);
}
void pushCurveKey(lua_State* L, CurveKind kind, const CurveKey& key) {
    pushUD(L, tagOf(kind), key);
    if (size_t bytes = ownedBytes(key.value))
        charge(L, -1, 1, bytes);
}
void pushControlPoint(lua_State* L, const ControlPoint& point) {
    pushUD(L, kTagPath2DControlPoint, point);
}

std::string curveTypeRepr(lua_State* L, int idx) {
    if (const ControlPoint* p = testControlPoint(L, idx)) {
        std::string out = "Path2DControlPoint.new(" + repr(Variant(p->position));
        const UDim2 none;
        if (std::memcmp(&p->left, &none, sizeof none) != 0 || std::memcmp(&p->right, &none, sizeof none) != 0)
            out += ", " + repr(Variant(p->left)) + ", " + repr(Variant(p->right));
        return out + ")";
    }
    for (CurveKind kind : {CurveKind::Float, CurveKind::Rotation, CurveKind::Value}) {
        const CurveKey* k = testCurveKey(L, idx, kind);
        if (!k)
            continue;
        std::string out = std::string(nameOf(kind)) + ".new(" + repr(Variant(double(k->time))) + ", " + repr(k->value) +
                          ", Enum.KeyInterpolationMode." + modeName(k->interpolation) + ")";
        const std::optional<float> fresh = kind == CurveKind::Rotation ? std::optional<float>(0.0f) : std::nullopt;
        std::string separator = " with ";
        const std::pair<const char*, std::optional<float>> tangents[] = {{"LeftTangent", k->leftTangent}, {"RightTangent", k->rightTangent}};
        for (const auto& [name, tangent] : tangents)
            if (tangent != fresh) {
                out += separator + name + " = " + (tangent ? repr(Variant(double(*tangent))) : "nil");
                separator = ", ";
            }
        return out;
    }
    return {};
}

void openCurveTypes(lua_State* L, int env) {
    static const Member props[] = {{"Position", pointField<&ControlPoint::position>},
        {"LeftTangent", pointField<&ControlPoint::left>}, {"RightTangent", pointField<&ControlPoint::right>}};
    static const TypeDef def{.tag = kTagPath2DControlPoint, .name = "Path2DControlPoint", .props = props, .eq = pointEq,
        .tostring = pointString, .newindex = pointNewIndex, .quoted = true};
    registerType(L, def);
    static const Member functions[] = {{"new", pointNew}};
    beginLib(L, functions);
    endLib(L, env, "Path2DControlPoint");

// made by Prostone - leakd.fr
    registerKey<CurveKind::Float>(L, env);
    registerKey<CurveKind::Rotation>(L, env);
    registerKey<CurveKind::Value>(L, env);
}

bool copyCurveType(lua_State* L, int idx) {
    if (const ControlPoint* point = testUD<ControlPoint>(L, idx, kTagPath2DControlPoint)) {
        pushUD(L, kTagPath2DControlPoint, ControlPoint(*point));
        return true;
    }
    for (CurveKind kind : {CurveKind::Float, CurveKind::Value})
        if (const auto* key = testCurveKey(L, idx, kind)) {
            pushCurveKey(L, kind, *key);
            return true;
        }
    return false;
}

}
