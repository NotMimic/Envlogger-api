// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/navmesh.h"
#include "engine/services/physics_api.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace rbx::services::nav {
namespace {

namespace math = dt::math;

constexpr int kStepX[4] = {-1, 0, 1, 0}, kStepZ[4] = {0, 1, 0, -1};
constexpr double kDetail = 0.4;
constexpr size_t kCorners = 6;
constexpr float kSlack = 1e-3f;
constexpr float kInto = 0.125f;

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int tileOf(double v) { return int(std::floor(v / kTile)); }

struct Corner {
    int x, z, y;
    int beyond;
    bool otherArea;
};

int64_t turn(const Corner& a, const Corner& b, const Corner& c) {
    return int64_t(b.x - a.x) * (c.z - a.z) - int64_t(c.x - a.x) * (b.z - a.z);
}
bool same(const Corner& a, const Corner& b) { return a.x == b.x && a.z == b.z; }
bool left(const Corner& a, const Corner& b, const Corner& c) { return turn(a, b, c) < 0; }
bool leftOrOn(const Corner& a, const Corner& b, const Corner& c) { return turn(a, b, c) <= 0; }

bool between(const Corner& a, const Corner& b, const Corner& c) {
    if (turn(a, b, c) != 0)
        return false;
    if (a.x != b.x)
        return (a.x <= c.x && c.x <= b.x) || (a.x >= c.x && c.x >= b.x);
    return (a.z <= c.z && c.z <= b.z) || (a.z >= c.z && c.z >= b.z);
}

bool crosses(const Corner& a, const Corner& b, const Corner& c, const Corner& d) {
    const bool proper = turn(a, b, c) && turn(a, b, d) && turn(c, d, a) && turn(c, d, b) &&
        left(a, b, c) != left(a, b, d) && left(c, d, a) != left(c, d, b);
    return proper || between(a, b, c) || between(a, b, d) || between(c, d, a) || between(c, d, b);
}

// by LeakD
bool insideCorner(const Corner& before, const Corner& at, const Corner& after, const Corner& to) {
    if (leftOrOn(before, at, after))
        return left(at, to, before) && left(to, at, after);
    return !(leftOrOn(at, to, after) && leftOrOn(to, at, before));
}

using Outline = std::vector<Corner>;

double distanceToSide(const Corner& p, const Corner& a, const Corner& b) {
    const double dx = b.x - a.x, dz = b.z - a.z, d = dx * dx + dz * dz;
    const double t = d > 0 ? std::clamp(((p.x - a.x) * dx + (p.z - a.z) * dz) / d, 0.0, 1.0) : 0.0;
    const double ox = a.x + t * dx - p.x, oz = a.z + t * dz - p.z;
    return ox * ox + oz * oz;
}

Outline simplified(const Outline& raw) {
    const size_t n = raw.size();
    std::vector<size_t> kept;
    if (std::any_of(raw.begin(), raw.end(), [](const Corner& c) { return c.beyond != 0; }))
        for (size_t i = 0; i < n; ++i) {
            const Corner& next = raw[(i + 1) % n];
            if (raw[i].beyond != next.beyond || raw[i].otherArea != next.otherArea)
                kept.push_back(i);
        }
    if (kept.empty()) {
        size_t least = 0, most = 0;
        for (size_t i = 0; i < n; ++i) {
            if (raw[i].x < raw[least].x || (raw[i].x == raw[least].x && raw[i].z < raw[least].z))
                least = i;
            if (raw[i].x > raw[most].x || (raw[i].x == raw[most].x && raw[i].z > raw[most].z))
                most = i;
        }
        kept = {least, most};
    }
    for (size_t i = 0; i < kept.size();) {
        const size_t a = kept[i], b = kept[(i + 1) % kept.size()];
        const bool forward = raw[b].x > raw[a].x || (raw[b].x == raw[a].x && raw[b].z > raw[a].z);
        const size_t step = forward ? 1 : n - 1, from = forward ? a : b, to = forward ? b : a;
        size_t at = (from + step) % n, furthest = n;
        double most = 0;
        const Corner& side = raw[forward ? (a + 1) % n : (b + n - 1) % n];
        if (side.beyond == 0 || side.otherArea)
            for (; at != to; at = (at + step) % n)
                if (const double d = distanceToSide(raw[at], raw[from], raw[to]); d > most) {
                    most = d;
                    furthest = at;
                }
        if (furthest < n && most > kDetail * kDetail)
            kept.insert(kept.begin() + ptrdiff_t(i) + 1, furthest);
        else
            ++i;
    }
    Outline out;
    for (size_t i : kept)
        out.push_back(raw[i]);
    for (size_t i = 0; i < out.size() && out.size() > 1;)
        if (same(out[i], out[(i + 1) % out.size()]))
            out.erase(out.begin() + ptrdiff_t(i));
        else
            ++i;
    return out;
}

// Discord: prostone_hel - leakd.fr
int64_t spanned(const Outline& o) {
    int64_t sum = 0;
    for (size_t i = 0; i < o.size(); ++i) {
        const Corner &a = o[i], &b = o[(i + 1) % o.size()];
        sum += int64_t(a.x) * b.z - int64_t(b.x) * a.z;
    }
    return sum;
}

bool hits(const Corner& a, const Corner& b, size_t skipped, const Outline& o) {
    for (size_t i = 0; i < o.size(); ++i) {
        const size_t j = (i + 1) % o.size();
        if (i == skipped || j == skipped)
            continue;
        if (same(a, o[i]) || same(b, o[i]) || same(a, o[j]) || same(b, o[j]))
            continue;
        if (crosses(a, b, o[i], o[j]))
            return true;
    }
    return false;
}

void takeHoles(Outline& outline, std::vector<Outline>& holes) {
    auto first = [](const Outline& o) {
        size_t best = 0;
        for (size_t i = 1; i < o.size(); ++i)
            if (o[i].x < o[best].x || (o[i].x == o[best].x && o[i].z < o[best].z))
                best = i;
        return best;
    };
    std::stable_sort(holes.begin(), holes.end(), [&](const Outline& a, const Outline& b) {
        const Corner &p = a[first(a)], &q = b[first(b)];
        return p.x != q.x ? p.x < q.x : p.z < q.z;
    });
    for (size_t h = 0; h < holes.size(); ++h) {
        const Outline& hole = holes[h];
        size_t from = first(hole), at = outline.size();
        for (size_t tried = 0; tried < hole.size() && at == outline.size(); ++tried, from = (from + 1) % hole.size()) {
            const Corner& corner = hole[from];
            const size_t n = outline.size();
            std::vector<std::pair<int64_t, size_t>> ways;
            for (size_t j = 0; j < n; ++j)
                if (insideCorner(outline[(j + n - 1) % n], outline[j], outline[(j + 1) % n], corner)) {
                    const int64_t dx = outline[j].x - corner.x, dz = outline[j].z - corner.z;
                    ways.push_back({dx * dx + dz * dz, j});
                }
            std::sort(ways.begin(), ways.end());
            for (const auto& [length, j] : ways) {
                bool blocked = hits(outline[j], corner, j, outline);
                for (size_t k = h; k < holes.size() && !blocked; ++k)
                    blocked = hits(outline[j], corner, holes[k].size(), holes[k]);
                if (!blocked) {
                    at = j;
                    break;
                }
            }
            if (at != n)
                break;
        }
        if (at == outline.size())
            continue;
        Outline merged;
        for (size_t i = 0; i <= outline.size(); ++i)
            merged.push_back(outline[(at + i) % outline.size()]);
        for (size_t i = 0; i <= hole.size(); ++i)
            merged.push_back(hole[(from + i) % hole.size()]);
        outline = std::move(merged);
    }
}

// by LeakD - leakd.fr
using Loop = std::vector<size_t>;

std::vector<Loop> triangles(const Outline& o) {
    Loop left_(o.size());
    for (size_t i = 0; i < o.size(); ++i)
        left_[i] = i;
    auto free = [&](size_t i, size_t j) {
        const size_t n = left_.size();
        const Corner &a = o[left_[i]], &b = o[left_[j]];
        if (!insideCorner(o[left_[(i + n - 1) % n]], a, o[left_[(i + 1) % n]], b))
            return false;
        for (size_t k = 0; k < n; ++k) {
            const size_t k1 = (k + 1) % n;
            if (k == i || k == j || k1 == i || k1 == j)
                continue;
            const Corner &p = o[left_[k]], &q = o[left_[k1]];
            if (!same(a, p) && !same(b, p) && !same(a, q) && !same(b, q) && crosses(a, b, p, q))
                return false;
        }
        return true;
    };
    std::vector<char> ear(o.size());
    for (size_t i = 0; i < o.size(); ++i)
        ear[(i + 1) % o.size()] = free(i, (i + 2) % o.size());
    std::vector<Loop> out;
    while (left_.size() > 3) {
        size_t n = left_.size(), best = n;
        int64_t least = 0;
        for (size_t i = 0; i < n; ++i)
            if (ear[(i + 1) % n]) {
                const Corner &a = o[left_[i]], &b = o[left_[(i + 2) % n]];
                const int64_t dx = a.x - b.x, dz = a.z - b.z, length = dx * dx + dz * dz;
                if (best == n || length < least) {
                    best = i;
                    least = length;
                }
            }
        if (best == n)
            return out;
        size_t cut = (best + 1) % n;
        out.push_back({left_[best], left_[cut], left_[(cut + 1) % n]});
        left_.erase(left_.begin() + ptrdiff_t(cut));
        ear.erase(ear.begin() + ptrdiff_t(cut));
        --n;
        if (cut >= n)
            cut = 0;
        const size_t before = (cut + n - 1) % n;
        ear[before] = free((before + n - 1) % n, cut);
        ear[cut] = free(before, (cut + 1) % n);
    }
    out.push_back(left_);
    return out;
}

// leakd.fr
void join(const Outline& o, std::vector<Loop>& loops) {
    struct Best {
        int64_t length = 0;
        size_t a = 0, b = 0, sideA = 0, sideB = 0;
    };
    auto value = [&](const Loop& a, const Loop& b, size_t& sideA, size_t& sideB) -> int64_t {
        const size_t na = a.size(), nb = b.size();
        if (na + nb - 2 > kCorners)
            return -1;
        auto shared = [&] {
            for (size_t i = 0; i < na; ++i)
                for (size_t j = 0; j < nb; ++j)
                    if (same(o[a[i]], o[b[(j + 1) % nb]]) && same(o[a[(i + 1) % na]], o[b[j]])) {
                        sideA = i;
                        sideB = j;
                        return true;
                    }
            return false;
        };
        if (!shared() || !left(o[a[(sideA + na - 1) % na]], o[a[sideA]], o[b[(sideB + 2) % nb]]) ||
            !left(o[b[(sideB + nb - 1) % nb]], o[b[sideB]], o[a[(sideA + 2) % na]]))
            return -1;
        const Corner &p = o[a[sideA]], &q = o[a[(sideA + 1) % na]];
        return int64_t(p.x - q.x) * (p.x - q.x) + int64_t(p.z - q.z) * (p.z - q.z);
    };
    while (loops.size() > 1) {
        Best best;
        for (size_t a = 0; a + 1 < loops.size(); ++a)
            for (size_t b = a + 1; b < loops.size(); ++b) {
                size_t sideA = 0, sideB = 0;
                if (const int64_t length = value(loops[a], loops[b], sideA, sideB); length > best.length)
                    best = {length, a, b, sideA, sideB};
            }
        if (!best.length)
            return;
        const Loop a = loops[best.a], b = loops[best.b];
        Loop merged;
        for (size_t i = 0; i + 1 < a.size(); ++i)
            merged.push_back(a[(best.sideA + 1 + i) % a.size()]);
        for (size_t i = 0; i + 1 < b.size(); ++i)
            merged.push_back(b[(best.sideB + 1 + i) % b.size()]);
        loops[best.a] = std::move(merged);
        loops[best.b] = loops.back();
        loops.pop_back();
    }
}

// by Prostone
bool lineThrough(const Solid& solid, float x, float z, float& low, float& high) {
    const float dx = x - solid.frame.position.x, dz = z - solid.frame.position.z;
    const float y = solid.frame.position.y;
    if (solid.shape.kind == geometry::Kind::Ball) {
        const float rest = solid.shape.radius * solid.shape.radius - dx * dx - dz * dz;
        const float half = std::sqrt(std::max(rest, 0.0f));
        low = y - half;
        high = y + half;
        return rest >= 0;
    }
    const math::Mat& m = solid.frame.r;
    low = -std::numeric_limits<float>::infinity();
    high = -low;
    for (const geometry::Poly::Face& face : solid.shape.poly.faces) {
        const Vector3& n = face.normal;
        const float up = m[3] * n.x + m[4] * n.y + m[5] * n.z;
        const float rest = face.offset - (m[0] * n.x + m[1] * n.y + m[2] * n.z) * dx - (m[6] * n.x + m[7] * n.y + m[8] * n.z) * dz;
        if (std::fabs(up) < 1e-6f) {
            if (rest <= 1e-5f)
                return false;
        } else if (up > 0) {
            high = std::min(high, rest / up);
        } else {
            low = std::max(low, rest / up);
        }
    }
    low += y;
    high += y;
    return low <= high;
}

bool reachesInto(const Solid& solid, const Vector3& at) {
    constexpr float half = 0.5f - kInto;
    const float d[3] = {at.x - solid.frame.position.x, at.y - solid.frame.position.y, at.z - solid.frame.position.z};
    auto outside = [](float v) { return std::max(std::fabs(v) - half, 0.0f); };
    if (solid.shape.kind == geometry::Kind::Ball)
        return outside(d[0]) * outside(d[0]) + outside(d[1]) * outside(d[1]) + outside(d[2]) * outside(d[2]) <
            solid.shape.radius * solid.shape.radius;
    const math::Mat& m = solid.frame.r;
    const float size[3] = {solid.shape.half.x, solid.shape.half.y, solid.shape.half.z};
    if (solid.shape.kind == geometry::Kind::Cylinder) {
        if (std::fabs(m[3]) > 0.99999f)
            return outside(d[0]) * outside(d[0]) + outside(d[2]) * outside(d[2]) < solid.shape.radius * solid.shape.radius &&
                std::fabs(d[1]) - half < size[0];
        CFrame frame;
        frame.position = at;
        return geometry::within(solid.shape, solid.frame, geometry::boxShape({2 * half, 2 * half, 2 * half}), frame, 0);
    }
    auto apart = [&](float x, float y, float z) {
        if (x * x + y * y + z * z < 1e-6f)
            return false;
        float reach = half * (std::fabs(x) + std::fabs(y) + std::fabs(z));
        for (size_t i = 0; i < 3; ++i)
            reach += size[i] * std::fabs(m[i] * x + m[3 + i] * y + m[6 + i] * z);
        return std::fabs(d[0] * x + d[1] * y + d[2] * z) >= reach - 1e-5f;
    };
    if (apart(1, 0, 0) || apart(0, 1, 0) || apart(0, 0, 1))
        return false;
    for (size_t i = 0; i < 3; ++i) {
        const float x = m[i], y = m[3 + i], z = m[6 + i];
        if (apart(x, y, z) || apart(0, -z, y) || apart(z, 0, -x) || apart(-y, x, 0))
            return false;
    }
    return true;
}

// made by Prostone - leakd.fr
bool filled(const Solid& solid, int x, int z, Span& out) {
    const float px = float(x) + 0.5f, pz = float(z) + 0.5f;
    const math::Mat& m = solid.frame.r;
    const bool block = solid.shape.kind == geometry::Kind::Box;
    auto straight = [&] {
        return std::all_of(m.begin(), m.end(), [](float v) { return std::fabs(v) < 1e-5f || std::fabs(v) > 0.99999f; });
    };
    out.stand = true;
    if (block && straight()) {
        if (float(x + 1) <= solid.low.x + kSlack || float(x) >= solid.high.x - kSlack || float(z + 1) <= solid.low.z + kSlack ||
            float(z) >= solid.high.z - kSlack)
            return false;
        if (solid.truss && solid.high.y - solid.low.y >= std::max(solid.high.x - solid.low.x, solid.high.z - solid.low.z)) {
            const bool endX = float(x) < solid.low.x + 0.2f || float(x + 1) > solid.high.x - 0.2f;
            const bool endZ = float(z) < solid.low.z + 0.2f || float(z + 1) > solid.high.z - 0.2f;
            if (!endX || !endZ)
                return false;
        }
        out.low = int(std::floor(solid.low.y + kSlack));
        out.high = int(std::ceil(solid.high.y - kSlack));
        return true;
    }
    float low, high;
    const bool middle = lineThrough(solid, px, pz, low, high);
    if (block || solid.shape.kind == geometry::Kind::Ball || solid.shape.kind == geometry::Kind::Cylinder) {
        auto meets = [&](int y) { return reachesInto(solid, {px, float(y) + 0.5f, pz}); };
        const int bottom = int(std::floor(solid.low.y)), top = int(std::ceil(solid.high.y));
        int y = bottom;
        if (middle)
            y = std::max(y, int(std::floor((low + high) / 2)) - 1);
        for (const int last = middle ? std::min(top, y + 3) : top; y < last && !meets(y); ++y)
            if (y + 1 == last)
                return false;
        if (y >= top)
            return false;
        out.low = y;
        out.high = y + 1;
        while (out.low > bottom && meets(out.low - 1))
            --out.low;
        while (out.high < top && meets(out.high))
            ++out.high;
        out.stand = middle;
        return true;
    }
    bool sides = false;
    float sideLow = 0, sideHigh = 0;
    for (const auto& [dx, dz] : {std::pair{-0.5f, 0.0f}, std::pair{0.5f, 0.0f}, std::pair{0.0f, -0.5f}, std::pair{0.0f, 0.5f}})
        if (float a, b; lineThrough(solid, px + dx, pz + dz, a, b)) {
            sideLow = sides ? std::min(sideLow, a) : a;
            sideHigh = sides ? std::max(sideHigh, b) : b;
            sides = true;
        }
    if (!sides)
        return false;
    out.low = int(std::ceil(sideLow - 0.5f - 1e-4f));
    out.high = int(std::floor(sideHigh + 0.5f + 1e-4f));
    if (middle) {
        out.low = std::max(out.low, int(std::floor(low + 1e-4f)));
        out.high = std::min(out.high, int(std::ceil(high - 1e-4f)));
    }
    return out.low < out.high;
}

// LeakD Env Logger
}

