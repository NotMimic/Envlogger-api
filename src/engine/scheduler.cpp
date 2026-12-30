// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/scheduler.h"

#include "engine/engine.h"
#include "engine/effort.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/pace.h"
#include "engine/stuck.h"
#include "engine/suppose.h"
#include "engine/work.h"

#include "lua.h"
#include "lualib.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <limits>
#include <map>
#include <random>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rbx::services {
void guiFrameDrawn(Env& env);
void logMessage(lua_State* L, const std::string& message, int messageType);
}

namespace rbx {
namespace {

constexpr double kFrame = 1.0 / 60.0;
constexpr double kJitter = 0.0007;
constexpr double kPhysicsRate = 240;
constexpr double kTimeBase = 1.6;
constexpr double kClockTick = 1e-7;
constexpr double kLegacyOffset = 6.9;
constexpr double kLegacyLeast = 0.029;
constexpr int kMaxReentrancy = 80;
constexpr size_t kRunaway = 200'000;
constexpr double kPlain = 2e-3;
constexpr int64_t kResuming = 1'000'000;
constexpr double kUneven = 0.04, kUnevenAlways = 6e-8, kSeldom = 1.0 / 400, kUnevenSeldom = 4e-6;
constexpr double kLeast = 1e-4;
constexpr int kMaxExtensions = 5;
constexpr double kLateGiven = 300;
constexpr double kPolled = 141;
constexpr double kHungQuiet = 3;
constexpr double kMadeUp = 1;
constexpr double kBesides = 4;
constexpr double kHeldAtOnce = 0.25;
constexpr std::chrono::milliseconds kSlice{50};
constexpr std::chrono::milliseconds kOwed{50};
constexpr std::chrono::milliseconds kUnheard{300};

// by LeakD - leakd.fr
struct Task {
    lua_State* co = nullptr;
    int threadRef = 0;
    int nargs = 0;
    ConnectionRef connection;
    std::shared_ptr<SignalArgs> args;
    std::weak_ptr<Signal> signal;
    int depth = 0;
    bool library = false;
    double passing = 0;
    uint32_t handler = 0;
    enum class Runs : uint8_t { Unknown, Yes, No } runs = Runs::Unknown;
};

enum class Wake { Function, Elapsed, Legacy, Given };

struct Timer {
    lua_State* co;
    int threadRef;
    Wake wake;
    int nargs;
    double asked, start;
    double seconds;
    const char* in = nullptr;
    std::function<int(lua_State*)> give{};
    std::shared_ptr<Outside> until{};
    bool measured = false;
};

struct Poll {
    static constexpr int kPlaces = 4, kRegisters = 24;
    static constexpr uint64_t kReads = 256, kManyReads = 20'000;
    static constexpr double kIdle = 0.02, kBusy = 0.5;
    static constexpr double kFinest = 5e-4;
    static constexpr double kPace = 0.2;
    static constexpr double kLongest = 3600;

    struct Place {
        const Instruction* pc = nullptr;
        double at = 0;
        int count = 0;
        int types[kRegisters];
        double values[kRegisters];
    };
    Place places[kPlaces];
    int known = 0;
    const lua_State* thread = nullptr;
    uint64_t above = 0;
    uint64_t reads = 0, changed = 0;
    double since = 0;
    double from = 0;

// leakd.fr
    static bool differs(Place& place, const TValue* first, const TValue* last, double now) {
        const int count = int(std::min<ptrdiff_t>(last - first, kRegisters));
        const double moved = 2 * (now - place.at) + 1e-6;
        bool out = count != place.count;
        for (int i = 0; i < count; ++i) {
            const TValue* held = first + i;
            const int type = ttype(held);
            const double value = type == LUA_TNUMBER ? nvalue(held) : type == LUA_TBOOLEAN ? double(bvalue(held)) : 0;
            out = out || type != place.types[i] || !(std::abs(value - place.values[i]) <= (type == LUA_TNUMBER ? moved : 0));
            place.types[i] = type;
            place.values[i] = value;
        }
        place.count = count;
        place.at = now;
        return out;
    }

    double skip(const lua_State* L, double real, double now) {
        const CallInfo* ci = L->ci;
        if (ci - L->base_ci < 2 || !isLua(ci - 1)) {
            reads = 0;
            return 0;
        }
        const CallInfo* caller = ci - 1;
        uint64_t calls = uint64_t(caller - L->base_ci);
        for (const CallInfo* up = caller - 1; up > L->base_ci && caller - up < 8; --up)
            calls = (calls ^ uint64_t(uintptr_t(isLua(up) ? static_cast<const void*>(up->savedpc) : clvalue(up->func)))) * 1099511628211ull;
        Place* place = nullptr;
        if (reads && thread == L && above == calls) {
            for (int i = 0; i < known && !place; ++i)
                place = places[i].pc == caller->savedpc ? &places[i] : nullptr;
            if (!place && known < kPlaces)
                (place = &places[known++])->pc = caller->savedpc;
        }
        if (!place) {
            thread = L;
            above = calls;
            reads = changed = 0;
            since = real;
            from = now;
            known = 1;
            (place = &places[0])->pc = caller->savedpc;
        }
        ++reads;
        changed += differs(*place, caller->base, ci->func, now);
        const double spent = real - since, waited = now - from;
        const bool idle = changed * 4 < reads;
        if (reads < kReads || (idle ? spent < kIdle && reads < kManyReads : spent < kBusy) || waited > kLongest)
            return 0;
        return waited * std::max(kFinest, spent / double(reads) / kPace);
    }
};

// by Prostone
std::string calling(lua_State* L, int idx) {
    lua_Debug ar{};
    if (!lua_getinfo(L, idx < 0 ? idx : idx - lua_gettop(L) - 1, "sn", &ar))
        return {};
    return "when calling " + std::string(ar.name && *ar.name ? ar.name : "anonymous function") + " on line " + std::to_string(ar.linedefined) +
           " in " + ar.short_src;
}

}

class Round {
public:
    Round(Env& env, const lua_State* co, uint32_t handler, bool known = true) : env_(env), on_(env.log.counts()) {
        if (on_)
            env.log.begins({known ? placeOf(co) | 1 : 0, handler, handler || co->status != LUA_YIELD ? 0 : threadInfo(const_cast<lua_State*>(co)).scope});
    }
    ~Round() {
        if (on_)
            env_.log.ends(env_.scheduler->time());
    }
    Round(const Round&) = delete;
    Round& operator=(const Round&) = delete;

private:
    Env& env_;
    bool on_;
};

struct Scheduler::Impl {
    Env& env;
    double now = 0;
    double ahead = 0;
    double mark = 0;
    int running = 0;
    bool readOnce = false;
    Poll poll;
    double grid = 0;
    double tick = 0;
    double delta = kFrame;
    int64_t timeSteps = 0;
    int64_t physicsSteps = 0;
    double worldAhead = 0;
    std::mt19937_64 jitter, uneven;
    uint64_t frame = 0;
    uint64_t sequence = 0;
    int depth = 0;
    bool tooDeep = false;
    std::deque<Task> deferred;
    std::map<std::pair<double, uint64_t>, Timer> timers;
    std::map<std::pair<double, uint64_t>, Timer> legacy;
    std::deque<Timer> chunks;
    struct External {
        int threadRef;
        double start, seconds;
    };
    std::unordered_map<lua_State*, External> external;
    std::vector<std::function<bool(lua_State*)>> frameHooks, renderHooks;
    std::vector<std::shared_ptr<Ambient>> ambient;
    std::shared_ptr<Ambient> simulation;
    std::unordered_map<lua_State*, std::vector<std::function<void(lua_State*, int)>>> finishers;

// made by Prostone - leakd.fr
    Pace pace;
    double span = -1;
    double awaitedUntil = 0;
    std::string hangsAt;
    double newsThen = 0, newsAfter = 0;
    double overAt = -1;
    double costOver = 0;
    bool explored = false;
    int extensions = 0;
    double lateGiven = 0;
    std::vector<std::shared_ptr<Outside>> outsides;
    Outside::Clock::time_point frameBegan{};
    double waited = 0;
    bool unfinished = false;
    std::string why;

