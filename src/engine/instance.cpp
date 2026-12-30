// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/instance.h"

#include "datatypes/datatypes.h"
#include "engine/effort.h"
#include "engine/engine.h"
#include "engine/env.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/defaults/defaults.h"
#include "engine/scheduler.h"
#include "engine/suppose.h"
#include "engine/services/gui.h"
#include "engine/services/services.h"
#include "core/tags.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <new>
#include <optional>
#include <span>
#include <type_traits>
#include <unordered_map>

namespace rbx {
namespace services {
const Variant* measuredDefault(const api::Class& cls, std::string_view property);
const char* contentTwin(const api::Class& cls, std::string_view property);
std::string parentRefusal(const Instance& inst, const Instance& parent);
void checkYieldable(lua_State* L);
int yieldWith(lua_State* L, double seconds, int nresults);
int finishYield(lua_State* L, int status);
ConnectionRef connectFunction(lua_State* L, const SignalRef& signal, int idx);
void guiBuilt(const Instance& object);
}
void pushSignalAs(lua_State* L, const SignalRef& signal, const char* alias);
std::string_view keptUnder(const api::Class& cls, std::string_view name);
const char* storageKey(const api::Class& cls, const api::Member& member);
std::string_view storageName(std::string_view name);
namespace {

// LeakD Env Logger
char kInstanceCacheKey;
char kObjectMetatableKey;
char kMethodCacheKey;

struct InstanceBox {
    InstanceRef ref;
};

struct MethodImpl {
    lua_CFunction fn;
    lua_Continuation cont;
    bool checked = true;
};
struct PropertyImpl {
    PropertyGetter get;
    PropertySetter set;
};

struct TextHash {
    using is_transparent = void;
    size_t operator()(std::string_view text) const noexcept { return std::hash<std::string_view>{}(text); }
};
template <class T>
using ByName = std::unordered_map<std::string, T, TextHash, std::equal_to<>>;
using NameMap = ByName<MethodImpl>;
using PropMap = ByName<PropertyImpl>;

std::atomic<uint64_t> registrations{0};

std::unordered_map<std::string, NameMap>& methodRegistry() {
    static std::unordered_map<std::string, NameMap> registry;
    return registry;
}

std::unordered_map<std::string, PropMap>& propertyRegistry() {
    static std::unordered_map<std::string, PropMap> registry;
    return registry;
}

struct PropertyEffects {
    PropertyRule rule = nullptr;
    PropertyHook hook = nullptr;
    std::optional<PropertyRange> range;
    const char* events = nullptr;
    Tells when = Tells::Change;
    bool quiet = false;
};
using EffectMap = ByName<PropertyEffects>;
std::unordered_map<std::string, EffectMap>& effectRegistry() {
    static std::unordered_map<std::string, EffectMap> registry;
    return registry;
}

// by LeakD
struct Reading;

struct Known {
    const api::Member* member = nullptr;
    const PropertyImpl* own = nullptr;
    const PropertyImpl* impl = nullptr;
    std::string_view kept;
    PropertyEffects effects;
    const Reading* reading = nullptr;
    bool real = false;
    mutable const ApiDesc* methods[2]{};
    mutable bool asked[2]{};
};

struct Kin {
    std::vector<std::pair<const api::Class*, const NameMap*>> methods;
    std::vector<const PropMap*> properties;
    std::vector<const EffectMap*> effects;
    PropertyHook any = nullptr;
    bool silent = false, valueBase = false;
    bool body = false;
    ByName<Known> names;
};

const Kin& kinOf(const api::Class& cls);
const Known& knownIn(const Kin& kin, const api::Class& cls, std::string_view name);

const Known& known(const api::Class& cls, std::string_view name) {
    struct Place {
        const api::Class* cls = nullptr;
        const Known* found = nullptr;
        std::string_view name;
        uint64_t made = 0;
    };
    thread_local Place places[1024];
    const size_t size = name.size();
    uint64_t first = 0, last = 0;
    if (size >= 8) {
        std::memcpy(&first, name.data(), 8);
        std::memcpy(&last, name.data() + size - 8, 8);
    } else {
        for (const char c : name)
            first = first << 8 | uint8_t(c);
    }
    const uint64_t hash = ((first ^ last * 31 ^ uintptr_t(&cls) >> 3) + size) * 0x9E3779B97F4A7C15ull;
    Place& place = places[hash >> 54];
    const uint64_t now = registrations.load(std::memory_order_acquire);
    if (place.cls == &cls && place.made == now && place.name.size() == size && std::memcmp(place.name.data(), name.data(), size) == 0) {
        ++effort::gCount.looks;
        return *place.found;
    }
    const Kin& kin = kinOf(cls);
    const Known& found = knownIn(kin, cls, name);
    if (found.real)
        place = {&cls, &found, kin.names.find(name)->first, now};
    return found;
}

// Discord: prostone_hel - leakd.fr
PropertyEffects effectsIn(const Kin& kin, std::string_view name) {
    PropertyEffects out;
    for (const EffectMap* registered : kin.effects) {
        auto it = registered->find(name);
        if (it == registered->end())
            continue;
        const PropertyEffects& own = it->second;
        if (!out.rule)
            out.rule = own.rule;
        if (!out.hook)
            out.hook = own.hook;
        if (!out.range)
            out.range = own.range;
        if (!out.events) {
            out.events = own.events;
            out.when = own.when;
        }
        out.quiet = out.quiet || own.quiet;
    }
    return out;
}

bool keepInRange(const PropertyRange& range, Variant& value) {
    bool taken = true;
    auto limit = [&](auto& number) {
        using Number = std::remove_reference_t<decltype(number)>;
        const double v = double(number);
        if (std::isnan(v) && (range.how & kNaNRefused))
            taken = false;
        else if (range.how & kIgnoredOutside)
            taken = taken && !(v < range.low || v > range.high);
        else if (v < range.low || ((range.how & kNaNIsLow) && !(v > range.low)))
            number = Number(range.low);
        else if (v > range.high)
            number = Number(range.high);
    };
    auto each = [&](auto&... numbers) { (limit(numbers), ...); };
    if (auto* v = std::get_if<double>(&value))
        limit(*v);
    else if (auto* v = std::get_if<Vector3>(&value))
        each(v->x, v->y, v->z);
    else if (auto* v = std::get_if<Vector2>(&value))
        each(v->x, v->y);
    else if (auto* v = std::get_if<Color3>(&value))
        each(v->r, v->g, v->b);
    else if (auto* v = std::get_if<NumberRange>(&value))
        each(v->min, v->max);
    else if (auto* v = std::get_if<UDim2>(&value))
        each(v->x.scale, v->x.offset, v->y.scale, v->y.offset);
    return taken;
}

// by LeakD - leakd.fr
EnumValue convertEnumProperty(lua_State* L, int idx, const api::Member& member) {
    const api::Enum* e = api::findEnum(member.type.name);
    const std::string prefix = std::string("Unable to assign property ") + member.name + ". ";
    if (!e)
        raiseError(L, prefix + "EnumItem expected, got " + luaL_typename(L, idx));
    if (std::optional<Variant> v = dt::toVariant(L, idx))
        if (const EnumValue* item = std::get_if<EnumValue>(&*v)) {
            if (item->type == e)
                return *item;
            raiseError(L, prefix + "EnumItem of type " + e->name + " expected, got an EnumItem of type " +
                              (item->type ? item->type->name : "?"));
        }
    const int luaType = lua_type(L, idx);
    if (luaType != LUA_TSTRING && luaType != LUA_TNUMBER)
        raiseError(L, prefix + "EnumItem, number, or string expected, got " + luaL_typename(L, idx));
    if (luaType == LUA_TSTRING) {
        size_t len = 0;
        const char* s = lua_tolstring(L, idx, &len);
        if (const api::EnumItem* named = e->byName(std::string_view(s, len)))
            return EnumValue{e, named};
        if (!lua_isnumber(L, idx))
            raiseError(L, prefix + "Invalid value \"" + std::string(s, len) + "\" for enum " + e->name);
    }
    double n = lua_tonumber(L, idx);
    int32_t value = n >= -2147483648.0 && n < 2147483648.0 ? int32_t(n) : INT32_MIN;
    if (const api::EnumItem* item = e->byValue(value))
        return EnumValue{e, item};
    raiseError(L, prefix + "Invalid value " + std::to_string(value) + " for enum " + e->name);
}

const std::pair<const std::string, MethodImpl>* findMethodImpl(const api::Class* cls, std::string_view name, const api::Class** owner) {
    for (const auto& [c, registered] : kinOf(*cls).methods)
        if (auto it = registered->find(name); it != registered->end()) {
            if (owner)
                *owner = c;
            return &*it;
        }
    return nullptr;
}

const PropertyImpl* implIn(const Kin& kin, std::string_view name) {
    for (const PropMap* registered : kin.properties)
        if (auto it = registered->find(name); it != registered->end())
            return &it->second;
    return nullptr;
}

// leakd.fr
const PropertyImpl* findPropertyImpl(const api::Class* cls, std::string_view name) { return known(*cls, name).own; }

const PropertyImpl* findPropertyImpl(const api::Class* cls, std::string_view name, const api::Member* member) {
    const Known& found = known(*cls, name);
    return member ? found.impl : found.own;
}

std::vector<double> numbersIn(const char* text) {
    std::vector<double> out;
    const char* p = text;
    while (*p) {
        char* end = nullptr;
        double v = std::strtod(p, &end);
        if (end != p) {
            out.push_back(v);
            p = end;
        } else {
            ++p;
        }
    }
    return out;
}

Variant defaultFor(const api::Member& member) {
    const api::ValueType& type = member.type;
    const char* text = member.defaultValue;
    std::string name = type.name;
    bool optional = !name.empty() && name.back() == '?';
    if (optional)
        name.pop_back();
    if (type.category == api::TypeCategory::Enum) {
        const api::Enum* e = api::findEnum(name);
        if (!e || e->itemCount == 0)
            return {};
        const api::EnumItem* item = text ? e->byName(text) : nullptr;
        if (!item)
            item = &e->items[0];
        return EnumValue{e, item};
    }
    if (type.category == api::TypeCategory::Class)
        return InstanceRef{};
    if (name == "bool")
        return text && std::strcmp(text, "true") == 0;
    if (name == "float")
        return text ? double(float(std::strtod(text, nullptr))) : 0.0;
    if (name == "int" || name == "int64" || name == "double")
        return text ? std::strtod(text, nullptr) : 0.0;
    if (name == "string" || name == "BinaryString" || name == "ContentId" || name == "ProtectedString" || name == "SharedString")
        return std::string(text ? text : "");
    std::vector<double> n = text ? numbersIn(text) : std::vector<double>{};
    auto at = [&](size_t i) { return i < n.size() ? float(n[i]) : 0.0f; };
    if (name == "Vector3")
        return Vector3{at(0), at(1), at(2)};
    if (name == "Vector2")
        return Vector2{at(0), at(1)};
    if (name == "CFrame" || name == "CoordinateFrame") {
        CFrame cf;
        if (n.size() >= 12) {
            cf.position = {at(0), at(1), at(2)};
            for (int i = 0; i < 9; ++i)
                cf.r[i] = at(3 + i);
        }
        return cf;
    }
    if (name == "Color3" || name == "Color3uint8")
        return Color3{at(0), at(1), at(2)};
    if (name == "UniqueId")
        return std::string("00000000-0000-0000-0000-000000000000");
    if (name == "SystemAddress")
        return -1.0;
    if (name == "InstanceRef")
        return InstanceHandle{};
    if (name == "UDim")
        return UDim{at(0), int32_t(at(1))};
    if (name == "UDim2")
        return UDim2{UDim{at(0), int32_t(at(1))}, UDim{at(2), int32_t(at(3))}};
    if (name == "NumberRange")
        return NumberRange{at(0), at(1)};
    if (name == "Vector3int16")
        return Vector3int16{int16_t(at(0)), int16_t(at(1)), int16_t(at(2))};
    if (name == "Rect")
        return Rect{{at(0), at(1)}, {at(2), at(3)}};
    if (name == "BrickColor")
        return BrickColor{194};
    if (name == "Font")
        return Font{};
    if (name == "PhysicalProperties")
        return {};
    if (name == "NumberSequence") {
        NumberSequence s;
        for (size_t i = 0; i + 2 < n.size(); i += 3)
            s.keypoints.push_back({at(i), at(i + 1), at(i + 2)});
        if (s.keypoints.empty())
            s.keypoints = {{0, 0, 0}, {1, 0, 0}};
        return s;
    }
    if (name == "ColorSequence") {
        ColorSequence s;
        for (size_t i = 0; i + 4 < n.size(); i += 5)
            s.keypoints.push_back({at(i), {at(i + 1), at(i + 2), at(i + 3)}});
        if (s.keypoints.empty())
            s.keypoints = {{0, {1, 1, 1}}, {1, {1, 1, 1}}};
        return s;
    }
    if (name == "Faces")
        return Faces{63};
    if (name == "Axes")
        return Axes{7};
    if (name == "TweenInfo")
        return TweenInfo{};
    if (name == "DateTime")
        return DateTime{};
    if (name == "Content")
        return Content{};
    return {};
}

// by Prostone
bool isNil(const Variant& v) {
    const InstanceRef* inst = std::get_if<InstanceRef>(&v);
    return std::holds_alternative<std::monostate>(v) || (inst && !*inst);
}

enum class Same { No, Yes, Ask };
Same sameNumbers(const float* a, const float* b, size_t count, bool nineDigits = true) {
    if (!std::memcmp(a, b, count * sizeof(float)))
        return Same::Yes;
    bool apart = false;
    for (size_t i = 0; i < count; ++i) {
        if (!std::isfinite(a[i]) || !std::isfinite(b[i]))
            return Same::Ask;
        apart = apart || (nineDigits ? std::memcmp(&a[i], &b[i], sizeof(float)) != 0
                                     : std::fabs(a[i] - b[i]) > 1e-4f * std::max(std::fabs(a[i]), std::fabs(b[i])));
    }
    return apart ? Same::No : Same::Ask;
}

Same sameQuickly(const Variant& a, const Variant& b) {
    if (auto v = std::get_if<UDim2>(&a)) {
        const UDim2& w = std::get<UDim2>(b);
        const float mine[2] = {v->x.scale, v->y.scale}, other[2] = {w.x.scale, w.y.scale};
        const Same scales = sameNumbers(mine, other, 2);
        return scales == Same::Yes && (v->x.offset != w.x.offset || v->y.offset != w.y.offset) ? Same::No : scales;
    }
    if (auto v = std::get_if<Vector3>(&a))
        return sameNumbers(&v->x, &std::get<Vector3>(b).x, 3);
    if (auto v = std::get_if<Vector2>(&a))
        return sameNumbers(&v->x, &std::get<Vector2>(b).x, 2);
    if (auto v = std::get_if<Color3>(&a))
        return sameNumbers(&v->r, &std::get<Color3>(b).r, 3, false);
    if (auto v = std::get_if<CFrame>(&a)) {
        const CFrame& w = std::get<CFrame>(b);
        const Same turned = sameNumbers(v->r.data(), w.r.data(), 9), placed = sameNumbers(&v->position.x, &w.position.x, 3);
        return turned == Same::Yes ? placed : placed == Same::Ask ? Same::Ask : turned;
    }
    return Same::Ask;
}

bool sameVariant(const Variant& a, const Variant& b) {
    if (a.index() != b.index())
        return isNil(a) && isNil(b);
    if (std::holds_alternative<std::monostate>(a))
        return true;
    if (auto v = std::get_if<bool>(&a))
        return *v == std::get<bool>(b);
    if (auto v = std::get_if<double>(&a))
        return *v == std::get<double>(b);
    if (auto v = std::get_if<std::string>(&a))
        return *v == std::get<std::string>(b);
    if (auto v = std::get_if<InstanceRef>(&a))
        return *v == std::get<InstanceRef>(b);
    if (auto v = std::get_if<InstanceHandle>(&a))
        return *v == std::get<InstanceHandle>(b);
    if (auto v = std::get_if<EnumValue>(&a))
        return v->item == std::get<EnumValue>(b).item;
    if (auto v = std::get_if<Content>(&a)) {
        const Content& other = std::get<Content>(b);
        return v->sourceType == other.sourceType && v->uri == other.uri && v->object == other.object;
    }
    if (const Same quick = sameQuickly(a, b); quick != Same::Ask)
        return quick == Same::Yes;
    return dt::toString(a) == dt::toString(b);
}

// made by Prostone - leakd.fr
}

size_t variantBytes(const Variant& v) {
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

void holds(Env& env, Instance& instance, size_t before, size_t now) {
    const size_t freed = std::min(before, instance.held);
    instance.held = instance.held - freed + now;
    env.engineBytes += now;
    env.engineBytes -= std::min(env.engineBytes, freed);
}

namespace {

void fireChanged(lua_State* L, const InstanceRef& inst, const std::string& property, const Variant& value, bool ownSignal = true) {
    const Kin& kin = kinOf(*inst->cls);
    if (kin.silent)
        return;
    if (inst->signals.empty()) {
        services::collectionsTouched(L);
        return;
    }
    auto changed = inst->signals.find("Changed");
    if (changed != inst->signals.end() && !kin.valueBase)
        changed->second->fireValues(L, {Variant(property)});
    auto specific = inst->signals.find("Changed:" + property);
    if (ownSignal && specific != inst->signals.end())
        specific->second->fireValues(L, {});
    if (kin.valueBase && property == "Value")
        if (changed = inst->signals.find("Changed"); changed != inst->signals.end())
            changed->second->fireValues(L, {value});
    services::collectionsTouched(L);
}

void fireEvents(lua_State* L, const InstanceRef& inst, const std::string& property, const Variant& value, const char* events) {
    if (!events) {
        fireChanged(L, inst, property, value);
        return;
    }
    for (std::string_view left = events; !left.empty();) {
        std::string_view name = left.substr(0, left.find(' '));
        left.remove_prefix(std::min(name.size() + 1, left.size()));
        if (name.starts_with('!')) {
            if (auto it = inst->signals.find("Changed:" + std::string(name.substr(1))); it != inst->signals.end())
                it->second->fireValues(L, {});
            continue;
        }
        const bool silent = name.starts_with('~');
        name.remove_prefix(silent);
        fireChanged(L, inst, name == "*" ? property : std::string(name), value, !silent);
    }
}

// LeakD Env Logger
void fireOn(lua_State* L, const InstanceRef& inst, const char* event, std::initializer_list<Variant> args) {
    auto it = inst->signals.find(event);
    if (it != inst->signals.end() && it->second->hasListeners())
        it->second->fireValues(L, std::vector<Variant>(args));
}

InstanceBox* boxAt(lua_State* L, int idx) {
    return static_cast<InstanceBox*>(lua_touserdatatagged(L, idx, kTagInstance));
}

InstanceRef selfArg(lua_State* L) {
    InstanceBox* box = boxAt(L, 1);
    if (!box)
        luaL_typeerrorL(L, 1, "Instance");
    return box->ref;
}

std::string keyText(lua_State* L, int idx) {
    size_t len = 0;
    if (lua_type(L, idx) == LUA_TSTRING) {
        const char* s = lua_tolstring(L, idx, &len);
        return std::string(s, len);
    }
    const char* s = luaL_tolstring(L, idx, &len);
    std::string out(s, len);
    lua_pop(L, 1);
    return out;
}

[[noreturn]] void notAMember(lua_State* L, const Instance& inst, const std::string& key) {
    std::string shown = key.substr(0, key.find('\0'));
    const std::string where = inst.isA("Instance") ? " \"" + inst.fullName() + "\"" : "";
    raiseError(L, shown + " is not a valid member of " + inst.cls->name + where);
}

const char* capabilityName(api::Security security) {
    switch (security) {
    case api::Security::LocalUser: return "LocalUser";
    case api::Security::Plugin: return "Plugin";
    case api::Security::RobloxScript: return "RobloxScript";
    case api::Security::Roblox: return "RobloxEngine";
    default: return "NotAccessible";
    }
}

// by LeakD
void requireAccess(lua_State* L, api::Security security, const char* verb, const char* name) {
    if (canAccess(L, security))
        return;
    raiseError(L, std::string("The current thread cannot ") + verb + " '" + name + "' (lacking capability " + capabilityName(security) + ")");
}

}

std::string refusal(lua_State* L, const api::Member& member, const char* verb) {
    const bool write = !std::strcmp(verb, "write");
    const int identity = threadInfo(L).identity;
    const char* lacking = nullptr;
    if (!canAccess(L, member.read))
        lacking = capabilityName(member.read);
    else if (write && !canAccess(L, member.write))
        lacking = capabilityName(member.write);
    else if ((member.flags & (write ? api::kCloudWrite : api::kCloudRead)) && (identity == 0 || identity == 2))
        lacking = "PluginOrOpenCloud";
    else if (member.flags & api::kInternalTest)
        lacking = "InternalTest";
    return lacking ? std::string("The current thread cannot ") + verb + " '" + member.name + "' (lacking capability " + lacking + ")" : "";
}

void requireMember(lua_State* L, const api::Member& member, const char* verb) {
    if (const std::string why = refusal(L, member, verb); !why.empty())
        raiseError(L, why);
}

namespace {

int unimplementedMethod(lua_State* L);

const ApiDesc* findDescriptor(const Instance& inst, std::string_view name, const api::Member* member) {
    const api::Class* owner = nullptr;
    static std::unordered_map<const void*, std::unordered_map<std::string, const ApiDesc*>> cache;
    const auto* impl = findMethodImpl(inst.cls, name, &owner);
    const char* shown = nullptr;
    if (!impl && member && member->preferredName)
        if ((impl = findMethodImpl(inst.cls, member->preferredName, &owner)))
            shown = member->name;
    const api::Member* restricted =
        member && (member->read != api::Security::None || (member->flags & (api::kCloudRead | api::kInternalTest))) ? member : nullptr;
    if (impl) {
        const api::Member* signature = impl->second.checked ? member : nullptr;
        if (!shown)
            shown = impl->first.c_str();
        auto& slot = cache[signature || restricted ? static_cast<const void*>(member) : owner][shown];
        if (!slot)
            slot = describeApi(impl->first.c_str(), shown, impl->second.fn, impl->second.cont, true, owner->name,
                signature, restricted);
        return slot;
    }
    if (member) {
        const api::Class* declaring = inst.cls;
        while (declaring->super && declaring->super->findMember(member->name) == member)
            declaring = declaring->super;
        auto& slot = cache[member][member->name];
        if (!slot)
            slot = describeApi(member->name, member->name, unimplementedMethod, member->flags & api::kYields ? services::finishYield : nullptr, true,
                declaring->name, member, restricted);
        return slot;
    }
    return nullptr;
}

// Discord: prostone_hel - leakd.fr
const ApiDesc* descriptorFor(lua_State*, const Instance& inst, std::string_view name, const api::Member* member) {
    const Known& found = known(*inst.cls, name);
    if (!found.real || (member && member != found.member))
        return findDescriptor(inst, name, member);
    const size_t at = member ? 0 : 1;
    if (!found.asked[at]) {
        const ApiDesc* method = findDescriptor(inst, name, member);
        found.methods[at] = method;
        found.asked[at] = true;
    }
    return found.methods[at];
}

int pushEmptyResult(lua_State* L, const InstanceRef& inst, const api::Member& member);

int unimplementedMethod(lua_State* L) {
    InstanceRef inst = toInstance(L, 1);
    const ApiDesc* desc = threadInfo(L).current;
    const char* name = desc ? desc->debugName : nullptr;
    const api::Member* member = inst && name ? inst->cls->findMember(name) : nullptr;
    log::Event e;
    e.kind = log::Kind::Unimplemented;
    e.member = name ? name : "?";
    if (inst) {
        e.receiver = log::capture(L, 1);
        e.target = e.receiver.text + ":" + e.member;
    } else {
        e.target = e.member;
    }
    const bool waits = member && (member->flags & api::kYields);
    if (waits)
        services::checkYieldable(L);
    logEvent(L, std::move(e));
    if (!member)
        return 0;
    const int results = pushEmptyResult(L, inst, *member);
    return waits ? services::yieldWith(L, 0, results) : results;
}

int pushEmptyResult(lua_State* L, const InstanceRef& inst, const api::Member& member) {
    const std::string type = member.type.name;
    if (type == "null" || type == "Tuple")
        return 0;
    if (type == "buffer") {
        lua_newbuffer(L, 0);
        return 1;
    }
    if (type == "RBXScriptSignal") {
        pushSignal(L, instanceSignal(inst, member.name));
        return 1;
    }
    if (type == "RBXScriptConnection")
        for (int i = 2, n = lua_gettop(L); i <= n; ++i)
            if (lua_isfunction(L, i)) {
                services::connectFunction(L, instanceSignal(inst, member.name), i);
                return 1;
            }
    if (member.type.category == api::TypeCategory::Enum || member.type.category == api::TypeCategory::DataType) {
        api::Member shape = member;
        shape.defaultValue = nullptr;
        if (type.back() != '?')
            if (const Variant empty = defaultFor(shape); empty.index() != 0) {
                dt::push(L, empty);
                return 1;
            }
    }
    if (type == "bool")
        lua_pushboolean(L, false);
    else if (type == "int" || type == "int64" || type == "float" || type == "double")
        lua_pushnumber(L, 0);
    else if (type == "string")
        lua_pushliteral(L, "");
    else if (type == "Array" || type == "Dictionary" || type == "Map" || type == "Instances")
        lua_newtable(L);
    else
        lua_pushnil(L);
    return 1;
}

// by LeakD - leakd.fr
void pushMethodClosure(lua_State* L, const ApiDesc* desc) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kMethodCacheKey);
    lua_rawgetp(L, -1, const_cast<ApiDesc*>(desc));
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        pushApi(L, desc, 0);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, const_cast<ApiDesc*>(desc));
    }
    lua_remove(L, -2);
}

