// LeakD Env Logger - by Prostone - leakd.fr
#include "core/client_crt.h"
#include "engine/services/media.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace rbx::services {

namespace math = dt::math;

enum Kind { kVertex, kNormal, kColor, kUV, kFace, kBone };

template <class T>
struct Pool {
    struct Slot {
        T value{};
        uint32_t version = 1;
        uint32_t place = 0;
        bool alive = false;
    };
    std::vector<Slot> slots;
    std::vector<uint32_t> free;
    std::vector<uint32_t> order;
    size_t count = 0;

    uint32_t add(T value) {
        uint32_t at;
        if (free.empty()) {
            at = uint32_t(slots.size());
            slots.emplace_back();
        } else {
            at = free.back();
            free.pop_back();
        }
        slots[at].value = std::move(value);
        slots[at].alive = true;
        slots[at].place = uint32_t(order.size());
        order.push_back(at);
        ++count;
        return at;
    }
    void reserveOne() {
        free.push_back(uint32_t(slots.size()));
        slots.emplace_back();
    }
    void remove(uint32_t at) {
        slots[at].value = T{};
        slots[at].alive = false;
        slots[at].version = slots[at].version % 255 + 1;
        free.push_back(at);
        order[slots[at].place] = order.back();
        slots[order.back()].place = slots[at].place;
        order.pop_back();
        --count;
    }
    T& operator[](uint32_t at) { return slots[at].value; }
    const T& operator[](uint32_t at) const { return slots[at].value; }
    template <class Visit>
    void each(Visit visit) const {
        for (uint32_t slot : order)
            visit(slot, slots[slot].value);
    }
};

// by LeakD - leakd.fr
struct MeshVertex {
    Vector3 position;
    std::vector<std::pair<uint32_t, int>> corners;
    std::vector<uint32_t> bones;
    std::vector<float> weights;
};
struct MeshNormal {
    Vector3 value;
    bool automatic = true;
};
struct MeshColor {
    Color3 value{1, 1, 1};
    float alpha = 1;
};
struct MeshFace {
    int corners = 3;
    std::array<std::array<uint32_t, 4>, 4> ids{};
    std::array<std::array<uint32_t, 4>, 4> since{};
};
struct MeshBone {
    std::string name;
    CFrame cframe;
    int64_t parent = -1;
    bool isVirtual = false;
};
using Pose = std::vector<std::pair<uint32_t, CFrame>>;

struct MeshData {
    Pool<MeshVertex> vertices;
    Pool<MeshNormal> normals;
    Pool<MeshColor> colors;
    Pool<Vector2> uvs;
    Pool<MeshFace> faces;
    Pool<MeshBone> bones;
    std::map<std::vector<int>, Pose> poses;
    int triangles = 0;
    uint32_t changes = 0;
    bool fixedSize = false;
    MemoryCharge charge;
    std::vector<Vector3> automatic;
    bool normalsStale = true;
};

