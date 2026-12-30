// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"
#include <string>
#include <vector>

struct lua_State;

namespace rbx {

class Env;

void openEngine(Env& env);

bool runScript(Env& env, const std::string& source);

struct ApiDesc;
std::string apiName(const ApiDesc& desc);
std::vector<std::string> apiInventory();

void exploreCallbacks(Env& env);

void reportUncaughtError(Env& env, lua_State* co, const char* caller = nullptr);

}
