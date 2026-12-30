// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include <string>
#include <vector>

namespace rbx::recon {

std::string reconstruct(const log::Events& events, bool brief = false);
std::string reconstruct(log::Events&& events, bool brief = false);

}
