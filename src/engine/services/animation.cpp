// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/assets.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {
namespace {

int addChild(lua_State* L) {
    InstanceRef owner = self(L);
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    if (lua_isnil(L, 2))
        return 0;
    InstanceRef child = toInstance(L, 2);
    if (!child)
        raiseError(L, "Unable to cast value to Object");
    setParent(L, child, owner);
    return 0;
}

int removeChild(lua_State* L) {
    InstanceRef owner = self(L);
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    if (lua_isnil(L, 2))
        return 0;
    InstanceRef child = toInstance(L, 2);
    if (!child)
        raiseError(L, "Unable to cast value to Object");
    if (child->parent.lock() == owner)
        setParent(L, child, nullptr);
    return 0;
}

std::vector<InstanceRef> childrenOf(const InstanceRef& owner, const char* className) {
    std::vector<InstanceRef> out;
    for (const InstanceRef& child : owner->children)
        if (child->isA(className))
            out.push_back(child);
    return out;
}

int getMarkers(lua_State* L) {
    pushInstances(L, childrenOf(self(L), "KeyframeMarker"));
    return 1;
}

// LeakD Env Logger
int getPoses(lua_State* L) {
    pushInstances(L, childrenOf(self(L), "Pose"));
    return 1;
}

int getKeyframes(lua_State* L) {
    pushInstances(L, childrenOf(self(L), "Keyframe"));
    return 1;
}

int getTimeOfKeyframe(lua_State* L) {
    std::string name = checkString(L, 2);
    InstanceRef animation = link(*self(L), "Animation");
    InstanceRef clip = animation ? assets::animationOf(L, text(*animation, "AnimationId")) : nullptr;
    const bool known = !clip && animation && text(*animation, "AnimationId").ends_with("507766388") && number(*self(L), "Length") > 0;
    if (!known && (!clip || !clip->isA("KeyframeSequence")))
        raiseError(L, "Invalid operation for this animation format.");
    for (const auto& [time, keyframe] : known ? decltype(assets::keyframesOf(*clip))() : assets::keyframesOf(*clip))
        if (keyframe->name == name) {
            lua_pushnumber(L, time);
            return 1;
        }
    raiseError(L, "Could not find a keyframe by that name!");
}

bool timePositionRule(lua_State*, const InstanceRef& track, Variant& value) {
    double* at = std::get_if<double>(&value);
    double length = number(*track, "Length");
    if (at && length > 0) {
        if (!std::isfinite(*at))
            return false;
        *at = flag(*track, "Looped") ? std::fmod(std::fmod(*at, length) + length, length) : std::clamp(*at, 0.0, length);
    }
    return true;
}

void getSequenceLength(lua_State* L, const InstanceRef& sequence) {
    double length = 0;
    for (const InstanceRef& keyframe : childrenOf(sequence, "Keyframe"))
        length = std::max(length, number(*keyframe, "Time"));
    lua_pushnumber(L, length);
}

}

// by LeakD
void openAnimation() {
    registerMethod("Keyframe", "AddMarker", addChild);
    registerMethod("Keyframe", "RemoveMarker", removeChild);
    registerMethod("Keyframe", "GetMarkers", getMarkers);
    registerMethod("Keyframe", "AddPose", addChild);
    registerMethod("Keyframe", "RemovePose", removeChild);
    registerMethod("Keyframe", "GetPoses", getPoses);
    registerMethod("Pose", "AddSubPose", addChild);
    registerMethod("Pose", "RemoveSubPose", removeChild);
    registerMethod("Pose", "GetSubPoses", getPoses);
    registerMethod("KeyframeSequence", "AddKeyframe", addChild);
    registerMethod("KeyframeSequence", "RemoveKeyframe", removeChild);
    registerMethod("KeyframeSequence", "GetKeyframes", getKeyframes);
    registerProperty("KeyframeSequence", "Length", getSequenceLength, nullptr);
    registerMethod("AnimationTrack", "GetTimeOfKeyframe", getTimeOfKeyframe);
    registerPropertyRule("AnimationTrack", "TimePosition", timePositionRule);
}

}
