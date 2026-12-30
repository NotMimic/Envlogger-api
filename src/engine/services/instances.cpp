// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/internal.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"
#include "engine/services/media.h"
#include "engine/suppose.h"
#include "engine/defaults/defaults.h"

#include <algorithm>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace rbx::services {

void toolMoved(lua_State* L, const InstanceRef& tool, const InstanceRef& from, const InstanceRef& to);
void skyMoved(lua_State* L, const InstanceRef& moved, const InstanceRef& from, const InstanceRef& to);
void teamMoved(lua_State* L);
void resetPins(lua_State* L, const InstanceRef& node);
void humanoidsMoved();
namespace {

char kCapabilitiesKey;

void getCapabilities(lua_State* L, const InstanceRef& inst) {
    const auto kept = inst->properties.find("Capabilities");
    const std::string* text = kept == inst->properties.end() ? nullptr : std::get_if<std::string>(&kept->second);
    pushKept(L, &kCapabilitiesKey);
    if (!lua_isfunction(L, -1))
        return;
    int count = 0;
    const api::Enum* type = api::findEnum("SecurityCapability");
    constexpr std::string_view prefix = "Enum.SecurityCapability.";
    lua_rawcheckstack(L, 80);
    for (size_t at = text ? text->find(prefix) : std::string::npos; at != std::string::npos && count < 64; at = text->find(prefix, at)) {
        at += prefix.size();
        const std::string name = text->substr(at, text->find_first_of(",)", at) - at);
        if (const api::EnumItem* item = type ? type->byName(name) : nullptr) {
            dt::push(L, EnumValue{type, item});
            ++count;
        }
    }
    lua_call(L, count, 1);
}

void setCapabilities(lua_State* L, const InstanceRef& inst, int value) {
    const std::string text = dt::capabilitiesRepr(L, value);
    if (text.empty())
        raiseError(L, std::string("Unable to assign property Capabilities. SecurityCapabilities expected, got ") + luaL_typename(L, value));
    writeProperty(L, inst, "Capabilities", text);
}

// leakd.fr
int pushFound(lua_State* L, const InstanceRef& inst) {
    pushInstance(L, inst);
    return 1;
}

int isA(lua_State* L) {
    lua_pushboolean(L, self(L)->isA(checkString(L, 2)));
    return 1;
}

template <class Predicate>
InstanceRef firstChild(lua_State* L, const InstanceRef& inst, bool recursive, Predicate match) {
    for (const InstanceRef& c : inst->children)
        if (match(*c) && isVisible(L, *c))
            return c;
    if (recursive)
        for (std::vector<const InstanceRef*> left{&inst}; !left.empty();) {
            const InstanceRef& at = *left.back();
            left.pop_back();
            for (const InstanceRef& c : at->children)
                if (match(*c) && isVisible(L, *c))
                    return c;
            for (auto it = at->children.rbegin(); it != at->children.rend(); ++it)
                left.push_back(&*it);
        }
    return nullptr;
}

int findFirstChild(lua_State* L) {
    if (lua_istable(L, 2)) {
        lua_pushnil(L);
        return 1;
    }
    std::string name = checkString(L, 2);
    InstanceRef found = firstChild(L, self(L), optBool(L, 3), [&](const Instance& c) { return c.name == name; });
    return pushFound(L, found ? found : suppose::notFound(L, self(L), suppose::Lookup::How::Child, name));
}

std::string className(lua_State* L) {
    return lua_istable(L, 2) ? std::string() : checkString(L, 2);
}

int findFirstChildOfClass(lua_State* L) {
    std::string cls = className(L);
    InstanceRef found = firstChild(L, self(L), false, [&](const Instance& c) { return !cls.empty() && cls == c.cls->name; });
    return pushFound(L, found ? found : suppose::notFound(L, self(L), suppose::Lookup::How::Class, cls));
}

// by Prostone
int findFirstChildWhichIsA(lua_State* L) {
    bool recursive = optBool(L, 3);
    std::string cls = className(L);
    InstanceRef found = firstChild(L, self(L), recursive, [&](const Instance& c) { return c.isA(cls); });
    return pushFound(L, found ? found : suppose::notFound(L, self(L), suppose::Lookup::How::IsA, cls));
}

int findFirstDescendant(lua_State* L) {
    raiseError(L, "FindFirstDescendant is not enabled");
}

template <class Predicate>
InstanceRef firstAncestor(const InstanceRef& inst, Predicate match) {
    for (InstanceRef p = inst->parent.lock(); p; p = p->parent.lock())
        if (match(*p))
            return p;
    return nullptr;
}

int findFirstAncestor(lua_State* L) {
    std::string name = checkString(L, 2);
    return pushFound(L, firstAncestor(self(L), [&](const Instance& a) { return a.name == name; }));
}

int findFirstAncestorOfClass(lua_State* L) {
    std::string cls = className(L);
    return pushFound(L, firstAncestor(self(L), [&](const Instance& a) { return cls == a.cls->name; }));
}

int findFirstAncestorWhichIsA(lua_State* L) {
    std::string cls = className(L);
    return pushFound(L, firstAncestor(self(L), [&](const Instance& a) { return a.isA(cls); }));
}

int getChildren(lua_State* L) {
    InstanceRef inst = self(L);
    suppose::listed(L, inst);
    std::vector<InstanceRef> list;
    list.reserve(inst->children.size());
    for (const InstanceRef& c : inst->children)
        if (isVisible(L, *c))
            list.push_back(c);
    pushInstances(L, list);
    return 1;
}

// made by Prostone - leakd.fr
int getDescendants(lua_State* L) {
    InstanceRef inst = self(L);
    suppose::listed(L, inst);
    std::vector<InstanceRef> all;
    inst->collectDescendants(all);
    if (!canAccess(L, api::Security::Roblox))
        std::erase_if(all, [&](const InstanceRef& d) {
            for (InstanceRef p = d; p && p != inst; p = p->parent.lock())
                if (!isVisible(L, *p))
                    return true;
            return false;
        });
    pushInstances(L, all);
    return 1;
}

int getFullName(lua_State* L) {
    std::string name = self(L)->fullName();
    lua_pushlstring(L, name.data(), name.size());
    return 1;
}

int getDebugId(lua_State* L) {
    constexpr uint64_t kMadeBefore = 240000;
    std::string id = std::to_string(kMadeBefore + self(L)->id);
    if (optNumber(L, 2, 4, "int") >= 1)
        id = "0_" + id;
    lua_pushlstring(L, id.data(), id.size());
    return 1;
}

int getActor(lua_State* L) {
    for (InstanceRef p = self(L); p; p = p->parent.lock())
        if (p->isA("Actor"))
            return pushFound(L, p);
    lua_pushnil(L);
    return 1;
}

int isAncestorOf(lua_State* L) {
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    InstanceRef other = lua_isnil(L, 2) ? nullptr : checkObject(L, 2);
    lua_pushboolean(L, other && other->isDescendantOf(self(L).get()));
    return 1;
}

// LeakD Env Logger
int isDescendantOf(lua_State* L) {
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    InstanceRef other = lua_isnil(L, 2) ? nullptr : checkObject(L, 2);
    lua_pushboolean(L, !other || self(L)->isDescendantOf(other.get()));
    return 1;
}

bool isService(const Instance& inst) {
    return (inst.cls->flags & api::kService) != 0;
}

int clone(lua_State* L) {
    InstanceRef inst = self(L);
    if (inst->isA("Translator")) {
        lua_pushnil(L);
        return 1;
    }
    if (inst->isA("DataModel") || (inst->cls->flags & (api::kService | api::kNotCreatable)))
        raiseError(L, inst->name + " cannot be cloned");
    return pushFound(L, cloneTree(L, inst));
}

int destroyMethod(lua_State* L) {
    InstanceRef inst = self(L);
    if (inst->isA("DataModel"))
        raiseError(L, "The Parent property of Workspace is locked");
    if (inst->parentLocked && (isService(*inst) || inst->parent.lock() == envOf(L).game))
        raiseError(L, "The Parent property of " + inst->name + " is locked");
    destroy(L, inst);
    return 0;
}

int removeMethod(lua_State* L) {
    InstanceRef inst = self(L);
    setParent(L, inst, nullptr);
    detachBelow(L, inst, false);
    return 0;
}

int clearAllChildren(lua_State* L) {
    std::vector<InstanceRef> children = self(L)->children;
    Env& env = envOf(L);
    for (auto it = children.rbegin(); it != children.rend() && !env.expired(); ++it)
        if (!isService(**it))
            destroy(L, *it);
    return 0;
}

// by LeakD
struct Waiting {
    std::weak_ptr<Instance> parent;
    std::string name;
    lua_State* thread;
    int threadRef;
    double start;
    double timeout;
    int noted;
    double patience;
    bool warned = false;
    bool ended = false, found = false;
};
using Waits = std::unordered_map<uint64_t, std::vector<std::shared_ptr<Waiting>>>;

Waits& waitsOf(Env& env) {
    if (!env.childWaits)
        env.childWaits = std::make_shared<Waits>();
    return *static_cast<Waits*>(env.childWaits.get());
}

void endWait(lua_State* L, Waiting& waiting, const InstanceRef& child) {
    waiting.ended = true;
    waiting.found = child != nullptr;
    envOf(L).scheduler->wakeWithOld(waiting.thread, [child](lua_State* co) {
        pushInstance(co, child);
        return 1;
    });
}

int resumedChild(lua_State* L, int) {
    return lua_gettop(L) - 1;
}

int waitForChild(lua_State* L) {
    InstanceRef inst = self(L);
    std::string name = checkString(L, 2);
    double timeout = -1;
    if (lua_type(L, 3) == LUA_TNUMBER) {
        timeout = lua_tonumber(L, 3);
        if (!(timeout > 0))
            raiseError(L, "illegal argument #2 (timeOut must be greater than 0)");
    }
    if (InstanceRef child = inst->findFirstChild(name))
        return pushFound(L, child);
    checkYieldable(L);
    Env& env = envOf(L);
    lua_pushthread(L);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    auto state = std::make_shared<Waiting>(Waiting{inst, name, L, ref, env.scheduler->time(), timeout, suppose::waitStarts(L, inst, name, timeout < 0), 5});
    state->patience = suppose::patience(L, state->noted);
    waitsOf(env)[inst->id].push_back(state);
    env.scheduler->addFrameHook([state, id = inst->id](lua_State* main) {
        Env& env = envOf(main);
        lua_State* co = state->thread;
        const bool suspended = lua_costatus(main, co) == LUA_COSUS;
        if (!state->ended && suspended) {
            InstanceRef parent = state->parent.lock();
            InstanceRef child = parent ? parent->findFirstChild(state->name) : nullptr;
            double waited = env.scheduler->time() - state->start;
            if (child || (state->timeout >= 0 && waited >= state->timeout)) {
                endWait(main, *state, child);
            } else {
                if ((state->timeout < 0 || state->patience < 5) && waited >= state->patience && !state->warned && parent) {
                    state->warned = true;
                    if (state->patience >= 5)
                        warnOutput(co, "Infinite yield possible on '" + parent->fullName() + ":WaitForChild(\"" + state->name + "\")'");
                    suppose::waitedLong(main, state->noted);
                }
                return true;
            }
        }
        suppose::waitEnds(main, state->noted, state->found || !state->ended);
        lua_unref(main, state->threadRef);
        Waits& waits = waitsOf(env);
        if (auto at = waits.find(id); at != waits.end()) {
            std::erase(at->second, state);
            if (at->second.empty())
                waits.erase(at);
        }
        return false;
    });
    lua_settop(L, 1);
    return env.scheduler->yieldExternal(L, timeout);
}

// Discord: prostone_hel - leakd.fr
}

