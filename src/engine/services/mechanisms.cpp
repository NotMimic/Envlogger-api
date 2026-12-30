// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/simulation.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace rbx::services::sim {
namespace {

constexpr float kPi = 3.14159274f;
constexpr float kDegree = kPi / 180;
constexpr float kCloses = 72;
constexpr float kTurnsBack = 4 * kPi;
constexpr float kPlaced = 0.999f;
constexpr float kLinearSlop = 0.05f;
constexpr float kAngularSlop = kDegree;
constexpr float kLinearShare = 0.7f;
constexpr float kColdStart = 0.8791f;
constexpr float kColdTurn = 1.059f;
constexpr float kHingeFriction = 0.02f;
constexpr float kPulls = 187800, kDamps = 994;

const EnumValue* itemOf(const Variant& v) { return std::get_if<EnumValue>(&v); }

std::string_view item(const Instance& inst, const char* property) {
    Variant v = getProperty(inst, property);
    const EnumValue* e = itemOf(v);
    return e && e->item ? std::string_view(e->item->name) : std::string_view();
}

float scalar(const Instance& inst, const char* property, float fallback = 0) {
    Variant v = getProperty(inst, property);
    const double* d = std::get_if<double>(&v);
    if (!d || std::isnan(*d))
        return fallback;
    return float(std::clamp(*d, -1e18, 1e18));
}

Vector3 triple(const Instance& inst, const char* property, const Vector3& fallback = {0, 0, 0}) {
    Variant v = getProperty(inst, property);
    const Vector3* p = std::get_if<Vector3>(&v);
    return p && std::isfinite(p->x) && std::isfinite(p->y) && std::isfinite(p->z) ? *p : fallback;
}

std::array<float, 3> limits(const Instance& inst, const char* property) {
    Variant v = getProperty(inst, property);
    const Vector3* p = std::get_if<Vector3>(&v);
    std::array<float, 3> out{};
    if (p)
        for (int i = 0; i < 3; ++i) {
            const float most = std::fabs(i == 0 ? p->x : i == 1 ? p->y : p->z);
            out[i] = std::isnan(most) ? 0 : most;
        }
    return out;
}

// made by Prostone - leakd.fr
Vector3 shorten(const Vector3& value, float most) {
    float length = math::magnitude(value);
    return length > most && length > 0 ? math::scale(value, std::max(most, 0.0f) / length) : value;
}

Vector3 unitOr(const Vector3& v, const Vector3& other) {
    const float length = math::magnitude(v);
    return length > 1e-6f && std::isfinite(length) ? math::scale(v, 1 / length) : other;
}

Vector3 turnBetween(const Mat& from, const Mat& to) {
    Vector3 axis;
    float angle;
    math::toAxisAngle(math::mul(to, math::transpose(from)), axis, angle);
    if (!std::isfinite(angle) || !finite(axis))
        return {0, 0, 0};
    return math::scale(axis, angle);
}

float angleBetween(const Vector3& a, const Vector3& b) {
    return std::atan2(math::magnitude(math::cross(a, b)), math::dot(a, b));
}

Vector3 turnTo(const Vector3& from, const Vector3& to) {
    return math::scale(unitOr(math::cross(from, to), {0, 0, 0}), angleBetween(from, to));
}

Vector3 column(const Mat& m, int k) { return math::column(m, k); }

void across(const Vector3& axis, Vector3& first, Vector3& second) {
    first = math::unit(math::cross(axis, std::fabs(axis.x) < 0.7f ? Vector3{1, 0, 0} : Vector3{0, 1, 0}));
    second = math::cross(axis, first);
}

float predict(float speed, float error, float responsiveness, float dt, int ahead) {
    const float r = std::clamp(responsiveness, 5.0f, 200.0f), pull = r * r / 4;
    for (int i = std::clamp(int(dt / kStep + 0.5f), 1, kTicks); i > 0; --i) {
        const float next = speed + kStep * (pull * error - r * speed);
        error -= float(ahead) * kStep * speed;
        speed = next;
    }
    return speed;
}

float dotAll(const Row& r, const Body* a, const Body* b, Vector3 Body::*v, Vector3 Body::*w) {
    float speed = 0;
    if (a)
        speed += math::dot(r.la, a->*v) + math::dot(r.aa, a->*w);
    if (b)
        speed += math::dot(r.lb, b->*v) + math::dot(r.ab, b->*w);
    return speed;
}

// LeakD Env Logger
struct Maker {
    Rows speeds, places;
    float dt;
    Vector3 led, ledTurn;

    Maker(Body* a, Body* b, float dt) : dt(dt) {
        speeds.a = places.a = a;
        speeds.b = places.b = b;
        places.places = true;
    }

    Row along(const Vector3& e, const Vector3& first, const Vector3& second) const {
        Row r;
        r.la = math::neg(e);
        r.lb = e;
        r.aa = speeds.a ? math::neg(math::cross(math::sub(first, speeds.a->pose.position), e)) : Vector3{};
        r.ab = speeds.b ? math::cross(math::sub(second, speeds.b->pose.position), e) : Vector3{};
        return r;
    }
    Row along(const Vector3& e, const Vector3& at) const { return along(e, at, at); }
    Row about(const Vector3& e) const { return {{}, math::neg(e), {}, e}; }

    float before(const Row& r) const { return dotAll(r, speeds.a, speeds.b, &Body::v0, &Body::w0) - lead(r); }
    float lead(const Row& r) const {
        return math::dot(r.lb, r.lb) > 0 ? math::dot(r.lb, led) : math::dot(r.ab, ledTurn);
    }
    float now(const Row& r) const { return dotAll(r, speeds.a, speeds.b, &Body::v, &Body::w); }

    void hold(const Row& r) {
        if (speeds.count < Rows::kMost)
            speeds.row[speeds.count++] = r;
    }
    void hold(Row r, float goal, float most) {
        r.goal = goal + lead(r);
        r.low = -most;
        r.high = most;
        hold(r);
    }
    void put(Row r, float error) {
        r.goal = -kPlaced * error / dt;
        r.low = -kNoLimit;
        r.high = kNoLimit;
        if (places.count < Rows::kMost && std::isfinite(r.goal))
            places.row[places.count++] = r;
    }

// by LeakD
    void holdPoint(const Vector3& first, const Vector3& second) {
        const Vector3 apart = math::sub(second, first), middle = math::add(first, math::scale(apart, 0.5f));
        const Vector3 closed = shorten(apart, kCloses * dt);
        for (const Vector3& e : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}}) {
            Row row = along(e, middle);
            row.goal = lead(row);
            hold(row);
            put(along(e, first, second), math::dot(closed, e));
        }
    }
    void holdTurn(const Vector3& turn, std::initializer_list<Vector3> axes) {
        const Vector3 back = shorten(turn, kTurnsBack * dt);
        for (const Vector3& e : axes) {
            Row row = about(e);
            row.goal = lead(row);
            hold(row);
            put(row, -math::dot(back, e));
        }
    }
    void limit(Row r, float over, bool angle, float bounce) {
        if (!(over > 0))
            return;
        const float speed = before(r);
        r.goal = bounce > 0 && speed > 0 ? -bounce * speed : 0;
        r.high = 0;
        hold(r);
        const float slop = angle ? kAngularSlop : kLinearSlop;
        if (over > slop)
            put(r, (over - slop) * (angle ? 1 : kLinearShare));
    }
    void between(const Row& r, float value, float low, float high, bool angle, float bounce) {
        limit(r, value - high, angle, bounce);
        Row back = r;
        back.la = math::neg(r.la);
        back.aa = math::neg(r.aa);
        back.lb = math::neg(r.lb);
        back.ab = math::neg(r.ab);
        limit(back, low - value, angle, bounce);
    }
    void coldStart(int from, float share = kColdStart) {
        for (int i = from; i < speeds.count; ++i) {
            Row& r = speeds.row[i];
            const float speed = now(r);
            r.goal = speed + (r.goal - speed) * share;
        }
    }
};

