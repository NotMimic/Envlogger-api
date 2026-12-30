// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/services/physics_api.h"
#include "engine/services/session.h"
#include "engine/services/simulation.h"

#include "datatypes/materials.h"
#include "engine/effort.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rbx::services {
namespace {

namespace math = dt::math;

constexpr float kPi = 3.14159274f;

bool rootPriority(lua_State*, const InstanceRef&, Variant& value) {
    if (double* v = std::get_if<double>(&value))
        *v = std::clamp(std::trunc(*v), -127.0, 127.0);
    return true;
}

bool windRange(lua_State*, const InstanceRef&, Variant& value) {
    if (Vector3* v = std::get_if<Vector3>(&value))
        for (float* c : {&v->x, &v->y, &v->z})
            *c = std::isnan(*c) ? 0 : std::clamp(*c, -1000.0f, 1000.0f);
    return true;
}

template <int N>
bool partsOnly(lua_State* L, const InstanceRef& joint, Variant& value) {
    const InstanceRef* held = std::get_if<InstanceRef>(&value);
    if (held && *held && !(*held)->isA("BasePart"))
        raiseError(L, "Expected BasePart got " + std::string((*held)->cls->name) + " for " + std::string(joint->cls->name) +
                          (N ? ".Part1." : ".Part0."));
    return true;
}

// by LeakD
bool finiteOnly(lua_State*, const InstanceRef&, Variant& value) {
    const Vector3* v = std::get_if<Vector3>(&value);
    return !v || (std::isfinite(v->x) && std::isfinite(v->y) && std::isfinite(v->z));
}

constexpr float kPhysicsSize = 0.05f;

Vector3 physicsSize(const Instance& part) {
    Vector3 size = partSize(part);
    float least = part.isA("MeshPart") ? 0.002f : kPhysicsSize;
    return {std::max(size.x, least), std::max(size.y, least), std::max(size.z, least)};
}

float volumeOf(const Instance& part) {
    Vector3 size = physicsSize(part);
    float x = size.x, y = size.y, z = size.z;
    float box = x * y * z;
    if (part.isA("WedgePart"))
        return box * 0.5f;
    if (part.isA("CornerWedgePart"))
        return box / 3.0f;
    if (part.isA("TriangleMeshPart"))
        if (const double made = number(part, "UnscaledVolume"); made > 0) {
            const Vector3 of = vectorOf(part, "InitialSize");
            if (of.x > 0 && of.y > 0 && of.z > 0)
                return float(made * (size.x / of.x) * (size.y / of.y) * (size.z / of.z));
        }
    if (part.isA("MeshPart")) {
        size = partSize(part);
        if (std::min({size.x, size.y, size.z}) < 0.04898f)
            return (size.x + 0.001f) * (size.y + 0.001f) * (size.z + 0.001f);
        return std::max(size.x, kPhysicsSize) * std::max(size.y, kPhysicsSize) * std::max(size.z, kPhysicsSize);
    }
    if (!part.isA("Part"))
        return box;
    switch (enumNumber(part, "Shape")) {
    case 0: {
        float d = std::min(x, std::min(y, z));
        return kPi / 6.0f * d * d * d;
    }
    case 2: {
        float d = std::min(y, z);
        return kPi / 4.0f * x * d * d;
    }
    case 3: return box * 0.5f;
    case 4: return box / 3.0f;
    default: return box;
    }
}

// Discord: prostone_hel - leakd.fr
bool forgetMass(lua_State*, const InstanceRef& part, Variant&) {
    part->properties.erase("Mass");
    return true;
}

bool isJoint(const Instance& i) {
    return i.isA("JointInstance") || i.isA("WeldConstraint") || i.isA("Constraint") || i.isA("NoCollisionConstraint");
}

bool isRigid(const Instance& i) {
    if (i.isA("JointInstance"))
        return !i.isA("Rotate") && !i.isA("DynamicRotate") && !i.isA("VelocityMotor");
    return i.isA("WeldConstraint") || i.isA("RigidConstraint") || (i.isA("AnimationConstraint") && flag(i, "IsKinematic"));
}

bool binds(const Instance& i) {
    if (i.isA("NoCollisionConstraint"))
        return false;
    for (const char* mover : {"LinearVelocity", "AngularVelocity", "AlignPosition", "AlignOrientation", "VectorForce", "Torque", "LineForce"})
        if (i.isA(mover))
            return false;
    return true;
}

InstanceRef partOfAttachment(const InstanceRef& attachment) {
    InstanceRef at = attachment;
    for (int depth = 0; at && at->isA("Attachment") && depth < 64; ++depth)
        at = at->parent.lock();
    return at && at->isA("BasePart") ? at : nullptr;
}

std::pair<InstanceRef, InstanceRef> endsOf(const Instance& joint) {
    if (joint.isA("Constraint"))
        return {partOfAttachment(link(joint, "Attachment0")), partOfAttachment(link(joint, "Attachment1"))};
    InstanceRef a = link(joint, "Part0"), b = link(joint, "Part1");
    return {a && a->isA("BasePart") ? a : nullptr, b && b->isA("BasePart") ? b : nullptr};
}

struct Joints {
    using Held = std::map<uint64_t, std::weak_ptr<Instance>>;
    std::unordered_map<const Instance*, Held> byPart;
    Held all;
    bool scanned = false;

