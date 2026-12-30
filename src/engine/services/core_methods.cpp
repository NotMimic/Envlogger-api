// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include <iterator>
#include <sstream>
#include <unordered_set>

namespace rbx::services {
namespace {

constexpr float kTopBar = 58;

Vector2 viewport(Env& env) {
    const InstanceRef camera = link(*getService(env, "Workspace"), "CurrentCamera");
    const Variant size = camera ? getProperty(*camera, "ViewportSize") : Variant{};
    const Vector2* v = std::get_if<Vector2>(&size);
    return v ? *v : Vector2{1920, 1009};
}

int hardwareSafeViewport(lua_State* L) {
    dt::push(L, viewport(envOf(L)));
    return 1;
}

int safeZoneOffsets(lua_State* L) {
    lua_newtable(L);
    for (const char* side : {"bottom", "left", "right", "top"}) {
        lua_pushnumber(L, 0);
        lua_setfield(L, -2, side);
    }
    return 1;
}

int noConnectionError(lua_State* L) {
    dt::push(L, enumValue("ConnectionError", "OK"));
    return 1;
}

template <int Value>
int number(lua_State* L) {
    lua_pushnumber(L, Value);
    return 1;
}

template <bool Value>
int always(lua_State* L) {
    lua_pushboolean(L, Value);
    return 1;
}

// LeakD Env Logger
int robloxVersion(lua_State* L) {
    lua_pushstring(L, api::robloxVersion());
    return 1;
}

int coreScriptVersion(lua_State* L) {
    lua_pushliteral(L, "80471914653504.19565");
    return 1;
}

int clientChannel(lua_State* L) {
    lua_pushliteral(L, "production");
    return 1;
}

int httpEnabled(lua_State* L) {
    lua_pushboolean(L, flag(*self(L), "HttpEnabled"));
    return 1;
}

constexpr const char* kNotificationTypes[] = {
    "VIEW_PROFILE", "REPORT_ABUSE", "VIEW_GAME_DETAILS", "SHOW_TAB_BAR", "HIDE_TAB_BAR",
    "UNREAD_COUNT", "PRIVACY_SETTINGS", "BACK_BUTTON_NOT_CONSUMED", "PURCHASE_ROBUX", "VIEW_NOTIFICATIONS",
    "APP_READY", "CLOSE_MODAL", "VIEW_GAME_DETAILS_ANIMATED", "LAUNCH_GAME", "VIEW_MY_FEED",
    "SEARCH_GAMES", "GAMES_SEE_ALL", "ACTION_LOG_OUT", "LAUNCH_CONVERSATION", "UNIVERSAL_FRIENDS",
    "OPEN_CUSTOM_WEBVIEW", "OPEN_SOCIAL_MEDIA", "SET_STATUS_BAR_STYLE", "OPEN_YOUTUBE_VIDEO", "DID_LOG_OUT",
    "OPEN_BUILDERS_CLUB", "ACTION_LOG_IN", "OPEN_SETTINGS_WEBVIEW", "DID_LOG_IN", "OPEN_CAPTCHA_VIEW",
    "DID_SIGN_UP", "LUA_UNAUTHORIZED_LOG_OUT", "NATIVE_SHARE", "SDK_SHARE", "SDK_OPEN_URL",
    "NATIVE_EXIT", "RESTART_LUA_APP", "OPEN_EXTERNAL_BROWSER", "VERIFY_IDENTITY", "SCAN_QR_CODE",
    "SHOW_FRIEND_QR_CODE", "RESTART_APP", "DID_SWITCH_ACCOUNT", "GAME_STREAMING_STATUS_CHANGED", "POST_PURCHASE",
};

int notificationTypes(lua_State* L) {
    lua_createtable(L, 0, int(std::size(kNotificationTypes)));
    for (size_t i = 0; i < std::size(kNotificationTypes); ++i) {
        lua_pushnumber(L, double(i));
        lua_setfield(L, -2, kNotificationTypes[i]);
    }
    return 1;
}

int scaleOptions(lua_State* L) {
    lua_createtable(L, 0, 6);
    constexpr int kChoices = 7;
    for (const bool enabled : {true, false}) {
        lua_createtable(L, kChoices, 0);
        for (int i = 1; i <= kChoices; ++i) {
            if (enabled)
                lua_pushboolean(L, false);
            else
                lua_pushnumber(L, 0);
            lua_rawseti(L, -2, i);
        }
        lua_setfield(L, -2, enabled ? "enabled" : "values");
    }
    for (const auto& [name, value] : {std::pair<const char*, int>{"defaultIndex", 1}, {"selectedIndex", 1}, {"autoHundredths", 100}, {"savedHundredths", 0}}) {
        lua_pushnumber(L, value);
        lua_setfield(L, -2, name);
    }
    return 1;
}

// by LeakD
int noErrorMessage(lua_State* L) {
    lua_pushliteral(L, "");
    return 1;
}
int uiMessage(lua_State* L) {
    lua_pushliteral(L, "Joining server");
    return 1;
}

struct CoreAction {
    const char* name;
    int priority;
    const char* inputs;
};
constexpr CoreAction kCoreActions[] = {
    {"GamepadOpenAvatarContextMenu", 2000, "DPadUp"},
    {"CaptureShortcutAction", 2000, "One"},
    {"RbxPlayerListToggle", 2000, "Tab"},
    {"RbxPlayerListStopMovement", 2000, "#Gamepad1 #Gamepad2 #Gamepad3 #Gamepad4 #Gamepad5 #Gamepad6 #Gamepad7 #Gamepad8"},
    {"RbxPlayerListGamepadClose", 2000, "ButtonB"},
    {"RBXEscapeMainMenu", 2000, "Escape"},
    {"Open Dev Console", 2000, "F9"},
    {"Show Quick Profiler", 2000, "F7"},
    {"ExpChatFocusHotKey", 2000, "#Keyboard"},
    {"FocusChat", 2000, "#Keyboard"},
    {"FocusGamepadToTopbar", 2000, "ButtonStart"},
    {"ToggleUISelector", 2000, "ButtonB"},
    {"CloseVoiceBanPrompt", 2000, "ButtonB"},
    {"VirtualCursorMovement", 3000, "Thumbstick1"},
    {"ExpChatTabShortcutNav", 3000, "Tab ButtonR1 ButtonL1"},
    {"ExpChatShortcutNavEscape", 3000, "Escape"},
};

void pushCoreAction(lua_State* L, const CoreAction& action) {
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, double(&action - kCoreActions + 1));
    lua_setfield(L, -2, "stackOrder");
    lua_pushnumber(L, action.priority);
    lua_setfield(L, -2, "priorityLevel");
    lua_newtable(L);
    std::istringstream inputs(action.inputs);
    int n = 0;
    for (std::string input; inputs >> input;) {
        dt::push(L, input[0] == '#' ? enumValue("UserInputType", input.c_str() + 1) : enumValue("KeyCode", input.c_str()));
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "inputTypes");
}

// Discord: prostone_hel - leakd.fr
int allCoreActions(lua_State* L) {
    lua_newtable(L);
    for (const CoreAction& action : kCoreActions) {
        pushCoreAction(L, action);
        lua_setfield(L, -2, action.name);
    }
    return 1;
}

int coreAction(lua_State* L) {
    const std::string name = checkString(L, 2);
    for (const CoreAction& action : kCoreActions)
        if (name == action.name) {
            pushCoreAction(L, action);
            return 1;
        }
    lua_newtable(L);
    return 1;
}

struct Selected {
    std::vector<std::weak_ptr<Instance>> objects;
};

std::vector<InstanceRef> selected(const InstanceRef& selection) {
    std::vector<InstanceRef> out;
    for (const std::weak_ptr<Instance>& weak : stateOf<Selected>(selection).objects)
        if (InstanceRef object = weak.lock(); object && !object->destroyed)
            out.push_back(std::move(object));
    return out;
}

std::vector<InstanceRef> listArgument(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2))
        castError(L, 2, "Objects");
    std::vector<InstanceRef> out;
    std::unordered_set<const Instance*> seen;
    for (int i = 1, n = lua_objlen(L, 2); i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        if (InstanceRef object = toInstance(L, -1); object && seen.insert(object.get()).second)
            out.push_back(std::move(object));
        lua_pop(L, 1);
    }
    return out;
}

