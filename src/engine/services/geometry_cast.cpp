// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <xmmintrin.h>

namespace rbx::services::geometry {
namespace {

namespace math = dt::math;
using math::cross;
using math::dot;

constexpr float kEpsilon = std::numeric_limits<float>::epsilon();
constexpr float kLargest = std::numeric_limits<float>::max();
constexpr float kFlat = 1e-3f;
constexpr float kSkin = 1e-5f;
constexpr int kMostSteps = 64;
constexpr int kFaces[4][3] = {{0, 1, 2}, {0, 2, 3}, {0, 1, 3}, {1, 2, 3}};

float squared(const Vector3& v) { return dot(v, v); }
bool same(const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

Vector3 quickUnit(const Vector3& v) {
    const float square = squared(v), y = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(square)));
    float half = square * 0.5f;
    half *= y;
    half *= y;
    return math::scale(v, y * (1.5f - half));
}

struct Nearest {
    Vector3 point;
    unsigned used = 0;
};

Nearest onLine(const Vector3& a, const Vector3& b) {
    const Vector3 ab = math::sub(b, a);
    const float along = -dot(a, ab), length = squared(ab);
    if (along <= 0)
        return {a, 1};
    if (along >= length)
        return {b, 2};
    const Vector3 c = cross(ab, cross(a, ab));
    return {{c.x / length, c.y / length, c.z / length}, 3};
}

// by Prostone
Nearest onFlatTriangle(const Vector3& a, const Vector3& b, const Vector3& c) {
    Nearest best{c, 4};
    float least = squared(c);
    auto offer = [&](const Vector3& p, unsigned used) {
        if (const float d = squared(p); d < least) {
            least = d;
            best = {p, used};
        }
    };
    offer(a, 1);
    offer(b, 2);
    auto edge = [&](const Vector3& p, const Vector3& q, unsigned atP, unsigned atQ) {
        const Vector3 pq = math::sub(q, p);
        const float length = squared(pq);
        if (length < kEpsilon * kEpsilon)
            return;
        const float v = -dot(p, pq) / length, u = 1.0f - v;
        if (v > 0 && u > 0)
            offer(math::add(math::scale(p, u), math::scale(q, v)), atP | atQ);
    };
    edge(a, c, 1, 4);
    edge(b, c, 2, 4);
    edge(a, b, 1, 2);
    return best;
}

Nearest onTriangle(const Vector3& first, const Vector3& b, const Vector3& last) {
    const bool swapped = squared(math::sub(last, b)) < squared(math::sub(last, first));
    const Vector3 &a = swapped ? last : first, &c = swapped ? first : last;
    const unsigned atA = swapped ? 4 : 1, atC = swapped ? 1 : 4;
    const Vector3 ab = math::sub(b, a), ac = math::sub(c, a), normal = cross(ab, ac);
    const float area = squared(normal);
    if (area < 1e-10f)
        return onFlatTriangle(first, b, last);
    const float d1 = -dot(ab, a), d2 = -dot(ac, a);
    if (d1 <= 0 && d2 <= 0)
        return {a, atA};
    const float d3 = -dot(ab, b), d4 = -dot(ac, b);
    if (d3 >= 0 && d4 <= d3)
        return {b, 2};
    if (d1 * d4 <= d3 * d2 && d1 >= 0 && d3 <= 0)
        return {math::add(a, math::scale(ab, d1 / (d1 - d3))), atA | 2};
    const float d5 = -dot(ab, c), d6 = -dot(ac, c);
    if (d6 >= 0 && d5 <= d6)
        return {c, atC};
    if (d5 * d2 <= d1 * d6 && d2 >= 0 && d6 <= 0)
        return {math::add(a, math::scale(ac, d2 / (d2 - d6))), atA | atC};
    const float d43 = d4 - d3, d56 = d5 - d6;
    if (d3 * d6 <= d5 * d4 && d43 >= 0 && d56 >= 0)
        return {math::add(b, math::scale(math::sub(c, b), d43 / (d43 + d56))), 2 | atC};
    const float length = std::sqrt(area), away = dot(a, normal) / length;
    return {{normal.x * away / length, normal.y * away / length, normal.z * away / length}, 7};
}

// made by Prostone - leakd.fr
unsigned ofFace(unsigned used, const int* face) {
    return (used & 1 ? 1u << face[0] : 0) | (used & 2 ? 1u << face[1] : 0) | (used & 4 ? 1u << face[2] : 0);
}

Nearest onTetrahedron(const std::array<Vector3, 4>& p) {
    const Vector3 ab = math::sub(p[1], p[0]), ac = math::sub(p[2], p[0]), ad = math::sub(p[3], p[0]);
    const Vector3 bd = math::sub(p[3], p[1]), bc = math::sub(p[2], p[1]);
    const Vector3 n[4] = {cross(ab, ac), cross(ac, ad), cross(ad, ab), cross(bd, bc)};
    const float origin[4] = {dot(p[0], n[0]), dot(p[0], n[1]), dot(p[0], n[2]), dot(p[1], n[3])};
    const float fourth[4] = {dot(ad, n[0]), dot(ab, n[1]), dot(ac, n[2]), -dot(ab, n[3])};
    int negative = 0;
    for (float side : fourth)
        negative += std::signbit(side);
    Nearest best{{}, 15};
    float least = kLargest;
    for (int f = 0; f < 4; ++f) {
        const bool outside = negative == 0 ? origin[f] >= -kEpsilon : negative == 4 ? origin[f] <= kEpsilon : true;
        if (!outside)
            continue;
        const int* at = kFaces[f];
        const Nearest on = onTriangle(p[at[0]], p[at[1]], p[at[2]]);
        const float d = squared(on.point);
        if (f == 0 || d < least) {
            least = d;
            best.point = on.point;
            best.used = ofFace(on.used, at);
        }
    }
    return best;
}

float towards(float half, float d) { return d >= 0 ? half : -half; }

Vector3 furthest(const Shape& shape, const Vector3& d, bool lowZ = false) {
    switch (shape.kind) {
    case Kind::Ball: return {};
    case Kind::Box:
        return {towards(shape.half.x, d.x), towards(shape.half.y, d.y), lowZ && d.z == 0 ? -shape.half.z : towards(shape.half.z, d.z)};
    case Kind::Cylinder: {
        const float across = std::sqrt(d.y * d.y + d.z * d.z), x = towards(shape.half.x, d.x);
        return across > 0 ? Vector3{x, shape.radius * d.y / across, shape.radius * d.z / across} : Vector3{x, shape.radius, 0};
    }
    default: break;
    }
    const Vector3* best = &shape.poly.vertices.front();
    float most = dot(*best, d);
    for (const Vector3& v : shape.poly.vertices)
        if (const float reach = dot(v, d); reach >= most) {
            most = reach;
            best = &v;
        }
    return *best;
}

// LeakD Env Logger
float roundness(const Shape& shape) { return shape.kind == Kind::Ball ? shape.radius : 0; }

struct Caster {
    Vector3 start, way;
    float gradient = 0;
    float gone = 0;
    Vector3 middle;

