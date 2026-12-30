// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/library.h"
#include "engine/library_watch.h"

#include "engine/env.h"
#include "engine/internal.h"

#include "Luau/Bytecode.h"
#include "lapi.h"
#include "lgc.h"
#include "lobject.h"
#include "ltm.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace rbx {

namespace {

constexpr size_t kMaxChunks = 4096, kMaxTold = 1000, kMaxAll = 30'000, kMaxRuns = 4096;
constexpr int kMaxObjects = 3000, kMaxLooked = 40'000;

void pushObject(lua_State* L, const TValue* o) {
    luaC_threadbarrier(L);
    setobj2s(L, L->top, o);
    ++L->top;
}

bool calls(int op) { return op == LOP_CALL || op == LOP_CALLFB; }
bool isLuau(const CallInfo* ci) { return ttisfunction(ci->func) && !clvalue(ci->func)->isC; }
const CallInfo* luauFrom(const lua_State* L, const CallInfo* ci) {
    while (ci > L->base_ci && !isLuau(ci))
        --ci;
    return ci > L->base_ci ? ci : nullptr;
}

bool handlesErrors(const lua_State* L, const CallInfo* now) {
    for (const CallInfo* ci = now - 1; ci > L->base_ci; --ci)
        if (ttisfunction(ci->func) && clvalue(ci->func) == L->global->builtinXpcall && ttisfunction(ci->func + 1) && clvalue(ci->func + 1) == clvalue(now->func))
            return true;
    return false;
}

// by Prostone
int pushGiven(const lua_State* L, int frame, lua_State* to) {
    const CallInfo& ci = L->base_ci[frame];
    const Proto* p = clvalue(ci.func)->l.p;
    const int fixed = p->numparams, more = p->is_vararg ? std::max(int(ci.base - ci.func) - 1 - fixed, 0) : 0;
    const int count = std::min(fixed + more, 16);
    for (int i = 0; i < count; ++i)
        pushObject(to, i < fixed ? ci.base + i : ci.func + 1 + i);
    return count;
}

LuaTable* indexOf(LuaTable* t, const lua_State* L) {
    if (!t->metatable)
        return nullptr;
    const TValue* index = luaH_getstr(t->metatable, L->global->tmname[TM_INDEX]);
    return ttistable(index) ? hvalue(index) : nullptr;
}
template <class F>
bool eachField(LuaTable* t, F&& f) {
    for (int i = 0; i < sizenode(t); ++i) {
        const LuaNode* n = gnode(t, i);
        if (!ttisnil(gval(n)) && ttisstring(gkey(n)) && f(getstr(tsvalue(gkey(n))), gval(n)))
            return true;
    }
    return false;
}
bool isFunction(const TValue* v, const Closure* f) { return ttisfunction(v) && clvalue(v) == f; }
std::string keyOf(LuaTable* t, const Closure* f, const lua_State* L) {
    TString* own = f->isC ? nullptr : f->l.p->debugname;
    for (int depth = 0; t && depth < 5; ++depth, t = indexOf(t, L)) {
        if (own && isFunction(luaH_getstr(t, own), f))
            return getstr(own);
        std::string found;
        if (eachField(t, [&](const char* key, const TValue* v) { return isFunction(v, f) && (found = key, true); }))
            return found;
    }
    return {};
}
bool holdsFunctions(LuaTable* t, const lua_State* L) {
    for (int depth = 0; t && depth < 3; ++depth, t = indexOf(t, L))
        if (eachField(t, [](const char*, const TValue* v) { return ttisfunction(v) != 0; }))
            return true;
    return false;
}

bool isWord(const std::string& s) {
    return !s.empty() && !std::isdigit(static_cast<unsigned char>(s[0])) && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x80 && (std::isalnum(c) || c == '_'); });
}
std::string words(const std::string& s) {
    std::string out;
    bool start = true;
    for (const unsigned char c : s) {
        if (c >= 0x80 || !std::isalnum(c)) {
            start = true;
            continue;
        }
        if (out.empty() && std::isdigit(c))
            continue;
        out += start ? char(std::toupper(c)) : char(c);
        start = false;
        if (out.size() >= 32)
            break;
    }
    return out;
}
std::string kindOf(const std::string& method) {
    for (const char* verb : {"Create", "Add", "New", "Make", "Build", "Get", "create", "add", "new", "make", "build", "get"})
        if (const size_t n = std::strlen(verb); method.size() > n && method.starts_with(verb) && (std::isupper(static_cast<unsigned char>(method[n])) || std::isupper(static_cast<unsigned char>(verb[0])) == 0))
            return words(method.substr(n));
    return words(method);
}
std::string titleOf(const std::vector<log::Value>& args) {
    for (const log::Value& a : args) {
        if (a.type == log::Value::Type::String && !a.str.empty())
            return a.str.substr(0, 60);
        for (const char* key : {"Text", "Title", "Name", "Label"})
            for (const auto& [k, v] : a.entries)
                if (k.str == key && v.type == log::Value::Type::String && !v.str.empty())
                    return v.str.substr(0, 60);
    }
    return {};
}
std::string nameFrom(const std::string& url) {
    std::string path = url.substr(0, url.find_first_of("?#"));
    while (path.ends_with('/'))
        path.pop_back();
    std::string last = path.substr(path.rfind('/') + 1);
    last = last.substr(0, last.find('.'));
    std::string low = last;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char* plain : {"main", "source", "src", "init", "raw", "lib", "library", "script", "loader", "index", "download"})
        if (low == plain)
            return "Library";
    return isWord(last) && last.size() >= 3 && last.size() <= 32 ? std::string(1, char(std::toupper(static_cast<unsigned char>(last[0])))) + last.substr(1) : "Library";
}

