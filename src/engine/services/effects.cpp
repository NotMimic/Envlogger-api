// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media.h"

#include "core/client_crt.h"
#include "datatypes/internal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>

namespace rbx::services {
namespace {

namespace math = dt::math;

int checkedOnly(lua_State* L) {
    Args args(L);
    return 0;
}

struct Spring {
    float smoothTime, maxSpeed, dt;
    bool number = false;

    bool smooths() const { return smoothTime >= 1e-4f; }
    bool moves() const { return dt >= 1e-5f; }

    void step(Vector3& current, const Vector3& target, Vector3& velocity) const {
        if (!smooths()) {
            current = target;
            velocity = {};
            return;
        }
        if (!moves())
            return;
        const float omega = 2.0f / smoothTime, x = omega * dt;
        const float decay = 1.0f / (1.0f + x * (1.0f + x * (0.48f + 0.235f * x)));
        const Vector3 before = math::sub(current, target);
        Vector3 change = before;
        const float limit = maxSpeed * smoothTime;
        if (number)
            change.x = std::min(std::max(change.x, -limit), limit);
        else if (math::dot(change, change) > limit * limit)
            change = math::scale(change, limit * (1.0f / math::magnitude(change)));
        const Vector3 origin = math::sub(current, change);
        const Vector3 push = math::scale(math::add(velocity, math::scale(change, omega)), dt);
        velocity = math::scale(math::sub(velocity, math::scale(push, omega)), decay);
        current = math::add(origin, math::scale(math::add(change, push), decay));
        if (math::dot(before, math::sub(current, target)) < 0) {
            current = target;
            velocity = {};
        }
    }
};

// leakd.fr
Vector3 rotationVector(math::Quat q) {
    if (q.w < 0)
        q = {-q.x, -q.y, -q.z, -q.w};
    const float half = crt::acos(std::min(q.w, 1.0f)), sine = std::sin(half);
    return math::scale({q.x, q.y, q.z}, sine > 0 ? 1.0f / (sine / (2 * half)) : 2.0f);
}
math::Mat turned(const Vector3& v, const math::Quat& b) {
    const float angle = math::magnitude(v);
    const Vector3 a = angle > 0 ? math::scale(v, std::sin(angle * 0.5f) / angle) : Vector3{};
    return math::quatMatrix(math::normalized(math::normalized(math::product({a.x, a.y, a.z, std::cos(angle * 0.5f)}, b))));
}

int smoothDamp(lua_State* L) {
    std::optional<double> dt, maxSpeed;
    if (!lua_isnoneornil(L, 7))
        dt = checkNumber(L, 7, "float");
    if (!lua_isnoneornil(L, 6))
        maxSpeed = checkNumber(L, 6, "float");
    Spring spring;
    spring.smoothTime = float(checkNumber(L, 5, "float"));
    spring.maxSpeed = maxSpeed ? float(*maxSpeed) : std::numeric_limits<float>::infinity();
    spring.dt = dt ? float(*dt) : 1.0f / 60.0f;
    for (int idx = 4; idx >= 2; --idx)
        if (lua_isnoneornil(L, idx))
            missingArgument(L, idx - 1);
    std::optional<Variant> current = dt::toVariant(L, 2);
    const char* type = !current                                     ? nullptr
                       : std::holds_alternative<double>(*current)   ? "float"
                       : std::holds_alternative<Vector2>(*current)  ? "Vector2"
                       : std::holds_alternative<Vector3>(*current)  ? "Vector3"
                       : std::holds_alternative<CFrame>(*current)   ? "CFrame"
                                                                    : nullptr;
    if (!type) {
        raiseError(L, "Unsupported type (" + dt::typeOfName(L, 2) +
                          ") for argument #1 in TweenService.SmoothDamp. SmoothDamp supports number, Vector2, Vector3, and CFrame.");
    }
    const api::ValueType same{type[0] == 'f' ? api::TypeCategory::Primitive : api::TypeCategory::DataType, type};
    Variant target = checkValue(L, 3, same), velocity = checkValue(L, 4, same);
    auto vector = [](const Variant& v) -> Vector3 {
        if (const double* n = std::get_if<double>(&v))
            return {float(*n), 0, 0};
        if (const Vector2* xy = std::get_if<Vector2>(&v))
            return {xy->x, xy->y, 0};
        return std::get<Vector3>(v);
    };
    if (const CFrame* from = std::get_if<CFrame>(&*current)) {
        const CFrame &to = std::get<CFrame>(target), &speed = std::get<CFrame>(velocity);
        if (!spring.smooths() || !spring.moves()) {
            dt::push(L, spring.smooths() ? *from : to);
            dt::push(L, spring.smooths() ? speed : CFrame{{}, math::Mat{}});
            return 2;
        }
        Vector3 position = from->position, linear = speed.position;
        const math::Quat goal = math::toQuat(to.r);
        Vector3 turn = rotationVector(math::product(math::toQuat(from->r), {-goal.x, -goal.y, -goal.z, goal.w}));
        Vector3 angular{speed.r[0], speed.r[1], speed.r[2]};
        spring.step(position, to.position, linear);
        spring.step(turn, {}, angular);
        dt::push(L, CFrame{position, turned(turn, goal)});
        math::Mat rest = speed.r;
        rest[0] = angular.x, rest[1] = angular.y, rest[2] = angular.z;
        dt::push(L, CFrame{linear, rest});
        return 2;
    }
    Vector3 place = vector(*current), speed = vector(velocity);
    spring.number = std::holds_alternative<double>(*current);
    spring.step(place, vector(target), speed);
    for (const Vector3& result : {place, speed}) {
        if (std::holds_alternative<double>(*current))
            lua_pushnumber(L, result.x);
        else if (std::holds_alternative<Vector2>(*current))
            dt::push(L, Vector2{result.x, result.y});
        else
            dt::push(L, result);
    }
    return 2;
}

// by Prostone
int getConstraints(lua_State* L) {
    InstanceRef attachment = self(L);
    Env& env = envOf(L);
    std::vector<InstanceRef> out;
    InstanceRef workspace = getService(env, "Workspace");
    if (attachment->isDescendantOf(workspace.get()))
        for (const std::weak_ptr<Instance>& weak : env.instances)
            if (InstanceRef c = weak.lock(); c && c->isA("Constraint") && c->isDescendantOf(workspace.get()) &&
                                             (link(*c, "Attachment0") == attachment || link(*c, "Attachment1") == attachment))
                out.push_back(c);
    pushInstances(L, out);
    return 1;
}

int getAxis(lua_State* L) {
    dt::push(L, readProperty(self(L), "Axis"));
    return 1;
}

int getSecondaryAxis(lua_State* L) {
    dt::push(L, readProperty(self(L), "SecondaryAxis"));
    return 1;
}

int setAxis(lua_State* L) {
    Args args(L);
    writeProperty(L, self(L), "Axis", args.get<Vector3>(1));
    return 0;
}

int setSecondaryAxis(lua_State* L) {
    Args args(L);
    writeProperty(L, self(L), "SecondaryAxis", args.get<Vector3>(1));
    return 0;
}

bool isAnimated(const Instance& joint) {
    return joint.isA("Motor6D") || joint.isA("AnimationConstraint");
}

std::vector<InstanceRef> chainJoints(Env& env, const Instance& control) {
    InstanceRef root = link(control, "ChainRoot"), end = link(control, "EndEffector");
    if (root && isAnimated(*root))
        root = jointEnds(*root).second;
    if (end && isAnimated(*end))
        end = jointEnds(*end).second;
    else if (end && end->isA("Attachment"))
        end = end->parent.lock();
    if (!root || !end || !root->isA("BasePart") || !end->isA("BasePart"))
        return {};
    std::vector<InstanceRef> out;
    for (InstanceRef part = end; part != root;) {
        InstanceRef found;
        for (const InstanceRef& joint : jointsOf(env, part))
            if (isAnimated(*joint) && jointEnds(*joint).second == part)
                found = joint;
        if (!found || out.size() >= 256)
            return {};
        out.push_back(found);
        part = jointEnds(*found).first;
        if (!part)
            return {};
    }
    std::reverse(out.begin(), out.end());
    return out;
}

// made by Prostone - leakd.fr
CFrame jointFrame(const Instance& joint) {
    InstanceRef part = jointEnds(joint).second;
    if (!part)
        return {};
    if (InstanceRef attachment = link(joint, "Attachment1"))
        return math::compose(partCFrame(*part), cframeOf(*attachment, "CFrame"));
    return math::compose(partCFrame(*part), cframeOf(joint, "C1"));
}

int getChainCount(lua_State* L) {
    const size_t joints = chainJoints(envOf(L), *self(L)).size();
    lua_pushnumber(L, joints ? double(joints - 1) : 0);
    return 1;
}

int getChainLength(lua_State* L) {
    std::vector<InstanceRef> joints = chainJoints(envOf(L), *self(L));
    float length = 0;
    for (size_t i = 1; i < joints.size(); ++i)
        length += math::magnitude(math::sub(jointFrame(*joints[i]).position, jointFrame(*joints[i - 1]).position));
    lua_pushnumber(L, length);
    return 1;
}

int nodeCFrame(lua_State* L, bool local) {
    Args args(L);
    std::vector<InstanceRef> joints = chainJoints(envOf(L), *self(L));
    const int index = args.integer(1);
    CFrame out;
    if (index >= 1 && size_t(index) <= joints.size()) {
        out = jointFrame(*joints[index - 1]);
        if (local && index > 1)
            out = math::compose(math::inverse(jointFrame(*joints[index - 2])), out);
    }
    dt::push(L, out);
    return 1;
}

int getNodeWorldCFrame(lua_State* L) { return nodeCFrame(L, false); }
int getNodeLocalCFrame(lua_State* L) { return nodeCFrame(L, true); }

int getFinalTarget(lua_State* L) {
    InstanceRef control = self(L), target = link(*control, "Target");
    CFrame out;
    if (target && target->isA("BasePart"))
        out = math::compose(partCFrame(*target), cframeOf(*control, "Offset"));
    dt::push(L, out);
    return 1;
}

// LeakD Env Logger
int isUserFeatureEnabled(lua_State* L) {
    Args args(L);
    const std::string& name = args.str(1);
    if (name != "UserSoundsUseRelativeVelocity")
        raiseError(L, "Flag " + name + " does not exist");
    lua_pushboolean(L, false);
    return 1;
}

int alwaysFalse(lua_State* L) {
    Args args(L);
    lua_pushboolean(L, false);
    return 1;
}

int getOnboardingCompleted(lua_State* L) {
    Args args(L);
    const std::string done = "," + text(*self(L), "OnboardingsCompleted") + ",";
    lua_pushboolean(L, !args.str(1).empty() && done.find("," + args.str(1) + ",") != std::string::npos);
    return 1;
}

int setOnboardingCompleted(lua_State* L) {
    Args args(L);
    InstanceRef settings = self(L);
    std::string done = text(*settings, "OnboardingsCompleted");
    if (args.str(1) == "DynamicThumbstick" && ("," + done + ",").find(",DynamicThumbstick,") == std::string::npos)
        setProperty(L, settings, "OnboardingsCompleted", done.empty() ? args.str(1) : done + "," + args.str(1));
    return 0;
}

int resetOnboardingCompleted(lua_State* L) {
    Args args(L);
    const InstanceRef settings = self(L);
    std::string left;
    std::istringstream done(text(*settings, "OnboardingsCompleted"));
    for (std::string id; std::getline(done, id, ',');)
        if (id != args.str(1))
            left += (left.empty() ? "" : ",") + id;
    setProperty(L, settings, "OnboardingsCompleted", left);
    return 0;
}

struct Tutorials {
    std::set<std::string> done;
};

// by LeakD
int getTutorialState(lua_State* L) {
    Args args(L);
    lua_pushboolean(L, stateOf<Tutorials>(self(L)).done.contains(args.str(1)));
    return 1;
}

int setTutorialState(lua_State* L) {
    Args args(L);
    std::set<std::string>& done = stateOf<Tutorials>(self(L)).done;
    if (args.flag(2))
        done.insert(args.str(1));
    else
        done.erase(args.str(1));
    return 0;
}

int getCameraYInvertValue(lua_State* L) {
    lua_pushnumber(L, flag(*self(L), "CameraYInverted") ? -1 : 1);
    return 1;
}

}

void fillUserGameSettings(const InstanceRef& settings) {
    const std::pair<const char*, Variant> values[] = {{"BadgeVisible", true}, {"ChatVisible", true}, {"PlayerListVisible", true},
        {"PlayerNamesEnabled", true}, {"VignetteEnabled", true}, {"MasterVolume", 1.0}, {"PartyVoiceVolume", 1.0}, {"VoiceChatVolume", 1.0},
        {"MouseSensitivity", 1.0}, {"GamepadCameraSensitivity", 1.0}, {"HapticStrength", 1.0}, {"VRRotationIntensity", 1.0},
        {"PreferredTransparency", 1.0}, {"FramerateCap", -1.0},
        {"GraphicsOptimizationMode", enumValue("GraphicsOptimizationMode", "Balanced")},
        {"PreferredTextSize", enumValue("PreferredTextSize", "Medium")}};
    for (const auto& [name, value] : values)
        if (settings->cls->findMember(name))
            settings->properties[name] = value;
}

int resetSettings(lua_State* L) {
    for (const InstanceRef& settings : self(L)->children)
        if (settings->isA("UserGameSettings")) {
            settings->properties.erase("OnboardingsCompleted");
            stateOf<Tutorials>(settings).done.clear();
            fillUserGameSettings(settings);
        }
    return 0;
}

// Discord: prostone_hel - leakd.fr
void openEffects() {
    registerMethod("ParticleEmitter", "Emit", checkedOnly);
    registerMethod("ParticleEmitter", "Clear", checkedOnly);
    registerMethod("Trail", "Clear", checkedOnly);
    registerMethod("Beam", "SetTextureOffset", checkedOnly);
    registerMethod("TweenService", "SmoothDamp", smoothDamp);
    registerMethod("Attachment", "GetConstraints", getConstraints);
    registerMethod("Attachment", "GetAxis", getAxis);
    registerMethod("Attachment", "GetSecondaryAxis", getSecondaryAxis);
    registerMethod("Attachment", "SetAxis", setAxis);
    registerMethod("Attachment", "SetSecondaryAxis", setSecondaryAxis);
    registerMethod("IKControl", "GetChainCount", getChainCount);
    registerMethod("IKControl", "GetChainLength", getChainLength);
    registerMethod("IKControl", "GetNodeWorldCFrame", getNodeWorldCFrame);
    registerMethod("IKControl", "GetNodeLocalCFrame", getNodeLocalCFrame);
    registerMethod("IKControl", "GetRawFinalTarget", getFinalTarget);
    registerMethod("IKControl", "GetSmoothedFinalTarget", getFinalTarget);
    registerMethod("UserSettings", "IsUserFeatureEnabled", isUserFeatureEnabled);
    registerMethod("UserSettings", "Reset", resetSettings);
    registerMethod("UserGameSettings", "InFullScreen", alwaysFalse);
    registerMethod("UserGameSettings", "InStudioMode", alwaysFalse);
    registerMethod("UserGameSettings", "GetOnboardingCompleted", getOnboardingCompleted);
    registerMethod("UserGameSettings", "SetOnboardingCompleted", setOnboardingCompleted);
    registerMethod("UserGameSettings", "ResetOnboardingCompleted", resetOnboardingCompleted);
    registerMethod("UserGameSettings", "GetTutorialState", getTutorialState);
    registerMethod("UserGameSettings", "SetTutorialState", setTutorialState);
    registerMethod("UserGameSettings", "GetCameraYInvertValue", getCameraYInvertValue);
    registerMethod("UserGameSettings", "SetCameraYInvertVisible", checkedOnly);
    registerMethod("UserGameSettings", "SetGamepadCameraSensitivityVisible", checkedOnly);
}

}
