// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/gui_internal.h"
#include "engine/services/media.h"
#include "engine/signal.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace rbx::services {

void boundButton(lua_State* L, const InstanceRef& button, bool down);

namespace {

using gui::World;

constexpr double kTopBar = 58.0;
constexpr size_t kMaxText = 199'999;

bool interactable(const Instance& object) { return !object.isA("GuiObject") || flag(object, "Interactable"); }

bool stops(const Instance& object) { return object.isA("GuiButton") || object.isA("TextBox"); }

std::vector<InstanceRef> held(const std::vector<std::weak_ptr<Instance>>& objects) {
    std::vector<InstanceRef> out;
    for (const std::weak_ptr<Instance>& weak : objects)
        if (InstanceRef object = weak.lock())
            out.push_back(std::move(object));
    return out;
}

bool contains(const std::vector<InstanceRef>& objects, const InstanceRef& object) {
    return std::find(objects.begin(), objects.end(), object) != objects.end();
}

void fireAt(lua_State* L, const InstanceRef& object, const char* event, double x, double y) {
    fire(L, object, event, {x, y});
}

InstanceRef userInput(Env& env) { return getService(env, "UserInputService"); }

InstanceRef focusedBox(Env& env) {
    World& w = gui::world(env);
    InstanceRef box = w.focused.lock();
    if (box && !box->isDescendantOf(env.game.get()))
        w.focused.reset(), box = nullptr;
    return box;
}

// by LeakD
void releaseFocus(lua_State* L, bool submitted, const InstanceRef& input, bool taken = false) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    InstanceRef box = w.focused.lock();
    if (!box)
        return;
    w.focused.reset();
    if (!taken)
        setProperty(L, box, "CursorPosition", -1.0);
    fire(L, box, "FocusLost", {submitted, input});
    if (!taken)
        fire(L, userInput(env), "TextBoxFocusReleased", {box});
}

void captureFocus(lua_State* L, const InstanceRef& box, bool clicked = false) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    if (w.focused.lock() == box || !box->isDescendantOf(env.game.get()))
        return;
    releaseFocus(L, false, nullptr, true);
    w.focused = box;
    if (flag(*box, "ClearTextOnFocus") && flag(*box, "TextEditable"))
        setProperty(L, box, "Text", std::string());
    if (clicked)
        fire(L, box, "Focused");
    const size_t length = text(*box, "Text").size();
    setProperty(L, box, "CursorPosition", double(length + 1));
    if (!clicked)
        fire(L, box, "Focused");
    fire(L, userInput(env), "TextBoxFocused", {box});
    if (clicked && length)
        setProperty(L, box, "SelectionStart", 1.0);
}

char typed(int code, bool shift) {
    if (code >= 'A' && code <= 'Z')
        return char(shift ? code : code - 'A' + 'a');
    static constexpr char kShifted[] = ")!@#$%^&*(";
    if (code >= '0' && code <= '9')
        return shift ? kShifted[code - '0'] : char(code);
    if (code >= 0x60 && code <= 0x69)
        return char('0' + code - 0x60);
    if (code == 0x20)
        return ' ';
    static constexpr struct {
        int code;
        char plain, shifted;
    } kKeys[] = {{0xBA, ';', ':'}, {0xBB, '=', '+'}, {0xBC, ',', '<'}, {0xBD, '-', '_'}, {0xBE, '.', '>'},
        {0xBF, '/', '?'}, {0xC0, '`', '~'}, {0xDB, '[', '{'}, {0xDC, '\\', '|'}, {0xDD, ']', '}'}, {0xDE, '\'', '"'}};
    for (const auto& key : kKeys)
        if (key.code == code)
            return shift ? key.shifted : key.plain;
    return 0;
}

// Discord: prostone_hel - leakd.fr
void askScript(lua_State* L, const ConnectionRef& function, const std::vector<Variant>& args, UDim2& position, double& rotation) {
    Env& env = envOf(L);
    lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
    threadInfo(co).scope = function->id;
    lua_getref(co, function->funcRef);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = function->id;
    for (const Variant& arg : args) {
        dt::push(co, arg);
        enter.args.push_back(log::capture(co, -1));
    }
    logEvent(co, std::move(enter));
    env.scheduler->resume(co, L, int(args.size()));
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = function->id;
    if (lua_status(co) == LUA_OK)
        for (int i = 1; i <= std::min(lua_gettop(co), 2); ++i)
            leave.results.push_back(log::capture(co, i));
    logEvent(co, std::move(leave));
    if (lua_status(co) == LUA_OK && lua_gettop(co) >= 1) {
        std::optional<Variant> to = dt::toVariant(co, 1);
        if (const UDim2* udim = to ? std::get_if<UDim2>(&*to) : nullptr)
            position = *udim;
        if (lua_gettop(co) >= 2 && lua_type(co, 2) == LUA_TNUMBER && std::isfinite(lua_tonumber(co, 2)))
            rotation = lua_tonumber(co, 2);
    }
    lua_pop(L, 1);
}

std::string_view itemOf(const Instance& object, const char* property) {
    Variant value = getProperty(object, property);
    const EnumValue* e = std::get_if<EnumValue>(&value);
    return e && e->item ? std::string_view(e->item->name) : std::string_view();
}

template <class T>
T valueOf(const Instance& object, const char* property) {
    Variant value = getProperty(object, property);
    const T* held = std::get_if<T>(&value);
    return held ? *held : T{};
}

int32_t whole(double v) { return int32_t(std::clamp(v, -1e9, 1e9)); }

// by LeakD - leakd.fr
struct Pages {
    InstanceRef layout, container;
    std::vector<InstanceRef> items;
    int current = 0;
};

Pages pagesOf(lua_State* L) {
    Pages out;
    out.layout = self(L);
    out.container = out.layout->parent.lock();
    if (!out.container || gui::layoutOf(*out.container) != out.layout)
        return out;
    out.items = gui::sortedItems(envOf(L), *out.layout, *out.container);
    World& w = gui::world(envOf(L));
    InstanceRef current = w.pages[out.layout->id].current.lock();
    auto it = std::find(out.items.begin(), out.items.end(), current);
    out.current = it == out.items.end() ? 0 : int(it - out.items.begin());
    return out;
}

