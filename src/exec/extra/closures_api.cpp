// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"
#include "exec/extra/extra.h"
#include "exec/system/system.h"

#include "engine/binding.h"
#include "engine/instance.h"
#include "engine/observer.h"

#include "lua.h"
#include "lualib.h"

#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"

namespace rbx::exec::extra {
namespace {

using closures::argumentError;
using closures::closureAt;
using closures::expected;
using closures::hasMark;
using closures::Mark;
using closures::needNumber;
using closures::needString;
using closures::needType;
using closures::setMark;

constexpr size_t kMaxSource = 16u << 20;

lua_CFunction gNewCClosure = nullptr;
lua_CFunction gNewLClosure = nullptr;
lua_CFunction gRequire = nullptr;
char kModuleEnvKey;

int wrapclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    lua_settop(L, 1);
    return closureAt(L, 1)->isC ? gNewCClosure(L) : gNewLClosure(L);
}

int protectfunction(lua_State* L) {
    if (lua_isfunction(L, 1)) {
        setMark(L, Mark::Protected, 1);
    } else if (lua_istable(L, 1)) {
        lua_rawcheckstack(L, 6);
        for (int it = 0; (it = lua_rawiter(L, 1, it)) >= 0; lua_pop(L, 2))
            if (lua_isfunction(L, -1))
                setMark(L, Mark::Protected, -1);
    } else {
        expected(L, 1, "function");
    }
    return 0;
}

// made by Prostone - leakd.fr
void unwrap(lua_State* L) {
    for (int depth = 0; depth < 1'000'000; ++depth) {
        if (!closureAt(L, -1)->isC || !hasMark(L, Mark::NewC, -1))
            return;
        if (closures::pushEntry(L, -1)) {
            lua_pop(L, 1);
            return;
        }
        if (!lua_getupvalue(L, -1, 1))
            return;
        if (!lua_isfunction(L, -1)) {
            lua_pop(L, 1);
            return;
        }
        lua_remove(L, -2);
    }
}

bool sameFunction(lua_State* L, int a, int b) {
    if (lua_rawequal(L, a, b))
        return true;
    Closure* x = closureAt(L, a);
    Closure* y = closureAt(L, b);
    if (x->isC != y->isC || x->nupvalues != y->nupvalues || x->env != y->env)
        return false;
    if (!x->isC) {
        if (x->l.p != y->l.p)
            return false;
        for (int i = 0; i < x->nupvalues; ++i)
            if (!luaO_rawequalObj(&x->l.uprefs[i], &y->l.uprefs[i]))
                return false;
        return true;
    }
    if (x->c.f != y->c.f || x->c.cont != y->c.cont)
        return false;
    for (int i = 0; i < x->nupvalues; ++i)
        if (!luaO_rawequalObj(&x->c.upvals[i], &y->c.upvals[i]))
            return false;
    lua_rawcheckstack(L, 4);
    int top = lua_gettop(L);
    bool hookedA = closures::pushEntry(L, a);
    bool hookedB = closures::pushEntry(L, b);
    bool same = hookedA == hookedB && (!hookedA || lua_rawequal(L, -1, -2));
    lua_settop(L, top);
    return same;
}

// LeakD Env Logger
int comparefunctions(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    needType(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    lua_rawcheckstack(L, 8);
    lua_pushvalue(L, 1);
    unwrap(L);
    lua_pushvalue(L, 2);
    unwrap(L);
    lua_pushboolean(L, sameFunction(L, 3, 4));
    return 1;
}

int protectedDone(lua_State* L, int status) {
    lua_rawcheckstack(L, 1);
    lua_pushboolean(L, status == LUA_OK);
    lua_insert(L, 1);
    return lua_gettop(L);
}

int protectedRun(lua_State* L) {
    return lua_pcallyieldable(L, lua_gettop(L) - 1, LUA_MULTRET, 0);
}

int executeFinish(lua_State* L) {
    bool ok = lua_toboolean(L, 1) != 0;
    lua_remove(L, 1);
    if (!ok)
        lua_error(L);
    return lua_gettop(L);
}

int executeContinuation(lua_State* L, int status) {
    if (status != LUA_OK)
        lua_error(L);
    return executeFinish(L);
}

int executecode(lua_State* L) {
    std::string source = needString(L, 1);
    if (source.size() > kMaxSource)
        raiseError(L, "not enough memory");
    lua_settop(L, 0);
    lua_rawcheckstack(L, 4);
    std::string error;
    bool compiled = system::compileForCaller(L, "=", source, error);
    codeLoaded(L, "executecode", "", source, compiled ? L : nullptr, error);
    Env& env = envOf(L);
    if (env.log.enabled && !threadInfo(L).internal) {
        log::Event load;
        load.kind = log::Kind::Load;
        load.seq = env.nextSeq++;
        load.target = "executecode";
        load.args.push_back(log::captureString(source.data(), source.size()));
        load.failed = !compiled;
        if (!compiled)
            load.message = error;
        logEvent(L, std::move(load));
    }
    if (!compiled) {
        suppressCallLog(L);
        raiseError(L, error);
    }
    lua_pushcclosurek(L, protectedRun, "executecode", 0, protectedDone);
    lua_insert(L, 1);
    lua_call(L, 1, LUA_MULTRET);
    suppressCallLog(L);
    if (isyielded(L))
        return -1;
    return executeFinish(L);
}

// by LeakD
bool othHooked(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    closures::State& state = closures::stateOf(L);
    auto it = state.targets.find(closureAt(L, 1));
    return it != state.targets.end() && it->second.installed && it->second.isolated;
}

int othIsHooked(lua_State* L) {
    lua_pushboolean(L, othHooked(L));
    return 1;
}

int othRestore(lua_State* L) {
    lua_pushboolean(L, othHooked(L) && closures::restoreHook(L, 1));
    return 1;
}

int setproto(lua_State* L) {
    double number = needNumber(L, 2);
    needType(L, 3, LUA_TFUNCTION);
    lua_settop(L, 3);
    Closure* function = closures::pushInspected(L, 1, false);
    Proto* p = function->l.p;
    if (!(number >= 1 && number <= p->sizep))
        argumentError(L, 2, "index out of range");
    int index = static_cast<int>(number) - 1;
    Proto* old = p->p[index];
    Proto* stub = closures::makeStub(L, "return (\"F\")(...)", {{"F", 3}}, old);
    int category = L->activememcat;
    lua_setmemcat(L, kInternalMemcat);
    Proto* own = luaF_cloneproto(L, stub);
    lua_setmemcat(L, category);
    own->nups = old->nups;
    p->p[index] = own;
    luaC_objbarrier(L, p, own);
    for (int i = 0; i < p->sizek; ++i) {
        if (!ttisfunction(&p->k[i]) || clvalue(&p->k[i])->isC || clvalue(&p->k[i])->l.p != old)
            continue;
        Closure* constant = luaF_newLclosure(L, own->nups, clvalue(&p->k[i])->env, own);
        setclvalue(L, &p->k[i], constant);
        luaC_barrier(L, p, &p->k[i]);
    }
    return 0;
}

// Discord: prostone_hel - leakd.fr
int envRecordingRequire(lua_State* L) {
    InstanceRef module = toInstance(L, 1);
    int results = gRequire(L);
    if (results < 0 || !module || !module->isA("ModuleScript"))
        return results;
    for (int i = lua_gettop(L); i >= 1; --i) {
        if (!lua_isthread(L, i))
            continue;
        lua_State* co = lua_tothread(L, i);
        if (threadInfo(co).script != module)
            continue;
        lua_rawcheckstack(L, 3);
        lua_rawcheckstack(co, 1);
        lua_rawgetp(L, LUA_REGISTRYINDEX, &kModuleEnvKey);
        lua_pushvalue(co, LUA_GLOBALSINDEX);
        lua_xmove(co, L, 1);
        lua_rawsetp(L, -2, module.get());
        lua_pop(L, 1);
        break;
    }
    return results;
}

int getmenv(lua_State* L) {
    InstanceRef module = toInstance(L, 1);
    if (!module || !module->isA("ModuleScript"))
        expected(L, 1, "ModuleScript");
    lua_settop(L, 1);
    lua_rawcheckstack(L, 4);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kModuleEnvKey);
    lua_rawgetp(L, -1, module.get());
    if (lua_istable(L, -1)) {
        lua_rawgetfield(L, -1, "script");
        bool same = toInstance(L, -1) == module;
        lua_pop(L, 1);
        if (same)
            return 1;
    }
    argumentError(L, 1, "module has not been required");
}

int getgccache(lua_State* L) {
    bool refresh = lua_toboolean(L, 1) != 0;
    lua_settop(L, 0);
    lua_rawcheckstack(L, 4);
    lua_getref(L, envOf(L).genvRef);
    lua_rawgetfield(L, 1, "GC_CACHE");
    if (refresh || !lua_toboolean(L, -1)) {
        lua_pop(L, 1);
        lua_rawgetfield(L, 1, "getgc");
        lua_pushboolean(L, true);
        lua_call(L, 1, 1);
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, 1, "GC_CACHE");
    }
    return 1;
}

