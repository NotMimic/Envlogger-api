// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/geometry.h"

#include "engine/services/common.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

namespace rbx::services::geometry {
namespace {

namespace math = dt::math;

constexpr float kPi = 3.14159274f;
constexpr int kCylinderSides = 16;
constexpr float kInfinity = std::numeric_limits<float>::infinity();

Vector3 rotate(const CFrame& f, const Vector3& v) { return math::apply(f.r, v); }
Vector3 unrotate(const CFrame& f, const Vector3& v) { return math::apply(math::transpose(f.r), v); }
Vector3 toWorld(const CFrame& f, const Vector3& p) { return math::add(f.position, rotate(f, p)); }
Vector3 toLocal(const CFrame& f, const Vector3& p) { return unrotate(f, math::sub(p, f.position)); }

void finish(Poly& poly, std::vector<std::vector<uint8_t>> list) {
    Vector3 centre;
    for (const Vector3& v : poly.vertices)
        centre = math::add(centre, v);
    centre = math::scale(centre, 1.0f / float(poly.vertices.size()));
    for (std::vector<uint8_t>& loop : list) {
        Vector3 normal;
        for (size_t i = 0; i < loop.size(); ++i) {
            const Vector3 &a = poly.vertices[loop[i]], &b = poly.vertices[loop[(i + 1) % loop.size()]];
            normal.x += (a.y - b.y) * (a.z + b.z);
            normal.y += (a.z - b.z) * (a.x + b.x);
            normal.z += (a.x - b.x) * (a.y + b.y);
        }
        normal = math::unit(normal);
        if (math::dot(normal, math::sub(poly.vertices[loop[0]], centre)) < 0) {
            std::reverse(loop.begin(), loop.end());
            normal = math::neg(normal);
        }
        poly.faces.push_back({normal, math::dot(normal, poly.vertices[loop[0]]), loop});
    }
    for (const Poly::Face& face : poly.faces)
        for (size_t i = 0; i < face.loop.size(); ++i) {
            uint8_t a = face.loop[i], b = face.loop[(i + 1) % face.loop.size()];
            if (a > b)
                continue;
            Vector3 d = math::unit(math::sub(poly.vertices[b], poly.vertices[a]));
            size_t at = 0;
            while (at < poly.directions.size() && math::magnitude(math::cross(d, poly.directions[at])) > 1e-4f)
                ++at;
            if (at == poly.directions.size())
                poly.directions.push_back(d);
            poly.edges.push_back({a, b, uint8_t(at)});
        }
}

// by LeakD - leakd.fr
void buildPoly(Shape& shape) {
    Poly& p = shape.poly;
    const float x = shape.half.x, y = shape.half.y, z = shape.half.z;
    switch (shape.kind) {
    case Kind::Box:
        for (int i = 0; i < 8; ++i)
            p.vertices.push_back({i & 1 ? x : -x, i & 2 ? y : -y, i & 4 ? z : -z});
        finish(p, {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}});
        break;
    case Kind::Wedge:
        p.vertices = {{-x, -y, -z}, {x, -y, -z}, {-x, -y, z}, {x, -y, z}, {-x, y, z}, {x, y, z}};
        finish(p, {{0, 1, 3, 2}, {2, 3, 5, 4}, {0, 4, 5, 1}, {0, 2, 4}, {1, 5, 3}});
        break;
    case Kind::CornerWedge:
        p.vertices = {{-x, -y, -z}, {x, -y, -z}, {-x, -y, z}, {x, -y, z}, {x, y, -z}};
        finish(p, {{0, 1, 3, 2}, {0, 4, 1}, {1, 4, 3}, {0, 2, 4}, {2, 3, 4}});
        break;
    case Kind::Cylinder: {
        for (int end = 0; end < 2; ++end)
            for (int k = 0; k < kCylinderSides; ++k) {
                float a = 2 * kPi * float(k) / kCylinderSides;
                p.vertices.push_back({end ? x : -x, shape.radius * std::cos(a), shape.radius * std::sin(a)});
            }
        std::vector<std::vector<uint8_t>> loops;
        constexpr int n = kCylinderSides;
        for (int k = 0; k < n; ++k)
            loops.push_back({uint8_t(k), uint8_t((k + 1) % n), uint8_t(n + (k + 1) % n), uint8_t(n + k)});
        std::vector<uint8_t> near, far;
        for (int k = 0; k < n; ++k) {
            near.push_back(uint8_t(k));
            far.push_back(uint8_t(n + k));
        }
        loops.push_back(near);
        loops.push_back(far);
        Vector3 centre;
        for (std::vector<uint8_t>& loop : loops) {
            Vector3 normal;
            for (size_t i = 0; i < loop.size(); ++i) {
                const Vector3 &a = p.vertices[loop[i]], &b = p.vertices[loop[(i + 1) % loop.size()]];
                normal.x += (a.y - b.y) * (a.z + b.z);
                normal.y += (a.z - b.z) * (a.x + b.x);
                normal.z += (a.x - b.x) * (a.y + b.y);
            }
            normal = math::unit(normal);
            if (math::dot(normal, math::sub(p.vertices[loop[0]], centre)) < 0) {
                std::reverse(loop.begin(), loop.end());
                normal = math::neg(normal);
            }
            p.faces.push_back({normal, math::dot(normal, p.vertices[loop[0]]), loop});
        }
        for (int k = 0; k < n; ++k) {
            p.edges.push_back({uint8_t(k), uint8_t((k + 1) % n), 0});
            p.edges.push_back({uint8_t(n + k), uint8_t(n + (k + 1) % n), 0});
            p.edges.push_back({uint8_t(k), uint8_t(n + k), 0});
        }
        p.directions = {{1, 0, 0}};
        for (Poly::Edge& e : p.edges) {
            Vector3 d = math::unit(math::sub(p.vertices[e.b], p.vertices[e.a]));
            size_t at = 0;
            while (at < p.directions.size() && math::magnitude(math::cross(d, p.directions[at])) > 1e-4f)
                ++at;
            if (at == p.directions.size())
                p.directions.push_back(d);
            e.direction = uint8_t(at);
        }
        break;
    }
    case Kind::Ball:
    case Kind::Hull: break;
    }
}

// leakd.fr
struct Entry {
    float t = 0;
    Vector3 normal;
    bool corner = false;
};

Vector3 exactUnit(const Vector3& v) {
    const double length = std::sqrt(double(v.x) * v.x + double(v.y) * v.y + double(v.z) * v.z);
    return {float(v.x / length), float(v.y / length), float(v.z / length)};
}

struct Slope {
    int axis;
    float side;
};

bool rayBox(const Vector3& half, std::initializer_list<Slope> slopes, const Vector3& o, const Vector3& d, Entry& entry) {
    const float os[3] = {o.x, o.y, o.z}, ds[3] = {d.x, d.y, d.z}, hs[3] = {half.x, half.y, half.z};
    float enter = 0, exit = kInfinity, normal[3] = {};
    bool met = false;
    for (int i = 0; i < 3; ++i) {
        if (ds[i] == 0) {
            if (os[i] < -hs[i] || (slopes.size() ? os[i] >= hs[i] : os[i] > hs[i]))
                return false;
            continue;
        }
        const float side = ds[i] > 0 ? -1.0f : 1.0f, inverse = 1.0f / ds[i];
        const float in = (side * hs[i] - os[i]) * inverse;
        if (in > enter) {
            enter = in;
            normal[0] = normal[1] = normal[2] = 0;
            normal[i] = side;
            met = true;
            entry.corner = false;
        } else if (in == enter && met) {
            entry.corner = true;
        }
        exit = std::min(exit, (-side * hs[i] - os[i]) * inverse);
    }
    for (const Slope& slope : slopes) {
        const int j = slope.axis;
        const float above = hs[j] * os[1] - slope.side * hs[1] * os[j], rising = hs[j] * ds[1] - slope.side * hs[1] * ds[j];
        if (rising == 0) {
            if (above > 0)
                return false;
            continue;
        }
        const float at = -above / rising;
        if (rising > 0) {
            exit = std::min(exit, at);
        } else if (at >= enter && !(at == enter && entry.corner)) {
            enter = at;
            normal[0] = normal[2] = 0;
            normal[1] = hs[j];
            normal[j] = -slope.side * hs[1];
            met = true;
            entry.corner = false;
        }
    }
    if (!met || enter > exit + (slopes.size() > 1 ? 1e-4f : 0.0f) || (slopes.size() == 1 && enter == exit))
        return false;
    entry.t = enter;
    entry.normal = exactUnit({normal[0], normal[1], normal[2]});
    return true;
}

// by Prostone
bool rayBall(float radius, const Vector3& o, const Vector3& d, Entry& entry) {
    const float b = math::dot(o, d), c = math::dot(o, o) - radius * radius, square = b * b - c;
    if (!(square >= 0))
        return false;
    entry.t = -b - std::sqrt(square);
    entry.normal = exactUnit(math::add(o, math::scale(d, entry.t)));
    return true;
}

bool rayCylinder(float length, float radius, const Vector3& o, const Vector3& d, Entry& entry) {
    bool met = false;
    if (d.x != 0) {
        const float side = d.x > 0 ? -1.0f : 1.0f, cap = (side * length - o.x) * (1.0f / d.x);
        const float y = o.y + d.y * cap, z = o.z + d.z * cap;
        if (cap > 0 && y * y + z * z <= radius * radius) {
            entry = {cap, {side, 0, 0}};
            met = true;
        }
    }
    const float a = d.y * d.y + d.z * d.z, b = o.y * d.y + o.z * d.z;
    const float c = o.y * o.y + (o.z * o.z - radius * radius), square = b * b - a * c;
    if (a > 0 && square > 0) {
        const float t = (-b - std::sqrt(square)) / a, x = o.x + d.x * t;
        if (t > 0 && (!met || t < entry.t) && std::fabs(x) <= length) {
            entry = {t, exactUnit({0, o.y + d.y * t, o.z + d.z * t}), std::fabs(x) == length};
            met = true;
        }
    }
    return met;
}

bool rayPoly(const Poly& poly, const Vector3& o, const Vector3& d, Entry& entry) {
    float enter = -kInfinity, exit = kInfinity;
    for (const Poly::Face& face : poly.faces) {
        float speed = math::dot(face.normal, d), away = face.offset - math::dot(face.normal, o);
        if (speed == 0) {
            if (away < 0)
                return false;
            continue;
        }
        float at = away / speed;
        if (speed < 0) {
            if (at > enter) {
                enter = at;
                entry.normal = face.normal;
            }
        } else {
            exit = std::min(exit, at);
        }
    }
    entry.t = enter;
    return enter <= exit;
}

// made by Prostone - leakd.fr
Vector3 onSegment(const Vector3& a, const Vector3& b, const Vector3& p) {
    Vector3 ab = math::sub(b, a);
    float length = math::dot(ab, ab);
    float t = length > 0 ? std::clamp(math::dot(math::sub(p, a), ab) / length, 0.0f, 1.0f) : 0;
    return math::add(a, math::scale(ab, t));
}

Vector3 closestOnPoly(const Poly& poly, const Vector3& p) {
    bool inside = true;
    float best = kInfinity;
    Vector3 nearest = p;
    for (const Poly::Face& face : poly.faces) {
        float ahead = math::dot(face.normal, p) - face.offset;
        if (ahead <= 0)
            continue;
        inside = false;
        Vector3 q = math::sub(p, math::scale(face.normal, ahead));
        bool within = true;
        Vector3 edgeBest = q;
        float edgeDistance = kInfinity;
        for (size_t i = 0; i < face.loop.size(); ++i) {
            const Vector3 &a = poly.vertices[face.loop[i]], &b = poly.vertices[face.loop[(i + 1) % face.loop.size()]];
            if (math::dot(math::cross(math::sub(b, a), face.normal), math::sub(q, a)) > 0) {
                within = false;
                Vector3 c = onSegment(a, b, p);
                float d = math::magnitude(math::sub(c, p));
                if (d < edgeDistance) {
                    edgeDistance = d;
                    edgeBest = c;
                }
            }
        }
        Vector3 candidate = within ? q : edgeBest;
        float d = math::magnitude(math::sub(candidate, p));
        if (d < best) {
            best = d;
            nearest = candidate;
        }
    }
    return inside ? p : nearest;
}

Vector3 closestLocal(const Shape& shape, const Vector3& p) {
    switch (shape.kind) {
    case Kind::Box:
        return {std::clamp(p.x, -shape.half.x, shape.half.x), std::clamp(p.y, -shape.half.y, shape.half.y),
            std::clamp(p.z, -shape.half.z, shape.half.z)};
    case Kind::Ball: {
        float d = math::magnitude(p);
        return d <= shape.radius || !(d > 0) ? p : math::scale(p, shape.radius / d);
    }
    case Kind::Cylinder: {
        float radial = std::sqrt(p.y * p.y + p.z * p.z);
        float k = radial > shape.radius ? shape.radius / radial : 1;
        return {std::clamp(p.x, -shape.half.x, shape.half.x), p.y * k, p.z * k};
    }
    default: return closestOnPoly(shape.poly, p);
    }
}

// LeakD Env Logger
struct Points {
    static constexpr int kMax = 48;
    std::array<ContactPoint, kMax> items;
    int count = 0;
    void add(const ContactPoint& p) {
        if (count < kMax)
            items[count++] = p;
    }
};

void reduce(const Points& all, const Vector3& normal, Manifold& out) {
    out.count = 0;
    if (all.count <= 4) {
        for (int i = 0; i < all.count; ++i)
            out.points[out.count++] = all.items[i];
        return;
    }
    int first = 0;
    for (int i = 1; i < all.count; ++i)
        if (all.items[i].separation < all.items[first].separation - 1e-5f)
            first = i;
    int second = -1;
    float far = -1;
    for (int i = 0; i < all.count; ++i) {
        float d = math::magnitude(math::sub(all.items[i].position, all.items[first].position));
        if (i != first && d > far) {
            far = d;
            second = i;
        }
    }
    int third = -1, fourth = -1;
    float most = 0, least = 0;
    Vector3 line = math::sub(all.items[second].position, all.items[first].position);
    for (int i = 0; i < all.count; ++i) {
        float area = math::dot(math::cross(line, math::sub(all.items[i].position, all.items[first].position)), normal);
        if (area > most) {
            most = area;
            third = i;
        }
        if (area < least) {
            least = area;
            fourth = i;
        }
    }
    for (int i : {first, second, third, fourth})
        if (i >= 0)
            out.points[out.count++] = all.items[i];
}

// by LeakD
bool ballBall(float ra, const Vector3& a, float rb, const Vector3& b, float margin, Manifold& out) {
    Vector3 d = math::sub(b, a);
    float distance = math::magnitude(d), separation = distance - ra - rb;
    if (!(separation <= margin))
        return false;
    out.normal = distance > 1e-6f ? math::scale(d, 1 / distance) : Vector3{0, 1, 0};
    out.count = 1;
    out.points[0] = {math::add(a, math::scale(out.normal, ra + separation / 2)), separation, 0};
    return true;
}

bool ballSolid(float radius, const Vector3& centre, const Shape& solid, const CFrame& at, float margin, Manifold& out) {
    Vector3 c = toLocal(at, centre);
    Vector3 q = closestLocal(solid, c);
    Vector3 d = math::sub(c, q);
    float distance = math::magnitude(d);
    Vector3 away;
    float separation;
    if (distance > 1e-5f) {
        away = math::scale(d, 1 / distance);
        separation = distance - radius;
    } else if (const float r = std::sqrt(c.y * c.y + c.z * c.z); solid.kind == Kind::Cylinder && r > 1e-6f && r - solid.radius > std::fabs(c.x) - solid.half.x) {
        away = {0, c.y / r, c.z / r};
        separation = r - solid.radius - radius;
        q = math::scale(away, solid.radius);
        q.x = c.x;
    } else {
        float best = -kInfinity;
        for (const Poly::Face& face : solid.poly.faces) {
            float s = math::dot(face.normal, c) - face.offset;
            if (s > best) {
                best = s;
                away = face.normal;
            }
        }
        separation = best - radius;
        q = math::sub(c, math::scale(away, best));
    }
    if (!(separation <= margin))
        return false;
    out.normal = math::neg(rotate(at, away));
    out.count = 1;
    out.points[0] = {toWorld(at, q), separation, 0};
    return true;
}

// Discord: prostone_hel - leakd.fr
struct Placed {
    std::array<Vector3, 2 * kCylinderSides> vertices;
    int count = 0;
    Vector3 centre;
};

float lowest(const Placed& b, const Vector3& n) {
    float best = kInfinity;
    for (int i = 0; i < b.count; ++i)
        best = std::min(best, math::dot(n, b.vertices[i]));
    return best;
}

float highest(const std::vector<Vector3>& v, const Vector3& n) {
    float best = -kInfinity;
    for (const Vector3& p : v)
        best = std::max(best, math::dot(n, p));
    return best;
}

bool polyPoly(const Poly& a, const CFrame& at, const Poly& b, const CFrame& bt, float margin, Manifold& out) {
    CFrame rel = math::compose(math::inverse(at), bt);
    Placed placed;
    placed.count = int(std::min<size_t>(b.vertices.size(), placed.vertices.size()));
    for (int i = 0; i < placed.count; ++i) {
        placed.vertices[i] = toWorld(rel, b.vertices[i]);
        placed.centre = math::add(placed.centre, placed.vertices[i]);
    }
    placed.centre = math::scale(placed.centre, 1.0f / float(placed.count));
    Vector3 centreA;
    for (const Vector3& v : a.vertices)
        centreA = math::add(centreA, v);
    centreA = math::scale(centreA, 1.0f / float(a.vertices.size()));

    float faceA = -kInfinity, faceB = -kInfinity, edge = -kInfinity;
    size_t bestA = 0, bestB = 0;
    for (size_t i = 0; i < a.faces.size(); ++i) {
        float s = lowest(placed, a.faces[i].normal) - a.faces[i].offset;
        if (s > faceA) {
            faceA = s;
            bestA = i;
        }
        if (faceA > margin)
            return false;
    }
    for (size_t i = 0; i < b.faces.size(); ++i) {
        Vector3 n = rotate(rel, b.faces[i].normal);
        float offset = math::dot(n, placed.vertices[b.faces[i].loop[0]]);
        float s = -highest(a.vertices, math::neg(n)) - offset;
        if (s > faceB) {
            faceB = s;
            bestB = i;
        }
        if (faceB > margin)
            return false;
    }
    Vector3 edgeAxis;
    size_t dirA = 0, dirB = 0;
    for (size_t i = 0; i < a.directions.size(); ++i)
        for (size_t j = 0; j < b.directions.size(); ++j) {
            Vector3 axis = math::cross(a.directions[i], rotate(rel, b.directions[j]));
            float length = math::magnitude(axis);
            if (!(length > 1e-4f))
                continue;
            axis = math::scale(axis, 1 / length);
            if (math::dot(axis, math::sub(placed.centre, centreA)) < 0)
                axis = math::neg(axis);
            float s = lowest(placed, axis) - highest(a.vertices, axis);
            if (s > margin)
                return false;
            if (s > edge) {
                edge = s;
                edgeAxis = axis;
                dirA = i;
                dirB = j;
            }
        }

// by LeakD - leakd.fr
    float face = std::max(faceA, faceB);
    if (edge > face + 0.002f) {
        const Poly::Edge *ea = nullptr, *eb = nullptr;
        float reachA = -kInfinity, reachB = kInfinity;
        for (const Poly::Edge& e : a.edges)
            if (e.direction == dirA) {
                float r = math::dot(edgeAxis, math::add(a.vertices[e.a], a.vertices[e.b]));
                if (r > reachA) {
                    reachA = r;
                    ea = &e;
                }
            }
        for (const Poly::Edge& e : b.edges)
            if (e.direction == dirB) {
                float r = math::dot(edgeAxis, math::add(placed.vertices[e.a], placed.vertices[e.b]));
                if (r < reachB) {
                    reachB = r;
                    eb = &e;
                }
            }
        if (ea && eb) {
            Vector3 p1 = a.vertices[ea->a], q1 = a.vertices[ea->b], p2 = placed.vertices[eb->a], q2 = placed.vertices[eb->b];
            Vector3 d1 = math::sub(q1, p1), d2 = math::sub(q2, p2), r = math::sub(p1, p2);
            float aa = math::dot(d1, d1), ee = math::dot(d2, d2), f = math::dot(d2, r), c = math::dot(d1, r),
                  bb = math::dot(d1, d2), den = aa * ee - bb * bb;
            float s = den > 1e-8f ? std::clamp((bb * f - c * ee) / den, 0.0f, 1.0f) : 0;
            float t = ee > 0 ? std::clamp((bb * s + f) / ee, 0.0f, 1.0f) : 0;
            s = aa > 0 ? std::clamp((bb * t - c) / aa, 0.0f, 1.0f) : 0;
            Vector3 x = math::add(p1, math::scale(d1, s)), y = math::add(p2, math::scale(d2, t));
            out.normal = rotate(at, edgeAxis);
            out.count = 1;
            out.points[0] = {toWorld(at, math::scale(math::add(x, y), 0.5f)), edge,
                uint32_t(0x80000000u | (uint32_t(ea - a.edges.data()) << 8) | uint32_t(eb - b.edges.data()))};
            return true;
        }
    }

    bool fromA = faceA >= faceB - 0.001f;
    Vector3 normal;
    float offset;
    Points polygon;
    Points clipped;
    const std::vector<uint8_t>* reference;
    std::array<Vector3, 2 * kCylinderSides> refVertices{};
    if (fromA) {
        normal = a.faces[bestA].normal;
        offset = a.faces[bestA].offset;
        reference = &a.faces[bestA].loop;
        for (size_t i = 0; i < a.vertices.size() && i < refVertices.size(); ++i)
            refVertices[i] = a.vertices[i];
        size_t incident = 0;
        float facing = kInfinity;
        for (size_t i = 0; i < b.faces.size(); ++i) {
            float d = math::dot(rotate(rel, b.faces[i].normal), normal);
            if (d < facing) {
                facing = d;
                incident = i;
            }
        }
        for (uint8_t v : b.faces[incident].loop)
            polygon.add({placed.vertices[v], 0, uint32_t((bestA << 16) | (incident << 8) | v)});
    } else {
        normal = rotate(rel, b.faces[bestB].normal);
        offset = math::dot(normal, placed.vertices[b.faces[bestB].loop[0]]);
        reference = &b.faces[bestB].loop;
        refVertices = placed.vertices;
        size_t incident = 0;
        float facing = kInfinity;
        for (size_t i = 0; i < a.faces.size(); ++i) {
            float d = math::dot(a.faces[i].normal, normal);
            if (d < facing) {
                facing = d;
                incident = i;
            }
        }
        for (uint8_t v : a.faces[incident].loop)
            polygon.add({a.vertices[v], 0, uint32_t((1u << 30) | (bestB << 16) | (incident << 8) | v)});
    }
    for (size_t side = 0; side < reference->size() && polygon.count; ++side) {
        Vector3 from = refVertices[(*reference)[side]], to = refVertices[(*reference)[(side + 1) % reference->size()]];
        Vector3 out_ = math::cross(math::sub(to, from), normal);
        float length = math::magnitude(out_);
        if (!(length > 0))
            continue;
        out_ = math::scale(out_, 1 / length);
        clipped.count = 0;
        for (int i = 0; i < polygon.count; ++i) {
            const ContactPoint &p = polygon.items[i], &q = polygon.items[(i + 1) % polygon.count];
            float dp = math::dot(out_, math::sub(p.position, from)), dq = math::dot(out_, math::sub(q.position, from));
            if (dp <= 1e-5f)
                clipped.add(p);
            if ((dp <= 1e-5f) != (dq <= 1e-5f) && std::fabs(dp - dq) > 1e-9f)
                clipped.add({math::lerp(p.position, q.position, dp / (dp - dq)), 0,
                    uint32_t(0x40000000u | (uint32_t(side) << 16) | (p.feature & 0xffff))});
        }
        polygon = clipped;
    }
    Points kept;
    Vector3 worldNormal = rotate(at, normal);
    for (int i = 0; i < polygon.count; ++i) {
        ContactPoint p = polygon.items[i];
        float separation = math::dot(normal, p.position) - offset;
        if (separation <= margin) {
            p.separation = separation;
            p.position = toWorld(at, math::sub(p.position, math::scale(normal, separation / 2)));
            kept.add(p);
        }
    }
    if (!kept.count)
        return false;
    out.normal = fromA ? worldNormal : math::neg(worldNormal);
    reduce(kept, out.normal, out);
    return true;
}

// leakd.fr
}