// Discord: prostone_hel - leakd.fr
float turnShare(const Body& body) { return 0.05f * body.yields * body.mass; }

double response(const Row& r, const Row& o, const Body* a, const Body* b, const Mat& ia, const Mat& ib, bool places) {
    double k = 0;
    auto side = [&](const Body* body, const Mat& inverse, const Vector3& l1, const Vector3& a1, const Vector3& l2, const Vector3& a2) {
        if (!body)
            return;
        const float mass = places ? body->yields : body->invMass, turn = places ? turnShare(*body) : 1;
        k += double(math::dot(l1, l2)) * mass + double(math::dot(a1, math::apply(inverse, a2))) * turn;
    };
    side(a, ia, r.la, r.aa, o.la, o.aa);
    side(b, ib, r.lb, r.ab, o.lb, o.ab);
    return k;
}

void finish(Rows& rows, std::vector<Rows>& out) {
    if (!rows.count || (!rows.a && !rows.b))
        return;
    const Mat ia = rows.a ? rows.a->worldInverse() : Mat{}, ib = rows.b ? rows.b->worldInverse() : Mat{};
    for (int i = 0; i < rows.count; ++i)
        for (int j = 0; j < rows.count; ++j)
            rows.k[i][j] = response(rows.row[i], rows.row[j], rows.a, rows.b, ia, ib, rows.places);
    out.push_back(rows);
}

void direct(const Rows& rows, const double* need, double* x) {
    const int n = rows.count;
    const auto coupled = [&](int i, int j) { return i == j ? rows.k[i][i] * (1 + rows.row[i].soft) : rows.k[i][j]; };
    bool free[Rows::kMost];
    for (int i = 0; i < n; ++i)
        free[i] = true;
    for (int round = 0; round <= n; ++round) {
        int index[Rows::kMost], m = 0;
        for (int i = 0; i < n; ++i)
            if (free[i])
                index[m++] = i;
        double t[Rows::kMost][Rows::kMost + 1];
        for (int i = 0; i < m; ++i) {
            t[i][m] = need[index[i]];
            for (int j = 0; j < n; ++j)
                if (!free[j])
                    t[i][m] -= rows.k[index[i]][j] * x[j];
            for (int j = 0; j < m; ++j)
                t[i][j] = coupled(index[i], index[j]);
        }
        bool used[Rows::kMost] = {};
        for (int c = 0; c < m; ++c) {
            if (!(t[c][c] > 1e-7 * rows.k[index[c]][index[c]]))
                continue;
            used[c] = true;
            for (int r = c + 1; r < m; ++r) {
                const double f = t[r][c] / t[c][c];
                for (int j = c; j <= m; ++j)
                    t[r][j] -= f * t[c][j];
            }
        }
        for (int c = m - 1; c >= 0; --c) {
            double sum = t[c][m];
            for (int j = c + 1; j < m; ++j)
                sum -= t[c][j] * x[index[j]];
            x[index[c]] = used[c] ? sum / t[c][c] : 0;
        }
        bool crossed = false;
        for (int i = 0; i < m; ++i) {
            const Row& r = rows.row[index[i]];
            const double kept = std::clamp(x[index[i]], double(r.low), double(r.high));
            if (kept != x[index[i]]) {
                x[index[i]] = kept;
                free[index[i]] = false;
                crossed = true;
            }
        }
        if (!crossed)
            return;
    }
}

// by LeakD - leakd.fr
void inTurn(const Rows& rows, const double* need, double* x) {
    for (int sweep = 0; sweep < 60; ++sweep) {
        double moved = 0;
        for (int i = 0; i < rows.count; ++i) {
            const double k = rows.k[i][i] * (1 + rows.row[i].soft);
            if (!(k > 1e-12))
                continue;
            double left = need[i] - rows.k[i][i] * rows.row[i].soft * x[i];
            for (int j = 0; j < rows.count; ++j)
                left -= rows.k[i][j] * x[j];
            const double next = std::clamp(x[i] + left / k, double(rows.row[i].low), double(rows.row[i].high));
            moved = std::max(moved, std::fabs(next - x[i]) * k);
            x[i] = next;
        }
        if (moved < 1e-7)
            return;
    }
}

void shortened(const Rows& rows, const double* need, double* x) {
    const int n = rows.joined;
    auto length = [&] {
        double sum = 0;
        for (int i = 0; i < n; ++i)
            sum += x[i] * x[i];
        return std::sqrt(sum);
    };
    if (!(length() > rows.most))
        return;
    for (int round = 0; round < 200; ++round) {
        double next[Rows::kMost], old[Rows::kMost], moved = 0;
        for (int i = 0; i < rows.count; ++i) {
            double left = need[i];
            for (int j = 0; j < rows.count; ++j)
                left -= rows.k[i][j] * x[j];
            next[i] = x[i] + (rows.k[i][i] > 1e-12 ? left / (3 * rows.k[i][i]) : 0);
        }
        for (int i = 0; i < rows.count; ++i) {
            old[i] = x[i];
            x[i] = std::clamp(next[i], double(rows.row[i].low), double(rows.row[i].high));
        }
        if (const double l = length(); l > rows.most)
            for (int i = 0; i < n; ++i)
                x[i] *= rows.most / l;
        for (int i = 0; i < rows.count; ++i)
            moved = std::max(moved, std::fabs(x[i] - old[i]));
        if (moved <= 1e-7 * rows.most)
            return;
    }
}

// leakd.fr
}

void Simulation::solve(Rows& rows) {
    Body *a = rows.a, *b = rows.b;
    Vector3 Body::*v = rows.places ? &Body::pv : &Body::v;
    Vector3 Body::*w = rows.places ? &Body::pw : &Body::w;
    const int n = rows.count;
    double need[Rows::kMost], x[Rows::kMost] = {};
    bool limited = false;
    for (int i = 0; i < n; ++i) {
        const Row& r = rows.row[i];
        need[i] = double(r.goal) - dotAll(r, a, b, v, w);
        for (int j = 0; j < n; ++j)
            need[i] += rows.k[i][j] * rows.row[j].impulse;
        limited = limited || r.low > -kNoLimit || r.high < kNoLimit;
    }
    direct(rows, need, x);
    if (limited)
        inTurn(rows, need, x);
    if (rows.joined)
        shortened(rows, need, x);
    Vector3 pushA{}, turnA{}, pushB{}, turnB{};
    for (int i = 0; i < n; ++i) {
        Row& r = rows.row[i];
        const float l = float(x[i] - r.impulse);
        if (!std::isfinite(l))
            continue;
        r.impulse = x[i];
        pushA = math::add(pushA, math::scale(r.la, l));
        turnA = math::add(turnA, math::scale(r.aa, l));
        pushB = math::add(pushB, math::scale(r.lb, l));
        turnB = math::add(turnB, math::scale(r.ab, l));
    }
    auto give = [&](Body* body, const Vector3& push, const Vector3& turn) {
        if (!body)
            return;
        const float mass = rows.places ? body->yields : body->invMass, share = rows.places ? turnShare(*body) : 1;
        body->*v = math::add(body->*v, math::scale(push, mass));
        body->*w = math::add(body->*w, math::scale(body->turn(turn), share));
    };
    give(a, pushA, turnA);
    give(b, pushB, turnB);
}

