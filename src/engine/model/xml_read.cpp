// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/model/detail.h"
#include "engine/model/xml_types.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace rbx::model {
namespace {

using namespace detail;

constexpr int kMaxDepth = 6;
constexpr size_t kMaxChildren = 32;
constexpr size_t kMaxNesting = 1'000'000;

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && blank(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && blank(s.back()))
        s.remove_suffix(1);
    return s;
}

bool sameWord(std::string_view text, std::string_view lower) {
    return std::equal(text.begin(), text.end(), lower.begin(), lower.end(),
        [](char a, char b) { return (a >= 'A' && a <= 'Z' ? char(a - 'A' + 'a') : a) == b; });
}

template <class T>
bool integer(std::string_view text, T& out, int base = 10) {
    text = trim(text);
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out, base);
    return !text.empty() && error == std::errc() && end == text.data() + text.size();
}

bool real(std::string_view text, double& out) {
    text = trim(text);
    if (text.starts_with('+'))
        text.remove_prefix(1);
    if (sameWord(text, "inf") || sameWord(text, "-inf")) {
        out = text.front() == '-' ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
        return true;
    }
    if (sameWord(text, "nan") || sameWord(text, "-nan") || sameWord(text, "nan(ind)") || sameWord(text, "-nan(ind)")) {
        out = std::numeric_limits<double>::quiet_NaN();
        return true;
    }
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    if (text.empty() || end != text.data() + text.size())
        return false;
    if (error == std::errc::result_out_of_range)
        out = text.find("e-") != std::string_view::npos || text.find("E-") != std::string_view::npos ? 0.0
              : text.front() == '-' ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    return true;
}

// by LeakD
bool real(std::string_view text, float& out) {
    double v = 0;
    if (!real(text, v))
        return false;
    out = float(v);
    return true;
}

bool appendText(std::string& out, std::string_view text) {
    while (!text.empty()) {
        size_t at = std::min(text.find('&'), text.size());
        out += text.substr(0, at);
        text.remove_prefix(at);
        if (text.empty())
            break;
        size_t end = text.substr(0, 12).find(';');
        std::string_view name = end == std::string_view::npos ? std::string_view() : text.substr(1, end - 1);
        uint32_t code = 0;
        if (name == "lt") out += '<';
        else if (name == "gt") out += '>';
        else if (name == "amp") out += '&';
        else if (name == "quot") out += '"';
        else if (name == "apos") out += '\'';
        else if ((name.starts_with("#x") && integer(name.substr(2), code, 16)) ||
                 (name.starts_with('#') && integer(name.substr(1), code))) {
            if (code > 255)
                return false;
            out += char(code);
        } else {
            out += '&';
            text.remove_prefix(1);
            continue;
        }
        text.remove_prefix(end + 1);
    }
    return true;
}

struct Tag {
    enum Kind { Start, End, Finished } kind = Finished;
    std::string_view name;
    std::vector<std::pair<std::string_view, std::string>> attributes;
    bool empty = false;

    const std::string* attribute(std::string_view key) const {
        for (const auto& [name, value] : attributes)
            if (name == key)
                return &value;
        return nullptr;
    }
};

// Discord: prostone_hel - leakd.fr
class Tokens {
public:
    Tokens(std::string_view text, Budget& budget) : text_(text), budget_(budget) {}

    Tag next(std::string* content = nullptr) {
        for (;;) {
            size_t at = std::min(text_.find('<'), text_.size());
            const std::string_view before = text_.substr(0, at);
            const bool blanks = trim(before).empty();
            if (content && (!blanks || text_.substr(at).starts_with("</"))) {
                budget_.take(at);
                if (!appendText(*content, before))
                    content->clear();
                content = blanks ? content : nullptr;
            }
            text_.remove_prefix(at);
            if (text_.empty())
                return {};
            if (text_.starts_with("<!--")) {
                skipPast("-->");
            } else if (text_.starts_with("<![CDATA[")) {
                std::string_view data = skipPast("]]>").substr(9);
                if (content) {
                    budget_.take(data.size());
                    *content += data;
                    content = nullptr;
                }
            } else if (text_.starts_with("<?")) {
                skipPast("?>");
            } else if (text_.starts_with("<!")) {
                throw Malformed("a document type declaration is not accepted");
            } else {
                return tag();
            }
        }
    }