// made by Prostone - leakd.fr
}

Libraries::Libraries(Env& env, lua_State* L) : env_(env), chunks_(1) {
    const int category = L->activememcat;
    lua_rawcheckstack(L, 3);
    lua_setmemcat(L, kInternalMemcat);
    own_ = lua_newthread(L);
    lua_setmemcat(own_, kInternalMemcat);
    lua_rawcheckstack(own_, 200);
    threadInfo(own_).internal = true;
    lua_ref(L, -1);
    lua_pop(L, 1);
    lua_newtable(own_);
    lua_newtable(own_);
    lua_pushstring(own_, "v");
    lua_rawsetfield(own_, -2, "__mode");
    lua_setmetatable(own_, -2);
    objects_ = lua_ref(own_, -1);
    lua_settop(own_, 0);
    lua_setmemcat(L, category);
}
Libraries::~Libraries() = default;

void Libraries::loaded(lua_State* holder) {
    const TValue* top = holder->top - 1;
    if (!ttisfunction(top) || clvalue(top)->isC || chunks_.size() >= kMaxChunks)
        return;
    const size_t number = chunks_.size();
    Chunk chunk;
    chunk.main = clvalue(top)->l.p;
    chunk.number = next();
    chunks_.push_back(chunk);
    std::vector<Proto*> todo{clvalue(top)->l.p};
    while (!todo.empty()) {
        Proto* p = todo.back();
        todo.pop_back();
        if (chunkOf(p) == number)
            continue;
        p->cost = kChunkMark | number;
        for (int i = 0; i < p->sizep; ++i)
            if (p->p[i])
                todo.push_back(p->p[i]);
    }
    pending_ = number;
    gWatched = this;
}

