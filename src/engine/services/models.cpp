// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/assets.h"

#include "api/serialization.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <unordered_map>

namespace rbx::assets {
namespace {

using model::Document;
using model::Type;
using model::Value;

struct Alias {
    const char* cls;
    const char* file;
    const char* script;
};
constexpr Alias kAliases[] = {
    {"BasePart", "size", "Size"},
    {"BasePart", "Color3uint8", "Color"},
    {"BasePart", "MaterialVariantSerialized", "MaterialVariant"},
    {"Part", "shape", "Shape"},
    {"FormFactorPart", "formFactorRaw", "FormFactor"},
    {"TrussPart", "style", "Style"},
    {"TriangleMeshPart", "FluidFidelityInternal", "FluidFidelity"},
    {"Model", "WorldPivotData", "WorldPivot"},
    {"Humanoid", "Health_XML", "Health"},
    {"Fire", "heat_xml", "Heat"},
    {"Fire", "size_xml", "Size"},
    {"Smoke", "opacity_xml", "Opacity"},
    {"Smoke", "riseVelocity_xml", "RiseVelocity"},
    {"Smoke", "size_xml", "Size"},
    {"BallSocketConstraint", "MaxFrictionTorqueXml", "MaxFrictionTorque"},
    {"WeldConstraint", "Part0Internal", "Part0"},
    {"WeldConstraint", "Part1Internal", "Part1"},
    {"DoubleConstrainedValue", "value", "Value"},
    {"IntConstrainedValue", "value", "Value"},
    {"MaterialService", "Use2022MaterialsXml", "Use2022Materials"},
    {"PackageLink", "PackageIdSerialize", "PackageId"},
};

// LeakD Env Logger
const char* scriptName(const api::Class& cls, std::string_view file) {
    for (const Alias& alias : kAliases)
        if (file == alias.file && cls.isA(alias.cls))
            return alias.script;
    return nullptr;
}

const char* fileName(const api::Class& cls, std::string_view script) {
    for (const Alias& alias : kAliases)
        if (script == alias.script && cls.isA(alias.cls))
            return alias.file;
    return nullptr;
}

template <class Keypoint>
bool ordered(const std::vector<Keypoint>& keypoints) {
    if (keypoints.size() < 2 || keypoints.size() > 20)
        return false;
    for (size_t i = 1; i < keypoints.size(); ++i)
        if (!(keypoints[i].time >= keypoints[i - 1].time))
            return false;
    return true;
}

bool realFont(const Font& font) {
    return api::findEnum("FontWeight")->byValue(font.weight) && api::findEnum("FontStyle")->byValue(font.style);
}

bool possible(const Variant& v) {
    if (const NumberSequence* s = std::get_if<NumberSequence>(&v))
        return ordered(s->keypoints);
    if (const ColorSequence* s = std::get_if<ColorSequence>(&v))
        return ordered(s->keypoints);
    const Font* font = std::get_if<Font>(&v);
    return !font || realFont(*font);
}

bool isAttributeName(std::string_view name) {
    return !name.empty() && name.size() <= 100 && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == '/';
    });
}

