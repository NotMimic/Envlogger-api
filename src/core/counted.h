// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/hash_set.h"
#include "core/log.h"

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rbx::log {

class Counted {
public:
    void begins(const Turn& turn);
    void take(Event&& e, std::vector<Event>& out);
    void ends(double time, std::vector<Event>& out);
    void stop(std::vector<Event>& out);

private:
    static constexpr unsigned kFirst = 20;
    static constexpr size_t kFirstEvents = 2'000;
    static constexpr unsigned kJumps = 3;
    static constexpr unsigned kMoved = 200;
    static constexpr size_t kMovedEvents = 4'000;
    static constexpr size_t kTurned = 5'000;
    static constexpr size_t kPlenty = 15'000;
    static constexpr size_t kMuch = 100'000;
    static constexpr unsigned kAlike = 400;
    static constexpr unsigned kEach = 3, kMany = 200;
    static constexpr size_t kHeld = 20'000;
    static constexpr size_t kKept = 50'000;
    static constexpr size_t kNumbers = 100'000;

    struct Shape {
        uint64_t words = 0, deed = 0;
        bool asks = false;
    };
    struct Way {
        std::vector<double> last, step;
        unsigned rounds = 0, jumps = 0;
    };
    struct Place {
        HashSet words, deeds;
        unsigned rounds = 0;
        unsigned owners = 0;
    };
    struct Own {
        std::unordered_map<uint64_t, Way> ways;
        std::unordered_map<uint64_t, unsigned> turns;
        uint64_t way = 0;
        unsigned rounds = 0, moved = 0;
        size_t events = 0, movedEvents = 0;
        uint64_t left = 0, limit = 1000;
        double since = 0;
        size_t size = 0;
        uint32_t callback = 0, scope = 0;
        std::string target;
        uint64_t order = 0;
    };

// leakd.fr
    struct Inside {
        uint32_t callback = 0;
        uint64_t kind = 0;
        bool always = false;
        std::vector<Event> events;
    };
    static constexpr unsigned kHooked = 5;
    std::vector<Inside> inside_;
    size_t heldInside_ = 0;
    std::unordered_map<uint64_t, unsigned> kinds_;
    std::unordered_map<uint32_t, Own> hooks_;
    bool within(Event& e, std::vector<Event>& out);
    void leaves(std::vector<Event>& out);
    void unfold(std::vector<Event>& out);
    uint64_t loosely(const Event& e);
    static bool always(const Event& e);
    void goesOn(Event&& e, const Shape& s, std::vector<Event>& out);

    Shape shape(const Event& e);
    void value(uint64_t& h, const Value& v, int depth, bool numbers, bool objects = true);
    void text(uint64_t& h, std::string_view s, bool numbers = true);
    void number(double n) { if (numbers_.size() < kNumbers) numbers_.push_back(n); }

    bool alike(Way& way);
    bool fresh(const Shape& s) const;
    void let(std::vector<Event>& out, double time);
    void close(double time, bool over, std::vector<Event>& out);
    void write(Event&& e, std::vector<Event>& out);
    void leave(Event&& e);
    void owed(uint64_t id, std::vector<Event>& out);
    void owedBy(const Value& v, std::vector<Event>& out);
    void note(const Value& v);
    void tell(Own& own, double time, std::vector<Event>& out);

    std::unordered_map<uint64_t, Place> places_;
    std::unordered_map<uint64_t, Own> owns_;
    std::unordered_map<uint32_t, std::vector<Own*>> threads_;
    void tellAll(std::vector<Event>& out, double time);

    int depth_ = 0;
    Turn turn_;
    Place* place_ = nullptr;
    Own* own_ = nullptr;
    bool writing_ = true;
    bool few_ = false;
    std::vector<Event> held_;
    std::vector<Shape> shapes_;
    std::vector<double> numbers_;
    uint64_t way_ = 0;
    size_t size_ = 0;

// by Prostone
    HashSet known_;
    std::unordered_map<uint64_t, Event> owed_;
    std::deque<uint64_t> owing_;
    std::unordered_map<uint32_t, Event> asked_;
    uint64_t order_ = 0;
};

}
