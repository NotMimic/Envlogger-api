// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/datatypes.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/common.h"
#include "engine/suppose_parts.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>

namespace rbx::suppose {
namespace {

constexpr size_t kMaxNodes = 20'000;
constexpr size_t kMaxHandlers = 400;
constexpr int kMaxGiven = 6;

char kMetatable;
char kNodes;
char kChildren;
char kOwners;
char kModules;

struct Node {
    std::string name;
    std::string key;
    std::string member;
    std::weak_ptr<Instance> root;
    bool item = false;
};

struct Values {
    lua_State* main = nullptr;
    std::deque<Node> nodes;
    size_t handlers = 0;
};
thread_local Values gValues;

bool ready(lua_State* L) { return gValues.main && lua_mainthread(L) == gValues.main; }

// by LeakD
int nodeAt(lua_State* L, int idx) {
    if (!lua_istable(L, idx))
        return -1;
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kNodes);
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    const int number = lua_isnumber(L, -1) ? int(lua_tonumber(L, -1)) : -1;
    lua_pop(L, 2);
    return number >= 0 && size_t(number) < gValues.nodes.size() ? number : -1;
}

bool isIdentifier(std::string_view s) {
    return !s.empty() && !(s[0] >= '0' && s[0] <= '9') &&
           std::all_of(s.begin(), s.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

std::string memberName(const std::string& of, const std::string& key) {
    return isIdentifier(key) ? of + "." + key : of + "[\"" + key.substr(0, 60) + "\"]";
}

void setIn(lua_State* L, void* table, int idx) {
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, table);
    lua_pushvalue(L, idx);
    lua_pushvalue(L, -3);
    lua_rawset(L, -3);
    lua_pop(L, 2);
}

void pushFrom(lua_State* L, void* table, int idx) {
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, table);
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    lua_remove(L, -2);
}

void own(lua_State* L, const Node& node) {
    nameSupposed(L, node.name);
    ownString(L, node.name);
    ownString(L, node.member);
}

// Discord: prostone_hel - leakd.fr
bool pushTable(lua_State* L, Node node, int owner) {
    if (gValues.nodes.size() >= kMaxNodes) {
        lua_rawcheckstack(L, 1);
        lua_pushnil(L);
        return false;
    }
    owner = owner ? lua_absindex(L, owner) : 0;
    lua_rawcheckstack(L, 6);
    lua_newtable(L);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kMetatable);
    lua_setmetatable(L, -2);
    lua_pushnumber(L, double(gValues.nodes.size()));
    setIn(L, &kNodes, -2);
    if (owner) {
        lua_pushvalue(L, owner);
        setIn(L, &kOwners, -2);
    }
    own(L, node);
    gValues.nodes.push_back(std::move(node));
    return true;
}

int callFromFunction(lua_State* L);

bool pushFunction(lua_State* L, Node node, int owner) {
    const std::string name = isIdentifier(node.member) && node.member != "function" && node.member != "end" ? node.member : std::string("fn");
    InstanceRef root = node.root.lock();
    const std::string chunk = "=" + (root ? root->fullName() : std::string("ReplicatedStorage"));
    std::string error;
    owner = owner ? lua_absindex(L, owner) : 0;
    if (!pushTable(L, std::move(node), owner))
        return false;
    lua_rawcheckstack(L, 6);
    const int made = lua_gettop(L);
    if (!compileAndLoad(L, chunk, "local call = ...\nlocal function " + name + "(...)\n\treturn call(...)\nend\nreturn " + name, 0, error)) {
        lua_pop(L, 1);
        lua_pushnil(L);
        return false;
    }
    ownStrings(L, -1);
    lua_pushvalue(L, made);
    lua_pushcclosurek(L, callFromFunction, name == "fn" ? nullptr : "call", 1, services::finishYield);
    lua_call(L, 1, 1);
    lua_remove(L, made);
    return true;
}

// by LeakD - leakd.fr
bool isQuestion(std::string_view name) {
    for (std::string_view start : {"is", "has", "can", "should", "Is", "Has", "Can", "Should"})
        if (name.starts_with(start) && (name.size() == start.size() || std::isupper(static_cast<unsigned char>(name[start.size()])) || name[start.size()] == '_'))
            return true;
    return false;
}

std::string kindOf(const code::Use& use) {
    using W = code::Use::What;
    switch (use.what) {
    case W::Number: return use.beside.empty() ? "number" : use.beside;
    case W::String: return "string";
    case W::Boolean: return "boolean";
    case W::Function: return "function";
    case W::Table: return "list";
    default: return {};
    }
}

}

