// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/services/common.h"
#include "engine/services/physics_api.h"

#include <algorithm>
#include <deque>
#include <map>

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

InstanceRef partBeside(lua_State* L, const char* words) {
    InstanceRef part = checkObject(L, 2);
    if (part->parent.lock() != self(L)->parent.lock())
        raiseError(L, words);
    return part;
}

int getLimb(lua_State* L) {
    static const std::map<std::string, const char*> limbs = {
        {"Head", "Head"}, {"Torso", "Torso"}, {"UpperTorso", "Torso"}, {"LowerTorso", "Torso"},
        {"Left Arm", "LeftArm"}, {"LeftUpperArm", "LeftArm"}, {"LeftLowerArm", "LeftArm"}, {"LeftHand", "LeftArm"},
        {"Right Arm", "RightArm"}, {"RightUpperArm", "RightArm"}, {"RightLowerArm", "RightArm"}, {"RightHand", "RightArm"},
        {"Left Leg", "LeftLeg"}, {"LeftUpperLeg", "LeftLeg"}, {"LeftLowerLeg", "LeftLeg"}, {"LeftFoot", "LeftLeg"},
        {"Right Leg", "RightLeg"}, {"RightUpperLeg", "RightLeg"}, {"RightLowerLeg", "RightLeg"}, {"RightFoot", "RightLeg"},
    };
    InstanceRef part = partBeside(L, "Part is not a child of Humanoid");
    auto limb = part->isA("BasePart") ? limbs.find(part->name) : limbs.end();
    dt::push(L, enumValue("Limb", limb == limbs.end() ? "Unknown" : limb->second));
    return 1;
}

// made by Prostone - leakd.fr
int getBodyPartR15(lua_State* L) {
    InstanceRef part = partBeside(L, "Part does not have the same parent as Humanoid");
    const std::string name = part->name == "HumanoidRootPart" ? "RootPart" : part->name;
    const api::EnumItem* item = part->isA("BasePart") ? api::findEnum("BodyPartR15")->byName(name) : nullptr;
    dt::push(L, enumValue("BodyPartR15", item ? item->name : "Unknown"));
    return 1;
}

int canCollideOnDeath(lua_State* L) {
    lua_pushboolean(L, lua_toboolean(L, 3));
    return 1;
}

int velocityAtFloor(lua_State* L) {
    InstanceRef root = link(*self(L), "RootPart");
    Variant velocity = root ? readProperty(root, "AssemblyLinearVelocity") : Variant{Vector3{}};
    dt::push(L, velocity);
    return 1;
}

void rootPart(lua_State* L, const InstanceRef& humanoid) {
    InstanceRef model = humanoid->parent.lock(), root = model ? model->findFirstChild("HumanoidRootPart") : nullptr;
    const InstanceRef kept = link(*humanoid, "RootPart");
    pushInstance(L, root && root->isA("BasePart") ? root : kept && model && kept->isDescendantOf(model.get()) ? kept : nullptr);
}

InstanceRef rootOf(lua_State* L, const InstanceRef& humanoid) {
    InstanceRef model = humanoid->parent.lock(), root = model ? model->findFirstChild("HumanoidRootPart") : nullptr;
    if (!root)
        raiseError(L, "Humanoid has no HumanoidRootPart.");
    return root;
}

InstanceRef jointIn(lua_State* L, const InstanceRef& part, const char* cls, const std::string& name) {
    for (const InstanceRef& child : part->children)
        if (child->isA(cls) && child->name == name)
            return child;
    InstanceRef joint = make(envOf(L), nullptr, cls, name.c_str());
    return joint;
}

InstanceRef jointRotation(lua_State* L, const InstanceRef& attachment, bool left) {
    if (InstanceRef there = attachment->findFirstChild("JointRotation"))
        return there;
    InstanceRef out = make(envOf(L), nullptr, "Attachment", "JointRotation");
    if (out && left) {
        CFrame turned;
        turned.r = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
        out->properties["CFrame"] = turned;
    }
    if (out)
        setParent(L, out, attachment);
    return out;
}

