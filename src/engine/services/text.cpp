// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"
#include "engine/services/gui_internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace rbx::services {
namespace {

#include "engine/services/font_metrics.inc"

constexpr double kLegacyScale = 1.5;
constexpr size_t kMaxTextChars = 16384;
constexpr double kSmallCaps = 0.88;
constexpr double kCjk = 0.67475;

struct Style {
    std::string family;
    int weight = 400;
    bool italic = false;
    double size = 14;
    bool uppercase = false;
    bool smallCaps = false;
    bool boldTag = false;
};

std::string familyName(const std::string& url) {
    size_t slash = url.find_last_of('/');
    std::string name = slash == std::string::npos ? url : url.substr(slash + 1);
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
        name.resize(name.size() - 5);
    return name;
}

bool isLegacy(const std::string& family) { return family == "LegacyArial" || family == "LegacyArimo"; }

const FaceMetrics& faceFor(const Style& style) {
    const FamilyFace* best = nullptr;
    int bestCost = 0;
    for (std::string_view family : {std::string_view(style.family), std::string_view("SourceSansPro")}) {
        for (const FamilyFace& face : kFamilyFaces) {
            if (family != face.family)
                continue;
            int cost = std::abs(int(face.weight) - style.weight) + (bool(face.italic) != style.italic ? 1000 : 0);
            if (!best || cost < bestCost) {
                best = &face;
                bestCost = cost;
            }
        }
        if (best)
            break;
    }
    return kFaces[best->face];
}

// leakd.fr
int glyphIndex(uint32_t code) {
    int base = 0;
    for (auto [first, last] : kGlyphRanges) {
        if (code >= first && code <= last)
            return base + int(code - first);
        base += int(last - first) + 1;
    }
    return -1;
}

const FaceMetrics& fallbackFace() {
    static const FaceMetrics& face = faceFor({"SourceSansPro"});
    return face;
}

template <class Metrics>
double scaleOf(const Metrics& face, double line) {
    double gap = std::ceil(face.gap * (line + 1) / (face.body + face.gap) * 64 - 1e-9);
    return ((line + 1) * 64 - gap) / face.body;
}

bool isEmoji(uint32_t code) {
    return std::any_of(std::begin(kEmojiRanges), std::end(kEmojiRanges),
        [&](const auto& range) { return code >= range.first && code <= range.second; });
}

double nearest(double v) { return std::floor(v + 0.5); }

double kerningUnits(const FaceMetrics& face, uint32_t first, uint32_t second) {
    if (first < 0x20 || first > 0x7E || second < 0x20 || second > 0x7E || !face.columns)
        return 0;
    return kKerning[face.kern + size_t(face.left[first - 0x20]) * face.columns + face.right[second - 0x20]];
}

uint32_t nextCode(std::string_view s, size_t& i) {
    unsigned char c = s[i++];
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t code = extra == 3 ? c & 7 : extra == 2 ? c & 15 : extra == 1 ? c & 31 : c;
    for (int k = 0; k < extra && i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80; ++k)
        code = code << 6 | (s[i++] & 0x3F);
    return code;
}

struct Glyph {
    uint32_t code;
    int64_t advance;
    double height;
};

// by Prostone
double lineOf(const Style& style) {
    return isLegacy(style.family) ? std::floor(style.size * kLegacyScale) : style.size;
}

void addText(std::vector<Glyph>& out, std::string_view text, const Style& style) {
    bool emboldened = isLegacy(style.family) && style.boldTag;
    Style drawn = style;
    if (emboldened)
        drawn.weight = 400;
    const FaceMetrics& face = faceFor(drawn);
    const FaceMetrics& fallback = fallbackFace();
    const double line = lineOf(style), own = scaleOf(face, line), other = scaleOf(fallback, line);
    const double kernScale = nearest(own * face.unitsPerEm);
    const int space = glyphIndex(' ');
    size_t begin = out.size();
    uint32_t before = 0;
    auto add = [&](uint32_t code, double advance, bool kerns) {
        out.push_back({code, int64_t(advance), line});
        before = kerns ? code : 0;
    };
    for (size_t i = 0; i < text.size() && out.size() < kMaxTextChars;) {
        const Ligature* joined = nullptr;
        if (!style.uppercase && !style.smallCaps)
            for (int k = face.ligature; k < face.ligature + face.ligatures && !joined; ++k)
                if (text.substr(i).starts_with(kLigatures[k].text))
                    joined = &kLigatures[k];
        if (joined) {
            std::string_view letters(joined->text);
            add(uint32_t(letters.back()), nearest(joined->advance * own), true);
            i += letters.size();
            continue;
        }
        uint32_t code = nextCode(text, i);
        double scale = 1.0;
        if ((style.uppercase || style.smallCaps) && code >= 'a' && code <= 'z') {
            scale = style.smallCaps ? kSmallCaps : 1.0;
            code -= 32;
        }
        int index = glyphIndex(code);
        if (code == '\n') {
            add(code, 0, false);
        } else if (code == '\t') {
            add(code, 256 * nearest(nearest(face.advance[space] * own) / 64), false);
        } else if (code == '\r' && i < text.size() && text[i] == '\n') {
            add(code, nearest(fallback.advance[space] * other), false);
        } else if (code == '\r') {
            const FaceMetrics& from = face.carriage ? face : faceFor({"Arimo"});
            add(code, nearest(from.carriage * scaleOf(from, line)), false);
        } else if (index >= 0 && face.advance[index]) {
            if (before && scale == 1)
                out.back().advance += int64_t(std::floor(kerningUnits(face, before, code) * kernScale / face.unitsPerEm));
            add(code, nearest(face.advance[index] * own * scale), scale == 1);
        } else if (code < 0x20 || (code >= 0x300 && code < 0x370) || (code >= 0x200B && code <= 0x200D) ||
                   (code >= 0xFE00 && code <= 0xFE0F) || code == 0xFEFF) {
            add(code, 0, false);
        } else {
            if (index >= 0 && fallback.advance[index])
                add(code, nearest(fallback.advance[index] * other), false);
            else if (isEmoji(code))
                add(code, nearest(kEmoji.advance * scaleOf(kEmoji, line)), false);
            else
                add(code, code >= 0x1100 ? nearest(kCjk * (line + 1) * 64) : nearest(fallback.unitsPerEm * 0.5 * other), false);
        }
    }
    if (emboldened && out.size() > begin)
        out.back().advance += 64;
}

// made by Prostone - leakd.fr
double roundSize(double size) {
    if (!(size > 0) || !std::isfinite(size))
        return 0;
    return std::min(std::floor(size + 0.5), 1e5);
}

std::optional<std::string> attribute(std::string_view tag, std::string_view name) {
    for (size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
        size_t eq = at + name.size();
        while (eq < tag.size() && tag[eq] == ' ')
            ++eq;
        if (at == 0 || tag[at - 1] != ' ' || eq >= tag.size() || tag[eq] != '=')
            continue;
        ++eq;
        while (eq < tag.size() && tag[eq] == ' ')
            ++eq;
        if (eq >= tag.size() || (tag[eq] != '"' && tag[eq] != '\''))
            return std::nullopt;
        size_t end = tag.find(tag[eq], eq + 1);
        if (end == std::string_view::npos)
            return std::nullopt;
        return std::string(tag.substr(eq + 1, end - eq - 1));
    }
    return std::nullopt;
}

void appendUtf8(std::string& out, uint32_t code) {
    if (code < 0x80) {
        out += char(code);
    } else if (code < 0x800) {
        out += char(0xC0 | code >> 6);
        out += char(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += char(0xE0 | code >> 12);
        out += char(0x80 | (code >> 6 & 0x3F));
        out += char(0x80 | (code & 0x3F));
    } else {
        out += char(0xF0 | code >> 18);
        out += char(0x80 | (code >> 12 & 0x3F));
        out += char(0x80 | (code >> 6 & 0x3F));
        out += char(0x80 | (code & 0x3F));
    }
}

std::string decodeEntity(std::string_view text, size_t& i) {
    static constexpr std::pair<std::string_view, char> named[] = {
        {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&amp;", '&'}};
    std::string_view rest = text.substr(i);
    for (auto [name, c] : named)
        if (rest.starts_with(name)) {
            i += name.size();
            return std::string(1, c);
        }
    size_t end = rest.substr(0, 11).find(';');
    if (rest.size() > 3 && rest[1] == '#' && end != std::string_view::npos) {
        bool hex = rest[2] == 'x';
        std::string digits(rest.substr(hex ? 3 : 2, end - (hex ? 3 : 2)));
        char* stop = nullptr;
        unsigned long code = std::strtoul(digits.c_str(), &stop, hex ? 16 : 10);
        if (!digits.empty() && !*stop && code > 0 && code <= 0x10FFFF) {
            std::string out;
            appendUtf8(out, uint32_t(code));
            i += end + 1;
            return out;
        }
    }
    ++i;
    return "&";
}

// LeakD Env Logger
struct RichText {
    std::vector<Glyph> glyphs;
    std::string plain;
};

bool isTagName(std::string_view name) {
    return !name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum((unsigned char)c); });
}

std::optional<RichText> parseRich(std::string_view text, const Style& base) {
    RichText out;
    std::vector<std::pair<std::string, Style>> open;
    Style style = base;
    std::string pending;
    auto flush = [&] {
        addText(out.glyphs, pending, style);
        out.plain += pending;
        pending.clear();
    };
    if (text.size() > 4 * kMaxTextChars)
        return std::nullopt;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '&') {
            pending += decodeEntity(text, i);
            continue;
        }
        if (text[i] != '<') {
            pending += text[i++];
            continue;
        }
        if (text.substr(i).starts_with("<!--")) {
            size_t end = text.find("-->", i + 4);
            if (end == std::string_view::npos)
                return std::nullopt;
            i = end + 3;
            continue;
        }
        size_t end = text.find('>', i);
        if (end == std::string_view::npos)
            return std::nullopt;
        std::string_view tag = text.substr(i + 1, end - i - 1);
        i = end + 1;
        bool closing = !tag.empty() && tag.front() == '/';
        if (closing)
            tag.remove_prefix(1);
        bool selfClosing = !tag.empty() && tag.back() == '/';
        if (selfClosing)
            tag.remove_suffix(1);
        std::string name(tag.substr(0, tag.find(' ')));
        if (!isTagName(name))
            return std::nullopt;
        flush();
        if (closing) {
            if (open.empty() || open.back().first != name)
                return std::nullopt;
            style = open.back().second;
            open.pop_back();
            continue;
        }
        if (name == "br") {
            addText(out.glyphs, "\n", style);
            out.plain += "\n";
            continue;
        }
        Style next = style;
        if (name == "b") {
            next.weight = 700;
            next.boldTag = true;
        } else if (name == "i") {
            next.italic = true;
        } else if (name == "uc" || name == "uppercase") {
            next.uppercase = true;
        } else if (name == "sc" || name == "smallcaps") {
            next.smallCaps = true;
        } else if (name == "font") {
            if (auto size = attribute(tag, "size"))
                next.size = roundSize(std::strtod(size->c_str(), nullptr));
            if (auto face = attribute(tag, "face")) {
                const api::Enum* fonts = api::findEnum("Font");
                if (const api::EnumItem* item = fonts ? fonts->byName(*face) : nullptr)
                    if (std::optional<Font> font = dt::fontFromEnumValue(item->value)) {
                        next.family = familyName(font->family);
                        next.weight = font->weight;
                        next.italic = font->style == 1;
                    }
            }
            if (auto family = attribute(tag, "family"))
                next.family = familyName(*family);
            if (auto weight = attribute(tag, "weight"))
                if (int w = std::atoi(weight->c_str()); w >= 100 && w <= 900)
                    next.weight = w;
                else if (*weight == "bold")
                    next.weight = 700;
        }
        if (!selfClosing) {
            if (open.size() >= 64)
                return std::nullopt;
            open.emplace_back(name, style);
            style = next;
        }
    }
    flush();
    if (!open.empty())
        return std::nullopt;
    return out;
}