Shape boxShape(const Vector3& size) {
    Shape shape;
    shape.half = math::scale(size, 0.5f);
    buildPoly(shape);
    return shape;
}

Shape ballShape(float radius) {
    Shape shape;
    shape.kind = Kind::Ball;
    shape.radius = radius;
    shape.half = {radius, radius, radius};
    return shape;
}

Shape hullShape(std::vector<Vector3> vertices, std::vector<std::vector<uint8_t>> loops) {
    Shape shape;
    shape.kind = Kind::Hull;
    for (const Vector3& v : vertices)
        shape.half = {std::max(shape.half.x, std::fabs(v.x)), std::max(shape.half.y, std::fabs(v.y)), std::max(shape.half.z, std::fabs(v.z))};
    shape.poly.vertices = std::move(vertices);
    finish(shape.poly, std::move(loops));
    return shape;
}

Shape shapeOf(const Instance& part, bool solid) {
    if (const Shape* hull = hullOf(part))
        return *hull;
    Vector3 size = partSize(part);
    size = {std::max(size.x, 0.05f), std::max(size.y, 0.05f), std::max(size.z, 0.05f)};
    Shape shape;
    shape.half = math::scale(size, 0.5f);
    if (part.isA("WedgePart")) {
        shape.kind = Kind::Wedge;
    } else if (part.isA("CornerWedgePart")) {
        shape.kind = Kind::CornerWedge;
    } else if (part.isA("Part")) {
        switch (enumNumber(part, "Shape")) {
        case 0: return ballShape(std::min({size.x, size.y, size.z}) / 2);
        case 2:
            shape.kind = Kind::Cylinder;
            shape.radius = std::min(size.y, size.z) / 2;
            shape.half = {size.x / 2, shape.radius, shape.radius};
            break;
        case 3: shape.kind = Kind::Wedge; break;
        case 4: shape.kind = Kind::CornerWedge; break;
        default: break;
        }
    }
    if (solid || shape.kind == Kind::Wedge || shape.kind == Kind::CornerWedge)
        buildPoly(shape);
    return shape;
}

