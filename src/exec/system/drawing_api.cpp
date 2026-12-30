// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/system.h"

#include "core/tags.h"
#include "core/text.h"
#include "datatypes/datatypes.h"
#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/person.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"
#include "engine/signal.h"
#include "engine/engine.h"
#include "engine/instance.h"
#include "exec/instances/common.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <new>

namespace rbx::exec::system {
namespace {

constexpr size_t kMaxData = 16u << 20;

enum class Kind { Bool, Number, Int, Font, String, Text, Data, Vector2, Color3 };

struct Property {
    const char* name;
    Kind kind;
    Variant initial;
};

struct Type {
    const char* name;
    std::vector<Property> properties;
};

const std::vector<Type>& types() {
    static const std::vector<Type> list = [] {
        const Variant zero = Vector2{}, black = Color3{}, off = false, one = 1.0, nothing = 0.0;
        const Property visible{"Visible", Kind::Bool, off}, order{"ZIndex", Kind::Int, one};
        auto make = [&](const char* name, std::vector<Property> own, Color3 color = Color3{}) {
            std::vector<Property> all = {visible, order, {"Transparency", Kind::Number, one}, {"Color", Kind::Color3, color}};
            all.insert(all.end(), own.begin(), own.end());
            return Type{name, std::move(all)};
        };
        const Property thickness{"Thickness", Kind::Number, one}, filled{"Filled", Kind::Bool, off};
        const Property position{"Position", Kind::Vector2, zero}, size{"Size", Kind::Vector2, zero};
        const Property data{"Data", Kind::Data, std::string()}, font{"Font", Kind::Font, nothing};
        return std::vector<Type>{
            make("Line", {{"From", Kind::Vector2, zero}, {"To", Kind::Vector2, zero}, thickness}),
            make("Text", {{"Text", Kind::Text, std::string()}, {"Size", Kind::Number, 16.0}, {"Center", Kind::Bool, off},
                             {"Outline", Kind::Bool, off}, {"OutlineColor", Kind::Color3, black}, position, font}),
            make("Image", {data, size, position, {"Rounding", Kind::Number, nothing}}, Color3{1, 1, 1}),
            make("Circle", {position, {"Radius", Kind::Number, nothing}, thickness, filled, {"NumSides", Kind::Int, 250.0}}),
            make("Square", {position, size, thickness, filled}),
            make("Triangle", {{"PointA", Kind::Vector2, zero}, {"PointB", Kind::Vector2, zero}, {"PointC", Kind::Vector2, zero},
                                 thickness, filled}),
            make("Quad", {{"PointA", Kind::Vector2, zero}, {"PointB", Kind::Vector2, zero}, {"PointC", Kind::Vector2, zero},
                             {"PointD", Kind::Vector2, zero}, thickness, filled}),
            {"Font", {visible, order, font, data}},
            {"Shader", {{"Visible", Kind::Bool, true}, order, {"Vertex", Kind::String, std::string()}, {"Pixel", Kind::String, std::string()},
                           position, size}},
        };
    }();
    return list;
}

// leakd.fr
std::string metatableName(const Type& type) {
    return std::string("Drawing") + type.name;
}

struct Drawing {
    const Type* type = nullptr;
    std::string name;
    std::map<std::string, Variant, std::less<>> values;
    std::map<std::string, Variant, std::less<>> uniforms;
    size_t held = 0;
    bool destroyed = false;
};

char kLiveKey;

constexpr int kUiAdvance[] = {
    267, 298, 292, 840, 622, 759, 739, 159, 454, 454, 486, 683, 198, 551, 210, 476,
    628, 320, 575, 589, 629, 628, 635, 546, 631, 630, 213, 264, 555, 723, 539, 524,
    1013, 674, 613, 772, 707, 513, 504, 778, 692, 246, 530, 599, 432, 861, 703, 786,
    579, 788, 608, 587, 541, 675, 676, 976, 621, 584, 541, 423, 658, 423, 629, 733,
    257, 676, 676, 607, 676, 620, 329, 676, 640, 246, 248, 515, 246, 1030, 640, 640,
    676, 676, 373, 522, 364, 640, 561, 820, 479, 563, 455, 462, 291, 462, 519};

constexpr int kUiLatin[] = {
    267, 0, 0, 620, 0, 0, 0, 0, 0, 792, 0, 461, 0, 0, 0, 0, 410, 0, 0, 0, 0, 0, 0, 212, 0, 0, 0, 0, 0, 0, 0, 0,
    674, 674, 674, 674, 674, 674, 0, 772, 513, 513, 513, 513, 246, 246, 246, 246, 0, 703, 786, 786, 786, 786, 786, 0, 0, 675, 675, 675, 675, 584, 0, 681,
    676, 676, 676, 676, 676, 676, 0, 607, 620, 620, 620, 620, 246, 246, 246, 246, 0, 640, 640, 640, 640, 640, 640, 0, 0, 640, 640, 640, 640, 563, 0, 563};

float textAdvance(int font, uint32_t c, float size) {
    if (c == '\r')
        return 0;
    if (c == '\t')
        return 4 * textAdvance(font, ' ', size);
    if (font == 1 || font == 2)
        return size * 7.0f / 13.0f;
    if (font == 3)
        return 0.464f * size;
    int advance = c >= 32 && c <= 126 ? kUiAdvance[c - 32] : c >= 0xA0 && c <= 0xFF ? kUiLatin[c - 0xA0] : 0;
    if (!advance)
        advance = kUiAdvance['?' - 32];
    return static_cast<float>(advance) * (1.0f / 1400.0f) * size;
}

Vector2 textBounds(const std::string& text, double size, int font) {
    float width = 0, widest = 0;
    size_t lines = 0;
    for (size_t i = 0; i < text.size();) {
        uint32_t c = 0;
        const size_t length = text::utf8Sequence(text, i, c);
        if (!length)
            c = 0xFFFD;
        i += std::max<size_t>(length, 1);
        if (c == '\n') {
            ++lines;
            width = 0;
            continue;
        }
        width += textAdvance(font, c, static_cast<float>(size));
        widest = std::max(widest, width);
    }
    if (width > 0 || !lines)
        ++lines;
    return Vector2{widest, static_cast<float>(lines * size)};
}

// by Prostone
Drawing* drawingAt(lua_State* L, int idx) {
    return static_cast<Drawing*>(lua_touserdatatagged(L, idx, kTagDrawing));
}

Drawing& methodSelf(lua_State* L) {
    Drawing* drawing = drawingAt(L, 1);
    if (!drawing)
        luaL_error(L, "%s argument #1 (userdata expected%s%s)", lua_isnone(L, 1) ? "missing" : "invalid", lua_isnone(L, 1) ? "" : ", got ",
            lua_isnone(L, 1) ? "" : luaL_typename(L, 1));
    return *drawing;
}

Drawing& checkDrawing(lua_State* L, int idx) {
    Drawing* drawing = drawingAt(L, idx);
    if (!drawing)
        luaL_typeerrorL(L, idx, "Drawing");
    return *drawing;
}

const Property* findProperty(const Drawing& drawing, std::string_view name) {
    for (const Property& p : drawing.type->properties)
        if (name == p.name)
            return &p;
    return nullptr;
}

std::optional<log::Event> accessEvent(lua_State* L, log::Kind kind, const Drawing& drawing, const std::string& key, int valueIdx) {
    Env& env = envOf(L);
    if (!env.log.enabled || threadInfo(L).internal || (kind == log::Kind::Get && !env.config.logReads))
        return std::nullopt;
    log::Event e;
    e.kind = kind;
    e.seq = env.nextSeq++;
    if (env.observer && env.observer->brief()) {
        e.target = "Drawing." + key;
        return e;
    }
    e.receiver = log::capture(L, 1);
    e.receiver.text = drawing.name;
    e.member = key;
    e.target = drawing.name + "." + key;
    (kind == log::Kind::Get ? e.results : e.args).push_back(log::capture(L, valueIdx));
    return e;
}

// made by Prostone - leakd.fr
void logAccess(lua_State* L, log::Kind kind, const Drawing& drawing, const std::string& key, int valueIdx) {
    if (std::optional<log::Event> e = accessEvent(L, kind, drawing, key, valueIdx))
        logEvent(L, std::move(*e));
}

void pushProperty(lua_State* L, const Drawing& drawing, std::string_view key) {
    if (key == "__OBJECT_EXISTS") {
        lua_pushboolean(L, !drawing.destroyed);
    } else if (key == "TextBounds" && std::strcmp(drawing.type->name, "Text") == 0) {
        auto value = [&](const char* name) {
            auto it = drawing.values.find(name);
            return it != drawing.values.end() ? it->second : findProperty(drawing, name)->initial;
        };
        dt::push(L, Variant(textBounds(std::get<std::string>(value("Text")), std::get<double>(value("Size")),
                                int(std::get<double>(value("Font"))))));
    } else if (const Property* property = findProperty(drawing, key)) {
        auto it = drawing.values.find(key);
        const Variant& v = it != drawing.values.end() ? it->second : property->initial;
        if (const std::string* s = std::get_if<std::string>(&v))
            pushString(L, *s);
        else
            dt::push(L, v);
    } else {
        lua_pushnil(L);
    }
}

constexpr size_t kEachValue = sizeof(std::pair<const std::string, Variant>) + 48;

void keep(lua_State* L, Drawing& drawing, std::map<std::string, Variant, std::less<>>& in, const std::string& key, Variant value) {
    Env& env = envOf(L);
    const auto before = in.find(key);
    const size_t had = before == in.end() ? 0 : kEachValue + variantBytes(before->second), now = kEachValue + variantBytes(value);
    if (variantBytes(value) > kMaxData || (now > had && !fitsMemory(L, env, now - had)))
        fail(L, "data is too large");
    if (before == in.end())
        in.emplace(key, std::move(value));
    else
        before->second = std::move(value);
    env.engineBytes += now;
    env.engineBytes -= std::min(env.engineBytes, had);
    drawing.held += now - had;
}

void letGo(lua_State* L, Drawing& drawing) {
    Env& env = envOf(L);
    env.engineBytes -= std::min(env.engineBytes, std::exchange(drawing.held, 0));
}

// LeakD Env Logger
void assign(lua_State* L, Drawing& drawing, const std::string& key, int idx) {
    const Property* property = findProperty(drawing, key);
    if (!property) {
        if (key == "TextBounds" && std::strcmp(drawing.type->name, "Text") == 0)
            fail(L, "TextBounds is a read only property for text");
        return;
    }
    auto wrong = [&](const char* expected) { luaL_typeerrorL(L, idx, expected); };
    auto keepText = [&](size_t length, const char* text) {
        if (length > kMaxData)
            fail(L, "data is too large");
        keep(L, drawing, drawing.values, key, std::string(text, length));
    };
    switch (property->kind) {
    case Kind::Bool:
        if (!lua_isboolean(L, idx))
            wrong("boolean");
        keep(L, drawing, drawing.values, key, lua_toboolean(L, idx) != 0);
        return;
    case Kind::Number:
        if (!lua_isnumber(L, idx))
            wrong("number");
        keep(L, drawing, drawing.values, key, static_cast<double>(static_cast<float>(lua_tonumber(L, idx))));
        return;
    case Kind::Font:
        if (lua_type(L, idx) != LUA_TNUMBER)
            wrong("DrawingFont");
        [[fallthrough]];
    case Kind::Int: {
        if (!lua_isnumber(L, idx))
            wrong("number");
        const double value = lua_tonumber(L, idx);
        keep(L, drawing, drawing.values, key, value > -2147483648.0 && value < 2147483648.0 ? std::trunc(value) : -2147483648.0);
        return;
    }
    case Kind::Text:
        if (lua_isstring(L, idx)) {
            size_t length = 0;
            const char* text = luaL_tolstring(L, idx, &length);
            keepText(std::min(length, std::strlen(text)), text);
            lua_pop(L, 1);
        }
        return;
    case Kind::String:
    case Kind::Data: {
        if (lua_type(L, idx) != LUA_TSTRING) {
            if (property->kind == Kind::Data)
                return;
            wrong("string");
        }
        size_t length = 0;
        const char* text = lua_tolstring(L, idx, &length);
        keepText(length, text);
        return;
    }
    case Kind::Vector2:
    case Kind::Color3: {
        std::optional<Variant> v = dt::toVariant(L, idx);
        bool vector = property->kind == Kind::Vector2;
        if (!v || !(vector ? std::holds_alternative<Vector2>(*v) : std::holds_alternative<Color3>(*v)))
            wrong(vector ? "Vector2" : "Color3");
        keep(L, drawing, drawing.values, key, std::move(*v));
        return;
    }
    }
}

// by LeakD
std::string keyAt(lua_State* L, int idx) {
    std::string key = checkString(L, idx);
    key.resize(std::min<size_t>(key.size(), 128));
    return key;
}

void logMethod(lua_State* L, const Drawing& drawing, const char* method, int argc, int results) {
    suppressCallLog(L);
    Env& env = envOf(L);
    if (!env.log.enabled || threadInfo(L).internal || (env.observer && env.observer->brief()))
        return;
    log::Event e;
    e.kind = log::Kind::Call;
    e.seq = env.nextSeq++;
    e.receiver = log::capture(L, 1);
    e.receiver.text = drawing.name;
    e.member = method;
    e.target = drawing.name + ":" + method;
    for (int i = 2; i <= argc; ++i)
        e.args.push_back(log::capture(L, i));
    for (int i = lua_gettop(L) - results + 1; i <= lua_gettop(L); ++i)
        e.results.push_back(log::capture(L, i));
    logEvent(L, std::move(e));
}

int destroyAs(lua_State* L, const char* method) {
    Drawing& drawing = methodSelf(L);
    logMethod(L, drawing, method, 1, 0);
    if (drawing.destroyed)
        return 0;
    drawing.destroyed = true;
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLiveKey);
    lua_pushvalue(L, 1);
    lua_pushnil(L);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    return 0;
}

int destroy(lua_State* L) {
    return destroyAs(L, "Destroy");
}

int removeObject(lua_State* L) {
    return destroyAs(L, "Remove");
}

// Discord: prostone_hel - leakd.fr
int shaderCreate(lua_State* L) {
    logMethod(L, methodSelf(L), "Create", 1, 0);
    return 0;
}

int shaderSet(lua_State* L) {
    Drawing& drawing = methodSelf(L);
    std::string name = checkMethodString(L, 2);
    std::optional<Variant> value = dt::toVariant(L, 3);
    if (!value)
        luaL_error(L, "invalid argument #3 (number expected, got %s)", luaL_typename(L, 3));
    if (name.size() > kMaxData || !fitsMemory(L, envOf(L), name.size()))
        fail(L, "data is too large");
    keep(L, drawing, drawing.uniforms, name, std::move(*value));
    logMethod(L, drawing, "Set", 3, 0);
    return 0;
}

int shaderGet(lua_State* L) {
    Drawing& drawing = methodSelf(L);
    auto it = drawing.uniforms.find(checkMethodString(L, 2));
    if (it == drawing.uniforms.end())
        lua_pushnil(L);
    else
        dt::push(L, it->second);
    logMethod(L, drawing, "Get", 2, 1);
    return 1;
}

bool pushObjectMethod(lua_State* L, const Drawing& drawing, std::string_view key) {
    static constexpr struct {
        const char *logName, *name;
        lua_CFunction body;
        bool shader;
    } methods[] = {{"Drawing:Destroy", "Destroy", destroy, false}, {"Drawing:Remove", "Remove", removeObject, false},
        {"Shader:Create", "Create", shaderCreate, true}, {"Shader:Set", "Set", shaderSet, true}, {"Shader:Get", "Get", shaderGet, true}};
    for (const auto& method : methods) {
        if (key != method.name || (method.shader && std::strcmp(drawing.type->name, "Shader") != 0))
            continue;
        pushMethod(L, method.logName, method.name, method.body);
        return true;
    }
    return false;
}

// by LeakD - leakd.fr
int drawingIndex(lua_State* L) {
    Drawing& drawing = checkDrawing(L, 1);
    std::string key = keyAt(L, 2);
    if (pushObjectMethod(L, drawing, key))
        return 1;
    pushProperty(L, drawing, key);
    logAccess(L, log::Kind::Get, drawing, key, -1);
    return 1;
}

int drawingNewIndex(lua_State* L) {
    Drawing& drawing = checkDrawing(L, 1);
    std::string key = keyAt(L, 2);
    std::optional<log::Event> e = accessEvent(L, log::Kind::Set, drawing, key, 3);
    try {
        assign(L, drawing, key, 3);
    } catch (...) {
        if (e) {
            e->failed = true;
            e->message = errorText(L);
            logEvent(L, std::move(*e));
        }
        throw;
    }
    if (e)
        logEvent(L, std::move(*e));
    return 0;
}

int create(lua_State* L) {
    if (lua_type(L, 1) != LUA_TSTRING)
        luaL_typeerrorL(L, 1, "string");
    std::string name = checkString(L, 1);
    name.resize(std::min(name.size(), name.find('\0')));
    const std::vector<Type>& list = types();
    auto type = std::find_if(list.begin(), list.end(), [&](const Type& t) { return name == t.name; });
    if (type == list.end()) {
        lua_pushnil(L);
        return 1;
    }
    State& state = stateOf(L);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLiveKey);
    void* memory = lua_newuserdatatagged(L, sizeof(Drawing), kTagDrawing);
    Drawing* drawing = new (memory) Drawing();
    lua_rawgetfield(L, LUA_REGISTRYINDEX, metatableName(*type).c_str());
    lua_setmetatable(L, -2);
    drawing->type = &*type;
    if (name == "Shader") {
        InstanceRef workspace = services::getService(envOf(L), "Workspace");
        if (InstanceRef camera = workspace ? workspace->findFirstChildOfClass("Camera") : nullptr)
            keep(L, *drawing, drawing->values, "Size", getProperty(*camera, "ViewportSize"));
    }
    drawing->name = "Drawing_" + name + std::to_string(++state.drawings);
    lua_pushvalue(L, -1);
    lua_pushboolean(L, true);
    lua_rawset(L, -4);
    lua_remove(L, -2);
    return 1;
}

