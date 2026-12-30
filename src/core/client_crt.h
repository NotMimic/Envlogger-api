// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

namespace rbx::crt {

struct Library {
    double (*asin)(double), (*acos)(double), (*atan)(double);
    double (*sinh)(double), (*cosh)(double), (*tanh)(double);
    double (*atan2)(double, double), (*pow)(double, double);
    float (*asinf)(float), (*acosf)(float);
};
const Library& library();

inline double asin(double x) { return library().asin(x); }
inline double acos(double x) { return library().acos(x); }
inline double atan(double x) { return library().atan(x); }
inline double sinh(double x) { return library().sinh(x); }
inline double cosh(double x) { return library().cosh(x); }
inline double tanh(double x) { return library().tanh(x); }
inline float asin(float x) { return library().asinf(x); }
inline float acos(float x) { return library().acosf(x); }

struct Pair {
    double first, second;
    double power() const { return library().pow(first, second); }
    double angle() const { return library().atan2(first, second); }
};

}