std::string kindNamed(std::string type) {
    if (type.ends_with('?'))
        type.pop_back();
    if (type == "float" || type == "int" || type == "double" || type == "int64")
        return "number";
    if (type == "bool")
        return "boolean";
    if (type == "CoordinateFrame")
        return "CFrame";
    if (type == "ContentId")
        return "string";
    static constexpr std::string_view kSame[] = {"number", "string", "boolean", "function", "Vector3", "Vector2", "CFrame", "Color3", "UDim2",
        "UDim", "BrickColor", "NumberRange", "NumberSequence", "ColorSequence", "Font", "TweenInfo", "Instance"};
    if (std::find(std::begin(kSame), std::end(kSame), type) != std::end(kSame) || api::findEnum(type))
        return type;
    if (const api::Class* cls = api::findClass(type); cls && !concreteClass(type).empty())
        return type;
    return {};
}

namespace {

Variant datatypeOf(const std::string& kind) {
    if (kind == "Vector3") return Vector3{};
    if (kind == "Vector2") return Vector2{};
    if (kind == "CFrame") return CFrame{};
    if (kind == "Color3") return Color3{1, 1, 1};
    if (kind == "UDim2") return UDim2{};
    if (kind == "UDim") return UDim{};
    if (kind == "BrickColor") return BrickColor{};
    if (kind == "NumberRange") return NumberRange{};
    if (kind == "NumberSequence") return NumberSequence{{{0, 1, 0}, {1, 1, 0}}};
    if (kind == "ColorSequence") return ColorSequence{{{0, {1, 1, 1}}, {1, {1, 1, 1}}}};
    if (kind == "Font") return Font{};
    if (kind == "TweenInfo") return TweenInfo{};
    if (const api::Enum* e = api::findEnum(kind); e && e->itemCount)
        return EnumValue{e, &e->items[0]};
    return {};
}

// leakd.fr
void pushKind(lua_State* L, Node node, const std::string& kind, int owner) {
    lua_rawcheckstack(L, 4);
    if (kind == "number") {
        lua_pushnumber(L, 1);
        gaveScalar(L, node.key, "number");
    } else if (kind == "string") {
        ownString(L, node.member);
        lua_pushlstring(L, node.member.data(), node.member.size());
        gaveScalar(L, node.key, "string");
    } else if (kind == "boolean" || kind == "false") {
        lua_pushboolean(L, kind == "boolean");
        gaveScalar(L, node.key, "boolean");
    } else if (kind == "nil")
        lua_pushnil(L);
    else if (kind == "function")
        pushFunction(L, std::move(node), owner);
    else if (kind == "list" && !node.item) {
        Node item = node;
        item.name += "[1]";
        item.key += "[1]";
        item.item = true;
        if (pushTable(L, std::move(node), owner)) {
            pushTable(L, std::move(item), -1);
            lua_rawseti(L, -2, 1);
        }
    } else if (Variant value = datatypeOf(kind); value.index()) {
        dt::push(L, value);
    } else if (InstanceRef root = node.root.lock(); root && !kind.empty() && api::findClass(kind)) {
        InstanceRef held = root->findFirstChild(node.member);
        if (!held)
            held = invent(L, root, node.member, concreteClass(kind), "the script gives " + node.name + " where a " + kind + " is wanted");
        if (held)
            pushInstance(L, held);
        else
            pushTable(L, std::move(node), owner);
    } else {
        pushTable(L, std::move(node), owner);
    }
}

std::string knownKind(lua_State* L, const std::string& key) {
    const World* world = worldOf(L);
    if (!world)
        return {};
    auto known = world->kinds.find(key);
    return known != world->kinds.end() ? known->second : std::string();
}

// by Prostone
void learn(lua_State* L, const std::string& key, const std::string& kind) {
    World* world = worldOf(L);
    if (!world || kind.empty() || world->kinds.size() > 20'000)
        return;
    std::string& known = world->kinds[key];
    if (known == kind)
        return;
    known = kind;
    ++world->version;
}

std::string decide(lua_State* L, const Node& node, const code::Use& use) {
    std::string kind = knownKind(L, node.key);
    if (kind.empty()) {
        kind = kindOf(use);
        if (kind.empty() && use.is(code::Use::What::Instance))
            kind = kindNamed(use.name);
        if (kind.empty() && isQuestion(node.member) && !use.is(code::Use::What::Called) && !use.is(code::Use::What::Method) &&
            !use.is(code::Use::What::Indexed))
            kind = "boolean";
        learn(L, node.key, kind);
    }
    if (kind != "false" && (use.tested || use.is(code::Use::What::Tested) || use.is(code::Use::What::Boolean) || kind == "boolean"))
        readMade(L, node.key, "other");
    return kind;
}

void logRead(lua_State* L, int table, const std::string& member) {
    Env& env = envOf(L);
    if (!env.log.enabled || !env.config.logReads || threadInfo(L).internal || threadInfo(L).game)
        return;
    Recording recording(env);
    log::Event e;
    e.kind = log::Kind::Get;
    e.seq = env.nextSeq++;
    e.receiver = log::capture(L, table);
    e.member = member;
    e.target = e.receiver.text + "." + member;
    e.results.push_back(log::capture(L, -1));
    e.supposed = true;
    logEvent(L, std::move(e));
}

int madeIndex(lua_State* L) {
    lua_settop(L, 2);
    const int at = ready(L) ? nodeAt(L, 1) : -1;
    if (at < 0) {
        lua_pushnil(L);
        return 1;
    }
    const code::Use use = code::ofResult(L);
    const bool called = use.is(code::Use::What::Called);
    pushFrom(L, &kChildren, 1);
    if (!lua_istable(L, 3)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, 3);
        setIn(L, &kChildren, 1);
    }
    lua_pushvalue(L, 2);
    lua_rawget(L, 3);
    const Node parent = gValues.nodes[size_t(at)];
    const bool number = lua_type(L, 2) == LUA_TNUMBER;
    if (lua_type(L, 2) != LUA_TSTRING && !number)
        return 1;
    size_t size = 0;
    lua_pushvalue(L, 2);
    const char* text = lua_tolstring(L, -1, &size);
    Node node;
    node.member = std::string(text, size);
    lua_pop(L, 1);
    node.root = parent.root;
    node.item = parent.item;
    node.name = number ? parent.name + "[" + node.member + "]" : memberName(parent.name, node.member);
    node.key = parent.key + node.name.substr(parent.name.size());
    const std::string known = knownKind(L, node.key);
    const bool madeBefore = !lua_isnil(L, 4);
    if (!madeBefore || (known.empty() && lua_istable(L, 4) && !kindOf(use).empty() && kindOf(use) != "list")) {
        lua_pop(L, 1);
        if (node.name.size() > 400) {
            lua_pushnil(L);
            return 1;
        }
        if (number && known.empty() && !(lua_tonumber(L, 2) == 1)) {
            readMade(L, node.key, "table");
            lua_pushnil(L);
        } else {
            const std::string kind = called ? known : decide(L, node, use);
            pushKind(L, node, kind, 1);
        }
        lua_pushvalue(L, 2);
        lua_pushvalue(L, 4);
        lua_rawset(L, 3);
    } else if (!called) {
        decide(L, node, use);
    }
    if (!called)
        logRead(L, 1, node.member);
    return 1;
}

// made by Prostone - leakd.fr
int madeNewIndex(lua_State* L) {
    lua_settop(L, 3);
    const int at = ready(L) ? nodeAt(L, 1) : -1;
    if (at >= 0 && envOf(L).log.enabled && !threadInfo(L).internal && lua_type(L, 2) == LUA_TSTRING) {
        Recording recording(envOf(L));
        log::Event e;
        e.kind = log::Kind::Set;
        e.seq = envOf(L).nextSeq++;
        e.receiver = log::capture(L, 1);
        e.member = lua_tostring(L, 2);
        e.target = e.receiver.text + "." + e.member;
        e.args.push_back(log::capture(L, 3));
        e.supposed = true;
        logEvent(L, std::move(e));
    }
    lua_rawset(L, 1);
    return 0;
}

int pushParameters(lua_State* co, int function, const Node& of) {
    function = lua_absindex(co, function);
    const int count = std::min(code::parameterCount(co, function), kMaxGiven);
    for (int i = 1; i <= count; ++i) {
        const code::Use use = code::ofParameter(co, function, i);
        Node node = of;
        node.member = "value" + std::to_string(i);
        node.name = of.name + "#" + std::to_string(i);
        node.key = of.key + "#" + std::to_string(i);
        const std::string kind = decide(co, node, use);
        pushKind(co, std::move(node), kind, 0);
    }
    return count;
}

struct Handler {
    int function = 0, thread = 0;
    uint32_t id = 0;
    Node of;
    bool ran = false;
};

lua_State* handlerThread(lua_State* L, const Handler& h) {
    lua_getref(L, h.thread);
    lua_State* parent = lua_tothread(L, -1);
    lua_State* co = lua_newthread(L);
    if (parent) {
        threadInfo(co).identity = threadInfo(parent).identity;
        threadInfo(co).script = threadInfo(parent).script;
    }
    threadInfo(co).scope = h.id;
    lua_getref(co, h.function);
    return co;
}

// LeakD Env Logger
void runSoon(lua_State* L, const std::shared_ptr<Handler>& h) {
    lua_State* co = handlerThread(L, *h);
    const int given = pushParameters(co, -1, h->of);
    h->ran = true;
    envOf(L).scheduler->deferHandler(co, given, h->id, {});
    lua_pop(L, 2);
}

void explore(Env& env, const std::shared_ptr<Handler>& h) {
    if (h->ran || env.expired())
        return;
    h->ran = true;
    lua_State* L = env.L;
    lua_State* co = handlerThread(L, *h);
    const int given = pushParameters(co, -1, h->of);
    log::Event enter;
    enter.kind = log::Kind::Enter;
    enter.callbackId = h->id;
    for (int i = lua_gettop(co) - given + 1; i <= lua_gettop(co); ++i)
        enter.args.push_back(log::capture(co, i));
    enter.target = h->of.name;
    logEvent(co, std::move(enter));
    env.scheduler->resume(co, L, given);
    log::Event leave;
    leave.kind = log::Kind::Leave;
    leave.callbackId = h->id;
    logEvent(co, std::move(leave));
    lua_pop(L, 2);
}

bool runsAtOnce(std::string_view name) {
    static constexpr std::string_view kNames[] = {"andThen", "AndThen", "Then", "next", "finally", "Finally", "tap", "OnStart", "OnReady", "OnLoaded",
        "Ready", "WhenReady", "WhenLoaded", "Spawn", "spawn", "Try", "try", "Run", "run", "Defer", "defer", "Call", "Promisify"};
    return std::find(std::begin(kNames), std::end(kNames), name) != std::end(kNames);
}

bool waits(std::string_view name) {
    return name == "wait" || name == "Wait" || name == "yield" || name == "Yield" || name == "await" || name == "Await" || name.starts_with("WaitFor") ||
           name.starts_with("waitFor") || name == "expect" || name == "awaitStatus";
}

bool makesNew(std::string_view name) {
    return name == "new" || name == "New" || name.starts_with("create") || name.starts_with("Create") || name == "clone" || name == "Clone" || name == "fromTable";
}

// by LeakD
int callMade(lua_State* L, int callee, int from) {
    Env& env = envOf(L);
    const int at = ready(L) ? nodeAt(L, callee) : -1;
    if (at < 0) {
        lua_pushnil(L);
        return 1;
    }
    const Node node = gValues.nodes[size_t(at)];
    const int top = lua_gettop(L);
    lua_rawcheckstack(L, 16);
    pushFrom(L, &kOwners, callee);
    const int owner = lua_gettop(L);
    const bool member = lua_istable(L, owner) && !node.member.empty();
    const bool method = member && top >= from && lua_rawequal(L, from, owner);
    const bool logged = env.log.enabled && !threadInfo(L).internal && !threadInfo(L).game;
    const int first = from + (method ? 1 : 0);
    const int wanted = code::resultsWanted(L);

    log::Event e;
    if (logged) {
        Recording recording(env);
        e.kind = log::Kind::Call;
        e.seq = env.nextSeq++;
        e.receiver = log::capture(L, member ? owner : callee);
        e.member = member ? node.member : std::string();
        e.target = member ? e.receiver.text + (method ? ":" : ".") + node.member : node.name;
        for (int i = first; i <= std::min(top, first + 31); ++i)
            e.args.push_back(log::capture(L, i));
        e.supposed = true;
    }

    std::string asked;
    if (first <= top && lua_type(L, first) == LUA_TSTRING && lua_objlen(L, first) <= 60)
        asked = "\"" + std::string(lua_tostring(L, first)) + "\"";
    Node result;
    result.root = node.root;
    result.item = node.item;
    result.name = node.name + "(" + asked + ")";
    result.key = node.key + "(" + asked + ")";
    result.member = asked.size() > 2 ? asked.substr(1, asked.size() - 2) : node.member;
    if (result.name.size() > 400) {
        lua_pushnil(L);
        return 1;
    }
    const code::Use use = code::ofResult(L);
    int count = wanted < 0 ? 1 : std::min(wanted, kMaxGiven);
    const int base = lua_gettop(L);
    if (count > 1 && (use.tested || use.is(code::Use::What::Tested) || use.is(code::Use::What::Unknown) || use.is(code::Use::What::Boolean))) {
        lua_pushboolean(L, true);
        for (int i = 2; i <= count; ++i) {
            Node more = result;
            more.name += "#" + std::to_string(i);
            more.key += "#" + std::to_string(i);
            const std::string known = knownKind(L, more.key);
            pushKind(L, std::move(more), known, 0);
        }
    } else if (count > 0) {
        const bool fresh = makesNew(node.member);
        ownString(L, result.name);
        lua_pushlstring(L, result.name.data(), result.name.size());
        const int name = lua_gettop(L);
        pushFrom(L, &kChildren, callee);
        if (!lua_istable(L, -1)) {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            setIn(L, &kChildren, callee);
        }
        const int kept = lua_gettop(L);
        lua_pushvalue(L, name);
        lua_rawget(L, kept);
        const std::string kind = decide(L, result, use);
        if (fresh || lua_isnil(L, -1) || (lua_istable(L, -1) && !kind.empty() && kind != "list")) {
            lua_pop(L, 1);
            pushKind(L, result, kind, 0);
            lua_pushvalue(L, name);
            lua_pushvalue(L, -2);
            lua_rawset(L, kept);
        }
        lua_replace(L, name);
        lua_settop(L, name);
        for (int i = 2; i <= count; ++i)
            lua_pushnil(L);
    }

// Discord: prostone_hel - leakd.fr
    std::shared_ptr<Handler> handler;
    for (int i = first; i <= top && !handler; ++i)
        if (lua_isfunction(L, i) && gValues.handlers < kMaxHandlers) {
            ++gValues.handlers;
            handler = std::make_shared<Handler>();
            handler->function = lua_ref(L, i);
            lua_pushthread(L);
            handler->thread = lua_ref(L, -1);
            lua_pop(L, 1);
            handler->id = env.nextCallbackId++;
            handler->of = result;
        }
    if (logged) {
        Recording recording(env);
        for (int i = base + 1; i <= base + count; ++i)
            e.results.push_back(log::capture(L, i));
        if (handler) {
            e.kind = log::Kind::Connect;
            e.callbackId = handler->id;
        }
        logEvent(L, std::move(e));
    }
    if (handler) {
        if (runsAtOnce(node.member))
            runSoon(L, handler);
        else
            env.explorations.push_back([handler](Env& env) { explore(env, handler); });
    }
    if (waits(node.member) && lua_isyieldable(L))
        return services::yieldWith(L, 1.0 / 60.0, count);
    return count;
}

int madeCall(lua_State* L) { return callMade(L, 1, 2); }

int callFromFunction(lua_State* L) {
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    return callMade(L, 1, 2);
}

void turnInto(lua_State* L, int idx, const std::string& kind) {
    const int at = nodeAt(L, idx);
    if (at < 0)
        return;
    const Node node = gValues.nodes[size_t(at)];
    learn(L, node.key, kind);
    idx = lua_absindex(L, idx);
    lua_rawcheckstack(L, 5);
    pushFrom(L, &kOwners, idx);
    const int owner = lua_gettop(L);
    pushKind(L, node, kind, 0);
    if (lua_istable(L, owner)) {
        pushFrom(L, &kChildren, owner);
        if (lua_istable(L, -1)) {
            lua_pushlstring(L, node.member.data(), node.member.size());
            lua_pushvalue(L, owner + 1);
            lua_rawset(L, -3);
        }
        lua_pop(L, 1);
    }
    lua_replace(L, idx);
    lua_settop(L, owner - 1);
}

// by LeakD - leakd.fr
enum Operation { Add, Sub, Mul, Div, Mod, Pow, Idiv, Unm };

template <Operation op>
int madeCompute(lua_State* L) {
    lua_settop(L, 2);
    constexpr bool kSum = op == Add || op == Sub;
    const std::string left = luaL_typename(L, 1), right = luaL_typename(L, 2);
    turnInto(L, 1, code::operandBeside(right, kSum));
    turnInto(L, 2, code::operandBeside(left, kSum));
    if (!lua_isnumber(L, 1) || (op != Unm && !lua_isnumber(L, 2))) {
        lua_pushvalue(L, lua_isnumber(L, 1) ? 2 : 1);
        return 1;
    }
    const double a = lua_tonumber(L, 1), b = lua_tonumber(L, 2);
    double r = 0;
    switch (op) {
    case Add: r = a + b; break;
    case Sub: r = a - b; break;
    case Mul: r = a * b; break;
    case Div: r = a / b; break;
    case Mod: r = a - std::floor(a / b) * b; break;
    case Pow: r = std::pow(a, b); break;
    case Idiv: r = std::floor(a / b); break;
    case Unm: r = -a; break;
    }
    lua_pushnumber(L, r);
    return 1;
}

int madeConcat(lua_State* L) {
    lua_settop(L, 2);
    turnInto(L, 1, "string");
    turnInto(L, 2, "string");
    size_t n = 0, m = 0;
    const char* a = luaL_tolstring(L, 1, &n);
    const char* b = luaL_tolstring(L, 2, &m);
    std::string both(a, n);
    both.append(b, m);
    lua_pushlstring(L, both.data(), both.size());
    return 1;
}

int madeLess(lua_State* L) {
    turnInto(L, 1, "number");
    turnInto(L, 2, "number");
    lua_pushboolean(L, false);
    return 1;
}

// leakd.fr
int madeNext(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 2);
    if (lua_next(L, 1))
        return 2;
    lua_pushnil(L);
    return 1;
}

