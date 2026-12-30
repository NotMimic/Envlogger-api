// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <tuple>
#include <cstring>

namespace rbx::services {
namespace {

constexpr float kTopBar = 58.0f;

int nil(lua_State* L) {
    lua_pushnil(L);
    return 1;
}
int no(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}
int emptyList(lua_State* L) {
    lua_newtable(L);
    return 1;
}

int getPlatform(lua_State* L) {
    Variant platform = enumValue("Platform", envOf(L).config.platform.c_str());
    dt::push(L, platform.index() ? platform : enumValue("Platform", "Windows"));
    return 1;
}

int getLastInputType(lua_State* L) {
    dt::push(L, enumValue("UserInputType", "MouseMovement"));
    return 1;
}

int getMouseLocation(lua_State* L) {
    dt::push(L, Vector2{960, 540});
    return 1;
}

// Discord: prostone_hel - leakd.fr
int getMouseDelta(lua_State* L) {
    dt::push(L, Vector2{0, 0});
    return 1;
}

int isKeyDown(lua_State* L) {
    checkEnum(L, 2, "KeyCode");
    return no(L);
}

int isMouseButtonPressed(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    return no(L);
}

int gamepadQuery(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    return no(L);
}

int gamepadList(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    return emptyList(L);
}

constexpr const char* kGamepadKeys[] = {"ButtonX", "ButtonY", "ButtonA", "ButtonB", "ButtonR1", "ButtonL1", "ButtonR2",
    "ButtonL2", "ButtonR3", "ButtonL3", "ButtonStart", "ButtonSelect", "DPadLeft", "DPadRight", "DPadUp", "DPadDown",
    "Thumbstick1", "Thumbstick2"};

bool isGamepadKey(std::string_view name) {
    return std::find(std::begin(kGamepadKeys), std::end(kGamepadKeys), name) != std::end(kGamepadKeys);
}

int getStringForKeyCode(lua_State* L) {
    const api::EnumItem* key = checkEnum(L, 2, "KeyCode");
    static constexpr std::pair<std::string_view, const char*> symbols[] = {{"Zero", "0"}, {"One", "1"}, {"Two", "2"},
        {"Three", "3"}, {"Four", "4"}, {"Five", "5"}, {"Six", "6"}, {"Seven", "7"}, {"Eight", "8"}, {"Nine", "9"},
        {"Space", " "}, {"QuotedDouble", "'"}, {"Quote", "'"}, {"Hash", "3"}, {"Dollar", "4"}, {"Percent", "5"},
        {"Ampersand", "7"}, {"LeftParenthesis", "9"}, {"RightParenthesis", "0"}, {"Asterisk", "8"}, {"Plus", "="},
        {"Equals", "="}, {"Comma", ","}, {"LessThan", ","}, {"Minus", "-"}, {"Underscore", "-"}, {"Period", "."},
        {"GreaterThan", "."}, {"Slash", "/"}, {"Question", "/"}, {"At", "2"}, {"Colon", ";"}, {"Semicolon", ";"},
        {"LeftBracket", "["}, {"LeftCurly", "["}, {"BackSlash", "\\"}, {"Pipe", "\\"}, {"RightBracket", "]"},
        {"RightCurly", "]"}, {"Caret", "6"}, {"Backquote", "`"}, {"Tilde", "`"}, {"KeypadMinus", "-"},
        {"KeypadPlus", "+"}, {"Print", "*"}};
    std::string_view name = key->name;
    std::string_view text = name.size() == 1 || isGamepadKey(name) ? name : std::string_view();
    for (const auto& [item, symbol] : symbols)
        if (item == name)
            text = symbol;
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

// by LeakD - leakd.fr
int getImageForKeyCode(lua_State* L) {
    std::string_view name = checkEnum(L, 2, "KeyCode")->name;
    std::string image =
        isGamepadKey(name) ? "rbxasset://textures/ui/Controls/DefaultController/" + std::string(name) + "@2x.png" : "";
    lua_pushlstring(L, image.data(), image.size());
    return 1;
}

struct NavigationGamepads {
    bool off[8] = {};
};

int gamepadIndex(const api::EnumItem& type) {
    const std::string_view name = type.name;
    return name.size() == 8 && name.starts_with("Gamepad") ? name[7] - '1' : -1;
}

int isNavigationGamepad(lua_State* L) {
    const int index = gamepadIndex(*checkEnum(L, 2, "UserInputType"));
    lua_pushboolean(L, index >= 0 && index < 8 && !stateOf<NavigationGamepads>(self(L)).off[index]);
    return 1;
}

int getNavigationGamepads(lua_State* L) {
    const NavigationGamepads& gamepads = stateOf<NavigationGamepads>(self(L));
    lua_newtable(L);
    for (int i = 0, n = 0; i < 8; ++i)
        if (!gamepads.off[i]) {
            dt::push(L, enumValue("UserInputType", ("Gamepad" + std::to_string(i + 1)).c_str()));
            lua_rawseti(L, -2, ++n);
        }
    return 1;
}

int supportedGamepadKeyCodes(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    return emptyList(L);
}

int gamepadKeyQuery(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    checkEnum(L, 3, "KeyCode");
    return no(L);
}

// leakd.fr
int deviceMotion(lua_State* L) {
    pushInstance(L, make(envOf(L), nullptr, "InputObject"));
    return 1;
}

int deviceRotation(lua_State* L) {
    deviceMotion(L);
    dt::push(L, CFrame{});
    return 2;
}

int getUserCFrame(lua_State* L) {
    checkEnum(L, 2, "UserCFrame");
    dt::push(L, CFrame{});
    return 1;
}

int setNavigationGamepad(lua_State* L) {
    const int index = gamepadIndex(*checkEnum(L, 2, "UserInputType"));
    const bool on = optBool(L, 3);
    if (index >= 0 && index < 8)
        stateOf<NavigationGamepads>(self(L)).off[index] = !on;
    return 0;
}

struct Action {
    std::string name, title, description, image;
    int function, inputs;
    uint32_t id;
    double priority;
    bool touchButton;
    bool hasInputs;
    int order;
    std::vector<std::string> keys;
    bool ran = false;
};
struct ActionData {
    std::set<int> activating;
    std::vector<Action> actions;
    int explorations = 0;
};
constexpr int kPlayerModuleActions = 12;

void release(lua_State* L, const Action& a) {
    lua_unref(L, a.function);
    lua_unref(L, a.inputs);
}

// by Prostone
bool runAction(lua_State* L, Action& action, const InstanceRef& input) {
    Env& env = envOf(L);
    const Variant phase = getProperty(*input, "UserInputState");
    const EnumValue* state = std::get_if<EnumValue>(&phase);
    action.ran = action.ran || (state && std::string_view(state->item->name) != "Cancel");
    const uint32_t id = action.id;
    lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
    threadInfo(co).scope = id;
    lua_getref(co, action.function);
    lua_pushlstring(co, action.name.data(), action.name.size());
    dt::push(co, getProperty(*input, "UserInputState"));
    pushInstance(co, input);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = id;
    enter.target = "BindAction " + action.name;
    logEvent(co, std::move(enter));
    env.scheduler->resume(co, L, 3);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = id;
    logEvent(co, std::move(leave));
    bool passed = false;
    if (lua_status(co) == LUA_OK && lua_gettop(co) >= 1)
        if (std::optional<Variant> result = dt::toVariant(co, 1))
            if (const EnumValue* e = std::get_if<EnumValue>(&*result))
                passed = std::string_view(e->type->name) == "ContextActionResult" && std::string_view(e->item->name) == "Pass";
    lua_pop(L, 1);
    return !passed;
}

void cancelAction(lua_State* L, Action& action) {
    const InstanceRef input = make(envOf(L), nullptr, "InputObject");
    input->properties["UserInputState"] = enumValue("UserInputState", "Cancel");
    input->properties["UserInputType"] = enumValue("UserInputType", "None");
    input->properties["KeyCode"] = enumValue("KeyCode", api::findEnum("KeyCode")->byValue(0)->name);
    runAction(L, action, input);
}

void removeActions(lua_State* L, const InstanceRef& service, const std::string* name) {
    std::vector<Action> gone;
    std::vector<Action>& actions = stateOf<ActionData>(service).actions;
    if (!name)
        gone.swap(actions);
    else if (const auto it = std::find_if(actions.begin(), actions.end(), [&](const Action& a) { return a.name == *name; }); it != actions.end()) {
        gone.push_back(std::move(*it));
        actions.erase(it);
    }
    for (Action& action : gone) {
        cancelAction(L, action);
        release(L, action);
    }
}

// made by Prostone - leakd.fr
constexpr std::pair<std::string_view, std::string_view> kPlayerActions[] = {{"CharacterForward", "W"}, {"CharacterForward", "Up"},
    {"CharacterBackward", "S"}, {"CharacterBackward", "Down"}, {"CharacterLeft", "A"}, {"CharacterRight", "D"}, {"CharacterJump", "Space"}};

bool answers(lua_State* L, const Action& action, const InstanceRef& input) {
    Variant key = getProperty(*input, "KeyCode"), type = getProperty(*input, "UserInputType");
    const EnumValue *k = std::get_if<EnumValue>(&key), *t = std::get_if<EnumValue>(&type);
    if (!k || !t)
        return false;
    lua_getref(L, action.inputs);
    const int list = lua_gettop(L), n = lua_objlen(L, list);
    bool found = false;
    for (int i = 1; i <= n && !found; ++i) {
        lua_rawgeti(L, list, i);
        if (lua_type(L, -1) == LUA_TSTRING) {
            std::string name = lua_tostring(L, -1);
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
            found = name == k->item->name;
        } else if (std::optional<Variant> v = dt::toVariant(L, -1)) {
            if (const EnumValue* e = std::get_if<EnumValue>(&*v))
                found = (e->item == k->item && k->item->value != 0) || e->item == t->item
                    || (std::string_view(e->type->name) == "PlayerActions"
                        && std::find(std::begin(kPlayerActions), std::end(kPlayerActions), std::pair<std::string_view, std::string_view>{e->item->name, k->item->name})
                            != std::end(kPlayerActions));
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return found;
}

void exploreAction(Env& env, const InstanceRef& service, uint32_t id) {
    lua_State* L = env.L;
    for (Action& a : stateOf<ActionData>(service).actions) {
        if (a.id != id || a.ran || (env.observer && !env.observer->explores(L, a.function)))
            continue;
        InstanceRef input = make(env, nullptr, "InputObject");
        input->properties["UserInputState"] = enumValue("UserInputState", "Begin");
        input->properties["UserInputType"] = enumValue("UserInputType", "Keyboard");
        input->properties["KeyCode"] = enumValue("KeyCode", "E");
        lua_getref(L, a.inputs);
        lua_rawgeti(L, -1, 1);
        std::optional<Variant> first = dt::toVariant(L, -1);
        lua_pop(L, 2);
        if (const EnumValue* e = first ? std::get_if<EnumValue>(&*first) : nullptr) {
            if (std::string_view(e->type->name) == "KeyCode")
                input->properties["KeyCode"] = *e;
            for (const auto& [action, key] : kPlayerActions)
                if (action == e->item->name) {
                    input->properties["KeyCode"] = enumValue("KeyCode", std::string(key).c_str());
                    break;
                }
        }
        runAction(L, a, input);
        return;
    }
}

// LeakD Env Logger
bool isHotkey(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TSTRING)
        return true;
    std::optional<Variant> v = dt::toVariant(L, idx);
    const EnumValue* e = v ? std::get_if<EnumValue>(&*v) : nullptr;
    if (!e)
        return false;
    const std::string_view type = e->type->name;
    return type == "KeyCode" || type == "UserInputType" || type == "PlayerActions";
}

std::vector<std::string> hotkeys(lua_State* L, const Action& action) {
    std::vector<std::string> out;
    lua_getref(L, action.inputs);
    const int list = lua_gettop(L);
    for (int i = 1, n = lua_objlen(L, list); i <= n; ++i) {
        lua_rawgeti(L, list, i);
        if (lua_type(L, -1) == LUA_TSTRING) {
            std::string name = lua_tostring(L, -1);
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::toupper(c)); });
            out.push_back("KeyCode." + name);
        } else if (std::optional<Variant> v = dt::toVariant(L, -1)) {
            if (const EnumValue* e = std::get_if<EnumValue>(&*v)) {
                out.push_back(std::string(e->type->name) + "." + e->item->name);
                for (const auto& [asked, key] : kPlayerActions)
                    if (std::string_view(e->type->name) == "PlayerActions" && asked == e->item->name)
                        out.push_back("KeyCode." + std::string(key));
            }
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return out;
}

bool shares(const std::string& key, const Action& other) {
    auto typeOf = [](std::string_view name) -> std::string_view {
        if (!name.starts_with("KeyCode."))
            return {};
        name.remove_prefix(8);
        const bool pad = name.starts_with("Button") || name.starts_with("DPad") || name.starts_with("Thumbstick");
        return pad ? "UserInputType.Gamepad1" : "UserInputType.Keyboard";
    };
    return std::any_of(other.keys.begin(), other.keys.end(), [&](const std::string& its) { return its == key || its == typeOf(key) || typeOf(its) == key; });
}

// by LeakD
void boundOver(lua_State* L, const InstanceRef& service, uint32_t id) {
    std::vector<Action>& actions = stateOf<ActionData>(service).actions;
    const auto of = [&](uint32_t which) { return std::find_if(actions.begin(), actions.end(), [&](const Action& a) { return a.id == which; }); };
    const std::string name = of(id)->name;
    std::vector<uint32_t> told;
    for (const std::string& key : of(id)->keys) {
        const Action* first = nullptr;
        for (const Action& a : actions)
            if (a.id != id && shares(key, a) && (!first || std::pair(a.priority, a.order) > std::pair(first->priority, first->order)))
                first = &a;
        if (first && first->name != name && std::find(told.begin(), told.end(), first->id) == told.end())
            told.push_back(first->id);
    }
    for (const uint32_t which : told)
        if (const auto it = of(which); it != actions.end())
            cancelAction(L, *it);
    const auto old = std::find_if(actions.begin(), actions.end(), [&](const Action& a) { return a.name == name && a.id != id; });
    if (old == actions.end())
        return;
    Action gone = std::move(*old);
    actions.erase(old);
    cancelAction(L, gone);
    release(L, gone);
}

int bind(lua_State* L, const char* method, bool withPriority) {
    InstanceRef service = self(L);
    Action action;
    action.name = checkString(L, 2);
    checkFunction(L, 3);
    action.touchButton = optBool(L, 4);
    const double priority = withPriority ? checkNumber(L, 5, "int") : 2000;
    action.priority = std::isnan(priority) ? 0 : std::trunc(std::clamp(priority, -2147483648.0, 2147483647.0));
    const std::string who = "ContextActionService:BindAction";
    if (action.name.empty())
        raiseError(L, who + " called with an empty actionName");
    for (int i = withPriority ? 6 : 5; i <= lua_gettop(L); ++i)
        if (!isHotkey(L, i))
            raiseError(L, who + " called with an invalid hotkey (should be either Enum.KeyCode, Enum.UserInputType or string)");
    ActionData& data = stateOf<ActionData>(service);
    Env& env = envOf(L);
    int first = withPriority ? 6 : 5;
    int top = lua_gettop(L);
    lua_createtable(L, std::max(0, top - first + 1), 0);
    for (int i = first; i <= top; ++i) {
        lua_pushvalue(L, i);
        lua_rawseti(L, -2, i - first + 1);
    }
    action.inputs = lua_ref(L, -1);
    lua_pop(L, 1);
    lua_pushvalue(L, 3);
    action.function = lua_ref(L, -1);
    lua_pop(L, 1);
    action.id = env.nextCallbackId++;
    action.hasInputs = top >= first;
    action.keys = hotkeys(L, action);
    int highest = kPlayerModuleActions;
    for (const Action& a : data.actions)
        if (a.name != action.name)
            highest = std::max(highest, a.order);
    action.order = highest + 1;
    data.actions.push_back(action);
    const uint32_t bound = action.id;

// Discord: prostone_hel - leakd.fr
    log::Event e;
    e.kind = log::Kind::Connect;
    e.seq = env.nextSeq++;
    e.callbackId = action.id;
    e.receiver = log::capture(L, 1);
    e.member = method;
    e.target = e.receiver.text + ":" + method;
    for (int i = 2; i <= std::min(top, 12); ++i)
        e.args.push_back(log::capture(L, i));
    logEvent(L, std::move(e));
    if (data.explorations < 1000) {
        ++data.explorations;
        env.explorations.push_back([service, id = action.id](Env& env) { exploreAction(env, service, id); });
    }
    boundOver(L, service, bound);
    return 0;
}

int bindAction(lua_State* L) { return bind(L, "BindAction", false); }
int bindActionAtPriority(lua_State* L) { return bind(L, "BindActionAtPriority", true); }

int unbindAction(lua_State* L) {
    const std::string name = checkString(L, 2);
    removeActions(L, self(L), &name);
    return 0;
}

int unbindAllActions(lua_State* L) {
    removeActions(L, self(L), nullptr);
    return 0;
}

void pushInfo(lua_State* L, const Action& a) {
    lua_createtable(L, 0, 8);
    if (a.hasInputs) {
        lua_getref(L, a.inputs);
        lua_setfield(L, -2, "inputTypes");
    }
    if (a.touchButton) {
        lua_pushboolean(L, true);
        lua_setfield(L, -2, "createTouchButton");
    }
    lua_pushnumber(L, a.priority);
    lua_setfield(L, -2, "priorityLevel");
    lua_pushnumber(L, a.order);
    lua_setfield(L, -2, "stackOrder");
    for (const auto& [key, value] : {std::pair<const char*, const std::string&>{"title", a.title},
             {"description", a.description}, {"image", a.image}})
        if (!value.empty()) {
            lua_pushlstring(L, value.data(), value.size());
            lua_setfield(L, -2, key);
        }
}

// by LeakD - leakd.fr
int getAllBoundActionInfo(lua_State* L) {
    const ActionData& data = stateOf<ActionData>(self(L));
    lua_createtable(L, 0, int(data.actions.size()));
    for (const Action& a : data.actions) {
        lua_pushlstring(L, a.name.data(), a.name.size());
        pushInfo(L, a);
        lua_rawset(L, -3);
    }
    return 1;
}

int getBoundActionInfo(lua_State* L) {
    const ActionData& data = stateOf<ActionData>(self(L));
    std::string name = checkString(L, 2);
    for (const Action& a : data.actions)
        if (a.name == name) {
            pushInfo(L, a);
            return 1;
        }
    lua_newtable(L);
    return 1;
}

int setActionText(lua_State* L, std::string Action::*member) {
    ActionData& data = stateOf<ActionData>(self(L));
    std::string name = checkString(L, 2), value = checkString(L, 3);
    for (Action& a : data.actions)
        if (a.name == name)
            a.*member = value;
    return 0;
}

int setTitle(lua_State* L) { return setActionText(L, &Action::title); }
int setDescription(lua_State* L) { return setActionText(L, &Action::description); }
int setImage(lua_State* L) { return setActionText(L, &Action::image); }

int setPosition(lua_State* L) {
    checkString(L, 2);
    return 0;
}

int getCurrentLocalToolIcon(lua_State* L) {
    const InstanceRef model = character(envOf(L)), tool = model ? model->findFirstChildOfClass("Tool") : nullptr;
    const std::string icon = tool ? text(*tool, "TextureId") : std::string();
    lua_pushlstring(L, icon.data(), icon.size());
    return 1;
}

// leakd.fr
template <bool Bind>
int bindActivate(lua_State* L) {
    const std::string_view type = checkEnum(L, 2, "UserInputType")->name;
    if (type != "Keyboard" && !type.starts_with("Gamepad"))
        return 0;
    std::set<int>& keys = stateOf<ActionData>(self(L)).activating;
    for (int i = 3; i <= lua_gettop(L); ++i) {
        const int key = checkEnum(L, i, "KeyCode")->value;
        if (Bind)
            keys.insert(key);
        else
            keys.erase(key);
    }
    return 0;
}

struct GuiData {
    bool emotesOpen = false, pausedNotification = true, inspectMenu = true;
    int notifications = 0;
    std::map<std::string, int> shown;
    std::weak_ptr<Instance> selected;
    double selectedAt = 0;
};

int getGuiInset(lua_State* L) {
    dt::push(L, Vector2{0, kTopBar});
    dt::push(L, Vector2{0, 0});
    return 2;
}

int getScreenResolution(lua_State* L) {
    const InstanceRef world = getService(envOf(L), "Workspace");
    const InstanceRef camera = world ? link(*world, "CurrentCamera") : nullptr;
    const Variant size = camera ? getProperty(*camera, "ViewportSize") : Variant{};
    const Vector2* window = std::get_if<Vector2>(&size);
    dt::push(L, window ? Vector2{window->x, window->y - float(kTopBar)} : Vector2{});
    return 1;
}

int isTenFootInterface(lua_State* L) {
    const std::string& platform = envOf(L).config.platform;
    lua_pushboolean(L, platform == "XBoxOne" || platform == "PS4" || platform == "PS5");
    return 1;
}

// by Prostone
bool keepSelection(lua_State* L, const InstanceRef& gui, Variant& value) {
    const InstanceRef before = link(*gui, "SelectedObject");
    const InstanceRef* chosen = std::get_if<InstanceRef>(&value);
    const InstanceRef now = chosen ? *chosen : nullptr;
    InstanceRef screens = now;
    while (screens && !screens->isA("PlayerGui"))
        screens = screens->parent.lock();
    if (now && !screens && now->isA("GuiObject") && !now->destroyed)
        raiseError(L, "Cannot set GuiService.SelectedObject to " + now->name + " because it is not a descendant of a PlayerGui");
    stateOf<GuiData>(gui).selected = before;
    stateOf<GuiData>(gui).selectedAt = envOf(L).scheduler ? envOf(L).scheduler->time() : 0;
    if (before == now)
        return true;
    const Variant direction = enumValue("GuiNavigationDirection", "None");
    if (before)
        fire(L, before, "SelectionLost", {direction});
    if (now)
        fire(L, now, "SelectionGained", {direction});
    return true;
}

bool inSight(Env& env, const InstanceRef& object) {
    InstanceRef layer = object;
    while (layer && !layer->isA("LayerCollector"))
        layer = layer->parent.lock();
    const GuiRect at = guiRect(env, object), in = layer ? guiRect(env, layer) : GuiRect{};
    return at.x + at.width >= in.x && at.y + at.height >= in.y && at.x <= in.x + in.width && at.y <= in.y + in.height;
}

bool selectable(Env& env, const InstanceRef& object) {
    return object->isA("GuiObject") && flag(*object, "Selectable") && guiShown(env, object) && inSight(env, object);
}

InstanceRef insteadOf(Env& env, const InstanceRef& gone, InstanceRef screen) {
    while (screen && !screen->isA("LayerCollector"))
        screen = screen->parent.lock();
    if (!screen)
        return nullptr;
    std::vector<InstanceRef> all;
    screen->collectDescendants(all);
    InstanceRef best;
    double least = 0;
    for (const InstanceRef& object : all) {
        if (object == gone || !selectable(env, object))
            continue;
        const GuiRect at = guiRect(env, object);
        if (const double away = std::hypot(at.x, at.y + kTopBar); !best || away < least)
            best = object, least = away;
    }
    return best;
}

// made by Prostone - leakd.fr
void selectionMoved(lua_State* L, const InstanceRef& gui, const Variant&) {
    Env& env = envOf(L);
    GuiData& data = stateOf<GuiData>(gui);
    const InstanceRef before = data.selected.lock(), now = link(*gui, "SelectedObject");
    if (before == now)
        return;
    guiSelected(L, before, now);
    if (now && now->isA("GuiButton") && !now->destroyed && (!flag(*now, "Selectable") || !inSight(env, now)))
        setProperty(L, gui, "SelectedObject", insteadOf(env, now, now));
    std::vector<InstanceRef> told;
    for (const InstanceRef& end : {before, now})
        for (InstanceRef at = end; at; at = at->parent.lock())
            if (at->isA("GuiBase2d") && std::find(told.begin(), told.end(), at) == told.end())
                told.push_back(at);
    for (const InstanceRef& at : told)
        fire(L, at, "SelectionChanged", {at == now, before, now});
}

void selectionLost(lua_State* L, const InstanceRef& object, const InstanceRef& where) {
    Env& env = envOf(L);
    const InstanceRef gui = getService(env, "GuiService");
    if (!gui || !object->isA("GuiButton") || link(*gui, "SelectedObject") != object || !env.scheduler ||
        stateOf<GuiData>(gui).selectedAt == env.scheduler->time())
        return;
    setProperty(L, gui, "SelectedObject", insteadOf(env, object, where));
}
void selectedChanged(lua_State* L, const InstanceRef& object, const Variant&) {
    if (!flag(*object, "Visible") || !flag(*object, "Selectable"))
        selectionLost(L, object, object);
}

void firstToSelect(Env& env, const InstanceRef& parent, InstanceRef& best) {
    for (const InstanceRef& child : std::vector<InstanceRef>(parent->children)) {
        if (child->isA("GuiObject") && (!best || number(*child, "SelectionOrder") < number(*best, "SelectionOrder")) && selectable(env, child))
            best = child;
        firstToSelect(env, child, best);
    }
}

int selectUnder(lua_State* L) {
    const InstanceRef parent = checkObject(L, 2);
    Env& env = envOf(L);
    InstanceRef screens = parent;
    while (screens && !screens->isA("PlayerGui"))
        screens = screens->parent.lock();
    if (!screens)
        return 0;
    InstanceRef best;
    firstToSelect(env, parent, best);
    if (best)
        setProperty(L, self(L), "SelectedObject", best);
    return 0;
}

// LeakD Env Logger
int closeInspectMenu(lua_State*) {
    return 0;
}

int inspectPlayer(lua_State* L) {
    checkNumber(L, 2, "int64");
    return 0;
}

void notify(lua_State* L, int info, const char* name) {
    ownString(L, name);
    lua_rawgetfield(L, info, name);
    const int fn = lua_gettop(L);
    if (lua_isfunction(L, fn)) {
        Env& env = envOf(L);
        lua_State* co = env.newScriptThread(env.L, threadInfo(L).identity);
        threadInfo(co).script = threadInfo(L).script;
        threadInfo(co).scope = threadInfo(L).scope;
        lua_pushvalue(L, fn);
        lua_xmove(L, co, 1);
        env.scheduler->defer(co, 0);
        lua_pop(env.L, 1);
    }
    lua_pop(L, 1);
}

int sendNotification(lua_State* L) {
    if (!lua_istable(L, 2))
        castError(L, 2, "Dictionary");
    GuiData& data = stateOf<GuiData>(self(L));
    if (data.shown.size() >= 1000) {
        lua_pushliteral(L, "");
        return 1;
    }
    std::string id = std::to_string(++data.notifications);
    data.shown[id] = lua_ref(L, 2);
    notify(L, 2, "OnDisplay");
    lua_pushlstring(L, id.data(), id.size());
    return 1;
}

int dismissNotification(lua_State* L) {
    GuiData& data = stateOf<GuiData>(self(L));
    auto it = data.shown.find(checkString(L, 2));
    const bool found = it != data.shown.end();
    if (found) {
        lua_getref(L, it->second);
        lua_unref(L, it->second);
        data.shown.erase(it);
        notify(L, lua_gettop(L), "OnDismiss");
    }
    lua_pushboolean(L, found);
    return 1;
}

// by LeakD
template <bool GuiData::*member>
int getGuiFlag(lua_State* L) {
    lua_pushboolean(L, stateOf<GuiData>(self(L)).*member);
    return 1;
}
template <bool GuiData::*member>
int setGuiFlag(lua_State* L) {
    stateOf<GuiData>(self(L)).*member = optBool(L, 2);
    return 0;
}

struct CoreData {
    std::map<std::string, int> values;
    std::vector<std::string> disabled;
};

constexpr const char* kSetCore[] = {"ChatActive", "ChatBarDisabled", "ChatMakeSystemMessage", "ChatWindowPosition",
    "ChatWindowSize", "ResetButtonCallback", "SendNotification", "TopbarEnabled", "DevConsoleVisible",
    "PointsNotificationsActive", "BadgesNotificationsActive", "AvatarContextMenuEnabled", "AddAvatarContextMenuOption",
    "RemoveAvatarContextMenuOption", "AvatarContextMenuTarget", "AvatarContextMenuTheme", "CoreGuiChatConnections",
    "PromptSendFriendRequest", "PromptUnfriend", "PromptBlockPlayer", "PromptUnblockPlayer", "VRLaserPointerMode",
    "VREnableControllerModels"};
constexpr std::pair<std::string_view, const char*> kPrompts[] = {{"PromptSendFriendRequest", "friend"}, {"PromptUnfriend", "unfriend"},
    {"PromptBlockPlayer", "block"}, {"PromptUnblockPlayer", "block"}};

bool coreTakes(lua_State* L, const std::string& name) {
    const bool boolean = lua_isboolean(L, 3);
    if (name == "PointsNotificationsActive" || name == "BadgesNotificationsActive" || name == "TopbarEnabled" || name == "ChatBarDisabled")
        return boolean;
    if (name == "DevConsoleVisible" && !boolean)
        raiseError(L, "DevConsoleVisible must be given a boolean value.");
    const InstanceRef given = toInstance(L, 3);
    if (name == "ResetButtonCallback" && !boolean && !(given && given->isA("BindableEvent")))
        warnOutput(L, "ResetButtonCallback must be set to a BindableEvent or a boolean");
    if (name == "AvatarContextMenuEnabled" && !boolean) {
        lua_pushboolean(L, lua_toboolean(L, 3));
        lua_replace(L, 3);
    }
    for (const auto& [prompt, word] : kPrompts)
        if (name == prompt) {
            if (!given || !given->isA("Player"))
                raiseError(L, "Invalid argument to " + name);
            if (given == localPlayer(envOf(L)))
                raiseError(L, name + ": A user can not " + word + " themselves!");
        }
    return true;
}
struct CoreDefault {
    const char* name;
    bool value;
};
constexpr CoreDefault kGetCore[] = {{"ChatActive", true}, {"ChatBarDisabled", false}, {"TopbarEnabled", true},
    {"DevConsoleVisible", false}, {"PointsNotificationsActive", true}, {"BadgesNotificationsActive", true},
    {"AvatarContextMenuEnabled", false}};

// Discord: prostone_hel - leakd.fr
int setCore(lua_State* L) {
    CoreData& data = stateOf<CoreData>(self(L));
    std::string name = checkString(L, 2);
    if (std::none_of(std::begin(kSetCore), std::end(kSetCore), [&](const char* n) { return name == n; }))
        raiseError(L, "SetCore: " + name + " has not been registered by the CoreScripts");
    if (name == "ChatActive")
        return 0;
    lua_settop(L, 3);
    if (!coreTakes(L, name))
        return 0;
    auto it = data.values.find(name);
    if (it != data.values.end()) {
        lua_unref(L, it->second);
        data.values.erase(it);
    }
    if (!lua_isnil(L, 3))
        data.values[name] = lua_ref(L, 3);
    return 0;
}

constexpr const char* kCoreEvents[] = {"PlayerBlockedEvent", "PlayerUnblockedEvent", "PlayerMutedEvent", "PlayerUnmutedEvent",
    "PlayerFriendedEvent", "PlayerUnfriendedEvent"};

int getCore(lua_State* L) {
    CoreData& data = stateOf<CoreData>(self(L));
    std::string name = checkString(L, 2);
    if (name == "GetBlockedUserIds") {
        lua_newtable(L);
        return yieldWith(L, 0, 1);
    }
    if (std::any_of(std::begin(kCoreEvents), std::end(kCoreEvents), [&](const char* n) { return name == n; })) {
        auto [it, first] = data.values.try_emplace(name, 0);
        if (first) {
            pushInstance(L, make(envOf(L), nullptr, "BindableEvent"));
            it->second = lua_ref(L, -1);
            lua_pop(L, 1);
        }
        lua_getref(L, it->second);
        return yieldWith(L, 0, 1);
    }
    auto entry = std::find_if(std::begin(kGetCore), std::end(kGetCore), [&](const CoreDefault& d) { return name == d.name; });
    if (entry == std::end(kGetCore))
        raiseError(L, "GetCore: " + name + " has not been registered by the CoreScripts");
    auto it = data.values.find(name);
    if (it != data.values.end())
        lua_getref(L, it->second);
    else
        lua_pushboolean(L, entry->value);
    return yieldWith(L, 0, 1);
}

// by LeakD - leakd.fr
int setCoreGuiEnabled(lua_State* L) {
    CoreData& data = stateOf<CoreData>(self(L));
    const api::EnumItem* type = checkEnum(L, 2, "CoreGuiType");
    bool enabled = optBool(L, 3);
    if (std::string_view(type->name) == "All") {
        data.disabled.clear();
        if (!enabled)
            for (const api::EnumItem& item : api::findEnum("CoreGuiType")->all())
                data.disabled.push_back(item.name);
    } else {
        std::erase(data.disabled, type->name);
        std::erase(data.disabled, "All");
        if (!enabled)
            data.disabled.push_back(type->name);
    }
    fire(L, self(L), "CoreGuiChangedSignal", {enumValue("CoreGuiType", type->name), enabled});
    return 0;
}

int getCoreGuiEnabled(lua_State* L) {
    const CoreData& data = stateOf<CoreData>(self(L));
    const api::EnumItem* type = checkEnum(L, 2, "CoreGuiType");
    bool enabled = std::string_view(type->name) == "All"
                       ? data.disabled.empty()
                       : std::find(data.disabled.begin(), data.disabled.end(), type->name) == data.disabled.end();
    lua_pushboolean(L, enabled);
    return 1;
}

}

bool activatesTools(lua_State* L, const std::string& key) {
    const api::EnumItem* item = api::findEnum("KeyCode")->byName(key);
    return item && stateOf<ActionData>(getService(envOf(L), "ContextActionService")).activating.count(item->value);
}

bool contextAction(lua_State* L, const InstanceRef& input) {
    Env& env = envOf(L);
    InstanceRef service = env.game ? env.game->findFirstChildOfClass("ContextActionService") : nullptr;
    if (!service || !service->state)
        return false;
    ActionData& data = stateOf<ActionData>(service);
    std::vector<std::tuple<double, int, uint32_t>> bound;
    for (const Action& a : data.actions)
        if (a.hasInputs && answers(L, a, input))
            bound.emplace_back(std::isfinite(a.priority) ? a.priority : 0, a.order, a.id);
    std::sort(bound.rbegin(), bound.rend());
    for (const auto& [priority, order, id] : bound) {
        auto it = std::find_if(data.actions.begin(), data.actions.end(), [&, id = id](const Action& a) { return a.id == id; });
        if (it != data.actions.end() && runAction(L, *it, input))
            return true;
    }
    return false;
}

// leakd.fr
void selectionLeft(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from) {
    const InstanceRef gui = getService(envOf(L), "GuiService"), selected = gui ? link(*gui, "SelectedObject") : nullptr;
    if (selected && std::find(subtree.begin(), subtree.end(), selected) != subtree.end())
        selectionLost(L, selected, from);
}

void openInput(Env&) {
    registerMethod("UserInputService", "GetPlatform", getPlatform);
    registerMethod("UserInputService", "GetLastInputType", getLastInputType);
    registerMethod("UserInputService", "GetMouseLocation", getMouseLocation);
    registerMethod("UserInputService", "GetMouseDelta", getMouseDelta);
    registerMethod("UserInputService", "IsKeyDown", isKeyDown);
    registerMethod("UserInputService", "IsMouseButtonPressed", isMouseButtonPressed);
    registerMethod("UserInputService", "GetKeysPressed", emptyList);
    registerMethod("UserInputService", "GetMouseButtonsPressed", emptyList);
    registerMethod("UserInputService", "GetConnectedGamepads", emptyList);
    registerMethod("UserInputService", "GetNavigationGamepads", getNavigationGamepads);
    registerMethod("UserInputService", "GetGamepadConnected", gamepadQuery);
    registerMethod("UserInputService", "GetGamepadState", gamepadList);
    registerMethod("UserInputService", "GetStringForKeyCode", getStringForKeyCode);
    registerMethod("UserInputService", "GetImageForKeyCode", getImageForKeyCode);
    registerMethod("UserInputService", "GetSupportedGamepadKeyCodes", supportedGamepadKeyCodes);
    registerMethod("UserInputService", "GamepadSupports", gamepadKeyQuery);
    registerMethod("UserInputService", "IsGamepadButtonDown", gamepadKeyQuery);
    registerMethod("UserInputService", "IsNavigationGamepad", isNavigationGamepad);
    registerMethod("UserInputService", "SetNavigationGamepad", setNavigationGamepad);
    registerMethod("UserInputService", "GetDeviceAcceleration", deviceMotion);
    registerMethod("UserInputService", "GetDeviceGravity", deviceMotion);
    registerMethod("UserInputService", "GetDeviceRotation", deviceRotation);
    registerMethod("UserInputService", "GetUserCFrame", getUserCFrame);
    registerMethod("UserInputService", "RecenterUserHeadCFrame", [](lua_State*) { return 0; });

    registerMethod("ContextActionService", "BindAction", bindAction);
    registerMethod("ContextActionService", "BindActionAtPriority", bindActionAtPriority);
    registerMethod("ContextActionService", "UnbindAction", unbindAction);
    registerMethod("ContextActionService", "UnbindAllActions", unbindAllActions);
    registerMethod("ContextActionService", "GetAllBoundActionInfo", getAllBoundActionInfo);
    registerMethod("ContextActionService", "GetBoundActionInfo", getBoundActionInfo);
    registerMethod("ContextActionService", "SetTitle", setTitle);
    registerMethod("ContextActionService", "SetDescription", setDescription);
    registerMethod("ContextActionService", "SetImage", setImage);
    registerMethod("ContextActionService", "SetPosition", setPosition);
    registerMethod("ContextActionService", "GetButton", nil);
    registerMethod("ContextActionService", "GetCurrentLocalToolIcon", getCurrentLocalToolIcon);
    registerMethod("ContextActionService", "BindActivate", bindActivate<true>);
    registerMethod("ContextActionService", "UnbindActivate", bindActivate<false>);

// by Prostone
    registerMethod("GuiService", "GetGuiInset", getGuiInset);
    registerMethod("GuiService", "GetScreenResolution", getScreenResolution);
    registerMethod("GuiService", "IsTenFootInterface", isTenFootInterface);
    registerMethod("GuiService", "CloseInspectMenu", closeInspectMenu);
    registerMethod("GuiService", "Select", selectUnder);
    registerPropertyRule("GuiService", "SelectedObject", keepSelection);
    registerPropertyHook("GuiService", "SelectedObject", selectionMoved);
    for (const char* property : {"Visible", "Selectable"})
        registerPropertyHook("GuiObject", property, selectedChanged);
    registerMethod("GuiService", "InspectPlayerFromUserId", inspectPlayer);
    registerMethod("GuiService", "SendNotification", sendNotification);
    registerMethod("GuiService", "DismissNotification", dismissNotification);
    registerMethod("GuiService", "GetEmotesMenuOpen", getGuiFlag<&GuiData::emotesOpen>);
    registerMethod("GuiService", "SetEmotesMenuOpen", setGuiFlag<&GuiData::emotesOpen>);
    registerMethod("GuiService", "GetGameplayPausedNotificationEnabled", getGuiFlag<&GuiData::pausedNotification>);
    registerMethod("GuiService", "SetGameplayPausedNotificationEnabled", setGuiFlag<&GuiData::pausedNotification>);
    registerMethod("GuiService", "GetInspectMenuEnabled", getGuiFlag<&GuiData::inspectMenu>);
    registerMethod("GuiService", "SetInspectMenuEnabled", setGuiFlag<&GuiData::inspectMenu>);

    registerMethod("StarterGui", "SetCore", setCore);
    registerMethod("StarterGui", "GetCore", getCore, finishYield);
    registerMethod("StarterGui", "SetCoreGuiEnabled", setCoreGuiEnabled);
    registerMethod("StarterGui", "GetCoreGuiEnabled", getCoreGuiEnabled);
}

}
