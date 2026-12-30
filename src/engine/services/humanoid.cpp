// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/session.h"
#include "engine/services/simulation.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace rbx::services::sim {
namespace {

constexpr float kReach = 1.0f;
constexpr float kStepReach = 1.91f;
constexpr float kFootprint = 0.35f;
constexpr float kSlow = 5;
constexpr float kLegGain = 300.0f / 11, kLegRate = 1030.0f / 7;
constexpr float kLegPull = 90.0f / 11;
constexpr float kPace = 0.625f;
constexpr float kUpright = 5000, kUprightDrag = 100;
constexpr float kUprightest = 0.99999f;
constexpr float kTurnRate = 8.74f;
constexpr float kTurnGain = 8.2f, kTurnDrag = 0.5923f;
constexpr int kAirFrames = 7;
constexpr int kCalmFrames = 30;
constexpr float kArrived = 1;
constexpr double kMoveTimeout = 8;
constexpr float kAirControl = 2.0f / 11;
constexpr float kClimb = 0.7f;
constexpr float kClimbShare = 0.625f;
constexpr float kLadderReach = 1.3f;
constexpr float kTrussGap = 0.7f, kRungGap = 0.77f;
constexpr float kSwimDepth = 4.2f;
constexpr float kSwimGain = 40.6f;

InstanceRef rootPart(const InstanceRef& model) {
    if (!model)
        return nullptr;
    if (InstanceRef primary = link(*model, "PrimaryPart"))
        return primary;
    InstanceRef root = model->findFirstChild("HumanoidRootPart");
    return root && root->isA("BasePart") ? root : nullptr;
}

std::string_view item(const Instance& inst, const char* property) {
    Variant v = getProperty(inst, property);
    const EnumValue* e = std::get_if<EnumValue>(&v);
    return e && e->item ? std::string_view(e->item->name) : std::string_view();
}

// by LeakD
float bounded(const Instance& inst, const char* property, float fallback, float most) {
    Variant v = getProperty(inst, property);
    const double* d = std::get_if<double>(&v);
    return d && !std::isnan(*d) ? float(std::clamp(*d, -double(most), double(most))) : fallback;
}

void set(lua_State* L, const InstanceRef& inst, const char* name, const Variant& value) {
    setProperty(L, inst, name, value);
}

int seating = 0;
struct AtWork {
    AtWork() { ++seating; }
    AtWork(const AtWork&) = delete;
    ~AtWork() { --seating; }
};

Vector3 flat(const Vector3& v) { return {v.x, 0, v.z}; }

float jumpSpeed(const Instance& humanoid, float gravity) {
    if (flag(humanoid, "UseJumpPower"))
        return 1.06f * std::max(bounded(humanoid, "JumpPower", 50, 10000), 0.0f);
    const float height = bounded(humanoid, "JumpHeight", 7.2f, 1e6f);
    return height > 0 && gravity > 0 ? std::sqrt(2 * gravity * height) : 0;
}

Vector3 shorten(const Vector3& v) {
    const float length = math::magnitude(v);
    return length > 1 ? math::scale(v, 1 / length) : v;
}

float yawOf(const Vector3& direction) { return std::atan2(-direction.x, -direction.z); }

float onLegs(float rise, float left, float gravity, float dt) {
    const float fall = gravity * dt;
    constexpr float close = 1e-3f;
    if (left < close && rise > kLegPull)
        return rise - fall;
    const float push = (std::max(left * kLegGain, -kLegPull) - rise) * (1 - std::exp(-kLegRate * dt)) + fall;
    return rise - fall + (left < -close ? std::min(push, 0.0f) : push);
}

Vector3 onSlope(const Vector3& direction, const Vector3& normal, float steepest) {
    if (normal.y > 0.9999f || normal.y < 1e-3f || math::dot(direction, direction) < 1e-6f)
        return direction;
    if (const Vector3 down = flat(normal); normal.y < std::cos(steepest * 3.14159265f / 180)) {
        const float up = -math::dot(direction, down) / math::dot(down, down);
        return up > 0 ? math::add(direction, math::scale(down, up)) : direction;
    }
    const Vector3 along = math::sub(direction, math::scale(normal, math::dot(direction, normal)));
    return math::scale(flat(along), math::magnitude(direction) / math::magnitude(along));
}

// Discord: prostone_hel - leakd.fr
bool limpIn(std::string_view state) {
    return state == "PlatformStanding" || state == "Physics" || state == "Ragdoll" || state == "FallingDown" || state == "Dead";
}

bool isLimp(const InstanceRef& humanoid) {
    const std::string state = humanoidState(humanoid);
    return limpIn(state) || (state == "Seated" && !link(*humanoid, "SeatPart"));
}

bool seated(const InstanceRef& seat, const InstanceRef& root) {
    return std::any_of(seat->children.begin(), seat->children.end(), [&](const InstanceRef& child) {
        return child->name == "SeatWeld" && child->isA("Weld") && link(*child, "Part1") == root;
    });
}

int seatSit(lua_State* L) {
    InstanceRef seat = self(L);
    InstanceRef humanoid = checkObject(L, 2);
    InstanceRef model = humanoid->parent.lock();
    if (humanoid->isA("Humanoid") && model && model == character(envOf(L)))
        seatHumanoid(L, seat, humanoid);
    return 0;
}

}

void registerSeats() {
    registerMethod("Seat", "Sit", seatSit);
    registerMethod("VehicleSeat", "Sit", seatSit);
}

