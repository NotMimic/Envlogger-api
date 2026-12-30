// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/cframe_math.h"

#include "core/client_crt.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rbx::dt::math {

static constexpr float kHalfPi = 1.57079637f;

Mat mul(const Mat& a, const Mat& b) {
    Mat o;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            o[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    return o;
}

Mat transpose(const Mat& m) { return {m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]}; }

Vector3 apply(const Mat& m, const Vector3& v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z};
}

CFrame compose(const CFrame& a, const CFrame& b) {
    return {add(math::apply(a.r, b.position), a.position), mul(a.r, b.r)};
}

CFrame inverse(const CFrame& a) {
    Mat t = transpose(a.r);
    auto opposite = [](float x) { return std::isnan(x) ? x : -x; };
    return {math::apply(t, {opposite(a.position.x), opposite(a.position.y), opposite(a.position.z)}), t};
}

Vector3 pointToObjectSpace(const CFrame& a, const Vector3& p) { return math::apply(transpose(a.r), sub(p, a.position)); }

Mat fromEuler(float rx, float ry, float rz, int order) {
    float cx = std::cos(rx), sx = std::sin(rx);
    float cy = std::cos(ry), sy = std::sin(ry);
    float cz = std::cos(rz), sz = std::sin(rz);
    switch (order) {
    case 1:
        return {cz * cy, -sz, cz * sy, (cx * sz) * cy + sx * sy, cx * cz, (cx * sz) * sy - sx * cy,
            (sx * sz) * cy - cx * sy, sx * cz, (sx * sz) * sy + cx * cy};
    case 2:
        return {cy * cz, (-cy * sz) * cx + sy * sx, (cy * sz) * sx + sy * cx, sz, cz * cx, -cz * sx, -sy * cz,
            (sy * sz) * cx + cy * sx, (-sy * sz) * sx + cy * cx};
    case 3:
        return {cy * cz + (sy * sx) * sz, (sy * sx) * cz - cy * sz, sy * cx, cx * sz, cx * cz, -sx,
            (cy * sx) * sz - sy * cz, (cy * sx) * cz + sy * sz, cy * cx};
    case 4:
        return {cz * cy - (sz * sx) * sy, -sz * cx, cz * sy + (sz * sx) * cy, sz * cy + (cz * sx) * sy, cz * cx,
            sz * sy - (cz * sx) * cy, -cx * sy, sx, cx * cy};
    case 5:
        return {cz * cy, (cz * sy) * sx - sz * cx, (cz * sy) * cx + sz * sx, sz * cy, (sz * sy) * sx + cz * cx,
            (sz * sy) * cx - cz * sx, -sy, cy * sx, cy * cx};
    default:
        return {cy * cz, -(cy * sz), sy, cz * (sx * sy) + cx * sz, cx * cz - (sx * sy) * sz, -(cy * sx),
            sx * sz - (cx * sy) * cz, (cx * sy) * sz + sx * cz, cx * cy};
    }
}

// Discord: prostone_hel - leakd.fr
void toEuler(const Mat& m, int order, float out[3]) {
    float& rx = out[0];
    float& ry = out[1];
    float& rz = out[2];
    const float r00 = m[0], r01 = m[1], r02 = m[2], r10 = m[3], r11 = m[4], r12 = m[5], r20 = m[6], r21 = m[7], r22 = m[8];
    auto middle = [](float& angle, float sine) {
        const bool quarter = std::fabs(sine) > 0.9999995f;
        angle = quarter ? std::copysign(kHalfPi, sine) : crt::asin(sine);
        return !quarter;
    };
    auto left = [](float sine, float y, float x) { return sine > 0 ? std::atan2(y, x) : -std::atan2(y, x); };
    switch (order) {
    case 1:
        if (middle(rz, -r01)) {
            rx = std::atan2(r21, r11);
            ry = std::atan2(r02, r00);
        } else {
            rx = left(-r01, r20, r22);
            ry = 0;
        }
        break;
    case 2:
        if (middle(rz, r10)) {
            rx = std::atan2(-r12, r11);
            ry = std::atan2(-r20, r00);
        } else {
            ry = left(r10, r21, r22);
            rx = 0;
        }
        break;
    case 3:
        if (middle(rx, -r12)) {
            ry = std::atan2(r02, r22);
            rz = std::atan2(r10, r11);
        } else {
            ry = left(-r12, r01, r00);
            rz = 0;
        }
        break;
    case 4:
        if (middle(rx, r21)) {
            ry = std::atan2(-r20, r22);
            rz = std::atan2(-r01, r11);
        } else {
            rz = left(r21, r02, r00);
            ry = 0;
        }
        break;
    case 5:
        if (middle(ry, -r20)) {
            rx = std::atan2(r21, r22);
            rz = std::atan2(r10, r00);
        } else {
            rz = r20 < 0 ? -std::atan2(r01, r02) : std::atan2(-r01, -r02);
            rx = 0;
        }
        break;
    default:
        if (middle(ry, r02)) {
            rx = std::atan2(-r12, r22);
            rz = std::atan2(-r01, r00);
        } else {
            rx = left(r02, r10, r11);
            rz = 0;
        }
        break;
    }
}

