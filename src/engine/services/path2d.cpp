// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/curve_types.h"
#include "engine/services/byte_writer.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"
#include "engine/services/memory_charge.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <optional>

namespace rbx::services {
namespace {

using dt::ControlPoint;

constexpr int kMaxPoints = 100;
constexpr float kTopBar = 58.0f;
constexpr float kChordError = 1e-5f;
constexpr int kMaxHalvings = 24;
constexpr int kMaxPieces = 1 << 25;
constexpr int kArcSteps = 32;
constexpr float kThird = 1.0f / 3.0f;
constexpr float kSixth = 1.0f / 6.0f;
constexpr float kRadians = float(3.14159265358979323846 / 180.0);

struct Parent {
    Vector2 size, corner, centre;
    float cosine = 1, sine = 0;
    bool turned = false;
};

struct PathData {
    std::vector<ControlPoint> points;
    MemoryCharge charge;
    std::optional<Parent> parent;
    bool stale = true;
    double seenAt = -1;
    uint64_t reads = 0;
    std::vector<Vector2> measured;
    std::vector<float> lengths;

    PathData() = default;
    PathData(const PathData& other) : points(other.points), charge(other.charge) {}
};

// made by Prostone - leakd.fr
PathData& dataOf(const InstanceRef& path) {
    return stateOf<PathData>(path);
}

Vector2 operator+(const Vector2& a, const Vector2& b) { return {a.x + b.x, a.y + b.y}; }
Vector2 operator-(const Vector2& a, const Vector2& b) { return {a.x - b.x, a.y - b.y}; }
Vector2 operator*(const Vector2& a, float k) { return {a.x * k, a.y * k}; }
float length(const Vector2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
bool isZero(const Vector2& v) { return v.x == 0 && v.y == 0; }

Vector2 pixels(const UDim2& u, const Vector2& size) {
    return {u.x.scale * size.x + float(u.x.offset), u.y.scale * size.y + float(u.y.offset)};
}
Vector2 toScreen(const Parent& parent, const Vector2& local) {
    const Vector2 at = local + parent.corner;
    if (!parent.turned)
        return at;
    const Vector2 v = at - parent.centre;
    return {(v.x * parent.cosine - v.y * parent.sine) + parent.centre.x, (v.x * parent.sine + v.y * parent.cosine) + parent.centre.y};
}
Vector2 fromScreen(const Parent& parent, Vector2 at) {
    if (parent.turned) {
        const Vector2 v = at - parent.centre;
        at = {(v.x * parent.cosine + v.y * parent.sine) + parent.centre.x, (v.y * parent.cosine - v.x * parent.sine) + parent.centre.y};
    }
    return at - parent.corner;
}

struct Segment {
    enum Kind { Line, Quadratic, Cubic } kind = Line;
    Vector2 p0, control, p1;
    Vector2 c1, c2, c3;

    Vector2 along(float t) const { return ((c3 * t + c2) * t + c1) * t; }
    Vector2 at(float t) const { return along(t) + p0; }
    Vector2 tangent(float t) const { return (c3 * (3.0f * t) + c2 * 2.0f) * t + c1; }
    float speed(float t) const { return rbx::services::length(((c3 * 3.0f) * t + c2 * 2.0f) * t + c1); }
};

Segment makeSegment(const Parent& parent, const ControlPoint& from, const ControlPoint& to) {
    const Vector2 start = pixels(from.position, parent.size), end = pixels(to.position, parent.size);
    const Vector2 right = pixels(from.right, parent.size), left = pixels(to.left, parent.size);
    Segment s;
    s.p0 = toScreen(parent, start);
    s.p1 = toScreen(parent, end);
    if (isZero(right) && isZero(left)) {
        s.c1 = s.p1 - s.p0;
        return s;
    }
    if (isZero(right) || isZero(left)) {
        s.kind = Segment::Quadratic;
        s.control = toScreen(parent, isZero(right) ? end + left : start + right);
        s.c1 = (s.control - s.p0) * 2.0f;
        s.c2 = (s.p0 - s.control * 2.0f) + s.p1;
        return s;
    }
    s.kind = Segment::Cubic;
    const Vector2 a = s.p0, b = toScreen(parent, start + right), c = toScreen(parent, end + left), d = s.p1;
    s.c1 = (b - a) * 3.0f;
    s.c2 = (a + c) * 3.0f - b * 6.0f;
    s.c3 = (d - (c - b) * 3.0f) - a;
    return s;
}

// LeakD Env Logger
class Ruler {
public:
    float measure(const Segment& segment) {
        segment_ = &segment;
        return between(0, segment.along(0), 1, segment.along(1), kMaxHalvings);
    }

private:
    float between(float t0, const Vector2& p0, float t1, const Vector2& p1, int halvings) {
        const float middle = (t0 + t1) * 0.5f;
        const Vector2 p = segment_->along(middle);
        const float whole = length(p1 - p0), halves = length(p - p0) + length(p1 - p);
        if (!(halves - whole >= kChordError) || halvings == 0 || --left_ < 0)
            return halves;
        return between(t0, p0, middle, p, halvings - 1) + between(middle, p, t1, p1, halvings - 1);
    }
    const Segment* segment_ = nullptr;
    int left_ = kMaxPieces;
};

float timeAt(const Segment& segment, float whole, float distance) {
    if (segment.kind == Segment::Line)
        return whole > 0 ? distance / whole : 0.0f;
    const float step = distance / float(kArcSteps);
    float t = 0;
    for (int i = 0; i < kArcSteps; ++i) {
        const float k1 = step / segment.speed(t);
        const float k2 = step / segment.speed(t + k1 * 0.5f);
        const float k3 = step / segment.speed(t + k2 * 0.5f);
        const float k4 = step / segment.speed(t + k3);
        t = t + ((k1 + 2.0f * (k2 + k3)) + k4) * kSixth;
    }
    return t;
}

struct Span {
    float low = FLT_MAX, high = -FLT_MAX;
    void include(float v) {
        low = v < low ? v : low;
        high = v > high ? v : high;
    }
    void line(float a, float d) {
        include(a);
        include(d);
    }
    void quadratic(float a, float m, float d) {
        line(a, d);
        const float t = (a - m) / ((a - 2.0f * m) + d);
        if (t > 0 && t < 1) {
            const float s = 1.0f - t;
            include(((s * s) * a + s * (t * (2.0f * m))) + d * (t * t));
        }
    }
    void cubic(float a, float c1, float c2, float c3) {
        const float b = a + c1 * kThird;
        const float c = (2.0f * b - a) + c2 * kThird;
        const float d = c3 + (3.0f * (c - b) + a);
        line(a, d);
        const float k0 = b - a, k1 = (a - 2.0f * b) + c, k2 = ((-a + 3.0f * b) - 3.0f * c) + d;
        const float h = k1 * k1 - k0 * k2;
        if (!(h > 0))
            return;
        const float root = std::sqrt(h);
        for (const float t : {(-k1 - root) / k2, (-k1 + root) / k2})
            if (t > 0 && t < 1) {
                const float s = 1.0f - t;
                include(t * (t * (s * (3.0f * c) + t * d) + (3.0f * b) * (s * s)) + ((s * s) * s) * a);
            }
    }
};

// by LeakD
bool onScreen(const Env& env, const InstanceRef& object) {
    InstanceRef at = object;
    for (int depth = 0; at && depth < 500; ++depth) {
        if (at->isA("LayerCollector"))
            return at->isA("ScreenGui") && env.game && at->isDescendantOf(env.game.get());
        at = at->parent.lock();
    }
    return false;
}

void lookAtParent(Env& env, PathData& data, const InstanceRef& parent) {
    const GuiRect place = guiRect(env, parent);
    Parent seen;
    seen.size = {float(place.width), float(place.height)};
    seen.corner = {float(place.x), onScreen(env, parent) ? float(place.y + double(kTopBar)) : float(place.y)};
    seen.centre = seen.corner + Vector2{seen.size.x / 2.0f, seen.size.y / 2.0f};
    if (place.rotation != 0) {
        const float angle = float(place.rotation) * kRadians;
        seen.turned = true;
        seen.cosine = float(std::cos(double(angle)));
        seen.sine = float(std::sin(double(angle)));
    }
    data.parent = seen;
    data.seenAt = env.scheduler ? env.scheduler->time() : 0;
    data.reads = guiReads(env);
}

bool isPlace(const InstanceRef& parent) {
    return parent && parent->isA("GuiBase2d");
}

Parent parentOf(lua_State* L, const InstanceRef& path) {
    Env& env = envOf(L);
    PathData& data = dataOf(path);
    const InstanceRef parent = path->parent.lock();
    if (isPlace(parent)) {
        if (!data.parent || data.reads != guiReads(env) || !env.scheduler || data.seenAt != env.scheduler->time())
            lookAtParent(env, data, parent);
        data.stale = false;
    } else if (!data.parent || data.stale) {
        raiseError(L, "Attempting to use Path2D with invalid parent");
    }
    return *data.parent;
}

// Discord: prostone_hel - leakd.fr
struct Curve {
    Parent parent;
    std::vector<Segment> segments;
};

int segmentCount(const InstanceRef& path) {
    const int count = int(dataOf(path).points.size());
    return count < 2 ? 0 : count >= 3 && flag(*path, "Closed") ? count : count - 1;
}

Curve curveOf(lua_State* L, const InstanceRef& path) {
    Curve curve{parentOf(L, path), {}};
    const std::vector<ControlPoint>& points = dataOf(path).points;
    const int count = segmentCount(path);
    curve.segments.reserve(size_t(count));
    for (int i = 0; i < count; ++i)
        curve.segments.push_back(makeSegment(curve.parent, points[size_t(i)], points[size_t(i + 1) % points.size()]));
    return curve;
}

struct Place {
    size_t segment = 0;
    float t = 0;
};

float share(double value) {
    const float t = float(value);
    return t >= 0 ? std::min(t, 1.0f) : 0.0f;
}

Place placeAt(PathData&, const Curve& curve, float t) {
    const float scaled = t * float(curve.segments.size());
    const size_t segment = std::min(size_t(scaled), curve.segments.size() - 1);
    return {segment, scaled - float(segment)};
}

const std::vector<float>& lengthsOf(PathData& data, const Curve& curve) {
    std::vector<Vector2> shape;
    shape.reserve(curve.segments.size() * 3);
    for (const Segment& segment : curve.segments)
        shape.insert(shape.end(), {segment.c1, segment.c2, segment.c3});
    if (shape.size() == data.measured.size() && std::memcmp(shape.data(), data.measured.data(), shape.size() * sizeof(Vector2)) == 0)
        return data.lengths;
    data.lengths.clear();
    Ruler ruler;
    for (const Segment& segment : curve.segments)
        data.lengths.push_back(ruler.measure(segment));
    data.measured = std::move(shape);
    return data.lengths;
}

// by LeakD - leakd.fr
Place placeAtLength(PathData& data, const Curve& curve, float t) {
    const std::vector<float>& lengths = lengthsOf(data, curve);
    float total = 0;
    for (const float length : lengths)
        total += length;
    float left = t * total;
    for (size_t i = 0; i < lengths.size(); ++i) {
        if (left <= lengths[i])
            return {i, timeAt(curve.segments[i], lengths[i], left)};
        left -= lengths[i];
    }
    return {};
}

ControlPoint checkPoint(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    const ControlPoint* point = dt::testControlPoint(L, idx);
    if (!point)
        castError(L, idx, "Path2DControlPoint");
    return *point;
}

int checkIndex(lua_State* L, int idx) {
    const double n = std::round(checkNumber(L, idx, "int"));
    return n >= -2147483648.0 && n < 2147483648.0 ? int(n) : INT32_MIN;
}

[[noreturn]] void indexError(lua_State* L, const char* method, int index) {
    raiseError(L, std::string("Path2D:") + method + "() at index " + std::to_string(index) + " access out of bounds");
}
[[noreturn]] void limitError(lua_State* L, const char* method) {
    raiseError(L, std::string("Path2D:") + method + "() only supports " + std::to_string(kMaxPoints) + " control points.");
}

void changed(lua_State* L, const InstanceRef& path, bool replaced) {
    PathData& data = dataOf(path);
    data.stale = true;
    const double last = double(std::max<size_t>(1, data.points.size()));
    if (number(*path, "SelectedControlPoint") > last)
        setProperty(L, path, "SelectedControlPoint", last);
    else if (replaced)
        fireChanged(L, path, "SelectedControlPointData");
    fire(L, path, "ControlPointChanged");
}

// leakd.fr
int getMaxControlPoints(lua_State* L) {
    lua_pushinteger(L, kMaxPoints);
    return 1;
}

int getSegmentCount(lua_State* L) {
    lua_pushinteger(L, segmentCount(self(L)));
    return 1;
}

int getControlPoints(lua_State* L) {
    const std::vector<ControlPoint> points = dataOf(self(L)).points;
    lua_createtable(L, int(points.size()), 0);
    for (size_t i = 0; i < points.size(); ++i) {
        dt::pushControlPoint(L, points[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

int setControlPoints(lua_State* L) {
    const InstanceRef path = self(L);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2) || castName(L, 2) == "Dictionary")
        castError(L, 2, "Array");
    const int given = lua_objlen(L, 2), count = std::min(given, kMaxPoints);
    dataOf(path).points.clear();
    dataOf(path).stale = true;
    dataOf(path).charge.set(L, size_t(count) * sizeof(ControlPoint));
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        const ControlPoint* point = dt::testControlPoint(L, -1);
        if (!point)
            raiseError(L, "Variant cast failed");
        dataOf(path).points.push_back(*point);
        lua_pop(L, 1);
    }
    if (given > kMaxPoints)
        limitError(L, "SetControlPoints");
    changed(L, path, true);
    return 0;
}

int getControlPoint(lua_State* L) {
    const std::vector<ControlPoint>& points = dataOf(self(L)).points;
    const int index = checkIndex(L, 2);
    if (index < 1 || size_t(index) > points.size())
        indexError(L, "GetControlPoint", index);
    dt::pushControlPoint(L, ControlPoint(points[size_t(index) - 1]));
    return 1;
}

// by Prostone
int insertControlPoint(lua_State* L) {
    const InstanceRef path = self(L);
    const ControlPoint point = checkPoint(L, 3);
    const int index = checkIndex(L, 2);
    std::vector<ControlPoint>& points = dataOf(path).points;
    if (index < 1 || size_t(index) > points.size() + 1)
        indexError(L, "InsertControlPoint", index);
    if (points.size() >= size_t(kMaxPoints))
        limitError(L, "InsertControlPoint");
    if (!isPlace(path->parent.lock()))
        raiseError(L, "Attempting to use Path2D with invalid parent");
    dataOf(path).charge.set(L, (points.size() + 1) * sizeof(ControlPoint));
    points.insert(points.begin() + (index - 1), point);
    changed(L, path, true);
    return 0;
}

int removeControlPoint(lua_State* L) {
    const InstanceRef path = self(L);
    const int index = checkIndex(L, 2);
    std::vector<ControlPoint>& points = dataOf(path).points;
    if (index < 1 || size_t(index) > points.size())
        indexError(L, "RemoveControlPoint", index);
    points.erase(points.begin() + (index - 1));
    changed(L, path, false);
    return 0;
}

int updateControlPoint(lua_State* L) {
    const InstanceRef path = self(L);
    const ControlPoint point = checkPoint(L, 3);
    const int index = checkIndex(L, 2);
    std::vector<ControlPoint>& points = dataOf(path).points;
    if (index < 1 || size_t(index) > points.size())
        indexError(L, "UpdateControlPoint", index);
    if (!isPlace(path->parent.lock()))
        raiseError(L, "Attempting to use Path2D with invalid parent");
    points[size_t(index) - 1] = point;
    changed(L, path, true);
    return 0;
}

int getLength(lua_State* L) {
    const InstanceRef path = self(L);
    if (dataOf(path).points.empty()) {
        lua_pushnumber(L, 0);
        return 1;
    }
    const Curve curve = curveOf(L, path);
    float total = 0;
    for (const float length : lengthsOf(dataOf(path), curve))
        total += length;
    lua_pushnumber(L, total);
    return 1;
}

// made by Prostone - leakd.fr
int getBoundingRect(lua_State* L) {
    const InstanceRef path = self(L);
    const Curve curve = curveOf(L, path);
    Span x, y;
    for (const Segment& s : curve.segments) {
        if (s.kind == Segment::Line) {
            x.line(s.p0.x, s.p1.x);
            y.line(s.p0.y, s.p1.y);
        } else if (s.kind == Segment::Quadratic) {
            x.quadratic(s.p0.x, s.control.x, s.p1.x);
            y.quadratic(s.p0.y, s.control.y, s.p1.y);
        } else {
            x.cubic(s.p0.x, s.c1.x, s.c2.x, s.c3.x);
            y.cubic(s.p0.y, s.c1.y, s.c2.y, s.c3.y);
        }
    }
    if (curve.segments.empty()) {
        dt::push(L, Rect{{-FLT_MAX, -FLT_MAX}, {FLT_MAX, FLT_MAX}});
        return 1;
    }
    const float thickness = float(number(*path, "Thickness"));
    const float margin = thickness > 0 ? 0.5f + thickness / 2.0f : 0.0f;
    dt::push(L, Rect{{x.low - margin, y.low - margin}, {x.high + margin, y.high + margin}});
    return 1;
}

using Find = Place (*)(PathData& data, const Curve& curve, float t);

Curve curveToSample(lua_State* L, const InstanceRef& path, const char* method) {
    Curve curve = curveOf(L, path);
    if (curve.segments.empty())
        raiseError(L, std::string("Path2D:") + method + "() attempting to query with zero segments");
    return curve;
}

int position(lua_State* L, const char* method, Find find) {
    const float t = share(checkNumber(L, 2));
    const InstanceRef path = self(L);
    const Curve curve = curveToSample(L, path, method);
    const Place place = find(dataOf(path), curve, t);
    const Vector2 at = fromScreen(curve.parent, curve.segments[place.segment].at(place.t));
    if (isPlace(path->parent.lock())) {
        dt::push(L, UDim2{{at.x / curve.parent.size.x, 0}, {at.y / curve.parent.size.y, 0}});
        return 1;
    }
    auto whole = [](float v) { return v >= -2147483648.0f && v < 2147483648.0f ? int32_t(v) : INT32_MIN; };
    dt::push(L, UDim2{{0, whole(at.x)}, {0, whole(at.y)}});
    return 1;
}

// LeakD Env Logger
int tangent(lua_State* L, const char* method, Find find) {
    const float t = share(checkNumber(L, 2));
    const InstanceRef path = self(L);
    const Curve curve = curveToSample(L, path, method);
    const Place place = find(dataOf(path), curve, t);
    dt::push(L, curve.segments[place.segment].tangent(place.t));
    return 1;
}

int getPositionOnCurve(lua_State* L) { return position(L, "GetPositionOnCurve", placeAt); }
int getTangentOnCurve(lua_State* L) { return tangent(L, "GetTangentOnCurve", placeAt); }
int getPositionOnCurveArcLength(lua_State* L) { return position(L, "GetPositionOnCurveArcLength", placeAtLength); }
int getTangentOnCurveArcLength(lua_State* L) { return tangent(L, "GetTangentOnCurveArcLength", placeAtLength); }

template <int High>
bool rangeRule(lua_State*, const InstanceRef&, Variant& value) {
    if (double* n = std::get_if<double>(&value))
        *n = *n >= 0 ? std::min(*n, double(High)) : 0.0;
    return true;
}

bool selectedRule(lua_State*, const InstanceRef& path, Variant& value) {
    if (double* n = std::get_if<double>(&value))
        *n = std::clamp(*n, 1.0, double(std::max<size_t>(1, dataOf(path).points.size())));
    return true;
}

void selectedChanged(lua_State* L, const InstanceRef& path, const Variant&) {
    fireChanged(L, path, "SelectedControlPointData");
}

void closedChanged(lua_State*, const InstanceRef& path, const Variant&) {
    dataOf(path).stale = true;
}

void getSelectedData(lua_State* L, const InstanceRef& path) {
    const std::vector<ControlPoint>& points = dataOf(path).points;
    const double selected = number(*path, "SelectedControlPoint");
    dt::pushControlPoint(L, selected >= 1 && selected <= double(points.size()) ? ControlPoint(points[size_t(selected) - 1]) : ControlPoint{});
}

std::string pointBytes(const InstanceRef& path) {
    const std::vector<ControlPoint>& points = dataOf(path).points;
    ByteWriter out;
    out.integer(int(points.size()));
    for (const ControlPoint& point : points) {
        out.byte(0x23);
        for (const UDim2* u : {&point.position, &point.left, &point.right})
            out.number(u->x.scale).integer(u->x.offset).number(u->y.scale).integer(u->y.offset);
    }
    return out.take();
}

// by LeakD
}

void pathMoved(lua_State* L, const InstanceRef& moved) {
    if (std::string_view(moved->cls->name) != "Path2D")
        return;
    const InstanceRef parent = moved->parent.lock();
    if (isPlace(parent))
        lookAtParent(envOf(L), dataOf(moved), parent);
}

void openPath2D() {
    registerMethod("Path2D", "GetMaxControlPoints", getMaxControlPoints);
    registerMethod("Path2D", "GetSegmentCount", getSegmentCount);
    registerMethod("Path2D", "GetControlPoints", getControlPoints);
    registerMethod("Path2D", "SetControlPoints", setControlPoints);
    registerMethod("Path2D", "GetControlPoint", getControlPoint);
    registerMethod("Path2D", "InsertControlPoint", insertControlPoint, nullptr, false);
    registerMethod("Path2D", "RemoveControlPoint", removeControlPoint);
    registerMethod("Path2D", "UpdateControlPoint", updateControlPoint, nullptr, false);
    registerMethod("Path2D", "GetLength", getLength);
    registerMethod("Path2D", "GetBoundingRect", getBoundingRect);
    registerMethod("Path2D", "GetPositionOnCurve", getPositionOnCurve);
    registerMethod("Path2D", "GetPositionOnCurveArcLength", getPositionOnCurveArcLength);
    registerMethod("Path2D", "GetTangentOnCurve", getTangentOnCurve);
    registerMethod("Path2D", "GetTangentOnCurveArcLength", getTangentOnCurveArcLength);
    registerPropertyRule("Path2D", "Thickness", rangeRule<100>);
    registerPropertyRule("Path2D", "Transparency", rangeRule<1>);
    registerPropertyRule("Path2D", "SelectedControlPoint", selectedRule);
    registerPropertyHook("Path2D", "SelectedControlPoint", selectedChanged);
    registerPropertyHook("Path2D", "Closed", closedChanged);
    registerProperty("Path2D", "SelectedControlPointData", getSelectedData, nullptr);
    registerStoredBytes("Path2D", "PropertiesSerialize", pointBytes);
    registerStateCopy("Path2D", copyState<PathData>);
}

}
