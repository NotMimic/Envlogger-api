// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/input.h"

#include "exec/instances/common.h"

#include "api/api_db.h"
#include "datatypes/datatypes.h"
#include "engine/internal.h"
#include "engine/person.h"
#include "engine/scheduler.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <deque>
#include <functional>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace rbx::services {
void jumpRequested(lua_State* L);
void steeringKey(lua_State* L, const std::string& key, bool down);
void inputSeen(Env& env);
void worldClicked(lua_State* L, bool left, bool down, bool control);
void worldHovered(lua_State* L);
bool activatesTools(lua_State* L, const std::string& key);
void boundInput(lua_State* L, const std::vector<std::string>& held, const std::string& key, bool down);
char guiTyped(int code, bool shift);
bool guiTyping(Env& env);
bool guiType(lua_State* L, const std::string& text);
bool guiMouseWheelBy(lua_State* L, const InstanceRef& input, double x, double y, bool up, int steps);
}

namespace rbx::exec::instances {
namespace {

struct Message {
    enum Kind { KeyDown, KeyUp, ButtonDown, ButtonUp, Move, Wheel } kind;
    int code = 0;
    double amount = 0;
};

// Discord: prostone_hel - leakd.fr
struct InputState {
    std::map<std::string, InstanceRef> objects;
    std::map<int, InstanceRef> keys;
    std::map<int, InstanceRef> buttons;
    std::vector<std::string> held;
    std::map<int, Vector3> buttonAt;
    bool placed = false;
    double x = 0, y = 0;
    Point host, looked;
    std::vector<Message> messages;
    double wheelZ = 0;
    int lastType = -1;
    std::deque<std::function<void(lua_State*)>> events, texts;
    bool pumping = false;
    bool explorerHolds = false;
    std::vector<std::function<void(lua_State*)>> devices;
    Vector2 delta;
    double deltaTime = -1;
};

struct VirtualKey {
    int code;
    const char* name;
};
constexpr VirtualKey kVirtualKeys[] = {{0x08, "Backspace"}, {0x09, "Tab"}, {0x0C, "Clear"}, {0x0D, "Return"}, {0x10, "LeftShift"},
    {0x11, "LeftControl"}, {0x12, "LeftAlt"}, {0x13, "Pause"}, {0x14, "CapsLock"}, {0x1B, "Escape"}, {0x20, "Space"},
    {0x21, "PageUp"}, {0x22, "PageDown"}, {0x23, "End"}, {0x24, "Home"}, {0x25, "Left"}, {0x26, "Up"}, {0x27, "Right"},
    {0x28, "Down"}, {0x2C, "Print"}, {0x2D, "Insert"}, {0x2E, "Delete"}, {0x5B, "LeftSuper"}, {0x5C, "RightSuper"},
    {0x5D, "Menu"}, {0x6A, "KeypadMultiply"}, {0x6B, "KeypadPlus"}, {0x6D, "KeypadMinus"}, {0x6E, "KeypadPeriod"},
    {0x6F, "KeypadDivide"}, {0x90, "NumLock"}, {0x91, "ScrollLock"}, {0xA0, "LeftShift"}, {0xA1, "RightShift"},
    {0xA2, "LeftControl"}, {0xA3, "RightControl"}, {0xA4, "LeftAlt"}, {0xA5, "RightAlt"}, {0xBA, "Semicolon"}, {0xBB, "Equals"},
    {0xBC, "Comma"}, {0xBD, "Minus"}, {0xBE, "Period"}, {0xBF, "Slash"}, {0xC0, "Backquote"}, {0xDB, "LeftBracket"},
    {0xDC, "BackSlash"}, {0xDD, "RightBracket"}, {0xDE, "Quote"}};

std::string keyName(int code) {
    static const char* digits[] = {"Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine"};
    if (code >= '0' && code <= '9')
        return digits[code - '0'];
    if (code >= 'A' && code <= 'Z')
        return std::string(1, char(code));
    if (code >= 0x60 && code <= 0x69)
        return std::string("Keypad") + digits[code - 0x60];
    if (code >= 0x70 && code <= 0x7E)
        return "F" + std::to_string(code - 0x6F);
    for (const VirtualKey& key : kVirtualKeys)
        if (key.code == code)
            return key.name;
    return {};
}

// by LeakD - leakd.fr
int virtualKey(const std::string& name) {
    for (int code = 1; code < 256; ++code)
        if (keyName(code) == name)
            return code;
    return 0;
}

int enumNumber(const Variant& v) {
    const EnumValue* e = std::get_if<EnumValue>(&v);
    return e && e->item ? e->item->value : 0;
}

void lookForCursor(lua_State* L, InputState& state) {
    state.x = 960;
    state.y = 540;
    InstanceRef workspace = service(L, "Workspace");
    if (InstanceRef camera = workspace ? workspace->findFirstChildOfClass("Camera") : nullptr) {
        pushMember(L, camera, "ViewportSize");
        std::optional<Variant> value = dt::toVariant(L, -1);
        lua_pop(L, 1);
        if (value)
            if (const Vector2* size = std::get_if<Vector2>(&*value)) {
                state.x = std::floor(size->x / 2);
                state.y = std::floor(size->y / 2);
            }
    }
}

void placeCursor(lua_State* L, InputState& state) {
    if (state.placed)
        return;
    state.placed = true;
    lookForCursor(L, state);
    state.host = state.looked = {state.x, state.y};
}

void callMethod(lua_State* L, const InstanceRef& object, const char* method) {
    if (!object || !pushMember(L, object, method) || !lua_isfunction(L, -1))
        return;
    pushInstance(L, object);
    Quietly quietly(L);
    if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
        lua_pop(L, 1);
        lua_pushnil(L);
    }
}

// leakd.fr
InstanceRef mouseObject(lua_State* L) {
    static const bool available = [] {
        std::vector<std::string> names = registeredMethodNames();
        return std::find(names.begin(), names.end(), "Player:GetMouse") != names.end();
    }();
    InstanceRef player = available ? localPlayer(L) : nullptr;
    if (!player)
        return nullptr;
    int top = lua_gettop(L);
    callMethod(L, player, "GetMouse");
    InstanceRef mouse = lua_gettop(L) > top ? toInstance(L, -1) : nullptr;
    lua_settop(L, top);
    return mouse;
}

}