// by Prostone
bool raycast(const Shape& shape, const CFrame& frame, const Vector3& origin, const Vector3& direction, Cast& out) {
    const float length = math::magnitude(direction);
    if (!(length > 0) || !std::isfinite(length))
        return false;
    const Vector3 o = toLocal(frame, origin), d = unrotate(frame, math::scale(direction, 1.0f / length));
    Entry entry;
    bool met;
    switch (shape.kind) {
    case Kind::Box: met = rayBox(shape.half, {}, o, d, entry); break;
    case Kind::Wedge: met = rayBox(shape.half, {{2, 1}}, o, d, entry); break;
    case Kind::CornerWedge: met = rayBox(shape.half, {{2, -1}, {0, 1}}, o, d, entry); break;
    case Kind::Ball: met = rayBall(shape.radius, o, d, entry); break;
    case Kind::Cylinder: met = rayCylinder(shape.half.x, shape.radius, o, d, entry); break;
    default: met = rayPoly(shape.poly, o, d, entry); break;
    }
    if (!met || !(entry.t > 0) || !(entry.t < length))
        return false;
    out.point = math::add(frame.position, rotate(frame, math::add(o, math::scale(d, entry.t))));
    out.distance = math::magnitude(math::sub(out.point, origin));
    out.normal = entry.corner ? Vector3{-(direction.x / length), -(direction.y / length), -(direction.z / length)} : rotate(frame, entry.normal);
    out.normal = {out.normal.x + 0.0f, out.normal.y + 0.0f, out.normal.z + 0.0f};
    return true;
}

