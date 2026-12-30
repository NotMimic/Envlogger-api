// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"

#include <algorithm>

namespace rbx::dt {

void (*enumItemRead)(lua_State* L, const api::Enum* type, const api::EnumItem* item, bool byName) = nullptr;

namespace {

char kCacheKey = 0;

bool pushCached(lua_State* L, void* key) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kCacheKey);
    lua_rawgetp(L, -1, key);
    lua_remove(L, -2);
    if (lua_isuserdata(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

void cache(lua_State* L, void* key) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kCacheKey);
    lua_pushvalue(L, -2);
    lua_rawsetp(L, -2, key);
    lua_pop(L, 1);
}

struct EnumsRoot {
    int unused = 0;
};

const api::Enum* enumSelf(lua_State* L, int idx) {
    return checkUD<const api::Enum*>(L, idx, kTagEnum, "Enum");
}
const EnumValue& itemSelf(lua_State* L, int idx) { return checkUD<EnumValue>(L, idx, kTagEnumItem, "EnumItem"); }

std::string fullName(const EnumValue& v) { return std::string("Enum.") + v.type->name + "." + v.item->name; }

[[noreturn]] void notMember(lua_State* L, std::string_view key, const std::string& owner) {
    rawError(L, std::string(key) + " is not a valid member of \"" + owner + "\"");
}

constexpr std::string_view kStudioEnums[] = {
    "ActionOnAutoResumeSync", "ActionOnStopSync", "AnnotationChannelContentPreference", "AnnotationEditingMode",
    "AnnotationPlaceContentPreference", "AnnotationRequestStatus", "AnnotationRequestType", "AutoIndentRule",
    "BranchStatus", "BreakpointRemoveReason", "CameraNavigationModel", "CameraRotateCursorLock", "CameraSpeedAdjustBinding",
    "CanCollaborateError", "CollaboratorStatus", "CompileTarget", "CompletionAcceptanceBehavior", "CompletionItemKind",
    "CompletionItemTag", "CompletionTriggerKind", "DebuggerEndReason", "DebuggerExceptionBreakMode", "DebuggerFrameType",
    "DebuggerPauseReason", "DebuggerStatus", "DefaultScriptSyncFileType", "DraftStatusCode", "DraggerCoordinateSpace",
    "DraggerMovementMode", "ExternalEditorMode", "FilterErrorType", "HoverAnimateSpeed", "LexemeType", "ListDisplayMode",
    "LiveEditingAtomicUpdateResponse", "LiveEditingBroadcastMessageType", "MarkupKind", "MergeConflictType",
    "MergeResolution", "MergeStatus", "MeshScaleUnit", "OutputLayoutMode", "PermissionLevelShown", "PhysicalConstraintType",
    "PlaceContentPreference", "PlacePublishType", "PluginConnectionTargetType", "RestPose", "RestPoseModel", "RigScale",
    "RigType", "ScriptScannerUpdateType", "ServerLiveEditingMode", "ServiceVisibility", "Severity", "StudioCameraMode",
    "StudioCaptureBufferStatus", "StudioScriptEditorColorCategories", "StudioScriptEditorColorPresets",
    "StudioStyleGuideColor", "StudioStyleGuideModifier", "TeamCreateErrorState", "UITheme"};

// leakd.fr
bool onClient(const api::Enum& e) { return !std::binary_search(std::begin(kStudioEnums), std::end(kStudioEnums), std::string_view(e.name)); }

int getEnums(lua_State* L) {
    checkUD<EnumsRoot>(L, 1, kTagEnums, "Enums");
    auto all = api::allEnums();
    lua_createtable(L, int(all.size()), 0);
    int i = 0;
    for (const api::Enum& e : all) {
        if (!onClient(e))
            continue;
        pushEnumType(L, &e);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int rootIndex(lua_State* L) {
    checkUD<EnumsRoot>(L, 1, kTagEnums, "Enums");
    std::string_view key = textKey(L, 2);
    if (const api::Enum* e = api::findEnum(key); e && onClient(*e)) {
        pushEnumType(L, e);
        return 1;
    }
    if (key == "GetEnums") {
        lua_pushcfunction(L, getEnums, "GetEnums");
        return 1;
    }
    notMember(L, key, "Enum");
}

int getEnumItems(lua_State* L) {
    const api::Enum* e = enumSelf(L, 1);
    lua_createtable(L, int(e->itemCount), 0);
    int i = 0;
    for (const api::EnumItem& item : e->all()) {
        pushEnumItem(L, e, &item);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int fromName(lua_State* L) {
    const api::Enum* e = enumSelf(L, 1);
    luaL_checktype(L, 2, LUA_TSTRING);
    if (const api::EnumItem* item = e->byName(lua_tostring(L, 2)))
        pushEnumItem(L, e, item);
    else
        lua_pushnil(L);
    return 1;
}

// by Prostone
int fromValue(lua_State* L) {
    const api::Enum* e = enumSelf(L, 1);
    luaL_checktype(L, 2, LUA_TNUMBER);
    if (const api::EnumItem* item = e->byValue(toInt32(lua_tonumber(L, 2))))
        pushEnumItem(L, e, item);
    else
        lua_pushnil(L);
    return 1;
}

const Member kEnumMethods[] = {{"GetEnumItems", getEnumItems}, {"FromName", fromName}, {"FromValue", fromValue}};

int enumIndex(lua_State* L) {
    const api::Enum* e = enumSelf(L, 1);
    std::string_view key = textKey(L, 2);
    if (const api::EnumItem* item = e->byName(key)) {
        if (enumItemRead)
            enumItemRead(L, e, item, true);
        pushEnumItem(L, e, item);
        return 1;
    }
    for (const Member& m : kEnumMethods)
        if (key == m.name) {
            lua_pushcfunction(L, m.fn, m.name);
            return 1;
        }
    notMember(L, key, std::string("Enum.") + e->name);
}

int isA(lua_State* L) {
    const EnumValue& v = itemSelf(L, 1);
    lua_pushboolean(L, std::string_view(luaL_checkstring(L, 2)) == v.type->name);
    return 1;
}

int itemIndex(lua_State* L) {
    const EnumValue& v = itemSelf(L, 1);
    std::string_view key = textKey(L, 2);
    if (key == "Name")
        lua_pushstring(L, v.item->name);
    else if (key == "Value")
        lua_pushinteger(L, v.item->value);
    else if (key == "EnumType")
        pushEnumType(L, v.type);
    else if (key == "IsA")
        lua_pushcfunction(L, isA, "IsA");
    else
        notMember(L, key, fullName(v));
    return 1;
}

// made by Prostone - leakd.fr
int readOnly(lua_State* L) {
    std::string_view key = textKey(L, 2);
    rawError(L, std::string(key) + " is not a valid member of " + lua_tostring(L, lua_upvalueindex(1)));
}

int toStringMeta(lua_State* L) {
    if (const EnumValue* v = testUD<EnumValue>(L, 1, kTagEnumItem)) {
        std::string s = fullName(*v);
        lua_pushlstring(L, s.data(), s.size());
    } else if (const api::Enum** e = testUD<const api::Enum*>(L, 1, kTagEnum)) {
        lua_pushstring(L, (*e)->name);
    } else {
        lua_pushliteral(L, "Enums");
    }
    return 1;
}

void registerEnumType(lua_State* L, int tag, const char* type, lua_CFunction index) {
    lua_newtable(L);
    const std::pair<const char*, lua_CFunction> meta[] = {{"__index", index}, {"__tostring", toStringMeta}};
    for (const auto& [event, fn] : meta) {
        lua_pushcfunction(L, fn, nullptr);
        lua_setfield(L, -2, event);
    }
    lua_pushstring(L, type);
    lua_pushcclosurek(L, readOnly, nullptr, 1, nullptr);
    lua_setfield(L, -2, "__newindex");
    lua_pushliteral(L, "The metatable is locked");
    lua_setfield(L, -2, "__metatable");
    lua_pushstring(L, type);
    lua_setfield(L, -2, "__type");
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, tag);
}

}

void pushEnumType(lua_State* L, const api::Enum* type) {
    if (pushCached(L, const_cast<api::Enum*>(type)))
        return;
    pushUD<const api::Enum*>(L, kTagEnum, type);
    cache(L, const_cast<api::Enum*>(type));
}

void pushEnumItem(lua_State* L, const api::Enum* type, const api::EnumItem* item) {
    if (enumItemRead)
        enumItemRead(L, type, item, false);
    if (pushCached(L, const_cast<api::EnumItem*>(item)))
        return;
    pushUD(L, kTagEnumItem, EnumValue{type, item});
    cache(L, const_cast<api::EnumItem*>(item));
}

// LeakD Env Logger
void pushEnumByValue(lua_State* L, const char* enumName, int value) {
    const api::Enum* e = api::findEnum(enumName);
    const api::EnumItem* item = e ? e->byValue(value) : nullptr;
    if (item)
        pushEnumItem(L, e, item);
    else
        lua_pushnil(L);
}

const EnumValue* testEnumItem(lua_State* L, int idx) { return testUD<EnumValue>(L, idx, kTagEnumItem); }

const api::EnumItem* strictEnum(lua_State* L, int idx, const char* enumName) {
    if (const EnumValue* v = testEnumItem(L, idx)) {
        if (std::string_view(v->type->name) == enumName)
            return v->item;
        rawError(L, std::string("Invalid type '") + v->type->name + "' for enum '" + enumName + "'");
    }
    rawError(L, std::string("Invalid value for enum '") + enumName + "'");
}

const api::EnumItem* looseEnum(lua_State* L, int idx, const char* enumName) {
    const api::Enum* e = api::findEnum(enumName);
    if (lua_isnoneornil(L, idx))
        missingError(L, idx);
    if (const EnumValue* v = testEnumItem(L, idx)) {
        if (v->type == e)
            return v->item;
    } else if (e && lua_type(L, idx) == LUA_TSTRING) {
        if (const api::EnumItem* item = e->byName(lua_tostring(L, idx)))
            return item;
    } else if (e && lua_type(L, idx) == LUA_TNUMBER) {
        if (const api::EnumItem* item = e->byValue(toInt32(lua_tonumber(L, idx))))
            return item;
    }
    castError(L, idx, enumName);
}

const api::EnumItem* itemOrValue(lua_State* L, int idx, const char* enumName) {
    const api::Enum* type = api::findEnum(enumName);
    if (const EnumValue* e = testEnumItem(L, idx))
        return e->type == type ? e->item : nullptr;
    return type && lua_type(L, idx) == LUA_TNUMBER ? type->byValue(toInt32(lua_tonumber(L, idx))) : nullptr;
}

void openEnums(lua_State* L, int env) {
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kCacheKey);

// by LeakD
    registerEnumType(L, kTagEnums, "Enums", rootIndex);
    registerEnumType(L, kTagEnum, "Enum", enumIndex);
    registerEnumType(L, kTagEnumItem, "EnumItem", itemIndex);

    newUD<EnumsRoot>(L, kTagEnums);
    lua_setfield(L, env, "Enum");
}

}
