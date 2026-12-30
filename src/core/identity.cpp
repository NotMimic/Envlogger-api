// LeakD Env Logger - by Prostone - leakd.fr
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "core/identity.h"

#include "core/config.h"
#include "core/json.h"
#include "core/text.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string_view>
#include <thread>

namespace rbx::identity {
namespace {

class Digits {
public:
    explicit Digits(uint64_t seed) : seeded_(seed != 0), state_(seed) {}
    char next(const char* digits = "0123456789abcdef") {
        if (!left_) {
            bits_ = seeded_ ? mixed() : uint64_t(device_()) << 32 | device_();
            left_ = 16;
        }
        --left_;
        const char digit = digits[bits_ & 15];
        bits_ >>= 4;
        return digit;
    }
    std::string hex(size_t n) {
        std::string out;
        while (out.size() < n)
            out += next();
        return out;
    }
    std::string guid(bool upper) {
        const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
        std::string out;
        for (const char* form = "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx"; *form; ++form)
            out += *form == 'x' ? next(digits) : *form == 'y' ? next(upper ? "89AB89AB89AB89AB" : "89ab89ab89ab89ab") : *form;
        return out;
    }

// by LeakD - leakd.fr
private:
    uint64_t mixed() {
        uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ z >> 27) * 0x94D049BB133111EBull;
        return z ^ z >> 31;
    }
    const bool seeded_;
    uint64_t state_, bits_ = 0;
    int left_ = 0;
    std::random_device device_;
};

void makeInstallation(Digits& digits, Identity& me) {
    me.hwid = digits.hex(128);
    me.clientId = digits.guid(true);
}

void makeSession(Digits& digits, Identity& me) {
    me.sessionId = digits.guid(true);
    me.playSessionId = digits.guid(false);
}

bool isHex(const std::string& s, size_t n) {
    return s.size() == n && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::filesystem::path settings() {
#ifdef _WIN32
    if (const wchar_t* given = _wgetenv(L"RBXENV_SETTINGS"); given && *given)
        return given;
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA"); local && *local)
        return std::filesystem::path(local) / "rbxenv";
#else
    if (const char* given = std::getenv("RBXENV_SETTINGS"); given && *given)
        return given;
    if (const char* config = std::getenv("XDG_CONFIG_HOME"); config && *config)
        return std::filesystem::path(config) / "rbxenv";
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home) / ".config" / "rbxenv";
#endif
    return {};
}

std::string fromPath(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// leakd.fr
bool readKept(const std::string& path, Identity& me) {
    std::FILE* file = text::openFile(path, "rb");
    if (!file)
        return false;
    char data[4096];
    const size_t n = std::fread(data, 1, sizeof data, file);
    std::fclose(file);
    std::string error;
    std::optional<json::Value> v = json::parse(std::string(data, n), &error);
    if (!v || v->type != json::Value::Type::Object)
        return false;
    me.hwid = v->getString("hwid");
    me.clientId = v->getString("clientId");
    return isHex(me.hwid, 128) && me.clientId.size() == 36;
}

std::string installation(Identity& me) {
    const std::filesystem::path folder = settings();
    std::string problem = "the settings folder is not known";
    if (!folder.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        const std::string path = fromPath(folder / "identity.json");
        if (std::FILE* file = text::openFile(path, "wbx")) {
            Digits digits(0);
            makeInstallation(digits, me);
            const std::string kept = "{\n\"about\": \"Made up at random for this installation of rbxenv, read from nothing on this computer. "
                                     "Servers know the installation by it: keep it as it is\",\n\"hwid\": \"" + me.hwid +
                                     "\",\n\"clientId\": \"" + me.clientId + "\"\n}\n";
            const bool ok = std::fwrite(kept.data(), 1, kept.size(), file) == kept.size();
            if (std::fclose(file) == 0 && ok)
                return {};
            problem = "cannot write " + path;
        } else {
            for (int attempt = 0; attempt < 20; ++attempt) {
                if (readKept(path, me))
                    return {};
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            problem = std::filesystem::exists(folder / "identity.json", ec) ? path + " cannot be read" : "cannot write " + path;
        }
    }
    Digits digits(0);
    makeInstallation(digits, me);
    return problem + ": the hardware id of this run is new, and another run will have another";
}

// by Prostone
std::optional<Identity> begun;

}

std::string& typedHwid() {
    static std::string text;
    return text;
}

std::string& typedClientId() {
    static std::string text;
    return text;
}

std::string begin(Config& config, bool reaches) {
    Identity me;
    std::string problem;
    Digits digits(config.randomSeed);
    Identity seeded;
    makeInstallation(digits, seeded);
    makeSession(digits, seeded);
    if (reaches || !config.randomSeed)
        problem = installation(me);
    else
        me = seeded;
    me.sessionId = seeded.sessionId;
    me.playSessionId = seeded.playSessionId;
    if (!typedHwid().empty())
        me.hwid = typedHwid();
    if (!typedClientId().empty())
        me.clientId = typedClientId();
    if (config.jobId == Config().jobId)
        config.jobId = digits.guid(false);
    begun = std::move(me);
    return problem;
}

const Identity& current(uint64_t seed) {
    if (begun)
        return *begun;
    static std::mutex mutex;
    static std::map<uint64_t, Identity> bySeed;
    std::lock_guard lock(mutex);
    auto [it, fresh] = bySeed.try_emplace(seed);
    if (fresh) {
        Digits digits(seed + 1);
        makeInstallation(digits, it->second);
        makeSession(digits, it->second);
        if (!typedHwid().empty())
            it->second.hwid = typedHwid();
        if (!typedClientId().empty())
            it->second.clientId = typedClientId();
    }
    return it->second;
}

// made by Prostone - leakd.fr
std::filesystem::path settingsFolder() { return settings(); }

bool relayOnly() {
    const std::filesystem::path folder = settings();
    if (folder.empty())
        return false;
    if (std::FILE* file = text::openFile(fromPath(folder / "relay-only.txt"), "rb")) {
        char data[16] = {};
        const size_t n = std::fread(data, 1, sizeof data - 1, file);
        std::fclose(file);
        return !std::string_view(data, n).starts_with("off");
    }
    std::error_code ec;
    return std::filesystem::exists(folder / "relay-only.txt", ec) || std::filesystem::exists(folder / "proxy.txt", ec);
}

bool keepRelayOnly(bool on) {
    const std::filesystem::path folder = settings();
    if (folder.empty())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    std::FILE* file = text::openFile(fromPath(folder / "relay-only.txt"), "wb");
    if (!file)
        return false;
    const bool ok = std::fputs(on ? "on\n" : "off\n", file) >= 0;
    return std::fclose(file) == 0 && ok;
}

}
