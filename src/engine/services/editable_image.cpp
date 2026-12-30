// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rbx::services {
namespace {

namespace math = dt::math;

using Pixel = std::array<int, 4>;

enum Combine {
    kBlendSourceOver = 1, kOverwrite, kAdd, kMultiply, kAlphaBlend, kNormalMapBlend, kSubtract, kDarken, kLighten,
    kScreen, kOverlay, kSoftLight, kHardLight, kDifference
};
enum AlphaType { kDefaultAlpha = 1, kLockCanvasAlpha, kLockCanvasColor };

struct Brush {
    int combine = kOverwrite;
    int alphaType = kDefaultAlpha;
};

int softLight(int d, int s) {
    float dst = d / 255.0f, src = s / 255.0f, out;
    if (src <= 0.5f) {
        out = dst - (1 - 2 * src) * dst * (1 - dst);
    } else {
        float g = dst <= 0.25f ? ((16 * dst - 12) * dst + 4) * dst : std::sqrt(dst);
        out = dst + (2 * src - 1) * (g - dst);
    }
    return std::clamp(int(out * 255.0f), 0, 255);
}

int screen(int d, int s, int factor) { return 255 - factor * (255 - d) * (255 - s) / 255; }

int mode(int combine, int d, int s) {
    switch (combine) {
    case kDarken: return std::min(d, s);
    case kLighten: return std::max(d, s);
    case kScreen: return screen(d, s, 1);
    case kOverlay: return d < 128 ? 2 * d * s / 255 : screen(d, s, 2);
    case kSoftLight: return softLight(d, s);
    case kHardLight: return s < 128 ? 2 * d * s / 255 : screen(d, s, 2);
    default: return std::abs(d - s);
    }
}

// Discord: prostone_hel - leakd.fr
Pixel alphaBlend(const Pixel& d, const Pixel& s) {
    Pixel out;
    for (int c = 0; c < 4; ++c)
        out[c] = (s[c] * s[3] + d[c] * (255 - s[3])) / 255;
    return out;
}

Pixel straightened(Pixel p) {
    Vector3 n{p[0] / 255.0f * 2 - 1, p[1] / 255.0f * 2 - 1, p[2] / 255.0f * 2 - 1};
    if (float length = math::magnitude(n); length > 0) {
        n = math::scale(n, 1 / length);
        const float v[3] = {n.x, n.y, n.z};
        for (int c = 0; c < 3; ++c)
            p[c] = int((v[c] * 0.5f + 0.5f) * 255.0f + 0.5f);
    }
    return p;
}

Pixel combine(const Pixel& d, const Pixel& s, int type) {
    const int a = s[3];
    Pixel out = s;
    switch (type) {
    case kOverwrite: break;
    case kBlendSourceOver: {
        const int total = a * 255 + d[3] * (255 - a);
        for (int c = 0; c < 3; ++c)
            out[c] = total ? (s[c] * a * 255 + d[c] * d[3] * (255 - a)) / total : s[c];
        out[3] = total / 255;
        break;
    }
    case kAdd:
        for (int c = 0; c < 3; ++c)
            out[c] = std::min(255, d[c] + s[c] * a / 255);
        out[3] = std::min(255, d[3] + a);
        break;
    case kSubtract:
        for (int c = 0; c < 3; ++c)
            out[c] = std::max(0, d[c] - s[c] * a / 255);
        out[3] = std::max(0, d[3] - a);
        break;
    case kMultiply:
        for (int c = 0; c < 4; ++c)
            out[c] = d[c] - (255 - s[c]) * d[c] / 255;
        break;
    case kAlphaBlend: out = alphaBlend(d, s); break;
    case kNormalMapBlend: out = straightened(alphaBlend(d, s)); break;
    default:
        for (int c = 0; c < 3; ++c)
            out[c] = d[c] + (mode(type, d[c], s[c]) - d[c]) * a / 255;
        out[3] = mode(type, d[3], a);
    }
    return out;
}

// by LeakD - leakd.fr
uint8_t* at(ImageData& image, int x, int y) { return &image.pixels[(size_t(y) * image.width + x) * 4]; }

Pixel load(const ImageData& image, int x, int y) {
    const uint8_t* p = &image.pixels[(size_t(y) * image.width + x) * 4];
    return {p[0], p[1], p[2], p[3]};
}

Pixel combineSoft(const Pixel& d, const Pixel& s, int type, float coverage) {
    const double a = double(s[3]) * coverage;
    Pixel out;
    switch (type) {
    case kOverwrite:
        for (int c = 0; c < 4; ++c)
            out[c] = int(float(d[c]) + float(s[c] - d[c]) * coverage);
        return out;
    case kBlendSourceOver: {
        const double total = a * 255 + d[3] * (255 - a);
        for (int c = 0; c < 3; ++c)
            out[c] = total > 0 ? int((s[c] * a * 255 + d[c] * d[3] * (255 - a)) / total) : s[c];
        out[3] = int(total / 255);
        return out;
    }
    case kAdd:
        for (int c = 0; c < 3; ++c)
            out[c] = std::min(255, d[c] + int(s[c] * a / 255));
        out[3] = std::min(255, d[3] + int(a));
        return out;
    case kSubtract:
        for (int c = 0; c < 3; ++c)
            out[c] = std::max(0, d[c] - int(s[c] * a / 255));
        out[3] = std::max(0, d[3] - int(a));
        return out;
    case kMultiply:
        for (int c = 0; c < 4; ++c)
            out[c] = d[c] - int((255 - s[c]) * d[c] / 255.0 * coverage);
        return out;
    case kAlphaBlend:
    case kNormalMapBlend:
        for (int c = 0; c < 4; ++c)
            out[c] = int((s[c] * a + d[c] * (255 - a)) / 255);
        return type == kNormalMapBlend ? straightened(out) : out;
    default:
        for (int c = 0; c < 3; ++c)
            out[c] = d[c] + int((mode(type, d[c], s[c]) - d[c]) * a / 255);
        out[3] = d[3] + int((mode(type, d[3], s[3]) - d[3]) * double(coverage));
        return out;
    }
}

// leakd.fr
void blend(ImageData& image, int x, int y, const Pixel& source, const Brush& brush, float coverage = 1) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height || std::isnan(coverage))
        return;
    uint8_t* p = at(image, x, y);
    const Pixel d = load(image, x, y);
    const Pixel out = coverage >= 1 ? combine(d, source, brush.combine) : combineSoft(d, source, brush.combine, std::max(coverage, 0.0f));
    for (int c = 0; c < 4; ++c) {
        if (brush.alphaType == kLockCanvasAlpha && c == 3)
            continue;
        if (brush.alphaType == kLockCanvasColor && c < 3)
            continue;
        p[c] = uint8_t(std::clamp(out[c], 0, 255));
    }
}

