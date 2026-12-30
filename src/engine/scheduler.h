// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/outside.h"
#include "engine/signal.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct lua_State;

namespace rbx {

namespace log {
struct Event;
}

class Env;

struct SignalArgs {
    int ref;
    int count;
};

std::shared_ptr<SignalArgs> keepValues(lua_State* L, int count);
int pushValues(lua_State* co, const SignalArgs& values);

class Ambient {
public:
    virtual ~Ambient() = default;
    virtual double next(double now) = 0;
    virtual bool wanted(double now) = 0;
    virtual void prepare(lua_State*) {}
    virtual bool animates() const { return false; }
    virtual void advance(lua_State* L, double now) = 0;
};

class Scheduler {
public:
    explicit Scheduler(Env& env);
    ~Scheduler();

    double sinceFrame() const;
    double time() const;
    double clock(lua_State* L = nullptr);
    double gameTime() const;
    double worldTime() const;
    void setWorldTime(double time);

// leakd.fr
    void resume(lua_State* co, lua_State* from, int nargs);
    void defer(lua_State* co, int nargs);
    void deferTask(lua_State* co, int nargs, lua_State* from);
    void deferHandler(lua_State* co, int nargs, uint32_t callbackId, std::weak_ptr<Signal> signal);
    void delay(double seconds, lua_State* co, int nargs, const char* in = nullptr);
    void queueChunk(lua_State* co, int nargs);
    void cancel(lua_State* co);

    void deferSignal(const ConnectionRef& connection, std::shared_ptr<SignalArgs> args, std::weak_ptr<Signal> signal);
    bool deferWaiter(const ConnectionRef& connection, const std::shared_ptr<SignalArgs>& args);

    int yieldFor(lua_State* L, double seconds, const char* in = nullptr);
    int yieldLegacy(lua_State* L, double seconds);
    void spawnLegacy(lua_State* co, double seconds);
    int yieldExternal(lua_State* L, double seconds = -1);
    void wake(lua_State* co, int nargs);
    void wakeWithOld(lua_State* co, std::function<int(lua_State*)> give);
    int yieldEngine(lua_State* L, double seconds);
    int yieldUntil(lua_State* L, double seconds, const std::shared_ptr<Outside>& what);

    void addOutside(std::shared_ptr<Outside> what);
    double waited() const;
    void settle();

    void onFinish(lua_State* co, std::function<void(lua_State* co, int status)> done);

    void addFrameHook(std::function<bool(lua_State*)> fn);
    void addRenderHook(std::function<bool(lua_State*)> fn);
    double frameTime() const;
    void addAmbient(std::shared_ptr<Ambient> ambient);
    void setSimulation(std::shared_ptr<Ambient> simulation);
    Ambient* simulation() const;

    void run();
    double span() const;
    bool unfinished() const;
    uint64_t kindOf(const log::Event& event);
    const std::string& endedWhy() const;
    void hangs(const std::string& how);
    std::string hung() const;
    void explored();
    void setQuiet(double seconds);
    void happened(const log::Event& event);
    void step(double dt);

// by Prostone
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
