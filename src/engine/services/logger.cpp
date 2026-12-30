// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "datatypes/internal.h"
#include "engine/services/common.h"
#include "engine/signal.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <sstream>

namespace rbx::services {
namespace {

constexpr size_t kHistory = 512;
constexpr size_t kMaxMessage = 16u << 20;
constexpr int kError = 3;

struct LogEntry {
    std::string message;
    int type;
    double timestamp;
    int context;
    double hiddenAt = -1;
};
struct LogData {
    std::deque<LogEntry> history;
    size_t bytes = 0;
    std::map<std::string, InstanceRef> loggers;
};
struct LoggerData {
    std::string path;
    std::weak_ptr<Instance> parent;
    std::map<std::string, InstanceRef> children;
};

Variant messageTypeItem(int value) {
    const api::Enum* e = api::findEnum("MessageType");
    const api::EnumItem* item = e ? e->byValue(value) : nullptr;
    return item ? Variant(EnumValue{e, item}) : Variant{};
}

void drop(lua_State* L, const LogEntry& entry) {
    if (entry.context != LUA_NOREF)
        lua_unref(L, entry.context);
}

// leakd.fr
void keepValue(lua_State* L) {
    const int type = lua_type(L, -1);
    if (type <= LUA_TNUMBER || type == LUA_TSTRING)
        return;
    if (type == LUA_TFUNCTION) {
        lua_pushliteral(L, "<function>");
    } else if (InstanceRef inst = toInstance(L, -1)) {
        std::string path = inst->fullName();
        lua_pushlstring(L, path.data(), path.size());
    } else if (type == LUA_TTABLE || !dt::toVariant(L, -1)) {
        luaL_tolstring(L, -1, nullptr);
    } else {
        return;
    }
    lua_replace(L, -2);
}

void keepTable(lua_State* L, int idx) {
    lua_rawcheckstack(L, 8);
    lua_createtable(L, 0, 0);
    const int out = lua_gettop(L);
    for (bool strings : {false, true}) {
        for (int i = 0; (i = lua_rawiter(L, idx, i)) >= 0;) {
            const int key = lua_gettop(L) - 1;
            if ((lua_type(L, key) == LUA_TSTRING) == strings) {
                keepValue(L);
                luaL_tolstring(L, key, nullptr);
                lua_insert(L, -2);
                lua_rawset(L, out);
            }
            lua_settop(L, out);
        }
    }
}

std::string_view placeholder(std::string_view text, size_t at) {
    auto letter = [](unsigned char c) { return std::isalpha(c) || c == '_'; };
    size_t end = at + 1;
    while (end < text.size() && (letter(text[end]) || (end > at + 1 && std::isdigit(static_cast<unsigned char>(text[end])))))
        ++end;
    return end < text.size() && text[end] == '}' ? text.substr(at + 1, end - at - 1) : std::string_view();
}

std::string render(lua_State* L, const std::string& text, int context) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if ((c == '{' || c == '}') && i + 1 < text.size() && text[i + 1] == c) {
            out += c;
            ++i;
            continue;
        }
        const std::string_view name = c == '{' ? placeholder(text, i) : std::string_view();
        if (name.empty()) {
            out += c;
            continue;
        }
        lua_pushlstring(L, name.data(), name.size());
        lua_rawget(L, context);
        if (lua_isnil(L, -1)) {
            out += c;
        } else {
            size_t size = 0;
            const char* value = luaL_tolstring(L, -1, &size);
            out.append(value, size);
            lua_pop(L, 1);
            i += name.size() + 1;
        }
        lua_pop(L, 1);
        if (out.size() > kMaxMessage)
            raiseError(L, "not enough memory");
    }
    return out;
}

// by Prostone
void announce(lua_State* L, const InstanceRef& where, const std::string& message, int type, int context) {
    auto it = where->signals.find("MessageOut");
    if (it == where->signals.end() || !it->second->hasListeners())
        return;
    it->second->fire(L, [&](lua_State* co) {
        lua_rawcheckstack(co, 3);
        lua_pushlstring(co, message.data(), message.size());
        dt::push(co, messageTypeItem(type));
        if (context) {
            lua_pushvalue(L, context);
            lua_xmove(L, co, 1);
        } else {
            lua_newtable(co);
        }
        return 3;
    });
}

void record(lua_State* L, const std::string& message, int type, int context, bool late = false) {
    Env& env = envOf(L);
    InstanceRef service = getService(env, "LogService");
    if (!service)
        return;
    LogData& data = stateOf<LogData>(service);
    int kept = LUA_NOREF;
    if (context)
        kept = lua_ref(L, context);
    data.bytes += message.size();
    data.history.push_back({message, type, std::floor(env.unixSeconds() * 1000) / 1000, kept, late ? env.scheduler->time() : -1});
    while (data.history.size() > kHistory ||
           (data.history.size() > 1 && env.memoryUsed + env.engineBytes + data.bytes > env.memoryLimit)) {
        data.bytes -= data.history.front().message.size();
        drop(L, data.history.front());
        data.history.pop_front();
    }
    announce(L, service, message, type, context);
}

int errorToString(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_rawgetfield(L, 1, "message");
    return 1;
}

