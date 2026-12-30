// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

namespace rbx {

class Signal;
struct SignalArgs;
using SignalRef = std::shared_ptr<Signal>;

struct Connection {
    uint32_t id = 0;
    int funcRef = 0;
    int threadRef = 0;
    bool connected = true;
    bool enabled = true;
    bool once = false;
    bool pending = false;
    bool orphaned = false;
    bool ran = false;
    bool foreign = false;
    int queued = 0;
    int inspected = 0;
    std::shared_ptr<lua_State*> vm;
    double priority = 0;
    std::function<void(lua_State*, const SignalArgs&)> relay;
    std::weak_ptr<Signal> signal;

    Connection() = default;
    ~Connection() { release(); }
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    void hold(lua_State* L, int functionIdx);
    void release();
};
using ConnectionRef = std::shared_ptr<Connection>;

class Signal : public std::enable_shared_from_this<Signal> {
public:
    std::string name;
    std::string shown;
    std::weak_ptr<Instance> owner;
    std::vector<ConnectionRef> connections;
    bool listed = false;

// by Prostone
    bool hasListeners() const;
    std::string shownName() const;
    void fire(lua_State* L, const std::function<int(lua_State*)>& pushArgs);
    void fireValues(lua_State* L, const std::vector<Variant>& args);
};

SignalRef instanceSignal(const InstanceRef& instance, std::string_view name);
SignalRef makeSignal(std::string name);
void pushSignal(lua_State* L, const SignalRef& signal);
SignalRef toSignal(lua_State* L, int idx);
void pushConnection(lua_State* L, const ConnectionRef& connection);
ConnectionRef toConnection(lua_State* L, int idx);
void disconnect(lua_State* L, const ConnectionRef& connection);
void releaseHandler(Connection& connection);

class RunningHandler {
public:
    explicit RunningHandler(ConnectionRef connection) : connection_(std::move(connection)) { ++connection_->queued; }
    ~RunningHandler() {
        --connection_->queued;
        releaseHandler(*connection_);
    }
    RunningHandler(const RunningHandler&) = delete;
    RunningHandler& operator=(const RunningHandler&) = delete;

private:
    ConnectionRef connection_;
};

}
