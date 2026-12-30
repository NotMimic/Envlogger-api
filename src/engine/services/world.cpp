// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <random>
#include <utility>

namespace rbx::services {

void openText();
void openAnimation();
void openAnimationNodes();
void openSmallMethods();
void openCharacterMethods();
void openRefusals();
void openInputActions();
void openTestService();
void openMemStorage();
void openSceneAnalysis();
void openInternalServices();
void openSerializeValue(Env& env);
void openFrames();
std::string messageId(Env& env);

namespace {
struct ChatIds {
    std::mt19937_64 random;
    bool seeded = false;
};

namespace math = dt::math;

void soundEvent(lua_State* L, const InstanceRef& sound, const char* event) {
    if (std::string id = text(*sound, "SoundId"); !id.empty())
        fire(L, sound, event, {id});
}

struct SoundData {
    double from = 0;
    bool moving = false;
};

// by LeakD - leakd.fr
void moveSound(lua_State* L, const InstanceRef& sound, double position) {
    stateOf<SoundData>(sound).moving = true;
    setProperty(L, sound, "TimePosition", position);
    stateOf<SoundData>(sound).moving = false;
}

void soundMoved(lua_State*, const InstanceRef& sound, const Variant& value) {
    if (SoundData& data = stateOf<SoundData>(sound); !data.moving)
        data.from = std::get<double>(value);
}

void startSound(lua_State* L, const InstanceRef& sound) {
    moveSound(L, sound, stateOf<SoundData>(sound).from);
    setProperty(L, sound, "Playing", true);
    soundEvent(L, sound, "Played");
}

int playSound(lua_State* L) {
    startSound(L, self(L));
    return 0;
}

int stopSound(lua_State* L) {
    InstanceRef sound = self(L);
    setProperty(L, sound, "Playing", false);
    moveSound(L, sound, 0);
    soundEvent(L, sound, "Stopped");
    return 0;
}

int pauseSound(lua_State* L) {
    InstanceRef sound = self(L);
    if (flag(*sound, "Playing")) {
        setProperty(L, sound, "Playing", false);
        soundEvent(L, sound, "Paused");
    }
    return 0;
}

int resumeSound(lua_State* L) {
    InstanceRef sound = self(L);
    if (!flag(*sound, "Playing")) {
        setProperty(L, sound, "Playing", true);
        soundEvent(L, sound, "Resumed");
    }
    return 0;
}

// leakd.fr
int playVideo(lua_State* L) {
    InstanceRef video = self(L);
    if (flag(*video, "Playing"))
        return 0;
    setProperty(L, video, "Playing", true);
    if (std::string uri = text(*video, "Video"); !uri.empty())
        fire(L, video, "Played", {uri});
    return 0;
}

int pauseVideo(lua_State* L) {
    InstanceRef video = self(L);
    if (!flag(*video, "Playing"))
        return 0;
    setProperty(L, video, "Playing", false);
    if (std::string uri = text(*video, "Video"); !uri.empty())
        fire(L, video, "Paused", {uri});
    return 0;
}

int playLocalSound(lua_State* L) {
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    InstanceRef sound = lua_isnil(L, 2) ? nullptr : toInstance(L, 2);
    if (!sound && !lua_isnil(L, 2))
        raiseError(L, "Unable to cast value to Object");
    if (!sound || !sound->isA("Sound"))
        raiseError(L, "SoundService:PlayLocalSound expects a Sound object.");
    startSound(L, sound);
    return 0;
}

struct Listener {
    const api::EnumItem* type = nullptr;
    CFrame frame;
    std::weak_ptr<Instance> object;
};

int setListener(lua_State* L) {
    InstanceRef service = self(L);
    const api::EnumItem* type = checkEnum(L, 2, "ListenerType");
    std::string_view name = type->name;
    Listener next = stateOf<Listener>(service);
    if (name == "CFrame") {
        if (lua_isnoneornil(L, 3))
            raiseError(L, "SoundService:SetListener called with an incorrect argument.");
        std::optional<Variant> value = dt::toVariant(L, 3);
        const CFrame* frame = value ? std::get_if<CFrame>(&*value) : nullptr;
        if (!frame)
            raiseError(L, "SoundService:SetListener value given is not a valid CFrame when given Enum.ListenerType.CFrame");
        next.frame = *frame;
    } else if (name == "ObjectPosition" || name == "ObjectCFrame") {
        if (lua_isnoneornil(L, 3))
            raiseError(L, "SoundService:SetListener called with an incorrect argument.");
        InstanceRef object = toInstance(L, 3);
        if (!object)
            raiseError(L, "SoundService:SetListener value given is not a valid instance");
        if (!object->isA("BasePart") && !object->isA("Model") && !object->isA("Attachment") && !object->isA("Camera"))
            raiseError(L, "SoundService:SetListener value given does not have a location");
        next.object = object;
    }
    next.type = type;
    stateOf<Listener>(service) = next;
    return 0;
}

// by Prostone
int getListener(lua_State* L) {
    const Listener& listener = stateOf<Listener>(self(L));
    std::string_view name = listener.type ? listener.type->name : "Camera";
    if (name == "Camera") {
        dt::push(L, enumValue("ListenerType", "Camera"));
        lua_pushnil(L);
        return 2;
    }
    dt::push(L, EnumValue{api::findEnum("ListenerType"), listener.type});
    if (name == "CFrame")
        dt::push(L, listener.frame);
    else if (InstanceRef object = listener.object.lock())
        pushInstance(L, object);
    else
        lua_pushnil(L);
    return 2;
}

int getWaveform(lua_State* L) {
    InstanceRef player = self(L);
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    checkNumber(L, 3, "int");
    std::optional<Variant> range = dt::toVariant(L, 2);
    if (!range || !std::holds_alternative<NumberRange>(*range))
        castError(L, 2, "NumberRange");
    if (!envOf(L).game || !player->isDescendantOf(envOf(L).game.get()))
        raiseError(L, "GetWaveformAsync cannot be called on AudioPlayers that are not in a DataModel");
    lua_newtable(L);
    return yieldWith(L, 0.05, 1);
}

int drawNothing(lua_State*) { return 0; }

int addLine(lua_State* L) {
    checkVector(L, 2);
    checkVector(L, 3);
    return 0;
}

int addLines(lua_State* L) {
    if (!lua_istable(L, 2))
        lua_isnoneornil(L, 2) ? missingArgument(L, 1) : castError(L, 2, "Array");
    return 0;
}

// made by Prostone - leakd.fr
int addAdornmentText(lua_State* L) {
    checkVector(L, 2);
    checkString(L, 3);
    return 0;
}

void lightingChanged(lua_State* L, const InstanceRef& lighting, const Variant&) { fire(L, lighting, "LightingChanged", {false}); }

bool brightnessWritten(lua_State* L, const InstanceRef& lighting, Variant& value) {
    if (const double* given = std::get_if<double>(&value); given && float(*given) != float(number(*lighting, "Brightness")))
        fire(L, lighting, "LightingChanged", {false});
    return true;
}

template <bool Sky>
void drawnChanged(lua_State* L, const InstanceRef& inst, const Variant&) {
    if (const InstanceRef parent = inst->parent.lock(); parent && parent->isA("Lighting"))
        fire(L, parent, "LightingChanged", {Sky});
}

}

void skyMoved(lua_State* L, const InstanceRef& moved, const InstanceRef& from, const InstanceRef& to) {
    const bool sky = moved->isA("Sky");
    if (!sky && !moved->isA("Atmosphere"))
        return;
    if (from && from->isA("Lighting"))
        fire(L, from, "LightingChanged", {true});
    for (int i = 0; to && to->isA("Lighting") && i < (sky ? 2 : 1); ++i)
        fire(L, to, "LightingChanged", {true});
}

InstanceRef textSourceOf(Env& env, const InstanceRef& channel, const InstanceRef& player) {
    const double id = number(*player, "UserId");
    for (const InstanceRef& child : channel->children)
        if (child->isA("TextSource") && number(*child, "UserId") == id)
            return child;
    InstanceRef source = make(env, nullptr, "TextSource", player->name.c_str());
    source->properties["UserId"] = id;
    return source;
}

namespace {

InstanceRef askChat(lua_State* L, const InstanceRef& owner, const char* name, const char* wanted, const InstanceRef& message,
    const InstanceRef& adornee = nullptr, bool adorned = false) {
    if (!owner || !owner->callbacks.count(name))
        return nullptr;
    Env& env = envOf(L);
    lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = threadInfo(co).scope = env.nextCallbackId++;
    const uint32_t id = enter.callbackId;
    pushCallback(co, *owner, name);
    pushInstance(co, message);
    if (adorned)
        pushInstance(co, adornee);
    pushInstance(L, owner);
    enter.receiver = log::capture(L, -1);
    enter.target = enter.receiver.text + "." + name;
    lua_pop(L, 1);
    for (int i = 2; i <= lua_gettop(co); ++i)
        enter.args.push_back(log::capture(co, i));
    logEvent(co, std::move(enter));
    env.scheduler->resume(co, L, adorned ? 2 : 1);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = id;
    logEvent(co, std::move(leave));
    InstanceRef given = lua_status(co) == LUA_OK && lua_gettop(co) > 0 ? toInstance(co, 1) : nullptr;
    lua_pop(L, 1);
    return given && given->isA(wanted) ? given : nullptr;
}

// LeakD Env Logger
bool shown(const InstanceRef& chat, const char* configuration) {
    const InstanceRef found = chat->findFirstChildOfClass(configuration);
    return found && flag(*found, "Enabled");
}

InstanceRef chatMessage(lua_State* L, const InstanceRef& channel, const std::string& body, const std::string& metadata,
    bool fromPlayer) {
    Env& env = envOf(L);
    InstanceRef message = make(env, nullptr, "TextChatMessage");
    message->properties["MessageId"] = messageId(env);
    message->properties["Text"] = body.substr(0, 4096);
    message->properties["Metadata"] = metadata.substr(0, 4096);
    message->properties["TextChannel"] = channel;
    message->properties["Status"] = enumValue("TextChatMessageStatus", "Success");
    if (metadata.size() > 200)
        message->properties["Text"] = message->properties["Metadata"] = std::string();
    if (InstanceRef player = fromPlayer ? localPlayer(env) : nullptr) {
        message->properties["TextSource"] = textSourceOf(env, channel, player);
        message->properties["PrefixText"] = text(*player, "DisplayName");
    }
    return message;
}

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return text;
}

bool matches(const std::string& message, const std::string& alias, std::string_view mode) {
    if (alias.empty() || (mode != "StartsWith" && alias.size() < 2))
        return false;
    if (mode == "Exact")
        return message == alias;
    if (mode == "StartsWith")
        return message.starts_with(alias) && (message.size() == alias.size() || message[alias.size()] == ' ');
    const auto ends = [](unsigned char c, bool after) { return std::isspace(c) || (after && std::ispunct(c)); };
    for (size_t at = message.find(alias); at != std::string::npos; at = message.find(alias, at + 1))
        if ((at == 0 || ends(message[at - 1], false)) && (at + alias.size() == message.size() || ends(message[at + alias.size()], true)))
            return true;
    return false;
}

bool commanded(lua_State* L, const InstanceRef& chat, const std::string& body, const InstanceRef& source) {
    struct Match {
        InstanceRef command;
        std::string alias;
    };
    std::vector<Match> found;
    std::vector<InstanceRef> all;
    chat->collectDescendants(all);
    const std::string message = lowered(body);
    bool sunk = false;
    for (const InstanceRef& command : all) {
        if (!command->isA("TextChatCommand") || !flag(*command, "Enabled"))
            continue;
        const Variant given = getProperty(*command, "MatchMode");
        const EnumValue* mode = std::get_if<EnumValue>(&given);
        for (const char* name : {"PrimaryAlias", "SecondaryAlias"})
            if (const std::string alias = text(*command, name); matches(message, lowered(alias), mode ? mode->item->name : "StartsWith")) {
                found.push_back({command, alias});
                sunk = sunk || !flag(*command, "DeliverMessage");
                break;
            }
    }
    for (const Match& match : found)
        if (const bool delivers = flag(*match.command, "DeliverMessage"); !sunk || !delivers)
            fire(L, match.command, "Triggered", {source, delivers ? match.alias : body});
    return sunk;
}

// by LeakD
}

