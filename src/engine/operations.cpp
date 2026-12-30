// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/operations.h"

#include "core/log.h"
#include "engine/env.h"
#include "engine/imports.h"
#include "engine/operations_internal.h"

#include "Luau/BytecodeUtils.h"

#include "lua.h"
#include "lualib.h"

#include "lbytecode.h"
#include "ldebug.h"
#include "ldo.h"
#include "lgc.h"
#include "lnumutils.h"
#include "lobject.h"
#include "lstate.h"
#include "ltm.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <unordered_map>
#include <vector>

namespace rbx::operations {
namespace {

constexpr uint32_t kCompared = LUAU_WATCH_COUNT(1);
constexpr uint32_t kDispatched = LUAU_WATCH_COUNT(2);
constexpr int kNoSite = -2;
constexpr size_t kTold = SIZE_MAX;
constexpr size_t kSureText = 64 << 10;
constexpr size_t kNothing = 256 << 10;
constexpr uint64_t kSlowLooks = 40;
constexpr int64_t kLook = 5;

struct Operation {
    Form form = Form::None;
    const char* name = "";
    Category category = kMath;
    bool negated = false;
};

// made by Prostone - leakd.fr
const std::array<Operation, 256>& operations() {
    static const std::array<Operation, 256> table = [] {
        std::array<Operation, 256> t{};
        auto arithmetic = [&](const char* name, int registers, int constant) {
            t[registers] = {Form::Registers, name, kMath};
            t[constant] = {Form::Constant, name, kMath};
        };
        arithmetic("+", LOP_ADD, LOP_ADDK);
        arithmetic("-", LOP_SUB, LOP_SUBK);
        arithmetic("*", LOP_MUL, LOP_MULK);
        arithmetic("/", LOP_DIV, LOP_DIVK);
        arithmetic("%", LOP_MOD, LOP_MODK);
        arithmetic("^", LOP_POW, LOP_POWK);
        arithmetic("//", LOP_IDIV, LOP_IDIVK);
        t[LOP_SUBRK] = {Form::Reversed, "-", kMath};
        t[LOP_DIVRK] = {Form::Reversed, "/", kMath};
        t[LOP_MINUS] = {Form::Unary, "-", kMath};
        t[LOP_LENGTH] = {Form::Unary, "#", kLen};
        t[LOP_CONCAT] = {Form::Concat, "..", kConcat};
        t[LOP_JUMPIFEQ] = {Form::Compare, "==", kCompare, false};
        t[LOP_JUMPIFLE] = {Form::Compare, "<=", kCompare, false};
        t[LOP_JUMPIFLT] = {Form::Compare, "<", kCompare, false};
        t[LOP_JUMPIFNOTEQ] = {Form::Compare, "==", kCompare, true};
        t[LOP_JUMPIFNOTLE] = {Form::Compare, "<=", kCompare, true};
        t[LOP_JUMPIFNOTLT] = {Form::Compare, "<", kCompare, true};
        for (int op : {LOP_JUMPXEQKNIL, LOP_JUMPXEQKB, LOP_JUMPXEQKN, LOP_JUMPXEQKS})
            t[op] = {Form::CompareK, "==", kCompare};
        for (int op : {LOP_FASTCALL, LOP_FASTCALL1, LOP_FASTCALL2, LOP_FASTCALL2K, LOP_FASTCALL3})
            t[op] = {Form::Fast};
        t[LOP_CALL] = t[LOP_CALLFB] = {Form::Call};
        t[LOP_GETTABLE] = {Form::Member, "member", kBuiltin};
        t[LOP_GETTABLEKS] = t[LOP_GETUDATAKS] = {Form::MemberK, "member", kBuiltin};
        t[LOP_GETIMPORT] = {Form::Import, "member", kBuiltin};
        return t;
    }();
    return table;
}

const std::array<Library, 256>& fastFunctions() {
    static const std::array<Library, 256> table = [] {
        std::array<Library, 256> t{};
        auto put = [&](Category category, std::initializer_list<std::pair<int, const char*>> list) {
            for (auto [id, name] : list)
                t[id] = {name, category};
        };
        put(kMath, {{LBF_MATH_ABS, "math.abs"}, {LBF_MATH_ACOS, "math.acos"}, {LBF_MATH_ASIN, "math.asin"}, {LBF_MATH_ATAN2, "math.atan2"},
                       {LBF_MATH_ATAN, "math.atan"}, {LBF_MATH_CEIL, "math.ceil"}, {LBF_MATH_COSH, "math.cosh"}, {LBF_MATH_COS, "math.cos"},
                       {LBF_MATH_DEG, "math.deg"}, {LBF_MATH_EXP, "math.exp"}, {LBF_MATH_FLOOR, "math.floor"}, {LBF_MATH_FMOD, "math.fmod"},
                       {LBF_MATH_FREXP, "math.frexp"}, {LBF_MATH_LDEXP, "math.ldexp"}, {LBF_MATH_LOG10, "math.log10"}, {LBF_MATH_LOG, "math.log"},
                       {LBF_MATH_MAX, "math.max"}, {LBF_MATH_MIN, "math.min"}, {LBF_MATH_MODF, "math.modf"}, {LBF_MATH_POW, "math.pow"},
                       {LBF_MATH_RAD, "math.rad"}, {LBF_MATH_SINH, "math.sinh"}, {LBF_MATH_SIN, "math.sin"}, {LBF_MATH_SQRT, "math.sqrt"},
                       {LBF_MATH_TANH, "math.tanh"}, {LBF_MATH_TAN, "math.tan"}, {LBF_MATH_CLAMP, "math.clamp"}, {LBF_MATH_SIGN, "math.sign"},
                       {LBF_MATH_ROUND, "math.round"}, {LBF_MATH_LERP, "math.lerp"}, {LBF_MATH_ISNAN, "math.isnan"}, {LBF_MATH_ISINF, "math.isinf"},
                       {LBF_MATH_ISFINITE, "math.isfinite"}});
        put(kBit, {{LBF_BIT32_ARSHIFT, "bit32.arshift"}, {LBF_BIT32_BAND, "bit32.band"}, {LBF_BIT32_BNOT, "bit32.bnot"}, {LBF_BIT32_BOR, "bit32.bor"},
                      {LBF_BIT32_BXOR, "bit32.bxor"}, {LBF_BIT32_BTEST, "bit32.btest"}, {LBF_BIT32_EXTRACT, "bit32.extract"},
                      {LBF_BIT32_EXTRACTK, "bit32.extract"}, {LBF_BIT32_LROTATE, "bit32.lrotate"}, {LBF_BIT32_LSHIFT, "bit32.lshift"},
                      {LBF_BIT32_REPLACE, "bit32.replace"}, {LBF_BIT32_RROTATE, "bit32.rrotate"}, {LBF_BIT32_RSHIFT, "bit32.rshift"},
                      {LBF_BIT32_COUNTLZ, "bit32.countlz"}, {LBF_BIT32_COUNTRZ, "bit32.countrz"}, {LBF_BIT32_BYTESWAP, "bit32.byteswap"}});
        put(kString, {{LBF_STRING_BYTE, "string.byte"}, {LBF_STRING_CHAR, "string.char"}, {LBF_STRING_LEN, "string.len"}, {LBF_STRING_SUB, "string.sub"}});
        put(kTable, {{LBF_TABLE_INSERT, "table.insert"}, {LBF_TABLE_UNPACK, "table.unpack"}, {LBF_TABLE_CREATE, "table.create"}, {LBF_TABLE_CLEAR, "table.clear"}});
        put(kBuffer, {{LBF_BUFFER_READI8, "buffer.readi8"}, {LBF_BUFFER_READU8, "buffer.readu8"}, {LBF_BUFFER_WRITEU8, "buffer.writeu8"},
                         {LBF_BUFFER_READI16, "buffer.readi16"}, {LBF_BUFFER_READU16, "buffer.readu16"}, {LBF_BUFFER_WRITEU16, "buffer.writeu16"},
                         {LBF_BUFFER_READI32, "buffer.readi32"}, {LBF_BUFFER_READU32, "buffer.readu32"}, {LBF_BUFFER_WRITEU32, "buffer.writeu32"},
                         {LBF_BUFFER_READF32, "buffer.readf32"}, {LBF_BUFFER_WRITEF32, "buffer.writef32"}, {LBF_BUFFER_READF64, "buffer.readf64"},
                         {LBF_BUFFER_WRITEF64, "buffer.writef64"}});
        put(kVector, {{LBF_VECTOR, "Vector3.new"}, {LBF_VECTOR_MAGNITUDE, "vector.magnitude"}, {LBF_VECTOR_NORMALIZE, "vector.normalize"},
                         {LBF_VECTOR_CROSS, "vector.cross"}, {LBF_VECTOR_DOT, "vector.dot"}, {LBF_VECTOR_FLOOR, "vector.floor"},
                         {LBF_VECTOR_CEIL, "vector.ceil"}, {LBF_VECTOR_ABS, "vector.abs"}, {LBF_VECTOR_SIGN, "vector.sign"},
                         {LBF_VECTOR_CLAMP, "vector.clamp"}, {LBF_VECTOR_MIN, "vector.min"}, {LBF_VECTOR_MAX, "vector.max"},
                         {LBF_VECTOR_LERP, "vector.lerp"}});
        return t;
    }();
    return table;
}

// LeakD Env Logger
void settle(lua_State* L, Spy& spy, Thread& t, int depth, int at) {
    static thread_local std::array<Operand, kMaxOperands> results;
    while (t.used > 0 && t.pending[t.used - 1].depth >= depth) {
        Pending& p = t.pending[--t.used];
        if (p.depth > depth || p.proto != L->ci->p) {
            record(L, spy, p, {}, true, "raised an error");
            continue;
        }
        const Proto* proto = p.proto;
        const int from = int(p.pc - proto->code);
        switch (p.form) {
        case Form::Compare:
        case Form::CompareK: {
            bool jumped = at != from + 2;
            bool holds = p.negated ? !jumped : jumped;
            const Instruction next = from + 2 < proto->sizecode ? proto->code[from + 2] : 0;
            const char* note = !p.negated || LUAU_INSN_OP(next) == LOP_LOADB ? "" : holds ? "branch taken" : "branch not taken";
            Operand& answer = results[0];
            answer.type = Type::Boolean;
            answer.number = holds;
            answer.text.clear();
            answer.length = 0;
            if (p.telling)
                remember(spy, spy.sites[p.site], p.operands[0], p.operands[1], holds);
            record(L, spy, p, {results.data(), 1}, false, note);
            break;
        }
        case Form::Fast:
            if (at != p.after)
                break;
            ++spy.total;
            [[fallthrough]];
        case Form::Call: {
            const int all = p.wanted >= 0 ? p.wanted : int(L->top - (L->base + p.target));
            const size_t count = size_t(std::clamp(all, 0, int(kMaxOperands)));
            const bool rich = isRich(spy.sites[p.site]);
            for (size_t i = 0; i < count; ++i)
                read(L, L->base + p.target + i, results[i], kKeptText, rich);
            record(L, spy, p, {results.data(), count}, false, "");
            break;
        }
        default:
            read(L, L->base + p.target, results[0], kKeptText, isRich(spy.sites[p.site]));
            record(L, spy, p, {results.data(), 1}, false, "");
            break;
        }
    }
}

// by LeakD
int siteOf(Spy& spy, const Proto* p, Step& s, int at, const char* name, Category category, bool operation) {
    if (s.site >= 0 && spy.sites[size_t(s.site)].name == name)
        return s.site;
    if (spy.sites.size() >= kMaxSites) {
        if (s.site == -1 && operations()[LUAU_INSN_OP(p->code[at])].form != Form::Call)
            s.site = kNoSite;
        return -1;
    }
    Site site;
    site.name = name;
    site.category = category;
    site.operation = operation;
    site.line = s.shape->oneLine ? 0 : luaG_getline(const_cast<Proto*>(p), at);
    spy.sites.push_back(std::move(site));
    s.site = int(spy.sites.size()) - 1;
    s.fold = s.tellingFold = nullptr;
    return s.site;
}

void leaveOutDispatch(const Proto* p, Shape& f);

struct CallAt {
    int target, wanted, after, given;
};
CallAt callAt(lua_State* L, const Proto* p, int index) {
    const Instruction call = p->code[index];
    const int target = LUAU_INSN_A(call), given = LUAU_INSN_B(call) - 1;
    return {target, LUAU_INSN_C(call) - 1, index + Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(call))), given >= 0 ? given : int(L->top - (L->base + target) - 1)};
}