namespace {

// leakd.fr
constexpr size_t kMaxVertices = 60'000;
constexpr int kMaxTriangles = 20'000;
constexpr size_t kMaxBones = 256;
constexpr size_t kMaxBoneName = 100;

constexpr const char* kKindNames[] = {"Vertex", "Normal", "Color", "UV", "Face", "Bone"};
constexpr const char* kKindLetters[] = {"?", "v", "n", "c", "u", "f", "b", ""};

template <class Visit>
auto withPool(MeshData& mesh, int kind, Visit visit) {
    switch (kind) {
    case kVertex: return visit(mesh.vertices);
    case kNormal: return visit(mesh.normals);
    case kColor: return visit(mesh.colors);
    case kUV: return visit(mesh.uvs);
    case kFace: return visit(mesh.faces);
    default: return visit(mesh.bones);
    }
}

double encode(int kind, uint32_t version, uint32_t slot) {
    return double((uint64_t(version - 1) << 35) | (uint64_t(kind + 1) << 32) | (uint64_t(slot) + 1));
}

double idOf(MeshData& mesh, int kind, uint32_t slot) {
    return withPool(mesh, kind, [&](auto& pool) { return encode(kind, pool.slots[slot].version, slot); });
}

struct Id {
    int kind = -1;
    uint32_t version = 0, number = 0;
};

Id decode(double value) {
    if (!(value > -9.2e18 && value < 9.2e18))
        return {};
    const uint64_t bits = uint64_t(int64_t(value));
    return {int(bits >> 32 & 7) - 1, uint32_t((bits >> 35) + 1) & 0x1fffffff, uint32_t(bits)};
}

bool exists(MeshData& mesh, const Id& id) {
    return id.kind >= 0 && id.kind <= kBone && id.number && withPool(mesh, id.kind, [&](auto& pool) {
        const uint32_t slot = id.number - 1;
        return slot < pool.slots.size() && pool.slots[slot].alive && pool.slots[slot].version == id.version;
    });
}

// by Prostone
uint32_t slotOf(lua_State* L, MeshData& mesh, double value, int kind) {
    if (value == 0)
        raiseError(L, "Invalid id");
    const Id id = decode(value);
    if (id.kind != kind)
        raiseError(L, std::string("Unexpected EditableMesh id type. Expected ") + kKindNames[kind] + " id, received " +
                          (id.kind < 0 || id.kind > kBone ? std::string("value that doesn't appear to be an id")
                                                          : std::string(kKindNames[id.kind]) + " id"));
    if (!exists(mesh, id))
        raiseError(L, kind == kFace ? "Invalid faceId" : "Invalid id");
    return id.number - 1;
}

std::optional<uint32_t> liveSlot(lua_State* L, MeshData& mesh, double value, int kind) {
    const Id id = decode(value);
    if (id.kind == kind && !exists(mesh, id))
        return std::nullopt;
    return slotOf(L, mesh, value, kind);
}

MeshData& target(lua_State* L) {
    MeshData* mesh = meshOf(self(L));
    if (!mesh)
        raiseError(L, "EditableMesh has no contents");
    return *mesh;
}

MeshData& resizable(lua_State* L) {
    MeshData& mesh = target(L);
    if (mesh.fixedSize)
        raiseError(L, "EditableMesh is fixed-size, adding or removing elements is not allowed in-experience");
    return mesh;
}

std::vector<double> numbersAt(lua_State* L, int idx) {
    std::vector<double> out(size_t(lua_objlen(L, idx)));
    for (size_t i = 0; i < out.size(); ++i) {
        lua_rawgeti(L, idx, int(i + 1));
        out[i] = std::get<double>(checkValue(L, lua_gettop(L), {api::TypeCategory::Primitive, "int64"}));
        lua_pop(L, 1);
    }
    return out;
}

std::vector<uint32_t> slotsAt(lua_State* L, MeshData& mesh, int idx, int kind) {
    std::vector<uint32_t> out;
    for (double id : numbersAt(L, idx))
        out.push_back(slotOf(L, mesh, id, kind));
    return out;
}

// made by Prostone - leakd.fr
void pushIds(lua_State* L, MeshData& mesh, int kind, const std::vector<uint32_t>& slots) {
    lua_createtable(L, int(slots.size()), 0);
    for (size_t i = 0; i < slots.size(); ++i) {
        lua_pushnumber(L, idOf(mesh, kind, slots[i]));
        lua_rawseti(L, -2, int(i + 1));
    }
}

size_t memoryOf(const MeshData& mesh) {
    return mesh.vertices.slots.size() * (sizeof(MeshVertex) + 48) + mesh.faces.slots.size() * (sizeof(MeshFace) + 24) +
           mesh.normals.slots.size() * 40 + mesh.colors.slots.size() * 32 + mesh.uvs.slots.size() * 24 + mesh.bones.slots.size() * 256;
}

void account(lua_State* L, MeshData& mesh) { mesh.charge.set(L, memoryOf(mesh)); }

int trianglesOf(const MeshFace& face) { return face.corners - 2; }

int cornerOf(const MeshFace& face, uint32_t vertex) {
    for (int c = 0; c < face.corners; ++c)
        if (face.ids[kVertex][c] == vertex)
            return c;
    return -1;
}

void attach(MeshData& mesh, uint32_t slot) {
    const MeshFace& face = mesh.faces[slot];
    for (int c = 0; c < face.corners; ++c)
        mesh.vertices[face.ids[kVertex][c]].corners.emplace_back(slot, c);
}

void detach(MeshData& mesh, uint32_t slot) {
    const MeshFace& face = mesh.faces[slot];
    for (int c = 0; c < face.corners; ++c)
        std::erase_if(mesh.vertices[face.ids[kVertex][c]].corners, [&](const auto& at) { return at.first == slot; });
}

void setCorner(MeshData& mesh, MeshFace& face, int kind, int corner, uint32_t id) {
    face.ids[kind][corner] = id;
    face.since[kind][corner] = ++mesh.changes;
}

void assignCorner(MeshData& mesh, MeshFace& face, int corner, uint32_t vertex) {
    setCorner(mesh, face, kVertex, corner, vertex);
    const auto& others = mesh.vertices[vertex].corners;
    if (!others.empty()) {
        const auto [other, at] = others.front();
        for (int kind : {kNormal, kColor, kUV})
            setCorner(mesh, face, kind, corner, mesh.faces[other].ids[kind][at]);
        return;
    }
    setCorner(mesh, face, kNormal, corner, mesh.normals.add({}));
    setCorner(mesh, face, kColor, corner, mesh.colors.add({}));
    setCorner(mesh, face, kUV, corner, mesh.uvs.add({}));
}

// LeakD Env Logger
void requireFace(lua_State* L, size_t vertices) {
    if (vertices != 3 && vertices != 4)
        raiseError(L, "AddFace called with " + std::to_string(vertices) + " vertices, currently only supports 3 or 4 vertices");
}

uint32_t vertexNumber(lua_State* L, MeshData& mesh, double value) {
    const uint32_t number = decode(value).number;
    if (!number || number > mesh.vertices.slots.size() || !mesh.vertices.slots[number - 1].alive)
        raiseError(L, "Unable to add new triangle, vertex id " + dt::formatNumber(value) + " is invalid");
    return number - 1;
}

uint32_t addFace(lua_State* L, MeshData& mesh, const std::vector<uint32_t>& vertices) {
    requireFace(L, vertices.size());
    MeshFace face;
    face.corners = int(vertices.size());
    if (mesh.triangles + trianglesOf(face) > kMaxTriangles)
        raiseError(L, "EditableMesh cannot have more than " + std::to_string(kMaxTriangles) + " triangles");
    for (int c = 0; c < face.corners; ++c)
        assignCorner(mesh, face, c, vertices[c]);
    mesh.triangles += trianglesOf(face);
    uint32_t slot = mesh.faces.add(face);
    attach(mesh, slot);
    mesh.normalsStale = true;
    account(L, mesh);
    return slot;
}

void removeFace(MeshData& mesh, uint32_t slot) {
    detach(mesh, slot);
    mesh.triangles -= trianglesOf(mesh.faces[slot]);
    mesh.faces.remove(slot);
    mesh.normalsStale = true;
}

uint32_t addVertex(lua_State* L, MeshData& mesh, const Vector3& position) {
    if (mesh.vertices.count >= kMaxVertices)
        raiseError(L, "EditableMesh cannot have more than " + std::to_string(kMaxVertices) + " vertices");
    MeshVertex vertex;
    vertex.position = position;
    uint32_t slot = mesh.vertices.add(std::move(vertex));
    account(L, mesh);
    return slot;
}

// by LeakD
std::vector<std::array<int, 3>> split(const MeshFace& face) {
    if (face.corners == 3)
        return {{0, 1, 2}};
    return {{0, 1, 2}, {0, 2, 3}};
}

Vector3 corner(const MeshData& mesh, const MeshFace& face, int c) { return mesh.vertices[face.ids[kVertex][c]].position; }

const std::vector<Vector3>& automaticNormals(MeshData& mesh) {
    if (!mesh.normalsStale)
        return mesh.automatic;
    mesh.automatic.assign(mesh.normals.slots.size(), Vector3{});
    mesh.faces.each([&](uint32_t, const MeshFace& face) {
        auto unit = [](const Vector3& v) {
            const float length = math::magnitude(v);
            return length > 0 ? math::scale(v, 1 / length) : Vector3{};
        };
        const Vector3 p[4] = {corner(mesh, face, 0), corner(mesh, face, 1), corner(mesh, face, 2), corner(mesh, face, face.corners - 1)};
        const Vector3 normal = unit(face.corners == 4 ? math::cross(math::sub(p[2], p[0]), math::sub(p[3], p[1])) : math::cross(math::sub(p[1], p[0]), math::sub(p[2], p[0])));
        for (int c = 0; c < face.corners; ++c) {
            const Vector3 next = unit(math::sub(p[(c + 1) % face.corners], p[c])), last = unit(math::sub(p[(c + face.corners - 1) % face.corners], p[c]));
            const float cosine = math::dot(next, last);
            Vector3& n = mesh.automatic[face.ids[kNormal][c]];
            n = math::add(n, math::scale(normal, 1 - cosine * cosine));
        }
    });
    for (Vector3& n : mesh.automatic)
        if (float length = math::magnitude(n); length > 0)
            n = math::scale(n, 1 / length);
    mesh.normalsStale = false;
    return mesh.automatic;
}

Vector3 normalValue(MeshData& mesh, uint32_t slot) {
    const MeshNormal& normal = mesh.normals[slot];
    if (!normal.automatic)
        return normal.value;
    const std::vector<Vector3>& computed = automaticNormals(mesh);
    return slot < computed.size() ? computed[slot] : Vector3{};
}

float stored(double v) { return std::isnan(v) ? 0.0f : float(std::clamp(std::floor(v * 256), 0.0, 255.0)) * (1 / 255.0f); }
Color3 stored(const Color3& c) { return {stored(double(c.r)), stored(double(c.g)), stored(double(c.b))}; }

int pushId(lua_State* L, MeshData& mesh, int kind, uint32_t slot) {
    lua_pushnumber(L, idOf(mesh, kind, slot));
    return 1;
}

// Discord: prostone_hel - leakd.fr
int addVertexMethod(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    return pushId(L, mesh, kVertex, addVertex(L, mesh, args.get<Vector3>(1)));
}

int addNormal(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    uint32_t slot = mesh.normals.add(args.given(1) ? MeshNormal{args.get<Vector3>(1), false} : MeshNormal{});
    mesh.normalsStale = true;
    account(L, mesh);
    return pushId(L, mesh, kNormal, slot);
}

int addUV(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    uint32_t slot = mesh.uvs.add(args.get<Vector2>(1));
    account(L, mesh);
    return pushId(L, mesh, kUV, slot);
}

int addColor(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    uint32_t slot = mesh.colors.add({stored(args.get<Color3>(1)), stored(args.num(2))});
    account(L, mesh);
    return pushId(L, mesh, kColor, slot);
}

int addTriangle(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    std::vector<uint32_t> vertices;
    for (int i = 1; i <= 3; ++i)
        vertices.push_back(vertexNumber(L, mesh, args.num(i)));
    return pushId(L, mesh, kFace, addFace(L, mesh, vertices));
}

int addFaceMethod(lua_State* L) {
    MeshData& mesh = resizable(L);
    const int count = lua_gettop(L) - 1;
    requireFace(L, size_t(count));
    std::vector<uint32_t> vertices;
    for (int i = 2; i <= count + 1; ++i) {
        const double id = checkNumber(L, i, "int64");
        vertices.push_back(count == 4 ? slotOf(L, mesh, id, kVertex) : vertexNumber(L, mesh, id));
    }
    return pushId(L, mesh, kFace, addFace(L, mesh, vertices));
}

// by LeakD - leakd.fr
int removeFaceMethod(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    removeFace(mesh, slotOf(L, mesh, args.num(1), kFace));
    return 0;
}

int getPosition(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    dt::push(L, mesh.vertices[slotOf(L, mesh, args.num(1), kVertex)].position);
    return 1;
}

int setPosition(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.vertices[slotOf(L, mesh, args.num(1), kVertex)].position = args.get<Vector3>(2);
    mesh.normalsStale = true;
    return 0;
}

int getNormal(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::optional<uint32_t> slot = liveSlot(L, mesh, args.num(1), kNormal);
    dt::push(L, slot ? Variant(normalValue(mesh, *slot)) : Variant());
    return 1;
}

int setNormal(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.normals[slotOf(L, mesh, args.num(1), kNormal)] = {args.get<Vector3>(2), false};
    return 0;
}

int resetNormal(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.normals[slotOf(L, mesh, args.num(1), kNormal)] = {};
    return 0;
}

int getUV(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::optional<uint32_t> slot = liveSlot(L, mesh, args.num(1), kUV);
    dt::push(L, slot ? Variant(mesh.uvs[*slot]) : Variant());
    return 1;
}

// leakd.fr
int setUV(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.uvs[slotOf(L, mesh, args.num(1), kUV)] = args.get<Vector2>(2);
    return 0;
}

int getColor(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::optional<uint32_t> slot = liveSlot(L, mesh, args.num(1), kColor);
    dt::push(L, slot ? Variant(mesh.colors[*slot].value) : Variant());
    return 1;
}

int setColor(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.colors[slotOf(L, mesh, args.num(1), kColor)].value = stored(args.get<Color3>(2));
    return 0;
}

int getColorAlpha(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::optional<uint32_t> slot = liveSlot(L, mesh, args.num(1), kColor);
    dt::push(L, slot ? Variant(double(mesh.colors[*slot].alpha)) : Variant());
    return 1;
}

int setColorAlpha(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.colors[slotOf(L, mesh, args.num(1), kColor)].alpha = stored(args.num(2));
    return 0;
}

template <int K>
int listAll(lua_State* L) {
    MeshData& mesh = target(L);
    std::vector<uint32_t> slots = withPool(mesh, K, [](auto& pool) {
        std::vector<uint32_t> out;
        pool.each([&](uint32_t at, const auto&) { out.push_back(at); });
        return out;
    });
    pushIds(L, mesh, K, slots);
    return 1;
}

// by Prostone
int idDebugString(lua_State* L) {
    Args args(L);
    const double value = args.num(1);
    const Id id = decode(value);
    std::string text = "Invalid";
    if (value != 0) {
        text = kKindLetters[id.kind + 1] + std::to_string(id.number);
        if (id.version != 1)
            text += "," + std::to_string(id.version);
    }
    pushText(L, text);
    return 1;
}

std::vector<uint32_t> faceIds(const MeshFace& face, int kind) {
    return {face.ids[kind].begin(), face.ids[kind].begin() + face.corners};
}

template <int K>
int getFaceIds(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    pushIds(L, mesh, K, faceIds(mesh.faces[slotOf(L, mesh, args.num(1), kFace)], K));
    return 1;
}

void setFaceAttributes(lua_State* L, MeshData& mesh, uint32_t slot, int kind, const std::vector<uint32_t>& ids) {
    MeshFace& face = mesh.faces[slot];
    if (int(ids.size()) != face.corners)
        raiseError(L, "Number of attributes provided does not match face");
    for (int c = 0; c < face.corners; ++c)
        setCorner(mesh, face, kind, c, ids[c]);
    mesh.normalsStale = true;
}

void setFaceVertices(lua_State* L, MeshData& mesh, uint32_t slot, const std::vector<uint32_t>& vertices) {
    if (vertices.size() != 3 && vertices.size() != 4)
        raiseError(L, "SetFaceVertices: only 3 or 4 vertices supported");
    MeshFace face = mesh.faces[slot];
    const int before = trianglesOf(face), corners = int(vertices.size());
    if (mesh.triangles - before + corners - 2 > kMaxTriangles)
        raiseError(L, "EditableMesh cannot have more than " + std::to_string(kMaxTriangles) + " triangles");
    detach(mesh, slot);
    for (int c = 0; c < corners; ++c) {
        if (c < face.corners)
            setCorner(mesh, face, kVertex, c, vertices[c]);
        else
            assignCorner(mesh, face, c, vertices[c]);
    }
    face.corners = corners;
    mesh.faces[slot] = face;
    attach(mesh, slot);
    mesh.triangles += trianglesOf(face) - before;
    mesh.normalsStale = true;
    account(L, mesh);
}

// made by Prostone - leakd.fr
template <int K>
int setFaceIds(lua_State* L) {
    Args args(L);
    MeshData& mesh = K == kVertex ? resizable(L) : target(L);
    std::vector<uint32_t> ids = slotsAt(L, mesh, Args::at(2), K);
    uint32_t face = slotOf(L, mesh, args.num(1), kFace);
    if (K == kVertex)
        setFaceVertices(L, mesh, face, ids);
    else
        setFaceAttributes(L, mesh, face, K, ids);
    return 0;
}

std::pair<uint32_t, int> cornerAt(lua_State* L, MeshData& mesh, double vertexId, double faceId) {
    uint32_t face = slotOf(L, mesh, faceId, kFace), vertex = slotOf(L, mesh, vertexId, kVertex);
    int at = cornerOf(mesh.faces[face], vertex);
    if (at < 0)
        raiseError(L, "vertexId not found on requested face");
    return {face, at};
}

uint32_t cornerId(lua_State* L, MeshData& mesh, double vertexId, double faceId, int kind) {
    const auto [face, at] = cornerAt(L, mesh, vertexId, faceId);
    return mesh.faces[face].ids[kind][at];
}

template <int K>
int getVertexFaceId(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    return pushId(L, mesh, K, cornerId(L, mesh, args.num(1), args.num(2), K));
}

template <int K>
int setVertexFaceId(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    uint32_t id = slotOf(L, mesh, args.num(3), K);
    const auto [face, at] = cornerAt(L, mesh, args.num(1), args.num(2));
    setCorner(mesh, mesh.faces[face], K, at, id);
    mesh.normalsStale = true;
    return 0;
}

std::vector<uint32_t> vertexIds(MeshData& mesh, uint32_t vertex, int kind) {
    std::vector<std::pair<uint32_t, uint32_t>> found;
    for (const auto& [slot, c] : mesh.vertices[vertex].corners) {
        const MeshFace& face = mesh.faces[slot];
        const uint32_t since = std::max({face.since[kVertex][c], face.since[kNormal][c], face.since[kColor][c], face.since[kUV][c]});
        found.emplace_back(since, kind == kFace ? slot : face.ids[kind][c]);
    }
    std::sort(found.rbegin(), found.rend());
    std::vector<uint32_t> out;
    for (const auto& [since, what] : found)
        out.push_back(what);
    return out;
}

// LeakD Env Logger
template <int K>
int getVertexIds(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    pushIds(L, mesh, K, vertexIds(mesh, slotOf(L, mesh, args.num(1), kVertex), K));
    return 1;
}

std::vector<uint32_t> cornersUsing(MeshData& mesh, int kind, uint32_t id, bool faces) {
    std::vector<std::pair<uint32_t, uint32_t>> found;
    mesh.faces.each([&](uint32_t slot, const MeshFace& face) {
        for (int c = 0; c < face.corners; ++c)
            if (face.ids[kind][c] == id)
                found.emplace_back(face.since[kind][c], faces ? slot : face.ids[kVertex][c]);
    });
    std::sort(found.rbegin(), found.rend());
    std::vector<uint32_t> out;
    for (const auto& [since, what] : found)
        out.push_back(what);
    return out;
}

template <int K>
int getFacesWith(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    pushIds(L, mesh, kFace, cornersUsing(mesh, K, slotOf(L, mesh, args.num(1), K), true));
    return 1;
}

template <int K>
int getVerticesWith(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    pushIds(L, mesh, kVertex, cornersUsing(mesh, K, slotOf(L, mesh, args.num(1), K), false));
    return 1;
}

Id attributeId(lua_State* L, MeshData& mesh, double value) {
    Id id = decode(value);
    if (id.kind < 0 || id.kind > kUV || !exists(mesh, id))
        raiseError(L, "Invalid id");
    return id;
}

// by LeakD
int getFacesWithAttribute(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    Id id = attributeId(L, mesh, args.num(1));
    const std::vector<uint32_t> vertices = cornersUsing(mesh, id.kind, id.number - 1, false);
    pushIds(L, mesh, kFace, vertices.empty() ? vertices : vertexIds(mesh, vertices.front(), kFace));
    return 1;
}

int getVerticesWithAttribute(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    Id id = attributeId(L, mesh, args.num(1));
    std::vector<uint32_t> vertices = cornersUsing(mesh, id.kind, id.number - 1, false);
    std::sort(vertices.begin(), vertices.end());
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
    pushIds(L, mesh, kVertex, vertices);
    return 1;
}

int getAdjacentFaces(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    uint32_t slot = slotOf(L, mesh, args.num(1), kFace);
    const MeshFace& face = mesh.faces[slot];
    std::vector<uint32_t> out;
    for (int c = 0; c < face.corners; ++c) {
        const uint32_t a = face.ids[kVertex][(c + face.corners - 1) % face.corners], b = face.ids[kVertex][c];
        for (uint32_t other : vertexIds(mesh, a, kFace))
            if (other != slot && cornerOf(mesh.faces[other], b) >= 0 && std::find(out.begin(), out.end(), other) == out.end())
                out.push_back(other);
    }
    pushIds(L, mesh, kFace, out);
    return 1;
}

int getAdjacentVertices(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    uint32_t vertex = slotOf(L, mesh, args.num(1), kVertex);
    std::vector<uint32_t> out;
    std::set<uint32_t> seen;
    const auto offer = [&](uint32_t other) {
        if (seen.insert(other).second)
            out.push_back(other);
    };
    const std::vector<uint32_t> faces = vertexIds(mesh, vertex, kFace);
    for (uint32_t slot : faces) {
        const MeshFace& face = mesh.faces[slot];
        const int c = cornerOf(face, vertex);
        const uint32_t after = face.ids[kVertex][(c + 1) % face.corners];
        offer(face.ids[kVertex][(c + face.corners - 1) % face.corners]);
        if (std::none_of(faces.begin(), faces.end(), [&](uint32_t other) { return other != slot && cornerOf(mesh.faces[other], after) >= 0; }))
            offer(after);
    }
    pushIds(L, mesh, kVertex, out);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int removeUnused(lua_State* L) {
    MeshData& mesh = resizable(L);
    std::array<std::vector<bool>, 4> used;
    for (int kind = 0; kind < 4; ++kind)
        used[kind].resize(withPool(mesh, kind, [](auto& pool) { return pool.slots.size(); }));
    mesh.faces.each([&](uint32_t, const MeshFace& face) {
        for (int kind = 0; kind < 4; ++kind)
            for (int c = 0; c < face.corners; ++c)
                used[kind][face.ids[kind][c]] = true;
    });
    std::vector<double> removed;
    for (int kind : {kVertex, kNormal, kColor, kUV})
        withPool(mesh, kind, [&](auto& pool) {
            std::vector<uint32_t> loose;
            for (uint32_t i : pool.order)
                if (!used[kind][i]) {
                    loose.push_back(i);
                    removed.push_back(encode(kind, pool.slots[i].version, i));
                }
            for (; !loose.empty(); loose.pop_back())
                pool.remove(loose.back());
        });
    mesh.normalsStale = true;
    pushNumbers(L, removed);
    return 1;
}

int mergeVertices(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    const double tolerance = args.num(1);
    if (!(tolerance >= 0))
        raiseError(L, "mergeTolerance must not be negative");
    const double cell = std::max(tolerance, 1e-6);
    auto cellOf = [&](double v) { return int64_t(std::floor(std::clamp(v / cell, -1e15, 1e15))); };
    std::map<std::array<int64_t, 3>, std::vector<uint32_t>> grid;
    std::vector<std::pair<uint32_t, uint32_t>> merged;
    mesh.vertices.each([&](uint32_t slot, const MeshVertex& vertex) {
        const Vector3 p = vertex.position;
        if (!std::isfinite(p.x + p.y + p.z))
            return;
        std::array<int64_t, 3> home{cellOf(p.x), cellOf(p.y), cellOf(p.z)};
        for (int64_t x = home[0] - 1; x <= home[0] + 1; ++x)
            for (int64_t y = home[1] - 1; y <= home[1] + 1; ++y)
                for (int64_t z = home[2] - 1; z <= home[2] + 1; ++z)
                    if (auto it = grid.find({x, y, z}); it != grid.end())
                        for (uint32_t kept : it->second)
                            if (math::magnitude(math::sub(mesh.vertices[kept].position, p)) <= tolerance) {
                                merged.emplace_back(slot, kept);
                                return;
                            }
        grid[home].push_back(slot);
    });
    lua_createtable(L, 0, int(merged.size()));
    std::map<uint32_t, int> sources;
    for (const auto& [old, kept] : merged)
        ++sources[kept];
    for (const auto& [old, kept] : merged) {
        if (sources[kept] > 1) {
            lua_pushnumber(L, idOf(mesh, kVertex, old));
            lua_pushnumber(L, idOf(mesh, kVertex, kept));
            lua_rawset(L, -3);
        }
        std::set<uint32_t> faces;
        for (const auto& [f, _] : mesh.vertices[old].corners)
            faces.insert(f);
        if (faces.empty() || std::any_of(faces.begin(), faces.end(), [&](uint32_t f) { return cornerOf(mesh.faces[f], kept) >= 0; })) {
            lua_pushnumber(L, idOf(mesh, kVertex, old));
            lua_pushnumber(L, idOf(mesh, kVertex, kept));
            lua_rawset(L, -3);
            continue;
        }
        for (uint32_t f : faces) {
            detach(mesh, f);
            MeshFace& face = mesh.faces[f];
            for (int c = 0; c < face.corners; ++c)
                if (face.ids[kVertex][c] == old)
                    setCorner(mesh, face, kVertex, c, kept);
            attach(mesh, f);
        }
    }
    mesh.normalsStale = true;
    return 1;
}

// by LeakD - leakd.fr
float sharpest(const Vector3& a, const Vector3& b, const Vector3& c) {
    auto cosine = [](const Vector3& at, const Vector3& p, const Vector3& q) {
        const Vector3 u = math::sub(p, at), v = math::sub(q, at);
        const float lengths = math::magnitude(u) * math::magnitude(v);
        return lengths > 0 ? math::dot(u, v) / lengths : 1.0f;
    };
    return std::max({cosine(a, b, c), cosine(b, c, a), cosine(c, a, b)});
}

float cutAt(const Vector3 (&p)[4], int i) {
    const Vector3 &a = p[i], &b = p[(i + 1) % 4], &c = p[(i + 2) % 4], &d = p[(i + 3) % 4];
    const auto normal = [](const Vector3& u, const Vector3& v, const Vector3& w) { return math::cross(math::sub(v, u), math::sub(w, u)); };
    const bool within = math::dot(normal(a, b, c), normal(c, d, a)) >= 0;
    return within ? std::max(sharpest(a, b, c), sharpest(c, d, a)) : 2;
}

int triangulate(lua_State* L) {
    MeshData& mesh = resizable(L);
    std::vector<uint32_t> slots;
    std::vector<MeshFace> quads;
    mesh.faces.each([&](uint32_t slot, const MeshFace& face) {
        if (face.corners == 4) {
            slots.push_back(slot);
            quads.push_back(face);
        }
    });
    for (auto slot = slots.rbegin(); slot != slots.rend(); ++slot) {
        detach(mesh, *slot);
        mesh.faces.remove(*slot);
    }
    for (size_t i = 0; i < quads.size(); ++i)
        mesh.faces.reserveOne();
    for (const MeshFace& face : quads) {
        const Vector3 p[4] = {corner(mesh, face, 0), corner(mesh, face, 1), corner(mesh, face, 2), corner(mesh, face, 3)};
        const bool other = cutAt(p, 1) < cutAt(p, 0);
        const std::array<std::array<int, 3>, 2> parts =
            other ? std::array<std::array<int, 3>, 2>{{{1, 2, 3}, {3, 0, 1}}} : std::array<std::array<int, 3>, 2>{{{0, 1, 2}, {2, 3, 0}}};
        for (const std::array<int, 3>& part : parts) {
            MeshFace triangle;
            for (int kind = 0; kind < 4; ++kind)
                for (int c = 0; c < 3; ++c)
                    setCorner(mesh, triangle, kind, c, face.ids[kind][part[c]]);
            attach(mesh, mesh.faces.add(triangle));
        }
    }
    mesh.normalsStale = true;
    account(L, mesh);
    return 0;
}

// leakd.fr
int clearMesh(lua_State* L) {
    MeshData& mesh = resizable(L);
    mesh.vertices = {};
    mesh.normals = {};
    mesh.colors = {};
    mesh.uvs = {};
    mesh.faces = {};
    mesh.bones = {};
    mesh.poses.clear();
    mesh.triangles = 0;
    mesh.normalsStale = true;
    return 0;
}

int destroyMesh(lua_State* L) {
    MeshData& mesh = target(L);
    mesh.fixedSize = false;
    clearMesh(L);
    mesh.automatic = {};
    mesh.fixedSize = true;
    mesh.charge.set(L, 0);
    return 0;
}

int attribute(const Args& args, int i) { return args.item(i)->value; }

[[noreturn]] void unsupportedAttribute(lua_State* L, const Args& args, int i) {
    raiseError(L, std::string(threadInfo(L).current->debugName) + ": Enum.MeshAttribute." + args.item(i)->name + " is not supported");
}

[[noreturn]] void lengthMismatch(lua_State* L, const char* arrays) {
    raiseError(L, std::string(threadInfo(L).current->debugName) + ": " + arrays + " must be the same length");
}

std::vector<Variant> valuesAt(lua_State* L, int idx, const api::ValueType& type) {
    std::vector<Variant> out(size_t(lua_objlen(L, idx)));
    for (size_t i = 0; i < out.size(); ++i) {
        lua_rawgeti(L, idx, int(i + 1));
        std::optional<Variant> value = dt::convert(L, -1, type);
        if (!value)
            luaL_typeerrorL(L, -1, type.name);
        out[i] = *std::move(value);
        lua_pop(L, 1);
    }
    return out;
}

// by Prostone
constexpr api::ValueType kVectorType{api::TypeCategory::DataType, "Vector3"};
constexpr api::ValueType kVector2Type{api::TypeCategory::DataType, "Vector2"};
constexpr api::ValueType kColorType{api::TypeCategory::DataType, "Color3"};
constexpr api::ValueType kFloatType{api::TypeCategory::Primitive, "float"};
constexpr api::ValueType kArrayType{api::TypeCategory::Group, "Array"};

int batchAdd(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    const int kind = attribute(args, 1), data = Args::at(2);
    std::vector<uint32_t> added;
    if (kind == kVertex || kind == kNormal) {
        std::vector<Variant> values = valuesAt(L, data, kVectorType);
        if (kind == kVertex && mesh.vertices.count + values.size() > kMaxVertices)
            raiseError(L, "EditableMesh cannot have more than " + std::to_string(kMaxVertices) + " vertices");
        for (const Variant& v : values)
            added.push_back(kind == kVertex ? addVertex(L, mesh, std::get<Vector3>(v))
                                            : mesh.normals.add({std::get<Vector3>(v), false}));
    } else if (kind == kUV) {
        for (const Variant& v : valuesAt(L, data, kVector2Type))
            added.push_back(mesh.uvs.add(std::get<Vector2>(v)));
    } else if (kind == kColor) {
        std::vector<Variant> values = valuesAt(L, data, kColorType), alphas;
        if (!lua_istable(L, Args::at(3)))
            raiseError(L, "BatchAdd(Enum.MeshAttribute.Color, ...): expects 2 arguments (colors, alphas)");
        alphas = valuesAt(L, Args::at(3), kFloatType);
        if (alphas.size() != values.size())
            raiseError(L, "BatchAdd(Enum.MeshAttribute.Color, ...): colors and alphas arrays must be the same length");
        for (size_t i = 0; i < values.size(); ++i)
            added.push_back(mesh.colors.add({stored(std::get<Color3>(values[i])), stored(std::get<double>(alphas[i]))}));
    } else {
        std::vector<std::vector<uint32_t>> faces;
        for (int i = 1, n = lua_objlen(L, data); i <= n; ++i) {
            lua_rawgeti(L, data, i);
            checkValue(L, lua_gettop(L), kArrayType);
            faces.push_back(slotsAt(L, mesh, lua_gettop(L), kVertex));
            lua_pop(L, 1);
        }
        for (const std::vector<uint32_t>& face : faces)
            added.push_back(addFace(L, mesh, face));
    }
    mesh.normalsStale = true;
    account(L, mesh);
    pushIds(L, mesh, kind, added);
    return 1;
}

// made by Prostone - leakd.fr
int batchRemove(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    std::vector<uint32_t> faces = slotsAt(L, mesh, Args::at(1), kFace);
    for (uint32_t face : std::set<uint32_t>(faces.begin(), faces.end()))
        removeFace(mesh, face);
    return 0;
}

std::pair<int, std::vector<uint32_t>> sameKind(lua_State* L, MeshData& mesh, int idx, int first, int last, const char* what = "ID") {
    std::vector<double> values = numbersAt(L, idx);
    if (values.empty())
        return {-1, {}};
    const int kind = decode(values[0]).kind;
    if (values[0] != 0 && (kind < first || kind > last))
        raiseError(L, std::string(threadInfo(L).current->debugName) + ": unsupported " + what + " type " + std::to_string(kind + 1));
    std::vector<uint32_t> slots;
    for (double value : values)
        slots.push_back(slotOf(L, mesh, value, kind));
    return {kind, slots};
}

int batchGetValues(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    auto [kind, slots] = sameKind(L, mesh, Args::at(1), kVertex, kUV);
    lua_createtable(L, int(slots.size()), 0);
    for (size_t i = 0; i < slots.size(); ++i) {
        switch (kind) {
        case kVertex: dt::push(L, mesh.vertices[slots[i]].position); break;
        case kNormal: dt::push(L, normalValue(mesh, slots[i])); break;
        case kColor: dt::push(L, mesh.colors[slots[i]].value); break;
        default: dt::push(L, mesh.uvs[slots[i]]);
        }
        lua_rawseti(L, -2, int(i + 1));
    }
    if (kind != kColor && kind >= 0) {
        lua_pushnil(L);
        return 2;
    }
    std::vector<double> alphas;
    for (uint32_t slot : slots)
        alphas.push_back(mesh.colors[slot].alpha);
    pushNumbers(L, alphas);
    return 2;
}

// LeakD Env Logger
int batchSetValues(lua_State* L) {
    MeshData& mesh = target(L);
    checkValue(L, 2, kArrayType);
    auto [kind, slots] = sameKind(L, mesh, 2, kVertex, kUV);
    if (kind == kNormal && lua_isnil(L, 3)) {
        for (uint32_t slot : slots)
            mesh.normals[slot] = {};
        return 0;
    }
    checkValue(L, 3, kArrayType);
    if (size_t(lua_objlen(L, 3)) != slots.size())
        lengthMismatch(L, "ids and values arrays");
    if (slots.empty())
        return 0;
    bool alphas = false;
    if (kind == kColor) {
        lua_rawgeti(L, 3, 1);
        alphas = lua_isnumber(L, -1);
        lua_pop(L, 1);
    }
    std::vector<Variant> values =
        valuesAt(L, 3, kind == kUV ? kVector2Type : kind != kColor ? kVectorType : alphas ? kFloatType : kColorType);
    for (size_t i = 0; i < slots.size(); ++i) {
        switch (kind) {
        case kVertex: mesh.vertices[slots[i]].position = std::get<Vector3>(values[i]); break;
        case kNormal: mesh.normals[slots[i]] = {std::get<Vector3>(values[i]), false}; break;
        case kUV: mesh.uvs[slots[i]] = std::get<Vector2>(values[i]); break;
        default:
            if (alphas)
                mesh.colors[slots[i]].alpha = stored(std::get<double>(values[i]));
            else
                mesh.colors[slots[i]].value = stored(std::get<Color3>(values[i]));
        }
    }
    mesh.normalsStale = true;
    return 0;
}

int batchGetFaceAttributes(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const int kind = attribute(args, 1);
    if (kind == kFace)
        unsupportedAttribute(L, args, 1);
    std::vector<uint32_t> faces = slotsAt(L, mesh, Args::at(2), kFace);
    lua_createtable(L, int(faces.size()), 0);
    for (size_t i = 0; i < faces.size(); ++i) {
        pushIds(L, mesh, kind, faceIds(mesh.faces[faces[i]], kind));
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

// by LeakD
int batchSetFaceAttributes(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::vector<uint32_t> faces = slotsAt(L, mesh, Args::at(1), kFace);
    const int arrays = Args::at(2);
    if (size_t(lua_objlen(L, arrays)) != faces.size())
        lengthMismatch(L, "faceIds and attributeIdArrays");
    int kind = -1;
    std::vector<std::vector<uint32_t>> ids;
    for (size_t i = 0; i < faces.size(); ++i) {
        lua_rawgeti(L, arrays, int(i + 1));
        checkValue(L, lua_gettop(L), kArrayType);
        auto [own, slots] = sameKind(L, mesh, lua_gettop(L), kVertex, kUV);
        lua_pop(L, 1);
        if (kind >= 0 && own >= 0 && own != kind)
            raiseError(L, std::string("Unexpected EditableMesh id type. Expected ") + kKindNames[kind] + " id, received " + kKindNames[own] + " id");
        kind = std::max(kind, own);
        if (own != kVertex && int(slots.size()) != mesh.faces[faces[i]].corners)
            raiseError(L, "Number of attributes provided does not match face");
        ids.push_back(std::move(slots));
    }
    if (kind == kVertex)
        resizable(L);
    for (size_t i = 0; i < faces.size(); ++i) {
        if (kind == kVertex)
            setFaceVertices(L, mesh, faces[i], ids[i]);
        else
            setFaceAttributes(L, mesh, faces[i], kind, ids[i]);
    }
    return 0;
}

int batchGetVertexAttributes(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const int kind = attribute(args, 1);
    if (kind == kVertex)
        unsupportedAttribute(L, args, 1);
    std::vector<uint32_t> vertices = slotsAt(L, mesh, Args::at(2), kVertex);
    lua_createtable(L, int(vertices.size()), 0);
    for (size_t i = 0; i < vertices.size(); ++i) {
        pushIds(L, mesh, kind, vertexIds(mesh, vertices[i], kind));
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

// Discord: prostone_hel - leakd.fr
int batchGetVertexFaceAttributes(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const int kind = attribute(args, 1);
    if (kind == kVertex || kind == kFace)
        unsupportedAttribute(L, args, 1);
    std::vector<double> vertices = numbersAt(L, Args::at(2)), faces = numbersAt(L, Args::at(3));
    if (vertices.size() != faces.size())
        lengthMismatch(L, "vertexIds and faceIds arrays");
    std::vector<uint32_t> out;
    for (size_t i = 0; i < vertices.size(); ++i)
        out.push_back(cornerId(L, mesh, vertices[i], faces[i], kind));
    pushIds(L, mesh, kind, out);
    return 1;
}

int batchSetVertexFaceAttributes(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::vector<double> vertices = numbersAt(L, Args::at(1)), faces = numbersAt(L, Args::at(2));
    auto [kind, ids] = sameKind(L, mesh, Args::at(3), kNormal, kUV, "attribute ID");
    if (vertices.size() != faces.size() || vertices.size() != ids.size())
        lengthMismatch(L, "vertexIds, faceIds and attributeIds arrays");
    for (size_t i = 0; i < ids.size(); ++i)
        cornerId(L, mesh, vertices[i], faces[i], kind);
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto [face, at] = cornerAt(L, mesh, vertices[i], faces[i]);
        setCorner(mesh, mesh.faces[face], kind, at, ids[i]);
    }
    mesh.normalsStale = true;
    return 0;
}

std::optional<uint32_t> findBone(const MeshData& mesh, const std::string& name) {
    std::optional<uint32_t> found;
    mesh.bones.each([&](uint32_t slot, const MeshBone& bone) {
        if (!found && bone.name == name)
            found = slot;
    });
    return found;
}

void checkBoneName(lua_State* L, const MeshData& mesh, const std::string& name) {
    const char* wrong = name.empty() ? "missing" : name.size() > kMaxBoneName ? "too long" : findBone(mesh, name) ? "already exists in the mesh" : nullptr;
    if (wrong)
        raiseError(L, std::string("EditableMesh Error: Bone name ") + wrong);
}

// by LeakD - leakd.fr
int addBone(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    const int options = Args::at(1);
    std::map<std::string, Variant> fields;
    for (int it = 0; (it = lua_rawiter(L, options, it)) >= 0; lua_pop(L, 2)) {
        const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        if (key != "Name" && key != "ParentId" && key != "CFrame" && key != "Virtual")
            raiseError(L, "Unexpected entry in table: " + key);
        std::optional<Variant> value = dt::toVariant(L, -1);
        if (!value || value->index() != (key == "Name"       ? Variant(std::string())
                                            : key == "CFrame" ? Variant(CFrame{})
                                            : key == "Virtual" ? Variant(false)
                                                               : Variant(0.0))
                                            .index())
            raiseError(L, "Variant cast failed");
        fields[key] = *std::move(value);
    }
    auto required = [&](const char* key) {
        auto it = fields.find(key);
        if (it == fields.end())
            raiseError(L, std::string("Missing bone ") + key + " value");
        return it->second;
    };
    MeshBone bone;
    bone.name = std::get<std::string>(required("Name"));
    bone.cframe = std::get<CFrame>(required("CFrame"));
    bone.isVirtual = std::get<bool>(required("Virtual"));
    if (auto it = fields.find("ParentId"); it != fields.end() && std::get<double>(it->second) != 0)
        bone.parent = slotOf(L, mesh, std::get<double>(it->second), kBone);
    if (mesh.bones.count >= kMaxBones)
        raiseError(L, "EditableMesh cannot have more than " + std::to_string(kMaxBones) + " bones");
    checkBoneName(L, mesh, bone.name);
    uint32_t slot = mesh.bones.add(std::move(bone));
    account(L, mesh);
    return pushId(L, mesh, kBone, slot);
}

int removeBone(lua_State* L) {
    Args args(L);
    MeshData& mesh = resizable(L);
    uint32_t slot = slotOf(L, mesh, args.num(1), kBone);
    for (auto& vertex : mesh.vertices.slots)
        for (size_t i = vertex.value.bones.size(); i-- > 0;)
            if (vertex.value.bones[i] == slot) {
                vertex.value.bones.erase(vertex.value.bones.begin() + i);
                if (i < vertex.value.weights.size())
                    vertex.value.weights.erase(vertex.value.weights.begin() + i);
            }
    for (auto& bone : mesh.bones.slots)
        if (bone.alive && bone.value.parent == slot)
            bone.value.parent = -1;
    for (auto& [_, pose] : mesh.poses)
        std::erase_if(pose, [&](const auto& entry) { return entry.first == slot; });
    mesh.bones.remove(slot);
    return 0;
}

// leakd.fr
int getBoneByName(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::optional<uint32_t> slot = findBone(mesh, args.str(1));
    if (!slot)
        raiseError(L, "No bone named \"" + args.str(1) + "\"");
    return pushId(L, mesh, kBone, *slot);
}

int getBoneName(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    pushText(L, mesh.bones[slotOf(L, mesh, args.num(1), kBone)].name);
    return 1;
}

int setBoneName(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    MeshBone& bone = mesh.bones[slotOf(L, mesh, args.num(1), kBone)];
    if (bone.name == args.str(2))
        return 0;
    checkBoneName(L, mesh, args.str(2));
    bone.name = args.str(2);
    return 0;
}

int getBoneCFrame(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    dt::push(L, mesh.bones[slotOf(L, mesh, args.num(1), kBone)].cframe);
    return 1;
}

int setBoneCFrame(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.bones[slotOf(L, mesh, args.num(1), kBone)].cframe = args.get<CFrame>(2);
    return 0;
}

int getBoneParent(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    int64_t parent = mesh.bones[slotOf(L, mesh, args.num(1), kBone)].parent;
    lua_pushnumber(L, parent < 0 ? 0 : idOf(mesh, kBone, uint32_t(parent)));
    return 1;
}

// by Prostone
int setBoneParent(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    uint32_t slot = slotOf(L, mesh, args.num(1), kBone);
    int64_t parent = args.num(2) == 0 ? -1 : int64_t(slotOf(L, mesh, args.num(2), kBone));
    for (int64_t at = parent; at >= 0; at = mesh.bones[uint32_t(at)].parent)
        if (at == slot)
            raiseError(L, "A bone cannot be a descendant of itself");
    mesh.bones[slot].parent = parent;
    return 0;
}

int getBoneIsVirtual(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    lua_pushboolean(L, mesh.bones[slotOf(L, mesh, args.num(1), kBone)].isVirtual);
    return 1;
}

int setBoneIsVirtual(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    mesh.bones[slotOf(L, mesh, args.num(1), kBone)].isVirtual = args.flag(2);
    return 0;
}

int getVertexBones(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    pushIds(L, mesh, kBone, mesh.vertices[slotOf(L, mesh, args.num(1), kVertex)].bones);
    return 1;
}

int setVertexBones(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::vector<uint32_t> bones = slotsAt(L, mesh, Args::at(2), kBone);
    if (bones.size() > 4)
        raiseError(L, "Too many bone ids provided");
    MeshVertex& vertex = mesh.vertices[slotOf(L, mesh, args.num(1), kVertex)];
    vertex.weights.resize(bones.size());
    vertex.bones = std::move(bones);
    return 0;
}

// made by Prostone - leakd.fr
int getVertexBoneWeights(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const std::vector<float>& weights = mesh.vertices[slotOf(L, mesh, args.num(1), kVertex)].weights;
    pushNumbers(L, {weights.begin(), weights.end()});
    return 1;
}

int setVertexBoneWeights(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    MeshVertex& vertex = mesh.vertices[slotOf(L, mesh, args.num(1), kVertex)];
    std::vector<Variant> weights = valuesAt(L, Args::at(2), kFloatType);
    if (weights.size() != vertex.bones.size())
        raiseError(L, "Number of bone weights provided does not match number of bone ids");
    for (size_t i = 0; i < weights.size(); ++i)
        vertex.weights[i] = stored(std::get<double>(weights[i]));
    return 0;
}

CFrame poseFrame(const CFrame& f) {
    const float y = crt::asin(std::clamp(0.0f - f.r[6], -1.0f, 1.0f)), x = std::atan2(f.r[7] + 0.0f, f.r[8]), z = std::atan2(f.r[3] + 0.0f, f.r[0]);
    const float cx = std::cos(x), sx = std::sin(x), cy = std::cos(y), sy = std::sin(y), cz = std::cos(z), sz = std::sin(z);
    return {f.position, {cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx, sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx, -sy, cy * sx, cy * cx}};
}

uint32_t virtualBone(lua_State* L, MeshData& mesh, double id) {
    uint32_t slot = slotOf(L, mesh, id, kBone);
    if (!mesh.bones[slot].isVirtual)
        raiseError(L, "Only virtual bones can be used in Facs Poses, unable to use bone \"" + mesh.bones[slot].name + "\", id " +
                          std::to_string(int64_t(idOf(mesh, kBone, slot))));
    return slot;
}

Pose readPose(lua_State* L, MeshData& mesh, int bones, int cframes) {
    std::vector<double> ids = numbersAt(L, bones);
    std::vector<Variant> values = valuesAt(L, cframes, {api::TypeCategory::DataType, "CFrame"});
    if (ids.size() != values.size())
        raiseError(L, "boneIds and cframes size mismatch (" + std::to_string(ids.size()) + " and " + std::to_string(values.size()) + ")");
    Pose pose;
    for (size_t i = 0; i < ids.size(); ++i)
        pose.emplace_back(virtualBone(L, mesh, ids[i]), poseFrame(std::get<CFrame>(values[i])));
    return pose;
}

// LeakD Env Logger
int pushPose(lua_State* L, MeshData& mesh, const std::vector<int>& actions) {
    auto it = mesh.poses.find(actions);
    static const Pose none;
    const Pose& pose = it == mesh.poses.end() ? none : it->second;
    std::vector<uint32_t> bones;
    std::vector<CFrame> cframes;
    for (const auto& [bone, cframe] : pose) {
        bones.push_back(bone);
        cframes.push_back(cframe);
    }
    pushIds(L, mesh, kBone, bones);
    pushValues(L, cframes);
    return 2;
}

void storePose(MeshData& mesh, std::vector<int> actions, Pose pose) {
    if (pose.empty())
        mesh.poses.erase(actions);
    else
        mesh.poses[std::move(actions)] = std::move(pose);
}

std::vector<int> actionsAt(lua_State* L, int idx) {
    std::vector<int> out;
    for (const Variant& v : valuesAt(L, idx, {api::TypeCategory::Enum, "FacsActionUnit"}))
        out.push_back(std::get<EnumValue>(v).item->value);
    std::sort(out.begin(), out.end());
    if (out.size() < 2 || out.size() > 3)
        raiseError(L, "Correctives must have 2 or 3 FACS controls");
    if (std::adjacent_find(out.begin(), out.end()) != out.end())
        raiseError(L, "Unable to use actions together in a corrective");
    return out;
}

Variant actionValue(int value) {
    const api::Enum* e = api::findEnum("FacsActionUnit");
    return EnumValue{e, e->byValue(value)};
}

int setFacsPose(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    storePose(mesh, {args.item(1)->value}, readPose(L, mesh, Args::at(2), Args::at(3)));
    return 0;
}

// by LeakD
int setFacsBonePose(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    uint32_t bone = virtualBone(L, mesh, args.num(2));
    Pose& pose = mesh.poses[{args.item(1)->value}];
    auto it = std::find_if(pose.begin(), pose.end(), [&](const auto& entry) { return entry.first == bone; });
    if (it == pose.end())
        pose.emplace_back(bone, poseFrame(args.get<CFrame>(3)));
    else
        it->second = poseFrame(args.get<CFrame>(3));
    return 0;
}

int setFacsCorrectivePose(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    std::vector<int> actions = actionsAt(L, Args::at(1));
    storePose(mesh, std::move(actions), readPose(L, mesh, Args::at(2), Args::at(3)));
    return 0;
}

int getFacsPose(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    return pushPose(L, mesh, {args.item(1)->value});
}

int getFacsCorrectivePose(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    return pushPose(L, mesh, actionsAt(L, Args::at(1)));
}

int getFacsPoses(lua_State* L) {
    MeshData& mesh = target(L);
    std::vector<Variant> out;
    for (const auto& [actions, pose] : mesh.poses)
        if (actions.size() == 1)
            out.push_back(actionValue(actions[0]));
    pushValues(L, out);
    return 1;
}

int getFacsCorrectivePoses(lua_State* L) {
    MeshData& mesh = target(L);
    lua_newtable(L);
    int n = 0;
    for (const auto& [actions, pose] : mesh.poses) {
        if (actions.size() == 1)
            continue;
        std::vector<Variant> list;
        for (int action : actions)
            list.push_back(actionValue(action));
        pushValues(L, list);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

// Discord: prostone_hel - leakd.fr
int getSize(lua_State* L) {
    dt::push(L, meshBounds(target(L)).size);
    return 1;
}

int getCenter(lua_State* L) {
    dt::push(L, meshBounds(target(L)).centre);
    return 1;
}

int findClosestVertex(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const Vector3 point = args.get<Vector3>(1);
    float best = std::numeric_limits<float>::infinity();
    int64_t found = -1;
    mesh.vertices.each([&](uint32_t slot, const MeshVertex& vertex) {
        float d = math::magnitude(math::sub(vertex.position, point));
        if (d < best) {
            best = d;
            found = slot;
        }
    });
    lua_pushnumber(L, found < 0 ? 0 : idOf(mesh, kVertex, uint32_t(found)));
    return 1;
}

int findVerticesWithinSphere(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const Vector3 centre = args.get<Vector3>(1);
    std::vector<uint32_t> out;
    mesh.vertices.each([&](uint32_t slot, const MeshVertex& vertex) {
        if (math::magnitude(math::sub(vertex.position, centre)) <= args.num(2))
            out.push_back(slot);
    });
    pushIds(L, mesh, kVertex, out);
    return 1;
}

struct SurfaceHit {
    uint32_t face = 0;
    std::array<int, 3> corners{};
    Vector3 point, weights;
};

// by LeakD - leakd.fr
int pushHit(lua_State* L, MeshData& mesh, const std::optional<SurfaceHit>& hit) {
    if (!hit)
        return 0;
    pushId(L, mesh, kFace, hit->face);
    dt::push(L, hit->point);
    dt::push(L, hit->weights);
    for (int c : hit->corners)
        pushId(L, mesh, kVertex, mesh.faces[hit->face].ids[kVertex][c]);
    return 6;
}

Vector3 weightsOf(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c) {
    const Vector3 u = math::sub(a, c), v = math::sub(b, c), w = math::sub(p, c);
    const float uu = math::dot(u, u), uv = math::dot(u, v), vv = math::dot(v, v), wu = math::dot(w, u), wv = math::dot(w, v);
    const float area = uu * vv - uv * uv;
    if (area == 0)
        return {1, 0, 0};
    const float first = (vv * wu - uv * wv) / area, second = (uu * wv - uv * wu) / area;
    return {first, second, 1 - first - second};
}

Vector3 nearestOn(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c) {
    const Vector3 ab = math::sub(b, a), ac = math::sub(c, a), ap = math::sub(p, a);
    const float d1 = math::dot(ab, ap), d2 = math::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return a;
    const Vector3 bp = math::sub(p, b);
    const float d3 = math::dot(ab, bp), d4 = math::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
        return d1 != d3 ? math::add(a, math::scale(ab, d1 / (d1 - d3))) : a;
    const Vector3 cp = math::sub(p, c);
    const float d5 = math::dot(ab, cp), d6 = math::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
        return d2 != d6 ? math::add(a, math::scale(ac, d2 / (d2 - d6))) : a;
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0)
        return math::add(b, math::scale(math::sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const float whole = 1 / (va + vb + vc);
    return math::add(math::add(a, math::scale(ab, vb * whole)), math::scale(ac, vc * whole));
}

// leakd.fr
int raycastLocal(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const Vector3 origin = args.get<Vector3>(1), direction = args.get<Vector3>(2);
    float best = std::numeric_limits<float>::infinity();
    std::optional<SurfaceHit> hit;
    mesh.faces.each([&](uint32_t slot, const MeshFace& face) {
        for (const auto& t : split(face)) {
            const Vector3 a = corner(mesh, face, t[0]), b = corner(mesh, face, t[1]), c = corner(mesh, face, t[2]);
            const Vector3 e1 = math::sub(b, a), e2 = math::sub(c, a), p = math::cross(direction, e2);
            const float det = math::dot(e1, p);
            if (det == 0 || !std::isfinite(det))
                continue;
            const Vector3 s = math::sub(origin, a), q = math::cross(s, e1);
            const float u = math::dot(s, p) / det, v = math::dot(direction, q) / det;
            if (u < 0 || v < 0 || u + v > 1)
                continue;
            const Vector3 normal = math::cross(e1, e2);
            const float d = (math::dot(normal, c) - math::dot(normal, origin)) / math::dot(normal, direction);
            if (d < 0 || d > 1 || d >= best)
                continue;
            best = d;
            const Vector3 on = math::add(origin, math::scale(direction, d));
            hit = SurfaceHit{slot, t, on, weightsOf(on, a, b, c)};
        }
    });
    return pushHit(L, mesh, hit);
}

int findClosestPointOnSurface(lua_State* L) {
    Args args(L);
    MeshData& mesh = target(L);
    const Vector3 point = args.get<Vector3>(1);
    float best = std::numeric_limits<float>::infinity();
    std::optional<SurfaceHit> hit;
    mesh.faces.each([&](uint32_t slot, const MeshFace& face) {
        for (const auto& t : split(face)) {
            const Vector3 a = corner(mesh, face, t[0]), b = corner(mesh, face, t[1]), c = corner(mesh, face, t[2]);
            const Vector3 on = nearestOn(point, a, b, c), away = math::sub(on, point);
            const float d = math::dot(away, away);
            if (d < best || (d == best && hit->face != slot)) {
                best = d;
                hit = SurfaceHit{slot, t, on, weightsOf(on, a, b, c)};
            }
        }
    });
    if (!hit)
        raiseError(L, "EditableMesh Error: Empty Result");
    return pushHit(L, mesh, hit);
}

// by Prostone
}

MeshData* meshOf(const InstanceRef& object) {
    return object && object->isA("EditableMesh") ? static_cast<MeshData*>(object->state.get()) : nullptr;
}

Vector3 closestWeights(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c) {
    Vector3 ab = math::sub(b, a), ac = math::sub(c, a), ap = math::sub(p, a);
    float d1 = math::dot(ab, ap), d2 = math::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return {1, 0, 0};
    Vector3 bp = math::sub(p, b);
    float d3 = math::dot(ab, bp), d4 = math::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return {0, 1, 0};
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        float v = d1 - d3 != 0 ? d1 / (d1 - d3) : 0;
        return {1 - v, v, 0};
    }
    Vector3 cp = math::sub(p, c);
    float d5 = math::dot(ab, cp), d6 = math::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return {0, 0, 1};
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        float w = d2 - d6 != 0 ? d2 / (d2 - d6) : 0;
        return {1 - w, 0, w};
    }
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
        float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0, 1 - w, w};
    }
    float sum = va + vb + vc;
    return {va / sum, vb / sum, vc / sum};
}

InstanceRef makeMesh(lua_State* L, const MeshData* copyOf, bool fixedSize) {
    auto data = std::make_shared<MeshData>();
    const size_t bytes = copyOf ? memoryOf(*copyOf) : 0;
    if (!fitsMemory(L, envOf(L), bytes))
        return nullptr;
    data->charge.set(L, bytes);
    if (copyOf) {
        data->vertices = copyOf->vertices;
        data->normals = copyOf->normals;
        data->colors = copyOf->colors;
        data->uvs = copyOf->uvs;
        data->faces = copyOf->faces;
        data->bones = copyOf->bones;
        data->poses = copyOf->poses;
        data->triangles = copyOf->triangles;
    }
    data->fixedSize = fixedSize;
    InstanceRef object = createInstance(envOf(L), "EditableMesh");
    object->state = std::move(data);
    return object;
}

// made by Prostone - leakd.fr
InstanceRef makeBoxMesh(lua_State* L, const Vector3& size, bool fixedSize) {
    InstanceRef object = makeMesh(L, nullptr, fixedSize);
    MeshData& mesh = *meshOf(object);
    std::vector<uint32_t> at;
    for (int i = 0; i < 8; ++i)
        at.push_back(addVertex(L, mesh, {i & 1 ? size.x / 2 : -size.x / 2, i & 2 ? size.y / 2 : -size.y / 2, i & 4 ? size.z / 2 : -size.z / 2}));
    for (const std::array<int, 4>& side : {std::array{0, 4, 6, 2}, {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 2, 3, 1}, {4, 5, 7, 6}})
        addFace(L, mesh, {at[side[0]], at[side[1]], at[side[2]], at[side[3]]});
    return object;
}

InstanceRef makeMeshFrom(lua_State* L, const files::Mesh& file, bool fixedSize) {
    if (file.vertices.size() > kMaxVertices || file.faces.size() > size_t(kMaxTriangles) || file.faces.empty())
        return nullptr;
    InstanceRef object = makeMesh(L, nullptr, fixedSize);
    MeshData& mesh = *meshOf(object);
    std::map<std::array<float, 3>, uint32_t> places;
    std::vector<std::array<uint32_t, 4>> ids;
    for (const files::Vertex& v : file.vertices) {
        auto [at, fresh] = places.emplace(std::array{v.position.x, v.position.y, v.position.z}, 0);
        if (fresh)
            at->second = addVertex(L, mesh, v.position);
        auto unit = [](uint8_t c) { return float(c) / 255.0f; };
        ids.push_back({at->second, mesh.normals.add({v.normal, false}),
            mesh.colors.add({{unit(v.color[0]), unit(v.color[1]), unit(v.color[2])}, unit(v.color[3])}), mesh.uvs.add(v.uv)});
    }
    for (const auto& corners : file.faces) {
        MeshFace face;
        for (int kind = 0; kind < 4; ++kind)
            for (int c = 0; c < 3; ++c)
                setCorner(mesh, face, kind, c, ids[corners[c]][kind]);
        attach(mesh, mesh.faces.add(face));
        ++mesh.triangles;
    }
    mesh.normalsStale = true;
    account(L, mesh);
    return object;
}

MeshBounds meshBounds(const MeshData& mesh) {
    MeshBounds out;
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    Vector3 low{kInfinity, kInfinity, kInfinity}, high{-kInfinity, -kInfinity, -kInfinity};
    mesh.vertices.each([&](uint32_t, const MeshVertex& vertex) {
        const Vector3& p = vertex.position;
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    });
    out.size = math::sub(high, low);
    if (mesh.vertices.count)
        out.centre = math::scale(math::add(low, high), 0.5f);
    out.triangles = mesh.triangles;
    return out;
}

// LeakD Env Logger
std::vector<MeshTriangle> meshTriangles(const MeshData& mesh) {
    std::vector<MeshTriangle> out;
    out.reserve(size_t(mesh.triangles));
    mesh.faces.each([&](uint32_t, const MeshFace& face) {
        for (const auto& t : split(face)) {
            MeshTriangle triangle;
            for (int i = 0; i < 3; ++i) {
                triangle.position[i] = corner(mesh, face, t[i]);
                triangle.uv[i] = mesh.uvs[face.ids[kUV][t[i]]];
            }
            out.push_back(triangle);
        }
    });
    return out;
}

void openEditableMesh() {
    registerProperty(
        "EditableMesh", "FixedSize",
        [](lua_State* L, const InstanceRef& self) {
            const MeshData* mesh = meshOf(self);
            lua_pushboolean(L, mesh && mesh->fixedSize);
        },
        nullptr);
    const std::pair<const char*, lua_CFunction> methods[] = {
        {"AddVertex", addVertexMethod}, {"AddNormal", addNormal}, {"AddUV", addUV}, {"AddColor", addColor},
        {"AddTriangle", addTriangle}, {"AddFace", addFaceMethod}, {"RemoveFace", removeFaceMethod},
        {"GetPosition", getPosition}, {"SetPosition", setPosition}, {"GetNormal", getNormal}, {"SetNormal", setNormal},
        {"ResetNormal", resetNormal}, {"GetUV", getUV}, {"SetUV", setUV}, {"GetColor", getColor}, {"SetColor", setColor},
        {"GetColorAlpha", getColorAlpha}, {"SetColorAlpha", setColorAlpha},
        {"GetVertices", listAll<kVertex>}, {"GetNormals", listAll<kNormal>}, {"GetColors", listAll<kColor>},
        {"GetUVs", listAll<kUV>}, {"GetFaces", listAll<kFace>}, {"GetBones", listAll<kBone>},
        {"IdDebugString", idDebugString},
        {"GetFaceVertices", getFaceIds<kVertex>}, {"GetFaceNormals", getFaceIds<kNormal>},
        {"GetFaceColors", getFaceIds<kColor>}, {"GetFaceUVs", getFaceIds<kUV>},
        {"SetFaceVertices", setFaceIds<kVertex>}, {"SetFaceNormals", setFaceIds<kNormal>},
        {"SetFaceColors", setFaceIds<kColor>}, {"SetFaceUVs", setFaceIds<kUV>},
        {"GetVertexFaceNormal", getVertexFaceId<kNormal>}, {"GetVertexFaceColor", getVertexFaceId<kColor>},
        {"GetVertexFaceUV", getVertexFaceId<kUV>}, {"SetVertexFaceNormal", setVertexFaceId<kNormal>},
        {"SetVertexFaceColor", setVertexFaceId<kColor>}, {"SetVertexFaceUV", setVertexFaceId<kUV>},
        {"GetVertexFaces", getVertexIds<kFace>}, {"GetVertexNormals", getVertexIds<kNormal>},
        {"GetVertexColors", getVertexIds<kColor>}, {"GetVertexUVs", getVertexIds<kUV>},
        {"GetFacesWithNormal", getFacesWith<kNormal>}, {"GetFacesWithColor", getFacesWith<kColor>},
        {"GetFacesWithUV", getFacesWith<kUV>}, {"GetVerticesWithNormal", getVerticesWith<kNormal>},
        {"GetVerticesWithColor", getVerticesWith<kColor>}, {"GetVerticesWithUV", getVerticesWith<kUV>},
        {"GetFacesWithAttribute", getFacesWithAttribute}, {"GetVerticesWithAttribute", getVerticesWithAttribute},
        {"GetAdjacentFaces", getAdjacentFaces}, {"GetAdjacentVertices", getAdjacentVertices},
        {"RemoveUnused", removeUnused}, {"MergeVertices", mergeVertices}, {"Triangulate", triangulate},
        {"Clear", clearMesh}, {"Destroy", destroyMesh},
        {"BatchAdd", batchAdd}, {"BatchRemove", batchRemove}, {"BatchGetValues", batchGetValues},
        {"BatchSetValues", batchSetValues}, {"BatchGetFaceAttributes", batchGetFaceAttributes},
        {"BatchSetFaceAttributes", batchSetFaceAttributes}, {"BatchGetVertexAttributes", batchGetVertexAttributes},
        {"BatchGetVertexFaceAttributes", batchGetVertexFaceAttributes},
        {"BatchSetVertexFaceAttributes", batchSetVertexFaceAttributes},
        {"AddBone", addBone}, {"RemoveBone", removeBone}, {"GetBoneByName", getBoneByName},
        {"GetBoneName", getBoneName}, {"SetBoneName", setBoneName}, {"GetBoneCFrame", getBoneCFrame},
        {"SetBoneCFrame", setBoneCFrame}, {"GetBoneParent", getBoneParent}, {"SetBoneParent", setBoneParent},
        {"GetBoneIsVirtual", getBoneIsVirtual}, {"SetBoneIsVirtual", setBoneIsVirtual},
        {"GetVertexBones", getVertexBones}, {"SetVertexBones", setVertexBones},
        {"GetVertexBoneWeights", getVertexBoneWeights}, {"SetVertexBoneWeights", setVertexBoneWeights},
        {"SetFacsPose", setFacsPose}, {"SetFacsBonePose", setFacsBonePose},
        {"SetFacsCorrectivePose", setFacsCorrectivePose}, {"GetFacsPose", getFacsPose},
        {"GetFacsCorrectivePose", getFacsCorrectivePose}, {"GetFacsPoses", getFacsPoses},
        {"GetFacsCorrectivePoses", getFacsCorrectivePoses},
        {"GetSize", getSize}, {"GetCenter", getCenter}, {"FindClosestVertex", findClosestVertex},
        {"FindVerticesWithinSphere", findVerticesWithinSphere},
        {"FindClosestPointOnSurface", findClosestPointOnSurface}, {"RaycastLocal", raycastLocal}};
    for (const auto& [name, fn] : methods)
        registerMethod("EditableMesh", name, fn);
}

// by LeakD
}