std::string messageId(Env& env) {
    static constexpr char digits[] = "0123456789abcdef";
    std::uniform_int_distribution<int> digit(0, 15);
    ChatIds& ids = stateOf<ChatIds>(getService(env, "TextChatService"));
    std::mt19937_64& random = ids.random;
    if (!std::exchange(ids.seeded, true))
        random.seed(env.config.randomSeed ? env.config.randomSeed : std::random_device{}());
    std::string out;
    for (const char* form = "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx"; *form; ++form)
        out += *form == 'x' ? digits[digit(random)] : *form == 'y' ? digits[8 + digit(random) % 4] : *form;
    return out;
}

void bubbleComes(lua_State* L, const InstanceRef& chat, const InstanceRef& message, const InstanceRef& adornee) {
    if (shown(chat, "BubbleChatConfiguration"))
        if (InstanceRef look = askChat(L, chat, "OnBubbleAdded", "BubbleChatMessageProperties", message, adornee, true))
            message->properties["BubbleChatMessageProperties"] = look;
}

void messageComes(lua_State* L, const InstanceRef& channel, const InstanceRef& message) {
    const InstanceRef chat = getService(envOf(L), "TextChatService");
    for (const InstanceRef& owner : {chat, channel})
        if (const InstanceRef other = askChat(L, owner, "OnIncomingMessage", "TextChatMessageProperties", message))
            for (const char* name : {"Text", "PrefixText", "Translation"})
                if (const std::string value = text(*other, name); !value.empty())
                    message->properties[name] = value;
    if (shown(chat, "ChatWindowConfiguration"))
        if (InstanceRef look = askChat(L, chat, "OnChatWindowAdded", "ChatWindowMessageProperties", message))
            message->properties["ChatWindowMessageProperties"] = look;
    if (link(*message, "TextSource"))
        bubbleComes(L, chat, message, nullptr);
}

