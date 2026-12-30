// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "core/player_zone.h"
#include "core/stack_frames.h"
#include "datatypes/datatypes.h"
#include "engine/until.h"
#include "engine/binding.h"
#include "engine/engine.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"
#include "engine/suppose.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"

#include "lstate.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <optional>
#include <sstream>
#include <string>

namespace rbx {

bool (*gameModuleValue)(lua_State* L, const InstanceRef& module) = nullptr;

namespace {

constexpr double kClockBase = clocks::kBase;
constexpr int kHeapBaseKB = 1900;

char kModuleCacheKey;
char kModuleLoadingKey;

double clockValue(lua_State* L) {
    return std::floor((kClockBase + envOf(L).scheduler->clock(L)) * 1e7) / 1e7;
}

double unixValue(lua_State* L) { return envOf(L).unixStart + envOf(L).scheduler->clock(L); }

// by Prostone
std::string joinArguments(lua_State* L) {
    std::string out;
    int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1)
            out += ' ';
        if (len > 4096 && !fitsMemory(L, envOf(L), 3 * (out.size() + len)))
            raiseError(L, "not enough memory");
        out.append(s, len);
        lua_pop(L, 1);
    }
    return out;
}

int output(lua_State* L, const char* kind, int messageType, bool executors = false) {
    std::string text = joinArguments(L);
    suppressCallLog(L);
    log::Event e;
    e.kind = log::Kind::Output;
    e.seq = envOf(L).nextSeq++;
    e.target = kind;
    e.message = text;
    if (!executors && envOf(L).config.context == "executor")
        e.member = "LogService";
    {
        Recording recording(envOf(L));
        for (int i = 1; i <= std::min(lua_gettop(L), 32); ++i)
            e.args.push_back(log::capture(L, i));
    }
    logEvent(L, std::move(e));
    if (!executors)
        services::logMessage(L, text, messageType);
    return 0;
}

int executorPrint(lua_State* L) {
    return output(L, "print", 0, true);
}

int executorWarn(lua_State* L) {
    return output(L, "warn", 2, true);
}

// made by Prostone - leakd.fr
int globalPrint(lua_State* L) {
    return output(L, "print", 0);
}

int globalWarn(lua_State* L) {
    return output(L, "warn", 2);
}

int globalTick(lua_State* L) {
    suppressCallLog(L);
    double now = unixValue(L);
    lua_pushnumber(L, now + double(zone::offset(int64_t(now))));
    return 1;
}

int globalTime(lua_State* L) {
    suppressCallLog(L);
    lua_pushnumber(L, envOf(L).scheduler->gameTime());
    return 1;
}

int globalElapsedTime(lua_State* L) {
    suppressCallLog(L);
    lua_pushnumber(L, clockValue(L) + clocks::kElapsed);
    return 1;
}

int osClock(lua_State* L) {
    lua_pushnumber(L, clockValue(L));
    return 1;
}

int osTime(lua_State* L) {
    if (lua_isnoneornil(L, 1)) {
        lua_pushnumber(L, std::floor(unixValue(L)));
        return 1;
    }
    if (lua_istable(L, 1))
        for (const char* field : {"day", "month", "year"}) {
            lua_rawgetfield(L, 1, field);
            if (!lua_isnumber(L, -1))
                luaL_error(L, "field '%s' missing in date table", field);
            lua_pop(L, 1);
        }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, 1);
    return 1;
}

// LeakD Env Logger
std::string zoneWritten(const std::string& format, bool summer) {
    std::string out;
    for (size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%' || i + 1 == format.size()) {
            out += format[i];
            continue;
        }
        const char what = format[++i];
        if (what == 'Z')
            out += summer ? zone::here->summer : zone::here->winter;
        else if (what == 'z')
            out += "+0" + std::to_string(zone::here->ahead / 3600 + summer) + "00";
        else
            (out += '%') += what;
    }
    return out;
}

int osDate(lua_State* L) {
    if (lua_isnoneornil(L, 2)) {
        lua_settop(L, 2);
        lua_pushnumber(L, std::floor(unixValue(L)));
        lua_replace(L, 2);
    }
    bool summer = false, table = false;
    const char* given = lua_isnoneornil(L, 1) ? "%c" : lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    if (const double when = lua_isnumber(L, 2) ? lua_tonumber(L, 2) : -1; given && when >= 0 && when <= double(zone::kLast)) {
        const bool universal = *given == '!';
        const std::string format = given + universal;
        const int64_t at = int64_t(when);
        summer = !universal && zone::summer(at);
        table = format == "*t";
        const std::string written = "!" + zoneWritten(format, summer);
        lua_pushlstring(L, written.data(), written.size());
        lua_replace(L, 1);
        lua_pushnumber(L, double(at + (universal ? 0 : zone::offset(at))));
        lua_replace(L, 2);
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, 1);
    if (summer && table && lua_istable(L, -1)) {
        lua_pushboolean(L, true);
        lua_rawsetfield(L, -2, "isdst");
    }
    return 1;
}

