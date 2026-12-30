// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "exec/exec.h"

#include "lua.h"
#include "lualib.h"

#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstring>
#include <unordered_set>

namespace rbx::exec::closures {
namespace {

constexpr size_t kMaxSource = 16u << 20;

int ncContinuation(lua_State* L, int status) {
    if (status == LUA_OK)
        return lua_gettop(L);
    stripPosition(L);
    lua_error(L);
}

int ncTrampoline(lua_State* L) {
    if (int results = 0; metatableWrites && runWritten(L, results))
        return results;
    int nargs = lua_gettop(L);
    lua_rawcheckstack(L, 2);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    return nestedCall(L, nargs);
}

int newcclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    std::string name = lua_isnoneornil(L, 2) ? std::string() : needString(L, 2);
    pushNewCClosure(L, 1, name.empty() ? nullptr : name.c_str());
    return 1;
}

// by LeakD - leakd.fr
int newlclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    std::string name = lua_isnoneornil(L, 2) ? std::string() : needString(L, 2);
    lua_settop(L, 1);
    pushForwarder(L, 1, name.empty() ? nullptr : name.c_str());
    setMark(L, Mark::Executor, -1);
    keepAlive(L, 1);
    return 1;
}

int clonefunction(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    lua_settop(L, 1);
    pushCopy(L, 1);
    markClone(L, 1, 2);
    if (closureAt(L, 2)->isC && hasMark(L, Mark::NewC, 2))
        closureAt(L, 2)->c.debugname = nullptr;
    return 1;
}

int iscclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    lua_pushboolean(L, closureAt(L, 1)->isC);
    return 1;
}

int islclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    lua_pushboolean(L, !closureAt(L, 1)->isC);
    return 1;
}

int isexecutorclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    lua_pushboolean(L, isExecutorClosure(L, 1));
    return 1;
}

int isnewcclosure(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    lua_pushboolean(L, hasMark(L, Mark::NewC, 1));
    return 1;
}

int checkcaller(lua_State* L) {
    lua_pushthread(L);
    lua_pushboolean(L, !hasMark(L, Mark::Foreign, -1));
    return 1;
}

// leakd.fr
int loadstring(lua_State* L) {
    needType(L, 1, LUA_TSTRING);
    std::string source = needString(L, 1);
    bool named = !lua_isnoneornil(L, 2);
    std::string chunkName = named ? needString(L, 2) : envOf(L).config.context == "studio" ? source : std::string("@");
    if (source.size() > kMaxSource)
        raiseError(L, "not enough memory");
    lua_settop(L, 0);
    lua_rawcheckstack(L, 4);
    std::string error;
    bool ok = compileAndLoad(L, chunkName, source, 0, error);
    codeLoaded(L, "loadstring", chunkName, source, ok ? L : nullptr, error);
    if (!ok) {
        lua_pushnil(L);
        lua_pushlstring(L, error.data(), error.size());
    }
    suppressCallLog(L);
    Env& env = envOf(L);
    if (env.log.enabled && !threadInfo(L).internal) {
        log::Event e;
        e.kind = log::Kind::Load;
        e.seq = env.nextSeq++;
        e.target = "loadstring";
        e.member = "loadstring";
        e.args.push_back(log::captureString(source.data(), source.size()));
        if (named)
            e.args.push_back(log::captureString(chunkName.data(), chunkName.size()));
        for (int i = 1; i <= lua_gettop(L); ++i)
            e.results.push_back(log::capture(L, i));
        e.failed = !ok;
        if (!ok)
            e.message = error;
        logEvent(L, std::move(e));
    }
    return lua_gettop(L);
}

void collectFunctions(lua_State* L, int idx, std::unordered_set<const void*>& out) {
    lua_rawcheckstack(L, 6);
    for (int it = 0; (it = lua_rawiter(L, idx, it)) >= 0; lua_pop(L, 2)) {
        if (lua_isfunction(L, -1)) {
            out.insert(lua_topointer(L, -1));
        } else if (lua_istable(L, -1)) {
            int table = lua_gettop(L);
            for (int inner = 0; (inner = lua_rawiter(L, table, inner)) >= 0; lua_pop(L, 2))
                if (lua_isfunction(L, -1))
                    out.insert(lua_topointer(L, -1));
        }
    }
}

