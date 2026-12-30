// LeakD Env Logger - by Prostone - leakd.fr
#include "core/keywords.h"
#include "core/outcome.h"
#include "datatypes/datatypes.h"
#include "datatypes/internal.h"
#include "engine/engine.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/person.h"
#include "engine/scheduler.h"
#include "engine/suppose.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"
#include "engine/services/services.h"
#include "api/api_db.h"

#include "lua.h"
#include "lualib.h"
#include "lapi.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <functional>
#include <list>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace rbx {

namespace services {
void touchListeners(lua_State* L, const Signal& signal, bool added);
}

namespace dt {
extern void (*enumItemRead)(lua_State* L, const api::Enum* type, const api::EnumItem* item, bool byName);
}

void (*exploredInput)(lua_State* L, const InstanceRef& input, bool down) = nullptr;

// Discord: prostone_hel - leakd.fr
namespace {

constexpr size_t kMaxHandlers = 500;
constexpr double kPatience = 20.0;
constexpr double kAnswer = 5.0;
constexpr double kBusyFor = 2.5;

InstanceRef localPlayer(Env& env) {
    InstanceRef players = services::getService(env, "Players");
    return players ? players->findFirstChildOfClass("Player") : nullptr;
}

InstanceRef makeInstance(Env& env, const char* cls, const char* name) {
    InstanceRef inst = createInstance(env, cls);
    if (inst)
        inst->name = name;
    return inst;
}

Variant enumItem(const char* enumName, const char* item) {
    const api::Enum* e = api::findEnum(enumName);
    const api::EnumItem* i = e ? e->byName(item) : nullptr;
    return i ? Variant(EnumValue{e, i}) : Variant{};
}

class Stage {
public:
    Stage() = default;
    ~Stage() {
        for (auto it = undo_.rbegin(); it != undo_.rend(); ++it)
            (*it)();
    }
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    InstanceRef put(const InstanceRef& made, const InstanceRef& parent) {
        if (made && parent) {
            setParent(nullptr, made, parent);
            undo_.push_back([made, parent] {
                if (made->parent.lock() == parent)
                    setParent(nullptr, made, nullptr);
            });
        }
        return made;
    }

// by LeakD - leakd.fr
    void number(const InstanceRef& instance, const char* property, double value) {
        Variant before = getProperty(*instance, property);
        instance->properties[property] = value;
        undo_.push_back([instance, property, value, before = std::move(before)] {
            Variant now = getProperty(*instance, property);
            if (const double* held = std::get_if<double>(&now); held && *held == value)
                instance->properties[property] = before;
        });
    }

