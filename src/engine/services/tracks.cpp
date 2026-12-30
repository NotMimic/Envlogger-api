// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/assets.h"
#include "engine/services/poses.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rbx::services {
namespace {

constexpr double kDefaultFade = 0.1;
constexpr double kEndFade = 0.3;
constexpr double kRounding = 1e-6;

struct TrackData {
    std::weak_ptr<Instance> owner;
    std::vector<std::pair<double, InstanceRef>> frames;
    PosesRef poses;
    double fadeRate = 0;
    uint64_t order = 0;
    bool moving = false;
    bool fresh = false;
    bool stopping = false;
};

struct Loaded {
    std::vector<std::weak_ptr<Instance>> tracks;
    std::vector<InstanceRef> standing;
    bool looked = false;
};

InstanceRef holderOf(const InstanceRef& inst) {
    if (inst->isA("Humanoid"))
        return inst;
    InstanceRef parent = inst->parent.lock();
    return parent && (parent->isA("Humanoid") || parent->isA("AnimationController")) ? parent : inst;
}

bool inWorkspace(Env& env, const InstanceRef& owner) {
    const InstanceRef workspace = getService(env, "Workspace");
    return owner && workspace && owner->isDescendantOf(workspace.get());
}
bool isEvaluated(Env& env, const TrackData& data) {
    const InstanceRef owner = data.owner.lock();
    return inWorkspace(env, owner) && hasJoints(env, owner);
}

// by Prostone
class Playing final : public Ambient {
public:
    explicit Playing(Env& env) : env_(env) {}

    void add(const InstanceRef& track) {
        if (std::find(tracks_.begin(), tracks_.end(), track) == tracks_.end()) {
            stateOf<TrackData>(track).order = ++began_;
            tracks_.push_back(track);
        }
        if (tracks_.size() == 1)
            last_ = env_.scheduler->time();
    }

    double next(double now) override {
        double at = HUGE_VAL;
        for (const InstanceRef& track : tracks_)
            at = std::min(at, now + untilHeard(*track, stateOf<TrackData>(track)));
        return at;
    }
    bool wanted(double now) override { return next(now) < HUGE_VAL; }
    bool animates() const { return true; }

    void advance(lua_State* L, double now) override {
        const double seconds = std::max(0.0, now - std::exchange(last_, now));
        if (tracks_.empty())
            return;
        const std::vector<InstanceRef> tracks = tracks_;
        std::map<uint64_t, std::pair<InstanceRef, std::vector<Posed>>> rigs;
        for (const InstanceRef& track : tracks) {
            TrackData& data = stateOf<TrackData>(track);
            if (!data.moving || env_.expired())
                continue;
            if (!isEvaluated(env_, data)) {
                data.moving = !std::exchange(data.stopping, false);
                continue;
            }
            step(L, track, data, seconds);
            const InstanceRef owner = data.owner.lock();
            if (!data.poses || !owner)
                continue;
            auto& [holder, posed] = rigs[owner->id];
            holder = owner;
            if (data.moving)
                posed.push_back({data.poses, number(*track, "TimePosition"), number(*track, "WeightCurrent"),
                    enumNumber(*track, "Priority")});
        }
        for (const auto& [_, rig] : rigs)
            poseJoints(L, rig.first, rig.second);
        std::erase_if(tracks_, [](const InstanceRef& track) { return !stateOf<TrackData>(track).moving; });
    }

// made by Prostone - leakd.fr
private:
    Env& env_;
    std::vector<InstanceRef> tracks_;
    uint64_t began_ = 0;
    double last_ = 0;

    double untilHeard(const Instance& track, const TrackData& data) const {
        if (!data.moving || !isEvaluated(env_, data))
            return HUGE_VAL;
        if (data.stopping)
            return !listensTo(track, "Ended") ? HUGE_VAL : data.fadeRate > 0 ? number(track, "WeightCurrent") / data.fadeRate : 0;
        const double speed = number(track, "Speed"), length = number(track, "Length"), time = number(track, "TimePosition");
        if (speed == 0 || !std::isfinite(speed) || !(length > 0))
            return HUGE_VAL;
        const bool looped = flag(track, "Looped");
        const double end = (speed > 0 ? length - time : time) / std::fabs(speed);
        double at = HUGE_VAL;
        if (listensTo(track, "DidLoop") || (!looped && listensTo(track, "Stopped")))
            at = end;
        else if (!looped && listensTo(track, "Ended"))
            at = end + kEndFade;
        for (const auto& [when, frame] : data.frames) {
            if (!heard(track, *frame))
                continue;
            double left = (when - time) * (speed > 0 ? 1 : -1);
            if (left < 0 || (left == 0 && !data.fresh))
                left = looped ? left + length : HUGE_VAL;
            at = std::min(at, left / std::fabs(speed));
        }
        return at;
    }

