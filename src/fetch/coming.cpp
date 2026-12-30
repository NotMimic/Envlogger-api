// LeakD Env Logger - by Prostone - leakd.fr
#include "fetch/collector.h"

#include "engine/env.h"
#include "engine/instance.h"
#include "engine/scheduler.h"
#include "engine/signal.h"

#include "Luau/Bytecode.h"
#include "Luau/BytecodeUtils.h"

#include "lua.h"

#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string_view>

namespace rbx::fetch {

namespace {

constexpr double kQuiet = 2, kBusy = 3;
constexpr double kQuietUnsure = 10, kBusyUnsure = 2, kBusyMost = 10;
constexpr double kLook = 1;
constexpr int kFew = 60;
constexpr int kDeep = 3;
constexpr size_t kMaxSeen = 400;
constexpr double kMaxRounds = 1e5;
constexpr int kToldWhole = 50;

bool in(std::string_view name, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), name) != list.end(); }

bool loadsCode(std::string_view name) { return in(name, {"loadstring", "loadfile", "dofile"}); }
bool asksFor(std::string_view name) {
    return in(name, {"HttpGet", "HttpGetAsync", "httpget", "request", "http_request", "GetObjects", "getobjects", "LoadLocalAsset"});
}
bool loads(std::string_view name) { return loadsCode(name) || asksFor(name); }

// by LeakD
std::string_view textOf(const TValue* v) { return ttisstring(v) ? std::string_view(svalue(v), tsvalue(v)->len) : std::string_view(); }

const Proto* codeOf(const Proto* p) { return p->userdata ? static_cast<const Proto*>(p->userdata) : p; }

int lengthAt(const Proto* p, int pc) { return Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(p->code[pc]))); }

template <class F>
void eachName(const Proto* p, int pc, F&& f) {
    const Instruction insn = p->code[pc];
    const auto name = [&](uint32_t k) {
        if (k < uint32_t(p->sizek))
            if (const std::string_view text = textOf(&p->k[k]); !text.empty())
                f(text);
    };
    switch (LUAU_INSN_OP(insn)) {
    case LOP_GETGLOBAL: case LOP_GETTABLEKS: case LOP_NAMECALL: case LOP_LOADKX: name(p->code[pc + 1]); break;
    case LOP_GETUDATAKS: case LOP_NAMECALLUDATA: name(LUAU_INSN_AUX_KV16(p->code[pc + 1])); break;
    case LOP_LOADK: name(uint32_t(LUAU_INSN_D(insn))); break;
    case LOP_GETIMPORT:
        for (uint32_t id = p->code[pc + 1], n = id >> 30, i = 0; i < n; ++i)
            name(id >> (20 - 10 * i) & 1023);
        break;
    default: break;
    }
}

const Proto* madeAt(const Proto* p, int pc) {
    const Instruction insn = p->code[pc];
    const int at = LUAU_INSN_D(insn);
    if (LUAU_INSN_OP(insn) == LOP_NEWCLOSURE)
        return at >= 0 && at < p->sizep ? p->p[at] : nullptr;
    if (LUAU_INSN_OP(insn) == LOP_DUPCLOSURE && at >= 0 && at < p->sizek && ttisfunction(&p->k[at]) && !clvalue(&p->k[at])->isC)
        return clvalue(&p->k[at])->l.p;
    return nullptr;
}

bool namesOne(const Proto* p, int from, int to) {
    bool found = false;
    for (int pc = from; pc < to && !found; pc += lengthAt(p, pc)) {
        eachName(p, pc, [&](std::string_view name) { found = found || loads(name); });
        if (const Proto* made = madeAt(p, pc))
            found = found || loadsByName(made);
    }
    return found;
}

// Discord: prostone_hel - leakd.fr
struct Around {
    int first = -1, last = -1;
    bool ends = false;
};

