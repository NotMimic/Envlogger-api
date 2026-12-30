// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rbx::model {

enum class Type : uint8_t {
    None = 0x00,
    String = 0x01,
    Bool = 0x02,
    Int32 = 0x03,
    Float32 = 0x04,
    Float64 = 0x05,
    UDim = 0x06,
    UDim2 = 0x07,
    Ray = 0x08,
    Faces = 0x09,
    Axes = 0x0A,
    BrickColor = 0x0B,
    Color3 = 0x0C,
    Vector2 = 0x0D,
    Vector3 = 0x0E,
    CFrame = 0x10,
    Enum = 0x12,
    Referent = 0x13,
    Vector3int16 = 0x14,
    NumberSequence = 0x15,
    ColorSequence = 0x16,
    NumberRange = 0x17,
    Rect = 0x18,
    PhysicalProperties = 0x19,
    Color3uint8 = 0x1A,
    Int64 = 0x1B,
    SharedString = 0x1C,
    Bytecode = 0x1D,
    OptionalCFrame = 0x1E,
    UniqueId = 0x1F,
    Font = 0x20,
    SecurityCapabilities = 0x21,
    Content = 0x22,
    AssetContentMap = 0x23,
};

// LeakD Env Logger
struct Value {
    Type type = Type::None;
    Variant data;
    int64_t number = 0;
};

struct Property {
    uint32_t name;
    Value value;
};

struct Item {
    uint32_t className;
    int32_t parent = -1;
    bool service = false;
    std::vector<Property> properties;
};

struct Document {
    std::vector<std::string> names;
    std::vector<Item> items;
    std::vector<int32_t> order;
    std::vector<std::pair<std::string, std::string>> metadata;

    uint32_t intern(std::string_view name);
    const std::string& nameOf(const Item& item) const { return names[item.className]; }
    const Value* find(const Item& item, std::string_view property) const;

private:
    std::unordered_map<std::string, uint32_t> index_;
};

struct Limits {
    size_t file = size_t(64) << 20;
    size_t memory = size_t(256) << 20;
    size_t items = 500'000;
};

bool read(std::string_view file, const Limits& limits, Document& out, std::string& error);
bool readBinary(std::string_view file, const Limits& limits, Document& out, std::string& error);
bool readXml(std::string_view file, const Limits& limits, Document& out, std::string& error);

std::string writeBinary(const Document& document, size_t maxSize = size_t(256) << 20);
std::string writeXml(const Document& document, size_t maxSize = size_t(256) << 20);

// by LeakD
using Attributes = std::vector<std::pair<std::string, Variant>>;
bool readAttributes(std::string_view blob, Attributes& out);
std::string writeAttributes(const std::map<std::string, Variant, std::less<>>& attributes);

std::vector<std::string> readTags(std::string_view blob);
std::string writeTags(const std::vector<std::string>& tags);

bool rotationOf(uint8_t id, std::array<float, 9>& out);
uint8_t rotationId(const std::array<float, 9>& r);

}
