// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "core/stack_frames.h"
#include "engine/instance.h"
#include "engine/internal.h"

#include "lua.h"
#include "lualib.h"

#include "lapi.h"
#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"

#include <cstring>
#include <random>

namespace rbx::exec::closures {
namespace {

char kStateKey;
char kEntriesKey;
char kAnchorsKey;
char kMarkKeys[7];

struct MemoryCategory {
    MemoryCategory(lua_State* L, int category) : L(L), previous(L->activememcat) { lua_setmemcat(L, category); }
    ~MemoryCategory() { lua_setmemcat(L, previous); }
    lua_State* L;
    int previous;
};

void pushRegistryTable(lua_State* L, void* key, bool weakKeys) {
    lua_rawcheckstack(L, 4);
    lua_rawgetp(L, LUA_REGISTRYINDEX, key);
    if (lua_istable(L, -1))
        return;
    lua_pop(L, 1);
    MemoryCategory internal(L, kInternalMemcat);
    lua_newtable(L);
    if (weakKeys) {
        lua_newtable(L);
        lua_pushliteral(L, "k");
        lua_setfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
    }
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, key);
}

// LeakD Env Logger
}

State& stateOf(lua_State* L) {
    lua_rawcheckstack(L, 2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kStateKey);
    if (void* box = lua_touserdata(L, -1)) {
        lua_pop(L, 1);
        return **static_cast<State**>(box);
    }
    lua_pop(L, 1);
    MemoryCategory internal(L, kInternalMemcat);
    void* box = lua_newuserdatadtor(L, sizeof(State*), [](lua_State*, void* p) { delete *static_cast<State**>(p); });
    State* state = new State;
    state->random = envOf(L).config.randomSeed ? envOf(L).config.randomSeed : std::random_device{}();
    *static_cast<State**>(box) = state;
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kStateKey);
    return *state;
}

bool keepAlive(lua_State* L, int idx) {
    constexpr size_t kMost = 1000;
    State& state = stateOf(L);
    if (state.keptAlive >= kMost)
        return false;
    ++state.keptAlive;
    lua_ref(L, idx);
    return true;
}

void setMark(lua_State* L, Mark mark, int idx, bool on) {
    idx = lua_absindex(L, idx);
    pushRegistryTable(L, &kMarkKeys[int(mark)], true);
    lua_pushvalue(L, idx);
    if (on)
        lua_pushboolean(L, true);
    else
        lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

bool hasMark(lua_State* L, Mark mark, int idx) {
    idx = lua_absindex(L, idx);
    pushRegistryTable(L, &kMarkKeys[int(mark)], true);
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    bool found = lua_toboolean(L, -1) != 0;
    lua_pop(L, 2);
    return found;
}

// by LeakD
const char* calledName(lua_State* L) {
    const ApiDesc* desc = threadInfo(L).current;
    return desc ? desc->debugName : "?";
}

void argumentError(lua_State* L, int idx, const std::string& detail) {
    std::string message = "invalid argument #" + std::to_string(idx) + " to '" + calledName(L) + "' (" + detail + ")";
    luaL_error(L, "%s", message.c_str());
}

void expected(lua_State* L, int idx, const char* type) {
    if (lua_isnone(L, idx))
        luaL_error(L, "%s", ("missing argument #" + std::to_string(idx) + " to '" + calledName(L) + "' (" + type + " expected)").c_str());
    argumentError(L, idx, std::string(type) + " expected, got " + luaL_typename(L, idx));
}

void needType(lua_State* L, int idx, int luaType) {
    if (lua_type(L, idx) != luaType)
        expected(L, idx, lua_typename(L, luaType));
}

double needNumber(lua_State* L, int idx) {
    if (!lua_isnumber(L, idx))
        expected(L, idx, "number");
    return lua_tonumber(L, idx);
}

std::string needString(lua_State* L, int idx) {
    if (!lua_isstring(L, idx))
        expected(L, idx, "string");
    size_t len = 0;
    const char* s = lua_tolstring(L, idx, &len);
    return std::string(s, len);
}

Closure* closureAt(lua_State* L, int idx) {
    return clvalue(luaA_toobject(L, idx));
}

void pushClosureObject(lua_State* L, Closure* closure) {
    lua_rawcheckstack(L, 1);
    luaC_threadbarrier(L);
    setclvalue(L, L->top, closure);
    incr_top(L);
}

// Discord: prostone_hel - leakd.fr
void pushCopy(lua_State* L, int idx, bool internal) {
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 4);
    Closure* source = closureAt(L, idx);
    {
        MemoryCategory category(L, internal ? kInternalMemcat : L->activememcat);
        luaC_checkGC(L);
        luaC_threadbarrier(L);
        Closure* copy;
        if (source->isC) {
            copy = luaF_newCclosure(L, source->nupvalues, source->env);
            copy->c.f = source->c.f;
            copy->c.cont = source->c.cont;
            copy->c.debugname = source->c.debugname;
            for (int i = 0; i < source->nupvalues; ++i)
                setobj(L, &copy->c.upvals[i], &source->c.upvals[i]);
        } else {
            copy = luaF_newLclosure(L, source->nupvalues, source->env, source->l.p);
            for (int i = 0; i < source->nupvalues; ++i)
                setobj(L, &copy->l.uprefs[i], &source->l.uprefs[i]);
            copy->stacksize = source->stacksize;
        }
        pushClosureObject(L, copy);
    }
    copyEntry(L, idx, -1);
}

