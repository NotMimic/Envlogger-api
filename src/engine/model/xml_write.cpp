// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/model/detail.h"
#include "engine/model/xml_types.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace rbx::model {
namespace {

using namespace detail;

std::string number(double v, int digits) {
    if (std::isnan(v))
        return "NAN";
    if (std::isinf(v))
        return v < 0 ? "-INF" : "INF";
    char text[64];
    int length = std::snprintf(text, sizeof text, "%.*g", digits, v);
    return std::string(text, size_t(std::max(length, 0)));
}
std::string number(float v) { return number(v, 9); }

class Writer {
public:
    Writer(const Document& document, size_t maxSize) : document_(document), max_(maxSize) {}

    std::string run() {
        out_ = "<roblox xmlns:xmime=\"http://www.w3.org/2005/05/xmlmime\" "
               "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
               "xsi:noNamespaceSchemaLocation=\"http://www.roblox.com/roblox.xsd\" version=\"4\">\n"
               "\t<Meta name=\"ExplicitAutoJoints\">true</Meta>\n\t<External>null</External>\n\t<External>nil</External>\n";
        const std::vector<Item>& items = document_.items;
        std::vector<std::vector<int32_t>> children(items.size());
        std::vector<int32_t> roots;
        for (int32_t item : document_.order)
            (items[item].parent < 0 ? roots : children[items[item].parent]).push_back(item);
        std::vector<std::pair<int32_t, size_t>> open;
        for (int32_t root : roots) {
            begin(root, 1);
            open.emplace_back(root, 0);
            while (!open.empty()) {
                if (out_.size() > max_)
                    return {};
                auto& [item, done] = open.back();
                if (done < children[item].size()) {
                    int32_t next = children[item][done++];
                    begin(next, open.size() + 1);
                    open.emplace_back(next, 0);
                } else {
                    indent(open.size());
                    out_ += "</Item>\n";
                    open.pop_back();
                }
            }
        }
        if (!shared_.empty()) {
            out_ += "\t<SharedStrings>\n";
            for (const auto& [text, id] : shared_) {
                if (out_.size() > max_)
                    return {};
                out_ += "\t\t<SharedString md5=\"" + id + "\">" + base64(text) + "</SharedString>\n";
            }
            out_ += "\t</SharedStrings>\n";
        }
        out_ += "</roblox>\n";
        return out_.size() > max_ ? std::string() : std::move(out_);
    }

// by LeakD - leakd.fr
private:
    void indent(size_t depth) { out_.append(std::min<size_t>(depth, 32), '\t'); }

    void escape(std::string_view text) {
        for (char c : text) {
            switch (c) {
            case '&': out_ += "&amp;"; break;
            case '<': out_ += "&lt;"; break;
            case '>': out_ += "&gt;"; break;
            case '"': out_ += "&quot;"; break;
            default:
                if (uint8_t(c) < 32 && c != '\n' && c != '\t' && c != '\r')
                    out_ += "&#" + std::to_string(int(uint8_t(c))) + ";";
                else
                    out_ += c;
            }
        }
    }

    void begin(int32_t index, size_t depth) {
        const Item& item = document_.items[index];
        indent(depth);
        out_ += "<Item class=\"";
        escape(document_.nameOf(item));
        out_ += "\" referent=\"RBX" + std::to_string(index) + "\">\n";
        indent(depth + 1);
        out_ += "<Properties>\n";
        const api::Class* cls = api::findClass(document_.nameOf(item));
        std::vector<const Property*> sorted;
        for (const Property& p : item.properties)
            sorted.push_back(&p);
        std::sort(sorted.begin(), sorted.end(),
            [&](const Property* a, const Property* b) { return document_.names[a->name] < document_.names[b->name]; });
        for (const Property* p : sorted) {
            if (out_.size() > max_)
                return;
            property(document_.names[p->name], p->value, cls, depth + 2);
        }
        indent(depth + 1);
        out_ += "</Properties>\n";
    }

    void field(size_t depth, const char* name, const std::string& text) {
        indent(depth);
        out_ += std::string("<") + name + ">" + text + "</" + name + ">\n";
    }

// leakd.fr
    void vector(size_t depth, const Vector3& v) {
        field(depth, "X", number(v.x));
        field(depth, "Y", number(v.y));
        field(depth, "Z", number(v.z));
    }

    void vector(size_t depth, const Vector2& v) {
        field(depth, "X", number(v.x));
        field(depth, "Y", number(v.y));
    }

