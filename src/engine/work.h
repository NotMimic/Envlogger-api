// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>
#include <cstdint>

struct lua_State;
struct CallInfo;
struct Proto;

namespace rbx::work {

void begin(lua_State* L);
struct State;
struct Meter {
    int64_t spent = 0;
    bool counting = false;
    const CallInfo* frame = nullptr;
    const uint32_t* at = nullptr;
    int64_t turn = 0;
    State* state = nullptr;
};
extern constinit thread_local Meter gMeter;
void safepoint(Meter& meter, lua_State* L);
void reading(const lua_State* L);
void loaded(const Proto* main);
void allocated(size_t bytes);
void add(int64_t picoseconds);
double seconds();

}
