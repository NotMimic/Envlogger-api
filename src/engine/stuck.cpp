// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/stuck.h"

#include "Luau/Bytecode.h"

#include "lua.h"
#include "lualib.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"
#include "ltm.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace rbx::stuck {

constinit thread_local uint64_t gMask = 63;
constinit thread_local bool gLeaving = false;
constinit thread_local const lua_State* gLeft = nullptr;

namespace {

constexpr uint64_t kFirst = 1 << 18;
constexpr uint64_t kShare = 16;
constexpr int kHeld = 256;
constexpr size_t kNear = 4000;
constexpr size_t kMost = 6'000'000;
constexpr int kTries = 6;
constexpr uint64_t kAfterKick = 40'000'000;

uint64_t mix(uint64_t h, uint64_t value) {
    h = (h ^ value) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 32);
}

struct Moved {
    std::vector<std::pair<const lua_State*, ptrdiff_t>> frames;
    std::unordered_set<lua_CFunction> plain;

    void note(const lua_State* L) {
        const std::pair<const lua_State*, ptrdiff_t> frame{L, L->ci - 1 - L->base_ci};
        if (std::find(frames.begin(), frames.end(), frame) == frames.end())
            frames.push_back(frame);
    }
    bool keeps(const CallInfo* ci) const { return ttisfunction(ci->func) && clvalue(ci->func)->isC && !plain.count(clvalue(ci->func)->c.f); }
    bool in(const lua_State* L) const {
        for (const auto& [thread, at] : frames)
            if (thread == L && at > 0 && at <= L->ci - L->base_ci && keeps(L->base_ci + at))
                return true;
        return false;
    }
};

// made by Prostone - leakd.fr
class State {
public:
    uint64_t near(lua_State* L) {
        begin(kNear);
        int frames = 0;
        for (const CallInfo* ci = L->ci; ci > L->base_ci && frames < 3; --ci, ++frames)
            value(ci->func);
        for (const TValue* v = std::max(L->stack, L->top - kHeld); v < L->top; ++v)
            value(v);
        follow();
        return hash_;
    }
    uint64_t whole(lua_State* L) {
        begin(kMost);
        const global_State* g = L->global;
        object(obj2gco(L));
        object(obj2gco(g->mainthread));
        value(&g->registry);
        for (const LuaTable* mt : g->mt)
            pointer(mt);
        hash_ = mix(hash_, g->rngstate);
        follow();
        return left_ && known_ ? hash_ | 1 : 0;
    }

private:
    struct Slot {
        const void* at = nullptr;
        uint32_t number = 0;
    };

    void begin(size_t most) {
        hash_ = 14695981039346656037ull;
        left_ = most;
        known_ = true;
        found_.clear();
        slots_.assign(most == kNear ? 1 << 12 : std::max<size_t>(slots_.size(), 1 << 16), Slot{});
    }
    static size_t place(const void* at, size_t size) { return size_t((uintptr_t(at) >> 4) * 0x9E3779B97F4A7C15ull >> 20) & (size - 1); }