void begin(lua_State* L, Spy& spy, Thread& t, Step& s, const Instruction* pc) {
    const Proto* p = L->ci->p;
    Shape& f = *s.shape;
    const int at = int(pc - p->code);
    const Instruction insn = *pc;
    const Operation& op = operations()[LUAU_INSN_OP(insn)];
    const uint32_t aux = at + 1 < p->sizecode ? pc[1] : 0;
    StkId base = L->base;
    const TValue* k = p->k;

    const char* name = op.name;
    Category category = op.category;
    const TValue* values[kMaxOperands] = {};
    TValue made[2];
    const TValue* last = nullptr;
    size_t count = 0;
    int target = LUAU_INSN_A(insn), after = 0, expected = 0;
    bool negated = op.negated;
    const Library* library = nullptr;
    Library unnamed;
    auto take = [&](const CallAt& call) {
        target = call.target, expected = call.wanted, after = call.after;
        return call.given;
    };
    auto takeArguments = [&](int given) {
        count = size_t(std::max(given, 0));
        for (size_t i = 0; i < std::min(count, kMaxOperands); ++i)
            values[i] = base + target + 1 + i;
    };

// Discord: prostone_hel - leakd.fr
    switch (op.form) {
    case Form::Registers:
        values[0] = base + LUAU_INSN_B(insn), values[1] = base + LUAU_INSN_C(insn), count = 2;
        break;
    case Form::Constant: values[0] = base + LUAU_INSN_B(insn), values[1] = k + LUAU_INSN_C(insn), count = 2; break;
    case Form::Reversed: values[0] = k + LUAU_INSN_B(insn), values[1] = base + LUAU_INSN_C(insn), count = 2; break;
    case Form::Unary: values[0] = base + LUAU_INSN_B(insn), count = 1; break;
    case Form::Concat:
        count = size_t(LUAU_INSN_C(insn) - LUAU_INSN_B(insn) + 1);
        for (size_t i = 0; i < std::min(count, kMaxOperands); ++i)
            values[i] = base + LUAU_INSN_B(insn) + i;
        break;
    case Form::Compare: values[0] = base + target, values[1] = base + (aux & 0xFF), count = 2; break;
    case Form::CompareK:
        values[0] = base + target, count = 2;
        negated = aux >> 31;
        if (LUAU_INSN_OP(insn) == LOP_JUMPXEQKNIL || LUAU_INSN_OP(insn) == LOP_JUMPXEQKB) {
            if (LUAU_INSN_OP(insn) == LOP_JUMPXEQKNIL)
                setnilvalue(&made[0]);
            else
                setbvalue(&made[0], int(aux & 1));
            values[1] = &made[0];
        } else {
            values[1] = k + (aux & 0xFFFFFF);
        }
        break;
    case Form::Fast: {
        library = &fastFunctions()[LUAU_INSN_A(insn)];
        const int call = at + 1 + LUAU_INSN_C(insn);
        if (!library->name || call >= p->sizecode)
            return;
        int given = take(callAt(L, p, call));
        switch (LUAU_INSN_OP(insn)) {
        case LOP_FASTCALL: takeArguments(given); break;
        case LOP_FASTCALL1: values[0] = base + LUAU_INSN_B(insn), count = 1; break;
        case LOP_FASTCALL2: values[0] = base + LUAU_INSN_B(insn), values[1] = base + (aux & 0xFF), count = 2; break;
        case LOP_FASTCALL2K:
            values[0] = base + LUAU_INSN_B(insn), values[1] = k + aux, count = 2;
            if (LUAU_INSN_A(insn) == LBF_BIT32_EXTRACTK && ttisnumber(values[1])) {
                int both = int(nvalue(values[1]));
                setnvalue(&made[0], both & 31);
                setnvalue(&made[1], (both >> 5) + 1);
                values[1] = &made[0], values[2] = &made[1], count = 3;
            }
            break;
        default: values[0] = base + LUAU_INSN_B(insn), values[1] = base + (aux & 0xFF), values[2] = base + (aux >> 8 & 0xFF), count = 3; break;
        }
        break;
    }
    case Form::Call: {
        const TValue* function = base + target;
        library = s.library;
        if (!library) {
            unnamed.category = kBuiltin;
            library = &unnamed;
        }
        takeArguments(take(callAt(L, p, at)));
        if (library == &unnamed)
            unnamed.name = nameOf(L, spy, clvalue(function), count ? values[0] : nullptr);
        break;
    }
    case Form::Member:
    case Form::MemberK: {
        const TValue* object = base + LUAU_INSN_B(insn);
        if (!ttisuserdata(object) && !ttisvector(object))
            return;
        values[0] = object, count = 2;
        values[1] = op.form == Form::Member ? base + LUAU_INSN_C(insn) : k + (LUAU_INSN_OP(insn) == LOP_GETUDATAKS ? LUAU_INSN_AUX_KV16(aux) : aux);
        break;
    }
    case Form::Import: {
        LuaTable* env = clvalue(L->ci->func)->env;
        if (env->safeenv && !ttisnil(k + LUAU_INSN_D(insn)))
            return;
        const int names = imports::countAt(p, at);
        const TValue* object = imports::look(L, env, imports::nameAt(p, at, 0));
        int i = 1;
        for (; i < names && ttistable(object); ++i)
            object = imports::look(L, hvalue(object), imports::nameAt(p, at, i));
        if (i >= names || (!ttisuserdata(object) && !ttisvector(object)) || !std::strcmp(luaT_objtypename(L, object), "Enums"))
            return;
        values[0] = object, values[1] = imports::nameAt(p, at, i), count = 2;
        if (i + 1 < names)
            last = imports::nameAt(p, at, i + 1);
        break;
    }
    case Form::None: return;
    }
    if (library)
        name = library->name, category = library->category;

// by LeakD - leakd.fr
    const bool compares = op.form == Form::Compare || op.form == Form::CompareK;
    const bool equality = compares && name[0] == '=';
    if (op.form != Form::Fast)
        ++spy.total;
    if (compares && !spy.everything) {
        if (f.dispatch[size_t(target)] || (op.form == Form::Compare && f.dispatch[aux & 0xFF])) {
            if (++f.dispatched > kDispatchRuns) {
                ++spy.dispatched;
                leaveOutDispatch(p, f);
                return;
            }
        }
        if (equality && (ttisnil(values[0]) || ttisboolean(values[0]) || ttisnil(values[1]) || ttisboolean(values[1])))
            return;
    }
    const int site = siteOf(spy, p, s, at, name, category, !library && category != kBuiltin);
    if (site < 0) {
        ++spy.unfollowed;
        return;
    }
    if (t.used == t.pending.size())
        t.pending.emplace_back();
    Pending& pending = t.pending[t.used++];
    pending.depth = int(L->ci - L->base_ci);
    pending.pc = pc;
    pending.proto = p;
    pending.site = uint32_t(site);
    pending.scope = threadInfo(L).scope;
    pending.form = op.form;
    pending.negated = negated;
    pending.target = target;
    pending.after = after;
    pending.wanted = expected;
    pending.count = count;
    const bool rich = isRich(spy.sites[size_t(site)]);
    for (size_t i = 0; i < std::min(count, kMaxOperands); ++i)
        read(L, values[i], pending.operands[i], equality ? kKeptCompared : kKeptText, rich);
    if (last) {
        Operand& path = pending.operands[1];
        path.text = (path.text + "." + svalue(last)).substr(0, kKeptText);
        path.length += 1 + tsvalue(last)->len;
    }
    pending.telling = equality && (ttisstring(values[0]) || ttisstring(values[1]) || unusual(pending.operands[1]) ||
                                      (op.form == Form::Compare && unusual(pending.operands[0])));
    if (pending.telling && (commonWord(pending.operands[0]) || commonWord(pending.operands[1]))) {
        pending.telling = false;
        remember(spy, spy.sites[size_t(site)], pending.operands[0], pending.operands[1], pending.operands[0] == pending.operands[1]);
    }
}

