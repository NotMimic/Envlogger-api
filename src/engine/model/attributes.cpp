// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/model/detail.h"

namespace rbx::model {
namespace {

using namespace detail;

enum Kind : uint8_t {
    kString = 0x02,
    kBool = 0x03,
    kInt32 = 0x04,
    kFloat32 = 0x05,
    kFloat64 = 0x06,
    kUDim = 0x09,
    kUDim2 = 0x0A,
    kRay = 0x0B,
    kFaces = 0x0C,
    kAxes = 0x0D,
    kBrickColor = 0x0E,
    kColor3 = 0x0F,
    kVector2 = 0x10,
    kVector3 = 0x11,
    kVector2int16 = 0x12,
    kVector3int16 = 0x13,
    kCFrame = 0x14,
    kEnumItem = 0x15,
    kNumberSequence = 0x17,
    kNumberKeypoint = 0x18,
    kColorSequence = 0x19,
    kColorKeypoint = 0x1A,
    kNumberRange = 0x1B,
    kRect = 0x1C,
    kPhysical = 0x1D,
    kRegion3 = 0x1F,
    kRegion3int16 = 0x20,
    kFont = 0x21,
    kTweenInfo = 0x24,
};

UDim readUDim(Input& in) {
    float scale = in.f32();
    return {scale, in.number<int32_t>()};
}
Vector2 readVector2(Input& in) {
    float x = in.f32();
    return {x, in.f32()};
}
Vector3 readVector3(Input& in) {
    float x = in.f32(), y = in.f32();
    return {x, y, in.f32()};
}

// by LeakD
Vector3int16 readVector3int16(Input& in) {
    int16_t x = in.number<int16_t>(), y = in.number<int16_t>();
    return {x, y, in.number<int16_t>()};
}

Variant readKind(Input& in, uint8_t kind) {
    switch (kind) {
    case kString: return std::string(in.string());
    case kBool: return in.byte() != 0;
    case kInt32: return double(in.number<int32_t>());
    case kFloat32: return double(in.f32());
    case kFloat64: return in.number<double>();
    case kUDim: return readUDim(in);
    case kUDim2: {
        UDim x = readUDim(in);
        return UDim2{x, readUDim(in)};
    }
    case kBrickColor: {
        uint32_t number = in.u32();
        return BrickColor{uint16_t(number > 0xFFFF ? 0 : number)};
    }
    case kColor3: {
        Vector3 v = readVector3(in);
        return Color3{v.x, v.y, v.z};
    }
    case kVector2: return readVector2(in);
    case kVector3: return readVector3(in);
    case kCFrame: {
        CFrame frame;
        frame.position = readVector3(in);
        uint8_t id = in.byte();
        if (id == 0) {
            for (float& v : frame.r)
                v = in.f32();
        } else if (!rotationOf(id, frame.r)) {
            throw Malformed("unknown rotation");
        }
        return frame;
    }
    case kEnumItem: {
        const api::Enum* type = api::findEnum(in.string());
        uint32_t number = in.u32();
        const api::EnumItem* item = type && number <= INT32_MAX ? type->byValue(int(number)) : nullptr;
        return item ? Variant(EnumValue{type, item}) : Variant();
    }
    case kNumberSequence: {
        NumberSequence out;
        for (uint32_t left = in.u32(); left; --left) {
            float envelope = in.f32(), time = in.f32();
            out.keypoints.push_back({time, in.f32(), envelope});
        }
        return out;
    }
    case kColorSequence: {
        ColorSequence out;
        for (uint32_t left = in.u32(); left; --left) {
            in.f32();
            float time = in.f32();
            Vector3 color = readVector3(in);
            out.keypoints.push_back({time, {color.x, color.y, color.z}});
        }
        return out;
    }
    case kNumberRange: {
        float low = in.f32();
        return NumberRange{low, in.f32()};
    }
    case kRect: {
        Vector2 low = readVector2(in);
        return Rect{low, readVector2(in)};
    }
    case kFont: {
        Font font;
        font.weight = in.number<uint16_t>();
        font.style = in.byte();
        font.family = in.string();
        in.string();
        return font;
    }
    default: throw Malformed("unknown attribute type");
    }
}

// Discord: prostone_hel - leakd.fr
Variant readOther(Input& in, uint8_t kind) {
    switch (kind) {
    case kRay: {
        Vector3 origin = readVector3(in);
        return Ray{origin, readVector3(in)};
    }
    case kFaces: return Faces{uint8_t(in.u32())};
    case kAxes: return Axes{uint8_t(in.u32())};
    case kVector2int16: {
        int16_t x = in.number<int16_t>();
        return Vector2int16{x, in.number<int16_t>()};
    }
    case kVector3int16: return readVector3int16(in);
    case kNumberKeypoint: {
        float envelope = in.f32(), time = in.f32();
        return NumberSequenceKeypoint{time, in.f32(), envelope};
    }
    case kColorKeypoint: {
        in.f32();
        float time = in.f32();
        Vector3 color = readVector3(in);
        return ColorSequenceKeypoint{time, {color.x, color.y, color.z}};
    }
    case kPhysical: {
        in.byte();
        PhysicalProperties out;
        for (float* f : {&out.density, &out.friction, &out.elasticity, &out.frictionWeight, &out.elasticityWeight, &out.acousticAbsorption})
            *f = in.f32();
        return out;
    }
    case kRegion3: {
        Vector3 low = readVector3(in), high = readVector3(in);
        Region3 out;
        out.cframe.position = {(low.x + high.x) / 2, (low.y + high.y) / 2, (low.z + high.z) / 2};
        out.size = {high.x - low.x, high.y - low.y, high.z - low.z};
        return out;
    }
    case kRegion3int16: {
        Vector3int16 low = readVector3int16(in);
        return Region3int16{low, readVector3int16(in)};
    }
    case kTweenInfo: {
        TweenInfo out;
        out.time = in.f32();
        out.delayTime = in.f32();
        out.repeatCount = in.number<int32_t>();
        out.easingStyle = in.number<int32_t>();
        out.easingDirection = in.number<int32_t>();
        out.reverses = in.byte() != 0;
        return out;
    }
    default: return readKind(in, kind);
    }
}

// by LeakD - leakd.fr
struct Writer {
    std::string& out;