// leakd.fr
void listDrawn(lua_State* L, std::vector<Drawn>& out) {
    lua_rawcheckstack(L, 4);
    {
        lua_rawgetp(L, LUA_REGISTRYINDEX, &kLiveKey);
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            lua_pop(L, 1);
            const Drawing* drawing = drawingAt(L, -1);
            if (!drawing || drawing->destroyed || (std::strcmp(drawing->type->name, "Text") != 0 && std::strcmp(drawing->type->name, "Square") != 0))
                continue;
            const auto value = [&](const char* name) {
                const auto it = drawing->values.find(name);
                return it != drawing->values.end() ? it->second : findProperty(*drawing, name)->initial;
            };
            const auto number = [&](const char* name) {
                const Variant v = value(name);
                const double* n = std::get_if<double>(&v);
                return n ? *n : 0.0;
            };
            const Variant visible = value("Visible"), at = value("Position"), colour = value("Color");
            const bool* shown = std::get_if<bool>(&visible);
            const Vector2* place = std::get_if<Vector2>(&at);
            const Color3* c = std::get_if<Color3>(&colour);
            if (!shown || !*shown || !place || !c || number("Transparency") <= 0.02)
                continue;
            Drawn one;
            one.kind = drawing->type->name;
            one.number = std::strtoull(drawing->name.c_str() + drawing->name.find_first_of("0123456789"), nullptr, 10);
            one.x = place->x;
            one.y = place->y;
            if (one.kind == "Text") {
                const Variant text = value("Text"), centre = value("Center");
                if (const std::string* s = std::get_if<std::string>(&text))
                    one.text = s->substr(0, 400);
                const Vector2 size = textBounds(one.text, number("Size"), int(number("Font")));
                one.width = size.x;
                one.height = size.y;
                if (const bool* middle = std::get_if<bool>(&centre); middle && *middle)
                    one.x -= size.x / 2;
            } else {
                const Variant size = value("Size");
                if (const Vector2* s = std::get_if<Vector2>(&size)) {
                    one.width = s->x;
                    one.height = s->y;
                }
            }
            char hex[8];
            const auto byte = [](float v) { return unsigned(std::min(std::max(v, 0.0f), 1.0f) * 255 + 0.5f); };
            std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", byte(c->r), byte(c->g), byte(c->b));
            one.colour = hex;
            out.push_back(std::move(one));
        }
        lua_pop(L, 1);
    }
    std::sort(out.begin(), out.end(), [](const Drawn& a, const Drawn& b) { return a.number < b.number; });
}

