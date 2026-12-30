// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/physics_api.h"

#include "datatypes/cframe_math.h"

#include <cmath>
#include <limits>

namespace rbx::services {

bool jointHolds(Env& env, const Instance& joint);

namespace {

namespace math = dt::math;
using math::Mat;

constexpr float kPi = 3.14159274f;

float degreesOf(float radians) { return radians * 180 / kPi; }

struct Ends {
    CFrame first, second;
};

bool endsOf(lua_State* L, const Instance& constraint, Ends& ends) {
    const InstanceRef world = getService(envOf(L), "Workspace");
    auto [a, b] = jointEnds(constraint);
    if (!a || !b || !constraint.isDescendantOf(world.get()) || !a->isDescendantOf(world.get()) || !b->isDescendantOf(world.get()))
        return false;
    ends.first = worldPivot(link(constraint, "Attachment0"));
    ends.second = worldPivot(link(constraint, "Attachment1"));
    return true;
}

float angleAbout(const Vector3& axis, const Vector3& from, const Vector3& to) {
    return degreesOf(std::atan2(math::dot(math::cross(from, to), axis), math::dot(from, to)));
}

float distance(const Ends& ends) { return math::magnitude(math::sub(ends.second.position, ends.first.position)); }

float slid(const Ends& ends) {
    return math::dot(math::sub(ends.second.position, ends.first.position), math::column(ends.first.r, 0));
}

float hinged(const Ends& ends) {
    return angleAbout(math::column(ends.first.r, 0), math::column(ends.first.r, 1), math::column(ends.second.r, 1));
}

// by Prostone
Vector3 rotationAxis(const Instance& constraint, const CFrame& first) {
    const float lean = float(number(constraint, "InclinationAngle")) * (kPi / 180);
    return math::add(math::scale(math::column(first.r, 0), std::cos(lean)), math::scale(math::column(first.r, 1), std::sin(lean)));
}

float sprung(const Ends& ends) {
    const Vector3 a = math::column(ends.first.r, 1), b = math::column(ends.second.r, 1);
    return degreesOf(std::atan2(math::magnitude(math::cross(a, b)), math::dot(a, b)));
}

template <float (*Measure)(const Ends&)>
void measured(lua_State* L, const InstanceRef& constraint) {
    Ends ends;
    lua_pushnumber(L, endsOf(L, *constraint, ends) ? Measure(ends) : 0);
}

void cylinderAngle(lua_State* L, const InstanceRef& constraint) {
    Ends ends;
    if (!endsOf(L, *constraint, ends)) {
        lua_pushnumber(L, 0);
        return;
    }
    const float lean = float(number(*constraint, "InclinationAngle")) * (kPi / 180);
    const Vector3 axis = rotationAxis(*constraint, ends.first), to = math::column(ends.second.r, 1);
    const Vector3 from = math::sub(math::scale(math::column(ends.first.r, 1), std::cos(lean)), math::scale(math::column(ends.first.r, 0), std::sin(lean)));
    lua_pushnumber(L, degreesOf(std::atan2(math::dot(math::cross(axis, from), to), math::dot(from, to))));
}

void cylinderAxis(lua_State* L, const InstanceRef& constraint) {
    Ends ends;
    dt::push(L, endsOf(L, *constraint, ends) ? rotationAxis(*constraint, ends.first) : Vector3{1, 0, 0});
}

void isActive(lua_State* L, const InstanceRef& joint) {
    Env& env = envOf(L);
    const InstanceRef world = getService(env, "Workspace");
    auto [a, b] = jointEnds(*joint);
    const bool rigid = !joint->isA("Constraint") || joint->isA("RigidConstraint") || flag(*joint, "IsKinematic");
    bool active = flag(*joint, "Enabled") && joint->isDescendantOf(world.get()) && a && a->isDescendantOf(world.get());
    if (b || !joint->isA("Constraint"))
        active = active && b && b != a && b->isDescendantOf(world.get());
    active = active || (rigid && jointHolds(env, *joint));
    active = active && !(flag(*a, "Anchored") && (!b || flag(*b, "Anchored")));
    lua_pushboolean(L, active && (rigid || !unstepped(env, joint)));
}

// made by Prostone - leakd.fr
int setDesiredAngle(lua_State* L) {
    const double angle = checkNumber(L, 2);
    setProperty(L, self(L), "DesiredAngle", double(float(angle)));
    return 0;
}

Vector3 optVector(lua_State* L, int idx) {
    return lua_isnoneornil(L, idx) ? Vector3{} : checkVector(L, idx);
}

bool turning(lua_State* L, const InstanceRef& part, Mat& inertia) {
    Env& env = envOf(L);
    if (!part->isDescendantOf(getService(env, "Workspace").get()) || flag(*assemblyRoot(env, part), "Anchored"))
        return false;
    inertia = assemblyInertia(env, part);
    return true;
}

int accelerationToTorque(lua_State* L) {
    const Vector3 speed = optVector(L, 3), wanted = checkVector(L, 2);
    Mat inertia;
    if (!turning(L, self(L), inertia)) {
        constexpr float kNone = std::numeric_limits<float>::infinity();
        dt::push(L, Vector3{kNone, kNone, kNone});
        return 1;
    }
    dt::push(L, math::add(math::apply(inertia, wanted), math::cross(speed, math::apply(inertia, speed))));
    return 1;
}

int torqueToAcceleration(lua_State* L) {
    const Vector3 speed = optVector(L, 3), torque = checkVector(L, 2);
    Mat inertia;
    if (!turning(L, self(L), inertia)) {
        dt::push(L, Vector3{});
        return 1;
    }
    dt::push(L, math::apply(inverseInertia(inertia), math::sub(torque, math::cross(speed, math::apply(inertia, speed)))));
    return 1;
}

int getNoCollisionConstraints(lua_State* L) {
    const InstanceRef part = self(L);
    std::vector<InstanceRef> found;
    if (inWorld(*part))
        for (const InstanceRef& joint : jointsOf(envOf(L), part))
            if (joint->isA("NoCollisionConstraint") && flag(*joint, "Enabled")) {
                const InstanceRef one = link(*joint, "Part0"), two = link(*joint, "Part1");
                if (one && two && inWorld(*one) && inWorld(*two))
                    found.push_back(joint);
            }
    pushInstances(L, found);
    return 1;
}

// LeakD Env Logger
int getRootPart(lua_State* L) {
    const InstanceRef part = self(L);
    pushInstance(L, inWorld(*part) ? assemblyRoot(envOf(L), part) : nullptr);
    return 1;
}

}

void openConstraints() {
    registerProperty("HingeConstraint", "CurrentAngle", measured<hinged>, nullptr);
    registerProperty("TorsionSpringConstraint", "CurrentAngle", measured<sprung>, nullptr);
    registerProperty("SlidingBallConstraint", "CurrentPosition", measured<slid>, nullptr);
    registerProperty("SpringConstraint", "CurrentLength", measured<distance>, nullptr);
    registerProperty("RopeConstraint", "CurrentDistance", measured<distance>, nullptr);
    registerProperty("RodConstraint", "CurrentDistance", measured<distance>, nullptr);
    registerProperty("CylindricalConstraint", "CurrentAngle", cylinderAngle, nullptr);
    registerProperty("CylindricalConstraint", "WorldRotationAxis", cylinderAxis, nullptr);
    for (const char* cls : {"Constraint", "JointInstance", "WeldConstraint"})
        registerProperty(cls, "Active", isActive, nullptr);
    registerMethod("Motor", "SetDesiredAngle", setDesiredAngle);

    registerMethod("BasePart", "AngularAccelerationToTorque", accelerationToTorque);
    registerMethod("BasePart", "TorqueToAngularAcceleration", torqueToAcceleration);
    registerMethod("BasePart", "GetNoCollisionConstraints", getNoCollisionConstraints);
    registerMethod("BasePart", "GetRootPart", getRootPart);
}

}
