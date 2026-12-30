// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>

struct lua_State;

namespace rbx {

class Env;

namespace operations {

void start(Env& env);
void loaded(Env& env, lua_State* holder);
void raised(Env& env, lua_State* L);
void closed(Env& env, lua_State* L);
void finish(Env& env);
void account(Env& env);

}
}