// by Prostone
int isrenderobj(lua_State* L) {
    lua_pushboolean(L, drawingAt(L, 1) != nullptr);
    return 1;
}

void needUserdata(lua_State* L) {
    if (!drawingAt(L, 1))
        luaL_typeerrorL(L, 1, "userdata");
}

int getrenderproperty(lua_State* L) {
    needUserdata(L);
    Drawing& drawing = checkDrawing(L, 1);
    std::string key = checkString(L, 2);
    if (!pushObjectMethod(L, drawing, key))
        pushProperty(L, drawing, key);
    return 1;
}

int setrenderproperty(lua_State* L) {
    needUserdata(L);
    Drawing& drawing = checkDrawing(L, 1);
    std::string key = checkString(L, 2);
    luaL_checkany(L, 3);
    assign(L, drawing, key, 3);
    return 0;
}

int cleardrawcache(lua_State* L) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLiveKey);
    for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; lua_pop(L, 2))
        if (Drawing* drawing = drawingAt(L, -2))
            drawing->destroyed = true;
    lua_cleartable(L, -1);
    lua_pop(L, 1);
    return 0;
}

bool listened(const State& state) {
    return std::any_of(state.paint.begin(), state.paint.end(), [](const auto& entry) { return entry.second.signal->hasListeners(); });
}