    void skip(const Tag& start) {
        if (start.empty)
            return;
        std::vector<std::string_view> open{start.name};
        while (!open.empty()) {
            Tag tag = next();
            if (tag.kind == Tag::Finished)
                throw Malformed("an element is not closed");
            if (tag.kind == Tag::End) {
                if (tag.name != open.back())
                    throw Malformed("an element is closed by another");
                open.pop_back();
            } else if (!tag.empty) {
                if (open.size() >= kMaxNesting)
                    throw Malformed("the elements are nested too deeply");
                open.push_back(tag.name);
            }
        }
    }

// by LeakD - leakd.fr
private:
    std::string_view skipPast(std::string_view end) {
        size_t at = text_.find(end);
        if (at == std::string_view::npos)
            throw Malformed("unexpected end of the file");
        std::string_view out = text_.substr(0, at);
        text_.remove_prefix(at + end.size());
        return out;
    }

    void skipBlanks() {
        while (!text_.empty() && blank(text_.front()))
            text_.remove_prefix(1);
    }

    std::string_view word() {
        size_t length = 0;
        while (length < text_.size() && !blank(text_[length]) && !std::strchr("<>/=\"'", text_[length]))
            ++length;
        std::string_view out = text_.substr(0, length);
        if (out.empty() || out.size() > 256)
            throw Malformed("a name is missing");
        text_.remove_prefix(length);
        return out;
    }

    bool accept(char c) {
        if (text_.empty() || text_.front() != c)
            return false;
        text_.remove_prefix(1);
        return true;
    }

    Tag tag() {
        text_.remove_prefix(1);
        Tag out;
        out.kind = accept('/') ? Tag::End : Tag::Start;
        out.name = word();
        for (;;) {
            skipBlanks();
            if (accept('>'))
                return out;
            if (out.kind == Tag::Start && accept('/')) {
                out.empty = true;
                if (accept('>'))
                    return out;
                throw Malformed("a tag is not closed");
            }
            if (out.kind == Tag::End || out.attributes.size() >= 16)
                throw Malformed("a tag is not closed");
            std::string_view key = word();
            skipBlanks();
            if (!accept('='))
                throw Malformed("an attribute has no value");
            skipBlanks();
            char quote = text_.empty() ? '\0' : text_.front();
            if (quote != '"' && quote != '\'')
                throw Malformed("an attribute has no value");
            text_.remove_prefix(1);
            std::string_view value = skipPast(std::string_view(&quote, 1));
            budget_.take(value.size());
            out.attributes.emplace_back(key, std::string());
            appendText(out.attributes.back().second, value);
        }
    }

// leakd.fr
    std::string_view text_;
    Budget& budget_;
};

struct Node {
    std::string_view name;
    std::string text;
    std::vector<Node> children;

    const Node* child(std::string_view key) const {
        for (const Node& c : children)
            if (c.name == key)
                return &c;
        return nullptr;
    }
    template <class T>
    bool number(std::string_view key, T& out) const {
        const Node* c = child(key);
        if constexpr (std::is_floating_point_v<T>)
            return c && real(c->text, out);
        else
            return c && integer(c->text, out);
    }
};

Node readNode(Tokens& tokens, Budget& budget, const Tag& start, int depth) {
    budget.take(2 * sizeof(Node));
    Node out{start.name, {}, {}};
    if (start.empty)
        return out;
    for (;;) {
        Tag tag = tokens.next(&out.text);
        if (tag.kind == Tag::Finished)
            throw Malformed("an element is not closed");
        if (tag.kind == Tag::End) {
            if (tag.name != start.name)
                throw Malformed("an element is closed by another");
            return out;
        }
        if (depth >= kMaxDepth || out.children.size() >= kMaxChildren)
            throw Malformed("a property has too many elements");
        out.children.push_back(readNode(tokens, budget, tag, depth + 1));
    }
}

// by Prostone
bool readVector(const Node& node, Vector3& out) {
    return node.number("X", out.x) && node.number("Y", out.y) && node.number("Z", out.z);
}
bool readVector(const Node& node, Vector2& out) { return node.number("X", out.x) && node.number("Y", out.y); }

bool readFrame(const Node& node, CFrame& out) {
    static constexpr const char* kKeys[] = {"R00", "R01", "R02", "R10", "R11", "R12", "R20", "R21", "R22"};
    if (!readVector(node, out.position))
        return false;
    for (size_t i = 0; i < 9; ++i)
        if (!node.number(kKeys[i], out.r[i]))
            return false;
    return true;
}

std::vector<float> readFloats(std::string_view text, Budget& budget) {
    std::vector<float> out;
    while (!(text = trim(text)).empty()) {
        size_t end = 0;
        while (end < text.size() && !blank(text[end]))
            ++end;
        float v = 0;
        if (!real(text.substr(0, end), v))
            return {};
        budget.take(2 * sizeof(float));
        out.push_back(v);
        text.remove_prefix(end);
    }
    return out;
}