Variant enumItem(const char* enumName, const std::string& item) {
    const api::Enum* e = api::findEnum(enumName);
    const api::EnumItem* i = e ? e->byName(item) : nullptr;
    if (e && !i)
        i = e->byValue(0);
    return i ? Variant(EnumValue{e, i}) : Variant{};
}

double topInset(lua_State* L) {
    int top = lua_gettop(L);
    double inset = 58;
    callMethod(L, service(L, "GuiService"), "GetGuiInset");
    if (lua_gettop(L) > top) {
        std::optional<Variant> value = dt::toVariant(L, -1);
        if (value)
            if (const Vector2* size = std::get_if<Vector2>(&*value))
                inset = size->y;
    }
    lua_settop(L, top);
    return inset;
}

InstanceRef newInput(lua_State* L, const char* type, const std::string& key) {
    InstanceRef input = createInstance(envOf(L), "InputObject");
    input->properties["UserInputType"] = enumItem("UserInputType", type);
    input->properties["KeyCode"] = enumItem("KeyCode", key);
    input->properties["UserInputState"] = enumItem("UserInputState", "Begin");
    return input;
}

// by Prostone
InstanceRef keptInput(lua_State* L, const char* type, const std::string& key) {
    InstanceRef& input = moduleState<InputState>(L).objects[type + ("/" + key)];
    if (!input)
        input = newInput(L, type, key);
    return input;
}