    void object(const GCObject* o) {
        if (found_.size() * 2 >= slots_.size()) {
            std::vector<Slot> more(slots_.size() * 4);
            for (const Slot& s : slots_)
                if (s.at) {
                    size_t i = place(s.at, more.size());
                    while (more[i].at)
                        i = (i + 1) & (more.size() - 1);
                    more[i] = s;
                }
            slots_.swap(more);
        }
        size_t i = place(o, slots_.size());
        while (slots_[i].at && slots_[i].at != o)
            i = (i + 1) & (slots_.size() - 1);
        if (!slots_[i].at) {
            slots_[i] = {o, uint32_t(found_.size())};
            found_.push_back(o);
        }
        hash_ = mix(hash_, slots_[i].number);
    }
    void pointer(const LuaTable* t) {
        if (t)
            object(obj2gco(t));
        else
            hash_ = mix(hash_, 1);
    }
    void bytes(const char* data, size_t size) {
        for (; size >= 8; data += 8, size -= 8) {
            uint64_t word;
            std::memcpy(&word, data, 8);
            hash_ = mix(hash_, word);
        }
        uint64_t rest = size;
        for (; size; --size)
            rest = rest << 8 | uint8_t(*data++);
        hash_ = mix(hash_, rest);
    }

// LeakD Env Logger
    void value(const TValue* v) {
        if (!left_)
            return;
        --left_;
        hash_ = mix(hash_, uint64_t(ttype(v)));
        switch (ttype(v)) {
        case LUA_TNIL: break;
        case LUA_TBOOLEAN: hash_ = mix(hash_, uint64_t(bvalue(v))); break;
        case LUA_TLIGHTUSERDATA: hash_ = mix(hash_, uint64_t(uintptr_t(pvalue(v)))); break;
        case LUA_TNUMBER: hash_ = mix(hash_, std::bit_cast<uint64_t>(nvalue(v))); break;
        case LUA_TVECTOR: bytes(reinterpret_cast<const char*>(vvalue(v)), LUA_VECTOR_SIZE * sizeof(float)); break;
        case LUA_TSTRING: hash_ = mix(hash_, uint64_t(tsvalue(v)->hash) << 32 | uint32_t(tsvalue(v)->len)); break;
        default: object(gcvalue(v));
        }
    }

    void follow() {
        for (size_t i = 0; i < found_.size() && left_; ++i) {
            const GCObject* o = found_[i];
            switch (o->gch.tt) {
            case LUA_TTABLE: table(gco2h(const_cast<GCObject*>(o))); break;
            case LUA_TFUNCTION: function(gco2cl(const_cast<GCObject*>(o))); break;
            case LUA_TUSERDATA: {
                const Udata* u = gco2u(const_cast<GCObject*>(o));
                hash_ = mix(hash_, uint64_t(u->tag) << 32 | uint32_t(u->len));
                pointer(u->metatable);
                bytes(u->data, size_t(u->len));
                break;
            }
            case LUA_TTHREAD: thread(gco2th(const_cast<GCObject*>(o))); break;
            case LUA_TBUFFER: {
                const Buffer* b = gco2buf(const_cast<GCObject*>(o));
                bytes(b->data, b->len);
                left_ -= std::min<size_t>(left_, b->len / 64);
                break;
            }
            case LUA_TUPVAL: value(gco2uv(const_cast<GCObject*>(o))->v); break;
            default: known_ = false;
            }
        }
    }

    void table(const LuaTable* t) {
        hash_ = mix(hash_, uint64_t(t->sizearray) << 16 | uint64_t(t->lsizenode) << 8 | (t->readonly & 1));
        pointer(t->metatable);
        if (t->metatable && !ttisnil(luaH_getstr(t->metatable, mode_)))
            return;
        for (int i = 0; i < t->sizearray; ++i)
            value(&t->array[i]);
        for (int i = 0; i < sizenode(t); ++i) {
            const LuaNode* n = gnode(t, i);
            if (ttisnil(gval(n)))
                continue;
            TValue key;
            key.value = n->key.value;
            std::memcpy(key.extra, n->key.extra, sizeof key.extra);
            key.tt = n->key.tt;
            value(&key);
            value(gval(n));
        }
    }
    void function(const Closure* c) {
        pointer(c->env);
        if (c->isC)
            hash_ = mix(hash_, uint64_t(uintptr_t(c->c.f)));
        else
            hash_ = mix(hash_, uint64_t(uintptr_t(c->l.p)));
        for (int i = 0; i < c->nupvalues; ++i)
            value(c->isC ? &c->c.upvals[i] : &c->l.uprefs[i]);
    }
    void thread(const lua_State* th) {
        known_ = known_ && !(moved_ && moved_->in(th));
        hash_ = mix(hash_, th->status);
        pointer(th->gt);
        for (const CallInfo* ci = th->base_ci; ci <= th->ci; ++ci) {
            hash_ = mix(hash_, uint64_t(ci->func - th->stack));
            hash_ = mix(hash_, uint64_t(uintptr_t(ci->savedpc)));
        }
        for (const TValue* v = th->stack; v < th->top; ++v)
            value(v);
    }

// by LeakD
public:
    TString* mode_ = nullptr;
    const Moved* moved_ = nullptr;

private:
    uint64_t hash_ = 0;
    size_t left_ = 0;
    bool known_ = true;
    std::vector<const GCObject*> found_;
    std::vector<Slot> slots_;
};

