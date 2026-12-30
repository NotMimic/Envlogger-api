// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/services/common.h"

#include <memory>
#include <vector>

namespace rbx::services {

struct Poses;
using PosesRef = std::shared_ptr<const Poses>;
PosesRef posesOf(const Instance& clip);

struct Posed {
    PosesRef poses;
    double time = 0, weight = 0;
    int priority = 0;
};
bool hasJoints(Env& env, const InstanceRef& owner);
void poseJoints(lua_State* L, const InstanceRef& owner, const std::vector<Posed>& tracks);

}
