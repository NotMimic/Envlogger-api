// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace rbx::dt {

bool copyMisc(lua_State* L, int idx);
bool copyCurveType(lua_State* L, int idx);
bool copyShared(lua_State* L, int idx);

namespace {

constexpr int kMaxDepth = 149;
char kMapKey = 0;

void pushMap(lua_State* L, char* key) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, key);
}

bool isShared(lua_State* L, int idx) { return lua_touserdatatagged(L, idx, kTagSharedTable) != nullptr; }

void checkShared(lua_State* L, int idx) {
    if (!isShared(L, idx))
        luaL_typeerrorL(L, idx, "SharedTable");
}

void pushData(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    checkShared(L, idx);
    pushMap(L, &kMapKey);
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    lua_remove(L, -2);
}

void checkWritable(lua_State* L) {
    if (lua_getreadonly(L, -1))
        rawError(L, "SharedTable is frozen");
}

void checkKey(lua_State* L, int idx) {
    const int type = lua_type(L, idx);
    if (type != LUA_TSTRING && type != LUA_TNUMBER)
        luaL_error(L, "SharedTable keys can only be strings or numbers.");
    const double key = type == LUA_TNUMBER ? lua_tonumber(L, idx) : 0;
    if (!(key >= 0 && key < 4294967296.0 && key == std::floor(key)))
        luaL_error(L, "Numeric SharedTable keys must be nonnegative integers less than 2^32");
}

// by LeakD - leakd.fr
void wrapTop(lua_State* L) {
    lua_newuserdatataggedwithmetatable(L, 1, kTagSharedTable);
    pushMap(L, &kMapKey);
    lua_pushvalue(L, -2);
    lua_pushvalue(L, -4);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    lua_remove(L, -2);
}

void renewTop(lua_State* L) {
    const int at = lua_gettop(L);
    luaL_checkstack(L, 8, "SharedTable");
    if (lua_isbuffer(L, at)) {
        size_t length = 0;
        const void* from = lua_tobuffer(L, at, &length);
        void* to = lua_newbuffer(L, length);
        if (length)
            std::memcpy(to, from, length);
    } else if (lua_type(L, at) == LUA_TUSERDATA) {
        const std::optional<Variant> value = toVariant(L, at);
        if (value && !std::holds_alternative<EnumValue>(*value))
            push(L, *value);
        else if (value || !(copyShared(L, at) || copyMisc(L, at) || copyCurveType(L, at)))
            return;
    } else {
        return;
    }
    lua_remove(L, at);
}

void copyTable(lua_State* L, int idx, int depth);

void pushStored(lua_State* L, int idx, int depth) {
    idx = lua_absindex(L, idx);
    if (lua_istable(L, idx))
        return copyTable(L, idx, depth + 1);
    const std::string type = castName(L, idx);
    for (const char* refused : {"Function", "Instance", "EventInstance", "Connection", "Random", "DateTime", "Content",
             "RaycastParams", "PathWaypoint", "CatalogSearchParams", "FloatCurveKey", "User"})
        if (type == refused)
            rawError(L, type + "s can not be stored in a SharedTable");
    if (type == "null")
        lua_pushnil(L);
    else
        lua_pushvalue(L, idx);
    renewTop(L);
}

// leakd.fr
void copyTable(lua_State* L, int idx, int depth) {
    if (depth > kMaxDepth)
        rawError(L, "Max lua stack size reached");
    luaL_checkstack(L, 8, "SharedTable");
    idx = lua_absindex(L, idx);
    lua_newtable(L);
    for (int it = 0; (it = lua_rawiter(L, idx, it)) >= 0;) {
        int key = lua_gettop(L) - 1;
        checkKey(L, key);
        pushStored(L, key + 1, depth);
        lua_pushvalue(L, key);
        lua_insert(L, -2);
        lua_rawset(L, key - 1);
        lua_pop(L, 2);
    }
    wrapTop(L);
}

int create(lua_State* L) {
    if (lua_isnone(L, 1)) {
        lua_newtable(L);
        wrapTop(L);
    } else {
        luaL_checktype(L, 1, LUA_TTABLE);
        copyTable(L, 1, 0);
    }
    return 1;
}

