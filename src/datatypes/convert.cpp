// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/instance.h"

#include <cmath>
#include <type_traits>

namespace rbx::dt {
namespace {

template <class T>
struct TagOf;
#define RBX_TAG(T, tag) \
    template <> \
    struct TagOf<T> { \
        static constexpr int value = tag; \
    }
RBX_TAG(Vector2, kTagVector2);
RBX_TAG(CFrame, kTagCFrame);
RBX_TAG(Color3, kTagColor3);
RBX_TAG(UDim, kTagUDim);
RBX_TAG(UDim2, kTagUDim2);
RBX_TAG(BrickColor, kTagBrickColor);
RBX_TAG(Rect, kTagRect);
RBX_TAG(NumberRange, kTagNumberRange);
RBX_TAG(NumberSequence, kTagNumberSequence);
RBX_TAG(ColorSequence, kTagColorSequence);
RBX_TAG(NumberSequenceKeypoint, kTagNumberSequenceKeypoint);
RBX_TAG(ColorSequenceKeypoint, kTagColorSequenceKeypoint);
RBX_TAG(Font, kTagFont);
RBX_TAG(PhysicalProperties, kTagPhysicalProperties);
RBX_TAG(Vector3int16, kTagVector3int16);
RBX_TAG(Vector2int16, kTagVector2int16);
RBX_TAG(Ray, kTagRay);
RBX_TAG(Region3, kTagRegion3);
RBX_TAG(Region3int16, kTagRegion3int16);
RBX_TAG(Faces, kTagFaces);
RBX_TAG(Axes, kTagAxes);
RBX_TAG(DateTime, kTagDateTime);
RBX_TAG(TweenInfo, kTagTweenInfo);
RBX_TAG(InstanceHandle, kTagInstanceHandle);
#undef RBX_TAG

template <class F>
bool visitPlain(lua_State* L, int idx, F&& f) {
    switch (lua_userdatatag(L, idx)) {
#define RBX_CASE(T) \
    case TagOf<T>::value: f(*static_cast<T*>(lua_touserdata(L, idx))); return true
        RBX_CASE(Vector2);
        RBX_CASE(CFrame);
        RBX_CASE(Color3);
        RBX_CASE(UDim);
        RBX_CASE(UDim2);
        RBX_CASE(BrickColor);
        RBX_CASE(Rect);
        RBX_CASE(NumberRange);
        RBX_CASE(NumberSequence);
        RBX_CASE(ColorSequence);
        RBX_CASE(NumberSequenceKeypoint);
        RBX_CASE(ColorSequenceKeypoint);
        RBX_CASE(Font);
        RBX_CASE(PhysicalProperties);
        RBX_CASE(Vector3int16);
        RBX_CASE(Vector2int16);
        RBX_CASE(Ray);
        RBX_CASE(Region3);
        RBX_CASE(Region3int16);
        RBX_CASE(Faces);
        RBX_CASE(Axes);
        RBX_CASE(DateTime);
        RBX_CASE(TweenInfo);
        RBX_CASE(InstanceHandle);
#undef RBX_CASE
    default: return false;
    }
}

// LeakD Env Logger
const Content& contentAt(lua_State* L, int idx) { return static_cast<const ContentData*>(lua_touserdata(L, idx))->value; }

std::string_view stringAt(lua_State* L, int idx) {
    size_t len = 0;
    const char* s = lua_tolstring(L, idx, &len);
    return {s, len};
}

}

void push(lua_State* L, const Variant& v) {
    std::visit(
        [L](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::monostate>)
                lua_pushnil(L);
            else if constexpr (std::is_same_v<T, bool>)
                lua_pushboolean(L, value);
            else if constexpr (std::is_same_v<T, double>)
                lua_pushnumber(L, value);
            else if constexpr (std::is_same_v<T, std::string>)
                lua_pushlstring(L, value.data(), value.size());
            else if constexpr (std::is_same_v<T, Vector3>)
                pushVec(L, value);
            else if constexpr (std::is_same_v<T, EnumValue>) {
                if (value.type && value.item)
                    pushEnumItem(L, value.type, value.item);
                else
                    lua_pushnil(L);
            } else if constexpr (std::is_same_v<T, InstanceRef>)
                pushInstance(L, value);
            else if constexpr (std::is_same_v<T, Content>) {
                pushUD(L, kTagContent, ContentData{value});
                charge(L, -1, 1, value.uri.size());
            } else {
                pushUD(L, TagOf<T>::value, value);
                if constexpr (std::is_same_v<T, Font>)
                    charge(L, -1, 1, value.family.size());
                else if constexpr (std::is_same_v<T, NumberSequence> || std::is_same_v<T, ColorSequence>)
                    charge(L, -1, 1, value.keypoints.size() * sizeof(value.keypoints[0]));
            }
        },
        v);
}

