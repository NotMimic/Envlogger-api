// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/services/account.h"
#include "engine/services/common.h"

#include <iterator>

namespace rbx::services {
namespace {

constexpr double kRequestTime = 0.15;

int failLater(lua_State* L, const char* why) {
    lua_settop(L, 0);
    lua_pushstring(L, why);
    return yieldWith(L, kRequestTime, 1);
}

int raiseKept(lua_State* L, int status) {
    finishYield(L, status);
    raiseError(L, lua_tostring(L, -1));
}

struct Failure {
    const char *cls, *method, *why;
};
constexpr Failure kFailures[] = {
    {"AssetService", "CreatePlaceAsync", "HTTP 403"},
    {"AvatarCreationService", "AutoSetupAvatarAsync", "HTTP 403"},
    {"AvatarCreationService", "GetBatchTokenDetailsAsync", "HTTP 403"},
    {"AvatarCreationService", "LoadAvatar2DPreviewAsync", "HTTP 404"},
    {"AvatarCreationService", "LoadGeneratedAvatarAsync", "HTTP 404"},
    {"GenerationService", "GenerateModelAsync", "HTTP 403"},
    {"GenerationService", "LoadGeneratedMeshAsync", "HTTP 404"},
    {"HttpRbxApiService", "GetAsync", "HTTP 403"},
    {"HttpRbxApiService", "GetAsyncFullUrl", "HTTP 403"},
    {"HttpRbxApiService", "PostAsync", "HTTP 403"},
    {"HttpRbxApiService", "PostAsyncFullUrl", "HTTP 403"},
    {"HttpRbxApiService", "RequestAsync", "HTTP 403"},
    {"HttpRbxApiService", "RequestLimitedAsync", "HTTP 403"},
    {"InsertService", "GetLatestAssetVersionAsync", "HTTP 403"},
    {"MLService", "CreateSessionAsync", "HTTP 404"},
    {"RecommendationService", "RemoveItemAsync", "HTTP 404"},
    {"TextGenerator", "GenerateTextAsync", "HTTP 403"},
    {"VideoService", "CreateVideoSamplerAsync", "HTTP 404"},
    {"WrapDeformer", "CreateEditableMeshAsync", "Failed to load mesh data"},
    {"WrapTarget", "CreateTextureInCageSpaceAsync", "Failed to load mesh data"},
    {"WrapTarget", "CreateTextureInTargetSpaceAsync", "Failed to load mesh data"},
    {"WrapTextureTransfer", "PrepareProjectionMeshDataAsync", "Failed to load mesh data"},
};

// made by Prostone - leakd.fr
template <size_t I>
int failing(lua_State* L) { return failLater(L, kFailures[I].why); }

template <size_t... I>
void registerFailures(std::index_sequence<I...>) {
    (registerMethod(kFailures[I].cls, kFailures[I].method, failing<I>, raiseKept), ...);
}

int createAsset(lua_State* L) {
    lua_settop(L, 0);
    dt::push(L, enumValue("CreateAssetResult", "PermissionDenied"));
    lua_pushnumber(L, 0);
    return yieldWith(L, kRequestTime, 2);
}

int removedMethod(lua_State* L) {
    raiseError(L, std::string(threadInfo(L).current->debugName) + " is no longer available");
}

int noLongerSupported(lua_State* L) {
    raiseError(L, std::string(threadInfo(L).current->debugName) + " is no longer supported");
}

template <bool Asset>
int unansweredPrompt(lua_State* L) {
    lua_settop(L, 0);
    dt::push(L, enumValue(Asset ? "PromptCreateAssetResult" : "PromptCreateAvatarResult", "NoUserInput"));
    lua_pushliteral(L, "");
    return yieldWith(L, kRequestTime, 2);
}

int uploadCapture(lua_State* L) {
    lua_settop(L, 0);
    dt::push(L, enumValue("UploadCaptureResult", "UploadFailed"));
    lua_pushnumber(L, 0);
    return yieldWith(L, kRequestTime, 2);
}

int waitOnly(lua_State* L) { return yieldWith(L, kRequestTime, 0); }

int emptyArray(lua_State* L) {
    lua_newtable(L);
    return yieldWith(L, kRequestTime, 1);
}

// LeakD Env Logger
int freeItems(lua_State* L) {
    lua_createtable(L, 1, 0);
    lua_createtable(L, 0, 3);
    setField(L, "CurrentStartIndex", 1);
    setField(L, "TotalCount", 0);
    lua_newtable(L);
    lua_setfield(L, -2, "Results");
    lua_rawseti(L, -2, 1);
    return yieldWith(L, kRequestTime, 1);
}

int noRecommendations(lua_State* L) {
    lua_createtable(L, 1, 0);
    lua_newtable(L);
    lua_rawseti(L, -2, 1);
    pushPages(L, "RecommendationPages");
    return yieldWith(L, kRequestTime, 1);
}

int onServers(lua_State* L) { serverOnly(L); }

int reviewableKey(lua_State* L) {
    raiseError(L, "ModerationService:CreateReviewableContentKey: content is not a supported capture");
}

}

void openDocumentedRequests() {
    registerFailures(std::make_index_sequence<std::size(kFailures)>{});
    registerMethod("AssetService", "CreateAssetAsync", createAsset, finishYield);
    registerMethod("AssetService", "CreateAssetVersionAsync", createAsset, finishYield);
    registerMethod("AssetService", "CreatePlaceInPlayerInventoryAsync", removedMethod);
    registerMethod("AvatarCreationService", "PromptCreateAvatarAssetAsync", unansweredPrompt<true>, finishYield);
    registerMethod("AvatarCreationService", "PromptCreateAvatarAsync", unansweredPrompt<false>, finishYield);
    registerMethod("AvatarCreationService", "PrepareAvatarForPreviewAsync", waitOnly, finishYield);
    registerMethod("CaptureService", "UploadCaptureAsync", uploadCapture, finishYield);
    registerMethod("CaptureService", "CheckUploadCaptureStatusAsync", uploadCapture, finishYield);
    for (const char* name : {"GetFreeModels", "GetFreeModelsAsync", "GetFreeDecals", "GetFreeDecalsAsync"})
        registerMethod("InsertService", name, freeItems, finishYield);
    for (const char* name : {"GetBaseSets", "GetBaseCategories", "GetUserSets", "GetUserCategories", "GetCollection"})
        registerMethod("InsertService", name, emptyArray, finishYield);
    registerMethod("ModerationService", "CreateReviewableContentKey", reviewableKey);
    registerMethod("Players", "GetProfileConfigurationFromUserIdAsync", onServers);
    registerMethod("RecommendationService", "GenerateItemListAsync", noRecommendations, finishYield);
    registerMethod("TextService", "FilterStringAsync", onServers);
    registerMethod("TextService", "FilterAndTranslateStringAsync", noLongerSupported);
}

// by LeakD
}