int index(lua_State* L) {
    pushData(L, 1);
    checkKey(L, 2);
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    renewTop(L);
    return 1;
}

int newindex(lua_State* L) {
    pushData(L, 1);
    checkKey(L, 2);
    checkWritable(L);
    lua_pushvalue(L, 2);
    pushStored(L, 3, 0);
    lua_rawset(L, -3);
    return 0;
}

// by Prostone
int next(lua_State* L) {
    const int at = lua_tointeger(L, lua_upvalueindex(2));
    lua_rawgeti(L, lua_upvalueindex(1), at + 1);
    if (lua_isnil(L, -1))
        return 1;
    lua_pushinteger(L, at + 2);
    lua_replace(L, lua_upvalueindex(2));
    lua_rawgeti(L, lua_upvalueindex(1), at + 2);
    return 2;
}

struct Slot {
    int place;
    bool text;
    double number;
    uint64_t hash;
};

void walkTrie(Slot* first, Slot* last, int shift, std::vector<int>& walk) {
    if (shift >= 64) {
        for (; first != last; ++first)
            walk.push_back(first->place);
        return;
    }
    auto branch = [shift](const Slot& slot) { return slot.hash >> shift & 31; };
    std::sort(first, last, [&](const Slot& a, const Slot& b) { return branch(a) < branch(b); });
    for (bool alone : {true, false})
        for (Slot *from = first, *to; from != last; from = to) {
            to = std::find_if(from, last, [&](const Slot& slot) { return branch(slot) != branch(*from); });
            if (alone && to - from == 1)
                walk.push_back(from->place);
            else if (!alone && to - from > 1)
                walkTrie(from, to, shift + 5, walk);
        }
}

int iterate(lua_State* L) {
    checkShared(L, 1);
    lua_settop(L, 1);
    pushData(L, 1);
    lua_newtable(L);
    std::vector<Slot> slots;
    for (int it = 0; (it = lua_rawiter(L, 2, it)) >= 0;) {
        lua_pop(L, 1);
        Slot slot{int(slots.size()) + 1, lua_type(L, -1) == LUA_TSTRING, 0, 14695981039346656037ull};
        if (slot.text) {
            size_t length = 0;
            const char* text = lua_tolstring(L, -1, &length);
            for (size_t i = 0; i < length; ++i)
                slot.hash = (slot.hash ^ uint8_t(text[i])) * 1099511628211ull;
        } else {
            slot.number = lua_tonumber(L, -1);
        }
        slots.push_back(slot);
        lua_rawseti(L, 3, slot.place);
    }
    const auto texts = std::partition(slots.begin(), slots.end(), [](const Slot& slot) { return !slot.text; });
    std::sort(slots.begin(), texts, [](const Slot& a, const Slot& b) { return a.number < b.number; });
    std::vector<int> walk;
    for (auto slot = slots.begin(); slot != texts; ++slot)
        walk.push_back(slot->place);
    walkTrie(slots.data() + walk.size(), slots.data() + slots.size(), 0, walk);
    lua_newtable(L);
    int size = 0;
    for (int place : walk) {
        lua_rawgeti(L, 3, place);
        lua_pushvalue(L, -1);
        lua_rawseti(L, 4, ++size);
        lua_rawget(L, 2);
        renewTop(L);
        lua_rawseti(L, 4, ++size);
    }
    lua_pushinteger(L, 0);
    lua_pushcclosure(L, next, "next", 2);
    return 1;
}

// made by Prostone - leakd.fr
int size(lua_State* L) {
    pushData(L, 1);
    int count = 0;
    for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; ++count)
        lua_pop(L, 2);
    lua_pushinteger(L, count);
    return 1;
}

int clear(lua_State* L) {
    pushData(L, 1);
    checkWritable(L);
    lua_cleartable(L, -1);
    return 0;
}

