// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "exec/closures/common.h"

#include "lua.h"
#include "lualib.h"

#include <vector>

namespace rbx::exec::instances {
namespace {

struct SignalHandle {
    SignalRef signal;
};
struct ConnectionHandle {
    ConnectionRef connection;
};

char kSignalMetaKey;
char kConnectionMetaKey;

SignalRef selfSignal(lua_State* L, const char* method) {
    auto* self = static_cast<SignalHandle*>(lua_touserdatatagged(L, 1, kTagPsmSignal));
    if (!self)
        argError(L, 1, method, "PsmSignal");
    return self->signal;
}

void pushConnectionHandle(lua_State* L, const ConnectionRef& connection) {
    lua_rawcheckstack(L, 3);
    void* memory = lua_newuserdatatagged(L, sizeof(ConnectionHandle), kTagPsmConnection);
    new (memory) ConnectionHandle{connection};
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kConnectionMetaKey);
    lua_setmetatable(L, -2);
}

int psmNew(lua_State* L) {
    lua_rawcheckstack(L, 3);
    void* memory = lua_newuserdatatagged(L, sizeof(SignalHandle), kTagPsmSignal);
    new (memory) SignalHandle{makeSignal("PsmSignal")};
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kSignalMetaKey);
    lua_setmetatable(L, -2);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int connectWith(lua_State* L, const char* method, bool once) {
    Env& env = envOf(L);
    SignalRef signal = selfSignal(L, method);
    if (!lua_isfunction(L, 2))
        argError(L, 2, method, "function");
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->once = once;
    c->id = env.nextCallbackId++;
    c->hold(L, 2);
    signal->connections.push_back(c);
    env.connectedSignals.push_back(signal);
    pushConnectionHandle(L, c);
    if (env.log.enabled && !threadInfo(L).internal) {
        suppressCallLog(L);
        log::Event e;
        e.kind = log::Kind::Connect;
        e.seq = env.nextSeq++;
        e.callbackId = c->id;
        e.receiver = log::capture(L, 1);
        e.member = method;
        e.target = std::string("PsmSignal:") + method;
        e.args.push_back(log::capture(L, 2));
        e.results.push_back(log::capture(L, -1));
        logEvent(L, std::move(e));
    }
    return 1;
}

int psmConnect(lua_State* L) {
    return connectWith(L, "Connect", false);
}
int psmOnce(lua_State* L) {
    return connectWith(L, "Once", true);
}

int psmWait(lua_State* L) {
    SignalRef signal = selfSignal(L, "Wait");
    if (!lua_isyieldable(L))
        raiseError(L, "thread is not yieldable");
    lua_settop(L, 1);
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->once = true;
    c->hold(L, 0);
    signal->connections.push_back(c);
    return lua_yield(L, 0);
}

// by LeakD - leakd.fr
int psmWaitDone(lua_State* L, int) {
    return lua_gettop(L) - 1;
}

void spawnListener(lua_State* L, const ConnectionRef& c, int count) {
    Env& env = envOf(L);
    lua_rawcheckstack(L, 3);
    lua_getref(L, c->threadRef);
    lua_State* parent = lua_tothread(L, -1);
    lua_State* co = lua_newthread(L);
    if (parent) {
        threadInfo(co).identity = threadInfo(parent).identity;
        threadInfo(co).script = threadInfo(parent).script;
    }
    threadInfo(co).scope = c->id;
    lua_rawcheckstack(co, count + 2);
    lua_getref(co, c->funcRef);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = c->id;
    enter.target = "PsmSignal";
    for (int i = 0; i < count; ++i) {
        lua_xpush(L, co, 2 + i);
        if (i < 16)
            enter.args.push_back(log::capture(co, -1));
    }
    logEvent(co, std::move(enter));
    c->ran = true;
    env.scheduler->resume(co, L, count);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = c->id;
    logEvent(co, std::move(leave));
    lua_pop(L, 2);
}

int psmFire(lua_State* L) {
    SignalRef signal = selfSignal(L, "Fire");
    int count = lua_gettop(L) - 1;
    std::vector<ConnectionRef> snapshot = signal->connections;
    for (const ConnectionRef& c : snapshot) {
        if (envOf(L).expired())
            break;
        if (!c->connected)
            continue;
        RunningHandler running(c);
        if (c->once)
            disconnect(L, c);
        if (c->funcRef)
            spawnListener(L, c, count);
        else
            resumeWaiter(L, c, 2, count);
    }
    return 0;
}

// leakd.fr
int psmDisconnect(lua_State* L) {
    auto* self = static_cast<ConnectionHandle*>(lua_touserdatatagged(L, 1, kTagPsmConnection));
    if (!self)
        argError(L, 1, "Disconnect", "PsmConnection");
    ConnectionRef c = self->connection;
    bool was = c->connected;
    disconnect(L, c);
    Env& env = envOf(L);
    if (was && env.log.enabled && !threadInfo(L).internal) {
        suppressCallLog(L);
        log::Event e;
        e.kind = log::Kind::Disconnect;
        e.seq = env.nextSeq++;
        e.callbackId = c->id;
        e.receiver = log::capture(L, 1);
        e.target = "Disconnect";
        logEvent(L, std::move(e));
    }
    return 0;
}

int memberIndex(lua_State* L) {
    lua_settop(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
    if (lua_isfunction(L, -1)) {
        closures::pushCopy(L, -1);
        if (closures::hasMark(L, closures::Mark::Executor, -2))
            closures::setMark(L, closures::Mark::Executor, -1);
    }
    return 1;
}

void makeMetatable(lua_State* L, void* key, const char* type, bool callable) {
    lua_createtable(L, 0, 3);
    lua_insert(L, -2);
    lua_setreadonly(L, -1, true);
    lua_pushcclosure(L, memberIndex, nullptr, 1);
    lua_setfield(L, -2, "__index");
    if (callable) {
        pushApiFunction(L, "PsmSignal:Fire", "", psmFire);
        lua_setfield(L, -2, "__call");
    }
    lua_pushstring(L, type);
    lua_setfield(L, -2, "__type");
    lua_rawsetp(L, LUA_REGISTRYINDEX, key);
}

// by Prostone
void setMethod(lua_State* L, const char* logName, const char* key, lua_CFunction fn, lua_Continuation cont = nullptr) {
    pushApiFunction(L, logName, "", fn, cont);
    lua_setfield(L, -2, key);
}

void open(Env& env) {
    lua_State* L = env.L;
    lua_setuserdatadtor(L, kTagPsmSignal, [](lua_State*, void* p) { static_cast<SignalHandle*>(p)->~SignalHandle(); });
    lua_setuserdatadtor(L, kTagPsmConnection, [](lua_State*, void* p) { static_cast<ConnectionHandle*>(p)->~ConnectionHandle(); });

    lua_newtable(L);
    setMethod(L, "PsmSignal:Connect", "Connect", psmConnect);
    setMethod(L, "PsmSignal:Once", "Once", psmOnce);
    setMethod(L, "PsmSignal:Wait", "Wait", psmWait, psmWaitDone);
    setMethod(L, "PsmSignal:Fire", "Fire", psmFire);
    makeMetatable(L, &kSignalMetaKey, "PsmSignal", true);

    lua_newtable(L);
    setMethod(L, "PsmConnection:Disconnect", "Disconnect", psmDisconnect);
    makeMetatable(L, &kConnectionMetaKey, "PsmConnection", false);

    defineInOpenLibrary(env, "PsmSignal", "new", psmNew);
    defineInOpenLibrary(env, "Signal", "new", psmNew);
}

const Module kModule{open};

}
}
