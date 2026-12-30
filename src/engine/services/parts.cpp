// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/camera.h"
#include "engine/services/common.h"
#include "engine/services/geometry.h"
#include "engine/services/gui.h"
#include "engine/services/physics_api.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <utility>
#include <unordered_map>
#include <unordered_set>

namespace rbx::services {

CFrame extentsFrame(const Instance& part);
std::optional<PhysicalProperties> variantPhysics(const Instance& part);

namespace {

namespace math = dt::math;

constexpr float kPi = 3.14159274f;
constexpr float kDegrees = 57.29577951308232f;
constexpr int kXYZ = 0, kYXZ = 3;

char kBrickColorNew;

Vector3 rotate(const CFrame& cf, const Vector3& v) { return math::apply(cf.r, v); }
Vector3 unrotate(const CFrame& cf, const Vector3& v) { return math::apply(math::transpose(cf.r), v); }

Vector3 attachmentDegrees(const math::Mat& r, int order, bool world) {
    Vector3 a = frameDegrees(r, order);
    if (const float sine = order == kYXZ ? -r[5] : r[2]; world && std::fabs(sine) < 1)
        (order == kYXZ ? a.x : a.y) = float(std::asin(double(sine))) * 180.0f / kPi;
    return a;
}

Vector3 eulerDegrees(const CFrame& cf, int order) {
    auto shown = [](float v) {
        const float r = float(std::round(double(v) * 1000) / 1000) + 0.0f;
        return r == -180 ? 180.0f : r;
    };
    const Vector3 a = frameDegrees(cf.r, order);
    return {shown(a.x), shown(a.y), shown(a.z)};
}

// by Prostone
void followCharacter(lua_State* L, const InstanceRef& model, const Vector3& delta) {
    Env& env = envOf(L);
    InstanceRef workspace = getService(env, "Workspace");
    InstanceRef camera = workspace ? link(*workspace, "CurrentCamera") : nullptr;
    if (!camera || link(*camera, "CameraSubject") != model->findFirstChildOfClass("Humanoid"))
        return;
    for (const char* key : {"CFrame", "Focus"}) {
        CFrame cf = cframeOf(*camera, key);
        cf.position = math::add(cf.position, delta);
        setProperty(L, camera, key, cf);
    }
}

[[noreturn]] void assignError(lua_State* L, const char* property, const char* expected, int idx) {
    raiseError(L, std::string("Unable to assign property ") + property + ". " + expected + " expected, got " + luaL_typename(L, idx));
}

Vector3 vectorValue(lua_State* L, int idx, const char* property) {
    if (const float* v = lua_tovector(L, idx))
        return {v[0], v[1], v[2]};
    assignError(L, property, "Vector3", idx);
}

template <class T>
T datatypeValue(lua_State* L, int idx, const char* property, const char* expected) {
    std::optional<Variant> v = dt::toVariant(L, idx);
    if (v)
        if (const T* p = std::get_if<T>(&*v))
            return *p;
    assignError(L, property, expected, idx);
}

}
void guiPartSized(lua_State* L, const InstanceRef& part);
namespace {

void setSize(lua_State* L, const InstanceRef& part, Vector3 size) {
    if (!std::isfinite(size.x) || !std::isfinite(size.y) || !std::isfinite(size.z))
        return;
    const Vector3 asked = size, old = partSize(*part);
    auto clamp = [](float v) { return std::min(std::max(v, 0.001f), 2048.0f); };
    size = {clamp(size.x), clamp(size.y), clamp(size.z)};
    if (part->isA("TrussPart")) {
        float* side[3] = {&size.x, &size.y, &size.z};
        if (std::count_if(side, side + 3, [](const float* v) { return *v == 2; }) < 2) {
            float** longest = std::max_element(side, side + 3, [](const float* a, const float* b) { return *a < *b; });
            for (float*& v : side)
                *v = &v == longest ? std::max(*v, 2.0f) : 2.0f;
        }
    }
    part->properties.erase("Mass");
    auto same = [](const Vector3& a, const Vector3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    if (same(size, old) && !same(size, asked))
        tellPropertyChanged(L, part, "Size");
    setProperty(L, part, "Size", size);
    if (!same(size, old))
        guiPartSized(L, part);
}

// made by Prostone - leakd.fr
Color3 colorOfBrick(lua_State* L, BrickColor brick) {
    pushKept(L, &kBrickColorNew);
    lua_pushinteger(L, brick.number);
    lua_call(L, 1, 1);
    lua_getfield(L, -1, "Color");
    std::optional<Variant> color = dt::toVariant(L, -1);
    lua_pop(L, 2);
    const Color3* c = color ? std::get_if<Color3>(&*color) : nullptr;
    return c ? *c : Color3{};
}

BrickColor brickOfColor(lua_State* L, Color3 color) {
    pushKept(L, &kBrickColorNew);
    dt::push(L, color);
    lua_call(L, 1, 1);
    std::optional<Variant> brick = dt::toVariant(L, -1);
    lua_pop(L, 1);
    const BrickColor* b = brick ? std::get_if<BrickColor>(&*brick) : nullptr;
    return b ? *b : BrickColor{};
}

Color3 partColor(const Instance& part) {
    Variant v = getProperty(part, "Color");
    const Color3* c = std::get_if<Color3>(&v);
    return c ? *c : Color3{163.0f / 255, 162.0f / 255, 165.0f / 255};
}

Color3 inBytes(const Color3& color) {
    auto byte = [](float v) {
        float scaled = v * 255.0f;
        return float(uint8_t(scaled > -2147483648.0f && scaled < 2147483648.0f ? int32_t(scaled) : 0)) / 255.0f;
    };
    return {byte(color.r), byte(color.g), byte(color.b)};
}

void paint(lua_State* L, const InstanceRef& part, BrickColor brick, const Color3& color) {
    const bool named = storeProperty(L, part, "BrickColor", brick);
    if (storeProperty(L, part, "Color", color) || named)
        tellChanges(L, part, "BrickColor Color");
}

void setColor(lua_State* L, const InstanceRef& part, Color3 color) {
    color = inBytes(color);
    paint(L, part, brickOfColor(L, color), color);
}

// LeakD Env Logger
void setBrickColor(lua_State* L, const InstanceRef& part, BrickColor brick) {
    Color3 color = colorOfBrick(L, brick);
    for (float* v : {&color.r, &color.g, &color.b})
        *v = std::round(*v * 255.0f) / 255.0f;
    paint(L, part, brick, color);
}

void pushVelocity(lua_State* L, const InstanceRef& part, const char* name) {
    dt::push(L, vectorOf(*assemblyRoot(envOf(L), part), name));
}

void setVelocity(lua_State* L, const InstanceRef& part, const char* name, const Vector3& velocity) {
    setProperty(L, assemblyRoot(envOf(L), part), name, velocity);
}

template <class Write>
void tellVelocity(lua_State* L, const InstanceRef& part, const char* told, const char* name, Write write) {
    const Vector3 before = vectorOf(*assemblyRoot(envOf(L), part), name);
    write();
    if (const Vector3 now = vectorOf(*assemblyRoot(envOf(L), part), name); now.x != before.x || now.y != before.y || now.z != before.z)
        tellChanges(L, part, told);
}

Vector3 velocityOf(Env& env, const InstanceRef& part, const Vector3& point) {
    const InstanceRef root = assemblyRoot(env, part);
    const Vector3 arm = math::sub(math::sub(point, partCFrame(*root).position), centreFromRoot(env, part));
    return math::add(vectorOf(*root, "AssemblyLinearVelocity"), math::cross(vectorOf(*root, "AssemblyAngularVelocity"), arm));
}

void setRootVelocity(lua_State* L, const InstanceRef& part, std::optional<Vector3> linear, std::optional<Vector3> angular) {
    Env& env = envOf(L);
    const InstanceRef root = assemblyRoot(env, part);
    const Vector3 place = partCFrame(*root).position, arm = math::neg(centreFromRoot(env, root));
    const Vector3 wanted = linear ? *linear : velocityOf(env, root, place);
    if (angular)
        setProperty(L, root, "AssemblyAngularVelocity", *angular);
    setProperty(L, root, "AssemblyLinearVelocity", math::sub(wanted, math::cross(vectorOf(*root, "AssemblyAngularVelocity"), arm)));
}

void currentPhysicalProperties(lua_State* L, const InstanceRef& part) {
    Variant custom = getProperty(*part, "CustomPhysicalProperties");
    if (std::holds_alternative<PhysicalProperties>(custom) || enumNumber(*part, "Material") != 256 || variantPhysics(*part))
        dt::push(L, physicalOf(*part));
    else
        dt::push(L, getProperty(*part, "CurrentPhysicalProperties"));
}

// by LeakD
CFrame sound(const CFrame& cf) {
    bool finite = std::isfinite(cf.position.x) && std::isfinite(cf.position.y) && std::isfinite(cf.position.z);
    for (float value : cf.r)
        finite = finite && std::isfinite(value);
    if (finite)
        return straightened(cf, kFrameError);
    CFrame nowhere;
    nowhere.position = {0, -1000000, 0};
    return nowhere;
}

void putPart(lua_State* L, const InstanceRef& part, const CFrame& cframe) {
    if (characterOf(part)) {
        movePart(L, part, cframe);
        return;
    }
    physicsPlaced(envOf(L), part);
    storeCFrame(L, part, sound(cframe));
    rebaseJoints(L, part);
}

CFrame seenCFrame(lua_State* L, const InstanceRef& part) {
    jointsSettled(envOf(L), part);
    return partCFrame(*part);
}

void registerPartProperties() {
    auto get = [](const char* name, PropertyGetter getter, PropertySetter setter) {
        registerProperty("BasePart", name, getter, setter);
    };
    get(
        "CFrame", [](lua_State* L, const InstanceRef& s) { dt::push(L, seenCFrame(L, s)); },
        [](lua_State* L, const InstanceRef& s, int idx) { movePart(L, s, datatypeValue<CFrame>(L, idx, "CFrame", "CoordinateFrame")); });
    get(
        "Position", [](lua_State* L, const InstanceRef& s) { dt::push(L, seenCFrame(L, s).position); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            CFrame cf = partCFrame(*s);
            cf.position = vectorValue(L, idx, "Position");
            putPart(L, s, cf);
        });
    get(
        "Orientation", [](lua_State* L, const InstanceRef& s) { dt::push(L, eulerDegrees(seenCFrame(L, s), kYXZ)); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            CFrame cf = partCFrame(*s);
            cf.r = frameFromDegrees(vectorValue(L, idx, "Orientation"), kYXZ);
            putPart(L, s, cf);
        });
    get(
        "Rotation", [](lua_State* L, const InstanceRef& s) { dt::push(L, eulerDegrees(seenCFrame(L, s), kXYZ)); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            CFrame cf = partCFrame(*s);
            cf.r = frameFromDegrees(vectorValue(L, idx, "Rotation"), kXYZ);
            putPart(L, s, cf);
        });
    get(
        "Size", [](lua_State* L, const InstanceRef& s) { dt::push(L, partSize(*s)); },
        [](lua_State* L, const InstanceRef& s, int idx) { setSize(L, s, vectorValue(L, idx, "Size")); });
    get(
        "Color", [](lua_State* L, const InstanceRef& s) { dt::push(L, partColor(*s)); },
        [](lua_State* L, const InstanceRef& s, int idx) { setColor(L, s, datatypeValue<Color3>(L, idx, "Color", "Color3")); });
    get(
        "BrickColor",
        [](lua_State* L, const InstanceRef& s) { dt::push(L, getProperty(*s, "BrickColor")); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            setBrickColor(L, s, datatypeValue<BrickColor>(L, idx, "BrickColor", "BrickColor"));
        });
    get("Mass", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, partMass(*s)); }, nullptr);
    get("CurrentPhysicalProperties", currentPhysicalProperties, nullptr);
    get("AssemblyMass", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, assemblyMass(envOf(L), s)); }, nullptr);
    get(
        "AssemblyCenterOfMass",
        [](lua_State* L, const InstanceRef& s) { dt::push(L, assemblyCentre(envOf(L), s)); }, nullptr);
    get(
        "AssemblyRootPart",
        [](lua_State* L, const InstanceRef& s) { pushInstance(L, inWorld(*s) ? assemblyRoot(envOf(L), s) : nullptr); }, nullptr);
    get("ExtentsSize", [](lua_State* L, const InstanceRef& s) { dt::push(L, extentsOf(*s)); }, nullptr);
    get("ExtentsCFrame", [](lua_State* L, const InstanceRef& s) { dt::push(L, extentsFrame(*s)); }, nullptr);
    get(
        "AssemblyLinearVelocity",
        [](lua_State* L, const InstanceRef& s) { pushVelocity(L, s, "AssemblyLinearVelocity"); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            setVelocity(L, s, "AssemblyLinearVelocity", vectorValue(L, idx, "AssemblyLinearVelocity"));
        });
    get(
        "Velocity", [](lua_State* L, const InstanceRef& s) { dt::push(L, velocityOf(envOf(L), s, partCFrame(*s).position)); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            const Vector3 given = vectorValue(L, idx, "Velocity");
            tellVelocity(L, s, "Velocity", "AssemblyLinearVelocity", [&] { setRootVelocity(L, s, given, std::nullopt); });
        });
    get(
        "AssemblyAngularVelocity",
        [](lua_State* L, const InstanceRef& s) { pushVelocity(L, s, "AssemblyAngularVelocity"); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            setVelocity(L, s, "AssemblyAngularVelocity", vectorValue(L, idx, "AssemblyAngularVelocity"));
        });
    get(
        "RotVelocity", [](lua_State* L, const InstanceRef& s) { pushVelocity(L, s, "AssemblyAngularVelocity"); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            const Vector3 given = vectorValue(L, idx, "RotVelocity");
            tellVelocity(L, s, "RotVelocity", "AssemblyAngularVelocity", [&] { setRootVelocity(L, s, std::nullopt, given); });
        });
}

