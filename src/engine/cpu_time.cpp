// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/cpu_time.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>

double rbx::cpuSeconds() {
    FILETIME begun, ended, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &begun, &ended, &kernel, &user))
        return 0;
    const auto seconds = [](const FILETIME& t) { return double(uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 1e7; };
    return seconds(kernel) + seconds(user);
}
#else
#include <ctime>

double rbx::cpuSeconds() { return double(std::clock()) / CLOCKS_PER_SEC; }
#endif
