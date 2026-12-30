// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/localized_text.h"

#include "core/player_zone.h"
#include "datatypes/datatypes.h"
#include "engine/internal.h"
#include "engine/services/common.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>

namespace rbx::services::localized {
namespace {

constexpr size_t kLongest = 1u << 20;

struct Name {
    const char* text;
    Format format;
};
constexpr Name kFormats[] = {{"int", Format::Int}, {"fixed", Format::Fixed}, {"hex", Format::Hex}, {"HEX", Format::UpperHex},
    {"num", Format::Num}, {"translate", Format::Translate}, {"datetime", Format::DateTime}, {"iso8601", Format::Iso8601},
    {"shorttime", Format::ShortTime}, {"shortdate", Format::ShortDate}, {"shortdatetime", Format::ShortDateTime}};

bool digit(char c) { return c >= '0' && c <= '9'; }
bool word(char c) { return digit(c) || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string inQuotes(std::string_view s) { return "\"" + std::string(s) + "\""; }

std::string readParameter(std::string_view inside, size_t at, Piece& piece) {
    piece.parameter = true;
    const size_t colon = inside.find(':');
    const std::string_view name = inside.substr(0, colon);
    if (colon != std::string_view::npos && name.empty())
        return "Empty parameter name at [" + std::to_string(at) + "]";
    if (!name.empty() && digit(name[0])) {
        if (!std::all_of(name.begin(), name.end(), digit))
            return "Invalid parameter index " + inQuotes(name) + ".";
        for (char c : name)
            piece.index = std::min(piece.index * 10 + (c - '0'), 100'000'000);
        if (piece.index == 0)
            return "Parameter index " + inQuotes(name) + " out of range. Parameter indexes must be > 0.";
    } else if (!std::all_of(name.begin(), name.end(), word)) {
        return "Invalid parameter name " + inQuotes(name) + ". Parameter names can only contain letters (A-Z, a-z), digits (0-9), and underscores (_).";
    }
    piece.text = std::string(name);
    if (colon == std::string_view::npos)
        return "";
    const std::string_view format = inside.substr(colon + 1);
    if (format.empty())
        return "Empty parameter format specifier at [" + std::to_string(at + colon + 1) + "]";
    for (const Name& known : kFormats)
        if (format == known.text) {
            piece.format = known.format;
            return "";
        }
    return "Unknown format specifier " + inQuotes(format);
}

// Discord: prostone_hel - leakd.fr
std::string print(const char* format, double value) {
    const int size = std::snprintf(nullptr, 0, format, value);
    std::string out(size_t(std::max(size, 0)) + 1, '\0');
    std::snprintf(out.data(), out.size(), format, value);
    out.pop_back();
    return out;
}

const char* formatName(Format format) {
    switch (format) {
    case Format::Int: return "int";
    case Format::Fixed: return "fixed";
    case Format::Num: return "num";
    default: return "hex/HEX";
    }
}

struct Style {
    const char* locale;
    const char* thousands;
    const char* decimal;
    const char* date;
    const char* time;
};
constexpr Style kStyles[] = {{"en-gb", ",", ".", "d/m/Y", "H:M"}, {"en", ",", ".", "M/D/Y", "h:M P"},
    {"fr-ca", "\xc2\xa0", ",", "Y-m-d", "H:M"}, {"fr", "\xc2\xa0", ",", "d/m/Y", "H:M"}, {"de", ".", ",", "d.m.Y", "H:M"},
    {"es-mx", ",", ".", "d/m/Y", "h:M P"}, {"es", ".", ",", "d/m/Y", "H:M"}, {"pt-pt", "\xc2\xa0", ",", "d/m/Y", "H:M"},
    {"pt", ".", ",", "d/m/Y", "H:M"}, {"it", ".", ",", "d/m/Y", "H:M"}, {"ru", "\xc2\xa0", ",", "d.m.Y", "H:M"},
    {"ja", ",", ".", "Y/m/d", "H:M"}, {"zh", ",", ".", "Y/M/D", "H:M"}, {"ar", ",", ".", "D/M/Y", "H:M P"}};
constexpr Style kOther{"", ",", ".", "Y-m-d", "H:M"};

const Style& styleOf(const std::string& locale) {
    for (const Style& style : kStyles)
        if (locale == style.locale)
            return style;
    for (const Style& style : kStyles)
        if (locale.substr(0, locale.find('-')) == style.locale)
            return style;
    return kOther;
}

std::string grouped(const std::string& number, const Style& style) {
    const size_t point = number.find('.'), first = number[0] == '-' ? 1 : 0;
    std::string out = number.substr(0, first);
    for (size_t i = first; i < point; ++i) {
        if (i > first && (point - i) % 3 == 0)
            out += style.thousands;
        out += number[i];
    }
    return out + style.decimal + number.substr(point + 1);
}

// by LeakD - leakd.fr
std::tm splitTime(std::time_t seconds, bool local) {
    std::tm out{};
    if (local)
        seconds += std::time_t(zone::offset(seconds));
#ifdef _WIN32
    if (gmtime_s(&out, &seconds) != 0)
        out = {};
#else
    if (!gmtime_r(&seconds, &out))
        out = {};
#endif
    return out;
}

std::string writeDate(Format format, std::tm t, const std::string& locale) {
    char text[64];
    if (format == Format::DateTime || format == Format::Iso8601) {
        std::snprintf(text, sizeof text, format == Format::DateTime ? "%04d-%02d-%02d %02d:%02d:%02d" : "%04d-%02d-%02dT%02d:%02d:%02dZ",
            t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
        return text;
    }
#ifdef _WIN32
    t = splitTime(_mkgmtime(&t), true);
#else
    t = splitTime(timegm(&t), true);
#endif
    const Style& style = styleOf(locale);
    std::string pattern = format == Format::ShortTime ? "" : style.date;
    std::string out;
    const auto number = [&](const char* how, int value) {
        std::snprintf(text, sizeof text, how, value);
        out += text;
    };
    for (char c : pattern)
        switch (c) {
        case 'Y': number("%04d", t.tm_year + 1900); break;
        case 'M': number("%d", t.tm_mon + 1); break;
        case 'm': number("%02d", t.tm_mon + 1); break;
        case 'D': number("%d", t.tm_mday); break;
        case 'd': number("%02d", t.tm_mday); break;
        default: out += c;
        }
    if (format == Format::ShortDate)
        return out;
    if (!out.empty())
        out += ' ';
    for (const char* c = style.time; *c; ++c)
        switch (*c) {
        case 'h': number("%d", t.tm_hour % 12 ? t.tm_hour % 12 : 12); break;
        case 'H': number("%02d", t.tm_hour); break;
        case 'M': number("%02d", t.tm_min); break;
        case 'P': out += t.tm_hour < 12 ? "AM" : "PM"; break;
        default: out += *c;
        }
    return out;
}

// leakd.fr
std::optional<std::tm> readDate(std::string_view s) {
    constexpr std::string_view shape = "0000-00-00T00:00:00Z";
    if (s.size() != shape.size())
        return std::nullopt;
    for (size_t i = 0; i < s.size(); ++i)
        if (shape[i] == '0' ? !digit(s[i]) : s[i] != shape[i])
            return std::nullopt;
    const auto number = [&](size_t at, size_t size) {
        int out = 0;
        for (size_t i = at; i < at + size; ++i)
            out = out * 10 + (s[i] - '0');
        return out;
    };
    std::tm t{};
    t.tm_year = number(0, 4) - 1900;
    t.tm_mon = number(5, 2) - 1;
    t.tm_mday = number(8, 2);
    t.tm_hour = number(11, 2);
    t.tm_min = number(14, 2);
    t.tm_sec = number(17, 2);
    return t;
}

bool withinBounds(const std::tm& t) {
    return t.tm_year >= 0 && t.tm_mon >= 0 && t.tm_mon < 12 && t.tm_mday >= 1 && t.tm_mday <= 31 && t.tm_hour < 24 && t.tm_min < 60 &&
           t.tm_sec < 60;
}

std::string plainText(lua_State* L, int idx) {
    switch (lua_type(L, idx)) {
    case LUA_TFUNCTION: return "function";
    case LUA_TTABLE: return "{}";
    default: break;
    }
    if (toInstance(L, idx))
        return "Instance";
    if (std::optional<Variant> value = dt::toVariant(L, idx)) {
        if (const EnumValue* item = std::get_if<EnumValue>(&*value))
            return item->item->name;
        if (const DateTime* date = std::get_if<DateTime>(&*value))
            return std::to_string(date->millis);
        return dt::toString(*value);
    }
    return luaL_typename(L, idx);
}

// by Prostone
std::string write(lua_State* L, int idx, Format format, const std::string& locale) {
    const int type = lua_type(L, idx);
    const bool numeric = type == LUA_TNUMBER || type == LUA_TBOOLEAN;
    const double number = type == LUA_TNUMBER ? lua_tonumber(L, idx) : lua_toboolean(L, idx) ? 1 : 0;
    switch (format) {
    case Format::Int:
    case Format::Fixed:
    case Format::Num:
    case Format::Hex:
    case Format::UpperHex:
        if (!numeric)
            raiseError(L, std::string("Format type ") + formatName(format) + " requires numerical parameter.\n");
        if (format == Format::Int)
            return print("%.0f", number);
        if (format == Format::Fixed)
            return print("%.2f", number);
        if (format == Format::Num)
            return grouped(print("%.2f", number), styleOf(locale));
        if (!(number >= -0x1p63 && number < 0x1p64))
            raiseError(L, "Number out of range for hex/HEX format (" + print("%f", number) + ")\n");
        {
            char text[32];
            std::snprintf(text, sizeof text, format == Format::Hex ? "%llx" : "%llX", number < 0x1p63 ? static_cast<unsigned long long>(int64_t(number)) : static_cast<unsigned long long>(number));
            return text;
        }
    case Format::DateTime:
    case Format::Iso8601:
    case Format::ShortTime:
    case Format::ShortDate:
    case Format::ShortDateTime: {
        if (type == LUA_TSTRING) {
            size_t size = 0;
            const char* text = lua_tolstring(L, idx, &size);
            const std::optional<std::tm> date = readDate({text, size});
            if (!date || !withinBounds(*date))
                raiseError(L, "Error interpreting string as a date/time. (" + std::string(text, size) + ")  " +
                                  (date ? "Date/time fields failed bound check\n" : "Must be of the form YYYY-mm-ddTHH:MM:SSZ\n"));
            return writeDate(format, *date, locale);
        }
        if (!numeric)
            raiseError(L, "Format string date/time parameters are encoded as numbers (seconds since Epoch) or iso8601 strings.\n");
        const double rounded = std::round(number);
        const int64_t seconds = !(std::fabs(rounded) <= 0x1p63) ? 0 : std::fabs(rounded) == 0x1p63 ? INT64_MIN : int64_t(rounded);
        if (seconds < 0 || seconds >= INT32_MAX)
            raiseError(L, "Error interpreting number as a date/time (" + std::to_string(int32_t(uint32_t(uint64_t(seconds)))) + ") out of range.\n");
        return writeDate(format, splitTime(seconds, false), locale);
    }
    case Format::Translate:
        if (type == LUA_TNUMBER)
            return print("%.20g", number);
        if (type == LUA_TBOOLEAN)
            return number ? "true" : "false";
        break;
    case Format::None:
        if (type == LUA_TNUMBER)
            return print("%.2f", number);
        if (type == LUA_TBOOLEAN)
            return number ? "1" : "0";
        break;
    }
    if (type == LUA_TSTRING) {
        size_t size = 0;
        const char* text = lua_tolstring(L, idx, &size);
        return std::string(text, std::min(size, kLongest));
    }
    return plainText(L, idx);
}

// made by Prostone - leakd.fr
}

std::string split(std::string_view text, std::vector<Piece>& pieces) {
    std::string plain;
    const auto endPlain = [&] {
        if (!plain.empty())
            pieces.push_back({std::move(plain)});
        plain.clear();
    };
    bool named = false, numbered = false;
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if ((c == '{' || c == '}') && i + 1 < text.size() && text[i + 1] == c) {
            plain += c;
            i += 2;
            continue;
        }
        if (c == '}')
            return "Unescaped '}' at end of string, not part of a parameter token.";
        if (c != '{') {
            plain += c;
            ++i;
            continue;
        }
        if (i + 1 == text.size())
            return "Incomplete parameter or unescaped '{' at end of string.";
        size_t end = i + 1;
        for (int depth = 1; end < text.size(); ++end)
            if (text[end] == '{')
                ++depth;
            else if (text[end] == '}' && --depth == 0)
                break;
        if (end == text.size())
            return "Incomplete parameter token at end of string.";
        const std::string_view inside = text.substr(i + 1, end - i - 1);
        i = end + 1;
        if (inside.empty())
            continue;
        Piece piece;
        if (std::string problem = readParameter(inside, size_t(inside.data() - text.data()), piece); !problem.empty())
            return problem;
        (piece.index > 0 ? numbered : named) = true;
        if (named && numbered)
            return "Inconsistent parameter types. Found " + std::string(piece.index > 0 ? "numeric" : "named") + " parameter " + inQuotes(piece.text) +
                   " after " + (piece.index > 0 ? "named" : "numeric") + " parameter.";
        endPlain();
        pieces.push_back(std::move(piece));
    }
    endPlain();
    return "";
}

// LeakD Env Logger
std::string fill(lua_State* L, const std::vector<Piece>& pieces, int args, const std::string& locale) {
    std::string out;
    lua_rawcheckstack(L, 4);
    for (const Piece& piece : pieces) {
        if (out.size() > kLongest)
            break;
        if (!piece.parameter) {
            out += piece.text;
            continue;
        }
        if (lua_isnoneornil(L, args))
            raiseError(L, "Found parameter token, but had no parameters");
        if (!lua_istable(L, args))
            raiseError(L, "Found parameter token but parameters was not a table");
        const int count = lua_objlen(L, args);
        bool list = count > 0;
        if (!list) {
            lua_pushnil(L);
            list = lua_next(L, args) == 0;
            if (!list)
                lua_pop(L, 2);
        }
        if (list) {
            if (piece.index < 1 || piece.index > count)
                raiseError(L, "Parameter index " + inQuotes(std::to_string(piece.index)) + " was out of range " +
                                  (count ? "[1-" + std::to_string(count) + "]" : "of empty array"));
            lua_rawgeti(L, args, piece.index);
        } else {
            lua_pushlstring(L, piece.text.data(), piece.text.size());
            lua_rawget(L, args);
            if (lua_isnil(L, -1))
                raiseError(L, "Parameter name " + inQuotes(piece.text) + " not found in table");
        }
        out += write(L, lua_gettop(L), piece.format, locale);
        lua_pop(L, 1);
    }
    return out;
}

std::optional<std::vector<std::string>> recognize(const std::vector<Piece>& pieces, std::string_view filled) {
    std::vector<std::string> values;
    size_t at = 0;
    for (size_t i = 0; i < pieces.size(); ++i) {
        const Piece& piece = pieces[i];
        if (!piece.parameter) {
            if (filled.substr(at, piece.text.size()) != piece.text)
                return std::nullopt;
            at += piece.text.size();
            continue;
        }
        const Piece* next = i + 1 < pieces.size() ? &pieces[i + 1] : nullptr;
        const size_t end = !next ? filled.size() : next->parameter ? at : filled.find(next->text, at);
        if (end == std::string_view::npos)
            return std::nullopt;
        values.emplace_back(filled.substr(at, end - at));
        at = end;
    }
    if (at != filled.size())
        return std::nullopt;
    return values;
}

// by LeakD
}
