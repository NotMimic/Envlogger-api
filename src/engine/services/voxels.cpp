// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/geometry.h"
#include "engine/services/media.h"
#include "engine/services/physics_api.h"

#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>
#include <unordered_map>

namespace rbx::services {
namespace {

namespace math = dt::math;

struct SlotMaterial {
    const char* name;
    uint8_t r, g, b;
};
constexpr SlotMaterial kMaterials[] = {{"Air", 0, 0, 0}, {"Water", 0, 0, 0}, {"Grass", 111, 126, 62}, {"Slate", 88, 89, 86},
    {"Concrete", 152, 152, 152}, {"Brick", 138, 97, 73}, {"Sand", 207, 203, 167}, {"WoodPlanks", 172, 148, 108},
    {"Rock", 99, 100, 102}, {"Glacier", 221, 228, 229}, {"Snow", 235, 253, 255}, {"Sandstone", 148, 124, 95},
    {"Mud", 121, 112, 98}, {"Basalt", 75, 74, 74}, {"Ground", 140, 130, 104}, {"CrackedLava", 255, 24, 67},
    {"Asphalt", 80, 84, 84}, {"Cobblestone", 134, 134, 118}, {"Ice", 204, 210, 223}, {"LeafyGrass", 106, 134, 64},
    {"Salt", 255, 255, 254}, {"Limestone", 255, 243, 192}, {"Pavement", 143, 144, 135}};
constexpr int kBuiltIn = int(std::size(kMaterials));
constexpr int kSlots = 64;
constexpr uint8_t kAir = 0, kWater = 1, kGrass = 2;

int slotNamed(std::string_view material) {
    for (int i = 0; i < kBuiltIn; ++i)
        if (material == kMaterials[i].name)
            return i;
    return -1;
}

uint8_t slotOf(const api::EnumItem* material) {
    const int slot = slotNamed(material->name);
    return slot < 0 ? kGrass : uint8_t(slot);
}

struct Cell {
    uint8_t slot = kAir;
    uint8_t solid = 0;
    uint16_t liquid = 0;

// by LeakD
    int level() const { return slot ? solid + 1 : 0; }
    bool empty() const { return !slot && !liquid; }
};

Cell solidCell(uint8_t slot, int level) {
    if (level <= 0 || slot == kAir)
        return {};
    level = std::min(level, 256);
    return slot == kWater ? Cell{kAir, 0, uint16_t(level)} : Cell{slot, uint8_t(level - 1), 0};
}

using Int3 = std::array<int, 3>;
struct Box {
    Int3 low{}, high{};
    bool empty() const { return low[0] >= high[0] || low[1] >= high[1] || low[2] >= high[2]; }
    bool holds(const Int3& c) const {
        for (int i = 0; i < 3; ++i)
            if (c[i] < low[i] || c[i] >= high[i])
                return false;
        return true;
    }
};

constexpr int kReach = 32000;
constexpr int kEdge = 1 << 23;
constexpr Box kWorld{{-kEdge, -kEdge, -kEdge}, {kEdge, kEdge, kEdge}};

Box clip(Box box, const Box& to) {
    for (int i = 0; i < 3; ++i) {
        box.low[i] = std::max(box.low[i], to.low[i]);
        box.high[i] = std::min(box.high[i], to.high[i]);
    }
    return box;
}

constexpr int kSide = 16;

struct Chunk {
    Cell all;
    std::vector<Cell> cells;

    static size_t index(const Int3& c) { return (c[0] & (kSide - 1)) * kSide * kSide + (c[1] & (kSide - 1)) * kSide + (c[2] & (kSide - 1)); }
    const Cell& at(const Int3& c) const { return cells.empty() ? all : cells[index(c)]; }
};

// Discord: prostone_hel - leakd.fr
class Grid {
public:
    Cell at(const Int3& c) const {
        auto it = chunks_.find(key(c));
        return it == chunks_.end() ? Cell{} : it->second.at(c);
    }

    uint64_t revision = 0;

    bool remembers = false;

    template <class Fn>
    void visitMet(const Box& box, double now, Fn fn) const {
        if (now == wipedAt_)
            for (const auto& [id, chunk] : wiped_) {
                const Int3 low = cornerOf(id);
                const Box part = clip(box, {low, {low[0] + kSide, low[1] + kSide, low[2] + kSide}});
                for (int i = part.low[0]; i < part.high[0]; ++i)
                    for (int j = part.low[1]; j < part.high[1]; ++j)
                        for (int k = part.low[2]; k < part.high[2]; ++k)
                            if (const Cell& cell = chunk.at({i, j, k}); cell.slot && !at({i, j, k}).slot)
                                fn(Int3{i, j, k}, cell);
            }
        visit(box, fn);
    }

    void clear(lua_State* L) {
        ++revision;
        if (remembers)
            for (const auto& [id, chunk] : chunks_)
                if (!remember(L, id, chunk))
                    break;
        chunks_.clear();
        dense_ = 0;
        charge_.set(L, 0);
    }

    template <class Fn>
    void visit(const Box& box, Fn fn) const {
        if (box.empty() || chunks_.empty())
            return;
        for (int x = floorTo(box.low[0]); x < box.high[0]; x += kSide)
            for (int y = floorTo(box.low[1]); y < box.high[1]; y += kSide)
                for (int z = floorTo(box.low[2]); z < box.high[2]; z += kSide) {
                    auto it = chunks_.find(key({x, y, z}));
                    if (it == chunks_.end())
                        continue;
                    const Box part = clip(box, {{x, y, z}, {x + kSide, y + kSide, z + kSide}});
                    for (int i = part.low[0]; i < part.high[0]; ++i)
                        for (int j = part.low[1]; j < part.high[1]; ++j)
                            for (int k = part.low[2]; k < part.high[2]; ++k)
                                if (const Cell& cell = it->second.at({i, j, k}); !cell.empty())
                                    fn(Int3{i, j, k}, cell);
                }
    }

// by LeakD - leakd.fr
    template <class Fn, class Whole>
    void change(lua_State* L, Box box, bool existing, Fn fn, Whole whole) {
        box = clip(box, kWorld);
        if (box.empty())
            return;
        ++revision;
        Env& env = envOf(L);
        auto visit = [&](const Int3& corner) {
            const Box all{corner, {corner[0] + kSide, corner[1] + kSide, corner[2] + kSide}};
            const Box part = clip(box, all);
            if (part.empty())
                return;
            const uint64_t id = key(corner);
            auto it = chunks_.find(id);
            const bool dense = it != chunks_.end() && !it->second.cells.empty();
            if (remembers && it != chunks_.end())
                remember(L, id, it->second);
            if (!dense && part.low == all.low && part.high == all.high && whole(all)) {
                Cell cell = fn(it == chunks_.end() ? Cell{} : it->second.all, corner);
                if (cell.empty()) {
                    if (it != chunks_.end())
                        chunks_.erase(it);
                } else {
                    if (it == chunks_.end())
                        it = add(L, id);
                    it->second.all = cell;
                }
                return;
            }
            bool changed = false;
            for (int x = part.low[0]; x < part.high[0]; ++x)
                for (int y = part.low[1]; y < part.high[1]; ++y)
                    for (int z = part.low[2]; z < part.high[2]; ++z) {
                        const Int3 c{x, y, z};
                        const Cell old = it == chunks_.end() ? Cell{} : it->second.at(c);
                        const Cell now = fn(old, c);
                        if (!std::memcmp(&old, &now, sizeof(Cell)))
                            continue;
                        if (it == chunks_.end())
                            it = add(L, id);
                        if (it->second.cells.empty())
                            open(L, it->second);
                        it->second.cells[Chunk::index(c)] = now;
                        changed = true;
                    }
            if (changed && std::all_of(it->second.cells.begin(), it->second.cells.end(), [](const Cell& c) { return c.empty(); })) {
                --dense_;
                chunks_.erase(it);
            }
        };
        if (existing) {
            for (const Int3& corner : corners()) {
                if (env.expired())
                    return;
                visit(corner);
            }
            return;
        }
        for (int x = floorTo(box.low[0]); x < box.high[0]; x += kSide)
            for (int y = floorTo(box.low[1]); y < box.high[1]; y += kSide)
                for (int z = floorTo(box.low[2]); z < box.high[2]; z += kSide) {
                    if (env.expired())
                        return;
                    visit({x, y, z});
                }
    }

// leakd.fr
    template <class Fn>
    void change(lua_State* L, Box box, bool existing, Fn fn) {
        change(L, box, existing, fn, [](const Box&) { return false; });
    }

