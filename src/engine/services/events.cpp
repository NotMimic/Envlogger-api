// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/suppose.h"
#include "engine/services/session.h"
#include "engine/signal.h"

#include "lualib.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace rbx::dt {
bool copyMisc(lua_State* L, int idx);
bool copyParams(lua_State* L, int idx);
bool copyRandom(lua_State* L, int idx);
bool copyCurveType(lua_State* L, int idx);
bool copyShared(lua_State* L, int idx);
}

namespace rbx {
void pushConnectionAnew(lua_State* L, const ConnectionRef& connection);
}

namespace rbx::services {
namespace {

struct Copier {
    lua_State* L;
    bool toServer = false;
    std::vector<const void*> open = {};

    void copy(int idx) {
        idx = lua_absindex(L, idx);
        lua_rawcheckstack(L, 6);
        switch (lua_type(L, idx)) {
        case LUA_TFUNCTION: toServer ? lua_pushnil(L) : lua_pushvalue(L, idx); return;
        case LUA_TTHREAD: lua_pushnil(L); return;
        case LUA_TBUFFER: {
            size_t size = 0;
            const void* from = lua_tobuffer(L, idx, &size);
            void* to = lua_newbuffer(L, size);
            if (size)
                std::memcpy(to, from, size);
            return;
        }
        case LUA_TUSERDATA: object(idx); return;
        case LUA_TTABLE: table(idx); return;
        default: lua_pushvalue(L, idx); return;
        }
    }

// LeakD Env Logger
    void object(int idx) {
        const std::optional<Variant> value = dt::toVariant(L, idx);
        if (InstanceRef instance = toInstance(L, idx))
            pushInstance(L, instance);
        else if (value && std::holds_alternative<EnumValue>(*value))
            lua_pushvalue(L, idx);
        else if (value)
            dt::push(L, *value);
        else if (toServer)
            lua_pushnil(L);
        else if (SignalRef signal = toSignal(L, idx))
            pushSignal(L, signal);
        else if (ConnectionRef connection = toConnection(L, idx))
            pushConnectionAnew(L, connection);
        else if (!dt::copyMisc(L, idx) && !dt::copyParams(L, idx) && !dt::copyRandom(L, idx) && !dt::copyCurveType(L, idx) &&
            !dt::copyShared(L, idx))
            lua_pushnil(L);
    }

