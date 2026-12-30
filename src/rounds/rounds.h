// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/config.h"
#include "core/log.h"
#include "engine/suppose.h"

#include <memory>
#include <string>
#include <vector>

namespace rbx {
class Env;
}

namespace rbx::rounds {

class Host {
public:
    virtual ~Host() = default;
    virtual bool open(Env& env, int run, std::string& error) = 0;
    virtual void prepare(Env& env) = 0;
    virtual bool play(Env& env, const std::string& source) = 0;
    virtual void keep(int run, bool ok, log::Events&& events) = 0;
    virtual void drop(int run) = 0;
    virtual void add(const log::Event&) {}
};

struct Result {
    std::string error;
    bool ok = false;
    int runs = 0;
    int given = 1;
    int supposing = 0;
    size_t added = 0;
    double seconds = 0;
    std::vector<std::string> left;
    std::shared_ptr<const suppose::World> world;
    std::string faithful;
};

Result run(Config config, const std::string& source, Host& host);

}