void logGet(lua_State* L, const InstanceRef& inst, const std::string& key) {
    Env& env = envOf(L);
    if (!env.log.enabled || !env.config.logReads || threadInfo(L).internal || (threadInfo(L).game && threadInfo(L).gameHooks.empty()))
        return;
    log::Event e;
    e.kind = log::Kind::Get;
    e.seq = env.nextSeq++;
    e.receiver = log::capture(L, 1);
    e.member = key;
    e.target = e.receiver.text + "." + key;
    e.results.push_back(log::capture(L, -1));
    logEvent(L, std::move(e));
}

void requireVisible(lua_State* L, const Instance& inst) {
    if (canAccess(L, api::Security::Roblox))
        return;
    InstanceRef holder;
    for (const Instance* at = &inst; at; holder = at->parent.lock(), at = holder.get()) {
        if (at->guard <= Guard::Unlisted || isVisible(L, *at))
            continue;
        const char* capability = at->guard == Guard::Plugin         ? "Plugin"
                                 : at->guard == Guard::RobloxScript ? "RobloxScript"
                                                                    : "RobloxEngine";
        raiseError(L, std::string("The current thread cannot access '") + (at == &inst ? inst.cls->name : "Instance") +
                          "' (lacking capability " + capability + ")");
    }
}

