// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/effort.h"
#include "engine/env.h"

#include "core/outcome.h"
#include "engine/key_order.h"
#include "core/player_zone.h"
#include "core/stack_frames.h"
#include "datatypes/datatypes.h"
#include "engine/engine.h"
#include "engine/fflags.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/library_watch.h"
#include "engine/observer.h"
#include "engine/operations.h"
#include "engine/pace.h"
#include "engine/person.h"
#include "engine/scheduler.h"
#include "engine/stuck.h"
#include "engine/suppose.h"
#include "engine/work.h"

#include "Luau/Common.h"
#include "lua.h"
#include "lapi.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "luacode.h"
#include "lualib.h"

#include <algorithm>
#include <cstring>
#include <ctime>
#include <mutex>
#include <new>
#include <random>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

// LeakD Env Logger
namespace rbx {

template <class T>
static std::vector<std::pair<Luau::FValue<T>*, T>> robloxFlags(bool booleans) {
    std::unordered_map<std::string_view, int> values;
    for (std::size_t i = 0; i < kRobloxFlagCount; ++i)
        if (kRobloxFlags[i].isBool == booleans)
            values[kRobloxFlags[i].name] = kRobloxFlags[i].value;
    std::vector<std::pair<Luau::FValue<T>*, T>> out;
    for (Luau::FValue<T>* f = Luau::FValue<T>::list; f; f = f->next)
        if (const auto it = values.find(f->name); it != values.end())
            out.emplace_back(f, T(it->second));
    return out;
}

void applyRobloxFlags() {
    static const auto switches = robloxFlags<bool>(true);
    static const auto numbers = robloxFlags<int>(false);
    for (const auto& [flag, value] : switches)
        flag->value = value;
    for (const auto& [flag, value] : numbers)
        flag->value = value;
}

static void forgetOwnZone() {
    static std::once_flag once;
    std::call_once(once, [] {
#ifdef _WIN32
        _putenv_s("TZ", "GMT0");
        _tzset();
#else
        setenv("TZ", "GMT0", 1);
        tzset();
#endif
    });
}

double Env::wallSeconds() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

double Env::scriptSeconds() const { return work::seconds(); }

double Env::unixSeconds() const {
    return unixStart + scheduler->clock();
}

// by LeakD
Env& envOf(lua_State* L) {
    return *static_cast<Env*>(lua_callbacks(L)->userdata);
}

namespace {

constexpr std::array<const char*, 13> kTableNames = {"_G", "shared", "string", "math", "table", "coroutine", "bit32", "buffer", "utf8",
    "os", "debug", "task", "vector"};

struct NamedTables {
    const LuaTable* renv = nullptr;
    const LuaTable* genv = nullptr;
    std::array<std::pair<const LuaTable*, const char*>, 6 + 2 * (kTableNames.size() - 2)> all{};