// leakd.fr
uint64_t bitsOf(double n) {
    uint64_t bits;
    std::memcpy(&bits, &n, sizeof bits);
    return bits;
}

Fold* seenThere(Spy& spy, Site& site, const TValue* const* values, size_t count) {
    if (spy.events < spy.maxEvents || site.seen.empty())
        return nullptr;
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < count; ++i) {
        const TValue* o = values[i];
        Type type;
        double number = 0;
        switch (ttype(o)) {
        case LUA_TNIL: type = Type::Nil; break;
        case LUA_TBOOLEAN: type = Type::Boolean, number = bvalue(o); break;
        case LUA_TNUMBER: type = Type::Number, number = nvalue(o); break;
        default: return nullptr;
        }
        hash = (hash ^ (uint64_t(type) + 1)) * 0x100000001B3ull;
        hash = (hash ^ bitsOf(number)) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 29;
        hash *= 0x100000001B3ull;
    }
    if (std::find(site.seen.begin(), site.seen.end(), uint32_t(hash ^ hash >> 32)) == site.seen.end())
        return nullptr;
    if (!site.fold)
        site.fold = std::make_unique<Fold>();
    return site.fold.get();
}

Fold* foldOf(Spy& spy, Step& s, const TValue* const* values, size_t count) {
    if (s.fold)
        return s.fold;
    if (s.site < 0)
        return nullptr;
    Site& site = spy.sites[size_t(s.site)];
    if ((s.fold = countedOnly(spy, site, false)))
        return s.fold;
    return seenThere(spy, site, values, count);
}