const ApiDesc* hookedMethod(lua_State* L, const Env::InstanceHook& hook, const Instance& inst, const std::string& key) {
    if (threadInfo(L).identity != 2)
        return hook.method;
    if (!hook.engine || !inst.isA("DataModel"))
        notAMember(L, inst, key);
    return hook.engine;
}

// leakd.fr
int restrictedMethod(lua_State* L) {
    const ApiDesc* called = threadInfo(L).current;
    requireAccess(L, api::Security::RobloxScript, "call", called ? called->debugName : "?");
    return 0;
}

const api::Member* capitalMember(lua_State* L, const Instance& inst, const std::string& key) {
    if (key.empty() || key[0] < 'a' || key[0] > 'z' || key.find('\0') != std::string::npos)
        return nullptr;
    std::string capital = key;
    capital[0] = char(capital[0] - 'a' + 'A');
    const api::Member* member = inst.cls->findMember(capital);
    return member && isScriptable(L, inst, *member) ? member : nullptr;
}

void refuseStored(lua_State* L, const api::Member& member, const char* verb) {
    const std::string_view type = member.type.name;
    if (type == "BinaryString" || type == "OptionalCoordinateFrame" ||
        ((type == "UniqueId" || type == "Color3uint8") && !std::strcmp(verb, "set")))
        raiseError(L, std::string("Unable to ") + verb + " property " + member.name + ", type " + member.type.name);
}

