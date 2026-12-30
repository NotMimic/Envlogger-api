// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/suppose_code.h"

#include "api/api_db.h"
#include "engine/imports.h"

#include "Luau/Bytecode.h"
#include "Luau/BytecodeUtils.h"

#include "lua.h"
#include "lapi.h"
#include "lobject.h"
#include "ldebug.h"
#include "lstate.h"
#include "ltm.h"

#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string_view>

namespace rbx::suppose::code {
namespace {

constexpr int kAhead = 600;
constexpr int kMaxFrames = 200;

using Registers = std::bitset<256>;

LuauOpcode opAt(const Proto* p, int pc) { return LuauOpcode(LUAU_INSN_OP(p->code[pc])); }
int lengthAt(const Proto* p, int pc) { return Luau::getOpLength(opAt(p, pc)); }

int startOf(const Proto* p, int word) {
    int at = word;
    while (at > 0 && lengthAt(p, at - 1) == 2)
        --at;
    while (at < word && at + lengthAt(p, at) <= word)
        at += lengthAt(p, at);
    return at;
}

std::string textOf(const TValue* value) { return ttisstring(value) ? std::string(svalue(value), tsvalue(value)->len) : std::string(); }

// by LeakD - leakd.fr
std::string constantText(const Proto* p, uint32_t k) { return k < uint32_t(p->sizek) ? textOf(&p->k[k]) : std::string(); }

std::string keyAt(const Proto* p, int pc) {
    const uint32_t aux = p->code[pc + 1];
    const LuauOpcode op = opAt(p, pc);
    const bool cached = op == LOP_GETUDATAKS || op == LOP_SETUDATAKS || op == LOP_NAMECALLUDATA;
    return constantText(p, cached ? aux & 0xffff : aux);
}

std::string importAt(const Proto* p, int pc) {
    std::string out;
    for (int i = 0; i < imports::countAt(p, pc); ++i)
        out += (i ? "." : "") + textOf(imports::nameAt(p, pc, i));
    return out;
}

bool isGet(LuauOpcode op) { return op == LOP_GETTABLEKS || op == LOP_GETUDATAKS; }
bool isNamecall(LuauOpcode op) { return op == LOP_NAMECALL || op == LOP_NAMECALLUDATA; }
bool isCall(LuauOpcode op) { return op == LOP_CALL || op == LOP_CALLFB; }

int written(const Proto* p, int pc) {
    const uint32_t insn = p->code[pc];
    switch (opAt(p, pc)) {
    case LOP_LOADNIL: case LOP_LOADB: case LOP_LOADN: case LOP_LOADK: case LOP_LOADKX: case LOP_MOVE: case LOP_GETGLOBAL:
    case LOP_GETUPVAL: case LOP_GETIMPORT: case LOP_GETTABLE: case LOP_GETTABLEKS: case LOP_GETUDATAKS: case LOP_GETTABLEN:
    case LOP_NEWCLOSURE: case LOP_DUPCLOSURE: case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW:
    case LOP_IDIV: case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: case LOP_MODK: case LOP_POWK: case LOP_IDIVK:
    case LOP_SUBRK: case LOP_DIVRK: case LOP_AND: case LOP_OR: case LOP_ANDK: case LOP_ORK: case LOP_CONCAT: case LOP_NOT:
    case LOP_MINUS: case LOP_LENGTH: case LOP_NEWTABLE: case LOP_DUPTABLE: return int(LUAU_INSN_A(insn));
    default: return -1;
    }
}

const CallInfo* luaFrame(lua_State* L, int* between = nullptr) {
    int skipped = 0;
    for (const CallInfo* ci = L->ci; ci > L->base_ci && skipped < kMaxFrames; --ci, ++skipped)
        if (isLua(ci)) {
            if (between)
                *between = skipped;
            return ci;
        }
    return nullptr;
}

int currentPc(const CallInfo* ci) {
    const Proto* p = ci_func(ci)->l.p;
    if (!ci->savedpc || ci->savedpc <= p->code)
        return 0;
    return startOf(p, std::min(int(ci->savedpc - p->code) - 1, p->sizecode - 1));
}

// leakd.fr
const char* cName(const CallInfo* ci) {
    const Closure* f = ci_func(ci);
    return f->isC && f->c.debugname ? getstr(f->c.debugname) : "";
}

bool isProtected(const char* name) { return !std::strcmp(name, "pcall") || !std::strcmp(name, "xpcall") || !std::strcmp(name, "ypcall"); }

bool in(std::string_view word, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), word) != list.end(); }

std::string_view lastPart(std::string_view name) { return name.substr(name.rfind('.') + 1); }

