// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/suppose.h"
#include "engine/suppose_code.h"

namespace rbx::suppose {

inline constexpr const char* kSupposedMark = "supposed";

InstanceRef makeStandIn(Env& env, const InstanceRef& parent, const std::string& name, const std::string& cls, bool sure);
std::string concreteClass(std::string_view asked);
std::string guessClass(const InstanceRef& parent, const std::string& name, const code::Use& use, bool& sure);
bool become(lua_State* L, const InstanceRef& object, std::string_view cls);
bool holdsItems(const Instance& object);
std::string itemName(const std::string& folder);
void markSample(Instance& object);

void openValues(Env& env);
void closeValues();
void fillHeap(Env& env, const World& world);
std::string kindNamed(std::string type);
std::optional<Lookup> kindWanted(lua_State* L, int index, const std::string& type);

bool libraryValue(lua_State* L, const InstanceRef& module);

World* worldOf(lua_State* L);
void nameSupposed(lua_State* L, const std::string& text);
bool requireFailed(lua_State* L, const InstanceRef& module, const std::string& value, const std::string& message);
void gaveScalar(lua_State* L, const std::string& name, const std::string& type);
void readMade(lua_State* L, const std::string& name, const std::string& kind);

}
