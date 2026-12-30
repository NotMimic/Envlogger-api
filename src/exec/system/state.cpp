// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/system.h"

#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "exec/closures/common.h"
#include "exec/system/awaited.h"
#include "exec/system/net.h"

#include "lapi.h"
#include "ltm.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>

namespace rbx::exec::system {
namespace {

char kStateKey;

void destroyState(lua_State*, void* memory) {
    delete *static_cast<State**>(memory);
}

}

State& stateOf(lua_State* L) {
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kStateKey);
    if (void* memory = lua_touserdata(L, -1)) {
        lua_pop(L, 1);
        return **static_cast<State**>(memory);
    }
    lua_pop(L, 1);
    Env& env = envOf(L);
    lua_setmemcat(L, kInternalMemcat);
    State** slot = static_cast<State**>(lua_newuserdatadtor(L, sizeof(State*), destroyState));
    *slot = nullptr;
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kStateKey);
    lua_setmemcat(L, 0);
    State* state = new State();
    *slot = state;
    std::random_device rd;
    state->random.seed(env.config.randomSeed ? env.config.randomSeed : (uint64_t(rd()) << 32 | rd()));
    state->assetSalt = std::to_string(state->random());
    return *state;
}

// made by Prostone - leakd.fr
std::shared_ptr<const Config> networkOf(lua_State* L) {
    State& state = stateOf(L);
    if (!state.network)
        state.network = net::settingsOf(envOf(L).config);
    return state.network;
}

std::string checkString(lua_State* L, int idx) {
    if (lua_type(L, idx) != LUA_TSTRING)
        luaL_typeerrorL(L, idx, "string");
    size_t len = 0;
    const char* s = lua_tolstring(L, idx, &len);
    return std::string(s, len);
}

std::string checkMethodString(lua_State* L, int idx) {
    if (lua_isnone(L, idx))
        luaL_error(L, "missing argument #%d (string expected)", idx);
    if (lua_type(L, idx) != LUA_TSTRING)
        luaL_error(L, "invalid argument #%d (string expected, got %s)", idx, luaT_objtypename(L, luaA_toobject(L, idx)));
    return checkString(L, idx);
}

double checkNumber(lua_State* L, int idx) {
    if (lua_type(L, idx) != LUA_TNUMBER)
        luaL_typeerrorL(L, idx, "number");
    return lua_tonumber(L, idx);
}

void pushString(lua_State* L, std::string_view s) {
    lua_pushlstring(L, s.data(), s.size());
}

void fail(lua_State* L, const std::string& message) {
    luaL_error(L, "%s", message.c_str());
}

void logDecoded(lua_State* L, const char* via, std::string_view text) {
    if (text.size() <= 64 || !envOf(L).log.enabled || threadInfo(L).internal)
        return;
    log::Event e;
    e.kind = log::Kind::String;
    e.seq = envOf(L).nextSeq++;
    e.target = via;
    e.args.push_back(log::captureString(text.data(), text.size()));
    logEvent(L, std::move(e));
}

// LeakD Env Logger
int yieldResults(lua_State* L, int count, double seconds) {
    if (!lua_isyieldable(L))
        raiseError(L, "attempt to yield across a metamethod/C-call boundary");
    lua_pushinteger(L, count);
    lua_insert(L, -(count + 1));
    int keep = count + 1;
    int drop = lua_gettop(L) - keep;
    for (int i = 0; i < drop; ++i)
        lua_remove(L, 1);
    return envOf(L).scheduler->yieldFor(L, seconds);
}

void global(Env& env, const char* name, lua_CFunction fn, lua_Continuation cont) {
    defineGlobal(env, name, fn, nullptr, cont);
}

void pushMethod(lua_State* L, const char* logName, const char* name, lua_CFunction fn) {
    pushApi(L, describeApi(logName, name, fn, nullptr, true, nullptr), 0, "");
    closures::setMark(L, closures::Mark::Executor, -1);
}

void pushOpenLibrary(Env& env, const char* name) {
    lua_State* L = env.L;
    pushGenv(env);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_rawsetfield(L, -3, name);
    lua_remove(L, -2);
}

bool compileForCaller(lua_State* L, const std::string& chunkName, const std::string& source, std::string& error) {
    lua_rawcheckstack(L, 4);
    lua_Debug ar;
    bool found = false;
    for (int level = 1; level < 8 && !found && lua_getinfo(L, level, "f", &ar); ++level) {
        if (!lua_iscfunction(L, -1)) {
            lua_getfenv(L, -1);
            lua_remove(L, -2);
            found = true;
        } else {
            lua_pop(L, 1);
        }
    }
    if (!found)
        lua_pushvalue(L, LUA_GLOBALSINDEX);
    int envIndex = lua_gettop(L);
    if (!compileAndLoad(L, chunkName, source, envIndex, error)) {
        lua_remove(L, envIndex);
        return false;
    }
    lua_remove(L, envIndex);
    return true;
}

// by LeakD
}
