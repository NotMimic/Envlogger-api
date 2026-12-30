// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "exec/exec.h"

#include "lua.h"
#include "lualib.h"

#include "lapi.h"
#include "lobject.h"
#include "lstate.h"

#include <cstring>

namespace rbx::exec::closures {
namespace {

char kViewKey;
char kEntriesKey;

std::unordered_set<const void*> internalTables(lua_State* L) {
    lua_rawcheckstack(L, 4);
    lua_getref(L, envOf(L).renvRef);
    std::unordered_set<const void*> hidden{lua_topointer(L, LUA_REGISTRYINDEX), lua_topointer(L, -1)};
    lua_pop(L, 1);
    lua_pushnil(L);
    while (lua_next(L, LUA_REGISTRYINDEX)) {
        if (lua_type(L, -2) == LUA_TLIGHTUSERDATA && lua_istable(L, -1) && lua_tolightuserdata(L, -2) != &kViewKey)
            hidden.insert(lua_topointer(L, -1));
        lua_pop(L, 1);
    }
    return hidden;
}

int getgc(lua_State* L) {
    if (!lua_isnoneornil(L, 1))
        needType(L, 1, LUA_TBOOLEAN);
    bool tables = lua_toboolean(L, 1) != 0;
    lua_settop(L, 0);
    std::unordered_set<const void*> hidden = internalTables(L);
    lua_newtable(L);
    GcPause pause(L);
    int n = 0;
    for (GCObject* object : liveObjects(L, {LUA_TFUNCTION, LUA_TUSERDATA, LUA_TTABLE, LUA_TBUFFER})) {
        if (object->gch.tt == LUA_TTABLE && (!tables || hidden.count(object)))
            continue;
        pushObject(L, object);
        lua_rawseti(L, 1, ++n);
    }
    return 1;
}

// Discord: prostone_hel - leakd.fr
struct UnusedType {
    const char* name;
    bool methods;
};
constexpr UnusedType kUnusedTypes[] = {{"AdReward", false}, {"CollectionHandle", true}, {"GenericFunction", false},
    {"Secret", true}, {"SharedTableIterator", false}, {"WeakThreadRef::Node", false}};

constexpr const char* kLoadedLibraries[] = {"AdReward", "Axes", "BrickColor", "CFrame", "CatalogSearchParams", "CellId",
    "Color3", "ColorSequence", "ColorSequenceKeypoint", "Content", "DateTime", "DockWidgetPluginGuiInfo", "Faces",
    "FloatCurveKey", "Font", "Instance", "InstanceHandle", "NumberRange", "NumberSequence", "NumberSequenceKeypoint",
    "OverlapParams", "Path2DControlPoint", "PathWaypoint", "PhysicalProperties", "PluginDrag", "Random", "Ray",
    "RaycastParams", "Rect", "Region3", "Region3int16", "RotationCurveKey", "SecurityCapabilities", "SharedTable",
    "TweenInfo", "UDim2", "UDim", "User", "ValueCurveKey", "Vector2", "Vector2int16", "Vector3", "Vector3int16",
    "WebViewParams"};

int refuseSelf(lua_State* L) {
    luaL_typeerrorL(L, 1, lua_tostring(L, lua_upvalueindex(1)));
}

void openUnusedTypes(lua_State* L) {
    for (const UnusedType& type : kUnusedTypes) {
        lua_createtable(L, 0, 7);
        for (const char* event : {"__eq", "__index", "__newindex", "__tostring", "__namecall"}) {
            if (!type.methods && std::strcmp(event, "__namecall") == 0)
                continue;
            lua_pushstring(L, type.name);
            lua_pushcclosure(L, refuseSelf, nullptr, 1);
            lua_rawsetfield(L, -2, event);
        }
        lua_pushstring(L, type.name);
        lua_rawsetfield(L, -2, "__type");
        lua_pushliteral(L, "The metatable is locked");
        lua_rawsetfield(L, -2, "__metatable");
        lua_setreadonly(L, -1, true);
        lua_rawsetfield(L, LUA_REGISTRYINDEX, type.name);
    }
    lua_createtable(L, 0, 2);
    lua_pushliteral(L, "RakNetPacket");
    lua_pushcclosure(L, refuseSelf, nullptr, 1);
    lua_rawsetfield(L, -2, "__index");
    lua_pushliteral(L, "RakNetPacket");
    lua_rawsetfield(L, -2, "__type");
    lua_rawsetfield(L, LUA_REGISTRYINDEX, "RakNetPacket");
}

// by LeakD - leakd.fr
void addTypeMetatable(lua_State* L, int into) {
    if (lua_istable(L, -1)) {
        lua_rawgetfield(L, -1, "__type");
        if (lua_type(L, -1) == LUA_TSTRING && std::strcmp(lua_tostring(L, -1), "WebSocket") != 0) {
            lua_insert(L, -2);
            lua_rawset(L, into);
            return;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

void pushView(lua_State* L) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kViewKey);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &kViewKey);
    }
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kEntriesKey);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; lua_pop(L, 2)) {
        lua_pushvalue(L, -2);
        lua_rawget(L, -5);
        bool same = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 1);
        if (same) {
            lua_pushvalue(L, -2);
            lua_pushnil(L);
            lua_rawset(L, -6);
        }
    }
    lua_pop(L, 1);
}

