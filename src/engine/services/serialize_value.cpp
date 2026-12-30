// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/curve_types.h"
#include "datatypes/internal.h"
#include "engine/model/detail.h"
#include "engine/services/common.h"

#include <algorithm>
#include <map>

namespace rbx::services {
namespace {

using model::detail::Input;
using model::detail::put;
using model::detail::putString;

constexpr uint8_t kNil = 0x01, kString = 0x02, kArray = 0x07, kDictionary = 0x08, kCapabilities = 0x22, kControlPoint = 0x23, kBuffer = 0x28;
constexpr int kDeepest = 100;
constexpr size_t kMostEntries = 250'000, kMostBytes = 4 * 1024 * 1024;
const char kCapabilitiesNew = 0;

[[noreturn]] void refuse(lua_State* L, const char* method, const std::string& why) {
    raiseError(L, std::string("SerializationService:") + method + ": " + why);
}

constexpr std::pair<const char*, int> kCapabilityBits[] = {{"RunClientScript", 8}, {"RunServerScript", 9}, {"AccessOutsideWrite", 11},
    {"Unassigned", 15}, {"LoadUnownedAsset", 16}, {"LoadString", 17}, {"ScriptGlobals", 18}, {"CreateInstances", 19}, {"Basic", 20}, {"Audio", 21},
    {"DataStore", 22}, {"Network", 23}, {"Physics", 24}, {"UI", 25}, {"CSG", 26}, {"Chat", 27}, {"Animation", 28}, {"AvatarAppearance", 29},
    {"Input", 30}, {"Environment", 31}, {"RemoteEvent", 32}, {"LegacySound", 33}, {"Players", 34}};

struct Writer {
    lua_State* L;
    std::string out;
    size_t entries = 0, bytes = 0;

    void count(size_t& total, size_t more, size_t most, const char* what) {
        if ((total += more) > most)
            refuse(L, "SerializeValue", "value has more than the maximum of " + std::to_string(most) + what);
    }
    void text(const char* data, size_t size) {
        count(bytes, size, kMostBytes, " bytes of strings, buffers and keys");
        putString(out, {data, size});
    }

    std::string keyAt(int idx) {
        if (lua_type(L, idx) == LUA_TNUMBER)
            return std::to_string(int(std::clamp(lua_tonumber(L, idx), -2147483648.0, 2147483647.0)));
        if (lua_type(L, idx) == LUA_TSTRING || lua_isvector(L, idx) || lua_isuserdata(L, idx)) {
            const InstanceRef object = toInstance(L, idx);
            const std::string value = object ? object->name : dt::variantText(L, idx);
            return lua_type(L, idx) == LUA_TSTRING ? value : "<" + dt::typeOfName(L, idx) + "> (" + value + ")";
        }
        raiseError(L, "Invalid table key type used");
    }

// by Prostone
    void table(int idx, int depth) {
        if (depth > kDeepest)
            refuse(L, "SerializeValue", "value has tables nested deeper than the maximum of " + std::to_string(kDeepest));
        lua_rawcheckstack(L, 6);
        if (const int length = lua_objlen(L, idx); length > 0 || lua_rawiter(L, idx, 0) < 0) {
            count(entries, size_t(length), kMostEntries, " table entries");
            out += char(kArray);
            put(out, uint32_t(length));
            for (int i = 1; i <= length; ++i) {
                lua_rawgeti(L, idx, i);
                value(lua_gettop(L), depth);
                lua_pop(L, 1);
            }
            return;
        }
        std::map<std::string, int> keys;
        for (int i = 0; (i = lua_rawiter(L, idx, i)) >= 0; lua_pop(L, 2))
            keys.emplace(keyAt(lua_gettop(L) - 1), i - 1);
        count(entries, keys.size(), kMostEntries, " table entries");
        out += char(kDictionary);
        put(out, uint32_t(keys.size()));
        for (const auto& [key, at] : keys) {
            text(key.data(), key.size());
            lua_rawiter(L, idx, at);
            value(lua_gettop(L), depth);
            lua_pop(L, 2);
        }
    }

    void value(int idx, int depth) {
        switch (lua_type(L, idx)) {
        case LUA_TSTRING: {
            size_t size = 0;
            const char* data = lua_tolstring(L, idx, &size);
            out += char(kString);
            return text(data, size);
        }
        case LUA_TBUFFER: {
            size_t size = 0;
            const void* data = lua_tobuffer(L, idx, &size);
            out += char(kBuffer);
            return text(static_cast<const char*>(data), size);
        }
        case LUA_TTABLE: return table(idx, depth + 1);
        case LUA_TNIL:
        case LUA_TTHREAD: out += char(kNil); return;
        default: break;
        }
        if (const dt::ControlPoint* point = dt::testControlPoint(L, idx)) {
            out += char(kControlPoint);
            for (const UDim2* v : {&point->position, &point->left, &point->right})
                for (const UDim* u : {&v->x, &v->y}) {
                    put(out, u->scale);
                    put(out, u->offset);
                }
            return;
        }
        if (const std::string set = dt::capabilitiesRepr(L, idx); !set.empty()) {
            uint64_t bits = 0;
            for (const auto& [name, bit] : kCapabilityBits)
                if (const size_t at = set.find(std::string(".") + name); at != std::string::npos && !std::isalnum(uint8_t(set[at + 1 + std::strlen(name)])))
                    bits |= uint64_t(1) << bit;
            out += char(kCapabilities);
            return put(out, bits);
        }
        if (std::optional<Variant> v = lua_isfunction(L, idx) || toInstance(L, idx) ? std::nullopt : dt::toVariant(L, idx); v && model::writeAnyValue(*v, out))
            return;
        const std::string type = dt::typeOfName(L, idx);
        if (type == "Enum" || type == "Enums" || type == "userdata" || type.ends_with("CurveKey")) {
            out += char(kNil);
            return;
        }
        refuse(L, "SerializeValue", "value contains a type that cannot be serialized");
    }
};

// made by Prostone - leakd.fr
struct Reader {
    lua_State* L;
    Input in;
    size_t entries = 0;