// by LeakD
struct Extent {
    double width = 0, height = 0;
    int lines = 0;
    bool brokeWord = false;
};

bool isSpace(uint32_t c) { return c == ' ' || c == '\t'; }

struct Lines {
    const std::vector<Glyph>& glyphs;
    double wrap;
    std::vector<int64_t> pen;
    std::vector<std::pair<size_t, size_t>> lines;
    bool brokeWord = false;

    Lines(const std::vector<Glyph>& text, double width) : glyphs(text), wrap(width) {
        pen.reserve(glyphs.size() + 1);
        pen.push_back(0);
        for (const Glyph& g : glyphs)
            pen.push_back(pen.back() + g.advance);
    }

    int64_t width(size_t first, size_t last) const { return ((pen[last] + 32) >> 6) - ((pen[first] + 32) >> 6); }
    bool fits(size_t first, size_t last) const { return double(width(first, last)) <= wrap; }

    void paragraph(size_t i, size_t end) {
        size_t start = i, at = i;
        bool fresh = true;
        auto endLine = [&](size_t last, size_t next) {
            lines.emplace_back(start, last);
            start = next;
        };
        auto hang = [&](size_t word) { return !fits(start, start + 1) && !fits(at, word); };
        while (at < end) {
            size_t word = at;
            while (word < end && isSpace(glyphs[word].code))
                ++word;
            size_t stop = word;
            while (stop < end && !isSpace(glyphs[stop].code))
                ++stop;
            if (word == stop) {
                if (at == start || fits(start, word) || hang(word))
                    at = word;
                break;
            }
            if (!fits(start, stop)) {
                if (fits(word, stop)) {
                    if (word > start)
                        endLine(at, word);
                } else {
                    brokeWord = true;
                    if (word > at) {
                        fresh = false;
                        if (!hang(word))
                            endLine(at, word);
                    }
                    for (size_t g = word; g < stop; ++g) {
                        if (!fits(start, g + 1) && (g > start || fresh))
                            endLine(g, g);
                        fresh = false;
                    }
                }
            }
            at = stop;
            fresh = false;
        }
        lines.emplace_back(start, at);
    }
};

