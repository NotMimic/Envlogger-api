// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/services/common.h"

#include <algorithm>
#include <cstdlib>
#include <set>

namespace rbx::services {
namespace {

namespace math = dt::math;

int nothing(lua_State*) { return 0; }

int emptyList(lua_State* L) {
    lua_newtable(L);
    return 1;
}

template <bool Value>
int always(lua_State* L) {
    lua_pushboolean(L, Value);
    return 1;
}

template <int Value>
int number(lua_State* L) {
    lua_pushnumber(L, Value);
    return 1;
}

struct Sender {
    float value = 0;
    std::vector<std::weak_ptr<Instance>> receivers;
};

struct Receiver {
    std::weak_ptr<Instance> source;
    float value = 0;
};

std::vector<InstanceRef> receiversOf(const InstanceRef& event) {
    std::vector<InstanceRef> out;
    for (const std::weak_ptr<Instance>& weak : stateOf<Sender>(event).receivers)
        if (InstanceRef receiver = weak.lock(); receiver && !receiver->destroyed)
            out.push_back(std::move(receiver));
    return out;
}

// leakd.fr
void hears(lua_State* L, const InstanceRef& receiver, float value) {
    if (std::exchange(stateOf<Receiver>(receiver).value, value) != value)
        fire(L, receiver, "SourceValueChanged", {double(value)});
}

void leave(lua_State* L, const InstanceRef& receiver) {
    InstanceRef source = stateOf<Receiver>(receiver).source.lock();
    stateOf<Receiver>(receiver).source.reset();
    if (!source)
        return;
    std::erase_if(stateOf<Sender>(source).receivers,
        [&](const std::weak_ptr<Instance>& weak) { return weak.expired() || weak.lock() == receiver; });
    fire(L, source, "ReceiverDisconnected", {receiver});
    fire(L, receiver, "EventDisconnected", {source});
}

bool sourceRule(lua_State* L, const InstanceRef& receiver, Variant& value) {
    const InstanceRef* given = std::get_if<InstanceRef>(&value);
    InstanceRef next = given && *given && (*given)->isA("CustomEvent") && !(*given)->destroyed ? *given : nullptr;
    if (next && next == stateOf<Receiver>(receiver).source.lock())
        return true;
    const bool nothing = !given || !*given;
    leave(L, receiver);
    if (nothing)
        hears(L, receiver, 0);
    if (next) {
        stateOf<Sender>(next).receivers.push_back(receiver);
        stateOf<Receiver>(receiver).source = next;
        hears(L, receiver, stateOf<Sender>(next).value);
        fire(L, next, "ReceiverConnected", {receiver});
        fire(L, receiver, "EventConnected", {next});
    }
    value = next;
    return true;
}

int attachedReceivers(lua_State* L) {
    pushInstances(L, receiversOf(self(L)));
    return 1;
}

int setEventValue(lua_State* L) {
    InstanceRef event = self(L);
    const float value = std::clamp(float(checkNumber(L, 2)), 0.0f, 1.0f);
    stateOf<Sender>(event).value = value;
    for (const InstanceRef& receiver : receiversOf(event))
        hears(L, receiver, value);
    return 0;
}

// by Prostone
int currentValue(lua_State* L) {
    lua_pushnumber(L, stateOf<Receiver>(self(L)).value);
    return 1;
}

struct Buttons {
    std::set<std::string> bound;
};

std::string buttonAt(lua_State* L) { return dt::repr(*dt::toVariant(L, 2)); }

int bindButton(lua_State* L) {
    std::set<std::string>& bound = stateOf<Buttons>(self(L)).bound;
    if (bound.size() < 1000)
        bound.insert(buttonAt(L));
    return 0;
}

int unbindButton(lua_State* L) {
    stateOf<Buttons>(self(L)).bound.erase(buttonAt(L));
    return 0;
}

int getButton(lua_State* L) {
    if (!stateOf<Buttons>(self(L)).bound.count(buttonAt(L)))
        raiseError(L, "Button has not been bound. Call BindButton first.");
    lua_pushboolean(L, false);
    return 1;
}

struct Persistent {
    bool forMe = false;
};

template <bool Added>
int setPersistent(lua_State* L) {
    InstanceRef player = lua_isnoneornil(L, 2) ? nullptr : checkObject(L, 2);
    if (!player || !player->isA("Player"))
        raiseError(L, "PersistentPerPlayer player not specified.");
    if (player == localPlayer(envOf(L)) && !self(L)->isA("WorldRoot"))
        stateOf<Persistent>(self(L)).forMe = Added;
    return 0;
}

int getPersistentPlayers(lua_State* L) {
    std::vector<InstanceRef> players;
    if (!self(L)->isA("WorldRoot") && stateOf<Persistent>(self(L)).forMe)
        players.push_back(localPlayer(envOf(L)));
    pushInstances(L, players);
    return 1;
}

// made by Prostone - leakd.fr
int getRenderCFrame(lua_State* L) {
    dt::push(L, partCFrame(*self(L)));
    return 1;
}

int bindToSummaries(lua_State* L) {
    checkFunction(L, 2);
    InstanceRef part = self(L), world = getService(envOf(L), "Workspace");
    if (!part->isDescendantOf(world.get()))
        raiseError(L, "BasePart:BindToCollisionSummaries() - part must be in Workspace");
    connectFunction(L, instanceSignal(part, "CollisionSummaries"), 2);
    return 1;
}

int applySpecificImpulse(lua_State* L) {
    InstanceRef board = self(L);
    const Vector3 impulse = checkVector(L, 2);
    Variant velocity = readProperty(board, "AssemblyLinearVelocity");
    if (const Vector3* now = std::get_if<Vector3>(&velocity); now && !flag(*board, "Anchored"))
        writeProperty(L, board, "AssemblyLinearVelocity", math::add(*now, impulse));
    return 0;
}

int sense(lua_State*) { return 0; }

int addDragConstraint(lua_State* L) {
    checkFunction(L, 3);
    connectFunction(L, instanceSignal(self(L), "ConstraintFunction"), 3);
    return 1;
}

int keepFunction(lua_State* L) {
    checkFunction(L, 2);
    setCallback(L, self(L), threadInfo(L).current->debugName, 2);
    return 0;
}

int referenceFrame(lua_State* L) {
    InstanceRef reference = link(*self(L), "ReferenceInstance");
    dt::push(L, reference && (reference->isA("PVInstance") || reference->isA("Attachment")) ? worldPivot(reference) : CFrame{});
    return 1;
}

int getTrackParameter(lua_State* L) {
    pushCallback(L, *self(L), ("Parameter:" + checkString(L, 2)).c_str());
    return 1;
}

// LeakD Env Logger
int setTrackParameter(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    InstanceRef track = self(L);
    const std::string name = "Parameter:" + checkString(L, 2);
    if (toInstance(L, 3) || (track->callbacks.size() > 1000 && !track->callbacks.count(name)))
        return 0;
    if (lua_type(L, 3) == LUA_TNUMBER && !std::isfinite(lua_tonumber(L, 3))) {
        lua_pushnumber(L, 0);
        lua_replace(L, 3);
    }
    keepValue(L, track, name, 3);
    return 0;
}

int newTable(lua_State* L) {
    lua_newtable(L);
    return 1;
}

int stepAnimations(lua_State* L) {
    const double seconds = checkNumber(L, 2);
    Quietly quietly(L);
    lua_getfield(L, 1, "GetPlayingAnimationTracks");
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
    std::vector<InstanceRef> tracks;
    for (int i = 1, n = lua_objlen(L, -1); i <= n; ++i, lua_pop(L, 1)) {
        lua_rawgeti(L, -1, i);
        if (InstanceRef track = toInstance(L, -1))
            tracks.push_back(track);
    }
    for (const InstanceRef& track : tracks)
        setProperty(L, track, "TimePosition", services::number(*track, "TimePosition") + seconds * services::number(*track, "Speed"));
    return 0;
}

int loadRigFrom(lua_State* L) {
    lua_pushboolean(L, checkObject(L, 2)->isA("Model"));
    return 1;
}

struct Fingers {
    Vector3 controls[5];
};

// by LeakD
int getFingerControl(lua_State* L) {
    const double index = checkNumber(L, 2, "int");
    dt::push(L, index >= 1 && index <= 5 ? stateOf<Fingers>(self(L)).controls[int(index) - 1] : Vector3{});
    return 1;
}

int setFingerControl(lua_State* L) {
    const double index = checkNumber(L, 2, "int");
    const Vector3 v = checkVector(L, 3);
    if (index >= 1 && index <= 5)
        stateOf<Fingers>(self(L)).controls[int(index) - 1] = {std::clamp(v.x, 0.0f, 1.0f), std::clamp(v.y, -1.0f, 1.0f), std::clamp(v.z, -1.0f, 1.0f)};
    return 0;
}

int getFingerTip(lua_State* L) {
    dt::push(L, Vector3{});
    return 1;
}

int setJoint(lua_State* L) {
    const std::string label = checkEnum(L, 2, "RigLabel")->name;
    InstanceRef digits = self(L), joint = lua_isnoneornil(L, 3) ? nullptr : checkObject(L, 3);
    const api::Member* member = digits->cls->findMember(label);
    if (member && member->kind == api::MemberKind::Property)
        setProperty(L, digits, label, joint);
    return 0;
}

int appliedMakeup(lua_State* L) {
    InstanceRef makeup = self(L), description = makeup->parent.lock();
    if (!description || !description->isA("HumanoidDescription"))
        raiseError(L, "MakeupDescription is not parented to a HumanoidDescription. Did you call ApplyDescription()?");
    InstanceRef humanoid = description->parent.lock();
    if (!humanoid || !humanoid->isA("Humanoid"))
        raiseError(L, "MakeupDescription is not parented to a Humanoid. Did you call ApplyDescription()?");
    pushInstance(L, link(*makeup, "Instance"));
    return 1;
}

int setCageMesh(lua_State* L) {
    InstanceRef deformer = self(L);
    if (std::optional<Variant> content = dt::convert(L, 2, api::ValueType{api::TypeCategory::DataType, "Content"}))
        setProperty(L, deformer, "CageMeshContent", *content);
    if (!lua_isnoneornil(L, 3))
        setProperty(L, deformer, "CageOrigin", checkCFrame(L, 3));
    return 0;
}

// Discord: prostone_hel - leakd.fr
int deformedCFrame(lua_State* L) {
    InstanceRef part = self(L)->parent.lock();
    const CFrame original = checkCFrame(L, 2);
    if (!part || !part->isA("MeshPart") || !(part->findFirstChildOfClass("WrapTarget") || part->findFirstChildOfClass("WrapLayer")))
        raiseError(L, "WrapDeformer:GetDeformedCFrameAsync(): WrapDeformer has no WrapTarget. Must be parented to a MeshPart with a WrapTarget or "
                      "WrapLayer.");
    dt::push(L, original);
    return yieldWith(L, 0.05, 1);
}

int loadVideo(lua_State* L) {
    dt::push(L, enumValue("AssetFetchStatus", "Failure"));
    return yieldWith(L, 0.1, 1);
}

int playVideo(lua_State* L) {
    fire(L, self(L), "PlayFailed", {enumValue("AssetFetchStatus", "Failure")});
    return 0;
}

int unloadVideo(lua_State* L) {
    setProperty(L, self(L), "TimePosition", 0.0);
    return 0;
}

constexpr const char *kCageOrigin = "CageOrigin", *kImportOrigin = "ImportOrigin", *kReferenceOrigin = "ReferenceOrigin";
template <const char* const* Origin>
void originInWorld(lua_State* L, const InstanceRef& wrap) {
    const InstanceRef part = wrap->parent.lock();
    const CFrame origin = cframeOf(*wrap, *Origin);
    dt::push(L, part && part->isA("BasePart") ? dt::math::compose(cframeOf(*part, "CFrame"), origin) : origin);
}

struct Topbar {
    double transparency = 0.5;
};

int setTopbarTransparency(lua_State* L) {
    const double given = checkNumber(L, 2);
    double& kept = stateOf<Topbar>(self(L)).transparency;
    const double next = given > 0 ? std::min(given, 1.0) : 0;
    if (next == kept)
        return 0;
    kept = next;
    fire(L, self(L), "TopbarTransparencyChangedSignal", {next});
    return 0;
}

// by LeakD - leakd.fr
int readDocument(lua_State* L) {
    if (!self(L)->isDescendantOf(envOf(L).game.get()))
        raiseError(L, "TextDocument:ReadAsync requires the TextDocument to be in a DataModel.");
    lua_pushliteral(L, "");
    return yieldWith(L, 0.1, 1);
}

int setMetadata(lua_State* L) {
    pushCopy(L, 2, 0);
    keepValue(L, self(L), "Metadata", -1);
    return 0;
}

int getMetadata(lua_State* L) {
    if (pushCallback(L, *self(L), "Metadata"))
        pushCopy(L, -1, 0);
    else
        lua_newtable(L);
    return 1;
}

std::string overrideOf(lua_State* L, const char* method) {
    const std::string material = checkEnum(L, 2, "Material")->name;
    if (!self(L)->cls->findMember(material + "Name"))
        raiseError(L, std::string(method) + " failed: Material '" + material + "' is not supported.");
    return material;
}

std::string overrideName(const Instance& service, const std::string& material) {
    const auto given = service.properties.find(material + "Name");
    const std::string* name = given == service.properties.end() ? nullptr : std::get_if<std::string>(&given->second);
    return name ? *name : material;
}

bool overrideKnown(const Instance& service, const EnumValue& material, const std::string& name) {
    if (name.empty() || name == material.item->name)
        return true;
    std::vector<InstanceRef> below;
    service.collectDescendants(below);
    return std::any_of(below.begin(), below.end(), [&](const InstanceRef& variant) {
        return variant->isA("MaterialVariant") && variant->name == name && enumNumber(*variant, "BaseMaterial") == material.item->value;
    });
}

thread_local bool overridden = false;

// leakd.fr
const Instance* variantNamed(const Instance& service, int material, const std::string& name) {
    std::vector<InstanceRef> below;
    service.collectDescendants(below);
    const auto found = std::find_if(below.begin(), below.end(), [&](const InstanceRef& variant) {
        return variant->isA("MaterialVariant") && variant->name == name && enumNumber(*variant, "BaseMaterial") == material;
    });
    return found == below.end() ? nullptr : found->get();
}

int getBaseMaterialOverride(lua_State* L) {
    const std::string material = overrideOf(L, "GetBaseMaterialOverride");
    const std::string shown = overrideName(*self(L), material);
    lua_pushlstring(L, shown.data(), shown.size());
    return 1;
}

int setBaseMaterialOverride(lua_State* L) {
    const std::string material = overrideOf(L, "SetBaseMaterialOverride"), name = checkString(L, 3);
    const Variant item = enumValue("Material", material.c_str());
    const EnumValue& given = std::get<EnumValue>(item);
    const bool before = overrideKnown(*self(L), given, overrideName(*self(L), material));
    self(L)->properties[material + "Name"] = name;
    overridden = overridden || name != material;
    if (overrideKnown(*self(L), given, name) != before)
        fire(L, self(L), "OverrideStatusChanged", {item});
    return 0;
}

int getMaterialVariant(lua_State* L) {
    const int material = checkEnum(L, 2, "Material")->value;
    const std::string name = checkString(L, 3);
    const Instance* variant = variantNamed(*self(L), material, name);
    pushInstance(L, variant ? std::const_pointer_cast<Instance>(variant->shared_from_this()) : nullptr);
    return 1;
}

int setUse2022Materials(lua_State* L) {
    setProperty(L, self(L), "Use2022Materials", bool(lua_toboolean(L, 2)));
    return 0;
}

int getDeviceCameraCFrame(lua_State* L) {
    InstanceRef player = lua_isnoneornil(L, 2) ? nullptr : checkObject(L, 2);
    if (!player || !player->isA("Player"))
        raiseError(L, "No player specified");
    dt::push(L, CFrame{});
    return 1;
}

// by Prostone
void notFound(lua_State* L) {
    const std::string words = "Server attribute '" + checkString(L, 2) + "' not found";
    lua_pushlstring(L, words.data(), words.size());
}
int getServerAttribute(lua_State* L) {
    lua_pushnil(L);
    notFound(L);
    return 2;
}
int setServerAttribute(lua_State* L) {
    if (lua_isnoneornil(L, 3))
        missingArgument(L, 2);
    lua_pushboolean(L, false);
    notFound(L);
    return 2;
}

int insertInstance(lua_State* L) {
    setParent(L, checkObject(L, 2), getService(envOf(L), "Workspace"));
    return 0;
}

int awardPoints(lua_State* L) {
    lua_settop(L, 3);
    lua_pushvalue(L, 3);
    lua_pushnumber(L, 0);
    return 4;
}

int emptyText(lua_State* L) {
    lua_pushliteral(L, "");
    return 1;
}

int replicatorPlayer(lua_State* L) {
    pushInstance(L, localPlayer(envOf(L)));
    return 1;
}

int deriveMessageProperties(lua_State* L) {
    InstanceRef window = self(L), out = make(envOf(L), nullptr, "ChatWindowMessageProperties", "Instance");
    for (const char* name : {"FontFace", "TextColor3", "TextSize", "TextStrokeColor3", "TextStrokeTransparency"})
        if (window->cls->findMember(name) && out->cls->findMember(name))
            out->properties[name] = readProperty(window, name);
    pushInstance(L, out);
    return 1;
}

// made by Prostone - leakd.fr
int modifierDown(lua_State* L) {
    static constexpr const char* kKeys[][2] = {
        {"LeftShift", "RightShift"}, {"LeftControl", "RightControl"}, {"LeftAlt", "RightAlt"}, {"LeftMeta", "RightMeta"}};
    const int modifier = std::clamp(checkEnum(L, 2, "ModifierKey")->value, 0, 3);
    pushInstance(L, getService(envOf(L), "UserInputService"));
    bool down = false;
    Quietly quietly(L);
    for (const char* key : kKeys[modifier]) {
        lua_getfield(L, -1, "IsKeyDown");
        lua_pushvalue(L, -2);
        dt::push(L, enumValue("KeyCode", key));
        lua_call(L, 2, 1);
        down = lua_toboolean(L, -1) || down;
        lua_pop(L, 1);
    }
    lua_pushboolean(L, down);
    return 1;
}

int undefinedFlag(lua_State* L) {
    raiseError(L, "Flag " + checkString(L, 2) + " referenced from Lua isn't defined in C++ code");
}

constexpr const char kValidationRules[] =
#include "engine/services/validation_rules.inc"
    ;

int validationRules(lua_State* L) {
    lua_newtable(L);
    const int root = lua_gettop(L);
    const auto pushKey = [L](std::string_view key) {
        const std::string name(key.substr(1));
        if (key[0] == '#')
            lua_pushnumber(L, std::atoi(name.c_str()));
        else if (const size_t dot = name.find('.'); key[0] == '@')
            dt::push(L, enumValue(name.substr(0, dot).c_str(), name.substr(dot + 1).c_str()));
        else
            lua_pushlstring(L, name.data(), name.size());
    };
    std::string_view left = kValidationRules;
    while (!left.empty()) {
        std::string_view row = left.substr(0, left.find('\n'));
        left.remove_prefix(row.size() + 1);
        const size_t equals = row.find('=');
        std::string_view path = row.substr(0, equals);
        const std::string value(row.substr(equals + 2));
        lua_pushvalue(L, root);
        for (size_t slash; (slash = path.find('/')) != std::string_view::npos; path.remove_prefix(slash + 1)) {
            pushKey(path.substr(0, slash));
            lua_pushvalue(L, -1);
            lua_rawget(L, -3);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_newtable(L);
                lua_pushvalue(L, -2);
                lua_pushvalue(L, -2);
                lua_rawset(L, -5);
            }
            lua_replace(L, -3);
            lua_pop(L, 1);
        }
        pushKey(path);
        float n[3] = {};
        const char* at = value.c_str();
        for (float& f : n) {
            char* end = nullptr;
            f = std::strtof(at, &end);
            at = *end == ',' ? end + 1 : end;
        }
        switch (row[equals + 1]) {
        case 'n': lua_pushnumber(L, std::strtod(value.c_str(), nullptr)); break;
        case 'b': lua_pushboolean(L, value == "1"); break;
        case 'v': dt::push(L, Vector3{n[0], n[1], n[2]}); break;
        case 'w': dt::push(L, Vector2{n[0], n[1]}); break;
        case 'c': dt::push(L, Color3{n[0], n[1], n[2]}); break;
        default: lua_pushlstring(L, value.data(), value.size()); break;
        }
        lua_rawset(L, -3);
        lua_settop(L, root);
    }
    return 1;
}

// LeakD Env Logger
int waitForGeneration(lua_State* L) {
    if (!self(L)->isDescendantOf(envOf(L).game.get()))
        raiseError(L, "WaitForGenerationAsync requires the ProceduralModel to be in the DataModel");
    lua_pushboolean(L, true);
    return yieldWith(L, 0.03, 1);
}

}

