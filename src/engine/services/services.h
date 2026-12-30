// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace rbx {

class Env;
namespace json {
struct Value;
}

namespace services {

InstanceRef getService(Env& env, std::string_view className);

void initialiseInstance(Env& env, const InstanceRef& instance);

void subtreeMoved(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to);
int tagsCross(Env& env, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to);
void tagsTold(lua_State* L, const std::vector<InstanceRef>& subtree, bool entered);
void tagsUsed(lua_State* L, const std::vector<InstanceRef>& subtree, bool entered);
void subtreeLeaves(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to);
bool listensTo(const Instance& inst, const char* event);
void sourcesGone(lua_State* L, const std::vector<InstanceRef>& destroyed);
void ancestryChanged(lua_State* L, const InstanceRef& moved, const InstanceRef& newParent);
void detachBelow(lua_State* L, const InstanceRef& root, bool destroying);

void collectionsTouched(lua_State* L);
void invokeWaiting(lua_State* L, const InstanceRef& function);
void childCame(lua_State* L, const InstanceRef& parent, const InstanceRef& child);

void pushJson(lua_State* L, const json::Value& value);

InstanceRef settingsObject(Env& env);
InstanceRef userSettingsObject(Env& env);

void logMessage(lua_State* L, const std::string& message, int messageType);
void warnNotNumber(lua_State* L, int valueIdx);
void scriptError(lua_State* L, const std::string& message, const std::string& trace, const InstanceRef& script);

}
}

// made by Prostone - leakd.fr