void ran(Spy& spy, Fold& fold, size_t count) {
    ++spy.total;
    ++fold.more;
    fold.raised = false;
    fold.count = uint8_t(std::min(count, Fold::kOperands));
}

// by Prostone
bool notFollowed(Spy& spy) {
    ++spy.total;
    ++spy.unfollowed;
    return true;
}

template <class Compute>
bool computed(Spy& spy, Step& s, const TValue* a, const TValue* b, Compute compute) {
    if (s.site == kNoSite)
        return notFollowed(spy);
    if (!ttisnumber(a) || !ttisnumber(b))
        return false;
    const double x = nvalue(a), y = nvalue(b), result = compute(x, y);
    if (result != result)
        return false;
    const TValue* values[] = {a, b};
    Fold* fold = foldOf(spy, s, values, 2);
    if (!fold)
        return false;
    ran(spy, *fold, 2);
    fold->number(0, x);
    fold->number(1, y);
    fold->number(Fold::kResult, result);
    return true;
}

bool negate(Spy& spy, Step& s, const TValue* a) {
    if (s.site == kNoSite)
        return notFollowed(spy);
    Fold* fold = ttisnumber(a) && nvalue(a) == nvalue(a) ? foldOf(spy, s, &a, 1) : nullptr;
    if (!fold)
        return false;
    ran(spy, *fold, 1);
    fold->number(0, nvalue(a));
    fold->number(Fold::kResult, -nvalue(a));
    return true;
}

LUAU_NOINLINE void firstAnswer(Fold& fold, bool answer) {
    Operand o;
    o.type = Type::Boolean;
    o.number = answer;
    fold.value(Fold::kResult, o);
}

// made by Prostone - leakd.fr
LUAU_FORCEINLINE void countAnswer(Fold& fold, bool answer) {
    constexpr size_t r = Fold::kResult;
    if (fold.over[r] == Fold::Over::Mixed)
        return;
    if (fold.over[r] == Fold::Over::Same && fold.first[r].type == Type::Boolean) {
        if ((fold.first[r].number != 0) != answer)
            fold.over[r] = Fold::Over::Mixed;
        return;
    }
    firstAnswer(fold, answer);
}

bool unusualNumber(double n) {
    return !(std::fabs(n) < 1000 && double(int(n)) == n);
}

bool isSame(const Operand& o, const TValue* v) {
    switch (ttype(v)) {
    case LUA_TNIL: return o.type == Type::Nil;
    case LUA_TBOOLEAN: return o.type == Type::Boolean && (o.number != 0) == (bvalue(v) != 0);
    case LUA_TNUMBER: return o.type == Type::Number && bitsOf(o.number) == bitsOf(nvalue(v));
    case LUA_TSTRING: {
        const TString* text = tsvalue(v);
        return o.type == Type::String && o.length == text->len && std::memcmp(o.text.data(), getstr(text), o.text.size()) == 0;
    }
    default: return false;
    }
}

LUAU_NOINLINE void rememberNumbers(Spy& spy, Site& site, double a, double b, bool equal) {
    static thread_local Operand first, second;
    first.type = second.type = Type::Number;
    first.number = a, second.number = b;
    remember(spy, site, first, second, equal);
}

enum class Order { Equal, LessEqual, Less };

template <Order order>
bool compare(Spy& spy, lua_State* L, Step& s, const TValue* a, const TValue* b, bool registers) {
    if (s.dispatch)
        return false;
    const TValue* values[] = {a, b};
    Site* site = s.site >= 0 ? &spy.sites[size_t(s.site)] : nullptr;
    if (ttisnumber(a) && ttisnumber(b)) {
        if (s.site == kNoSite)
            return notFollowed(spy);
        const double x = nvalue(a), y = nvalue(b);
        const bool holds = order == Order::Equal ? x == y : order == Order::LessEqual ? x <= y : x < y;
        Fold* fold = nullptr;
        if (order == Order::Equal && site && (unusualNumber(y) || (registers && unusualNumber(x)))) {
            fold = s.tellingFold;
            if (!fold && !(fold = s.tellingFold = countedOnly(spy, *site, true)) && !(fold = seenThere(spy, *site, values, 2)))
                return false;
            if (site->pair && isSame(site->pair->a, a) && isSame(site->pair->b, b)) {
                ++site->pair->runs;
                site->pair->equal += holds;
            } else {
                rememberNumbers(spy, *site, x, y, holds);
            }
        } else if (!(fold = foldOf(spy, s, values, 2))) {
            return false;
        }
        ran(spy, *fold, 2);
        fold->number(0, x);
        fold->number(1, y);
        countAnswer(*fold, holds);
        return true;
    }
    if (order != Order::Equal) {
        if (s.site == kNoSite)
            return notFollowed(spy);
        return false;
    }
    if (!spy.everything && (ttisnil(a) || ttisboolean(a) || ttisnil(b) || ttisboolean(b))) {
        ++spy.total;
        return true;
    }
    if (s.site == kNoSite)
        return notFollowed(spy);
    if (!site)
        return false;
    bool holds = false;
    if (ttype(a) == ttype(b)) {
        switch (ttype(a)) {
        case LUA_TNIL: holds = true; break;
        case LUA_TBOOLEAN: holds = bvalue(a) == bvalue(b); break;
        case LUA_TSTRING:
        case LUA_TFUNCTION:
        case LUA_TTHREAD:
        case LUA_TBUFFER: holds = gcvalue(a) == gcvalue(b); break;
        case LUA_TTABLE:
            if (hvalue(a)->metatable || hvalue(b)->metatable)
                return false;
            holds = hvalue(a) == hvalue(b);
            break;
        default: return false;
        }
    }
    Fold* fold = nullptr;
    if (ttisstring(a) || ttisstring(b) || (ttisnumber(b) && unusualNumber(nvalue(b))) || (registers && ttisnumber(a) && unusualNumber(nvalue(a)))) {
        if (spy.events < spy.maxEvents || !site->pair || !isSame(site->pair->a, a) || !isSame(site->pair->b, b))
            return false;
        if (!site->fold)
            site->fold = std::make_unique<Fold>();
        fold = site->fold.get();
        ++site->pair->runs;
        site->pair->equal += holds;
    } else if (!(fold = foldOf(spy, s, values, 2))) {
        return false;
    }
    ran(spy, *fold, 2);
    const bool rich = isRich(*site);
    fold->value(L, 0, a, kKeptCompared, rich);
    fold->value(L, 1, b, kKeptCompared, rich);
    countAnswer(*fold, holds);
    return true;
}