    template <class Fn>
    void each(Fn fn) const {
        for (const auto& [id, chunk] : chunks_) {
            const Int3 corner = cornerOf(id);
            for (int x = 0; x < kSide; ++x)
                for (int y = 0; y < kSide; ++y)
                    for (int z = 0; z < kSide; ++z) {
                        const Int3 c{corner[0] + x, corner[1] + y, corner[2] + z};
                        if (const Cell& cell = chunk.at(c); !cell.empty())
                            fn(c, cell);
                    }
        }
    }

    double occupied() const {
        double sum = 0;
        for (const auto& [id, chunk] : chunks_) {
            const auto amount = [](const Cell& c) { return c.slot ? c.level() : int(c.liquid); };
            if (chunk.cells.empty()) {
                sum += amount(chunk.all) * 16;
                continue;
            }
            std::vector<int> level(chunk.cells.size());
            for (size_t i = 0; i < level.size(); ++i)
                level[i] = amount(chunk.cells[i]);
            for (int side = kSide; side > kSide / 8; side /= 2) {
                std::vector<int> wider(level.size() / 8);
                for (int x = 0; x < side; ++x)
                    for (int y = 0; y < side; ++y)
                        for (int z = 0; z < side; ++z)
                            wider[size_t((x / 2 * (side / 2) + y / 2) * (side / 2) + z / 2)] += level[size_t((x * side + y) * side + z)];
                for (int& v : wider)
                    v = (v + 7) / 8;
                level = std::move(wider);
            }
            for (int v : level)
                sum += v * 2;
        }
        return sum;
    }

// by Prostone
private:
    using Chunks = std::unordered_map<uint64_t, Chunk>;
    Chunks chunks_;
    size_t dense_ = 0;
    MemoryCharge charge_;
    Chunks wiped_;
    double wipedAt_ = -1;

    bool remember(lua_State* L, uint64_t id, const Chunk& chunk) {
        const double now = envOf(L).scheduler->time();
        if (now != wipedAt_) {
            wiped_.clear();
            wipedAt_ = now;
        }
        if (wiped_.size() >= 256)
            return false;
        wiped_.try_emplace(id, chunk);
        return true;
    }

    static int floorTo(int v) { return v & ~(kSide - 1); }
    static uint64_t key(const Int3& c) {
        auto part = [](int v) { return uint64_t((v >> 4) + (1 << 20)); };
        return part(c[0]) << 42 | part(c[1]) << 21 | part(c[2]);
    }
    static Int3 cornerOf(uint64_t id) {
        auto part = [](uint64_t v) { return (int(v & 0x1fffff) - (1 << 20)) * kSide; };
        return {part(id >> 42), part(id >> 21), part(id)};
    }
    std::vector<Int3> corners() const {
        std::vector<Int3> out;
        out.reserve(chunks_.size());
        for (const auto& [id, chunk] : chunks_)
            out.push_back(cornerOf(id));
        return out;
    }

    static constexpr size_t kChunkBytes = sizeof(Chunk) + 40, kCellBytes = size_t(kSide) * kSide * kSide * sizeof(Cell);
    Chunks::iterator add(lua_State* L, uint64_t id) {
        charge_.set(L, (chunks_.size() + 1) * kChunkBytes + dense_ * kCellBytes);
        return chunks_.emplace(id, Chunk{}).first;
    }
    void open(lua_State* L, Chunk& chunk) {
        charge_.set(L, chunks_.size() * kChunkBytes + (dense_ + 1) * kCellBytes);
        chunk.cells.assign(kCellBytes / sizeof(Cell), chunk.all);
        ++dense_;
    }
};

// made by Prostone - leakd.fr
struct Slot {
    const api::EnumItem* base = nullptr;
    std::string variant;
    Color3 colour;
};

struct TerrainData {
    Grid grid;
    std::array<Slot, kSlots> slots;

