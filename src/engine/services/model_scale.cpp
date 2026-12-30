// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/services/physics_api.h"

#include <cmath>

namespace rbx::services {
namespace {

namespace math = dt::math;

struct Scaled {
    const char* className;
    const char* property;
    float power = 1;
};
constexpr Scaled kScaled[] = {
    {"Attachment", "Position"},
    {"BasePart", "PivotOffset"},
    {"BasePart", "AssemblyLinearVelocity"},
    {"DataModelMesh", "Offset"},
    {"JointInstance", "C0"},
    {"JointInstance", "C1"},
    {"Texture", "StudsPerTileU"},
    {"Texture", "StudsPerTileV"},
    {"Accoutrement", "AttachmentPoint"},
    {"IKControl", "EndEffectorOffset"},
    {"IKControl", "Offset"},
    {"Texture", "OffsetStudsU"},
    {"Texture", "OffsetStudsV"},
    {"AlignOrientation", "MaxTorque", 3},
    {"AlignPosition", "MaxAxesForce", 3},
    {"AnimationConstraint", "MaxForce", 3},
    {"AnimationConstraint", "MaxTorque", 3},
    {"AnimationConstraint", "Transform"},
    {"BodyAngularVelocity", "MaxTorque", 3},
    {"BodyAngularVelocity", "P", 2},
    {"BodyGyro", "D", 2.5f},
    {"BodyGyro", "P", 2},
    {"BodyPosition", "D", 2.5f},
    {"BodyPosition", "P", 2},
    {"BodyThrust", "Force", 3},
    {"BodyThrust", "Location"},
    {"BodyVelocity", "P", 2},
    {"CylindricalConstraint", "LowerLimit"},
    {"CylindricalConstraint", "MotorMaxForce", 3},
    {"CylindricalConstraint", "MotorMaxTorque", 3},
    {"CylindricalConstraint", "ServoMaxForce", 3},
    {"CylindricalConstraint", "ServoMaxTorque", 3},
    {"CylindricalConstraint", "Size"},
    {"CylindricalConstraint", "Speed"},
    {"CylindricalConstraint", "TargetPosition"},
    {"CylindricalConstraint", "UpperLimit"},
    {"CylindricalConstraint", "Velocity"},
    {"LinearVelocity", "MaxAxesForce", 3},
    {"LinearVelocity", "MaxPlanarAxesForce", 3},
    {"LinearVelocity", "PlaneVelocity"},
    {"RocketPropulsion", "MaxSpeed"},
    {"RocketPropulsion", "MaxThrust", 3},
    {"RocketPropulsion", "MaxTorque", 3},
    {"RocketPropulsion", "ThrustD", 2.5f},
    {"RocketPropulsion", "ThrustP", 2},
    {"RocketPropulsion", "TurnD", 2.5f},
    {"RocketPropulsion", "TurnP", 2},
    {"RopeConstraint", "WinchForce", 3},
    {"RopeConstraint", "WinchSpeed"},
    {"RopeConstraint", "WinchTarget"},
    {"TorsionSpringConstraint", "Damping", 2.5f},
    {"TorsionSpringConstraint", "Radius"},
    {"TorsionSpringConstraint", "Stiffness", 2},
    {"UniversalConstraint", "Radius"},
    {"VehicleSeat", "MaxSpeed"},
    {"VehicleSeat", "Torque", 3},
    {"AirController", "BalanceMaxTorque", 3},
    {"AirController", "MoveMaxForce", 3},
    {"AirController", "TurnMaxTorque", 3},
    {"ClimbController", "BalanceMaxTorque", 3},
    {"ClimbController", "MoveMaxForce", 3},
    {"ControllerManager", "BaseMoveSpeed"},
    {"ControllerPartSensor", "SearchDistance"},
    {"GroundController", "BalanceMaxTorque", 3},
    {"GroundController", "GroundOffset"},
    {"GroundController", "StandForce", 3},
    {"GroundController", "StandSpeed"},
    {"SwimController", "PitchMaxTorque", 3},
    {"SwimController", "RollMaxTorque", 3},
    {"AlignPosition", "MaxForce", 3},
    {"AlignPosition", "MaxVelocity"},
    {"AngularVelocity", "MaxTorque", 3},
    {"BallSocketConstraint", "MaxFrictionTorque", 3},
    {"BallSocketConstraint", "Radius"},
    {"BodyForce", "Force", 3},
    {"BodyGyro", "MaxTorque", 3},
    {"BodyPosition", "MaxForce", 3},
    {"BodyVelocity", "MaxForce", 3},
    {"BodyVelocity", "Velocity"},
    {"HingeConstraint", "MotorMaxTorque", 3},
    {"HingeConstraint", "Radius"},
    {"HingeConstraint", "ServoMaxTorque", 3},
    {"LineForce", "Magnitude"},
    {"LineForce", "MaxForce", 3},
    {"LinearVelocity", "LineVelocity"},
    {"LinearVelocity", "MaxForce", 3},
    {"LinearVelocity", "VectorVelocity"},
    {"PrismaticConstraint", "LowerLimit"},
    {"PrismaticConstraint", "MotorMaxForce", 3},
    {"PrismaticConstraint", "ServoMaxForce", 3},
    {"PrismaticConstraint", "Size"},
    {"PrismaticConstraint", "Speed"},
    {"PrismaticConstraint", "TargetPosition"},
    {"PrismaticConstraint", "UpperLimit"},
    {"PrismaticConstraint", "Velocity"},
    {"RodConstraint", "Length"},
    {"RodConstraint", "Thickness"},
    {"RopeConstraint", "Length"},
    {"RopeConstraint", "Thickness"},
    {"SpringConstraint", "Damping", 2.5f},
    {"SpringConstraint", "FreeLength"},
    {"SpringConstraint", "MaxForce", 3},
    {"SpringConstraint", "MaxLength"},
    {"SpringConstraint", "MinLength"},
    {"SpringConstraint", "Radius"},
    {"SpringConstraint", "Stiffness", 2},
    {"SpringConstraint", "Thickness"},
    {"Torque", "Torque", 3},
    {"VectorForce", "Force", 3},
    {"BillboardGui", "DistanceLowerLimit"},
    {"BillboardGui", "DistanceStep"},
    {"BillboardGui", "DistanceUpperLimit"},
    {"DragDetector", "MaxDragTranslation"},
    {"DragDetector", "MinDragTranslation"},
    {"Beam", "CurveSize0"},
    {"Beam", "CurveSize1"},
    {"Beam", "Width0"},
    {"Beam", "Width1"},
    {"BillboardGui", "MaxDistance"},
    {"BillboardGui", "Size"},
    {"BillboardGui", "StudsOffset"},
    {"BillboardGui", "StudsOffsetWorldSpace"},
    {"ClickDetector", "MaxActivationDistance"},
    {"Fire", "Heat"},
    {"Fire", "Size"},
    {"ParticleEmitter", "Acceleration"},
    {"ParticleEmitter", "Size"},
    {"ParticleEmitter", "Speed"},
    {"ProximityPrompt", "MaxActivationDistance"},
    {"Smoke", "RiseVelocity"},
    {"Smoke", "Size"},
    {"Sound", "RollOffMaxDistance"},
    {"Sound", "RollOffMinDistance"},
    {"SurfaceGui", "PixelsPerStud", -1},
    {"Trail", "MaxLength"},
    {"Trail", "MinLength"},
    {"Humanoid", "HealthDisplayDistance"},
    {"Humanoid", "HipHeight"},
    {"Humanoid", "JumpHeight"},
    {"Humanoid", "JumpPower", 0.5f},
    {"Humanoid", "NameDisplayDistance"},
    {"Humanoid", "WalkSpeed"},
};

// made by Prostone - leakd.fr
float follow(float v, double from, double to) { return float(double(float(v / from)) * to); }
Vector3 follow(const Vector3& v, double from, double to) { return {follow(v.x, from, to), follow(v.y, from, to), follow(v.z, from, to)}; }

bool follow(Variant& value, double from, double to) {
    if (double* n = std::get_if<double>(&value))
        *n = follow(float(*n), from, to);
    else if (Vector3* v = std::get_if<Vector3>(&value))
        *v = follow(*v, from, to);
    else if (Vector2* pair = std::get_if<Vector2>(&value))
        *pair = {follow(pair->x, from, to), follow(pair->y, from, to)};
    else if (CFrame* cf = std::get_if<CFrame>(&value))
        cf->position = follow(cf->position, from, to);
    else if (UDim2* size = std::get_if<UDim2>(&value))
        size->x.scale = follow(size->x.scale, from, to), size->y.scale = follow(size->y.scale, from, to);
    else if (NumberRange* range = std::get_if<NumberRange>(&value))
        range->min = follow(range->min, from, to), range->max = follow(range->max, from, to);
    else if (NumberSequence* sequence = std::get_if<NumberSequence>(&value))
        for (NumberSequenceKeypoint& k : sequence->keypoints)
            k.value = follow(k.value, from, to), k.envelope = follow(k.envelope, from, to);
    else
        return false;
    return true;
}

void scaleProperties(lua_State* L, const InstanceRef& inst, double from, double to) {
    for (const Scaled& s : kScaled) {
        if (!inst->isA(s.className))
            continue;
        Variant value = readProperty(inst, s.property);
        const auto grown = [&](double scale) { return s.power == 1 ? scale : double(std::pow(float(scale), s.power)); };
        if (follow(value, grown(from), grown(to)))
            writeProperty(L, inst, s.property, value);
    }
    if (inst->cls->name == std::string_view("FileMesh"))
        if (Variant value = readProperty(inst, "Scale"); follow(value, from, to))
            writeProperty(L, inst, "Scale", value);
}

double scaleOf(const Instance& model) {
    const auto it = model.properties.find("Scale");
    return it == model.properties.end() ? 1.0 : std::get<double>(it->second);
}

constexpr const char *kUnscaledSize = "UnscaledSize", *kScaledSize = "ScaledSize";

// LeakD Env Logger
bool same(const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

void scaleSize(lua_State* L, const InstanceRef& part, double from, double to) {
    const Vector3 size = partSize(*part);
    const auto given = part->properties.find(kScaledSize), first = part->properties.find(kUnscaledSize);
    const Vector3 unscaled = given != part->properties.end() && first != part->properties.end() && same(std::get<Vector3>(given->second), size)
        ? std::get<Vector3>(first->second)
        : math::scale(size, float(1 / from));
    writeProperty(L, part, "Size", math::scale(unscaled, float(to)));
    part->properties[kUnscaledSize] = unscaled;
    part->properties[kScaledSize] = partSize(*part);
}

int scaleTo(lua_State* L) {
    const InstanceRef model = self(L);
    const double scale = float(checkNumber(L, 2));
    if (std::isnan(scale))
        return 0;
    if (scale <= 0)
        raiseError(L, "Only positive non-zero scale values are allowed.");
    const double now = std::min(scale, 1e30), factor = now / scaleOf(*model);
    const CFrame pivot = worldPivot(model), back = math::inverse(pivot);
    std::vector<InstanceRef> inside;
    model->collectDescendants(inside);
    const auto placed = [&](const CFrame& cf) {
        CFrame at = math::compose(back, cf);
        at.position = math::scale(at.position, float(factor));
        return math::compose(pivot, at);
    };
    for (const InstanceRef& inst : inside) {
        double before = 1;
        for (InstanceRef a = inst->parent.lock(); a; a = a->parent.lock())
            if (a->isA("Model"))
                before *= scaleOf(*a);
        if (inst->isA("BasePart") && !inst->isA("Terrain")) {
            scaleSize(L, inst, before, before * factor);
            storeCFrame(L, inst, placed(partCFrame(*inst)), true);
        } else if (inst->isA("Model")) {
            if (inst->properties.count("WorldPivot"))
                writeProperty(L, inst, "WorldPivot", placed(cframeOf(*inst, "WorldPivot")));
        }
        scaleProperties(L, inst, before, before * factor);
    }
    for (const InstanceRef& inst : inside)
        if (inst->isA("Model"))
            inst->properties["Scale"] = double(float(scaleOf(*inst) * factor));
    model->properties["Scale"] = now;
    return 0;
}

// by LeakD
int getScale(lua_State* L) {
    lua_pushnumber(L, scaleOf(*self(L)));
    return 1;
}

}

void openModelScale() {
    registerMethod("Model", "GetScale", getScale);
    registerMethod("Model", "ScaleTo", scaleTo);
}

}
