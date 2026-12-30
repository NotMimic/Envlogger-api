// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/signal.h"

#include "core/tags.h"
#include "datatypes/datatypes.h"
#include "datatypes/internal.h"
#include "engine/binding.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/suppose.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <atomic>
#include <new>
#include <optional>
#include <sstream>
#include <utility>
#include <vector>

namespace rbx {
namespace services {
void touchListeners(lua_State* L, const Signal& signal, bool added);
}
namespace {

char kSignalMethodsKey;
char kConnectionCacheKey;

struct SignalBox {
    SignalRef ref;
    const char* alias = nullptr;
};
struct ConnectionBox {
    ConnectionRef ref;
};

SignalRef selfSignal(lua_State* L) {
    SignalRef s = toSignal(L, 1);
    if (!s)
        raiseError(L, "Expected ':' not '.' calling member function Connect");
    return s;
}

// leakd.fr
ConnectionRef selfConnection(lua_State* L) {
    ConnectionRef c = toConnection(L, 1);
    if (!c)
        raiseError(L, "Expected ':' not '.' calling member function Disconnect");
    return c;
}

std::string signalPath(lua_State* L, const SignalRef& signal) {
    pushSignal(L, signal);
    log::Value v = log::capture(L, -1);
    lua_pop(L, 1);
    return v.text;
}

void requireEvent(lua_State* L, const Signal& signal, const char* verb) {
    InstanceRef owner = signal.owner.lock();
    const api::Member* member = owner ? owner->cls->findMember(signal.name) : nullptr;
    if (member && member->kind == api::MemberKind::Event)
        requireMember(L, *member, verb);
}

bool engineOnly(const Signal& signal) {
    const InstanceRef owner = signal.owner.lock();
    const api::Member* member = owner ? owner->cls->findMember(signal.name) : nullptr;
    return member && member->kind == api::MemberKind::Event && (member->flags & api::kHidden);
}

int connectWith(lua_State* L, const char* method, bool once) {
    Env& env = envOf(L);
    SignalRef signal = toSignal(L, 1);
    if (!signal)
        luaL_typeerrorL(L, 1, "RBXScriptSignal");
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->once = once;
    bool ok = lua_isfunction(L, 2);
    if (ok) {
        requireEvent(L, *signal, "connect");
        c->id = env.nextCallbackId++;
        if (engineOnly(*signal)) {
            c->connected = false;
        } else {
            c->hold(L, 2);
            signal->connections.push_back(c);
            if (!std::exchange(signal->listed, true))
                env.connectedSignals.push_back(signal);
            services::touchListeners(L, *signal, true);
        }
    } else {
        log::Event error;
        error.kind = log::Kind::Output;
        error.target = "error";
        error.message = "Attempt to connect failed: Passed value is not a function";
        services::logMessage(L, error.message, 3);
        constexpr int kInfo = 1;
        services::logMessage(L, "Stack Begin", kInfo);
        std::istringstream trace(stackTrace(L));
        for (std::string frame; std::getline(trace, frame);)
            services::logMessage(L, frame, kInfo);
        services::logMessage(L, "Stack End", kInfo);
        logEvent(L, std::move(error));
        c->connected = false;
    }
    pushConnection(L, c);
    if (ok && env.log.enabled && !threadInfo(L).internal) {
        suppressCallLog(L);
        log::Event e;
        e.kind = log::Kind::Connect;
        e.seq = env.nextSeq++;
        e.callbackId = c->id;
        e.receiver = log::capture(L, 1);
        e.member = method;
        e.target = e.receiver.text + ":" + method;
        e.args.push_back(log::capture(L, 2));
        e.results.push_back(log::capture(L, -1));
        logEvent(L, std::move(e));
    }
    return 1;
}

// by Prostone
int signalConnect(lua_State* L) {
    return connectWith(L, "Connect", false);
}
int signalConnectParallel(lua_State* L) {
    if (!threadInfo(L).script)
        raiseError(L, "Function Event.ConnectParallel can only be used inside scripts");
    return connectWith(L, "ConnectParallel", false);
}
int signalOnce(lua_State* L) {
    return connectWith(L, "Once", true);
}

int signalWait(lua_State* L) {
    SignalRef signal = selfSignal(L);
    if (!lua_isyieldable(L))
        raiseError(L, "thread cannot be yielded to Wait");
    requireEvent(L, *signal, "wait");
    if (const size_t waits = signal->connections.size(); waits % 1024 == 1023 && !fitsMemory(L, envOf(L), waits * 2 * sizeof(Connection)))
        raiseError(L, "not enough memory");
    lua_settop(L, 1);
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->once = true;
    c->hold(L, 0);
    signal->connections.push_back(c);
    services::touchListeners(L, *signal, true);
    suppose::awaited(L, signal);
    return lua_yield(L, 0);
}

int signalWaitDone(lua_State* L, int) {
    return lua_gettop(L) - 1;
}

int connectionDisconnect(lua_State* L) {
    ConnectionRef c = selfConnection(L);
    Env& env = envOf(L);
    bool was = c->connected;
    disconnect(L, c);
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

// made by Prostone - leakd.fr
const ApiDesc* signalMethod(const std::string& name) {
    if (name == "Connect" || name == "connect") {
        static const ApiDesc* const method = describeApi("RBXScriptSignal:Connect", "Connect", signalConnect, nullptr, true, nullptr);
        return method;
    }
    if (name == "ConnectParallel") {
        static const ApiDesc* const method = describeApi("RBXScriptSignal:ConnectParallel", "ConnectParallel", signalConnectParallel, nullptr, true, nullptr);
        return method;
    }
    if (name == "Once") {
        static const ApiDesc* const method = describeApi("RBXScriptSignal:Once", "Once", signalOnce, nullptr, true, nullptr);
        return method;
    }
    if (name == "Wait" || name == "wait") {
        static const ApiDesc* const method = describeApi("RBXScriptSignal:Wait", "Wait", signalWait, signalWaitDone, true, nullptr);
        return method;
    }
    return nullptr;
}

const ApiDesc* connectionMethod(const std::string& name) {
    if (name == "Disconnect" || name == "disconnect") {
        static const ApiDesc* const method = describeApi("RBXScriptConnection:Disconnect", "Disconnect", connectionDisconnect, nullptr, true, nullptr);
        return method;
    }
    return nullptr;
}

void pushCached(lua_State* L, const ApiDesc* desc) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kSignalMethodsKey);
    lua_rawgetp(L, -1, const_cast<ApiDesc*>(desc));
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        pushApi(L, desc, 0);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, const_cast<ApiDesc*>(desc));
    }
    lua_remove(L, -2);
}

