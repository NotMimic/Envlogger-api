// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct lua_State;
struct lua_Debug;
typedef int (*lua_CFunction)(lua_State* L);
struct Closure;
struct Proto;
union GCObject;

namespace rbx::exec::closures {

struct Hook {
    std::string label;
    std::string metamethod;
    const void* target = nullptr;
    int parameters = -1;
    const ApiDesc* api = nullptr;
    int functionRef = 0;
    bool ran = false;
    bool queued = false;
    std::set<std::string> seen;
    std::set<std::string> game;
};

struct Target {
    int ref = 0;
    int originalRef = 0;
    int firstRef = 0;
    bool installed = false;
    bool wasExecutor = false, wasNewC = false;
    bool isolated = false;
    bool byHand = false;
    uint32_t hook = 0;
};

// leakd.fr
struct Frame {
    uint32_t hook = 0;
    uint32_t scope = 0;
    int depth = 0;
    const ThreadInfo* info = nullptr;
    bool logCall = false;
    bool isolated = false;
    log::Event call;
    std::shared_ptr<GameHook> game;
};

struct State {
    std::unordered_map<const void*, Target> targets;
    std::unordered_map<uint32_t, Hook> hooks;
    std::unordered_map<lua_State*, std::vector<Frame>> frames;
    std::unordered_set<lua_State*> watched;
    uint64_t firstScriptInstance = 0;
    std::vector<uint32_t> pending;
    bool explorerAdded = false;
    uint64_t random = 0;
    size_t keptAlive = 0;
    bool metatableOpen = false;
    std::array<const void*, 3> metamethods{};
    std::shared_ptr<void> sources;
};

State& stateOf(lua_State* L);

bool restoreHook(lua_State* L, int functionIdx);

void readonlyChanged(lua_State* L, int idx, bool readonly);
bool runWritten(lua_State* L, int& results);

bool listedGameScript(lua_State* L, const InstanceRef& script);
bool pushGameGlobals(lua_State* L, const InstanceRef& script);
bool ranGameScript(lua_State* L, const InstanceRef& script);
lua_State* newGameCaller(lua_State* L);

enum class Mark { Executor, NewC, Foreign, Hidden, Protected, Cloned, Disowned };
void setMark(lua_State* L, Mark mark, int idx, bool on = true);
bool hasMark(lua_State* L, Mark mark, int idx);

const char* calledName(lua_State* L);
[[noreturn]] void argumentError(lua_State* L, int idx, const std::string& detail);
[[noreturn]] void expected(lua_State* L, int idx, const char* type);
void needType(lua_State* L, int idx, int luaType);
double needNumber(lua_State* L, int idx);
std::string needString(lua_State* L, int idx);

// by Prostone
Closure* closureAt(lua_State* L, int idx);
void pushCopy(lua_State* L, int idx, bool internal = false);
void pushClosureObject(lua_State* L, Closure* closure);
bool keepAlive(lua_State* L, int idx);

bool pushEntry(lua_State* L, int functionIdx);
void setEntry(lua_State* L, int functionIdx, int hookIdx, uint32_t id, int originalIdx, bool isolated);
void copyEntry(lua_State* L, int fromIdx, int toIdx);

void detachFrames(lua_State* L, int targetIdx);
void anchorProto(lua_State* L, int functionIdx);
void setProto(lua_State* L, Closure* closure, Proto* proto);

void pushForwarder(lua_State* L, int idx, const char* name);
std::string randomLetters(lua_State* L, int count);

Proto* makeStub(lua_State* L, const char* source, const std::vector<std::pair<const char*, int>>& constants, const Proto* like);

bool isGameClosure(lua_State* L, int idx);
bool isExecutorClosure(lua_State* L, int idx);
void markClone(lua_State* L, int from, int to);
int shownUpvalues(lua_State* L, int idx);

int nestedCall(lua_State* L, int nargs);

void pushNewCClosure(lua_State* L, int idx, const char* name);
bool pushWrapped(lua_State* L, int idx);
void stripPosition(lua_State* L);

constexpr int kStubId = 0x7fffff01;
bool isStub(const Closure* function);
Closure* stubCopy(const Closure* stub);
Closure* stubCode(const Closure* stub);

int rawLevel(lua_State* L, int level, bool skipHidden = false);
bool pushFrameFunction(lua_State* L, int level);
bool pushRawFrame(lua_State* L, int raw);
void functionInfo(lua_State* L, const char* what, lua_Debug* ar);
void watchFrames();
void hideFunction(lua_State* L, int idx, bool hidden);
extern lua_CFunction isolatedThreadBase;

bool isInternalObject(const GCObject* object);
struct GcPause {
    explicit GcPause(lua_State* L);
    ~GcPause();
    lua_State* L;
};
class UncountedCall {
public:
    explicit UncountedCall(lua_State* L);
    ~UncountedCall();
    UncountedCall(const UncountedCall&) = delete;
    UncountedCall& operator=(const UncountedCall&) = delete;

// made by Prostone - leakd.fr
private:
    lua_State* L_ = nullptr;
    bool base_ = false;
};
std::vector<GCObject*> liveObjects(lua_State* L, std::initializer_list<int> types);
void pushObject(lua_State* L, GCObject* object);

Closure* pushInspected(lua_State* L, int idx, bool allowC);
Closure* pushCode(lua_State* L, int idx);
bool pushUpvalue(lua_State* L, int idx, int n);
bool pushProxied(lua_State* L, int idx);
std::string dumpProto(const Proto* proto);
const std::string* sourceOfFunction(lua_State* L, const Closure* function, int& number);
std::string decompiled(lua_State* L, const std::string& source, int number);

std::string protoHash(lua_State* L, const Proto* proto);

}
