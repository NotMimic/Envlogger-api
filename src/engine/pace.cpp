// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/pace.h"

#include "engine/env.h"
#include "engine/instance.h"
#include "engine/signal.h"

#include "Luau/Bytecode.h"
#include "Luau/BytecodeUtils.h"

#include "lua.h"
#include "lapi.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>

namespace rbx {
namespace {

constexpr size_t kMaxKinds = 200'000;
constexpr int kLoops = 3;
constexpr int kMaxWaited = 40;
constexpr double kLoop = 30;
constexpr double kFar = 3600;
constexpr double kMaxRounds = 1e5;
constexpr double kLoopSeconds = 600;
constexpr double kStuck = 10;
constexpr double kLook = 1;
constexpr int kMaxFrames = 32;
constexpr size_t kMaxNoted = 50'000;
constexpr size_t kMaxWaiters = 2000;
constexpr size_t kMaxPollers = 300;
constexpr int kMaxBody = 256;
constexpr double kNever = 1e15;
constexpr struct { double upTo, cost; } kWorthIt[] = {{15, 5}, {90, 4}, {3600, 1.5}};

constexpr uint64_t kSeed = 14695981039346656037ull;
constexpr uint64_t mix(uint64_t h, uint64_t value) { return (h ^ value) * 1099511628211ull; }

bool digit(char c) { return c >= '0' && c <= '9'; }

bool hex(char c) { return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool inWord(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

// leakd.fr
std::string_view cut(std::string_view s, size_t most) { return s.substr(0, most); }

uint64_t mixPlace(uint64_t h, const Proto* p, ptrdiff_t at) {
    h = mix(h, p->source ? p->source->hash : 0);
    return mix(mix(mix(h, uint64_t(p->linedefined)), uint64_t(p->sizecode)), uint64_t(at));
}

uint64_t withLength(uint64_t place, double seconds) { return mix(place, uint64_t(std::llround(std::min(seconds, 1e9) * 100)) + 1); }

const void* functionOf(lua_State* L, const Connection& c) {
    lua_getref(L, c.funcRef);
    const void* out = nullptr;
    if (lua_isfunction(L, -1)) {
        const Closure* f = clvalue(luaA_toobject(L, -1));
        out = f->isC ? static_cast<const void*>(f) : f->l.p;
    }
    lua_pop(L, 1);
    return out;
}

bool toldByServer(const Env& env, const Signal& signal) {
    const std::string_view name = signal.name;
    const auto in = [&](std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), name) != list.end(); };
    if (in({"PlayerAdded", "PlayerRemoving", "MessageReceived"}))
        return true;
    if (name == "OnClientEvent")
        return env.config.world || env.config.gamePreset != "none";
    if (!in({"CharacterAdded", "CharacterRemoving", "Chatted", "Died", "HealthChanged"}))
        return false;
    const InstanceRef owner = signal.owner.lock();
    if (!owner || owner->destroyed)
        return false;
    if (owner->isA("Player"))
        return owner->name != env.config.player.name;
    const InstanceRef model = owner->parent.lock();
    return model && model->name != env.config.player.name;
}

bool roundsLeft(LuauOpcode op, const TValue* held, double& left) {
    if (op == LOP_FORNLOOP) {
        if (!ttisnumber(held) || !ttisnumber(held + 1) || !ttisnumber(held + 2) || nvalue(held + 1) == 0)
            return false;
        left = std::floor((nvalue(held) - nvalue(held + 2)) / nvalue(held + 1));
        return left >= 0 && left <= kMaxRounds;
    }
    if (!ttislightuserdata(held + 2))
        return false;
    left = -double(uintptr_t(pvalue(held + 2)));
    return true;
}

// by Prostone
}

uint64_t placeOf(const lua_State* co) {
    uint64_t h = kSeed;
    int frames = 0;
    for (const CallInfo* ci = co->ci; ci > co->base_ci && frames < kMaxFrames; --ci)
        if (isLua(ci)) {
            const Proto* p = ci_func(ci)->l.p;
            h = mixPlace(h, p, ci->savedpc - p->code);
            ++frames;
        }
    if (!frames && co->top > co->base && ttisfunction(co->base)) {
        const Closure* f = clvalue(co->base);
        if (f->isC)
            h = mix(mix(h, uint64_t(uintptr_t(f->c.f))), f->c.debugname ? f->c.debugname->hash : 0);
        else
            h = mixPlace(h, f->l.p, -1);
    }
    return h;
}

uint64_t mixText(uint64_t h, std::string_view s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (hex(s[i]) && (!i || !inWord(s[i - 1]))) {
            size_t end = i;
            bool number = false;
            for (; end < s.size() && (hex(s[end]) || s[end] == '-'); ++end)
                number = number || digit(s[end]);
            if (number && end - i >= 8 && (end == s.size() || !inWord(s[end]))) {
                h = mix(h, 0xfe);
                i = end - 1;
                continue;
            }
        }
        if (!digit(s[i]))
            h = mix(h, uint8_t(s[i]));
    }
    return mix(h, 0xff);
}