int channel(double v) { return std::isnan(v) ? 0 : int(std::clamp(std::floor(v * 256), 0.0, 255.0)); }

Pixel paint(const Color3& color, double transparency) {
    return {channel(color.r), channel(color.g), channel(color.b), channel(1 - transparency)};
}

int pixel(float v) { return std::isnan(v) ? 0 : int(std::clamp(v, -1.0e6f, 1.0e6f)); }

ImageData& target(lua_State* L) {
    ImageData* image = imageOf(self(L));
    if (!image)
        raiseError(L, "EditableImage has no contents");
    return *image;
}

ImageData& source(lua_State* L, const InstanceRef& object, const char* method) {
    ImageData* image = imageOf(object);
    if (!image)
        raiseError(L, std::string("EditableImage:") + method + " expects " +
                          (std::string_view(method) == "DrawImageTransformed" ? "non-nil" : "non nil") + " srcImage");
    return *image;
}

[[noreturn]] void expects(lua_State* L, const char* method, const char* what) {
    raiseError(L, std::string("EditableImage:") + method + " expects " + what);
}

struct Region {
    int x, y, w, h;
};

// by Prostone
Region checkRegion(lua_State* L, const ImageData& image, const char* method, int count) {
    if (lua_gettop(L) != count + 1)
        expects(L, method, (std::to_string(count) + " arguments").c_str());
    float v[4];
    for (int i = 0; i < 2; ++i) {
        std::optional<Variant> value = dt::toVariant(L, i + 2);
        const Vector2* vector = value ? std::get_if<Vector2>(&*value) : nullptr;
        if (!vector)
            luaL_typeerrorL(L, i + 2, "Vector2");
        v[i * 2] = vector->x;
        v[i * 2 + 1] = vector->y;
    }
    Region r{pixel(v[0]), pixel(v[1]), pixel(v[2]), pixel(v[3])};
    if (r.x < 0 || r.y < 0)
        expects(L, method, "position.X and position.Y to be greater than 0");
    if (r.w <= 0 || r.h <= 0)
        expects(L, method, "size.X and size.Y to be greater than 0");
    if (r.x + r.w > image.width || r.y + r.h > image.height)
        expects(L, method, "position + size to be within EditableImage bounds");
    return r;
}