void childCame(lua_State* L, const InstanceRef& parent, const InstanceRef& child) {
    Env& env = envOf(L);
    if (!env.childWaits || !parent)
        return;
    const Waits& waits = waitsOf(env);
    const auto at = waits.find(parent->id);
    if (at == waits.end())
        return;
    for (const std::shared_ptr<Waiting>& waiting : at->second)
        if (!waiting->ended && waiting->name == child->name)
            endWait(L, *waiting, child);
}

namespace {

bool isAttributeValue(const Variant& v) {
    return std::holds_alternative<bool>(v) || std::holds_alternative<double>(v) || std::holds_alternative<std::string>(v) ||
           std::holds_alternative<UDim>(v) || std::holds_alternative<UDim2>(v) || std::holds_alternative<BrickColor>(v) ||
           std::holds_alternative<Color3>(v) || std::holds_alternative<Vector2>(v) || std::holds_alternative<Vector3>(v) ||
           std::holds_alternative<EnumValue>(v) || std::holds_alternative<NumberSequence>(v) ||
           std::holds_alternative<ColorSequence>(v) || std::holds_alternative<NumberRange>(v) ||
           std::holds_alternative<Rect>(v) || std::holds_alternative<Font>(v) || std::holds_alternative<CFrame>(v) ||
           std::holds_alternative<InstanceHandle>(v) || std::holds_alternative<TweenInfo>(v);
}

bool sameAttribute(const Variant& a, const Variant& b) {
    if (a.index() != b.index())
        return false;
    if (const InstanceHandle* handle = std::get_if<InstanceHandle>(&a))
        return *handle == std::get<InstanceHandle>(b);
    return dt::repr(a) == dt::repr(b);
}

int getAttribute(lua_State* L) {
    InstanceRef inst = self(L);
    auto it = inst->attributes.find(checkString(L, 2));
    if (it == inst->attributes.end() && suppose::noAttribute(L, inst, checkString(L, 2)))
        it = inst->attributes.find(checkString(L, 2));
    if (it == inst->attributes.end())
        lua_pushnil(L);
    else
        dt::push(L, it->second);
    return 1;
}

// by LeakD - leakd.fr
int getAttributes(lua_State* L) {
    InstanceRef inst = self(L);
    lua_createtable(L, 0, int(inst->attributes.size()));
    for (const auto& [name, value] : inst->attributes) {
        lua_pushlstring(L, name.data(), name.size());
        dt::push(L, value);
        lua_rawset(L, -3);
    }
    return 1;
}

void validateAttributeName(lua_State* L, const std::string& name) {
    if (name.size() > 100)
        raiseError(L, "Attribute name exceeds 100 character limit (\"" + name + "\")");
    if (name.empty())
        raiseError(L, "Attribute name cannot be empty (\"\")");
    for (char c : name) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
                  c == '-' || c == '/';
        if (!ok)
            raiseError(L, std::string("Attribute name contains illegal character '") +
                              (c ? std::string{c, '\''} : std::string()) + " (\"" + name.c_str() + "\")");
    }
    if (name.rfind("RBX", 0) == 0 && !canAccess(L, api::Security::RobloxScript))
        raiseError(L, "Attempt to assign attribute " + name + ". CoreScript permission required");
}