bool endless(const lua_State* L) {
    const CallInfo* ci = L->ci;
    if (ci == L->base_ci || !isLua(ci))
        return false;
    const Proto* p = ci_func(ci)->l.p;
    const int last = int(ci->savedpc - p->code) - 1;
    if (last < 0 || last >= p->sizecode)
        return false;
    const auto number = [&](int reg) { return ttisnumber(ci->base + reg); };
    int first = last + 1;
    switch (const Instruction insn = p->code[last]; LUAU_INSN_OP(insn)) {
    case LOP_JUMPBACK: first += LUAU_INSN_D(insn); break;
    case LOP_FORNLOOP: {
        const StkId held = ci->base + LUAU_INSN_A(insn);
        if (!ttisnumber(held) || !ttisnumber(held + 1) || !ttisnumber(held + 2) || !((nvalue(held) - nvalue(held + 2)) / nvalue(held + 1) > kNever))
            return false;
        first += LUAU_INSN_D(insn);
        break;
    }
    default: return false;
    }
    if (first < 0 || first > last || last - first > kMaxBody)
        return false;
    for (int pc = first; pc < last; pc += Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(p->code[pc])))) {
        const Instruction insn = p->code[pc];
        const int a = LUAU_INSN_A(insn), b = LUAU_INSN_B(insn), c = LUAU_INSN_C(insn);
        switch (LUAU_INSN_OP(insn)) {
        case LOP_NOP: case LOP_COVERAGE: case LOP_LOADN: break;
        case LOP_ADDK: case LOP_SUBK: case LOP_MULK: case LOP_DIVK: case LOP_MODK: case LOP_POWK: case LOP_IDIVK:
            if (!number(a) || !number(b))
                return false;
            break;
        case LOP_ADD: case LOP_SUB: case LOP_MUL: case LOP_DIV: case LOP_MOD: case LOP_POW: case LOP_IDIV:
            if (!number(a) || !number(b) || !number(c))
                return false;
            break;
        case LOP_JUMP: case LOP_JUMPBACK: case LOP_JUMPIF: case LOP_JUMPIFNOT:
            if (const int to = pc + 1 + LUAU_INSN_D(insn); to < first || to > last)
                return false;
            break;
        default: return false;
        }
    }
    return true;
}

// made by Prostone - leakd.fr
const void* noWayOut(const lua_State* L) {
    int frames = 0;
    for (const CallInfo* ci = L->base_ci + 1; ci <= L->ci && frames < kMaxFrames; ++ci) {
        if (!isLua(ci))
            continue;
        ++frames;
        const Proto* p = ci_func(ci)->l.p;
        const int at = int(ci->savedpc - p->code) - 1;
        const auto next = [&](int pc) { return pc + Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(p->code[pc]))); };
        for (int back = 0; back < p->sizecode; back = next(back)) {
            if (back < at || LUAU_INSN_OP(p->code[back]) != LOP_JUMPBACK)
                continue;
            const int first = Luau::getJumpTarget(p->code[back], uint32_t(back));
            if (first > at)
                continue;
            bool out = false;
            for (int pc = first; pc < back && !out; pc = next(pc)) {
                const int to = Luau::getJumpTarget(p->code[pc], uint32_t(pc));
                out = LUAU_INSN_OP(p->code[pc]) == LOP_RETURN || (to >= 0 && (to < first || to > back));
            }
            if (!out)
                return &p->code[back];
        }
    }
    return nullptr;
}

AtOnce atOnce;

void Pace::learnPlayers(const log::Event& e) {
    const auto look = [&](const log::Value& v) {
        if (v.type != log::Value::Type::Instance || v.str != "Player")
            return;
        const std::string_view name = std::string_view(v.text).substr(v.text.rfind('.') + 1);
        if (name != "LocalPlayer" && players_.size() < kMaxNoted && players_.find(name) == players_.end())
            players_.emplace(name);
    };
    look(e.receiver);
    for (const std::vector<log::Value>* values : {&e.args, &e.results})
        for (const log::Value& v : *values)
            look(v);
}

uint64_t Pace::mixPath(uint64_t h, std::string_view path) const {
    path = cut(path, 300);
    for (std::string_view above : {std::string_view("workspace."), std::string_view("game.Players.")})
        if (path.starts_with(above)) {
            const std::string_view name = path.substr(above.size(), path.find_first_of(".:[", above.size()) - above.size());
            if (players_.find(name) != players_.end()) {
                h = mixText(h, above);
                path.remove_prefix(above.size() + name.size());
            }
            break;
        }
    return mixText(h, path);
}