namespace {

// by Prostone
void addForce(Body& body, const Vector3& force, float dt) {
    if (finite(force))
        body.v = math::add(body.v, math::scale(force, body.invMass * dt));
}

void addTorque(Body& body, const Vector3& torque, float dt) {
    if (finite(torque))
        body.w = math::add(body.w, body.turn(math::scale(torque, dt)));
}

void pushAt(Body* body, const Vector3& force, const Vector3& at, float dt) {
    if (!body || !finite(force))
        return;
    addForce(*body, force, dt);
    addTorque(*body, math::cross(math::sub(at, body->pose.position), force), dt);
}

struct Drive {
    const char *type, *speed, *force, *acceleration, *servoSpeed, *servoForce, *target, *responsiveness;
};
constexpr Drive kHingeDrive{"ActuatorType", "AngularVelocity", "MotorMaxTorque", "MotorMaxAcceleration", "AngularSpeed",
    "ServoMaxTorque", "TargetAngle", "AngularResponsiveness"};
constexpr Drive kSlideDrive{"ActuatorType", "Velocity", "MotorMaxForce", "MotorMaxAcceleration", "Speed", "ServoMaxForce",
    "TargetPosition", "LinearResponsiveness"};
constexpr Drive kTurnDrive{"AngularActuatorType", "AngularVelocity", "MotorMaxTorque", "MotorMaxAngularAcceleration",
    "AngularSpeed", "ServoMaxTorque", "TargetAngle", "AngularResponsiveness"};

void actuate(Maker& m, const Instance& joint, const Drive& drive, const Row& row, float value, float unit, float lost, bool cold) {
    const std::string_view type = item(joint, drive.type);
    const float before = m.before(row);
    const int from = m.speeds.count;
    float wanted, most;
    if (type == "Motor") {
        const float change = std::max(scalar(joint, drive.acceleration, 1e18f), 0.0f) * m.dt;
        wanted = std::clamp(scalar(joint, drive.speed), before - change, before + change);
        most = std::fabs(scalar(joint, drive.force));
    } else if (type == "Servo") {
        const float fastest = std::max(scalar(joint, drive.servoSpeed), 0.0f);
        const float error = (scalar(joint, drive.target) - value) * unit;
        wanted = std::clamp(predict(before, error, scalar(joint, drive.responsiveness, 45), m.dt, -1), -fastest, fastest);
        most = std::fabs(scalar(joint, drive.servoForce));
    } else {
        if (lost > 0)
            m.hold(row, 0, lost * m.dt);
        return;
    }
    m.hold(row, wanted, std::max(most - lost, 0.0f) * m.dt);
    if (cold)
        m.coldStart(from);
}

// made by Prostone - leakd.fr
float turned(const Vector3& axis, const Vector3& from, const Vector3& to) {
    return std::atan2(math::dot(math::cross(from, to), axis), math::dot(from, to)) / kDegree;
}

void hinge(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1, Kept& kept) {
    const Vector3 axis = column(at0.r, 0);
    m.holdPoint(at0.position, at1.position);
    m.speeds.bent = m.speeds.count;
    m.holdTurn(turnTo(column(at1.r, 0), axis), {column(at0.r, 1), column(at0.r, 2)});
    const float angle = turned(axis, column(at0.r, 1), column(at1.r, 1));
    const Row row = m.about(axis);
    if (flag(joint, "LimitsEnabled"))
        m.between(row, angle * kDegree, scalar(joint, "LowerAngle", -45) * kDegree, scalar(joint, "UpperAngle", 45) * kDegree, true,
            scalar(joint, "Restitution"));
    actuate(m, joint, kHingeDrive, row, angle, kDegree, kHingeFriction * kept.load, false);
}

void slider(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1, bool turns, bool cold) {
    const Vector3 x = column(at0.r, 0), y = column(at0.r, 1), z = column(at0.r, 2);
    const Vector3 d = math::sub(at1.position, at0.position);
    const float place = math::dot(d, x);
    const Vector3 off = math::sub(d, math::scale(x, place)), closed = shorten(off, kCloses * m.dt);
    const Vector3 middle = math::sub(at1.position, math::scale(off, 0.5f));
    for (const Vector3& e : {y, z}) {
        m.hold(m.along(e, middle));
        m.put(m.along(e, at1.position), math::dot(closed, e));
    }
    if (!turns) {
        m.holdTurn(turnBetween(at1.r, at0.r), {x, y, z});
    } else {
        const float lean = scalar(joint, "InclinationAngle") * kDegree;
        const Vector3 axis = math::add(math::scale(x, std::cos(lean)), math::scale(y, std::sin(lean)));
        const Vector3 zero = math::sub(math::scale(y, std::cos(lean)), math::scale(x, std::sin(lean)));
        m.holdTurn(turnTo(column(at1.r, 0), axis), {zero, z});
        const float angle = turned(axis, zero, column(at1.r, 1));
        const Row row = m.about(axis);
        if (flag(joint, "AngularLimitsEnabled"))
            m.between(row, angle * kDegree, scalar(joint, "LowerAngle", -45) * kDegree, scalar(joint, "UpperAngle", 45) * kDegree,
                true, scalar(joint, "AngularRestitution"));
        actuate(m, joint, kTurnDrive, row, angle, kDegree, 0, cold);
    }
    const Row row = m.along(x, middle);
    if (flag(joint, "LimitsEnabled"))
        m.between(row, place, scalar(joint, "LowerLimit"), scalar(joint, "UpperLimit", 5), false, scalar(joint, "Restitution"));
    actuate(m, joint, kSlideDrive, row, place, 1, 0, cold);
}

// LeakD Env Logger
void ball(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1) {
    m.holdPoint(at0.position, at1.position);
    const Vector3 from = column(at0.r, 0), to = column(at1.r, 0);
    if (flag(joint, "LimitsEnabled")) {
        const float angle = angleBetween(from, to), most = scalar(joint, "UpperAngle", 45) * kDegree;
        const Vector3 cross = math::cross(from, to);
        if (angle > most && math::magnitude(cross) > 1e-6f)
            m.limit(m.about(math::unit(cross)), angle - most, true, scalar(joint, "Restitution"));
        if (flag(joint, "TwistLimitsEnabled")) {
            const Vector3 back = turnTo(to, from);
            const float swing = math::magnitude(back);
            Vector3 up = column(at1.r, 1);
            if (swing > 1e-6f)
                up = math::apply(math::fromAxisAngle(math::scale(back, 1 / swing), swing), up);
            m.between(m.about(from), turned(from, column(at0.r, 1), up) * kDegree, scalar(joint, "TwistLowerAngle", -45) * kDegree,
                scalar(joint, "TwistUpperAngle", 45) * kDegree, true, scalar(joint, "Restitution"));
        }
    }
    if (const float friction = scalar(joint, "MaxFrictionTorque"); friction > 0)
        for (int i = 0; i < 3; ++i)
            m.hold(m.about(column(at0.r, i)), 0, friction * m.dt);
}

void universal(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1) {
    m.holdPoint(at0.position, at1.position);
    const Vector3 from = column(at0.r, 0), to = column(at1.r, 0), cross = math::cross(from, to);
    const Vector3 n = math::magnitude(cross) > 1e-6f ? math::unit(cross) : math::neg(column(at0.r, 2));
    const float angle = angleBetween(from, to);
    if (const float over = angle - scalar(joint, "MaxAngle", 45) * kDegree; over > 0 && flag(joint, "LimitsEnabled"))
        m.limit(m.about(n), over, true, scalar(joint, "Restitution"));
    else
        m.holdTurn(math::scale(n, kPi / 2 - angle), {n});
}

void plane(Maker& m, const CFrame& at0, const CFrame& at1) {
    const Vector3 n = column(at0.r, 0);
    const float off = math::dot(math::sub(at1.position, at0.position), n);
    m.hold(m.along(n, math::sub(at1.position, math::scale(n, off / 2))));
    m.put(m.along(n, at1.position), off);
}

void rope(Maker& m, const InstanceRef& joint, const CFrame& at0, const CFrame& at1, Kept& kept, bool rod, bool first, bool cold) {
    const Vector3 d = math::sub(at1.position, at0.position);
    const float distance = math::magnitude(d);
    if (!(distance > 1e-4f) || !std::isfinite(distance))
        return;
    const Vector3 n = math::scale(d, 1 / distance);
    float length = scalar(*joint, "Length", 5);
    const bool winch = !rod && flag(*joint, "WinchEnabled");
    const float fastest = std::max(scalar(*joint, "WinchSpeed", 2), 0.0f), target = scalar(*joint, "WinchTarget", 5);
    const float r = std::clamp(scalar(*joint, "WinchResponsiveness", 45), 5.0f, 200.0f), pull = r * r / 4;
    if (winch && first) {
        for (int i = 0; i < kTicks; ++i) {
            kept.winch = kept.wound ? std::clamp(kStep * (pull * (target - length) - r * kept.winch), -fastest, fastest) : -fastest;
            kept.wound = true;
            length += kept.winch * kStep;
        }
        joint->properties["Length"] = double(length);
    }
    const float over = distance - length;
    if (!rod && !(over > 0))
        return;
    Row row = m.along(n, math::sub(at1.position, math::scale(n, over / 2)));
    const float before = m.before(row);
    const Row ends = m.along(n, at0.position, at1.position);
    if (winch) {
        row.goal = std::clamp(-(1 - r * m.dt) * before + pull * m.dt * (target - distance), -fastest, fastest);
        row.low = -std::fabs(scalar(*joint, "WinchForce", 10000)) * m.dt;
        row.high = 0;
        m.hold(row);
        if (cold)
            m.coldStart(0);
        return;
    }
    if (rod) {
        m.hold(row);
        m.put(ends, std::clamp(over, -kCloses * m.dt, kCloses * m.dt));
        if (flag(*joint, "LimitsEnabled")) {
            const auto lean = [&](const Vector3& axis, const Vector3& along, const char* most, bool atFirst) {
                Vector3 n = math::cross(axis, along), other;
                if (math::magnitude(n) > 1e-6f)
                    n = math::unit(n);
                else
                    across(axis, n, other);
                Row turn = m.along(math::scale(math::cross(n, along), atFirst ? 1.0f : -1.0f), at0.position, at1.position);
                Vector3& body = atFirst ? turn.aa : turn.ab;
                body = math::sub(body, n);
                const float angle = angleBetween(axis, along), limit = scalar(*joint, most, 45) * kDegree;
                const int before = m.places.count;
                m.limit(turn, angle - limit, true, scalar(*joint, "Restitution"));
                if (m.places.count > before)
                    m.places.row[m.places.count - 1].goal = -kPlaced / m.dt *
                        std::min((std::cos(limit + kAngularSlop) - std::cos(angle)) / std::max(std::sin(angle), 1e-3f), angle - limit - kAngularSlop);
            };
            lean(column(at0.r, 0), n, "LimitAngle0", true);
            lean(column(at1.r, 0), math::neg(n), "LimitAngle1", false);
        }
        return;
    }
    const float bounce = scalar(*joint, "Restitution");
    row.goal = bounce > 0 && before > 0 ? -bounce * before : 0;
    row.high = 0;
    m.hold(row);
    if (over > kLinearSlop)
        m.put(ends, std::min((over - kLinearSlop) * kLinearShare, kCloses * m.dt));
}

// by LeakD
void spring(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1) {
    const Vector3 d = math::sub(at1.position, at0.position);
    const float length = math::magnitude(d);
    if (!(length > 1e-4f) || !std::isfinite(length))
        return;
    const Vector3 n = math::scale(d, 1 / length);
    const Row row = m.along(n, at0.position, at1.position);
    const float most = scalar(joint, "MaxForce", 1e18f);
    const float force = std::clamp(std::max(scalar(joint, "Stiffness"), 0.0f) * (length - scalar(joint, "FreeLength", 1)) +
                                       std::max(scalar(joint, "Damping"), 0.0f) * m.before(row),
        -most, most);
    pushAt(m.speeds.a, math::scale(n, force), at0.position, m.dt);
    pushAt(m.speeds.b, math::scale(n, -force), at1.position, m.dt);
    if (flag(joint, "LimitsEnabled"))
        m.between(row, length, scalar(joint, "MinLength"), scalar(joint, "MaxLength", 5), false, 0);
}

void torsionSpring(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1) {
    const Vector3 from = column(at0.r, 1), to = column(at1.r, 1), cross = math::cross(from, to);
    if (!(math::magnitude(cross) > 1e-6f))
        return;
    const Vector3 n = math::unit(cross);
    const float angle = angleBetween(from, to), most = scalar(joint, "MaxTorque", 1e18f);
    const Row row = m.about(n);
    const float torque = std::clamp(
        std::max(scalar(joint, "Stiffness"), 0.0f) * angle + std::max(scalar(joint, "Damping"), 0.0f) * m.before(row), -most, most);
    if (m.speeds.a)
        addTorque(*m.speeds.a, math::scale(n, torque), m.dt);
    if (m.speeds.b)
        addTorque(*m.speeds.b, math::scale(n, -torque), m.dt);
    if (flag(joint, "LimitsEnabled"))
        m.limit(row, angle - scalar(joint, "MaxAngle", 45) * kDegree, true, scalar(joint, "Restitution"));
}

void animation(Maker& m, const Instance& joint, const CFrame& goal, const CFrame& at1) {
    const Vector3 apart = math::sub(at1.position, goal.position), turn = turnBetween(at1.r, goal.r);
    const float stiff = kPulls * m.dt + kDamps, force = scalar(joint, "MaxForce", 1e18f) * m.dt, torque = scalar(joint, "MaxTorque", 1e18f) * m.dt;
    const auto pull = [&](Row row, float error, float most) {
        row.goal = -kPulls / stiff * error;
        row.soft = 1 / (m.dt * stiff);
        row.low = -most;
        row.high = most;
        m.hold(row);
    };
    for (const Vector3& e : {Vector3{1, 0, 0}, Vector3{0, 1, 0}, Vector3{0, 0, 1}}) {
        pull(m.along(e, goal.position, at1.position), math::dot(apart, e), force);
        pull(m.about(e), -math::dot(turn, e), torque);
    }
}

// Discord: prostone_hel - leakd.fr
void rotate(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1) {
    const Vector3 x = column(at0.r, 0), y = column(at0.r, 1), z = column(at0.r, 2);
    m.holdPoint(at0.position, at1.position);
    if (joint.isA("RotateP")) {
        m.holdTurn(turnBetween(at1.r, at0.r), {x, y, z});
        return;
    }
    m.holdTurn(turnTo(column(at1.r, 2), z), {x, y});
    if (joint.isA("RotateV"))
        m.hold(m.about(z));
}

Mat relativeTo(std::string_view what, const CFrame& at0, const CFrame& at1) {
    return what == "World" ? CFrame{}.r : what == "Attachment1" ? at1.r : at0.r;
}

void alignPosition(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1, bool two, bool cold) {
    const Vector3 from = flag(joint, "ApplyAtCenterOfMass") ? m.speeds.b->pose.position : at0.position;
    const Vector3 goal = two ? at1.position : triple(joint, "Position");
    const Vector3 error = math::sub(goal, from);
    const float distance = math::magnitude(error);
    if (flag(joint, "RigidityEnabled")) {
        m.holdPoint(goal, from);
        return;
    }
    const Vector3 n = unitOr(error, {0, 0, 0});
    const float fastest = scalar(joint, "MaxVelocity", 1e18f);
    const float speed = std::clamp(
        predict(m.before(m.along(n, goal, from)), distance, scalar(joint, "Responsiveness", 10), m.dt, 1), -fastest, fastest);
    if (item(joint, "ForceLimitMode") == "PerAxis") {
        const Mat axes = relativeTo(item(joint, "ForceRelativeTo"), at0, at1);
        const std::array<float, 3> most = limits(joint, "MaxAxesForce");
        for (int i = 0; i < 3; ++i) {
            const Row row = m.along(column(axes, i), goal, from);
            const float along = predict(m.before(row), math::dot(error, column(axes, i)), scalar(joint, "Responsiveness", 10), m.dt, 1);
            m.hold(row, std::clamp(along, -fastest, fastest), most[i] * m.dt);
        }
    } else {
        const float most = scalar(joint, "MaxForce", 10000) * m.dt;
        const Vector3 ahead = distance > 0 ? n : column(at0.r, 0);
        Vector3 first, second;
        across(ahead, first, second);
        m.hold(m.along(first, goal, from), 0, kNoLimit);
        m.hold(m.along(second, goal, from), 0, kNoLimit);
        m.speeds.joined = 2;
        m.speeds.most = most;
        m.hold(m.along(ahead, goal, from), speed, most);
    }
    if (cold)
        m.coldStart(0);
}

// by LeakD - leakd.fr
void alignOrientation(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1, bool two, bool cold) {
    Mat goal = at1.r;
    if (!two) {
        Variant target = getProperty(joint, "CFrame");
        const CFrame* frame = std::get_if<CFrame>(&target);
        goal = frame ? frame->r : CFrame{}.r;
    }
    const float most = scalar(joint, "MaxTorque", 10000) * m.dt, fastest = scalar(joint, "MaxAngularVelocity", 1e18f);
    const float r = std::clamp(scalar(joint, "Responsiveness", 10), 5.0f, 200.0f);
    const bool rigid = flag(joint, "RigidityEnabled");
    std::string_view type = item(joint, "AlignType");
    if (flag(joint, "PrimaryAxisOnly"))
        type = "PrimaryAxisParallel";
    const Vector3 axis = column(at0.r, 0);

    if (type == "PrimaryAxisLookAt") {
        const Vector3 away = math::sub(triple(joint, "LookAtPosition"), at0.position);
        const float distance = math::magnitude(away);
        if (!(distance > 1e-3f))
            return;
        const Vector3 to = math::scale(away, 1 / distance);
        Vector3 n = math::cross(axis, to), t;
        if (math::magnitude(n) > 1e-6f)
            n = math::unit(n);
        else
            across(to, n, t);
        t = math::cross(to, n);
        const auto align = [&](const Vector3& e, float error) {
            Row row = m.about(e);
            row.lb = math::scale(math::cross(e, to), 1 / distance);
            row.ab = math::add(e, math::cross(math::sub(at0.position, m.speeds.b->pose.position), row.lb));
            const float ahead = (1 - r * m.dt) * m.before(row) + r * r / 4 * m.dt * error;
            m.hold(row, std::clamp(ahead, -fastest, fastest), most);
        };
        align(n, 2 * std::tan(angleBetween(axis, to) / 2));
        align(t, 0);
    } else if (type == "PrimaryAxisPerpendicular") {
        const Vector3 to = column(goal, 0), cross = math::cross(axis, to);
        if (!(math::magnitude(cross) > 1e-6f))
            return;
        const Vector3 n = math::unit(cross);
        const float off = angleBetween(axis, to) - kPi / 2;
        if (rigid) {
            m.holdTurn(math::scale(n, off), {n});
            return;
        }
        const Row row = m.about(n);
        m.hold(row, std::clamp(predict(m.before(row), off, r, m.dt, 1), -fastest, fastest), most);
    } else {
        const bool all = type != "PrimaryAxisParallel" && type != "Parallel";
        const Vector3 to = column(goal, 0);
        const Vector3 error = all ? turnBetween(at0.r, goal) : turnTo(axis, to);
        const float angle = math::magnitude(error);
        Vector3 n = unitOr(error, all ? axis : Vector3{0, 0, 0}), first, second;
        if (!all && !(math::magnitude(n) > 0))
            across(to, n, first);
        if (all)
            across(n, first, second);
        else
            first = math::cross(to, n);
        if (rigid) {
            if (all)
                m.holdTurn(error, {n, first, second});
            else
                m.holdTurn(error, {n, first});
            return;
        }
        const Row row = m.about(n);
        m.hold(row, std::clamp(predict(m.before(row), angle, r, m.dt, -1), -fastest, fastest), most);
        m.hold(m.about(first), 0, most);
        if (all)
            m.hold(m.about(second), 0, most);
    }
    if (cold)
        m.coldStart(0, two || type == "PrimaryAxisPerpendicular" ? kColdStart : kColdTurn);
}

// leakd.fr
void linearVelocity(Maker& m, const Instance& joint, const CFrame& at0, const CFrame& at1, bool cold) {
    const Mat axes = relativeTo(item(joint, "RelativeTo"), at0, at1);
    const std::string_view mode = item(joint, "VelocityConstraintMode");
    const bool each = item(joint, "ForceLimitMode") == "PerAxis", limited = flag(joint, "ForceLimitsEnabled");
    const float whole = std::fabs(scalar(joint, "MaxForce")) * m.dt;
    if (mode == "Line") {
        const Vector3 direction = math::apply(axes, triple(joint, "LineDirection", {1, 0, 0}));
        if (!(math::magnitude(direction) > 1e-6f))
            return;
        m.hold(m.along(math::unit(direction), at1.position, at0.position), scalar(joint, "LineVelocity"), limited ? whole : kNoLimit);
    } else if (mode == "Plane") {
        Variant wanted = getProperty(joint, "PlaneVelocity"), axesMost = getProperty(joint, "MaxPlanarAxesForce");
        const Vector2* speed = std::get_if<Vector2>(&wanted);
        const Vector2* most = std::get_if<Vector2>(&axesMost);
        const Vector3 first = unitOr(math::apply(axes, triple(joint, "PrimaryTangentAxis", {1, 0, 0})), {1, 0, 0});
        Vector3 second = math::apply(axes, triple(joint, "SecondaryTangentAxis", {0, 1, 0}));
        second = math::sub(second, math::scale(first, math::dot(first, second)));
        if (!(math::magnitude(second) > 1e-6f))
            return;
        second = math::unit(second);
        const auto limit = [&](float axis) { return !limited || !each ? kNoLimit : std::fabs(axis) * m.dt; };
        m.hold(m.along(first, at1.position, at0.position), speed ? speed->x : 0, limit(most ? most->x : 0));
        m.hold(m.along(second, at1.position, at0.position), speed ? speed->y : 0, limit(most ? most->y : 0));
    } else {
        const Vector3 wanted = math::apply(axes, triple(joint, "VectorVelocity"));
        const std::array<float, 3> most = limits(joint, "MaxAxesForce");
        for (int i = 0; i < 3; ++i)
            m.hold(m.along(column(axes, i), at1.position, at0.position), math::dot(wanted, column(axes, i)),
                limited && each ? most[i] * m.dt : kNoLimit);
    }
    if (limited && !each && mode != "Line") {
        m.speeds.joined = m.speeds.count;
        m.speeds.most = whole;
    }
    if (cold)
        m.coldStart(0);
}

void soften(float& p, float& d, float dt) {
    constexpr float most = 1.6f / kStep;
    if (d > most) {
        p *= (most / d) * (most / d);
        d = most;
    }
    if (2 * d * kStep + p * kStep * dt > 3.7f) {
        p = std::min(p, 1 / (kStep * dt));
        d = 1 / kStep;
    }
}

// by Prostone
constexpr Vector3 kWorldAxes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

float part(const Vector3& v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }

Vector3 clamped(const Vector3& v, const std::array<float, 3>& most) {
    return {std::clamp(v.x, -most[0], most[0]), std::clamp(v.y, -most[1], most[1]), std::clamp(v.z, -most[2], most[2])};
}

void bodyGyro(Body& body, const Instance& mover, const CFrame& frame, float dt) {
    Variant target = getProperty(mover, "CFrame");
    const CFrame* goal = std::get_if<CFrame>(&target);
    const Mat back = math::transpose(frame.r), q = math::mul(back, goal ? goal->r : CFrame{}.r);
    float p = std::max(scalar(mover, "P", 3000), 0.0f), d = std::max(scalar(mover, "D", 500), 0.0f);
    soften(p, d, dt);
    const float drag = d * kStep;
    const auto left = [&](float spin, float taken) { return drag > taken ? spin * (1 - taken / drag) : 0.0f; };
    const Vector3 own{left(body.w0.x, body.dampened.x), left(body.w0.y, body.dampened.y), left(body.w0.z, body.dampened.z)};
    const Vector3 error{q[7], q[2], -q[1]}, spin = math::apply(back, own);
    const Vector3 change = math::scale(math::sub(math::scale(error, p), math::scale(spin, d)), kStep);
    std::array<float, 3> most = limits(mover, "MaxTorque");
    for (float& m : most)
        m *= dt;
    body.w = math::add(body.w, math::apply(frame.r, clamped(change, most)));
}

bool rocket(Body& body, const Instance& mover, const CFrame& frame, float dt, float gravity) {
    const InstanceRef target = link(mover, "Target");
    Vector3 to = triple(mover, "TargetOffset");
    if (target && target->isA("BasePart")) {
        const CFrame at = partCFrame(*target);
        to = math::add(math::apply(at.r, to), at.position);
    }
    const Vector3 away = math::sub(to, body.pose.position), n = unitOr(away, {0, 1, 0});
    const Vector3 up{0, gravity, 0};
    const auto sideways = [&](const Vector3& v) { return math::sub(v, math::scale(n, math::dot(n, v))); };
    const float most = scalar(mover, "MaxThrust", 4000) * body.invMass;
    const Vector3 steer = shorten(math::sub(sideways(up), math::scale(sideways(body.v0), 1 / dt)), most);
    const float ahead = std::sqrt(std::max(most * most - math::dot(steer, steer), 0.0f));
    const float fastest = scalar(mover, "MaxSpeed", 30), speed = math::magnitude(body.v0);
    Vector3 push = math::add(steer, math::scale(n, ahead));
    if (fastest > 0)
        push = math::sub(push, math::scale(body.v0, most * speed / (fastest * fastest)));
    body.v = math::add(body.v, math::scale(push, dt));

    const float share = std::clamp(scalar(mover, "CartoonFactor", 0.7f), 0.0f, 1.0f);
    const Vector3 aim = unitOr(math::add(math::scale(unitOr(push, n), 1 - share), math::scale(n, share)), n);
    const Mat back = math::transpose(frame.r);
    const Vector3 error = math::apply(back, math::cross(math::neg(column(frame.r, 2)), aim)), spin = math::apply(back, body.w0);
    Vector3 turn = math::scale(
        math::sub(math::scale(error, scalar(mover, "TurnP", 3000)), math::scale(spin, scalar(mover, "TurnD", 500))), 1.0f / 19);
    turn.z = 0;
    body.w = math::add(body.w, math::scale(math::apply(frame.r, clamped(turn, limits(mover, "MaxTorque"))), dt));
    return math::magnitude(away) < scalar(mover, "TargetRadius", 4);
}

// made by Prostone - leakd.fr
bool bodyMover(Maker& m, const Instance& mover, const CFrame& frame, float gravity, bool fired, bool cold) {
    Body& body = *m.speeds.b;
    const float dt = m.dt;
    const Vector3 centre = body.pose.position;
    bool there = false;
    if (mover.isA("BodyVelocity") || mover.isA("BodyPosition")) {
        const bool place = mover.isA("BodyPosition");
        const std::array<float, 3> most = limits(mover, "MaxForce");
        const Vector3 wanted = triple(mover, place ? "Position" : "Velocity"), error = math::sub(wanted, frame.position);
        float p = std::max(scalar(mover, "P", 10000), 0.0f), d = std::max(scalar(mover, "D", 1250), 0.0f);
        soften(p, d, kStep);
        for (int i = 0; i < 3; ++i) {
            float speed = part(wanted, i);
            if (place) {
                speed = part(body.v0, i);
                float left = part(error, i);
                for (int k = int(dt / kStep + 0.5f); k > 0; --k) {
                    const float next = speed + kStep * (p * left - d * speed);
                    left -= kStep * speed;
                    speed = next;
                }
            }
            m.hold(m.along(kWorldAxes[i], centre), speed, most[i] * dt);
        }
        there = place && math::magnitude(error) < 0.1f;
    } else if (mover.isA("BodyAngularVelocity")) {
        const std::array<float, 3> most = limits(mover, "MaxTorque");
        const Vector3 wanted = triple(mover, "AngularVelocity");
        for (int i = 0; i < 3; ++i)
            m.hold(m.about(kWorldAxes[i]), part(wanted, i), most[i] * dt);
    } else if (mover.isA("BodyForce")) {
        addForce(body, triple(mover, "Force", {0, 1, 0}), dt);
    } else if (mover.isA("BodyThrust")) {
        const Vector3 at = math::add(frame.position, math::apply(frame.r, triple(mover, "Location")));
        pushAt(&body, math::apply(frame.r, triple(mover, "Force", {0, 1, 0})), at, dt);
    } else if (mover.isA("BodyGyro")) {
        bodyGyro(body, mover, frame, dt);
    } else if (mover.isA("RocketPropulsion") && fired) {
        there = rocket(body, mover, frame, dt, gravity);
    }
    if (cold)
        m.coldStart(0);
    return there;
}

// LeakD Env Logger
struct Known {
    const char* cls;
    Link::Kind kind;
    int finest;
};

constexpr Known kKnown[] = {
    {"HingeConstraint", Link::Kind::Hinge, 1},
    {"BallSocketConstraint", Link::Kind::Ball, kTicks},
    {"PrismaticConstraint", Link::Kind::Prismatic, kTicks},
    {"CylindricalConstraint", Link::Kind::Cylindrical, kTicks},
    {"UniversalConstraint", Link::Kind::Universal, kTicks},
    {"PlaneConstraint", Link::Kind::Plane, kTicks},
    {"RopeConstraint", Link::Kind::Rope, kTicks},
    {"RodConstraint", Link::Kind::Rod, kTicks},
    {"SpringConstraint", Link::Kind::Spring, 2},
    {"TorsionSpringConstraint", Link::Kind::TorsionSpring, kTicks},
    {"AnimationConstraint", Link::Kind::Animation, kTicks},
    {"Rotate", Link::Kind::Rotate, kTicks},
    {"RotateP", Link::Kind::Rotate, kTicks},
    {"RotateV", Link::Kind::Rotate, kTicks},
    {"LinearVelocity", Link::Kind::Mover, kTicks},
    {"AngularVelocity", Link::Kind::Mover, kTicks},
    {"AlignPosition", Link::Kind::Mover, kTicks},
    {"AlignOrientation", Link::Kind::Mover, kTicks},
    {"VectorForce", Link::Kind::Mover, kTicks},
    {"Torque", Link::Kind::Mover, kTicks},
    {"LineForce", Link::Kind::Mover, kTicks},
};

template<class Inside>
bool acts(const Instance& joint, const Inside& inside) {
    for (const Known& known : kKnown)
        if (joint.cls->name == std::string_view(known.cls)) {
            const auto [first, second] = jointEnds(joint);
            if (known.kind == Link::Kind::Mover)
                return first && inside(first);
            return first && second && inside(first) != inside(second);
        }
    return false;
}

CFrame attachedAt(const InstanceRef& attachment, const InstanceRef& part) {
    CFrame at = cframeOf(*attachment, "CFrame");
    int depth = 0;
    for (InstanceRef up = attachment->parent.lock(); up && up != part && up->isA("Attachment") && depth < 64; up = up->parent.lock(), ++depth)
        at = math::compose(cframeOf(*up, "CFrame"), at);
    return at;
}

// by LeakD
}

