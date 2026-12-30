// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include "engine/signal.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
void warnLogService(lua_State* L, const std::string& message);
namespace {

struct RenderStep {
    std::string name;
    ConnectionRef connection;
};
struct RunData {
    std::vector<RenderStep> steps;
    bool throttled = false;
};

void place(Signal& signal, const ConnectionRef& c, double priority) {
    c->priority = priority;
    std::erase(signal.connections, c);
    auto position = std::partition_point(signal.connections.begin(), signal.connections.end(),
        [&](const ConnectionRef& other) { return other->priority > priority; });
    signal.connections.insert(position, c);
}

int yes(lua_State* L) {
    lua_pushboolean(L, true);
    return 1;
}
int no(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}

ConnectionRef bindStep(lua_State* L, const InstanceRef& service, const std::string& name, double priority, int functionIdx) {
    SignalRef signal = instanceSignal(service, "BoundRenderStep");
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->hold(L, functionIdx);
    place(*signal, c, priority);
    stateOf<RunData>(service).steps.push_back({name, c});
    return c;
}

// by LeakD
int bindToRenderStep(lua_State* L) {
    InstanceRef service = self(L);
    std::string name = checkString(L, 2);
    double priority = checkNumber(L, 3, "int");
    checkFunction(L, 4);
    Env& env = envOf(L);
    ConnectionRef c = bindStep(L, service, name, priority, 4);
    c->id = env.nextCallbackId++;

    log::Event e;
    e.kind = log::Kind::Connect;
    e.seq = env.nextSeq++;
    e.callbackId = c->id;
    e.receiver = log::capture(L, 1);
    e.member = "BindToRenderStep";
    e.target = e.receiver.text + ":BindToRenderStep";
    for (int i = 2; i <= 4; ++i)
        e.args.push_back(log::capture(L, i));
    logEvent(L, std::move(e));
    return 0;
}

int unbindFromRenderStep(lua_State* L) {
    InstanceRef service = self(L);
    std::string name = checkString(L, 2);
    RunData& data = stateOf<RunData>(service);
    std::vector<RenderStep>& steps = data.steps;
    int removed = 0;
    for (auto it = steps.begin(); it != steps.end();) {
        if (it->name == name) {
            disconnect(L, it->connection);
            it = steps.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    if (removed > 1)
        warnLogService(L, "RunService:UnbindFromRenderStep removed different functions with same reference name " + name + " " +
                              std::to_string(removed) + " times.");
    return 0;
}

int getThrottled(lua_State* L) {
    lua_pushboolean(L, stateOf<RunData>(self(L)).throttled);
    return 1;
}
int setThrottled(lua_State* L) {
    stateOf<RunData>(self(L)).throttled = optBool(L, 2);
    return 0;
}
int drawWorld(lua_State* L) {
    optBool(L, 2);
    return 0;
}

// Discord: prostone_hel - leakd.fr
template <const char* const* Step>
int bindToStep(lua_State* L) {
    checkFunction(L, 2);
    std::string_view frequency = lua_isnoneornil(L, 3) ? "Hz60" : checkEnum(L, 3, "StepFrequency")->name;
    double priority = optNumber(L, 4, 2000, "int");
    SignalRef signal = instanceSignal(self(L), std::string(*Step) + std::string(frequency));
    place(*signal, connectFunction(L, signal, 2), priority);
    return 1;
}
constexpr const char* kSimulation = "BoundSimulation";
constexpr const char* kAnimation = "BoundAnimation";

}

void bindGameStep(lua_State* L, const InstanceRef& runService, const std::string& name, double priority) {
    bindStep(L, runService, name, priority, lua_gettop(L))->foreign = true;
}

void pushRenderSteps(lua_State* L, const InstanceRef& runService) {
    const std::vector<RenderStep>& steps = stateOf<RunData>(runService).steps;
    const std::vector<ConnectionRef> last = instanceSignal(runService, "BoundRenderStep")->connections;
    lua_rawcheckstack(L, 4);
    lua_createtable(L, int(last.size()), 0);
    int n = 0;
    for (auto c = last.rbegin(); c != last.rend(); ++c) {
        const auto step = std::find_if(steps.begin(), steps.end(), [&](const RenderStep& s) { return s.connection == *c; });
        if (step == steps.end())
            continue;
        lua_createtable(L, 0, 4);
        lua_getref(L, (*c)->funcRef);
        lua_setfield(L, -2, "Function");
        lua_pushlstring(L, step->name.data(), step->name.size());
        lua_setfield(L, -2, "Name");
        lua_pushnumber(L, (*c)->priority);
        lua_setfield(L, -2, "Priority");
        lua_getref(L, (*c)->threadRef);
        lua_setfield(L, -2, "Thread");
        lua_rawseti(L, -2, ++n);
    }
}

namespace {

constexpr size_t kMostDebris = 1000;
struct DebrisData {
    std::map<int, InstanceRef> items;
    int last = 0;
};

// by LeakD - leakd.fr
void expire(lua_State* L, const InstanceRef& item) {
    if (!item->parentLocked)
        destroy(L, item);
}

int itemExpires(lua_State* L) {
    DebrisData& data = stateOf<DebrisData>(getService(envOf(L), "Debris"));
    if (auto node = data.items.extract(lua_tointeger(L, lua_upvalueindex(1))))
        expire(L, node.mapped());
    return 0;
}

int addItem(lua_State* L) {
    const InstanceRef item = checkObject(L, 2);
    double lifetime = optNumber(L, 3, 10, "double");
    Env& env = envOf(L);
    DebrisData& data = stateOf<DebrisData>(self(L));
    data.items.emplace(++data.last, item);
    lua_pushinteger(env.L, data.last);
    delayCall(env, lifetime, itemExpires, 1);
    while (data.items.size() > kMostDebris)
        expire(L, data.items.extract(data.items.begin()).mapped());
    return 0;
}

double counter(lua_State* L, double base, double speed) {
    double t = envOf(L).scheduler->time();
    return base * (1 + 0.08 * std::sin(t * speed + base));
}

int getTotalMemoryUsageMb(lua_State* L) {
    lua_pushnumber(L, counter(L, 1180, 0.21));
    return 1;
}

int getMemoryUsageMbForTag(lua_State* L) {
    const api::EnumItem* tag = checkEnum(L, 2, "DeveloperMemoryTag");
    static constexpr std::string_view none[] = {"GraphicsParticles", "GraphicsTerrain", "StreamingSounds", "TerrainVoxels", "Navigation", "GeometryCSG"};
    const bool empty = std::find(std::begin(none), std::end(none), std::string_view(tag->name)) != std::end(none);
    lua_pushnumber(L, empty ? 0 : counter(L, 4 + tag->value * 3.7, 0.4));
    return 1;
}

double statOf(lua_State* L) {
    struct Item {
        std::string_view in, name;
        double base, speed;
    };
    static constexpr Item items[] = {{"ServerStatsItem", "Data Ping", 47.5, 1.3}, {"ServerStatsItem", "Network Ping", 47.5, 1.3},
        {"PerformanceStats", "Ping", 47.5, 1.3}, {"PerformanceStats", "Memory", 1180, 0.21}, {"PerformanceStats", "CPU", 2.1, 4},
        {"PerformanceStats", "GPU", 3.4, 3}, {"PerformanceStats", "NetworkReceived", 0.62, 2.1},
        {"PerformanceStats", "NetworkSent", 0.48, 1.7}, {"Memory", "CoreMemory", 790, 0}, {"Memory", "PlaceMemory", 250, 0},
        {"Memory", "UntrackedMemory", 140, 0}, {"Memory", "CoreScriptMemory", 95, 0}, {"Memory", "PlaceScriptMemory", 30, 0},
        {"Workspace", "FPS", 60, 0}, {"Workspace", "Heartbeat", 60, 0}, {"Workspace", "Environment Speed %", 100, 0},
        {"World", "Primitives", 21, 0}, {"FrameRateManager", "AverageFPS", 60, 0}};
    const InstanceRef item = self(L), holder = item->parent.lock();
    for (const Item& known : items)
        if (holder && holder->name == known.in && item->name == known.name)
            return known.speed ? counter(L, known.base, known.speed) : known.base;
    return 0;
}

// leakd.fr
int statValue(lua_State* L) {
    lua_pushnumber(L, statOf(L));
    return 1;
}

int statValueString(lua_State* L) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.4f", statOf(L));
    lua_pushstring(L, buffer);
    return 1;
}

void registerStats() {
    registerProperty(
        "Stats", "InstanceCount",
        [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, double(62600 + envOf(L).instanceCount)); }, nullptr);
#define RBX_COUNTER(name, base, speed) \
    registerProperty("Stats", name, [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, counter(L, base, speed)); }, nullptr)
    RBX_COUNTER("DataReceiveKbps", 0.62, 2.1);
    RBX_COUNTER("DataSendKbps", 0.48, 1.7);
    RBX_COUNTER("PhysicsReceiveKbps", 0.0, 1.0);
    RBX_COUNTER("PhysicsSendKbps", 0.0, 1.0);
    RBX_COUNTER("FrameTime", 0.01667, 5.0);
    RBX_COUNTER("HeartbeatTime", 0.00018, 3.0);
    RBX_COUNTER("HeartbeatTimeMs", 0.18, 3.0);
    RBX_COUNTER("PhysicsStepTime", 0.00009, 2.0);
    RBX_COUNTER("PhysicsStepTimeMs", 0.09, 2.0);
    RBX_COUNTER("RenderCPUFrameTime", 0.0021, 4.0);
    RBX_COUNTER("RenderGPUFrameTime", 0.0034, 3.0);
#undef RBX_COUNTER
#define RBX_DRAWN(name, count) \
    registerProperty("Stats", name, [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, count); }, nullptr)
    RBX_DRAWN("SceneDrawcallCount", 34);
    RBX_DRAWN("SceneTriangleCount", 11286);
    RBX_DRAWN("ShadowsDrawcallCount", 17);
    RBX_DRAWN("ShadowsTriangleCount", 9870);
    RBX_DRAWN("UI2DDrawcallCount", 41);
    RBX_DRAWN("UI2DTriangleCount", 1964);