std::string keyArg(lua_State* L) {
    return std::string(dt::textKey(L, 2));
}

[[noreturn]] void invalidMember(lua_State* L, const std::string& key, const char* type) {
    raiseError(L, key + " is not a valid member of " + type);
}

// LeakD Env Logger
int signalIndex(lua_State* L) {
    std::string key = keyArg(L);
    if (const ApiDesc* desc = signalMethod(key)) {
        pushApi(L, desc, 0);
        return 1;
    }
    invalidMember(L, key, "RBXScriptSignal");
}

int signalToString(lua_State* L) {
    std::string name = selfSignal(L)->shownName();
    if (const char* alias = static_cast<SignalBox*>(lua_touserdatatagged(L, 1, kTagSignal))->alias)
        name = alias;
    std::string out = "Signal " + name.substr(name.find(':') == std::string::npos ? 0 : name.find(':') + 1);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int connectionIndex(lua_State* L) {
    std::string key = keyArg(L);
    if (key == "Connected" || key == "connected") {
        lua_pushboolean(L, selfConnection(L)->connected);
        return 1;
    }
    if (const ApiDesc* desc = connectionMethod(key)) {
        pushCached(L, desc);
        return 1;
    }
    invalidMember(L, key, "RBXScriptConnection");
}

int connectionToString(lua_State* L) {
    lua_pushliteral(L, "Connection");
    return 1;
}

int signalNewIndex(lua_State* L) {
    invalidMember(L, keyArg(L), "RBXScriptSignal");
}
int connectionNewIndex(lua_State* L) {
    invalidMember(L, keyArg(L), "RBXScriptConnection");
}
int signalEq(lua_State* L) {
    const auto* a = static_cast<SignalBox*>(lua_touserdatatagged(L, 1, kTagSignal));
    const auto* b = static_cast<SignalBox*>(lua_touserdatatagged(L, 2, kTagSignal));
    lua_pushboolean(L, a && b && a->ref && a->ref == b->ref && a->alias == b->alias);
    return 1;
}

// by LeakD
int connectionEq(lua_State* L) {
    ConnectionRef a = toConnection(L, 1), b = toConnection(L, 2);
    lua_pushboolean(L, a && a == b);
    return 1;
}

void makeMetatable(lua_State* L, int tag, const char* type, lua_CFunction index, lua_CFunction newindex, lua_CFunction tostring,
    lua_CFunction eq) {
    lua_newtable(L);
    lua_pushcfunction(L, newindex, nullptr);
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, eq, nullptr);
    lua_setfield(L, -2, "__eq");
    lua_pushcfunction(L, index, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, tostring, nullptr);
    lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_pushstring(L, type);
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, tag);
}