    std::string attribute(const InstanceRef& instance) {
        if (instance->attributes.empty()) {
            instance->attributes["Enabled"] = true;
            undo_.push_back([instance] { instance->attributes.erase("Enabled"); });
        }
        return instance->attributes.begin()->first;
    }

private:
    std::vector<std::function<void()>> undo_;
};

InstanceRef makePlayer(Env& env, Stage& stage) {
    InstanceRef player = makeInstance(env, "Player", "MistyHarbor27");
    player->properties["DisplayName"] = std::string("Misty");
    player->properties["UserId"] = 2963184075.0;
    player->properties["AccountAge"] = 1312.0;
    return stage.put(player, services::getService(env, "Players"));
}

InstanceRef otherPart(const InstanceRef& workspace, const InstanceRef& character) {
    std::vector<InstanceRef> all;
    if (workspace)
        workspace->collectDescendants(all);
    for (const InstanceRef& part : all)
        if (part->isA("BasePart") && !part->isA("Terrain") && !(character && part->isDescendantOf(character.get())))
            return part;
    return nullptr;
}

std::vector<Variant> sampleArguments(Env& env, const Signal& signal, Stage& stage, InstanceRef& key, const char* code = "E") {
    InstanceRef owner = signal.owner.lock();
    const std::string& name = signal.name;
    InstanceRef player = localPlayer(env);
    Variant character = player ? getProperty(*player, "Character") : Variant{};
    InstanceRef model = std::holds_alternative<InstanceRef>(character) ? std::get<InstanceRef>(character) : nullptr;
    if (owner)
        if (auto used = services::guiEventArguments(env, owner, name))
            return *used;

// leakd.fr
    if (name == "PlayerAdded" || name == "PlayerRemoving") {
        InstanceRef players = services::getService(env, "Players");
        for (auto it = players->children.rbegin(); it != players->children.rend(); ++it)
            if ((*it)->isA("Player") && *it != player)
                return {*it};
        return {makePlayer(env, stage)};
    }
    if (name == "CharacterAdded" || name == "CharacterAppearanceLoaded" || name == "CharacterRemoving") {
        if (owner && owner->isA("Player")) {
            Variant own = getProperty(*owner, "Character");
            if (const InstanceRef* held = std::get_if<InstanceRef>(&own); held && *held)
                return {*held};
        }
        return {model ? model : makeInstance(env, "Model", "Character")};
    }
    if (name == "Chatted" && !(owner && owner->isA("Chat")))
        return {std::string("hello")};
    if (name == "InputBegan" || name == "InputEnded") {
        if (!key) {
            key = makeInstance(env, "InputObject", "InputObject");
            key->properties["UserInputType"] = enumItem("UserInputType", "Keyboard");
        }
        key->properties["KeyCode"] = enumItem("KeyCode", code);
        key->properties["UserInputState"] = enumItem("UserInputState", name == "InputEnded" ? "End" : "Begin");
        if (exploredInput)
            exploredInput(env.L, key, name == "InputBegan");
        return {key, false};
    }
    if (name == "InputChanged") {
        InstanceRef input = makeInstance(env, "InputObject", "InputObject");
        input->properties["UserInputType"] = enumItem("UserInputType", "MouseMovement");
        input->properties["UserInputState"] = enumItem("UserInputState", "Change");
        input->properties["Position"] = Vector3{960, 540, 0};
        input->properties["Delta"] = Vector3{3, 1, 0};
        return {input, false};
    }
    if (name == "Touched" || name == "TouchEnded") {
        InstanceRef part = model ? model->findFirstChild("HumanoidRootPart") : nullptr;
        InstanceRef workspace = services::getService(env, "Workspace");
        if (part && owner && (part == owner || owner->isDescendantOf(model.get())))
            part = otherPart(workspace, model);
        return {part ? part : stage.put(makeInstance(env, "Part", "Part"), workspace)};
    }
    if (name == "ChildAdded" || name == "DescendantAdded" || name == "DescendantRemoving")
        return {stage.put(makeInstance(env, "Folder", "Folder"), owner)};
    if (name == "ChildRemoved")
        return {makeInstance(env, "Folder", "Folder")};
    if (name == "AttributeChanged" && owner)
        return {stage.attribute(owner)};
    if (name == "Heartbeat" || name == "RenderStepped" || name == "PreRender" || name == "PreSimulation" ||
        name == "PostSimulation" || name == "PreAnimation")
        return {1.0 / 60.0};
    if (name.starts_with("BoundSimulation") || name.starts_with("BoundAnimation"))
        return {double(1.0f / 60.0f)};
    if (name.starts_with("CollectionHandle.On"))
        return {makeInstance(env, "Part", "Part")};
    if (name == "Stepped")
        return {env.scheduler->time(), 1.0 / 60.0};
    if (name == "Died" && owner && owner->isA("Humanoid"))
        stage.number(owner, "Health", 0.0);
    if (name == "Died" || name == "Activated" || name == "MouseButton1Click" || name == "MouseButton1Down")
        return {};
    if (player && owner && (owner->isA("ProximityPrompt") || owner->isA("ClickDetector")))
        for (const char* told : {"Triggered", "TriggerEnded", "PromptButtonHoldBegan", "PromptButtonHoldEnded", "MouseClick", "RightMouseClick",
                 "MouseHoverEnter", "MouseHoverLeave"})
            if (name == told)
                return {player};
    if (name == "HealthChanged") {
        if (owner && owner->isA("Humanoid"))
            stage.number(owner, "Health", 50.0);
        return {50.0};
    }
    if (owner && owner->cls->name == std::string_view("InputObject") && (name == "Changed" || name == "Changed:UserInputState")) {
        const bool ends = dt::repr(getProperty(*owner, "UserInputState")).ends_with(".Begin");
        if (ends)
            owner->properties["UserInputState"] = enumItem("UserInputState", "End");
        return name == "Changed" ? std::vector<Variant>{std::string("UserInputState")} : std::vector<Variant>{};
    }
    if (name == "Changed") {
        if (owner && owner->isA("ValueBase"))
            return {getProperty(*owner, "Value")};
        return {std::string("Name")};
    }
    return {};
}

// by Prostone
int apiArguments(lua_State* co, const Signal& signal, Stage& stage) {
    return services::pushEventSample(co, signal, [&](const InstanceRef& object, const InstanceRef& parent) { stage.put(object, parent); });
}

class Typist {
public:
    explicit Typist(Env& env)
        : env_(env), next_(env.firstScriptInstance),
          live_(!env.config.httpAllow.empty() || !env.config.httpPublic.empty() || env.config.httpAnyPublic || env.config.internet) {}

    bool type() {
        look();
        const bool asked = std::any_of(boxes_.begin(), boxes_.end(), [](const Box& b) { return b.asks && !b.object.expired(); });
        bool changed = false;
        for (Box& b : boxes_) {
            InstanceRef box = b.object.lock();
            if (!box || !services::flag(*box, "TextEditable") || !box->isDescendantOf(env_.game.get()))
                continue;
            const std::string* given = textFor(b, *box, asked);
            const bool none = !given && b.asks && env_.config.typed.empty();
            asked_ = asked_ || b.asks;
            given_ = given_ || (b.asks && given);
            if (none && !std::exchange(b.told, true))
                tell(box, live_ ? log::kLeftEmpty : log::kTypedPlaceholder, live_ ? std::string() : kNoKey);
            if (none && !live_)
                given = &kNoKey;
            if (!given || services::text(*box, "Text") == *given)
                continue;
            if (!std::exchange(b.told, true))
                tell(box, b.asks ? log::kTypedByUser : "", *given);
            setProperty(env_.L, box, "Text", *given);
            changed = true;
        }
        return changed;
    }