int madeIter(lua_State* L) {
    lua_pushcfunction(L, madeNext, "next");
    lua_pushvalue(L, 1);
    lua_pushnil(L);
    return 3;
}

int madeToString(lua_State* L) {
    const int at = ready(L) ? nodeAt(L, 1) : -1;
    const std::string text = at < 0 ? std::string("table") : gValues.nodes[size_t(at)].member;
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

Node rootOf(const InstanceRef& module) {
    Path path;
    for (InstanceRef at = module; at && at->parent.lock(); at = at->parent.lock())
        path.insert(path.begin(), at->name);
    Node node;
    node.member = module->name;
    node.name = isIdentifier(module->name) ? module->name : "[\"" + module->name.substr(0, 60) + "\"]";
    node.key = keyOf(path) + "\x1e" + node.name;
    node.root = module;
    return node;
}

int pushWaited(lua_State* to, const SignalRef& signal, int count) {
    InstanceRef owner = signal->owner.lock();
    if (!owner)
        return 0;
    if (owner->isA("ValueBase") && signal->name == "Changed") {
        lua_rawcheckstack(to, 1);
        pushProperty(to, owner, "Value");
        return 1;
    }
    Node of = rootOf(owner);
    of.name += "." + signal->name;
    of.key += "." + signal->name;
    for (int i = 1; i <= count; ++i) {
        Node node = of;
        node.member = "value" + std::to_string(i);
        node.name += "#" + std::to_string(i);
        node.key += "#" + std::to_string(i);
        const std::string known = knownKind(to, node.key);
        pushKind(to, std::move(node), known, 0);
    }
    return count;
}

// by Prostone
int fireLater(lua_State* L) {
    SignalRef signal = toSignal(L, lua_upvalueindex(1));
    const int count = int(lua_tonumber(L, lua_upvalueindex(2)));
    if (signal)
        signal->fire(L, [&](lua_State* to) { return pushWaited(to, signal, count); });
    return 0;
}

}