class Reader {
public:
    Reader(std::string_view text, const Limits& limits, Document& out)
        : limits_(limits), budget_(limits.memory), tokens_(text, budget_), out_(out) {}

    void run() {
        Tag root = tokens_.next();
        if (root.kind != Tag::Start || root.name != "roblox")
            throw Malformed("the root element is not <roblox>");
        if (!root.attribute("version"))
            throw Malformed("the root element has no version");
        std::vector<int32_t> open;
        while (!root.empty) {
            Tag tag = tokens_.next();
            if (tag.kind == Tag::Finished)
                throw Malformed("an element is not closed");
            if (tag.kind == Tag::End) {
                if (tag.name != (open.empty() ? "roblox" : "Item"))
                    throw Malformed("an element is closed by another");
                if (open.empty())
                    break;
                open.pop_back();
            } else if (tag.name == "Item") {
                item(tag, open);
            } else if (tag.name == "Properties" && !open.empty()) {
                properties(tag, open.back());
            } else if (tag.name == "SharedStrings" && open.empty()) {
                sharedStrings(tag);
            } else if (tag.name == "Meta" && open.empty()) {
                const std::string* key = tag.attribute("name");
                std::string name = key ? *key : std::string();
                std::string text = readNode(tokens_, budget_, tag, 0).text;
                budget_.take(name.size() + 128);
                out_.metadata.emplace_back(std::move(name), std::move(text));
            } else {
                tokens_.skip(tag);
            }
        }
        for (const Pending& p : pending_)
            resolve(p);
    }

// made by Prostone - leakd.fr
private:
    struct Pending {
        size_t item, property;
        std::string key;
    };

    void item(const Tag& tag, std::vector<int32_t>& open) {
        const std::string* cls = tag.attribute("class");
        if (!cls)
            throw Malformed("an item has no class");
        if (out_.items.size() >= limits_.items)
            throw Malformed("too many instances");
        const std::string* referent = tag.attribute("referent");
        budget_.take(2 * sizeof(Item) + cls->size() + (referent ? referent->size() : 0) + 160);
        int32_t index = int32_t(out_.items.size());
        Item item{out_.intern(*cls)};
        item.parent = open.empty() ? -1 : open.back();
        out_.items.push_back(std::move(item));
        out_.order.push_back(index);
        if (referent)
            referents_.emplace(*referent, index);
        if (!tag.empty)
            open.push_back(index);
    }

