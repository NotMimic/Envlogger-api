// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/library.h"

#include "Luau/Bytecode.h"
#include "lobject.h"
#include "lstate.h"

namespace rbx {

constexpr uint64_t kChunkMark = 0xFEEDull << 48, kChunkNumber = (1ull << 24) - 1;
inline bool marked(uint64_t cost) { return cost >> 63 != 0; }
inline size_t chunkOf(const Proto* p) { return marked(p->cost) ? size_t(p->cost & kChunkNumber) : 0; }
inline bool border(uint64_t a, uint64_t b) { return a != b && marked(a | b); }

inline bool Libraries::quiet(const lua_State* L) const {
    const CallInfo* ci = L->ci;
    const Closure* running = clvalue(ci->func);
    if (running->isC || !ci->savedpc)
        return true;
    const Instruction insn = ci->savedpc[-1];
    const unsigned op = LUAU_INSN_OP(insn);
    if (op != LOP_CALL && op != LOP_CALLFB && op != LOP_RETURN)
        return true;
    const Proto* p = running->l.p;
    const uint64_t own = p->cost;
    if (op == LOP_RETURN) {
        if (p->is_vararg && marked(own))
            return false;
        if (L == last_ && int(ci - L->base_ci) <= lastDepth_)
            return false;
    } else {
        const TValue* f = L->base + LUAU_INSN_A(insn);
        if (ttisfunction(f) && !clvalue(f)->isC && border(own, clvalue(f)->l.p->cost))
            return false;
        if (L == last_) {
            const int depth = int(ci - L->base_ci);
            if (depth <= lastDepth_)
                return depth == lastDepth_;
        }
    }
    const CallInfo* below = ci - 1;
    while (below > L->base_ci && ttisfunction(below->func) && clvalue(below->func)->isC)
        --below;
    return below <= L->base_ci || !border(own, clvalue(below->func)->l.p->cost);
}

// LeakD Env Logger
}