void openValues(Env& env) {
    gValues = {};
    lua_State* L = env.L;
    gValues.main = lua_mainthread(L);
    const int top = lua_gettop(L);
    lua_rawcheckstack(L, 6);
    lua_setmemcat(L, kInternalMemcat);
    lua_newtable(L);
    auto put = [&](const char* name, lua_CFunction fn) {
        lua_pushcfunction(L, fn, nullptr);
        lua_setfield(L, -2, name);
    };
    put("__index", madeIndex);
    put("__newindex", madeNewIndex);
    lua_pushcclosurek(L, madeCall, nullptr, 0, services::finishYield);
    lua_setfield(L, -2, "__call");
    put("__add", madeCompute<Add>);
    put("__sub", madeCompute<Sub>);
    put("__mul", madeCompute<Mul>);
    put("__div", madeCompute<Div>);
    put("__mod", madeCompute<Mod>);
    put("__pow", madeCompute<Pow>);
    put("__idiv", madeCompute<Idiv>);
    put("__unm", madeCompute<Unm>);
    put("__concat", madeConcat);
    put("__lt", madeLess);
    put("__le", madeLess);
    put("__iter", madeIter);
    put("__tostring", madeToString);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kMetatable);
    for (void* key : {static_cast<void*>(&kNodes), static_cast<void*>(&kChildren), static_cast<void*>(&kOwners), static_cast<void*>(&kModules)}) {
        lua_newtable(L);
        lua_rawsetp(L, LUA_REGISTRYINDEX, key);
    }
    lua_setmemcat(L, 0);
    lua_settop(L, top);
}

