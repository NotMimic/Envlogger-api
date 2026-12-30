// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/media.h"

#include "datatypes/internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

namespace rbx::services {
namespace {

struct AccessoryProperty {
    const char* name;
    const char* type;
};
constexpr AccessoryProperty kAccessories[] = {{"HatAccessory", "Hat"}, {"HairAccessory", "Hair"}, {"FaceAccessory", "Face"},
    {"NeckAccessory", "Neck"}, {"ShouldersAccessory", "Shoulder"}, {"FrontAccessory", "Front"}, {"BackAccessory", "Back"},
    {"WaistAccessory", "Waist"}};

std::string typeName(const Instance& accessory) {
    Variant v = getProperty(accessory, "AccessoryType");
    const EnumValue* e = std::get_if<EnumValue>(&v);
    return e && e->item ? e->item->name : "Unknown";
}

std::vector<InstanceRef> childrenOf(const InstanceRef& owner, const char* className) {
    std::vector<InstanceRef> out;
    for (const InstanceRef& child : owner->children)
        if (child->isA(className))
            out.push_back(child);
    return out;
}

InstanceRef addAccessory(lua_State* L, const InstanceRef& description, const char* type, double assetId) {
    InstanceRef accessory = createInstance(envOf(L), "AccessoryDescription");
    accessory->properties["AssetId"] = assetId;
    accessory->properties["AccessoryType"] = enumValue("AccessoryType", type);
    setParent(L, accessory, description);
    return accessory;
}

// made by Prostone - leakd.fr
std::vector<double> assetIds(const std::string& list) {
    std::vector<double> out;
    size_t at = 0;
    while (at <= list.size()) {
        size_t end = std::min(list.find(',', at), list.size());
        const char* text = list.c_str() + at;
        char* stop = nullptr;
        double id = std::strtod(text, &stop);
        while (stop && *stop == ' ')
            ++stop;
        if (stop == list.c_str() + end && stop != text && id == std::floor(id) && std::fabs(id) < 9e15 &&
            std::find(out.begin(), out.end(), id) == out.end())
            out.push_back(id);
        at = end + 1;
    }
    return out;
}

template <size_t I>
void getAccessoryList(lua_State* L, const InstanceRef& description) {
    std::vector<double> ids;
    for (const InstanceRef& a : childrenOf(description, "AccessoryDescription"))
        if (!flag(*a, "IsLayered") && typeName(*a) == kAccessories[I].type)
            ids.push_back(number(*a, "AssetId"));
    std::sort(ids.begin(), ids.end());
    std::string out;
    for (double id : ids)
        out += (out.empty() ? "" : ",") + dt::formatNumber(id);
    pushText(L, out);
}

void getAccessoryBlob(lua_State* L, const InstanceRef& description) {
    std::string out;
    for (const InstanceRef& a : childrenOf(description, "AccessoryDescription")) {
        if (!flag(*a, "IsLayered"))
            continue;
        char puffiness[32];
        std::snprintf(puffiness, sizeof puffiness, "%.3f", std::clamp(number(*a, "Puffiness"), -1e6, 1e6));
        out += (out.empty() ? "{" : ",{") + ("\"AssetId\":" + dt::formatNumber(number(*a, "AssetId"))) + ",\"Order\":" +
               dt::formatNumber(number(*a, "Order")) + ",\"AccessoryType\":\"" + typeName(*a) + "\",\"Puffiness\":\"" + puffiness + "\"}";
    }
    pushText(L, "[" + out + "]");
}

template <size_t I>
void setAccessoryList(lua_State* L, const InstanceRef& description, int idx) {
    std::optional<Variant> value = dt::convert(L, idx, {api::TypeCategory::Primitive, "string"});
    if (!value)
        raiseError(L, std::string("Unable to assign property ") + kAccessories[I].name + ". string expected, got " + luaL_typename(L, idx));
    std::vector<double> before, after = assetIds(std::get<std::string>(*value));
    std::vector<InstanceRef> old;
    for (const InstanceRef& a : childrenOf(description, "AccessoryDescription"))
        if (!flag(*a, "IsLayered") && typeName(*a) == kAccessories[I].type) {
            before.push_back(number(*a, "AssetId"));
            old.push_back(a);
        }
    std::vector<double> sorted = after;
    std::sort(before.begin(), before.end());
    std::sort(sorted.begin(), sorted.end());
    if (before == sorted)
        return;
    for (const InstanceRef& a : old)
        destroy(L, a);
    for (double id : after)
        addAccessory(L, description, kAccessories[I].type, id);
    fireChanged(L, description, kAccessories[I].name);
}

// LeakD Env Logger
int getAccessories(lua_State* L) {
    Args args(L);
    lua_newtable(L);
    int n = 0;
    for (const InstanceRef& a : childrenOf(self(L), "AccessoryDescription")) {
        const bool layered = flag(*a, "IsLayered");
        if (!layered && !args.flag(1))
            continue;
        lua_newtable(L);
        for (const char* name : {"AccessoryType", "AssetId", "IsLayered", "Position", "Rotation", "Scale"})
            setField(L, name, getProperty(*a, name));
        if (layered)
            for (const char* name : {"Order", "Puffiness"})
                setField(L, name, getProperty(*a, name));
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

struct AccessoryEntry {
    std::map<std::string, Variant> fields;
    bool layered = false;
};

std::optional<AccessoryEntry> readEntry(lua_State* L, int idx, bool rigidToo) {
    if (!lua_istable(L, idx))
        return std::nullopt;
    AccessoryEntry out;
    const api::Class* cls = api::findClass("AccessoryDescription");
    for (const char* name : {"AccessoryType", "AssetId", "IsLayered", "Position", "Rotation", "Scale", "Order", "Puffiness"}) {
        if (!pushField(L, idx, name))
            continue;
        std::optional<Variant> value = dt::toVariant(L, -1);
        lua_pop(L, 1);
        Variant wanted = getProperty(*createInstance(envOf(L), *cls), name);
        if (!value || value->index() != wanted.index())
            return std::nullopt;
        if (const EnumValue* e = std::get_if<EnumValue>(&*value); e && e->type != std::get<EnumValue>(wanted).type)
            return std::nullopt;
        out.fields[name] = *std::move(value);
    }
    if (!out.fields.count("AccessoryType") || !out.fields.count("AssetId"))
        return std::nullopt;
    out.layered = out.fields.count("Order") != 0;
    if (!out.layered) {
        const std::string type = std::get<EnumValue>(out.fields["AccessoryType"]).item->name;
        const bool known = std::any_of(std::begin(kAccessories), std::end(kAccessories), [&](const AccessoryProperty& p) { return type == p.type; });
        const auto layeredFlag = out.fields.find("IsLayered");
        if (!rigidToo || !known || (layeredFlag != out.fields.end() && std::get<bool>(layeredFlag->second)))
            return std::nullopt;
    }
    out.fields["IsLayered"] = out.layered;
    return out;
}

// by LeakD
int setAccessories(lua_State* L) {
    Args args(L);
    InstanceRef description = self(L);
    const bool rigidToo = args.flag(2);
    std::vector<AccessoryEntry> entries;
    std::set<double> seen;
    for (int i = 1, n = lua_objlen(L, Args::at(1)); i <= n && i <= 10'000; ++i) {
        lua_rawgeti(L, Args::at(1), i);
        std::optional<AccessoryEntry> entry = readEntry(L, lua_gettop(L), rigidToo);
        lua_pop(L, 1);
        if (entry && seen.insert(std::get<double>(entry->fields["AssetId"])).second)
            entries.push_back(*std::move(entry));
    }
    for (const InstanceRef& a : childrenOf(description, "AccessoryDescription"))
        if (rigidToo || flag(*a, "IsLayered"))
            destroy(L, a);
    for (AccessoryEntry& entry : entries) {
        InstanceRef accessory = createInstance(envOf(L), "AccessoryDescription");
        for (auto& [name, value] : entry.fields)
            accessory->properties[name] = std::move(value);
        setParent(L, accessory, description);
    }
    return 0;
}

int getAppliedInstance(lua_State* L) {
    InstanceRef piece = self(L), description = piece->parent.lock();
    InstanceRef humanoid = description ? description->parent.lock() : nullptr;
    if (!humanoid || !humanoid->isA("Humanoid"))
        raiseError(L, "HumanoidDescription is not parented to a Humanoid. Did you call ApplyDescription()?");
    pushInstance(L, link(*piece, "Instance"));
    return 1;
}

constexpr const char* kBodyParts[] = {"Head", "Torso", "LeftArm", "RightArm", "LeftLeg", "RightLeg"};

InstanceRef bodyPart(const InstanceRef& description, const char* part) {
    for (const InstanceRef& child : childrenOf(description, "BodyPartDescription")) {
        Variant v = getProperty(*child, "BodyPart");
        const EnumValue* e = std::get_if<EnumValue>(&v);
        if (e && e->item && !std::strcmp(e->item->name, part))
            return child;
    }
    return nullptr;
}

// Discord: prostone_hel - leakd.fr
template <size_t I, bool Color>
void getBodyPart(lua_State* L, const InstanceRef& description) {
    InstanceRef part = bodyPart(description, kBodyParts[I]);
    if (part)
        dt::push(L, getProperty(*part, Color ? "Color" : "AssetId"));
    else
        dt::push(L, Color ? Variant(Color3{}) : Variant(0.0));
}

template <size_t I, bool Color>
void setBodyPart(lua_State* L, const InstanceRef& description, int idx) {
    const std::string name = std::string(kBodyParts[I]) + (Color ? "Color" : "");
    std::optional<Variant> value = dt::convert(L, idx,
        Color ? api::ValueType{api::TypeCategory::DataType, "Color3"} : api::ValueType{api::TypeCategory::Primitive, "int64"});
    if (!value)
        raiseError(L, "Unable to assign property " + name + ". " + (Color ? "Color3" : "int64") + " expected, got " + luaL_typename(L, idx));
    getBodyPart<I, Color>(L, description);
    const bool same = dt::repr(*dt::toVariant(L, -1)) == dt::repr(*value);
    lua_pop(L, 1);
    if (same)
        return;
    InstanceRef part = bodyPart(description, kBodyParts[I]);
    if (!part) {
        part = createInstance(envOf(L), "BodyPartDescription");
        part->properties["BodyPart"] = enumValue("BodyPart", kBodyParts[I]);
        part->properties[Color ? "Color" : "AssetId"] = *value;
        setParent(L, part, description);
    } else {
        setProperty(L, part, Color ? "Color" : "AssetId", *value);
    }
    fireChanged(L, description, name.c_str());
}

using Emotes = std::map<std::string, std::vector<double>>;
using Equipped = std::map<double, std::string>;

std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find(separator, at), text.size());
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// by LeakD - leakd.fr
Emotes emotesOf(const Instance& description) {
    Emotes out;
    for (const std::string& entry : split(text(description, "EmotesDataInternal"), '\\')) {
        std::vector<std::string> fields = split(entry, '^');
        for (size_t i = 1; i < fields.size(); ++i)
            out[fields[0]].push_back(std::strtod(fields[i].c_str(), nullptr));
    }
    return out;
}

Equipped equippedOf(const Instance& description) {
    Equipped out;
    for (const std::string& entry : split(text(description, "EquippedEmotesDataInternal"), '\\')) {
        const size_t mark = entry.find('^');
        if (mark != std::string::npos)
            out[std::strtod(entry.c_str(), nullptr)] = entry.substr(mark + 1);
    }
    return out;
}

void pushEmotes(lua_State* L, const Emotes& emotes) {
    lua_newtable(L);
    for (const auto& [name, ids] : emotes) {
        pushText(L, name);
        pushNumbers(L, ids);
        lua_rawset(L, -3);
    }
}

void pushEquipped(lua_State* L, const Equipped& equipped) {
    lua_newtable(L);
    int n = 0;
    for (const auto& [slot, name] : equipped) {
        lua_newtable(L);
        setField(L, "Slot", slot);
        setField(L, "Name", name);
        lua_rawseti(L, -2, ++n);
    }
}

template <class T>
void announce(lua_State* L, const InstanceRef& description, const char* property, const char* event, std::string stored, const T& value,
    void (*push)(lua_State*, const T&)) {
    if (!fitsMemory(L, envOf(L), stored.size()))
        raiseError(L, "not enough memory");
    description->properties[property] = std::move(stored);
    auto it = description->signals.find(event);
    if (it != description->signals.end() && it->second->hasListeners())
        it->second->fire(L, [&](lua_State* co) {
            push(co, value);
            return 1;
        });
}

// leakd.fr
void storeEmotes(lua_State* L, const InstanceRef& description, const Emotes& emotes) {
    std::string stored;
    for (const auto& [name, ids] : emotes) {
        stored += name + "^";
        for (double id : ids)
            stored += dt::formatNumber(id) + "^";
        stored += "\\";
    }
    announce(L, description, "EmotesDataInternal", "EmotesChanged", std::move(stored), emotes, pushEmotes);
}

int getEmotes(lua_State* L) {
    pushEmotes(L, emotesOf(*self(L)));
    return 1;
}

int playEmote(lua_State* L) {
    const std::string name = checkString(L, 2);
    InstanceRef description = self(L)->findFirstChildOfClass("HumanoidDescription");
    if (!description || !emotesOf(*description).count(name))
        raiseError(L, "No emote exists with name " + name);
    lua_pushboolean(L, true);
    return yieldWith(L, 0.1, 1);
}

int addEmote(lua_State* L) {
    Args args(L);
    InstanceRef description = self(L);
    Emotes emotes = emotesOf(*description);
    std::vector<double>& ids = emotes[args.str(1)];
    if (std::find(ids.begin(), ids.end(), args.num(2)) == ids.end())
        ids.push_back(args.num(2));
    storeEmotes(L, description, emotes);
    return 0;
}

int removeEmote(lua_State* L) {
    Args args(L);
    InstanceRef description = self(L);
    Emotes emotes = emotesOf(*description);
    if (emotes.erase(args.str(1)))
        storeEmotes(L, description, emotes);
    return 0;
}

// by Prostone
int setEmotes(lua_State* L) {
    Args args(L);
    Emotes emotes;
    for (int it = 0; (it = lua_rawiter(L, Args::at(1), it)) >= 0; lua_pop(L, 2)) {
        if (lua_type(L, -2) != LUA_TSTRING || !lua_istable(L, -1))
            continue;
        size_t size = 0;
        const char* name = lua_tolstring(L, -2, &size);
        std::vector<double> ids;
        for (int i = 1, n = lua_objlen(L, -1); i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            if (lua_isnumber(L, -1) && std::isfinite(lua_tonumber(L, -1)))
                ids.push_back(std::trunc(lua_tonumber(L, -1)));
            lua_pop(L, 1);
        }
        if (!ids.empty())
            emotes[std::string(name, size)] = std::move(ids);
    }
    storeEmotes(L, self(L), emotes);
    return 0;
}

int getEquippedEmotes(lua_State* L) {
    pushEquipped(L, equippedOf(*self(L)));
    return 1;
}

int setEquippedEmotes(lua_State* L) {
    Args args(L);
    Equipped equipped;
    int named = 0;
    for (int i = 1, n = lua_objlen(L, Args::at(1)); i <= n; ++i) {
        lua_rawgeti(L, Args::at(1), i);
        const int entry = lua_gettop(L);
        size_t size = 0;
        if (lua_type(L, entry) == LUA_TSTRING) {
            const char* name = lua_tolstring(L, entry, &size);
            equipped[++named] = std::string(name, size);
        } else if (lua_istable(L, entry)) {
            lua_rawgetfield(L, entry, "Slot");
            lua_rawgetfield(L, entry, "Name");
            if (lua_type(L, -2) == LUA_TNUMBER && std::isfinite(lua_tonumber(L, -2)) && lua_type(L, -1) == LUA_TSTRING) {
                const char* name = lua_tolstring(L, -1, &size);
                equipped[std::trunc(lua_tonumber(L, -2))] = std::string(name, size);
            }
        }
        lua_settop(L, entry - 1);
    }
    std::string stored;
    for (const auto& [slot, name] : equipped)
        stored += dt::formatNumber(slot) + "^" + name + "\\";
    announce(L, self(L), "EquippedEmotesDataInternal", "EquippedEmotesChanged", std::move(stored), equipped, pushEquipped);
    return 0;
}

// made by Prostone - leakd.fr
template <size_t... I>
void registerDescription(std::index_sequence<I...>) {
    (registerProperty("HumanoidDescription", kAccessories[I].name, getAccessoryList<I>, setAccessoryList<I>), ...);
}

template <size_t... I>
void registerBody(std::index_sequence<I...>) {
    static const std::string colours[] = {std::string(kBodyParts[I]) + "Color"...};
    (registerProperty("HumanoidDescription", kBodyParts[I], getBodyPart<I, false>, setBodyPart<I, false>), ...);
    (registerProperty("HumanoidDescription", colours[I].c_str(), getBodyPart<I, true>, setBodyPart<I, true>), ...);
}

constexpr const char* kJoints[] = {"Root", "Waist", "Spine", "Chest", "Neck", "HeadBase", "LeftClavicle", "LeftShoulder",
    "LeftElbow", "LeftWrist", "RightClavicle", "RightShoulder", "RightElbow", "RightWrist", "LeftHip", "LeftKnee", "LeftAnkle",
    "LeftToeBase", "RightHip", "RightKnee", "RightAnkle", "RightToeBase"};
constexpr const char* kR15Joints[] = {"Root", "Waist", "Neck", "LeftShoulder", "LeftElbow", "LeftWrist", "RightShoulder",
    "RightElbow", "RightWrist", "LeftHip", "LeftKnee", "LeftAnkle", "RightHip", "RightKnee", "RightAnkle"};
constexpr const char* kR6Joints[] = {"Root", "Neck", "LeftShoulder", "RightShoulder", "LeftHip", "RightHip"};
constexpr std::pair<const char*, const char*> kPartJoints[] = {{"Head", "Neck"}, {"UpperTorso", "Waist"}, {"LowerTorso", "Root"},
    {"LeftUpperArm", "LeftShoulder"}, {"LeftLowerArm", "LeftElbow"}, {"LeftHand", "LeftWrist"},
    {"RightUpperArm", "RightShoulder"}, {"RightLowerArm", "RightElbow"}, {"RightHand", "RightWrist"},
    {"LeftUpperLeg", "LeftHip"}, {"LeftLowerLeg", "LeftKnee"}, {"LeftFoot", "LeftAnkle"}, {"RightUpperLeg", "RightHip"},
    {"RightLowerLeg", "RightKnee"}, {"RightFoot", "RightAnkle"}};

template <size_t N>
void pushNames(lua_State* L, const char* const (&names)[N]) {
    pushStrings(L, std::vector<std::string>(std::begin(names), std::end(names)));
}

bool sameText(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
        [](char x, char y) { return std::tolower(uint8_t(x)) == std::tolower(uint8_t(y)); });
}

const char* jointNamed(std::string_view name) {
    for (const auto& [part, joint] : kPartJoints)
        if (sameText(part, name))
            return joint;
    for (const char* joint : kJoints)
        if (sameText(joint, name))
            return joint;
    return nullptr;
}

const char* jointLabelled(const api::EnumItem* label) {
    for (const char* joint : kJoints)
        if (!std::strcmp(joint, label->name))
            return joint;
    return nullptr;
}

// LeakD Env Logger
int getJointNames(lua_State* L) {
    pushNames(L, kJoints);
    return 1;
}

int getR15JointNames(lua_State* L) {
    pushNames(L, kR15Joints);
    return 1;
}

int getR6JointNames(lua_State* L) {
    pushNames(L, kR6Joints);
    return 1;
}

int getR15JointLabels(lua_State* L) {
    std::vector<Variant> labels;
    for (const char* joint : kR15Joints)
        labels.push_back(enumValue("RigLabel", joint));
    pushValues(L, labels);
    return 1;
}

int getJoint(lua_State* L) {
    Args args(L);
    const char* joint = jointLabelled(args.item(1));
    pushInstance(L, joint ? link(*self(L), joint) : nullptr);
    return 1;
}

int getJointFromName(lua_State* L) {
    Args args(L);
    const char* joint = jointNamed(args.str(1));
    pushInstance(L, joint ? link(*self(L), joint) : nullptr);
    return 1;
}

int setJoint(lua_State* L) {
    Args args(L);
    if (const char* joint = jointLabelled(args.item(1)))
        setProperty(L, self(L), joint, args.object(2));
    return 0;
}

int setTposeAdjustment(lua_State* L) {
    Args args(L);
    if (const char* joint = jointLabelled(args.item(1)))
        setProperty(L, self(L), std::string(joint) + "TposeAdjustment", args.get<CFrame>(2));
    return 0;
}

// by LeakD
}

void openAvatar() {
    registerDescription(std::make_index_sequence<std::size(kAccessories)>{});
    registerProperty("HumanoidDescription", "AccessoryBlob", getAccessoryBlob, nullptr);
    registerBody(std::make_index_sequence<std::size(kBodyParts)>{});
    registerMethod("HumanoidDescription", "GetAccessories", getAccessories);
    registerMethod("HumanoidDescription", "SetAccessories", setAccessories);
    registerMethod("HumanoidDescription", "GetEmotes", getEmotes);
    registerMethod("Humanoid", "PlayEmote", playEmote, finishYield);
    registerMethod("Humanoid", "PlayEmoteAsync", playEmote, finishYield);
    registerMethod("HumanoidDescription", "AddEmote", addEmote);
    registerMethod("HumanoidDescription", "RemoveEmote", removeEmote);
    registerMethod("HumanoidDescription", "SetEmotes", setEmotes);
    registerMethod("HumanoidDescription", "GetEquippedEmotes", getEquippedEmotes);
    registerMethod("HumanoidDescription", "SetEquippedEmotes", setEquippedEmotes);
    registerMethod("AccessoryDescription", "GetAppliedInstance", getAppliedInstance);

    registerMethod("HumanoidRigDescription", "GetJointNames", getJointNames);
    registerMethod("HumanoidRigDescription", "GetR15JointNames", getR15JointNames);
    registerMethod("HumanoidRigDescription", "GetR6JointNames", getR6JointNames);
    registerMethod("HumanoidRigDescription", "GetR15JointLabels", getR15JointLabels);
    registerMethod("HumanoidRigDescription", "GetJoint", getJoint);
    registerMethod("HumanoidRigDescription", "GetJointFromName", getJointFromName);
    registerMethod("HumanoidRigDescription", "SetJoint", setJoint);
    registerMethod("HumanoidRigDescription", "SetTposeAdjustment", setTposeAdjustment);
}

}