bool heightOn(const Polygon& polygon, double x, double z, double& y) {
    const auto& v = polygon.corners;
    for (size_t k = 1; k + 1 < v.size(); ++k) {
        const Vector3 u = {v[k + 1].x - v[0].x, v[k + 1].y - v[0].y, v[k + 1].z - v[0].z}, w = {v[k].x - v[0].x, v[k].y - v[0].y, v[k].z - v[0].z};
        const float px = float(x) - v[0].x, pz = float(z) - v[0].z;
        const float uu = u.x * u.x + u.z * u.z, uw = u.x * w.x + u.z * w.z, up = u.x * px + u.z * pz, ww = w.x * w.x + w.z * w.z,
                    wp = w.x * px + w.z * pz;
        const float d = uu * ww - uw * uw;
        if (d == 0)
            continue;
        const float each = 1 / d, s = (ww * up - uw * wp) * each, t = (uu * wp - uw * up) * each;
        if (s >= -1e-4f && t >= -1e-4f && s + t <= 1 + 1e-4f) {
            y = v[0].y + u.y * s + w.y * t;
            return true;
        }
    }
    return false;
}

bool nearestOn(const Polygon& polygon, double x, double z, Vector3& point) {
    double y;
    if (heightOn(polygon, x, z, y)) {
        point = {float(x), float(y), float(z)};
        return true;
    }
    double best = std::numeric_limits<double>::infinity();
    const auto& v = polygon.corners;
    for (size_t i = 0; i < v.size(); ++i) {
        const Vector3 &a = v[i], &b = v[(i + 1) % v.size()];
        const double dx = b.x - a.x, dz = b.z - a.z;
        const double t = std::clamp(((x - a.x) * dx + (z - a.z) * dz) / (dx * dx + dz * dz), 0.0, 1.0);
        const double qx = a.x + t * dx, qz = a.z + t * dz, d = (qx - x) * (qx - x) + (qz - z) * (qz - z);
        if (d < best) {
            best = d;
            point = {float(qx), float(a.y + t * (b.y - a.y)), float(qz)};
        }
    }
    return false;
}

