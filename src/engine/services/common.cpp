// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include "datatypes/internal.h"
#include "engine/binding.h"
#include "engine/signal.h"

#include "lobject.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace rbx::services {

void openCoreMethods();
void openDocumentedRequests();

void missingArgument(lua_State* L, int idx) {
    raiseError(L, "Argument " + std::to_string(idx) + " missing or nil");
}

std::string castName(lua_State* L, int idx) {
    return dt::castName(L, idx);
}

void castError(lua_State* L, int idx, const char* to) {
    raiseError(L, "Unable to cast " + castName(L, idx) + " to " + to);
}

InstanceRef self(lua_State* L) {
    return toInstance(L, 1);
}

std::string checkString(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    return dt::variantText(L, idx);
}

double checkNumber(lua_State* L, int idx, const char* type) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    int ok = 0;
    double v = lua_tonumberx(L, idx, &ok);
    if (ok)
        return v;
    if (lua_isboolean(L, idx))
        return lua_toboolean(L, idx);
    castError(L, idx, type);
}

// by LeakD - leakd.fr
double optNumber(lua_State* L, int idx, double fallback, const char* type) {
    return lua_isnoneornil(L, idx) ? fallback : checkNumber(L, idx, type);
}

bool optBool(lua_State* L, int idx, bool fallback) {
    if (lua_isnoneornil(L, idx))
        return fallback;
    if (lua_type(L, idx) != LUA_TBOOLEAN && lua_type(L, idx) != LUA_TNUMBER)
        castError(L, idx, "bool");
    return lua_type(L, idx) == LUA_TBOOLEAN ? lua_toboolean(L, idx) != 0 : lua_tonumber(L, idx) != 0;
}

InstanceRef checkObject(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    InstanceRef inst = toInstance(L, idx);
    if (!inst)
        raiseError(L, "Unable to cast value to Object");
    return inst;
}

InstanceRef checkClass(lua_State* L, int idx, const char* className) {
    InstanceRef inst = checkObject(L, idx);
    if (!inst->isA(className))
        raiseError(L, "Unable to cast value to Object");
    return inst;
}

const api::EnumItem* checkEnum(lua_State* L, int idx, const char* enumName) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    std::optional<Variant> v = dt::convert(L, idx, api::ValueType{api::TypeCategory::Enum, enumName});
    if (v)
        if (const EnumValue* e = std::get_if<EnumValue>(&*v))
            return e->item;
    castError(L, idx, enumName);
}

Vector3 checkVector(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    if (const float* v = lua_tovector(L, idx))
        return {v[0], v[1], v[2]};
    castError(L, idx, "Vector3");
}

// leakd.fr
CFrame checkCFrame(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    std::optional<Variant> v = dt::toVariant(L, idx);
    if (v)
        if (const CFrame* cf = std::get_if<CFrame>(&*v))
            return *cf;
    castError(L, idx, "CoordinateFrame");
}

void checkFunction(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    if (!lua_isfunction(L, idx))
        castError(L, idx, "Function");
}

void checkYieldable(lua_State* L) {
    if (!lua_isyieldable(L))
        raiseError(L, "attempt to yield across metamethod/C-call boundary");
}

Variant enumValue(const char* enumName, const char* item) {
    const api::Enum* e = api::findEnum(enumName);
    const api::EnumItem* i = e ? e->byName(item) : nullptr;
    return i ? Variant(EnumValue{e, i}) : Variant{};
}

namespace {
template <class T>
T propertyAs(const Instance& inst, const char* name) {
    if (const Variant* held = heldProperty(inst, name)) {
        const T* p = std::get_if<T>(held);
        return p ? *p : T{};
    }
    Variant v = getProperty(inst, name);
    const T* p = std::get_if<T>(&v);
    return p ? *p : T{};
}
}

double number(const Instance& inst, const char* name) { return propertyAs<double>(inst, name); }
std::string text(const Instance& inst, const char* name) { return propertyAs<std::string>(inst, name); }
bool flag(const Instance& inst, const char* name) { return propertyAs<bool>(inst, name); }
InstanceRef link(const Instance& inst, const char* name) { return propertyAs<InstanceRef>(inst, name); }
Vector3 vectorOf(const Instance& inst, const char* name) { return propertyAs<Vector3>(inst, name); }
CFrame cframeOf(const Instance& inst, const char* name) { return propertyAs<CFrame>(inst, name); }

