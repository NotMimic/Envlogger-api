// LeakD Env Logger - by Prostone - leakd.fr
#include "core/log.h"

#include "api/api_db.h"
#include "core/hash_set.h"
#include "core/log_text.h"
#include "core/tags.h"
#include "core/text.h"
#include "core/types.h"
#include "core/whole_texts.h"
#include "datatypes/curve_types.h"
#include "datatypes/datatypes.h"
#include "engine/instance.h"
#include "engine/signal.h"

#include "lua.h"
#include "lapi.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <utility>

namespace rbx::log {
namespace {

constexpr size_t kStringBudget = 256 * 1024;
constexpr size_t kMinString = 256;
constexpr int kMaxTableDepth = 6;
constexpr size_t kMaxTableEntries = 256;
constexpr int kMaxPathDepth = 64;
constexpr size_t kMaxPath = 4096;
constexpr int kMaxDescribedPerValue = 32;
constexpr size_t kMaxSet = 64;

std::atomic<TableNamer> tableNamer{nullptr};
std::atomic<TableNamesStamp> tableNamesStamp{nullptr};
std::atomic<FunctionDescriber> functionDescriber{nullptr};
std::atomic<CaptureScope> captureScope{nullptr};

// LeakD Env Logger
struct Capturing {
    explicit Capturing(lua_State* L) : L(L), scope(captureScope) {
        if (scope) scope(L, true);
    }
    ~Capturing() {
        if (scope) scope(L, false);
    }
    lua_State* L;
    CaptureScope scope;
};

std::string_view className(const Instance& instance) { return instance.cls ? instance.cls->name : std::string_view(); }

bool isLocalPlayer(const Instance& parent, const Instance& child) {
    if (!parent.cls || parent.cls->name[0] != 'P' || className(parent) != "Players") return false;
    auto it = parent.properties.find(std::string_view("LocalPlayer"));
    if (it == parent.properties.end()) return false;
    const InstanceRef* local = std::get_if<InstanceRef>(&it->second);
    return local && local->get() == &child;
}

std::string instancePath(const Instance& leaf) {
    std::array<const Instance*, kMaxPathDepth> chain;
    chain[0] = &leaf;
    size_t depth = 1;
    for (InstanceRef p = leaf.parent.lock(); p && depth < chain.size(); p = p->parent.lock())
        chain[depth++] = p.get();
    size_t i = depth - 1;
    const Instance& root = *chain[i];
    std::string path;
    path.reserve(depth * 8 + 8);
    if (className(root) == "DataModel") {
        path = "game";
        if (i > 0 && className(*chain[i - 1]) == "Workspace") {
            path = "workspace";
            --i;
        } else if (i > 0 && chain[i - 1]->cls && (chain[i - 1]->cls->flags & api::kService)) {
            appendMember(path, chain[--i]->cls->name);
        }
    } else if (!root.parent.expired()) {
        path = "<...>";
        appendMember(path, root.name);
    } else {
        path = root.name.size() <= 256 && isIdentifier(root.name) ? root.name : "<" + quote(text::prefix(root.name, 256)) + ">";
    }
    while (i > 0 && path.size() < kMaxPath) {
        --i;
        if (isLocalPlayer(*chain[i + 1], *chain[i])) path += ".LocalPlayer";
        else appendMember(path, text::prefix(chain[i]->name, 256));
    }
    return path;
}

// by LeakD
char kIdentities;
char kNextIdentity;
char kSentinel;
constexpr uint64_t kFirstIdentity = uint64_t(1) << 48;

const TValue* inRegistry(lua_State* L, char& key) { return luaH_getp(hvalue(registry(L)), &key, 0); }

void push(lua_State* L, const TValue& o) {
    luaC_threadbarrier(L);
    luaA_pushvalue(L, &o);
}

uint64_t addressOf(const TValue& o) {
    if (ttisuserdata(&o)) return reinterpret_cast<uintptr_t>(uvalue(&o)->data);
    if (ttislightuserdata(&o)) return reinterpret_cast<uintptr_t>(pvalue(&o));
    return iscollectable(&o) ? reinterpret_cast<uintptr_t>(gcvalue(&o)) : 0;
}

uint64_t objectNumber(lua_State* L, const TValue& o) {
    const TValue* numbers = inRegistry(L, kIdentities);
    if (!ttistable(numbers)) return addressOf(o);
    if (const TValue* known = luaH_get(hvalue(numbers), &o); ttisnumber(known)) return static_cast<uint64_t>(nvalue(known));
    if (!lua_checkstack(L, 4)) return addressOf(o);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kIdentities);
    lua_rawgetp(L, -1, &kNextIdentity);
    uint64_t number = lua_isnumber(L, -1) ? static_cast<uint64_t>(lua_tonumber(L, -1)) : kFirstIdentity;
    lua_pop(L, 1);
    lua_pushnumber(L, static_cast<double>(number + 1));
    lua_rawsetp(L, -2, &kNextIdentity);
    push(L, o);
    lua_pushnumber(L, static_cast<double>(number));
    lua_rawset(L, -3);
    lua_pop(L, 1);
    return number;
}

int slotsOf(const LuaTable& t) { return t.sizearray + sizenode(&t); }
const TValue* slotOf(const LuaTable& t, int i) { return i < t.sizearray ? &t.array[i] : gval(gnode(&t, i - t.sizearray)); }

int lengthOf(LuaTable& t) {
    const int hint = t.lastfree;
    const int length = luaH_getn(&t);
    t.lastfree = hint;
    return length;
}

// Discord: prostone_hel - leakd.fr
struct Trace {
    struct Part {
        LuaTable* table;
        const TValue* array;
        const LuaNode* node;
        const LuaTable* metatable;
        int slots, looked;
        int length;
        size_t at;
    };
    struct Loose {
        TValue object;
        const Value* was;
    };
    std::vector<Part> parts;
    std::vector<char> bytes;
    std::vector<std::pair<const Closure*, const TString*>> functions;
    std::vector<Loose> loose;