float Simulation::ladder(const CFrame& root, const Vector3& size, float stand, const Vector3& toward, const Instance* model, bool holding,
    float& distance) {
    const Vector3& at = root.position;
    const float feet = at.y - stand, top = at.y + size.y / 2;
    const Vector3 way = math::scale(toward, kLadderReach);
    std::vector<Collider*> near;
    query({at.x + std::min(way.x, 0.0f), feet, at.z + std::min(way.z, 0.0f)}, {at.x + std::max(way.x, 0.0f), top, at.z + std::max(way.z, 0.0f)}, near);
    std::erase_if(near, [&](const Collider* c) {
        InstanceRef part = c->part.lock();
        return !part || !c->collides || c->material || part->isDescendantOf(model);
    });
    if (near.empty())
        return 0;
    int rungs = 0;
    bool gap = false, truss = false;
    float highest = feet;
    distance = kLadderReach;
    const float spacing = std::max(0.15f, (top - feet) / 64);
    for (float y = feet + 0.15f; y <= top; y += spacing) {
        float nearest = 2;
        const Collider* met = nullptr;
        for (const Collider* c : near) {
            float t;
            Vector3 normal;
            if (geometry::raycast(c->shape, c->frame, {at.x, y, at.z}, way, t, normal) && t < nearest)
                nearest = t, met = c;
        }
        if (!met) {
            gap = rungs > 0;
            continue;
        }
        if (!rungs || gap)
            ++rungs;
        gap = false;
        highest = y;
        distance = std::min(distance, nearest * kLadderReach);
        if (InstanceRef part = met->part.lock(); part && part->isA("TrussPart"))
            truss = true;
    }
    if (truss)
        return kTrussGap;
    const bool climbable = holding ? highest >= feet + 0.9f && rungs > 0 : rungs >= 2 && distance <= size.z / 2 + 0.25f;
    return climbable ? kRungGap : 0.0f;
}

// by LeakD - leakd.fr
Walker& Simulation::walker(const InstanceRef& humanoid) {
    auto [it, fresh] = walkers.try_emplace(humanoid->id);
    if (fresh) {
        it->second.humanoid = humanoid;
        if (InstanceRef root = rootPart(humanoid->parent.lock()))
            it->second.written = partCFrame(*root);
    }
    return it->second;
}

void Simulation::lies(const InstanceRef& humanoid) {
    const std::string state = humanoidState(humanoid);
    Walker& w = walker(humanoid);
    if (state != "FallingDown" && state != "Ragdoll") {
        w.down.clear();
    } else if (w.down != state) {
        w.down = state;
        w.fell = env.scheduler->time();
    }
}

bool Simulation::getsUp(const InstanceRef& humanoid, const Walker& w) {
    return !w.down.empty() && humanoidStateEnabled(humanoid, "GettingUp");
}

bool Simulation::walking() const {
    for (const auto& [id, w] : walkers) {
        InstanceRef humanoid = w.humanoid.lock();
        if (!humanoid)
            continue;
        if (w.fresh || w.stirred || w.moving || w.jumping || w.takeoff || w.landing || w.speed > 1e-3f || getsUp(humanoid, w) ||
            humanoidState(humanoid) == "GettingUp")
            return true;
        InstanceRef root = rootPart(humanoid->parent.lock());
        if (!root || flag(*root, "Anchored") || link(*humanoid, "SeatPart"))
            continue;
        const bool limp = !flag(*humanoid, "EvaluateStateMachine") || isLimp(humanoid);
        if (w.loose || limp) {
            const auto collider = colliders.find(root->id);
            const auto body = collider == colliders.end() ? bodies.end() : bodies.find(collider->second.body);
            if (!limp || !w.limp || !w.loose || (body != bodies.end() && body->second.awake))
                return true;
            continue;
        }
        Vector3 direction = vectorOf(*humanoid, "MoveDirection");
        if (!w.grounded || vectorOf(*root, "AssemblyLinearVelocity").y != 0 || (flag(*humanoid, "Jump") && humanoidStateEnabled(humanoid, "Jumping")) || math::dot(direction, direction) > 0 || !identical(partCFrame(*root), w.written))
            return true;
    }
    return false;
}

// leakd.fr
bool Simulation::holds(const InstanceRef& humanoid) const {
    if (humanoidState(humanoid) == "Dead" || link(*humanoid, "SeatPart"))
        return false;
    const auto it = walkers.find(humanoid->id);
    return it == walkers.end() || !it->second.loose;
}

void Simulation::release(Walker& w, const InstanceRef& root) {
    w.spin = vectorOf(*root, "AssemblyAngularVelocity").y;
    for (const InstanceRef& part : assemblyOf(env, root)) {
        scripted.insert(part->id);
        dirty[part->id] = part;
    }
}