constexpr size_t kKept = 64;

int setAttribute(lua_State* L) {
    InstanceRef inst = self(L);
    std::string name = checkString(L, 2);
    validateAttributeName(L, name);
    Variant value;
    if (castName(L, 3) != "null") {
        std::optional<Variant> converted = dt::toVariant(L, 3);
        if (InstanceRef* object = converted ? std::get_if<InstanceRef>(&*converted) : nullptr)
            converted = Variant(handleTo(InstanceRef(*object)));
        if (!converted || !isAttributeValue(*converted))
            raiseError(L, castName(L, 3) + " is not a supported attribute type");
        value = std::move(*converted);
    }
    auto it = inst->attributes.find(name);
    bool present = it != inst->attributes.end();
    if (value.index() == 0) {
        if (!present)
            return 0;
        holds(envOf(L), *inst, variantBytes(it->second) + kKept, 0);
        inst->attributes.erase(it);
    } else {
        if (present && sameAttribute(it->second, value))
            return 0;
        const size_t size = variantBytes(value) + kKept;
        Env& env = envOf(L);
        if (!fitsMemory(L, env, size))
            raiseError(L, "not enough memory");
        holds(env, *inst, present ? variantBytes(it->second) + kKept : 0, size);
        inst->attributes[name] = std::move(value);
    }
    fire(L, inst, "AttributeChanged", {name});
    fire(L, inst, ("Attribute:" + name).c_str());
    collectionsTouched(L);
    stylesTouched(L);
    return 0;
}