    static constexpr size_t kMostChanged = 16;
    static bool plain(const TValue& o) { return ttisnumber(&o) || ttisboolean(&o) || ttisvector(&o); }
    void took(const std::vector<int>& changed) {
        const Part& p = parts.back();
        const LuaTable& t = *p.table;
        const int array = std::min(p.looked, t.sizearray);
        for (const int i : changed)
            if (i < array) std::memcpy(bytes.data() + p.at + size_t(i) * sizeof(TValue), &t.array[i], sizeof(TValue));
            else std::memcpy(bytes.data() + p.at + size_t(array) * sizeof(TValue) + size_t(i - array) * sizeof(LuaNode), &t.node[i - array], sizeof(LuaNode));
    }

    static const TString* nameOf(const Closure& f) { return f.isC ? f.c.debugname : f.l.p->debugname; }

    void add(LuaTable& t, int looked, int length) {
        const int array = std::min(looked, t.sizearray), hash = looked - array;
        parts.push_back({&t, t.array, t.node, t.metatable, slotsOf(t), looked, length, bytes.size()});
        const size_t first = size_t(array) * sizeof(TValue), second = size_t(hash) * sizeof(LuaNode), at = bytes.size();
        bytes.resize(at + first + second);
        if (first) std::memcpy(bytes.data() + at, t.array, first);
        if (second) std::memcpy(bytes.data() + at + first, t.node, second);
    }

    bool holds(std::vector<int>* changed = nullptr) const {
        for (const Part& p : parts) {
            LuaTable& t = *p.table;
            if (t.array != p.array || t.node != p.node || t.metatable != p.metatable || slotsOf(t) != p.slots) return false;
            const int array = std::min(p.looked, t.sizearray), hash = p.looked - array;
            const size_t first = size_t(array) * sizeof(TValue);
            const char* const was = bytes.data() + p.at;
            if (!(first && std::memcmp(was, t.array, first) != 0) && !(hash && std::memcmp(was + first, t.node, size_t(hash) * sizeof(LuaNode)) != 0)) {
                if (p.length >= 0 && lengthOf(t) != p.length) return false;
                continue;
            }
            if (!changed || p.length >= 0) return false;
            for (int i = 0; i < p.looked; ++i) {
                const bool listed = i < array;
                const char* const before = listed ? was + size_t(i) * sizeof(TValue) : was + first + size_t(i - array) * sizeof(LuaNode);
                const void* const now = listed ? static_cast<const void*>(&t.array[i]) : &t.node[i - array];
                if (std::memcmp(before, now, listed ? sizeof(TValue) : sizeof(LuaNode)) == 0) continue;
                LuaNode node;
                TValue value;
                if (listed) {
                    std::memcpy(&value, before, sizeof value);
                } else {
                    std::memcpy(&node, before, sizeof node);
                    if (std::memcmp(&node.key, &t.node[i - array].key, sizeof node.key) != 0) return false;
                    value = node.val;
                }
                if (!plain(value) || !plain(*slotOf(t, i)) || changed->size() >= kMostChanged) return false;
                changed->push_back(i);
            }
        }
        for (const auto& [function, name] : functions)
            if (nameOf(*function) != name) return false;
        return true;
    }
};

// by LeakD - leakd.fr
struct Known {
    uint64_t id = 0, collections = 0, names = 0, used = 0;
    Trace trace;
    Entries entries;
    bool truncated = false;
    int changes = 0, rest = 0;
};

struct Recurring {
    static constexpr size_t kKept = 32;
    static constexpr size_t kWorth = 8;
    static constexpr size_t kMostBytes = 1 << 18;
    static constexpr int kChanges = 8, kRest = 64;

