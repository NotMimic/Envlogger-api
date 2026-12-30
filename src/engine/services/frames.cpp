// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/services/physics_api.h"

#include "datatypes/cframe_math.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
namespace math = dt::math;

CFrame straightened(const CFrame& cf, float error) {
    float worst = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = i; j < 3; ++j)
            worst = std::max(worst, std::fabs(math::dot(math::column(cf.r, i), math::column(cf.r, j)) - float(i == j)));
    return worst > error ? CFrame{cf.position, math::orthonormalize(cf.r)} : cf;
}

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kYXZ = 3;
constexpr float kJointError = 5e-7f;

CFrame& frameIn(Variant& value) { return std::get<CFrame>(value); }

bool jointFrame(lua_State*, const InstanceRef&, Variant& value) {
    frameIn(value) = straightened(frameIn(value), kJointError);
    return true;
}

bool gripFrame(lua_State*, const InstanceRef&, Variant& value) {
    frameIn(value) = straightened(frameIn(value), kFrameError);
    return true;
}

bool motorTransform(lua_State*, const InstanceRef&, Variant& value) {
    CFrame& cf = frameIn(value);
    cf.r = math::quatMatrix(math::normalized(math::toQuat(cf.r)));
    return true;
}

bool constraintTransform(lua_State*, const InstanceRef&, Variant& value) {
    CFrame& cf = frameIn(value);
    Vector3 axis;
    float angle = 0;
    math::toAxisAngle(cf.r, axis, angle);
    const Vector3 turn = math::scale(axis, angle);
    const float length = math::magnitude(turn);
    cf.r = length > 0 ? math::fromAxisAngle(turn, length) : CFrame{}.r;
    return true;
}

// Discord: prostone_hel - leakd.fr
bool cameraFrame(lua_State*, const InstanceRef&, Variant& value) {
    const auto& r = frameIn(value).r;
    return std::none_of(r.begin(), r.end(), [](float term) { return std::fabs(term) >= 1.2f; });
}

const char* gripName(const Instance& held) { return held.isA("Tool") ? "Grip" : "AttachmentPoint"; }
CFrame gripOf(const InstanceRef& held) { return cframeOf(*held, gripName(*held)); }

Vector3 direction(lua_State* L, int idx) {
    const Vector3 v = checkVector(L, idx);
    return math::dot(v, v) > 0 ? math::unit(v) : Vector3{1, 0, 0};
}

void turnGrip(lua_State* L, const InstanceRef& held, const Vector3& x, const Vector3& y, const Vector3& z) {
    setProperty(L, held, gripName(*held), CFrame{gripOf(held).position, math::fromColumns(x, y, z)});
}

template <int Column, int Sign>
void gripAxis(lua_State* L, const InstanceRef& held) {
    const Vector3 axis = math::column(gripOf(held).r, Column);
    dt::push(L, Sign < 0 ? math::neg(axis) : axis);
}

void setGripForward(lua_State* L, const InstanceRef& held, int idx) {
    const Vector3 z = math::neg(direction(L, idx)), x = math::unit(math::cross(math::column(gripOf(held).r, 1), z));
    turnGrip(L, held, x, math::unit(math::cross(z, x)), z);
}

void setGripRight(lua_State* L, const InstanceRef& held, int idx) {
    const Vector3 x = direction(L, idx), z = math::unit(math::cross(x, math::column(gripOf(held).r, 1)));
    turnGrip(L, held, x, math::unit(math::cross(z, x)), z);
}

void setGripUp(lua_State* L, const InstanceRef& held, int idx) {
    const Vector3 y = direction(L, idx), z = math::unit(math::cross(math::column(gripOf(held).r, 0), y));
    turnGrip(L, held, math::unit(math::cross(y, z)), y, z);
}

void getGripPos(lua_State* L, const InstanceRef& held) { dt::push(L, gripOf(held).position); }

void setGripPos(lua_State* L, const InstanceRef& held, int idx) {
    setProperty(L, held, gripName(*held), CFrame{checkVector(L, idx), gripOf(held).r});
}

void getTransform(lua_State* L, const InstanceRef& bone) { dt::push(L, cframeOf(*bone, "Transform")); }

