// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "datatypes/cframe_math.h"
#include "engine/services/common.h"

namespace rbx::services {

void openSimulation(Env& env);
void openPathfinding(Env& env);
void physicsChanged(lua_State* L, const InstanceRef& part);
void physicsHurried(Env& env, const InstanceRef& part);
void physicsImpulse(lua_State* L, const InstanceRef& part, const Vector3& linear, const Vector3& angular);
bool unstepped(Env& env, const InstanceRef& part);
bool unseen(Env& env, const InstanceRef& part);
void allSeen(Env& env);
void physicsPlaced(Env& env, const InstanceRef& part);
void walkTo(lua_State* L, const InstanceRef& humanoid, const Vector3& point, const InstanceRef& part = nullptr);
bool seatAtWork();
void leaveSeat(lua_State* L, const InstanceRef& humanoid);
Vector3 seenFrom(lua_State* L, const Vector3& direction);
void seatHumanoid(lua_State* L, const InstanceRef& seat, const InstanceRef& humanoid);

void rebaseJoints(lua_State* L, const InstanceRef& part);
void jointPosed(lua_State* L, const InstanceRef& joint);
void transformTaken(lua_State* L, const InstanceRef& joint);
bool motorTurned(lua_State* L, const InstanceRef& motor);
void jointsSettled(Env& env, const InstanceRef& part = nullptr);
void takenAlong(Env& env, const InstanceRef& part, const CFrame& from);
bool inWorld(const Instance& part);
Vector3 centroidOf(const Instance& part);
Vector3 centreFromRoot(Env& env, const InstanceRef& part);
dt::math::Mat ownInertia(const Instance& part, float mass);
dt::math::Mat movedInertia(const dt::math::Mat& own, const dt::math::Mat& r, const Vector3& offset, float mass);
dt::math::Mat assemblyInertia(Env& env, const InstanceRef& part);
dt::math::Mat inverseInertia(const dt::math::Mat& m);
void openConstraints();
bool holdsJoints(Env& env, const InstanceRef& part);

namespace geometry {
struct Surface;
}
InstanceRef terrainOf(Env& env);
uint64_t terrainRevision(const InstanceRef& terrain);
void terrainSurface(Env& env, const InstanceRef& terrain, const Vector3& low, const Vector3& high, std::vector<geometry::Surface>& out);
struct WaterBlock {
    Vector3 low, high;
};
void terrainWater(const InstanceRef& terrain, const Vector3& low, const Vector3& high, std::vector<WaterBlock>& out);
bool waterAt(const InstanceRef& terrain, const Vector3& point);
float waterDepth(const InstanceRef& terrain, float x, float z, float low, float high);

// Discord: prostone_hel - leakd.fr
std::string humanoidState(const InstanceRef& humanoid);
void setHumanoidState(lua_State* L, const InstanceRef& humanoid, const char* state);
std::string humanoidAsked(const InstanceRef& humanoid);
bool humanoidStateEnabled(const InstanceRef& humanoid, const char* state);
bool humanoidActs(lua_State* L, const InstanceRef& humanoid);
void breakBody(lua_State* L, const InstanceRef& model);

}