Use::What argumentUse(std::string_view name, bool method, int n) {
    const std::string_view last = lastPart(name);
    if (method) {
        if (in(last, {"Kick", "JSONDecode", "IsA", "FindFirstChild", "WaitForChild", "GetAttribute"}))
            return Use::What::String;
        return in(last, {"EquipTool"}) ? Use::What::Instance : Use::What::Unknown;
    }
    if (in(last, {"hookfunction", "hookfunc", "replaceclosure", "newcclosure", "newlclosure", "clonefunction", "islclosure", "iscclosure",
               "isexecutorclosure", "getupvalues", "getupvalue", "setupvalue", "getconstants", "getconstant", "setconstant", "getprotos",
               "getproto", "getinfo", "info", "restorefunction", "restorefunc", "getfunctionhash", "defer", "wrap", "xpcall", "pcall"}) ||
        name == "task.spawn" || name == "spawn" || name == "coroutine.create" || name == "delay" || name == "task.delay")
        return n == ((name == "delay" || name == "task.delay") ? 2 : 1) ? Use::What::Function
                                                                       : last == "delay" ? Use::What::Number : Use::What::Unknown;
    if (name.starts_with("math.") || name.starts_with("bit32.") || in(name, {"wait", "task.wait", "Color3.fromRGB", "Color3.new", "Color3.fromHSV",
            "Vector3.new", "Vector2.new", "UDim.new", "UDim2.new", "UDim2.fromScale", "UDim2.fromOffset", "CFrame.Angles", "tonumber", "string.rep",
            "string.char", "setfpscap"}))
        return name == "string.rep" && n == 1 ? Use::What::String : Use::What::Number;
    if (in(name, {"pairs", "ipairs", "next", "unpack", "setmetatable", "rawget", "rawset", "rawlen"}) || name.starts_with("table."))
        return n == 1 ? Use::What::Table : Use::What::Unknown;
    if (name.starts_with("string.") || in(name, {"loadstring", "Instance.new", "setclipboard", "writefile"}))
        return n == 1 ? Use::What::String : Use::What::Unknown;
    if (in(name, {"require", "fireproximityprompt", "fireclickdetector", "firetouchinterest", "getsenv", "decompile", "getconnections"}))
        return name != "getconnections" && (n == 1 || (n == 2 && name == "firetouchinterest")) ? Use::What::Instance : Use::What::Unknown;
    return Use::What::Unknown;
}

std::string argumentClass(std::string_view function) {
    if (function == "require")
        return "ModuleScript";
    if (function == "EquipTool")
        return "Tool";
    if (function == "fireproximityprompt")
        return "ProximityPrompt";
    if (function == "fireclickdetector")
        return "ClickDetector";
    if (function == "firetouchinterest")
        return "BasePart";
    return function == "getsenv" || function == "decompile" ? "LocalScript" : "";
}

// by Prostone
Use::What fastUse(int id) {
    if ((id >= LBF_MATH_ABS && id <= LBF_BIT32_RSHIFT) || id == LBF_MATH_CLAMP || id == LBF_MATH_SIGN || id == LBF_MATH_ROUND || id == LBF_VECTOR ||
        id == LBF_MATH_LERP || id == LBF_TONUMBER || id == LBF_BIT32_COUNTLZ || id == LBF_BIT32_COUNTRZ)
        return Use::What::Number;
    if (id == LBF_STRING_BYTE || id == LBF_STRING_LEN || id == LBF_STRING_SUB)
        return Use::What::String;
    if (id == LBF_RAWGET || id == LBF_RAWSET || id == LBF_RAWLEN || id == LBF_TABLE_INSERT || id == LBF_TABLE_UNPACK || id == LBF_SETMETATABLE)
        return Use::What::Table;
    return Use::What::Unknown;
}

Use::What ofType(std::string_view type) {
    return type == "number"     ? Use::What::Number
           : type == "string"   ? Use::What::String
           : type == "boolean"  ? Use::What::Boolean
           : type == "function" ? Use::What::Function
           : type == "table"    ? Use::What::Table
           : type == "Instance" ? Use::What::Instance
                                : Use::What::Unknown;
}

using Names = std::map<int, std::pair<std::string, bool>>;

Names loadedBefore(const Proto* p, int pc) {
    Names names;
    for (int at = startOf(p, std::max(0, pc - 160)); at < pc; at += lengthAt(p, at)) {
        const uint32_t insn = p->code[at];
        const LuauOpcode op = opAt(p, at);
        const int a = int(LUAU_INSN_A(insn)), b = int(LUAU_INSN_B(insn));
        if (op == LOP_GETIMPORT)
            names[a] = {importAt(p, at), false};
        else if (op == LOP_GETGLOBAL)
            names[a] = {constantText(p, p->code[at + 1]), false};
        else if (isNamecall(op))
            names[a] = {keyAt(p, at), true};
        else if (isGet(op) && names.count(b))
            names[a] = {names[b].first + "." + keyAt(p, at), false};
        else if (op == LOP_MOVE && names.count(b))
            names[a] = names[b];
        else if (isCall(op))
            names.erase(names.lower_bound(a), names.end());
        else if (const int target = written(p, at); target >= 0)
            names.erase(target);
    }
    return names;
}

