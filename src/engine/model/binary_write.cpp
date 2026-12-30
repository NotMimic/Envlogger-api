// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/model/detail.h"

#include <algorithm>
#include <map>

namespace rbx::model {
namespace {

using namespace detail;

uint32_t zigzag(int32_t v) { return uint32_t(v) << 1 ^ uint32_t(v >> 31); }
uint64_t zigzag(int64_t v) { return uint64_t(v) << 1 ^ uint64_t(v >> 63); }

template <class T>
void weave(std::string& out, const std::vector<T>& values) {
    for (size_t column = 0; column < sizeof(T); ++column)
        for (T v : values)
            out += char(v >> 8 * (sizeof(T) - 1 - column));
}

void weaveReferents(std::string& out, const std::vector<int32_t>& values) {
    std::vector<uint32_t> steps;
    uint32_t last = 0;
    for (int32_t v : values) {
        steps.push_back(zigzag(int32_t(uint32_t(v) - last)));
        last = uint32_t(v);
    }
    weave(out, steps);
}

const Value kNothing;

class Column {
public:
    Column(Type type, std::vector<const Value*> values) : type_(type), values_(std::move(values)) {
        for (const Value*& v : values_)
            if (!v || v->type != type_)
                v = &kNothing;
    }

    void write(std::string& out, const std::vector<int32_t>& referentOf, const std::unordered_map<std::string_view, uint32_t>& shared) const {
        out += char(type_);
        switch (type_) {
        case Type::Bool:
            each<bool>([&](bool v) { out += char(v); });
            break;
        case Type::Int32: integers(out, [](int64_t v) { return zigzag(int32_t(v)); }); break;
        case Type::Enum: integers(out, [](int64_t v) { return uint32_t(v); }); break;
        case Type::Int64:
        case Type::SecurityCapabilities: integers(out, [](int64_t v) { return zigzag(v); }); break;
        case Type::Referent: {
            std::vector<int32_t> refs;
            for (const Value* v : values_)
                refs.push_back(target(*v, referentOf));
            weaveReferents(out, refs);
            break;
        }
        case Type::Float32: floats<double>(out, {[](const double& v) { return float(v); }}); break;
        case Type::Float64:
            each<double>([&](double v) { put(out, v); });
            break;
        case Type::UDim:
            floats<rbx::UDim>(out, {[](const rbx::UDim& v) { return v.scale; }});
            offsets<rbx::UDim>(out, {[](const rbx::UDim& v) { return v.offset; }});
            break;
        case Type::UDim2:
            floats<rbx::UDim2>(out, {[](const rbx::UDim2& v) { return v.x.scale; }, [](const rbx::UDim2& v) { return v.y.scale; }});
            offsets<rbx::UDim2>(out, {[](const rbx::UDim2& v) { return v.x.offset; }, [](const rbx::UDim2& v) { return v.y.offset; }});
            break;
        case Type::Ray:
            each<rbx::Ray>([&](const rbx::Ray& v) {
                for (float f : {v.origin.x, v.origin.y, v.origin.z, v.direction.x, v.direction.y, v.direction.z})
                    put(out, f);
            });
            break;
        case Type::Faces:
            each<rbx::Faces>([&](rbx::Faces v) { out += char(v.bits); });
            break;
        case Type::Axes:
            each<rbx::Axes>([&](rbx::Axes v) { out += char(v.bits); });
            break;
        case Type::BrickColor: {
            std::vector<uint32_t> numbers;
            each<rbx::BrickColor>([&](rbx::BrickColor v) { numbers.push_back(v.number); });
            weave(out, numbers);
            break;
        }
        case Type::Color3:
            floats<rbx::Color3>(out, {[](const rbx::Color3& v) { return v.r; }, [](const rbx::Color3& v) { return v.g; },
                                         [](const rbx::Color3& v) { return v.b; }});
            break;
        case Type::Vector2:
            floats<rbx::Vector2>(out, {[](const rbx::Vector2& v) { return v.x; }, [](const rbx::Vector2& v) { return v.y; }});
            break;
        case Type::Vector3:
            floats<rbx::Vector3>(out, {[](const rbx::Vector3& v) { return v.x; }, [](const rbx::Vector3& v) { return v.y; },
                                          [](const rbx::Vector3& v) { return v.z; }});
            break;
        case Type::Rect:
            floats<rbx::Rect>(out, {[](const rbx::Rect& v) { return v.min.x; }, [](const rbx::Rect& v) { return v.min.y; },
                                       [](const rbx::Rect& v) { return v.max.x; }, [](const rbx::Rect& v) { return v.max.y; }});
            break;
        case Type::CFrame: frames(out); break;
        case Type::OptionalCFrame:
            out += char(Type::CFrame);
            frames(out);
            out += char(Type::Bool);
            for (const Value* v : values_)
                out += char(std::holds_alternative<rbx::CFrame>(v->data));
            break;
        case Type::Vector3int16:
            each<rbx::Vector3int16>([&](rbx::Vector3int16 v) {
                put(out, v.x);
                put(out, v.y);
                put(out, v.z);
            });
            break;
        case Type::NumberSequence:
            each<rbx::NumberSequence>([&](const rbx::NumberSequence& v) {
                put(out, uint32_t(v.keypoints.size()));
                for (const NumberSequenceKeypoint& k : v.keypoints)
                    for (float f : {k.time, k.value, k.envelope})
                        put(out, f);
            });
            break;
        case Type::ColorSequence:
            each<rbx::ColorSequence>([&](const rbx::ColorSequence& v) {
                put(out, uint32_t(v.keypoints.size()));
                for (const ColorSequenceKeypoint& k : v.keypoints)
                    for (float f : {k.time, k.value.r, k.value.g, k.value.b, 0.0f})
                        put(out, f);
            });
            break;
        case Type::NumberRange:
            each<rbx::NumberRange>([&](rbx::NumberRange v) {
                put(out, v.min);
                put(out, v.max);
            });
            break;
        case Type::PhysicalProperties:
            for (const Value* v : values_) {
                const auto* p = std::get_if<rbx::PhysicalProperties>(&v->data);
                out += p ? '\3' : '\2';
                if (p)
                    for (float f : {p->density, p->friction, p->elasticity, p->frictionWeight, p->elasticityWeight, p->acousticAbsorption})
                        put(out, f);
            }
            break;
        case Type::Color3uint8:
            for (float rbx::Color3::*part : {&rbx::Color3::r, &rbx::Color3::g, &rbx::Color3::b})
                each<rbx::Color3>([&](const rbx::Color3& v) { out += char(channel(v.*part)); });
            break;
        case Type::SharedString: {
            std::vector<uint32_t> indices;
            each<std::string>([&](const std::string& v) { indices.push_back(shared.at(v)); });
            weave(out, indices);
            break;
        }
        case Type::UniqueId:
            for (size_t k = 0; k < 16; ++k)
                each<std::string>([&](const std::string& v) { out += k < v.size() ? v[k] : '\0'; });
            break;
        case Type::Font:
            each<rbx::Font>([&](const rbx::Font& v) {
                putString(out, v.family);
                put(out, v.weight);
                out += char(v.style);
                putString(out, {});
            });
            break;
        case Type::Content: {
            std::vector<uint32_t> kinds;
            std::string uris;
            std::vector<int32_t> objects;
            uint32_t uriCount = 0;
            for (const Value* v : values_) {
                const auto* c = std::get_if<rbx::Content>(&v->data);
                int32_t object = target(*v, referentOf);
                bool uri = c && c->sourceType == 1, instance = c && c->sourceType == 2 && object >= 0;
                kinds.push_back(zigzag(uri ? 1 : instance ? 2 : 0));
                if (uri) {
                    ++uriCount;
                    putString(uris, c->uri);
                } else if (instance) {
                    objects.push_back(object);
                }
            }
            weave(out, kinds);
            put(out, uriCount);
            out += uris;
            put(out, uint32_t(objects.size()));
            weaveReferents(out, objects);
            put(out, uint32_t(0));
            break;
        }
        case Type::AssetContentMap: {
            static const std::string empty("\2\0\0\0\0\0\0\0\0", 9);
            for (const Value* v : values_) {
                const auto* bytes = std::get_if<std::string>(&v->data);
                out += bytes ? *bytes : empty;
            }
            break;
        }
        default:
            each<std::string>([&](const std::string& v) { putString(out, v); });
        }
    }

// by LeakD - leakd.fr
private:
    static uint8_t channel(float v) { return uint8_t(std::min(std::max(v, 0.0f), 1.0f) * 255.0f + 0.5f); }