void Simulation::steer(Body& body, int ticks, float gravity) {
    const Walker& w = *body.steered;
    const auto it = colliders.find(w.root);
    if (it == colliders.end())
        return;
    const CFrame& root = it->second.frame;
    const float dt = float(ticks) * kStep;
    const Vector3 struck = std::exchange(body.struck, {});
    body.v = math::sub(body.v, struck);
    if (w.legs) {
        const float rise = body.v0.y - struck.y, stands = w.stands + math::dot(w.tilt, math::sub(root.position, w.from));
        body.v.y += onLegs(rise, stands - root.position.y, gravity, dt) - (rise - gravity * dt);
    }
    const Vector3 lean = math::cross(math::column(root.r, 1), {0, 1, 0});
    const float left = w.heads ? std::remainder(w.heading - yawOf(math::neg(math::column(root.r, 2))), 6.28318530718f) : 0;
    for (int i = 0; i < ticks; ++i) {
        const Vector3 missing = math::sub(w.wanted, flat(body.v));
        if (const float gap = math::magnitude(missing); gap > 1e-6f)
            body.v = math::add(body.v, math::scale(missing, std::min(w.grip, gap * kPace) / gap));
        body.w.x += (kUpright * lean.x - kUprightDrag * body.w.x) * kStep;
        body.w.z += (kUpright * lean.z - kUprightDrag * body.w.z) * kStep;
        if (w.turns)
            body.w.y += (kTurnGain * left - body.w.y) * kTurnDrag;
    }
    body.v = math::add(body.v, struck);
    const float swayed = 1 - std::pow(1 - kUprightDrag * kStep, float(ticks));
    body.dampened = {swayed, w.turns ? 1 - std::pow(1 - kTurnDrag, float(ticks)) : 0, swayed};
}

