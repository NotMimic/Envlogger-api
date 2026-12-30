// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/services/navmesh.h"
#include "engine/services/physics_api.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>

namespace rbx::services {
namespace {

namespace math = dt::math;

constexpr float kJumpCost = 1.2f;
constexpr double kAside = 50;
constexpr double kAbove = 50;
constexpr double kCheckEvery = 0.2;
constexpr float kFarthest = 3000;
constexpr size_t kMostNodes = 20'000;

char kWaypointNew;

struct Agent {
    float radius = 1, height = 5, spacing = 4;
    bool canJump = true, canClimb = false;
    std::map<std::string, double> costs;
};

struct Waypoint {
    Vector3 position;
    const char* action = "Walk";
    std::string label;
};

struct PathData {
    Agent agent;
    std::vector<Waypoint> points;
    int blocked = 0;
};

float apart(const Vector3& a, const Vector3& b) {
    const float x = b.x - a.x, y = b.y - a.y, z = b.z - a.z;
    return std::sqrt(x * x + y * y + z * z);
}

// LeakD Env Logger
struct Place {
    const nav::Polygon* polygon;
    Vector3 point;
};

class Search {
public:
    Search(nav::Mesh& mesh, const Agent& agent) : mesh(mesh), agent(agent) {}

    std::optional<Place> floorOf(const Vector3& at, double aside = kAside) {
        std::optional<Place> best;
        std::tuple<int, double, int> least;
        const int homeX = tileOf(at.x), homeZ = tileOf(at.z);
        for (int z = tileOf(at.z - aside); z <= tileOf(at.z + aside); ++z)
            for (int x = tileOf(at.x - aside); x <= tileOf(at.x + aside); ++x)
                for (const nav::Polygon& polygon : mesh.tile(x, z).polygons) {
                    if (!allowed(polygon))
                        continue;
                    Vector3 point;
                    const bool over = nav::nearestOn(polygon, at.x, at.z, point);
                    const double dy = std::fabs(double(point.y) - at.y), side = std::hypot(point.x - at.x, point.z - at.z);
                    if (dy > kAbove || side > aside)
                        continue;
                    const std::tuple<int, double, int> key{over ? 0 : 1, over ? dy : std::hypot(side, dy), x != homeX || z != homeZ};
                    if (!best || key < least) {
                        best = Place{&polygon, point};
                        least = key;
                    }
                }
        return best;
    }

    std::vector<Waypoint> find(const Vector3& start, const Vector3& finish);

private:
    struct Node {
        const nav::Polygon* polygon = nullptr;
        const nav::Link* link = nullptr;
        Vector3 at, a, b;
        float cost = 0, total = 0;
        int parent = -1;
        size_t place = kNowhere;
    };
    static constexpr size_t kNowhere = size_t(-1);
    struct Turn {
        Vector3 point;
        enum Kind { Along, Corner, Take, Land } kind;
        bool climb = false;
    };

// by LeakD
    static int tileOf(double v) { return int(std::floor(v / nav::kTile)); }
    float costOf(const std::string& label) const {
        const auto it = agent.costs.find(label);
        return it == agent.costs.end() ? 1 : float(it->second);
    }
    float costOf(int area) const { return costOf(mesh.label(area)); }
    bool allowed(const nav::Polygon& polygon) const { return std::isfinite(costOf(polygon.area)); }
    void rise(size_t at, int node);
    int takeLeast();
    bool walk(const Place& from, const Place& to);
    void pull(const Vector3& from, const Vector3& to, const std::vector<std::pair<Vector3, Vector3>>& sides, std::vector<Turn>& out);
    bool moveAlong(const Vector3& from, const Vector3& to, Vector3& end);
    std::string labelAt(const Vector3& at, const Vector3& next) {
        const Vector3 way_ = math::sub(next, at);
        const float length = apart(at, next);
        const auto place = floorOf(length > 0 ? math::add(at, math::scale(way_, std::min(0.01f / length, 0.5f))) : at, 2);
        return place ? mesh.label(place->polygon->area) : "";
    }