// Discord: prostone_hel - leakd.fr
Extent layout(const std::vector<Glyph>& glyphs, double wrap, double lineHeight, double defaultHeight, double maxHeight) {
    Extent out;
    Lines text(glyphs, wrap);
    bool full = false;
    for (size_t i = 0;;) {
        size_t end = i;
        while (end < glyphs.size() && glyphs[end].code != '\n')
            ++end;
        size_t first = text.lines.size();
        if (wrap > 0)
            text.paragraph(i, end);
        else
            text.lines.emplace_back(i, end);
        for (size_t line = first; line < text.lines.size(); ++line) {
            auto [from, to] = text.lines[line];
            double height = line + 1 == text.lines.size() && end < glyphs.size() ? glyphs[end].height : 0;
            for (size_t g = from; g < to; ++g)
                height = std::max(height, glyphs[g].height);
            if (height <= 0)
                height = defaultHeight;
            double added = line ? height * lineHeight : height;
            if (maxHeight > 0 && line && (full || out.height + added > maxHeight))
                full = true;
            else
                out.height += added;
            out.width = std::max(out.width, double(text.width(from, to)));
        }
        if (end >= glyphs.size())
            break;
        i = end + 1;
    }
    out.lines = int(text.lines.size());
    out.brokeWord = text.brokeWord;
    return out;
}