int readPixels(lua_State* L) {
    ImageData& image = target(L);
    Region r = checkRegion(L, image, "ReadPixelsBuffer", 2);
    const size_t row = size_t(r.w) * 4;
    if (!fitsMemory(L, envOf(L), row * r.h))
        raiseError(L, "not enough memory");
    auto* out = static_cast<uint8_t*>(lua_newbuffer(L, row * r.h));
    for (int y = 0; y < r.h; ++y)
        std::copy_n(at(image, r.x, r.y + y), row, out + row * y);
    return 1;
}

int writePixels(lua_State* L) {
    ImageData& image = target(L);
    Region r = checkRegion(L, image, "WritePixelsBuffer", 3);
    if (!lua_isbuffer(L, 4))
        expects(L, "WritePixelsBuffer", "buffer to be a buffer");
    std::string_view bytes = bufferAt(L, 4);
    const size_t row = size_t(r.w) * 4;
    if (bytes.size() != row * r.h)
        expects(L, "WritePixelsBuffer", "buffer length to equal size.X * size.Y * 4 bytes");
    for (int y = 0; y < r.h; ++y)
        std::copy_n(reinterpret_cast<const uint8_t*>(bytes.data()) + row * y, row, at(image, r.x, r.y + y));
    return 0;
}

// made by Prostone - leakd.fr
int drawRectangle(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    Vector2 position = args.get<Vector2>(1), size = args.get<Vector2>(2);
    Pixel colour = paint(args.get<Color3>(3), args.num(4));
    Brush brush{args.item(5)->value, args.item(6)->value};
    const Region r{pixel(position.x), pixel(position.y), pixel(size.x), pixel(size.y)};
    if (r.x < 0 || r.y < 0)
        expects(L, "DrawRectangle", "position.X and position.Y to be greater than or equal to 0");
    if (r.x >= image.width || r.y >= image.height)
        expects(L, "DrawRectangle", "position to be within EditableImage bounds");
    if (r.w <= 0 || r.h <= 0)
        expects(L, "DrawRectangle", "size.X and size.Y to be greater than 0");
    if (r.x + r.w > image.width || r.y + r.h > image.height)
        expects(L, "DrawRectangle", "position + size to be within EditableImage bounds");
    for (int y = r.y; y < r.y + r.h; ++y)
        for (int x = r.x; x < r.x + r.w; ++x)
            blend(image, x, y, colour, brush);
    return 0;
}

int drawCircle(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    Vector2 centre = args.get<Vector2>(1);
    const int64_t radius = args.integer(2), cx = pixel(centre.x), cy = pixel(centre.y);
    Pixel colour = paint(args.get<Color3>(3), args.num(4));
    Brush brush{args.item(5)->value, args.item(7)->value};
    const bool soft = args.item(6)->value == 1;
    if (radius <= 0)
        expects(L, "DrawCircle", "radius must be > 0");
    const int x0 = int(std::clamp<int64_t>(cx - radius, 0, image.width)), x1 = int(std::clamp<int64_t>(cx + radius + 1, 0, image.width));
    const int y0 = int(std::clamp<int64_t>(cy - radius, 0, image.height)), y1 = int(std::clamp<int64_t>(cy + radius + 1, 0, image.height));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const int64_t squared = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (!soft) {
                if (squared <= radius * radius)
                    blend(image, x, y, colour, brush);
                continue;
            }
            const double t = std::clamp(double(radius) - std::sqrt(double(squared)), 0.0, 1.0);
            if (t > 0)
                blend(image, x, y, colour, brush, float(t * t * (3 - 2 * t)));
        }
    return 0;
}