Mesh::Mesh(Env& env, int agentHeight, float low, float high) : env(env), height(agentHeight), low(low), high(high) {
    addParts();
    partLabels = labels.size();
    if (const InstanceRef terrain = terrainOf(env); (groundRevision = terrainRevision(terrain)) != 0)
        ground = terrain.get();
}

// by LeakD
static bool sameShape(const geometry::Shape& a, const geometry::Shape& b) {
    const auto same = [](const Vector3& p, const Vector3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
    if (a.kind != b.kind || !same(a.half, b.half) || a.radius != b.radius)
        return false;
    return a.kind != geometry::Kind::Hull ||
           (std::equal(a.poly.vertices.begin(), a.poly.vertices.end(), b.poly.vertices.begin(), b.poly.vertices.end(), same) &&
               std::equal(a.poly.faces.begin(), a.poly.faces.end(), b.poly.faces.begin(), b.poly.faces.end(),
                   [](const auto& p, const auto& q) { return p.loop == q.loop; }));
}

bool Mesh::sameGround(const Mesh& other) const {
    if (height != other.height || solids.size() != other.solids.size() || ground != other.ground || groundRevision != other.groundRevision ||
        (ground && (low != other.low || high != other.high)))
        return false;
    if (partLabels != other.partLabels || !std::equal(labels.begin(), labels.begin() + ptrdiff_t(partLabels), other.labels.begin()))
        return false;
    for (size_t i = 0; i < solids.size(); ++i) {
        const Solid &a = solids[i], &b = other.solids[i];
        const Vector3 &p = a.frame.position, &q = b.frame.position;
        if (a.area != b.area || a.zone != b.zone || a.truss != b.truss || p.x != q.x || p.y != q.y || p.z != q.z || !(a.frame.r == b.frame.r) ||
            !sameShape(a.shape, b.shape))
            return false;
    }
    return true;
}

void Mesh::look(Tile& tile) {
    if (tile.search != search) {
        tile.search = search;
        ++looked;
    }
    if (linking && std::find(linking->beyond.begin(), linking->beyond.end(), &tile) == linking->beyond.end())
        linking->beyond.push_back(&tile);
}

int Mesh::areaOf(const std::string& label) {
    const auto it = std::find(labels.begin(), labels.end(), label);
    if (it != labels.end())
        return int(it - labels.begin());
    labels.push_back(label);
    return int(labels.size()) - 1;
}

void Mesh::addParts() {
    for (const InstanceRef& part : partsOf(getService(env, "Workspace"))) {
        if (solids.size() >= 100'000)
            break;
        const InstanceRef modifier = part->findFirstChildOfClass("PathfindingModifier");
        const bool room = !flag(*part, "CanCollide");
        Solid solid;
        solid.zone = room || (modifier && flag(*modifier, "PassThrough"));
        if (solid.zone ? !modifier : !flag(*part, "Anchored"))
            continue;
        std::string label = modifier ? text(*modifier, "Label") : "";
        if (label.empty() && !room) {
            const Variant value = getProperty(*part, "Material");
            const EnumValue* material = std::get_if<EnumValue>(&value);
            label = material ? material->item->name : "Plastic";
            if (solid.zone)
                continue;
        }
        solid.shape = geometry::shapeOf(*part);
        solid.frame = partCFrame(*part);
        geometry::bounds(solid.shape, solid.frame, solid.low, solid.high);
        const float sum = solid.low.x + solid.low.y + solid.low.z + solid.high.x + solid.high.y + solid.high.z;
        if (!std::isfinite(sum) || std::fabs(solid.frame.position.x) > 1e6f || std::fabs(solid.frame.position.z) > 1e6f ||
            std::fabs(solid.low.y) > 1e6f || std::fabs(solid.high.y) > 1e6f)
            continue;
        solid.area = areaOf(label);
        solid.truss = part->isA("TrussPart");
        const int x0 = tileOf(solid.low.x), x1 = tileOf(solid.high.x), z0 = tileOf(solid.low.z), z1 = tileOf(solid.high.z);
        if (int64_t(x1 - x0 + 1) * (z1 - z0 + 1) > 4096)
            continue;
        for (int x = x0; x <= x1; ++x)
            for (int z = z0; z <= z1; ++z)
                places[{x, z}].push_back(uint32_t(solids.size()));
        solids.push_back(std::move(solid));
    }
}

// Discord: prostone_hel - leakd.fr
std::pair<Floor*, Floor*> Mesh::floorsAt(int x, int z) {
    Tile& tile = columns(floorDiv(x, kTile), floorDiv(z, kTile));
    const size_t i = size_t(z - tile.z * kTile) * kTile + size_t(x - tile.x * kTile);
    return {tile.floors.data() + tile.firstFloor[i], tile.floors.data() + tile.firstFloor[i + 1]};
}

std::pair<const Span*, const Span*> Mesh::spansAt(int x, int z) {
    Tile& tile = columns(floorDiv(x, kTile), floorDiv(z, kTile));
    const size_t i = size_t(z - tile.z * kTile) * kTile + size_t(x - tile.x * kTile);
    return {tile.spans.data() + tile.firstSpan[i], tile.spans.data() + tile.firstSpan[i + 1]};
}

Tile& Mesh::columns(int x, int z) {
    if (recent && recent->x == x && recent->z == z)
        return *recent;
    std::unique_ptr<Tile>& kept = tiles[{x, z}];
    if (kept)
        return *(recent = kept.get());
    kept = std::make_unique<Tile>();
    recent = kept.get();
    Tile& tile = *kept;
    tile.x = x;
    tile.z = z;
    struct Piece {
        int cell;
        Span span;
    };
    std::vector<Piece> pieces, zones;
    const int left = x * kTile, top = z * kTile;
    if (const auto it = places.find({x, z}); it != places.end())
        for (uint32_t s : it->second) {
            const Solid& solid = solids[s];
            const int x0 = std::max(left, int(std::floor(solid.low.x))), x1 = std::min(left + kTile - 1, int(std::floor(solid.high.x)));
            const int z0 = std::max(top, int(std::floor(solid.low.z))), z1 = std::min(top + kTile - 1, int(std::floor(solid.high.z)));
            for (int cz = z0; cz <= z1; ++cz)
                for (int cx = x0; cx <= x1; ++cx) {
                    Span span{0, 0, solid.area};
                    if (pieces.size() + zones.size() > 4'000'000 || !filled(solid, cx, cz, span))
                        continue;
                    const int cell = (cz - top) * kTile + cx - left;
                    if (solid.zone)
                        zones.push_back({cell, span});
                    else
                        pieces.push_back({cell, span});
                    if (solid.truss && !solid.zone)
                        tile.trusses[cell] = span;
                }
        }

// by LeakD - leakd.fr
    struct Side {
        int cell;
        float y;
        bool up;
        int area;
    };
    std::vector<Side> sides;
    std::vector<geometry::Surface> ground;
    if (const InstanceRef terrain = terrainOf(env); terrainRevision(terrain))
        terrainSurface(env, terrain, {float(left), low, float(top)}, {float(left + kTile), high, float(top + kTile)}, ground);
    for (const geometry::Surface& surface : ground) {
        if (std::fabs(surface.normal.y) < 1e-3f)
            continue;
        const int area = areaOf(surface.material ? surface.material->name : "Plastic");
        const int x0 = std::max(left, int(std::floor(surface.low.x))), x1 = std::min(left + kTile - 1, int(std::floor(surface.high.x)));
        const int z0 = std::max(top, int(std::floor(surface.low.z))), z1 = std::min(top + kTile - 1, int(std::floor(surface.high.z)));
        const bool up = surface.normal.y > 0;
        const float over = surface.high.y + 1, under = surface.low.y - 1;
        for (int cz = z0; cz <= z1; ++cz)
            for (int cx = x0; cx <= x1; ++cx) {
                const float px = float(cx) + 0.5f, pz = float(cz) + 0.5f;
                float t;
                if (!geometry::raycast(surface, {px, up ? over : under, pz}, {0, up ? under - over : over - under, 0}, t))
                    continue;
                sides.push_back({(cz - top) * kTile + cx - left, up ? over + t * (under - over) : under + t * (over - under), up, area});
            }
    }
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) {
        return std::tie(a.cell, a.y, a.up) < std::tie(b.cell, b.y, b.up);
    });
    float bottom = low;
    for (size_t i = 0; i < sides.size(); ++i) {
        const Side& side = sides[i];
        const bool first = i == 0 || sides[i - 1].cell != side.cell;
        if (first)
            bottom = low;
        if (!side.up && (first || sides[i - 1].up))
            bottom = side.y;
        if (side.up)
            pieces.push_back({side.cell, {int(std::floor(bottom + kSlack)), int(std::ceil(side.y - kSlack)), side.area}});
    }

    std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) {
        return std::tie(a.cell, a.span.low, a.span.high) < std::tie(b.cell, b.span.low, b.span.high);
    });
    std::stable_sort(zones.begin(), zones.end(), [](const Piece& a, const Piece& b) { return a.cell < b.cell; });
    size_t at = 0, zone = 0;
    for (int cell = 0; cell < kTile * kTile; ++cell) {
        tile.firstFloor.push_back(uint32_t(tile.floors.size()));
        const size_t first = tile.spans.size();
        tile.firstSpan.push_back(uint32_t(first));
        for (; at < pieces.size() && pieces[at].cell == cell; ++at) {
            const Span& next = pieces[at].span;
            if (tile.spans.size() > first && next.low <= tile.spans.back().high) {
                Span& last = tile.spans.back();
                if (next.high >= last.high) {
                    last.stand = next.stand || (last.stand && next.high - last.high <= kClimb);
                    last.high = next.high;
                    last.area = next.area;
                }
            } else {
                tile.spans.push_back(next);
            }
        }
        size_t zoneEnd = zone;
        while (zoneEnd < zones.size() && zones[zoneEnd].cell == cell)
            ++zoneEnd;
        for (size_t s = first; s < tile.spans.size(); ++s) {
            const int ceiling = s + 1 < tile.spans.size() ? tile.spans[s + 1].low : std::numeric_limits<int>::max() / 2;
            if (!tile.spans[s].stand || ceiling - tile.spans[s].high < height)
                continue;
            Floor floor{tile.spans[s].high, tile.spans[s].area, ceiling, 0};
            for (size_t i = zone; i < zoneEnd; ++i)
                if (zones[i].span.low < floor.y + height && zones[i].span.high > floor.y)
                    floor.area = zones[i].span.area;
            tile.floors.push_back(floor);
        }
        zone = zoneEnd;
    }
    tile.firstFloor.push_back(uint32_t(tile.floors.size()));
    tile.firstSpan.push_back(uint32_t(tile.spans.size()));
    return tile;
}

