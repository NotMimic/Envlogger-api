// LeakD Env Logger - by Prostone - leakd.fr
#include "core/client_crt.h"
#include "datatypes/curve_types.h"
#include "engine/services/byte_writer.h"
#include "engine/services/common.h"
#include "engine/services/memory_charge.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
namespace {

namespace math = dt::math;
using dt::CurveKey;
using dt::CurveKind;

enum Mode { kConstant, kLinear, kCubic };

constexpr int kTicksPerSecond = 2400;

struct Slopes {
    float left = 0, right = 0;
};

struct Key {
    int32_t ticks = 0;
    int interpolation = kConstant;
    float value = 0;
    math::Quat rotation;
    std::optional<float> left, right;
    Slopes slopes;
    float time() const { return float(ticks) / float(kTicksPerSecond); }
};
struct Marker {
    int32_t ticks = 0;
    std::string value;
    float time() const { return float(ticks) / float(kTicksPerSecond); }
};
template <class T>
struct TimedList {
    std::vector<T> items;
    MemoryCharge charge;
};
using KeyList = TimedList<Key>;
using MarkerList = TimedList<Marker>;

// by LeakD - leakd.fr
int32_t toTicks(float time) {
    const float ticks = std::round(time * float(kTicksPerSecond));
    return std::abs(ticks) < 9e18f ? int32_t(uint32_t(uint64_t(int64_t(ticks)))) : 0;
}

template <class T>
std::pair<bool, int> insertByTime(std::vector<T>& list, T item) {
    auto at = std::lower_bound(list.begin(), list.end(), item.ticks, [](const T& k, int32_t t) { return k.ticks < t; });
    const int index = int(at - list.begin());
    if (at != list.end() && at->ticks == item.ticks) {
        *at = std::move(item);
        return {false, index};
    }
    list.insert(at, std::move(item));
    return {true, index};
}

int pushInserted(lua_State* L, const std::pair<bool, int>& result) {
    lua_createtable(L, 2, 0);
    lua_pushboolean(L, result.first);
    lua_rawseti(L, -2, 1);
    lua_pushinteger(L, result.second);
    lua_rawseti(L, -2, 2);
    return 1;
}

int checkInt(lua_State* L, int idx) {
    const double n = std::round(checkNumber(L, idx, "int"));
    return n >= -2147483648.0 && n < 2147483648.0 ? int(n) : INT32_MIN;
}

template <class T>
int removeRange(lua_State* L, std::vector<T>& list) {
    const int start = checkInt(L, 2), count = lua_isnoneornil(L, 3) ? 1 : checkInt(L, 3);
    if (start < 1)
        raiseError(L, "Invalid argument provided: startingIndex.");
    int removed = 0;
    if (size_t(start) <= list.size() && count > 0) {
        removed = std::min(count, int(list.size()) - (start - 1));
        list.erase(list.begin() + (start - 1), list.begin() + (start - 1) + removed);
    }
    lua_pushinteger(L, removed);
    return 1;
}

// leakd.fr
[[noreturn]] void indexError(lua_State* L, const char* className) {
    raiseError(L, std::string(className) + " index is out of range");
}

template <class T>
void getLength(lua_State* L, const InstanceRef& curve) {
    lua_pushinteger(L, int(stateOf<TimedList<T>>(curve).items.size()));
}

int keysUpTo(const std::vector<Key>& keys, float time) {
    return int(std::upper_bound(keys.begin(), keys.end(), time, [](float t, const Key& k) { return t < k.time(); }) - keys.begin());
}

float hermite(float p0, float m0, float p1, float m1, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * p1 + (t3 - t2) * m1;
}

float ownSlope(const std::vector<Key>& keys, size_t i) {
    const Key& key = keys[i];
    auto slope = [](const Key& a, const Key& b) { return (b.value - a.value) / (b.time() - a.time()); };
    if (i + 1 >= keys.size() || key.interpolation == kConstant)
        return 0;
    const Key& after = keys[i + 1];
    if (key.interpolation == kLinear)
        return slope(key, after);
    if (i == 0 || keys[i - 1].interpolation == kConstant)
        return 0;
    const Key& before = keys[i - 1];
    if (before.interpolation == kLinear)
        return slope(before, key);
    const float sum = slope(before, key) + slope(key, after);
    if (!((key.value - before.value) * (after.value - key.value) > 0))
        return 0 * sum;
    const float risen = (key.value - before.value) / (after.value - before.value);
    return std::min(0.5f, 2 * std::min(risen, 1 - risen)) * sum;
}
Slopes slopesAt(const std::vector<Key>& keys, size_t i) {
    const Key& key = keys[i];
    if (key.left && key.right)
        return {*key.left, *key.right};
    const float both = key.right ? *key.right : key.left ? (i == 0 ? 0.0f : *key.left) : ownSlope(keys, i);
    return {both, both};
}
void refreshSlopes(std::vector<Key>& keys, size_t first, size_t last) {
    for (size_t i = first; i <= last && i < keys.size(); ++i)
        keys[i].slopes = slopesAt(keys, i);
}

// by Prostone
float sampleFloat(const std::vector<Key>& keys, float time) {
    const int upTo = keysUpTo(keys, time);
    if (upTo == 0)
        return keys.front().value;
    const size_t i = size_t(upTo) - 1;
    const Key& left = keys[i];
    if (i + 1 == keys.size() || left.interpolation == kConstant)
        return left.value;
    const Key& right = keys[i + 1];
    const float duration = right.time() - left.time();
    const float t = (time - left.time()) / duration;
    if (left.interpolation == kLinear)
        return left.value * (1 - t) + right.value * t;
    return hermite(left.value, left.slopes.right * duration, right.value, right.slopes.left * duration, t);
}

math::Quat slerp(const math::Quat& p, math::Quat q, float t) {
    float c = (p.x * q.x + p.y * q.y) + (p.z * q.z + p.w * q.w);
    if (c < 0) {
        q = {-q.x, -q.y, -q.z, -q.w};
        c = -c;
    }
    float s0 = 1.0f - t, s1 = t;
    const bool close = !(c <= 0.99981f);
    if (!close) {
        const float theta = crt::acos(c);
        const float inv = 1.0f / std::sqrt(1.0f - c * c);
        s0 = std::sin((1.0f - t) * theta) * inv;
        s1 = std::sin(t * theta) * inv;
    }
    const math::Quat r{p.x * s0 + q.x * s1, p.y * s0 + q.y * s1, p.z * s0 + q.z * s1, p.w * s0 + q.w * s1};
    return close ? math::normalized(r) : r;
}

math::Quat sampleRotation(const std::vector<Key>& keys, float time) {
    const int upTo = keysUpTo(keys, time);
    if (upTo == 0)
        return keys.front().rotation;
    const Key& left = keys[size_t(upTo) - 1];
    if (size_t(upTo) == keys.size() || left.interpolation == kConstant)
        return left.rotation;
    const Key& right = keys[size_t(upTo)];
    const float duration = right.time() - left.time();
    float t = (time - left.time()) / duration;
    if (t == 0)
        return left.rotation;
    if (left.interpolation == kCubic)
        t = hermite(0, left.right.value_or(0) * duration, 1, right.left.value_or(0) * duration, t);
    return slerp(left.rotation, right.rotation, t);
}

// made by Prostone - leakd.fr
Key storedKey(const CurveKey& given) {
    Key key;
    key.ticks = toTicks(given.time);
    key.interpolation = given.interpolation;
    if (const double* v = std::get_if<double>(&given.value))
        key.value = float(*v);
    key.rotation = given.rotation;
    key.left = given.leftTangent;
    key.right = given.rightTangent;
    return key;
}

template <CurveKind Kind>
struct Curve {
    static constexpr bool kFloat = Kind == CurveKind::Float;
    static constexpr const char* kName = kFloat ? "FloatCurve" : "RotationCurve";