    static bool heard(const Instance& track, const Instance& frame) {
        if (frame.name != "Keyframe" && listensTo(track, "KeyframeReached"))
            return true;
        return std::any_of(frame.children.begin(), frame.children.end(), [&](const InstanceRef& marker) {
            return marker->isA("KeyframeMarker") && listensTo(track, ("Marker:" + marker->name + "Reached").c_str());
        });
    }

    static void reached(lua_State* L, const InstanceRef& track, const InstanceRef& frame) {
        for (const InstanceRef& marker : frame->children)
            if (marker->isA("KeyframeMarker"))
                fire(L, track, ("Marker:" + marker->name + "Reached").c_str(), {text(*marker, "Value")});
        if (frame->name != "Keyframe")
            fire(L, track, "KeyframeReached", {frame->name});
    }

// LeakD Env Logger
    static void pass(lua_State* L, const InstanceRef& track, TrackData& data, double from, double to) {
        const bool onward = to >= from;
        const auto tell = [&](const std::pair<double, InstanceRef>& each) {
            const double at = each.first;
            if (onward ? (at > from || (at == from && data.fresh)) && at <= to : (at < from || (at == from && data.fresh)) && at >= to)
                reached(L, track, each.second);
        };
        if (onward)
            std::for_each(data.frames.begin(), data.frames.end(), tell);
        else
            std::for_each(data.frames.rbegin(), data.frames.rend(), tell);
        data.fresh = false;
    }

    void step(lua_State* L, const InstanceRef& track, TrackData& data, double seconds) {
        if (!data.stopping || data.fadeRate > 0) {
            fade(L, track, data, seconds);
            const double rest = run(L, track, data, seconds);
            if (rest > 0)
                fade(L, track, data, rest);
        }
        if (data.stopping && (data.fadeRate == 0 || number(*track, "WeightCurrent") == 0)) {
            data.moving = data.stopping = false;
            fire(L, track, "Ended");
        }
    }

    static void fade(lua_State* L, const InstanceRef& track, const TrackData& data, double seconds) {
        const double weight = number(*track, "WeightCurrent"), target = number(*track, "WeightTarget"), by = data.fadeRate * seconds;
        if (weight == target)
            return;
        const bool there = data.fadeRate == 0 || by > std::fabs(target - weight) - kRounding;
        storeProperty(L, track, "WeightCurrent", double(float(there ? target : weight + std::copysign(by, target - weight))));
    }

    static double run(lua_State* L, const InstanceRef& track, TrackData& data, double seconds) {
        const double speed = number(*track, "Speed"), length = number(*track, "Length");
        const double time = number(*track, "TimePosition"), left = seconds * std::fabs(speed);
        const auto put = [&](double to) { storeProperty(L, track, "TimePosition", double(float(to))); };
        const auto tell = [&](double from, double to) {
            if (!data.stopping)
                pass(L, track, data, from, to);
        };
        if (speed == 0 || !std::isfinite(speed) || !(length > 0)) {
            tell(time, time);
            return 0;
        }
        const double end = speed > 0 ? length : 0, start = speed > 0 ? 0 : length, room = std::fabs(end - time);
        if (left < room - kRounding) {
            const double to = time + std::copysign(left, speed);
            tell(time, to);
            put(to);
            return 0;
        }
        tell(time, end);
        if (!flag(*track, "Looped")) {
            put(end);
            if (data.stopping)
                return 0;
            stop(L, track, data, kEndFade);
            fire(L, track, "DidLoop");
            return std::max(0.0, left - room) / std::fabs(speed);
        }
        if (!data.stopping)
            fire(L, track, "DidLoop");
        data.fresh = true;
        const double to = start + std::copysign(std::fmod(std::max(0.0, left - room), length), speed);
        tell(start, to);
        put(to);
        return 0;
    }

// by LeakD
public:
    static void stop(lua_State* L, const InstanceRef& track, TrackData& data, double fade) {
        if (!flag(*track, "IsPlaying"))
            return;
        setProperty(L, track, "IsPlaying", false);
        data.stopping = true;
        fadeTo(L, track, data, 0, fade);
        fire(L, track, "Stopped");
    }