void showPage(lua_State* L, const Pages& pages, double turned) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    const double count = double(pages.items.size());
    double at = std::fmod(turned, count);
    const int to = int(at < 0 ? at + count : at);
    const double seconds = number(*pages.layout, "TweenTime");
    const bool slides = flag(*pages.layout, "Animated") && seconds > 0 && std::isfinite(seconds);
    if ((to == pages.current && !slides) || to >= int(count))
        return;
    gui::Page& page = w.pages[pages.layout->id];
    double shown = gui::pageIndex(page, page.turned);
    if (slides && flag(*pages.layout, "Circular")) {
        turned = to;
        shown = std::fmod(shown, count);
        if (std::abs(shown - to) > count / 2)
            shown += shown < to ? count : -count;
    }
    page.animating = slides;
    page.current = pages.items[to];
    page.turned = turned;
    page.from = shown;
    page.elapsed = 0;
    ++page.run;
    page.duration = page.animating ? std::min(seconds, 60.0) : 0;
    page.style = enumNumber(*pages.layout, "EasingStyle");
    page.direction = enumNumber(*pages.layout, "EasingDirection");
    page.announced = page.current;
    if (to != pages.current)
        fireChanged(L, pages.layout, "CurrentPage");
    guiChanged(L, pages.layout);
    if (!page.animating)
        return;
    uint64_t id = pages.layout->id;
    std::weak_ptr<Instance> layout = pages.layout, target = pages.items[to];
    env.scheduler->addRenderHook([id, layout, target, run = page.run](lua_State* main) {
        Env& env = envOf(main);
        InstanceRef self = layout.lock(), shownPage = target.lock();
        if (!self || !shownPage || env.expired())
            return false;
        gui::Page& page = gui::world(env).pages[id];
        if (page.current.lock() != shownPage || page.run != run)
            return false;
        page.elapsed += env.scheduler->frameTime();
        guiChanged(main, self);
        if (page.elapsed < page.duration - 1e-9)
            return true;
        page.animating = false;
        fire(main, self, "Stopped", {shownPage});
        return false;
    });
}

// leakd.fr
int jumpToIndex(lua_State* L) {
    double index = checkNumber(L, 2, "int");
    Pages pages = pagesOf(L);
    if (pages.items.empty() || !std::isfinite(index))
        return 0;
    double count = double(pages.items.size()), at = std::trunc(index);
    if (flag(*pages.layout, "Circular")) {
        at = std::fmod(at, count);
        at += at < 0 ? count : 0;
    }
    showPage(L, pages, std::clamp(at, 0.0, count - 1));
    return 0;
}

int jumpTo(lua_State* L) {
    if (lua_gettop(L) >= 2 && lua_isnil(L, 2))
        raiseError(L, "nil Instance passed to PageLayout JumpTo");
    InstanceRef target = checkObject(L, 2);
    Pages pages = pagesOf(L);
    if (!pages.container)
        return 0;
    auto it = std::find(pages.items.begin(), pages.items.end(), target);
    if (it == pages.items.end())
        raiseError(L, "Frame passed to PageLayout JumpTo is not part of the layout");
    showPage(L, pages, double(it - pages.items.begin()));
    return 0;
}

int turnPage(lua_State* L, int by) {
    Pages pages = pagesOf(L);
    if (pages.items.empty())
        return 0;
    if (flag(*pages.layout, "Circular")) {
        double turned = gui::world(envOf(L)).pages[pages.layout->id].turned;
        double count = double(pages.items.size()), at = std::fmod(turned, count);
        bool known = at == pages.current || at + count == pages.current;
        showPage(L, pages, (known && std::abs(turned) < 1e9 ? turned : pages.current) + by);
    } else if (int to = pages.current + by; to >= 0 && to < int(pages.items.size())) {
        showPage(L, pages, to);
    }
    return 0;
}

int nextPage(lua_State* L) { return turnPage(L, 1); }
int previousPage(lua_State* L) { return turnPage(L, -1); }

// by Prostone
void getCurrentPage(lua_State* L, const InstanceRef& layout) {
    InstanceRef container = layout->parent.lock();
    if (!container || gui::layoutOf(*container) != layout) {
        lua_pushnil(L);
        return;
    }
    std::vector<InstanceRef> items = gui::sortedItems(envOf(L), *layout, *container);
    InstanceRef current = gui::world(envOf(L)).pages[layout->id].current.lock();
    if (std::find(items.begin(), items.end(), current) == items.end())
        current = items.empty() ? nullptr : items.front();
    if (current)
        pushInstance(L, current);
    else
        lua_pushnil(L);
}

int objectsNear(lua_State* L, const InstanceRef& host, double x, double y, double radius) {
    Env& env = envOf(L);
    std::vector<InstanceRef> out;
    std::vector<InstanceRef> screens = guiScreens(env);
    for (auto it = screens.rbegin(); it != screens.rend(); ++it) {
        if (*it != host && !(*it)->isDescendantOf(host.get()))
            continue;
        if ((*it)->isA("SurfaceGuiBase"))
            continue;
        std::vector<InstanceRef> here = guiObjectsAt(env, *it, x, y, radius);
        if (here.empty() && gui::spatial(**it))
            here = guiObjectsOn(env, *it, x, y, radius);
        out.insert(out.end(), here.begin(), here.end());
    }
    pushInstances(L, out);
    return 1;
}

int objectsAtPosition(lua_State* L) {
    InstanceRef host = self(L);
    double x = checkNumber(L, 2, "int"), y = checkNumber(L, 3, "int");
    return objectsNear(L, host, x, y, 0);
}

