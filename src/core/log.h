// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct lua_State;

namespace rbx::log {

enum class Kind {
    Start,
    Get,
    Set,
    Call,
    Return,
    Hook,
    Connect,
    Disconnect,
    Enter,
    Leave,
    Http,
    Error,
    Output,
    String,
    Load,
    Unimplemented,
    Limit,
    End,
    Hint,
    Op,
    Use,
    Window,
    Library,
    Repeat,
};

// made by Prostone - leakd.fr
struct Value;

class Entries {
public:
    using Pair = std::pair<Value, Value>;
    using List = std::vector<Pair>;
    struct Held;

    Entries() noexcept = default;
    Entries(List list);
    Entries(std::initializer_list<Pair> list);
    Entries(const Entries& other) noexcept;
    Entries(Entries&& other) noexcept : held_(std::exchange(other.held_, nullptr)) {}
    Entries& operator=(const Entries& other) noexcept;
    Entries& operator=(Entries&& other) noexcept;
    ~Entries();

    const List& list() const;
    operator const List&() const { return list(); }
    bool empty() const { return list().empty(); }
    size_t size() const { return list().size(); }
    const Pair* begin() const;
    const Pair* end() const;
    const Pair& operator[](size_t i) const;

    List& edit();
    Pair* begin();
    Pair* end();
    Pair& operator[](size_t i);
    template <class... Args>
    Pair& emplace_back(Args&&... args);
    void resize(size_t n);
    void clear() { *this = Entries(); }

    Held* held() const { return held_; }

private:
    Held* held_ = nullptr;
};

struct Value {
    enum class Type { Nil, Boolean, Number, String, Table, Function, Thread, Userdata, Instance, Datatype, Vector, Signal, Buffer };
    Type type = Type::Nil;
    std::string text;
    std::string str;
    double number = 0;
    uint64_t id = 0;
    size_t length = 0;
    uint64_t whole = 0;
    Entries entries;
    uint64_t same = 0;
    int levels = 0;
    int width = 0;
    std::string recipe;
    bool closure = false;
    bool stringable = false;
    bool truncated = false;
};

// LeakD Env Logger
struct Entries::Held {
    explicit Held(List l) : list(std::move(l)) {}
    std::atomic<uint32_t> uses{1};
    List list;
    bool recurring = false;
    bool settled = false;
    uint32_t words = 0;
    Entries settledAs;
    const void* noted = nullptr;
    uint64_t logger = 0, seq = 0;
    size_t bytes = 0, longest = 0;
};

inline Entries::Entries(List list) : held_(list.empty() ? nullptr : new Held(std::move(list))) {}
inline Entries::Entries(std::initializer_list<Pair> list) : Entries(List(list)) {}
inline Entries::Entries(const Entries& other) noexcept : held_(other.held_) {
    if (held_)
        held_->uses.fetch_add(1, std::memory_order_relaxed);
}
inline Entries& Entries::operator=(const Entries& other) noexcept { return *this = Entries(other); }
inline Entries& Entries::operator=(Entries&& other) noexcept {
    std::swap(held_, other.held_);
    return *this;
}
inline Entries::~Entries() {
    if (held_ && held_->uses.fetch_sub(1, std::memory_order_acq_rel) == 1)
        delete held_;
}
inline const Entries::List kNoEntries;
inline const Entries::List& Entries::list() const { return held_ ? held_->list : kNoEntries; }
inline const Entries::Pair* Entries::begin() const { return list().data(); }
inline const Entries::Pair* Entries::end() const { return begin() + size(); }
inline const Entries::Pair& Entries::operator[](size_t i) const { return held_->list[i]; }
inline Entries::List& Entries::edit() {
    if (!held_ || held_->recurring || held_->uses.load(std::memory_order_acquire) > 1) {
        Entries own;
        own.held_ = new Held(list());
        std::swap(held_, own.held_);
    }
    return held_->list;
}
inline Entries::Pair* Entries::begin() { return empty() ? nullptr : edit().data(); }
inline Entries::Pair* Entries::end() { return empty() ? nullptr : edit().data() + size(); }
inline Entries::Pair& Entries::operator[](size_t i) { return edit()[i]; }
template <class... Args>
Entries::Pair& Entries::emplace_back(Args&&... args) { return edit().emplace_back(std::forward<Args>(args)...); }
inline void Entries::resize(size_t n) { edit().resize(n); }

// by LeakD
struct Event {
    double time = 0;
    Kind kind = Kind::Call;
    uint64_t seq = 0;
    uint32_t scope = 0;
    uint32_t callbackId = 0;
    std::string target;
    Value receiver;
    std::string member;
    std::vector<Value> args;
    std::vector<Value> results;
    bool failed = false;
    bool synthetic = false;
    bool game = false;
    bool detached = false;
    bool quiet = false;
    bool supposed = false;
    uint16_t library = 0;
    std::string message;
};

class Events {
public:
    class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Event;
        using difference_type = std::ptrdiff_t;
        using pointer = const Event*;
        using reference = const Event&;
        Iterator() = default;
        Iterator(const Events* of, size_t at) : of_(of), at_(at) {}
        const Event& operator*() const { return (*of_)[at_]; }
        const Event* operator->() const { return &(*of_)[at_]; }
        Iterator& operator++() { return ++at_, *this; }
        Iterator operator++(int) { return {of_, at_++}; }
        bool operator==(const Iterator& other) const { return at_ == other.at_; }

