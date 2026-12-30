// LeakD Env Logger - by Prostone - leakd.fr
#include "core/tags.h"
#include "datatypes/internal.h"
#include "engine/engine.h"
#include "engine/internal.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"
#include "engine/services/selector.h"
#include "engine/signal.h"

#include <algorithm>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rbx::services {
namespace {

constexpr const char* kType = "CollectionHandle";
constexpr size_t kMaxCollections = 1000;
constexpr size_t kMemberBytes = 160, kRelayBytes = 320;

struct Callback {
    enum class Kind { Added, Removed, Step, Event, Property, Attribute } kind;
    std::string member;
    SignalRef signal;
    ConnectionRef step;
    bool exists = true;
};

struct Membership {
    uint64_t ticket = 0;
    bool settled = false;
    std::vector<ConnectionRef> relays;
};

struct Collection {
    std::string query;
    std::vector<selector::Complex> selectors;
    std::weak_ptr<Instance> root;
    bool enabled = true, destroyed = false;
    bool moving = false;
    std::vector<InstanceRef> order;
    std::unordered_map<const Instance*, Membership> members;
    std::map<std::string, Callback> callbacks;
    uint64_t ticket = 0;
    size_t bytes = 0;

// Discord: prostone_hel - leakd.fr
    bool holds(const Instance* inst) const {
        auto it = members.find(inst);
        return it != members.end() && it->second.settled;
    }
};
using CollectionRef = std::shared_ptr<Collection>;

struct Collections {
    std::vector<CollectionRef> all;
    bool queued = false;
    bool watching = false;
};

std::atomic<bool> anyCollection{false};

Collections* collections(Env& env) {
    InstanceRef service = env.game ? env.game->findFirstChildOfClass("CollectionService") : nullptr;
    return service ? &stateOf<Collections>(service) : nullptr;
}

CollectionRef toCollection(lua_State* L, int idx) {
    auto* box = static_cast<CollectionRef*>(lua_touserdatatagged(L, idx, kTagCollection));
    return box ? *box : nullptr;
}

CollectionRef checkCollection(lua_State* L) {
    CollectionRef c = toCollection(L, 1);
    if (!c)
        luaL_typeerrorL(L, 1, kType);
    if (c->destroyed)
        raiseError(L, "Collection does not exist");
    return c;
}

void pushHandle(lua_State* L, const CollectionRef& c) {
    new (lua_newuserdatataggedwithmetatable(L, sizeof(CollectionRef), kTagCollection)) CollectionRef(c);
}

bool selected(lua_State* L, const Collection& c, const InstanceRef& inst, const InstanceRef& root) {
    return std::any_of(c.selectors.begin(), c.selectors.end(),
        [&](const selector::Complex& s) { return selector::matches(L, s, inst, root); });
}

InstanceRef liveRoot(const Collection& c) {
    InstanceRef root = c.root.lock();
    return root && !root->destroyed ? root : nullptr;
}

// by LeakD - leakd.fr
void pass(lua_State* L, const SignalRef& to, const InstanceRef& inst, const SignalArgs& args) {
    to->fire(L, [&](lua_State* co) {
        lua_rawcheckstack(co, args.count + 3);
        pushInstance(co, inst);
        lua_getref(co, args.ref);
        const int values = lua_gettop(co);
        for (int i = 1; i <= args.count; ++i)
            lua_rawgeti(co, values, i);
        lua_remove(co, values);
        return args.count + 1;
    });
}

ConnectionRef relay(const SignalRef& signal, std::function<void(lua_State*, const SignalArgs&)> work) {
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->relay = std::move(work);
    signal->connections.push_back(c);
    return c;
}

SignalRef followed(lua_State* L, const Callback& callback, const InstanceRef& inst) {
    if (callback.kind == Callback::Kind::Attribute)
        return instanceSignal(inst, "Attribute:" + callback.member);
    guiHeard(L, inst);
    const api::Member* member = inst->cls->findMember(callback.member);
    if (!member || !isScriptable(L, *inst, *member))
        return nullptr;
    const char* name = member->preferredName ? member->preferredName : member->name;
    if (callback.kind == Callback::Kind::Event)
        return member->kind == api::MemberKind::Event ? instanceSignal(inst, name) : nullptr;
    return member->kind == api::MemberKind::Property ? instanceSignal(inst, std::string("Changed:") + name) : nullptr;
}

void attach(lua_State* L, const CollectionRef& c, const Callback& callback, const InstanceRef& inst) {
    if (callback.kind < Callback::Kind::Event)
        return;
    Env& env = envOf(L);
    SignalRef signal = followed(L, callback, inst);
    if (!signal || env.memoryUsed + env.engineBytes + kRelayBytes > env.memoryLimit)
        return;
    env.engineBytes += kRelayBytes;
    c->members[inst.get()].relays.push_back(
        relay(signal, [collection = std::weak_ptr(c), member = std::weak_ptr(inst), to = callback.signal](
                          lua_State* L, const SignalArgs& args) {
            CollectionRef c = collection.lock();
            InstanceRef inst = member.lock(), root = c ? liveRoot(*c) : nullptr;
            if (root && inst && c->holds(inst.get()) && inst->isDescendantOf(root.get()) && selected(L, *c, inst, root))
                pass(L, to, inst, args);
        }));
}

// leakd.fr
void settle(lua_State* L, const CollectionRef& c, uint64_t ticket) {
    for (const InstanceRef& inst : std::vector<InstanceRef>(c->order)) {
        auto it = c->members.find(inst.get());
        if (it == c->members.end() || it->second.settled || it->second.ticket > ticket)
            continue;
        it->second.settled = true;
        for (const auto& [_, callback] : c->callbacks)
            attach(L, c, callback, inst);
    }
}

int settleLater(lua_State* L) {
    if (CollectionRef c = toCollection(L, lua_upvalueindex(1)))
        settle(L, c, uint64_t(lua_tonumber(L, lua_upvalueindex(2))));
    return 0;
}

void fireFor(lua_State* L, const CollectionRef& c, const char* callback, const std::vector<InstanceRef>& list) {
    auto it = c->callbacks.find(callback);
    if (it == c->callbacks.end())
        return;
    for (const InstanceRef& inst : list)
        it->second.signal->fireValues(L, {inst});
}

void join(lua_State* L, const CollectionRef& c, const std::vector<InstanceRef>& list) {
    Env& env = envOf(L);
    std::vector<InstanceRef> added;
    const uint64_t ticket = ++c->ticket;
    for (const InstanceRef& inst : list) {
        if (env.memoryUsed + env.engineBytes + kMemberBytes > env.memoryLimit)
            break;
        env.engineBytes += kMemberBytes;
        c->members[inst.get()].ticket = ticket;
        c->order.push_back(inst);
        added.push_back(inst);
    }
    if (added.empty())
        return;
    if (!c->callbacks.contains("OnAdded")) {
        settle(L, c, ticket);
        return;
    }
    fireFor(L, c, "OnAdded", added);
    pushHandle(env.L, c);
    lua_pushnumber(env.L, double(ticket));
    deferCall(env, settleLater, 2);
}

// by Prostone
void leave(lua_State* L, const CollectionRef& c, const std::vector<InstanceRef>& list) {
    if (list.empty())
        return;
    Env& env = envOf(L);
    size_t freed = 0;
    for (const InstanceRef& inst : list) {
        auto it = c->members.find(inst.get());
        for (const ConnectionRef& r : it->second.relays)
            disconnect(L, r);
        freed += kMemberBytes + it->second.relays.size() * kRelayBytes;
        c->members.erase(it);
    }
    env.engineBytes -= std::min(env.engineBytes, freed);
    std::erase_if(c->order, [&](const InstanceRef& inst) { return !c->members.contains(inst.get()); });
    fireFor(L, c, "OnRemoved", list);
}

void letGo(lua_State* L, const CollectionRef& c) {
    Env& env = envOf(L);
    for (auto& [_, callback] : c->callbacks)
        if (const ConnectionRef step = std::exchange(callback.step, {}))
            disconnect(L, step);
    env.engineBytes -= std::min(env.engineBytes, std::exchange(c->bytes, 0));
    if (Collections* state = collections(env))
        std::erase(state->all, c);
}

void refresh(lua_State* L, const CollectionRef& c) {
    std::unordered_set<const Instance*> wanted;
    std::vector<InstanceRef> added, gone;
    InstanceRef root = liveRoot(*c);
    if (root && c->enabled && !c->destroyed) {
        std::vector<InstanceRef> all;
        root->collectDescendants(all);
        for (const InstanceRef& inst : all) {
            if (envOf(L).expired())
                return;
            if (!selected(L, *c, inst, root))
                continue;
            wanted.insert(inst.get());
            if (!c->members.contains(inst.get()))
                added.push_back(inst);
        }
    }
    for (const InstanceRef& inst : c->order)
        if (!wanted.contains(inst.get()))
            gone.push_back(inst);
    leave(L, c, gone);
    join(L, c, added);
}

// made by Prostone - leakd.fr
int refreshAll(lua_State* L) {
    Collections* state = collections(envOf(L));
    if (!state)
        return 0;
    state->queued = false;
    for (const CollectionRef& c : std::vector<CollectionRef>(state->all)) {
        if (!c->destroyed)
            refresh(L, c);
        if (!liveRoot(*c))
            letGo(L, c);
    }
    return 0;
}

bool measuresDistance(const std::vector<selector::Complex>& list) {
    for (const selector::Complex& complex : list)
        for (const selector::Compound& part : complex.parts)
            for (const selector::Filter& f : part.filters)
                if (f.kind == selector::Filter::Kind::InRadius || measuresDistance(f.list))
                    return true;
    return false;
}

bool knownMember(std::string_view name, api::MemberKind kind) {
    for (const api::Class& cls : api::allClasses())
        for (const api::Member& m : cls.ownMembers())
            if (m.kind == kind && name == m.name)
                return true;
    return false;
}

void assign(lua_State* L, const CollectionRef& c, const std::string& name, Callback callback, int idx) {
    Env& env = envOf(L);
    log::Event e;
    e.kind = log::Kind::Set;
    e.seq = env.nextSeq++;
    e.receiver = log::capture(L, 1);
    e.member = name;
    e.target = std::string(kType) + "." + name;
    e.args.push_back(log::capture(L, idx));
    auto refuse = [&](const std::string& message) {
        e.failed = true;
        e.message = message;
        logEvent(L, std::move(e));
        raiseError(L, message);
    };
    if (!lua_isfunction(L, idx))
        refuse(std::string("Expected function, got ") + luaL_typename(L, idx));
    if (!callback.exists)
        refuse(callback.kind == Callback::Kind::Property ? name + " is not a valid property name" : name + " cannot be assigned to");
    if (c->callbacks.contains(name))
        refuse("Callback " + name + " already assigned");

// LeakD Env Logger
    callback.signal = makeSignal(e.target);
    auto handler = std::make_shared<Connection>();
    handler->signal = callback.signal;
    handler->id = e.callbackId = env.nextCallbackId++;
    handler->hold(L, idx);
    callback.signal->connections.push_back(handler);
    env.connectedSignals.push_back(callback.signal);
    if (!threadInfo(L).internal)
        logEvent(L, std::move(e));

    if (callback.kind == Callback::Kind::Step)
        callback.step = relay(instanceSignal(getService(env, "RunService"), callback.member),
            [collection = std::weak_ptr(c), to = callback.signal](lua_State* L, const SignalArgs& args) {
                CollectionRef c = collection.lock();
                if (!c)
                    return;
                for (const InstanceRef& inst : c->order)
                    if (c->holds(inst.get()))
                        pass(L, to, inst, args);
            });
    c->callbacks[name] = callback;
    std::vector<InstanceRef> present;
    for (const InstanceRef& inst : c->order)
        if (c->holds(inst.get()))
            present.push_back(inst);
    if (callback.kind == Callback::Kind::Added)
        fireFor(L, c, "OnAdded", present);
    for (const InstanceRef& inst : present)
        attach(L, c, callback, inst);
}

[[noreturn]] void notMember(lua_State* L, const std::string& key) {
    raiseError(L, key + " is not a valid member of " + kType);
}

void assignEvent(lua_State* L, const CollectionRef& c, const std::string& name, int idx) {
    const std::string event = name.starts_with("On") ? name.substr(2) : std::string();
    Callback callback{Callback::Kind::Event, event, nullptr, nullptr};
    if (event == "Added")
        callback.kind = Callback::Kind::Added;
    else if (event == "Removed")
        callback.kind = Callback::Kind::Removed;
    else if (event == "Heartbeat" || event == "PreRender" || event == "PreAnimation" || event == "PreSimulation" ||
             event == "PostSimulation")
        callback.kind = Callback::Kind::Step;
    else
        callback.exists = knownMember(event, api::MemberKind::Event);
    assign(L, c, name, callback, idx);
}

// by LeakD
template <bool Property>
int changedNewIndex(lua_State* L) {
    lua_settop(L, 3);
    const std::string member = checkString(L, 2);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_replace(L, 1);
    Callback callback{Property ? Callback::Kind::Property : Callback::Kind::Attribute, member, nullptr, nullptr};
    callback.exists = !Property || knownMember(member, api::MemberKind::Property);
    assign(L, checkCollection(L), (Property ? "OnPropertyChanged." : "OnAttributeChanged.") + member, callback, 3);
    return 0;
}

template <bool Property>
int changedIndex(lua_State* L) {
    notMember(L, (Property ? "OnPropertyChanged." : "OnAttributeChanged.") + checkString(L, 2));
}

template <bool Property>
void pushChanged(lua_State* L) {
    lua_newtable(L);
    lua_createtable(L, 0, 3);
    lua_pushvalue(L, 1);
    lua_pushcclosure(L, changedNewIndex<Property>, nullptr, 1);
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, changedIndex<Property>, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_setreadonly(L, -1, true);
    lua_setmetatable(L, -2);
}

int forEach(lua_State* L) {
    CollectionRef c = checkCollection(L);
    checkFunction(L, 2);
    for (const InstanceRef& inst : std::vector<InstanceRef>(c->order)) {
        if (!c->holds(inst.get()))
            continue;
        lua_pushvalue(L, 2);
        pushInstance(L, inst);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
            reportUncaughtError(envOf(L), L);
            lua_pop(L, 1);
            break;
        }
    }
    return 0;
}