// leakd.fr
int getAttributeChangedSignal(lua_State* L) {
    std::string name = checkString(L, 2);
    pushSignal(L, instanceSignal(self(L), "Attribute:" + name));
    return 1;
}

const api::Member* propertyNamed(lua_State* L, const Instance& inst, const std::string& name) {
    const api::Member* member = name.find('\0') == std::string::npos ? inst.cls->findMember(name) : nullptr;
    return member && member->kind == api::MemberKind::Property && isScriptable(L, inst, *member) ? member : nullptr;
}

const api::Member& checkPropertyName(lua_State* L, const Instance& inst, const std::string& name) {
    const api::Member* member = propertyNamed(L, inst, name);
    if (!member) {
        const api::Member* closed = name.find('\0') == std::string::npos ? inst.cls->findMember(name) : nullptr;
        const bool there = closed && closed->kind == api::MemberKind::Property;
        raiseError(L, name + (there ? " is not a scriptable property." : " is not a valid property name."));
    }
    return *member;
}

const api::Member& checkOwnProperty(lua_State* L, const Instance& inst, const char* method) {
    const std::string name = checkString(L, 2);
    const api::Member* member = propertyNamed(L, inst, name);
    if (!member)
        raiseError(L, std::string("Invalid argument to ") + method + "(): Class " + inst.cls->name + " has no property named `" + name + "`");
    return *member;
}

const char* keyOf(const Instance& inst, const api::Member& member) {
    if (member.preferredName)
        if (const api::Member* preferred = inst.cls->findMember(member.preferredName);
            preferred && preferred->kind == api::MemberKind::Property)
            return member.preferredName;
    return member.name;
}

int getPropertyChangedSignal(lua_State* L) {
    InstanceRef inst = self(L);
    const api::Member& member = checkPropertyName(L, *inst, checkString(L, 2));
    requireMember(L, member, "read");
    pushSignal(L, instanceSignal(inst, std::string("Changed:") + member.name));
    return 1;
}

// by Prostone
InstanceRef newLike(const Instance& inst) {
    auto fresh = std::make_shared<Instance>();
    fresh->cls = inst.cls;
    return fresh;
}

int isPropertyModified(lua_State* L) {
    InstanceRef inst = self(L);
    const api::Member& member = checkOwnProperty(L, *inst, "IsPropertyModified");
    if (std::string why = refusal(L, member, "read"); !why.empty()) {
        const size_t at = why.find(" read '");
        raiseError(L, why.substr(0, at) + " call IsPropertyModified() on " + inst->cls->name + "." + member.name +
                          why.substr(why.find(" (lacking")));
    }
    std::string_view property = member.name;
    bool modified = false;
    if (property == "Name" || property == "name") {
        const Variant* probed = probedDefault(*inst->cls, "Name");
        const std::string* initial = probed ? std::get_if<std::string>(probed) : nullptr;
        modified = inst->name != (initial ? *initial : std::string(inst->cls->name));
    } else if (property == "Archivable" || property == "archivable") {
        modified = !inst->archivable;
    } else if (property != "Parent" && property != "ClassName") {
        modified = dt::repr(readProperty(inst, member.name)) != dt::repr(readProperty(newLike(*inst), member.name));
    }
    lua_pushboolean(L, modified);
    return 1;
}

int resetPropertyToDefault(lua_State* L) {
    InstanceRef inst = self(L);
    const api::Member& member = checkOwnProperty(L, *inst, "ResetPropertyToDefault");
    const std::string_view name = member.name;
    if (name == "Name") {
        setProperty(L, inst, "Name", std::string(inst->cls->name));
        return 0;
    }
    const InstanceRef fresh = newLike(*inst);
    if (name == "Parent" || (member.flags & api::kReadOnly) || copyComputed(L, inst, member.name, fresh))
        return 0;
    if (member.type.category == api::TypeCategory::Class)
        setProperty(L, inst, name, InstanceRef{});
    else if (const Variant initial = readProperty(fresh, member.name); initial.index() != 0)
        setProperty(L, inst, name, initial);
    else if (inst->properties.erase(keyOf(*inst, member)))
        tellPropertyChanged(L, inst, member.name);
    if (name == "NodeType" && inst->isA("AnimationNodeDefinition"))
        resetPins(L, inst);
    return 0;
}

