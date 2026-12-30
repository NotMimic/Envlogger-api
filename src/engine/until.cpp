// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/until.h"

#include "core/player_zone.h"
#include "engine/env.h"
#include "engine/imports.h"
#include "engine/scheduler.h"

#include "Luau/Bytecode.h"
#include "Luau/BytecodeUtils.h"

#include "lua.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>

namespace rbx {
namespace {

constexpr int kMaxCode = 400;
constexpr int kMaxDepth = 8;
constexpr int kMaxFrames = 8;
constexpr size_t kMaxWatched = 5'000;
constexpr double kSure = 3;
constexpr int kSteps = 2;
constexpr int kAgain = 2;

LuauOpcode opOf(Instruction insn) { return LuauOpcode(LUAU_INSN_OP(insn)); }
std::string_view textOf(const TValue* v) { return ttisstring(v) ? std::string_view(svalue(v), tsvalue(v)->len) : std::string_view(); }

}

struct Until::Reader {
    Env& env;
    const Closure* f;
    const Proto* p;
    const TValue* base;
    ptrdiff_t alive;
    double now;
    std::vector<int> starts;

// Discord: prostone_hel - leakd.fr
    struct Number {
        double value = 0, speed = 0;
        bool held = false;
    };

    bool take(int first, int last) {
        starts.clear();
        for (int pc = first; pc <= last && pc < p->sizecode; pc += Luau::getOpLength(opOf(p->code[pc]))) {
            if (starts.size() >= size_t(kMaxCode))
                return false;
            starts.push_back(pc);
        }
        return true;
    }
    int before(int pc) const { return int(std::lower_bound(starts.begin(), starts.end(), pc) - starts.begin()) - 1; }

    std::optional<Number> constant(uint32_t k) const {
        if (k >= uint32_t(p->sizek) || !ttisnumber(&p->k[k]))
            return std::nullopt;
        return Number{nvalue(&p->k[k])};
    }
    std::string_view name(uint32_t k) const { return k < uint32_t(p->sizek) ? textOf(&p->k[k]) : std::string_view(); }
    const TValue* upvalueAt(int i) const {
        if (i >= f->nupvalues)
            return nullptr;
        const TValue* v = &f->l.uprefs[i];
        return ttisupval(v) ? upvalue(v)->v : v;
    }
    static const TValue* field(const TValue* table, std::string_view key) {
        if (!table || !ttistable(table))
            return nullptr;
        const LuaTable* t = hvalue(table);
        for (int i = 0, all = sizenode(t); i < all && all <= 1 << 12; ++i)
            if (const LuaNode* n = gnode(t, i); n->key.tt == LUA_TSTRING && std::string_view(n->key.value.gc->ts.data, n->key.value.gc->ts.len) == key)
                return gval(n);
        return nullptr;
    }

    int writer(int reg, int pc) const {
        for (int i = before(pc); i >= 0; --i) {
            const Instruction insn = p->code[starts[size_t(i)]];
            const int a = int(LUAU_INSN_A(insn));
            switch (opOf(insn)) {
            case LOP_CALL: case LOP_CALLFB:
                if (reg >= a)
                    return starts[size_t(i)];
                break;
            case LOP_NAMECALL: case LOP_NAMECALLUDATA:
                if (reg == a || reg == a + 1)
                    return starts[size_t(i)];
                break;
            case LOP_FORNPREP: case LOP_FORGPREP: case LOP_FORGPREP_INEXT: case LOP_FORGPREP_NEXT: case LOP_FORNLOOP: case LOP_FORGLOOP: case LOP_GETVARARGS:
                if (reg >= a)
                    return starts[size_t(i)];
                break;
            case LOP_LOADNIL: case LOP_LOADB: case LOP_LOADN: case LOP_LOADK: case LOP_LOADKX: case LOP_MOVE: case LOP_GETGLOBAL: case LOP_GETUPVAL:
            case LOP_GETIMPORT: case LOP_GETTABLE: case LOP_GETTABLEKS: case LOP_GETUDATAKS: case LOP_GETTABLEN: case LOP_NEWCLOSURE: case LOP_DUPCLOSURE:
            case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW: case LOP_IDIV: case LOP_ADDK: case LOP_SUBK: case LOP_MULK:
            case LOP_DIVK: case LOP_MODK: case LOP_POWK: case LOP_IDIVK: case LOP_SUBRK: case LOP_DIVRK: case LOP_AND: case LOP_OR: case LOP_ANDK:
            case LOP_ORK: case LOP_CONCAT: case LOP_NOT: case LOP_MINUS: case LOP_LENGTH: case LOP_NEWTABLE: case LOP_DUPTABLE:
                if (reg == a)
                    return starts[size_t(i)];
                break;
            default: break;
            }
        }
        return -1;
    }

// by LeakD - leakd.fr
    const TValue* registerAt(int reg) const { return base && reg < alive ? base + reg : nullptr; }

