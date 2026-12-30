// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include "lnumutils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace rbx::dt {

std::string formatNumber(double n) {
    char buf[LUAI_MAXNUM2STR];
    char* end = luai_num2str(buf, n);
    return std::string(buf, end);
}

static std::string printfG(const char* format, double v) {
    char buf[64];
    int n = std::snprintf(buf, sizeof(buf), format, v);
    return std::string(buf, n > 0 ? size_t(n) : 0);
}

std::string fmt9(double v) {
    if (std::isnan(v))
        return "NAN";
    if (std::isinf(v))
        return v > 0 ? "INF" : "-INF";
    return printfG("%.9g", v);
}

std::string fmt6(double v) {
    if (std::isnan(v))
        return "NAN";
    if (std::isinf(v))
        return v > 0 ? "INF" : "-INF";
    return printfG("%g", v);
}

std::string fmtC(double v) {
    if (std::isnan(v))
        return std::signbit(v) ? "-nan(ind)" : "nan";
    if (std::isinf(v))
        return v > 0 ? "inf" : "-inf";
    return printfG("%g", v);
}

// made by Prostone - leakd.fr
void rawError(lua_State* L, const std::string& message) {
    lua_rawcheckstack(L, 1);
    lua_pushlstring(L, message.data(), message.size());
    lua_error(L);
}

std::string typeOfName(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    int type = lua_type(L, idx);
    if (type == LUA_TNONE)
        return "nil";
    if ((type == LUA_TUSERDATA || type == LUA_TVECTOR) && lua_getmetatable(L, idx)) {
        lua_rawgetfield(L, -1, "__type");
        if (lua_type(L, -1) == LUA_TSTRING) {
            std::string name = lua_tostring(L, -1);
            lua_pop(L, 2);
            return name;
        }
        lua_pop(L, 2);
    }
    return lua_typename(L, type);
}

std::string castName(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
    case LUA_TNUMBER: return "double";
    case LUA_TSTRING: return "string";
    case LUA_TBOOLEAN: return "bool";
    case LUA_TFUNCTION: return "Function";
    case LUA_TBUFFER: return "buffer";
    case LUA_TVECTOR: return "Vector3";
    case LUA_TTABLE: {
        if (lua_objlen(L, idx) > 0)
            return "Array";
        int it = lua_rawiter(L, idx, 0);
        if (it < 0)
            return "Array";
        lua_pop(L, 2);
        return "Dictionary";
    }
    case LUA_TUSERDATA: {
        if (const EnumValue* e = testEnumItem(L, idx))
            return e->type->name;
        std::string name = typeOfName(L, idx);
        if (name == "CFrame")
            return "CoordinateFrame";
        if (name == "Rect")
            return "Rect2D";
        if (name == "RBXScriptSignal")
            return "EventInstance";
        if (name == "RBXScriptConnection")
            return "Connection";
        if (name == "userdata" || name == "Enum" || name == "Enums" || name == "RotationCurveKey")
            return "null";
        return name;
    }
    default: return "null";
    }
}

// LeakD Env Logger
void castError(lua_State* L, int idx, const char* to) {
    rawError(L, "Unable to cast " + castName(L, idx) + " to " + to);
}

void missingError(lua_State* L, int idx) {
    rawError(L, "Argument " + std::to_string(idx) + " missing or nil");
}

double numberOrZero(lua_State* L, int idx) {
    int ok = 0;
    double v = lua_tonumberx(L, idx, &ok);
    return ok ? v : 0.0;
}

int32_t toInt32(double v) {
    if (!(v > -2147483649.0 && v < 2147483648.0))
        return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(v);
}

int64_t toInt64(double v) { return v >= -9.2e18 && v <= 9.2e18 ? int64_t(v) : INT64_MIN; }
int16_t toInt16(double v) {
    return static_cast<int16_t>(toInt32(v));
}

double reflectNumber(lua_State* L, int idx, const char* type) {
    if (lua_isnoneornil(L, idx))
        missingError(L, idx);
    if (lua_isboolean(L, idx))
        return lua_toboolean(L, idx);
    int ok = 0;
    double v = lua_tonumberx(L, idx, &ok);
    if (!ok)
        castError(L, idx, type);
    return v;
}