    uint64_t collections = 0, uses = 0;
    std::unordered_map<const LuaTable*, Known> tables;
    std::array<std::pair<const LuaTable*, uint64_t>, 256> met{};
    HashSet described;
    std::array<std::pair<uint64_t, Entries>, 32> settings;

    bool seen(const LuaTable* t, uint64_t id) {
        auto& place = met[(reinterpret_cast<uintptr_t>(t) >> 4) % met.size()];
        const bool before = place.first == t && place.second == id;
        place = {t, id};
        return before;
    }

    Known& keep(const LuaTable* t) {
        if (tables.size() >= kKept && !tables.count(t))
            tables.erase(std::min_element(tables.begin(), tables.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
        return tables[t];
    }
};
thread_local Recurring recurring;

uint64_t collections(lua_State* L) {
    const TValue* sentinel = inRegistry(L, kSentinel);
    if (!ttistable(sentinel)) return 0;
    const LuaTable* weak = hvalue(sentinel);
    if (weak->sizearray > 0 && !ttisnil(&weak->array[0])) return recurring.collections;
    if (!lua_checkstack(L, 3)) return 0;
    const int category = L->activememcat;
    lua_setmemcat(L, weak->memcat);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kSentinel);
    lua_newtable(L);
    lua_rawseti(L, -2, 1);
    lua_pop(L, 1);
    lua_setmemcat(L, category);
    return ++recurring.collections;
}

// leakd.fr
void keepAll(Value& v, std::string_view text) {
    v.recipe = stringRecipe(text);
    if (v.recipe.empty()) v.whole = whole::keep(text);
}

struct Capturer {
    lua_State* L;
    size_t entries = kMaxTotalEntries;
    size_t budget = std::max(kStringBudget, 2 * stringLimit.load());
    std::array<const LuaTable*, kMaxTableDepth> open{};
    int opened = 0;
    int describe = 0;
    bool numbered = true;
    Trace* trace = nullptr;

    Value value(int idx) {
        Value v;
        if (const TValue* o = luaA_toobject(L, idx)) fill(v, *o, 0);
        else v.text = "nil";
        return v;
    }