// LeakD Env Logger
uint64_t Pace::kindOf(const log::Event& e) {
    using K = log::Kind;
    using T = log::Value::Type;
    uint64_t h = mix(kSeed, uint64_t(e.kind) * 2 + e.failed);
    if (e.receiver.type == T::Instance || e.receiver.type == T::Signal) {
        h = mixPath(h, e.receiver.text);
        h = mixText(h, e.member);
    } else {
        h = mixPath(h, e.target);
    }
    if (e.kind == K::Output || e.kind == K::Error || e.kind == K::Http)
        h = mixText(h, cut(e.message, 200));
    if (e.args.empty())
        return h;
    const log::Value& first = e.args.front();
    if (e.kind == K::Http)
        return mixText(h, std::string_view(first.str).substr(0, first.str.find('?')));
    if (e.kind != K::Set && e.kind != K::Call)
        return h;
    if (first.type == T::String)
        h = mixText(h, cut(first.str, 100));
    else if (first.type == T::Boolean || first.type == T::Nil || first.text.starts_with("Enum."))
        h = mixText(h, first.text);
    return h;
}

bool Pace::countsUp(const log::Event& e) {
    if (e.kind != log::Kind::Set || e.args.empty() || e.args[0].type != log::Value::Type::String)
        return false;
    const std::string_view text = cut(e.args[0].str, 200);
    size_t end = text.find('%');
    if (end == std::string_view::npos)
        return false;
    while (end > 0 && text[end - 1] == ' ')
        --end;
    size_t begin = end;
    while (begin > 0 && (digit(text[begin - 1]) || text[begin - 1] == '.'))
        --begin;
    if (begin == end)
        return false;
    const double percent = std::atof(std::string(text.substr(begin, end - begin)).c_str());
    if (percents_.size() >= kMaxNoted)
        percents_.clear();
    double& most = percents_.try_emplace(mixText(kSeed, e.target), -1).first->second;
    if (percent <= most || percent > 100)
        return false;
    most = percent;
    return true;
}

// by LeakD
void Pace::happened(const log::Event& e, double now) {
    using K = log::Kind;
    if (e.kind == K::Op)
        return;
    if (e.kind == K::Hint || e.kind == K::Limit || e.kind == K::Start || e.kind == K::End || e.kind == K::Leave)
        return;
    learnPlayers(e);
    const bool more = countsUp(e);
    ++atOnce.same;
    atOnce.made += e.member == "new";
    if ((kinds_.size() < kMaxKinds && kinds_.insert(kindOf(e)).second) || more) {
        newsAt_ = now;
        costAtNews_ = effort::whole();
        ++atOnce.news;
        atOnce.begin();
    }
}

void Pace::passed(const lua_State* co, double seconds) {
    if (passes_.size() >= kMaxNoted)
        passes_.clear();
    ++passes_[withLength(placeOf(co), seconds)];
}

const std::vector<int>& Pace::loopsAround(const void* proto, int at) {
    if (around_.size() >= kMaxNoted)
        around_.clear();
    const auto [entry, fresh] = around_.try_emplace({proto, at});
    const Proto* p = static_cast<const Proto*>(proto);
    for (int pc = at; fresh && pc >= 0 && pc < p->sizecode; pc += Luau::getOpLength(LuauOpcode(LUAU_INSN_OP(p->code[pc])))) {
        const Instruction insn = p->code[pc];
        if ((LUAU_INSN_OP(insn) == LOP_FORNLOOP || LUAU_INSN_OP(insn) == LOP_FORGLOOP) && pc + 1 + LUAU_INSN_D(insn) <= at)
            entry->second.push_back(pc);
    }
    return entry->second;
}