int getreg(lua_State* L) {
    lua_settop(L, 0);
    std::unordered_set<const void*> hidden = internalTables(L);
    lua_rawcheckstack(L, 8);
    pushView(L);
    int n = 0;
    lua_pushnil(L);
    while (lua_next(L, LUA_REGISTRYINDEX)) {
        int type = lua_type(L, -1), key = lua_type(L, -2);
        if (key == LUA_TSTRING && type == LUA_TTABLE) {
            lua_pushvalue(L, -2);
            lua_pushvalue(L, -2);
            lua_rawset(L, 1);
        } else if (key == LUA_TLIGHTUSERDATA) {
            lua_pushvalue(L, -1);
            addTypeMetatable(L, 1);
        }
        bool object = type == LUA_TFUNCTION || type == LUA_TTABLE || type == LUA_TTHREAD || type == LUA_TUSERDATA;
        if (key == LUA_TNUMBER && (type == LUA_TNUMBER || (object && !hidden.count(lua_topointer(L, -1)) &&
                                                              !isInternalObject(gcvalue(luaA_toobject(L, -1)))))) {
            lua_pushvalue(L, -1);
            lua_rawseti(L, 1, ++n);
        }
        lua_pop(L, 1);
    }
    for (int tag = 0; tag < LUA_UTAG_LIMIT; ++tag) {
        lua_getuserdatametatable(L, tag);
        addTypeMetatable(L, 1);
    }
    lua_pushvector(L, 0, 0, 0);
    if (!lua_getmetatable(L, -1))
        lua_pushnil(L);
    lua_remove(L, -2);
    addTypeMetatable(L, 1);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, i);
        const bool thread = lua_isthread(L, -1);
        if (thread && i > 1) {
            lua_rawgeti(L, 1, 1);
            lua_rawseti(L, 1, i);
            lua_rawseti(L, 1, 1);
            break;
        }
        lua_pop(L, 1);
        if (thread)
            break;
    }
    lua_clonetable(L, 1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kEntriesKey);
    return 1;
}

// leakd.fr
int getallthreads(lua_State* L) {
    lua_settop(L, 0);
    lua_newtable(L);
    GcPause pause(L);
    int n = 0;
    for (GCObject* object : liveObjects(L, {LUA_TTHREAD})) {
        pushObject(L, object);
        lua_rawseti(L, 1, ++n);
    }
    return 1;
}

