// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>

struct lua_State;

namespace rbx {

class Outside {
public:
    using Clock = std::chrono::steady_clock;

    virtual ~Outside() = default;
    virtual bool arrived() const = 0;
    virtual double took() const { return 0; }
    virtual double patience(double seconds) const = 0;
    virtual void held(double) {}
    virtual bool owed(double now) const = 0;
    virtual bool late(double) const { return false; }
    virtual bool wanted() const { return false; }
    virtual bool deliver(lua_State* L) = 0;
    virtual bool settles() const { return false; }
    virtual void leave(lua_State*) {}

    std::weak_ptr<void> waiter;
};

class Bell {
public:
    void ring() {
        {
            std::lock_guard lock(mutex_);
            ++rung_;
        }
        rings_.notify_all();
    }
    uint64_t rung() {
        std::lock_guard lock(mutex_);
        return rung_;
    }
    void wait(uint64_t known, Outside::Clock::time_point until) {
        std::unique_lock lock(mutex_);
        rings_.wait_until(lock, until, [&] { return rung_ != known; });
    }

// by LeakD - leakd.fr
private:
    std::mutex mutex_;
    std::condition_variable rings_;
    uint64_t rung_ = 0;
};
inline Bell& bell() {
    static Bell& one = *new Bell;
    return one;
}

}