// by LeakD - leakd.fr
void setTransform(lua_State* L, const InstanceRef& bone, int idx) {
    std::optional<Variant> value = dt::toVariant(L, idx);
    if (!value || !std::holds_alternative<CFrame>(*value))
        raiseError(L, std::string("Unable to assign property Transform. CoordinateFrame expected, got ") + luaL_typename(L, idx));
    bone->properties["Transform"] = straightened(std::get<CFrame>(*value), kFrameError);
}

bool qualityLevel(lua_State*, const InstanceRef&, Variant& value) {
    if (double* level = std::get_if<double>(&value))
        *level = std::clamp(*level, 1.0, 21.0);
    return true;
}

void getTestOrientation(lua_State* L, const InstanceRef& test) {
    float turn[3];
    math::toEuler(cframeOf(*test, "CFrame").r, kYXZ, turn);
    dt::push(L, Vector3{turn[0] * 180.0f / kPi, turn[1] * 180.0f / kPi, turn[2] * 180.0f / kPi});
}

void setTestOrientation(lua_State* L, const InstanceRef& test, int idx) {
    const Vector3 degrees = checkVector(L, idx), turn = {degrees.x * kPi / 180.0f, degrees.y * kPi / 180.0f, degrees.z * kPi / 180.0f};
    setProperty(L, test, "CFrame", CFrame{cframeOf(*test, "CFrame").position, math::fromEuler(turn.x, turn.y, turn.z, kYXZ)});
}

int noCapture(lua_State*) { return 0; }

}

CFrame transformedBone(const Instance& bone) { return math::compose(cframeOf(bone, "CFrame"), cframeOf(bone, "Transform")); }

CFrame transformedBoneWorld(const Instance& bone) {
    const CFrame own = transformedBone(bone);
    InstanceRef parent = bone.parent.lock();
    if (parent && parent->isA("BasePart"))
        return math::compose(partCFrame(*parent), own);
    return parent && parent->isA("Bone") ? math::compose(transformedBoneWorld(*parent), own) : own;
}

bool testFieldOfView(lua_State*, const InstanceRef&, Variant& value) {
    if (double* degrees = std::get_if<double>(&value))
        *degrees = double(float(*degrees) * kPi / 180.0f * 180.0f / kPi);
    return true;
}

void openFrames() {
    registerPropertyRule("JointInstance", "C0", jointFrame);
    registerPropertyRule("JointInstance", "C1", jointFrame);
    registerPropertyRule("Motor6D", "Transform", motorTransform);
    registerPropertyRule("AnimationConstraint", "Transform", constraintTransform);
    registerPropertyRule("Camera", "CFrame", cameraFrame);
    registerPropertyRule("Tool", "Grip", gripFrame);
    registerProperty("Tool", "GripPos", getGripPos, setGripPos);
    registerProperty("Tool", "GripForward", gripAxis<2, -1>, setGripForward);
    registerProperty("Tool", "GripUp", gripAxis<1, 1>, setGripUp);
    registerProperty("Tool", "GripRight", gripAxis<0, 1>, setGripRight);
    registerProperty("Accoutrement", "AttachmentPos", getGripPos, setGripPos);
    registerProperty("Accoutrement", "AttachmentForward", gripAxis<2, -1>, setGripForward);
    registerProperty("Accoutrement", "AttachmentUp", gripAxis<1, 1>, setGripUp);
    registerProperty("Accoutrement", "AttachmentRight", gripAxis<0, 1>, setGripRight);

// leakd.fr
    registerProperty("Bone", "Transform", getTransform, setTransform);
    registerProperty(
        "Bone", "TransformedCFrame", [](lua_State* L, const InstanceRef& s) { dt::push(L, transformedBone(*s)); }, nullptr);
    registerProperty(
        "Bone", "TransformedWorldCFrame", [](lua_State* L, const InstanceRef& s) { dt::push(L, transformedBoneWorld(*s)); }, nullptr);

    registerPropertyRule("RenderingTest", "QualityLevel", qualityLevel);
    registerPropertyRule("RenderingTest", "FieldOfView", testFieldOfView);
    registerProperty(
        "RenderingTest", "Position", [](lua_State* L, const InstanceRef& s) { dt::push(L, cframeOf(*s, "CFrame").position); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            setProperty(L, s, "CFrame", CFrame{checkVector(L, idx), cframeOf(*s, "CFrame").r});
        });
    registerProperty("RenderingTest", "Orientation", getTestOrientation, setTestOrientation);
    registerMethod("RenderingTest", "RenderdocTriggerCapture", noCapture);
}

}
