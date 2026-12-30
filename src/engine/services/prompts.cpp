// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/camera.h"
#include "engine/services/common.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace rbx::services {
namespace {

namespace math = dt::math;

struct PromptData {
    int hold = 0;
    bool holding = false, triggered = false;
};

void promptEvent(lua_State* L, const InstanceRef& prompt, const char* event, const char* serviceEvent) {
    InstanceRef player = localPlayer(envOf(L));
    fire(L, prompt, event, {player});
    if (InstanceRef service = getService(envOf(L), "ProximityPromptService"))
        fire(L, service, serviceEvent, {prompt, player});
}

int finishHold(lua_State* L) {
    InstanceRef prompt = toInstance(L, lua_upvalueindex(1));
    if (!prompt)
        return 0;
    PromptData& data = stateOf<PromptData>(prompt);
    if (!data.holding || data.hold != lua_tointeger(L, lua_upvalueindex(2)) || !flag(*prompt, "Enabled"))
        return 0;
    data.triggered = true;
    promptEvent(L, prompt, "PromptButtonHoldEnded", "PromptButtonHoldEnded");
    promptEvent(L, prompt, "Triggered", "PromptTriggered");
    return 0;
}

void beginHold(lua_State* L, const InstanceRef& prompt) {
    PromptData& data = stateOf<PromptData>(prompt);
    if (data.holding || !flag(*prompt, "Enabled"))
        return;
    data.holding = true;
    data.triggered = false;
    int hold = ++data.hold;
    double duration = number(*prompt, "HoldDuration");
    if (!(duration > 0)) {
        data.triggered = true;
        promptEvent(L, prompt, "Triggered", "PromptTriggered");
        return;
    }
    promptEvent(L, prompt, "PromptButtonHoldBegan", "PromptButtonHoldBegan");
    Env& env = envOf(L);
    pushInstance(env.L, prompt);
    lua_pushinteger(env.L, hold);
    delayCall(env, std::min(duration, 3600.0), finishHold, 2);
}

// LeakD Env Logger
void endHold(lua_State* L, const InstanceRef& prompt) {
    PromptData& data = stateOf<PromptData>(prompt);
    if (!data.holding)
        return;
    data.holding = false;
    if (data.triggered)
        promptEvent(L, prompt, "TriggerEnded", "PromptTriggerEnded");
    else
        promptEvent(L, prompt, "PromptButtonHoldEnded", "PromptButtonHoldEnded");
}

int inputHoldEnd(lua_State* L) {
    endHold(L, self(L));
    return 0;
}

bool isPrompt(const Instance& inst) {
    static const api::Class* cls = api::findClass("ProximityPrompt");
    return inst.cls == cls;
}

bool holds(const std::vector<InstanceRef>& list, const InstanceRef& prompt) {
    return std::find(list.begin(), list.end(), prompt) != list.end();
}

class Prompts final : public Ambient {
public:
    explicit Prompts(Env& env) : env_(env) {}

    void add(const InstanceRef& prompt) { known_[prompt->id] = prompt; }

    void settle() {
        Sight sight = look();
        shown_ = std::move(sight.prompts);
        hinted_ = std::move(sight.hints);
    }

    double next(double now) override { return changes() ? now : std::numeric_limits<double>::infinity(); }

    bool wanted(double) override { return heard() && changes(); }

    void advance(lua_State* L, double) override {
        Sight sight = look();
        const std::vector<InstanceRef> shown = std::exchange(shown_, sight.prompts), hinted = std::exchange(hinted_, sight.hints);
        const InstanceRef service = getService(env_, "ProximityPromptService");
        for (const InstanceRef& prompt : shown)
            if (!holds(sight.prompts, prompt)) {
                endHold(L, prompt);
                tell(L, service, prompt, "PromptHidden");
            }
        for (const InstanceRef& prompt : hinted)
            if (!holds(sight.hints, prompt))
                tell(L, service, prompt, "IndicatorHidden");
        for (const InstanceRef& prompt : sight.prompts)
            if (!holds(shown, prompt)) {
                const Variant type = enumValue("ProximityPromptInputType", inputType());
                fire(L, prompt, "PromptShown", {type});
                fire(L, service, "PromptShown", {prompt, type});
            }
        for (const InstanceRef& prompt : sight.hints)
            if (!holds(hinted, prompt))
                tell(L, service, prompt, "IndicatorShown");
    }

// by LeakD
    bool shows(const InstanceRef& prompt) { return holds(look().prompts, prompt); }

