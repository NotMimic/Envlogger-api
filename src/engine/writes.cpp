// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/env.h"
#include "engine/internal.h"

#include "lua.h"
#include "lualib.h"
#include "lapi.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace rbx {
namespace {

struct Watched {
    const char* prefix;
    const char* field;
};
constexpr Watched kWatched[] = {{"", nullptr}, {"_G.", "_G"}, {"shared.", "shared"}};

char kSentinelKey;

struct Snapshot {
    const LuaTable* table = nullptr;
    const TValue* array = nullptr;
    const LuaNode* node = nullptr;
    std::vector<char> bytes;

    static size_t arraySize(const LuaTable& t) { return size_t(t.sizearray) * sizeof(TValue); }
    static size_t nodeSize(const LuaTable& t) { return size_t(sizenode(&t)) * sizeof(LuaNode); }

    bool matches(const LuaTable& t) const {
        return table == &t && array == t.array && node == t.node && bytes.size() == arraySize(t) + nodeSize(t) &&
               (arraySize(t) == 0 || std::memcmp(bytes.data(), t.array, arraySize(t)) == 0) &&
               std::memcmp(bytes.data() + arraySize(t), t.node, nodeSize(t)) == 0;
    }

    void take(const LuaTable& t) {
        table = &t;
        array = t.array;
        node = t.node;
        bytes.resize(arraySize(t) + nodeSize(t));
        if (arraySize(t))
            std::memcpy(bytes.data(), t.array, arraySize(t));
        std::memcpy(bytes.data() + arraySize(t), t.node, nodeSize(t));
    }
};

// Discord: prostone_hel - leakd.fr
struct Id {
    int type = LUA_TNIL;
    uint64_t bits = 0;
    uint64_t more = 0;
    bool operator==(const Id&) const = default;
};
struct IdHash {
    size_t operator()(const Id& id) const {
        return std::hash<uint64_t>{}(id.bits * 0x9E3779B97F4A7C15ull ^ id.more ^ uint64_t(id.type));
    }
};

Id idOf(lua_State* L, int idx) {
    const TValue* o = luaA_toobject(L, idx);
    Id id;
    id.type = ttype(o);
    switch (id.type) {
    case LUA_TNIL: break;
    case LUA_TBOOLEAN: id.bits = bvalue(o) != 0; break;
    case LUA_TNUMBER: {
        double n = nvalue(o);
        std::memcpy(&id.bits, &n, sizeof n);
        break;
    }
    case LUA_TVECTOR: {
        const float* v = vvalue(o);
        std::memcpy(&id.bits, v, sizeof id.bits);
        std::memcpy(&id.more, v + 2, sizeof(float));
        break;
    }
    case LUA_TSTRING:
        id.bits = reinterpret_cast<uintptr_t>(tsvalue(o));
        id.more = uint64_t(tsvalue(o)->hash) << 32 | tsvalue(o)->len;
        break;
    default:
        id.bits = reinterpret_cast<uintptr_t>(lua_topointer(L, idx));
        id.more = log::identity(L, idx);
        break;
    }
    return id;
}

struct Entry {
    Id value;
    std::string name;
    uint64_t pass = 0;
};

// by LeakD - leakd.fr
struct Watch {
    Snapshot snapshot;
    std::unordered_map<Id, Entry, IdHash> entries;
    uint64_t pass = 0;
};

struct Snapshots {
    Watch of[std::size(kWatched)];
};

Snapshots& snapshots(Env& env) {
    if (!env.writeSnapshots)
        env.writeSnapshots = std::make_shared<Snapshots>();
    return *static_cast<Snapshots*>(env.writeSnapshots.get());
}

void pushWatched(lua_State* L, Env& env, const Watched& w) {
    lua_getref(L, env.genvRef);
    if (w.field) {
        lua_rawgetfield(L, -1, w.field);
        lua_remove(L, -2);
    }
}

std::string keyName(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TSTRING) {
        size_t len = 0;
        const char* s = lua_tolstring(L, idx, &len);
        return std::string(s, len < 200 ? len : 200);
    }
    return "[" + log::capture(L, idx).text + "]";
}

void report(lua_State* L, const std::string& target, int valueIdx) {
    log::Event e;
    e.kind = log::Kind::Set;
    e.seq = envOf(L).nextSeq++;
    e.target = target;
    e.member = target;
    e.args.push_back(log::capture(L, valueIdx));
    logEvent(L, std::move(e));
}