    NamedTables(lua_State* L, Env& env) {
        auto held = [&](int ref) {
            const TValue* o = luaH_getnum(hvalue(registry(L)), ref);
            return ttistable(o) ? hvalue(o) : nullptr;
        };
        LuaTable *const game = held(env.renvRef), *const executor = held(env.genvRef), *const base = held(env.baseRef);
        auto field = [&](LuaTable* holder, size_t name) -> const LuaTable* {
            const TValue* o = holder ? luaH_getstr(holder, static_cast<TString*>(env.tableNames[name])) : luaO_nilobject;
            return ttistable(o) ? hvalue(o) : nullptr;
        };
        renv = game, genv = executor;
        size_t n = 0;
        all[n++] = {game, "getrenv()"};
        all[n++] = {executor, "getgenv()"};
        all[n++] = {field(executor, 0), "_G"};
        all[n++] = {field(executor, 1), "shared"};
        all[n++] = {field(game, 0), "getrenv()._G"};
        all[n++] = {field(game, 1), "getrenv().shared"};
        for (size_t library = 2; library < kTableNames.size(); ++library)
            for (LuaTable* holder : {executor, base})
                all[n++] = {field(holder, library), kTableNames[library]};
    }
};

void internTableNames(Env& env) {
    for (size_t i = 0; i < kTableNames.size(); ++i) {
        TString* name = luaS_new(env.L, kTableNames[i]);
        luaS_fix(name);
        env.tableNames[i] = name;
    }
}

// Discord: prostone_hel - leakd.fr
uint64_t tableNamesStamp(lua_State* L) {
    auto* env = static_cast<Env*>(lua_callbacks(L)->userdata);
    if (!env || !env->genvRef)
        return 0;
    uint64_t stamp = 14695981039346656037ull;
    for (const auto& [table, name] : NamedTables(L, *env).all)
        stamp = (stamp ^ reinterpret_cast<uintptr_t>(table)) * 1099511628211ull;
    return stamp;
}

}

const char* knownTableName(lua_State* L, int idx) {
    auto* env = static_cast<Env*>(lua_callbacks(L)->userdata);
    if (!env || !env->genvRef || !lua_checkstack(L, 4))
        return nullptr;
    if (const char* made = suppose::nameOfValue(L, idx))
        return made;
    const TValue* o = luaA_toobject(L, idx);
    if (!o || !ttistable(o))
        return nullptr;
    const LuaTable* table = hvalue(o);
    const NamedTables named(L, *env);
    for (const auto& [known, name] : named.all)
        if (known == table)
            return name;
    if (LuaTable* meta = table->metatable; meta && luaH_getreadonly(meta)) {
        lua_getmetatable(L, idx);
        lua_rawgetfield(L, -1, "__index");
        const bool script = lua_istable(L, -1) && lua_topointer(L, -1) == named.genv;
        lua_pop(L, 2);
        if (script)
            return "getfenv()";
    }
    return nullptr;
}

bool fitsMemory(lua_State* L, Env& env, size_t bytes) {
    auto fits = [&] { return env.memoryUsed + env.engineBytes + bytes <= env.memoryLimit; };
    if (fits())
        return true;
    lua_gc(L, LUA_GCCOLLECT, 0);
    return fits();
}

// by LeakD - leakd.fr
ThreadInfo& threadInfo(lua_State* L) {
    if (void* data = lua_getthreaddata(L))
        return *static_cast<ThreadInfo*>(data);
    static thread_local ThreadInfo mainInfo;
    return mainInfo;
}

static constexpr size_t kReserve = 16u << 20;
static std::recursive_mutex gHostMutex;
static void* gReserve = nullptr;
static std::vector<Env*> gEnvs;

int (*Env::ownLimit)() = nullptr;

static bool giveReserveBack() {
    std::lock_guard lock(gHostMutex);
    const int own = Env::ownLimit ? Env::ownLimit() : 0;
    for (Env* env : gEnvs) {
        if (own && !env->hostMemoryEnded && !env->memorySpent)
            env->memorySpent = own;
        env->hostMemoryEnded = true;
        env->stopRequested = true;
    }
    if (!gReserve)
        return false;
    std::free(gReserve);
    gReserve = nullptr;
    return true;
}

static void onAllocationFailure() {
    if (!giveReserveBack())
        throw std::bad_alloc();
}

static void watchHostMemory(Env* env) {
    std::lock_guard lock(gHostMutex);
    gEnvs.push_back(env);
    if (!gReserve)
        gReserve = std::malloc(kReserve);
    std::set_new_handler(onAllocationFailure);
}

static void unwatchHostMemory(Env* env) {
    std::lock_guard lock(gHostMutex);
    std::erase(gEnvs, env);
    if (gEnvs.empty()) {
        std::free(gReserve);
        gReserve = nullptr;
        std::set_new_handler(nullptr);
    }
}

// leakd.fr
static thread_local uint64_t gSafepoints = 0;

static void* allocate(void* ud, void* ptr, size_t osize, size_t nsize) {
    Env* env = static_cast<Env*>(ud);
    if (nsize == 0) {
        std::free(ptr);
        env->memoryUsed -= osize;
        return nullptr;
    }
    if (nsize > osize) {
        size_t grow = nsize - osize;
        if (env->memoryUsed + env->engineBytes + grow > env->memoryLimit + (env->recordingDepth ? kReserve : 0)) {
            env->memoryRefused = true;
            gSafepoints |= 63;
            return nullptr;
        }
    }
    void* result = std::realloc(ptr, nsize);
    if (!result && giveReserveBack())
        result = std::realloc(ptr, nsize);
    if (result)
        env->memoryUsed += nsize - osize;
    if (nsize > osize && !env->recordingDepth) {
        effort::gCount.bytes += nsize - osize;
        work::allocated(nsize - osize);
    }
    return result;
}

static std::string position(const Env& env, lua_State* L) {
    lua_Debug ar = {};
    for (int level = 0; level < 32 && frames::getinfo(L, level, "sln", &ar); ++level) {
        if (!ar.what || std::strcmp(ar.what, "C") == 0)
            continue;
        std::string out = ", at line " + std::to_string(ar.currentline) + " of ";
        out += env.mainChunk == ar.short_src ? std::string("the script") : "the chunk \"" + std::string(ar.short_src) + "\"";
        return ar.name && *ar.name ? out + ", in the function " + ar.name : out;
    }
    return {};
}

static bool stuckInLoop(lua_State* L) {
    constexpr uint64_t kRounds = 40'000'000;
    static thread_local const Instruction* at = nullptr;
    static thread_local uint64_t since = 0;
    const Instruction* pc = L->ci->savedpc;
    if (pc != at) {
        at = pc;
        since = gSafepoints;
    }
    return gSafepoints - since > kRounds && endless(L);
}

// by Prostone
static bool sameAgain(Env& env, lua_State* L) {
    constexpr uint64_t kSame = 300'000, kSameInside = 30'000;
    constexpr double kSeconds = 4, kLook = 0.1;
    constexpr double kClock = 1000;
    if (!env.config.paced)
        return false;
    if (atOnce.same >= kSame && atOnce.made * 16 < atOnce.same)
        return true;
    static thread_local double looked = 0;
    const double now = effort::seconds();
    if (now >= looked && now - looked < kLook)
        return false;
    looked = now;
    static thread_local const void* loop = nullptr;
    static thread_local double since = 0;
    static thread_local uint64_t news = 0, frame = 0;
    const void* const in = noWayOut(L);
    if (in != loop || atOnce.frames != frame || atOnce.news != news) {
        loop = in;
        frame = atOnce.frames;
        news = atOnce.news;
        since = now;
    }
    return in && (atOnce.same >= kSameInside || now - since > kSeconds || env.scheduler->sinceFrame() > kClock);
}

uint64_t safepoints() { return gSafepoints; }

static void hang(Env& env, lua_State* L, bool kicked) {
    atOnce.begin();
    if (!std::exchange(stuck::gLeaving, true)) {
        std::string where = position(env, L);
        where = kicked ? "it kicked the player and only computes since" + where : "endless loop" + (where.empty() ? "" : where.substr(1));
        env.scheduler->hangs(where);
        log::Event e;
        e.kind = log::Kind::Hint;
        e.member = log::kEndlessLoop;
        e.message = where + ": this thread does nothing more";
        logEvent(L, std::move(e));
    }
    if (lua_isyieldable(L)) {
        stuck::gLeaving = false;
        stuck::gMask = 63;
        lua_break(L);
        return;
    }
    stuck::gMask = 0;
    lua_rawcheckstack(L, 1);
    luaL_error(L, "Script timeout: exhausted allowed execution time");
}

// made by Prostone - leakd.fr
static void interrupt(lua_State* L, int gc) {
    if (gc >= 0)
        return;
    Env& env = *static_cast<Env*>(L->global->cb.userdata);
    if (gWatched && !gWatched->quiet(L))
        gWatched->safepoint(L);
    if (work::Meter& meter = work::gMeter; meter.counting) {
        if (L->ci == meter.frame && L->ci->savedpc == meter.at)
            meter.spent += meter.turn;
        else
            work::safepoint(meter, L);
    }
    bool stuck = false, again = false;
    if (!env.stopRequested) {
        if ((++gSafepoints & stuck::gMask) != 0)
            return;
        const stuck::Loop loop = stuck::gLeaving ? stuck::Loop::Endless : stuck::loops(L, gSafepoints);
        stuck = loop != stuck::Loop::No;
        if (!stuck && (gSafepoints & 63) != 0)
            return;
        if (env.operations)
            operations::account(env);
        if (std::exchange(env.memoryRefused, false))
            lua_gc(L, LUA_GCCOLLECT, 0);
        stuck = stuck || stuckInLoop(L);
        const bool room = !effort::over() && std::chrono::steady_clock::now() < env.deadline && !(env.config.stopWhenLogFull && env.log.full());
        again = !stuck && sameAgain(env, L);
        if (room && !stuck && !again)
            return;
        if (room)
            return hang(env, L, loop == stuck::Loop::Kicked);
        env.stopRequested = true;
    }
    if (!env.expiredLogged) {
        env.expiredLogged = true;
        log::Event e;
        e.kind = log::Kind::Limit;
        const int spent = env.memorySpent;
        e.message = spent                 ? "memory limit reached (" + std::to_string(spent) + " MB, --process-mb and --spare-mb), stopping the script"
                    : env.hostMemoryEnded ? "no memory left on this machine, stopping the script"
                                        : (effort::over() ? "time limit reached, stopping the script" : "real time limit reached (the machine was busy), stopping the script") + position(env, L);
        logEvent(L, std::move(e));
    }
    lua_rawcheckstack(L, 1);
    luaL_error(L, "Script timeout: exhausted allowed execution time");
}

// LeakD Env Logger
static int rawStore(lua_State* L) {
    lua_rawset(L, 1);
    return 0;
}

static std::unordered_set<lua_State*>& threadsAlive() {
    static thread_local std::unordered_set<lua_State*> alive;
    return alive;
}
const std::unordered_set<lua_State*>& liveThreads() { return threadsAlive(); }

static void userThread(lua_State* parent, lua_State* L) {
    if (parent)
        threadsAlive().insert(L);
    else
        threadsAlive().erase(L);
    if (parent) {
        ThreadInfo* info = new ThreadInfo(threadInfo(parent));
        info->yields.clear();
        info->suppressLog = false;
        info->game = false;
        info->gameHooks.clear();
        info->coroutine = info->apart = false;
        Env* env = static_cast<Env*>(lua_callbacks(parent)->userdata);
        info->explored = info->explored || (env && env->exploring);
        if (env && parent->ci != parent->base_ci && ttisfunction(parent->ci->func) && clvalue(parent->ci->func)->isC) {
            lua_CFunction running = clvalue(parent->ci->func)->c.f;
            info->coroutine = running == env->coroutineCreate || running == env->coroutineWrap;
        }
        lua_setthreaddata(L, info);
    } else {
        if (Env* env = static_cast<Env*>(lua_callbacks(L)->userdata); env && env->operations)
            operations::closed(*env, L);
        delete static_cast<ThreadInfo*>(lua_getthreaddata(L));
        lua_setthreaddata(L, nullptr);
    }
}

static void noteStrings(Env& env, const log::Value& v) {
    if (env.shownStrings.size() >= 1'000'000)
        return;
    if (v.type == log::Value::Type::String)
        env.shownStrings.insert(std::hash<std::string_view>{}(v.str));
    if (log::Entries::Held* held = v.entries.held(); held && held->recurring && std::exchange(held->noted, &env) == &env)
        return;
    for (const auto& [key, item] : v.entries) {
        noteStrings(env, key);
        noteStrings(env, item);
    }
}

// by LeakD
Looks looksOf(std::string_view name) {
    static constexpr std::string_view queries[] = {"checkcaller", "getnamecallmethod", "getcallingscript",
        "getthreadidentity", "isexecutorclosure", "iscclosure", "islclosure", "isnewcclosure", "getrawmetatable",
        "identifyexecutor", "getinfo", "debug.info", "debug.traceback", "IsA", "IsDescendantOf", "IsAncestorOf",
        "FindFirstChild", "FindFirstChildOfClass", "FindFirstChildWhichIsA", "FindFirstAncestor",
        "FindFirstAncestorOfClass", "FindFirstAncestorWhichIsA", "GetService", "FindService", "GetChildren",
        "GetDescendants", "GetFullName", "GetAttribute", "GetAttributes", "GetPlayers", "GetPlayerFromCharacter",
        "GetState"};
    if (std::find(std::begin(queries), std::end(queries), name) != std::end(queries))
        return Looks::Always;
    for (std::string_view again : {"getgenv", "getrenv", "gethui", "compareinstances"})
        if (name == again)
            return Looks::Again;
    return Looks::No;
}

static size_t lookKey(const GameHook& hook, std::string_view name) {
    const std::hash<std::string_view> hash;
    return (hash(hook.member) * 1099511628211ull ^ hash(name)) * 1099511628211ull ^ hook.enter.callbackId;
}

bool leftOut(Env& env, const ThreadInfo& info, Looks looks, std::string_view name) {
    if (looks == Looks::No || !info.game || info.gameHooks.empty())
        return false;
    const GameHook& hook = *info.gameHooks.back();
    if (hook.member == name)
        return false;
    if (looks == Looks::Always)
        return true;
    if (hook.shown || !env.gameLooks.count(lookKey(hook, name)))
        return false;
    ++env.gameLooksAgain;
    return true;
}

static bool fromHookOnGameCall(Env& env, ThreadInfo& info, log::Event& event) {
    if (info.gameHooks.empty())
        return false;
    GameHook& hook = *info.gameHooks.back();
    bool passing = (event.kind == log::Kind::Call || event.kind == log::Kind::Set || event.kind == log::Kind::Get) &&
                   event.receiver.id == hook.receiver && event.member == hook.member;
    event.synthetic = event.game = true;
    if (passing) {
        if (!hook.shown && !hook.passed)
            hook.passed = event;
        return hook.shown;
    }
    bool sameMethod = event.member == "setnamecallmethod" && event.args.size() == 1 && event.args[0].str == hook.member;
    const Looks looks = event.kind == log::Kind::Call ? looksOf(event.member) : Looks::No;
    if (event.kind == log::Kind::Get || looks == Looks::Always || (event.kind == log::Kind::Call && sameMethod))
        return false;
    if (looks == Looks::Again && !hook.shown && !env.gameLooks.insert(lookKey(hook, event.member))) {
        ++env.gameLooksAgain;
        return false;
    }
    for (const std::shared_ptr<GameHook>& running : info.gameHooks)
        if (!running->shown) {
            running->shown = true;
            env.log.emit(running->enter);
            if (running->passed)
                env.log.emit(std::move(*running->passed));
            running->passed.reset();
        }
    return true;
}

// Discord: prostone_hel - leakd.fr
static std::vector<std::string> namesIn(lua_State* L, int index) {
    std::vector<std::string> out;
    for (int it = 0; (it = lua_rawiter(L, index, it)) >= 0; lua_pop(L, 2))
        if (lua_type(L, -2) == LUA_TSTRING)
            out.push_back(lua_tostring(L, -2));
    std::sort(out.begin(), out.end());
    return out;
}

static void nameOfLibrary(lua_State* L, Env& env, log::Value& v) {
    if (v.type != log::Value::Type::Function || v.closure || !v.id || v.text.empty() || v.text.find('.') != std::string::npos ||
        !env.genvRef || !lua_checkstack(L, 12))
        return;
    if (env.libraryNames.empty()) {
        const int top = lua_gettop(L);
        std::unordered_map<uint64_t, std::string>& names = env.libraryNames;
        std::vector<uint64_t> globals;
        for (int ref : {env.renvRef, env.baseRef, env.genvRef}) {
            lua_getref(L, ref);
            const int table = lua_gettop(L);
            for (const std::string& library : namesIn(L, table)) {
                lua_settop(L, table);
                lua_rawgetfield(L, table, library.c_str());
                if (lua_iscfunction(L, -1))
                    globals.push_back(log::identity(L, -1));
                if (!lua_istable(L, -1) || library == "_G" || library == "shared" || library == "script")
                    continue;
                const int members = lua_gettop(L);
                for (const std::string& member : namesIn(L, members)) {
                    lua_settop(L, members);
                    lua_rawgetfield(L, members, member.c_str());
                    if (!lua_iscfunction(L, -1))
                        continue;
                    const TString* own = clvalue(luaA_toobject(L, -1))->c.debugname;
                    if (own && member == getstr(own))
                        names.try_emplace(log::identity(L, -1), library + "." + member);
                }
            }
            lua_settop(L, top);
        }
        for (uint64_t global : globals)
            names.erase(global);
        names.emplace(0, std::string());
    }
    if (const auto found = env.libraryNames.find(v.id); found != env.libraryNames.end())
        v.text = found->second;
}

// by LeakD - leakd.fr
void logEvent(lua_State* L, log::Event&& event) {
    Env& env = envOf(L);
    stuck::did();
    ++effort::gCount.events;
    if (event.kind == log::Kind::Call && event.member == "Kick" && !event.failed && !env.exploring && event.target.starts_with("game.Players.LocalPlayer"))
        stuck::kicked();
    if (!env.log.enabled)
        return;
    Recording recording(env);
    if (gLibraries)
        gLibraries->happened(L, event);
    event.time = env.scheduler ? env.scheduler->time() : 0.0;
    if (event.scope == 0)
        event.scope = threadInfo(L).scope;
    event.synthetic = event.synthetic || env.exploring || threadInfo(L).explored;
    for (log::Value& v : event.args)
        nameOfLibrary(L, env, v);
    if (ThreadInfo& info = threadInfo(L); info.game && !fromHookOnGameCall(env, info, event))
        return;
    if (!env.said.empty())
        if (auto waited = env.said.find(event.scope); waited != env.said.end())
            ++waited->second;
    suppose::happened(L, event);
    env.scheduler->happened(event);
    if (person::heard)
        person::heard(L, event);
    if (env.observer && env.observer->brief()) {
        env.observer->happened(L, event);
        if (event.kind == log::Kind::Start || event.kind == log::Kind::Limit || event.kind == log::Kind::End)
            env.log.emit(std::move(event));
        return;
    }
    if (event.kind != log::Kind::Op) {
        for (const log::Value& v : event.args)
            noteStrings(env, v);
        for (const log::Value& v : event.results)
            noteStrings(env, v);
        if (env.observer)
            env.observer->happened(L, event);
    }
    if (event.kind == log::Kind::End && env.gameLooksAgain) {
        log::Event hint;
        hint.kind = log::Kind::Hint;
        hint.time = event.time;
        hint.message = "hooks running on the game's own calls looked at the same things again (getgenv...): " + std::to_string(env.gameLooksAgain) +
                       " such calls are not recorded";
        env.log.emit(std::move(hint));
    }
    env.log.emit(std::move(event));
}

// leakd.fr
void codeLoaded(lua_State* L, const char* via, const std::string& chunkName, const std::string& source, lua_State* holder,
    const std::string& error) {
    Env& env = envOf(L);
    if (env.observer)
        env.observer->loaded(L, via, chunkName, source, holder, error);
    if (error.empty())
        suppose::tellPlaces(L, source);
    if (env.operations && holder)
        operations::loaded(env, holder);
    if (holder && std::strcmp(via, "input") != 0 && !(env.observer && env.observer->brief())) {
        openLibraries(env, holder);
        gLibraries->loaded(holder);
    }
    if (holder && std::strcmp(via, "input") != 0)
        ownStrings(holder, -1);
}

namespace {

struct ExecutorCompiler {
    Luau::FValue<bool>* flag = nullptr;
    bool was = false;
    explicit ExecutorCompiler(bool executor) {
        static Luau::FValue<bool>* const found = [] {
            Luau::FValue<bool>* f = Luau::FValue<bool>::list;
            while (f && std::strcmp(f->name, "LuauCompileTableBuiltinsCreateClear") != 0)
                f = f->next;
            return f;
        }();
        if (executor && found) {
            flag = found;
            was = flag->value;
            flag->value = false;
        }
    }
    ~ExecutorCompiler() {
        if (flag)
            flag->value = was;
    }
};

class Compiled {
public:
    using Bytecode = std::shared_ptr<const std::string>;

// by Prostone
    Bytecode find(const std::string& source, bool executor) {
        for (Kept& k : kept_)
            if (k.source.size() == source.size() && k.executor == executor && k.source == source) {
                k.used = ++uses_;
                return k.bytecode;
            }
        return nullptr;
    }