// LeakD Env Logger
int drawLine(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    Vector2 a = args.get<Vector2>(1), b = args.get<Vector2>(2);
    Pixel colour = paint(args.get<Color3>(3), args.num(4));
    Brush brush{args.item(5)->value, args.item(7)->value};
    const bool soft = args.item(6)->value == 1;
    int x0 = pixel(a.x), y0 = pixel(a.y), x1 = pixel(b.x), y1 = pixel(b.y);
    auto check = [&](int x, int y, const std::string& point) {
        if (x < 0 || y < 0)
            expects(L, "DrawLine", (point + " to be greater than or equal to 0, 0").c_str());
        if (x >= image.width || y >= image.height)
            expects(L, "DrawLine", (point + " to be within EditableImage bounds").c_str());
    };
    check(x0, y0, "p1");
    check(x1, y1, "p2");
    const bool steep = std::abs(y1 - y0) > std::abs(x1 - x0);
    if (steep) {
        std::swap(x0, y0);
        std::swap(x1, y1);
    }
    if (x0 > x1) {
        std::swap(x0, x1);
        std::swap(y0, y1);
    }
    const float slope = x1 > x0 ? float(y1 - y0) / float(x1 - x0) : 1;
    auto plot = [&](int x, int y, float coverage) {
        if (soft || coverage >= 0.5f)
            blend(image, steep ? y : x, steep ? x : y, colour, brush, soft ? coverage : 1.0f);
    };
    for (auto [x, y] : {std::pair(x0, y0), std::pair(x1, y1)}) {
        plot(x, y, 0.5f);
        plot(x, y + 1, 0);
    }
    for (int x = x0 + 1; x < x1; ++x) {
        const float y = float(y0) + float(x - x0) * slope, part = y - std::floor(y);
        plot(x, int(std::floor(y)), 1 - part);
        plot(x, int(std::floor(y)) + 1, part);
    }
    return 0;
}

int drawTriangle(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    Vector2 p[3] = {args.get<Vector2>(1), args.get<Vector2>(2), args.get<Vector2>(3)};
    Pixel colour = paint(args.get<Color3>(4), args.num(5));
    const float turn = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
    if (!std::isfinite(turn) || turn == 0)
        return 0;
    auto first = [](float v, int limit) { return int(std::clamp(std::ceil(double(v) - 0.5), 0.0, double(limit))); };
    const int x0 = first(std::min({p[0].x, p[1].x, p[2].x}), image.width), x1 = first(std::max({p[0].x, p[1].x, p[2].x}), image.width);
    const int y0 = first(std::min({p[0].y, p[1].y, p[2].y}), image.height), y1 = first(std::max({p[0].y, p[1].y, p[2].y}), image.height);
    struct Weight {
        float row, stepX, stepY;
        bool edgeCounts;
    } weights[3];
    for (int i = 0; i < 3; ++i) {
        const Vector2 &a = p[i], &b = p[(i + 1) % 3];
        const float dx = b.x - a.x, dy = b.y - a.y;
        weights[i] = {(dx * (y0 + 0.5f - a.y) - dy * (x0 + 0.5f - a.x)) / turn, -dy / turn, dx / turn, dy < 0 || (dy == 0 && dx < 0)};
    }
    for (int y = y0; y < y1; ++y) {
        float at[3] = {weights[0].row, weights[1].row, weights[2].row};
        for (int x = x0; x < x1; ++x) {
            bool inside = true;
            for (int i = 0; i < 3; ++i) {
                inside &= at[i] > 0 || (at[i] == 0 && weights[i].edgeCounts);
                at[i] += weights[i].stepX;
            }
            if (inside)
                blend(image, x, y, colour, {kOverwrite, kDefaultAlpha});
        }
        for (Weight& w : weights)
            w.row += w.stepY;
    }
    return 0;
}