// by LeakD - leakd.fr
Mat fromAxisAngle(const Vector3& rawAxis, float angle) {
    Vector3 a = unit(rawAxis);
    float c = std::cos(angle), s = std::sin(angle), oc = 1.0f - c;
    float x2 = a.x * a.x, y2 = a.y * a.y, z2 = a.z * a.z;
    float xym = a.x * a.y * oc, xzm = a.x * a.z * oc, yzm = a.y * a.z * oc;
    float xs = a.x * s, ys = a.y * s, zs = a.z * s;
    return {x2 * oc + c, xym - zs, xzm + ys, xym + zs, y2 * oc + c, yzm - xs, xzm - ys, yzm + xs, z2 * oc + c};
}

void toAxisAngle(const Mat& m, Vector3& axis, float& angle) {
    float c = 0.5f * (m[0] + m[4] + m[8] - 1.0f);
    angle = c >= 1 ? 0.0f : c <= -1 ? 2 * kHalfPi : crt::acos(c);
    if (!(angle > 0)) {
        axis = {1, 0, 0};
        return;
    }
    if (angle < 2 * kHalfPi) {
        axis = unit(Vector3{m[7] - m[5], m[2] - m[6], m[3] - m[1]});
        return;
    }
    const int i = m[0] >= m[4] ? (m[0] >= m[8] ? 0 : 2) : (m[4] >= m[8] ? 1 : 2);
    const int j = i == 0 ? 1 : 0, k = i == 2 ? 1 : 2;
    float v[3];
    v[i] = 0.5f * std::sqrt(m[i * 4] - m[j * 4] - m[k * 4] + 1.0f);
    const float half = 0.5f / v[i];
    v[j] = half * m[std::min(i, j) * 3 + std::max(i, j)];
    v[k] = half * m[std::min(i, k) * 3 + std::max(i, k)];
    axis = {v[0], v[1], v[2]};
}

Mat quatMatrix(const Quat& q) {
    float x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z;
    float xx = q.x * x2, xy = q.x * y2, xz = q.x * z2, yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
    float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
    return {1.0f - (yy + zz), xy - wz, xz + wy, xy + wz, 1.0f - (xx + zz), yz - wx, xz - wy, yz + wx, 1.0f - (xx + yy)};
}

Quat normalized(const Quat& q) {
    float s = 1.0f / std::sqrt((q.x * q.x + q.y * q.y) + (q.z * q.z + q.w * q.w));
    return {q.x * s, q.y * s, q.z * s, q.w * s};
}

Quat product(const Quat& a, const Quat& b) {
    const Vector3 u{a.x, a.y, a.z}, v{b.x, b.y, b.z}, c = cross(u, v);
    return {(a.w * v.x + b.w * u.x) + c.x, (a.w * v.y + b.w * u.y) + c.y, (a.w * v.z + b.w * u.z) + c.z, a.w * b.w - dot(u, v)};
}

// leakd.fr
Mat fromQuaternion(float x, float y, float z, float w) { return quatMatrix(normalized({x, y, z, w})); }

Quat toQuat(const Mat& m) {
    float m00 = m[0], m11 = m[4], m22 = m[8];
    float trace = m00 + m11 + m22;
    if (trace > 0) {
        float s = std::sqrt(trace + 1.0f) * 2.0f;
        float f = 1.0f / s;
        return {(m[7] - m[5]) * f, (m[2] - m[6]) * f, (m[3] - m[1]) * f, 0.25f * s};
    }
    if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        float f = 1.0f / s;
        return {0.25f * s, (m[1] + m[3]) * f, (m[2] + m[6]) * f, (m[7] - m[5]) * f};
    }
    if (m11 > m22) {
        float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        float f = 1.0f / s;
        return {(m[1] + m[3]) * f, 0.25f * s, (m[5] + m[7]) * f, (m[2] - m[6]) * f};
    }
    float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
    float f = 1.0f / s;
    return {(m[2] + m[6]) * f, (m[5] + m[7]) * f, 0.25f * s, (m[3] - m[1]) * f};
}