    void key(lua_State* L, const std::string& name, bool down) {
        const auto uses = [&](const InstanceRef& prompt) {
            for (const char* property : {"KeyboardKeyCode", "GamepadKeyCode"}) {
                const Variant code = getProperty(*prompt, property);
                if (const EnumValue* e = std::get_if<EnumValue>(&code); e && e->item && name == e->item->name)
                    return true;
            }
            return false;
        };
        if (down) {
            for (const InstanceRef& prompt : look().prompts)
                if (uses(prompt)) {
                    pressed_.emplace_back(name, prompt);
                    beginHold(L, prompt);
                }
            return;
        }
        for (auto it = pressed_.begin(); it != pressed_.end();) {
            const auto [key, weak] = *it;
            if (key != name) {
                ++it;
                continue;
            }
            it = pressed_.erase(it);
            if (InstanceRef prompt = weak.lock())
                endHold(L, prompt);
        }
    }

private:
    struct Sight {
        std::vector<InstanceRef> prompts, hints;
    };

    static void tell(lua_State* L, const InstanceRef& service, const InstanceRef& prompt, const char* event) {
        fire(L, prompt, event);
        fire(L, service, event, {prompt});
    }

    const char* inputType() const {
        const InstanceRef input = getService(env_, "UserInputService");
        const Variant preferred = input ? getProperty(*input, "PreferredInput") : Variant{};
        const EnumValue* e = std::get_if<EnumValue>(&preferred);
        const std::string_view name = e && e->item ? e->item->name : "";
        return name == "Touch" ? "Touch" : name == "Gamepad" ? "Gamepad" : "Keyboard";
    }

// Discord: prostone_hel - leakd.fr
    bool heard() const {
        const auto listens = [](const Instance& inst) {
            return listensTo(inst, "PromptShown") || listensTo(inst, "PromptHidden") || listensTo(inst, "IndicatorShown") ||
                   listensTo(inst, "IndicatorHidden");
        };
        if (listens(*getService(env_, "ProximityPromptService")))
            return true;
        return std::any_of(known_.begin(), known_.end(), [&](const auto& known) {
            const InstanceRef prompt = known.second.lock();
            return prompt && listens(*prompt);
        });
    }

    bool changes() {
        const Sight sight = look();
        const auto same = [](const std::vector<InstanceRef>& a, const std::vector<InstanceRef>& b) {
            return a.size() == b.size() && std::all_of(a.begin(), a.end(), [&](const InstanceRef& prompt) { return holds(b, prompt); });
        };
        return !same(sight.prompts, shown_) || !same(sight.hints, hinted_);
    }

    bool covered(const Vector3& eye, const Vector3& at, const InstanceRef& holder, const InstanceRef& model) {
        const InstanceRef own = holder->isA("Attachment") ? holder->parent.lock() : holder;
        const Vector3 way = math::sub(at, eye);
        return math::magnitude(way) > 0 && firstSeen(env_, eye, way, {model, own ? own : holder}).part;
    }