    explicit Impl(Env& env)
        : env(env), jitter(env.config.randomSeed ^ 0x9E3779B97F4A7C15ull), uneven(env.config.randomSeed ^ 0xD1B54A32D192ED03ull) {}

    void sayTooDeep(const std::string& text, const std::string& trace = {}) {
        tooDeep = true;
        log::Event e;
        e.kind = log::Kind::Output;
        e.target = "error";
        e.member = "console";
        e.message = text;
        if (!trace.empty())
            e.results.push_back(log::captureString(trace.data(), trace.size()));
        logEvent(env.L, std::move(e));
        services::logMessage(env.L, text, 3);
        tooDeep = false;
    }

    bool room() const {
        size_t queued = deferred.size() * sizeof(Task) + (timers.size() + legacy.size() + chunks.size()) * (sizeof(Timer) + 64);
        return env.memoryUsed + env.engineBytes + queued < env.memoryLimit;
    }

    double gameTime() const {
        return kTimeBase + double(timeSteps) / kPhysicsRate;
    }

    void pass(double seconds) {
        now += seconds * (0.7 + 0.6 * unit());
    }

// LeakD Env Logger
    double unit() {
        return double(jitter() >> 11) * 0x1.0p-53;
    }

    double clock(const lua_State* L) {
        stuck::did();
        ++effort::gCount.clocks;
        if (!std::exchange(readOnce, true))
            mark = env.scriptSeconds();
        work::reading(L);
        const double done = env.scriptSeconds();
        if (const double took = done - mark; took > 0) {
            const auto draw = [&] { return -std::log(1 - double(uneven() >> 11) * 0x1.0p-53); };
            ahead += took + took * kUneven * draw() + kUnevenAlways * draw();
            if (double(uneven() >> 11) * 0x1.0p-53 < kSeldom)
                ahead += kUnevenSeldom * draw();
        }
        mark = done;
        if (L)
            if (const double more = poll.skip(L, done, now + ahead); more > 0) {
                now += ahead + more;
                ahead = 0;
            }
        return now + ahead;
    }

    double reached() const { return ahead <= kPlain ? now : now + ahead; }

    void release(int ref) {
        if (ref)
            lua_unref(env.L, ref);
    }

    static bool resumable(lua_State* L, lua_State* co) {
        if (co == L)
            return false;
        int status = lua_costatus(L, co);
        return status == LUA_COSUS;
    }

    void run(lua_State* co, lua_State* from, int nargs, const char* caller = nullptr, bool given = false) {
        if (!resumable(from, co) || env.expired())
            return;
        struct Running {
            int& count;
            ~Running() { --count; }
        } nested{running};
        const Round round(env, co, 0, !given);
        if (running++ == 0) {
            mark = env.scriptSeconds();
            work::add(kResuming);
            poll.reads = 0;
        }
        if (co->status == LUA_YIELD) {
            threadInfo(co).laid = 0;
            if (const ptrdiff_t below = co->top - co->base - nargs; below > 0) {
                for (StkId value = co->base + below; value < co->top; ++value)
                    setobj2s(co, value - below, value);
                co->top -= below;
            }
        }
        stuck::did();
        int status = lua_resume(co, from, nargs);
        trackWrites(from);
        if (std::exchange(stuck::gLeaving, false)) {
            stuck::gLeft = co;
            return;
        }
        if (status != LUA_OK && status != LUA_YIELD && status != LUA_BREAK)
            reportUncaughtError(env, co, caller);
        if (status != LUA_YIELD && status != LUA_BREAK)
            finished(co, status);
    }

// by LeakD
    void finished(lua_State* co, int status) {
        auto it = finishers.find(co);
        if (it == finishers.end())
            return;
        auto done = std::move(it->second);
        finishers.erase(it);
        for (auto& fn : done)
            fn(co, status);
    }

    void settleFiring(Task& first) {
        auto settle = [](Task& task) { task.runs = task.connection->enabled ? Task::Runs::Yes : Task::Runs::No; };
        settle(first);
        for (Task& task : deferred) {
            if (task.args != first.args)
                break;
            if (task.connection)
                settle(task);
        }
    }

