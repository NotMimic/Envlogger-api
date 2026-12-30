// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/geometry.h"
#include "engine/services/media.h"
#include "engine/services/solid.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <random>

namespace rbx::services {
namespace {

namespace math = dt::math;
using solid::Pieces;
using solid::Solid;
using solid::Vec;

constexpr double kOperationTime = 0.03;
constexpr size_t kMaxSites = 2000;
constexpr int kPieceCorners = 256;

enum class Collision { Pieces, Hull, Box };

struct PartShape {
    Solid solid;
    Pieces pieces;
    Collision collision = Collision::Pieces;
    Vector3 size;
    MemoryCharge charge;
    mutable geometry::Shape hull;
    mutable Vector3 hullSize{-1, -1, -1};
    mutable geometry::Pieces met;
    mutable Vector3 metSize{-1, -1, -1};
};

Vec vec(const Vector3& v) { return {v.x, v.y, v.z}; }
Vector3 vector(const Vec& v) { return {float(v.x), float(v.y), float(v.z)}; }

solid::Limits limitsOf(lua_State* L) {
    Env& env = envOf(L);
    solid::Limits limits;
    limits.expired = [&env] { return env.expired(); };
    return limits;
}

// Discord: prostone_hel - leakd.fr
size_t bytesOf(const Solid& s) {
    size_t out = 0;
    for (const solid::Face& face : s)
        out += sizeof(face) + face.points.size() * sizeof(Vec);
    return out;
}

size_t bytesOf(const PartShape& shape) {
    size_t out = bytesOf(shape.solid);
    for (const Solid& piece : shape.pieces)
        out += bytesOf(piece);
    return out;
}

const PartShape* shapeStateOf(const Instance& part) {
    return part.isA("TriangleMeshPart") ? static_cast<const PartShape*>(part.state.get()) : nullptr;
}

Solid transformed(Solid s, const std::function<Vec(const Vec&)>& move) {
    for (solid::Face& face : s)
        for (Vec& p : face.points)
            p = move(p);
    return s;
}

std::function<Vec(const Vec&)> stretched(const PartShape& shape, const Vector3& size) {
    const Vec scale{shape.size.x > 0 ? size.x / shape.size.x : 1, shape.size.y > 0 ? size.y / shape.size.y : 1,
        shape.size.z > 0 ? size.z / shape.size.z : 1};
    return [scale](const Vec& p) { return Vec{p.x * scale.x, p.y * scale.y, p.z * scale.z}; };
}

Solid solidOf(const InstanceRef& part) {
    if (const PartShape* shape = shapeStateOf(*part))
        return transformed(shape->solid, stretched(*shape, partSize(*part)));
    const geometry::Shape shape = geometry::shapeOf(*part);
    if (shape.kind == geometry::Kind::Ball)
        return solid::ball(shape.radius);
    if (shape.kind == geometry::Kind::Cylinder)
        return solid::cylinder(shape.half.x * 2, shape.radius);
    Solid out;
    for (const geometry::Poly::Face& face : shape.poly.faces) {
        solid::Face side;
        side.id = uint32_t(out.size());
        for (uint8_t at : face.loop)
            side.points.push_back(vec(shape.poly.vertices[at]));
        out.push_back(std::move(side));
    }
    return out;
}

// by LeakD - leakd.fr
Pieces piecesOf(const InstanceRef& part, bool precise = false) {
    if (const PartShape* shape = shapeStateOf(*part)) {
        Pieces out;
        for (const Solid& piece : shape->pieces)
            out.push_back(transformed(piece, stretched(*shape, partSize(*part))));
        return out;
    }
    const geometry::Shape shape = geometry::shapeOf(*part, false);
    if (shape.kind == geometry::Kind::Cylinder)
        return {solid::evenCylinder(shape.half.x * 2, shape.radius)};
    if (shape.kind == geometry::Kind::Ball && !precise)
        return {solid::evenBall(shape.radius)};
    return {solidOf(part)};
}

Vec toWorld(const CFrame& f, const Vec& p) {
    return {f.position.x + f.r[0] * p.x + f.r[1] * p.y + f.r[2] * p.z, f.position.y + f.r[3] * p.x + f.r[4] * p.y + f.r[5] * p.z,
        f.position.z + f.r[6] * p.x + f.r[7] * p.y + f.r[8] * p.z};
}

Vec toLocal(const CFrame& f, const Vec& p) {
    const Vec d = p - vec(f.position);
    return {f.r[0] * d.x + f.r[3] * d.y + f.r[6] * d.z, f.r[1] * d.x + f.r[4] * d.y + f.r[7] * d.z, f.r[2] * d.x + f.r[5] * d.y + f.r[8] * d.z};
}

Solid solidIn(const InstanceRef& part, const CFrame& frame) {
    const CFrame own = partCFrame(*part);
    return transformed(solidOf(part), [&](const Vec& p) { return toLocal(frame, toWorld(own, p)); });
}

Pieces piecesIn(const InstanceRef& part, const CFrame& frame, bool precise) {
    const CFrame own = partCFrame(*part);
    Pieces out;
    for (Solid& piece : piecesOf(part, precise))
        out.push_back(transformed(std::move(piece), [&](const Vec& p) { return toLocal(frame, toWorld(own, p)); }));
    return out;
}

std::vector<Vec> cornersOf(const Pieces& pieces) {
    std::vector<Vec> out;
    for (const Solid& s : pieces)
        for (const solid::Face& face : s)
            out.insert(out.end(), face.points.begin(), face.points.end());
    auto key = [](const Vec& v) { return std::array{v.x, v.y, v.z}; };
    std::sort(out.begin(), out.end(), [&](const Vec& a, const Vec& b) { return key(a) < key(b); });
    out.erase(std::unique(out.begin(), out.end(), [&](const Vec& a, const Vec& b) { return key(a) == key(b); }), out.end());
    return out;
}

// leakd.fr
struct Options {
    MeshPartOptions fidelity;
    bool splitApart = true;
};

std::vector<Vec> outermost(std::vector<Vec> corners, int most, const Vector3& size) {
    if (corners.size() <= size_t(most))
        return corners;
    std::vector<Vec> chosen;
    for (int i = 0; i < most; ++i) {
        const double y = 1 - (2 * i + 1.0) / most, ring = std::sqrt(1 - y * y), turn = i * 2.399963229728653;
        const Vec along{ring * std::cos(turn) / std::max(size.x, 1e-3f), y / std::max(size.y, 1e-3f), ring * std::sin(turn) / std::max(size.z, 1e-3f)};
        const Vec* best = &corners.front();
        for (const Vec& p : corners)
            if (solid::dot(along, p) > solid::dot(along, *best))
                best = &p;
        chosen.push_back(*best);
    }
    return chosen;
}

struct Made {
    solid::Body body;
    Pieces pieces;
};

std::vector<Made> madeOf(const Solid& whole, const Pieces& pieces, bool apart, const solid::Limits& limits) {
    std::vector<Made> made;
    for (solid::Body& body : solid::bodies(whole, apart, limits))
        made.push_back({std::move(body), {}});
    for (const Solid& piece : pieces) {
        size_t owner = 0;
        const Vec middle = solid::middleOf(piece);
        for (size_t i = 0; i < made.size() && made.size() > 1; ++i)
            if (solid::inside(made[i].body.solid, middle)) {
                owner = i;
                break;
            }
        if (owner < made.size())
            made[owner].pieces.push_back(piece);
    }
    for (Made& m : made)
        if (m.pieces.empty())
            m.pieces.push_back(solid::hull(outermost(cornersOf(Pieces{m.body.solid}), kPieceCorners, vector(m.body.high - m.body.low)), limits));
    return made;
}

// by Prostone
void setShape(lua_State* L, const InstanceRef& part, Made made, const MeshPartOptions& options) {
    solid::Body& body = made.body;
    auto shape = std::make_shared<PartShape>();
    shape->pieces = std::move(made.pieces);
    const Vec extent = body.high - body.low, middle = (body.low + body.high) * 0.5;
    auto side = [](double v) { return float(std::clamp(v, 0.001, 2048.0)); };
    shape->size = {side(extent.x), side(extent.y), side(extent.z)};
    shape->solid = std::move(body.solid);
    shape->charge.set(L, bytesOf(*shape));
    auto& p = part->properties;
    p["Size"] = shape->size;
    p["MeshSize"] = shape->size;
    p["InitialSize"] = shape->size;
    p["UnscaledVolume"] = body.volume;
    p["UnscaledCofm"] = vector(body.centroid);
    if (part->isA("PartOperation"))
        p["TriangleCount"] = double(body.triangles);
    const bool centred = std::fabs(middle.x) + std::fabs(middle.y) + std::fabs(middle.z) < 1e-4;
    const std::string_view collision = options.collision ? options.collision->name : "Default";
    shape->collision = collision == "Box" ? Collision::Box : collision == "Hull" ? Collision::Hull : Collision::Pieces;
    p["CollisionFidelity"] = enumValue("CollisionFidelity", collision == "Box" && !centred ? "Hull" : std::string(collision).c_str());
    p["RenderFidelity"] = enumValue("RenderFidelity", options.render ? options.render->name : "Automatic");
    p["FluidFidelity"] = enumValue("FluidFidelity", options.fluid ? options.fluid->name : "Automatic");
    part->state = std::move(shape);
}

void takeLooks(const Instance& from, const InstanceRef& to) {
    for (const char* name : {"Color", "Material", "Anchored", "Transparency", "CanCollide", "CFrame", "Reflectance", "CustomPhysicalProperties",
             "MaterialVariant", "AudioCanCollide"})
        to->properties[name] = getProperty(from, name);
}

InstanceRef makePart(lua_State* L, const char* className, const Instance& main, Made made, const MeshPartOptions& options) {
    InstanceRef out = createInstance(envOf(L), className);
    takeLooks(main, out);
    setShape(L, out, std::move(made), options);
    return out;
}

[[noreturn]] void tooComplex(lua_State* L) {
    raiseError(L, "CSG: the operation is too complex");
}

template <class Work>
auto limited(lua_State* L, Work work) {
    const solid::Limits limits = limitsOf(L);
    bool failed = false;
    decltype(work(limits)) out;
    try {
        out = work(limits);
    } catch (const solid::TooComplex&) {
        failed = true;
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    if (failed)
        tooComplex(L);
    return out;
}

// made by Prostone - leakd.fr
Options readOptions(lua_State* L, int idx) {
    Options out;
    if (!lua_istable(L, idx))
        return out;
    for (int it = 0; (it = lua_rawiter(L, idx, it)) >= 0; lua_pop(L, 2)) {
        const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        if (key == "SplitApart") {
            if (!lua_isboolean(L, -1))
                raiseError(L, "argument for Key 'SplitApart' needs to be a boolean");
            out.splitApart = lua_toboolean(L, -1) != 0;
            continue;
        }
        const api::EnumItem** slot = key == "CollisionFidelity" ? &out.fidelity.collision
                                     : key == "RenderFidelity"  ? &out.fidelity.render
                                     : key == "FluidFidelity"   ? &out.fidelity.fluid
                                                                : nullptr;
        if (!slot)
            raiseError(L, "Key '" + key + "' is not a valid member of CSGOptions");
        std::optional<Variant> value = dt::toVariant(L, -1);
        const EnumValue* e = value ? std::get_if<EnumValue>(&*value) : nullptr;
        if (!e || e->type != api::findEnum(key))
            raiseError(L, "argument for Key '" + key + "' needs to be a Enum." + key);
        *slot = e->item;
    }
    return out;
}

void requirePart(lua_State* L, const InstanceRef& part) {
    if (!part || !part->isA("BasePart") || part->isA("Terrain") || part->isA("TrussPart"))
        raiseError(L, "CSG: One of the primitives was of unknown type (error -4)");
}

InstanceRef mainPart(lua_State* L, const Args& args) {
    InstanceRef part = args.object(1);
    if (!part)
        missingArgument(L, 1);
    requirePart(L, part);
    return part;
}

std::vector<InstanceRef> partsAt(lua_State* L, int idx) {
    std::vector<InstanceRef> out;
    if (!lua_istable(L, idx))
        castError(L, idx, "Array");
    for (int i = 1, n = lua_objlen(L, idx); i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        InstanceRef part = toInstance(L, -1);
        if (!part)
            raiseError(L, "Unable to cast value to Object");
        out.push_back(std::move(part));
        lua_pop(L, 1);
    }
    return out;
}

// LeakD Env Logger
template <solid::Operation Op>
int operate(lua_State* L) {
    Args args(L);
    std::vector<InstanceRef> others = partsAt(L, Args::at(2));
    const Options options = readOptions(L, Args::at(3));
    InstanceRef main = mainPart(L, args);
    bool meshes = main->isA("MeshPart");
    for (const InstanceRef& part : others) {
        requirePart(L, part);
        meshes |= part->isA("MeshPart");
    }
    const CFrame frame = partCFrame(*main);
    const api::EnumItem* collision = options.fidelity.collision;
    const bool precise = collision && collision->name == std::string_view("PreciseConvexDecomposition");
    std::vector<Made> made = limited(L, [&](const solid::Limits& limits) {
        Solid result = solidOf(main);
        Pieces pieces = piecesOf(main, precise), taken;
        for (const InstanceRef& part : others)
            for (Solid& piece : piecesIn(part, frame, precise))
                taken.push_back(std::move(piece));
        if (Op == solid::Operation::Intersect && others.size() > 1) {
            Solid together;
            for (const InstanceRef& part : others)
                together = solid::combine(solid::Operation::Union, together, solidIn(part, frame), limits);
            result = solid::combine(Op, result, together, limits);
        } else {
            for (const InstanceRef& part : others)
                result = solid::combine(Op, result, solidIn(part, frame), limits);
        }
        if (Op == solid::Operation::Union && pieces.size() + taken.size() <= solid::kMostPieces)
            pieces.insert(pieces.end(), taken.begin(), taken.end());
        else if (Op == solid::Operation::Intersect && !others.empty())
            pieces = solid::common(pieces, taken, limits);
        else if (Op == solid::Operation::Subtract)
            for (const Solid& piece : taken)
                pieces = solid::without(pieces, piece, limits);
        return madeOf(result, pieces, options.splitApart, limits);
    });
    std::vector<InstanceRef> parts;
    for (Made& one : made)
        parts.push_back(makePart(L, meshes ? "MeshPart" : "PartOperation", *main, std::move(one), options.fidelity));
    pushInstances(L, parts);
    return yieldWith(L, kOperationTime, 1);
}

// by LeakD
int partOperation(lua_State* L) {
    Args args(L);
    Env& env = envOf(L);
    std::vector<InstanceRef> parts = partsAt(L, Args::at(1));
    parts.push_back(self(L));
    if (std::none_of(parts.begin(), parts.end(), [&](const InstanceRef& p) { return p->isDescendantOf(env.game.get()); }))
        raiseError(L, "CSG API requires at least one object to be linked to a DataModel");
    raiseError(L, "CSG API can only be called from the Server.");
}

int sweepPart(lua_State* L) {
    Args args(L);
    const Options options = readOptions(L, Args::at(3));
    InstanceRef main = mainPart(L, args);
    std::vector<CFrame> frames;
    for (int i = 1, n = lua_objlen(L, Args::at(2)); i <= n; ++i) {
        lua_rawgeti(L, Args::at(2), i);
        const std::optional<Variant> frame = dt::toVariant(L, -1);
        if (!frame || !std::holds_alternative<CFrame>(*frame))
            raiseError(L, "GeometryService:SweepPartAsync: CFrames contains a non-CFrame value.");
        frames.push_back(std::get<CFrame>(*frame));
        lua_pop(L, 1);
    }
    if (frames.empty())
        raiseError(L, "GeometryService:SweepPartAsync: at least one CFrame is needed");
    const CFrame origin = partCFrame(*main);
    std::vector<Made> made = limited(L, [&](const solid::Limits& limits) {
        const std::vector<Vec> corners = cornersOf(Pieces{solidOf(main)});
        Solid result;
        Pieces pieces;
        for (size_t i = 0; i < std::max<size_t>(1, frames.size() - 1); ++i) {
            std::vector<Vec> points;
            for (size_t k = i; k < std::min(i + 2, frames.size()); ++k)
                for (const Vec& p : corners)
                    points.push_back(toLocal(origin, toWorld(frames[k], p)));
            Solid step = solid::hull(points, limits);
            result = solid::combine(solid::Operation::Union, result, step, limits);
            if (pieces.size() < solid::kMostPieces)
                pieces.push_back(std::move(step));
        }
        return madeOf(result, pieces, false, limits);
    });
    if (made.empty())
        raiseError(L, "GeometryService:SweepPartAsync: the result is empty");
    pushInstance(L, makePart(L, "MeshPart", *main, std::move(made[0]), options.fidelity));
    return yieldWith(L, kOperationTime, 1);
}

// Discord: prostone_hel - leakd.fr
struct Site {
    Vec at;
    size_t group;
};

int fragment(lua_State* L) {
    Args args(L);
    const Options options = readOptions(L, Args::at(3));
    InstanceRef main = mainPart(L, args);
    const CFrame frame = partCFrame(*main);
    std::vector<Site> sites;
    const int groups = lua_objlen(L, Args::at(2));
    auto add = [&](int idx, size_t group) {
        const std::optional<Variant> site = dt::toVariant(L, idx);
        if (!site || !std::holds_alternative<Vector3>(*site))
            raiseError(L, "GeometryService:FragmentAsync: `sites` contains a non-Vector3 value.");
        const Vector3 at = std::get<Vector3>(*site);
        if (std::isfinite(at.x + at.y + at.z))
            sites.push_back({toLocal(frame, vec(at)), group});
        if (sites.size() > kMaxSites)
            tooComplex(L);
    };
    for (int i = 1; i <= groups; ++i) {
        lua_rawgeti(L, Args::at(2), i);
        if (lua_istable(L, -1)) {
            for (int k = 1, n = lua_objlen(L, -1); k <= n; ++k) {
                lua_rawgeti(L, -1, k);
                add(lua_gettop(L), size_t(i));
                lua_pop(L, 1);
            }
        } else {
            add(lua_gettop(L), size_t(i));
        }
        lua_pop(L, 1);
    }
    using Fragment = std::pair<size_t, Made>;
    std::vector<Fragment> made = limited(L, [&](const solid::Limits& limits) {
        const Solid whole = solidOf(main);
        const Pieces all = piecesOf(main);
        std::vector<Fragment> out;
        for (size_t i = 0; i < sites.size();) {
            const size_t group = sites[i].group;
            Solid piece;
            Pieces pieces;
            for (; i < sites.size() && sites[i].group == group; ++i) {
                Solid cell = whole;
                Pieces parts = all;
                for (size_t k = 0; k < sites.size() && !cell.empty(); ++k) {
                    if (sites[k].group == group)
                        continue;
                    const Vec away = sites[k].at - sites[i].at;
                    const double distance = std::sqrt(solid::dot(away, away));
                    if (distance > 1e-6) {
                        const Vec normal = away * (1 / distance);
                        const double border = solid::dot(normal, (sites[i].at + sites[k].at) * 0.5);
                        cell = solid::behind(cell, normal, border, limits);
                        Solid beyond, near;
                        for (Solid& part : parts) {
                            solid::split(part, normal, border, beyond, near);
                            part = near;
                        }
                        std::erase_if(parts, [](const Solid& part) { return part.empty(); });
                    }
                }
                piece = solid::combine(solid::Operation::Union, piece, cell, limits);
                if (pieces.size() + parts.size() <= solid::kMostPieces)
                    pieces.insert(pieces.end(), parts.begin(), parts.end());
            }
            for (Made& one : madeOf(piece, pieces, options.splitApart, limits))
                out.emplace_back(group, std::move(one));
        }
        return out;
    });
    lua_createtable(L, int(made.size()), 0);
    for (size_t i = 0; i < made.size(); ++i) {
        lua_newtable(L);
        setField(L, "Index", double(made[i].first));
        setField(L, "Instance", makePart(L, "MeshPart", *main, std::move(made[i].second), options.fidelity));
        lua_rawseti(L, -2, int(i + 1));
    }
    return yieldWith(L, kOperationTime, 1);
}

// by LeakD - leakd.fr
struct SiteRandom {
    std::minstd_rand random{20'240'501};
};

int fragmentSites(lua_State* L) {
    Args args(L);
    InstanceRef part = mainPart(L, args);
    const int table = Args::at(2);
    if (lua_istable(L, table))
        for (int it = 0; (it = lua_rawiter(L, table, it)) >= 0; lua_pop(L, 2)) {
            const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
            if (key != "SiteSpacing" && key != "Origin" && key != "Radius")
                raiseError(L, "Key '" + key + "' is not a valid option.");
            const bool right = key == "Origin" ? lua_isvector(L, -1) : lua_isboolean(L, -1) || lua_isnumber(L, -1);
            if (!right)
                raiseError(L, "Argument for Key '" + key + "' needs to be a " + (key == "Origin" ? "Vector3" : "number"));
        }
    std::optional<Variant> spacing = option(L, table, "SiteSpacing", {api::TypeCategory::Primitive, "double"});
    std::optional<Variant> origin = option(L, table, "Origin", {api::TypeCategory::DataType, "Vector3"});
    std::optional<Variant> radius = option(L, table, "Radius", {api::TypeCategory::Primitive, "double"});
    if (!origin != !radius)
        raiseError(L, "GeometryService:GenerateFragmentSites: Either both origin and radius should be provided, or neither.");
    const Vector3 size = partSize(*part);
    const CFrame frame = partCFrame(*part);
    double step = spacing ? std::get<double>(*spacing) : (double(size.x) + size.y + size.z) / 6;
    if (!(step > 0) || !std::isfinite(step))
        raiseError(L, "GeometryService:GenerateFragmentSites: SiteSpacing must be positive.");
    const double extents[3] = {size.x, size.y, size.z};
    int count[3];
    auto fit = [&] {
        double total = 1;
        for (int i = 0; i < 3; ++i) {
            const double n = std::ceil(extents[i] / step - 1e-6) + (origin ? 1 : 0);
            count[i] = int(std::clamp(n, 1.0, 1e6));
            total *= count[i];
        }
        return total <= double(kMaxSites);
    };
    while (!fit())
        step *= 1.25;
    std::minstd_rand& random = stateOf<SiteRandom>(self(L)).random;
    std::uniform_real_distribution<double> jitter(-0.5, 0.5);
    std::vector<Vec> inside, outside;
    for (int x = 0; x < count[0]; ++x)
        for (int y = 0; y < count[1]; ++y)
            for (int z = 0; z < count[2]; ++z) {
                const int cell[3] = {x, y, z};
                double p[3];
                for (int i = 0; i < 3; ++i)
                    p[i] = (cell[i] - (count[i] - 1) / 2.0 + jitter(random)) * (origin ? step : extents[i] / count[i]);
                const Vec at = toWorld(frame, {p[0], p[1], p[2]});
                bool near = true;
                if (origin) {
                    const Vec d = at - vec(std::get<Vector3>(*origin));
                    near = solid::dot(d, d) <= std::get<double>(*radius) * std::get<double>(*radius);
                }
                (near ? inside : outside).push_back(at);
            }
    auto push = [&](const std::vector<Vec>& list, int n) {
        for (const Vec& p : list) {
            dt::push(L, vector(p));
            lua_rawseti(L, -2, ++n);
        }
    };
    lua_newtable(L);
    if (origin) {
        lua_newtable(L);
        push(outside, 0);
        lua_rawseti(L, -2, 1);
    }
    push(inside, origin ? 1 : 0);
    return 1;
}

// leakd.fr
double distanceTo(const Solid& s, const Vec& p) {
    double best = HUGE_VAL;
    for (const solid::Face& face : s)
        for (size_t i = 1; i + 1 < face.points.size(); ++i) {
            const Vec &a = face.points[0], &b = face.points[i], &c = face.points[i + 1];
            const Vector3 w = closestWeights(vector(p), vector(a), vector(b), vector(c));
            const Vec d = a * w.x + b * w.y + c * w.z - p;
            best = std::min(best, std::sqrt(solid::dot(d, d)));
        }
    return best;
}

bool near(const Solid& a, const Solid& b) {
    auto box = [](const Solid& s) {
        std::array<double, 6> out{HUGE_VAL, HUGE_VAL, HUGE_VAL, -HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
        for (const solid::Face& face : s)
            for (const Vec& p : face.points) {
                const double at[3] = {p.x, p.y, p.z};
                for (int i = 0; i < 3; ++i) {
                    out[i] = std::min(out[i], at[i]);
                    out[i + 3] = std::max(out[i + 3], at[i]);
                }
            }
        return out;
    };
    const auto x = box(a), y = box(b);
    for (int i = 0; i < 3; ++i)
        if (x[i] > y[i + 3] + 0.05 || y[i] > x[i + 3] + 0.05)
            return false;
    return true;
}

int constraintsToPreserve(lua_State* L) {
    Args args(L);
    InstanceRef source = mainPart(L, args);
    std::vector<InstanceRef> parts = partsAt(L, Args::at(2));
    const int table = Args::at(3);
    std::optional<Variant> given = option(L, table, "tolerance", {api::TypeCategory::Primitive, "double"});
    std::optional<Variant> drop = option(L, table, "dropAttachmentsWithoutConstraints", {api::TypeCategory::Primitive, "bool"});
    const api::EnumItem* welds = enumOption(L, table, "weldConstraintPreserve", "WeldConstraintPreserve");
    const double tolerance = given ? std::get<double>(*given) : 0.1;
    const bool dropLoose = !drop || std::get<bool>(*drop);
    for (const InstanceRef& part : parts)
        requirePart(L, part);
    Env& env = envOf(L);

// by Prostone
    const Solid before = solidOf(source);
    const CFrame frame = partCFrame(*source);
    std::vector<Solid> after;
    for (const InstanceRef& part : parts)
        after.push_back(solidIn(part, frame));
    auto holder = [&](const Vec& p) -> InstanceRef {
        const double was = distanceTo(before, p);
        InstanceRef best;
        double least = tolerance;
        for (size_t i = 0; i < parts.size() && !env.expired(); ++i)
            if (const double moved = std::fabs(distanceTo(after[i], p) - was); moved <= least) {
                least = moved;
                best = parts[i];
            }
        return best;
    };
    int n = 0;
    lua_newtable(L);
    auto entry = [&](std::initializer_list<std::pair<const char*, InstanceRef>> fields) {
        lua_newtable(L);
        for (const auto& [name, object] : fields)
            if (object)
                setField(L, name, object);
        lua_rawseti(L, -2, ++n);
    };
    InstanceRef world = getService(env, "Workspace");
    std::vector<InstanceRef> joints;
    for (const std::weak_ptr<Instance>& weak : env.instances)
        if (InstanceRef i = weak.lock(); i && i->isDescendantOf(world.get()) && (i->isA("Constraint") || i->isA("WeldConstraint") || i->isA("NoCollisionConstraint")))
            joints.push_back(i);
    for (const InstanceRef& child : std::vector<InstanceRef>(source->children)) {
        if (!child->isA("Attachment"))
            continue;
        InstanceRef to = holder(vec(cframeOf(*child, "CFrame").position));
        bool used = false;
        for (const InstanceRef& c : joints)
            if (c->isA("Constraint") && (link(*c, "Attachment0") == child || link(*c, "Attachment1") == child)) {
                used = true;
                entry({{"Attachment", child}, {"AttachmentParent", to}, {"Constraint", c}, {"ConstraintParent", to}});
            }
        if (!used && !dropLoose)
            entry({{"Attachment", child}, {"AttachmentParent", to}});
    }
    const std::string_view weldMode = welds ? welds->name : "All";
    std::stable_partition(joints.begin(), joints.end(), [](const InstanceRef& j) { return j->isA("NoCollisionConstraint"); });
    for (const InstanceRef& joint : joints) {
        const bool weld = joint->isA("WeldConstraint");
        if ((!weld && !joint->isA("NoCollisionConstraint")) || (weld && weldMode == "None"))
            continue;
        InstanceRef part0 = link(*joint, "Part0"), part1 = link(*joint, "Part1");
        if (part0 != source && part1 != source)
            continue;
        const InstanceRef& other = part0 == source ? part1 : part0;
        const int listed = n;
        for (size_t i = 0; i < parts.size(); ++i) {
            const InstanceRef& part = parts[i];
            const InstanceRef a = part0 == source ? part : part0, b = part1 == source ? part : part1;
            if (weld && weldMode == "Touching" && other && other->isA("BasePart") && !near(after[i], solidIn(other, frame)))
                continue;
            if (weld)
                entry({{"WeldConstraint", joint}, {"WeldConstraintParent", part}, {"WeldConstraintPart0", a}, {"WeldConstraintPart1", b}});
            else
                entry({{"NoCollisionConstraint", joint}, {"NoCollisionParent", part}, {"NoCollisionPart0", a}, {"NoCollisionPart1", b}});
        }
        if (n == listed && weld)
            entry({{"WeldConstraint", joint}, {"WeldConstraintPart0", part0}, {"WeldConstraintPart1", part1}});
    }
    return 1;
}

// made by Prostone - leakd.fr
int notReleased(lua_State* L) { raiseError(L, "GeometryService:SplitApartAsync: This API is not yet released!"); }
int notAvailable(lua_State* L) { raiseError(L, "GeometryService:BakeToMeshAsync: This API is not available yet"); }

int negate(lua_State* L) {
    Args args(L);
    for (const InstanceRef& part : partsAt(L, Args::at(1)))
        requirePart(L, part);
    raiseError(L, "serialize has been removed from the client");
}

int separate(lua_State* L) {
    Args args(L);
    for (const InstanceRef& part : partsAt(L, Args::at(1)))
        requirePart(L, part);
    raiseError(L, "GeometryService:SeparateAsync: Separate failed: Something went wrong. CSG returned error code -6. Please file a bug "
                  "report, preferably with a file containing the problematic object(s).");
}

int substituteGeometry(lua_State* L) {
    Args args(L);
    InstanceRef from = args.object(1);
    if (!from)
        missingArgument(L, 1);
    InstanceRef to = self(L);
    if (!from->isA("PartOperation"))
        return 0;
    copyGeometry(L, *from, to);
    setProperty(L, to, "Size", getProperty(*from, "Size"));
    return 0;
}

}

namespace {

geometry::Shape hullAround(std::vector<Vec> corners, const Vector3& size) {
    corners = outermost(std::move(corners), geometry::kHullVertices, size);
    std::vector<Vector3> vertices;
    std::vector<std::vector<uint8_t>> loops;
    std::vector<Vec> normals;
    auto indexOf = [&](const Vec& p) {
        const Vector3 v = vector(p);
        for (size_t i = 0; i < vertices.size(); ++i)
            if (vertices[i].x == v.x && vertices[i].y == v.y && vertices[i].z == v.z)
                return uint8_t(i);
        vertices.push_back(v);
        return uint8_t(vertices.size() - 1);
    };
    const double scale = std::max({size.x, size.y, size.z, 1e-3f});
    for (const solid::Face& face : solid::hull(corners, solid::Limits{})) {
        Vec normal = solid::cross(face.points[1] - face.points[0], face.points[2] - face.points[0]);
        const double area = std::sqrt(solid::dot(normal, normal));
        if (!(area > 1e-9 * scale * scale))
            continue;
        normal = normal * (1 / area);
        size_t at = 0;
        while (at < loops.size() && !(solid::dot(normals[at], normal) > 1 - 1e-6 &&
                                        std::fabs(solid::dot(normal, face.points[0] - vec(vertices[loops[at][0]]))) < 1e-4 * scale))
            ++at;
        if (at == loops.size()) {
            loops.emplace_back();
            normals.push_back(normal);
        }
        for (const Vec& p : face.points)
            if (const uint8_t i = indexOf(p); std::find(loops[at].begin(), loops[at].end(), i) == loops[at].end())
                loops[at].push_back(i);
    }
    if (loops.size() < 4)
        return geometry::boxShape(size);
    for (size_t f = 0; f < loops.size(); ++f) {
        Vec middle;
        for (uint8_t i : loops[f])
            middle = middle + vec(vertices[i]) * (1.0 / double(loops[f].size()));
        const Vec u = vec(vertices[loops[f][0]]) - middle, v = solid::cross(normals[f], u);
        std::vector<std::pair<double, uint8_t>> turned;
        for (uint8_t i : loops[f])
            turned.emplace_back(std::atan2(solid::dot(vec(vertices[i]) - middle, v), solid::dot(vec(vertices[i]) - middle, u)), i);
        std::sort(turned.begin(), turned.end());
        for (size_t i = 0; i < turned.size(); ++i)
            loops[f][i] = turned[i].second;
    }
    return geometry::hullShape(std::move(vertices), std::move(loops));
}

// LeakD Env Logger
}

const geometry::Shape* geometry::hullOf(const Instance& part) {
    const PartShape* shape = shapeStateOf(part);
    if (!shape || shape->solid.empty())
        return nullptr;
    const Variant fidelity = getProperty(part, "CollisionFidelity");
    if (const EnumValue* e = std::get_if<EnumValue>(&fidelity); e && std::string_view(e->item->name) == "Box")
        return nullptr;
    const Vector3 size = partSize(part);
    if (shape->hullSize.x != size.x || shape->hullSize.y != size.y || shape->hullSize.z != size.z) {
        shape->hull = hullAround(cornersOf(solid::Pieces{transformed(shape->solid, stretched(*shape, size))}), size);
        shape->hullSize = size;
    }
    return &shape->hull;
}

namespace {

geometry::Shape shapeOfPiece(const Solid& piece) {
    geometry::Shape shape;
    shape.kind = geometry::Kind::Hull;
    std::map<std::array<float, 3>, size_t> seen;
    for (const solid::Face& face : piece)
        for (const Vec& p : face.points) {
            const Vector3 v = vector(p);
            if (seen.emplace(std::array{v.x, v.y, v.z}, seen.size()).second)
                shape.poly.vertices.push_back(v);
        }
    return shape;
}

bool isOpen(const Solid& mesh) {
    using Corner = std::array<double, 3>;
    std::map<std::pair<Corner, Corner>, int> edges;
    for (const solid::Face& face : mesh)
        for (size_t i = 0; i < face.points.size(); ++i) {
            const Vec &p = face.points[i], &q = face.points[(i + 1) % face.points.size()];
            const Corner a{p.x, p.y, p.z}, b{q.x, q.y, q.z};
            edges[{a, b}] += 1;
            edges[{b, a}] -= 1;
        }
    return std::any_of(edges.begin(), edges.end(), [](const auto& edge) { return edge.second != 0; });
}

// by LeakD
Pieces pieceAround(const Pieces& pieces, Collision collision) {
    const std::vector<Vec> corners = cornersOf(pieces);
    if (corners.empty())
        return {};
    Vec low = corners.front(), high = corners.front();
    for (const Vec& p : corners) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    if (collision == Collision::Hull)
        return {solid::hull(outermost(corners, kPieceCorners, vector(high - low)), solid::Limits{})};
    std::vector<Vec> box;
    for (int i = 0; i < 8; ++i)
        box.push_back({i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z});
    return {solid::hull(box, solid::Limits{})};
}

}

const geometry::Pieces* geometry::piecesOf(const Instance& part) {
    const PartShape* shape = shapeStateOf(part);
    if (!shape || shape->pieces.empty())
        return nullptr;
    const Vector3 size = partSize(part);
    if (shape->metSize.x != size.x || shape->metSize.y != size.y || shape->metSize.z != size.z) {
        const bool own = shape->collision == Collision::Pieces;
        shape->met = {};
        float low[3] = {HUGE_VALF, HUGE_VALF, HUGE_VALF}, high[3] = {-HUGE_VALF, -HUGE_VALF, -HUGE_VALF};
        for (const Solid& piece : own ? shape->pieces : pieceAround(solid::Pieces{shape->solid}, shape->collision)) {
            shape->met.solids.push_back(transformed(piece, stretched(*shape, size)));
            shape->met.shapes.push_back(shapeOfPiece(shape->met.solids.back()));
            for (const Vector3& v : shape->met.shapes.back().poly.vertices)
                for (int k = 0; k < 3; ++k) {
                    const float at = k == 0 ? v.x : k == 1 ? v.y : v.z;
                    low[k] = std::min(low[k], at);
                    high[k] = std::max(high[k], at);
                }
        }
        shape->met.low = {low[0], low[1], low[2]};
        shape->met.high = {high[0], high[1], high[2]};
        shape->met.boxed = shape->collision == Collision::Box && math::magnitude(math::add(shape->met.low, shape->met.high)) < 2e-4f;
        shape->metSize = size;
    }
    return &shape->met;
}

// Discord: prostone_hel - leakd.fr
Vector3 geometry::closestPoint(const Pieces& pieces, const CFrame& frame, const Vector3& point) {
    const Vec at = toLocal(frame, vec(point));
    double least = HUGE_VAL;
    Vec nearest = at;
    for (const Solid& piece : pieces.solids)
        if (Vec found; solid::closest(piece, at, found)) {
            const Vec gap = found - at;
            if (const double d = std::sqrt(solid::dot(gap, gap)); d < least - 1e-9) {
                least = d;
                nearest = found;
            }
        } else {
            return point;
        }
    return vector(toWorld(frame, nearest));
}

InstanceRef meshPartOf(lua_State* L, const MeshData& mesh, const MeshPartOptions& options) {
    Solid solid;
    for (const MeshTriangle& t : meshTriangles(mesh))
        solid.push_back({{vec(t.position[0]), vec(t.position[1]), vec(t.position[2])}, uint32_t(solid.size())});
    solid::Body body;
    const MeshBounds bounds = meshBounds(mesh);
    body.low = vec(math::sub(bounds.centre, math::scale(bounds.size, 0.5f)));
    body.high = vec(math::add(bounds.centre, math::scale(bounds.size, 0.5f)));
    Vec moment, middle;
    double surface = 0;
    for (const solid::Face& face : solid) {
        const Vec &a = face.points[0], normal = solid::cross(face.points[1] - a, face.points[2] - a);
        const double area = std::sqrt(solid::dot(normal, normal));
        surface += area;
        middle = middle + (a + face.points[1] + face.points[2]) * (area / 3);
    }
    if (surface > 0)
        middle = middle * (1 / surface);
    for (const solid::Face& face : solid) {
        const Vec a = face.points[0] - middle, b = face.points[1] - middle, c = face.points[2] - middle;
        const double v = solid::dot(a, solid::cross(b, c)) / 6;
        body.volume += v;
        moment = moment + (a + b + c) * (v / 4);
    }
    const bool inward = body.volume <= 1e-12;
    body.centroid = inward ? (body.low + body.high) * 0.5 : middle + moment * (1 / body.volume);
    if (inward)
        for (solid::Face& face : solid)
            std::reverse(face.points.begin(), face.points.end());
    body.solid = std::move(solid);
    InstanceRef part = createInstance(envOf(L), "MeshPart");
    constexpr double kLeast = 0.1;
    const bool open = isOpen(body.solid);
    Pieces pieces{solid::hull(outermost(cornersOf(Pieces{body.solid}), kPieceCorners, vector(body.high - body.low)), solid::Limits{})};
    if (pieces[0].empty())
        pieces.clear();
    if (const double own = body.volume; !pieces.empty())
        for (const solid::Body& whole : solid::bodies(pieces[0], false, solid::Limits{}))
            if (inward || (open && own < kLeast * whole.volume)) {
                body.volume = whole.volume;
                body.centroid = whole.centroid;
            }
    if (!open)
        if (Pieces parts = limited(L, [&](const solid::Limits& limits) { return solid::convexPieces(body.solid, limits); }); !parts.empty())
            pieces = std::move(parts);
    setShape(L, part, {std::move(body), std::move(pieces)}, options);
    return part;
}

// by LeakD - leakd.fr
void copyGeometry(lua_State* L, const Instance& from, const InstanceRef& to) {
    for (const char* name : {"MeshId", "MeshContent", "MeshSize", "InitialSize", "UnscaledVolume", "UnscaledCofm", "TriangleCount", "CollisionFidelity",
             "RenderFidelity", "FluidFidelity"}) {
        if (!to->cls->findMember(name))
            continue;
        auto it = from.properties.find(name);
        if (it != from.properties.end())
            to->properties[name] = it->second;
        else
            to->properties.erase(name);
    }
    if (const PartShape* shape = shapeStateOf(from)) {
        auto copy = std::make_shared<PartShape>();
        copy->charge.set(L, bytesOf(*shape));
        copy->solid = shape->solid;
        copy->pieces = shape->pieces;
        copy->collision = shape->collision;
        copy->size = shape->size;
        to->state = std::move(copy);
    } else {
        to->state = nullptr;
    }
}

void openSolidModelling() {
    using solid::Operation;
    struct Entry {
        const char* name;
        lua_CFunction fn;
        bool yields = true;
    };
    const Entry methods[] = {{"UnionAsync", operate<Operation::Union>}, {"SubtractAsync", operate<Operation::Subtract>},
        {"IntersectAsync", operate<Operation::Intersect>}, {"SweepPartAsync", sweepPart}, {"FragmentAsync", fragment},
        {"GenerateFragmentSites", fragmentSites, false}, {"CalculateConstraintsToPreserve", constraintsToPreserve, false},
        {"SplitApartAsync", notReleased}, {"BakeToMeshAsync", notAvailable}, {"NegateAsync", negate}, {"SeparateAsync", separate}};
    for (const Entry& entry : methods)
        registerMethod("GeometryService", entry.name, entry.fn, entry.yields ? finishYield : nullptr);
    for (const char* name : {"UnionAsync", "SubtractAsync", "IntersectAsync"})
        registerMethod("BasePart", name, partOperation);
    registerMethod("PartOperation", "SubstituteGeometry", substituteGeometry);
    for (const char* cls : {"PartOperation", "UnionOperation", "IntersectOperation", "NegateOperation", "MeshPart"})
        registerStateCopy(cls, copyState<PartShape>);
}

}

// leakd.fr