#undef RBX_DRAWN
    registerProperty("Stats", "PrimitivesCount", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, 21); }, nullptr);
    registerProperty("Stats", "MovingPrimitivesCount", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, 18); }, nullptr);
    registerProperty("Stats", "ContactsCount", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, 0); }, nullptr);
}

int physicsServerOnly(lua_State* L) {
    raiseError(L, "This API can only be used on the server!");
}

// by Prostone
int groupsAreCollidable(lua_State* L) {
    checkString(L, 2);
    checkString(L, 3);
    lua_pushboolean(L, true);
    return 1;
}

int isGroupRegistered(lua_State* L) {
    lua_pushboolean(L, checkString(L, 2) == "Default");
    return 1;
}

int pushGroups(lua_State* L, bool withId) {
    lua_createtable(L, 1, 0);
    lua_createtable(L, 0, 3);
    if (withId) {
        lua_pushnumber(L, 0);
        lua_setfield(L, -2, "id");
    }
    lua_pushnumber(L, -1);
    lua_setfield(L, -2, "mask");
    lua_pushliteral(L, "Default");
    lua_setfield(L, -2, "name");
    lua_rawseti(L, -2, 1);
    return 1;
}
int getRegisteredCollisionGroups(lua_State* L) { return pushGroups(L, false); }
int getCollisionGroups(lua_State* L) { return pushGroups(L, true); }

