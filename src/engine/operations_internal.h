// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/operations.h"

#include "core/log.h"
#include "engine/env.h"

#include "lobject.h"
#include "lvmwatch.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rbx::operations {

using Clock = std::chrono::steady_clock;
using Type = log::Value::Type;

constexpr int kFirstLines = 3;
constexpr int kTellingLines = 40;
constexpr size_t kMaxShown = 20'000;
constexpr size_t kMaxSites = 60'000;
constexpr size_t kMaxCode = size_t(8) << 20;
constexpr size_t kMaxPairs = 2'000;
constexpr int kPairsInTurn = 3;
constexpr size_t kShownPairs = 40, kShownFolds = 60;
constexpr size_t kKeptText = 256;
constexpr size_t kKeptCompared = 4096;
constexpr size_t kMaxOperands = 8;
constexpr int kDispatchPlaces = 8;
constexpr unsigned kDispatchRuns = 40;
constexpr size_t kMaxNames = 50'000;
constexpr int kMaxStretch = 3;

enum Category : uint8_t { kMath, kCompare, kConcat, kLen, kBit, kString, kTable, kBuffer, kVector, kBuiltin, kCategories };
constexpr const char* kCategoryNames[kCategories] = {"math", "compare", "concat", "len", "bit", "string", "table", "buffer", "vector", "builtin"};
constexpr unsigned kDefault = 1u << kMath | 1u << kCompare | 1u << kConcat | 1u << kBit | 1u << kString | 1u << kBuffer | 1u << kVector;
constexpr unsigned kAll = (1u << kCategories) - 1;

// by LeakD
enum class Form : uint8_t {
    None,
    Registers,
    Constant,
    Reversed,
    Unary,
    Concat,
    Compare,
    CompareK,
    Fast,
    Call,
    Member,
    MemberK,
    Import,
};

struct Library {
    const char* name = nullptr;
    Category category = kMath;
};

struct Operand {
    Type type = Type::Nil;
    double number = 0;
    std::string text;
    size_t length = 0;

    bool operator==(const Operand& o) const {
        return type == o.type && std::memcmp(&number, &o.number, sizeof number) == 0 && length == o.length && text == o.text;
    }
    uint64_t hash(uint64_t h) const {
        uint64_t bits;
        std::memcpy(&bits, &number, sizeof bits);
        h = (h ^ (uint64_t(type) + 1)) * 0x100000001B3ull;
        h = (h ^ bits) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
        for (unsigned char c : text)
            h = (h ^ c) * 0x100000001B3ull;
        return (h ^ length) * 0x100000001B3ull;
    }
};

struct Fold {
    enum class Over : uint8_t { Nothing, SameNumber, Numbers, Same, Mixed };
    static constexpr size_t kOperands = 3;
    static constexpr size_t kResult = kOperands;

// Discord: prostone_hel - leakd.fr
    uint64_t more = 0;
    bool raised = true;
    uint8_t count = 0;
    std::array<Over, kOperands + 1> over{};
    std::array<double, kOperands + 1> low{}, high{};
    std::array<Operand, kOperands + 1> first;

    LUAU_FORCEINLINE void number(size_t i, double n) {
        if (over[i] == Over::Numbers) {
            low[i] = std::min(low[i], n);
            high[i] = std::max(high[i], n);
        } else if (over[i] != Over::SameNumber || std::memcmp(&low[i], &n, sizeof n) != 0) {
            otherNumber(i, n);
        }
    }
    void otherNumber(size_t i, double n) {
        switch (over[i]) {
        case Over::SameNumber:
            over[i] = Over::Numbers;
            low[i] = std::min(low[i], n);
            high[i] = std::max(high[i], n);
            return;
        case Over::Nothing:
            over[i] = Over::SameNumber;
            low[i] = high[i] = n;
            first[i].type = Type::Number;
            first[i].number = n;
            return;
        default: over[i] = Over::Mixed;
        }
    }
    void value(size_t i, const Operand& o);
    void value(lua_State* L, size_t i, const TValue* o, size_t keep, bool rich) {
        if (ttisnumber(o))
            number(i, nvalue(o));
        else if (over[i] != Over::Mixed)
            other(L, i, o, keep, rich);
    }

private:
    void other(lua_State* L, size_t i, const TValue* o, size_t keep, bool rich);
};

struct Pair;