// LeakD Env Logger
void joinWith(lua_State* L, const char* cls, const std::string& name, const InstanceRef& part, const InstanceRef& from, const InstanceRef& to) {
    InstanceRef joint = jointIn(L, part, cls, name);
    if (!joint)
        return;
    setProperty(L, joint, "Attachment0", from);
    setProperty(L, joint, "Attachment1", to);
    if (joint->isA("AnimationConstraint"))
        setProperty(L, joint, "IsKinematic", true);
    if (joint->parent.lock() != part)
        setParent(L, joint, part);
}

void buildRig(lua_State* L, const InstanceRef& humanoid) {
    InstanceRef root = rootOf(L, humanoid), model = humanoid->parent.lock();
    constexpr std::string_view kEnd = "RigAttachment";
    std::multimap<std::string, std::pair<InstanceRef, InstanceRef>> attachments;
    std::vector<InstanceRef> reached{root};
    const std::vector<InstanceRef> parts(model->children);
    for (const InstanceRef& part : parts)
        if (part->isA("BasePart"))
            for (const InstanceRef& child : part->children)
                if (child->isA("Attachment") && child->name.size() > kEnd.size() && child->name.ends_with(kEnd))
                    attachments.emplace(child->name, std::pair{part, child});
    for (size_t at = 0; at < reached.size() && !envOf(L).expired(); ++at) {
        const InstanceRef part = reached[at];
        for (const InstanceRef& from : std::vector<InstanceRef>(part->children)) {
            if (!from->isA("Attachment"))
                continue;
            auto [begin, end] = attachments.equal_range(from->name);
            auto other = std::find_if(begin, end, [&](const auto& entry) {
                return std::find(reached.begin(), reached.end(), entry.second.first) == reached.end();
            });
            if (other == end)
                continue;
            const auto& [next, to] = other->second;
            reached.push_back(next);
            const std::string joint = from->name.substr(0, from->name.size() - kEnd.size());
            joinWith(L, "AnimationConstraint", joint, next, from, to);
            if (joint == "Root")
                continue;
            const bool left = joint == "LeftShoulder", shoulder = left || joint == "RightShoulder";
            joinWith(L, "BallSocketConstraint", joint + "BallSocket", next, shoulder ? jointRotation(L, from, left) : from,
                shoulder ? jointRotation(L, to, left) : to);
        }
    }
}

// by LeakD
int buildRigFromAttachments(lua_State* L) {
    buildRig(L, self(L));
    return 0;
}

int replaceBodyPart(lua_State* L) {
    InstanceRef humanoid = self(L), model = humanoid->parent.lock();
    const std::string item = checkEnum(L, 2, "BodyPartR15")->name;
    InstanceRef part = checkObject(L, 3);
    if (item == "Unknown" || !model || !part->isA("BasePart")) {
        lua_pushboolean(L, false);
        return 1;
    }
    if (InstanceRef old = model->findFirstChild(item == "RootPart" ? "HumanoidRootPart" : item); old && old != part)
        setParent(L, old, nullptr);
    setParent(L, part, model);
    buildRig(L, humanoid);
    lua_pushboolean(L, true);
    return 1;
}

void destroyChildren(lua_State* L, const InstanceRef& parent, std::initializer_list<const char*> classes) {
    if (!parent)
        return;
    for (const InstanceRef& child : std::vector<InstanceRef>(parent->children))
        if (std::any_of(classes.begin(), classes.end(), [&](const char* cls) { return child->isA(cls); }))
            destroy(L, child);
}

int removeAccessories(lua_State* L) {
    destroyChildren(L, self(L)->parent.lock(), {"Accoutrement"});
    return 0;
}

int clearCharacterAppearance(lua_State* L) {
    destroyChildren(L, link(*self(L), "Character"), {"Accoutrement", "Shirt", "Pants", "ShirtGraphic", "CharacterMesh", "BodyColors"});
    return 0;
}