constexpr const char* kAlreadyWaiting = "Cannot call task.wait on a thread that is already 'waiting' in the task library";

void refuseWait(Env& env, lua_State* L, lua_State* co) {
    lua_Debug ar;
    auto waits = [&] {
        return lua_costatus(L, co) == LUA_COSUS && lua_getinfo(co, 0, "sn", &ar) && ar.name && std::strcmp(ar.name, "wait") == 0 &&
               std::strcmp(ar.what, "C") == 0;
    };
    for (int i = 0; i < 1000 && waits() && !env.expired(); ++i) {
        env.scheduler->cancel(co);
        if (!threadInfo(co).yields.empty()) {
            YieldFrame wait = std::move(threadInfo(co).yields.back());
            threadInfo(co).yields.pop_back();
            if (wait.logged) {
                wait.event.kind = log::Kind::Return;
                wait.event.args.clear();
                wait.event.failed = true;
                wait.event.message = kAlreadyWaiting;
                logEvent(co, std::move(wait.event));
            }
        }
        lua_settop(co, 0);
        lua_pushstring(co, kAlreadyWaiting);
        const int status = lua_resumeerror(co, L);
        if (status == LUA_OK || status == LUA_YIELD || status == LUA_BREAK)
            continue;
        reportUncaughtError(env, co);
        lua_pushliteral(co, "cannot resume non-suspended coroutine");
        reportUncaughtError(env, co);
    }
}

