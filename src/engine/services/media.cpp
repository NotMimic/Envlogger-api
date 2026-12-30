// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media.h"

#include "core/tags.h"
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace rbx::services {
namespace {

template <class T>
Variant datatype(lua_State* L, int idx, const char* name) {
    if (std::optional<Variant> v = dt::toVariant(L, idx))
        if (std::holds_alternative<T>(*v))
            return *std::move(v);
    castError(L, idx, name);
}

Variant content(lua_State* L, int idx, const char* name) {
    if (lua_type(L, idx) == LUA_TSTRING)
        return *dt::convert(L, idx, {api::TypeCategory::DataType, "Content"});
    return datatype<Content>(L, idx, name);
}

using Reader = Variant (*)(lua_State*, int, const char*);
constexpr std::pair<const char*, Reader> kReaders[] = {
    {"Vector2", datatype<Vector2>}, {"Vector3", datatype<Vector3>}, {"Color3", datatype<Color3>},
    {"CoordinateFrame", datatype<CFrame>}, {"UDim2", datatype<UDim2>}, {"UDim", datatype<UDim>},
    {"Region3", datatype<Region3>}, {"Region3int16", datatype<Region3int16>},
    {"Vector3int16", datatype<Vector3int16>}, {"NumberRange", datatype<NumberRange>}, {"Content", content},
    {"TweenInfo", datatype<TweenInfo>},
};

void checkTable(lua_State* L, int idx, std::string_view name) {
    if (!lua_istable(L, idx))
        castError(L, idx, std::string(name).c_str());
    if (name == "Instances")
        return;
    const bool dictionary = name == "Dictionary" || name == "Map";
    const int top = lua_gettop(L);
    const bool empty = lua_rawiter(L, idx, 0) < 0;
    lua_settop(L, top);
    if (!empty && dictionary == (castName(L, idx) == "Array"))
        castError(L, idx, std::string(name).c_str());
}

// LeakD Env Logger
double wholeNumber(double v) {
    return std::isfinite(v) ? std::trunc(v) : 0;
}

Variant parseDefault(const api::Param& p) {
    std::string_view type = p.type.name;
    if (p.type.category == api::TypeCategory::Enum)
        return enumValue(p.type.name, p.defaultValue);
    if (type == "bool")
        return std::string_view(p.defaultValue) == "true";
    if (type == "float")
        return double(float(std::strtod(p.defaultValue, nullptr)));
    if (type == "double" || type == "int" || type == "int64")
        return std::strtod(p.defaultValue, nullptr);
    if (type == "string")
        return std::string(p.defaultValue);
    return {};
}

}

Variant checkValue(lua_State* L, int idx, const api::ValueType& type) {
    std::string_view name = type.name;
    const bool optional = !name.empty() && name.back() == '?';
    if (optional)
        name.remove_suffix(1);
    if (lua_isnoneornil(L, idx)) {
        if (optional || name == "Variant" || (lua_isnil(L, idx) && type.category == api::TypeCategory::Class))
            return {};
        missingArgument(L, idx - 1);
    }
    if (type.category == api::TypeCategory::Enum)
        return EnumValue{api::findEnum(name), checkEnum(L, idx, std::string(name).c_str())};
    if (type.category == api::TypeCategory::Class) {
        InstanceRef object = checkObject(L, idx);
        return object->isA(name) ? object : InstanceRef();
    }
    if (name == "bool")
        return dt::reflectBool(L, idx);
    if (name == "float")
        return double(float(checkNumber(L, idx, "float")));
    if (name == "double")
        return checkNumber(L, idx, "double");
    if (name == "int")
        return double(dt::toInt32(std::round(checkNumber(L, idx, "int"))));
    if (name == "int64")
        return wholeNumber(checkNumber(L, idx, "int64"));
    if (name == "string")
        return checkString(L, idx);
    if (name == "Array" || name == "Dictionary" || name == "Map" || name == "Instances") {
        checkTable(L, idx, name);
        return {};
    }
    if (name == "Function") {
        checkFunction(L, idx);
        return {};
    }
    if (name == "buffer") {
        if (!lua_isbuffer(L, idx))
            missingArgument(L, idx - 1);
        return {};
    }
    if (name == "SharedTable") {
        if (!lua_touserdatatagged(L, idx, kTagSharedTable))
            castError(L, idx, "SharedTable");
        return {};
    }
    if (name == "CFrame")
        name = "CoordinateFrame";
    for (const auto& [reader, read] : kReaders)
        if (name == reader)
            return read(L, idx, reader);
    return {};
}

// by LeakD
Args::Args(lua_State* L) : L_(L) {
    const ApiDesc* desc = threadInfo(L).current;
    InstanceRef receiver = self(L);
    const api::Member* member = desc && receiver ? receiver->cls->findMember(desc->debugName) : nullptr;
    if (!member)
        return;
    values_.resize(member->paramCount);
    for (int i = member->paramCount; i >= 1; --i) {
        const api::Param& p = member->params[i - 1];
        if (std::string_view(p.type.name) == "Tuple")
            continue;
        if (p.defaultValue && lua_isnoneornil(L, at(i)))
            values_[i - 1] = parseDefault(p);
        else
            values_[i - 1] = checkValue(L, at(i), p.type);
    }
}

const Variant& Args::value_(int i) const {
    static const Variant none;
    return i >= 1 && size_t(i) <= values_.size() ? values_[i - 1] : none;
}

bool Args::given(int i) const { return !lua_isnoneornil(L_, at(i)); }
double Args::num(int i) const { return get<double>(i); }
int Args::integer(int i) const { return dt::toInt32(get<double>(i)); }
bool Args::flag(int i) const { return get<bool>(i); }
const std::string& Args::str(int i) const { return get<std::string>(i); }
InstanceRef Args::object(int i) const { return get<InstanceRef>(i); }
const api::EnumItem* Args::item(int i) const { return get<EnumValue>(i).item; }

bool pushField(lua_State* L, int table, const char* key) {
    if (!lua_istable(L, table))
        return false;
    lua_rawgetfield(L, table, key);
    if (!lua_isnil(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

std::optional<Variant> option(lua_State* L, int table, const char* key, const api::ValueType& type) {
    if (!pushField(L, table, key))
        return std::nullopt;
    Variant value = checkValue(L, lua_gettop(L), type);
    lua_pop(L, 1);
    return value;
}

// Discord: prostone_hel - leakd.fr
const api::EnumItem* enumOption(lua_State* L, int table, const char* key, const char* enumName) {
    std::optional<Variant> v = option(L, table, key, {api::TypeCategory::Enum, enumName});
    const EnumValue* e = v ? std::get_if<EnumValue>(&*v) : nullptr;
    return e ? e->item : nullptr;
}

void pushText(lua_State* L, std::string_view text) { lua_pushlstring(L, text.data(), text.size()); }

void pushNumbers(lua_State* L, const std::vector<double>& list) { pushValues(L, list); }

void pushStrings(lua_State* L, const std::vector<std::string>& list) { pushValues(L, list); }

void setField(lua_State* L, const char* key, const Variant& value) {
    dt::push(L, value);
    lua_rawsetfield(L, -2, key);
}

std::string_view bufferAt(lua_State* L, int idx) {
    size_t size = 0;
    const void* data = lua_tobuffer(L, idx, &size);
    return data ? std::string_view(static_cast<const char*>(data), size) : std::string_view();
}

void pushBuffer(lua_State* L, std::string_view bytes) {
    if (!fitsMemory(L, envOf(L), bytes.size()))
        raiseError(L, "not enough memory");
    void* data = lua_newbuffer(L, bytes.size());
    if (!bytes.empty())
        std::memcpy(data, bytes.data(), bytes.size());
}

void openMedia(Env& env) {
    openEditableImage();
    openEditableMesh();
    openAssetService();
    openVoxels();
    openSolidModelling();
    openEncoding();
    openReflectionService(env);
    openStyles();
    openAvatar();
    openEffects();
}

}

// by LeakD - leakd.fr