// by LeakD
int drawImage(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    ImageData& from = source(L, args.object(2), "DrawImage");
    Vector2 position = args.get<Vector2>(1);
    Brush brush{args.item(3)->value, args.item(4)->value};
    const int left = pixel(position.x), top = pixel(position.y);
    for (int y = std::max(0, -top); y < from.height && top + y < image.height; ++y)
        for (int x = std::max(0, -left); x < from.width && left + x < image.width; ++x)
            blend(image, left + x, top + y, load(from, x, y), brush);
    return 0;
}

struct Sampler {
    const ImageData& image;
    bool nearest;

    bool sample(double u, double v, Pixel& out) const {
        if (!(u >= 0 && v >= 0 && u < image.width && v < image.height))
            return false;
        if (nearest) {
            out = load(image, int(u), int(v));
            return true;
        }
        double x = std::clamp(u - 0.5, 0.0, image.width - 1.0), y = std::clamp(v - 0.5, 0.0, image.height - 1.0);
        int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, image.width - 1), y1 = std::min(y0 + 1, image.height - 1);
        double fx = x - x0, fy = y - y0;
        Pixel a = load(image, x0, y0), b = load(image, x1, y0), c = load(image, x0, y1), d = load(image, x1, y1);
        for (int i = 0; i < 4; ++i)
            out[i] = int((a[i] * (1 - fx) + b[i] * fx) * (1 - fy) + (c[i] * (1 - fx) + d[i] * fx) * fy + 0.5);
        return true;
    }
};

template <class T>
std::optional<T> maybe(lua_State* L, int table, const char* key) {
    if (!pushField(L, table, key))
        return std::nullopt;
    std::optional<Variant> value = dt::toVariant(L, -1);
    lua_pop(L, 1);
    const T* typed = value ? std::get_if<T>(&*value) : nullptr;
    return typed ? std::optional<T>(*typed) : std::nullopt;
}

int optionValue(lua_State* L, int table, const char* key, const char* enumName, int fallback) {
    std::optional<EnumValue> e = maybe<EnumValue>(L, table, key);
    return e && e->type == api::findEnum(enumName) ? e->item->value : fallback;
}

// Discord: prostone_hel - leakd.fr
int drawImageTransformed(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    ImageData& from = source(L, args.object(4), "DrawImageTransformed");
    Vector2 position = args.get<Vector2>(1), scale = args.get<Vector2>(2);
    const int options = Args::at(5);
    Brush brush{optionValue(L, options, "CombineType", "ImageCombineType", kAlphaBlend),
        optionValue(L, options, "AlphaBlendType", "ImageAlphaType", kDefaultAlpha)};
    Sampler sampler{from, optionValue(L, options, "SamplingMode", "ResamplerMode", 0) == 1};
    Vector2 pivot = maybe<Vector2>(L, options, "PivotPoint").value_or(Vector2{from.width / 2.0f, from.height / 2.0f});
    const float angle = float(args.num(3)) * float(3.14159265358979323846 / 180);
    float cosine = std::cos(angle), sine = std::sin(angle);
    for (float* v : {&cosine, &sine})
        if (std::fabs(*v) < 1e-7f)
            *v = 0;
    if (scale.x == 0 || scale.y == 0 || !std::isfinite(scale.x + scale.y + position.x + position.y + pivot.x + pivot.y + angle))
        return 0;
    double lowX = 1e9, lowY = 1e9, highX = -1e9, highY = -1e9;
    for (int corner = 0; corner < 4; ++corner) {
        double x = ((corner & 1 ? from.width : 0) - double(pivot.x)) * scale.x;
        double y = ((corner & 2 ? from.height : 0) - double(pivot.y)) * scale.y;
        double dx = position.x + x * cosine - y * sine, dy = position.y + x * sine + y * cosine;
        lowX = std::min(lowX, dx), highX = std::max(highX, dx);
        lowY = std::min(lowY, dy), highY = std::max(highY, dy);
    }
    const float m00 = cosine * scale.x, m01 = -sine * scale.y, m10 = sine * scale.x, m11 = cosine * scale.y;
    const float moveX = position.x - (m00 * pivot.x + m01 * pivot.y), moveY = position.y - (m10 * pivot.x + m11 * pivot.y);
    const float inverse = 1.0f / (m00 * m11 - m01 * m10);
    const float i00 = m11 * inverse, i01 = -m01 * inverse, i10 = -m10 * inverse, i11 = m00 * inverse;
    const float backX = -(i00 * moveX + i01 * moveY), backY = -(i10 * moveX + i11 * moveY);
    auto bound = [](double v, int limit) { return int(std::clamp(v, 0.0, double(limit))); };
    const int x0 = bound(std::floor(lowX), image.width), x1 = bound(std::ceil(highX), image.width);
    const int y0 = bound(std::floor(lowY), image.height), y1 = bound(std::ceil(highY), image.height);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const float px = float(x) + 0.5f, py = float(y) + 0.5f;
            Pixel p;
            if (sampler.sample(i00 * px + i01 * py + backX, i10 * px + i11 * py + backY, p))
                blend(image, x, y, p, brush);
        }
    return 0;
}