    void runListener(Task& task) {
        ConnectionRef c = task.connection;
        if (task.runs == Task::Runs::Unknown)
            settleFiring(task);
        RunningHandler running(c);
        --c->queued;
        SignalRef signal = task.signal.lock();
        if (!(c->connected || c->pending || c->orphaned) || task.runs == Task::Runs::No)
            return;
        c->pending = false;
        lua_State* L = env.L;
        int previous = depth;
        depth = task.depth;
        if (c->relay) {
            c->relay(L, *task.args);
            depth = previous;
            return;
        }
        if (c->funcRef == 0) {
            if (c->threadRef && !c->ran) {
                c->connected = false;
                lua_getref(L, c->threadRef);
                lua_State* co = lua_tothread(L, -1);
                if (co && resumable(L, co)) {
                    int n = pushArgs(co, *task.args);
                    run(co, L, n);
                }
                lua_pop(L, 1);
                release(c->threadRef);
                c->threadRef = 0;
            }
            depth = previous;
            return;
        }
        if (c->once)
            c->connected = false;
        c->ran = true;
        lua_getref(L, c->threadRef);
        lua_State* parent = lua_tothread(L, -1);
        lua_State* co = lua_newthread(L);
        if (parent) {
            ThreadInfo& info = threadInfo(co);
            info.identity = threadInfo(parent).identity;
            info.script = threadInfo(parent).script;
        }
        threadInfo(co).scope = c->id;
        lua_getref(co, c->funcRef);
        const Round round(env, co, c->id);
        int n = pushArgs(co, *task.args);
        log::Event enter;
        enter.kind = log::Kind::Enter;
        enter.callbackId = c->id;
        for (int i = lua_gettop(co) - n + 1; i <= lua_gettop(co); ++i)
            enter.args.push_back(log::capture(co, i));
        if (signal) {
            pushSignal(L, signal);
            enter.target = log::capture(L, -1).text;
            lua_pop(L, 1);
        }
        logEvent(co, std::move(enter));
        const bool renderStep = signal && signal->name == "BoundRenderStep";
        run(co, L, n, renderStep ? "RunService:fireRenderStepEarlyFunctions unexpected error while invoking callback: " : nullptr);
        log::Event leave;
        leave.kind = log::Kind::Leave;
        leave.callbackId = c->id;
        logEvent(co, std::move(leave));
        lua_pop(L, 2);
        depth = previous;
        if (c->once && c->queued == 1)
            c->release();
    }

// Discord: prostone_hel - leakd.fr
    void runDeferred(const Task& task) {
        lua_State* L = env.L;
        const Round round(env, task.co, task.handler);
        log::Event enter;
        enter.kind = log::Kind::Enter;
        enter.callbackId = task.handler;
        int top = lua_gettop(task.co);
        for (int i = top - task.nargs + 1; i <= top && int(enter.args.size()) < 16; ++i)
            if (i >= 1)
                enter.args.push_back(log::capture(task.co, i));
        if (SignalRef signal = task.signal.lock()) {
            lua_rawcheckstack(L, 1);
            pushSignal(L, signal);
            enter.target = log::capture(L, -1).text;
            lua_pop(L, 1);
        }
        logEvent(task.co, std::move(enter));
        run(task.co, L, task.nargs);
        log::Event leave;
        leave.kind = log::Kind::Leave;
        leave.callbackId = task.handler;
        logEvent(task.co, std::move(leave));
    }

    int pushArgs(lua_State* co, const SignalArgs& args) { return pushValues(co, args); }

    void drain() {
        size_t processed = 0;
        const size_t most = std::max(kRunaway, deferred.size() * 2);
        while (!deferred.empty() && !env.expired()) {
            if (++processed > most)
                break;
            Task task = std::move(deferred.front());
            deferred.pop_front();
            if (task.passing > 0) {
                pass(task.passing);
            } else if (task.connection) {
                runListener(task);
            } else {
                Queued& queued = threadInfo(task.co).queued;
                --queued.deferred;
                if (task.library)
                    queued.in = nullptr;
                lua_State* L = env.L;
                lua_getref(L, task.threadRef);
                const int previous = depth;
                depth = task.depth;
                if (task.handler && resumable(L, task.co))
                    runDeferred(task);
                else if (task.args ? task.co->status == LUA_YIELD : !task.library || !refused(task.co))
                    run(task.co, L, std::min(task.nargs, lua_gettop(task.co)));
                depth = previous;
                lua_pop(L, 1);
                release(task.threadRef);
            }
        }
    }

// by LeakD - leakd.fr
    bool refused(lua_State* co) {
        if (lua_costatus(env.L, co) != LUA_COERR || env.expired())
            return false;
        lua_rawcheckstack(co, 4);
        lua_resume(co, env.L, 0);
        lua_Debug ar{};
        if (!lua_getinfo(co, 0, "s", &ar) && lua_isLfunction(co, 1)) {
            const std::string text = std::string(lua_tostring(co, -1)) + " (" + calling(co, 1) + ")";
            lua_pushlstring(co, text.data(), text.size());
        }
        reportUncaughtError(env, co);
        return true;
    }

