// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/system.h"

#include "core/keywords.h"
#include "core/outcome.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace rbx::exec::system {
namespace {

constexpr size_t kMaxClipboard = 16u << 20;
constexpr size_t kMaxQueuedCode = 256u << 20;

int consoleNothing(lua_State*) {
    return 0;
}

void written(lua_State* L, const std::string& text) {
    std::string& shown = stateOf(L).consoleText;
    shown.append(text, text.size() > 800 ? text.size() - 800 : 0, std::string::npos);
    if (shown.size() > 800)
        shown.erase(0, shown.size() - 800);
}

int consoleClear(lua_State* L) {
    stateOf(L).consoleText.clear();
    return 0;
}

int consoleTitle(lua_State* L) {
    stateOf(L).consoleTitle = checkString(L, 1).substr(0, 200);
    return 0;
}

int consoleText(lua_State* L) {
    written(L, checkString(L, 1));
    return 0;
}

// LeakD Env Logger
int consolePrint(lua_State* L) {
    static constexpr std::string_view colors[] = {
        "black", "blue", "green", "cyan", "red", "magenta", "purple", "yellow", "white"};
    std::string text = checkString(L, 1);
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* color = lua_tostring(L, 2);
        if (std::find(std::begin(colors), std::end(colors), std::string_view(color)) == std::end(colors))
            luaL_argerrorL(L, 2, "invalid color");
    }
    written(L, text);
    return 0;
}

void tellTyped(lua_State* L, const char* how, const std::string& text) {
    if (std::exchange(stateOf(L).consoleTold[*how ? 0 : 1], true) || threadInfo(L).internal)
        return;
    log::Event e;
    e.kind = log::Kind::Hint;
    e.member = *how ? log::kTypedIn : "";
    e.target = how;
    e.receiver.type = log::Value::Type::Userdata;
    e.receiver.text = "the console";
    e.results.push_back(log::captureString(text.data(), text.size()));
    if (how == log::kLeftEmpty)
        e.message = "no key was given: the console gets an empty line, because a real host may be asked about it (--type KEY)";
    else if (how == log::kTypedPlaceholder)
        e.message = "no key was given: \"" + text + "\" is typed in the console to see what the script answers (--type KEY)";
    else
        e.message = "the text you gave is typed in the console";
    logEvent(L, std::move(e));
}

int consoleInput(lua_State* L) {
    static const std::string noKey = "no-key-given", nothing;
    State& state = stateOf(L);
    const Config& config = envOf(L).config;
    const bool key = keywords::aboutKey(state.consoleText) || (state.consoleText.empty() && keywords::aboutKey(state.consoleTitle));
    state.consoleAsksKey = state.consoleAsksKey || key;
    const std::string words = keywords::lowered(state.consoleTitle + "\n" + state.consoleText);
    const std::string* given = nullptr;
    for (const auto& [name, text] : config.typed) {
        if (name.empty()) {
            if (!given && (key || !state.consoleAsksKey))
                given = &text;
        } else if (words.find(name) != std::string::npos) {
            given = &text;
            break;
        }
    }
    if (given) {
        tellTyped(L, key ? log::kTypedByUser : "", *given);
    } else if (key && config.typed.empty()) {
        const bool live = !config.httpAllow.empty() || !config.httpPublic.empty() || config.httpAnyPublic || config.internet;
        given = live ? &nothing : &noKey;
        tellTyped(L, live ? log::kLeftEmpty : log::kTypedPlaceholder, *given);
    }
    state.consoleText.clear();
    lua_settop(L, 0);
    pushString(L, given ? *given : nothing);
    return yieldResults(L, 1, 1.0);
}

// by LeakD
int setText(lua_State* L) {
    int type = lua_type(L, 1);
    if (type != LUA_TSTRING && type != LUA_TNUMBER && type != LUA_TBOOLEAN)
        luaL_argerrorL(L, 1, "string/number/boolean expected");
    size_t length = 0;
    const char* shown = luaL_tolstring(L, 1, &length);
    if (length > kMaxClipboard)
        fail(L, "text is too large");
    stateOf(L).clipboard.assign(shown, length);
    return 0;
}

int setClipboard(lua_State* L) {
    std::string text = checkString(L, 1);
    if (text.size() > kMaxClipboard)
        fail(L, "text is too large");
    stateOf(L).clipboard = std::move(text);
    return 0;
}

