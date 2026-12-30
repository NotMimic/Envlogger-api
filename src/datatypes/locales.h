// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string_view>

namespace rbx::dt {

struct Names {
    const char* months[12];
    const char* monthsShort[12];
    const char* days[7];
    const char* daysShort[7];
    const char* daysMin[7];
};

struct Locale {
    std::string_view id;
    const Names* names;
    const char* formats[10];
    const char* (*meridiem)(int hour, int minute, bool lower);
};

const Locale& localeOf(std::string_view id);

}