// LeakD Env Logger
void countLater(Spy& spy, Fold* fold, const Site& site, const Instruction* after, int target, int wanted, const TValue* const* values, size_t count) {
    Counted& c = spy.counted;
    c.fold = fold;
    c.after = after;
    c.target = target;
    c.wanted = wanted;
    c.count = count;
    c.rich = isRich(site);
    for (size_t i = 0; values && i < std::min(count, Fold::kOperands); ++i)
        c.operands[i] = *values[i];
    spy.due = LUAU_WATCH_DUE;
}

void ranCounted(lua_State* L, Spy& spy, const Instruction* pc) {
    const Counted& c = spy.counted;
    Fold& fold = *c.fold;
    spy.counted.fold = nullptr;
    if (pc != c.after)
        return;
    if (c.count != kTold) {
        ran(spy, fold, c.count);
        for (size_t i = 0; i < fold.count; ++i)
            fold.value(L, i, &c.operands[i], kKeptText, c.rich);
    }
    StkId first = L->base + c.target;
    if (c.wanted > 0 || (c.wanted < 0 && L->top > first))
        fold.value(L, Fold::kResult, first, kKeptText, c.rich);
}

bool power(Spy& spy, Step& s, const Instruction* pc, const TValue* a, const TValue* b) {
    if (s.site == kNoSite)
        return notFollowed(spy);
    const TValue* values[] = {a, b};
    Fold* fold = ttisnumber(a) && ttisnumber(b) ? foldOf(spy, s, values, 2) : nullptr;
    if (!fold)
        return false;
    countLater(spy, fold, spy.sites[size_t(s.site)], pc + 1, LUAU_INSN_A(*pc), 1, values, 2);
    return true;
}

bool length(Spy& spy, Step& s, const Instruction* pc, const TValue* o) {
    if (s.site == kNoSite)
        return notFollowed(spy);
    Fold* fold = ttisstring(o) || (ttistable(o) && !hvalue(o)->metatable) ? foldOf(spy, s, &o, 1) : nullptr;
    if (!fold)
        return false;
    countLater(spy, fold, spy.sites[size_t(s.site)], pc + 1, LUAU_INSN_A(*pc), 1, &o, 1);
    return true;
}

// by LeakD
bool join(lua_State* L, Spy& spy, Step& s, const Instruction* pc) {
    if (s.site == kNoSite)
        return notFollowed(spy);
    if (s.site < 0 || (!s.fold && !(s.fold = countedOnly(spy, spy.sites[size_t(s.site)], false))))
        return false;
    const TValue* first = L->base + LUAU_INSN_B(*pc);
    const size_t count = size_t(LUAU_INSN_C(*pc) - LUAU_INSN_B(*pc) + 1);
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!ttisstring(first + i) && !ttisnumber(first + i))
            return false;
        bytes += ttisstring(first + i) ? tsvalue(first + i)->len : 32;
    }
    if (bytes > kSureText)
        return false;
    Fold& fold = *s.fold;
    ran(spy, fold, count);
    for (size_t i = 0; i < fold.count; ++i)
        fold.value(L, i, first + i, kKeptText, false);
    if (fold.over[Fold::kResult] != Fold::Over::Mixed)
        countLater(spy, &fold, spy.sites[size_t(s.site)], pc + 1, LUAU_INSN_A(*pc), 1, nullptr, kTold);
    return true;
}

bool fastCall(lua_State* L, Spy& spy, Step& s, const Instruction* pc) {
    if (s.site == kNoSite) {
        ++spy.unfollowed;
        return true;
    }
    if (s.site < 0)
        return false;
    const Proto* p = L->ci->p;
    const Instruction insn = *pc;
    StkId base = L->base;
    const CallAt call = callAt(L, p, int(pc - p->code) + 1 + LUAU_INSN_C(insn));
    const TValue* values[Fold::kOperands];
    TValue made[2];
    size_t count = 0;
    switch (LUAU_INSN_OP(insn)) {
    case LOP_FASTCALL:
        count = size_t(std::max(call.given, 0));
        for (size_t i = 0; i < std::min(count, Fold::kOperands); ++i)
            values[i] = base + call.target + 1 + i;
        break;
    case LOP_FASTCALL1: values[0] = base + LUAU_INSN_B(insn), count = 1; break;
    case LOP_FASTCALL2: values[0] = base + LUAU_INSN_B(insn), values[1] = base + (pc[1] & 0xFF), count = 2; break;
    case LOP_FASTCALL2K:
        values[0] = base + LUAU_INSN_B(insn), values[1] = p->k + pc[1], count = 2;
        if (LUAU_INSN_A(insn) == LBF_BIT32_EXTRACTK && ttisnumber(values[1])) {
            const int both = int(nvalue(values[1]));
            setnvalue(&made[0], both & 31);
            setnvalue(&made[1], (both >> 5) + 1);
            values[1] = &made[0], values[2] = &made[1], count = 3;
        }
        break;
    default: values[0] = base + LUAU_INSN_B(insn), values[1] = base + (pc[1] & 0xFF), values[2] = base + (pc[1] >> 8 & 0xFF), count = 3; break;
    }
    Site& site = spy.sites[size_t(s.site)];
    Fold* fold = s.fold ? s.fold : (s.fold = countedOnly(spy, site, false));
    if (!fold && !(count <= Fold::kOperands && (fold = seenThere(spy, site, values, count))))
        return false;
    countLater(spy, fold, site, p->code + call.after, call.target, call.wanted, values, count);
    return true;
}

// Discord: prostone_hel - leakd.fr
template <class Work>
void atWork(lua_State* L, const Instruction* pc, Work work) {
    struct Here {
        CallInfo* ci;
        const Instruction* before;
        ~Here() { ci->savedpc = before; }
    } here{L->ci, L->ci->savedpc};
    L->ci->savedpc = pc + 1;
    work();
}