struct Projector {
    Vector3 position, right, up, forward, size;
};

// by LeakD - leakd.fr
Projector readProjector(lua_State* L, int table) {
    auto vector = [&](const char* key) {
        std::optional<Vector3> v = maybe<Vector3>(L, table, key);
        if (!v)
            raiseError(L, std::string("Projection configuration is missing ") + key);
        return *v;
    };
    Projector p;
    p.position = vector("Position");
    p.size = vector("Size");
    p.forward = vector("Direction");
    p.right = math::cross(p.forward, vector("Up"));
    p.up = math::cross(p.right, p.forward);
    if (!(math::magnitude(p.up) > 0) || !std::isfinite(math::magnitude(p.up)) || !(p.size.x > 0 && p.size.y > 0 && p.size.z > 0))
        raiseError(L, "Projection configuration is not valid");
    return p;
}

Vector3 project(const Projector& p, const Vector3& point) {
    Vector3 rel = math::sub(point, p.position);
    return {math::dot(rel, p.right) / p.size.x + 0.5f, 0.5f - math::dot(rel, p.up) / p.size.y,
        math::dot(rel, p.forward) / p.size.z + 0.5f};
}

bool inVolume(const Vector3& p) { return p.x >= 0 && p.x < 1 && p.y >= 0 && p.y < 1 && p.z >= 0 && p.z <= 1; }

float fade(double angle, double fadeAngle) {
    if (angle >= 90)
        return 0;
    if (angle <= fadeAngle + 1e-4)
        return 1;
    constexpr double kRadians = 3.14159265358979323846 / 180;
    return float(std::clamp(std::cos(angle * kRadians) / std::cos(std::max(fadeAngle, 0.0) * kRadians), 0.0, 1.0));
}

double facingAngle(const Projector& p, const MeshTriangle& t) {
    Vector3 normal = math::cross(math::sub(t.position[1], t.position[0]), math::sub(t.position[2], t.position[0]));
    float length = math::magnitude(normal);
    if (!(length > 0))
        return 180;
    return std::acos(std::clamp(double(-math::dot(normal, p.forward) / (length * math::magnitude(p.forward))), -1.0, 1.0)) * 180 / 3.14159265358979323846;
}