// by LeakD - leakd.fr
void select(lua_State* L, const InstanceRef& selection, const std::vector<InstanceRef>& next) {
    if (selected(selection) == next)
        return;
    stateOf<Selected>(selection).objects.assign(next.begin(), next.end());
    fire(L, selection, "SelectionChanged");
}

int getSelection(lua_State* L) {
    pushInstances(L, selected(self(L)));
    return 1;
}

int setSelection(lua_State* L) {
    select(L, self(L), listArgument(L));
    return 0;
}

int addToSelection(lua_State* L) {
    const InstanceRef selection = self(L);
    std::vector<InstanceRef> next = selected(selection);
    std::unordered_set<InstanceRef> there(next.begin(), next.end());
    for (const InstanceRef& object : listArgument(L))
        if (there.insert(object).second)
            next.push_back(object);
    select(L, selection, next);
    return 0;
}

int removeFromSelection(lua_State* L) {
    const InstanceRef selection = self(L);
    std::vector<InstanceRef> next = selected(selection);
    const std::vector<InstanceRef> given = listArgument(L);
    const std::unordered_set<InstanceRef> gone(given.begin(), given.end());
    std::erase_if(next, [&](const InstanceRef& object) { return gone.count(object) != 0; });
    select(L, selection, next);
    return 0;
}

