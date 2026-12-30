// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/poses.h"

#include "datatypes/cframe_math.h"
#include "engine/services/gui_internal.h"
#include "engine/services/physics_api.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>

namespace rbx::services {

struct Key {
    double time = 0;
    CFrame frame;
    int style = 0, direction = 0;
};
using JointName = std::pair<std::string, std::string>;
struct Poses {
    std::map<JointName, std::vector<Key>> joints;
};

namespace {

constexpr size_t kMostPoses = 100'000, kMostJoints = 10'000, kMostWork = 20'000;

struct Joint {
    std::weak_ptr<Instance> joint;
    JointName name;
};
struct Rig {
    std::vector<Joint> joints;
    double looked = -1;
    std::map<uint64_t, std::weak_ptr<Instance>> moved;
};

Rig& rigOf(Env& env, const InstanceRef& owner) {
    Rig& rig = stateOf<Rig>(owner);
    const double now = env.scheduler->time();
    if (rig.looked >= 0 && now - rig.looked < 0.1)
        return rig;
    rig.looked = now;
    rig.joints.clear();
    InstanceRef model = owner->parent.lock();
    if (model && (model->isA("Humanoid") || model->isA("AnimationController")))
        model = model->parent.lock();
    if (!model)
        return rig;
    std::vector<InstanceRef> below;
    model->collectDescendants(below);
    for (const InstanceRef& each : below) {
        std::pair<InstanceRef, InstanceRef> ends;
        if (each->isA("Motor6D") || each->isA("AnimationConstraint"))
            ends = jointEnds(*each);
        else if (each->isA("Bone"))
            ends = {each->parent.lock(), each};
        if (ends.first && ends.second && rig.joints.size() < kMostJoints)
            rig.joints.push_back({each, {ends.first->name, ends.second->name}});
    }
    return rig;
}

// by Prostone
double eased(double t, int style, int direction) {
    constexpr int kLikeTween[] = {0, 0, 7, 10, 6, 10};
    if (style == 1)
        return 0;
    return gui::easeAlpha(t, style >= 0 && style < 6 ? kLikeTween[style] : 0, direction);
}

CFrame at(const std::vector<Key>& keys, double time) {
    const auto next = std::upper_bound(keys.begin(), keys.end(), time, [](double t, const Key& key) { return t < key.time; });
    if (next == keys.begin())
        return keys.front().frame;
    const Key& from = *std::prev(next);
    if (next == keys.end())
        return from.frame;
    return dt::math::lerp(from.frame, next->frame, float(eased((time - from.time) / (next->time - from.time), from.style, from.direction)));
}

struct Share {
    int rank = 0;
    double weight = 0;
    CFrame frame;
};

CFrame blended(std::vector<Share>& shares) {
    std::stable_sort(shares.begin(), shares.end(), [](const Share& a, const Share& b) { return a.rank > b.rank; });
    CFrame out;
    double given = 0;
    const auto mix = [&](const CFrame& frame, double weight) {
        given += weight;
        out = given > weight ? dt::math::lerp(out, frame, float(weight / given)) : frame;
    };
    for (size_t i = 0, end = 0; i < shares.size() && given < 1 - 1e-6; i = end) {
        double all = 0;
        for (end = i; end < shares.size() && shares[end].rank == shares[i].rank; ++end)
            all += shares[end].weight;
        const double left = 1 - given;
        for (size_t k = i; k < end && all > 0; ++k)
            if (shares[k].weight > 0)
                mix(shares[k].frame, shares[k].weight / all * std::min(1.0, all) * left);
    }
    if (given < 1 - 1e-6)
        mix(CFrame{}, 1 - given);
    return out;
}

// made by Prostone - leakd.fr
void setTransform(lua_State* L, const InstanceRef& joint, const CFrame& frame) {
    if (storeProperty(L, joint, "Transform", frame))
        jointPosed(L, joint);
}

}

PosesRef posesOf(const Instance& clip) {
    auto out = std::make_shared<Poses>();
    size_t left = kMostPoses;
    for (const InstanceRef& keyframe : clip.children) {
        if (!keyframe->isA("Keyframe"))
            continue;
        const double time = number(*keyframe, "Time");
        std::vector<std::pair<InstanceRef, std::string>> open;
        for (const InstanceRef& pose : keyframe->children)
            if (pose->isA("Pose"))
                open.emplace_back(pose, std::string());
        while (!open.empty() && left > 0) {
            const auto [pose, above] = std::move(open.back());
            open.pop_back();
            --left;
            if (!above.empty() && number(*pose, "Weight") > 0)
                out->joints[{above, pose->name}].push_back(
                    {time, cframeOf(*pose, "CFrame"), enumNumber(*pose, "EasingStyle"), enumNumber(*pose, "EasingDirection")});
            for (const InstanceRef& below : pose->children)
                if (below->isA("Pose"))
                    open.emplace_back(below, pose->name);
        }
    }
    for (auto& [_, keys] : out->joints)
        std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
    return out->joints.empty() ? nullptr : out;
}

bool hasJoints(Env& env, const InstanceRef& owner) { return !rigOf(env, owner).joints.empty(); }

void poseJoints(lua_State* L, const InstanceRef& owner, const std::vector<Posed>& tracks) {
    Rig& rig = rigOf(envOf(L), owner);
    std::map<uint64_t, std::weak_ptr<Instance>> before;
    before.swap(rig.moved);
    size_t work = 0;
    for (const Joint& each : rig.joints) {
        const InstanceRef joint = each.joint.lock();
        if (!joint || tracks.empty() || (work += tracks.size()) > kMostWork)
            break;
        std::vector<Share> shares;
        for (const Posed& track : tracks)
            if (const auto keys = track.poses->joints.find(each.name); keys != track.poses->joints.end() && track.weight > 0)
                shares.push_back({track.priority == 1000 ? -1 : track.priority, track.weight, at(keys->second, track.time)});
        if (shares.empty())
            continue;
        setTransform(L, joint, blended(shares));
        rig.moved[joint->id] = joint;
    }
    for (const auto& [id, weak] : before)
        if (const InstanceRef joint = weak.lock(); joint && !rig.moved.count(id))
            setTransform(L, joint, {});
}

// LeakD Env Logger
}
