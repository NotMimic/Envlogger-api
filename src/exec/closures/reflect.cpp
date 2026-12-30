// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "engine/internal.h"
#include "exec/exec.h"

#include "lua.h"
#include "lualib.h"

#include "ldo.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"

#include <algorithm>
#include <cmath>

namespace rbx::exec::closures {
namespace {

int getrawmetatable(lua_State* L) {
    if (lua_isnone(L, 1))
        luaL_error(L, "missing argument #1");
    if (!lua_getmetatable(L, 1))
        lua_pushnil(L);
    return 1;
}

int setrawmetatable(lua_State* L) {
    if (lua_gettop(L) < 2)
        luaL_error(L, "missing argument #%d", lua_gettop(L) + 1);
    if (!lua_isnil(L, 2) && !lua_istable(L, 2))
        expected(L, 2, "nil or table");
    lua_settop(L, 2);
    lua_setmetatable(L, 1);
    return 1;
}

void changeReadonly(lua_State* L, bool readonly) {
    lua_setreadonly(L, 1, readonly);
    readonlyChanged(L, 1, readonly);
}

int setreadonly(lua_State* L) {
    needType(L, 1, LUA_TTABLE);
    needType(L, 2, LUA_TBOOLEAN);
    changeReadonly(L, lua_toboolean(L, 2) != 0);
    return 0;
}

// leakd.fr
int isreadonly(lua_State* L) {
    needType(L, 1, LUA_TTABLE);
    lua_pushboolean(L, lua_getreadonly(L, 1));
    return 1;
}

int makereadonly(lua_State* L) {
    needType(L, 1, LUA_TTABLE);
    changeReadonly(L, true);
    return 0;
}

int makewritable(lua_State* L) {
    needType(L, 1, LUA_TTABLE);
    changeReadonly(L, false);
    return 0;
}

int getnamecallmethod(lua_State* L) {
    if (const char* name = lua_namecallatom(L, nullptr))
        lua_pushstring(L, name);
    else
        lua_pushnil(L);
    return 1;
}

int setnamecallmethod(lua_State* L) {
    needType(L, 1, LUA_TSTRING);
    std::string name = needString(L, 1);
    luaC_threadbarrier(L);
    L->namecall = luaS_newlstr(L, name.data(), name.size());
    return 0;
}

int getthreadidentity(lua_State* L) {
    lua_pushinteger(L, threadInfo(L).identity);
    return 1;
}

int setthreadidentity(lua_State* L) {
    needType(L, 1, LUA_TNUMBER);
    double identity = lua_tonumber(L, 1);
    threadInfo(L).identity = std::isfinite(identity) ? int(std::clamp(identity, 0.0, 8.0)) : 0;
    return 0;
}

// by Prostone
int identifyexecutor(lua_State* L) {
    const Config& config = envOf(L).config;
    lua_pushlstring(L, config.executorName.data(), config.executorName.size());
    lua_pushlstring(L, config.executorVersion.data(), config.executorVersion.size());
    return 2;
}

int getgenv(lua_State* L) {
    lua_getref(L, envOf(L).genvRef);
    return 1;
}

int getrenv(lua_State* L) {
    lua_getref(L, envOf(L).renvRef);
    return 1;
}

void pushTable(lua_State* L, LuaTable* table) {
    lua_rawcheckstack(L, 1);
    luaC_threadbarrier(L);
    sethvalue(L, L->top, table);
    incr_top(L);
}

int gettenv(lua_State* L) {
    needType(L, 1, LUA_TTHREAD);
    pushTable(L, lua_tothread(L, 1)->gt);
    return 1;
}

int isourthread(lua_State* L) {
    needType(L, 1, LUA_TTHREAD);
    lua_pushboolean(L, !hasMark(L, Mark::Foreign, 1));
    return 1;
}

LuaTable* environmentArgument(lua_State* L) {
    switch (lua_type(L, 1)) {
    case LUA_TFUNCTION: return closureAt(L, 1)->env;
    case LUA_TTHREAD: return lua_tothread(L, 1)->gt;
    case LUA_TTABLE: return static_cast<LuaTable*>(const_cast<void*>(lua_topointer(L, 1)));
    case LUA_TNONE:
    case LUA_TNIL:
    case LUA_TBOOLEAN: return L->gt;
    default: expected(L, 1, "function, table or thread");
    }
}

// made by Prostone - leakd.fr
int getsafeenv(lua_State* L) {
    if (lua_isboolean(L, 1))
        luaL_error(L, "failed to get environment");
    lua_pushboolean(L, environmentArgument(L)->safeenv);
    return 1;
}

int setsafeenv(lua_State* L) {
    if (lua_gettop(L) == 0)
        luaL_error(L, "failed to get environment");
    LuaTable* environment = environmentArgument(L);
    bool safe = true;
    if (lua_isboolean(L, 1))
        safe = lua_toboolean(L, 1) != 0;
    else if (!lua_isnone(L, 2))
        safe = lua_toboolean(L, 2) != 0;
    environment->safeenv = safe;
    lua_pushboolean(L, safe);
    return 1;
}

int isuntouched(lua_State* L) {
    if (lua_gettop(L) != 0 && !lua_isboolean(L, 1)) {
        if (!lua_isfunction(L, 1) && !lua_istable(L, 1) && !lua_isthread(L, 1) && !lua_isnil(L, 1))
            luaL_error(L, "failed to get environment");
        if (lua_gettop(L) < 2)
            luaL_error(L, "missing argument #2 to 'isuntouched' (boolean expected)");
        if (!lua_isboolean(L, 2))
            luaL_typeerrorL(L, 2, "boolean");
    }
    return setsafeenv(L);
}

void openReflection(Env& env) {
    defineGlobal(env, "getrawmetatable", getrawmetatable);
    defineInLibrary(env, "debug", "getmetatable", getrawmetatable);
    defineGlobal(env, "setrawmetatable", setrawmetatable);
    defineInLibrary(env, "debug", "setmetatable", setrawmetatable);
    defineGlobal(env, "setreadonly", setreadonly);
    defineGlobal(env, "set_readonly", setreadonly);
    defineGlobal(env, "isreadonly", isreadonly);
    defineGlobal(env, "is_readonly", isreadonly);
    defineGlobal(env, "makereadonly", makereadonly);
    defineGlobal(env, "makewritable", makewritable);
    defineGlobal(env, "makewriteable", makewritable);
    defineGlobal(env, "getnamecallmethod", getnamecallmethod);
    defineGlobal(env, "get_namecall_method", getnamecallmethod);
    defineGlobal(env, "setnamecallmethod", setnamecallmethod);
    defineGlobal(env, "set_namecall_method", setnamecallmethod);
    for (const char* name : {"getthreadidentity", "get_thread_identity", "getidentity", "getthreadcontext", "getthreadcaps"})
        defineGlobal(env, name, getthreadidentity);
    for (const char* name : {"setthreadidentity", "set_thread_identity", "setidentity", "setthreadcontext", "setthreadcaps"})
        defineGlobal(env, name, setthreadidentity);
    defineGlobal(env, "identifyexecutor", identifyexecutor);
    defineGlobal(env, "getexecutorname", identifyexecutor);
    defineGlobal(env, "getgenv", getgenv);
    defineGlobal(env, "getrenv", getrenv);
    defineGlobal(env, "gettenv", gettenv);
    defineGlobal(env, "isourthread", isourthread);
    defineGlobal(env, "getsafeenv", getsafeenv);
    defineGlobal(env, "setsafeenv", setsafeenv);
    defineGlobal(env, "setuntouched", setsafeenv);
    defineGlobal(env, "isuntouched", isuntouched);
    defineInLibrary(env, "debug", "getsafeenv", getsafeenv);
    defineInLibrary(env, "debug", "setsafeenv", setsafeenv);
    defineInLibrary(env, "debug", "setuntouched", setsafeenv);
    defineInLibrary(env, "debug", "isuntouched", isuntouched);

// LeakD Env Logger
    lua_pushliteral(env.L, "");
    if (lua_getmetatable(env.L, -1)) {
        lua_setreadonly(env.L, -1, false);
        lua_pop(env.L, 1);
    }
    lua_pop(env.L, 1);
}

const exec::Module kModule{openReflection};

}
}