namespace {

int sendAsync(lua_State* L) {
    InstanceRef channel = self(L);
    std::string body = checkString(L, 2);
    std::string metadata = lua_isnoneornil(L, 3) ? std::string() : checkString(L, 3);
    InstanceRef sending = chatMessage(L, channel, body, metadata, true), message = chatMessage(L, channel, body, metadata, true);
    InstanceRef chat = getService(envOf(L), "TextChatService");
    const InstanceRef source = link(*message, "TextSource");
    if (source && !flag(*source, "CanSend")) {
        message->properties["Status"] = enumValue("TextChatMessageStatus", "InvalidTextChannelPermissions");
        pushInstance(L, message);
        return yieldWith(L, 0.1, 1);
    }
    if (commanded(L, chat, body, source)) {
        pushInstance(L, message);
        return yieldWith(L, 0.1, 1);
    }
    sending->properties["Status"] = enumValue("TextChatMessageStatus", "Sending");
    message->properties["MessageId"] = getProperty(*sending, "MessageId");
    messageComes(L, channel, sending);
    fire(L, chat, "SendingMessage", {sending});
    messageComes(L, channel, message);
    fire(L, chat, "MessageReceived", {message});
    fire(L, channel, "MessageReceived", {message});
    fire(L, localPlayer(envOf(L)), "Chatted", {body});
    pushInstance(L, message);
    return yieldWith(L, 0.1, 1);
}

// Discord: prostone_hel - leakd.fr
int displaySystemMessage(lua_State* L) {
    InstanceRef channel = self(L);
    std::string body = checkString(L, 2);
    std::string metadata = lua_isnoneornil(L, 3) ? std::string() : checkString(L, 3);
    InstanceRef message = chatMessage(L, channel, body, metadata, false);
    messageComes(L, channel, message);
    fire(L, getService(envOf(L), "TextChatService"), "MessageReceived", {message});
    fire(L, channel, "MessageReceived", {message});
    pushInstance(L, message);
    return 1;
}

int canChat(lua_State* L) {
    if (checkNumber(L, 2, "int64") != double(envOf(L).config.player.userId))
        raiseError(L, std::string(threadInfo(L).current->debugName) + " can only be called for the local player");
    lua_pushboolean(L, true);
    return yieldWith(L, 0.1, 1);
}

int getCountryRegion(lua_State* L) {
    checkClass(L, 2, "Player");
    lua_pushliteral(L, "US");
    return yieldWith(L, 0.1, 1);
}

void setClock(lua_State* L, const InstanceRef& lighting, double hours) {
    if (!std::isfinite(hours))
        hours = 0;
    hours = std::fmod(hours, 24.0);
    if (hours < 0)
        hours += 24;
    long long seconds = std::llround(hours * 3600) % 86400;
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%02lld:%02lld:%02lld", seconds / 3600, seconds / 60 % 60, seconds % 60);
    setProperty(L, lighting, "TimeOfDay", std::string(buffer));
    setProperty(L, lighting, "ClockTime", hours);
}

bool parseTimeOfDay(std::string_view text, double& hours) {
    double scale = 1;
    hours = 0;
    for (int part = 0; part < 3; ++part) {
        size_t colon = std::min(text.find(':'), text.size());
        std::string_view digits = text.substr(0, colon);
        bool negative = !digits.empty() && digits.front() == '-';
        if (negative || (!digits.empty() && digits.front() == '+'))
            digits.remove_prefix(1);
        if (digits.empty() || digits.size() > 9 ||
            !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return false;
        double value = 0;
        for (char c : digits)
            value = value * 10 + (c - '0');
        hours += (negative ? -value : value) / scale;
        scale *= 60;
        if (colon == text.size())
            return true;
        text.remove_prefix(colon + 1);
    }
    return false;
}

// by LeakD - leakd.fr
void registerLighting() {
    registerProperty(
        "Lighting", "ClockTime", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, number(*s, "ClockTime")); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            int ok = 0;
            double hours = lua_isboolean(L, idx) ? 0 : lua_tonumberx(L, idx, &ok);
            if (!ok)
                warnNotNumber(L, idx);
            setClock(L, s, ok && hours >= 0 && hours <= 24 ? hours : 0);
        });
    registerProperty(
        "Lighting", "TimeOfDay",
        [](lua_State* L, const InstanceRef& s) {
            std::string t = text(*s, "TimeOfDay");
            lua_pushlstring(L, t.data(), t.size());
        },
        [](lua_State* L, const InstanceRef& s, int idx) {
            if (lua_type(L, idx) != LUA_TSTRING && lua_type(L, idx) != LUA_TNUMBER)
                raiseError(L, std::string("Unable to assign property TimeOfDay. string expected, got ") + luaL_typename(L, idx));
            double hours = 0;
            size_t length = 0;
            const char* value = lua_tolstring(L, idx, &length);
            if (!parseTimeOfDay({value, length}, hours))
                raiseError(L, "bad lexical cast: source type value could not be interpreted as target");
            setClock(L, s, hours);
        });
}