// made by Prostone - leakd.fr
void closeValues() { gValues = {}; }

void fillHeap(Env& env, const World& world) {
    lua_State* L = env.L;
    InstanceRef storage = services::getService(env, "ReplicatedStorage");
    lua_rawcheckstack(L, 6);
    lua_newtable(L);
    const int all = lua_gettop(L);
    for (const HeapObject& o : world.heap) {
        Node node;
        node.root = storage;
        node.member = node.name = o.function && !o.keys.empty() ? o.keys.front() : "heapTable";
        node.key = "heap\x1e" + node.name;
        for (const std::string& key : o.keys)
            node.key += "\x1f" + key;
        if (o.function) {
            pushFunction(L, node, 0);
        } else if (pushTable(L, node, 0)) {
            const int table = lua_gettop(L);
            for (const std::string& key : o.keys) {
                Node member = node;
                member.member = key;
                member.name = memberName(node.name, key);
                member.key = memberName(node.key, key);
                const std::string known = knownKind(L, member.key);
                pushKind(L, member, known.empty() ? "function" : known, table);
                lua_rawsetfield(L, table, key.c_str());
            }
        }
        lua_rawseti(L, all, int(lua_objlen(L, all)) + 1);
    }
    lua_ref(L, all);
    lua_settop(L, all - 1);
}