    void keep(const std::string& source, bool executor, const Bytecode& bytecode) {
        const size_t bytes = source.size() + bytecode->size();
        if (bytes > kMost / 2)
            return;
        while (!kept_.empty() && (kept_.size() >= kKept || bytes_ + bytes > kMost)) {
            const auto oldest = std::min_element(kept_.begin(), kept_.end(), [](const Kept& a, const Kept& b) { return a.used < b.used; });
            bytes_ -= oldest->source.size() + oldest->bytecode->size();
            std::swap(*oldest, kept_.back());
            kept_.pop_back();
        }
        kept_.push_back({source, executor, bytecode, ++uses_});
        bytes_ += bytes;
    }

private:
    static constexpr size_t kKept = 16, kMost = size_t(16) << 20;
    struct Kept {
        std::string source;
        bool executor;
        Bytecode bytecode;
        uint64_t used;
    };
    std::vector<Kept> kept_;
    size_t bytes_ = 0;
    uint64_t uses_ = 0;
};

}

static constexpr int64_t kCompileCall = 5'000'000, kCompileByte = 50'000;

bool compileAndLoad(lua_State* L, const std::string& chunkName, const std::string& source, int envIndex, std::string& error) {
    static const char* kMutableGlobals[] = {"game", "workspace", "_G", "shared", nullptr};
    lua_CompileOptions options{};
    const bool executor = envOf(L).config.context == "executor";
    options.optimizationLevel = executor ? 1 : 2;
    options.debugLevel = executor ? 2 : 1;
    options.vectorLib = "Vector3";
    options.vectorCtor = "new";
    options.vectorType = "Vector3";
    if (!executor)
        options.mutableGlobals = kMutableGlobals;

// made by Prostone - leakd.fr
    static thread_local Compiled compiled;
    Compiled::Bytecode bytecode = compiled.find(source, executor);
    if (!bytecode) {
        size_t size = 0;
        char* made = nullptr;
        {
            ExecutorCompiler compiler(executor);
            made = luau_compile(source.data(), source.size(), &options, &size);
        }
        if (!made) {
            error = "not enough memory";
            return false;
        }
        bytecode = std::make_shared<const std::string>(made, size);
        std::free(made);
        compiled.keep(source, executor, bytecode);
    }
    int status = luau_load(L, chunkName.c_str(), bytecode->data(), bytecode->size(), envIndex);
    if (status != 0) {
        size_t len = 0;
        const char* msg = lua_tolstring(L, -1, &len);
        error = msg ? std::string(msg, len) : "syntax error";
        lua_pop(L, 1);
        return false;
    }
    work::loaded(clvalue(L->top - 1)->l.p);
    work::add(kCompileCall + kCompileByte * int64_t(source.size()));
    if (auto loaded = envOf(L).chunkLoaded)
        loaded(L, source);
    return true;
}

Env::Env(Config cfg) : config(std::move(cfg)) {
#if defined(_M_X64) || defined(__x86_64__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
#endif
    applyRobloxFlags();
    forgetOwnZone();
    zone::use(config.timeZone);
    started = std::chrono::steady_clock::now();
    unixStart = config.unixStart ? config.unixStart
                                 : double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count()) / 1e6;
    deadline = started + std::chrono::milliseconds(static_cast<long long>(effort::realLimit(config.timeoutSeconds) * 1000));
    memoryLimit = config.memoryLimitMB * size_t(1024) * 1024;

// LeakD Env Logger
    L = lua_newstate(allocate, this);
    if (!L)
        throw std::runtime_error("cannot create the Luau state");
    *vm = L;
    L->global->gcsteady = 1;
    lua_Callbacks* callbacks = lua_callbacks(L);
    callbacks->userdata = this;
    callbacks->interrupt = interrupt;
    callbacks->userthread = userThread;

