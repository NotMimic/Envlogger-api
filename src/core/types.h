// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

struct lua_State;

namespace rbx {

namespace api {
struct Enum;
struct EnumItem;
}

class Instance;
using InstanceRef = std::shared_ptr<Instance>;

struct Vector3 {
    float x = 0, y = 0, z = 0;
};
struct Vector2 {
    float x = 0, y = 0;
};
struct Vector3int16 {
    int16_t x = 0, y = 0, z = 0;
};
struct Vector2int16 {
    int16_t x = 0, y = 0;
};
struct Color3 {
    float r = 0, g = 0, b = 0;
};
struct UDim {
    float scale = 0;
    int32_t offset = 0;
};
struct UDim2 {
    UDim x, y;
};
struct CFrame {
    Vector3 position;
    std::array<float, 9> r{1, 0, 0, 0, 1, 0, 0, 0, 1};
};
struct Rect {
    Vector2 min, max;
};
struct NumberRange {
    float min = 0, max = 0;
};
struct NumberSequenceKeypoint {
    float time = 0, value = 0, envelope = 0;
};
struct NumberSequence {
    std::vector<NumberSequenceKeypoint> keypoints;
};
struct ColorSequenceKeypoint {
    float time = 0;
    Color3 value;
};
struct ColorSequence {
    std::vector<ColorSequenceKeypoint> keypoints;
};
struct Ray {
    Vector3 origin, direction;
};
struct Region3 {
    CFrame cframe;
    Vector3 size;
};
struct Region3int16 {
    Vector3int16 min, max;
};
struct BrickColor {
    uint16_t number = 194;
};
struct Font {
    std::string family = "rbxasset://fonts/families/SourceSansPro.json";
    uint16_t weight = 400;
    uint8_t style = 0;
};
struct PhysicalProperties {
    float density = 0.7f, friction = 0.3f, elasticity = 0.5f, frictionWeight = 1, elasticityWeight = 1;
    float acousticAbsorption = 0.1f;
};
struct Faces {
    uint8_t bits = 0;
};
struct Axes {
    uint8_t bits = 0;
};
struct DateTime {
    int64_t millis = 0;
};
struct TweenInfo {
    float time = 1.0f;
    int easingStyle = 3;
    int easingDirection = 1;
    int repeatCount = 0;
    bool reverses = false;
    float delayTime = 0;
};
struct Content {
    int sourceType = 0;
    std::string uri;
    InstanceRef object;
};
struct InstanceHandle {
    std::weak_ptr<Instance> instance;
    uint64_t id = 0;
    bool operator==(const InstanceHandle& other) const { return id == other.id; }
};
struct EnumValue {
    const api::Enum* type = nullptr;
    const api::EnumItem* item = nullptr;
};

// by LeakD - leakd.fr
using Variant = std::variant<std::monostate, bool, double, std::string, Vector3, Vector2, CFrame, Color3, UDim, UDim2,
    EnumValue, InstanceRef, BrickColor, Rect, NumberRange, NumberSequence, ColorSequence, NumberSequenceKeypoint,
    ColorSequenceKeypoint, Font, PhysicalProperties, Vector3int16, Vector2int16, Ray, Region3, Region3int16, Faces,
    Axes, DateTime, TweenInfo, Content, InstanceHandle>;

void pushInstance(lua_State* L, const InstanceRef& instance);
InstanceRef toInstance(lua_State* L, int idx);

}