// made by Prostone - leakd.fr
void firePaint(Env& env, lua_State* L, const SignalRef& signal) {
    std::vector<ConnectionRef> snapshot = signal->connections;
    struct Painting {
        State& state;
        explicit Painting(State& s) : state(s) { state.inPaint = true; }
        ~Painting() { state.inPaint = false; }
    } inPaint(stateOf(L));
    for (const ConnectionRef& c : snapshot) {
        if (env.expired())
            break;
        if (!c->connected || !c->enabled || !c->threadRef)
            continue;
        RunningHandler running(c);
        lua_rawcheckstack(L, 3);
        lua_getref(L, c->threadRef);
        lua_State* parent = lua_tothread(L, -1);
        if (c->once)
            disconnect(L, c);
        if (!c->funcRef) {
            if (parent && lua_costatus(L, parent) == LUA_COSUS) {
                env.scheduler->resume(parent, L, 0);
                refuseWait(env, L, parent);
            }
            lua_pop(L, 1);
            continue;
        }
        lua_State* co = lua_newthread(L);
        if (parent) {
            threadInfo(co).identity = threadInfo(parent).identity;
            threadInfo(co).script = threadInfo(parent).script;
        }
        threadInfo(co).scope = c->id;
        lua_getref(co, c->funcRef);
        log::Event enter;
        enter.kind = log::Kind::Enter;
        enter.callbackId = c->id;
        enter.target = "DrawingImmediate.GetPaint";
        logEvent(co, std::move(enter));
        c->ran = true;
        env.scheduler->resume(co, L, 0);
        log::Event leave;
        leave.kind = log::Kind::Leave;
        leave.callbackId = c->id;
        logEvent(co, std::move(leave));
        lua_pop(L, 2);
    }
}

