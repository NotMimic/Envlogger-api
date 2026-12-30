// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/config.h"
#include "core/hash_set.h"
#include "core/log.h"
#include "core/types.h"
#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <unordered_set>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace rbx {

constexpr int kInternalMemcat = 1;

class CodeObserver;
class Scheduler;
class Signal;
struct ApiDesc;

struct YieldFrame {
    const ApiDesc* desc;
    bool logged;
    log::Event event;
    int own = 0;
};

struct GameHook {
    log::Event enter;
    bool shown = false;
    std::optional<log::Event> passed;
    uint64_t receiver = 0;
    std::string member;
};

struct Queued {
    uint32_t timers = 0, deferred = 0;
    double at = 0;
    uint64_t sequence = 0;
    const char* in = nullptr;
    Queued() = default;
    Queued(const Queued&) {}
    Queued& operator=(const Queued&) { return *this; }
};

// by LeakD
struct ThreadInfo {
    int identity = 8;
    uint32_t scope = 0;
    InstanceRef script;
    bool coroutine = false;
    bool apart = false;
    uint64_t left = 0;
    bool internal = false;
    bool explored = false;
    bool game = false;
    std::vector<std::shared_ptr<GameHook>> gameHooks;
    bool suppressLog = false;
    const ApiDesc* current = nullptr;
    std::vector<YieldFrame> yields;
    uint64_t invoking = 0;
    bool unheard = false;
    bool starting = false;
    int laid = 0;
    Queued queued;
};

class Env {
public:
    explicit Env(Config config);
    ~Env();
    Env(const Env&) = delete;

    Config config;
    log::Logger log;
    lua_State* L = nullptr;
    std::shared_ptr<lua_State*> vm = std::make_shared<lua_State*>(nullptr);
    std::unique_ptr<Scheduler> scheduler;
    InstanceRef game;

    int (*coroutineCreate)(lua_State*) = nullptr;
    int (*coroutineWrap)(lua_State*) = nullptr;
    int renvRef = 0;
    int baseRef = 0;
    int genvRef = 0;
    std::array<void*, 13> tableNames{};

    size_t memoryUsed = 0;
    size_t engineBytes = 0;
    size_t instanceCount = 0;
    size_t memoryLimit = 0;
    bool memoryRefused = false;
    std::chrono::steady_clock::time_point started;
    std::chrono::steady_clock::time_point deadline;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> hostMemoryEnded{false};
    std::atomic<int> memorySpent{0};
    static int (*ownLimit)();

// Discord: prostone_hel - leakd.fr
    uint64_t nextSeq = 1;
    double audioActions = 0;
    uint32_t nextCallbackId = 1;
    std::vector<std::string> notices;
    std::unordered_map<uint32_t, uint64_t> said;

    std::vector<std::weak_ptr<Signal>> connectedSignals;
    std::vector<std::weak_ptr<Instance>> callbackOwners;
    std::vector<std::function<void(Env&)>> explorations;
    bool exploring = false;
    bool trackCalls = false;
    std::set<const ApiDesc*> calledApis;
    uint64_t nextInstanceId = 1;
    uint64_t firstScriptInstance = 0;
    std::vector<std::weak_ptr<Instance>> instances;
    size_t instanceCompactAt = 1024;
    std::map<std::pair<uint64_t, const void*>, bool> scriptableOverrides;
    std::string mainChunk;
    std::vector<std::string> memoryCategories;
    bool scriptsRun() const { return config.context != "executor" || config.gameScripts; }
    std::set<std::pair<uint64_t, std::string>> scriptableNames;
    struct InstanceHook {
        int ref = 0;
        const ApiDesc* method = nullptr;
        const ApiDesc* engine = nullptr;
    };
    std::unordered_map<std::string, InstanceHook> instanceHooks;
    std::shared_ptr<void> childWaits;

    std::shared_ptr<void> writeSnapshots;
    std::shared_ptr<void> assets;
    std::shared_ptr<void> guiWorld;
    std::shared_ptr<void> person;
    bool (*download)(lua_State* L, const std::string& url, std::string& body, std::string& origin) = nullptr;
    bool (*beginDownload)(lua_State* L, int64_t id, bool ahead) = nullptr;
    void (*chunkLoaded)(lua_State* L, const std::string& source) = nullptr;
    std::shared_ptr<CodeObserver> observer;
    std::shared_ptr<void> operations;
    std::atomic<int64_t> watchedNs{0};
    HashSet shownStrings;
    std::unordered_map<uint64_t, std::string> libraryNames;
    HashSet gameLooks;
    uint64_t gameLooksAgain = 0;
    bool allDecoded = false;

// by LeakD - leakd.fr
    bool expiredLogged = false;
    double wallSeconds() const;
    double scriptSeconds() const;
    double unixSeconds() const;
    double unixStart = 0;
    std::chrono::steady_clock::duration recording{};
    std::chrono::steady_clock::time_point recordingSince;
    int recordingDepth = 0;
    void beginRecording() {
        if (recordingDepth++ == 0)
            recordingSince = std::chrono::steady_clock::now();
    }
    void endRecording() {
        if (--recordingDepth > 0)
            return;
        auto spent = std::chrono::steady_clock::now() - recordingSince;
        recording += spent;
        if (recording.count() < config.timeoutSeconds * std::chrono::steady_clock::duration::period::den)
            deadline += spent;
    }
    bool expired() const { return stopRequested || std::chrono::steady_clock::now() >= deadline; }

    void pushScriptEnv(lua_State* L);

    lua_State* newScriptThread(lua_State* from, int identity);
};

Env& envOf(lua_State* L);

const char* knownTableName(lua_State* L, int idx);
ThreadInfo& threadInfo(lua_State* L);
const std::unordered_set<lua_State*>& liveThreads();

class Quietly {
public:
    explicit Quietly(lua_State* L) : info_(threadInfo(L)), before_(info_.internal) { info_.internal = true; }
    ~Quietly() { info_.internal = before_; }
    Quietly(const Quietly&) = delete;
    Quietly& operator=(const Quietly&) = delete;

private:
    ThreadInfo& info_;
    bool before_;
};

// leakd.fr
void logEvent(lua_State* L, log::Event&& event);
inline void logEvent(lua_State* L, const log::Event& event) { logEvent(L, log::Event(event)); }
enum class Looks : uint8_t { No, Always, Again };
Looks looksOf(std::string_view name);
bool leftOut(Env& env, const ThreadInfo& info, Looks looks, std::string_view name);

class Recording {
public:
    explicit Recording(Env& env) : env_(env) { env_.beginRecording(); }
    ~Recording() { env_.endRecording(); }
    Recording(const Recording&) = delete;
    Recording& operator=(const Recording&) = delete;

private:
    Env& env_;
};

bool compileAndLoad(lua_State* L, const std::string& chunkName, const std::string& source, int envIndex, std::string& error);

}
