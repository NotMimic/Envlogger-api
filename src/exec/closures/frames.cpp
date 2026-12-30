// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "core/stack_frames.h"
#include "exec/exec.h"

#include "lua.h"
#include "lualib.h"

#include "ldo.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"

#include <climits>
#include <cstring>

namespace rbx::exec::closures {

lua_CFunction isolatedThreadBase = nullptr;
lua_State* hookedThread(lua_State* L);

namespace {

bool anyHidden = false;

Closure* copyIn(const Proto* stub) {
    for (int i = 0; i < stub->sizek; ++i)
        if (ttisfunction(&stub->k[i]) && !clvalue(&stub->k[i])->isC)
            return clvalue(&stub->k[i]);
    return nullptr;
}

bool isOurs(const CallInfo* ci) {
    if (!ttisfunction(ci->func))
        return false;
    const Closure* function = clvalue(ci->func);
    if (function->isC)
        return isolatedThreadBase && function->c.f == isolatedThreadBase;
    return ci->p && ci->p->bytecodeid == kStubId;
}

Closure* shownFunction(const lua_State* L, const CallInfo* ci) {
    Closure* function = clvalue(ci->func);
    for (--ci; ci > L->base_ci && isOurs(ci) && !clvalue(ci->func)->isC && copyIn(ci->p) == function; --ci)
        function = clvalue(ci->func);
    return function;
}

// by LeakD
bool isHidden(lua_State* L, Closure* function) {
    if (!anyHidden)
        return false;
    pushClosureObject(L, function);
    bool hidden = hasMark(L, Mark::Hidden, -1);
    lua_pop(L, 1);
    return hidden;
}

int viewFrames(lua_State* L, int level, const char* what, lua_Debug* ar, frames::Reading reading) {
    const bool wantsFunction = std::strchr(what, 'f') != nullptr;
    if (level < 0) {
        const TValue* value = -level <= L->top - L->base ? L->top + level : nullptr;
        if (!value || !ttisfunction(value) || !isStub(clvalue(value)))
            return lua_getinfo(L, level, what, ar);
        Closure* function = clvalue(value);
        pushClosureObject(L, stubCopy(function));
        lua_getinfo(L, -1, what, ar);
        ar->nupvals = function->nupvalues;
        if (wantsFunction) {
            lua_pop(L, 1);
            setclvalue(L, L->top - 1, function);
        } else {
            lua_pop(L, 1);
        }
        return 1;
    }
    const int raw = rawLevel(L, level);
    if (raw < 0)
        return 0;
    const CallInfo* ci = L->ci - raw;
    Closure* shown = shownFunction(L, ci);
    const bool asRunning = reading == frames::Reading::Running;
    const bool hidden = !asRunning && isHidden(L, shown);
    lua_getinfo(L, raw, what, ar);
    ar->nupvals = shown->nupvalues;
    if (wantsFunction && !asRunning)
        setclvalue(L, L->top - 1, shown);
    if (hidden) {
        ar->source = "=[C]";
        ar->short_src = "[C]";
        ar->what = "C";
        ar->name = nullptr;
        ar->currentline = ar->linedefined = -1;
    }
    return 1;
}

// Discord: prostone_hel - leakd.fr
int info(lua_State* L) {
    const int arg = lua_isthread(L, 1) ? 1 : 0;
    lua_State* L1 = arg ? lua_tothread(L, 1) : L;
    const int given = arg + 1;
    lua_rawcheckstack(L, 12);
    lua_Debug ar = {};
    Closure* function = nullptr;
    bool proxy = false;
    int level = -1;
    if (lua_isnumber(L, given)) {
        level = int(lua_tointeger(L, given));
        luaL_argcheck(L, level >= 0, given, "level can't be negative");
    } else if (arg == 0 && lua_isfunction(L, 1)) {
        function = closureAt(L, 1);
    } else if (arg == 0 && pushProxied(L, 1)) {
        proxy = true;
        function = closureAt(L, -1);
        lua_pop(L, 1);
    } else {
        luaL_argerror(L, given, "function or level expected");
    }
    const char* options = luaL_checkstring(L, arg + 2);
    if (function) {
        pushClosureObject(L, function);
        functionInfo(L, "slna", &ar);
    } else {
        if (lua_State* caller = arg ? nullptr : hookedThread(L))
            L1 = caller;
        const int raw = rawLevel(L1, level, true);
        if (raw < 0)
            return 0;
        lua_getinfo(L1, raw, "slna", &ar);
        function = shownFunction(L1, L1->ci - raw);
    }
    int results = 0;
    bool occurs[26] = {};
    for (const char* it = options; *it; ++it) {
        if (unsigned(*it - 'a') < 26) {
            if (occurs[*it - 'a'])
                luaL_argerror(L, arg + 2, "duplicate option");
            occurs[*it - 'a'] = true;
        }
        ++results;
        switch (*it) {
        case 's': lua_pushstring(L, ar.short_src); break;
        case 'l': lua_pushinteger(L, ar.currentline); break;
        case 'n': lua_pushstring(L, ar.name ? ar.name : ""); break;
        case 'f':
            if (proxy)
                lua_pushvalue(L, 1);
            else
                pushClosureObject(L, function);
            break;
        case 'a':
            lua_pushinteger(L, ar.nparams);
            lua_pushboolean(L, ar.isvararg);
            ++results;
            break;
        default: luaL_argerror(L, arg + 2, "invalid option");
        }
    }
    return results;
}

// by LeakD - leakd.fr
void openInfo(Env& env) {
    lua_State* L = env.L;
    pushGenv(env);
    lua_pushcfunction(L, info, "info");
    lua_rawsetfield(L, -2, "info");
    lua_rawgetfield(L, -1, "debug");
    if (lua_istable(L, -1)) {
        lua_pushcfunction(L, info, "info");
        lua_rawsetfield(L, -2, "info");
    }
    lua_pop(L, 2);
}

const exec::Module kModule{openInfo, 1};

}

bool isStub(const Closure* function) {
    return !function->isC && function->l.p->bytecodeid == kStubId;
}

Closure* stubCopy(const Closure* stub) {
    return copyIn(stub->l.p);
}

Closure* stubCode(const Closure* stub) {
    const Proto* p = stub->l.p;
    for (int i = 0; i < p->sizek; ++i)
        if (ttisfunction(&p->k[i]) && clvalue(&p->k[i])->isC && clvalue(&p->k[i])->nupvalues > 1)
            return clvalue(&clvalue(&p->k[i])->c.upvals[1]);
    return nullptr;
}

int rawLevel(lua_State* L, int level, bool skipHidden) {
    if (level < 0)
        return -1;
    for (const CallInfo* ci = L->ci; ci > L->base_ci; --ci) {
        if (isOurs(ci) || (skipHidden && anyHidden && ttisfunction(ci->func) && isHidden(L, shownFunction(L, ci))))
            continue;
        if (level-- == 0)
            return int(L->ci - ci);
    }
    return -1;
}

// leakd.fr
bool pushFrameFunction(lua_State* L, int level) {
    const int raw = rawLevel(L, level);
    if (raw < 0)
        return false;
    pushClosureObject(L, shownFunction(L, L->ci - raw));
    return true;
}

bool pushRawFrame(lua_State* L, int raw) {
    const CallInfo* ci = L->ci - raw;
    if (isOurs(ci))
        return false;
    pushClosureObject(L, shownFunction(L, ci));
    return true;
}

void functionInfo(lua_State* L, const char* what, lua_Debug* ar) {
    viewFrames(L, -1, what, ar, frames::Reading::Shown);
    lua_pop(L, 1);
}

void watchFrames() {
    frames::view = viewFrames;
}

void hideFunction(lua_State* L, int idx, bool hidden) {
    watchFrames();
    anyHidden = anyHidden || hidden;
    setMark(L, Mark::Hidden, idx, hidden);
}

}
