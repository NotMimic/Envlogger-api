// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"

#include <map>
#include <string>
#include <vector>

namespace rbx::exec::instances {
namespace {

constexpr int kMaxDepth = 1000;
constexpr int kMaxEntries = 100000;

struct ActorVm {
    InstanceRef actor;
    int genvRef = 0;
    int threadRef = 0;
};

struct Actors {
    std::vector<ActorVm> vms;
    std::map<double, InstanceRef> channels;
    int nextChannel = 1;
    int injectedRef = 0;
};

int actorGetgenv(lua_State* L) {
    lua_pushvalue(L, apiUpvalue(1));
    return 1;
}

void useEnvironment(lua_State* co) {
    lua_newtable(co);
    lua_newtable(co);
    lua_pushvalue(co, -3);
    lua_setfield(co, -2, "__index");
    lua_setreadonly(co, -1, true);
    lua_setmetatable(co, -2);
    lua_replace(co, LUA_GLOBALSINDEX);
    lua_pop(co, 1);
}

// made by Prostone - leakd.fr
const ActorVm& vmOf(lua_State* L, const InstanceRef& actor) {
    Actors& actors = moduleState<Actors>(L);
    for (const ActorVm& vm : actors.vms)
        if (vm.actor == actor)
            return vm;
    lua_rawcheckstack(L, 6);
    lua_getref(L, actors.injectedRef);
    lua_clonetable(L, -1);
    lua_remove(L, -2);
    for (const char* name : {"_G", "shared", "script"}) {
        lua_newtable(L);
        lua_rawsetfield(L, -2, name);
    }
    lua_pushvalue(L, -1);
    pushApiClosure(L, "getgenv", "getgenv", actorGetgenv, 1);
    lua_rawsetfield(L, -2, "getgenv");
    lua_newtable(L);
    lua_getref(L, envOf(L).baseRef);
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, true);
    lua_setmetatable(L, -2);