void Simulation::decideWalkers(lua_State* L) {
    std::vector<uint64_t> ids;
    for (const auto& [id, w] : walkers)
        ids.push_back(id);
    const InstanceRef world = getService(env, "Workspace");
    const float gravity = float(number(*world, "Gravity"));
    for (uint64_t id : ids) {
        const auto found = walkers.find(id);
        if (found == walkers.end())
            continue;
        Walker& w = found->second;
        const InstanceRef humanoid = w.humanoid.lock();
        if (!humanoid || humanoid->destroyed || !humanoid->isDescendantOf(world.get())) {
            walkers.erase(found);
            continue;
        }
        w.act = {};
        w.stirred = false;
        const bool fell = humanoidState(humanoid) == "Freefall";
        const InstanceRef model = humanoid->parent.lock(), root = rootPart(model);
        const std::string told = humanoidAsked(humanoid);
        std::string state = humanoidState(humanoid);
        const auto can = [&](const char* next) { return humanoidStateEnabled(humanoid, next); };
        const auto floorIs = [&](const api::EnumItem* material) {
            const api::Enum* materials = api::findEnum("Material");
            const api::EnumItem* item = material ? material : materials->byName("Air");
            Variant old = getProperty(*humanoid, "FloorMaterial");
            const EnumValue* e = std::get_if<EnumValue>(&old);
            if (!e || e->item != item)
                set(L, humanoid, "FloorMaterial", EnumValue{materials, item});
        };
        const auto enter = [&](const char* next) {
            if (state != next && can(next) && (limpIn(next) || std::string_view(next) == "Seated"))
                floorIs(nullptr);
            setHumanoidState(L, humanoid, next);
            state = humanoidState(humanoid);
        };
        const auto jumps = [&] { return flag(*humanoid, "Jump") && can("Jumping"); };
        const auto letGo = [&] { set(L, humanoid, "Jump", false); };
        const auto gaveUp = [&] {
            if (w.moving && now - w.moveStart >= kMoveTimeout) {
                w.moving = false;
                fire(L, humanoid, "MoveToFinished", {false});
            }
        };

// by Prostone
        const bool runs = flag(*humanoid, "EvaluateStateMachine");
        if (runs && state != "Dead" && number(*humanoid, "Health") <= 0) {
            enter("Dead");
            if (state == "Dead" && model != world) {
                for (const InstanceRef& part : partsUnder(model)) {
                    scripted.insert(part->id);
                    dirty[part->id] = part;
                }
                if (flag(*humanoid, "BreakJointsOnDeath"))
                    breakBody(L, model);
            }
        } else if (runs && state == "Dead" && !told.empty()) {
            enter(told.c_str());
        }
        if (!root || state == "Dead") {
            w.moving = w.fresh = false;
            w.jumping = w.takeoff = w.landing = w.leap = 0;
            w.speed = 0;
            w.down.clear();
            continue;
        }
        if (!simulatedHere(partCFrame(*root).position))
            continue;

        Vector3 velocity = vectorOf(*root, "AssemblyLinearVelocity");
        if (!finite(velocity))
            velocity = {0, 0, 0};
        const float pace = math::magnitude(flat(velocity)), running = pace < 1e-3f ? 0 : pace;
        const float hip = bounded(*humanoid, "HipHeight", 0, 1000);
        const float upright = math::column(partCFrame(*root).r, 1).y;
        if (runs) {
            if (state == "Running" && !w.fresh && std::fabs(running - w.speed) > 1e-3f) {
                fire(L, humanoid, "Running", {double(running)});
                w.speed = running;
            }
            if (upright < 0.5f && !flag(*root, "Anchored") && (state == "Running" || state == "Landed" || state == "Freefall"))
                enter("FallingDown");
            lies(humanoid);
            if (state == "GettingUp" && upright > 0.9f) {
                enter("Running");
                w.air = 0;
            }
            const auto rests = [&] {
                float t;
                Vector3 normal;
                const float reach = hip + partSize(*root).y / 2 + kStepReach;
                return math::magnitude(velocity) < kSlow && cast(partCFrame(*root).position, {0, -reach, 0}, model.get(), t, normal);
            };
            if (getsUp(humanoid, w) && now > w.fell && (state == "Ragdoll" ? rests() : now - w.fell >= 3 - 1e-6)) {
                w.down.clear();
                enter("GettingUp");
                w.air = 0;
            }
            const bool stands = flag(*humanoid, "PlatformStand"), sits = flag(*humanoid, "Sit");
            if (stands != (state == "PlatformStanding") && (stands || told.empty()))
                enter(stands ? "PlatformStanding" : "Running");
            if (!told.empty() && !stands) {
                if (w.grounded && jumps() && (state == "Running" || state == "Landed"))
                    letGo();
                enter(told.c_str());
                lies(humanoid);
            }
            if (!link(*humanoid, "SeatPart") && sits != (state == "Seated"))
                enter(sits ? "Seated" : "Running");
        }
        if (flag(*root, "Anchored")) {
            gaveUp();
            w.fresh = false;
            w.grounded = true;
            w.speed = 0;
            continue;
        }
        const InstanceRef seat = link(*humanoid, "SeatPart");
        const bool sitting = flag(*humanoid, "Sit") && seat;
        if (sitting) {
            w.fresh = false;
            w.grounded = true;
            w.speed = 0;
            if (!flag(*humanoid, "Jump") && state != "Jumping" && seated(seat, root))
                continue;
            unsit(L, humanoid);
            state = humanoidState(humanoid);
        } else if (flag(*humanoid, "Sit") && flag(*humanoid, "Jump")) {
            letGo();
            unsit(L, humanoid);
            state = humanoidState(humanoid);
        }
        if (!runs || isLimp(humanoid)) {
            if (runs)
                floorIs(nullptr);
            gaveUp();
            w.fresh = false;
            w.air = w.landing = w.jumping = w.takeoff = 0;
            w.speed = 0;
            continue;
        }

// made by Prostone - leakd.fr
        const CFrame frame = partCFrame(*root);
        const Vector3 size = partSize(*root);
        const bool swims = !sitting && !w.loose && !w.takeoff && terrainRevision(ground()) && can("Swimming") &&
                           waterAt(ground(), frame.position) && waterAt(ground(), math::add(frame.position, {0, kSwimDepth, 0}));
        float legs = 0;
        if (item(*humanoid, "RigType") == "R6")
            for (const char* name : {"Left Leg", "Right Leg"})
                if (InstanceRef leg = model->findFirstChild(name); leg && leg->isA("BasePart"))
                    legs = std::max(legs, partSize(*leg).y);
        const float stand = std::max(hip + size.y / 2 + (std::isfinite(legs) ? std::min(legs, 1000.0f) : 0.0f), 0.1f);
        const float speed = std::max(bounded(*humanoid, "WalkSpeed", 16, 10000), 0.0f);

        float floorY = 0;
        const api::EnumItem* material = nullptr;
        float floorFriction = 0.3f;
        Vector3 floorNormal{0, 1, 0}, tilt;
        bool hit = false;
        {
            Vector3 right = math::column(frame.r, 0), look = math::column(frame.r, 2);
            float best = 2;
            const float length = stand + (w.floored ? kStepReach : kReach);
            for (auto [across, along] : {std::pair{0.0f, 0.0f}, std::pair{kFootprint, kFootprint}, std::pair{-kFootprint, kFootprint},
                     std::pair{kFootprint, -kFootprint}, std::pair{-kFootprint, -kFootprint}}) {
                Vector3 origin = math::add(frame.position,
                    math::add(math::scale(flat(right), across * size.x), math::scale(flat(look), along * size.z)));
                float t;
                Vector3 normal;
                Collider* c = cast(origin, {0, -length, 0}, model.get(), t, normal);
                if (!c || t >= best)
                    continue;
                InstanceRef part = c->part.lock();
                best = t;
                hit = true;
                floorY = origin.y - t * length;
                floorFriction = c->friction;
                floorNormal = normal;
                Variant m = c->material ? Variant{} : getProperty(*part, "Material");
                const EnumValue* e = std::get_if<EnumValue>(&m);
                material = c->material ? c->material : e ? e->item : nullptr;
                if (across == 0) {
                    if (normal.y > 0.1f)
                        tilt = {-normal.x / normal.y, 0, -normal.z / normal.y};
                    break;
                }
            }
        }
        w.floored = hit;
        floorIs(hit ? material : nullptr);
        if (w.fresh) {
            w.fresh = false;
            w.speed = running;
            if (!model->builtIn && flag(*humanoid, "Jump"))
                letGo();
            if (!model->builtIn && !swims) {
                fire(L, humanoid, "Running", {0.0});
                fire(L, humanoid, "Running", {0.0});
                fire(L, humanoid, "StateChanged",
                    {enumValue("HumanoidStateType", "RunningNoPhysics"), enumValue("HumanoidStateType", "Running")});
                w.speed = 0;
                w.air = 0;
            }
        }
        if (w.takeoff > 0)
            --w.takeoff;

// LeakD Env Logger
        const auto going = [&](bool climbing) {
            const float now = climbing ? velocity.y : math::magnitude(velocity);
            return std::fabs(now) < 0.25f ? 0.0f : now;
        };
        const auto ends = [&](const char* event) {
            if (const float last = going(state == "Climbing"); std::fabs(last - w.speed) > 1e-3f)
                fire(L, humanoid, event, {double(last)});
        };
        const std::string began = state;
        if (swims && state != "Swimming") {
            fire(L, humanoid, "Swimming", {0.0});
            enter("Swimming");
            w.speed = 0;
            w.landing = w.jumping = 0;
        } else if (!swims && state == "Swimming" && (can("GettingUp") || can("Running"))) {
            ends("Swimming");
            enter("GettingUp");
            enter("Running");
            w.air = 0;
            w.speed = 0;
        }
        bool grounded = hit && !swims && !(w.takeoff && velocity.y > 0);

        Vector3 direction = vectorOf(*humanoid, "MoveDirection");
        if (w.moving) {
            if (const InstanceRef part = w.part.lock())
                w.moveTo = math::compose(partCFrame(*part), CFrame{w.inPart}).position;
            const Vector3 to = flat(math::sub(w.moveTo, frame.position));
            const float distance = math::magnitude(to);
            if (distance < kArrived || now - w.moveStart >= kMoveTimeout) {
                w.moving = false;
                direction = {0, 0, 0};
                set(L, humanoid, "MoveDirection", direction);
                fire(L, humanoid, "MoveToFinished", {distance < kArrived});
            } else {
                direction = math::scale(to, 1 / distance);
            }
        }
        const Vector3 swimming = finite(direction) ? shorten(direction) : Vector3{0, 0, 0};
        direction = finite(direction) ? shorten(flat(direction)) : Vector3{0, 0, 0};
        const float push = math::magnitude(direction);

        bool climbs = false;
        float gap = 0, ahead = 0, along = 0;
        const bool holding = state == "Climbing";
        if (!swims && !w.loose && !w.takeoff && !w.leap && (holding || state == "Running" || state == "Landed" || state == "Freefall") &&
            can("Climbing")) {
            const Vector3 toward = holding ? w.facing : push > 1e-3f ? math::scale(direction, 1 / push) : Vector3{0, 0, 0};
            if (math::dot(toward, toward) > 0)
                gap = ladder(frame, size, stand, toward, model.get(), holding, ahead);
            climbs = gap > 0;
            along = math::dot(direction, toward);
            if (climbs && along < -0.1f && hit && frame.position.y - floorY - stand < 0.3f)
                climbs = false;
            if (climbs) {
                w.facing = toward;
                grounded = false;
                if (!holding) {
                    enter("Climbing");
                    w.speed = 0;
                    w.landing = w.jumping = 0;
                }
            }
        }
        if (holding && !climbs) {
            ends("Climbing");
            enter("Running");
            w.air = 0;
            w.speed = 0;
        }

// by LeakD
        const bool jump = jumps(), requested = told == "Jumping" && state == "Jumping";
        if (jump && climbs) {
            letGo();
            w.leap = 3;
            climbs = false;
            ends("Climbing");
            enter("Jumping");
            w.jumping = 1;
            w.act.thrown = true;
            velocity = math::scale(w.facing, -0.66f * jumpSpeed(*humanoid, gravity));
        } else if ((jump && grounded && (state == "Running" || state == "Landed")) || requested) {
            if (jump)
                letGo();
            if (const float up = jumpSpeed(*humanoid, gravity); up > 0) {
                velocity.y = up + gravity * kStep;
                w.act.thrown = true;
                grounded = false;
                w.takeoff = 12;
                w.jumping = 1;
                enter("Jumping");
            }
        } else if (w.jumping > 0) {
            if (--w.jumping == 0 && state == "Jumping")
                enter("Freefall");
        }

        if (!w.jumping) {
            if (!grounded) {
                ++w.air;
                if (w.air >= kAirFrames && (state == "Running" || state == "Landed") && can("Freefall")) {
                    w.landing = 0;
                    enter("Freefall");
                }
            } else {
                w.air = 0;
                const bool lands = fell && state == "Freefall" && can("Landed"), landed = !lands && w.landing > 0 && --w.landing == 0;
                if ((lands || landed) && running > 0)
                    fire(L, humanoid, "Running", {double(running)});
                if (lands) {
                    enter("Landed");
                    w.landing = 2;
                } else if (landed || (fell && state == "Freefall")) {
                    enter("Running");
                    w.speed = running;
                } else if (state == "Jumping" || (state == "Seated" && !flag(*humanoid, "Sit"))) {
                    if (!w.takeoff)
                        enter("Running");
                }
            }
        }
        if (state == "Swimming" || state == "Climbing") {
            if (const float now = going(state == "Climbing"); state == began && std::fabs(now - w.speed) > 0.05f * std::fabs(w.speed) + 1e-3f) {
                fire(L, humanoid, state.c_str(), {double(now)});
                w.speed = now;
            }
        } else if (state != "Running") {
            w.speed = running;
        }

// Discord: prostone_hel - leakd.fr
        w.grounded = grounded;
        w.act.ready = true;
        w.act.grounded = grounded;
        w.act.steady = grounded && state == "Running";
        w.act.legs = grounded && state != "GettingUp";
        w.act.climbs = climbs;
        w.act.swims = swims;
        w.act.bottom = hit;
        w.act.floor = floorY;
        w.act.tilt = tilt;
        w.act.from = frame.position;
        w.act.stand = stand;
        w.act.speed = speed;
        w.act.gap = gap;
        w.act.ahead = ahead;
        w.act.along = along;
        w.act.velocity = velocity;
        w.act.direction = direction;
        w.act.swimming = swimming;
        w.act.wanted = math::scale(grounded ? onSlope(direction, floorNormal, bounded(*humanoid, "MaxSlopeAngle", 89, 89.9f)) : direction, speed);
        w.act.grip = float(assemblyMass(env, root)) * (grounded ? (floorFriction + 0.3f) / 2 : kAirControl) * gravity * kStep;
        w.act.fine = upright < kUprightest;
    }
}

