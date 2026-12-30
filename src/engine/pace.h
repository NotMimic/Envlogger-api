// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include "engine/effort.h"
#include "engine/until.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct lua_State;

namespace rbx {

class Env;

bool endless(const lua_State* L);
const void* noWayOut(const lua_State* L);
uint64_t placeOf(const lua_State* co);
uint64_t safepoints();

struct AtOnce {
    uint64_t frames = 0;
    uint64_t news = 0;
    uint64_t same = 0;
    uint64_t made = 0;
    void begin() { same = made = 0; }
};
extern AtOnce atOnce;
uint64_t mixText(uint64_t h, std::string_view s);

class Pace {
public:
    struct Waiter {
        lua_State* co;
        double due;
        double seconds;
    };

    void begin(double now) { newsAt_ = now, costAtNews_ = effort::whole(), looks_ = {}; }
    void waited(double seconds) { newsAt_ += seconds; }
    void happened(const log::Event& event, double now);
    uint64_t kind(const log::Event& event) { return learnPlayers(event), kindOf(event); }
    void passed(const lua_State* co, double seconds);

// by Prostone
    void setQuiet(double seconds) { quiet_ = seconds; }
    bool repeats(double now) const {
        const double quiet = (now - newsAt_) / quiet_, cost = sinceNews() / quiet_;
        return (quiet >= 0.3 && cost >= 0.1) || (quiet >= 2.1 && cost >= 0.05);
    }
    double sinceNews() const { return effort::whole() - costAtNews_; }
    bool gaveUp() const { return sinceNews() >= kPatience; }
    double newsAt() const { return newsAt_; }
    double worth() const { return quiet_ * kWorth; }
    void look(double now);
    bool cheapUntil(double at, double now) const;

    double awaited(const std::vector<Waiter>& waiters, double now);
    double turns(Env& env, const std::vector<Waiter>& waiters, const std::vector<const Closure*>& handlers, double now);
    bool looped(const Waiter& waiter) const;
    bool listensForMore(Env& env);

private:
    static constexpr double kWorth = 0.15;
    static constexpr double kPatience = 5;
    static constexpr double kPolls = 3;

    struct Loop {
        double left = 0;
        double since = 0, moved = 0;
        bool again = false;
    };

    uint64_t kindOf(const log::Event& event);
    uint64_t mixPath(uint64_t h, std::string_view path) const;
    void learnPlayers(const log::Event& event);
    bool countsUp(const log::Event& event);
    bool loopEnds(const Waiter& waiter, double now);
    const std::vector<int>& loopsAround(const void* proto, int at);

    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };

    double quiet_ = 10;
    double newsAt_ = 0, costAtNews_ = 0;
    struct Look {
        double at = 0, cost = 0;
        uint64_t events = 0;
    };
    std::array<Look, 6> looks_{};
    bool rate(double now, double& cost, double& events) const;
    std::unordered_set<uint64_t> kinds_;
    std::unordered_set<std::string, Hash, std::equal_to<>> players_;
    std::unordered_map<uint64_t, double> percents_;
    std::unordered_map<uint64_t, int> passes_;
    std::unordered_map<uint64_t, int> waited_;
    Until until_;
    struct Moment {
        double at = 0;
        uint64_t news = 0;
        bool idle = false;
    };
    std::unordered_map<uint64_t, Moment> moments_;
    std::map<std::pair<const void*, const void*>, Loop> loops_;
    std::map<std::pair<const void*, int>, std::vector<int>> around_;
    std::unordered_set<const void*> ran_;
};

// made by Prostone - leakd.fr
}
