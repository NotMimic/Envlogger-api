// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "engine/internal.h"
#include "exec/exec.h"

#include "lua.h"
#include "lualib.h"

#include "lapi.h"
#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"

#include <algorithm>
#include <climits>
#include <cstring>

namespace rbx::exec::closures {
namespace {

char kProxiesKey;
char kProxyMetatableKey;

Closure* upvalueHolder(Closure* function, int n);

int levelArgument(lua_State* L, int idx) {
    double level = needNumber(L, idx);
    if (!(level >= 0))
        argumentError(L, idx, "invalid level");
    return level > INT_MAX ? INT_MAX : int(level);
}

Closure* pushFunction(lua_State* L, int idx) {
    lua_rawcheckstack(L, 4);
    if (lua_isfunction(L, idx)) {
        lua_pushvalue(L, idx);
    } else if (lua_type(L, idx) == LUA_TNUMBER) {
        if (!pushFrameFunction(L, levelArgument(L, idx)))
            argumentError(L, idx, "invalid level");
    } else if (!pushProxied(L, idx)) {
        expected(L, idx, "function");
    }
    return closureAt(L, -1);
}

// by Prostone
void pushProtoProxy(lua_State* L, Proto* proto, LuaTable* environment) {
    lua_rawcheckstack(L, 5);
    int previous = L->activememcat;
    lua_setmemcat(L, kInternalMemcat);
    lua_newuserdata(L, 0);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kProxyMetatableKey);
    lua_setmetatable(L, -2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kProxiesKey);
    lua_pushvalue(L, -2);
    luaC_checkGC(L);
    pushClosureObject(L, luaF_newLclosure(L, proto->nups, environment, proto));
    lua_rawset(L, -3);
    lua_pop(L, 1);
    lua_setmemcat(L, previous);
}

bool isPrimitiveConstant(const TValue* value) {
    switch (ttype(value)) {
    case LUA_TBOOLEAN:
    case LUA_TNUMBER:
    case LUA_TVECTOR:
    case LUA_TSTRING: return true;
    default: return false;
    }
}

void pushValue(lua_State* L, TValue value) {
    lua_rawcheckstack(L, 1);
    bool hidden = ttype(&value) >= LUA_TDEADKEY || (iscollectable(&value) && isInternalObject(gcvalue(&value)));
    if (hidden)
        lua_pushnil(L);
    else
        luaA_pushvalue(L, &value);
}

int indexArgument(lua_State* L, int idx, int count) {
    double index = needNumber(L, idx);
    if (!(index >= 1 && index <= count))
        argumentError(L, idx, "index out of range");
    return int(index);
}

void needFunctionOrLevel(lua_State* L, bool proxies = true) {
    int type = lua_type(L, 1);
    if (type == LUA_TFUNCTION || type == LUA_TNUMBER)
        return;
    bool proxy = proxies && pushProxied(L, 1);
    if (proxy)
        lua_pop(L, 1);
    else
        expected(L, 1, "function or level");
}

// made by Prostone - leakd.fr
int upvalueIndex(lua_State* L, const Closure* function) {
    const double index = lua_tonumber(L, 2);
    if (!(index >= 1 && index < double(function->isC ? 0 : function->nupvalues) + 1))
        luaL_error(L, "index out of range");
    return int(index);
}

Closure* upvalueHolder(Closure* function, int n) {
    if (!isStub(function))
        return function;
    Closure* copy = stubCopy(function);
    return n <= copy->nupvalues ? copy : function;
}

int getconstants(lua_State* L) {
    if (lua_isnone(L, 1) || lua_isboolean(L, 1))
        argumentError(L, 1, "function or number expected");
    Proto* p = pushInspected(L, 1, false)->l.p;
    lua_newtable(L);
    for (int i = 0; i < p->sizek; ++i) {
        if (!isPrimitiveConstant(&p->k[i]) && !ttistable(&p->k[i]))
            continue;
        pushValue(L, p->k[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

int getconstant(lua_State* L) {
    if (lua_isnone(L, 1) || lua_isboolean(L, 1))
        argumentError(L, 1, "function/number/ProtoProxy expected");
    double index = needNumber(L, 2);
    Proto* p = pushInspected(L, 1, false)->l.p;
    if (!(index >= 1))
        argumentError(L, 2, "index starts at 1");
    if (index > p->sizek)
        argumentError(L, 2, "out of range index");
    if (isPrimitiveConstant(&p->k[int(index) - 1]))
        pushValue(L, p->k[int(index) - 1]);
    else
        lua_pushnil(L);
    return 1;
}

int setconstant(lua_State* L) {
    if (lua_isnone(L, 3))
        luaL_error(L, "missing argument #3");
    lua_settop(L, 3);
    Proto* p = pushInspected(L, 1, false)->l.p;
    double index = needNumber(L, 2);
    if (!(index >= 1))
        argumentError(L, 2, "index starts at 1");
    if (index > p->sizek)
        luaL_error(L, "out of bounds write");
    TValue* constant = &p->k[int(index) - 1];
    if (lua_type(L, 3) != ttype(constant))
        argumentError(L, 3, "type mismatch");
    if (!isPrimitiveConstant(constant) && !ttisnil(constant))
        argumentError(L, 2, "constant cannot be modified");
    const TValue* value = luaA_toobject(L, 3);
    setobj(L, constant, value);
    luaC_barrier(L, p, value);
    return 0;
}

// LeakD Env Logger
int getupvalues(lua_State* L) {
    needFunctionOrLevel(L, false);
    const Closure* function = pushFunction(L, 1);
    const int idx = lua_gettop(L);
    lua_createtable(L, function->isC ? 0 : function->nupvalues, 0);
    for (int i = 1; pushUpvalue(L, idx, i); ++i)
        lua_rawseti(L, -2, i);
    return 1;
}

int getupvalue(lua_State* L) {
    needFunctionOrLevel(L, false);
    const Closure* function = pushFunction(L, 1);
    pushUpvalue(L, -1, upvalueIndex(L, function));
    return 1;
}

int setUpvalue(lua_State* L) {
    needFunctionOrLevel(L, false);
    if (lua_isnone(L, 3))
        luaL_error(L, "missing argument #3");
    lua_settop(L, 3);
    Closure* function = pushFunction(L, 1);
    const int index = upvalueIndex(L, function);
    pushClosureObject(L, upvalueHolder(function, index));
    lua_pushvalue(L, 3);
    lua_setupvalue(L, -2, index);
    lua_pushboolean(L, true);
    return 1;
}

int getprotos(lua_State* L) {
    needFunctionOrLevel(L);
    Closure* function = pushInspected(L, 1, false);
    Proto* p = function->l.p;
    lua_createtable(L, p->sizep, 0);
    for (int i = 0; i < p->sizep; ++i) {
        pushProtoProxy(L, p->p[i], function->env);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

int getOneProto(lua_State* L) {
    needFunctionOrLevel(L);
    needType(L, 2, LUA_TNUMBER);
    if (!lua_isnoneornil(L, 3))
        needType(L, 3, LUA_TBOOLEAN);
    bool activated = lua_toboolean(L, 3) != 0;
    Closure* function = pushInspected(L, 1, false);
    Proto* p = function->l.p;
    Proto* child = p->p[indexArgument(L, 2, p->sizep) - 1];
    if (!activated) {
        pushProtoProxy(L, child, function->env);
        return 1;
    }
    lua_newtable(L);
    GcPause pause(L);
    int n = 0;
    for (GCObject* object : liveObjects(L, {LUA_TFUNCTION})) {
        if (object->cl.isC || object->cl.l.p != child)
            continue;
        pushObject(L, object);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

// by LeakD
CallInfo* frameArgument(lua_State* L, int& registers) {
    const double asked = lua_tonumber(L, 1);
    const int raw = asked >= 0 && asked < INT_MAX ? rawLevel(L, int(asked)) : -1;
    if (raw < 0)
        argumentError(L, 1, "level out of range");
    CallInfo* ci = L->ci - raw;
    if (!ttisfunction(ci->func) || clvalue(ci->func)->isC)
        argumentError(L, 1, "level points to cclosure");
    registers = std::max(0, std::min<int>(int((ci + 1)->func - ci->base), ci->p->maxstacksize));
    return ci;
}

int registerArgument(lua_State* L, int count) {
    const double index = lua_tonumber(L, 2);
    if (!(index >= 1 && index < double(count) + 1))
        argumentError(L, 2, "index out of range");
    return int(index);
}

int getstack(lua_State* L) {
    needType(L, 1, LUA_TNUMBER);
    lua_settop(L, 2);
    if (!lua_isnil(L, 2))
        needType(L, 2, LUA_TNUMBER);
    GcPause pause(L);
    int registers = 0;
    CallInfo* ci = frameArgument(L, registers);
    if (!lua_isnil(L, 2)) {
        pushValue(L, ci->base[registerArgument(L, registers) - 1]);
        return 1;
    }
    lua_newtable(L);
    for (int i = 0; i < registers; ++i) {
        pushValue(L, ci->base[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

int setstack(lua_State* L) {
    needType(L, 1, LUA_TNUMBER);
    needType(L, 2, LUA_TNUMBER);
    if (lua_isnone(L, 3))
        luaL_error(L, "missing argument #3");
    lua_settop(L, 3);
    GcPause pause(L);
    int registers = 0;
    CallInfo* ci = frameArgument(L, registers);
    StkId slot = ci->base + registerArgument(L, ci->p->maxstacksize) - 1;
    const TValue* value = luaA_toobject(L, 3);
    if (ttype(slot) != ttype(value) || (iscollectable(slot) && isInternalObject(gcvalue(slot))))
        argumentError(L, 3, "type mismatch");
    if (slot >= (ci + 1)->func)
        return 0;
    setobj(L, slot, value);
    luaC_threadbarrier(L);
    return 0;
}

// Discord: prostone_hel - leakd.fr
void setString(lua_State* L, const char* key, const char* value) {
    lua_pushstring(L, value ? value : "");
    lua_setfield(L, -2, key);
}

void setNumber(lua_State* L, const char* key, double value) {
    lua_pushnumber(L, value);
    lua_setfield(L, -2, key);
}

int getinfo(lua_State* L) {
    const bool level = lua_isnumber(L, 1) != 0;
    if (!level)
        needFunctionOrLevel(L);
    const std::string what = lua_type(L, 2) == LUA_TSTRING ? needString(L, 2) : std::string("slnfua");
    const bool proxy = lua_type(L, 1) == LUA_TUSERDATA;
    lua_settop(L, 1);
    if (level) {
        const double asked = lua_tonumber(L, 1);
        if (!(asked >= 0 && asked < INT_MAX) || !pushFrameFunction(L, int(asked)))
            luaL_error(L, "failed to get function");
    } else {
        pushFunction(L, 1);
    }
    lua_Debug ar = {};
    lua_pushvalue(L, 2);
    functionInfo(L, "slnua", &ar);
    lua_newtable(L);
    auto wants = [&](char option) { return what.find(option) != std::string::npos; };
    if (wants('s')) {
        setString(L, "source", ar.source);
        setString(L, "short_src", ar.short_src);
        setString(L, "what", proxy ? "what" : ar.what);
    }
    if (wants('l'))
        setNumber(L, "currentline", ar.currentline);
    if (wants('n'))
        setString(L, "name", ar.name);
    if (wants('u'))
        setNumber(L, "nups", closureAt(L, 2)->isC ? shownUpvalues(L, 2) : ar.nupvals);
    if (wants('a')) {
        setNumber(L, "numparams", ar.nparams);
        setNumber(L, "is_vararg", ar.isvararg);
    }
    if (wants('f')) {
        lua_pushvalue(L, proxy ? 1 : 2);
        lua_setfield(L, -2, "func");
    }
    return 1;
}

// by LeakD - leakd.fr
int getcallstack(lua_State* L) {
    int first = rawLevel(L, 1);
    if (!lua_isnoneornil(L, 1)) {
        needType(L, 1, LUA_TNUMBER);
        const double asked = lua_tonumber(L, 1);
        first = asked >= 0 && asked < INT_MAX ? rawLevel(L, int(asked)) : -1;
        if (first < 0)
            argumentError(L, 1, "level out of range");
    }
    lua_settop(L, 0);
    lua_newtable(L);
    lua_rawcheckstack(L, 6);
    int n = 0;
    for (int raw = first; raw >= 0 && raw < L->ci - L->base_ci; ++raw) {
        if (!pushRawFrame(L, raw))
            continue;
        lua_Debug ar = {};
        lua_pushvalue(L, 2);
        functionInfo(L, "sln", &ar);
        lua_newtable(L);
        setString(L, "source", ar.source);
        if (ar.name)
            setString(L, "name", ar.name);
        setNumber(L, "currentline", ar.currentline);
        setNumber(L, "line", ar.currentline);
        lua_insert(L, -2);
        lua_setfield(L, -2, "func");
        lua_rawseti(L, 1, ++n);
    }
    return 1;
}

int isvalidlevel(lua_State* L) {
    const double level = needNumber(L, 1);
    lua_pushboolean(L, level >= 0 && level < INT_MAX && rawLevel(L, int(level)) >= 0);
    return 1;
}

template<typename Change>
void changeCode(Closure* function, Change change) {
    change(function->l.p);
    if (isStub(function))
        change(stubCopy(function)->l.p);
}

// leakd.fr
void renameFunction(lua_State* L, Closure* function, const std::string& name) {
    TString* text = luaS_newlstr(L, name.data(), name.size());
    if (function->isC) {
        function->c.debugname = text;
        luaC_objbarrier(L, function, text);
        return;
    }
    changeCode(function, [&](Proto* p) {
        p->debugname = text;
        luaC_objbarrier(L, p, text);
    });
}

int setname(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    needType(L, 2, LUA_TSTRING);
    renameFunction(L, closureAt(L, 1), needString(L, 2));
    return 0;
}

int setinfo(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    needType(L, 2, LUA_TTABLE);
    lua_settop(L, 2);
    Closure* function = closureAt(L, 1);
    lua_rawgetfield(L, 2, "name");
    if (lua_type(L, -1) == LUA_TSTRING)
        renameFunction(L, function, needString(L, -1));
    if (function->isC)
        return 0;
    lua_rawgetfield(L, 2, "source");
    lua_rawgetfield(L, 2, "short_src");
    const bool whole = lua_type(L, -2) == LUA_TSTRING;
    if (whole || lua_type(L, -1) == LUA_TSTRING) {
        const std::string source = whole ? needString(L, -2) : "=" + needString(L, -1);
        TString* text = luaS_newlstr(L, source.data(), source.size());
        changeCode(function, [&](Proto* p) {
            p->source = text;
            luaC_objbarrier(L, p, text);
        });
    }
    lua_rawgetfield(L, 2, "currentline");
    if (lua_type(L, -1) == LUA_TNUMBER) {
        const int line = int(std::clamp(lua_tonumber(L, -1), 0.0, double(INT_MAX)));
        changeCode(function, [&](Proto* p) { p->linedefined = line; });
    }
    return 0;
}

// by Prostone
int setstackhidden(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    hideFunction(L, 1, lua_isnone(L, 2) || lua_toboolean(L, 2));
    return 0;
}

int proxyIndex(lua_State* L) {
    lua_pushnil(L);
    return 1;
}
int proxyCall(lua_State*) {
    return 0;
}

struct Entry {
    const char* name;
    lua_CFunction function;
    bool global;
};
constexpr Entry kDebug[] = {{"getconstants", getconstants, true}, {"getconstant", getconstant, true},
    {"setconstant", setconstant, true}, {"getupvalues", getupvalues, true}, {"getupvalue", getupvalue, true},
    {"setupvalue", setUpvalue, true}, {"getprotos", getprotos, true}, {"getproto", getOneProto, true},
    {"getstack", getstack, true}, {"setstack", setstack, true}, {"getinfo", getinfo, true},
    {"getcallstack", getcallstack, true}, {"isvalidlevel", isvalidlevel, true}, {"validlevel", isvalidlevel, true},
    {"setname", setname, true}, {"setinfo", setinfo, true}};

void openDebug(Env& env) {
    lua_State* L = env.L;
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "k");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kProxiesKey);
    lua_newtable(L);
    lua_pushliteral(L, "ProtoProxy");
    lua_setfield(L, -2, "__type");
    lua_pushcfunction(L, proxyIndex, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, proxyCall, nullptr);
    lua_setfield(L, -2, "__call");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kProxyMetatableKey);

    for (const Entry& entry : kDebug) {
        defineInLibrary(env, "debug", entry.name, entry.function);
        if (entry.global)
            defineGlobal(env, entry.name, entry.function);
    }
    defineGlobal(env, "setstackhidden", setstackhidden);
}

// made by Prostone - leakd.fr
const exec::Module kModule{openDebug};

}

bool pushProxied(lua_State* L, int idx) {
    if (lua_type(L, idx) != LUA_TUSERDATA)
        return false;
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kProxiesKey);
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (lua_isfunction(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

bool pushUpvalue(lua_State* L, int idx, int n) {
    Closure* function = closureAt(L, idx);
    if (function->isC || n < 1 || n > function->nupvalues)
        return false;
    pushClosureObject(L, upvalueHolder(function, n));
    lua_getupvalue(L, -1, n);
    lua_remove(L, -2);
    return true;
}

static Closure* pushChecked(lua_State* L, int idx, bool allowC) {
    if (!allowC && lua_type(L, idx) == LUA_TNUMBER && lua_tonumber(L, idx) < 1)
        argumentError(L, idx, "invalid level");
    Closure* function = pushFunction(L, idx);
    if (function->isC && !allowC)
        argumentError(L, idx, "lua closure expected");
    return function;
}

static Closure* replaceTop(lua_State* L, Closure* function) {
    pushClosureObject(L, function);
    lua_remove(L, -2);
    return function;
}

Closure* pushInspected(lua_State* L, int idx, bool allowC) {
    Closure* function = pushChecked(L, idx, allowC);
    return isStub(function) ? replaceTop(L, stubCopy(function)) : function;
}

// LeakD Env Logger
Closure* pushCode(lua_State* L, int idx) {
    Closure* function = pushChecked(L, idx, true);
    return isStub(function) ? replaceTop(L, stubCode(function)) : function;
}

}
