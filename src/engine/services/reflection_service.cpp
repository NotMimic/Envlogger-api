// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media.h"

#include "datatypes/internal.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace rbx::services {
namespace {

#include "engine/services/reflection_data.inc"

const ReflectedClass* reflected(std::string_view name) {
    auto it = std::lower_bound(std::begin(kReflectedClasses), std::end(kReflectedClasses), name,
        [](const ReflectedClass& c, std::string_view n) { return c.name < n; });
    return it != std::end(kReflectedClasses) && it->name == name ? &*it : nullptr;
}

ReflectedMember details(const api::Class& owner, const api::Member& member) {
    const std::string key = std::string(owner.name) + "." + member.name;
    auto it = std::lower_bound(std::begin(kReflectedMembers), std::end(kReflectedMembers), std::string_view(key),
        [](const ReflectedMember& m, std::string_view n) { return m.name < n; });
    if (it != std::end(kReflectedMembers) && it->name == key)
        return *it;
    return {member.name, nullptr, "", "", nullptr, false, false, false};
}

}

bool describedByClient(std::string_view className) { return reflected(className) != nullptr; }

namespace {

bool namedByClient(const char* name) {
    return reflected(name) || std::binary_search(std::begin(kHiddenClasses), std::end(kHiddenClasses), std::string_view(name),
                                  [](std::string_view a, std::string_view b) { return a < b; });
}

void freeze(lua_State* L) { lua_setreadonly(L, -1, true); }

void closeField(lua_State* L, const char* key) {
    freeze(L);
    lua_rawsetfield(L, -2, key);
}

// leakd.fr
std::vector<std::string_view> capabilitiesIn(std::string_view list) {
    std::vector<std::string_view> out;
    while (!list.empty()) {
        const size_t end = std::min(list.find(" | "), list.size());
        out.push_back(list.substr(0, end));
        list.remove_prefix(std::min(end + 3, list.size()));
    }
    return out;
}

char kCapabilitiesNew = 0, kRaycastParamsNew = 0, kOverlapParamsNew = 0;

void setPermit(lua_State* L, const char* key, const char* capabilities) {
    if (!capabilities)
        return;
    pushKept(L, &kCapabilitiesNew);
    int count = 0;
    for (std::string_view name : capabilitiesIn(capabilities)) {
        Variant item = enumValue("SecurityCapability", std::string(name).c_str());
        if (const EnumValue* e = std::get_if<EnumValue>(&item); e && e->item) {
            dt::push(L, item);
            ++count;
        }
    }
    lua_call(L, count, 1);
    lua_rawsetfield(L, -2, key);
}

void setDeprecation(lua_State* L, bool deprecated, const char* preferred) {
    if (deprecated)
        setField(L, "DeprecationMessage", preferred && *preferred ? "Use `" + std::string(preferred) + "` instead." : std::string());
}

struct TypeNames {
    const char* api;
    const char* engine;
    const char* script;
};
constexpr TypeNames kTypes[] = {{"bool", "bool", "boolean"}, {"int", "int", "number"}, {"int64", "int64", "number"},
    {"float", "float", "number"}, {"double", "double", "number"}, {"string", "string", "string"}, {"Array", "ValueArray", "table"},
    {"Dictionary", "ValueTable", "table"}, {"Map", "ValueMap", "Map"}, {"Variant", "Variant", nullptr}, {"Tuple", "Tuple", "..."},
    {"null", "Void", nullptr}, {"void", "Void", nullptr}, {"CFrame", "CoordinateFrame", "CFrame"}, {"CoordinateFrame", "CoordinateFrame", "CFrame"},
    {"OptionalCoordinateFrame", "OptionalCoordinateFrame", "CFrame"}, {"Rect", "Rect2D", "Rect"}, {"buffer", "Buffer", "buffer"},
    {"Function", "WeakFunctionRef", "Function"}, {"ContentId", "ContentId", "string"}, {"ProtectedString", "ProtectedString", "string"},
    {"Region3int16", "Region3Int16", "Region3int16"}, {"Vector3int16", "Vector3Int16", "Vector3int16"},
    {"RBXScriptSignal", "EventInstance", "EventInstance"}, {"RBXScriptConnection", "Connection", "Connection"},
    {"Color3uint8", "Color3uint8", nullptr}, {"BinaryString", "BinaryString", nullptr}, {"SharedString", "SharedString", nullptr},
    {"NetAssetRef", "NetAssetRef", nullptr}, {"SystemAddress", "SystemAddress", nullptr}, {"User", "User", nullptr},
    {"AdReward", "AdReward", nullptr}, {"ValueCurveKey", "ValueCurveKey", nullptr}, {"CollectionHandle", "CollectionHandle", nullptr},
    {"ScopedInstanceIdentity", "ScopedInstanceIdentity", nullptr}};

// by Prostone
void setType(lua_State* L, const char* key, const api::ValueType& type, bool property) {
    std::string name = type.name;
    const bool optional = !name.empty() && name.back() == '?';
    if (optional)
        name.pop_back();
    lua_newtable(L);
    if (type.category == api::TypeCategory::Enum) {
        setField(L, "EngineType", std::string("Enum"));
        setField(L, "EnumType", name);
        setField(L, "ScriptType", std::string("EnumItem"));
    } else if (type.category == api::TypeCategory::Class || name == "Instances") {
        const api::Class* cls = api::findClass(name == "Instances" ? "Instance" : name);
        const bool instance = !cls || cls->isA("Instance");
        const std::string engine = name == "Instances" ? name : property ? "RefType" : instance ? "Instance" : "Object";
        setField(L, "EngineType", engine);
        setField(L, "InstanceType", std::string(cls ? cls->name : name.c_str()));
        setField(L, "ScriptType", std::string(engine == "RefType" ? "Instance" : engine.c_str()));
    } else {
        const auto it = std::find_if(std::begin(kTypes), std::end(kTypes), [&](const TypeNames& t) { return name == t.api; });
        const bool known = it != std::end(kTypes);
        setField(L, "EngineType", known ? std::string(it->engine) : name);
        if (!known || it->script) {
            const bool shown = optional && type.category == api::TypeCategory::DataType && name != "CoordinateFrame";
            setField(L, "ScriptType", (known ? std::string(it->script) : name) + (shown ? "?" : ""));
        }
    }
    closeField(L, key);
}

void setDefault(lua_State* L, const api::Param& p) {
    if (!p.defaultValue)
        return;
    const std::string_view type = p.type.name, text = p.defaultValue;
    if (type == "bool")
        setField(L, "DefaultValue", text == "true");
    else if (type == "int" || type == "int64" || type == "float" || type == "double")
        setField(L, "DefaultValue", std::strtod(p.defaultValue, nullptr));
    else if (type == "string")
        setField(L, "DefaultValue", std::string(text));
    else if (p.type.category == api::TypeCategory::Enum)
        setField(L, "DefaultValue", enumValue(p.type.name, p.defaultValue));
    else if (type == "Vector3") {
        Vector3 v;
        char* end = nullptr;
        v.x = std::strtof(p.defaultValue, &end);
        v.y = *end ? std::strtof(end + 1, &end) : 0;
        v.z = *end ? std::strtof(end + 1, &end) : 0;
        setField(L, "DefaultValue", v);
    } else if (type == "RaycastParams" || type == "OverlapParams") {
        pushKept(L, type == "RaycastParams" ? &kRaycastParamsNew : &kOverlapParamsNew);
        lua_call(L, 0, 1);
        lua_rawsetfield(L, -2, "DefaultValue");
    }
}

// made by Prostone - leakd.fr
void setParameters(lua_State* L, const api::Class& owner, const api::Member& member) {
    lua_createtable(L, member.paramCount, 0);
    for (int i = 0; i < member.paramCount; ++i) {
        const api::Param& p = member.params[i];
        lua_newtable(L);
        setField(L, "Name", std::string(p.name));
        if (member.kind == api::MemberKind::Event && !std::strcmp(owner.name, "Object") && !std::strcmp(member.name, "Changed"))
            setType(L, "Type", {api::TypeCategory::DataType, "Property"}, false);
        else
            setType(L, "Type", p.type, false);
        setDefault(L, p);
        freeze(L);
        lua_rawseti(L, -2, i + 1);
    }
    closeField(L, "Parameters");
}

struct Filter {
    const api::Class* isA = nullptr;
    bool unknownIsA = false, excludeDisplay = false, excludeInherited = false;
    int security = 0;