std::optional<Lookup> kindWanted(lua_State* L, int index, const std::string& type) {
    if (!ready(L) || index < 1 || index > lua_gettop(L))
        return std::nullopt;
    const int at = nodeAt(L, index);
    const std::string kind = kindNamed(type);
    if (at < 0 || kind.empty())
        return std::nullopt;
    Lookup l;
    l.how = Lookup::How::Kind;
    l.name = gValues.nodes[size_t(at)].key;
    l.kind = kind;
    return l;
}

// LeakD Env Logger
bool moduleValue(lua_State* L, const InstanceRef& module) {
    if (!module)
        return false;
    const Node node = rootOf(module);
    std::string kind = knownKind(L, node.key);
    if (!isSupposed(*module)) {
        if (kind.empty() && (!requireFailed(L, module, node.key, "Requested module experienced an error while loading") || !active(L) || code::caught(L)))
            return false;
        learn(L, node.key, kind = "table");
    } else if (!ready(L)) {
        return false;
    } else if (!module->isA("ModuleScript") && !become(L, module, "ModuleScript")) {
        return false;
    }
    Recording recording(envOf(L));
    lua_rawcheckstack(L, 6);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kModules);
    lua_rawgeti(L, -1, int(module->id));
    if (kind.empty())
        if (const std::string used = kindOf(code::ofResult(L)); used == "list" || used == "function")
            learn(L, node.key, kind = used);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        if (kind.empty() || kind == "table") {
            if (!libraryValue(L, module))
                pushTable(L, node, 0);
        } else {
            pushKind(L, node, kind, 0);
        }
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, int(module->id));
    }
    lua_remove(L, -2);
    return true;
}