// Discord: prostone_hel - leakd.fr
CFrame attachmentWorld(const Instance& attachment) {
    CFrame world = cframeOf(attachment, "CFrame");
    for (InstanceRef at = attachment.parent.lock(); at; at = at->parent.lock()) {
        if (at->isA("BasePart"))
            return math::compose(partCFrame(*at), world);
        if (at->isA("Bone"))
            return math::compose(transformedBoneWorld(*at), world);
        if (!at->isA("Attachment"))
            break;
        world = math::compose(cframeOf(*at, "CFrame"), world);
    }
    return math::compose(CFrame{}, world);
}

CFrame attachmentBase(const Instance& attachment) {
    InstanceRef parent = attachment.parent.lock();
    if (parent && parent->isA("BasePart"))
        return partCFrame(*parent);
    if (parent && parent->isA("Bone"))
        return transformedBoneWorld(*parent);
    return parent && parent->isA("Attachment") ? attachmentWorld(*parent) : CFrame{};
}

enum class Placed { CFrame, Position, Orientation, Rotation, Axis, SecondaryAxis };

struct AttachmentProperty {
    const char* name;
    Placed what;
    bool world;
};
constexpr AttachmentProperty kAttachmentProperties[] = {{"CFrame", Placed::CFrame, false}, {"Position", Placed::Position, false},
    {"Orientation", Placed::Orientation, false}, {"Rotation", Placed::Rotation, false}, {"Axis", Placed::Axis, false},
    {"SecondaryAxis", Placed::SecondaryAxis, false}, {"WorldCFrame", Placed::CFrame, true}, {"WorldPosition", Placed::Position, true},
    {"WorldOrientation", Placed::Orientation, true}, {"WorldRotation", Placed::Rotation, true}, {"WorldAxis", Placed::Axis, true},
    {"WorldSecondaryAxis", Placed::SecondaryAxis, true}};

Variant attachmentValue(const Instance& attachment, const AttachmentProperty& property) {
    const CFrame cf = property.world ? attachmentWorld(attachment) : cframeOf(attachment, "CFrame");
    switch (property.what) {
    case Placed::CFrame: return cf;
    case Placed::Position: return cf.position;
    case Placed::Orientation: return attachmentDegrees(fromAxes(math::column(cf.r, 0), math::column(cf.r, 1)), kYXZ, property.world);
    case Placed::Rotation: return attachmentDegrees(fromAxes(math::column(cf.r, 0), math::column(cf.r, 1)), kXYZ, property.world);
    case Placed::Axis: return math::column(cf.r, 0);
    default: return math::column(cf.r, 1);
    }
}

// by LeakD - leakd.fr
bool sameFrame(const CFrame& a, const CFrame& b) {
    return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z && a.r == b.r;
}

void placeAttachment(lua_State* L, const InstanceRef& attachment, const CFrame& cf, std::initializer_list<const char*> turned, bool moved) {
    if (sameFrame(cframeOf(*attachment, "CFrame"), cf))
        return;
    auto tell = [&](const std::string& name) {
        fire(L, attachment, "Changed", {name});
        fire(L, attachment, "Changed", {"World" + name});
    };
    for (const char* name : turned)
        tell(name);
    if (moved)
        tell("Position");
    setProperty(L, attachment, "CFrame", cf);
    fire(L, attachment, "Changed", {std::string("WorldCFrame")});
}

void writeAttachment(lua_State* L, const InstanceRef& attachment, const AttachmentProperty& property, const Variant& value) {
    CFrame cf = cframeOf(*attachment, "CFrame");
    const CFrame base = property.world ? attachmentBase(*attachment) : CFrame{};
    auto local = [&](const Vector3& direction) { return property.world ? unrotate(base, direction) : direction; };
    switch (property.what) {
    case Placed::Position: {
        const Vector3& to = std::get<Vector3>(value);
        cf.position = property.world ? math::pointToObjectSpace(base, to) : to;
        placeAttachment(L, attachment, cf, {}, true);
        break;
    }
    case Placed::CFrame: {
        const CFrame& given = std::get<CFrame>(value);
        const CFrame to = property.world ? math::compose(math::inverse(base), given) : given;
        cf.position = to.position;
        turnAxis(cf.r, math::column(to.r, 0));
        turnSecondaryAxis(cf.r, math::column(to.r, 1));
        placeAttachment(L, attachment, cf, {"Axis", "SecondaryAxis", "Orientation"}, true);
        break;
    }
    case Placed::Axis:
        if (turnAxis(cf.r, local(std::get<Vector3>(value))))
            placeAttachment(L, attachment, cf, {"Axis", "SecondaryAxis", "Orientation"}, false);
        break;
    case Placed::SecondaryAxis:
        if (turnSecondaryAxis(cf.r, local(std::get<Vector3>(value))))
            placeAttachment(L, attachment, cf, {"SecondaryAxis", "Orientation"}, false);
        break;
    default: {
        const math::Mat to = frameFromDegrees(std::get<Vector3>(value), property.what == Placed::Orientation ? kYXZ : kXYZ);
        const bool axis = turnAxis(cf.r, local(math::column(to, 0)));
        if (property.world && axis)
            placeAttachment(L, attachment, cf, {"Axis", "SecondaryAxis", "Orientation"}, false);
        turnSecondaryAxis(cf.r, local(math::column(to, 1)));
        if (axis && !property.world)
            placeAttachment(L, attachment, cf, {"Axis", "SecondaryAxis", "Orientation"}, false);
        else
            placeAttachment(L, attachment, cf, {"SecondaryAxis", "Orientation"}, false);
    }
    }
}

// leakd.fr
const AttachmentProperty* attachmentProperty(const Instance& inst, std::string_view name) {
    if (inst.isA("Attachment"))
        for (const AttachmentProperty& property : kAttachmentProperties)
            if (name == property.name)
                return &property;
    return nullptr;
}

template <size_t I>
void getAttachment(lua_State* L, const InstanceRef& s) {
    dt::push(L, attachmentValue(*s, kAttachmentProperties[I]));
}

template <size_t I>
void setAttachment(lua_State* L, const InstanceRef& s, int idx) {
    constexpr AttachmentProperty property = kAttachmentProperties[I];
    if constexpr (property.what == Placed::CFrame)
        writeAttachment(L, s, property, datatypeValue<CFrame>(L, idx, property.name, "CoordinateFrame"));
    else
        writeAttachment(L, s, property, vectorValue(L, idx, property.name));
}

template <size_t... I>
void registerAttachmentProperties(std::index_sequence<I...>) {
    (registerProperty("Attachment", kAttachmentProperties[I].name, getAttachment<I>,
         kAttachmentProperties[I].what == Placed::Rotation && kAttachmentProperties[I].world ? nullptr : setAttachment<I>),
        ...);
}

Vector3 reachOf(const Instance& part, const CFrame& cf) {
    const Vector3 half = math::scale(extentsOf(part), 0.5f);
    const auto& r = cf.r;
    return {std::fabs(r[0]) * half.x + std::fabs(r[1]) * half.y + std::fabs(r[2]) * half.z,
        std::fabs(r[3]) * half.x + std::fabs(r[4]) * half.y + std::fabs(r[5]) * half.z,
        std::fabs(r[6]) * half.x + std::fabs(r[7]) * half.y + std::fabs(r[8]) * half.z};
}

void worldBounds(const InstanceRef& part, Vector3& low, Vector3& high) {
    const CFrame cf = extentsFrame(*part);
    const Vector3 extent = reachOf(*part, cf);
    low = math::sub(cf.position, extent);
    high = math::add(cf.position, extent);
}

struct Box {
    CFrame cframe;
    Vector3 size;
};

// by Prostone
Box boxAround(const CFrame& frame, const std::vector<InstanceRef>& parts) {
    const float inf = std::numeric_limits<float>::infinity();
    Vector3 low{inf, inf, inf}, high{-inf, -inf, -inf};
    const CFrame toFrame = math::inverse(frame);
    for (const InstanceRef& part : parts) {
        const CFrame at = math::compose(toFrame, extentsFrame(*part));
        const Vector3 reach = reachOf(*part, at), from = math::sub(at.position, reach), to = math::add(at.position, reach);
        low = {std::min(low.x, from.x), std::min(low.y, from.y), std::min(low.z, from.z)};
        high = {std::max(high.x, to.x), std::max(high.y, to.y), std::max(high.z, to.z)};
    }
    if (!(low.x <= high.x))
        return {frame, {}};
    return {{math::add(rotate(frame, math::scale(math::add(low, high), 0.5f)), frame.position), frame.r}, math::sub(high, low)};
}

std::atomic<bool> turnersKept{false};

InstanceRef turnerOf(const InstanceRef& model, const std::vector<InstanceRef>& parts) {
    if (InstanceRef primary = link(*model, "PrimaryPart"))
        return primary;
    if (InstanceRef kept = model->turner.lock())
        return kept;
    InstanceRef widest;
    float most = -1;
    for (const InstanceRef& part : parts) {
        const Vector3 reach = reachOf(*part, partCFrame(*part));
        if (const float ground = reach.x * reach.z; ground > most || !widest) {
            most = ground;
            widest = part;
        }
    }
    model->turner = widest;
    turnersKept = true;
    return widest;
}

CFrame ownPivot(const InstanceRef& model) {
    if (model->properties.count("WorldPivot"))
        return cframeOf(*model, "WorldPivot");
    const std::vector<InstanceRef> parts = partsUnder(model);
    return parts.empty() ? CFrame{} : boxAround(partCFrame(*turnerOf(model, parts)), parts).cframe;
}

Box boundingBox(const InstanceRef& model) { return boxAround(worldPivot(model), partsUnder(model)); }

// made by Prostone - leakd.fr
}