int instanceIndex(lua_State* L) {
    InstanceRef inst = selfArg(L);
    if (lua_type(L, 2) != LUA_TSTRING && lua_type(L, 2) != LUA_TNUMBER)
        luaL_typeerrorL(L, 2, "string");
    requireVisible(L, *inst);
    if (lua_type(L, 2) != LUA_TSTRING)
        notAMember(L, *inst, keyText(L, 2));
    std::string key = keyText(L, 2);
    Env& env = envOf(L);
    auto hook = env.instanceHooks.find(key);
    if (hook != env.instanceHooks.end() && hook->second.method) {
        const ApiDesc* method = hookedMethod(L, hook->second, *inst, key);
        if (method == hook->second.method)
            lua_getref(L, hook->second.ref);
        else
            pushMethodClosure(L, method);
        return 1;
    }
    if (inst->standIn)
        adaptStandIn(L, inst, key, 0);
    const api::Member* member = hook == env.instanceHooks.end() ? known(*inst->cls, key).member : nullptr;
    const bool hidden = member && !isScriptable(L, *inst, *member);
    if (const PropertyImpl* impl = findPropertyImpl(inst->cls, key, member); impl && impl->get && !hidden) {
        if (member) {
            requireMember(L, *member, "read");
        }
        impl->get(L, inst);
        logGet(L, inst, key);
        return 1;
    }
    if (member && isScriptable(L, *inst, *member)) {
        switch (member->kind) {
        case api::MemberKind::Property:
            requireMember(L, *member, "read");
            refuseStored(L, *member, "get");
            dt::push(L, getProperty(*inst, *member));
            logGet(L, inst, key);
            return 1;
        case api::MemberKind::Function: {
            pushMethodClosure(L, descriptorFor(L, *inst, key, member));
            return 1;
        }
        case api::MemberKind::Event:
            if (const api::Member* other = member->preferredName ? inst->cls->findMember(member->preferredName) : nullptr;
                member->preferredName && !(other && other->kind == api::MemberKind::Function))
                pushSignalAs(L, instanceSignal(inst, member->preferredName), member->name);
            else
                pushSignal(L, instanceSignal(inst, member->name));
            logGet(L, inst, key);
            return 1;
        case api::MemberKind::Callback:
            raiseError(L, key + " is a callback member of " + inst->cls->name + "; you can only set the callback value, get is not available");
        }
    }
    if (const ApiDesc* desc = descriptorFor(L, *inst, key, nullptr)) {
        pushMethodClosure(L, desc);
        return 1;
    }
    if (InstanceRef child = inst->findFirstChild(key)) {
        pushInstance(L, isVisible(L, *child) ? child : nullptr);
        logGet(L, inst, key);
        return 1;
    }
    if (const api::Member* capital = capitalMember(L, *inst, key)) {
        lua_pushstring(L, capital->name);
        lua_replace(L, 2);
        return instanceIndex(L);
    }
    if (suppose::missedMember(L, inst, key))
        return instanceIndex(L);
    notAMember(L, *inst, key);
}

// by Prostone
std::optional<log::Event> prepareSet(lua_State* L, const InstanceRef& inst, const std::string& key, int valueIdx) {
    Env& env = envOf(L);
    if (!env.log.enabled || threadInfo(L).internal || (threadInfo(L).game && threadInfo(L).gameHooks.empty()))
        return std::nullopt;
    Recording recording(env);
    log::Event e;
    e.kind = log::Kind::Set;
    e.seq = env.nextSeq++;
    if (env.observer && env.observer->brief()) {
        const auto place = [&](const InstanceRef& at) { return at == env.game || at->isDescendantOf(env.game.get()) ? "game." : ""; };
        e.member = key;
        e.target = place(inst) + key;
        log::Value& value = e.args.emplace_back();
        size_t size = 0;
        if (lua_type(L, valueIdx) == LUA_TSTRING) {
            const char* text = lua_tolstring(L, valueIdx, &size);
            value.type = log::Value::Type::String;
            value.str.assign(text, std::min<size_t>(size, 200));
        } else if (const InstanceRef to = toInstance(L, valueIdx)) {
            value.type = log::Value::Type::Instance;
            value.text = place(to);
        }
        return e;
    }
    pushInstance(L, inst);
    e.receiver = log::capture(L, -1);
    lua_pop(L, 1);
    e.member = key;
    e.target = e.receiver.text + "." + key;
    e.args.push_back(log::capture(L, valueIdx));
    return e;
}

void setParentFromScript(lua_State* L, const InstanceRef& inst, int idx) {
    InstanceRef parent;
    if (!lua_isnil(L, idx)) {
        parent = toInstance(L, idx);
        if (!parent)
            luaL_error(L, "invalid argument #3 (Instance expected, got %s)", luaL_typename(L, idx));
    }
    setParent(L, inst, parent);
}

int assignMember(lua_State* L, const InstanceRef& inst, const std::string& key);

// made by Prostone - leakd.fr
int instanceNewIndex(lua_State* L) {
    InstanceRef inst = selfArg(L);
    if (lua_type(L, 2) != LUA_TSTRING)
        luaL_typeerrorL(L, 2, "string");
    requireVisible(L, *inst);
    std::string key = keyText(L, 2);
    lua_settop(L, 3);
    std::optional<log::Event> event = prepareSet(L, inst, key, 3);
    try {
        assignMember(L, inst, key);
    } catch (...) {
        if (event) {
            event->failed = true;
            event->message = errorText(L);
            logEvent(L, std::move(*event));
        }
        throw;
    }
    if (event)
        logEvent(L, std::move(*event));
    if (key == "OnInvoke")
        services::invokeWaiting(L, inst);
    return 0;
}

void refuseLongText(lua_State* L, const api::Member& member) {
    constexpr int kMaxText = 200000;
    const std::string type = member.type.name;
    if ((type != "string" && type != "ContentId") || lua_type(L, 3) != LUA_TSTRING || lua_objlen(L, 3) < kMaxText)
        return;
    raiseError(L, std::string("Unable to assign property ") + member.name + ". Provided string length (" + std::to_string(lua_objlen(L, 3)) +
                      ") is greater than or equal to max length (" + std::to_string(kMaxText) + ")");
}

void cutText(const Instance& inst, const std::string& property, std::string& text) {
    struct Limit {
        const char* cls;
        const char* property;
        size_t bytes;
    };
    static constexpr Limit limits[] = {{"Instance", "Name", 100}, {"BasePart", "CollisionGroup", 100}, {"DialogChoice", "UserDialog", 48},
        {"AudioSpeechToText", "Text", 280}, {"Tool", "ToolTip", 16384}, {"Message", "Text", 16384}};
    for (const Limit& limit : limits)
        if (text.size() > limit.bytes && property == limit.property && inst.isA(limit.cls))
            text.resize(limit.bytes);
}

