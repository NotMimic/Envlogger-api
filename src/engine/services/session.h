// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"
#include "engine/instance.h"

struct lua_State;

namespace rbx::services {

void openSession(Env& env);

void playerProperties(Env& env, const InstanceRef& player, const PlayerConfig& config);

void changeHealth(lua_State* L, const InstanceRef& humanoid, double health);

void serverHeard(lua_State* L, const InstanceRef& remote);
double serverAnswer(lua_State* L, const InstanceRef& remote, int& results);
int coreAnswer(lua_State* L, const Instance& remote);

}