struct Watch {
    uint64_t done = 0, seen = 0;
    uint64_t from = 0, next = kFirst;
    uint64_t until = 0, step = 0, power = 1;
    enum class At { Search, Near, Whole } at = At::Search;
    uint64_t period = 0, target = 0, near = 0, whole = 0;
    int tries = 0;
    bool kicked = false;
    uint32_t collections = 0;
    size_t bytes = 0;
    const lua_State* thread = nullptr;
    const Instruction* pc = nullptr;
    ptrdiff_t depth = 0, used = 0;
    int count = 0;
    TValue values[kHeld];
    std::unordered_set<lua_CFunction> pure;
    Moved moved;
    State state;

    void save(const lua_State* L) {
        moved.frames.clear();
        thread = L;
        pc = L->ci->savedpc;
        depth = L->ci - L->base_ci;
        used = L->top - L->stack;
        count = int(std::min<ptrdiff_t>(used, kHeld));
        std::memcpy(static_cast<void*>(values), static_cast<const void*>(L->top - count), size_t(count) * sizeof(TValue));
        power = step * 2;
    }
    bool same(const lua_State* L) const {
        if (L->ci->savedpc != pc || L != thread || L->ci - L->base_ci != depth || L->top - L->stack != used || moved.in(L))
            return false;
        const TValue* now = L->top - count;
        for (int i = count - 1; i >= 0; --i) {
            const TValue *a = &values[i], *b = &now[i];
            if (ttype(a) != ttype(b))
                return false;
            switch (ttype(a)) {
            case LUA_TBOOLEAN: if (bvalue(a) != bvalue(b)) return false; break;
            case LUA_TNUMBER: if (std::bit_cast<uint64_t>(nvalue(a)) != std::bit_cast<uint64_t>(nvalue(b))) return false; break;
            case LUA_TVECTOR: if (std::memcmp(vvalue(a), vvalue(b), LUA_VECTOR_SIZE * sizeof(float))) return false; break;
            case LUA_TLIGHTUSERDATA: if (pvalue(a) != pvalue(b)) return false; break;
            case LUA_TSTRING: if (tsvalue(a) != tsvalue(b)) return false; break;
            default: break;
            }
        }
        return true;
    }
    bool collected(const lua_State* L) const {
        return L->global->totalbytes == bytes || L->global->gcstats.triggertermpos - collections >= 2;
    }
    void close(uint64_t now, [[maybe_unused]] const lua_State* L) {
        gMask = 63;
        next = std::max(kFirst, (now - from) * 2);
    }
    bool harmless(const lua_State* L) const {
        const Instruction insn = *(L->ci->savedpc - 1);
        const int op = LUAU_INSN_OP(insn);
        if (op != LOP_CALL && op != LOP_CALLFB)
            return true;
        const TValue* f = L->base + LUAU_INSN_A(insn);
        const int given = int(LUAU_INSN_B(insn)) - 1;
        if (!ttisfunction(f) || !clvalue(f)->isC)
            return true;
        for (const TValue *v = f, *end = given >= 0 ? f + 1 + given : L->top; v < end; ++v)
            if (ttisfunction(v) && clvalue(v)->isC && !pure.count(clvalue(v)->c.f))
                return false;
        return true;
    }
};
thread_local Watch gWatch;

// Discord: prostone_hel - leakd.fr
}

void did() { ++gWatch.done; }
void kicked() { gWatch.kicked = true; }

