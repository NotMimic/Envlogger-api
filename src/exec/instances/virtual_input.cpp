// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"
#include "exec/instances/input.h"

#include "api/api_db.h"
#include "datatypes/datatypes.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace rbx::exec::instances {
namespace {

using services::checkEnum;
using services::checkNumber;
using services::checkString;
using services::optBool;
using services::self;

constexpr double kFurthest = 1'000'000;
constexpr size_t kMaxFingers = 32;
constexpr size_t kMaxText = 200'000;
constexpr int kMaxGamepads = 8;

using Action = std::function<void(lua_State*)>;

int runWaiting(lua_State* L);

class InputQueue : public Ambient {
public:
    std::deque<Action> waiting;
    size_t bytes = 0;

// by Prostone
    double next(double now) override { return waiting.empty() ? std::numeric_limits<double>::infinity() : now; }
    bool wanted(double) override { return !waiting.empty(); }
    void advance(lua_State* L, double) override {
        if (!waiting.empty())
            services::deferCall(envOf(L), runWaiting, 0);
    }
};

struct VirtualState {
    std::shared_ptr<InputQueue> queue;
    std::map<int, bool> buttons;
    std::set<int> pressed;
    std::optional<Point> move;
    int wheel = 0;
    Point wheelAt;
    bool touched = false;
    std::set<double> down;
    std::map<double, InstanceRef> fingers;
    std::map<int, int> gamepads;
    std::map<int, std::set<std::string>> pushed;

