// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/extra/extra.h"
#include "exec/instances/common.h"
#include "exec/system/system.h"

#include "api/api_db.h"
#include "datatypes/datatypes.h"
#include "engine/scheduler.h"

#include "lua.h"
#include "lualib.h"

#include <array>

namespace rbx::exec::extra {
namespace {

namespace sys = rbx::exec::system;

lua_CFunction gFiresignal = nullptr;

int printconsole(lua_State* L) {
    std::string message = sys::checkString(L, 1);
    for (int i = 2; i <= 4; ++i)
        sys::checkNumber(L, i);
    sys::logDecoded(L, "printconsole", message);
    return 0;
}

int protectGui(lua_State* L) {
    instances::instanceArg(L, 1, "protect_gui", "GuiBase2d");
    return 0;
}

int unprotectGui(lua_State* L) {
    instances::instanceArg(L, 1, "unprotect_gui", "GuiBase2d");
    return 0;
}

int getinstancetable(lua_State* L) {
    lua_settop(L, 0);
    lua_rawcheckstack(L, 4);
    lua_newtable(L);
    for (const std::weak_ptr<Instance>& weak : envOf(L).instances) {
        InstanceRef instance = weak.lock();
        if (!instance || !isInstanceCached(L, *instance))
            continue;
        lua_pushlightuserdata(L, instance.get());
        pushInstance(L, instance);
        lua_rawset(L, 1);
    }
    return 1;
}

// by LeakD - leakd.fr
int defersignal(lua_State* L) {
    instances::signalArg(L, 1, "defersignal");
    int count = lua_gettop(L);
    lua_rawcheckstack(L, 1);
    lua_State* co = lua_newthread(L);
    lua_rawcheckstack(co, count + 2);
    lua_pushcfunction(co, gFiresignal, "defersignal");
    for (int i = 1; i <= count; ++i)
        lua_xpush(L, co, i);
    envOf(L).scheduler->defer(co, count);
    return 0;
}

int getspecialinfo(lua_State* L) {
    InstanceRef instance = instances::instanceArg(L, 1, "getspecialinfo");
    static constexpr std::array mesh = {"InitialSize", "PhysicsData"};
    static constexpr std::array operation = {"AssetId", "ChildData", "FormFactor", "InitialSize", "MeshData", "PhysicsData"};
    static constexpr std::array terrain = {"MaterialColors", "SmoothGrid"};
    lua_settop(L, 0);
    lua_rawcheckstack(L, 4);
    lua_newtable(L);
    auto add = [&](const auto& properties) {
        for (const char* name : properties) {
            const api::Member* member = instance->cls->findMember(name);
            if (!member || member->kind != api::MemberKind::Property)
                continue;
            dt::push(L, getProperty(*instance, *member));
            lua_rawsetfield(L, 1, name);
        }
    };
    if (instance->isA("MeshPart"))
        add(mesh);
    else if (instance->isA("PartOperation"))
        add(operation);
    else if (instance->isA("Terrain"))
        add(terrain);
    return 1;
}

void open(Env& env) {
    if (!enabled(env))
        return;
    gFiresignal = existing(env, "firesignal").fn;
    defineGlobal(env, "printconsole", printconsole);
    defineGlobal(env, "protect_gui", protectGui);
    defineGlobal(env, "unprotect_gui", unprotectGui);
    defineGlobal(env, "getinstancetable", getinstancetable);
    defineGlobal(env, "defersignal", defersignal);
    defineGlobal(env, "getspecialinfo", getspecialinfo);

// leakd.fr
    static constexpr std::pair<const char*, const char*> aliases[] = {{"request", "request"},
        {"queue_on_teleport", "queue_on_teleport"}, {"write_clipboard", "setclipboard"},
        {"set_thread_identity", "setthreadidentity"}, {"get_thread_identity", "getthreadidentity"}};
    for (const auto& [name, global] : aliases) {
        const ApiDesc& desc = existing(env, global);
        defineInLibrary(env, "syn", name, desc.fn, nullptr, desc.cont);
    }
    defineInLibrary(env, "syn", "protect_gui", protectGui);
    defineInLibrary(env, "syn", "unprotect_gui", unprotectGui);
    lua_State* L = env.L;
    pushGenv(env);
    lua_rawgetfield(L, -1, "syn");
    lua_rawgetfield(L, -2, "crypt");
    lua_rawsetfield(L, -2, "crypt");
    lua_pop(L, 2);
}

const Module kModule{open, kOrder};

}
}
