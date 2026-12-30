// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include "api/api_db.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace rbx::services {
namespace {

constexpr const char* kAnyAsset = "rbxassetid://1818";

constexpr std::pair<std::string_view, const char*> kItems[] = {{"AssetFetchStatus", "Failure"}, {"HumanoidStateType", "Jumping"},
    {"KeyCode", "E"}, {"MarketplaceBulkPurchasePromptStatus", "Completed"}, {"PlaybackState", "Completed"}, {"TeleportResult", "Failure"},
    {"TeleportState", "Started"}, {"UserInputType", "Keyboard"}};

class Sampler {
public:
    Sampler(lua_State* co, const Signal& signal, const PutInGame& put)
        : L(co), env(envOf(co)), owner(signal.owner.lock()), event(signal.name), put(put), player(localPlayer(env)), body(character(env)),
          workspace(getService(env, "Workspace")) {}

    int push() {
        if (!owner)
            return 0;
        const bool added = event.starts_with("Added:");
        if (owner->isA("CollectionService") && (added || event.starts_with("Removed:"))) {
            const std::string tag = event.substr(event.find(':') + 1);
            InstanceRef tagged = make(env, nullptr, "Part");
            if (!tag.empty() && tag.size() <= 100)
                tagged->name = tag;
            tagged->tags.push_back(tag);
            if (added)
                put(tagged, workspace);
            return give(tagged);
        }
        if (event.ends_with("AssetFetchStatusChanged"))
            return give(enumValue("AssetFetchStatus", "Success"));
        if (event.starts_with("Marker:"))
            return give(std::string());
        const api::Member* member = owner->cls->findMember(event);
        if (!member || member->kind != api::MemberKind::Event)
            return 0;
        lua_rawcheckstack(L, member->paramCount + 4);
        int count = 0;
        for (const api::Param& param : std::span(member->params, member->paramCount)) {
            if (std::string_view(param.type.name) == "Tuple")
                break;
            count += give(param);
        }
        return count;
    }

// made by Prostone - leakd.fr
private:
    lua_State* L;
    Env& env;
    const InstanceRef owner;
    const std::string& event;
    const PutInGame& put;
    const InstanceRef player, body, workspace;

    int give(const Variant& value) {
        dt::push(L, value);
        return 1;
    }

    int give(const api::Param& param) {
        const std::string_view name = param.name;
        std::string_view type = param.type.name;
        if (type.ends_with('?'))
            type.remove_suffix(1);
        switch (param.type.category) {
        case api::TypeCategory::Primitive:
            return give(primitive(name, type));
        case api::TypeCategory::Enum:
            return give(item(name, type));
        case api::TypeCategory::Class:
            return give(object(name, type));
        case api::TypeCategory::DataType:
            return give(value(name, type));
        case api::TypeCategory::Group:
            break;
        }
        if (type != "Array" && type != "Dictionary" && type != "Map")
            return give(Variant{});
        lua_newtable(L);
        if (name == "touchPositions") {
            give(Vector2{960, 540});
            lua_rawseti(L, -2, 1);
        }
        return 1;
    }

    Variant primitive(std::string_view name, std::string_view type) const {
        if (type == "bool")
            return name != "gameProcessedEvent" && name != "processedByUI" && name != "expected";
        if (type == "string") {
            for (const char* holds : {"SoundId", "Video"})
                if ((name == "soundId" || name == "video") && owner->cls->findMember(holds))
                    if (std::string id = text(*owner, holds); !id.empty())
                        return id;
            static constexpr std::pair<std::string_view, const char*> known[] = {{"message", "hello"}, {"text", "hello"},
                {"unfilteredText", "hello"}, {"errorMessage", "error"}, {"key", "e"}, {"tag", "Tag"}, {"keyframeName", "Keyframe"},
                {"pin", "Input"}, {"axis", "X"}, {"subscriptionId", "EXP-0"}, {"productId", "1818"}, {"soundId", kAnyAsset}, {"video", kAnyAsset}};
            for (const auto& [parameter, held] : known)
                if (name == parameter)
                    return std::string(held);
            return std::string();
        }
        if (name == "userId")
            return player ? number(*player, "UserId") : 1.0;
        if (name == "placeId")
            return double(env.config.placeId);
        if (name.ends_with("Id"))
            return 1818.0;
        static constexpr std::pair<std::string_view, double> known[] = {{"speed", 16}, {"x", 960}, {"y", 540}, {"distance", 5}, {"rotation", 0},
            {"transparency", 0.5}, {"deltaRadius", 0}, {"velocity", 0}, {"code", 0}, {"flags", 0}};
        for (const auto& [parameter, held] : known)
            if (name == parameter)
                return held;
        if (name == "time")
            return owner->isA("Player") ? 120.0 : env.scheduler->time();
        if (name.starts_with("deltaTime"))
            return 1.0 / 60.0;
        return 1.0;
    }

// LeakD Env Logger
    Variant item(std::string_view name, std::string_view type) const {
        const api::Enum* e = api::findEnum(type);
        if (!e || e->all().empty())
            return Variant{};
        const char* wanted = nullptr;
        for (const auto& [known, chosen] : kItems)
            if (type == known)
                wanted = chosen;
        if (type == "HumanoidStateType" && name == "old")
            wanted = "Running";
        if (type == "UserInputType" && name == "gamepadNum")
            wanted = "Gamepad1";
        const api::EnumItem* found = wanted ? e->byName(wanted) : e->byName("Success");
        return EnumValue{e, found ? found : &e->all().front()};
    }