// by LeakD
std::optional<Variant> toVariant(lua_State* L, int idx) {
    switch (lua_type(L, idx)) {
    case LUA_TNIL: return Variant{};
    case LUA_TBOOLEAN: return Variant(lua_toboolean(L, idx) != 0);
    case LUA_TNUMBER: return Variant(double(lua_tonumber(L, idx)));
    case LUA_TSTRING: return Variant(std::string(stringAt(L, idx)));
    case LUA_TVECTOR: return Variant(toVec(lua_tovector(L, idx)));
    case LUA_TUSERDATA: break;
    default: return std::nullopt;
    }
    std::optional<Variant> out;
    if (visitPlain(L, idx, [&out](const auto& value) { out = Variant(value); }))
        return out;
    if (const EnumValue* e = testEnumItem(L, idx))
        return Variant(*e);
    if (lua_userdatatag(L, idx) == kTagContent)
        return Variant(contentAt(L, idx));
    if (InstanceRef instance = toInstance(L, idx))
        return Variant(std::move(instance));
    return std::nullopt;
}

std::optional<Variant> convert(lua_State* L, int idx, const api::ValueType& type) {
    idx = lua_absindex(L, idx);
    std::string_view name = type.name;
    bool optional = !name.empty() && name.back() == '?';
    if (optional)
        name.remove_suffix(1);
    const int luaType = lua_type(L, idx);
    if (optional && (luaType == LUA_TNIL || luaType == LUA_TNONE))
        return Variant{};
    if (luaType == LUA_TNONE)
        return std::nullopt;

    if (type.category == api::TypeCategory::Enum) {
        const api::Enum* e = api::findEnum(name);
        if (!e)
            return std::nullopt;
        const api::EnumItem* item = nullptr;
        if (const EnumValue* v = testEnumItem(L, idx))
            item = v->type == e ? v->item : nullptr;
        else if (luaType == LUA_TSTRING)
            item = e->byName(stringAt(L, idx));
        else if (luaType == LUA_TNUMBER)
            item = e->byValue(toInt32(lua_tonumber(L, idx)));
        if (!item)
            return std::nullopt;
        return Variant(EnumValue{e, item});
    }
    if (type.category == api::TypeCategory::Class) {
        if (luaType == LUA_TNIL)
            return Variant(InstanceRef{});
        InstanceRef instance = toInstance(L, idx);
        if (!instance || !instance->isA(name))
            return std::nullopt;
        return Variant(std::move(instance));
    }

// Discord: prostone_hel - leakd.fr
    if (name == "bool") {
        if (luaType == LUA_TBOOLEAN)
            return Variant(lua_toboolean(L, idx) != 0);
        return std::nullopt;
    }
    if (name == "int" || name == "int64" || name == "float" || name == "double") {
        int ok = 0;
        double v = lua_tonumberx(L, idx, &ok);
        if (!ok)
            return std::nullopt;
        if (name == "float")
            v = double(float(v));
        else if (name == "int")
            v = double(toInt32(v));
        else if (name == "int64") {
            constexpr double kEdge = 9223372036854775808.0;
            v = !(v >= -kEdge && v <= kEdge) ? 0.0 : v == kEdge ? -kEdge : std::round(v) + 0.0;
        }
        return Variant(v);
    }
    if (name == "string" || name == "BinaryString" || name == "ProtectedString" || name == "SharedString" ||
        name == "ContentId") {
        if (luaType == LUA_TSTRING)
            return Variant(std::string(stringAt(L, idx)));
        if (luaType == LUA_TNUMBER)
            return Variant(formatNumber(lua_tonumber(L, idx)));
        if (name == "ContentId" && lua_userdatatag(L, idx) == kTagContent)
            return Variant(contentAt(L, idx).uri);
        return std::nullopt;
    }
    if (name == "Content") {
        if (lua_userdatatag(L, idx) == kTagContent)
            return Variant(contentAt(L, idx));
        if (luaType == LUA_TSTRING) {
            std::string uri(stringAt(L, idx));
            Content c;
            c.sourceType = uri.empty() ? 0 : 1;
            c.uri = std::move(uri);
            return Variant(std::move(c));
        }
        return std::nullopt;
    }

    std::optional<Variant> value = toVariant(L, idx);
    if (name == "Variant" || name == "Tuple")
        return value;
    if (!value)
        return std::nullopt;
    auto is = [&value](auto* tag) { return std::holds_alternative<std::remove_pointer_t<decltype(tag)>>(*value); };
#define RBX_EXPECT(typeName, T) \
    if (name == typeName) \
        return is(static_cast<T*>(nullptr)) ? value : std::nullopt
    RBX_EXPECT("Vector3", Vector3);
    RBX_EXPECT("Vector2", Vector2);
    RBX_EXPECT("CFrame", CFrame);
    RBX_EXPECT("CoordinateFrame", CFrame);
    RBX_EXPECT("OptionalCoordinateFrame", CFrame);
    RBX_EXPECT("Color3", Color3);
    RBX_EXPECT("Color3uint8", Color3);
    RBX_EXPECT("UDim", UDim);
    RBX_EXPECT("UDim2", UDim2);
    RBX_EXPECT("BrickColor", BrickColor);
    RBX_EXPECT("Rect", Rect);
    RBX_EXPECT("NumberRange", NumberRange);
    RBX_EXPECT("NumberSequence", NumberSequence);
    RBX_EXPECT("ColorSequence", ColorSequence);
    RBX_EXPECT("Font", Font);
    RBX_EXPECT("PhysicalProperties", PhysicalProperties);
    RBX_EXPECT("Vector3int16", Vector3int16);
    RBX_EXPECT("Vector2int16", Vector2int16);
    RBX_EXPECT("Ray", Ray);
    RBX_EXPECT("Region3", Region3);
    RBX_EXPECT("Region3int16", Region3int16);
    RBX_EXPECT("Faces", Faces);
    RBX_EXPECT("Axes", Axes);
    RBX_EXPECT("DateTime", DateTime);
    RBX_EXPECT("TweenInfo", TweenInfo);
#undef RBX_EXPECT
    return std::nullopt;
}