std::string reflectString(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingError(L, idx);
    int type = lua_type(L, idx);
    if (type != LUA_TSTRING && type != LUA_TNUMBER)
        castError(L, idx, "string");
    lua_pushvalue(L, idx);
    size_t len = 0;
    const char* s = lua_tolstring(L, -1, &len);
    std::string out(s, len);
    lua_pop(L, 1);
    return out;
}

// by LeakD
std::string variantText(lua_State* L, int idx) {
    switch (lua_type(L, idx)) {
    case LUA_TSTRING: {
        size_t len = 0;
        const char* s = lua_tolstring(L, idx, &len);
        return std::string(s, len);
    }
    case LUA_TNUMBER: {
        const double v = lua_tonumber(L, idx);
        if (!std::isfinite(v))
            return formatNumber(v);
        return printfG("%.20g", v);
    }
    case LUA_TBOOLEAN: return lua_toboolean(L, idx) ? "true" : "false";
    case LUA_TTABLE: return "{}";
    case LUA_TFUNCTION: return "function";
    case LUA_TBUFFER: {
        size_t size = 0;
        lua_tobuffer(L, idx, &size);
        return "buffer { Size = " + std::to_string(size) + " }";
    }
    default: break;
    }
    if (lua_touserdatatagged(L, idx, kTagSharedTable))
        return "{SharedTable}";
    if (std::optional<Variant> v = toVariant(L, idx)) {
        if (std::holds_alternative<InstanceRef>(*v))
            return "Instance";
        if (const EnumValue* item = std::get_if<EnumValue>(&*v))
            return item->item->name;
        return toString(*v);
    }
    std::string name = castName(L, idx);
    if (name == "null")
        return "nil";
    if (name == "EventInstance" || name == "Connection")
        return name;
    size_t len = 0;
    const char* s = luaL_tolstring(L, idx, &len);
    std::string text(s, len);
    lua_pop(L, 1);
    return text;
}

bool reflectBool(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingError(L, idx);
    if (lua_isboolean(L, idx))
        return lua_toboolean(L, idx) != 0;
    int ok = 0;
    double v = lua_tonumberx(L, idx, &ok);
    if (!ok)
        castError(L, idx, "bool");
    return v != 0;
}

// Discord: prostone_hel - leakd.fr
const float* checkVector3(lua_State* L, int idx) {
    if (const float* v = lua_tovector(L, idx))
        return v;
    luaL_typeerrorL(L, idx, "Vector3");
}

const float* reflectVector3(lua_State* L, int idx) {
    if (const float* v = lua_tovector(L, idx))
        return v;
    if (lua_isnoneornil(L, idx))
        missingError(L, idx);
    castError(L, idx, "Vector3");
}

static char kChargeKey = 0;

void openCharges(lua_State* L) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "k");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kChargeKey);
}

void charge(lua_State* L, int udIdx, int slot, size_t bytes) {
    constexpr size_t kIgnored = 64;
    udIdx = lua_absindex(L, udIdx);
    lua_rawcheckstack(L, 4);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kChargeKey);
    lua_pushvalue(L, udIdx);
    lua_rawget(L, -2);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        if (bytes <= kIgnored) {
            lua_pop(L, 1);
            return;
        }
        lua_createtable(L, 0, 1);
        lua_pushvalue(L, udIdx);
        lua_pushvalue(L, -2);
        lua_rawset(L, -4);
    }
    if (bytes > kIgnored)
        lua_newbuffer(L, bytes);
    else
        lua_pushnil(L);
    lua_rawseti(L, -2, slot);
    lua_pop(L, 2);
}

// by LeakD - leakd.fr
std::string_view keyArg(lua_State* L, int idx) {
    if (lua_type(L, idx) != LUA_TSTRING)
        luaL_typeerrorL(L, idx, "string");
    size_t len = 0;
    const char* s = lua_tolstring(L, idx, &len);
    return std::string_view(s, len);
}

std::string_view textKey(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TNUMBER)
        lua_tolstring(L, idx, nullptr);
    return keyArg(L, idx);
}

void notAMember(lua_State* L, const TypeDef& def, std::string_view key) {
    std::string name(key);
    if (def.quoted)
        name = "'" + name + "'";
    rawError(L, name + " is not a valid member of " + def.name);
}

static const TypeDef& upvalueDef(lua_State* L) {
    return *static_cast<const TypeDef*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
}

static void checkSelf(lua_State* L, const TypeDef& def) {
    if (def.tag ? !lua_touserdatatagged(L, 1, def.tag) : !lua_isvector(L, 1))
        luaL_typeerrorL(L, 1, def.name);
}