    nav::Mesh& mesh;
    const Agent& agent;
    std::vector<Node> nodes, way;
    std::vector<int> open;
};

void Search::rise(size_t at, int node) {
    while (at > 0 && nodes[size_t(open[(at - 1) / 2])].total > nodes[size_t(node)].total) {
        open[at] = open[(at - 1) / 2];
        nodes[size_t(open[at])].place = at;
        at = (at - 1) / 2;
    }
    open[at] = node;
    nodes[size_t(node)].place = at;
}

int Search::takeLeast() {
    const int least = open.front(), last = open.back();
    open.pop_back();
    nodes[size_t(least)].place = kNowhere;
    if (open.empty())
        return least;
    size_t at = 0;
    for (size_t child = 1; child < open.size(); child = 2 * at + 1) {
        if (child + 1 < open.size() && nodes[size_t(open[child])].total > nodes[size_t(open[child + 1])].total)
            ++child;
        open[at] = open[child];
        nodes[size_t(open[at])].place = at;
        at = child;
    }
    rise(at, last);
    return least;
}

// Discord: prostone_hel - leakd.fr
bool Search::walk(const Place& from, const Place& to) {
    constexpr float kHope = 0.999f;
    nodes.assign(1, {});
    open.assign(1, 0);
    std::unordered_map<const void*, int> known{{from.polygon, 0}};
    nodes[0].polygon = from.polygon;
    nodes[0].at = from.point;
    nodes[0].total = apart(from.point, to.point) * kHope;
    nodes[0].place = 0;
    const float jump = costOf("Jump"), climb = costOf("Climb");
    int last = -1;
    while (!open.empty() && nodes.size() < kMostNodes && !mesh.full()) {
        const int index = takeLeast();
        const Node node = nodes[size_t(index)];
        if (node.polygon == to.polygon) {
            last = index;
            break;
        }
        auto reach = [&](const void* key, const nav::Polygon* polygon, const nav::Link* link, const Vector3& a, const Vector3& b,
                         const Vector3& middle, float each) {
            const auto [it, fresh] = known.try_emplace(key, int(nodes.size()));
            if (fresh)
                nodes.emplace_back();
            else if (it->second == node.parent)
                return;
            Node& next = nodes[size_t(it->second)];
            if (fresh) {
                next.polygon = polygon;
                next.link = link;
                next.at = middle;
            }
            float cost = node.cost + apart(node.at, next.at) * each, total;
            if (polygon == to.polygon)
                total = cost = cost + apart(next.at, to.point) * costOf(polygon->area);
            else
                total = cost + apart(next.at, to.point) * kHope;
            if (!fresh && total >= next.total)
                return;
            next.cost = cost;
            next.total = total;
            next.parent = index;
            next.a = a;
            next.b = b;
            if (next.place == kNowhere)
                open.push_back(it->second);
            rise(next.place == kNowhere ? open.size() - 1 : next.place, it->second);
        };
        if (node.link) {
            if (node.link->target < 0)
                continue;
            const nav::Polygon& target = mesh.tile(node.link->targetX, node.link->targetZ).polygons[size_t(node.link->target)];
            if (allowed(target))
                reach(&target, &target, nullptr, node.link->to, node.link->to, node.link->to, kJumpCost * (node.link->climb ? climb : jump));
            continue;
        }
        const float each = costOf(node.polygon->area);
        if (agent.canJump || agent.canClimb) {
            const std::vector<nav::Link>& links = mesh.links(*node.polygon);
            for (size_t i = links.size(); i--;)
                if (links[i].climb ? agent.canClimb && std::isfinite(climb) : agent.canJump && std::isfinite(jump))
                    reach(&links[i], nullptr, &links[i], links[i].from, links[i].from, links[i].from, each);
        }
        for (const nav::Portal& portal : mesh.around(*node.polygon))
            if (allowed(*portal.to))
                reach(portal.to, portal.to, nullptr, portal.a, portal.b, math::scale(math::add(portal.a, portal.b), 0.5f), each);
    }
    way.clear();
    for (int i = last; i >= 0; i = nodes[size_t(i)].parent)
        way.push_back(nodes[size_t(i)]);
    std::reverse(way.begin(), way.end());
    return last >= 0;
}

// by LeakD - leakd.fr
bool Search::moveAlong(const Vector3& from, const Vector3& to, Vector3& end) {
    auto nearestOf = [](const Vector3& at, const Vector3& a, const Vector3& b, Vector3& point) {
        const double dx = double(b.x) - a.x, dz = double(b.z) - a.z;
        const double t = std::clamp(((double(at.x) - a.x) * dx + (double(at.z) - a.z) * dz) / std::max(dx * dx + dz * dz, 1e-12), 0.0, 1.0);
        point = {float(a.x + t * dx), float(a.y + t * (double(b.y) - a.y)), float(a.z + t * dz)};
        return std::hypot(double(point.x) - at.x, double(point.z) - at.z);
    };
    std::vector<const nav::Polygon*> reached;
    Vector3 point;
    for (const Node& node : way)
        if (node.polygon && nav::nearestOn(*node.polygon, from.x, from.z, point))
            reached.push_back(node.polygon);
    const Vector3 middle = math::scale(math::add(from, to), 0.5f);
    const double around = std::hypot(double(to.x) - from.x, double(to.z) - from.z) / 2 + 0.001;
    double least = std::numeric_limits<double>::infinity();
    Vector3 stopped = from;
    for (size_t i = 0; i < reached.size() && reached.size() < 1000; ++i) {
        const nav::Polygon& polygon = *reached[i];
        if (nav::nearestOn(polygon, to.x, to.z, end))
            return true;
        const std::vector<nav::Portal> portals = mesh.around(polygon);
        for (size_t c = 0; c < polygon.corners.size(); ++c) {
            const Vector3 &a = polygon.corners[c], &b = polygon.corners[(c + 1) % polygon.corners.size()];
            auto on = [&](const Vector3& p) { return (b.x - a.x) * (p.z - a.z) == (b.z - a.z) * (p.x - a.x); };
            bool wall = true;
            for (const nav::Portal& portal : portals) {
                if (!on(portal.a) || !on(portal.b))
                    continue;
                wall = false;
                if (nearestOf(middle, a, b, point) <= around && std::find(reached.begin(), reached.end(), portal.to) == reached.end())
                    reached.push_back(portal.to);
            }
            if (const double d = nearestOf(to, a, b, point); wall && d < least) {
                least = d;
                stopped = point;
            }
        }
    }
    end = stopped;
    return false;
}

void Search::pull(const Vector3& from, const Vector3& to, const std::vector<std::pair<Vector3, Vector3>>& sides, std::vector<Turn>& out) {
    auto side = [](const Vector3& a, const Vector3& b, const Vector3& c) {
        return (double(b.x) - a.x) * (double(c.z) - a.z) - (double(b.z) - a.z) * (double(c.x) - a.x);
    };
    auto same = [](const Vector3& a, const Vector3& b) { return a.x == b.x && a.z == b.z; };
    Vector3 apex = from, left = from, right = from;
    size_t leftAt = 0, rightAt = 0;
    for (size_t i = 0, turns = 0; i <= sides.size() && turns <= 2 * sides.size() + 2;) {
        const Vector3 l = i < sides.size() ? sides[i].second : to, r = i < sides.size() ? sides[i].first : to;
        if (side(apex, right, r) <= 1e-9) {
            if (same(apex, right) || side(apex, left, r) > -1e-12) {
                right = r;
                rightAt = i;
            } else {
                out.push_back({left, Turn::Corner});
                apex = right = left;
                i = rightAt = leftAt;
                ++i, ++turns;
                continue;
            }
        }
        if (side(apex, left, l) >= -1e-9) {
            if (same(apex, left) || side(apex, right, l) < 1e-12) {
                left = l;
                leftAt = i;
            } else {
                out.push_back({right, Turn::Corner});
                apex = left = right;
                i = leftAt = rightAt;
                ++i, ++turns;
                continue;
            }
        }
        ++i;
    }
}

// leakd.fr
std::vector<Waypoint> Search::find(const Vector3& start, const Vector3& finish) {
    const auto from = floorOf(start), to = floorOf(finish);
    if (!from || !to || apart(from->point, to->point) == 0 || !walk(*from, *to))
        return {};
    std::vector<Turn> turns{{from->point, Turn::Along}};
    std::vector<std::pair<Vector3, Vector3>> sides;
    Vector3 leg = from->point;
    for (size_t i = 1; i < way.size(); ++i) {
        if (way[i].link) {
            pull(leg, way[i].link->from, sides, turns);
            turns.push_back({way[i].link->from, Turn::Take});
            sides.clear();
        } else if (way[i - 1].link) {
            leg = way[i - 1].link->to;
            turns.push_back({leg, Turn::Land, way[i - 1].link->climb});
        } else {
            sides.push_back({way[i].a, way[i].b});
        }
    }
    pull(leg, to->point, sides, turns);
    turns.push_back({to->point, Turn::Along});

    std::vector<Vector3> points;
    for (size_t i = 0; i < turns.size(); ++i) {
        Vector3 point = turns[i].point;
        if (turns[i].kind == Turn::Corner) {
            auto direction = [](const Vector3& a, const Vector3& b, double& x, double& z) {
                x = double(b.x) - a.x, z = double(b.z) - a.z;
                if (const double length = std::hypot(x, z); length > 0)
                    x /= length, z /= length;
            };
            double inX, inZ, outX, outZ;
            direction(turns[i - 1].point, point, inX, inZ);
            direction(point, turns[i + 1].point, outX, outZ);
            const double x = inX - outX, z = inZ - outZ;
            if (const double length = std::hypot(x, z); length > 0) {
                Vector3 out = point;
                out.x = float(point.x + x / length * (agent.radius + 0.5));
                out.z = float(point.z + z / length * (agent.radius + 0.5));
                Vector3 end;
                point = moveAlong(point, out, end) ? end : math::scale(math::add(point, end), 0.5f);
            }
        }
        points.push_back(point);
    }

// by Prostone
    std::vector<Waypoint> out{{points[0], "Walk", labelAt(points[0], points[1])}};
    for (size_t i = 1; i < points.size() && out.size() < 10'000; ++i) {
        if (turns[i].kind == Turn::Land) {
            out.push_back({points[i], turns[i].climb ? "Custom" : "Jump", turns[i].climb ? "Climb" : "Jump"});
            continue;
        }
        Vector3 at = points[i - 1];
        while (out.size() < 10'000) {
            const Vector3 d = math::sub(points[i], at);
            const float length = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (!(length > agent.spacing))
                break;
            const float each = 1 / length;
            at = {at.x + d.x * each * agent.spacing, at.y + d.y * each * agent.spacing, at.z + d.z * each * agent.spacing};
            const auto floor = floorOf(at, 2);
            if (floor)
                at.y = floor->point.y;
            out.push_back({at, "Walk", labelAt(at, points[i])});
        }
        out.push_back({points[i], "Walk", labelAt(points[i], points[std::min(i + 1, points.size() - 1)])});
    }
    return out;
}

int studsHigh(const Agent& agent) { return int(std::clamp(agent.height, 1.0f, 100.0f)); }

std::shared_ptr<nav::Mesh> meshOf(Env& env, int height, float low, float high) {
    constexpr size_t kMostKept = 128;
    struct Kept {
        std::shared_ptr<nav::Mesh> mesh;
    };
    std::shared_ptr<nav::Mesh>& kept = stateOf<Kept>(getService(env, "PathfindingService")).mesh;
    auto now = std::make_shared<nav::Mesh>(env, height, low, high);
    if (kept && kept->size() <= kMostKept && kept->sameGround(*now))
        kept->begin();
    else
        kept = std::move(now);
    return kept;
}

std::vector<Waypoint> findPath(Env& env, const Vector3& start, const Vector3& finish, const Agent& agent) {
    for (float v : {start.x, start.y, start.z, finish.x, finish.y, finish.z})
        if (!std::isfinite(v) || std::fabs(v) > 1e6f)
            return {};
    if (apart(start, finish) > kFarthest)
        return {};
    constexpr float reach = 128;
    const std::shared_ptr<nav::Mesh> mesh = meshOf(env, studsHigh(agent), std::min(start.y, finish.y) - reach, std::max(start.y, finish.y) + reach);
    return Search(*mesh, agent).find(start, finish);
}

// made by Prostone - leakd.fr
bool option(lua_State* L, const char* key, float& value) {
    lua_rawgetfield(L, 2, key);
    const bool given = !lua_isnil(L, -1);
    if (given) {
        int ok = 0;
        double n = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : lua_tonumberx(L, -1, &ok);
        if (!ok && !lua_isboolean(L, -1))
            castError(L, -1, "float");
        value = float(n);
    }
    lua_pop(L, 1);
    return given;
}

int createPath(lua_State* L) {
    if (!lua_isnoneornil(L, 2) && (!lua_istable(L, 2) || lua_objlen(L, 2) > 0))
        castError(L, 2, "Dictionary");
    Agent agent;
    if (lua_istable(L, 2)) {
        option(L, "AgentRadius", agent.radius);
        option(L, "AgentHeight", agent.height);
        option(L, "WaypointSpacing", agent.spacing);
        if (float jump; option(L, "AgentCanJump", jump))
            agent.canJump = jump != 0;
        if (float climb; option(L, "AgentCanClimb", climb))
            agent.canClimb = climb != 0;
        lua_rawgetfield(L, 2, "Costs");
        if (!lua_isnil(L, -1)) {
            if (!lua_istable(L, -1))
                castError(L, -1, "Dictionary");
            for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
                if (lua_type(L, -2) != LUA_TSTRING)
                    continue;
                if (lua_type(L, -1) != LUA_TNUMBER)
                    raiseError(L, std::string("The cost for ") + lua_tostring(L, -2) + " should be a number.");
                agent.costs[lua_tostring(L, -2)] = lua_tonumber(L, -1);
            }
        }
        lua_pop(L, 1);
        for (auto& [label, cost] : agent.costs)
            cost = std::isnan(cost) ? 1 : std::max(cost, 0.0);
        if (!std::isfinite(agent.radius))
            agent.radius = 1;
        if (!std::isfinite(agent.height))
            agent.height = 5;
        agent.radius = std::clamp(agent.radius, 0.0f, 100.0f);
        agent.spacing = std::isnan(agent.spacing) ? 4 : std::max(agent.spacing, 0.5f);
    }
    InstanceRef path = make(envOf(L), nullptr, "Path", "Instance");
    path->properties["Status"] = enumValue("PathStatus", "NoPath");
    stateOf<PathData>(path).agent = std::move(agent);
    pushInstance(L, path);
    return 1;
}

// LeakD Env Logger
int computeAsync(lua_State* L) {
    InstanceRef path = self(L);
    const Vector3 start = checkVector(L, 2), finish = checkVector(L, 3);
    PathData& data = stateOf<PathData>(path);
    data.points = findPath(envOf(L), start, finish, data.agent);
    data.blocked = 0;
    path->properties["Status"] = enumValue("PathStatus", data.points.empty() ? "NoPath" : "Success");
    return yieldWith(L, 0.1, 0);
}

int findPathAsync(lua_State* L) {
    const Vector3 start = checkVector(L, 2), finish = checkVector(L, 3);
    InstanceRef path = make(envOf(L), nullptr, "Path", "Instance");
    PathData& data = stateOf<PathData>(path);
    data.points = findPath(envOf(L), start, finish, data.agent);
    path->properties["Status"] = enumValue("PathStatus", data.points.empty() ? "NoPath" : "Success");
    pushInstance(L, path);
    return yieldWith(L, 0.1, 1);
}

int computePathAsync(lua_State* L) {
    checkNumber(L, 4);
    return findPathAsync(L);
}

int getPointCoordinates(lua_State* L) {
    const PathData& data = stateOf<PathData>(self(L));
    lua_createtable(L, int(data.points.size()), 0);
    for (size_t i = 0; i < data.points.size(); ++i) {
        dt::push(L, data.points[i].position);
        lua_rawseti(L, -2, int(i) + 1);
    }
    return 1;
}

int getWaypoints(lua_State* L) {
    const PathData& data = stateOf<PathData>(self(L));
    lua_createtable(L, int(data.points.size()), 0);
    int i = 0;
    for (const Waypoint& point : data.points) {
        pushKept(L, &kWaypointNew);
        dt::push(L, point.position);
        dt::push(L, enumValue("PathWaypointAction", point.action));
        lua_pushstring(L, point.label.c_str());
        lua_call(L, 3, 1);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

// by LeakD
int occlusion(Env& env, const PathData& data, size_t start) {
    float low = std::numeric_limits<float>::infinity(), high = -low;
    for (const Waypoint& point : data.points) {
        low = std::min(low, point.position.y);
        high = std::max(high, point.position.y);
    }
    const std::shared_ptr<nav::Mesh> mesh = meshOf(env, studsHigh(data.agent), low - 16, high + 16);
    for (size_t i = start; i < data.points.size(); ++i) {
        const Vector3 a = data.points[i - 1].position, b = data.points[i].position;
        if (data.points[i].action != std::string_view("Walk"))
            continue;
        const int steps = std::clamp(int(std::hypot(b.x - a.x, b.z - a.z) * 2), 1, 6000);
        int y = int(std::lround(a.y));
        for (int s = 0; s <= steps; ++s)
            if (!mesh->walkable(a.x + (double(b.x) - a.x) * s / steps, a.z + (double(b.z) - a.z) * s / steps, y))
                return int(i) + 1;
    }
    return -1;
}

class BlockedPaths final : public Ambient {
public:
    explicit BlockedPaths(Env& env) : env(env) {}
    double next(double now) override { return paths.empty() ? std::numeric_limits<double>::infinity() : std::max(now, due); }
    bool wanted(double) override { return false; }
    void advance(lua_State* L, double now) override {
        if (paths.empty() || now < due)
            return;
        due += kCheckEvery * std::ceil((now - due + 1e-9) / kCheckEvery);
        for (size_t i = 0; i < paths.size();) {
            const InstanceRef path = paths[i].lock();
            PathData* data = path ? &stateOf<PathData>(path) : nullptr;
            const int blocked = data ? data->blocked : 0;
            if (blocked && occlusion(env, *data, size_t(blocked) - 1) == blocked) {
                ++i;
                continue;
            }
            paths.erase(paths.begin() + ptrdiff_t(i));
            if (blocked) {
                data->blocked = 0;
                fire(L, path, "Unblocked", {double(blocked)});
            }
        }
    }
    void add(const InstanceRef& path, double now) {
        if (paths.empty())
            due = now + kCheckEvery;
        paths.push_back(path);
    }

// Discord: prostone_hel - leakd.fr
private:
    Env& env;
    std::vector<std::weak_ptr<Instance>> paths;
    double due = 0;
};

BlockedPaths& blockedPaths(Env& env) {
    auto& kept = stateOf<std::shared_ptr<BlockedPaths>>(getService(env, "PathfindingService"));
    if (!kept) {
        kept = std::make_shared<BlockedPaths>(env);
        env.scheduler->addAmbient(kept);
    }
    return *kept;
}

constexpr double kOcclusion = 0.075;

int checkOcclusion(lua_State* L) {
    const double start = checkNumber(L, 2, "int");
    const InstanceRef path = self(L);
    PathData& data = stateOf<PathData>(path);
    Env& env = envOf(L);
    int blocked = -1;
    if (start >= 1 && start <= double(data.points.size()))
        blocked = occlusion(env, data, size_t(start));
    if (blocked > 0) {
        if (!data.blocked)
            blockedPaths(env).add(path, env.scheduler->time() + kOcclusion);
        data.blocked = blocked;
    }
    lua_pushnumber(L, blocked);
    return yieldWith(L, kOcclusion, 1);
}

}

void openPathfinding(Env& env) {
    keepConstructor(env, &kWaypointNew, "PathWaypoint", "new");
    registerMethod("PathfindingService", "CreatePath", createPath);
    registerMethod("PathfindingService", "FindPathAsync", findPathAsync, finishYield);
    registerMethod("PathfindingService", "ComputeRawPathAsync", computePathAsync, finishYield);
    registerMethod("PathfindingService", "ComputeSmoothPathAsync", computePathAsync, finishYield);
    registerMethod("Path", "ComputeAsync", computeAsync, finishYield);
    registerMethod("Path", "GetPointCoordinates", getPointCoordinates);
    registerMethod("Path", "GetWaypoints", getWaypoints);
    registerMethod("Path", "CheckOcclusionAsync", checkOcclusion, finishYield);
}

// by LeakD - leakd.fr
}