    static std::vector<Key>& keysOf(lua_State* L) { return stateOf<KeyList>(self(L)).items; }

    static void pushKey(lua_State* L, const Key& key) {
        CurveKey out;
        out.time = key.time();
        out.interpolation = key.interpolation;
        out.rotation = key.rotation;
        if (kFloat)
            out.value = double(key.value);
        else
            out.value = CFrame{{}, math::quatMatrix(key.rotation)};
        out.leftTangent = key.left;
        out.rightTangent = key.right;
        dt::pushCurveKey(L, Kind, out);
    }

    static int insertKey(lua_State* L) {
        if (lua_isnoneornil(L, 2))
            missingArgument(L, 1);
        const CurveKey* key = dt::testCurveKey(L, 2, Kind);
        if (!key)
            castError(L, 2, kFloat ? "FloatCurveKey" : "RotationCurveKey");
        KeyList& state = stateOf<KeyList>(self(L));
        state.charge.set(L, (state.items.size() + 1) * sizeof(Key));
        const std::pair<bool, int> placed = insertByTime(state.items, storedKey(*key));
        if (kFloat)
            refreshSlopes(state.items, size_t(std::max(0, placed.second - 1)), size_t(placed.second) + 1);
        return pushInserted(L, placed);
    }

// LeakD Env Logger
    static int setKeys(lua_State* L) {
        if (lua_isnoneornil(L, 2))
            missingArgument(L, 1);
        if (!lua_istable(L, 2) || castName(L, 2) == "Dictionary")
            castError(L, 2, "Array");
        KeyList& state = stateOf<KeyList>(self(L));
        std::vector<Key> keys;
        const int count = lua_objlen(L, 2);
        state.charge.set(L, (state.items.size() + size_t(count) * 2) * sizeof(Key));
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, 2, i);
            const CurveKey* key = dt::testCurveKey(L, -1, Kind);
            if (!key || !kFloat) {
                state.charge.set(L, state.items.size() * sizeof(Key));
                raiseError(L, "Variant cast failed");
            }
            keys.push_back(storedKey(*key));
            lua_pop(L, 1);
        }
        std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.ticks < b.ticks; });
        keys.erase(std::unique(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.ticks == b.ticks; }), keys.end());
        refreshSlopes(keys, 0, keys.size());
        state.charge.set(L, keys.size() * sizeof(Key));
        state.items = std::move(keys);
        lua_pushinteger(L, int(state.items.size()));
        return 1;
    }

    static int getKeys(lua_State* L) {
        const InstanceRef curve = self(L);
        const std::vector<Key>& keys = stateOf<KeyList>(curve).items;
        lua_createtable(L, int(keys.size()), 0);
        for (size_t i = 0; i < keys.size(); ++i) {
            pushKey(L, keys[i]);
            lua_rawseti(L, -2, int(i + 1));
        }
        return 1;
    }

    static int getKeyAtIndex(lua_State* L) {
        const std::vector<Key>& keys = keysOf(L);
        int index = checkInt(L, 2);
        if (!kFloat && index > INT32_MIN)
            --index;
        if (index < 1 || size_t(index) > keys.size())
            indexError(L, kName);
        pushKey(L, keys[size_t(index) - 1]);
        return 1;
    }

