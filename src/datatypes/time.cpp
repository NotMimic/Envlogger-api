// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "datatypes/locales.h"

#include "core/player_zone.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <optional>

namespace rbx::dt {
namespace {

Clock clockSource = nullptr;

struct Civil {
    int year, month, day, hour, minute, second, millisecond;
};

int64_t daysFromCivil(int64_t y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

Civil civilFromMillis(int64_t millis) {
    int64_t days = millis / 86400000;
    int64_t rest = millis % 86400000;
    if (rest < 0) {
        rest += 86400000;
        --days;
    }
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    Civil c{};
    c.day = int(doy - (153 * mp + 2) / 5 + 1);
    c.month = int(mp < 10 ? mp + 3 : mp - 9);
    c.year = int(yoe + era * 400 + (c.month <= 2));
    c.hour = int(rest / 3600000);
    c.minute = int(rest / 60000 % 60);
    c.second = int(rest / 1000 % 60);
    c.millisecond = int(rest % 1000);
    return c;
}

// by Prostone
int64_t millisFromCivil(const Civil& c) {
    return (daysFromCivil(c.year, c.month, c.day) * 86400 + int64_t(c.hour) * 3600 + int64_t(c.minute) * 60 + c.second) * 1000 +
           c.millisecond;
}

int64_t localOffsetMillis(int64_t millis) { return zone::offset(millis / 1000) * 1000; }

constexpr int64_t kMinMillis = -17987443200000;
constexpr int64_t kMaxMillis = 253402300799999;

int retDate(lua_State* L, double millis) {
    if (!(millis >= double(kMinMillis) && millis <= double(kMaxMillis)))
        rawError(L, "DateTime value out of range");
    pushUD(L, kTagDateTime, DateTime{int64_t(millis)});
    return 1;
}
DateTime self(lua_State* L) { return reflectUD<DateTime>(L, 1, kTagDateTime, "DateTime"); }

int getTimestamp(lua_State* L) {
    int64_t ms = checkUD<DateTime>(L, 1, kTagDateTime, "DateTime").millis;
    int64_t s = ms / 1000;
    lua_pushnumber(L, double(s));
    return 1;
}
int getTimestampMillis(lua_State* L) {
    lua_pushnumber(L, double(checkUD<DateTime>(L, 1, kTagDateTime, "DateTime").millis));
    return 1;
}

int pushCivil(lua_State* L, int64_t millis) {
    Civil c = civilFromMillis(millis);
    const std::pair<const char*, int> fields[] = {{"Year", c.year}, {"Month", c.month}, {"Day", c.day}, {"Hour", c.hour},
        {"Minute", c.minute}, {"Second", c.second}, {"Millisecond", c.millisecond}};
    lua_createtable(L, 0, 7);
    for (const auto& [name, value] : fields) {
        lua_pushinteger(L, value);
        lua_setfield(L, -2, name);
    }
    return 1;
}
int toUniversalTime(lua_State* L) { return pushCivil(L, self(L).millis); }
int toLocalTime(lua_State* L) {
    int64_t ms = self(L).millis;
    return pushCivil(L, ms + localOffsetMillis(ms));
}
int toIsoDate(lua_State* L) {
    Civil c = civilFromMillis(self(L).millis);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ", c.year, c.month, c.day, c.hour, c.minute, c.second);
    lua_pushstring(L, buf);
    return 1;
}

// made by Prostone - leakd.fr
std::string expandLocalized(std::string_view format, const Locale& locale) {
    static const std::pair<std::string_view, int> tokens[] = {{"LTS", 1}, {"LT", 0}, {"LLLL", 5}, {"LLL", 4},
        {"LL", 3}, {"L", 2}, {"llll", 9}, {"lll", 8}, {"ll", 7}, {"l", 6}};
    std::string out;
    for (size_t i = 0; i < format.size();) {
        if (format[i] == '[') {
            size_t end = format.find(']', i);
            end = end == std::string_view::npos ? format.size() : end + 1;
            out += format.substr(i, end - i);
            i = end;
            continue;
        }
        bool found = false;
        for (const auto& [token, index] : tokens)
            if (format.substr(i, token.size()) == token) {
                out += locale.formats[index];
                i += token.size();
                found = true;
                break;
            }
        if (!found)
            out += format[i++];
    }
    return out;
}

size_t tokenLength(char letter, size_t run) {
    switch (letter) {
    case 'M': case 'D': case 'd': return std::min<size_t>(run, 4);
    case 'S': return std::min<size_t>(run, 3);
    case 'H': case 'h': case 'm': case 's': return std::min<size_t>(run, 2);
    case 'Y': return run >= 4 ? 4 : run >= 2 ? 2 : 0;
    case 'A': case 'a': return 1;
    default: return 0;
    }
}

std::string formatCivil(const Civil& c, std::string_view format, const Locale& locale) {
    int weekday = int(((daysFromCivil(c.year, c.month, c.day) + 4) % 7 + 7) % 7);
    int dayOfYear = int(daysFromCivil(c.year, c.month, c.day) - daysFromCivil(c.year, 1, 1)) + 1;
    int hour12 = c.hour % 12 ? c.hour % 12 : 12;
    auto pad = [](int v, int width) {
        std::string s = std::to_string(v);
        return s.size() < size_t(width) ? std::string(width - s.size(), '0') + s : s;
    };
    std::string out;
    for (size_t i = 0; i < format.size();) {
        char ch = format[i];
        if (ch == '[') {
            size_t end = format.find(']', i);
            end = end == std::string_view::npos ? format.size() : end;
            out += format.substr(i + 1, end - i - 1);
            i = end + 1;
            continue;
        }
        size_t run = 1;
        while (run < 4 && i + run < format.size() && format[i + run] == ch)
            ++run;
        const size_t n = tokenLength(ch, run);
        i += std::max<size_t>(n, 1);
        if (n == 0) {
            out += ch;
            continue;
        }
        const Names& names = *locale.names;
        switch (ch) {
        case 'Y': out += n == 4 ? pad(c.year, 4) : pad(c.year % 100, 2); break;
        case 'M': out += n == 4 ? names.months[c.month - 1] : n == 3 ? names.monthsShort[c.month - 1] : pad(c.month, int(n)); break;
        case 'D': out += n >= 3 ? pad(dayOfYear, n == 4 ? 3 : 1) : pad(c.day, int(n)); break;
        case 'd':
            out += n == 4 ? names.days[weekday] : n == 3 ? names.daysShort[weekday] : n == 2 ? names.daysMin[weekday] : std::to_string(weekday);
            break;
        case 'H': out += pad(c.hour, int(n)); break;
        case 'h': out += pad(hour12, int(n)); break;
        case 'm': out += pad(c.minute, int(n)); break;
        case 's': out += pad(c.second, int(n)); break;
        case 'S': out += pad(c.millisecond, 3).substr(0, n); break;
        case 'A': out += locale.meridiem(c.hour, c.minute, false); break;
        case 'a': out += locale.meridiem(c.hour, c.minute, true); break;
        }
    }
    return out;
}

// LeakD Env Logger
int formatTime(lua_State* L, bool local) {
    int64_t ms = checkUD<DateTime>(L, 1, kTagDateTime, "DateTime").millis;
    size_t length = 0;
    const char* text = luaL_checklstring(L, 2, &length);
    if (length > 10000)
        rawError(L, "format string is too long");
    const Locale& locale = localeOf(luaL_checkstring(L, 3));
    if (local)
        ms += localOffsetMillis(ms);
    std::string out = formatCivil(civilFromMillis(ms), expandLocalized({text, length}, locale), locale);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}
int formatUniversalTime(lua_State* L) { return formatTime(L, false); }
int formatLocalTime(lua_State* L) { return formatTime(L, true); }

int now(lua_State* L) {
    if (clockSource)
        return retDate(L, std::trunc(clockSource(L)));
    auto since = std::chrono::system_clock::now().time_since_epoch();
    return retDate(L, double(std::chrono::duration_cast<std::chrono::milliseconds>(since).count()));
}
constexpr const char* kFieldsOutOfRange =
    "Error interpreting year, month, day, hour, minute, second as a precise point in time. Fields out of range.";

int fromUnixTimestamp(lua_State* L) {
    const double seconds = lua_isnone(L, 1) ? 0 : std::trunc(luaL_checknumber(L, 1));
    if (!(seconds >= double(kMinMillis / 1000) && seconds <= double(kMaxMillis / 1000)))
        rawError(L, "Error interpreting timestamp as a precise point in time. Fields out of range. UnixTimestamp should "
                    "be between -17987443200 and 253402300799.");
    return retDate(L, seconds * 1000.0);
}
int fromUnixTimestampMillis(lua_State* L) {
    const double millis = lua_isnone(L, 1) ? 0 : std::trunc(luaL_checknumber(L, 1));
    if (!(millis >= double(kMinMillis) && millis <= double(kMaxMillis)))
        rawError(L, "Error interpreting timestampMillis as a precise point in time. Fields out of range. "
                    "UnixTimestampMillis should be between -17987443200000 and 253402300799999.");
    return retDate(L, millis);
}

int daysInMonth(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return month == 2 && leap ? 29 : days[month - 1];
}

// by LeakD
double readCivil(lua_State* L) {
    const int top = lua_gettop(L);
    auto field = [L, top](int i, double fallback) {
        return i > top ? fallback : double(toInt32(luaL_checknumber(L, i)));
    };
    const double millisecond = field(7, 0), second = field(6, 0), minute = field(5, 0), hour = field(4, 0),
                 day = field(3, 1), month = field(2, 1), year = field(1, 1970);
    auto overMax = [L]() { rawError(L, "Over the max DateTime supported: 9999-12-31T23:59:59Z"); };
    if (year > 9999)
        overMax();
    if (!(year >= 1400 && month >= 1 && month <= 12 && day >= 1 && day <= daysInMonth(int(year), int(month))))
        rawError(L, kFieldsOutOfRange);
    const double time = std::fabs(hour) * 3600000.0 + std::fabs(minute) * 60000.0 + std::fabs(second) * 1000.0 + std::fabs(millisecond);
    const bool before = hour < 0 || minute < 0 || second < 0 || millisecond < 0;
    const double millis = double(daysFromCivil(int(year), int(month), int(day))) * 86400000.0 + (before ? -time : time);
    if (millis > double(kMaxMillis))
        overMax();
    if (!(millis >= double(kMinMillis)))
        rawError(L, kFieldsOutOfRange);
    return millis;
}
int fromUniversalTime(lua_State* L) { return retDate(L, readCivil(L)); }
int fromLocalTime(lua_State* L) {
    const int64_t ms = int64_t(readCivil(L));
    return retDate(L, double(ms - localOffsetMillis(ms - localOffsetMillis(ms))));
}

std::optional<int64_t> parseIsoDate(std::string_view s) {
    size_t p = 0;
    auto isDigit = [&] { return p < s.size() && s[p] >= '0' && s[p] <= '9'; };
    while (p < s.size() && s[p] == ' ')
        ++p;
    int fields[6] = {0, 1, 1, 0, 0, 0};
    for (int i = 0; i < 6; ++i) {
        if (i > 0 && (p >= s.size() || ++p >= s.size()))
            break;
        const size_t widest = i == 0 ? 4 : 2, start = p;
        for (fields[i] = 0; p - start < widest && isDigit(); ++p)
            fields[i] = fields[i] * 10 + (s[p] - '0');
        const size_t width = p - start;
        if (width == 0 || (i == 0 && width < widest) || (width == 1 && p == s.size()))
            return std::nullopt;
    }
    int millisecond = 0;
    if (p < s.size() && s[p] == '.') {
        ++p;
        for (int scale = 100; isDigit(); ++p, scale /= 10)
            millisecond += (s[p] - '0') * scale;
    }
    const bool behind = p < s.size() && s[p] == '-';
    int64_t offset = 0;
    for (int64_t unit = 3600; unit > 0 && p < s.size(); unit /= 60) {
        ++p;
        const bool negative = p < s.size() && s[p] == '-';
        if (negative || (p < s.size() && s[p] == '+'))
            ++p;
        if (!isDigit())
            break;
        int64_t value = 0;
        for (; isDigit(); ++p)
            value = std::min<int64_t>(value * 10 + (s[p] - '0'), 1000000000);
        if (unit == 3600 && value >= 24)
            return std::nullopt;
        offset += (negative ? -value : value) * unit;
    }
    const auto [year, month, day, hour, minute, second] = fields;
    if (year < 1400 || month < 1 || month > 12 || day < 1 || day > daysInMonth(year, month))
        return std::nullopt;
    const int64_t millis =
        millisFromCivil({year, month, day, hour, minute, second, millisecond}) + (behind ? offset : -offset) * 1000;
    if (millis < kMinMillis || millis > kMaxMillis)
        return std::nullopt;
    return millis;
}
int fromIsoDate(lua_State* L) {
    std::optional<int64_t> millis;
    if (!lua_isnone(L, 1)) {
        size_t length = 0;
        const char* text = luaL_checklstring(L, 1, &length);
        millis = parseIsoDate({text, length});
    }
    if (millis)
        return retDate(L, double(*millis));
    lua_pushnil(L);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int dateEq(lua_State* L) {
    const DateTime* a = testUD<DateTime>(L, 1, kTagDateTime);
    const DateTime* b = testUD<DateTime>(L, 2, kTagDateTime);
    lua_pushboolean(L, a && b && a->millis == b->millis);
    return 1;
}

TweenInfo& tween(lua_State* L) { return checkUD<TweenInfo>(L, 1, kTagTweenInfo, "TweenInfo"); }
int getTime(lua_State* L) { return lua_pushnumber(L, tween(L).time), 1; }
int getDelay(lua_State* L) { return lua_pushnumber(L, tween(L).delayTime), 1; }
int getRepeat(lua_State* L) { return lua_pushinteger(L, tween(L).repeatCount), 1; }
int getReverses(lua_State* L) { return lua_pushboolean(L, tween(L).reverses), 1; }
int getEasingStyle(lua_State* L) {
    pushEnumByValue(L, "EasingStyle", tween(L).easingStyle);
    return 1;
}
int getEasingDirection(lua_State* L) {
    pushEnumByValue(L, "EasingDirection", tween(L).easingDirection);
    return 1;
}

int tweenNew(lua_State* L) {
    TweenInfo info;
    const int top = lua_gettop(L);
    auto number = [L](int i, const char* message) {
        if (lua_type(L, i) != LUA_TNUMBER)
            rawError(L, message);
        return lua_tonumber(L, i);
    };
    auto option = [L](int i, const char* position, const char* enumName) {
        const api::EnumItem* item = itemOrValue(L, i, enumName);
        if (!item)
            rawError(L, std::string("TweenInfo.new ") + position + " argument expects Enum." + enumName + " input");
        return item->value;
    };
    if (top >= 1)
        info.time = float(number(1, "TweenInfo.new first argument expects a number for time."));
    if (top >= 2) {
        info.easingStyle = option(2, "second", "EasingStyle");
        if (info.easingStyle == 11 || info.easingStyle == 12)
            rawError(L, "TweenInfo.new does not support Enum.EasingStyle.Spring or Enum.EasingStyle.Bezier");
    }
    if (top >= 3)
        info.easingDirection = option(3, "third", "EasingDirection");
    if (top >= 4)
        info.repeatCount = toInt32(number(4, "TweenInfo.new fourth arg should be a number for RepeatCount."));
    if (top >= 5) {
        if (!lua_isboolean(L, 5))
            rawError(L, "TweenInfo.new fifth arg should be a boolean for Reverses.");
        info.reverses = lua_toboolean(L, 5) != 0;
    }
    if (top >= 6)
        info.delayTime = float(number(6, "TweenInfo.new sixth arg should be a number for DelayTime."));
    pushUD(L, kTagTweenInfo, info);
    return 1;
}

// by LeakD - leakd.fr
int tweenEq(lua_State* L) {
    const TweenInfo* a = testUD<TweenInfo>(L, 1, kTagTweenInfo);
    const TweenInfo* b = testUD<TweenInfo>(L, 2, kTagTweenInfo);
    lua_pushboolean(L, a && b && a->time == b->time && a->easingStyle == b->easingStyle &&
                           a->easingDirection == b->easingDirection && a->repeatCount == b->repeatCount &&
                           a->reverses == b->reverses && a->delayTime == b->delayTime);
    return 1;
}

int toStringMeta(lua_State* L) {
    std::string s;
    if (const DateTime* d = testUD<DateTime>(L, 1, kTagDateTime))
        s = toString(Variant(*d));
    else
        s = toString(Variant(tween(L)));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

const Member kDateProps[] = {{"UnixTimestamp", getTimestamp}, {"UnixTimestampMillis", getTimestampMillis}};
const Member kDateMethods[] = {{"ToUniversalTime", toUniversalTime}, {"ToLocalTime", toLocalTime},
    {"ToIsoDate", toIsoDate}, {"FormatUniversalTime", formatUniversalTime}, {"FormatLocalTime", formatLocalTime}};
const Member kTweenProps[] = {{"Time", getTime}, {"DelayTime", getDelay}, {"RepeatCount", getRepeat},
    {"Reverses", getReverses}, {"EasingStyle", getEasingStyle}, {"EasingDirection", getEasingDirection}};

}

void openTime(lua_State* L, int env) {
    static const TypeDef dateDef{.tag = kTagDateTime, .name = "DateTime", .props = kDateProps, .methods = kDateMethods,
        .eq = dateEq, .tostring = toStringMeta};
    static const TypeDef tweenDef{.tag = kTagTweenInfo, .name = "TweenInfo", .props = kTweenProps, .eq = tweenEq,
        .tostring = toStringMeta, .quoted = true};
    registerType(L, dateDef);
    registerType(L, tweenDef);

    static const Member dateLib[] = {{"now", now}, {"fromUnixTimestamp", fromUnixTimestamp},
        {"fromUnixTimestampMillis", fromUnixTimestampMillis}, {"fromUniversalTime", fromUniversalTime},
        {"fromLocalTime", fromLocalTime}, {"fromIsoDate", fromIsoDate}};
    static const Member tweenLib[] = {{"new", tweenNew}};
    beginLib(L, dateLib);
    endLib(L, env, "DateTime");
    beginLib(L, tweenLib);
    endLib(L, env, "TweenInfo");
}

// leakd.fr
void setClock(Clock unixMillis) { clockSource = unixMillis; }

}