// LeakD Env Logger
int assignMember(lua_State* L, const InstanceRef& inst, const std::string& key) {
    if (inst->standIn)
        adaptStandIn(L, inst, key, 3);
    const api::Member* member = known(*inst->cls, key).member;
    if (member && member->kind == api::MemberKind::Property)
        suppose::convertValue(L, 3, member->type.name);
    if (const PropertyImpl* impl = findPropertyImpl(inst->cls, key, member); impl && impl->set) {
        if (member) {
            requireMember(L, *member, "write");
            refuseLongText(L, *member);
        }
        impl->set(L, inst, 3);
        return 0;
    }
    if (!member || !isScriptable(L, *inst, *member))
        notAMember(L, *inst, key);
    if (member->kind == api::MemberKind::Callback) {
        requireMember(L, *member, "write");
        if (!std::strcmp(member->name, "ProcessReceipt") || !std::strcmp(member->name, "EvaluatePlayerDeviceTrust"))
            raiseError(L, std::string("Can only register ") + member->name + " callback on server");
        if (!lua_isfunction(L, 3)) {
            lua_pushnil(L);
            lua_replace(L, 3);
        }
        setCallback(L, inst, member->name, 3);
        return 0;
    }
    if (member->kind != api::MemberKind::Property)
        notAMember(L, *inst, key);
    if (std::strcmp(member->name, "Parent") == 0) {
        setParentFromScript(L, inst, 3);
        return 0;
    }
    requireMember(L, *member, "write");
    if (member->flags & api::kReadOnly) {
        const std::string_view type = member->type.name;
        if (member->type.category == api::TypeCategory::Enum)
            convertEnumProperty(L, 3, *member);
        else if ((type == "Vector3" || type == "CFrame" || type == "Ray") && !dt::convert(L, 3, member->type))
            raiseError(L, std::string("Unable to assign property ") + member->name + ". " +
                              (type == "CFrame" ? "CoordinateFrame" : std::string(type)) + " expected, got " + luaL_typename(L, 3));
        raiseError(L, std::string("Unable to assign property ") + member->name + ". Property is read only");
    }
    refuseStored(L, *member, "set");

// by LeakD
    std::string type = member->type.name;
    refuseLongText(L, *member);
    std::optional<Variant> value;
    if (member->type.category == api::TypeCategory::Enum && !type.empty() && type.back() != '?')
        value = convertEnumProperty(L, 3, *member);
    else
        value = dt::convert(L, 3, member->type);
    if (member->type.category == api::TypeCategory::Class) {
        std::string wanted = type.substr(0, type.find('?'));
        InstanceRef target = lua_isnil(L, 3) ? nullptr : toInstance(L, 3);
        if (!lua_isnil(L, 3) && (!target || (!target->isA(wanted) && !suppose::fitClass(L, target, wanted)))) {
            if (target)
                raiseError(L, "Expected " + wanted + " got " + target->cls->name + " for " + inst->cls->name + "." +
                                  member->name + ".");
            raiseError(L, std::string("Unable to assign property ") + member->name + ". " + type + " expected, got " + luaL_typename(L, 3));
        }
        value = Variant(target);
    }
    const bool numeric = type == "int" || type == "int64" || type == "float" || type == "double";
    if (type == "bool")
        value = Variant(lua_toboolean(L, 3) != 0);
    else if (numeric && !value) {
        services::warnNotNumber(L, 3);
        value = Variant(0.0);
    }
    else if (type == "PhysicalProperties" && lua_isnil(L, 3))
        value = Variant();
    if (!value)
        raiseError(L, std::string("Unable to assign property ") + member->name + ". " +
                          (type == "CFrame" ? std::string("CoordinateFrame") : type) + " expected, got " + luaL_typename(L, 3));
    if (std::string* text = std::get_if<std::string>(&*value)) {
        if (type == "string") {
            text->resize(std::min(text->size(), text->find('\0')));
            cutText(*inst, member->name, *text);
        }
        if (!fitsMemory(L, envOf(L), text->size()))
            raiseError(L, "not enough memory");
    }
    setProperty(L, inst, member->name, std::move(*value));
    return 0;
}

int instanceNamecall(lua_State* L) {
    InstanceRef inst = selfArg(L);
    const char* method = lua_namecallatom(L, nullptr);
    if (!method)
        raiseError(L, std::string("Trying to call method on object of type: `") + inst->cls->name + "` with incorrect arguments.");
    requireVisible(L, *inst);
    std::string name = method;
    Env& env = envOf(L);
    auto hook = env.instanceHooks.find(name);
    if (hook != env.instanceHooks.end() && hook->second.method)
        return invokeApi(L, *hookedMethod(L, hook->second, *inst, name));
    if (inst->standIn)
        adaptStandIn(L, inst, name, -1);
    const api::Member* member = hook == env.instanceHooks.end() ? known(*inst->cls, name).member : nullptr;
    if (member && member->kind == api::MemberKind::Function && isScriptable(L, *inst, *member))
        return invokeApi(L, *descriptorFor(L, *inst, name, member));
    if (const ApiDesc* desc = descriptorFor(L, *inst, name, nullptr))
        return invokeApi(L, *desc);
    member = capitalMember(L, *inst, name);
    if (!member || member->kind != api::MemberKind::Function)
        notAMember(L, *inst, name);
    if (auto known = env.instanceHooks.find(member->name); known != env.instanceHooks.end() && known->second.method)
        return invokeApi(L, *hookedMethod(L, known->second, *inst, name));
    return invokeApi(L, *descriptorFor(L, *inst, member->name, member));
}

// Discord: prostone_hel - leakd.fr
int instanceToString(lua_State* L) {
    InstanceRef inst = selfArg(L);
    requireVisible(L, *inst);
    if (!inst->isA("Instance")) {
        lua_pushstring(L, inst->cls->name);
        return 1;
    }
    lua_pushlstring(L, inst->name.data(), inst->name.size());
    return 1;
}

void instanceDestructor(lua_State*, void* data) {
    static_cast<InstanceBox*>(data)->~InstanceBox();
}

}

std::string Instance::fullName() const {
    std::vector<const Instance*> chain{this};
    std::vector<InstanceRef> keep;
    size_t length = name.size();
    for (InstanceRef p = parent.lock(); p && length < (16u << 20); p = p->parent.lock()) {
        length += p->name.size() + 1;
        keep.push_back(p);
        chain.push_back(p.get());
    }
    if (chain.size() > 1 && chain.back()->isA("DataModel"))
        chain.pop_back();
    std::string out;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (!out.empty())
            out += '.';
        out += (*it)->name;
    }
    return out;
}

InstanceRef Instance::findFirstChild(std::string_view childName, bool recursive) const {
    std::vector<const Instance*> left{this};
    while (!left.empty()) {
        const Instance* at = left.back();
        left.pop_back();
        for (const InstanceRef& c : at->children)
            if (c->name == childName)
                return c;
        if (recursive)
            for (auto it = at->children.rbegin(); it != at->children.rend(); ++it)
                left.push_back(it->get());
    }
    return nullptr;
}

// by LeakD - leakd.fr
InstanceRef Instance::findFirstChildOfClass(std::string_view className) const {
    const api::Class* wanted = children.size() > 4 ? api::findClass(className) : nullptr;
    for (const InstanceRef& c : children)
        if (wanted ? c->cls == wanted : std::string_view(c->cls->name) == className)
            return c;
    return nullptr;
}

bool Instance::isDescendantOf(const Instance* ancestor) const {
    int depth = 0;
    for (InstanceRef p = parent.lock(); p && depth < 1'000'000; p = p->parent.lock(), ++depth)
        if (p.get() == ancestor)
            return true;
    return false;
}

void Instance::collectDescendants(std::vector<InstanceRef>& out) const {
    std::vector<const InstanceRef*> stack;
    auto push = [&stack](const std::vector<InstanceRef>& list) {
        for (auto it = list.rbegin(); it != list.rend(); ++it)
            stack.push_back(&*it);
    };
    push(children);
    while (!stack.empty()) {
        const InstanceRef& next = *stack.back();
        stack.pop_back();
        out.push_back(next);
        push(next->children);
    }
}

namespace {
std::atomic<uint64_t> partMoves{1};
}
uint64_t partsMoved() { return partMoves.load(std::memory_order_relaxed); }
void partsHaveMoved() { partMoves.fetch_add(1, std::memory_order_relaxed); }

InstanceRef createInstance(Env& env, std::string_view className) {
    const api::Class* cls = api::findClass(className);
    return cls ? createInstance(env, *cls) : nullptr;
}

static void destroyInTurn(Instance* instance) {
    thread_local Instance* waiting = nullptr;
    thread_local bool destroying = false;
    instance->nextDead = waiting;
    waiting = instance;
    if (destroying)
        return;
    destroying = true;
    while (waiting) {
        Instance* next = waiting;
        waiting = next->nextDead;
        delete next;
    }
    destroying = false;
}

// leakd.fr
static std::string freshName(const api::Class& cls) {
    const Variant* probedName = probedDefault(cls, "Name");
    if (const std::string* defaultName = probedName ? std::get_if<std::string>(probedName) : nullptr)
        return *defaultName;
    static const std::unordered_map<std::string_view, const char*> named = {{"Noise", "Instance"}, {"PluginAction", "Instance"},
        {"StateMachineDefinition", "Instance"}, {"CustomFaceControls", "FaceControls"}, {"RTAnimationTracker", "kRTAnimationTrackerName"}};
    const auto given = named.find(cls.name);
    return given != named.end() ? given->second : cls.name;
}

InstanceRef createInstance(Env& env, const api::Class& type) {
    const api::Class* cls = &type;
    ++env.instanceCount;
    env.engineBytes += 512;
    InstanceRef inst(new Instance(), [&env](Instance* p) {
        --env.instanceCount;
        env.engineBytes -= std::min<size_t>(env.engineBytes, 512 + p->held);
        destroyInTurn(p);
    });
    inst->cls = cls;
    inst->id = env.nextInstanceId++;
    static const std::span<const api::Class> known = api::allClasses();
    if (const size_t at = size_t(cls - known.data()); !std::less<>()(cls, known.data()) && at < known.size()) {
        thread_local std::vector<std::optional<std::string>> names(known.size());
        std::optional<std::string>& name = names[at];
        if (!name)
            name = freshName(*cls);
        inst->name = *name;
    } else {
        inst->name = freshName(*cls);
    }
    if (env.instances.size() >= env.instanceCompactAt) {
        std::erase_if(env.instances, [](const std::weak_ptr<Instance>& w) { return w.expired(); });
        env.instanceCompactAt = std::max<size_t>(1024, env.instances.size() * 2);
    }
    env.instances.push_back(inst);
    return inst;
}

