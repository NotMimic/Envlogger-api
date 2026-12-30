// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/key_order.h"
#include "lua.h"
#include "lualib.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace rbx {
namespace {

std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        size_t end = std::min(text.find(' ', at), text.size());
        out.emplace_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

constexpr std::pair<const char*, const char*> kGame[] = {
    {"BrickColor", "new DarkGray random Random New palette Black Green Gray Red Blue Yellow White"},
    {"CFrame", "fromEulerAnglesYXZ lookAt new fromEulerAnglesXYZ fromEulerAngles Angles fromAxisAngle fromMatrix "
        "fromOrientation identity fromRotationBetweenVectors lookAlong"},
    {"Color3", "toHSV new fromRGB fromHex fromHSV"},
    {"SharedTable", "cloneAndFreeze new clone isFrozen size increment update clear"},
    {"UDim2", "fromOffset fromScale new"},
    {"Vector3", "fromNormalId yAxis xAxis max fromAxis FromNormalId one zero new FromAxis min zAxis"},
    {"debug", "dumpheap resetmemorycategory profileend setmemorycategory dumpcodesize loadmodule info "
        "getmemorycategory traceback profilebegin dumprefs tracerefs"},
};

constexpr const char* kMetatables[] = {
    "__metatable __index __newindex __type __tostring __eq",
    "__tostring __type __eq __newindex __metatable __index __add __namecall __sub __mul",
    "__index __eq __newindex __tostring __metatable __namecall __type",
    "__type __index __newindex __tostring __metatable",
    "__index __newindex __metatable __tostring __namecall __type",
    "__type __eq __iter __metatable __index __newindex",
    "__newindex __index __metatable __tostring __add __type __sub __eq __unm",
    "__newindex __type __metatable __tostring __add __eq __index __namecall __sub __unm",
    "__tostring __newindex __index __metatable __namecall __add __type __sub __mul __eq __div __unm __idiv",
    "__newindex __unm __type __index __add __sub __eq __tostring __mul __div __metatable",
    "__type __index __newindex __namecall __metatable",
};

// by LeakD - leakd.fr
const char* metatableOrder(lua_State* L) {
    size_t count = 0;
    for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; lua_pop(L, 2))
        ++count;
    for (const char* order : kMetatables) {
        const std::vector<std::string> keys = words(order);
        bool all = keys.size() == count;
        for (size_t i = 0; all && i < keys.size(); ++i) {
            all = lua_rawgetfield(L, -1, keys[i].c_str()) != LUA_TNIL;
            lua_pop(L, 1);
        }
        if (all)
            return order;
    }
    return nullptr;
}

}

void refill(lua_State* L, int index, std::string_view order) {
    luaL_checkstack(L, 8, "key order");
    index = lua_absindex(L, index);
    const bool closed = lua_getreadonly(L, index);
    if (closed)
        lua_setreadonly(L, index, false);
    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, index)) {
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, -4);
    }
    lua_cleartable(L, index);
    for (const std::string& key : words(order)) {
        if (lua_rawgetfield(L, -1, key.c_str()) == LUA_TNIL) {
            lua_pop(L, 1);
            continue;
        }
        lua_rawsetfield(L, index, key.c_str());
        lua_pushnil(L);
        lua_rawsetfield(L, -2, key.c_str());
    }
    lua_pushnil(L);
    while (lua_next(L, -2)) {
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, index);
    }
    lua_pop(L, 1);
    if (closed)
        lua_setreadonly(L, index, true);
}

// leakd.fr
void orderGameTables(lua_State* L) {
    for (const auto& [name, order] : kGame) {
        lua_getglobal(L, name);
        if (lua_istable(L, -1))
            refill(L, -1, order);
        lua_pop(L, 1);
    }
}

void orderMetatables(lua_State* L) {
    auto order = [L] {
        if (lua_istable(L, -1))
            if (const char* keys = metatableOrder(L))
                refill(L, -1, keys);
        lua_pop(L, 1);
    };
    for (int tag = 0; tag < LUA_UTAG_LIMIT; ++tag) {
        lua_getuserdatametatable(L, tag);
        order();
    }
    lua_pushvector(L, 0, 0, 0);
    if (lua_getmetatable(L, -1))
        order();
    lua_pop(L, 1);
}

}
