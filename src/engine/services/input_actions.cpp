// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/internal.h"
#include "engine/services/common.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace rbx::services {
namespace {

struct Action {
    Variant state;
};
struct Binding {
    bool down = false;
};

std::string typeOf(const Instance& action) {
    Variant value = getProperty(action, "Type");
    const EnumValue* type = std::get_if<EnumValue>(&value);
    return type && type->item ? type->item->name : "Bool";
}

Variant atRest(const std::string& type) {
    if (type == "Direction1D")
        return 0.0;
    if (type == "Direction2D")
        return Vector2{};
    if (type == "Direction3D")
        return Vector3{};
    if (type == "ViewportPosition")
        return Vector2{-1, -1};
    return false;
}

Variant stateNow(const InstanceRef& action) {
    const Variant& state = stateOf<Action>(action).state;
    return std::holds_alternative<std::monostate>(state) ? atRest(typeOf(*action)) : state;
}

InstanceRef contextOf(const Instance& action) {
    for (InstanceRef at = action.parent.lock(); at; at = at->parent.lock())
        if (at->isA("InputContext"))
            return at;
    return nullptr;
}

// by LeakD - leakd.fr
bool active(lua_State* L, const InstanceRef& action) {
    InstanceRef context = contextOf(*action);
    return action->isDescendantOf(envOf(L).game.get()) && flag(*action, "Enabled") && (!context || flag(*context, "Enabled"));
}

void become(lua_State* L, const InstanceRef& action, const Variant& next) {
    const Variant before = stateNow(action);
    if (dt::repr(before) == dt::repr(next))
        return;
    stateOf<Action>(action).state = next;
    if (const bool* pressed = std::get_if<bool>(&next))
        fire(L, action, *pressed ? "Pressed" : "Released");
    fire(L, action, "StateChanged", {next});
}

Variant checkState(lua_State* L, int idx, const std::string& type, const char* caller) {
    std::optional<Variant> v = lua_isnumber(L, idx) && lua_type(L, idx) == LUA_TSTRING ? std::nullopt : dt::toVariant(L, idx);
    const Variant rest = atRest(type);
    if (v && v->index() == rest.index())
        return *v;
    const char* kind = type == "Bool" ? "bool" : type == "Direction1D" ? "number" : type == "Direction3D" ? "Vector3" : "Vector2";
    raiseError(L, std::string(caller) + ":Fire() on InputActionType." + type + " should be called with a " + kind + " state");
}

int fireAction(lua_State* L) {
    InstanceRef action = self(L);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (active(L, action))
        become(L, action, checkState(L, 2, typeOf(*action), "Action"));
    return 0;
}

int fireBinding(lua_State* L) {
    InstanceRef binding = self(L), action = binding->parent.lock();
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (dt::repr(getProperty(*binding, "Type")) != "Enum.InputBindingType.Scriptable")
        raiseError(L, "InputBinding:Fire() can only be called when Type is Scriptable");
    if (action && action->isA("InputAction") && active(L, action))
        become(L, action, checkState(L, 2, typeOf(*action), "InputBinding"));
    return 0;
}

int getState(lua_State* L) {
    dt::push(L, stateNow(self(L)));
    return 1;
}

// leakd.fr
void typeChanged(lua_State* L, const InstanceRef& action, const Variant&) {
    const Variant rest = atRest(typeOf(*action));
    const bool other = dt::repr(stateNow(action)) != dt::repr(rest);
    stateOf<Action>(action).state = rest;
    if (other)
        fire(L, action, "StateChanged", {rest});
}

void enabledChanged(lua_State* L, const InstanceRef& changed, const Variant&) {
    std::vector<InstanceRef> below{changed};
    if (changed->isA("InputContext"))
        changed->collectDescendants(below);
    for (const InstanceRef& action : below)
        if (action->isA("InputAction") && !active(L, action))
            become(L, action, atRest(typeOf(*action)));
}

void bindingChanged(lua_State* L, const InstanceRef& binding, const Variant&) {
    if (!std::exchange(stateOf<Binding>(binding).down, false))
        return;
    if (const InstanceRef action = binding->parent.lock(); action && action->isA("InputAction"))
        become(L, action, atRest(typeOf(*action)));
}

void preferredBinding(lua_State* L, const InstanceRef& action) {
    InstanceRef found;
    if (action->isDescendantOf(envOf(L).game.get()))
        for (const InstanceRef& child : action->children)
            if (!found && child->isA("InputBinding") && dt::repr(getProperty(*child, "Type")) == "Enum.InputBindingType.Automatic")
                for (const char* key : {"KeyCode", "Up", "Down", "Left", "Right", "Forward", "Backward"})
                    if (enumNumber(*child, key) > 0)
                        found = child;
    pushInstance(L, found);
}

using Keys = std::vector<std::string>;

bool has(const Keys& keys, const std::string& key) { return std::find(keys.begin(), keys.end(), key) != keys.end(); }

std::string keyOf(const Instance& binding, const char* property) {
    const Variant value = getProperty(binding, property);
    const EnumValue* key = std::get_if<EnumValue>(&value);
    return key && key->item && key->item->value ? key->item->name : "";
}

// by Prostone
float heldBy(const Instance& binding, const Keys& held, const char* property) {
    const std::string key = keyOf(binding, property);
    const auto at = std::find(held.begin(), held.end(), key);
    if (key.empty() || at == held.end())
        return 0;
    for (const char* name : {"PrimaryModifier", "SecondaryModifier"})
        if (const std::string modifier = keyOf(binding, name); !modifier.empty() && std::find(held.begin(), at, modifier) == at)
            return 0;
    return 1;
}

Variant heldState(const Instance& binding, const std::string& type, const Keys& held) {
    const auto on = [&](const char* property) { return heldBy(binding, held, property); };
    if (link(binding, "UIModifier"))
        return atRest(type);
    if (type == "Bool")
        return on("KeyCode") > 0;
    Vector3 way;
    if (type == "Direction1D")
        way.x = on("Up") - on("Down") + on("KeyCode");
    else if (type == "Direction2D" || type == "Direction3D")
        way = {on("Right") - on("Left"), on("Up") - on("Down"), type == "Direction3D" ? on("Backward") - on("Forward") : 0};
    else
        return atRest(type);
    const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
    float scale = float(number(binding, "Scale"));
    if (length > 1 && flag(binding, "ClampMagnitudeToOne"))
        scale /= length;
    const auto scaled = [&](float v, float by) { return v * by * scale + 0.0f; };
    if (type == "Direction1D")
        return double(scaled(way.x, 1));
    if (type == "Direction3D") {
        const Vector3 by = vectorOf(binding, "Vector3Scale");
        return Vector3{scaled(way.x, by.x), scaled(way.y, by.y), scaled(way.z, by.z)};
    }
    const Variant given = getProperty(binding, "Vector2Scale");
    const Vector2* by = std::get_if<Vector2>(&given);
    return Vector2{scaled(way.x, by ? by->x : 1), scaled(way.y, by ? by->y : 1)};
}

template <class Wanted>
std::vector<InstanceRef> bindingsWith(lua_State* L, Wanted wanted) {
    std::vector<InstanceRef> found;
    for (const std::weak_ptr<Instance>& weak : envOf(L).instances)
        if (InstanceRef binding = weak.lock(); binding && binding->isA("InputBinding") && enumNumber(*binding, "Type") == 0
            && wanted(*binding))
            if (InstanceRef action = binding->parent.lock(); action && action->isA("InputAction") && active(L, action))
                found.push_back(binding);
    return found;
}

// made by Prostone - leakd.fr
}