    ~VirtualState() {
        if (queue)
            queue->waiting.clear();
    }
};

int runWaiting(lua_State* L) {
    VirtualState& state = moduleState<VirtualState>(L);
    state.buttons.clear();
    std::shared_ptr<InputQueue> queue = state.queue;
    queue->bytes = 0;
    services::guiFrameInput(envOf(L));
    for (int steps = std::exchange(state.wheel, 0); steps != 0; steps -= steps > 0 ? 1 : -1)
        sendWheel(L, steps > 0, state.wheelAt);
    for (size_t n = queue->waiting.size(); n > 0; --n) {
        Action action = std::move(queue->waiting.front());
        queue->waiting.pop_front();
        action(L);
    }
    state.pressed.clear();
    if (const std::optional<Point> to = std::exchange(state.move, std::nullopt))
        sendMove(L, *to);
    if (std::exchange(state.touched, false))
        afterInput(L, services::guiTouchGestures);
    return 0;
}

// made by Prostone - leakd.fr
void nextFrame(lua_State* L, Action action, size_t held = 0) {
    VirtualState& state = moduleState<VirtualState>(L);
    if (!state.queue) {
        state.queue = std::make_shared<InputQueue>();
        envOf(L).scheduler->addAmbient(state.queue);
    }
    InputQueue& queue = *state.queue;
    if (!fitsMemory(L, envOf(L), queue.bytes + held + 256))
        return;
    queue.bytes += held + 256;
    queue.waiting.push_back(std::move(action));
}

[[noreturn]] void refuse(lua_State* L, const char* method, const std::string& why) {
    raiseError(L, std::string("VirtualInput::") + method + ": " + why);
}

Vector2 vectorArgument(lua_State* L, int idx) {
    std::optional<Variant> value = dt::toVariant(L, idx);
    const Vector2* v = value ? std::get_if<Vector2>(&*value) : nullptr;
    if (!v)
        services::castError(L, idx, "Vector2");
    return *v;
}

Point positionArgument(lua_State* L, int idx, const char* method) {
    Vector2 v = vectorArgument(L, idx);
    Point at{v.x, v.y};
    Variant property = getProperty(*self(L), "ScreenInsets");
    const EnumValue* insets = std::get_if<EnumValue>(&property);
    std::string_view area = insets && insets->item ? insets->item->name : "None";
    if (area == "CoreUISafeInsets")
        at.y += topInset(L);
    else if (area == "TopbarSafeInsets")
        at.x += 208;
    if (!std::isfinite(at.x) || !std::isfinite(at.y) || std::abs(at.x) > kFurthest || std::abs(at.y) > kFurthest)
        refuse(L, method, "position is out of range.");
    return at;
}

bool inCoreGui(lua_State* L, const InstanceRef& object) {
    InstanceRef core = service(L, "CoreGui");
    return object && core && object->isDescendantOf(core.get());
}

// LeakD Env Logger
void requireOwnGui(lua_State* L, Point at, const char* method) {
    Env& env = envOf(L);
    for (const InstanceRef& screen : services::guiScreens(env)) {
        if (!inCoreGui(L, screen))
            continue;
        for (const InstanceRef& object : services::guiObjectsAt(env, screen, at.x, at.y - topInset(L)))
            if (object->isA("GuiButton") || object->isA("TextBox") || services::flag(*object, "Active"))
                refuse(L, method, "position is over CoreGui.");
    }
}

InstanceRef focusedTextBox(lua_State* L) {
    int top = lua_gettop(L);
    InstanceRef input = service(L, "UserInputService"), box;
    if (pushMember(L, input, "GetFocusedTextBox") && lua_isfunction(L, -1)) {
        pushInstance(L, input);
        ThreadInfo& info = threadInfo(L);
        bool internal = info.internal;
        info.internal = true;
        if (lua_pcall(L, 1, 1, 0) == LUA_OK)
            box = toInstance(L, -1);
        info.internal = internal;
    }
    lua_settop(L, top);
    return box;
}

void requireOwnFocus(lua_State* L, const char* method) {
    if (inCoreGui(L, focusedTextBox(L)))
        refuse(L, method, "CoreGui has keyboard focus.");
}

void sendText(lua_State* L, std::string text) {
    InstanceRef input = newInput(L, "TextInput", "None");
    input->properties["UserInputState"] = enumItem("UserInputState", "Change");
    sendInput(L, input, "InputChanged", [text = std::move(text)](lua_State* T) {
        return services::guiType(T, text);
    });
}

void sendPointer(lua_State* L, Point at, double wheel, Vector2 pan, double pinch) {
    if (wheel != 0)
        sendWheel(L, wheel > 0, at);
    InstanceRef input = newInput(L, "MouseWheel", "None");
    fireEvent(L, service(L, "UserInputService"), "PointerAction", {wheel, pan, pinch, false});
}

// by LeakD
void sendTouch(lua_State* L, double id, const std::string& state, Point at) {
    std::map<double, InstanceRef>& fingers = moduleState<VirtualState>(L).fingers;
    const Vector3 position{float(at.x), float(at.y - topInset(L)), 0};
    const bool begins = state == "Begin", ends = state == "End";
    auto held = fingers.find(id);
    InstanceRef finger = begins ? newInput(L, "Touch", "None") : held != fingers.end() ? held->second : nullptr;
    if (!finger)
        return;
    if (begins) {
        finger->properties["Position"] = position;
        fingers[id] = finger;
    } else if (ends) {
        fingers.erase(id);
    }
    const bool newType = noteInputType(L, finger);
    moduleState<VirtualState>(L).touched = true;
    sendInput(
        L, finger, begins ? "InputBegan" : ends ? "InputEnded" : "InputChanged",
        [finger, id, state, position, at, begins, ends, newType](lua_State* T) {
            const Variant before = finger->properties["Position"];
            const Vector3* from = std::get_if<Vector3>(&before);
            const Vector3 delta = from ? Vector3{position.x - from->x, position.y - from->y, 0} : Vector3{};
            services::inputBecomes(T, finger, state.c_str(), &position, &delta);
            return services::guiTouch(T, finger, id, at.x, at.y, begins ? 0 : ends ? 2 : 1, newType);
        },
        [finger, begins, ends](lua_State* T, bool processed) {
            fireEvent(T, service(T, "UserInputService"), begins ? "TouchStarted" : ends ? "TouchEnded" : "TouchMoved",
                {finger, processed});
        });
}

void keyLater(lua_State* L, const std::string& key, bool pressed, bool repeated, bool counts = true) {
    nextFrame(L, [=](lua_State* T) {
        if (repeated)
            repeatKey(T, key);
        else
            sendKey(T, key, pressed, counts);
    });
}
void buttonLater(lua_State* L, int button, bool down, Point at, bool always = false) {
    moduleState<VirtualState>(L).buttons[button] = down;
    nextFrame(L, [=](lua_State* T) {
        if (!down || moduleState<VirtualState>(T).pressed.insert(button).second)
            sendButton(T, button, down, at, always);
    });
}
void moveLater(lua_State* L, Point to) {
    moduleState<VirtualState>(L).move = to;
    nextFrame(L, [](lua_State*) {});
}
void deltaLater(lua_State* L, double x, double y) {
    nextFrame(L, [x = std::isfinite(x) ? x : 0, y = std::isfinite(y) ? y : 0](lua_State* T) { sendDelta(T, x, y); });
}
void wheelLater(lua_State* L, bool up, Point at) {
    VirtualState& state = moduleState<VirtualState>(L);
    state.wheel += up ? 1 : -1;
    state.wheelAt = at;
    nextFrame(L, [](lua_State*) {});
}
void textLater(lua_State* L, std::string text) {
    if (text.size() > kMaxText)
        text.resize(kMaxText);
    const size_t size = text.size();
    nextFrame(L, [text = std::move(text)](lua_State* T) { sendText(T, text); }, size);
}
void touchLater(lua_State* L, double id, const std::string& state, Point at) {
    std::set<double>& down = moduleState<VirtualState>(L).down;
    if (state == "Begin")
        down.insert(id);
    else if (state == "End")
        down.erase(id);
    nextFrame(L, [=](lua_State* T) { sendTouch(T, id, state, at); });
}

// Discord: prostone_hel - leakd.fr
int sendKeyMethod(lua_State* L) {
    const bool pressed = optBool(L, 2), repeated = optBool(L, 4);
    const std::string key = checkEnum(L, 3, "KeyCode")->name;
    if (key == "Escape")
        refuse(L, "SendKey", "key is bound to a core action.");
    static const std::set<std::string> kRepeat{"Backspace", "Delete", "Left", "Right", "Up", "Down"};
    if (repeated && !kRepeat.contains(key))
        refuse(L, "SendKey", "isRepeatedKey is only valid for text manipulation keys.");
    requireOwnFocus(L, "SendKey");
    keyLater(L, key, pressed, repeated);
    return 0;
}

int sendMouseButton(lua_State* L) {
    const Point at = positionArgument(L, 2, "SendMouseButton");
    const int button = checkEnum(L, 3, "UserInputType")->value + 1;
    const bool down = optBool(L, 4);
    if (button < 1 || button > 3)
        refuse(L, "SendMouseButton", "unsupported button type.");
    requireOwnGui(L, at, "SendMouseButton");
    const std::map<int, bool>& asked = moduleState<VirtualState>(L).buttons;
    if (auto it = asked.find(button); (it != asked.end() ? it->second : buttonHeld(L, button)) == down)
        refuse(L, "SendMouseButton", "duplicate button state.");
    buttonLater(L, button, down, at);
    return 0;
}

int sendMousePosition(lua_State* L) {
    const Point at = positionArgument(L, 2, "SendMousePosition");
    requireOwnGui(L, at, "SendMousePosition");
    moveLater(L, at);
    return 0;
}

int sendMouseDelta(lua_State* L) {
    const Vector2 delta = vectorArgument(L, 2);
    Variant behavior = getProperty(*service(L, "UserInputService"), "MouseBehavior");
    const EnumValue* e = std::get_if<EnumValue>(&behavior);
    if (!e || !e->item || std::string_view(e->item->name) == "Default")
        refuse(L, "SendMouseDelta", "cursor is not locked.");
    deltaLater(L, delta.x, delta.y);
    return 0;
}

int sendPointerAction(lua_State* L) {
    const Point at = positionArgument(L, 2, "SendPointerAction");
    if (!lua_istable(L, 3))
        services::castError(L, 3, "Dictionary");
    auto amount = [&](const char* name) {
        lua_rawgetfield(L, 3, name);
        double n = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0;
        lua_pop(L, 1);
        return std::isfinite(n) ? n : 0;
    };
    const double wheel = amount("Wheel"), pinch = amount("Pinch");
    lua_rawgetfield(L, 3, "Pan");
    const Vector2 pan = lua_isnil(L, -1) ? Vector2{} : vectorArgument(L, lua_gettop(L));
    lua_pop(L, 1);
    if (wheel == 0 && pinch == 0 && pan.x == 0 && pan.y == 0)
        return 0;
    requireOwnGui(L, at, "SendPointerAction");
    nextFrame(L, [=](lua_State* T) { sendPointer(T, at, wheel, pan, pinch); });
    return 0;
}

// by LeakD - leakd.fr
int sendTextInput(lua_State* L) {
    requireOwnFocus(L, "SendTextInput");
    textLater(L, checkString(L, 2));
    return 0;
}

int sendTouchMethod(lua_State* L) {
    const double id = checkNumber(L, 2, "int");
    const std::string state = checkEnum(L, 3, "UserInputState")->name;
    const Point at = positionArgument(L, 4, "SendTouch");
    const std::set<double>& down = moduleState<VirtualState>(L).down;
    if (!(id > 0))
        refuse(L, "SendTouch", "touchId must be positive.");
    if (state != "Begin" && state != "Change" && state != "End")
        refuse(L, "SendTouch", "unsupported touch state.");
    if ((state == "Begin") == down.contains(id))
        refuse(L, "SendTouch", "duplicate touch state.");
    if (state == "Begin" && down.size() >= kMaxFingers)
        refuse(L, "SendTouch", "too many touches.");
    if (state == "Begin")
        requireOwnGui(L, at, "SendTouch");
    touchLater(L, id, state, at);
    return 0;
}

Point pointArgument(lua_State* L, int idx) {
    auto pixel = [&](int i) {
        double v = checkNumber(L, i);
        return std::isfinite(v) ? std::clamp(v, -kFurthest, kFurthest) : 0.0;
    };
    return {pixel(idx), pixel(idx + 1)};
}

int sendKeyEvent(lua_State* L) {
    const std::string key = checkEnum(L, 3, "KeyCode")->name;
    keyLater(L, key, optBool(L, 2), optBool(L, 4) && optBool(L, 2), false);
    return 0;
}

int sendMouseButtonEvent(lua_State* L) {
    const Point at = pointArgument(L, 2);
    const double button = checkNumber(L, 4, "int"), repeats = lua_isnumber(L, 7) ? lua_tonumber(L, 7) : 1;
    const bool down = optBool(L, 5);
    if (button >= 0 && button < 3 && !(down && repeats > 1))
        buttonLater(L, int(button) + 1, down, at, true);
    return 0;
}

// leakd.fr
int sendMouseMoveEvent(lua_State* L) {
    moveLater(L, pointArgument(L, 2));
    return 0;
}

int sendMouseMoveDeltaEvent(lua_State* L) {
    const Point delta = pointArgument(L, 2);
    deltaLater(L, delta.x, delta.y);
    return 0;
}

int sendMouseWheelEvent(lua_State* L) {
    wheelLater(L, optBool(L, 4), pointArgument(L, 2));
    return 0;
}

int sendScroll(lua_State* L) {
    const Point delta = pointArgument(L, 4);
    if (delta.y != 0)
        wheelLater(L, delta.y > 0, pointArgument(L, 2));
    return 0;
}

int sendTextInputCharacterEvent(lua_State* L) {
    textLater(L, checkString(L, 2));
    return 0;
}

int sendTouchEvent(lua_State* L) {
    const double id = checkNumber(L, 2, "int64"), state = checkNumber(L, 3, "int");
    const std::set<double>& down = moduleState<VirtualState>(L).down;
    const bool begins = state == 0;
    if ((state == 0 || state == 1 || state == 2) && id == id && down.contains(id) != begins && down.size() < 1000)
        touchLater(L, id, begins ? "Begin" : state == 1 ? "Change" : "End", pointArgument(L, 4));
    return 0;
}

InstanceRef reading(lua_State* L, const char* type, double x, double y, double z) {
    InstanceRef input = newInput(L, type, "None");
    input->properties["UserInputState"] = enumItem("UserInputState", "Change");
    input->properties["Position"] = Vector3{float(x), float(y), float(z)};
    return input;
}

int sendAccelerometerEvent(lua_State* L) {
    fireEvent(L, service(L, "UserInputService"), "DeviceAccelerationChanged",
        {reading(L, "Accelerometer", checkNumber(L, 2), checkNumber(L, 3), checkNumber(L, 4))});
    return 0;
}

// by Prostone
int sendGravityEvent(lua_State* L) {
    fireEvent(L, service(L, "UserInputService"), "DeviceGravityChanged",
        {reading(L, "Accelerometer", checkNumber(L, 2), checkNumber(L, 3), checkNumber(L, 4))});
    return 0;
}

int sendGyroscopeEvent(lua_State* L) {
    double x = checkNumber(L, 2), y = checkNumber(L, 3), z = checkNumber(L, 4), w = checkNumber(L, 5);
    const double size = std::sqrt(x * x + y * y + z * z + w * w);
    if (!(size > 1e-6) || !std::isfinite(size))
        x = y = z = 0, w = 1;
    else
        x /= size, y /= size, z /= size, w /= size;
    CFrame turn;
    const double r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 2 * (x * y + z * w),
        1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)};
    std::transform(std::begin(r), std::end(r), std::begin(turn.r), [](double v) { return float(v); });
    fireEvent(L, service(L, "UserInputService"), "DeviceRotationChanged", {reading(L, "Gyro", x, y, z), turn});
    return 0;
}