    void fill(Value& v, const TValue o, int depth) {
        switch (ttype(&o)) {
        case LUA_TNIL: v.text = "nil"; break;
        case LUA_TBOOLEAN:
            v.type = Value::Type::Boolean;
            v.number = bvalue(&o) != 0;
            v.text = v.number != 0 ? "true" : "false";
            break;
        case LUA_TNUMBER:
            v.type = Value::Type::Number;
            v.number = nvalue(&o);
            v.text = numberText(v.number);
            break;
        case LUA_TVECTOR: {
            const float* p = vvalue(&o);
            v.type = Value::Type::Vector;
            v.text = dt::repr(Variant(Vector3{p[0], p[1], p[2]}));
            break;
        }
        case LUA_TSTRING:
            v.type = Value::Type::String;
            bytes(v, getstr(tsvalue(&o)), tsvalue(&o)->len);
            v.text = quote(v.str);
            break;
        case LUA_TBUFFER:
            v.type = Value::Type::Buffer;
            v.id = identity(o);
            bytes(v, bufvalue(&o)->data, bufvalue(&o)->len);
            v.text = bufferText(v.str);
            if (trace) trace->loose.push_back({o, &v});
            break;
        case LUA_TTABLE: table(v, o, depth); break;
        case LUA_TFUNCTION: {
            const Closure& f = *clvalue(&o);
            const TString* name = Trace::nameOf(f);
            v.type = Value::Type::Function;
            v.id = identity(o);
            if (name) v.text = text::prefix(static_cast<const char*>(getstr(name)), 256);
            v.closure = !f.isC;
            if (trace) trace->functions.emplace_back(&f, name);
            if (describe > 0 && v.closure)
                if (FunctionDescriber describer = functionDescriber; describer && lua_checkstack(L, 1) && firstDescription(v.id)) {
                    --describe;
                    push(L, o);
                    describer(L, lua_gettop(L), v);
                    lua_pop(L, 1);
                }
            break;
        }
        case LUA_TTHREAD:
            v.type = Value::Type::Thread;
            v.id = identity(o);
            v.text = "thread";
            break;
        case LUA_TUSERDATA:
            userdata(v, o);
            if (const int tag = uvalue(&o)->tag; trace && (tag < kTagEnumItem || tag > kTagTweenInfo))
                trace->loose.push_back({o, &v});
            break;
        default:
            v.type = Value::Type::Userdata;
            v.id = identity(o);
            v.text = lua_typename(L, ttype(&o));
            break;
        }
    }

// by Prostone
    uint64_t identity(const TValue& o) const { return numbered ? objectNumber(L, o) : 0; }

    void bytes(Value& v, const char* data, size_t size) {
        size_t n = std::min(size, std::max(kMinString, std::min(stringLimit.load(), budget)));
        budget -= std::min(budget, n);
        v.str.assign(data, n);
        v.length = size;
        v.truncated = n < size;
        if (v.truncated) keepAll(v, {data, size});
    }

    static void repeatedNesting(Value& v, const LuaTable* at) {
        int levels = 0, width = 0;
        bool alike = true;
        while (alike && levels <= kMaxLevels) {
            int entries = 0;
            const LuaTable* child = nullptr;
            for (int i = 0, all = slotsOf(*at); alike && i < all; ++i) {
                const TValue* item = slotOf(*at, i);
                if (ttisnil(item)) continue;
                ++entries;
                const LuaNode* node = i < at->sizearray ? nullptr : gnode(at, i - at->sizearray);
                const double key = !node ? i + 1 : node->key.tt == LUA_TNUMBER ? node->key.value.n : 0;
                alike = entries <= kMaxWidth && key == entries && ttistable(item) && (!child || hvalue(item) == child);
                if (alike) child = hvalue(item);
            }
            if (!entries) break;
            alike = alike && (!width || width == entries) && !at->metatable;
            width = entries;
            ++levels;
            at = child;
        }
        if (alike && levels > kMaxTableDepth && levels <= kMaxLevels) {
            v.levels = levels;
            v.width = width;
        }
    }

    void table(Value& v, const TValue& o, int depth) {
        LuaTable& t = *hvalue(&o);
        v.type = Value::Type::Table;
        v.id = identity(o);
        const int length = lengthOf(t);
        v.length = static_cast<size_t>(length);
        const bool room = lua_checkstack(L, 4) != 0;
        if (TableNamer namer = tableNamer; namer && room) {
            push(L, o);
            if (const char* known = namer(L, lua_gettop(L))) v.text = known;
            lua_pop(L, 1);
        }
        if (std::find(open.begin(), open.begin() + opened, &t) != open.begin() + opened) {
            if (v.text.empty()) v.text = "<cycle>";
            v.truncated = true;
            return;
        }
        if (depth == 0) repeatedNesting(v, &t);
        if (!room) {
            v.truncated = true;
            return;
        }
        if (depth == 0 && t.metatable) {
            push(L, o);
            lua_getmetatable(L, -1);
            lua_rawgetfield(L, -1, "__tostring");
            v.stringable = !lua_isnil(L, -1);
            lua_pop(L, 3);
        }
        if (depth == 0 && numbered && !describe) known(v, t);
        else contents(v, t, depth, length);
    }

// made by Prostone - leakd.fr
    void contents(Value& v, LuaTable& t, int depth, int length) {
        const int all = slotsOf(t);
        int at = 0;
        if (depth >= kMaxTableDepth) {
            while (at < all && ttisnil(slotOf(t, at))) ++at;
            v.truncated = at < all;
        } else {
            const size_t most = std::min(kMaxTableEntries, entries);
            size_t count = 0;
            for (int i = 0; i < all && count < most; ++i) count += !ttisnil(slotOf(t, i));
            Entries::List list;
            list.reserve(count);
            open[opened++] = &t;
            for (; at < all; ++at) {
                const TValue* item = slotOf(t, at);
                if (ttisnil(item)) continue;
                if (list.size() == kMaxTableEntries || entries == 0) {
                    v.truncated = true;
                    break;
                }
                --entries;
                auto& [key, contained] = list.emplace_back();
                TValue name;
                if (at < t.sizearray) setnvalue(&name, double(at + 1))
                else getnodekey(L, &name, gnode(&t, at - t.sizearray))
                fill(key, name, depth + 1);
                fill(contained, *item, depth + 1);
            }
            --opened;
            v.entries = std::move(list);
        }
        if (trace) trace->add(t, std::min(at + 1, all), depth ? length : -1);
    }