int getCollisionGroupId(lua_State* L) {
    if (checkString(L, 2) != "Default")
        raiseError(L, "Collision group not found.");
    lua_pushnumber(L, 0);
    return 1;
}

int getCollisionGroupName(lua_State* L) {
    if (checkNumber(L, 2, "int") != 0)
        raiseError(L, "Collision group not found.");
    lua_pushliteral(L, "Default");
    return 1;
}

int setPartCollisionGroup(lua_State* L) {
    InstanceRef part = checkClass(L, 2, "BasePart");
    setProperty(L, part, "CollisionGroup", checkString(L, 3).substr(0, 100));
    return 0;
}

// made by Prostone - leakd.fr
int collisionGroupContainsPart(lua_State* L) {
    std::string group = checkString(L, 2);
    InstanceRef part = checkClass(L, 3, "BasePart");
    Variant held = getProperty(*part, "CollisionGroup");
    const std::string* name = std::get_if<std::string>(&held);
    lua_pushboolean(L, name ? *name == group : group == "Default");
    return 1;
}

int getMaxCollisionGroups(lua_State* L) {
    lua_pushnumber(L, 32);
    return 1;
}

struct Groups {
    struct Group {
        std::string name;
        int32_t mask = -1;
    };
    std::vector<Group> all = std::vector<Group>(1, Group{"Default"});

