// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/tags.h"
#include "datatypes/datatypes.h"
#include "lua.h"
#include "lualib.h"
#include <cstring>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace rbx::dt {

std::string fmt9(double v);
std::string fmt6(double v);
std::string fmtC(double v);

[[noreturn]] void rawError(lua_State* L, const std::string& message);
[[noreturn]] void castError(lua_State* L, int idx, const char* to);
[[noreturn]] void missingError(lua_State* L, int idx);
std::string typeOfName(lua_State* L, int idx);
std::string castName(lua_State* L, int idx);
std::optional<double> userIdOf(lua_State* L, int idx);

double numberOrZero(lua_State* L, int idx);
int32_t toInt32(double v);
int16_t toInt16(double v);
int64_t toInt64(double v);
double reflectNumber(lua_State* L, int idx, const char* type = "float");
std::string reflectString(lua_State* L, int idx);
std::string variantText(lua_State* L, int idx);
bool reflectBool(lua_State* L, int idx);
const api::EnumItem* strictEnum(lua_State* L, int idx, const char* enumName);
const api::EnumItem* looseEnum(lua_State* L, int idx, const char* enumName);
const api::EnumItem* itemOrValue(lua_State* L, int idx, const char* enumName);
const EnumValue* testEnumItem(lua_State* L, int idx);
void pushEnumItem(lua_State* L, const api::Enum* type, const api::EnumItem* item);
void pushEnumByValue(lua_State* L, const char* enumName, int value);
std::vector<Setting> catalogSettings(lua_State* L, int idx);
void pushEnumType(lua_State* L, const api::Enum* type);

template <class T>
T* newUD(lua_State* L, int tag) {
    void* mem = lua_newuserdatataggedwithmetatable(L, sizeof(T), tag);
    return new (mem) T();
}

// made by Prostone - leakd.fr
template <class T>
T& pushUD(lua_State* L, int tag, T value) {
    T* p = newUD<T>(L, tag);
    *p = std::move(value);
    return *p;
}

template <class T>
T* testUD(lua_State* L, int idx, int tag) {
    return static_cast<T*>(lua_touserdatatagged(L, idx, tag));
}

template <class T>
T& checkUD(lua_State* L, int idx, int tag, const char* typeName) {
    if (T* p = testUD<T>(L, idx, tag))
        return *p;
    luaL_typeerrorL(L, idx, typeName);
}

template <class T>
T& reflectUD(lua_State* L, int idx, int tag, const char* typeName) {
    if (T* p = testUD<T>(L, idx, tag))
        return *p;
    if (lua_isnoneornil(L, idx))
        missingError(L, idx);
    castError(L, idx, typeName);
}

const float* checkVector3(lua_State* L, int idx);
const float* reflectVector3(lua_State* L, int idx);
inline Vector3 toVec(const float* v) { return {v[0], v[1], v[2]}; }
inline void pushVec(lua_State* L, const Vector3& v) { lua_pushvector(L, v.x, v.y, v.z); }

void charge(lua_State* L, int udIdx, int slot, size_t bytes);
void openCharges(lua_State* L);

struct ContentData {
    Content value;
};

struct Member {
    const char* name;
    lua_CFunction fn;
};

// LeakD Env Logger
struct TypeDef {
    int tag = 0;
    const char* name = nullptr;
    std::span<const Member> props{};
    std::span<const Member> methods{};
    lua_CFunction eq = nullptr, add = nullptr, sub = nullptr, mul = nullptr, div = nullptr, idiv = nullptr, unm = nullptr;
    lua_CFunction tostring = nullptr;
    lua_CFunction newindex = nullptr;
    lua_Destructor dtor = nullptr;
    bool quoted = false;
    bool methodsUnknown = false;
};

void registerType(lua_State* L, const TypeDef& def);

[[noreturn]] void notAMember(lua_State* L, const TypeDef& def, std::string_view key);
std::string_view keyArg(lua_State* L, int idx);
std::string_view textKey(lua_State* L, int idx);

template <class T>
void destroyUD(lua_State*, void* p) {
    static_cast<T*>(p)->~T();
}

void beginLib(lua_State* L, std::span<const Member> functions);
void endLib(lua_State* L, int envIndex, const char* name);

void openVector3(lua_State* L, int env);
void openVector2(lua_State* L, int env);
void openCFrame(lua_State* L, int env);
void openColor3(lua_State* L, int env);
void openUDim(lua_State* L, int env);
void openSequences(lua_State* L, int env);
void openFont(lua_State* L, int env);
void openSpatial(lua_State* L, int env);
void openBrickColor(lua_State* L, int env);
void openTime(lua_State* L, int env);
void openRandom(lua_State* L, int env);
void openParams(lua_State* L, int env);
void openMisc(lua_State* L, int env);
void openEnums(lua_State* L, int env);
void openSharedTable(lua_State* L, int env);
void pushSharedTable(lua_State* L);
void pushSameSharedTable(lua_State* L, int idx);

// by LeakD
std::string brickColorName(uint16_t number);
bool brickColorExists(int number);

}
