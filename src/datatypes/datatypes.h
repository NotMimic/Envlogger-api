// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include "core/types.h"
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace rbx::dt {

void open(lua_State* L);

void push(lua_State* L, const Variant& v);

using Clock = double (*)(lua_State* L);
void setClock(Clock unixMillis);

void seedEntropy(uint64_t seed);
uint64_t entropy();

using Universe = int64_t (*)(lua_State* L);
void setUniverse(Universe id);

std::optional<Variant> toVariant(lua_State* L, int idx);

std::optional<Variant> convert(lua_State* L, int idx, const api::ValueType& type);

std::string toString(const Variant& v);

std::string repr(const Variant& v);

std::string capabilitiesRepr(lua_State* L, int idx);

std::string formatNumber(double n);

Color3 brickColorColor(uint16_t number);
BrickColor nearestBrickColor(const Color3& color);

std::optional<Font> fontFromEnumValue(int value);

struct QueryParams {
    std::vector<InstanceRef> filterDescendants;
    std::optional<std::vector<InstanceRef>> include, exclude;
    std::string collisionGroup = "Default";
    int filterType = 0;
    int maxParts = 0;
    float margin = 0;
    float sizeGradient = 0;
    float tolerance = 0;
    bool ignoreWater = false;
    bool respectCanCollide = false;
    bool bruteForceAllSlow = false;
};
const QueryParams* toRaycastParams(lua_State* L, int idx);
const QueryParams* toOverlapParams(lua_State* L, int idx);

// by LeakD - leakd.fr
struct Setting {
    enum class Kind { Flag, Number, Text, Item, Objects, Items };
    const char* name;
    Kind kind;
    double number = 0;
    std::string text;
    const std::vector<InstanceRef>* objects = nullptr;
    std::vector<std::string> items;
};
std::vector<Setting> settings(lua_State* L, int idx);

void pushRaycastResult(lua_State* L, const InstanceRef& instance, const Vector3& position, const Vector3& normal,
    const api::EnumItem* material, float distance);

}