// by LeakD
int heapKB(lua_State* L) {
    size_t total = size_t(lua_gc(L, LUA_GCCOUNT, 0)) * 1024 + size_t(lua_gc(L, LUA_GCCOUNTB, 0));
    size_t own = lua_totalbytes(L, kInternalMemcat);
    return kHeapBaseKB + int((total - std::min(total, own)) / 1024);
}

}

namespace services {
InstanceRef copyAlone(lua_State* L, const Instance& source);
int heapKilobytes(lua_State* L) { return heapKB(L); }
}

namespace {

int globalGcinfo(lua_State* L) {
    lua_pushinteger(L, heapKB(L));
    return 1;
}

int globalCollectgarbage(lua_State* L) {
    if (std::string(luaL_checkstring(L, 1)) != "count")
        luaL_error(L, "collectgarbage must be called with 'count'; use gcinfo() instead");
    lua_pushnumber(L, heapKB(L));
    return 1;
}

void refuseQueued(lua_State* L, lua_State* co, const char* name) {
    if (const char* in = threadInfo(co).queued.in)
        raiseError(L, std::string("Cannot call task.") + name + " on a thread that is already '" + in + "' in the task library");
}

lua_State* prepareThread(lua_State* L, int first, const char* name, uint32_t* scope, int* resumeArgs, bool callable = false) {
    int top = lua_gettop(L);
    int nargs = top - first;
    *scope = 0;
    *resumeArgs = nargs;
    if (lua_isfunction(L, first) || callable) {
        lua_State* co = lua_newthread(L);
        *scope = envOf(L).nextCallbackId++;
        threadInfo(co).scope = *scope;
        lua_insert(L, first);
        luaL_checkstack(co, nargs + 2, name);
        lua_xmove(L, co, nargs + 1);
        return co;
    }
    if (lua_isthread(L, first)) {
        lua_State* co = lua_tothread(L, first);
        refuseQueued(L, co, name);
        const int status = lua_costatus(L, co);
        if (status != LUA_COSUS && (nargs > 0 || (status != LUA_COFIN && std::strcmp(name, "spawn") == 0)))
            raiseError(L, std::string("cannot ") + name + " non-suspended coroutine with arguments");
        luaL_checkstack(co, nargs + 1, name);
        lua_xmove(L, co, nargs);
        return co;
    }
    luaL_argerrorL(L, first, "function or thread expected");
}

// Discord: prostone_hel - leakd.fr
std::optional<log::Event> threadStart(lua_State* L, const char* target, uint32_t scope, int first, double seconds) {
    Env& env = envOf(L);
    if (!env.log.enabled || threadInfo(L).internal)
        return std::nullopt;
    Recording recording(env);
    log::Event e;
    e.kind = log::Kind::Call;
    e.seq = env.nextSeq++;
    e.target = target;
    e.member = target;
    e.callbackId = scope;
    if (seconds >= 0) {
        lua_pushnumber(L, seconds);
        e.args.push_back(log::capture(L, -1));
        lua_pop(L, 1);
    }
    for (int i = first; i <= std::min(lua_gettop(L), first + 16); ++i)
        e.args.push_back(log::capture(L, i));
    return e;
}

void logThreadStart(lua_State* L, std::optional<log::Event>& e, int thread) {
    suppressCallLog(L);
    if (!e)
        return;
    if (thread)
        e->results.push_back(log::capture(L, thread));
    logEvent(L, std::move(*e));
}

int taskSpawn(lua_State* L) {
    std::optional<log::Event> event = threadStart(L, "task.spawn", lua_isfunction(L, 1) ? envOf(L).nextCallbackId : 0, 1, -1);
    uint32_t scope = 0;
    int nargs = 0;
    lua_State* co = prepareThread(L, 1, "spawn", &scope, &nargs);
    logThreadStart(L, event, 1);
    envOf(L).scheduler->resume(co, L, nargs);
    lua_pushvalue(L, 1);
    return 1;
}

int taskDefer(lua_State* L) {
    std::optional<log::Event> event = threadStart(L, "task.defer", lua_isfunction(L, 1) ? envOf(L).nextCallbackId : 0, 1, -1);
    uint32_t scope = 0;
    int nargs = 0;
    lua_State* co = prepareThread(L, 1, "defer", &scope, &nargs);
    logThreadStart(L, event, 1);
    envOf(L).scheduler->deferTask(co, nargs, L);
    lua_pushvalue(L, 1);
    return 1;
}

// by LeakD - leakd.fr
int taskDelay(lua_State* L) {
    double seconds = luaL_optnumber(L, 1, 0);
    std::optional<log::Event> event = threadStart(L, "task.delay", lua_isfunction(L, 2) ? envOf(L).nextCallbackId : 0, 2, seconds);
    uint32_t scope = 0;
    int nargs = 0;
    lua_State* co = prepareThread(L, 2, "delay", &scope, &nargs);
    logThreadStart(L, event, 2);
    envOf(L).scheduler->delay(seconds, co, nargs, "delayed");
    lua_pushvalue(L, 2);
    return 1;
}

int taskWait(lua_State* L) {
    double seconds = luaL_optnumber(L, 1, 0);
    if (!lua_isyieldable(L))
        raiseError(L, "thread is not yieldable");
    refuseQueued(L, L, "wait");
    lua_settop(L, 0);
    return envOf(L).scheduler->yieldFor(L, seconds, "waiting");
}

int resumedElapsed(lua_State* L, int) {
    return lua_gettop(L);
}

int taskCancel(lua_State* L) {
    if (!lua_isthread(L, 1))
        luaL_typeerrorL(L, 1, "thread");
    lua_State* co = lua_tothread(L, 1);
    int status = lua_costatus(L, co);
    if (status == LUA_CORUN || status == LUA_CONOR)
        luaL_error(L, "cannot cancel thread");
    envOf(L).scheduler->cancel(co);
    lua_resetthread(co);
    return 0;
}

int taskSynchronize(lua_State* L) {
    raiseError(L, "task.synchronize() may only be called from a script that is a descendant of an Actor");
}
int taskDesynchronize(lua_State* L) {
    raiseError(L, "task.desynchronize() may only be called from a script that is a descendant of an Actor");
}

int legacyWait(lua_State* L) {
    double seconds = lua_tonumber(L, 1);
    if (!lua_isyieldable(L))
        raiseError(L, "thread is not yieldable");
    lua_settop(L, 0);
    return envOf(L).scheduler->yieldLegacy(L, seconds);
}

// leakd.fr
int resumedLegacy(lua_State* L, int) {
    return lua_gettop(L);
}

bool isCallable(lua_State* L, int idx) {
    if (lua_isfunction(L, idx))
        return true;
    if (!luaL_getmetafield(L, idx, "__call"))
        return false;
    lua_pop(L, 1);
    return true;
}

int legacySpawn(lua_State* L) {
    if (lua_gettop(L) == 0)
        raiseError(L, "Spawn function requires 1 argument");
    if (!isCallable(L, 1))
        return 0;
    std::optional<log::Event> event = threadStart(L, "spawn", envOf(L).nextCallbackId, 1, -1);
    logThreadStart(L, event, 0);
    lua_settop(L, 1);
    uint32_t scope = 0;
    int nargs = 0;
    lua_State* co = prepareThread(L, 1, "spawn", &scope, &nargs, true);
    envOf(L).scheduler->spawnLegacy(co, 0);
    return 0;
}

int legacyDelay(lua_State* L) {
    if (lua_gettop(L) < 2)
        raiseError(L, "delay function requires 2 arguments");
    double seconds = lua_tonumber(L, 1);
    if (!isCallable(L, 2))
        return 0;
    std::optional<log::Event> event = threadStart(L, "delay", envOf(L).nextCallbackId, 2, seconds);
    logThreadStart(L, event, 0);
    lua_settop(L, 2);
    uint32_t scope = 0;
    int nargs = 0;
    lua_State* co = prepareThread(L, 2, "delay", &scope, &nargs, true);
    envOf(L).scheduler->spawnLegacy(co, seconds);
    return 0;
}

char kExecutorRequireKey;

// by Prostone
bool calledAsExecutorRequire(lua_State* L) {
    lua_Debug ar;
    if (!lua_getinfo(L, 0, "f", &ar))
        return false;
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kExecutorRequireKey);
    bool same = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    return same;
}