    void wakeTimers(std::map<std::pair<double, uint64_t>, Timer>& queue) {
        std::vector<Timer> due;
        struct Later {
            double at;
            uint64_t sequence;
            Timer timer;
        };
        std::vector<Later> late;
        while (!queue.empty() && queue.begin()->first.first <= reached()) {
            if (Timer& first = queue.begin()->second; first.until) {
                double at = reached() + kLeast;
                bool wait = !first.until->arrived();
                if (!wait && !std::exchange(first.measured, true)) {
                    at = std::min(first.start + first.until->took(), reached() + kMadeUp);
                    wait = at > reached();
                }
                if (wait) {
                    late.push_back({at, queue.begin()->first.second, std::move(first)});
                    queue.erase(queue.begin());
                    continue;
                }
            }
            due.push_back(std::move(queue.begin()->second));
            Queued& queued = threadInfo(due.back().co).queued;
            --queued.timers;
            queue.erase(queue.begin());
        }
        for (Later& l : late) {
            if (Queued& queued = threadInfo(l.timer.co).queued; queued.sequence == l.sequence)
                queued.at = l.at;
            queue.emplace(std::make_pair(l.at, l.sequence), std::move(l.timer));
        }
        lua_State* L = env.L;
        for (const Timer& t : due) {
            if (env.expired())
                break;
            lua_getref(L, t.threadRef);
            int nargs = 0;
            if (t.in)
                threadInfo(t.co).queued.in = nullptr;
            if (t.in && refused(t.co)) {
            } else if (resumable(L, t.co) && (t.wake != Wake::Given || t.co->status == LUA_YIELD)) {
                if (env.config.paced && t.wake != Wake::Given)
                    pace.passed(t.co, t.seconds);
                double elapsed = now + ahead - t.start;
                if (elapsed <= 0)
                    elapsed = now - t.asked;
                if (elapsed < t.seconds) {
                    elapsed = t.seconds;
                    ahead = std::max(ahead, t.start + t.seconds - now);
                }
                elapsed = std::max(std::ceil(elapsed / kClockTick - 1e-3) * kClockTick, t.seconds);
                if (t.wake == Wake::Elapsed) {
                    lua_pushnumber(t.co, elapsed);
                    nargs = 1;
                } else if (t.wake == Wake::Legacy) {
                    lua_pushnumber(t.co, elapsed);
                    lua_pushnumber(t.co, gameTime() + kLegacyOffset);
                    nargs = 2;
                } else if (t.wake == Wake::Given) {
                    nargs = t.give(t.co);
                } else {
                    nargs = std::min(t.nargs, lua_gettop(t.co));
                }
                run(t.co, L, nargs);
            }
            lua_pop(L, 1);
            release(t.threadRef);
        }
    }

// leakd.fr
    void runChunk() {
        if (chunks.empty() || env.expired())
            return;
        const Timer chunk = chunks.front();
        chunks.pop_front();
        lua_State* L = env.L;
        lua_getref(L, chunk.threadRef);
        if (resumable(L, chunk.co))
            run(chunk.co, L, std::min(chunk.nargs, lua_gettop(chunk.co)));
        lua_pop(L, 1);
        release(chunk.threadRef);
    }

    InstanceRef runService() const {
        return env.game ? env.game->findFirstChildOfClass("RunService") : nullptr;
    }

    void sendFrameEvent(const InstanceRef& rs, const char* name, std::initializer_list<Variant> args) {
        auto it = rs->signals.find(name);
        if (it != rs->signals.end() && it->second->hasListeners())
            it->second->fireValues(env.L, std::vector<Variant>(args));
    }
    void fireFrameEvent(const InstanceRef& rs, const char* name, std::initializer_list<Variant> args) {
        sendFrameEvent(rs, name, args);
        drain();
    }

    void runHooks(std::vector<std::function<bool(lua_State*)>>& hooks) {
        size_t kept = 0;
        auto closeUp = [&](size_t from) { hooks.erase(std::move(hooks.begin() + from, hooks.end(), hooks.begin() + kept), hooks.end()); };
        for (size_t i = 0; i < hooks.size(); ++i) {
            auto hook = std::move(hooks[i]);
            try {
                if (!hook(env.L))
                    continue;
            } catch (...) {
                hooks[kept++] = std::move(hook);
                closeUp(i + 1);
                throw;
            }
            hooks[kept++] = std::move(hook);
        }
        closeUp(hooks.size());
    }

// by Prostone
    void fireBoundSteps(const InstanceRef& rs, const std::string& name) {
        for (int hz : {60, 30, 15, 10, 5, 1})
            if (frame % (60 / hz) == 0)
                fireFrameEvent(rs, (name + "Hz" + std::to_string(hz)).c_str(), {double(float(60 / hz) * (1.0f / 60.0f))});
    }

    bool frameListeners() const {
        InstanceRef rs = runService();
        if (!rs)
            return false;
        for (const auto& [_, signal] : rs->signals)
            if (signal->hasListeners())
                return true;
        return false;
    }

    int threadRefOf(lua_State* co) {
        lua_State* L = env.L;
        lua_pushthread(co);
        lua_xmove(co, L, 1);
        int ref = lua_ref(L, -1);
        lua_pop(L, 1);
        return ref;
    }

    Timer& addTimer(std::map<std::pair<double, uint64_t>, Timer>& queue, double seconds, lua_State* co, Wake wake, int nargs = 0,
        const char* in = nullptr) {
        if (!(seconds > 0))
            seconds = 0;
        if (seconds > 1e9)
            seconds = 1e9;
        const double start = now + ahead, due = seconds > 0 ? reached() + seconds : now;
        Queued& queued = threadInfo(co).queued;
        ++queued.timers;
        queued.at = due;
        queued.sequence = sequence;
        if (in)
            queued.in = in;
        return queue.emplace(std::make_pair(due, sequence++), Timer{co, threadRefOf(co), wake, nargs, now, start, seconds, in}).first->second;
    }

    std::vector<const Closure*> frameHandlers() const {
        std::vector<const Closure*> out;
        if (const InstanceRef rs = runService())
            for (const auto& [_, signal] : rs->signals)
                for (const ConnectionRef& c : signal->connections) {
                    if (!c->funcRef || !c->connected || c->relay || c->foreign)
                        continue;
                    lua_getref(env.L, c->funcRef);
                    if (lua_isLfunction(env.L, -1))
                        out.push_back(static_cast<const Closure*>(lua_topointer(env.L, -1)));
                    lua_pop(env.L, 1);
                }
        return out;
    }

// made by Prostone - leakd.fr
    std::vector<Pace::Waiter> waiters() const {
        std::vector<Pace::Waiter> out;
        for (const auto* queue : {&timers, &legacy})
            for (const auto& [due, timer] : *queue)
                if (resumable(env.L, timer.co))
                    out.push_back({timer.co, due.first, timer.seconds});
        for (const auto& [co, wait] : external)
            if (wait.seconds >= 0)
                out.push_back({co, wait.start + wait.seconds, wait.seconds});
        if (const InstanceRef rs = runService())
            for (const auto& [_, signal] : rs->signals)
                for (const ConnectionRef& c : signal->connections) {
                    if (c->funcRef || !c->threadRef || !c->connected)
                        continue;
                    lua_getref(env.L, c->threadRef);
                    lua_State* co = lua_tothread(env.L, -1);
                    lua_pop(env.L, 1);
                    if (co && resumable(env.L, co))
                        out.push_back({co, std::numeric_limits<double>::infinity(), 0});
                }
        return out;
    }

