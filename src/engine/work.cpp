// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/work.h"

#include "Luau/Bytecode.h"
#include "Luau/BytecodeUtils.h"

#include "lua.h"
#include "lualib.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rbx::work {
namespace {

constexpr uint32_t kCalledByC = 35'000;
constexpr uint32_t kLibrary = 25'000;
constexpr uint32_t kEngine = 150'000;
constexpr uint32_t kMatchStep = 5'000;
constexpr int64_t kReading = 20'000;
constexpr int64_t kBytes = 100;
constexpr size_t kLargeBlock = 65'536;

constexpr uint32_t costOf(int op) {
    switch (op) {
    case LOP_FORNLOOP: case LOP_FORGLOOP: case LOP_JUMPBACK: return 7000;
    case LOP_CAPTURE: case LOP_PREPVARARGS: return 0;
    case LOP_GETUPVAL: case LOP_SETUPVAL: case LOP_CLOSEUPVALS: return 1300;
    case LOP_GETIMPORT: return 1500;
    case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_SUBRK: case LOP_MINUS: return 2200;
    case LOP_DIV: case LOP_DIVK: case LOP_DIVRK: return 2500;
    case LOP_MOD: case LOP_MODK: case LOP_POW: case LOP_POWK: case LOP_IDIV: case LOP_IDIVK: return 5000;
    case LOP_GETTABLE: case LOP_GETTABLEKS: case LOP_GETTABLEN: case LOP_SETTABLE: case LOP_SETTABLEKS: case LOP_SETTABLEN:
    case LOP_GETUDATAKS: case LOP_SETUDATAKS: case LOP_NAMECALL: case LOP_NAMECALLUDATA: case LOP_GETVARARGS: case LOP_RETURN: return 3000;
    case LOP_CALL: case LOP_CALLFB: return 17000;
    case LOP_FASTCALL: case LOP_FASTCALL1: case LOP_FASTCALL2: case LOP_FASTCALL2K: case LOP_FASTCALL3: return 5000;
    case LOP_GETGLOBAL: case LOP_SETGLOBAL: case LOP_LENGTH: return 7000;
    case LOP_NEWTABLE: case LOP_DUPTABLE: case LOP_SETLIST: case LOP_NEWCLOSURE: case LOP_DUPCLOSURE: return 37000;
    case LOP_CONCAT: return 60000;
    default: return 1100;
    }
}
constexpr auto kCosts = [] {
    std::array<uint32_t, 256> all{};
    for (int op = 0; op < 256; ++op)
        all[size_t(op)] = costOf(op);
    return all;
}();

// LeakD Env Logger
LuauOpcode opOf(Instruction insn) { return LuauOpcode(LUAU_INSN_OP(insn)); }

struct Native {
    enum class Size : uint8_t { None, Items, Bytes, Sorted, Function };
    uint32_t base = kLibrary;
    uint32_t each = 0;
    Size size = Size::None;
};

struct Known {
    const char *library, *name;
    Native cost;
};
using Size = Native::Size;
constexpr Known kKnown[] = {
    {"table", "sort", {100'000, 5'000, Size::Sorted}},
    {"table", "concat", {60'000, 50'000, Size::Items}},
    {"table", "clone", {60'000, 500, Size::Items}},
    {"table", "find", {40'000, 1'500, Size::Items}},
    {"table", "unpack", {30'000, 1'000, Size::Items}},
    {"string", "find", {80'000, 50, Size::Bytes}},
    {"string", "match", {80'000}},
    {"string", "gmatch", {150'000}},
    {"string", "gsub", {90'000}},
    {"string", "format", {200'000}},
    {"string", "split", {100'000, 5'000, Size::Bytes}},
    {"string", "rep", {40'000}},
    {"string", "reverse", {40'000, 300, Size::Bytes}},
    {"string", "upper", {40'000, 300, Size::Bytes}},
    {"string", "lower", {40'000, 300, Size::Bytes}},
    {"coroutine", "create", {400'000}},
    {"coroutine", "wrap", {400'000}},
    {"coroutine", "resume", {70'000}},
    {"coroutine", "yield", {50'000}},
    {"", "error", {2'000'000}},
    {"", "pcall", {40'000, 0, Size::Function}},
    {"", "xpcall", {40'000, 0, Size::Function}},
    {"", "tostring", {80'000}},
};

struct Table {
    const Proto* p = nullptr;
    int line = 0, id = 0;
    std::vector<double> before;
    std::vector<uint8_t> depth;
};
constexpr int kMaxDepth = 60;

// by LeakD
Table measure(const Proto* p) {
    const size_t size = size_t(p->sizecode);
    std::vector<int> spans(size + 1);
    for (size_t i = 0; i < size; i += size_t(Luau::getOpLength(opOf(p->code[i])))) {
        const LuauOpcode op = opOf(p->code[i]);
        if (op == LOP_FORNPREP || op == LOP_FORGPREP || op == LOP_FORGPREP_INEXT || op == LOP_FORGPREP_NEXT)
            continue;
        const int target = Luau::getJumpTarget(p->code[i], uint32_t(i));
        const size_t from = i + size_t(Luau::getOpLength(op));
        if (target < 0 || size_t(target) <= from || size_t(target) > size)
            continue;
        const bool fast = op == LOP_FASTCALL || op == LOP_FASTCALL1 || op == LOP_FASTCALL2 || op == LOP_FASTCALL2K || op == LOP_FASTCALL3;
        const int less = fast ? 3 : 1;
        spans[from] += less;
        spans[size_t(target)] -= less;
    }
    Table out{p, p->linedefined, p->bytecodeid, {}, {}};
    out.before.resize(size + 1);
    out.depth.resize(size + 1);
    double sum = 0;
    int depth = 0;
    for (size_t i = 0; i < size;) {
        const size_t length = std::min(size_t(Luau::getOpLength(opOf(p->code[i]))), size - i);
        for (size_t k = 0; k < length; ++k) {
            depth += spans[i + k];
            out.before[i + k] = sum;
            out.depth[i + k] = uint8_t(std::clamp(depth, 0, kMaxDepth));
        }
        sum += std::ldexp(double(kCosts[opOf(p->code[i])]), -int(out.depth[i]));
        i += length;
    }
    out.before[size] = sum;
    return out;
}

}

struct State {
    enum class Kind : uint8_t { Plain, Return, Loop, Call };
    struct Entry {
        const Instruction *at = nullptr, *from = nullptr;
        const Instruction *next = nullptr, *back = nullptr;
        uint32_t round = 0, cost = 0, turn = 0;
        Kind kind = Kind::Plain;
    };
    struct Frame {
        const Instruction *code = nullptr, *at = nullptr;
        const Instruction *next = nullptr, *back = nullptr;
    };
    static constexpr size_t kEntries = 4096, kFrames = 64, kTables = 20'000;

// Discord: prostone_hel - leakd.fr
    const lua_State* L = nullptr;
    ptrdiff_t level = 0;
    bool called = false;
    uint32_t round = 1;
    Frame frames[kFrames];
    Entry entries[kEntries];
    std::unordered_map<const Instruction*, Table> tables;
    std::unordered_map<lua_CFunction, Native> natives;
    struct Recent {
        lua_CFunction f = nullptr;
        const Native* cost = nullptr;
    } recent[256];
};
constinit thread_local Meter gMeter;

namespace {

thread_local std::unique_ptr<State> gOwner;
constexpr Native kUnknown{kEngine};

uint32_t stretch(State& s, const Proto* p, const Instruction* from, const Instruction* at) {
    if (s.tables.size() >= State::kTables)
        s.tables.clear();
    Table& t = s.tables[p->code];
    if (t.p != p || t.line != p->linedefined || t.id != p->bytecodeid || t.before.size() != size_t(p->sizecode) + 1)
        t = measure(p);
    const size_t a = size_t(from - p->code), b = size_t(at - p->code);
    const double cost = std::ldexp(t.before[b] - t.before[a], std::min(t.depth[a], t.depth[b]));
    return uint32_t(std::min(cost + kCosts[opOf(*at)], 4e9));
}

State::Entry place(State& s, const Proto* p, const Instruction* from, const Instruction* at) {
    State::Entry e;
    e.at = at;
    e.from = from;
    e.round = s.round;
    e.cost = stretch(s, p, from, at);
    e.next = e.back = at + 1;
    const Instruction insn = *at;
    bool loops = false;
    switch (opOf(insn)) {
    case LOP_RETURN: e.kind = State::Kind::Return; break;
    case LOP_FORNLOOP:
        e.back = at + 1 + LUAU_INSN_D(insn);
        loops = true;
        break;
    case LOP_FORGLOOP:
        e.next = at + 2;
        e.back = at + 1 + LUAU_INSN_D(insn);
        loops = true;
        break;
    case LOP_JUMPBACK:
        e.next = e.back = at + 1 + LUAU_INSN_D(insn);
        loops = true;
        break;
    case LOP_JUMPX: e.next = e.back = at + 1 + LUAU_INSN_E(insn); break;
    case LOP_CALL:
    case LOP_CALLFB: e.kind = State::Kind::Call; break;
    default: break;
    }
    if (loops && e.back >= p->code && e.back <= at)
        e.kind = State::Kind::Loop, e.turn = stretch(s, p, e.back, at);
    return e;
}

// by LeakD - leakd.fr
int64_t nativeCost(State& s, const TValue* f, int arguments, int nested = 0) {
    const Closure* c = clvalue(f);
    if (!c->isC)
        return kCalledByC;
    State::Recent& recent = s.recent[(uintptr_t(c->c.f) >> 4) % std::size(s.recent)];
    if (recent.f != c->c.f) {
        const auto known = s.natives.find(c->c.f);
        recent = {c->c.f, known == s.natives.end() ? &kUnknown : &known->second};
    }
    const Native& n = *recent.cost;
    const TValue* first = arguments > 0 ? f + 1 : nullptr;
    int64_t out = n.base;
    switch (n.size) {
    case Size::None: break;
    case Size::Bytes:
        if (first && ttisstring(first))
            out += int64_t(n.each) * tsvalue(first)->len;
        break;
    case Size::Items:
        if (first && ttistable(first))
            out += int64_t(n.each) * hvalue(first)->sizearray;
        break;
    case Size::Sorted:
        if (first && ttistable(first) && arguments == 1 && hvalue(first)->sizearray > 1)
            out += int64_t(double(n.each) * hvalue(first)->sizearray * std::log2(double(hvalue(first)->sizearray)));
        break;
    case Size::Function:
        if (first && ttisfunction(first) && clvalue(first)->isC && nested < 2)
            out += nativeCost(s, first, arguments - 1, nested + 1);
        break;
    }
    return out;
}

}

void begin(lua_State* L) {
    gOwner = std::make_unique<State>();
    gMeter = {};
    gMeter.state = gOwner.get();
    lua_rawcheckstack(L, 4);
    const auto learn = [&](lua_CFunction f, const char* library, const char* name) {
        Native cost;
        for (const Known& k : kKnown)
            if (std::string_view(k.library) == library && std::string_view(k.name) == name)
                cost = k.cost;
        gOwner->natives.insert_or_assign(f, cost);
    };
    const auto each = [&](const char* library) {
        for (int i = 0; (i = lua_rawiter(L, -1, i)) >= 0; lua_pop(L, 2))
            if (lua_type(L, -2) == LUA_TSTRING && lua_iscfunction(L, -1))
                learn(lua_tocfunction(L, -1), library, lua_tostring(L, -2));
    };
    for (const char* library : {"string", "table", "math", "bit32", "buffer", "utf8", "os", "coroutine", "debug", "vector"}) {
        lua_rawgetfield(L, -1, library);
        if (lua_istable(L, -1))
            each(library);
        lua_pop(L, 1);
    }
    each("");
}

// leakd.fr
void reading(const lua_State* L) {
    gMeter.spent += kReading;
    if (gMeter.counting || !gMeter.state)
        return;
    gMeter.counting = true;
    gMeter.frame = nullptr;
    State& s = *gMeter.state;
    s.L = nullptr;
    std::fill(std::begin(s.frames), std::end(s.frames), State::Frame{});
    if (!L)
        return;
    const CallInfo* ci = L->ci;
    while (ci > L->base_ci && !isLua(ci))
        --ci;
    if (!isLua(ci) || ci->savedpc <= ci->p->code)
        return;
    s.L = L;
    s.level = ci - L->base_ci;
    s.called = false;
    s.frames[size_t(s.level) % State::kFrames] = {ci->p->code, ci->savedpc - 1, ci->savedpc, ci->savedpc};
}

void safepoint(Meter& meter, lua_State* L) {
    State& s = *meter.state;
    const CallInfo* ci = L->ci;
    meter.frame = nullptr;
    if (!isLua(ci)) {
        meter.spent += kMatchStep;
        return;
    }
    const Proto* p = ci->p;
    const Instruction* at = ci->savedpc - 1;
    const ptrdiff_t level = ci - L->base_ci;
    State::Frame& frame = s.frames[size_t(level) % State::kFrames];
    const Instruction* from = at;
    if (L == s.L) {
        if (level > s.level) {
            from = p->code;
            if (!s.called)
                meter.spent += kCalledByC;
        } else if (frame.code == p->code) {
            from = at > frame.at ? frame.next : frame.back;
        }
        if (from > at || from < p->code)
            from = at;
    }
    State::Entry& e = s.entries[((uintptr_t(at) >> 2) ^ (uintptr_t(from) >> 2) * 31) % State::kEntries];
    if (e.at != at || e.from != from || e.round != s.round)
        e = place(s, p, from, at);
    meter.spent += e.cost;

// by Prostone
    s.L = L;
    s.level = level;
    s.called = false;
    frame = {p->code, at, e.next, e.back};
    switch (e.kind) {
    case State::Kind::Plain: break;
    case State::Kind::Return: s.level = level - 1; break;
    case State::Kind::Loop: meter.frame = ci, meter.at = ci->savedpc, meter.turn = e.turn; break;
    case State::Kind::Call: {
        const Instruction insn = *at;
        const TValue* f = ci->base + LUAU_INSN_A(insn);
        const int given = int(LUAU_INSN_B(insn)) - 1;
        if (!ttisfunction(f))
            break;
        if (clvalue(f)->isC)
            meter.spent += nativeCost(s, f, given >= 0 ? given : int(L->top - f) - 1);
        else
            s.called = true;
        break;
    }
    }
}

void loaded(const Proto* main) {
    if (!gMeter.state)
        return;
    std::vector<const Proto*> all{main};
    while (!all.empty()) {
        const Proto* p = all.back();
        all.pop_back();
        gMeter.state->tables.erase(p->code);
        all.insert(all.end(), p->p, p->p + p->sizep);
    }
    ++gMeter.state->round;
    gMeter.frame = nullptr;
}

void allocated(size_t bytes) {
    if (bytes >= kLargeBlock)
        gMeter.spent += int64_t(bytes) * kBytes;
}

void add(int64_t picoseconds) { gMeter.spent += picoseconds; }

double seconds() { return double(gMeter.spent) * 1e-12; }

// made by Prostone - leakd.fr
}