constexpr const char* kModuleFailed = "Requested module experienced an error while loading";

bool finishModule(lua_State* co, int status, const Instance* module, std::string& error) {
    lua_rawcheckstack(co, 3);
    lua_rawgetp(co, LUA_REGISTRYINDEX, &kModuleLoadingKey);
    lua_pushnil(co);
    lua_rawsetp(co, -2, const_cast<Instance*>(module));
    lua_pop(co, 1);
    if (status != LUA_OK) {
        error = kModuleFailed;
        return false;
    }
    if (lua_gettop(co) != 1) {
        error = "Module code did not return exactly one value";
        return false;
    }
    lua_rawgetp(co, LUA_REGISTRYINDEX, &kModuleCacheKey);
    lua_pushvalue(co, 1);
    lua_rawsetp(co, -2, const_cast<Instance*>(module));
    lua_pop(co, 1);
    return true;
}

int awaitModule(lua_State* L, lua_State* co) {
    if (!lua_isyieldable(L))
        raiseError(L, "attempt to yield across metamethod/C-call boundary");
    Env& env = envOf(L);
    lua_pushthread(L);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    env.scheduler->onFinish(co, [ref](lua_State* done, int status) {
        Env& env = envOf(done);
        lua_rawcheckstack(env.L, 1);
        lua_getref(env.L, ref);
        lua_State* waiter = lua_tothread(env.L, -1);
        if (waiter) {
            bool ok = status == LUA_OK && lua_gettop(done) == 1;
            lua_rawcheckstack(waiter, 3);
            lua_pushboolean(waiter, ok);
            if (ok) {
                lua_rawcheckstack(done, 1);
                lua_pushvalue(done, 1);
                lua_xmove(done, waiter, 1);
            } else {
                lua_pushstring(waiter, status == LUA_OK ? "Module code did not return exactly one value" : kModuleFailed);
            }
            env.scheduler->wake(waiter, 2);
        }
        lua_pop(env.L, 1);
        lua_unref(env.L, ref);
    });
    lua_settop(L, 0);
    return env.scheduler->yieldExternal(L);
}

