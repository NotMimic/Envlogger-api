// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "core/tags.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"
#include "lstate.h"

namespace rbx::exec::instances {
namespace {

lua_CFunction gInstanceIndex = nullptr;
lua_CFunction gInstanceNewIndex = nullptr;

bool callQuietly(lua_State* L, int nargs, int nresults) {
    Quietly quietly(L);
    return lua_pcall(L, nargs, nresults, 0) == LUA_OK;
}

std::string signalPath(lua_State* L, const SignalRef& signal) {
    if (!signal)
        return "signal";
    pushSignal(L, signal);
    std::string path = log::capture(L, -1).text;
    lua_pop(L, 1);
    return path;
}

}

void argError(lua_State* L, int idx, const char* function, const char* expected) {
    std::string name = function;
    bool signalFamily = name.find("signal") != std::string::npos || name.find("connection") != std::string::npos;
    std::string message;
    if (lua_isnone(L, idx))
        message = "missing argument #" + std::to_string(idx) + (signalFamily ? " to '" + name + "'" : std::string()) + " (" +
                  expected + " expected)";
    else
        message = "invalid argument #" + std::to_string(idx) + " to '" + function + "' (" + expected + " expected, got " +
                  luaL_typename(L, idx) + ")";
    luaL_error(L, "%s", message.c_str());
}

// LeakD Env Logger
InstanceRef instanceArg(lua_State* L, int idx, const char* function, const char* className) {
    InstanceRef instance = toInstance(L, idx);
    if (!instance)
        argError(L, idx, function, "Instance");
    if (!instance->isA(className))
        luaL_error(L, "invalid argument #%d to '%s' (%s expected, got %s)", idx, function, className,
            instance->cls ? instance->cls->name : "Instance");
    return instance;
}

SignalRef signalArg(lua_State* L, int idx, const char* function) {
    SignalRef signal = toSignal(L, idx);
    if (!signal)
        argError(L, idx, function, "RBXScriptSignal");
    return signal;
}

std::string stringArg(lua_State* L, int idx, const char* function) {
    if (lua_type(L, idx) != LUA_TSTRING)
        argError(L, idx, function, "string");
    size_t length = 0;
    const char* text = lua_tolstring(L, idx, &length);
    return std::string(text, length);
}

double numberArg(lua_State* L, int idx, const char* function) {
    if (lua_type(L, idx) != LUA_TNUMBER)
        argError(L, idx, function, "number");
    return lua_tonumber(L, idx);
}

bool booleanArg(lua_State* L, int idx, const char* function) {
    if (!lua_isboolean(L, idx))
        argError(L, idx, function, "boolean");
    return lua_toboolean(L, idx) != 0;
}

namespace detail {

void* findState(lua_State* L, const void* key) {
    lua_rawcheckstack(L, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, const_cast<void*>(key));
    void* memory = lua_touserdata(L, -1);
    lua_pop(L, 1);
    return memory;
}

// by LeakD
void* newState(lua_State* L, const void* key, size_t size, void (*destroy)(lua_State*, void*)) {
    lua_rawcheckstack(L, 1);
    const int category = L->activememcat;
    lua_setmemcat(L, kInternalMemcat);
    void* memory = lua_newuserdatadtor(L, size, destroy);
    lua_rawsetp(L, LUA_REGISTRYINDEX, const_cast<void*>(key));
    lua_setmemcat(L, category);
    return memory;
}

}

InstanceRef service(lua_State* L, const char* className) {
    return services::getService(envOf(L), className);
}

InstanceRef localPlayer(lua_State* L) {
    InstanceRef players = service(L, "Players");
    return players ? players->findFirstChildOfClass("Player") : nullptr;
}

void fireEvent(lua_State* L, const InstanceRef& instance, const char* event, std::initializer_list<Variant> args) {
    if (!instance)
        return;
    auto it = instance->signals.find(event);
    if (it != instance->signals.end() && it->second->hasListeners())
        it->second->fireValues(L, std::vector<Variant>(args));
}

void captureInstanceAccess(lua_State* L) {
    lua_rawcheckstack(L, 2);
    lua_getuserdatametatable(L, kTagInstance);
    lua_rawgetfield(L, -1, "__index");
    gInstanceIndex = lua_tocfunction(L, -1);
    lua_rawgetfield(L, -2, "__newindex");
    gInstanceNewIndex = lua_tocfunction(L, -1);
    lua_pop(L, 3);
}

bool pushMember(lua_State* L, const InstanceRef& instance, const char* name) {
    lua_rawcheckstack(L, 4);
    lua_pushcfunction(L, gInstanceIndex, "__index");
    pushInstance(L, instance);
    lua_pushstring(L, name);
    bool ok = callQuietly(L, 2, 1);
    if (!ok) {
        lua_pop(L, 1);
        lua_pushnil(L);
    }
    return ok;
}

// Discord: prostone_hel - leakd.fr
bool writeMember(lua_State* L) {
    lua_rawcheckstack(L, 1);
    lua_pushcfunction(L, gInstanceNewIndex, "__newindex");
    lua_insert(L, -4);
    return callQuietly(L, 3, 0);
}

lua_State* handlerThread(lua_State* L, const Connection& connection) {
    lua_rawcheckstack(L, 2);
    lua_getref(L, connection.threadRef);
    lua_State* parent = lua_tothread(L, -1);
    lua_State* co = lua_newthread(L);
    ThreadInfo& info = threadInfo(co);
    info.identity = threadInfo(L).identity;
    info.scope = connection.id;
    if (parent)
        info.script = threadInfo(parent).script;
    lua_remove(L, -2);
    return co;
}

bool callHandler(lua_State* L, const ConnectionRef& connection, int first, int count) {
    first = lua_absindex(L, first);
    lua_State* co = handlerThread(L, *connection);
    co->nCcalls = L->nCcalls;
    lua_rawcheckstack(co, count + 2);
    lua_getref(co, connection->funcRef);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = connection->id;
    for (int i = 0; i < count; ++i) {
        lua_xpush(L, co, first + i);
        if (i < 16)
            enter.args.push_back(log::capture(co, -1));
    }
    enter.target = signalPath(L, connection->signal.lock());
    logEvent(co, std::move(enter));
    connection->ran = true;
    int status = lua_pcall(co, count, 0, 0);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = connection->id;
    if (status != LUA_OK) {
        leave.failed = true;
        leave.message = raisedText(co);
    }
    logEvent(co, std::move(leave));
    trackWrites(L);
    return status == LUA_OK;
}

// by LeakD - leakd.fr
void resumeWaiter(lua_State* L, const ConnectionRef& connection, int first, int count) {
    if (!connection->threadRef)
        return;
    first = lua_absindex(L, first);
    lua_rawcheckstack(L, 1);
    lua_getref(L, connection->threadRef);
    lua_State* co = lua_tothread(L, -1);
    if (co && co != L && lua_costatus(L, co) == LUA_COSUS) {
        connection->ran = true;
        lua_rawcheckstack(co, count + 1);
        for (int i = 0; i < count; ++i)
            lua_xpush(L, co, first + i);
        envOf(L).scheduler->resume(co, L, count);
    }
    const int status = co ? lua_costatus(L, co) : LUA_COFIN;
    if ((status == LUA_COFIN || status == LUA_COERR) && !connection->inspected && connection->threadRef) {
        lua_unref(L, connection->threadRef);
        connection->threadRef = 0;
    }
    lua_pop(L, 1);
}

}