bool raycast(const Shape& shape, const CFrame& frame, const Vector3& origin, const Vector3& direction, float& t, Vector3& normal) {
    Cast hit;
    if (!raycast(shape, frame, origin, direction, hit))
        return false;
    t = std::min(hit.distance / math::magnitude(direction), 1.0f);
    normal = hit.normal;
    return true;
}

bool raycast(const Surface& s, const Vector3& origin, const Vector3& direction, float& t) {
    const double o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    const double n[3] = {s.normal.x, s.normal.y, s.normal.z};
    const Vector3& on = s.flat ? s.low : s.a;
    const double facing = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
    if (!(facing < 0))
        return false;
    const double at = (n[0] * (on.x - o[0]) + n[1] * (on.y - o[1]) + n[2] * (on.z - o[2])) / facing;
    if (!(at >= 0 && at <= 1))
        return false;
    const double p[3] = {o[0] + d[0] * at, o[1] + d[1] * at, o[2] + d[2] * at};
    constexpr double slack = 1e-4;
    if (s.flat) {
        const double low[3] = {s.low.x, s.low.y, s.low.z}, high[3] = {s.high.x, s.high.y, s.high.z};
        for (int i = 0; i < 3; ++i)
            if (n[i] == 0 && (p[i] < low[i] - slack || p[i] > high[i] + slack))
                return false;
    } else {
        const Vector3* corners[3] = {&s.a, &s.b, &s.c};
        for (int i = 0; i < 3; ++i) {
            const Vector3 &from = *corners[i], &to = *corners[(i + 1) % 3];
            const double e[3] = {double(to.x) - from.x, double(to.y) - from.y, double(to.z) - from.z};
            const double q[3] = {p[0] - from.x, p[1] - from.y, p[2] - from.z};
            const double side = n[0] * (e[1] * q[2] - e[2] * q[1]) + n[1] * (e[2] * q[0] - e[0] * q[2]) + n[2] * (e[0] * q[1] - e[1] * q[0]);
            if (side < -slack * std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]))
                return false;
        }
    }
    t = float(at);
    return true;
}