int messageBox(lua_State* L) {
    checkString(L, 1);
    checkString(L, 2);
    double flags = checkNumber(L, 3);
    unsigned bits = flags >= 0 && flags < 4294967296.0 ? static_cast<unsigned>(flags) : 0;
    static constexpr int buttons[7][3] = {{1}, {1, 2}, {3, 4, 5}, {6, 7, 2}, {6, 7}, {4, 2}, {2, 10, 11}};
    static constexpr unsigned counts[7] = {1, 2, 3, 3, 2, 2, 3};
    unsigned type = std::min(bits & 0xF, 6u);
    unsigned chosen = (bits >> 8) & 0xF;
    lua_settop(L, 0);
    lua_pushinteger(L, buttons[type][chosen < counts[type] ? chosen : 0]);
    return yieldResults(L, 1, 0.5);
}

void runQueued(Env& env) {
    std::vector<std::string> queue = stateOf(env.L).teleportQueue;
    lua_State* L = env.L;
    ownString(L, "=queue_on_teleport");
    for (const std::string& code : queue) {
        if (env.expired())
            break;
        lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
        uint32_t id = env.nextCallbackId++;
        threadInfo(co).scope = id;
        log::Event enter;
        enter.kind = log::Kind::Enter;
        enter.callbackId = id;
        enter.target = "queue_on_teleport";
        logEvent(co, std::move(enter));
        std::string error;
        bool ok = compileAndLoad(co, "=queue_on_teleport", code, 0, error);
        codeLoaded(co, "queue_on_teleport", "queue_on_teleport", code, ok ? co : nullptr, error);
        if (ok) {
            env.scheduler->resume(co, L, 0);
        } else {
            log::Event e;
            e.kind = log::Kind::Error;
            e.seq = env.nextSeq++;
            e.message = error;
            logEvent(co, std::move(e));
        }
        log::Event leave;
        leave.kind = log::Kind::Leave;
        leave.callbackId = id;
        logEvent(co, std::move(leave));
        lua_pop(L, 1);
    }
}

// Discord: prostone_hel - leakd.fr
int queueOnTeleport(lua_State* L) {
    std::string code = checkString(L, 1);
    State& state = stateOf(L);
    size_t total = code.size();
    for (const std::string& entry : state.teleportQueue)
        total += entry.size();
    if (total > kMaxQueuedCode)
        fail(L, "the teleport queue is full");
    if (CodeObserver* observer = envOf(L).observer.get())
        observer->given(L, "queue_on_teleport", "queue_on_teleport", code);
    state.teleportQueue.push_back(std::move(code));
    Env& env = envOf(L);
    if (!state.teleportExplored) {
        state.teleportExplored = true;
        env.explorations.push_back(runQueued);
    }
    return 0;
}

int clearTeleportQueue(lua_State* L) {
    stateOf(L).teleportQueue.clear();
    return 0;
}

void openConsole(Env& env) {
    for (const char* name : {"rconsolecreate", "consolecreate", "rconsoleshow", "rconsoledestroy", "consoledestroy",
             "rconsolehide"})
        global(env, name, consoleNothing);
    for (const char* name : {"rconsoleclear", "consoleclear"})
        global(env, name, consoleClear);
    for (const char* name : {"rconsolesettitle", "rconsolename", "consolesettitle"})
        global(env, name, consoleTitle);
    for (const char* name : {"rconsoleprint", "consoleprint"})
        global(env, name, consolePrint);
    for (const char* name : {"rconsoleinfo", "rconsolewarn", "consolewarn", "rconsoleerror", "rconsoleerr", "consoleerror"})
        global(env, name, consoleText);
    for (const char* name : {"rconsoleinput", "consoleinput"})
        global(env, name, consoleInput, resumeResults);
    for (const char* name : {"setclipboard", "toclipboard"})
        global(env, name, setText);
    global(env, "setrbxclipboard", setClipboard);
    for (const char* name : {"messagebox", "messageboxasync"})
        global(env, name, messageBox, resumeResults);
    for (const char* name : {"queue_on_teleport", "queueonteleport"})
        global(env, name, queueOnTeleport);
    for (const char* name : {"clear_teleport_queue", "clearqueueonteleport", "clearteleportqueue"})
        global(env, name, clearTeleportQueue);
}

// by LeakD - leakd.fr
const Module kModule{openConsole};

}
}
