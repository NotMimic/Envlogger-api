// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media_files.h"

#include "engine/services/draco.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

namespace rbx::services::files {
namespace {

struct Reader {
    std::string_view bytes;
    size_t at = 0;
    bool ok = true;

    std::string_view take(size_t count) {
        if (count > bytes.size() - at) {
            ok = false;
            return {};
        }
        at += count;
        return bytes.substr(at - count, count);
    }
    template <class T>
    T little() {
        T out{};
        if (std::string_view v = take(sizeof(T)); ok)
            std::memcpy(&out, v.data(), sizeof(T));
        return out;
    }
    uint32_t big() {
        std::string_view v = take(4);
        return ok ? uint32_t(uint8_t(v[0])) << 24 | uint32_t(uint8_t(v[1])) << 16 | uint32_t(uint8_t(v[2])) << 8 | uint8_t(v[3]) : 0;
    }
};

struct Code {
    std::array<uint16_t, 16> count{};
    std::array<uint16_t, 288> symbol{};

    bool build(const uint8_t* lengths, int n) {
        count = {};
        for (int i = 0; i < n; ++i)
            ++count[lengths[i]];
        int left = 1;
        for (int length = 1; length < 16; ++length) {
            left = left * 2 - count[length];
            if (left < 0)
                return false;
        }
        std::array<uint16_t, 16> next{};
        for (int length = 1; length < 15; ++length)
            next[length + 1] = uint16_t(next[length] + count[length]);
        for (int i = 0; i < n; ++i)
            if (lengths[i])
                symbol[next[lengths[i]]++] = uint16_t(i);
        return true;
    }
};

// Discord: prostone_hel - leakd.fr
class Inflater {
public:
    Inflater(std::string_view in, size_t size) : in_(in), size_(size) { out_.reserve(size); }

    bool run() {
        for (bool last = false; !last && ok_ && out_.size() < size_;) {
            last = bits(1) != 0;
            switch (bits(2)) {
            case 0: stored(); break;
            case 1: fixed(); break;
            case 2: dynamic(); break;
            default: ok_ = false;
            }
        }
        return ok_ && out_.size() == size_;
    }
    const std::vector<uint8_t>& output() const { return out_; }

private:
    std::string_view in_;
    size_t size_, at_ = 0;
    uint32_t held_ = 0;
    int have_ = 0;
    bool ok_ = true;
    std::vector<uint8_t> out_;