    private:
        const Events* of_ = nullptr;
        size_t at_ = 0;
    };

    size_t size() const { return blocks_.empty() ? 0 : (blocks_.size() - 1) * kBlock + blocks_.back().size(); }
    bool empty() const { return blocks_.empty(); }
    const Event& operator[](size_t i) const { return blocks_[i / kBlock][i % kBlock]; }
    Event& operator[](size_t i) { return blocks_[i / kBlock][i % kBlock]; }
    const Event& back() const { return blocks_.back().back(); }
    Event& back() { return blocks_.back().back(); }
    Iterator begin() const { return {this, 0}; }
    Iterator end() const { return {this, size()}; }

// Discord: prostone_hel - leakd.fr
    void push_back(Event event) {
        if (blocks_.empty() || blocks_.back().size() == kBlock) {
            std::vector<Event> next;
            next.reserve(blocks_.empty() ? 256 : kBlock);
            blocks_.push_back(std::move(next));
        }
        blocks_.back().push_back(std::move(event));
    }
    void pop_back() {
        blocks_.back().pop_back();
        if (blocks_.back().empty())
            blocks_.pop_back();
    }
    void shorten(size_t size) {
        while (this->size() > size)
            pop_back();
    }

private:
    static constexpr size_t kBlock = 4096;
    std::vector<std::vector<Event>> blocks_;
};

struct Options {
    std::string textPath, jsonlPath;
    bool toStdout = true;
    bool reads = true;
    size_t maxBytes = 256u << 20;
    size_t maxEvents = 2'000'000;
    bool fold = false;
    bool count = false;
    bool share = true;
    std::string httpRecord;
    size_t maxKept = 800'000;
};

struct Turn {
    uint64_t place = 0;
    uint32_t callback = 0;
    uint32_t scope = 0;
};

class Logger {
public:
    Logger();
    ~Logger();
    bool open(const Options& options, std::string& error);
    void emit(Event&& event);
    void emit(const Event& event) { emit(Event(event)); }
    void begins(const Turn& turn);
    void ends(double time);
    bool counts() const { return counts_; }
    void flush();
    void flushOnCrash();
    void writeHeld();
    void setKeepEvents(bool keep) { keep_ = keep; }
    const Events& events() const { return events_; }
    std::string downloadedFrom(const Value& source) const;
    Events takeEvents() { return std::exchange(events_, {}); }
    size_t count() const { return count_; }
    bool full() const;
    bool enabled = true;

// by LeakD - leakd.fr
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Events events_;
    void write(Event&& event);
    size_t count_ = 0;
    bool keep_ = false;
    bool counts_ = false;
};

inline uint64_t textHash(std::string_view text) {
    uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < text.size(); i += 8) {
        uint64_t word = 0;
        std::memcpy(&word, text.data() + i, std::min<size_t>(8, text.size() - i));
        hash = (hash ^ word) * 1099511628211ull;
        hash ^= hash >> 32;
    }
    return (hash ^ text.size()) >> 11 | 1;
}

using TableNamer = const char* (*)(lua_State* L, int idx);
using TableNamesStamp = uint64_t (*)(lua_State* L);
void setTableNamer(TableNamer namer, TableNamesStamp stamp = nullptr);

using FunctionDescriber = void (*)(lua_State* L, int idx, Value& v);
void setFunctionDescriber(FunctionDescriber describer);
inline constexpr std::string_view kOfTheGame = "-- of the game\n";

inline std::string functionDefinition(std::string_view declarations, std::string_view name, std::string_view rest) {
    std::string out(declarations);
    out += '\1';
    out += name;
    out += '\1';
    out += rest;
    return out;
}
inline bool parseFunctionDefinition(std::string_view str, std::string& declarations, std::string& name, std::string& rest) {
    size_t a = str.find('\1');
    size_t b = a == std::string_view::npos ? a : str.find('\1', a + 1);
    if (b == std::string_view::npos)
        return false;
    declarations = str.substr(0, a);
    name = str.substr(a + 1, b - a - 1);
    rest = str.substr(b + 1);
    return true;
}
using CaptureScope = void (*)(lua_State* L, bool begins);
void setCaptureScope(CaptureScope scope);
uint64_t identity(lua_State* L, int idx);
void setCaptureStringLimit(size_t bytes);

// leakd.fr
Value captureDescribed(lua_State* L, int idx);
bool firstDescription(uint64_t function);

Value capture(lua_State* L, int idx);
Value glance(lua_State* L, int idx);
void openIdentities(lua_State* L);
Value captureString(const char* data, size_t size);
std::string formatLine(const Event& e);
std::string toJson(const Event& e);
bool fromJson(const std::string& line, Event& out);

}
