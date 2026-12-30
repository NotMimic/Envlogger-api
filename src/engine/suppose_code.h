// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <vector>

struct lua_State;

namespace rbx::suppose::code {

struct Use {
    enum class What {
        Unknown,
        Nothing,
        Tested,
        Number,
        String,
        Boolean,
        Table,
        Function,
        Called,
        Method,
        Indexed,
        Instance,
        Kept,
    };
    What what = What::Unknown;
    std::string name;
    std::string constant;
    bool tested = false;
    std::string beside;
    int other = -1;
    bool sum = false;

    bool is(What w) const { return what == w; }
};

Use ofResult(lua_State* L);
Use ofParameter(lua_State* L, int function, int n);
std::string operandBeside(const std::string& type, bool sum);
int parameterCount(lua_State* L, int function);
int resultsWanted(lua_State* L);
bool isMethodCall(lua_State* L);
bool isCalled(lua_State* L);

struct Place {
    const void* proto = nullptr;
    int pc = -1;
    int line = 0;
    std::string chunk;
};
Place caller(lua_State* L);
bool caught(lua_State* L);

// leakd.fr
struct Scan {
    bool loops = false;
    std::vector<std::string> names;
    std::vector<std::string> classes;
    std::vector<std::string> keys;
    std::vector<std::string> functions;
};
Scan ofList(lua_State* L);

std::vector<std::string> classesNamed(lua_State* L);

struct Culprit {
    int index = 0;
    bool nil = false;
    std::string actual;
    std::string wanted;
    const void* proto = nullptr;
    int pc = -1;
    std::string method;
};
Culprit ofError(lua_State* co, const std::string& message);

}
