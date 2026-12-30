// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/camera.h"

#include "core/client_crt.h"
#include "engine/internal.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
std::vector<InstanceRef> partsAlong(Env& env, const Vector3& origin, const std::vector<Vector3>& ways);
namespace {

namespace math = dt::math;

constexpr float kPi = 3.14159274f;
constexpr float kTopBar = 58;
constexpr float kMouseReach = 10000;

InstanceRef currentCamera(Env& env) {
    InstanceRef world = getService(env, "Workspace");
    return world ? link(*world, "CurrentCamera") : nullptr;
}

float rollOf(const Instance& camera) {
    auto it = camera.properties.find("Roll");
    const double* roll = it == camera.properties.end() ? nullptr : std::get_if<double>(&it->second);
    return roll ? float(*roll) : 0;
}

CFrame drawnFrom(const Instance& camera) {
    const CFrame cf = cframeOf(camera, "CFrame");
    const float roll = rollOf(camera);
    return roll == 0 ? cf : math::compose(cf, CFrame{{}, math::fromEuler(0, 0, -roll, 0)});
}

struct View {
    CFrame cframe;
    float width, height;
    float tangent;
    float inset;
};

View viewOf(Env& env, const InstanceRef& camera) {
    const Variant size = getProperty(*camera, "ViewportSize");
    const Vector2* s = std::get_if<Vector2>(&size);
    return {drawnFrom(*camera), s && s->x > 0 ? s->x : 1, s && s->y > 0 ? s->y : 1, std::tan(fieldRadians(*camera) / 2),
        camera == currentCamera(env) ? kTopBar : 0};
}

// Discord: prostone_hel - leakd.fr
float projected(const math::Mat& r, int axis, const Vector3& eye, const Vector3& p, float scale) {
    const Vector3 along = math::column(r, axis);
    const float back = -(along.x * eye.x + along.y * eye.y + along.z * eye.z);
    return scale * along.x * p.x + scale * along.y * p.y + scale * along.z * p.z + scale * back;
}

Vector3 seenAt(const View& v, const Vector3& point) {
    const float up = 1 / v.tangent, right = up * v.height / v.width;
    const float depth = 0 - projected(v.cframe.r, 2, v.cframe.position, point, 1);
    const float inverse = 1 / depth;
    const float x = projected(v.cframe.r, 0, v.cframe.position, point, right) * inverse * (v.width / 2) + v.width / 2;
    const float y = v.height / 2 - projected(v.cframe.r, 1, v.cframe.position, point, up) * inverse * (v.height / 2);
    return {x, y, depth};
}

int project(lua_State* L, bool screen) {
    const InstanceRef camera = self(L);
    const Vector3 point = checkVector(L, 2);
    const View v = viewOf(envOf(L), camera);
    const auto [x, y, depth] = seenAt(v, point);
    const bool visible = depth > 0 && x >= 0 && x <= v.width && y >= 0 && y <= v.height;
    dt::push(L, Vector3{x, screen ? y - v.inset : y, depth});
    lua_pushboolean(L, visible);
    return 2;
}

int worldToViewportPoint(lua_State* L) { return project(L, false); }
int worldToScreenPoint(lua_State* L) { return project(L, true); }

Ray rayThrough(const Instance& camera, const View& v, float x, float y, float depth) {
    const float near = -float(number(camera, "NearPlaneZ"));
    const float wide = v.tangent * (v.width / v.height), across = (x - v.width / 2) / v.width, down = -(y - v.height / 2) / v.height;
    const Vector3 slope = math::apply(v.cframe.r, {across * (2 * wide), down * (2 * v.tangent), -1});
    const Vector3 direction = math::scale(slope, 1 / math::magnitude(slope));
    const Vector3 onPlane = math::apply(v.cframe.r, {across * (2 * near * wide), down * (2 * near * v.tangent), -near});
    return {math::add(v.cframe.position, math::add(onPlane, math::scale(direction, depth))), direction};
}

int pointToRay(lua_State* L, bool screen) {
    const InstanceRef camera = self(L);
    const float depth = float(optNumber(L, 4, 0));
    const float y = float(checkNumber(L, 3)), x = float(checkNumber(L, 2));
    const View v = viewOf(envOf(L), camera);
    dt::push(L, rayThrough(*camera, v, x, screen ? y + v.inset : y, depth));
    return 1;
}

// by LeakD - leakd.fr
int viewportPointToRay(lua_State* L) { return pointToRay(L, false); }
int screenPointToRay(lua_State* L) { return pointToRay(L, true); }

int getRenderCFrame(lua_State* L) {
    dt::push(L, drawnFrom(*self(L)));
    return 1;
}

int setRoll(lua_State* L) {
    const double roll = checkNumber(L, 2);
    self(L)->properties["Roll"] = double(float(roll));
    return 0;
}

int getRoll(lua_State* L) {
    lua_pushnumber(L, rollOf(*self(L)));
    return 1;
}

struct Orbit {
    Vector3 focus;
    float distance, heading, elevation;
};

Orbit orbitOf(const Instance& camera) {
    const Vector3 focus = cframeOf(camera, "Focus").position;
    const Vector3 away = math::sub(cframeOf(camera, "CFrame").position, focus);
    const float distance = math::magnitude(away);
    return {focus, distance, std::atan2(away.x, away.z), distance > 0 ? crt::asin(std::clamp(away.y / distance, -1.0f, 1.0f)) : 0};
}

void place(lua_State* L, const InstanceRef& camera, const Orbit& o) {
    const Vector3 away{std::sin(o.heading) * std::cos(o.elevation), std::sin(o.elevation), std::cos(o.heading) * std::cos(o.elevation)};
    const math::Mat r = math::lookAtLegacy(math::add(o.focus, away), o.focus);
    setProperty(L, camera, "CFrame", CFrame{math::add(o.focus, math::scale(math::column(r, 2), o.distance)), r});
}

constexpr float degrees(float d) { return d * kPi / 180; }

int panUnits(lua_State* L) {
    const InstanceRef camera = self(L);
    const float units = std::round(float(checkNumber(L, 2, "int")));
    if (units == 0)
        return 0;
    Orbit o = orbitOf(*camera);
    o.heading -= units * degrees(45);
    place(L, camera, o);
    return 0;
}

// leakd.fr
int tiltUnits(lua_State* L) {
    const InstanceRef camera = self(L);
    const float units = std::round(float(checkNumber(L, 2, "int")));
    Orbit o = orbitOf(*camera);
    o.elevation = std::clamp((std::round(o.elevation / degrees(10)) - units) * degrees(10), -degrees(81), degrees(81));
    place(L, camera, o);
    lua_pushboolean(L, true);
    return 1;
}

int noSpeed(lua_State* L) {
    lua_pushnumber(L, 0);
    return 1;
}

int setCameraPanMode(lua_State* L) {
    if (!lua_isnoneornil(L, 2))
        checkEnum(L, 2, "CameraPanMode");
    return 0;
}

int zoomToExtents(lua_State* L) {
    const InstanceRef camera = self(L);
    const Vector3 size = checkVector(L, 3);
    const CFrame box = checkCFrame(L, 2);
    const View v = viewOf(envOf(L), camera);
    const auto& r = box.r;
    const Vector3 extent{std::fabs(r[0]) * size.x + std::fabs(r[1]) * size.y + std::fabs(r[2]) * size.z,
        std::fabs(r[3]) * size.x + std::fabs(r[4]) * size.y + std::fabs(r[5]) * size.z,
        std::fabs(r[6]) * size.x + std::fabs(r[7]) * size.y + std::fabs(r[8]) * size.z};
    const float widest = std::atan(std::max(v.tangent, v.tangent * v.width / v.height));
    const float distance = math::magnitude(extent) * 0.5f / std::sin(widest);
    CFrame cf = cframeOf(*camera, "CFrame");
    cf.position = math::add(box.position, math::scale(math::column(cf.r, 2), distance));
    setProperty(L, camera, "CFrame", cf);
    setProperty(L, camera, "Focus", CFrame{box.position});
    return 0;
}

struct Glide {
    Vector3 from, to, focus, lastFocus, up, lastUp;
    float distance = 0;
    float duration = 0, spent = 0;
    uint32_t turn = 0;
    bool arrived = false;
};

// by Prostone
bool glide(lua_State* L, const InstanceRef& camera, uint32_t turn) {
    Glide& g = stateOf<Glide>(camera);
    if (g.turn != turn)
        return false;
    if (g.arrived) {
        fire(L, camera, "InterpolationFinished");
        return false;
    }
    g.spent += float(envOf(L).scheduler->frameTime());
    const float share = g.duration > 0 ? std::min(g.spent / g.duration, 1.0f) : 1.0f;
    const Vector3 eye = math::lerp(g.from, g.to, share), focus = math::lerp(g.focus, g.lastFocus, share);
    const math::Mat r = math::lookRotation(math::unit(math::sub(focus, eye)), math::lerp(g.up, g.lastUp, share));
    setProperty(L, camera, "CFrame", CFrame{eye, r});
    setProperty(L, camera, "Focus", CFrame{math::sub(eye, math::scale(math::column(r, 2), g.distance))});
    g.arrived = share >= 1;
    return true;
}

int interpolate(lua_State* L) {
    const InstanceRef camera = self(L);
    const float duration = float(checkNumber(L, 4));
    const CFrame focus = checkCFrame(L, 3), goal = checkCFrame(L, 2);
    if (enumNumber(*camera, "CameraType") != 6)
        raiseError(L, "Attempted to use interpolation with a camera mode other than scriptable.");
    const CFrame from = cframeOf(*camera, "CFrame");
    const Vector3 before = cframeOf(*camera, "Focus").position;
    Glide& g = stateOf<Glide>(camera);
    g = {from.position, goal.position, before, focus.position, math::column(from.r, 1), math::column(goal.r, 1),
        math::magnitude(math::sub(from.position, before)), duration, 0, g.turn + 1, false};
    envOf(L).scheduler->addFrameHook([camera, turn = g.turn](lua_State* main) { return glide(main, camera, turn); });
    return 0;
}

void checkTable(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    if (!lua_istable(L, idx))
        raiseError(L, std::string("Expected table argument, got ") + lua_typename(L, lua_type(L, idx)));
}

void checkObjects(lua_State* L, int idx) {
    for (int i = 1, n = lua_objlen(L, idx); i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        if (!toInstance(L, -1))
            raiseError(L, "Unable to cast value to Object");
        lua_pop(L, 1);
    }
}

// made by Prostone - leakd.fr
bool under(const InstanceRef& part, const std::vector<InstanceRef>& roots) {
    return std::any_of(roots.begin(), roots.end(), [&](const InstanceRef& root) { return part == root || part->isDescendantOf(root.get()); });
}

int getPartsObscuringTarget(lua_State* L) {
    const InstanceRef camera = self(L);
    checkTable(L, 3);
    if (lua_isnoneornil(L, 2) || !lua_istable(L, 2))
        lua_isnoneornil(L, 2) ? missingArgument(L, 1) : castError(L, 2, "Array");
    checkObjects(L, 3);
    const std::vector<InstanceRef> ignored = instanceList(L, 3);
    const Vector3 eye = cframeOf(*camera, "CFrame").position;
    std::vector<Vector3> targets;
    for (int i = 1, n = std::min(lua_objlen(L, 2), 64); i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        if (const float* v = lua_tovector(L, -1))
            targets.push_back({v[0], v[1], v[2]});
        lua_pop(L, 1);
    }
    std::vector<InstanceRef> found;
    std::vector<Vector3> ways;
    for (const Vector3& target : targets)
        ways.push_back(math::sub(target, eye));
    for (const InstanceRef& part : partsAlong(envOf(L), eye, ways)) {
        float t;
        Vector3 normal;
        if ((flag(*part, "CanQuery") || flag(*part, "CanCollide")) && !under(part, ignored) &&
            std::any_of(targets.begin(), targets.end(), [&](const Vector3& target) { return rayPart(part, eye, math::sub(target, eye), t, normal); }))
            found.push_back(part);
    }
    pushInstances(L, found);
    return 1;
}

int getLargestCutoffDistance(lua_State* L) {
    const InstanceRef camera = self(L);
    checkTable(L, 2);
    checkObjects(L, 2);
    const std::vector<InstanceRef> ignored = instanceList(L, 2);
    const Vector3 focus = cframeOf(*camera, "Focus").position, away = math::sub(cframeOf(*camera, "CFrame").position, focus);
    float nearest = 1;
    for (const InstanceRef& part : partsAlong(envOf(L), focus, {away})) {
        float t;
        Vector3 normal;
        if (flag(*part, "CanCollide") && number(*part, "Transparency") <= 0.95 && !under(part, ignored) && rayPart(part, focus, away, t, normal))
            nearest = std::min(nearest, t);
    }
    lua_pushnumber(L, nearest < 1 ? std::max(math::magnitude(away) * (1 - nearest) - 0.1f, 0.0f) : 0);
    return 1;
}

// LeakD Env Logger
double coordinate(lua_State* L, const InstanceRef& mouse, const char* name) {
    pushProperty(L, mouse, name);
    const double value = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return value;
}

struct Pointed {
    Ray ray;
    CFrame origin;
    Seen seen;
};

Pointed pointed(lua_State* L, const InstanceRef& mouse, bool look) {
    Env& env = envOf(L);
    Pointed out;
    const InstanceRef camera = currentCamera(env);
    if (!camera)
        return out;
    const View v = viewOf(env, camera);
    out.ray = rayThrough(*camera, v, float(coordinate(L, mouse, "X")), float(coordinate(L, mouse, "Y")) + v.inset, 0);
    out.origin = {out.ray.origin, math::lookAtLegacy(out.ray.origin, math::add(out.ray.origin, out.ray.direction))};
    if (!look)
        return out;
    std::vector<InstanceRef> ignored;
    for (const InstanceRef& root : {character(env), link(*mouse, "TargetFilter")})
        if (root)
            ignored.push_back(root);
    out.seen = firstSeen(env, out.ray.origin, math::scale(out.ray.direction, kMouseReach), ignored);
    return out;
}

void mouseHit(lua_State* L, const InstanceRef& mouse) {
    Pointed p = pointed(L, mouse, true);
    p.origin.position = p.seen.part ? p.seen.position : math::add(p.ray.origin, math::scale(p.ray.direction, kMouseReach));
    dt::push(L, p.origin);
}

void mouseTarget(lua_State* L, const InstanceRef& mouse) { pushInstance(L, pointed(L, mouse, true).seen.part); }
void mouseOrigin(lua_State* L, const InstanceRef& mouse) { dt::push(L, pointed(L, mouse, false).origin); }
void mouseRay(lua_State* L, const InstanceRef& mouse) { dt::push(L, pointed(L, mouse, false).ray); }

void mouseSurface(lua_State* L, const InstanceRef& mouse) {
    const Seen seen = pointed(L, mouse, true).seen;
    const char* side = "Right";
    if (seen.part && !seen.part->isA("Terrain")) {
        const Vector3 n = math::apply(math::transpose(partCFrame(*seen.part).r), seen.normal);
        const float x = std::fabs(n.x), y = std::fabs(n.y), z = std::fabs(n.z);
        side = x >= y && x >= z ? (n.x > 0 ? "Right" : "Left") : y >= z ? (n.y > 0 ? "Top" : "Bottom") : (n.z > 0 ? "Back" : "Front");
    }
    dt::push(L, enumValue("NormalId", side));
}

// by LeakD
Vector2 windowSize(lua_State* L) {
    const InstanceRef camera = currentCamera(envOf(L));
    const View v = camera ? viewOf(envOf(L), camera) : View{};
    return {v.width, v.height};
}

void drawnThrough(lua_State* L, const InstanceRef& frame, const Variant&) {
    if (InstanceRef camera = link(*frame, "CurrentCamera"))
        setProperty(L, camera, "NearPlaneZ", double(-0.1f));
}

bool chooseCamera(lua_State* L, const InstanceRef& world, Variant& value) {
    InstanceRef* chosen = std::get_if<InstanceRef>(&value);
    if (!chosen || !*chosen || !(*chosen)->isDescendantOf(world.get())) {
        const InstanceRef made = createInstance(envOf(L), "Camera");
        setParent(L, made, world);
        value = made;
    }
    if (const InstanceRef before = link(*world, "CurrentCamera"))
        std::get<InstanceRef>(value)->properties["ViewportSize"] = getProperty(*before, "ViewportSize");
    return true;
}

void cameraChosen(lua_State* L, const InstanceRef& world, const Variant& value) {
    const InstanceRef camera = std::get<InstanceRef>(value);
    for (const InstanceRef& child : std::vector<InstanceRef>(world->children))
        if (child != camera && child->isA("Camera"))
            destroy(L, child);
}

}

