// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "web/fetched.h"
#include "web/logfile.h"
#include "web/versions.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace web {

struct RunOptions {
    bool fetch = false;
    bool followAll = false;
    bool operations = false;
    bool suppose = true;
    bool keepDownloads = true;
    std::string key;
    std::string hwid;
    std::string allowPost;
    bool noKey = false;
    std::string context = "executor";
    std::string executorName;
    std::string executorVersion;
    std::string placeId;
    std::string userName;
    int timeoutSeconds = 30;
    std::vector<std::string> allowHosts;
    bool internet = false;
    bool proxied = false;
};

struct ServerConfig {
    std::string home;
    std::filesystem::path directory;
    int maxConcurrent = 2;
    int maxQueue = 8;
    int keepRuns = 5;
    uint64_t maxStoredBytes = uint64_t(1536) << 20;
    size_t maxScriptBytes = 16u << 20;
    int memoryMB = 1024;
    int maxLogMB = 256;
    int maxEvents = 2'000'000;
    int jobMemoryMB = 3072;
    int spareMB = -1;
    int maxTimeoutSeconds = 120;
    int graceSeconds = 45;
    bool internet = true;
    std::filesystem::path assetKeyFile;
    std::string proxy;
    int port = 0;
};

// made by Prostone - leakd.fr
enum class Status { Finished, ScriptError, EndlessLoop, TimeLimit, MemoryLimit, Crashed, EngineError, Stopped };
const char* statusName(Status status);

enum class State { Queued, Running, Done };

struct Outcome {
    Status status = Status::EngineError;
    std::string detail;
    unsigned long exitCode = 0;
    double seconds = 0;
    uint64_t logBytes = 0, recordBytes = 0, scriptBytes = 0;
};

struct Run {
    std::string id;
    RunOptions options;
    std::filesystem::path directory;
    std::atomic<bool> cancel{false};

    State state = State::Queued;
    std::chrono::steady_clock::time_point started{};
    Outcome outcome;
    EventLog log;
    Fetched fetched;
    int64_t engineBuilt = 0;
    int build = 0;

    std::mutex liveMutex;
    std::unique_ptr<EventLog> live;
    bool whole = false;
    std::atomic<bool> unread{false};

    std::mutex foldMutex;
    bool unfoldable = false;

    Run() = default;
    Run(const Run&) = delete;
    ~Run();
};

struct RunSnapshot {
    State state = State::Queued;
    int queuePosition = 0;
    bool noMemory = false;
    double elapsed = 0;
    uint64_t logBytes = 0;
    int further = 0;
};

// LeakD Env Logger
class RunManager {
public:
    RunManager(const ServerConfig& config, const Versions& versions);
    ~RunManager();

    std::shared_ptr<Run> submit(const std::string& source, RunOptions options, std::string& error);
    std::shared_ptr<Run> find(const std::string& id);
    void cancel(const std::string& id);
    RunSnapshot snapshot(const Run& run);
    std::string quiet(std::string text, const RunOptions& options) const;
    bool live(Run& run, const std::function<void(EventLog&)>& look);
    std::filesystem::path folded(Run& run);
    bool wholeText(const Run& run, uint64_t id, std::string& out) const;
    void await(const Run& run, std::chrono::milliseconds most, bool begins);
    void shutdown();

    bool closeWhenIdle(const std::function<bool()>& giveUp);
    bool closing();
    void leave();

private:
    void work();
    void execute(Run& run);
    void finish(const std::shared_ptr<Run>& run);
    void evict();
    void later();
    static void readLog(Run& run);
    static void follow(Run& run, std::chrono::milliseconds most);
    bool roomy() const;
    void adopt();
    static void gather(Run& run);
    static void measure(Run& run);
    void join();

    const ServerConfig config_;
    const Versions& versions_;
    std::mutex mutex_;
    std::condition_variable wake_, idle_, chores_;
    std::deque<std::shared_ptr<Run>> queue_;
    std::map<std::string, std::shared_ptr<Run>> runs_;
    std::deque<std::string> finished_;
    std::vector<std::thread> workers_;
    std::thread after_;
    std::vector<std::shared_ptr<Run>> unread_;
    std::shared_ptr<Run> toFold_;
    std::atomic<bool> leaving_{false};
    size_t pending_ = 0;
    int running_ = 0;
    bool stopping_ = false;
    bool closing_ = false;
    int awaiting_ = 0;
    std::once_flag settled_;
    std::atomic<bool> told_{false};
};

// by LeakD
}