int getMinutesAfterMidnight(lua_State* L) {
    lua_pushnumber(L, number(*self(L), "ClockTime") * 60);
    return 1;
}

int setMinutesAfterMidnight(lua_State* L) {
    setClock(L, self(L), checkNumber(L, 2, "double") / 60);
    return 0;
}

Vector3 sunDirection(const Instance& lighting, bool moon) {
    constexpr double kPi = 3.1415926535898, kHalfYear = 182.6282, kTilt = 23.5 * kPi / 180;
    constexpr float kTurn = float(kPi);
    const float seconds = float(number(lighting, "ClockTime") * 3600), latitude = float(number(lighting, "GeographicLatitude"));
    float angle = 2 * kTurn * seconds;
    angle /= 86400.0f;
    if (moon)
        angle += kTurn;
    const float x = std::sin(angle), y = -std::cos(angle);
    const float day = seconds / 86400.0f, north = kTurn * latitude / 180.0f;
    const float lean = float(-kTilt * std::cos(kPi * (double(day) - kHalfYear) / kHalfYear) - double(north));
    const float c = std::cos(lean), s = std::sin(lean), rest = 1 - c, length = std::sqrt(x * x + y * y);
    const float ax = -y / length, ay = x / length, both = ax * ay * rest;
    return {(ax * ax * rest + c) * x + both * y, both * x + (ay * ay * rest + c) * y, -(ay * s) * x + ax * s * y};
}