int objectsInCircle(lua_State* L) {
    InstanceRef host = self(L);
    std::optional<Variant> at = lua_isnoneornil(L, 2) ? std::nullopt : dt::toVariant(L, 2);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    const Vector2* centre = at ? std::get_if<Vector2>(&*at) : nullptr;
    if (!centre)
        castError(L, 2, "Vector2");
    Vector2 point = *centre;
    double radius = checkNumber(L, 3);
    return objectsNear(L, host, point.x, point.y, radius > 0 ? radius : 0);
}

// made by Prostone - leakd.fr
int captureFocusMethod(lua_State* L) {
    captureFocus(L, self(L));
    return 0;
}

int releaseFocusMethod(lua_State* L) {
    InstanceRef box = self(L);
    bool submitted = optBool(L, 2);
    if (focusedBox(envOf(L)) == box)
        releaseFocus(L, submitted, nullptr);
    return 0;
}

int isFocused(lua_State* L) {
    lua_pushboolean(L, focusedBox(envOf(L)) == self(L));
    return 1;
}

int getFocusedTextBox(lua_State* L) {
    if (InstanceRef box = focusedBox(envOf(L)))
        pushInstance(L, box);
    else
        lua_pushnil(L);
    return 1;
}

int getScrollVelocity(lua_State* L) {
    const gui::Touches& touches = gui::world(envOf(L)).touches;
    const bool glides = touches.scrolls.lock() == self(L);
    dt::push(L, glides ? Vector2{float(touches.speedX), float(touches.speedY)} : Vector2{});
    return 1;
}

int resetScrollVelocity(lua_State* L) {
    gui::Touches& touches = gui::world(envOf(L)).touches;
    if (touches.scrolls.lock() == self(L))
        touches.speedX = touches.speedY = 0;
    return 0;
}

int referencePosition(lua_State* L) {
    InstanceRef object = self(L)->parent.lock();
    Variant position = object && object->isA("GuiObject") ? getProperty(*object, "Position") : Variant{UDim2{}};
    dt::push(L, position);
    return 1;
}

// LeakD Env Logger
int referenceRotation(lua_State* L) {
    InstanceRef object = self(L)->parent.lock();
    lua_pushnumber(L, object && object->isA("GuiObject") ? number(*object, "Rotation") : 0);
    return 1;
}

int addConstraintFunction(lua_State* L) {
    const int given = lua_gettop(L);
    double priority = checkNumber(L, 2, "int");
    checkFunction(L, 3);
    gui::DragFunctions& functions = gui::world(envOf(L)).dragFunctions[self(L)->id];
    auto connection = std::make_shared<Connection>();
    connection->id = envOf(L).nextCallbackId++;
    connection->hold(L, 3);
    auto after = std::find_if(functions.constraints.begin(), functions.constraints.end(),
        [&](const auto& other) { return other.first > priority; });
    functions.constraints.insert(after, {priority, connection});
    pushConnection(L, connection);
    logConnection(L, connection->id, given);
    return 1;
}

int setDragStyleFunction(lua_State* L) {
    checkFunction(L, 2);
    auto connection = std::make_shared<Connection>();
    connection->id = envOf(L).nextCallbackId++;
    connection->hold(L, 2);
    gui::world(envOf(L)).dragFunctions[self(L)->id].style = connection;
    logConnection(L, connection->id, lua_gettop(L));
    return 0;
}

}

std::optional<std::vector<Variant>> guiEventArguments(Env& env, const InstanceRef& owner, const std::string& event) {
    auto input = [&](const char* type, const char* key, const char* state, double x, double y) {
        InstanceRef object = createInstance(env, "InputObject");
        object->properties["UserInputType"] = enumValue("UserInputType", type);
        object->properties["KeyCode"] = enumValue("KeyCode", key);
        object->properties["UserInputState"] = enumValue("UserInputState", state);
        object->properties["Position"] = Vector3{float(x), float(y), 0};
        object->properties["Delta"] = Vector3{};
        return object;
    };
    if (owner->isA("UIDragDetector")) {
        InstanceRef held = owner->parent.lock();
        GuiRect r = held ? guiRect(env, held) : GuiRect{};
        if (event.starts_with("Drag"))
            return std::vector<Variant>{Vector2{float(r.x + r.width / 2), float(r.y + r.height / 2 + kTopBar)}};
        return std::nullopt;
    }
    if (owner->isA("UIPageLayout")) {
        InstanceRef container = owner->parent.lock();
        std::vector<InstanceRef> items =
            container ? gui::sortedItems(env, *owner, *container) : std::vector<InstanceRef>();
        if (!items.empty() && (event == "PageEnter" || event == "PageLeave" || event == "Stopped"))
            return std::vector<Variant>{items.front()};
        return std::nullopt;
    }
    if (!owner->isA("GuiObject"))
        return std::nullopt;
    GuiRect r = guiRect(env, owner);
    double x = r.x + r.width / 2, y = r.y + r.height / 2;
    if (event == "InputBegan" || event == "InputChanged" || event == "InputEnded") {
        const char* state = event == "InputBegan" ? "Begin" : event == "InputEnded" ? "End" : "Change";
        const char* type = event == "InputChanged" ? "MouseMovement" : "MouseButton1";
        return std::vector<Variant>{input(type, "Unknown", state, x, y)};
    }
    if (event == "Activated" && owner->isA("GuiButton"))
        return std::vector<Variant>{input("MouseButton1", "Unknown", "End", x, y), 1.0};
    if (event == "SecondaryActivated")
        return std::vector<Variant>{input("MouseButton2", "Unknown", "End", x, y)};
    if (event == "FocusLost")
        return std::vector<Variant>{true, input("Keyboard", "Return", "Begin", 0, 0)};
    if (event == "Focused" || event.ends_with("Click"))
        return std::vector<Variant>{};
    if (event.starts_with("Mouse"))
        return std::vector<Variant>{x, y + kTopBar};
    return std::nullopt;
}

// by LeakD
namespace {
GuiMouseHold mouseHold = nullptr;
}

void setGuiMouseHold(GuiMouseHold hold) { mouseHold = hold; }

