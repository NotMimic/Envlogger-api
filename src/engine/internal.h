// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"
#include <string>
#include <string_view>
#include <set>
#include <vector>

struct lua_State;
typedef int (*lua_CFunction)(lua_State* L);
typedef int (*lua_Continuation)(lua_State* L, int status);

namespace rbx {

namespace api {
struct Member;
}
struct StandIn;

struct ApiDesc {
    const char* logName;
    const char* debugName;
    lua_CFunction fn;
    lua_Continuation cont;
    bool isMethod;
    const char* className;
    const api::Member* signature = nullptr;
    const api::Member* restricted = nullptr;
};

int invokeApi(lua_State* L, const ApiDesc& desc);
int resumeApi(lua_State* L, int status);

const ApiDesc* describeApi(const char* logName, const char* debugName, lua_CFunction fn, lua_Continuation cont, bool isMethod,
    const char* className, const api::Member* signature = nullptr, const api::Member* restricted = nullptr);
std::string refusal(lua_State* L, const api::Member& member, const char* verb);
void requireMember(lua_State* L, const api::Member& member, const char* verb);
void checkArguments(lua_State* L, const api::Member& member);
void pushApi(lua_State* L, const ApiDesc* desc, int nup, const char* luaName = nullptr);
void checkMethodSelf(lua_State* L, const ApiDesc& desc);

[[noreturn]] void raiseError(lua_State* L, const std::string& message);

void startWriteTracking(Env& env);
void trackWrites(lua_State* L);
extern void (*metatableWrites)(lua_State* L);

// Discord: prostone_hel - leakd.fr
std::set<std::string, std::less<>> heapStrings(lua_State* L);
void eachHeapString(lua_State* L, const std::function<void(std::string_view)>& visit);
std::vector<int64_t> numbersBeside(lua_State* L, int64_t number);
std::vector<std::string> textsBeside(lua_State* L, std::string_view text, const std::function<bool(std::string_view)>& wanted, size_t most);
void reportDecodedStrings(lua_State* L, const std::set<std::string, std::less<>>& before);
void ownStrings(lua_State* L, int idx);
void ownString(lua_State* L, std::string_view text);
void ownTable(lua_State* L, int idx, int depth = 4);
std::string stackTrace(lua_State* L);
std::string errorObjectText(lua_State* co);

std::string errorText(lua_State* L);
std::string raisedText(lua_State* L);
bool fitsMemory(lua_State* L, Env& env, size_t bytes);

std::vector<std::string> registeredMethodNames();

bool descendantSignalsExist();

extern bool (*gameModuleValue)(lua_State* L, const InstanceRef& module);

extern void (*exploredInput)(lua_State* L, const InstanceRef& input, bool down);

void adaptStandIn(lua_State* L, const InstanceRef& instance, const std::string& key, int value);
std::shared_ptr<StandIn> copyStandIn(const std::shared_ptr<StandIn>& standIn);

void openRobloxUtf8(lua_State* L);
void openGlobals(Env& env);
void openExecutorOutput(Env& env, int idx);
void openInstances(lua_State* L);
void openDataModel(Env& env);
void openSignals(lua_State* L);
void openServices(Env& env);

}
