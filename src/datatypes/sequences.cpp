// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace rbx::dt {
namespace {

constexpr int kMaxKeypoints = 20;

template <class T>
T& get(lua_State* L, int tag, const char* name) {
    return checkUD<T>(L, 1, tag, name);
}
template <class T>
int ret(lua_State* L, int tag, T value) {
    pushUD(L, tag, std::move(value));
    return 1;
}
int retColor(lua_State* L, Color3 c) { return ret(L, kTagColor3, c); }

template <class T, int Tag>
int toStringMeta(lua_State* L) {
    if (const T* v = testUD<T>(L, 1, Tag)) {
        std::string s = toString(Variant(*v));
        lua_pushlstring(L, s.data(), s.size());
        return 1;
    }
    luaL_typeerrorL(L, 1, "userdata");
}

NumberRange& range(lua_State* L) { return get<NumberRange>(L, kTagNumberRange, "NumberRange"); }
int rangeMin(lua_State* L) { return lua_pushnumber(L, range(L).min), 1; }
int rangeMax(lua_State* L) { return lua_pushnumber(L, range(L).max), 1; }
int rangeNew(lua_State* L) {
    float low = float(luaL_checknumber(L, 1));
    float high = lua_isnumber(L, 2) ? float(lua_tonumber(L, 2)) : low;
    if (high < low)
        rawError(L, "NumberRange: invalid range");
    return ret(L, kTagNumberRange, NumberRange{low, high});
}
int rangeEq(lua_State* L) {
    const NumberRange* a = testUD<NumberRange>(L, 1, kTagNumberRange);
    const NumberRange* b = testUD<NumberRange>(L, 2, kTagNumberRange);
    lua_pushboolean(L, a && b && a->min == b->min && a->max == b->max);
    return 1;
}

// Discord: prostone_hel - leakd.fr
NumberSequenceKeypoint& nkp(lua_State* L) {
    return get<NumberSequenceKeypoint>(L, kTagNumberSequenceKeypoint, "NumberSequenceKeypoint");
}
int nkpTime(lua_State* L) { return lua_pushnumber(L, nkp(L).time), 1; }
int nkpValue(lua_State* L) { return lua_pushnumber(L, nkp(L).value), 1; }
int nkpEnvelope(lua_State* L) { return lua_pushnumber(L, nkp(L).envelope), 1; }
int nkpNew(lua_State* L) {
    NumberSequenceKeypoint k;
    k.time = float(luaL_checknumber(L, 1));
    k.value = float(luaL_checknumber(L, 2));
    k.envelope = lua_gettop(L) >= 3 ? float(luaL_checknumber(L, 3)) : 0.0f;
    return ret(L, kTagNumberSequenceKeypoint, k);
}
bool same(const NumberSequenceKeypoint& a, const NumberSequenceKeypoint& b) {
    return a.time == b.time && a.value == b.value && a.envelope == b.envelope;
}
bool same(const ColorSequenceKeypoint& a, const ColorSequenceKeypoint& b) {
    return a.time == b.time && a.value.r == b.value.r && a.value.g == b.value.g && a.value.b == b.value.b;
}
template <class T, int Tag>
int keypointEq(lua_State* L) {
    const T* a = testUD<T>(L, 1, Tag);
    const T* b = testUD<T>(L, 2, Tag);
    lua_pushboolean(L, a && b && same(*a, *b));
    return 1;
}

ColorSequenceKeypoint& ckp(lua_State* L) {
    return get<ColorSequenceKeypoint>(L, kTagColorSequenceKeypoint, "ColorSequenceKeypoint");
}
int ckpTime(lua_State* L) { return lua_pushnumber(L, ckp(L).time), 1; }
int ckpValue(lua_State* L) { return retColor(L, ckp(L).value); }
int ckpNew(lua_State* L) {
    ColorSequenceKeypoint k;
    k.time = float(luaL_checknumber(L, 1));
    const Color3* c = testUD<Color3>(L, 2, kTagColor3);
    if (!c)
        rawError(L, "could not parse arg #2 to ColorSequenceKeypoint.new(), Color3 expected.");
    k.value = *c;
    return ret(L, kTagColorSequenceKeypoint, k);
}

template <class T, int Tag>
void readKeypoints(lua_State* L, std::vector<T>& out, const std::string& type, const std::string& keypointType,
    const char* period) {
    int count = lua_objlen(L, 1);
    if (count > kMaxKeypoints)
        rawError(L, type + ".new(): table is too long.");
    T items[kMaxKeypoints];
    for (int i = 0; i < count; ++i) {
        lua_rawgeti(L, 1, i + 1);
        const T* k = testUD<T>(L, -1, Tag);
        if (!k)
            rawError(L, type + ".new(): expected '" + keypointType + "' at index " + std::to_string(i + 1) + period);
        items[i] = *k;
        lua_pop(L, 1);
    }
    if (count < 2)
        rawError(L, type + ": requires at least 2 keypoints");
    for (int i = 0; i < count; ++i) {
        if (std::isnan(items[i].time))
            rawError(L, type + ": time must be a valid number");
        if constexpr (std::is_same_v<T, NumberSequenceKeypoint>) {
            if (items[i].envelope < 0)
                rawError(L, type + ": envelope must be non-negative");
        } else {
            const Color3& c = items[i].value;
            if (std::min({c.r, c.g, c.b}) < 0 || std::max({c.r, c.g, c.b}) > 1)
                rawError(L, type + ": color value out of range");
        }
    }
    for (int i = 1; i < count; ++i)
        if (items[i].time < items[i - 1].time)
            rawError(L, type + ": all keypoints must be ordered by time");
    if (items[0].time != 0)
        rawError(L, type + " must start at time=0.0");
    if (items[count - 1].time != 1)
        rawError(L, type + " must end at time=1.0");
    out.assign(items, items + count);
}

// by LeakD - leakd.fr
NumberSequence& numberSequence(lua_State* L) { return get<NumberSequence>(L, kTagNumberSequence, "NumberSequence"); }
ColorSequence& colorSequence(lua_State* L) { return get<ColorSequence>(L, kTagColorSequence, "ColorSequence"); }

template <class T>
void pushKeypoints(lua_State* L, const std::vector<T>& list, int tag) {
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        pushUD(L, tag, list[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
}
int numberKeypoints(lua_State* L) {
    pushKeypoints(L, numberSequence(L).keypoints, kTagNumberSequenceKeypoint);
    return 1;
}
int colorKeypoints(lua_State* L) {
    pushKeypoints(L, colorSequence(L).keypoints, kTagColorSequenceKeypoint);
    return 1;
}

int numberSequenceNew(lua_State* L) {
    NumberSequence seq;
    if (lua_istable(L, 1)) {
        readKeypoints<NumberSequenceKeypoint, kTagNumberSequenceKeypoint>(L, seq.keypoints, "NumberSequence",
            "NumberSequenceKeypoint", "");
    } else if (lua_isnumber(L, 1)) {
        auto value = [L](int i) {
            const float v = float(lua_tonumber(L, i));
            return v > 1e22f ? 1e22f : v < -1e22f ? -1e22f : v;
        };
        if (!lua_isnoneornil(L, 2) && lua_type(L, 2) != LUA_TNUMBER)
            rawError(L, "NumberSequence.new() arg #2: Number expected.");
        float a = value(1);
        float b = lua_isnumber(L, 2) ? value(2) : a;
        seq.keypoints = {{0, a, 0}, {1, b, 0}};
    } else {
        rawError(L, "NumberSequence.new(): table of NumberSequenceKeypoints expected.");
    }
    size_t bytes = seq.keypoints.size() * sizeof(NumberSequenceKeypoint);
    ret(L, kTagNumberSequence, std::move(seq));
    charge(L, -1, 1, bytes);
    return 1;
}

int colorSequenceNew(lua_State* L) {
    ColorSequence seq;
    if (lua_istable(L, 1)) {
        readKeypoints<ColorSequenceKeypoint, kTagColorSequenceKeypoint>(L, seq.keypoints, "ColorSequence",
            "ColorSequenceKeypoint", ".");
    } else if (const Color3* a = testUD<Color3>(L, 1, kTagColor3)) {
        auto cut = [](float x) { return x > 1 ? 1 : x < 0 ? 0 : x; };
        auto shown = [cut](const Color3& c) { return Color3{cut(c.r), cut(c.g), cut(c.b)}; };
        const Color3* b = testUD<Color3>(L, 2, kTagColor3);
        seq.keypoints = {{0, shown(*a)}, {1, shown(b ? *b : *a)}};
    } else {
        rawError(L, "ColorSequence.new(): table expected.");
    }
    size_t bytes = seq.keypoints.size() * sizeof(ColorSequenceKeypoint);
    ret(L, kTagColorSequence, std::move(seq));
    charge(L, -1, 1, bytes);
    return 1;
}

// leakd.fr
template <class S, int Tag>
int sequenceEq(lua_State* L) {
    const S* a = testUD<S>(L, 1, Tag);
    const S* b = testUD<S>(L, 2, Tag);
    bool equal = a && b && a->keypoints.size() == b->keypoints.size();
    for (size_t i = 0; equal && i < a->keypoints.size(); ++i)
        equal = same(a->keypoints[i], b->keypoints[i]);
    lua_pushboolean(L, equal);
    return 1;
}

const Member kRangeProps[] = {{"Min", rangeMin}, {"Max", rangeMax}};
const Member kNkpProps[] = {{"Time", nkpTime}, {"Value", nkpValue}, {"Envelope", nkpEnvelope}};
const Member kCkpProps[] = {{"Time", ckpTime}, {"Value", ckpValue}};
const Member kNsProps[] = {{"Keypoints", numberKeypoints}};
const Member kCsProps[] = {{"Keypoints", colorKeypoints}};

}

void openSequences(lua_State* L, int env) {
    static const TypeDef rangeDef{.tag = kTagNumberRange, .name = "NumberRange", .props = kRangeProps, .eq = rangeEq,
        .tostring = toStringMeta<NumberRange, kTagNumberRange>, .quoted = true};
    static const TypeDef nkpDef{.tag = kTagNumberSequenceKeypoint, .name = "NumberSequenceKeypoint", .props = kNkpProps,
        .eq = keypointEq<NumberSequenceKeypoint, kTagNumberSequenceKeypoint>,
        .tostring = toStringMeta<NumberSequenceKeypoint, kTagNumberSequenceKeypoint>, .quoted = true};
    static const TypeDef ckpDef{.tag = kTagColorSequenceKeypoint, .name = "ColorSequenceKeypoint", .props = kCkpProps,
        .eq = keypointEq<ColorSequenceKeypoint, kTagColorSequenceKeypoint>,
        .tostring = toStringMeta<ColorSequenceKeypoint, kTagColorSequenceKeypoint>, .quoted = true};
    static const TypeDef nsDef{.tag = kTagNumberSequence, .name = "NumberSequence", .props = kNsProps,
        .eq = sequenceEq<NumberSequence, kTagNumberSequence>,
        .tostring = toStringMeta<NumberSequence, kTagNumberSequence>, .dtor = destroyUD<NumberSequence>, .quoted = true};
    static const TypeDef csDef{.tag = kTagColorSequence, .name = "ColorSequence", .props = kCsProps,
        .eq = sequenceEq<ColorSequence, kTagColorSequence>,
        .tostring = toStringMeta<ColorSequence, kTagColorSequence>, .dtor = destroyUD<ColorSequence>, .quoted = true};
    for (const TypeDef* def : {&rangeDef, &nkpDef, &ckpDef, &nsDef, &csDef})
        registerType(L, *def);

    const std::pair<const char*, lua_CFunction> libs[] = {{"NumberRange", rangeNew}, {"NumberSequenceKeypoint", nkpNew},
        {"ColorSequenceKeypoint", ckpNew}, {"NumberSequence", numberSequenceNew}, {"ColorSequence", colorSequenceNew}};
    for (const auto& [name, fn] : libs) {
        const Member functions[] = {{"new", fn}};
        beginLib(L, functions);
        endLib(L, env, name);
    }
}

// by Prostone
}