    static int32_t target(const Value& v, const std::vector<int32_t>& referentOf) {
        bool points = v.type == Type::Referent || v.type == Type::Content;
        return points && v.number >= 0 && size_t(v.number) < referentOf.size() ? referentOf[size_t(v.number)] : -1;
    }

    template <class T, class Use>
    void each(Use use) const {
        static const T none{};
        for (const Value* v : values_) {
            const T* held = std::get_if<T>(&v->data);
            use(held ? *held : none);
        }
    }

    template <class Use>
    void integers(std::string& out, Use use) const {
        std::vector<decltype(use(int64_t()))> v;
        for (const Value* value : values_)
            v.push_back(use(value->number));
        weave(out, v);
    }

    template <class T>
    void floats(std::string& out, std::initializer_list<float (*)(const T&)> parts) const {
        for (auto part : parts) {
            std::vector<uint32_t> bits;
            each<T>([&](const T& v) { bits.push_back(std::rotl(std::bit_cast<uint32_t>(part(v)), 1)); });
            weave(out, bits);
        }
    }

    template <class T>
    void offsets(std::string& out, std::initializer_list<int32_t (*)(const T&)> parts) const {
        for (auto part : parts) {
            std::vector<uint32_t> bits;
            each<T>([&](const T& v) { bits.push_back(zigzag(part(v))); });
            weave(out, bits);
        }
    }

