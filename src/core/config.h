// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/json.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rbx {

namespace suppose {
struct World;
}

struct PlayerConfig {
    int64_t userId = 1;
    std::string name = "Player";
    std::string displayName = "Player";
    int accountAge = 365;
    std::string membershipType = "None";
};

struct HttpMock {
    int status = 200;
    std::string body;
    std::map<std::string, std::string> headers;
};

struct Config {
    int64_t placeId = 1818;
    int64_t gameId = 13058;
    std::string jobId = "00000000-0000-4000-8000-000000000000";
    int placeVersion = 1;
    int64_t creatorId = 1;
    std::string creatorType = "User";

    PlayerConfig player;
    std::string platform = "Windows";
    std::string systemLocale = "en-us";
    std::string timeZone = "Europe/London";

    std::string executorName = "Potassium";
    std::string executorVersion = "v2.7.6";
    int threadIdentity = 8;

// Discord: prostone_hel - leakd.fr
    double timeoutSeconds = 30;
    double simulatedSeconds = 60;
    bool paced = false;
    size_t memoryLimitMB = 1024;
    size_t processMemoryMB = 3072;
    size_t spareMemoryMB = 0;
    size_t maxLogMB = 256;
    size_t maxEvents = 2'000'000;
    bool stopWhenLogFull = false;

    std::vector<std::string> httpAllow;
    std::map<std::string, HttpMock> httpMocks;
    std::string httpRecordDir;
    std::string httpReplayDir;
    std::vector<std::string> httpPublic;
    bool httpAnyPublic = false;
    bool httpReadOnly = false;
    bool internet = false;
    bool httpEverything = false;
    bool httpCache = true;
    uint16_t downloadSeconds = 60;
    std::string httpProxy, httpProxyUser;
    std::string httpRelay, httpRelayKey;
    bool relayOnly = false, ownAddress = false;

    std::string assetKey;
    std::map<int64_t, std::string> assets;
    bool assetStandIns = true;

    std::vector<std::pair<std::string, json::Value>> globals;
    std::vector<std::pair<std::string, std::string>> typed;

    std::string logPath;
    std::string jsonlPath;
    std::string textsPath;
    bool logToStdout = true;
    bool logReads = true;
    bool logFold = true;
    bool exploreCallbacks = true;
    bool logCount = false;
    std::string hookOps;
    std::string reconstructPath;

    std::string scriptPath;
    std::string context = "executor";
    std::string chunkName;
    bool gameScripts = false;
    bool gameActivity = true;
    int otherPlayers = 5;
    std::string gamePreset = "none";
    std::shared_ptr<const json::Value> world;
    std::shared_ptr<const json::Value> account;
    uint64_t randomSeed = 0;
    double unixStart = 0;
    bool supposeMissing = true;
    uint16_t supposeSeconds = 0;
    int supposeRuns = 12;
    std::shared_ptr<suppose::World> supposed;
    std::string headHint;
};

// by LeakD - leakd.fr
bool setProxy(Config& config, const std::string& address, std::string& error);

bool parseCommandLine(int argc, const char* const* argv, Config& cfg, std::string& error, bool& help);
bool loadConfigFile(const std::string& path, Config& cfg, std::string& error);
int optionOperands(std::string_view flag);
const char* usageText();

}