// made by Prostone - leakd.fr
bool isSum(LuauOpcode op) { return op == LOP_ADD || op == LOP_SUB; }

Use follow(const Proto* p, int pc, int reg, Names names = {}) {
    Use found;
    Registers held;
    held.set(size_t(reg));
    Registers rewritten;
    int typeName = -1;
    auto done = [&](Use::What what, std::string name = {}) {
        found.what = what;
        found.name = std::move(name);
        return found;
    };
    for (int steps = 0; pc < p->sizecode && steps < kAhead && held.any(); pc += lengthAt(p, pc), ++steps) {
        const uint32_t insn = p->code[pc];
        const LuauOpcode op = opAt(p, pc);
        const int a = int(LUAU_INSN_A(insn)), b = int(LUAU_INSN_B(insn)), c = int(LUAU_INSN_C(insn));
        const uint32_t aux = lengthAt(p, pc) == 2 && pc + 1 < p->sizecode ? p->code[pc + 1] : 0;
        switch (op) {
        case LOP_GETTABLEKS: case LOP_GETUDATAKS:
            if (held[b])
                return done(Use::What::Indexed, keyAt(p, pc));
            break;
        case LOP_GETTABLE: case LOP_GETTABLEN:
            if (held[b])
                return done(Use::What::Indexed);
            break;
        case LOP_NAMECALL: case LOP_NAMECALLUDATA:
            if (held[b])
                return done(Use::What::Method, keyAt(p, pc));
            for (int r = a; r <= a + 1 && r < 256; ++r) {
                held.reset(size_t(r));
                rewritten.set(size_t(r));
            }
            names[a] = {keyAt(p, pc), true};
            continue;
        case LOP_CALL: case LOP_CALLFB: {
            if (held[a])
                return done(Use::What::Called);
            auto name = names.find(a);
            const bool method = name != names.end() && name->second.second;
            const int first = a + (method ? 2 : 1), last = b ? a + b - 1 : std::min(255, a + 8);
            for (int r = first; r <= last && r < 256; ++r)
                if (held[size_t(r)] && name != names.end()) {
                    const std::string_view called = lastPart(name->second.first);
                    if (!method && (called == "type" || called == "typeof"))
                        typeName = a;
                    else if (Use::What what = argumentUse(name->second.first, method, r - first + 1); what != Use::What::Unknown)
                        return done(what, what == Use::What::Instance ? argumentClass(called) : std::string(called));
                }
            for (int r = a; r < 256; ++r) {
                held.reset(size_t(r));
                rewritten.set(size_t(r));
            }
            names.erase(names.lower_bound(a), names.end());
            continue;
        }
        case LOP_SETTABLEKS: case LOP_SETUDATAKS:
            if (held[b])
                return done(Use::What::Indexed, keyAt(p, pc));
            if (held[a])
                return done(Use::What::Kept, keyAt(p, pc));
            break;
        case LOP_SETTABLE: case LOP_SETTABLEN:
            if (held[b])
                return done(Use::What::Table);
            break;
        case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW: case LOP_IDIV:
            if (held[b] || held[c]) {
                const int other = held[b] ? c : b;
                if (!held[size_t(other)] && !rewritten[size_t(other)]) {
                    found.other = other;
                    found.sum = isSum(op);
                }
                return done(Use::What::Number);
            }
            break;
        case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: case LOP_MODK: case LOP_POWK: case LOP_IDIVK: case LOP_MINUS:
            if (held[b])
                return done(Use::What::Number);
            break;
        case LOP_SUBRK: case LOP_DIVRK:
            if (held[c])
                return done(Use::What::Number);
            break;
        case LOP_LENGTH:
            if (held[b])
                return done(Use::What::Table);
            break;
        case LOP_CONCAT:
            for (int r = b; r <= c; ++r)
                if (held[size_t(r)])
                    return done(Use::What::String);
            break;
        case LOP_NOT:
            found.tested = found.tested || held[b];
            break;
        case LOP_JUMPIF: case LOP_JUMPIFNOT: case LOP_JUMPXEQKNIL:
            found.tested = found.tested || held[a];
            break;
        case LOP_JUMPXEQKB:
            if (held[a])
                return done(Use::What::Boolean);
            break;
        case LOP_JUMPXEQKN:
            if (held[a])
                return done(Use::What::Number);
            break;
        case LOP_JUMPXEQKS: {
            const std::string text = constantText(p, LUAU_INSN_AUX_KV(aux));
            if (held[a]) {
                found.constant = text;
                return done(Use::What::String);
            }
            if (a == typeName && ofType(text) != Use::What::Unknown)
                return done(ofType(text));
            break;
        }
        case LOP_JUMPIFLE: case LOP_JUMPIFLT: case LOP_JUMPIFNOTLE: case LOP_JUMPIFNOTLT:
            if (held[a] || held[aux & 0xff])
                return done(Use::What::Number);
            break;
        case LOP_ANDK: case LOP_ORK:
            if (held[b]) {
                found.tested = true;
                if (op == LOP_ORK && c < p->sizek) {
                    if (ttisnumber(&p->k[c]))
                        return done(Use::What::Number);
                    if (ttisstring(&p->k[c]))
                        return done(Use::What::String);
                }
                held.set(size_t(a));
                continue;
            }
            break;
        case LOP_AND: case LOP_OR:
            if (held[b] || held[c]) {
                found.tested = found.tested || held[b];
                held.set(size_t(a));
                continue;
            }
            break;
        case LOP_MOVE:
            if (held[b]) {
                held.set(size_t(a));
                continue;
            }
            if (auto from = names.find(b); from != names.end())
                names[a] = from->second;
            break;
        case LOP_FORNPREP:
            if (held[a] || held[size_t(a + 1)] || held[size_t(a + 2)])
                return done(Use::What::Number);
            break;
        case LOP_FORGPREP: case LOP_FORGPREP_NEXT: case LOP_FORGPREP_INEXT:
            if (held[a] || held[size_t(a + 1)])
                return done(Use::What::Table, "for");
            break;
        case LOP_FASTCALL1: case LOP_FASTCALL2: case LOP_FASTCALL2K: case LOP_FASTCALL3: {
            const bool more = op != LOP_FASTCALL1 && op != LOP_FASTCALL2K;
            if (held[b] || (more && fastUse(a) == Use::What::Number && (held[aux & 0xff] || (op == LOP_FASTCALL3 && held[(aux >> 8) & 0xff]))))
                if (Use::What what = fastUse(a); what != Use::What::Unknown)
                    return done(what);
            continue;
        }
        case LOP_GETIMPORT: names[a] = {importAt(p, pc), false}; break;
        case LOP_GETGLOBAL: names[a] = {constantText(p, aux), false}; break;
        case LOP_RETURN:
            if (held[a] && b != 1)
                return done(Use::What::Unknown, "return");
            continue;
        default: break;
        }
        if (const int target = written(p, pc); target >= 0) {
            held.reset(size_t(target));
            rewritten.set(size_t(target));
            if (op != LOP_GETIMPORT && op != LOP_GETGLOBAL && op != LOP_MOVE)
                names.erase(target);
            if (isGet(op) && names.count(b))
                names[target] = {names[b].first + "." + keyAt(p, pc), false};
        }
    }
    if (found.tested)
        found.what = Use::What::Tested;
    return found;
}

