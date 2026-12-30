// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace rbx::services::solid {

struct Vec {
    double x = 0, y = 0, z = 0;
};
inline Vec operator+(const Vec& a, const Vec& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(const Vec& a, const Vec& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(const Vec& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(const Vec& a, const Vec& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Face {
    std::vector<Vec> points;
    uint32_t id = 0;
};
using Solid = std::vector<Face>;

Solid ball(double radius);
Solid cylinder(double height, double radius);
Solid evenCylinder(double height, double radius);
Solid evenBall(double radius);

struct TooComplex {};
struct Limits {
    size_t faces = 40'000;
    std::function<bool()> expired;
};

enum class Operation { Union, Subtract, Intersect };
Solid combine(Operation operation, const Solid& a, const Solid& b, const Limits& limits);
Solid behind(const Solid& a, const Vec& normal, double offset, const Limits& limits);
Solid hull(const std::vector<Vec>& points, const Limits& limits);

using Pieces = std::vector<Solid>;
constexpr size_t kMostPieces = 256;
void split(const Solid& convex, const Vec& normal, double offset, Solid& front, Solid& back);
Pieces without(const Pieces& pieces, const Solid& convex, const Limits& limits);
Pieces common(const Pieces& a, const Pieces& b, const Limits& limits);
Pieces convexPieces(const Solid& solid, const Limits& limits);
bool inside(const Solid& solid, const Vec& point);
bool closest(const Solid& convex, const Vec& point, Vec& out);
Vec middleOf(const Solid& solid);

// LeakD Env Logger
struct Body {
    Solid solid;
    int triangles = 0;
    double volume = 0;
    Vec centroid, low, high;
};
std::vector<Body> bodies(const Solid& solid, bool apart, const Limits& limits);

}