// by Prostone
void markExecutorFunctions(Env& env) {
    lua_State* L = env.L;
    lua_rawcheckstack(L, 8);
    std::unordered_set<const void*> roblox;
    lua_getref(L, env.renvRef);
    collectFunctions(L, lua_gettop(L), roblox);
    lua_pop(L, 1);
    pushGenv(env);
    int genv = lua_gettop(L);
    for (const char* name : {"print", "warn"}) {
        lua_rawgetfield(L, genv, name);
        if (lua_isfunction(L, -1) && !roblox.count(lua_topointer(L, -1)))
            setMark(L, Mark::Disowned, -1);
        roblox.insert(lua_topointer(L, -1));
        lua_pop(L, 1);
    }
    auto mark = [&](int idx) {
        if (lua_iscfunction(L, idx) && !roblox.count(lua_topointer(L, idx)))
            setMark(L, Mark::Executor, idx);
    };
    for (int it = 0; (it = lua_rawiter(L, genv, it)) >= 0; lua_pop(L, 2)) {
        mark(-1);
        if (lua_istable(L, -1)) {
            int table = lua_gettop(L);
            for (int inner = 0; (inner = lua_rawiter(L, table, inner)) >= 0; lua_pop(L, 2))
                mark(-1);
        }
    }
    lua_pop(L, 1);
}

void openClosures(Env& env) {
    defineGlobal(env, "loadstring", loadstring);
    defineGlobal(env, "newcclosure", newcclosure);
    defineGlobal(env, "newlclosure", newlclosure);
    defineGlobal(env, "clonefunction", clonefunction);
    defineGlobal(env, "iscclosure", iscclosure);
    defineGlobal(env, "islclosure", islclosure);
    defineGlobal(env, "isexecutorclosure", isexecutorclosure);
    defineGlobal(env, "checkclosure", isexecutorclosure);
    defineGlobal(env, "isourclosure", isexecutorclosure);
    defineGlobal(env, "isnewcclosure", isnewcclosure);
    defineGlobal(env, "checkcaller", checkcaller);
}

// made by Prostone - leakd.fr
const exec::Module kModule{openClosures};
const exec::Module kMarkModule{markExecutorFunctions, INT_MAX};

std::string withoutPositions(const std::string& text) {
    std::string out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        size_t cut = std::string::npos;
        for (size_t colon = end; colon-- > at && cut == std::string::npos;) {
            if (text[colon] != ':')
                continue;
            size_t digits = colon;
            while (digits > at && std::isdigit(static_cast<unsigned char>(text[digits - 1])))
                --digits;
            if (digits < colon && digits > at && text[digits - 1] == ':')
                cut = colon + 1;
        }
        if (cut == std::string::npos) {
            out.append(text, at, end + 1 - at);
            at = end + 1;
            continue;
        }
        while (cut < text.size() && std::isspace(static_cast<unsigned char>(text[cut])))
            ++cut;
        at = cut;
    }
    return out;
}

}

void pushNewCClosure(lua_State* L, int idx, const char* name) {
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 3);
    lua_pushvalue(L, idx);
    if (closureAt(L, idx)->isC) {
        lua_pushnil(L);
    } else {
        pushCopy(L, idx);
        markClone(L, idx, -1);
        keepAlive(L, idx);
        keepAlive(L, -1);
    }
    lua_pushcclosurek(L, ncTrampoline, name, 2, ncContinuation);
    setMark(L, Mark::NewC, -1);
    setMark(L, Mark::Executor, -1);
}

// LeakD Env Logger
bool pushWrapped(lua_State* L, int idx) {
    const Closure* function = closureAt(L, idx);
    return function->isC && function->c.f == ncTrampoline && lua_getupvalue(L, idx, 1);
}

void stripPosition(lua_State* L) {
    if (lua_type(L, -1) != LUA_TSTRING)
        return;
    size_t len = 0;
    const char* text = lua_tolstring(L, -1, &len);
    if (!std::memchr(text, ':', len))
        return;
    const std::string shown = withoutPositions(std::string(text, len));
    if (shown.size() == len)
        return;
    lua_rawcheckstack(L, 1);
    lua_pushlstring(L, shown.data(), shown.size());
    lua_replace(L, -2);
}

}
