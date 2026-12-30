// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>

namespace rbx {
struct Config;
}

namespace rbx::cli {

void holdMemory(const Config& config);

class MemoryWatch {
public:
    explicit MemoryWatch(const Config& config);
    int tooMuch();

private:
    size_t limit_ = 0, spare_ = 0;
    int low_ = 0;
};

}
