// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/effort.h"
#include "engine/services/common.h"
#include "engine/services/gui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace rbx::services {
namespace {

namespace math = dt::math;

constexpr double kPi = 3.14159265358979323846;
constexpr int kCompleted = 4;

double bounceOut(double t) {
    constexpr double n = 7.5625, d = 2.75;
    if (t < 1 / d)
        return n * t * t;
    if (t < 2 / d) {
        t -= 1.5 / d;
        return n * t * t + 0.75;
    }
    if (t < 2.5 / d) {
        t -= 2.25 / d;
        return n * t * t + 0.9375;
    }
    t -= 2.625 / d;
    return n * t * t + 0.984375;
}

float easeIn(float t, int style) {
    switch (style) {
    case 1: return float(1.0 - std::cos(double(t) * (kPi / 2)));
    case 2: return t * t * ((1.70158f + 1.0f) * t - 1.70158f) + 0.0f;
    case 3: return t * t;
    case 4: return std::pow(t, 4.0f);
    case 5: return std::pow(t, 5.0f);
    case 6: return float(1.0 - bounceOut(1.0f - t));
    case 7:
        return float(std::sin(13.0 * (kPi / 2) * double(t)) * std::pow(2.0, double(10.0f * (t - 1.0f))));
    case 8: return t <= 0 ? 0.0f : std::pow(2.0f, 10.0f * (t - 1.0f));
    case 9: return 1.0f - std::sqrt(1.0f - t * t);
    case 10: return std::pow(t, 3.0f);
    default: return t;
    }
}

// made by Prostone - leakd.fr
float ease(double alpha, int style, int direction) {
    float t = std::clamp(float(alpha), 0.0f, 1.0f);
    if (direction == 0)
        return easeIn(t, style);
    if (direction == 1)
        return 1.0f - easeIn(1.0f - t, style);
    return t < 0.5f ? easeIn(2.0f * t, style) / 2.0f : 1.0f - easeIn(2.0f - 2.0f * t, style) / 2.0f;
}

float mix(float a, float b, float t) { return a + (b - a) * t; }

bool tweenable(const Variant& v) {
    return std::holds_alternative<double>(v) || std::holds_alternative<bool>(v) || std::holds_alternative<CFrame>(v) ||
           std::holds_alternative<Rect>(v) || std::holds_alternative<Color3>(v) || std::holds_alternative<UDim>(v) ||
           std::holds_alternative<UDim2>(v) || std::holds_alternative<Vector2>(v) || std::holds_alternative<Vector2int16>(v) ||
           std::holds_alternative<Vector3>(v) || std::holds_alternative<EnumValue>(v);
}

UDim mixDim(const UDim& a, const UDim& b, float t) {
    return {mix(a.scale, b.scale, t), int32_t(std::lround(mix(float(a.offset), float(b.offset), t)))};
}

Variant interpolate(const Variant& a, const Variant& b, double alpha) {
    float t = float(alpha);
    if (auto x = std::get_if<double>(&a))
        return *x + (std::get<double>(b) - *x) * alpha;
    if (auto x = std::get_if<CFrame>(&a))
        return math::lerp(*x, std::get<CFrame>(b), t);
    if (auto x = std::get_if<Vector3>(&a))
        return math::lerp(*x, std::get<Vector3>(b), t);
    if (auto x = std::get_if<Vector2>(&a)) {
        const Vector2& y = std::get<Vector2>(b);
        return Vector2{mix(x->x, y.x, t), mix(x->y, y.y, t)};
    }
    if (auto x = std::get_if<Color3>(&a)) {
        const Color3& y = std::get<Color3>(b);
        return Color3{mix(x->r, y.r, t), mix(x->g, y.g, t), mix(x->b, y.b, t)};
    }
    if (auto x = std::get_if<UDim>(&a))
        return mixDim(*x, std::get<UDim>(b), t);
    if (auto x = std::get_if<UDim2>(&a)) {
        const UDim2& y = std::get<UDim2>(b);
        return UDim2{mixDim(x->x, y.x, t), mixDim(x->y, y.y, t)};
    }
    if (auto x = std::get_if<Rect>(&a)) {
        const Rect& y = std::get<Rect>(b);
        return Rect{{mix(x->min.x, y.min.x, t), mix(x->min.y, y.min.y, t)}, {mix(x->max.x, y.max.x, t), mix(x->max.y, y.max.y, t)}};
    }
    if (auto x = std::get_if<Vector2int16>(&a)) {
        const Vector2int16& y = std::get<Vector2int16>(b);
        return Vector2int16{int16_t(std::lround(mix(x->x, y.x, t))), int16_t(std::lround(mix(x->y, y.y, t)))};
    }
    if (auto x = std::get_if<bool>(&a))
        return *x + (std::get<bool>(b) - *x) * alpha != 0;
    return alpha >= 1 ? b : a;
}

// LeakD Env Logger
struct Property {
    std::string name;
    Variant goal, start;
    bool whole = false;
    bool taken = false;
    const api::Enum* items = nullptr;
};
struct TweenData {
    std::weak_ptr<Instance> target;
    uint64_t targetId = 0;
    TweenInfo info;
    std::vector<Property> properties;
    double elapsed = 0;
    int cycle = 0;
    bool playing = false;
    bool paused = false;
    bool fresh = false;
    bool ever = false, again = false;
    uint64_t order = 0;
};
struct GuiTween {
    std::weak_ptr<Instance> object;
    double elapsed = 0, duration = 0;
    int style = 0, direction = 0;
    bool moves = false, sizes = false;
    UDim2 fromPosition, toPosition, fromSize, toSize;
    int callback = LUA_NOREF;
    bool done = false;
};
struct TweenServiceData {
    struct Played {
        uint64_t order;
        std::weak_ptr<Instance> tween;
    };
    std::unordered_map<uint64_t, std::vector<Played>> playing;
    std::vector<std::pair<uint64_t, InstanceRef>> running;
    uint64_t played = 0;
    size_t kept = 0;
    std::vector<std::shared_ptr<GuiTween>> gui;
};

void setPlayback(lua_State* L, const InstanceRef& tween, const char* state) {
    if (const Variant* held = tween->properties.held("PlaybackState"))
        if (const EnumValue* now = std::get_if<EnumValue>(held); now && now->item && !std::strcmp(now->item->name, state)) {
            effort::gCount.looks += 4;
            return;
        }
    setProperty(L, tween, "PlaybackState", enumValue("PlaybackState", state));
}

// by LeakD
void finish(lua_State* L, const InstanceRef& tween, const char* state) {
    TweenData& data = stateOf<TweenData>(tween);
    data.playing = data.paused = false;
    setPlayback(L, tween, state);
    fire(L, tween, "Completed", {enumValue("PlaybackState", state)});
}

Variant countedAs(const Property& p, const Variant& value) {
    if (const EnumValue* e = std::get_if<EnumValue>(&value); e && p.items)
        return double(e->item ? e->item->value : 0);
    return value;
}

void apply(lua_State* L, TweenData& data, double alpha) {
    InstanceRef target = data.target.lock();
    if (!target)
        return;
    double eased = ease(alpha, data.info.easingStyle, data.info.easingDirection);
    for (const Property& p : data.properties) {
        if (p.taken)
            continue;
        Variant value = interpolate(p.start, p.goal, alpha >= 1 ? 1.0 : eased);
        if (double* n = std::get_if<double>(&value); n && p.whole)
            *n = std::round(*n);
        if (const double* n = std::get_if<double>(&value); n && p.items) {
            const api::EnumItem* item = p.items->byValue(int(*n));
            if (!item)
                continue;
            value = EnumValue{p.items, item};
        }
        if (!setComputed(L, target, p.name, value))
            writeProperty(L, target, p.name, value);
    }
}

void takeOver(lua_State* L, const InstanceRef& tween) {
    const TweenData& data = stateOf<TweenData>(tween);
    const InstanceRef target = data.target.lock();
    const TweenServiceData& service = stateOf<TweenServiceData>(getService(envOf(L), "TweenService"));
    std::vector<TweenServiceData::Played> before;
    if (target) {
        if (const auto same = service.playing.find(data.targetId); same != service.playing.end())
            before = same->second;
    } else {
        for (const auto& [id, tweens] : service.playing)
            before.insert(before.end(), tweens.begin(), tweens.end());
        std::sort(before.begin(), before.end(), [](const auto& a, const auto& b) { return a.order < b.order; });
    }
    for (const TweenServiceData::Played& played : before) {
        const InstanceRef other = played.tween.lock();
        if (other == tween)
            break;
        if (!other)
            continue;
        TweenData& o = stateOf<TweenData>(other);
        if (!(o.playing || o.paused) || o.target.lock() != target)
            continue;
        bool took = false, left = false;
        for (Property& a : o.properties) {
            const bool same = !a.taken && std::any_of(data.properties.begin(), data.properties.end(), [&](const Property& b) { return a.name == b.name; });
            took = took || same;
            a.taken = a.taken || same;
            left = left || !a.taken;
        }
        if (took && !left)
            finish(L, other, "Cancelled");
    }
}

// Discord: prostone_hel - leakd.fr
void advance(lua_State* L, const InstanceRef& tween) {
    TweenData& data = stateOf<TweenData>(tween);
    if (data.fresh)
        takeOver(L, tween);
    data.fresh = false;
    const TweenInfo& info = data.info;
    double duration = std::max(0.0f, info.time), delay = std::max(0.0f, info.delayTime);
    double span = info.reverses ? duration * 2 : duration;
    data.elapsed += envOf(L).scheduler->frameTime();
    double local = data.elapsed - delay;
    if (local < -1e-9) {
        if (!data.again || data.cycle > 0)
            setPlayback(L, tween, "Delayed");
        return;
    }
    if (local < span - 1e-9) {
        setPlayback(L, tween, "Playing");
        apply(L, data, local <= duration ? local / duration : 1 - (local - duration) / duration);
        return;
    }
    apply(L, data, info.reverses ? 0.0 : 1.0);
    ++data.cycle;
    if (info.repeatCount >= 0 && data.cycle > info.repeatCount)
        finish(L, tween, "Completed");
    else
        data.elapsed = 0;
}

bool advanceAll(lua_State* L) {
    Env& env = envOf(L);
    std::vector<std::pair<uint64_t, InstanceRef>>& running = stateOf<TweenServiceData>(getService(env, "TweenService")).running;
    auto over = [](const auto& entry) {
        const TweenData& data = stateOf<TweenData>(entry.second);
        return !data.playing || data.order != entry.first;
    };
    const auto now = running;
    for (auto it = now.rbegin(); it != now.rend() && !env.expired(); ++it)
        if (!over(*it))
            advance(L, it->second);
    std::erase_if(running, over);
    return !running.empty();
}

int playTween(lua_State* L) {
    InstanceRef tween = self(L);
    TweenData& data = stateOf<TweenData>(tween);
    InstanceRef target = data.target.lock();
    if (!target || data.playing)
        return 0;
    Env& env = envOf(L);
    TweenServiceData& service = stateOf<TweenServiceData>(getService(env, "TweenService"));
    auto over = [&](const TweenServiceData::Played& played) {
        InstanceRef t = played.tween.lock();
        return !t || t == tween || !(stateOf<TweenData>(t).playing || stateOf<TweenData>(t).paused);
    };
    if (service.playing.size() > 1024 && service.playing.size() > 2 * service.kept) {
        std::erase_if(service.playing, [&](auto& entry) {
            std::erase_if(entry.second, over);
            return entry.second.empty();
        });
        service.kept = service.playing.size();
    }
    std::vector<TweenServiceData::Played>& others = service.playing[data.targetId];
    std::erase_if(others, over);
    if (!data.paused) {
        for (Property& p : data.properties) {
            p.start = countedAs(p, readProperty(target, p.name));
            p.taken = false;
        }
        data.elapsed = 0;
        data.cycle = 0;
    }
    data.playing = data.fresh = true;
    data.paused = false;
    data.again = data.ever;
    data.ever = true;
    data.order = service.played++;
    others.push_back({data.order, tween});
    setPlayback(L, tween, data.info.delayTime > 0 && !data.again ? "Delayed" : "Playing");
    if (service.running.empty())
        env.scheduler->addRenderHook(advanceAll);
    service.running.emplace_back(data.order, tween);
    return 0;
}

// by LeakD - leakd.fr
int pauseTween(lua_State* L) {
    InstanceRef tween = self(L);
    TweenData& data = stateOf<TweenData>(tween);
    if (data.playing && data.elapsed >= data.info.delayTime) {
        data.playing = false;
        data.paused = true;
        setPlayback(L, tween, "Paused");
    }
    return 0;
}

int cancelTween(lua_State* L) {
    InstanceRef tween = self(L);
    TweenData& data = stateOf<TweenData>(tween);
    if (data.playing || data.paused || enumNumber(*tween, "PlaybackState") == kCompleted)
        finish(L, tween, "Cancelled");
    return 0;
}

void endGuiTween(Env& env, GuiTween& tween, const char* status) {
    tween.done = true;
    if (tween.callback == LUA_NOREF)
        return;
    lua_getref(env.L, tween.callback);
    lua_unref(env.L, tween.callback);
    tween.callback = LUA_NOREF;
    lua_State* co = lua_tothread(env.L, -1);
    dt::push(co, enumValue("TweenStatus", status));
    env.scheduler->defer(co, 1);
    lua_pop(env.L, 1);
}

bool advanceGuiTween(lua_State* L, const std::shared_ptr<GuiTween>& tween) {
    if (tween->done)
        return false;
    InstanceRef object = tween->object.lock();
    Env& env = envOf(L);
    if (!object || env.expired()) {
        tween->done = true;
        return false;
    }
    tween->elapsed += env.scheduler->frameTime();
    double alpha = tween->duration > 0 ? std::min(1.0, tween->elapsed / tween->duration) : 1.0;
    double eased = alpha >= 1 - 1e-9 ? 1.0 : ease(alpha, tween->style, tween->direction);
    if (tween->sizes)
        writeProperty(L, object, "Size", interpolate(Variant{tween->fromSize}, Variant{tween->toSize}, eased));
    if (tween->moves)
        writeProperty(L, object, "Position", interpolate(Variant{tween->fromPosition}, Variant{tween->toPosition}, eased));
    if (alpha < 1 - 1e-9)
        return true;
    if (tween->callback != LUA_NOREF && !object->isDescendantOf(env.game.get())) {
        lua_unref(L, tween->callback);
        tween->callback = LUA_NOREF;
    }
    endGuiTween(env, *tween, "Completed");
    return false;
}

// leakd.fr
UDim2 checkUDim2(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    std::optional<Variant> v = dt::toVariant(L, idx);
    const UDim2* udim = v ? std::get_if<UDim2>(&*v) : nullptr;
    if (!udim)
        castError(L, idx, "UDim2");
    return *udim;
}

int startGuiTween(lua_State* L, bool sizes, bool moves) {
    InstanceRef object = self(L);
    Env& env = envOf(L);
    auto tween = std::make_shared<GuiTween>();
    tween->object = object;
    tween->sizes = sizes;
    tween->moves = moves;
    int at = 2;
    if (sizes)
        tween->toSize = checkUDim2(L, at++);
    if (moves)
        tween->toPosition = checkUDim2(L, at++);
    tween->direction = lua_isnoneornil(L, at) ? 1 : checkEnum(L, at, "EasingDirection")->value;
    tween->style = lua_isnoneornil(L, at + 1) ? 3 : checkEnum(L, at + 1, "EasingStyle")->value;
    double time = optNumber(L, at + 2, 1.0);
    tween->duration = time > 0 && std::isfinite(time) ? time : 0;
    bool override = optBool(L, at + 3);
    bool hasCallback = !lua_isnoneornil(L, at + 4);
    if (hasCallback)
        checkFunction(L, at + 4);
    if (!env.game || !object->isDescendantOf(env.game.get()))
        raiseError(L, "Can only tween objects in the workspace");
    TweenServiceData& service = stateOf<TweenServiceData>(getService(env, "TweenService"));
    std::erase_if(service.gui, [](const std::shared_ptr<GuiTween>& t) { return t->done || t->object.expired(); });
    auto conflicts = [&](const std::shared_ptr<GuiTween>& t) {
        return t->object.lock() == object && ((sizes && t->sizes) || (moves && t->moves));
    };
    if (!override && std::any_of(service.gui.begin(), service.gui.end(), conflicts)) {
        lua_pushboolean(L, false);
        return 1;
    }
    for (const std::shared_ptr<GuiTween>& other : std::vector<std::shared_ptr<GuiTween>>(service.gui))
        if (conflicts(other))
            endGuiTween(env, *other, "Canceled");
    if (service.gui.size() >= 4096) {
        lua_pushboolean(L, false);
        return 1;
    }
    auto current = [&](const char* name) {
        Variant v = readProperty(object, name);
        const UDim2* udim = std::get_if<UDim2>(&v);
        return udim ? *udim : UDim2{};
    };
    if (sizes)
        tween->fromSize = current("Size");
    if (moves)
        tween->fromPosition = current("Position");
    if (hasCallback) {
        lua_State* co = lua_newthread(L);
        threadInfo(co).scope = 0;
        lua_pushvalue(L, at + 4);
        lua_xmove(L, co, 1);
        tween->callback = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    service.gui.push_back(tween);
    env.scheduler->addRenderHook([tween](lua_State* main) { return advanceGuiTween(main, tween); });
    lua_pushboolean(L, true);
    return 1;
}

// by Prostone
int tweenPosition(lua_State* L) { return startGuiTween(L, false, true); }
int tweenSize(lua_State* L) { return startGuiTween(L, true, false); }
int tweenSizeAndPosition(lua_State* L) { return startGuiTween(L, true, true); }

std::string propertyType(const api::ValueType& type) {
    if (type.category == api::TypeCategory::Enum)
        return "int";
    if (type.category == api::TypeCategory::Class)
        return "DescribedBase";
    return type.name == std::string_view("CFrame") ? "CoordinateFrame" : type.name;
}

std::string givenType(lua_State* L, int idx) {
    if (toInstance(L, idx))
        return "Instance";
    std::optional<Variant> value = dt::toVariant(L, idx);
    return value && std::holds_alternative<EnumValue>(*value) ? "token" : castName(L, idx);
}

std::optional<Variant> goalFor(lua_State* L, const Variant& current, std::string_view type) {
    if (std::holds_alternative<double>(current) || std::holds_alternative<bool>(current)) {
        if (lua_type(L, -1) != LUA_TNUMBER && lua_type(L, -1) != LUA_TBOOLEAN)
            return std::nullopt;
        const double given = lua_isboolean(L, -1) ? double(lua_toboolean(L, -1)) : lua_tonumber(L, -1);
        if (std::holds_alternative<bool>(current))
            return Variant{given != 0};
        return Variant{type == "float" ? double(float(given)) : given};
    }
    std::optional<Variant> goal = dt::toVariant(L, lua_gettop(L));
    return goal && goal->index() == current.index() ? goal : std::nullopt;
}

int create(lua_State* L) {
    for (int idx = 4; idx >= 3; --idx)
        if (lua_isnoneornil(L, idx))
            missingArgument(L, idx - 1);
    if (!lua_istable(L, 4) || (lua_objlen(L, 4) > 0 && castName(L, 4) == "Array"))
        castError(L, 4, "Dictionary");
    InstanceRef target = lua_isnil(L, 2) ? nullptr : checkObject(L, 2);
    TweenData data;
    data.target = target;
    data.targetId = target ? target->id : 0;
    data.info.time = 0;
    data.info.easingStyle = data.info.easingDirection = 0;
    if (std::optional<Variant> info = dt::toVariant(L, 3))
        if (const TweenInfo* given = std::get_if<TweenInfo>(&*info))
            data.info = *given;

// made by Prostone - leakd.fr
    lua_pushnil(L);
    while (lua_next(L, 4)) {
        if (lua_type(L, -2) != LUA_TSTRING)
            raiseError(L, "Unable to cast value to Dictionary");
        std::string name = lua_tostring(L, -2);
        if (!target)
            raiseError(L, "TweenService:Create failed because Instance is null");
        if (target->standIn)
            adaptStandIn(L, target, name, lua_gettop(L));
        const api::Member* member = target->cls->findMember(name);
        if (!member || member->kind != api::MemberKind::Property || !isScriptable(L, *member))
            raiseError(L, "TweenService:Create no property named '" + name + "' for object '" + target->name + "'");
        if (member->flags & api::kReadOnly)
            raiseError(L, "TweenService:Create property named '" + name + "' on object '" + target->name + "' is read only");
        const std::string_view type = member->type.name;
        const bool object = member->type.category == api::TypeCategory::Class;
        Property property{name};
        property.whole = type == "int" || type == "int64";
        if (member->type.category == api::TypeCategory::Enum)
            property.items = api::findEnum(type);
        Variant current = countedAs(property, readProperty(target, name));
        if (!tweenable(current) && !object)
            raiseError(L, "TweenService:Create property named '" + name + "' on object '" + target->name +
                              "' is not a data type that can be tweened");
        std::optional<Variant> goal = object ? std::nullopt : goalFor(L, current, type);
        if (!goal)
            raiseError(L, "TweenService:Create property named '" + name + "' cannot be tweened due to type mismatch (property is a '" +
                              propertyType(member->type) + "', but given type is '" + givenType(L, lua_gettop(L)) + "')");
        property.goal = std::move(*goal);
        property.start = std::move(current);
        data.properties.push_back(std::move(property));
        lua_pop(L, 1);
    }

    InstanceRef tween = createInstance(envOf(L), "Tween");
    tween->properties["Instance"] = target;
    tween->properties["TweenInfo"] = data.info;
    tween->properties["PlaybackState"] = enumValue("PlaybackState", "Begin");
    stateOf<TweenData>(tween) = std::move(data);
    pushInstance(L, tween);
    return 1;
}

int getValueFromTweenInfo(lua_State* L) {
    raiseError(L, "TweenService:GetValueFromTweenInfo is not yet enabled");
}

// LeakD Env Logger
int getValue(lua_State* L) {
    const api::EnumItem* direction = checkEnum(L, 4, "EasingDirection");
    const api::EnumItem* style = checkEnum(L, 3, "EasingStyle");
    double alpha = checkNumber(L, 2);
    if (style->value == 11 || style->value == 12)
        raiseError(L, "TweenService:GetValue does not support Enum.EasingStyle.Spring or Enum.EasingStyle.Bezier");
    lua_pushnumber(L, ease(alpha, style->value, direction->value));
    return 1;
}

}

double gui::easeAlpha(double alpha, int style, int direction) { return ease(alpha, style, direction); }

void openTween(Env&) {
    registerMethod("TweenService", "Create", create);
    registerMethod("TweenService", "GetValue", getValue);
    registerMethod("TweenService", "GetValueFromTweenInfo", getValueFromTweenInfo);
    registerMethod("TweenBase", "Play", playTween);
    registerMethod("TweenBase", "Pause", pauseTween);
    registerMethod("TweenBase", "Cancel", cancelTween);
    registerMethod("GuiObject", "TweenPosition", tweenPosition);
    registerMethod("GuiObject", "TweenSize", tweenSize);
    registerMethod("GuiObject", "TweenSizeAndPosition", tweenSizeAndPosition);
    registerMethod("GuiObject", "TweenPositionInternal", tweenPosition);
    registerMethod("GuiObject", "TweenSizeInternal", tweenSize);
    registerMethod("GuiObject", "TweenSizeAndPositionInternal", tweenSizeAndPosition);
}

}