std::string gamepadName(int number) { return "Gamepad" + std::to_string(number); }

int gamepadConnect(lua_State* L) {
    std::map<int, int>& gamepads = moduleState<VirtualState>(L).gamepads;
    const int device = int(std::clamp(checkNumber(L, 2, "int"), -2e9, 2e9));
    if (gamepads.contains(device))
        return 0;
    for (int number = 1; number <= kMaxGamepads; ++number)
        if (std::none_of(gamepads.begin(), gamepads.end(), [&](const auto& g) { return g.second == number; })) {
            gamepads[device] = number;
            setProperty(L, service(L, "UserInputService"), "GamepadEnabled", true);
            fireEvent(L, service(L, "UserInputService"), "GamepadConnected", {enumItem("UserInputType", gamepadName(number))});
            break;
        }
    return 0;
}

int gamepadDisconnect(lua_State* L) {
    VirtualState& state = moduleState<VirtualState>(L);
    auto it = state.gamepads.find(int(std::clamp(checkNumber(L, 2, "int"), -2e9, 2e9)));
    if (it == state.gamepads.end())
        return 0;
    const int number = it->second;
    state.gamepads.erase(it);
    state.pushed.erase(number);
    setProperty(L, service(L, "UserInputService"), "GamepadEnabled", !state.gamepads.empty());
    fireEvent(L, service(L, "UserInputService"), "GamepadDisconnected", {enumItem("UserInputType", gamepadName(number))});
    return 0;
}