// by Prostone
void pushCopy(lua_State* L, int idx, int depth) {
    idx = lua_absindex(L, idx);
    if (!lua_istable(L, idx) || depth > 100) {
        lua_pushvalue(L, idx);
        return;
    }
    lua_rawcheckstack(L, 6);
    lua_newtable(L);
    for (int i = 0; (i = lua_rawiter(L, idx, i)) >= 0;) {
        pushCopy(L, -1, depth + 1);
        lua_remove(L, -2);
        lua_rawset(L, -3);
    }
}

int enumNumber(const Instance& inst, const char* name) {
    EnumValue e = propertyAs<EnumValue>(inst, name);
    return e.item ? e.item->value : -1;
}

InstanceRef make(Env& env, const InstanceRef& parent, const char* className, const char* name) {
    InstanceRef inst = createInstance(env, className);
    if (!inst)
        return nullptr;
    inst->builtIn = true;
    if (name)
        inst->name = name;
    if (parent)
        setParent(nullptr, inst, parent);
    return inst;
}

void pushInstances(lua_State* L, const std::vector<InstanceRef>& list) {
    lua_createtable(L, int(std::min<size_t>(list.size(), 1u << 20)), 0);
    int i = 0;
    for (const InstanceRef& inst : list) {
        pushInstance(L, inst);
        lua_rawseti(L, -2, ++i);
    }
}

InstanceRef localPlayer(Env& env) {
    InstanceRef players = getService(env, "Players");
    return players ? link(*players, "LocalPlayer") : nullptr;
}

// made by Prostone - leakd.fr
InstanceRef character(Env& env) {
    InstanceRef player = localPlayer(env);
    return player ? link(*player, "Character") : nullptr;
}

void destroy(lua_State* L, const InstanceRef& inst) {
    destroyInstance(L, inst);
}

namespace {
std::unordered_map<std::string, StateCopy>& stateCopies() {
    static std::unordered_map<std::string, StateCopy> registry;
    return registry;
}
}

void registerStateCopy(const char* className, StateCopy copy) {
    stateCopies()[className] = copy;
}

static bool copied(const Instance& inst) {
    if (!inst.archivable)
        return false;
    if ((inst.cls->flags & api::kClassNotReplicated) && !inst.isA("Camera"))
        return false;
    const InstanceRef parent = inst.parent.lock();
    return !(inst.builtIn && parent && !parent->builtIn && inst.isA("Animator") && parent->isA("AnimationController"));
}

InstanceRef copyAlone(lua_State* L, const Instance& source) {
    Env& env = envOf(L);
    if (!fitsMemory(L, env, 512 + source.held))
        raiseError(L, "not enough memory");
    InstanceRef copy = createInstance(env, source.cls->name);
    holds(env, *copy, 0, source.held);
    copy->name = source.name;
    copy->archivable = source.archivable;
    copy->guard = source.guard;
    copy->properties = source.properties;
    if (source.isA("Bone"))
        copy->properties.erase("Transform");
    copy->attributes = source.attributes;
    copy->tags = source.tags;
    copy->standIn = copyStandIn(source.standIn);
    if (auto it = stateCopies().find(source.cls->name); it != stateCopies().end()) {
        copy->state = it->second(source);
        copy->stateTag = source.stateTag;
    }
    return copy;
}

// LeakD Env Logger
InstanceRef cloneTree(lua_State* L, const InstanceRef& source) {
    if (!copied(*source))
        return nullptr;
    std::unordered_map<const Instance*, InstanceRef> copies;
    std::vector<std::pair<InstanceRef, InstanceRef>> pending{{source, nullptr}};
    InstanceRef root;
    for (size_t i = 0; i < pending.size(); ++i) {
        auto [original, parent] = pending[i];
        InstanceRef copy = copyAlone(L, *original);
        if (parent)
            setParent(nullptr, copy, parent);
        else
            root = copy;
        copies[original.get()] = copy;
        for (const InstanceRef& child : original->children)
            if (copied(*child) && !child->isA("TouchTransmitter"))
                pending.emplace_back(child, copy);
    }
    for (auto& [original, copy] : copies)
        copy->properties.change([&](const std::string&, Variant& value) {
            if (InstanceRef* ref = std::get_if<InstanceRef>(&value)) {
                auto it = copies.find(ref->get());
                if (it != copies.end())
                    *ref = it->second;
            }
        });
    for (auto& [original, copy] : copies)
        for (auto& [_, value] : copy->attributes)
            if (InstanceHandle* handle = std::get_if<InstanceHandle>(&value))
                if (auto it = copies.find(handle->instance.lock().get()); it != copies.end())
                    *handle = handleTo(it->second);
    std::vector<InstanceRef> cloned;
    for (auto& [original, parent] : pending)
        cloned.push_back(copies[original.get()]);
    audioMoved(L, cloned);
    return root;
}

