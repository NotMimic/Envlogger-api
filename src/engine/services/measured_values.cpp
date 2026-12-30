// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace rbx::services {

bool describedByClient(std::string_view className);

namespace {

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

struct Value {
    const char* cls;
    const char* property;
    Variant value;
};

const std::vector<Value>& serviceValues() {
    static const std::vector<Value> values = {
        {"AvatarChatService", "ClientFeatures", 565.0},
        {"AvatarChatService", "ClientFeaturesInitialized", true},
        {"AvatarChatService", "ServerFeatures", 5.0},
        {"AvatarSettings", "Loaded", true},
        {"AvatarSettings", "RulesSchemaVersion", 3.0},
        {"Chat", "IsAutoMigrated", true},
        {"FaceAnimatorService", "AudioAnimationEnabled", false},
        {"FaceAnimatorService", "FlipHeadOrientation", true},
        {"FaceAnimatorService", "VideoAnimationEnabled", false},
        {"GuiService", "CoreGuiNavigationEnabled", true},
        {"GuiService", "ViewportDisplaySize", enumValue("DisplaySize", "Small")},
        {"Lighting", "Technology", enumValue("Technology", "ShadowMap")},
        {"MaterialService", "Use2022Materials", true},
        {"Players", "MaxPlayersInternal", 50.0},
        {"Players", "PreferredPlayersInternal", 50.0},
        {"PolicyService", "IsLuobuServer", enumValue("TriStateBoolean", "False")},
        {"RunService", "RunState", enumValue("RunState", "Running")},
        {"Selection", "SelectionBoxThickness", 1.0},
        {"Selection", "SelectionLineThickness", 2.0},
        {"Selection", "SelectionThickness", double(0.02f)},
        {"StarterPlayer", "PlayerModuleStatus", 4.0},
        {"TextChatService", "ChatTranslationFTUXShown", true},
        {"ThirdPartyUserService", "HasActiveUser", true},
        {"UserInputService", "LegacyInputEventsEnabled", true},
        {"UserInputService", "NavBarSize", Vector2{0, 32}},
        {"VoiceChatService", "UseNewControlPaths", true},
        {"VoiceChatService", "VoiceChatEnabledForPlaceOnRcc", true},
        {"VoiceChatService", "VoiceChatEnabledForUniverseOnRcc", true},
    };
    return values;
}

// by Prostone
}

const Variant* measuredDefault(const api::Class& cls, std::string_view property) {
    static const Value values[] = {
        {"Instance", "DataCost", 4.0},
        {"Instance", "SourceAssetId", -1.0},
        {"AnimationClip", "Guid", std::string("{00000000-0000-0000-0000-000000000000}")},
        {"GuiBase2d", "IsNotOccluded", true},
        {"GuiBase2d", "TotalGroupScale", 1.0},
        {"TriangleMeshPart", "UnscaledCofm", Vector3{kNaN, kNaN, kNaN}},
        {"TriangleMeshPart", "UnscaledVolInertiaDiags", Vector3{kNaN, kNaN, kNaN}},
        {"TriangleMeshPart", "UnscaledVolInertiaOffDiags", Vector3{kNaN, kNaN, kNaN}},
        {"TriangleMeshPart", "UnscaledVolume", double(kNaN)},
        {"WorldRoot", "GravityDirection", Vector3{0, -1, 0}},
        {"WorldRoot", "SimulationRate", 1.0},
    };
    for (const Value& v : values)
        if (property == v.property && cls.isA(v.cls))
            return &v.value;
    return nullptr;
}

void applyServiceValues(Env& env) {
    for (const Value& v : serviceValues())
        if (InstanceRef service = env.game->findFirstChildOfClass(v.cls))
            service->properties[v.property] = v.value;
}

Guard serviceGuard(const api::Class& cls) {
    static constexpr std::string_view settings[] = {"DebugSettings", "GameSettings", "LuaSettings", "NetworkSettings", "PhysicsSettings",
        "RenderSettings", "Studio", "TaskScheduler", "UserGameSettings"};
    if (describedByClient(cls.name) || std::find(std::begin(settings), std::end(settings), std::string_view(cls.name)) != std::end(settings))
        return Guard::None;
    bool engine = cls.memberCount > 0;
    for (const api::Member& member : cls.ownMembers()) {
        if (member.read == api::Security::None && !(member.flags & api::kNotScriptable))
            return Guard::None;
        engine = engine && member.read == api::Security::Roblox;
    }
    return engine ? Guard::RobloxEngine : Guard::RobloxScript;
}

Guard guardOf(const api::Class& cls) {
    if (cls.flags & api::kService)
        return serviceGuard(cls);
    static constexpr std::string_view script[] = {"AnimationBinding", "AvatarAbilityRules", "CustomFaceControls", "Noise", "ParabolaAdornment",
        "RTAnimationTracker", "StateMachineDefinition", "VideoDeviceInput"};
    static constexpr std::string_view plugin[] = {"PluginAction", "PluginCapabilities"};
    for (std::string_view name : script)
        if (name == cls.name)
            return Guard::RobloxScript;
    for (std::string_view name : plugin)
        if (name == cls.name)
            return Guard::Plugin;
    return Guard::None;
}

// made by Prostone - leakd.fr
std::string parentRefusal(const Instance& inst, const Instance& parent) {
    if (inst.isA("Animator") && !parent.isA("Humanoid") && !parent.isA("AnimationController"))
        return "Animator has to be placed under Humanoid or AnimationController!";
    if (inst.isA("BaseWrap") && !parent.isA("MeshPart"))
        return "BaseWrap must be parented to a MeshPart.";
    if (inst.isA("AdPortal") && !parent.isA("Part"))
        return "AdPortal must be parented to a Part.";
    if (inst.isA("DebuggerWatch") && !parent.isA("ScriptDebugger"))
        return "DebuggerWatch must be a child of ScriptDebugger";
    if (parent.isA("DebuggerWatch"))
        return "DebuggerWatch can have no children";
    if (parent.isA("GetTextBoundsParams"))
        return "GetTextBoundsParams can't have children";
    return {};
}

}
