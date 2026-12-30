// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/model/detail.h"

#include "exec/system/lz4.h"

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace rbx::model {

uint32_t Document::intern(std::string_view name) {
    auto [it, added] = index_.try_emplace(std::string(name), uint32_t(names.size()));
    if (added)
        names.emplace_back(name);
    return it->second;
}

const Value* Document::find(const Item& item, std::string_view property) const {
    for (const Property& p : item.properties)
        if (names[p.name] == property)
            return &p.value;
    return nullptr;
}

bool read(std::string_view file, const Limits& limits, Document& out, std::string& error) {
    if (file.starts_with("<roblox!"))
        return readBinary(file, limits, out, error);
    std::string_view text = file;
    if (text.starts_with("\xEF\xBB\xBF"))
        text.remove_prefix(3);
    text.remove_prefix(std::min(text.find_first_not_of(" \t\r\n"), text.size()));
    if (text.starts_with("<roblox") || text.starts_with("<?xml") || text.starts_with("<!--"))
        return readXml(text, limits, out, error);
    error = "not a Roblox model file";
    return false;
}

namespace {
void axis(int normal, float (&out)[3]) {
    out[0] = out[1] = out[2] = 0;
    out[normal % 3] = normal < 3 ? 1.0f : -1.0f;
}
}

// made by Prostone - leakd.fr
bool rotationOf(uint8_t id, std::array<float, 9>& out) {
    int index = id - 1;
    if (index < 0 || index >= 36 || index / 6 % 3 == index % 6 % 3)
        return false;
    float x[3], y[3];
    axis(index / 6, x);
    axis(index % 6, y);
    for (int row = 0; row < 3; ++row) {
        int a = (row + 1) % 3, b = (row + 2) % 3;
        out[row * 3] = x[row];
        out[row * 3 + 1] = y[row];
        out[row * 3 + 2] = x[a] * y[b] - x[b] * y[a];
    }
    return true;
}

uint8_t rotationId(const std::array<float, 9>& r) {
    std::array<float, 9> candidate;
    for (int id = 1; id <= 36; ++id)
        if (rotationOf(uint8_t(id), candidate) && candidate == r)
            return uint8_t(id);
    return 0;
}

std::vector<std::string> readTags(std::string_view blob) {
    std::vector<std::string> out;
    while (!blob.empty()) {
        size_t end = std::min(blob.find('\0'), blob.size());
        if (end > 0)
            out.emplace_back(blob.substr(0, end));
        blob.remove_prefix(std::min(end + 1, blob.size()));
    }
    return out;
}

std::string writeTags(const std::vector<std::string>& tags) {
    std::string out;
    for (const std::string& tag : tags) {
        if (!out.empty())
            out += '\0';
        out += tag;
    }
    return out;
}

// LeakD Env Logger
namespace detail {

size_t heapOf(const Variant& value) {
    auto text = [](const std::string& s) { return s.size() < sizeof(std::string) ? 0 : s.size() + 16; };
    if (const auto* s = std::get_if<std::string>(&value))
        return text(*s);
    if (const auto* f = std::get_if<Font>(&value))
        return text(f->family);
    if (const auto* c = std::get_if<Content>(&value))
        return text(c->uri);
    if (const auto* n = std::get_if<NumberSequence>(&value))
        return n->keypoints.size() * sizeof(NumberSequenceKeypoint) + 16;
    if (const auto* c = std::get_if<ColorSequence>(&value))
        return c->keypoints.size() * sizeof(ColorSequenceKeypoint) + 16;
    return 0;
}

void add(Document& document, Budget& budget, size_t item, uint32_t name, Value value) {
    budget.take(2 * sizeof(Property) + heapOf(value.data));
    document.items[item].properties.push_back({name, std::move(value)});
}

void checkTree(const Document& document) {
    std::vector<uint8_t> state(document.items.size(), 0);
    std::vector<int32_t> path;
    for (size_t start = 0; start < document.items.size(); ++start) {
        path.clear();
        int32_t at = int32_t(start);
        while (at >= 0 && state[at] == 0) {
            state[at] = 1;
            path.push_back(at);
            at = document.items[at].parent;
        }
        if (at >= 0 && state[at] == 1)
            throw Malformed("an instance is its own ancestor");
        for (int32_t seen : path)
            state[seen] = 2;
    }
}

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(std::string_view data) {
    std::string out;
    out.reserve(data.size() / 3 * 4 + data.size() / 54 + 8);
    size_t column = 0;
    for (size_t i = 0; i < data.size(); i += 3) {
        if (column == 72) {
            out += '\n';
            column = 0;
        }
        size_t count = std::min<size_t>(3, data.size() - i);
        uint32_t bits = 0;
        for (size_t k = 0; k < 3; ++k)
            bits = bits << 8 | (k < count ? uint8_t(data[i + k]) : 0);
        for (size_t k = 0; k < 4; ++k)
            out += k <= count ? kAlphabet[bits >> (18 - 6 * k) & 63] : '=';
        column += 4;
    }
    return out;
}

// by LeakD
bool fromBase64(std::string_view text, std::string& out) {
    out.clear();
    out.reserve(text.size() / 4 * 3 + 3);
    uint32_t bits = 0;
    int count = 0, padding = 0;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        if (c == '=') {
            ++padding;
            continue;
        }
        const char* found = c ? std::strchr(kAlphabet, c) : nullptr;
        if (!found || padding)
            return false;
        bits = bits << 6 | uint32_t(found - kAlphabet);
        if (++count == 4) {
            out += char(bits >> 16);
            out += char(bits >> 8);
            out += char(bits);
            bits = 0;
            count = 0;
        }
    }
    if (count == 1 || padding > 2)
        return false;
    if (count >= 2)
        out += char(bits >> (count == 2 ? 4 : 10));
    if (count == 3)
        out += char(bits >> 2);
    return true;
}

std::string unpack(std::string_view body, size_t size, Budget& budget) {
    budget.take(size);
    std::string out;
    if (body.starts_with("\x28\xB5\x2F\xFD")) {
        unsigned long long declared = ZSTD_getFrameContentSize(body.data(), body.size());
        if (declared == ZSTD_CONTENTSIZE_ERROR || (declared != ZSTD_CONTENTSIZE_UNKNOWN && declared != size))
            throw Malformed("a compressed chunk has the wrong size");
        if (size / (size_t(1) << 17) > body.size() / 3)
            throw Malformed("a compressed chunk has the wrong size");
        out.resize(size);
        size_t written = ZSTD_decompress(out.data(), out.size(), body.data(), body.size());
        if (ZSTD_isError(written) || written != size)
            throw Malformed("a compressed chunk is damaged");
        return out;
    }
    if (size / 255 > body.size() || !exec::system::lz4::decompress(body, size, out) || out.size() != size)
        throw Malformed("a compressed chunk is damaged");
    return out;
}

// Discord: prostone_hel - leakd.fr
std::string pack(std::string_view data) {
    std::string out(ZSTD_compressBound(data.size()), '\0');
    size_t written = ZSTD_compress(out.data(), out.size(), data.data(), data.size(), 3);
    if (ZSTD_isError(written))
        return {};
    out.resize(written);
    return out;
}

}
}
