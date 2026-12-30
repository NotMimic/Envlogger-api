// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::recon {

template <class T>
class Few {
public:
    using List = std::vector<T>;
    using value_type = T;
    using iterator = typename List::iterator;
    using const_iterator = typename List::const_iterator;
    Few() = default;
    Few(List list) : p_(list.empty() ? nullptr : std::make_unique<List>(std::move(list))) {}
    Few(std::initializer_list<T> list) : Few(List(list)) {}
    Few(const Few& o) : p_(o.empty() ? nullptr : std::make_unique<List>(*o.p_)) {}
    Few(Few&&) noexcept = default;
    Few& operator=(const Few& o) { return *this = Few(o); }
    Few& operator=(Few&&) noexcept = default;
    operator const List&() const {
        static const List none;
        return p_ ? *p_ : none;
    }
    bool empty() const { return !p_ || p_->empty(); }
    size_t size() const { return p_ ? p_->size() : 0; }
    iterator begin() { return p_ ? p_->begin() : iterator(); }
    iterator end() { return p_ ? p_->end() : iterator(); }
    const_iterator begin() const { return p_ ? p_->cbegin() : const_iterator(); }
    const_iterator end() const { return p_ ? p_->cend() : const_iterator(); }
    T& operator[](size_t i) { return (*p_)[i]; }
    const T& operator[](size_t i) const { return (*p_)[i]; }
    T& front() { return p_->front(); }
    const T& front() const { return p_->front(); }
    T& back() { return p_->back(); }
    const T& back() const { return p_->back(); }
    void push_back(T one) { list().push_back(std::move(one)); }
    template <class... A>
    T& emplace_back(A&&... a) { return list().emplace_back(std::forward<A>(a)...); }
    void pop_back() { p_->pop_back(); }
    void clear() { p_.reset(); }
    template <class... A>
    void resize(size_t n, const A&... a) {
        if (n)
            list().resize(n, a...);
        else
            clear();
    }
    friend bool operator==(const Few& a, const Few& b) { return static_cast<const List&>(a) == static_cast<const List&>(b); }

// by Prostone
private:
    List& list() {
        if (!p_)
            p_ = std::make_unique<List>();
        return *p_;
    }
    std::unique_ptr<List> p_;
};

template <class K, class V>
class FewMap {
public:
    using Map = std::map<K, V>;
    using iterator = typename Map::iterator;
    using const_iterator = typename Map::const_iterator;
    FewMap() = default;
    FewMap(Map map) : p_(map.empty() ? nullptr : std::make_unique<Map>(std::move(map))) {}
    FewMap(const FewMap& o) : p_(o.empty() ? nullptr : std::make_unique<Map>(*o.p_)) {}
    FewMap(FewMap&&) noexcept = default;
    FewMap& operator=(const FewMap& o) { return *this = FewMap(o); }
    FewMap& operator=(FewMap&&) noexcept = default;
    bool empty() const { return !p_ || p_->empty(); }
    size_t size() const { return p_ ? p_->size() : 0; }
    size_t count(const K& k) const { return p_ ? p_->count(k) : 0; }
    iterator begin() { return p_ ? p_->begin() : iterator(); }
    iterator end() { return p_ ? p_->end() : iterator(); }
    const_iterator begin() const { return p_ ? p_->cbegin() : const_iterator(); }
    const_iterator end() const { return p_ ? p_->cend() : const_iterator(); }
    iterator find(const K& k) { return p_ ? p_->find(k) : iterator(); }
    const_iterator find(const K& k) const { return p_ ? const_iterator(p_->find(k)) : const_iterator(); }
    V& at(const K& k) { return p_->at(k); }
    const V& at(const K& k) const { return p_->at(k); }
    V& operator[](const K& k) { return map()[k]; }
    template <class... A>
    auto emplace(A&&... a) { return map().emplace(std::forward<A>(a)...); }
    template <class... A>
    auto try_emplace(A&&... a) { return map().try_emplace(std::forward<A>(a)...); }
    template <class A>
    auto insert_or_assign(const K& k, A&& a) { return map().insert_or_assign(k, std::forward<A>(a)); }
    size_t erase(const K& k) { return p_ ? p_->erase(k) : 0; }
    iterator erase(iterator at) { return p_->erase(at); }
    void clear() { p_.reset(); }

private:
    Map& map() {
        if (!p_)
            p_ = std::make_unique<Map>();
        return *p_;
    }
    std::unique_ptr<Map> p_;
};

