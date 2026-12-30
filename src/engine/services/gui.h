// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace rbx {

class Env;

namespace services {

struct GuiRect {
    double x = 0, y = 0, width = 0, height = 0;
    double rotation = 0;
    bool rendered = false;
};

GuiRect guiRect(Env& env, const InstanceRef& object);
Vector2 guiUnscaledSize(Env& env, const InstanceRef& object);

std::vector<InstanceRef> guiScreens(Env& env);
void guiScreensMoved();
std::vector<InstanceRef> guiObjectsAt(Env& env, const InstanceRef& screen, double x, double y, double radius = 0);
bool guiShown(Env& env, const InstanceRef& object);
std::vector<InstanceRef> guiObjectsOn(Env& env, const InstanceRef& screen, double x, double y, double radius);
std::optional<Rect> billboardBounds(Env& env, const InstanceRef& layer);

uint64_t guiReads(Env& env);

void guiChanged(lua_State* L, const InstanceRef& inst);
void guiCameraMoved(lua_State* L);

void guiMoved(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from);
void guiDetached(lua_State* L, const std::vector<InstanceRef>& nodes);
void guiHeard(lua_State* L, const InstanceRef& object);
void guiRestyled(lua_State* L, const InstanceRef& object);
const Variant* styledValue(const Instance& object, std::string_view name);

bool guiMouseMoved(lua_State* L, const InstanceRef& input, double x, double y);
bool guiMouseButton(lua_State* L, const InstanceRef& input, double x, double y, int button, bool down);
bool guiMouseWheel(lua_State* L, const InstanceRef& input, double x, double y, bool up);
bool guiTouch(lua_State* L, const InstanceRef& input, double id, double x, double y, int state, bool newType);
void guiTouchGestures(lua_State* L);
void guiFrameInput(Env& env);
void inputBecomes(lua_State* L, const InstanceRef& input, const char* state, const Vector3* position = nullptr, const Vector3* delta = nullptr,
    bool button = false);
void selectionLeft(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from);
void guiSelected(lua_State* L, const InstanceRef& before, const InstanceRef& now);
bool guiKey(lua_State* L, const InstanceRef& input, int code, bool shift, bool down);
bool guiType(lua_State* L, const std::string& text);

// LeakD Env Logger
std::optional<std::vector<Variant>> guiEventArguments(Env& env, const InstanceRef& owner, const std::string& event);
bool guiDismisses(const Instance& owner);
using GuiMouseHold = void (*)(Env& env, double x, double y, bool down);
void setGuiMouseHold(GuiMouseHold hold);
void guiHoldMouse(Env& env, const InstanceRef& object, bool down);
void guiReleaseEvents(Env& env, const InstanceRef& object);

void openGui(Env& env);
void openGuiInput(Env& env);
void openGuiSort();

}
}
