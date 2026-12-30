// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/config.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rbx::exec::system {

struct Delivery {
    bool found = false;
    std::string body;
    std::string origin;
    std::vector<std::string> contacted;
};
Delivery deliver(const std::shared_ptr<const Config>& config, int64_t id, std::chrono::steady_clock::time_point deadline);
bool beginDelivery(const std::shared_ptr<const Config>& config, int64_t id, std::chrono::steady_clock::time_point deadline);
void beginAhead(const std::shared_ptr<const Config>& config, const std::vector<int64_t>& ids, std::chrono::steady_clock::time_point deadline);

}