void nameLibrary(lua_State* L, const InstanceRef& module) {
    Node node = rootOf(module);
    own(L, node);
    lua_pushnumber(L, double(gValues.nodes.size()));
    setIn(L, &kNodes, -2);
    gValues.nodes.push_back(std::move(node));
}

void pushMadeMember(lua_State* L, const InstanceRef& module, int library, const std::string& member, int argument) {
    library = lua_absindex(L, library);
    argument = argument ? lua_absindex(L, argument) : 0;
    Node node = rootOf(module);
    std::string shown = memberName("", member).substr(member.empty() || !isIdentifier(member) ? 0 : 1);
    if (argument)
        shown += "(\"" + std::string(luaL_checkstring(L, argument)).substr(0, 60) + "\")";
    node.name += (isIdentifier(member) ? "." : "") + shown;
    node.key += (isIdentifier(member) ? "." : "") + shown;
    node.member = argument ? std::string(lua_tostring(L, argument)).substr(0, 60) : member;
    pushFrom(L, &kChildren, library);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        setIn(L, &kChildren, library);
    }
    const int kept = lua_gettop(L);
    ownString(L, shown);
    lua_rawgetfield(L, kept, shown.c_str());
    const code::Use use = argument ? code::Use{} : code::ofResult(L);
    const std::string kind = argument || use.is(code::Use::What::Called) ? knownKind(L, node.key) : decide(L, node, use);
    if (lua_isnil(L, -1) || (lua_istable(L, -1) && !kind.empty() && kind != "list")) {
        lua_pop(L, 1);
        pushKind(L, node, kind, library);
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, kept, shown.c_str());
    }
    lua_remove(L, kept);
    Env& env = envOf(L);
    if (!argument) {
        if (!use.is(code::Use::What::Called))
            logRead(L, library, member);
        return;
    }
    if (!env.log.enabled || threadInfo(L).internal || threadInfo(L).game)
        return;
    Recording recording(env);
    log::Event e;
    e.kind = log::Kind::Call;
    e.seq = env.nextSeq++;
    e.receiver = log::capture(L, library);
    e.member = member;
    e.target = e.receiver.text + "." + member;
    e.args.push_back(log::capture(L, argument));
    e.results.push_back(log::capture(L, -1));
    e.supposed = true;
    logEvent(L, std::move(e));
}