// made by Prostone - leakd.fr
class Note {
public:
    Note() = default;
    Note(std::string s) : p_(s.empty() ? nullptr : std::make_unique<std::string>(std::move(s))) {}
    Note(const char* s) : Note(std::string(s)) {}
    Note(const Note& o) : p_(o.p_ ? std::make_unique<std::string>(*o.p_) : nullptr) {}
    Note(Note&&) noexcept = default;
    Note& operator=(const Note& o) { return *this = Note(o); }
    Note& operator=(Note&&) noexcept = default;
    const std::string& str() const {
        static const std::string none;
        return p_ ? *p_ : none;
    }
    operator const std::string&() const { return str(); }
    operator std::string_view() const { return str(); }
    bool empty() const { return !p_ || p_->empty(); }
    size_t size() const { return p_ ? p_->size() : 0; }
    char operator[](size_t i) const { return (*p_)[i]; }
    bool starts_with(std::string_view s) const { return str().starts_with(s); }
    size_t find(std::string_view s, size_t from = 0) const { return str().find(s, from); }
    void clear() { p_.reset(); }
    Note& operator+=(std::string_view s) { return *this = Note(str() + std::string(s)); }
    friend bool operator==(const Note& a, const Note& b) { return a.str() == b.str(); }
    friend bool operator==(const Note& a, const std::string& b) { return a.str() == b; }
    friend bool operator==(const Note& a, const char* b) { return a.str() == b; }
    friend std::string operator+(const Note& a, std::string_view b) { return a.str() + std::string(b); }
    friend std::string operator+(const Note& a, char b) { return a.str() + b; }
    friend std::string operator+(std::string a, const Note& b) { return std::move(a) + b.str(); }

private:
    std::unique_ptr<std::string> p_;
};

struct Expr {
    enum class Op {
        Code,
        Number,
        String,
        Var,
        Field,
        Index,
        Construct,
        Table,
        Function,
        Linear,
        Concat,
        Source,
        Invoke,
        Not,
        Equals,
        Above,
        Or,
        Size,
        None,
    };
    Op op = Op::Code;
    std::string text = "nil";
    double num = 0, add = 0;
    int var = -1;
    int body = -1;
    std::vector<Expr> kids;
    Few<std::string> names;
    Few<std::string> selves;
    Note note;
    bool unknown = false;
    bool partial = false;
    bool dense = false;
    bool varies = false;

// LeakD Env Logger
    static Expr code(std::string t) { return make(Op::Code, std::move(t)); }
    static Expr string(std::string bytes) { return make(Op::String, std::move(bytes)); }
    static Expr number(double n) {
        Expr e = make(Op::Number, {});
        e.num = n;
        return e;
    }
    static Expr variable(int v) {
        Expr e = make(Op::Var, {});
        e.var = v;
        return e;
    }
    static Expr field(Expr base, std::string name) {
        Expr e = make(Op::Field, std::move(name));
        e.kids.push_back(std::move(base));
        return e;
    }
    static Expr index(Expr base, Expr key) {
        Expr e = make(Op::Index, {});
        e.kids.push_back(std::move(base));
        e.kids.push_back(std::move(key));
        return e;
    }
    static Expr function(int body) {
        Expr e = make(Op::Function, {});
        e.body = body;
        return e;
    }
    static Expr of(Op op, std::vector<Expr> kids) {
        Expr e = make(op, {});
        e.kids = std::move(kids);
        return e;
    }
    static Expr missing(std::string what) {
        Expr e = make(Op::Code, "nil");
        e.note = std::move(what);
        e.unknown = true;
        return e;
    }

private:
    static Expr make(Op op, std::string text) {
        Expr e;
        e.op = op;
        e.text = std::move(text);
        return e;
    }
};

// by LeakD
struct Stmt;
using Block = std::vector<Stmt>;