// LeakD Env Logger
void Libraries::began(Run&& run) {
    if (runs_.size() >= kMaxRuns)
        runs_.erase(runs_.begin(), runs_.begin() + kMaxRuns / 2);
    runs_.push_back(std::move(run));
    last_ = runs_.back().L;
    lastDepth_ = runs_.back().depth;
}
Libraries::Run Libraries::ended(size_t at) {
    Run run = std::move(runs_[at]);
    runs_.erase(runs_.begin() + std::ptrdiff_t(at));
    last_ = runs_.empty() ? nullptr : runs_.back().L;
    lastDepth_ = runs_.empty() ? 0 : runs_.back().depth;
    return run;
}
void Libraries::rest() {
    if (std::all_of(chunks_.begin() + 1, chunks_.end(), [](const Chunk& c) { return !c.library && c.over; }))
        gWatched = nullptr;
}

void Libraries::safepoint(lua_State* L) {
    const CallInfo* ci = L->ci;
    if (!isLuau(ci) || !ci->savedpc)
        return;
    const Proto* p = clvalue(ci->func)->l.p;
    const size_t here = chunkOf(p);
    const int depth = int(ci - L->base_ci);
    if (!runs_.empty() && runs_.back().L == L && runs_.back().depth > depth)
        settle(L, depth);
    const Instruction insn = ci->savedpc[-1];
    const int op = LUAU_INSN_OP(insn);
    if (calls(op)) {
        const StkId ra = L->base + LUAU_INSN_A(insn);
        if (ttisfunction(ra) && !clvalue(ra)->isC)
            if (const size_t there = chunkOf(clvalue(ra)->l.p); there && isLibrary(there) && !isLibrary(here) && !threadInfo(L).internal) {
                look(L);
                Recording recording(env_);
                const int function = LUAU_INSN_A(insn), given = LUAU_INSN_B(insn) ? LUAU_INSN_B(insn) - 1 : int(L->top - L->base) - function - 1;
                for (int i = 1; i <= given && i <= 16; ++i)
                    pushObject(own_, L->base + function + i);
                called(L, clvalue(L->base + function), depth + 1, std::clamp(given, 0, 16));
                lua_settop(own_, 0);
                return;
            }
    } else if (op == LOP_RETURN) {
        const int first = LUAU_INSN_A(insn), count = LUAU_INSN_B(insn) ? LUAU_INSN_B(insn) - 1 : int(L->top - L->base) - first;
        if (here && !isLibrary(here) && p == chunks_[here].main) {
            if (count > 0 && ttistable(L->base + first) && !threadInfo(L).internal)
                opened(L, here, first, count);
            chunks_[here].over = true;
            rest();
            return;
        }
        look(L);
        if (!runs_.empty() && runs_.back().L == L && runs_.back().depth == depth && runs_.back().function == clvalue(L->ci->func)) {
            close(L, ended(runs_.size() - 1), first, std::max(count, 0), false);
        }
        return;
    } else {
        return;
    }
    look(L);
}

// by LeakD
void Libraries::look(lua_State* L) {
    const CallInfo* now = luauFrom(L, L->ci);
    if (!now)
        return;
    const CallInfo* below = now - 1 > L->base_ci ? luauFrom(L, now - 1) : nullptr;
    if (!below)
        return;
    const bool in = isLibrary(chunkOf(clvalue(now->func)->l.p)), from = isLibrary(chunkOf(clvalue(below->func)->l.p));
    if (in == from || threadInfo(L).internal)
        return;
    const int depth = int(now - L->base_ci);
    const Closure* function = clvalue(now->func);
    settle(L, int(L->ci - L->base_ci));
    for (auto run = runs_.rbegin(); run != runs_.rend(); ++run)
        if (run->L == L) {
            if (run->depth == depth && run->function == function)
                return;
            break;
        }
    if (!in) {
        entered(L, depth);
        return;
    }
    if (now - 1 == below || handlesErrors(L, now))
        return;
    Recording recording(env_);
    int count = pushGiven(L, depth, own_);
    while (count && lua_isnil(own_, -1))
        lua_pop(own_, 1), --count;
    called(L, function, depth, count);
    lua_settop(own_, 0);
}

