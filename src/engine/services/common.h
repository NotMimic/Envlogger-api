// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "datatypes/cframe_math.h"
#include "datatypes/datatypes.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"
#include "engine/signal.h"

#include "lua.h"
#include "lualib.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rbx::services {

void openInstanceMethods(Env& env);
void openParts(Env& env);
void openPlayers(Env& env);
void openTracks(Env& env);
void openEvents(Env& env);
void openRuntime(Env& env);
void openTween(Env& env);
void openWeb(Env& env);
void openInput(Env& env);
void openWorld(Env& env);
void openPath2D();
void openCurves();
void openAudioGraph();
void openLocalization();
void openAccount(Env& env);
void openSocial();
void openPlatform();
void openLogger();
void openCollections(Env& env);
void openDevice();
void openCatalog();
void openMedia(Env& env);
void openNoise();
void openPropertyRules();
void openAxes();
void openPrompts();
void openCoreSignals();

// leakd.fr
[[noreturn]] void missingArgument(lua_State* L, int idx);
[[noreturn]] void castError(lua_State* L, int idx, const char* to);
std::string castName(lua_State* L, int idx);
InstanceRef self(lua_State* L);
std::string checkString(lua_State* L, int idx);
double checkNumber(lua_State* L, int idx, const char* type = "float");
double optNumber(lua_State* L, int idx, double fallback, const char* type = "float");
bool optBool(lua_State* L, int idx, bool fallback = false);
InstanceRef checkObject(lua_State* L, int idx);
InstanceRef checkClass(lua_State* L, int idx, const char* className);
const api::EnumItem* checkEnum(lua_State* L, int idx, const char* enumName);
Vector3 checkVector(lua_State* L, int idx);
CFrame checkCFrame(lua_State* L, int idx);
void checkFunction(lua_State* L, int idx);
void checkYieldable(lua_State* L);

Variant enumValue(const char* enumName, const char* item);
double number(const Instance& inst, const char* name);
std::string text(const Instance& inst, const char* name);
bool flag(const Instance& inst, const char* name);
void pushCopy(lua_State* L, int idx, int depth = 0);
InstanceRef link(const Instance& inst, const char* name);
Vector3 vectorOf(const Instance& inst, const char* name);
CFrame cframeOf(const Instance& inst, const char* name);
int enumNumber(const Instance& inst, const char* name);

InstanceRef make(Env& env, const InstanceRef& parent, const char* className, const char* name = nullptr);
void pushInstances(lua_State* L, const std::vector<InstanceRef>& list);
InstanceRef localPlayer(Env& env);
InstanceRef character(Env& env);
void destroy(lua_State* L, const InstanceRef& inst);
InstanceRef cloneTree(lua_State* L, const InstanceRef& source);
InstanceRef copyAlone(lua_State* L, const Instance& source);

template <class T>
inline char stateTag = 0;
template <class T>
T& stateOf(const InstanceRef& inst) {
    if (!inst->state) {
        inst->state = std::make_shared<T>();
        inst->stateTag = &stateTag<T>;
    } else if (inst->stateTag && inst->stateTag != &stateTag<T>) {
        for (const auto& [tag, state] : inst->otherStates)
            if (tag == &stateTag<T>)
                return *static_cast<T*>(state.get());
        inst->otherStates.emplace_back(&stateTag<T>, std::make_shared<T>());
        return *static_cast<T*>(inst->otherStates.back().second.get());
    }
    return *static_cast<T*>(inst->state.get());
}

// by Prostone
using StateCopy = std::shared_ptr<void> (*)(const Instance& source);
void registerStateCopy(const char* className, StateCopy copy);
template <class T>
std::shared_ptr<void> copyState(const Instance& source) {
    const bool own = source.state && (!source.stateTag || source.stateTag == &stateTag<T>);
    return own ? std::make_shared<T>(*static_cast<const T*>(source.state.get())) : nullptr;
}

void audioMoved(lua_State* L, const std::vector<InstanceRef>& subtree);

void promptsMoved(Env& env, const std::vector<InstanceRef>& subtree);
void promptsBuilt(Env& env);
void promptKey(lua_State* L, const std::string& key, bool down);

using PutInGame = std::function<void(const InstanceRef& object, const InstanceRef& parent)>;
int pushEventSample(lua_State* co, const Signal& signal, const PutInGame& put);
InstanceRef playerMouse(Env& env);

void cameraMoved(lua_State* L, const std::vector<InstanceRef>& subtree);

void pathMoved(lua_State* L, const InstanceRef& moved);