    void known(Value& v, LuaTable& t) {
        const uint64_t collected = collections(L);
        const TableNamesStamp stamp = tableNamesStamp;
        const uint64_t names = stamp ? stamp(L) : 0;
        auto found = collected ? recurring.tables.find(&t) : recurring.tables.end();
        if (found != recurring.tables.end() && found->second.id != v.id) {
            recurring.tables.erase(found);
            found = recurring.tables.end();
        }
        if (found != recurring.tables.end()) {
            Known& k = found->second;
            k.used = ++recurring.uses;
            if (k.rest) {
                --k.rest;
                return contents(v, t, 0, 0);
            }
            changed_.clear();
            if (k.collections == collected && k.names == names && k.trace.holds(&changed_) && sameLoose(k.trace)) {
                if (!changed_.empty()) bring(k, t);
                k.changes = 0;
                v.entries = k.entries;
                v.truncated = k.truncated;
                return;
            }
        } else if (!collected || !recurring.seen(&t, v.id)) {
            return contents(v, t, 0, 0);
        }
        Trace now;
        trace = &now;
        contents(v, t, 0, 0);
        trace = nullptr;
        const bool before = found != recurring.tables.end();
        if (!before && (kMaxTotalEntries - entries < Recurring::kWorth || now.bytes.size() > Recurring::kMostBytes)) return;
        Known& k = recurring.keep(&t);
        if (before && k.truncated == v.truncated && sameEntries(k.entries, v.entries)) {
            size_t next = 0;
            relocate(v.entries, k.entries, now.loose, next);
            v.entries = k.entries;
            k.changes = 0;
        } else {
            if (Entries::Held* held = v.entries.held()) held->recurring = true, held->words = 0;
            if (++k.changes > Recurring::kChanges) {
                k.rest = Recurring::kRest;
                k.changes = 0;
            }
            k.entries = v.entries;
        }
        k.id = v.id;
        k.collections = collected;
        k.names = names;
        k.used = ++recurring.uses;
        k.truncated = v.truncated;
        k.trace = std::move(now);
    }

// LeakD Env Logger
    void bring(Known& k, LuaTable& t) {
        Entries::Held* held = k.entries.held();
        if (held->uses.load(std::memory_order_acquire) > 1) {
            Entries own{Entries::List(held->list)};
            own.held()->recurring = true;
            own.held()->words = held->words;
            own.held()->noted = held->noted;
            size_t next = 0;
            relocate(k.entries, own, k.trace.loose, next);
            k.entries = std::move(own);
            held = k.entries.held();
        } else {
            held->settled = false;
            held->settledAs = Entries();
            held->logger = held->seq = 0;
            held->bytes = held->longest = 0;
        }
        size_t at = 0;
        int i = 0;
        for (const int place : changed_) {
            for (; i < place; ++i) at += !ttisnil(slotOf(t, i));
            Value now;
            fill(now, *slotOf(t, place), 1);
            Value& was = held->list[at].second;
            if (was.type != Value::Type::Number || now.type != Value::Type::Number) held->words = 0;
            was = std::move(now);
        }
        k.trace.took(changed_);
    }
    static inline thread_local std::vector<int> changed_;