    int bits(int count) {
        while (have_ < count) {
            if (at_ >= in_.size()) {
                ok_ = false;
                return 0;
            }
            held_ |= uint32_t(uint8_t(in_[at_++])) << have_;
            have_ += 8;
        }
        const int value = int(held_ & ((1u << count) - 1));
        held_ >>= count;
        have_ -= count;
        return value;
    }
    int symbol(const Code& code) {
        int value = 0, first = 0, index = 0;
        for (int length = 1; length < 16 && ok_; ++length) {
            value |= bits(1);
            const int count = code.count[length];
            if (value - count < first)
                return code.symbol[index + (value - first)];
            index += count;
            first = (first + count) << 1;
            value <<= 1;
        }
        ok_ = false;
        return 0;
    }
    void stored() {
        held_ = 0;
        have_ = 0;
        const int length = bits(16), check = bits(16);
        if (!ok_ || length != (~check & 0xffff) || size_t(length) > in_.size() - at_ || size_t(length) > size_ - out_.size()) {
            ok_ = false;
            return;
        }
        out_.insert(out_.end(), in_.begin() + std::ptrdiff_t(at_), in_.begin() + std::ptrdiff_t(at_ + length));
        at_ += size_t(length);
    }
    void codes(const Code& lengths, const Code& distances) {
        static constexpr uint16_t kLength[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr uint8_t kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static constexpr uint16_t kDistance[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        while (ok_) {
            int s = symbol(lengths);
            if (!ok_ || s == 256)
                return;
            if (s < 256) {
                if (out_.size() >= size_)
                    return void(ok_ = false);
                out_.push_back(uint8_t(s));
                continue;
            }
            s -= 257;
            if (s >= int(std::size(kLength)))
                return void(ok_ = false);
            const size_t length = size_t(kLength[s]) + size_t(bits(kLengthBits[s]));
            const int d = symbol(distances);
            if (d >= int(std::size(kDistance)))
                return void(ok_ = false);
            const size_t distance = size_t(kDistance[d]) + size_t(bits(d < 4 ? 0 : d / 2 - 1));
            if (!ok_ || distance > out_.size() || length > size_ - out_.size())
                return void(ok_ = false);
            for (size_t i = 0; i < length; ++i)
                out_.push_back(out_[out_.size() - distance]);
        }
    }
    void fixed() {
        uint8_t lengths[288];
        for (int i = 0; i < 288; ++i)
            lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        Code literal, distance;
        literal.build(lengths, 288);
        std::fill_n(lengths, 30, uint8_t(5));
        distance.build(lengths, 30);
        codes(literal, distance);
    }
    void dynamic() {
        static constexpr uint8_t kOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int literals = bits(5) + 257, distances = bits(5) + 1, count = bits(4) + 4;
        uint8_t lengths[320] = {};
        if (literals > 286 || distances > 30)
            return void(ok_ = false);
        for (int i = 0; i < count; ++i)
            lengths[kOrder[i]] = uint8_t(bits(3));
        Code code;
        if (!ok_ || !code.build(lengths, 19))
            return void(ok_ = false);
        std::fill(std::begin(lengths), std::end(lengths), uint8_t(0));
        for (int i = 0; i < literals + distances && ok_;) {
            const int s = symbol(code);
            if (s < 16) {
                lengths[i++] = uint8_t(s);
                continue;
            }
            if (s == 16 && i == 0)
                return void(ok_ = false);
            const uint8_t value = s == 16 ? lengths[i - 1] : 0;
            const int repeat = s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7);
            if (i + repeat > literals + distances)
                return void(ok_ = false);
            std::fill_n(lengths + i, repeat, value);
            i += repeat;
        }
        Code literal, distance;
        if (!ok_ || !literal.build(lengths, literals) || !distance.build(lengths + literals, distances))
            return void(ok_ = false);
        codes(literal, distance);
    }
};

// by LeakD - leakd.fr
constexpr std::string_view kSignature{"\x89PNG\r\n\x1a\n", 8};
constexpr uint32_t kMaxSide = 4096;

struct Header {
    uint32_t width = 0, height = 0;
    int depth = 0, type = 0, channels = 0;
    bool interlaced = false;