    std::random_device rd;
    std::mt19937_64 rng(config.randomSeed ? config.randomSeed : (uint64_t(rd()) << 32 | rd()));
    lua_setpointerencodekey(L, rng(), rng(), rng(), rng());

    scheduler = std::make_unique<Scheduler>(*this);

    luaL_openlibs(L);
    if (config.randomSeed)
        L->global->rngstate = rng();
    dt::seedEntropy(config.randomSeed ? rng() : 0);
    lua_getglobal(L, "coroutine");
    lua_getfield(L, -1, "create");
    coroutineCreate = lua_tocfunction(L, -1);
    lua_getfield(L, -2, "wrap");
    coroutineWrap = lua_tocfunction(L, -1);
    lua_pop(L, 3);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    dt::open(L);
    dt::setClock([](lua_State* thread) { return (envOf(thread).unixStart + envOf(thread).scheduler->clock(thread)) * 1000.0; });
    dt::setUniverse([](lua_State* thread) { return envOf(thread).config.gameId; });
    renvRef = lua_ref(L, -1);
    lua_pop(L, 1);
    openEngine(*this);
    internTableNames(*this);
    log::setTableNamer(knownTableName, tableNamesStamp);
    log::setCaptureScope([](lua_State* thread, bool begins) {
        if (auto* env = static_cast<Env*>(lua_callbacks(thread)->userdata))
            begins ? env->beginRecording() : env->endRecording();
    });
    lua_setmemcat(L, kInternalMemcat);
    log::openIdentities(L);
    lua_setmemcat(L, 0);

