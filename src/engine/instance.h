// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include "core/types.h"
#include "engine/signal.h"
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct lua_State;
typedef int (*lua_CFunction)(lua_State* L);
typedef int (*lua_Continuation)(lua_State* L, int status);

namespace rbx {

class Env;
struct StandIn;

enum class Guard : uint8_t { None, Unlisted, Plugin, RobloxScript, RobloxEngine };

class PropertyTable : private std::map<std::string, Variant, std::less<>> {
    using Base = std::map<std::string, Variant, std::less<>>;

public:
    using Base::const_iterator;
    using Base::value_type;
    using Base::contains;
    using Base::empty;
    using Base::size;

    PropertyTable() = default;
    PropertyTable(const PropertyTable& other) : Base(other) {}
    PropertyTable(PropertyTable&& other) noexcept : Base(std::move(static_cast<Base&>(other))) { other.changed(true); }
    PropertyTable& operator=(const PropertyTable& other) {
        Base::operator=(other);
        changed(true);
        return *this;
    }

    const_iterator begin() const { return Base::begin(); }
    const_iterator end() const { return Base::end(); }
    const_iterator find(std::string_view name) const { return Base::find(name); }
    size_t count(std::string_view name) const { return Base::count(name); }
    Variant& operator[](const std::string& name) { return slot(name, true); }
    Variant& slot(const std::string& name, bool body) {
        const size_t before = size();
        Variant& value = Base::operator[](name);
        changed(size() != before);
        if (body && joins(name))
            assemblyChanged();
        return value;
    }
    void put(const std::string& name, Variant value) {
        if (!contains(name))
            slot(name, true) = std::move(value);
    }
    size_t erase(std::string_view name) {
        const auto at = Base::find(name);
        if (at == Base::end())
            return 0;
        if (joins(name))
            assemblyChanged();
        Base::erase(at);
        changed(true);
        return 1;
    }
    template <class F>
    void change(F each) {
        for (auto& [name, value] : static_cast<Base&>(*this))
            each(name, value);
        changed(false);
        assemblyChanged();
    }

// by LeakD
    uint32_t writes() const { return writes_; }
    const Variant* held(std::string_view name) const {
        const uintptr_t at = reinterpret_cast<uintptr_t>(name.data());
        Held& known = held_[(at >> 3 ^ at >> 7) % std::size(held_)];
        if (known.name != name.data()) {
            const auto it = Base::find(name);
            known = {name.data(), it != Base::end() ? &it->second : nullptr};
        }
        return known.value;
    }

    static uint64_t assemblies();
    static void assemblyChanged();

private:
    struct Held {
        const char* name = nullptr;
        const Variant* value = nullptr;
    };
    mutable Held held_[8];
    uint32_t writes_ = 1;

    static bool joins(std::string_view name) {
        switch (name.size()) {
        case 4: return name == "Size";
        case 5: return name == "Part0" || name == "Part1";
        case 7: return name == "Enabled";
        case 8: return name == "Anchored" || name == "Massless";
        case 11: return name == "Attachment0" || name == "Attachment1" || name == "IsKinematic" || name == "PrimaryPart";
        case 12: return name == "RootPriority";
        default: return false;
        }
    }
    void changed(bool names) {
        ++writes_;
        if (names)
            for (Held& known : held_)
                known = {};
    }
};

struct Styled {
    std::map<std::string, Variant, std::less<>> values;
    std::map<std::string, InstanceRef> parts;
};

// Discord: prostone_hel - leakd.fr
class Instance : public std::enable_shared_from_this<Instance> {
public:
    Instance() = default;
    const api::Class* cls = nullptr;
    uint64_t id = 0;
    std::string name;
    std::weak_ptr<Instance> parent;
    std::vector<InstanceRef> children;
    PropertyTable properties;
    std::map<std::string, Variant, std::less<>> attributes;
    std::vector<std::string> tags;
    std::map<std::string, SignalRef, std::less<>> signals;
    std::map<std::string, int, std::less<>> callbacks;
    size_t held = 0;
    bool destroyed = false;
    bool parentLocked = false;
    bool archivable = true;
    Guard guard = Guard::None;
    bool builtIn = false;
    std::shared_ptr<void> state;
    const void* stateTag = nullptr;
    std::vector<std::pair<const void*, std::shared_ptr<void>>> otherStates;
    std::shared_ptr<StandIn> standIn;
    std::shared_ptr<Styled> styled;
    std::weak_ptr<Instance> turner;
    Instance* nextDead = nullptr;