    void properties(const Tag& start, int32_t item) {
        if (start.empty)
            return;
        const api::Class* cls = api::findClass(out_.nameOf(out_.items[item]));
        for (;;) {
            Tag tag = tokens_.next();
            if (tag.kind == Tag::Finished)
                throw Malformed("an element is not closed");
            if (tag.kind == Tag::End) {
                if (tag.name != "Properties")
                    throw Malformed("an element is closed by another");
                return;
            }
            const std::string* key = tag.attribute("name");
            if (!key) {
                tokens_.skip(tag);
                continue;
            }
            size_t before = budget_.left();
            Node node = readNode(tokens_, budget_, tag, 0);
            const XmlType* written = xmlTypeOfTag(tag.name);
            const XmlType* type = xmlTypeOfMember(cls, *key);
            if (!type || type->type == Type::SharedString || (written && written->type == Type::SharedString))
                type = written;
            Value value;
            std::string address;
            bool good = type && read(node, *type, value, address);
            budget_.restore(before);
            if (!good)
                continue;
            budget_.take(key->size() + 64);
            add(out_, budget_, size_t(item), out_.intern(*key), std::move(value));
            if (!address.empty()) {
                budget_.take(sizeof(Pending) * 2 + address.size());
                pending_.push_back({size_t(item), out_.items[item].properties.size() - 1, std::move(address)});
            }
        }
    }

// LeakD Env Logger
    bool read(const Node& node, const XmlType& xml, Value& out, std::string& address) {
        out.type = xml.type;
        std::string_view tag = xml.tag;
        switch (xml.type) {
        case Type::String:
            if (tag == "BinaryString") {
                std::string bytes;
                if (!fromBase64(node.text, bytes))
                    return false;
                out.data = std::move(bytes);
            } else if (tag == "ContentId" && !node.children.empty()) {
                const Node* url = node.child("url");
                out.data = std::string(trim(url ? std::string_view(url->text) : std::string_view()));
            } else {
                out.data = node.text;
            }
            return true;
        case Type::Content:
            if (const Node* uri = node.child("uri"); uri || (uri = node.child("url"))) {
                out.data = Content{1, std::string(trim(uri->text))};
            } else if (const Node* object = node.child("Ref")) {
                out.data = Content{2, {}};
                address = trim(object->text);
            } else {
                out.data = Content{};
            }
            out.number = -1;
            return true;
        case Type::Bool: {
            std::string_view text = trim(node.text);
            bool yes = sameWord(text, "true");
            out.data = yes;
            return yes || sameWord(text, "false");
        }
        case Type::Int32: {
            int32_t v = 0;
            bool ok = integer(node.text, v);
            out.number = v;
            return ok;
        }
        case Type::Enum: {
            uint32_t v = 0;
            bool ok = integer(node.text, v);
            out.number = v;
            return ok;
        }
        case Type::Int64: return integer(node.text, out.number);
        case Type::SecurityCapabilities: {
            uint64_t v = 0;
            bool ok = integer(node.text, v);
            out.number = int64_t(v);
            return ok;
        }
        case Type::Float32: {
            float v = 0;
            bool ok = real(node.text, v);
            out.data = double(v);
            return ok;
        }
        case Type::Float64: {
            double v = 0;
            bool ok = real(node.text, v);
            out.data = v;
            return ok;
        }
        case Type::Referent: {
            std::string_view text = trim(node.text);
            out.number = -1;
            if (text != "null" && text != "nil")
                address = text;
            return true;
        }
        case Type::SharedString:
            out.data = std::string();
            address = trim(node.text);
            return true;
        case Type::BrickColor: {
            uint32_t v = 0;
            bool ok = integer(node.text, v);
            out.data = BrickColor{uint16_t(v > 0xFFFF ? 0 : v)};
            return ok;
        }
        case Type::Color3: {
            Color3 v;
            bool ok = node.number("R", v.r) && node.number("G", v.g) && node.number("B", v.b);
            if (uint32_t packed = 0; !ok && node.children.empty() && integer(node.text, packed)) {
                v = unpackColor(packed);
                ok = true;
            }
            out.data = v;
            return ok;
        }
        case Type::Color3uint8: {
            uint32_t packed = 0;
            bool ok = integer(node.text, packed);
            out.data = unpackColor(packed);
            return ok;
        }
        case Type::Vector2: {
            Vector2 v;
            bool ok = readVector(node, v);
            out.data = v;
            return ok;
        }
        case Type::Vector3: {
            Vector3 v;
            out.data = readVector(node, v) ? v : Vector3{};
            return true;
        }
        case Type::Vector3int16: {
            Vector3int16 v;
            bool ok = node.number("X", v.x) && node.number("Y", v.y) && node.number("Z", v.z);
            out.data = v;
            return ok;
        }
        case Type::CFrame: {
            CFrame v;
            bool ok = readFrame(node, v);
            out.data = v;
            return ok;
        }
        case Type::OptionalCFrame: {
            const Node* there = node.child("CFrame");
            CFrame v;
            if (there && !readFrame(*there, v))
                return false;
            out.data = there ? Variant(v) : Variant();
            return true;
        }
        case Type::UDim: {
            UDim v;
            bool ok = node.number("S", v.scale) && node.number("O", v.offset);
            out.data = v;
            return ok;
        }
        case Type::UDim2: {
            UDim2 v;
            bool ok = node.number("XS", v.x.scale) && node.number("XO", v.x.offset) && node.number("YS", v.y.scale) &&
                      node.number("YO", v.y.offset);
            out.data = v;
            return ok;
        }
        case Type::Rect: {
            const Node *low = node.child("min"), *high = node.child("max");
            Rect v;
            bool ok = low && high && readVector(*low, v.min) && readVector(*high, v.max);
            out.data = v;
            return ok;
        }
        case Type::Ray: {
            const Node *from = node.child("origin"), *to = node.child("direction");
            Ray v;
            bool ok = from && to && readVector(*from, v.origin) && readVector(*to, v.direction);
            out.data = v;
            return ok;
        }
        case Type::NumberRange: {
            std::vector<float> v = readFloats(node.text, budget_);
            if (v.size() != 2)
                return false;
            out.data = NumberRange{v[0], v[1]};
            return true;
        }
        case Type::NumberSequence: {
            std::vector<float> v = readFloats(node.text, budget_);
            NumberSequence sequence;
            for (size_t i = 0; i + 2 < v.size(); i += 3)
                sequence.keypoints.push_back({v[i], v[i + 1], v[i + 2]});
            out.data = std::move(sequence);
            return !v.empty() && v.size() % 3 == 0;
        }
        case Type::ColorSequence: {
            std::vector<float> v = readFloats(node.text, budget_);
            ColorSequence sequence;
            for (size_t i = 0; i + 4 < v.size(); i += 5)
                sequence.keypoints.push_back({v[i], {v[i + 1], v[i + 2], v[i + 3]}});
            out.data = std::move(sequence);
            return !v.empty() && v.size() % 5 == 0;
        }
        case Type::Faces:
        case Type::Axes: {
            uint32_t bits = 0;
            bool faces = xml.type == Type::Faces;
            bool ok = node.number(faces ? "faces" : "axes", bits);
            out.data = faces ? Variant(Faces{uint8_t(bits & 63)}) : Variant(Axes{uint8_t(bits & 7)});
            return ok;
        }
        case Type::PhysicalProperties: {
            const Node* custom = node.child("CustomPhysics");
            if (!custom)
                return false;
            if (!sameWord(trim(custom->text), "true"))
                return true;
            PhysicalProperties v;
            bool ok = node.number("Density", v.density) && node.number("Friction", v.friction) &&
                      node.number("Elasticity", v.elasticity) && node.number("FrictionWeight", v.frictionWeight) &&
                      node.number("ElasticityWeight", v.elasticityWeight);
            if (!node.number("AcousticAbsorption", v.acousticAbsorption))
                v.acousticAbsorption = 1.0f;
            out.data = v;
            return ok;
        }
        case Type::Font: {
            const Node* family = node.child("Family");
            const Node* url = family ? family->child("url") : nullptr;
            Font v;
            v.family = trim(url ? std::string_view(url->text) : std::string_view());
            if (!node.number("Weight", v.weight))
                v.weight = 400;
            if (const Node* style = node.child("Style"))
                v.style = trim(style->text) == "Italic" ? 1 : 0;
            out.data = std::move(v);
            return family != nullptr;
        }
        case Type::UniqueId: {
            uint64_t random = 0;
            std::string_view text = trim(node.text);
            if (text.size() != 32 || !integer(text.substr(0, 16), random, 16))
                return false;
            uint32_t time = 0, index = 0;
            if (!integer(text.substr(16, 8), time, 16) || !integer(text.substr(24, 8), index, 16))
                return false;
            std::string bytes;
            for (int k = 3; k >= 0; --k)
                bytes += char(index >> 8 * k);
            for (int k = 3; k >= 0; --k)
                bytes += char(time >> 8 * k);
            for (int k = 7; k >= 0; --k)
                bytes += char(std::rotl(random, 1) >> 8 * k);
            out.data = std::move(bytes);
            return true;
        }
        default: return false;
        }
    }

// by LeakD
    static Color3 unpackColor(uint32_t v) {
        auto part = [](uint32_t c) { return float(c & 255) / 255.0f; };
        return {part(v >> 16), part(v >> 8), part(v)};
    }

