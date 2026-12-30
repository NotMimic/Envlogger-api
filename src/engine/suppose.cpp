// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/suppose.h"

#include "datatypes/datatypes.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/pace.h"
#include "engine/effort.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"
#include "engine/suppose_code.h"
#include "engine/suppose_parts.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace rbx::suppose {
namespace {

constexpr size_t kMaxObjects = 1500;
constexpr size_t kMaxDepth = 24;
constexpr size_t kMaxLookups = 4000;
constexpr size_t kMaxTold = 40;
constexpr size_t kMaxThreads = 20'000;
constexpr size_t kMaxMisses = 24;
constexpr int kPolls = 20;
constexpr int kPatience = 30;
constexpr size_t kMaxFresh = 60;
constexpr size_t kMaxKinds = 200'000;
constexpr size_t kMaxTexts = 60;
constexpr double kSoon = 0.1;

constexpr std::string_view kHolders[] = {"Workspace", "ReplicatedStorage", "ReplicatedFirst", "Lighting", "StarterGui", "StarterPack",
    "StarterPlayer", "Teams", "SoundService", "Players", "Chat", "TextChatService", "MaterialService", "LocalizationService"};

struct ThreadNotes {
    std::vector<size_t> misses;
    std::vector<size_t> cycle;
    std::vector<size_t> polled;
    int polls = 0;
    struct Scalar {
        std::string name, type;
        const void* proto = nullptr;
        int pc = -1;
    };
    std::vector<Scalar> scalars;

// by LeakD
    void act() {
        misses.clear();
        cycle.clear();
        polled.clear();
        polls = 0;
    }
};

struct Waiting {
    std::weak_ptr<Instance> at;
    Lookup lookup;
    lua_State* thread = nullptr;
    double start = 0;
    bool forever = false, ended = false;
    uint32_t scope = 0;
};

struct Run {
    Env* env = nullptr;
    std::shared_ptr<World> world;
    size_t versionAtStart = 0;
    std::vector<Lookup> lookups;
    std::unordered_map<std::string, size_t> lookupAt;
    std::unordered_map<std::string, size_t> refusals;
    std::unordered_map<lua_State*, ThreadNotes> threads;
    std::vector<Waiting> waits;
    std::vector<Cause> causes;
    std::unordered_set<uint64_t> actions, removals;
    std::unordered_set<uint64_t> supposedIds, scriptMade;
    std::unordered_set<std::string> texts;
    std::unordered_map<uint64_t, size_t> objectOf;
    std::vector<std::string> placeReads;
    std::set<std::string> comes;
    void (*protectedError)(lua_State*) = nullptr;
    bool full = false;
    Limits limits;
    bool explored = false;
    Report::Ended ended = Report::Ended::Whole;
    size_t uses = 0, events = 0, more = 0;
    bool tooMuch = false;
    std::unordered_set<uint64_t> kinds;
    std::vector<log::Event> fresh;
    std::vector<std::string> shown;

};

// Discord: prostone_hel - leakd.fr
thread_local std::unique_ptr<Run> gRun;

Run* runOf(lua_State* L) {
    return gRun && lua_callbacks(L)->userdata == gRun->env ? gRun.get() : nullptr;
}

bool oneOf(std::string_view word, std::initializer_list<std::string_view> list) {
    return std::find(list.begin(), list.end(), word) != list.end();
}

std::optional<Path> pathOf(const Env& env, const InstanceRef& inst) {
    Path path;
    InstanceRef at = inst;
    for (; at && at != env.game && path.size() <= kMaxDepth; at = at->parent.lock()) {
        const bool service = at->parent.lock() == env.game;
        path.push_back(service ? at->cls->name : at->name);
    }
    if (at != env.game || path.empty())
        return std::nullopt;
    std::reverse(path.begin(), path.end());
    return path;
}

InstanceRef objectAt(Env& env, const Path& path) {
    InstanceRef at;
    for (size_t i = 0; i < path.size(); ++i) {
        at = i == 0 ? services::getService(env, path[0]) : at->findFirstChild(path[i]);
        if (!at)
            return nullptr;
    }
    return at;
}

bool mayHold(const Run& run, const InstanceRef& inst) {
    if (!inst || inst == run.env->game || inst->isA("Terrain") || inst->isA("Camera"))
        return false;
    if (isSupposed(*inst))
        return true;
    InstanceRef at = inst, below;
    bool own = false;
    for (int depth = 0; at && depth < 200; below = at, at = at->parent.lock(), ++depth) {
        if (run.scriptMade.count(at->id) || (at->standIn && !isSupposed(*at)))
            return false;
        if (at->isA("Player"))
            if (Variant local = getProperty(*services::getService(*run.env, "Players"), "LocalPlayer"); std::holds_alternative<InstanceRef>(local))
                own = std::get<InstanceRef>(local) == at;
        if (at->parent.lock() == run.env->game) {
            const std::string_view service = at->cls->name;
            return std::find(std::begin(kHolders), std::end(kHolders), service) != std::end(kHolders) && (service != "Players" || own);
        }
    }
    return false;
}

// by LeakD - leakd.fr
bool plausible(const std::string& name) {
    return !name.empty() && name.size() <= 100 &&
           std::none_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

bool isMemberName(const std::string& name) {
    static const std::unordered_set<std::string_view> names = [] {
        std::unordered_set<std::string_view> out;
        for (const api::Class& cls : api::allClasses())
            for (const api::Member& m : cls.ownMembers())
                out.insert(m.name);
        return out;
    }();
    return names.count(name) != 0;
}

bool isContainer(const Env& env, const Instance& inst) {
    return inst.parent.lock() == env.game || inst.isA("Folder") || inst.isA("Model") || inst.isA("Player") || inst.isA("BasePlayerGui") ||
           inst.isA("Backpack") || inst.isA("Configuration");
}

bool usedAsObject(const code::Use& use) {
    using W = code::Use::What;
    return use.is(W::Method) || use.is(W::Indexed) || use.is(W::Instance);
}

std::string placeText(const Env& env, const code::Place& place) {
    if (!place.proto || place.line <= 0)
        return {};
    std::string out = "line " + std::to_string(place.line);
    return env.mainChunk == place.chunk || place.chunk.empty() ? out : out + " of \"" + place.chunk.substr(0, 60) + "\"";
}

std::string at(const std::string& place) { return place.empty() ? std::string() : " (" + place + ")"; }

ThreadNotes& notesOf(Run& run, lua_State* L) {
    if (run.threads.size() > kMaxThreads)
        run.threads.clear();
    return run.threads[L];
}

size_t record(Run& run, lua_State* L, Lookup lookup, bool noted = true) {
    const code::Place place = code::caller(L);
    lookup.proto = place.proto;
    lookup.pc = place.pc;
    lookup.place = placeText(*run.env, place);
    lookup.explored = run.env->exploring;
    const std::string key = lookup.key();
    auto known = run.lookupAt.find(key);
    size_t index;
    if (known != run.lookupAt.end()) {
        index = known->second;
        Lookup& l = run.lookups[index];
        l.proto = lookup.proto;
        l.pc = lookup.pc;
        if (l.cls.empty())
            l.cls = lookup.cls;
    } else {
        if (run.lookups.size() >= kMaxLookups)
            return SIZE_MAX;
        index = run.lookups.size();
        run.lookupAt.emplace(key, index);
        run.lookups.push_back(std::move(lookup));
    }
    ++run.lookups[index].count;
    if (!noted)
        return index;
    ThreadNotes& notes = notesOf(run, L);
    std::erase(notes.misses, index);
    notes.misses.push_back(index);
    if (notes.misses.size() > kMaxMisses)
        notes.misses.erase(notes.misses.begin());
    if (std::find(notes.cycle.begin(), notes.cycle.end(), index) == notes.cycle.end() && notes.cycle.size() < kMaxMisses)
        notes.cycle.push_back(index);
    return index;
}

// leakd.fr
bool worn(Run& run, lua_State* L) {
    auto notes = run.threads.find(L);
    return notes != run.threads.end() && notes->second.polls >= kPatience;
}

std::string lookedFor(const Lookup& l) {
    using H = Lookup::How;
    switch (l.how) {
    case H::Member: return "the script reads it" + at(l.place);
    case H::Child: return "the script looks for it" + at(l.place);
    case H::Class:
    case H::IsA: return "the script looks for a " + l.name + " there" + at(l.place);
    case H::Wait: return "the script waits for it" + at(l.place);
    case H::Attribute: return "the script reads that attribute" + at(l.place);
    case H::Tag: return "the script looks for what has the tag \"" + l.name + "\"" + at(l.place);
    case H::Value: return "the script goes by that value" + at(l.place);
    case H::Kind: return "the script uses it as a " + l.kind + at(l.place);
    case H::Heap: return "the script searches the heap for it" + at(l.place);
    case H::HeapFunction: return "the script searches the heap for it" + at(l.place);
    case H::Shape: return "the script uses it as a " + l.cls + at(l.place);
    }
    return {};
}

std::string shownPath(lua_State* L, const InstanceRef& inst) {
    lua_rawcheckstack(L, 1);
    pushInstance(L, inst);
    std::string text = log::glance(L, -1).text;
    lua_pop(L, 1);
    return text;
}

void note(Run& run, lua_State* L, const InstanceRef& inst) {
    run.supposedIds.insert(inst->id);
    run.texts.insert(shownPath(L, inst));
}

void tell(lua_State* L, const std::string& target, const std::string& what, std::string message) {
    log::Event e;
    e.kind = log::Kind::Hint;
    e.member = kSupposedMark;
    e.target = target;
    if (!what.empty())
        e.results.push_back(log::captureString(what.data(), what.size()));
    e.message = std::move(message);
    e.supposed = true;
    logEvent(L, std::move(e));
}

// by Prostone
std::string valueText(const Variant& v) { return dt::repr(v); }

uint64_t signature(const log::Event& e) {
    uint64_t h = 14695981039346656037ull ^ uint64_t(e.kind);
    h = mixText(h, e.member.empty() ? e.target : e.member);
    h = mixText(h, e.receiver.type == log::Value::Type::Instance ? e.receiver.text : e.target);
    if (e.kind == log::Kind::Http && !e.args.empty())
        h = mixText(h, e.args[0].str.substr(0, e.args[0].str.find('?')));
    if (e.kind == log::Kind::Call && !e.args.empty() && e.args[0].type == log::Value::Type::String)
        h = mixText(h, std::string_view(e.args[0].str).substr(0, 60));
    return h;
}

enum class Act { Nothing, Look, Wait, Say, Do };

Act actOf(const log::Event& e) {
    using K = log::Kind;
    switch (e.kind) {
    case K::Get: return Act::Look;
    case K::Output: return Act::Say;
    case K::Set: return e.failed ? Act::Look : Act::Do;
    case K::Hook:
    case K::Connect:
    case K::Http:
    case K::Load: return Act::Do;
    case K::Call: break;
    default: return Act::Nothing;
    }
    const std::string_view m = e.member;
    if (e.receiver.type == log::Value::Type::Table || (m == "require" && e.supposed))
        return Act::Do;
    if (oneOf(m, {"wait", "Wait"}))
        return Act::Wait;
    if (m == "Kick" || m == "messagebox" ||
        (m == "SetCore" && !e.args.empty() && (e.args[0].str == "SendNotification" || e.args[0].str == "ChatMakeSystemMessage")))
        return Act::Say;
    if (e.failed || m.starts_with("Find") || m.starts_with("Is") || m.starts_with("is") || m.starts_with("Get") ||
        oneOf(m, {"WaitForChild", "QueryDescendants", "cloneref", "compareinstances", "checkcaller", "identifyexecutor", "getexecutorname",
            "getgenv", "getrenv", "getsenv", "getgc", "filtergc", "getreg", "getinstances", "getnilinstances", "getscripts", "getloadedmodules",
            "getrunningscripts", "getrawmetatable", "getnamecallmethod", "getcallingscript", "getthreadidentity", "setthreadidentity",
            "gethui", "getconnections", "getinfo", "getupvalues", "getupvalue", "getconstants", "getconstant", "getprotos", "getproto", "spawn",
            "defer", "delay", "Spawn", "Delay", "tick", "time", "print", "warn", "newcclosure", "TimeNow", "readfile", "JSONDecode", "JSONEncode",
            "require", "gethwid"}))
        return Act::Look;
    return Act::Do;
}

// made by Prostone - leakd.fr
bool isRemoval(const log::Event& e) {
    if (e.kind == log::Kind::Call)
        return oneOf(e.member, {"Destroy", "Remove", "ClearAllChildren", "Disconnect"});
    return e.kind == log::Kind::Set && !e.args.empty() &&
           ((e.member == "Parent" && e.args[0].type == log::Value::Type::Nil) ||
               (oneOf(e.member, {"Enabled", "Visible"}) && e.args[0].type == log::Value::Type::Boolean && e.args[0].number == 0));
}

bool concerns(const Run& run, const log::Value& v, int depth = 0) {
    switch (v.type) {
    case log::Value::Type::Instance: return run.supposedIds.count(v.id) != 0;
    case log::Value::Type::Signal: return run.texts.count(v.text.substr(0, v.text.rfind('.'))) != 0;
    case log::Value::Type::Table:
        if (!v.text.empty() && run.texts.count(v.text))
            return true;
        return depth < 3 && std::any_of(v.entries.begin(), v.entries.end(), [&](const auto& e) { return concerns(run, e.second, depth + 1); });
    default: return false;
    }
}

void tidy(const Run& run, log::Value& v, int depth = 0) {
    if (v.type != log::Value::Type::Table)
        return;
    if (!v.text.empty() && run.texts.count(v.text)) {
        v.entries.clear();
        v.truncated = false;
        v.length = 0;
        v.levels = v.width = 0;
        return;
    }
    if (depth < 4)
        for (auto& [_, item] : v.entries)
            tidy(run, item, depth + 1);
}

bool concerns(const Run& run, const log::Event& e) {
    auto any = [&](const std::vector<log::Value>& values) {
        return std::any_of(values.begin(), values.end(), [&](const log::Value& v) { return concerns(run, v); });
    };
    return concerns(run, e.receiver) || any(e.args) || any(e.results) || (e.receiver.type == log::Value::Type::Nil && run.texts.count(e.target));
}

void searched(Run& run, lua_State* L, const log::Event& e) {
    if (e.member == "filtergc") {
        if (e.args.size() < 2 || std::any_of(e.results.begin(), e.results.end(), [](const log::Value& r) {
                return r.type == log::Value::Type::Function || (r.type == log::Value::Type::Table && (!r.entries.empty() || r.id == 0));
            }))
            return;
        Lookup l;
        l.how = Lookup::How::Heap;
        for (const auto& [key, item] : e.args[1].entries) {
            if (key.str == "Keys")
                for (const auto& [_, wanted] : item.entries)
                    if (wanted.type == log::Value::Type::String && l.keys.size() < 32)
                        l.keys.push_back(wanted.str);
            if (key.str == "Name" && item.type == log::Value::Type::String) {
                l.how = Lookup::How::HeapFunction;
                l.keys = {item.str};
            }
        }
        if (!l.keys.empty())
            record(run, L, std::move(l));
        return;
    }
    const code::Scan scan = code::ofList(L);
    if (!scan.loops)
        return;
    if (e.member == "getgc") {
        for (const std::string& name : scan.functions) {
            Lookup l;
            l.how = Lookup::How::HeapFunction;
            l.keys = {name};
            record(run, L, std::move(l));
        }
        if (!scan.keys.empty()) {
            Lookup l;
            l.how = Lookup::How::Heap;
            l.keys = scan.keys;
            record(run, L, std::move(l));
        }
        return;
    }
    for (const std::string& name : scan.names) {
        Lookup l;
        l.parent = {"ReplicatedStorage"};
        l.name = name;
        l.cls = "ModuleScript";
        if (!objectAt(*run.env, {"ReplicatedStorage", name}))
            record(run, L, std::move(l));
    }
}

// LeakD Env Logger
void onProtectedError(lua_State* L) {
    Run* run = runOf(L);
    if (!run)
        return;
    if (run->world && lua_gettop(L) > 0 && lua_type(L, -1) == LUA_TSTRING) {
        Recording recording(*run->env);
        const std::string message = lua_tostring(L, -1);
        const code::Culprit culprit = code::ofError(L, message);
        if (culprit.index && !culprit.nil)
            if (std::optional<Lookup> kind = kindWanted(L, culprit.index, culprit.wanted))
                record(*run, L, std::move(*kind));
    }
    if (run->protectedError)
        run->protectedError(L);
}

std::string causeKey(const std::string& message) {
    std::string out;
    for (size_t i = 0; i < message.size() && out.size() < 400; ++i) {
        if (message.compare(i, 2, "0x") == 0) {
            for (i += 2; i < message.size() && std::isxdigit(static_cast<unsigned char>(message[i])); ++i) {
            }
            out += "0x";
            --i;
        } else {
            out += message[i];
        }
    }
    return out;
}

std::vector<Lookup> recentMisses(const Run& run, lua_State* L) {
    std::vector<Lookup> out;
    auto notes = run.threads.find(L);
    if (notes != run.threads.end())
        for (auto it = notes->second.misses.rbegin(); it != notes->second.misses.rend(); ++it)
            out.push_back(run.lookups[*it]);
    return out;
}

void append(std::vector<Lookup>& to, const std::vector<Lookup>& more) {
    for (const Lookup& l : more)
        if (to.size() < kMaxMisses && std::none_of(to.begin(), to.end(), [&](const Lookup& t) { return t.key() == l.key(); }))
            to.push_back(l);
}

// by LeakD
void place(Run& run, Object& object, size_t index) {
    Env& env = *run.env;
    lua_State* L = env.L;
    InstanceRef inst = objectAt(env, object.path);
    if (!inst) {
        Path above(object.path.begin(), object.path.end() - 1);
        InstanceRef parent = above.empty() ? nullptr : objectAt(env, above);
        if (!parent)
            return;
        inst = makeStandIn(env, parent, object.path.back(), object.cls, object.sure);
        note(run, L, inst);
    }
    run.objectOf[inst->id] = index;
    if (object.cls.empty() && isSupposed(*inst))
        object.cls = inst->cls->name;
    for (const auto& [name, value] : object.properties)
        if (inst->cls->findMember(name))
            inst->properties[name] = value;
    for (const auto& [name, value] : object.attributes)
        inst->attributes.try_emplace(name, value);
    for (const std::string& tag : object.tags)
        if (std::find(inst->tags.begin(), inst->tags.end(), tag) == inst->tags.end())
            inst->tags.insert(std::upper_bound(inst->tags.begin(), inst->tags.end(), tag), tag);
}

Variant valueOf(const std::string& kind, const std::string& name) {
    if (kind == "number")
        return 1.0;
    if (kind == "string")
        return name;
    return true;
}

}

std::string keyOf(const Path& path) {
    std::string out;
    for (const std::string& name : path)
        out += (out.empty() ? "" : "\x1f") + name;
    return out;
}

std::string Lookup::key() const {
    std::string out(1, char('a' + int(how == How::Wait || how == How::Member ? How::Child : how)));
    out += keyOf(parent) + "\x1f" + name;
    for (const std::string& k : keys)
        out += "\x1e" + k;
    return out;
}

// Discord: prostone_hel - leakd.fr
Object* World::find(const Path& path) {
    for (Object& o : objects)
        if (o.path == path)
            return &o;
    return nullptr;
}

Object* World::add(Object object) {
    if (objects.size() >= kMaxObjects || object.path.size() > kMaxDepth)
        return nullptr;
    ++version;
    objects.push_back(std::move(object));
    return &objects.back();
}

bool supply(World& world, const Lookup& l, const std::string& why) {
    using H = Lookup::How;
    const std::string key = l.key();
    if (l.kind == "absent") {
        if (!world.absent.insert(key).second)
            return false;
        Path path = l.parent;
        path.push_back(l.name);
        std::erase_if(world.objects, [&](const Object& o) {
            return o.path.size() >= path.size() && std::equal(path.begin(), path.end(), o.path.begin());
        });
        ++world.version;
        return true;
    }
    if (world.absent.count(key))
        return false;
    switch (l.how) {
    case H::Member:
    case H::Child:
    case H::Wait:
    case H::Class:
    case H::IsA: {
        Path path = l.parent;
        path.push_back(l.name);
        if (world.find(path))
            return false;
        Object object{path, l.how == H::Class || l.how == H::IsA ? concreteClass(l.name) : l.cls, false, why, {}, {}, {}};
        object.sure = !object.cls.empty();
        return world.add(std::move(object)) != nullptr;
    }
    case H::Tag: {
        Path path{"Workspace", l.name};
        if (Object* there = world.find(path))
            return false;
        return world.add({path, l.cls.empty() ? "Part" : l.cls, !l.cls.empty(), why, {}, {}, {l.name}}) != nullptr;
    }
    case H::Attribute: {
        Object* object = world.find(l.parent);
        if (!object)
            object = world.add({l.parent, "", false, why, {}, {}, {}});
        if (!object || object->attributes.count(l.name))
            return false;
        object->attributes[l.name] = valueOf(l.kind, l.name);
        ++world.version;
        return true;
    }
    case H::Value: {
        Object* object = world.find(l.parent);
        if (!object)
            return false;
        const std::string wanted = l.kind == "number" ? "IntValue" : l.kind == "string" ? "StringValue" : l.kind == "boolean" ? "BoolValue" : object->cls;
        const bool other = wanted != object->cls;
        const bool number = wanted == "IntValue" || wanted == "NumberValue";
        if (!other && object->properties.count("Value"))
            return false;
        object->cls = wanted;
        object->sure = true;
        object->properties.erase("Value");
        if (!other)
            object->properties["Value"] = number ? Variant(1000.0) : wanted == "BoolValue" ? Variant(true) : Variant(object->path.back());
        ++world.version;
        return true;
    }
    case H::Shape: {
        Object* object = world.find(l.parent);
        const std::string cls = concreteClass(l.cls);
        if (!object || cls.empty() || object->cls == cls)
            return false;
        object->cls = cls;
        object->sure = true;
        ++world.version;
        return true;
    }
    case H::Kind: {
        std::string& kind = world.kinds[l.name];
        if (kind == l.kind || (l.kind == "other" && kind == "false"))
            return false;
        kind = l.kind == "other" ? "false" : l.kind;
        ++world.version;
        return true;
    }
    case H::Heap:
    case H::HeapFunction:
        for (const HeapObject& o : world.heap)
            if (o.keys == l.keys)
                return false;
        if (world.heap.size() >= 32)
            return false;
        world.heap.push_back({l.keys, l.how == H::HeapFunction, why});
        ++world.version;
        return true;
    }
    return false;
}

// by LeakD - leakd.fr
void begin(Env& env, const Limits& limits) {
    gRun = std::make_unique<Run>();
    Run& run = *gRun;
    run.env = &env;
    run.limits = limits;
    if (!env.config.supposed)
        return;
    lua_State* L = env.L;
    run.protectedError = lua_callbacks(L)->debugprotectederror;
    lua_callbacks(L)->debugprotectederror = onProtectedError;
    openValues(env);
    run.world = env.config.supposed;
    run.versionAtStart = run.world->version;
    for (size_t i = 0; i < run.world->objects.size(); ++i)
        place(run, run.world->objects[i], i);
    fillHeap(env, *run.world);
}

Report end(Env& env) {
    Report out;
    if (!gRun || gRun->env != &env)
        return out;
    Run& run = *gRun;
    for (Waiting& w : run.waits) {
        const double now = env.scheduler->time();
        if (w.ended || !w.forever || w.lookup.parent.empty() || (now - w.start < 1 && now < env.config.simulatedSeconds - 1))
            continue;
        Cause c;
        c.what = Cause::What::Wait;
        c.key = "wait:" + w.lookup.key();
        InstanceRef at = w.at.lock();
        c.text = "it waited for ever for \"" + w.lookup.name + "\" in " + (at ? at->fullName() : w.lookup.parent.back()) +
                 suppose::at(w.lookup.place);
        c.wanted = {w.lookup};
        c.certain = true;
        out.mainWaits = out.mainWaits || w.scope == 0;
        run.causes.push_back(std::move(c));
    }
    std::vector<const ThreadNotes*> stopped;
    for (const auto& [_, notes] : run.threads)
        if (!(notes.polls >= kPolls ? notes.polled : notes.misses).empty())
            stopped.push_back(&notes);
    std::sort(stopped.begin(), stopped.end(), [](const ThreadNotes* a, const ThreadNotes* b) {
        const auto last = [](const ThreadNotes& n) { return (n.polls >= kPolls ? n.polled : n.misses).back(); };
        return last(*a) < last(*b);
    });
    for (const ThreadNotes* at : stopped) {
        const ThreadNotes& notes = *at;
        const bool polls = notes.polls >= kPolls;
        const std::vector<size_t>& from = polls ? notes.polled : notes.misses;
        Cause c;
        c.what = polls ? Cause::What::Poll : Cause::What::GaveUp;
        for (auto it = from.rbegin(); it != from.rend(); ++it)
            c.wanted.push_back(run.lookups[*it]);
        const Lookup& last = c.wanted.front();
        std::string what = last.how == Lookup::How::Heap || last.how == Lookup::How::HeapFunction ? "something in the heap"
                           : last.how == Lookup::How::Kind                                       ? last.name.substr(last.name.rfind('\x1e') + 1)
                                                                                                 : "\"" + last.name + "\"";
        if (last.how == Lookup::How::Value)
            what = "the value of " + last.parent.back();
        c.key = (polls ? "poll:" : "gaveup:") + last.key();
        c.text = (polls ? "it went on waiting for " : "it did nothing more after it did not find ") + what + suppose::at(last.place);
        c.certain = polls && c.wanted.size() == 1;
        run.causes.push_back(std::move(c));
    }
    std::stable_sort(run.causes.begin(), run.causes.end(), [](const Cause& a, const Cause& b) { return int(a.what) < int(b.what); });
    out.causes = std::move(run.causes);
    out.actions = std::move(run.actions);
    out.removals = std::move(run.removals);
    out.world = run.world;
    out.versionAtStart = run.versionAtStart;
    out.placeReads = std::move(run.placeReads);
    out.comes = std::move(run.comes);
    out.ended = run.ended;
    out.uses = run.uses;
    out.events = run.events;
    out.tooMuch = run.tooMuch;
    out.kinds = std::move(run.kinds);
    out.fresh = std::move(run.fresh);
    out.more = run.more;
    out.texts = std::move(run.shown);
    if (run.world) {
        lua_callbacks(env.L)->debugprotectederror = run.protectedError;
        closeValues();
    }
    gRun.reset();
    return out;
}

// leakd.fr
bool enough(Env& env) {
    if (!gRun || gRun->env != &env)
        return false;
    Run& run = *gRun;
    run.explored = true;
    if (!run.world || !run.limits.known)
        return false;
    const bool more = std::any_of(run.actions.begin(), run.actions.end(),
        [&](uint64_t action) { return !run.limits.known->count(action) && !run.removals.count(action); });
    if (!more && run.limits.guess)
        run.ended = Report::Ended::Useless;
    else if (more && run.limits.again && run.events <= kShort && run.world->version != run.versionAtStart)
        run.ended = Report::Ended::Again;
    return run.ended != Report::Ended::Whole;
}

bool ownPartOver(const Env& env, bool repeats) {
    return gRun && gRun->env == &env && !gRun->explored && env.config.exploreCallbacks &&
           ((gRun->limits.events && env.log.count() * 2 > gRun->limits.events) || (gRun->limits.part && (repeats || effort::seconds() >= gRun->limits.part)));
}

std::string signature(const World& world) {
    std::string out;
    for (const Object& o : world.objects) {
        out += keyOf(o.path) + "\x1d" + o.cls;
        for (const auto* values : {&o.properties, &o.attributes})
            for (const auto& [name, value] : *values)
                out += "\x1e" + name + "=" + valueText(value);
        for (const std::string& tag : o.tags)
            out += "\x1e#" + tag;
        out += "\n";
    }
    for (const HeapObject& o : world.heap)
        for (const std::string& key : o.keys)
            out += (o.function ? "f\x1e" : "t\x1e") + key;
    for (const auto& [name, kind] : world.kinds)
        out += "\n" + name + "=" + kind;
    for (const std::string& name : world.absent)
        out += "\n-" + name;
    return out;
}

bool active(lua_State* L) {
    Run* run = runOf(L);
    return run && run->world;
}

// by Prostone
World* worldOf(lua_State* L) {
    Run* run = runOf(L);
    return run ? run->world.get() : nullptr;
}

bool requireFailed(lua_State* L, const InstanceRef& module, const std::string& value, const std::string& message) {
    Run* run = runOf(L);
    if (!run || !mayHold(*run, module))
        return false;
    Lookup l;
    l.how = Lookup::How::Kind;
    l.name = value;
    l.kind = "table";
    if (const size_t index = record(*run, L, std::move(l)); index != SIZE_MAX)
        run->refusals[message] = index;
    return true;
}

void nameSupposed(lua_State* L, const std::string& text) {
    if (Run* run = runOf(L); run && run->texts.size() < 100'000)
        run->texts.insert(text);
}

void announce(Env& env) {
    lua_State* L = env.L;
    if (!env.config.headHint.empty()) {
        log::Event e;
        e.kind = log::Kind::Hint;
        e.message = env.config.headHint;
        logEvent(L, std::move(e));
    }
    for (std::string& notice : env.notices) {
        log::Event e;
        e.kind = log::Kind::Hint;
        e.message = std::move(notice);
        logEvent(L, std::move(e));
    }
    env.notices.clear();
    Run* run = runOf(L);
    if (!run || !run->world)
        return;
    const World& world = *run->world;
    tell(L, "", "", "this place is not the game the script is for: run " + std::to_string(world.run) +
                    ", with what it looked for made up (the lines marked [supposed]). The faithful run (--no-suppose) stopped there: " + world.stopped);
    size_t told = 0, left = 0;
    auto line = [&](const std::string& target, const std::string& what, const std::string& message) {
        if (told++ < kMaxTold)
            tell(L, target, what, message);
        else
            ++left;
    };
    for (const Object& o : world.objects) {
        InstanceRef inst = objectAt(env, o.path);
        if (!inst)
            continue;
        const std::string path = shownPath(L, inst);
        if (isSupposed(*inst)) {
            std::string more;
            if (auto value = o.properties.find("Value"); value != o.properties.end())
                more = ", Value = " + valueText(value->second);
            for (const std::string& tag : o.tags)
                more += ", tagged \"" + tag + "\"";
            line(path, inst->cls->name, "supposed " + path + " (" + inst->cls->name + more + (o.sure ? "" : ", a guess") + "): " + o.why);
        }
        for (const auto& [name, value] : o.attributes)
            line(path, "attribute", "supposed the attribute " + name + " = " + valueText(value) + " of " + path + ": the script reads it");
    }
    for (const HeapObject& o : world.heap) {
        std::string keys;
        for (const std::string& key : o.keys)
            keys += (keys.empty() ? "" : ", ") + key;
        line("heap", o.function ? "function" : "table",
            "supposed in the heap: " + (o.function ? "a function called " + keys : "a table with " + keys) + ": " + o.why);
    }
    std::string kinds;
    size_t many = 0;
    for (const auto& [name, kind] : world.kinds)
        if (++many <= 20)
            kinds += (kinds.empty() ? "" : ", ") + name.substr(name.rfind('\x1e') + 1) + " is " + (kind == "false" ? "false" : "a " + kind);
    if (!kinds.empty())
        line("values", "kinds", "supposed of the made-up values, by their use: " + kinds + (many > 20 ? "..." : ""));
    if (left)
        tell(L, "", "", "and " + std::to_string(left) + " more things supposed");
}

// made by Prostone - leakd.fr
bool missedMember(lua_State* L, const InstanceRef& parent, const std::string& key) {
    Run* run = runOf(L);
    if (!run || threadInfo(L).internal || threadInfo(L).game)
        return false;
    Recording recording(*run->env);
    if (!plausible(key) || !mayHold(*run, parent))
        return false;
    std::optional<Path> path = pathOf(*run->env, parent);
    const code::Use use = code::ofResult(L);
    if (!path || (isMemberName(key) && !usedAsObject(use) && !isContainer(*run->env, *parent) && !isSupposed(*parent)))
        return false;
    Lookup l;
    l.how = Lookup::How::Member;
    l.parent = std::move(*path);
    l.name = key;
    bool sure = false;
    l.cls = guessClass(parent, key, use, sure);
    if (!sure)
        l.cls.clear();
    l.caught = code::caught(L) || threadInfo(L).coroutine;
    const size_t index = record(*run, L, l);
    if (index == SIZE_MAX)
        return false;
    run->refusals[key + " is not a valid member of " + parent->cls->name + " \"" + parent->fullName() + "\""] = index;
    if (!run->world || (l.caught && !isSupposed(*parent)) || run->world->absent.count(l.key()))
        return false;
    return invent(L, parent, key, l.cls, lookedFor(run->lookups[index])) != nullptr;
}

InstanceRef notFound(lua_State* L, const InstanceRef& parent, Lookup::How how, const std::string& name) {
    Run* run = runOf(L);
    if (!run || threadInfo(L).internal || threadInfo(L).game)
        return nullptr;
    Recording recording(*run->env);
    if (!plausible(name) || !mayHold(*run, parent))
        return nullptr;
    const bool byClass = how != Lookup::How::Child;
    if (byClass && concreteClass(name).empty())
        return nullptr;
    std::optional<Path> path = pathOf(*run->env, parent);
    if (!path)
        return nullptr;
    Lookup l;
    l.how = how;
    l.parent = std::move(*path);
    l.name = name;
    if (!byClass) {
        bool sure = false;
        l.cls = guessClass(parent, name, code::ofResult(L), sure);
        if (!sure)
            l.cls.clear();
    }
    const size_t index = record(*run, L, l);
    if (index == SIZE_MAX || !run->world || run->world->absent.count(l.key()))
        return nullptr;
    if (!isSupposed(*parent) && !worn(*run, L))
        return nullptr;
    return invent(L, parent, name, byClass ? concreteClass(name) : l.cls, lookedFor(run->lookups[index]));
}

// LeakD Env Logger
int waitStarts(lua_State* L, const InstanceRef& parent, const std::string& name, bool forever) {
    Run* run = runOf(L);
    if (!run || threadInfo(L).internal || threadInfo(L).game || run->waits.size() >= 100'000)
        return -1;
    Recording recording(*run->env);
    Waiting w;
    w.at = parent;
    w.thread = L;
    w.start = run->env->scheduler->time();
    w.forever = forever;
    w.scope = threadInfo(L).scope;
    std::optional<Path> path = pathOf(*run->env, parent);
    if (path && plausible(name) && mayHold(*run, parent)) {
        w.lookup.how = Lookup::How::Wait;
        w.lookup.parent = std::move(*path);
        w.lookup.name = name;
        w.lookup.place = placeText(*run->env, code::caller(L));
        const code::Place at = code::caller(L);
        w.lookup.proto = at.proto;
        w.lookup.pc = at.pc;
        bool sure = false;
        w.lookup.cls = guessClass(parent, name, code::ofResult(L), sure);
        if (!sure)
            w.lookup.cls.clear();
    }
    run->waits.push_back(std::move(w));
    return int(run->waits.size()) - 1;
}

void waitEnds(lua_State* L, int wait, bool found) {
    Run* run = runOf(L);
    if (!run || wait < 0 || size_t(wait) >= run->waits.size())
        return;
    Waiting& w = run->waits[size_t(wait)];
    w.ended = true;
    if (w.lookup.parent.empty())
        return;
    if (found) {
        InstanceRef parent = w.at.lock();
        InstanceRef child = parent ? parent->findFirstChild(w.lookup.name) : nullptr;
        if (child && !isSupposed(*child))
            run->comes.insert(w.lookup.key());
        return;
    }
    const std::string key = w.lookup.key();
    auto known = run->lookupAt.find(key);
    if (known == run->lookupAt.end()) {
        if (run->lookups.size() >= kMaxLookups)
            return;
        known = run->lookupAt.emplace(key, run->lookups.size()).first;
        run->lookups.push_back(w.lookup);
    }
    ThreadNotes& notes = notesOf(*run, w.thread);
    std::erase(notes.misses, known->second);
    notes.misses.push_back(known->second);
}

// by LeakD
double patience(lua_State* L, int wait) {
    constexpr double kClient = 5;
    Run* run = runOf(L);
    if (!run || !run->world || wait < 0 || size_t(wait) >= run->waits.size())
        return kClient;
    const Waiting& w = run->waits[size_t(wait)];
    const InstanceRef parent = w.at.lock();
    const std::string key = w.lookup.key();
    return parent && !w.lookup.parent.empty() && isSupposed(*parent) && !run->world->absent.count(key) && !run->world->comes.count(key) ? kSoon : kClient;
}

void waitedLong(lua_State* L, int wait) {
    Run* run = runOf(L);
    if (!run || !run->world || wait < 0 || size_t(wait) >= run->waits.size())
        return;
    const Lookup l = run->waits[size_t(wait)].lookup;
    InstanceRef parent = run->waits[size_t(wait)].at.lock();
    if (parent && !l.parent.empty() && !run->world->absent.count(l.key()) && !run->world->comes.count(l.key()))
        invent(L, parent, l.name, l.cls, lookedFor(l));
}

bool noAttribute(lua_State* L, const InstanceRef& object, const std::string& name) {
    Run* run = runOf(L);
    if (!run || threadInfo(L).internal || threadInfo(L).game)
        return false;
    Recording recording(*run->env);
    if (!plausible(name) || !mayHold(*run, object))
        return false;
    std::optional<Path> path = pathOf(*run->env, object);
    if (!path)
        return false;
    using W = code::Use::What;
    const code::Use use = code::ofResult(L);
    Lookup l;
    l.how = Lookup::How::Attribute;
    l.parent = std::move(*path);
    l.name = name;
    l.kind = use.is(W::Number) ? "number" : use.is(W::String) || use.is(W::Method) ? "string" : "boolean";
    const size_t index = record(*run, L, l);
    if (index == SIZE_MAX || !run->world || !worn(*run, L) || !supply(*run->world, l, lookedFor(l)))
        return false;
    object->attributes[name] = valueOf(l.kind, name);
    return true;
}

// Discord: prostone_hel - leakd.fr
bool nothingTagged(lua_State* L, const std::string& tag) {
    Run* run = runOf(L);
    if (!run || threadInfo(L).internal || threadInfo(L).game || !plausible(tag))
        return false;
    Recording recording(*run->env);
    const code::Scan scan = code::ofList(L);
    Lookup l;
    l.how = Lookup::How::Tag;
    l.name = tag;
    for (const std::string& cls : scan.classes)
        if (l.cls.empty())
            l.cls = concreteClass(cls);
    const size_t index = record(*run, L, l);
    if (index == SIZE_MAX || !run->world || !scan.loops)
        return false;
    InstanceRef made = invent(L, services::getService(*run->env, "Workspace"), tag, l.cls.empty() ? "Part" : l.cls, lookedFor(run->lookups[index]));
    if (!made)
        return false;
    made->tags = {tag};
    if (Object* object = run->world->find({"Workspace", tag}))
        object->tags = {tag};
    return true;
}

void listed(lua_State* L, const InstanceRef& parent) {
    Run* run = runOf(L);
    if (!run || threadInfo(L).internal || threadInfo(L).game)
        return;
    Recording recording(*run->env);
    if (!mayHold(*run, parent))
        return;
    const bool supposed = isSupposed(*parent);
    if (supposed && (!run->world || !parent->children.empty() || !holdsItems(*parent)))
        return;
    const code::Scan scan = code::ofList(L);
    if (!scan.loops)
        return;
    if (!supposed) {
        std::optional<Path> path = pathOf(*run->env, parent);
        for (const std::string& name : scan.names)
            if (path && plausible(name) && !parent->findFirstChild(name, true)) {
                Lookup l;
                l.parent = *path;
                l.name = name;
                for (const std::string& cls : scan.classes)
                    if (l.cls.empty())
                        l.cls = concreteClass(cls);
                record(*run, L, std::move(l));
            }
        return;
    }
    const std::string why = "the script goes through what " + parent->name + " holds" + at(placeText(*run->env, code::caller(L)));
    const std::string cls = scan.classes.empty() ? std::string() : concreteClass(scan.classes.front());
    if (!scan.names.empty()) {
        for (const std::string& name : scan.names)
            if (plausible(name))
                invent(L, parent, name, cls, why);
    } else if (scan.classes.size() > 1) {
        for (const std::string& each : scan.classes)
            if (const std::string concrete = concreteClass(each); !concrete.empty())
                invent(L, parent, each, concrete, why);
    } else {
        invent(L, parent, itemName(parent->name), cls, why);
    }
    for (const InstanceRef& child : parent->children)
        markSample(*child);
}

// by LeakD - leakd.fr
void readValue(lua_State* L, const InstanceRef& object) {
    Run* run = runOf(L);
    if (!run || !run->world || !isSupposed(*object) || threadInfo(L).internal || threadInfo(L).game)
        return;
    std::optional<Path> path = pathOf(*run->env, object);
    if (!path)
        return;
    Lookup l;
    l.how = Lookup::How::Value;
    l.parent = std::move(*path);
    record(*run, L, std::move(l));
}

void gaveScalar(lua_State* L, const std::string& name, const std::string& type) {
    Run* run = runOf(L);
    if (!run || !run->world)
        return;
    auto& scalars = notesOf(*run, L).scalars;
    const code::Place from = code::caller(L);
    scalars.push_back({name, type, from.proto, from.pc});
    if (scalars.size() > 32)
        scalars.erase(scalars.begin());
}

void readMade(lua_State* L, const std::string& name, const std::string& kind) {
    Run* run = runOf(L);
    if (!run || !run->world)
        return;
    Lookup l;
    l.how = Lookup::How::Kind;
    l.name = name;
    l.kind = kind;
    record(*run, L, std::move(l));
}

InstanceRef invent(lua_State* L, const InstanceRef& parent, const std::string& name, const std::string& cls, const std::string& why) {
    Run* run = runOf(L);
    if (!run || !run->world || !parent || !plausible(name))
        return nullptr;
    Env& env = *run->env;
    std::optional<Path> path = pathOf(env, parent);
    if (!path)
        return nullptr;
    Lookup asked;
    asked.parent = *path;
    asked.name = name;
    if (run->world->absent.count(asked.key()))
        return nullptr;
    path->push_back(name);
    Object* object = run->world->find(*path);
    const bool room = env.memoryUsed + env.engineBytes < env.memoryLimit && env.instanceCount < 500'000;
    if (!object && room)
        object = run->world->add({*path, cls, !cls.empty(), why, {}, {}, {}});
    if (!object || !room) {
        if (!std::exchange(run->full, true))
            tell(L, "", "", "enough was made up: from here on what is not there is not supposed any more");
        return nullptr;
    }
    const size_t index = size_t(object - run->world->objects.data());
    InstanceRef made = makeStandIn(env, parent, name, object->cls, object->sure);
    if (object->cls.empty())
        object->cls = made->cls->name;
    note(*run, L, made);
    run->objectOf[made->id] = index;
    const std::string shown = shownPath(L, made);
    tell(L, shown, made->cls->name, "supposed from here on: " + shown + ": " + why);
    return made;
}

// leakd.fr
bool fitClass(lua_State* L, const InstanceRef& object, const std::string& wanted) {
    if (!isSupposed(*object) || !active(L))
        return false;
    Recording recording(envOf(L));
    return become(L, object, wanted.substr(0, wanted.find('?')));
}

void shaped(lua_State* L, const InstanceRef& inst, bool sure) {
    Run* run = runOf(L);
    if (!run || !run->world)
        return;
    auto found = run->objectOf.find(inst->id);
    if (found == run->objectOf.end() || found->second >= run->world->objects.size())
        return;
    Object& object = run->world->objects[found->second];
    if (object.cls == inst->cls->name && object.sure == sure)
        return;
    object.cls = inst->cls->name;
    object.sure = sure;
    ++run->world->version;
}

static bool ofWindow(const log::Value& what) {
    const std::string_view path = what.text;
    if (path.starts_with("game.CoreGui") || path.find(".PlayerGui.") != std::string_view::npos || path.starts_with("<\""))
        return true;
    const api::Class* cls = api::findClass(what.type == log::Value::Type::Instance ? std::string_view(what.str) : path.substr(0, path.find_first_of(".:[")));
    return cls && (cls->isA("GuiBase") || cls->isA("UIBase"));
}

static bool saysSomething(std::string_view text) {
    int letters = 0;
    for (char c : text)
        if (letters = uint8_t(c) >= 0x80 || std::isalpha(uint8_t(c)) ? letters + 1 : 0; letters >= 3)
            return !text.starts_with('#');
    return false;
}

static bool tells(const log::Event& e) {
    using K = log::Kind;
    switch (e.kind) {
    case K::Output: return !e.message.starts_with("Infinite yield possible");
    case K::Http:
    case K::Load:
    case K::Error: return true;
    case K::Window: return e.message.find(": ") != std::string::npos && e.message.find(" s: \"") == std::string::npos && e.message.find("nothing seen") == std::string::npos && e.message.find("not used") == std::string::npos;
    case K::Set:
    case K::Connect: return !e.failed && !ofWindow(e.receiver);
    case K::Call:
        if (e.target == "Instance.new" || e.member == "Clone" || isRemoval(e))
            return false;
        break;
    default: break;
    }
    const Act act = actOf(e);
    return act == Act::Say || (act == Act::Do && !(e.receiver.type == log::Value::Type::Instance && ofWindow(e.receiver)));
}

// by Prostone
static void news(Run& run, lua_State* L, const log::Event& e) {
    using K = log::Kind;
    if (e.kind == K::Hint || e.kind == K::Limit || e.kind == K::Start || e.kind == K::End || e.kind == K::Leave || e.kind == K::String)
        return;
    run.events = run.env->log.count();
    if (run.events > run.limits.events && run.limits.events && !run.env->stopRequested) {
        run.tooMuch = true;
        run.env->stopRequested = true;
    }
    if (run.tooMuch)
        return;
    if (run.kinds.size() >= kMaxKinds)
        return;
    if (e.kind == K::Set && oneOf(e.member, {"Text", "PlaceholderText", "Title"}) && !e.args.empty() && e.args[0].type == log::Value::Type::String) {
        const std::string& text = e.args[0].str;
        const uint64_t kind = mixText(1, text);
        if (saysSomething(text) && run.kinds.insert(kind).second && run.limits.kinds && !run.limits.kinds->count(kind) && run.shown.size() < kMaxTexts)
            run.shown.push_back(text.substr(0, 80));
        return;
    }
    if (!tells(e))
        return;
    if (run.env->stopRequested && (e.kind == K::Error || (e.kind == K::Window && e.message.find("exhausted allowed execution time") != std::string::npos)))
        return;
    const uint64_t kind = e.kind == K::Window ? mixText(uint64_t(e.kind), e.message) : run.env->scheduler->kindOf(e);
    if (!run.kinds.insert(kind).second || !run.limits.kinds || run.limits.kinds->count(kind))
        return;
    if (run.fresh.size() < kMaxFresh)
        run.fresh.push_back(e);
    else
        ++run.more;
}

void happened(lua_State* L, log::Event& e) {
    Run* run = runOf(L);
    if (!run || e.kind == log::Kind::Op)
        return;
    run->uses += e.kind == log::Kind::Use;
    if (run->world) {
        e.supposed = e.supposed || concerns(*run, e);
        if (e.supposed) {
            tidy(*run, e.receiver);
            for (std::vector<log::Value>* values : {&e.args, &e.results})
                for (log::Value& v : *values)
                    tidy(*run, v);
        }
    }
    if (e.game || threadInfo(L).game || e.kind == log::Kind::Hint)
        return;
    news(*run, L, e);
    if (e.kind == log::Kind::Call && !e.failed) {
        if (e.target == "Instance.new" || e.member == "Clone")
            for (const log::Value& r : e.results)
                if (r.type == log::Value::Type::Instance) {
                    run->scriptMade.insert(r.id);
                    if (e.supposed && e.member == "Clone")
                        run->supposedIds.insert(r.id);
                }
        if (oneOf(e.member, {"getgc", "filtergc", "getloadedmodules", "getscripts", "getrunningscripts", "getnilinstances", "getinstances"}))
            searched(*run, L, e);
    }
    if (e.kind == log::Kind::Get && oneOf(e.member, {"PlaceId", "GameId"}) && e.receiver.str == "DataModel" &&
        std::find(run->placeReads.begin(), run->placeReads.end(), e.member) == run->placeReads.end())
        run->placeReads.push_back(e.member);
    const Act act = actOf(e);
    if (act == Act::Nothing || act == Act::Look || act == Act::Say)
        return;
    ThreadNotes& notes = notesOf(*run, L);
    if (act == Act::Wait) {
        notes.polls = notes.cycle.empty() ? 0 : notes.polls + 1;
        notes.polled = std::exchange(notes.cycle, {});
        return;
    }
    notes.act();
    const uint64_t what = signature(e);
    run->actions.insert(what);
    if (e.supposed && isRemoval(e))
        run->removals.insert(what);
}

// made by Prostone - leakd.fr
void raised(lua_State* co, const std::string& message) {
    Run* run = runOf(co);
    if (!run || threadInfo(co).game)
        return;
    Recording recording(*run->env);
    Cause c;
    c.key = "error:" + causeKey(message);
    c.text = message.substr(0, 300);
    if (size_t name = c.text.find(':'); name == 48 && c.text.compare(0, 3, "\xe2\x81\xa0") == 0)
        c.text = "line " + c.text.substr(49);
    for (const auto& [text, index] : run->refusals)
        if (message.find(text) != std::string::npos) {
            c.wanted.push_back(run->lookups[index]);
            c.certain = true;
            if (!run->lookups[index].place.empty())
                c.text += " (" + run->lookups[index].place + ")";
        }
    if (c.wanted.empty()) {
        const code::Culprit culprit = code::ofError(co, message);
        if (culprit.index && !culprit.nil) {
            if (std::optional<Lookup> kind = kindWanted(co, culprit.index, culprit.wanted)) {
                kind->place = placeText(*run->env, code::caller(co));
                c.wanted.push_back(std::move(*kind));
                c.certain = true;
            } else if (InstanceRef object = toInstance(co, culprit.index); object && isSupposed(*object)) {
                std::optional<Path> path = pathOf(*run->env, object);
                if (path && !concreteClass(culprit.wanted).empty()) {
                    Lookup l;
                    l.how = Lookup::How::Shape;
                    l.parent = std::move(*path);
                    l.cls = culprit.wanted;
                    c.wanted.push_back(std::move(l));
                    c.certain = true;
                }
            } else if (!culprit.wanted.empty()) {
                if (auto notes = run->threads.find(co); notes != run->threads.end()) {
                    const std::vector<ThreadNotes::Scalar>& scalars = notes->second.scalars;
                    const std::string kind = kindNamed(culprit.wanted);
                    auto given = std::find_if(scalars.rbegin(), scalars.rend(),
                        [&](const ThreadNotes::Scalar& s) { return culprit.proto && s.proto == culprit.proto && s.pc == culprit.pc; });
                    if (given == scalars.rend())
                        given = std::find_if(scalars.rbegin(), scalars.rend(), [&](const ThreadNotes::Scalar& s) { return s.type == culprit.actual; });
                    if (given != scalars.rend() && !kind.empty()) {
                        Lookup l;
                        l.how = Lookup::How::Kind;
                        l.name = given->name;
                        l.kind = kind;
                        c.wanted.push_back(std::move(l));
                    }
                }
                for (Lookup l : recentMisses(*run, co))
                    if (l.how == Lookup::How::Value && c.wanted.empty()) {
                        l.kind = culprit.wanted;
                        c.wanted.push_back(std::move(l));
                    }
            }
        }
        const std::vector<Lookup> recent = recentMisses(*run, co);
        if (culprit.nil && culprit.proto) {
            auto there = [&](const Lookup& l) { return l.proto == culprit.proto && l.pc == culprit.pc; };
            for (const Lookup& l : recent)
                if (there(l) && c.wanted.empty())
                    c.wanted.push_back(l);
            for (auto it = run->lookups.rbegin(); it != run->lookups.rend() && c.wanted.empty(); ++it)
                if (there(*it))
                    c.wanted.push_back(*it);
            c.certain = !c.wanted.empty();
        }
        append(c.wanted, recent);
        std::erase_if(c.wanted, [](const Lookup& l) { return l.how == Lookup::How::Value && l.kind.empty(); });
        if (c.wanted.empty() && culprit.nil)
            for (auto it = run->lookups.rbegin(); it != run->lookups.rend() && c.wanted.size() < 8; ++it)
                if (it->how != Lookup::How::Value && it->how != Lookup::How::Kind)
                    c.wanted.push_back(*it);
    }
    run->threads.erase(co);
    if (run->causes.size() < 200)
        run->causes.push_back(std::move(c));
}

// LeakD Env Logger
}
