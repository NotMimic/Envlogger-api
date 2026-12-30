// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
// This code is based on Lua 5.x implementation licensed under MIT License; see lua_LICENSE.txt for details

// The single-step interpreter (lua_singlestep), compiled apart from the normal one.
#define LUAU_EXECUTE_STEP
#include "lvmwatch.h"
#include "lvmexecute.cpp"
