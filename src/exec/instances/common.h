// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/signal.h"
#include "exec/exec.h"

#include <new>
#include <string>

struct lua_State;

namespace rbx::exec::instances {

constexpr int kTagScriptConnection = 90;
constexpr int kTagPsmSignal = 91;
constexpr int kTagPsmConnection = 92;

[[noreturn]] void argError(lua_State* L, int idx, const char* function, const char* expected);
InstanceRef instanceArg(lua_State* L, int idx, const char* function, const char* className = "Instance");
SignalRef signalArg(lua_State* L, int idx, const char* function);
std::string stringArg(lua_State* L, int idx, const char* function);
double numberArg(lua_State* L, int idx, const char* function);
bool booleanArg(lua_State* L, int idx, const char* function);

template <class T>
T& moduleState(lua_State* L);

InstanceRef service(lua_State* L, const char* className);
InstanceRef localPlayer(lua_State* L);
void fireEvent(lua_State* L, const InstanceRef& instance, const char* event, std::initializer_list<Variant> args);
bool pushMember(lua_State* L, const InstanceRef& instance, const char* name);
bool writeMember(lua_State* L);
void captureInstanceAccess(lua_State* L);

lua_State* handlerThread(lua_State* L, const Connection& connection);
bool callHandler(lua_State* L, const ConnectionRef& connection, int first, int count);
void resumeWaiter(lua_State* L, const ConnectionRef& connection, int first, int count);

namespace detail {
void* findState(lua_State* L, const void* key);
void* newState(lua_State* L, const void* key, size_t size, void (*destroy)(lua_State*, void*));
}

template <class T>
T& moduleState(lua_State* L) {
    static char key = 0;
    if (void* memory = detail::findState(L, &key))
        return *static_cast<T*>(memory);
    return *new (detail::newState(L, &key, sizeof(T), [](lua_State*, void* p) { static_cast<T*>(p)->~T(); })) T();
}

// by LeakD
}