void changeThread(Spy& spy, lua_State* L, const Instruction* pc) {
    atWork(L, pc, [&] {
        if (spy.lastThread && spy.thread && spy.thread->used && spy.lastThread->status > LUA_YIELD && spy.lastThread->status != LUA_BREAK)
            drop(L, spy, *spy.thread, "raised an error");
        spy.thread = nullptr;
        spy.lastThread = L;
        const auto [it, fresh] = spy.threads.try_emplace(L);
        if (fresh)
            it->second.met = ++spy.threadsMet;
        spy.thread = &it->second;
    });
}

void arrive(Spy& spy, lua_State* L, const Instruction* pc) {
    spy.due = 0;
    if (spy.counted.fold)
        ranCounted(L, spy, pc);
    if (L != spy.lastThread || !spy.thread)
        changeThread(spy, L, pc);
    const ThreadInfo& info = threadInfo(L);
    spy.one = !spy.off && !info.internal && !info.game;
    const int depth = int(L->ci - L->base_ci);
    if (Thread& t = *spy.thread; t.used && !spy.off && t.pending[t.used - 1].depth >= depth)
        atWork(L, pc, [&] { settle(L, spy, t, depth, int(pc - L->ci->p->code)); });
}

const TValue kNil = {};
const std::array<TValue, 2> kBooleans = [] {
    std::array<TValue, 2> all{};
    setbvalue(&all[0], 0);
    setbvalue(&all[1], 1);
    return all;
}();

// by LeakD - leakd.fr
LUAU_NOINLINE void slowly(Spy& spy, lua_State* L, Step& s, const Instruction* pc) {
    if (spy.off)
        return;
    spy.looks += kSlowLooks;
    atWork(L, pc, [&] { begin(L, spy, *spy.thread, s, pc); });
    if (spy.thread->used)
        spy.due = LUAU_WATCH_DUE;
}

bool call(Spy& spy, const TValue* function, Step& s) {
    if (!ttisfunction(function) || !clvalue(function)->isC)
        return true;
    if (s.called != clvalue(function)) {
        auto it = spy.libraries.find(clvalue(function));
        s.library = it == spy.libraries.end() ? nullptr : &it->second;
        s.called = clvalue(function);
    }
    return !wanted(spy, s.library ? s.library->category : kBuiltin);
}

LUAU_FORCEINLINE void operation(Spy& spy, lua_State* L, Step& s, const Instruction* pc) {
    const Instruction insn = *pc;
    const int op = LUAU_INSN_OP(insn);
    const TValue* base = L->base;
    const TValue* k = L->ci->p->k;
    const TValue* ra = base + LUAU_INSN_A(insn);
    const TValue* rb = base + LUAU_INSN_B(insn);
    const TValue* rc = base + LUAU_INSN_C(insn);
    auto plus = [](double a, double b) { return a + b; };
    auto minus = [](double a, double b) { return a - b; };
    auto product = [](double a, double b) { return a * b; };
    auto quotient = [](double a, double b) { return a / b; };
    auto modulo = [](double a, double b) { return luai_nummod(a, b); };
    auto whole = [](double a, double b) { return luai_numidiv(a, b); };
    bool done = false;
    switch (op) {
    case LOP_CALL:
    case LOP_CALLFB: done = call(spy, ra, s); break;
    case LOP_ADD: done = computed(spy, s, rb, rc, plus); break;
    case LOP_SUB: done = computed(spy, s, rb, rc, minus); break;
    case LOP_MUL: done = computed(spy, s, rb, rc, product); break;
    case LOP_DIV: done = computed(spy, s, rb, rc, quotient); break;
    case LOP_MOD: done = computed(spy, s, rb, rc, modulo); break;
    case LOP_IDIV: done = computed(spy, s, rb, rc, whole); break;
    case LOP_ADDK: done = computed(spy, s, rb, k + LUAU_INSN_C(insn), plus); break;
    case LOP_SUBK: done = computed(spy, s, rb, k + LUAU_INSN_C(insn), minus); break;
    case LOP_MULK: done = computed(spy, s, rb, k + LUAU_INSN_C(insn), product); break;
    case LOP_DIVK: done = computed(spy, s, rb, k + LUAU_INSN_C(insn), quotient); break;
    case LOP_MODK: done = computed(spy, s, rb, k + LUAU_INSN_C(insn), modulo); break;
    case LOP_IDIVK: done = computed(spy, s, rb, k + LUAU_INSN_C(insn), whole); break;
    case LOP_SUBRK: done = computed(spy, s, k + LUAU_INSN_B(insn), rc, minus); break;
    case LOP_DIVRK: done = computed(spy, s, k + LUAU_INSN_B(insn), rc, quotient); break;
    case LOP_POW: done = power(spy, s, pc, rb, rc); break;
    case LOP_POWK: done = power(spy, s, pc, rb, k + LUAU_INSN_C(insn)); break;
    case LOP_MINUS: done = negate(spy, s, rb); break;
    case LOP_LENGTH: done = length(spy, s, pc, rb); break;
    case LOP_CONCAT: done = join(L, spy, s, pc); break;
    case LOP_JUMPIFEQ:
    case LOP_JUMPIFNOTEQ: done = compare<Order::Equal>(spy, L, s, ra, base + (pc[1] & 0xFF), true); break;
    case LOP_JUMPIFLE:
    case LOP_JUMPIFNOTLE: done = compare<Order::LessEqual>(spy, L, s, ra, base + (pc[1] & 0xFF), true); break;
    case LOP_JUMPIFLT:
    case LOP_JUMPIFNOTLT: done = compare<Order::Less>(spy, L, s, ra, base + (pc[1] & 0xFF), true); break;
    case LOP_JUMPXEQKN:
    case LOP_JUMPXEQKS: done = compare<Order::Equal>(spy, L, s, ra, k + (pc[1] & 0xFFFFFF), false); break;
    case LOP_JUMPXEQKNIL: done = compare<Order::Equal>(spy, L, s, ra, &kNil, false); break;
    case LOP_JUMPXEQKB: done = compare<Order::Equal>(spy, L, s, ra, &kBooleans[pc[1] & 1], false); break;
    case LOP_FASTCALL:
    case LOP_FASTCALL1:
    case LOP_FASTCALL2:
    case LOP_FASTCALL2K:
    case LOP_FASTCALL3: done = fastCall(L, spy, s, pc); break;
    case LOP_GETTABLE:
    case LOP_GETTABLEKS:
    case LOP_GETUDATAKS: done = !ttisuserdata(rb) && !ttisvector(rb); break;
    case LOP_GETIMPORT: done = clvalue(L->ci->func)->env->safeenv && !ttisnil(k + LUAU_INSN_D(insn)); break;
    default: break;
    }
    if (!done)
        slowly(spy, L, s, pc);
}