// LeakD Env Logger
int importStep(lua_State* L, const Proto* p, int pc, const CallInfo* frame, const CallInfo* called) {
    if (called->top - called->base < 2)
        return -1;
    const TValue *object = called->base, *key = called->base + 1;
    LuaTable* env = ci_func(frame)->env;
    const int count = imports::countAt(p, pc);
    auto is = [&](int i) { return i < count && luaO_rawequalObj(key, imports::nameAt(p, pc, i)); };
    if (ttistable(object) && hvalue(object) == env)
        return is(0) ? 0 : -1;
    if (is(1) && is(2))
        return luaO_rawequalObj(object, imports::look(L, env, imports::nameAt(p, pc, 0))) ? 1 : 2;
    return is(1) ? 1 : is(2) ? 2 : -1;
}

int resultRegister(const Proto* p, int pc, int between, const CallInfo* frame) {
    const uint32_t insn = p->code[pc];
    const LuauOpcode op = opAt(p, pc);
    int shift = 0;
    for (int i = 1; i < between; ++i) {
        if (!isProtected(cName(frame + i)))
            return -1;
        ++shift;
    }
    if (isCall(op)) {
        const int wanted = int(LUAU_INSN_C(insn)) - 1;
        return wanted >= 0 && wanted <= shift ? -2 : int(LUAU_INSN_A(insn)) + shift;
    }
    return isGet(op) || op == LOP_GETTABLE || op == LOP_GETTABLEN || op == LOP_GETIMPORT ? int(LUAU_INSN_A(insn)) : -1;
}

struct Origin {
    const Proto* proto = nullptr;
    int pc = -1;
    std::string method;
};