void Simulation::stepWalkers(lua_State* L) {
    std::vector<uint64_t> ids;
    for (auto& [id, w] : walkers) {
        ids.push_back(id);
        w.steers = false;
    }
    for (auto& [key, body] : bodies)
        body.steered = nullptr;
    bool released = false;
    InstanceRef world = getService(env, "Workspace");
    float gravity = float(number(*world, "Gravity"));
    for (uint64_t id : ids) {
        auto found = walkers.find(id);
        if (found == walkers.end())
            continue;
        Walker& w = found->second;
        const InstanceRef humanoid = w.humanoid.lock();
        if (!humanoid || humanoid->destroyed || !humanoid->isDescendantOf(world.get()))
            continue;
        const InstanceRef model = humanoid->parent.lock(), root = rootPart(model);
        if (!root || !simulatedHere(partCFrame(*root).position))
            continue;
        const Walker::Act act = std::exchange(w.act, {});
        if (flag(*root, "Anchored")) {
            w.written = partCFrame(*root);
            continue;
        }
        const auto follows = [&] {
            const CFrame here = partCFrame(*root);
            followCamera(humanoid, math::sub(here.position, w.written.position));
            w.written = here;
        };
        if (flag(*humanoid, "Sit") && link(*humanoid, "SeatPart")) {
            follows();
            continue;
        }
        const bool limp = !flag(*humanoid, "EvaluateStateMachine") || isLimp(humanoid);
        const std::vector<InstanceRef> assembly = assemblyOf(env, root);
        w.calm = limp || pushed(w, root, assembly) ? 0 : w.calm + 1;
        w.limp = limp;
        if (const bool loose = w.calm == 0 || (w.loose && w.calm < kCalmFrames); loose != w.loose) {
            w.loose = loose;
            release(w, root);
            released = true;
        }
        if (w.loose) {
            follows();
            w.spin = vectorOf(*root, "AssemblyAngularVelocity").y;
        }
        if (limp || !act.ready)
            continue;

// by LeakD - leakd.fr
        const CFrame frame = partCFrame(*root);
        const Vector3 size = partSize(*root);
        Vector3 velocity = vectorOf(*root, "AssemblyLinearVelocity");
        if (act.thrown || !finite(velocity))
            velocity = act.velocity;
        CFrame moved = frame;
        const float push = math::magnitude(act.direction);
        if (w.loose) {
            w.steers = true;
            w.root = root->id;
            w.legs = act.legs;
            w.stands = act.floor + act.stand;
            w.tilt = act.tilt;
            w.from = act.from;
            w.wanted = act.wanted;
            w.grip = act.grip;
            w.turns = flag(*humanoid, "AutoRotate");
            w.heads = push > 1e-3f;
            w.heading = yawOf(act.direction);
            w.fine = act.fine;
            if (act.thrown)
                root->properties["AssemblyLinearVelocity"] = velocity;
        } else {
            Vector3 planar = flat(velocity);
            float rise = velocity.y, spin = 0, ahead = act.ahead;
            std::vector<InstanceRef> wet;
            float mass = 1;
            if (!act.grounded && !act.climbs && terrainRevision(ground())) {
                wet = assembly;
                if (wet.size() > 64)
                    wet.resize(64);
                mass = std::max(float(assemblyMass(env, root)), 1e-3f);
            }
            const auto under = [&] { return act.floor + math::dot(act.tilt, math::sub(moved.position, act.from)); };
            const int stride = act.steady ? 2 : 1;
            for (int i = 0; i < kTicks; i += stride) {
                if (act.climbs) {
                    rise += (kClimb * act.speed * (act.along > 0.1f ? 1.0f : act.along < -0.1f ? -1.0f : 0.0f) - rise) * kClimbShare;
                    planar = math::scale(w.facing, std::clamp((ahead - act.gap) * 60, -act.speed, act.speed));
                    ahead -= math::dot(planar, w.facing) * kStep;
                    moved.position = math::add(moved.position, math::scale({planar.x, rise, planar.z}, kStep));
                    continue;
                }
                Soak water;
                for (const InstanceRef& part : wet) {
                    CFrame place = partCFrame(*part);
                    place.position = math::add(place.position, math::sub(moved.position, frame.position));
                    soak(*part, place, gravity, water);
                }
                if (water.lift > 0) {
                    const Vector3 v{planar.x, rise, planar.z};
                    Vector3 lost = math::scale(math::apply(water.drag, v), kStep / mass);
                    if (math::magnitude(lost) > math::magnitude(v))
                        lost = v;
                    Vector3 now = math::sub(v, lost);
                    now.y += water.lift / mass * kStep;
                    if (act.swims && math::dot(act.swimming, act.swimming) > 0)
                        now = math::add(now, math::scale(math::sub(math::scale(act.swimming, act.speed), v), kSwimGain * kStep));
                    planar = flat(now);
                    rise = now.y;
                }
                if (act.swims) {
                    rise -= gravity * kStep;
                    moved.position = math::add(moved.position, math::scale({planar.x, rise, planar.z}, kStep));
                    if (act.bottom && moved.position.y < act.floor + size.y / 2) {
                        moved.position.y = act.floor + size.y / 2;
                        rise = std::max(rise, 0.0f);
                    }
                    continue;
                }
                for (int tick = 0; tick < stride; ++tick) {
                    Vector3 delta = math::sub(act.wanted, planar);
                    float gap = math::magnitude(delta);
                    planar = gap > 1e-4f ? math::add(planar, math::scale(delta, std::min(act.grip, gap * kPace) / gap)) : act.wanted;
                }
                const float dt = float(stride) * kStep;
                rise = act.grounded ? onLegs(rise, under() + act.stand - moved.position.y, gravity, dt) : rise - gravity * dt;
                moved.position = math::add(moved.position, math::scale({planar.x, rise, planar.z}, dt));
            }
            if (w.leap > 0) {
                const float jump = jumpSpeed(*humanoid, gravity), climb = kClimb * act.speed;
                --w.leap;
                const float before = rise;
                rise = w.leap == 2 ? 0.87f * jump : w.leap == 1 ? 0.7f * jump : climb + (0.7f * jump - climb) * 0.0198f;
                moved.position.y += (rise - before) * kFrame;
                if (!w.leap)
                    w.takeoff = 6;
            }
            if (act.grounded && std::fabs(rise) < 0.01f && std::fabs(moved.position.y - under() - act.stand) < 0.001f) {
                rise = 0;
                moved.position.y = under() + act.stand;
            }

// leakd.fr
            Vector3 step = flat(math::sub(moved.position, frame.position));
            float length = math::magnitude(step);
            if (length > 1e-5f && finite(step)) {
                float allowed = 1;
                Vector3 against{0, 0, 0};
                std::vector<Collider*> near;
                for (const InstanceRef& part : assembly) {
                    Collider* mine = colliderOf(part);
                    if (!mine || !mine->collides)
                        continue;
                    query({mine->low.x + std::min(step.x, 0.0f) - 0.1f, mine->low.y, mine->low.z + std::min(step.z, 0.0f) - 0.1f},
                        {mine->high.x + std::max(step.x, 0.0f) + 0.1f, mine->high.y, mine->high.z + std::max(step.z, 0.0f) + 0.1f}, near);
                    for (Collider* other : near) {
                        InstanceRef obstacle = other->part.lock();
                        if (!obstacle || !other->collides || obstacle->isDescendantOf(model.get()) || other->high.y <= mine->low.y + 0.05f)
                            continue;
                        double t;
                        Vector3 normal, point;
                        if (geometry::sweep(mine->shape, mine->frame, step, other->shape, other->frame, t, normal, point) && t < allowed &&
                            (!other->material || math::dot(normal, other->outward) > 0.2f)) {
                            allowed = float(t);
                            against = flat(normal);
                            if (other->body)
                                if (auto body = bodies.find(other->body); body != bodies.end()) {
                                    wake(body->second);
                                    if (InstanceRef loose = body->second.root.lock()) {
                                        Vector3 v = vectorOf(*loose, "AssemblyLinearVelocity");
                                        loose->properties["AssemblyLinearVelocity"] = Vector3{planar.x, v.y, planar.z};
                                    }
                                }
                        }
                    }
                }
                if (allowed < 1) {
                    float keep = std::max(allowed * length - 0.02f, 0.0f) / length;
                    moved.position.x = frame.position.x + step.x * keep;
                    moved.position.z = frame.position.z + step.z * keep;
                    float size2 = math::magnitude(against);
                    if (size2 > 1e-4f) {
                        Vector3 n = math::scale(against, 1 / size2);
                        float into = math::dot(planar, n);
                        if (into < 0)
                            planar = math::sub(planar, math::scale(n, into));
                    } else {
                        planar = {0, 0, 0};
                    }
                }
            }

// by Prostone
            if (push > 1e-3f && !act.climbs && flag(*humanoid, "AutoRotate")) {
                Vector3 look = math::neg(math::column(moved.r, 2));
                float yaw = yawOf(look), goal = yawOf(act.direction);
                float left = std::remainder(goal - yaw, 6.28318530718f);
                float after = left * std::exp(-kTurnRate * kFrame);
                if (std::isfinite(left) && std::fabs(left) > 1e-4f) {
                    Mat turn = math::fromAxisAngle({0, 1, 0}, left - after);
                    moved.r = math::orthonormalize(math::mul(turn, moved.r));
                    spin = (left - after) / kFrame;
                }
            }

            if (!finite(moved.position))
                continue;
            CFrame delta = math::compose(moved, math::inverse(frame));
            for (const InstanceRef& part : assembly) {
                place(part, part == root ? moved : math::compose(delta, partCFrame(*part)));
                if (Collider* c = colliderOf(part)) {
                    place(*c, part);
                    examined.insert(c->id);
                }
            }
            root->properties["AssemblyLinearVelocity"] = Vector3{planar.x, rise, planar.z};
            root->properties["AssemblyAngularVelocity"] = Vector3{0, spin, 0};
            w.written = moved;
            w.spin = spin;
            followCamera(humanoid, math::sub(moved.position, frame.position));
        }

        if (!w.takeoff && model->builtIn)
            seatOn(L, humanoid, assembly);
        if (moved.position.y < fallen) {
            changeHealth(L, humanoid, 0);
            for (const InstanceRef& part : assembly) {
                setParent(L, part, nullptr);
                dirty[part->id] = part;
            }
        }
    }
    if (released)
        sync();
    for (auto& [id, w] : walkers)
        if (InstanceRef humanoid = w.steers ? w.humanoid.lock() : nullptr)
            if (InstanceRef root = rootPart(humanoid->parent.lock()))
                if (Body* body = bodyOf(root)) {
                    body->steered = &w;
                    if (!body->awake)
                        wake(*body);
                }
}