    void add(const InstanceRef& joint) {
        PropertyTable::assemblyChanged();
        all[joint->id] = joint;
        auto [a, b] = endsOf(*joint);
        for (const InstanceRef& end : {a, b})
            if (end)
                byPart[end.get()][joint->id] = joint;
    }

// by LeakD - leakd.fr
    std::vector<InstanceRef> of(const InstanceRef& part) const {
        std::vector<InstanceRef> found;
        if (auto it = byPart.find(part.get()); it != byPart.end())
            for (const auto& [id, weak] : it->second)
                if (InstanceRef joint = weak.lock()) {
                    auto [a, b] = endsOf(*joint);
                    if (a == part || b == part)
                        found.push_back(std::move(joint));
                }
        return found;
    }
};

Joints& jointsState(Env& env) {
    InstanceRef world = getService(env, "Workspace");
    Joints& joints = stateOf<Joints>(world);
    if (!joints.scanned) {
        joints.scanned = true;
        std::vector<InstanceRef> all;
        world->collectDescendants(all);
        for (const InstanceRef& i : all)
            if (isJoint(*i))
                joints.add(i);
    }
    return joints;
}

bool holdsIn(const Instance& world, const Instance& joint, const InstanceRef& a, const InstanceRef& b) {
    return a && b && a != b && flag(joint, "Enabled") && joint.isDescendantOf(&world) && a->isDescendantOf(&world) &&
           b->isDescendantOf(&world);
}

InstanceRef modelWorldOf(const Instance& part) {
    InstanceRef world = part.parent.lock();
    while (world && !world->isA("WorldRoot"))
        world = world->parent.lock();
    InstanceRef top = world;
    while (const InstanceRef above = top ? top->parent.lock() : nullptr)
        top = above;
    return top && top->isA("DataModel") ? world : nullptr;
}

bool holds(const Instance& workspace, const Instance& joint, const InstanceRef& a, const InstanceRef& b) {
    if (holdsIn(workspace, joint, a, b))
        return true;
    if (!a || !b || a == b)
        return false;
    const InstanceRef world = modelWorldOf(*a);
    return world && world.get() != &workspace && holdsIn(*world, joint, a, b);
}

// leakd.fr
struct Characters {
    std::unordered_map<const Instance*, InstanceRef> byParent;
    InstanceRef of(const InstanceRef& part) {
        InstanceRef parent = part->parent.lock();
        if (!parent)
            return nullptr;
        auto [it, fresh] = byParent.try_emplace(parent.get());
        if (fresh)
            it->second = characterOf(part);
        return it->second;
    }
};

enum class Grouping { All, Limbs, None };

struct Walk {
    const Joints& joints;
    const Instance& world;
    const Instance* without;
    Grouping grouping;
    Characters& characters;
    std::vector<InstanceRef> found;
    std::unordered_set<const Instance*> seen, models;
    size_t next = 0;

    Walk(const Joints& joints, const Instance& world, const InstanceRef& from, const Instance* without, Grouping grouping,
        Characters& characters)
        : joints(joints), world(world), without(without), grouping(grouping), characters(characters), found{from},
          seen{from.get()} {}