// Discord: prostone_hel - leakd.fr
int getCount(lua_State* L) {
    CollectionRef c = checkCollection(L);
    lua_pushnumber(L, double(std::count_if(c->order.begin(), c->order.end(), [&](const InstanceRef& i) { return c->holds(i.get()); })));
    return 1;
}

int destroyCollection(lua_State* L) {
    CollectionRef c = checkCollection(L);
    leave(L, c, std::vector<InstanceRef>(c->order));
    c->destroyed = true;
    letGo(L, c);
    c->callbacks.clear();
    return 0;
}

const ApiDesc* method(std::string_view name) {
    if (name == "ForEach")
        return describeApi("CollectionHandle:ForEach", "ForEach", forEach, nullptr, true, nullptr);
    if (name == "GetCount")
        return describeApi("CollectionHandle:GetCount", "GetCount", getCount, nullptr, true, nullptr);
    if (name == "Destroy")
        return describeApi("CollectionHandle:Destroy", "Destroy", destroyCollection, nullptr, true, nullptr);
    return nullptr;
}

int handleIndex(lua_State* L) {
    CollectionRef c = checkCollection(L);
    const std::string key(dt::keyArg(L, 2));
    if (const ApiDesc* desc = method(key))
        pushApi(L, desc, 0);
    else if (key == "Enabled")
        lua_pushboolean(L, c->enabled);
    else if (key == "Query")
        lua_pushlstring(L, c->query.data(), c->query.size());
    else if (key == "Root")
        pushInstance(L, c->root.lock());
    else if (key == "OnPropertyChanged")
        pushChanged<true>(L);
    else if (key == "OnAttributeChanged")
        pushChanged<false>(L);
    else
        notMember(L, key);
    return 1;
}