// made by Prostone - leakd.fr
void Simulation::followCamera(const InstanceRef& humanoid, const Vector3& delta) {
    if (math::dot(delta, delta) == 0)
        return;
    InstanceRef world = getService(env, "Workspace");
    InstanceRef camera = world ? link(*world, "CurrentCamera") : nullptr;
    if (!camera || link(*camera, "CameraSubject") != humanoid)
        return;
    for (const char* key : {"CFrame", "Focus"}) {
        CFrame cf = cframeOf(*camera, key);
        cf.position = math::add(cf.position, delta);
        camera->properties[key] = cf;
    }
}

void Simulation::sit(lua_State* L, const InstanceRef& humanoid, const InstanceRef& seat) {
    InstanceRef root = rootPart(humanoid->parent.lock());
    if (!root || humanoidState(humanoid) == "Dead" || flag(*humanoid, "Sit") || link(*seat, "Occupant") || flag(*seat, "Disabled") ||
        !humanoidStateEnabled(humanoid, "Seated"))
        return;
    InstanceRef weld = make(env, nullptr, "Weld", "SeatWeld");
    Vector3 size = partSize(*seat), rootSize = partSize(*root);
    CFrame c0, c1;
    c0.position = {0, size.y / 2, 0};
    c1.position = {0, -rootSize.y / 2, 0};
    setProperty(L, weld, "C0", c0);
    setProperty(L, weld, "C1", c1);
    setProperty(L, weld, "Part0", seat);
    setProperty(L, weld, "Part1", root);
    setParent(L, weld, seat);
    AtWork working;
    set(L, humanoid, "SeatPart", seat);
    set(L, humanoid, "Sit", true);
    set(L, seat, "Occupant", humanoid);
    setHumanoidState(L, humanoid, "Seated");
    Walker& w = walker(humanoid);
    w.moving = false;
    w.speed = 0;
    w.written = partCFrame(*root);
    root->properties["AssemblyLinearVelocity"] = Vector3{0, 0, 0};
    active = true;
}

