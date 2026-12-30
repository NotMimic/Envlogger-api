// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/crypto.h"
#include "exec/system/regex.h"
#include "exec/system/system.h"
#include "core/identity.h"
#include "core/tags.h"

#include "engine/binding.h"
#include "engine/fflags.h"
#include "engine/internal.h"
#include "engine/scheduler.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace rbx::exec::system {
namespace {

int setfpscap(lua_State* L) {
    double cap = lua_isnoneornil(L, 1) ? 60 : checkNumber(L, 1);
    if (!(cap > 0) || !std::isfinite(cap))
        cap = 10000;
    cap = std::min(cap, 1e9);
    stateOf(L).fpsCap = std::floor(1.0 / (1.0 / cap));
    return 0;
}

int getfpscap(lua_State* L) {
    lua_pushnumber(L, stateOf(L).fpsCap);
    return 1;
}

struct Flag {
    std::string value;
    const char* type;
};

constexpr struct {
    std::string_view name;
    const char *value, *type;
} kKnownFlags[] = {{"TaskSchedulerTargetFps", "0", "int"}, {"DebugPauseVoxelizer", "false", "flag"}, {"S2PhysicsSenderRate", "15", "int"},
    {"ConnectionMTUSize", "900", "int"}, {"CanHideGuiGroupId", "0", "int"}, {"DebugFRMQualityLevelOverride", "0", "int"},
    {"HttpCurlConnectionCacheSize", "16", "int"}, {"HttpTrace", "Error", "log"}, {"HttpTraceLight", "Error", "log"},
    {"HttpPointsReporterUrl", "0", "string"}, {"TelemetryV2Url", "", "string"}};

// leakd.fr
std::optional<Flag> engineFlag(const std::string& name) {
    for (const auto& flag : kKnownFlags)
        if (name == flag.name)
            return Flag{flag.value, flag.type};
    for (size_t i = 0; i < kRobloxFlagCount; ++i) {
        const FlagSetting& flag = kRobloxFlags[i];
        if (name == flag.name)
            return flag.isBool ? Flag{flag.value ? "True" : "False", "flag"} : Flag{std::to_string(flag.value), "int"};
    }
    return std::nullopt;
}

std::optional<Flag> findFlag(lua_State* L, const std::string& name) {
    std::optional<Flag> out = engineFlag(name);
    for (const auto& [key, value] : stateOf(L).fflagOverrides) {
        if (key == name)
            out = Flag{value, out ? out->type : "invalid"};
    }
    return out;
}

int getfflag(lua_State* L) {
    std::optional<Flag> flag = findFlag(L, checkString(L, 1));
    if (flag)
        pushString(L, flag->value);
    else
        lua_pushnil(L);
    return 1;
}

int getfflagtype(lua_State* L) {
    std::optional<Flag> flag = findFlag(L, checkString(L, 1));
    lua_pushstring(L, flag ? flag->type : "invalid");
    return 1;
}

int setfflag(lua_State* L) {
    std::string name = checkString(L, 1);
    if (lua_isnone(L, 2))
        luaL_error(L, "missing argument #2");
    int type = lua_type(L, 2);
    if (type != LUA_TSTRING && type != LUA_TNUMBER && type != LUA_TBOOLEAN)
        luaL_typeerrorL(L, 2, "string");
    size_t len = 0;
    const char* text = luaL_tolstring(L, 2, &len);
    std::string value(text, len);
    auto& overrides = stateOf(L).fflagOverrides;
    auto it = std::find_if(overrides.begin(), overrides.end(), [&](const auto& e) { return e.first == name; });
    if (it != overrides.end())
        it->second = value;
    else
        overrides.emplace_back(name, value);
    if (!engineFlag(name))
        luaL_argerrorL(L, 1, "fflag not found");
    return 0;
}

// by Prostone
int gethwid(lua_State* L) {
    pushString(L, identity::current(envOf(L).config.randomSeed).hwid);
    return 1;
}

constexpr size_t kMaxSubject = 256u << 20;
char kRegexMetaKey;

Regex& checkRegex(lua_State* L, int idx) {
    void* regex = lua_touserdatatagged(L, idx, kTagRegex);
    if (!regex)
        luaL_error(L, "invalid argument #%d (userdata expected, got %s)", idx, luaL_typename(L, idx));
    return *static_cast<Regex*>(regex);
}

const char* libraryError(const std::string& error) {
    static constexpr std::pair<const char*, const char*> messages[] = {
        {"unmatched )", "regex_error(error_paren): The expression contained mismatched ( and )."},
        {"unmatched }", "regex_error(error_brace): The expression contained mismatched { and }."},
        {"unknown collating element", "regex_error(error_collate): The expression contained an invalid collating element name."},
        {"unterminated group", "regex_error(error_paren): The expression contained mismatched ( and )."},
        {"unterminated character class", "regex_error(error_brack): The expression contained mismatched [ and ]."},
        {"nothing to repeat", "regex_error(error_badrepeat): One of *?+{ was not preceded by a valid regular expression."},
        {"invalid repetition count", "regex_error(error_badbrace): The expression contained an invalid range in a {} expression."},
        {"trailing backslash", "regex_error(error_escape): The expression contained an invalid escaped character, or a trailing escape."},
        {"invalid hexadecimal escape", "regex_error(error_escape): The expression contained an invalid escaped character, or a trailing escape."},
        {"invalid range in character class", "regex_error(error_range): The expression contained an invalid character range, such as [b-a] in most encodings."},
        {"backreferences are not supported", "regex_error(error_backref): The expression contained an invalid back reference."},
        {"unknown character class name", "regex_error(error_ctype): The expression contained an invalid character class name."},
        {"complexity", "regex_error(error_complexity): The complexity of an attempted match against a regular expression exceeded a pre-set level."},
        {"stack", "regex_error(error_stack): There was insufficient memory to determine whether the regular expression could match the specified character sequence."},
    };
    for (const auto& [ours, theirs] : messages)
        if (error == ours)
            return theirs;
    return "regex_error(error_space): There was insufficient memory to convert the expression into a finite state machine.";
}

std::string subject(lua_State* L, std::string text) {
    text.resize(std::min(text.size(), text.find('\0')));
    if (text.size() > kMaxSubject)
        fail(L, "string is too long for a regular expression");
    return text;
}

// made by Prostone - leakd.fr
bool searchFrom(lua_State* L, const Regex& regex, const std::string& text, size_t from, std::vector<size_t>& captures, bool here = false) {
    Env& env = envOf(L);
    std::string limit;
    bool found = regex.search(text, from, captures, [&] { return env.expired(); }, limit, here);
    if (!limit.empty())
        raiseError(L, libraryError(limit));
    return found;
}

int regexNew(lua_State* L) {
    std::string pattern = subject(L, checkString(L, 1));
    lua_rawcheckstack(L, 3);
    void* memory = lua_newuserdatatagged(L, sizeof(Regex), kTagRegex);
    Regex* regex = new (memory) Regex();
    std::string error;
    if (!regex->compile(pattern, error))
        raiseError(L, libraryError(error));
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kRegexMetaKey);
    lua_setmetatable(L, -2);
    return 1;
}