    std::optional<std::string> toType(const InstanceRef& box, bool now) {
        look();
        const auto known = std::find_if(boxes_.begin(), boxes_.end(), [&](const Box& b) { return b.object.lock() == box; });
        if (known == boxes_.end() || !services::flag(*box, "TextEditable"))
            return std::nullopt;
        Box& b = *known;
        const bool asked = std::any_of(boxes_.begin(), boxes_.end(), [](const Box& o) { return o.asks && !o.object.expired(); });
        const std::string* given = textFor(b, *box, asked);
        const bool none = !given && b.asks && env_.config.typed.empty();
        if (!given && !none)
            return std::nullopt;
        if (now) {
            asked_ = asked_ || b.asks;
            given_ = given_ || (b.asks && given);
            if (!std::exchange(b.told, true))
                tell(box, none ? live_ ? log::kLeftEmpty : log::kTypedPlaceholder : b.asks ? log::kTypedByUser : "",
                    none ? live_ ? std::string() : kNoKey : *given);
        }
        return given ? *given : live_ ? std::string() : kNoKey;
    }

// made by Prostone - leakd.fr
    bool asked() const { return asked_; }
    bool given() const { return given_; }

private:
    struct Box {
        std::weak_ptr<Instance> object;
        bool asks = false;
        bool told = false;
    };

    void look() {
        uint64_t next = next_;
        for (auto it = env_.instances.rbegin(); it != env_.instances.rend(); ++it) {
            InstanceRef made = it->lock();
            if (!made)
                continue;
            if (made->id < next_)
                break;
            next = std::max(next, made->id + 1);
            if (made->isA("TextBox") && boxes_.size() < kMaxBoxes)
                boxes_.push_back({made, asksForKey(made), false});
        }
        next_ = next;
    }

    static bool asksForKey(const InstanceRef& box) {
        if (keywords::aboutKey(box->name) || keywords::aboutKey(services::text(*box, "PlaceholderText")))
            return true;
        InstanceRef screen = box;
        while (screen && !screen->isA("LayerCollector"))
            screen = screen->parent.lock();
        if (!screen)
            return false;
        std::vector<InstanceRef> all;
        screen->collectDescendants(all);
        bool said = keywords::aboutKey(screen->name);
        for (const InstanceRef& other : all) {
            if (other->isA("TextBox") && other != box)
                return false;
            said = said || ((other->isA("TextLabel") || other->isA("TextButton")) && keywords::aboutKey(services::text(*other, "Text")));
        }
        return said;
    }

    const std::string* textFor(const Box& b, const Instance& box, bool asked) const {
        const std::string words = keywords::lowered(box.name) + "\n" + keywords::lowered(services::text(box, "PlaceholderText"));
        const std::string* rest = nullptr;
        for (const auto& [name, text] : env_.config.typed) {
            if (name.empty())
                rest = b.asks || !asked ? &text : nullptr;
            else if (words.find(name) != std::string::npos)
                return &text;
        }
        return rest;
    }

// LeakD Env Logger
    void tell(const InstanceRef& box, const char* how, const std::string& text) {
        lua_State* L = env_.L;
        log::Event e;
        e.kind = log::Kind::Hint;
        e.member = *how ? log::kTypedIn : "";
        e.target = how;
        pushInstance(L, box);
        e.receiver = log::capture(L, -1);
        lua_pop(L, 1);
        e.results.push_back(log::captureString(text.data(), text.size()));
        const std::string& where = e.receiver.text;
        if (how == log::kLeftEmpty)
            e.message = "no key was given: " + where + " is left empty, because a real host may be asked about it (--type KEY)";
        else if (how == log::kTypedPlaceholder)
            e.message = "no key was given: \"" + text + "\" is typed in " + where + " to see what the script answers (--type KEY)";
        else
            e.message = "the text you gave is typed in " + where;
        logEvent(L, std::move(e));
    }