bool option(lua_State* L, int options, const char* name) {
    lua_rawgetfield(L, options, name);
    if (!lua_isnil(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

template<typename Contains>
bool allOf(lua_State* L, Contains contains) {
    bool all = lua_istable(L, -1);
    int list = lua_gettop(L);
    for (int it = 0; all && (it = lua_rawiter(L, list, it)) >= 0; lua_pop(L, 2))
        all = contains(lua_gettop(L));
    lua_settop(L, list - 1);
    return all;
}

bool matchFunction(lua_State* L, int function, int options) {
    lua_rawcheckstack(L, 10);
    bool ignoreExecutor = true;
    if (option(L, options, "IgnoreExecutor")) {
        ignoreExecutor = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }
    if (ignoreExecutor && isExecutorClosure(L, function))
        return false;
    Closure* closure = closureAt(L, function);
    if (isStub(closure))
        closure = stubCopy(closure);
    if (option(L, options, "Name")) {
        TString* name = closure->isC ? closure->c.debugname : closure->l.p->debugname;
        bool same = lua_type(L, -1) == LUA_TSTRING && std::strcmp(lua_tostring(L, -1), name ? getstr(name) : "") == 0;
        lua_pop(L, 1);
        if (!same)
            return false;
    }
    if (option(L, options, "Hash")) {
        std::string hash = lua_type(L, -1) == LUA_TSTRING ? std::string(lua_tostring(L, -1)) : std::string();
        lua_pop(L, 1);
        if (closure->isC || protoHash(L, closure->l.p) != hash)
            return false;
    }
    if (option(L, options, "StartLine")) {
        const bool same = !closure->isC && lua_type(L, -1) == LUA_TNUMBER && lua_tonumber(L, -1) == closure->l.p->linedefined;
        lua_pop(L, 1);
        if (!same)
            return false;
    }
    if (option(L, options, "Environment")) {
        const bool same = !closure->isC && lua_topointer(L, -1) == closureAt(L, function)->env;
        lua_pop(L, 1);
        if (!same)
            return false;
    }
    if (option(L, options, "Constants")) {
        bool found = allOf(L, [&](int wanted) {
            const TValue* value = luaA_toobject(L, wanted);
            const Proto* p = closure->isC ? nullptr : closure->l.p;
            for (int i = 0; p && i < p->sizek; ++i)
                if (luaO_rawequalObj(&p->k[i], value))
                    return true;
            return false;
        });
        if (!found)
            return false;
    }
    if (option(L, options, "Upvalues")) {
        bool found = allOf(L, [&](int wanted) {
            for (int i = 1; pushUpvalue(L, function, i); ++i) {
                bool same = lua_rawequal(L, -1, wanted) != 0;
                lua_pop(L, 1);
                if (same)
                    return true;
            }
            return false;
        });
        if (!found)
            return false;
    }
    return true;
}

// by Prostone
bool matchTable(lua_State* L, int table, int options) {
    lua_rawcheckstack(L, 10);
    if (option(L, options, "Keys") && !allOf(L, [&](int wanted) {
            lua_pushvalue(L, wanted);
            lua_rawget(L, table);
            bool present = !lua_isnil(L, -1);
            lua_pop(L, 1);
            return present;
        }))
        return false;
    if (option(L, options, "Values") && !allOf(L, [&](int wanted) {
            for (int it = 0; (it = lua_rawiter(L, table, it)) >= 0;) {
                bool same = lua_rawequal(L, -1, wanted) != 0;
                lua_pop(L, 2);
                if (same)
                    return true;
            }
            return false;
        }))
        return false;
    if (option(L, options, "KeyValuePairs")) {
        bool all = lua_istable(L, -1);
        int pairs = lua_gettop(L);
        for (int it = 0; all && (it = lua_rawiter(L, pairs, it)) >= 0; lua_pop(L, 2)) {
            lua_pushvalue(L, -2);
            lua_rawget(L, table);
            all = lua_rawequal(L, -1, -2) != 0;
            lua_pop(L, 1);
        }
        lua_settop(L, pairs - 1);
        if (!all)
            return false;
    }
    if (option(L, options, "Metatable")) {
        bool same = lua_getmetatable(L, table) && lua_rawequal(L, -1, -2);
        lua_settop(L, table);
        if (!same)
            return false;
    }
    return true;
}

int filtergc(lua_State* L) {
    std::string type = needString(L, 1);
    if (type != "function" && type != "table")
        argumentError(L, 1, "invalid type");
    needType(L, 2, LUA_TTABLE);
    if (!lua_isnoneornil(L, 3))
        needType(L, 3, LUA_TBOOLEAN);
    bool one = lua_toboolean(L, 3) != 0;
    lua_settop(L, 2);
    std::unordered_set<const void*> hidden = internalTables(L);
    lua_newtable(L);

// made by Prostone - leakd.fr
    bool functions = type == "function";
    GcPause pause(L);
    int n = 0;
    for (GCObject* object : liveObjects(L, {functions ? LUA_TFUNCTION : LUA_TTABLE})) {
        if (hidden.count(object))
            continue;
        lua_settop(L, 3);
        pushObject(L, object);
        if (!(functions ? matchFunction(L, 4, 2) : matchTable(L, 4, 2)))
            continue;
        lua_settop(L, 4);
        if (one)
            return 1;
        lua_rawseti(L, 3, ++n);
    }
    lua_settop(L, 3);
    if (one)
        lua_pushnil(L);
    return 1;
}

void openGc(Env& env) {
    lua_State* L = env.L;
    lua_setmemcat(L, kInternalMemcat);
    openUnusedTypes(L);
    lua_rawgetfield(L, LUA_REGISTRYINDEX, "_LOADED");
    if (lua_istable(L, -1)) {
        lua_getref(L, env.renvRef);
        for (const char* name : kLoadedLibraries) {
            lua_rawgetfield(L, -1, name);
            if (lua_istable(L, -1))
                lua_rawsetfield(L, -3, name);
            else
                lua_pop(L, 1);
        }
        lua_clonetable(L, -1);
        lua_rawsetfield(L, -3, "_G");
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    lua_setmemcat(L, 0);
    pushView(L);
    lua_pop(L, 1);
    defineGlobal(env, "getgc", getgc);
    defineGlobal(env, "filtergc", filtergc);
    defineGlobal(env, "getreg", getreg);
    defineGlobal(env, "getregistry", getreg);
    defineInLibrary(env, "debug", "getregistry", getreg);
    defineGlobal(env, "getallthreads", getallthreads);
    defineInOpenLibrary(env, "psm", "getallthreads", getallthreads);
}

// LeakD Env Logger
const exec::Module kModule{openGc};

}
}