// made by Prostone - leakd.fr
int requireResumed(lua_State* L, int) {
    if (!lua_toboolean(L, -2))
        raiseError(L, lua_tostring(L, -1));
    return 1;
}

InstanceRef moduleAt(lua_State* L, const std::string& path) {
    const std::string failed = "error requiring \"" + path + "\": ";
    std::string rest = path;
    std::replace(rest.begin(), rest.end(), '\\', '/');
    std::string alias = rest.starts_with('@') ? rest.substr(1, rest.find('/') - 1) : std::string();
    std::transform(alias.begin(), alias.end(), alias.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (alias.empty() && !rest.starts_with("./") && !rest.starts_with("../") && rest != "." && rest != ".." && !rest.starts_with('@'))
        raiseError(L, failed + "require path must start with a valid prefix: ./, ../, or @");
    if (alias == "rbx")
        raiseError(L, "Unsupported rbx library '" + rest.substr(std::min<size_t>(rest.size(), 5)) + "'");
    InstanceRef at = threadInfo(L).script;
    if (!at)
        raiseError(L, failed + "could not reset to requiring context");
    if (alias.empty()) {
        at = at->parent.lock();
        if (!at)
            raiseError(L, failed + "could not get parent of requiring context");
    } else {
        if (alias == "game")
            at = envOf(L).game;
        else if (alias != "self")
            raiseError(L, failed + "could not resolve alias \"" + alias + "\"");
        rest = rest.find('/') == std::string::npos ? std::string() : rest.substr(rest.find('/') + 1);
    }
    std::string before;
    std::istringstream parts(rest);
    for (std::string part; std::getline(parts, part, '/');) {
        if (part.empty() || part == ".")
            continue;
        if (part == "..") {
            at = at->parent.lock();
            if (!at)
                raiseError(L, failed + "could not get parent of " + (before.empty() ? "requiring context" : "component \"" + before + "\""));
        } else {
            const auto named = [&](const InstanceRef& child) { return child->name == part; };
            const auto count = std::count_if(at->children.begin(), at->children.end(), named);
            if (count != 1)
                raiseError(L, failed + "could not resolve child component \"" + part + "\"" + (count ? " (ambiguous)" : ""));
            at = *std::find_if(at->children.begin(), at->children.end(), named);
        }
        before = part;
    }
    if (!at->isA("ModuleScript"))
        raiseError(L, failed + "no module present at resolved path");
    return at;
}

// LeakD Env Logger
int requireModule(lua_State* L) {
    const bool executors = calledAsExecutorRequire(L);
    if (lua_type(L, 1) == LUA_TSTRING && !executors) {
        pushInstance(L, moduleAt(L, lua_tostring(L, 1)));
        lua_replace(L, 1);
    }
    if (lua_type(L, 1) == LUA_TNUMBER && !executors) {
        size_t len = 0;
        const char* id = luaL_tolstring(L, 1, &len);
        raiseError(L, std::string("require(assetId) cannot be called from a client.  assetId = ") + id);
    }
    InstanceRef module = toInstance(L, 1);
    if (module && suppose::isSupposed(*module) && suppose::moduleValue(L, module))
        return 1;
    if (!module || !module->isA("ModuleScript")) {
        if (toInstance(L, 1) && executors)
            raiseError(L, std::string("invalid argument #1 to 'require' (ModuleScript expected, got ") + toInstance(L, 1)->cls->name + ")");
        if (!toInstance(L, 1) && executors) {
            if (lua_isnone(L, 1))
                luaL_error(L, "missing argument #1 (Instance expected)");
            luaL_typeerrorL(L, 1, "Instance");
        }
        raiseError(L, "Attempted to call require with invalid argument(s).");
    }
    if (gameModuleValue && gameModuleValue(L, module)) {
        if (!calledAsExecutorRequire(L) && threadInfo(L).identity >= 6)
            raiseError(L, "Cannot require a non-RobloxScript module from a RobloxScript");
        return 1;
    }
    if (!envOf(L).scriptsRun() && suppose::moduleValue(L, module))
        return 1;
    if (!envOf(L).scriptsRun()) {
        if (!calledAsExecutorRequire(L) && threadInfo(L).identity >= 6)
            raiseError(L, "Cannot require a non-RobloxScript module from a RobloxScript");
        raiseError(L, "Requested module experienced an error while loading");
    }
    lua_settop(L, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kModuleCacheKey);
    lua_rawgetp(L, 2, module.get());
    if (!lua_isnil(L, -1))
        return 1;
    lua_pop(L, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kModuleLoadingKey);
    lua_rawgetp(L, -1, module.get());
    if (lua_State* loading = lua_tothread(L, -1); loading && lua_costatus(L, loading) == LUA_COSUS)
        return awaitModule(L, loading);
    lua_pop(L, 2);

// by LeakD
    Variant sourceValue = getProperty(*module, "Source");
    const std::string* source = std::get_if<std::string>(&sourceValue);
    lua_State* co = envOf(L).newScriptThread(L, threadInfo(L).identity);
    threadInfo(co).script = module;
    lua_newtable(co);
    pushInstance(co, module);
    lua_setfield(co, -2, "script");
    lua_newtable(co);
    lua_pushvalue(co, LUA_GLOBALSINDEX);
    lua_setfield(co, -2, "__index");
    lua_pushliteral(co, "The metatable is locked");
    lua_setfield(co, -2, "__metatable");
    lua_setmetatable(co, -2);
    lua_replace(co, LUA_GLOBALSINDEX);
    std::string error;
    bool compiled = compileAndLoad(co, "=" + module->fullName(), source ? *source : std::string(), 0, error);
    if (source)
        codeLoaded(L, "require", module->fullName(), *source, compiled ? co : nullptr, error);
    if (!compiled) {
        reportUncaughtError(envOf(L), co);
        raiseError(L, "Requested module experienced an error while loading");
    }
    int status = lua_resume(co, L, 0);
    if (status == LUA_YIELD) {
        lua_rawgetp(L, LUA_REGISTRYINDEX, &kModuleLoadingKey);
        lua_pushvalue(L, 3);
        lua_rawsetp(L, -2, module.get());
        lua_pop(L, 1);
        envOf(L).scheduler->onFinish(co, [module](lua_State* done, int status) {
            std::string error;
            finishModule(done, status, module.get(), error);
        });
        return awaitModule(L, co);
    }
    if (status != LUA_OK)
        reportUncaughtError(envOf(L), co);
    if (!finishModule(co, status, module.get(), error))
        raiseError(L, error);
    lua_xmove(co, L, 1);
    return 1;
}

int globalVersion(lua_State* L) {
    lua_pushstring(L, api::robloxVersion());
    return 1;
}

// Discord: prostone_hel - leakd.fr
int globalPrintidentity(lua_State* L) {
    const char* label = luaL_optstring(L, 1, "Current identity is");
    log::Event e;
    e.kind = log::Kind::Output;
    e.target = "print";
    e.message = std::string(label) + " " + std::to_string(threadInfo(L).identity);
    services::logMessage(L, e.message, 0);
    logEvent(L, std::move(e));
    return 0;
}

int globalStats(lua_State* L) {
    pushInstance(L, services::getService(envOf(L), "Stats"));
    return 1;
}

int globalSettings(lua_State* L) {
    if (!canAccess(L, api::Security::Plugin))
        raiseError(L, "The current thread cannot call 'settings' (lacking capability Plugin)");
    pushInstance(L, services::settingsObject(envOf(L)));
    return 1;
}

int globalUserSettings(lua_State* L) {
    pushInstance(L, services::userSettingsObject(envOf(L)));
    return 1;
}

int globalPluginManager(lua_State* L) {
    if (!canAccess(L, api::Security::Plugin))
        raiseError(L, "The current thread cannot call 'PluginManager' (lacking capability Plugin)");
    lua_pushnil(L);
    return 1;
}

int globalLoadstring(lua_State* L) {
    raiseError(L, "loadstring() is not available");
}

bool creatable(lua_State* L, const api::Class& cls) {
    static constexpr std::string_view internal[] = {"CustomLog", "FollowRotationBoneBehavior", "FollowTwistBoneBehavior", "NavigationGenerator",
        "NavigationLink", "NavigationMeshConfiguration", "NavigationModifier", "RealtimeMedia"};
    static constexpr std::string_view refused[] = {"Annotation", "WorkspaceAnnotation", "Breakpoint", "ExplorerFilter", "ReflectionMetadata",
        "ReflectionMetadataCallbacks", "ReflectionMetadataClasses", "ReflectionMetadataEnums", "ReflectionMetadataEvents",
        "ReflectionMetadataFunctions", "ReflectionMetadataClass", "ReflectionMetadataEnum", "ReflectionMetadataEnumItem",
        "ReflectionMetadataMember", "ReflectionMetadataProperties", "ReflectionMetadataYieldFunctions", "StudioAttachment", "StudioCallout"};
    static constexpr std::string_view made[] = {"PluginAction", "StateMachineDefinition"};
    const std::string_view name = cls.name;
    auto in = [&](const auto& list) { return std::find(std::begin(list), std::end(list), name) != std::end(list); };
    if (in(internal))
        raiseError(L, "The current thread cannot create '" + std::string(name) + "' (lacking capability InternalTest)");
    if (name == "InternalSyncItem")
        raiseError(L, "Internal Permission is required for this feature.");
    if (name == "AuroraScript")
        raiseError(L, "This type can not be instantiated");
    return in(made) || (!in(refused) && !(cls.flags & api::kNotCreatable));
}

// by LeakD - leakd.fr
int instanceNew(lua_State* L) {
    size_t len = 0;
    const char* name = luaL_checklstring(L, 1, &len);
    len = std::string_view(name, len).substr(0, std::string_view(name, len).find('\0')).size();
    const api::Class* cls = api::findClass(std::string_view(name, len));
    if (!cls || !creatable(L, *cls))
        raiseError(L, "Unable to create an Instance of type \"" + std::string(name, len) + "\"");
    InstanceRef parent;
    if (!lua_isnoneornil(L, 2)) {
        parent = toInstance(L, 2);
        if (!parent)
            luaL_typeerrorL(L, 2, "Instance");
    }
    Env& env = envOf(L);
    constexpr size_t kReserve = 256 * 1024;
    if (!fitsMemory(L, env, kReserve))
        raiseError(L, "not enough memory");
    InstanceRef inst = createInstance(env, cls->name);
    services::initialiseInstance(env, inst);
    if (parent)
        setParent(L, inst, parent);
    pushInstance(L, inst);
    return 1;
}

int instanceFromExisting(lua_State* L) {
    InstanceRef source = checkInstance(L, 1);
    if (!creatable(L, *source->cls))
        raiseError(L, "Unable to create an Instance of type \"" + std::string(source->cls->name) + "\"");
    pushInstance(L, services::copyAlone(L, *source));
    return 1;
}

int debugProfileBegin(lua_State* L) {
    if (lua_isnone(L, 1))
        raiseError(L, "debug.profilebegin(string) parameter must be string, got an unexpected type. Not opening profile block.");
    luaL_checkstring(L, 1);
    return 0;
}
int debugProfileEnd(lua_State*) {
    return 0;
}
int debugUnverified(lua_State*) {
    return 0;
}
int debugDumpCodeSize(lua_State* L) {
    raiseError(L, "dumpcodesize can only be called from CommandBar");
}
int debugDumpHeap(lua_State* L) {
    raiseError(L, "debug.dumpheap is not enabled.");
}
int debugDumpRefs(lua_State* L) {
    raiseError(L, "debug.dumprefs is not enabled.");
}
int debugLoadModule(lua_State* L) {
    raiseError(L, "debug.loadmodule is not enabled.");
}
int debugTraceRefs(lua_State* L) {
    raiseError(L, "debug.tracerefs is not enabled.");
}

// leakd.fr
std::string defaultCategory(const Env& env) {
    return env.config.context == "localscript" ? env.mainChunk.substr(env.mainChunk.rfind('.') + 1) : std::string();
}

void pushMemoryCategory(lua_State* L) {
    const std::vector<std::string>& names = envOf(L).memoryCategories;
    const int named = L->activememcat - (kInternalMemcat + 1);
    const std::string name = named >= 0 && named < int(names.size()) ? names[size_t(named)] : defaultCategory(envOf(L));
    lua_pushlstring(L, name.data(), name.size());
}
int debugGetMemoryCategory(lua_State* L) {
    pushMemoryCategory(L);
    return 1;
}
int debugSetMemoryCategory(lua_State* L) {
    size_t size = 0;
    const char* text = luaL_checklstring(L, 1, &size);
    const std::string name(text, size);
    pushMemoryCategory(L);
    std::vector<std::string>& names = envOf(L).memoryCategories;
    auto at = std::find(names.begin(), names.end(), name);
    if (name == defaultCategory(envOf(L))) {
        lua_setmemcat(L, 0);
    } else if (at != names.end() || names.size() < size_t(LUA_MEMORY_CATEGORIES - kInternalMemcat - 1)) {
        lua_setmemcat(L, kInternalMemcat + 1 + int(at - names.begin()));
        if (at == names.end())
            names.push_back(name);
    } else {
        lua_setmemcat(L, 0);
    }
    return 1;
}
int debugResetMemoryCategory(lua_State* L) {
    if (envOf(L).config.context != "executor")
        lua_setmemcat(L, 0);
    return 0;
}

void setGlobal(lua_State* L, const char* name, lua_CFunction fn, lua_Continuation cont = nullptr, const char* logName = nullptr,
    const char* debugName = nullptr) {
    pushApiFunction(L, logName ? logName : name, debugName ? debugName : name, fn, cont);
    lua_setglobal(L, name);
}

void setField(lua_State* L, const char* logName, const char* name, lua_CFunction fn, lua_Continuation cont = nullptr) {
    setApiFunction(L, -1, logName, name, fn, cont);
}

// by Prostone
void setPlain(lua_State* L, const char* name, lua_CFunction fn) {
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, -2, name);
}

}