namespace {

int lastInput(const InputState& state) {
    return state.lastType >= 0 ? state.lastType : enumNumber(enumItem("UserInputType", "MouseMovement"));
}

bool noteLastType(InputState& state, const InstanceRef& input) {
    Variant type = input->properties["UserInputType"];
    if (enumNumber(type) == lastInput(state))
        return false;
    state.lastType = enumNumber(type);
    return true;
}

void fireLastType(lua_State* L, const InstanceRef& input) {
    fireEvent(L, service(L, "UserInputService"), "LastInputTypeChanged", {input->properties["UserInputType"]});
}

int pumpInput(lua_State* L) {
    InputState& state = moduleState<InputState>(L);
    std::deque<std::function<void(lua_State*)>>& queue = state.events.empty() ? state.texts : state.events;
    if (queue.empty()) {
        state.pumping = false;
        return 0;
    }
    std::function<void(lua_State*)> action = std::move(queue.front());
    queue.pop_front();
    action(L);
    services::deferCall(envOf(L), pumpInput, 0);
    return 0;
}

void deliver(lua_State* L, std::function<void(lua_State*)> action, bool text = false) {
    InputState& state = moduleState<InputState>(L);
    std::deque<std::function<void(lua_State*)>>& queue = text ? state.texts : state.events;
    if (!fitsMemory(L, envOf(L), (queue.size() + 1) * sizeof(queue.front())))
        return;
    queue.push_back(std::move(action));
    if (!state.pumping) {
        state.pumping = true;
        services::deferCall(envOf(L), pumpInput, 0);
    }
}

// made by Prostone - leakd.fr
void fireInput(lua_State* L, const char* event, const InstanceRef& input, bool processed = false) {
    services::inputSeen(envOf(L));
    fireEvent(L, service(L, "UserInputService"), event, {input, processed});
}

void fireMouse(lua_State* L, const char* event) {
    fireEvent(L, mouseObject(L), event, {});
}

void fireMouseKey(lua_State* L, const char* event, const char* preferred, const std::string& name) {
    const int code = enumNumber(enumItem("KeyCode", name));
    if (code <= 0)
        return;
    InstanceRef mouse = mouseObject(L);
    std::string key(1, char(code & 0xFF));
    fireEvent(L, mouse, event, {key});
    fireEvent(L, mouse, preferred, {key});
}

Vector3 positionAt(lua_State* L, Point at, float z = 0) { return {float(at.x), float(at.y - topInset(L)), z}; }

Vector3 buttonDelta(lua_State* L, InputState& state, int button, const Vector3& now) {
    const auto last = state.buttonAt.find(button);
    const Vector3 was = last != state.buttonAt.end() ? last->second : Vector3{0, float(-topInset(L)), 0};
    state.buttonAt[button] = now;
    return {now.x - was.x, now.y - was.y, 0};
}

void passOn(lua_State* L, const InstanceRef& input, bool byGui, std::function<void(lua_State*, bool)> rest) {
    moduleState<InputState>(L).events.push_front(
        [input, byGui, rest = std::move(rest)](lua_State* T) { rest(T, byGui || services::contextAction(T, input)); });
}

void pressKey(lua_State* L, const std::string& name, int code, bool sent = false) {
    InputState& state = moduleState<InputState>(L);
    Variant key = enumItem("KeyCode", name);
    if (state.keys.count(enumNumber(key)))
        return;
    InstanceRef input = keptInput(L, "Keyboard", name);
    placeCursor(L, state);
    const Vector3 position{float(state.x), float(state.y), float(state.wheelZ)};
    state.keys[enumNumber(key)] = input;
    state.held.push_back(name);
    bool changed = !sent && !services::guiTyping(envOf(L)) && noteLastType(state, input);
    deliver(L, [input, code, changed, name, position, held = state.held](lua_State* T) {
        services::inputBecomes(T, input, "Begin", &position);
        if (changed)
            fireLastType(T, input);
        passOn(T, input, services::guiKey(T, input, code, false, true), [input, code, name, held](lua_State* U, bool processed) {
            fireInput(U, "InputBegan", input, processed);
            if (processed)
                return;
            fireMouseKey(U, "KeyDown", "InputBegan", name);
            services::boundInput(U, held, name, true);
            services::promptKey(U, name, true);
            if (code == 0x20)
                services::jumpRequested(U);
            services::steeringKey(U, name, true);
            if (services::activatesTools(U, name)) {
                fireMouse(U, "Button1Down");
                services::worldClicked(U, true, true, false);
            }
        });
    });
}

// LeakD Env Logger
bool controlHeld(const std::vector<std::string>& held) {
    return std::any_of(held.begin(), held.end(), [](const std::string& key) { return key == "LeftControl" || key == "RightControl"; });
}

bool shiftHeld(const InputState& state) {
    return state.keys.count(enumNumber(enumItem("KeyCode", "LeftShift"))) || state.keys.count(enumNumber(enumItem("KeyCode", "RightShift")));
}

void textInput(lua_State* L, const std::string& typed, bool sent = false) {
    if (typed.empty())
        return;
    InstanceRef input = newInput(L, "TextInput", "None");
    input->properties["UserInputState"] = enumItem("UserInputState", "Change");
    const bool changed = !sent && noteLastType(moduleState<InputState>(L), input);
    deliver(
        L,
        [input, typed, changed](lua_State* T) {
            if (changed)
                fireLastType(T, input);
            const bool processed = services::guiType(T, typed);
            fireInput(T, "InputChanged", input, processed);
        },
        true);
}

std::string typedBy(const InputState& state, int code) {
    if (controlHeld(state.held))
        return {};
    const char c = services::guiTyped(code, shiftHeld(state));
    return c ? std::string(1, c) : std::string();
}

void releaseKey(lua_State* L, const std::string& name, int code) {
    InputState& state = moduleState<InputState>(L);
    auto it = state.keys.find(enumNumber(enumItem("KeyCode", name)));
    if (it == state.keys.end())
        return;
    InstanceRef input = it->second;
    state.keys.erase(it);
    std::erase(state.held, name);
    deliver(L, [input, code, name, held = state.held](lua_State* T) {
        services::inputBecomes(T, input, "End");
        passOn(T, input, services::guiKey(T, input, code, false, false), [input, code, name, held](lua_State* U, bool processed) {
            fireInput(U, "InputEnded", input, processed);
            if (!processed)
                fireMouseKey(U, "KeyUp", "InputEnded", name);
            services::boundInput(U, held, name, false);
            services::promptKey(U, name, false);
            services::steeringKey(U, name, false);
            if (!processed && services::activatesTools(U, name)) {
                fireMouse(U, "Button1Up");
                services::worldClicked(U, true, false, false);
            }
        });
    });
}

// by LeakD
double inputNumber(lua_State* L, int idx, const char* function) {
    if (lua_isnone(L, idx))
        luaL_error(L, "missing argument #%d to '%s' (number expected)", idx, function);
    return numberArg(L, idx, function);
}

int keyArgument(lua_State* L, const char* function) {
    double code = inputNumber(L, 1, function);
    return std::isfinite(code) && code >= 0 && code < 256 ? int(code) : 0;
}

void readMessages(lua_State* L);

void post(lua_State* L, const Message& message) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    if (!fitsMemory(L, envOf(L), (state.messages.size() + 2) * sizeof(Message) + 1024))
        return;
    state.messages.push_back(message);
    if (state.messages.size() == 1)
        atNextFrame(L, readMessages);
}

