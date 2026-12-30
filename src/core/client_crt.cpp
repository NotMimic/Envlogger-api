// LeakD Env Logger - by Prostone - leakd.fr
#include "core/client_crt.h"

#include <cmath>
#include <limits>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace rbx::crt {
namespace {

#ifdef _WIN32
template <class Function>
void take(HMODULE dll, const char* name, Function*& out) {
    if (FARPROC found = GetProcAddress(dll, name))
        out = reinterpret_cast<Function*>(found);
}
#endif

Library load() {
    Library l{::asin, ::acos, ::atan, ::sinh, ::cosh, ::tanh, ::atan2, ::pow, ::asinf, ::acosf};
#ifdef _WIN32
    if (HMODULE dll = LoadLibraryExW(L"ucrtbase_clr0400.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        take(dll, "asin", l.asin);
        take(dll, "acos", l.acos);
        take(dll, "atan", l.atan);
        take(dll, "sinh", l.sinh);
        take(dll, "cosh", l.cosh);
        take(dll, "tanh", l.tanh);
        take(dll, "atan2", l.atan2);
        take(dll, "pow", l.pow);
        take(dll, "asinf", l.asinf);
        take(dll, "acosf", l.acosf);
    }
#endif
    return l;
}

double (*rawPow)(double, double) = ::pow;
double flushedPow(double x, double y) {
    const double result = rawPow(x, y);
    return std::fabs(result) < std::numeric_limits<double>::min() ? std::copysign(0.0, result) : result;
}

// by LeakD
}

const Library& library() {
    static const Library loaded = [] {
        Library l = load();
        rawPow = l.pow;
        l.pow = flushedPow;
        return l;
    }();
    return loaded;
}

}