    orderGameTables(L);
    orderMetatables(L);

// by LeakD
    lua_newtable(L);
    lua_pushcfunction(L, rawStore, "__newindex");
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, LUA_GLOBALSINDEX);

    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, LUA_GLOBALSINDEX)) {
        const char* key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : nullptr;
        if (key && (std::strcmp(key, "_G") == 0 || std::strcmp(key, "shared") == 0)) {
            lua_pop(L, 1);
            continue;
        }
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, -4);
    }
    baseRef = lua_ref(L, -1);

    lua_newtable(L);
    lua_newtable(L);
    lua_setfield(L, -2, "_G");
    lua_newtable(L);
    lua_setfield(L, -2, "shared");
    lua_newtable(L);
    lua_setfield(L, -2, "script");
    openExecutorOutput(*this, lua_gettop(L));
    lua_newtable(L);
    lua_pushvalue(L, -3);
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, true);
    lua_setmetatable(L, -2);
    genvRef = lua_ref(L, -1);
    lua_pop(L, 2);
    lua_getref(L, renvRef);
    work::begin(L);
    stuck::begin(L);
    effort::begin(config.timeoutSeconds, !config.supposed);
    lua_pop(L, 1);
    watchHostMemory(this);
}

void Env::pushScriptEnv(lua_State* to) {
    lua_newtable(to);
    lua_newtable(to);
    lua_getref(to, genvRef);
    lua_setfield(to, -2, "__index");
    lua_setreadonly(to, -1, true);
    lua_setmetatable(to, -2);
}

// Discord: prostone_hel - leakd.fr
Env::~Env() {
    unwatchHostMemory(this);
    explorations.clear();
    closeLibraries(*this);
    if (L) {
        game.reset();
        scheduler.reset();
        *vm = nullptr;
        lua_close(L);
        L = nullptr;
    }
    for (const std::weak_ptr<Instance>& left : instances)
        if (InstanceRef instance = left.lock()) {
            auto properties = std::move(instance->properties);
            auto state = std::move(instance->state);
            auto otherStates = std::move(instance->otherStates);
            auto children = std::move(instance->children);
            instance->signals.clear();
        }
}

lua_State* Env::newScriptThread(lua_State* from, int identity) {
    lua_State* co = lua_newthread(from);
    ThreadInfo& info = threadInfo(co);
    info.identity = identity;
    pushScriptEnv(co);
    lua_replace(co, LUA_GLOBALSINDEX);
    return co;
}

}
