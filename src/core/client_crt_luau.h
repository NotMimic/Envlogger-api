// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "client_crt.h"

#include <cmath>

#define asin(x) rbx::crt::asin(x)
#define acos(x) rbx::crt::acos(x)
#define atan(x) rbx::crt::atan(x)
#define sinh(x) rbx::crt::sinh(x)
#define cosh(x) rbx::crt::cosh(x)
#define tanh(x) rbx::crt::tanh(x)
#define atan2(y, x) rbx::crt::Pair{(y), (x)}.angle()
#define pow(x, y) rbx::crt::Pair{(x), (y)}.power()
