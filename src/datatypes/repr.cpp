// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/instance.h"

#include <charconv>
#include <cmath>
#include <cstdlib>

namespace rbx::dt {
namespace {

std::string num(float f) {
    if (std::isnan(f))
        return "0/0";
    if (std::isinf(f))
        return f > 0 ? "math.huge" : "-math.huge";
    char buf[64];
    float magnitude = std::fabs(f);
    auto format = magnitude == 0 || (magnitude >= 1e-5f && magnitude < 1e16f) ? std::chars_format::fixed
                                                                              : std::chars_format::general;
    auto [end, ec] = std::to_chars(buf, buf + sizeof buf, f, format);
    return std::string(buf, end);
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (unsigned char ch : s) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch < 32 || ch == 127) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\%03u", ch);
                out += buf;
            } else {
                out += char(ch);
            }
        }
    }
    return out + "\"";
}

// by LeakD
std::string call(const char* fn, std::initializer_list<std::string> args) {
    std::string out = std::string(fn) + "(";
    bool first = true;
    for (const std::string& a : args) {
        if (!first)
            out += ", ";
        out += a;
        first = false;
    }
    return out + ")";
}

std::string enumText(const char* type, int value) {
    const api::Enum* e = api::findEnum(type);
    const api::EnumItem* item = e ? e->byValue(value) : nullptr;
    return item ? std::string("Enum.") + type + "." + item->name : std::to_string(value);
}