static const Member* findMember(std::span<const Member> list, std::string_view key) {
    for (const Member& m : list)
        if (key == m.name)
            return &m;
    return nullptr;
}

static int typeIndex(lua_State* L) {
    const TypeDef& def = upvalueDef(L);
    checkSelf(L, def);
    std::string_view key = def.quoted ? textKey(L, 2) : keyArg(L, 2);
    if (const Member* prop = findMember(def.props, key)) {
        lua_settop(L, 1);
        return prop->fn(L);
    }
    if (const Member* method = findMember(def.methods, key)) {
        lua_pushcfunction(L, method->fn, method->name);
        return 1;
    }
    notAMember(L, def, key);
}

// leakd.fr
static int typeNamecall(lua_State* L) {
    const TypeDef& def = upvalueDef(L);
    checkSelf(L, def);
    const char* name = lua_namecallatom(L, nullptr);
    if (!name)
        luaL_error(L, "attempt to call a %s value", def.name);
    if (const Member* method = findMember(def.methods, name))
        return method->fn(L);
    notAMember(L, def, name);
}

static int typeNewIndex(lua_State* L) {
    const TypeDef& def = upvalueDef(L);
    checkSelf(L, def);
    std::string_view key = textKey(L, 2);
    std::string name(key);
    if (!def.tag)
        rawError(L, name + " cannot be assigned to");
    if (findMember(def.props, key))
        rawError(L, name + " member of " + def.name + " is read-only and cannot be assigned to");
    rawError(L, name + " is not a valid member of " + def.name);
}

static void setMeta(lua_State* L, const char* event, lua_CFunction fn) {
    if (!fn)
        return;
    lua_pushcfunction(L, fn, nullptr);
    lua_setfield(L, -2, event);
}

static void setDispatch(lua_State* L, const char* event, lua_CFunction fn, const TypeDef& def) {
    lua_pushlightuserdata(L, const_cast<TypeDef*>(&def));
    lua_pushcclosurek(L, fn, nullptr, 1, nullptr);
    lua_setfield(L, -2, event);
}

static int sameObject(lua_State* L) {
    lua_pushboolean(L, lua_rawequal(L, 1, 2));
    return 1;
}

static int typeName(lua_State* L) {
    lua_pushstring(L, upvalueDef(L).name);
    return 1;
}

// by Prostone
void registerType(lua_State* L, const TypeDef& def) {
    const auto some = {def.add, def.sub, def.mul, def.div, def.idiv, def.unm};
    lua_createtable(L, 0, 7 + int(std::count_if(some.begin(), some.end(), [](lua_CFunction fn) { return fn != nullptr; })));
    setDispatch(L, "__index", typeIndex, def);
    if (!def.methods.empty() || def.methodsUnknown)
        setDispatch(L, "__namecall", typeNamecall, def);
    if (def.newindex)
        setMeta(L, "__newindex", def.newindex);
    else
        setDispatch(L, "__newindex", typeNewIndex, def);
    setMeta(L, "__eq", def.eq || !def.tag ? def.eq : sameObject);
    setMeta(L, "__add", def.add);
    setMeta(L, "__sub", def.sub);
    setMeta(L, "__mul", def.mul);
    setMeta(L, "__div", def.div);
    setMeta(L, "__idiv", def.idiv);
    setMeta(L, "__unm", def.unm);
    if (def.tostring || !def.tag)
        setMeta(L, "__tostring", def.tostring);
    else
        setDispatch(L, "__tostring", typeName, def);
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_pushstring(L, def.name);
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    if (def.tag) {
        lua_setuserdatametatable(L, def.tag);
        if (def.dtor)
            lua_setuserdatadtor(L, def.tag, def.dtor);
    } else {
        lua_pushvector(L, 0, 0, 0);
        lua_insert(L, -2);
        lua_setmetatable(L, -2);
        lua_pop(L, 1);
    }
}

void beginLib(lua_State* L, std::span<const Member> functions) {
    lua_createtable(L, 0, int(functions.size()));
    for (const Member& m : functions) {
        lua_pushcfunction(L, m.fn, m.name);
        lua_setfield(L, -2, m.name);
    }
}

// made by Prostone - leakd.fr
void endLib(lua_State* L, int envIndex, const char* name) {
    lua_setreadonly(L, -1, true);
    lua_setfield(L, envIndex, name);
}

}