    static constexpr size_t kMaxBoxes = 1000;
    static inline const std::string kNoKey = "no-key-given";
    Env& env_;
    uint64_t next_;
    bool live_, asked_ = false, given_ = false;
    std::vector<Box> boxes_;
};

struct Busy {
    int threadRef = 0;
    double since = 0;
    std::vector<std::pair<const UpVal*, bool>> flags;
};

struct Controls {
    std::string letter;
    std::vector<Busy> busy;
    double patience = kPatience;
    InstanceRef key;
    const char* code = "E";
    bool holds = false;
};

std::vector<std::pair<const UpVal*, bool>> flagsOf(lua_State* L, const ConnectionRef& c) {
    std::vector<std::pair<const UpVal*, bool>> out;
    lua_getref(L, c->funcRef);
    if (lua_isLfunction(L, -1)) {
        const Closure* f = clvalue(luaA_toobject(L, -1));
        for (int i = 0; i < f->nupvalues; ++i)
            if (const TValue* held = &f->l.uprefs[i]; ttisupval(held)) {
                const UpVal* variable = upvalue(held);
                if (ttisboolean(variable->v))
                    out.emplace_back(variable, bvalue(variable->v) != 0);
            }
    }
    lua_pop(L, 1);
    return out;
}

// by LeakD
bool waiting(lua_State* co) { return lua_status(co) == LUA_YIELD; }

bool suspended(lua_State* L, int threadRef) {
    lua_getref(L, threadRef);
    lua_State* co = lua_tothread(L, -1);
    bool yes = co && waiting(co);
    lua_pop(L, 1);
    return yes;
}

bool waits(Env& env, Controls& controls, const ConnectionRef& c) {
    if (controls.busy.empty())
        return false;
    lua_State* L = env.L;
    std::erase_if(controls.busy, [&](const Busy& b) {
        if (suspended(L, b.threadRef) && env.scheduler->time() - b.since < kBusyFor)
            return false;
        lua_unref(L, b.threadRef);
        return true;
    });
    std::vector<std::pair<const UpVal*, bool>> own = flagsOf(L, c);
    return std::any_of(controls.busy.begin(), controls.busy.end(), [&](const Busy& b) {
        return std::any_of(b.flags.begin(), b.flags.end(),
            [&](const auto& flag) { return std::find(own.begin(), own.end(), flag) != own.end(); });
    });
}

bool endsUse(const std::string& event) {
    static constexpr std::string_view kEnds[] = {"FocusLost", "InputEnded", "MouseLeave", "MouseButton1Up", "MouseButton2Up", "DragEnd"};
    return std::find(std::begin(kEnds), std::end(kEnds), event) != std::end(kEnds);
}

bool passFrame(Env& env, Controls& controls) {
    if (controls.patience <= 0 || env.expired())
        return false;
    const auto spent = [&] { return env.scheduler->time() - env.scheduler->waited(); };
    const double before = spent();
    env.scheduler->step(1.0 / 60.0);
    controls.patience -= spent() - before;
    return true;
}

void runSynthetic(Env& env, const ConnectionRef& c, const Signal& signal, Controls& controls) {
    lua_State* L = env.L;
    RunningHandler held(c);
    InstanceRef control = signal.owner.lock();
    if (control && !control->isA("GuiObject"))
        control = nullptr;
    const bool presses = control && (signal.name == "InputBegan" || signal.name == "MouseButton1Down");
    controls.holds = controls.holds || presses;
    std::vector<std::pair<const UpVal*, bool>> before;
    if (control) {
        services::guiHoldMouse(env, control, presses);
        before = flagsOf(L, c);
    }
    Stage stage;
    std::vector<Variant> args = sampleArguments(env, signal, stage, controls.key, controls.code);
    if (!controls.letter.empty())
        args = {controls.letter};
    const bool key = controls.key && args.size() == 2 && std::holds_alternative<InstanceRef>(args[0]) && std::get<InstanceRef>(args[0]) == controls.key;
    lua_getref(L, c->threadRef);
    lua_State* parent = lua_tothread(L, -1);
    lua_State* co = lua_newthread(L);
    if (parent) {
        threadInfo(co).identity = threadInfo(parent).identity;
        threadInfo(co).script = threadInfo(parent).script;
    }
    threadInfo(co).scope = c->id;
    lua_getref(co, c->funcRef);
    int made = args.empty() ? suppose::eventArguments(co, signal) : 0;
    if (args.empty() && !made)
        made = apiArguments(co, signal, stage);
    for (const Variant& v : args)
        dt::push(co, v);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = c->id;
    for (int i = 2; i <= lua_gettop(co); ++i)
        enter.args.push_back(log::capture(co, i));
    pushSignal(L, c->signal.lock());
    enter.target = log::capture(L, -1).text;
    lua_pop(L, 1);
    logEvent(co, std::move(enter));
    env.scheduler->resume(co, L, int(args.size()) + made);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = c->id;
    logEvent(co, std::move(leave));
    if (key && exploredInput && signal.name == "InputBegan") {
        for (int i = 0; i < 2 && waiting(co) && passFrame(env, controls); ++i) {
        }
        controls.key->properties["UserInputState"] = enumItem("UserInputState", "End");
        exploredInput(L, controls.key, false);
    }
    if (presses) {
        auto running = [&] { return waiting(co); };
        for (int i = 0; i < 2 && running() && passFrame(env, controls); ++i) {
        }
        services::guiHoldMouse(env, control, false);
        if (running())
            passFrame(env, controls);
        if (running()) {
            services::guiReleaseEvents(env, control);
            passFrame(env, controls);
        }
    }
    if (!key && signal.name == "InputBegan" && !args.empty())
        if (const InstanceRef* input = std::get_if<InstanceRef>(&args[0]); input && *input && (*input)->isA("InputObject"))
            (*input)->properties["UserInputState"] = enumItem("UserInputState", "End");
    if (control && waiting(co)) {
        Busy busy;
        busy.since = env.scheduler->time();
        std::vector<std::pair<const UpVal*, bool>> now = flagsOf(L, c);
        for (const auto& flag : now)
            if (std::find(before.begin(), before.end(), flag) == before.end())
                busy.flags.push_back(flag);
        if (!busy.flags.empty() && controls.busy.size() < 64) {
            lua_pushthread(co);
            lua_xmove(co, L, 1);
            busy.threadRef = lua_ref(L, -1);
            lua_pop(L, 1);
            controls.busy.push_back(std::move(busy));
        }
    }
    lua_pop(L, 2);
}

// Discord: prostone_hel - leakd.fr
bool disconnected(const Connection& c) {
    return !c.connected && !c.orphaned;
}

struct KeysRead {
    const api::Enum* type = nullptr;
    std::vector<const api::EnumItem*> before, now;
    const api::EnumItem* pressed = nullptr;
    int asked = 0;
    const api::Enum* devices = nullptr;
    std::vector<const api::EnumItem*> buttons;
    bool listens = false;
};
KeysRead gKeys;

void keyRead(lua_State* L, const api::Enum* type, const api::EnumItem* item, bool byName) {
    if (type == gKeys.devices && type) {
        const std::string_view name = item->name;
        const ThreadInfo& info = threadInfo(L);
        if (name.starts_with("MouseButton") && (gKeys.pressed || name != "MouseButton1") && !info.game && !info.internal &&
            std::find(gKeys.buttons.begin(), gKeys.buttons.end(), item) == gKeys.buttons.end())
            gKeys.buttons.push_back(item);
        return;
    }
    if (type != gKeys.type)
        return;
    const ThreadInfo& info = threadInfo(L);
    if (info.game || info.internal || (!gKeys.pressed && envOf(L).exploring))
        return;
    if (item == gKeys.pressed)
        gKeys.asked += byName ? -1 : 1;
    std::vector<const api::EnumItem*>& to = gKeys.pressed ? gKeys.now : gKeys.before;
    if (byName && to.size() < 64 && std::find(to.begin(), to.end(), item) == to.end())
        to.push_back(item);
}

std::vector<const api::EnumItem*> keysHeld(lua_State* L, const ConnectionRef& c) {
    std::vector<const api::EnumItem*> out;
    const int top = lua_gettop(L);
    int left = 400;
    const auto add = [&](const api::EnumItem* item) {
        if (item && item != gKeys.type->byValue(0) && std::find(out.begin(), out.end(), item) == out.end())
            out.push_back(item);
    };
    const std::function<void(int)> look = [&](int depth) {
        if (lua_type(L, -1) == LUA_TSTRING) {
            size_t size = 0;
            const char* text = lua_tolstring(L, -1, &size);
            if (size < 24)
                add(gKeys.type->byName(std::string_view(text, size)));
        } else if (lua_istable(L, -1)) {
            const int table = lua_gettop(L);
            if (depth < 3 && lua_checkstack(L, 4))
                for (lua_pushnil(L); left > 0 && lua_next(L, table); lua_settop(L, table + 1)) {
                    --left;
                    look(depth + 1);
                }
            lua_settop(L, table);
        } else if (const EnumValue* held = dt::testEnumItem(L, -1); held && held->type == gKeys.type) {
            add(held->item);
        }
    };
    lua_getref(L, c->funcRef);
    if (lua_isLfunction(L, -1) && lua_checkstack(L, 4)) {
        const int function = lua_gettop(L);
        const Closure* f = clvalue(luaA_toobject(L, function));
        for (int i = 1; i <= f->nupvalues && lua_getupvalue(L, function, i); ++i, lua_settop(L, function))
            look(0);
        const Proto* p = f->l.p;
        for (int i = 0; i < p->sizek; ++i)
            if (ttisstring(&p->k[i]) && tsvalue(&p->k[i])->len < 24)
                add(gKeys.type->byName(std::string_view(svalue(&p->k[i]), tsvalue(&p->k[i])->len)));
    }
    lua_settop(L, top);
    return out;
}

// by LeakD - leakd.fr
std::vector<std::string> lettersOf(lua_State* L, const Connection& c) {
    std::vector<std::string> out;
    lua_getref(L, c.funcRef);
    if (const TValue* f = luaA_toobject(L, -1); f && ttisfunction(f) && !clvalue(f)->isC) {
        const Proto* p = clvalue(f)->l.p;
        for (int i = 0; i < p->sizek && out.size() < 5; ++i)
            if (ttisstring(&p->k[i]) && tsvalue(&p->k[i])->len == 1)
                out.emplace_back(svalue(&p->k[i]), 1);
    }
    lua_pop(L, 1);
    if (out.empty())
        out.push_back("e");
    return out;
}

void tryHandler(Env& env, const ConnectionRef& c, const Signal& signal, Controls& controls) {
    const InstanceRef owner = signal.owner.lock();
    if (owner && owner->isA("Mouse") && (signal.name == "InputBegan" || signal.name == "InputEnded" || signal.name == "KeyDown" || signal.name == "KeyUp")) {
        for (const std::string& letter : lettersOf(env.L, *c)) {
            controls.letter = letter;
            const bool said = !env.observer;
            if (said)
                person::keyBegins(env, letter + (signal.name == "InputEnded" || signal.name == "KeyUp" ? " let go" : ""));
            runSynthetic(env, c, signal, controls);
            if (said)
                person::keyEnds(env);
            if (env.expired() || disconnected(*c))
                break;
        }
        controls.letter.clear();
        return;
    }
    if (!owner || !owner->isA("UserInputService") || (signal.name != "InputBegan" && signal.name != "InputEnded")) {
        runSynthetic(env, c, signal, controls);
        return;
    }
    gKeys.listens = true;
    constexpr size_t kMost = 4;
    const api::EnumItem *const first = gKeys.type->byName("E"), *const none = gKeys.type->byValue(0);
    std::vector<const api::EnumItem*> keys{first};
    size_t named = 0;
    const auto add = [&](const std::vector<const api::EnumItem*>& found) {
        for (const api::EnumItem* item : found)
            if (named < kMost && item != none && std::find(keys.begin(), keys.end(), item) == keys.end()) {
                keys.push_back(item);
                ++named;
            }
    };
    for (size_t i = 0; i < keys.size() && !env.expired() && (!i || !disconnected(*c)); ++i) {
        gKeys.now.clear();
        gKeys.asked = 0;
        gKeys.pressed = keys[i];
        controls.code = keys[i]->name;
        const bool said = !env.observer && keys[i] != none;
        if (said)
            person::keyBegins(env, signal.name == "InputEnded" ? controls.code + std::string(" let go") : controls.code);
        runSynthetic(env, c, signal, controls);
        if (said)
            person::keyEnds(env);
        gKeys.pressed = nullptr;
        if (gKeys.asked <= 0)
            continue;
        if (gKeys.now.empty() && !i) {
            const std::vector<const api::EnumItem*> held = keysHeld(env.L, c);
            add(held.empty() ? gKeys.before : held);
        } else {
            add(gKeys.now);
        }
        if (keys[i] != none && std::find(keys.begin(), keys.end(), none) == keys.end() &&
            std::find(gKeys.now.begin(), gKeys.now.end(), keys[i]) != gKeys.now.end())
            keys.insert(keys.begin() + ptrdiff_t(i) + 1, none);
    }
    controls.code = first->name;
}

// leakd.fr
void pressButtons(Env& env, Controls& controls, double& hands) {
    if (!gKeys.listens || !gHands.move || !gHands.button || env.observer)
        return;
    const InstanceRef workspace = services::getService(env, "Workspace");
    const Variant camera = workspace ? getProperty(*workspace, "CurrentCamera") : Variant{};
    const InstanceRef* seen = std::get_if<InstanceRef>(&camera);
    const Variant size = seen && *seen ? getProperty(**seen, "ViewportSize") : Variant{};
    const Vector2* view = std::get_if<Vector2>(&size);
    if (!view)
        return;
    for (size_t i = 0; i < gKeys.buttons.size() && i < 3; ++i) {
        const std::string_view name = gKeys.buttons[i]->name;
        const int button = name.back() - '0';
        if (button < 1 || button > 3 || env.expired())
            continue;
        const auto frames = [&](int n) {
            while (n-- > 0 && passFrame(env, controls)) {
            }
        };
        const Vector2 at = person::aside(env, *view, hands);
        if (std::exchange(controls.holds, false)) {
            gHands.move(env.L, at.x, at.y);
            gHands.button(env.L, 1, true);
            frames(2);
            gHands.button(env.L, 1, false);
            frames(2);
        }
        person::keyBegins(env, std::string(name));
        gHands.move(env.L, at.x, at.y);
        gHands.button(env.L, button, true);
        frames(20);
        gHands.button(env.L, button, false);
        frames(3);
        person::keyEnds(env);
    }
    gKeys.buttons.clear();
}

void runCallback(Env& env, const InstanceRef& owner, const std::string& name) {
    lua_State* L = env.L;
    lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
    uint32_t id = env.nextCallbackId++;
    threadInfo(co).scope = id;
    if (!pushCallback(co, *owner, name.c_str())) {
        lua_pop(L, 1);
        return;
    }
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = id;
    pushInstance(L, owner);
    enter.receiver = log::capture(L, -1);
    enter.target = enter.receiver.text + "." + name;
    lua_pop(L, 1);
    logEvent(co, std::move(enter));
    env.scheduler->resume(co, L, 0);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = id;
    logEvent(co, std::move(leave));
    lua_pop(L, 1);
}

// by Prostone
const lua_State* woken = nullptr;

struct Waits {
    std::set<std::tuple<const Signal*, const lua_State*, const Instruction*>> answered;
    double patience = kPatience;
};

const Instruction* waitsAt(const lua_State* co) {
    for (const CallInfo* ci = co->ci; ci > co->base_ci; --ci)
        if (isLua(ci))
            return ci->savedpc;
    return nullptr;
}

bool comesByItself(Env& env, const Instance& owner, const Signal& signal) {
    if (owner.isA("RunService"))
        return true;
    if (owner.isA("TweenBase")) {
        const std::string state = dt::repr(getProperty(owner, "PlaybackState"));
        return state.ends_with(".Playing") || state.ends_with(".Delayed");
    }
    if (owner.isA("AnimationTrack"))
        return (signal.name == "Ended" || signal.name == "Stopped") && services::flag(owner, "IsPlaying") && !services::flag(owner, "Looped");
    return owner.isA("BindableEvent") && env.scheduler->unfinished();
}

std::pair<SignalRef, ConnectionRef> nextWait(Env& env, Waits& waits) {
    lua_State* L = env.L;
    for (size_t i = 0; i < env.instances.size(); ++i) {
        const InstanceRef owner = env.instances[i].lock();
        if (!owner || owner->destroyed)
            continue;
        for (const auto& [name, signal] : owner->signals)
            for (const ConnectionRef& c : signal->connections) {
                if (c->funcRef || c->relay || c->foreign || c->ran || !c->connected || !c->threadRef || comesByItself(env, *owner, *signal))
                    continue;
                lua_getref(L, c->threadRef);
                const lua_State* co = lua_tothread(L, -1);
                lua_pop(L, 1);
                if (co && waiting(const_cast<lua_State*>(co)) && waits.answered.insert({signal.get(), co, waitsAt(co)}).second)
                    return {signal, c};
            }
    }
    return {};
}

// made by Prostone - leakd.fr
bool answerWait(Env& env, Controls& controls, Waits& waits) {
    const auto [signal, c] = nextWait(env, waits);
    if (!c)
        return false;
    lua_State* L = env.L;
    c->connected = false;
    std::erase(signal->connections, c);
    services::touchListeners(L, *signal, false);
    InstanceRef control = signal->owner.lock();
    if (control && !control->isA("GuiObject"))
        control = nullptr;
    if (control)
        services::guiHoldMouse(env, control, false);
    lua_getref(L, c->threadRef);
    lua_State* co = lua_tothread(L, -1);
    {
        Stage stage;
        const std::vector<Variant> args = sampleArguments(env, *signal, stage, controls.key);
        lua_rawcheckstack(co, int(args.size()) + 4);
        for (const Variant& v : args)
            dt::push(co, v);
        const int made = args.empty() ? apiArguments(co, *signal, stage) : 0;
        env.exploring = false;
        woken = co;
        env.scheduler->resume(co, L, int(args.size()) + made);
        woken = nullptr;
        if (controls.key && signal->name == "InputBegan" && exploredInput) {
            controls.key->properties["UserInputState"] = enumItem("UserInputState", "End");
            exploredInput(L, controls.key, false);
        }
    }
    lua_pop(L, 1);
    c->release();
    const double limit = env.config.simulatedSeconds, from = std::max(env.scheduler->time(), limit);
    if (env.scheduler->time() >= limit)
        env.config.simulatedSeconds = from + std::min(waits.patience, kAnswer);
    env.scheduler->run();
    const double over = std::max(env.scheduler->time() - from, 0.0);
    waits.patience -= over;
    env.config.simulatedSeconds = limit + over;
    env.exploring = true;
    return true;
}

}

