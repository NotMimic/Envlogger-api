// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "api/api_db.h"
#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "exec/closures/common.h"

#include "lua.h"
#include "lualib.h"
#include "lstate.h"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace rbx::services {
void pushRenderSteps(lua_State* L, const InstanceRef& runService);
}

namespace rbx::exec::instances {
namespace {

struct ScriptConnection {
    ConnectionRef connection;
};

char kConnectionMetaKey;

ConnectionRef selfConnection(lua_State* L) {
    if (lua_isnone(L, 1))
        luaL_error(L, "missing argument #1 (userdata expected)");
    auto* self = static_cast<ScriptConnection*>(lua_touserdatatagged(L, 1, kTagScriptConnection));
    if (!self)
        luaL_error(L, "invalid argument #1 (userdata expected, got %s)", luaL_typename(L, 1));
    return self->connection;
}

int connectionFire(lua_State* L) {
    ConnectionRef c = selfConnection(L);
    int count = lua_gettop(L) - 1;
    if (!c->funcRef) {
        resumeWaiter(L, c, 2, count);
        return 0;
    }
    const bool succeeded = callHandler(L, c, 2, count);
    if (c->once)
        disconnect(L, c);
    if (!succeeded) {
        lua_State* co = lua_tothread(L, -1);
        if (lua_type(co, -1) == LUA_TSTRING && std::strcmp(lua_tostring(co, -1), "thread is not yieldable") == 0)
            raiseError(L, "thread is not yieldable");
        co->status = LUA_BREAK;
        lua_error(L);
    }
    return 0;
}

// leakd.fr
int resumeLater(lua_State* L) {
    lua_State* co = lua_tothread(L, 1);
    const int count = lua_gettop(L) - 1;
    if (lua_costatus(L, co) != LUA_COSUS)
        return 0;
    lua_rawcheckstack(co, count + 1);
    for (int i = 0; i < count; ++i)
        lua_xpush(L, co, 2 + i);
    envOf(L).scheduler->resume(co, L, count);
    return 0;
}

int connectionDefer(lua_State* L) {
    ConnectionRef c = selfConnection(L);
    int count = lua_gettop(L) - 1;
    Scheduler& scheduler = *envOf(L).scheduler;
    lua_State* co = nullptr;
    if (c->funcRef) {
        co = handlerThread(L, *c);
        lua_rawcheckstack(co, count + 2);
        lua_getref(co, c->funcRef);
    } else {
        if (!c->threadRef)
            return 0;
        co = lua_newthread(L);
        lua_rawcheckstack(co, count + 3);
        lua_pushcfunction(co, resumeLater, nullptr);
        lua_getref(co, c->threadRef);
    }
    for (int i = 0; i < count; ++i)
        lua_xpush(L, co, 2 + i);
    c->ran = true;
    if (c->funcRef && c->id)
        scheduler.deferHandler(co, count, c->id, c->signal);
    else
        scheduler.defer(co, count + (c->funcRef ? 0 : 1));
    return 0;
}

int connectionDisconnect(lua_State* L) {
    ConnectionRef c = selfConnection(L);
    bool was = c->connected;
    disconnect(L, c);
    Env& env = envOf(L);
    if (was && env.log.enabled && !threadInfo(L).internal) {
        suppressCallLog(L);
        log::Event e;
        e.kind = log::Kind::Disconnect;
        e.seq = env.nextSeq++;
        e.callbackId = c->id;
        e.receiver = log::capture(L, 1);
        e.target = "Disconnect";
        logEvent(L, std::move(e));
    }
    return 0;
}

// by Prostone
int connectionDisable(lua_State* L) {
    selfConnection(L)->enabled = false;
    return 0;
}

int connectionEnable(lua_State* L) {
    selfConnection(L)->enabled = true;
    return 0;
}

struct Method {
    const char* key;
    const char* logName;
    lua_CFunction fn;
};
constexpr Method kMethods[] = {
    {"Fire", "Connection:Fire", connectionFire},
    {"Defer", "Connection:Defer", connectionDefer},
    {"Disconnect", "Connection:Disconnect", connectionDisconnect},
    {"Disable", "Connection:Disable", connectionDisable},
    {"Enable", "Connection:Enable", connectionEnable},
};

int connectionIndex(lua_State* L) {
    auto* self = static_cast<ScriptConnection*>(lua_touserdatatagged(L, 1, kTagScriptConnection));
    if (!self)
        luaL_typeerrorL(L, 1, "userdata");
    if (lua_type(L, 2) != LUA_TSTRING) {
        lua_pushnil(L);
        return 1;
    }
    const char* key = lua_tostring(L, 2);
    const Connection& c = *self->connection;
    for (const Method& method : kMethods) {
        if (std::strcmp(key, method.key) == 0) {
            pushApiFunction(L, method.logName, "", method.fn);
            closures::setMark(L, closures::Mark::Executor, -1);
            return 1;
        }
    }
    if (std::strcmp(key, "Enabled") == 0)
        lua_pushboolean(L, c.connected && c.enabled);
    else if (std::strcmp(key, "Function") == 0 && c.funcRef)
        lua_getref(L, c.funcRef);
    else if (std::strcmp(key, "Thread") == 0 && c.threadRef)
        lua_getref(L, c.threadRef);
    else if (std::strcmp(key, "ForeignState") == 0)
        lua_pushboolean(L, c.foreign);
    else if (std::strcmp(key, "LuaConnection") == 0)
        lua_pushboolean(L, true);
    else
        lua_pushnil(L);
    return 1;
}

// made by Prostone - leakd.fr
void pushScriptConnection(lua_State* L, const ConnectionRef& connection) {
    lua_rawcheckstack(L, 4);
    void* memory = lua_newuserdatatagged(L, sizeof(ScriptConnection), kTagScriptConnection);
    new (memory) ScriptConnection{connection};
    ++connection->inspected;
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kConnectionMetaKey);
    lua_setmetatable(L, -2);
}

std::vector<ConnectionRef> newestFirst(const Signal& signal) {
    std::vector<ConnectionRef> list;
    for (auto it = signal.connections.rbegin(); it != signal.connections.rend(); ++it)
        if ((*it)->connected)
            list.push_back(*it);
    return list;
}

int pushConnectionList(lua_State* L, const Signal& signal) {
    std::vector<ConnectionRef> list = newestFirst(signal);
    lua_createtable(L, int(std::min<size_t>(list.size(), 1u << 20)), 0);
    int n = 0;
    for (const ConnectionRef& c : list) {
        pushScriptConnection(L, c);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int getconnections(lua_State* L) {
    return pushConnectionList(L, *signalArg(L, 1, "getconnections"));
}

int getrendersteppedlist(lua_State* L) {
    services::pushRenderSteps(L, service(L, "RunService"));
    return 1;
}

int getconnection(lua_State* L) {
    std::vector<ConnectionRef> list = newestFirst(*signalArg(L, 1, "getconnection"));
    double index = numberArg(L, 2, "getconnection");
    if (!(index >= 1 && index < double(list.size()) + 1))
        return 0;
    pushScriptConnection(L, list[size_t(index) - 1]);
    return 1;
}

// LeakD Env Logger
int firesignal(lua_State* L) {
    SignalRef signal = signalArg(L, 1, "firesignal");
    int count = lua_gettop(L) - 1;
    for (const ConnectionRef& c : newestFirst(*signal)) {
        if (envOf(L).expired())
            break;
        if (!c->connected)
            continue;
        RunningHandler running(c);
        if (!c->funcRef) {
            resumeWaiter(L, c, 2, count);
        } else {
            callHandler(L, c, 2, count);
            lua_pop(L, 1);
            if (c->once)
                disconnect(L, c);
        }
    }
    return 0;
}

const api::Member* eventMember(const Signal& signal) {
    InstanceRef owner = signal.owner.lock();
    const api::Member* member = owner ? owner->cls->findMember(signal.name) : nullptr;
    return member && member->kind == api::MemberKind::Event ? member : nullptr;
}

std::string reflectionType(const api::Param& param, const char* event) {
    std::string name = param.type.name;
    if (!name.empty() && name.back() == '?')
        name.pop_back();
    if (param.type.category == api::TypeCategory::Class)
        return "Instance";
    if (param.type.category == api::TypeCategory::Enum)
        return name;
    if (std::strcmp(event, "Changed") == 0 && std::strcmp(param.name, "property") == 0)
        return "Property";
    return name;
}

int getsignalarguments(lua_State* L) {
    SignalRef signal = signalArg(L, 1, "getsignalarguments");
    const api::Member* event = eventMember(*signal);
    int count = event ? event->paramCount : 0;
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; ++i) {
        lua_pushstring(L, reflectionType(event->params[i], event->name).c_str());
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

// by LeakD
int getsignalargumentsinfo(lua_State* L) {
    SignalRef signal = signalArg(L, 1, "getsignalargumentsinfo");
    const api::Member* event = eventMember(*signal);
    int count = event ? event->paramCount : 0;
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; ++i) {
        lua_createtable(L, 0, 2);
        lua_pushstring(L, event->params[i].name);
        lua_setfield(L, -2, "Name");
        lua_pushstring(L, reflectionType(event->params[i], event->name).c_str());
        lua_setfield(L, -2, "Type");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

int replicatesignal(lua_State* L) {
    SignalRef signal = signalArg(L, 1, "replicatesignal");
    const api::Member* event = eventMember(*signal);
    int given = lua_gettop(L) - 1;
    if (event && given < event->paramCount)
        raiseError(L, "Argument " + std::to_string(given + 2) + " expected");
    return 0;
}

constexpr std::string_view kReplicated =
    "MarketplaceService.RefreshBulkPurchaseRequested RemoteEvent.OnRemoteServerEvent "
    "VehicleSeat.RemoteCreateSeatWeld Chat.ClientToServerReportUnfilteredSignal UnreliableRemoteEvent.OnServerEvent "
    "MarketplaceService.PromptNativePurchaseRequestedWithLocalPlayer MarketplaceService.ConfirmPlayerMembership "
    "VersionControlService.ScriptStopEdit RuntimeContentService.RuntimeContentShare GuiButton.MouseButton1Up "
    "RemoteEvent.OnServerEvent VoiceChatService.RelayCandidatesGathered Humanoid.ServerResetCharacter "
    "UnreliableRemoteEvent.OnRemoteServerEvent MarketplaceService.PromptPurchaseFinished "
    "MarketplaceService.PromptSubscriptionPurchaseFinished MarketplaceService.MockPurchaseRobloxSubscription "
    "MarketplaceService.PromptProductPurchaseFinished MarketplaceService.PromptPremiumPurchaseFinished "
    "SkateboardPlatform.RemoteDestroyMotor6D MarketplaceService.MockConfirmUserSubscriptionPurchase "
    "Animator.OnStreamingUpdated2 MarketplaceService.ConfirmUserSubscriptionPurchase "
    "MarketplaceService.PromptBundlePurchaseFinished VersionControlService.ScriptBatchCommit "
    "MarketplaceService.MockPurchasePremium MarketplaceService.PromptThirdPartyPurchaseRequested "
    "AvatarEditorService.NotifyBustAvatarFetchCache MarketplaceService.PromptNativePurchaseRequested "
    "ClickDetector.MouseActionReplicated Player.SimulationRadiusChanged "
    "MarketplaceService.ServerPurchaseVerification Handles.MouseButton1Down "
    "MarketplaceService.PromptPurchaseRequested MarketplaceService.PromptProductPurchaseRequested "
    "MarketplaceService.PromptGamePassPurchaseRequested Player.RequestStreamingPin "
    "MarketplaceService.PromptBundlePurchaseRequested MarketplaceService.ClientPurchaseSuccess "
    "MarketplaceService.PromptGamePassPurchaseFinished Player.PlayerChatTranslationSettingsLocaleSetFromLua "
    "VoiceChatService.ClientRetryJoinWithConfig MarketplaceService.UserSubscriptionStatusChanged "
    "MarketplaceService.PromptRobloxSubscriptionPurchaseFinished Seat.RemoteDestroySeatWeld Handles.MouseDrag "
    "MarketplaceService.GamePassFreeTrialRedeemed MarketplaceService.RobuxTransferCompleted "
    "Platform.RemoteDestroyMotor6D AvatarSettings.DiscardRequested VoiceChatService.SubscriptionHandshakeAcked "
    "Player.ScriptSecurityError MarketplaceService.ConfirmPlayerHasRobloxSubscription "
    "MarketplaceService.PromptBulkPurchaseFinished RuntimeContentService.RuntimeContentQuery Player.StatsAvailable "
    "MarketplaceService.PrepareCollectiblesPurchaseRequested "
    "MarketplaceService.PromptCollectibleBundlePurchaseRequested Sound.playbackActionSync "
    "CommerceService.PromptCommerceProductPurchaseFinished VersionControlService.RequestAllEditorsSignal "
    "AdService.CampaignEligibilityResponseSuccessSignalFromClient Tool.Deactivated CommerceService.FetchReceipt "
    "GenerationService.RequestGenerationReplication Tool.Activated SocialService.PlayerPartyDataChanged "
    "ArcHandles.MouseEnter Player.PlayerExperienceSettingsLocaleSetFromLua "
    "MarketplaceService.LuaDialogCallbackSignal Humanoid.ServerBreakJoints Players.RequestCloudEditKick "
    "VoiceChatService.PublishingHandshakeInitiated AvatarSettings.RefreshPluginState "
    "Players.RequestCloudEditShutdown Players.TeamCreateServerMessage Platform.RemoteCreateMotor6D "
    "Players.CloudEditApplyEditsMessage VersionControlService.ScriptStartEdit SkateboardPlatform.RemoteCreateMotor6D "
    "Seat.RemoteCreateSeatWeld ArcHandles.MouseButton1Up VehicleSeat.RemoteDestroySeatWeld Humanoid.ServerEquipTool "
    "Humanoid.ApplyDescriptionFinished Animator.OnCombinedUpdate Animator.StreamSyncRequest "
    "Animator.OnGraphParameterUpdate DragDetector.DragStartReplicate GuiButton.MouseButton2Click "
    "DragDetector.DragContinueReplicate AdService.CampaignEligibilityResponseFailureSignalFromClient "
    "DragDetector.DragEndReplicate ProximityPrompt.TriggeredActionReplicated Player.NotifyStreamingUnpinned "
    "ProximityPrompt.TriggerEndedActionReplicated ProximityPrompt.ButtonHoldBeganActionReplicated "
    "ProximityPrompt.ButtonHoldEndedActionReplicated TestService.ServerCollectConditionalResult "
    "TeleportService.TeleportInitFailedInternal TeleportService.TeleportInProgress "
    "AvatarCreationService.RequestAvatarModel AvatarCreationService.RequestAvatarPreviewUrl "
    "AvatarCreationService.ReplicateAvatarGenerationImageIdWithErrorType ExperienceAuthService.ScopeCheckResult "
    "Player.Kill LogService.RequestScriptExecutionSignal LogService.RequestServerOutputSignal "
    "GuiButton.MouseButton2Down LogService.RequestServerHttpResultSignal LogService.RequestHttpResultApprovedSignal "
    "LogService.RequestSettingsChange RemoteFunction.RemoteOnInvokeServer RemoteFunction.RemoteOnInvokeClient "
    "GuiObject.MouseWheelForward RemoteFunction.RemoteOnInvokeSuccess RemoteFunction.RemoteOnInvokeError "
    "Sound.TimePositionUpdatedFromClient Sound.PlayingUpdatedFromClient SoundService.RequestSttPlatformToken "
    "ScriptProfilerService.OnNewData Chat.ServerToClientUnderOver13FilteredResponseSignal "
    "Chat.ClientToServerFilterMessageSignalV2 TextChatService.ClientToServerUniverseChatMessageSignalV1 "
    "TextChatService.ClientToServerUniverseChatMessageSignalV2 "
    "TextChatService.ClientToServerChatableUserCountRequestSignal TextChatService.ClientToServerChatIsLoadedSignal "
    "Chat.ReconcileCommunicationAccessSignal Chat.ModerationModeEnabledChanged "
    "TextChatService.OnUserChatSettingUpdateServer TextChatService.ServerToClientMessageReplicateSignal "
    "TextChatService.ClientToServerMessageReplicateSignalV2 TextChatService.ClientToServerMessageReplicateSignalV3 "
    "TextChatService.ClientToServerMessageReplicateSignalV4 FriendService.RemoteFriendStatusSignal "
    "VoiceChatService.VoiceChatPlayerMuteStateChangedClientToServer FriendService.RemoteFriendEventSignal "
    "HopperBin.ReplicatedSelected BasePart.NetworkOwnerChanged Player.RemoteFriendRequestSignal "
    "Player.SetShutdownMessage Player.RemoteInsert Player.CloudEditSelectionChanged Player.OnTeleportInternal "
    "Player.OverrideStreamRadii LocalizationService.TextScraperClientMessageWithPlayerSignal "
    "SocialService.GameInvitePromptClosed Players.PromptGameServerReportEnrichment Player.ClientLoaded "
    "Players.PromptReportServerEnrichmentAndScan Player.JoinAdFinished "
    "Players.PromptGameServerTargetedChatReportEnrichment Players.PromptGameServerAvatarReportEnrichment "
    "ArcHandles.MouseLeave ArcHandles.MouseDrag ArcHandles.MouseButton1Down GuiObject.MouseEnter "
    "GuiObject.MouseLeave GuiObject.MouseMoved GuiObject.MouseWheelBackward GuiObject.DragStopped "
    "GuiObject.DragBegin GuiButton.MouseButton1Click VoiceChatService.SubscriberAudioQualitySample "
    "GuiButton.MouseButton1Down GuiButton.MouseButton2Up Handles.MouseEnter Handles.MouseLeave "
    "Handles.MouseButton1Up AdGui.AdEvent AdService.rewardedVideoAdResultClientToServer "
    "AvatarChatService.RefreshClientFeatures VoiceChatService.VoiceChatClientVoiceCapability "
    "VoiceChatService.ClientRetryJoin VoiceChatService.VoiceChatClientVoiceCapabilityWithConfig "
    "VoiceChatService.UpdateTurnAuthInfoRequest VoiceChatService.ACSCleanup VoiceChatService.PublishStateChange "
    "VoiceChatService.SubscribeStateChange VoiceChatService.SubscriptionFeedStarted "
    "AssetService.AudioMetadataRequest PlayerHydrationService.PlayerHydration "
    "ScriptProfilerService.SetProfilingState ScriptProfilerService.RequestData HeapProfilerService.OnNewData "
    "HeapProfilerService.RequestData CaptureService.RequestCaptureAndMetadataSignature "
    "SocialService.ShareSheetClosed Player.RequestStreamingPinByUniqueId Player.UnpinStreaming "
    "Player.SendCameraFrustum Player.NotifyAgeCheckPassedReplicated VideoService.PlaybackReport "
    "PlatformLibraries.RemoteRequireRequest LodDataService.RequestTranscoderStatusTracking ";

// Discord: prostone_hel - leakd.fr
template <class Found>
bool eachReplicated(Found found) {
    for (std::string_view left = kReplicated; !left.empty();) {
        const std::string_view entry = left.substr(0, left.find(' '));
        left.remove_prefix(entry.size() + 1);
        const size_t dot = entry.find('.');
        if (found(entry.substr(0, dot), entry.substr(dot + 1)))
            return true;
    }
    return false;
}

int cansignalreplicate(lua_State* L) {
    SignalRef signal = signalArg(L, 1, "cansignalreplicate");
    InstanceRef owner = signal->owner.lock();
    lua_pushboolean(L, owner && eachReplicated([&](std::string_view cls, std::string_view event) { return event == signal->name && owner->isA(cls); }));
    return 1;
}

int getsignalwhitelist(lua_State* L) {
    lua_newtable(L);
    int n = 0;
    eachReplicated([&](std::string_view cls, std::string_view event) {
        lua_createtable(L, 0, 2);
        lua_pushlstring(L, event.data(), event.size());
        lua_setfield(L, -2, "Event");
        lua_pushlstring(L, cls.data(), cls.size());
        lua_setfield(L, -2, "Parent");
        lua_rawseti(L, -2, ++n);
        return false;
    });
    return 1;
}

constexpr int kHeartbeatListeners = 34;

void connectEngineListeners(lua_State* L) {
    SignalRef heartbeat = instanceSignal(service(L, "RunService"), "Heartbeat");
    for (int i = 0; i < kHeartbeatListeners; ++i) {
        auto connection = std::make_shared<Connection>();
        connection->signal = heartbeat;
        connection->foreign = true;
        heartbeat->connections.push_back(connection);
    }
}

// by LeakD - leakd.fr
void open(Env& env) {
    lua_State* L = env.L;
    connectEngineListeners(L);
    lua_createtable(L, 0, 3);
    lua_pushcfunction(L, connectionIndex, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushliteral(L, "ConnectionObject");
    lua_setfield(L, -2, "__type");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kConnectionMetaKey);
    lua_setuserdatadtor(L, kTagScriptConnection, [](lua_State*, void* p) {
        auto* self = static_cast<ScriptConnection*>(p);
        --self->connection->inspected;
        releaseHandler(*self->connection);
        self->~ScriptConnection();
    });
    for (const Method& method : kMethods) {
        pushApiFunction(L, method.logName, "", method.fn);
        lua_pop(L, 1);
    }
    defineGlobal(env, "getconnections", getconnections);
    defineGlobal(env, "getconnection", getconnection);
    defineGlobal(env, "firesignal", firesignal);
    defineGlobal(env, "replicatesignal", replicatesignal);
    defineGlobal(env, "cansignalreplicate", cansignalreplicate);
    defineGlobal(env, "getsignalarguments", getsignalarguments);
    defineGlobal(env, "getsignalargumentsinfo", getsignalargumentsinfo);
    defineGlobal(env, "getsignalwhitelist", getsignalwhitelist);
    defineGlobal(env, "getrendersteppedlist", getrendersteppedlist);
}

const Module kModule{open};

}
}