// leakd.fr
bool Mesh::beside(const At& from, int direction, At& to) {
    const int x = from.x + kStepX[direction], z = from.z + kStepZ[direction];
    const auto [first, last] = floorsAt(x, z);
    Floor* best = nullptr;
    for (Floor* floor = first; floor != last; ++floor) {
        const int apart = std::abs(floor->y - from.floor->y);
        const int free = std::min(floor->ceiling, from.floor->ceiling) - std::max(floor->y, from.floor->y);
        if (apart <= kClimb && free >= height && (!best || apart < std::abs(best->y - from.floor->y)))
            best = floor;
    }
    to = {x, z, best};
    return best != nullptr;
}

int Mesh::room(At from, int direction) {
    int cells = 1;
    for (At next; cells < 3 && beside(from, direction, next); ++cells)
        from = next;
    return cells;
}

int Mesh::cornerHeight(const At& at, int direction) {
    const int next = (direction + 1) & 3;
    int y = at.floor->y;
    for (const auto& [first, second] : {std::pair{direction, next}, std::pair{next, direction}}) {
        At side, over;
        if (!beside(at, first, side))
            continue;
        y = std::max(y, side.floor->y);
        if (beside(side, second, over))
            y = std::max(y, over.floor->y);
    }
    return y;
}

