// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/awaited.h"

#include "engine/internal.h"
#include "engine/scheduler.h"
#include "exec/system/beside.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <utility>

namespace rbx::exec::system {

void Awaited::run() {
    const Clock::time_point begun = begun_;
    try {
        work();
    } catch (const std::exception&) {
    }
    took_ = std::chrono::duration<double>(Clock::now() - begun).count();
    done_.store(true, std::memory_order_release);
    bell().ring();
}

bool Awaited::deliver(lua_State* L) {
    if (told_)
        return false;
    if (!waiter.expired() || !arrived())
        return true;
    told_ = true;
    stateOf(L).awaited.erase(id_);
    tell(L, true);
    return false;
}

void Awaited::leave(lua_State* L) {
    if (std::exchange(told_, true))
        return;
    stateOf(L).awaited.erase(id_);
    tell(L, arrived());
}

bool Awaited::sleep(std::chrono::steady_clock::time_point until) {
    for (;;) {
        const uint64_t rung = bell().rung();
        if (arrived())
            return true;
        if (Clock::now() >= until)
            return false;
        bell().wait(rung, until);
    }
}

// by LeakD - leakd.fr
int Awaited::finish(lua_State* L) {
    const std::shared_ptr<Awaited> self = shared_from_this();
    const bool came = sleep(envOf(L).deadline);
    if (!std::exchange(told_, true))
        tell(L, came);
    return give(L, came);
}

int waitFor(lua_State* L, std::shared_ptr<Awaited> what, double seconds, bool begun) {
    Env& env = envOf(L);
    State& state = stateOf(L);
    what->begun_ = Outside::Clock::now();
    if (begun)
        what->done_.store(true, std::memory_order_release);
    else if (!beside([what] { what->run(); }))
        what->run();
    if (!lua_isyieldable(L)) {
        what->told_ = true;
        what->tell(L, what->sleep(env.deadline));
        raiseError(L, "attempt to yield across a metamethod/C-call boundary");
    }
    what->due_ = env.scheduler->time() + kLatency;
    what->id_ = ++state.lastAwaited;
    state.awaited[what->id_] = what;
    lua_settop(L, 0);
    lua_pushinteger(L, -what->id_);
    env.scheduler->addOutside(what);
    return env.scheduler->yieldUntil(L, std::max(seconds, kLatency), what);
}

int resumeResults(lua_State* L, int) {
    const int count = lua_tointeger(L, 1);
    if (count < 0) {
        State& state = stateOf(L);
        const auto at = state.awaited.find(-count);
        if (at == state.awaited.end())
            return 0;
        const std::shared_ptr<Awaited> what = std::move(at->second);
        state.awaited.erase(at);
        lua_settop(L, 0);
        return what->finish(L);
    }
    lua_rawcheckstack(L, count);
    for (int i = 0; i < count; ++i)
        lua_pushvalue(L, 2 + i);
    return count;
}

// leakd.fr
}