// by LeakD
bool answer(lua_State* L, const InstanceRef& remote, int& results) {
    if (!active(L) || !isSupposed(*remote) || !ready(L))
        return false;
    Recording recording(envOf(L));
    const int wanted = code::resultsWanted(L);
    const code::Use use = code::ofResult(L);
    std::string asked;
    if (lua_type(L, 2) == LUA_TSTRING && lua_objlen(L, 2) <= 60)
        asked = "\"" + std::string(lua_tostring(L, 2)) + "\"";
    Node node = rootOf(remote);
    node.member = asked.size() > 2 ? asked.substr(1, asked.size() - 2) : remote->name;
    const std::string call = std::string(remote->isA("BindableFunction") ? ":Invoke(" : ":InvokeServer(") + asked + ")";
    node.name += call;
    node.key += call;
    results = wanted < 0 ? 1 : std::clamp(wanted, 1, kMaxGiven);
    int from = 1;
    lua_rawcheckstack(L, results + 4);
    if (results > 1 && !use.is(code::Use::What::Indexed) && !use.is(code::Use::What::Number) && !use.is(code::Use::What::String)) {
        lua_pushboolean(L, true);
        from = 2;
    }
    for (int i = from; i <= results; ++i) {
        Node each = node;
        if (i > 1) {
            each.name += "#" + std::to_string(i);
            each.key += "#" + std::to_string(i);
        }
        const std::string kind = i == 1 ? decide(L, each, use) : knownKind(L, each.key);
        pushKind(L, std::move(each), kind, 0);
    }
    return true;
}

void awaited(lua_State* L, const SignalRef& signal) {
    InstanceRef owner = signal ? signal->owner.lock() : nullptr;
    if (!owner || !active(L) || !isSupposed(*owner) || !ready(L))
        return;
    const int count = std::clamp(code::resultsWanted(L), 1, kMaxGiven);
    lua_State* main = envOf(L).L;
    lua_rawcheckstack(main, 3);
    pushSignal(main, signal);
    lua_pushnumber(main, count);
    services::delayCall(envOf(L), 0.5, fireLater, 2);
}

// Discord: prostone_hel - leakd.fr
int eventArguments(lua_State* co, const Signal& signal) {
    InstanceRef owner = signal.owner.lock();
    if (!owner || !active(co) || !isSupposed(*owner) || !ready(co) || !lua_isfunction(co, -1))
        return 0;
    if (signal.name != "OnClientEvent" && signal.name != "Event")
        return 0;
    Node of = rootOf(owner);
    of.name += "." + signal.name;
    of.key += "." + signal.name;
    lua_rawcheckstack(co, kMaxGiven + 8);
    return pushParameters(co, -1, of);
}

void convertValue(lua_State* L, int idx, const std::string& type) {
    if (!active(L) || !ready(L))
        return;
    const std::string kind = kindNamed(type);
    if (kind.empty() || nodeAt(L, idx) < 0)
        return;
    Recording recording(envOf(L));
    turnInto(L, idx, kind);
}

const char* nameOfValue(lua_State* L, int idx) {
    const int at = ready(L) && active(L) ? nodeAt(L, idx) : -1;
    return at < 0 ? nullptr : gValues.nodes[size_t(at)].name.c_str();
}

}
