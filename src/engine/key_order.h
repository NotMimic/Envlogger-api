// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string_view>

struct lua_State;

namespace rbx {

void refill(lua_State* L, int index, std::string_view order);
void orderGameTables(lua_State* L);
void orderMetatables(lua_State* L);

}