    Sight look() {
        Sight sight;
        std::erase_if(known_, [](const auto& known) {
            const InstanceRef prompt = known.second.lock();
            return !prompt || prompt->destroyed;
        });
        const InstanceRef model = known_.empty() ? nullptr : character(env_);
        const InstanceRef root = model ? model->findFirstChild("HumanoidRootPart") : nullptr;
        const InstanceRef service = getService(env_, "ProximityPromptService"), world = getService(env_, "Workspace");
        if (!root || !root->isA("BasePart") || !root->isDescendantOf(world.get()) || !flag(*service, "Enabled"))
            return sight;
        const Vector3 here = partCFrame(*root).position;
        const InstanceRef camera = link(*world, "CurrentCamera");
        const CFrame eye = camera ? cframeOf(*camera, "CFrame") : partCFrame(*root);
        const Vector3 ahead = math::neg(math::column(eye.r, 2));

        struct Near {
            InstanceRef prompt;
            float aside;
            bool close;
        };
        std::vector<Near> near;
        for (const auto& [_, weak] : known_) {
            const InstanceRef prompt = weak.lock(), holder = prompt->parent.lock();
            if (!holder || !flag(*prompt, "Enabled") || !(holder->isA("PVInstance") || holder->isA("Attachment")))
                continue;
            const Vector3 at = holder->isA("BasePart") ? partCFrame(*holder).position : worldPivot(holder).position;
            const double away = math::magnitude(math::sub(at, here));
            const bool close = away <= number(*prompt, "MaxActivationDistance");
            if ((!close && !(away <= number(*prompt, "MaxIndicatorDistance"))) || !holder->isDescendantOf(world.get()))
                continue;
            if (flag(*prompt, "RequiresLineOfSight") && covered(eye.position, at, holder, model))
                continue;
            const Vector3 way = math::sub(at, eye.position);
            const float length = math::magnitude(way);
            near.push_back({prompt, length > 0 ? 1 - math::dot(way, ahead) / length : 0, close});
        }
        std::stable_sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.aside < b.aside; });

// by LeakD - leakd.fr
        const auto most = [&](const char* name) { return size_t(std::max(0.0, number(*service, name))); };
        const size_t prompts = most("MaxPromptsVisible"), hints = most("MaxIndicatorsVisible");
        bool alone = false;
        std::set<int> keys;
        for (const Near& one : near) {
            if (!one.close) {
                if (sight.hints.size() < hints)
                    sight.hints.push_back(one.prompt);
                continue;
            }
            if (sight.prompts.size() >= prompts)
                continue;
            const int exclusivity = enumNumber(*one.prompt, "Exclusivity");
            if (exclusivity != 2) {
                if (alone || (exclusivity == 1 && !keys.empty()) || !keys.insert(enumNumber(*one.prompt, "KeyboardKeyCode")).second)
                    continue;
                alone = exclusivity == 1;
            }
            sight.prompts.push_back(one.prompt);
        }
        return sight;
    }

    Env& env_;
    std::map<uint64_t, std::weak_ptr<Instance>> known_;
    std::vector<InstanceRef> shown_, hinted_;
    std::vector<std::pair<std::string, std::weak_ptr<Instance>>> pressed_;
};

struct PromptService {
    std::shared_ptr<Prompts> prompts;
};

Prompts& promptsOf(Env& env) {
    PromptService& service = stateOf<PromptService>(getService(env, "ProximityPromptService"));
    if (!service.prompts) {
        service.prompts = std::make_shared<Prompts>(env);
        env.scheduler->addAmbient(service.prompts);
    }
    return *service.prompts;
}

int inputHoldBegin(lua_State* L) {
    if (const InstanceRef prompt = self(L); promptsOf(envOf(L)).shows(prompt))
        beginHold(L, prompt);
    return 0;
}

// leakd.fr
}

void promptsMoved(Env& env, const std::vector<InstanceRef>& subtree) {
    for (const InstanceRef& inst : subtree)
        if (isPrompt(*inst))
            promptsOf(env).add(inst);
}

void promptsBuilt(Env& env) {
    std::vector<InstanceRef> all;
    getService(env, "Workspace")->collectDescendants(all);
    if (std::none_of(all.begin(), all.end(), [](const InstanceRef& inst) { return isPrompt(*inst); }))
        return;
    promptsMoved(env, all);
    promptsOf(env).settle();
}

void promptKey(lua_State* L, const std::string& key, bool down) {
    const InstanceRef service = getService(envOf(L), "ProximityPromptService");
    if (service->state)
        promptsOf(envOf(L)).key(L, key, down);
}

void openPrompts() {
    registerMethod("ProximityPrompt", "InputHoldBegin", inputHoldBegin);
    registerMethod("ProximityPrompt", "InputHoldEnd", inputHoldEnd);
}

}