void Libraries::settle(const lua_State* L, int depth) {
    for (size_t i = runs_.size(); i-- > 0;) {
        if (runs_[i].L != L)
            continue;
        if (runs_[i].depth <= depth && ttisfunction(L->base_ci[runs_[i].depth].func) && clvalue(L->base_ci[runs_[i].depth].func) == runs_[i].function)
            break;
        if (runs_[i].depth == depth + 1 && runs_[i].seq && i + 1 == runs_.size() && isLuau(L->ci) && L->ci->savedpc && calls(LUAU_INSN_OP(L->ci->savedpc[-1])) && telling_)
            break;
        close(const_cast<lua_State*>(L), ended(i), 0, 0, true);
    }
}

// Discord: prostone_hel - leakd.fr
void Libraries::tell(lua_State* L, log::Event&& event) {
    const bool before = std::exchange(telling_, true);
    logEvent(L, std::move(event));
    telling_ = before;
}

std::string Libraries::freshName(std::string name) {
    if (name.empty())
        name = "Object";
    const int n = ++used_[name];
    return n == 1 ? name : name + std::to_string(n);
}

void Libraries::remember(int table, const std::string& name) {
    lua_State* L = own_;
    names_[log::identity(L, table)] = name;
    if (kept_ >= kMaxObjects)
        return;
    table = lua_absindex(L, table);
    lua_getref(L, objects_);
    lua_pushvalue(L, table);
    lua_rawseti(L, -2, ++kept_);
    lua_pop(L, 1);
}

