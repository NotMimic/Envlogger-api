// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/config.h"
#include "fetch/collector.h"
#include "fetch/snippet.h"

#include <memory>
#include <string>

namespace rbx::fetch {

class Session {
public:
    int prepare(int argc, const char* const* argv, Config& config, std::string& source);
    void hideKeys();
    void attach(Env& env);
    bool ended() const { return collector_ && collector_->ended(); }
    void finish(const std::string& why) noexcept;
    void cleanLog() noexcept;

private:
    void writePretty();

    std::string folder_;
    std::string log_;
    Hidden hidden_;
    std::vector<Key> keys_;
    Limits limits_;
    bool pretty_ = false, whole_ = false;
    std::shared_ptr<Collector> collector_;
};

const char* usageText();

}