// leakd.fr
void scan(const Proto* p, Shape& f) {
    std::array<int, 256> compared{};
    int constant[2] = {-1, -1};
    for (int i = 0; i < p->sizecode;) {
        const Instruction insn = p->code[i];
        const int op = LUAU_INSN_OP(insn);
        int loaded = -1;
        switch (op) {
        case LOP_LOADN: loaded = LUAU_INSN_A(insn); break;
        case LOP_LOADK:
            if (int k = LUAU_INSN_D(insn); k >= 0 && k < p->sizek && ttisnumber(&p->k[k]))
                loaded = LUAU_INSN_A(insn);
            break;
        case LOP_JUMPXEQKN: ++compared[LUAU_INSN_A(insn)]; break;
        case LOP_JUMPIFEQ: case LOP_JUMPIFNOTEQ: case LOP_JUMPIFLT: case LOP_JUMPIFNOTLT: case LOP_JUMPIFLE: case LOP_JUMPIFNOTLE: {
            if (i + 1 >= p->sizecode)
                break;
            int a = LUAU_INSN_A(insn), b = int(p->code[i + 1] & 0xFF);
            auto isConstant = [&](int r) { return r == constant[0] || r == constant[1]; };
            if (isConstant(b) && !isConstant(a))
                ++compared[a];
            else if (isConstant(a) && !isConstant(b))
                ++compared[b];
            break;
        }
        default: break;
        }
        constant[1] = constant[0];
        constant[0] = loaded;
        i += Luau::getOpLength(LuauOpcode(op));
    }
    for (int r = 0; r < 256; ++r)
        f.dispatch[r] = compared[r] >= kDispatchPlaces;
}

struct Watched : luau_Watched {
    std::shared_ptr<Shape> shape;
};
Watched* watchedOf(const Proto* p) { return static_cast<Watched*>(static_cast<luau_Watched*>(p->execdata)); }

int lengthAt(const Proto* p, int at) { return Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(p->code[at]))); }

bool onDispatch(const Proto* p, const Shape& f, int at) {
    const Form form = operations()[LUAU_INSN_OP(p->code[at])].form;
    return (form == Form::Compare || form == Form::CompareK) &&
           (f.dispatch[LUAU_INSN_A(p->code[at])] || (form == Form::Compare && at + 1 < p->sizecode && f.dispatch[p->code[at + 1] & 0xFF]));
}

// by Prostone
void leaveOutDispatch(const Proto* p, Shape& f) {
    for (int i = 0; i < p->sizecode; i += lengthAt(p, i))
        if (f.words[size_t(i)] & LUAU_WATCH_OWNER && onDispatch(p, f, i))
            f.words[size_t(i)] = kDispatched;
}

uint32_t wordOf(const Spy& spy, const Proto* p, const Shape& f, int at) {
    const Instruction insn = p->code[at];
    const Operation& op = operations()[LUAU_INSN_OP(insn)];
    if (op.form == Form::None)
        return 0;
    if (op.form == Form::Fast) {
        const Library& library = fastFunctions()[LUAU_INSN_A(insn)];
        return library.name && wanted(spy, library.category) && at + 1 + LUAU_INSN_C(insn) < p->sizecode ? LUAU_WATCH_OWNER : 0;
    }
    if (op.form != Form::Call && !wanted(spy, op.category))
        return 0;
    if (!spy.everything && (LUAU_INSN_OP(insn) == LOP_JUMPXEQKNIL || LUAU_INSN_OP(insn) == LOP_JUMPXEQKB) && !onDispatch(p, f, at))
        return kCompared;
    return LUAU_WATCH_OWNER;
}

ptrdiff_t enter(luau_Watch* watch, lua_State*, Proto* p) {
    Spy& spy = *static_cast<Spy*>(watch);
    const auto wordsFrom = [&](const uint32_t* words) { return reinterpret_cast<const char*>(words) - reinterpret_cast<const char*>(p->code); };
    if (p->lazychunk)
        return wordsFrom(spy.nothing.get());
    try {
        auto it = spy.functions.find(p->userdata ? static_cast<const Proto*>(p->userdata) : p);
        std::shared_ptr<Shape> shape = it != spy.functions.end() && it->second.size == p->sizecode ? it->second.shape : nullptr;
        if (shape && !shape->words.empty() && shape->words.size() != size_t(p->sizecode))
            shape = nullptr;
        if (!shape && size_t(p->sizecode) > kNothing) {
            shape = std::make_shared<Shape>();
            shape->words.resize(size_t(p->sizecode));
        }
        if (shape && shape->words.empty()) {
            scan(p, *shape);
            std::vector<uint32_t> words(size_t(p->sizecode), 0);
            for (int i = 0; i < p->sizecode; i += lengthAt(p, i))
                words[size_t(i)] = wordOf(spy, p, *shape, i);
            shape->words = std::move(words);
        }
        auto made = std::make_unique<Watched>();
        made->words = wordsFrom(shape ? shape->words.data() : spy.nothing.get());
        made->shape = std::move(shape);
        const ptrdiff_t words = made->words;
        p->execdata = static_cast<luau_Watched*>(made.release());
        return words;
    } catch (const std::bad_alloc&) {
        spy.off = true;
        if (size_t(p->sizecode) > kNothing)
            throw;
        return wordsFrom(spy.nothing.get());
    }
}

// made by Prostone - leakd.fr
void forgetWatched(lua_State*, Proto* p) {
    delete watchedOf(p);
    p->execdata = nullptr;
}

uint32_t meet(Spy& spy, const Proto* p, const Instruction* pc) {
    Shape& f = *watchedOf(p)->shape;
    const int at = int(pc - p->code);
    const uint32_t index = spy.stepCount;
    if (index / Spy::kStepsAtOnce >= spy.steps.size())
        spy.steps.push_back(std::make_unique<Step[]>(Spy::kStepsAtOnce));
    ++spy.stepCount;
    Step& s = spy.steps[index / Spy::kStepsAtOnce][index % Spy::kStepsAtOnce];
    s.shape = &f;
    s.dispatch = !spy.everything && onDispatch(p, f, at);
    f.words[size_t(at)] = LUAU_WATCH_OWNER | index;
    return index;
}

void look(luau_Watch* watch, lua_State* L, const Instruction* pc, uint32_t word) {
    Spy& spy = *static_cast<Spy*>(watch);
    try {
        if (word & LUAU_WATCH_DUE) {
            if (LUAU_INSN_OP(*pc) == LOP_PREPVARARGS)
                return;
            arrive(spy, L, pc);
            if (!(word & LUAU_WATCH_OWNER)) {
                spy.counts[(word & ~LUAU_WATCH_DUE) >> 28] += spy.one;
                return;
            }
        }
        ++spy.looks;
        if (!spy.one)
            return;
        uint32_t index = word & LUAU_WATCH_REST;
        if (!index)
            index = meet(spy, L->ci->p, pc);
        Step& s = spy.steps[index / Spy::kStepsAtOnce][index % Spy::kStepsAtOnce];
        operation(spy, L, s, pc);
    } catch (const std::bad_alloc&) {
        spy.off = true;
        spy.one = 0;
    }
}

