// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/services/account.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

namespace rbx::services {
namespace {

constexpr double kRequestTime = 0.12;

int nothing(lua_State*) { return 0; }
int refuse(lua_State* L) { serverOnly(L); }

int noPages(lua_State* L, const char* className) {
    lua_createtable(L, 1, 0);
    lua_newtable(L);
    lua_rawseti(L, -2, 1);
    pushPages(L, className);
    return yieldWith(L, kRequestTime, 1);
}

int emptyList(lua_State* L) {
    lua_newtable(L);
    return yieldWith(L, kRequestTime, 1);
}

double capped(double id) { return std::clamp(id, -1e18, 1e18); }

int accessoryType(lua_State* L) {
    std::string_view name = checkEnum(L, 2, "AvatarAssetType")->name;
    static const std::pair<std::string_view, const char*> kTypes[] = {{"Hat", "Hat"}, {"HairAccessory", "Hair"},
        {"FaceAccessory", "Face"}, {"NeckAccessory", "Neck"}, {"ShoulderAccessory", "Shoulder"}, {"FrontAccessory", "Front"},
        {"BackAccessory", "Back"}, {"WaistAccessory", "Waist"}, {"TShirtAccessory", "TShirt"}, {"ShirtAccessory", "Shirt"},
        {"PantsAccessory", "Pants"}, {"JacketAccessory", "Jacket"}, {"SweaterAccessory", "Sweater"},
        {"ShortsAccessory", "Shorts"}, {"LeftShoeAccessory", "LeftShoe"}, {"RightShoeAccessory", "RightShoe"},
        {"DressSkirtAccessory", "DressSkirt"}, {"EyebrowAccessory", "Eyebrow"}, {"EyelashAccessory", "Eyelash"}};
    const char* type = "Unknown";
    for (const auto& [asset, accessory] : kTypes)
        if (asset == name)
            type = accessory;
    dt::push(L, enumValue("AccessoryType", type));
    return 1;
}

// leakd.fr
const api::EnumItem* enumItem(const char* type, std::string_view name) {
    const api::Enum* e = api::findEnum(type);
    return e ? e->byName(name) : nullptr;
}

struct CatalogItem {
    double id = 0, creator = 0, price = 0, product = 0, favorites = 0;
    const api::EnumItem* kind = nullptr;
    std::string name, creatorName, creatorType = "User";
};
using Found = std::map<std::pair<bool, double>, CatalogItem>;

CatalogItem itemOf(lua_State* L, double id, bool bundle) {
    const Found& found = stateOf<Found>(self(L));
    if (const auto known = found.find({bundle, id}); known != found.end())
        return known->second;
    Env& env = envOf(L);
    std::mt19937_64 random = simulated(env, "item:" + std::to_string((long long)capped(id)));
    static const char* kNames[] = {"Classic Cap", "Shades", "Backpack", "Headphones", "Scarf", "Crown", "Hoodie", "Cape"};
    CatalogItem item;
    item.id = id;
    item.creator = double(100'000'000 + random() % 4'000'000'000ull);
    item.name = kNames[random() % std::size(kNames)];
    item.creatorName = userName(env, item.creator);
    item.price = double(5 * (1 + random() % 40));
    item.product = double(100'000'000 + random() % 900'000'000);
    item.favorites = double(random() % 10'000);
    item.kind = bundle ? enumItem("BundleType", "BodyParts") : enumItem("AvatarAssetType", "Hat");
    return item;
}

void pushBundled(lua_State* L, const CatalogItem& bundle) {
    const std::string_view kind = bundle.kind ? bundle.kind->name : "";
    std::vector<const char*> types = {"Torso", "LeftArm", "RightArm", "LeftLeg", "RightLeg", "DynamicHead"};
    if (kind == "Animations")
        types = {"ClimbAnimation", "FallAnimation", "IdleAnimation", "JumpAnimation", "RunAnimation", "SwimAnimation", "WalkAnimation"};
    else if (kind == "Shoes")
        types = {"LeftShoeAccessory", "RightShoeAccessory"};
    else if (kind == "DynamicHead")
        types = {"DynamicHead", "MoodAnimation"};
    std::mt19937_64 random = simulated(envOf(L), "bundle:" + std::to_string((long long)capped(bundle.id)));
    lua_createtable(L, int(types.size()), 0);
    for (size_t i = 0; i < types.size(); ++i) {
        lua_createtable(L, 0, 6);
        setField(L, "Id", double(100'000'000 + random() % 900'000'000));
        setField(L, "Name", bundle.name + " " + types[i]);
        setField(L, "Type", std::string("Asset"));
        setField(L, "AssetType", std::string(types[i]));
        if (types[i] == std::string_view("DynamicHead"))
            setFlag(L, "SupportsHeadShapes", false);
        setFlag(L, "Owned", false);
        lua_rawseti(L, -2, int(i + 1));
    }
}

// by Prostone
void pushItem(lua_State* L, const CatalogItem& item, bool bundle) {
    const std::string kind(item.kind ? item.kind->name : "");
    lua_createtable(L, 0, 20);
    setField(L, "Id", item.id);
    setField(L, "ItemType", std::string(bundle ? "Bundle" : "Asset"));
    setField(L, bundle ? "BundleType" : "AssetType", kind);
    setField(L, "Name", item.name);
    setField(L, "Description", std::string());
    for (const char* list : {"ItemStatus", "ItemRestrictions"}) {
        lua_newtable(L);
        lua_setfield(L, -2, list);
    }
    if (bundle) {
        pushBundled(L, item);
        lua_setfield(L, -2, "BundledItems");
        if (kind == "BodyParts" || kind == "DynamicHead")
            setFlag(L, "IsRecolorable", false);
    } else if (kind == "DynamicHead")
        setFlag(L, "SupportsHeadShapes", false);
    setField(L, "CreatorName", item.creatorName);
    setField(L, "CreatorTargetId", item.creator);
    setField(L, "CreatorType", item.creatorType);
    setFlag(L, "CreatorHasVerifiedBadge", false);
    setField(L, "Price", item.price);
    if (item.price == 0)
        setField(L, "PriceStatus", std::string("Free"));
    lua_createtable(L, 0, 2);
    setField(L, "PremiumDiscountPercentage", 0.0);
    setField(L, "PremiumPriceInRobux", item.price);
    lua_setfield(L, -2, "PremiumPricing");
    setField(L, "SaleLocationType", std::string("ShopAndAllExperiences"));
    setFlag(L, "HasResellers", false);
    setField(L, "ProductId", item.product);
    setField(L, "PurchaseCount", 0.0);
    setField(L, "FavoriteCount", item.favorites);
}

int itemDetails(lua_State* L) {
    double id = checkNumber(L, 2, "int64");
    const bool bundle = checkEnum(L, 3, "AvatarItemType")->name == std::string_view("Bundle");
    pushItem(L, itemOf(L, id, bundle), bundle);
    lua_rawgetfield(L, -1, "CreatorTargetId");
    lua_setfield(L, -2, "ExpectedSellerId");
    setFlag(L, "Owned", false);
    setFlag(L, "IsPurchasable", true);
    return yieldWith(L, kRequestTime, 1);
}

// made by Prostone - leakd.fr
int batchItemDetails(lua_State* L) {
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    const bool bundle = checkEnum(L, 3, "AvatarItemType")->name == std::string_view("Bundle");
    int n = lua_objlen(L, 2);
    if (n > 100)
        raiseError(L, "GetBatchItemDetailsAsync takes at most 100 item IDs");
    lua_createtable(L, n, 0);
    int out = lua_gettop(L), found = 0;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        bool isNumber = lua_type(L, -1) == LUA_TNUMBER;
        double id = isNumber ? lua_tonumber(L, -1) : 0;
        lua_pop(L, 1);
        if (!isNumber)
            continue;
        pushItem(L, itemOf(L, id, bundle), bundle);
        lua_rawseti(L, out, ++found);
    }
    return yieldWith(L, kRequestTime, 1);
}

const api::EnumItem* itemAt(lua_State* L, int idx) {
    const std::optional<Variant> value = dt::toVariant(L, idx);
    const EnumValue* item = value ? std::get_if<EnumValue>(&*value) : nullptr;
    return item ? item->item : nullptr;
}

int searchCatalog(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (luaL_typename(L, 2) != std::string_view("CatalogSearchParams"))
        castError(L, 2, "CatalogSearchParams");
    for (const char* ours : {"BundleTypes", "AssetTypes"})
        ownString(L, ours);
    const auto field = [L](const char* name) {
        ownString(L, name);
        lua_getfield(L, 2, name);
        const api::EnumItem* item = itemAt(L, -1);
        const std::string given = item ? item->name : lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
        lua_pop(L, 1);
        return given;
    };
    const std::string limit = field("Limit"), by = field("CreatorType"), sort = field("SortType");
    const double low = std::max(0.0, std::atof(field("MinPrice").c_str())), high = std::atof(field("MaxPrice").c_str());
    const double creator = std::atof(field("CreatorId").c_str());
    const std::string creatorName = field("CreatorName"), keyword = field("SearchKeyword").substr(0, 100);
    if (std::set<std::string>{"10", "28", "30", "60", "120"}.count(limit) == 0 || (creator != 0 && by == "All"))
        raiseError(L, "HTTP 400");

// LeakD Env Logger
    std::vector<std::pair<bool, const api::EnumItem*>> kinds;
    for (const bool bundle : {false, true}) {
        lua_getfield(L, 2, bundle ? "BundleTypes" : "AssetTypes");
        for (int i = 1, n = lua_istable(L, -1) ? lua_objlen(L, -1) : 0; i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            if (const api::EnumItem* kind = itemAt(L, -1))
                kinds.push_back({bundle, kind});
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    if (kinds.empty())
        kinds.push_back({false, enumItem("AvatarAssetType", "Hat")});

    Env& env = envOf(L);
    size_t length = 0;
    const char* asked = luaL_tolstring(L, 2, &length);
    ownString(L, {asked, length});
    std::mt19937_64 random = simulated(env, "search:" + std::string(asked, length));
    lua_pop(L, 1);
    std::vector<std::pair<bool, CatalogItem>> items;
    const int count = high < low || field("SalesTypeFilter") == "TimedOptions" ? 0 : std::atoi(limit.c_str());
    for (int i = 0; i < count; ++i) {
        const auto [bundle, kind] = kinds[random() % kinds.size()];
        CatalogItem item = itemOf(L, double(100'000'000 + random() % 900'000'000), bundle);
        item.kind = kind;
        if (item.price < low || item.price > high)
            item.price = low + double(random() % uint64_t(std::min(high - low, 1000.0) + 1));
        if (!keyword.empty())
            item.name = keyword + " " + item.name;
        if (by == "Group")
            item.creatorType = "Group";
        if (creator != 0 || !creatorName.empty()) {
            item.creator = creator != 0 ? creator : double(100'000'000 + simulated(env, "creator:" + creatorName)() % 4'000'000'000ull);
            item.creatorName = !creatorName.empty() ? creatorName : by == "Group" ? "Group" : userName(env, creator);
        }
        items.push_back({bundle, std::move(item)});
    }
    const auto ordered = [&items](auto key) {
        std::stable_sort(items.begin(), items.end(), [key](const auto& a, const auto& b) { return key(a.second) < key(b.second); });
    };
    if (sort == "PriceLowToHigh")
        ordered([](const CatalogItem& item) { return item.price; });
    else if (sort == "PriceHighToLow")
        ordered([](const CatalogItem& item) { return -item.price; });
    else if (sort == "MostFavorited")
        ordered([](const CatalogItem& item) { return -item.favorites; });

// by LeakD
    Found& found = stateOf<Found>(self(L));
    lua_createtable(L, 1, 0);
    lua_createtable(L, count, 0);
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& [bundle, item] = items[i];
        if (found.size() < 100'000)
            found[{bundle, item.id}] = item;
        pushItem(L, item, bundle);
        lua_rawseti(L, -2, int(i + 1));
    }
    lua_rawseti(L, -2, 1);
    pushPages(L, "CatalogPages");
    return yieldWith(L, kRequestTime, 1);
}

int avatarRules(lua_State* L) {
    lua_createtable(L, 0, 10);
    lua_createtable(L, 2, 0);
    int types = 0;
    for (const char* type : {"R6", "R15"}) {
        lua_pushstring(L, type);
        lua_rawseti(L, -2, ++types);
    }
    lua_setfield(L, -2, "PlayerAvatarTypes");
    lua_createtable(L, 0, 6);
    for (const auto& [name, low, high] : {std::tuple<const char*, double, double>{"Height", 0.9, 1.05},
             {"Width", 0.7, 1.0}, {"Head", 0.95, 1.0}, {"Proportion", 0.0, 1.0}, {"BodyType", 0.0, 1.0}, {"Depth", 0.85, 1.0}}) {
        lua_createtable(L, 0, 3);
        setField(L, "Min", low);
        setField(L, "Max", high);
        setField(L, "Increment", 0.01);
        lua_setfield(L, -2, name);
    }
    lua_setfield(L, -2, "Scales");
    lua_newtable(L);
    lua_setfield(L, -2, "WearableAssetTypes");
    lua_newtable(L);
    lua_setfield(L, -2, "BodyColorsPalette");
    lua_newtable(L);
    lua_setfield(L, -2, "BasicBodyColorsPalette");
    lua_createtable(L, 0, 2);
    for (const char* list : {"DefaultShirtAssetIds", "DefaultPantAssetIds"}) {
        lua_newtable(L);
        lua_setfield(L, -2, list);
    }
    lua_setfield(L, -2, "DefaultClothingAssetLists");
    setField(L, "MinimumDeltaEBodyColorDifference", 11.4);
    setFlag(L, "ProportionsAndBodyTypeEnabledForUser", true);
    setFlag(L, "BundlesEnabledForUser", true);
    setFlag(L, "EmotesEnabledForUser", true);
    return yieldWith(L, kRequestTime, 1);
}

// Discord: prostone_hel - leakd.fr
int conform(lua_State* L) {
    InstanceRef description = checkClass(L, 2, "HumanoidDescription");
    InstanceRef copy = cloneTree(L, description);
    pushInstance(L, copy ? copy : description);
    return yieldWith(L, kRequestTime, 1);
}

int defaultClothing(lua_State* L) {
    checkClass(L, 2, "HumanoidDescription");
    lua_pushnil(L);
    return yieldWith(L, kRequestTime, 1);
}

int favorite(lua_State* L) {
    checkNumber(L, 2, "int64");
    checkEnum(L, 3, "AvatarItemType");
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}

int outfitDetails(lua_State* L) {
    double id = checkNumber(L, 2, "int64");
    lua_createtable(L, 0, 8);
    setField(L, "Id", id);
    setField(L, "Name", std::string("Outfit"));
    lua_newtable(L);
    lua_setfield(L, -2, "Assets");
    lua_createtable(L, 0, 6);
    for (const char* part : {"HeadColor", "LeftArmColor", "LeftLegColor", "RightArmColor", "RightLegColor", "TorsoColor"}) {
        dt::push(L, Color3{204 / 255.0f, 142 / 255.0f, 105 / 255.0f});
        lua_setfield(L, -2, part);
    }
    lua_setfield(L, -2, "BodyColors");
    lua_createtable(L, 0, 6);
    for (const auto& [name, value] : {std::pair<const char*, double>{"BodyType", 0}, {"Depth", 1}, {"Head", 1},
             {"Height", 1}, {"Proportion", 0}, {"Width", 1}})
        setField(L, name, value);
    lua_setfield(L, -2, "Scale");
    setField(L, "OutfitType", std::string("Avatar"));
    setField(L, "PlayerAvatarType", std::string("R15"));
    setFlag(L, "IsEditable", false);
    return yieldWith(L, kRequestTime, 1);
}

int bundlesByAsset(lua_State* L) {
    checkNumber(L, 2, "int64");
    return noPages(L, "CatalogPages");
}

// by LeakD - leakd.fr
int inventory(lua_State* L) {
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    return noPages(L, "InventoryPages");
}

int outfits(lua_State* L) { return noPages(L, "OutfitPages"); }

int developerProducts(lua_State* L) {
    return noPages(L, "StandardPages");
}

int transferEligibility(lua_State* L) {
    checkClass(L, 2, "Player");
    checkNumber(L, 3, "User");
    dt::push(L, enumValue("RobuxTransferEligibility", "Unknown"));
    return yieldWith(L, kRequestTime, 1);
}

int passOwnership(lua_State* L) {
    checkClass(L, 2, "Player");
    double pass = checkNumber(L, 3, "int64");
    lua_createtable(L, 0, 1);
    setFlag(L, "IsOwned", accountHas(envOf(L), "gamePasses", pass));
    return yieldWith(L, kRequestTime, 1);
}

int subscriptionDetails(lua_State* L) {
    checkClass(L, 2, "Player");
    lua_createtable(L, 0, 2);
    setFlag(L, "IsSubscribed", false);
    setFlag(L, "IsOriginExperience", false);
    return yieldWith(L, kRequestTime, 1);
}

int subscriptionStatus(lua_State* L) {
    checkClass(L, 2, "Player");
    checkString(L, 3);
    lua_createtable(L, 0, 2);
    setFlag(L, "IsSubscribed", false);
    setFlag(L, "IsRenewing", false);
    return yieldWith(L, kRequestTime, 1);
}

int subscriptionInfo(lua_State* L) {
    const std::string id = checkString(L, 2);
    const double price = double(1 + simulated(envOf(L), "subscription:" + id)() % 20);
    lua_createtable(L, 0, 10);
    setField(L, "Name", std::string("Subscription"));
    setField(L, "Description", std::string());
    setField(L, "IconImageAssetId", 0.0);
    dt::push(L, enumValue("SubscriptionPeriod", "Month"));
    lua_setfield(L, -2, "SubscriptionPeriod");
    setField(L, "DisplayPrice", "$" + std::to_string(int(price) - 1) + ".99");
    setField(L, "DisplaySubscriptionPeriod", std::string("/month"));
    setField(L, "SubscriptionProviderName", std::string("Place"));
    setFlag(L, "IsForSale", true);
    setField(L, "PriceTier", price * 100 - 1);
    setField(L, "PriceInRobux", 0.0);
    return yieldWith(L, kRequestTime, 1);
}

// leakd.fr
int rankProducts(lua_State* L) {
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    int n = std::min(lua_objlen(L, 2), 100);
    lua_createtable(L, n, 0);
    for (int i = 1; i <= n; ++i) {
        lua_createtable(L, 0, 2);
        lua_rawgeti(L, 2, i);
        double id = 0;
        std::string type = "Asset";
        if (lua_istable(L, -1)) {
            lua_rawgetfield(L, -1, "Id");
            id = lua_tonumber(L, -1);
            lua_rawgetfield(L, -2, "InfoType");
            const std::optional<Variant> given = dt::toVariant(L, -1);
            if (const EnumValue* e = given ? std::get_if<EnumValue>(&*given) : nullptr)
                type = e->item->name;
            lua_pop(L, 2);
        }
        lua_setfield(L, -2, "ProductIdentifier");
        pushProductInfo(L, id, type);
        lua_setfield(L, -2, "ProductInfo");
        lua_rawseti(L, -2, i);
    }
    return yieldWith(L, kRequestTime, 1);
}

}

void openCatalog() {
    registerMethod("AvatarEditorService", "GetAccessoryType", accessoryType);
    for (const char* method : {"PromptAllowInventoryReadAccess", "PromptCreateOutfit", "PromptDeleteOutfit",
             "PromptRenameOutfit", "PromptSaveAvatar", "PromptSetFavorite", "PromptUpdateOutfit"})
        registerMethod("AvatarEditorService", method, nothing);
    const std::pair<const char*, lua_CFunction> kAsync[] = {{"GetItemDetailsAsync", itemDetails},
        {"GetBatchItemDetailsAsync", batchItemDetails}, {"SearchCatalogAsync", searchCatalog},
        {"GetAvatarRulesAsync", avatarRules}, {"ConformToAvatarRulesAsync", conform},
        {"CheckApplyDefaultClothingAsync", defaultClothing}, {"GetFavoriteAsync", favorite},
        {"GetOutfitDetailsAsync", outfitDetails}, {"GetBundlesByAssetIdAsync", bundlesByAsset},
        {"GetInventoryAsync", inventory}, {"GetOutfitsAsync", outfits}, {"GetHeadShapesAsync", emptyList},
        {"GetRecommendedAssetsAsync", emptyList}, {"GetRecommendedBundlesAsync", emptyList}};
    for (const auto& [name, fn] : kAsync)
        registerMethod("AvatarEditorService", name, fn, finishYield);

    registerMethod("MarketplaceService", "OpenShop", nothing);
    registerMethod("MarketplaceService", "PromptVIPServerPurchase", nothing);
    registerMethod("MarketplaceService", "BindReceiptHandler", refuse);
    registerMethod("MarketplaceService", "GetDeveloperProductsAsync", developerProducts, finishYield);
    registerMethod("MarketplaceService", "CanUsersTransferRobuxAsync", transferEligibility, finishYield);
    registerMethod("MarketplaceService", "GetPassOwnershipAsync", passOwnership, finishYield);
    registerMethod("MarketplaceService", "GetRobloxSubscriptionDetailsAsync", subscriptionDetails, finishYield);
    for (const char* method : {"GetUserSubscriptionDetailsAsync", "GetUserSubscriptionPaymentHistoryAsync", "PromptBulkPurchase"})
        registerMethod("MarketplaceService", method, refuse);
    registerMethod("MarketplaceService", "GetUserSubscriptionStatusAsync", subscriptionStatus, finishYield);
    registerMethod("MarketplaceService", "GetSubscriptionProductInfoAsync", subscriptionInfo, finishYield);
    registerMethod("MarketplaceService", "RankProductsAsync", rankProducts, finishYield);
    registerMethod("MarketplaceService", "RecommendTopProductsAsync", emptyList, finishYield);
}

// by Prostone
}