    void sharedStrings(const Tag& start) {
        if (start.empty)
            return;
        for (;;) {
            Tag tag = tokens_.next();
            if (tag.kind == Tag::Finished)
                throw Malformed("an element is not closed");
            if (tag.kind == Tag::End) {
                if (tag.name != "SharedStrings")
                    throw Malformed("an element is closed by another");
                return;
            }
            const std::string* key = tag.attribute("md5");
            std::string address = key ? *key : std::string(), bytes;
            Node node = readNode(tokens_, budget_, tag, 0);
            if (tag.name != "SharedString" || !key || !fromBase64(node.text, bytes))
                continue;
            budget_.take(address.size() + bytes.size() + 160);
            shared_.emplace(std::move(address), std::move(bytes));
        }
    }

    void resolve(const Pending& p) {
        Value& value = out_.items[p.item].properties[p.property].value;
        if (value.type == Type::SharedString) {
            if (auto it = shared_.find(p.key); it != shared_.end()) {
                budget_.take(it->second.size());
                value.data = it->second;
            }
        } else if (auto it = referents_.find(p.key); it != referents_.end()) {
            value.number = it->second;
        }
    }

    const Limits& limits_;
    Budget budget_;
    Tokens tokens_;
    Document& out_;
    std::unordered_map<std::string, int32_t> referents_;
    std::unordered_map<std::string, std::string> shared_;
    std::vector<Pending> pending_;
};

// Discord: prostone_hel - leakd.fr
}

bool readXml(std::string_view file, const Limits& limits, Document& out, std::string& error) {
    out = {};
    try {
        if (file.size() > limits.file)
            throw Malformed("the file is too large");
        Reader(file, limits, out).run();
        return true;
    } catch (const Malformed& e) {
        error = e.what();
    }
    out = {};
    return false;
}

}