// made by Prostone - leakd.fr
bool hasTag(const Instance& inst, const std::string& tag) {
    return std::find(inst.tags.begin(), inst.tags.end(), tag) != inst.tags.end();
}

std::string cText(std::string s) {
    s.resize(std::min(s.size(), s.find('\0')));
    return s;
}

void tagUsed(lua_State* L, const std::string& tag, bool added, const std::vector<InstanceRef>& moved) {
    Env& env = envOf(L);
    const char* event = added ? "TagAdded" : "TagRemoved";
    const InstanceRef collection = env.game->findFirstChildOfClass("CollectionService");
    if (!collection || !listensTo(*collection, event))
        return;
    for (const std::weak_ptr<Instance>& weak : env.instances)
        if (InstanceRef other = weak.lock(); other && hasTag(*other, tag) && std::find(moved.begin(), moved.end(), other) == moved.end()
            && other->isDescendantOf(env.game.get()))
            return;
    fire(L, collection, event, {tag});
}

void addTagTo(lua_State* L, const InstanceRef& inst, const std::string& given) {
    const std::string tag = cText(given);
    if (hasTag(*inst, tag))
        return;
    Env& env = envOf(L);
    if (!fitsMemory(L, env, tag.size() + kKept))
        raiseError(L, "not enough memory");
    holds(env, *inst, 0, tag.size() + kKept);
    inst->tags.insert(std::upper_bound(inst->tags.begin(), inst->tags.end(), tag), tag);
    collectionsTouched(L);
    stylesTouched(L);
    if (inst->isDescendantOf(env.game.get())) {
        tagSignal(L, inst, tag, true);
        tagUsed(L, tag, true, {inst});
    }
}

void removeTagFrom(lua_State* L, const InstanceRef& inst, const std::string& tag) {
    auto it = std::find(inst->tags.begin(), inst->tags.end(), tag);
    if (it == inst->tags.end())
        return;
    holds(envOf(L), *inst, tag.size() + kKept, 0);
    inst->tags.erase(it);
    collectionsTouched(L);
    stylesTouched(L);
    if (!hasTag(*inst, tag) && inst->isDescendantOf(envOf(L).game.get())) {
        tagSignal(L, inst, tag, false);
        tagUsed(L, tag, false, {});
    }
}

// LeakD Env Logger
void pushStrings(lua_State* L, const std::vector<std::string>& list) {
    lua_createtable(L, int(list.size()), 0);
    int i = 0;
    for (const std::string& s : list) {
        lua_pushlstring(L, s.data(), s.size());
        lua_rawseti(L, -2, ++i);
    }
}

int addTag(lua_State* L) {
    addTagTo(L, self(L), checkString(L, 2));
    return 0;
}

int removeTag(lua_State* L) {
    removeTagFrom(L, self(L), checkString(L, 2));
    return 0;
}

int hasTagMethod(lua_State* L) {
    lua_pushboolean(L, hasTag(*self(L), checkString(L, 2)));
    return 1;
}

int getTags(lua_State* L) {
    pushStrings(L, self(L)->tags);
    return 1;
}

int collectionAddTag(lua_State* L) {
    InstanceRef inst = checkObject(L, 2);
    addTagTo(L, inst, checkString(L, 3));
    return 0;
}

int collectionRemoveTag(lua_State* L) {
    InstanceRef inst = checkObject(L, 2);
    removeTagFrom(L, inst, checkString(L, 3));
    return 0;
}

int collectionHasTag(lua_State* L) {
    InstanceRef inst = checkObject(L, 2);
    lua_pushboolean(L, hasTag(*inst, checkString(L, 3)));
    return 1;
}

// by LeakD
int collectionGetTags(lua_State* L) {
    pushStrings(L, checkObject(L, 2)->tags);
    return 1;
}

template <class Visit>
void forEachInGame(Env& env, Visit visit) {
    for (auto weak = env.instances.rbegin(); weak != env.instances.rend(); ++weak)
        if (InstanceRef inst = weak->lock())
            if (!inst->tags.empty() && inst->isDescendantOf(env.game.get()))
                visit(inst);
}

int collectionGetTagged(lua_State* L) {
    std::string tag = checkString(L, 2);
    std::vector<InstanceRef> list;
    auto look = [&](const InstanceRef& inst) {
        if (hasTag(*inst, tag))
            list.push_back(inst);
    };
    forEachInGame(envOf(L), look);
    if (list.empty() && suppose::nothingTagged(L, tag))
        forEachInGame(envOf(L), look);
    pushInstances(L, list);
    return 1;
}

int collectionGetAllTags(lua_State* L) {
    std::vector<std::string> tags;
    std::unordered_set<std::string> seen;
    const auto add = [&](const std::string& tag) {
        if (seen.insert(tag).second)
            tags.push_back(tag);
    };
    forEachInGame(envOf(L), [&](const InstanceRef& inst) {
        for (const std::string& tag : inst->tags)
            add(tag);
    });
    for (const auto& [name, _] : self(L)->signals)
        for (const std::string_view kind : {"Added:", "Removed:"})
            if (name.starts_with(kind))
                add(name.substr(kind.size()));
    pushStrings(L, tags);
    return 1;
}

