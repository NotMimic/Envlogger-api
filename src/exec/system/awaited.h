// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/outside.h"
#include "exec/system/system.h"

#include <atomic>
#include <memory>

struct lua_State;

namespace rbx::exec::system {

constexpr double kLatency = 0.1;

class Awaited : public Outside, public std::enable_shared_from_this<Awaited> {
public:
    bool arrived() const final { return done_.load(std::memory_order_acquire); }
    double took() const final { return took_; }
    double patience(double seconds) const final { return !arrived() && !waiter.expired() ? seconds : 0; }
    bool owed(double) const final { return !told_ && !waiter.expired(); }
    bool late(double now) const final { return owed(now) && now > due_; }
    bool settles() const final { return !told_; }
    bool deliver(lua_State* L) final;
    void leave(lua_State* L) final;

protected:
    virtual void work() = 0;
    virtual void tell(lua_State*, bool came) = 0;
    virtual int give(lua_State* L, bool came) = 0;

private:
    friend int waitFor(lua_State* L, std::shared_ptr<Awaited> what, double seconds, bool begun);
    friend int resumeResults(lua_State* L, int status);
    void run();
    int finish(lua_State* L);
    bool sleep(std::chrono::steady_clock::time_point until);

    Clock::time_point begun_{};
    double took_ = 0;
    std::atomic<bool> done_{false};
    bool told_ = false;
    int id_ = 0;
    double due_ = 0;
};

int waitFor(lua_State* L, std::shared_ptr<Awaited> what, double seconds = kLatency, bool begun = false);

// leakd.fr
}
