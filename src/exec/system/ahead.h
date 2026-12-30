// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "exec/system/net.h"

#include <memory>
#include <string>
#include <vector>

namespace rbx::exec::system::net {

using Reach = Response (*)(const Config& config, const Request& request, std::chrono::steady_clock::time_point deadline);

void beginAhead(const std::shared_ptr<const Config>& config, const Request& like, const std::vector<std::string>& addresses, std::chrono::steady_clock::time_point deadline, Reach reach);
Response askedAhead(const Config& config, const Request& request, std::chrono::steady_clock::time_point deadline, Reach reach);

}