    bool sameLoose(const Trace& known) {
        for (const auto& [object, was] : known.loose) {
            if (ttisbuffer(&object)) {
                const Buffer& b = *bufvalue(&object);
                if (was->truncated || b.len != was->length || std::memcmp(b.data, was->str.data(), was->str.size()) != 0) return false;
                continue;
            }
            Value now;
            userdata(now, object);
            if (!alike(now, *was)) return false;
        }
        return true;
    }

// by LeakD
    static void relocate(const Entries& from, const Entries& to, std::vector<Trace::Loose>& loose, size_t& next) {
        for (size_t i = 0; i < from.size(); ++i)
            for (auto part : {&Entries::Pair::first, &Entries::Pair::second}) {
                const Value &was = from[i].*part, &is = to[i].*part;
                if (next < loose.size() && loose[next].was == &was) loose[next++].was = &is;
                else relocate(was.entries, is.entries, loose, next);
            }
    }

    static bool sameEntries(const Entries& a, const Entries& b) {
        const Entries::List &x = a.list(), &y = b.list();
        return a.held() == b.held() ||
               std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const auto& p, const auto& q) { return alike(p.first, q.first) && alike(p.second, q.second); });
    }

    void userdata(Value& v, const TValue& o) {
        if (!lua_checkstack(L, 4)) {
            v.type = Value::Type::Userdata;
            v.id = identity(o);
            return;
        }
        push(L, o);
        userdata(v, lua_gettop(L), o);
        lua_pop(L, 1);
    }

    void userdata(Value& v, int idx, const TValue& o) {
        if (InstanceRef instance = toInstance(L, idx)) {
            v.type = Value::Type::Instance;
            v.id = instance->id;
            v.str = className(*instance);
            v.text = instancePath(*instance);
        } else if (SignalRef signal = toSignal(L, idx)) {
            v.type = Value::Type::Signal;
            v.id = reinterpret_cast<uintptr_t>(signal.get());
            if (InstanceRef owner = signal->owner.lock()) {
                v.text = instancePath(*owner);
                appendMember(v.text, signal->name);
            } else {
                v.text = signal->name;
            }
        } else if (std::optional<Variant> variant = dt::toVariant(L, idx)) {
            v.type = Value::Type::Datatype;
            const Content* content = std::get_if<Content>(&*variant);
            const InstanceHandle* handle = std::get_if<InstanceHandle>(&*variant);
            if (const InstanceRef held = content ? content->object : handle ? handle->instance.lock() : nullptr) {
                Value object;
                object.type = Value::Type::Instance;
                object.id = held->id;
                object.str = className(*held);
                object.text = instancePath(*held);
                if (handle) {
                    v.text = "InstanceHandle.new(" + object.text + ")";
                } else if (content->sourceType == 2) {
                    v.text = "Content.fromObject(" + object.text + ")";
                } else {
                    v.text = "Content(Opaque)";
                    v.id = object.id;
                }
                v.entries.emplace_back(Value{}, std::move(object));
                return;
            }
            v.text = dt::repr(*variant);
        } else if (std::string set = dt::capabilitiesRepr(L, idx); !set.empty()) {
            v.type = Value::Type::Datatype;
            v.text = std::move(set);
        } else if (std::string made = dt::curveTypeRepr(L, idx); !made.empty()) {
            v.type = Value::Type::Datatype;
            v.text = std::move(made);
        } else if (lua_userdatatag(L, idx) == kTagEnums) {
            v.type = Value::Type::Datatype;
            v.text = "Enum";
        } else if (lua_userdatatag(L, idx) == kTagEnum) {
            v.type = Value::Type::Datatype;
            v.text = std::string("Enum.") + (*static_cast<const api::Enum* const*>(lua_touserdata(L, idx)))->name;
        } else {
            v.type = Value::Type::Userdata;
            v.id = identity(o);
            v.text = userdataType(idx);
            settings(v, idx);
        }
    }

// Discord: prostone_hel - leakd.fr
    void settings(Value& v, int idx) {
        const std::vector<dt::Setting> set = dt::settings(L, idx);
        if (set.empty()) return;
        auto item = [](std::string text) {
            Value value;
            value.type = Value::Type::Datatype;
            value.text = std::move(text);
            return value;
        };
        auto number = [](double n) {
            Value value;
            value.type = Value::Type::Number;
            value.number = n;
            value.text = numberText(n);
            return value;
        };
        Entries::List list;
        for (const dt::Setting& s : set) {
            Value value;
            switch (s.kind) {
            case dt::Setting::Kind::Flag:
                value.type = Value::Type::Boolean;
                value.number = s.number;
                value.text = s.number != 0 ? "true" : "false";
                break;
            case dt::Setting::Kind::Number: value = number(s.number); break;
            case dt::Setting::Kind::Text: value = captureString(s.text.data(), s.text.size()); break;
            case dt::Setting::Kind::Item: value = item(s.text); break;
            case dt::Setting::Kind::Items:
            case dt::Setting::Kind::Objects: {
                Entries::List inside;
                value.type = Value::Type::Table;
                for (const std::string& each : s.items) inside.emplace_back(number(double(inside.size() + 1)), item(each));
                value.length = s.objects ? s.objects->size() : inside.size();
                for (size_t i = 0; s.objects && i < std::min(s.objects->size(), kMaxSet); ++i)
                    if (const InstanceRef& object = (*s.objects)[i]) {
                        Value one;
                        one.type = Value::Type::Instance;
                        one.id = object->id;
                        one.str = className(*object);
                        one.text = instancePath(*object);
                        inside.emplace_back(number(double(inside.size() + 1)), std::move(one));
                    }
                value.truncated = s.objects && s.objects->size() > kMaxSet;
                value.entries = Entries(std::move(inside));
                break;
            }
            }
            list.emplace_back(captureString(s.name, std::strlen(s.name)), std::move(value));
        }
        v.entries = Entries(std::move(list));
        if (!v.id) return;
        auto& [id, kept] = recurring.settings[v.id % recurring.settings.size()];
        if (id == v.id && sameEntries(kept, v.entries)) {
            v.entries = kept;
            return;
        }
        if (Entries::Held* held = v.entries.held()) held->recurring = true, held->words = 0;
        id = v.id;
        kept = v.entries;
    }

// by LeakD - leakd.fr
    std::string userdataType(int idx) {
        std::string name = "userdata";
        int tag = lua_userdatatag(L, idx);
        if (tag == kTagWebSocket) return "WebSocket";
        if (tag == kTagRegex) return "RegexObject";
        if (tag < 0 || tag > LUA_UTAG_LIMIT || !lua_getmetatable(L, idx)) return name;
        lua_rawgetfield(L, -1, "__type");
        if (lua_type(L, -1) == LUA_TSTRING) name = text::prefix(lua_tostring(L, -1), 256);
        lua_pop(L, 2);
        return name;
    }
};

}

