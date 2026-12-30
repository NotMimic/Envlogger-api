// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "datatypes/vecmath.h"

#include <array>

namespace rbx::dt::math {

using Mat = std::array<float, 9>;

Mat mul(const Mat& a, const Mat& b);
Mat transpose(const Mat& m);
Vector3 apply(const Mat& m, const Vector3& v);
inline Vector3 column(const Mat& m, int k) { return {m[k], m[3 + k], m[6 + k]}; }
inline Mat fromColumns(const Vector3& x, const Vector3& y, const Vector3& z) {
    return {x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z};
}

inline Vector3 direction(const Vector3& v) { return dot(v, v) > 1e-12f ? unit(v) : v; }

CFrame compose(const CFrame& a, const CFrame& b);
CFrame inverse(const CFrame& a);
Vector3 pointToObjectSpace(const CFrame& a, const Vector3& p);

Mat fromEuler(float rx, float ry, float rz, int order);
void toEuler(const Mat& m, int order, float out[3]);
Mat fromAxisAngle(const Vector3& axis, float angle);
void toAxisAngle(const Mat& m, Vector3& axis, float& angle);
Mat fromQuaternion(float x, float y, float z, float w);
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
Quat toQuat(const Mat& m);
Quat normalized(const Quat& q);
Quat product(const Quat& a, const Quat& b);
Mat quatMatrix(const Quat& q);
Mat rotationBetween(const Vector3& from, const Vector3& to);
Mat lookRotation(const Vector3& look, const Vector3& up);
Mat lookAtLegacy(const Vector3& from, const Vector3& target);
CFrame lerp(const CFrame& a, const CFrame& b, float t);
Mat orthonormalize(const Mat& m);
double angleBetween(const Mat& a, const Mat& b);

}