// by LeakD
    static int getKeyIndicesAtTime(lua_State* L) {
        const float time = float(checkNumber(L, 2));
        const std::vector<Key>& keys = keysOf(L);
        const int size = int(keys.size());
        const int first = size == 0 ? 0 : std::clamp(keysUpTo(keys, time), 1, std::max(1, size - 1));
        lua_createtable(L, 2, 0);
        lua_pushinteger(L, first);
        lua_rawseti(L, -2, 1);
        lua_pushinteger(L, std::min(first + 1, size));
        lua_rawseti(L, -2, 2);
        return 1;
    }

    static int getValueAtTime(lua_State* L) {
        const float time = float(checkNumber(L, 2));
        const std::vector<Key>& keys = keysOf(L);
        if (keys.empty())
            lua_pushnil(L);
        else if (kFloat)
            lua_pushnumber(L, sampleFloat(keys, time));
        else
            dt::push(L, CFrame{{}, math::quatMatrix(sampleRotation(keys, time))});
        return 1;
    }

    static int removeKeyAtIndex(lua_State* L) { return removeRange(L, keysOf(L)); }

    static void open() {
        registerMethod(kName, "InsertKey", insertKey);
        registerMethod(kName, "SetKeys", setKeys);
        registerMethod(kName, "GetKeys", getKeys);
        registerMethod(kName, "GetKeyAtIndex", getKeyAtIndex);
        registerMethod(kName, "GetKeyIndicesAtTime", getKeyIndicesAtTime);
        registerMethod(kName, "GetValueAtTime", getValueAtTime);
        registerMethod(kName, "RemoveKeyAtIndex", removeKeyAtIndex);
        registerProperty(kName, "Length", getLength<Key>, nullptr);
        registerStateCopy(kName, copyState<KeyList>);
    }
};

