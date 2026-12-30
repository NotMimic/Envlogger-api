// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/gui_internal.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace rbx::services {
namespace {

using gui::Finger;
using gui::Touches;
using gui::World;
using Mode = Touches::Mode;

constexpr double kPanAfter = 10;
constexpr double kStill = 5;
constexpr double kSwipeFrom = 50;
constexpr double kPinchAfter = 10;
constexpr double kLongPress = 0.5;
constexpr double kShort = 0.15;
constexpr double kGlideEnds = 10;

InstanceRef userInput(Env& env) { return getService(env, "UserInputService"); }

std::vector<std::weak_ptr<Instance>> weak(const std::vector<InstanceRef>& objects) {
    return {objects.begin(), objects.end()};
}

std::vector<InstanceRef> alive(const std::vector<std::weak_ptr<Instance>>& objects) {
    std::vector<InstanceRef> out;
    for (const std::weak_ptr<Instance>& object : objects)
        if (InstanceRef held = object.lock())
            out.push_back(std::move(held));
    return out;
}

void fireGesture(lua_State* L, const InstanceRef& object, const char* event, const std::vector<Finger>& fingers,
    const std::vector<Variant>& rest) {
    if (!object)
        return;
    auto it = object->signals.find(event);
    if (it == object->signals.end())
        return;
    it->second->fire(L, [&](lua_State* T) {
        lua_createtable(T, int(fingers.size()), 0);
        int n = 0;
        for (const Finger& finger : fingers) {
            dt::push(T, Vector2{float(finger.x), float(finger.y)});
            lua_rawseti(T, -2, ++n);
        }
        for (const Variant& value : rest)
            dt::push(T, value);
        return 1 + int(rest.size());
    });
}

// by Prostone
void tell(lua_State* L, const std::vector<std::weak_ptr<Instance>>& objects, const char* event,
    const std::vector<Finger>& fingers, std::vector<Variant> rest) {
    for (const InstanceRef& object : alive(objects))
        fireGesture(L, object, event, fingers, rest);
    rest.push_back(fingers.front().processed);
    fireGesture(L, userInput(envOf(L)), event, fingers, rest);
}

Variant stateItem(const char* name) { return enumValue("UserInputState", name); }

bool watchPress(lua_State* L) {
    Env& env = envOf(L);
    Touches& t = gui::world(env).touches;
    const bool waits = t.fingers.size() == 1 && t.mode == Mode::None && !t.fingers.front().ended;
    if (!waits || env.scheduler->time() - t.fingers.front().began < kLongPress) {
        t.watching = waits;
        return waits;
    }
    t.watching = false;
    t.mode = Mode::Long;
    t.since = env.scheduler->time();
    tell(L, t.fingers.front().start, "TouchLongPress", t.fingers, {stateItem("Begin")});
    return false;
}

Vector2 canvasPosition(const Instance& frame) {
    Variant value = getProperty(frame, "CanvasPosition");
    const Vector2* at = std::get_if<Vector2>(&value);
    return at ? *at : Vector2{};
}

bool scrollTo(lua_State* L, const InstanceRef& frame, double x, double y) {
    Env& env = envOf(L);
    const gui::Placed p = gui::place(env, frame);
    const gui::Scroll s = gui::scrollOf(env, frame, p.uw, p.uh, p.k);
    const Vector2 before = canvasPosition(*frame);
    const Vector2 to{float(std::clamp(x, 0.0, s.farX * p.k)), float(std::clamp(y, 0.0, s.farY * p.k))};
    if (to.x == before.x && to.y == before.y)
        return false;
    setProperty(L, frame, "CanvasPosition", to);
    return true;
}

void glide(lua_State* L) {
    Env& env = envOf(L);
    const double started = env.scheduler->time();
    gui::world(env).touches.glided = started;
    env.scheduler->addFrameHook([started](lua_State* T) {
        Env& env = envOf(T);
        Touches& t = gui::world(env).touches;
        InstanceRef frame = t.scrolls.lock();
        if (!frame || !t.fingers.empty() || t.since != started || std::hypot(t.speedX, t.speedY) < kGlideEnds) {
            t.speedX = t.speedY = 0;
            return false;
        }
        const double now = env.scheduler->time(), dt = now - std::exchange(t.glided, now);
        if (!(dt > 0))
            return true;
        t.canvasX += t.speedX * dt;
        t.canvasY += t.speedY * dt;
        const double less = std::exp(-dt);
        t.speedX *= less;
        t.speedY *= less;
        if (!scrollTo(T, frame, t.canvasX, t.canvasY) && std::abs(t.speedX) + std::abs(t.speedY) >= 60) {
            t.speedX = t.speedY = 0;
            return false;
        }
        return true;
    });
}

// made by Prostone - leakd.fr
void scrollBy(lua_State* L, Touches& t, double dx, double dy) {
    InstanceRef frame = t.scrolls.lock();
    if (!frame)
        return;
    if (!t.scrolling) {
        const Vector2 at = canvasPosition(*frame);
        t.scrolling = true;
        t.baseX = dx, t.baseY = dy;
        t.canvasX = at.x, t.canvasY = at.y;
        return;
    }
    scrollTo(L, frame, t.canvasX - (dx - t.baseX), t.canvasY - (dy - t.baseY));
}

void oneFinger(lua_State* L, World& w, double now) {
    Touches& t = w.touches;
    Finger& f = t.fingers.front();
    const double dx = f.x - f.startX, dy = f.y - f.startY, far = std::hypot(dx, dy);
    const bool moved = std::exchange(f.moved, false);
    const Vector2 total{float(dx), float(dy)};
    auto speed = [&] {
        const double seconds = now - t.since;
        return seconds > 0 ? Vector2{float(dx / seconds), float(dy / seconds)} : Vector2{};
    };
    if (t.mode == Mode::None && moved && far > kPanAfter) {
        t.mode = Mode::Pan;
        t.since = now;
        t.over = weak(gui::reached(gui::objectsUnder(envOf(L), f.x, f.y, true)));
        tell(L, t.over, "TouchPan", t.fingers, {total, Vector2{}, stateItem("Begin")});
    } else if (t.mode == Mode::Pan && moved) {
        tell(L, t.over, "TouchPan", t.fingers, {total, speed(), stateItem("Change")});
        scrollBy(L, t, dx, dy);
    }
    if (!f.ended)
        return;
    const std::vector<Finger> last = t.fingers;
    const Mode mode = std::exchange(t.mode, Mode::None);
    const Vector2 velocity = speed();
    t.fingers.clear();
    if (mode == Mode::Pan) {
        tell(L, t.over, "TouchPan", last, {total, velocity, stateItem("End")});
        if (far >= kSwipeFrom) {
            const char* way = std::abs(dx) >= std::abs(dy) ? dx > 0 ? "Right" : "Left" : dy > 0 ? "Down" : "Up";
            const Variant direction = enumValue("SwipeDirection", way);
            for (const InstanceRef& object : alive(last.front().start))
                fire(L, object, "TouchSwipe", {direction, 1.0});
            fire(L, userInput(envOf(L)), "TouchSwipe", {direction, 1.0, last.front().processed});
        }
        if (InstanceRef frame = t.scrolling ? t.scrolls.lock() : nullptr) {
            const Vector2 at = canvasPosition(*frame);
            t.canvasX = at.x, t.canvasY = at.y;
            t.speedX = -velocity.x, t.speedY = -velocity.y;
            t.since = now;
            glide(L);
        }
    } else if (mode == Mode::Long) {
        tell(L, last.front().start, "TouchLongPress", last, {stateItem("End")});
        return;
    }
    const Vector2 at{float(last.front().x), float(last.front().y)};
    if (mode == Mode::None && far < kStill) {
        tell(L, last.front().start, "TouchTap", last, {});
        fire(L, userInput(envOf(L)), "TouchTapInWorld", {at, false});
    } else if (now - last.front().began < kShort) {
        fire(L, userInput(envOf(L)), "TouchTapInWorld", {at, true});
    }
}

// LeakD Env Logger
void twoFingers(lua_State* L, World& w, double now) {
    Touches& t = w.touches;
    const Finger &a = t.fingers[0], &b = t.fingers[1];
    const double apart = std::hypot(a.x - b.x, a.y - b.y), before = std::hypot(a.startX - b.startX, a.startY - b.startY);
    const double scale = before > 0 ? apart / before : 1;
    bool moved = false, ended = false;
    for (Finger& finger : t.fingers) {
        moved = std::exchange(finger.moved, false) || moved;
        ended = ended || finger.ended;
    }
    auto speed = [&] { return now > t.since ? (scale - 1) / (now - t.since) : 0.0; };
    if (t.mode != Mode::Pinch && moved && std::abs(apart - before) > kPinchAfter) {
        t.mode = Mode::Pinch;
        t.since = now;
        t.over = weak(gui::reached(gui::objectsUnder(envOf(L), (a.x + b.x) / 2, (a.y + b.y) / 2, true)));
        tell(L, t.over, "TouchPinch", t.fingers, {scale, 0.0, stateItem("Begin")});
    } else if (t.mode == Mode::Pinch && moved) {
        tell(L, t.over, "TouchPinch", t.fingers, {scale, speed(), stateItem("Change")});
    }
    if (!ended)
        return;
    if (t.mode == Mode::Pinch)
        tell(L, t.over, "TouchPinch", t.fingers, {scale, speed(), stateItem("End")});
    t.mode = Mode::None;
    if (a.ended && now - a.began < kShort)
        fire(L, userInput(envOf(L)), "TouchTapInWorld", {Vector2{float(a.x), float(a.y)}, true});
    std::erase_if(t.fingers, [](const Finger& finger) { return finger.ended; });
    for (Finger& finger : t.fingers)
        finger.startX = finger.x, finger.startY = finger.y;
}

}