// Discord: prostone_hel - leakd.fr
bool isCollected(const api::Class* cls) {
    static const api::Class* const kept[] = {api::findClass("Configuration"), api::findClass("CustomEvent"),
        api::findClass("CustomEventReceiver"), api::findClass("Dialog"), api::findClass("VehicleSeat")};
    return std::find(std::begin(kept), std::end(kept), cls) != std::end(kept);
}

int getCollection(lua_State* L) {
    const std::string name = checkString(L, 2);
    std::vector<InstanceRef> list;
    if (const api::Class* cls = api::findClass(name); cls && isCollected(cls))
        for (const std::weak_ptr<Instance>& weak : envOf(L).instances)
            if (InstanceRef inst = weak.lock(); inst && inst->cls == cls && inst->isDescendantOf(envOf(L).game.get()))
                list.push_back(inst);
    pushInstances(L, list);
    return 1;
}

int instanceAddedSignal(lua_State* L) {
    std::string tag = checkString(L, 2);
    pushSignal(L, instanceSignal(self(L), "Added:" + tag));
    return 1;
}

int instanceRemovedSignal(lua_State* L) {
    std::string tag = checkString(L, 2);
    pushSignal(L, instanceSignal(self(L), "Removed:" + tag));
    return 1;
}

[[noreturn]] void invalidService(lua_State* L, const std::string& name) {
    raiseError(L, "'" + name + "' is not a valid Service name");
}

bool unknownOnClient(const std::string& name) {
    static const std::string_view unknown[] = {
        "ActivityHistoryEventService", "AnimationFromVideoCreatorStudioService", "AnnotationsService",
        "AssetImportService", "AssetManagerService", "AvatarImportService", "BranchService", "CalloutService",
        "ChangeHistoryStreamingService", "CloudCRUDService", "CloudExecutionService", "CollaboratorsService",
        "ComputeFunctionEditingService", "ComputeFunctionService", "CoreScriptDebuggingManagerHelper", "CreationDBService",
        "CrossDMCommandService", "CrossDMScriptChangeListener", "DebuggablePluginWatcher", "DebuggerConnectionManager",
        "DebuggerUIService", "DraftsService", "DraggerService", "EditorSourceService", "ExplorerServiceVisibilityService",
        "FacialAnimationRecordingService", "FileSyncReplicationService", "InstanceFileSyncService", "LanguageService",
        "LegacyStudioBridge", "LiveScriptingService", "LiveSyncService", "LuauScriptAnalyzerService",
        "MaterialGenerationService", "MetaBreakpointManager", "PackageUIService", "PlacesService",
        "PluginConnectionService", "PluginManagementService", "PluginPolicyService", "PluginService",
        "RemoteCommandService", "RemoteCursorService", "RibbonNotificationService", "ScriptChangeService",
        "ScriptCloneWatcher", "ScriptCloneWatcherHelper", "ScriptCommitService", "ScriptDiagnosticsService",
        "ScriptEditorService", "ScriptScannerService", "SelectionHighlightManager", "ServiceVisibilityService",
        "SessionStorage", "StartPageService", "StudioAssetService", "StudioCameraService", "StudioCaptureService",
        "StudioDeviceEmulatorService", "StudioDeviceSimulatorService", "StudioPublishService",
        "StudioScriptDebugEventListener", "StudioSdkService", "StudioService", "StudioTestService", "StudioUserService",
        "StudioWidgetsService", "TeamCreatePublishService", "TeamCreateService", "TemporaryScriptService",
        "TextureGenerationService", "ToastNotificationService", "TutorialService", "UniqueIdLookupService",
        "VRStatusService"};
    return std::binary_search(std::begin(unknown), std::end(unknown), std::string_view(name));
}

// by LeakD - leakd.fr
int getServiceMethod(lua_State* L) {
    InstanceRef provider = self(L);
    std::string name = cText(checkString(L, 2));
    Env& env = envOf(L);
    const api::Class* cls = api::findClass(name);
    if (!provider->isA("DataModel")) {
        if (!cls)
            invalidService(L, name);
        InstanceRef found = provider->findFirstChildOfClass(name);
        if (!found && env.game && env.game->findFirstChildOfClass(name)) {
            lua_pushnil(L);
            return 1;
        }
        return pushFound(L, found ? found : make(env, provider, cls->name));
    }
    if (name == "CloudLocalizationTable" || name == "NavigationService") {
        lua_pushnil(L);
        return 1;
    }
    if (name == api::kRootClass) {
        lua_pushnil(L);
        return 1;
    }
    if (!cls || !(cls->flags & api::kService) || unknownOnClient(name))
        invalidService(L, name);
    const bool there = env.game && env.game->findFirstChildOfClass(name);
    InstanceRef service = getService(env, name);
    if (service && !there)
        for (const char* event : {"DescendantAdded", "ChildAdded", "ServiceAdded"})
            fire(L, env.game, event, {service});
    if (service && !isVisible(L, *service))
        service = nullptr;
    return pushFound(L, service);
}

