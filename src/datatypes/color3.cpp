// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>

namespace rbx::dt {
namespace {

Color3& self(lua_State* L) { return checkUD<Color3>(L, 1, kTagColor3, "Color3"); }
int ret(lua_State* L, Color3 c) {
    pushUD(L, kTagColor3, c);
    return 1;
}

int getR(lua_State* L) { return lua_pushnumber(L, self(L).r), 1; }
int getG(lua_State* L) { return lua_pushnumber(L, self(L).g), 1; }
int getB(lua_State* L) { return lua_pushnumber(L, self(L).b), 1; }

void toHsv(const Color3& color, float& h, float& s, float& v) {
    const float r = color.r, g = color.g, b = color.b;
    const float low = std::min(std::min(r, g), b);
    v = std::max(std::max(r, g), b);
    const float delta = v - low;
    h = 0;
    s = v != 0 ? delta / v : 0.0f;
    if (std::fabs(s) < 1e-5f)
        return;
    const float f = r == low ? g - b : g == low ? b - r : r - g;
    const float sector = r == low ? 3.0f : g == low ? 5.0f : 1.0f;
    h = (sector - f / delta) / 6.0f;
}

int pushHsv(lua_State* L, const Color3& c) {
    float h, s, v;
    toHsv(c, h, s, v);
    lua_pushnumber(L, h);
    lua_pushnumber(L, s);
    lua_pushnumber(L, v);
    return 3;
}
int toHsvMethod(lua_State* L) {
    Color3 c = self(L);
    return pushHsv(L, {std::clamp(c.r, 0.0f, 1.0f), std::clamp(c.g, 0.0f, 1.0f), std::clamp(c.b, 0.0f, 1.0f)});
}

// by Prostone
int toHex(lua_State* L) {
    Color3 c = self(L);
    int bytes[3];
    const float channels[3] = {c.r, c.g, c.b};
    for (int i = 0; i < 3; ++i) {
        if (std::isnan(channels[i]))
            rawError(L, "Unable to convert color to valid hex code");
        float scaled = std::clamp(channels[i] * 255.0f, 0.0f, 255.0f);
        bytes[i] = int(std::round(scaled));
    }
    static const char* digits = "0123456789abcdef";
    char out[6];
    for (int i = 0; i < 3; ++i) {
        out[i * 2] = digits[bytes[i] >> 4];
        out[i * 2 + 1] = digits[bytes[i] & 15];
    }
    lua_pushlstring(L, out, 6);
    return 1;
}

float linearChannel(float c) {
    c = c > 1 ? 1.0f : c > 0 ? c : 0.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
float luminanceOf(const Color3& c) {
    return 0.2126f * linearChannel(c.r) + 0.7152f * linearChannel(c.g) + 0.0722f * linearChannel(c.b);
}
float contrastOf(const Color3& a, const Color3& b) {
    float la = luminanceOf(a), lb = luminanceOf(b);
    return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
}
int getLuminance(lua_State* L) { return lua_pushnumber(L, luminanceOf(self(L))), 1; }
int getContrastRatio(lua_State* L) {
    Color3 a = self(L);
    Color3 b = checkUD<Color3>(L, 2, kTagColor3, "Color3");
    lua_pushnumber(L, contrastOf(a, b));
    return 1;
}
int getContrastingColor(lua_State* L) {
    Color3 a = self(L);
    int top = lua_gettop(L);
    if (top < 2)
        return ret(L, contrastOf(a, {0, 0, 0}) >= contrastOf(a, {1, 1, 1}) ? Color3{0, 0, 0} : Color3{1, 1, 1});
    Color3 best = checkUD<Color3>(L, 2, kTagColor3, "Color3");
    float bestRatio = contrastOf(a, best);
    for (int i = 3; i <= top; ++i) {
        Color3 candidate = checkUD<Color3>(L, i, kTagColor3, "Color3");
        float ratio = contrastOf(a, candidate);
        if (ratio > bestRatio) {
            best = candidate;
            bestRatio = ratio;
        }
    }
    return ret(L, best);
}

// made by Prostone - leakd.fr
int lerp(lua_State* L) {
    Color3 a = reflectUD<Color3>(L, 1, kTagColor3, "Color3");
    float t = float(reflectNumber(L, 3));
    Color3 b = reflectUD<Color3>(L, 2, kTagColor3, "Color3");
    return ret(L, {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t});
}

int create(lua_State* L) {
    return ret(L, {float(numberOrZero(L, 1)), float(numberOrZero(L, 2)), float(numberOrZero(L, 3))});
}

int fromRGB(lua_State* L) {
    auto channel = [L](int i) { return float(numberOrZero(L, i)) / 255.0f; };
    return ret(L, {channel(1), channel(2), channel(3)});
}

int fromHSV(lua_State* L) {
    if (lua_gettop(L) < 3)
        rawError(L, "Color3.fromHSV requires three arguments");
    float h = float(numberOrZero(L, 1)), s = float(numberOrZero(L, 2)), v = float(numberOrZero(L, 3));
    float scaled = h * 6.0f;
    float sector = std::floor(scaled);
    if (!(sector >= 0 && std::isfinite(sector)))
        return ret(L, {});
    int i = sector > 5 ? 5 : int(sector);
    float f = scaled - float(i);
    float p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
    switch (i) {
    case 0: return ret(L, {v, t, p});
    case 1: return ret(L, {q, v, p});
    case 2: return ret(L, {p, v, t});
    case 3: return ret(L, {p, q, v});
    case 4: return ret(L, {t, p, v});
    default: return ret(L, {v, p, q});
    }
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

// LeakD Env Logger
int fromHex(lua_State* L) {
    if (lua_gettop(L) < 1)
        rawError(L, "Color3.fromHex requires one argument");
    size_t len = 0;
    const char* s = lua_isstring(L, 1) ? lua_tolstring(L, 1, &len) : "";
    std::string_view hex(s, len);
    if (!hex.empty() && hex.front() == '#')
        hex.remove_prefix(1);
    int value[3] = {0, 0, 0};
    bool ok = hex.size() == 3 || hex.size() == 6;
    for (size_t i = 0; ok && i < 3; ++i) {
        int hi = hexDigit(hex[hex.size() == 6 ? i * 2 : i]);
        int lo = hex.size() == 6 ? hexDigit(hex[i * 2 + 1]) : hi;
        ok = hi >= 0 && lo >= 0;
        value[i] = hi * 16 + lo;
    }
    if (!ok)
        rawError(L, "Unable to convert characters to hex value");
    return ret(L, {float(value[0]) / 255.0f, float(value[1]) / 255.0f, float(value[2]) / 255.0f});
}

int toHsvFunction(lua_State* L) {
    if (lua_gettop(L) < 1)
        rawError(L, "Color3.toHSV requires a Color3 argument");
    return pushHsv(L, self(L));
}

int eq(lua_State* L) {
    const Color3* a = testUD<Color3>(L, 1, kTagColor3);
    const Color3* b = testUD<Color3>(L, 2, kTagColor3);
    lua_pushboolean(L, a && b && a->r == b->r && a->g == b->g && a->b == b->b);
    return 1;
}

int toStringMeta(lua_State* L) {
    std::string s = toString(Variant(self(L)));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

const Member kProps[] = {{"R", getR}, {"G", getG}, {"B", getB}, {"r", getR}, {"g", getG}, {"b", getB}};
const Member kMethods[] = {{"Lerp", lerp}, {"lerp", lerp}, {"ToHSV", toHsvMethod}, {"ToHex", toHex},
    {"GetLuminance", getLuminance}, {"GetContrastRatio", getContrastRatio}, {"GetContrastingColor", getContrastingColor}};

}

// by LeakD
void openColor3(lua_State* L, int env) {
    static const TypeDef def{.tag = kTagColor3, .name = "Color3", .props = kProps, .methods = kMethods, .eq = eq,
        .tostring = toStringMeta};
    registerType(L, def);

    static const Member functions[] = {{"new", create}, {"fromRGB", fromRGB}, {"fromHSV", fromHSV},
        {"fromHex", fromHex}, {"toHSV", toHsvFunction}};
    beginLib(L, functions);
    endLib(L, env, "Color3");
}

}