    std::string_view take(size_t size) {
        if (size > in.left())
            raiseError(L, "Unexpected end of file while reading bytes");
        return in.take(size);
    }
    std::string_view text() { return take(length()); }
    uint32_t length() {
        uint32_t out;
        std::memcpy(&out, take(4).data(), 4);
        return out;
    }

    void value(int depth) {
        lua_rawcheckstack(L, 6);
        const uint8_t kind = uint8_t(take(1)[0]);
        switch (kind) {
        case kNil: lua_pushnil(L); return;
        case kBuffer: {
            std::string_view data = text();
            void* to = lua_newbuffer(L, data.size());
            if (!data.empty())
                std::memcpy(to, data.data(), data.size());
            return;
        }
        case kArray:
        case kDictionary: {
            const uint32_t count = length();
            if (depth >= kDeepest || (entries += count) > kMostEntries || count > in.left())
                raiseError(L, "Unexpected end of file while reading bytes");
            lua_createtable(L, kind == kArray ? int(count) : 0, kind == kArray ? 0 : int(count));
            for (uint32_t i = 1; i <= count; ++i) {
                if (kind == kArray) {
                    value(depth + 1);
                    lua_rawseti(L, -2, int(i));
                    continue;
                }
                std::string_view key = text();
                lua_pushlstring(L, key.data(), key.size());
                value(depth + 1);
                lua_rawset(L, -3);
            }
            return;
        }
        case kControlPoint: {
            dt::ControlPoint point;
            for (UDim2* v : {&point.position, &point.left, &point.right})
                for (UDim* u : {&v->x, &v->y}) {
                    std::string_view data = take(8);
                    std::memcpy(&u->scale, data.data(), 4);
                    std::memcpy(&u->offset, data.data() + 4, 4);
                }
            dt::pushControlPoint(L, point);
            return;
        }
        case kCapabilities: {
            uint64_t bits;
            std::memcpy(&bits, take(8).data(), 8);
            pushKept(L, &kCapabilitiesNew);
            int items = 0;
            for (const auto& [name, bit] : kCapabilityBits)
                if (bits >> bit & 1) {
                    dt::push(L, enumValue("SecurityCapability", name));
                    ++items;
                }
            lua_call(L, items, 1);
            return;
        }
        default: break;
        }
        Variant v;
        bool good = true;
        try {
            v = model::readAnyValue(in, kind);
        } catch (const model::detail::Malformed&) {
            good = false;
        }
        if (!good)
            raiseError(L, "Unexpected end of file while reading bytes");
        dt::push(L, v);
    }
};

// LeakD Env Logger
void checkFormat(lua_State* L, int idx, const char* method) {
    if (lua_isnoneornil(L, idx))
        return;
    if (lua_istable(L, idx))
        refuse(L, method, "format must be a SerializationFormat");
    if (!dt::convert(L, idx, api::ValueType{api::TypeCategory::Enum, "SerializationFormat"}))
        castError(L, idx, "SerializationFormat");
    const api::EnumItem* item = checkEnum(L, idx, "SerializationFormat");
    if (item->value != 0)
        refuse(L, method, std::string("SerializationFormat.") + item->name + " is not yet implemented");
}

int serializeValue(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    checkFormat(L, 3, "SerializeValue");
    lua_settop(L, 2);
    Writer writer{L, {}};
    writer.value(2, 0);
    void* to = lua_newbuffer(L, writer.out.size());
    std::memcpy(to, writer.out.data(), writer.out.size());
    return 1;
}

int deserializeValue(lua_State* L) {
    checkFormat(L, 3, "DeserializeValue");
    size_t size = 0;
    const void* data = lua_tobuffer(L, 2, &size);
    if (!data)
        castError(L, 2, "buffer");
    const std::string bytes(static_cast<const char*>(data), size);
    Reader reader{L, Input(bytes)};
    reader.value(0);
    return 1;
}

}

void openSerializeValue(Env& env) {
    keepConstructor(env, &kCapabilitiesNew, "SecurityCapabilities", "new");
    registerMethod("SerializationService", "SerializeValue", serializeValue);
    registerMethod("SerializationService", "DeserializeValue", deserializeValue);
}

}

// by LeakD