int scanned(int code) {
    static constexpr std::pair<int, int> kSame[] = {{0x25, 0x64}, {0x26, 0x68}, {0x27, 0x66}, {0x28, 0x62}, {0x21, 0x69}, {0x22, 0x63},
        {0x23, 0x61}, {0x24, 0x67}, {0x2D, 0x60}, {0x2E, 0x6E}, {0xA3, 0xA2}, {0xA5, 0xA4}};
    for (const auto& [asked, seen] : kSame)
        if (code == asked)
            return seen;
    return code;
}

int keypress(lua_State* L) {
    post(L, {Message::KeyDown, scanned(keyArgument(L, "keypress"))});
    return 0;
}

int keyrelease(lua_State* L) {
    post(L, {Message::KeyUp, scanned(keyArgument(L, "keyrelease"))});
    return 0;
}

int keytap(lua_State* L) {
    const int code = scanned(keyArgument(L, "keytap"));
    post(L, {Message::KeyDown, code});
    post(L, {Message::KeyUp, code});
    return 0;
}

// Discord: prostone_hel - leakd.fr
int keyclick(lua_State* L) {
    const int code = scanned(keyArgument(L, "keyclick"));
    post(L, {Message::KeyDown, code});
    post(L, {Message::KeyUp, code});
    return 0;
}

struct Button {
    const char *type, *down, *up;
};
constexpr Button kButtons[] = {
    {"MouseButton1", "Button1Down", "Button1Up"}, {"MouseButton2", "Button2Down", "Button2Up"}, {"MouseButton3", nullptr, nullptr}};

constexpr const char* kBoundButtons[] = {"MouseLeftButton", "MouseRightButton", "MouseMiddleButton"};

bool reachButton(lua_State* L, const InstanceRef& input, Point at, int button, bool down) {
    return button < 3 && services::guiMouseButton(L, input, at.x, at.y, button, down);
}

void pressButton(lua_State* L, int button, Point at) {
    InputState& state = moduleState<InputState>(L);
    const Button& b = kButtons[button - 1];
    int number = enumNumber(enumItem("UserInputType", b.type));
    if (state.buttons.count(number))
        return;
    InstanceRef input = keptInput(L, b.type, "None");
    const Vector3 position = positionAt(L, at), delta = buttonDelta(L, state, number, position);
    state.buttons[number] = input;
    state.held.push_back(kBoundButtons[button - 1]);
    bool changed = noteLastType(state, input);
    deliver(L, [input, &b, changed, position, delta, button, at, held = state.held](lua_State* T) {
        services::inputBecomes(T, input, "Begin", &position, &delta, true);
        if (changed)
            fireLastType(T, input);
        passOn(T, input, reachButton(T, input, at, button, true), [input, &b, button, held](lua_State* U, bool processed) {
            fireInput(U, "InputBegan", input, processed);
            if (b.down && !processed)
                fireMouse(U, b.down);
            if (processed)
                return;
            services::boundInput(U, held, kBoundButtons[button - 1], true);
            if (button < 3)
                services::worldClicked(U, button == 1, true, controlHeld(held));
        });
    });
}