    bool tweensOn() const {
        for (const std::weak_ptr<Instance>& weak : env.instances) {
            const InstanceRef tween = weak.lock();
            if (!tween || tween->signals.empty() || !tween->isA("TweenBase"))
                continue;
            const auto completed = tween->signals.find("Completed");
            if (completed == tween->signals.end() ||
                std::none_of(completed->second->connections.begin(), completed->second->connections.end(), [](const ConnectionRef& c) { return c->connected && !c->ran; }))
                continue;
            const Variant info = getProperty(*tween, "TweenInfo"), state = getProperty(*tween, "PlaybackState");
            const TweenInfo* times = std::get_if<TweenInfo>(&info);
            const EnumValue* now = std::get_if<EnumValue>(&state);
            if (times && times->repeatCount >= 0 && now && now->item && (now->item->name == std::string_view("Playing") || now->item->name == std::string_view("Delayed")))
                return true;
        }
        return false;
    }

    void skip(uint64_t frames) {
        const double seconds = double(frames) * kFrame;
        grid += seconds;
        now += seconds;
        tick += seconds;
        timeSteps = physicsSteps = std::max(int64_t(tick * kPhysicsRate), physicsSteps);
        frame += frames;
    }

// LeakD Env Logger
    bool goesOn() {
        const bool over = now >= env.config.simulatedSeconds;
        if (over && overAt < 0) {
            overAt = now;
            costOver = effort::whole();
        } else if (over && pace.newsAt() > overAt && extensions < kMaxExtensions) {
            ++extensions;
            overAt = -1;
            env.config.simulatedSeconds = pace.newsAt() + span;
            return true;
        }
        if (over && effort::whole() - costOver > pace.worth()) {
            why = "a wait still to end was not seen to its end";
            return false;
        }
        if (!over && pace.gaveUp()) {
            why = "nothing new for a while, and a wait still to end was not seen to its end";
            return false;
        }
        if (now < awaitedUntil)
            return true;
        const std::vector<Pace::Waiter> who = waiters();
        awaitedUntil = pace.awaited(who, now);
        if (!env.exploring && !env.observer)
            awaitedUntil = std::max(awaitedUntil, pace.turns(env, who, frameHandlers(), now));
        if (awaitedUntil > now)
            return true;
        if (over && !env.exploring && !env.observer && (explored || !env.config.exploreCallbacks) && now < kPolled && (frameListeners() || !waiters().empty()) && pace.cheapUntil(kPolled, now)) {
            awaitedUntil = now + 1;
            return true;
        }
        if (over)
            return false;
        double next = std::numeric_limits<double>::infinity();
        for (const auto& it : ambient)
            if (const double at = it->next(now); at > now)
                next = std::min(next, at);
        if (!chunks.empty() || tweensOn() || (next < env.config.simulatedSeconds && pace.listensForMore(env))) {
            awaitedUntil = now + 1;
            return true;
        }
        char text[80];
        std::snprintf(text, sizeof text, "nothing new since %.1f s", pace.newsAt());
        why = text;
        return false;
    }

// by LeakD
    template <class F>
    bool anyOutside(F&& f) const {
        return std::any_of(outsides.begin(), outsides.end(), [&](const std::shared_ptr<Outside>& o) { return f(*o); });
    }
    struct Brought {
        bool now = false;
        size_t soon = 0;
        bool operator==(const Brought&) const = default;
    };
    Brought brought() const {
        Brought out;
        for (const auto& o : outsides)
            if (o->arrived()) {
                out.now = out.now || o->waiter.expired();
                out.soon += !o->waiter.expired();
            }
        return out;
    }

    double hold(double seconds) {
        if (outsides.empty())
            return seconds;
        using Clock = Outside::Clock;
        const Clock::time_point from = Clock::now(), began = std::exchange(frameBegan, from);
        uint64_t rung = bell().rung();
        const Brought before = brought();
        if (before.now)
            return 0;
        double most = 0;
        for (const auto& o : outsides)
            most = std::max(most, o->patience(seconds));
        if (before.soon)
            most /= kBesides;
        if (!(most > 0))
            return seconds;
        const Clock::time_point until = began + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(most));
        bool came = false;
        while (!came && Clock::now() < until && !env.expired()) {
            bell().wait(rung, std::min(until, Clock::now() + kSlice));
            rung = bell().rung();
            came = brought() != before;
        }
        const Clock::time_point now = Clock::now();
        for (const auto& o : outsides)
            o->held(std::chrono::duration<double>(now - from).count());
        frameBegan = came ? now : std::max(until, now - kOwed);
        return came ? seconds * std::clamp(std::chrono::duration<double>(now - began).count() / most, 0.0, 1.0) : seconds;
    }

// Discord: prostone_hel - leakd.fr
    bool owed() const {
        return anyOutside([&](const Outside& o) { return o.owed(now); });
    }
    bool late() const {
        return anyOutside([&](const Outside& o) { return o.late(now); });
    }
    void wentLate(double seconds) {
        waited += seconds;
        pace.waited(seconds);
        if (env.config.paced)
            env.config.simulatedSeconds += seconds;
    }

    void handOver() {
        for (size_t i = 0; i < outsides.size() && !env.expired(); ++i) {
            const std::shared_ptr<Outside> one = outsides[i];
            if (!one->deliver(env.L))
                outsides[i] = nullptr;
            drain();
        }
        std::erase(outsides, nullptr);
    }

    bool comes() {
        if (now >= awaitedUntil && (awaitedUntil = pace.awaited(waiters(), now)) <= now && tweensOn())
            awaitedUntil = now + 0.5;
        return now < awaitedUntil;
    }
};

Scheduler::Scheduler(Env& env) : impl_(std::make_unique<Impl>(env)) {}
Scheduler::~Scheduler() = default;

