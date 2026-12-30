// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "engine/internal.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <vector>

namespace rbx::exec::instances {
namespace {

struct HiddenUi {
    InstanceRef folder;
};

int gethui(lua_State* L) {
    if (InstanceRef coreGui = service(L, "CoreGui"); coreGui && !isVisible(L, *coreGui))
        luaL_error(L, "invalid argument #1 to 'cloneref' (Instance expected, got nil)");
    pushInstance(L, moduleState<HiddenUi>(L).folder);
    return 1;
}

template <class Predicate>
int pushInstances(lua_State* L, Predicate keep) {
    std::vector<InstanceRef> list;
    for (const std::weak_ptr<Instance>& weak : envOf(L).instances)
        if (InstanceRef instance = weak.lock())
            if (keep(*instance) && isInstanceCached(L, *instance))
                list.push_back(std::move(instance));
    lua_createtable(L, int(std::min<size_t>(list.size(), 1u << 20)), 0);
    int n = 0;
    for (const InstanceRef& instance : list) {
        pushInstance(L, instance);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int getinstances(lua_State* L) {
    return pushInstances(L, [](const Instance&) { return true; });
}

// leakd.fr
int getnilinstances(lua_State* L) {
    return pushInstances(L, [](const Instance& i) { return i.parent.expired(); });
}

int cloneref(lua_State* L) {
    pushUncachedInstance(L, instanceArg(L, 1, "cloneref"));
    return 1;
}

int clonereference(lua_State* L) {
    pushUncachedInstance(L, instanceArg(L, 1, "clonereference"));
    return 1;
}

int compareinstances(lua_State* L) {
    InstanceRef a = instanceArg(L, 1, "compareinstances");
    InstanceRef b = instanceArg(L, 2, "compareinstances");
    lua_pushboolean(L, a == b);
    return 1;
}

int cacheInvalidate(lua_State* L) {
    setCachedInstance(L, *instanceArg(L, 1, "invalidate"), 0);
    return 0;
}

int cacheIscached(lua_State* L) {
    lua_pushboolean(L, isInstanceCached(L, *instanceArg(L, 1, "iscached")));
    return 1;
}

int cacheReplace(lua_State* L) {
    InstanceRef old = instanceArg(L, 1, "replace");
    instanceArg(L, 2, "replace");
    setCachedInstance(L, *old, 2);
    return 0;
}

void open(Env& env) {
    captureInstanceAccess(env.L);
    InstanceRef coreGui = services::getService(env, "CoreGui");
    InstanceRef hidden = coreGui ? coreGui->findFirstChild("RobloxGui") : nullptr;
    if (!hidden) {
        hidden = createInstance(env, "ScreenGui");
        hidden->name = "RobloxGui";
        setParent(nullptr, hidden, coreGui);
    }
    moduleState<HiddenUi>(env.L).folder = hidden;

// by Prostone
    defineGlobal(env, "gethui", gethui);
    defineGlobal(env, "get_hidden_gui", gethui);
    defineGlobal(env, "getinstances", getinstances);
    defineGlobal(env, "getnilinstances", getnilinstances);
    defineGlobal(env, "cloneref", cloneref);
    defineGlobal(env, "clonereference", clonereference);
    defineGlobal(env, "compareinstances", compareinstances);
    defineInLibrary(env, "cache", "invalidate", cacheInvalidate);
    defineInLibrary(env, "cache", "iscached", cacheIscached);
    defineInLibrary(env, "cache", "replace", cacheReplace);
}

const Module kModule{open};

}
}