const Tile& Mesh::tile(int x, int z) {
    Tile& tile = columns(x, z);
    if (!tile.cut)
        cut(tile);
    look(tile);
    return tile;
}

int Mesh::findRegions(Tile& tile) {
    const int left = tile.x * kTile, top = tile.z * kTile;
    struct Run {
        int under = 0, cells = 0;
    };
    std::vector<Run> runs;
    std::vector<int> touched(1), ids;
    int count = 0;
    for (int z = top - kBeyond; z < top + kTile + kBeyond; ++z) {
        runs.clear();
        std::fill(touched.begin(), touched.end(), 0);
        for (int x = left - kBeyond; x < left + kTile + kBeyond; ++x) {
            const auto [first, last] = floorsAt(x, z);
            for (Floor* floor = first; floor != last; ++floor) {
                At next;
                int run = -1;
                if (x > left - kBeyond && beside({x, z, floor}, 0, next) && next.floor->area == floor->area)
                    run = next.floor->run;
                if (run < 0) {
                    run = int(runs.size());
                    runs.push_back({});
                }
                if (z > top - kBeyond && beside({x, z, floor}, 3, next) && next.floor->area == floor->area) {
                    const int under = next.floor->run;
                    if (Run& mine = runs[size_t(run)]; mine.under == 0 || mine.under == under) {
                        mine.under = under;
                        ++mine.cells;
                        ++touched[size_t(under)];
                    } else {
                        mine.under = -1;
                    }
                }
                floor->run = run;
            }
        }
        ids.clear();
        for (const Run& run : runs)
            ids.push_back(run.under > 0 && touched[size_t(run.under)] == run.cells ? run.under : ++count);
        touched.resize(size_t(count) + 1);
        for (int x = left - kBeyond; x < left + kTile + kBeyond; ++x) {
            const auto [first, last] = floorsAt(x, z);
            for (Floor* floor = first; floor != last; ++floor) {
                floor->run = ids[size_t(floor->run)];
                if (floor >= tile.floors.data() && floor < tile.floors.data() + tile.floors.size())
                    floor->region = floor->run;
            }
        }
    }
    return count;
}