    bool key(int idx) {
        idx = lua_absindex(L, idx);
        const int type = lua_type(L, idx);
        if (type == LUA_TSTRING) {
            lua_pushvalue(L, idx);
            return true;
        }
        if (type == LUA_TNUMBER) {
            const double n = lua_tonumber(L, idx);
            const std::string text = std::to_string(n >= -9223372036854775808.0 && n < 9223372036854775808.0 ? int64_t(n) : INT64_MIN);
            lua_pushlstring(L, text.data(), text.size());
            return true;
        }
        if (toServer)
            return false;
        if (type == LUA_TBOOLEAN || type == LUA_TTHREAD)
            raiseError(L, "Invalid table key type used");
        std::string name = castName(L, idx);
        const std::optional<Variant> value = type == LUA_TUSERDATA ? dt::toVariant(L, idx) : std::nullopt;
        if (type == LUA_TTABLE)
            name = "Table";
        else if (type == LUA_TBUFFER)
            name = "Buffer";
        else if (name == "BrickColor")
            name = "int";
        else if (name == "InstanceHandle")
            name = "InstanceRef";
        else if (value && std::holds_alternative<EnumValue>(*value))
            name = "token";
        size_t size = 0;
        const char* said = luaL_tolstring(L, idx, &size);
        const std::string text = "<" + name + "> (" + std::string(said, size) + ")";
        lua_pop(L, 1);
        lua_pushlstring(L, text.data(), text.size());
        return true;
    }

// by LeakD
    void table(int idx) {
        const void* pointer = lua_topointer(L, idx);
        if (std::find(open.begin(), open.end(), pointer) != open.end())
            raiseError(L, "tables cannot be cyclic");
        if (open.size() >= 1000)
            raiseError(L, "not enough memory");
        open.push_back(pointer);
        int length = lua_objlen(L, idx);
        lua_createtable(L, length, 0);
        if (length > 0) {
            for (int i = 1; i <= length; ++i) {
                lua_rawgeti(L, idx, i);
                copy(-1);
                lua_rawseti(L, -3, i);
                lua_pop(L, 1);
            }
        } else {
            lua_pushnil(L);
            while (lua_next(L, idx)) {
                if (key(-2)) {
                    copy(-2);
                    lua_rawset(L, -5);
                }
                lua_pop(L, 1);
            }
        }
        open.pop_back();
    }
};

int pushCopies(lua_State* L, int first, bool toServer = false) {
    int top = lua_gettop(L);
    Copier copier{L, toServer};
    for (int i = first; i <= top; ++i)
        copier.copy(i);
    return lua_gettop(L) - top;
}

int storeValues(lua_State* L, int n) {
    lua_createtable(L, n, 0);
    lua_insert(L, -(n + 1));
    for (int i = n; i >= 1; --i)
        lua_rawseti(L, -(i + 1), i);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    return ref;
}

// Discord: prostone_hel - leakd.fr
void loadValues(lua_State* L, int ref, int n) {
    lua_rawcheckstack(L, n + 4);
    lua_getref(L, ref);
    int table = lua_gettop(L);
    for (int i = 1; i <= n; ++i)
        lua_rawgeti(L, table, i);
    lua_remove(L, table);
}

int fireEvent(lua_State* L) {
    InstanceRef event = self(L);
    int n = pushCopies(L, 2);
    int ref = storeValues(L, n);
    auto it = event->signals.find("Event");
    if (it != event->signals.end())
        it->second->fire(L, [&](lua_State* s) {
            loadValues(s, ref, n);
            return n;
        });
    lua_unref(L, ref);
    return 0;
}

thread_local std::string raisedAt;

int noteTrace(lua_State* L) {
    raisedAt = stackTrace(L);
    lua_settop(L, 1);
    return 1;
}

char kInvoked;

int invocationDone(lua_State* L, int status) {
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = lua_tointeger(L, lua_upvalueindex(2));
    lua_remove(L, 1);
    if (status != LUA_OK) {
        leave.failed = true;
        leave.message = raisedText(L);
        if (threadInfo(L).starting) {
            const std::string said = errorObjectText(L);
            leave.args = {log::captureString(said.data(), said.size()), log::captureString(raisedAt.data(), raisedAt.size())};
        }
    }
    logEvent(L, std::move(leave));
    lua_pushboolean(L, status == LUA_OK);
    lua_insert(L, 1);
    if (threadInfo(L).unheard)
        return 0;
    lua_State* waiter = lua_tothread(L, lua_upvalueindex(1));
    if (lua_costatus(L, waiter) != LUA_COSUS)
        return lua_gettop(L);
    lua_pushlightuserdata(L, &kInvoked);
    lua_insert(L, 1);
    const std::shared_ptr<SignalArgs> values = keepValues(L, lua_gettop(L));
    envOf(L).scheduler->wakeWithOld(waiter, [values, wait = uint64_t(lua_tonumber(L, lua_upvalueindex(4)))](lua_State* co) {
        const int n = pushValues(co, *values);
        if (threadInfo(co).invoking == wait)
            return n;
        lua_remove(co, -n);
        lua_remove(co, 1 - n);
        return n - 2;
    });
    return 0;
}

// by LeakD - leakd.fr
int invocation(lua_State* L) {
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = lua_tointeger(L, lua_upvalueindex(2));
    enter.target = "OnInvoke";
    enter.receiver = log::capture(L, lua_upvalueindex(3));
    for (int i = 2; i <= std::min(lua_gettop(L), 17); ++i)
        enter.args.push_back(log::capture(L, i));
    logEvent(L, std::move(enter));
    lua_pushcfunction(L, noteTrace, nullptr);
    lua_insert(L, 1);
    return lua_pcallyieldable(L, lua_gettop(L) - 2, LUA_MULTRET, 1);
}

lua_State* startInvocation(lua_State* L, const InstanceRef& function, lua_State* waiter, int n, uint64_t wait) {
    Env& env = envOf(L);
    lua_State* co = lua_newthread(L);
    lua_insert(L, -(n + 1));
    uint32_t id = env.nextCallbackId++;
    threadInfo(co).scope = id;
    threadInfo(co).unheard = false;
    lua_pushthread(waiter);
    lua_xmove(waiter, co, 1);
    lua_pushinteger(co, int(id));
    pushInstance(co, function);
    lua_pushnumber(co, double(wait));
    lua_pushcclosurek(co, invocation, "", 4, invocationDone);
    pushCallback(co, *function, "OnInvoke");
    lua_rawcheckstack(co, n + 4);
    lua_xmove(L, co, n);
    threadInfo(co).starting = true;
    env.scheduler->resume(co, L, n + 1);
    threadInfo(co).starting = false;
    return co;
}

int finishInvoke(lua_State* L, int count) {
    int ok = lua_gettop(L) - count + 1;
    if (!lua_toboolean(L, ok)) {
        if (!lua_tostring(L, -1))
            lua_pushliteral(L, "");
        lua_error(L);
    }
    return pushCopies(L, ok + 1);
}

// leakd.fr
int invokeResumed(lua_State* L, int) {
    threadInfo(L).invoking = 0;
    if (!lua_gettop(L) || lua_tolightuserdata(L, 1) != &kInvoked)
        return lua_gettop(L);
    lua_remove(L, 1);
    return finishInvoke(L, lua_gettop(L));
}

struct Unanswered {
    struct Call {
        std::shared_ptr<SignalArgs> values;
        uint64_t wait;
    };
    std::vector<Call> calls;
};

int invoke(lua_State* L) {
    InstanceRef function = self(L);
    Env& env = envOf(L);
    int n = pushCopies(L, 2);
    static std::atomic<uint64_t> waits{0};
    const uint64_t wait = ++waits;
    if (function->callbacks.count("OnInvoke")) {
        lua_State* co = startInvocation(L, function, L, n, wait);
        if (lua_status(co) != LUA_YIELD && !env.expired()) {
            int count = lua_gettop(co);
            lua_rawcheckstack(L, count + 2);
            lua_xmove(co, L, count);
            return finishInvoke(L, count);
        }
        if (!lua_isyieldable(L))
            threadInfo(co).unheard = true;
        checkYieldable(L);
        lua_settop(L, 0);
        threadInfo(L).invoking = wait;
        return env.scheduler->yieldExternal(L);
    }
    int made = 0;
    if (suppose::answer(L, function, made))
        return made;
    checkYieldable(L);
    lua_rawcheckstack(L, 1);
    lua_pushthread(L);
    lua_insert(L, -(n + 1));
    stateOf<Unanswered>(function).calls.push_back({keepValues(L, n + 1), wait});
    lua_settop(L, 0);
    threadInfo(L).invoking = wait;
    return env.scheduler->yieldExternal(L);
}

// by Prostone
}

void invokeWaiting(lua_State* L, const InstanceRef& function) {
    if (!function->isA("BindableFunction") || !function->callbacks.count("OnInvoke"))
        return;
    for (const Unanswered::Call& call : std::exchange(stateOf<Unanswered>(function).calls, {})) {
        const int top = lua_gettop(L);
        lua_rawcheckstack(L, 2);
        const int n = pushValues(L, *call.values) - 1;
        lua_State* waiter = lua_tothread(L, -(n + 1));
        if (waiter && lua_costatus(L, waiter) == LUA_COSUS)
            startInvocation(L, function, waiter, n, call.wait);
        lua_settop(L, top);
    }
}

namespace {

int fireServer(lua_State* L) {
    int top = lua_gettop(L);
    pushCopies(L, 2, true);
    lua_settop(L, top);
    serverHeard(L, self(L));
    return 0;
}

int serverReturned(lua_State* L, int status) {
    return finishYield(L, status);
}

int invokeServer(lua_State* L) {
    checkYieldable(L);
    InstanceRef remote = self(L);
    int top = lua_gettop(L);
    pushCopies(L, 2, true);
    lua_settop(L, top);
    int results = 0;
    if (suppose::answer(L, remote, results))
        return yieldWith(L, 0.1, results);
    lua_settop(L, 0);
    double seconds = serverAnswer(L, remote, results);
    if (seconds < 0 && (results = coreAnswer(L, *remote)) >= 0)
        seconds = 0.1;
    if (seconds >= 0)
        return yieldWith(L, seconds, results);
    return envOf(L).scheduler->yieldExternal(L);
}

// made by Prostone - leakd.fr
int fireClient(lua_State* L) {
    raiseError(L, "FireClient can only be called from the server");
}
int fireAllClients(lua_State* L) {
    raiseError(L, "FireAllClients can only be called from the server");
}
int invokeClient(lua_State* L) {
    raiseError(L, "InvokeClient can only be called from the server");
}

}

void openEvents(Env&) {
    registerMethod("BindableEvent", "Fire", fireEvent);
    registerMethod("BindableFunction", "Invoke", invoke, invokeResumed);
    for (const char* cls : {"RemoteEvent", "UnreliableRemoteEvent"}) {
        registerMethod(cls, "FireServer", fireServer);
        registerMethod(cls, "FireClient", fireClient, nullptr, false);
        registerMethod(cls, "FireAllClients", fireAllClients, nullptr, false);
    }
    registerMethod("RemoteFunction", "InvokeServer", invokeServer, serverReturned);
    registerMethod("RemoteFunction", "InvokeClient", invokeClient, nullptr, false);
}

}
