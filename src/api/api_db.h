// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <span>
#include <string_view>

namespace rbx::api {

enum class Security : uint8_t { None, LocalUser, Plugin, RobloxScript, Roblox, NotAccessible };

enum class TypeCategory : uint8_t { Primitive, DataType, Enum, Class, Group };

struct ValueType {
    TypeCategory category;
    const char* name;
};

enum MemberFlag : uint32_t {
    kDeprecated = 1u << 0,
    kHidden = 1u << 1,
    kNotScriptable = 1u << 2,
    kReadOnly = 1u << 3,
    kNotReplicated = 1u << 4,
    kYields = 1u << 5,
    kCanYield = 1u << 6,
    kNoYield = 1u << 7,
    kCustomLuaState = 1u << 8,
    kNotBrowsable = 1u << 9,
    kWriteOnly = 1u << 10,
    kCloudRead = 1u << 11,
    kCloudWrite = 1u << 12,
    kInternalTest = 1u << 13,
};

enum class MemberKind : uint8_t { Property, Function, Event, Callback };

struct Param {
    const char* name;
    ValueType type;
    const char* defaultValue;
};

struct Member {
    MemberKind kind;
    const char* name;
    ValueType type;
    Security read;
    Security write;
    uint32_t flags;
    const char* defaultValue;
    const Param* params;
    uint16_t paramCount;
    const char* capability;
    const char* preferredName;
};

// made by Prostone - leakd.fr
enum ClassFlag : uint32_t {
    kNotCreatable = 1u << 0,
    kService = 1u << 1,
    kClassNotReplicated = 1u << 2,
    kClassDeprecated = 1u << 3,
    kClassNotBrowsable = 1u << 4,
};

inline constexpr std::string_view kRootClass = "<<<ROOT>>>";

struct Class {
    const char* name;
    const Class* super;
    uint32_t flags;
    const Member* members;
    uint32_t memberCount;

    std::span<const Member> ownMembers() const { return {members, memberCount}; }
    bool isA(std::string_view className) const;
    const Member* findMember(std::string_view memberName) const;
};

struct EnumItem {
    const char* name;
    int value;
    bool deprecated;
};

struct Enum {
    const char* name;
    const EnumItem* items;
    uint32_t itemCount;

    std::span<const EnumItem> all() const { return {items, itemCount}; }
    const EnumItem* byName(std::string_view itemName) const;
    const EnumItem* byValue(int value) const;
};

const Class* findClass(std::string_view name);
const Enum* findEnum(std::string_view name);
std::span<const Class> allClasses();
std::span<const Enum> allEnums();
const char* robloxVersion();

}

// LeakD Env Logger