CFrame lerp(const CFrame& a, const CFrame& b, float t) {
    if (t == 0)
        return a;
    if (t == 1)
        return b;
    Quat p = toQuat(a.r), q = toQuat(b.r);
    float c = (p.x * q.x + p.y * q.y) + (p.z * q.z + p.w * q.w);
    if (std::isnan(c)) {
        static constexpr int kFirst[9] = {2, 0, 1, 2, 2, 1, 0, 1, 1};
        const float parts[3] = {p.x, p.y, p.z};
        Mat m;
        for (int i = 0; i < 9; ++i)
            m[i] = std::isnan(parts[kFirst[i]]) && !std::isnan(p.w) ? parts[kFirst[i]] : std::fabs(c);
        return {math::lerp(a.position, b.position, t), m};
    }
    if (c < 0) {
        q = {-q.x, -q.y, -q.z, -q.w};
        c = -c;
    }
    const float s0 = 1.0f - t;
    auto mix = [&](float x, float y) { return Quat{p.x * x + q.x * y, p.y * x + q.y * y, p.z * x + q.z * y, p.w * x + q.w * y}; };
    Quat r;
    if (c <= 0.99981f) {
        const float theta = crt::acos(c);
        const float inv = 1.0f / std::sqrt(1.0f - c * c);
        r = mix(std::sin(s0 * theta) * inv, std::sin(t * theta) * inv);
    } else {
        r = normalized(mix(s0, t));
    }
    return {math::lerp(a.position, b.position, t), quatMatrix(normalized(r))};
}

// by Prostone
Mat rotationBetween(const Vector3& from, const Vector3& to) {
    if (dot(from, from) == 0 || dot(to, to) == 0) {
        const float n = -std::numeric_limits<float>::quiet_NaN();
        return {n, n, n, n, n, n, n, n, n};
    }
    const float lengths = std::sqrt(dot(from, from) * dot(to, to));
    const float w = lengths + dot(from, to);
    const Vector3 c = cross(from, to);
    Quat q{c.x, c.y, c.z, w};
    if (!(w >= 1e-5f * lengths))
        q = std::fabs(from.x) <= std::fabs(from.y) ? Quat{0, -from.z, from.y, 0} : Quat{-from.z, 0, from.x, 0};
    return quatMatrix(normalized(normalized(q)));
}

static const float kNaN = std::numeric_limits<float>::quiet_NaN();

static bool vanishes(const Vector3& v) { return std::fabs(v.x) < 5e-7f && std::fabs(v.y) < 5e-7f && std::fabs(v.z) < 5e-7f; }

Mat lookRotation(const Vector3& look, const Vector3& rawUp) {
    const Vector3 z = neg(look);
    if (std::isnan(look.x))
        return fromColumns({-kNaN, -kNaN, -kNaN}, {-kNaN, -kNaN, -kNaN}, z);
    Vector3 x = cross(look, unit(rawUp));
    if (vanishes(x)) {
        x = cross(look, {1, 0, 0});
        if (vanishes(x))
            x = cross(look, {0, 1, 0});
    }
    x = unit(x);
    return fromColumns(x, cross(z, x), z);
}

Mat lookAtLegacy(const Vector3& from, const Vector3& target) {
    Vector3 look = unit(sub(target, from));
    if (std::isnan(look.x))
        return {-kNaN, kNaN, kNaN, -kNaN, kNaN, kNaN, -kNaN, kNaN, kNaN};
    Vector3 up{0, 1, 0};
    if (std::fabs(dot(look, up)) > 0.99f) {
        up = {1, 0, 0};
        if (std::fabs(dot(look, up)) > 0.99f)
            up = {0, 1, 0};
    }
    up = unit(sub(up, scale(look, dot(look, up))));
    Vector3 z = neg(look);
    Vector3 x = unit(neg(cross(z, up)));
    return fromColumns(x, cross(z, x), z);
}

// made by Prostone - leakd.fr
Mat orthonormalize(const Mat& m) {
    Vector3 x = unit(column(m, 0));
    Vector3 y = column(m, 1);
    y = unit(sub(y, scale(x, dot(x, y))));
    Vector3 z = column(m, 2);
    float d0 = dot(x, z), d1 = dot(y, z);
    z = unit(sub(z, add(scale(x, d0), scale(y, d1))));
    return fromColumns(x, y, z);
}

double angleBetween(const Mat& a, const Mat& b) {
    double trace = 0;
    for (int i = 0; i < 3; ++i)
        trace += double(a[i]) * b[i] + double(a[i + 3]) * b[i + 3] + double(a[i + 6]) * b[i + 6];
    double c = (trace - 1.0) * 0.5;
    return c <= -1 ? 3.14159265358979323846 : c >= 1 ? 0.0 : std::atan2(std::sqrt(1.0 - c * c), c);
}

}
