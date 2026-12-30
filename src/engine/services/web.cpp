// LeakD Env Logger - by Prostone - leakd.fr
#include "core/json.h"
#include "engine/services/account.h"
#include "engine/services/common.h"
#include "engine/services/json_number.h"
#include "engine/services/memory_charge.h"
#include "engine/services/services.h"

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <ctime>
#include <limits>
#include <optional>
#include <random>

namespace rbx::services {
namespace {

constexpr double kRequestTime = 0.12;
constexpr size_t kMaxJson = 64u << 20;

std::string jsonNumber(double v) {
    if (std::isnan(v))
        return "{\"m\":null,\"t\":\"numeric\",\"v\":\"nan\"}";
    if (std::isinf(v))
        return std::string("{\"m\":null,\"t\":\"numeric\",\"v\":\"") + (v > 0 ? "inf" : "-inf") + "\"}";
    return jsonDigits(v);
}

void jsonString(std::string& out, const char* data, size_t size) {
    out += '"';
    for (size_t i = 0; i < size; ++i) {
        unsigned char c = static_cast<unsigned char>(data[i]);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char escape[8];
                std::snprintf(escape, sizeof escape, "\\u%04X", c);
                out += escape;
            } else {
                out += char(c);
            }
        }
    }
    out += '"';
}

// Discord: prostone_hel - leakd.fr
std::string base64(const unsigned char* data, size_t size) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < size; i += 3) {
        uint32_t n = data[i] << 16 | (i + 1 < size ? data[i + 1] << 8 : 0) | (i + 2 < size ? data[i + 2] : 0);
        out += table[n >> 18];
        out += table[(n >> 12) & 63];
        out += i + 1 < size ? table[(n >> 6) & 63] : '=';
        out += i + 2 < size ? table[n & 63] : '=';
    }
    return out;
}

std::optional<std::string> fromBase64(std::string_view text) {
    static const std::array<int8_t, 256> values = [] {
        std::array<int8_t, 256> out;
        out.fill(-1);
        for (int i = 0; i < 64; ++i)
            out[uint8_t("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[i])] = int8_t(i);
        return out;
    }();
    if (text.size() % 4)
        return std::nullopt;
    for (int i = 0; i < 2 && text.ends_with('='); ++i)
        text.remove_suffix(1);
    std::string out;
    out.reserve(text.size() / 4 * 3 + 2);
    uint32_t bits = 0;
    int have = 0;
    for (char c : text) {
        const int value = values[uint8_t(c)];
        if (value < 0)
            return std::nullopt;
        bits = bits << 6 | uint32_t(value);
        have += 6;
        if (have >= 8)
            out += char(bits >> (have -= 8));
    }
    return out;
}

constexpr int kJsonLevel = 1;

std::string jsonBuffer(lua_State* L, const unsigned char* data, size_t size) {
    MemoryCharge work;
    const size_t bound = ZSTD_compressBound(size);
    work.set(L, size * 2 + bound * 2 + ZSTD_estimateCCtxSize_usingCParams(ZSTD_getCParams(kJsonLevel, size, 0)));
    std::string compressed(bound, '\0');
    const size_t got = ZSTD_compress(compressed.data(), bound, data, size, kJsonLevel);
    const std::string head = "{\"m\":null,\"t\":\"buffer\",";
    if (!ZSTD_isError(got) && (got + 2) / 3 < (size + 2) / 3)
        return head + "\"zbase64\":\"" + base64(reinterpret_cast<const unsigned char*>(compressed.data()), got) + "\"}";
    return head + "\"base64\":\"" + base64(data, size) + "\"}";
}

// by LeakD - leakd.fr
struct Encoder {
    lua_State* L;
    std::string out;
    std::vector<const void*> open;

    void value(int idx) {
        idx = lua_absindex(L, idx);
        if (out.size() > kMaxJson)
            raiseError(L, "not enough memory");
        switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN: out += lua_toboolean(L, idx) ? "true" : "false"; return;
        case LUA_TNUMBER: out += jsonNumber(lua_tonumber(L, idx)); return;
        case LUA_TSTRING: {
            size_t size = 0;
            const char* data = lua_tolstring(L, idx, &size);
            if (size > kMaxJson)
                raiseError(L, "not enough memory");
            jsonString(out, data, size);
            return;
        }
        case LUA_TBUFFER: {
            size_t size = 0;
            auto* data = static_cast<const unsigned char*>(lua_tobuffer(L, idx, &size));
            if (size > kMaxJson)
                raiseError(L, "not enough memory");
            out += jsonBuffer(L, data, size);
            return;
        }
        case LUA_TTABLE: table(idx); return;
        default: out += "null"; return;
        }
    }

    void table(int idx) {
        const void* pointer = lua_topointer(L, idx);
        if (std::find(open.begin(), open.end(), pointer) != open.end())
            raiseError(L, "tables cannot be cyclic");
        if (open.size() >= 512)
            raiseError(L, "Can't convert to JSON");
        open.push_back(pointer);
        lua_rawcheckstack(L, 6);
        if (const int n = lua_objlen(L, idx)) {
            out += '[';
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, idx, i);
                if (i > 1)
                    out += ',';
                value(-1);
                lua_pop(L, 1);
                if (out.size() > kMaxJson)
                    raiseError(L, "not enough memory");
            }
            out += ']';
        } else {
            size_t start = out.size();
            out += '{';
            bool any = false;
            lua_pushnil(L);
            while (lua_next(L, idx)) {
                int type = lua_type(L, -2);
                if (type != LUA_TSTRING && type != LUA_TNUMBER && type != LUA_TTABLE)
                    raiseError(L, "Invalid table key type used");
                if (any)
                    out += ',';
                any = true;
                if (type == LUA_TTABLE) {
                    char name[64];
                    std::snprintf(name, sizeof name, "<Table> (table: 0x%016llx)",
                        static_cast<unsigned long long>(lua_encodepointer(L, reinterpret_cast<uintptr_t>(lua_topointer(L, -2)))));
                    jsonString(out, name, std::strlen(name));
                } else if (type == LUA_TNUMBER) {
                    std::string key = jsonNumber(std::trunc(lua_tonumber(L, -2)));
                    jsonString(out, key.data(), key.size());
                } else {
                    size_t size = 0;
                    const char* key = lua_tolstring(L, -2, &size);
                    jsonString(out, key, size);
                }
                out += ':';
                value(-1);
                lua_pop(L, 1);
            }
            out += '}';
            if (!any)
                out.replace(start, std::string::npos, "[]");
        }
        open.pop_back();
    }
};