// by LeakD - leakd.fr
int handleNewIndex(lua_State* L) {
    CollectionRef c = checkCollection(L);
    const std::string key(dt::keyArg(L, 2));
    if (key == "Enabled") {
        if (!lua_isboolean(L, 3))
            luaL_typeerrorL(L, 3, "boolean");
        c->enabled = lua_toboolean(L, 3);
        refresh(L, c);
    } else if (key == "Query" || key == "Root") {
        raiseError(L, "Collection." + key + " is read-only and cannot be written to");
    } else {
        assignEvent(L, c, key, 3);
    }
    return 0;
}

int handleNamecall(lua_State* L) {
    checkCollection(L);
    const char* name = lua_namecallatom(L, nullptr);
    if (const ApiDesc* desc = name ? method(name) : nullptr)
        return invokeApi(L, *desc);
    notMember(L, name ? name : "?");
}

int handleToString(lua_State* L) {
    lua_pushliteral(L, "Collection");
    return 1;
}

int handleEq(lua_State* L) {
    CollectionRef a = toCollection(L, 1);
    lua_pushboolean(L, a && a == toCollection(L, 2));
    return 1;
}

int createCollection(lua_State* L) {
    Env& env = envOf(L);
    Collections& state = stateOf<Collections>(self(L));
    auto c = std::make_shared<Collection>();
    c->query = checkString(L, 2);
    InstanceRef root = lua_isnoneornil(L, 3) ? getService(env, "Workspace") : checkObject(L, 3);
    c->root = root;
    std::string error;
    try {
        c->selectors = selector::parse(c->query, {});
    } catch (const selector::Error& e) {
        error = e.message;
    }
    if (error.empty() && c->selectors.empty())
        error = "Expected at least one combinator or a filter";
    if (!error.empty())
        raiseError(L, error);
    const size_t bytes = 2048 + 4 * c->query.size();
    if (state.all.size() >= kMaxCollections || !fitsMemory(L, env, bytes))
        raiseError(L, "not enough memory");
    env.engineBytes += bytes;
    c->bytes = bytes;
    c->moving = measuresDistance(c->selectors);

// leakd.fr
    pushHandle(L, c);
    state.all.push_back(c);
    anyCollection.store(true, std::memory_order_relaxed);
    refresh(L, c);
    if (c->moving && !state.watching) {
        state.watching = true;
        env.scheduler->addFrameHook([](lua_State* L) {
            Collections* state = collections(envOf(L));
            state->watching = std::any_of(state->all.begin(), state->all.end(), [](const CollectionRef& c) { return c->moving; });
            if (state->watching)
                collectionsTouched(L);
            return state->watching;
        });
    }
    return 1;
}