std::optional<Variant> toProperty(const Value& v, const api::ValueType& type) {
    std::string_view name = type.name;
    if (name.ends_with('?'))
        name.remove_suffix(1);
    if (type.category == api::TypeCategory::Enum) {
        const api::Enum* e = v.type == Type::Enum ? api::findEnum(name) : nullptr;
        const api::EnumItem* item = e && v.number <= INT32_MAX ? e->byValue(int(v.number)) : nullptr;
        return item ? std::optional<Variant>(EnumValue{e, item}) : std::nullopt;
    }
    if (!possible(v.data))
        return std::nullopt;
    const std::string* text = std::get_if<std::string>(&v.data);
    switch (v.type) {
    case Type::Bool: return name == "bool" ? std::optional(v.data) : std::nullopt;
    case Type::Int32:
        if (name == "BrickColor")
            return BrickColor{uint16_t(v.number < 0 || v.number > 0xFFFF ? 0 : v.number)};
        [[fallthrough]];
    case Type::Int64: return name == "int" || name == "int64" ? std::optional<Variant>(double(v.number)) : std::nullopt;
    case Type::Float32:
    case Type::Float64: {
        const double* d = std::get_if<double>(&v.data);
        if (d && name == "float")
            return double(float(*d));
        return d && name == "double" ? std::optional<Variant>(*d) : std::nullopt;
    }
    case Type::String:
    case Type::SharedString:
        if (!text)
            return std::nullopt;
        if (name == "Content")
            return Content{text->empty() ? 0 : 1, *text};
        return name == "string" || name == "ContentId" || name == "BinaryString" || name == "ProtectedString" || name == "SharedString"
                   ? std::optional<Variant>(*text)
                   : std::nullopt;
    case Type::Content: {
        const Content* content = std::get_if<Content>(&v.data);
        if (!content || content->sourceType == 2)
            return std::nullopt;
        if (name == "ContentId")
            return content->uri;
        return name == "Content" ? std::optional<Variant>(*content) : std::nullopt;
    }
    case Type::Color3:
    case Type::Color3uint8: return name == "Color3" || name == "Color3uint8" ? std::optional(v.data) : std::nullopt;
    case Type::OptionalCFrame:
        if (v.data.index() == 0)
            return std::nullopt;
        [[fallthrough]];
    case Type::CFrame: return name == "CFrame" ? std::optional(v.data) : std::nullopt;
    case Type::PhysicalProperties: return name == "PhysicalProperties" ? std::optional(v.data) : std::nullopt;
    case Type::NumberSequence: return name == "NumberSequence" ? std::optional(v.data) : std::nullopt;
    case Type::ColorSequence: return name == "ColorSequence" ? std::optional(v.data) : std::nullopt;
    case Type::Font: return name == "Font" ? std::optional(v.data) : std::nullopt;
    case Type::UDim: return name == "UDim" ? std::optional(v.data) : std::nullopt;
    case Type::UDim2: return name == "UDim2" ? std::optional(v.data) : std::nullopt;
    case Type::Ray: return name == "Ray" ? std::optional(v.data) : std::nullopt;
    case Type::Faces: return name == "Faces" ? std::optional(v.data) : std::nullopt;
    case Type::Axes: return name == "Axes" ? std::optional(v.data) : std::nullopt;
    case Type::BrickColor: return name == "BrickColor" ? std::optional(v.data) : std::nullopt;
    case Type::Vector2: return name == "Vector2" ? std::optional(v.data) : std::nullopt;
    case Type::Vector3: return name == "Vector3" ? std::optional(v.data) : std::nullopt;
    case Type::Vector3int16: return name == "Vector3int16" ? std::optional(v.data) : std::nullopt;
    case Type::NumberRange: return name == "NumberRange" ? std::optional(v.data) : std::nullopt;
    case Type::Rect: return name == "Rect" ? std::optional(v.data) : std::nullopt;
    default: return std::nullopt;
    }
}

// by LeakD
struct Kind {
    Type operator()(bool) { return Type::Bool; }
    Type operator()(const Vector3&) { return Type::Vector3; }
    Type operator()(const Vector2&) { return Type::Vector2; }
    Type operator()(const Vector3int16&) { return Type::Vector3int16; }
    Type operator()(const UDim&) { return Type::UDim; }
    Type operator()(const UDim2&) { return Type::UDim2; }
    Type operator()(const BrickColor&) { return Type::BrickColor; }
    Type operator()(const Rect&) { return Type::Rect; }
    Type operator()(const NumberRange&) { return Type::NumberRange; }
    Type operator()(const NumberSequence&) { return Type::NumberSequence; }
    Type operator()(const ColorSequence&) { return Type::ColorSequence; }
    Type operator()(const Font&) { return Type::Font; }
    Type operator()(const PhysicalProperties&) { return Type::PhysicalProperties; }
    Type operator()(const Ray&) { return Type::Ray; }
    Type operator()(const Faces&) { return Type::Faces; }
    Type operator()(const Axes&) { return Type::Axes; }
    template <class Other>
    Type operator()(const Other&) { return Type::None; }
};

Value toFile(const Variant& v, const api::ValueType& type, const std::unordered_map<const Instance*, int32_t>& items) {
    std::string_view name = type.name;
    auto whole = [](double d, double limit) {
        return d != d ? int64_t(0) : d >= limit ? int64_t(limit - 1) : d < -limit ? int64_t(-limit) : int64_t(d);
    };
    if (type.category == api::TypeCategory::Class) {
        const InstanceRef* ref = std::get_if<InstanceRef>(&v);
        auto it = ref && *ref ? items.find(ref->get()) : items.end();
        return {Type::Referent, {}, it == items.end() ? -1 : it->second};
    }
    if (const EnumValue* e = std::get_if<EnumValue>(&v))
        return e->item ? Value{Type::Enum, {}, e->item->value} : Value{};
    if (const double* d = std::get_if<double>(&v)) {
        if (name == "int")
            return {Type::Int32, {}, whole(*d, 2147483648.0)};
        if (name == "int64")
            return {Type::Int64, {}, *d >= 9223372036854775807.0 ? INT64_MAX : whole(*d, 9223372036854775808.0)};
        return {name == "double" ? Type::Float64 : Type::Float32, v, 0};
    }
    if (std::holds_alternative<std::string>(v))
        return {name == "SharedString" || name == "NetAssetRef" ? Type::SharedString : Type::String, v, 0};
    if (std::holds_alternative<CFrame>(v))
        return {name == "OptionalCoordinateFrame" ? Type::OptionalCFrame : Type::CFrame, v, 0};
    if (std::holds_alternative<Color3>(v))
        return {name == "Color3uint8" ? Type::Color3uint8 : Type::Color3, v, 0};
    if (std::holds_alternative<Content>(v))
        return {Type::Content, v, -1};
    if (v.index() == 0)
        return name == "PhysicalProperties"        ? Value{Type::PhysicalProperties}
               : name == "OptionalCoordinateFrame" ? Value{Type::OptionalCFrame}
                                                   : Value{};
    return {std::visit(Kind{}, v), v, 0};
}

