// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include <cmath>
#include <iterator>
#include <utility>

namespace rbx::services {
namespace math = dt::math;

namespace {

constexpr float kPi = 3.14159274f;
constexpr int kYXZ = 3;
constexpr float kLeast = 1e-3f;
constexpr float kShortest = 1e-6f, kShort = 1e-3f;

bool isSame(const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
Vector3 unitTwice(const Vector3& v) { return math::unit(math::unit(v)); }
Vector3 without(const Vector3& v, const Vector3& along) { return math::sub(v, math::scale(along, math::dot(v, along))); }

}

Vector3 frameDegrees(const math::Mat& r, int order) {
    float a[3];
    math::toEuler(r, order, a);
    return {a[0] * 180.0f / kPi, a[1] * 180.0f / kPi, a[2] * 180.0f / kPi};
}

math::Mat frameFromDegrees(const Vector3& degrees, int order) {
    auto radians = [](float v) { return v * kPi / 180.0f; };
    return math::fromEuler(radians(degrees.x), radians(degrees.y), radians(degrees.z), order);
}

math::Mat fromAxes(const Vector3& x, const Vector3& y) {
    return math::fromColumns(x, y, math::cross(x, y));
}

bool isDirection(const Vector3& v, float least) {
    const float length = math::magnitude(v);
    return length > least && std::isfinite(length);
}

bool turnAxis(math::Mat& r, const Vector3& to) {
    if (isSame(to, math::column(r, 0)) || !isDirection(to))
        return false;
    const Vector3 x = unitTwice(to);
    Vector3 y = without(math::column(r, 1), x);
    if (isDirection(y, kLeast))
        y = unitTwice(y);
    else
        y = math::add(math::cross(math::unit(without(math::column(r, 2), x)), x), {});
    r = fromAxes(x, y);
    return true;
}

// LeakD Env Logger
bool turnSecondaryAxis(math::Mat& r, const Vector3& to) {
    const Vector3 x = math::column(r, 0), y = without(to, x);
    if (isSame(to, math::column(r, 1)) || !isDirection(y, kLeast))
        return false;
    r = fromAxes(x, unitTwice(y));
    return true;
}

namespace {

constexpr const char* kDragFrame = "AxisFrame";
constexpr const char* kDragProperties[] = {"Axis", "SecondaryAxis", "Orientation", "WorldAxis", "WorldSecondaryAxis"};

math::Mat dragFrame(const Instance& detector) {
    const Variant kept = getProperty(detector, kDragFrame);
    const CFrame* frame = std::get_if<CFrame>(&kept);
    return frame ? frame->r : fromAxes({0, 1, 0}, {1, 0, 0});
}

Vector3 dragValue(const Instance& detector, size_t property) {
    const math::Mat r = dragFrame(detector);
    if (property == 2)
        return frameDegrees(fromAxes(math::column(r, 0), math::column(r, 1)), kYXZ);
    const Vector3 axis = math::column(r, property % 3);
    const InstanceRef reference = property > 2 ? link(detector, "ReferenceInstance") : nullptr;
    return reference ? math::apply(worldPivot(reference).r, axis) : axis;
}

template <size_t I>
bool writeDrag(lua_State* L, const InstanceRef& detector, Variant& value) {
    Vector3 to = std::get<Vector3>(value);
    if (const InstanceRef reference = I > 2 ? link(*detector, "ReferenceInstance") : nullptr)
        to = math::apply(math::transpose(worldPivot(reference).r), to);
    CFrame frame;
    const math::Mat before = frame.r = dragFrame(*detector);
    const char* told = "SecondaryAxis WorldSecondaryAxis Orientation";
    if constexpr (I == 2) {
        const math::Mat asked = frameFromDegrees(to, kYXZ);
        if (turnAxis(frame.r, math::column(asked, 0)))
            told = "SecondaryAxis WorldSecondaryAxis Axis WorldAxis SecondaryAxis WorldSecondaryAxis Orientation";
        turnSecondaryAxis(frame.r, math::column(asked, 1));
    } else if constexpr (I % 3 == 0) {
        if (isDirection(to, kShortest))
            turnAxis(frame.r, to);
        told = "SecondaryAxis WorldSecondaryAxis Axis WorldAxis Orientation";
    } else {
        turnSecondaryAxis(frame.r, to);
    }
    if (frame.r != before) {
        detector->properties[kDragFrame] = frame;
        tellChanges(L, detector, told);
    }
    return false;
}

// by LeakD
template <size_t... I>
void registerDrag(std::index_sequence<I...>) {
    (registerProperty("DragDetector", kDragProperties[I],
         [](lua_State* L, const InstanceRef& s) { dt::push(L, dragValue(*s, I)); }, nullptr), ...);
    (registerPropertyRule("DragDetector", kDragProperties[I], writeDrag<I>), ...);
}

math::Mat tangents(const Instance& velocity) {
    return fromAxes(vectorOf(velocity, "PrimaryTangentAxis"), vectorOf(velocity, "SecondaryTangentAxis"));
}

bool primaryTangent(lua_State* L, const InstanceRef& velocity, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    math::Mat r = tangents(*velocity);
    if (!isDirection(to) || !turnAxis(r, math::unit(to)))
        return false;
    to = math::column(r, 0);
    storeProperty(L, velocity, "SecondaryTangentAxis", math::column(r, 1));
    return true;
}

bool secondaryTangent(lua_State*, const InstanceRef& velocity, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    math::Mat r = tangents(*velocity);
    if (!isDirection(to))
        return false;
    turnSecondaryAxis(r, math::unit(to));
    to = math::column(r, 1);
    return true;
}

bool placeAlign(lua_State* L, const InstanceRef& align, const CFrame& to, const char* told) {
    const CFrame old = cframeOf(*align, "CFrame");
    if (isSame(old.position, to.position) && old.r == to.r)
        return false;
    align->properties["CFrame"] = to;
    align->properties["PrimaryAxis"] = math::column(to.r, 0);
    align->properties["SecondaryAxis"] = math::column(to.r, 1);
    align->properties["LookAtPosition"] = to.position;
    tellChanges(L, align, told);
    return false;
}

bool alignFrame(lua_State* L, const InstanceRef& align, Variant& value) {
    return placeAlign(L, align, std::get<CFrame>(value), "PrimaryAxis SecondaryAxis CFrame LookAtPosition");
}

// Discord: prostone_hel - leakd.fr
bool alignLookAt(lua_State* L, const InstanceRef& align, Variant& value) {
    return placeAlign(L, align, {std::get<Vector3>(value), cframeOf(*align, "CFrame").r}, "LookAtPosition CFrame");
}

bool alignPrimary(lua_State* L, const InstanceRef& align, Variant& value) {
    if (!isDirection(std::get<Vector3>(value)))
        return false;
    const Vector3 x = math::unit(std::get<Vector3>(value));
    Vector3 y, z;
    if (std::fabs(x.z) < 0.7f) {
        y = math::unit(math::cross({0, 0, 1}, x));
        z = math::cross(x, y);
    } else {
        z = math::unit(math::cross(x, {0, 1, 0}));
        y = math::cross(z, x);
    }
    return placeAlign(L, align, {cframeOf(*align, "CFrame").position, math::fromColumns(x, y, z)}, "PrimaryAxis SecondaryAxis CFrame");
}

bool alignSecondary(lua_State* L, const InstanceRef& align, Variant& value) {
    const CFrame old = cframeOf(*align, "CFrame");
    const Vector3 x = math::column(old.r, 0), left = without(std::get<Vector3>(value), x);
    if (!isDirection(left, kLeast))
        return false;
    const Vector3 y = math::unit(left);
    return placeAlign(L, align, {old.position, math::fromColumns(x, y, math::cross(math::column(old.r, 1), y))}, "SecondaryAxis CFrame");
}

bool lineDirection(lua_State*, const InstanceRef&, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    const bool taken = isDirection(to);
    to = unitTwice(to);
    return taken;
}

bool hitNormal(lua_State*, const InstanceRef&, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    const bool taken = isDirection(to);
    to = math::unit(to);
    return taken;
}

bool controllerDirection(lua_State*, const InstanceRef&, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    const bool taken = isDirection(to, kShort);
    to = math::unit(to);
    return taken;
}

// by LeakD - leakd.fr
bool movingDirection(lua_State*, const InstanceRef&, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    if (!isDirection(to, kShortest))
        to = {};
    else if (math::magnitude(to) > 1)
        to = math::unit(to);
    return true;
}

bool dragAxis2D(lua_State*, const InstanceRef&, Variant& value) {
    Vector2& to = std::get<Vector2>(value);
    const float length = std::sqrt(to.x * to.x + to.y * to.y);
    to = length > 0 ? Vector2{to.x / length, to.y / length} : Vector2{1, 0};
    return true;
}

bool lightDirection(lua_State*, const InstanceRef&, Variant& value) {
    Vector3& to = std::get<Vector3>(value);
    if (math::magnitude(to) < kShort)
        to = {-1, -1, -1};
    return true;
}

}

std::optional<Vector3> dragAxisOf(const Instance& inst, std::string_view name) {
    if (inst.isA("DragDetector"))
        for (size_t i = 0; i < std::size(kDragProperties); ++i)
            if (name == kDragProperties[i])
                return dragValue(inst, i);
    return std::nullopt;
}

void openAxes() {
    registerDrag(std::make_index_sequence<std::size(kDragProperties)>{});
    registerPropertyRule("LinearVelocity", "PrimaryTangentAxis", primaryTangent);
    registerPropertyRule("LinearVelocity", "SecondaryTangentAxis", secondaryTangent);
    registerPropertyRule("LinearVelocity", "LineDirection", lineDirection);
    registerPropertyRule("AlignOrientation", "CFrame", alignFrame);
    registerPropertyRule("AlignOrientation", "PrimaryAxis", alignPrimary);
    registerPropertyRule("AlignOrientation", "SecondaryAxis", alignSecondary);
    registerPropertyRule("AlignOrientation", "LookAtPosition", alignLookAt);
    registerPropertyRule("ControllerPartSensor", "HitNormal", hitNormal);
    registerPropertyRule("ControllerManager", "FacingDirection", controllerDirection);
    registerPropertyRule("ControllerManager", "UpDirection", controllerDirection);
    registerPropertyRule("ControllerManager", "MovingDirection", movingDirection);
    registerPropertyRule("UIDragDetector", "DragAxis", dragAxis2D);
    registerPropertyRule("ViewportFrame", "LightDirection", lightDirection);
}

// leakd.fr
}