struct Stmt {
    enum class Kind { Call, Assign, Define, Comment, Loop, Branch, Return, Increment, If, Cases };
    enum class LoopKind { Numeric, Each, While };
    Kind kind = Kind::Call;
    LoopKind loop = LoopKind::Numeric;
    Expr target;
    std::string method;
    std::vector<Expr> args;
    std::vector<int> results;
    Few<Block> blocks;
    Few<std::pair<int, int>> ranges;
    Few<std::vector<std::string>> names;
    Few<std::string> caseNotes;
    Few<int> callers;
    int var = -1;
    Note note;
    Few<std::string> lead;
    Few<Expr> frame;
    int depth = 0;
    bool underNative = false;
    bool detached = false;
    bool exhausted = false;
    bool protect = false;
    bool direct = false;
    bool suspended = false;
    bool read = false;
    bool keep = false;
    bool removed = false;
    Note dropNote;
    signed char answer = -1;
    Note truth;
    Note said;
    bool swallowed = false;
    int tail = -1;
    uint64_t seq = 0;
    uint64_t more = 0;
    unsigned waits = 1;
};

struct Body {
    std::vector<int> params;
    std::vector<Block> invocations;
    std::vector<FewMap<int, double>> numbers;
    Block block;
    std::vector<std::string> lead;
    std::string hint = "callback";
    int parent = 0;
    int nameVar = -1;
    std::vector<int> counters;
    bool vararg = false;
    bool executed = false;
    bool spawned = false;
    bool hook = false;
    int oldVar = -1;
    bool metamethod = false;
    bool stacked = false;
    bool elsewhere = false;
    std::string event;
    bool keepName = false;
    bool observed = false;
    bool explored = false;
    bool sawOwn = false, sawGame = false;
    std::vector<std::string> cases;
    std::vector<char> synthetic;
    std::vector<uint64_t> began;
    std::vector<char> game;
    std::vector<int> callers, passed;
    struct Read {
        int var = -1;
        std::string member, value;
    };
    std::vector<Read> reads;
    struct Given {
        uint64_t seq = 0;
        int result = 0;
        const char* field = "";
        double num = 0;
        bool flag = false;
    };
    std::vector<std::vector<Given>> given;
    struct Told {
        int var = -1;
        std::string member;
        char kind = 'o';
        std::string value;
    };
    std::vector<std::vector<Told>> told;
    std::vector<std::pair<int, Expr>> lists;
    Few<std::pair<size_t, uint64_t>> skipped;
    uint64_t numberOf(size_t run) const {
        uint64_t n = run + 1;
        for (const auto& [before, more] : skipped)
            n += before <= run ? more : 0;
        return n;
    }
    uint64_t lastLike(size_t run) const { return numberOf(run + 1) - 1; }
};

// Discord: prostone_hel - leakd.fr
struct Var {
    std::string hint = "value";
    std::string name;
    int entries = -1;
    bool local = true;
    bool large = false;
    bool kept = false;
    bool rolls = false;
    bool moves = false;
};

struct Script {
    std::vector<Var> vars;
    std::deque<Body> bodies;
    std::vector<std::string> header;
    std::vector<std::string> reserved;

    int newVar(std::string hint, bool local = true) {
        vars.push_back(Var{std::move(hint), {}, -1, local});
        return int(vars.size()) - 1;
    }
};

Script build(const log::Events& events, bool brief);
void simplify(Script& script, bool brief);
void dropSetAgain(Script& script);
void whileHeld(Script& script);
void joinChains(Script& script);
void keepInLists(Script& script);
void tellByAnswers(Script& script, bool brief);
bool askOnce(Script& script);
bool leaveOutInert(Script& script);
void dressWindows(Script& script);
std::string render(Script& script);

bool sameExpr(const Expr& a, const Expr& b);

template <class S, class F>
void forEachExpr(S& s, F&& f) {
    f(s.target);
    for (auto& a : s.args)
        f(a);
    for (auto& r : s.frame)
        f(r);
}

// by LeakD - leakd.fr
std::optional<std::vector<size_t>> listingOrder(const std::vector<std::pair<log::Value, log::Value>>& entries);

bool isIdentifier(std::string_view s);
std::string quote(std::string_view bytes);
std::string stringLiteral(std::string_view bytes);
std::string numberText(double n);
std::string commentText(std::string_view s, size_t max = 200);
size_t ownChunk(std::string_view message, bool anywhere = false);
std::string identifierFrom(std::string_view words, std::string_view fallback, bool keepCase = false);

struct Path {
    std::string root;
    std::vector<std::string> names;
    bool rooted = false;
};
Path parsePath(std::string_view text);

bool isRecipe(std::string_view text);

bool isDefinition(std::string_view declarations, std::string_view name, std::string_view rest);

Expr datatypeExpr(const std::string& text);

}
