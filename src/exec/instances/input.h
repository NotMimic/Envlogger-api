// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"

#include <functional>
#include <string>

struct lua_State;

namespace rbx::exec::instances {

struct Point {
    double x = 0, y = 0;
};

InstanceRef newInput(lua_State* L, const char* userInputType, const std::string& keyCode);
InstanceRef keptInput(lua_State* L, const char* userInputType, const std::string& keyCode);
Variant enumItem(const char* enumName, const std::string& item);
double topInset(lua_State* L);

void sendInput(lua_State* L, const InstanceRef& input, const char* event, std::function<bool(lua_State*)> reach = {},
    std::function<void(lua_State*, bool)> after = {});

bool noteInputType(lua_State* L, const InstanceRef& input);
void atNextFrame(lua_State* L, void (*action)(lua_State*));
void setPointer(lua_State* L, double x, double y);
void afterInput(lua_State* L, std::function<void(lua_State*)> action);

void sendKey(lua_State* L, const std::string& keyCode, bool down, bool counts = true);
void repeatKey(lua_State* L, const std::string& keyCode);
bool buttonHeld(lua_State* L, int button);
void sendButton(lua_State* L, int button, bool down, Point at, bool always = false);
void sendMove(lua_State* L, Point to);
void sendDelta(lua_State* L, double dx, double dy);
void sendWheel(lua_State* L, bool up, Point at);

}