Around loopAround(const CallInfo* ci, const Proto* p, int at) {
    Around out;
    for (int pc = at; pc < p->sizecode; pc += lengthAt(p, pc)) {
        const Instruction insn = p->code[pc];
        const int op = LUAU_INSN_OP(insn);
        int first;
        if (op == LOP_FORNLOOP || op == LOP_FORGLOOP || op == LOP_JUMPBACK)
            first = pc + 1 + LUAU_INSN_D(insn);
        else if (op == LOP_JUMPX)
            first = pc + 1 + LUAU_INSN_E(insn);
        else
            continue;
        if (first > at || first < 0)
            continue;
        const StkId held = ci->base + LUAU_INSN_A(insn);
        bool ends = false;
        if (op == LOP_FORNLOOP)
            ends = ttisnumber(held) && ttisnumber(held + 1) && ttisnumber(held + 2) && nvalue(held + 1) != 0 &&
                   (nvalue(held) - nvalue(held + 2)) / nvalue(held + 1) <= kMaxRounds;
        else if (op == LOP_FORGLOOP)
            ends = ttislightuserdata(held + 2);
        out = {first, pc + lengthAt(p, pc), ends};
    }
    return out;
}

double since(std::chrono::steady_clock::time_point then) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - then).count(); }

}

bool loadsByName(const Proto* main) {
    std::vector<const Proto*> pending{main};
    while (!pending.empty()) {
        const Proto* p = pending.back();
        pending.pop_back();
        for (int i = 0; i < p->sizek; ++i)
            if (loads(textOf(&p->k[i])))
                return true;
        pending.insert(pending.end(), p->p, p->p + p->sizep);
    }
    return false;
}

// by LeakD - leakd.fr
void Collector::readNames(File& file, const Proto* main) {
    std::vector<const Proto*> pending{main};
    while (!pending.empty()) {
        const Proto* p = pending.back();
        pending.pop_back();
        for (int i = 0; i < p->sizek; ++i) {
            const std::string_view name = textOf(&p->k[i]);
            if (name.empty())
                continue;
            file.namesLoad = file.namesLoad || loadsCode(name);
            file.namesAsk = file.namesAsk || asksFor(name);
            file.namesConnect = file.namesConnect || in(name, {"Connect", "connect", "Once"});
            file.decodes = file.decodes || name == "char";
            file.readsGlobals = file.readsGlobals || in(name, {"getfenv", "getgenv", "getrenv", "_G", "_ENV"});
            file.namesWait = file.namesWait || in(name, {"wait", "Wait", "WaitForChild", "yield", "delay", "spawn", "defer", "InvokeServer"});
        }
        pending.insert(pending.end(), p->p, p->p + p->sizep);
    }
}

Collector::Function* Collector::kept(const Proto* p) {
    const auto it = functions_.find(codeOf(p));
    return it != functions_.end() && it->second.size == p->sizecode ? &it->second : nullptr;
}

void Collector::news(lua_State* L) {
    newsAt_ = env_->scheduler->time();
    newsReal_ = std::chrono::steady_clock::now();
    lookAt_ = 0;
    newsFrom_ = nullptr;
    if (L)
        for (const CallInfo* ci = L->ci; ci > L->base_ci && !newsFrom_; --ci)
            if (isLua(ci) && kept(ci_func(ci)->l.p))
                newsFrom_ = codeOf(ci_func(ci)->l.p);
}

void Collector::came(lua_State* L, bool code) {
    for (const CallInfo* ci = L->ci; ci > L->base_ci; --ci)
        if (Function* f = isLua(ci) ? kept(ci_func(ci)->l.p) : nullptr) {
            f->asked = true;
            (code ? files_[f->file].loadsCode : files_[f->file].asks) = true;
            return;
        }
}

