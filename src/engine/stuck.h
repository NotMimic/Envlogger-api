// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>

struct lua_State;

namespace rbx::stuck {

extern constinit thread_local uint64_t gMask;
void begin(lua_State* L);
void did();
void kicked();
enum class Loop { No, Endless, Kicked };
Loop loops(lua_State* L, uint64_t safepoints);
extern constinit thread_local bool gLeaving;
extern constinit thread_local const lua_State* gLeft;

}