int loadCharacterAppearance(lua_State* L) {
    InstanceRef player = self(L), asset = checkObject(L, 2), model = link(*player, "Character");
    const auto oneOf = [&](std::initializer_list<const char*> classes) {
        return std::any_of(classes.begin(), classes.end(), [&](const char* cls) { return asset->isA(cls); });
    };
    InstanceRef to;
    if (oneOf({"Accoutrement", "Shirt", "ShirtGraphic", "CharacterMesh", "BodyColors"}))
        to = model;
    else if (oneOf({"Decal", "DataModelMesh"}))
        to = model ? model->findFirstChild("Head") : nullptr;
    else if (oneOf({"Tool"}))
        to = player->findFirstChild("StarterGear");
    if (to)
        setParent(L, asset, to);
    return 0;
}

// Discord: prostone_hel - leakd.fr
int applyDescription(lua_State* L) {
    InstanceRef humanoid = self(L), model = humanoid->parent.lock(), description = checkObject(L, 2);
    if (!description->isA("HumanoidDescription"))
        raiseError(L, "Argument 1 is invalid: expected 'HumanoidDescription' instance type");
    if (!humanoid->isDescendantOf(envOf(L).game.get()))
        raiseError(L, "Humanoid::ApplyDescription() DataModel was not available");
    if (InstanceRef copy = cloneTree(L, description)) {
        destroyChildren(L, humanoid, {"HumanoidDescription"});
        copy->name = "HumanoidDescription";
        setParent(L, copy, humanoid);
    }
    for (const char* limb : {"Head", "LeftArm", "LeftLeg", "RightArm", "RightLeg", "Torso"}) {
        const Variant colour = readProperty(description, std::string(limb) + "Color");
        if (InstanceRef colours = model ? model->findFirstChildOfClass("BodyColors") : nullptr; colours && std::holds_alternative<Color3>(colour))
            setProperty(L, colours, std::string(limb) + "Color3", colour);
    }
    lua_settop(L, 2);
    return yieldWith(L, 0.1, 2);
}

int descriptionApplied(lua_State* L, int status) {
    finishYield(L, status);
    if (const InstanceRef humanoid = toInstance(L, -2), description = toInstance(L, -1); humanoid && description)
        fire(L, humanoid, "ApplyDescriptionFinished", {description});
    return 0;
}

int applyAvatarRules(lua_State* L) {
    if (lua_istable(L, 2)) {
        lua_rawgetfield(L, 2, "AvatarRules");
        if (lua_isnil(L, -1))
            raiseError(L, "Humanoid::ApplyAvatarRulesAsync(): avatarRules table expected a table with an 'AvatarRules' key naming at least one rules category");
    }
    raiseError(L, "AvatarSettings service not found");
}

int move(lua_State* L) {
    InstanceRef model = link(*self(L), "Character"), humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
    Vector3 direction = checkVector(L, 2);
    if (!humanoid)
        return 0;
    if (optBool(L, 3))
        direction = seenFrom(L, direction);
    const float length = math::magnitude(direction);
    setProperty(L, humanoid, "MoveDirection", length > 1 ? math::scale(direction, 1 / length) : direction);
    return 0;
}

// by LeakD - leakd.fr
int addReplicationFocus(lua_State* L) {
    InstanceRef part = checkObject(L, 2), world = getService(envOf(L), "Workspace");
    if (!part->isDescendantOf(world.get()))
        raiseError(L, "Replication focus must be under Workspace");
    return 0;
}

int streamAround(lua_State* L) { return yieldWith(L, 0.05, 0); }

int friendsHere(lua_State* L) {
    lua_newtable(L);
    return yieldWith(L, 0.1, 1);
}

int loadedNil(lua_State* L) {
    lua_pushnil(L);
    return 1;
}
int loadedZero(lua_State* L) {
    lua_pushnumber(L, 0);
    return 1;
}
int loadedText(lua_State* L) {
    lua_pushliteral(L, "");
    return 1;
}

int spawn(lua_State* L) {
    if (InstanceRef given = lua_isnoneornil(L, 2) ? nullptr : toInstance(L, 2);
        std::string_view(threadInfo(L).current->debugName).find("Description") != std::string_view::npos && (!given || !given->isA("HumanoidDescription")))
        raiseError(L, "Argument 1 is invalid: expected 'HumanoidDescription' instance type");
    raiseError(L, "LoadCharacter can only be called by the backend server");
}

}