    void frames(std::string& out) const {
        each<rbx::CFrame>([&](const rbx::CFrame& v) {
            uint8_t id = rotationId(v.r);
            out += char(id);
            if (!id)
                for (float f : v.r)
                    put(out, f);
        });
        floats<rbx::CFrame>(out, {[](const rbx::CFrame& v) { return v.position.x; }, [](const rbx::CFrame& v) { return v.position.y; },
                                     [](const rbx::CFrame& v) { return v.position.z; }});
    }

// leakd.fr
    Type type_;
    std::vector<const Value*> values_;
};

void chunk(std::string& out, std::string_view name, std::string_view body, bool compress = true) {
    std::string packed = compress ? pack(body) : std::string();
    out += name;
    put(out, uint32_t(packed.size()));
    put(out, uint32_t(body.size()));
    put(out, uint32_t(0));
    out += packed.empty() ? body : std::string_view(packed);
}

}

std::string writeBinary(const Document& document, size_t maxSize) {
    const std::vector<Item>& items = document.items;
    std::vector<std::vector<int32_t>> children(items.size());
    std::vector<int32_t> roots;
    for (int32_t item : document.order)
        (items[item].parent < 0 ? roots : children[items[item].parent]).push_back(item);

    std::vector<int32_t> referentOf(items.size(), -1), written, parents, after;
    std::map<std::string, std::vector<int32_t>> classes;
    std::vector<std::pair<int32_t, size_t>> stack;
    for (int32_t root : roots) {
        stack.emplace_back(root, 0);
        while (!stack.empty()) {
            auto& [item, done] = stack.back();
            if (done == 0) {
                referentOf[item] = int32_t(written.size());
                written.push_back(item);
                classes[document.nameOf(items[item])].push_back(item);
            }
            if (done < children[item].size()) {
                int32_t next = children[item][done++];
                stack.emplace_back(next, 0);
                continue;
            }
            after.push_back(referentOf[item]);
            parents.push_back(items[item].parent < 0 ? -1 : referentOf[items[item].parent]);
            stack.pop_back();
        }
    }

// by Prostone
    std::string out("<roblox!\x89\xFF\r\n\x1A\n\0\0", 16);
    put(out, int32_t(classes.size()));
    put(out, int32_t(written.size()));
    out.append(8, '\0');

    std::string body;
    put(body, uint32_t(1));
    putString(body, "ExplicitAutoJoints");
    putString(body, "true");
    chunk(out, "META", body);

    std::unordered_map<std::string_view, uint32_t> shared;
    std::vector<std::string_view> strings;
    auto share = [&](std::string_view text) {
        if (shared.emplace(text, uint32_t(strings.size())).second)
            strings.push_back(text);
    };
    for (int32_t item : written)
        for (const Property& p : items[item].properties)
            if (p.value.type == Type::SharedString) {
                share({});
                if (const std::string* text = std::get_if<std::string>(&p.value.data))
                    share(*text);
            }
    if (!strings.empty()) {
        body.clear();
        put(body, uint32_t(0));
        put(body, uint32_t(strings.size()));
        for (std::string_view text : strings) {
            if (body.size() > maxSize)
                return {};
            body.append(16, '\0');
            putString(body, text);
        }
        chunk(out, "SSTR", body);
    }

    uint32_t id = 0;
    for (const auto& [name, members] : classes) {
        body.clear();
        put(body, id++);
        putString(body, name);
        bool service = items[members.front()].service;
        body += char(service);
        put(body, uint32_t(members.size()));
        std::vector<int32_t> refs;
        for (int32_t item : members)
            refs.push_back(referentOf[item]);
        weaveReferents(body, refs);
        if (service)
            body.append(members.size(), '\1');
        chunk(out, "INST", body);
    }

// made by Prostone - leakd.fr
    id = 0;
    for (const auto& [name, members] : classes) {
        std::map<std::string_view, std::pair<Type, std::vector<const Value*>>> columns;
        for (size_t i = 0; i < members.size(); ++i)
            for (const Property& p : items[members[i]].properties) {
                auto [it, added] = columns.try_emplace(document.names[p.name], p.value.type, std::vector<const Value*>());
                if (added)
                    it->second.second.resize(members.size());
                it->second.second[i] = &p.value;
            }
        for (auto& [property, column] : columns) {
            body.clear();
            put(body, id);
            putString(body, property);
            Column(column.first, std::move(column.second)).write(body, referentOf, shared);
            if (body.size() > maxSize || out.size() > maxSize)
                return {};
            chunk(out, "PROP", body);
        }
        ++id;
    }

    body.assign(1, '\0');
    put(body, uint32_t(after.size()));
    weaveReferents(body, after);
    weaveReferents(body, parents);
    chunk(out, "PRNT", body);
    chunk(out, std::string_view("END\0", 4), "</roblox>", false);
    return out.size() > maxSize ? std::string() : out;
}

}
