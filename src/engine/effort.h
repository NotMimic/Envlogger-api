// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>

namespace rbx::effort {

struct Count {
    uint64_t bytes = 0;
    uint64_t events = 0, frames = 0;
    uint64_t clocks = 0;
    uint64_t looks = 0;
    uint64_t from = 0;
    double limit = 0;
    double most = 0;
    double cpu = 0, looked = 0;
};
extern constinit thread_local Count gCount;

void begin(double limit, bool alone = true);
double seconds();
double whole();
bool over();
constexpr double realLimit(double limit) { return 3 * limit + 5; }

}
