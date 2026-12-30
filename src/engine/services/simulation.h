// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/services/common.h"
#include "engine/services/geometry.h"
#include "engine/services/physics_api.h"

#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <tuple>
#include <vector>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rbx::services::sim {

namespace math = dt::math;
using math::Mat;

constexpr float kFrame = 1.0f / 60;
constexpr int kTicks = 4;
constexpr int kFirstTick = 2;
constexpr float kStep = 1.0f / 240;
constexpr float kNoLimit = std::numeric_limits<float>::infinity();

inline bool finite(const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

inline bool identical(const CFrame& a, const CFrame& b) {
    return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z && a.r == b.r;
}

struct Collider {
    InstanceRef::weak_type part;
    uint64_t id = 0;
    uint64_t body = 0;
    geometry::Shape shape;
    CFrame frame;
    Vector3 low, high;
    Vector3 size;
    int form = -1;
    bool collides = true, touches = true;
    bool walker = false;
    float friction = 0.3f, elasticity = 0.5f, frictionWeight = 1, elasticityWeight = 1;
    const api::EnumItem* material = nullptr;
    Vector3 outward;
    std::vector<uint64_t> cells;
    bool large = false;
    uint64_t stamp = 0;
};

// by LeakD - leakd.fr
struct Walker;

struct Body {
    uint64_t key = 0;
    InstanceRef::weak_type root;
    struct Member {
        InstanceRef::weak_type part;
        uint64_t id;
        CFrame local;
    };
    std::vector<Member> members;
    CFrame pose;
    CFrame rootLocal;
    CFrame written;
    Vector3 v, w;
    Vector3 v0, w0;
    Vector3 pv, pw;
    Vector3 spun;
    Vector3 struck;
    Vector3 dampened;
    float mass = 1, invMass = 1;
    float weighed = 1;
    float yields = 1;
    Mat inertia{}, invInertia{};
    float radius = 1;
    int still = 0;
    int ticks = 1;
    int hold = 0;
    bool awake = true;
    bool fresh = true;
    bool gaveUp = false;
    bool moved = false;
    const Walker* steered = nullptr;
    mutable Mat world{}, worldTurn{}, worldInertia{};

    const Mat& worldInverse() const {
        if (std::memcmp(&worldTurn, &pose.r, sizeof(Mat)) || std::memcmp(&worldInertia, &invInertia, sizeof(Mat))) {
            worldTurn = pose.r;
            worldInertia = invInertia;
            world = math::mul(math::mul(pose.r, invInertia), math::transpose(pose.r));
        }
        return world;
    }
    Vector3 turn(const Vector3& angularImpulse) const { return math::apply(worldInverse(), angularImpulse); }
    Vector3 velocityAt(const Vector3& arm) const { return math::add(v, math::cross(w, arm)); }
    void push(const Vector3& impulse, const Vector3& arm) {
        v = math::add(v, math::scale(impulse, invMass));
        w = math::add(w, turn(math::cross(arm, impulse)));
    }
    void pushAgain(const Vector3& impulse, const Vector3& arm) {
        v = math::add(v, math::scale(impulse, invMass));
        w = math::add(w, math::apply(world, math::cross(arm, impulse)));
    }
};

// leakd.fr
struct Row {
    Vector3 la, aa, lb, ab;
    float goal = 0;
    float low = -kNoLimit, high = kNoLimit;
    float soft = 0;
    double impulse = 0;
};

struct Rows {
    static constexpr int kMost = 12;
    Body* a = nullptr;
    Body* b = nullptr;
    bool places = false;
    std::array<Row, kMost> row;
    int count = 0;
    int joined = 0;
    float most = 0;
    uint64_t joint = 0;
    int bent = -1;
    double k[kMost][kMost];
};

struct Link {
    enum class Kind : uint8_t {
        Ball, Hinge, Rotate, Prismatic, Cylindrical, Universal, Plane, Rope, Rod, Spring, TorsionSpring, Animation, Mover, BodyMover
    };
    Kind kind;
    InstanceRef joint;
    InstanceRef part0, part1;
    Body* a = nullptr;
    Body* b = nullptr;
    int finest = kTicks;
    Body* led = nullptr;
};

struct Kept {
    uint64_t frame = 0;
    float load = 0;
    float winch = 0;
    bool wound = false;
    bool reached = false;
    Vector3 goal;
};

struct Pace {
    int ticks = 1, hold = 0;
    float mass = 1;
    size_t parts = 1;
};

// by Prostone
struct Went {
    Vector3 centre, v, w;
};

struct Soak {
    float lift = 0;
    Mat drag{};
};

class Simulation;

struct Walker {
    InstanceRef::weak_type humanoid;
    Vector3 velocity;
    Vector3 moveTo, inPart;
    InstanceRef::weak_type part;
    double moveStart = 0;
    bool moving = false;
    bool fresh = true;
    bool grounded = false;
    int air = 0;
    int landing = 0;
    int jumping = 0;
    int takeoff = 0;
    int leap = 0;
    Vector3 facing;
    float speed = -1;
    CFrame written;
    std::string down;
    double fell = 0;
    float spin = 0;
    bool loose = false;
    bool limp = false;
    int calm = 0;
    bool stirred = false;
    bool floored = false;
    struct Act {
        bool ready = false;
        bool grounded = false, steady = false, legs = false, climbs = false, swims = false;
        bool bottom = false;
        bool thrown = false;
        bool fine = false;
        float floor = 0, stand = 0;
        float speed = 0, grip = 0;
        float gap = 0, ahead = 0, along = 0;
        Vector3 velocity, direction, swimming, wanted;
        Vector3 tilt, from;
    } act;
    bool steers = false, legs = false, turns = false, heads = false, fine = false;
    uint64_t root = 0;
    float stands = 0;
    Vector3 tilt, from;
    Vector3 wanted;
    float grip = 0;
    float heading = 0;
};

// made by Prostone - leakd.fr
struct Met {
    InstanceRef::weak_type first, second;
    std::array<uint64_t, 2> bonds{};
    bool solid = false;
    bool mute = false;
    std::array<bool, 2> off{};
    bool back = false;
};

struct Impulse {
    InstanceRef::weak_type part;
    Vector3 linear, angular;
};

class Simulation final : public Ambient {
public:
    explicit Simulation(Env& env);

    double next(double now) override;
    bool wanted(double now) override;
    void prepare(lua_State* L) override;
    void advance(lua_State* L, double now) override;

    void changed(lua_State* L, const InstanceRef& part);
    void part(Body& body);
    void letGo(const InstanceRef& part);
    void wake(Body& body);
    size_t wakeAround(const Vector3& low, const Vector3& high);
    Body* bodyOf(const InstanceRef& part);
    Collider* colliderOf(const InstanceRef& part);
    void query(const Vector3& low, const Vector3& high, std::vector<Collider*>& out);
    Collider* cast(const Vector3& origin, const Vector3& direction, const Instance* ignore, float& t, Vector3& normal);
    static void place(const InstanceRef& part, const CFrame& cf);
    void touch(const InstanceRef& a, const InstanceRef& b);
    void parting(const InstanceRef& part, bool gone);

    void gatherLinks(Body& body, std::vector<Link>& out, std::unordered_set<const Instance*>& seen);
    void prepareLinks(std::vector<Link>& links, float dt, float gravity, std::vector<Rows>& out);
    static void solve(Rows& rows);
    bool driven(const Body& body);

    void decideWalkers(lua_State* L);
    void stepWalkers(lua_State* L);
    Walker& walker(const InstanceRef& humanoid);
    bool walking() const;
    void lies(const InstanceRef& humanoid);
    static bool getsUp(const InstanceRef& humanoid, const Walker& w);
    bool holds(const InstanceRef& humanoid) const;
    bool pushed(const Walker& w, const InstanceRef& root, const std::vector<InstanceRef>& assembly);
    void release(Walker& w, const InstanceRef& root);
    void steer(Body& body, int ticks, float gravity);
    void sit(lua_State* L, const InstanceRef& humanoid, const InstanceRef& seat);
    void unsit(lua_State* L, const InstanceRef& humanoid);
    void seatOn(lua_State* L, const InstanceRef& humanoid, const std::vector<InstanceRef>& assembly);
    void followCamera(const InstanceRef& humanoid, const Vector3& delta);
    float ladder(const CFrame& root, const Vector3& size, float stand, const Vector3& toward, const Instance* model, bool holding, float& distance);

// LeakD Env Logger
    void soak(const Instance& part, const CFrame& frame, float gravity, Soak& out);
    bool simulatedHere(const Vector3& position);

    Env& env;
    int firstTick = kFirstTick;
    std::map<uint64_t, Collider> colliders;
    std::map<uint64_t, Body> bodies;
    std::map<uint64_t, Walker> walkers;
    std::map<uint64_t, std::weak_ptr<Instance>> dirty;
    std::vector<Impulse> impulses;
    std::vector<InstanceRef> motors;
    std::map<uint64_t, std::weak_ptr<Instance>> turning;
    std::unordered_map<uint64_t, CFrame> taken;
    std::unordered_map<uint64_t, CFrame> firm;
    std::unordered_set<uint64_t> fired;
    std::unordered_set<uint64_t> hurried;
    std::unordered_map<uint64_t, Kept> kept;
    std::unordered_map<uint64_t, Went> parted;
    std::vector<InstanceRef> arrived;
    std::unordered_set<uint64_t> unstepped;
    std::unordered_set<uint64_t> unseen;
    std::unordered_set<uint64_t> scripted;
    std::unordered_map<uint64_t, Pace> paces;
    std::unordered_set<uint64_t> gone;
    std::unordered_set<uint64_t> necks;
    std::unordered_map<uint64_t, CFrame> snapped;
    bool active = false, scanned = false;
    double now = 0;
    float fallen = -500;

private:
    void scan();
    void sync();
    void build(const InstanceRef& part, std::map<uint64_t, InstanceRef>& pending);
    void dropCollider(uint64_t id);
    void place(Collider& c, const InstanceRef& part);
    void insert(Collider& c);
    void remove(Collider& c);
    void refresh(Body& body);
    void follow(const Body& body);
    void takeImpulses();
    void soakAndFall(Body& body, float dt, float gravity);
    bool steady(const Body& body, int ticks);
    static bool closing(const Body& body, int ticks);
    void stepBodies(lua_State* L);
    void writeBack(Body& body);
    void reportTouches(lua_State* L);
    void removeFallen(lua_State* L);
    void lookAtEarth();
    void queryTerrain(const Vector3& low, const Vector3& high, std::vector<Collider*>& out);
    InstanceRef ground();

// by LeakD
    InstanceRef::weak_type terrain;
    uint64_t terrainKnown = 0;
    std::map<std::array<float, 13>, Collider> earth;
    std::unordered_map<uint64_t, std::vector<Collider*>> grid;
    std::vector<Collider*> large;
    uint64_t queries = 0;
    uint64_t bondOf(const InstanceRef& part);
    std::map<std::pair<uint64_t, uint64_t>, Met> touching;
    std::unordered_map<uint64_t, std::set<uint64_t>> partners;
    std::set<std::pair<uint64_t, uint64_t>> touchedNow, broken;
    std::unordered_set<uint64_t> examined;
    uint64_t work = 0, frameWork = 0;

    struct Held {
        float normal;
        Vector3 friction;
        uint64_t frame;
    };
    std::unordered_map<uint64_t, Held> warm;
    uint64_t steps = 0;
};

Simulation& simulationOf(Env& env);
void registerSeats();
void openMovers();

}