// LeakD Env Logger
void forget(lua_State* L, const std::string& source) {
    Spy& spy = spyOf(envOf(L));
    if (lua_isLfunction(L, -1)) {
        std::vector<const Proto*> all{clvalue(L->top - 1)->l.p};
        while (!all.empty()) {
            const Proto* p = all.back();
            all.pop_back();
            spy.functions.erase(p);
            all.insert(all.end(), p->p, p->p + p->sizep);
        }
    }
    if (spy.chunkLoaded)
        spy.chunkLoaded(L, source);
}

void collectLibraries(Env& env, Spy& spy) {
    lua_State* L = env.L;
    static constexpr std::pair<const char*, Category> libraries[] = {{"math", kMath}, {"bit32", kBit}, {"string", kString}, {"table", kTable},
        {"buffer", kBuffer}, {"vector", kVector}};
    auto name = [&](const std::string& prefix, Category category) {
        if (lua_type(L, -2) != LUA_TSTRING || !lua_iscfunction(L, -1))
            return;
        const TString* own = clvalue(L->top - 1)->c.debugname;
        if (!spy.libraries.contains(lua_topointer(L, -1)) || (prefix.empty() && own && std::strcmp(getstr(own), lua_tostring(L, -2)) == 0))
            spy.libraries[lua_topointer(L, -1)] = {spy.names.insert(prefix + lua_tostring(L, -2)).first->c_str(), category};
    };
    for (int globals : {env.renvRef, env.baseRef, env.genvRef}) {
        if (!globals)
            continue;
        lua_getref(L, globals);
        for (auto [library, category] : libraries) {
            lua_rawgetfield(L, -1, library);
            if (lua_istable(L, -1))
                for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; lua_pop(L, 2))
                    name(std::string(library) + ".", category);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    if (!wanted(spy, kBuiltin))
        return;
    for (int globals : {env.renvRef, env.baseRef, env.genvRef}) {
        if (!globals)
            continue;
        lua_getref(L, globals);
        for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; lua_pop(L, 2)) {
            name("", kBuiltin);
            if (lua_type(L, -2) != LUA_TSTRING || !lua_istable(L, -1))
                continue;
            const std::string library = std::string(lua_tostring(L, -2)) + ".";
            for (int inner = 0; (inner = lua_rawiter(L, -1, inner)) >= 0; lua_pop(L, 2))
                name(library, kBuiltin);
        }
        lua_pop(L, 1);
    }
}

// by LeakD
unsigned selection(const std::string& list, bool& everything) {
    unsigned out = 0;
    for (size_t at = 0; at <= list.size();) {
        size_t end = std::min(list.find(',', at), list.size());
        std::string_view word = std::string_view(list).substr(at, end - at);
        at = end + 1;
        if (word == "all")
            out |= kAll, everything = true;
        else if (word == "default")
            out |= kDefault;
        for (int c = 0; c < kCategories; ++c)
            if (word == kCategoryNames[c])
                out |= 1u << c;
    }
    return out;
}

}

void start(Env& env) {
    auto spy = std::make_shared<Spy>(env);
    spy->categories = selection(env.config.hookOps, spy->everything);
    spy->maxEvents = std::min(env.config.maxEvents / 4, (env.config.maxLogMB << 20) / 1000);
    spy->maxWatched = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(env.config.timeoutSeconds * kMaxStretch));
    collectLibraries(env, *spy);
    spy->nothing.reset(static_cast<uint32_t*>(std::calloc(kNothing, sizeof(uint32_t))));
    if (!spy->nothing)
        throw std::bad_alloc();
    spy->chunkLoaded = env.chunkLoaded;
    spy->look = look;
    spy->enter = enter;
    env.operations = spy;
    env.chunkLoaded = forget;
    env.L->global->ecb.context = static_cast<luau_Watch*>(spy.get());
    env.L->global->ecb.destroy = forgetWatched;
    lua_callbacks(env.L)->debugstep = luau_watchstep;
    lua_singlestep(env.L, 1);
}

void account(Env& env) {
    Spy& spy = spyOf(env);
    const auto added = std::chrono::duration_cast<Clock::duration>(std::chrono::nanoseconds(int64_t(spy.looks - spy.accounted) * kLook));
    spy.accounted = spy.looks;
    if (spy.watched >= spy.maxWatched)
        return;
    spy.watched += added;
    env.deadline += added;
    env.watchedNs.store(std::chrono::duration_cast<std::chrono::nanoseconds>(spy.watched).count(), std::memory_order_relaxed);
}

// Discord: prostone_hel - leakd.fr
void loaded(Env& env, lua_State* holder) {
    Spy& spy = spyOf(env);
    if (!lua_isLfunction(holder, -1))
        return;
    Proto* main = clvalue(holder->top - 1)->l.p;
    const bool oneLine = main->lineinfo && luaG_getline(main, main->sizecode - 1) <= 1;
    std::vector<const Proto*> all{main};
    while (!all.empty()) {
        const Proto* p = all.back();
        all.pop_back();
        all.insert(all.end(), p->p, p->p + p->sizep);
        uint64_t hash = 0xCBF29CE484222325ull ^ uint64_t(p->linedefined) << 32 ^ uint64_t(p->sizecode);
        for (int i = 0; i < p->sizecode; ++i) {
            hash = (hash ^ p->code[i]) * 0x9E3779B97F4A7C15ull;
            hash ^= hash >> 32;
        }
        auto known = spy.shapes.find(hash);
        if (known == spy.shapes.end()) {
            if (spy.code + size_t(p->sizecode) > kMaxCode)
                continue;
            spy.code += size_t(p->sizecode);
            known = spy.shapes.emplace(hash, std::make_shared<Shape>()).first;
            known->second->oneLine = oneLine;
        }
        spy.functions[p] = {p->sizecode, known->second};
    }
}

void raised(Env& env, lua_State* L) {
    Spy& spy = spyOf(env);
    spy.counted.fold = nullptr;
    if (auto it = spy.threads.find(L); it != spy.threads.end())
        drop(env.L, spy, it->second, "raised an error");
}

void closed(Env& env, lua_State* L) {
    Spy& spy = spyOf(env);
    if (spy.lastThread == L)
        spy.lastThread = nullptr, spy.thread = nullptr;
    spy.threads.erase(L);
}

void finish(Env& env) {
    Spy& spy = spyOf(env);
    lua_State* L = env.L;
    lua_singlestep(L, 0);
    lua_callbacks(L)->debugstep = nullptr;
    spy.counted.fold = nullptr;
    std::vector<Thread*> unfinished;
    for (auto& [thread, t] : spy.threads)
        if (t.used)
            unfinished.push_back(&t);
    std::sort(unfinished.begin(), unfinished.end(), [](const Thread* a, const Thread* b) { return a->met < b->met; });
    for (Thread* t : unfinished)
        drop(L, spy, *t, "did not finish");
    spy.dispatched += spy.counts[kDispatched >> 28];
    spy.total += spy.counts[kCompared >> 28] + spy.counts[kDispatched >> 28];
    summary(L, spy);
}

// by LeakD - leakd.fr
}