Vector2 bounds(const Extent& e) {
    return {float(std::max(0.0, e.width)), float(e.height)};
}

struct Text {
    std::vector<Glyph> glyphs;
    std::string plain;
};

// by LeakD - leakd.fr
Text shape(const std::string& text, const Style& style, bool rich) {
    Text out;
    if (rich)
        if (std::optional<RichText> parsed = parseRich(text, style))
            return {std::move(parsed->glyphs), std::move(parsed->plain)};
    addText(out.glyphs, text, style);
    out.plain = text;
    return out;
}

Font fontOf(const Instance& inst, const char* property) {
    Variant v = getProperty(inst, property);
    const Font* font = std::get_if<Font>(&v);
    return font ? *font : Font{};
}

int getTextSize(lua_State* L) {
    std::optional<Variant> frame = lua_isnoneornil(L, 5) ? std::nullopt : dt::toVariant(L, 5);
    if (lua_isnoneornil(L, 5))
        missingArgument(L, 4);
    const Vector2* limit = frame ? std::get_if<Vector2>(&*frame) : nullptr;
    if (!limit)
        castError(L, 5, "Vector2");
    const api::EnumItem* item = checkEnum(L, 4, "Font");
    if (std::string_view(item->name) == "Unknown")
        raiseError(L, "Enum.Font.Unknown can't be passed to TextService:GetTextSize()");
    double size = checkNumber(L, 3, "int");
    std::string text = lua_istable(L, 2) ? "{}" : checkString(L, 2);

    Font font = dt::fontFromEnumValue(item->value).value_or(Font{});
    Style style{familyName(font.family), font.weight, false, roundSize(size)};
    std::vector<Glyph> glyphs;
    addText(glyphs, text, style);
    double wrap = limit->x > 0 && std::isfinite(limit->x) ? limit->x : 0;
    double tallest = wrap > 0 && limit->y > 0 && std::isfinite(limit->y) ? limit->y : 0;
    Extent e = layout(glyphs, wrap, 1.0, lineOf(style), tallest);
    dt::push(L, bounds(e));
    return 1;
}