    Variant value(std::string_view name, std::string_view type) const {
        if (type == "ContentId")
            return std::string(name == "captureContentId" ? "rbxtemp://1" : kAnyAsset);
        if (type == "CFrame" || type == "OptionalCoordinateFrame")
            return CFrame{};
        if (type == "Vector3")
            return Vector3{};
        if (type == "Vector2")
            return name == "inputPosition" || name == "position" ? Vector2{960, 540} : Vector2{};
        if (type == "UDim2")
            return UDim2{};
        if (type == "Ray")
            return Ray{{}, {0, 0, -1}};
        if (type == "Color3")
            return Color3{};
        if (type == "BrickColor")
            return BrickColor{};
        if (type == "DateTime")
            return DateTime{int64_t(env.unixSeconds() * 1000)};
        return Variant{};
    }

    InstanceRef object(std::string_view name, std::string_view type) const {
        if (type == "Player" || (type == "Instance" && (name == "player" || name == "user")))
            return player;
        if (type == "Model" || name == "character" || name == "partOrCharacter")
            return body;
        if (name == "humanoid")
            return body ? body->findFirstChildOfClass("Humanoid") : nullptr;
        if (type == "Mouse" || name == "mouse")
            return playerMouse(env);
        if (event == "AncestryChanged")
            return name == "child" ? owner : nullptr;
        if (name == "loadingGui")
            return nullptr;
        if (type == "BasePart" || name == "part")
            return part(name);
        if (type == "InputObject")
            return input();
        if (type == "AnimationTrack") {
            InstanceRef track = make(env, nullptr, "AnimationTrack", "Animation"), animation = make(env, nullptr, "Animation");
            animation->properties["AnimationId"] = std::string(kAnyAsset);
            track->properties["Animation"] = animation;
            track->properties["Length"] = track->properties["Speed"] = 1.0;
            return track;
        }
        if (type == "TextChatMessage" || type == "TextSource")
            return chat(type == "TextSource");
        if (type == "ProximityPrompt") {
            std::vector<InstanceRef> all;
            if (workspace)
                workspace->collectDescendants(all);
            const auto held = std::find_if(all.begin(), all.end(), [](const InstanceRef& each) { return each->isA("ProximityPrompt"); });
            if (held != all.end())
                return *held;
            InstanceRef holder = make(env, nullptr, "Part");
            put(holder, workspace);
            return make(env, holder, "ProximityPrompt");
        }
        static constexpr std::pair<std::string_view, const char*> classes[] = {{"toolEquipped", "Tool"}, {"toolUnequipped", "Tool"},
            {"dialogChoice", "DialogChoice"}, {"teleportOptions", "TeleportOptions"}, {"script", "LocalScript"}};
        for (const auto& [parameter, cls] : classes)
            if (name == parameter)
                return make(env, nullptr, cls);
        if (name == "service")
            return workspace;
        return make(env, nullptr, type == "Instance" ? "Folder" : type == "GuiObject" ? "Frame" : std::string(type).c_str());
    }

// by LeakD
    InstanceRef part(std::string_view name) const {
        if (name == "part" && owner->isA("Chat"))
            return body ? body->findFirstChild("Head") : nullptr;
        if (name == "currentSeatPart") {
            InstanceRef seat = make(env, nullptr, "Seat");
            put(seat, workspace);
            return seat;
        }
        const bool own = body && (owner == body || owner->isDescendantOf(body.get()));
        if (InstanceRef root = body ? body->findFirstChild("HumanoidRootPart") : nullptr; root && (!own || name == "humanoidPart"))
            return root;
        InstanceRef other = make(env, nullptr, "Part");
        put(other, workspace);
        return other;
    }

    InstanceRef input() const {
        InstanceRef made = make(env, nullptr, "InputObject");
        const bool touch = event.starts_with("Touch");
        made->properties["UserInputType"] = enumValue("UserInputType",
            touch ? "Touch" : event == "DeviceGravityChanged" ? "Gyro" : event.starts_with("Device") ? "Accelerometer" : "MouseButton1");
        made->properties["UserInputState"] =
            enumValue("UserInputState", event.ends_with("Ended") ? "End" : event.ends_with("Started") ? "Begin" : "Change");
        if (!event.starts_with("Device"))
            made->properties["Position"] = Vector3{960, 540, 0};
        return made;
    }

    InstanceRef chat(bool source) const {
        InstanceRef channel = getService(env, "TextChatService");
        for (const char* below : {"TextChannels", "RBXGeneral"})
            channel = channel ? channel->findFirstChild(below) : nullptr;
        InstanceRef by = player;
        if (InstanceRef players = getService(env, "Players"); players && event != "SendingMessage")
            for (const InstanceRef& each : players->children)
                if (each->isA("Player") && each != player)
                    by = each;
        InstanceRef from = channel && by ? textSourceOf(env, channel, by) : nullptr;
        if (source)
            return from;
        InstanceRef message = make(env, nullptr, "TextChatMessage");
        message->properties["Text"] = std::string("hello");
        message->properties["Status"] = enumValue("TextChatMessageStatus", event == "SendingMessage" ? "Sending" : "Success");
        if (channel)
            message->properties["TextChannel"] = channel;
        if (from) {
            message->properties["TextSource"] = from;
            message->properties["PrefixText"] = text(*by, "DisplayName");
        }
        return message;
    }
};

// Discord: prostone_hel - leakd.fr
}

int pushEventSample(lua_State* co, const Signal& signal, const PutInGame& put) { return Sampler(co, signal, put).push(); }

}