void Simulation::unsit(lua_State* L, const InstanceRef& humanoid) {
    InstanceRef seat = link(*humanoid, "SeatPart");
    std::optional<AtWork> working;
    if (seat)
        working.emplace();
    if (seat)
        for (const InstanceRef& child : std::vector<InstanceRef>(seat->children))
            if (child->isA("Weld") && child->name == "SeatWeld")
                destroy(L, child);
    set(L, humanoid, "SeatPart", Variant{InstanceRef{}});
    set(L, humanoid, "Sit", false);
    if (seat)
        set(L, seat, "Occupant", Variant{InstanceRef{}});
    Walker& w = walker(humanoid);
    if (seat)
        w.takeoff = 30;
    if (humanoidState(humanoid) == "Seated")
        setHumanoidState(L, humanoid, "Running");
}

// LeakD Env Logger
void Simulation::seatOn(lua_State* L, const InstanceRef& humanoid, const std::vector<InstanceRef>& assembly) {
    std::vector<Collider*> near;
    for (const InstanceRef& part : assembly) {
        Collider* mine = colliderOf(part);
        if (!mine || !mine->touches)
            continue;
        query({mine->low.x - 0.05f, mine->low.y - 0.05f, mine->low.z - 0.05f},
            {mine->high.x + 0.05f, mine->high.y + 0.05f, mine->high.z + 0.05f}, near);
        for (Collider* other : near) {
            InstanceRef seat = other->part.lock();
            if (!seat || !other->touches || !(seat->isA("Seat") || seat->isA("VehicleSeat")) ||
                seat->isDescendantOf(part->parent.lock().get()))
                continue;
            geometry::Manifold manifold;
            if (geometry::collide(mine->shape, mine->frame, other->shape, other->frame, 0.05f, manifold) && manifold.count) {
                sit(L, humanoid, seat);
                return;
            }
        }
    }
}

}

namespace rbx::services {

void walkTo(lua_State* L, const InstanceRef& humanoid, const Vector3& point, const InstanceRef& part) {
    sim::Simulation& world = sim::simulationOf(envOf(L));
    sim::Walker& w = world.walker(humanoid);
    w.moving = true;
    w.moveTo = point;
    w.part = part;
    if (part)
        w.inPart = dt::math::pointToObjectSpace(partCFrame(*part), point);
    w.moveStart = world.env.scheduler->time();
    world.active = true;
}

void walk(lua_State* L, const InstanceRef& humanoid) {
    sim::Simulation& world = sim::simulationOf(envOf(L));
    world.walker(humanoid).moving = false;
    world.active = true;
}

bool seatAtWork() { return sim::seating > 0; }

// by LeakD
void leaveSeat(lua_State* L, const InstanceRef& humanoid) { sim::simulationOf(envOf(L)).unsit(L, humanoid); }

void seatHumanoid(lua_State* L, const InstanceRef& seat, const InstanceRef& humanoid) {
    sim::Simulation& world = sim::simulationOf(envOf(L));
    world.sit(L, humanoid, seat);
}

}
