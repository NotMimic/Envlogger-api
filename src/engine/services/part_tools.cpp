// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/services/geometry.h"
#include "engine/services/physics_api.h"
#include "engine/services/session.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
namespace {

namespace math = dt::math;

constexpr float kLargestSize = 2040;
constexpr float kSmallestSize = 0.001f;

struct Face {
    int axis;
    float sign;
};
Face faceOf(int normalId) { return {normalId % 3, normalId < 3 ? 1.0f : -1.0f}; }

float& along(Vector3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

bool resizable(const Instance& part, int axis) {
    if (!part.isA("TrussPart"))
        return true;
    Vector3 size = partSize(part);
    return along(size, axis) > 2 || std::max({size.x, size.y, size.z}) <= 2;
}

bool blocked(lua_State* L, const InstanceRef& part, const Vector3& size, const CFrame& at) {
    if (!flag(*part, "CanCollide"))
        return false;
    InstanceRef world = part->parent.lock();
    while (world && !world->isA("WorldRoot"))
        world = world->parent.lock();
    if (!world)
        return false;
    const geometry::Shape box = geometry::boxShape(size);
    for (const InstanceRef& other : partsUnder(world)) {
        geometry::Manifold contacts;
        if (other == part || !flag(*other, "CanCollide") || !geometry::collide(box, at, geometry::shapeOf(*other), partCFrame(*other), 0, contacts))
            continue;
        for (int i = 0; i < contacts.count; ++i)
            if (contacts.points[i].separation < -0.05f)
                return true;
    }
    return false;
}

// leakd.fr
int resize(lua_State* L) {
    const InstanceRef part = self(L);
    if (lua_gettop(L) < 3)
        missingArgument(L, 2);
    const Face face = faceOf(checkEnum(L, 2, "NormalId")->value);
    const float by = float(std::round(checkNumber(L, 3, "int")));
    const bool ball = part->isA("Part") && enumNumber(*part, "Shape") == 0;
    Vector3 size = partSize(*part), way;
    bool fits = by != 0;
    for (int axis = 0; axis < 3; ++axis)
        if (ball || axis == face.axis) {
            float& side = along(size, axis);
            side += by;
            fits = fits && side <= kLargestSize;
            side = std::max(side, kSmallestSize);
            along(way, axis) = face.sign * by / 2;
        }
    CFrame at = partCFrame(*part);
    at.position = math::add(at.position, math::apply(at.r, way));
    fits = fits && !(by > 0 && inWorld(*part) && blocked(L, part, size, at));
    if (fits) {
        storeCFrame(L, part, at);
        writeProperty(L, part, "Size", size);
    }
    lua_pushboolean(L, fits);
    return 1;
}

void pushFaces(lua_State* L, const InstanceRef& part) {
    Faces faces;
    for (int id = 0; id < 6; ++id)
        if (resizable(*part, faceOf(id).axis))
            faces.bits |= uint8_t(1 << id);
    dt::push(L, Variant(faces));
}

void breakJointsOf(lua_State* L, const InstanceRef& part, bool welds, const std::vector<InstanceRef>* kept) {
    for (const InstanceRef& joint : jointsOf(envOf(L), part)) {
        if (!joint->isA("JointInstance") && !(welds && joint->isA("WeldConstraint")))
            continue;
        const auto [a, b] = jointEnds(*joint);
        if (kept && std::find(kept->begin(), kept->end(), a == part ? b : a) != kept->end())
            continue;
        destroy(L, joint);
    }
}

// by Prostone
int breakJoints(lua_State* L) {
    const InstanceRef from = self(L);
    if (from->isA("BasePart"))
        breakJointsOf(L, from, true, nullptr);
    else
        for (const InstanceRef& part : partsUnder(from))
            breakJointsOf(L, part, true, nullptr);
    if (const InstanceRef humanoid = from->findFirstChildOfClass("Humanoid"), head = from->findFirstChild("Head");
        humanoid && head && head->findFirstChild("Neck") && flag(*humanoid, "RequiresNeck") && inWorld(*humanoid) &&
        (!from->builtIn || from == character(envOf(L))))
        changeHealth(L, humanoid, 0);
    return 0;
}

}

void breakBody(lua_State* L, const InstanceRef& model) {
    for (const InstanceRef& part : partsUnder(model))
        breakJointsOf(L, part, false, nullptr);
}

namespace {

bool shielded(const Instance& part) {
    if (part.findFirstChildOfClass("ForceField"))
        return true;
    for (InstanceRef at = part.parent.lock(); at && !at->isA("WorldRoot"); at = at->parent.lock())
        if (at->isA("Model") && at->findFirstChildOfClass("ForceField"))
            return true;
    return false;
}

int fadeAway(lua_State* L) {
    if (const InstanceRef explosion = toInstance(L, lua_upvalueindex(1)); explosion && !explosion->parentLocked)
        setParent(L, explosion, nullptr);
    return 0;
}

int setOff(lua_State* L) {
    const InstanceRef explosion = toInstance(L, lua_upvalueindex(1));
    Env& env = envOf(L);
    const InstanceRef world = getService(env, "Workspace");
    if (!explosion || !explosion->isDescendantOf(world.get()))
        return 0;
    const Vector3 centre = vectorOf(*explosion, "Position");
    const double radius = number(*explosion, "BlastRadius");
    const double breaks = number(*explosion, "BlastPressure") > 0 ? radius * number(*explosion, "DestroyJointRadiusPercent") : -1;
    const InstanceRef mine = character(env);
    for (const auto& [part, distance] : partsWithin(env, centre, float(radius))) {
        fire(L, explosion, "Hit", {part, double(distance)});
        if (distance > breaks || breaks <= 0 || part->destroyed || shielded(*part))
            continue;
        const InstanceRef model = characterOf(part), humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
        if (!humanoid)
            breakJointsOf(L, part, true, nullptr);
        else if (model == mine || !model->builtIn)
            changeHealth(L, humanoid, 0);
    }
    return 0;
}

// made by Prostone - leakd.fr
struct Side {
    Vector3 middle, out, u, v;
    float halfU, halfV;
};
Side sideOf(const Instance& part, int normalId) {
    const Face face = faceOf(normalId);
    const CFrame at = partCFrame(part);
    Vector3 half = math::scale(partSize(part), 0.5f);
    const int u = (face.axis + 1) % 3, v = (face.axis + 2) % 3;
    const Vector3 out = math::scale(math::column(at.r, face.axis), face.sign);
    return {math::add(at.position, math::scale(out, along(half, face.axis))), out, math::column(at.r, u), math::column(at.r, v), along(half, u), along(half, v)};
}

bool against(const Side& a, const Side& b) {
    constexpr float kNear = 0.05f;
    const Vector3 apart = math::sub(b.middle, a.middle);
    if (math::dot(a.out, b.out) > -0.999f || std::fabs(math::dot(apart, a.out)) > kNear)
        return false;
    const auto reach = [&](const Vector3& axis) { return std::fabs(math::dot(b.u, axis)) * b.halfU + std::fabs(math::dot(b.v, axis)) * b.halfV; };
    return std::fabs(math::dot(apart, a.u)) < a.halfU + reach(a.u) && std::fabs(math::dot(apart, a.v)) < a.halfV + reach(a.v);
}

unsigned weldSides(const Instance& part) {
    static constexpr const char* kSurfaces[6] = {"RightSurface", "TopSurface", "BackSurface", "LeftSurface", "BottomSurface", "FrontSurface"};
    static const int weld = api::findEnum("SurfaceType")->byName("Weld")->value;
    unsigned sides = 0;
    for (int id = 0; id < 6; ++id)
        sides |= unsigned(enumNumber(part, kSurfaces[id]) == weld) << id;
    return sides;
}

struct Beside {
    InstanceRef part;
    unsigned welds;
};
std::vector<Beside> withWelds(const std::vector<InstanceRef>& parts) {
    std::vector<Beside> out;
    out.reserve(parts.size());
    for (const InstanceRef& part : parts)
        out.push_back({part, weldSides(*part)});
    return out;
}

bool wellApart(const Instance& a, const Instance& b) {
    const auto around = [](const Vector3& size) { return std::fabs(double(size.x)) + std::fabs(double(size.y)) + std::fabs(double(size.z)); };
    const Vector3 p = partCFrame(a).position, q = partCFrame(b).position;
    const double x = double(p.x) - q.x, y = double(p.y) - q.y, z = double(p.z) - q.z, reach = 2 * (around(partSize(a)) + around(partSize(b))) + 1;
    return x * x + y * y + z * z > reach * reach;
}

// LeakD Env Logger
void makeJointsOf(lua_State* L, const InstanceRef& part, const std::vector<Beside>& others) {
    const unsigned welds = weldSides(*part);
    std::vector<const Beside*> near;
    for (const Beside& other : others)
        if ((welds || other.welds) && other.part != part && !wellApart(*part, *other.part))
            near.push_back(&other);
    if (near.empty())
        return;
    for (int id = 0; id < 6; ++id) {
        const Side side = sideOf(*part, id);
        for (const auto* beside : near)
            for (int facing = 0; facing < 6; ++facing) {
                const InstanceRef& other = beside->part;
                if (!((welds >> id | beside->welds >> facing) & 1) || !against(side, sideOf(*other, facing)))
                    continue;
                bool joined = false;
                for (const InstanceRef& joint : jointsOf(envOf(L), part)) {
                    const auto [a, b] = jointEnds(*joint);
                    joined = joined || a == other || b == other;
                }
                if (joined)
                    continue;
                const InstanceRef joint = make(envOf(L), part, "Weld");
                const CFrame from = partCFrame(*part), to = partCFrame(*other);
                const math::Mat back = math::transpose(to.r);
                CFrame c1;
                c1.r = math::mul(back, from.r);
                c1.position = math::apply(back, math::sub(from.position, to.position));
                writeProperty(L, joint, "C1", c1);
                writeProperty(L, joint, "Part0", part);
                writeProperty(L, joint, "Part1", other);
            }
    }
}

int makeJoints(lua_State* L) {
    const InstanceRef from = self(L);
    InstanceRef world = from->parent.lock();
    while (world && !world->isA("WorldRoot"))
        world = world->parent.lock();
    if (!world)
        return 0;
    const std::vector<Beside> others = withWelds(partsUnder(world));
    if (from->isA("BasePart"))
        makeJointsOf(L, from, others);
    else
        for (const InstanceRef& part : partsUnder(from))
            makeJointsOf(L, part, others);
    return 0;
}

// by LeakD
std::vector<InstanceRef> partList(lua_State* L, int idx) {
    std::vector<InstanceRef> parts;
    if (!lua_istable(L, idx))
        castError(L, idx, "Objects");
    for (int i = 1, n = lua_objlen(L, idx); i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        parts.push_back(checkObject(L, lua_gettop(L)));
        lua_pop(L, 1);
    }
    return parts;
}

int unjoinFromOutsiders(lua_State* L) {
    const std::vector<InstanceRef> parts = partList(L, 2);
    for (const InstanceRef& part : parts)
        if (part->isA("BasePart"))
            breakJointsOf(L, part, true, &parts);
    return 0;
}

int joinToOutsiders(lua_State* L) {
    partList(L, 2);
    checkEnum(L, 3, "JointCreationMode");
    return 0;
}

int doesNothing(lua_State*) { return 0; }

}

void explosionsMoved(lua_State* L, const std::vector<InstanceRef>& subtree) {
    static const api::Class* cls = api::findClass("Explosion");
    Env& env = envOf(L);
    for (const InstanceRef& inst : subtree)
        if (inst->cls == cls && inst->isDescendantOf(env.game.get()))
            for (const auto& [seconds, then] : {std::pair{0.0, setOff}, {3.0, fadeAway}}) {
                pushInstance(env.L, inst);
                delayCall(env, seconds, then, 1);
            }
}

void openPartTools() {
    for (const char* name : {"Resize", "resize"})
        registerMethod("BasePart", name, resize);
    registerProperty("TrussPart", "ResizeableFaces", pushFaces, nullptr);
    for (const char* cls : {"BasePart", "Model"}) {
        for (const char* name : {"BreakJoints", "breakJoints"})
            registerMethod(cls, name, breakJoints);
        for (const char* name : {"MakeJoints", "makeJoints"})
            registerMethod(cls, name, makeJoints);
    }
    registerMethod("Model", "SetIdentityOrientation", doesNothing);
    registerMethod("Model", "ResetOrientationToIdentity", doesNothing);
    registerMethod("Workspace", "UnjoinFromOutsiders", unjoinFromOutsiders);
    registerMethod("Workspace", "JoinToOutsiders", joinToOutsiders);
}

// Discord: prostone_hel - leakd.fr
}