// LeakD Env Logger
void watchKeys() {
    gKeys = {};
    gKeys.type = api::findEnum("KeyCode");
    gKeys.devices = api::findEnum("UserInputType");
    dt::enumItemRead = keyRead;
}

bool answeredByExplorer(const lua_State* co) { return co == woken && std::exchange(woken, nullptr); }

void exploreCallbacks(Env& env) {
    env.exploring = true;
    size_t handled = 0;
    Controls controls;
    Typist typist(env);
    auto readyFor = [&](const Signal& signal) {
        InstanceRef owner = signal.owner.lock();
        if (owner && owner->isA("GuiObject") && typist.type())
            passFrame(env, controls);
    };
    std::set<const Connection*> seen;
    std::vector<std::pair<SignalRef, ConnectionRef>> dismissals;
    std::list<RunningHandler> held;
    const double lifetime = env.scheduler->span();
    env.scheduler->setQuiet(kAnswer);
    const auto leftAlone = [&](const Connection& c) { return env.observer && !env.observer->explores(env.L, c.funcRef); };
    std::vector<std::pair<SignalRef, ConnectionRef>> met;
    const person::Typed typed = [&](const InstanceRef& box, bool now) { return typist.toType(box, now); };
    double hands = 0;
    const auto useWindows = [&] {
        if (env.observer)
            return;
        for (const auto& weak : env.connectedSignals)
            if (SignalRef signal = weak.lock())
                for (const ConnectionRef& c : signal->connections)
                    if (c->funcRef && c->connected && !c->ran && seen.insert(c.get()).second) {
                        met.emplace_back(signal, c);
                        held.emplace_back(c);
                    }
        hands += person::use(env, typed);
    };
    auto useAll = [&] {
        for (int round = 0; round < 4 && !env.expired(); ++round) {
            std::vector<std::pair<SignalRef, ConnectionRef>> pending = std::exchange(met, {});
            std::erase_if(pending, [](const auto& p) { return p.second->ran || disconnected(*p.second); });
            for (const auto& weak : env.connectedSignals) {
                SignalRef signal = weak.lock();
                if (!signal)
                    continue;
                for (const ConnectionRef& c : signal->connections)
                    if (c->funcRef && c->connected && !c->ran && seen.insert(c.get()).second) {
                        pending.emplace_back(signal, c);
                        held.emplace_back(c);
                    }
            }
            if (pending.empty())
                break;
            std::vector<std::pair<SignalRef, ConnectionRef>> later;
            for (auto& [signal, c] : pending) {
                if (env.expired() || handled >= kMaxHandlers)
                    break;
                if (leftAlone(*c))
                    continue;
                ++handled;
                readyFor(*signal);
                if (c->ran || disconnected(*c))
                    continue;
                InstanceRef owner = signal->owner.lock();
                if (owner && (services::guiDismisses(*owner) || (!env.observer && person::isLast(env, *owner)))) {
                    dismissals.emplace_back(signal, c);
                    continue;
                }
                if (!endsUse(signal->name) && waits(env, controls, c)) {
                    later.emplace_back(signal, c);
                    continue;
                }
                c->ran = true;
                tryHandler(env, c, *signal, controls);
            }
            for (auto& [signal, c] : later) {
                while (waits(env, controls, c) && passFrame(env, controls)) {
                }
                readyFor(*signal);
                if (env.expired())
                    break;
                if (c->ran || disconnected(*c) || leftAlone(*c))
                    continue;
                c->ran = true;
                tryHandler(env, c, *signal, controls);
            }
        }
    };
    useWindows();
    useAll();
    if (!typist.asked())
        pressButtons(env, controls, hands);
    if (typist.asked() && !env.expired()) {
        env.exploring = false;
        env.config.simulatedSeconds = env.scheduler->time() + (typist.given() ? lifetime : kAnswer);
        env.scheduler->run();
        env.config.simulatedSeconds = std::max(lifetime, env.scheduler->time());
        env.exploring = true;
        useWindows();
        useAll();
        pressButtons(env, controls, hands);
    }
    const auto mayAnswer = [&] { return !env.observer || env.observer->explores(env.L, 0); };
    for (Waits waiters; handled < kMaxHandlers && !env.expired() && mayAnswer() && answerWait(env, controls, waiters); ++handled)
        useAll();
    if (!env.observer)
        hands += person::close(env);
    for (auto& [signal, c] : dismissals) {
        if (env.expired() || disconnected(*c) || c->ran || leftAlone(*c))
            continue;
        c->ran = true;
        runSynthetic(env, c, *signal, controls);
    }
    for (const Busy& b : controls.busy)
        lua_unref(env.L, b.threadRef);
    env.config.simulatedSeconds += kPatience - controls.patience + hands;
    std::set<std::pair<const Instance*, std::string>> calledBack;
    for (size_t i = 0; i < env.callbackOwners.size() && i < kMaxHandlers && !env.expired() && mayAnswer(); ++i) {
        InstanceRef owner = env.callbackOwners[i].lock();
        if (!owner)
            continue;
        std::vector<std::string> names;
        for (const auto& [name, _] : owner->callbacks)
            names.push_back(name);
        for (const std::string& name : names)
            if (calledBack.insert({owner.get(), name}).second)
                runCallback(env, owner, name);
    }
    for (size_t i = 0; i < env.explorations.size() && i < kMaxHandlers && !env.expired(); ++i)
        std::function<void(Env&)>(env.explorations[i])(env);
    env.exploring = false;
}

// by LeakD
namespace person {

bool holds(Env& env, const Instance& o, std::string_view event, std::string_view word) {
    const auto signal = o.signals.find(event);
    if (signal == o.signals.end())
        return false;
    int left = 200;
    const std::function<bool(const Proto*)> in = [&](const Proto* p) {
        for (int i = 0; i < p->sizek; ++i)
            if (ttisstring(&p->k[i]) && std::string_view(svalue(&p->k[i]), tsvalue(&p->k[i])->len) == word)
                return true;
        for (int i = 0; i < p->sizep && --left > 0; ++i)
            if (in(p->p[i]))
                return true;
        return false;
    };
    for (const ConnectionRef& c : signal->second->connections) {
        if (!c->connected || !c->funcRef)
            continue;
        lua_getref(env.L, c->funcRef);
        const TValue* f = luaA_toobject(env.L, -1);
        const bool found = f && ttisfunction(f) && !clvalue(f)->isC && in(clvalue(f)->l.p);
        lua_pop(env.L, 1);
        if (found)
            return true;
    }
    return false;
}

}

}