// by LeakD - leakd.fr
void releaseButton(lua_State* L, int button, Point at, bool always = false) {
    InputState& state = moduleState<InputState>(L);
    const Button& b = kButtons[button - 1];
    const int number = enumNumber(enumItem("UserInputType", b.type));
    auto it = state.buttons.find(number);
    if (it == state.buttons.end() && !always)
        return;
    InstanceRef input = it != state.buttons.end() ? it->second : keptInput(L, b.type, "None");
    if (it != state.buttons.end())
        state.buttons.erase(it);
    std::erase(state.held, kBoundButtons[button - 1]);
    bool changed = noteLastType(state, input);
    const Vector3 position = positionAt(L, at), delta = buttonDelta(L, state, number, position);
    deliver(L, [input, &b, changed, position, delta, button, at, held = state.held](lua_State* T) {
        services::inputBecomes(T, input, "End", &position, &delta, true);
        if (changed)
            fireLastType(T, input);
        passOn(T, input, reachButton(T, input, at, button, false), [input, &b, button, held](lua_State* U, bool processed) {
            fireInput(U, "InputEnded", input, processed);
            if (b.up && !processed)
                fireMouse(U, b.up);
            services::boundInput(U, held, kBoundButtons[button - 1], false);
            if (button < 3)
                services::worldClicked(U, button == 1, false, controlHeld(held));
        });
    });
}

Point cursor(lua_State* L) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    return {state.x, state.y};
}

int mouse1press(lua_State* L) {
    post(L, {Message::ButtonDown, 1});
    return 0;
}
int mouse1release(lua_State* L) {
    post(L, {Message::ButtonUp, 1});
    return 0;
}
int mouse1click(lua_State* L) {
    mouse1press(L);
    return mouse1release(L);
}
int mouse2press(lua_State* L) {
    post(L, {Message::ButtonDown, 2});
    return 0;
}
int mouse2release(lua_State* L) {
    post(L, {Message::ButtonUp, 2});
    return 0;
}
int mouse2click(lua_State* L) {
    mouse2press(L);
    return mouse2release(L);
}

// leakd.fr
double coordinate(double v) {
    return std::isfinite(v) ? std::clamp(v, -1e6, 1e6) : 0;
}

void moveTo(lua_State* L, double x, double y, bool sent = false) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    state.x = x;
    state.y = y;
    InstanceRef input = keptInput(L, "MouseMovement", "None");
    const Vector3 position = positionAt(L, {x, y});
    bool changed = !sent && noteLastType(state, input);
    deliver(L, [input, changed, position, x, y](lua_State* T) {
        const Vector3 still;
        services::inputBecomes(T, input, "Change", &position, &still);
        if (changed)
            fireLastType(T, input);
        passOn(T, input, services::guiMouseMoved(T, input, x, y), [input](lua_State* U, bool processed) {
            fireMouse(U, "Move");
            fireInput(U, "InputChanged", input, processed);
            if (!processed)
                services::worldHovered(U);
        });
    });
}

void movePointer(lua_State* L, double x, double y) {
    InputState& state = moduleState<InputState>(L);
    const Point to{std::trunc(coordinate(x)), std::trunc(coordinate(y))};
    if (to.x == state.host.x && to.y == state.host.y)
        return;
    post(L, {Message::Move});
    state.host = to;
}

int mousemoveabs(lua_State* L) {
    double x = inputNumber(L, 1, "mousemoveabs"), y = inputNumber(L, 2, "mousemoveabs");
    placeCursor(L, moduleState<InputState>(L));
    movePointer(L, x, y);
    return 0;
}

int mousemoverel(lua_State* L) {
    double dx = inputNumber(L, 1, "mousemoverel"), dy = inputNumber(L, 2, "mousemoverel");
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    movePointer(L, state.host.x + coordinate(dx), state.host.y + coordinate(dy));
    return 0;
}

