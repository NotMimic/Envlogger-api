// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/session.h"
#include "engine/services/simulation.h"

#include "datatypes/materials.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace rbx::services::sim {
namespace {

constexpr float kSlop = 0.05f;
constexpr float kCorrection = 0.99f;
constexpr float kBounceSpeed = 1.0f;
constexpr float kTouch = 0.001f;
constexpr float kSpinLoss = 0.051322f;
constexpr int kHoldTicks = 60;
constexpr float kSleepSpeed = 0.2f;
constexpr int kSleepFrames = 30;
constexpr float kMaxSpeed = 1e6f;
constexpr float kCell = 16;
constexpr int kIterations = 16;
constexpr uint64_t kFrameBudget = 600'000;
constexpr uint64_t kBudget = 100'000'000;
constexpr size_t kMaxPairs = 20'000;
constexpr int kMaxContacts = 32;
constexpr float kSimulated = 1022;
constexpr float kWaterDrag = 11.4f;
constexpr size_t kCrowd = 500;

uint64_t cellKey(int x, int y, int z) {
    auto part = [](int v) { return uint64_t(v + (1 << 20)) & 0x1fffff; };
    return part(x) << 42 | part(y) << 21 | part(z);
}

int cellOf(float v) { return int(std::floor(std::clamp(v, -1e6f, 1e6f) / kCell)); }

bool overlaps(const Collider& c, const Vector3& low, const Vector3& high) {
    return c.low.x <= high.x && c.high.x >= low.x && c.low.y <= high.y && c.high.y >= low.y && c.low.z <= high.z &&
           c.high.z >= low.z;
}

struct Pair {
    Collider* a;
    Collider* b;
};

// Discord: prostone_hel - leakd.fr
struct Contact {
    Body* a;
    Body* b;
    Vector3 n, t1, t2, ra, rb;
    float target = 0, mu = 0, massN = 0, massT1 = 0, massT2 = 0;
    float jn = 0, j1 = 0, j2 = 0;
    uint64_t key = 0;
};

struct Depth {
    Body* a;
    Body* b;
    Vector3 n;
    float depth;
};

float effectiveMass(const Body* a, const Body* b, const Vector3& ra, const Vector3& rb, const Vector3& n) {
    float k = 0;
    for (auto [body, arm] : {std::pair{a, ra}, std::pair{b, rb}}) {
        if (!body)
            continue;
        Vector3 turned = body->turn(math::cross(arm, n));
        k += body->invMass + math::dot(math::cross(turned, arm), n);
    }
    return k > 1e-12f ? 1 / k : 0;
}

Vector3 relative(const Body* a, const Body* b, const Vector3& ra, const Vector3& rb) {
    Vector3 va = a ? a->velocityAt(ra) : Vector3{0, 0, 0};
    Vector3 vb = b ? b->velocityAt(rb) : Vector3{0, 0, 0};
    return math::sub(vb, va);
}

void apply(Contact& c, const Vector3& impulse) {
    if (c.a)
        c.a->pushAgain(math::neg(impulse), c.ra);
    if (c.b)
        c.b->pushAgain(impulse, c.rb);
}

bool facing(const Collider& a, const Collider& b, const Vector3& n) {
    return (!a.material || math::dot(n, a.outward) > 0.2f) && (!b.material || math::dot(n, b.outward) < -0.2f);
}

void pushOut(std::vector<Depth>& depths) {
    if (depths.empty())
        return;
    auto level = [](const Depth& d) {
        float a = d.a ? d.a->pose.position.y : -1e30f, b = d.b ? d.b->pose.position.y : -1e30f;
        return std::min(a, b);
    };
    std::stable_sort(depths.begin(), depths.end(), [&](const Depth& x, const Depth& y) { return level(x) < level(y); });
    std::unordered_map<const Body*, Vector3> pushed;
    std::unordered_set<const Body*> held;
    auto moved = [&](const Body* body) {
        auto it = pushed.find(body);
        return it == pushed.end() ? Vector3{0, 0, 0} : it->second;
    };
    for (const Depth& d : depths) {
        float remaining = kCorrection * (d.depth - kSlop) - math::dot(math::sub(moved(d.b), moved(d.a)), d.n);
        float wa = d.a && !held.count(d.a) ? d.a->invMass : 0, wb = d.b && !held.count(d.b) ? d.b->invMass : 0;
        if (!(wa + wb > 0)) {
            wa = d.a ? d.a->invMass : 0;
            wb = d.b ? d.b->invMass : 0;
        }
        if (remaining > 0 && wa + wb > 0) {
            if (d.a)
                pushed[d.a] = math::sub(moved(d.a), math::scale(d.n, remaining * wa / (wa + wb)));
            if (d.b)
                pushed[d.b] = math::add(moved(d.b), math::scale(d.n, remaining * wb / (wa + wb)));
        }
        if (d.n.y > 0.7f && (!d.a || held.count(d.a)) && d.b)
            held.insert(d.b);
        if (d.n.y < -0.7f && (!d.b || held.count(d.b)) && d.a)
            held.insert(d.a);
    }
    for (const Depth& d : depths)
        for (Body* body : {d.a, d.b})
            if (body)
                if (auto it = pushed.find(body); it != pushed.end()) {
                    if (finite(it->second))
                        body->pose.position = math::add(body->pose.position, it->second);
                    pushed.erase(it);
                }
}

// by LeakD - leakd.fr
}

void Simulation::insert(Collider& c) {
    int x0 = cellOf(c.low.x), x1 = cellOf(c.high.x), y0 = cellOf(c.low.y), y1 = cellOf(c.high.y), z0 = cellOf(c.low.z),
        z1 = cellOf(c.high.z);
    c.large = double(x1 - x0 + 1) * double(y1 - y0 + 1) * double(z1 - z0 + 1) > 64;
    if (c.large) {
        large.push_back(&c);
        return;
    }
    for (int x = x0; x <= x1; ++x)
        for (int y = y0; y <= y1; ++y)
            for (int z = z0; z <= z1; ++z) {
                uint64_t key = cellKey(x, y, z);
                grid[key].push_back(&c);
                c.cells.push_back(key);
            }
}

void Simulation::remove(Collider& c) {
    if (c.large)
        std::erase(large, &c);
    for (uint64_t key : c.cells) {
        auto it = grid.find(key);
        if (it == grid.end())
            continue;
        std::erase(it->second, &c);
        if (it->second.empty())
            grid.erase(it);
    }
    c.cells.clear();
    c.large = false;
}

InstanceRef Simulation::ground() {
    InstanceRef found = terrain.lock();
    if (!found || found->destroyed)
        terrain = found = terrainOf(env);
    return found;
}

void Simulation::queryTerrain(const Vector3& low, const Vector3& high, std::vector<Collider*>& out) {
    InstanceRef filled = ground();
    if (!terrainRevision(filled))
        return;
    std::vector<geometry::Surface> surface;
    terrainSurface(env, filled, low, high, surface);
    for (const geometry::Surface& piece : surface) {
        if (piece.low.x > high.x || piece.low.y > high.y || piece.low.z > high.z || piece.high.x < low.x || piece.high.y < low.y ||
            piece.high.z < low.z)
            continue;
        const Vector3 &a = piece.flat ? piece.low : piece.a, &b = piece.flat ? piece.high : piece.b, &c2 = piece.c;
        std::array<float, 13> key{a.x, a.y, a.z, b.x, b.y, b.z, c2.x, c2.y, c2.z, piece.normal.x, piece.normal.y, piece.normal.z,
            float(piece.material->value)};
        auto [it, added] = earth.try_emplace(key);
        Collider& c = it->second;
        if (added) {
            c.part = filled;
            c.id = (uint64_t(1) << 63) | earth.size();
            c.shape = geometry::behind(piece, c.frame);
            c.low = piece.low;
            c.high = piece.high;
            c.material = piece.material;
            c.outward = piece.normal;
            PhysicalProperties material = dt::materialProperties(piece.material->value);
            c.friction = material.friction;
            c.elasticity = material.elasticity;
            c.frictionWeight = material.frictionWeight;
            c.elasticityWeight = material.elasticityWeight;
        }
        out.push_back(&c);
    }
}