// by LeakD - leakd.fr
struct Site {
    const char* name = "";
    Category category = kMath;
    bool operation = true;
    int line = 0;
    int shown = 0;
    int pairs = 0;
    std::vector<uint32_t> seen;
    std::unique_ptr<Fold> fold;
    Pair* pair = nullptr;
};

struct Shape {
    bool oneLine = false;
    std::vector<uint32_t> words;
    std::array<bool, 256> dispatch{};
    unsigned dispatched = 0;
};

struct Step {
    Shape* shape = nullptr;
    int site = -1;
    Fold* fold = nullptr;
    Fold* tellingFold = nullptr;
    const void* called = nullptr;
    const Library* library = nullptr;
    bool dispatch = false;
};

struct Counted {
    Fold* fold = nullptr;
    const Instruction* after = nullptr;
    int target = 0;
    int wanted = 1;
    size_t count = 0;
    bool rich = false;
    std::array<TValue, Fold::kOperands> operands;
};

struct Function {
    int size = 0;
    std::shared_ptr<Shape> shape;
};

struct Pending {
    int depth = 0;
    const Instruction* pc = nullptr;
    const Proto* proto = nullptr;
    uint32_t site = 0;
    uint32_t scope = 0;
    Form form = Form::None;
    bool negated = false;
    bool telling = false;
    int target = 0;
    int after = 0;
    int wanted = 0;
    size_t count = 0;
    std::array<Operand, kMaxOperands> operands;
};

// leakd.fr
struct Thread {
    uint32_t met = 0;
    std::vector<Pending> pending;
    size_t used = 0;
};

struct Pair {
    Operand a, b;
    const char* name;
    uint64_t runs = 0, equal = 0;
    int line = 0;
    int rank = 0;
    int turn = 0;
};

struct Spy : luau_Watch {
    Env& env;
    unsigned categories = kDefault;
    bool everything = false;
    bool off = false;

    std::unordered_map<const Proto*, Function> functions;
    std::unordered_map<uint64_t, std::shared_ptr<Shape>> shapes;
    std::unordered_map<const void*, Library> libraries;
    std::unordered_set<std::string> names;
    std::unordered_map<lua_State*, Thread> threads;
    std::vector<Site> sites;
    std::unordered_map<uint64_t, Pair> pairs;
    std::vector<uint64_t> pairOrder;
    size_t code = 0;
    static constexpr size_t kStepsAtOnce = 1024;
    std::vector<std::unique_ptr<Step[]>> steps;
    uint32_t stepCount = 1;
    std::unique_ptr<uint32_t, decltype(&std::free)> nothing{nullptr, &std::free};

    uint32_t threadsMet = 0;
    lua_State* lastThread = nullptr;
    Thread* thread = nullptr;
    Counted counted;

    uint64_t total = 0, dispatched = 0, unfollowed = 0;
    size_t shown = 0, events = 0, maxEvents = 0;

    uint64_t looks = 0, accounted = 0;
    Clock::duration watched{}, maxWatched{};
    void (*chunkLoaded)(lua_State*, const std::string&) = nullptr;

// by Prostone
    explicit Spy(Env& e) : env(e) {}
};

inline Spy& spyOf(Env& env) { return *static_cast<Spy*>(env.operations.get()); }

inline bool wanted(const Spy& spy, Category category) { return spy.categories >> category & 1; }

inline bool isRich(const Site& site) { return site.shown < kFirstLines || site.category == kBuiltin; }

const char* nameOf(lua_State* L, Spy& spy, const Closure* function, const TValue* first);
void read(lua_State* L, const TValue* o, Operand& out, size_t keep, bool rich);
inline Fold* countedOnly(Spy& spy, Site& site, bool telling) {
    if (spy.events < spy.maxEvents || (site.shown < (telling ? kTellingLines : kFirstLines) && spy.shown < kMaxShown))
        return nullptr;
    if (!site.fold)
        site.fold = std::make_unique<Fold>();
    return site.fold.get();
}
bool commonWord(const Operand& o);
bool unusual(const Operand& o);
void remember(Spy& spy, Site& site, const Operand& a, const Operand& b, bool equal);
void record(lua_State* L, Spy& spy, Pending& p, std::span<const Operand> results, bool failed, const char* note);
void drop(lua_State* L, Spy& spy, Thread& t, const char* why);
void summary(lua_State* L, const Spy& spy);

}