// leakd.fr
int getSunDirection(lua_State* L) {
    dt::push(L, sunDirection(*self(L), false));
    return 1;
}

int getMoonDirection(lua_State* L) {
    dt::push(L, sunDirection(*self(L), true));
    return 1;
}

int getMoonPhase(lua_State* L) {
    lua_pushnumber(L, 0.75);
    return 1;
}

Vector3 cellOf(const Vector3& p) {
    return {std::floor(p.x / 4), std::floor(p.y / 4), std::floor(p.z / 4)};
}

int worldToCell(lua_State* L) {
    dt::push(L, cellOf(checkVector(L, 2)));
    return 1;
}

int cellToWorld(lua_State* L, float offset) {
    const auto cell = [L](int idx) { return float(std::round(checkNumber(L, idx, "int"))); };
    const float x = cell(2), y = cell(3), z = cell(4);
    dt::push(L, Vector3{(x + offset) * 4, (y + offset) * 4, (z + offset) * 4});
    return 1;
}

int cellCenterToWorld(lua_State* L) { return cellToWorld(L, 0.5f); }
int cellCornerToWorld(lua_State* L) { return cellToWorld(L, 0.0f); }

int countCells(lua_State* L) {
    lua_pushnumber(L, 0);
    return 1;
}

void requireVolume(lua_State* L, std::initializer_list<double> extents) {
    for (double e : extents)
        if (!(e > 0 && std::isfinite(e)))
            raiseError(L, "Extents cannot be empty");
}

