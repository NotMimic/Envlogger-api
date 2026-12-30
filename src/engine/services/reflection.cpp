// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/services/common.h"
#include "engine/suppose.h"

#include <cmath>
#include <string>
#include <string_view>

namespace rbx {
namespace {

[[noreturn]] void missing(lua_State* L, int param) {
    raiseError(L, "Argument " + std::to_string(param) + " missing or nil");
}

[[noreturn]] void mistyped(lua_State* L, int idx, std::string_view type) {
    raiseError(L, "Unable to cast " + dt::castName(L, idx) + " to " + std::string(type));
}

bool optionalBeyondDump(const api::Member& member, const api::Param& p) {
    std::string_view name = p.name;
    return name == "teleportData" || name == "headers" ||
           (name == "args" && std::string_view(member.name) == "FormatByKey") ||
           (name == "message" && std::string_view(member.name) == "PublishAsync");
}

bool wantsVariant(const api::Member& member) {
    std::string_view name = member.name;
    return (name == "SetParameter" && std::string_view(member.params[0].name) == "key") ||
           name == "SetField" || name == "SetServerAttribute" || name == "SetTeleportSetting" || name == "LoadCharacterWithAvatarRulesAsync" ||
           name == "InsertKeyValue";
}

bool takesBufferAlone(const api::Member& member) {
    for (std::string_view name : {"Base64Encode", "Base64Decode", "ComputeBufferHash", "CompressBuffer", "DecompressBuffer", "GetDecompressedBufferSize"})
        if (name == member.name)
            return true;
    return false;
}

void asString(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TSTRING)
        return;
    const std::string text = dt::variantText(L, idx);
    lua_pushlstring(L, text.data(), text.size());
    lua_replace(L, idx);
}

// Discord: prostone_hel - leakd.fr
void asNumber(lua_State* L, int idx, std::string_view type) {
    if (lua_isboolean(L, idx)) {
        lua_pushnumber(L, lua_toboolean(L, idx));
        lua_replace(L, idx);
    } else if (!lua_isnumber(L, idx)) {
        mistyped(L, idx, type);
    } else if (type == "int" || type == "int64" || type == "User") {
        const double given = lua_tonumber(L, idx), near = std::round(given);
        const double whole = type == "int" ? double(dt::toInt32(near)) : double(dt::toInt64(near));
        if (whole != given) {
            lua_pushnumber(L, whole);
            lua_replace(L, idx);
        }
    }
}

void asBool(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TNUMBER) {
        lua_pushboolean(L, lua_tonumber(L, idx) != 0);
        lua_replace(L, idx);
    } else if (!lua_isboolean(L, idx)) {
        mistyped(L, idx, "bool");
    }
}

template <class T>
bool holds(lua_State* L, int idx) {
    std::optional<Variant> v = dt::toVariant(L, idx);
    return v && std::holds_alternative<T>(*v);
}

void asDataType(lua_State* L, int idx, std::string_view type) {
    bool ok = true;
    if (type == "Function")
        ok = lua_isfunction(L, idx);
    else if (type == "Vector3")
        ok = lua_isvector(L, idx);
    else if (type == "Vector2")
        ok = holds<Vector2>(L, idx);
    else if (type == "CFrame" || type == "CoordinateFrame")
        ok = holds<CFrame>(L, idx);
    else if (type == "Color3")
        ok = holds<Color3>(L, idx);
    else if (type == "UDim2")
        ok = holds<UDim2>(L, idx);
    else if (type == "NumberRange")
        ok = holds<NumberRange>(L, idx);
    else if (type == "Instances" && !lua_istable(L, idx))
        raiseError(L, std::string("Expected table argument, got ") + lua_typename(L, lua_type(L, idx)));
    else if (type == "RaycastParams")
        ok = dt::toRaycastParams(L, idx) != nullptr;
    else if (type == "buffer")
        ok = lua_isbuffer(L, idx);
    else if (type == "User") {
        if (const std::optional<double> id = dt::userIdOf(L, idx)) {
            lua_pushnumber(L, *id);
            lua_replace(L, idx);
            return;
        }
        return asNumber(L, idx, type);
    }
    else
        return;
    if (!ok)
        mistyped(L, idx, type == "CFrame" ? std::string_view("CoordinateFrame") : type);
}

// by LeakD - leakd.fr
void checkType(lua_State* L, int idx, const api::ValueType& valueType, std::string_view type) {
    switch (valueType.category) {
    case api::TypeCategory::Primitive:
        if (type == "string")
            asString(L, idx);
        else if (type == "bool")
            asBool(L, idx);
        else
            asNumber(L, idx, type);
        return;
    case api::TypeCategory::Enum:
        if ((type == "HumanoidStateType" || type == "Button" || type == "Status") && lua_type(L, idx) == LUA_TSTRING)
            return;
        if (!dt::convert(L, idx, api::ValueType{api::TypeCategory::Enum, type.data()}))
            mistyped(L, idx, type);
        return;
    case api::TypeCategory::Class:
        if (!toInstance(L, idx))
            raiseError(L, "Unable to cast value to Object");
        return;
    case api::TypeCategory::Group:
        if (type == "Array" && (!lua_istable(L, idx) || dt::castName(L, idx) == "Dictionary"))
            mistyped(L, idx, type);
        if (type == "Dictionary" && (!lua_istable(L, idx) || lua_objlen(L, idx) > 0))
            mistyped(L, idx, type);
        return;
    case api::TypeCategory::DataType: asDataType(L, idx, type); return;
    }
}

}

void checkArguments(lua_State* L, const api::Member& member) {
    if (member.flags & api::kInternalTest)
        raiseError(L, std::string("The current thread cannot call '") + member.name + "' (lacking capability InternalTest)");
    if (member.flags & api::kCustomLuaState)
        return;
    lua_rawcheckstack(L, 4);
    const int given = lua_gettop(L) - 1;
    int defaulted = member.paramCount + 1;
    for (int i = member.paramCount; i >= 1; --i)
        if (member.params[i - 1].defaultValue)
            defaulted = i;
    for (int i = member.paramCount; i >= 1; --i) {
        const api::Param& p = member.params[i - 1];
        std::string type = p.type.name;
        if (type == "Tuple")
            continue;
        if (type == "Instances" && std::string_view(member.name) == "SerializeInstancesAsync")
            type = "Objects";
        const bool nullable = !type.empty() && type.back() == '?';
        if (nullable)
            type.pop_back();
        const bool omittable = nullable || (type == "Variant" && !wantsVariant(member)) || p.defaultValue || i > defaulted || optionalBeyondDump(member, p);
        const int idx = i + 1;
        if (type == "buffer" && i <= given && !lua_isbuffer(L, idx) && takesBufferAlone(member))
            missing(L, i);
        if (i > given) {
            if (!omittable)
                missing(L, i);
            continue;
        }
        if (lua_isnil(L, idx)) {
            if (!omittable && type != "Variant" && p.type.category != api::TypeCategory::Class)
                missing(L, i);
            continue;
        }
        suppose::convertValue(L, idx, type);
        if (p.type.category == api::TypeCategory::Class)
            if (const InstanceRef given = toInstance(L, idx); given && !given->isA(type))
                suppose::fitClass(L, given, type);
        checkType(L, idx, p.type, type);
    }
}

// leakd.fr
}