double Scheduler::time() const {
    return impl_->now;
}

double Scheduler::sinceFrame() const { return impl_->now - impl_->tick; }

double Scheduler::clock(lua_State* L) {
    return impl_->clock(L);
}

void Scheduler::happened(const log::Event& event) {
    if (impl_->env.config.paced)
        impl_->pace.happened(event, impl_->now);
}

// by LeakD - leakd.fr
void Scheduler::explored() { impl_->explored = true; }

void Scheduler::setQuiet(double seconds) {
    impl_->pace.setQuiet(seconds);
}

double Scheduler::span() const {
    return impl_->span < 0 ? impl_->env.config.simulatedSeconds : impl_->span;
}

void Scheduler::hangs(const std::string& where) {
    Impl& s = *impl_;
    if (!s.env.exploring && s.hangsAt.empty())
        s.hangsAt = where, s.newsThen = s.pace.newsAt();
}

std::string Scheduler::hung() const {
    if (impl_->hangsAt.empty())
        return {};
    char since[64];
    std::snprintf(since, sizeof since, ", nothing new since %.3f", std::max(impl_->newsThen, impl_->newsAfter));
    return impl_->hangsAt + since;
}

uint64_t Scheduler::kindOf(const log::Event& event) {
    return impl_->pace.kind(event);
}

bool Scheduler::unfinished() const {
    return impl_->unfinished;
}

const std::string& Scheduler::endedWhy() const {
    return impl_->why;
}

double Scheduler::gameTime() const {
    return impl_->gameTime();
}

double Scheduler::worldTime() const {
    return kTimeBase + double(impl_->physicsSteps) / kPhysicsRate + impl_->worldAhead;
}

void Scheduler::setWorldTime(double time) {
    impl_->worldAhead = 0;
    impl_->worldAhead = time - worldTime();
}

// leakd.fr
void Scheduler::resume(lua_State* co, lua_State* from, int nargs) {
    impl_->run(co, from, nargs, nullptr, true);
}

namespace {

void laidOn(lua_State* co, int nargs) {
    if (co->status != LUA_YIELD || !ttisfunction(co->ci->func))
        return;
    if (const Closure* at = clvalue(co->ci->func); at->isC && at->c.cont == resumeApi)
        threadInfo(co).laid += nargs;
}

}

void Scheduler::defer(lua_State* co, int nargs) {
    if (!impl_->room())
        return;
    laidOn(co, nargs);
    Task task;
    task.co = co;
    task.threadRef = impl_->threadRefOf(co);
    task.nargs = nargs;
    task.depth = impl_->depth;
    ++threadInfo(co).queued.deferred;
    impl_->deferred.push_back(std::move(task));
}

void Scheduler::deferTask(lua_State* co, int nargs, lua_State* from) {
    Impl& s = *impl_;
    if (s.depth >= kMaxReentrancy) {
        s.sayTooDeep("Maximum re-entrancy depth (" + std::to_string(kMaxReentrancy) + ") exceeded calling task.defer", stackTrace(from));
        lua_pop(co, nargs);
        return;
    }
    const size_t before = s.deferred.size();
    defer(co, nargs);
    if (s.deferred.size() == before)
        return;
    s.deferred.back().depth = s.depth + 1;
    s.deferred.back().library = true;
    threadInfo(co).queued.in = "deferred";
}

void Scheduler::deferHandler(lua_State* co, int nargs, uint32_t callbackId, std::weak_ptr<Signal> signal) {
    size_t before = impl_->deferred.size();
    defer(co, nargs);
    if (impl_->deferred.size() == before)
        return;
    impl_->deferred.back().handler = callbackId;
    impl_->deferred.back().signal = std::move(signal);
}

// by Prostone
void Scheduler::delay(double seconds, lua_State* co, int nargs, const char* in) {
    if (!impl_->room())
        return;
    laidOn(co, nargs);
    impl_->addTimer(impl_->timers, seconds, co, Wake::Function, nargs, in);
}

void Scheduler::queueChunk(lua_State* co, int nargs) {
    if (impl_->room())
        impl_->chunks.push_back(Timer{co, impl_->threadRefOf(co), Wake::Function, nargs, impl_->now, impl_->now, 0});
}

void Scheduler::cancel(lua_State* co) {
    Impl& s = *impl_;
    Queued& queued = threadInfo(co).queued;
    queued.in = nullptr;
    if (queued.timers == 1)
        for (auto* queue : {&s.timers, &s.legacy})
            if (auto only = queue->find({queued.at, queued.sequence}); only != queue->end() && only->second.co == co) {
                s.release(only->second.threadRef);
                queue->erase(only);
                queued.timers = 0;
                break;
            }
    auto drop = [&](std::map<std::pair<double, uint64_t>, Timer>& queue) {
        if (!queued.timers)
            return;
        for (auto it = queue.begin(); it != queue.end();) {
            if (it->second.co == co) {
                s.release(it->second.threadRef);
                it = queue.erase(it);
                --queued.timers;
            } else {
                ++it;
            }
        }
    };
    drop(s.timers);
    drop(s.legacy);
    for (auto it = s.deferred.begin(); queued.deferred && it != s.deferred.end();) {
        if (it->co == co) {
            --queued.deferred;
            s.release(it->threadRef);
            it = s.deferred.erase(it);
        } else {
            ++it;
        }
    }
    auto ext = s.external.find(co);
    if (ext != s.external.end()) {
        s.release(ext->second.threadRef);
        s.external.erase(ext);
    }
}

// made by Prostone - leakd.fr
namespace {

std::string tooDeepText(lua_State* L, const Connection& connection, const SignalRef& signal) {
    std::string text = "Maximum event re-entrancy depth exceeded for ";
    if (const InstanceRef owner = signal ? signal->owner.lock() : nullptr) {
        const api::Class* cls = owner->cls;
        const bool attribute = signal->name.starts_with("Attribute:"), property = signal->name.starts_with("Changed:");
        const api::Member* member = cls->findMember(signal->name);
        while (cls->super && (property || (attribute ? std::string_view(cls->name) != "Instance" : cls->super->findMember(signal->name) == member && member)))
            cls = cls->super;
        text += std::string(cls->name) + ".";
    }
    text += signal ? signal->shownName() : "Signal";
    if (!connection.funcRef || !lua_checkstack(L, 2))
        return text;
    lua_getref(L, connection.funcRef);
    if (lua_isLfunction(L, -1))
        text += " " + calling(L, -1);
    lua_pop(L, 1);
    return text;
}

}