// leakd.fr
int jsonEncode(lua_State* L) {
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    Encoder encoder{L};
    encoder.value(2);
    lua_pushlstring(L, encoder.out.data(), encoder.out.size());
    return 1;
}

bool fitsDouble(const json::Value& number) {
    if (std::isinf(number.number))
        return false;
    const std::string& text = number.string;
    size_t e = text.find_first_of("eE");
    if (e == std::string::npos || e + 1 >= text.size() || text[e + 1] == '-')
        return true;
    size_t dot = text.find('.');
    size_t fraction = dot == std::string::npos || dot > e ? 0 : e - dot - 1;
    size_t exponent = 0;
    for (size_t i = e + (text[e + 1] == '+' ? 2 : 1); i < text.size() && exponent <= 308 + fraction; ++i)
        exponent = exponent * 10 + size_t(text[i] - '0');
    return exponent <= 308 + fraction;
}

bool numbersFit(const json::Value& value) {
    using Type = json::Value::Type;
    if (value.type == Type::Number)
        return fitsDouble(value);
    for (const json::Value& item : value.array)
        if (!numbersFit(item))
            return false;
    for (const auto& [key, member] : value.object)
        if (!numbersFit(member))
            return false;
    return true;
}

bool pushEngineValue(lua_State* L, const json::Value& object) {
    using Type = json::Value::Type;
    auto first = [&](std::string_view key) -> const json::Value* {
        for (const auto& [name, value] : object.object)
            if (name == key)
                return &value;
        return nullptr;
    };
    const json::Value* mark = first("m");
    if (!mark || mark->type != Type::Null)
        return false;
    auto text = [&](const char* key) {
        const json::Value* value = first(key);
        return value && value->type == Type::String ? &value->string : nullptr;
    };
    const std::string* type = text("t");
    if (type && *type == "numeric") {
        const std::string* v = text("v");
        if (v && *v == "nan")
            lua_pushnumber(L, std::numeric_limits<double>::quiet_NaN());
        else if (v && (*v == "inf" || *v == "-inf"))
            lua_pushnumber(L, v->front() == '-' ? -HUGE_VAL : HUGE_VAL);
        else
            raiseError(L, "Unknown numeric value");
        return true;
    }
    if (!type || *type != "buffer")
        raiseError(L, "Unknown engine type");
    const std::string* packed = text("zbase64");
    const std::string* source = packed ? packed : text("base64");
    if (!source)
        raiseError(L, "invalid buffer node");
    const std::optional<std::string> bytes = fromBase64(*source);
    if (!bytes)
        raiseError(L, "invalid base64 data");
    if (!packed) {
        if (!fitsMemory(L, envOf(L), bytes->size()))
            raiseError(L, "not enough memory");
        void* out = lua_newbuffer(L, bytes->size());
        if (!bytes->empty())
            std::memcpy(out, bytes->data(), bytes->size());
        return true;
    }
    const unsigned long long size = ZSTD_getFrameContentSize(bytes->data(), bytes->size());
    if (size == ZSTD_CONTENTSIZE_ERROR || size == ZSTD_CONTENTSIZE_UNKNOWN)
        raiseError(L, "ZSTD_getFrameContentSize returned error Invalid content size");
    if (size > (bytes->size() / 4 + 1) * (128ull << 10))
        raiseError(L, "ZSTD_decompress returned error Src size is incorrect");
    if (!fitsMemory(L, envOf(L), size_t(size)))
        raiseError(L, "not enough memory");
    char none = 0;
    void* out = lua_newbuffer(L, size_t(size));
    const size_t got = ZSTD_decompress(size ? out : &none, size_t(size), bytes->data(), bytes->size());
    if (ZSTD_isError(got))
        raiseError(L, std::string("ZSTD_decompress returned error ") + ZSTD_getErrorName(got));
    return true;
}