    int find(const std::string& name) const {
        for (size_t i = 0; i < all.size(); ++i)
            if (!name.empty() && all[i].name == name)
                return int(i);
        return -1;
    }
};

Groups& ownGroups(lua_State* L) {
    InstanceRef world = self(L);
    if (world->isA("Workspace"))
        physicsServerOnly(L);
    return stateOf<Groups>(world);
}

std::string checkGroup(lua_State* L, int idx) {
    std::string name = checkString(L, idx);
    if (name == "Default")
        raiseError(L, "Can not use/change the Default collision group.");
    if (name.empty())
        raiseError(L, "Collision group requires a valid name.");
    return name;
}

// LeakD Env Logger
int registerGroup(lua_State* L) {
    Groups& groups = ownGroups(L);
    const std::string name = checkGroup(L, 2);
    if (groups.find(name) >= 0)
        return 0;
    auto place = std::find_if(groups.all.begin(), groups.all.end(), [](const Groups::Group& g) { return g.name.empty(); });
    if (place != groups.all.end())
        *place = {name};
    else if (groups.all.size() < 32)
        groups.all.push_back({name});
    return 0;
}

int unregisterGroup(lua_State* L) {
    Groups& groups = ownGroups(L);
    const int at = groups.find(checkGroup(L, 2));
    if (at < 0)
        return 0;
    groups.all[size_t(at)] = {};
    for (Groups::Group& other : groups.all)
        other.mask |= int32_t(1u << at);
    return 0;
}

int renameGroup(lua_State* L) {
    Groups& groups = ownGroups(L);
    const std::string from = checkGroup(L, 2), to = checkGroup(L, 3);
    if (const int at = groups.find(from); at >= 0 && groups.find(to) < 0)
        groups.all[size_t(at)].name = to;
    return 0;
}

int setGroupsCollidable(lua_State* L) {
    Groups& groups = ownGroups(L);
    const int a = groups.find(checkString(L, 2)), b = groups.find(checkString(L, 3));
    if (a < 0 || b < 0)
        raiseError(L, "Both collision groups must be registered.");
    for (const auto& [one, other] : {std::pair{a, b}, std::pair{b, a}}) {
        int32_t& mask = groups.all[size_t(one)].mask;
        mask = lua_toboolean(L, 4) ? mask | int32_t(1u << other) : mask & ~int32_t(1u << other);
    }
    return 0;
}

int worldGroupsCollide(lua_State* L) {
    if (self(L)->isA("Workspace"))
        return groupsAreCollidable(L);
    const Groups& groups = stateOf<Groups>(self(L));
    const int a = groups.find(checkString(L, 2)), b = groups.find(checkString(L, 3));
    lua_pushboolean(L, a < 0 || b < 0 || (groups.all[size_t(a)].mask >> b & 1));
    return 1;
}

// by LeakD
int worldGroupRegistered(lua_State* L) {
    if (self(L)->isA("Workspace"))
        return isGroupRegistered(L);
    lua_pushboolean(L, stateOf<Groups>(self(L)).find(checkString(L, 2)) >= 0);
    return 1;
}

int worldGroups(lua_State* L) {
    if (self(L)->isA("Workspace"))
        return getRegisteredCollisionGroups(L);
    lua_newtable(L);
    int count = 0;
    for (const Groups::Group& group : stateOf<Groups>(self(L)).all) {
        if (group.name.empty())
            continue;
        lua_createtable(L, 0, 2);
        lua_pushnumber(L, group.mask);
        lua_setfield(L, -2, "mask");
        lua_pushlstring(L, group.name.data(), group.name.size());
        lua_setfield(L, -2, "name");
        lua_rawseti(L, -2, ++count);
    }
    return 1;
}

}