void cloneShared(lua_State* L, int idx, bool deep, bool freeze, int depth) {
    if (depth > kMaxDepth)
        rawError(L, "Max lua stack size reached");
    luaL_checkstack(L, 8, "SharedTable");
    pushData(L, idx);
    int source = lua_gettop(L);
    lua_newtable(L);
    int copy = lua_gettop(L);
    for (int it = 0; (it = lua_rawiter(L, source, it)) >= 0;) {
        if (deep && isShared(L, -1)) {
            cloneShared(L, lua_gettop(L), deep, freeze, depth + 1);
            lua_replace(L, -2);
        }
        lua_rawset(L, copy);
    }
    if (freeze)
        lua_setreadonly(L, copy, true);
    wrapTop(L);
    lua_remove(L, source);
}

template <bool Freeze>
int clone(lua_State* L) {
    if (lua_gettop(L) >= 2)
        luaL_checktype(L, 2, LUA_TBOOLEAN);
    cloneShared(L, 1, lua_toboolean(L, 2) != 0, Freeze, 0);
    return 1;
}
int isFrozen(lua_State* L) {
    pushData(L, 1);
    lua_pushboolean(L, lua_getreadonly(L, -1));
    return 1;
}

// LeakD Env Logger
int increment(lua_State* L) {
    checkShared(L, 1);
    lua_settop(L, 3);
    pushData(L, 1);
    checkKey(L, 2);
    checkWritable(L);
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    if (lua_type(L, -1) != LUA_TNUMBER)
        rawError(L, "Unable to increment the value for key \"" + variantText(L, 2) + "\" because it " +
                        (lua_isnil(L, -1) ? "does not exist in the SharedTable." : "is not a number value."));
    double previous = lua_tonumber(L, -1);
    lua_pop(L, 1);
    if (lua_type(L, 3) != LUA_TNUMBER)
        rawError(L, "Variant cast failed");
    double delta = lua_tonumber(L, 3);
    lua_pushvalue(L, 2);
    lua_pushnumber(L, previous + delta);
    lua_rawset(L, -3);
    lua_pushnumber(L, previous);
    return 1;
}

int update(lua_State* L) {
    checkShared(L, 1);
    lua_settop(L, 3);
    pushData(L, 1);
    int data = lua_gettop(L);
    checkKey(L, 2);
    if (!lua_isfunction(L, 3))
        rawError(L, "Third argument to SharedTable::Update should be a function.");
    checkWritable(L);
    lua_pushvalue(L, 3);
    lua_pushvalue(L, 2);
    lua_rawget(L, data);
    renewTop(L);
    lua_call(L, 1, 1);
    int result = lua_gettop(L);
    lua_pushvalue(L, 2);
    pushStored(L, result, 0);
    lua_rawset(L, data);
    return 0;
}

int equal(lua_State* L) {
    pushData(L, 1);
    pushData(L, 2);
    lua_pushboolean(L, lua_rawequal(L, -1, -2));
    return 1;
}

// by LeakD
}

void pushSharedTable(lua_State* L) {
    lua_newtable(L);
    wrapTop(L);
}

void pushSameSharedTable(lua_State* L, int idx) {
    pushData(L, idx);
    wrapTop(L);
}

void openSharedTable(lua_State* L, int env) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "k");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kMapKey);

    lua_newtable(L);
    const std::pair<const char*, lua_CFunction> meta[] = {{"__index", index}, {"__newindex", newindex},
        {"__iter", iterate}, {"__eq", equal}};
    for (const auto& [event, fn] : meta) {
        lua_pushcfunction(L, fn, nullptr);
        lua_setfield(L, -2, event);
    }
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_pushliteral(L, "SharedTable");
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, kTagSharedTable);

    static const Member functions[] = {{"new", create}, {"clear", clear}, {"clone", clone<false>},
        {"cloneAndFreeze", clone<true>}, {"increment", increment}, {"isFrozen", isFrozen}, {"size", size},
        {"update", update}};
    beginLib(L, functions);
    endLib(L, env, "SharedTable");
}

bool copyShared(lua_State* L, int idx) {
    if (!isShared(L, idx))
        return false;
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 6);
    pushMap(L, &kMapKey);
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    wrapTop(L);
    return true;
}

// Discord: prostone_hel - leakd.fr
}
