// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace web {

struct ProcessLimits {
    double hardTimeoutSeconds = 75;
    size_t memoryBytes = size_t(3) << 30;
    std::vector<std::pair<std::string, std::string>> environment;
    bool network = true;
};

struct ProcessOutcome {
    bool started = false;
    std::string error;
    unsigned long exitCode = 0;
    bool timedOut = false;
    bool cancelled = false;
    bool memoryLimit = false;
    std::string errorOutput;
    double seconds = 0;
    const char* wall = "none";
    std::string wallProblem;
};

ProcessOutcome runProcess(const std::filesystem::path& exe, const std::vector<std::string>& args,
    const std::filesystem::path& directory, const ProcessLimits& limits, const std::atomic<bool>& cancel);

void appendArgument(std::wstring& commandLine, std::wstring_view argument);

}
