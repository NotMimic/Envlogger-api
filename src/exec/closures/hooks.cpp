// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "core/tags.h"
#include "datatypes/datatypes.h"
#include "engine/binding.h"
#include "engine/engine.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"
#include "engine/signal.h"
#include "exec/exec.h"

#include "Luau/BytecodeUtils.h"
#include "lua.h"
#include "lualib.h"

#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>

namespace rbx::exec::closures {
namespace {

constexpr const char* kStubTemplate = "(\"E\")(...) return (\"L\")((\"H\")(...))";
constexpr int kMaxLogged = 64;
constexpr size_t kMaxExplored = 200;

char kHookThreadsKey;

lua_CFunction gApiFunction = nullptr;

int hookContinuation(lua_State* L, int status);
void closeFrame(lua_State* L, Frame& frame, int firstResult, const std::string* error);
std::string topMessage(lua_State* L);

// by LeakD - leakd.fr
int depthOf(lua_State* L) {
    return int(L->ci - L->base_ci);
}

bool logging(lua_State* L) {
    return envOf(L).log.enabled && !threadInfo(L).internal;
}

bool brief(lua_State* L) {
    const CodeObserver* observer = envOf(L).observer.get();
    return observer && observer->brief();
}

log::Event describeCall(Env& env, const ThreadInfo& info, const Hook& hook, std::vector<log::Value> args, const std::string& method) {
    log::Event e;
    e.kind = log::Kind::Call;
    e.seq = env.nextSeq++;
    const std::string& meta = hook.metamethod;
    bool namecall = meta == "__namecall";
    bool access = meta == "__index" || meta == "__newindex";
    if (access && env.exploring && info.scope == 0) {
        e.target = "getrawmetatable(game)." + meta;
        e.member = meta;
        e.args = std::move(args);
        return e;
    }
    if (!args.empty() && (namecall || (access && args.size() > 1))) {
        e.receiver = std::move(args[0]);
        if (namecall) {
            e.member = method;
            e.args.assign(args.begin() + 1, args.end());
            e.target = e.receiver.text + ":" + e.member;
        } else {
            e.member = args[1].type == log::Value::Type::String ? args[1].str : args[1].text;
            e.kind = meta == "__index" ? log::Kind::Get : log::Kind::Set;
            if (meta == "__newindex" && args.size() > 2)
                e.args.push_back(std::move(args[2]));
            e.target = e.receiver.text + "." + e.member;
        }
        return e;
    }
    e.target = hook.label;
    e.member = hook.label;
    e.args = std::move(args);
    return e;
}

// leakd.fr
void closeThread(lua_State* co, int status) {
    State& state = stateOf(co);
    state.watched.erase(co);
    auto it = state.frames.find(co);
    if (it == state.frames.end())
        return;
    std::vector<Frame> stack = std::move(it->second);
    state.frames.erase(it);
    std::string message = status == LUA_OK ? std::string() : topMessage(co);
    for (auto frame = stack.rbegin(); frame != stack.rend(); ++frame)
        closeFrame(co, *frame, 0, status == LUA_OK ? nullptr : &message);
}

void leaveGameCall(ThreadInfo& info, const Frame& frame) {
    if (frame.game)
        std::erase(info.gameHooks, frame.game);
}

bool beginHook(lua_State* L, uint32_t id, int depth, int firstArg, bool logCall, bool isolated) {
    State& state = stateOf(L);
    ThreadInfo& info = threadInfo(L);
    if (!info.game && logging(L))
        trackWrites(L);
    std::vector<Frame>& stack = state.frames[L];
    while (!stack.empty() && (stack.back().info != &info || stack.back().depth >= depth)) {
        if (stack.back().info == &info)
            info.scope = stack.back().scope;
        leaveGameCall(info, stack.back());
        stack.pop_back();
    }
    Hook& hook = state.hooks[id];
    hook.ran = true;
    const bool shown = info.game || envOf(L).exploring;
    std::string method;
    if (hook.metamethod == "__namecall") {
        if (const char* name = lua_namecallatom(L, nullptr))
            method = name;
        std::set<std::string>& names = shown ? hook.game : hook.seen;
        if (!names.contains(method))
            names.insert(method);
    } else if (!hook.metamethod.empty() && lua_gettop(L) > firstArg && lua_type(L, firstArg + 1) == LUA_TSTRING) {
        std::set<std::string>& names = shown ? hook.game : hook.seen;
        if (names.size() < 10'000)
            names.insert(lua_tostring(L, firstArg + 1));
    }

// by Prostone
    Frame frame;
    frame.hook = id;
    frame.scope = info.scope;
    frame.depth = depth;
    frame.info = &info;
    frame.isolated = isolated;
    if (logging(L) && !brief(L)) {
        std::vector<log::Value> args;
        int last = std::min(lua_gettop(L), firstArg + kMaxLogged - 1);
        for (int i = firstArg; i <= last; ++i)
            args.push_back(log::capture(L, i));
        log::Event enter;
        enter.kind = log::Kind::Enter;
        enter.callbackId = id;
        enter.target = hook.label;
        enter.message = method;
        if (info.game || !logCall)
            enter.args = std::move(args);
        else
            enter.args = args;
        if (info.game) {
            auto call = std::make_shared<GameHook>();
            enter.scope = id;
            enter.time = envOf(L).scheduler->time();
            enter.synthetic = enter.game = true;
            InstanceRef self = !hook.metamethod.empty() && lua_gettop(L) >= firstArg ? toInstance(L, firstArg) : nullptr;
            call->receiver = self ? self->id : 0;
            call->member = method;
            if (method.empty() && lua_gettop(L) > firstArg && lua_type(L, firstArg + 1) == LUA_TSTRING)
                call->member = lua_tostring(L, firstArg + 1);
            call->enter = std::move(enter);
            info.scope = id;
            info.gameHooks.push_back(call);
            frame.game = std::move(call);
        } else {
            if (logCall) {
                frame.logCall = true;
                frame.call = describeCall(envOf(L), info, hook, std::move(args), method);
            }
            info.scope = id;
            logEvent(L, std::move(enter));
        }
    }
    info.scope = id;
    stack.push_back(std::move(frame));
    if (state.watched.insert(L).second)
        envOf(L).scheduler->onFinish(L, closeThread);
    return !hook.metamethod.empty();
}

// made by Prostone - leakd.fr
void closeFrame(lua_State* L, Frame& frame, int firstResult, const std::string* error) {
    ThreadInfo& info = threadInfo(L);
    if (logging(L) && !brief(L) && (!frame.game || frame.game->shown)) {
        log::Event leave;
        leave.kind = log::Kind::Leave;
        leave.callbackId = frame.hook;
        leave.scope = frame.hook;
        if (error) {
            leave.failed = true;
            leave.message = *error;
        } else if (frame.game && firstResult > 0) {
            int last = std::min(lua_gettop(L), firstResult + 31);
            for (int i = firstResult; i <= last; ++i)
                leave.results.push_back(log::capture(L, i));
        }
        logEvent(L, std::move(leave));
    }
    leaveGameCall(info, frame);
    info.scope = frame.scope;
    if (!frame.logCall || !logging(L) || brief(L))
        return;
    if (error) {
        frame.call.failed = true;
        frame.call.message = *error;
    } else if (frame.call.kind != log::Kind::Set) {
        int last = std::min(lua_gettop(L), firstResult + 31);
        for (int i = firstResult; i <= last; ++i)
            frame.call.results.push_back(log::capture(L, i));
    }
    logEvent(L, std::move(frame.call));
}

std::string topMessage(lua_State* L) {
    return lua_gettop(L) > 0 ? raisedText(L) : "error";
}

void endHook(lua_State* L, int depth, int firstResult, const std::string* error) {
    State& state = stateOf(L);
    auto it = state.frames.find(L);
    if (it == state.frames.end())
        return;
    std::vector<Frame>& stack = it->second;
    while (!stack.empty() && stack.back().depth > depth) {
        threadInfo(L).scope = stack.back().scope;
        leaveGameCall(threadInfo(L), stack.back());
        stack.pop_back();
    }
    if (stack.empty() || stack.back().depth != depth)
        return;
    Frame frame = std::move(stack.back());
    stack.pop_back();
    closeFrame(L, frame, firstResult, error);
}

// LeakD Env Logger
void onErrorCaught(lua_State* L, int handler, int status) {
    if (!lua_callbacks(L)->userdata)
        return;
    if (!lua_checkstack(L, 2))
        return;
    State& state = stateOf(L);
    auto it = state.frames.find(L);
    if (it == state.frames.end() || it->second.empty())
        return;
    std::vector<Frame>& stack = it->second;
    if (stack.back().depth <= handler)
        return;
    const std::string message = status == LUA_ERRRUN ? topMessage(L) : status == LUA_ERRMEM ? "not enough memory" : "error in error handling";
    while (!stack.empty() && stack.back().depth > handler) {
        Frame frame = std::move(stack.back());
        stack.pop_back();
        closeFrame(L, frame, 0, &message);
    }
}

void flushDeadFrames(lua_State* L) {
    State& state = stateOf(L);
    std::unordered_set<const void*> alive;
    {
        GcPause pause(L);
        for (GCObject* object : liveObjects(L, {LUA_TTHREAD})) {
            pushObject(L, object);
            lua_State* thread = lua_tothread(L, -1);
            int status = thread == L ? LUA_CORUN : lua_costatus(L, thread);
            if (status != LUA_COFIN && status != LUA_COERR)
                alive.insert(thread);
            lua_pop(L, 1);
        }
    }
    for (auto it = state.frames.begin(); it != state.frames.end();) {
        if (!it->second.empty() && alive.count(it->first)) {
            ++it;
            continue;
        }
        for (auto frame = it->second.rbegin(); frame != it->second.rend(); ++frame) {
            if (frame->game && !frame->game->shown)
                continue;
            log::Event leave;
            leave.kind = log::Kind::Leave;
            leave.callbackId = frame->hook;
            leave.scope = frame->hook;
            logEvent(L, std::move(leave));
        }
        it = state.frames.erase(it);
    }
}

// by LeakD
bool pushHookThread(lua_State* L, int threadIdx) {
    threadIdx = lua_absindex(L, threadIdx);
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kHookThreadsKey);
    lua_pushvalue(L, threadIdx);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (lua_istable(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

int isolatedDone(lua_State* co, int status) {
    lua_rawcheckstack(co, 6);
    lua_pushboolean(co, status == LUA_OK);
    lua_insert(co, 1);
    int count = lua_gettop(co);
    lua_State* caller = nullptr;
    lua_pushthread(co);
    if (pushHookThread(co, -1)) {
        lua_rawgeti(co, -1, 3);
        lua_rawgeti(co, -2, 2);
        caller = lua_toboolean(co, -2) ? lua_tothread(co, -1) : nullptr;
    }
    lua_settop(co, count);
    if (!caller)
        return count;
    lua_rawcheckstack(caller, count);
    lua_xmove(co, caller, count);
    envOf(co).scheduler->wake(caller, count);
    return 0;
}

int isolatedRun(lua_State* co) {
    return lua_pcallyieldable(co, lua_gettop(co) - 1, LUA_MULTRET, 0);
}

int completeIsolated(lua_State* L, int depth) {
    bool ok = lua_toboolean(L, 2) != 0;
    lua_remove(L, 2);
    lua_remove(L, 1);
    if (!ok) {
        std::string message = topMessage(L);
        endHook(L, depth, 0, &message);
        lua_error(L);
    }
    endHook(L, depth, 1, nullptr);
    return lua_gettop(L);
}

// Discord: prostone_hel - leakd.fr
int runIsolated(lua_State* L, int nargs, int depth) {
    lua_rawcheckstack(L, 8);
    lua_State* co = lua_newthread(L);
    lua_insert(L, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kHookThreadsKey);
    lua_pushvalue(L, 1);
    lua_createtable(L, 3, 0);
    lua_pushvalue(L, nargs + 3);
    lua_rawseti(L, -2, 1);
    lua_pushthread(L);
    lua_rawseti(L, -2, 2);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    lua_remove(L, nargs + 3);

    lua_rawcheckstack(co, nargs + 4);
    isolatedThreadBase = isolatedRun;
    lua_pushcclosurek(co, isolatedRun, "hook", 0, isolatedDone);
    lua_xmove(L, co, nargs + 1);
    co->namecall = L->namecall;
    threadInfo(co).game = threadInfo(L).game;
    threadInfo(co).gameHooks = threadInfo(L).gameHooks;
    int status = lua_resume(co, L, nargs + 1);
    if (status == LUA_YIELD) {
        if (!lua_isyieldable(L))
            raiseError(L, "attempt to yield across metamethod/C-call boundary");
        pushHookThread(L, 1);
        lua_pushboolean(L, true);
        lua_rawseti(L, -2, 3);
        lua_pop(L, 1);
        return envOf(L).scheduler->yieldExternal(L);
    }
    int count = lua_gettop(co);
    lua_rawcheckstack(L, count);
    lua_xmove(co, L, count);
    if (status != LUA_OK) {
        std::string message = topMessage(L);
        endHook(L, depth, 0, &message);
        lua_error(L);
    }
    return completeIsolated(L, depth);
}

int runNative(lua_State* L, Closure* here, int depth);

// by LeakD - leakd.fr
int hookTrampoline(lua_State* L) {
    int nargs = lua_gettop(L);
    lua_rawcheckstack(L, 8);
    lua_Debug ar = {};
    lua_getinfo(L, 0, "f", &ar);
    if (!pushEntry(L, -1))
        raiseError(L, "attempt to call a nil value");
    lua_rawgeti(L, -1, 2);
    uint32_t id = lua_tounsigned(L, -1);
    lua_pop(L, 1);
    if (threadInfo(L).internal) {
        lua_rawgeti(L, -1, 3);
        lua_insert(L, 1);
        lua_settop(L, nargs + 1);
        lua_call(L, nargs, LUA_MULTRET);
        return lua_gettop(L);
    }
    lua_rawgeti(L, -1, 4);
    bool isolated = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    lua_rawgeti(L, -1, 5);
    Closure* here = lua_isfunction(L, -1) ? closureAt(L, -1) : nullptr;
    lua_pop(L, 1);
    lua_rawgeti(L, -1, 3);
    lua_rawgeti(L, -2, 1);
    lua_insert(L, 1);
    lua_replace(L, nargs + 2);
    lua_settop(L, isolated ? nargs + 2 : nargs + 1);

    int depth = depthOf(L);
    if (isolated) {
        lua_insert(L, 1);
        beginHook(L, id, depth, 3, true, true);
        lua_pushvalue(L, 1);
        lua_remove(L, 1);
        return runIsolated(L, nargs, depth);
    }
    if (here) {
        setclvalue(L, L->ci->func, here);
        luaC_threadbarrier(L);
    }
    const bool onMetamethod = beginHook(L, id, depth, 2, true, false);
    if (here)
        return runNative(L, here, depth);
    if (pushWrapped(L, 1))
        lua_replace(L, 1);
    std::optional<UncountedCall> uncounted;
    if (onMetamethod)
        uncounted.emplace(L);
    return nestedCall(L, nargs);
}

// leakd.fr
int hookContinuation(lua_State* L, int status) {
    Closure* running = curr_func(L);
    if (running->c.cont != hookContinuation)
        return running->c.cont(L, status);
    int depth = depthOf(L);
    if (status != LUA_OK) {
        stripPosition(L);
        std::string message = topMessage(L);
        endHook(L, depth, 0, &message);
        lua_error(L);
    }
    auto it = stateOf(L).frames.find(L);
    if (it != stateOf(L).frames.end() && !it->second.empty() && it->second.back().depth == depth && it->second.back().isolated)
        return completeIsolated(L, depth);
    endHook(L, depth, 1, nullptr);
    return lua_gettop(L);
}

int nativeContinuation(lua_State* L, int status) {
    lua_rawcheckstack(L, 3);
    pushClosureObject(L, curr_func(L));
    pushEntry(L, -1);
    lua_rawgeti(L, -1, 1);
    const lua_Continuation cont = closureAt(L, -1)->c.cont;
    lua_pop(L, 3);
    const int depth = depthOf(L);
    int results = 0;
    try {
        results = cont(L, status);
    } catch (...) {
        std::string message = topMessage(L);
        endHook(L, depth, 0, &message);
        throw;
    }
    if (results >= 0)
        endHook(L, depth, lua_gettop(L) - results + 1, nullptr);
    return results;
}

void pushNativeStandIn(lua_State* L, int idx, int hookedIdx) {
    idx = lua_absindex(L, idx);
    TString* name = closureAt(L, hookedIdx)->c.debugname;
    pushCopy(L, idx, true);
    Closure* here = closureAt(L, -1);
    here->c.debugname = name;
    if (name)
        luaC_objbarrier(L, here, name);
    if (here->c.cont) {
        setEntry(L, -1, idx, 0, idx, false);
        here->c.cont = nativeContinuation;
    }
}

// by Prostone
int runNative(lua_State* L, Closure* here, int depth) {
    lua_remove(L, 1);
    int results = 0;
    try {
        results = here->c.f(L);
    } catch (...) {
        std::string message = topMessage(L);
        endHook(L, depth, 0, &message);
        throw;
    }
    if (results >= 0)
        endHook(L, depth, lua_gettop(L) - results + 1, nullptr);
    else if (!here->c.cont)
        endHook(L, depth, lua_gettop(L) + 1, nullptr);
    return results;
}

int stubEnter(lua_State* L) {
    const Closure* hooked = clvalue((L->ci - 1)->func);
    Closure* self = curr_func(L);
    if (hvalue(&self->c.upvals[3]) != hooked->env) {
        Closure* copy = clvalue(&self->c.upvals[2]);
        copy->env = hooked->env;
        luaC_objbarrier(L, copy, copy->env);
        sethvalue(L, &self->c.upvals[3], hooked->env);
        luaC_barrier(L, self, &self->c.upvals[3]);
    }
    const uint32_t id = lua_tounsigned(L, lua_upvalueindex(1));
    const bool access = !stateOf(L).hooks[id].metamethod.empty();
    beginHook(L, id, depthOf(L) - 1, 1, access, false);
    return 0;
}

int stubLeave(lua_State* L) {
    endHook(L, depthOf(L) - 1, 1, nullptr);
    return lua_gettop(L);
}

void pushStandIn(lua_State* L, int idx, const Proto* like) {
    idx = lua_absindex(L, idx);
    Closure* code = closureAt(L, idx);
    Proto* p = luaF_cloneproto(L, code->l.p);
    p->debugname = like->debugname;
    p->source = like->source;
    p->linedefined = like->linedefined;
    if (!p->userdata)
        p->userdata = code->l.p;
    Closure* copy = luaF_newLclosure(L, code->nupvalues, code->env, p);
    for (int i = 0; i < code->nupvalues; ++i)
        setobj(L, &copy->l.uprefs[i], &code->l.uprefs[i]);
    copy->stacksize = p->maxstacksize;
    pushClosureObject(L, copy);
}

// made by Prostone - leakd.fr
void install(lua_State* L, int targetIdx, int hookIdx, uint32_t id, std::string label, std::string metamethod, bool isolated,
    bool byHand = false) {
    targetIdx = lua_absindex(L, targetIdx);
    hookIdx = lua_absindex(L, hookIdx);
    lua_rawcheckstack(L, 16);
    watchFrames();
    if (!byHand && hasMark(L, Mark::Protected, targetIdx))
        raiseError(L, std::string(calledName(L)) + ": function is protected");
    State& state = stateOf(L);
    Closure* target = closureAt(L, targetIdx);
    Target& record = state.targets[target];
    if (!record.ref) {
        lua_pushvalue(L, targetIdx);
        record.ref = lua_ref(L, -1);
        lua_pop(L, 1);
        pushCopy(L, targetIdx, true);
        markClone(L, targetIdx, -1);
        record.originalRef = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    if (!record.installed) {
        record.wasExecutor = hasMark(L, Mark::Executor, targetIdx);
        record.wasNewC = hasMark(L, Mark::NewC, targetIdx);
    }

    pushCopy(L, targetIdx, byHand);
    int previous = lua_gettop(L);
    markClone(L, targetIdx, previous);
    if (!target->isC)
        setMark(L, Mark::Executor, previous);
    if (record.byHand && !byHand) {
        lua_unref(L, record.firstRef);
        record.firstRef = 0;
    }
    if (!record.firstRef)
        record.firstRef = lua_ref(L, previous);
    record.byHand = byHand;
    int effective = lua_rawequal(L, hookIdx, targetIdx) ? previous : hookIdx;

    lua_getref(L, record.originalRef);
    int original = lua_gettop(L);

    Hook hook;
    hook.functionRef = lua_ref(L, effective);
    hook.label = std::move(label);
    hook.metamethod = std::move(metamethod);
    hook.target = target;
    const Closure* before = closureAt(L, original);
    if (!before->isC) {
        hook.parameters = before->l.p->numparams;
    } else if (before->c.f == gApiFunction && lua_getupvalue(L, original, 1)) {
        hook.api = static_cast<const ApiDesc*>(lua_tolightuserdata(L, -1));
        lua_pop(L, 1);
    }
    hook.queued = true;
    state.hooks[id] = std::move(hook);
    state.pending.push_back(id);

// LeakD Env Logger
    if (target->isC) {
        detachFrames(L, targetIdx);
        if (closureAt(L, effective)->isC && hasMark(L, Mark::NewC, effective))
            pushCopy(L, effective, true);
        else
            lua_pushvalue(L, effective);
        setEntry(L, targetIdx, -1, id, original, isolated);
        lua_pop(L, 1);
        target->c.f = hookTrampoline;
        target->c.cont = hookContinuation;
        if (isolated) {
            record.installed = record.isolated = true;
            record.hook = id;
            lua_settop(L, previous);
            return;
        }
        const Closure* given = closureAt(L, effective);
        if (given->isC && !hasMark(L, Mark::NewC, effective) && given->c.f != hookTrampoline) {
            pushEntry(L, targetIdx);
            pushNativeStandIn(L, effective, targetIdx);
            lua_rawseti(L, -2, 5);
            lua_pop(L, 1);
        }
        bool wrapped = !closureAt(L, effective)->isC || hasMark(L, Mark::NewC, effective);
        bool robloxs = !wrapped && (!isExecutorClosure(L, effective) || hasMark(L, Mark::Cloned, effective));
        setMark(L, Mark::NewC, targetIdx, wrapped);
        setMark(L, Mark::Executor, targetIdx, record.wasExecutor || !robloxs);
    } else {
        anchorProto(L, targetIdx);
        const Proto* like = closureAt(L, original)->l.p;
        const Closure* given = closureAt(L, effective);
        if (given->isC || given->nupvalues > target->nupvalues) {
            pushForwarder(L, effective, nullptr);
            setMark(L, Mark::Executor, -1);
        } else if (isStub(given)) {
            pushClosureObject(L, stubCopy(given));
        } else {
            lua_pushvalue(L, effective);
        }
        const int code = original + 1, copy = original + 2, enter = original + 3, leave = original + 4;
        int previousCategory = L->activememcat;
        if (byHand)
            lua_setmemcat(L, kInternalMemcat);
        pushStandIn(L, code, like);
        setMark(L, Mark::Executor, copy);
        lua_setmemcat(L, kInternalMemcat);
        lua_pushunsigned(L, id);
        lua_pushvalue(L, code);
        lua_pushvalue(L, copy);
        lua_getfenv(L, copy);
        lua_pushcclosurek(L, stubEnter, nullptr, 4, nullptr);
        lua_pushcclosurek(L, stubLeave, nullptr, 0, nullptr);
        lua_setmemcat(L, previousCategory);
        Proto* stub = makeStub(L, kStubTemplate, {{"E", enter}, {"H", copy}, {"L", leave}}, like);
        lua_setmemcat(L, kInternalMemcat);
        Proto* own = luaF_cloneproto(L, stub);
        own->nups = target->nupvalues;
        own->bytecodeid = kStubId;
        setProto(L, target, own);
        lua_setmemcat(L, previousCategory);
        target->env = closureAt(L, copy)->env;
        luaC_objbarrier(L, target, target->env);
        setMark(L, Mark::Executor, targetIdx);
    }
    record.installed = true;
    record.isolated = isolated;
    record.hook = id;
    lua_settop(L, previous);
}

// by LeakD
bool restore(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    State& state = stateOf(L);
    Closure* target = closureAt(L, idx);
    auto it = state.targets.find(target);
    if (it == state.targets.end() || !it->second.installed)
        return false;
    Target& record = it->second;
    lua_rawcheckstack(L, 6);
    lua_getref(L, record.firstRef);
    int first = lua_gettop(L);
    Closure* from = closureAt(L, first);
    bool kept = false;
    if (target->isC) {
        detachFrames(L, idx);
        copyEntry(L, first, idx);
        target->c.f = from->c.f;
        target->c.cont = from->c.cont;
    } else {
        anchorProto(L, idx);
        if (isStub(target)) {
            pushClosureObject(L, stubCopy(target));
            kept = keepAlive(L, -1);
            lua_pop(L, 1);
        }
        const Closure* contents = isStub(from) ? stubCopy(from) : from;
        setProto(L, target, contents->l.p);
        target->env = contents->env;
        luaC_objbarrier(L, target, target->env);
        for (int i = 0; i < std::min(contents->nupvalues, target->nupvalues); ++i) {
            setobj(L, &target->l.uprefs[i], &contents->l.uprefs[i]);
            luaC_barrier(L, target, &target->l.uprefs[i]);
        }
    }
    setMark(L, Mark::Executor, idx, record.wasExecutor);
    setMark(L, Mark::NewC, idx, record.wasNewC);
    if (kept) {
        pushCopy(L, idx);
        markClone(L, idx, -1);
        lua_ref(L, -1);
        lua_pop(L, 1);
    } else {
        lua_unref(L, record.firstRef);
    }
    lua_pop(L, 1);
    lua_unref(L, record.ref);
    lua_unref(L, record.originalRef);
    state.targets.erase(it);
    return true;
}

// Discord: prostone_hel - leakd.fr
constexpr const char* kMyName = "@name";
constexpr const char* kPlace = "@place";
constexpr const char* kUrl = "https://www.roblox.com/";

struct Sample {
    const char* name;
    const char* owner;
    const char* argument;
    bool executor = false;
};
constexpr Sample kMethods[] = {{"FireServer", "RemoteEvent", kMyName}, {"InvokeServer", "RemoteFunction", kMyName},
    {"Fire", "BindableEvent", kMyName}, {"Invoke", "BindableFunction", kMyName},
    {"Kick", "LocalPlayer", "You have been kicked from this experience."}, {"HttpGet", "game", kUrl, true},
    {"HttpGetAsync", "game", kUrl, true}, {"HttpPost", "game", kUrl, true}, {"HttpPostAsync", "game", kUrl, true},
    {"GetAsync", "HttpService", kUrl}, {"PostAsync", "HttpService", kUrl}, {"GetService", "game", "Players"},
    {"FindService", "game", "Players"}, {"FindFirstChild", "workspace", kMyName}, {"WaitForChild", "workspace", kMyName},
    {"IsA", "workspace", "Model"}, {"Destroy", "Part", nullptr}, {"BreakJoints", "Model", nullptr},
    {"Teleport", "TeleportService", kPlace}, {"ReportAbuse", "Players", kMyName}};
constexpr Sample kProperties[] = {{"WalkSpeed", "Humanoid", nullptr}, {"JumpPower", "Humanoid", nullptr},
    {"JumpHeight", "Humanoid", nullptr}, {"Health", "Humanoid", nullptr}, {"MaxHealth", "Humanoid", nullptr},
    {"HipHeight", "Humanoid", nullptr}, {"CFrame", "Part", nullptr}, {"Position", "Part", nullptr},
    {"Character", "LocalPlayer", nullptr}, {"UserId", "LocalPlayer", nullptr}, {"PlaceId", "game", nullptr},
    {"JobId", "game", nullptr}, {"Name", "game", nullptr}};

InstanceRef localPlayer(Env& env) {
    InstanceRef players = services::getService(env, "Players");
    return players ? players->findFirstChildOfClass("Player") : nullptr;
}

int pushArgument(Env& env, lua_State* co, const char* argument) {
    if (!argument)
        return 0;
    if (argument == kMyName) {
        InstanceRef me = localPlayer(env);
        lua_pushstring(co, me ? me->name.c_str() : "Player1");
    } else if (argument == kPlace) {
        lua_pushnumber(co, double(env.config.placeId));
    } else {
        lua_pushstring(co, argument);
    }
    return 1;
}

struct MadeUp {
    InstanceRef object, home;
    ~MadeUp() {
        if (object && object->parent.lock() == home)
            setParent(nullptr, object, nullptr);
    }
};

// by LeakD - leakd.fr
InstanceRef sampleInstance(Env& env, const std::string& className, MadeUp& madeUp) {
    if (className == "game")
        return env.game;
    if (className == "workspace")
        return services::getService(env, "Workspace");
    if (className == "LocalPlayer")
        return localPlayer(env);
    if (InstanceRef service = services::getService(env, className))
        return service;
    for (const char* container : {"ReplicatedStorage", "ReplicatedFirst", "Workspace", "Players"}) {
        std::vector<InstanceRef> all;
        if (InstanceRef root = services::getService(env, container))
            root->collectDescendants(all);
        for (const InstanceRef& instance : all)
            if (instance->isA(className))
                return instance;
    }
    madeUp.object = createInstance(env, className);
    if (!madeUp.object)
        return nullptr;
    services::initialiseInstance(env, madeUp.object);
    bool solid = madeUp.object->isA("PVInstance") || madeUp.object->isA("Humanoid");
    madeUp.home = services::getService(env, solid ? "Workspace" : "ReplicatedStorage");
    setParent(nullptr, madeUp.object, madeUp.home);
    return madeUp.object;
}

void collectCompared(const Proto* p, std::set<std::string>& out, int depth) {
    if (depth > 6 || out.size() > 1000)
        return;
    for (int pc = 0; pc < p->sizecode;) {
        LuauOpcode op = LuauOpcode(LUAU_INSN_OP(p->code[pc]));
        if (op == LOP_JUMPXEQKS && pc + 1 < p->sizecode) {
            int k = int(p->code[pc + 1] & 0xffffff);
            if (k < p->sizek && ttisstring(&p->k[k]))
                out.insert(std::string(svalue(&p->k[k]), tsvalue(&p->k[k])->len));
        }
        pc += Luau::getOpLength(op);
    }
    for (int i = 0; i < p->sizep; ++i)
        collectCompared(p->p[i], out, depth + 1);
}

void collectUpvalueKeys(lua_State* L, int function, std::set<std::string>& out) {
    lua_rawcheckstack(L, 4);
    function = lua_absindex(L, function);
    for (int i = 1; lua_getupvalue(L, function, i); ++i) {
        if (lua_istable(L, -1)) {
            int table = lua_gettop(L);
            for (int it = 0; out.size() < 1000 && (it = lua_rawiter(L, table, it)) >= 0; lua_pop(L, 2))
                if (lua_type(L, -2) == LUA_TSTRING)
                    out.insert(lua_tostring(L, -2));
        }
        lua_settop(L, lua_gettop(L) - 1);
    }
}

// leakd.fr
std::set<std::string> hookLooksFor(lua_State* L, uint32_t id) {
    std::set<std::string> out;
    lua_getref(L, stateOf(L).hooks[id].functionRef);
    if (lua_isfunction(L, -1) && pushWrapped(L, -1))
        lua_remove(L, -2);
    if (lua_isfunction(L, -1) && !closureAt(L, -1)->isC) {
        collectCompared(closureAt(L, -1)->l.p, out, 0);
        collectUpvalueKeys(L, -1, out);
    }
    lua_pop(L, 1);
    for (const std::string& name : stateOf(L).hooks[id].game)
        out.erase(name);
    return out;
}

void runSynthetic(Env& env, uint32_t id, const std::function<int(lua_State*)>& pushArgs, const char* method, bool executor = false) {
    lua_State* L = env.L;
    State& state = stateOf(L);
    auto it = state.hooks.find(id);
    if (it == state.hooks.end() || env.expired())
        return;
    auto target = state.targets.find(it->second.target);
    bool installed = target != state.targets.end() && target->second.installed && target->second.hook == id;
    lua_rawcheckstack(L, 8);
    lua_getref(L, installed ? target->second.ref : it->second.functionRef);
    lua_State* co = executor ? env.newScriptThread(L, env.config.threadIdentity) : newGameCaller(L);
    lua_insert(L, -2);
    lua_rawcheckstack(co, 8);
    lua_xmove(L, co, 1);
    int nargs = pushArgs(co);
    if (method) {
        co->namecall = luaS_new(co, method);
        luaC_threadbarrier(co);
    }
    if (!installed)
        beginHook(co, id, 0, 2, false, false);
    env.scheduler->resume(co, L, nargs);
    int status = lua_status(co);
    if (status == LUA_OK) {
        if (!installed)
            endHook(co, 0, 1, nullptr);
    } else if (status != LUA_YIELD && status != LUA_BREAK) {
        flushDeadFrames(L);
    }
    lua_pop(L, 1);
}

// by Prostone
int pushPlainArguments(Env& env, lua_State* co, int parameters, const ApiDesc* api, MadeUp& madeUp) {
    int count = 0;
    if (const std::string_view name = api ? api->logName : ""; name.starts_with("RBXScriptSignal:")) {
        pushSignal(co, instanceSignal(services::getService(env, "Workspace"), "ChildAdded"));
        if (name.ends_with(":Wait"))
            return 1;
        lua_pushcfunction(co, [](lua_State*) { return 0; }, nullptr);
        return 2;
    }
    if (api && api->isMethod && api->className) {
        pushInstance(co, sampleInstance(env, api->className, madeUp));
        ++count;
    }
    for (int i = 0, wanted = parameters < 0 ? 1 : std::min(parameters, 7); i < wanted; ++i)
        count += pushArgument(env, co, kMyName);
    return count;
}

void explore(Env& env, uint32_t id) {
    lua_State* L = env.L;
    State& state = stateOf(L);
    auto it = state.hooks.find(id);
    if (it == state.hooks.end())
        return;
    it->second.queued = false;
    const std::string metamethod = it->second.metamethod;
    const std::set<std::string> seen = it->second.seen;
    const bool ran = it->second.ran;
    const int parameters = it->second.parameters;
    const ApiDesc* api = it->second.api;

    if (metamethod == "__namecall") {
        std::set<std::string> names = hookLooksFor(L, id);
        names.insert(seen.begin(), seen.end());
        names.insert({"FireServer", "InvokeServer", "Kick"});
        std::vector<const Sample*> wanted;
        for (const Sample& sample : kMethods)
            if (names.count(sample.name))
                wanted.push_back(&sample);
        for (const Sample* sample : wanted) {
            MadeUp madeUp;
            runSynthetic(
                env, id,
                [&](lua_State* co) {
                    pushInstance(co, sampleInstance(env, sample->owner, madeUp));
                    return 1 + pushArgument(env, co, sample->argument);
                },
                sample->name, sample->executor);
        }
    } else if (metamethod == "__index" || metamethod == "__newindex") {
        std::set<std::string> names = hookLooksFor(L, id);
        names.insert(seen.begin(), seen.end());
        names.insert({"WalkSpeed", "JumpPower"});
        std::vector<const Sample*> wanted;
        for (const Sample& sample : kProperties)
            if (names.count(sample.name))
                wanted.push_back(&sample);
        bool write = metamethod == "__newindex";
        for (const Sample* sample : wanted) {
            MadeUp madeUp;
            runSynthetic(
                env, id,
                [&](lua_State* co) {
                    InstanceRef self = sampleInstance(env, sample->owner, madeUp);
                    pushInstance(co, self);
                    lua_pushstring(co, sample->name);
                    if (!write)
                        return 2;
                    std::string_view name = sample->name;
                    if (name == "WalkSpeed" || name == "JumpPower" || name == "Health" || name == "MaxHealth" || !self)
                        lua_pushnumber(co, 50);
                    else
                        dt::push(co, name == "Name" ? Variant(self->name) : getProperty(*self, name));
                    return 3;
                },
                nullptr);
        }
    } else if (!ran) {
        MadeUp madeUp;
        runSynthetic(
            env, id,
            [&](lua_State* co) {
                if (metamethod.empty())
                    return pushPlainArguments(env, co, parameters, api, madeUp);
                pushInstance(co, env.game);
                return 1;
            },
            nullptr);
    }
}

// made by Prostone - leakd.fr
void exploreHooks(Env& env) {
    if (env.observer && !env.observer->explores(env.L, 0))
        return;
    flushDeadFrames(env.L);
    State& state = stateOf(env.L);
    for (size_t i = 0; i < state.pending.size() && i < kMaxExplored && !env.expired(); ++i)
        explore(env, state.pending[i]);
}

void logHook(lua_State* L, uint32_t id, std::initializer_list<int> args, int result, const std::string& target = {}) {
    suppressCallLog(L);
    if (!logging(L))
        return;
    log::Event e;
    e.kind = log::Kind::Hook;
    e.seq = envOf(L).nextSeq++;
    e.callbackId = id;
    e.target = calledName(L);
    e.member = e.target;
    for (int idx : args)
        e.args.push_back(log::capture(L, idx));
    if (!target.empty() && !e.args.empty())
        e.args.front().text = target;
    if (result)
        e.results.push_back(log::capture(L, result));
    logEvent(L, std::move(e));
}

std::string libraryName(lua_State* L, int idx) {
    lua_rawcheckstack(L, 8);
    lua_getref(L, envOf(L).renvRef);
    int renv = lua_gettop(L);
    std::string name;
    for (int it = 0; name.empty() && (it = lua_rawiter(L, renv, it)) >= 0; lua_settop(L, renv)) {
        if (!lua_istable(L, -1) || lua_type(L, -2) != LUA_TSTRING)
            continue;
        int library = lua_gettop(L);
        for (int inner = 0; (inner = lua_rawiter(L, library, inner)) >= 0; lua_pop(L, 2)) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_rawequal(L, -1, idx)) {
                name = std::string(lua_tostring(L, library - 1)) + "." + lua_tostring(L, -2);
                break;
            }
        }
    }
    lua_settop(L, renv - 1);
    return name;
}

// LeakD Env Logger
std::string labelOf(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    if (lua_isfunction(L, idx)) {
        std::string builtin = libraryName(L, idx);
        if (!builtin.empty())
            return builtin;
        lua_rawcheckstack(L, 3);
        State& state = stateOf(L);
        auto it = state.targets.find(closureAt(L, idx));
        if (it != state.targets.end())
            lua_getref(L, it->second.originalRef);
        else
            lua_pushvalue(L, idx);
        Closure* function = closureAt(L, -1);
        if (function->isC && function->c.f == gApiFunction && lua_getupvalue(L, -1, 1)) {
            const ApiDesc* desc = static_cast<const ApiDesc*>(lua_tolightuserdata(L, -1));
            lua_pop(L, 2);
            return apiName(*desc);
        }
        lua_pop(L, 1);
    }
    std::string label = log::capture(L, idx).text;
    return label.empty() ? std::string(luaL_typename(L, idx)) : label;
}

int hookFunction(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    needType(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    uint32_t id = envOf(L).nextCallbackId++;
    std::string target = labelOf(L, 1);
    install(L, 1, 2, id, target, {}, false);
    logHook(L, id, {1, 2}, 3, target);
    return 1;
}

int hookMetamethod(lua_State* L) {
    if (lua_isnone(L, 1))
        luaL_error(L, "missing argument #1");
    if (lua_type(L, 2) != LUA_TSTRING)
        expected(L, 2, "string");
    std::string name = needString(L, 2);
    needType(L, 3, LUA_TFUNCTION);
    lua_settop(L, 3);
    if (!lua_getmetatable(L, 1))
        argumentError(L, 1, "invalid metatable");
    lua_pushlstring(L, name.data(), name.size());
    lua_rawget(L, 4);
    if (lua_isnil(L, 5))
        argumentError(L, 1, "invalid metamethod");
    if (!lua_isfunction(L, 5)) {
        lua_pushfstring(L, "invalid argument #1 (function expected, got %s)", luaL_typename(L, 5));
        return 1;
    }
    uint32_t id = envOf(L).nextCallbackId++;
    lua_rawcheckstack(L, 4);
    lua_pushvalue(L, 3);
    if (!closureAt(L, 5)->isC && !closureAt(L, 3)->isC) {
        lua_pop(L, 1);
        pushNewCClosure(L, 3, randomLetters(L, 10).c_str());
    }
    install(L, 5, 6, id, labelOf(L, 1) + "." + name, name, false);
    logHook(L, id, {1, 2, 3}, 7);
    return 1;
}

// by LeakD
constexpr const char* kMetamethods[] = {"__namecall", "__index", "__newindex"};

struct Looking {
    explicit Looking(bool& on) : on(on) { on = true; }
    ~Looking() { on = false; }
    bool& on;
};
thread_local bool looking = false;

void metamethodWritten(lua_State* L, int metatable, const char* event) {
    const int written = lua_gettop(L);
    uint32_t id = 0;
    if (lua_isfunction(L, written)) {
        State& state = stateOf(L);
        auto known = state.targets.find(closureAt(L, written));
        const bool follow = (known == state.targets.end() || !known->second.installed) &&
                            (!closureAt(L, written)->isC || pushWrapped(L, written));
        lua_settop(L, written);
        if (follow) {
            id = envOf(L).nextCallbackId++;
            install(L, written, written, id, std::string("game.") + event, event, false, true);
            lua_settop(L, written);
        }
    }
    log::Event e;
    e.kind = id ? log::Kind::Hook : log::Kind::Call;
    e.seq = envOf(L).nextSeq++;
    e.callbackId = id;
    e.target = e.member = "rawset";
    e.args.push_back(log::capture(L, metatable));
    e.args.back().text = "getrawmetatable(game)";
    e.args.back().entries = {};
    e.args.push_back(log::captureString(event, std::strlen(event)));
    e.args.push_back(log::capture(L, written));
    logEvent(L, std::move(e));
}

void lookAtMetatable(lua_State* L) {
    State& state = stateOf(L);
    if (!state.metatableOpen || looking || !logging(L) || threadInfo(L).game)
        return;
    Looking guard(looking);
    lua_rawcheckstack(L, 12);
    const int top = lua_gettop(L);
    lua_getuserdatametatable(L, kTagInstance);
    for (size_t i = 0; i < std::size(kMetamethods); ++i) {
        lua_rawgetfield(L, top + 1, kMetamethods[i]);
        const void* now = lua_topointer(L, -1);
        if (now != std::exchange(state.metamethods[i], now))
            metamethodWritten(L, top + 1, kMetamethods[i]);
        lua_settop(L, top + 1);
    }
    lua_settop(L, top);
}

// Discord: prostone_hel - leakd.fr
int restoreFunction(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    State& state = stateOf(L);
    auto it = state.targets.find(closureAt(L, 1));
    if ((it != state.targets.end() && (it->second.isolated || it->second.byHand)) || !restore(L, 1))
        luaL_error(L, "function is not hooked");
    return 0;
}

int isFunctionHooked(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    State& state = stateOf(L);
    auto it = state.targets.find(closureAt(L, 1));
    lua_pushboolean(L, it != state.targets.end() && it->second.installed && !it->second.isolated && !it->second.byHand);
    return 1;
}

int deadOriginal(lua_State*) {
    return 0;
}

int othHook(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    needType(L, 2, LUA_TFUNCTION);
    if (!closureAt(L, 1)->isC)
        argumentError(L, 1, "c closure expected");
    if (closureAt(L, 2)->isC)
        argumentError(L, 2, "lua closure expected");
    lua_settop(L, 2);
    bool wrapper = hasMark(L, Mark::NewC, 1) && closureAt(L, 1)->c.f != hookTrampoline;
    uint32_t id = envOf(L).nextCallbackId++;
    std::string target = labelOf(L, 1);
    install(L, 1, 2, id, target, {}, true);
    if (wrapper) {
        lua_pop(L, 1);
        lua_pushcfunction(L, deadOriginal, "");
        setMark(L, Mark::Executor, -1);
    }
    logHook(L, id, {1, 2}, 3, target);
    return 1;
}

int othUnhook(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    if (!closureAt(L, 1)->isC)
        argumentError(L, 1, "c closure expected");
    State& state = stateOf(L);
    auto it = state.targets.find(closureAt(L, 1));
    bool hooked = it != state.targets.end() && it->second.installed && it->second.isolated;
    if (!hooked || !restore(L, 1))
        return 0;
    lua_settop(L, 1);
    return 1;
}

// by LeakD - leakd.fr
int pushHookThreadField(lua_State* L, int n) {
    lua_settop(L, 0);
    lua_pushthread(L);
    if (pushHookThread(L, 1))
        lua_rawgeti(L, -1, n);
    else
        lua_pushnil(L);
    return 1;
}

int othGetRootCallback(lua_State* L) {
    return pushHookThreadField(L, 1);
}

int othGetOriginalThread(lua_State* L) {
    return pushHookThreadField(L, 2);
}

}

lua_State* hookedThread(lua_State* L) {
    if (!isolatedThreadBase)
        return nullptr;
    lua_rawcheckstack(L, 3);
    lua_pushthread(L);
    lua_State* caller = nullptr;
    if (pushHookThread(L, -1)) {
        lua_rawgeti(L, -1, 2);
        caller = lua_tothread(L, -1);
        lua_pop(L, 2);
    }
    lua_pop(L, 1);
    return caller;
}

namespace {

int othIsHookThread(lua_State* L) {
    lua_settop(L, 0);
    lua_pushthread(L);
    lua_pushboolean(L, pushHookThread(L, 1));
    return 1;
}

void openHooks(Env& env) {
    lua_State* L = env.L;
    luau_onerrorcaught(onErrorCaught);
    ownString(L, "=stub");
    ownString(L, "=forwarder");

// leakd.fr
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "k");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kHookThreadsKey);

    defineGlobal(env, "hookfunction", hookFunction);
    defineGlobal(env, "hookfunc", hookFunction);
    defineGlobal(env, "replaceclosure", hookFunction);
    defineGlobal(env, "hookmetamethod", hookMetamethod);
    defineGlobal(env, "restorefunction", restoreFunction);
    defineGlobal(env, "restorefunc", restoreFunction);
    defineGlobal(env, "isfunctionhooked", isFunctionHooked);
    defineInLibrary(env, "oth", "hook", othHook);
    defineInLibrary(env, "oth", "unhook", othUnhook);
    defineInLibrary(env, "oth", "get_root_callback", othGetRootCallback);
    defineInLibrary(env, "oth", "get_original_thread", othGetOriginalThread);
    defineInLibrary(env, "oth", "is_hook_thread", othIsHookThread);

    pushGenv(env);
    lua_rawgetfield(L, -1, "hookfunction");
    gApiFunction = closureAt(L, -1)->c.f;
    lua_pop(L, 2);

    env.explorations.push_back(exploreHooks);
}

const exec::Module kModule{openHooks};

}

void readonlyChanged(lua_State* L, int idx, bool readonly) {
    State& state = stateOf(L);
    if (state.metatableOpen != readonly)
        return;
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 2);
    lua_getuserdatametatable(L, kTagInstance);
    const bool objects = lua_rawequal(L, idx, -1) != 0;
    if (objects && !readonly)
        for (size_t i = 0; i < std::size(kMetamethods); ++i) {
            lua_rawgetfield(L, -1, kMetamethods[i]);
            state.metamethods[i] = lua_topointer(L, -1);
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
    if (!objects)
        return;
    if (readonly)
        lookAtMetatable(L);
    else
        metatableWrites = lookAtMetatable;
    state.metatableOpen = !readonly;
}

// by Prostone
bool runWritten(lua_State* L, int& results) {
    Closure* running = curr_func(L);
    lookAtMetatable(L);
    if (running->c.f != hookTrampoline)
        return false;
    setclvalue(L, L->ci->func, running);
    luaC_threadbarrier(L);
    results = hookTrampoline(L);
    return true;
}

int shownUpvalues(lua_State* L, int idx) {
    const Closure* function = closureAt(L, idx);
    if (function->c.f == hookTrampoline && pushEntry(L, idx)) {
        lua_rawgeti(L, -1, 3);
        int count = shownUpvalues(L, -1);
        lua_pop(L, 2);
        return count;
    }
    if (function->c.f == gApiFunction) {
        const auto* desc = static_cast<const ApiDesc*>(pvalue(&function->c.upvals[0]));
        return desc->isMethod && desc->className;
    }
    if (isExecutorClosure(L, idx) && !hasMark(L, Mark::Cloned, idx))
        return 0;
    const char* name = function->c.debugname ? getstr(function->c.debugname) : "";
    const bool iterator = !*name && function->nupvalues > 0 &&
        (ttisstring(&function->c.upvals[0]) || ttisthread(&function->c.upvals[0]));
    const bool counted = !std::strcmp(name, "pairs") || !std::strcmp(name, "ipairs") || !std::strcmp(name, "new");
    return iterator || counted ? function->nupvalues : 0;
}

bool restoreHook(lua_State* L, int functionIdx) {
    return restore(L, functionIdx);
}

}