std::optional<Origin> originOf(lua_State* L, const CallInfo* ci, int pc, int reg, int depth = 0) {
    if (depth > 12 || !isLua(ci))
        return std::nullopt;
    const Proto* p = ci_func(ci)->l.p;
    int writer = -1, loop = -1, caller = -1;
    std::map<int, std::pair<int, std::string>> loaded;
    std::string method;
    for (int at = 0; at < pc && at < p->sizecode; at += lengthAt(p, at)) {
        const uint32_t insn = p->code[at];
        const LuauOpcode op = opAt(p, at);
        const int a = int(LUAU_INSN_A(insn));
        if (op == LOP_FORGPREP || op == LOP_FORGPREP_NEXT || op == LOP_FORGPREP_INEXT) {
            if (reg >= a + 3 && reg <= a + 4) {
                loop = at;
                writer = -1;
            }
        } else if (isNamecall(op)) {
            loaded[a] = {at, keyAt(p, at)};
        } else if (op == LOP_GETIMPORT) {
            loaded[a] = {at, importAt(p, at)};
        } else if (isCall(op)) {
            const int results = int(LUAU_INSN_C(insn)) - 1;
            if (reg >= a && (results < 0 || reg < a + std::max(results, 1))) {
                writer = at;
                caller = a;
                auto name = loaded.find(a);
                method = name != loaded.end() ? name->second.second : std::string();
            }
        }
        if (const int target = written(p, at); target == reg && !(op == LOP_LOADNIL && writer >= 0)) {
            writer = at;
            loop = -1;
        }
    }
    if (loop >= 0)
        return originOf(L, ci, loop, int(LUAU_INSN_A(p->code[loop])), depth + 1);
    if (writer < 0) {
        if (reg >= p->numparams || ci - 1 <= L->base_ci || !isLua(ci - 1))
            return std::nullopt;
        const int up = currentPc(ci - 1);
        const Proto* above = ci_func(ci - 1)->l.p;
        return isCall(opAt(above, up)) ? originOf(L, ci - 1, up, int(LUAU_INSN_A(above->code[up])) + 1 + reg, depth + 1) : std::nullopt;
    }
    const uint32_t insn = p->code[writer];
    switch (opAt(p, writer)) {
    case LOP_MOVE: case LOP_MULK: case LOP_DIVK: case LOP_MINUS:
        return originOf(L, ci, writer, int(LUAU_INSN_B(insn)), depth + 1);
    case LOP_AND: return originOf(L, ci, writer, int(LUAU_INSN_C(insn)), depth + 1);
    case LOP_OR: return originOf(L, ci, writer, int(LUAU_INSN_C(insn)), depth + 1);
    case LOP_GETTABLEKS: case LOP_GETUDATAKS: return Origin{p, writer, {}};
    case LOP_GETIMPORT: return imports::countAt(p, writer) > 1 ? std::optional(Origin{p, writer, {}}) : std::nullopt;
    case LOP_GETTABLEN: case LOP_GETTABLE:
        return originOf(L, ci, writer, int(LUAU_INSN_B(insn)), depth + 1);
    case LOP_CALL: case LOP_CALLFB:
        if (method == "pairs" || method == "ipairs" || method == "next" || method == "pcall")
            return originOf(L, ci, writer, caller + (method == "pcall" ? 0 : 1), depth + 1);
        return Origin{p, writer, method};
    default: return std::nullopt;
    }
}

// by LeakD
std::string between(const std::string& text, std::string_view open, std::string_view close) {
    size_t from = text.find(open);
    if (from == std::string::npos)
        return {};
    from += open.size();
    const size_t to = text.find(close, from);
    return to == std::string::npos ? std::string() : text.substr(from, to - from);
}

}

Use ofResult(lua_State* L) {
    int skipped = 0;
    const CallInfo* ci = luaFrame(L, &skipped);
    if (!ci)
        return {};
    const Proto* p = ci_func(ci)->l.p;
    int pc = currentPc(ci);
    if (isNamecall(opAt(p, pc)))
        return {Use::What::Called, keyAt(p, pc), {}, false};
    if (opAt(p, pc) == LOP_GETIMPORT) {
        const int step = skipped == 1 ? importStep(L, p, pc, ci, ci + 1) : -1;
        if (step < 0)
            return {};
        if (step + 1 < imports::countAt(p, pc))
            return {Use::What::Indexed, textOf(imports::nameAt(p, pc, step + 1)), {}, false};
    }
    int reg = resultRegister(p, pc, skipped, ci);
    if (reg == -2)
        return {Use::What::Nothing, {}, {}, false};
    if (reg < 0 || reg > 255)
        return {};
    Use use = follow(p, pc + lengthAt(p, pc), reg, loadedBefore(p, pc));
    for (int depth = 0; depth < 4 && use.is(Use::What::Unknown) && use.name == "return" && ci - 1 > L->base_ci && isLua(ci - 1); ++depth) {
        --ci;
        p = ci_func(ci)->l.p;
        pc = currentPc(ci);
        if (!isCall(opAt(p, pc)))
            return {};
        if (LUAU_INSN_C(p->code[pc]) == 1)
            return {Use::What::Nothing, {}, {}, false};
        reg = int(LUAU_INSN_A(p->code[pc]));
        use = follow(p, pc + lengthAt(p, pc), reg, loadedBefore(p, pc));
    }
    if (use.is(Use::What::Unknown))
        use.name.clear();
    if (use.is(Use::What::Number) && use.other >= 0 && ci->base + use.other < L->stack_last)
        use.beside = operandBeside(luaT_objtypename(L, ci->base + use.other), use.sum);
    return use;
}