template <class T>
std::string withTimes(ByteWriter& out, const std::vector<T>& list) {
    out.integer(1).integer(int(list.size()));
    for (const T& item : list)
        out.integer(item.ticks);
    return out.take();
}

// Discord: prostone_hel - leakd.fr
std::string floatBytes(const InstanceRef& curve) {
    const std::vector<Key>& keys = stateOf<KeyList>(curve).items;
    ByteWriter out;
    out.integer(2).integer(int(keys.size()));
    for (size_t i = 0; i < keys.size(); ++i) {
        const Slopes& slopes = keys[i].slopes;
        out.byte(keys[i].interpolation).byte((keys[i].left ? 1 : 0) | (keys[i].right ? 2 : 0));
        out.number(keys[i].value).number(slopes.left).number(slopes.right);
    }
    return withTimes(out, keys);
}

std::string rotationBytes(const InstanceRef& curve) {
    const std::vector<Key>& keys = stateOf<KeyList>(curve).items;
    ByteWriter out;
    out.integer(1).integer(int(keys.size()));
    for (const Key& key : keys) {
        out.byte(key.interpolation | (key.left ? 4 : 0) | (key.right ? 8 : 0));
        out.number(key.rotation.x).number(key.rotation.y).number(key.rotation.z).number(key.rotation.w);
        out.number(key.left.value_or(0)).number(key.right.value_or(0));
    }
    return withTimes(out, keys);
}

std::string valueBytes(const InstanceRef&) {
    ByteWriter out;
    out.integer(2).integer(0);
    return withTimes(out, std::vector<Key>{});
}

std::string markerBytes(const InstanceRef& curve) {
    const std::vector<Marker>& markers = stateOf<MarkerList>(curve).items;
    ByteWriter out;
    out.integer(2).integer(int(markers.size()));
    for (const Marker& marker : markers)
        out.text(marker.value);
    return withTimes(out, markers);
}

int valueInsertKey(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!dt::testCurveKey(L, 2, CurveKind::Value))
        castError(L, 2, "ValueCurveKey");
    lua_newtable(L);
    return 1;
}
int valueSetKeys(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2) || castName(L, 2) == "Dictionary")
        castError(L, 2, "Array");
    lua_pushinteger(L, 0);
    return 1;
}
int valueInsertKeyValue(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    checkNumber(L, 2);
    lua_newtable(L);
    return 1;
}
int noKeys(lua_State* L) {
    lua_newtable(L);
    return 1;
}
int valueKeyAtIndex(lua_State* L) {
    checkInt(L, 2);
    dt::pushCurveKey(L, CurveKind::Value, {});
    return 1;
}
int valueIndicesAtTime(lua_State* L) {
    checkNumber(L, 2);
    lua_newtable(L);
    return 1;
}
int noValueAtTime(lua_State* L) {
    checkNumber(L, 2);
    lua_pushnil(L);
    return 1;
}
int valueRemoveKey(lua_State* L) {
    checkInt(L, 2);
    lua_pushinteger(L, 0);
    return 1;
}

