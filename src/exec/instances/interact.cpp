// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "api/api_db.h"
#include "engine/internal.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <string>

namespace rbx::exec::instances {
namespace {

int fireclickdetector(lua_State* L) {
    InstanceRef detector = instanceArg(L, 1, "fireclickdetector", "ClickDetector");
    const double distance = lua_type(L, 2) == LUA_TNUMBER ? lua_tonumber(L, 2) : 0;
    const std::string event = lua_type(L, 3) == LUA_TSTRING ? lua_tostring(L, 3) : "";
    InstanceRef player = localPlayer(L);
    if (event == "MouseHoverEnter" || event == "MouseHoverLeave")
        fireEvent(L, detector, event.c_str(), {player});
    const Variant most = getProperty(*detector, "MaxActivationDistance");
    const double* reach = std::get_if<double>(&most);
    if (event != "MouseHoverLeave" && reach && distance < *reach)
        fireEvent(L, detector, event == "RightMouseClick" ? "RightMouseClick" : "MouseClick", {player});
    return 0;
}

struct TouchState {
    std::set<std::pair<uint64_t, uint64_t>> active, over;
};

InstanceRef humanoidOf(const InstanceRef& part) {
    InstanceRef model = part->parent.lock();
    return model ? model->findFirstChildOfClass("Humanoid") : nullptr;
}

int firetouchinterest(lua_State* L) {
    InstanceRef first = instanceArg(L, 1, "firetouchinterest", "BasePart");
    InstanceRef second = instanceArg(L, 2, "firetouchinterest", "BasePart");
    bool begin = false;
    if (lua_isboolean(L, 3))
        begin = lua_toboolean(L, 3) == 0;
    else if (lua_type(L, 3) == LUA_TNUMBER)
        begin = lua_tonumber(L, 3) == 0;
    else
        argError(L, 3, "firetouchinterest", "boolean");
    if (first->id > second->id)
        std::swap(first, second);
    TouchState& state = moduleState<TouchState>(L);
    const std::pair<uint64_t, uint64_t> pair{first->id, second->id};
    if (begin ? state.over.count(pair) != 0 : state.active.erase(pair) == 0)
        return 0;
    if (begin)
        state.active.insert(pair);
    InstanceRef player = localPlayer(L);
    InstanceRef character;
    if (player) {
        Variant value = getProperty(*player, "Character");
        if (const InstanceRef* model = std::get_if<InstanceRef>(&value))
            character = *model;
    }
    if (!(character && (first->isDescendantOf(character.get()) || second->isDescendantOf(character.get())))) {
        if (begin)
            return 0;
        state.over.insert(pair);
    }
    const char* event = begin ? "Touched" : "TouchEnded";
    fireEvent(L, first, event, {second});
    fireEvent(L, second, event, {first});
    if (begin) {
        fireEvent(L, humanoidOf(first), "Touched", {second, first});
        fireEvent(L, humanoidOf(second), "Touched", {first, second});
    }
    return 0;
}

// by Prostone
int fireproximityprompt(lua_State* L) {
    InstanceRef prompt = instanceArg(L, 1, "fireproximityprompt", "ProximityPrompt");
    InstanceRef player = localPlayer(L);
    fireEvent(L, prompt, "Triggered", {player});
    fireEvent(L, service(L, "ProximityPromptService"), "PromptTriggered", {prompt, player});
    return 0;
}

int callbackValue(lua_State* L, const char* function) {
    InstanceRef instance = instanceArg(L, 1, function);
    if (lua_isnone(L, 2))
        luaL_error(L, "missing argument #2 to '%s' (string expected)", function);
    std::string name = lua_isnumber(L, 2) ? lua_tostring(L, 2) : stringArg(L, 2, function);
    const api::Member* member = instance->cls->findMember(name);
    if (!member)
        luaL_error(L, "%s is not a valid property", name.c_str());
    if (member->kind != api::MemberKind::Callback) {
        lua_pushnil(L);
        return 1;
    }
    pushCallback(L, *instance, member->name);
    return 1;
}

int getcallbackvalue(lua_State* L) {
    return callbackValue(L, "getcallbackvalue");
}

int getcallbackmember(lua_State* L) {
    return callbackValue(L, "getcallbackmember");
}

void open(Env& env) {
    defineGlobal(env, "fireclickdetector", fireclickdetector);
    defineGlobal(env, "firetouchinterest", firetouchinterest);
    defineGlobal(env, "fireproximityprompt", fireproximityprompt);
    defineGlobal(env, "getcallbackvalue", getcallbackvalue);
    defineGlobal(env, "getcallbackmember", getcallbackmember);
}

const Module kModule{open};

}
}

// made by Prostone - leakd.fr