bool familyKnown(const std::string& family) {
    for (const FamilyName& entry : kFamilyNames)
        if (family == entry.family)
            return true;
    return false;
}

// leakd.fr
struct LoadedFaces {
    std::set<const FaceMetrics*> faces;
};

int getTextBounds(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!toInstance(L, 2))
        raiseError(L, "Unable to cast value to Object");
    if (!toInstance(L, 2)->isA("GetTextBoundsParams"))
        raiseError(L, "Argument 1 is invalid: expected 'GetTextBoundsParams' instance type");
    InstanceRef params = toInstance(L, 2);
    Font font = fontOf(*params, "Font");
    if (font.family.starts_with("rbxasset://") && !familyKnown(familyName(font.family)))
        return yieldWith(L, 0.05, -1);
    double size = std::clamp(std::floor(number(*params, "Size")), 1.0, 100.0);
    Style style{familyName(font.family), font.weight, font.style == 1, std::isfinite(size) ? size : 1.0};
    bool rich = flag(*params, "RichText");
    std::string body = services::text(*params, "Text");
    std::vector<Glyph> glyphs;
    if (rich) {
        std::optional<RichText> parsed = parseRich(body, style);
        if (!parsed)
            raiseError(L, "Error parsing rich text");
        glyphs = std::move(parsed->glyphs);
    } else {
        addText(glyphs, body, style);
    }
    double width = number(*params, "Width");
    Extent e = layout(glyphs, width > 0 && std::isfinite(width) ? width : 0, 1.0, lineOf(style), 0);
    dt::push(L, bounds(e));
    LoadedFaces& loaded = stateOf<LoadedFaces>(getService(envOf(L), "TextService"));
    if (loaded.faces.empty())
        loaded.faces.insert(&faceFor({"GothamSSm"}));
    bool loads = loaded.faces.insert(&faceFor(style)).second;
    if (std::any_of(glyphs.begin(), glyphs.end(), [](const Glyph& g) { return g.code >= 0x1100 && glyphIndex(g.code) < 0; }))
        loads = loaded.faces.insert(nullptr).second || loads;
    return loads ? yieldWith(L, 0.05, 1) : 1;
}

int finishBounds(lua_State* L, int status) {
    int results = finishYield(L, status);
    if (results < 0)
        raiseError(L, "Temp read failed.");
    return results;
}

// by Prostone
int getFamilyInfo(lua_State* L) {
    std::string url = checkString(L, 2);
    std::string family = familyName(url);
    const FamilyName* found = nullptr;
    for (const FamilyName& entry : kFamilyNames)
        if (family == entry.family)
            found = &entry;
    if (!found || !url.starts_with("rbxasset://"))
        raiseError(L, "Temp read failed.");
    const api::Enum* weights = api::findEnum("FontWeight");
    const api::Enum* styles = api::findEnum("FontStyle");
    lua_createtable(L, 0, 2);
    lua_pushstring(L, found->name);
    lua_setfield(L, -2, "Name");
    lua_newtable(L);
    int n = 0;
    for (const FamilyFace& face : kFamilyFaces) {
        if (family != face.family || !weights || !styles)
            continue;
        lua_createtable(L, 0, 3);
        for (const api::EnumItem& item : weights->all())
            if (item.value == face.weight) {
                lua_pushstring(L, item.name);
                lua_setfield(L, -2, "Name");
                dt::push(L, EnumValue{weights, &item});
                lua_setfield(L, -2, "Weight");
            }
        for (const api::EnumItem& item : styles->all())
            if (item.value == int(face.italic)) {
                dt::push(L, EnumValue{styles, &item});
                lua_setfield(L, -2, "Style");
            }
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "Faces");
    return yieldWith(L, 0.05, 1);
}

int getTextSizeOffset(lua_State* L) {
    lua_pushnumber(L, 0);
    return yieldWith(L, 0.05, 1);
}

struct Measured {
    Vector2 bounds{};
    bool fits = false;
};

// made by Prostone - leakd.fr
struct Content {
    Style style;
    std::string text;
    double spacing = 1;
    bool rich = false;