void Simulation::prepareLinks(std::vector<Link>& links, float dt, float gravity, std::vector<Rows>& out) {
    if (kept.size() > 200'000)
        kept.clear();
    for (Link& l : links) {
        const Instance& joint = *l.joint;
        Kept& state = kept[l.joint->id];
        const bool cold = state.frame == 0 || state.frame + 1 < steps, first = state.frame != steps;
        state.frame = steps;
        auto frameOf = [&](const InstanceRef& part) {
            Collider* c = part ? colliderOf(part) : nullptr;
            return c ? c->frame : part ? partCFrame(*part) : CFrame{};
        };
        const CFrame place0 = frameOf(l.part0), place1 = frameOf(l.part1);
        if (l.kind == Link::Kind::BodyMover) {
            Maker m(nullptr, l.b, dt);
            const bool there = bodyMover(m, joint, place0, gravity, fired.count(l.joint->id) != 0, cold);
            if (there && !state.reached)
                arrived.push_back(l.joint);
            const Vector3 goal = joint.isA("BodyPosition") ? triple(joint, "Position") : Vector3{};
            const bool same = joint.isA("BodyPosition") && goal.x == state.goal.x && goal.y == state.goal.y && goal.z == state.goal.z;
            state.reached = there || (state.reached && same);
            state.goal = goal;
            finish(m.speeds, out);
            continue;
        }
        CFrame at0, at1;
        if (l.kind == Link::Kind::Rotate) {
            at0 = math::compose(place0, cframeOf(joint, "C0"));
            at1 = math::compose(place1, cframeOf(joint, "C1"));
        } else {
            const InstanceRef a0 = link(joint, "Attachment0"), a1 = link(joint, "Attachment1");
            if (!a0 || (!a1 && l.kind != Link::Kind::Mover))
                continue;
            at0 = math::compose(place0, attachedAt(a0, l.part0));
            if (a1 && l.part1)
                at1 = math::compose(place1, attachedAt(a1, l.part1));
        }
        if (!finite(at0.position) || !finite(at1.position))
            continue;
        if (l.kind == Link::Kind::Mover) {
            Maker m(l.a, l.b, dt);
            const bool two = l.part1 != nullptr;
            const bool one = item(joint, "Mode") == "OneAttachment";
            Body& body = *l.b;
            if (l.led) {
                m.ledTurn = l.led->w0;
                m.led = math::add(l.led->v0, math::cross(l.led->w0, math::sub(at1.position, l.led->pose.position)));
            }
            if (joint.isA("VectorForce")) {
                const Vector3 force = math::apply(relativeTo(item(joint, "RelativeTo"), at0, at1), triple(joint, "Force", {1000, 0, 0}));
                pushAt(&body, force, flag(joint, "ApplyAtCenterOfMass") ? body.pose.position : at0.position, dt);
            } else if (joint.isA("Torque")) {
                addTorque(body, math::apply(relativeTo(item(joint, "RelativeTo"), at0, at1), triple(joint, "Torque")), dt);
            } else if (joint.isA("LineForce") && two) {
                const Vector3 from = flag(joint, "ApplyAtCenterOfMass") ? body.pose.position : at0.position;
                const Vector3 to = math::sub(at1.position, from);
                const float length = math::magnitude(to);
                if (length > 1e-3f) {
                    float force = scalar(joint, "Magnitude", 1000);
                    if (flag(joint, "InverseSquareLaw"))
                        force /= length * length;
                    force = std::min(force, scalar(joint, "MaxForce", 1e18f));
                    const Vector3 push = math::scale(to, force / length);
                    pushAt(&body, push, from, dt);
                    pushAt(l.a, math::neg(push), at1.position, dt);
                }
            } else if (joint.isA("AlignPosition")) {
                alignPosition(m, joint, at0, at1, two && !one, cold);
            } else if (joint.isA("AlignOrientation")) {
                alignOrientation(m, joint, at0, at1, two && !one, cold);
            } else if (joint.isA("LinearVelocity")) {
                linearVelocity(m, joint, at0, at1, cold);
            } else if (joint.isA("AngularVelocity")) {
                const Mat axes = relativeTo(item(joint, "RelativeTo"), at0, at1);
                const Vector3 wanted = math::apply(axes, triple(joint, "AngularVelocity"));
                const float most = std::fabs(scalar(joint, "MaxTorque")) * dt;
                for (int i = 0; i < 3; ++i)
                    m.hold(m.about(column(axes, i)), math::dot(wanted, column(axes, i)), most);
                if (cold)
                    m.coldStart(0);
            }
            finish(m.speeds, out);
            finish(m.places, out);
            continue;
        }
        Maker m(l.a, l.b, dt);
        m.speeds.joint = l.joint->id;
        switch (l.kind) {
        case Link::Kind::Ball: ball(m, joint, at0, at1); break;
        case Link::Kind::Hinge: hinge(m, joint, at0, at1, state); break;
        case Link::Kind::Rotate: rotate(m, joint, at0, at1); break;
        case Link::Kind::Prismatic: slider(m, joint, at0, at1, false, cold); break;
        case Link::Kind::Cylindrical: slider(m, joint, at0, at1, true, cold); break;
        case Link::Kind::Universal: universal(m, joint, at0, at1); break;
        case Link::Kind::Plane: plane(m, at0, at1); break;
        case Link::Kind::Rope: rope(m, l.joint, at0, at1, state, false, first, cold); break;
        case Link::Kind::Rod: rope(m, l.joint, at0, at1, state, true, first, cold); break;
        case Link::Kind::Spring: spring(m, joint, at0, at1); break;
        case Link::Kind::TorsionSpring: torsionSpring(m, joint, at0, at1); break;
        case Link::Kind::Animation: animation(m, joint, math::compose(at0, cframeOf(joint, "Transform")), at1); break;
        case Link::Kind::Mover:
        case Link::Kind::BodyMover: break;
        }
        finish(m.speeds, out);
        finish(m.places, out);
    }
}

// Discord: prostone_hel - leakd.fr
bool Simulation::pushed(const Walker& w, const InstanceRef& root, const std::vector<InstanceRef>& assembly) {
    const Vector3 turning = vectorOf(*root, "AssemblyAngularVelocity");
    if (column(partCFrame(*root).r, 1).y < 0.99999f || std::fabs(turning.x) > 1e-3f || std::fabs(turning.z) > 1e-3f ||
        std::fabs(turning.y - w.spin) > 1e-3f)
        return true;
    const auto inside = [&](const InstanceRef& part) { return std::find(assembly.begin(), assembly.end(), part) != assembly.end(); };
    std::vector<Collider*> near;
    for (const InstanceRef& part : assembly) {
        for (const InstanceRef& child : part->children)
            if (child->isA("BodyMover"))
                return true;
        if (holdsJoints(env, part))
            for (const InstanceRef& joint : jointsOf(env, part))
                if (flag(*joint, "Enabled") && acts(*joint, inside))
                    return true;
        const Collider* mine = colliderOf(part);
        if (!mine || !mine->collides)
            continue;
        query({mine->low.x - 0.3f, mine->low.y - 0.3f, mine->low.z - 0.3f}, {mine->high.x + 0.3f, mine->high.y + 0.3f, mine->high.z + 0.3f}, near);
        if (std::any_of(near.begin(), near.end(), [&](const Collider* c) {
                const InstanceRef other = c->part.lock();
                return c->body && c->collides && other && !inside(other);
            }))
            return true;
    }
    return false;
}

bool Simulation::driven(const Body& body) {
    for (const Body::Member& member : body.members) {
        InstanceRef part = member.part.lock();
        if (!part)
            continue;
        for (const InstanceRef& child : part->children)
            if (child->isA("BodyMover"))
                return true;
        if (!holdsJoints(env, part))
            continue;
        for (const InstanceRef& joint : jointsOf(env, part)) {
            if (!joint->isA("Constraint") || !flag(*joint, "Enabled"))
                continue;
            for (const char* mover : {"LinearVelocity", "AngularVelocity", "AlignPosition", "AlignOrientation", "VectorForce", "Torque", "LineForce"})
                if (joint->isA(mover))
                    return true;
            for (const char* actuator : {"ActuatorType", "AngularActuatorType"}) {
                const std::string_view type = item(*joint, actuator);
                if (type == "Motor" || type == "Servo")
                    return true;
            }
            if (flag(*joint, "WinchEnabled"))
                return true;
        }
    }
    return false;
}

// by LeakD - leakd.fr
namespace {

bool stiff(const Instance& spring, float mass) {
    const float dt = 2 * kStep;
    return (scalar(spring, "Stiffness") * dt + scalar(spring, "Damping")) * dt > mass;
}

}

void Simulation::gatherLinks(Body& body, std::vector<Link>& out, std::unordered_set<const Instance*>& seen) {
    for (const Body::Member& member : body.members) {
        InstanceRef part = member.part.lock();
        if (!part)
            continue;
        for (const InstanceRef& child : part->children)
            if (child->isA("BodyMover") && seen.insert(child.get()).second)
                out.push_back({Link::Kind::BodyMover, child, part, nullptr, nullptr, &body});
        if (!holdsJoints(env, part))
            continue;
        for (const InstanceRef& joint : jointsOf(env, part)) {
            if (!flag(*joint, "Enabled"))
                continue;
            const Known* known = nullptr;
            for (const Known& k : kKnown)
                if (joint->cls->name == std::string_view(k.cls))
                    known = &k;
            if (!known || (known->kind == Link::Kind::Animation && flag(*joint, "IsKinematic")))
                continue;
            auto [first, second] = jointEnds(*joint);
            if (known->kind == Link::Kind::Mover) {
                if (!first || !colliderOf(first) || !seen.insert(joint.get()).second)
                    continue;
                Link l{known->kind, joint, first, second && second != first ? second : nullptr, nullptr, bodyOf(first), known->finest};
                const bool speed = joint->isA("LinearVelocity") || joint->isA("AngularVelocity");
                Body* other = l.part1 ? bodyOf(l.part1) : nullptr;
                if (speed ? item(*joint, "RelativeTo") != "Attachment1" : item(*joint, "Mode") == "OneAttachment")
                    other = nullptr;
                if (flag(*joint, "ReactionForceEnabled") || flag(*joint, "ReactionTorqueEnabled"))
                    l.a = other;
                else if (other != l.b)
                    l.led = other;
                if (l.b && l.a != l.b)
                    out.push_back(std::move(l));
                continue;
            }
            if (!seen.insert(joint.get()).second)
                continue;
            if (!first || !second || first == second || !colliderOf(first) || !colliderOf(second))
                continue;
            Link l{known->kind, joint, first, second, bodyOf(first), bodyOf(second), known->finest};
            if (!(l.a || l.b) || l.a == l.b)
                continue;
            if (l.kind == Link::Kind::Spring) {
                const float mass = 1 / ((l.a ? l.a->invMass : 0) + (l.b ? l.b->invMass : 0));
                if (stiff(*joint, mass))
                    l.finest = 1;
            }
            out.push_back(std::move(l));
        }
    }
}

// leakd.fr
namespace {

int fireRocket(lua_State* L) {
    simulationOf(envOf(L)).fired.insert(self(L)->id);
    if (InstanceRef part = self(L)->parent.lock(); part && part->isA("BasePart"))
        physicsChanged(L, part);
    return 0;
}

int abortRocket(lua_State* L) {
    simulationOf(envOf(L)).fired.erase(self(L)->id);
    return 0;
}

int lastForce(lua_State* L) {
    self(L);
    dt::push(L, Vector3{0, 0, 0});
    return 1;
}

}

void openMovers() {
    registerMethod("RocketPropulsion", "Fire", fireRocket);
    registerMethod("RocketPropulsion", "Abort", abortRocket);
    for (const char* name : {"GetLastForce", "lastForce"}) {
        registerMethod("BodyVelocity", name, lastForce);
        registerMethod("BodyPosition", name, lastForce);
    }
}

}