static void turnersLeave(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to) {
    const bool parts = L && from && std::any_of(subtree.begin(), subtree.end(), [](const InstanceRef& i) { return i->isA("BasePart"); });
    if (!parts && !turnersKept)
        return;
    std::vector<InstanceRef> left, entered;
    for (InstanceRef a = from; a; a = a->parent.lock())
        left.push_back(a);
    for (InstanceRef a = to; a; a = a->parent.lock())
        entered.push_back(a);
    for (; !left.empty() && !entered.empty() && left.back() == entered.back(); left.pop_back())
        entered.pop_back();
    for (const InstanceRef& a : entered)
        a->turner.reset();
    for (const InstanceRef& a : left) {
        a->turner.reset();
        if (!parts || !a->isA("Model"))
            continue;
        const InstanceRef primary = link(*a, "PrimaryPart");
        if (primary && std::find(subtree.begin(), subtree.end(), primary) != subtree.end()) {
            setProperty(L, a, "WorldPivot", worldPivot(primary));
            setProperty(L, a, "PrimaryPart", InstanceRef{});
        }
    }
}

void humanoidsMoved();
void subtreeLeaves(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to) {
    turnersLeave(L, subtree, from, to);
    if (!subtree.empty() && std::string_view(subtree.front()->cls->name) == "Humanoid")
        humanoidsMoved();
}

CFrame worldPivot(const InstanceRef& inst) {
    if (inst->isA("Attachment"))
        return attachmentWorld(*inst);
    if (inst->isA("BasePart"))
        return math::compose(partCFrame(*inst), cframeOf(*inst, "PivotOffset"));
    if (inst->isA("Camera"))
        return cframeOf(*inst, "CFrame");
    if (InstanceRef primary = link(*inst, "PrimaryPart"))
        return worldPivot(primary);
    return ownPivot(inst);
}

