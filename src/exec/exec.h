// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

struct lua_State;
typedef int (*lua_CFunction)(lua_State* L);
typedef int (*lua_Continuation)(lua_State* L, int status);

namespace rbx {

class Env;

namespace exec {

using OpenFn = void (*)(Env&);

struct Module {
    explicit Module(OpenFn open, int order = 0);
};

void openExecutor(Env& env);

void pushGenv(Env& env);

void defineGlobal(Env& env, const char* name, lua_CFunction fn, const char* aliases = nullptr, lua_Continuation cont = nullptr);

void defineInLibrary(Env& env, const char* library, const char* name, lua_CFunction fn, const char* aliases = nullptr,
    lua_Continuation cont = nullptr);

void defineInOpenLibrary(Env& env, const char* library, const char* name, lua_CFunction fn);

void freezeLibraries(Env& env);

}
}