// LeakD Env Logger
char kPsmNewKey;

void keepPsmNew(Env& env) {
    lua_State* L = env.L;
    lua_rawcheckstack(L, 3);
    pushGenv(env);
    lua_rawgetfield(L, -1, "PsmSignal");
    if (lua_istable(L, -1)) {
        lua_rawgetfield(L, -1, "new");
        lua_rawsetp(L, LUA_REGISTRYINDEX, &kPsmNewKey);
    }
    lua_pop(L, 2);
}

SignalRef newPsmSignal(lua_State* L) {
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kPsmNewKey);
    if (!lua_isfunction(L, -1))
        fail(L, "PsmSignal is not available");
    {
        Quietly quietly(L);
        lua_call(L, 0, 1);
    }
    auto* handle = static_cast<SignalRef*>(lua_touserdatatagged(L, -1, instances::kTagPsmSignal));
    if (!handle)
        fail(L, "PsmSignal is not available");
    return *handle;
}

double numberOrText(lua_State* L, int idx) {
    if (!lua_isnumber(L, idx))
        luaL_typeerrorL(L, idx, "number");
    return lua_tonumber(L, idx);
}

int getPaint(lua_State* L) {
    double z = lua_isnone(L, 1) ? 0 : numberOrText(L, 1);
    if (!(z >= -1e9 && z <= 1e9))
        fail(L, "invalid zIndex");
    State& state = stateOf(L);
    State::PaintEvent& event = state.paint[static_cast<int>(z)];
    if (event.signal) {
        lua_getref(L, event.ref);
    } else {
        event.signal = newPsmSignal(L);
        event.ref = lua_ref(L, -1);
    }
    Env& env = envOf(L);
    if (!state.painting) {
        state.painting = true;
        state.paintIdle = 0;
        env.scheduler->addFrameHook([&env](lua_State* main) {
            State& s = stateOf(main);
            for (const auto& [_, paint] : s.paint)
                firePaint(env, main, paint.signal);
            s.paintIdle = listened(s) ? 0 : s.paintIdle + 1;
            s.painting = s.paintIdle < 600 && !env.expired();
            return s.painting;
        });
    }
    return 1;
}