void fire(lua_State* L, const InstanceRef& inst, const char* event, const std::vector<Variant>& args = {});
void fireChanged(lua_State* L, const InstanceRef& inst, const char* property);
void tagSignal(lua_State* L, const InstanceRef& inst, const std::string& tag, bool added);
void warnOutput(lua_State* L, const std::string& message);
ConnectionRef connectFunction(lua_State* L, const SignalRef& signal, int idx);
void logConnection(lua_State* L, uint32_t callbackId, int given);
void runCallback(lua_State* L, lua_State* co, uint32_t callbackId);
void loggedRun(lua_State* L, uint32_t callbackId, int count, const std::function<void()>& call);

void keepValue(lua_State* L, const InstanceRef& inst, const std::string& name, int idx);

void keepConstructor(Env& env, const void* key, const char* library, const char* name);
void pushKept(lua_State* L, const void* key);

bool contextAction(lua_State* L, const InstanceRef& input);
void actionsMoved(lua_State* L, const std::vector<InstanceRef>& subtree);

int yieldWith(lua_State* L, double seconds, int nresults);
int finishYield(lua_State* L, int status);
void delayCall(Env& env, double seconds, lua_CFunction fn, int nup);
void deferCall(Env& env, lua_CFunction fn, int nup);

void buildTree(Env& env, const InstanceRef& parent, std::string_view tree);
extern const char kPlayerScripts[], kTextChat[], kLighting[], kStats[], kRobloxReplicatedStorage[], kCoreGui[], kCharacter[];
struct ServiceContent {
    const char* className;
    const char* tree;
};
extern const ServiceContent kServiceContents[];

// made by Prostone - leakd.fr
CFrame partCFrame(const Instance& part);
CFrame worldPivot(const InstanceRef& object);
std::vector<std::pair<InstanceRef, float>> partsWithin(Env& env, const Vector3& point, float radius);
void explosionsMoved(lua_State* L, const std::vector<InstanceRef>& subtree);
Vector3 partSize(const Instance& part);
Vector3 extentsOf(const Instance& part);
inline constexpr float kFrameError = 1e-5f;
CFrame straightened(const CFrame& cf, float error);
dt::math::Mat fromAxes(const Vector3& x, const Vector3& y);
bool turnAxis(dt::math::Mat& frame, const Vector3& to);
bool turnSecondaryAxis(dt::math::Mat& frame, const Vector3& to);
bool isDirection(const Vector3& v, float least = 0);
Vector3 frameDegrees(const dt::math::Mat& frame, int order);
dt::math::Mat frameFromDegrees(const Vector3& degrees, int order);
std::optional<Vector3> dragAxisOf(const Instance& inst, std::string_view name);
CFrame transformedBone(const Instance& bone);
CFrame transformedBoneWorld(const Instance& bone);
void storeCFrame(lua_State* L, const InstanceRef& part, const CFrame& cf, bool quiet = false);
void movePart(lua_State* L, const InstanceRef& part, const CFrame& cframe);
Variant readProperty(const InstanceRef& inst, const std::string& name);
void writeProperty(lua_State* L, const InstanceRef& inst, const std::string& name, const Variant& value);
std::optional<Variant> viewValue(const Instance& inst, std::string_view name);

void openPhysics(Env& env);
std::vector<InstanceRef> partsUnder(const InstanceRef& root);
std::vector<InstanceRef> partsOf(const InstanceRef& world);
bool partOf(const Instance& part, const Instance* world);
InstanceRef characterOf(const InstanceRef& inst);
PhysicalProperties physicalOf(const Instance& part);
double partMass(const Instance& part);
std::vector<InstanceRef> assemblyOf(Env& env, const InstanceRef& part);
std::vector<InstanceRef> jointedTo(Env& env, const InstanceRef& part);
InstanceRef assemblyRoot(Env& env, const InstanceRef& part);
double assemblyMass(Env& env, const InstanceRef& part);
Vector3 assemblyCentre(Env& env, const InstanceRef& part);
std::vector<InstanceRef> jointsOf(Env& env, const InstanceRef& part);
std::pair<InstanceRef, InstanceRef> jointEnds(const Instance& joint);
void jointsMoved(lua_State* L, const std::vector<InstanceRef>& subtree);

InstanceRef buildCharacter(Env& env, const InstanceRef& player, const InstanceRef& workspace);
InstanceRef textSourceOf(Env& env, const InstanceRef& channel, const InstanceRef& player);
InstanceRef buildDescriptionRig(Env& env, bool r15);

}

// LeakD Env Logger