// made by Prostone - leakd.fr
Shape behind(const Surface& s, CFrame& at) {
    constexpr float depth = 4;
    at = {};
    const Vector3 back = math::scale(s.normal, -depth);
    if (s.flat) {
        const Vector3 other = math::add(s.low, back), end = math::add(s.high, back);
        const Vector3 low{std::min(s.low.x, other.x), std::min(s.low.y, other.y), std::min(s.low.z, other.z)};
        const Vector3 high{std::max(s.high.x, end.x), std::max(s.high.y, end.y), std::max(s.high.z, end.z)};
        at.position = math::scale(math::add(low, high), 0.5f);
        return boxShape(math::sub(high, low));
    }
    at.position = math::add(math::scale(math::add(math::add(s.a, s.b), s.c), 1.0f / 3), math::scale(back, 0.5f));
    std::vector<Vector3> corners;
    for (const Vector3& p : {s.a, s.b, s.c})
        corners.push_back(math::sub(p, at.position));
    for (int i = 0; i < 3; ++i)
        corners.push_back(math::add(corners[i], back));
    return hullShape(std::move(corners), {{0, 1, 2}, {3, 4, 5}, {0, 1, 4, 3}, {1, 2, 5, 4}, {2, 0, 3, 5}});
}

Vector3 closestPoint(const Shape& shape, const CFrame& frame, const Vector3& point) {
    Vector3 p = toLocal(frame, point);
    if (shape.kind == Kind::Ball) {
        if (const float d = math::magnitude(p); d > shape.radius)
            p = math::scale(math::scale(p, 1.0f / d), shape.radius);
    } else if (shape.kind == Kind::Cylinder) {
        const float angle = std::atan2(p.y, p.z), across = std::min(std::sqrt(p.y * p.y + p.z * p.z), shape.radius);
        p = {std::clamp(p.x, -shape.half.x, shape.half.x), across * std::sin(angle), across * std::cos(angle)};
    } else {
        p = closestLocal(shape, p);
    }
    return toWorld(frame, p);
}