// by LeakD
int drawImmediate(lua_State* L) {
    const char* signature = static_cast<const char*>(lua_tolightuserdata(L, apiUpvalue(1)));
    for (int i = 1; signature[i - 1]; ++i) {
        switch (signature[i - 1]) {
        case 'N':
            numberOrText(L, i);
            break;
        case 'S':
            if (!lua_isstring(L, i))
                luaL_typeerrorL(L, i, "string");
            break;
        case 'B':
            luaL_checktype(L, i, LUA_TBOOLEAN);
            break;
        default: {
            bool vector = signature[i - 1] == 'V';
            std::optional<Variant> v = dt::toVariant(L, i);
            if (!v || !(vector ? std::holds_alternative<Vector2>(*v) : std::holds_alternative<Color3>(*v)))
                luaL_typeerrorL(L, i, vector ? "Vector2" : "Color3");
        }
        }
    }
    if (!stateOf(L).inPaint)
        fail(L, "DrawingImmediate functions can only be called from a GetPaint event");
    return 0;
}

void makeMetatable(lua_State* L, const Type& type) {
    lua_newtable(L);
    lua_pushcfunction(L, drawingIndex, "__index");
    lua_rawsetfield(L, -2, "__index");
    lua_pushcfunction(L, drawingNewIndex, "__newindex");
    lua_rawsetfield(L, -2, "__newindex");
    lua_pushliteral(L, "DrawingObject");
    lua_rawsetfield(L, -2, "__type");
    lua_rawsetfield(L, LUA_REGISTRYINDEX, metatableName(type).c_str());
}