// LeakD Env Logger
namespace {

enum class Told { All, PartCFrames, PartsAlone };

using Move = std::function<CFrame(const Instance&, const CFrame&)>;

Move fromTo(const CFrame& from, const CFrame& to) {
    return [back = math::inverse(from), to](const Instance&, const CFrame& cf) { return math::compose(to, math::compose(back, cf)); };
}

void carry(lua_State* L, const InstanceRef& root, const Move& move, const CFrame* kept = nullptr, Told told = Told::All) {
    const Vector3 before = worldPivot(root).position;
    const auto placed = [&](const InstanceRef& inst, const CFrame& cf) { return straightened(move(*inst, cf), kFrameError); };
    if (root->isA("BasePart"))
        storeCFrame(L, root, placed(root, partCFrame(*root)));
    std::vector<InstanceRef> inside;
    root->collectDescendants(inside);
    for (const InstanceRef& inst : inside)
        if (inst->isA("BasePart") && !inst->isA("Terrain"))
            storeCFrame(L, inst, placed(inst, partCFrame(*inst)), told == Told::PartCFrames);
        else if (told != Told::PartsAlone && inst->isA("Model") && inst->properties.count("WorldPivot"))
            setProperty(L, inst, "WorldPivot", placed(inst, cframeOf(*inst, "WorldPivot")));
    if (root->isA("Model")) {
        const bool stored = root->properties.count("WorldPivot") != 0;
        if (kept && !stored) {
            root->properties["WorldPivot"] = *kept;
            fireChanged(L, root, "WorldPivot");
        } else if (kept || (stored && told != Told::PartsAlone)) {
            setProperty(L, root, "WorldPivot", kept ? *kept : placed(root, cframeOf(*root, "WorldPivot")));
        }
        if (root->findFirstChildOfClass("Humanoid"))
            followCharacter(L, root, math::sub(worldPivot(root).position, before));
    }
}

struct Carried {
    struct Place {
        CFrame in, at;
    };
    CFrame pivot;
    std::unordered_map<uint64_t, Place> places;
};

void carryBy(lua_State* L, const InstanceRef& root, const Vector3& way, Told told = Told::All) {
    CFrame delta;
    delta.position = way;
    carry(L, root, fromTo({}, delta), nullptr, told);
}

// by LeakD
void pivotTo(lua_State* L, const InstanceRef& inst, const CFrame& target) {
    if (inst->isA("Camera")) {
        setProperty(L, inst, "CFrame", target);
        return;
    }
    const CFrame from = worldPivot(inst);
    const Told told = inst->isA("Model") ? Told::PartCFrames : Told::All;
    if (inst->cls->name != std::string_view("Model"))
        return carry(L, inst, fromTo(from, target), &target, told);
    Carried last = std::exchange(stateOf<Carried>(inst), {}), now;
    if (!sameFrame(last.pivot, from))
        last.places.clear();
    const CFrame back = math::inverse(from);
    carry(L, inst, [&](const Instance& one, const CFrame& at) {
        const auto known = last.places.find(one.id);
        const CFrame in = known != last.places.end() && sameFrame(known->second.at, at) ? known->second.in : math::compose(back, at);
        const CFrame to = straightened(math::compose(target, in), kFrameError);
        now.places[one.id] = {in, to};
        return to;
    }, &target, told);
    now.pivot = worldPivot(inst);
    stateOf<Carried>(inst) = std::move(now);
}

int getPivot(lua_State* L) {
    jointsSettled(envOf(L), self(L));
    dt::push(L, worldPivot(self(L)));
    return 1;
}

int pivotToMethod(lua_State* L) {
    pivotTo(L, self(L), checkCFrame(L, 2));
    return 0;
}

int getBoundingBox(lua_State* L) {
    Box box = boundingBox(self(L));
    dt::push(L, box.cframe);
    dt::push(L, box.size);
    return 2;
}

int getExtentsSize(lua_State* L) {
    dt::push(L, boundingBox(self(L)).size);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int getModelCFrame(lua_State* L) {
    dt::push(L, boundingBox(self(L)).cframe);
    return 1;
}

InstanceRef requirePrimary(lua_State* L, const InstanceRef& model, const char* method) {
    InstanceRef primary = link(*model, "PrimaryPart");
    if (!primary || !primary->isDescendantOf(model.get()))
        raiseError(L, std::string("Model:") + method +
                          "() failed because no PrimaryPart has been set, or the PrimaryPart no longer exists. "
                          "Please set Model.PrimaryPart before using this.");
    return primary;
}

int getPrimaryPartCFrame(lua_State* L) {
    dt::push(L, partCFrame(*requirePrimary(L, self(L), "GetPrimaryPartCFrame")));
    return 1;
}

int setPrimaryPartCFrame(lua_State* L) {
    InstanceRef model = self(L);
    CFrame target = checkCFrame(L, 2);
    InstanceRef primary = requirePrimary(L, model, "SetPrimaryPartCFrame");
    const CFrame from = partCFrame(*primary);
    const math::Mat turn = math::mul(target.r, math::transpose(from.r));
    carry(L, model, [&](const Instance&, const CFrame& at) {
        return CFrame{math::add(target.position, math::apply(turn, math::sub(at.position, from.position))), math::mul(turn, at.r)};
    });
    setProperty(L, model, "WorldPivot", worldPivot(primary));
    return 0;
}

struct Solid {
    geometry::Shape whole;
    const geometry::Pieces* pieces = nullptr;
    explicit Solid(const Instance& part, bool faces = true) : pieces(geometry::piecesOf(part)) {
        if (!pieces || pieces->boxed) {
            whole = geometry::shapeOf(part, faces);
            pieces = nullptr;
        }
    }
    template <class F>
    bool any(F f) const {
        return pieces ? std::any_of(pieces->shapes.begin(), pieces->shapes.end(), f) : f(whole);
    }
};

// by LeakD - leakd.fr
constexpr float kIgnoredOverlap = 0.000199999995f;

bool meet(const geometry::Shape& a, const CFrame& at, const geometry::Shape& b, const CFrame& bt, float margin) {
    geometry::Manifold contacts;
    return geometry::collide(a, at, b, bt, margin, contacts);
}

bool shapesMeet(const geometry::Shape& a, const CFrame& at, const geometry::Shape& b, const CFrame& bt, float margin) {
    using geometry::Kind;
    if (a.kind == Kind::Ball && b.kind == Kind::Ball) {
        const Vector3 apart = math::sub(bt.position, at.position);
        const float reach = a.radius + b.radius + margin;
        return math::dot(apart, apart) < reach * reach;
    }
    const auto exact = [](const geometry::Shape& one) {
        return one.kind == Kind::Hull || one.kind == Kind::Cylinder;
    };
    if (exact(a) || exact(b))
        return geometry::within(a, at, b, bt, margin);
    geometry::Manifold contacts;
    if (!geometry::collide(a, at, b, bt, std::max(margin, 0.0f), contacts))
        return false;
    float nearest = std::numeric_limits<float>::infinity();
    for (int i = 0; i < contacts.count; ++i)
        nearest = std::min(nearest, contacts.points[i].separation);
    return margin > 0 ? nearest <= margin : nearest < margin;
}

bool partsMeet(const Solid& a, const CFrame& at, const Solid& b, const CFrame& bt, float margin) {
    return a.any([&](const geometry::Shape& p) { return b.any([&](const geometry::Shape& q) { return shapesMeet(p, at, q, bt, margin); }); });
}

float riseOver(const std::vector<InstanceRef>& movers, const std::vector<InstanceRef>& others, const Vector3& way) {
    constexpr int kMostSteps = 100;
    float rise = 0;
    for (int step = 0; step < kMostSteps; ++step) {
        float more = 0;
        for (const InstanceRef& mover : movers) {
            const Solid shape(*mover);
            CFrame at = partCFrame(*mover);
            const Vector3 up = math::add(way, {0, rise, 0});
            at.position = math::add(at.position, up);
            Vector3 low, high;
            worldBounds(mover, low, high);
            low = math::add(low, up);
            high = math::add(high, up);
            for (const InstanceRef& other : others) {
                Vector3 from, to;
                worldBounds(other, from, to);
                if (from.x >= high.x || to.x <= low.x || from.y >= high.y || to.y <= low.y || from.z >= high.z || to.z <= low.z)
                    continue;
                const Solid solid(*other);
                const CFrame where = partCFrame(*other);
                if (!partsMeet(shape, at, solid, where, -kIgnoredOverlap))
                    continue;
                const float over = to.y - low.y + 1;
                CFrame above = at;
                above.position.y += over;
                shape.any([&](const geometry::Shape& p) {
                    return solid.any([&](const geometry::Shape& q) {
                        geometry::Cast met;
                        if (geometry::cast(p, above, {0, -over - 1, 0}, q, where, {}, met))
                            more = std::max(more, over - met.distance);
                        return false;
                    });
                });
            }
        }
        if (!(more > 0))
            break;
        rise += more;
    }
    return rise;
}

// leakd.fr
InstanceRef worldOf(const InstanceRef& inst) {
    InstanceRef world = inst->parent.lock();
    while (world && !world->isA("WorldRoot"))
        world = world->parent.lock();
    return world;
}

int moveTo(lua_State* L) {
    const InstanceRef model = self(L);
    const Vector3 position = checkVector(L, 2);
    const InstanceRef world = model->isA("WorldRoot") ? model : worldOf(model);
    const std::vector<InstanceRef> parts = partsUnder(model);
    if (!world || parts.empty())
        return 0;
    jointsSettled(envOf(L));
    Vector3 way = math::sub(position, worldPivot(model).position);
    std::vector<InstanceRef> movers, others;
    for (const InstanceRef& part : parts)
        if (flag(*part, "CanCollide"))
            movers.push_back(part);
    if (!movers.empty())
        for (const InstanceRef& part : partsOf(world))
            if (flag(*part, "CanCollide") && !part->isDescendantOf(model.get()))
                others.push_back(part);
    way.y += riseOver(movers, others, way);
    const bool own = link(*model, "PrimaryPart") || model->properties.count("WorldPivot");
    carryBy(L, model, way);
    if (!own) {
        CFrame pivot = worldPivot(model);
        pivot.position = math::add(pivot.position, way);
        setProperty(L, model, "WorldPivot", pivot);
    }
    return 0;
}

int translateBy(lua_State* L) {
    const Vector3 way = checkVector(L, 2);
    carryBy(L, self(L), way, Told::PartsAlone);
    return 0;
}

struct WorldPart {
    Instance* part;
    uint32_t writes = 0;
    Vector3 middle;
    double reach = 0;
};
struct WorldParts {
    uint64_t moves = 0;
    std::vector<WorldPart> parts;
};

// by Prostone
std::vector<WorldPart>& partsIn(const InstanceRef& world) {
    static thread_local std::vector<WorldPart> none;
    const Instance* top = world.get();
    while (const InstanceRef above = top->parent.lock())
        top = above.get();
    if (!top->isA("DataModel"))
        return none;
    WorldParts& known = stateOf<WorldParts>(world);
    if (known.moves != partsMoved()) {
        known.moves = partsMoved();
        known.parts.clear();
        for (const InstanceRef& part : partsOf(world))
            known.parts.push_back({part.get()});
    }
    return known.parts;
}

bool ballOf(WorldPart& known) {
    const Instance& part = *known.part;
    if (part.state)
        return false;
    if (known.writes != part.properties.writes()) {
        known.writes = part.properties.writes();
        known.middle = partCFrame(part).position;
        const Vector3 size = partSize(part);
        const double sides[3] = {std::max(size.x, 0.05f), std::max(size.y, 0.05f), std::max(size.z, 0.05f)};
        known.reach = std::sqrt(sides[0] * sides[0] + sides[1] * sides[1] + sides[2] * sides[2]) * 0.501 + 0.05;
    }
    return true;
}

bool passesBy(WorldPart& known, const Vector3& origin, const Vector3& along, double length, double wide = 0) {
    if (!ballOf(known))
        return false;
    const Vector3& at = known.middle;
    const double o[3] = {at.x - double(origin.x), at.y - double(origin.y), at.z - double(origin.z)};
    const double d[3] = {along.x / length, along.y / length, along.z / length};
    const double ahead = std::clamp(o[0] * d[0] + o[1] * d[1] + o[2] * d[2], 0.0, length);
    double away = 0, far = length;
    for (int k = 0; k < 3; ++k) {
        const double off = o[k] - d[k] * ahead;
        away += off * off;
        far += std::fabs(o[k]) + std::fabs(double(k == 0 ? origin.x : k == 1 ? origin.y : origin.z));
    }
    const double reach = known.reach + wide + far * 1e-5;
    return away > reach * reach;
}

// made by Prostone - leakd.fr
bool outside(WorldPart& known, const Vector3& low, const Vector3& high) {
    if (!ballOf(known))
        return false;
    const double at[3] = {known.middle.x, known.middle.y, known.middle.z}, from[3] = {low.x, low.y, low.z}, to[3] = {high.x, high.y, high.z};
    for (int k = 0; k < 3; ++k) {
        const double reach = known.reach + 1 + (std::fabs(at[k]) + std::fabs(from[k]) + std::fabs(to[k])) * 1e-5;
        if (at[k] + reach < from[k] || at[k] - reach > to[k])
            return true;
    }
    return false;
}

struct Filter {
    const dt::QueryParams* params = nullptr;
    struct Listed {
        int asked = 0;
        std::unordered_set<const Instance*> objects;
    };
    mutable std::array<Listed, 3> lists{};

    static bool under(const InstanceRef& part, const std::vector<InstanceRef>& list, Listed& known) {
        if (list.size() < 16 || known.asked < 8) {
            ++known.asked;
            for (const InstanceRef& f : list)
                if (f && (f == part || part->isDescendantOf(f.get())))
                    return true;
            return false;
        }
        if (known.asked == 8) {
            ++known.asked;
            for (const InstanceRef& f : list)
                known.objects.insert(f.get());
        }
        for (InstanceRef at = part; at; at = at->parent.lock())
            if (known.objects.contains(at.get()))
                return true;
        return false;
    }

    bool accepts(const InstanceRef& part) const {
        const bool every = params && params->bruteForceAllSlow;
        if (!every && !flag(*part, "CanCollide") && ((params && params->respectCanCollide) || !flag(*part, "CanQuery")))
            return false;
        if (!params)
            return true;
        if (params->exclude && under(part, *params->exclude, lists[0]))
            return false;
        if (params->include && !under(part, *params->include, lists[1]))
            return false;
        const bool listed = under(part, params->filterDescendants, lists[2]);
        return params->filterType == 1 ? listed : !listed;
    }
};

// LeakD Env Logger
struct Hit {
    InstanceRef part;
    Vector3 position, normal;
    float distance = 0;
    const api::EnumItem* material = nullptr;
};

bool rayTerrain(Env& env, const InstanceRef& terrain, const Vector3& origin, const Vector3& direction, float most, bool ignoreWater, float& t,
    Vector3& normal, const api::EnumItem*& material) {
    constexpr float stretch = 16;
    const float length = math::magnitude(direction);
    if (!terrainRevision(terrain) || !std::isfinite(length + math::magnitude(origin)) || !(length > 0))
        return false;
    const int count = std::max(1, int(std::ceil(length / stretch)));
    const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
    struct Span {
        float enter, exit;
        int axis;
    };
    std::vector<geometry::Surface> surface;
    std::vector<WaterBlock> water;
    std::vector<Span> spans;
    float covered = -1;
    for (int i = 0; i < count; ++i) {
        const float t0 = float(i) / float(count), t1 = float(i + 1) / float(count);
        if (t0 > most)
            return false;
        const Vector3 a = math::add(origin, math::scale(direction, t0)), b = math::add(origin, math::scale(direction, t1));
        const Vector3 low{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}, high{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
        float nearest = 2;
        surface.clear();
        terrainSurface(env, terrain, low, high, surface);
        float side = 0;
        for (const geometry::Surface& piece : surface)
            if (float at; geometry::raycast(piece, origin, direction, at) &&
                          (at < nearest - 1e-6f || (at <= nearest + 1e-6f && piece.low.x < side))) {
                nearest = at;
                side = piece.low.x;
                normal = {piece.normal.x + 0.0f, piece.normal.y + 0.0f, piece.normal.z + 0.0f};
                material = piece.material;
            }
        if (!ignoreWater) {
            water.clear();
            spans.clear();
            terrainWater(terrain, low, high, water);
            for (const WaterBlock& block : water) {
                const float from[3] = {block.low.x, block.low.y, block.low.z}, to[3] = {block.high.x, block.high.y, block.high.z};
                Span span{-std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(), -1};
                bool meets = true;
                for (int k = 0; k < 3 && meets; ++k) {
                    if (d[k] == 0) {
                        meets = o[k] >= from[k] && o[k] <= to[k];
                        continue;
                    }
                    const float in = ((d[k] > 0 ? from[k] : to[k]) - o[k]) / d[k], out = ((d[k] > 0 ? to[k] : from[k]) - o[k]) / d[k];
                    if (in > span.enter)
                        span.enter = in, span.axis = k;
                    span.exit = std::min(span.exit, out);
                }
                if (meets && span.axis >= 0 && span.enter <= span.exit && span.exit >= 0)
                    spans.push_back(span);
            }
            std::sort(spans.begin(), spans.end(), [](const Span& p, const Span& q) { return p.enter < q.enter; });
            for (const Span& span : spans) {
                if (span.enter < 0 || (covered >= 0 && span.enter <= covered + 1e-6f)) {
                    covered = std::max(covered, span.exit);
                    continue;
                }
                if (span.enter < nearest) {
                    nearest = span.enter;
                    const float sign = d[span.axis] > 0 ? -1.0f : 1.0f;
                    normal = {span.axis == 0 ? sign : 0, span.axis == 1 ? sign : 0, span.axis == 2 ? sign : 0};
                    material = api::findEnum("Material")->byName("Water");
                }
                break;
            }
        }
        if (nearest <= t1) {
            t = nearest;
            return nearest <= most;
        }
    }
    return false;
}

// by LeakD
}
namespace {
bool castRay(const Instance& part, const Vector3& origin, const Vector3& along, geometry::Cast& best) {
    const Solid solid(part, false);
    const CFrame at = partCFrame(part);
    if (!solid.pieces)
        return geometry::raycast(solid.whole, at, origin, along, best);
    static const geometry::Shape point = geometry::ballShape(0);
    CFrame from;
    from.position = origin;
    bool any = false;
    for (const geometry::Shape& piece : solid.pieces->shapes)
        if (geometry::Cast met; geometry::cast(point, from, along, piece, at, {}, met) && (!any || met.distance < best.distance)) {
            best = met;
            any = true;
        }
    return any;
}
}
bool rayPart(const InstanceRef& part, const Vector3& origin, const Vector3& direction, float& t, Vector3& normal) {
    geometry::Cast met;
    if (!castRay(*part, origin, direction, met))
        return false;
    t = met.distance / math::magnitude(direction);
    normal = met.normal;
    return true;
}
std::vector<InstanceRef> partsAlong(Env& env, const Vector3& origin, const std::vector<Vector3>& ways) {
    std::vector<InstanceRef> out;
    for (WorldPart& one : partsIn(getService(env, "Workspace")))
        if (std::any_of(ways.begin(), ways.end(), [&](const Vector3& way) {
                const double length = math::magnitude(way);
                return !(length > 0 && std::isfinite(length)) || !passesBy(one, origin, way, length);
            }))
            out.push_back(one.part->shared_from_this());
    return out;
}
namespace {

Hit castRay(Env& env, const InstanceRef& world, const Vector3& origin, const Vector3& along, const Filter& filter) {
    jointsSettled(env);
    constexpr float kFurthest = 15000;
    const float length = math::magnitude(along);
    Hit best;
    best.distance = kFurthest;
    const double whole = math::magnitude(along);
    const bool sane = whole > 0 && std::isfinite(whole);
    for (WorldPart& one : partsIn(world)) {
        geometry::Cast met;
        if (sane && passesBy(one, origin, along, whole))
            continue;
        const InstanceRef part = one.part->shared_from_this();
        if (filter.accepts(part) && castRay(*part, origin, along, met) &&
            (met.distance < best.distance || (!best.part && met.distance == best.distance)))
            best = {part, met.point, met.normal, met.distance};
    }
    const Vector3 direction = length > kFurthest ? math::scale(along, kFurthest / length) : along;
    float t = 0;
    Vector3 normal;
    const api::EnumItem* material = nullptr;
    const float nearest = best.part ? best.distance / std::min(length, kFurthest) : 1;
    if (InstanceRef terrain = world->findFirstChildOfClass("Terrain"); terrain && filter.accepts(terrain) &&
        rayTerrain(env, terrain, origin, direction, std::min(nearest, 1.0f), filter.params && filter.params->ignoreWater, t, normal, material) &&
        (!best.part || t < nearest)) {
        best = {terrain, math::add(origin, math::scale(direction, t)), normal, 0, material};
        best.distance = math::magnitude(math::sub(best.position, origin));
    }
    return best;
}

// Discord: prostone_hel - leakd.fr
}
Seen firstSeen(Env& env, const Vector3& origin, const Vector3& along, const std::vector<InstanceRef>& ignored) {
    dt::QueryParams params;
    params.filterDescendants = ignored;
    const Hit hit = castRay(env, getService(env, "Workspace"), origin, along, Filter{&params});
    return {hit.part, hit.position, hit.normal};
}
namespace {

const api::EnumItem* materialOf(const Instance& part) {
    Variant v = getProperty(part, "Material");
    const EnumValue* e = std::get_if<EnumValue>(&v);
    return e ? e->item : api::findEnum("Material")->byName("Plastic");
}

const api::EnumItem* materialOf(const Hit& hit) { return hit.material ? hit.material : materialOf(*hit.part); }

Ray checkRay(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    std::optional<Variant> v = dt::toVariant(L, idx);
    if (v)
        if (const Ray* ray = std::get_if<Ray>(&*v))
            return *ray;
    castError(L, idx, "Ray");
}

}
std::vector<InstanceRef> instanceList(lua_State* L, int idx) {
    std::vector<InstanceRef> out;
    if (InstanceRef single = toInstance(L, idx)) {
        out.push_back(single);
    } else if (lua_istable(L, idx)) {
        int n = std::min(lua_objlen(L, idx), 100'000);
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, idx, i);
            if (InstanceRef inst = toInstance(L, -1))
                out.push_back(inst);
            lua_pop(L, 1);
        }
    }
    return out;
}
namespace {

// by LeakD - leakd.fr
int findPartOnRayWith(lua_State* L, int filterType) {
    allSeen(envOf(L));
    InstanceRef world = self(L);
    Ray ray = checkRay(L, 2);
    for (int i = 1, n = lua_istable(L, 3) ? std::min(lua_objlen(L, 3), 100'000) : 0; i <= n; ++i, lua_pop(L, 1)) {
        lua_rawgeti(L, 3, i);
        checkObject(L, lua_gettop(L));
    }
    dt::QueryParams params;
    params.filterDescendants = instanceList(L, 3);
    params.filterType = filterType;
    params.ignoreWater = lua_toboolean(L, filterType == 1 ? 4 : 5) != 0;
    Hit hit = castRay(envOf(L), world, ray.origin, ray.direction, Filter{&params});
    pushInstance(L, hit.part);
    dt::push(L, hit.part ? hit.position : math::add(ray.origin, ray.direction));
    dt::push(L, hit.part ? hit.normal : Vector3{});
    const api::Enum* materials = api::findEnum("Material");
    dt::push(L, EnumValue{materials, hit.part ? materialOf(hit) : materials->byName("Air")});
    return 4;
}

int findPartOnRay(lua_State* L) { return findPartOnRayWith(L, 0); }
int findPartOnRayWithWhitelist(lua_State* L) { return findPartOnRayWith(L, 1); }

bool overlaps(const InstanceRef& part, const Vector3& low, const Vector3& high) {
    Vector3 a, b;
    worldBounds(part, a, b);
    return a.x < high.x && b.x > low.x && a.y < high.y && b.y > low.y && a.z < high.z && b.z > low.z;
}

void requireArguments(lua_State* L, int count) {
    if (lua_gettop(L) < count + 1)
        missingArgument(L, count);
}

Filter overlapFilter(lua_State* L, int idx) {
    Filter filter;
    if (!lua_isnoneornil(L, idx) && !(filter.params = dt::toOverlapParams(L, idx)))
        castError(L, idx, "OverlapParams");
    return filter;
}
float wider(const Filter& filter) { return filter.params ? filter.params->tolerance : 0; }

bool inGround(Env& env, const InstanceRef& terrain, const geometry::Shape& shape, const CFrame& at) {
    Vector3 low, high;
    geometry::bounds(shape, at, low, high);
    std::vector<geometry::Surface> surface;
    terrainSurface(env, terrain, low, high, surface);
    for (const geometry::Surface& piece : surface) {
        CFrame frame;
        geometry::Manifold contacts;
        const geometry::Shape solid = geometry::behind(piece, frame);
        if (geometry::collide(shape, at, solid, frame, 0.001f, contacts) && contacts.count)
            return true;
    }
    return false;
}

// leakd.fr
Vector3 allAround(float k) { return {k, k, k}; }

struct GridPlace {
    int level = 0;
    std::array<bool, 3> after{};
    uint64_t cell = 0;
    auto operator<=>(const GridPlace&) const = default;
};

constexpr float kLoose = 0.4885f;

int gridLevel(const Vector3& low, const Vector3& high) {
    const Vector3 size = math::add(math::sub(high, low), {2 * kLoose, 2 * kLoose, 2 * kLoose});
    const double cells = (std::floor(size.x / 8) + 2.0) * (std::floor(size.y / 8) + 2.0) * (std::floor(size.z / 8) + 2.0);
    if (cells <= 100)
        return 0;
    const float widest = std::max({size.x, size.y, size.z});
    return cells <= 200 || widest < 59 ? 1 : widest < 121 ? 2 : widest < 241 ? 3 : 4;
}

GridPlace gridPlace(const Vector3& partLow, const Vector3& partHigh, const Vector3& low) {
    const float from[3] = {partLow.x, partLow.y, partLow.z}, query[3] = {low.x, low.y, low.z};
    GridPlace place;
    place.level = gridLevel(partLow, partHigh);
    const float wide = float(8 << (2 * place.level));
    int cell[3];
    for (int k = 0; k < 3; ++k) {
        cell[k] = int(std::clamp(std::max(std::floor((from[k] - kLoose) / wide), std::floor(query[k] / wide)), -1e6f, 1e6f));
        place.after[k] = cell[k] >= 0;
    }
    for (int bit = 20; bit >= 0; --bit)
        for (int k = 2; k >= 0; --k)
            place.cell = place.cell << 1 | (uint64_t(int64_t(cell[k])) >> bit & 1);
    return place;
}

template <class Predicate>
std::vector<InstanceRef> partsWithin(const InstanceRef& world, const Filter& filter, const Vector3& low, const Vector3& high, size_t limit, Predicate match) {
    std::vector<std::pair<GridPlace, InstanceRef>> found;
    for (WorldPart& one : partsIn(world)) {
        if (outside(one, low, high))
            continue;
        const InstanceRef part = one.part->shared_from_this();
        Vector3 a, b;
        if (!filter.accepts(part))
            continue;
        worldBounds(part, a, b);
        const Vector3 from = math::sub(a, allAround(kLoose)), to = math::add(b, allAround(kLoose));
        if (from.x <= high.x && to.x >= low.x && from.y <= high.y && to.y >= low.y && from.z <= high.z && to.z >= low.z && match(part))
            found.emplace_back(gridPlace(a, b, low), part);
    }
    std::sort(found.begin(), found.end(), [](const auto& p, const auto& q) {
        return p.first != q.first ? p.first < q.first : p.second->id < q.second->id;
    });
    std::vector<InstanceRef> parts;
    for (size_t i = 0; i < std::min(found.size(), limit); ++i)
        parts.push_back(found[i].second);
    return parts;
}

// by Prostone
template <class Predicate>
int queryParts(lua_State* L, const Filter& filter, const Vector3& low, const Vector3& high, Predicate match) {
    const InstanceRef world = self(L);
    jointsSettled(envOf(L));
    const size_t limit = filter.params && filter.params->maxParts > 0 ? size_t(filter.params->maxParts) : SIZE_MAX;
    pushInstances(L, partsWithin(world, filter, low, high, limit, match));
    return 1;
}

geometry::Shape boundsOf(const Instance& part) { return geometry::boxShape(extentsOf(part)); }

int getPartBoundsInBox(lua_State* L) {
    allSeen(envOf(L));
    const CFrame at = checkCFrame(L, 2);
    const Vector3 size = checkVector(L, 3);
    const Filter filter = overlapFilter(L, 4);
    if (!(size.x > 0 && size.y > 0 && size.z > 0)) {
        pushInstances(L, {});
        return 1;
    }
    const geometry::Shape box = geometry::boxShape(size);
    Vector3 low, high;
    geometry::bounds(box, at, low, high);
    return queryParts(L, filter, math::sub(low, allAround(wider(filter))), math::add(high, allAround(wider(filter))),
        [&](const InstanceRef& p) { return meet(box, at, boundsOf(*p), extentsFrame(*p), wider(filter)); });
}

Vector3 closestPoint(const InstanceRef& part, const Vector3& point) {
    const bool pieces = geometry::piecesOf(*part) != nullptr;
    const CFrame cf = pieces ? extentsFrame(*part) : partCFrame(*part);
    Vector3 half = pieces ? extentsOf(*part) : partSize(*part);
    half = {std::max(half.x, 0.05f) / 2, std::max(half.y, 0.05f) / 2, std::max(half.z, 0.05f) / 2};
    Vector3 local = unrotate(cf, math::sub(point, cf.position));
    local = {std::clamp(local.x, -half.x, half.x), std::clamp(local.y, -half.y, half.y), std::clamp(local.z, -half.z, half.z)};
    return math::add(cf.position, rotate(cf, local));
}

}
std::vector<std::pair<InstanceRef, float>> partsWithin(Env& env, const Vector3& point, float radius) {
    std::vector<std::pair<InstanceRef, float>> out;
    for (const WorldPart& one : partsIn(getService(env, "Workspace"))) {
        const InstanceRef part = one.part->shared_from_this();
        if (const float distance = math::magnitude(math::sub(closestPoint(part, point), point)); distance <= radius)
            out.emplace_back(part, distance);
    }
    return out;
}
namespace {

// made by Prostone - leakd.fr
int getPartBoundsInRadius(lua_State* L) {
    allSeen(envOf(L));
    const Vector3 center = checkVector(L, 2);
    const float radius = float(checkNumber(L, 3));
    const Filter filter = overlapFilter(L, 4);
    const float reach = radius + wider(filter);
    return queryParts(L, filter, math::sub(center, allAround(reach)), math::add(center, allAround(reach)),
        [&](const InstanceRef& p) { return radius > 0 && math::magnitude(math::sub(closestPoint(p, center), center)) <= reach; });
}

int arePartsTouchingOthers(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    InstanceRef world = self(L);
    std::vector<InstanceRef> listed;
    for (int i = 1, n = std::min(lua_objlen(L, 2), 100'000); i <= n; ++i, lua_pop(L, 1)) {
        lua_rawgeti(L, 2, i);
        InstanceRef part = toInstance(L, -1);
        if (!part)
            raiseError(L, "Unable to cast value to Object");
        if (!part->isA("BasePart"))
            raiseError(L, std::string("All objects passed to ArePartsTouchingOthers must be BaseParts, got a ") + part->cls->name + ".");
        if (!part->isDescendantOf(world.get()) || !(world->isDescendantOf(envOf(L).game.get())))
            raiseError(L, "All parts passed to ArePartsTouchingOthers must be in the WorldRoot");
        listed.push_back(part);
    }
    const float ignored = float(optNumber(L, 3, kIgnoredOverlap));
    jointsSettled(envOf(L));
    std::unordered_set<const Instance*> asked;
    for (const InstanceRef& part : listed)
        asked.insert(part.get());
    std::vector<WorldPart> others;
    for (const WorldPart& one : partsIn(self(L)))
        if (!asked.contains(one.part))
            others.push_back(one);
    bool touching = false;
    for (const InstanceRef& part : listed) {
        if (touching || !flag(*part, "CanCollide"))
            continue;
        Vector3 low, high;
        worldBounds(part, low, high);
        const Solid shape(*part);
        for (WorldPart& one : others) {
            if (outside(one, low, high))
                continue;
            const InstanceRef other = one.part->shared_from_this();
            if (flag(*other, "CanCollide") && overlaps(other, low, high) &&
                partsMeet(shape, partCFrame(*part), Solid(*other), partCFrame(*other), -ignored)) {
                touching = true;
                break;
            }
        }
    }
    lua_pushboolean(L, touching);
    return 1;
}

// LeakD Env Logger
int getPartsInPart(lua_State* L) {
    allSeen(envOf(L));
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    const InstanceRef other = checkObject(L, 2);
    if (!other->isA("BasePart"))
        raiseError(L, "Part parameter must be BasePart");
    const Filter filter = overlapFilter(L, 3);
    const Solid shape(*other);
    const CFrame at = partCFrame(*other);
    Vector3 low, high;
    worldBounds(other, low, high);
    const float margin = wider(filter) > 0 ? wider(filter) : -kIgnoredOverlap;
    return queryParts(L, filter, math::sub(low, allAround(wider(filter))), math::add(high, allAround(wider(filter))),
        [&](const InstanceRef& p) { return p != other && partsMeet(shape, at, Solid(*p), partCFrame(*p), margin); });
}

bool castHits(const InstanceRef& part, const geometry::Shape& moving, const CFrame& from, const Vector3& direction,
    const geometry::Growth& growth, Hit& hit) {
    const CFrame at = partCFrame(*part);
    bool any = false;
    Solid(*part).any([&](const geometry::Shape& piece) {
        if (geometry::Cast found; geometry::cast(moving, from, direction, piece, at, growth, found) && (!any || found.distance < hit.distance)) {
            hit = {part, found.point, found.normal, found.distance};
            any = true;
        }
        return false;
    });
    return any;
}

bool finite(const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

void requireFinite(lua_State* L, const char* what, const Vector3& v) {
    if (!finite(v))
        raiseError(L, std::string("Invalid ") + what + ". Must contain finite values.");
}

[[noreturn]] void tooLarge(lua_State* L, const char* format, double value) {
    char text[128];
    std::snprintf(text, sizeof text, format, value);
    raiseError(L, text);
}

void requireInRange(lua_State* L, const Vector3& direction) {
    double distance = math::magnitude(direction);
    if (distance > 1024)
        tooLarge(L, "Attempt to shapecast with distance %f. The maximum distance is 1024.", distance);
}

// by LeakD
bool castTerrain(Env& env, const InstanceRef& terrain, const geometry::Shape& moving, const CFrame& from, const Vector3& direction,
    const geometry::Growth& growth, Hit& hit) {
    const float length = math::magnitude(direction);
    if (!terrainRevision(terrain) || !finite(from.position) || !(length > 0))
        return false;
    const int count = std::max(1, int(std::ceil(length / 16)));
    Vector3 low, high;
    geometry::bounds(moving, from, low, high);
    const float grown = std::max(growth.gradient, 0.0f);
    const Vector3 more = math::add(math::scale(math::sub(high, low), grown / 2), {growth.margin * (1 + grown), growth.margin * (1 + grown), growth.margin * (1 + grown)});
    low = math::sub(low, more);
    high = math::add(high, more);
    std::vector<geometry::Surface> surface;
    for (int i = 0; i < count; ++i) {
        const Vector3 a = math::scale(direction, float(i) / float(count)), b = math::scale(direction, float(i + 1) / float(count));
        surface.clear();
        terrainSurface(env, terrain, math::add(low, {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}),
            math::add(high, {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}), surface);
        float nearest = std::numeric_limits<float>::infinity();
        for (const geometry::Surface& piece : surface) {
            if (!(math::dot(piece.normal, direction) < 0))
                continue;
            CFrame at;
            geometry::Cast found;
            const geometry::Shape solid = geometry::behind(piece, at);
            if (geometry::cast(moving, from, direction, solid, at, growth, found) && found.distance < nearest && math::dot(found.normal, piece.normal) > 0) {
                nearest = found.distance;
                hit = {terrain, found.point, found.normal, found.distance, piece.material};
            }
        }
        if (nearest <= length * float(i + 1) / float(count))
            return true;
    }
    return false;
}

const dt::QueryParams* castParams(lua_State* L, int idx) {
    const dt::QueryParams* params = lua_isnoneornil(L, idx) ? nullptr : dt::toRaycastParams(L, idx);
    if (!params && !lua_isnoneornil(L, idx))
        castError(L, idx, "RaycastParams");
    return params;
}

geometry::Growth growthOf(const dt::QueryParams* params) {
    return params ? geometry::Growth{params->margin, params->sizeGradient} : geometry::Growth{};
}

// Discord: prostone_hel - leakd.fr
int pushHit(lua_State* L, const Hit& hit) {
    if (!hit.part)
        lua_pushnil(L);
    else
        dt::pushRaycastResult(L, hit.part, hit.position, hit.normal, materialOf(hit), hit.distance);
    return 1;
}

int pushCast(lua_State* L, const dt::QueryParams* params, const InstanceRef& skip, const geometry::Shape& moving, const CFrame& from, const Vector3& direction) {
    jointsSettled(envOf(L));
    InstanceRef world = self(L);
    const Filter filter{params};
    const geometry::Growth growth = growthOf(params);
    Vector3 low, high;
    geometry::bounds(moving, from, low, high);
    const auto furthest = [](float a, float b, float middle) { return std::max(std::fabs(double(a) - middle), std::fabs(double(b) - middle)); };
    const double x = furthest(low.x, high.x, from.position.x), y = furthest(low.y, high.y, from.position.y), z = furthest(low.z, high.z, from.position.z);
    const double wide = (std::sqrt(x * x + y * y + z * z) + std::fabs(double(growth.margin))) * (1 + std::fabs(double(growth.gradient))) + 0.05;
    const double length = math::magnitude(direction);
    const bool sane = length > 0 && std::isfinite(length);
    Hit best;
    for (WorldPart& one : partsIn(world)) {
        if (sane && passesBy(one, from.position, direction, length, wide))
            continue;
        const InstanceRef part = one.part->shared_from_this();
        Hit hit;
        if (part != skip && filter.accepts(part) && castHits(part, moving, from, direction, growth, hit) &&
            (!best.part || hit.distance < best.distance))
            best = hit;
    }
    Hit ground;
    if (InstanceRef terrain = world->findFirstChildOfClass("Terrain"); terrain && filter.accepts(terrain) &&
        castTerrain(envOf(L), terrain, moving, from, direction, growth, ground) && (!best.part || ground.distance < best.distance))
        best = ground;
    return pushHit(L, best);
}

void requireRadius(lua_State* L, double radius, const dt::QueryParams* params) {
    if (const double widest = radius + growthOf(params).margin; widest > 256)
        tooLarge(L, "Attempt to spherecast with radius %f. The maximum radius is 256.000000.", widest);
}
void requireSide(lua_State* L, const Vector3& size, const dt::QueryParams* params) {
    const double side = std::max({std::fabs(size.x), std::fabs(size.y), std::fabs(size.z)}) + 2.0 * growthOf(params).margin;
    if (side > 512)
        tooLarge(L, "Attempt to shapecast with side length %f. The maximum side length is 512.000000.", side);
}

// by LeakD - leakd.fr
int raycast(lua_State* L) {
    allSeen(envOf(L));
    InstanceRef world = self(L);
    Vector3 origin = checkVector(L, 2), direction = checkVector(L, 3);
    const dt::QueryParams* params = castParams(L, 4);
    if (params && params->margin > 0) {
        requireRadius(L, 0, params);
        requireInRange(L, direction);
        CFrame from;
        from.position = origin;
        return pushCast(L, params, nullptr, geometry::ballShape(0), from, direction);
    }
    return pushHit(L, castRay(envOf(L), world, origin, direction, Filter{params}));
}

int spherecast(lua_State* L) {
    allSeen(envOf(L));
    requireArguments(L, 3);
    Vector3 origin = checkVector(L, 2);
    double radius = checkNumber(L, 3);
    Vector3 direction = checkVector(L, 4);
    if (!std::isfinite(radius))
        raiseError(L, "Invalid Radius. Must contain finite values.");
    if (radius < 0) {
        char text[96];
        std::snprintf(text, sizeof text, "Invalid Radius. Must be greater than or equal to 0, got %f.", radius);
        raiseError(L, text);
    }
    requireFinite(L, "direction", direction);
    const dt::QueryParams* params = castParams(L, 5);
    requireRadius(L, radius, params);
    requireInRange(L, direction);
    geometry::Shape ball = geometry::ballShape(float(radius));
    CFrame from;
    from.position = origin;
    return pushCast(L, params, nullptr, ball, from, direction);
}

int blockcast(lua_State* L) {
    allSeen(envOf(L));
    requireArguments(L, 3);
    CFrame from = checkCFrame(L, 2);
    Vector3 size = checkVector(L, 3), direction = checkVector(L, 4);
    requireFinite(L, "size", size);
    requireFinite(L, "direction", direction);
    const dt::QueryParams* params = castParams(L, 5);
    requireSide(L, size, params);
    requireInRange(L, direction);
    geometry::Shape box = geometry::boxShape({std::fabs(size.x), std::fabs(size.y), std::fabs(size.z)});
    return pushCast(L, params, nullptr, box, from, direction);
}

// leakd.fr
int shapecast(lua_State* L) {
    allSeen(envOf(L));
    requireArguments(L, 2);
    InstanceRef shape = toInstance(L, 2);
    if (!shape || !shape->isA("BasePart"))
        raiseError(L, "Shapecast argument #1 expects a BasePart");
    Vector3 direction = checkVector(L, 3);
    requireFinite(L, "direction", direction);
    const dt::QueryParams* params = castParams(L, 4);
    geometry::Shape moving = geometry::shapeOf(*shape);
    if (moving.kind == geometry::Kind::Ball)
        requireRadius(L, moving.radius, params);
    else
        requireSide(L, math::scale(moving.half, 2), params);
    requireInRange(L, direction);
    const CFrame from = lua_isnoneornil(L, 5) ? partCFrame(*shape) : checkCFrame(L, 5);
    return pushCast(L, params, shape, moving, from, direction);
}

Region3 checkRegion(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    std::optional<Variant> v = dt::toVariant(L, idx);
    if (v)
        if (const Region3* region = std::get_if<Region3>(&*v))
            return *region;
    castError(L, idx, "Region3");
}

std::vector<InstanceRef> regionParts(Env& env, const InstanceRef& world, const Region3& region,
    std::vector<InstanceRef> listed, int filterType, size_t limit) {
    dt::QueryParams params;
    params.filterDescendants = std::move(listed);
    params.filterType = filterType;
    const geometry::Shape box = geometry::boxShape(region.size);
    Vector3 low, high;
    geometry::bounds(box, region.cframe, low, high);
    return partsWithin(world, Filter{&params}, low, high, limit,
        [&](const InstanceRef& part) { return !unseen(env, part) && meet(box, region.cframe, boundsOf(*part), extentsFrame(*part), 0); });
}

std::vector<InstanceRef> ignored(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        return {};
    return {checkObject(L, idx)};
}

// by Prostone
size_t maxParts(lua_State* L, int idx) {
    const double n = optNumber(L, idx, 20, "int");
    return n > 0 ? size_t(std::min(n, 100000.0)) : SIZE_MAX;
}

int pushRegionParts(lua_State* L, std::vector<InstanceRef> listed, int filterType) {
    Region3 region = checkRegion(L, 2);
    pushInstances(L, regionParts(envOf(L), self(L), region, std::move(listed), filterType, maxParts(L, 4)));
    return 1;
}

int findPartsInRegion3(lua_State* L) {
    checkRegion(L, 2);
    return pushRegionParts(L, ignored(L, 3), 0);
}
std::vector<InstanceRef> listArgument(lua_State* L, int idx) {
    if (!lua_isnoneornil(L, idx) && !lua_istable(L, idx))
        raiseError(L, std::string("Expected table argument, got ") + lua_typename(L, lua_type(L, idx)));
    return instanceList(L, idx);
}

int findPartsInRegion3WithIgnoreList(lua_State* L) {
    checkRegion(L, 2);
    return pushRegionParts(L, listArgument(L, 3), 0);
}
int findPartsInRegion3WithWhiteList(lua_State* L) {
    checkRegion(L, 2);
    return pushRegionParts(L, listArgument(L, 3), 1);
}

int regionIsEmpty(lua_State* L, std::vector<InstanceRef> listed) {
    Region3 region = checkRegion(L, 2);
    lua_pushboolean(L, regionParts(envOf(L), self(L), region, std::move(listed), 0, 1).empty());
    return 1;
}

int isRegion3Empty(lua_State* L) {
    checkRegion(L, 2);
    return regionIsEmpty(L, ignored(L, 3));
}
int isRegion3EmptyWithIgnoreList(lua_State* L) {
    checkRegion(L, 2);
    return regionIsEmpty(L, instanceList(L, 3));
}

// made by Prostone - leakd.fr
int bulkMoveTo(lua_State* L) {
    if (lua_gettop(L) < 3)
        missingArgument(L, 2);
    for (int idx : {2, 3})
        if (!lua_istable(L, idx))
            raiseError(L, std::string("Expected table argument, got ") + lua_typename(L, lua_type(L, idx)));
    const api::EnumItem* mode = lua_isnoneornil(L, 4) ? nullptr : checkEnum(L, 4, "BulkMoveMode");
    const bool quiet = mode && mode->name == std::string_view("FireCFrameChanged");
    const int parts = std::min(lua_objlen(L, 2), 100'000), places = lua_objlen(L, 3);
    std::vector<std::pair<InstanceRef, CFrame>> moves;
    for (int i = 1; i <= parts; ++i, lua_pop(L, 1)) {
        lua_rawgeti(L, 2, i);
        const InstanceRef part = checkObject(L, lua_gettop(L));
        if (!part->isA("BasePart"))
            raiseError(L, "Can only call BulkMoveTo on BaseParts, partList[" + std::to_string(i) + "] is a " + part->cls->name + ".");
        moves.push_back({part, {}});
    }
    if (parts != places)
        raiseError(L, "Length of part list (" + std::to_string(parts) + ") and length of CFrame list (" + std::to_string(places) + ") do not match.");
    for (int i = 1; i <= places; ++i, lua_pop(L, 1)) {
        lua_rawgeti(L, 3, i);
        const std::optional<Variant> value = dt::toVariant(L, -1);
        const CFrame* to = value ? std::get_if<CFrame>(&*value) : nullptr;
        if (!to)
            raiseError(L, "CFrame list must only contain CFrames, cframeList[" + std::to_string(i) + "] is a " + castName(L, lua_gettop(L)) + ".");
        moves[size_t(i - 1)].second = sound(*to);
    }
    for (const auto& [part, to] : moves) {
        physicsPlaced(envOf(L), part);
        storeCFrame(L, part, to, quiet);
    }
    return 0;
}

int getServerTimeNow(lua_State* L) {
    lua_pushnumber(L, envOf(L).unixStart + envOf(L).scheduler->clock(L));
    return 1;
}

int getRealPhysicsFPS(lua_State* L) {
    lua_pushnumber(L, 60.0);
    return 1;
}

int getPhysicsThrottling(lua_State* L) {
    lua_pushnumber(L, 100);
    return 1;
}

// LeakD Env Logger
int getNumAwakeParts(lua_State* L) {
    int awake = 0;
    for (const WorldPart& one : partsIn(self(L)))
        awake += !flag(*one.part, "Anchored");
    lua_pushnumber(L, awake);
    return 1;
}

int pgsIsEnabled(lua_State* L) {
    lua_pushboolean(L, true);
    return 1;
}

struct Projection {
    CFrame cframe;
    float width, height, tanV, tanH;
};

Projection projectionOf(const Instance& camera) {
    Variant size = getProperty(camera, "ViewportSize");
    const Vector2* s = std::get_if<Vector2>(&size);
    float w = s && s->x > 0 ? s->x : 1920, h = s && s->y > 0 ? s->y : 1080;
    float tanV = std::tan(float(number(camera, "FieldOfView")) / 2 / kDegrees);
    return {cframeOf(camera, "CFrame"), w, h, tanV, tanV * w / h};
}

constexpr const char* kFieldRadians = "FieldOfViewRadians";
constexpr float radiansOf(float degrees) { return degrees * kPi / 180.0f; }
constexpr float degreesOf(float radians) { return radians * 180.0f / kPi; }

}
float fieldRadians(const Instance& camera) {
    const float shown = float(number(camera, "FieldOfView"));
    const Variant kept = getProperty(camera, kFieldRadians);
    const double* radians = std::get_if<double>(&kept);
    const bool current = radians && (degreesOf(float(*radians)) == shown || std::isnan(*radians));
    return current ? float(*radians) : radiansOf(shown);
}
namespace {

enum class Field { Vertical, MaxAxis, Diagonal };

float fieldOf(const Instance& camera, Field field) {
    const Projection p = projectionOf(camera);
    const float aspect = p.width / p.height, v = std::tan(fieldRadians(camera) / 2);
    return degreesOf(std::atan(field == Field::MaxAxis ? std::max(v * aspect, v) : v * v * (1 + aspect * aspect)) * 2);
}

// by LeakD
template <Field Given>
bool fieldRule(lua_State* L, const InstanceRef& camera, Variant& value) {
    const float degrees = float(std::get<double>(value));
    if (std::isnan(degrees))
        return false;
    float radians = radiansOf(degrees);
    const char* told = "FieldOfView DiagonalFieldOfView MaxAxisFieldOfView";
    if (Given != Field::Vertical) {
        const Projection p = projectionOf(*camera);
        const float aspect = p.width / p.height;
        float tangent = std::tan(radians / 2);
        if (Given == Field::Diagonal)
            tangent = std::sqrt(tangent / (1 + aspect * aspect));
        else if (aspect > 1)
            tangent = tangent / aspect;
        radians = std::atan(tangent) * 2;
        told = Given == Field::MaxAxis ? "MaxAxisFieldOfView FieldOfView DiagonalFieldOfView"
                                       : "DiagonalFieldOfView FieldOfView MaxAxisFieldOfView";
    }
    radians = std::clamp(radians, radiansOf(1), radiansOf(120));
    if (radians == fieldRadians(*camera))
        return false;
    storeProperty(L, camera, "FieldOfView", double(degreesOf(radians)));
    camera->properties[kFieldRadians] = double(radians);
    tellChanges(L, camera, told);
    guiCameraMoved(L);
    return false;
}

void registerFieldsOfView() {
    registerPropertyRule("Camera", "FieldOfView", fieldRule<Field::Vertical>);
    registerPropertyRule("Camera", "MaxAxisFieldOfView", fieldRule<Field::MaxAxis>);
    registerPropertyRule("Camera", "DiagonalFieldOfView", fieldRule<Field::Diagonal>);
    registerProperty(
        "Camera", "MaxAxisFieldOfView", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, fieldOf(*s, Field::MaxAxis)); }, nullptr);
    registerProperty(
        "Camera", "DiagonalFieldOfView", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, fieldOf(*s, Field::Diagonal)); }, nullptr);
}

int getMass(lua_State* L) {
    lua_pushnumber(L, partMass(*self(L)));
    return 1;
}

bool listensTo(const InstanceRef& part, const char* event) {
    const auto it = part->signals.find(event);
    return it != part->signals.end() && it->second->hasListeners();
}

// Discord: prostone_hel - leakd.fr
int getTouchingParts(lua_State* L) {
    allSeen(envOf(L));
    const InstanceRef part = self(L);
    InstanceRef world = part->parent.lock();
    while (world && !world->isA("WorldRoot"))
        world = world->parent.lock();
    std::vector<InstanceRef> found;
    if (world && (flag(*part, "CanCollide") || listensTo(part, "Touched"))) {
        jointsSettled(envOf(L));
        Vector3 low, high;
        worldBounds(part, low, high);
        const Solid shape(*part);
        const CFrame at = partCFrame(*part);
        dt::QueryParams all;
        all.bruteForceAllSlow = true;
        found = partsWithin(world, Filter{&all}, low, high, SIZE_MAX, [&](const InstanceRef& p) {
            return p != part && (flag(*p, "CanCollide") || (flag(*p, "CanTouch") && flag(*part, "CanTouch") && listensTo(p, "Touched"))) && partsMeet(shape, at, Solid(*p), partCFrame(*p), -kIgnoredOverlap);
        });
        if (InstanceRef terrain = world->findFirstChildOfClass("Terrain"); terrain && terrain != part && inGround(envOf(L), terrain, geometry::shapeOf(*part), partCFrame(*part)))
            found.push_back(terrain);
    }
    pushInstances(L, found);
    return 1;
}

std::vector<InstanceRef> heldJoints(lua_State* L, const InstanceRef& part) {
    std::vector<InstanceRef> held;
    if (inWorld(*part))
        for (InstanceRef& joint : jointsOf(envOf(L), part))
            if (!joint->isA("NoCollisionConstraint") && flag(*joint, "Enabled"))
                held.push_back(std::move(joint));
    return held;
}

int getJoints(lua_State* L) {
    pushInstances(L, heldJoints(L, self(L)));
    return 1;
}

std::vector<InstanceRef> rigidlyJoined(lua_State* L, const InstanceRef& part, bool recursive) {
    std::vector<InstanceRef> found{part};
    std::unordered_set<Instance*> seen{part.get()};
    for (size_t i = 0; i < found.size() && (i == 0 || recursive) && found.size() < 1000; ++i)
        for (const InstanceRef& joint : heldJoints(L, found[i])) {
            bool rigid = joint->isA("JointInstance") || joint->isA("WeldConstraint") || joint->isA("RigidConstraint");
            if (!rigid)
                continue;
            auto [a, b] = jointEnds(*joint);
            for (const InstanceRef& end : {a, b})
                if (end && seen.insert(end.get()).second)
                    found.push_back(end);
        }
    return found;
}

// by LeakD - leakd.fr
int getConnectedParts(lua_State* L) {
    const InstanceRef part = self(L);
    pushInstances(L, rigidlyJoined(L, part, optBool(L, 2)));
    return 1;
}

const char* networkRefusal(lua_State* L) {
    InstanceRef part = self(L);
    InstanceRef workspace = getService(envOf(L), "Workspace");
    return part->isDescendantOf(workspace.get()) ? "Network Ownership API can only be called from the Server."
                                                 : "Can only call Network Ownership API on a part that is descendent of Workspace";
}

int networkOwnership(lua_State* L) {
    raiseError(L, networkRefusal(L));
}

int setNetworkOwner(lua_State* L) {
    if (!lua_isnoneornil(L, 2))
        checkObject(L, 2);
    raiseError(L, networkRefusal(L));
}

int canSetNetworkOwnership(lua_State* L) {
    const char* refusal = networkRefusal(L);
    lua_pushboolean(L, false);
    lua_pushstring(L, refusal);
    return 2;
}

int applyImpulse(lua_State* L) {
    InstanceRef part = self(L);
    physicsImpulse(L, part, checkVector(L, 2), {0, 0, 0});
    return 0;
}

int applyAngularImpulse(lua_State* L) {
    InstanceRef part = self(L);
    physicsImpulse(L, part, {0, 0, 0}, checkVector(L, 2));
    return 0;
}

int applyImpulseAtPosition(lua_State* L) {
    InstanceRef part = self(L);
    Vector3 impulse = checkVector(L, 2), position = checkVector(L, 3);
    const Vector3 root = partCFrame(*assemblyRoot(envOf(L), part)).position;
    Vector3 arm = math::sub(math::sub(position, root), centreFromRoot(envOf(L), part));
    physicsImpulse(L, part, impulse, math::cross(arm, impulse));
    return 0;
}

// leakd.fr
int getClosestPointOnSurface(lua_State* L) {
    const InstanceRef part = self(L);
    const Solid shape(*part);
    const Vector3 point = checkVector(L, 2);
    const CFrame at = partCFrame(*part);
    dt::push(L, shape.pieces ? geometry::closestPoint(*shape.pieces, at, point) : geometry::closestPoint(shape.whole, at, point));
    return 1;
}

int isGrounded(lua_State* L) {
    const InstanceRef part = self(L);
    lua_pushboolean(L, inWorld(*part) && flag(*assemblyRoot(envOf(L), part), "Anchored"));
    return 1;
}

int getVelocityAtPosition(lua_State* L) {
    InstanceRef part = self(L);
    Vector3 position = checkVector(L, 2);
    dt::push(L, inWorld(*part) ? velocityOf(envOf(L), part, position) : Vector3{});
    return 1;
}

int canCollideWith(lua_State* L) {
    InstanceRef part = self(L), other = checkObject(L, 2);
    if (!other->isA("BasePart"))
        raiseError(L, "CanCollideWith expects a BasePart argument.");
    bool collide = part != other && flag(*part, "CanCollide") && flag(*other, "CanCollide");
    if (collide) {
        const std::vector<InstanceRef> joined = rigidlyJoined(L, part, true);
        collide = std::find(joined.begin(), joined.end(), other) == joined.end();
    }
    for (const InstanceRef& joint : jointsOf(envOf(L), part))
        if (joint->isA("NoCollisionConstraint") && flag(*joint, "Enabled") &&
            (link(*joint, "Part0") == other || link(*joint, "Part1") == other))
            collide = false;
    lua_pushboolean(L, collide);
    return 1;
}

}

CFrame partCFrame(const Instance& part) { return cframeOf(part, "CFrame"); }

Vector3 partSize(const Instance& part) {
    Variant v = getProperty(part, "Size");
    const Vector3* s = std::get_if<Vector3>(&v);
    return s ? *s : Vector3{4, 1.2f, 2};
}

// by Prostone
Vector3 extentsOf(const Instance& part) {
    if (const geometry::Pieces* pieces = geometry::piecesOf(part); pieces && !pieces->boxed)
        return math::sub(pieces->high, pieces->low);
    Vector3 size = partSize(part);
    size = {std::max(size.x, 0.05f), std::max(size.y, 0.05f), std::max(size.z, 0.05f)};
    const int shape = part.isA("Part") ? enumNumber(part, "Shape") : 1;
    if (shape == 0) {
        const float across = std::min({size.x, size.y, size.z});
        return {across, across, across};
    }
    if (shape == 2)
        size.y = size.z = std::min(size.y, size.z);
    return size;
}

CFrame extentsFrame(const Instance& part) {
    CFrame at = partCFrame(part);
    if (const geometry::Pieces* pieces = geometry::piecesOf(part); pieces && !pieces->boxed)
        at.position = math::add(at.position, rotate(at, math::scale(math::add(pieces->low, pieces->high), 0.5f)));
    return at;
}

void storeCFrame(lua_State* L, const InstanceRef& part, const CFrame& cf, bool quiet) {
    CFrame old = partCFrame(*part);
    if (sameFrame(old, cf))
        return;
    setProperty(L, part, "CFrame", cf);
    physicsChanged(L, part);
    if (quiet)
        return;
    for (const char* derived : {"Position", "AssemblyCenterOfMass", "Orientation", "Rotation"})
        fireChanged(L, part, derived);
}

void movePart(lua_State* L, const InstanceRef& part, const CFrame& target) {
    CFrame cframe = sound(target);
    CFrame old = partCFrame(*part);
    InstanceRef model = characterOf(part);
    std::vector<InstanceRef> body = !model || link(*model, "PrimaryPart") == part ? assemblyOf(envOf(L), part)
                                                                                  : jointedTo(envOf(L), part);
    physicsPlaced(envOf(L), part);
    const InstanceRef root = model || body.size() < 2 ? part : assemblyRoot(envOf(L), part);
    for (const InstanceRef& other : body)
        if (model || other == root)
            physicsPlaced(envOf(L), other);
        else if (other != part)
            takenAlong(envOf(L), other, partCFrame(*other));
    storeCFrame(L, part, cframe);
    if (body.size() < 2)
        return;
    CFrame delta = math::compose(cframe, math::inverse(old));
    InstanceRef character;
    for (const InstanceRef& other : body) {
        if (InstanceRef m = characterOf(other); m && link(*m, "PrimaryPart") == other)
            character = m;
        if (other != part)
            storeCFrame(L, other, math::compose(delta, partCFrame(*other)));
    }
    if (character)
        followCharacter(L, character, math::sub(cframe.position, old.position));
}

// made by Prostone - leakd.fr
Variant readProperty(const InstanceRef& inst, const std::string& name) {
    if (inst->isA("BasePart")) {
        if (name == "CFrame")
            return partCFrame(*inst);
        if (name == "Position")
            return partCFrame(*inst).position;
        if (name == "Orientation")
            return eulerDegrees(partCFrame(*inst), kYXZ);
        if (name == "Rotation")
            return eulerDegrees(partCFrame(*inst), kXYZ);
        if (name == "Size")
            return partSize(*inst);
        if (name == "Color")
            return partColor(*inst);
    }
    if (const AttachmentProperty* property = attachmentProperty(*inst, name))
        return attachmentValue(*inst, *property);
    if (inst->isA("Model") && name == "WorldPivot")
        return ownPivot(inst);
    if (inst->isA("Camera") && (name == "MaxAxisFieldOfView" || name == "DiagonalFieldOfView"))
        return double(fieldOf(*inst, name[0] == 'M' ? Field::MaxAxis : Field::Diagonal));
    if (std::optional<Vector3> axis = dragAxisOf(*inst, name))
        return *axis;
    if (std::optional<Variant> shown = viewValue(*inst, name))
        return *shown;
    return getProperty(*inst, name);
}

void writeProperty(lua_State* L, const InstanceRef& inst, const std::string& name, const Variant& value) {
    if (inst->isA("BasePart")) {
        CFrame cf = partCFrame(*inst);
        if (name == "CFrame") {
            movePart(L, inst, std::get<CFrame>(value));
            return;
        }
        if (name == "Position") {
            cf.position = std::get<Vector3>(value);
            putPart(L, inst, cf);
            return;
        }
        if (name == "Orientation" || name == "Rotation") {
            cf.r = frameFromDegrees(std::get<Vector3>(value), name == "Orientation" ? kYXZ : kXYZ);
            putPart(L, inst, cf);
            return;
        }
        if (name == "Size") {
            setSize(L, inst, std::get<Vector3>(value));
            return;
        }
        if (name == "Color") {
            setColor(L, inst, std::get<Color3>(value));
            return;
        }
        if (name == "BrickColor") {
            setBrickColor(L, inst, std::get<BrickColor>(value));
            return;
        }
    }
    if (const AttachmentProperty* property = attachmentProperty(*inst, name)) {
        writeAttachment(L, inst, *property, value);
        return;
    }
    setProperty(L, inst, name, value);
}

// LeakD Env Logger
void touchListeners(lua_State* L, const Signal& signal, bool added) {
    if (added)
        if (const InstanceRef object = signal.owner.lock(); object && (signal.name.starts_with("Changed") || object->isA("UIPageLayout")))
            guiHeard(L, object);
    if (signal.name != "Touched" && signal.name != "TouchEnded")
        return;
    InstanceRef part = signal.owner.lock();
    if (!part || !part->isA("BasePart") || part->parentLocked)
        return;
    const InstanceRef there = part->findFirstChildOfClass("TouchTransmitter");
    if (added == bool(there))
        return;
    if (added)
        return setParent(L, make(envOf(L), nullptr, "TouchTransmitter", "TouchInterest"), part);
    for (const char* event : {"Touched", "TouchEnded"})
        if (auto it = part->signals.find(event); it != part->signals.end() && !it->second->connections.empty())
            return;
    destroy(L, there);
}

void openPartTools();
void openModelScale();

void openParts(Env& env) {
    openPartTools();
    openModelScale();
    keepConstructor(env, &kBrickColorNew, "BrickColor", "new");
    openPhysics(env);
    registerPartProperties();
    registerAttachmentProperties(std::make_index_sequence<std::size(kAttachmentProperties)>{});
    registerFieldsOfView();

    registerMethod("PVInstance", "GetPivot", getPivot);
    registerMethod("PVInstance", "PivotTo", pivotToMethod);

    registerMethod("Model", "GetBoundingBox", getBoundingBox);
    registerProperty(
        "Model", "WorldPivot", [](lua_State* L, const InstanceRef& s) { dt::push(L, ownPivot(s)); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            storeProperty(L, s, "WorldPivot", datatypeValue<CFrame>(L, idx, "WorldPivot", "CoordinateFrame"));
            tellChanges(L, s, "WorldPivot");
        });
    registerMethod("Model", "GetExtentsSize", getExtentsSize);
    registerMethod("Model", "GetModelSize", getExtentsSize);
    registerMethod("Model", "GetModelCFrame", getModelCFrame);
    registerMethod("Model", "GetPrimaryPartCFrame", getPrimaryPartCFrame);
    registerMethod("Model", "SetPrimaryPartCFrame", setPrimaryPartCFrame);
    registerMethod("Model", "MoveTo", moveTo);
    registerMethod("Model", "TranslateBy", translateBy);

// by LeakD
    registerMethod("BasePart", "GetMass", getMass);
    registerMethod("BasePart", "GetTouchingParts", getTouchingParts);
    registerMethod("BasePart", "GetConnectedParts", getConnectedParts);
    registerMethod("BasePart", "GetJoints", getJoints);
    registerMethod("BasePart", "GetNetworkOwner", networkOwnership);
    registerMethod("BasePart", "SetNetworkOwner", setNetworkOwner);
    registerMethod("BasePart", "GetNetworkOwnershipAuto", networkOwnership);
    registerMethod("BasePart", "SetNetworkOwnershipAuto", networkOwnership);
    registerMethod("BasePart", "CanSetNetworkOwnership", canSetNetworkOwnership);
    registerMethod("BasePart", "ApplyImpulse", applyImpulse);
    registerMethod("BasePart", "ApplyAngularImpulse", applyAngularImpulse);
    registerMethod("BasePart", "ApplyImpulseAtPosition", applyImpulseAtPosition);
    registerMethod("BasePart", "GetClosestPointOnSurface", getClosestPointOnSurface);
    registerMethod("BasePart", "IsGrounded", isGrounded);
    registerMethod("BasePart", "GetVelocityAtPosition", getVelocityAtPosition);
    registerMethod("BasePart", "CanCollideWith", canCollideWith);

    registerMethod("WorldRoot", "Raycast", raycast);
    registerMethod("WorldRoot", "FindPartOnRay", findPartOnRay);
    registerMethod("WorldRoot", "findPartOnRay", findPartOnRay);
    registerMethod("WorldRoot", "FindPartOnRayWithIgnoreList", findPartOnRay);
    registerMethod("WorldRoot", "FindPartOnRayWithWhitelist", findPartOnRayWithWhitelist);
    registerMethod("WorldRoot", "GetPartBoundsInBox", getPartBoundsInBox);
    registerMethod("WorldRoot", "GetPartBoundsInRadius", getPartBoundsInRadius);
    registerMethod("WorldRoot", "GetPartsInPart", getPartsInPart);
    registerMethod("WorldRoot", "ArePartsTouchingOthers", arePartsTouchingOthers);
    registerMethod("WorldRoot", "BulkMoveTo", bulkMoveTo);
    registerMethod("WorldRoot", "Spherecast", spherecast);
    registerMethod("WorldRoot", "Blockcast", blockcast);
    registerMethod("WorldRoot", "Shapecast", shapecast);
    registerMethod("WorldRoot", "FindPartsInRegion3", findPartsInRegion3);
    registerMethod("WorldRoot", "findPartsInRegion3", findPartsInRegion3);
    registerMethod("WorldRoot", "FindPartsInRegion3WithIgnoreList", findPartsInRegion3WithIgnoreList);
    registerMethod("WorldRoot", "FindPartsInRegion3WithWhiteList", findPartsInRegion3WithWhiteList);
    registerMethod("WorldRoot", "IsRegion3Empty", isRegion3Empty);
    registerMethod("WorldRoot", "IsRegion3EmptyWithIgnoreList", isRegion3EmptyWithIgnoreList);

    registerMethod("Workspace", "GetServerTimeNow", getServerTimeNow);
    registerMethod("Workspace", "GetRealPhysicsFPS", getRealPhysicsFPS);
    registerMethod("Workspace", "GetPhysicsThrottling", getPhysicsThrottling);
    registerMethod("Workspace", "GetNumAwakeParts", getNumAwakeParts);
    registerMethod("Workspace", "PGSIsEnabled", pgsIsEnabled);
    registerMethod("Workspace", "ExperimentalSolverIsEnabled", pgsIsEnabled);
    registerProperty(
        "Workspace", "DistributedGameTime",
        [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, envOf(L).scheduler->worldTime()); },
        [](lua_State* L, const InstanceRef& world, int idx) {
            int ok = 0;
            const double time = lua_isboolean(L, idx) ? 0 : lua_tonumberx(L, idx, &ok);
            if (!ok)
                warnNotNumber(L, idx);
            Scheduler& scheduler = *envOf(L).scheduler;
            if (time == scheduler.worldTime())
                return;
            scheduler.setWorldTime(time);
            tellPropertyChanged(L, world, "DistributedGameTime");
        });

// Discord: prostone_hel - leakd.fr
    openCamera();
}

}
