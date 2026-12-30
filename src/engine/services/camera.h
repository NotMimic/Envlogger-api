// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/services/common.h"

namespace rbx::services {

void openCamera();

float fieldRadians(const Instance& camera);
std::vector<InstanceRef> instanceList(lua_State* L, int idx);
Vector3 inWindow(Env& env, const Vector3& point);
Ray windowRay(Env& env, float x, float y);
struct Seen {
    InstanceRef part;
    Vector3 position, normal;
};
Seen firstSeen(Env& env, const Vector3& origin, const Vector3& along, const std::vector<InstanceRef>& ignored);
bool rayPart(const InstanceRef& part, const Vector3& origin, const Vector3& direction, float& t, Vector3& normal);

}