void makeWeakCache(lua_State* L, void* key) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, key);
}

template<typename Box, typename Ref>
void pushCachedUserdata(lua_State* L, void* cacheKey, int tag, const Ref& ref) {
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, cacheKey);
    lua_rawgetp(L, -1, ref.get());
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        void* memory = lua_newuserdatataggedwithmetatable(L, sizeof(Box), tag);
        new (memory) Box{ref};
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, ref.get());
    }
    lua_remove(L, -2);
}

// Discord: prostone_hel - leakd.fr
}

bool Signal::hasListeners() const {
    return std::any_of(connections.begin(), connections.end(), [](const ConnectionRef& c) { return !c->foreign; });
}

std::string Signal::shownName() const {
    if (!shown.empty())
        return shown;
    constexpr std::pair<std::string_view, std::string_view> kPerName[] = {
        {"Changed:", "Changed"}, {"Attribute:", "AttributeChanged"}, {"Added:", "InstanceAdded"}, {"Removed:", "InstanceRemoved"}};
    for (const auto& [prefix, suffix] : kPerName)
        if (name.starts_with(prefix))
            return name.substr(prefix.size()) + std::string(suffix);
    return name;
}

std::shared_ptr<SignalArgs> keepValues(lua_State* L, int count) {
    lua_State* main = envOf(L).L;
    lua_rawcheckstack(L, 2);
    lua_createtable(L, count, 1);
    lua_insert(L, -(count + 1));
    const int table = lua_gettop(L) - count;
    for (int i = count; i >= 1; --i)
        lua_rawseti(L, table, i);
    const int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    return std::shared_ptr<SignalArgs>(new SignalArgs{ref, count}, [main](SignalArgs* a) {
        lua_unref(main, a->ref);
        delete a;
    });
}

int pushValues(lua_State* co, const SignalArgs& values) {
    lua_rawcheckstack(co, values.count + 4);
    lua_getref(co, values.ref);
    const int table = lua_gettop(co);
    for (int i = 1; i <= values.count; ++i)
        lua_rawgeti(co, table, i);
    lua_remove(co, table);
    return values.count;
}

void Signal::fire(lua_State* L, const std::function<int(lua_State*)>& pushArgs) {
    if (!hasListeners())
        return;
    Env& env = envOf(L);
    lua_State* main = env.L;
    lua_rawcheckstack(main, 4);
    int top = lua_gettop(main);
    pushArgs(main);
    const int n = lua_gettop(main) - top;
    const std::shared_ptr<SignalArgs> args = keepValues(main, n);

// by LeakD - leakd.fr
    std::vector<ConnectionRef> snapshot = connections;
    struct Leaving {
        Signal& signal;
        std::vector<const Connection*> gone;
        ~Leaving() {
            if (gone.empty())
                return;
            std::erase_if(signal.connections, [&](const ConnectionRef& c) {
                if (gone.empty() || gone.back() != c.get())
                    return false;
                gone.pop_back();
                return true;
            });
        }
    };
    std::optional<Leaving> leaving(std::in_place, *this);
    for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
        const ConnectionRef& c = *it;
        if (!c->connected || !c->enabled || c->foreign)
            continue;
        if (c->once) {
            c->connected = false;
            c->pending = true;
            leaving->gone.push_back(c.get());
        }
        if (c->funcRef || c->relay || !env.scheduler->deferWaiter(c, args))
            env.scheduler->deferSignal(c, args, weak_from_this());
    }
    leaving.reset();
    if (connections.size() < snapshot.size())
        services::touchListeners(L, *this, false);
}