void openDrawing(Env& env) {
    lua_State* L = env.L;
    gDrawn = listDrawn;
    lua_setmemcat(L, kInternalMemcat);
    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "k");
    lua_rawsetfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kLiveKey);
    lua_setmemcat(L, 0);

// Discord: prostone_hel - leakd.fr
    for (const Type& type : types())
        makeMetatable(L, type);
    lua_setuserdatadtor(L, kTagDrawing, [](lua_State* from, void* memory) {
        letGo(from, *static_cast<Drawing*>(memory));
        static_cast<Drawing*>(memory)->~Drawing();
    });

    defineInLibrary(env, "Drawing", "new", create);
    defineInLibrary(env, "Drawing", "clear", cleardrawcache);
    pushGenv(env);
    lua_rawgetfield(L, -1, "Drawing");
    lua_createtable(L, 0, 4);
    static constexpr const char* fonts[] = {"UI", "System", "Plex", "Monospace"};
    for (int i = 0; i < 4; ++i) {
        lua_pushinteger(L, i);
        lua_rawsetfield(L, -2, fonts[i]);
    }
    lua_rawsetfield(L, -2, "Fonts");
    lua_pop(L, 2);

    global(env, "createrenderobj", create);
    global(env, "createrenderobject", create);
    global(env, "isrenderobj", isrenderobj);
    global(env, "getrenderproperty", getrenderproperty);
    global(env, "setrenderproperty", setrenderproperty);
    global(env, "cleardrawcache", cleardrawcache);

    static constexpr std::pair<const char*, const char*> immediate[] = {{"DrawingImmediate.Line", "VVCNN"},
        {"DrawingImmediate.Circle", "VNCNNN"}, {"DrawingImmediate.FilledCircle", "VNCNN"},
        {"DrawingImmediate.Triangle", "VVVCNN"}, {"DrawingImmediate.FilledTriangle", "VVVCN"},
        {"DrawingImmediate.Rectangle", "VVCNNN"}, {"DrawingImmediate.FilledRectangle", "VVCNN"},
        {"DrawingImmediate.Quad", "VVVVCNN"}, {"DrawingImmediate.FilledQuad", "VVVVCN"},
        {"DrawingImmediate.Text", "VNNCNSB"}, {"DrawingImmediate.OutlinedText", "VNNCNCNSB"}};
    pushOpenLibrary(env, "DrawingImmediate");
    setApiFunction(L, -1, "DrawingImmediate.GetPaint", "GetPaint", getPaint);
    for (const auto& [logName, signature] : immediate) {
        const char* name = std::strchr(logName, '.') + 1;
        lua_pushlightuserdata(L, const_cast<char*>(signature));
        pushApiClosure(L, logName, name, drawImmediate, 1);
        lua_rawsetfield(L, -2, name);
    }
    lua_pop(L, 1);
}

const Module kModule{openDrawing};
const Module kKeepPsm{keepPsmNew, 1000};

// by LeakD - leakd.fr
}
}
