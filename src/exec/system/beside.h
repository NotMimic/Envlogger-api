// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <functional>

namespace rbx::exec::system {

bool beside(std::function<void()> work, bool soon = true);

}
