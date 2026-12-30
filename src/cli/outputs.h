// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"

#include <atomic>
#include <string>

namespace rbx::cli {

class Outputs {
public:
    explicit Outputs(log::Options asked);
    ~Outputs();
    Outputs(const Outputs&) = delete;
    Outputs& operator=(const Outputs&) = delete;

    bool open(log::Logger& log, int run, std::string& error);
    void keep(int run);
    void drop(int run);
    void add(const log::Event& event);
    void show();
    bool kept() const { return kept_ != 0; }

private:
    std::string pathOf(const std::string& asked, int run) const;
    log::Options asked_;
    std::string text_;
    bool own_ = false;
    std::atomic<int> kept_{0};
    std::atomic<bool> shown_{false};
};

}