// by Prostone
void scroll(lua_State* L, double z, Point at) {
    InputState& state = moduleState<InputState>(L);
    InstanceRef input = keptInput(L, "MouseWheel", "None");
    const Vector3 position = positionAt(L, at, float(z));
    bool changed = noteLastType(state, input);
    const bool up = z > 0;
    const int steps = int(std::min(std::ceil(std::fabs(z)), 100.0));
    deliver(L, [input, changed, up, steps, position, at](lua_State* T) {
        services::inputBecomes(T, input, "Change", &position);
        if (changed)
            fireLastType(T, input);
        passOn(T, input, services::guiMouseWheelBy(T, input, at.x, at.y, up, steps), [input, up](lua_State* U, bool processed) {
            fireInput(U, "InputChanged", input, processed);
            if (!processed)
                fireMouse(U, up ? "WheelForward" : "WheelBackward");
        });
    });
}

int mousescroll(lua_State* L) {
    const double delta = coordinate(inputNumber(L, 1, "mousescroll"));
    if (delta != 0)
        post(L, {Message::Wheel, 0, delta / 120});
    return 0;
}

void readMessages(lua_State* L) {
    InputState& state = moduleState<InputState>(L);
    const std::vector<Message> messages = std::exchange(state.messages, {});
    const size_t moves = std::count_if(messages.begin(), messages.end(), [](const Message& m) { return m.kind == Message::Move; });
    if (moves) {
        state.x = state.looked.x;
        state.y = state.looked.y;
    }
    state.looked = state.host;
    const Point at{state.x, state.y};
    bool down[4] = {};
    std::string typed;
    for (const Message& m : messages) {
        switch (m.kind) {
        case Message::KeyDown:
            pressKey(L, keyName(m.code), m.code);
            if (typed.size() < 4096)
                typed += typedBy(state, m.code);
            break;
        case Message::KeyUp: releaseKey(L, keyName(m.code), m.code); break;
        case Message::ButtonDown:
            if (!down[m.code])
                pressButton(L, m.code, at);
            down[m.code] = true;
            break;
        case Message::ButtonUp: releaseButton(L, m.code, at, down[m.code]); break;
        case Message::Wheel:
            scroll(L, m.amount, at);
            state.wheelZ = m.amount;
            break;
        case Message::Move: break;
        }
    }
    for (size_t i = 0; i < moves; ++i)
        moveTo(L, at.x, at.y);
    textInput(L, typed);
}

// made by Prostone - leakd.fr
int windowActive(lua_State* L) {
    lua_pushboolean(L, true);
    return 1;
}
int isgameactive(lua_State* L) {
    return windowActive(L);
}
int iswindowactive(lua_State* L) {
    return windowActive(L);
}

void mouseX(lua_State* L, const InstanceRef&) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    lua_pushnumber(L, std::floor(state.x));
}

void mouseY(lua_State* L, const InstanceRef&) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    lua_pushnumber(L, std::floor(state.y - topInset(L)));
}

int enumArgument(lua_State* L, const char* enumName) {
    if (lua_isnoneornil(L, 2))
        raiseError(L, "Argument 1 missing or nil");
    std::string got = lua_type(L, 2) == LUA_TNUMBER ? "double" : luaL_typename(L, 2);
    std::optional<Variant> value = dt::convert(L, 2, {api::TypeCategory::Enum, enumName});
    if (value)
        if (const EnumValue* e = std::get_if<EnumValue>(&*value); e && e->item)
            return e->item->value;
    if (lua_type(L, 2) != LUA_TNUMBER) {
        std::optional<Variant> other = dt::toVariant(L, 2);
        if (other)
            if (const EnumValue* e = std::get_if<EnumValue>(&*other); e && e->type)
                got = e->type->name;
    }
    raiseError(L, "Unable to cast " + got + " to " + enumName);
}

int isKeyDown(lua_State* L) {
    lua_pushboolean(L, moduleState<InputState>(L).keys.count(enumArgument(L, "KeyCode")) != 0);
    return 1;
}

// LeakD Env Logger
int isMouseButtonPressed(lua_State* L) {
    lua_pushboolean(L, moduleState<InputState>(L).buttons.count(enumArgument(L, "UserInputType")) != 0);
    return 1;
}