// by Prostone
void Mesh::cut(Tile& tile) {
    tile.cut = true;
    const int left = tile.x * kTile, top = tile.z * kTile;
    auto inside = [&](const At& at) {
        return at.x >= left && at.x < left + kTile && at.z >= top && at.z < top + kTile;
    };
    auto each = [&](auto&& act) {
        for (int z = top; z < top + kTile; ++z)
            for (int x = left; x < left + kTile; ++x) {
                const auto [first, last] = floorsAt(x, z);
                for (Floor* floor = first; floor != last; ++floor)
                    act(At{x, z, floor});
            }
    };
    const int regions = findRegions(tile);

    std::vector<uint8_t> seen(tile.floors.size());
    std::vector<At> island;
    each([&](const At& start) {
        auto visit = [&](const At& at) {
            uint8_t& mark = seen[size_t(at.floor - tile.floors.data())];
            if (!mark)
                island.push_back(at);
            mark = 1;
        };
        bool goesOn = false;
        island.clear();
        visit(start);
        for (size_t i = 0; i < island.size(); ++i)
            for (int d = 0; d < 4; ++d)
                if (At next; beside(island[i], d, next)) {
                    if (inside(next))
                        visit(next);
                    else
                        goesOn = true;
                }
        if (!goesOn && island.size() < size_t(kIsland))
            for (const At& at : island)
                at.floor->region = 0;
    });

    auto beyond = [&](const At& at, int d, bool& otherArea) {
        At next;
        otherArea = false;
        if (!beside(at, d, next))
            return 0;
        otherArea = next.floor->area != at.floor->area;
        return inside(next) ? next.floor->region : -1 - d;
    };
    std::vector<uint8_t> sides(tile.floors.size());
    each([&](const At& at) {
        for (int d = 0; d < 4 && at.floor->region; ++d)
            if (bool other; beyond(at, d, other) != at.floor->region)
                sides[size_t(at.floor - tile.floors.data())] |= uint8_t(1 << d);
    });

// made by Prostone - leakd.fr
    std::vector<std::vector<Outline>> outlines(size_t(regions) + 1);
    std::vector<int> areas(size_t(regions) + 1), order;
    each([&](const At& start) {
        uint8_t& mine = sides[size_t(start.floor - tile.floors.data())];
        while (mine) {
            int first = 0;
            while (!(mine & (1 << first)))
                ++first;
            Outline raw;
            At at = start;
            int d = first;
            do {
                uint8_t& open_ = sides[size_t(at.floor - tile.floors.data())];
                if (open_ & (1 << d)) {
                    Corner corner{at.x + (d == 1 || d == 2), at.z + (d == 0 || d == 1), cornerHeight(at, d), 0, false};
                    corner.beyond = beyond(at, d, corner.otherArea);
                    raw.push_back(corner);
                    open_ &= uint8_t(~(1 << d));
                    d = (d + 1) & 3;
                } else {
                    At next;
                    if (!beside(at, d, next) || !inside(next))
                        break;
                    at = next;
                    d = (d + 3) & 3;
                }
            } while (at.floor != start.floor || d != first);
            Outline outline = simplified(raw);
            const int region = start.floor->region;
            if (outline.size() >= 3) {
                if (outlines[size_t(region)].empty())
                    order.push_back(region);
                areas[size_t(region)] = start.floor->area;
                outlines[size_t(region)].push_back(std::move(outline));
            }
        }
    });

    std::map<std::pair<int, int>, std::vector<int>> heights;
    auto heightOf = [&](const Corner& corner) {
        std::vector<int>& known = heights[{corner.x, corner.z}];
        for (size_t i = known.size(); i--;)
            if (std::abs(known[i] - corner.y) <= kClimb)
                return float(known[i]);
        known.push_back(corner.y);
        return float(corner.y);
    };
    for (int region : order) {
        std::vector<Outline>& all = outlines[size_t(region)];
        const auto largest = std::max_element(all.begin(), all.end(),
            [](const Outline& a, const Outline& b) { return std::abs(spanned(a)) < std::abs(spanned(b)); });
        const bool way = spanned(*largest) > 0;
        Outline outline = std::move(*largest);
        all.erase(largest);
        std::erase_if(all, [&](const Outline& o) { return (spanned(o) > 0) == way; });
        takeHoles(outline, all);
        std::vector<Loop> loops = triangles(outline);
        join(outline, loops);
        std::vector<Vector3> corners;
        for (const Corner& corner : outline)
            corners.push_back({float(corner.x), heightOf(corner), float(corner.z)});
        for (const Loop& loop : loops) {
            Polygon polygon;
            for (size_t i : loop)
                polygon.corners.push_back(corners[i]);
            polygon.area = areas[size_t(region)];
            polygon.region = region;
            polygon.x = tile.x;
            polygon.z = tile.z;
            polygon.index = int(tile.polygons.size());
            tile.polygons.push_back(std::move(polygon));
        }
    }
    tile.links.resize(tile.polygons.size());
}

