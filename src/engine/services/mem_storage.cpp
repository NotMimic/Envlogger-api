// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/scheduler.h"
#include "engine/services/common.h"
#include "engine/services/memory_charge.h"

#include <map>

namespace rbx::services {
namespace {

struct Store {
    std::map<std::string, std::string> items;
    std::map<std::string, SignalRef> told;
    MemoryCharge charge;
};

struct Binding {
    ConnectionRef connection;
};

struct Bus {
    std::map<std::string, SignalRef> heard;
};
constexpr size_t kMaxIds = 10'000;

std::string optionalText(lua_State* L, int idx) { return lua_isnoneornil(L, idx) ? std::string() : checkString(L, idx); }

int getItem(lua_State* L) {
    const std::string key = checkString(L, 2), other = optionalText(L, 3);
    const Store& store = stateOf<Store>(self(L));
    auto it = store.items.find(key);
    const std::string& shown = it == store.items.end() ? other : it->second;
    lua_pushlstring(L, shown.data(), shown.size());
    return 1;
}

int hasItem(lua_State* L) {
    lua_pushboolean(L, stateOf<Store>(self(L)).items.count(checkString(L, 2)) > 0);
    return 1;
}

void charge(lua_State* L, Store& store, size_t more) {
    size_t bytes = more;
    for (const auto& [key, value] : store.items)
        bytes += key.size() + value.size() + 128;
    store.charge.set(L, bytes);
}

// leakd.fr
void tell(lua_State* L, Store& store, const std::string& key, const std::string& value) {
    if (auto it = store.told.find(key); it != store.told.end())
        it->second->fireValues(L, {value});
}

int setItem(lua_State* L) {
    const std::string key = checkString(L, 2), value = optionalText(L, 3);
    Store& store = stateOf<Store>(self(L));
    charge(L, store, key.size() + value.size() + 128);
    store.items[key] = value;
    charge(L, store, 0);
    tell(L, store, key, value);
    return 0;
}

int removeItem(lua_State* L) {
    const std::string key = checkString(L, 2);
    Store& store = stateOf<Store>(self(L));
    lua_pushboolean(L, store.items.erase(key) > 0);
    charge(L, store, 0);
    return 1;
}

int fireItem(lua_State* L) {
    const std::string key = checkString(L, 2), value = optionalText(L, 3);
    tell(L, stateOf<Store>(self(L)), key, value);
    return 0;
}

int callItem(lua_State* L) {
    checkString(L, 2);
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    lua_pushnil(L);
    return 1;
}

ConnectionRef bindFunction(lua_State* L, SignalRef& signal, const std::string& key, int idx, const char* cls) {
    Env& env = envOf(L);
    const InstanceRef service = self(L);
    const int given = lua_gettop(L);
    if (!signal) {
        signal = makeSignal(key);
        signal->owner = service;
    }
    if (signal->connections.size() >= 10'000)
        raiseError(L, "not enough memory");
    auto connection = std::make_shared<Connection>();
    connection->signal = signal;
    connection->id = env.nextCallbackId++;
    connection->hold(L, idx);
    signal->connections.push_back(connection);
    env.connectedSignals.push_back(signal);
    const InstanceRef made = make(env, service, cls);
    stateOf<Binding>(made).connection = connection;
    pushInstance(L, made);
    logConnection(L, connection->id, given);
    return connection;
}

// by Prostone
int bind(lua_State* L) {
    const std::string key = checkString(L, 2);
    checkFunction(L, 3);
    bindFunction(L, stateOf<Store>(self(L)).told[key], key, 3, "MemStorageConnection");
    return 1;
}

int bindAndFire(lua_State* L) {
    const std::string key = checkString(L, 2);
    checkFunction(L, 3);
    const ConnectionRef connection = bindFunction(L, stateOf<Store>(self(L)).told[key], key, 3, "MemStorageConnection");
    const Store& store = stateOf<Store>(self(L));
    auto it = store.items.find(key);
    if (it == store.items.end())
        return 1;
    lua_State* co = lua_newthread(L);
    lua_pushvalue(L, 3);
    lua_xmove(L, co, 1);
    lua_pushlstring(co, it->second.data(), it->second.size());
    connection->ran = true;
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = connection->id;
    enter.args.push_back(log::capture(co, -1));
    logEvent(co, std::move(enter));
    envOf(L).scheduler->resume(co, L, 1);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = connection->id;
    logEvent(co, std::move(leave));
    lua_pop(L, 1);
    return 1;
}

int disconnectBinding(lua_State* L) {
    const InstanceRef held = self(L);
    if (const ConnectionRef connection = std::move(stateOf<Binding>(held).connection))
        disconnect(L, connection);
    if (held->parent.lock())
        setParent(L, held, nullptr);
    return 0;
}

std::string messageId(lua_State* L, const char* end) { return checkString(L, 2) + "." + checkString(L, 3) + end; }

// made by Prostone - leakd.fr
template <int End>
int getMessageId(lua_State* L) {
    static constexpr const char* ends[] = {"", "Request", "Response"};
    const std::string id = messageId(L, ends[End]);
    lua_pushlstring(L, id.data(), id.size());
    return 1;
}

SignalRef& listeners(lua_State* L, const std::string& id) {
    Bus& bus = stateOf<Bus>(self(L));
    if (!bus.heard.count(id) && bus.heard.size() >= kMaxIds)
        raiseError(L, "not enough memory");
    return bus.heard[id];
}

void fireValue(lua_State* L, const SignalRef& signal, int idx) {
    signal->fire(L, [&](lua_State* s) {
        lua_pushvalue(L, idx);
        if (s != L)
            lua_xmove(L, s, 1);
        return 1;
    });
}

int publish(lua_State* L, const std::string& id, int value) {
    const SignalRef signal = listeners(L, id);
    pushCopy(L, value);
    const int copy = lua_gettop(L);
    keepValue(L, self(L), "last " + id, copy);
    if (signal)
        fireValue(L, signal, copy);
    return 0;
}

int publishMessage(lua_State* L) { return publish(L, checkString(L, 2), 3); }
int publishRequest(lua_State* L) { return publish(L, messageId(L, "Request"), 4); }
int publishResponse(lua_State* L) { return publish(L, messageId(L, "Response"), 4); }

int lastMessage(lua_State* L) {
    const std::string key = "last " + checkString(L, 2);
    pushCallback(L, *self(L), key.c_str());
    return 1;
}

int subscribe(lua_State* L, const std::string& id, int idx) {
    checkFunction(L, idx);
    const bool once = optBool(L, idx + 1), sticky = optBool(L, idx + 2);
    SignalRef& signal = listeners(L, id);
    const ConnectionRef connection = bindFunction(L, signal, id, idx, "MessageBusConnection");
    connection->once = once;
    if (!sticky)
        return 1;
    const std::string key = "last " + id;
    if (pushCallback(L, *self(L), key.c_str())) {
        struct Alone {
            Signal& signal;
            ConnectionRef one;
            std::vector<ConnectionRef> all = signal.connections;
            Alone(Signal& s, ConnectionRef c) : signal(s), one(std::move(c)) { signal.connections = {one}; }
            ~Alone() {
                if (signal.connections.empty())
                    all.pop_back();
                signal.connections = std::move(all);
            }
        } alone(*signal, connection);
        fireValue(L, signal, lua_gettop(L));
    }
    lua_pop(L, 1);
    return 1;
}

// LeakD Env Logger
int subscribeMessage(lua_State* L) { return subscribe(L, checkString(L, 2), 3); }
int subscribeRequest(lua_State* L) { return subscribe(L, messageId(L, "Request"), 4); }
int subscribeResponse(lua_State* L) { return subscribe(L, messageId(L, "Response"), 4); }

int clearItems(lua_State* L) {
    Store& store = stateOf<Store>(self(L));
    store.items.clear();
    charge(L, store, 0);
    return 0;
}

int dropItem(lua_State* L) {
    removeItem(L);
    return 0;
}

int readItem(lua_State* L) {
    lua_settop(L, 2);
    return getItem(L);
}

}

void openMemStorage() {
    registerMethod("MemStorageService", "GetItem", getItem);
    registerMethod("MemStorageService", "SetItem", setItem);
    registerMethod("MemStorageService", "HasItem", hasItem);
    registerMethod("MemStorageService", "RemoveItem", removeItem);
    registerMethod("MemStorageService", "Bind", bind);
    registerMethod("MemStorageService", "BindAndFire", bindAndFire);
    registerMethod("MemStorageService", "Fire", fireItem);
    registerMethod("MemStorageService", "Call", callItem);
    registerMethod("MemStorageConnection", "Disconnect", disconnectBinding);

    registerMethod("MessageBusService", "GetMessageId", getMessageId<0>);
    registerMethod("MessageBusService", "GetProtocolMethodRequestMessageId", getMessageId<1>);
    registerMethod("MessageBusService", "GetProtocolMethodResponseMessageId", getMessageId<2>);
    registerMethod("MessageBusService", "Publish", publishMessage);
    registerMethod("MessageBusService", "PublishProtocolMethodRequest", publishRequest);
    registerMethod("MessageBusService", "PublishProtocolMethodResponse", publishResponse);
    registerMethod("MessageBusService", "GetLast", lastMessage);
    registerMethod("MessageBusService", "Subscribe", subscribeMessage);
    registerMethod("MessageBusService", "SubscribeToProtocolMethodRequest", subscribeRequest);
    registerMethod("MessageBusService", "SubscribeToProtocolMethodResponse", subscribeResponse);
    registerMethod("MessageBusConnection", "Disconnect", disconnectBinding);

// by LeakD
    registerMethod("ClientStorageService", "GetItem", readItem);
    registerMethod("ClientStorageService", "SetItem", setItem);
    registerMethod("ClientStorageService", "RemoveItem", dropItem);
    registerMethod("ClientStorageService", "Clear", clearItems);
}

}
