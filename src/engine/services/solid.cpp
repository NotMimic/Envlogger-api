// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/solid.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <unordered_map>

namespace rbx::services::solid {
namespace {

constexpr double kEpsilon = 1e-5;

struct Plane {
    Vec normal;
    double offset = 0;
};

double length(const Vec& v) { return std::sqrt(dot(v, v)); }

Vec areaVector(const std::vector<Vec>& p) {
    Vec sum;
    for (size_t i = 0; i < p.size(); ++i)
        sum = sum + cross(p[i] - p[0], p[(i + 1) % p.size()] - p[0]);
    return sum * 0.5;
}

bool planeOf(const Face& face, Plane& out) {
    const Vec normal = areaVector(face.points);
    const double size = length(normal);
    if (!(size > kEpsilon * kEpsilon))
        return false;
    out.normal = normal * (1 / size);
    out.offset = dot(out.normal, face.points[0]);
    return true;
}

void check(const Limits& limits, size_t faces) {
    if (faces > limits.faces || (limits.expired && limits.expired()))
        throw TooComplex{};
}

struct Bounds {
    Vec low{HUGE_VAL, HUGE_VAL, HUGE_VAL}, high{-HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
    void add(const Vec& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    bool apart(const Bounds& o) const {
        return low.x > o.high.x + kEpsilon || o.low.x > high.x + kEpsilon || low.y > o.high.y + kEpsilon ||
               o.low.y > high.y + kEpsilon || low.z > o.high.z + kEpsilon || o.low.z > high.z + kEpsilon;
    }
};

// made by Prostone - leakd.fr
Bounds boundsOf(const Solid& solid) {
    Bounds out;
    for (const Face& face : solid)
        for (const Vec& p : face.points)
            out.add(p);
    return out;
}

enum Side { kOn = 0, kFront = 1, kBack = 2, kAcross = 3 };

int sideOf(const Plane& plane, const std::vector<Vec>& points, std::vector<int>& sides) {
    int all = 0;
    sides.clear();
    for (const Vec& p : points) {
        const double d = dot(plane.normal, p) - plane.offset;
        sides.push_back(d > kEpsilon ? kFront : d < -kEpsilon ? kBack : kOn);
        all |= sides.back();
    }
    return all;
}

void cut(const Plane& plane, const Face& face, const std::vector<int>& sides, Face& front, Face& back) {
    front.id = back.id = face.id;
    for (size_t i = 0; i < face.points.size(); ++i) {
        const size_t next = (i + 1) % face.points.size();
        if (sides[i] != kBack)
            front.points.push_back(face.points[i]);
        if (sides[i] != kFront)
            back.points.push_back(face.points[i]);
        if ((sides[i] | sides[next]) == kAcross) {
            const Vec along = face.points[next] - face.points[i];
            const double t = (plane.offset - dot(plane.normal, face.points[i])) / dot(plane.normal, along);
            const Vec on = face.points[i] + along * t;
            front.points.push_back(on);
            back.points.push_back(on);
        }
    }
}

class Tree {
public:
    Tree(const Solid& solid, const Limits& limits) : limits_(limits) {
        if (solid.empty())
            return;
        std::vector<std::pair<int, Solid>> work;
        nodes_.emplace_back();
        work.emplace_back(0, solid);
        size_t held = 0;
        std::vector<int> sides;
        while (!work.empty()) {
            auto [at, faces] = std::move(work.back());
            work.pop_back();
            check(limits, held / 16);
            Plane plane;
            size_t first = 0;
            while (first < faces.size() && !planeOf(faces[first], plane))
                ++first;
            if (first == faces.size())
                continue;
            nodes_[at].plane = plane;
            Solid front, back;
            for (Face& face : faces) {
                const int side = sideOf(plane, face.points, sides);
                if (side == kOn)
                    continue;
                if (side == kAcross) {
                    Face a, b;
                    cut(plane, face, sides, a, b);
                    front.push_back(std::move(a));
                    back.push_back(std::move(b));
                } else {
                    (side == kFront ? front : back).push_back(std::move(face));
                }
            }
            held += front.size() + back.size();
            for (auto [child, list] : {std::pair{&Node::front, &front}, std::pair{&Node::back, &back}})
                if (!list->empty()) {
                    nodes_[at].*child = int(nodes_.size());
                    work.emplace_back(int(nodes_.size()), std::move(*list));
                    nodes_.emplace_back();
                }
        }
    }

// LeakD Env Logger
    void clip(const Face& face, bool inside, bool same, bool opposite, Solid& out) const {
        if (nodes_.empty()) {
            if (!inside)
                out.push_back(face);
            return;
        }
        Plane own;
        if (!planeOf(face, own))
            return;
        std::vector<std::pair<int, Face>> work{{0, face}};
        const size_t before = out.size();
        bool whole = true;
        std::vector<int> sides;
        auto go = [&](int child, Face piece, bool isInside) {
            if (piece.points.size() < 3)
                return;
            if (child >= 0)
                work.emplace_back(child, std::move(piece));
            else if (isInside == inside)
                out.push_back(std::move(piece));
            else
                whole = false;
        };
        while (!work.empty()) {
            auto [at, piece] = std::move(work.back());
            work.pop_back();
            const Node& node = nodes_[at];
            int side = sideOf(node.plane, piece.points, sides);
            if (side == kAcross) {
                Face front, back;
                cut(node.plane, piece, sides, front, back);
                go(node.front, std::move(front), false);
                go(node.back, std::move(back), true);
                continue;
            }
            const bool behindIt = side == kOn ? (dot(node.plane.normal, own.normal) > 0 ? same : opposite) : side == kBack;
            go(behindIt ? node.back : node.front, std::move(piece), behindIt);
        }
        if (whole && out.size() > before + 1) {
            out.resize(before);
            out.push_back(face);
        }
        check(limits_, out.size());
    }

// by LeakD
private:
    struct Node {
        Plane plane;
        int front = -1, back = -1;
    };
    std::vector<Node> nodes_;
    const Limits& limits_;
};

uint32_t nextId(const Solid& solid) {
    uint32_t out = 0;
    for (const Face& face : solid)
        out = std::max(out, face.id + 1);
    return out;
}

}

constexpr int kSteps = 6;

Solid ball(double radius) {
    Solid out;
    for (int axis = 0; axis < 3; ++axis)
        for (int sign : {-1, 1})
            for (int i = 0; i < kSteps; ++i)
                for (int j = 0; j < kSteps; ++j) {
                    auto point = [&](int a, int b) {
                        const double u = (2.0 * a / kSteps - 1) * sign, v = 2.0 * b / kSteps - 1;
                        const Vec p = axis == 0 ? Vec{double(sign), u, v} : axis == 1 ? Vec{v, double(sign), u} : Vec{u, v, double(sign)};
                        return p * (radius / length(p));
                    };
                    const Vec a = point(i, j), b = point(i + 1, j), c = point(i + 1, j + 1), d = point(i, j + 1);
                    const bool rising = (i < kSteps / 2) == (j < kSteps / 2);
                    for (std::vector<Vec> t : rising ? std::array<std::vector<Vec>, 2>{{{a, b, c}, {a, c, d}}}
                                                     : std::array<std::vector<Vec>, 2>{{{a, b, d}, {b, c, d}}})
                        out.push_back({std::move(t), uint32_t(out.size())});
                }
    return out;
}

using Ring = std::vector<std::pair<double, double>>;

Solid prism(double height, const Ring& ring) {
    const double h = height / 2;
    Face top, bottom;
    Solid out;
    for (size_t i = 0; i < ring.size(); ++i) {
        const auto [y, z] = ring[i];
        const auto [ny, nz] = ring[(i + 1) % ring.size()];
        top.points.push_back({h, y, z});
        bottom.points.insert(bottom.points.begin(), {-h, y, z});
        out.push_back({{{h, y, z}, {-h, y, z}, {-h, ny, nz}, {h, ny, nz}}, uint32_t(i)});
    }
    top.id = uint32_t(ring.size());
    bottom.id = top.id + 1;
    out.push_back(std::move(top));
    out.push_back(std::move(bottom));
    return out;
}

// Discord: prostone_hel - leakd.fr
Solid cylinder(double height, double radius) {
    Ring ring;
    const std::pair<double, double> corners[] = {{1, -1}, {1, 1}, {-1, 1}, {-1, -1}};
    for (int side = 0; side < 4; ++side)
        for (int i = 0; i < kSteps; ++i) {
            const auto [ay, az] = corners[side];
            const auto [by, bz] = corners[(side + 1) % 4];
            const double y = ay + (by - ay) * i / kSteps, z = az + (bz - az) * i / kSteps, scale = radius / std::hypot(y, z);
            ring.emplace_back(y * scale, z * scale);
        }
    return prism(height, ring);
}

Solid evenCylinder(double height, double radius) {
    constexpr int kSides = 24;
    Ring ring;
    for (int i = 0; i < kSides; ++i) {
        const double angle = i * (2 * 3.14159265358979323846 / kSides);
        ring.emplace_back(radius * std::cos(angle), radius * std::sin(angle));
    }
    return prism(height, ring);
}

namespace {

struct Flat {
    Plane plane;
    double area = 0;
};

std::vector<Flat> flatsOf(const Solid& solid) {
    constexpr size_t kMost = 200;
    std::vector<Flat> flats;
    for (const Face& face : solid) {
        Plane plane;
        if (!planeOf(face, plane))
            continue;
        const auto same = std::find_if(flats.begin(), flats.end(), [&](const Flat& f) {
            return dot(f.plane.normal, plane.normal) > 1 - 1e-9 && std::fabs(f.plane.offset - plane.offset) < kEpsilon;
        });
        const double area = length(areaVector(face.points));
        if (same != flats.end())
            same->area += area;
        else if (flats.size() < kMost)
            flats.push_back({plane, area});
    }
    return flats;
}

// by LeakD - leakd.fr
double areaBeside(const Face& face, const std::vector<Flat>& flats) {
    Plane plane;
    if (planeOf(face, plane))
        for (const Flat& f : flats)
            if (dot(f.plane.normal, plane.normal) > 1 - 1e-9 && std::fabs(f.plane.offset - plane.offset) < kEpsilon)
                return f.area;
    return 0;
}

}

Solid combine(Operation operation, const Solid& a, const Solid& b, const Limits& limits) {
    const uint32_t offset = nextId(a);
    auto append = [&](Solid& out, const Solid& from) {
        for (Face face : from) {
            face.id += offset;
            out.push_back(std::move(face));
        }
        check(limits, out.size());
    };
    if (a.empty() || b.empty() || boundsOf(a).apart(boundsOf(b))) {
        Solid out = operation == Operation::Intersect ? Solid{} : a;
        if (operation == Operation::Union)
            append(out, b);
        return out;
    }
    const Tree inA(a, limits), inB(b, limits);
    const std::vector<Flat> flatA = operation == Operation::Union ? flatsOf(a) : std::vector<Flat>{},
                            flatB = operation == Operation::Union ? flatsOf(b) : std::vector<Flat>{};
    Solid out, second;
    for (const Face& face : a)
        inB.clip(face, operation == Operation::Intersect, operation != Operation::Union || areaBeside(face, flatB) >= areaBeside(face, flatA) - kEpsilon,
            operation == Operation::Union, out);
    for (const Face& face : b)
        inA.clip(face, operation != Operation::Union, operation == Operation::Union && areaBeside(face, flatA) > areaBeside(face, flatB) + kEpsilon,
            operation == Operation::Union, second);
    if (operation == Operation::Subtract)
        for (Face& face : second)
            std::reverse(face.points.begin(), face.points.end());
    append(out, second);
    return out;
}

Solid behind(const Solid& a, const Vec& normal, double offset, const Limits& limits) {
    bool front = false, back = false;
    Bounds bounds;
    for (const Face& face : a)
        for (const Vec& p : face.points) {
            const double d = dot(normal, p) - offset;
            front |= d > kEpsilon;
            back |= d < -kEpsilon;
            bounds.add(p);
        }
    if (!front)
        return a;
    if (!back)
        return {};
    const Vec middle = (bounds.low + bounds.high) * 0.5;
    const double size = length(bounds.high - bounds.low) * 2 + 1;
    const Vec up = std::fabs(normal.y) < 0.9 ? Vec{0, 1, 0} : Vec{1, 0, 0};
    Vec u = cross(up, normal);
    u = u * (1 / length(u));
    const Vec v = cross(normal, u), on = middle + normal * (offset - dot(normal, middle));
    auto corner = [&](int x, int y, int z) { return on + u * (x * size) + v * (y * size) + normal * (z * size); };
    const Solid box{{{corner(-1, -1, 0), corner(1, -1, 0), corner(1, 1, 0), corner(-1, 1, 0)}, 0},
        {{corner(-1, 1, -2), corner(1, 1, -2), corner(1, -1, -2), corner(-1, -1, -2)}, 1},
        {{corner(-1, -1, -2), corner(1, -1, -2), corner(1, -1, 0), corner(-1, -1, 0)}, 2},
        {{corner(1, -1, -2), corner(1, 1, -2), corner(1, 1, 0), corner(1, -1, 0)}, 3},
        {{corner(1, 1, -2), corner(-1, 1, -2), corner(-1, 1, 0), corner(1, 1, 0)}, 4},
        {{corner(-1, 1, -2), corner(-1, -1, -2), corner(-1, -1, 0), corner(-1, 1, 0)}, 5}};
    return combine(Operation::Intersect, a, box, limits);
}

// leakd.fr
Solid hull(const std::vector<Vec>& points, const Limits& limits) {
    if (points.size() < 4)
        return {};
    std::array<size_t, 4> base{};
    auto furthest = [&](auto measure) {
        size_t best = 0;
        double most = -1;
        for (size_t i = 0; i < points.size(); ++i)
            if (double d = measure(points[i]); d > most)
                most = d, best = i;
        return most > kEpsilon ? best : points.size();
    };
    base[1] = furthest([&](const Vec& p) { return length(p - points[base[0]]); });
    if (base[1] == points.size())
        return {};
    const Vec edge = points[base[1]] - points[base[0]];
    base[2] = furthest([&](const Vec& p) { return length(cross(edge, p - points[base[0]])) / length(edge); });
    if (base[2] == points.size())
        return {};
    Vec normal = cross(edge, points[base[2]] - points[base[0]]);
    normal = normal * (1 / length(normal));
    base[3] = furthest([&](const Vec& p) { return std::fabs(dot(normal, p - points[base[0]])); });
    if (base[3] == points.size())
        return {};
    struct Triangle {
        std::array<size_t, 3> at;
        Plane plane;
    };
    std::vector<Triangle> faces;
    auto add = [&](size_t a, size_t b, size_t c) {
        Triangle t{{a, b, c}, {}};
        t.plane.normal = cross(points[b] - points[a], points[c] - points[a]);
        if (const double size = length(t.plane.normal); size > 0)
            t.plane.normal = t.plane.normal * (1 / size);
        t.plane.offset = dot(t.plane.normal, points[a]);
        faces.push_back(t);
    };
    if (dot(normal, points[base[3]] - points[base[0]]) > 0)
        std::swap(base[1], base[2]);
    add(base[0], base[1], base[2]);
    add(base[0], base[3], base[1]);
    add(base[1], base[3], base[2]);
    add(base[2], base[3], base[0]);
    for (size_t i = 0; i < points.size(); ++i) {
        check(limits, faces.size());
        std::set<std::pair<size_t, size_t>> edges;
        std::vector<Triangle> kept;
        for (const Triangle& t : faces) {
            if (dot(t.plane.normal, points[i]) - t.plane.offset <= kEpsilon) {
                kept.push_back(t);
                continue;
            }
            for (int e = 0; e < 3; ++e)
                if (!edges.erase({t.at[(e + 1) % 3], t.at[e]}))
                    edges.insert({t.at[e], t.at[(e + 1) % 3]});
        }
        if (edges.empty())
            continue;
        faces = std::move(kept);
        for (const auto& [a, b] : edges)
            add(a, b, i);
    }
    Solid out;
    for (const Triangle& t : faces)
        out.push_back({{points[t.at[0]], points[t.at[1]], points[t.at[2]]}, uint32_t(out.size())});
    return out;
}

// by Prostone
Vec middleOf(const Solid& solid) {
    Vec sum;
    double count = 0;
    for (const Face& face : solid)
        for (const Vec& p : face.points)
            sum = sum + p, ++count;
    return count > 0 ? sum * (1 / count) : sum;
}

void split(const Solid& convex, const Vec& normal, double offset, Solid& front, Solid& back) {
    constexpr double kThin = 1e-4;
    front.clear();
    back.clear();
    double most = -HUGE_VAL, least = HUGE_VAL;
    for (const Face& face : convex)
        for (const Vec& p : face.points) {
            const double d = dot(normal, p) - offset;
            most = std::max(most, d);
            least = std::min(least, d);
        }
    if (most <= kThin || least >= -kThin) {
        (most <= kThin ? back : front) = convex;
        return;
    }
    const Plane plane{normal, offset};
    std::vector<int> sides;
    std::vector<Vec> rim;
    for (const Face& face : convex) {
        const int side = sideOf(plane, face.points, sides);
        if (side == kOn)
            continue;
        Face a, b;
        cut(plane, face, sides, a, b);
        for (const Face* part : {&a, &b})
            if (part->points.size() >= 3 && (side == kAcross || (side == kFront) == (part == &a)))
                (part == &a ? front : back).push_back(*part);
        for (const Vec& p : a.points)
            if (std::fabs(dot(normal, p) - offset) <= kEpsilon &&
                std::none_of(rim.begin(), rim.end(), [&](const Vec& q) { return length(p - q) < kEpsilon; }))
                rim.push_back(p);
    }
    if (rim.size() < 3)
        return;
    Vec middle;
    for (const Vec& p : rim)
        middle = middle + p * (1 / double(rim.size()));
    const Vec u = rim[0] - middle, v = cross(normal, u);
    std::vector<std::pair<double, Vec>> turned;
    for (const Vec& p : rim)
        turned.emplace_back(std::atan2(dot(p - middle, v) / length(v), dot(p - middle, u) / length(u)), p);
    std::sort(turned.begin(), turned.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
    Face lid;
    lid.id = nextId(convex);
    for (const auto& [angle, p] : turned)
        lid.points.push_back(p);
    back.push_back(lid);
    std::reverse(lid.points.begin(), lid.points.end());
    front.push_back(std::move(lid));
}

// made by Prostone - leakd.fr
Solid evenBall(double radius) {
    static const Solid unit = [] {
        constexpr double kDegree = 3.14159265358979323846 / 180;
        const double away = std::cos(7.5 * kDegree) * std::cos(7.5 * kDegree);
        const auto corner = [](int x, int y, int z) { return Vec{x * 2.0, y * 2.0, z * 2.0}; };
        Solid ball{{{corner(1, -1, -1), corner(1, 1, -1), corner(1, 1, 1), corner(1, -1, 1)}, 0}, {{corner(-1, -1, 1), corner(-1, 1, 1), corner(-1, 1, -1), corner(-1, -1, -1)}, 1},
            {{corner(-1, 1, -1), corner(-1, 1, 1), corner(1, 1, 1), corner(1, 1, -1)}, 2}, {{corner(-1, -1, 1), corner(-1, -1, -1), corner(1, -1, -1), corner(1, -1, 1)}, 3},
            {{corner(-1, -1, 1), corner(1, -1, 1), corner(1, 1, 1), corner(-1, 1, 1)}, 4}, {{corner(-1, 1, -1), corner(1, 1, -1), corner(1, -1, -1), corner(-1, -1, -1)}, 5}};
        for (int axis = 0; axis < 3; ++axis)
            for (int sign : {-1, 1})
                for (int i = 0; i < kSteps; ++i)
                    for (int j = 0; j < kSteps; ++j) {
                        const double a = (i * 15 - 37.5) * kDegree, b = (j * 15 - 37.5) * kDegree;
                        const double out = sign * std::cos(a) * std::cos(b), up = std::sin(a), side = std::cos(a) * std::sin(b);
                        Solid front, back;
                        split(ball, axis == 0 ? Vec{out, up, side} : axis == 1 ? Vec{up, out, side} : Vec{side, up, out}, away, front, back);
                        ball = std::move(back);
                    }
        return ball;
    }();
    Solid out = unit;
    for (Face& face : out)
        for (Vec& p : face.points)
            p = p * radius;
    return out;
}

static std::vector<Plane> planesOf(const Solid& solid) {
    std::vector<Plane> planes;
    for (const Face& face : solid) {
        Plane plane;
        if (planeOf(face, plane) && std::none_of(planes.begin(), planes.end(), [&](const Plane& other) {
                return dot(other.normal, plane.normal) > 1 - 1e-9 && std::fabs(other.offset - plane.offset) < kEpsilon;
            }))
            planes.push_back(plane);
    }
    std::stable_sort(planes.begin(), planes.end(), [](const Plane& a, const Plane& b) { return a.normal.x < b.normal.x - kEpsilon; });
    return planes;
}

Pieces without(const Pieces& pieces, const Solid& convex, const Limits& limits) {
    const std::vector<Plane> planes = planesOf(convex);
    const Bounds taken = boundsOf(convex);
    Pieces out;
    for (const Solid& piece : pieces) {
        check(limits, 0);
        Pieces left;
        Solid rest = piece, front, back;
        if (boundsOf(piece).apart(taken))
            rest.clear();
        for (size_t i = 0; i < planes.size() && !rest.empty(); ++i) {
            split(rest, planes[i].normal, planes[i].offset, front, back);
            if (!front.empty())
                left.push_back(front);
            rest = back;
        }
        if (rest.empty())
            out.push_back(piece);
        else
            out.insert(out.end(), left.begin(), left.end());
    }
    return out.size() > kMostPieces ? pieces : out;
}

// LeakD Env Logger
Pieces common(const Pieces& a, const Pieces& b, const Limits& limits) {
    Pieces out;
    for (const Solid& other : b) {
        const std::vector<Plane> planes = planesOf(other);
        for (const Solid& piece : a) {
            check(limits, 0);
            Solid rest = piece, front, back;
            for (size_t i = 0; i < planes.size() && !rest.empty(); ++i) {
                split(rest, planes[i].normal, planes[i].offset, front, back);
                rest = back;
            }
            if (!rest.empty() && out.size() < kMostPieces)
                out.push_back(std::move(rest));
        }
    }
    return out;
}

bool closest(const Solid& convex, const Vec& point, Vec& out) {
    double least = HUGE_VAL;
    const auto offer = [&](const Vec& p) {
        if (const double d = length(p - point); d < least) {
            least = d;
            out = p;
        }
    };
    for (const Face& face : convex) {
        Plane plane;
        if (!planeOf(face, plane))
            continue;
        const double ahead = dot(plane.normal, point) - plane.offset;
        if (ahead <= 0)
            continue;
        const Vec on = point - plane.normal * ahead;
        bool within = true;
        for (size_t i = 0; i < face.points.size(); ++i) {
            const Vec &a = face.points[i], along = face.points[(i + 1) % face.points.size()] - a;
            if (dot(cross(along, plane.normal), on - a) <= 0)
                continue;
            within = false;
            const double size = dot(along, along);
            offer(a + along * (size > 0 ? std::clamp(dot(point - a, along) / size, 0.0, 1.0) : 0.0));
        }
        if (within)
            offer(on);
    }
    return least < HUGE_VAL;
}

// by LeakD
Pieces convexPieces(const Solid& solid, const Limits& limits) {
    constexpr size_t kMostFaces = 400, kMost = 32;
    if (solid.size() > kMostFaces)
        return {};
    Pieces work{solid}, out;
    while (!work.empty()) {
        check(limits, 0);
        const Solid part = std::move(work.back());
        work.pop_back();
        std::optional<Plane> cut;
        double most = 0;
        for (const Face& face : part) {
            Plane plane;
            const double area = length(areaVector(face.points));
            if (area <= most || !planeOf(face, plane))
                continue;
            const bool ahead = std::any_of(part.begin(), part.end(), [&](const Face& other) {
                return std::any_of(other.points.begin(), other.points.end(), [&](const Vec& p) { return dot(plane.normal, p) - plane.offset > 1e-4; });
            });
            if (ahead) {
                most = area;
                cut = plane;
            }
        }
        if (!cut) {
            std::vector<Vec> corners;
            for (const Face& face : part)
                corners.insert(corners.end(), face.points.begin(), face.points.end());
            if (Solid whole = hull(corners, limits); !whole.empty())
                out.push_back(std::move(whole));
            continue;
        }
        if (work.size() + out.size() >= kMost)
            return {};
        for (Solid& half : Pieces{behind(part, cut->normal * -1, -cut->offset, limits), behind(part, cut->normal, cut->offset, limits)})
            if (!half.empty())
                work.push_back(std::move(half));
    }
    return out;
}

bool inside(const Solid& solid, const Vec& point) {
    double seen = 0;
    for (const Face& face : solid)
        for (size_t i = 1; i + 1 < face.points.size(); ++i) {
            const Vec a = face.points[0] - point, b = face.points[i] - point, c = face.points[i + 1] - point;
            const double x = length(a), y = length(b), z = length(c);
            seen += 2 * std::atan2(dot(a, cross(b, c)), x * y * z + dot(a, b) * z + dot(b, c) * x + dot(c, a) * y);
        }
    return seen > 2 * 3.14159265358979323846;
}

// Discord: prostone_hel - leakd.fr
namespace {

class Welder {
public:
    std::vector<Vec> points;
    uint32_t add(const Vec& p) {
        const std::array<int64_t, 3> home{cell(p.x), cell(p.y), cell(p.z)};
        for (int x = -1; x <= 1; ++x)
            for (int y = -1; y <= 1; ++y)
                for (int z = -1; z <= 1; ++z)
                    if (auto it = cells_.find(key(home[0] + x, home[1] + y, home[2] + z)); it != cells_.end())
                        for (uint32_t other : it->second)
                            if (length(points[other] - p) < kWeld)
                                return other;
        points.push_back(p);
        cells_[key(home[0], home[1], home[2])].push_back(uint32_t(points.size() - 1));
        return uint32_t(points.size() - 1);
    }

private:
    static constexpr double kWeld = 1e-4;
    static int64_t cell(double v) { return int64_t(std::floor(v / (kWeld * 4))); }
    static uint64_t key(int64_t x, int64_t y, int64_t z) {
        return uint64_t(x) * 0x9e3779b97f4a7c15ull ^ uint64_t(y) * 0xc2b2ae3d27d4eb4full ^ uint64_t(z) * 0x165667b19e3779f9ull;
    }
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells_;
};

bool between(const Vec& p, const Vec& a, const Vec& b) {
    const Vec along = b - a;
    const double size = dot(along, along), t = dot(p - a, along);
    if (!(t > 0 && t < size))
        return false;
    const Vec off = p - (a + along * (t / size));
    return dot(off, off) < 1e-8;
}

struct Region {
    std::vector<uint32_t> outer;
    std::vector<std::vector<uint32_t>> holes;
    std::vector<size_t> pieces;
    Vec normal;
};

using Loop = std::vector<uint32_t>;

// by LeakD - leakd.fr
std::vector<Loop> outlines(const std::vector<Vec>& points, const std::vector<Loop>& pieces, const Limits& limits) {
    std::set<uint32_t> used;
    for (const Loop& piece : pieces)
        used.insert(piece.begin(), piece.end());
    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (const Loop& piece : pieces) {
        check(limits, 0);
        for (size_t i = 0; i < piece.size(); ++i) {
            const uint32_t a = piece[i], b = piece[(i + 1) % piece.size()];
            if (a == b)
                continue;
            std::vector<uint32_t> on{a};
            if (pieces.size() > 1)
                for (uint32_t p : used)
                    if (p != a && p != b && between(points[p], points[a], points[b]))
                        on.push_back(p);
            std::sort(on.begin(), on.end(), [&](uint32_t x, uint32_t y) { return length(points[x] - points[a]) < length(points[y] - points[a]); });
            on.push_back(b);
            for (size_t k = 0; k + 1 < on.size(); ++k)
                if (!edges.erase({on[k + 1], on[k]}))
                    edges.insert({on[k], on[k + 1]});
        }
    }
    std::vector<Loop> out;
    while (!edges.empty()) {
        Loop loop;
        uint32_t at = edges.begin()->first;
        const uint32_t start = at;
        do {
            auto next = edges.lower_bound({at, 0});
            if (next == edges.end() || next->first != at)
                break;
            loop.push_back(at);
            at = next->second;
            edges.erase(next);
        } while (at != start);
        Loop corners;
        for (size_t i = 0; i < loop.size(); ++i)
            if (!between(points[loop[i]], points[loop[(i + loop.size() - 1) % loop.size()]], points[loop[(i + 1) % loop.size()]]))
                corners.push_back(loop[i]);
        if (corners.size() >= 3)
            out.push_back(std::move(corners));
    }
    return out;
}

// leakd.fr
Vec loopArea(const std::vector<Vec>& points, const Loop& loop) {
    std::vector<Vec> p;
    for (uint32_t i : loop)
        p.push_back(points[i]);
    return areaVector(p);
}

bool encloses(const std::vector<Vec>& points, const Loop& loop, const Vec& normal, const Vec& p) {
    const double ax = std::fabs(normal.x), ay = std::fabs(normal.y), az = std::fabs(normal.z);
    auto flat = [&](const Vec& v) { return ax >= ay && ax >= az ? std::pair{v.y, v.z} : ay >= az ? std::pair{v.z, v.x} : std::pair{v.x, v.y}; };
    const auto [px, py] = flat(p);
    bool in = false;
    for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const auto [ix, iy] = flat(points[loop[i]]);
        const auto [jx, jy] = flat(points[loop[j]]);
        if ((iy > py) != (jy > py) && px < (jx - ix) * (py - iy) / (jy - iy) + ix)
            in = !in;
    }
    return in;
}

Vec middleOf(const Face& face) {
    Vec sum;
    for (const Vec& p : face.points)
        sum = sum + p;
    return sum * (1.0 / double(face.points.size()));
}

std::vector<Region> regionsOf(const Solid& solid, Welder& weld, const Limits& limits) {
    std::vector<Loop> loops(solid.size());
    std::map<uint32_t, std::vector<size_t>> groups;
    std::vector<uint32_t> order;
    for (size_t i = 0; i < solid.size(); ++i) {
        for (const Vec& p : solid[i].points) {
            const uint32_t at = weld.add(p);
            if (loops[i].empty() || (loops[i].back() != at && loops[i].front() != at))
                loops[i].push_back(at);
        }
        if (loops[i].size() < 3)
            continue;
        std::vector<size_t>& group = groups[solid[i].id];
        if (group.empty())
            order.push_back(solid[i].id);
        group.push_back(i);
    }
    std::vector<Region> out;
    for (uint32_t id : order) {
        const std::vector<size_t>& group = groups[id];
        std::vector<Loop> pieces;
        for (size_t i : group)
            pieces.push_back(loops[i]);
        const Vec normal = areaVector(solid[group[0]].points);
        const size_t first = out.size();
        std::vector<Loop> holes;
        for (Loop& loop : outlines(weld.points, pieces, limits)) {
            if (dot(loopArea(weld.points, loop), normal) > 0)
                out.push_back({std::move(loop), {}, {}, normal});
            else
                holes.push_back(std::move(loop));
        }
        if (out.size() == first)
            continue;
        auto owner = [&](const Vec& p) -> Region& {
            for (size_t r = first; r + 1 < out.size(); ++r)
                if (encloses(weld.points, out[r].outer, normal, p))
                    return out[r];
            return out.back();
        };
        for (Loop& hole : holes)
            owner(weld.points[hole[0]]).holes.push_back(std::move(hole));
        for (size_t i : group)
            owner(middleOf(solid[i])).pieces.push_back(i);
    }
    return out;
}

// by Prostone
void measure(Body& body) {
    Bounds bounds;
    Vec moment;
    for (const Face& face : body.solid) {
        for (const Vec& p : face.points)
            bounds.add(p);
        for (size_t i = 1; i + 1 < face.points.size(); ++i) {
            const Vec &a = face.points[0], &b = face.points[i], &c = face.points[i + 1];
            const double v = dot(a, cross(b, c)) / 6;
            body.volume += v;
            moment = moment + (a + b + c) * (v / 4);
        }
    }
    body.low = bounds.low;
    body.high = bounds.high;
    body.centroid = std::fabs(body.volume) > 1e-12 ? moment * (1 / body.volume) : (bounds.low + bounds.high) * 0.5;
    for (double* v : {&body.centroid.x, &body.centroid.y, &body.centroid.z})
        if (std::fabs(*v) < 1e-12)
            *v = 0;
}

}

std::vector<Body> bodies(const Solid& solid, bool apart, const Limits& limits) {
    Welder weld;
    std::vector<Region> regions = regionsOf(solid, weld, limits);
    if (regions.empty())
        return {};
    std::set<uint32_t> found;
    for (const Region& region : regions) {
        found.insert(region.outer.begin(), region.outer.end());
        for (const Loop& hole : region.holes)
            found.insert(hole.begin(), hole.end());
    }
    std::vector<uint32_t> corners(found.begin(), found.end());
    const std::vector<Vec>& at = weld.points;
    std::sort(corners.begin(), corners.end(), [&](uint32_t a, uint32_t b) { return at[a].x < at[b].x; });

    std::vector<size_t> parent(regions.size());
    std::iota(parent.begin(), parent.end(), size_t(0));
    auto find = [&](size_t r) {
        while (parent[r] != r)
            r = parent[r] = parent[parent[r]];
        return r;
    };
    struct Side {
        size_t region;
        bool forward;
    };
    std::map<std::pair<uint32_t, uint32_t>, std::vector<Side>> edges;
    std::vector<int> triangles(regions.size());
    for (size_t r = 0; r < regions.size(); ++r) {
        check(limits, 0);
        auto walk = [&](const Loop& loop) {
            int count = 0;
            for (size_t i = 0; i < loop.size(); ++i) {
                const uint32_t a = loop[i], b = loop[(i + 1) % loop.size()];
                std::vector<uint32_t> on{a};
                const double low = std::min(at[a].x, at[b].x) - 1e-4, high = std::max(at[a].x, at[b].x) + 1e-4;
                for (auto it = std::lower_bound(corners.begin(), corners.end(), low, [&](uint32_t c, double x) { return at[c].x < x; });
                     it != corners.end() && at[*it].x <= high; ++it)
                    if (*it != a && *it != b && between(at[*it], at[a], at[b]))
                        on.push_back(*it);
                std::sort(on.begin(), on.end(), [&](uint32_t x, uint32_t y) { return length(at[x] - at[a]) < length(at[y] - at[a]); });
                count += int(on.size());
                on.push_back(b);
                for (size_t k = 0; k + 1 < on.size(); ++k)
                    edges[std::minmax(on[k], on[k + 1])].push_back({r, on[k] < on[k + 1]});
            }
            return count;
        };
        triangles[r] = walk(regions[r].outer) - 2;
        for (const Loop& hole : regions[r].holes)
            triangles[r] += walk(hole) + 2;
    }
    for (auto& [edge, sides] : edges) {
        if (sides.size() > 2) {
            const Vec along = at[edge.second] - at[edge.first];
            const Vec axis = along * (1 / length(along));
            const Vec first = cross(regions[sides[0].region].normal, axis);
            const Vec u = first * (1 / std::max(length(first), 1e-12)), v = cross(axis, u);
            auto angle = [&](const Side& side) {
                const Vec into = cross(regions[side.region].normal, axis) * (side.forward ? 1.0 : -1.0);
                return std::atan2(dot(into, v), dot(into, u));
            };
            std::vector<std::pair<double, Side>> around;
            for (const Side& side : sides)
                around.emplace_back(angle(side), side);
            std::stable_sort(around.begin(), around.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < around.size(); ++i)
                if (const Side& below = around[(i + around.size() - 1) % around.size()].second; around[i].second.forward && !below.forward)
                    parent[find(around[i].second.region)] = find(below.region);
            continue;
        }
        for (size_t i = 1; i < sides.size(); ++i)
            parent[find(sides[i].region)] = find(sides[0].region);
    }
    std::vector<Body> out;
    std::map<size_t, size_t> bodyOf;
    for (size_t r = 0; r < regions.size(); ++r) {
        const auto [it, fresh] = bodyOf.emplace(apart ? find(r) : 0, out.size());
        if (fresh)
            out.emplace_back();
        Body& body = out[it->second];
        body.triangles += triangles[r];
        for (size_t piece : regions[r].pieces)
            body.solid.push_back(solid[piece]);
    }
    for (Body& body : out)
        measure(body);
    for (size_t i = 0; i < out.size();) {
        Body& cavity = out[i];
        size_t around = out.size();
        for (size_t k = 0; k < out.size() && cavity.volume < 0; ++k)
            if (out[k].volume > 0 && out[k].low.x <= cavity.low.x && out[k].low.y <= cavity.low.y && out[k].low.z <= cavity.low.z &&
                out[k].high.x >= cavity.high.x && out[k].high.y >= cavity.high.y && out[k].high.z >= cavity.high.z)
                around = k;
        if (around == out.size()) {
            ++i;
            continue;
        }
        Body joined;
        joined.triangles = out[around].triangles + cavity.triangles;
        joined.solid = std::move(out[around].solid);
        joined.solid.insert(joined.solid.end(), cavity.solid.begin(), cavity.solid.end());
        measure(joined);
        out[around] = std::move(joined);
        out.erase(out.begin() + std::ptrdiff_t(i));
    }
    std::erase_if(out, [](const Body& body) { return !(body.volume > 1e-9); });
    std::stable_sort(out.begin(), out.end(), [](const Body& a, const Body& b) {
        for (auto side : {&Vec::x, &Vec::y, &Vec::z})
            if (std::fabs(a.low.*side - b.low.*side) > kEpsilon)
                return a.low.*side < b.low.*side;
        return false;
    });
    return out;
}

// made by Prostone - leakd.fr
}