template <bool Bindings>
int inputChildren(lua_State* L) {
    std::vector<InstanceRef> out;
    for (const InstanceRef& child : self(L)->children)
        if (child->isA(Bindings ? "InputBinding" : "InputAction"))
            out.push_back(child);
    pushInstances(L, out);
    return 1;
}

// leakd.fr
int setTextFromInput(lua_State* L) {
    writeProperty(L, self(L), "Text", checkString(L, 2));
    return 0;
}

int scrollToTop(lua_State* L) {
    const InstanceRef frame = self(L);
    const Variant at = readProperty(frame, "CanvasPosition");
    const Vector2* v = std::get_if<Vector2>(&at);
    writeProperty(L, frame, "CanvasPosition", Vector2{v ? v->x : 0, 0});
    return 0;
}

int soundState(lua_State* L) {
    const Instance& sound = *self(L);
    lua_pushstring(L, flag(sound, "Playing") ? "Playing" : services::number(sound, "TimePosition") > 0 ? "Paused" : "Stopped");
    return 1;
}

int setMenuIsOpen(lua_State* L) {
    const InstanceRef gui = self(L);
    const bool open = optBool(L, 2);
    if (flag(*gui, "MenuIsOpen") == open)
        return 0;
    setProperty(L, gui, "MenuIsOpen", open);
    fire(L, gui, open ? "MenuOpened" : "MenuClosed");
    return 0;
}

}

void openCoreMethods() {
    registerMethod("GuiService", "GetHardwareSafeViewport", hardwareSafeViewport);
    registerMethod("GuiService", "GetSafeZoneOffsets", safeZoneOffsets);
    registerMethod("GuiService", "GetResolutionScale", number<1>);
    registerMethod("GuiService", "GetAutoUIScaleHundredths", number<100>);
    registerMethod("GuiService", "GetEffectiveUIScaleHundredths", number<100>);
    registerMethod("GuiService", "GetRawScreenScale", number<1>);
    registerMethod("GuiService", "GetUIScaleOptions", scaleOptions);
    registerMethod("GuiService", "GetUiMessage", uiMessage);
    registerMethod("GuiService", "GetErrorMessage", noErrorMessage);
    registerMethod("GuiService", "GetErrorCode", noConnectionError);
    registerMethod("GuiService", "GetErrorType", noConnectionError);
    registerMethod("GuiService", "IsMemoryTrackerEnabled", always<true>);
    registerMethod("RunService", "GetRobloxVersion", robloxVersion);
    registerMethod("RunService", "GetCoreScriptVersion", coreScriptVersion);
    registerMethod("RunService", "GetRobloxClientChannel", clientChannel);
    registerMethod("RunService", "GetRobloxGuiFocused", always<false>);
    registerMethod("HttpService", "GetHttpEnabled", httpEnabled);
    registerMethod("Chat", "GetShouldUseLuaChat", always<true>);
    registerMethod("GuiService", "GetNotificationTypeList", notificationTypes);
    registerMethod("ContextActionService", "GetAllBoundCoreActionInfo", allCoreActions);
    registerMethod("ContextActionService", "GetBoundCoreActionInfo", coreAction);

// by Prostone
    registerMethod("GuiService", "SetMenuIsOpen", setMenuIsOpen);
    registerMethod("InputContext", "GetInputActions", inputChildren<false>);
    registerMethod("InputAction", "GetInputBindings", inputChildren<true>);
    registerMethod("InputAction", "GetPreferredBindingList", inputChildren<true>);
    for (const char* cls : {"TextLabel", "TextButton", "TextBox"})
        registerMethod(cls, "SetTextFromInput", setTextFromInput);
    registerMethod("ScrollingFrame", "ScrollToTop", scrollToTop);
    registerMethod("Sound", "GetPlaybackState", soundState);

    registerMethod("Selection", "Get", getSelection);
    registerMethod("Selection", "Set", setSelection);
    registerMethod("Selection", "Add", addToSelection);
    registerMethod("Selection", "Remove", removeFromSelection);
}

}