bool pushEntry(lua_State* L, int functionIdx) {
    functionIdx = lua_absindex(L, functionIdx);
    pushRegistryTable(L, &kEntriesKey, true);
    lua_pushvalue(L, functionIdx);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (lua_istable(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

void setEntry(lua_State* L, int functionIdx, int hookIdx, uint32_t id, int originalIdx, bool isolated) {
    functionIdx = lua_absindex(L, functionIdx);
    hookIdx = lua_absindex(L, hookIdx);
    originalIdx = lua_absindex(L, originalIdx);
    pushRegistryTable(L, &kEntriesKey, true);
    MemoryCategory internal(L, kInternalMemcat);
    lua_pushvalue(L, functionIdx);
    lua_createtable(L, 4, 0);
    lua_pushvalue(L, hookIdx);
    lua_rawseti(L, -2, 1);
    lua_pushunsigned(L, id);
    lua_rawseti(L, -2, 2);
    lua_pushvalue(L, originalIdx);
    lua_rawseti(L, -2, 3);
    lua_pushboolean(L, isolated);
    lua_rawseti(L, -2, 4);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

// by LeakD - leakd.fr
void copyEntry(lua_State* L, int fromIdx, int toIdx) {
    fromIdx = lua_absindex(L, fromIdx);
    toIdx = lua_absindex(L, toIdx);
    pushRegistryTable(L, &kEntriesKey, true);
    lua_pushvalue(L, toIdx);
    lua_pushvalue(L, fromIdx);
    lua_rawget(L, -3);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

namespace {

std::vector<lua_State*> allThreads(lua_State* L) {
    std::vector<lua_State*> threads{L->global->mainthread};
    for (lua_State* thread : liveThreads())
        if (thread->global == L->global && !isdead(L->global, obj2gco(thread)))
            threads.push_back(thread);
    return threads;
}

}

void detachFrames(lua_State* L, int targetIdx) {
    targetIdx = lua_absindex(L, targetIdx);
    Recording recording(envOf(L));
    GcPause pause(L);
    lua_rawcheckstack(L, 4);
    Closure* target = closureAt(L, targetIdx);

    Closure* copy = nullptr;
    for (lua_State* thread : allThreads(L)) {
        for (CallInfo* ci = thread->base_ci; ci <= thread->ci; ++ci) {
            if (!ttisfunction(ci->func) || clvalue(ci->func) != target)
                continue;
            if (!copy) {
                pushCopy(L, targetIdx, true);
                copy = closureAt(L, -1);
            }
            setclvalue(L, ci->func, copy);
            luaC_threadbarrier(thread);
        }
    }
    if (copy)
        lua_pop(L, 1);
}

// leakd.fr
void anchorProto(lua_State* L, int functionIdx) {
    functionIdx = lua_absindex(L, functionIdx);
    Closure* closure = closureAt(L, functionIdx);
    if (closure->isC)
        return;
    Recording recording(envOf(L));
    GcPause pause(L);
    MemoryCategory internal(L, kInternalMemcat);
    lua_rawcheckstack(L, 8);
    for (lua_State* thread : allThreads(L)) {
        bool runs = false;
        for (CallInfo* ci = thread->base_ci; ci <= thread->ci && !runs; ++ci)
            runs = ttisfunction(ci->func) && clvalue(ci->func) == closure && ci->p == closure->l.p;
        if (!runs)
            continue;
        pushRegistryTable(L, &kAnchorsKey, true);
        pushObject(L, obj2gco(thread));
        lua_pushvalue(L, -1);
        lua_rawget(L, -3);
        if (!lua_istable(L, -1)) {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -2);
            lua_pushvalue(L, -2);
            lua_rawset(L, -5);
        }
        pushCopy(L, functionIdx, true);
        lua_rawseti(L, -2, lua_objlen(L, -2) + 1);
        lua_pop(L, 3);
    }
}

void setProto(lua_State* L, Closure* closure, Proto* proto) {
    closure->l.p = proto;
    closure->stacksize = proto->maxstacksize;
    luaC_objbarrier(L, closure, proto);
}

Proto* makeStub(lua_State* L, const char* source, const std::vector<std::pair<const char*, int>>& constants, const Proto* like) {
    std::vector<std::pair<const char*, int>> wanted = constants;
    for (auto& [_, idx] : wanted)
        idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 4);
    MemoryCategory internal(L, kInternalMemcat);
    std::string error;
    if (!compileAndLoad(L, "=stub", source, 0, error))
        raiseError(L, error);
    Proto* p = closureAt(L, -1)->l.p;
    for (const auto& [placeholder, idx] : wanted) {
        bool found = false;
        for (int i = 0; i < p->sizek; ++i) {
            if (!ttisstring(&p->k[i]) || std::strcmp(svalue(&p->k[i]), placeholder) != 0)
                continue;
            const TValue* value = luaA_toobject(L, idx);
            setobj(L, &p->k[i], value);
            luaC_barrier(L, p, value);
            found = true;
        }
        if (!found)
            raiseError(L, "internal error: hook stub");
    }
    if (like) {
        p->debugname = like->debugname;
        if (p->debugname)
            luaC_objbarrier(L, p, p->debugname);
        p->source = like->source;
        luaC_objbarrier(L, p, p->source);
        p->linedefined = like->linedefined;
        if (p->lineinfo) {
            std::memset(p->lineinfo, 0, size_t(p->sizecode));
            int intervals = ((p->sizecode - 1) >> p->linegaplog2) + 1;
            for (int i = 0; i < intervals; ++i)
                p->abslineinfo[i] = 1;
        }
    }
    return p;
}

// by Prostone
std::string randomLetters(lua_State* L, int count) {
    static constexpr char kLetters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    uint64_t& random = stateOf(L).random;
    std::string out;
    while (int(out.size()) < count) {
        random = random * 6364136223846793005ull + 1442695040888963407ull;
        out += kLetters[(random >> 33) % (sizeof kLetters - 1)];
    }
    ownString(L, out);
    return out;
}

void pushForwarder(lua_State* L, int idx, const char* name) {
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 8);
    std::string source = "=";
    lua_Debug ar = {};
    for (int level = 1; level < 64 && frames::getinfo(L, level, "s", &ar); ++level) {
        if (std::strcmp(ar.what, "C") != 0) {
            source = ar.source;
            break;
        }
    }
    const std::string global = randomLetters(L, 8);
    lua_createtable(L, 0, 1);
    const int environment = lua_gettop(L);
    lua_pushvalue(L, idx);
    lua_rawsetfield(L, environment, global.c_str());
    lua_createtable(L, 0, 1);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_rawsetfield(L, -2, "__index");
    lua_setmetatable(L, environment);
    std::string error;
    if (!compileAndLoad(L, "=forwarder", "return " + global + "(...)", environment, error))
        raiseError(L, error);
    Proto* p = closureAt(L, -1)->l.p;
    p->source = luaS_newlstr(L, source.data(), source.size());
    luaC_objbarrier(L, p, p->source);
    if (name) {
        p->debugname = luaS_new(L, name);
        luaC_objbarrier(L, p, p->debugname);
    }
    lua_remove(L, environment);
}

// made by Prostone - leakd.fr
bool isGameClosure(lua_State* L, int idx) {
    Closure* closure = closureAt(L, idx);
    if (closure->isC)
        return false;
    lua_rawcheckstack(L, 3);
    luaC_threadbarrier(L);
    sethvalue(L, L->top, closure->env);
    incr_top(L);
    lua_rawgetfield(L, -1, "script");
    InstanceRef script = toInstance(L, -1);
    lua_pop(L, 2);
    return script && script->isA("LuaSourceContainer");
}

bool isExecutorClosure(lua_State* L, int idx) {
    return hasMark(L, Mark::Executor, idx) || (!closureAt(L, idx)->isC && !isGameClosure(L, idx));
}

void markClone(lua_State* L, int from, int to) {
    from = lua_absindex(L, from);
    to = lua_absindex(L, to);
    bool executor = isExecutorClosure(L, from);
    if (hasMark(L, Mark::Disowned, from)) {
        setMark(L, Mark::Disowned, to);
    } else if (closureAt(L, from)->isC) {
        if (!executor || hasMark(L, Mark::Cloned, from))
            setMark(L, Mark::Cloned, to);
        executor = true;
    }
    if (executor)
        setMark(L, Mark::Executor, to);
    if (hasMark(L, Mark::NewC, from))
        setMark(L, Mark::NewC, to);
}

bool isInternalObject(const GCObject* object) {
    return object->gch.memcat == kInternalMemcat;
}

namespace {
constexpr int kMaxUncounted = 200;
thread_local int uncountedCalls = 0;
}

int nestedCall(lua_State* L, int nargs) {
    struct Call {
        StkId function;
        static void run(lua_State* L, void* data) { luaD_callint(L, static_cast<Call*>(data)->function, LUA_MULTRET, false); }
    } call{L->top - (nargs + 1)};
    L->ci->errfunc = 0;
    L->ci->flags |= LUA_CALLINFO_HANDLE;
    int status = luaD_pcall(L, &Call::run, &call, savestack(L, call.function), 0);
    expandstacklimit(L, L->top);
    if (status == LUA_OK && isyielded(L))
        return -1;
    L->ci->flags &= ~LUA_CALLINFO_HANDLE;
    return clvalue(L->ci->func)->c.cont(L, status);
}

// LeakD Env Logger
UncountedCall::UncountedCall(lua_State* L) {
    if (uncountedCalls >= kMaxUncounted || (L->baseCcalls == 0 && L->nCcalls < 2))
        return;
    L_ = L;
    base_ = L->baseCcalls > 0;
    ++uncountedCalls;
    --L->nCcalls;
    if (base_)
        --L->baseCcalls;
}

UncountedCall::~UncountedCall() {
    if (!L_)
        return;
    --uncountedCalls;
    ++L_->nCcalls;
    if (base_)
        ++L_->baseCcalls;
}

GcPause::GcPause(lua_State* L) : L(L) {
    lua_gc(L, LUA_GCSTOP, 0);
}

GcPause::~GcPause() {
    lua_gc(L, LUA_GCRESTART, 0);
}

std::vector<GCObject*> liveObjects(lua_State* L, std::initializer_list<int> types) {
    struct Walk {
        global_State* g;
        unsigned wanted = 0;
        std::vector<GCObject*> objects;
    } walk{L->global, 0, {}};
    for (int type : types)
        walk.wanted |= 1u << type;
    luaM_visitgco(L, &walk, [](void* context, lua_Page*, GCObject* object) {
        Walk& w = *static_cast<Walk*>(context);
        if ((w.wanted >> object->gch.tt & 1u) && !isdead(w.g, object) && !isInternalObject(object))
            w.objects.push_back(object);
        return false;
    });
    if (walk.wanted >> LUA_TTHREAD & 1u)
        walk.objects.push_back(obj2gco(L->global->mainthread));
    return std::move(walk.objects);
}

// by LeakD
void pushObject(lua_State* L, GCObject* object) {
    lua_rawcheckstack(L, 1);
    luaC_threadbarrier(L);
    switch (object->gch.tt) {
    case LUA_TTABLE: sethvalue(L, L->top, &object->h); break;
    case LUA_TFUNCTION: setclvalue(L, L->top, &object->cl); break;
    case LUA_TUSERDATA: setuvalue(L, L->top, &object->u); break;
    case LUA_TTHREAD: setthvalue(L, L->top, &object->th); break;
    case LUA_TBUFFER: setbufvalue(L, L->top, &object->buf); break;
    default: setnilvalue(L->top); break;
    }
    incr_top(L);
}

}
