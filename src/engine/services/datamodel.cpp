// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/client_values.h"
#include "engine/services/common.h"
#include "engine/services/media.h"
#include "engine/services/session.h"

#include <cstring>

namespace rbx::services {

void applyServiceValues(Env& env);
Guard guardOf(const api::Class& cls);
void fillService(Env& env, const InstanceRef& service);

namespace {

struct Child {
    const char* className;
    const char* name;
    Guard guard = Guard::None;
};
constexpr Guard kPlugin = Guard::Plugin, kScript = Guard::RobloxScript, kEngine = Guard::RobloxEngine,
                kUnlisted = Guard::Unlisted;
constexpr Child kGameChildren[] = {
    {"Workspace", "Workspace"}, {"RunService", "Run Service"}, {"GuiService", "GuiService"}, {"Stats", "Stats"},
    {"TimerService", "TimerService"}, {"SoundService", "SoundService"}, {"VideoCaptureService", "VideoCaptureService"},
    {"NonReplicatedCSGDictionaryService", "NonReplicatedCSGDictionaryService", kEngine},
    {"CSGDictionaryService", "CSGDictionaryService", kEngine}, {"LogService", "LogService"},
    {"MicroProfilerService", "MicroProfilerService"}, {"ContentProvider", "ContentProvider"},
    {"KeyframeSequenceProvider", "KeyframeSequenceProvider"}, {"AnimationClipProvider", "AnimationClipProvider"},
    {"Chat", "Chat"}, {"MarketplaceService", "MarketplaceService"}, {"Players", "Players"}, {"PointsService", "PointsService"},
    {"NotificationService", "NotificationService"}, {"ReplicatedFirst", "ReplicatedFirst"},
    {"HttpRbxApiService", "HttpRbxApiService"}, {"TweenService", "TweenService"}, {"MaterialService", "MaterialService"},
    {"TextChatService", "TextChatService"}, {"TextService", "TextService"},
    {"PlayerEmulatorService", "PlayerEmulatorService", kScript}, {"CorePackages", "CorePackages", kScript},
    {"StudioData", "StudioData", kScript}, {"SharedTableRegistry", "SharedTableRegistry"}, {"StarterPlayer", "StarterPlayer"},
    {"StarterPack", "StarterPack"}, {"StarterGui", "StarterGui"}, {"CoreGui", "CoreGui", kPlugin},
    {"LocalizationService", "LocalizationService"}, {"CloudLocalizationTable", "LocalizationTable", kEngine},
    {"PolicyService", "PolicyService"}, {"TeleportService", "Teleport Service"}, {"JointsService", "JointsService"},
    {"CollectionService", "CollectionService"}, {"PhysicsService", "PhysicsService"}, {"BadgeService", "BadgeService"},
    {"FriendService", "FriendService"}, {"InsertService", "InsertService"}, {"GamePassService", "GamePassService"},
    {"Debris", "Debris"}, {"CookiesService", "CookiesService"}, {"Selection", "Selection"},
    {"UserInputService", "UserInputService"}, {"KeyboardService", "KeyboardService"}, {"MouseService", "MouseService"},
    {"VRService", "VRService"}, {"ContextActionService", "ContextActionService"}, {"ScriptService", "ScriptService"},
    {"AssetService", "AssetService"}, {"RuntimeContentService", "RuntimeContentService", kEngine},
    {"TouchInputService", "TouchInputService"}, {"BrowserService", "BrowserService"}, {"CaptureService", "CaptureService"},
    {"AppStorageService", "AppStorageService", kScript}, {"AnalyticsService", "AnalyticsService"},
    {"HeatmapService", "HeatmapService", kScript}, {"AvatarSettings", "AvatarSettings", kScript},
    {"SlimContentProvider", "SlimContentProvider"},
    {"SlimAnimationReplicationService", "SlimAnimationReplicationService", kEngine},
    {"SlimReplicationService", "SlimReplicationService", kEngine}, {"LodDataService", "Instance", kEngine},
    {"Packages", "Packages"}, {"HarmonyService", "HarmonyService", kEngine}, {"GuidRegistryService", "GuidRegistryService"},
    {"ScriptContext", "Script Context"}, {"RbxAnalyticsService", "RbxAnalyticsService", kScript},
    {"TelemetryService", "TelemetryService", kScript}, {"HttpService", "HttpService"}, {"Lighting", "Lighting"},
    {"ThirdPartyUserService", "ThirdPartyUserService", kScript}, {"PlatformFriendsService", "PlatformFriendsService", kScript},
    {"PlatformCloudStorageService", "PlatformCloudStorageService", kScript}, {"VideoService", "VideoService"},
    {"GenericChallengeService", "GenericChallengeService"}, {"ScriptRegistrationService", "ScriptRegistrationService", kScript},
    {"RuntimeScriptService", "RuntimeScriptService", kScript}, {"RobloxReplicatedStorage", "RobloxReplicatedStorage", kScript},
    {"MessageBusService", "MessageBusService", kScript}, {"MemStorageService", "MemStorageService"},
    {"IXPService", "IXPService", kScript}, {"ChangeHistoryService", "ChangeHistoryService"},
    {"EventIngestService", "EventIngestService", kScript}, {"GamepadService", "GamepadService"},
    {"ExperienceService", "ExperienceService", kScript}, {"HapticService", "HapticService"},
    {"ExperienceStateCaptureService", "ExperienceStateCaptureService", kScript},
    {"AppUpdateService", "AppUpdateService", kScript}, {"DeferredAssetManagerService", "DeferredAssetManagerService", kScript},
    {"SessionService", "SessionService", kScript}, {"LinkingService", "LinkingService", kScript},
    {"StylingService", "StylingService"}, {"UIDragDetectorService", "UIDragDetectorService"},
    {"TextBoxService", "TextBoxService"}, {"MeshContentProvider", "MeshContentProvider"},
    {"SolidModelContentProvider", "SolidModelContentProvider"}, {"HSRDataContentProvider", "HSRDataContentProvider"},
    {"EditableService", "EditableService", kEngine}, {"VideoScreenCaptureService", "VideoScreenCaptureService"},
    {"", "FilteredSelection"}, {"", "FilteredSelection"}, {"", "FilteredSelection"}, {"", "FilteredSelection"},
    {"ControllerService", "ControllerService"}, {"AppLifecycleObserverService", "AppLifecycleObserverService", kScript},
    {"WebViewService", "WebViewService", kScript}, {"FacialAgeEstimationService", "FacialAgeEstimationService", kScript},
    {"NetworkClient", "NetworkClient"}, {"VoiceChatService", "VoiceChatService"}, {"Visit", "Visit"},
    {"PlayerHydrationService", "PlayerHydrationService", kEngine}, {"TraceRouteService", "TraceRouteService"},
    {"PermissionsService", "PermissionsService"}, {"PlaceSettings", "PlaceSettings", kUnlisted}, {"Teams", "Teams"},
    {"FeatureRestrictionManager", "FeatureRestrictionManager"}, {"ExperienceAuthService", "ExperienceAuthService", kScript},
    {"CommerceService", "CommerceService"}, {"RecommendationService", "RecommendationService"},
    {"ReplicatedStorage", "ReplicatedStorage"}, {"TestService", "TestService"}, {"AdService", "AdService"},
    {"SocialService", "SocialService"}, {"PlatformLibraries", "PlatformLibraries", kScript},
    {"SafetyService", "SafetyService", kScript}, {"ProximityPromptService", "ProximityPromptService"},
    {"AvatarChatService", "AvatarChatService", kScript}, {"AvatarCreationService", "AvatarCreationService"},
    {"AvatarEditorService", "AvatarEditorService"}, {"GenerationService", "GenerationService"},
    {"RobloxServerStorage", "RobloxServerStorage", kScript}, {"ScriptProfilerService", "ScriptProfilerService"},
    {"HeapProfilerService", "HeapProfilerService"}, {"ModerationService", "ModerationService"},
    {"AudioFocusService", "AudioFocusService", kScript}, {"PinShortcutService", "PinShortcutService", kScript},
    {"FaceAnimatorService", "FaceAnimatorService", kScript}, {"UserService", "UserService"}, {"GroupService", "GroupService"},
    {"CreatorStoreService", "CreatorStoreService"}, {"CloudClientService", "CloudClientService", kScript},
    {"RtMessagingService", "RtMessagingService", kScript}, {"ExperienceNotificationService", "ExperienceNotificationService"},
    {"AchievementService", "AchievementService", kScript}, {"PathfindingService", "Instance"}, {"", "FilteredSelection"},
    {"SpawnerService", "SpawnerService"}, {"TemporaryCageMeshProvider", "TemporaryCageMeshProvider", kEngine},
    {"VoiceChatInternal", "VoiceChatInternal"}, {"VirtualUser", "Instance"}};

// leakd.fr
const char* serviceName(const char* className) {
    for (const Child& child : kGameChildren)
        if (!std::strcmp(child.className, className))
            return child.name;
    if (!std::strcmp(className, "AnimationFromVideoCreatorService"))
        return "Instance";
    return className;
}

const api::Class& filteredSelectionClass() {
    static const api::Class cls{"", api::findClass("Instance"), api::kNotCreatable, nullptr, 0};
    return cls;
}

struct SettingsState {
    InstanceRef settings, userSettings;
};

void parentLockedSetter(lua_State* L, const InstanceRef& inst, int value) {
    if (lua_isnil(L, value)) {
        const InstanceRef parent = inst->parent.lock();
        raiseError(L, "The Parent property of " + inst->name + " is locked, current parent: " + (parent ? parent->name : "NULL") + ", new parent NULL");
    }
    raiseError(L, std::string("Cannot change Parent of type ") + inst->cls->name);
}

InstanceRef addService(Env& env, const api::Class& cls, const char* name, Guard guard = Guard::None) {
    InstanceRef service = createInstance(env, cls);
    service->builtIn = true;
    service->name = name;
    service->guard = guard != Guard::None ? guard : guardOf(cls);
    setParent(nullptr, service, env.game);
    service->parentLocked = true;
    registerProperty(cls.name, "Parent", nullptr, parentLockedSetter);
    return service;
}

void prop(const InstanceRef& inst, const char* name, Variant value) {
    inst->properties[name] = std::move(value);
}

Color3 rgb(int r, int g, int b) {
    return {float(r) / 255.0f, float(g) / 255.0f, float(b) / 255.0f};
}

// by Prostone
CFrame at(float x, float y, float z) {
    CFrame cf;
    cf.position = {x, y, z};
    return cf;
}

InstanceRef part(Env& env, const InstanceRef& parent, const char* cls, const char* name, Vector3 size, CFrame cf, Color3 color,
    int brickColor) {
    InstanceRef p = make(env, parent, cls, name);
    prop(p, "Size", size);
    prop(p, "CFrame", cf);
    prop(p, "Color", color);
    prop(p, "BrickColor", BrickColor{uint16_t(brickColor)});
    prop(p, "Anchored", true);
    return p;
}

void smooth(const InstanceRef& part) {
    for (const char* face : {"TopSurface", "BottomSurface"})
        prop(part, face, enumValue("SurfaceType", "Smooth"));
}

void buildWorkspace(Env& env, const InstanceRef& workspace, const InstanceRef& player) {
    InstanceRef camera = make(env, workspace, "Camera");
    CFrame view = at(4.491562f, 7.733263f, 14.51845f);
    view.r = {1, 0, 0, 0, 0.9659258f, 0.258819f, 0, -0.258819f, 0.9659258f};
    prop(camera, "CFrame", view);
    prop(camera, "Focus", at(4.491562f, 4.498025f, 2.44438f));
    prop(camera, "CameraType", enumValue("CameraType", "Custom"));
    prop(camera, "FieldOfView", 70.0);
    prop(camera, "NearPlaneZ", double(-0.1f));
    prop(camera, "ViewportSize", Vector2{1920, 1009});

    InstanceRef terrain = make(env, workspace, "Terrain");
    terrain->parentLocked = true;
    prop(terrain, "WaterColor", rgb(12, 84, 92));
    prop(terrain, "Decoration", true);

    InstanceRef model = buildCharacter(env, player, workspace);
    InstanceRef humanoid = model->findFirstChildOfClass("Humanoid");
    prop(camera, "CameraSubject", InstanceRef(humanoid));
    prop(player, "Character", InstanceRef(model));

    InstanceRef baseplate = part(env, workspace, "Part", "Baseplate", {2048, 16, 2048}, at(0, -8, 0), rgb(52, 142, 64), 309);
    prop(baseplate, "Locked", true);
    smooth(baseplate);
    make(env, baseplate, "Texture");
    InstanceRef spawn = part(env, workspace, "SpawnLocation", "SpawnLocation", {12, 1, 12}, at(0, -1.5f, 0), rgb(163, 162, 165), 194);
    smooth(spawn);
    prop(spawn, "Transparency", 1.0);
    prop(spawn, "Neutral", true);
    prop(spawn, "TeamColor", BrickColor{194});
    prop(spawn, "Duration", 0.0);
    make(env, spawn, "Decal");

// made by Prostone - leakd.fr
    prop(workspace, "CurrentCamera", InstanceRef(camera));
    prop(workspace, "Terrain", InstanceRef(terrain));
    prop(workspace, "Gravity", double(196.2f));
    prop(workspace, "FallenPartsDestroyHeight", -500.0);
    prop(workspace, "FilteringEnabled", true);
    prop(workspace, "StreamingEnabled", true);
    prop(workspace, "StreamingMinRadius", 64.0);
    prop(workspace, "StreamingTargetRadius", 1024.0);
    prop(workspace, "StreamOutBehavior", enumValue("StreamOutBehavior", "Opportunistic"));
    prop(workspace, "StreamingIntegrityMode", enumValue("StreamingIntegrityMode", "PauseOutsideLoadedArea"));
}

InstanceRef buildPlayer(Env& env, const InstanceRef& players) {
    const PlayerConfig& config = env.config.player;
    InstanceRef player = make(env, players, "Player", config.name.c_str());
    playerProperties(env, player, config);

    buildTree(env, make(env, player, "PlayerScripts"), kPlayerScripts);
    make(env, player, "PlayerGui");
    make(env, player, "StarterGear");
    make(env, player, "Backpack");

    prop(players, "LocalPlayer", InstanceRef(player));
    return player;
}

void buildStarterPlayer(Env& env, const InstanceRef& starter) {
    buildTree(env, make(env, starter, "StarterPlayerScripts"), kPlayerScripts);
    make(env, starter, "StarterCharacterScripts");
    prop(starter, "CameraMaxZoomDistance", 128.0);
    prop(starter, "CameraMinZoomDistance", 0.5);
    prop(starter, "CharacterWalkSpeed", 16.0);
    prop(starter, "CharacterJumpPower", 50.0);
    prop(starter, "CharacterJumpHeight", double(7.2f));
    prop(starter, "CharacterMaxSlopeAngle", 89.0);
    prop(starter, "CharacterBreakJointsOnDeath", true);
}

void buildTextChat(Env& env, const InstanceRef& chat) {
    buildTree(env, chat, kTextChat);
    prop(chat, "ChatVersion", enumValue("ChatVersion", "TextChatService"));
    prop(chat, "ChatTranslationEnabled", false);
    std::vector<InstanceRef> all;
    chat->collectDescendants(all);
    static constexpr const char* kAliases[][3] = {{"RBXClearCommand", "/clear", "/cls"}, {"RBXConsoleCommand", "/console", ""},
        {"RBXEmoteCommand", "/emote", "/e"}, {"RBXHelpCommand", "/help", "/?"}, {"RBXMuteCommand", "/mute", "/m"}, {"RBXTeamCommand", "/team", "/t"},
        {"RBXUnmuteCommand", "/unmute", "/um"}, {"RBXVersionCommand", "/version", "/v"}, {"RBXWhisperCommand", "/whisper", "/w"}};
    for (const InstanceRef& source : all) {
        if (source->isA("TextSource"))
            prop(source, "UserId", double(env.config.player.userId));
        for (const auto& [name, primary, secondary] : kAliases)
            if (source->name == name) {
                prop(source, "PrimaryAlias", std::string(primary));
                prop(source, "SecondaryAlias", std::string(secondary));
            }
    }
}

// LeakD Env Logger
void buildLighting(Env& env, const InstanceRef& lighting) {
    prop(lighting, "Ambient", rgb(70, 70, 70));
    prop(lighting, "OutdoorAmbient", rgb(70, 70, 70));
    prop(lighting, "Brightness", 3.0);
    prop(lighting, "ClockTime", 14.5);
    prop(lighting, "TimeOfDay", std::string("14:30:00"));
    prop(lighting, "ShadowSoftness", double(0.2f));
    prop(lighting, "EnvironmentDiffuseScale", 1.0);
    prop(lighting, "EnvironmentSpecularScale", 1.0);
    prop(lighting, "GlobalShadows", true);
    prop(lighting, "FogColor", rgb(192, 192, 192));
    prop(lighting, "FogEnd", 100000.0);
    buildTree(env, lighting, kLighting);
}

void buildPlatform(Env& env, const InstanceRef& input) {
    const std::string& platform = env.config.platform;
    bool touch = platform == "IOS" || platform == "Android";
    bool console = platform == "XBoxOne" || platform == "PS4" || platform == "PS5";
    bool desktop = !touch && !console;
    prop(input, "TouchEnabled", touch);
    prop(input, "KeyboardEnabled", desktop);
    prop(input, "MouseEnabled", desktop);
    prop(input, "GamepadEnabled", console);
    prop(input, "MouseIconEnabled", true);
    prop(input, "MouseDeltaSensitivity", 1.0);
    prop(input, "PreferredInput",
        enumValue("PreferredInput", touch ? "Touch" : console ? "Gamepad" : "KeyboardAndMouse"));
}

}

void playerProperties(Env& env, const InstanceRef& player, const PlayerConfig& config) {
    prop(player, "UserId", double(config.userId));
    prop(player, "DisplayName", config.displayName);
    prop(player, "AccountAge", double(config.accountAge));
    if (Variant membership = enumValue("MembershipType", config.membershipType.c_str()); membership.index() != 0)
        prop(player, "MembershipType", membership);
    prop(player, "CharacterAppearanceId", double(config.userId));
    prop(player, "CharacterAppearance",
        "https://api.roblox.com/v1.1/avatar-fetch/?placeId=" + std::to_string(env.config.placeId) +
            "&userId=" + std::to_string(config.userId));
    prop(player, "CanLoadCharacterAppearance", true);
    prop(player, "CameraMaxZoomDistance", 128.0);
    prop(player, "CameraMinZoomDistance", 0.5);
    prop(player, "HealthDisplayDistance", 100.0);
    prop(player, "NameDisplayDistance", 100.0);
    prop(player, "LocaleId", std::string("en-us"));
    prop(player, "TeamColor", BrickColor{1});
    prop(player, "Neutral", true);
    prop(player, "AutoJumpEnabled", true);
    prop(player, "DevEnableMouseLock", true);
    prop(player, "AgeChecked", enumValue("AgeCheckStatus", "Checked"));
    prop(player, "DeviceTrustLevel", enumValue("PlayerDeviceTrustLevel", "Unknown"));
    prop(player, "Presence", enumValue("PlayerPresence", "Connected"));
    prop(player, "ChatMode", enumValue("ChatMode", "TextAndMenu"));
    prop(player, "ThirdPartyTextChatRestrictionStatus", enumValue("ChatRestrictionStatus", "NotRestricted"));
    prop(player, "MaximumSimulationRadius", 992.0);
    prop(player, "SimulationRadius", 992.0);
}

// by LeakD
InstanceRef getService(Env& env, std::string_view className) {
    if (!env.game)
        return nullptr;
    if (InstanceRef found = env.game->findFirstChildOfClass(className))
        return found;
    const api::Class* cls = api::findClass(className);
    if (!cls || !(cls->flags & api::kService))
        return nullptr;
    InstanceRef service = addService(env, *cls, serviceName(cls->name));
    fillService(env, service);
    return service;
}

void initialiseInstance(Env& env, const InstanceRef& inst) {
    if (inst->isA("AnimationController"))
        make(env, inst, "Animator");
    if (inst->isA("GetTextBoundsParams"))
        inst->parentLocked = true;
    inst->guard = guardOf(*inst->cls);
}

InstanceRef settingsObject(Env& env) {
    SettingsState& state = stateOf<SettingsState>(env.game);
    if (!state.settings) {
        state.settings = createInstance(env, "GlobalSettings");
        state.settings->builtIn = true;
        state.settings->name = "Global Settings";
        for (const auto& [cls, name] : {std::pair{"RenderSettings", "Rendering"}, {"NetworkSettings", "Network"}, {"PhysicsSettings", "Physics"},
                 {"DebugSettings", "Diagnostics"}, {"GameSettings", "Game Options"}, {"LuaSettings", "Lua"}, {"TaskScheduler", "Task Scheduler"}})
            make(env, state.settings, cls, name)->builtIn = true;
    }
    return state.settings;
}

InstanceRef userSettingsObject(Env& env) {
    SettingsState& state = stateOf<SettingsState>(env.game);
    if (!state.userSettings) {
        state.userSettings = createInstance(env, "UserSettings");
        state.userSettings->builtIn = true;
        state.userSettings->name = "GlobalBasicSettings";
        fillUserGameSettings(make(env, state.userSettings, "UserGameSettings", "GameSettings"));
    }
    return state.userSettings;
}

// Discord: prostone_hel - leakd.fr
}

