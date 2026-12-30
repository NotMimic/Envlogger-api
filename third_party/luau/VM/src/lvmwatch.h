// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
// This code is based on Lua 5.x implementation licensed under MIT License; see lua_LICENSE.txt for details
#pragma once

// Not in the official Luau. A third compilation of the interpreter loop (lvmexecutewatch.cpp), for whoever follows what a
// script computes: it runs the same instructions as the two others and calls its owner only where a word prepared for the
// instruction says so. Threads with lua_singlestep on run in it while the debugstep callback is luau_watchstep.

#include "lobject.h"
#include "lstate.h"

#include <stddef.h>
#include <stdint.h>

// The word of an instruction, 0 for one that is nothing to look at:
#define LUAU_WATCH_DUE (1u << 31)        // never in a word: luau_Watch::due
#define LUAU_WATCH_OWNER (1u << 30)      // the owner is called; the rest is its own
#define LUAU_WATCH_COUNT(n) (uint32_t(n) << 28) // otherwise: one more of counts[n], 1 to 3
#define LUAU_WATCH_REST ((1u << 28) - 1)

struct luau_Watch
{
    uint32_t due = 0; // LUAU_WATCH_DUE: the owner is called at the next instruction, whatever it is
    uint64_t one = 1; // 0 where nothing is counted
    uint64_t counts[4] = {};

    // Runs no code of the script and leaves the thread as it was; the stack may have moved.
    void (*look)(luau_Watch* watch, lua_State* L, const Instruction* pc, uint32_t word) = nullptr;
    // The first time a function runs: gives it its Proto::execdata, a luau_Watched, and returns `words`.
    ptrdiff_t (*enter)(luau_Watch* watch, lua_State* L, Proto* p) = nullptr;
};

struct luau_Watched
{
    ptrdiff_t words; // bytes from an instruction to its word
};

inline luau_Watch* luau_watchof(lua_State* L)
{
    return static_cast<luau_Watch*>(L->global->ecb.context);
}

LUAI_FUNC void luau_executewatch(lua_State* L);
LUAI_FUNC void luau_watchstep(lua_State* L, lua_Debug* ar); // never called: its address is the sign