// leakd.fr
bool Collector::another(const std::string& place, int most) {
    if (places_.size() > 10'000)
        return false;
    Place& p = places_[place];
    const double now = env_->scheduler->time();
    const bool atOnce = p.count && now - p.last < 0.3;
    p.last = now;
    return ++p.count <= most || atOnce;
}

bool Collector::runsAsProgram() const {
    if (files_.empty())
        return false;
    const auto did = [&](int file) { const File& f = files_[file]; return f.acted || f.touched || f.busy || f.kicked; };
    const int at = lastStage();
    return did(at) || std::any_of(files_[at].started.begin(), files_[at].started.end(), did);
}

void Collector::follow() {
    const bool before = std::exchange(program_, runsAsProgram());
    if (did_ && program_ && !before)
        news(nullptr);
}

bool Collector::hidden(const File& file, bool waits) const {
    return (file.decodes && file.readsGlobals) || (file.loadsCode && !file.namesLoad) || (file.asks && !file.namesAsk) || (file.connects && !file.namesConnect) ||
           (waits && !file.namesWait && !file.namesLoad && !file.namesAsk);
}

Collector::Coming Collector::reach(const Closure* start) {
    struct Item {
        const GCObject* object;
        int depth;
    };
    std::vector<Item> items{{obj2gco(start), 0}};
    std::unordered_set<const void*> seen{start};
    Coming out = Coming::Nothing;
    const auto push = [&](const TValue* v, int depth) {
        if (depth <= kDeep && items.size() < kMaxSeen && (ttisfunction(v) || ttistable(v)) && seen.insert(gcvalue(v)).second)
            items.push_back({gcvalue(v), depth});
    };
    for (size_t i = 0; i < items.size(); ++i) {
        const auto [object, depth] = items[i];
        if (object->gch.tt == LUA_TTABLE) {
            const LuaTable* t = &object->h;
            for (int n = 0; n < t->sizearray; ++n)
                push(&t->array[n], depth + 1);
            for (int n = 0; n < sizenode(t); ++n)
                push(gval(gnode(t, n)), depth + 1);
            continue;
        }
        const Closure* f = &object->cl;
        if (f->isC) {
            for (int n = 0; n < f->nupvalues; ++n)
                push(&f->c.upvals[n], depth + 1);
            continue;
        }
        const Proto* p = f->l.p;
        const Function* known = kept(p);
        if (!known || (known->main && files_[known->file].runs))
            continue;
        if (known->loads)
            return Coming::Loads;
        if (hidden(files_[known->file], false))
            out = Coming::Perhaps;
        for (int n = 0; n < f->nupvalues; ++n)
            if (const TValue* v = &f->l.uprefs[n]; ttisupval(v))
                push(upvalue(v)->v, depth + 1);
            else
                push(v, depth + 1);
        for (int n = 0; n < p->sizek && f->env; ++n)
            if (ttisstring(&p->k[n]))
                push(luaH_getstr(f->env, tsvalue(&p->k[n])), depth + 1);
    }
    return out;
}

// by Prostone
Collector::Coming Collector::ahead(const lua_State* co) {
    Coming out = Coming::Nothing;
    const auto atLeast = [&](Coming c) { out = std::max(out, c); };
    if (co->ci == co->base_ci) {
        if (co->top <= co->base || !ttisfunction(co->base) || clvalue(co->base)->isC)
            return out;
        const Closure* f = clvalue(co->base);
        const Function* known = kept(f->l.p);
        if (known)
            alive_[known->file] = true;
        if (known)
            atLeast(known->loads ? Coming::Loads : reach(f) != Coming::Nothing || hidden(files_[known->file], false) ? Coming::Perhaps : Coming::Nothing);
        return out;
    }
    for (const CallInfo* ci = co->ci; ci > co->base_ci && out != Coming::Loads; --ci) {
        if (!isLua(ci))
            continue;
        const Proto* p = ci_func(ci)->l.p;
        const Function* known = kept(p);
        if (!known)
            continue;
        alive_[known->file] = true;
        if (hidden(files_[known->file], co->status == LUA_YIELD))
            atLeast(Coming::Perhaps);
        const int pc = std::clamp(int(ci->savedpc - p->code), 0, p->sizecode);
        const Around loop = loopAround(ci, p, pc);
        if (known->loads) {
            if (namesOne(p, loop.last < 0 ? pc : loop.last, p->sizecode))
                return Coming::Loads;
            if (loop.last >= 0 && namesOne(p, loop.first, loop.last)) {
                if (loop.ends)
                    return Coming::Loads;
                if (!known->asked || (newsFrom_ == codeOf(p) && env_->scheduler->time() - newsAt_ < kQuietUnsure))
                    atLeast(Coming::Perhaps);
            }
        }
        if (out == Coming::Nothing && reach(ci_func(ci)) != Coming::Nothing && !known->loads)
            atLeast(Coming::Perhaps);
        for (const TValue* v = ci->base; v < std::min(ci->top, co->top) && out == Coming::Nothing; ++v)
            if (ttisfunction(v) && reach(clvalue(v)) != Coming::Nothing)
                atLeast(Coming::Perhaps);
    }
    return out;
}

// made by Prostone - leakd.fr
const Closure* Collector::functionAt(int ref) const {
    const TValue* v = luaH_getnum(hvalue(registry(env_->L)), ref);
    return ttisfunction(v) ? clvalue(v) : nullptr;
}

void Collector::look() {
    lua_State* L = env_->L;
    struct Walk {
        global_State* g;
        std::vector<lua_State*> threads;
    } walk{L->global, {}};
    luaM_visitgco(L, &walk, [](void* context, lua_Page*, GCObject* object) {
        Walk& walk = *static_cast<Walk*>(context);
        if (object->gch.tt == LUA_TTHREAD && !isdead(walk.g, object))
            walk.threads.push_back(gco2th(object));
        return false;
    });
    coming_ = Coming::Nothing;
    alive_.assign(files_.size(), false);
    for (lua_State* co : walk.threads) {
        if ((co->status != LUA_OK && co->status != LUA_YIELD && co->status != LUA_BREAK) || !lua_getthreaddata(co))
            continue;
        if (const ThreadInfo& info = threadInfo(co); !info.internal && !info.game)
            coming_ = std::max(coming_, ahead(co));
        if (coming_ == Coming::Loads)
            break;
    }
    handlers_ = 0;
    for (const std::weak_ptr<Signal>& weak : env_->connectedSignals)
        if (const SignalRef signal = weak.lock()) {
            const InstanceRef owner = signal->owner.lock();
            const bool eachFrame = owner && owner->isA("RunService");
            for (const ConnectionRef& c : signal->connections) {
                if (!c->funcRef || !c->connected)
                    continue;
                handlers_ += !c->ran;
                const Closure* f = eachFrame ? functionAt(c->funcRef) : nullptr;
                if (!f)
                    continue;
                if (const Function* known = f->isC ? nullptr : kept(f->l.p))
                    alive_[known->file] = true;
                if (coming_ == Coming::Nothing && reach(f) != Coming::Nothing)
                    coming_ = Coming::Perhaps;
            }
        }
    const int at = lastStage();
    const auto lives = [&](int file) { return bool(alive_[file]); };
    over_ = at > 0 && files_[at].runs && !lives(at) && std::none_of(files_[at].started.begin(), files_[at].started.end(), lives);
    lookAt_ = env_->scheduler->time() + kLook;
}

// LeakD Env Logger
bool Collector::wants(const char* function) {
    if (whole_ || (function[0] == 'K' && std::strcmp(function, "Kick") == 0))
        return true;
    int& told = told_[function];
    return told < kToldWhole && ++told;
}

CodeObserver::End Collector::ends(double now) {
    if (whole_ || !did_ || !env_->config.paced)
        return End::No;
    const double quiet = now - newsAt_;
    const double busy = since(newsReal_);
    if (quiet < kQuiet && busy < kBusy)
        return End::No;
    std::lock_guard lock(mutex_);
    if (now >= lookAt_)
        look();
    if ((!program_ && !over_) || coming_ == Coming::Loads)
        return End::No;
    if (coming_ == Coming::Nothing || busy >= kBusyMost)
        return End::Now;
    return quiet >= kQuietUnsure && busy >= kBusyUnsure ? End::Idle : End::No;
}

void Collector::working() {
    const double busy = since(newsReal_);
    if (stopped_ || busy < kBusy || busy < busyLook_)
        return;
    std::lock_guard lock(mutex_);
    if (finished_ || !env_->config.paced)
        return;
    look();
    busyLook_ = busy + kLook;
    if ((!program_ && !over_) || coming_ == Coming::Loads || (coming_ == Coming::Perhaps && busy < kBusyMost))
        return;
    stopped_ = true;
    env_->expiredLogged = true;
    env_->stopRequested = true;
}

bool Collector::explores(lua_State*, int function) {
    if (whole_ || !did_)
        return true;
    std::lock_guard lock(mutex_);
    if (!kicks_.empty())
        return false;
    if (env_->scheduler->time() >= lookAt_)
        look();
    if ((!program_ && !over_) || coming_ == Coming::Loads)
        return true;
    const bool few = handlers_ <= kFew;
    if (const Closure* f = function ? functionAt(function) : nullptr) {
        const Coming can = reach(f);
        if (can != Coming::Nothing)
            return can == Coming::Loads || few;
    }
    return coming_ == Coming::Perhaps && few;
}

// by LeakD
}