// made by Prostone - leakd.fr
int gamepadArgument(lua_State* L) {
    const std::map<int, int>& gamepads = moduleState<VirtualState>(L).gamepads;
    auto it = gamepads.find(int(std::clamp(checkNumber(L, 2, "int"), -2e9, 2e9)));
    return it == gamepads.end() ? 0 : it->second;
}

int gamepadButton(lua_State* L) {
    const int number = gamepadArgument(L);
    const std::string key = checkEnum(L, 3, "KeyCode")->name;
    const bool down = checkNumber(L, 4, "int") != 0;
    if (!number)
        return 0;
    std::set<std::string>& pushed = moduleState<VirtualState>(L).pushed[number];
    if (pushed.contains(key) == down)
        return 0;
    if (down)
        pushed.insert(key);
    else
        pushed.erase(key);
    InstanceRef input = keptInput(L, gamepadName(number).c_str(), key);
    sendInput(L, input, down ? "InputBegan" : "InputEnded", [input, down](lua_State* T) {
        const Vector3 position{0, 0, down ? 1.0f : 0.0f};
        services::inputBecomes(T, input, down ? "Begin" : "End", &position);
        return false;
    });
    services::promptKey(L, key, down);
    return 0;
}

int gamepadAxis(lua_State* L) {
    const int number = gamepadArgument(L);
    const std::string key = checkEnum(L, 3, "KeyCode")->name;
    const Vector3 position{float(checkNumber(L, 4)), float(checkNumber(L, 5)), float(checkNumber(L, 6))};
    if (!number)
        return 0;
    InstanceRef input = keptInput(L, gamepadName(number).c_str(), key);
    sendInput(L, input, "InputChanged", [input, position](lua_State* T) {
        services::inputBecomes(T, input, "Change", &position);
        return false;
    });
    return 0;
}

