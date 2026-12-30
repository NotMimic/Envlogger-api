// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"
#include "exec/exec.h"
#include "exec/system/vfs.h"

#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace rbx {
class Signal;
}

namespace rbx::exec::system {

namespace net {
struct Request;
}

struct State {
    Vfs vfs;
    std::mt19937_64 random;
    std::string assetSalt;
    std::string clipboard;
    std::string consoleTitle, consoleText;
    bool consoleAsksKey = false;
    bool consoleTold[2] = {};
    std::vector<std::string> teleportQueue;
    bool teleportExplored = false;
    bool raknetExplored = false;
    double fpsCap = 60;
    std::vector<std::pair<std::string, std::string>> fflagOverrides;
    size_t openSockets = 0;
    std::set<std::string> keptBack;
    std::map<int, std::shared_ptr<class Awaited>> awaited;
    int lastAwaited = 0;
    std::shared_ptr<const Config> network;
    int assetLooks = 0;
    size_t drawings = 0;
    struct PaintEvent {
        std::shared_ptr<Signal> signal;
        int ref = 0;
    };
    std::map<int, PaintEvent> paint;
    bool painting = false;
    bool inPaint = false;
    int paintIdle = 0;
    int addressLooks = 0;
    std::map<const std::string*, std::string> codes;
    bool tellsAhead = false;
};

// LeakD Env Logger
State& stateOf(lua_State* L);

std::shared_ptr<const Config> networkOf(lua_State* L);

void keepOwner(lua_State* L, std::string& text, bool leaves, const std::string& host);

std::string checkString(lua_State* L, int idx);
double checkNumber(lua_State* L, int idx);
std::string checkMethodString(lua_State* L, int idx);
void pushString(lua_State* L, std::string_view s);
[[noreturn]] void fail(lua_State* L, const std::string& message);

void logDecoded(lua_State* L, const char* via, std::string_view text);

int yieldResults(lua_State* L, int count, double seconds);
int resumeResults(lua_State* L, int status);

int fetch(lua_State* L, const char* via, const net::Request& request);

void global(Env& env, const char* name, lua_CFunction fn, lua_Continuation cont = nullptr);

void pushMethod(lua_State* L, const char* logName, const char* name, lua_CFunction fn);

void pushOpenLibrary(Env& env, const char* name);

bool compileForCaller(lua_State* L, const std::string& chunkName, const std::string& source, std::string& error);

}
