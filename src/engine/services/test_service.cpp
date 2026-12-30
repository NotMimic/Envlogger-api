// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

namespace rbx::services {
void logMessageLater(lua_State* L, const std::string& message, int messageType);
namespace {

struct Counts {
    int tests = 0, warnings = 0, errors = 0;
};

enum class Level { Info = 1, Warning = 2, Error = 3 };

void say(lua_State* L, Level level, const std::string& text, int source) {
    InstanceRef from = lua_isnoneornil(L, source) ? nullptr : checkObject(L, source);
    const int line = int(optNumber(L, source + 1, 0, "int"));
    const std::string message = "TestService" + (from ? "." + from->name + "(" + std::to_string(line) + ")" : std::string()) + ": " + text;
    log::Event e;
    e.kind = log::Kind::Output;
    e.seq = envOf(L).nextSeq++;
    e.target = level == Level::Info ? "print" : level == Level::Warning ? "warn" : "error";
    e.message = message;
    e.member = "TestService";
    logEvent(L, std::move(e));
    logMessageLater(L, message, int(level));
}

int message(lua_State* L) {
    say(L, Level::Info, checkString(L, 2), 3);
    return 0;
}

int checkpoint(lua_State* L) {
    say(L, Level::Info, "checkpoint " + checkString(L, 2), 3);
    return 0;
}

template <bool Fatal>
int fail(lua_State* L) {
    Counts& counts = stateOf<Counts>(self(L));
    ++counts.tests;
    ++counts.errors;
    say(L, Level::Error, (Fatal ? "fatal " : "") + checkString(L, 2), 3);
    return 0;
}

// by LeakD - leakd.fr
template <Level Loud, bool Fatal = false>
int check(lua_State* L) {
    Counts& counts = stateOf<Counts>(self(L));
    ++counts.tests;
    if (lua_toboolean(L, 2))
        return 0;
    ++(Loud == Level::Warning ? counts.warnings : counts.errors);
    say(L, Loud, (Fatal ? "fatal " : "") + checkString(L, 3), 4);
    return 0;
}

template <int Counts::*Member>
void count(lua_State* L, const InstanceRef& service) {
    lua_pushinteger(L, stateOf<Counts>(service).*Member);
}

int done(lua_State*) { return 0; }

}

void openTestService() {
    const char* cls = "TestService";
    registerMethod(cls, "Message", message);
    registerMethod(cls, "Checkpoint", checkpoint);
    registerMethod(cls, "Error", fail<false>);
    registerMethod(cls, "Fail", fail<true>);
    registerMethod(cls, "Check", check<Level::Error>);
    registerMethod(cls, "Require", check<Level::Error, true>);
    registerMethod(cls, "Warn", check<Level::Warning>);
    registerMethod(cls, "Done", done);
    registerProperty(cls, "TestCount", count<&Counts::tests>, nullptr);
    registerProperty(cls, "WarnCount", count<&Counts::warnings>, nullptr);
    registerProperty(cls, "ErrorCount", count<&Counts::errors>, nullptr);
}

}