void Signal::fireValues(lua_State* L, const std::vector<Variant>& values) {
    fire(L, [&](lua_State* s) {
        lua_rawcheckstack(s, int(values.size()) + 4);
        for (const Variant& v : values)
            dt::push(s, v);
        return int(values.size());
    });
}

namespace {
std::atomic<bool> descendantSignals{false};
}

// leakd.fr
bool descendantSignalsExist() {
    return descendantSignals.load(std::memory_order_relaxed);
}

SignalRef makeSignal(std::string name) {
    auto s = std::make_shared<Signal>();
    s->name = std::move(name);
    return s;
}

SignalRef instanceSignal(const InstanceRef& instance, std::string_view name) {
    auto it = instance->signals.find(name);
    if (it != instance->signals.end())
        return it->second;
    SignalRef s = makeSignal(std::string(name));
    if (name == "DescendantAdded" || name == "DescendantRemoving")
        descendantSignals.store(true, std::memory_order_relaxed);
    s->owner = instance;
    instance->signals.emplace(std::string(name), s);
    return s;
}

void pushSignalAs(lua_State* L, const SignalRef& signal, const char* alias) {
    pushSignal(L, signal);
    if (auto* box = static_cast<SignalBox*>(lua_touserdatatagged(L, -1, kTagSignal)))
        box->alias = alias;
}

void pushSignal(lua_State* L, const SignalRef& signal) {
    if (!signal) {
        lua_pushnil(L);
        return;
    }
    lua_rawcheckstack(L, 1);
    void* memory = lua_newuserdatataggedwithmetatable(L, sizeof(SignalBox), kTagSignal);
    new (memory) SignalBox{signal};
}

SignalRef toSignal(lua_State* L, int idx) {
    auto* box = static_cast<SignalBox*>(lua_touserdatatagged(L, idx, kTagSignal));
    return box ? box->ref : nullptr;
}

void pushConnection(lua_State* L, const ConnectionRef& connection) {
    pushCachedUserdata<ConnectionBox>(L, &kConnectionCacheKey, kTagConnection, connection);
}

// by Prostone
void pushConnectionAnew(lua_State* L, const ConnectionRef& connection) {
    lua_rawcheckstack(L, 1);
    new (lua_newuserdatataggedwithmetatable(L, sizeof(ConnectionBox), kTagConnection)) ConnectionBox{connection};
}

ConnectionRef toConnection(lua_State* L, int idx) {
    auto* box = static_cast<ConnectionBox*>(lua_touserdatatagged(L, idx, kTagConnection));
    return box ? box->ref : nullptr;
}

void disconnect(lua_State* L, const ConnectionRef& connection) {
    connection->connected = connection->orphaned = connection->pending = false;
    if (SignalRef s = connection->signal.lock(); s && std::erase(s->connections, connection))
        services::touchListeners(L, *s, false);
    releaseHandler(*connection);
}

void Connection::hold(lua_State* L, int functionIdx) {
    vm = envOf(L).vm;
    if (functionIdx)
        funcRef = lua_ref(L, functionIdx);
    lua_rawcheckstack(L, 1);
    lua_pushthread(L);
    threadRef = lua_ref(L, -1);
    lua_pop(L, 1);
}

void Connection::release() {
    if (vm && *vm) {
        lua_unref(*vm, funcRef);
        lua_unref(*vm, threadRef);
    }
    funcRef = threadRef = 0;
}

void releaseHandler(Connection& c) {
    if (!c.connected && !c.pending && !c.queued && !c.inspected)
        c.release();
}

void openSignals(lua_State* L) {
    makeMetatable(L, kTagSignal, "RBXScriptSignal", signalIndex, signalNewIndex, signalToString, signalEq);
    makeMetatable(L, kTagConnection, "RBXScriptConnection", connectionIndex, connectionNewIndex, connectionToString, connectionEq);
    lua_setuserdatadtor(L, kTagSignal, [](lua_State*, void* p) { static_cast<SignalBox*>(p)->~SignalBox(); });
    lua_setuserdatadtor(L, kTagConnection, [](lua_State*, void* p) { static_cast<ConnectionBox*>(p)->~ConnectionBox(); });
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kSignalMethodsKey);
    makeWeakCache(L, &kConnectionCacheKey);
}

// made by Prostone - leakd.fr
}
