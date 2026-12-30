// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media.h"

#include <iterator>
#include <string_view>
#include <utility>

namespace rbx::services {
namespace {

struct CoreSignal {
    const char* service;
    const char* method;
    const char* event;
    const char* given;
};

constexpr CoreSignal kSignals[] = {
    {"MarketplaceService", "SignalAssetTypePurchased", "AssetTypePurchased", "12"},
    {"MarketplaceService", "SignalClientPurchaseSuccess", "ClientPurchaseSuccess", "123"},
    {"MarketplaceService", "SignalMockPurchasePremium", "MockPurchasePremium", ""},
    {"MarketplaceService", "SignalMockPurchaseRobloxSubscription", "MockPurchaseRobloxSubscription", ""},
    {"MarketplaceService", "SignalPromptBulkPurchaseFinished", "PromptBulkPurchaseFinished", "p12"},
    {"MarketplaceService", "SignalPromptBundlePurchaseFinished", "PromptBundlePurchaseFinished", "123"},
    {"MarketplaceService", "SignalPromptGamePassPurchaseFinished", "PromptGamePassPurchaseFinished", "123"},
    {"MarketplaceService", "SignalPromptPremiumPurchaseFinished", "PromptPremiumPurchaseFinished", ""},
    {"MarketplaceService", "SignalPromptProductPurchaseFinished", "PromptProductPurchaseFinished", "123"},
    {"MarketplaceService", "SignalPromptPurchaseFinished", "PromptPurchaseFinished", "123"},
    {"MarketplaceService", "SignalPromptRobloxSubscriptionPurchaseFinished", "PromptRobloxSubscriptionPurchaseFinished", "p2"},
    {"MarketplaceService", "SignalPromptSubscriptionPurchaseFinished", "PromptSubscriptionPurchaseFinished", "p12"},
    {"MarketplaceService", "SignalRobuxTransferCompleted", "RobuxTransferCompleted", "1"},
    {"MarketplaceService", "SignalUserSubscriptionStatusChanged", "UserSubscriptionStatusChanged", "1"},
    {"CommerceService", "SignalPromptCommerceProductPurchaseFinished", "PromptCommerceProductPurchaseFinished", "p1"},
    {"ExperienceNotificationService", "InvokeOptInPromptClosed", "OptInPromptClosed", ""},
    {"GenericChallengeService", "SignalChallengeAbandoned", "ChallengeAbandonedEvent", "1"},
    {"GenericChallengeService", "SignalChallengeCompleted", "ChallengeCompletedEvent", "123"},
    {"GenericChallengeService", "SignalChallengeInvalidated", "ChallengeInvalidatedEvent", "1"},
    {"GenericChallengeService", "SignalChallengeLoaded", "ChallengeLoadedEvent", "12"},
    {"GenericChallengeService", "SignalChallengeRequired", "ChallengeRequiredEvent", "123"},
    {"AvatarEditorService", "SignalCreateOutfitFailed", "PromptCreateOutfitCompleted", "f"},
    {"AvatarEditorService", "SignalCreateOutfitPermissionDenied", "PromptCreateOutfitCompleted", "d"},
    {"AvatarEditorService", "SignalDeleteOutfitFailed", "PromptDeleteOutfitCompleted", "f"},
    {"AvatarEditorService", "SignalDeleteOutfitPermissionDenied", "PromptDeleteOutfitCompleted", "d"},
    {"AvatarEditorService", "SignalRenameOutfitFailed", "PromptRenameOutfitCompleted", "f"},
    {"AvatarEditorService", "SignalRenameOutfitPermissionDenied", "PromptRenameOutfitCompleted", "d"},
    {"AvatarEditorService", "SignalSaveAvatarFailed", "PromptSaveAvatarCompleted", "f"},
    {"AvatarEditorService", "SignalSaveAvatarPermissionDenied", "PromptSaveAvatarCompleted", "d"},
    {"AvatarEditorService", "SignalSetFavoriteFailed", "PromptSetFavoriteCompleted", "f"},
    {"AvatarEditorService", "SignalSetFavoritePermissionDenied", "PromptSetFavoriteCompleted", "d"},
    {"AvatarEditorService", "SignalUpdateOutfitFailed", "PromptUpdateOutfitCompleted", "f"},
    {"AvatarEditorService", "SignalUpdateOutfitPermissionDenied", "PromptUpdateOutfitCompleted", "d"},
};

// by LeakD
template <size_t N>
int raise(lua_State* L) {
    const Args args(L);
    const std::string_view given = kSignals[N].given;
    lua_rawcheckstack(L, int(given.size()));
    instanceSignal(self(L), kSignals[N].event)->fire(L, [&](lua_State* co) {
        lua_rawcheckstack(co, int(given.size()) + 2);
        for (const char what : given) {
            if (what == 'p') {
                pushInstance(co, localPlayer(envOf(L)));
            } else if (what == 'f' || what == 'd') {
                dt::push(co, enumValue("AvatarPromptResult", what == 'f' ? "Failed" : "PermissionDenied"));
            } else {
                const int idx = Args::at(what - '0');
                if (lua_istable(L, idx))
                    pushCopy(L, idx);
                else
                    lua_pushvalue(L, idx);
                lua_xmove(L, co, 1);
            }
        }
        return int(given.size());
    });
    return 0;
}

template <size_t... N>
void registerAll(std::index_sequence<N...>) {
    (registerMethod(kSignals[N].service, kSignals[N].method, raise<N>), ...);
}

}

void openCoreSignals() { registerAll(std::make_index_sequence<std::size(kSignals)>()); }

}
