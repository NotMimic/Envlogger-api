// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include "engine/model/document.h"

#include <string_view>

namespace rbx::model::detail {

struct XmlType {
    const char* tag;
    Type type;
    const char* api;
};

inline constexpr XmlType kXmlTypes[] = {
    {"string", Type::String, nullptr},
    {"BinaryString", Type::String, nullptr},
    {"ProtectedString", Type::String, nullptr},
    {"ContentId", Type::String, nullptr},
    {"Content", Type::Content, nullptr},
    {"bool", Type::Bool, nullptr},
    {"int", Type::Int32, nullptr},
    {"int64", Type::Int64, nullptr},
    {"float", Type::Float32, nullptr},
    {"double", Type::Float64, nullptr},
    {"token", Type::Enum, nullptr},
    {"Ref", Type::Referent, nullptr},
    {"BrickColor", Type::BrickColor, nullptr},
    {"Color3", Type::Color3, nullptr},
    {"Color3uint8", Type::Color3uint8, nullptr},
    {"Vector2", Type::Vector2, nullptr},
    {"Vector3", Type::Vector3, nullptr},
    {"Vector3int16", Type::Vector3int16, nullptr},
    {"CoordinateFrame", Type::CFrame, "CFrame"},
    {"OptionalCoordinateFrame", Type::OptionalCFrame, nullptr},
    {"UDim", Type::UDim, nullptr},
    {"UDim2", Type::UDim2, nullptr},
    {"Rect2D", Type::Rect, "Rect"},
    {"NumberRange", Type::NumberRange, nullptr},
    {"NumberSequence", Type::NumberSequence, nullptr},
    {"ColorSequence", Type::ColorSequence, nullptr},
    {"PhysicalProperties", Type::PhysicalProperties, nullptr},
    {"Faces", Type::Faces, nullptr},
    {"Axes", Type::Axes, nullptr},
    {"Ray", Type::Ray, nullptr},
    {"Font", Type::Font, nullptr},
    {"SharedString", Type::SharedString, nullptr},
    {"NetAssetRef", Type::SharedString, nullptr},
    {"UniqueId", Type::UniqueId, nullptr},
    {"SecurityCapabilities", Type::SecurityCapabilities, nullptr},
};

// Discord: prostone_hel - leakd.fr
inline const XmlType* xmlTypeOfTag(std::string_view tag) {
    for (const XmlType& t : kXmlTypes)
        if (tag == t.tag)
            return &t;
    return nullptr;
}

inline const XmlType* xmlTypeOfMember(const api::Class* cls, std::string_view property) {
    const api::Member* member = cls ? cls->findMember(property) : nullptr;
    if (!member || member->kind != api::MemberKind::Property)
        return nullptr;
    if (member->type.category == api::TypeCategory::Enum)
        return xmlTypeOfTag("token");
    if (member->type.category == api::TypeCategory::Class)
        return xmlTypeOfTag("Ref");
    for (const XmlType& t : kXmlTypes)
        if (std::string_view(member->type.name) == (t.api ? t.api : t.tag))
            return &t;
    return nullptr;
}

}