    const TValue* object(int reg, int pc, int depth = 0) const {
        if (depth > kMaxDepth)
            return nullptr;
        const int at = writer(reg, pc);
        if (at < 0)
            return registerAt(reg);
        const Instruction insn = p->code[at];
        switch (opOf(insn)) {
        case LOP_MOVE: return object(int(LUAU_INSN_B(insn)), at, depth + 1);
        case LOP_GETUPVAL: return upvalueAt(int(LUAU_INSN_B(insn)));
        case LOP_GETTABLEKS: return field(object(int(LUAU_INSN_B(insn)), at, depth + 1), name(p->code[at + 1]));
        case LOP_GETGLOBAL: {
            TValue env;
            env.tt = LUA_TTABLE;
            env.value.gc = reinterpret_cast<GCObject*>(f->env);
            return field(&env, name(p->code[at + 1]));
        }
        default: return nullptr;
        }
    }

    std::string import(int pc) const {
        std::string out;
        for (int i = 0; i < imports::countAt(p, pc); ++i)
            (out += i ? "." : "") += textOf(imports::nameAt(p, pc, i));
        return out;
    }
    Number unix(double scale = 1) const { return {(env.unixStart + now) * scale, scale}; }
    std::optional<Number> clock(std::string_view what) const {
        if (what == "os.clock" || what == "clock")
            return Number{clocks::kBase + now, 1};
        if (what == "elapsedTime")
            return Number{clocks::kBase + clocks::kElapsed + now, 1};
        if (what == "tick")
            return Number{env.unixStart + now + double(zone::offset(int64_t(env.unixStart + now))), 1};
        if (what == "time")
            return Number{env.scheduler->gameTime(), 1};
        if (what == "os.time")
            return Number{env.unixStart + now - 1, 1};
        return std::nullopt;
    }

    std::optional<Number> call(int at, int depth) const {
        const int a = int(LUAU_INSN_A(p->code[at]));
        const int from = writer(a, at);
        if (from >= 0) {
            const Instruction insn = p->code[from];
            if (opOf(insn) == LOP_NAMECALL || opOf(insn) == LOP_NAMECALLUDATA) {
                const uint32_t aux = p->code[from + 1];
                return name(opOf(insn) == LOP_NAMECALLUDATA ? aux & 0xffff : aux) == "GetServerTimeNow" ? std::optional(unix()) : std::nullopt;
            }
            if (opOf(insn) == LOP_GETIMPORT) {
                const std::string what = import(from);
                if (what == "math.floor" || what == "math.abs" || what == "math.round") {
                    std::optional<Number> out = number(a + 1, at, depth + 1);
                    if (out && what == "math.floor" && out->speed > 0)
                        out->value -= 1;
                    return out;
                }
                return clock(what);
            }
        }
        const TValue* called = object(a, at, depth + 1);
        if (!called || !ttisfunction(called) || !clvalue(called)->isC || !clvalue(called)->c.debugname)
            return std::nullopt;
        const TString* its = clvalue(called)->c.debugname;
        const std::string_view what(its->data, its->len);
        return what == "clock" || what == "tick" || what == "elapsedTime" ? clock(what) : std::nullopt;
    }

// leakd.fr
    static std::optional<Number> of(LuauOpcode op, const std::optional<Number>& x, const std::optional<Number>& y) {
        if (!x || !y)
            return std::nullopt;
        const bool held = x->held || y->held;
        switch (op) {
        case LOP_ADD: case LOP_ADDK: return Number{x->value + y->value, x->speed + y->speed, held};
        case LOP_SUB: case LOP_SUBK: case LOP_SUBRK: return Number{x->value - y->value, x->speed - y->speed, held};
        case LOP_MUL: case LOP_MULK:
            if (x->speed && y->speed)
                return std::nullopt;
            return Number{x->value * y->value, x->speed * y->value + y->speed * x->value, held};
        case LOP_DIV: case LOP_DIVK: case LOP_DIVRK:
            if (y->speed || y->value == 0)
                return std::nullopt;
            return Number{x->value / y->value, x->speed / y->value, held};
        default: return std::nullopt;
        }
    }