    TerrainData() {
        grid.remembers = true;
        for (int i = 0; i < kBuiltIn; ++i)
            reset(i);
    }
    void reset(int i) {
        slots[i] = {};
        if (i >= kBuiltIn)
            return;
        const SlotMaterial& m = kMaterials[i];
        slots[i].base = std::get<EnumValue>(enumValue("Material", m.name)).item;
        slots[i].colour = {m.r / 255.0f, m.g / 255.0f, m.b / 255.0f};
    }
};

struct RegionData {
    Int3 size{1, 1, 1};
    Grid grid;
};

TerrainData& terrain(lua_State* L) { return stateOf<TerrainData>(self(L)); }

Variant materialOf(int slot) { return enumValue("Material", slot < kBuiltIn ? kMaterials[slot].name : "Grass"); }

Cell mixed(Cell old, int amount, uint8_t slot) {
    if (slot == kAir) {
        if (old.slot ? old.solid <= amount : old.liquid <= amount + 1)
            return {};
        if (old.slot)
            old.solid = uint8_t(std::min(int(old.solid), 255 - amount));
        else
            old.liquid = uint16_t(std::min(int(old.liquid), 256 - amount));
        return old;
    }
    const int level = amount + 1;
    if (slot == kWater) {
        if (old.level() < 256)
            old.liquid = std::max<uint16_t>(old.liquid, uint16_t(level));
        return old;
    }
    return level >= std::max<int>(old.level(), old.liquid) ? Cell{slot, uint8_t(amount), 0} : old;
}

// LeakD Env Logger
struct Local {
    double x, y, z;
};

int cellAt(double studs) {
    return int(std::clamp(std::floor(studs / 4), double(-kEdge - 1), double(kEdge + 1)));
}

bool cellsAround(const CFrame& frame, const Vector3& half, Box& box) {
    const auto& r = frame.r;
    const float at[3] = {frame.position.x, frame.position.y, frame.position.z};
    for (int i = 0; i < 3; ++i) {
        const float reach = std::fabs(r[i * 3]) * half.x + std::fabs(r[i * 3 + 1]) * half.y + std::fabs(r[i * 3 + 2]) * half.z;
        if (!std::isfinite(at[i]) || std::isnan(reach))
            return false;
        box.low[i] = cellAt(at[i] - reach);
        box.high[i] = -cellAt(-double(at[i] + reach));
    }
    return true;
}

template <class Cover>
void fillShape(lua_State* L, const CFrame& frame, const Vector3& half, uint8_t slot, bool roundDown, Cover cover) {
    const auto& r = frame.r;
    const double at[3] = {frame.position.x, frame.position.y, frame.position.z};
    Box box;
    if (!cellsAround(frame, half, box))
        return;
    auto covered = [&](const Int3& c) {
        const double d[3] = {c[0] * 4 + 2 - at[0], c[1] * 4 + 2 - at[1], c[2] * 4 + 2 - at[2]};
        return cover(Local{r[0] * d[0] + r[3] * d[1] + r[6] * d[2], r[1] * d[0] + r[4] * d[1] + r[7] * d[2],
            r[2] * d[0] + r[5] * d[1] + r[8] * d[2]});
    };
    terrain(L).grid.change(
        L, box, slot == kAir,
        [&](const Cell& old, const Int3& c) {
            const double x = std::min(covered(c), 1.0);
            if (!(x > 0))
                return old;
            const int amount = int(roundDown ? std::floor(x * 255) : std::round(x * 255));
            return amount > 0 ? mixed(old, amount, slot) : old;
        },
        [&](const Box& b) {
            for (int corner = 0; corner < 8; ++corner)
                if (!(covered({corner & 1 ? b.high[0] - 1 : b.low[0], corner & 2 ? b.high[1] - 1 : b.low[1],
                          corner & 4 ? b.high[2] - 1 : b.low[2]}) >= 1))
                    return false;
            return true;
        });
}

// by LeakD
double overlap(double half, double d) { return (std::min(half, d + 2) - std::max(-half, d - 2)) / 4; }

void requireVolume(lua_State* L, std::initializer_list<double> extents) {
    for (double e : extents)
        if (!(e > 0 && std::isfinite(e)))
            raiseError(L, "Extents cannot be empty");
}

int fillBlock(lua_State* L) {
    Args args(L);
    const Vector3 half = math::scale(args.get<Vector3>(2), 0.5f);
    requireVolume(L, {half.x, half.y, half.z});
    fillShape(L, args.get<CFrame>(1), half, slotOf(args.item(3)), false, [&](const Local& p) {
        return std::min({overlap(half.x, p.x), overlap(half.y, p.y), overlap(half.z, p.z)});
    });
    return 0;
}

int fillWedge(lua_State* L) {
    Args args(L);
    const Vector3 half = math::scale(args.get<Vector3>(2), 0.5f);
    requireVolume(L, {half.x, half.y, half.z});
    const float rise = half.y / half.z;
    fillShape(L, args.get<CFrame>(1), half, slotOf(args.item(3)), false, [&](const Local& p) {
        if (!(overlap(half.y, p.y) > 0 && overlap(half.z, p.z) > 0))
            return 0.0;
        const float up = rise * (float(p.z) - 2.0f) - (float(p.y) - 2.0f);
        return std::min(overlap(half.x, p.x), double(up / 4.0f));
    });
    return 0;
}

int fillBall(lua_State* L) {
    Args args(L);
    const double radius = args.num(2);
    requireVolume(L, {radius});
    const float half = float(radius);
    CFrame at;
    at.position = args.get<Vector3>(1);
    fillShape(L, at, {half, half, half}, slotOf(args.item(3)), false,
        [&](const Local& p) { return (radius - std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z) + 2) / 4; });
    return 0;
}

int fillCylinder(lua_State* L) {
    Args args(L);
    const double height = args.num(2), radius = args.num(3);
    requireVolume(L, {height, radius});
    CFrame at = args.get<CFrame>(1);
    const Vector3 half{float(radius), float(height / 2), float(radius)};
    Box box;
    if (!cellsAround(at, half, box))
        return 0;
    CFrame middle = at;
    middle.position = {float(box.low[0] + box.high[0]) * 2, float(box.low[1] + box.high[1]) * 2, float(box.low[2] + box.high[2]) * 2};
    fillShape(L, middle, half, slotOf(args.item(4)), true, [&](const Local& p) {
        return std::fabs(p.y) <= height / 2 ? (radius - std::sqrt(p.x * p.x + p.z * p.z)) / 4 : 0.0;
    });
    return 0;
}

// Discord: prostone_hel - leakd.fr
constexpr double kMaxVoxels = 4194304;

Box cellsOf(const Region3& region) {
    const Vector3 half = math::scale(region.size, 0.5f), centre = region.cframe.position;
    const float low[3] = {centre.x - half.x, centre.y - half.y, centre.z - half.z};
    const float high[3] = {centre.x + half.x, centre.y + half.y, centre.z + half.z};
    Box out;
    for (int i = 0; i < 3; ++i) {
        out.low[i] = cellAt(low[i]);
        out.high[i] = std::max(out.low[i], cellAt(high[i]));
    }
    return out;
}

Int3 sizeOf(const Box& box) { return {box.high[0] - box.low[0], box.high[1] - box.low[1], box.high[2] - box.low[2]}; }
Vector3 vector(const Int3& v) { return {float(v[0]), float(v[1]), float(v[2])}; }
double volume(const Int3& v) { return double(v[0]) * v[1] * v[2]; }

Box checkedRegion(lua_State* L, const Region3& region, double resolution) {
    if (resolution != 4)
        raiseError(L, "Resolution has to be 4");
    const Box box = cellsOf(region);
    if (volume(sizeOf(box)) > kMaxVoxels)
        raiseError(L, "Region is too large");
    return box;
}

int fillRegion(lua_State* L) {
    Args args(L);
    const Box box = checkedRegion(L, args.get<Region3>(1), args.num(2));
    const Cell cell = solidCell(slotOf(args.item(3)), 256);
    terrain(L).grid.change(
        L, box, cell.empty(), [&](const Cell&, const Int3&) { return cell; }, [](const Box&) { return true; });
    return 0;
}

int replaceMaterial(lua_State* L) {
    Args args(L);
    const Box box = checkedRegion(L, args.get<Region3>(1), args.num(2));
    const uint8_t from = slotOf(args.item(3)), to = slotOf(args.item(4));
    terrain(L).grid.change(L, box, from != kAir, [&](const Cell& old, const Int3&) {
        const uint8_t now = old.slot ? old.slot : old.liquid ? kWater : kAir;
        if (now != from)
            return old;
        return solidCell(to, from == kAir ? 256 : old.slot ? old.level() : old.liquid);
    });
    return 0;
}

// by LeakD - leakd.fr
template <class Push>
void pushCells(lua_State* L, const Grid& grid, const Box& box, Push value) {
    const Int3 size = sizeOf(box);
    Env& env = envOf(L);
    lua_createtable(L, size[0], 1);
    for (int x = 0; x < size[0] && !env.expired(); ++x) {
        lua_createtable(L, size[1], 0);
        for (int y = 0; y < size[1]; ++y) {
            lua_createtable(L, size[2], 0);
            for (int z = 0; z < size[2]; ++z) {
                value(grid.at({box.low[0] + x, box.low[1] + y, box.low[2] + z}));
                lua_rawseti(L, -2, z + 1);
            }
            lua_rawseti(L, -2, y + 1);
        }
        lua_rawseti(L, -2, x + 1);
    }
}

class MaterialItems {
public:
    explicit MaterialItems(lua_State* L) : L_(L) {
        lua_rawcheckstack(L, kBuiltIn + 8);
        base_ = lua_gettop(L) + 1;
        for (int i = 0; i < kBuiltIn; ++i)
            dt::push(L, materialOf(i));
    }
    void push(int slot) const { lua_pushvalue(L_, base_ + (slot < kBuiltIn ? slot : kGrass)); }

private:
    lua_State* L_;
    int base_;
};

Region3 regionArgument(lua_State* L, int count) {
    std::optional<Variant> region = lua_isnoneornil(L, 2) ? std::nullopt : dt::toVariant(L, 2);
    if (!region || !std::holds_alternative<Region3>(*region))
        missingArgument(L, 1);
    for (int i = 2; i <= count; ++i)
        if (lua_isnoneornil(L, Args::at(i)))
            missingArgument(L, i);
    return std::get<Region3>(*region);
}

int readVoxels(lua_State* L) {
    const Region3 region = regionArgument(L, 2);
    const Box box = checkedRegion(L, region, checkNumber(L, 3));
    const Grid& grid = terrain(L).grid;
    MaterialItems items(L);
    pushCells(L, grid, box, [&](const Cell& c) { items.push(c.slot ? c.slot : c.liquid ? kWater : kAir); });
    setField(L, "Size", vector(sizeOf(box)));
    pushCells(L, grid, box, [&](const Cell& c) { lua_pushnumber(L, (c.slot ? c.level() : c.liquid) / 256.0); });
    setField(L, "Size", vector(sizeOf(box)));
    return 2;
}

// leakd.fr
bool shaped(lua_State* L, int idx, const Int3& size) {
    idx = lua_absindex(L, idx);
    if (!lua_istable(L, idx) || lua_objlen(L, idx) != size[0])
        return false;
    for (int x = 1; x <= size[0]; ++x) {
        lua_rawgeti(L, idx, x);
        bool good = lua_istable(L, -1) && lua_objlen(L, -1) == size[1];
        for (int y = 1; good && y <= size[1]; ++y) {
            lua_rawgeti(L, -1, y);
            good = lua_istable(L, -1) && lua_objlen(L, -1) == size[2];
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (!good)
            return false;
    }
    return true;
}

std::string shapeName(const Int3& size) {
    return std::to_string(size[0]) + "x" + std::to_string(size[1]) + "x" + std::to_string(size[2]);
}

const api::EnumItem* materialAt(lua_State* L, int idx) {
    std::optional<Variant> v = dt::toVariant(L, idx);
    const EnumValue* e = v ? std::get_if<EnumValue>(&*v) : nullptr;
    return e && e->item && e->type == api::findEnum("Material") ? e->item : nullptr;
}

template <class Write>
void readCells(lua_State* L, const std::vector<int>& tables, const Int3& size, Write write) {
    Env& env = envOf(L);
    const int count = int(tables.size());
    lua_rawcheckstack(L, count * 3 + 8);
    for (int x = 1; x <= size[0] && !env.expired(); ++x) {
        const int planes = lua_gettop(L) + 1;
        for (int table : tables)
            lua_rawgeti(L, table, x);
        for (int y = 1; y <= size[1]; ++y) {
            const int rows = lua_gettop(L) + 1;
            for (int i = 0; i < count; ++i)
                lua_rawgeti(L, planes + i, y);
            for (int z = 1; z <= size[2]; ++z) {
                const int cells = lua_gettop(L) + 1;
                for (int i = 0; i < count; ++i)
                    lua_rawgeti(L, rows + i, z);
                write(cells, x, y, z);
                lua_settop(L, cells - 1);
            }
            lua_settop(L, rows - 1);
        }
        lua_settop(L, planes - 1);
    }
}

// by Prostone
class Pending {
public:
    Pending(lua_State* L, const Box& box) : box_(box), size_(sizeOf(box)) {
        const size_t count = size_t(volume(size_));
        charge_.set(L, count * sizeof(Cell));
        cells_.resize(count);
    }
    Cell& at(int x, int y, int z) { return cells_[(size_t(x) * size_[1] + y) * size_[2] + z]; }
    void write(lua_State* L, Grid& grid) {
        grid.change(L, box_, false,
            [&](const Cell&, const Int3& c) { return at(c[0] - box_.low[0], c[1] - box_.low[1], c[2] - box_.low[2]); });
    }

private:
    Box box_;
    Int3 size_;
    MemoryCharge charge_;
    std::vector<Cell> cells_;
};

int writeLevel(double occupancy) {
    if (!(occupancy > 0))
        return 0;
    return std::clamp(int(std::round(std::min(occupancy, 1.0) * 256)), 1, 256);
}

int writeVoxels(lua_State* L) {
    const Region3 region = regionArgument(L, 4);
    const Box box = checkedRegion(L, region, checkNumber(L, 3));
    const Int3 size = sizeOf(box);
    for (int i : {4, 5})
        if (!shaped(L, i, size))
            raiseError(L, std::string("Bad argument ") + (i == 4 ? "materials" : "occupancy") + " to 'WriteVoxels' (" + shapeName(size) + " array expected)");
    Pending pending(L, box);
    auto refuse = [&](const char* what, int x, int y, int z, const char* expected, int idx) {
        luaL_errorL(L, "Bad argument %s[%d][%d][%d] to 'WriteVoxels' (%s expected, got %s)", what, x, y, z, expected,
            dt::typeOfName(L, idx).c_str());
    };
    readCells(L, {4, 5}, size, [&](int at, int x, int y, int z) {
        const api::EnumItem* material = materialAt(L, at);
        if (!material)
            refuse("materials", x, y, z, "Enum.Material", at);
        if (lua_type(L, at + 1) != LUA_TNUMBER)
            refuse("occupancy", x, y, z, "number", at + 1);
        pending.at(x - 1, y - 1, z - 1) = solidCell(slotOf(material), writeLevel(lua_tonumber(L, at + 1)));
    });
    pending.write(L, terrain(L).grid);
    return 0;
}

// made by Prostone - leakd.fr
enum Channel { kSolidMaterial, kSolidOccupancy, kLiquidOccupancy, kSolidMaterialIndex, kChannels };
constexpr const char* kChannelNames[kChannels] = {"SolidMaterial", "SolidOccupancy", "LiquidOccupancy", "SolidMaterialIndex"};

Channel channelNamed(lua_State* L, int idx) {
    size_t size = 0;
    const char* text = lua_type(L, idx) == LUA_TSTRING ? lua_tolstring(L, idx, &size) : "";
    for (int i = 0; i < kChannels; ++i)
        if (std::string_view(text, size) == kChannelNames[i])
            return Channel(i);
    raiseError(L, "Unknown channel id '" + std::string(text, size) + "'");
}

int readVoxelChannels(lua_State* L) {
    const Region3 region = regionArgument(L, 3);
    const Box box = checkedRegion(L, region, checkNumber(L, 3));
    const int count = lua_istable(L, 4) ? lua_objlen(L, 4) : 0;
    if (!count)
        raiseError(L, "Argument 3 must be array of channel ids");
    bool wanted[kChannels] = {};
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, 4, i);
        wanted[channelNamed(L, lua_gettop(L))] = true;
        lua_pop(L, 1);
    }
    const Grid& grid = terrain(L).grid;
    MaterialItems items(L);
    lua_newtable(L);
    auto level = [](int l) { return std::min(l, 255) / 255.0; };
    for (int channel = 0; channel < kChannels; ++channel) {
        if (!wanted[channel])
            continue;
        pushCells(L, grid, box, [&](const Cell& c) {
            switch (channel) {
            case kSolidMaterial: items.push(c.slot); break;
            case kSolidOccupancy: lua_pushnumber(L, level(c.level())); break;
            case kLiquidOccupancy: lua_pushnumber(L, level(c.liquid)); break;
            default: lua_pushnumber(L, c.slot);
            }
        });
        lua_rawsetfield(L, -2, kChannelNames[channel]);
    }
    setField(L, "Size", vector(sizeOf(box)));
    return 1;
}