int waitForInputEvents(lua_State* L) {
    return services::yieldWith(L, 0, 0);
}

// LeakD Env Logger
int connectedGamepads(lua_State* L) {
    std::set<int> numbers;
    for (const auto& [_, number] : moduleState<VirtualState>(L).gamepads)
        numbers.insert(number);
    lua_newtable(L);
    int i = 0;
    for (int number : numbers) {
        dt::push(L, enumItem("UserInputType", gamepadName(number)));
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int gamepadNumber(lua_State* L) {
    const std::string_view name = checkEnum(L, 2, "UserInputType")->name;
    for (const auto& [_, number] : moduleState<VirtualState>(L).gamepads)
        if (gamepadName(number) == name)
            return number;
    return 0;
}

int gamepadConnected(lua_State* L) {
    lua_pushboolean(L, gamepadNumber(L) != 0);
    return 1;
}

int gamepadButtonDown(lua_State* L) {
    const std::string key = checkEnum(L, 3, "KeyCode")->name;
    const int number = gamepadNumber(L);
    lua_pushboolean(L, number && moduleState<VirtualState>(L).pushed[number].contains(key));
    return 1;
}

Point windowPoint(lua_State* L) {
    const Vector2 at = vectorArgument(L, 2);
    return {std::isfinite(at.x) ? at.x : 0, std::isfinite(at.y) ? at.y : 0};
}

template <int Button, bool Down, bool Up>
int userButton(lua_State* L) {
    const Point at = windowPoint(L);
    if (Down)
        buttonLater(L, Button, true, at);
    if (Up)
        buttonLater(L, Button, false, at, true);
    return 0;
}

// by LeakD
int userMove(lua_State* L) {
    moveLater(L, windowPoint(L));
    return 0;
}

template <bool Down, bool Up>
int userKey(lua_State* L) {
    const std::string text = checkString(L, 2);
    const int code = text.starts_with("0x") ? int(std::strtol(text.c_str(), nullptr, 16)) : text.empty() ? 0 : std::tolower(static_cast<unsigned char>(text[0]));
    const api::Enum* codes = api::findEnum("KeyCode");
    const api::EnumItem* key = codes && code > 0 ? codes->byValue(code) : nullptr;
    if (key)
        nextFrame(L, [name = std::string(key->name)](lua_State* T) {
            if (Down)
                sendKey(T, name, true);
            if (Up)
                sendKey(T, name, false);
        });
    return 0;
}

int userNothing(lua_State*) { return 0; }
int userRecording(lua_State* L) {
    lua_pushliteral(L, "");
    return 1;
}

void openVirtualUser() {
    constexpr const char* kUser = "VirtualUser";
    registerMethod(kUser, "CaptureController", userNothing);
    registerMethod(kUser, "Button1Down", userButton<1, true, false>);
    registerMethod(kUser, "Button1Up", userButton<1, false, true>);
    registerMethod(kUser, "ClickButton1", userButton<1, true, true>);
    registerMethod(kUser, "Button2Down", userButton<2, true, false>);
    registerMethod(kUser, "Button2Up", userButton<2, false, true>);
    registerMethod(kUser, "ClickButton2", userButton<2, true, true>);
    registerMethod(kUser, "MoveMouse", userMove);
    registerMethod(kUser, "SetKeyDown", userKey<true, false>);
    registerMethod(kUser, "SetKeyUp", userKey<false, true>);
    registerMethod(kUser, "TypeKey", userKey<true, true>);
    registerMethod(kUser, "StartRecording", userNothing);
    registerMethod(kUser, "StopRecording", userRecording);
}

void open(Env& env) {
    openVirtualUser();
    ownString(env.L, "GetFocusedTextBox");
    registerMethod("VirtualInput", "SendKey", sendKeyMethod);
    registerMethod("VirtualInput", "SendMouseButton", sendMouseButton);
    registerMethod("VirtualInput", "SendMouseDelta", sendMouseDelta);
    registerMethod("VirtualInput", "SendMousePosition", sendMousePosition);
    registerMethod("VirtualInput", "SendPointerAction", sendPointerAction);
    registerMethod("VirtualInput", "SendTextInput", sendTextInput);
    registerMethod("VirtualInput", "SendTouch", sendTouchMethod);

// Discord: prostone_hel - leakd.fr
    constexpr const char* kManager = "VirtualInputManager";
    registerMethod(kManager, "SendKeyEvent", sendKeyEvent);
    registerMethod(kManager, "SendMouseButtonEvent", sendMouseButtonEvent);
    registerMethod(kManager, "SendMouseMoveEvent", sendMouseMoveEvent);
    registerMethod(kManager, "SendMouseMoveDeltaEvent", sendMouseMoveDeltaEvent);
    registerMethod(kManager, "SendMouseWheelEvent", sendMouseWheelEvent);
    registerMethod(kManager, "SendScroll", sendScroll);
    registerMethod(kManager, "SendTextInputCharacterEvent", sendTextInputCharacterEvent);
    registerMethod(kManager, "SendTouchEvent", sendTouchEvent);
    registerMethod(kManager, "SendAccelerometerEvent", sendAccelerometerEvent);
    registerMethod(kManager, "SendGravityEvent", sendGravityEvent);
    registerMethod(kManager, "SendGyroscopeEvent", sendGyroscopeEvent);
    registerMethod(kManager, "HandleGamepadConnect", gamepadConnect);
    registerMethod(kManager, "HandleGamepadDisconnect", gamepadDisconnect);
    registerMethod(kManager, "HandleGamepadButtonInput", gamepadButton);
    registerMethod(kManager, "HandleGamepadAxisInput", gamepadAxis);
    registerMethod(kManager, "WaitForInputEventsProcessed", waitForInputEvents, services::finishYield);

    registerMethod("UserInputService", "GetConnectedGamepads", connectedGamepads);
    registerMethod("UserInputService", "GetGamepadConnected", gamepadConnected);
    registerMethod("UserInputService", "IsGamepadButtonDown", gamepadButtonDown);
}

const Module kModule{open};

}

void atNextFrame(lua_State* L, void (*action)(lua_State*)) { nextFrame(L, action); }

}