void scriptError(lua_State* L, const std::string& message, const std::string& trace, const InstanceRef& script) {
    logMessage(L, message, 3);
    if (InstanceRef context = getService(envOf(L), "ScriptContext"))
        fire(L, context, "Error", {message, trace, script});
}

void openRuntime(Env&) {
    registerMethod("RunService", "IsClient", yes);
    registerMethod("RunService", "IsRunning", yes);
    registerMethod("RunService", "IsServer", no);
    registerMethod("RunService", "IsStudio", no);
    registerMethod("RunService", "IsRunMode", no);
    registerMethod("RunService", "IsEdit", no);
    registerMethod("RunService", "IsResimulating", no);
    registerMethod("RunService", "BindToRenderStep", bindToRenderStep);
    registerMethod("RunService", "UnbindFromRenderStep", unbindFromRenderStep);
    registerMethod("RunService", "BindToSimulation", bindToStep<&kSimulation>);
    registerMethod("RunService", "BindToSimulationParallel", bindToStep<&kSimulation>);
    registerMethod("RunService", "BindToAnimation", bindToStep<&kAnimation>);
    registerMethod("RunService", "BindToAnimationParallel", bindToStep<&kAnimation>);

// Discord: prostone_hel - leakd.fr
    registerMethod("RunService", "Set3dRenderingEnabled", drawWorld);
    registerMethod("RenderSettings", "GetMaxQualityLevel", [](lua_State* L) {
        lua_pushnumber(L, 21);
        return 1;
    });
    registerMethod("RunService", "getThrottleFramerateEnabled", getThrottled);
    registerMethod("RunService", "setThrottleFramerateEnabled", setThrottled);

    registerMethod("Debris", "AddItem", addItem);
    registerMethod("Debris", "addItem", addItem);

    for (const char* method : {"RegisterCollisionGroup", "UnregisterCollisionGroup", "CollisionGroupSetCollidable",
             "RenameCollisionGroup", "CreateCollisionGroup", "RemoveCollisionGroup"})
        registerMethod("PhysicsService", method, physicsServerOnly);
    registerMethod("PhysicsService", "CollisionGroupsAreCollidable", groupsAreCollidable);
    registerMethod("PhysicsService", "IsCollisionGroupRegistered", isGroupRegistered);
    registerMethod("PhysicsService", "GetRegisteredCollisionGroups", getRegisteredCollisionGroups);
    registerMethod("PhysicsService", "GetCollisionGroups", getCollisionGroups);
    registerMethod("PhysicsService", "GetCollisionGroupId", getCollisionGroupId);
    registerMethod("PhysicsService", "GetCollisionGroupName", getCollisionGroupName);
    registerMethod("PhysicsService", "SetPartCollisionGroup", setPartCollisionGroup);
    registerMethod("PhysicsService", "CollisionGroupContainsPart", collisionGroupContainsPart);
    registerMethod("PhysicsService", "GetMaxCollisionGroups", getMaxCollisionGroups);
    registerMethod("WorldRoot", "RegisterCollisionGroup", registerGroup);
    registerMethod("WorldRoot", "UnregisterCollisionGroup", unregisterGroup);
    registerMethod("WorldRoot", "RenameCollisionGroup", renameGroup);
    registerMethod("WorldRoot", "CollisionGroupSetCollidable", setGroupsCollidable);
    registerMethod("WorldRoot", "CollisionGroupsAreCollidable", worldGroupsCollide);
    registerMethod("WorldRoot", "IsCollisionGroupRegistered", worldGroupRegistered);
    registerMethod("WorldRoot", "GetRegisteredCollisionGroups", worldGroups);
    registerMethod("WorldRoot", "GetMaxCollisionGroups", getMaxCollisionGroups);

    registerStats();
    registerMethod("Stats", "GetTotalMemoryUsageMb", getTotalMemoryUsageMb);
    registerMethod("Stats", "GetMemoryUsageMbForTag", getMemoryUsageMbForTag);
    registerMethod("StatsItem", "GetValue", statValue);
    registerMethod("StatsItem", "GetValueString", statValueString);
}

}