std::optional<PhysicalProperties> variantPhysics(const Instance& part) {
    const std::string name = text(part, "MaterialVariant");
    if (name.empty() && !overridden)
        return std::nullopt;
    const Instance* root = &part;
    for (InstanceRef above = part.parent.lock(); above; above = above->parent.lock())
        root = above.get();
    const InstanceRef service = root->isA("DataModel") ? root->findFirstChildOfClass("MaterialService") : nullptr;
    const Variant material = getProperty(part, "Material");
    const EnumValue* item = std::get_if<EnumValue>(&material);
    if (!service || !item || !item->item)
        return std::nullopt;
    const std::string base = item->item->name, other = overrideName(*service, base);
    for (const std::string& wanted : {name, other == base ? std::string() : other}) {
        const Instance* variant = wanted.empty() ? nullptr : variantNamed(*service, item->item->value, wanted);
        if (!variant)
            continue;
        const Variant given = getProperty(*variant, "CustomPhysicalProperties");
        if (const PhysicalProperties* held = std::get_if<PhysicalProperties>(&given))
            return *held;
    }
    return std::nullopt;
}

void sourcesGone(lua_State* L, const std::vector<InstanceRef>& destroyed) {
    for (const InstanceRef& event : destroyed)
        if (L && event->isA("CustomEvent") && event->state)
            for (const std::weak_ptr<Instance>& weak : std::vector<std::weak_ptr<Instance>>(stateOf<Sender>(event).receivers))
                if (InstanceRef receiver = weak.lock()) {
                    leave(L, receiver);
                    hears(L, receiver, 0);
                    receiver->properties["Source"] = InstanceRef();
                }
}