// LeakD Env Logger
int channelLevel(double occupancy) {
    if (!(occupancy > 0))
        return 0;
    const int level = int(std::min(occupancy, 1.0) * 255);
    return level == 255 ? 256 : level;
}

void checkChannelShape(lua_State* L, int idx, const Int3& size) {
    auto refuse = [&](const char* axis, const std::string& where) {
        const int given = lua_istable(L, -1) ? lua_objlen(L, -1) : 0;
        raiseError(L, "Array of size " + std::to_string(given) + " expected for " + axis + " dimension" + where);
    };
    if (!lua_istable(L, idx) || lua_objlen(L, idx) != size[0])
        refuse("X", "");
    for (int x = 1; x <= size[0]; ++x) {
        lua_rawgeti(L, idx, x);
        if (!lua_istable(L, -1) || lua_objlen(L, -1) != size[1])
            refuse("Y", " at x=" + std::to_string(x));
        for (int y = 1; y <= size[1]; ++y) {
            lua_rawgeti(L, -1, y);
            if (!lua_istable(L, -1) || lua_objlen(L, -1) != size[2])
                refuse("Z", " at x=" + std::to_string(x) + ", y=" + std::to_string(y));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
}

int writeVoxelChannels(lua_State* L) {
    const Region3 region = regionArgument(L, 3);
    const Box box = checkedRegion(L, region, checkNumber(L, 3));
    const Int3 size = sizeOf(box);
    if (!lua_istable(L, 4))
        raiseError(L, "Argument 3 must be a dictionary in channel ids");
    bool given[kChannels] = {};
    for (int it = 0; (it = lua_rawiter(L, 4, it)) >= 0; lua_pop(L, 2)) {
        if (lua_type(L, -2) == LUA_TSTRING && !std::strcmp(lua_tostring(L, -2), "Size"))
            continue;
        given[channelNamed(L, lua_gettop(L) - 1)] = true;
    }
    if (given[kSolidMaterial] && given[kSolidMaterialIndex])
        raiseError(L, "Cannot specify both SolidMaterial and SolidMaterialIndex in the same write");
    std::vector<int> tables;
    std::vector<Channel> channels;
    for (int i = 0; i < kChannels; ++i)
        if (given[i]) {
            lua_rawgetfield(L, 4, kChannelNames[i]);
            checkChannelShape(L, lua_gettop(L), size);
            tables.push_back(lua_gettop(L));
            channels.push_back(Channel(i));
        }
    if (tables.empty())
        raiseError(L, "No valid channel data provided");
    Grid& grid = terrain(L).grid;
    Pending pending(L, box);
    readCells(L, tables, size, [&](int at, int x, int y, int z) {
        const Cell old = grid.at({box.low[0] + x - 1, box.low[1] + y - 1, box.low[2] + z - 1});
        int slot = old.slot, solid = old.level(), liquid = old.liquid;
        for (size_t i = 0; i < channels.size(); ++i) {
            const int idx = at + int(i);
            if (channels[i] == kSolidMaterial) {
                const api::EnumItem* material = materialAt(L, idx);
                if (!material)
                    raiseError(L, "Enum.Material expected, got " + dt::typeOfName(L, idx));
                slot = slotOf(material);
                continue;
            }
            if (lua_type(L, idx) != LUA_TNUMBER)
                luaL_typeerrorL(L, idx - lua_gettop(L) - 1, "number");
            const double v = lua_tonumber(L, idx);
            if (channels[i] == kSolidMaterialIndex) {
                if (!(v >= 0 && v < kSlots))
                    raiseError(L, "slotIndex is out of range");
                slot = int(v);
            } else {
                (channels[i] == kSolidOccupancy ? solid : liquid) = channelLevel(v);
            }
        }
        Cell cell;
        if (slot > kWater && solid > 0)
            cell = solidCell(uint8_t(slot), solid);
        cell.liquid = uint16_t(liquid);
        pending.at(x - 1, y - 1, z - 1) = cell;
    });
    pending.write(L, grid);
    return 0;
}

// by LeakD
int notEnabled(lua_State* L) { raiseError(L, "Beta is not enabled"); }

template <bool Solid>
int worldToCellPrefer(lua_State* L) {
    Args args(L);
    const Vector3 p = args.get<Vector3>(1);
    const Grid& grid = terrain(L).grid;
    const Int3 own{cellAt(p.x), cellAt(p.y), cellAt(p.z)};
    auto fits = [&](const Int3& c) { return !grid.at(c).empty() == Solid; };
    Int3 best = own;
    if (!fits(own)) {
        double nearest = HUGE_VAL;
        for (int x = -1; x <= 1; ++x)
            for (int y = -1; y <= 1; ++y)
                for (int z = -1; z <= 1; ++z) {
                    const Int3 c{own[0] + x, own[1] + y, own[2] + z};
                    const double d[3] = {c[0] * 4 + 2 - double(p.x), c[1] * 4 + 2 - double(p.y), c[2] * 4 + 2 - double(p.z)};
                    const double distance = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                    if (distance < nearest && fits(c)) {
                        nearest = distance;
                        best = c;
                    }
                }
    }
    dt::push(L, vector(best));
    return 1;
}

int countCells(lua_State* L) {
    lua_pushnumber(L, terrain(L).grid.occupied());
    return 1;
}

int clearTerrain(lua_State* L) {
    terrain(L).grid.clear(L);
    return 0;
}

constexpr std::pair<const char*, const char*> kCellMaterials[] = {{"Grass", "Grass"}, {"Sand", "Sand"}, {"Brick", "Brick"},
    {"Granite", "Slate"}, {"Asphalt", "Asphalt"}, {"Iron", "Concrete"}, {"Aluminum", "Concrete"}, {"Gold", "Concrete"},
    {"WoodPlank", "WoodPlanks"}, {"WoodLog", "WoodPlanks"}, {"Gravel", "Asphalt"}, {"CinderBlock", "Concrete"},
    {"MossyStone", "Pavement"}, {"Cement", "Concrete"}, {"RedPlastic", "Sandstone"}, {"BluePlastic", "Ice"}, {"Water", "Water"}};

const char* cellMaterialOf(const Cell& cell) {
    if (cell.empty())
        return "Empty";
    if (!cell.slot)
        return "Water";
    const std::string_view name = kMaterials[cell.slot < kBuiltIn ? cell.slot : kGrass].name;
    if (name == "Concrete")
        return "Cement";
    for (const auto& [old, now] : kCellMaterials)
        if (name == now)
            return old;
    return "Grass";
}

// Discord: prostone_hel - leakd.fr
Int3 cellArguments(const Args& args) {
    const auto cell = [&](int i) { return dt::toInt32(std::round(args.num(i))); };
    return {cell(1), cell(2), cell(3)};
}

constexpr std::pair<const char*, int> kBlocks[] = {
    {"Solid", 256}, {"VerticalWedge", 128}, {"HorizontalWedge", 128}, {"CornerWedge", 86}, {"InverseCornerWedge", 171}};

const char* blockOf(const Cell& cell) {
    const int level = cell.slot ? cell.level() : 256;
    return level >= 214 || level < 44 ? "Solid" : level >= 129 ? "InverseCornerWedge" : level >= 86 ? "VerticalWedge" : "CornerWedge";
}

int getCell(lua_State* L) {
    Args args(L);
    const Cell cell = terrain(L).grid.at(cellArguments(args));
    dt::push(L, enumValue("CellMaterial", cellMaterialOf(cell)));
    dt::push(L, enumValue("CellBlock", blockOf(cell)));
    dt::push(L, enumValue("CellOrientation", "NegZ"));
    return 3;
}

int getWaterCell(lua_State* L) {
    Args args(L);
    lua_pushboolean(L, terrain(L).grid.at(cellArguments(args)).liquid != 0);
    dt::push(L, enumValue("WaterForce", "None"));
    dt::push(L, enumValue("WaterDirection", "NegX"));
    return 3;
}

void setCellsTo(lua_State* L, const Box& box, const Cell& cell) {
    terrain(L).grid.change(
        L, box, cell.empty(), [&](const Cell&, const Int3&) { return cell; }, [](const Box&) { return true; });
}

Cell cellFrom(const api::EnumItem* material, const api::EnumItem* block) {
    int level = 256;
    for (const auto& [name, size] : kBlocks)
        if (!std::strcmp(block->name, name))
            level = size;
    for (const auto& [old, now] : kCellMaterials)
        if (!std::strcmp(material->name, old))
            return solidCell(uint8_t(slotNamed(now)), level);
    return {};
}

// by LeakD - leakd.fr
Box boxAt(const Int3& c) {
    Box out{c, c};
    for (int i = 0; i < 3; ++i)
        out.high[i] = std::clamp(c[i], -kEdge - 1, kEdge) + 1;
    return out;
}

int setCell(lua_State* L) {
    Args args(L);
    setCellsTo(L, boxAt(cellArguments(args)), cellFrom(args.item(4), args.item(5)));
    return 0;
}

int setWaterCell(lua_State* L) {
    Args args(L);
    setCellsTo(L, boxAt(cellArguments(args)), solidCell(kWater, 256));
    return 0;
}

Box boxOf(const Region3int16& region) {
    return {{region.min.x, region.min.y, region.min.z}, {region.max.x + 1, region.max.y + 1, region.max.z + 1}};
}

int setCells(lua_State* L) {
    Args args(L);
    setCellsTo(L, boxOf(args.get<Region3int16>(1)), cellFrom(args.item(2), args.item(3)));
    return 0;
}

int autowedgeCell(lua_State* L) {
    Args args(L);
    lua_pushboolean(L, false);
    return 1;
}

int autowedgeCells(lua_State* L) {
    Args args(L);
    return 0;
}

int copyRegion(lua_State* L) {
    Args args(L);
    const Box box = boxOf(args.get<Region3int16>(1));
    const Grid& grid = terrain(L).grid;
    auto data = std::make_shared<RegionData>();
    data->size = box.empty() ? Int3{} : sizeOf(box);
    Env& env = envOf(L);
    grid.each([&](const Int3& c, const Cell& cell) {
        if (!box.holds(c) || env.expired())
            return;
        const Int3 to{c[0] - box.low[0] - kReach, c[1] - box.low[1] - kReach, c[2] - box.low[2] - kReach};
        data->grid.change(L, {to, {to[0] + 1, to[1] + 1, to[2] + 1}}, false, [&](const Cell&, const Int3&) { return cell; });
    });
    InstanceRef region = createInstance(env, "TerrainRegion");
    region->state = std::move(data);
    pushInstance(L, region);
    return 1;
}

// leakd.fr
int pasteRegion(lua_State* L) {
    Args args(L);
    InstanceRef region = args.object(1);
    if (!region)
        missingArgument(L, 1);
    const RegionData& data = stateOf<RegionData>(region);
    const Vector3int16 corner = args.get<Vector3int16>(2);
    const Box box{{corner.x, corner.y, corner.z}, {corner.x + data.size[0], corner.y + data.size[1], corner.z + data.size[2]}};
    Grid& grid = terrain(L).grid;
    if (args.flag(3))
        grid.change(
            L, box, true, [](const Cell&, const Int3&) { return Cell{}; }, [](const Box&) { return true; });
    Env& env = envOf(L);
    data.grid.each([&](const Int3& c, const Cell& cell) {
        if (env.expired())
            return;
        const Int3 to{c[0] + kReach + corner.x, c[1] + kReach + corner.y, c[2] + kReach + corner.z};
        grid.change(L, {to, {to[0] + 1, to[1] + 1, to[2] + 1}}, false, [&](const Cell&, const Int3&) { return cell; });
    });
    return 0;
}

float asByte(float v) { return float(std::floor(std::clamp(double(v), 0.0, 1.0) * 255)) / 255; }

int colourSlot(lua_State* L, const Args& args) {
    const int slot = slotNamed(args.item(1)->name);
    if (slot < 0)
        raiseError(L, "Invalid terrain material");
    if (slot <= kWater)
        raiseError(L, "Unsupported terrain material");
    return slot;
}

int getMaterialColor(lua_State* L) {
    Args args(L);
    dt::push(L, terrain(L).slots[colourSlot(L, args)].colour);
    return 1;
}

int setMaterialColor(lua_State* L) {
    Args args(L);
    const Color3 c = args.get<Color3>(2);
    terrain(L).slots[colourSlot(L, args)].colour = {asByte(c.r), asByte(c.g), asByte(c.b)};
    return 0;
}

// by Prostone
int slotIndex(lua_State* L, const Args& args) {
    const int index = args.integer(1);
    if (index < 0 || index >= kSlots)
        raiseError(L, "slotIndex is out of range");
    return index;
}

int getMaterialSlot(lua_State* L) {
    Args args(L);
    const Slot& slot = terrain(L).slots[slotIndex(L, args)];
    if (!slot.base)
        return 0;
    dt::push(L, EnumValue{api::findEnum("Material"), slot.base});
    pushText(L, slot.variant);
    dt::push(L, slot.colour);
    return 3;
}

int setMaterialSlot(lua_State* L) {
    Args args(L);
    const int index = slotIndex(L, args);
    if (index <= kWater)
        raiseError(L, "Air and water slots cannot be set");
    const int base = slotNamed(args.item(2)->name);
    if (base < 0)
        raiseError(L, "baseMaterial is not a terrain material");
    if (base <= kWater)
        raiseError(L, "Custom air and water slots cannot be set");
    const std::string& variant = args.str(3);
    if (!variant.empty()) {
        InstanceRef service = getService(envOf(L), "MaterialService");
        const bool found = std::any_of(service->children.begin(), service->children.end(), [&](const InstanceRef& child) {
            return child->isA("MaterialVariant") && child->name == variant && enumNumber(*child, "BaseMaterial") == args.item(2)->value;
        });
        if (!found)
            raiseError(L, "MaterialVariant '" + variant + "' not found for the specified base material");
    }
    const Color3 c = args.get<Color3>(4);
    terrain(L).slots[index] = {args.item(2), variant, {asByte(c.r), asByte(c.g), asByte(c.b)}};
    return 0;
}

int resetMaterialSlot(lua_State* L) {
    Args args(L);
    const int index = slotIndex(L, args);
    if (index <= kWater)
        raiseError(L, "Air and water slots cannot be reset");
    terrain(L).slots[index] = {};
    return 0;
}

// made by Prostone - leakd.fr
}

InstanceRef terrainOf(Env& env) {
    InstanceRef world = getService(env, "Workspace");
    return world ? world->findFirstChildOfClass("Terrain") : nullptr;
}

uint64_t terrainRevision(const InstanceRef& terrain) {
    return terrain && terrain->state ? stateOf<TerrainData>(terrain).grid.revision : 0;
}

namespace {

Box cellsOf(const Vector3& low, const Vector3& high, double margin) {
    const float from[3] = {low.x, low.y, low.z}, to[3] = {high.x, high.y, high.z};
    Box box;
    double volume = 1;
    for (int i = 0; i < 3; ++i) {
        if (!(from[i] <= to[i]))
            return {};
        box.low[i] = cellAt(double(from[i]) - margin);
        box.high[i] = cellAt(double(to[i]) + margin) + 1;
        volume *= box.high[i] - box.low[i];
    }
    return volume > 64 * 64 * 64 ? Box{} : clip(box, kWorld);
}

using Axis = float Vector3::*;
constexpr Axis kAxes[3] = {&Vector3::x, &Vector3::y, &Vector3::z};

template <class Piece, class Like>
void join(std::vector<Piece>& pieces, size_t first, Like like) {
    for (Axis along : {&Vector3::x, &Vector3::z, &Vector3::y}) {
        auto section = [&](const Piece& p) {
            std::array<float, 4> out{};
            int n = 0;
            for (Axis axis : kAxes)
                if (axis != along)
                    out[n++] = p.low.*axis, out[n++] = p.high.*axis;
            return std::make_tuple(like(p), out);
        };
        std::sort(pieces.begin() + ptrdiff_t(first), pieces.end(), [&](const Piece& p, const Piece& q) {
            const auto sp = section(p), sq = section(q);
            return sp != sq ? sp < sq : p.low.*along < q.low.*along;
        });
        size_t kept = first;
        for (size_t i = first; i < pieces.size(); ++i) {
            if (i > first && section(pieces[kept - 1]) == section(pieces[i]) && pieces[kept - 1].high.*along >= pieces[i].low.*along)
                pieces[kept - 1].high.*along = std::max(pieces[kept - 1].high.*along, pieces[i].high.*along);
            else
                pieces[kept++] = pieces[i];
        }
        pieces.resize(kept);
    }
}

// LeakD Env Logger
}

void terrainSurface(Env& env, const InstanceRef& terrain, const Vector3& low, const Vector3& high, std::vector<geometry::Surface>& out) {
    if (!terrainRevision(terrain))
        return;
    const TerrainData& data = stateOf<TerrainData>(terrain);
    const Box box = cellsOf(low, high, 2.01);
    if (box.empty())
        return;
    const Int3 base{box.low[0] - 2, box.low[1] - 2, box.low[2] - 2};
    const Int3 size{box.high[0] - box.low[0] + 4, box.high[1] - box.low[1] + 4, box.high[2] - box.low[2] + 4};
    auto index = [&](const Int3& c) {
        return (size_t(c[0] - base[0]) * size_t(size[1]) + size_t(c[1] - base[1])) * size_t(size[2]) + size_t(c[2] - base[2]);
    };
    std::vector<float> filled;
    std::vector<uint8_t> slots;
    std::vector<Int3> solid;
    data.grid.visitMet({base, {base[0] + size[0], base[1] + size[1], base[2] + size[2]}}, env.scheduler->time(), [&](const Int3& c, const Cell& cell) {
        if (!cell.slot)
            return;
        if (filled.empty()) {
            filled.assign(size_t(size[0]) * size_t(size[1]) * size_t(size[2]), 0.0f);
            slots.assign(filled.size(), 0);
        }
        filled[index(c)] = float(cell.level()) / 256;
        slots[index(c)] = cell.slot;
        if (box.holds(c))
            solid.push_back(c);
    });
    if (solid.empty())
        return;
    std::unordered_map<size_t, Vector3> known;
    auto vertex = [&](const Int3& c) {
        auto [it, added] = known.try_emplace(index(c));
        if (!added)
            return it->second;
        double sum[3] = {0, 0, 0};
        int count = 0;
        for (int i = 0; i < 8; ++i) {
            const Int3 cell{c[0] - (i & 1), c[1] - (i >> 1 & 1), c[2] - (i >> 2 & 1)};
            const float occupancy = filled[index(cell)];
            if (!(occupancy > 0))
                continue;
            for (int axis = 0; axis < 3; ++axis) {
                Int3 other = cell;
                const int step = cell[axis] == c[axis] ? -1 : 1;
                other[axis] += step;
                if (filled[index(other)] > 0)
                    continue;
                for (int k = 0; k < 3; ++k)
                    sum[k] += cell[k] * 4.0 + 2 + (k == axis ? step * 4.0 * occupancy : 0);
                ++count;
            }
        }
        if (count)
            it->second = {float(sum[0] / count), float(sum[1] / count), float(sum[2] / count)};
        return it->second;
    };
    std::vector<geometry::Surface> plates;
    for (const Int3& c : solid) {
        const uint8_t slot = slots[index(c)];
        const api::EnumItem* material = data.slots[slot].base;
        if (!material)
            material = std::get<EnumValue>(enumValue("Material", kMaterials[slot < kBuiltIn ? slot : kGrass].name)).item;
        for (int axis = 0; axis < 3; ++axis)
            for (int step : {-1, 1}) {
                Int3 other = c;
                other[axis] += step;
                if (filled[index(other)] > 0)
                    continue;
                const int u = (axis + 1) % 3, v = (axis + 2) % 3;
                Vector3 corner[4];
                for (int i = 0; i < 4; ++i) {
                    Int3 at = c;
                    at[axis] += step > 0;
                    at[u] += i & 1;
                    at[v] += i >> 1;
                    corner[i] = vertex(at);
                }
                const Axis ax = kAxes[axis], au = kAxes[u], av = kAxes[v];
                const float level = corner[0].*ax;
                if (corner[1].*ax == level && corner[2].*ax == level && corner[3].*ax == level && corner[0].*au == corner[2].*au &&
                    corner[1].*au == corner[3].*au && corner[0].*av == corner[1].*av && corner[2].*av == corner[3].*av) {
                    geometry::Surface plate;
                    plate.flat = true;
                    plate.normal.*ax = float(step);
                    plate.low = corner[0];
                    plate.high = corner[3];
                    plate.material = material;
                    if (plate.low.*au < plate.high.*au && plate.low.*av < plate.high.*av)
                        plates.push_back(plate);
                    continue;
                }
                for (const auto& [i, j, k] : {std::array{0, 1, 2}, std::array{1, 3, 2}}) {
                    geometry::Surface piece;
                    piece.a = corner[i];
                    piece.b = corner[step > 0 ? j : k];
                    piece.c = corner[step > 0 ? k : j];
                    const Vector3 across = math::cross(math::sub(piece.b, piece.a), math::sub(piece.c, piece.a));
                    const float area = math::magnitude(across);
                    if (!(area > 1e-5f))
                        continue;
                    piece.normal = math::scale(across, 1 / area);
                    piece.low = {std::min({piece.a.x, piece.b.x, piece.c.x}), std::min({piece.a.y, piece.b.y, piece.c.y}),
                        std::min({piece.a.z, piece.b.z, piece.c.z})};
                    piece.high = {std::max({piece.a.x, piece.b.x, piece.c.x}), std::max({piece.a.y, piece.b.y, piece.c.y}),
                        std::max({piece.a.z, piece.b.z, piece.c.z})};
                    piece.material = material;
                    out.push_back(piece);
                }
            }
    }
    join(plates, 0, [](const geometry::Surface& s) { return std::make_tuple(s.material, s.normal.x, s.normal.y, s.normal.z); });
    out.insert(out.end(), plates.begin(), plates.end());
}

// by LeakD
namespace {

float waterTop(const Int3& c, const Cell& cell) { return float(c[1]) * 4 + 4 * float(cell.liquid) / 256; }

}

void terrainWater(const InstanceRef& terrain, const Vector3& low, const Vector3& high, std::vector<WaterBlock>& out) {
    if (!terrainRevision(terrain))
        return;
    const size_t first = out.size();
    stateOf<TerrainData>(terrain).grid.visit(cellsOf(low, high, 0), [&](const Int3& c, const Cell& cell) {
        if (cell.liquid)
            out.push_back({{float(c[0]) * 4, float(c[1]) * 4, float(c[2]) * 4}, {float(c[0]) * 4 + 4, waterTop(c, cell), float(c[2]) * 4 + 4}});
    });
    join(out, first, [](const WaterBlock&) { return 0; });
}

bool waterAt(const InstanceRef& terrain, const Vector3& point) {
    if (!terrainRevision(terrain) || !std::isfinite(point.x + point.y + point.z))
        return false;
    const Int3 c{cellAt(point.x), cellAt(point.y), cellAt(point.z)};
    const Cell cell = stateOf<TerrainData>(terrain).grid.at(c);
    return cell.liquid && point.y <= waterTop(c, cell);
}

float waterDepth(const InstanceRef& terrain, float x, float z, float low, float high) {
    if (!terrainRevision(terrain) || !std::isfinite(x + z + low + high) || !(high > low))
        return 0;
    const Grid& grid = stateOf<TerrainData>(terrain).grid;
    Int3 c{cellAt(x), cellAt(low), cellAt(z)};
    const int last = std::min(cellAt(high), c[1] + 1024);
    float depth = 0;
    for (; c[1] <= last; ++c[1])
        if (const Cell cell = grid.at(c); cell.liquid)
            depth += std::max(0.0f, std::min(high, waterTop(c, cell)) - std::max(low, float(c[1]) * 4));
    return depth;
}

void openVoxels() {
    const std::pair<const char*, lua_CFunction> methods[] = {{"FillBlock", fillBlock}, {"FillWedge", fillWedge},
        {"FillBall", fillBall}, {"FillCylinder", fillCylinder}, {"FillRegion", fillRegion}, {"ReplaceMaterial", replaceMaterial},
        {"ReadVoxels", readVoxels}, {"WriteVoxels", writeVoxels}, {"ReadVoxelChannels", readVoxelChannels},
        {"WriteVoxelChannels", writeVoxelChannels}, {"WorldToCellPreferSolid", worldToCellPrefer<true>},
        {"WorldToCellPreferEmpty", worldToCellPrefer<false>}, {"CountCells", countCells}, {"Clear", clearTerrain},
        {"GetCell", getCell}, {"GetWaterCell", getWaterCell}, {"SetCell", setCell}, {"SetCells", setCells},
        {"SetWaterCell", setWaterCell}, {"AutowedgeCell", autowedgeCell}, {"AutowedgeCells", autowedgeCells},
        {"CopyRegion", copyRegion}, {"PasteRegion", pasteRegion}, {"GetMaterialColor", getMaterialColor},
        {"SetMaterialColor", setMaterialColor}, {"GetMaterialSlot", getMaterialSlot}, {"SetMaterialSlot", setMaterialSlot},
        {"ResetMaterialSlot", resetMaterialSlot}, {"ClearVoxelsAsync_beta", notEnabled}, {"IterateVoxelsAsync_beta", notEnabled},
        {"ModifyVoxelsAsync_beta", notEnabled}, {"ReadVoxelsAsync_beta", notEnabled}, {"WriteVoxelsAsync_beta", notEnabled}};
    for (const auto& [name, fn] : methods)
        registerMethod("Terrain", name, fn);
    registerProperty(
        "Terrain", "MaxExtents",
        [](lua_State* L, const InstanceRef&) { dt::push(L, Region3int16{{-kReach, -kReach, -kReach}, {kReach, kReach, kReach}}); }, nullptr);
    registerProperty(
        "Terrain", "Size", [](lua_State* L, const InstanceRef&) { dt::push(L, Vector3{2044, 252, 2044}); }, nullptr);
    registerProperty(
        "TerrainRegion", "SizeInCells",
        [](lua_State* L, const InstanceRef& region) { dt::push(L, vector(stateOf<RegionData>(region).size)); }, nullptr);
    registerStateCopy("TerrainRegion", copyState<RegionData>);
}

// Discord: prostone_hel - leakd.fr
}