void openGlobals(Env& env) {
    lua_State* L = env.L;

    setGlobal(L, "print", globalPrint);
    setGlobal(L, "warn", globalWarn);
    setGlobal(L, "tick", globalTick);
    setGlobal(L, "time", globalTime);
    setGlobal(L, "elapsedTime", globalElapsedTime);
    setGlobal(L, "ElapsedTime", globalElapsedTime, nullptr, "ElapsedTime", "ElapsedTime");
    setGlobal(L, "wait", legacyWait, resumedLegacy);
    setGlobal(L, "Wait", legacyWait, resumedLegacy, "Wait", "Wait");
    setGlobal(L, "spawn", legacySpawn);
    setGlobal(L, "Spawn", legacySpawn, nullptr, "Spawn", "Spawn");
    setGlobal(L, "delay", legacyDelay);
    setGlobal(L, "Delay", legacyDelay, nullptr, "Delay", "Delay");
    setGlobal(L, "require", requireModule, requireResumed);
    setGlobal(L, "version", globalVersion);
    setGlobal(L, "Version", globalVersion, nullptr, "Version", "Version");
    setGlobal(L, "printidentity", globalPrintidentity);
    setGlobal(L, "stats", globalStats);
    setGlobal(L, "Stats", globalStats, nullptr, "Stats", "Stats");
    setGlobal(L, "settings", globalSettings);
    setGlobal(L, "UserSettings", globalUserSettings);
    setGlobal(L, "PluginManager", globalPluginManager);
    setGlobal(L, "loadstring", globalLoadstring);
    lua_pushcfunction(L, globalGcinfo, "gcinfo");
    lua_setglobal(L, "gcinfo");
    lua_pushcfunction(L, globalCollectgarbage, "collectgarbage");
    lua_setglobal(L, "collectgarbage");
    lua_getglobal(L, "pcall");
    lua_setglobal(L, "ypcall");

    lua_newtable(L);
    setField(L, "task.spawn", "spawn", taskSpawn);
    setField(L, "task.defer", "defer", taskDefer);
    setField(L, "task.delay", "delay", taskDelay);
    setField(L, "task.wait", "wait", taskWait, resumedElapsed);
    setField(L, "task.cancel", "cancel", taskCancel);
    setField(L, "task.desynchronize", "desynchronize", taskDesynchronize);
    setField(L, "task.synchronize", "synchronize", taskSynchronize);
    lua_setreadonly(L, -1, true);
    lua_setglobal(L, "task");

// made by Prostone - leakd.fr
    lua_newtable(L);
    setField(L, "Instance.new", "new", instanceNew);
    setField(L, "Instance.fromExisting", "fromExisting", instanceFromExisting);
    lua_setreadonly(L, -1, true);
    lua_setglobal(L, "Instance");

    lua_getglobal(L, "os");
    lua_setreadonly(L, -1, false);
    lua_pushcfunction(L, osClock, "clock");
    lua_setfield(L, -2, "clock");
    lua_getfield(L, -1, "time");
    lua_pushcclosure(L, osTime, "time", 1);
    lua_setfield(L, -2, "time");
    lua_getfield(L, -1, "date");
    lua_pushcclosure(L, osDate, "date", 1);
    lua_setfield(L, -2, "date");
    lua_pop(L, 1);

    lua_getglobal(L, "debug");
    lua_setreadonly(L, -1, false);
    setPlain(L, "profilebegin", debugProfileBegin);
    setPlain(L, "profileend", debugProfileEnd);
    setPlain(L, "getmemorycategory", debugGetMemoryCategory);
    setPlain(L, "setmemorycategory", debugSetMemoryCategory);
    setPlain(L, "resetmemorycategory", debugResetMemoryCategory);
    static constexpr std::pair<const char*, lua_CFunction> kRefused[] = {{"dumpcodesize", debugDumpCodeSize},
        {"dumpheap", debugDumpHeap}, {"dumprefs", debugDumpRefs}, {"loadmodule", debugLoadModule}, {"tracerefs", debugTraceRefs}};
    for (const auto& [name, fn] : kRefused)
        setPlain(L, name, fn);
    lua_pop(L, 1);

    lua_newtable(L);
    lua_setglobal(L, "shared");
    lua_newtable(L);
    lua_setglobal(L, "_G");

    pushInstance(L, env.game);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "game");
    lua_setglobal(L, "Game");
    pushInstance(L, services::getService(env, "Workspace"));
    lua_pushvalue(L, -1);
    lua_setglobal(L, "workspace");
    lua_setglobal(L, "Workspace");

