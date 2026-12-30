// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"

#include <memory>
#include <string>

namespace rbx::log {

class Compactor {
public:
    Compactor();
    ~Compactor();
    void add(const Event& e, const std::string& line, std::string& out);
    void finish(std::string& out);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