void cameraMoved(lua_State* L, const std::vector<InstanceRef>& subtree) {
    static const api::Class* cls = api::findClass("Camera");
    for (const InstanceRef& moved : subtree) {
        if (moved->cls != cls)
            continue;
        const InstanceRef world = getService(envOf(L), "Workspace");
        if (moved == link(*world, "CurrentCamera") && !moved->isDescendantOf(world.get()))
            setProperty(L, world, "CurrentCamera", InstanceRef());
    }
}

Vector3 inWindow(Env& env, const Vector3& point) {
    const InstanceRef camera = currentCamera(env);
    return camera ? seenAt(viewOf(env, camera), point) : Vector3{0, 0, -1};
}

// Discord: prostone_hel - leakd.fr
Ray windowRay(Env& env, float x, float y) {
    const InstanceRef camera = currentCamera(env);
    return camera ? rayThrough(*camera, viewOf(env, camera), x, y, 0) : Ray{};
}

void openCamera() {
    registerPropertyRule("Workspace", "CurrentCamera", chooseCamera);
    registerPropertyHook("Workspace", "CurrentCamera", cameraChosen);
    registerMethod("Camera", "WorldToViewportPoint", worldToViewportPoint);
    registerMethod("Camera", "WorldToScreenPoint", worldToScreenPoint);
    registerMethod("Camera", "ViewportPointToRay", viewportPointToRay);
    registerMethod("Camera", "ScreenPointToRay", screenPointToRay);
    registerMethod("Camera", "GetRenderCFrame", getRenderCFrame);
    registerMethod("Camera", "SetRoll", setRoll);
    registerMethod("Camera", "GetRoll", getRoll);
    registerMethod("Camera", "PanUnits", panUnits);
    registerMethod("Camera", "TiltUnits", tiltUnits);
    registerMethod("Camera", "GetPanSpeed", noSpeed);
    registerMethod("Camera", "GetTiltSpeed", noSpeed);
    registerMethod("Camera", "SetCameraPanMode", setCameraPanMode);
    registerMethod("Camera", "ZoomToExtents", zoomToExtents);
    registerMethod("Camera", "Interpolate", interpolate);
    registerMethod("Camera", "GetPartsObscuringTarget", getPartsObscuringTarget);
    registerMethod("Camera", "GetLargestCutoffDistance", getLargestCutoffDistance);
    registerPropertyHook("ViewportFrame", "CurrentCamera", drawnThrough);

    registerProperty("Mouse", "Hit", mouseHit, nullptr);
    registerProperty("Mouse", "Target", mouseTarget, nullptr);
    registerProperty("Mouse", "Origin", mouseOrigin, nullptr);
    registerProperty("Mouse", "UnitRay", mouseRay, nullptr);
    registerProperty("Mouse", "TargetSurface", mouseSurface, nullptr);
    registerProperty(
        "Mouse", "X", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, std::floor(windowSize(L).x / 2)); }, nullptr);
    registerProperty(
        "Mouse", "Y", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, std::floor(windowSize(L).y / 2) - double(kTopBar)); }, nullptr);
    registerProperty("Mouse", "ViewSizeX", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, windowSize(L).x); }, nullptr);
    registerProperty(
        "Mouse", "ViewSizeY", [](lua_State* L, const InstanceRef&) { lua_pushnumber(L, windowSize(L).y - 2 * double(kTopBar)); }, nullptr);
}

}
