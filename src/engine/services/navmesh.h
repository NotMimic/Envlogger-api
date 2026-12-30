// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/services/common.h"
#include "engine/services/geometry.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace rbx::services::nav {

constexpr int kTile = 64;
constexpr int kClimb = 1;
constexpr int kRise = 6;
constexpr int kDrop = 200;
constexpr int kGap = 6;
constexpr int kGapUp = 2;
constexpr int kThick = 4;
constexpr int kBeyond = 32;
constexpr int kIsland = 8;

struct Solid {
    geometry::Shape shape;
    CFrame frame;
    Vector3 low, high;
    int area = 0;
    bool zone = false, truss = false;
};

struct Floor {
    int y = 0;
    int area = 0;
    int ceiling = 0;
    int region = 0;
    int run = 0;
};

struct Span {
    int low, high, area;
    bool stand = true;
};

struct Polygon {
    std::vector<Vector3> corners;
    int area = 0, region = 0;
    int x = 0, z = 0, index = 0;
};

// Discord: prostone_hel - leakd.fr
struct Link {
    bool climb = false;
    Vector3 from, to;
    int target = 0;
    int targetX = 0, targetZ = 0;
};

struct Tile {
    int x = 0, z = 0;
    std::vector<uint32_t> firstFloor, firstSpan;
    std::vector<Floor> floors;
    std::vector<Span> spans;
    std::map<int, Span> trusses;
    bool cut = false, linked = false;
    std::vector<Polygon> polygons;
    std::vector<std::vector<Link>> links;
    std::vector<Tile*> beyond;
    uint32_t search = 0, linkSearch = 0;
};

struct Portal {
    const Polygon* to;
    Vector3 a, b;
};

bool heightOn(const Polygon& polygon, double x, double z, double& y);
bool nearestOn(const Polygon& polygon, double x, double z, Vector3& point);

class Mesh {
public:
    Mesh(Env& env, int agentHeight, float low, float high);

    bool sameGround(const Mesh& other) const;
    void begin() { ++search, looked = 0; }
    size_t size() const { return tiles.size(); }

    const Tile& tile(int x, int z);
    const std::vector<Link>& links(const Polygon& polygon);
    std::vector<Portal> around(const Polygon& polygon);
    const std::string& label(int area) const { return labels[size_t(area)]; }
    bool walkable(double x, double z, int& y);
    bool full() const { return looked >= 400; }

private:
    struct At {
        int x, z;
        Floor* floor;
    };
    int areaOf(const std::string& label);
    void addParts();
    void look(Tile& tile);
    Tile& columns(int x, int z);
    std::pair<Floor*, Floor*> floorsAt(int x, int z);
    std::pair<const Span*, const Span*> spansAt(int x, int z);
    bool beside(const At& from, int direction, At& to);
    int room(At from, int direction);
    int cornerHeight(const At& at, int direction);
    int findRegions(Tile& tile);
    void cut(Tile& tile);
    void link(Tile& tile);
    void linkFrom(Tile& tile, const At& at, int direction);
    void addLink(Tile& tile, const At& at, int direction, const At& landing, int gap, bool climb = false);
    const Polygon* polygonAt(const At& at);

// by LeakD - leakd.fr
    Env& env;
    int height;
    int looked = 0;
    uint32_t search = 1;
    float low, high;
    std::vector<Solid> solids;
    std::map<std::pair<int, int>, std::vector<uint32_t>> places;
    std::map<std::pair<int, int>, std::unique_ptr<Tile>> tiles;
    Tile* recent = nullptr;
    Tile* linking = nullptr;
    std::vector<std::string> labels;
    size_t partLabels = 0;
    const Instance* ground = nullptr;
    uint64_t groundRevision = 0;
};

}