    bool isA(std::string_view className) const { return cls && cls->isA(className); }
    std::string fullName() const;
    InstanceRef findFirstChild(std::string_view childName, bool recursive = false) const;
    InstanceRef findFirstChildOfClass(std::string_view className) const;
    bool isDescendantOf(const Instance* ancestor) const;
    void collectDescendants(std::vector<InstanceRef>& out) const;
};

inline InstanceHandle handleTo(const InstanceRef& instance) { return {instance, instance ? instance->id : 0}; }

InstanceRef createInstance(Env& env, std::string_view className);
InstanceRef createInstance(Env& env, const api::Class& cls);

void setParent(lua_State* L, const InstanceRef& instance, const InstanceRef& newParent);
void destroyInstance(lua_State* L, const InstanceRef& instance);

void holds(Env& env, Instance& instance, size_t before, size_t now);
size_t variantBytes(const Variant& value);

// by LeakD - leakd.fr
Variant getProperty(const Instance& instance, const api::Member& member);
Variant getProperty(const Instance& instance, std::string_view name);
void setProperty(lua_State* L, const InstanceRef& instance, std::string_view name, Variant value);

bool storeProperty(lua_State* L, const InstanceRef& instance, const std::string& name, const Variant& value);
void tellChanges(lua_State* L, const InstanceRef& instance, std::string_view names);
void tellPropertyChanged(lua_State* L, const InstanceRef& instance, const std::string& name);
bool setComputed(lua_State* L, const InstanceRef& instance, const std::string& name, const Variant& value);
bool copyComputed(lua_State* L, const InstanceRef& instance, const std::string& name, const InstanceRef& from);

void registerMethod(const char* className, const char* method, lua_CFunction fn, lua_Continuation cont = nullptr,
    bool checkArguments = true);

using PropertyGetter = void (*)(lua_State* L, const InstanceRef& self);
using PropertySetter = void (*)(lua_State* L, const InstanceRef& self, int valueIdx);
void registerProperty(const char* className, const char* property, PropertyGetter get, PropertySetter set);

using StoredBytes = std::string (*)(const InstanceRef& self);
void registerStoredBytes(const char* className, const char* property, StoredBytes get);

using PropertyRule = bool (*)(lua_State* L, const InstanceRef& self, Variant& value);
using PropertyHook = void (*)(lua_State* L, const InstanceRef& self, const Variant& value);
void registerPropertyRule(const char* className, const char* property, PropertyRule rule);
enum RangeFlag : unsigned {
    kIgnoredOutside = 1,
    kNaNRefused = 2,
    kNaNIsLow = 4,
};
struct PropertyRange {
    double low, high;
    unsigned how = 0;
};
void registerPropertyRange(const char* className, const char* property, const PropertyRange& range);
enum class Tells {
    Change,
    OtherValue,
    EveryWrite,
};
void registerPropertyEvents(const char* className, const char* property, const char* events, Tells when = Tells::Change);
void registerPropertyHook(const char* className, const char* property, PropertyHook hook);
void registerQuietProperty(const char* className, const char* property);

void setCallback(lua_State* L, const InstanceRef& instance, const char* name, int idx);
bool pushCallback(lua_State* L, const Instance& instance, const char* name);
void pushProperty(lua_State* L, const InstanceRef& instance, const char* name);

// leakd.fr
InstanceRef checkInstance(lua_State* L, int idx, const char* className = nullptr);

bool canAccess(lua_State* L, api::Security security);

bool isVisible(lua_State* L, const Instance& instance);

void hookInstanceMethod(lua_State* L, const char* name, int idx, lua_CFunction fn, lua_Continuation cont = nullptr, bool engines = false);
void hideInstanceMember(lua_State* L, const char* name);

void pushUncachedInstance(lua_State* L, const InstanceRef& instance);
bool isInstanceCached(lua_State* L, const Instance& instance);
void setCachedInstance(lua_State* L, const Instance& instance, int valueIdx);

bool isScriptable(lua_State* L, const Instance& instance, const api::Member& member);
bool isScriptable(lua_State* L, const api::Member& member);

const Variant* heldProperty(const Instance& instance, std::string_view name);
const Variant* defaultProperty(const Instance& instance, std::string_view name);

uint64_t partsMoved();
void partsHaveMoved();

}