template <class Keep>
int pushHandles(lua_State* L, Keep keep) {
    lua_newtable(L);
    int n = 0;
    for (const CollectionRef& c : stateOf<Collections>(self(L)).all)
        if (keep(*c)) {
            pushHandle(L, c);
            lua_rawseti(L, -2, ++n);
        }
    return 1;
}

int getCollections(lua_State* L) {
    InstanceRef inst = checkObject(L, 2);
    return pushHandles(L, [&](const Collection& c) { return c.holds(inst.get()); });
}

int getAllCollections(lua_State* L) {
    return pushHandles(L, [](const Collection&) { return true; });
}

}

void collectionsTouched(lua_State* L) {
    if (!anyCollection.load(std::memory_order_relaxed))
        return;
    Env& env = envOf(L);
    Collections* state = collections(env);
    if (!state || state->all.empty() || state->queued)
        return;
    state->queued = true;
    deferCall(env, refreshAll, 0);
}

// by Prostone
void openCollections(Env& env) {
    lua_State* L = env.L;
    lua_newtable(L);
    for (const auto& [event, fn] : {std::pair<const char*, lua_CFunction>{"__index", handleIndex}, {"__newindex", handleNewIndex},
             {"__namecall", handleNamecall}, {"__tostring", handleToString}, {"__eq", handleEq}}) {
        lua_pushcfunction(L, fn, nullptr);
        lua_setfield(L, -2, event);
    }
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_pushstring(L, kType);
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, kTagCollection);
    lua_setuserdatadtor(L, kTagCollection, [](lua_State*, void* p) { static_cast<CollectionRef*>(p)->~CollectionRef(); });

    registerMethod("CollectionService", "CreateCollection", createCollection);
    registerMethod("CollectionService", "GetCollections", getCollections);
    registerMethod("CollectionService", "GetAllCollections", getAllCollections);
}

}