struct Repr {
    std::string operator()(std::monostate) const { return "nil"; }
    std::string operator()(bool b) const { return b ? "true" : "false"; }
    std::string operator()(double d) const {
        if (std::isnan(d))
            return "0/0";
        if (std::isinf(d))
            return d > 0 ? "math.huge" : "-math.huge";
        return formatNumber(d);
    }
    std::string operator()(const std::string& s) const { return quoted(s); }
    std::string operator()(const Vector3& v) const { return call("Vector3.new", {num(v.x), num(v.y), num(v.z)}); }
    std::string operator()(const Vector2& v) const { return call("Vector2.new", {num(v.x), num(v.y)}); }
    std::string operator()(const CFrame& c) const {
        const Vector3& p = c.position;
        if (c.r == CFrame{}.r)
            return call("CFrame.new", {num(p.x), num(p.y), num(p.z)});
        return call("CFrame.new", {num(p.x), num(p.y), num(p.z), num(c.r[0]), num(c.r[1]), num(c.r[2]), num(c.r[3]),
                                      num(c.r[4]), num(c.r[5]), num(c.r[6]), num(c.r[7]), num(c.r[8])});
    }
    std::string operator()(const Color3& c) const {
        int rgb[3];
        const float channels[3] = {c.r, c.g, c.b};
        for (int i = 0; i < 3; ++i) {
            float scaled = std::round(channels[i] * 255.0f);
            if (!(scaled >= 0 && scaled <= 255 && scaled / 255.0f == channels[i]))
                return call("Color3.new", {num(c.r), num(c.g), num(c.b)});
            rgb[i] = int(scaled);
        }
        return call("Color3.fromRGB", {std::to_string(rgb[0]), std::to_string(rgb[1]), std::to_string(rgb[2])});
    }
    std::string operator()(const UDim& u) const { return call("UDim.new", {num(u.scale), std::to_string(u.offset)}); }
    std::string operator()(const UDim2& u) const {
        return call("UDim2.new",
            {num(u.x.scale), std::to_string(u.x.offset), num(u.y.scale), std::to_string(u.y.offset)});
    }
    std::string operator()(const EnumValue& e) const { return e.type && e.item ? toString(Variant(e)) : "nil"; }
    std::string operator()(const InstanceRef& i) const {
        return i ? "Instance.new(" + quoted(i->cls ? i->cls->name : "") + ")" : "nil";
    }
    std::string operator()(const BrickColor& b) const {
        std::string name = brickColorName(b.number);
        bool shared = name == "Gold" || name == "Lilac" || name == "Rust" || name == "Deep orange";
        return call("BrickColor.new", {shared ? std::to_string(b.number) : quoted(name)});
    }
    std::string operator()(const Rect& r) const {
        return call("Rect.new", {num(r.min.x), num(r.min.y), num(r.max.x), num(r.max.y)});
    }
    std::string operator()(const NumberRange& r) const { return call("NumberRange.new", {num(r.min), num(r.max)}); }
    template <class T>
    std::string sequence(const char* fn, const std::vector<T>& list) const {
        std::string out = std::string(fn) + "({";
        for (size_t i = 0; i < list.size(); ++i)
            out += (i ? ", " : "") + (*this)(list[i]);
        return out + "})";
    }
    std::string operator()(const NumberSequence& s) const { return sequence("NumberSequence.new", s.keypoints); }
    std::string operator()(const ColorSequence& s) const { return sequence("ColorSequence.new", s.keypoints); }
    std::string operator()(const NumberSequenceKeypoint& k) const {
        if (k.envelope == 0)
            return call("NumberSequenceKeypoint.new", {num(k.time), num(k.value)});
        return call("NumberSequenceKeypoint.new", {num(k.time), num(k.value), num(k.envelope)});
    }
    std::string operator()(const ColorSequenceKeypoint& k) const {
        return call("ColorSequenceKeypoint.new", {num(k.time), (*this)(k.value)});
    }
    std::string operator()(const Font& f) const {
        return call("Font.new", {quoted(f.family), enumText("FontWeight", f.weight), enumText("FontStyle", f.style)});
    }
    std::string operator()(const PhysicalProperties& p) const {
        return call("PhysicalProperties.new", {num(p.density), num(p.friction), num(p.elasticity), num(p.frictionWeight),
                                                  num(p.elasticityWeight), num(p.acousticAbsorption)});
    }
    std::string operator()(const Vector3int16& v) const {
        return call("Vector3int16.new", {std::to_string(v.x), std::to_string(v.y), std::to_string(v.z)});
    }
    std::string operator()(const Vector2int16& v) const {
        return call("Vector2int16.new", {std::to_string(v.x), std::to_string(v.y)});
    }
    std::string operator()(const Ray& r) const { return call("Ray.new", {(*this)(r.origin), (*this)(r.direction)}); }
    std::string operator()(const Region3& r) const {
        const Vector3& p = r.cframe.position;
        const Vector3& s = r.size;
        return call("Region3.new", {(*this)(Vector3{p.x - s.x / 2, p.y - s.y / 2, p.z - s.z / 2}),
                                       (*this)(Vector3{p.x + s.x / 2, p.y + s.y / 2, p.z + s.z / 2})});
    }
    std::string operator()(const Region3int16& r) const {
        return call("Region3int16.new", {(*this)(r.min), (*this)(r.max)});
    }
    std::string bits(const char* fn, const char* type, uint8_t mask) const {
        std::string out = std::string(fn) + "(";
        bool first = true;
        for (int i = 0; i < 8; ++i)
            if (mask >> i & 1) {
                out += (first ? "" : ", ") + enumText(type, i);
                first = false;
            }
        return out + ")";
    }
    std::string operator()(const Faces& f) const { return bits("Faces.new", "NormalId", f.bits); }
    std::string operator()(const Axes& a) const { return bits("Axes.new", "Axis", a.bits); }
    std::string operator()(const DateTime& d) const {
        return call("DateTime.fromUnixTimestampMillis", {std::to_string(d.millis)});
    }
    std::string operator()(const TweenInfo& t) const {
        return call("TweenInfo.new", {num(t.time), enumText("EasingStyle", t.easingStyle),
                                         enumText("EasingDirection", t.easingDirection), std::to_string(t.repeatCount),
                                         t.reverses ? "true" : "false", num(t.delayTime)});
    }
    std::string operator()(const InstanceHandle& h) const {
        const InstanceRef held = h.instance.lock();
        return call("InstanceHandle.new", {held ? (*this)(held) : std::string()});
    }
    std::string operator()(const Content& c) const {
        if (c.sourceType == 2 && c.object)
            return call("Content.fromObject", {(*this)(c.object)});
        return c.sourceType == 1 ? call("Content.fromUri", {quoted(c.uri)}) : "Content.none";
    }
};

// Discord: prostone_hel - leakd.fr
}

std::string repr(const Variant& v) { return std::visit(Repr{}, v); }

}
