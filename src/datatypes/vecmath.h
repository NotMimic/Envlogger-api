// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"

#include <cmath>

namespace rbx::dt::math {

inline Vector3 add(const Vector3& a, const Vector3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vector3 sub(const Vector3& a, const Vector3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vector3 neg(const Vector3& a) { return {-a.x, -a.y, -a.z}; }
inline Vector3 scale(const Vector3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vector3 cross(const Vector3& a, const Vector3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float magnitude(const Vector3& a) { return std::sqrt(dot(a, a)); }
inline Vector3 unit(const Vector3& a) { return scale(a, 1.0f / magnitude(a)); }
inline double angle(float sine, float cosine) { return std::fmin(double(std::atan2(sine, cosine)), 3.14159265358979323846); }
inline Vector3 lerp(const Vector3& a, const Vector3& b, float t) { return add(a, scale(sub(b, a), t)); }
inline bool fuzzyEq(float a, float b, float eps) {
    return a == b || std::fabs(a - b) <= std::fabs(eps) * (std::fabs(a) + 1.0f);
}

}