void fire(lua_State* L, const InstanceRef& inst, const char* event, const std::vector<Variant>& args) {
    auto it = inst->signals.find(event);
    if (it != inst->signals.end() && it->second->hasListeners())
        it->second->fireValues(L, args);
}

void fireChanged(lua_State* L, const InstanceRef& inst, const char* property) {
    if (!inst->isA("ValueBase"))
        fire(L, inst, "Changed", {std::string(property)});
    fire(L, inst, (std::string("Changed:") + property).c_str());
}

// by LeakD
void tagSignal(lua_State* L, const InstanceRef& inst, const std::string& tag, bool added) {
    InstanceRef collection = envOf(L).game->findFirstChildOfClass("CollectionService");
    if (!collection)
        return;
    fire(L, collection, ((added ? "Added:" : "Removed:") + tag).c_str(), {inst});
}

void warnOutput(lua_State* L, const std::string& message) {
    log::Event e;
    e.kind = log::Kind::Output;
    e.seq = envOf(L).nextSeq++;
    e.target = "warn";
    e.message = message;
    logEvent(L, std::move(e));
    logMessage(L, message, 2);
}

void logMessageLater(lua_State* L, const std::string& message, int messageType);

void warnLogService(lua_State* L, const std::string& message) {
    log::Event e;
    e.kind = log::Kind::Output;
    e.seq = envOf(L).nextSeq++;
    e.target = "warn";
    e.message = message;
    if (envOf(L).config.context == "executor")
        e.member = "LogService";
    logEvent(L, std::move(e));
    logMessageLater(L, message, 2);
}

void logConnection(lua_State* L, uint32_t callbackId, int given) {
    Env& env = envOf(L);
    const ApiDesc* desc = threadInfo(L).current;
    if (!desc || !env.log.enabled || threadInfo(L).internal)
        return;
    const char* method = desc->debugName;
    suppressCallLog(L);
    log::Event e;
    e.kind = log::Kind::Connect;
    e.seq = env.nextSeq++;
    e.callbackId = callbackId;
    e.receiver = log::capture(L, 1);
    e.member = method;
    e.target = e.receiver.text + ":" + method;
    for (int i = 2; i <= given; ++i)
        e.args.push_back(log::capture(L, i));
    if (lua_gettop(L) > given)
        e.results.push_back(log::capture(L, -1));
    logEvent(L, std::move(e));
}

// Discord: prostone_hel - leakd.fr
namespace {
void tellRun(lua_State* L, uint32_t callbackId, bool begins, int count = 0) {
    log::Event e;
    e.kind = begins ? log::Kind::Enter : log::Kind::Leave;
    e.callbackId = callbackId;
    for (int i = lua_gettop(L) - count + 1; i <= lua_gettop(L); ++i)
        e.args.push_back(log::capture(L, i));
    logEvent(L, std::move(e));
}
}

void runCallback(lua_State* L, lua_State* co, uint32_t callbackId) {
    const int count = lua_gettop(co) - 1;
    threadInfo(co).scope = callbackId;
    tellRun(co, callbackId, true, count);
    envOf(L).scheduler->resume(co, L, count);
    tellRun(co, callbackId, false);
}

void loggedRun(lua_State* L, uint32_t callbackId, int count, const std::function<void()>& call) {
    const uint32_t before = std::exchange(threadInfo(L).scope, callbackId);
    tellRun(L, callbackId, true, count);
    const auto over = [&] {
        tellRun(L, callbackId, false);
        threadInfo(L).scope = before;
    };
    try {
        call();
    } catch (...) {
        over();
        throw;
    }
    over();
}