bool guiTouch(lua_State* L, const InstanceRef& input, double id, double x, double y, int state, bool newType) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    Touches& t = w.touches;
    auto finger = std::find_if(t.fingers.begin(), t.fingers.end(), [&](const Finger& f) { return f.id == id && !f.ended; });
    auto at = [&](const InstanceRef& object, const char* event) { fire(L, object, event, {x, y}); };
    if (state == 0) {
        const std::vector<InstanceRef> hit = gui::objectsUnder(env, x, y, true), targets = gui::reached(hit);
        InstanceRef button = !targets.empty() && targets.back()->isA("GuiButton") ? targets.back() : nullptr;
        if (button)
            at(button, "MouseButton1Down");
        if (newType)
            fire(L, userInput(env), "LastInputTypeChanged", {enumValue("UserInputType", "Touch")});
        t.pressed = button;
        const bool first = t.fingers.empty();
        if (first) {
            t.mode = Mode::None;
            t.scrolling = false;
            t.speedX = t.speedY = 0;
            t.scrolls.reset();
            for (const InstanceRef& object : hit)
                if (object->isA("ScrollingFrame") && flag(*object, "ScrollingEnabled")) {
                    t.scrolls = object;
                    break;
                }
            gui::startDrag(L, targets, x, y);
        }
        for (const InstanceRef& object : targets) {
            at(object, "MouseEnter");
            fire(L, object, "InputBegan", {input});
        }
        if (t.fingers.size() >= 64)
            return gui::takes(targets);
        Finger f;
        f.id = id;
        f.startX = f.x = x;
        f.startY = f.y = y;
        f.began = env.scheduler->time();
        f.start = f.over = weak(targets);
        f.processed = gui::takes(targets);
        t.fingers.push_back(std::move(f));
        if (first && !t.watching) {
            t.watching = true;
            env.scheduler->addFrameHook(watchPress);
        }
        return t.fingers.back().processed;
    }
    if (finger == t.fingers.end())
        return false;
    const bool processed = finger->processed;
    const std::vector<InstanceRef> over = alive(finger->over);
    finger->x = x;
    finger->y = y;
    if (state == 1) {
        finger->moved = true;
        const std::vector<InstanceRef> hit = gui::objectsUnder(env, x, y, true);
        std::vector<InstanceRef> stays;
        for (const InstanceRef& object : over)
            if (std::find(hit.begin(), hit.end(), object) != hit.end()) {
                fire(L, object, "InputChanged", {input});
                stays.push_back(object);
            } else {
                at(object, "MouseLeave");
                fire(L, object, "InputEnded", {input});
            }
        finger->over = weak(stays);
        gui::moveDrag(L, x, y);
        return processed;
    }
    finger->ended = true;
    const bool tapped = std::hypot(x - finger->startX, y - finger->startY) < kStill;
    for (const InstanceRef& object : over) {
        if (object->isA("GuiButton")) {
            at(object, "MouseButton1Up");
            if (t.pressed.lock() == object) {
                t.pressed.reset();
                if (flag(*object, "Active"))
                    fire(L, object, "Activated", {input, double(gui::countClick(env, object))});
                fire(L, object, "MouseButton1Click");
            }
        }
        at(object, "MouseLeave");
        fire(L, object, "InputEnded", {input});
    }
    gui::endDrag(L, x, y);
    if (tapped)
        gui::pressBox(L, over, input);
    return processed;
}

// by LeakD
void guiTouchGestures(lua_State* L) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    if (w.touches.fingers.empty())
        return;
    if (w.touches.fingers.size() == 1)
        oneFinger(L, w, env.scheduler->time());
    else
        twoFingers(L, w, env.scheduler->time());
}

}