// leakd.fr
void Simulation::soak(const Instance& part, const CFrame& frame, float gravity, Soak& out) {
    const Vector3 size = partSize(part);
    const auto& r = frame.r;
    const float half = (std::fabs(r[3]) * size.x + std::fabs(r[4]) * size.y + std::fabs(r[5]) * size.z) / 2;
    if (!(half > 0))
        return;
    const float share = waterDepth(terrain.lock(), frame.position.x, frame.position.z, frame.position.y - half, frame.position.y + half) / (2 * half);
    const float density = physicalOf(part).density;
    if (!(share > 0) || !(density > 0))
        return;
    out.lift += gravity * share * float(partMass(part)) / density;
    const float areas[3] = {size.y * size.z, size.x * size.z, size.x * size.y};
    for (int k = 0; k < 3; ++k) {
        const Vector3 axis = math::column(r, k);
        const float a[3] = {axis.x, axis.y, axis.z};
        for (int i = 0; i < 9; ++i)
            out.drag[i] += kWaterDrag * share * areas[k] * a[i / 3] * a[i % 3];
    }
}

bool Simulation::simulatedHere(const Vector3& position) {
    InstanceRef player = rbx::services::character(env);
    InstanceRef root = player ? player->findFirstChild("HumanoidRootPart") : nullptr;
    if (!root || !root->isA("BasePart"))
        return true;
    const Vector3 away = math::sub(position, partCFrame(*root).position);
    return std::max({std::fabs(away.x), std::fabs(away.y), std::fabs(away.z)}) <= kSimulated;
}

void Simulation::query(const Vector3& low, const Vector3& high, std::vector<Collider*>& out) {
    out.clear();
    if (!finite(low) || !finite(high))
        return;
    queryTerrain(low, high, out);
    int x0 = cellOf(low.x), x1 = cellOf(high.x), y0 = cellOf(low.y), y1 = cellOf(high.y), z0 = cellOf(low.z), z1 = cellOf(high.z);
    if (double(x1 - x0 + 1) * double(y1 - y0 + 1) * double(z1 - z0 + 1) > 512) {
        for (auto& [id, c] : colliders)
            if (overlaps(c, low, high))
                out.push_back(&c);
        return;
    }
    ++queries;
    auto take = [&](Collider* c) {
        if (c->stamp == queries)
            return;
        c->stamp = queries;
        if (overlaps(*c, low, high))
            out.push_back(c);
    };
    for (Collider* c : large)
        take(c);
    for (int x = x0; x <= x1; ++x)
        for (int y = y0; y <= y1; ++y)
            for (int z = z0; z <= z1; ++z)
                if (auto it = grid.find(cellKey(x, y, z)); it != grid.end())
                    for (Collider* c : it->second)
                        take(c);
}

// by Prostone
Collider* Simulation::cast(const Vector3& origin, const Vector3& direction, const Instance* ignore, float& t, Vector3& normal) {
    Vector3 end = math::add(origin, direction);
    std::vector<Collider*> near;
    query({std::min(origin.x, end.x), std::min(origin.y, end.y), std::min(origin.z, end.z)},
        {std::max(origin.x, end.x), std::max(origin.y, end.y), std::max(origin.z, end.z)}, near);
    Collider* best = nullptr;
    t = 2;
    for (Collider* c : near) {
        InstanceRef part = c->part.lock();
        if (!part || !c->collides || (ignore && part->isDescendantOf(ignore)))
            continue;
        float at;
        Vector3 n;
        if (geometry::raycast(c->shape, c->frame, origin, direction, at, n) && at < t && (!c->material || math::dot(n, c->outward) > 0.2f)) {
            t = at;
            normal = n;
            best = c;
        }
    }
    return best;
}

Body* Simulation::bodyOf(const InstanceRef& part) {
    auto it = colliders.find(part->id);
    if (it == colliders.end() || !it->second.body)
        return nullptr;
    auto body = bodies.find(it->second.body);
    return body == bodies.end() ? nullptr : &body->second;
}

Collider* Simulation::colliderOf(const InstanceRef& part) {
    auto it = colliders.find(part->id);
    return it == colliders.end() ? nullptr : &it->second;
}

void Simulation::place(const InstanceRef& part, const CFrame& cf) {
    part->properties["CFrame"] = cf;
}

void Simulation::wake(Body& body) {
    body.awake = true;
    body.still = 0;
}

size_t Simulation::wakeAround(const Vector3& low, const Vector3& high) {
    std::vector<Collider*> near;
    size_t woken = 0;
    query({low.x - 0.1f, low.y - 0.1f, low.z - 0.1f}, {high.x + 0.1f, high.y + 0.1f, high.z + 0.1f}, near);
    for (Collider* c : near)
        if (c->body)
            if (auto it = bodies.find(c->body); it != bodies.end() && !it->second.awake) {
                wake(it->second);
                ++woken;
            }
    return woken;
}

// made by Prostone - leakd.fr
void Simulation::place(Collider& c, const InstanceRef& part) {
    Vector3 size = partSize(*part);
    int form = part->isA("Part") ? enumNumber(*part, "Shape") : -1;
    if (form != c.form || size.x != c.size.x || size.y != c.size.y || size.z != c.size.z || c.shape.poly.vertices.empty()) {
        c.shape = geometry::shapeOf(*part);
        c.size = size;
        c.form = form;
    }
    c.frame = partCFrame(*part);
    Vector3 low, high;
    geometry::bounds(c.shape, c.frame, low, high);
    bool moved = c.cells.empty() && !c.large;
    if (!moved) {
        auto same = [](float a, float b) { return cellOf(a) == cellOf(b); };
        moved = !same(low.x, c.low.x) || !same(low.y, c.low.y) || !same(low.z, c.low.z) || !same(high.x, c.high.x) ||
                !same(high.y, c.high.y) || !same(high.z, c.high.z);
    }
    if (moved)
        remove(c);
    c.low = low;
    c.high = high;
    if (moved && finite(low) && finite(high))
        insert(c);
}

void Simulation::dropCollider(uint64_t id) {
    auto it = colliders.find(id);
    if (it == colliders.end())
        return;
    remove(it->second);
    colliders.erase(it);
}