// LeakD Env Logger
const Polygon* Mesh::polygonAt(const At& at) {
    const Tile& in = tile(floorDiv(at.x, kTile), floorDiv(at.z, kTile));
    double y;
    if (!at.floor->region)
        return nullptr;
    for (const Polygon& polygon : in.polygons)
        if (polygon.region == at.floor->region && heightOn(polygon, at.x + 0.5, at.z + 0.5, y))
            return &polygon;
    return nullptr;
}

const std::vector<Link>& Mesh::links(const Polygon& polygon) {
    Tile& in = columns(polygon.x, polygon.z);
    if (!in.linked) {
        linking = &in;
        link(in);
        linking = nullptr;
    } else if (in.linkSearch != search) {
        for (Tile* tile : in.beyond)
            look(*tile);
    }
    in.linkSearch = search;
    return in.links[size_t(polygon.index)];
}

void Mesh::link(Tile& tile) {
    tile.linked = true;
    const int left = tile.x * kTile, top = tile.z * kTile;
    for (int z = top; z < top + kTile; ++z)
        for (int x = left; x < left + kTile; ++x) {
            const auto [first, last] = floorsAt(x, z);
            for (Floor* floor = first; floor != last; ++floor)
                for (int d = 0; d < 4; ++d)
                    if (At next; !beside({x, z, floor}, d, next))
                        linkFrom(tile, {x, z, floor}, d);
        }
}