// LeakD Env Logger
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kModuleCacheKey);
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kModuleLoadingKey);

    openRobloxUtf8(L);

    for (int i = 0; i < 9; ++i) {
        lua_newuserdata(L, 0);
        lua_pushcfunction(L, debugUnverified, "");
        lua_rawset(L, LUA_GLOBALSINDEX);
    }

    for (const char* lib : {"bit32", "buffer", "coroutine", "debug", "math", "os", "string", "table", "utf8", "vector"}) {
        lua_getglobal(L, lib);
        if (lua_istable(L, -1))
            lua_setreadonly(L, -1, true);
        lua_pop(L, 1);
    }
    lua_pushliteral(L, "");
    if (lua_getmetatable(L, -1)) {
        lua_pushliteral(L, "The metatable is locked");
        lua_setfield(L, -2, "__metatable");
        lua_setreadonly(L, -1, true);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

int executorGetfenv(lua_State* L) {
    if (lua_isfunction(L, 1)) {
        lua_pushvalue(L, 1);
    } else {
        lua_Debug ar;
        int level = luaL_optinteger(L, 1, 1);
        luaL_argcheck(L, level >= 0, 1, "level must be non-negative");
        if (frames::getinfoRunning(L, level, "f", &ar) == 0)
            luaL_argerror(L, 1, "invalid level");
        if (lua_isnil(L, -1))
            luaL_error(L, "no function environment for tail call at level %d", level);
    }
    if (lua_iscfunction(L, -1))
        lua_pushvalue(L, LUA_GLOBALSINDEX);
    else
        lua_getfenv(L, -1);
    lua_setsafeenv(L, -1, false);
    return 1;
}

// by LeakD
void openExecutorOutput(Env& env, int idx) {
    lua_State* L = env.L;
    setApiFunction(L, idx, "print", "print", executorPrint);
    setApiFunction(L, idx, "warn", "warn", executorWarn);
    idx = lua_absindex(L, idx);
    setApiFunction(L, idx, "require", "require", requireModule, requireResumed);
    lua_getfield(L, idx, "require");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kExecutorRequireKey);
    lua_pushcfunction(L, executorGetfenv, "getfenv");
    lua_setfield(L, idx, "getfenv");
}

void openEngine(Env& env) {
    openInstances(env.L);
    openSignals(env.L);
    openDataModel(env);
    openGlobals(env);
    openServices(env);
}

}