template <class Visit>
void rasterise(const std::array<Vector2, 3>& p, int width, int height, Visit visit) {
    double area = (double(p[1].x) - p[0].x) * (double(p[2].y) - p[0].y) - (double(p[2].x) - p[0].x) * (double(p[1].y) - p[0].y);
    if (area == 0 || !std::isfinite(area))
        return;
    auto low = [](double a, double b, double c) { return std::floor(std::min({a, b, c})); };
    auto high = [](double a, double b, double c) { return std::ceil(std::max({a, b, c})); };
    int x0 = int(std::clamp(low(p[0].x, p[1].x, p[2].x), 0.0, double(width))), x1 = int(std::clamp(high(p[0].x, p[1].x, p[2].x), 0.0, double(width)));
    int y0 = int(std::clamp(low(p[0].y, p[1].y, p[2].y), 0.0, double(height))), y1 = int(std::clamp(high(p[0].y, p[1].y, p[2].y), 0.0, double(height)));
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            double px = x + 0.5, py = y + 0.5;
            double w1 = ((px - p[0].x) * (double(p[2].y) - p[0].y) - (double(p[2].x) - p[0].x) * (py - p[0].y)) / area;
            double w2 = ((double(p[1].x) - p[0].x) * (py - p[0].y) - (px - p[0].x) * (double(p[1].y) - p[0].y)) / area;
            double w0 = 1 - w1 - w2;
            if (w0 >= -1e-9 && w1 >= -1e-9 && w2 >= -1e-9)
                visit(x, y, std::array<float, 3>{float(w0), float(w1), float(w2)});
        }
}

// leakd.fr
std::vector<MeshTriangle> projectedMesh(lua_State* L, const InstanceRef& object) {
    const MeshData* mesh = meshOf(object);
    if (!mesh)
        raiseError(L, std::string(threadInfo(L).current->debugName) +
                          (object ? ": projectionSource must be an EditableMesh or WrapTextureTransfer" : ": EditableMesh is nil"));
    return meshTriangles(*mesh);
}

template <class T>
T brushField(lua_State* L, int config, const char* name, const char* key) {
    std::optional<T> value = maybe<T>(L, config, key);
    if (!value)
        raiseError(L, std::string("EditableImage::DrawImageProjected Param ") + name + ", is missing " + key);
    return *std::move(value);
}

int drawImageProjected(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    const int config = Args::at(3);
    const InstanceRef decal = brushField<InstanceRef>(L, config, "BrushConfig", "Decal");
    const double fadeAngle = brushField<double>(L, config, "BrushConfig", "FadeAngle");
    brushField<double>(L, config, "BrushConfig", "BlendIntensity");
    Brush brush{optionValue(L, config, "ColorBlendType", "ImageCombineType", kAlphaBlend),
        optionValue(L, config, "AlphaBlendType", "ImageAlphaType", kDefaultAlpha)};
    std::vector<MeshTriangle> triangles = projectedMesh(L, args.object(1));
    Projector projector = readProjector(L, Args::at(2));
    ImageData& from = source(L, decal, "DrawImageProjected");
    Sampler sampler{from, true};
    Env& env = envOf(L);
    for (const MeshTriangle& t : triangles) {
        if (env.expired())
            break;
        float strength = fade(facingAngle(projector, t), fadeAngle);
        if (!(strength > 0))
            continue;
        std::array<Vector2, 3> corners;
        for (int i = 0; i < 3; ++i)
            corners[i] = {t.uv[i].x * image.width, t.uv[i].y * image.height};
        rasterise(corners, image.width, image.height, [&](int x, int y, const std::array<float, 3>& w) {
            Vector3 point = math::add(math::add(math::scale(t.position[0], w[0]), math::scale(t.position[1], w[1])),
                math::scale(t.position[2], w[2]));
            Vector3 on = project(projector, point);
            Pixel p;
            if (inVolume(on) && sampler.sample(double(on.x) * from.width, double(on.y) * from.height, p))
                blend(image, x, y, p, brush, strength);
        });
    }
    return 0;
}

