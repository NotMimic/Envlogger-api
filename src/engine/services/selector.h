// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace rbx::services::selector {

struct Complex;

struct Filter {
    enum class Kind { Class, Tag, Name, Property, Attribute, Not, Has, InRadius, State, Query };
    Kind kind;
    std::string name;
    char comparison = 0;
    std::string value;
    double radius = 0;
    std::vector<Complex> list;
};

struct Compound {
    enum class Relation { Descendant, Child } relation = Relation::Descendant;
    std::vector<Filter> filters;
};

struct Complex {
    std::vector<Compound> parts;
    bool relative = false;
    std::string pseudo;
};

struct Options {
    bool styles = false;
};

struct Error {
    std::string message;
};
std::vector<Complex> parse(std::string_view text, const Options& options);
Complex nested(const Complex& outer, const Complex& inner);

// leakd.fr
bool matches(lua_State* L, const Complex& selector, const InstanceRef& inst, const InstanceRef& scope);

}
