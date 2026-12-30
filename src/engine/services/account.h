// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

#include "core/json.h"
#include "engine/services/common.h"

#include <cstdint>
#include <random>

namespace rbx::services {

std::mt19937_64 simulated(Env& env, std::string_view key);

const json::Value* accountValue(Env& env, std::string_view key);
double accountNumber(Env& env, std::string_view key, double fallback);
bool accountFlag(Env& env, std::string_view key, bool fallback);
bool accountHas(Env& env, std::string_view key, double id);

std::string userName(Env& env, double id);
std::string knownName(Env& env, double id);
std::string displayName(Env& env, double id);
void pushProductInfo(lua_State* L, double id, std::string_view type);

struct Group {
    double id = 0;
    std::string name, role;
    int rank = 0;
};
std::vector<Group> groupsOf(Env& env, double userId);

void pushPages(lua_State* L, const char* className);

void setField(lua_State* L, const char* name, double value);
void setField(lua_State* L, const char* name, const std::string& value);
void setFlag(lua_State* L, const char* name, bool value);

[[noreturn]] void serverOnly(lua_State* L);

double userArgument(lua_State* L, int idx);

}