    void frame(size_t depth, const CFrame& v) {
        vector(depth, v.position);
        for (int i = 0; i < 9; ++i)
            field(depth, ("R" + std::to_string(i / 3) + std::to_string(i % 3)).c_str(), number(v.r[i]));
    }

    void property(const std::string& name, const Value& value, const api::Class* cls, size_t depth) {
        const XmlType* xml = nullptr;
        for (const XmlType& t : kXmlTypes)
            if (t.type == value.type) {
                xml = &t;
                break;
            }
        if (!xml)
            return;
        if (value.type == Type::String)
            if (const XmlType* known = xmlTypeOfMember(cls, name); known && known->type == Type::String)
                xml = known;
        const char* tag = value.type == Type::BrickColor ? "int" : xml->tag;
        indent(depth);
        out_ += std::string("<") + tag + " name=\"";
        escape(name);
        out_ += "\">";
        body(value, xml->tag, depth);
        out_ += std::string("</") + tag + ">\n";
    }

    template <class Write>
    void lines(size_t depth, Write write) {
        out_ += '\n';
        write(depth + 1);
        indent(depth);
    }

// by Prostone
    static uint32_t channel(float v) { return uint32_t(std::min(std::max(v, 0.0f), 1.0f) * 255.0f + 0.5f); }