void Scheduler::deferSignal(const ConnectionRef& connection, std::shared_ptr<SignalArgs> args, std::weak_ptr<Signal> signal) {
    Impl& s = *impl_;
    int depth = s.depth + 1;
    if (depth > kMaxReentrancy) {
        if (!s.tooDeep)
            s.sayTooDeep(tooDeepText(s.env.L, *connection, signal.lock()));
        return;
    }
    if (!s.room())
        return;
    Task task;
    ++connection->queued;
    task.connection = connection;
    task.args = std::move(args);
    task.signal = std::move(signal);
    task.depth = depth;
    s.deferred.push_back(std::move(task));
}

bool Scheduler::deferWaiter(const ConnectionRef& connection, const std::shared_ptr<SignalArgs>& args) {
    Impl& s = *impl_;
    lua_State* L = s.env.L;
    if (!connection->threadRef || connection->ran)
        return true;
    lua_rawcheckstack(L, 1);
    lua_getref(L, connection->threadRef);
    lua_State* co = lua_tothread(L, -1);
    const bool suspended = co && co->status == LUA_YIELD;
    if (suspended && s.depth < kMaxReentrancy) {
        const size_t before = s.deferred.size();
        defer(co, s.pushArgs(co, *args));
        if (s.deferred.size() != before) {
            s.deferred.back().depth = s.depth + 1;
            s.deferred.back().args = args;
        }
        connection->pending = false;
        releaseHandler(*connection);
    }
    lua_pop(L, 1);
    return suspended && s.depth < kMaxReentrancy;
}

// LeakD Env Logger
int Scheduler::yieldFor(lua_State* L, double seconds, const char* in) {
    impl_->addTimer(impl_->timers, seconds, L, Wake::Elapsed, 0, in);
    return lua_yield(L, 0);
}

int Scheduler::yieldUntil(lua_State* L, double seconds, const std::shared_ptr<Outside>& what) {
    const auto waiter = std::make_shared<std::shared_ptr<Outside>>(what);
    what->waiter = waiter;
    impl_->addTimer(impl_->timers, seconds, L, Wake::Elapsed).until = std::shared_ptr<Outside>(waiter, what.get());
    return lua_yield(L, 0);
}

void Scheduler::addOutside(std::shared_ptr<Outside> what) {
    impl_->frameBegan = Outside::Clock::now();
    impl_->outsides.push_back(std::move(what));
}

double Scheduler::waited() const {
    return impl_->waited;
}

void Scheduler::settle() {
    Impl& s = *impl_;
    const Outside::Clock::time_point until = std::min(Outside::Clock::now() + kUnheard, s.env.deadline);
    std::vector<std::shared_ptr<Outside>> left = std::move(s.outsides);
    s.outsides.clear();
    for (const std::shared_ptr<Outside>& one : left) {
        for (uint64_t rung = bell().rung(); !one->arrived() && one->settles() && Outside::Clock::now() < until && !s.env.stopRequested; rung = bell().rung())
            bell().wait(rung, std::min(until, Outside::Clock::now() + kSlice));
        one->leave(s.env.L);
    }
}

int Scheduler::yieldLegacy(lua_State* L, double seconds) {
    impl_->addTimer(impl_->legacy, std::max(seconds, kLegacyLeast), L, Wake::Legacy);
    return lua_yield(L, 0);
}

void Scheduler::spawnLegacy(lua_State* co, double seconds) {
    if (impl_->room())
        impl_->addTimer(impl_->legacy, std::max(seconds, kLegacyLeast), co, Wake::Legacy);
}

int Scheduler::yieldExternal(lua_State* L, double seconds) {
    impl_->external[L] = {impl_->threadRefOf(L), impl_->now, seconds};
    return lua_yield(L, 0);
}

// by LeakD
void Scheduler::wake(lua_State* co, int nargs) {
    auto it = impl_->external.find(co);
    if (it == impl_->external.end())
        return;
    laidOn(co, nargs);
    Task task;
    task.co = co;
    task.threadRef = it->second.threadRef;
    task.nargs = nargs;
    impl_->external.erase(it);
    ++threadInfo(co).queued.deferred;
    impl_->deferred.push_back(std::move(task));
}

void Scheduler::wakeWithOld(lua_State* co, std::function<int(lua_State*)> give) {
    Impl& s = *impl_;
    if (auto it = s.external.find(co); it != s.external.end()) {
        s.release(it->second.threadRef);
        s.external.erase(it);
    }
    s.addTimer(s.legacy, 0, co, Wake::Given).give = std::move(give);
}

int Scheduler::yieldEngine(lua_State* L, double seconds) {
    impl_->addTimer(impl_->legacy, seconds, L, Wake::Elapsed);
    return lua_yield(L, 0);
}

void Scheduler::onFinish(lua_State* co, std::function<void(lua_State*, int)> done) {
    impl_->finishers[co].push_back(std::move(done));
}

void Scheduler::addFrameHook(std::function<bool(lua_State*)> fn) {
    impl_->frameHooks.push_back(std::move(fn));
}

void Scheduler::addRenderHook(std::function<bool(lua_State*)> fn) {
    impl_->renderHooks.push_back(std::move(fn));
}

double Scheduler::frameTime() const {
    return impl_->delta;
}

void Scheduler::addAmbient(std::shared_ptr<Ambient> ambient) {
    impl_->ambient.push_back(std::move(ambient));
}

// Discord: prostone_hel - leakd.fr
void Scheduler::setSimulation(std::shared_ptr<Ambient> simulation) {
    impl_->simulation = std::move(simulation);
}

Ambient* Scheduler::simulation() const {
    return impl_->simulation.get();
}