std::string Libraries::pathOf(int table) {
    lua_State* L = own_;
    const uint64_t id = log::identity(L, table);
    if (const auto known = names_.find(id); known != names_.end())
        return known->second;
    const LuaTable* wanted = hvalue(luaA_toobject(L, table));
    std::string found;
    int looked = 0;
    std::vector<std::pair<LuaTable*, std::string>> now;
    lua_getref(L, objects_);
    for (int i = 1; i <= kept_; ++i) {
        lua_rawgeti(L, -1, i);
        if (lua_istable(L, -1))
            if (const auto name = names_.find(log::identity(L, -1)); name != names_.end())
                now.emplace_back(hvalue(luaA_toobject(L, -1)), name->second);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    lua_getref(L, env_.genvRef);
    now.emplace_back(hvalue(luaA_toobject(L, -1)), "");
    lua_pop(L, 1);
    for (int depth = 0; depth < 3 && found.empty() && looked < kMaxLooked; ++depth) {
        std::vector<std::pair<LuaTable*, std::string>> next;
        for (const auto& [t, path] : now)
            if (eachField(t, [&](const char* key, const TValue* v) {
                    if (++looked > kMaxLooked)
                        return true;
                    if (!ttistable(v) || !isWord(key))
                        return false;
                    std::string there = path.empty() ? std::string(key) : path + "." + key;
                    if (hvalue(v) == wanted) {
                        found = std::move(there);
                        return true;
                    }
                    if (depth < 2 && there != "_G" && there != "shared")
                        next.emplace_back(hvalue(v), std::move(there));
                    return false;
                }))
                break;
        now = std::move(next);
    }
    if (!found.empty())
        remember(table, found);
    return found;
}

// by LeakD - leakd.fr
std::string Libraries::holderOf(const Closure* function, std::string& key, uint64_t& holder) {
    lua_State* L = own_;
    std::string found;
    lua_getref(L, objects_);
    for (int i = 1; i <= kept_ && found.empty(); ++i) {
        lua_rawgeti(L, -1, i);
        if (lua_istable(L, -1))
            if (key = keyOf(hvalue(luaA_toobject(L, -1)), function, L); !key.empty()) {
                holder = log::identity(L, -1);
                found = names_[holder];
            }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return found;
}

void Libraries::nameFunctions(int value, const std::string& label, int level) {
    lua_State* L = own_;
    const TValue* o = luaA_toobject(L, value);
    if (!o)
        return;
    if (ttisfunction(o)) {
        if (clvalue(o)->isC || isLibrary(chunkOf(clvalue(o)->l.p)))
            return;
        Callback& c = callbacks_[log::identity(L, value)];
        if (!c.id)
            c.id = env_.nextCallbackId++;
        c.label = label;
    } else if (ttistable(o) && level < 2 && !names_.count(log::identity(L, value))) {
        const int table = lua_absindex(L, value);
        int n = 0;
        for (int it = 0; n < 64 && (it = lua_rawiter(L, table, it)) >= 0; lua_pop(L, 2), ++n)
            if (lua_isfunction(L, -1) || lua_istable(L, -1)) {
                const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
                const bool plain = key.empty() || key == "Callback" || key == "callback" || key == "Func" || key == "Function" || key == "func";
                nameFunctions(lua_gettop(L), plain ? label : label + "." + key.substr(0, 40), level + 1);
            }
        if (n == 64)
            lua_pop(L, 2);
    }
}

bool Libraries::holdsNamed(const log::Value& v, int level) const {
    return std::any_of(v.entries.list().begin(), v.entries.list().end(), [&](const auto& entry) {
        const log::Value& item = entry.second;
        return (item.type == log::Value::Type::Function && callbacks_.count(item.id)) ||
               (item.type == log::Value::Type::Table && (names_.count(item.id) || (level < 4 && holdsNamed(item, level + 1))));
    });
}

// leakd.fr
void Libraries::dress(log::Value& v, int level) const {
    if (v.type == log::Value::Type::Function) {
        if (const auto c = callbacks_.find(v.id); c != callbacks_.end())
            v.number = c->second.id;
    } else if (v.type == log::Value::Type::Table) {
        if (const auto known = names_.find(v.id); known != names_.end()) {
            v.text = known->second;
            v.entries.clear();
            v.truncated = false;
        } else if (level < 4 && !v.entries.empty() && holdsNamed(v, level)) {
            log::Entries::List list = v.entries.list();
            for (auto& [key, item] : list)
                dress(item, level + 1);
            v.entries = log::Entries(std::move(list));
        }
    }
}

void Libraries::opened(lua_State* L, size_t chunk, int first, int count) {
    if (!holdsFunctions(hvalue(L->base + first), L))
        return;
    Recording recording(env_);
    count = std::min(count, 8);
    for (int i = 0; i < count; ++i)
        pushObject(own_, L->base + first + i);
    pushObject(own_, L->ci->func);
    Chunk& c = chunks_[chunk];
    c.library = true;
    c.name = freshName(c.name.empty() ? "Library" : c.name);
    if (!names_.count(log::identity(own_, 1)))
        remember(1, c.name);
    log::Event e;
    e.kind = log::Kind::Library;
    e.seq = env_.nextSeq++;
    e.target = c.name;
    e.library = c.number;
    e.receiver = log::capture(own_, count + 1);
    for (int i = 1; i <= count; ++i) {
        log::Value& v = e.results.emplace_back(log::capture(own_, i));
        log::Entries::List holds;
        if (i == 1)
            holds = v.entries.list();
        dress(v, 0);
        for (auto& [key, item] : holds) {
            dress(item, 1);
            if (item.type == log::Value::Type::Table && !item.entries.empty()) {
                item.entries.clear();
                item.truncated = true;
            }
        }
        if (i == 1)
            v.entries = log::Entries(std::move(holds));
    }
    lua_settop(own_, 0);
    tell(L, std::move(e));
}

// by Prostone
void Libraries::called(lua_State* L, const Closure* function, int depth, int given) {
    const Proto* p = function->l.p;
    if (full_ || ++told_[p] > kMaxTold || ++all_ > kMaxAll) {
        if (told_[p] == kMaxTold + 1 || (all_ > kMaxAll && !std::exchange(full_, true))) {
            log::Event e;
            e.kind = log::Kind::Hint;
            e.message = "calls of the library's " + std::string(p->debugname ? getstr(p->debugname) : "functions") + " are not recorded any more: there were " + std::to_string(kMaxTold);
            tell(L, std::move(e));
        }
        return;
    }
    std::vector<log::Value> args;
    for (int i = 1; i <= given; ++i)
        args.push_back(log::capture(own_, i));
    log::Event e;
    e.kind = log::Kind::Library;
    e.library = chunks_[chunkOf(p)].number;
    std::string key, object;
    uint64_t holder = 0;
    bool method = false;
    if (given && lua_istable(own_, 1)) {
        key = keyOf(hvalue(luaA_toobject(own_, 1)), function, L);
        method = !key.empty();
        if (method) {
            object = pathOf(1);
            holder = log::identity(own_, 1);
        }
    }
    if (!method)
        object = holderOf(function, key, holder);
    if (key.empty() && p->debugname)
        key = getstr(p->debugname);
    const std::string kind = kindOf(key);
    const std::vector<log::Value> rest(args.begin() + (method && !args.empty() ? 1 : 0), args.end());
    const std::string title = titleOf(rest);
    std::string label = kind;
    if (!label.empty())
        label[0] = char(std::tolower(static_cast<unsigned char>(label[0])));
    if (!title.empty())
        label += " \"" + title + "\"";
    else if (!object.empty())
        label = object + (method ? ":" : ".") + key;
    for (int i = 1; i <= given; ++i)
        nameFunctions(i, label, 0);
    for (size_t i = method ? 1 : 0; i < args.size(); ++i) {
        e.args.push_back(std::move(args[i]));
        dress(e.args.back(), 0);
    }
    e.member = key.empty() ? "<unnamed>" : key;
    e.receiver.type = log::Value::Type::Table;
    e.receiver.id = holder;
    e.receiver.text = object;
    e.target = (object.empty() ? "<unnamed>" : object) + (method ? ":" : ".") + e.member;
    e.seq = env_.nextSeq++;
    Run run;
    run.L = L;
    run.depth = depth;
    run.function = function;
    run.seq = e.seq;
    run.scope = threadInfo(L).scope;
    run.target = e.target;
    run.member = e.member;
    run.made = words(title);
    std::string low = run.made, end = kind;
    for (std::string* s : {&low, &end})
        std::transform(s->begin(), s->end(), s->begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (!low.ends_with(end))
        run.made += kind;
    run.chunk = e.library;
    run.number = next();
    e.callbackId = run.number;
    tell(L, std::move(e));
    began(std::move(run));
}

// made by Prostone - leakd.fr
void Libraries::entered(lua_State* L, int frame) {
    Recording recording(env_);
    const Closure* function = clvalue(L->base_ci[frame].func);
    const int given = pushGiven(L, frame, own_);
    pushObject(own_, L->base_ci[frame].func);
    log::Event e;
    e.kind = log::Kind::Enter;
    e.receiver = log::capture(own_, -1);
    Callback& c = callbacks_[e.receiver.id];
    if (!c.id)
        c.id = env_.nextCallbackId++;
    e.callbackId = c.id;
    e.target = c.label;
    e.library = during(L, 0, threadInfo(L).scope);
    for (int i = 1; i <= given; ++i) {
        e.args.push_back(log::capture(own_, i));
        dress(e.args.back(), 0);
    }
    lua_settop(own_, 0);
    Run run;
    run.L = L;
    run.depth = frame;
    run.function = function;
    run.callback = c.id;
    run.number = e.library;
    tell(L, std::move(e));
    began(std::move(run));
}

void Libraries::close(lua_State* L, Run run, int first, int count, bool failed) {
    Recording recording(env_);
    log::Event e;
    if (run.callback) {
        e.kind = log::Kind::Leave;
        e.callbackId = run.callback;
        e.library = run.number;
        if (failed) {
            e.failed = true;
            e.message = "an error the library caught";
        }
    } else {
        e.kind = log::Kind::Return;
        e.seq = run.seq;
        e.target = run.target;
        e.member = run.member;
        e.callbackId = 0;
        e.library = run.chunk;
        e.failed = failed;
        if (failed)
            e.message = "an error passed through it";
    }
    count = std::min(count, 8);
    for (int i = 0; i < count; ++i)
        pushObject(own_, L->base + first + i);
    for (int i = 1; i <= count; ++i) {
        if (!run.callback && lua_istable(own_, i) && !names_.count(log::identity(own_, i)))
            remember(i, freshName(run.made));
        e.results.push_back(log::capture(own_, i));
        dress(e.results.back(), 0);
    }
    lua_settop(own_, 0);
    while (!e.results.empty() && e.results.back().type == log::Value::Type::Nil)
        e.results.pop_back();
    if (run.callback || failed || !e.results.empty())
        tell(L, std::move(e));
}

// LeakD Env Logger
uint16_t Libraries::during(const lua_State* L, size_t chunk, uint32_t scope) const {
    for (auto run = runs_.rbegin(); run != runs_.rend(); ++run)
        if (run->L == L)
            return run->number;
    if (const auto known = within_.find(scope); known != within_.end())
        return known->second;
    for (auto run = runs_.rbegin(); run != runs_.rend(); ++run)
        if (run->seq && run->scope == scope)
            return run->number;
    return chunks_[chunk].number;
}

void Libraries::happened(lua_State* L, log::Event& e) {
    if (telling_)
        return;
    if (e.kind == log::Kind::Load && pending_) {
        Chunk& c = chunks_[std::exchange(pending_, 0)];
        if (!e.args.empty())
            if (const std::string url = env_.log.downloadedFrom(e.args[0]); !url.empty())
                c.name = nameFrom(url);
    }
    if (threadInfo(L).internal)
        return;
    look(L);
    const CallInfo* now = luauFrom(L, L->ci);
    if (!now) {
        if (const auto known = within_.find(e.callbackId); e.callbackId && known != within_.end() && (e.kind == log::Kind::Enter || e.kind == log::Kind::Leave)) {
            e.library = known->second;
            if (e.kind == log::Kind::Enter && lua_gettop(L) > 0 && lua_isLfunction(L, 1) && !isLibrary(chunkOf(clvalue(luaA_toobject(L, 1))->l.p))) {
                pushObject(own_, luaA_toobject(L, 1));
                e.receiver = log::capture(own_, 1);
                lua_settop(own_, 0);
            }
        }
        return;
    }
    const size_t chunk = chunkOf(clvalue(now->func)->l.p);
    if (!isLibrary(chunk) && !names_.empty())
        for (std::vector<log::Value>* values : {&e.args, &e.results})
            for (log::Value& v : *values)
                if (v.type == log::Value::Type::Table)
                    dress(v, 0);
    if (!chunk || e.library || (chunks_[chunk].over && !chunks_[chunk].library))
        return;
    e.library = during(L, chunk, e.scope ? e.scope : threadInfo(L).scope);
    if (e.callbackId)
        within_[e.callbackId] = e.library;
}

// by LeakD
constinit thread_local Libraries *gLibraries = nullptr, *gWatched = nullptr;
namespace {
thread_local const Env* owner = nullptr;
}
void openLibraries(Env& env, lua_State* L) {
    if (owner == &env && gLibraries)
        return;
    delete std::exchange(gLibraries, new Libraries(env, L));
    owner = &env;
}
void closeLibraries(Env& env) {
    if (owner != &env)
        return;
    delete std::exchange(gLibraries, nullptr);
    gWatched = nullptr;
    owner = nullptr;
}

}