void guiHoldMouse(Env& env, const InstanceRef& object, bool down) {
    if (!mouseHold)
        return;
    GuiRect r = guiRect(env, object);
    mouseHold(env, r.x + r.width / 2, r.y + r.height / 2 + kTopBar, down);
}

void guiReleaseEvents(Env& env, const InstanceRef& object) {
    std::optional<std::vector<Variant>> ended = guiEventArguments(env, object, "InputEnded");
    if (!ended || ended->empty())
        return;
    fire(env.L, object, "InputEnded", {ended->front()});
    fire(env.L, userInput(env), "InputEnded", {ended->front(), false});
}

bool guiDismisses(const Instance& owner) {
    if (!owner.isA("GuiButton") && !owner.isA("TextLabel") && !owner.isA("Frame"))
        return false;
    auto says = [](std::string value) {
        for (char& c : value)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        if (value == "x" || value == "\xc3\x97")
            return true;
        for (const char* word : {"close", "exit", "destroy", "unload", "kill gui", "delete gui"})
            if (value.find(word) != std::string::npos)
                return true;
        return false;
    };
    return says(owner.name) || (owner.isA("TextButton") && says(text(owner, "Text")));
}

namespace gui {

std::vector<InstanceRef> objectsUnder(Env& env, double x, double y, bool finger) {
    World& w = world(env);
    const double now = env.scheduler->time(), drawn = now - (w.frameInput == now ? 0.025 : 1e-4);
    std::vector<InstanceRef> screens = guiScreens(env), out;
    std::erase_if(screens, [](const InstanceRef& screen) { return spatial(*screen) && !flag(*screen, "Active"); });
    for (auto it = screens.rbegin(); it != screens.rend(); ++it)
        for (InstanceRef& object : guiObjectsAt(env, *it, x, y - kTopBar)) {
            auto seen = w.seen.find(object->id);
            if (finger || seen == w.seen.end() || seen->second.shown <= drawn)
                out.push_back(std::move(object));
        }
    return out;
}

// Discord: prostone_hel - leakd.fr
std::vector<InstanceRef> reached(const std::vector<InstanceRef>& hit) {
    std::vector<InstanceRef> out;
    for (const InstanceRef& object : hit) {
        if (!interactable(*object))
            continue;
        out.push_back(object);
        if (stops(*object) || out.size() >= 64)
            break;
    }
    return out;
}

bool takes(const std::vector<InstanceRef>& targets) {
    return std::any_of(targets.begin(), targets.end(), [](const InstanceRef& o) { return stops(*o) || flag(*o, "Active"); });
}

int countClick(Env& env, const InstanceRef& button) {
    const double now = env.scheduler->time();
    auto [entry, first] = world(env).seen.try_emplace(button->id);
    Seen& seen = entry->second;
    seen.clicks = !first && now - seen.clicked < 0.5 ? seen.clicks + 1 : 0;
    seen.clicked = now;
    return seen.clicks;
}

void dropFocus(lua_State* L, const std::vector<InstanceRef>* subtree) {
    Env& env = envOf(L);
    if (const InstanceRef box = world(env).focused.lock();
        box && env.game && ((subtree && contains(*subtree, box)) || !box->isDescendantOf(env.game.get())))
        releaseFocus(L, false, nullptr);
}

void showState(lua_State* L, const InstanceRef& object, const char* state) {
    if (object->isA("GuiObject") && interactable(*object) && itemOf(*object, "GuiState") != state)
        setProperty(L, object, "GuiState", enumValue("GuiState", state));
}

void showStates(lua_State* L) {
    const World& w = world(envOf(L));
    if (!w.states.empty() || !w.keyClicked.expired())
        deferCall(envOf(L), [](lua_State* T) {
            World& w = world(envOf(T));
            for (const auto& [weak, state] : std::exchange(w.states, {}))
                if (const InstanceRef object = weak.lock())
                    showState(T, object, state);
            const InstanceRef button = std::exchange(w.keyClicked, {}).lock(), input = std::exchange(w.keyInput, {}).lock();
            if (button) {
                fire(T, button, "MouseButton1Click");
                fire(T, button, "Activated", {input, double(countClick(envOf(T), button))});
            }
            return 0;
        }, 0);
}

// by LeakD - leakd.fr
void startMove(lua_State* L, const std::vector<InstanceRef>& targets, double x, double y) {
    for (const InstanceRef& object : targets) {
        if (!flag(*object, "Draggable") || !flag(*object, "Active"))
            continue;
        world(envOf(L)).moved = {object, x, y, valueOf<UDim2>(*object, "Position")};
        fire(L, object, "DragBegin", {valueOf<UDim2>(*object, "Position")});
        return;
    }
}

void carryMove(lua_State* L, double x, double y) {
    Env& env = envOf(L);
    const World::Moved moved = world(env).moved;
    const InstanceRef object = moved.object.lock();
    if (!object)
        return;
    const InstanceRef container = containerOf(*object);
    const double k = container ? place(env, container).k : 1;
    UDim2 position = moved.position;
    position.x.offset = whole(position.x.offset + (x - moved.startX) / k);
    position.y.offset = whole(position.y.offset + (y - moved.startY) / k);
    setProperty(L, object, "Position", position);
}

void endMove(lua_State* L, double x, double y) {
    const InstanceRef object = std::exchange(world(envOf(L)).moved, {}).object.lock();
    if (object)
        fire(L, object, "DragStopped", {x, y - kTopBar});
}

bool roll(lua_State* L) {
    constexpr double kPull = 28.28;
    Env& env = envOf(L);
    World& w = world(env);
    const double dt = env.scheduler->frameTime();
    std::erase_if(w.rolling, [&](World::Rolling& one) {
        const InstanceRef frame = one.frame.lock();
        if (!frame || env.expired())
            return true;
        const double y = valueOf<Vector2>(*frame, "CanvasPosition").y;
        if (std::abs(y - one.at) > 0.01)
            return true;
        const double away = y - one.target, c = one.speed + kPull * away, fades = std::exp(-kPull * dt);
        const double left = (away + c * dt) * fades;
        one.speed = (one.speed - c * kPull * dt) * fades;
        const bool there = std::abs(left) < 1;
        setProperty(L, frame, "CanvasPosition", Vector2{valueOf<Vector2>(*frame, "CanvasPosition").x, float(there ? one.target : one.target + left)});
        one.at = valueOf<Vector2>(*frame, "CanvasPosition").y;
        return there;
    });
    return !w.rolling.empty();
}

// leakd.fr
void rollTo(lua_State* L, const InstanceRef& frame, double by, double far) {
    World& w = world(envOf(L));
    const double at = valueOf<Vector2>(*frame, "CanvasPosition").y;
    auto one = std::find_if(w.rolling.begin(), w.rolling.end(), [&](const World::Rolling& r) { return r.frame.lock() == frame; });
    if (one == w.rolling.end()) {
        if (std::clamp(at + by, 0.0, far) == at)
            return;
        if (w.rolling.empty())
            envOf(L).scheduler->addRenderHook(roll);
        one = w.rolling.insert(w.rolling.end(), {frame, at, at, 0});
    }
    one->target = std::clamp(one->target + by, 0.0, far);
}

void pressBox(lua_State* L, const std::vector<InstanceRef>& targets, const InstanceRef& input) {
    if (!targets.empty() && targets.back()->isA("TextBox"))
        captureFocus(L, targets.back(), true);
    else if (focusedBox(envOf(L)))
        releaseFocus(L, false, input);
}

void startDrag(lua_State* L, const std::vector<InstanceRef>& targets, double x, double y) {
    Env& env = envOf(L);
    Drag& drag = world(env).drag;
    for (const InstanceRef& object : targets) {
        InstanceRef detector = component(*object, "UIDragDetector");
        if (!detector || !flag(*detector, "Enabled"))
            continue;
        drag = {};
        drag.detector = detector;
        drag.startX = x;
        drag.startY = y;
        drag.position = valueOf<UDim2>(*object, "Position");
        drag.rotation = number(*object, "Rotation");
        drag.rect = guiRect(env, object);
        setProperty(L, detector, "DragUDim2", UDim2{});
        setProperty(L, detector, "DragRotation", 0.0);
        fire(L, detector, "DragStart", {Vector2{float(x), float(y)}});
        return;
    }
}

void moveDrag(lua_State* L, double x, double y) {
    Env& env = envOf(L);
    World& w = world(env);
    const Drag drag = w.drag;
    InstanceRef detector = drag.detector.lock();
    InstanceRef object = detector ? detector->parent.lock() : nullptr;
    if (!detector)
        return;
    if (!object || !object->isA("GuiObject") || !flag(*detector, "Enabled") || !guiShown(env, object))
        return endDrag(L, 0, 0);
    const std::string_view style = itemOf(*detector, "DragStyle"), response = itemOf(*detector, "ResponseStyle");
    const bool scales = response == "Scale" || response == "CustomScale";
    InstanceRef container = containerOf(*object);
    const Vector2 room = container ? guiUnscaledSize(env, container) : Vector2{};
    const double k = container ? place(env, container).k : 1;
    auto within = [](double v, double least, double most) { return least < most ? std::clamp(v, least, most) : v; };
    double dx = x - drag.startX, dy = y - drag.startY, turned = 0;
    if (style == "TranslateLine") {
        Vector2 axis = valueOf<Vector2>(*detector, "DragAxis");
        double length = double(axis.x) * axis.x + double(axis.y) * axis.y;
        double along = length > 0 ? (dx * axis.x + dy * axis.y) / length : 0;
        dx = along * axis.x;
        dy = along * axis.y;
    }
    if (style == "Rotate" || style == "Scriptable")
        dx = dy = 0;
    if (style == "Rotate") {
        const double cx = drag.rect.x + drag.rect.width / 2, cy = drag.rect.y + drag.rect.height / 2;
        const double degrees = 180 / 3.14159265358979323846;
        turned = (std::atan2(y - cy, x - cx) - std::atan2(drag.startY - cy, drag.startX - cx)) * degrees;
        turned -= 360 * std::round(turned / 360);
        turned = within(turned, number(*detector, "MinDragAngle"), number(*detector, "MaxDragAngle"));
    } else if (style != "Scriptable") {
        const UDim2 least = valueOf<UDim2>(*detector, "MinDragTranslation"), most = valueOf<UDim2>(*detector, "MaxDragTranslation");
        dx = within(dx / k, least.x.scale * room.x + least.x.offset, most.x.scale * room.x + most.x.offset) * k;
        dy = within(dy / k, least.y.scale * room.y + least.y.offset, most.y.scale * room.y + most.y.offset) * k;
        Variant bounds = getProperty(*detector, "BoundingUI");
        if (const InstanceRef* bounding = std::get_if<InstanceRef>(&bounds); bounding && *bounding) {
            const GuiRect outer = guiRect(env, *bounding), &own = drag.rect;
            dx = std::clamp(dx, std::min(0.0, outer.x - own.x), std::max(0.0, outer.x + outer.width - own.x - own.width));
            dy = std::clamp(dy, std::min(0.0, outer.y - own.y), std::max(0.0, outer.y + outer.height - own.y - own.height));
        }
    }
    dx /= k;
    dy /= k;
    UDim2 moved, position = drag.position;
    if (scales) {
        moved.x.scale = room.x != 0 ? float(dx / room.x) : 0;
        moved.y.scale = room.y != 0 ? float(dy / room.y) : 0;
        position.x.scale += moved.x.scale;
        position.y.scale += moved.y.scale;
    } else {
        moved.x.offset = whole(std::round(dx));
        moved.y.offset = whole(std::round(dy));
        position.x.offset = whole(position.x.offset + dx);
        position.y.offset = whole(position.y.offset + dy);
    }
    double rotation = drag.rotation + turned;
    if (auto entry = w.dragFunctions.find(detector->id); entry != w.dragFunctions.end()) {
        const DragFunctions functions = entry->second;
        bool asked = false;
        if (style == "Scriptable" && functions.style) {
            askScript(L, functions.style, {Vector2{float(x), float(y)}}, position, rotation);
            asked = true;
        }
        for (const auto& [_, constraint] : functions.constraints)
            if (constraint->connected) {
                askScript(L, constraint, {position, rotation}, position, rotation);
                asked = true;
            }
        if (asked) {
            moved = {{position.x.scale - drag.position.x.scale, position.x.offset - drag.position.x.offset},
                {position.y.scale - drag.position.y.scale, position.y.offset - drag.position.y.offset}};
            turned = rotation - drag.rotation;
        }
    }
    if (response == "Offset" || response == "Scale") {
        setProperty(L, object, "Position", position);
        setProperty(L, object, "Rotation", double(float(rotation)));
    }
    setProperty(L, detector, "DragUDim2", moved);
    setProperty(L, detector, "DragRotation", double(float(turned)));
    fire(L, detector, "DragContinue", {Vector2{float(x), float(y)}});
}

// by Prostone
void endDrag(lua_State* L, double x, double y) {
    Drag& drag = world(envOf(L)).drag;
    InstanceRef detector = drag.detector.lock();
    drag = {};
    if (detector)
        fire(L, detector, "DragEnd", {Vector2{float(x), float(y)}});
}

}