    static void fadeTo(lua_State* L, const InstanceRef& track, TrackData& data, double weight, double seconds) {
        weight = double(float(weight));
        storeProperty(L, track, "WeightTarget", weight);
        const double far = std::fabs(weight - number(*track, "WeightCurrent"));
        data.fadeRate = seconds > 0 ? far / std::min(seconds, 1e6) : 0;
    }
};

struct Tracks {
    std::shared_ptr<Playing> playing;
};
Playing& playingIn(Env& env) {
    std::shared_ptr<Playing>& playing = stateOf<Tracks>(getService(env, "KeyframeSequenceProvider")).playing;
    if (!playing)
        env.scheduler->addAmbient(playing = std::make_shared<Playing>(env));
    return *playing;
}

void loadedAs(const InstanceRef& track, const std::string& address, bool loads) {
    const bool idle = loads && address.ends_with("507766388");
    track->properties["Length"] = idle ? 3.7666666507720947 : loads ? 1.0 : 0.0;
    track->properties["Priority"] = enumValue("AnimationPriority", idle ? "Core" : "Action");
    if (idle)
        track->properties["Looped"] = true;
}

InstanceRef trackOf(Env& env, const InstanceRef& owner, const InstanceRef& animation) {
    InstanceRef track = make(env, nullptr, "AnimationTrack", animation->name.c_str());
    stateOf<TrackData>(track).owner = owner;
    track->properties["Animation"] = animation;
    track->properties["Speed"] = 1.0;
    track->properties["WeightTarget"] = 0.0;
    track->properties["WeightCurrent"] = 0.0;
    return track;
}

// Discord: prostone_hel - leakd.fr
void keepStanding(const InstanceRef& humanoid) {
    stateOf<Loaded>(humanoid).looked = true;
    const InstanceRef model = humanoid->parent.lock(), animate = model ? model->findFirstChild("Animate") : nullptr;
    for (const char* name : {"mood", "idle"})
        if (const InstanceRef holder = animate ? animate->findFirstChild(name) : nullptr)
            if (const InstanceRef animation = holder->findFirstChildOfClass("Animation"))
                stateOf<Loaded>(humanoid).standing.push_back(animation);
}

std::vector<std::weak_ptr<Instance>>& loadedBy(Env& env, const InstanceRef& inst) {
    const InstanceRef holder = holderOf(inst), animator = holder->findFirstChildOfClass("Animator");
    Loaded& loaded = stateOf<Loaded>(holder);
    if (const InstanceRef model = loaded.looked ? nullptr : character(env); model && model->builtIn && holder->parent.lock() == model && holder->isA("Humanoid"))
        keepStanding(holder);
    if (loaded.standing.empty() || !animator)
        return loaded.tracks;
    for (const InstanceRef& animation : std::exchange(loaded.standing, {})) {
        const InstanceRef track = trackOf(env, animator, animation);
        const InstanceRef kind = animation->parent.lock();
        const bool idle = !kind || kind->name != "mood";
        loadedAs(track, text(*animation, "AnimationId"), idle);
        if (!idle)
            track->properties["Priority"] = enumValue("AnimationPriority", "Idle");
        track->properties["IsPlaying"] = true;
        track->properties["WeightTarget"] = track->properties["WeightCurrent"] = 1.0;
        if (const double length = number(*track, "Length"); length > 0)
            track->properties["TimePosition"] = double(float(std::fmod(env.scheduler->time(), length)));
        stateOf<TrackData>(track).moving = true;
        loaded.tracks.push_back(track);
        playingIn(env).add(track);
    }
    return loaded.tracks;
}

int loadAnimation(lua_State* L) {
    InstanceRef owner = self(L);
    InstanceRef animation = lua_isnoneornil(L, 2) ? nullptr : toInstance(L, 2);
    if (!animation || !animation->isA("Animation"))
        raiseError(L, "LoadAnimation requires an Animation object");
    if (text(*animation, "AnimationId").empty())
        raiseError(L, "LoadAnimation requires the asset id to not be empty");
    assets::checkAnimationId(L, text(*animation, "AnimationId"));
    if (owner->isA("AnimationController")) {
        InstanceRef animator = owner->findFirstChildOfClass("Animator");
        owner = animator ? animator : make(envOf(L), owner, "Animator");
    }
    std::vector<std::weak_ptr<Instance>>& loaded = loadedBy(envOf(L), owner);
    std::erase_if(loaded, [](const std::weak_ptr<Instance>& w) { return w.expired(); });
    if (loaded.size() >= 256)
        raiseError(L, "Animator:LoadAnimation cannot load more animation tracks");
    const InstanceRef track = trackOf(envOf(L), owner, animation);
    TrackData& data = stateOf<TrackData>(track);
    const std::string address = text(*animation, "AnimationId");
    loadedAs(track, address, inWorkspace(envOf(L), owner) && assets::mayExist(envOf(L), address));
    if (InstanceRef clip = assets::animationOf(L, text(*animation, "AnimationId")); clip && clip->isA("KeyframeSequence")) {
        data.frames = assets::keyframesOf(*clip);
        data.poses = posesOf(*clip);
        track->properties["Length"] = data.frames.empty() ? 0.0 : data.frames.back().first;
        track->properties["Looped"] = flag(*clip, "Loop");
        track->properties["Priority"] = getProperty(*clip, "Priority");
        std::erase_if(data.frames, [](const auto& each) { return each.second->name == "Keyframe" && each.second->children.empty(); });
    }
    loaded.push_back(track);
    pushInstance(L, track);
    return 1;
}

// by LeakD - leakd.fr
int getPlayingAnimationTracks(lua_State* L) {
    Env& env = envOf(L);
    std::vector<InstanceRef> out;
    for (const std::weak_ptr<Instance>& weak : loadedBy(env, self(L)))
        if (InstanceRef track = weak.lock())
            if (flag(*track, "IsPlaying") || stateOf<TrackData>(track).moving)
                out.push_back(track);
    std::stable_sort(out.begin(), out.end(),
        [](const InstanceRef& a, const InstanceRef& b) { return stateOf<TrackData>(a).order < stateOf<TrackData>(b).order; });
    pushInstances(L, out);
    return 1;
}

int trackByAnimationId(lua_State* L) {
    std::optional<Variant> given = dt::convert(L, 2, api::ValueType{api::TypeCategory::DataType, "ContentId"});
    const std::string* id = given ? std::get_if<std::string>(&*given) : nullptr;
    if (!id || lua_type(L, 2) == LUA_TNUMBER)
        castError(L, 2, "ContentId");
    InstanceRef found;
    for (const std::weak_ptr<Instance>& weak : loadedBy(envOf(L), self(L)))
        if (InstanceRef track = weak.lock(); track && !found && !id->empty())
            if (InstanceRef animation = link(*track, "Animation"); animation && text(*animation, "AnimationId") == *id)
                found = track;
    pushInstance(L, found);
    return 1;
}

int playTrack(lua_State* L) {
    const InstanceRef track = self(L);
    const double fade = optNumber(L, 2, kDefaultFade), weight = optNumber(L, 3, 1), speed = optNumber(L, 4, 1);
    TrackData& data = stateOf<TrackData>(track);
    storeProperty(L, track, "Speed", speed);
    storeProperty(L, track, "TimePosition", speed < 0 ? number(*track, "Length") : 0.0);
    Playing::fadeTo(L, track, data, weight, fade);
    setProperty(L, track, "IsPlaying", true);
    data.moving = data.fresh = true;
    data.stopping = false;
    playingIn(envOf(L)).add(track);
    if (InstanceRef owner = data.owner.lock()) {
        fire(L, owner, "AnimationPlayed", {track});
        if (InstanceRef above = owner->parent.lock(); above && owner->isA("Animator") && (above->isA("Humanoid") || above->isA("AnimationController")))
            fire(L, above, "AnimationPlayed", {track});
    }
    return 0;
}

// leakd.fr
int stopTrack(lua_State* L) {
    const double fade = optNumber(L, 2, kDefaultFade);
    const InstanceRef track = self(L);
    Playing::stop(L, track, stateOf<TrackData>(track), fade);
    return 0;
}

int adjustSpeed(lua_State* L) {
    storeProperty(L, self(L), "Speed", optNumber(L, 2, 1));
    return 0;
}

int adjustWeight(lua_State* L) {
    const double weight = optNumber(L, 2, 1);
    const InstanceRef track = self(L);
    Playing::fadeTo(L, track, stateOf<TrackData>(track), weight, optNumber(L, 3, kDefaultFade));
    return 0;
}

int getMarkerReachedSignal(lua_State* L) {
    pushSignal(L, instanceSignal(self(L), "Marker:" + checkString(L, 2) + "Reached"));
    return 1;
}

}

void openTracks(Env& env) {
    playingIn(env);
    if (const InstanceRef model = character(env))
        if (const InstanceRef humanoid = model->findFirstChildOfClass("Humanoid"))
            keepStanding(humanoid);
    for (const char* cls : {"Humanoid", "AnimationController", "Animator"}) {
        registerMethod(cls, "LoadAnimation", loadAnimation);
        registerMethod(cls, "GetPlayingAnimationTracks", getPlayingAnimationTracks);
    }
    registerMethod("Animator", "LoadAnimationCoreScript", loadAnimation);
    registerMethod("Animator", "GetPlayingAnimationTracksCoreScript", getPlayingAnimationTracks);
    registerMethod("Animator", "GetTrackByAnimationId", trackByAnimationId);
    registerMethod("AnimationTrack", "Play", playTrack);
    registerMethod("AnimationTrack", "Stop", stopTrack);
    registerMethod("AnimationTrack", "AdjustSpeed", adjustSpeed);
    registerMethod("AnimationTrack", "AdjustWeight", adjustWeight);
    registerMethod("AnimationTrack", "GetMarkerReachedSignal", getMarkerReachedSignal);
}

// by Prostone
}