int pushInputs(lua_State* L, const std::map<int, InstanceRef>& inputs) {
    lua_createtable(L, int(inputs.size()), 0);
    int n = 0;
    for (const auto& [_, input] : inputs) {
        pushInstance(L, input);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int getKeysPressed(lua_State* L) {
    return pushInputs(L, moduleState<InputState>(L).keys);
}

int getMouseButtonsPressed(lua_State* L) {
    return pushInputs(L, moduleState<InputState>(L).buttons);
}

int getMouseLocation(lua_State* L) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    dt::push(L, Vector2{float(state.x), float(state.y)});
    return 1;
}

int getMouseDelta(lua_State* L) {
    const InputState& state = moduleState<InputState>(L);
    const bool now = state.deltaTime >= 0 && envOf(L).scheduler->time() - state.deltaTime < 1.0 / 120;
    dt::push(L, now ? state.delta : Vector2{0, 0});
    return 1;
}

int getLastInputType(lua_State* L) {
    const api::Enum* e = api::findEnum("UserInputType");
    const api::EnumItem* item = e ? e->byValue(lastInput(moduleState<InputState>(L))) : nullptr;
    dt::push(L, item ? Variant(EnumValue{e, item}) : Variant{});
    return 1;
}

void holdForExplorer(Env& env, double x, double y, bool down) {
    lua_State* L = env.L;
    InputState& state = moduleState<InputState>(L);
    const int button = enumNumber(enumItem("UserInputType", "MouseButton1"));
    state.placed = true;
    state.x = coordinate(x);
    state.y = coordinate(y);
    state.host = state.looked = {state.x, state.y};
    if (state.explorerHolds) {
        state.buttons.erase(button);
        state.explorerHolds = false;
    }
    if (!down || state.buttons.count(button))
        return;
    InstanceRef input = newInput(L, "MouseButton1", "Unknown");
    input->properties["Position"] = positionAt(L, {state.x, state.y});
    state.buttons[button] = input;
    state.explorerHolds = true;
}

// by LeakD
void noteExplored(lua_State* L, const InstanceRef& input, bool down) {
    InputState& state = moduleState<InputState>(L);
    int key = enumNumber(input->properties["KeyCode"]);
    if (down)
        state.keys.try_emplace(key, input);
    else if (auto held = state.keys.find(key); held != state.keys.end() && held->second == input)
        state.keys.erase(held);
    noteLastType(state, input);
}

void readDevices(lua_State* L) {
    for (const auto& send : std::exchange(moduleState<InputState>(L).devices, {}))
        send(L);
}
void device(lua_State* L, std::function<void(lua_State*)> send) {
    InputState& state = moduleState<InputState>(L);
    placeCursor(L, state);
    state.devices.push_back(std::move(send));
    if (state.devices.size() == 1)
        atNextFrame(L, readDevices);
}
void handMoves(lua_State* L, double x, double y) {
    device(L, [x, y](lua_State* T) {
        moveTo(T, x, y);
        InputState& state = moduleState<InputState>(T);
        state.host = state.looked = {x, y};
    });
}
void handPresses(lua_State* L, int button, bool down) {
    device(L, [button, down](lua_State* T) {
        if (down)
            pressButton(T, button, cursor(T));
        else
            releaseButton(T, button, cursor(T));
    });
}
void handKey(lua_State* L, const std::string& name, bool down) {
    device(L, [name, down](lua_State* T) {
        const int code = virtualKey(name);
        if (!down)
            return releaseKey(T, name, code);
        pressKey(T, name, code);
        textInput(T, typedBy(moduleState<InputState>(T), code));
    });
}
void handPastes(lua_State* L, const std::string& text) {
    device(L, [text](lua_State* T) {
        deliver(T, [text](lua_State* U) { services::guiType(U, text); }, true);
    });
}
void handRolls(lua_State* L, bool up) {
    device(L, [up](lua_State* T) { scroll(T, up ? 1 : -1, cursor(T)); });
}

// Discord: prostone_hel - leakd.fr
void open(Env& env) {
    gHands = {handMoves, handPresses, handKey, handPastes, handRolls};
    services::setGuiMouseHold(holdForExplorer);
    exploredInput = noteExplored;
    for (const char* name : {"ViewportSize", "GetMouse", "GetGuiInset"})
        ownString(env.L, name);
    defineGlobal(env, "keypress", keypress);
    defineGlobal(env, "keyrelease", keyrelease);
    defineGlobal(env, "keytap", keytap);
    defineGlobal(env, "keyclick", keyclick);
    defineGlobal(env, "mouse1click", mouse1click);
    defineGlobal(env, "mouse1press", mouse1press);
    defineGlobal(env, "mouse1release", mouse1release);
    defineGlobal(env, "mouse2click", mouse2click);
    defineGlobal(env, "mouse2press", mouse2press);
    defineGlobal(env, "mouse2release", mouse2release);
    defineGlobal(env, "mousemoveabs", mousemoveabs);
    defineGlobal(env, "mousemoverel", mousemoverel);
    defineGlobal(env, "mousescroll", mousescroll);
    defineGlobal(env, "isrbxactive", windowActive);
    defineGlobal(env, "isgameactive", isgameactive);
    defineGlobal(env, "iswindowactive", iswindowactive);

    registerProperty("Mouse", "X", mouseX, nullptr);
    registerProperty("Mouse", "Y", mouseY, nullptr);
    registerMethod("UserInputService", "IsKeyDown", isKeyDown);
    registerMethod("UserInputService", "IsMouseButtonPressed", isMouseButtonPressed);
    registerMethod("UserInputService", "GetKeysPressed", getKeysPressed);
    registerMethod("UserInputService", "GetMouseButtonsPressed", getMouseButtonsPressed);
    registerMethod("UserInputService", "GetMouseLocation", getMouseLocation);
    registerMethod("UserInputService", "GetMouseDelta", getMouseDelta);
    registerMethod("UserInputService", "GetLastInputType", getLastInputType);
}

const Module kModule{open};

}