int regexMatch(lua_State* L) {
    Regex& regex = checkRegex(L, 1);
    std::string text = subject(L, checkMethodString(L, 2));
    std::vector<size_t> captures;
    if (!searchFrom(L, regex, text, 0, captures))
        lua_pushnil(L);
    else
        pushString(L, std::string_view(text).substr(captures[0], captures[1] - captures[0]));
    return 1;
}

int regexMatchMany(lua_State* L) {
    Regex& regex = checkRegex(L, 1);
    std::string text = subject(L, checkMethodString(L, 2));
    lua_newtable(L);
    std::vector<size_t> captures;
    size_t from = 0;
    bool empty = false;
    for (int count = 1; from <= text.size() && !envOf(L).expired();) {
        const bool here = empty && from < text.size() && searchFrom(L, regex, text, from, captures, true);
        if (!here) {
            from += empty;
            if (from > text.size() || !searchFrom(L, regex, text, from, captures))
                break;
        }
        pushString(L, std::string_view(text).substr(captures[0], captures[1] - captures[0]));
        lua_rawseti(L, -2, count++);
        from = captures[1];
        empty = captures[1] == captures[0];
    }
    return 1;
}

// LeakD Env Logger
int regexReplace(lua_State* L) {
    Regex& regex = checkRegex(L, 1);
    std::string text = subject(L, checkMethodString(L, 2));
    std::string with = subject(L, checkMethodString(L, 3));
    std::vector<size_t> captures;
    if (!searchFrom(L, regex, text, 0, captures)) {
        pushString(L, text);
        return 1;
    }
    std::string out = text.substr(0, captures[0]);
    auto digit = [&](size_t at) { return at < with.size() && with[at] >= '0' && with[at] <= '9' ? with[at] - '0' : -1; };
    for (size_t i = 0; i < with.size() && out.size() <= kMaxSubject; ++i) {
        const char next = i + 1 < with.size() ? with[i + 1] : '\0';
        if (with[i] != '$') {
            out += with[i];
        } else if (next == '&') {
            out.append(text, captures[0], captures[1] - captures[0]), ++i;
        } else if (next == '`') {
            out.append(text, 0, captures[0]), ++i;
        } else if (next == '\'') {
            out.append(text, captures[1], std::string::npos), ++i;
        } else if (next == '$') {
            out += '$', ++i;
        } else if (const int first = digit(i + 1), second = digit(i + 2); first > 0 || (first == 0 && second > 0)) {
            const size_t group = second < 0 ? first : 10 * first + second;
            if (2 * group + 1 < captures.size() && captures[2 * group] != Regex::kUnset)
                out.append(text, captures[2 * group], captures[2 * group + 1] - captures[2 * group]);
            i += second < 0 ? 1 : 2;
        } else {
            out += '$';
        }
    }
    out.append(text, captures[1], std::string::npos);
    if (out.size() > kMaxSubject)
        fail(L, "replacement is too long");
    pushString(L, out);
    return 1;
}