    std::optional<Number> number(int reg, int pc, int depth = 0) const {
        if (depth > kMaxDepth)
            return std::nullopt;
        const auto value = [](const TValue* v) { return v && ttisnumber(v) ? std::optional(Number{nvalue(v), 0, true}) : std::nullopt; };
        const int at = writer(reg, pc);
        if (at < 0)
            return value(registerAt(reg));
        const Instruction insn = p->code[at];
        const LuauOpcode op = opOf(insn);
        const int b = int(LUAU_INSN_B(insn)), c = int(LUAU_INSN_C(insn));
        const auto reg2 = [&](int r) { return number(r, at, depth + 1); };
        switch (op) {
        case LOP_LOADN: return Number{double(LUAU_INSN_D(insn))};
        case LOP_LOADK: return constant(uint32_t(LUAU_INSN_D(insn)));
        case LOP_LOADKX: return constant(p->code[at + 1]);
        case LOP_MOVE: return reg2(b);
        case LOP_GETUPVAL: return value(upvalueAt(b));
        case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: return of(op, reg2(b), reg2(c));
        case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: return of(op, reg2(b), constant(uint32_t(c)));
        case LOP_SUBRK: case LOP_DIVRK: return of(op, constant(uint32_t(b)), reg2(c));
        case LOP_MINUS: return of(LOP_SUB, Number{0}, reg2(b));
        case LOP_GETGLOBAL: return value(object(reg, pc, depth));
        case LOP_GETTABLEKS:
        case LOP_GETUDATAKS: {
            const uint32_t aux = p->code[at + 1];
            const std::string_view key = name(op == LOP_GETUDATAKS ? aux & 0xffff : aux);
            if (key == "DistributedGameTime")
                return Number{env.scheduler->worldTime(), 1};
            if (key == "UnixTimestampMillis")
                return unix(1000);
            if (key == "UnixTimestamp") {
                Number out = unix();
                out.value -= 1;
                return out;
            }
            return op == LOP_GETTABLEKS ? value(object(reg, pc, depth)) : std::nullopt;
        }
        case LOP_CALL:
        case LOP_CALLFB: return int(LUAU_INSN_A(insn)) == reg ? call(at, depth) : std::nullopt;
        default: return std::nullopt;
        }
    }
};

// by Prostone
void Until::look(Reader& r, uint64_t who, double now, std::vector<Turn>& out) {
    for (const int pc : r.starts) {
        const Instruction insn = r.p->code[pc];
        std::optional<Reader::Number> limit;
        switch (opOf(insn)) {
        case LOP_JUMPIFEQ: case LOP_JUMPIFLE: case LOP_JUMPIFLT: case LOP_JUMPIFNOTEQ: case LOP_JUMPIFNOTLE: case LOP_JUMPIFNOTLT:
            limit = r.number(int(r.p->code[pc + 1]), pc);
            break;
        case LOP_JUMPXEQKN: limit = r.constant(LUAU_INSN_AUX_KV(r.p->code[pc + 1])); break;
        default: continue;
        }
        const std::optional<Reader::Number> number = limit ? r.number(int(LUAU_INSN_A(insn)), pc) : std::nullopt;
        if (!number)
            continue;
        const double away = number->value - limit->value, speed = number->speed - limit->speed;
        if (!speed && !number->held && !limit->held)
            continue;
        if (!std::isfinite(away))
            continue;
        Turn turn;
        turn.place = (who ^ uint64_t(pc) * 0x9E3779B97F4A7C15ull) * 1099511628211ull;
        if (speed) {
            turn.exact = true;
            turn.left = -away / speed;
            if (turn.left > 0)
                out.push_back(turn);
            continue;
        }
        if (watched_.size() >= kMaxWatched)
            watched_.clear();
        const auto [it, fresh] = watched_.try_emplace(turn.place, Watched{away, now, away, now});
        Watched& w = it->second;
        if ((away == 0 || std::signbit(away) != std::signbit(w.last)) && w.steps >= kSteps && !std::exchange(w.there, true)) {
            turn.there = true;
            out.push_back(turn);
        }
        if (away == 0)
            continue;
        if (away != w.last) {
            if (std::signbit(away) == std::signbit(w.last) && std::abs(away) < std::abs(w.last)) {
                ++w.steps;
            } else {
                w.first = away, w.since = now, w.steps = 0;
                ++w.again;
            }
            w.last = away;
            w.moved = now;
        }
        if (w.again > kAgain)
            continue;
        const double period = w.steps ? (w.moved - w.since) / w.steps : 0;
        if (w.steps >= kSteps && now - w.moved <= std::max(kSure, 3 * period)) {
            turn.left = std::abs(away) * (w.moved - w.since) / (std::abs(w.first) - std::abs(away));
            out.push_back(turn);
        } else if (now - w.moved < kSure && w.steps < kSteps) {
            turn.unsure = true;
            out.push_back(turn);
        }
    }
}

// made by Prostone - leakd.fr
void Until::ofThread(Env& env, const lua_State* co, double now, std::vector<Turn>& out) {
    int frames = 0;
    for (const CallInfo* ci = co->ci; ci > co->base_ci && frames < kMaxFrames; --ci) {
        if (!isLua(ci))
            continue;
        ++frames;
        const ptrdiff_t alive = (ci == co->ci ? co->top : (ci + 1)->func) - ci->base;
        Reader r{env, clvalue(ci->func), clvalue(ci->func)->l.p, ci->base, alive, now, {}};
        const int at = int(ci->savedpc - r.p->code) - 1;
        int first = -1, last = -1;
        for (int pc = 0; pc < r.p->sizecode; pc += Luau::getOpLength(opOf(r.p->code[pc]))) {
            const LuauOpcode op = opOf(r.p->code[pc]);
            if (pc < at || (op != LOP_JUMPBACK && op != LOP_FORNLOOP && op != LOP_FORGLOOP))
                continue;
            const int back = Luau::getJumpTarget(r.p->code[pc], uint32_t(pc));
            if (back >= 0 && back <= at && pc - back <= kMaxCode)
                first = back, last = pc;
        }
        if (first >= 0 && r.take(first, last))
            look(r, reinterpret_cast<uintptr_t>(co) ^ reinterpret_cast<uintptr_t>(r.p), now, out);
    }
}

void Until::ofHandler(Env& env, const Closure* f, double now, std::vector<Turn>& out) {
    if (!f || f->isC)
        return;
    Reader r{env, f, f->l.p, nullptr, 0, now, {}};
    if (r.p->sizecode <= 2 * kMaxCode && r.take(0, r.p->sizecode - 1))
        look(r, reinterpret_cast<uintptr_t>(f), now, out);
}

}
