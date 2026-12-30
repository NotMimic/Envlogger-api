// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/binding.h"

#include "engine/engine.h"

#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"

#include "lua.h"
#include "lualib.h"
#include "ldebug.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <deque>
#include <exception>
#include <functional>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace rbx {
std::string errorText(lua_State* L) {
    if (std::current_exception()) {
        try {
            throw;
        } catch (const std::exception& e) {
            if (std::string_view(e.what()) == "lua_exception: " LUA_MEMERRMSG)
                return LUA_MEMERRMSG;
        } catch (...) {
        }
    }
    if (lua_gettop(L) == 0)
        return {};
    size_t len = 0;
    if (lua_type(L, -1) == LUA_TSTRING) {
        const char* s = lua_tolstring(L, -1, &len);
        constexpr size_t kLogged = 4096;
        return len <= kLogged ? std::string(s, len) : std::string(s, kLogged) + "...";
    }
    return log::capture(L, -1).text;
}

// by LeakD - leakd.fr
std::string raisedText(lua_State* L) {
    if (lua_gettop(L) == 0)
        return {};
    log::Value value = log::capture(L, -1);
    if (value.type == log::Value::Type::String)
        return value.str;
    if (value.type == log::Value::Type::Number)
        return value.text;
    log::Event e;
    e.kind = log::Kind::Error;
    e.args.push_back(value);
    std::string line = log::formatLine(e);
    size_t at = line.find("ERROR ");
    return at == std::string::npos ? value.text : line.substr(at + 6);
}

namespace {

struct Described : ApiDesc {
    bool inside = false;
    Looks looks = Looks::No;
};
std::deque<Described>& descriptors() {
    static std::deque<Described> list;
    return list;
}
struct SameApi {
    size_t operator()(const ApiDesc* d) const {
        size_t hash = std::hash<std::string_view>{}(d->logName);
        for (const size_t part : {std::hash<std::string_view>{}(d->debugName), std::hash<lua_CFunction>{}(d->fn), std::hash<const void*>{}(d->signature)})
            hash = hash * 1099511628211ull ^ part;
        return hash;
    }
    bool operator()(const ApiDesc* a, const ApiDesc* b) const {
        return a->fn == b->fn && a->cont == b->cont && a->isMethod == b->isMethod && a->className == b->className && a->signature == b->signature &&
               a->restricted == b->restricted && std::string_view(a->logName) == b->logName && std::string_view(a->debugName) == b->debugName;
    }
};
const Described& described(const ApiDesc& desc) { return static_cast<const Described&>(desc); }

bool looksInside(const ApiDesc& desc) {
    static constexpr std::string_view names[] = {"getconstants", "getconstant", "setconstant", "getupvalues",
        "getupvalue", "setupvalue", "getprotos", "getproto", "getfunctionhash", "dumpbytecode", "filtergc", "getinfo",
        "setname", "setinfo"};
    return std::find(std::begin(names), std::end(names), std::string_view(desc.debugName)) != std::end(names);
}

// leakd.fr
log::Value argument(lua_State* L, int idx, bool described) {
    return described ? log::captureDescribed(L, idx) : log::capture(L, idx);
}

const ApiDesc* descriptorOf(lua_State* L) {
    return static_cast<const ApiDesc*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
}

log::Event makeCall(lua_State* L, const ApiDesc& desc) {
    log::Event e;
    e.kind = log::Kind::Call;
    e.seq = envOf(L).nextSeq++;
    e.member = desc.debugName;
    int top = lua_gettop(L);
    int first = 1;
    if (desc.isMethod && top >= 1) {
        e.receiver = log::capture(L, 1);
        const std::string_view name = desc.debugName;
        e.target.reserve(e.receiver.text.size() + 1 + name.size());
        e.target += e.receiver.text;
        e.target += ':';
        e.target += name;
        first = 2;
    } else {
        e.target = desc.logName;
    }
    int limit = std::min(top, first + 63);
    const bool inside = described(desc).inside;
    if (limit >= first)
        e.args.reserve(size_t(limit - first + 1));
    for (int i = first; i <= limit; ++i)
        e.args.push_back(argument(L, i, inside));
    return e;
}

void addResults(lua_State* L, log::Event& e, int n, bool inside) {
    int top = lua_gettop(L);
    if (n > 0)
        e.results.reserve(size_t(std::min(n, 32)));
    for (int i = top - n + 1; i <= top && int(e.results.size()) < 32; ++i)
        if (i >= 1)
            e.results.push_back(argument(L, i, inside));
}

int apiTrampoline(lua_State* L) {
    return invokeApi(L, *descriptorOf(L));
}

// by Prostone
int finishCall(lua_State* L, const ApiDesc& desc, log::Event&& e, bool logged, int n) {
    Env& env = envOf(L);
    if (n >= 0) {
        if (logged) {
            Recording recording(env);
            addResults(L, e, n, described(desc).inside);
            logEvent(L, std::move(e));
        }
        return n;
    }
    if (logged) {
        log::Event call = e;
        ThreadInfo& info = threadInfo(L);
        call.detached = info.coroutine && !info.apart;
        const uint32_t scope = call.scope ? call.scope : info.scope;
        const bool detached = call.detached;
        logEvent(L, std::move(call));
        if (detached)
            info.left = env.said.try_emplace(scope, 0).first->second;
    }
    if (desc.cont)
        threadInfo(L).yields.push_back(YieldFrame{&desc, logged, std::move(e), int(L->base - L->ci->base)});
    return n;
}

}

