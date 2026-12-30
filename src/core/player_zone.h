// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <string_view>

namespace rbx::zone {

struct Zone {
    std::string_view name;
    int64_t ahead;
    const char *winter, *summer;
};
constexpr Zone kZones[] = {{"Europe/London", 0, "GMT Standard Time", "GMT Daylight Time"}, {"Europe/Paris", 3600, "Romance Standard Time", "Romance Daylight Time"}};

inline const Zone* here = &kZones[0];
inline void use(std::string_view name) {
    here = &kZones[0];
    for (const Zone& zone : kZones)
        if (zone.name == name)
            here = &zone;
}

constexpr int64_t kLast = 32536850399;

constexpr bool summer(int64_t unixSeconds) {
    if (unixSeconds < 0 || unixSeconds > kLast)
        return false;
    const int64_t day = unixSeconds / 86400 + 719468;
    const int64_t era = day / 146097, inEra = day % 146097;
    const int64_t year = (inEra - inEra / 1460 + inEra / 36524 - inEra / 146096) / 365;
    const int64_t march = era * 146097 + year * 365 + year / 4 - year / 100 - 719468;
    const auto lastSunday = [](int64_t last) { return last - (last + 4) % 7; };
    const int64_t begins = lastSunday(march + 30) * 86400 + 3600, ends = lastSunday(march + 244) * 86400 + 3600;
    return unixSeconds >= begins && unixSeconds < ends;
}

inline int64_t offset(int64_t unixSeconds) {
    return unixSeconds < 0 || unixSeconds > kLast ? 0 : here->ahead + (summer(unixSeconds) ? 3600 : 0);
}

}