[[noreturn]] void throwLogged(lua_State* L, const std::string& message, int templateIdx, int context) {
    lua_rawcheckstack(L, 6);
    for (const char* field : {"message", "template", "context", "stack", "__tostring"})
        ownString(L, field);
    lua_createtable(L, 0, 4);
    lua_pushlstring(L, message.data(), message.size());
    lua_setfield(L, -2, "message");
    lua_pushvalue(L, templateIdx);
    lua_setfield(L, -2, "template");
    if (context) {
        lua_pushvalue(L, context);
        lua_setfield(L, -2, "context");
    }
    std::string trace = stackTrace(L);
    trace = "Stack Begin\n" + trace + "Stack End";
    ownString(L, trace);
    lua_pushlstring(L, trace.data(), trace.size());
    lua_setfield(L, -2, "stack");
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, errorToString, nullptr);
    lua_setfield(L, -2, "__tostring");
    lua_setreadonly(L, -1, true);
    lua_setmetatable(L, -2);
    lua_error(L);
}

// made by Prostone - leakd.fr
void emit(lua_State* L, int type, int idx) {
    const bool own = self(L)->isA("Logger");
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx);
    std::string message = dt::variantText(L, idx);
    int context = 0;
    if (!lua_isnoneornil(L, idx + 1)) {
        if (!lua_istable(L, idx + 1))
            castError(L, idx + 1, "Dictionary");
        keepTable(L, idx + 1);
        context = lua_gettop(L);
        message = render(L, message, idx + 1);
    }
    for (InstanceRef logger = self(L); logger && logger->isA("Logger"); logger = stateOf<LoggerData>(logger).parent.lock())
        announce(L, logger, message, type, context);
    record(L, message, type, context);
    if (type == kError && !own)
        throwLogged(L, message, idx, context);
}

template <int Type>
int logAs(lua_State* L) {
    emit(L, Type, 2);
    return 0;
}

int logWith(lua_State* L) {
    emit(L, checkEnum(L, 2, "MessageType")->value, 3);
    return 0;
}

int getLogger(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    std::string name = checkString(L, 2);
    if (name.empty())
        raiseError(L, "Logger name cannot be empty");
    if (name.find('.') != std::string::npos)
        raiseError(L, "Logger name cannot contain '.'");
    if (std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        raiseError(L, "Logger name cannot contain control characters");
    InstanceRef parent = self(L);
    const bool nested = parent->isA("Logger");
    std::map<std::string, InstanceRef>& known = nested ? stateOf<LoggerData>(parent).children : stateOf<LogData>(parent).loggers;
    InstanceRef logger = known.contains(name) ? known[name] : nullptr;
    if (!logger) {
        Env& env = envOf(L);
        std::string path = nested ? stateOf<LoggerData>(parent).path + "." + name : name;
        const size_t bytes = 512 + path.size() + 2 * name.size();
        if (env.memoryUsed + env.engineBytes + bytes > env.memoryLimit)
            raiseError(L, "not enough memory");
        env.engineBytes += bytes;
        logger = known[name] = make(env, nullptr, "Logger", name.c_str());
        LoggerData& data = stateOf<LoggerData>(logger);
        data.path = std::move(path);
        if (nested)
            data.parent = parent;
    }
    pushInstance(L, logger);
    return 1;
}

// LeakD Env Logger
int getLogHistory(lua_State* L) {
    const LogData& data = stateOf<LogData>(self(L));
    lua_createtable(L, int(data.history.size()), 0);
    int i = 0;
    const double now = envOf(L).scheduler->time();
    for (const LogEntry& entry : data.history) {
        if (entry.hiddenAt == now)
            continue;
        lua_createtable(L, 0, 4);
        lua_pushlstring(L, entry.message.data(), entry.message.size());
        lua_setfield(L, -2, "message");
        dt::push(L, messageTypeItem(entry.type));
        lua_setfield(L, -2, "messageType");
        lua_pushnumber(L, entry.timestamp);
        lua_setfield(L, -2, "timestamp");
        if (entry.context != LUA_NOREF) {
            lua_getref(L, entry.context);
            lua_setfield(L, -2, "context");
        }
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int clearOutput(lua_State* L) {
    LogData& data = stateOf<LogData>(self(L));
    for (const LogEntry& entry : data.history)
        drop(L, entry);
    data.history.clear();
    data.bytes = 0;
    return 0;
}

}

void logMessage(lua_State* L, const std::string& message, int messageType) { record(L, message, messageType, 0); }

void logMessageLater(lua_State* L, const std::string& message, int messageType) { record(L, message, messageType, 0, true); }

void warnNotNumber(lua_State* L, int valueIdx) {
    std::string message = std::string("value of type ") + luaL_typename(L, valueIdx) + " cannot be converted to a number\n    Stack Begin\n";
    std::istringstream trace(stackTrace(L));
    for (std::string frame; std::getline(trace, frame);)
        message += "    " + frame + "\n";
    record(L, message + "    Stack End", 2, 0, true);
}

// by LeakD
void openLogger() {
    registerMethod("LogService", "GetLogHistory", getLogHistory);
    registerMethod("LogService", "ClearOutput", clearOutput);
    for (const char* cls : {"LogService", "Logger"}) {
        registerMethod(cls, "Output", logAs<0>);
        registerMethod(cls, "Info", logAs<1>);
        registerMethod(cls, "Warn", logAs<2>);
        registerMethod(cls, "Error", logAs<kError>);
        registerMethod(cls, "Log", logWith);
        registerMethod(cls, "GetLogger", getLogger);
    }
    registerProperty(
        "Logger", "FullPath",
        [](lua_State* L, const InstanceRef& s) {
            const std::string& path = stateOf<LoggerData>(s).path;
            lua_pushlstring(L, path.data(), path.size());
        },
        nullptr);
}

}