void openSmallMethods() {
    registerMethod("CustomEvent", "GetAttachedReceivers", attachedReceivers);
    registerMethod("CustomEvent", "SetValue", setEventValue);
    registerMethod("CustomEventReceiver", "GetCurrentValue", currentValue);
    registerPropertyRule("CustomEventReceiver", "Source", sourceRule);
    for (const char* name : {"BindButton", "bindButton"})
        registerMethod("Controller", name, bindButton);
    for (const char* name : {"GetButton", "getButton"})
        registerMethod("Controller", name, getButton);
    registerMethod("Controller", "UnbindButton", unbindButton);

// by LeakD
    registerMethod("Model", "AddPersistentPlayer", setPersistent<true>);
    registerMethod("Model", "RemovePersistentPlayer", setPersistent<false>);
    registerMethod("Model", "GetPersistentPlayers", getPersistentPlayers);
    registerMethod("GeneratedFolder", "SetPrimaryPart", nothing);
    registerMethod("BasePart", "GetRenderCFrame", getRenderCFrame);
    registerMethod("BasePart", "BindToCollisionSummaries", bindToSummaries);
    registerMethod("SkateboardPlatform", "ApplySpecificImpulse", applySpecificImpulse);
    registerMethod("SensorBase", "Sense", sense);
    registerMethod("ProceduralModel", "ForceGeneration", always<true>);
    registerMethod("ProceduralModel", "WaitForGenerationAsync", waitForGeneration, finishYield);

    registerMethod("DragDetector", "AddConstraintFunction", addDragConstraint);
    registerMethod("DragDetector", "SetDragStyleFunction", keepFunction);
    registerMethod("DragDetector", "SetPermissionPolicyFunction", keepFunction);
    registerMethod("DragDetector", "GetReferenceFrame", referenceFrame);
    registerMethod("DragDetector", "RestartDrag", nothing);

    registerMethod("AnimationTrack", "GetParameter", getTrackParameter);
    registerMethod("AnimationTrack", "SetParameter", setTrackParameter);
    registerMethod("AnimationTrack", "GetParameterDefaults", newTable);
    registerMethod("Animator", "StepAnimations", stepAnimations);
    registerMethod("AnimationRigData", "LoadFromModel", loadRigFrom);
    registerMethod("DigitsRigDescription", "GetFingerControl", getFingerControl);
    registerMethod("DigitsRigDescription", "SetFingerControl", setFingerControl);
    registerMethod("DigitsRigDescription", "GetFingerTip", getFingerTip);
    registerMethod("DigitsRigDescription", "SetFingerTip", nothing);
    registerMethod("DigitsRigDescription", "SetJoint", setJoint);
    registerMethod("MakeupDescription", "GetAppliedInstance", appliedMakeup);
    registerMethod("WrapDeformer", "SetCageMeshContent", setCageMesh);
    registerProperty("BaseWrap", "CageOriginWorld", originInWorld<&kCageOrigin>, nullptr);
    registerProperty("BaseWrap", "ImportOriginWorld", originInWorld<&kImportOrigin>, nullptr);
    registerProperty("WrapLayer", "ReferenceOriginWorld", originInWorld<&kReferenceOrigin>, nullptr);
    registerMethod("WrapDeformer", "GetDeformedCFrameAsync", deformedCFrame, finishYield);

    for (const char* name : {"Play", "Pause", "Stop"})
        registerMethod("AnimationPlayer", name, nothing);
    registerMethod("VideoPlayer", "LoadAsync", loadVideo, finishYield);
    registerMethod("VideoPlayer", "Play", playVideo);
    registerMethod("VideoPlayer", "Pause", nothing);
    registerMethod("VideoPlayer", "Unload", unloadVideo);
    registerMethod("TextDocument", "ReadAsync", readDocument, finishYield);

    registerMethod("DataStoreOptions", "SetExperimentalFeatures", nothing);
    for (const char* cls : {"DataStoreSetOptions", "DataStoreIncrementOptions"}) {
        registerMethod(cls, "SetMetadata", setMetadata);
        registerMethod(cls, "GetMetadata", getMetadata);
    }

// Discord: prostone_hel - leakd.fr
    registerMethod("MaterialService", "GetBaseMaterialOverride", getBaseMaterialOverride);
    registerMethod("MaterialService", "SetBaseMaterialOverride", setBaseMaterialOverride);
    registerMethod("MaterialService", "GetMaterialVariant", getMaterialVariant);
    registerMethod("MaterialService", "SetUse2022Materials", setUse2022Materials);
    registerMethod("PlayerViewService", "GetDeviceCameraCFrame", getDeviceCameraCFrame);
    registerMethod("MatchmakingService", "GetServerAttribute", getServerAttribute);
    registerMethod("MatchmakingService", "SetServerAttribute", setServerAttribute);
    registerMethod("MatchmakingService", "InitializeServerAttributesForStudio", always<true>);
    registerMethod("AvatarCreationService", "GetValidationRules", validationRules);
    registerMethod("InsertService", "ApproveAssetId", nothing);
    registerMethod("InsertService", "ApproveAssetVersionId", nothing);
    registerMethod("InsertService", "Insert", insertInstance);
    registerMethod("PointsService", "GetAwardablePoints", number<2147483647>);
    registerMethod("PointsService", "GetGamePointBalance", number<0>);
    registerMethod("PointsService", "GetPointBalance", number<0>);
    registerMethod("PointsService", "AwardPoints", awardPoints);
    registerMethod("GlobalSettings", "GetFFlag", undefinedFlag);
    registerMethod("GlobalSettings", "GetFVariable", undefinedFlag);
    registerMethod("InputObject", "IsModifierKeyDown", modifierDown);
    registerMethod("DataModel", "GetMessage", emptyText);
    registerMethod("DataModel", "GetRemoteBuildMode", always<false>);
    registerMethod("DataModel", "IsGearTypeAllowed", always<false>);
    registerMethod("NetworkReplicator", "GetPlayer", replicatorPlayer);
    registerMethod("ChatWindowConfiguration", "DeriveNewMessageProperties", deriveMessageProperties);
    for (const char* name : {"SetJoinAfterMoveInstance", "SetJoinAfterMoveTarget", "ShowPermissibleJoints", "CreateJoinAfterMoveJoints",
             "ClearJoinAfterMoveJoints"})
        registerMethod("JointsService", name, nothing);
    for (const char* name : {"LogActionEvent", "LogImpressionEvent", "LogPreferenceEvent"})
        registerMethod("RecommendationService", name, nothing);
    registerMethod("Teams", "RebalanceTeams", nothing);
    registerMethod("ReplicatedFirst", "RemoveDefaultLoadingScreen", nothing);
    for (const char* name : {"IsDefaultLoadingGuiRemoved", "IsFinishedReplicating"})
        registerMethod("ReplicatedFirst", name, always<true>);

    registerMethod("Dialog", "GetCurrentPlayers", emptyList);
    registerMethod("ParticleEmitter2D", "Emit", nothing);
    registerMethod("ParticleEmitter2D", "Clear", nothing);
    registerMethod("PlayerGui", "SetTopbarTransparency", setTopbarTransparency);
    registerMethod(
        "PlayerGui", "GetTopbarTransparency", [](lua_State* L) {
            lua_pushnumber(L, stateOf<Topbar>(self(L)).transparency);
            return 1;
        });

    registerMethod("VoiceChatInternal", "GetVoiceChatApiVersion", number<13>);
    registerMethod("VoiceChatInternal", "GetVoiceChatAvailable", number<2>);
    registerMethod("VoiceChatInternal", "IsPublishPaused", always<true>);
    registerMethod("VoiceChatInternal", "IsSubscribePaused", always<false>);
    registerMethod("VoiceChatInternal", "GetParticipants", emptyList);
    for (const char* name : {"GetMicDevices", "GetAudioProcessingSettings", "Leave", "SetMicDevice"})
        registerMethod("VoiceChatInternal", name, nothing);
    for (const char* name : {"JoinByGroupId", "JoinByGroupIdToken", "PublishPause", "SubscribePause", "SubscribePauseAll"})
        registerMethod("VoiceChatInternal", name, always<false>);
}

// by LeakD - leakd.fr
}
