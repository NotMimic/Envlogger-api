// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/services/account.h"
#include "engine/services/common.h"

#include <iterator>
#include <sstream>

namespace rbx::services {
namespace {

struct Refusal {
    const char* cls;
    const char* methods;
    const char* words;
    bool first = false;
};

constexpr Refusal kRefusals[] = {
    {"ControlState", "AddBoolField AddCFrameField AddInstanceField AddUnitVector3Field AddVector2Field AddVector3Field UpdateFields",
        "ControlState is not enabled"},
    {"ControlState", "HasField", "ControlState.$ is not enabled"},
    {"AnimationPlayer", "GetParameter SetParameter", "AnimationPlayer:$ is not available yet!"},
    {"AnimationTrack", "GetTargetNames GetTargetInstance SetTargetInstance", "AnimationTrack:$ is not available yet!"},
    {"FaceControls", "GetStaticFacialPose SetStaticFacialPose", "FaceControls:$ is not yet enabled"},
    {"PlaceSettings",
        "GetCustomBodyTypeScale GetCustomHeadScale GetCustomHeight GetCustomHeightScale "
        "GetCustomProportionsScale GetCustomWidthScale GetEnableClimbing GetEnableCrouching "
        "GetEnableFallingDown GetEnableGettingUp GetEnableJumping GetEnableRunning GetEnableSitting "
        "GetEnableSprinting GetEnableSwimming GetEnableTurning GetHitAndTouchDetectionMode "
        "SetCustomBodyTypeScale SetCustomHeadScale SetCustomHeight SetCustomHeightScale "
        "SetCustomProportionsScale SetCustomWidthScale SetEnableClimbing SetEnableCrouching "
        "SetEnableFallingDown SetEnableGettingUp SetEnableJumping SetEnableRunning SetEnableSitting "
        "SetEnableSprinting SetEnableSwimming SetEnableTurning SetHitAndTouchDetectionMode",
        "PlaceSettings:$ is not yet enabled"},
    {"AnimationRigData", "Inspect", "AnimationRigData:$ is not yet enabled"},
    {"Animator", "RegisterEvaluationParallelCallback", "$ is not enabled!"},
    {"AnimationClipProvider",
        "GetAnimatedImageClipsChangedSignal GetAnimatedImageClipsAsync GetAnimatedImageClipFramesAsync GetAnimatedImageFrameIndexAtTimeAsync "
        "AddAnimatedImageClipAsync",
        "AnimatedImage is not enabled"},
    {"AnimationClipProvider", "GetClipEvaluatorAsync", "AnimationClipProvider:$ is not currently enabled"},
    {"InputBinding", "Recalibrate", "InputBinding:$() is not enabled"},
    {"LayerCollector", "GetLayoutNodeTree", "Internal Permission is required for this feature."},
    {"SerializationService", "ExportContentToBufferAsync", "$ is not enabled"},
    {"ScriptContext", "GetCoverageStats EnableCoverage", "ScriptContext:$() is not enabled"},
    {"ModerationService", "BindViolationProcessor MockViolationCallbackAsync", "Safety callback API is not enabled"},
    {"ModerationService", "BindReviewableContentEventProcessor", "$() may only be called on the server"},
    {"AssetService", "SavePlaceAsync", "Game:SavePlace can only be called from a server script, aborting save function"},
    {"DataModel", "SavePlace", "Game:SavePlace can only be called from a server script, aborting save function"},
    {"HttpService", "GetSecret", "Can't find secret with given key"},
    {"Player", "IsVerified", "isVerified() can only be called by the backend server"},
    {"Player", "GetCameraState", "GetCameraState requires Server Authority to be enabled"},
    {"Player", "RemoveReplicationFocus", "RemoveReplicationFocus should not be called on clients"},
    {"FunctionalTest", "Error Failed Pass Passed Warn", "Can't find TestService"},
    {"OpenCloudService", "GetApiV1", "API is not enabled"},
    {"GenerationService",
        "GetModelGenerationStatus GetGenerationBalanceAsync GetGenerationDetailsAsync GetGenerationModelSchemaAsync ListGenerationModelsAsync "
        "LoadModelGenerationResultAsync StartModelGenerationAsync",
        "The current thread cannot call '$' (lacking capability Assistant)", true},
    {"TestService", "ListTests RegisterSuite RegisterTest ResetTestRegistry RunTestsAsync", "TestService:$() requires TestService.Enabled"},
    {"PluginDebugService", "DebugPluginAsync DiscardPluginAsync ReloadPluginAsync SavePluginAsync",
        "The current thread cannot call '$' (lacking capability Assistant)", true},
};

// by Prostone
constexpr std::pair<const char*, const char*> kServers[] = {
    {"AssetService", "PromptCreatePlatformContentAsync PromptImportAnimationClipFromVideoAsync"},
    {"AvatarCreationService", "GenerateAvatar2DPreviewAsync GenerateAvatarAsync PromptCreateMakeupAsync PromptSelectAvatarGenerationImageAsync "
                              "RequestAvatarGenerationSessionAsync"},
    {"GenerationService", "GenerateMeshAsync"},
    {"MarketplaceService", "PromptRobuxTransferAsync"},
    {"ModerationService", "CreateReviewableContentAsync"},
    {"OpenCloudService", "InvokeAsync"},
    {"RecommendationService", "GetRecommendationItemAsync RegisterItemAsync UpdateItemAsync"},
    {"SocialService", "PromptLinkSharing PromptLinkSharingAsync"},
    {"UserService", "GetUserFromGlobalUserIdAsync"},
};
constexpr std::pair<const char*, const char*> kStudio[] = {
    {"AssetService", "CreatePlatformContentAsync"},
    {"AvatarCreationService", "ValidateUGCAccessoryAsync ValidateUGCBodyPartAsync ValidateUGCFullBodyAsync"},
    {"GenerationService", "SegmentMeshAsync"},
    {"HttpService", "CreateWebStreamClient"},
    {"LogService", "GetLogHistoryAsync"},
};

int forServers(lua_State* L) { serverOnly(L); }
int forStudio(lua_State* L) { raiseError(L, std::string(threadInfo(L).current->debugName) + " can only be called from Studio"); }

template <size_t I>
int refuse(lua_State* L) {
    std::string words = kRefusals[I].words;
    if (const size_t at = words.find('$'); at != std::string::npos)
        words.replace(at, 1, threadInfo(L).current->debugName);
    raiseError(L, words);
}

template <size_t... I>
void registerRefusals(std::index_sequence<I...>) {
    const auto add = [](const Refusal& refusal, lua_CFunction fn) {
        std::istringstream names(refusal.methods);
        for (std::string name; names >> name;)
            registerMethod(refusal.cls, name.c_str(), fn, nullptr, !refusal.first);
    };
    (add(kRefusals[I], refuse<I>), ...);
}

int addNumbers(lua_State* L) {
    if (optNumber(L, 4, 0, "double") > optNumber(L, 5, std::string_view(threadInfo(L).current->debugName) == "AddIntField" ? 255 : 1, "double"))
        raiseError(L, "ControlState: min must be <= max");
    raiseError(L, "ControlState is not enabled");
}

// made by Prostone - leakd.fr
int setField(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    raiseError(L, "ControlState is not enabled");
}

constexpr struct Rollout {
    const char *name, *type, *state;
} kRollouts[] = {
    {"EnableSLIMAvatars", "RolloutState", "Default"}, {"ImprovedPhysicsReplication", "RolloutState", "Default"},
    {"LayeredClothingCacheOptimizations", "RolloutState", "Default"}, {"UseFixedSimulation", "RolloutState", "Default"},
    {"MeshStreamingAndImprovedLods", "RolloutState", "Default"}, {"TouchEventsUseCollisionGroups", "RolloutState", "Default"},
    {"NextGenerationPhysicsSolver", "RolloutState", "Default"}, {"NextGenerationReplication", "RolloutState", "Default"},
    {"UseImprovedCharacterEvents", "RolloutState", "Default"},
    {"PlayerScriptsUseInputActionSystem", "RolloutState", "Default"},
    {"MapTVRemoteToGamepadKeycodes", "RolloutState", "Default"}, {"UseNewLuauTypeSolver", "RolloutState", "Enabled"},
    {"ValidateEnabledProximityPrompt", "RolloutState", "Default"}, {"FluidForces", "FluidForces", "Default"},
    {"IKControlConstraintSupport", "IKControlConstraintSupport", "Default"},
    {"MeshPartHeadsAndAccessories", "MeshPartHeadsAndAccessories", "Default"},
    {"ModelStreamingBehavior", "ModelStreamingBehavior", "Default"},
    {"ClipsDescendantsSupportsRotation", "RolloutState", "Default"},
    {"PathfindingUseImprovedSearch", "PathfindingUseImprovedSearch", "Default"},
    {"SandboxedInstanceMode", "SandboxedInstanceMode", "Default"},
    {"PlayerCharacterDestroyBehavior", "PlayerCharacterDestroyBehavior", "Default"},
    {"RejectCharacterDeletions", "RejectCharacterDeletions", "Default"},
    {"RenderingCacheOptimizations", "RenderingCacheOptimizationMode", "Default"},
    {"SignalBehavior", "SignalBehavior", "Deferred"}, {"PhysicsSteppingMethod", "PhysicsSteppingMethod", "Default"},
    {"ExpandedTerrain", "RolloutState", "Default"}, {"InputSinkEnabled", "RolloutState", "Default"},
    {"EnableVoiceVolumeControls", "RolloutState", "Default"}, {"AvatarJointUpgrade", "RolloutState", "Default"},
    {"AudioApiByDefault", "RolloutState", "Default"}, {"RtlTextSupport", "RtlTextSupport", "Default"},
    {"CharacterSoundsUseNewApi", "RolloutState", "Default"}, {"VolumetricAudio", "VolumetricAudio", "Automatic"}};

int activeRollouts(lua_State* L) {
    lua_createtable(L, int(std::size(kRollouts)), 0);
    for (int i = 0; const Rollout& rollout : kRollouts) {
        lua_pushstring(L, rollout.name);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int rolloutState(lua_State* L) {
    const std::string name = checkString(L, 2);
    for (const Rollout& rollout : kRollouts)
        if (name == rollout.name) {
            const api::Enum* type = api::findEnum(rollout.type);
            dt::pushEnumItem(L, type, type->byName(rollout.state));
            return 1;
        }
    raiseError(L, "Unknown rolloutName: " + name);
}

// LeakD Env Logger
int setRolloutState(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    rolloutState(L);
    return 0;
}

int noFields(lua_State* L) {
    lua_newtable(L);
    return 1;
}

int noWeight(lua_State* L) {
    lua_pushnumber(L, 0);
    return 1;
}

int resolveModulePath(lua_State* L) { luaL_error(L, "ScriptService:ResolveModulePath is not enabled"); }

}

void openRefusals() {
    registerRefusals(std::make_index_sequence<std::size(kRefusals)>{});
    const auto add = [](const auto& rows, lua_CFunction fn) {
        for (const auto& [cls, methods] : rows) {
            std::istringstream names(methods);
            for (std::string name; names >> name;)
                registerMethod(cls, name.c_str(), fn);
        }
    };
    add(kServers, forServers);
    add(kStudio, forStudio);
    registerMethod("PlaceSettings", "GetActiveRollouts", activeRollouts);
    registerMethod("PlaceSettings", "GetRolloutState", rolloutState);
    registerMethod("PlaceSettings", "SetRolloutState", setRolloutState);
    registerMethod("ControlState", "AddIntField", addNumbers);
    registerMethod("ControlState", "AddNumberField", addNumbers);
    registerMethod("ControlState", "SetField", setField);
    registerMethod("ControlState", "GetState", noFields);
    registerMethod("ControlState", "GetChangedState", noFields);
    registerMethod("ControlState", "GetReplicationWeight", noWeight);
    registerMethod("ScriptService", "ResolveModulePath", resolveModulePath);
}

}

// by LeakD