    Extent extent(const Style& sized, double wrap, double tallest) const {
        return layout(shape(text, sized, rich).glyphs, wrap, spacing, lineOf(sized), tallest);
    }

    Measured at(double pixels, double wrap, Vector2 room) const {
        Style sized = style;
        sized.size = pixels;
        Extent e = extent(sized, wrap, 0);
        Measured out{bounds(e), e.width <= room.x && e.height <= room.y};
        if (wrap > 0 && !out.fits)
            out.bounds.y = bounds(extent(sized, wrap, std::max(1.0f, room.y))).y;
        return out;
    }

    bool fits(double pixels, Vector2 room) const {
        Style sized = style;
        sized.size = pixels;
        Extent e = extent(sized, room.x, 0);
        return !e.brokeWord && e.width <= room.x && e.height <= room.y;
    }
};

double drawnNumber(const Instance& object, const char* name) {
    const Variant* given = styledValue(object, name);
    const double* n = given ? std::get_if<double>(given) : nullptr;
    return n ? *n : number(object, name);
}
bool drawnFlag(const Instance& object, const char* name) {
    const Variant* given = styledValue(object, name);
    const bool* b = given ? std::get_if<bool>(given) : nullptr;
    return b ? *b : flag(object, name);
}
std::string drawnText(const Instance& object, const char* name) {
    const Variant* given = styledValue(object, name);
    const std::string* s = given ? std::get_if<std::string>(given) : nullptr;
    return s ? *s : services::text(object, name);
}

Content contentOf(const Instance& object) {
    const Variant* given = styledValue(object, "FontFace");
    const Font* styled = given ? std::get_if<Font>(given) : nullptr;
    Font font = styled ? *styled : fontOf(object, "FontFace");
    Content out;
    double size = std::clamp(drawnNumber(object, "TextSize"), 1.0, 100.0);
    out.style = {familyName(font.family), font.weight, font.style == 1, std::isfinite(size) ? std::floor(size) : 1.0};
    double spacing = drawnNumber(object, "LineHeight");
    out.spacing = std::isfinite(spacing) ? std::clamp(spacing, 0.0, 3.0) : 1.0;
    out.rich = drawnFlag(object, "RichText");
    out.text = drawnText(object, "Text");
    if (object.isA("TextBox") && out.text.empty())
        out.text = drawnText(object, "PlaceholderText");
    return out;
}

// LeakD Env Logger
bool isTextObject(const Instance& object) {
    return object.isA("TextLabel") || object.isA("TextButton") || object.isA("TextBox");
}

bool shapesText(Env& env, const Instance& object) {
    bool under = false;
    InstanceRef at = object.parent.lock();
    for (int depth = 0; at && depth < 1000; at = at->parent.lock(), ++depth) {
        under = under || at->isA("LayerCollector");
        if (at == env.game)
            return under;
    }
    return false;
}

Measured measureIn(const InstanceRef& object, const double k, Vector2 room, const InstanceRef& limit) {
    Content content = contentOf(*object);
    auto drawn = [&](double size) { return std::max(1.0, k == 1 ? size : nearest(size * k)); };
    if (drawnFlag(*object, "TextScaled")) {
        double low = 1, high = 100;
        if (limit) {
            double most = number(*limit, "MaxTextSize"), least = number(*limit, "MinTextSize");
            high = std::isfinite(most) ? std::clamp(std::floor(most), 1.0, 100.0) : high;
            low = std::isfinite(least) ? std::clamp(std::floor(least), 1.0, high) : low;
        }
        low = low == 1 ? 1 : drawn(low);
        high = std::max(low, drawn(high));
        while (low < high) {
            double middle = std::floor((low + high + 1) / 2);
            if (content.fits(middle, room))
                low = middle;
            else
                high = middle - 1;
        }
        Measured out = content.at(low, std::max(1.0f, room.x), room);
        if (low == 1 && !out.fits)
            out.bounds = {std::min(out.bounds.x, std::max(1.0f, room.x)), std::min(out.bounds.y, std::max(1.0f, room.y))};
        return out;
    }
    bool wrapped = drawnFlag(*object, "TextWrapped");
    return content.at(drawn(content.style.size), wrapped ? std::max(1.0f, room.x) : 0, room);
}