    ActorVm vm{actor, lua_ref(L, -1), 0};
    lua_State* thread = lua_newthread(L);
    lua_pushvalue(L, -2);
    lua_xmove(L, thread, 1);
    useEnvironment(thread);
    vm.threadRef = lua_ref(L, -1);
    lua_pop(L, 2);
    actors.vms.push_back(std::move(vm));
    return actors.vms.back();
}

void copyAcross(lua_State* L, int idx, int seen, int depth, int& entries, const char* function) {
    lua_rawcheckstack(L, 6);
    idx = lua_absindex(L, idx);
    int type = lua_type(L, idx);
    if (type == LUA_TFUNCTION || type == LUA_TTHREAD)
        raiseError(L, std::string(function) + ": cannot transfer a " + lua_typename(L, type) + " to another VM");
    if (type != LUA_TTABLE) {
        lua_pushvalue(L, idx);
        return;
    }
    lua_pushvalue(L, idx);
    lua_rawget(L, seen);
    if (!lua_isnil(L, -1))
        return;
    lua_pop(L, 1);
    if (depth >= kMaxDepth)
        raiseError(L, std::string(function) + ": table is nested too deeply");
    lua_newtable(L);
    int copy = lua_gettop(L);
    lua_pushvalue(L, idx);
    lua_pushvalue(L, copy);
    lua_rawset(L, seen);
    for (int i = 0; (i = lua_rawiter(L, idx, i)) >= 0;) {
        int key = lua_gettop(L) - 1;
        copyAcross(L, key, seen, depth + 1, entries, function);
        copyAcross(L, key + 1, seen, depth + 1, entries, function);
        lua_rawset(L, copy);
        lua_settop(L, copy);
    }
}

// LeakD Env Logger
int runIn(lua_State* L, const ActorVm& vm, const std::string& source, const char* function) {
    Env& env = envOf(L);
    int top = lua_gettop(L);
    lua_State* co = lua_newthread(L);
    threadInfo(co).script = nullptr;
    threadInfo(co).scope = env.nextCallbackId++;
    lua_getref(co, vm.genvRef);
    useEnvironment(co);
    std::string error;
    bool ok = compileAndLoad(co, "=", source, 0, error);
    codeLoaded(L, function, "", source, ok ? co : nullptr, error);
    if (!ok)
        raiseError(L, error);
    log::Event load;
    load.kind = log::Kind::Load;
    load.seq = env.nextSeq++;
    load.target = function;
    load.callbackId = threadInfo(co).scope;
    load.args.push_back(log::captureString(source.data(), source.size()));
    logEvent(L, std::move(load));

    lua_newtable(L);
    int seen = lua_gettop(L);
    int entries = 0;
    int count = top - 2;
    lua_rawcheckstack(co, count + 2);
    for (int i = 3; i <= top; ++i) {
        copyAcross(L, i, seen, 0, entries, function);
        lua_xmove(L, co, 1);
    }
    env.scheduler->defer(co, count);
    return 0;
}

bool active(Env& env, const InstanceRef& actor) {
    if (!env.scriptsRun())
        return false;
    std::vector<InstanceRef> descendants;
    actor->collectDescendants(descendants);
    for (const InstanceRef& instance : descendants)
        if (instance->isA("LocalScript") || instance->isA("Script"))
            return true;
    return false;
}

// by LeakD
int runOnActor(lua_State* L) {
    InstanceRef actor = instanceArg(L, 1, "run_on_actor", "Actor");
    std::string source = stringArg(L, 2, "run_on_actor");
    if (!active(envOf(L), actor))
        luaL_argerrorL(L, 1, "actor is not active");
    return runIn(L, vmOf(L, actor), source, "run_on_actor");
}

int runOnThread(lua_State* L) {
    if (lua_type(L, 1) != LUA_TTHREAD)
        luaL_typeerrorL(L, 1, "userdata");
    std::string source = stringArg(L, 2, "run_on_thread");
    lua_State* target = lua_tothread(L, 1);
    for (const ActorVm& vm : moduleState<Actors>(L).vms) {
        lua_getref(L, vm.threadRef);
        bool match = lua_tothread(L, -1) == target;
        lua_pop(L, 1);
        if (match)
            return runIn(L, vm, source, "run_on_thread");
    }
    luaL_typeerrorL(L, 1, "userdata");
}

int pushActors(lua_State* L, bool deleted) {
    const Actors& actors = moduleState<Actors>(L);
    lua_newtable(L);
    int n = 0;
    for (const ActorVm& vm : actors.vms) {
        if (vm.actor->destroyed != deleted)
            continue;
        pushInstance(L, vm.actor);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int getactors(lua_State* L) {
    return pushActors(L, false);
}
int get_actors(lua_State* L) {
    return pushActors(L, false);
}
int getdeletedactors(lua_State* L) {
    return pushActors(L, true);
}
int get_deleted_actors(lua_State* L) {
    return pushActors(L, true);
}

// Discord: prostone_hel - leakd.fr
int pushActorThreads(lua_State* L) {
    const Actors& actors = moduleState<Actors>(L);
    lua_newtable(L);
    int n = 0;
    for (const ActorVm& vm : actors.vms) {
        if (vm.actor->destroyed)
            continue;
        lua_getref(L, vm.threadRef);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}
int getactorthreads(lua_State* L) {
    return pushActorThreads(L);
}
int get_actor_threads(lua_State* L) {
    return pushActorThreads(L);
}

int createCommChannel(lua_State* L) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes > env.memoryLimit || env.instanceCount > 1'000'000)
        raiseError(L, "not enough memory");
    Actors& actors = moduleState<Actors>(L);
    InstanceRef event = createInstance(env, "BindableEvent");
    services::initialiseInstance(env, event);
    int id = actors.nextChannel++;
    actors.channels[id] = event;
    lua_pushinteger(L, id);
    pushInstance(L, event);
    return 2;
}

int getCommChannel(lua_State* L) {
    if (lua_type(L, 1) != LUA_TNUMBER)
        luaL_typeerrorL(L, 1, "number");
    double id = lua_tonumber(L, 1);
    const Actors& actors = moduleState<Actors>(L);
    auto it = actors.channels.find(id);
    pushInstance(L, it == actors.channels.end() ? nullptr : it->second);
    return 1;
}

int is_parallel(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}
int isparallel(lua_State* L) {
    return is_parallel(L);
}

// by LeakD - leakd.fr
void open(Env& env) {
    defineGlobal(env, "run_on_actor", runOnActor);
    defineGlobal(env, "run_on_thread", runOnThread);
    defineGlobal(env, "getactors", getactors);
    defineGlobal(env, "get_actors", get_actors);
    defineGlobal(env, "getdeletedactors", getdeletedactors);
    defineGlobal(env, "get_deleted_actors", get_deleted_actors);
    defineGlobal(env, "getactorthreads", getactorthreads);
    defineGlobal(env, "get_actor_threads", get_actor_threads);
    defineGlobal(env, "create_comm_channel", createCommChannel);
    defineGlobal(env, "get_comm_channel", getCommChannel);
    defineGlobal(env, "is_parallel", is_parallel);
    defineGlobal(env, "isparallel", isparallel);
    const std::pair<const char*, lua_CFunction> inPsm[] = {{"run_on_actor", runOnActor}, {"run_on_thread", runOnThread},
        {"getactors", getactors}, {"get_actors", get_actors}, {"getdeletedactors", getdeletedactors},
        {"get_deleted_actors", get_deleted_actors}, {"getactorthreads", getactorthreads},
        {"get_actor_threads", get_actor_threads}, {"create_comm_channel", createCommChannel},
        {"get_comm_channel", getCommChannel}, {"is_parallel", is_parallel}, {"isparallel", isparallel}};
    for (const auto& [name, fn] : inPsm)
        defineInOpenLibrary(env, "psm", name, fn);
}

void snapshot(Env& env) {
    lua_State* L = env.L;
    pushGenv(env);
    lua_clonetable(L, -1);
    moduleState<Actors>(L).injectedRef = lua_ref(L, -1);
    lua_pop(L, 2);
}

const Module kModule{open};
const Module kSnapshot{snapshot, 100};

}
}