int findService(lua_State* L) {
    std::string name = cText(checkString(L, 2));
    const api::Class* cls = api::findClass(name);
    if (name.empty() || (self(L)->isA("DataModel") && unknownOnClient(name)))
        invalidService(L, name);
    InstanceRef found = self(L)->findFirstChildOfClass(name);
    if (self(L)->isA("DataModel") && name == "CloudLocalizationTable")
        found = nullptr;
    else if (!found && self(L)->isA("DataModel") && (!cls || !(cls->flags & api::kService)) && name != api::kRootClass)
        invalidService(L, name);
    if (found && !isVisible(L, *found))
        found = nullptr;
    return pushFound(L, found);
}

// leakd.fr
int isLoaded(lua_State* L) {
    lua_pushboolean(L, true);
    return 1;
}

int bindToClose(lua_State* L) {
    checkFunction(L, 2);
    raiseError(L, "BindToClose can only be called on the server.");
}

}

void openInstanceMethods(Env& env) {
    registerMethod("Object", "IsA", isA);
    registerMethod("Object", "GetPropertyChangedSignal", getPropertyChangedSignal);

    registerMethod("Instance", "FindFirstChild", findFirstChild);
    registerMethod("Instance", "FindFirstChildOfClass", findFirstChildOfClass);
    registerMethod("Instance", "FindFirstChildWhichIsA", findFirstChildWhichIsA);
    registerMethod("Instance", "FindFirstDescendant", findFirstDescendant);
    registerMethod("Instance", "FindFirstAncestor", findFirstAncestor);
    registerMethod("Instance", "FindFirstAncestorOfClass", findFirstAncestorOfClass);
    registerMethod("Instance", "FindFirstAncestorWhichIsA", findFirstAncestorWhichIsA);
    registerMethod("Instance", "GetChildren", getChildren);
    registerMethod("Instance", "GetDescendants", getDescendants);
    registerMethod("Instance", "GetFullName", getFullName);
    registerMethod("Instance", "GetDebugId", getDebugId);
    registerMethod("Instance", "GetActor", getActor);
    registerMethod("Instance", "IsAncestorOf", isAncestorOf);
    registerMethod("Instance", "IsDescendantOf", isDescendantOf);
    registerMethod("Instance", "Clone", clone);
    registerMethod("Instance", "Destroy", destroyMethod);
    registerMethod("Instance", "Remove", removeMethod);
    registerMethod("Instance", "ClearAllChildren", clearAllChildren);
    registerMethod("Instance", "WaitForChild", waitForChild, resumedChild);
    registerMethod("Instance", "GetAttribute", getAttribute);
    registerMethod("Instance", "GetAttributes", getAttributes);
    registerMethod("Instance", "SetAttribute", setAttribute);
    registerMethod("Instance", "GetAttributeChangedSignal", getAttributeChangedSignal);
    registerMethod("Instance", "IsPropertyModified", isPropertyModified);
    registerProperty(
        "Instance", "UniqueId",
        [](lua_State* L, const InstanceRef&) { lua_pushstring(L, "00000000-0000-0000-0000-000000000000"); }, nullptr);
    registerMethod("Instance", "ResetPropertyToDefault", resetPropertyToDefault);
    registerMethod("Instance", "AddTag", addTag);
    registerMethod("Instance", "RemoveTag", removeTag);
    registerMethod("Instance", "HasTag", hasTagMethod);
    registerMethod("Instance", "GetTags", getTags);

// by Prostone
    registerMethod("CollectionService", "AddTag", collectionAddTag);
    registerMethod("CollectionService", "RemoveTag", collectionRemoveTag);
    registerMethod("CollectionService", "HasTag", collectionHasTag);
    registerMethod("CollectionService", "GetTags", collectionGetTags);
    registerMethod("CollectionService", "GetTagged", collectionGetTagged);
    registerMethod("CollectionService", "GetAllTags", collectionGetAllTags);
    registerMethod("CollectionService", "GetCollection", getCollection);
    registerMethod("CollectionService", "GetInstanceAddedSignal", instanceAddedSignal);
    registerMethod("CollectionService", "GetInstanceRemovedSignal", instanceRemovedSignal);

    registerMethod("ServiceProvider", "GetService", getServiceMethod);
    registerMethod("ServiceProvider", "FindService", findService);
    registerMethod("DataModel", "IsLoaded", isLoaded);
    registerMethod("DataModel", "BindToClose", bindToClose);
    keepConstructor(env, &kCapabilitiesKey, "SecurityCapabilities", "new");
    registerProperty("Instance", "Capabilities", getCapabilities, setCapabilities);
}

bool listensTo(const Instance& inst, const char* event) {
    auto it = inst.signals.find(event);
    return it != inst.signals.end() && it->second->hasListeners();
}

namespace {

struct Tree {
    std::vector<InstanceRef> nodes;
    std::vector<size_t> parent, count;
    std::vector<size_t> last;
    std::vector<size_t> heard;