    bool takes(const api::Class& cls) const { return !unknownIsA && (!isA || cls.isA(isA->name)); }
};

std::string nameArgument(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        raiseError(L, "Argument 2 missing or nil");
    return std::get<std::string>(checkValue(L, 2, {api::TypeCategory::Primitive, "string"}));
}

Filter readFilter(lua_State* L, int idx, const char* kind) {
    Filter out;
    if (lua_isnoneornil(L, idx))
        return out;
    if (!lua_istable(L, idx))
        castError(L, idx, "Dictionary");
    auto refuse = [&](const char* field, const char* type) {
        raiseError(L, std::string(kind) + "'s " + field + " field is expected to be type " + type);
    };
    if (pushField(L, idx, "IsA")) {
        if (lua_type(L, -1) != LUA_TSTRING)
            refuse("IsA", "string");
        out.isA = api::findClass(lua_tostring(L, -1));
        out.unknownIsA = !out.isA;
        lua_pop(L, 1);
    }
    for (auto [field, value] : {std::pair{"ExcludeDisplay", &out.excludeDisplay}, std::pair{"ExcludeInherited", &out.excludeInherited}})
        if (pushField(L, idx, field)) {
            if (!lua_isboolean(L, -1))
                refuse(field, "bool");
            *value = lua_toboolean(L, -1) != 0;
            lua_pop(L, 1);
        }
    if (pushField(L, idx, "Security")) {
        if (dt::typeOfName(L, -1) != "SecurityCapabilities")
            refuse("Security", "SecurityCapabilities");
        out.security = lua_gettop(L);
    }
    return out;
}

// LeakD Env Logger
bool permitted(lua_State* L, const Filter& filter, const char* capabilities) {
    if (!filter.security)
        return true;
    if (!capabilities)
        return false;
    lua_newtable(L);
    setPermit(L, "wanted", capabilities);
    Quietly quietly(L);
    lua_getfield(L, filter.security, "Contains");
    lua_pushvalue(L, filter.security);
    lua_rawgetfield(L, -3, "wanted");
    lua_call(L, 2, 1);
    const bool yes = lua_toboolean(L, -1) != 0;
    lua_pop(L, 2);
    return yes;
}

void pushClass(lua_State* L, const api::Class& cls, const ReflectedClass& more, const Filter& filter) {
    lua_newtable(L);
    setField(L, "Name", std::string(cls.name));
    if (cls.super)
        setField(L, "Superclass", std::string(cls.super->name));
    if (more.serialized)
        setField(L, "Serialized", true);
    std::vector<std::string> below;
    for (const api::Class& other : api::allClasses())
        if (other.super == &cls && namedByClient(other.name))
            below.emplace_back(other.name);
    if (!below.empty()) {
        std::sort(below.begin(), below.end());
        pushStrings(L, below);
        closeField(L, "Subclasses");
    }
    lua_newtable(L);
    setPermit(L, "New", more.create);
    setPermit(L, "GetService", more.service);
    closeField(L, "Permits");
    if (!filter.excludeDisplay) {
        lua_newtable(L);
        setField(L, "Category", std::string("General"));
        setDeprecation(L, more.preferred && *more.preferred, more.preferred);
        closeField(L, "Display");
    }
    freeze(L);
}

// by LeakD
constexpr std::string_view kBasicClasses[] = {"BevelMesh", "ConfigSnapshot", "ControllerSensor", "FaceInstance", "Light", "MLSession",
    "Path", "RecommendationPages", "StandardPages", "Translator", "TriangleMeshPart"};

bool listed(lua_State* L, const ReflectedClass& more, const Filter& filter) {
    if (!filter.security || more.open || permitted(L, filter, more.create) || permitted(L, filter, more.service))
        return true;
    return std::find(std::begin(kBasicClasses), std::end(kBasicClasses), more.name) != std::end(kBasicClasses) && permitted(L, filter, "Basic");
}

int getClass(lua_State* L) {
    const Filter filter = readFilter(L, 3, "ReflectionClassFilter");
    const std::string name = nameArgument(L);
    const ReflectedClass* more = reflected(name);
    const api::Class* cls = more ? api::findClass(name) : nullptr;
    if (cls && filter.takes(*cls) && listed(L, *more, filter))
        pushClass(L, *cls, *more, filter);
    else
        lua_pushnil(L);
    return 1;
}

int getClasses(lua_State* L) {
    const Filter filter = readFilter(L, 2, "ReflectionClassFilter");
    lua_newtable(L);
    int n = 0;
    Env& env = envOf(L);
    for (const ReflectedClass& more : kReflectedClasses) {
        const api::Class* cls = api::findClass(more.name);
        if (!cls || !filter.takes(*cls) || env.expired() || !listed(L, more, filter))
            continue;
        pushClass(L, *cls, more, filter);
        lua_rawseti(L, -2, ++n);
    }
    freeze(L);
    return 1;
}

void pushMember(lua_State* L, const api::Class& owner, const api::Member& member, const ReflectedMember& more, const Filter& filter) {
    const bool property = member.kind == api::MemberKind::Property;
    lua_newtable(L);
    setField(L, "Name", std::string(member.name));
    setField(L, "Owner", std::string(owner.name));
    if (!filter.excludeDisplay) {
        lua_newtable(L);
        if (property && more.category)
            setField(L, "Category", std::string(more.category));
        setDeprecation(L, (member.flags & api::kDeprecated) != 0, member.preferredName);
        closeField(L, "Display");
    }
    lua_newtable(L);
    if (property) {
        setPermit(L, "Read", more.read);
        if (!(member.flags & api::kReadOnly) && member.write == api::Security::None)
            setPermit(L, "Write", more.write);
    } else if (member.read == api::Security::None) {
        if (member.kind == api::MemberKind::Event) {
            setPermit(L, "Listen", more.read);
        } else {
            setPermit(L, "Call", more.read);
            if (more.parallel)
                setPermit(L, "CallParallel", more.read);
        }
    }
    closeField(L, "Permits");
    if (property) {
        setField(L, "Serialized", more.serialized);
        setType(L, "Type", member.type, true);
        if (more.content)
            setField(L, "ContentType", enumValue("AssetType", more.content));
    } else {
        setParameters(L, owner, member);
        if (member.kind == api::MemberKind::Function) {
            setField(L, "ReleaseState", std::string(more.ephemeral ? "Ephemeral" : "Stable"));
            setType(L, "ReturnType", member.type, false);
        }
    }
    freeze(L);
}

// Discord: prostone_hel - leakd.fr
template <api::MemberKind Kind>
int getMembers(lua_State* L) {
    constexpr const char* kFilters[] = {"ReflectionPropertyFilter", "ReflectionMethodFilter", "ReflectionEventFilter"};
    const Filter filter = readFilter(L, 3, kFilters[int(Kind)]);
    const std::string name = nameArgument(L);
    const api::Class* cls = namedByClient(name.c_str()) ? api::findClass(name) : nullptr;
    if (!cls) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    int n = 0;
    std::vector<std::string_view> seen;
    for (const api::Class* owner = cls; owner && !(filter.excludeInherited && owner != cls); owner = owner->super)
        for (const bool yields : {false, true})
            for (const api::Member& member : owner->ownMembers()) {
                if (member.kind != Kind || ((member.flags & api::kYields) != 0) != yields)
                    continue;
                if ((Kind == api::MemberKind::Property && (member.read != api::Security::None || (member.flags & api::kCloudRead))) ||
                    std::find(seen.begin(), seen.end(), member.name) != seen.end())
                    continue;
                seen.push_back(member.name);
                const ReflectedMember more = details(*owner, member);
                if (!permitted(L, filter, more.read))
                    continue;
                pushMember(L, *owner, member, more, filter);
                lua_rawseti(L, -2, ++n);
            }
    freeze(L);
    return 1;
}

constexpr int kMaxTables = 10'000;

struct RegistryData {
    int ref = 0;
    int count = 0;
};

void pushRegistry(lua_State* L) {
    RegistryData& data = stateOf<RegistryData>(self(L));
    if (!data.ref) {
        lua_newtable(L);
        data.ref = lua_ref(L, -1);
        return;
    }
    lua_getref(L, data.ref);
}

// by LeakD - leakd.fr
int getSharedTable(lua_State* L) {
    Args args(L);
    const std::string& name = args.str(1);
    pushRegistry(L);
    pushText(L, name);
    lua_rawget(L, -2);
    if (lua_isnil(L, -1)) {
        RegistryData& data = stateOf<RegistryData>(self(L));
        if (++data.count > kMaxTables)
            raiseError(L, "not enough memory");
        lua_pop(L, 1);
        dt::pushSharedTable(L);
        pushText(L, name);
        lua_pushvalue(L, -2);
        lua_rawset(L, -4);
    }
    dt::pushSameSharedTable(L, lua_gettop(L));
    return 1;
}

int setSharedTable(lua_State* L) {
    Args args(L);
    pushRegistry(L);
    pushText(L, args.str(1));
    if (args.given(2)) {
        RegistryData& data = stateOf<RegistryData>(self(L));
        if (++data.count > kMaxTables)
            raiseError(L, "not enough memory");
        lua_pushvalue(L, Args::at(2));
    } else {
        lua_pushnil(L);
    }
    lua_rawset(L, -3);
    return 0;
}

}

void openReflectionService(Env& env) {
    keepConstructor(env, &kCapabilitiesNew, "SecurityCapabilities", "new");
    keepConstructor(env, &kRaycastParamsNew, "RaycastParams", "new");
    keepConstructor(env, &kOverlapParamsNew, "OverlapParams", "new");
    registerMethod("ReflectionService", "GetClass", getClass);
    registerMethod("ReflectionService", "GetClasses", getClasses);
    registerMethod("ReflectionService", "GetPropertiesOfClass", getMembers<api::MemberKind::Property>);
    registerMethod("ReflectionService", "GetMethodsOfClass", getMembers<api::MemberKind::Function>);
    registerMethod("ReflectionService", "GetEventsOfClass", getMembers<api::MemberKind::Event>);
    registerMethod("SharedTableRegistry", "GetSharedTable", getSharedTable, nullptr, false);
    registerMethod("SharedTableRegistry", "SetSharedTable", setSharedTable);
}

// leakd.fr
}