void begin(lua_State* L) {
    Watch& w = gWatch;
    w.done = w.seen = 0;
    w.kicked = false;
    w.from = 0, w.next = kFirst;
    gMask = 63;
    gLeaving = false;
    w.pure.clear();
    w.moved = {};
    w.state.mode_ = L->global->tmname[TM_MODE];
    w.state.moved_ = &w.moved;
    const auto learn = [&](const char* name) {
        if (lua_rawgetfield(L, -1, name) == LUA_TFUNCTION && lua_iscfunction(L, -1)) {
            w.pure.insert(lua_tocfunction(L, -1));
            if (std::string_view(name).ends_with("pcall"))
                w.moved.plain.insert(lua_tocfunction(L, -1));
        }
        lua_pop(L, 1);
    };
    lua_rawcheckstack(L, 4);
    for (const char* name : {"assert", "error", "getfenv", "getmetatable", "ipairs", "newproxy", "next", "pairs", "pcall", "rawequal", "rawget", "rawlen", "rawset", "select",
             "setfenv", "setmetatable", "tonumber", "tostring", "type", "typeof", "unpack", "xpcall"})
        learn(name);
    for (const char* library : {"string", "table", "math", "bit32", "buffer", "utf8", "coroutine", "vector"}) {
        lua_rawgetfield(L, -1, library);
        if (lua_istable(L, -1))
            for (int i = 0; (i = lua_rawiter(L, -1, i)) >= 0; lua_pop(L, 2))
                if (lua_type(L, -2) == LUA_TSTRING && lua_iscfunction(L, -1) && !std::string_view(lua_tostring(L, -2)).starts_with("random")) {
                    w.pure.insert(lua_tocfunction(L, -1));
                    if (std::string_view(lua_tostring(L, -2)) == "resume")
                        w.moved.plain.insert(lua_tocfunction(L, -1));
                }
        lua_pop(L, 1);
    }
}

Loop loops(lua_State* L, uint64_t now) {
    Watch& w = gWatch;
    if (w.done != w.seen) {
        w.seen = w.done;
        w.from = now;
        w.next = kFirst;
        w.collections = L->global->gcstats.triggertermpos;
        gMask = 63;
        return Loop::No;
    }
    if (w.kicked && now - w.from > kAfterKick)
        return Loop::Kicked;
    if (gMask) {
        if (now - w.from < w.next || !isLua(L->ci))
            return Loop::No;
        gMask = 0;
        w.at = Watch::At::Search;
        w.step = 1;
        w.tries = 0;
        w.until = now + (now - w.from) / kShare;
        w.save(L);
        return Loop::No;
    }
    if (!isLua(L->ci))
        return Loop::No;
    if (!w.harmless(L)) {
        did();
        return Loop::No;
    }
    if (LUAU_INSN_OP(*(L->ci->savedpc - 1)) == LOP_RETURN && L->ci - 1 > L->base_ci && w.moved.keeps(L->ci - 1))
        w.moved.note(L);
    ++w.step;
    switch (w.at) {
    case Watch::At::Search:
        if (w.same(L)) {
            w.period = w.step - w.power / 2;
            w.target = w.step + w.period;
            w.near = w.state.near(L);
            w.at = Watch::At::Near;
            w.moved.frames.clear();
        } else if (now >= w.until) {
            w.close(now, L);
        } else if (w.step >= w.power && (w.step >= w.power * 3 / 2 || !w.moved.in(L))) {
            w.save(L);
        }
        break;
    case Watch::At::Near:
    case Watch::At::Whole:
        if (w.step < w.target)
            break;
        if (const bool near = w.at == Watch::At::Near; w.same(L) && (near ? w.state.near(L) == w.near : w.state.whole(L) == w.whole && w.collected(L))) {
            if (!near) {
                gMask = 63;
                did();
                return Loop::Endless;
            }
            w.whole = w.state.whole(L);
            w.bytes = L->global->totalbytes;
            w.target = w.step + w.period;
            w.moved.frames.clear();
            w.at = Watch::At::Whole;
            if (w.whole)
                break;
        }
        if (++w.tries >= kTries || now >= w.until) {
            w.close(now, L);
            break;
        }
        w.at = Watch::At::Search;
        w.save(L);
        break;
    }
    return Loop::No;
}

// by LeakD - leakd.fr
}
