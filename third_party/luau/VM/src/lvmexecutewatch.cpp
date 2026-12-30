// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
// This code is based on Lua 5.x implementation licensed under MIT License; see lua_LICENSE.txt for details

// Not in the official Luau: see lvmwatch.h. The loop of lvmexecute.cpp once more, with a look at the word of each
// instruction.
#include "lvm.h"
#include "lvmwatch.h"

#define LUAU_EXECUTE_STEP
#define LUAU_EXECUTE_WATCH
#include "lvmexecute.cpp"

void luau_executewatch(lua_State* L)
{
    // The thread may be another one than before, and once the loop ends, by an error too.
    struct Leaving
    {
        luau_Watch* watch;
        ~Leaving()
        {
            watch->due = LUAU_WATCH_DUE;
        }
    } leaving{luau_watchof(L)};

    leaving.watch->due = LUAU_WATCH_DUE;
    luau_execute<true>(L);
}

void luau_watchstep(lua_State* L, lua_Debug* ar) {}