// by LeakD - leakd.fr
void pushMarker(lua_State* L, const Marker& marker) {
    lua_createtable(L, 0, 2);
    lua_pushnumber(L, marker.time());
    lua_setfield(L, -2, "Time");
    lua_pushlstring(L, marker.value.data(), marker.value.size());
    lua_setfield(L, -2, "Value");
}

int insertMarker(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    Marker marker{toTicks(float(checkNumber(L, 2))), checkString(L, 3)};
    if (marker.value.size() > 64)
        raiseError(L, "Invalid marker passed to InsertMarkerAtTime, max string size is 64");
    MarkerList& state = stateOf<MarkerList>(self(L));
    state.charge.set(L, (state.items.size() + 1) * (sizeof(Marker) + 64));
    return pushInserted(L, insertByTime(state.items, std::move(marker)));
}

int getMarkers(lua_State* L) {
    const InstanceRef curve = self(L);
    const std::vector<Marker>& markers = stateOf<MarkerList>(curve).items;
    lua_createtable(L, int(markers.size()), 0);
    for (size_t i = 0; i < markers.size(); ++i) {
        pushMarker(L, markers[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

int getMarkerAtIndex(lua_State* L) {
    const std::vector<Marker>& markers = stateOf<MarkerList>(self(L)).items;
    const int index = checkInt(L, 2);
    if (index < 1 || size_t(index) > markers.size())
        indexError(L, "MarkerCurve");
    pushMarker(L, markers[size_t(index) - 1]);
    return 1;
}

int removeMarkerAtIndex(lua_State* L) {
    return removeRange(L, stateOf<MarkerList>(self(L)).items);
}

InstanceRef channel(const Instance& group, std::string_view name) {
    for (const InstanceRef& child : group.children)
        if (child->name == name && child->isA("FloatCurve"))
            return child;
    return nullptr;
}

// leakd.fr
InstanceRef channelOrNew(lua_State* L, const InstanceRef& group, const char* name) {
    if (InstanceRef found = channel(*group, name))
        return found;
    InstanceRef made = make(envOf(L), nullptr, "FloatCurve", name);
    setParent(L, made, group);
    return made;
}

std::optional<float> channelAt(const Instance& group, std::string_view name, float time) {
    const InstanceRef curve = channel(group, name);
    if (!curve)
        return std::nullopt;
    const std::vector<Key>& keys = stateOf<KeyList>(curve).items;
    return keys.empty() ? std::nullopt : std::optional<float>(sampleFloat(keys, time));
}

constexpr const char* kAxes[] = {"X", "Y", "Z"};

template <int Axis>
int axisCurve(lua_State* L) {
    pushInstance(L, channelOrNew(L, self(L), kAxes[Axis]));
    return 1;
}

int axesAtTime(lua_State* L) {
    const float time = float(checkNumber(L, 2));
    const InstanceRef group = self(L);
    lua_createtable(L, 3, 0);
    for (int i = 0; i < 3; ++i)
        if (std::optional<float> value = channelAt(*group, kAxes[i], time)) {
            lua_pushnumber(L, *value);
            lua_rawseti(L, -2, i + 1);
        }
    return 1;
}

int rotationAtTime(lua_State* L) {
    const float time = float(checkNumber(L, 2));
    const InstanceRef group = self(L);
    float angles[3];
    for (int i = 0; i < 3; ++i)
        angles[i] = channelAt(*group, kAxes[i], time).value_or(0);
    dt::push(L, CFrame{{}, math::fromEuler(angles[0], angles[1], angles[2], std::max(0, enumNumber(*group, "RotationOrder")))});
    return 1;
}

// by Prostone
int noComponents(lua_State* L) {
    lua_newtable(L);
    return 1;
}

void getAnimationLength(lua_State* L, const InstanceRef& animation) {
    std::vector<InstanceRef> below;
    animation->collectDescendants(below);
    float length = 0;
    for (const InstanceRef& inst : below) {
        if (inst->isA("MarkerCurve")) {
            const std::vector<Marker>& markers = stateOf<MarkerList>(inst).items;
            length = std::max(length, markers.empty() ? 0.0f : markers.back().time());
        } else if (inst->isA("FloatCurve") || inst->isA("RotationCurve")) {
            const std::vector<Key>& keys = stateOf<KeyList>(inst).items;
            length = std::max(length, keys.empty() ? 0.0f : keys.back().time());
        }
    }
    lua_pushnumber(L, length);
}

}

void openCurves() {
    Curve<CurveKind::Float>::open();
    Curve<CurveKind::Rotation>::open();
    registerStoredBytes("FloatCurve", "ValuesAndTimes", floatBytes);
    registerStoredBytes("RotationCurve", "ValuesAndTimes", rotationBytes);
    registerStoredBytes("ValueCurve", "ValuesAndTimes", valueBytes);
    registerStoredBytes("MarkerCurve", "ValuesAndTimes", markerBytes);

    registerMethod("ValueCurve", "InsertKey", valueInsertKey);
    registerMethod("ValueCurve", "InsertKeyValue", valueInsertKeyValue);
    registerMethod("ValueCurve", "SetKeys", valueSetKeys);
    registerMethod("ValueCurve", "GetKeys", noKeys);
    registerMethod("ValueCurve", "GetKeyAtIndex", valueKeyAtIndex);
    registerMethod("ValueCurve", "GetKeyIndicesAtTime", valueIndicesAtTime);
    registerMethod("ValueCurve", "GetValueAtTime", noValueAtTime);
    registerMethod("ValueCurve", "RemoveKeyAtIndex", valueRemoveKey);
    registerProperty(
        "ValueCurve", "Length", [](lua_State* L, const InstanceRef&) { lua_pushinteger(L, 0); }, nullptr);
    registerProperty(
        "ValueCurve", "ValueType", [](lua_State* L, const InstanceRef&) { lua_pushstring(L, "nil"); }, nullptr);

    registerMethod("MarkerCurve", "InsertMarkerAtTime", insertMarker);
    registerMethod("MarkerCurve", "GetMarkers", getMarkers);
    registerMethod("MarkerCurve", "GetMarkerAtIndex", getMarkerAtIndex);
    registerMethod("MarkerCurve", "RemoveMarkerAtIndex", removeMarkerAtIndex);
    registerProperty("MarkerCurve", "Length", getLength<Marker>, nullptr);
    registerStateCopy("MarkerCurve", copyState<MarkerList>);

// made by Prostone - leakd.fr
    for (const char* group : {"Vector3Curve", "EulerRotationCurve"}) {
        registerMethod(group, "X", axisCurve<0>);
        registerMethod(group, "Y", axisCurve<1>);
        registerMethod(group, "Z", axisCurve<2>);
    }
    registerMethod("Vector3Curve", "GetValueAtTime", axesAtTime);
    registerMethod("EulerRotationCurve", "GetAnglesAtTime", axesAtTime);
    registerMethod("EulerRotationCurve", "GetRotationAtTime", rotationAtTime);
    registerMethod("CompositeValueCurve", "GetComponentCurves", noComponents);
    registerMethod("CompositeValueCurve", "GetValueAtTime", noValueAtTime);
    registerProperty("CurveAnimation", "Length", getAnimationLength, nullptr);
}

}
