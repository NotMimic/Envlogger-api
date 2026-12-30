// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"
#include "datatypes/cframe_math.h"
#include "engine/instance.h"
#include "engine/services/solid.h"

#include <array>
#include <cstdint>
#include <vector>

namespace rbx::services::geometry {

enum class Kind : uint8_t { Box, Ball, Cylinder, Wedge, CornerWedge, Hull };

struct Poly {
    struct Face {
        Vector3 normal;
        float offset;
        std::vector<uint8_t> loop;
    };
    struct Edge {
        uint8_t a, b, direction;
    };
    std::vector<Vector3> vertices;
    std::vector<Face> faces;
    std::vector<Edge> edges;
    std::vector<Vector3> directions;
};

struct Shape {
    Kind kind = Kind::Box;
    Vector3 half;
    float radius = 0;
    Poly poly;
};

Shape shapeOf(const Instance& part, bool solid = true);
Shape boxShape(const Vector3& size);
Shape ballShape(float radius);
constexpr int kHullVertices = 32;
Shape hullShape(std::vector<Vector3> vertices, std::vector<std::vector<uint8_t>> loops);
const Shape* hullOf(const Instance& part);

struct Pieces {
    std::vector<Shape> shapes;
    std::vector<solid::Solid> solids;
    Vector3 low, high;
    bool boxed = false;
};
const Pieces* piecesOf(const Instance& part);
Vector3 closestPoint(const Pieces& pieces, const CFrame& frame, const Vector3& point);

// leakd.fr
struct Cast {
    float distance = 0;
    Vector3 normal, point;
};
bool raycast(const Shape& shape, const CFrame& frame, const Vector3& origin, const Vector3& direction, Cast& out);
bool raycast(const Shape& shape, const CFrame& frame, const Vector3& origin, const Vector3& direction, float& t, Vector3& normal);
Vector3 closestPoint(const Shape& shape, const CFrame& frame, const Vector3& point);

struct Surface {
    Vector3 a, b, c;
    Vector3 low, high;
    Vector3 normal;
    bool flat = false;
    const api::EnumItem* material = nullptr;
};
bool raycast(const Surface& surface, const Vector3& origin, const Vector3& direction, float& t);
Shape behind(const Surface& surface, CFrame& at);

struct ContactPoint {
    Vector3 position;
    float separation;
    uint32_t feature;
};
struct Manifold {
    Vector3 normal;
    int count = 0;
    std::array<ContactPoint, 4> points;
};

bool collide(const Shape& a, const CFrame& at, const Shape& b, const CFrame& bt, float margin, Manifold& out);

bool within(const Shape& a, const CFrame& at, const Shape& b, const CFrame& bt, float margin);

bool sweep(const Shape& moving, const CFrame& from, const Vector3& direction, const Shape& still, const CFrame& at, double& t,
    Vector3& normal, Vector3& point);

struct Growth {
    float margin = 0, gradient = 0;
};
bool cast(const Shape& moving, const CFrame& from, const Vector3& direction, const Shape& still, const CFrame& at, const Growth& growth, Cast& out);

void bounds(const Shape& shape, const CFrame& frame, Vector3& low, Vector3& high);

}

// by Prostone
