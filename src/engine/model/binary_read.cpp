// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/model/detail.h"

namespace rbx::model {
namespace {

using namespace detail;

uint32_t unzigzag(uint32_t v) { return v >> 1 ^ (0u - (v & 1)); }
uint64_t unzigzag(uint64_t v) { return v >> 1 ^ (0ull - (v & 1)); }

template <class T>
std::vector<T> woven(Input& in, size_t count) {
    std::string_view bytes = in.take(count, sizeof(T));
    std::vector<T> out(count);
    for (size_t column = 0; column < sizeof(T); ++column)
        for (size_t i = 0; i < count; ++i)
            out[i] = T(out[i] << 8 | uint8_t(bytes[column * count + i]));
    return out;
}

std::vector<int32_t> integers(Input& in, size_t count) {
    std::vector<uint32_t> raw = woven<uint32_t>(in, count);
    std::vector<int32_t> out(count);
    for (size_t i = 0; i < count; ++i)
        out[i] = int32_t(unzigzag(raw[i]));
    return out;
}

std::vector<float> floats(Input& in, size_t count) {
    std::vector<uint32_t> raw = woven<uint32_t>(in, count);
    std::vector<float> out(count);
    for (size_t i = 0; i < count; ++i)
        out[i] = std::bit_cast<float>(std::rotr(raw[i], 1));
    return out;
}

std::vector<int32_t> referents(Input& in, size_t count) {
    std::vector<uint32_t> raw = woven<uint32_t>(in, count);
    std::vector<int32_t> out(count);
    uint32_t last = 0;
    for (size_t i = 0; i < count; ++i) {
        last += unzigzag(raw[i]);
        out[i] = int32_t(last);
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
struct ClassEntry {
    uint32_t name;
    size_t first;
    size_t count;
};

class Reader {
public:
    Reader(const Limits& limits, Document& out) : limits_(limits), budget_(limits.memory), out_(out) {}

    void run(std::string_view file) {
        Input in(file);
        if (in.take(8) != "<roblox!" || in.take(6) != "\x89\xFF\r\n\x1A\n")
            throw Malformed("not a binary model file");
        if (in.number<uint16_t>() != 0)
            throw Malformed("unknown version of the format");
        in.take(16);
        for (;;) {
            std::string_view name = in.take(4);
            uint32_t packed = in.u32(), size = in.u32();
            in.take(4);
            std::string_view body = in.take(packed ? packed : size);
            if (name == std::string_view("END\0", 4))
                break;
            void (Reader::*parse)(Input&) = name == "META"   ? &Reader::meta
                                            : name == "SSTR" ? &Reader::sharedStrings
                                            : name == "INST" ? &Reader::instances
                                            : name == "PROP" ? &Reader::property
                                            : name == "PRNT" ? &Reader::parents
                                                             : nullptr;
            if (!parse)
                continue;
            size_t before = budget_.left();
            std::string plain;
            if (packed) {
                plain = unpack(body, size, budget_);
                body = plain;
                if (total_ += before - budget_.left(); total_ > limits_.memory)
                    throw Malformed("the contents are too large");
            }
            Input chunk(body);
            (this->*parse)(chunk);
        }
        checkTree(out_);
    }

// by LeakD - leakd.fr
private:
    void meta(Input& in) {
        for (uint32_t left = in.u32(); left; --left) {
            std::string_view key = in.string(), value = in.string();
            budget_.take(key.size() + value.size() + 64);
            out_.metadata.emplace_back(key, value);
        }
    }

    void sharedStrings(Input& in) {
        if (in.u32() != 0)
            throw Malformed("unknown version of the shared strings");
        for (uint32_t left = in.u32(); left; --left) {
            in.take(16);
            std::string_view text = in.string();
            budget_.take(text.size() + 32);
            shared_.emplace_back(text);
        }
    }

    void instances(Input& in) {
        uint32_t id = in.u32();
        std::string_view name = in.string();
        bool service = in.byte() != 0;
        size_t count = in.u32();
        budget_.take(name.size() + 128);
        std::vector<int32_t> refs = referents(in, count);
        if (count > limits_.items - out_.items.size())
            throw Malformed("too many instances");
        budget_.take(count * (sizeof(Item) + 96));
        if (!classes_.emplace(id, ClassEntry{out_.intern(name), out_.items.size(), count}).second)
            throw Malformed("two classes have the same id");
        for (int32_t ref : refs) {
            if (ref == -1 || !byReferent_.emplace(ref, int32_t(out_.items.size())).second)
                throw Malformed("two instances have the same id");
            Item item{out_.intern(name)};
            item.service = service;
            out_.items.push_back(std::move(item));
        }
        if (service)
            in.take(count);
    }

    void parents(Input& in) {
        if (in.byte() != 0)
            throw Malformed("unknown version of the hierarchy");
        size_t count = in.u32();
        std::vector<int32_t> children = referents(in, count), parents = referents(in, count);
        placed_.resize(out_.items.size());
        for (size_t i = 0; i < count; ++i) {
            int32_t child = itemOf(children[i]);
            if (child < 0 || placed_[child])
                throw Malformed("the hierarchy names an instance that does not exist, or twice");
            int32_t parent = itemOf(parents[i]);
            if (parent < 0 && parents[i] != -1)
                throw Malformed("the hierarchy names a parent that does not exist");
            placed_[child] = true;
            out_.items[child].parent = parent;
            out_.order.push_back(child);
        }
    }

// leakd.fr
    int32_t itemOf(int32_t referent) const {
        auto it = byReferent_.find(referent);
        return it == byReferent_.end() ? -1 : it->second;
    }

    void property(Input& in) {
        auto entry = classes_.find(in.u32());
        if (entry == classes_.end())
            throw Malformed("a property belongs to no class");
        std::string_view text = in.string();
        budget_.take(text.size() + 128);
        if (in.left() == 0)
            return;
        Type type = Type(in.byte());
        first_ = entry->second.first;
        count_ = entry->second.count;
        name_ = out_.intern(text);
        values(in, type);
    }

    void set(size_t i, Type type, Variant data, int64_t number = 0) {
        add(out_, budget_, first_ + i, name_, Value{type, std::move(data), number});
    }

    template <size_t N, class Make>
    void fromFloats(Input& in, Type type, Make make) {
        std::vector<float> part[N];
        for (std::vector<float>& p : part)
            p = floats(in, count_);
        for (size_t i = 0; i < count_; ++i) {
            float v[N];
            for (size_t k = 0; k < N; ++k)
                v[k] = part[k][i];
            set(i, type, make(v));
        }
    }

    std::vector<CFrame> frames(Input& in) {
        std::vector<CFrame> out;
        if (count_ > in.left())
            throw Malformed("unexpected end of data");
        budget_.take(count_ * sizeof(CFrame));
        out.resize(count_);
        for (CFrame& frame : out) {
            uint8_t id = in.byte();
            if (id == 0) {
                for (float& v : frame.r)
                    v = in.f32();
            } else if (!rotationOf(id, frame.r)) {
                throw Malformed("unknown rotation");
            }
        }
        std::vector<float> x = floats(in, count_), y = floats(in, count_), z = floats(in, count_);
        for (size_t i = 0; i < count_; ++i)
            out[i].position = {x[i], y[i], z[i]};
        return out;
    }

// by Prostone
    template <class Keypoint, class Read>
    std::vector<Keypoint> keypoints(Input& in, size_t size, Read read) {
        size_t count = in.u32();
        if (count > in.left() / size)
            throw Malformed("unexpected end of data");
        budget_.take(count * sizeof(Keypoint));
        std::vector<Keypoint> out;
        out.reserve(count);
        for (size_t i = 0; i < count; ++i)
            out.push_back(read());
        return out;
    }

    void content(Input& in) {
        std::vector<int32_t> kinds = integers(in, count_);
        size_t uris = in.u32();
        std::vector<std::string_view> text;
        for (size_t i = 0; i < uris; ++i) {
            budget_.take(sizeof(std::string_view) * 2);
            text.push_back(in.string());
        }
        std::vector<int32_t> objects = referents(in, in.u32());
        size_t outside = in.u32();
        referents(in, outside);
        size_t nextUri = 0, nextObject = 0;
        for (size_t i = 0; i < count_; ++i) {
            if (kinds[i] == 1) {
                if (nextUri == text.size())
                    throw Malformed("a content has no address");
                set(i, Type::Content, Content{1, std::string(text[nextUri++])}, -1);
            } else if (kinds[i] == 2 && nextObject < objects.size()) {
                set(i, Type::Content, Content{2, {}}, itemOf(objects[nextObject++]));
            } else {
                set(i, Type::Content, Content{}, -1);
            }
        }
    }

    void contentMaps(Input& in) {
        for (size_t i = 0; i < count_; ++i) {
            Input start = in;
            size_t before = in.left();
            uint8_t flags = in.byte();
            if (flags & 1)
                in.string();
            if (flags & 2)
                for (int64_t left = in.number<int64_t>(); left > 0; --left) {
                    in.string();
                    in.string();
                }
            set(i, Type::AssetContentMap, std::string(start.take(before - in.left())));
        }
    }

// made by Prostone - leakd.fr
    void values(Input& in, Type type) {
        switch (type) {
        case Type::String:
        case Type::Bytecode:
            for (size_t i = 0; i < count_; ++i)
                set(i, type, std::string(in.string()));
            break;
        case Type::Bool: {
            std::string_view bytes = in.take(count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, bytes[i] != 0);
            break;
        }
        case Type::Int32: {
            std::vector<int32_t> v = integers(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, {}, v[i]);
            break;
        }
        case Type::Int64:
        case Type::SecurityCapabilities: {
            std::vector<uint64_t> v = woven<uint64_t>(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, {}, int64_t(unzigzag(v[i])));
            break;
        }
        case Type::Float32: fromFloats<1>(in, type, [](const float* v) { return Variant(double(v[0])); }); break;
        case Type::Float64: {
            Input data(in.take(count_, sizeof(double)));
            for (size_t i = 0; i < count_; ++i)
                set(i, type, data.number<double>());
            break;
        }
        case Type::UDim: {
            std::vector<float> scale = floats(in, count_);
            std::vector<int32_t> offset = integers(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, UDim{scale[i], offset[i]});
            break;
        }
        case Type::UDim2: {
            std::vector<float> xs = floats(in, count_), ys = floats(in, count_);
            std::vector<int32_t> xo = integers(in, count_), yo = integers(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, UDim2{{xs[i], xo[i]}, {ys[i], yo[i]}});
            break;
        }
        case Type::Ray: {
            Input data(in.take(count_, 24));
            for (size_t i = 0; i < count_; ++i) {
                float v[6];
                for (float& f : v)
                    f = data.f32();
                set(i, type, Ray{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}});
            }
            break;
        }
        case Type::Faces: {
            std::string_view bytes = in.take(count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, rbx::Faces{uint8_t(bytes[i] & 63)});
            break;
        }
        case Type::Axes: {
            std::string_view bytes = in.take(count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, rbx::Axes{uint8_t(bytes[i] & 7)});
            break;
        }
        case Type::BrickColor: {
            std::vector<uint32_t> v = woven<uint32_t>(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, rbx::BrickColor{uint16_t(v[i] > 0xFFFF ? 0 : v[i])});
            break;
        }
        case Type::Color3:
            fromFloats<3>(in, type, [](const float* v) { return Variant(rbx::Color3{v[0], v[1], v[2]}); });
            break;
        case Type::Vector2:
            fromFloats<2>(in, type, [](const float* v) { return Variant(rbx::Vector2{v[0], v[1]}); });
            break;
        case Type::Vector3:
            fromFloats<3>(in, type, [](const float* v) { return Variant(rbx::Vector3{v[0], v[1], v[2]}); });
            break;
        case Type::Rect:
            fromFloats<4>(in, type, [](const float* v) { return Variant(rbx::Rect{{v[0], v[1]}, {v[2], v[3]}}); });
            break;
        case Type::CFrame: {
            std::vector<rbx::CFrame> v = frames(in);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, v[i]);
            break;
        }
        case Type::OptionalCFrame: {
            if (Type(in.byte()) != Type::CFrame)
                throw Malformed("an optional value of an unknown type");
            std::vector<rbx::CFrame> v = frames(in);
            if (Type(in.byte()) != Type::Bool)
                throw Malformed("an optional value does not say whether it is there");
            std::string_view there = in.take(count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, there[i] ? Variant(v[i]) : Variant());
            break;
        }
        case Type::Enum: {
            std::vector<uint32_t> v = woven<uint32_t>(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, {}, v[i]);
            break;
        }
        case Type::Referent: {
            std::vector<int32_t> v = referents(in, count_);
            for (size_t i = 0; i < count_; ++i)
                set(i, type, {}, itemOf(v[i]));
            break;
        }
        case Type::Vector3int16: {
            Input data(in.take(count_, 6));
            for (size_t i = 0; i < count_; ++i) {
                int16_t x = data.number<int16_t>(), y = data.number<int16_t>(), z = data.number<int16_t>();
                set(i, type, rbx::Vector3int16{x, y, z});
            }
            break;
        }
        case Type::NumberSequence:
            for (size_t i = 0; i < count_; ++i)
                set(i, type, rbx::NumberSequence{keypoints<NumberSequenceKeypoint>(in, 12, [&] {
                    float t = in.f32(), v = in.f32(), e = in.f32();
                    return NumberSequenceKeypoint{t, v, e};
                })});
            break;
        case Type::ColorSequence:
            for (size_t i = 0; i < count_; ++i)
                set(i, type, rbx::ColorSequence{keypoints<ColorSequenceKeypoint>(in, 20, [&] {
                    float t = in.f32(), r = in.f32(), g = in.f32(), b = in.f32();
                    in.f32();
                    return ColorSequenceKeypoint{t, {r, g, b}};
                })});
            break;
        case Type::NumberRange: {
            Input data(in.take(count_, 8));
            for (size_t i = 0; i < count_; ++i) {
                float low = data.f32(), high = data.f32();
                set(i, type, rbx::NumberRange{low, high});
            }
            break;
        }
        case Type::PhysicalProperties:
            for (size_t i = 0; i < count_; ++i) {
                uint8_t flags = in.byte();
                if (!(flags & 1)) {
                    set(i, type, {});
                    continue;
                }
                rbx::PhysicalProperties p;
                for (float* f : {&p.density, &p.friction, &p.elasticity, &p.frictionWeight, &p.elasticityWeight})
                    *f = in.f32();
                p.acousticAbsorption = flags & 2 ? in.f32() : 1.0f;
                set(i, type, p);
            }
            break;
        case Type::Color3uint8: {
            std::string_view v = in.take(count_, 3);
            auto part = [&](size_t i) { return float(uint8_t(v[i])) / 255.0f; };
            for (size_t i = 0; i < count_; ++i)
                set(i, type, rbx::Color3{part(i), part(count_ + i), part(2 * count_ + i)});
            break;
        }
        case Type::SharedString: {
            std::vector<uint32_t> v = woven<uint32_t>(in, count_);
            for (size_t i = 0; i < count_; ++i) {
                if (v[i] >= shared_.size())
                    throw Malformed("a shared string does not exist");
                set(i, type, shared_[v[i]]);
            }
            break;
        }
        case Type::UniqueId: {
            std::string_view v = in.take(count_, 16);
            for (size_t i = 0; i < count_; ++i) {
                std::string id(16, '\0');
                for (size_t k = 0; k < 16; ++k)
                    id[k] = v[k * count_ + i];
                set(i, type, std::move(id));
            }
            break;
        }
        case Type::Font:
            for (size_t i = 0; i < count_; ++i) {
                rbx::Font font;
                font.family = in.string();
                font.weight = in.number<uint16_t>();
                font.style = in.byte();
                in.string();
                set(i, type, std::move(font));
            }
            break;
        case Type::Content: content(in); break;
        case Type::AssetContentMap: contentMaps(in); break;
        default: break;
        }
    }

// LeakD Env Logger
    const Limits& limits_;
    Budget budget_;
    size_t total_ = 0;
    Document& out_;
    std::unordered_map<uint32_t, ClassEntry> classes_;
    std::unordered_map<int32_t, int32_t> byReferent_;
    std::vector<std::string> shared_;
    std::vector<bool> placed_;
    size_t first_ = 0, count_ = 0;
    uint32_t name_ = 0;
};

}

bool readBinary(std::string_view file, const Limits& limits, Document& out, std::string& error) {
    out = {};
    try {
        if (file.size() > limits.file)
            throw Malformed("the file is too large");
        Reader(limits, out).run(file);
        return true;
    } catch (const Malformed& e) {
        error = e.what();
    }
    out = {};
    return false;
}

}
