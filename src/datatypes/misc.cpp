// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/instance.h"

#include <algorithm>
#include <cmath>

namespace rbx::dt {
namespace {

Universe universeSource = nullptr;

struct DockInfo {
    int dockState = 0;
    bool enabled = false, overrideRestore = false;
    int floatingX = 0, floatingY = 0, minWidth = 0, minHeight = 0;
};
struct CatalogParams {
    std::string keyword, creator;
    double creatorId = 0;
    int minPrice = 0, maxPrice = 2147483647;
    int sortType = 0, category = 0, salesType = 0, limit = 30, sortAggregation = 0, creatorType = 0;
    bool includeOffSale = false;
    std::vector<int> bundleTypes, assetTypes;
};
struct Capabilities {
    std::vector<int> values;
};

int retString(lua_State* L, const std::string& s) {
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int enumValue(const char* type, const char* item) {
    const api::Enum* e = api::findEnum(type);
    const api::EnumItem* i = e ? e->byName(item) : nullptr;
    return i ? i->value : 0;
}
std::string enumName(const char* type, int value) {
    const api::Enum* e = api::findEnum(type);
    const api::EnumItem* i = e ? e->byValue(value) : nullptr;
    return i ? i->name : "";
}
std::string checkText(lua_State* L, int idx) {
    size_t length = 0;
    const char* text = luaL_checklstring(L, idx, &length);
    return std::string(text, length);
}
template <class T>
int retUD(lua_State* L, int tag, T value) {
    pushUD(L, tag, std::move(value));
    return 1;
}
int retEnum(lua_State* L, const char* type, int value) {
    pushEnumByValue(L, type, value);
    return 1;
}

// leakd.fr
ContentData& content(lua_State* L) { return checkUD<ContentData>(L, 1, kTagContent, "Content"); }
int contentSourceType(lua_State* L) { return retEnum(L, "ContentSourceType", content(L).value.sourceType); }
int contentUri(lua_State* L) {
    const ContentData& c = content(L);
    if (c.value.sourceType == 1)
        return retString(L, c.value.uri);
    lua_pushnil(L);
    return 1;
}
int contentObject(lua_State* L) {
    const Content& c = content(L).value;
    pushInstance(L, c.sourceType == 2 ? c.object : nullptr);
    return 1;
}
void checkOneArgument(lua_State* L) {
    if (lua_gettop(L) != 1)
        rawError(L, "Invalid number of arguments.");
}
int contentFromUri(lua_State* L) {
    checkOneArgument(L);
    std::string uri = checkText(L, 1);
    Content c;
    size_t bytes = uri.size();
    c.sourceType = uri.empty() ? 0 : 1;
    c.uri = std::move(uri);
    retUD(L, kTagContent, ContentData{std::move(c)});
    charge(L, -1, 1, bytes);
    return 1;
}
int contentFromAssetId(lua_State* L) {
    checkOneArgument(L);
    const double id = luaL_checknumber(L, 1);
    if (!std::isfinite(id))
        rawError(L, "Invalid id. Expected a finite value.");
    return retUD(L, kTagContent, ContentData{Content{1, "rbxassetid://" + formatNumber(std::round(id) + 0.0)}});
}
int contentFromObject(lua_State* L) {
    checkOneArgument(L);
    if (lua_isnil(L, 1))
        rawError(L, "Expected Object, got nil.");
    InstanceRef object = toInstance(L, 1);
    if (!object || typeOfName(L, 1) == "Instance")
        luaL_typeerrorL(L, 1, "Object");
    return retUD(L, kTagContent, ContentData{Content{2, {}, std::move(object)}});
}
int contentEq(lua_State* L) {
    const ContentData* a = testUD<ContentData>(L, 1, kTagContent);
    const ContentData* b = testUD<ContentData>(L, 2, kTagContent);
    lua_pushboolean(L, a && b && a->value.sourceType == b->value.sourceType && a->value.uri == b->value.uri && a->value.object == b->value.object);
    return 1;
}
int contentString(lua_State* L) { return retString(L, toString(Variant(content(L).value))); }

// by Prostone
DockInfo& dock(lua_State* L) {
    return checkUD<DockInfo>(L, 1, kTagDockWidgetPluginGuiInfo, "DockWidgetPluginGuiInfo");
}
int dockNew(lua_State* L) {
    DockInfo d;
    d.dockState = enumValue("InitialDockState", "Right");
    const int top = lua_gettop(L);
    auto refuse = [L](const char* text) { rawError(L, std::string("DockWidgetPluginGuiInfo.new ") + text); };
    if (top >= 1) {
        const api::EnumItem* state = itemOrValue(L, 1, "InitialDockState");
        if (!state)
            refuse("first argument expects InitialDockState input");
        d.dockState = state->value;
    }
    const std::pair<bool*, const char*> flags[] = {{&d.enabled, "second arg should be a boolean for InitialEnabled."},
        {&d.overrideRestore, "third arg should be a boolean for InitialEnabledShouldOverrideRestore."}};
    const std::pair<int*, const char*> sizes[] = {{&d.floatingX, "fourth argument expects an int for FloatingXSize."},
        {&d.floatingY, "fifth argument expects an int for FloatingYSize."},
        {&d.minWidth, "sixth argument expects an int for MinWidth."},
        {&d.minHeight, "seventh argument expects an int for MinHeight."}};
    for (int i = 2; i <= std::min(top, 3); ++i) {
        if (!lua_isboolean(L, i))
            refuse(flags[i - 2].second);
        *flags[i - 2].first = lua_toboolean(L, i) != 0;
    }
    for (int i = 4; i <= std::min(top, 7); ++i) {
        if (lua_type(L, i) != LUA_TNUMBER)
            refuse(sizes[i - 4].second);
        *sizes[i - 4].first = toInt32(lua_tonumber(L, i));
    }
    return retUD(L, kTagDockWidgetPluginGuiInfo, d);
}
int dockString(lua_State* L) {
    const DockInfo& d = dock(L);
    return retString(L, "InitialDockState:" + enumName("InitialDockState", d.dockState) + " InitialEnabled:" +
                            (d.enabled ? "1" : "0") + " InitialEnabledShouldOverrideRestore:" +
                            (d.overrideRestore ? "1" : "0") + " FloatingXSize:" + std::to_string(d.floatingX) +
                            " FloatingYSize:" + std::to_string(d.floatingY) + " MinWidth:" + std::to_string(d.minWidth) +
                            " MinHeight:" + std::to_string(d.minHeight));
}

int dockEq(lua_State* L) {
    const DockInfo* a = testUD<DockInfo>(L, 1, kTagDockWidgetPluginGuiInfo);
    const DockInfo* b = testUD<DockInfo>(L, 2, kTagDockWidgetPluginGuiInfo);
    lua_pushboolean(L, a && b && a->dockState == b->dockState && a->enabled == b->enabled &&
                           a->overrideRestore == b->overrideRestore && a->floatingX == b->floatingX &&
                           a->floatingY == b->floatingY && a->minWidth == b->minWidth && a->minHeight == b->minHeight);
    return 1;
}

// made by Prostone - leakd.fr
CatalogParams& catalog(lua_State* L) {
    return checkUD<CatalogParams>(L, 1, kTagCatalogSearchParams, "CatalogSearchParams");
}
int catKeyword(lua_State* L) { return retString(L, catalog(L).keyword); }
int catCreator(lua_State* L) { return retString(L, catalog(L).creator); }
int catCreatorId(lua_State* L) { return lua_pushnumber(L, catalog(L).creatorId), 1; }
int catMin(lua_State* L) { return lua_pushinteger(L, catalog(L).minPrice), 1; }
int catMax(lua_State* L) { return lua_pushinteger(L, catalog(L).maxPrice), 1; }
int catSort(lua_State* L) { return retEnum(L, "CatalogSortType", catalog(L).sortType); }
int catCategory(lua_State* L) { return retEnum(L, "CatalogCategoryFilter", catalog(L).category); }
int catSales(lua_State* L) { return retEnum(L, "SalesTypeFilter", catalog(L).salesType); }
int catAggregation(lua_State* L) { return retEnum(L, "CatalogSortAggregation", catalog(L).sortAggregation); }
int catLimit(lua_State* L) { return lua_pushinteger(L, catalog(L).limit), 1; }
int catOffSale(lua_State* L) { return lua_pushboolean(L, catalog(L).includeOffSale), 1; }
int pushEnumList(lua_State* L, const char* type, const std::vector<int>& values) {
    lua_createtable(L, int(values.size()), 0);
    for (size_t i = 0; i < values.size(); ++i) {
        pushEnumByValue(L, type, values[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    lua_setreadonly(L, -1, true);
    return 1;
}
int catCreatorType(lua_State* L) { return retEnum(L, "CreatorTypeFilter", catalog(L).creatorType); }
int catBundles(lua_State* L) { return pushEnumList(L, "BundleType", catalog(L).bundleTypes); }
int catAssets(lua_State* L) { return pushEnumList(L, "AvatarAssetType", catalog(L).assetTypes); }

void addOnce(std::vector<int>& values, int value) {
    if (std::find(values.begin(), values.end(), value) == values.end())
        values.push_back(value);
}
std::vector<int> readEnumList(lua_State* L, int idx, const char* type) {
    luaL_checktype(L, idx, LUA_TTABLE);
    std::vector<int> out;
    int n = std::min(lua_objlen(L, idx), 1000);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        if (!testEnumItem(L, -1))
            rawError(L, std::string("Invalid value for property, should be an array of enum '") + type + "'");
        addOnce(out, strictEnum(L, -1, type)->value);
        lua_pop(L, 1);
    }
    return out;
}
int catNewIndex(lua_State* L) {
    CatalogParams& p = catalog(L);
    std::string_view key = textKey(L, 2);
    if (key == "SearchKeyword")
        p.keyword = checkText(L, 3);
    else if (key == "CreatorName")
        p.creator = checkText(L, 3);
    else if (key == "CreatorId")
        p.creatorId = double(toInt64(luaL_checknumber(L, 3)));
    else if (key == "MinPrice")
        p.minPrice = toInt32(luaL_checknumber(L, 3));
    else if (key == "MaxPrice")
        p.maxPrice = toInt32(luaL_checknumber(L, 3));
    else if (key == "SortType")
        p.sortType = strictEnum(L, 3, "CatalogSortType")->value;
    else if (key == "CategoryFilter")
        p.category = strictEnum(L, 3, "CatalogCategoryFilter")->value;
    else if (key == "SalesTypeFilter")
        p.salesType = strictEnum(L, 3, "SalesTypeFilter")->value;
    else if (key == "SortAggregation")
        p.sortAggregation = strictEnum(L, 3, "CatalogSortAggregation")->value;
    else if (key == "CreatorType")
        p.creatorType = strictEnum(L, 3, "CreatorTypeFilter")->value;
    else if (key == "Limit")
        p.limit = toInt32(luaL_checknumber(L, 3));
    else if (key == "IncludeOffSale")
        p.includeOffSale = lua_toboolean(L, 3) != 0;
    else if (key == "BundleTypes")
        p.bundleTypes = readEnumList(L, 3, "BundleType");
    else if (key == "AssetTypes")
        p.assetTypes = readEnumList(L, 3, "AvatarAssetType");
    else
        rawError(L, std::string(key) + " is not a valid member of CatalogSearchParams");
    charge(L, 1, 1, p.keyword.size() + p.creator.size() + (p.bundleTypes.size() + p.assetTypes.size()) * sizeof(int));
    return 0;
}
int catNew(lua_State* L) {
    CatalogParams p;
    p.category = enumValue("CatalogCategoryFilter", "None");
    p.sortType = enumValue("CatalogSortType", "Relevance");
    p.sortAggregation = enumValue("CatalogSortAggregation", "AllTime");
    p.salesType = enumValue("SalesTypeFilter", "All");
    p.creatorType = enumValue("CreatorTypeFilter", "All");
    return retUD(L, kTagCatalogSearchParams, std::move(p));
}
int catString(lua_State* L) {
    const CatalogParams& p = catalog(L);
    auto list = [](const std::vector<int>& values) {
        std::string out;
        for (int v : values)
            out += (out.empty() ? "" : ",") + std::to_string(v);
        return out;
    };
    return retString(L, "CatalogSearchParams{SearchKeyword=" + p.keyword + ", CategoryFilter=" +
                            enumName("CatalogCategoryFilter", p.category) + ", SortType=" +
                            enumName("CatalogSortType", p.sortType) + ", SortAggregation=" +
                            enumName("CatalogSortAggregation", p.sortAggregation) + ", SalesTypeFilter=" +
                            enumName("SalesTypeFilter", p.salesType) + ", CreatorName=" + p.creator + ", Limit=" +
                            std::to_string(p.limit) + (p.creatorId != 0 ? ", CreatorId=" + formatNumber(p.creatorId) : "") +
                            ", CreatorType=" + enumName("CreatorTypeFilter", p.creatorType) + ", BundleTypes=" +
                            list(p.bundleTypes) + ", AssetTypes=" + list(p.assetTypes) + ", IncludeOffSale=" +
                            (p.includeOffSale ? "true" : "false") + "}");
}
int catEq(lua_State* L) {
    const CatalogParams* a = testUD<CatalogParams>(L, 1, kTagCatalogSearchParams);
    const CatalogParams* b = testUD<CatalogParams>(L, 2, kTagCatalogSearchParams);
    lua_pushboolean(L, a && b && a->keyword == b->keyword && a->creator == b->creator && a->minPrice == b->minPrice &&
                           a->maxPrice == b->maxPrice && a->sortType == b->sortType && a->category == b->category &&
                           a->salesType == b->salesType && a->limit == b->limit && a->sortAggregation == b->sortAggregation &&
                           a->creatorType == b->creatorType && a->creatorId == b->creatorId && a->includeOffSale == b->includeOffSale &&
                           a->bundleTypes == b->bundleTypes && a->assetTypes == b->assetTypes);
    return 1;
}

// LeakD Env Logger
Capabilities& capabilities(lua_State* L) {
    return checkUD<Capabilities>(L, 1, kTagSecurityCapabilities, "SecurityCapabilities");
}
std::vector<int> capabilityItems(lua_State* L, int first) {
    std::vector<int> out;
    for (int i = first, top = lua_gettop(L); i <= top; ++i)
        addOnce(out, strictEnum(L, i, "SecurityCapability")->value);
    return out;
}
std::vector<int> capabilityArgs(lua_State* L) {
    const Capabilities* set = testUD<Capabilities>(L, 2, kTagSecurityCapabilities);
    return set ? set->values : capabilityItems(L, 2);
}
bool holds(const Capabilities& c, int value) {
    return std::find(c.values.begin(), c.values.end(), value) != c.values.end();
}
int capNew(lua_State* L) { return retUD(L, kTagSecurityCapabilities, Capabilities{capabilityItems(L, 1)}); }
constexpr const char* kCapabilityOrder[] = {"RunClientScript", "RunServerScript", "AccessOutsideWrite", "Unassigned", "LoadUnownedAsset",
    "LoadString", "ScriptGlobals", "CreateInstances", "Basic", "Audio", "DataStore", "Network", "Physics", "UI", "CSG", "Chat", "Animation",
    "AvatarAppearance", "Input", "Environment", "RemoteEvent", "LegacySound", "Players", "CapabilityControl", "AssetRead", "AssetManagement",
    "DynamicGeneration", "PlatformAvatarEditing", "AssetCreateUpdate", "Capture", "SensitiveInput", "Monetization", "LoadOwnedAsset", "Social",
    "ServerCommunication", "Logging", "PromptExternalPurchase", "Groups", "Teleport", "Consequences", "Material", "AvatarBehavior"};

int capFromCurrent(lua_State* L) {
    Capabilities c;
    const api::Enum* type = api::findEnum("SecurityCapability");
    for (const char* name : kCapabilityOrder)
        if (const api::EnumItem* item = type ? type->byName(name) : nullptr)
            c.values.push_back(item->value);
    return retUD(L, kTagSecurityCapabilities, std::move(c));
}
int capAdd(lua_State* L) {
    Capabilities c = capabilities(L);
    for (int value : capabilityArgs(L))
        addOnce(c.values, value);
    return retUD(L, kTagSecurityCapabilities, std::move(c));
}
int capRemove(lua_State* L) {
    Capabilities c = capabilities(L);
    for (int value : capabilityArgs(L))
        std::erase(c.values, value);
    return retUD(L, kTagSecurityCapabilities, std::move(c));
}
int capContains(lua_State* L) {
    const Capabilities& c = capabilities(L);
    const std::vector<int> asked = capabilityArgs(L);
    lua_pushboolean(L, std::all_of(asked.begin(), asked.end(), [&](int value) { return holds(c, value); }));
    return 1;
}
int capString(lua_State* L) {
    std::vector<int> left = capabilities(L).values;
    const api::Enum* type = api::findEnum("SecurityCapability");
    std::string text;
    auto add = [&](const char* name) { text += (text.empty() ? "" : " | ") + std::string(name); };
    for (const char* name : kCapabilityOrder)
        if (const api::EnumItem* item = type->byName(name); item && std::erase(left, item->value))
            add(name);
    std::sort(left.begin(), left.end());
    for (int value : left)
        if (const api::EnumItem* item = type->byValue(value))
            add(item->name);
    return retString(L, text);
}

// by LeakD
int capEq(lua_State* L) {
    const Capabilities* a = testUD<Capabilities>(L, 1, kTagSecurityCapabilities);
    const Capabilities* b = testUD<Capabilities>(L, 2, kTagSecurityCapabilities);
    lua_pushboolean(L, a && b && std::is_permutation(a->values.begin(), a->values.end(), b->values.begin(), b->values.end()));
    return 1;
}

struct CellId {
    bool flag = false;
    int at[3] = {};
    bool operator==(const CellId&) const = default;
};
struct PluginDrag {
    std::string texts[5];
    Vector2 hotSpot;
    bool operator==(const PluginDrag& o) const {
        return std::equal(std::begin(texts), std::end(texts), o.texts) && hotSpot.x == o.hotSpot.x && hotSpot.y == o.hotSpot.y;
    }
};
struct WebViewParams {
    int unused = 0;
    bool operator==(const WebViewParams&) const = default;
};
struct User {
    int64_t domain = 0, id = 0;
    int type = 1;
    bool operator==(const User&) const = default;
};

template <class T, int Tag>
int sameValue(lua_State* L) {
    const T* a = testUD<T>(L, 1, Tag);
    const T* b = testUD<T>(L, 2, Tag);
    lua_pushboolean(L, a && b && *a == *b);
    return 1;
}

int cellNew(lua_State* L) {
    if (!lua_isnoneornil(L, 1))
        luaL_checktype(L, 1, LUA_TBOOLEAN);
    CellId cell{lua_toboolean(L, 1) != 0};
    for (int i = 0; i < 3; ++i)
        cell.at[i] = lua_isnoneornil(L, i + 2) ? 0 : toInt32(luaL_checknumber(L, i + 2));
    return retUD(L, kTagCellId, cell);
}
int cellString(lua_State* L) {
    const CellId& c = checkUD<CellId>(L, 1, kTagCellId, "CellId");
    return retString(L, std::string("{") + (c.flag ? "true" : "false") + "}, {" + std::to_string(c.at[0]) + ", " +
                            std::to_string(c.at[1]) + ", " + std::to_string(c.at[2]) + "}");
}

// Discord: prostone_hel - leakd.fr
int handleNew(lua_State* L) {
    const InstanceRef instance = toInstance(L, 1);
    if (!instance && !lua_isnoneornil(L, 1))
        rawError(L, "InstanceHandle.new expects an Instance argument");
    return retUD(L, kTagInstanceHandle, handleTo(instance));
}
int handleString(lua_State* L) {
    const InstanceRef instance = checkUD<InstanceHandle>(L, 1, kTagInstanceHandle, "InstanceHandle").instance.lock();
    return retString(L, instance ? instance->name : "nil");
}

int handleGet(lua_State* L) {
    pushInstance(L, checkUD<InstanceHandle>(L, 1, kTagInstanceHandle, "InstanceHandle").instance.lock());
    return 1;
}

int handleWait(lua_State* L) {
    const InstanceRef instance = checkUD<InstanceHandle>(L, 1, kTagInstanceHandle, "InstanceHandle").instance.lock();
    if (!lua_isnoneornil(L, 2)) {
        if (lua_type(L, 2) != LUA_TNUMBER)
            luaL_error(L, "invalid argument #2 (number expected, got %s)", luaL_typename(L, 2));
        if (!(lua_tonumber(L, 2) > 0))
            rawError(L, "illegal argument #2 (timeOut must be greater than 0)");
    }
    pushInstance(L, instance);
    return 1;
}

int dragNew(lua_State* L) {
    static constexpr const char* kExpected[] = {"first arg should be a string for Sender.",
        "second arg should be a string for MimeType.", "third arg should be a string for Data.",
        "fourth arg should be a ContentId for MouseIcon.", "fifth arg should be a ContentId for DragIcon."};
    PluginDrag drag;
    size_t bytes = 0;
    const int top = lua_gettop(L);
    for (int i = 0; i < std::min(top, 5); ++i) {
        if (lua_type(L, i + 1) != LUA_TSTRING)
            rawError(L, std::string("PluginDrag.new ") + kExpected[i]);
        drag.texts[i] = checkText(L, i + 1);
        bytes += drag.texts[i].size();
    }
    if (top >= 6) {
        const Vector2* spot = testUD<Vector2>(L, 6, kTagVector2);
        if (!spot)
            rawError(L, "PluginDrag.new sixth arg should be a Vector2 for HotSpot.");
        drag.hotSpot = *spot;
    }
    retUD(L, kTagPluginDrag, std::move(drag));
    charge(L, -1, 1, bytes);
    return 1;
}
int dragString(lua_State* L) {
    const PluginDrag& d = checkUD<PluginDrag>(L, 1, kTagPluginDrag, "PluginDrag");
    return retString(L, "Sender:" + d.texts[0] + " MimeType:" + d.texts[1] + " Data:" + d.texts[2] + " MouseIcon:" +
                            d.texts[3] + " DragIcon:" + d.texts[4] + " HotSpot:" + toString(Variant(d.hotSpot)));
}

// by LeakD - leakd.fr
int webViewNew(lua_State* L) { return retUD(L, kTagWebViewParams, WebViewParams{}); }

constexpr std::string_view kUserPrefix = "U1.";
constexpr std::string_view kBase64Url = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr int kUserBytes = 17;

int userFromId(lua_State* L) {
    const int top = lua_gettop(L);
    if (top != 1 && top != 3)
        rawError(L, "Invalid number of arguments. Expected either (domainUserId) or (domainUserId, domainType, domainId).");
    User user;
    user.id = toInt64(luaL_checknumber(L, 1));
    if (top == 3) {
        const api::EnumItem* type = strictEnum(L, 2, "DomainType");
        if (type->value != user.type)
            rawError(L, "Enum.DomainType." + std::string(type->name) + " is not supported yet.");
        user.domain = toInt64(luaL_checknumber(L, 3));
    } else if (universeSource) {
        user.domain = universeSource(L);
    }
    return retUD(L, kTagUser, user);
}
int userString(lua_State* L) {
    const User& user = checkUD<User>(L, 1, kTagUser, "User");
    uint8_t bytes[kUserBytes + 1] = {uint8_t(user.type)};
    for (int i = 0; i < 8; ++i) {
        bytes[1 + i] = uint8_t(uint64_t(user.domain) >> (56 - 8 * i));
        bytes[9 + i] = uint8_t(uint64_t(user.id) >> (56 - 8 * i));
    }
    std::string text(kUserPrefix);
    for (int bit = 0; bit < kUserBytes * 8; bit += 6)
        text += kBase64Url[(bytes[bit / 8] << 8 | bytes[bit / 8 + 1]) >> (10 - bit % 8) & 63];
    return retString(L, text);
}
int userFromString(lua_State* L) {
    size_t length = 0;
    const char* chars = luaL_optlstring(L, 1, "", &length);
    std::string_view text(chars, length);
    if (!text.starts_with(kUserPrefix))
        rawError(L, "User string is missing required prefix");
    text.remove_prefix(kUserPrefix.size());
    uint8_t bytes[kUserBytes + 1] = {};
    bool valid = text.size() == (kUserBytes * 8 + 5) / 6;
    for (size_t i = 0; valid && i < text.size(); ++i) {
        const size_t digit = kBase64Url.find(text[i]);
        valid = digit != std::string_view::npos;
        const size_t bit = i * 6;
        const unsigned both = unsigned(digit & 63) << (10 - bit % 8);
        bytes[bit / 8] |= uint8_t(both >> 8);
        bytes[bit / 8 + 1] |= uint8_t(both);
    }
    const api::Enum* types = api::findEnum("DomainType");
    if (!valid || !types || !types->byValue(bytes[0]))
        rawError(L, "User string is invalid");
    uint64_t numbers[2] = {};
    for (int i = 0; i < 16; ++i)
        numbers[i / 8] = numbers[i / 8] << 8 | bytes[1 + i];
    return retUD(L, kTagUser, User{int64_t(numbers[0]), int64_t(numbers[1]), bytes[0]});
}
const User& user(lua_State* L) { return checkUD<User>(L, 1, kTagUser, "User"); }
int userId(lua_State* L) { return lua_pushnumber(L, double(user(L).id)), 1; }
int userDomain(lua_State* L) { return lua_pushnumber(L, double(user(L).domain)), 1; }
int userDomainType(lua_State* L) { return retEnum(L, "DomainType", user(L).type); }

// leakd.fr
const Member kContentProps[] = {{"SourceType", contentSourceType}, {"Uri", contentUri}, {"Object", contentObject}};
const Member kCatalogProps[] = {{"SearchKeyword", catKeyword}, {"CreatorName", catCreator}, {"MinPrice", catMin},
    {"MaxPrice", catMax}, {"SortType", catSort}, {"CategoryFilter", catCategory}, {"SalesTypeFilter", catSales},
    {"SortAggregation", catAggregation}, {"Limit", catLimit}, {"IncludeOffSale", catOffSale},
    {"BundleTypes", catBundles}, {"AssetTypes", catAssets}, {"CreatorType", catCreatorType}, {"CreatorId", catCreatorId}};
const Member kCapabilityMethods[] = {{"Add", capAdd}, {"Remove", capRemove}, {"Contains", capContains}};
const Member kUserProps[] = {{"Id", userId}, {"DomainId", userDomain}, {"DomainType", userDomainType}};
const Member kUserMethods[] = {{"ToString", userString}};
const Member kHandleMethods[] = {{"Get", handleGet}, {"Wait", handleWait}};

}

std::vector<Setting> catalogSettings(lua_State* L, int idx) {
    using Kind = Setting::Kind;
    const CatalogParams* p = testUD<CatalogParams>(L, idx, kTagCatalogSearchParams);
    std::vector<Setting> out;
    if (!p)
        return out;
    auto text = [&](const char* name, const std::string& value) {
        if (!value.empty())
            out.push_back({name, Kind::Text, 0, value});
    };
    auto number = [&](const char* name, double value, double usual) {
        if (value != usual)
            out.push_back({name, Kind::Number, value});
    };
    auto item = [](const char* type, int value) { return "Enum." + std::string(type) + "." + enumName(type, value); };
    auto choice = [&](const char* name, const char* type, int value, const char* usual) {
        if (value != enumValue(type, usual))
            out.push_back({name, Kind::Item, 0, item(type, value)});
    };
    auto items = [&](const char* name, const char* type, const std::vector<int>& values) {
        if (values.empty())
            return;
        out.push_back({name, Kind::Items});
        for (int value : values)
            out.back().items.push_back(item(type, value));
    };
    text("SearchKeyword", p->keyword);
    choice("CategoryFilter", "CatalogCategoryFilter", p->category, "None");
    items("AssetTypes", "AvatarAssetType", p->assetTypes);
    items("BundleTypes", "BundleType", p->bundleTypes);
    choice("SortType", "CatalogSortType", p->sortType, "Relevance");
    choice("SortAggregation", "CatalogSortAggregation", p->sortAggregation, "AllTime");
    choice("SalesTypeFilter", "SalesTypeFilter", p->salesType, "All");
    number("MinPrice", p->minPrice, 0);
    number("MaxPrice", p->maxPrice, 2147483647);
    text("CreatorName", p->creator);
    number("CreatorId", p->creatorId, 0);
    choice("CreatorType", "CreatorTypeFilter", p->creatorType, "All");
    number("Limit", p->limit, 30);
    if (p->includeOffSale)
        out.push_back({"IncludeOffSale", Kind::Flag, 1});
    return out;
}

// by Prostone
std::string capabilitiesRepr(lua_State* L, int idx) {
    const Capabilities* c = testUD<Capabilities>(L, idx, kTagSecurityCapabilities);
    if (!c)
        return {};
    const api::Enum* type = api::findEnum("SecurityCapability");
    std::string text = "SecurityCapabilities.new(";
    for (int value : c->values)
        if (const api::EnumItem* item = type ? type->byValue(value) : nullptr)
            text += (text.back() == '(' ? "Enum.SecurityCapability." : ", Enum.SecurityCapability.") + std::string(item->name);
    return text + ")";
}

void openMisc(lua_State* L, int env) {
    static const TypeDef contentDef{.tag = kTagContent, .name = "Content", .props = kContentProps, .eq = contentEq,
        .tostring = contentString, .dtor = destroyUD<ContentData>, .methodsUnknown = true};
    static const TypeDef dockDef{.tag = kTagDockWidgetPluginGuiInfo, .name = "DockWidgetPluginGuiInfo",
        .eq = dockEq, .tostring = dockString, .quoted = true};
    static const TypeDef catalogDef{.tag = kTagCatalogSearchParams, .name = "CatalogSearchParams", .props = kCatalogProps,
        .eq = catEq, .tostring = catString, .newindex = catNewIndex, .dtor = destroyUD<CatalogParams>,
        .quoted = true};
    static const TypeDef capabilityDef{.tag = kTagSecurityCapabilities, .name = "SecurityCapabilities",
        .methods = kCapabilityMethods, .eq = capEq, .tostring = capString, .dtor = destroyUD<Capabilities>};
    static const TypeDef cellDef{.tag = kTagCellId, .name = "CellId", .eq = sameValue<CellId, kTagCellId>,
        .tostring = cellString, .quoted = true};
    static const TypeDef handleDef{.tag = kTagInstanceHandle, .name = "InstanceHandle",
        .methods = kHandleMethods, .eq = sameValue<InstanceHandle, kTagInstanceHandle>, .tostring = handleString,
        .dtor = destroyUD<InstanceHandle>};
    static const TypeDef dragDef{.tag = kTagPluginDrag, .name = "PluginDrag", .eq = sameValue<PluginDrag, kTagPluginDrag>,
        .tostring = dragString, .dtor = destroyUD<PluginDrag>, .quoted = true};
    static const TypeDef webViewDef{.tag = kTagWebViewParams, .name = "WebViewParams",
        .eq = sameValue<WebViewParams, kTagWebViewParams>, .quoted = true};
    static const TypeDef userDef{.tag = kTagUser, .name = "User", .props = kUserProps, .methods = kUserMethods,
        .eq = sameValue<User, kTagUser>, .tostring = userString};
    for (const TypeDef* def : {&contentDef, &dockDef, &catalogDef, &capabilityDef, &cellDef, &handleDef, &dragDef, &webViewDef, &userDef})
        registerType(L, *def);

    static const Member contentLib[] = {{"fromUri", contentFromUri}, {"fromAssetId", contentFromAssetId},
        {"fromObject", contentFromObject}};
    beginLib(L, contentLib);
    retUD(L, kTagContent, ContentData{});
    lua_setfield(L, -2, "none");
    endLib(L, env, "Content");

    const std::pair<const char*, lua_CFunction> libs[] = {{"DockWidgetPluginGuiInfo", dockNew},
        {"CatalogSearchParams", catNew}, {"CellId", cellNew}, {"InstanceHandle", handleNew}, {"PluginDrag", dragNew},
        {"WebViewParams", webViewNew}};
    for (const auto& [name, fn] : libs) {
        const Member functions[] = {{"new", fn}};
        beginLib(L, functions);
        endLib(L, env, name);
    }
    static const Member capabilityLib[] = {{"new", capNew}, {"fromCurrent", capFromCurrent}};
    beginLib(L, capabilityLib);
    endLib(L, env, "SecurityCapabilities");

// made by Prostone - leakd.fr
    static const Member userLib[] = {{"fromId", userFromId}, {"fromString", userFromString}};
    beginLib(L, userLib);
    endLib(L, env, "User");
    lua_createtable(L, 0, 0);
    endLib(L, env, "AdReward");
}

void setUniverse(Universe id) { universeSource = id; }

std::optional<double> userIdOf(lua_State* L, int idx) {
    const User* user = testUD<User>(L, idx, kTagUser);
    return user ? std::optional<double>(double(user->id)) : std::nullopt;
}

namespace {

template <class T>
bool copyOf(lua_State* L, int idx, int tag) {
    const T* value = testUD<T>(L, idx, tag);
    if (value)
        pushUD(L, tag, T(*value));
    return value;
}

}

bool copyMisc(lua_State* L, int idx) {
    return copyOf<DockInfo>(L, idx, kTagDockWidgetPluginGuiInfo) || copyOf<CatalogParams>(L, idx, kTagCatalogSearchParams) ||
        copyOf<Capabilities>(L, idx, kTagSecurityCapabilities) || copyOf<CellId>(L, idx, kTagCellId) ||
        copyOf<InstanceHandle>(L, idx, kTagInstanceHandle) || copyOf<PluginDrag>(L, idx, kTagPluginDrag) ||
        copyOf<WebViewParams>(L, idx, kTagWebViewParams) || copyOf<User>(L, idx, kTagUser);
}

}