// by LeakD - leakd.fr
namespace {

std::string join(std::initializer_list<std::string> parts, const char* separator) {
    std::string out;
    for (const std::string& part : parts) {
        if (!out.empty())
            out += separator;
        out += part;
    }
    return out;
}
std::string vec3Text(const Vector3& v) { return formatNumber(v.x) + ", " + formatNumber(v.y) + ", " + formatNumber(v.z); }
std::string cframeText(const CFrame& c) {
    std::string out = fmt9(c.position.x) + ", " + fmt9(c.position.y) + ", " + fmt9(c.position.z);
    for (float f : c.r)
        out += ", " + fmt9(f);
    return out;
}
std::string udimText(const UDim& u) { return fmt9(u.scale) + ", " + std::to_string(u.offset); }
std::string keypointText(const NumberSequenceKeypoint& k) {
    return fmtC(k.time) + " " + fmtC(k.value) + " " + fmtC(k.envelope) + " ";
}
std::string keypointText(const ColorSequenceKeypoint& k) {
    return fmtC(k.time) + " " + fmtC(k.value.r) + " " + fmtC(k.value.g) + " " + fmtC(k.value.b) + " 0 ";
}
std::string enumName(const char* type, int value) {
    const api::Enum* e = api::findEnum(type);
    const api::EnumItem* item = e ? e->byValue(value) : nullptr;
    return item ? item->name : std::to_string(value);
}
std::string bitNames(uint8_t bits, std::initializer_list<const char*> names) {
    std::string out;
    int i = 0;
    for (const char* name : names) {
        if (bits >> i++ & 1) {
            if (!out.empty())
                out += ", ";
            out += name;
        }
    }
    return out;
}
std::string int16Text(const Vector3int16& v) {
    return std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z);
}

