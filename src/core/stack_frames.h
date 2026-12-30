// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "lua.h"

namespace rbx::frames {

enum class Reading {
    Shown,
    Running,
};
using View = int (*)(lua_State* L, int level, const char* what, lua_Debug* ar, Reading reading);
inline View view = nullptr;

inline int getinfo(lua_State* L, int level, const char* what, lua_Debug* ar) {
    return view ? view(L, level, what, ar, Reading::Shown) : lua_getinfo(L, level, what, ar);
}
inline int getinfoRunning(lua_State* L, int level, const char* what, lua_Debug* ar) {
    return view ? view(L, level, what, ar, Reading::Running) : lua_getinfo(L, level, what, ar);
}

}