void inputBecomes(lua_State* L, const InstanceRef& input, const char* state, const Vector3* position, const Vector3* delta, bool button) {
    if (delta && button)
        setProperty(L, input, "Delta", *delta);
    if (position)
        setProperty(L, input, "Position", *position);
    setProperty(L, input, "UserInputState", enumValue("UserInputState", state));
    if (delta)
        setProperty(L, input, "Delta", *delta);
}

void guiFrameInput(Env& env) { gui::world(env).frameInput = env.scheduler->time(); }

bool guiMouseMoved(lua_State* L, const InstanceRef& input, double x, double y) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    std::vector<InstanceRef> hit = gui::objectsUnder(env, x, y);
    std::erase_if(hit, [](const InstanceRef& object) { return !interactable(*object); });
    if (hit.size() > 256)
        hit.resize(256);
    const std::vector<InstanceRef> before = held(w.hovered);
    w.mouseKnown = true;
    w.mouseX = x;
    w.mouseY = y;
    w.hovered.assign(hit.begin(), hit.end());
    std::erase_if(w.wheeled, [&](const std::weak_ptr<Instance>& object) { return !contains(hit, object.lock()); });
    const std::vector<InstanceRef> pressed = held(w.begun[0]);
    for (const InstanceRef& object : hit) {
        fireAt(L, object, "MouseMoved", x, y);
        if (contains(before, object) || contains(pressed, object))
            fire(L, object, "InputChanged", {input});
    }
    for (const InstanceRef& object : before)
        if (!contains(hit, object)) {
            fireAt(L, object, "MouseLeave", x, y);
            fire(L, object, "InputEnded", {input});
            if (!contains(pressed, object))
                w.states.emplace_back(object, "Idle");
        }
    for (const InstanceRef& object : hit)
        if (!contains(before, object) && !contains(pressed, object)) {
            fireAt(L, object, "MouseEnter", x, y);
            fire(L, object, "InputBegan", {input});
            w.states.emplace_back(object, "Hover");
        }
    gui::showStates(L);
    gui::moveDrag(L, x, y);
    gui::carryMove(L, x, y);
    return gui::takes(gui::reached(hit));
}