    explicit Tree(const InstanceRef& root) {
        std::vector<std::pair<InstanceRef, size_t>> stack{{root, 0}};
        std::vector<size_t> depth;
        while (!stack.empty()) {
            auto [node, above] = std::move(stack.back());
            stack.pop_back();
            size_t at = nodes.size();
            depth.push_back(at ? depth[above] + 1 : 0);
            parent.push_back(above);
            for (auto it = node->children.rbegin(); it != node->children.rend(); ++it)
                stack.emplace_back(*it, at);
            if (listensTo(*node, "AncestryChanged"))
                heard.push_back(at);
            nodes.push_back(std::move(node));
        }
        count.assign(nodes.size(), 1);
        for (size_t i = nodes.size(); i-- > 1;)
            count[parent[i]] += count[i];
        for (size_t i = 0; i < nodes.size(); ++i)
            last.push_back(i + count[i] - 1 - depth[i]);
    }

// made by Prostone - leakd.fr
    void fireAncestry(lua_State* L, size_t i, const InstanceRef& newParent) const {
        auto from = std::lower_bound(heard.begin(), heard.end(), i);
        std::vector<size_t> order(from, std::lower_bound(from, heard.end(), i + count[i]));
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return last[a] < last[b]; });
        for (size_t k : order) {
            if (envOf(L).expired())
                return;
            fire(L, nodes[k], "AncestryChanged", {nodes[i], newParent});
        }
    }
};

}

void ancestryChanged(lua_State* L, const InstanceRef& moved, const InstanceRef& newParent) {
    Tree(moved).fireAncestry(L, 0, newParent);
}

void detachBelow(lua_State* L, const InstanceRef& root, bool destroying) {
    if (root->children.empty())
        return;
    const Tree tree(root);
    auto detach = [&](size_t i) {
        const InstanceRef &child = tree.nodes[i], &parent = tree.nodes[tree.parent[i]];
        const bool raise = L && !envOf(L).expired();
        if (raise) {
            if (destroying)
                fire(L, child, "Destroying", {});
            if (listensTo(*parent, "DescendantRemoving"))
                for (size_t k = i; k < i + tree.count[i] && !envOf(L).expired(); ++k)
                    fire(L, parent, "DescendantRemoving", {tree.nodes[k]});
            fire(L, parent, "ChildRemoved", {child});
        }
        child->parent.reset();
        if (raise) {
            tree.fireAncestry(L, i, nullptr);
            fireChanged(L, child, "Parent");
        }
    };
    if (destroying) {
        for (size_t i = 1; i < tree.nodes.size(); ++i)
            detach(i);
    } else {
        std::vector<size_t> next{0};
        while (!next.empty()) {
            size_t i = next.back();
            next.pop_back();
            if (i)
                detach(i);
            for (size_t c = i + 1; c < i + tree.count[i]; c += tree.count[c])
                next.push_back(c);
        }
    }
    for (const InstanceRef& node : tree.nodes)
        node->children.clear();
    guiScreensMoved();
    partsHaveMoved();
    humanoidsMoved();
    PropertyTable::assemblyChanged();
    if (L && std::any_of(tree.nodes.begin() + 1, tree.nodes.end(), [](const InstanceRef& i) { return i->isA("GuiBase2d") || i->isA("UIBase"); }))
        guiDetached(L, tree.nodes);
}

// LeakD Env Logger
void subtreeMoved(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to) {
    jointsMoved(L, subtree);
    audioMoved(L, subtree);
    pathMoved(L, subtree.front());
    guiMoved(L, subtree, from);
    styleLinksMoved(L, subtree);
    actionsMoved(L, subtree);
    cameraMoved(L, subtree);
    if (to) {
        promptsMoved(envOf(L), subtree);
        explosionsMoved(L, subtree);
    }
    skyMoved(L, subtree.front(), from, to);
    collectionsTouched(L);
    if (subtree.front()->isA("Tool"))
        toolMoved(L, subtree.front(), from, to);
    else if (subtree.front()->isA("Team"))
        teamMoved(L);
}

int tagsCross(Env& env, const std::vector<InstanceRef>& subtree, const InstanceRef& from, const InstanceRef& to) {
    if (std::all_of(subtree.begin(), subtree.end(), [](const InstanceRef& i) { return i->tags.empty() && !isCollected(i->cls); }))
        return 0;
    const auto inGame = [&](const InstanceRef& p) { return p && (p == env.game || p->isDescendantOf(env.game.get())); };
    return int(inGame(to)) - int(inGame(from));
}

void tagsTold(lua_State* L, const std::vector<InstanceRef>& subtree, bool entered) {
    for (const InstanceRef& i : subtree) {
        if (isCollected(i->cls))
            fire(L, getService(envOf(L), "CollectionService"), entered ? "ItemAdded" : "ItemRemoved", {i});
        for (const std::string& tag : std::vector<std::string>(i->tags))
            tagSignal(L, i, tag, entered);
    }
}

void tagsUsed(lua_State* L, const std::vector<InstanceRef>& subtree, bool entered) {
    std::set<std::string> tags;
    for (const InstanceRef& i : subtree)
        tags.insert(i->tags.begin(), i->tags.end());
    for (const std::string& tag : tags)
        tagUsed(L, tag, entered, subtree);
}

}

// by LeakD