bool collide(const Shape& a, const CFrame& at, const Shape& b, const CFrame& bt, float margin, Manifold& out) {
    if (a.kind == Kind::Ball && b.kind == Kind::Ball)
        return ballBall(a.radius, at.position, b.radius, bt.position, margin, out);
    if (a.kind == Kind::Ball)
        return ballSolid(a.radius, at.position, b, bt, margin, out);
    if (b.kind == Kind::Ball) {
        if (!ballSolid(b.radius, bt.position, a, at, margin, out))
            return false;
        out.normal = math::neg(out.normal);
        return true;
    }
    return polyPoly(a.poly, at, b.poly, bt, margin, out);
}

// LeakD Env Logger
namespace {

struct Precise {
    double x = 0, y = 0, z = 0;
    Precise(double x, double y, double z) : x(x), y(y), z(z) {}
    Precise(const Vector3& v) : x(v.x), y(v.y), z(v.z) {}
    Precise operator+(const Precise& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Precise operator-(const Precise& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Precise operator*(double k) const { return {x * k, y * k, z * k}; }
    double dot(const Precise& o) const { return x * o.x + y * o.y + z * o.z; }
    double length() const { return std::sqrt(dot(*this)); }
    Vector3 single() const { return {float(x), float(y), float(z)}; }
};

Precise crossOf(const Precise& a, const Precise& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Precise closestTo(const Shape& shape, const Precise& p) {
    const double x = shape.half.x, y = shape.half.y, z = shape.half.z;
    switch (shape.kind) {
    case Kind::Box: return {std::clamp(p.x, -x, x), std::clamp(p.y, -y, y), std::clamp(p.z, -z, z)};
    case Kind::Ball: {
        const double d = p.length();
        return d <= shape.radius || !(d > 0) ? p : p * (shape.radius / d);
    }
    case Kind::Cylinder: {
        const double radial = std::sqrt(p.y * p.y + p.z * p.z), k = radial > shape.radius ? shape.radius / radial : 1;
        return {std::clamp(p.x, -x, x), p.y * k, p.z * k};
    }
    default: break;
    }
    double best = std::numeric_limits<double>::infinity();
    Precise nearest = p;
    auto offer = [&](const Precise& q) {
        if (const double d = (q - p).length(); d < best) {
            best = d;
            nearest = q;
        }
    };
    for (const Poly::Face& face : shape.poly.faces) {
        const Precise n = face.normal;
        const double ahead = n.dot(p) - face.offset;
        if (ahead <= 0)
            continue;
        const Precise q = p - n * ahead;
        bool within = true;
        for (size_t i = 0; i < face.loop.size(); ++i) {
            const Precise a = shape.poly.vertices[face.loop[i]], b = shape.poly.vertices[face.loop[(i + 1) % face.loop.size()]];
            const Precise ab = b - a;
            if (crossOf(ab, n).dot(q - a) > 0) {
                within = false;
                const double length = ab.dot(ab);
                offer(a + ab * (length > 0 ? std::clamp((p - a).dot(ab) / length, 0.0, 1.0) : 0.0));
            }
        }
        if (within)
            offer(q);
    }
    return nearest;
}

// by LeakD
Precise furthest(const Shape& shape, const Precise& d, double round) {
    if (shape.kind == Kind::Ball) {
        const double size = d.length();
        return size > 0 ? d * (shape.radius / size) : Precise(shape.radius, 0, 0);
    }
    if (shape.kind == Kind::Hull)
        round = 0;
    round = std::min(round, double(std::min({shape.half.x, shape.half.y, shape.half.z})));
    if (shape.kind == Kind::Cylinder) {
        const double across = std::sqrt(d.y * d.y + d.z * d.z), k = across > 0 ? (shape.radius - round) / across : 0;
        return Precise(d.x < 0 ? round - shape.half.x : shape.half.x - round, d.y * k, d.z * k) + d * round;
    }
    const auto drawn = [round](float v) { return v < 0 ? v + round : v - round; };
    Precise best(0, 0, 0);
    double most = -std::numeric_limits<double>::infinity();
    for (const Vector3& v : shape.poly.vertices) {
        const Precise corner = round > 0 ? Precise(drawn(v.x), drawn(v.y), drawn(v.z)) : Precise(v);
        if (const double reach = d.dot(corner); reach > most) {
            most = reach;
            best = corner;
        }
    }
    return best + d * round;
}

bool sweepBall(float radius, const Precise& o, const Precise& d, const Shape& solid, double& t, Vector3& normal, Vector3& near) {
    double u = 0;
    for (int step = 0; step < 100; ++step) {
        const Precise centre = o + d * u, closest = closestTo(solid, centre), gap = centre - closest;
        const double distance = gap.length(), free = distance - radius;
        if (step == 0 && free <= 1e-4)
            return false;
        const double closing = distance > 0 ? -gap.dot(d) / distance : 0;
        const double next = closing > 0 ? u + free / closing : 2;
        if (free <= 1e-7 || next == u) {
            t = u;
            normal = (gap * (1 / distance)).single();
            near = closest.single();
            return true;
        }
        if (!(next <= 1))
            return false;
        u = next;
    }
    return false;
}

// Discord: prostone_hel - leakd.fr
Vector3 castNormal(const Vector3& n) {
    constexpr float k = 0.99999994f;
    return {n.x * k + 0.0f, n.y * k + 0.0f, n.z * k + 0.0f};
}

}

bool within(const Shape& a, const CFrame& at, const Shape& b, const CFrame& bt, float margin) {
    const math::Mat aBack = math::transpose(at.r), bBack = math::transpose(bt.r);
    const Precise middle = Precise(at.position) - Precise(bt.position);
    const double wider = std::max(margin, 0.0f), least = margin < 0 ? -margin : 0;
    const double round = a.kind == Kind::Cylinder || b.kind == Kind::Cylinder ? 0.05 : 0;
    auto turn = [](const math::Mat& m, const Precise& v) {
        return Precise(m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z);
    };
    auto reach = [&](const Precise& d) {
        return middle + turn(at.r, furthest(a, turn(aBack, d), round)) - turn(bt.r, furthest(b, turn(bBack, d * -1), round)) + d * wider;
    };
    struct Side {
        std::array<int, 3> at;
        Precise normal;
        double offset;
    };
    std::vector<Precise> points;
    std::vector<Side> sides;
    const auto unit = [](const Precise& v) { return v * (1 / std::max(v.length(), 1e-300)); };
    const auto add = [&](int i, int j, int k) {
        const Precise n = unit(crossOf(points[j] - points[i], points[k] - points[i]));
        sides.push_back({{i, j, k}, n, n.dot(points[i])});
    };
    const Precise along = middle.length() > 1e-6 ? unit(middle) : Precise(1, 0, 0);
    points = {reach(along), reach(along * -1)};
    const Precise edge = unit(points[1] - points[0]);
    const Precise beside = unit(crossOf(edge, std::fabs(edge.x) < 0.6 ? Precise(1, 0, 0) : Precise(0, 1, 0)));
    for (const Precise& d : {beside, beside * -1})
        if (const Precise p = reach(d); points.size() < 3 && crossOf(edge, p - points[0]).length() > 1e-6)
            points.push_back(p);
    if (points.size() < 3)
        return false;
    const Precise up = unit(crossOf(points[1] - points[0], points[2] - points[0]));
    const Precise above = reach(up), below = reach(up * -1);
    const bool isAbove = up.dot(above - points[0]) > up.dot(points[0] - below);
    points.push_back(isAbove ? above : below);
    if (!isAbove)
        std::swap(points[1], points[2]);
    add(0, 2, 1);
    add(0, 1, 3);
    add(1, 2, 3);
    add(2, 0, 3);

// by LeakD - leakd.fr
    for (int step = 0; step < 200; ++step) {
        const Side nearest = *std::min_element(sides.begin(), sides.end(), [](const Side& p, const Side& q) { return p.offset < q.offset; });
        if (nearest.offset > least)
            return true;
        const Precise p = reach(nearest.normal);
        const double deep = nearest.normal.dot(p);
        if (margin > 0 ? deep < least : deep <= least)
            return false;
        if (deep - nearest.offset < 1e-9)
            return true;
        std::vector<Side> kept;
        std::vector<std::pair<int, int>> rim;
        for (const Side& side : sides) {
            if (side.normal.dot(p) - side.offset <= 1e-12) {
                kept.push_back(side);
                continue;
            }
            for (int i = 0; i < 3; ++i) {
                const std::pair<int, int> line{side.at[i], side.at[(i + 1) % 3]};
                if (const auto other = std::find(rim.begin(), rim.end(), std::pair{line.second, line.first}); other != rim.end())
                    rim.erase(other);
                else
                    rim.push_back(line);
            }
        }
        sides = std::move(kept);
        points.push_back(p);
        for (const auto& [i, j] : rim)
            add(i, j, int(points.size()) - 1);
        if (sides.empty())
            return false;
    }
    return true;
}

bool sweep(const Shape& moving, const CFrame& from, const Vector3& direction, const Shape& still, const CFrame& at, double& t,
    Vector3& normal, Vector3& point) {
    if (moving.kind == Kind::Ball || still.kind == Kind::Ball) {
        const bool ballMoves = moving.kind == Kind::Ball;
        const Shape& solid = ballMoves ? still : moving;
        const CFrame& frame = ballMoves ? at : from;
        const float radius = ballMoves ? moving.radius : still.radius;
        const Vector3 centre = toLocal(frame, ballMoves ? from.position : at.position);
        const Vector3 travel = unrotate(frame, ballMoves ? direction : math::neg(direction));
        Vector3 near;
        if (radius < 1e-6f) {
            float hit;
            if (!raycast(solid, frame, ballMoves ? from.position : at.position, ballMoves ? direction : math::neg(direction), hit, normal))
                return false;
            t = hit;
            point = math::add(ballMoves ? from.position : at.position, ballMoves ? math::scale(direction, hit) : Vector3{});
            normal = castNormal(ballMoves ? normal : math::neg(normal));
            return true;
        }
        if (!sweepBall(radius, centre, travel, solid, t, normal, near))
            return false;
        normal = castNormal(rotate(frame, ballMoves ? normal : math::neg(normal)));
        point = toWorld(frame, near);
        if (!ballMoves)
            point = math::add(point, math::scale(direction, float(t)));
        return true;
    }
    const Vector3 origin = at.position;
    CFrame start = from, rest = at;
    start.position = math::sub(from.position, origin);
    rest.position = {};
    float enter = -kInfinity, exit = kInfinity;
    Vector3 entering;
    auto axis = [&](Vector3 n) {
        float size = math::magnitude(n);
        if (!(size > 1e-4f))
            return true;
        n = math::scale(n, 1 / size);
        auto span = [&](const Poly& poly, const CFrame& f, float& low, float& high) {
            Vector3 local = unrotate(f, n);
            float base = math::dot(n, f.position);
            low = kInfinity;
            high = -kInfinity;
            for (const Vector3& v : poly.vertices) {
                float d = math::dot(local, v) + base;
                low = std::min(low, d);
                high = std::max(high, d);
            }
        };
        float aLow, aHigh, bLow, bHigh;
        span(moving.poly, start, aLow, aHigh);
        span(still.poly, rest, bLow, bHigh);
        float speed = math::dot(direction, n);
        if (std::fabs(speed) < 1e-9f)
            return aHigh > bLow && aLow < bHigh;
        float t0 = (bLow - aHigh) / speed, t1 = (bHigh - aLow) / speed;
        if (t0 > t1)
            std::swap(t0, t1);
        if (t0 > enter) {
            enter = t0;
            entering = speed > 0 ? math::neg(n) : n;
        }
        exit = std::min(exit, t1);
        return true;
    };
    for (const Poly::Face& f : moving.poly.faces)
        if (!axis(rotate(from, f.normal)))
            return false;
    for (const Poly::Face& f : still.poly.faces)
        if (!axis(rotate(at, f.normal)))
            return false;
    for (const Vector3& a : moving.poly.directions)
        for (const Vector3& b : still.poly.directions)
            if (!axis(math::cross(rotate(from, a), rotate(at, b))))
                return false;
    if (!(enter > 0 && enter <= 1 && enter <= exit))
        return false;
    t = enter;
    normal = entering;
    const Vector3 moved = math::add(start.position, math::scale(direction, enter));
    point = closestPoint(still, rest, moved);
    if (moving.kind == Kind::Box && still.kind == Kind::Box) {
        const float half[3] = {still.half.x, still.half.y, still.half.z};
        for (int k = 0; k < 3; ++k) {
            float facing = math::dot(math::column(rest.r, k), normal);
            if (std::fabs(facing) < 0.999f)
                continue;
            std::array<Vector3, 8> corners;
            float first = kInfinity;
            for (size_t i = 0; i < corners.size(); ++i) {
                corners[i] = math::add(moved, rotate(start, moving.poly.vertices[i]));
                first = std::min(first, math::dot(corners[i], normal));
            }
            point = math::scale(normal, half[k]);
            for (int j = 0; j < 3; ++j) {
                if (j == k)
                    continue;
                const Vector3 u = math::column(rest.r, j);
                float low = kInfinity, high = -kInfinity;
                for (const Vector3& corner : corners)
                    if (math::dot(corner, normal) < first + 1e-3f) {
                        low = std::min(low, math::dot(corner, u));
                        high = std::max(high, math::dot(corner, u));
                    }
                const float reach = (high - low) / 2, d = (high + low) / 2;
                const float share = half[j] + reach > 0 ? std::clamp(d / (half[j] + reach), -1.0f, 1.0f) : 0;
                point = math::add(point, math::scale(u, half[j] * share));
            }
            break;
        }
    }
    point = math::add(point, origin);
    normal = castNormal(normal);
    return true;
}

// leakd.fr
void bounds(const Shape& shape, const CFrame& frame, Vector3& low, Vector3& high) {
    Vector3 extent;
    const auto& r = frame.r;
    switch (shape.kind) {
    case Kind::Ball: extent = {shape.radius, shape.radius, shape.radius}; break;
    case Kind::Cylinder: {
        Vector3 axis = math::column(r, 0);
        auto along = [&](float a) { return shape.half.x * std::fabs(a) + shape.radius * std::sqrt(std::max(0.0f, 1 - a * a)); };
        extent = {along(axis.x), along(axis.y), along(axis.z)};
        break;
    }
    case Kind::Box:
        extent = {std::fabs(r[0]) * shape.half.x + std::fabs(r[1]) * shape.half.y + std::fabs(r[2]) * shape.half.z,
            std::fabs(r[3]) * shape.half.x + std::fabs(r[4]) * shape.half.y + std::fabs(r[5]) * shape.half.z,
            std::fabs(r[6]) * shape.half.x + std::fabs(r[7]) * shape.half.y + std::fabs(r[8]) * shape.half.z};
        break;
    default: {
        low = {kInfinity, kInfinity, kInfinity};
        high = {-kInfinity, -kInfinity, -kInfinity};
        for (const Vector3& v : shape.poly.vertices) {
            Vector3 w = toWorld(frame, v);
            low = {std::min(low.x, w.x), std::min(low.y, w.y), std::min(low.z, w.z)};
            high = {std::max(high.x, w.x), std::max(high.y, w.y), std::max(high.z, w.z)};
        }
        return;
    }
    }
    low = math::sub(frame.position, extent);
    high = math::add(frame.position, extent);
}

}
