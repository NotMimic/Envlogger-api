// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/extra/extra.h"

#include "lua.h"
#include "lualib.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace rbx::exec::extra {

bool enabled(const Env& env) {
    std::string_view name = env.config.executorName, potassium = "potassium";
    if (name.size() != potassium.size())
        return true;
    for (size_t i = 0; i < name.size(); ++i) {
        char c = name[i] >= 'A' && name[i] <= 'Z' ? static_cast<char>(name[i] - 'A' + 'a') : name[i];
        if (c != potassium[i])
            return true;
    }
    return false;
}

const ApiDesc& existing(Env& env, const char* name, const char* library) {
    lua_State* L = env.L;
    int top = lua_gettop(L);
    pushGenv(env);
    if (library)
        lua_rawgetfield(L, -1, library);
    const ApiDesc* desc = nullptr;
    if (lua_istable(L, -1)) {
        lua_rawgetfield(L, -1, name);
        if (lua_iscfunction(L, -1) && lua_getupvalue(L, -1, 1))
            desc = static_cast<const ApiDesc*>(lua_tolightuserdata(L, -1));
    }
    lua_settop(L, top);
    if (!desc) {
        std::fprintf(stderr, "exec/extra: %s is not installed\n", name);
        std::abort();
    }
    return *desc;
}

}

// LeakD Env Logger
