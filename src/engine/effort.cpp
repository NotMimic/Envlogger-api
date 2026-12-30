// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/effort.h"

#include "engine/cpu_time.h"
#include "engine/pace.h"

namespace rbx::effort {

constinit thread_local Count gCount;

constexpr double kSafepoint = 15e-9, kByte = 0.3e-9, kEvent = 3e-6, kFrame = 22e-6, kLook = 0.14e-6, kClock = 80e-9;
constexpr double kMore = 1.25, kMuchMore = 4;
constexpr double kRebuilt = 5e-6;

void begin(double limit, bool alone) {
    gCount = {};
    gCount.from = safepoints();
    gCount.limit = limit;
    gCount.cpu = cpuSeconds();
    gCount.most = limit * (alone ? kMore : kMuchMore);
}

double seconds() {
    const Count& c = gCount;
    return double(safepoints() - c.from) * kSafepoint + double(c.bytes) * kByte + double(c.events) * kEvent + double(c.frames) * kFrame + double(c.looks) * kLook + double(c.clocks) * kClock;
}

double whole() { return seconds() + double(gCount.events) * kRebuilt; }

bool over() {
    Count& c = gCount;
    const double now = seconds();
    if (now >= c.limit)
        return true;
    if (now - c.looked < 0.1)
        return false;
    c.looked = now;
    if (cpuSeconds() - c.cpu < c.most)
        return false;
    c.limit = 0;
    return true;
}

}
