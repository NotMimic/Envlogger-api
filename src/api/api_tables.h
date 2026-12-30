// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include <cstddef>

namespace rbx::api::tables {

struct NameEntry {
    const char* name;
    uint16_t item;
};

struct EnumIndex {
    const NameEntry* names;
    uint32_t nameCount;
    const uint16_t* byValue;
};

extern const Class classes[];
extern const size_t classCount;
extern const Member* const unsaved[];
extern const size_t unsavedCount;
extern const Member* const unloaded[];
extern const size_t unloadedCount;
extern const Enum enums[];
extern const EnumIndex enumIndex[];
extern const size_t enumCount;
extern const char* const version;

}