Measured measureObject(Env& env, const InstanceRef& object) {
    if (!shapesText(env, *object))
        return {};
    const double k = std::clamp(gui::place(env, object).k, 1e-3, 1e3);
    Vector2 room = gui::roomOf(env, object);
    room = {float(room.x * k), float(room.y * k)};
    const InstanceRef limit = object->findFirstChildOfClass("UITextSizeConstraint");
    const uint64_t limitId = limit ? limit->id : 0;
    const uint32_t writes = object->properties.writes(), limitWrites = limit ? limit->properties.writes() : 0;
    gui::World::Text& known = gui::world(env).texts[object->id];
    if (known.writes != writes || known.limit != limitId || known.limitWrites != limitWrites || known.k != k || known.room.x != room.x ||
        known.room.y != room.y) {
        const Measured now = measureIn(object, k, room, limit);
        known = {writes, limitWrites, limitId, k, room, now.bounds, now.fits};
    }
    return {known.bounds, known.fits};
}

// by LeakD
void getTextBoundsProperty(lua_State* L, const InstanceRef& self) { dt::push(L, measureObject(envOf(L), self).bounds); }

void getTextFits(lua_State* L, const InstanceRef& self) { lua_pushboolean(L, measureObject(envOf(L), self).fits); }

void getContentText(lua_State* L, const InstanceRef& self) {
    std::string value = drawnText(*self, "Text");
    if (drawnFlag(*self, "RichText")) {
        Style style{"SourceSansPro", 400, false, 0, false};
        if (std::optional<RichText> parsed = parseRich(value, style))
            value = std::move(parsed->plain);
    }
    lua_pushlstring(L, value.data(), value.size());
}

}

namespace gui {

Vector2 textBoundsOf(Env& env, const Instance& object, double wrap) {
    if (!isTextObject(object) || drawnFlag(object, "TextScaled") || !shapesText(env, object))
        return {};
    Content content = contentOf(object);
    return bounds(content.extent(content.style, drawnFlag(object, "TextWrapped") ? wrap : 0, 0));
}

std::pair<Vector2, bool> textLayoutOf(Env& env, const InstanceRef& object) {
    Measured out = measureObject(env, object);
    return {out.bounds, out.fits};
}

int textCursorAt(Env& env, const InstanceRef& box, double x) {
    std::string text = drawnText(*box, "Text");
    const int last = int(text.size()) + 1;
    if (text.empty() || text.size() > 300 || text.find('\n') != std::string::npos || !shapesText(env, *box))
        return last;
    Content content = contentOf(*box);
    const double k = std::clamp(place(env, box).k, 1e-3, 1e3);
    Style style = content.style;
    style.size = std::max(1.0, nearest(style.size * k));
    auto width = [&](size_t bytes) {
        std::vector<Glyph> glyphs;
        addText(glyphs, std::string_view(text).substr(0, bytes), style);
        int64_t sum = 0;
        for (const Glyph& g : glyphs)
            sum += g.advance;
        return double(sum) / 64;
    };
    const double room = roomOf(env, box).x * k, all = width(text.size());
    if (drawnFlag(*box, "TextWrapped") && all > room)
        return last;
    Variant property = getProperty(*box, "TextXAlignment");
    const EnumValue* e = std::get_if<EnumValue>(&property);
    std::string_view side = e && e->item ? e->item->name : "Center";
    const double from = x - guiRect(env, box).x - (side == "Left" ? 0 : side == "Right" ? room - all : (room - all) / 2);
    int best = 1;
    double nearestGap = std::abs(from);
    for (size_t i = 0; i < text.size();) {
        nextCode(text, i);
        if (double gap = std::abs(from - width(i)); gap < nearestGap) {
            nearestGap = gap;
            best = int(i) + 1;
        }
    }
    return best;
}

// Discord: prostone_hel - leakd.fr
}

void openText() {
    registerMethod("TextService", "GetTextSize", getTextSize);
    registerMethod("TextService", "GetTextBoundsAsync", getTextBounds, finishBounds);
    registerMethod("TextService", "GetFamilyInfoAsync", getFamilyInfo, finishYield);
    registerMethod("TextService", "GetTextSizeOffsetAsync", getTextSizeOffset, finishYield);
    for (const char* cls : {"TextLabel", "TextButton", "TextBox"}) {
        registerProperty(cls, "TextBounds", getTextBoundsProperty, nullptr);
        registerProperty(cls, "TextFits", getTextFits, nullptr);
        registerProperty(cls, "ContentText", getContentText, nullptr);
    }
}

}