Vector3 seenFrom(lua_State* L, const Vector3& direction) {
    const InstanceRef world = getService(envOf(L), "Workspace"), camera = world ? link(*world, "CurrentCamera") : nullptr;
    if (!camera)
        return direction;
    const CFrame view = cframeOf(*camera, "CFrame");
    const auto flat = [](const Vector3& v) { return math::magnitude(v) > 0 ? math::scale(v, 1 / math::magnitude(v)) : v; };
    const Vector3 turned = math::add(math::scale(flat({view.r[0], 0, view.r[6]}), direction.x), math::scale(flat({view.r[2], 0, view.r[8]}), direction.z));
    return {turned.x, direction.y, turned.z};
}

// leakd.fr
void openCharacterMethods() {
    for (const char* name : {"AddStatus", "HasStatus", "RemoveStatus", "AddCustomStatus", "HasCustomStatus", "RemoveCustomStatus"})
        registerMethod("Humanoid", name, always<false>);
    registerMethod("Humanoid", "GetStatuses", emptyList);
    registerProperty("Humanoid", "RootPart", rootPart, nullptr);
    registerProperty("Humanoid", "Torso", rootPart, [](lua_State*, const InstanceRef&, int) {});
    registerMethod("Humanoid", "GetLimb", getLimb);
    registerMethod("Humanoid", "GetBodyPartR15", getBodyPartR15);
    registerMethod("Humanoid", "GetCanCollideOnDeath", canCollideOnDeath);
    registerMethod("Humanoid", "GetRelativeVelocityAtFloor", velocityAtFloor);
    registerMethod("Humanoid", "BuildRigFromAttachments", buildRigFromAttachments);
    registerMethod("Humanoid", "ReplaceBodyPartR15", replaceBodyPart);
    registerMethod("Humanoid", "RemoveAccessories", removeAccessories);
    for (const char* name : {"ApplyDescription", "ApplyDescriptionAsync", "ApplyDescriptionReset", "ApplyDescriptionResetAsync"})
        registerMethod("Humanoid", name, applyDescription, descriptionApplied);
    registerMethod("Humanoid", "ApplyAvatarRulesAsync", applyAvatarRules);

    registerMethod("Player", "Move", move);
    registerMethod("Player", "WaitForDataReady", always<true>);
    registerMethod("Player", "ClearCachedAvatarAppearance", nothing);
    registerMethod("Player", "ClearCharacterAppearance", clearCharacterAppearance);
    registerMethod("Player", "LoadCharacterAppearance", loadCharacterAppearance);
    registerMethod("Player", "AddReplicationFocus", addReplicationFocus);
    registerMethod("Player", "RequestStreamAroundAsync", streamAround, finishYield);
    registerMethod("Player", "GetFriendsInServerAsync", friendsHere, finishYield);
    registerMethod("Player", "GetFriendsInUniverseAsync", friendsHere, finishYield);
    registerMethod("Player", "PromptAgeCheck", nothing);
    for (const char* name : {"LoadBoolean", "loadBoolean"})
        registerMethod("Player", name, always<false>);
    for (const char* name : {"LoadInstance", "loadInstance"})
        registerMethod("Player", name, loadedNil);
    for (const char* name : {"LoadNumber", "loadNumber"})
        registerMethod("Player", name, loadedZero);
    for (const char* name : {"LoadString", "loadString"})
        registerMethod("Player", name, loadedText);
    for (const char* name : {"SaveBoolean", "saveBoolean", "SaveInstance", "saveInstance", "SaveNumber", "saveNumber", "SaveString", "saveString"})
        registerMethod("Player", name, nothing);
    for (const char* name : {"LoadCharacterWithHumanoidDescription", "LoadCharacterWithHumanoidDescriptionAsync", "LoadCharacterWithAvatarRulesAsync"})
        registerMethod("Player", name, spawn);
}

}