bool diffPlaces(lua_State* L, Watch& watch, const LuaTable& t, const char* prefix, bool silent) {
    Snapshot& was = watch.snapshot;
    if (was.table != &t || was.array != t.array || was.node != t.node || was.bytes.size() != Snapshot::arraySize(t) + Snapshot::nodeSize(t))
        return false;
    constexpr size_t kMost = 32;
    TValue keys[kMost], values[kMost];
    size_t count = 0;
    const auto add = [&](const TValue& key, const TValue& before, const TValue& now) {
        if (ttisnil(&before) || ttisnil(&now) || count == kMost)
            return false;
        keys[count] = key;
        values[count++] = now;
        return true;
    };
    for (int i = 0; i < t.sizearray; ++i) {
        TValue before, key;
        std::memcpy(&before, was.bytes.data() + size_t(i) * sizeof(TValue), sizeof before);
        if (std::memcmp(&before, &t.array[i], sizeof before) == 0)
            continue;
        setnvalue(&key, double(i + 1));
        if (!add(key, before, t.array[i]))
            return false;
    }
    const char* const nodes = was.bytes.data() + Snapshot::arraySize(t);
    for (int i = 0; i < sizenode(&t); ++i) {
        LuaNode before;
        std::memcpy(&before, nodes + size_t(i) * sizeof(LuaNode), sizeof before);
        const LuaNode& now = t.node[i];
        if (std::memcmp(&before, &now, sizeof before) == 0)
            continue;
        TValue key;
        getnodekey(L, &key, &now);
        if (std::memcmp(&before.key, &now.key, sizeof before.key) != 0 || !add(key, before.val, now.val))
            return false;
    }
    for (size_t i = 0; i < count; ++i) {
        luaA_pushvalue(L, &keys[i]);
        const auto known = watch.entries.find(idOf(L, -1));
        lua_pop(L, 1);
        if (known == watch.entries.end() || known->second.pass != watch.pass)
            return false;
    }
    for (size_t i = 0; i < count; ++i) {
        luaA_pushvalue(L, &keys[i]);
        luaA_pushvalue(L, &values[i]);
        Entry& entry = watch.entries.find(idOf(L, -2))->second;
        const Id now = idOf(L, -1);
        if (!(entry.value == now)) {
            entry.value = now;
            if (!silent)
                report(L, prefix + entry.name, lua_gettop(L));
        }
        lua_pop(L, 2);
    }
    return true;
}

// leakd.fr
void diff(lua_State* L, int current, Watch& watch, const char* prefix, bool silent) {
    ++watch.pass;
    size_t present = 0;
    for (int it = 0; (it = lua_rawiter(L, current, it)) >= 0; lua_pop(L, 2)) {
        ++present;
        int value = lua_gettop(L), key = value - 1;
        Entry& entry = watch.entries[idOf(L, key)];
        Id now = idOf(L, value);
        if (!entry.pass)
            entry.name = keyName(L, key);
        if (!(entry.value == now)) {
            entry.value = now;
            if (!silent)
                report(L, prefix + entry.name, value);
        }
        entry.pass = watch.pass;
    }
    if (present == watch.entries.size())
        return;
    std::vector<std::string> gone;
    std::erase_if(watch.entries, [&](const auto& entry) {
        if (entry.second.pass == watch.pass)
            return false;
        gone.push_back(entry.second.name);
        return true;
    });
    std::sort(gone.begin(), gone.end());
    if (silent)
        return;
    lua_pushnil(L);
    for (const std::string& name : gone)
        report(L, prefix + name, lua_gettop(L));
    lua_pop(L, 1);
}

bool collected(lua_State* L) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kSentinelKey);
    lua_rawgeti(L, -1, 1);
    bool gone = lua_isnil(L, -1);
    lua_pop(L, 1);
    if (gone) {
        int category = L->activememcat;
        lua_setmemcat(L, kInternalMemcat);
        lua_newtable(L);
        lua_rawseti(L, -2, 1);
        lua_setmemcat(L, category);
    }
    lua_pop(L, 1);
    return gone;
}

// by Prostone
void compare(lua_State* L, bool silent) {
    Env& env = envOf(L);
    if (!env.log.enabled || !env.genvRef || !env.writeSnapshots || !lua_checkstack(L, 16))
        return;
    int top = lua_gettop(L);
    bool stale = collected(L);
    int n = 0;
    for (const Watched& w : kWatched) {
        Watch& watch = snapshots(env).of[n++];
        pushWatched(L, env, w);
        if (lua_istable(L, -1)) {
            const LuaTable& table = *static_cast<const LuaTable*>(lua_topointer(L, -1));
            if (stale || !watch.snapshot.matches(table)) {
                if (stale || !diffPlaces(L, watch, table, w.prefix, silent))
                    diff(L, lua_gettop(L), watch, w.prefix, silent);
                watch.snapshot.take(table);
            }
        }
        lua_settop(L, top);
    }
}

}

void startWriteTracking(Env& env) {
    if (!env.log.enabled)
        return;
    lua_State* L = env.L;
    lua_setmemcat(L, kInternalMemcat);
    lua_createtable(L, 1, 0);
    lua_createtable(L, 0, 1);
    lua_pushliteral(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kSentinelKey);
    lua_setmemcat(L, 0);
    snapshots(env);
    compare(L, true);
}

void (*metatableWrites)(lua_State* L) = nullptr;

void trackWrites(lua_State* L) {
    compare(L, false);
    if (metatableWrites)
        metatableWrites(L);
}

// made by Prostone - leakd.fr
}