// by Prostone
int sampleImageProjected(lua_State* L) {
    Args args(L);
    ImageData& image = target(L);
    const int config = Args::at(4);
    for (const char* key : {"AlphaBlendType", "ColorBlendType"})
        brushField<EnumValue>(L, config, "SampleImageProjectedBrushConfig", key);
    const double fadeAngle = brushField<double>(L, config, "SampleImageProjectedBrushConfig", "FadeAngle");
    Brush brush{optionValue(L, config, "ColorBlendType", "ImageCombineType", kAlphaBlend),
        optionValue(L, config, "AlphaBlendType", "ImageAlphaType", kDefaultAlpha)};
    std::vector<MeshTriangle> triangles = projectedMesh(L, args.object(1));
    if (!imageOf(args.object(2)))
        raiseError(L, "SampleImageProjected: sourceTexture is nil");
    ImageData& from = *imageOf(args.object(2));
    Projector projector = readProjector(L, Args::at(3));
    Sampler sampler{from, true};
    const size_t count = size_t(image.width) * image.height;
    struct Hit {
        float depth = std::numeric_limits<float>::infinity(), u = 0, v = 0, strength = 0;
    };
    MemoryCharge temporary;
    temporary.set(L, count * sizeof(Hit));
    std::vector<Hit> hits(count);
    Env& env = envOf(L);
    for (const MeshTriangle& t : triangles) {
        if (env.expired())
            break;
        float strength = fade(facingAngle(projector, t), fadeAngle);
        if (!(strength > 0))
            continue;
        std::array<Vector2, 3> corners;
        std::array<float, 3> depth;
        for (int i = 0; i < 3; ++i) {
            Vector3 on = project(projector, t.position[i]);
            corners[i] = {on.x * image.width, on.y * image.height};
            depth[i] = on.z;
        }
        rasterise(corners, image.width, image.height, [&](int x, int y, const std::array<float, 3>& w) {
            float d = depth[0] * w[0] + depth[1] * w[1] + depth[2] * w[2];
            Hit& hit = hits[size_t(y) * image.width + x];
            if (d < 0 || d > 1 || d >= hit.depth)
                return;
            hit = {d, t.uv[0].x * w[0] + t.uv[1].x * w[1] + t.uv[2].x * w[2], t.uv[0].y * w[0] + t.uv[1].y * w[1] + t.uv[2].y * w[2], strength};
        });
    }
    for (size_t i = 0; i < count; ++i) {
        const Hit& hit = hits[i];
        Pixel p;
        if (hit.strength > 0 && sampler.sample(double(hit.u) * from.width, double(hit.v) * from.height, p))
            blend(image, int(i % image.width), int(i / image.width), p, brush, hit.strength);
    }
    return 0;
}

// made by Prostone - leakd.fr
int destroyImage(lua_State* L) {
    ImageData& image = target(L);
    image.width = image.height = 1;
    image.pixels.assign(4, 0);
    image.pixels.shrink_to_fit();
    image.charge.set(L, 4);
    return 0;
}

}

ImageData* imageOf(const InstanceRef& object) {
    return object && object->isA("EditableImage") ? static_cast<ImageData*>(object->state.get()) : nullptr;
}

InstanceRef makeImage(lua_State* L, int width, int height) {
    auto data = std::make_shared<ImageData>();
    const size_t bytes = size_t(width) * height * 4;
    if (!fitsMemory(L, envOf(L), bytes))
        return nullptr;
    data->charge.set(L, bytes);
    data->width = width;
    data->height = height;
    data->pixels.assign(bytes, 0);
    InstanceRef object = createInstance(envOf(L), "EditableImage");
    object->state = std::move(data);
    return object;
}

void openEditableImage() {
    registerProperty(
        "EditableImage", "Size",
        [](lua_State* L, const InstanceRef& self) {
            const ImageData* image = imageOf(self);
            dt::push(L, image ? Vector2{float(image->width), float(image->height)} : Vector2{});
        },
        nullptr);
    registerMethod("EditableImage", "Destroy", destroyImage);
    registerMethod("EditableImage", "ReadPixelsBuffer", readPixels);
    registerMethod("EditableImage", "WritePixelsBuffer", writePixels);
    registerMethod("EditableImage", "DrawRectangle", drawRectangle);
    registerMethod("EditableImage", "DrawCircle", drawCircle);
    registerMethod("EditableImage", "DrawLine", drawLine);
    registerMethod("EditableImage", "DrawTriangle", drawTriangle);
    registerMethod("EditableImage", "DrawImage", drawImage);
    registerMethod("EditableImage", "DrawImageTransformed", drawImageTransformed);
    registerMethod("EditableImage", "DrawImageProjected", drawImageProjected);
    registerMethod("EditableImage", "SampleImageProjected", sampleImageProjected);
}

// LeakD Env Logger
}
