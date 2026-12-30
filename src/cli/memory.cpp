// LeakD Env Logger - by Prostone - leakd.fr
#include "cli/memory.h"

#include "core/config.h"
#include "engine/env.h"

#include <algorithm>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace rbx::cli {

#if defined(_WIN32) && !defined(__SANITIZE_ADDRESS__)

namespace {

constexpr size_t kMB = size_t(1) << 20;
constexpr size_t kSmall = 384 * kMB;
constexpr int kLooks = 3;

size_t gLimit = 0;

int ownLimit() {
    PROCESS_MEMORY_COUNTERS_EX mine{};
    PERFORMANCE_INFORMATION machine{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mine), sizeof mine) ||
        !GetPerformanceInfo(&machine, sizeof machine) || machine.CommitLimit < machine.CommitTotal)
        return 0;
    const size_t mayTake = mine.PrivateUsage < gLimit ? gLimit - mine.PrivateUsage : 0;
    return (machine.CommitLimit - machine.CommitTotal) * machine.PageSize >= mayTake ? int(gLimit / kMB) : 0;
}

}

void holdMemory(const Config& config) {
    if (GetPriorityClass(GetCurrentProcess()) == NORMAL_PRIORITY_CLASS)
        SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    size_t limit = config.processMemoryMB * kMB;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    if (QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &info, sizeof info, nullptr)) {
        if (info.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY)
            limit = std::min(limit, info.ProcessMemoryLimit);
        if (info.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_JOB_MEMORY)
            limit = std::min(limit, info.JobMemoryLimit);
    }
    gLimit = limit;
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job)
        return;
    info = {};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    info.ProcessMemoryLimit = limit;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info) || !AssignProcessToJobObject(job, GetCurrentProcess())) {
        CloseHandle(job);
        return;
    }
    Env::ownLimit = ownLimit;
}

// Discord: prostone_hel - leakd.fr
MemoryWatch::MemoryWatch(const Config& config) : limit_(gLimit ? gLimit : config.processMemoryMB * kMB) {
    MEMORYSTATUSEX machine{};
    machine.dwLength = sizeof machine;
    const size_t whole = GlobalMemoryStatusEx(&machine) ? size_t(machine.ullTotalPhys) : 0;
    spare_ = config.spareMemoryMB ? config.spareMemoryMB * kMB : std::clamp(whole / 32, 256 * kMB, 1024 * kMB);
}

int MemoryWatch::tooMuch() {
    PROCESS_MEMORY_COUNTERS_EX mine{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mine), sizeof mine))
        return 0;
    const size_t used = mine.PrivateUsage;
    if (used > limit_ / 10 * 9)
        return int(used / kMB);
    if (used < kSmall) {
        low_ = 0;
        return 0;
    }
    MEMORYSTATUSEX machine{};
    machine.dwLength = sizeof machine;
    const bool low = GlobalMemoryStatusEx(&machine) && (machine.ullAvailPhys < spare_ || machine.ullAvailPageFile < spare_);
    low_ = low ? low_ + 1 : 0;
    return low_ >= kLooks ? int(used / kMB) : 0;
}

#else

void holdMemory(const Config&) {}
MemoryWatch::MemoryWatch(const Config&) {}
int MemoryWatch::tooMuch() { return 0; }

#endif

}
