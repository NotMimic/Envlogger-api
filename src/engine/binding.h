// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

struct lua_State;
typedef int (*lua_CFunction)(lua_State* L);
typedef int (*lua_Continuation)(lua_State* L, int status);

namespace rbx {

void pushApiFunction(lua_State* L, const char* logName, const char* debugName, lua_CFunction fn, lua_Continuation cont = nullptr);

void pushApiClosure(lua_State* L, const char* logName, const char* debugName, lua_CFunction fn, int nup, lua_Continuation cont = nullptr);
int apiUpvalue(int n);

void setApiFunction(lua_State* L, int tableIdx, const char* logName, const char* debugName, lua_CFunction fn, lua_Continuation cont = nullptr);

void suppressCallLog(lua_State* L);

}
