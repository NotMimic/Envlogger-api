// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>

namespace rbx {

struct FlagSetting {
    const char* name;
    int value;
    bool isBool;
};

extern const FlagSetting kRobloxFlags[];
extern const std::size_t kRobloxFlagCount;

void applyRobloxFlags();

}