    std::array<Vector3, 4> moving, still;
    int count = 0;

    void move(float to) {
        gone = to;
        middle = math::add(start, math::scale(way, gone));
    }
    Vector3 between(const Vector3& p, const Vector3& q) const {
        return math::sub(gradient != 0 ? math::scale(p, 1 + gradient * gone) : p, q);
    }
    Vector3 apart(const Vector3& p, const Vector3& q) const { return math::add(middle, between(p, q)); }
    bool holds(const Vector3& p, const Vector3& q) const {
        for (int i = 0; i < count; ++i)
            if (same(moving[i], p) && same(still[i], q))
                return true;
        return false;
    }
    void add(const Vector3& p, const Vector3& q) {
        moving[count] = p;
        still[count++] = q;
    }
    std::array<Vector3, 4> points() const {
        std::array<Vector3, 4> all;
        for (int i = 0; i < count; ++i)
            all[i] = apart(moving[i], still[i]);
        return all;
    }
    Nearest nearest() {
        const std::array<Vector3, 4> all = points();
        const Nearest found = count == 1 ? Nearest{all[0], 1}
            : count == 2                 ? onLine(all[0], all[1])
            : count == 3                 ? onTriangle(all[0], all[1], all[2])
                                         : onTetrahedron(all);
        keep(found.used);
        return found;
    }
    void keep(unsigned used) {
        int kept = 0;
        for (int i = 0; i < count; ++i)
            if (used >> i & 1) {
                moving[kept] = moving[i];
                still[kept++] = still[i];
            }
        count = kept;
    }
    unsigned against() const {
        const std::array<Vector3, 4> all = points();
        unsigned used = 0;
        float least = kSkin * kSkin;
        for (const auto& face : kFaces) {
            const Nearest on = onTriangle(all[face[0]], all[face[1]], all[face[2]]);
            if (const float d = squared(on.point); d <= least) {
                least = d;
                used = ofFace(on.used, face);
            }
        }
        return used;
    }
    bool flat(const Vector3& p, const Vector3& q) const {
        constexpr float kSquare = kFlat * kFlat;
        if (count == 0 || count > 3)
            return false;
        const Vector3 first = between(moving[0], still[0]), d = math::sub(between(p, q), first);
        if (count == 1)
            return squared(d) <= kSquare;
        const Vector3 a = math::sub(between(moving[1], still[1]), first);
        if (count == 2)
            return squared(cross(a, d)) <= kSquare * squared(a);
        const Vector3 normal = cross(a, math::sub(between(moving[2], still[2]), first));
        const float off = dot(normal, d);
        return off * off <= kSquare * squared(normal);
    }
    Vector3 contact() const {
        const std::array<Vector3, 4> all = points();
        if (count == 1)
            return still[0];
        if (count == 2) {
            const Vector3 ab = math::sub(all[1], all[0]);
            const float v = -dot(all[0], ab) / squared(ab), u = 1.0f - v;
            return math::add(math::scale(still[0], u), math::scale(still[1], v));
        }
        const Vector3 n = cross(math::sub(all[1], all[0]), math::sub(all[2], all[0]));
        const float area = squared(n), u = dot(n, cross(all[1], all[2])) / area, v = dot(n, cross(all[2], all[0])) / area;
        return math::add(math::add(math::scale(still[0], u), math::scale(still[1], v)), math::scale(still[2], 1.0f - u - v));
    }
};

// by LeakD
}