InstanceRef holderOfBoth(const InstanceRef& a, const InstanceRef& b) {
    std::vector<InstanceRef> up, other;
    for (InstanceRef i = a; i; i = i->parent.lock())
        up.push_back(i);
    for (InstanceRef i = b; i; i = i->parent.lock())
        other.push_back(i);
    InstanceRef found;
    for (; !up.empty() && !other.empty() && up.back() == other.back(); up.pop_back(), other.pop_back())
        found = up.back();
    return found;
}

// by Prostone
void setParent(lua_State* L, const InstanceRef& inst, const InstanceRef& newParent) {
    InstanceRef old = inst->parent.lock();
    std::vector<InstanceRef> moved;
    const InstanceRef both = L && descendantSignalsExist() ? holderOfBoth(old, newParent) : nullptr;
    auto fireAbove = [&](const InstanceRef& parent, const char* event) {
        std::vector<InstanceRef> heard;
        if (descendantSignalsExist())
            for (InstanceRef a = parent; a && a != both; a = a->parent.lock())
                if (services::listensTo(*a, event))
                    heard.push_back(a);
        for (size_t i = 0; !heard.empty() && i < moved.size() && !envOf(L).expired(); ++i)
            for (const InstanceRef& a : heard)
                fireOn(L, a, event, {moved[i]});
    };
    if (L) {
        if (old == newParent)
            return;
        if (inst->parentLocked)
            raiseError(L, "The Parent property of " + inst->name + " is locked, current parent: " + (old ? old->name : "NULL") +
                              ", new parent " + (newParent ? newParent->name : "NULL"));
        if (newParent == inst)
            raiseError(L, "Attempt to set " + inst->fullName() + " as its own parent");
        if (newParent)
            if (const std::string why = services::parentRefusal(*inst, *newParent); !why.empty())
                raiseError(L, why);
        if (newParent && inst->isA("Bone") && !newParent->isA("BasePart") && !newParent->isA("Bone"))
            raiseError(L, "Bones must be parented to a BasePart or another Bone.");
        if (newParent && inst->isA("SurfaceAppearance") && newParent->isA("BasePart") && !newParent->isA("MeshPart"))
            raiseError(L, "SurfaceAppearance can only be parented to MeshParts.");
        if (newParent && !inst->children.empty() && newParent->isDescendantOf(inst.get()))
            raiseError(L, "Attempt to set parent of " + inst->fullName() + " to " + newParent->fullName() + " would result in circular reference");

        moved.push_back(inst);
        inst->collectDescendants(moved);
        fireAbove(old, "DescendantRemoving");
    }
    services::subtreeLeaves(L, moved, old, newParent);
    if (old) {
        auto& siblings = old->children;
        if (auto at = std::find(siblings.rbegin(), siblings.rend(), inst); at != siblings.rend())
            siblings.erase(std::next(at).base());
    }
    inst->parent = newParent;
    if (newParent)
        newParent->children.push_back(inst);
    bool screens = !L;
    const api::Class* last = nullptr;
    for (size_t i = 0; i < moved.size() && !screens; ++i)
        if (moved[i]->cls != last)
            screens = (last = moved[i]->cls) && last->isA("LayerCollector");
    if (screens)
        services::guiScreensMoved();
    const bool parts = !L || std::any_of(moved.begin(), moved.end(), [](const InstanceRef& m) { return m->isA("BasePart"); });
    if (parts)
        partsHaveMoved();
    if (parts || !(inst->isA("GuiBase2d") || inst->isA("UIBase")))
        PropertyTable::assemblyChanged();
    if (!L) {
        services::guiBuilt(*inst);
        return;
    }
    const int tags = services::tagsCross(envOf(L), moved, old, newParent);
    if (tags < 0)
        services::tagsTold(L, moved, false);
    if (old)
        fireOn(L, old, "ChildRemoved", {inst});
    if (newParent) {
        fireAbove(newParent, "DescendantAdded");
        if (tags > 0)
            services::tagsTold(L, moved, true);
        fireOn(L, newParent, "ChildAdded", {inst});
        services::childCame(L, newParent, inst);
    }
    services::subtreeMoved(L, moved, old, newParent);
    if (std::any_of(moved.begin(), moved.end(), [](const InstanceRef& m) { return services::listensTo(*m, "AncestryChanged"); }))
        services::ancestryChanged(L, inst, newParent);
    fireChanged(L, inst, "Parent", newParent);
    if (tags)
        services::tagsUsed(L, moved, tags > 0);
}

// made by Prostone - leakd.fr
void destroyInstance(lua_State* L, const InstanceRef& inst) {
    if (inst->destroyed)
        return;
    std::vector<InstanceRef> subtree{inst};
    inst->collectDescendants(subtree);
    for (const InstanceRef& i : subtree)
        i->destroyed = true;
    if (L)
        fireOn(L, inst, "Destroying", {});
    if (inst->parent.lock())
        setParent(L, inst, nullptr);
    services::detachBelow(L, inst, true);
    services::sourcesGone(L, subtree);
    for (const InstanceRef& i : subtree) {
        i->parentLocked = true;
        for (auto& [_, signal] : i->signals) {
            for (ConnectionRef& c : signal->connections) {
                c->connected = false;
                c->orphaned = true;
                releaseHandler(*c);
            }
            signal->connections.clear();
        }
    }
}

std::string_view storageName(std::string_view name) {
    if (name.empty() || !std::strchr("shorCfM", name[0]))
        return name;
    for (const auto& [alias, target] : {std::pair{"size_xml", "Size"}, std::pair{"heat_xml", "Heat"}, std::pair{"opacity_xml", "Opacity"},
             std::pair{"riseVelocity_xml", "RiseVelocity"}, std::pair{"size", "Size"}, std::pair{"shape", "Shape"},
             std::pair{"Color3uint8", "Color"}, std::pair{"formFactorRaw", "FormFactor"},
             std::pair{"MaterialVariantSerialized", "MaterialVariant"}})
        if (name == alias)
            return target;
    return name;
}

bool sameKindOfValue(const api::ValueType& a, const api::ValueType& b) {
    auto textual = [](const api::ValueType& t) { return std::strcmp(t.name, "string") == 0 || std::strcmp(t.name, "ContentId") == 0; };
    return (a.category == b.category && std::strcmp(a.name, b.name) == 0) || (textual(a) && textual(b));
}

const char* storageKey(const api::Class& cls, const api::Member& member) {
    if (member.preferredName)
        if (const api::Member* preferred = cls.findMember(member.preferredName);
            preferred && preferred->kind == api::MemberKind::Property && sameKindOfValue(member.type, preferred->type))
            return member.preferredName;
    return storageName(member.name).data();
}

