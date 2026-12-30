// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

struct lua_State;
struct Closure;

namespace rbx {

class Env;

namespace clocks {
inline constexpr double kBase = 14.2;
inline constexpr double kElapsed = 0.6628749919;
}

class Until {
public:
    struct Turn {
        uint64_t place = 0;
        double left = 0;
        bool exact = false;
        bool unsure = false;
        bool there = false;
    };
    void ofThread(Env& env, const lua_State* co, double now, std::vector<Turn>& out);
    void ofHandler(Env& env, const Closure* f, double now, std::vector<Turn>& out);

private:
    struct Watched {
        double first = 0, since = 0;
        double last = 0, moved = 0;
        int steps = 0, again = 0;
        bool there = false;
    };
    std::unordered_map<uint64_t, Watched> watched_;
    struct Reader;
    void look(Reader& reader, uint64_t who, double now, std::vector<Turn>& out);
};

}