// Discord: prostone_hel - leakd.fr
std::string operandBeside(const std::string& type, bool sum) {
    if (type == "CFrame")
        return sum ? "Vector3" : "CFrame";
    if (sum && (type == "Vector3" || type == "Vector2" || type == "UDim2" || type == "UDim"))
        return type;
    return "number";
}

int parameterCount(lua_State* L, int function) {
    if (!lua_isLfunction(L, function))
        return 0;
    const TValue* f = luaA_toobject(L, function);
    return clvalue(f)->l.p->numparams;
}

Use ofParameter(lua_State* L, int function, int n) {
    if (n < 1 || n > parameterCount(L, function))
        return {};
    return follow(clvalue(luaA_toobject(L, function))->l.p, 0, n - 1);
}

int resultsWanted(lua_State* L) {
    int skipped = 0;
    const CallInfo* ci = luaFrame(L, &skipped);
    if (!ci || skipped != 1)
        return 1;
    const Proto* p = ci_func(ci)->l.p;
    const int pc = currentPc(ci);
    return isCall(opAt(p, pc)) ? int(LUAU_INSN_C(p->code[pc])) - 1 : 1;
}

bool isMethodCall(lua_State* L) {
    int skipped = 0;
    const CallInfo* ci = luaFrame(L, &skipped);
    return ci && skipped == 1 && isNamecall(opAt(ci_func(ci)->l.p, currentPc(ci)));
}

bool isCalled(lua_State* L) {
    return ofResult(L).is(Use::What::Called);
}

Place caller(lua_State* L) {
    Place out;
    const CallInfo* ci = luaFrame(L);
    if (!ci)
        return out;
    const Proto* p = ci_func(ci)->l.p;
    out.proto = p;
    out.pc = currentPc(ci);
    lua_Debug ar = {};
    if (lua_getinfo(L, int(L->ci - ci), "sl", &ar)) {
        out.line = ar.currentline;
        out.chunk = ar.short_src ? ar.short_src : "";
    }
    return out;
}