// made by Prostone - leakd.fr
bool guiMouseButton(lua_State* L, const InstanceRef& input, double x, double y, int button, bool down) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    const std::vector<InstanceRef> targets = gui::reached(gui::objectsUnder(env, x, y));
    const bool processed = gui::takes(targets), left = button == 1;
    const InstanceRef under = !targets.empty() && targets.back()->isA("GuiButton") ? targets.back() : nullptr;
    std::weak_ptr<Instance>& pressed = w.pressed[left ? 0 : 1];
    std::vector<std::weak_ptr<Instance>>& begun = w.begun[left ? 0 : 1];
    if (down) {
        pressed = under;
        if (under)
            fireAt(L, under, left ? "MouseButton1Down" : "MouseButton2Down", x, y);
        if (under && left)
            boundButton(L, under, true);
        if (left) {
            gui::pressBox(L, targets, input);
            gui::startDrag(L, targets, x, y);
            gui::startMove(L, targets, x, y);
        }
        for (const InstanceRef& object : targets) {
            fire(L, object, "InputBegan", {input});
            if (left)
                w.states.emplace_back(object, "Press");
        }
        gui::showStates(L);
        begun.assign(targets.begin(), targets.end());
        return processed;
    }
    const InstanceRef detector = left ? w.drag.detector.lock() : nullptr;
    const bool clicks = under && pressed.lock() == under && !(detector && detector->parent.lock() == under);
    if (const InstanceRef was = pressed.lock(); was && left)
        boundButton(L, was, false);
    pressed.reset();
    if (clicks)
        fire(L, under, left ? "MouseButton1Click" : "MouseButton2Click");
    const bool active = clicks && flag(*under, "Active");
    if (active && !left)
        fire(L, under, "SecondaryActivated", {input});
    if (under)
        fireAt(L, under, left ? "MouseButton1Up" : "MouseButton2Up", x, y);
    if (active && left)
        fire(L, under, "Activated", {input, double(gui::countClick(env, under))});
    std::vector<InstanceRef> ends = held(begun);
    if (ends.empty())
        ends = targets;
    begun.clear();
    if (InstanceRef box = left ? focusedBox(env) : nullptr; box && contains(ends, box))
        if (const double at = double(gui::textCursorAt(env, box, x)); at != number(*box, "CursorPosition")) {
            setProperty(L, box, "CursorPosition", at);
            setProperty(L, box, "SelectionStart", -1.0);
        }
    for (const InstanceRef& object : ends) {
        fire(L, object, "InputEnded", {input});
        if (left)
            w.states.emplace_back(object, contains(targets, object) ? "Hover" : "Idle");
    }
    gui::showStates(L);
    if (left) {
        gui::endDrag(L, x, y);
        gui::endMove(L, x, y);
    }
    return processed;
}