    size_t row(uint32_t pixels) const { return (size_t(pixels) * size_t(channels) * size_t(depth) + 7) / 8; }
};

std::optional<Header> readHeader(Reader& in) {
    if (in.take(kSignature.size()) != kSignature || in.big() != 13 || in.take(4) != "IHDR")
        return std::nullopt;
    Header h;
    h.width = in.big();
    h.height = in.big();
    std::string_view rest = in.take(5);
    in.take(4);
    if (!in.ok || !h.width || !h.height || h.width > kMaxSide || h.height > kMaxSide || rest[2] || rest[3] || uint8_t(rest[4]) > 1)
        return std::nullopt;
    h.depth = uint8_t(rest[0]);
    h.type = uint8_t(rest[1]);
    h.interlaced = rest[4] != 0;
    switch (h.type) {
    case 0: h.channels = 1; break;
    case 2: h.channels = 3; break;
    case 3: h.channels = 1; break;
    case 4: h.channels = 2; break;
    case 6: h.channels = 4; break;
    default: return std::nullopt;
    }
    const bool small = h.depth == 1 || h.depth == 2 || h.depth == 4;
    if (!(h.depth == 8 || (h.depth == 16 && h.type != 3) || (small && (h.type == 0 || h.type == 3))))
        return std::nullopt;
    return h;
}

struct Pass {
    uint32_t x, y, stepX, stepY;
};
constexpr Pass kAdam7[] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};

template <class Visit>
void eachPass(const Header& h, Visit visit) {
    if (!h.interlaced)
        return visit(Pass{0, 0, 1, 1}, h.width, h.height);
    for (const Pass& p : kAdam7) {
        const uint32_t w = h.width > p.x ? (h.width - p.x + p.stepX - 1) / p.stepX : 0;
        const uint32_t rows = h.height > p.y ? (h.height - p.y + p.stepY - 1) / p.stepY : 0;
        if (w && rows)
            visit(p, w, rows);
    }
}

// leakd.fr
size_t rawSize(const Header& h) {
    size_t out = 0;
    eachPass(h, [&](const Pass&, uint32_t w, uint32_t rows) { out += (h.row(w) + 1) * rows; });
    return out;
}

bool unfilter(uint8_t* row, const uint8_t* above, size_t size, size_t step, int filter) {
    for (size_t i = 0; i < size; ++i) {
        const int a = i >= step ? row[i - step] : 0, b = above ? above[i] : 0, c = above && i >= step ? above[i - step] : 0;
        int add = 0;
        switch (filter) {
        case 0: break;
        case 1: add = a; break;
        case 2: add = b; break;
        case 3: add = (a + b) / 2; break;
        case 4: {
            const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
            add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            break;
        }
        default: return false;
        }
        row[i] = uint8_t(row[i] + add);
    }
    return true;
}

}

bool isPng(std::string_view bytes) { return bytes.starts_with(kSignature); }

size_t pngMemory(std::string_view bytes) {
    Reader in{bytes};
    std::optional<Header> h = readHeader(in);
    return h ? rawSize(*h) + size_t(h->width) * h->height * 4 + bytes.size() : 0;
}

bool readPng(std::string_view bytes, Image& out) {
    Reader in{bytes};
    std::optional<Header> header = readHeader(in);
    if (!header)
        return false;
    const Header& h = *header;
    std::string data;
    std::string_view palette, transparent;
    while (in.ok) {
        const uint32_t size = in.big();
        const std::string_view type = in.take(4), body = in.take(size);
        in.take(4);
        if (!in.ok || type == "IEND")
            break;
        if (type == "IDAT")
            data.append(body);
        else if (type == "PLTE")
            palette = body;
        else if (type == "tRNS")
            transparent = body;
    }
    if (data.size() < 2 || (h.type == 3 && palette.size() < 3))
        return false;
    Inflater inflater(std::string_view(data).substr(2), rawSize(h));
    if (!inflater.run())
        return false;
    std::vector<uint8_t> raw = inflater.output();
    out.width = int(h.width);
    out.height = int(h.height);
    out.pixels.assign(size_t(h.width) * h.height * 4, 255);
    const size_t step = std::max<size_t>(1, size_t(h.channels) * size_t(h.depth) / 8);
    const int top = (1 << std::min(h.depth, 8)) - 1;
    size_t at = 0;
    bool good = true;
    eachPass(h, [&](const Pass& p, uint32_t w, uint32_t rows) {
        const size_t size = h.row(w);
        const uint8_t* above = nullptr;
        for (uint32_t y = 0; y < rows && good; ++y, at += size + 1) {
            uint8_t* row = &raw[at + 1];
            good = unfilter(row, above, size, step, raw[at]);
            above = row;
            for (uint32_t x = 0; x < w && good; ++x) {
                auto sample = [&](int channel) -> int {
                    const size_t i = size_t(x) * size_t(h.channels) + size_t(channel);
                    if (h.depth == 16)
                        return row[i * 2];
                    if (h.depth == 8)
                        return row[i];
                    const size_t bit = i * size_t(h.depth);
                    return row[bit / 8] >> (8 - h.depth - int(bit % 8)) & top;
                };
                uint8_t* pixel = &out.pixels[(size_t(p.y + y * p.stepY) * h.width + p.x + x * p.stepX) * 4];
                if (h.type == 3) {
                    const size_t i = size_t(sample(0));
                    if (i * 3 + 2 >= palette.size()) {
                        good = false;
                        break;
                    }
                    for (size_t c = 0; c < 3; ++c)
                        pixel[c] = uint8_t(palette[i * 3 + c]);
                    pixel[3] = i < transparent.size() ? uint8_t(transparent[i]) : 255;
                    continue;
                }
                const bool gray = h.channels < 3;
                for (int c = 0; c < 3; ++c)
                    pixel[c] = uint8_t(sample(gray ? 0 : c) * 255 / top);
                if (h.channels == 2 || h.channels == 4)
                    pixel[3] = uint8_t(sample(h.channels - 1));
                else if (transparent.size() >= size_t(h.channels) * 2) {
                    bool same = true;
                    for (int c = 0; c < h.channels; ++c)
                        same &= sample(c) == uint8_t(transparent[size_t(c) * 2 + (h.depth == 16 ? 0 : 1)]);
                    pixel[3] = same ? 0 : 255;
                }
            }
        }
    });
    return good;
}

// by Prostone
namespace {

constexpr uint32_t kMaxVertices = 1'000'000, kMaxFaces = 1'000'000;

bool readCorners(Reader& in, uint32_t count, size_t size, Mesh& out) {
    if (count > kMaxVertices || size_t(count) * size > in.bytes.size())
        return false;
    out.vertices.resize(count);
    for (Vertex& v : out.vertices) {
        Reader one{in.take(size)};
        for (float* f : {&v.position.x, &v.position.y, &v.position.z, &v.normal.x, &v.normal.y, &v.normal.z, &v.uv.x, &v.uv.y})
            *f = one.little<float>();
        one.take(4);
        if (size >= 40)
            v.color = one.little<std::array<uint8_t, 4>>();
        if (!in.ok || !std::isfinite(v.position.x + v.position.y + v.position.z))
            return false;
    }
    return true;
}

bool readFaces(Reader& in, uint32_t count, size_t size, Mesh& out) {
    if (count > kMaxFaces || size_t(count) * size > in.bytes.size())
        return false;
    out.faces.resize(count);
    for (auto& face : out.faces) {
        Reader one{in.take(size)};
        for (uint32_t& i : face)
            if (i = one.little<uint32_t>(); i >= out.vertices.size())
                return false;
    }
    return in.ok;
}

void keepFirstLevel(Reader& in, Mesh& out) {
    const uint32_t first = in.little<uint32_t>(), second = in.little<uint32_t>();
    if (!in.ok || first != 0 || second == 0 || second >= out.faces.size())
        return;
    out.faces.resize(second);
    std::vector<uint32_t> place(out.vertices.size());
    for (const auto& face : out.faces)
        for (uint32_t i : face)
            place[i] = 1;
    uint32_t count = 0;
    for (size_t i = 0; i < place.size(); ++i)
        if (place[i]) {
            out.vertices[count] = out.vertices[i];
            place[i] = count++;
        }
    out.vertices.resize(count);
    for (auto& face : out.faces)
        for (uint32_t& i : face)
            i = place[i];
}

// made by Prostone - leakd.fr
bool readPacked(std::string_view bytes, Mesh& out, bool& inOrder) {
    draco::Mesh mesh;
    if (!draco::read(bytes, 250'000, mesh))
        return false;
    const auto values = [&](uint32_t id, int components) {
        const draco::Attribute* a = mesh.find(id);
        return a && a->components == components ? a->values.data() : nullptr;
    };
    const float *positions = values(0, 3), *normals = values(1, 3), *uvs = values(2, 2), *colors = values(4, 4);
    if (!positions)
        return false;
    out.vertices.resize(mesh.points);
    for (size_t i = 0; i < out.vertices.size(); ++i) {
        Vertex& v = out.vertices[i];
        v.position = {positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]};
        if (!std::isfinite(v.position.x + v.position.y + v.position.z))
            return false;
        if (normals)
            v.normal = {normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]};
        if (uvs)
            v.uv = {uvs[i * 2], uvs[i * 2 + 1]};
        for (size_t c = 0; colors && c < 4; ++c)
            v.color[c] = uint8_t(std::clamp(colors[i * 4 + c], 0.0f, 255.0f));
    }
    out.faces = std::move(mesh.faces);
    inOrder = mesh.inOrder;
    return true;
}

bool readPieces(std::string_view bytes, Mesh& out) {
    Reader in{bytes}, levels{{}};
    bool found = false, inOrder = true;
    while (in.at < bytes.size()) {
        const std::string_view name = in.take(8);
        const uint32_t version = in.little<uint32_t>(), size = in.little<uint32_t>();
        Reader piece{in.take(size)};
        if (!in.ok)
            return false;
        if (name == "COREMESH") {
            if (found || (version != 1 && version != 2))
                return false;
            const uint32_t count = piece.little<uint32_t>();
            if (version == 1 ? !readCorners(piece, count, 40, out) || !readFaces(piece, piece.little<uint32_t>(), 12, out)
                             : !readPacked(piece.take(count), out, inOrder))
                return false;
            found = piece.ok;
        } else if (name.starts_with("LODS")) {
            piece.take(3);
            if (piece.little<uint32_t>() >= 3)
                levels = piece;
        }
    }
    if (found && inOrder)
        keepFirstLevel(levels, out);
    return found;
}

// LeakD Env Logger
bool readBinary(std::string_view bytes, int version, Mesh& out) {
    Reader in{bytes};
    const size_t headerSize = in.little<uint16_t>();
    size_t vertexSize = 40, faceSize = 12, levels = 0, bones = 0;
    uint32_t vertices = 0, faces = 0;
    if (version == 2 || version == 3) {
        vertexSize = in.little<uint8_t>();
        faceSize = in.little<uint8_t>();
        if (version == 3) {
            in.little<uint16_t>();
            levels = in.little<uint16_t>();
        }
        vertices = in.little<uint32_t>();
        faces = in.little<uint32_t>();
    } else {
        in.little<uint16_t>();
        vertices = in.little<uint32_t>();
        faces = in.little<uint32_t>();
        levels = in.little<uint16_t>();
        bones = in.little<uint16_t>();
    }
    if (!in.ok || headerSize < in.at || headerSize > bytes.size() || vertexSize < 36 || faceSize < 12)
        return false;
    in.at = headerSize;
    if (!readCorners(in, vertices, vertexSize, out))
        return false;
    if (bones)
        in.take(size_t(vertices) * 8);
    if (!readFaces(in, faces, faceSize, out))
        return false;
    if (levels >= 2)
        keepFirstLevel(in, out);
    return true;
}

bool readText(std::string_view bytes, bool half, Mesh& out) {
    const std::string text(bytes);
    const char* at = text.c_str();
    char* end = nullptr;
    const long faces = std::strtol(at, &end, 10);
    if (end == at || faces <= 0 || faces > long(kMaxFaces) || size_t(faces) > text.size() / 9)
        return false;
    at = end;
    auto numbers = [&](float (&v)[3]) {
        at = std::strchr(at, '[');
        for (int i = 0; at && i < 3; ++i) {
            ++at;
            v[i] = std::strtof(at, &end);
            if (end == at || (*end != ',' && *end != ']'))
                return false;
            at = end;
        }
        return at != nullptr;
    };
    for (long corner = 0; corner < faces * 3; ++corner) {
        float p[3], n[3], t[3];
        if (!numbers(p) || !numbers(n) || !numbers(t) || !std::isfinite(p[0] + p[1] + p[2]))
            return false;
        const float scale = half ? 0.5f : 1.0f;
        out.vertices.push_back({{p[0] * scale, p[1] * scale, p[2] * scale}, {n[0], n[1], n[2]}, {t[0], 1 - t[1]}});
    }
    for (uint32_t i = 0; i < uint32_t(faces); ++i)
        out.faces.push_back({i * 3, i * 3 + 1, i * 3 + 2});
    return true;
}

// by LeakD
}

std::optional<std::string> gunzip(std::string_view bytes, size_t most) {
    if (bytes.size() < 18 || !bytes.starts_with("\x1f\x8b\x08"))
        return std::nullopt;
    const int flags = uint8_t(bytes[3]);
    const auto little = [&](size_t at, int count) {
        uint32_t v = 0;
        for (int i = 0; i < count; ++i)
            v |= uint32_t(uint8_t(bytes[at + size_t(i)])) << (8 * i);
        return v;
    };
    size_t at = 10;
    const size_t end = bytes.size() - 8;
    if (flags & 4)
        at += 2 + (at + 2 <= end ? little(at, 2) : end);
    for (const int text : {8, 16})
        if (flags & text) {
            const size_t zero = at < end ? bytes.find('\0', at) : bytes.npos;
            at = zero == bytes.npos ? end : zero + 1;
        }
    if (flags & 2)
        at += 2;
    const size_t size = little(end + 4, 4);
    if (at >= end || size > most)
        return std::nullopt;
    Inflater inflater(bytes.substr(at, end - at), size);
    if (!inflater.run())
        return std::nullopt;
    const std::vector<uint8_t>& out = inflater.output();
    uint32_t sum = ~0u;
    for (uint8_t c : out) {
        sum ^= c;
        for (int k = 0; k < 8; ++k)
            sum = sum & 1 ? 0xEDB88320u ^ (sum >> 1) : sum >> 1;
    }
    if (~sum != little(end, 4))
        return std::nullopt;
    return std::string(out.begin(), out.end());
}

bool readMesh(std::string_view bytes, Mesh& out) {
    if (!bytes.starts_with("version ") || bytes.size() < 13)
        return false;
    const std::string_view version = bytes.substr(8, 4);
    size_t body = 12;
    while (body < bytes.size() && (bytes[body] == '\r' || bytes[body] == '\n') && body < 14)
        if (bytes[body++] == '\n')
            break;
    bytes.remove_prefix(body);
    if (version == "1.00" || version == "1.01")
        return readText(bytes, version == "1.00", out);
    if (version[0] >= '2' && version[0] <= '5')
        return readBinary(bytes, version[0] - '0', out);
    if (version[0] == '6' || version[0] == '7')
        return readPieces(bytes, out);
    return false;
}

// Discord: prostone_hel - leakd.fr
}