// by LeakD - leakd.fr
void open(Env& env) {
    if (!enabled(env))
        return;
    lua_State* L = env.L;
    gNewCClosure = existing(env, "newcclosure").fn;
    gNewLClosure = existing(env, "newlclosure").fn;

    int category = L->activememcat;
    lua_setmemcat(L, kInternalMemcat);
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kModuleEnvKey);
    lua_setmemcat(L, category);
    lua_getref(L, env.renvRef);
    pushGenv(env);
    for (int table : {lua_gettop(L) - 1, lua_gettop(L)}) {
        lua_rawgetfield(L, table, "require");
        if (lua_iscfunction(L, -1)) {
            Closure* require = closureAt(L, -1);
            if (require->c.f != envRecordingRequire) {
                gRequire = require->c.f;
                require->c.f = envRecordingRequire;
            }
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 2);

    defineGlobal(env, "wrapclosure", wrapclosure);
    defineGlobal(env, "protectfunction", protectfunction);
    defineGlobal(env, "comparefunctions", comparefunctions);
    defineGlobal(env, "executecode", executecode, nullptr, executeContinuation);
    defineGlobal(env, "getmenv", getmenv);
    defineGlobal(env, "getgccache", getgccache);
    defineInLibrary(env, "oth", "restore", othRestore);
    defineInLibrary(env, "oth", "ishooked", othIsHooked);
    defineInLibrary(env, "debug", "setproto", setproto);
}

const Module kModule{open, kOrder};

}
}
