// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
namespace {

Vector3 turned(const float* v) {
    constexpr float k = 2.0f / 3.0f;
    const float r = v[0] * k + v[1] * k + v[2] * k;
    return {r - v[0], r - v[1], r - v[2]};
}

float cornerPhase(float x, float y, float z) {
    auto modulo = [](float v, float n) { return v - std::floor(v / n) * n; };
    auto permute = [](float t) { return t * (t * 34.0f + 133.0f); };
    float h = permute(modulo(x, 289.0f));
    h = permute(modulo(h + y, 289.0f));
    return modulo(permute(modulo(h + z, 289.0f)), 48.0f);
}

float whole(float v) {
    const float t = float(dt::toInt32(v));
    return t > v ? t - 1 : t;
}

struct Sums {
    float waves, weights;
};

Sums lattice(const Vector3& at, const Vector3& direction) {
    const float base[3] = {whole(at.x), whole(at.y), whole(at.z)};
    const float in[3] = {at.x - base[0], at.y - base[1], at.z - base[2]};
    float wave[4], weight[4];
    for (int pair = 0; pair < 4; ++pair) {
        float distance = 0, opposite = 0;
        for (int i = 0; i < 3; ++i) {
            const float one = pair == i + 1 ? 1.0f : 0.0f;
            distance += (in[i] - one) * (in[i] - one);
            opposite += (in[i] - (1 - one)) * (in[i] - (1 - one));
        }
        float corner[3];
        for (int i = 0; i < 3; ++i)
            corner[i] = base[i] + ((pair == i + 1) == (distance <= opposite) ? 1.0f : 0.0f);
        const Vector3 r{at.x - corner[0], at.y - corner[1], at.z - corner[2]};
        const float a = std::max(0.75f - (r.x * r.x + r.y * r.y + r.z * r.z), 0.0f);
        const float phase = cornerPhase(corner[0], corner[1], corner[2]) * float(3.14159265358979323846 / 12);
        weight[pair] = a * a * a;
        wave[pair] = weight[pair] *
            std::sin(direction.x * r.x + direction.y * r.y + direction.z * r.z + phase);
    }
    return {(wave[0] + wave[1]) + (wave[2] + wave[3]), (weight[0] + weight[1]) + (weight[2] + weight[3])};
}

// by LeakD - leakd.fr
float simplexGabor(float seed, const float* position, const float* towards) {
    const Vector3 at = turned(position), direction = turned(towards);
    const Vector3 shifted{at.x + seed, at.y + seed, at.z + seed};
    const Sums a = lattice(at, direction), b = lattice(shifted, direction);
    return (a.waves + b.waves) / (a.weights + b.weights);
}

const float* vectorArgument(lua_State* L, int argument) {
    if (lua_isnoneornil(L, argument + 1))
        dt::missingError(L, argument);
    return dt::reflectVector3(L, argument + 1);
}

int sampleDirectional(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        dt::missingError(L, 2);
    const float* position = vectorArgument(L, 1);
    const float* direction = vectorArgument(L, 2);
    const Variant seed = readProperty(self(L), "Seed");
    const double* number = std::get_if<double>(&seed);
    lua_pushnumber(L, simplexGabor(number ? float(*number) : 0.0f, position, direction));
    return 1;
}

int sampleUniform(lua_State* L) {
    vectorArgument(L, 1);
    dt::rawError(L, "Unsupported Noise Type for Isotropic Noise Sampling: 0");
}

}

void openNoise() {
    registerMethod("Noise", "SampleDirectional", sampleDirectional, nullptr, false);
    registerMethod("Noise", "SampleUniform", sampleUniform, nullptr, false);
}

}
