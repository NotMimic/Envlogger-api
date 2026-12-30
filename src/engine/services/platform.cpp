// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/account.h"

#include "core/identity.h"
#include "engine/binding.h"
#include "engine/signal.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace rbx::services {
namespace {

constexpr double kRequestTime = 0.12;

int nothing(lua_State*) { return 0; }
int identifier(lua_State* L, std::string identity::Identity::*field) {
    const std::string& value = identity::current(envOf(L).config.randomSeed).*field;
    lua_pushlstring(L, value.data(), value.size());
    return 1;
}
int refuse(lua_State* L) { serverOnly(L); }
int doneLater(lua_State* L) { return yieldWith(L, kRequestTime, 0); }
int no(lua_State* L) {
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}
int emptyTable(lua_State* L) {
    lua_newtable(L);
    return yieldWith(L, kRequestTime, 1);
}

int predictionStatus(lua_State* L) {
    dt::push(L, enumValue("PredictionStatus", "None"));
    return 1;
}

template <const char* const* Method>
int bindToMessage(lua_State* L) {
    std::string topic = checkString(L, 2);
    checkFunction(L, 3);
    InstanceRef actor = self(L), script = threadInfo(L).script;
    if (!script || !script->isDescendantOf(actor.get()))
        raiseError(L, std::string("Calling ") + *Method +
                          " on an Actor is only allowed in scripts that are a descendent of that Actor");
    connectFunction(L, instanceSignal(actor, "Message:" + topic), 3);
    return 1;
}
constexpr const char* kBind = "BindToMessage";
constexpr const char* kBindParallel = "BindToMessageParallel";

// by LeakD - leakd.fr
int sendMessage(lua_State* L) {
    std::string topic = checkString(L, 2);
    SignalRef signal = instanceSignal(self(L), "Message:" + topic);
    int top = lua_gettop(L), count = std::max(0, top - 2);
    signal->fire(L, [&](lua_State* co) {
        lua_rawcheckstack(co, count);
        for (int i = 3; i <= top; ++i) {
            lua_pushvalue(L, i);
            lua_xmove(L, co, 1);
        }
        return count;
    });
    return 0;
}

struct EncryptedData {
    std::set<std::string> assets;
};

int registerEncryptedAsset(lua_State* L) {
    std::string id = checkString(L, 2);
    checkString(L, 3);
    std::set<std::string>& assets = stateOf<EncryptedData>(self(L)).assets;
    if (assets.size() < 1000)
        assets.insert(id.substr(0, 512));
    return 0;
}

int unregisterEncryptedAsset(lua_State* L) {
    stateOf<EncryptedData>(self(L)).assets.erase(checkString(L, 2).substr(0, 512));
    return 0;
}

int listEncryptedAssets(lua_State* L) {
    const std::set<std::string>& assets = stateOf<EncryptedData>(self(L)).assets;
    lua_createtable(L, int(assets.size()), 0);
    int i = 0;
    for (const std::string& id : assets) {
        lua_pushlstring(L, id.data(), id.size());
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int adAvailability(lua_State* L) {
    checkEnum(L, 2, "AdFormat");
    lua_createtable(L, 0, 1);
    dt::push(L, enumValue("AdAvailabilityResult", "NoFill"));
    lua_setfield(L, -2, "AdAvailabilityResult");
    return yieldWith(L, kRequestTime, 1);
}

// leakd.fr
int campaignEligibility(lua_State* L) {
    checkString(L, 2);
    lua_createtable(L, 0, 1);
    setFlag(L, "IsEligible", false);
    return yieldWith(L, kRequestTime, 1);
}

struct OptionsData {
    int ref = LUA_NOREF;
};

int setTeleportData(lua_State* L) {
    OptionsData& data = stateOf<OptionsData>(self(L));
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    if (data.ref != LUA_NOREF)
        lua_unref(L, data.ref);
    data.ref = LUA_NOREF;
    if (!lua_isnil(L, 2)) {
        lua_pushvalue(L, 2);
        data.ref = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    return 0;
}

int getTeleportData(lua_State* L) {
    const OptionsData& data = stateOf<OptionsData>(self(L));
    if (data.ref == LUA_NOREF)
        lua_pushnil(L);
    else
        lua_getref(L, data.ref);
    return 1;
}

int promptExperienceDetails(lua_State* L) {
    if (checkClass(L, 2, "Player") != localPlayer(envOf(L)))
        raiseError(L, "PromptExperienceDetailsAsync can only be called for the local player");
    checkNumber(L, 3, "int64");
    dt::push(L, enumValue("PromptExperienceDetailsResult", "PromptClosed"));
    return yieldWith(L, kRequestTime, 1);
}

constexpr const char* kModes[] = {"ComputerCameraMovementMode", "ComputerMovementMode", "TouchCameraMovementMode", "TouchMovementMode"};

// by Prostone
struct MovementModes {
    std::vector<std::string> of[4] = {{"Default", "Classic", "Follow"}, {"Default", "KeyboardMouse", "ClickToMove"},
        {"Default", "Classic", "Follow"}, {"Default", "Thumbstick", "ClickToMove", "DynamicThumbstick"}};
    bool chosen[4] = {};
};

template <int Kind>
void openMovementModes() {
    const std::string kind = kModes[Kind];
    registerMethod("PlayerScripts", ("Register" + kind).c_str(), [](lua_State* L) {
        MovementModes& state = stateOf<MovementModes>(self(L));
        std::vector<std::string>& modes = state.of[Kind];
        if (!std::exchange(state.chosen[Kind], true))
            modes.clear();
        const std::string mode = checkEnum(L, 2, kModes[Kind])->name;
        if (std::find(modes.begin(), modes.end(), mode) == modes.end())
            modes.push_back(mode);
        return 0;
    });
    registerMethod("PlayerScripts", ("Clear" + kind + "s").c_str(), [](lua_State* L) {
        stateOf<MovementModes>(self(L)).of[Kind].clear();
        stateOf<MovementModes>(self(L)).chosen[Kind] = true;
        return 0;
    });
    registerMethod("PlayerScripts", ("GetRegistered" + kind + "s").c_str(), [](lua_State* L) {
        lua_newtable(L);
        int n = 0;
        for (const std::string& mode : stateOf<MovementModes>(self(L)).of[Kind]) {
            dt::push(L, enumValue(kModes[Kind], mode.c_str()));
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    });
}

}

void openPlatform() {
    registerMethod("RunService", "GetPredictionStatus", predictionStatus);
    registerMethod("RunService", "SetPredictionMode", nothing);

    registerMethod("Actor", "BindToMessage", bindToMessage<&kBind>);
    registerMethod("Actor", "BindToMessageParallel", bindToMessage<&kBindParallel>);
    registerMethod("Actor", "SendMessage", sendMessage);

// made by Prostone - leakd.fr
    registerMethod("ContentProvider", "RegisterEncryptedAsset", registerEncryptedAsset);
    registerMethod("ContentProvider", "RegisterSessionEncryptedAsset", registerEncryptedAsset);
    registerMethod("ContentProvider", "UnregisterEncryptedAsset", unregisterEncryptedAsset);
    registerMethod("ContentProvider", "ListEncryptedAssets", listEncryptedAssets);
    for (const char* method : {"RegisterDefaultEncryptionKey", "RegisterDefaultSessionKey", "UnregisterDefaultEncryptionKey"})
        registerMethod("ContentProvider", method, nothing);

    for (const char* method : {"LogCustomEvent", "LogEconomyEvent", "LogFunnelStepEvent", "LogJourneyEvent",
             "LogOnboardingFunnelStepEvent", "LogProgressionCompleteEvent", "LogProgressionEvent", "LogProgressionFailEvent",
             "LogProgressionStartEvent", "FireCustomEvent", "FireEvent", "FireInGameEconomyEvent", "FireLogEvent",
             "FirePlayerProgressionEvent"})
        registerMethod("AnalyticsService", method, nothing);
    registerMethod("AnalyticsService", "GetPlayerSegmentsAsync", refuse);

    registerMethod("RbxAnalyticsService", "GetClientId", [](lua_State* L) -> int { return identifier(L, &identity::Identity::clientId); });
    registerMethod("RbxAnalyticsService", "GetSessionId", [](lua_State* L) -> int { return identifier(L, &identity::Identity::sessionId); });
    registerMethod("RbxAnalyticsService", "GetPlaySessionId", [](lua_State* L) -> int { return identifier(L, &identity::Identity::playSessionId); });

    registerMethod("CommerceService", "PromptCommerceProductPurchase", nothing);
    registerMethod("CommerceService", "PromptRealWorldCommerceBrowser", nothing);
    registerMethod("CommerceService", "UserEligibleForRealWorldCommerceAsync", no, finishYield);
    registerMethod("CommerceService", "GetCommerceProductInfoAsync", emptyTable, finishYield);

    for (const char* method : {"UnregisterAdOpportunity", "ShowVideoAd"})
        registerMethod("AdService", method, nothing);
    for (const char* method : {"RegisterDisclosureButton", "RegisterImpressionSource"})
        registerMethod("AdService", method, [](lua_State* L) -> int {
            raiseError(L, "LocalPlayer is not eligible for this campaign");
        });
    registerMethod("AdService", "RegisterAdOpportunityAsync", doneLater, finishYield);
    registerMethod("AdService", "GetAdAvailabilityNowAsync", adAvailability, finishYield);
    registerMethod("AdService", "GetCampaignEligibilityAsync", campaignEligibility, finishYield);
    registerMethod("AdService", "ShowRewardedVideoAdAsync", refuse, finishYield);

    registerMethod("ExperienceNotificationService", "PromptOptIn", nothing);
    registerMethod("ExperienceNotificationService", "CanPromptOptInAsync", no, finishYield);

    registerMethod("ConfigService", "GetConfigAsync", [](lua_State* L) -> int {
        raiseError(L, "ConfigService is only available in the game server.");
    });
    registerMethod("ConfigService", "GetConfigForPlayerAsync", refuse);
    for (const char* method : {"SetTestingValue", "ClearTestingValue"})
        registerMethod("ConfigService", method, nothing);

    registerMethod("StarterPlayer", "GetLoadCharacterLayeredClothing", [](lua_State* L) {
        dt::push(L, enumValue("LoadCharacterLayeredClothing", "Default"));
        return 1;
    });
    registerMethod("StarterPlayer", "SetLoadCharacterLayeredClothing", nothing);
    openMovementModes<0>();
    openMovementModes<1>();
    openMovementModes<2>();
    openMovementModes<3>();

// LeakD Env Logger
    registerMethod("TeleportOptions", "SetTeleportData", setTeleportData);
    registerMethod("TeleportOptions", "GetTeleportData", getTeleportData);
    registerMethod("TeleportService", "GetPlayerPlaceInstanceAsync", refuse);
    registerMethod("TeleportService", "PromptExperienceDetailsAsync", promptExperienceDetails, finishYield);

    registerMethod("DataStoreService", "SetRateLimitForRequestType", nothing);
    registerMethod("MemoryStoreService", "GetDistributedCounter", [](lua_State* L) -> int {
        raiseError(L, "MemoryStoreDistributedCounter is not enabled.");
    });

    registerMethod("Players", "BanAsync", refuse);
    registerMethod("Players", "UnbanAsync", refuse);
    registerMethod("MarketplaceService", "GetUsersPriceLevelsAsync", refuse);
}

}