// by Prostone
int fillBox(lua_State* L) {
    checkCFrame(L, 2);
    Vector3 size = checkVector(L, 3);
    checkEnum(L, 4, "Material");
    requireVolume(L, {size.x, size.y, size.z});
    return 0;
}

int fillBall(lua_State* L) {
    checkVector(L, 2);
    double radius = checkNumber(L, 3);
    checkEnum(L, 4, "Material");
    requireVolume(L, {radius});
    return 0;
}

int fillCylinder(lua_State* L) {
    checkCFrame(L, 2);
    double height = checkNumber(L, 3), radius = checkNumber(L, 4);
    checkEnum(L, 5, "Material");
    requireVolume(L, {height, radius});
    return 0;
}

void checkCell(lua_State* L) {
    for (int idx = 2; idx <= 4; ++idx)
        checkNumber(L, idx, "int");
}

int getCell(lua_State* L) {
    checkCell(L);
    dt::push(L, enumValue("CellMaterial", "Empty"));
    dt::push(L, enumValue("CellBlock", "Solid"));
    dt::push(L, enumValue("CellOrientation", "NegZ"));
    return 3;
}

int getWaterCell(lua_State* L) {
    checkCell(L);
    lua_pushboolean(L, false);
    dt::push(L, enumValue("WaterForce", "None"));
    dt::push(L, enumValue("WaterDirection", "NegX"));
    return 3;
}

// made by Prostone - leakd.fr
int clearTerrain(lua_State*) {
    return 0;
}

}