// leakd.fr
struct ToString {
    std::string operator()(std::monostate) const { return "nil"; }
    std::string operator()(bool b) const { return b ? "true" : "false"; }
    std::string operator()(double d) const { return formatNumber(d); }
    std::string operator()(const std::string& s) const { return s; }
    std::string operator()(const Vector3& v) const { return vec3Text(v); }
    std::string operator()(const Vector2& v) const { return fmt9(v.x) + ", " + fmt9(v.y); }
    std::string operator()(const CFrame& c) const { return cframeText(c); }
    std::string operator()(const Color3& c) const { return fmtC(c.r) + ", " + fmtC(c.g) + ", " + fmtC(c.b); }
    std::string operator()(const UDim& u) const { return udimText(u); }
    std::string operator()(const UDim2& u) const { return "{" + udimText(u.x) + "}, {" + udimText(u.y) + "}"; }
    std::string operator()(const EnumValue& e) const {
        return e.type && e.item ? std::string("Enum.") + e.type->name + "." + e.item->name : "nil";
    }
    std::string operator()(const InstanceRef& i) const { return i ? i->name : "nil"; }
    std::string operator()(const InstanceHandle& h) const { return (*this)(h.instance.lock()); }
    std::string operator()(const BrickColor& b) const { return brickColorName(b.number); }
    std::string operator()(const Rect& r) const {
        return join({fmt9(r.min.x), fmt9(r.min.y), fmt9(r.max.x), fmt9(r.max.y)}, ", ");
    }
    std::string operator()(const NumberRange& r) const { return fmtC(r.min) + " " + fmtC(r.max) + " "; }
    std::string operator()(const NumberSequence& s) const {
        std::string out;
        for (const auto& k : s.keypoints)
            out += keypointText(k);
        return out;
    }
    std::string operator()(const ColorSequence& s) const {
        std::string out;
        for (const auto& k : s.keypoints)
            out += keypointText(k);
        return out;
    }
    std::string operator()(const NumberSequenceKeypoint& k) const { return keypointText(k); }
    std::string operator()(const ColorSequenceKeypoint& k) const { return keypointText(k); }
    std::string operator()(const Font& f) const {
        return "Font { Family = " + f.family + ", Weight = " + enumName("FontWeight", f.weight) +
               ", Style = " + enumName("FontStyle", f.style) + " }";
    }
    std::string operator()(const PhysicalProperties& p) const {
        if (p.density == 0)
            return "default";
        return join({fmt9(p.density), fmt9(p.friction), fmt9(p.elasticity), fmt9(p.frictionWeight),
                        fmt9(p.elasticityWeight), fmt9(p.acousticAbsorption)},
            ", ");
    }
    std::string operator()(const Vector3int16& v) const { return int16Text(v); }
    std::string operator()(const Vector2int16& v) const { return std::to_string(v.x) + ", " + std::to_string(v.y); }
    std::string operator()(const Ray& r) const {
        auto text = [](const Vector3& v) { return fmt9(v.x) + ", " + fmt9(v.y) + ", " + fmt9(v.z); };
        return "{" + text(r.origin) + "}, {" + text(r.direction) + "}";
    }
    std::string operator()(const Region3& r) const {
        return cframeText(r.cframe) + "; " + fmt9(r.size.x) + ", " + fmt9(r.size.y) + ", " + fmt9(r.size.z);
    }
    std::string operator()(const Region3int16& r) const { return int16Text(r.min) + "; " + int16Text(r.max); }
    std::string operator()(const Faces& f) const {
        return bitNames(f.bits, {"Right", "Top", "Back", "Left", "Bottom", "Front"});
    }
    std::string operator()(const Axes& a) const { return bitNames(a.bits, {"X", "Y", "Z"}); }
    std::string operator()(const DateTime& d) const { return std::to_string(d.millis); }
    std::string operator()(const TweenInfo& t) const {
        return "Time:" + fmtC(t.time) + " DelayTime:" + fmtC(t.delayTime) + " RepeatCount:" + std::to_string(t.repeatCount) +
               " Reverses:" + (t.reverses ? "True" : "False") +
               " EasingDirection:" + enumName("EasingDirection", t.easingDirection) +
               " EasingStyle:" + enumName("EasingStyle", t.easingStyle);
    }
    std::string operator()(const Content& c) const {
        if (c.sourceType == 1)
            return "Content{SourceType=Uri, Uri=" + c.uri + "}";
        if (c.sourceType == 2 && c.object)
            return "Content{SourceType=Object, Object=" + std::string(c.object->cls->name) + "}";
        return "Content{SourceType=" + enumName("ContentSourceType", c.sourceType) + "}";
    }
};

// by Prostone
}

std::string toString(const Variant& v) { return std::visit(ToString{}, v); }

}