namespace rbx {

void openDataModel(Env& env) {
    using namespace services;
    env.game = createInstance(env, "DataModel");
    env.game->name = "Ugc";
    env.game->builtIn = true;
    env.game->parentLocked = true;

    for (const Child& child : kGameChildren) {
        if (!*child.className)
            addService(env, filteredSelectionClass(), child.name);
        else if (const api::Class* cls = api::findClass(child.className))
            addService(env, *cls, child.name, child.guard);
    }
    InstanceRef workspace = getService(env, "Workspace");
    InstanceRef players = getService(env, "Players");
    InstanceRef lighting = getService(env, "Lighting");

    const Config& config = env.config;
    prop(env.game, "PlaceId", double(config.placeId));
    prop(env.game, "GameId", double(config.gameId));
    prop(env.game, "JobId", config.jobId);
    prop(env.game, "PlaceVersion", double(config.placeVersion));
    prop(env.game, "CreatorId", double(config.creatorId));
    prop(env.game, "CreatorType", enumValue("CreatorType", config.creatorType == "Group" ? "Group" : "User"));
    prop(env.game, "Workspace", InstanceRef(workspace));
    prop(workspace, "WorldPivot", CFrame{});
    prop(env.game, "lighting", InstanceRef(lighting));
    registerProperty("DataModel", "RunService",
        [](lua_State* L, const InstanceRef&) { pushInstance(L, getService(envOf(L), "RunService")); }, nullptr);

    prop(players, "MaxPlayers", 50.0);
    prop(players, "PreferredPlayers", 50.0);
    prop(players, "BanningEnabled", true);
    prop(players, "RespawnTime", 3.0);
    prop(players, "CharacterAutoLoads", true);
    prop(players, "NumPlayers", 1.0);
    InstanceRef player = buildPlayer(env, players);
    buildWorkspace(env, workspace, player);
    applyClientCharacter(character(env));
    buildLighting(env, lighting);
    buildStarterPlayer(env, getService(env, "StarterPlayer"));
    buildTextChat(env, getService(env, "TextChatService"));
    buildPlatform(env, getService(env, "UserInputService"));
    buildTree(env, getService(env, "CoreGui"), kCoreGui);
    InstanceRef replicated = getService(env, "RobloxReplicatedStorage");
    buildTree(env, replicated, kRobloxReplicatedStorage);
    prop(replicated->findFirstChild("LeaderstatsOrder"), "Value", std::string("[]"));
    prop(replicated->findFirstChild("DeathType"), "Value", std::string("Classic"));
    for (const ServiceContent* held = kServiceContents; held->className; ++held)
        buildTree(env, getService(env, held->className), held->tree);
    for (const InstanceRef& script : getService(env, "ScriptContext")->children)
        script->guard = Guard::RobloxScript;

// by LeakD - leakd.fr
    InstanceRef localization = getService(env, "LocalizationService");
    prop(localization, "RobloxLocaleId", std::string("en-us"));
    prop(localization, "SystemLocaleId", config.systemLocale);
    buildTree(env, getService(env, "Stats"), kStats);
    prop(getService(env, "Stats"), "MemoryTrackingEnabled", false);
    applyServiceValues(env);
    getService(env, "SpawnerService")->archivable = false;
    buildClientDeeper(env);
    openSession(env);
}

}