void openWorld(Env& env) {
    registerLighting();

    registerMethod("Sound", "Play", playSound);
    registerMethod("Sound", "Stop", stopSound);
    registerMethod("Sound", "Pause", pauseSound);
    registerMethod("Sound", "Resume", resumeSound);
    registerPropertyHook("Sound", "TimePosition", soundMoved);
    registerStateCopy("Sound", copyState<SoundData>);
    registerProperty(
        "Sound", "IsPlaying", [](lua_State* L, const InstanceRef& s) { lua_pushboolean(L, flag(*s, "Playing")); }, nullptr);
    registerProperty(
        "Sound", "IsPaused", [](lua_State* L, const InstanceRef& s) { lua_pushboolean(L, !flag(*s, "Playing")); }, nullptr);
    registerMethod("VideoFrame", "Play", playVideo);
    registerMethod("VideoFrame", "Pause", pauseVideo);
    registerMethod("SoundService", "PlayLocalSound", playLocalSound);
    registerMethod("SoundService", "SetListener", setListener);
    registerMethod("SoundService", "GetListener", getListener);
    registerMethod("AudioPlayer", "GetWaveformAsync", getWaveform, finishYield);

    openText();
    openAnimation();
    openAnimationNodes();
    openSmallMethods();
    openCharacterMethods();
    openRefusals();
    openInputActions();
    openTestService();
    openMemStorage();
    openSceneAnalysis();
    openInternalServices();
    openSerializeValue(env);
    openFrames();
    openGui(env);
    registerMethod("WireframeHandleAdornment", "AddLine", addLine);
    registerMethod("WireframeHandleAdornment", "AddLines", addLines);
    registerMethod("WireframeHandleAdornment", "AddPath", addLines);
    registerMethod("WireframeHandleAdornment", "AddText", addAdornmentText);
    registerMethod("WireframeHandleAdornment", "Clear", drawNothing);
    for (const char* property : {"Ambient", "AmbientOcclusionIntensity", "ColorShift_Bottom", "ColorShift_Top",
             "EnvironmentDiffuseScale", "EnvironmentSpecularScale", "ExposureCompensation", "GeographicLatitude", "LightAttenuationMode",
             "LightingStyle", "OutdoorAmbient", "Outlines", "PrioritizeLightingQuality", "ShadowColor", "ShadowSoftness", "Technology",
             "ClockTime"})
        registerPropertyHook("Lighting", property, lightingChanged);
    for (const char* property : {"CelestialBodiesShown", "MoonAngularSize", "MoonTextureId", "SkyboxBk", "SkyboxDn", "SkyboxFt",
             "SkyboxLf", "SkyboxRt", "SkyboxUp", "StarCount", "SunAngularSize", "SunTextureId"})
        registerPropertyHook("Sky", property, drawnChanged<true>);
    registerPropertyRule("Lighting", "Brightness", brightnessWritten);
    registerPropertyHook("Sky", "SkyboxOrientation", drawnChanged<false>);
    for (const char* property : {"Color", "Decay", "Density", "Glare", "Haze", "Offset", "StartDistance"})
        registerPropertyHook("Atmosphere", property, drawnChanged<false>);
    registerMethod("TextChannel", "SendAsync", sendAsync, finishYield);
    registerMethod("TextChannel", "DisplaySystemMessage", displaySystemMessage);
    registerMethod("TextChatService", "CanUserChatAsync", canChat, finishYield);
    registerMethod("Chat", "CanUserChatAsync", canChat, finishYield);
    registerMethod("LocalizationService", "GetCountryRegionForPlayerAsync", getCountryRegion, finishYield);

// LeakD Env Logger
    registerMethod("Lighting", "GetMinutesAfterMidnight", getMinutesAfterMidnight);
    registerMethod("Lighting", "SetMinutesAfterMidnight", setMinutesAfterMidnight);
    registerMethod("Lighting", "GetSunDirection", getSunDirection);
    registerMethod("Lighting", "GetMoonDirection", getMoonDirection);
    registerMethod("Lighting", "GetMoonPhase", getMoonPhase);

    registerMethod("Terrain", "WorldToCell", worldToCell);
    registerMethod("Terrain", "CellCenterToWorld", cellCenterToWorld);
    registerMethod("Terrain", "CellCornerToWorld", cellCornerToWorld);
    registerMethod("Terrain", "CountCells", countCells);
    registerMethod("Terrain", "FillBlock", fillBox);
    registerMethod("Terrain", "FillWedge", fillBox);
    registerMethod("Terrain", "FillBall", fillBall);
    registerMethod("Terrain", "FillCylinder", fillCylinder);
    registerMethod("Terrain", "GetCell", getCell);
    registerMethod("Terrain", "GetWaterCell", getWaterCell);
    registerMethod("Terrain", "Clear", clearTerrain);
}

}
