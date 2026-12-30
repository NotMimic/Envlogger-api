// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/services/common.h"

#include <algorithm>
#include <map>

namespace rbx::services {
namespace {

struct Pins {
    std::vector<std::string> names;
};

std::vector<std::string> defaultPins(const std::string& type) {
    static const std::map<std::string, std::vector<std::string>> table = {
        {"AddNode", {"Base", "Additive"}},
        {"OverNode", {"Base", "Over"}},
        {"SubtractNode", {"A", "B"}},
        {"OneShotNode", {"Base", "OneShot"}},
        {"CompositeNode", {"Base"}},
        {"GraphOutput", {"Pose"}},
        {"MaskNode", {"Pose"}},
        {"SpeedNode", {"Pose"}},
    };
    auto it = table.find(type);
    return it == table.end() ? std::vector<std::string>{} : it->second;
}

void pinsChanged(lua_State* L, const InstanceRef& node) {
    fire(L, node, "InputPinsChanged");
}

void typeChanged(lua_State* L, const InstanceRef& node, const Variant& value) {
    const EnumValue* type = std::get_if<EnumValue>(&value);
    stateOf<Pins>(node).names = defaultPins(type && type->item ? type->item->name : "");
    pinsChanged(L, node);
}

int addPin(lua_State* L) {
    InstanceRef node = self(L);
    stateOf<Pins>(node).names.push_back(checkString(L, 2));
    pinsChanged(L, node);
    return 0;
}

// by LeakD
int removePin(lua_State* L) {
    InstanceRef node = self(L);
    std::string name = checkString(L, 2);
    auto& names = stateOf<Pins>(node).names;
    if (auto it = std::find(names.begin(), names.end(), name); it != names.end())
        names.erase(it);
    pinsChanged(L, node);
    return 0;
}

int getPins(lua_State* L) {
    const auto& names = stateOf<Pins>(self(L)).names;
    lua_createtable(L, int(names.size()), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        lua_pushlstring(L, names[i].data(), names[i].size());
        lua_rawseti(L, -2, int(i) + 1);
    }
    return 1;
}

int setPins(lua_State* L) {
    InstanceRef node = self(L);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    int count = 0, last = 0;
    bool strings = true;
    for (int i = lua_rawiter(L, 2, 0); i >= 0; i = lua_rawiter(L, 2, i)) {
        if (lua_type(L, -2) != LUA_TNUMBER)
            raiseError(L, "Unable to cast Dictionary to Array");
        ++count;
        last = std::max(last, int(lua_tonumber(L, -2)));
        strings = strings && lua_type(L, -1) == LUA_TSTRING;
        lua_pop(L, 2);
    }
    std::vector<std::string> names;
    if (strings && last == count) {
        for (int i = 1; i <= count; ++i) {
            size_t size = 0;
            lua_rawgeti(L, 2, i);
            const char* text = lua_tolstring(L, -1, &size);
            names.emplace_back(text ? text : "", size);
            lua_pop(L, 1);
        }
    }
    stateOf<Pins>(node).names = std::move(names);
    pinsChanged(L, node);
    return 0;
}

// Discord: prostone_hel - leakd.fr
}

void resetPins(lua_State* L, const InstanceRef& node) {
    typeChanged(L, node, Variant{});
}

void openAnimationNodes() {
    const char* cls = "AnimationNodeDefinition";
    registerMethod(cls, "AddInputPin", addPin);
    registerMethod(cls, "RemoveInputPin", removePin);
    registerMethod(cls, "GetOrderedInputPinNames", getPins);
    registerMethod(cls, "SetOrderedInputPinNames", setPins);
    registerPropertyHook(cls, "NodeType", typeChanged);
    registerStateCopy(cls, copyState<Pins>);
}

}