    template <class... Numbers>
    void numbers(Kind kind, Numbers... values) {
        out += char(kind);
        (put(out, values), ...);
    }

    bool operator()(const std::string& v) {
        out += char(kString);
        putString(out, v);
        return true;
    }
    bool operator()(bool v) {
        out += char(kBool);
        out += char(v);
        return true;
    }
    bool operator()(double v) { return numbers(kFloat64, v), true; }
    bool operator()(const UDim& v) { return numbers(kUDim, v.scale, v.offset), true; }
    bool operator()(const UDim2& v) { return numbers(kUDim2, v.x.scale, v.x.offset, v.y.scale, v.y.offset), true; }
    bool operator()(const BrickColor& v) { return numbers(kBrickColor, uint32_t(v.number)), true; }
    bool operator()(const Color3& v) { return numbers(kColor3, v.r, v.g, v.b), true; }
    bool operator()(const Vector2& v) { return numbers(kVector2, v.x, v.y), true; }
    bool operator()(const Vector3& v) { return numbers(kVector3, v.x, v.y, v.z), true; }
    bool operator()(const NumberRange& v) { return numbers(kNumberRange, v.min, v.max), true; }
    bool operator()(const Rect& v) { return numbers(kRect, v.min.x, v.min.y, v.max.x, v.max.y), true; }
    bool operator()(const CFrame& v) {
        numbers(kCFrame, v.position.x, v.position.y, v.position.z);
        uint8_t id = rotationId(v.r);
        out += char(id);
        if (!id)
            for (float f : v.r)
                put(out, f);
        return true;
    }
    bool operator()(const EnumValue& v) {
        if (!v.type || !v.item)
            return false;
        out += char(kEnumItem);
        putString(out, v.type->name);
        put(out, uint32_t(v.item->value));
        return true;
    }
    bool operator()(const NumberSequence& v) {
        numbers(kNumberSequence, uint32_t(v.keypoints.size()));
        for (const NumberSequenceKeypoint& k : v.keypoints)
            for (float f : {k.envelope, k.time, k.value})
                put(out, f);
        return true;
    }
    bool operator()(const ColorSequence& v) {
        numbers(kColorSequence, uint32_t(v.keypoints.size()));
        for (const ColorSequenceKeypoint& k : v.keypoints)
            for (float f : {0.0f, k.time, k.value.r, k.value.g, k.value.b})
                put(out, f);
        return true;
    }
    bool operator()(const Font& v) {
        numbers(kFont, v.weight, v.style);
        putString(out, v.family);
        putString(out, {});
        return true;
    }
    template <class Other>
    bool operator()(const Other&) {
        return false;
    }
};

// leakd.fr
struct OtherWriter : Writer {
    using Writer::operator();
    bool operator()(const Ray& v) {
        return numbers(kRay, v.origin.x, v.origin.y, v.origin.z, v.direction.x, v.direction.y, v.direction.z), true;
    }
    bool operator()(const Faces& v) { return numbers(kFaces, uint32_t(v.bits)), true; }
    bool operator()(const Axes& v) { return numbers(kAxes, uint32_t(v.bits)), true; }
    bool operator()(const Vector2int16& v) { return numbers(kVector2int16, v.x, v.y), true; }
    bool operator()(const Vector3int16& v) { return numbers(kVector3int16, v.x, v.y, v.z), true; }
    bool operator()(const NumberSequenceKeypoint& v) { return numbers(kNumberKeypoint, v.envelope, v.time, v.value), true; }
    bool operator()(const ColorSequenceKeypoint& v) {
        return numbers(kColorKeypoint, 0.0f, v.time, v.value.r, v.value.g, v.value.b), true;
    }
    bool operator()(const PhysicalProperties& v) {
        return numbers(kPhysical, uint8_t(1), v.density, v.friction, v.elasticity, v.frictionWeight, v.elasticityWeight, v.acousticAbsorption), true;
    }
    bool operator()(const Region3& v) {
        const Vector3 &at = v.cframe.position, &size = v.size;
        return numbers(kRegion3, at.x - size.x / 2, at.y - size.y / 2, at.z - size.z / 2, at.x + size.x / 2, at.y + size.y / 2,
                   at.z + size.z / 2), true;
    }
    bool operator()(const Region3int16& v) {
        return numbers(kRegion3int16, v.min.x, v.min.y, v.min.z, v.max.x, v.max.y, v.max.z), true;
    }
    bool operator()(const TweenInfo& v) {
        return numbers(kTweenInfo, v.time, v.delayTime, int32_t(v.repeatCount), int32_t(v.easingStyle), int32_t(v.easingDirection), uint8_t(v.reverses)), true;
    }
};

}

bool writeAnyValue(const Variant& value, std::string& out) { return std::visit(OtherWriter{{out}}, value); }
Variant readAnyValue(detail::Input& in, uint8_t kind) { return readOther(in, kind); }

bool readAttributes(std::string_view blob, Attributes& out) {
    if (blob.empty())
        return true;
    try {
        Input in(blob);
        for (uint32_t left = in.u32(); left; --left) {
            std::string name(in.string());
            Variant value = readKind(in, in.byte());
            if (!std::holds_alternative<std::monostate>(value))
                out.emplace_back(std::move(name), std::move(value));
        }
        return true;
    } catch (const Malformed&) {
        return false;
    }
}

// by Prostone
std::string writeAttributes(const std::map<std::string, Variant, std::less<>>& attributes) {
    std::string body;
    uint32_t count = 0;
    for (const auto& [name, value] : attributes) {
        size_t start = body.size();
        putString(body, name);
        if (std::visit(Writer{body}, value))
            ++count;
        else
            body.resize(start);
    }
    if (!count)
        return {};
    std::string out;
    put(out, count);
    return out + body;
}

}
