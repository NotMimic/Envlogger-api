// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

#include "lobject.h"
#include "lstate.h"
#include "ltable.h"
#include "ltm.h"

namespace rbx::imports {

inline int countAt(const Proto* p, int pc) { return int(p->code[pc + 1] >> 30); }

inline const TValue* nameAt(const Proto* p, int pc, int i) { return p->k + ((p->code[pc + 1] >> (20 - 10 * i)) & 1023); }

inline const TValue* look(lua_State* L, LuaTable* table, const TValue* name) {
    for (int depth = 0; table && depth < 8; ++depth) {
        if (const TValue* value = luaH_getstr(table, tsvalue(name)); !ttisnil(value))
            return value;
        const TValue* behind = table->metatable ? luaH_getstr(table->metatable, L->global->tmname[TM_INDEX]) : luaO_nilobject;
        table = ttistable(behind) ? hvalue(behind) : nullptr;
    }
    return luaO_nilobject;
}

}