bool Pace::loopEnds(const Waiter& waiter, double now) {
    const lua_State* co = waiter.co;
    bool out = false;
    int frames = 0;
    for (const CallInfo* ci = co->ci; ci > co->base_ci && frames < kMaxFrames; --ci) {
        if (!isLua(ci))
            continue;
        ++frames;
        const Proto* p = ci_func(ci)->l.p;
        for (const int pc : loopsAround(p, int(ci->savedpc - p->code))) {
            const Instruction insn = p->code[pc];
            double left = 0;
            if (!roundsLeft(LuauOpcode(LUAU_INSN_OP(insn)), ci->base + LUAU_INSN_A(insn), left))
                continue;
            if (loops_.size() >= kMaxNoted)
                loops_.clear();
            Loop& loop = loops_.try_emplace({co, &p->code[pc]}, Loop{left, now, now, false}).first->second;
            if (left != loop.left) {
                loop.again = loop.again || left > loop.left;
                loop.left = left;
                loop.moved = now;
            }
            if (now - loop.since > kLoopSeconds || now - loop.moved > 2 * waiter.seconds + kStuck)
                loop.again = true;
            out = out || !loop.again;
        }
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
void Pace::look(double now) {
    if (looks_.back().at > 0 && now - looks_.back().at < 1)
        return;
    std::rotate(looks_.begin(), looks_.begin() + 1, looks_.end());
    looks_.back() = {now, effort::whole(), effort::gCount.events};
}

bool Pace::rate(double now, double& cost, double& events) const {
    const auto first = std::find_if(looks_.begin(), looks_.end(), [](const Look& l) { return l.at > 0; });
    if (first == looks_.end() || now - first->at < 2)
        return false;
    cost = (effort::whole() - first->cost) / (now - first->at);
    events = double(effort::gCount.events - first->events) / (now - first->at);
    return true;
}

bool Pace::cheapUntil(double at, double now) const {
    constexpr double kCost = 0.6, kLines = 200;
    double cost = 0, events = 0;
    if (!rate(now, cost, events))
        return true;
    return events <= kLines && sinceNews() + cost * (at - now) <= kCost;
}

bool Pace::looped(const Waiter& w) const {
    const auto same = passes_.find(withLength(placeOf(w.co), w.seconds));
    return same != passes_.end() && (same->second >= kLoops || same->second * w.seconds >= kLoop);
}

double Pace::awaited(const std::vector<Waiter>& waiters, double now) {
    double until = 0, cost = 0, events = 0;
    const bool known = rate(now, cost, events);
    if (waited_.size() >= kMaxNoted)
        waited_.clear();
    for (size_t i = 0; i < std::min(waiters.size(), kMaxWaiters); ++i) {
        const Waiter& w = waiters[i];
        if (loopEnds(w, now))
            until = std::max(until, now + kLook);
        if (!(w.due < now + kFar) || looped(w))
            continue;
        const double left = w.due - now;
        if (known && cost * left > std::find_if(std::begin(kWorthIt), std::end(kWorthIt) - 1, [&](const auto& w) { return left <= w.upTo; })->cost)
            continue;
        if (++waited_[placeOf(w.co)] <= kMaxWaited)
            until = std::max(until, w.due + 1e-3);
    }
    return until;
}

// by LeakD - leakd.fr
double Pace::turns(Env& env, const std::vector<Waiter>& waiters, const std::vector<const Closure*>& handlers, double now) {
    double cost = 0, events = 0, until = 0;
    if (!rate(now, cost, events))
        return 0;
    if (moments_.size() >= kMaxNoted)
        moments_.clear();
    std::vector<Until::Turn> found;
    const auto see = [&](double later) {
        for (const Until::Turn& t : found) {
            if (t.unsure) {
                until = std::max(until, now + kLook / 2);
                continue;
            }
            if (t.there) {
                until = std::max(until, now + later + 0.1);
                continue;
            }
            if (t.left > kLoopSeconds || sinceNews() + cost * (t.left + later) > kPolls)
                continue;
            if (!t.exact) {
                until = std::max(until, now + std::min(t.left + later + 0.1, kLook));
                continue;
            }
            const double at = now + t.left;
            const auto [it, fresh] = moments_.try_emplace(t.place, Moment{at, atOnce.news});
            if (Moment& m = it->second; !fresh && std::abs(m.at - at) > 0.05)
                m = {at, atOnce.news, m.idle || m.news == atOnce.news};
            if (!it->second.idle)
                until = std::max(until, at + later + 0.1);
        }
        found.clear();
    };
    for (size_t i = 0; i < std::min(waiters.size(), kMaxPollers); ++i) {
        until_.ofThread(env, waiters[i].co, now, found);
        see(waiters[i].seconds < kLoopSeconds ? waiters[i].seconds : 0);
    }
    for (size_t i = 0; i < std::min(handlers.size(), kMaxPollers); ++i)
        until_.ofHandler(env, handlers[i], now, found);
    see(0);
    return until;
}

bool Pace::listensForMore(Env& env) {
    std::vector<const void*> silent;
    for (const std::weak_ptr<Signal>& weak : env.connectedSignals) {
        const SignalRef signal = weak.lock();
        if (!signal)
            continue;
        for (const ConnectionRef& c : signal->connections) {
            if (!c->funcRef || c->relay || c->foreign)
                continue;
            if (c->ran)
                ran_.insert(functionOf(env.L, *c));
            else if (c->connected && toldByServer(env, *signal))
                silent.push_back(functionOf(env.L, *c));
        }
    }
    return std::any_of(silent.begin(), silent.end(), [&](const void* f) { return !ran_.count(f); });
}

// leakd.fr
}