void Simulation::changed(lua_State*, const InstanceRef& part) {
    if (!part || !part->isA("BasePart") || part->isA("Terrain"))
        return;
    unstepped.insert(part->id);
    if (unseen.size() < 100'000)
        unseen.insert(part->id);
    InstanceRef world = getService(env, "Workspace");
    const bool inside = world && partOf(*part, world.get());
    if (!inside)
        parting(part, true);
    InstanceRef character = inside ? characterOf(part) : nullptr;
    if (character) {
        InstanceRef humanoid = character->findFirstChildOfClass("Humanoid");
        if (humanoid && (!character->builtIn || character == rbx::services::character(env))) {
            auto it = walkers.find(humanoid->id);
            InstanceRef primary = link(*character, "PrimaryPart");
            if (it == walkers.end() || (part == primary && !identical(partCFrame(*part), it->second.written))) {
                walker(humanoid);
                active = true;
            }
        }
    } else if (inside && !flag(*part, "Anchored")) {
        active = true;
    }
    if (active && (inside || colliders.count(part->id))) {
        scripted.insert(part->id);
        dirty[part->id] = part;
    }
}

// LeakD Env Logger
void Simulation::scan() {
    scanned = true;
    InstanceRef world = getService(env, "Workspace");
    for (const InstanceRef& part : partsOf(world)) {
        dirty.emplace(part->id, part);
        if (InstanceRef character = characterOf(part); character && !character->builtIn)
            if (InstanceRef humanoid = character->findFirstChildOfClass("Humanoid"))
                walker(humanoid);
    }
}

Simulation::Simulation(Env& env) : env(env) {
#ifdef _MSC_VER
#pragma warning(suppress : 4996)
#endif
    if (const char* tick = std::getenv("RBXENV_PHYSICS_TICK"))
        firstTick = std::atoi(tick) & 3;
}

void Simulation::part(Body& body) {
    refresh(body);
    Went went{body.pose.position, body.v, body.w};
    if (const auto known = parted.find(body.key); known != parted.end())
        went = known->second;
    for (const Body::Member& member : body.members)
        parted[member.id] = went;
}

void Simulation::build(const InstanceRef& part, std::map<uint64_t, InstanceRef>& pending) {
    InstanceRef world = getService(env, "Workspace");
    std::vector<InstanceRef> group;
    for (InstanceRef& member : assemblyOf(env, part))
        if (partOf(*member, world.get()) && !member->isA("Terrain"))
            group.push_back(std::move(member));
    for (const InstanceRef& member : group) {
        auto it = colliders.find(member->id);
        if (it != colliders.end() && it->second.body) {
            if (auto body = bodies.find(it->second.body); body != bodies.end()) {
                for (const Body::Member& old : body->second.members)
                    if (InstanceRef p = old.part.lock(); p && old.id != member->id)
                        pending.emplace(old.id, p);
                this->part(body->second);
                bodies.erase(body);
            }
        }
    }
    bool standing = false, moves = false;
    for (const InstanceRef& member : group) {
        InstanceRef character = characterOf(member);
        InstanceRef humanoid = character ? character->findFirstChildOfClass("Humanoid") : nullptr;
        if (humanoid && holds(humanoid))
            standing = true;
        if (!member->builtIn || scripted.count(member->id))
            moves = true;
    }
    InstanceRef root = assemblyRoot(env, part);
    if (flag(*root, "Anchored") || standing)
        moves = false;
    uint64_t key = moves ? root->id : 0;
    for (const InstanceRef& member : group) {
        pending.erase(member->id);
        Collider& c = colliders[member->id];
        c.part = member;
        c.id = member->id;
        c.body = key && !flag(*member, "Anchored") ? key : 0;
        c.walker = standing;
        c.collides = flag(*member, "CanCollide");
        c.touches = flag(*member, "CanTouch");
        PhysicalProperties material = physicalOf(*member);
        c.friction = material.friction;
        c.elasticity = material.elasticity;
        c.frictionWeight = material.frictionWeight;
        c.elasticityWeight = material.elasticityWeight;
        place(c, member);
    }
    if (!key)
        return;
    Body body;
    body.key = key;
    body.root = root;
    CFrame rootFrame = partCFrame(*root);
    Vector3 centre = assemblyCentre(env, root);
    if (!finite(centre) || !finite(rootFrame.position))
        return;
    body.pose = {centre, rootFrame.r};
    CFrame toBody = math::inverse(body.pose);
    body.rootLocal = math::compose(toBody, rootFrame);
    body.written = rootFrame;
    double mass = assemblyMass(env, root);
    body.mass = std::isfinite(mass) && mass > 1e-9 ? float(std::min(mass, 1e15)) : 1.0f;
    body.invMass = 1 / body.mass;
    body.weighed = body.mass;
    body.yields = std::pow(body.invMass, 0.3f);
    Mat inertia{};
    for (const InstanceRef& member : group) {
        CFrame local = math::compose(toBody, partCFrame(*member));
        body.members.push_back({member, member->id, local});
        body.radius = std::max(body.radius, math::magnitude(local.position) + math::magnitude(partSize(*member)) / 2);
        if (member != root && flag(*member, "Massless"))
            continue;
        float m = group.size() == 1 ? body.mass : float(partMass(*member));
        const Vector3 at = math::add(local.position, math::apply(local.r, centroidOf(*member)));
        const Mat moved = movedInertia(ownInertia(*member, m), local.r, at, m);
        for (int k = 0; k < 9; ++k)
            inertia[k] += moved[k];
    }
    body.inertia = inertia;
    body.invInertia = inverseInertia(inertia);
    body.v = vectorOf(*root, "AssemblyLinearVelocity");
    body.w = vectorOf(*root, "AssemblyAngularVelocity");
    if (const auto went = parted.find(root->id); went != parted.end() && !gone.count(root->id)) {
        body.v = math::add(went->second.v, math::cross(went->second.w, math::sub(centre, went->second.centre)));
        body.w = went->second.w;
        root->properties["AssemblyLinearVelocity"] = body.v;
        root->properties["AssemblyAngularVelocity"] = body.w;
    }
    if (const auto pace = paces.find(key); pace != paces.end()) {
        body.fresh = false;
        body.ticks = pace->second.ticks;
        body.hold = pace->second.hold;
        if (pace->second.parts == group.size())
            body.weighed = pace->second.mass;
        if (std::any_of(group.begin(), group.end(), [&](const InstanceRef& member) { return hurried.count(member->id) != 0; })) {
            body.ticks = 1;
            body.hold = kHoldTicks;
        }
    }
    bodies[key] = std::move(body);
}

// by LeakD
void Simulation::letGo(const InstanceRef& part) {
    const auto collider = colliders.find(part->id);
    if (collider == colliders.end() || !collider->second.body)
        return;
    const auto body = bodies.find(collider->second.body);
    const InstanceRef old = body == bodies.end() ? nullptr : body->second.root.lock();
    if (!old)
        return;
    if (assemblyOf(env, part).size() >= body->second.members.size()) {
        if (const auto went = parted.find(old->id); went != parted.end() && gone.erase(old->id)) {
            old->properties["AssemblyLinearVelocity"] = went->second.v;
            old->properties["AssemblyAngularVelocity"] = went->second.w;
        }
        return;
    }
    const auto went = parted.try_emplace(old->id, Went{body->second.pose.position, vectorOf(*old, "AssemblyLinearVelocity"),
        vectorOf(*old, "AssemblyAngularVelocity")}).first->second;
    const InstanceRef root = assemblyRoot(env, part);
    if (!gone.insert(root->id).second)
        return;
    root->properties["AssemblyLinearVelocity"] =
        math::add(went.v, math::cross(went.w, math::sub(assemblyCentre(env, root), went.centre)));
    root->properties["AssemblyAngularVelocity"] = went.w;
}

void Simulation::sync() {
    if (dirty.empty())
        return;
    InstanceRef world = getService(env, "Workspace");
    for (auto& [id, walker] : walkers)
        walker.grounded = false;
    std::map<uint64_t, InstanceRef> pending;
    std::vector<std::pair<Vector3, Vector3>> disturbed;
    for (auto& [id, weak] : dirty) {
        InstanceRef part = weak.lock();
        if (auto it = colliders.find(id); it != colliders.end()) {
            disturbed.emplace_back(it->second.low, it->second.high);
            if (it->second.body)
                if (auto body = bodies.find(it->second.body); body != bodies.end()) {
                    for (const Body::Member& member : body->second.members)
                        if (InstanceRef p = member.part.lock())
                            pending.emplace(member.id, p);
                    this->part(body->second);
                    bodies.erase(body);
                }
        }
        if (part)
            pending.emplace(id, part);
        else
            dropCollider(id);
    }
    dirty.clear();
    for (auto& [id, part] : pending)
        dropCollider(id);
    while (!pending.empty()) {
        InstanceRef part = pending.begin()->second;
        pending.erase(pending.begin());
        if (part->destroyed || !partOf(*part, world.get()) || part->isA("Terrain")) {
            dropCollider(part->id);
            continue;
        }
        build(part, pending);
        if (auto it = colliders.find(part->id); it != colliders.end())
            disturbed.emplace_back(it->second.low, it->second.high);
    }
    if (terrainRevision(ground())) {
        for (auto& [low, high] : disturbed)
            wakeAround(low, high);
        return;
    }
    size_t asleep = size_t(std::count_if(bodies.begin(), bodies.end(), [](const auto& body) { return !body.second.awake; }));
    std::set<std::array<float, 6>> seen;
    for (auto& [low, high] : disturbed)
        if (!asleep)
            break;
        else if (!finite(low) || !finite(high) || seen.insert({low.x, low.y, low.z, high.x, high.y, high.z}).second)
            asleep -= std::min(asleep, wakeAround(low, high));
}

// Discord: prostone_hel - leakd.fr
void Simulation::refresh(Body& body) {
    InstanceRef root = body.root.lock();
    if (!root)
        return;
    CFrame frame = partCFrame(*root);
    if (!identical(frame, body.written) && finite(frame.position)) {
        body.pose = math::compose(frame, math::inverse(body.rootLocal));
        body.written = frame;
    }
    body.v = vectorOf(*root, "AssemblyLinearVelocity");
    body.w = vectorOf(*root, "AssemblyAngularVelocity");
}

namespace {

void integrate(Body& body, float dt) {
    body.pose.position = math::add(body.pose.position, math::scale(math::add(body.v, body.pv), dt));
    body.moved = true;
    const Mat before = body.pose.r;
    const Vector3 momentum = math::apply(math::mul(math::mul(before, body.inertia), math::transpose(before)), body.w);
    Vector3 last = body.w;
    for (int round = 0; round < 12; ++round) {
        const Vector3 mean = math::add(math::scale(math::add(body.w, last), 0.5f), body.pw);
        const float speed = math::magnitude(mean);
        if (!(speed > 1e-7f) || !std::isfinite(speed))
            return;
        const float angle = std::min(speed * dt, 1.5f);
        body.pose.r = math::orthonormalize(math::mul(math::fromAxisAngle(math::scale(mean, 1 / speed), angle), before));
        const Vector3 next = math::apply(body.worldInverse(), momentum);
        if (!finite(next))
            return;
        const bool settled = math::magnitude(math::sub(next, last)) < 1e-6f * speed;
        last = next;
        if (settled)
            break;
    }
    body.w = last;
}

void settle(Body& body) {
    float v = math::magnitude(body.v), w = math::magnitude(body.w);
    if (!std::isfinite(v))
        body.v = {0, 0, 0};
    else if (v > kMaxSpeed)
        body.v = math::scale(body.v, kMaxSpeed / v);
    if (!std::isfinite(w))
        body.w = {0, 0, 0};
    else if (w > kMaxSpeed)
        body.w = math::scale(body.w, kMaxSpeed / w);
}

// by LeakD - leakd.fr
}

void Simulation::soakAndFall(Body& body, float dt, float gravity) {
    if (terrainRevision(ground())) {
        Soak water;
        for (const Body::Member& member : body.members)
            if (InstanceRef part = member.part.lock())
                soak(*part, math::compose(body.pose, member.local), gravity, water);
        if (water.lift > 0) {
            const Vector3 lost = math::scale(math::apply(water.drag, body.v), body.invMass * dt);
            const float most = math::magnitude(body.v), speed = math::magnitude(lost);
            body.v = math::sub(body.v, speed > most && speed > 0 ? math::scale(lost, most / speed) : lost);
            body.v.y += water.lift * body.invMass * dt;
        }
    }
    body.v.y -= gravity * dt * (body.weighed == body.mass ? 1 : body.weighed * body.invMass);
    body.weighed = body.mass;
}

bool Simulation::closing(const Body& body, int ticks) {
    const float dt = float(ticks) * kStep;
    return ticks > 1 && (math::magnitude(body.pv) * dt > 0.2f || math::magnitude(body.pw) * dt > 0.15f);
}

bool Simulation::steady(const Body& body, int ticks) {
    const float margin = math::magnitude(body.w) > 0.01f ? 0.6615f : 0.5975f;
    const float dt = float(ticks) * kStep;
    const Vector3 move = math::scale(math::add(body.v, body.pv), dt), turn = math::scale(body.pw, dt);
    if (std::fabs(move.x) + std::fabs(move.y) + std::fabs(move.z) + math::magnitude(turn) * (body.radius + margin) < 0.25f * margin)
        return true;
    Vector3 low{kNoLimit, kNoLimit, kNoLimit}, high{-kNoLimit, -kNoLimit, -kNoLimit};
    for (const Body::Member& member : body.members) {
        const auto it = colliders.find(member.id);
        if (it == colliders.end())
            continue;
        const Collider& c = it->second;
        const auto& r = member.local.r;
        const Vector3 s = c.size, at = member.local.position;
        const float x = s.x + margin, y = s.y + margin, z = s.z + margin;
        Vector3 half{(std::fabs(r[0]) * x + std::fabs(r[1]) * y + std::fabs(r[2]) * z) / 2,
            (std::fabs(r[3]) * x + std::fabs(r[4]) * y + std::fabs(r[5]) * z) / 2,
            (std::fabs(r[6]) * x + std::fabs(r[7]) * y + std::fabs(r[8]) * z) / 2};
        if (c.form == 0) {
            const float d = (std::min({s.x, s.y, s.z}) + margin) / 2;
            half = {d, d, d};
        }
        low = {std::min(low.x, at.x - half.x), std::min(low.y, at.y - half.y), std::min(low.z, at.z - half.z)};
        high = {std::max(high.x, at.x + half.x), std::max(high.y, at.y + half.y), std::max(high.z, at.z + half.z)};
    }
    const Vector3 size = math::sub(high, low), ends{(std::fabs(turn.y) * size.z + std::fabs(turn.z) * size.y) / 2,
        (std::fabs(turn.z) * size.x + std::fabs(turn.x) * size.z) / 2, (std::fabs(turn.x) * size.y + std::fabs(turn.y) * size.x) / 2};
    const float x = 1 - (std::fabs(move.x) + ends.x) / size.x, y = 1 - (std::fabs(move.y) + ends.y) / size.y,
                z = 1 - (std::fabs(move.z) + ends.z) / size.z;
    return x > 0 && y > 0 && z > 0 && x * y * z > (ticks == kTicks ? 0.5f : 0.25f);
}

// leakd.fr
void Simulation::takeImpulses() {
    bool released = false;
    for (const Impulse& impulse : impulses) {
        const InstanceRef part = impulse.part.lock();
        const InstanceRef model = part && !bodyOf(part) ? characterOf(part) : nullptr;
        const InstanceRef humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
        const auto walker = humanoid ? walkers.find(humanoid->id) : walkers.end();
        if (walker == walkers.end() || !holds(humanoid))
            continue;
        const InstanceRef root = assemblyRoot(env, part);
        if (!root || flag(*root, "Anchored"))
            continue;
        walker->second.loose = true;
        walker->second.calm = 0;
        release(walker->second, root);
        released = true;
    }
    if (released)
        sync();
    for (const Impulse& impulse : impulses) {
        InstanceRef part = impulse.part.lock();
        Body* body = part ? bodyOf(part) : nullptr;
        if (!body || !finite(impulse.linear) || !finite(impulse.angular))
            continue;
        if (!body->awake)
            wake(*body);
        InstanceRef root = body->root.lock();
        if (!root)
            continue;
        root->properties["AssemblyLinearVelocity"] =
            math::add(vectorOf(*root, "AssemblyLinearVelocity"), math::scale(impulse.linear, body->invMass));
        body->struck = math::add(body->struck, math::scale(impulse.linear, body->invMass));
        body->spun = math::add(body->spun, body->turn(impulse.angular));
    }
    impulses.clear();
}

void Simulation::stepBodies(lua_State*) {
    std::vector<Body*> awake;
    for (auto& [key, body] : bodies) {
        body.moved = false;
        if (body.awake && simulatedHere(body.pose.position))
            awake.push_back(&body);
    }
    if (awake.empty())
        return;
    InstanceRef world = getService(env, "Workspace");
    float gravity = float(number(*world, "Gravity"));
    for (Body* body : awake) {
        refresh(*body);
        settle(*body);
    }
    ++steps;
    if (warm.size() > 200'000)
        warm.clear();

// by Prostone
    std::vector<Pair> pairs;
    std::set<std::pair<uint64_t, uint64_t>> seen;
    std::vector<Link> links;
    std::unordered_set<const Instance*> linked;
    std::set<std::pair<uint64_t, uint64_t>> apart;
    std::vector<Collider*> near;
    frameWork = 0;
    auto freeze = [](Body& body) {
        body.gaveUp = true;
        body.awake = false;
        body.v = body.w = {0, 0, 0};
        body.moved = true;
    };
    for (size_t i = 0; i < awake.size(); ++i) {
        Body& body = *awake[i];
        if (frameWork > kFrameBudget || work > kBudget) {
            freeze(body);
            continue;
        }
        size_t before = links.size();
        gatherLinks(body, links, linked);
        for (size_t l = before; l < links.size(); ++l)
            for (Body* other : {links[l].a, links[l].b, links[l].led})
                if (other && !other->awake) {
                    wake(*other);
                    refresh(*other);
                    awake.push_back(other);
                }
        float reach = (math::magnitude(body.v) + math::magnitude(body.w) * body.radius) * kFrame * 1.5f + 0.2f;
        reach = std::min(reach, 64.0f);
        for (const Body::Member& member : body.members) {
            auto found = colliders.find(member.id);
            InstanceRef part = member.part.lock();
            if (found == colliders.end() || !part)
                continue;
            Collider& c = found->second;
            examined.insert(c.id);
            if (holdsJoints(env, part))
                for (const InstanceRef& joint : jointsOf(env, part))
                    if (joint->isA("NoCollisionConstraint") && flag(*joint, "Enabled")) {
                        auto [p0, p1] = jointEnds(*joint);
                        if (p0 && p1)
                            apart.insert(std::minmax(p0->id, p1->id));
                    }
            query({c.low.x - reach, c.low.y - reach, c.low.z - reach}, {c.high.x + reach, c.high.y + reach, c.high.z + reach}, near);
            frameWork += near.size();
            work += near.size();
            if (near.size() > kCrowd && !c.large) {
                freeze(body);
                break;
            }
            int taken = 0;
            for (Collider* other : near) {
                if (taken >= kMaxContacts || pairs.size() >= kMaxPairs)
                    break;
                if (other->id == c.id || (other->body == body.key && c.body == body.key))
                    continue;
                ++taken;
                if (!seen.insert(std::minmax(c.id, other->id)).second)
                    continue;
                if (other->body) {
                    auto it = bodies.find(other->body);
                    if (it != bodies.end() && !it->second.awake && !it->second.gaveUp &&
                        math::magnitude(math::sub(body.v, it->second.v)) + math::magnitude(body.w) > 1.0f) {
                        wake(it->second);
                        refresh(it->second);
                        awake.push_back(&it->second);
                    }
                }
                pairs.push_back(c.id < other->id ? Pair{&c, other} : Pair{other, &c});
            }
        }
    }

// made by Prostone - leakd.fr
    std::erase_if(awake, [](const Body* body) { return !body->awake; });
    std::unordered_map<Body*, Body*> parent;
    for (Body* body : awake)
        parent[body] = body;
    auto find = [&](Body* b) {
        while (parent[b] != b) {
            parent[b] = parent[parent[b]];
            b = parent[b];
        }
        return b;
    };
    auto unite = [&](Body* a, Body* b) {
        if (!a || !b || !parent.count(a) || !parent.count(b))
            return;
        Body* ra = find(a);
        Body* rb = find(b);
        if (ra != rb)
            parent[ra->key > rb->key ? ra : rb] = ra->key > rb->key ? rb : ra;
    };
    auto movingBody = [&](const Collider* c) -> Body* {
        if (!c->body)
            return nullptr;
        auto it = bodies.find(c->body);
        return it != bodies.end() && it->second.awake ? &it->second : nullptr;
    };
    for (const Pair& pair : pairs)
        if (pair.a->collides && pair.b->collides)
            unite(movingBody(pair.a), movingBody(pair.b));
    for (const Link& l : links) {
        unite(l.a, l.b);
        unite(l.led, l.b);
    }
    std::map<uint64_t, std::vector<Body*>> islands;
    for (Body* body : awake)
        islands[find(body)->key].push_back(body);
    std::unordered_map<uint64_t, std::vector<Pair>> islandPairs;
    for (const Pair& pair : pairs) {
        Body* body = movingBody(pair.a);
        if (!body)
            body = movingBody(pair.b);
        if (body && pair.a->collides && pair.b->collides && !apart.count(std::minmax(pair.a->id, pair.b->id)))
            islandPairs[find(body)->key].push_back(pair);
    }
    std::unordered_map<uint64_t, std::vector<Link>> islandLinks;
    for (Link& l : links) {
        Body* body = l.a ? l.a : l.b;
        if (body)
            islandLinks[find(body)->key].push_back(l);
    }

// LeakD Env Logger
    for (auto& [key, island] : islands) {
        if (work > kBudget) {
            for (Body* body : island)
                freeze(*body);
            continue;
        }
        std::vector<Pair>& meeting = islandPairs[key];
        std::vector<Link>& constraints = islandLinks[key];
        int ticks = kTicks, hold = 0, finest = kTicks;
        bool fresh = false;
        for (Body* body : island) {
            ticks = std::min(ticks, body->ticks);
            hold = std::max(hold, body->hold);
            fresh = fresh || body->fresh;
            body->fresh = false;
        }
        for (const Link& l : constraints) {
            if (l.kind == Link::Kind::Hinge && l.a && l.b)
                hold = fresh ? std::max(hold, kTicks) : hold;
            else
                finest = std::min(finest, l.finest);
        }
        for (const Body* body : island)
            if (const Walker* w = body->steered)
                finest = std::min(finest, w->legs && !w->fine ? 2 : 1);
        const auto allSteady = [&](int length) {
            return std::all_of(island.begin(), island.end(), [&](const Body* body) { return !closing(*body, length) && steady(*body, length); });
        };
        for (int i = 0; i < kTicks; ++i, --hold) {
            const int tick = (firstTick + i) % kTicks;
            ticks = std::min(ticks, finest);
            if (ticks < finest && hold <= 0 && (i > 0 || !fresh)) {
                int longest = finest;
                while (longest > ticks && !allSteady(longest))
                    longest /= 2;
                if (tick % longest == 0)
                    ticks = longest;
            }
            if (tick % ticks)
                continue;
            const float dt = float(ticks) * kStep;
            work += island.size() + 8 * meeting.size() + 2 * constraints.size();
            std::vector<Contact> contacts;
            std::vector<Depth> depths;
            for (const Pair& pair : meeting) {
                geometry::Manifold manifold;
                if (!geometry::collide(pair.a->shape, pair.a->frame, pair.b->shape, pair.b->frame, kTouch, manifold) ||
                    !manifold.count)
                    continue;
                Body* a = movingBody(pair.a);
                Body* b = movingBody(pair.b);
                if (!a && !b)
                    continue;
                float weightF = pair.a->frictionWeight + pair.b->frictionWeight;
                float weightE = pair.a->elasticityWeight + pair.b->elasticityWeight;
                float mu = weightF > 0 ? (pair.a->friction * pair.a->frictionWeight + pair.b->friction * pair.b->frictionWeight) / weightF
                                       : 0;
                float e = weightE > 0
                              ? (pair.a->elasticity * pair.a->elasticityWeight + pair.b->elasticity * pair.b->elasticityWeight) / weightE
                              : 0;
                Vector3 n = manifold.normal;
                if (!facing(*pair.a, *pair.b, n))
                    continue;
                float depth = 0;
                for (int i = 0; i < manifold.count; ++i) {
                    const geometry::ContactPoint& point = manifold.points[i];
                    Contact c{a, b, n, {}, {}, {}, {}};
                    c.ra = a ? math::sub(point.position, a->pose.position) : Vector3{0, 0, 0};
                    c.rb = b ? math::sub(point.position, b->pose.position) : Vector3{0, 0, 0};
                    c.mu = mu;
                    Vector3 v = relative(a, b, c.ra, c.rb);
                    float vn = math::dot(v, n);
                    c.target = vn < -std::max(kBounceSpeed, gravity * kFrame) ? -e * vn : 0;
                    Vector3 tangent = math::sub(v, math::scale(n, vn));
                    float speed = math::magnitude(tangent);
                    if (speed > 0.05f) {
                        c.t1 = math::scale(tangent, 1 / speed);
                    } else {
                        Vector3 other = std::fabs(n.x) < 0.7f ? Vector3{1, 0, 0} : Vector3{0, 1, 0};
                        c.t1 = math::unit(math::cross(n, other));
                    }
                    c.t2 = math::cross(n, c.t1);
                    c.massN = effectiveMass(a, b, c.ra, c.rb, n);
                    c.massT1 = effectiveMass(a, b, c.ra, c.rb, c.t1);
                    c.massT2 = effectiveMass(a, b, c.ra, c.rb, c.t2);
                    c.key = (pair.a->id * 1000003ull ^ pair.b->id) * 1000003ull ^ point.feature;
                    contacts.push_back(c);
                    depth = std::max(depth, -point.separation);
                }
                depths.push_back({a, b, n, depth});
            }
            std::vector<Rows> holding;
            for (Body* body : island) {
                body->v0 = body->v;
                body->w0 = math::add(body->w, body->spun);
                body->pv = body->pw = {0, 0, 0};
                body->w = math::add(math::scale(body->w, 1 / (1 + kSpinLoss * dt)), body->spun);
                body->spun = {0, 0, 0};
                soakAndFall(*body, dt, gravity);
                body->dampened = {0, 0, 0};
                if (body->steered)
                    steer(*body, ticks, gravity);
                body->struck = {0, 0, 0};
            }
            prepareLinks(constraints, dt, gravity, holding);
            for (Body* body : island) {
                settle(*body);
                body->worldInverse();
            }
            for (Contact& c : contacts) {
                auto it = warm.find(c.key);
                if (c.target != 0 || it == warm.end() || it->second.frame + 1 < steps)
                    continue;
                c.jn = it->second.normal;
                c.j1 = math::dot(it->second.friction, c.t1);
                c.j2 = math::dot(it->second.friction, c.t2);
                apply(c, math::add(math::scale(c.n, c.jn), math::add(math::scale(c.t1, c.j1), math::scale(c.t2, c.j2))));
            }
            const auto joints = std::count_if(holding.begin(), holding.end(), [](const Rows& rows) { return !rows.places; });
            const int turns = contacts.empty() && joints <= 1 ? 1 : kIterations;
            for (int iteration = 0; iteration < turns; ++iteration) {
                for (Rows& rows : holding)
                    solve(rows);
                if (iteration)
                    std::reverse(contacts.begin(), contacts.end());
                for (Contact& c : contacts) {
                    float vn = math::dot(relative(c.a, c.b, c.ra, c.rb), c.n);
                    float before = c.jn;
                    c.jn = std::max(before + (c.target - vn) * c.massN, 0.0f);
                    apply(c, math::scale(c.n, c.jn - before));
                }
                for (Contact& c : contacts) {
                    float limit = c.mu * c.jn;
                    for (auto [t, mass, j] : {std::tuple<Vector3, float, float*>{c.t1, c.massT1, &c.j1},
                             std::tuple<Vector3, float, float*>{c.t2, c.massT2, &c.j2}}) {
                        float vt = math::dot(relative(c.a, c.b, c.ra, c.rb), t);
                        float before = *j;
                        *j = std::clamp(before - vt * mass, -limit, limit);
                        apply(c, math::scale(t, *j - before));
                    }
                }
            }
            for (const Rows& rows : holding)
                if (rows.bent >= 0)
                    kept[rows.joint].load =
                        float(std::hypot(rows.row[rows.bent].impulse, rows.row[rows.bent + 1].impulse)) / dt;
            for (const Contact& c : contacts)
                warm[c.key] = {c.jn, math::add(math::scale(c.t1, c.j1), math::scale(c.t2, c.j2)), steps};
            for (Body* body : island) {
                settle(*body);
                integrate(*body, dt);
            }
            pushOut(depths);
            for (Body* body : island)
                follow(*body);
            if (ticks > 1 && !allSteady(ticks)) {
                const bool far = std::any_of(island.begin(), island.end(), [&](const Body* body) { return closing(*body, ticks); });
                ticks = far ? 1 : ticks / 2;
                hold = kHoldTicks + ticks;
            }
        }
        for (Body* body : island) {
            body->ticks = ticks;
            body->hold = std::max(hold, 0);
            paces[body->key] = {body->ticks, body->hold, body->mass, body->members.size()};
        }
        bool still = true;
        for (Body* body : island) {
            bool quiet = math::magnitude(body->v) < kSleepSpeed && math::magnitude(body->w) < kSleepSpeed &&
                         math::magnitude(body->pv) < kSleepSpeed && math::magnitude(body->pw) < kSleepSpeed && !body->steered &&
                         !driven(*body);
            body->still = quiet ? body->still + 1 : 0;
            still = still && body->still >= kSleepFrames;
        }
        if (still)
            for (Body* body : island) {
                body->awake = false;
                body->v = body->w = {0, 0, 0};
                body->moved = true;
            }
    }
}

// by LeakD
void Simulation::follow(const Body& body) {
    for (const Body::Member& member : body.members)
        if (auto it = colliders.find(member.id); it != colliders.end())
            it->second.frame = math::compose(body.pose, member.local);
}

void Simulation::writeBack(Body& body) {
    InstanceRef root = body.root.lock();
    if (!root || !finite(body.pose.position))
        return;
    body.written = math::compose(body.pose, body.rootLocal);
    for (const Body::Member& member : body.members) {
        InstanceRef part = member.part.lock();
        if (!part)
            continue;
        place(part, part == root ? body.written : math::compose(body.pose, member.local));
        if (auto it = colliders.find(member.id); it != colliders.end())
            place(it->second, part);
    }
    root->properties["AssemblyLinearVelocity"] = body.v;
    root->properties["AssemblyAngularVelocity"] = body.w;
}

namespace {

bool listens(const InstanceRef& part) {
    for (const char* event : {"Touched", "TouchEnded"})
        if (auto it = part->signals.find(event); it != part->signals.end() && it->second->hasListeners())
            return true;
    return false;
}

}

void Simulation::touch(const InstanceRef& a, const InstanceRef& b) {
    touchedNow.insert(std::minmax(a->id, b->id));
}

void Simulation::reportTouches(lua_State* L) {
    std::vector<Collider*> near;
    uint64_t looked = 0;
    for (uint64_t id : examined) {
        if (looked > kFrameBudget)
            break;
        auto it = colliders.find(id);
        if (it == colliders.end() || !it->second.touches)
            continue;
        Collider& c = it->second;
        InstanceRef part = c.part.lock();
        if (!part)
            continue;
        bool mine = listens(part);
        query({c.low.x - 0.01f, c.low.y - 0.01f, c.low.z - 0.01f}, {c.high.x + 0.01f, c.high.y + 0.01f, c.high.z + 0.01f}, near);
        looked += near.size();
        for (Collider* other : near) {
            if (other->id == c.id || !other->touches || (c.body && other->body == c.body) || (c.walker && other->walker))
                continue;
            InstanceRef second = other->part.lock();
            if (!second || (!mine && !listens(second)) || touchedNow.count(std::minmax(c.id, other->id)))
                continue;
            geometry::Manifold manifold;
            if (geometry::collide(c.shape, c.frame, other->shape, other->frame, kTouch, manifold) && manifold.count &&
                facing(c, *other, manifold.normal))
                touch(part, second);
        }
    }
    InstanceRef filled = ground();
    auto part = [&](uint64_t id) -> InstanceRef {
        if (filled && id == filled->id)
            return filled;
        auto it = colliders.find(id);
        return it == colliders.end() ? nullptr : it->second.part.lock();
    };
    const auto still = [&](uint64_t id) {
        const auto it = colliders.find(id);
        return it != colliders.end() && !it->second.body && !it->second.walker;
    };
    for (auto it = touching.begin(); it != touching.end();) {
        const auto [a, b] = it->first;
        Met& met = it->second;
        const InstanceRef first = met.first.lock(), second = met.second.lock();
        const bool here = part(a) && part(b);
        if (here && first && second && !(flag(*first, "CanTouch") && flag(*second, "CanTouch"))) {
            met.mute = true;
            met.off = {met.off[0] || !flag(*first, "CanTouch"), met.off[1] || !flag(*second, "CanTouch")};
            ++it;
            continue;
        }
        const bool on = here && !broken.count(it->first) && !(still(a) && still(b)) &&
                        std::array{bondOf(first), bondOf(second)} == met.bonds &&
                        (touchedNow.count(it->first) || !(examined.count(a) || examined.count(b)));
        if (on && met.mute && !met.solid && touchedNow.count(it->first)) {
            met.mute = false;
            met.back = true;
        }
        if (on && !met.mute) {
            ++it;
            continue;
        }
        const bool told = !met.mute || (met.solid && touchedNow.count(it->first));
        for (const auto [one, other] : {std::pair{a, b}, std::pair{b, a}})
            if (const auto known = partners.find(one); known != partners.end() && known->second.erase(other) && known->second.empty())
                partners.erase(known);
        it = touching.erase(it);
        if (told && first && second) {
            fire(L, first, "TouchEnded", {second});
            fire(L, second, "TouchEnded", {first});
        }
    }
    for (const auto& pair : touchedNow) {
        const InstanceRef first = part(pair.first), second = part(pair.second);
        if (!first || !second)
            continue;
        if (const auto known = touching.find(pair); known != touching.end()) {
            if (Met& met = known->second; met.back) {
                if (met.off[0])
                    fire(L, first, "Touched", {second});
                if (met.off[1])
                    fire(L, second, "Touched", {first});
                met.back = false;
                met.off = {};
            }
            continue;
        }
        touching[pair] = {first, second, {bondOf(first), bondOf(second)}, flag(*first, "CanCollide") && flag(*second, "CanCollide")};
        partners[pair.first].insert(pair.second);
        partners[pair.second].insert(pair.first);
        fire(L, first, "Touched", {second});
        fire(L, second, "Touched", {first});
    }
    touchedNow.clear();
    broken.clear();
    examined.clear();
}

// Discord: prostone_hel - leakd.fr
uint64_t Simulation::bondOf(const InstanceRef& part) {
    if (const InstanceRef character = part->isA("Terrain") ? nullptr : characterOf(part))
        return character->id << 1;
    const auto it = colliders.find(part->id);
    const auto body = it == colliders.end() ? bodies.end() : bodies.find(it->second.body);
    const uint64_t held = body == bodies.end() ? 0 : body->first * 1000003ull + body->second.members.size();
    return held << 1 | uint64_t(flag(*part, "CanCollide"));
}

void Simulation::parting(const InstanceRef& part, bool gone) {
    const auto known = partners.find(part->id);
    if (known == partners.end())
        return;
    const Collider* mine = gone ? nullptr : colliderOf(part);
    Vector3 low, high;
    if (mine)
        geometry::bounds(mine->shape, partCFrame(*part), low, high);
    for (const uint64_t id : known->second) {
        const auto other = colliders.find(id);
        if (!mine || (other != colliders.end() && !overlaps(other->second, low, high)))
            broken.insert(std::minmax(part->id, id));
    }
}

void Simulation::removeFallen(lua_State* L) {
    std::vector<InstanceRef> gone;
    for (auto& [key, body] : bodies) {
        if (!body.moved)
            continue;
        for (const Body::Member& member : body.members)
            if (InstanceRef part = member.part.lock(); part && partCFrame(*part).position.y < fallen)
                gone.push_back(part);
    }
    for (const InstanceRef& part : gone) {
        if (const InstanceRef model = characterOf(part))
            if (const InstanceRef humanoid = model->findFirstChildOfClass("Humanoid"))
                changeHealth(L, humanoid, 0);
        setParent(L, part, nullptr);
        changed(L, part);
    }
}

double Simulation::next(double at) {
    if (active) {
        if (!dirty.empty() || !impulses.empty() || !motors.empty() || !turning.empty() || walking() ||
            terrainRevision(ground()) != terrainKnown)
            return at;
        for (const auto& [key, body] : bodies)
            if (body.awake)
                return at;
    }
    return std::numeric_limits<double>::infinity();
}

// by LeakD - leakd.fr
bool Simulation::wanted(double at) {
    if (next(at) > at)
        return false;
    auto heard = [](const InstanceRef& inst) {
        for (InstanceRef a = inst; a; a = a->parent.lock())
            for (const auto& [name, signal] : a->signals)
                if (signal->hasListeners())
                    return true;
        return false;
    };
    for (const auto& [id, weak] : dirty)
        if (InstanceRef part = weak.lock(); part && heard(part))
            return true;
    for (const auto& [key, body] : bodies)
        if (body.awake)
            for (const Body::Member& member : body.members)
                if (InstanceRef part = member.part.lock(); part && heard(part))
                    return true;
    for (const auto& [id, walker] : walkers)
        if (InstanceRef humanoid = walker.humanoid.lock(); humanoid && (walker.stirred || walker.moving || walker.air || getsUp(humanoid, walker)) && heard(humanoid))
            return true;
    return false;
}

void Simulation::prepare(lua_State* L) {
    if (!active)
        return;
    if (!scanned)
        scan();
    now = env.scheduler->time();
    sync();
    lookAtEarth();
    decideWalkers(L);
}

void Simulation::lookAtEarth() {
    const uint64_t revision = terrainRevision(ground());
    if (revision == terrainKnown && earth.size() <= 20'000)
        return;
    earth.clear();
    if (revision != terrainKnown) {
        for (auto& [key, body] : bodies)
            wake(body);
        for (auto& [id, walker] : walkers)
            walker.grounded = false;
    }
    terrainKnown = revision;
}

// leakd.fr
void Simulation::advance(lua_State* L, double at) {
    now = at;
    unstepped.clear();
    unseen.clear();
    snapped.clear();
    if (!active) {
        const InstanceRef workspace = motors.empty() ? nullptr : getService(env, "Workspace");
        for (const InstanceRef& motor : std::vector<InstanceRef>(std::move(motors)))
            if (!partOf(*motor, workspace.get()))
                transformTaken(L, motor);
        dirty.clear();
        impulses.clear();
        motors.clear();
        hurried.clear();
        return;
    }
    InstanceRef world = getService(env, "Workspace");
    double height = number(*world, "FallenPartsDestroyHeight");
    fallen = float(height);
    if (!scanned)
        scan();
    for (const InstanceRef& motor : std::vector<InstanceRef>(std::move(motors)))
        transformTaken(L, motor);
    motors.clear();
    for (const auto& [id, weak] : std::map<uint64_t, std::weak_ptr<Instance>>(turning))
        if (InstanceRef motor = weak.lock(); !motor || !motorTurned(L, motor))
            turning.erase(id);
    sync();
    hurried.clear();
    parted.clear();
    gone.clear();
    lookAtEarth();
    takeImpulses();
    stepWalkers(L);
    stepBodies(L);
    for (auto& [key, body] : bodies)
        if (body.moved)
            writeBack(body);
    reportTouches(L);
    for (const InstanceRef& mover : std::exchange(arrived, {}))
        fire(L, mover, "ReachedTarget", {});
    removeFallen(L);
}

Simulation& simulationOf(Env& env) {
    return *static_cast<Simulation*>(env.scheduler->simulation());
}

// by Prostone
}

namespace rbx::services {
namespace {

void partReshaped(lua_State* L, const InstanceRef& part, const Variant&) { physicsChanged(L, part); }

void partChanged(lua_State* L, const InstanceRef& part, const Variant&) {
    auto& unseen = sim::simulationOf(envOf(L)).unseen;
    const bool was = unseen.count(part->id) != 0;
    physicsChanged(L, part);
    if (!was)
        unseen.erase(part->id);
}

void speedGiven(lua_State* L, const InstanceRef& part, const Variant& value) {
    physicsHurried(envOf(L), part);
    partChanged(L, part, value);
}

void humanoidChanged(lua_State* L, const InstanceRef& humanoid, const Variant&) {
    sim::Simulation& world = sim::simulationOf(envOf(L));
    world.walker(humanoid).stirred = true;
    world.active = true;
}

void humanoidSteered(lua_State* L, const InstanceRef& humanoid, const Variant& value) {
    humanoidChanged(L, humanoid, value);
    if (const Vector3* direction = std::get_if<Vector3>(&value); direction && sim::math::dot(*direction, *direction) > 0)
        sim::simulationOf(envOf(L)).walker(humanoid).moving = false;
}

}

bool humanoidActs(lua_State* L, const InstanceRef& humanoid) {
    const InstanceRef model = humanoid->parent.lock();
    if (!model || (model->builtIn && model != character(envOf(L))))
        return false;
    humanoidChanged(L, humanoid, Variant{});
    sim::simulationOf(envOf(L)).lies(humanoid);
    return true;
}

void openSimulation(Env& env) {
    env.scheduler->setSimulation(std::make_shared<sim::Simulation>(env));
    sim::registerSeats();
    sim::openMovers();
    openPathfinding(env);
    for (const char* key : {"Anchored", "CanCollide", "CanTouch", "Massless", "RootPriority", "CustomPhysicalProperties", "Material"})
        registerPropertyHook("BasePart", key, partChanged);
    registerPropertyHook("BasePart", "Size", partReshaped);
    for (const char* key : {"AssemblyLinearVelocity", "AssemblyAngularVelocity"})
        registerPropertyHook("BasePart", key, speedGiven);
    registerPropertyHook("Part", "Shape", partReshaped);
    registerPropertyHook("Humanoid", "MoveDirection", humanoidSteered);
    for (const char* key : {"Jump", "HipHeight"})
        registerPropertyHook("Humanoid", key, humanoidChanged);
}

// made by Prostone - leakd.fr
void physicsPlaced(Env& env, const InstanceRef& part) {
    sim::simulationOf(env).snapped.erase(part->id);
    sim::simulationOf(env).parting(part, false);
    physicsHurried(env, part);
}

void physicsHurried(Env& env, const InstanceRef& part) {
    auto& hurried = sim::simulationOf(env).hurried;
    if (hurried.size() < 100'000)
        hurried.insert(part->id);
}

void physicsChanged(lua_State* L, const InstanceRef& part) {
    sim::simulationOf(envOf(L)).changed(L, part);
}

void physicsImpulse(lua_State* L, const InstanceRef& part, const Vector3& linear, const Vector3& angular) {
    sim::Simulation& world = sim::simulationOf(envOf(L));
    InstanceRef space = getService(envOf(L), "Workspace");
    if (!space || !part->isDescendantOf(space.get()) || world.impulses.size() >= 100'000)
        return;
    if (!world.bodyOf(part))
        world.changed(L, part);
    world.impulses.push_back({part, linear, angular});
}

bool unseen(Env& env, const InstanceRef& part) { return sim::simulationOf(env).unseen.count(part->id) != 0; }

void allSeen(Env& env) { sim::simulationOf(env).unseen.clear(); }

bool unstepped(Env& env, const InstanceRef& part) {
    return sim::simulationOf(env).unstepped.count(part->id) != 0;
}

}