void Scheduler::step(double nominal) {
    Impl& s = *impl_;
    s.hold(nominal);
    const double began = s.now;
    const bool late = s.late();
    InstanceRef rs = s.runService();
    if (rs) {
        s.now += 0.0004 + 0.0012 * s.unit();
        s.fireFrameEvent(rs, "BoundRenderStep", {s.delta});
        s.sendFrameEvent(rs, "RenderStepped", {s.delta});
        s.sendFrameEvent(rs, "PreRender", {s.delta});
    }
    s.runHooks(s.renderHooks);
    s.drain();
    if (rs) {
        services::guiFrameDrawn(s.env);
        s.drain();
    }
    s.grid += nominal;
    double at = s.grid + (2 * s.unit() - 1) * kJitter;
    if (const double late = s.now + s.ahead + kLeast - at; late > 0) {
        const double taken = std::ceil(late / kFrame) * kFrame;
        s.grid += taken;
        at += taken;
        if (s.env.config.paced && s.lateGiven < kLateGiven) {
            s.lateGiven += taken;
            s.env.config.simulatedSeconds += taken;
        }
    }
    s.now = at;
    s.ahead = 0;
    ++atOnce.frames;
    ++effort::gCount.frames;
    atOnce.begin();
    double dt = s.delta = s.now - s.tick;
    s.tick = s.now;
    s.timeSteps = std::max(int64_t(s.now * kPhysicsRate), s.physicsSteps);
    double physicsDt = float(double(s.timeSteps - s.physicsSteps) / kPhysicsRate);
    ++s.frame;
    const auto advance = [&s](bool animating) {
        for (size_t i = 0; i < s.ambient.size() && !s.env.expired(); ++i)
            if (s.ambient[i]->animates() == animating) {
                s.ambient[i]->advance(s.env.L, s.now);
                s.drain();
            }
    };
    advance(false);
    s.wakeTimers(s.legacy);
    s.drain();
    if (rs)
        s.fireFrameEvent(rs, "PreAnimation", {physicsDt});
    advance(true);
    if (s.simulation && !s.env.expired()) {
        s.simulation->prepare(s.env.L);
        s.drain();
    }
    if (rs) {
        s.pass(0.000135);
        s.sendFrameEvent(rs, "Stepped", {double(float(s.gameTime())), physicsDt});
        Task between;
        between.passing = 0.00003;
        s.deferred.push_back(std::move(between));
        s.fireFrameEvent(rs, "PreSimulation", {physicsDt});
        s.fireBoundSteps(rs, "BoundAnimation");
        s.fireBoundSteps(rs, "BoundSimulation");
        s.pass(0.00012);
    }
    s.physicsSteps = s.timeSteps;
    if (s.simulation && !s.env.expired()) {
        s.simulation->advance(s.env.L, s.now);
        s.drain();
    }
    if (rs)
        s.fireFrameEvent(rs, "PostSimulation", {physicsDt});
    s.pass(0.000013);
    s.wakeTimers(s.timers);
    if (rs)
        s.sendFrameEvent(rs, "Heartbeat", {dt});
    s.drain();
    s.runChunk();
    s.drain();
    s.runHooks(s.frameHooks);
    s.drain();
    if (!s.outsides.empty())
        s.handOver();
    if (late)
        s.wentLate(s.now - began);
}

// by LeakD - leakd.fr
void Scheduler::run() {
    Impl& s = *impl_;
    Config& config = s.env.config;
    if (s.span < 0)
        s.span = config.simulatedSeconds;
    s.drain();
    s.why.clear();
    s.pace.begin(s.now);
    s.overAt = -1;
    while (!s.env.expired()) {
        if (effort::over()) {
            s.env.stopRequested = true;
            break;
        }
        if (s.env.observer && !s.owed())
            if (const auto end = s.env.observer->ends(s.now); end == CodeObserver::End::Now || (end == CodeObserver::End::Idle && !s.comes())) {
                s.unfinished = true;
                break;
            }
        s.pace.look(s.now);
        if ((s.now >= config.simulatedSeconds || (config.paced && s.pace.repeats(s.now))) && !s.late())
            if (!config.paced || !s.goesOn()) {
                s.unfinished = true;
                break;
            }
        if (!s.hangsAt.empty() && config.paced && !s.env.exploring) {
            s.newsAfter = s.pace.newsAt();
            if (s.now - s.newsAfter >= kHungQuiet) {
                s.unfinished = true;
                break;
            }
        }
        if (suppose::ownPartOver(s.env, s.pace.repeats(s.now))) {
            s.why = "the explorer needs its share of what a run may log";
            s.unfinished = true;
            break;
        }
        bool listeners = s.frameListeners() || !s.frameHooks.empty() || !s.renderHooks.empty();
        bool pending = !s.timers.empty() || !s.legacy.empty() || !s.deferred.empty() || !s.chunks.empty();
        bool wanted = false;
        for (const auto& ambient : s.ambient)
            wanted = ambient->wanted(s.now) || wanted;
        if (s.simulation)
            wanted = s.simulation->wanted(s.now) || wanted;
        wanted = wanted || s.anyOutside([](const Outside& o) { return o.wanted(); });
        if (!listeners && !pending && !wanted)
            break;
        if (!listeners && s.deferred.empty() && s.chunks.empty()) {
            double next = std::max(config.simulatedSeconds, s.awaitedUntil);
            if (!s.timers.empty())
                next = std::min(next, s.timers.begin()->first.first);
            if (!s.legacy.empty())
                next = std::min(next, s.legacy.begin()->first.first);
            for (const auto& ambient : s.ambient)
                next = std::min(next, ambient->next(s.now));
            if (s.simulation)
                next = std::min(next, s.simulation->next(s.now));
            double frames = std::floor((next - s.grid) / kFrame);
            if (frames > 1) {
                uint64_t skip = uint64_t(std::min(frames - 1, 1e12));
                if (!s.outsides.empty()) {
                    skip = std::min(skip, uint64_t(kHeldAtOnce / kFrame));
                    skip = std::min(skip, uint64_t(s.hold(double(skip) * kFrame) / kFrame + 1e-6));
                    if (s.late())
                        s.wentLate(double(skip) * kFrame);
                }
                s.skip(skip);
            }
        }
        step(kFrame);
    }
}

// leakd.fr
}