    bool done() const { return next == found.size(); }
    size_t cost() const {
        auto it = joints.byPart.find(found[next].get());
        return it == joints.byPart.end() ? 0 : it->second.size();
    }
    void add(const InstanceRef& part) {
        if (seen.insert(part.get()).second)
            found.push_back(part);
    }
    void step() {
        InstanceRef here = found[next++];
        InstanceRef model = grouping == Grouping::None ? nullptr : characters.of(here);
        if (model && models.insert(model.get()).second)
            for (const InstanceRef& p : partsUnder(model))
                if (grouping == Grouping::All || p->parent.lock() == model)
                    add(p);
        for (const InstanceRef& joint : joints.of(here)) {
            if (joint.get() == without || !isRigid(*joint))
                continue;
            auto [a, b] = endsOf(*joint);
            if (holds(world, *joint, a, b))
                add(a == here ? b : a);
        }
    }
    void finish() {
        while (!done())
            step();
    }
};

// by Prostone
std::vector<InstanceRef> gather(Env& env, const InstanceRef& part, Grouping grouping) {
    InstanceRef world = getService(env, "Workspace");
    Characters characters;
    Walk walk(jointsState(env), *world, part, nullptr, grouping, characters);
    walk.finish();
    return std::move(walk.found);
}

using Rank = std::tuple<bool, bool, bool, double, float, uint64_t>;

Rank rankOf(Characters& characters, const InstanceRef& p) {
    InstanceRef model = characters.of(p);
    Vector3 s = partSize(*p);
    float face = std::max({s.x * s.y, s.y * s.z, s.x * s.z});
    return {flag(*p, "Anchored"), model && link(*model, "PrimaryPart") == p, !flag(*p, "Massless"),
        number(*p, "RootPriority"), face, p->id};
}

InstanceRef rootOf(const std::vector<InstanceRef>& body) {
    InstanceRef best = body.front();
    if (body.size() == 1)
        return best;
    Characters characters;
    Rank bestRank = rankOf(characters, best);
    for (size_t i = 1; i < body.size(); ++i)
        if (Rank r = rankOf(characters, body[i]); r > bestRank) {
            best = body[i];
            bestRank = r;
        }
    return best;
}

bool sameFrame(const CFrame& x, const CFrame& y) {
    Vector3 d = math::sub(x.position, y.position);
    for (int i = 0; i < 9; ++i)
        if (!(std::fabs(x.r[i] - y.r[i]) < 1e-5f))
            return false;
    return std::fabs(d.x) < 1e-4f && std::fabs(d.y) < 1e-4f && std::fabs(d.z) < 1e-4f;
}

CFrame turnOf(Env& env, const Instance& joint) {
    if (joint.isA("Motor6D") || joint.isA("AnimationConstraint")) {
        const auto& taken = sim::simulationOf(env).taken;
        if (const auto it = taken.find(joint.id); it != taken.end())
            return it->second;
    }
    CFrame turn;
    if (joint.isA("Motor"))
        if (const float angle = float(number(joint, "CurrentAngle")); angle != 0)
            turn.r = math::fromAxisAngle({0, 0, 1}, angle);
    return turn;
}

// made by Prostone - leakd.fr
void snap(lua_State* L, const InstanceRef& joint) {
    if (!isRigid(*joint) || joint->isA("WeldConstraint"))
        return;
    Env& env = envOf(L);
    InstanceRef world = getService(env, "Workspace");
    auto [a, b] = endsOf(*joint);
    if (!holds(*world, *joint, a, b))
        return;
    CFrame c0, c1;
    if (joint->isA("JointInstance")) {
        c0 = cframeOf(*joint, "C0");
        c1 = cframeOf(*joint, "C1");
    } else {
        c0 = cframeOf(*link(*joint, "Attachment0"), "CFrame");
        c1 = cframeOf(*link(*joint, "Attachment1"), "CFrame");
    }
    c0 = math::compose(c0, turnOf(env, *joint));
    CFrame targetB = math::compose(math::compose(partCFrame(*a), c0), math::inverse(c1));
    if (joint->isA("RigidConstraint"))
        sim::simulationOf(env).firm[joint->id] = math::compose(c0, math::inverse(c1));
    if (sameFrame(targetB, partCFrame(*b)))
        return;
    InstanceRef model = characterOf(a);
    Grouping grouping = model && model == characterOf(b) ? Grouping::None : Grouping::Limbs;
    const Joints& joints = jointsState(env);
    Characters characters;
    Walk walkA(joints, *world, a, joint.get(), grouping, characters);
    Walk walkB(joints, *world, b, joint.get(), grouping, characters);
    auto tied = [&] { return walkA.seen.count(b.get()) || walkB.seen.count(a.get()); };
    while (!walkA.done() && !walkB.done()) {
        (walkA.cost() < walkB.cost() ? walkA : walkB).step();
        if (tied())
            return;
    }
    Walk& whole = walkA.done() ? walkA : walkB;
    Walk& rest = walkA.done() ? walkB : walkA;
    Rank best = rankOf(characters, rootOf(whole.found));
    bool wholeMoves = false;
    for (size_t i = 0; !wholeMoves; ++i) {
        while (i == rest.found.size() && !rest.done())
            rest.step();
        if (i == rest.found.size())
            break;
        wholeMoves = rankOf(characters, rest.found[i]) > best;
    }
    Walk& moving = wholeMoves ? whole : rest;
    moving.finish();
    for (const InstanceRef& p : moving.found)
        if (flag(*p, "Anchored"))
            return;
    bool movesB = &moving == &walkB;
    const InstanceRef& end = movesB ? b : a;
    CFrame target = movesB ? targetB : math::compose(math::compose(partCFrame(*b), c1), math::inverse(c0));
    CFrame delta = math::compose(target, math::inverse(partCFrame(*end)));
    sim::Simulation& physics = sim::simulationOf(env);
    for (const InstanceRef& p : moving.found)
        if (physics.snapped.size() < 100'000)
            physics.snapped.try_emplace(p->id, partCFrame(*p));
    storeCFrame(L, end, target);
    for (const InstanceRef& p : moving.found)
        if (p != end)
            storeCFrame(L, p, math::compose(delta, partCFrame(*p)));
}

// LeakD Env Logger
void unsnap(lua_State* L, const InstanceRef& joint) {
    Env& env = envOf(L);
    sim::Simulation& physics = sim::simulationOf(env);
    if (physics.snapped.empty())
        return;
    InstanceRef world = getService(env, "Workspace");
    auto [a, b] = endsOf(*joint);
    if (holds(*world, *joint, a, b))
        return;
    for (const InstanceRef& end : {a, b}) {
        if (!end)
            continue;
        auto it = physics.snapped.find(end->id);
        if (it == physics.snapped.end())
            continue;
        bool held = false;
        for (const InstanceRef& other : jointsState(env).of(end)) {
            auto [x, y] = endsOf(*other);
            held = held || (isRigid(*other) && holds(*world, *other, x, y));
        }
        if (held)
            continue;
        CFrame back = it->second;
        physics.snapped.erase(it);
        storeCFrame(L, end, back);
    }
}

void tellPhysics(lua_State* L, const InstanceRef& joint, bool hurried = false) {
    auto [a, b] = endsOf(*joint);
    for (const InstanceRef& end : {a, b})
        if (end) {
            if (hurried && binds(*joint)) {
                physicsHurried(envOf(L), end);
                sim::simulationOf(envOf(L)).letGo(end);
            }
            physicsChanged(L, end);
        }
}

void neckChanged(lua_State* L, const InstanceRef& joint) {
    if (joint->name != "Neck")
        return;
    Env& env = envOf(L);
    std::unordered_set<uint64_t>& necks = sim::simulationOf(env).necks;
    const auto [a, b] = endsOf(*joint);
    if (holdsIn(*getService(env, "Workspace"), *joint, a, b)) {
        necks.insert(joint->id);
        return;
    }
    if (!necks.erase(joint->id) && !joint->builtIn)
        return;
    for (const InstanceRef& end : {a, b}) {
        const InstanceRef model = end ? characterOf(end) : nullptr;
        const InstanceRef humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
        if (humanoid && flag(*humanoid, "RequiresNeck") && inWorld(*humanoid) && (!model->builtIn || model == character(env)))
            return changeHealth(L, humanoid, 0);
    }
}

// by LeakD
void queueMotor(Env& env, const InstanceRef& joint) {
    sim::Simulation& physics = sim::simulationOf(env);
    if (joint->isA("Motor") && number(*joint, "CurrentAngle") != number(*joint, "DesiredAngle") && physics.turning.size() < 100'000)
        physics.turning[joint->id] = joint;
    if ((joint->isA("Motor6D") || joint->isA("AnimationConstraint")) && !sameFrame(cframeOf(*joint, "Transform"), CFrame{}) &&
        !physics.taken.count(joint->id) && physics.motors.size() < 100'000)
        physics.motors.push_back(joint);
}

void jointChanged(lua_State* L, const InstanceRef& joint, const Variant& value) {
    jointsState(envOf(L)).add(joint);
    sim::simulationOf(envOf(L)).unstepped.insert(joint->id);
    queueMotor(envOf(L), joint);
    snap(L, joint);
    unsnap(L, joint);
    tellPhysics(L, joint, true);
    neckChanged(L, joint);
    if (const InstanceRef* old = std::get_if<InstanceRef>(&value); old && *old && (*old)->isA("BasePart")) {
        physicsHurried(envOf(L), *old);
        sim::simulationOf(envOf(L)).letGo(*old);
        physicsChanged(L, *old);
    }
}

void angleChanged(lua_State* L, const InstanceRef& motor, const Variant&) {
    jointsState(envOf(L)).add(motor);
    queueMotor(envOf(L), motor);
    snap(L, motor);
    tellPhysics(L, motor);
}

void anchoredChanged(lua_State* L, const InstanceRef& part, const Variant&) {
    Env& env = envOf(L);
    physicsHurried(env, part);
    physicsChanged(L, part);
    sim::Simulation& physics = sim::simulationOf(env);
    if (physics.snapped.empty())
        return;
    const std::vector<InstanceRef> body = jointedTo(env, part);
    bool back = false;
    for (const InstanceRef& p : body)
        if (auto it = physics.snapped.find(p->id); it != physics.snapped.end()) {
            const CFrame found = it->second;
            physics.snapped.erase(it);
            storeCFrame(L, p, found);
            back = true;
        }
    if (!back)
        return;
    std::vector<InstanceRef> joints;
    for (const InstanceRef& p : body)
        for (const InstanceRef& joint : jointsState(env).of(p))
            joints.push_back(joint);
    std::unordered_set<const Instance*> done;
    for (const InstanceRef& joint : joints)
        if (done.insert(joint.get()).second)
            snap(L, joint);
}

// Discord: prostone_hel - leakd.fr
void transformChanged(lua_State* L, const InstanceRef& joint, const Variant&) {
    jointsState(envOf(L)).add(joint);
    sim::Simulation& physics = sim::simulationOf(envOf(L));
    if (physics.motors.size() < 100'000)
        physics.motors.push_back(joint);
    tellPhysics(L, joint);
}

bool contains(const std::vector<InstanceRef>& list, const InstanceRef& item) {
    return std::find(list.begin(), list.end(), item) != list.end();
}

struct Body {
    std::vector<InstanceRef> parts;
    InstanceRef root;
};

struct Assemblies {
    struct Kept {
        std::vector<std::weak_ptr<Instance>> parts;
        std::weak_ptr<Instance> root, parent;
        bool held = false;
        int asked = 0;
        uint64_t looks = 0;

        bool give(const InstanceRef& part, std::vector<InstanceRef>& out, InstanceRef& first) const {
            const InstanceRef now = part->parent.lock();
            if (asked < 2 || held != bool(now) || parent.lock() != now || !(first = root.lock()))
                return false;
            out.reserve(parts.size());
            for (const std::weak_ptr<Instance>& weak : parts)
                if (InstanceRef one = weak.lock())
                    out.push_back(std::move(one));
            if (out.size() != parts.size()) {
                out.clear();
                return false;
            }
            effort::gCount.looks += looks;
            return true;
        }
        void take(const InstanceRef& part, const std::vector<InstanceRef>& all, const InstanceRef& first, uint64_t looked) {
            const InstanceRef now = part->parent.lock();
            if (held != bool(now) || parent.lock() != now)
                asked = 0;
            parts.assign(all.begin(), all.end());
            root = first;
            parent = now;
            held = bool(now);
            looks = looked;
            ++asked;
        }
    };
    uint64_t changes = 0;
    std::unordered_map<uint64_t, Kept> whole, counted;

// by LeakD - leakd.fr
    static Assemblies& of(Env& env) {
        Assemblies& all = stateOf<Assemblies>(getService(env, "Workspace"));
        if (const uint64_t now = PropertyTable::assemblies(); all.changes != now) {
            all.changes = now;
            all.whole.clear();
            all.counted.clear();
        }
        return all;
    }
};

Body findBody(Env& env, const InstanceRef& part);

Body bodyOf(Env& env, const InstanceRef& part) {
    Body body;
    if (const auto& known = Assemblies::of(env).counted; !known.empty())
        if (const auto it = known.find(part->id); it != known.end() && it->second.give(part, body.parts, body.root))
            return body;
    const uint64_t before = effort::gCount.looks;
    body = findBody(env, part);
    Assemblies::of(env).counted[part->id].take(part, body.parts, body.root, effort::gCount.looks - before);
    return body;
}

Body findBody(Env& env, const InstanceRef& part) {
    std::vector<InstanceRef> all = assemblyOf(env, part);
    Body body{{}, flag(*part, "Anchored") ? part : rootOf(all)};
    std::erase_if(all, [&](const InstanceRef& p) { return p != body.root && flag(*p, "Anchored"); });
    if (InstanceRef model = characterOf(body.root)) {
        std::vector<InstanceRef> ordered = partsUnder(model);
        for (const InstanceRef& p : all)
            if (!contains(ordered, p))
                ordered.push_back(p);
        all = std::move(ordered);
    }
    for (const InstanceRef& p : all)
        if (p == body.root || !flag(*p, "Massless"))
            body.parts.push_back(p);
    return body;
}

}

static std::vector<InstanceRef> partsBelow(const InstanceRef& root, bool nested) {
    std::vector<InstanceRef> parts;
    std::vector<const InstanceRef*> stack;
    auto push = [&stack](const std::vector<InstanceRef>& children) {
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            stack.push_back(&*it);
    };
    push(root->children);
    while (!stack.empty()) {
        const InstanceRef& d = *stack.back();
        stack.pop_back();
        if (d->isA("BasePart") && !d->isA("Terrain"))
            parts.push_back(d);
        if (nested || !d->isA("WorldRoot"))
            push(d->children);
    }
    return parts;
}

// leakd.fr
std::vector<InstanceRef> partsUnder(const InstanceRef& root) { return partsBelow(root, true); }
std::vector<InstanceRef> partsOf(const InstanceRef& world) { return partsBelow(world, false); }

bool partOf(const Instance& part, const Instance* world) {
    InstanceRef at = part.parent.lock();
    while (at && !at->isA("WorldRoot"))
        at = at->parent.lock();
    return at && at.get() == world;
}

namespace {
std::atomic<uint64_t> humanoidMoves{1};

bool holdsHumanoid(const InstanceRef& model) {
    if (model->children.size() <= 32)
        return model->findFirstChildOfClass("Humanoid") != nullptr;
    struct Known {
        uint64_t moves = 0;
        bool holds = false;
    };
    Known& known = stateOf<Known>(model);
    if (const uint64_t now = humanoidMoves.load(std::memory_order_relaxed); known.moves != now)
        known = {now, model->findFirstChildOfClass("Humanoid") != nullptr};
    return known.holds;
}
}

void humanoidsMoved() { humanoidMoves.fetch_add(1, std::memory_order_relaxed); }

InstanceRef characterOf(const InstanceRef& inst) {
    InstanceRef model = inst->isA("Model") ? inst : inst->parent.lock();
    return model && model->isA("Model") && !model->isA("WorldRoot") && holdsHumanoid(model) ? model : nullptr;
}

std::optional<PhysicalProperties> variantPhysics(const Instance& part);

PhysicalProperties physicalOf(const Instance& part) {
    Variant custom = getProperty(part, "CustomPhysicalProperties");
    if (const PhysicalProperties* p = std::get_if<PhysicalProperties>(&custom); p && p->density > 0)
        return *p;
    if (const std::optional<PhysicalProperties> variant = variantPhysics(part))
        return *variant;
    int material = enumNumber(part, "Material");
    return dt::materialProperties(material < 0 ? 256 : material);
}

// by Prostone
Vector3 centroidOf(const Instance& part) {
    int shape = part.isA("Part") ? enumNumber(part, "Shape") : -1;
    bool wedge = part.isA("WedgePart") || shape == 3, corner = part.isA("CornerWedgePart") || shape == 4;
    if (part.isA("TriangleMeshPart")) {
        const Vector3 made = vectorOf(part, "InitialSize"), centre = vectorOf(part, "UnscaledCofm"), now = partSize(part);
        if (number(part, "UnscaledVolume") > 0 && made.x > 0 && made.y > 0 && made.z > 0)
            return {centre.x * now.x / made.x, centre.y * now.y / made.y, centre.z * now.z / made.z};
        auto stored = part.properties.find("CenterOfMass");
        return stored != part.properties.end() ? std::get<Vector3>(stored->second) : Vector3{};
    }
    if (!wedge && !corner)
        return {0, 0, 0};
    Vector3 size = physicsSize(part);
    constexpr float kSixth = 1.0f / 6;
    return wedge ? Vector3{0, -size.y * kSixth, size.z * kSixth} : Vector3{size.x / 8, -size.y / 4, -size.z / 8};
}

dt::math::Mat ownInertia(const Instance& part, float m) {
    const Vector3 size = physicsSize(part);
    const float x = size.x, y = size.y, z = size.z;
    const int shape = part.isA("Part") ? enumNumber(part, "Shape") : 1;
    Vector3 squares{x * x / 12, y * y / 12, z * z / 12};
    float xy = 0, xz = 0, yz = 0;
    if (shape == 0) {
        const float r = std::min({x, y, z}) / 2;
        squares = {r * r / 5, r * r / 5, r * r / 5};
    } else if (shape == 2) {
        const float r = std::min(y, z) / 2;
        squares = {x * x / 12, r * r / 4, r * r / 4};
    } else if (part.isA("WedgePart") || shape == 3) {
        squares = {x * x / 12, y * y / 18, z * z / 18};
        yz = y * z / 36;
    } else if (part.isA("CornerWedgePart") || shape == 4) {
        squares = {19 * x * x / 320, 3 * y * y / 80, 19 * z * z / 320};
        xy = 3 * x * y / 160;
        xz = -3 * x * z / 320;
        yz = -3 * y * z / 160;
    }
    return {m * (squares.y + squares.z), -m * xy, -m * xz, -m * xy, m * (squares.x + squares.z), -m * yz, -m * xz, -m * yz,
        m * (squares.x + squares.y)};
}

dt::math::Mat movedInertia(const dt::math::Mat& own, const dt::math::Mat& r, const Vector3& d, float m) {
    dt::math::Mat out = math::mul(math::mul(r, own), math::transpose(r));
    const float dd = math::dot(d, d);
    const dt::math::Mat offset{dd - d.x * d.x, -d.x * d.y, -d.x * d.z, -d.y * d.x, dd - d.y * d.y, -d.y * d.z, -d.z * d.x, -d.z * d.y, dd - d.z * d.z};
    for (int k = 0; k < 9; ++k)
        out[k] += m * offset[k];
    return out;
}

// made by Prostone - leakd.fr
dt::math::Mat inverseInertia(const dt::math::Mat& m) {
    const float a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], i = m[8];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(std::fabs(det) > 1e-12f))
        return {0, 0, 0, 0, 0, 0, 0, 0, 0};
    const float k = 1 / det;
    return {(e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, (f * g - d * i) * k, (a * i - c * g) * k, (c * d - a * f) * k,
        (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k};
}

dt::math::Mat assemblyInertia(Env& env, const InstanceRef& part) {
    const Body body = bodyOf(env, part);
    const Vector3 centre = centreFromRoot(env, part), origin = partCFrame(*body.root).position;
    dt::math::Mat total{};
    for (const InstanceRef& p : body.parts) {
        const CFrame frame = partCFrame(*p);
        const float mass = float(partMass(*p));
        const Vector3 at = math::add(math::sub(frame.position, origin), math::apply(frame.r, centroidOf(*p)));
        const dt::math::Mat moved = movedInertia(ownInertia(*p, mass), frame.r, math::sub(at, centre), mass);
        for (int k = 0; k < 9; ++k)
            total[k] += moved[k];
    }
    return total;
}

double partMass(const Instance& part) {
    auto it = part.properties.find("Mass");
    if (it != part.properties.end())
        if (const double* stored = std::get_if<double>(&it->second))
            return *stored;
    return double(volumeOf(part) * physicalOf(part).density);
}

std::vector<InstanceRef> assemblyOf(Env& env, const InstanceRef& part) {
    std::vector<InstanceRef> parts;
    InstanceRef itself;
    if (const auto& known = Assemblies::of(env).whole; !known.empty())
        if (const auto it = known.find(part->id); it != known.end() && it->second.give(part, parts, itself))
            return parts;
    const uint64_t before = effort::gCount.looks;
    parts = gather(env, part, Grouping::All);
    Assemblies::of(env).whole[part->id].take(part, parts, part, effort::gCount.looks - before);
    return parts;
}

// LeakD Env Logger
void jointsSettled(Env& env, const InstanceRef& part) {
    auto& snapped = sim::simulationOf(env).snapped;
    if (part)
        snapped.erase(part->id);
    else
        snapped.clear();
}

void takenAlong(Env& env, const InstanceRef& part, const CFrame& from) {
    if (auto& snapped = sim::simulationOf(env).snapped; snapped.size() < 100'000)
        snapped.try_emplace(part->id, from);
}

std::vector<InstanceRef> jointedTo(Env& env, const InstanceRef& part) {
    return gather(env, part, Grouping::None);
}

bool inWorld(const Instance& part) {
    for (InstanceRef a = part.parent.lock(); a; a = a->parent.lock())
        if (a->isA("WorldRoot"))
            return true;
    return false;
}

InstanceRef assemblyRoot(Env& env, const InstanceRef& part) {
    if (flag(*part, "Anchored"))
        return part;
    struct Roots {
        struct Root {
            std::weak_ptr<Instance> root, parent;
            bool held = false;
        };
        uint64_t changes = 0;
        std::unordered_map<uint64_t, Root> known;
    };
    Roots& roots = stateOf<Roots>(getService(env, "Workspace"));
    const InstanceRef parent = part->parent.lock();
    if (roots.changes == PropertyTable::assemblies())
        if (const auto it = roots.known.find(part->id); it != roots.known.end() && it->second.held == bool(parent) && it->second.parent.lock() == parent)
            if (InstanceRef root = it->second.root.lock())
                return root;
    const InstanceRef root = rootOf(assemblyOf(env, part));
    if (roots.changes != PropertyTable::assemblies()) {
        roots.changes = PropertyTable::assemblies();
        roots.known.clear();
    }
    roots.known[part->id] = {root, parent, bool(parent)};
    return root;
}

// by LeakD
double assemblyMass(Env& env, const InstanceRef& part) {
    Body body = bodyOf(env, part);
    if (flag(*body.root, "Anchored") && inWorld(*part))
        return std::numeric_limits<double>::infinity();
    if (body.parts.size() == 1)
        return partMass(*body.parts.front());
    float total = 0;
    for (const InstanceRef& p : body.parts)
        total += float(partMass(*p));
    return double(total);
}

Vector3 centreFromRoot(Env& env, const InstanceRef& part) {
    Body body = bodyOf(env, part);
    Vector3 origin = partCFrame(*body.root).position;
    if (body.parts.size() == 1)
        return math::apply(partCFrame(*body.root).r, centroidOf(*body.root));
    double sum[3] = {0, 0, 0}, total = 0;
    for (const InstanceRef& p : body.parts) {
        double mass = partMass(*p);
        CFrame frame = partCFrame(*p);
        Vector3 offset = math::add(math::sub(frame.position, origin), math::apply(frame.r, centroidOf(*p)));
        sum[0] += mass * offset.x;
        sum[1] += mass * offset.y;
        sum[2] += mass * offset.z;
        total += mass;
    }
    if (!(total > 0))
        return {0, 0, 0};
    return {float(sum[0] / total), float(sum[1] / total), float(sum[2] / total)};
}

Vector3 assemblyCentre(Env& env, const InstanceRef& part) {
    return math::add(partCFrame(*assemblyRoot(env, part)).position, centreFromRoot(env, part));
}

std::vector<InstanceRef> jointsOf(Env& env, const InstanceRef& part) {
    InstanceRef world = getService(env, "Workspace");
    std::vector<InstanceRef> near, found;
    struct Known {
        struct Held {
            std::vector<std::weak_ptr<Instance>> joints;
            std::weak_ptr<Instance> parent;
            bool held = false;
        };
        uint64_t changes = 0;
        std::unordered_map<uint64_t, Held> parts;
    };
    Known& known = stateOf<Known>(world);
    const InstanceRef parent = part->parent.lock();
    if (known.changes == PropertyTable::assemblies())
        if (const auto it = known.parts.find(part->id); it != known.parts.end() && it->second.held == bool(parent) && it->second.parent.lock() == parent) {
            for (const std::weak_ptr<Instance>& weak : it->second.joints)
                if (InstanceRef joint = weak.lock())
                    found.push_back(std::move(joint));
            if (found.size() == it->second.joints.size())
                return found;
            found.clear();
        }
    if (!part->isDescendantOf(world.get()) || characterOf(part)) {
        InstanceRef root = part->parent.lock();
        if (!root || root->isA("WorldRoot") || root->isA("DataModel"))
            root = part;
        root->collectDescendants(near);
    }
    for (const InstanceRef& joint : jointsState(env).of(part))
        if (inWorld(*joint))
            near.push_back(joint);
    std::unordered_set<const Instance*> seen;
    for (const InstanceRef& j : near) {
        if (!isJoint(*j))
            continue;
        auto [a, b] = endsOf(*j);
        if ((a == part || b == part) && seen.insert(j.get()).second)
            found.push_back(j);
    }
    if (known.changes != PropertyTable::assemblies()) {
        known.changes = PropertyTable::assemblies();
        known.parts.clear();
    }
    known.parts[part->id] = {{found.begin(), found.end()}, parent, bool(parent)};
    return found;
}

// Discord: prostone_hel - leakd.fr
bool jointHolds(Env& env, const Instance& joint) {
    const auto [a, b] = endsOf(joint);
    return holds(*getService(env, "Workspace"), joint, a, b);
}

bool holdsJoints(Env& env, const InstanceRef& part) {
    const Joints& joints = jointsState(env);
    return joints.byPart.count(part.get()) != 0;
}

std::pair<InstanceRef, InstanceRef> jointEnds(const Instance& joint) {
    return endsOf(joint);
}

void jointsMoved(lua_State* L, const std::vector<InstanceRef>& subtree) {
    std::vector<InstanceRef> changed, parts;
    for (const InstanceRef& i : subtree) {
        if (isJoint(*i))
            changed.push_back(i);
        else if (i->isA("BasePart"))
            parts.push_back(i);
        else if (i->isA("Humanoid"))
            if (InstanceRef model = i->parent.lock(); model && model->isA("Model") && !model->isA("WorldRoot"))
                for (InstanceRef& part : partsUnder(model))
                    parts.push_back(std::move(part));
    }
    bool attachment = !subtree.empty() && subtree.front()->isA("Attachment");
    if (changed.empty() && parts.empty() && !attachment)
        return;
    Joints& joints = jointsState(envOf(L));
    if (attachment) {
        std::unordered_set<const Instance*> moved;
        for (const InstanceRef& i : subtree)
            moved.insert(i.get());
        for (const auto& [id, weak] : joints.all)
            if (InstanceRef joint = weak.lock(); joint && joint->isA("Constraint") &&
                (moved.count(link(*joint, "Attachment0").get()) || moved.count(link(*joint, "Attachment1").get())))
                changed.push_back(joint);
    }
    for (const InstanceRef& j : changed) {
        joints.add(j);
        sim::simulationOf(envOf(L)).unstepped.insert(j->id);
    }
    for (const InstanceRef& p : parts)
        for (InstanceRef& joint : joints.of(p))
            changed.push_back(std::move(joint));
    std::unordered_set<const Instance*> done;
    for (const InstanceRef& j : changed)
        if (done.insert(j.get()).second) {
            queueMotor(envOf(L), j);
            snap(L, j);
            unsnap(L, j);
            tellPhysics(L, j, true);
            neckChanged(L, j);
        }
    for (const InstanceRef& p : parts)
        physicsChanged(L, p);
}

// by LeakD - leakd.fr
void jointPosed(lua_State* L, const InstanceRef& joint) {
    if (!joint->isA("Bone"))
        transformChanged(L, joint, {});
}

void transformTaken(lua_State* L, const InstanceRef& joint) {
    auto& taken = sim::simulationOf(envOf(L)).taken;
    if (sim::simulationOf(envOf(L)).turning.erase(joint->id) || joint->isA("Motor6D"))
        motorTurned(L, joint);
    const CFrame turn = cframeOf(*joint, "Transform");
    if ((taken.count(joint->id) || !sameFrame(turn, CFrame{})) && taken.size() < 1'000'000)
        taken[joint->id] = turn;
    snap(L, joint);
}

bool motorTurned(lua_State* L, const InstanceRef& motor) {
    InstanceRef world = getService(envOf(L), "Workspace");
    auto [a, b] = endsOf(*motor);
    const float now = float(number(*motor, "CurrentAngle")), goal = float(number(*motor, "DesiredAngle")),
                most = float(number(*motor, "MaxVelocity"));
    if (!holdsIn(*world, *motor, a, b) || !(most > 0) || !(now != goal))
        return false;
    const float next = now < goal ? std::min(now + most, goal) : std::max(now - most, goal);
    motor->properties["CurrentAngle"] = double(next);
    snap(L, motor);
    tellPhysics(L, motor);
    return next != goal;
}

void rebaseJoints(lua_State* L, const InstanceRef& part) {
    Env& env = envOf(L);
    InstanceRef world = getService(env, "Workspace");
    for (const InstanceRef& joint : jointsState(env).of(part)) {
        if (joint->isA("RigidConstraint")) {
            auto [first, second] = endsOf(*joint);
            const auto& firm = sim::simulationOf(env).firm;
            if (const auto it = firm.find(joint->id); it != firm.end() && part == second && holds(*world, *joint, first, second))
                storeCFrame(L, part, math::compose(partCFrame(*first), it->second));
            continue;
        }
        if (!joint->isA("JointInstance"))
            continue;
        auto [a, b] = endsOf(*joint);
        if (!holds(*world, *joint, a, b))
            continue;
        CFrame c1 = cframeOf(*joint, "C1");
        const CFrame c0 = math::compose(cframeOf(*joint, "C0"), turnOf(env, *joint));
        if (part == a) {
            CFrame moved = math::compose(math::compose(partCFrame(*b), c1), math::inverse(c0));
            CFrame offset = math::compose(math::inverse(partCFrame(*a)), moved);
            setProperty(L, joint, "C0", math::compose(offset, cframeOf(*joint, "C0")));
        } else {
            setProperty(L, joint, "C1", math::compose(math::inverse(partCFrame(*b)), math::compose(partCFrame(*a), c0)));
        }
    }
}

// leakd.fr
void openPhysics(Env& env) {
    openSimulation(env);
    openConstraints();
    registerPropertyRule("BasePart", "RootPriority", rootPriority);
    registerProperty(
        "BasePart", "CenterOfMass", [](lua_State* L, const InstanceRef& s) { dt::push(L, centroidOf(*s)); }, nullptr);
    registerProperty(
        "BasePart", "SpecificGravity", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, physicalOf(*s).density); }, nullptr);
    registerPropertyRule("Workspace", "GlobalWind", windRange);
    for (const char* cls : {"JointInstance", "WeldConstraint", "NoCollisionConstraint"}) {
        registerPropertyRule(cls, "Part0", partsOnly<0>);
        registerPropertyRule(cls, "Part1", partsOnly<1>);
    }
    registerPropertyHook("BasePart", "Anchored", anchoredChanged);
    registerPropertyHook("Motor6D", "Transform", transformChanged);
    registerPropertyHook("AnimationConstraint", "Transform", transformChanged);
    registerPropertyHook("AnimationConstraint", "IsKinematic", jointChanged);
    for (const char* key : {"CurrentAngle", "DesiredAngle", "MaxVelocity"})
        registerPropertyHook("Motor", key, angleChanged);
    registerPropertyRule("BasePart", "AssemblyLinearVelocity", finiteOnly);
    registerPropertyRule("BasePart", "AssemblyAngularVelocity", finiteOnly);
    registerPropertyRule("BasePart", "CustomPhysicalProperties", forgetMass);
    registerPropertyRule("BasePart", "Material", forgetMass);
    registerPropertyRule("Part", "Shape", forgetMass);
    for (const char* key : {"Part0", "Part1", "C0", "C1", "Enabled"})
        registerPropertyHook("JointInstance", key, jointChanged);
    for (const char* key : {"Part0", "Part1", "Enabled"}) {
        registerPropertyHook("WeldConstraint", key, jointChanged);
        registerPropertyHook("NoCollisionConstraint", key, jointChanged);
    }
    for (const char* key : {"Attachment0", "Attachment1", "Enabled"})
        registerPropertyHook("Constraint", key, jointChanged);
}

}