void Mesh::linkFrom(Tile& tile, const At& at, int d) {
    const int y = at.floor->y;
    bool down = false, up = false;
    int thick = 0;
    for (int gap = 0; gap <= kGap; ++gap) {
        const int x = at.x + kStepX[d] * (gap + 1), z = at.z + kStepZ[d] * (gap + 1);
        const auto [first, last] = floorsAt(x, z);
        const Tile& in = columns(floorDiv(x, kTile), floorDiv(z, kTile));
        const auto truss = in.trusses.find((z - in.z * kTile) * kTile + x - in.x * kTile);
        const auto [low_, end] = spansAt(x, z);
        const bool cramped = std::any_of(low_, end, [&](const Span& span) {
            return std::abs(span.high - y) <= kClimb && &span + 1 != end && (&span + 1)->low - span.high < height;
        });
        if (const Polygon* from = cramped && !gap ? polygonAt(at) : nullptr) {
            Link link;
            link.target = -1;
            nearestOn(*from, float(at.x) + 0.5f - float(kStepX[d]) / 2, float(at.z) + 0.5f - float(kStepZ[d]) / 2, link.from);
            link.to = link.from;
            tile.links[size_t(from->index)].push_back(link);
        }
        for (Floor* floor = first; floor != last; ++floor) {
            const At landing{x, z, floor};
            const int rise = floor->y - y;
            if (At back; gap ? beside(landing, (d + 2) & 3, back) : std::abs(rise) <= kClimb)
                continue;
            if (!gap && truss != in.trusses.end() && truss->second.low <= y + kClimb && floor->y == truss->second.high && rise > kClimb &&
                room(landing, d) > 2)
                addLink(tile, at, d, landing, 0, true);
            if (rise > kClimb && rise <= kRise) {
                if (!up && gap <= kGapUp) {
                    addLink(tile, at, d, landing, gap);
                    up = true;
                }
            } else if (rise < 0 && rise >= -kDrop) {
                if (!down)
                    addLink(tile, at, d, landing, gap);
                down = true;
                if (gap && rise >= -kClimb)
                    return;
            } else if (gap && rise <= kClimb) {
                return addLink(tile, at, d, landing, gap);
            }
        }
        if (cramped)
            return;
        bool blocked = false;
        for (const Span* span = low_; span != end; ++span) {
            if (span->high > y + kClimb && span->low < y + kRise + height) {
                blocked = true;
                if (span->high > y + kRise)
                    return;
            }
        }
        if (blocked && ++thick > kThick)
            return;
    }
}

// by LeakD
void Mesh::addLink(Tile& tile, const At& at, int d, const At& landing, int gap, bool climb) {
    const Polygon* from = polygonAt(at);
    const Polygon* to = polygonAt(landing);
    if (!from || !to || (from == to && !gap))
        return;
    const bool down = at.floor->y > landing.floor->y;
    const float back = std::min(down ? 1.0f : 2.0f, float(room(at, (d + 2) & 3)) - 0.25f);
    const float on = std::min(climb ? 0.5f : down ? 2.0f : 1.0f, float(room(landing, d)) - 0.25f) + float(gap);
    const float dx = float(kStepX[d]), dz = float(kStepZ[d]);
    const float edgeX = float(at.x) + 0.5f + dx / 2, edgeZ = float(at.z) + 0.5f + dz / 2;
    Link link;
    link.climb = climb;
    nearestOn(*from, edgeX - dx * back, edgeZ - dz * back, link.from);
    nearestOn(*to, edgeX + dx * on, edgeZ + dz * on, link.to);
    link.target = to->index;
    link.targetX = to->x;
    link.targetZ = to->z;
    tile.links[size_t(from->index)].push_back(link);
}

std::vector<Portal> Mesh::around(const Polygon& polygon) {
    std::vector<Portal> out;
    const Tile& in = tile(polygon.x, polygon.z);
    const auto& v = polygon.corners;
    auto close = [](const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    for (size_t i = 0; i < v.size(); ++i) {
        const Vector3 a = v[i], b = v[(i + 1) % v.size()];
        for (const Polygon& other : in.polygons) {
            if (&other == &polygon)
                continue;
            const auto& w = other.corners;
            for (size_t j = 0; j < w.size(); ++j)
                if (close(a, w[(j + 1) % w.size()]) && close(b, w[j]))
                    out.push_back({&other, a, b});
        }
        for (int d = 0; d < 4; ++d) {
            const bool alongZ = kStepX[d] != 0;
            const float edge = float(alongZ ? (polygon.x + (d == 2)) * kTile : (polygon.z + (d == 1)) * kTile);
            if ((alongZ ? a.x : a.z) != edge || (alongZ ? b.x : b.z) != edge)
                continue;
            const float a1 = alongZ ? a.z : a.x, b1 = alongZ ? b.z : b.x;
            const Tile& next = tile(polygon.x + kStepX[d], polygon.z + kStepZ[d]);
            for (const Polygon& other : next.polygons)
                for (size_t j = 0; j < other.corners.size(); ++j) {
                    const Vector3 &p = other.corners[j], &q = other.corners[(j + 1) % other.corners.size()];
                    if ((alongZ ? p.x : p.z) != edge || (alongZ ? q.x : q.z) != edge)
                        continue;
                    const float p1 = alongZ ? p.z : p.x, q1 = alongZ ? q.z : q.x;
                    const float from = std::max(std::min(a1, b1), std::min(p1, q1)), to = std::min(std::max(a1, b1), std::max(p1, q1));
                    if (to - from <= 0.01f)
                        continue;
                    auto mine = [&](float at) { return a.y + (at - a1) / (b1 - a1) * (b.y - a.y); };
                    auto theirs = [&](float at) { return p.y + (at - p1) / (q1 - p1) * (q.y - p.y); };
                    if (std::min(std::fabs(mine(from) - theirs(from)), std::fabs(mine(to) - theirs(to))) > 1.01f)
                        continue;
                    auto point = [&](float at) { return alongZ ? Vector3{edge, mine(at), at} : Vector3{at, mine(at), edge}; };
                    out.push_back({&other, point(b1 > a1 ? from : to), point(b1 > a1 ? to : from)});
                }
        }
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
bool Mesh::walkable(double x, double z, int& y) {
    const auto [first, last] = floorsAt(int(std::floor(x)), int(std::floor(z)));
    for (const Floor* floor = first; floor != last; ++floor)
        if (std::abs(floor->y - y) <= kClimb) {
            y = floor->y;
            return true;
        }
    return false;
}

}