// LeakD Env Logger
bool guiMouseWheelBy(lua_State* L, const InstanceRef& input, double x, double y, bool up, int steps) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    const std::vector<InstanceRef> here = gui::objectsUnder(env, x, y),
                                   over = w.mouseKnown ? gui::objectsUnder(env, w.mouseX, w.mouseY) : here;
    for (const InstanceRef& object : gui::reached(over)) {
        for (int i = 0; i < steps; ++i)
            fireAt(L, object, up ? "MouseWheelForward" : "MouseWheelBackward", x, y);
        const bool again = contains(held(w.wheeled), object);
        fire(L, object, again ? "InputChanged" : "InputBegan", {input});
        if (!again)
            w.wheeled.push_back(object);
    }
    for (const InstanceRef& object : over)
        if (object->isA("ScrollingFrame") && flag(*object, "ScrollingEnabled")) {
            gui::Placed p = gui::place(env, object);
            gui::Scroll s = gui::scrollOf(env, object, p.uw, p.uh, p.k);
            gui::rollTo(L, object, (up ? -100.0 : 100.0) * steps, s.farY * p.k);
            return true;
        }
    return gui::takes(gui::reached(here));
}

bool guiMouseWheel(lua_State* L, const InstanceRef& input, double x, double y, bool up) {
    return guiMouseWheelBy(L, input, x, y, up, 1);
}

char guiTyped(int code, bool shift) { return typed(code, shift); }

bool guiTyping(Env& env) { return bool(focusedBox(env)); }

namespace {
struct Marked {
    size_t from, to, cursor;
};
Marked markedIn(const Instance& box, const std::string& value) {
    auto offset = [&](const char* property, size_t otherwise) {
        const double at = number(box, property);
        return at >= 1 && at <= double(value.size()) + 1 ? size_t(at) - 1 : otherwise;
    };
    const size_t cursor = offset("CursorPosition", value.size()), start = offset("SelectionStart", cursor);
    return {std::min(cursor, start), std::max(cursor, start), cursor};
}

bool continues(const std::string& text, size_t at) { return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80; }
size_t before(const std::string& text, size_t at) {
    while (at > 0 && continues(text, --at)) {
    }
    return at;
}
size_t after(const std::string& text, size_t at) {
    while (at < text.size() && continues(text, ++at)) {
    }
    return at;
}

// by LeakD
size_t wordBefore(const std::string& text, size_t at) {
    while (at > 0 && std::isspace(static_cast<unsigned char>(text[at - 1])))
        --at;
    while (at > 0 && !std::isspace(static_cast<unsigned char>(text[at - 1])))
        --at;
    return at;
}
size_t wordAfter(const std::string& text, size_t at) {
    while (at < text.size() && !std::isspace(static_cast<unsigned char>(text[at])))
        ++at;
    while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at])))
        ++at;
    return at;
}

size_t lineStart(const std::string& text, size_t at) {
    const size_t before = at ? text.rfind('\n', at - 1) : std::string::npos;
    return before == std::string::npos ? 0 : before + 1;
}
size_t lineEnd(const std::string& text, size_t at) { return std::min(text.find('\n', at), text.size()); }

size_t besideLine(const std::string& text, size_t at, bool up) {
    const size_t start = lineStart(text, at), end = lineEnd(text, at);
    if (up ? start == 0 : end == text.size())
        return at;
    const size_t to = up ? lineStart(text, start - 1) : end + 1, most = lineEnd(text, to);
    size_t out = to;
    for (size_t i = start; i < at && out < most; i = after(text, i))
        out = after(text, out);
    return std::min(out, most);
}

void writeText(lua_State* L, const InstanceRef& box, const std::string& value, const Marked& marked, size_t cursor) {
    storeProperty(L, box, "Text", value);
    if (marked.from != marked.to) {
        setProperty(L, box, "CursorPosition", double(marked.from + 1));
        setProperty(L, box, "SelectionStart", -1.0);
    }
    setProperty(L, box, "CursorPosition", double(cursor + 1));
    tellPropertyChanged(L, box, "Text");
    guiChanged(L, box);
}
}

bool guiType(lua_State* L, const std::string& typedText) {
    InstanceRef box = focusedBox(envOf(L));
    if (!box)
        return false;
    std::string value = text(*box, "Text");
    if (typedText.empty() || !flag(*box, "TextEditable") || value.size() + typedText.size() > kMaxText)
        return true;
    const Marked marked = markedIn(*box, value);
    value.replace(marked.from, marked.to - marked.from, typedText);
    writeText(L, box, value, marked, marked.from + typedText.size());
    return true;
}

// Discord: prostone_hel - leakd.fr
namespace {
std::optional<bool> pressSelected(lua_State* L, const InstanceRef& input, bool down) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    const InstanceRef service = getService(env, "GuiService"), selected = service ? link(*service, "SelectedObject") : nullptr;
    const bool button = selected && selected->isA("GuiButton") && interactable(*selected) && selected->isDescendantOf(env.game.get());
    const auto middle = [&](const InstanceRef& object, const char* event) {
        const GuiRect r = guiRect(env, object);
        fireAt(L, object, event, r.x + r.width / 2, r.y + r.height / 2 + kTopBar);
    };
    if (!down) {
        const InstanceRef pressed = std::exchange(w.keyPressed, {}).lock();
        if (!pressed)
            return std::nullopt;
        if (pressed != selected || !button) {
            fire(L, pressed, "InputEnded", {input});
            return true;
        }
        middle(pressed, "MouseButton1Up");
        fire(L, pressed, "InputEnded", {input});
        w.states.emplace_back(pressed, "Hover");
        w.keyClicked = pressed;
        w.keyInput = input;
        gui::showStates(L);
        return true;
    }
    if (selected && selected->isA("TextBox") && interactable(*selected)) {
        captureFocus(L, selected);
        return false;
    }
    if (!button)
        return std::nullopt;
    middle(selected, "MouseButton1Down");
    fire(L, selected, "InputBegan", {input});
    if (!guiShown(env, selected)) {
        fire(L, selected, "InputEnded", {input});
        w.states.emplace_back(selected, "Press");
        w.states.emplace_back(selected, "Idle");
        gui::showStates(L);
        return true;
    }
    w.states.emplace_back(selected, "Press");
    gui::showStates(L);
    w.keyPressed = selected;
    return true;
}

