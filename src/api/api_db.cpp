// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "api/api_tables.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace rbx::api {
namespace {

template <class T>
const T* findByName(const T* first, size_t count, std::string_view name) {
    const T* last = first + count;
    const T* it = std::lower_bound(first, last, name, [](const T& e, std::string_view n) { return std::string_view(e.name) < n; });
    return it != last && name == it->name ? it : nullptr;
}

bool same(std::string_view a, const char* b) {
    for (const char c : a)
        if (*b == '\0' || *b++ != c) return false;
    return *b == '\0';
}

class ClassIndex {
public:
    ClassIndex() : slots_(kSlots) {
        for (uint32_t i = 0; i < tables::classCount; ++i) {
            const std::string_view name = tables::classes[i].name;
            uint32_t at = placeOf(name);
            while (slots_[at % kSlots].name) ++at;
            slots_[at % kSlots] = {name.data(), uint32_t(name.size()), i};
        }
    }
    const Class* find(std::string_view name) const {
        for (uint32_t at = placeOf(name);; ++at) {
            const Slot& slot = slots_[at % kSlots];
            if (!slot.name) return nullptr;
            if (slot.length == name.size() && std::memcmp(slot.name, name.data(), name.size()) == 0) return tables::classes + slot.cls;
        }
    }

private:
    static constexpr uint32_t kSlots = 2048;
    struct Slot {
        const char* name = nullptr;
        uint32_t length = 0, cls = 0;
    };
    std::vector<Slot> slots_;

// by Prostone
    static uint32_t placeOf(std::string_view name) {
        const size_t n = name.size();
        uint64_t head = 0, tail = 0;
        if (n >= 8) {
            std::memcpy(&head, name.data(), 8);
            std::memcpy(&tail, name.data() + n - 8, 8);
        } else {
            for (const char c : name) head = head << 8 | uint8_t(c);
        }
        const uint64_t mixed = ((head * 0x9E3779B97F4A7C15u) ^ (tail + n)) * 0xFF51AFD7ED558CCDu;
        return uint32_t(mixed >> 40);
    }
};

using Members = std::unordered_map<std::string_view, const Member*>;

const Members& membersOf(const Class& cls) {
    static std::vector<std::atomic<const Members*>> known(tables::classCount);
    std::atomic<const Members*>& slot = known[size_t(&cls - tables::classes)];
    if (const Members* members = slot.load(std::memory_order_acquire)) return *members;
    auto made = std::make_unique<Members>();
    for (const Class* c = &cls; c; c = c->super)
        for (const Member& m : c->ownMembers()) made->try_emplace(m.name, &m);
    const Members* none = nullptr;
    if (!slot.compare_exchange_strong(none, made.get(), std::memory_order_acq_rel)) return *none;
    return *made.release();
}

}

bool Class::isA(std::string_view className) const {
    for (const Class* c = this; c; c = c->super)
        if (same(className, c->name)) return true;
    return className == kRootClass;
}

const Member* Class::findMember(std::string_view memberName) const {
    if (std::less<>()(this, tables::classes) || !std::less<>()(this, tables::classes + tables::classCount)) {
        for (const Member& m : ownMembers())
            if (memberName == m.name) return &m;
        return super ? super->findMember(memberName) : nullptr;
    }
    const Members& members = membersOf(*this);
    const auto it = members.find(memberName);
    return it == members.end() ? nullptr : it->second;
}

// made by Prostone - leakd.fr
const EnumItem* Enum::byName(std::string_view itemName) const {
    const tables::EnumIndex& index = tables::enumIndex[this - tables::enums];
    const tables::NameEntry* entry = findByName(index.names, index.nameCount, itemName);
    return entry ? items + entry->item : nullptr;
}

const EnumItem* Enum::byValue(int value) const {
    const uint16_t* first = tables::enumIndex[this - tables::enums].byValue;
    const uint16_t* last = first + itemCount;
    const uint16_t* it = std::lower_bound(first, last, value, [this](uint16_t i, int v) { return items[i].value < v; });
    return it != last && items[*it].value == value ? items + *it : nullptr;
}

const Class* findClass(std::string_view name) {
    static const ClassIndex& index = *new ClassIndex;
    return index.find(name);
}
const Enum* findEnum(std::string_view name) { return findByName(tables::enums, tables::enumCount, name); }
std::span<const Class> allClasses() { return {tables::classes, tables::classCount}; }
std::span<const Enum> allEnums() { return {tables::enums, tables::enumCount}; }
const char* robloxVersion() { return tables::version; }

}
