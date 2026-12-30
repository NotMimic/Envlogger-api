// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace rbx {

class Env;
namespace log {
struct Event;
}

struct Hands {
    void (*move)(lua_State* L, double x, double y) = nullptr;
    void (*button)(lua_State* L, int button, bool down) = nullptr;
    void (*key)(lua_State* L, const std::string& name, bool down) = nullptr;
    void (*paste)(lua_State* L, const std::string& text) = nullptr;
    void (*wheel)(lua_State* L, bool up) = nullptr;
};
extern Hands gHands;

struct Drawn {
    uint64_t number = 0;
    std::string kind, text, colour;
    double x = 0, y = 0, width = 0, height = 0;
};
extern void (*gDrawn)(lua_State* L, std::vector<Drawn>& out);

namespace person {

using Typed = std::function<std::optional<std::string>(const InstanceRef& box, bool now)>;

void watch(Env& env);
double use(Env& env, const Typed& typed);
double close(Env& env);
bool isLast(Env& env, const Instance& o);
void show(Env& env);

Vector2 aside(Env& env, const Vector2& view, double& took);
void keyBegins(Env& env, const std::string& key);
void keyEnds(Env& env);

// LeakD Env Logger
bool holds(Env& env, const Instance& o, std::string_view event, std::string_view word);

extern void (*heard)(lua_State* L, const log::Event& event);

}
}
