// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "lstate.h"

namespace rbx {

class NoYield {
public:
    explicit NoYield(lua_State* L) : L_(L) { ++L_->nCcalls; }
    ~NoYield() { --L_->nCcalls; }
    NoYield(const NoYield&) = delete;
    NoYield& operator=(const NoYield&) = delete;

private:
    lua_State* L_;
};

}