int invokeApi(lua_State* L, const ApiDesc& desc) {
    Env& env = envOf(L);
    const std::string refused = desc.restricted ? refusal(L, *desc.restricted, "call") : std::string();
    if (desc.isMethod && refused.empty())
        checkMethodSelf(L, desc);
    if (env.trackCalls)
        env.calledApis.insert(&desc);
    ThreadInfo& info = threadInfo(L);
    bool logged = env.log.enabled && !info.internal && !(info.game && info.gameHooks.empty()) && (!env.observer || env.observer->wants(desc.debugName));
    log::Event e;
    if (logged) {
        Recording recording(env);
        trackWrites(L);
        if (leftOut(env, info, described(desc).looks, desc.debugName)) {
            ++env.nextSeq;
            logged = false;
        } else {
            e = makeCall(L, desc);
        }
    }
    info.suppressLog = false;
    info.current = &desc;
    int n;
    try {
        if (!refused.empty())
            raiseError(L, refused);
        if (desc.signature)
            checkArguments(L, *desc.signature);
        n = desc.fn(L);
    } catch (...) {
        if (logged && !threadInfo(L).suppressLog) {
            e.failed = true;
            e.message = errorText(L);
            logEvent(L, std::move(e));
        }
        throw;
    }
    if (threadInfo(L).suppressLog) {
        threadInfo(L).suppressLog = false;
        logged = false;
    }
    return finishCall(L, desc, std::move(e), logged, n);
}

// made by Prostone - leakd.fr
bool answeredByExplorer(const lua_State* co);

int resumeApi(lua_State* L, int status) {
    ThreadInfo& info = threadInfo(L);
    if (info.yields.empty())
        raiseError(L, "attempt to resume a function that did not yield");
    YieldFrame frame = std::move(info.yields.back());
    info.yields.pop_back();
    if (const int laid = std::exchange(info.laid, 0)) {
        StkId to = L->base + frame.own;
        for (StkId from = to + laid; from < L->top; ++from, ++to)
            setobj2s(L, to, from);
        L->top = to;
    }
    frame.event.kind = log::Kind::Return;
    frame.event.args.clear();
    if (answeredByExplorer(L)) {
        frame.event.synthetic = true;
        frame.event.message = "not raised by the script";
    }
    uint32_t apart = 0;
    if (frame.logged && info.coroutine && !info.apart) {
        const auto said = envOf(L).said.find(info.scope);
        if (said != envOf(L).said.end() && said->second != info.left)
            frame.event.callbackId = apart = envOf(L).nextCallbackId++;
    }
    auto goOn = [&] {
        if (!apart)
            return;
        info.scope = apart;
        info.apart = true;
    };
    int n;
    try {
        n = frame.desc->cont(L, status);
    } catch (...) {
        if (frame.logged) {
            frame.event.failed = true;
            frame.event.message = errorText(L);
            logEvent(L, std::move(frame.event));
            goOn();
        }
        throw;
    }
    n = finishCall(L, *frame.desc, std::move(frame.event), frame.logged, n);
    goOn();
    return n;
}

// LeakD Env Logger
std::string apiName(const ApiDesc& desc) {
    if (desc.isMethod && desc.className)
        return std::string(desc.className) + ":" + desc.debugName;
    return desc.logName;
}

std::vector<std::string> apiInventory() {
    std::vector<std::string> out;
    for (const ApiDesc& d : descriptors())
        if (!d.isMethod)
            out.push_back(apiName(d));
    for (const std::string& name : registeredMethodNames())
        out.push_back(name);
    for (const char* name : {"RBXScriptSignal:Connect", "RBXScriptSignal:ConnectParallel", "RBXScriptSignal:Once",
             "RBXScriptSignal:Wait", "RBXScriptConnection:Disconnect"})
        out.push_back(name);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

const ApiDesc* describeApi(const char* logName, const char* debugName, lua_CFunction fn, lua_Continuation cont, bool isMethod,
    const char* className, const api::Member* signature, const api::Member* restricted) {
    static std::unordered_set<const ApiDesc*, SameApi, SameApi> known;
    const ApiDesc wanted{logName, debugName, fn, cont, isMethod, className, signature, restricted};
    if (const auto it = known.find(&wanted); it != known.end())
        return *it;
    Described& made = descriptors().emplace_back(Described{wanted});
    known.insert(&made);
    made.inside = looksInside(made);
    made.looks = looksOf(debugName);
    return &made;
}

void pushApi(lua_State* L, const ApiDesc* desc, int nup, const char* luaName) {
    lua_pushlightuserdata(L, const_cast<ApiDesc*>(desc));
    if (nup > 0)
        lua_insert(L, -(nup + 1));
    lua_pushcclosurek(L, apiTrampoline, luaName ? luaName : desc->debugName, nup + 1, desc->cont ? resumeApi : nullptr);
}

void pushApiFunction(lua_State* L, const char* logName, const char* debugName, lua_CFunction fn, lua_Continuation cont) {
    pushApi(L, describeApi(logName, debugName, fn, cont, false, nullptr), 0);
}

// by LeakD
void pushApiClosure(lua_State* L, const char* logName, const char* debugName, lua_CFunction fn, int nup, lua_Continuation cont) {
    pushApi(L, describeApi(logName, debugName, fn, cont, false, nullptr), nup);
}

int apiUpvalue(int n) {
    return lua_upvalueindex(n + 1);
}

void setApiFunction(lua_State* L, int tableIdx, const char* logName, const char* debugName, lua_CFunction fn, lua_Continuation cont) {
    tableIdx = lua_absindex(L, tableIdx);
    pushApiFunction(L, logName, debugName, fn, cont);
    lua_setfield(L, tableIdx, debugName);
}

void suppressCallLog(lua_State* L) {
    threadInfo(L).suppressLog = true;
}

}
