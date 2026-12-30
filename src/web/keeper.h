// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace web {

constexpr int kHandOver = 75;

struct WorkerPlan {
    uintptr_t socket = 0;
    uintptr_t ready = 0;
    int refused = 0;
    std::wstring text() const;
    static std::optional<WorkerPlan> parse(const std::wstring& text);
};

struct KeeperTask {
    std::filesystem::path dist;
    int build = 0;
    std::vector<std::wstring> arguments;
    uintptr_t socket = 0;
    std::wstring openUrl;
};

int keepServer(const KeeperTask& task, const std::atomic<bool>& stopping);

}