int regexEscape(lua_State* L) {
    std::string text = subject(L, checkString(L, 1));
    std::string out;
    for (char c : text) {
        if (std::string_view("^$.|?*+()[]{}-").find(c) != std::string_view::npos)
            out += '\\';
        out += c;
    }
    pushString(L, out);
    return 1;
}

// by LeakD
int regexIndex(lua_State* L) {
    static constexpr struct {
        const char *logName, *name;
        lua_CFunction body;
    } methods[] = {{"Regex:Match", "Match", regexMatch}, {"Regex:MatchMany", "MatchMany", regexMatchMany}, {"Regex:Replace", "Replace", regexReplace}};
    const std::string_view key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
    for (const auto& method : methods) {
        if (key == method.name) {
            pushMethod(L, method.logName, method.name, method.body);
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

void openMisc(Env& env) {
    global(env, "setfpscap", setfpscap);
    global(env, "getfpscap", getfpscap);
    for (const char* name : {"getfflag", "getfastflag"})
        global(env, name, getfflag);
    for (const char* name : {"setfflag", "setfastflag"})
        global(env, name, setfflag);
    for (const char* name : {"getfflagtype", "getfastflagtype"})
        global(env, name, getfflagtype);
    for (const char* name : {"getfflag", "getfastflag"})
        defineInOpenLibrary(env, "psm", name, getfflag);
    for (const char* name : {"setfflag", "setfastflag"})
        defineInOpenLibrary(env, "psm", name, setfflag);
    for (const char* name : {"getfflagtype", "getfastflagtype"})
        defineInOpenLibrary(env, "psm", name, getfflagtype);
    for (const char* name : {"gethwid", "get_hwid", "get_user_identifier"})
        global(env, name, gethwid);

    lua_State* L = env.L;
    lua_setuserdatadtor(L, kTagRegex, [](lua_State*, void* p) { static_cast<Regex*>(p)->~Regex(); });
    lua_createtable(L, 0, 3);
    lua_pushcfunction(L, regexIndex, nullptr);
    lua_rawsetfield(L, -2, "__index");
    lua_pushliteral(L, "RegexObject");
    lua_rawsetfield(L, -2, "__type");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kRegexMetaKey);
    pushOpenLibrary(env, "Regex");
    setApiFunction(L, -1, "Regex.new", "new", regexNew);
    setApiFunction(L, -1, "Regex.Escape", "Escape", regexEscape);
    lua_pop(L, 1);
}

// Discord: prostone_hel - leakd.fr
const Module kModule{openMisc};

}
}