bool cast(const Shape& moving, const CFrame& from, const Vector3& direction, const Shape& still, const CFrame& at, const Growth& growth, Cast& out) {
    const float length = math::magnitude(direction);
    if (!(length > 0) || !std::isfinite(length))
        return false;
    const math::Mat toStill = math::transpose(at.r), turned = math::mul(toStill, from.r), back = math::transpose(turned);
    Caster caster;
    caster.start = caster.middle = math::apply(toStill, math::sub(from.position, at.position));
    const bool ball = moving.kind == Kind::Ball;
    const float whole = ball ? length : 1.0f;
    caster.way = math::apply(toStill, ball ? math::scale(direction, 1.0f / length) : direction);
    caster.gradient = growth.gradient / whole;
    if (!std::isfinite(caster.start.x + caster.start.y + caster.start.z))
        return false;
    const Vector3& way = caster.way;

    const float own = ball ? moving.radius + growth.margin : 0, fixed = (ball ? 0 : growth.margin) + roundness(still);
    const bool lowZ = turned != math::Mat{1, 0, 0, 0, 1, 0, 0, 0, 1};
    auto reach = [&](const Vector3& d) { return math::apply(turned, furthest(moving, math::apply(back, d), lowZ)); };

    Vector3 apart = caster.apart(reach(way), furthest(still, math::neg(way))), normal;
    bool moved = false;
    for (int step = 0; step < kMostSteps; ++step) {
        const float distance = std::sqrt(squared(apart));
        if (!(distance > 0))
            break;
        const Vector3 p = reach(math::neg(apart)), q = furthest(still, apart), w = caster.apart(p, q);
        const Vector3 n = {apart.x / distance, apart.y / distance, apart.z / distance};
        const float radius = own * (1 + caster.gradient * caster.gone) + fixed, gap = dot(n, w) - radius;
        const bool held = caster.holds(p, q), flat = caster.flat(p, q);
        if (gap * distance > kEpsilon) {
            float closing = dot(n, way);
            if (caster.gradient != 0)
                closing += caster.gradient * (dot(n, p) - own);
            if (closing >= 0)
                return false;
            const float before = caster.gone, gone = before - gap / closing;
            if (!(gone <= whole))
                return false;
            normal = apart;
            moved = true;
            if (gone != before) {
                caster.move(gone);
                if (caster.count == 0 || (!held && !flat && caster.count < 4))
                    caster.add(p, q);
                const Nearest nearest = caster.nearest();
                apart = nearest.point;
                if (nearest.used == 15)
                    break;
                continue;
            }
        }
        if (flat || held || caster.count == 4)
            break;
        caster.add(p, q);
        const Caster previous = caster;
        const Nearest nearest = caster.nearest();
        apart = nearest.point;
        if (nearest.used == 15) {
            caster = previous;
            if (const unsigned face = caster.against())
                caster.keep(face);
            else
                --caster.count;
            break;
        }
    }
    if (!(caster.gone > 0) || caster.count == 0 || !moved)
        return false;

// Discord: prostone_hel - leakd.fr
    normal = math::scale(normal, 1.0f / math::magnitude(normal));
    Vector3 point = caster.contact();
    if (const float round = roundness(still); round > 0)
        point = math::add(point, math::scale(normal, round));
    out.distance = ball ? caster.gone : caster.gone * length;
    out.normal = quickUnit(math::apply(at.r, normal));
    out.normal = {out.normal.x + 0.0f, out.normal.y + 0.0f, out.normal.z + 0.0f};
    out.point = math::add(at.position, math::apply(at.r, point));
    return true;
}

}
