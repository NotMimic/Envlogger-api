// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/account.h"

#include "engine/no_yield.h"
#include "engine/signal.h"

#include <map>

namespace rbx::services {

void bubbleComes(lua_State* L, const InstanceRef& chat, const InstanceRef& message, const InstanceRef& adornee);

[[noreturn]] void serverOnly(lua_State* L) {
    const ApiDesc* desc = threadInfo(L).current;
    raiseError(L, std::string(desc ? desc->debugName : "?") + " can only be called from the server");
}

namespace {

constexpr double kRequestTime = 0.12;

int nothing(lua_State*) { return 0; }
int refuse(lua_State* L) { serverOnly(L); }

int yes(lua_State* L) {
    lua_pushboolean(L, true);
    return yieldWith(L, kRequestTime, 1);
}
int no(lua_State* L) {
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}
int emptyList(lua_State* L) {
    lua_newtable(L);
    return yieldWith(L, kRequestTime, 1);
}
int nil(lua_State* L) {
    lua_pushnil(L);
    return yieldWith(L, kRequestTime, 1);
}
int doneLater(lua_State* L) { return yieldWith(L, kRequestTime, 0); }

int emptyListNow(lua_State* L) {
    lua_newtable(L);
    return 1;
}

// by Prostone
template <const char* const* Enum, const char* const* Item>
int enumLater(lua_State* L) {
    dt::push(L, enumValue(*Enum, *Item));
    return yieldWith(L, kRequestTime, 1);
}
constexpr const char* kRsvpStatus = "RsvpStatus";
constexpr const char* kRating = "ExperienceRatingResult";
constexpr const char* kNone = "None";
constexpr const char* kDismissed = "Dismissed";

int voiceEnabled(lua_State* L) {
    double user = userArgument(L, 2);
    Env& env = envOf(L);
    lua_pushboolean(L, user == double(env.config.player.userId) && accountFlag(env, "voiceEnabled", false));
    return yieldWith(L, kRequestTime, 1);
}

int addUser(lua_State* L) {
    InstanceRef chat = getService(envOf(L), "TextChatService");
    if (!chat || !self(L)->isDescendantOf(chat.get()))
        raiseError(L, "AddUserAsync error: TextChannel not a descendant of TextChatService");
    serverOnly(L);
}

int displayBubble(lua_State* L) {
    const InstanceRef over = checkObject(L, 2);
    const InstanceRef message = make(envOf(L), nullptr, "TextChatMessage");
    message->properties["Text"] = checkString(L, 3);
    bubbleComes(L, self(L), message, over);
    fire(L, self(L), "BubbleDisplayed", {over, message});
    return 0;
}

int chatAs(lua_State* L) {
    const InstanceRef over = checkObject(L, 2);
    const std::string message = checkString(L, 3);
    const char* color = lua_isnoneornil(L, 4) ? "Blue" : checkEnum(L, 4, "ChatColor")->name;
    fire(L, self(L), "Chatted", {over, message, enumValue("ChatColor", color)});
    return 0;
}

struct ChatData {
    struct Callback {
        int ref = 0;
        uint32_t id = 0;
    };
    std::map<std::string, Callback> callbacks;
};

// made by Prostone - leakd.fr
int registerChatCallback(lua_State* L) {
    ChatData& data = stateOf<ChatData>(self(L));
    std::string type = checkEnum(L, 2, "ChatCallbackType")->name;
    checkFunction(L, 3);
    if (type == "OnServerReceivingMessage")
        raiseError(L, type + " can only be registered on the server");
    if (auto it = data.callbacks.find(type); it != data.callbacks.end())
        lua_unref(L, it->second.ref);
    const uint32_t id = envOf(L).nextCallbackId++;
    lua_pushvalue(L, 3);
    data.callbacks[type] = {lua_ref(L, -1), id};
    lua_pop(L, 1);
    logConnection(L, id, std::min(lua_gettop(L), 3));
    return 0;
}

int invokeChatCallback(lua_State* L) {
    ChatData& data = stateOf<ChatData>(self(L));
    std::string type = checkEnum(L, 2, "ChatCallbackType")->name;
    auto it = data.callbacks.find(type);
    if (it == data.callbacks.end())
        raiseError(L, "No callback registered for " + type);
    lua_getref(L, it->second.ref);
    lua_replace(L, 2);
    NoYield still(L);
    const int given = lua_gettop(L) - 2;
    loggedRun(L, it->second.id, given, [&] { lua_call(L, given, LUA_MULTRET); });
    return lua_gettop(L) - 1;
}

int filterString(lua_State* L) {
    lua_pushliteral(L, "");
    return yieldWith(L, kRequestTime, 1);
}

}

void openSocial() {
    for (const char* method : {"PromptGameInvite", "PromptPhoneBook", "HideSelfView", "ShowSelfView"})
        registerMethod("SocialService", method, nothing);
    registerMethod("SocialService", "CanSendGameInviteAsync", yes, finishYield);
    registerMethod("SocialService", "CanSendCallInviteAsync", no, finishYield);
    registerMethod("SocialService", "GetPlayersByPartyId", emptyListNow);
    registerMethod("SocialService", "GetPartyAsync", emptyList, finishYield);
    registerMethod("SocialService", "GetUpcomingExperienceEventsAsync", emptyList, finishYield);
    registerMethod("SocialService", "GetExperienceEventAsync", nil, finishYield);
    registerMethod("SocialService", "GetEventRsvpStatusAsync", enumLater<&kRsvpStatus, &kNone>, finishYield);
    registerMethod("SocialService", "PromptRsvpToEventAsync", enumLater<&kRsvpStatus, &kNone>, finishYield);
    registerMethod("SocialService", "PromptRateExperienceAsync", enumLater<&kRating, &kDismissed>, finishYield);
    registerMethod("SocialService", "PromptFeedbackSubmissionAsync", doneLater, finishYield);

// LeakD Env Logger
    for (const char* cls : {"VoiceChatService", "VoiceChatInternal"})
        registerMethod(cls, "IsVoiceEnabledForUserIdAsync", voiceEnabled, finishYield);
    registerMethod("VoiceChatService", "GetChatGroupsAsync", refuse);

    registerMethod("TextChatService", "DisplayBubble", displayBubble);
    registerMethod("TextChatService", "CanUsersChatAsync", refuse);
    registerMethod("TextChatService", "CanUsersDirectChatAsync", refuse);
    registerMethod("TextChatService", "GetChatGroupsAsync", refuse);
    registerMethod("TextChannel", "SetDirectChatRequester", refuse);
    registerMethod("TextChannel", "AddUserAsync", addUser, finishYield);

    registerMethod("Chat", "Chat", chatAs);
    registerMethod("Chat", "SetBubbleChatSettings", nothing);
    registerMethod("Chat", "RegisterChatCallback", registerChatCallback);
    registerMethod("Chat", "InvokeChatCallback", invokeChatCallback);
    registerMethod("Chat", "CanUsersChatAsync", refuse);
    registerMethod("Chat", "FilterStringAsync", filterString, finishYield);
    registerMethod("Chat", "FilterStringForBroadcast", filterString, finishYield);
    registerMethod("Chat", "FilterStringForPlayerAsync", filterString, finishYield);
}

}