// by LeakD - leakd.fr
bool caught(lua_State* L) {
    int frames = 0;
    for (const CallInfo* ci = L->ci; ci > L->base_ci && frames < 10'000; --ci, ++frames)
        if ((ci->flags & LUA_CALLINFO_PCALL) || (ttisfunction(ci->func) && !isLua(ci) && isProtected(cName(ci))))
            return true;
    return false;
}

Scan ofList(lua_State* L) {
    Scan out;
    int skipped = 0;
    const CallInfo* ci = luaFrame(L, &skipped);
    if (!ci || skipped != 1)
        return out;
    const Proto* p = ci_func(ci)->l.p;
    int pc = currentPc(ci);
    if (!isCall(opAt(p, pc)) || LUAU_INSN_C(p->code[pc]) == 1)
        return out;
    Registers list, item, name, cls, info;
    std::map<int, std::string> functions, texts;
    for (const auto& [r, name] : loadedBefore(p, pc))
        if (!name.second && r < int(LUAU_INSN_A(p->code[pc])))
            functions[r] = name.first;
    list.set(LUAU_INSN_A(p->code[pc]));
    int until = p->sizecode;
    auto add = [](std::vector<std::string>& to, const std::string& text) {
        if (!text.empty() && text.size() <= 100 && to.size() < 32 && std::find(to.begin(), to.end(), text) == to.end())
            to.push_back(text);
    };
    for (int steps = 0; (pc += lengthAt(p, pc)) < until && steps < kAhead; ++steps) {
        const uint32_t insn = p->code[pc];
        const LuauOpcode op = opAt(p, pc);
        const int a = int(LUAU_INSN_A(insn)), b = int(LUAU_INSN_B(insn));
        const uint32_t aux = lengthAt(p, pc) == 2 && pc + 1 < p->sizecode ? p->code[pc + 1] : 0;
        if (op == LOP_FORGPREP || op == LOP_FORGPREP_NEXT || op == LOP_FORGPREP_INEXT) {
            if ((list[a] || list[size_t(a + 1)]) && !out.loops) {
                out.loops = true;
                if (a + 4 < 256)
                    item.set(size_t(a + 4));
                until = std::min(p->sizecode, pc + 1 + LUAU_INSN_D(insn));
            }
            continue;
        }
        if (op == LOP_JUMPXEQKS) {
            const std::string text = constantText(p, LUAU_INSN_AUX_KV(aux));
            if (name[a])
                add(out.names, text);
            if (cls[a])
                add(out.classes, text);
            if (info[a])
                add(out.functions, text);
            continue;
        }
        if (isNamecall(op)) {
            const std::string method = keyAt(p, pc);
            functions[a] = (item[b] ? "item:" : name[b] ? "name:" : ":") + method;
            for (Registers* set : {&list, &item, &name, &cls, &info})
                set->reset(size_t(a));
            if (a + 1 < 256 && item[b])
                item.set(size_t(a + 1));
            continue;
        }
        if (isCall(op)) {
            const std::string called = functions.count(a) ? functions[a] : std::string();
            const std::string first = texts.count(a + 1) ? texts[a + 1] : std::string();
            const std::string second = texts.count(a + 2) ? texts[a + 2] : std::string();
            const bool ofItem = a + 1 < 256 && item[size_t(a + 1)], ofList = a + 1 < 256 && list[size_t(a + 1)];
            if (ofItem || (a + 2 < 256 && item[size_t(a + 2)]))
                add(out.classes, argumentClass(called));
            for (int r = a; r < 256; ++r) {
                for (Registers* set : {&list, &item, &name, &cls, &info})
                    set->reset(size_t(r));
                functions.erase(r);
                texts.erase(r);
            }
            if (called == "item:IsA")
                add(out.classes, second);
            else if ((called == "name:find" || called == "name:match") && !second.empty())
                add(out.names, second);
            else if (called == "rawget" && ofItem)
                add(out.keys, second);
            else if ((called == "debug.info" || called == "debug.getinfo" || called == "getinfo") && ofItem)
                info.set(size_t(a));
            else if ((called == "pairs" || called == "ipairs") && ofList)
                list.set(size_t(a));
            else if ((called == "string.find" || called == "string.match") && !second.empty() && first.empty())
                add(out.names, second);
            continue;
        }
        const int target = written(p, pc);
        if (target < 0)
            continue;
        const bool fromList = b < 256 && list[b], fromItem = item[b], fromName = name[b], fromClass = cls[b], fromInfo = info[b];
        for (Registers* set : {&list, &item, &name, &cls, &info})
            set->reset(size_t(target));
        functions.erase(target);
        texts.erase(target);
        if (op == LOP_MOVE) {
            list.set(size_t(target), fromList);
            item.set(size_t(target), fromItem);
            name.set(size_t(target), fromName);
            cls.set(size_t(target), fromClass);
            info.set(size_t(target), fromInfo);
        } else if (op == LOP_LOADK) {
            texts[target] = constantText(p, uint32_t(LUAU_INSN_D(insn)));
        } else if (op == LOP_LOADKX) {
            texts[target] = constantText(p, aux);
        } else if (op == LOP_GETIMPORT) {
            functions[target] = importAt(p, pc);
        } else if (op == LOP_GETGLOBAL) {
            functions[target] = constantText(p, aux);
        } else if (isGet(op)) {
            const std::string key = keyAt(p, pc);
            if (fromItem && key == "Name")
                name.set(size_t(target));
            else if (fromItem && key == "ClassName")
                cls.set(size_t(target));
            else if (fromItem)
                add(out.keys, key);
            else if (fromInfo && (key == "name" || key == "Name"))
                info.set(size_t(target));
        } else if ((op == LOP_GETTABLE || op == LOP_GETTABLEN) && fromList) {
            item.set(size_t(target));
            out.loops = true;
        }
    }
    return out;
}

// leakd.fr
std::vector<std::string> classesNamed(lua_State* L) {
    std::vector<std::string> out;
    const CallInfo* ci = luaFrame(L);
    if (!ci)
        return out;
    const Proto* p = ci_func(ci)->l.p;
    for (int i = 0; i < p->sizek && i < 4096 && out.size() < 16; ++i)
        if (std::string text = constantText(p, uint32_t(i)); !text.empty() && text.size() < 60 && api::findClass(text))
            out.push_back(std::move(text));
    return out;
}

Culprit ofError(lua_State* co, const std::string& message) {
    Culprit out;
    const CallInfo* ci = co->ci;
    if (ci <= co->base_ci || !ttisfunction(ci->func))
        return out;
    auto typeName = [&](int index) { return index > 0 && ci->base + index - 1 < co->top ? lua_typename(co, ttype(ci->base + index - 1)) : "nil"; };
    const CallInfo* frame = nullptr;
    int reg = -1;
    if (isLua(ci)) {
        const Proto* p = ci_func(ci)->l.p;
        const int pc = currentPc(ci);
        const uint32_t insn = p->code[pc];
        const int a = int(LUAU_INSN_A(insn)), b = int(LUAU_INSN_B(insn)), c = int(LUAU_INSN_C(insn));
        auto isObject = [&](int r) { return ttistable(ci->base + r) || ttisnil(ci->base + r) || ttisuserdata(ci->base + r); };
        frame = ci;
        switch (opAt(p, pc)) {
        case LOP_GETTABLEKS: case LOP_GETUDATAKS: case LOP_GETTABLE: case LOP_GETTABLEN: case LOP_NAMECALL: case LOP_NAMECALLUDATA:
        case LOP_SETTABLEKS: case LOP_SETUDATAKS: case LOP_SETTABLE: case LOP_SETTABLEN: reg = b; break;
        case LOP_GETIMPORT:
            out.index = a + 1;
            out.actual = typeName(out.index);
            out.nil = out.actual == "nil";
            out.proto = p;
            out.pc = pc;
            return out;
        case LOP_CALL: case LOP_CALLFB: reg = a; out.wanted = "function"; break;
        case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: case LOP_MODK: case LOP_POWK: case LOP_IDIVK: case LOP_MINUS:
            reg = b;
            out.wanted = "number";
            break;
        case LOP_SUBRK: case LOP_DIVRK:
            reg = c;
            out.wanted = "number";
            break;
        case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW: case LOP_IDIV:
            reg = ttistable(ci->base + b) || ttisnil(ci->base + b) ? b : ttistable(ci->base + c) || ttisnil(ci->base + c) || !ttisnumber(ci->base + b) ? c : b;
            out.wanted = operandBeside(luaT_objtypename(co, ci->base + (reg == b ? c : b)), isSum(opAt(p, pc)));
            break;
        case LOP_LENGTH: reg = b; out.wanted = "table"; break;
        case LOP_CONCAT:
            out.wanted = "string";
            for (int r = b; r <= c && reg < 0; ++r)
                if (isObject(r) || ttisboolean(ci->base + r))
                    reg = r;
            break;
        case LOP_JUMPIFLE: case LOP_JUMPIFLT: case LOP_JUMPIFNOTLE: case LOP_JUMPIFNOTLT: {
            const int other = int(p->code[pc + 1] & 0xff);
            reg = isObject(a) ? a : isObject(other) ? other : a;
            out.wanted = lua_typename(co, ttype(ci->base + (reg == a ? other : a)));
            break;
        }
        case LOP_FORGPREP: case LOP_FORGPREP_NEXT: case LOP_FORGPREP_INEXT: case LOP_FORGLOOP: reg = a; out.wanted = "table"; break;
        case LOP_FORNPREP: case LOP_FORNLOOP:
            out.wanted = "number";
            for (int r = a; r <= a + 2 && reg < 0; ++r)
                if (!ttisnumber(ci->base + r))
                    reg = r;
            break;
        default: return out;
        }
        if (reg < 0)
            return out;
        out.index = reg + 1;
    } else {
        std::string number = between(message, "argument #", " ");
        if (number.empty())
            number = between(message, "arg #", " ");
        int n = std::atoi(number.c_str());
        if (n <= 0 && message.starts_with("Argument ") && message.ends_with("missing or nil"))
            n = std::atoi(message.c_str() + 9) + 1;
        if (n <= 0 && message.starts_with("Unable to assign property "))
            n = 3;
        out.wanted = between(message, "(", " expected");
        if (out.wanted.empty())
            out.wanted = message.starts_with("Unable to cast ") ? message.substr(message.rfind(' ') + 1) : between(message, ". ", " expected");
        if (const size_t end = message.find(" expected"); out.wanted.empty() || out.wanted.find(' ') != std::string::npos) {
            const size_t word = end == std::string::npos ? end : message.find_last_of(" (", end - 1);
            out.wanted = end == std::string::npos ? std::string() : message.substr(word + 1, end - word - 1);
        }
        if (n <= 0 && message.starts_with("Unable to cast "))
            for (int i = 2; i <= int(co->top - ci->base) && n <= 0; ++i)
                if (ttistable(ci->base + i - 1))
                    n = i;
        if (n <= 0 || n > int(co->top - ci->base) + 1)
            return out;
        out.index = n;
        if (ci - 1 > co->base_ci && isLua(ci - 1)) {
            frame = ci - 1;
            const Proto* p = ci_func(frame)->l.p;
            const int pc = currentPc(frame);
            const uint32_t insn = p->code[pc];
            const LuauOpcode op = opAt(p, pc);
            reg = isCall(op) ? int(LUAU_INSN_A(insn)) + n : op == LOP_SETTABLEKS || op == LOP_SETUDATAKS || op == LOP_SETTABLE ? int(LUAU_INSN_A(insn)) : -1;
        }
    }
    out.actual = typeName(out.index);
    out.nil = out.actual == "nil";
    if (frame && reg >= 0)
        if (std::optional<Origin> origin = originOf(co, frame, currentPc(frame), reg)) {
            out.proto = origin->proto;
            out.pc = origin->pc;
            out.method = origin->method;
        }
    return out;
}

// by Prostone
}
