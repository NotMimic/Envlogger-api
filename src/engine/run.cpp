// LeakD Env Logger - by Prostone - leakd.fr
#include "core/own.h"
#include "core/stack_frames.h"
#include "datatypes/datatypes.h"
#include "engine/engine.h"
#include "engine/effort.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/operations.h"
#include "engine/person.h"
#include "engine/scheduler.h"
#include "engine/stuck.h"
#include "engine/suppose.h"
#include "engine/services/hashes.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <exception>
#include <new>
#include <string>
#include <string_view>

namespace rbx {

void watchKeys();

const char* const kExecutorChunkName =
    "\xe2\x81\xa0\xe2\x80\x8d\xe2\x80\x8b\xe2\x81\xa0\xe2\x80\x8b\xe2\x81\xa0\xe2\x81\xa0\xe2\x80\x8c"
    "\xe2\x80\x8d\xe2\x80\x8b\xe2\x80\x8b\xe2\x80\x8c\xe2\x81\xa0\xe2\x80\x8d\xe2\x80\x8c\xe2\x80\x8d";

[[noreturn]] void raiseError(lua_State* L, const std::string& message) {
    lua_rawcheckstack(L, 1);
    lua_pushlstring(L, message.data(), message.size());
    lua_error(L);
}

std::string stackTrace(lua_State* co) {
    std::string out;
    lua_Debug ar;
    for (int level = 0; level < 64 && frames::getinfo(co, level, "sln", &ar); ++level) {
        if (!ar.what || std::string(ar.what) == "C")
            continue;
        out += "Script '" + std::string(ar.short_src) + "', Line " + std::to_string(ar.currentline);
        if (ar.name)
            out += std::string(" - function ") + ar.name;
        out += '\n';
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
std::string errorObjectText(lua_State* co) {
    if (lua_gettop(co) > 0 && (lua_type(co, -1) == LUA_TSTRING || lua_type(co, -1) == LUA_TNUMBER)) {
        size_t len = 0;
        const char* s = lua_tolstring(co, -1, &len);
        return std::string(s, len);
    }
    return "Error occurred, no output from Luau.";
}

void reportUncaughtError(Env& env, lua_State* co, const char* caller) {
    if (std::exchange(stuck::gLeaving, false)) {
        stuck::gLeft = co;
        return;
    }
    std::string message = errorObjectText(co);
    std::string trace = stackTrace(co);
    log::Event e;
    e.kind = log::Kind::Error;
    e.seq = env.nextSeq++;
    e.message = message;
    if (lua_gettop(co) > 0)
        e.args.push_back(log::capture(co, -1));
    if (!trace.empty())
        e.results.push_back(log::captureString(trace.data(), trace.size()));
    if (env.observer)
        env.observer->raised(co, message);
    if (env.operations)
        operations::raised(env, co);
    suppose::raised(co, message);
    logEvent(co, std::move(e));
    const InstanceRef& script = threadInfo(co).script;
    if (script || env.config.context != "executor") {
        if (caller)
            services::logMessage(env.L, caller + message, 3);
        services::scriptError(env.L, message, trace, script);
    }
}

namespace {

void giveGlobals(Env& env, lua_State* co, bool localScript) {
    if (env.config.globals.empty())
        return;
    std::string names;
    for (const auto& [name, value] : env.config.globals) {
        const size_t dot = name.find('.');
        if (dot != std::string::npos)
            lua_getglobal(co, name.substr(0, dot).c_str());
        else if (localScript)
            lua_pushvalue(co, LUA_GLOBALSINDEX);
        else
            lua_getref(co, env.genvRef);
        services::pushJson(co, value);
        lua_rawsetfield(co, -2, name.c_str() + (dot == std::string::npos ? 0 : dot + 1));
        lua_pop(co, 1);
        names += (names.empty() ? "" : ", ") + name;
    }
    log::Event e;
    e.kind = log::Kind::Hint;
    e.message = "set before the script (--global): " + names;
    logEvent(co, std::move(e));
}

// by LeakD - leakd.fr
void describeSource(log::Event& start, std::string_view source) {
    auto say = [&](std::string text) {
        log::Value value;
        value.type = log::Value::Type::String;
        value.text = std::move(text);
        start.args.push_back(std::move(value));
    };
    const size_t breaks = size_t(std::count(source.begin(), source.end(), '\n'));
    const size_t lines = breaks + (source.empty() || source.back() == '\n' ? 0 : 1);
    say(std::to_string(source.size()) + (source.size() == 1 ? " byte" : " bytes"));
    say(std::to_string(lines) + (lines == 1 ? " line" : " lines"));
    std::string digest = "sha256 ";
    for (unsigned char c : services::hashes::sha256(source).substr(0, 8)) {
        digest += "0123456789abcdef"[c >> 4];
        digest += "0123456789abcdef"[c & 15];
    }
    say(digest);
    constexpr std::string_view kLost = "\xef\xbf\xbd";
    size_t lost = 0;
    for (size_t at = source.find(kLost); at != std::string_view::npos; at = source.find(kLost, at + kLost.size()))
        ++lost;
    if (lost)
        say(std::to_string(lost) + " U+FFFD (bytes lost when it was opened as text)");
}

bool runToEnd(Env& env, const std::string& source) {
    lua_State* L = env.L;
    log::Event start;
    start.kind = log::Kind::Start;
    start.message = own::shown(env.config.scriptPath);
    describeSource(start, source);
    logEvent(L, std::move(start));
    suppose::announce(env);
    watchKeys();
    const bool windows = !env.observer || !env.observer->brief();

    if (!env.config.hookOps.empty())
        operations::start(env);
    env.firstScriptInstance = env.nextInstanceId;
    if (windows)
        person::watch(env);
    bool localScript = env.config.context == "localscript";
    std::string chunkName = env.config.chunkName;
    if (chunkName.empty())
        chunkName = localScript ? "Script" : kExecutorChunkName;
    lua_State* co = localScript ? lua_newthread(L) : env.newScriptThread(L, env.config.threadIdentity);
    if (localScript) {
        threadInfo(co).identity = 2;
        InstanceRef script = createInstance(env, "LocalScript");
        threadInfo(co).script = script;
        script->name = chunkName.substr(chunkName.find_last_of('.') + 1);
        InstanceRef players = services::getService(env, "Players");
        InstanceRef player = players ? players->findFirstChildOfClass("Player") : nullptr;
        InstanceRef scripts = player ? player->findFirstChild("PlayerScripts") : nullptr;
        if (scripts) {
            setParent(nullptr, script, scripts);
            chunkName = script->fullName();
        }
        lua_newtable(co);
        pushInstance(co, script);
        lua_setfield(co, -2, "script");
        lua_getglobal(co, "_G");
        lua_setfield(co, -2, "_G");
        lua_getglobal(co, "shared");
        lua_setfield(co, -2, "shared");
        lua_newtable(co);
        lua_pushvalue(co, LUA_GLOBALSINDEX);
        lua_setfield(co, -2, "__index");
        lua_pushliteral(co, "The metatable is locked");
        lua_setfield(co, -2, "__metatable");
        lua_setreadonly(co, -1, true);
        lua_setmetatable(co, -2);
        lua_replace(co, LUA_GLOBALSINDEX);
    }

// leakd.fr
    giveGlobals(env, co, localScript);
    const bool brief = env.observer && env.observer->brief();
    if (!brief)
        startWriteTracking(env);
    std::string error;
    std::set<std::string, std::less<>> compiled;
    env.mainChunk = chunkName;
    bool ok = compileAndLoad(co, (env.config.context == "executor" ? "@" : "=") + chunkName, source, 0, error);
    codeLoaded(co, "input", chunkName, source, ok ? co : nullptr, error);
    if (!ok) {
        log::Event e;
        e.kind = log::Kind::Error;
        e.seq = env.nextSeq++;
        e.message = error;
        logEvent(co, std::move(e));
    } else {
        if (!brief)
            compiled = heapStrings(L);
        stuck::gLeft = nullptr;
        env.scheduler->resume(co, L, 0);
        env.scheduler->run();
        if (const std::string& why = env.scheduler->endedWhy(); !why.empty()) {
            log::Event early;
            early.kind = log::Kind::Hint;
            early.message = "ended here: " + why + " (--sim-time SECONDS for longer)";
            logEvent(co, std::move(early));
        }
        ok = lua_status(co) == LUA_OK || lua_status(co) == LUA_YIELD || lua_status(co) == LUA_BREAK || stuck::gLeft == co || (env.observer && env.observer->ended());
        if (env.config.context == "studio" && lua_status(co) == LUA_OK && lua_gettop(co) >= 1 && lua_type(co, 1) == LUA_TSTRING) {
            log::Event result;
            result.kind = log::Kind::Output;
            result.target = "return";
            size_t size = 0;
            const char* text = lua_tolstring(co, 1, &size);
            result.message.assign(text, size);
            logEvent(co, std::move(result));
        }
    }
    if (env.config.exploreCallbacks && !env.expired() && !suppose::enough(env)) {
        exploreCallbacks(env);
        env.scheduler->setQuiet(2);
        env.scheduler->explored();
        env.scheduler->run();
    }
    env.scheduler->settle();
    if (env.operations)
        operations::finish(env);
    if (!compiled.empty())
        reportDecodedStrings(L, compiled);
    if (windows)
        person::show(env);
    log::Event end;
    end.kind = log::Kind::End;
    const std::string hung = env.observer && env.observer->ended() ? std::string() : env.scheduler->hung();
    ok = ok && hung.empty();
    if (env.observer)
        end.message = env.observer->ending(ok);
    if (!hung.empty() && !env.expired())
        end.message = "stopped: " + hung;
    if (end.message.empty())
        end.message = env.memorySpent ? "stopped: memory limit" : env.hostMemoryEnded ? "stopped: no memory left" : !env.expired() ? "done" : effort::over() ? "stopped: time limit" : "stopped: real time limit (the machine was busy)";
    logEvent(L, std::move(end));
    env.log.flush();
    return ok;
}

// by Prostone
}

bool runScript(Env& env, const std::string& source) {
    int top = lua_gettop(env.L);
    std::string what;
    try {
        bool ok = runToEnd(env, source);
        lua_settop(env.L, top);
        return ok;
    } catch (const std::bad_alloc&) {
        what = "not enough memory";
    } catch (const std::exception& e) {
        what = e.what();
        constexpr std::string_view prefix = "lua_exception: ";
        if (what.starts_with(prefix))
            what.erase(0, prefix.size());
    }
    env.stopRequested = true;
    try {
        double time = env.scheduler->time();
        log::Event limit;
        limit.kind = log::Kind::Limit;
        limit.time = time;
        limit.message = "the environment had to stop the run: " + what;
        env.log.emit(std::move(limit));
        log::Event end;
        end.kind = log::Kind::End;
        end.time = time;
        end.message = "stopped: " + what;
        env.log.emit(std::move(end));
    } catch (const std::exception&) {
    }
    env.log.flush();
    return false;
}

}