// Discord: prostone_hel - leakd.fr
bool inFiles(const api::Class& cls) {
    if (!(cls.flags & api::kNotCreatable) || (cls.flags & api::kService))
        return true;
    for (const char* name : {"Terrain", "PackageLink", "StarterPlayerScripts", "StarterCharacterScripts", "ChatWindowConfiguration",
             "ChatInputBarConfiguration", "ChannelTabsConfiguration", "BubbleChatConfiguration"})
        if (std::string_view(cls.name) == name)
            return true;
    return false;
}

template <class Write>
void quietly(lua_State* L, Write write) {
    int top = lua_gettop(L);
    try {
        write();
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception&) {
        lua_settop(L, top);
    }
}

void loadProperty(lua_State* L, const InstanceRef& inst, const std::string& name, const Value& value) {
    const std::string* text = std::get_if<std::string>(&value.data);
    if (name == "Name") {
        if (text)
            setProperty(L, inst, "Name", *text);
        return;
    }
    if (name == "Tags") {
        inst->tags = model::readTags(text ? std::string_view(*text) : std::string_view());
        inst->tags.resize(std::min<size_t>(inst->tags.size(), 10'000));
        std::sort(inst->tags.begin(), inst->tags.end());
        return;
    }
    if (name == "AttributesSerialize") {
        model::Attributes attributes;
        if (text)
            model::readAttributes(*text, attributes);
        for (auto& [key, v] : attributes)
            if (isAttributeName(key) && possible(v))
                inst->attributes[key] = std::move(v);
        return;
    }
    const api::Member* written = inst->cls->findMember(name);
    if (!written || !api::isLoaded(*written) || name == "Parent")
        return;
    const char* known = scriptName(*inst->cls, name);
    const std::string key = known ? known : name;
    const api::Member* member = inst->cls->findMember(key);
    if (!member || member->kind != api::MemberKind::Property)
        return;
    std::optional<Variant> v = toProperty(value, member->type);
    if (!v)
        return;
    quietly(L, [&] {
        const bool part = inst->isA("BasePart");
        if (part && key == "CFrame") {
            services::storeCFrame(L, inst, std::get<CFrame>(*v));
        } else {
            services::writeProperty(L, inst, key, *v);
        }
    });
}

// by LeakD - leakd.fr
}

std::vector<InstanceRef> load(lua_State* L, const Document& document) {
    Env& env = envOf(L);
    std::unordered_map<uint32_t, const api::Class*> classes;
    std::vector<InstanceRef> made(document.items.size());
    size_t count = 0;
    for (int32_t index : document.order) {
        const model::Item& item = document.items[index];
        auto [it, first] = classes.try_emplace(item.className, nullptr);
        if (first)
            if (const api::Class* cls = api::findClass(document.names[item.className]); cls && inFiles(*cls))
                it->second = cls;
        if (!it->second)
            continue;
        if (env.instanceCount > 500'000 || (++count % 256 == 0 && !fitsMemory(L, env, 0)))
            raiseError(L, "not enough memory");
        made[index] = createInstance(env, *it->second);
    }
    for (bool references : {false, true}) {
        count = 0;
        for (int32_t index : document.order) {
            const InstanceRef& inst = made[index];
            if (!inst)
                continue;
            if (++count % 256 == 0 && !fitsMemory(L, env, 0))
                raiseError(L, "not enough memory");
            for (const model::Property& p : document.items[index].properties) {
                if ((p.value.type == Type::Referent) != references)
                    continue;
                const std::string& name = document.names[p.name];
                if (!references) {
                    loadProperty(L, inst, name, p.value);
                    continue;
                }
                const char* known = scriptName(*inst->cls, name);
                const api::Member* written = inst->cls->findMember(name);
                const api::Member* member = written && api::isLoaded(*written) ? inst->cls->findMember(known ? known : name) : nullptr;
                const InstanceRef target = p.value.number >= 0 ? made[size_t(p.value.number)] : nullptr;
                if (member && member->kind == api::MemberKind::Property && member->type.category == api::TypeCategory::Class &&
                    std::string_view(member->name) != "Parent" && target) {
                    std::string_view wanted = member->type.name;
                    if (wanted.ends_with('?'))
                        wanted.remove_suffix(1);
                    if (target->isA(wanted))
                        quietly(L, [&] { setProperty(L, inst, member->name, target); });
                }
            }
        }
    }
    std::vector<InstanceRef> roots;
    for (int32_t index : document.order) {
        const InstanceRef& inst = made[index];
        int32_t parent = document.items[index].parent;
        if (!inst)
            continue;
        if (parent < 0)
            roots.push_back(inst);
        else if (made[parent])
            setParent(nullptr, inst, made[parent]);
    }
    return roots;
}

// leakd.fr
bool save(const std::vector<InstanceRef>& roots, const SaveOptions& options, Document& out) {
    out = {};
    size_t used = 0;
    auto charge = [&](size_t bytes) { return (used += bytes) <= options.memory; };

    std::vector<InstanceRef> kept;
    std::unordered_map<const Instance*, int32_t> items;
    std::vector<std::pair<InstanceRef, int32_t>> stack;
    for (auto it = roots.rbegin(); it != roots.rend(); ++it)
        stack.emplace_back(*it, -1);
    while (!stack.empty()) {
        auto [inst, parent] = std::move(stack.back());
        stack.pop_back();
        if (!inst || items.count(inst.get()) || !(options.keep ? options.keep(*inst) : inst->archivable))
            continue;
        if (!charge(sizeof(model::Item) + 128))
            return false;
        int32_t index = int32_t(out.items.size());
        items.emplace(inst.get(), index);
        model::Item item{out.intern(inst->cls->name)};
        item.parent = parent;
        item.service = (inst->cls->flags & api::kService) != 0;
        out.items.push_back(std::move(item));
        out.order.push_back(index);
        kept.push_back(inst);
        for (auto it = inst->children.rbegin(); it != inst->children.rend(); ++it)
            stack.emplace_back(*it, index);
    }

    for (size_t i = 0; i < kept.size(); ++i) {
        const InstanceRef& inst = kept[i];
        const api::Class& cls = *inst->cls;
        std::vector<model::Property>& properties = out.items[i].properties;
        bool fits = true;
        auto add = [&](const char* name, Value value) {
            if (value.type == Type::None)
                return;
            const std::string* text = std::get_if<std::string>(&value.data);
            fits = fits && charge(2 * sizeof(model::Property) + (text ? text->size() : 0));
            if (fits)
                properties.push_back({out.intern(name), std::move(value)});
        };
        auto addMember = [&](const char* script) {
            const char* alias = fileName(cls, script);
            const api::Member* member = cls.findMember(alias ? alias : script);
            if (member && std::string_view(script) != "Name")
                add(member->name, toFile(services::readProperty(inst, script), member->type, items));
        };
        add("Name", {Type::String, inst->name, 0});
        if (options.defaults || !inst->attributes.empty())
            add("AttributesSerialize", {Type::String, model::writeAttributes(inst->attributes), 0});
        if (options.defaults || !inst->tags.empty())
            add("Tags", {Type::String, model::writeTags(inst->tags), 0});
        if (options.defaults) {
            for (const api::Class* c = &cls; c && fits; c = c->super)
                for (const api::Member& member : c->ownMembers()) {
                    if (!api::isSaved(member) || cls.findMember(member.name) != &member)
                        continue;
                    std::string_view name = member.name;
                    if (name == "Name" || name == "Tags" || name == "AttributesSerialize" || name == "Parent")
                        continue;
                    const char* script = scriptName(cls, name);
                    if (!script && (member.flags & api::kNotScriptable) && !inst->properties.count(member.name))
                        continue;
                    addMember(script ? script : member.name);
                }
        } else {
            for (const auto& [name, value] : inst->properties) {
                const api::Member* member = cls.findMember(name);
                if (!member || member->kind != api::MemberKind::Property)
                    continue;
                const char* alias = fileName(cls, name);
                const api::Member* written = alias ? cls.findMember(alias) : member;
                if (written && (api::isSaved(*written) || (api::isLoaded(*written) && name != "BrickColor" && name != "CornerRadius")))
                    addMember(member->name);
            }
        }
        if (!fits)
            return false;
    }
    return true;
}

// by Prostone
}