void sendInput(lua_State* L, const InstanceRef& input, const char* event, std::function<bool(lua_State*)> reach,
    std::function<void(lua_State*, bool)> after) {
    bool changed = noteLastType(moduleState<InputState>(L), input);
    deliver(L, [input, event, changed, reach = std::move(reach), after = std::move(after)](lua_State* T) {
        if (changed)
            fireLastType(T, input);
        passOn(T, input, reach && reach(T), [input, event, after](lua_State* U, bool processed) {
            fireInput(U, event, input, processed);
            if (after)
                after(U, processed);
        });
    });
}

// by LeakD - leakd.fr
void sendKey(lua_State* L, const std::string& keyCode, bool down, bool counts) {
    const int code = virtualKey(keyCode);
    if (!down)
        return releaseKey(L, keyCode, code);
    pressKey(L, keyCode, code, !counts);
    textInput(L, typedBy(moduleState<InputState>(L), code), !counts);
}

void repeatKey(lua_State* L, const std::string& keyCode) {
    const InputState& state = moduleState<InputState>(L);
    auto it = state.keys.find(enumNumber(enumItem("KeyCode", keyCode)));
    if (it == state.keys.end() || !services::guiTyping(envOf(L)))
        return;
    const int code = virtualKey(keyCode);
    deliver(L, [input = it->second, code, typed = typedBy(state, code)](lua_State* T) {
        if (services::guiTyping(envOf(T))) {
            services::guiKey(T, input, code, false, true);
            services::guiType(T, typed);
        }
    });
}

void setPointer(lua_State* L, double x, double y) {
    InputState& state = moduleState<InputState>(L);
    state.placed = true;
    state.x = x;
    state.y = y;
    state.host = state.looked = {x, y};
}

bool buttonHeld(lua_State* L, int button) {
    return moduleState<InputState>(L).buttons.count(enumNumber(enumItem("UserInputType", kButtons[button - 1].type))) != 0;
}

void sendButton(lua_State* L, int button, bool down, Point at, bool always) {
    setPointer(L, at.x, at.y);
    if (down)
        pressButton(L, button, at);
    else
        releaseButton(L, button, at, always);
}

bool noteInputType(lua_State* L, const InstanceRef& input) { return noteLastType(moduleState<InputState>(L), input); }
void afterInput(lua_State* L, std::function<void(lua_State*)> action) { deliver(L, std::move(action)); }

// leakd.fr
void sendMove(lua_State* L, Point to) {
    moveTo(L, coordinate(to.x), coordinate(to.y), true);
    InputState& state = moduleState<InputState>(L);
    state.host = state.looked = {state.x, state.y};
}
void sendWheel(lua_State* L, bool up, Point at) { scroll(L, up ? 1 : -1, at); }

void sendDelta(lua_State* L, double dx, double dy) {
    const Point at = cursor(L);
    InstanceRef input = keptInput(L, "MouseMovement", "None");
    const Vector3 position = positionAt(L, at), delta{float(dx), float(dy), 0};
    sendInput(L, input, "InputChanged", [input, position, delta, dx, dy](lua_State* T) {
        services::inputBecomes(T, input, "Change", &position, &delta);
        InputState& state = moduleState<InputState>(T);
        state.delta = {float(dx), float(dy)};
        state.deltaTime = envOf(T).scheduler->time();
        return false;
    });
}

}
