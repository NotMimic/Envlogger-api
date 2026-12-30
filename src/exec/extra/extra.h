// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"
#include "engine/internal.h"
#include "exec/exec.h"

struct lua_State;

namespace rbx::exec::extra {

bool enabled(const Env& env);

constexpr int kOrder = 100;

const ApiDesc& existing(Env& env, const char* name, const char* library = nullptr);

}