ConnectionRef connectFunction(lua_State* L, const SignalRef& signal, int idx) {
    Env& env = envOf(L);
    const int given = lua_gettop(L);
    if (signal->connections.size() >= 10'000)
        raiseError(L, "not enough memory");
    auto c = std::make_shared<Connection>();
    c->signal = signal;
    c->id = env.nextCallbackId++;
    c->hold(L, idx);
    signal->connections.push_back(c);
    env.connectedSignals.push_back(signal);
    pushConnection(L, c);
    logConnection(L, c->id, given);
    return c;
}

// by LeakD - leakd.fr
void keepValue(lua_State* L, const InstanceRef& inst, const std::string& name, int idx) {
    auto it = inst->callbacks.find(name);
    if (it != inst->callbacks.end()) {
        lua_unref(L, it->second);
        inst->callbacks.erase(it);
    }
    if (!lua_isnil(L, idx))
        inst->callbacks[name] = lua_ref(L, idx);
}

static void copyFunction(lua_State* L) {
    if (!lua_iscfunction(L, -1))
        return;
    const Closure* source = static_cast<const Closure*>(lua_topointer(L, -1));
    const int function = lua_gettop(L);
    lua_rawcheckstack(L, source->nupvalues + 1);
    for (int i = 1; i <= source->nupvalues; ++i)
        lua_getupvalue(L, function, i);
    lua_pushcclosurek(L, source->c.f, source->c.debugname ? getstr(source->c.debugname) : nullptr, source->nupvalues, source->c.cont);
    lua_replace(L, function);
}

void keepConstructor(Env& env, const void* key, const char* library, const char* name) {
    lua_State* L = env.L;
    lua_getglobal(L, library);
    if (lua_istable(L, -1)) {
        lua_rawgetfield(L, -1, name);
        lua_remove(L, -2);
        copyFunction(L);
    }
    lua_rawsetp(L, LUA_REGISTRYINDEX, const_cast<void*>(key));
}

void pushKept(lua_State* L, const void* key) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, const_cast<void*>(key));
}

int yieldWith(lua_State* L, double seconds, int nresults) {
    checkYieldable(L);
    lua_pushinteger(L, nresults);
    return envOf(L).scheduler->yieldEngine(L, seconds);
}

int finishYield(lua_State* L, int) {
    lua_pop(L, 1);
    int n = lua_tointeger(L, -1);
    lua_pop(L, 1);
    return n;
}

// leakd.fr
namespace {

lua_State* callThread(Env& env, lua_CFunction fn, int nup) {
    lua_State* L = env.L;
    lua_setmemcat(L, kInternalMemcat);
    lua_State* co = lua_newthread(L);
    lua_insert(L, -(nup + 1));
    lua_pushcclosure(L, fn, "", nup);
    lua_xmove(L, co, 1);
    lua_setmemcat(L, 0);
    return co;
}

}

void delayCall(Env& env, double seconds, lua_CFunction fn, int nup) {
    env.scheduler->delay(seconds, callThread(env, fn, nup), 0);
    lua_pop(env.L, 1);
}

void deferCall(Env& env, lua_CFunction fn, int nup) {
    env.scheduler->defer(callThread(env, fn, nup), 0);
    lua_pop(env.L, 1);
}

}

namespace rbx {
namespace assets {
void openAssets();
}
void openServices(Env& env) {
    services::openInstanceMethods(env);
    services::openParts(env);
    services::openPlayers(env);
    services::openTracks(env);
    services::openEvents(env);
    services::openRuntime(env);
    services::openTween(env);
    services::openWeb(env);
    services::openInput(env);
    services::openWorld(env);
    services::openPath2D();
    services::openCurves();
    services::openAudioGraph();
    services::openLocalization();
    services::openAccount(env);
    services::openSocial();
    services::openPlatform();
    services::openLogger();
    services::openCollections(env);
    services::openDevice();
    services::openPrompts();
    services::openCoreSignals();
    services::openCatalog();
    services::openMedia(env);
    services::openNoise();
    services::openCoreMethods();
    services::openDocumentedRequests();
    services::openPropertyRules();
    assets::openAssets();
}
}

// by Prostone
