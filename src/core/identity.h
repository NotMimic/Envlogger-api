// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace rbx {

struct Config;

namespace identity {

struct Identity {
    std::string hwid;
    std::string clientId;
    std::string sessionId;
    std::string playSessionId;
};

std::string begin(Config& config, bool reaches);
const Identity& current(uint64_t seed);

std::string& typedHwid();
std::string& typedClientId();

std::filesystem::path settingsFolder();

bool relayOnly();
bool keepRelayOnly(bool on);

}
}
