// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"
#include "exec/system/crypto.h"

#include "api/api_db.h"
#include "datatypes/datatypes.h"
#include "engine/internal.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <string>

namespace rbx::exec::instances {
namespace {

const api::Member* findProperty(const Instance& instance, const std::string& name) {
    const api::Member* member = name.find('\0') == std::string::npos ? instance.cls->findMember(name) : nullptr;
    return member && member->kind == api::MemberKind::Property ? member : nullptr;
}

bool hidden(const api::Member& member) {
    return (member.flags & api::kNotScriptable) != 0;
}

std::string joinedTags(const Instance& instance) {
    std::string out;
    for (const std::string& tag : instance.tags) {
        if (!out.empty())
            out += '\0';
        out += tag;
    }
    return out;
}

void pushValue(lua_State* L, const InstanceRef& instance, const api::Member& member) {
    if (std::strcmp(member.name, "Tags") == 0) {
        std::string tags = joinedTags(*instance);
        lua_pushlstring(L, tags.data(), tags.size());
    } else if (std::strcmp(member.type.name, "BinaryString") != 0 && isScriptable(L, *instance, member) &&
               canAccess(L, member.read) && !(member.flags & api::kWriteOnly)) {
        pushMember(L, instance, member.name);
    } else {
        pushProperty(L, instance, member.name);
    }
}

// by LeakD
bool withoutValue(lua_State*, const Instance& instance, const api::Member& member) {
    const std::string_view type = member.type.name;
    return member.type.category == api::TypeCategory::DataType && type != "PhysicalProperties" && !type.ends_with('?') &&
           getProperty(instance, member).index() == 0;
}

[[noreturn]] void notFound(lua_State* L, const char*, const std::string& name) {
    luaL_error(L, "%s is not a valid property name", name.c_str());
}

int readHidden(lua_State* L, const char* function) {
    InstanceRef instance = instanceArg(L, 1, function);
    std::string name = stringArg(L, 2, function);
    const api::Member* member = findProperty(*instance, name);
    if (!member)
        notFound(L, function, name);
    if (hidden(*member) && withoutValue(L, *instance, *member))
        raiseError(L, std::string("Unable to get property ") + member->name + ", type " + member->type.name);
    pushValue(L, instance, *member);
    lua_pushboolean(L, hidden(*member));
    return 2;
}

int gethiddenproperty(lua_State* L) {
    return readHidden(L, "gethiddenproperty");
}

int gethiddenprop(lua_State* L) {
    return readHidden(L, "gethiddenprop");
}

int writeHidden(lua_State* L, const char* function) {
    InstanceRef instance = instanceArg(L, 1, function);
    std::string name = stringArg(L, 2, function);
    if (lua_isnone(L, 3))
        argError(L, 3, function, "any");
    lua_settop(L, 3);
    const api::Member* member = findProperty(*instance, name);
    if (!member)
        notFound(L, function, name);
    const bool wasHidden = hidden(*member);
    if (wasHidden && (std::strcmp(member->type.name, "Color3uint8") == 0 || withoutValue(L, *instance, *member)))
        raiseError(L, std::string("Unable to set property ") + member->name + ", type " + member->type.name);
    if (!wasHidden && isScriptable(L, *instance, *member) && canAccess(L, member->write)) {
        if (!writeMember(L))
            lua_error(L);
    } else if (std::strcmp(member->name, "Tags") == 0 && lua_type(L, 3) == LUA_TSTRING) {
        size_t length = 0;
        const char* text = lua_tolstring(L, 3, &length);
        std::string all(text, length);
        instance->tags.clear();
        for (size_t start = 0; start < all.size();) {
            size_t end = all.find('\0', start);
            end = end == std::string::npos ? all.size() : end;
            instance->tags.push_back(all.substr(start, end - start));
            start = end + 1;
        }
        std::sort(instance->tags.begin(), instance->tags.end());
    } else {
        std::string type = member->type.name;
        std::optional<Variant> value;
        if (member->type.category == api::TypeCategory::Class) {
            InstanceRef target = toInstance(L, 3);
            if (target || lua_isnil(L, 3))
                value = Variant(target);
        } else {
            value = dt::convert(L, 3, member->type);
        }
        if (!value)
            raiseError(L, std::string("Unable to assign property ") + member->name + ". " +
                              (member->type.category == api::TypeCategory::Enum ? "EnumItem" : type) + " expected, got " +
                              luaL_typename(L, 3));
        Env& env = envOf(L);
        if (auto* text = std::get_if<std::string>(&*value); text && env.memoryUsed + env.engineBytes + text->size() > env.memoryLimit)
            raiseError(L, "not enough memory");
        setProperty(L, instance, member->name, std::move(*value));
    }
    lua_pushboolean(L, wasHidden);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int sethiddenproperty(lua_State* L) {
    return writeHidden(L, "sethiddenproperty");
}

int sethiddenprop(lua_State* L) {
    return writeHidden(L, "sethiddenprop");
}

int pushProperties(lua_State* L, const char* function, bool (*keep)(const api::Member&)) {
    InstanceRef instance = instanceArg(L, 1, function);
    lua_newtable(L);
    for (const api::Class* cls = instance->cls; cls; cls = cls->super) {
        for (const api::Member& member : cls->ownMembers()) {
            if (member.kind != api::MemberKind::Property || (member.flags & api::kWriteOnly) || !keep(member))
                continue;
            lua_rawgetfield(L, -1, member.name);
            bool seen = !lua_isnil(L, -1);
            lua_pop(L, 1);
            if (seen)
                continue;
            pushValue(L, instance, member);
            lua_rawsetfield(L, -2, member.name);
        }
    }
    return 1;
}

int gethiddenproperties(lua_State* L) {
    return pushProperties(L, "gethiddenproperties", [](const api::Member& m) { return hidden(m) && std::strcmp(m.name, "Color3uint8") != 0; });
}

int getproperties(lua_State* L) {
    return pushProperties(L, "getproperties", [](const api::Member&) { return true; });
}

int isscriptable(lua_State* L) {
    InstanceRef instance = instanceArg(L, 1, "isscriptable");
    std::string name = stringArg(L, 2, "isscriptable");
    const api::Member* member = findProperty(*instance, name);
    lua_pushboolean(L, member ? isScriptable(L, *instance, *member) : envOf(L).scriptableNames.count({instance->id, name}) != 0);
    return 1;
}

int setscriptable(lua_State* L) {
    InstanceRef instance = instanceArg(L, 1, "setscriptable");
    std::string name = stringArg(L, 2, "setscriptable");
    bool state = booleanArg(L, 3, "setscriptable");
    const api::Member* member = findProperty(*instance, name);
    if (!member) {
        auto& names = envOf(L).scriptableNames;
        bool previous = names.count({instance->id, name}) != 0;
        if (state)
            names.insert({instance->id, name});
        else if (!state)
            names.erase({instance->id, name});
        lua_pushboolean(L, previous);
        return 1;
    }
    bool previous = isScriptable(L, *instance, *member);
    if (hidden(*member))
        envOf(L).scriptableOverrides[{instance->id, member}] = state;
    lua_pushboolean(L, previous);
    return 1;
}

// by LeakD - leakd.fr
std::string base64(const std::string& data) {
    static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t block = uint8_t(data[i]) << 16;
        if (i + 1 < data.size())
            block |= uint8_t(data[i + 1]) << 8;
        if (i + 2 < data.size())
            block |= uint8_t(data[i + 2]);
        out += alphabet[block >> 18];
        out += alphabet[(block >> 12) & 63];
        out += i + 1 < data.size() ? alphabet[(block >> 6) & 63] : '=';
        out += i + 2 < data.size() ? alphabet[block & 63] : '=';
    }
    return out;
}

int getbspval(lua_State* L) {
    InstanceRef instance = instanceArg(L, 1, "getbspval");
    std::string name = stringArg(L, 2, "getbspval");
    const api::Member* member = findProperty(*instance, name);
    if (!member || (std::strcmp(member->type.name, "BinaryString") != 0 && std::strcmp(member->type.name, "SharedString") != 0))
        return 0;
    std::string data;
    if (name == "Tags") {
        data = joinedTags(*instance);
    } else {
        pushProperty(L, instance, member->name);
        size_t size = 0;
        if (const char* text = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &size) : nullptr)
            data.assign(text, size);
        lua_pop(L, 1);
    }
    if (lua_toboolean(L, 3))
        data = base64(data);
    lua_pushlstring(L, data.data(), data.size());
    return 1;
}

int readPcd(lua_State* L, const char* function) {
    InstanceRef part = instanceArg(L, 1, function, "TriangleMeshPart");
    std::string data;
    if (auto it = part->properties.find("PhysicalConfigData"); it != part->properties.end())
        if (const std::string* text = std::get_if<std::string>(&it->second))
            data = *text;
    namespace crypto = rbx::exec::system::crypto;
    std::string hash = crypto::hex(crypto::digest(crypto::Hash::Md5, data)).substr(0, 16);
    for (char& c : hash)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    lua_pushlstring(L, hash.data(), hash.size());
    lua_pushlstring(L, data.data(), data.size());
    return 2;
}

// leakd.fr
int getpcd(lua_State* L) {
    return readPcd(L, "getpcd");
}

int getpcdprop(lua_State* L) {
    return readPcd(L, "getpcdprop");
}

int getproximitypromptduration(lua_State* L) {
    InstanceRef prompt = instanceArg(L, 1, "getproximitypromptduration", "ProximityPrompt");
    pushMember(L, prompt, "HoldDuration");
    return 1;
}

int setproximitypromptduration(lua_State* L) {
    InstanceRef prompt = instanceArg(L, 1, "setproximitypromptduration", "ProximityPrompt");
    double seconds = numberArg(L, 2, "setproximitypromptduration");
    setProperty(L, prompt, "HoldDuration", double(float(seconds)));
    return 0;
}

int isnetworkowner(lua_State* L) {
    InstanceRef part = instanceArg(L, 1, "isnetworkowner", "BasePart");
    Variant age = getProperty(*part, "ReceiveAge");
    const double* seconds = std::get_if<double>(&age);
    lua_pushboolean(L, !seconds || *seconds == 0);
    return 1;
}

int getsimulationradius(lua_State* L) {
    double radius = 1000;
    if (InstanceRef player = localPlayer(L))
        if (auto it = player->properties.find("SimulationRadius"); it != player->properties.end())
            if (const double* stored = std::get_if<double>(&it->second))
                radius = *stored;
    lua_pushnumber(L, radius);
    return 1;
}

int setsimulationradius(lua_State* L) {
    if (lua_type(L, 1) != LUA_TNUMBER)
        luaL_typeerrorL(L, 1, "number");
    if (!lua_isnoneornil(L, 2) && lua_type(L, 2) != LUA_TNUMBER)
        luaL_typeerrorL(L, 2, "number");
    if (InstanceRef player = localPlayer(L))
        setProperty(L, player, "SimulationRadius", double(float(lua_tonumber(L, 1))));
    return 0;
}

// by Prostone
void open(Env& env) {
    defineGlobal(env, "gethiddenproperty", gethiddenproperty);
    defineGlobal(env, "gethiddenprop", gethiddenprop);
    defineGlobal(env, "sethiddenproperty", sethiddenproperty);
    defineGlobal(env, "sethiddenprop", sethiddenprop);
    defineGlobal(env, "gethiddenproperties", gethiddenproperties);
    defineGlobal(env, "getproperties", getproperties);
    defineGlobal(env, "isscriptable", isscriptable);
    defineGlobal(env, "setscriptable", setscriptable);
    defineGlobal(env, "getbspval", getbspval);
    defineGlobal(env, "getpcd", getpcd);
    defineGlobal(env, "getpcdprop", getpcdprop);
    defineGlobal(env, "getproximitypromptduration", getproximitypromptduration);
    defineGlobal(env, "setproximitypromptduration", setproximitypromptduration);
    defineGlobal(env, "isnetworkowner", isnetworkowner);
    defineGlobal(env, "getsimulationradius", getsimulationradius);
    defineGlobal(env, "setsimulationradius", setsimulationradius);
}

const Module kModule{open};

}
}