// by LeakD - leakd.fr
void stateLost(lua_State* L, const InstanceRef& object, const Variant&) {
    if (!interactable(*object))
        object->properties["GuiState"] = enumValue("GuiState", "Idle");
    stylesTouched(L);
}
}

void guiSelected(lua_State* L, const InstanceRef& before, const InstanceRef& now) {
    if (before)
        gui::showState(L, before, "Idle");
    if (now)
        gui::showState(L, now, "Hover");
}

bool guiKey(lua_State* L, const InstanceRef& input, int code, bool, bool down) {
    Env& env = envOf(L);
    InstanceRef box = focusedBox(env);
    if (code == 0x10 || code == 0xA0 || code == 0xA1)
        gui::world(env).shift = down;
    if (code == 0x11 || code == 0xA2 || code == 0xA3)
        gui::world(env).control = down;
    if (code == 0x0D && !box)
        if (const std::optional<bool> took = pressSelected(L, input, down))
            return *took;
    if (!box) {
        const Variant where = getProperty(*input, "Position");
        if (const Vector3* at = std::get_if<Vector3>(&where))
            for (const InstanceRef& object : gui::reached(gui::objectsUnder(env, at->x, at->y)))
                fire(L, object, down ? "InputBegan" : "InputEnded", {input});
        return false;
    }
    fire(L, box, down ? "InputBegan" : "InputEnded", {input});
    if (!down)
        return true;
    if (code == 0x0D && !flag(*box, "MultiLine")) {
        releaseFocus(L, true, input);
        return true;
    }
    if (code == 0x1B) {
        releaseFocus(L, false, input);
        return true;
    }
    std::string value = text(*box, "Text");
    const Marked marked = markedIn(*box, value);
    auto [from, to, cursor] = marked;
    const bool words = gui::world(env).control;
    if (words && code == 'A') {
        setProperty(L, box, "SelectionStart", 1.0);
        setProperty(L, box, "CursorPosition", double(value.size() + 1));
        return true;
    }
    if (code >= 0x23 && code <= 0x28) {
        const bool selects = gui::world(env).shift, some = from != to;
        size_t at = cursor;
        if (code == 0x23)
            at = words ? value.size() : lineEnd(value, cursor);
        else if (code == 0x24)
            at = words ? 0 : lineStart(value, cursor);
        else if (code == 0x26 || code == 0x28)
            at = besideLine(value, cursor, code == 0x26);
        else if (words)
            at = code == 0x25 ? wordBefore(value, cursor) : wordAfter(value, cursor);
        else if (code == 0x25)
            at = some && !selects ? from : before(value, cursor);
        else
            at = some && !selects ? to : after(value, cursor);
        if (!selects)
            setProperty(L, box, "SelectionStart", -1.0);
        else if (number(*box, "SelectionStart") < 1)
            setProperty(L, box, "SelectionStart", double(cursor + 1));
        setProperty(L, box, "CursorPosition", double(at + 1));
        return true;
    }
    if (!flag(*box, "TextEditable"))
        return true;
    if (code == 0x08 || code == 0x2E) {
        if (from == to && code == 0x08)
            from = words ? wordBefore(value, cursor) : before(value, cursor);
        else if (from == to)
            to = words ? wordAfter(value, cursor) : after(value, cursor);
        value.erase(from, to - from);
    } else if (code == 0x0D && value.size() < kMaxText) {
        value.replace(from, to - from, 1, '\n');
        ++from;
    } else {
        return true;
    }
    writeText(L, box, value, marked, from);
    return true;
}

// leakd.fr
void openGuiInput(Env&) {
    registerMethod("BasePlayerGui", "GetGuiObjectsAtPosition", objectsAtPosition);
    registerMethod("BasePlayerGui", "GetGuiObjectsInCircle", objectsInCircle);
    registerMethod("LayerCollector", "GetGuiObjectsAtPosition", objectsAtPosition);
    registerMethod("TextBox", "CaptureFocus", captureFocusMethod);
    registerMethod("TextBox", "ReleaseFocus", releaseFocusMethod);
    registerMethod("TextBox", "IsFocused", isFocused);
    registerMethod("UserInputService", "GetFocusedTextBox", getFocusedTextBox);
    registerPropertyHook("GuiObject", "Interactable", stateLost);
    registerMethod("UIPageLayout", "JumpTo", jumpTo, nullptr, false);
    registerMethod("UIPageLayout", "JumpToIndex", jumpToIndex);
    registerMethod("UIPageLayout", "Next", nextPage);
    registerMethod("UIPageLayout", "Previous", previousPage);
    registerProperty("UIPageLayout", "CurrentPage", getCurrentPage, nullptr);
    registerMethod("ScrollingFrame", "GetScrollVelocity", getScrollVelocity);
    registerMethod("ScrollingFrame", "ResetScrollVelocity", resetScrollVelocity);
    registerMethod("UIDragDetector", "GetReferencePosition", referencePosition);
    registerMethod("UIDragDetector", "GetReferenceRotation", referenceRotation);
    registerMethod("UIDragDetector", "AddConstraintFunction", addConstraintFunction);
    registerMethod("UIDragDetector", "SetDragStyleFunction", setDragStyleFunction);
}

}