// LeakD Env Logger
namespace {

struct Reading {
    enum class From { ClassName, Name, Parent, Archivable, Kept } from = From::Kept;
    std::string_view key;
    Variant otherwise;
    const char* twin = nullptr;
};

Reading readingOf(const api::Class& cls, const api::Member& member) {
    const std::string_view name = member.name;
    if (name == "ClassName" || name == "className")
        return {Reading::From::ClassName, {}, std::string(cls.name)};
    if (name == "Name")
        return {Reading::From::Name, {}, {}};
    if (name == "Parent")
        return {Reading::From::Parent, {}, {}};
    if (name == "Archivable" || name == "archivable")
        return {Reading::From::Archivable, {}, {}};
    const char* key = storageKey(cls, member);
    if (const Variant* measured = services::measuredDefault(cls, key))
        return {Reading::From::Kept, key, *measured};
    if (const Variant* probed = probedDefault(cls, key))
        return {Reading::From::Kept, key, *probed};
    if (!std::strcmp(cls.name, "ParabolaAdornment") && !std::strcmp(key, "Color3"))
        return {Reading::From::Kept, key, dt::brickColorColor(1)};
    return {Reading::From::Kept, key, defaultFor(member)};
}

const Kin& kinOf(const api::Class& cls) {
    thread_local std::unordered_map<const api::Class*, Kin> classes;
    thread_local uint64_t made = 0;
    thread_local const api::Class* last = nullptr;
    thread_local const Kin* lastKin = nullptr;
    const uint64_t now = registrations.load(std::memory_order_acquire);
    if (made != now) {
        classes.clear();
        last = nullptr;
        made = now;
    }
    if (last == &cls)
        return *lastKin;
    auto [it, fresh] = classes.try_emplace(&cls);
    if (fresh) {
        Kin& kin = it->second;
        for (const api::Class* c = &cls; c; c = c->super) {
            if (auto found = methodRegistry().find(c->name); found != methodRegistry().end())
                kin.methods.emplace_back(c, &found->second);
            if (auto found = propertyRegistry().find(c->name); found != propertyRegistry().end())
                kin.properties.push_back(&found->second);
            if (auto found = effectRegistry().find(c->name); found != effectRegistry().end())
                kin.effects.push_back(&found->second);
        }
        kin.any = effectsIn(kin, "*").hook;
        kin.silent = cls.isA("RenderingTest");
        kin.valueBase = cls.isA("ValueBase");
        for (const char* type : {"BasePart", "Model", "JointInstance", "WeldConstraint", "Constraint", "NoCollisionConstraint"})
            kin.body = kin.body || cls.isA(type);
    }
    last = &cls;
    lastKin = &it->second;
    return it->second;
}

// by LeakD
const Reading& knownReading(const api::Class& cls, const api::Member& member);

const Known& knownIn(const Kin& kin, const api::Class& cls, std::string_view name) {
    ++effort::gCount.looks;
    if (const auto it = kin.names.find(name); it != kin.names.end())
        return it->second;
    Known out;
    out.member = cls.findMember(name);
    out.own = out.impl = implIn(kin, name);
    out.kept = out.member ? std::string_view(storageKey(cls, *out.member)) : storageName(name);
    out.effects = effectsIn(kin, name);
    const bool property = out.member && out.member->kind == api::MemberKind::Property;
    if (property)
        out.reading = &knownReading(cls, *out.member);
    if (property && out.member->preferredName && !out.impl)
        out.impl = implIn(kin, out.kept);
    out.real = out.member || out.own || findMethodImpl(&cls, name, nullptr) || out.kept.data() != name.data() ||
               std::any_of(kin.effects.begin(), kin.effects.end(), [&](const EffectMap* registered) { return registered->contains(name); });
    static const Known nothing{};
    if (!out.real)
        return nothing;
    Known& entry = const_cast<Kin&>(kin).names.emplace(name, out).first->second;
    if (entry.kept.data() == name.data())
        entry.kept = kin.names.find(name)->first;
    return entry;
}

Reading readingWithTwin(const api::Class& cls, const api::Member& member) {
    Reading reading = readingOf(cls, member);
    if (reading.from == Reading::From::Kept)
        reading.twin = services::contentTwin(cls, reading.key);
    return reading;
}

const Variant* heldByTwin(const Instance& inst, const Reading& reading, Variant& made) {
    const Variant* other = inst.properties.held(reading.twin);
    if (!other)
        return nullptr;
    if (const std::string* id = std::get_if<std::string>(other))
        made = Content{id->empty() ? 0 : 1, *id};
    else if (const Content* content = std::get_if<Content>(other))
        made = content->uri;
    else
        return nullptr;
    return &made;
}

// Discord: prostone_hel - leakd.fr
const Reading& knownReading(const api::Class& cls, const api::Member& member) {
    struct Hash {
        size_t operator()(const std::pair<const api::Class*, const api::Member*>& k) const {
            return std::hash<const void*>()(k.first) * 31 ^ std::hash<const void*>()(k.second);
        }
    };
    thread_local std::unordered_map<std::pair<const api::Class*, const api::Member*>, Reading, Hash> known;
    const auto at = std::pair(&cls, &member);
    if (const auto it = known.find(at); it != known.end())
        return it->second;
    return known.emplace(at, readingWithTwin(cls, member)).first->second;
}

}

static Variant readAs(const Instance& inst, const Reading& reading) {
    switch (reading.from) {
    case Reading::From::Name: return inst.name;
    case Reading::From::Parent: return InstanceRef(inst.parent.lock());
    case Reading::From::Archivable: return inst.archivable;
    case Reading::From::ClassName: return reading.otherwise;
    case Reading::From::Kept: break;
    }
    if (const Variant* value = inst.properties.held(reading.key))
        return *value;
    if (Variant made; reading.twin && heldByTwin(inst, reading, made))
        return made;
    return reading.otherwise;
}

Variant getProperty(const Instance& inst, const api::Member& member) { return readAs(inst, knownReading(*inst.cls, member)); }

const Variant* heldProperty(const Instance& inst, std::string_view name) {
    const Reading* reading = known(*inst.cls, name).reading;
    if (reading && reading->from == Reading::From::ClassName)
        return &reading->otherwise;
    if (reading && reading->from != Reading::From::Kept)
        return nullptr;
    if (reading) {
        const Variant* value = inst.properties.held(reading->key);
        return value ? value : &reading->otherwise;
    }
    const auto it = inst.properties.find(name);
    return it != inst.properties.end() ? &it->second : nullptr;
}

// by LeakD - leakd.fr
const Variant* defaultProperty(const Instance& inst, std::string_view name) {
    const Reading* reading = known(*inst.cls, name).reading;
    return reading && reading->from == Reading::From::Kept ? &reading->otherwise : nullptr;
}

Variant getProperty(const Instance& inst, std::string_view name) {
    if (const Reading* reading = known(*inst.cls, name).reading)
        return readAs(inst, *reading);
    const Variant* held = heldProperty(inst, name);
    return held ? *held : Variant{};
}

std::string_view keptUnder(const api::Class& cls, std::string_view name) {
    const Known& found = known(cls, name);
    return found.real ? found.kept : name;
}

bool storeProperty(lua_State* L, const InstanceRef& inst, const std::string& name, const Variant& value) {
    const std::string key(keptUnder(*inst->cls, name));
    const Variant* before = heldProperty(*inst, key);
    if (before ? sameVariant(*before, value) : sameVariant(getProperty(*inst, key), value))
        return false;
    Env& env = envOf(L);
    Variant& kept = inst->properties.slot(key, kinOf(*inst->cls).body);
    holds(env, *inst, variantBytes(kept), variantBytes(value));
    kept = value;
    return true;
}

void setProperty(lua_State* L, const InstanceRef& inst, std::string_view name, Variant value) {
    std::string key(name);
    PropertyEffects effects;
    if (key == "Name") {
        const std::string* s = std::get_if<std::string>(&value);
        if (!s)
            return;
        std::string next = s->substr(0, s->find('\0'));
        cutText(*inst, key, next);
        if (next == inst->name)
            return;
        constexpr size_t kLong = 1024;
        if (L && std::max(next.size(), inst->name.size()) > kLong) {
            Env& env = envOf(L);
            if (!fitsMemory(L, env, next.size()))
                raiseError(L, "not enough memory");
            env.engineBytes += next.size() > kLong ? next.size() : 0;
            env.engineBytes -= std::min(env.engineBytes, inst->name.size() > kLong ? inst->name.size() : 0);
        }
        inst->name = std::move(next);
        if (L)
            services::childCame(L, inst->parent.lock(), inst);
        effects.hook = known(*inst->cls, key).effects.hook;
    } else if (key == "Parent") {
        const InstanceRef* p = std::get_if<InstanceRef>(&value);
        setParent(L, inst, p ? *p : nullptr);
        return;
    } else if (key == "Archivable") {
        const bool* b = std::get_if<bool>(&value);
        if (!b || *b == inst->archivable)
            return;
        inst->archivable = *b;
    } else {
        const std::string kept(keptUnder(*inst->cls, key));
        PropertyEffects own;
        if (kept != key)
            own = known(*inst->cls, key).effects;
        if (own.rule && !own.rule(L, inst, value))
            return;
        effects = known(*inst->cls, kept).effects;
        if (own.events)
            effects.events = own.events;
        if (key.ends_with("_xml"))
            effects.range.reset();
        key = kept;
        const Variant given = effects.when == Tells::OtherValue ? value : Variant();
        const bool taken = (!effects.range || keepInRange(*effects.range, value)) && (!effects.rule || effects.rule(L, inst, value));
        if (!taken || !storeProperty(L, inst, key, value)) {
            if (effects.when == Tells::EveryWrite || (effects.when == Tells::OtherValue && taken && !sameVariant(given, value)))
                fireEvents(L, inst, key, value, effects.events);
            return;
        }
    }
    fireEvents(L, inst, key, value, effects.events);
    if (effects.hook)
        effects.hook(L, inst, value);
    if (effects.quiet)
        return;
    if (const PropertyHook any = kinOf(*inst->cls).any)
        any(L, inst, value);
}

// leakd.fr
void tellChanges(lua_State* L, const InstanceRef& inst, std::string_view names) {
    fireEvents(L, inst, {}, {}, std::string(names).c_str());
}

void tellPropertyChanged(lua_State* L, const InstanceRef& inst, const std::string& name) {
    const std::string key(keptUnder(*inst->cls, name));
    fireEvents(L, inst, key, getProperty(*inst, key), known(*inst->cls, key).effects.events);
}

bool setComputed(lua_State* L, const InstanceRef& inst, const std::string& name, const Variant& value) {
    const PropertyImpl* impl = findPropertyImpl(inst->cls, name, inst->cls->findMember(name));
    if (!impl || !impl->set)
        return false;
    lua_rawcheckstack(L, 1);
    dt::push(L, value);
    impl->set(L, inst, lua_gettop(L));
    lua_pop(L, 1);
    return true;
}

bool copyComputed(lua_State* L, const InstanceRef& inst, const std::string& name, const InstanceRef& from) {
    const PropertyImpl* impl = findPropertyImpl(inst->cls, name, inst->cls->findMember(name));
    if (!impl || !impl->set || !impl->get)
        return false;
    const int top = lua_gettop(L);
    lua_rawcheckstack(L, 4);
    impl->get(L, from);
    impl->set(L, inst, lua_gettop(L));
    lua_settop(L, top);
    return true;
}

std::vector<std::string> registeredMethodNames() {
    std::vector<std::string> out;
    for (const auto& [cls, methods] : methodRegistry())
        for (const auto& [name, impl] : methods)
            out.push_back(cls + ":" + name);
    return out;
}

