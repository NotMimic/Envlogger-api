// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/exec.h"
#include "engine/key_order.h"

#include "engine/binding.h"
#include "engine/env.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace rbx::exec {
namespace {

struct Registration {
    OpenFn open;
    int order;
};

std::vector<Registration>& registry() {
    static std::vector<Registration> list;
    return list;
}

const char* intern(const std::string& s) {
    static std::deque<std::string> names;
    for (const std::string& n : names)
        if (n == s)
            return n.c_str();
    names.push_back(s);
    return names.back().c_str();
}

std::vector<std::string> split(const char* list) {
    std::vector<std::string> out;
    if (!list)
        return out;
    std::string s = list;
    size_t start = 0;
    while (start <= s.size()) {
        size_t comma = s.find(',', start);
        std::string part = s.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!part.empty())
            out.push_back(part);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
void pushLibrary(Env& env, const char* library) {
    lua_State* L = env.L;
    pushGenv(env);
    lua_rawgetfield(L, -1, library);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        if (std::strcmp(library, "debug") == 0) {
            lua_getglobal(L, "debug");
            lua_pushnil(L);
            while (lua_next(L, -2)) {
                lua_pushvalue(L, -2);
                lua_insert(L, -2);
                lua_rawset(L, -5);
            }
            lua_pop(L, 1);
        }
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, -3, library);
    }
    lua_remove(L, -2);
    lua_setreadonly(L, -1, false);
}

std::vector<std::string>& libraryNames() {
    static std::vector<std::string> names;
    return names;
}

}

Module::Module(OpenFn open, int order) {
    registry().push_back({open, order});
}

static void orderLibraries(Env& env) {
    static constexpr std::pair<const char*, const char*> kFilled[] = {
        {"debug", "setinfo dumpcodesize setmemorycategory isvalidlevel getmemorycategory setstack getregistry traceback "
         "getmetatable getupvalue setmetatable loadmodule setsafeenv getstack setname getprotos dumprefs "
         "resetmemorycategory tracerefs setconstant getinfo profileend getupvalues getconstant validlevel "
         "profilebegin setupvalue setuntouched getcallstack info dumpheap getsafeenv getproto getconstants "
         "isuntouched"},
        {"crypt", "encrypt base64_encode generatekey base64_decode base64encode decrypt base64 hash random lz4compress "
         "hmac base64decode lz4decompress generatebytes"},
        {"psm", "getfflag run_on_thread getactorthreads get_deleted_actors getfastflag getfflagtype getdeletedactors "
         "isparallel setfastflag run_on_actor get_actors create_comm_channel setfflag getfastflagtype getactors "
         "get_comm_channel get_actor_threads getallthreads is_parallel"},
        {"WebSocket", "New new connect Connect"}, {"websocket", "New new connect Connect"}};
    lua_State* L = env.L;
    pushGenv(env);
    for (const auto& [name, order] : kFilled) {
        lua_rawgetfield(L, -1, name);
        if (lua_istable(L, -1))
            refill(L, -1, order);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

// by LeakD - leakd.fr
void openExecutor(Env& env) {
    std::vector<Registration> modules = registry();
    std::stable_sort(modules.begin(), modules.end(), [](const Registration& a, const Registration& b) { return a.order < b.order; });
    for (const Registration& m : modules)
        m.open(env);
    orderLibraries(env);
    freezeLibraries(env);
}

void pushGenv(Env& env) {
    lua_getref(env.L, env.genvRef);
}

void defineGlobal(Env& env, const char* name, lua_CFunction fn, const char* aliases, lua_Continuation cont) {
    lua_State* L = env.L;
    const char* stable = intern(name);
    pushGenv(env);
    pushApiFunction(L, stable, stable, fn, cont);
    for (const std::string& alias : split(aliases)) {
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, -3, alias.c_str());
    }
    lua_rawsetfield(L, -2, stable);
    lua_pop(L, 1);
}

void defineInLibrary(Env& env, const char* library, const char* name, lua_CFunction fn, const char* aliases, lua_Continuation cont) {
    lua_State* L = env.L;
    if (std::find(libraryNames().begin(), libraryNames().end(), library) == libraryNames().end())
        libraryNames().push_back(library);
    pushLibrary(env, library);
    const char* shortName = intern(name);
    const char* logName = intern(std::string(library) + "." + name);
    pushApiFunction(L, logName, shortName, fn, cont);
    for (const std::string& alias : split(aliases)) {
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, -3, alias.c_str());
    }
    lua_rawsetfield(L, -2, shortName);
    lua_pop(L, 1);
}

void defineInOpenLibrary(Env& env, const char* library, const char* name, lua_CFunction fn) {
    lua_State* L = env.L;
    pushLibrary(env, library);
    const char* shortName = intern(name);
    pushApiFunction(L, intern(std::string(library) + "." + name), shortName, fn, nullptr);
    lua_rawsetfield(L, -2, shortName);
    lua_pop(L, 1);
}

// leakd.fr
void freezeLibraries(Env& env) {
    lua_State* L = env.L;
    for (const std::string& name : libraryNames()) {
        if (name == "debug")
            continue;
        pushGenv(env);
        lua_rawgetfield(L, -1, name.c_str());
        if (lua_istable(L, -1))
            lua_setreadonly(L, -1, true);
        lua_pop(L, 2);
    }
}

}