void boundInput(lua_State* L, const std::vector<std::string>& held, const std::string& key, bool down) {
    struct Heard {
        InstanceRef binding, action;
        double priority;
        bool sinks;
    };
    std::vector<Heard> heard;
    const auto names = [&](const Instance& binding) {
        for (const char* property : {"KeyCode", "Up", "Down", "Left", "Right", "Forward", "Backward", "PrimaryModifier", "SecondaryModifier"})
            if (keyOf(binding, property) == key)
                return true;
        return false;
    };
    for (const InstanceRef& binding : bindingsWith(L, names)) {
        const InstanceRef action = binding->parent.lock(), context = contextOf(*action);
        const bool modifies = keyOf(*binding, "PrimaryModifier") == key || keyOf(*binding, "SecondaryModifier") == key;
        heard.push_back({binding, action, context ? number(*context, "Priority") : 1000, context && flag(*context, "Sink") && !modifies});
    }
    std::stable_sort(heard.begin(), heard.end(), [](const Heard& a, const Heard& b) { return a.priority > b.priority; });
    double sunk = -std::numeric_limits<double>::infinity();
    for (const Heard& one : heard) {
        if (down && one.priority < sunk)
            break;
        if (one.sinks)
            sunk = std::max(sunk, one.priority);
        const std::string type = typeOf(*one.action), rest = dt::repr(atRest(type));
        const Variant next = heldState(*one.binding, type, held);
        stateOf<Binding>(one.binding).down = dt::repr(next) != rest;
        become(L, one.action, next);
    }
}

void boundButton(lua_State* L, const InstanceRef& button, bool down) {
    for (const InstanceRef& binding : bindingsWith(L, [&](const Instance& b) { return link(b, "UIButton") == button; }))
        if (const InstanceRef action = binding->parent.lock(); typeOf(*action) == "Bool")
            become(L, action, down);
}

void actionsMoved(lua_State* L, const std::vector<InstanceRef>& subtree) {
    static const api::Class* cls = api::findClass("InputAction");
    for (const InstanceRef& moved : subtree)
        if (moved->cls == cls && !active(L, moved))
            become(L, moved, atRest(typeOf(*moved)));
}

// LeakD Env Logger
void openInputActions() {
    registerMethod("InputAction", "GetState", getState);
    registerMethod("InputAction", "Fire", fireAction);
    registerMethod("InputBinding", "Fire", fireBinding);
    registerProperty("InputAction", "PreferredBinding", preferredBinding, nullptr);
    registerPropertyHook("InputAction", "Type", typeChanged);
    registerPropertyHook("InputAction", "Enabled", enabledChanged);
    registerPropertyHook("InputContext", "Enabled", enabledChanged);
    for (const char* key : {"KeyCode", "Up", "Down", "Left", "Right", "Forward", "Backward"})
        registerPropertyHook("InputBinding", key, bindingChanged);
}

}