    void body(const Value& value, std::string_view tag, size_t depth) {
        const Variant& data = value.data;
        if (const std::string* text = std::get_if<std::string>(&data)) {
            if (value.type == Type::SharedString) {
                auto it = shared_.try_emplace(*text, "shared" + std::to_string(shared_.size())).first;
                out_ += it->second;
            } else if (value.type == Type::UniqueId) {
                uniqueId(*text);
            } else if (tag == "BinaryString") {
                out_ += base64(*text);
            } else if (tag == "ContentId") {
                out_ += text->empty() ? "<null></null>" : "<url>";
                escape(*text);
                out_ += text->empty() ? "" : "</url>";
            } else if (tag == "ProtectedString" && text->find("]]>") == std::string::npos && text->find('\0') == std::string::npos) {
                out_ += "<![CDATA[" + *text + "]]>";
            } else {
                escape(*text);
            }
        } else if (const bool* v = std::get_if<bool>(&data)) {
            out_ += *v ? "true" : "false";
        } else if (const double* v = std::get_if<double>(&data)) {
            out_ += number(*v, value.type == Type::Float64 ? 17 : 9);
        } else if (const Vector3* v = std::get_if<Vector3>(&data)) {
            lines(depth, [&](size_t d) { vector(d, *v); });
        } else if (const Vector2* v = std::get_if<Vector2>(&data)) {
            lines(depth, [&](size_t d) { vector(d, *v); });
        } else if (const Vector3int16* v = std::get_if<Vector3int16>(&data)) {
            lines(depth, [&](size_t d) {
                field(d, "X", std::to_string(v->x));
                field(d, "Y", std::to_string(v->y));
                field(d, "Z", std::to_string(v->z));
            });
        } else if (const CFrame* v = std::get_if<CFrame>(&data)) {
            lines(depth, [&](size_t d) {
                if (value.type != Type::OptionalCFrame)
                    return frame(d, *v);
                indent(d);
                out_ += "<CFrame>\n";
                frame(d + 1, *v);
                indent(d);
                out_ += "</CFrame>\n";
            });
        } else if (const Color3* v = std::get_if<Color3>(&data)) {
            if (value.type == Type::Color3uint8)
                out_ += std::to_string(0xFF000000u | channel(v->r) << 16 | channel(v->g) << 8 | channel(v->b));
            else
                lines(depth, [&](size_t d) {
                    field(d, "R", number(v->r));
                    field(d, "G", number(v->g));
                    field(d, "B", number(v->b));
                });
        } else if (const UDim* v = std::get_if<UDim>(&data)) {
            lines(depth, [&](size_t d) {
                field(d, "S", number(v->scale));
                field(d, "O", std::to_string(v->offset));
            });
        } else if (const UDim2* v = std::get_if<UDim2>(&data)) {
            lines(depth, [&](size_t d) {
                field(d, "XS", number(v->x.scale));
                field(d, "XO", std::to_string(v->x.offset));
                field(d, "YS", number(v->y.scale));
                field(d, "YO", std::to_string(v->y.offset));
            });
        } else if (const Rect* v = std::get_if<Rect>(&data)) {
            lines(depth, [&](size_t d) {
                nested(d, "min", v->min);
                nested(d, "max", v->max);
            });
        } else if (const Ray* v = std::get_if<Ray>(&data)) {
            lines(depth, [&](size_t d) {
                nested(d, "origin", v->origin);
                nested(d, "direction", v->direction);
            });
        } else if (const NumberRange* v = std::get_if<NumberRange>(&data)) {
            out_ += number(v->min) + " " + number(v->max) + " ";
        } else if (const NumberSequence* v = std::get_if<NumberSequence>(&data)) {
            for (const NumberSequenceKeypoint& k : v->keypoints)
                out_ += number(k.time) + " " + number(k.value) + " " + number(k.envelope) + " ";
        } else if (const ColorSequence* v = std::get_if<ColorSequence>(&data)) {
            for (const ColorSequenceKeypoint& k : v->keypoints)
                out_ += number(k.time) + " " + number(k.value.r) + " " + number(k.value.g) + " " + number(k.value.b) + " 0 ";
        } else if (const BrickColor* v = std::get_if<BrickColor>(&data)) {
            out_ += std::to_string(v->number);
        } else if (const Faces* v = std::get_if<Faces>(&data)) {
            lines(depth, [&](size_t d) { field(d, "faces", std::to_string(v->bits)); });
        } else if (const Axes* v = std::get_if<Axes>(&data)) {
            lines(depth, [&](size_t d) { field(d, "axes", std::to_string(v->bits)); });
        } else if (value.type == Type::PhysicalProperties) {
            const PhysicalProperties* v = std::get_if<PhysicalProperties>(&data);
            lines(depth, [&](size_t d) {
                field(d, "CustomPhysics", v ? "true" : "false");
                if (!v)
                    return;
                field(d, "Density", number(v->density));
                field(d, "Friction", number(v->friction));
                field(d, "Elasticity", number(v->elasticity));
                field(d, "FrictionWeight", number(v->frictionWeight));
                field(d, "ElasticityWeight", number(v->elasticityWeight));
                field(d, "AcousticAbsorption", number(v->acousticAbsorption));
            });
        } else if (const Font* v = std::get_if<Font>(&data)) {
            lines(depth, [&](size_t d) {
                indent(d);
                out_ += "<Family><url>";
                escape(v->family);
                out_ += "</url></Family>\n";
                field(d, "Weight", std::to_string(v->weight));
                field(d, "Style", v->style == 1 ? "Italic" : "Normal");
            });
        } else if (const Content* v = std::get_if<Content>(&data)) {
            if (v->sourceType == 1) {
                out_ += "<uri>";
                escape(v->uri);
                out_ += "</uri>";
            } else if (v->sourceType == 2) {
                out_ += "<Ref>";
                referent(value.number);
                out_ += "</Ref>";
            } else {
                out_ += "<null></null>";
            }
        } else if (value.type == Type::Referent) {
            referent(value.number);
        } else if (value.type == Type::SecurityCapabilities) {
            out_ += std::to_string(uint64_t(value.number));
        } else if (value.type != Type::OptionalCFrame) {
            out_ += std::to_string(value.number);
        }
    }

// made by Prostone - leakd.fr
    void referent(int64_t item) {
        bool there = item >= 0 && size_t(item) < document_.items.size();
        out_ += there ? "RBX" + std::to_string(item) : "null";
    }

    template <class V>
    void nested(size_t depth, const char* name, const V& v) {
        indent(depth);
        out_ += std::string("<") + name + ">\n";
        vector(depth + 1, v);
        indent(depth);
        out_ += std::string("</") + name + ">\n";
    }

    void uniqueId(const std::string& bytes) {
        auto read = [&](size_t at, size_t count) {
            uint64_t v = 0;
            for (size_t k = 0; k < count; ++k)
                v = v << 8 | (at + k < bytes.size() ? uint8_t(bytes[at + k]) : 0);
            return v;
        };
        char text[33];
        std::snprintf(text, sizeof text, "%016llx%08x%08x", (unsigned long long)std::rotr(read(8, 8), 1), uint32_t(read(4, 4)),
            uint32_t(read(0, 4)));
        out_ += text;
    }

    const Document& document_;
    size_t max_;
    std::string out_;
    std::map<std::string, std::string, std::less<>> shared_;
};

}

std::string writeXml(const Document& document, size_t maxSize) {
    return Writer(document, maxSize).run();
}

}