// by Prostone
void push(lua_State* L, const json::Value& value, bool engineValues) {
    lua_rawcheckstack(L, 4);
    using Type = json::Value::Type;
    switch (value.type) {
    case Type::Null: lua_pushnil(L); break;
    case Type::Bool: lua_pushboolean(L, value.boolean); break;
    case Type::Number:
        lua_pushnumber(L, value.number == 0 && value.string.find_first_of(".eE") == std::string::npos ? 0.0 : value.number);
        break;
    case Type::String: lua_pushlstring(L, value.string.data(), value.string.size()); break;
    case Type::Array:
        lua_createtable(L, int(value.array.size()), 0);
        for (size_t i = 0; i < value.array.size(); ++i) {
            push(L, value.array[i], engineValues);
            lua_rawseti(L, -2, int(i + 1));
        }
        break;
    case Type::Object:
        if (engineValues && pushEngineValue(L, value))
            break;
        lua_createtable(L, 0, int(value.object.size()));
        for (const auto& [key, member] : value.object) {
            if (member.type == Type::Null)
                continue;
            lua_pushlstring(L, key.data(), key.size());
            push(L, member, engineValues);
            lua_rawset(L, -3);
        }
        break;
    }
}

}

void pushJson(lua_State* L, const json::Value& value) { push(L, value, false); }

