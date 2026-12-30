// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace web {

struct Asset {
    std::string type, body;
};
using Assets = std::map<std::string, Asset>;

bool loadAssets(const std::filesystem::path& directory, Assets& out, std::string& page, std::string& error);

struct Version {
    int build = 0;
    int64_t timeMs = 0;
    std::filesystem::path engine;
    std::string server;
    std::string page;
    Assets assets;
    std::vector<std::string> changed;
    std::vector<std::string> sources;
    std::shared_ptr<void> lease;
};
using VersionPtr = std::shared_ptr<const Version>;

int currentBuild(const std::filesystem::path& dist);
std::filesystem::path versionFolder(const std::filesystem::path& dist, int build);
VersionPtr loadVersion(const std::filesystem::path& dist, int build, std::string& error);

class Versions {
public:
    explicit Versions(VersionPtr first);
    ~Versions();
    Versions(const Versions&) = delete;

// by Prostone
    void follow(const std::filesystem::path& dist);
    VersionPtr current() const;
    VersionPtr holding(const std::string& page) const;

    uint64_t wait(uint64_t seen, std::chrono::milliseconds patience) const;
    uint64_t serial() const;
    void close();
    bool closed() const;

private:
    void watch(std::filesystem::path dist);

    mutable std::mutex mutex_;
    mutable std::condition_variable changed_;
    std::deque<VersionPtr> held_;
    uint64_t serial_ = 1;
    bool closed_ = false;
    void* stop_ = nullptr;
    std::thread watcher_;
};

}