void registerMethod(const char* className, const char* method, lua_CFunction fn, lua_Continuation cont, bool checkArguments) {
    MethodImpl& kept = methodRegistry()[className][method];
    if (kept.fn == fn && kept.cont == cont && kept.checked == checkArguments)
        return;
    kept = MethodImpl{fn, cont, checkArguments};
    ++registrations;
}

// by Prostone
void hideInstanceMember(lua_State* L, const char* name) {
    envOf(L).instanceHooks[name] = {};
}

void hookInstanceMethod(lua_State* L, const char* name, int idx, lua_CFunction fn, lua_Continuation cont, bool engines) {
    envOf(L).instanceHooks[name] = {lua_ref(L, idx), describeApi(name, name, fn, cont, true, "Instance"),
        engines ? describeApi(name, name, restrictedMethod, nullptr, true, "DataModel") : nullptr};
}

void registerProperty(const char* className, const char* property, PropertyGetter get, PropertySetter set) {
    auto [it, fresh] = propertyRegistry()[className].try_emplace(property, PropertyImpl{get, set});
    if (!fresh && it->second.get == get && it->second.set == set)
        return;
    it->second = PropertyImpl{get, set};
    ++registrations;
}

std::map<std::pair<std::string, std::string>, StoredBytes>& storedRegistry() {
    static std::map<std::pair<std::string, std::string>, StoredBytes> registry;
    return registry;
}
void registerStoredBytes(const char* className, const char* property, StoredBytes get) {
    storedRegistry()[{className, property}] = get;
}

namespace {
template <class F>
void changeEffects(const char* className, const char* property, F change) {
    PropertyEffects& effects = effectRegistry()[className][property];
    const PropertyEffects before = effects;
    change(effects);
    auto sameText = [](const char* a, const char* b) { return a == b || (a && b && !std::strcmp(a, b)); };
    const bool ranges = before.range && effects.range ? before.range->low == effects.range->low && before.range->high == effects.range->high &&
                                                            before.range->how == effects.range->how
                                                      : before.range.has_value() == effects.range.has_value();
    if (before.rule != effects.rule || before.hook != effects.hook || !ranges || !sameText(before.events, effects.events) ||
        before.when != effects.when || before.quiet != effects.quiet)
        ++registrations;
}
}

void registerPropertyRule(const char* className, const char* property, PropertyRule rule) {
    changeEffects(className, property, [&](PropertyEffects& effects) { effects.rule = rule; });
}

// made by Prostone - leakd.fr
void registerPropertyRange(const char* className, const char* property, const PropertyRange& range) {
    changeEffects(className, property, [&](PropertyEffects& effects) { effects.range = range; });
}

void registerPropertyEvents(const char* className, const char* property, const char* events, Tells when) {
    changeEffects(className, property, [&](PropertyEffects& effects) {
        effects.events = events;
        effects.when = when;
    });
}

void registerPropertyHook(const char* className, const char* property, PropertyHook hook) {
    changeEffects(className, property, [&](PropertyEffects& effects) { effects.hook = hook; });
}

void registerQuietProperty(const char* className, const char* property) {
    changeEffects(className, property, [](PropertyEffects& effects) { effects.quiet = true; });
}

void setCallback(lua_State* L, const InstanceRef& inst, const char* name, int idx) {
    auto it = inst->callbacks.find(name);
    if (it != inst->callbacks.end()) {
        lua_unref(L, it->second);
        inst->callbacks.erase(it);
    }
    if (!lua_isnil(L, idx)) {
        inst->callbacks[name] = lua_ref(L, idx);
        envOf(L).callbackOwners.push_back(inst);
    }
}

bool pushCallback(lua_State* L, const Instance& inst, const char* name) {
    auto it = inst.callbacks.find(name);
    if (it == inst.callbacks.end()) {
        lua_pushnil(L);
        return false;
    }
    lua_getref(L, it->second);
    return true;
}

InstanceRef toInstance(lua_State* L, int idx) {
    InstanceBox* box = boxAt(L, idx);
    return box ? box->ref : nullptr;
}

// LeakD Env Logger
InstanceRef checkInstance(lua_State* L, int idx, const char* className) {
    InstanceRef inst = toInstance(L, idx);
    if (!inst)
        luaL_typeerrorL(L, idx, className ? className : "Instance");
    if (className && !inst->isA(className))
        raiseError(L, std::string("Unable to cast Instance to ") + className);
    return inst;
}

void checkMethodSelf(lua_State* L, const ApiDesc& desc) {
    if (!desc.className)
        return;
    InstanceRef self = toInstance(L, 1);
    if (!self || !self->isA(desc.className))
        raiseError(L, std::string("Expected ':' not '.' calling member function ") + desc.debugName);
}

bool canAccess(lua_State* L, api::Security security) {
    int identity = threadInfo(L).identity;
    switch (security) {
    case api::Security::None: return true;
    case api::Security::LocalUser: return identity != 0 && identity != 2 && identity != 5;
    case api::Security::Plugin: return identity != 0 && identity != 2;
    case api::Security::RobloxScript: return identity == 3 || identity >= 6;
    case api::Security::Roblox: return identity >= 7;
    case api::Security::NotAccessible: return identity >= 7;
    default: return false;
    }
}

bool isVisible(lua_State* L, const Instance& inst) {
    switch (inst.guard) {
    case Guard::None: return true;
    case Guard::Unlisted:
    case Guard::Plugin: return canAccess(L, api::Security::Plugin);
    case Guard::RobloxScript: return canAccess(L, api::Security::RobloxScript);
    case Guard::RobloxEngine: return canAccess(L, api::Security::Roblox);
    }
    return true;
}

void pushProperty(lua_State* L, const InstanceRef& instance, const char* name) {
    if (auto stored = storedRegistry().find({instance->cls->name, name}); stored != storedRegistry().end()) {
        const std::string bytes = stored->second(instance);
        lua_pushlstring(L, bytes.data(), bytes.size());
        return;
    }
    if (const PropertyImpl* impl = findPropertyImpl(instance->cls, name); impl && impl->get)
        impl->get(L, instance);
    else
        dt::push(L, getProperty(*instance, name));
}

// by LeakD
void pushInstance(lua_State* L, const InstanceRef& inst) {
    if (!inst) {
        lua_pushnil(L);
        return;
    }
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kInstanceCacheKey);
    lua_rawgetp(L, -1, inst.get());
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        void* memory = lua_newuserdatataggedwithmetatable(L, sizeof(InstanceBox), kTagInstance);
        new (memory) InstanceBox{inst};
        if (!inst->isA("Instance")) {
            lua_rawgetp(L, LUA_REGISTRYINDEX, &kObjectMetatableKey);
            lua_setmetatable(L, -2);
        }
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, inst.get());
    }
    lua_remove(L, -2);
}

void pushUncachedInstance(lua_State* L, const InstanceRef& inst) {
    void* memory = lua_newuserdatataggedwithmetatable(L, sizeof(InstanceBox), kTagInstance);
    new (memory) InstanceBox{inst};
}

bool isInstanceCached(lua_State* L, const Instance& inst) {
    lua_rawcheckstack(L, 2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kInstanceCacheKey);
    lua_rawgetp(L, -1, const_cast<Instance*>(&inst));
    bool cached = !lua_isnil(L, -1);
    lua_pop(L, 2);
    return cached;
}

void setCachedInstance(lua_State* L, const Instance& inst, int valueIdx) {
    if (valueIdx)
        valueIdx = lua_absindex(L, valueIdx);
    lua_rawcheckstack(L, 2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kInstanceCacheKey);
    if (valueIdx)
        lua_pushvalue(L, valueIdx);
    else
        lua_pushnil(L);
    lua_rawsetp(L, -2, const_cast<Instance*>(&inst));
    lua_pop(L, 1);
}

// Discord: prostone_hel - leakd.fr
bool isScriptable(lua_State* L, const Instance& instance, const api::Member& member) {
    const auto& overrides = envOf(L).scriptableOverrides;
    if (!overrides.empty())
        if (auto it = overrides.find({instance.id, &member}); it != overrides.end())
            return it->second;
    return !(member.flags & api::kNotScriptable);
}

bool isScriptable(lua_State*, const api::Member& member) {
    return !(member.flags & api::kNotScriptable);
}

void openInstances(lua_State* L) {
    lua_newtable(L);
    lua_pushcfunction(L, instanceIndex, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, instanceNewIndex, nullptr);
    lua_setfield(L, -2, "__newindex");
    lua_pushcclosurek(L, instanceNamecall, nullptr, 0, resumeApi);
    lua_setfield(L, -2, "__namecall");
    lua_pushcfunction(L, instanceToString, nullptr);
    lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_newtable(L);
    for (int it = 0; (it = lua_rawiter(L, -2, it)) >= 0;)
        lua_rawset(L, -3);
    lua_pushliteral(L, "Object");
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kObjectMetatableKey);
    lua_pushliteral(L, "Instance");
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, kTagInstance);
    lua_setuserdatadtor(L, kTagInstance, instanceDestructor);

    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kInstanceCacheKey);

    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kMethodCacheKey);
}

// by LeakD - leakd.fr
}