namespace {

int jsonDecode(lua_State* L) {
    std::string text = checkString(L, 2);
    if (text.size() > (16u << 20))
        raiseError(L, "not enough memory");
    std::string error;
    std::optional<json::Value> value = json::parse(std::string_view(text).substr(0, text.find('\0')), &error);
    if (!value || !numbersFit(*value))
        raiseError(L, "Can't parse JSON");
    push(L, *value, true);
    return 1;
}

// made by Prostone - leakd.fr
int urlEncode(lua_State* L) {
    std::string text = checkString(L, 2);
    std::string out;
    static const char* hex = "0123456789ABCDEF";
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            out += char(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

struct HttpData {
    std::mt19937_64 random;
    bool seeded = false;
};

int generateGuid(lua_State* L) {
    InstanceRef service = self(L);
    bool wrap = optBool(L, 2, true);
    HttpData& data = stateOf<HttpData>(service);
    if (!data.seeded) {
        uint64_t seed = envOf(L).config.randomSeed;
        data.random.seed(seed ? seed : (uint64_t(std::random_device{}()) << 32 | std::random_device{}()));
        data.seeded = true;
    }
    uint64_t a = data.random(), b = data.random();
    a = (a & ~0xF000ull) | 0x4000ull;
    b = (b & ~(0xC000ull << 48)) | (0x8000ull << 48);
    char guid[40];
    std::snprintf(guid, sizeof guid, "%08X-%04X-%04X-%04X-%012llX", unsigned(a >> 32), unsigned(a >> 16) & 0xFFFF,
        unsigned(a) & 0xFFFF, unsigned(b >> 48), (unsigned long long)(b & 0xFFFFFFFFFFFFull));
    std::string out = wrap ? "{" + std::string(guid) + "}" : guid;
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

int serverOnlyRequest(lua_State* L) {
    checkString(L, 2);
    raiseError(L, "Http requests can only be executed by game server");
}

// LeakD Env Logger
int requestAsync(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2))
        castError(L, 2, "Dictionary");
    raiseError(L, "Http requests can only be executed by game server");
}

constexpr const char* kNoDataStore = "DataStore can't be accessed from client";
constexpr const char* kNoMessaging = "MessagingService can only be executed by game server";

int getDataStore(lua_State* L) {
    checkString(L, 2);
    raiseError(L, kNoDataStore);
}

int otherDataStores(lua_State* L) {
    raiseError(L, kNoDataStore);
}

int getRequestBudget(lua_State* L) {
    static const std::pair<std::string_view, int> budgets[] = {{"GetAsync", 2100}, {"SetIncrementAsync", 2100},
        {"UpdateAsync", 2100}, {"GetSortedAsync", 110}, {"SetIncrementSortedAsync", 300}, {"OnUpdate", 17},
        {"ListAsync", 110}, {"GetVersionAsync", 110}, {"RemoveVersionAsync", 110}, {"StandardRead", 2100},
        {"StandardWrite", 2100}, {"StandardList", 110}, {"StandardRemove", 2100}, {"OrderedRead", 2100},
        {"OrderedWrite", 300}, {"OrderedList", 110}, {"OrderedRemove", 300}};
    const api::EnumItem* type = checkEnum(L, 2, "DataStoreRequestType");
    int budget = 0;
    for (const auto& [name, value] : budgets)
        if (name == type->name)
            budget = value;
    lua_pushnumber(L, budget);
    return 1;
}

int publishAsync(lua_State* L) {
    checkString(L, 2);
    raiseError(L, kNoMessaging);
}

int subscribeAsync(lua_State* L) {
    checkString(L, 2);
    checkFunction(L, 3);
    raiseError(L, kNoMessaging);
}

// by LeakD
int memoryStore(lua_State* L) {
    checkString(L, 2);
    raiseError(L, "MemoryStoreService must be called from a Server.");
}

void field(lua_State* L, const char* name, double value) {
    lua_pushnumber(L, value);
    lua_setfield(L, -2, name);
}
void field(lua_State* L, const char* name, const std::string& value) {
    lua_pushlstring(L, value.data(), value.size());
    lua_setfield(L, -2, name);
}
void boolean(lua_State* L, const char* name, bool value) {
    lua_pushboolean(L, value);
    lua_setfield(L, -2, name);
}

}

void pushProductInfo(lua_State* L, double id, std::string_view type) {
    const Config& config = envOf(L).config;
    const bool asset = type != "Product" && type != "GamePass", place = asset && id == double(config.placeId);
    lua_newtable(L);
    field(L, "AssetId", asset ? id : 0.0);
    field(L, "TargetId", id);
    field(L, "ProductId", type == "Product" ? id : 0.0);
    field(L, "AssetTypeId", place ? 9.0 : type == "GamePass" ? 34.0 : 0.0);
    field(L, "Name", std::string(place ? "Place" : type == "Product" ? "Product" : type == "GamePass" ? "Pass" : "Asset"));
    field(L, "Description", std::string());
    field(L, "IconImageAssetId", 0.0);
    field(L, "ContentRatingTypeId", 0.0);
    field(L, "MinimumMembershipLevel", 0.0);
    field(L, "ProductType", std::string(type == "Product" ? "Developer Product" : type == "GamePass" ? "Game Pass" : "User Product"));
    if (!asset) {
        const double price = 5.0 * (1 + simulated(envOf(L), "price:" + std::to_string((long long)std::clamp(id, 0.0, 1e18)))() % 40);
        field(L, "PriceInRobux", price);
        field(L, "UserBasePriceInRobux", price);
        lua_newtable(L);
        lua_setfield(L, -2, "PriceDiscountDetails");
    }
    field(L, "Created", std::string("2020-01-01T00:00:00Z"));
    field(L, "Updated", std::string("2020-01-01T00:00:00Z"));
    field(L, "Sales", 0.0);
    for (const char* flag : {"IsPublicDomain", "IsNew", "IsLimited", "IsLimitedUnique"})
        boolean(L, flag, false);
    boolean(L, "IsForSale", !asset);
    lua_newtable(L);
    field(L, "Id", double(config.creatorId));
    field(L, "CreatorTargetId", double(config.creatorId));
    field(L, "CreatorType", config.creatorType);
    field(L, "Name", std::string("Creator"));
    boolean(L, "HasVerifiedBadge", false);
    lua_setfield(L, -2, "Creator");
}

// Discord: prostone_hel - leakd.fr
namespace {

int getProductInfo(lua_State* L) {
    double id = checkNumber(L, 2, "int64");
    const api::EnumItem* type = lua_isnoneornil(L, 3) ? nullptr : checkEnum(L, 3, "InfoType");
    if (id < 0)
        raiseError(L, "MarketplaceService:GetProductInfo() " + std::to_string((long long)std::max(id, -1e18)) +
                          " is not a valid assetId");
    pushProductInfo(L, id, type ? type->name : "Asset");
    return yieldWith(L, kRequestTime, 1);
}

int userOwnsGamePass(lua_State* L) {
    double user = checkNumber(L, 2, "User");
    const double pass = checkNumber(L, 3, "int64");
    if (user != double(envOf(L).config.player.userId))
        raiseError(L, "MarketPlace:UserOwnsGamePassAsync() can only query local player");
    lua_pushboolean(L, accountHas(envOf(L), "gamePasses", pass));
    return yieldWith(L, kRequestTime, 1);
}

int playerOwns(lua_State* L) {
    checkClass(L, 2, "Player");
    checkNumber(L, 3, "int64");
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}

int prompt(lua_State* L) {
    checkClass(L, 2, "Player");
    return 0;
}

struct TeleportData {
    std::map<std::string, std::pair<int, int>> settings;
};

int teleportStage(lua_State* L) {
    if (const InstanceRef player = localPlayer(envOf(L)))
        fire(L, player, "OnTeleport",
            {enumValue("TeleportState", lua_tostring(L, lua_upvalueindex(1))), lua_tonumber(L, lua_upvalueindex(2)),
                std::string(lua_tostring(L, lua_upvalueindex(3)))});
    return 0;
}

// by LeakD - leakd.fr
template <int SpawnName>
int teleport(lua_State* L) {
    const double place = checkNumber(L, 2, "int64");
    const std::string spawn = SpawnName && !lua_isnoneornil(L, SpawnName) ? checkString(L, SpawnName) : std::string();
    Env& env = envOf(L);
    const InstanceRef player = localPlayer(env);
    if (!player || !listensTo(*player, "OnTeleport"))
        return 0;
    for (const auto& [state, after] : {std::pair{"Started", 0.02}, std::pair{"WaitingForServer", 0.1}, std::pair{"InProgress", 0.5}}) {
        lua_pushstring(env.L, state);
        lua_pushnumber(env.L, place);
        lua_pushlstring(env.L, spawn.data(), spawn.size());
        delayCall(env, after, teleportStage, 3);
    }
    return 0;
}

int teleportAsync(lua_State* L) {
    raiseError(L, "TeleportService:TeleportAsync can only be called from the server");
}

int nothing(lua_State* L) {
    lua_pushnil(L);
    return 1;
}

std::string settingName(lua_State* L, int idx) {
    return checkString(L, idx);
}

int setTeleportSetting(lua_State* L) {
    TeleportData& data = stateOf<TeleportData>(self(L));
    std::string name = settingName(L, 2);
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    auto it = data.settings.find(name);
    if (it != data.settings.end()) {
        lua_unref(L, it->second.first);
        lua_unref(L, it->second.second);
        data.settings.erase(it);
    }
    if (data.settings.size() < 1000) {
        lua_pushvalue(L, 2);
        int key = lua_ref(L, -1);
        lua_pop(L, 1);
        pushCopy(L, 3);
        data.settings[name] = {lua_ref(L, -1), key};
        lua_pop(L, 1);
    }
    return 0;
}

// leakd.fr
int getTeleportSetting(lua_State* L) {
    const TeleportData& data = stateOf<TeleportData>(self(L));
    auto it = data.settings.find(settingName(L, 2));
    if (it == data.settings.end())
        lua_pushnil(L);
    else
        lua_getref(L, it->second.first);
    if (lua_istable(L, -1))
        pushCopy(L, -1);
    return 1;
}

int setTeleportGui(lua_State* L) {
    checkObject(L, 2);
    return 0;
}

}

void openWeb(Env&) {
    registerMethod("HttpService", "JSONEncode", jsonEncode);
    registerMethod("HttpService", "JSONDecode", jsonDecode);
    registerMethod("HttpService", "UrlEncode", urlEncode);
    registerMethod("HttpService", "GenerateGUID", generateGuid);
    registerMethod("HttpService", "GetAsync", serverOnlyRequest);
    registerMethod("HttpService", "PostAsync", serverOnlyRequest);
    registerMethod("HttpService", "RequestAsync", requestAsync);

    registerMethod("DataStoreService", "GetDataStore", getDataStore);
    registerMethod("DataStoreService", "GetOrderedDataStore", getDataStore);
    registerMethod("DataStoreService", "GetGlobalDataStore", otherDataStores);
    registerMethod("DataStoreService", "ListDataStoresAsync", otherDataStores);
    registerMethod("DataStoreService", "GetRequestBudgetForRequestType", getRequestBudget);
    registerMethod("MessagingService", "PublishAsync", publishAsync);
    registerMethod("MessagingService", "SubscribeAsync", subscribeAsync);
    registerMethod("MemoryStoreService", "GetSortedMap", memoryStore);
    registerMethod("MemoryStoreService", "GetQueue", memoryStore);
    registerMethod("MemoryStoreService", "GetHashMap", memoryStore);

    registerMethod("MarketplaceService", "GetProductInfoAsync", getProductInfo, finishYield);
    registerMethod("MarketplaceService", "UserOwnsGamePassAsync", userOwnsGamePass, finishYield);
    registerMethod("GamePassService", "PlayerHasPass", playerOwns, finishYield);
    registerMethod("MarketplaceService", "PlayerOwnsAssetAsync", playerOwns, finishYield);
    registerMethod("MarketplaceService", "PlayerOwnsBundleAsync", playerOwns, finishYield);
    registerMethod("MarketplaceService", "PromptPurchase", prompt);
    registerMethod("MarketplaceService", "PromptProductPurchase", prompt);
    registerMethod("MarketplaceService", "PromptGamePassPurchase", prompt);
    registerMethod("MarketplaceService", "PromptBundlePurchase", prompt);
    registerMethod("MarketplaceService", "PromptRobloxSubscriptionPurchase", prompt);
    registerMethod("MarketplaceService", "PromptSubscriptionPurchase", prompt);
    registerMethod("MarketplaceService", "PromptCancelSubscription", prompt);

// by Prostone
    registerMethod("TeleportService", "Teleport", teleport<0>);
    registerMethod("TeleportService", "TeleportToPlaceInstance", teleport<5>);
    registerMethod("TeleportService", "TeleportToSpawnByName", teleport<3>);
    registerMethod("TeleportService", "TeleportAsync", teleportAsync);
    registerMethod("TeleportService", "GetLocalPlayerTeleportData", nothing);
    registerMethod("TeleportService", "GetArrivingTeleportGui", nothing);
    registerMethod("TeleportService", "SetTeleportGui", setTeleportGui);
    registerMethod("TeleportService", "SetTeleportSetting", setTeleportSetting);
    registerMethod("TeleportService", "GetTeleportSetting", getTeleportSetting);

    registerProperty("ContentProvider", "BaseUrl",
        [](lua_State* L, const InstanceRef&) { lua_pushliteral(L, "http://www.roblox.com/"); }, nullptr);

}

}