void setTableNamer(TableNamer namer, TableNamesStamp stamp) {
    tableNamer = namer;
    tableNamesStamp = stamp;
}

void setFunctionDescriber(FunctionDescriber describer) { functionDescriber = describer; }

void setCaptureScope(CaptureScope scope) { captureScope = scope; }

uint64_t identity(lua_State* L, int idx) {
    const TValue* o = luaA_toobject(L, idx);
    return o ? objectNumber(L, *o) : 0;
}

void openIdentities(lua_State* L) {
    for (const auto& [key, mode] : {std::pair{&kIdentities, "k"}, std::pair{&kSentinel, "v"}}) {
        lua_createtable(L, mode[0] == 'v', 0);
        lua_createtable(L, 0, 1);
        lua_pushstring(L, mode);
        lua_rawsetfield(L, -2, "__mode");
        lua_setmetatable(L, -2);
        lua_rawsetp(L, LUA_REGISTRYINDEX, key);
    }
    recurring.tables.clear();
    recurring.met = {};
    recurring.described = {};
    recurring.settings = {};
}

bool firstDescription(uint64_t function) { return recurring.described.insert(function); }

// leakd.fr
Value capture(lua_State* L, int idx) {
    Capturing capturing(L);
    return Capturer{L}.value(idx);
}

Value captureDescribed(lua_State* L, int idx) {
    Capturing capturing(L);
    Capturer capturer{L};
    capturer.describe = kMaxDescribedPerValue;
    return capturer.value(idx);
}

Value glance(lua_State* L, int idx) {
    Capturing capturing(L);
    Capturer capturer{L};
    capturer.numbered = false;
    return capturer.value(idx);
}

Value captureString(const char* data, size_t size) {
    Value v;
    v.type = Value::Type::String;
    v.str.assign(data ? data : "", data ? std::min(size, stringLimit.load()) : 0);
    v.length = size;
    v.truncated = v.str.size() < size;
    if (v.truncated && data) keepAll(v, {data, size});
    v.text = quote(v.str);
    return v;
}

}
