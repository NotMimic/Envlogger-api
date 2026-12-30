// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace rbx::recon {
namespace {

constexpr size_t kMaxWays = 600;
constexpr size_t kMaxSteps = 1'000;
constexpr size_t kMaxWork = 16'000'000;
constexpr size_t kMaxSpent = 60'000'000;
constexpr size_t kTangle = 16;
constexpr size_t kAlike = 8;
constexpr int kItem = -2;
constexpr int kColumn = -10;

template <class F>
void walk(Expr& e, F&& f) {
    f(e);
    for (Expr& k : e.kids)
        walk(k, f);
}

bool isVar(const Expr& e) { return (e.op == Expr::Op::Var || e.op == Expr::Op::Linear) && e.var >= 0; }
bool isFlag(const Expr& e) { return e.op == Expr::Op::Code && e.note.empty() && (e.text == "true" || e.text == "false"); }

std::optional<double> placeIn(const Expr& e, int list) {
    if (e.op == Expr::Op::Index && e.kids[0].op == Expr::Op::Var && e.kids[0].var == list && e.kids[1].op == Expr::Op::Number)
        return e.kids[1].num;
    return std::nullopt;
}

struct Hash {
    uint64_t full = 14695981039346656037ull, blind = full;
    uint64_t flags = full, held = full;
    uint64_t form = full;
    static uint64_t of(std::string_view s) {
        uint64_t h = 14695981039346656037ull ^ s.size();
        for (; s.size() >= 8; s.remove_prefix(8)) {
            uint64_t part;
            std::memcpy(&part, s.data(), 8);
            add(h, part);
        }
        for (char c : s)
            h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        return h;
    }
    static void add(uint64_t& h, uint64_t n) {
        h = (h ^ n) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 32;
    }
    static void add(uint64_t& h, std::string_view s) { add(h, of(s)); }
    void both(uint64_t n) { add(full, n), add(blind, n), add(form, n); }
    void own(uint64_t n) { add(full, n), add(blind, n); }
    void both(std::string_view s) { both(of(s)); }
    void value(uint64_t n) { add(full, n); }
    void value(std::string_view s) { add(full, of(s)); }
    void take(const Hash& in) {
        add(full, in.full), add(blind, in.blind), add(form, in.blind), add(flags, in.flags), add(held, in.full);
    }
};
uint64_t bitsOf(double n) { return std::bit_cast<uint64_t>(n); }

// made by Prostone - leakd.fr
using Names = std::unordered_map<int, uint64_t>;

struct Shape {
    Hash hash;
    std::vector<std::pair<int, double>> from;
    std::vector<std::pair<int, long>> uses;
    std::vector<std::pair<int, long>> gives;
    bool round = false;
};
struct Whole {
    std::unordered_map<int, long> counts;
    std::unordered_set<int> made;
    std::vector<std::pair<int, long>> gives;
    std::set<std::pair<int, double>> items;
    bool item = false;
};
struct Making : Shape {
    std::map<std::pair<int, uint64_t>, size_t> order;
    std::unordered_map<int, long> counts;
    std::set<int> holds;
    size_t place(int var, double item) {
        auto [it, added] = order.emplace(std::pair(var, bitsOf(item)), from.size());
        if (added)
            from.emplace_back(var, item);
        return it->second;
    }
};
constexpr double kNoItem = std::numeric_limits<double>::quiet_NaN();

struct Sequence {
    Block* block = nullptr;
    size_t from = 0, to = 0;
    int list = -1;
    double index = 0;
    bool cut = false;
    std::vector<Hash> steps;
    Stmt& at(size_t pos) const { return (*block)[from + pos]; }
    size_t size() const { return to - from; }
};

struct Way : Sequence {
    size_t times = 1;
    std::vector<double> indexes;
    std::vector<uint32_t> turns;
    Names names;
    std::map<int, std::pair<int, int>> local;
    std::vector<int> nodes;
    std::map<size_t, std::set<std::string>> said;
};

// LeakD Env Logger
struct Node {
    enum class Kind { Step, If, Some } kind = Kind::Step;
    int sequence = -1;
    size_t pos = 0;
    std::vector<int> vars;
    std::vector<std::pair<size_t, Expr>> slots;
    bool varies = false;
    int asked = -1, result = 0;
    std::vector<std::string> texts;
    std::vector<int> yes, no;
    size_t some = 0, of = 0;
    size_t every = 0;
};

class Answers {
public:
    Answers(Script& script, bool brief) : s_(script), brief_(brief) {}

    void run() {
        if (brief_)
            for (Body& body : s_.bodies)
                if (!body.hook)
                    nameNumbers(body);
        count();
        for (size_t body = s_.bodies.size(); body-- > 0;) {
            look(body);
            if (std::exchange(changed_, false))
                stale(int(body));
            if (body)
                shape(int(body));
        }
        if (brief_ && unsaid_)
            s_.header.push_back("limit: " + std::to_string(unsaid_) + (unsaid_ == 1 ? " loop or function" : " loops or functions") + " went too many ways: no ifs looked for");
    }

private:
    void look(size_t body) {
        Body& b = s_.bodies[body];
        if (b.hook || b.invocations.empty() || size_t(b.oldVar + 1) > 0)
            return;
        std::vector<Block*> blocks;
        size_t statements = 0;
        for (Block& run : b.invocations) {
            blocks.push_back(&run);
            statements += run.size();
        }
        if (statements < 8 || statements > 3'000'000)
            return;
        given_.clear();
        if (body < s_.bodies.size())
            for (const std::vector<Body::Given>& run : b.given)
                for (const Body::Given& g : run)
                    given_[g.seq].push_back(&g);
        for (int turn = 0; turn < 6; ++turn)
            if (!items(blocks))
                break;
        for (Block* block : blocks)
            rounds(*block);
        if (body)
            runs(b);
    }

// by LeakD
    Script& s_;
    const bool brief_;
    std::vector<long> uses_;
    std::vector<long> refs_;
    bool counting_ = false, changed_ = false;
    size_t spent_ = 0, unsaid_ = 0;
    std::unordered_map<int, Shape> shapes_;
    std::unordered_map<int, std::vector<int>> holders_;
    std::map<std::vector<int>, Whole> wholes_;
    std::vector<int> opening_;
    Names scratch_;
    std::set<int> settled_;
    std::vector<uint32_t> usedAt_, definedAt_;
    std::vector<long> inside_;
    uint32_t turn_ = 0;
    std::unordered_map<uint64_t, std::vector<const Body::Given*>> given_;

    using Votes = std::unordered_map<uint64_t, std::vector<std::pair<uint64_t, size_t>>>;
    void nameNumbers(Body& body) {
        Votes votes;
        for (const bool writing : {false, true})
            for (size_t i = 0; i < body.invocations.size() && i < body.given.size(); ++i)
                nameNumbers(body.invocations[i], body.given[i], votes, writing);
    }
    struct Giver {
        size_t at;
        uint64_t name;
        const std::vector<const Body::Given*>* gave;
    };
    static uint64_t source(const Giver& giver, const Body::Given& g) {
        uint64_t h = giver.name;
        Hash::add(h, uint64_t(g.result));
        Hash::add(h, std::string_view(g.field));
        return h;
    }
    void nameNumbers(Block& run, const std::vector<Body::Given>& given, Votes& votes, bool writing) {
        std::unordered_map<uint64_t, std::vector<const Body::Given*>> of;
        for (const Body::Given& g : given)
            if (!g.flag)
                of[g.seq].push_back(&g);
        if (of.empty())
            return;
        std::unordered_map<uint64_t, std::pair<size_t, const Body::Given*>> clear;
        std::vector<Giver> givers;
        for (size_t i = 0; i < run.size(); ++i) {
            if (!givers.empty()) {
                uint64_t place = 0;
                size_t slot = 0;
                forEachExpr(run[i], [&](Expr& e) {
                    walk(e, [&](Expr& x) {
                        if (x.op != Expr::Op::Number || !x.note.empty())
                            return;
                        if (!place) {
                            place = Hash::of(run[i].method) + uint64_t(run[i].kind);
                            spot(run[i].target, place);
                        }
                        uint64_t here = place;
                        Hash::add(here, uint64_t(slot++));
                        const Giver* giver = nullptr;
                        const Body::Given* from = nullptr;
                        if (const auto found = clear.find(bitsOf(x.num)); found != clear.end()) {
                            giver = &givers[found->second.first];
                            from = found->second.second;
                            if (!writing) {
                                auto& all = votes[here];
                                const uint64_t key = source(*giver, *from);
                                auto it = std::find_if(all.begin(), all.end(), [&](const auto& v) { return v.first == key; });
                                if (it == all.end())
                                    it = all.insert(all.end(), {key, 0});
                                ++it->second;
                            }
                        } else if (writing) {
                            const auto all = votes.find(here);
                            if (all == votes.end())
                                return;
                            const auto most = std::max_element(all->second.begin(), all->second.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
                            if (most->second < 4)
                                return;
                            for (size_t back = givers.size(); back-- > 0 && back + 12 > givers.size() && !from;)
                                for (const Body::Given* g : *givers[back].gave)
                                    if (g->num == x.num && source(givers[back], *g) == most->first)
                                        giver = &givers[back], from = g;
                        }
                        if (!writing || !from)
                            return;
                        std::vector<int>& results = run[giver->at].results;
                        if (results.size() <= size_t(from->result))
                            results.resize(size_t(from->result) + 1, -1);
                        int& var = results[size_t(from->result)];
                        if (var < 0)
                            var = s_.newVar(run[giver->at].method.starts_with("WorldTo") ? "point" : "answer");
                        x = *from->field ? Expr::field(Expr::variable(var), from->field) : Expr::variable(var);
                    });
                });
            }
            if (const auto gave = run[i].seq ? of.find(run[i].seq) : of.end(); gave != of.end()) {
                std::string name;
                way(run[i].target, name);
                givers.push_back({i, Hash::of(run[i].method) ^ Hash::of(name), &gave->second});
                for (const Body::Given* g : gave->second)
                    if (singular(g->num))
                        clear[bitsOf(g->num)] = {givers.size() - 1, g};
            }
        }
    }
    static void spot(const Expr& e, uint64_t& h) {
        Hash::add(h, uint64_t(e.op));
        if (e.op == Expr::Op::Var)
            Hash::add(h, uint64_t(e.var));
        else if (e.op == Expr::Op::Number)
            Hash::add(h, bitsOf(e.num));
        else
            Hash::add(h, std::string_view(e.text));
        for (const Expr& k : e.kids)
            spot(k, h);
    }
    static bool singular(double n) {
        const std::string text = numberText(n);
        return n != std::floor(n) && std::count_if(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }) >= 6;
    }

// Discord: prostone_hel - leakd.fr
    void count() {
        uses_.assign(s_.vars.size(), 0);
        refs_.assign(s_.bodies.size(), 0);
        counting_ = true;
        for (Body& body : s_.bodies)
            for (Block& run : body.invocations)
                for (Stmt& st : run)
                    direct(st, 1);
        counting_ = false;
    }
    void direct(Stmt& st, long n) {
        uses_.resize(s_.vars.size(), 0);
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if ((x.op == Expr::Op::Var || x.op == Expr::Op::Linear) && x.var >= 0) {
                    uses_[size_t(x.var)] += n;
                } else if (x.op == Expr::Op::Function && x.body >= 0) {
                    refs_.resize(s_.bodies.size(), 0);
                    const long before = refs_[size_t(x.body)], after = refs_[size_t(x.body)] += n;
                    if (!counting_ && (before == 0 || after == 0))
                        for (Block& run : s_.bodies[size_t(x.body)].invocations)
                            for (Stmt& inner : run)
                                direct(inner, n);
                }
            });
        });
        uses_.resize(s_.vars.size(), 0);
        if ((st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch) && st.var >= 0)
            uses_[size_t(st.var)] += n;
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                direct(inner, n);
    }

    bool escapes(Block& b, size_t from, size_t to) { return !left(b, from, to).empty(); }
    std::vector<int> left(Block& b, size_t from, size_t to) {
        uses_.resize(s_.vars.size(), 0);
        usedAt_.resize(s_.vars.size(), 0);
        definedAt_.resize(s_.vars.size(), 0);
        inside_.resize(s_.vars.size(), 0);
        ++turn_;
        std::vector<int> defined, used, held, out;
        std::set<int> seen;
        bool round = false;
        const auto use = [&](int v, long n) {
            if (v < 0)
                return;
            if (std::exchange(usedAt_[size_t(v)], turn_) != turn_) {
                inside_[size_t(v)] = 0;
                used.push_back(v);
            }
            inside_[size_t(v)] += n;
        };
        const auto define = [&](int v) {
            if (std::exchange(definedAt_[size_t(v)], turn_) != turn_)
                defined.push_back(v);
        };
        for (size_t i = from; i < to; ++i)
            scan(b[i], [&](int v) { use(v, 1); }, define, [&](int body) {
                if (!seen.insert(body).second)
                    return;
                held.push_back(body);
                round = round || shape(body)->round;
            });
        if (round) {
            const Whole* w = whole(held);
            if (!w)
                return {-1};
            for (const std::vector<int>* these : {&used, &defined})
                for (int v : *these)
                    if (w->made.count(v)) {
                        const auto open = std::lower_bound(w->gives.begin(), w->gives.end(), std::pair<int, long>(v, std::numeric_limits<long>::min()));
                        if (open == w->gives.end() || open->first != v)
                            out.push_back(v);
                    }
            if (!out.empty())
                return out;
            for (int v : std::vector<int>(defined))
                if (const auto n = w->counts.find(v); n != w->counts.end() && !w->made.count(v))
                    use(v, n->second);
            for (const auto& [v, n] : w->gives) {
                define(v);
                use(v, n);
            }
        } else {
            for (int body : held) {
                const Shape& s = *shape(body);
                for (const auto& [v, n] : s.uses)
                    use(v, n);
                for (const auto& [v, n] : s.gives) {
                    define(v);
                    use(v, n);
                }
            }
        }
        for (int v : defined)
            if ((usedAt_[size_t(v)] == turn_ ? inside_[size_t(v)] : 0) != uses_[size_t(v)])
                out.push_back(v);
        return out;
    }
    void countIn(Stmt& st, std::map<int, long>& uses, std::set<int>& seen) {
        const auto add = [&](int v, long n) {
            if (const auto it = uses.find(v); it != uses.end())
                it->second += n;
        };
        scan(st, [&](int v) { add(v, 1); }, [](int) {}, [&](int body) {
            if (!seen.insert(body).second)
                return;
            const Shape* s = unused(body) ? nullptr : shape(body);
            if (s && !s->round) {
                for (const auto& [v, n] : s->uses)
                    add(v, n);
            } else if (const Whole* w = s ? whole({body}) : nullptr) {
                for (auto& [v, n] : uses)
                    if (const auto counted = w->counts.find(v); counted != w->counts.end())
                        n += counted->second;
            } else {
                for (Block& run : s_.bodies[size_t(body)].invocations)
                    for (Stmt& inner : run)
                        countIn(inner, uses, seen);
            }
        });
    }
    const Whole* whole(std::vector<int> bodies) {
        std::sort(bodies.begin(), bodies.end());
        if (const auto known = wholes_.find(bodies); known != wholes_.end())
            return &known->second;
        if (spent_ > kMaxSpent)
            return nullptr;
        Whole w;
        std::vector<int> todo = bodies;
        std::set<int> seen(todo.begin(), todo.end());
        std::function<void(Stmt&)> look = [&](Stmt& st) {
            ++spent_;
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Expr::Op::Var || x.op == Expr::Op::Linear) {
                        if (x.var >= 0)
                            ++w.counts[x.var];
                        else
                            w.item = w.item || x.var <= kItem;
                    } else if (x.op == Expr::Op::Index && x.kids[0].op == Expr::Op::Var && x.kids[1].op == Expr::Op::Number) {
                        w.items.emplace(x.kids[0].var, x.kids[1].num);
                    } else if (x.op == Expr::Op::Function && x.body >= 0 && seen.insert(x.body).second) {
                        todo.push_back(x.body);
                    }
                });
            });
            for (int r : st.results)
                if (r >= 0)
                    w.made.insert(r);
            if ((st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch) && st.var >= 0)
                ++w.counts[st.var];
            if (st.kind == Stmt::Kind::Loop && st.var >= 0)
                w.made.insert(st.var);
            for (Block& sub : st.blocks)
                for (Stmt& inner : sub)
                    look(inner);
        };
        while (!todo.empty()) {
            const int body = todo.back();
            todo.pop_back();
            for (Block& run : s_.bodies[size_t(body)].invocations)
                for (Stmt& st : run)
                    look(st);
        }
        uses_.resize(s_.vars.size(), 0);
        for (int v : w.made) {
            const auto counted = w.counts.find(v);
            const long n = counted == w.counts.end() ? 0 : counted->second;
            if (n != uses_[size_t(v)])
                w.gives.emplace_back(v, n);
        }
        std::sort(w.gives.begin(), w.gives.end());
        return &wholes_.emplace(std::move(bodies), std::move(w)).first->second;
    }
    template <class U, class D, class F>
    static void scan(Stmt& st, U&& use, D&& define, F&& held) {
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if ((x.op == Expr::Op::Var || x.op == Expr::Op::Linear) && x.var >= 0)
                    use(x.var);
                else if (x.op == Expr::Op::Function && x.body >= 0)
                    held(x.body);
            });
        });
        for (int r : st.results)
            if (r >= 0)
                define(r);
        if ((st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch) && st.var >= 0)
            use(st.var);
        if (st.kind == Stmt::Kind::Loop && st.var >= 0)
            define(st.var);
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                scan(inner, use, define, held);
    }

// by LeakD - leakd.fr
    const Shape* shape(int body) {
        if (const auto known = shapes_.find(body); known != shapes_.end())
            return &known->second;
        if (std::find(opening_.begin(), opening_.end(), body) != opening_.end())
            return nullptr;
        opening_.push_back(body);
        Making made;
        Names names;
        Body& b = s_.bodies[size_t(body)];
        for (size_t i = 0; i < b.params.size(); ++i)
            names[b.params[i]] = i + 1;
        const Sequence plain;
        std::vector<int> defined;
        uint64_t at = 1000;
        for (Block& run : b.invocations) {
            made.hash.both("run");
            for (Stmt& st : run) {
                print(st, plain, names, made.hash, nullptr, &made);
                nameResults(st, ++at, names);
                gather(st, defined);
            }
        }
        for (int p : b.params)
            made.counts.erase(p);
        uses_.resize(s_.vars.size(), 0);
        std::sort(defined.begin(), defined.end());
        defined.erase(std::unique(defined.begin(), defined.end()), defined.end());
        for (int v : defined) {
            const auto counted = made.counts.find(v);
            const long n = counted == made.counts.end() ? 0 : counted->second;
            if (n != uses_[size_t(v)])
                made.gives.emplace_back(v, n);
            if (counted != made.counts.end())
                made.counts.erase(counted);
        }
        made.uses.assign(made.counts.begin(), made.counts.end());
        for (int inner : made.holds)
            holders_[inner].push_back(body);
        opening_.pop_back();
        return &shapes_.emplace(body, std::move(static_cast<Shape&>(made))).first->second;
    }
    void stale(int body) {
        wholes_.clear();
        shapes_.erase(body);
        const auto held = holders_.find(body);
        if (held == holders_.end())
            return;
        const std::vector<int> up = std::move(held->second);
        holders_.erase(held);
        for (int holder : up)
            stale(holder);
    }
    bool unused(int body) const { return size_t(body) >= refs_.size() || refs_[size_t(body)] == 0; }

// leakd.fr
    Block fresh(Block copy) {
        std::map<int, int> to;
        std::set<int> seen;
        std::vector<int> defined;
        for (Stmt& st : copy)
            gather(st, defined);
        for (int v : defined)
            if (!to.count(v)) {
                const Var like = s_.vars[size_t(v)];
                to[v] = s_.newVar(like.hint, like.local);
                s_.vars.back().entries = like.entries;
            }
        std::set<int> done;
        for (Stmt& st : copy)
            rename(st, to, done);
        return copy;
    }

    void own(Stmt& st, const std::set<int>& made, std::map<int, int>* copies = nullptr) {
        std::map<int, int> of;
        if (!copies)
            copies = &of;
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if (x.op != Expr::Op::Function || x.body < 0)
                    return;
                if (const auto done = copies->find(x.body); done != copies->end())
                    x.body = done->second;
                else if (mentions(x.body, made))
                    x.body = copied(x.body, made, *copies);
            });
        });
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                own(inner, made, copies);
    }
    bool mentions(int body, const std::set<int>& made) {
        if (const Shape* s = shape(body); s && !s->round)
            return std::any_of(s->uses.begin(), s->uses.end(), [&](const auto& use) { return use.first <= kItem || made.count(use.first); });
        const Whole* w = whole({body});
        return !w || w->item || std::any_of(made.begin(), made.end(), [&](int v) { return w->counts.count(v) != 0; });
    }
    int copied(int index, const std::set<int>& made, std::map<int, int>& copies) {
        const int now = int(s_.bodies.size());
        copies[index] = now;
        s_.bodies.push_back(s_.bodies[size_t(index)]);
        Body copy = s_.bodies.back();
        std::vector<int> defined = copy.params;
        for (Block& run : copy.invocations)
            for (Stmt& st : run)
                gather(st, defined);
        std::map<int, int> to;
        for (int v : defined)
            if (v >= 0 && !to.count(v)) {
                const Var like = s_.vars[size_t(v)];
                to[v] = s_.newVar(like.hint, like.local);
                s_.vars.back().entries = like.entries;
            }
        std::set<int> inside = made, done;
        inside.insert(defined.begin(), defined.end());
        for (Block& run : copy.invocations)
            for (Stmt& st : run) {
                ++spent_;
                own(st, inside, &copies);
                rename(st, to, done);
            }
        auto put = [&](int& v) {
            if (auto it = to.find(v); it != to.end())
                v = it->second;
        };
        for (int& p : copy.params)
            put(p);
        for (auto& numbers : copy.numbers) {
            std::map<int, double> renamed;
            for (const auto& [v, n] : numbers) {
                int now = v;
                put(now);
                renamed[now] = n;
            }
            numbers = std::move(renamed);
        }
        for (Body::Read& read : copy.reads)
            put(read.var);
        for (std::vector<Body::Told>& run : copy.told)
            for (Body::Told& t : run)
                put(t.var);
        s_.bodies[size_t(now)] = std::move(copy);
        stale(now);
        return now;
    }
    static void gather(Stmt& st, std::vector<int>& defined) {
        for (int r : st.results)
            if (r >= 0)
                defined.push_back(r);
        if (st.kind == Stmt::Kind::Loop && st.var >= 0)
            defined.push_back(st.var);
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                gather(inner, defined);
    }
    void rename(Stmt& st, const std::map<int, int>& to, std::set<int>& done) {
        auto put = [&](int& v) {
            if (auto it = to.find(v); it != to.end())
                v = it->second;
        };
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if (x.op == Expr::Op::Var || x.op == Expr::Op::Linear) {
                    put(x.var);
                } else if (x.op == Expr::Op::Function && x.body >= 0 && unused(x.body) && done.insert(x.body).second) {
                    stale(x.body);
                    Body& body = s_.bodies[size_t(x.body)];
                    put(body.oldVar);
                    put(body.nameVar);
                    for (Block& run : body.invocations)
                        for (Stmt& inner : run)
                            rename(inner, to, done);
                }
            });
        });
        for (int& r : st.results)
            put(r);
        put(st.var);
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                rename(inner, to, done);
    }

// by Prostone
    void print(const Expr& e, const Sequence& q, const Names& names, Hash& h, std::vector<Expr*>* slots, Making* made) {
        if (!e.note.empty())
            h.both(e.note);
        if (e.op == Expr::Op::Index && e.kids[0].op == Expr::Op::Var && e.kids[1].op == Expr::Op::Number) {
            const int list = e.kids[0].var;
            if (q.list >= 0 && list == q.list && e.kids[1].num == q.index)
                return h.both("@");
            if (made && !names.count(list)) {
                ++made->counts[list];
                h.both("P");
                return h.both(uint64_t(made->place(list, e.kids[1].num)));
            }
        }
        Expr* slot = const_cast<Expr*>(&e);
        switch (e.op) {
        case Expr::Op::Number:
            h.both("N");
            h.value(bitsOf(e.num));
            if (slots) slots->push_back(slot);
            return;
        case Expr::Op::String:
            h.both("S");
            h.value(e.text);
            if (slots) slots->push_back(slot);
            return;
        case Expr::Op::Var:
        case Expr::Op::Linear:
            if (e.op == Expr::Op::Linear) {
                h.both(bitsOf(e.num));
                h.both(bitsOf(e.add));
            }
            if (made && e.var != -1)
                ++made->counts[e.var];
            if (auto own = names.find(e.var); own != names.end()) {
                h.both("L");
                if (made || e.op == Expr::Op::Linear) {
                    h.both(own->second);
                } else {
                    h.own(own->second);
                    if (slots) slots->push_back(slot);
                }
            } else if (made) {
                h.both("O");
                h.both(uint64_t(made->place(e.var, kNoItem)));
            } else {
                h.both("V");
                h.value(uint64_t(e.var));
                if (slots && e.op == Expr::Op::Var) slots->push_back(slot);
            }
            break;
        case Expr::Op::Code:
            if (isFlag(e)) {
                h.both("B");
                h.value(e.text);
                Hash::add(h.flags, std::string_view(e.text));
                if (slots) slots->push_back(slot);
            } else {
                h.both(e.text);
            }
            return;
        case Expr::Op::Function: {
            h.both("F");
            h.both(e.body < 0 ? 0 : 1 + uint64_t(s_.bodies[size_t(e.body)].invocations.size()));
            const Shape* s = e.body >= 0 ? shape(e.body) : nullptr;
            if (!s) {
                if (made && e.body >= 0)
                    made->round = true;
                return;
            }
            Hash in = s->hash;
            for (const auto& [var, item] : s->from) {
                const bool one = !std::isnan(item);
                if (one && q.list >= 0 && var == q.list && item == q.index) {
                    in.both("@");
                } else if (auto own = names.find(var); own != names.end()) {
                    in.both("L");
                    in.both(own->second);
                    if (one)
                        in.value(bitsOf(item));
                } else if (made) {
                    in.both("O");
                    in.both(uint64_t(made->place(var, item)));
                } else {
                    in.both("V");
                    in.value(uint64_t(var));
                    if (one)
                        in.value(bitsOf(item));
                }
            }
            h.take(in);
            if (made) {
                made->round = made->round || s->round;
                if (made->holds.insert(e.body).second) {
                    for (const auto& [var, n] : s->uses)
                        made->counts[var] += n;
                    made->gives.insert(made->gives.end(), s->gives.begin(), s->gives.end());
                }
            }
            return;
        }
        default:
            h.both(uint64_t(e.op));
            h.both(e.text);
        }
        h.both(uint64_t(e.kids.size()));
        for (const Expr& k : e.kids)
            print(k, q, names, h, slots, made);
    }

// made by Prostone - leakd.fr
    void print(const Stmt& st, const Sequence& q, Names& names, Hash& h, std::vector<Expr*>* slots, Making* made, int depth = 0) {
        h.both(uint64_t(st.kind) | uint64_t(st.loop) << 8 | uint64_t(st.protect) << 16 | uint64_t(st.detached) << 17 | uint64_t(st.exhausted) << 18 | uint64_t(st.read) << 19);
        h.both(st.method);
        h.both(st.note);
        for (const std::string& line : st.lead)
            h.both(line);
        forEachExpr(st, [&](const Expr& e) { print(e, q, names, h, slots, made); });
        if ((st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch) && st.var >= 0) {
            const auto own = names.find(st.var);
            h.both(own != names.end() ? "l" : "v");
            h.both(own != names.end() ? own->second : made ? uint64_t(made->place(st.var, kNoItem)) : uint64_t(st.var));
            if (made)
                ++made->counts[st.var];
        }
        uint64_t at = 14695981039346656037ull;
        for (const Block& block : st.blocks) {
            if (st.kind == Stmt::Kind::Loop && st.var >= 0)
                names[st.var] = 7 + uint64_t(depth);
            h.both("{");
            for (const Stmt& each : block) {
                print(each, q, names, h, slots, made, depth + 1);
                nameResults(each, at++, names);
            }
            h.both("}");
        }
    }
    static void nameResults(const Stmt& st, uint64_t like, Names& names) {
        for (size_t r = 0; r < st.results.size(); ++r)
            if (st.results[r] >= 0)
                names[st.results[r]] = (like ^ (r + 1)) * 1099511628211ull;
    }

    void prepare(Sequence& q) {
        scratch_.clear();
        prepare(q, scratch_);
    }
    void prepare(Sequence& q, Names& names) {
        std::map<uint64_t, uint64_t> before;
        q.steps.clear();
        q.steps.reserve(q.size());
        for (size_t pos = 0; pos < q.size(); ++pos) {
            Hash h;
            print(q.at(pos), q, names, h, nullptr, nullptr);
            q.steps.push_back(h);
            nameResults(q.at(pos), h.blind + 31 * before[h.blind]++, names);
        }
    }

// LeakD Env Logger
    static char truth(const Stmt& st, size_t r) { return r < st.truth.size() ? st.truth[r] : '?'; }

    struct View {
        int sequence;
        size_t pos, end;
        bool open;
    };

    class Merger {
    public:
        Merger(Answers& a, std::vector<Way>& sequences, const std::vector<uint64_t>& numbers, bool loose) : a_(a), q_(sequences), numbers_(numbers), loose_(loose) {}

        bool run() {
            std::vector<View> all;
            for (size_t i = 0; i < q_.size(); ++i) {
                q_[i].local.clear();
                std::fill(q_[i].nodes.begin(), q_[i].nodes.end(), -1);
                all.push_back({int(i), 0, q_[i].size(), q_[i].cut});
            }
            return merge(all, top_, 0) && work_ < kMaxWork;
        }

        size_t written() const { return nodes_.size(); }
        size_t work() const { return work_; }
        size_t columns() const { return columns_.size(); }
        const std::map<double, Expr>& column(size_t c) const { return columns_[c]; }

        size_t follows(const Sequence& q) const {
            std::map<int, size_t> met;
            size_t pos = 0;
            return follow(top_, q, pos, met) ? pos : std::string::npos;
        }

        Block write() {
            askAll(top_);
            Block out;
            write(top_, out);
            fuse(out);
            return out;
        }

    private:
        Answers& a_;
        std::vector<Way>& q_;
        const std::vector<uint64_t>& numbers_;
        const bool loose_;
        std::set<int> put_;
        bool skipped_ = false;
        std::deque<Node> nodes_;
        std::vector<std::vector<std::string>> truths_;
        std::vector<int> top_, questions_;
        std::vector<std::map<double, Expr>> columns_;
        size_t work_ = 0;

// by LeakD
        const Hash& step(const View& v) const { return q_[size_t(v.sequence)].steps[v.pos]; }
        Stmt& stmt(const View& v) const { return q_[size_t(v.sequence)].at(v.pos); }
        size_t everySo(const std::vector<View>& views) const {
            std::vector<uint64_t> turns;
            size_t all = 0;
            for (const Way& q : q_)
                all += q.times;
            for (const View& v : views)
                turns.insert(turns.end(), q_[size_t(v.sequence)].turns.begin(), q_[size_t(v.sequence)].turns.end());
            if (!numbers_.empty())
                for (uint64_t& turn : turns)
                    turn = numbers_[turn];
            std::sort(turns.begin(), turns.end());
            const size_t every = turns.size() < 3 ? 0 : turns[1] - turns[0];
            if (every < 2 || turns[0] > every || (numbers_.empty() ? turns.back() + every < all : std::binary_search(numbers_.begin(), numbers_.end(), turns.back() + every)))
                return 0;
            for (size_t i = 1; i < turns.size(); ++i)
                if (turns[i] - turns[i - 1] != every)
                    return 0;
            return every;
        }

        size_t times(const std::vector<View>& views) const {
            size_t n = 0;
            for (const View& v : views)
                n += q_[size_t(v.sequence)].times;
            return n;
        }

        bool merge(std::vector<View> views, std::vector<int>& out, int depth) {
            if (depth > 7)
                return false;
            for (;;) {
                if ((work_ += views.size() + 1) > kMaxWork)
                    return false;
                std::erase_if(views, [](const View& v) { return v.pos == v.end && v.open; });
                if (views.empty())
                    return true;
                const size_t ended = size_t(std::count_if(views.begin(), views.end(), [](const View& v) { return v.pos == v.end; }));
                if (ended == views.size())
                    return true;
                bool full = !ended, form = !ended;
                for (size_t i = 1; i < views.size() && form; ++i) {
                    full = full && step(views[i]).full == step(views[0]).full;
                    form = step(views[i]).form == step(views[0]).form;
                }
                if (form && full && !skipped_) {
                    take(views, out, {}, false);
                    continue;
                }
                if (form && agree(views, out, false))
                    continue;
                if (split(views, out, depth)) {
                    skipped_ = true;
                    continue;
                }
                if (form && loose_ && agree(views, out, true))
                    continue;
                if (loose_ && some(views, out, depth)) {
                    skipped_ = true;
                    continue;
                }
                return false;
            }
        }

// Discord: prostone_hel - leakd.fr
        void take(std::vector<View>& views, std::vector<int>& out, std::vector<std::pair<size_t, Expr>> slots, bool varies) {
            Node n;
            const View* shown = &views[0];
            auto given = [&](const View& v) {
                const Stmt& st = stmt(v);
                return std::count_if(st.results.begin(), st.results.end(), [](int r) { return r >= 0; });
            };
            for (const View& v : views)
                if (given(v) > given(*shown))
                    shown = &v;
            n.sequence = shown->sequence;
            n.pos = shown->pos;
            n.slots = std::move(slots);
            n.varies = varies;
            const int id = int(nodes_.size());
            nodes_.push_back(std::move(n));
            std::vector<std::string> truths(q_.size());
            bool asks = false;
            for (View& v : views) {
                Way& q = q_[size_t(v.sequence)];
                const Stmt& st = q.at(v.pos);
                q.nodes[v.pos] = id;
                for (size_t r = 0; r < st.results.size(); ++r)
                    if (st.results[r] >= 0)
                        q.local[st.results[r]] = {id, int(r)};
                truths[size_t(v.sequence)] = st.truth;
                asks = asks || !st.truth.empty();
                ++v.pos;
            }
            truths_.resize(size_t(id) + 1);
            if (asks) {
                truths_[size_t(id)] = std::move(truths);
                questions_.push_back(id);
            }
            out.push_back(id);
        }

        int varOf(int node, int result) {
            Node& n = nodes_[size_t(node)];
            const Stmt& st = q_[size_t(n.sequence)].at(n.pos);
            if (n.vars.size() <= size_t(result))
                n.vars.resize(size_t(result) + 1, -1);
            if (n.vars[size_t(result)] < 0) {
                if (size_t(result) < st.results.size() && st.results[size_t(result)] >= 0) {
                    n.vars[size_t(result)] = st.results[size_t(result)];
                } else {
                    const bool screen = st.method.starts_with("WorldTo");
                    n.vars[size_t(result)] = a_.s_.newVar(screen && result == 1 ? "onScreen" : screen ? "point" : st.method == "IsA" ? "isOne" : "answer");
                }
            }
            return n.vars[size_t(result)];
        }

// by LeakD - leakd.fr
        char answered(int node, int sequence, size_t r) const {
            const std::vector<std::string>& all = truths_[size_t(node)];
            const std::string& t = all.empty() ? std::string() : all[size_t(sequence)];
            return r < t.size() ? t[r] : '?';
        }

        bool agree(std::vector<View>& views, std::vector<int>& out, bool loose) {
            std::vector<std::vector<Expr*>> slots(views.size());
            for (size_t i = 0; i < views.size(); ++i) {
                Hash h;
                Way& q = q_[size_t(views[i].sequence)];
                a_.print(stmt(views[i]), q, q.names, h, &slots[i], nullptr);
                if (slots[i].size() != slots[0].size())
                    return false;
            }
            std::vector<std::pair<size_t, Expr>> written;
            const bool others = std::any_of(views.begin(), views.end(), [&](const View& v) { return step(v).held != step(views[0]).held; });
            if (others && !loose)
                return false;
            bool varies = others;
            const size_t columns = columns_.size();
            for (size_t j = 0; j < slots[0].size(); ++j) {
                auto all = [&](auto&& holds) {
                    for (size_t i = 0; i < views.size(); ++i)
                        if (!holds(i))
                            return false;
                    return true;
                };
                if (all([&](size_t i) { return sameExpr(*slots[i][j], *slots[0][j]); }))
                    continue;
                work_ += views.size();
                if (isVar(*slots[0][j]) && q_[size_t(views[0].sequence)].names.count(slots[0][j]->var)) {
                    if (all([&](size_t i) { return sameOwn(q_[size_t(views[i].sequence)], slots[i][j]->var, q_[size_t(views[0].sequence)], slots[0][j]->var); }))
                        continue;
                    columns_.resize(columns);
                    return false;
                }
                std::optional<Expr> made;
                if (all([&](size_t i) { return isFlag(*slots[i][j]); })) {
                    for (size_t k = questions_.size(); k-- > 0 && !made && k + 60 > questions_.size();)
                        for (size_t r = 0; r < 4 && !made; ++r)
                            for (const char yes : {'y', 'n'})
                                if (!made && all([&](size_t i) {
                                        const char t = answered(questions_[k], views[i].sequence, r);
                                        return t != '?' && (t == yes) == (slots[i][j]->text == "true");
                                    })) {
                                    made = Expr::variable(varOf(questions_[k], int(r)));
                                    if (yes == 'n')
                                        made = Expr::of(Expr::Op::Not, {std::move(*made)});
                                }
                } else if (all([&](size_t i) { return slots[i][j]->op == Expr::Op::Number; })) {
                    made = fromGiven(views, [&](size_t i) { return slots[i][j]->num; });
                }
                if (!made && q_[0].list >= 0 && !(loose && slots[0][j]->op == Expr::Op::Number))
                    made = withItem(views, [&](size_t i) -> const Expr& { return *slots[i][j]; });
                if (!made) {
                    if (!loose) {
                        columns_.resize(columns);
                        return false;
                    }
                    varies = true;
                    continue;
                }
                written.emplace_back(j, std::move(*made));
            }
            take(views, out, std::move(written), varies);
            return true;
        }

// leakd.fr
        static bool sameOwn(const Way& a, int x, const Way& b, int y) {
            const auto one = a.local.find(x), other = b.local.find(y);
            if (one != a.local.end() && other != b.local.end())
                return one->second == other->second;
            const auto first = a.names.find(x), second = b.names.find(y);
            return one == a.local.end() && other == b.local.end() && first != a.names.end() && second != b.names.end() && first->second == second->second;
        }

        template <class F>
        std::optional<Expr> fromGiven(const std::vector<View>& views, F&& value) {
            const Way& first = q_[size_t(views[0].sequence)];
            for (size_t back = 1; back <= 40 && back <= views[0].pos; ++back) {
                const size_t pos = views[0].pos - back;
                const int node = first.nodes[pos];
                const auto gave = a_.given_.find(first.at(pos).seq);
                if (node < 0 || !first.at(pos).seq || gave == a_.given_.end())
                    continue;
                for (const Body::Given* g : gave->second) {
                    if (g->flag || g->num != value(0))
                        continue;
                    bool all = true;
                    for (size_t i = 1; i < views.size() && all; ++i) {
                        const Way& q = q_[size_t(views[i].sequence)];
                        all = false;
                        for (size_t p = views[i].pos; p-- > 0 && !all;)
                            if (q.nodes[p] == node) {
                                if (const auto other = a_.given_.find(q.at(p).seq); other != a_.given_.end())
                                    for (const Body::Given* o : other->second)
                                        all = all || (o->result == g->result && std::string_view(o->field) == g->field && o->num == value(i));
                                break;
                            }
                    }
                    if (!all)
                        continue;
                    Expr made = Expr::variable(varOf(node, g->result));
                    return *g->field ? Expr::field(std::move(made), g->field) : made;
                }
            }
            return std::nullopt;
        }

        template <class F>
        std::optional<Expr> withItem(const std::vector<View>& views, F&& value) {
            std::map<double, Expr> rows;
            for (size_t i = 0; i < views.size(); ++i)
                for (const double n : q_[size_t(views[i].sequence)].indexes) {
                    const Expr& e = value(i);
                    if (e.op != Expr::Op::Var && e.op != Expr::Op::String && e.op != Expr::Op::Number)
                        return std::nullopt;
                    if (e.op == Expr::Op::Var && q_[size_t(views[i].sequence)].names.count(e.var))
                        return std::nullopt;
                    auto [at, added] = rows.emplace(n, e);
                    if (!added && !sameExpr(at->second, e))
                        return std::nullopt;
                }
            if (rows.size() > 64)
                return std::nullopt;
            for (size_t c = 0; c < columns_.size(); ++c) {
                bool same = true;
                for (const auto& [n, e] : rows)
                    if (auto known = columns_[c].find(n); known != columns_[c].end())
                        same = same && sameExpr(known->second, e);
                if (same) {
                    columns_[c].insert(rows.begin(), rows.end());
                    return Expr::variable(kColumn - int(c));
                }
            }
            columns_.push_back(std::move(rows));
            return Expr::variable(kColumn - int(columns_.size() - 1));
        }

// by Prostone
        std::optional<size_t> comesTo(const View& v, uint64_t like) const {
            const Way& q = q_[size_t(v.sequence)];
            if (!like)
                return v.end;
            for (size_t p = v.pos; p < v.end; ++p)
                if (q.steps[p].blind == like)
                    return p;
            return v.open ? std::optional<size_t>(v.end) : std::nullopt;
        }

        const std::set<std::string>* heard(int node, const View& v) const {
            const Way& q = q_[size_t(v.sequence)];
            if (!v.pos || q.nodes[v.pos - 1] != node)
                return nullptr;
            const auto all = q.said.find(v.pos - 1);
            return all == q.said.end() || all->second.size() > kMaxTexts ? nullptr : &all->second;
        }
        std::vector<std::pair<std::vector<size_t>, std::vector<std::string>>> byText(int node, const std::vector<View>& views, const std::function<uint64_t(const View&)>& next) const {
            std::map<uint64_t, std::vector<size_t>> groups;
            std::map<std::string, std::set<uint64_t>> where;
            for (size_t i = 0; i < views.size(); ++i) {
                const std::set<std::string>* all = heard(node, views[i]);
                if (!all)
                    return {};
                const uint64_t to = next(views[i]);
                groups[to].push_back(i);
                for (const std::string& s : *all)
                    where[s].insert(to);
            }
            std::vector<std::pair<std::vector<size_t>, std::vector<std::string>>> out;
            for (const auto& [to, which] : groups) {
                std::vector<std::string> texts;
                bool alone = true;
                for (const auto& [text, at] : where)
                    if (at.count(to)) {
                        alone = alone && at.size() == 1;
                        texts.push_back(text);
                    }
                if (alone && texts.size() <= 3 && groups.size() > 1)
                    out.emplace_back(which, std::move(texts));
            }
            std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
            return out;
        }

// made by Prostone - leakd.fr
        bool split(std::vector<View>& views, std::vector<int>& out, int depth) {
            std::set<uint64_t> values;
            for (const View& v : views)
                values.insert(v.pos < v.end ? step(v).full : 0);
            const bool moving = loose_ && values.size() > 4;
            auto next = [&](const View& v) { return v.pos >= v.end ? 0 : moving ? step(v).blind : step(v).full; };
            for (size_t k = questions_.size(); k-- > 0 && k + 40 > questions_.size();) {
                const int question = questions_[k];
                const auto texts = byText(question, views, next);
                for (size_t r = 0; r < 4 + texts.size(); ++r) {
                    std::vector<size_t> yes, no;
                    bool known = true;
                    for (size_t i = 0; r < 4 && i < views.size() && known; ++i) {
                        const char t = answered(question, views[i].sequence, r);
                        known = t != '?';
                        (t == 'y' ? yes : no).push_back(i);
                    }
                    if (r >= 4) {
                        yes = texts[r - 4].first;
                        for (size_t i = 0; i < views.size(); ++i)
                            if (!std::binary_search(yes.begin(), yes.end(), i))
                                no.push_back(i);
                    }
                    work_ += views.size();
                    if (!known || yes.empty() || no.empty())
                        continue;
                    std::set<uint64_t> after;
                    for (size_t i : yes)
                        after.insert(next(views[i]));
                    if (std::any_of(no.begin(), no.end(), [&](size_t i) { return after.count(next(views[i])) != 0; }))
                        continue;
                    const View& lead = views[*std::min_element(no.begin(), no.end(), [&](size_t a, size_t b) {
                        return std::pair(views[a].open, views[a].end - views[a].pos) < std::pair(views[b].open, views[b].end - views[b].pos); })];
                    const Way& l = q_[size_t(lead.sequence)];
                    size_t tried = 0;
                    for (size_t p = lead.pos; p <= lead.end && tried < 60; ++p, ++tried) {
                        const uint64_t like = p < lead.end ? l.steps[p].blind : 0;
                        std::vector<size_t> to(views.size());
                        bool met = true;
                        for (size_t i = 0; i < views.size() && met; ++i) {
                            work_ += 1 + (views[i].end - views[i].pos) / 8;
                            const std::optional<size_t> at = comesTo(views[i], like);
                            met = at.has_value();
                            if (met)
                                to[i] = *at;
                        }
                        if (work_ > kMaxWork)
                            return false;
                        if (!met)
                            continue;
                        auto part = [&](const std::vector<size_t>& which) {
                            std::vector<View> some;
                            for (size_t i : which)
                                some.push_back({views[i].sequence, views[i].pos, to[i], views[i].open && to[i] == views[i].end});
                            return some;
                        };
                        Node n;
                        n.kind = Node::Kind::If;
                        n.asked = question;
                        n.result = r < 4 ? int(r) : 0;
                        if (r >= 4)
                            n.texts = texts[r - 4].second;
                        const size_t asked = questions_.size(), columns = columns_.size();
                        const bool holds = merge(part(yes), n.yes, depth + 1) && merge(part(no), n.no, depth + 1);
                        questions_.resize(asked);
                        if (!holds) {
                            columns_.resize(columns);
                            continue;
                        }
                        if (n.yes.empty() && n.no.empty())
                            return false;
                        varOf(question, r < 4 ? int(r) : 0);
                        const int id = int(nodes_.size());
                        nodes_.push_back(std::move(n));
                        truths_.resize(size_t(id) + 1);
                        out.push_back(id);
                        for (size_t i = 0; i < views.size(); ++i)
                            views[i].pos = to[i];
                        return true;
                    }
                }
            }
            return false;
        }

// LeakD Env Logger
        bool some(std::vector<View>& views, std::vector<int>& out, int depth) {
            const View& lead = *std::min_element(views.begin(), views.end(), [](const View& a, const View& b) {
                return std::pair(a.open, a.end - a.pos) < std::pair(b.open, b.end - b.pos); });
            const Way& l = q_[size_t(lead.sequence)];
            for (size_t p = lead.pos; p <= lead.end; ++p) {
                const uint64_t like = p < lead.end ? l.steps[p].blind : 0;
                std::vector<size_t> to;
                std::vector<View> more;
                for (const View& v : views) {
                    const std::optional<size_t> at = comesTo(v, like);
                    if (!at)
                        break;
                    to.push_back(*at);
                    if (*at > v.pos)
                        more.push_back({v.sequence, v.pos, *at, v.open && *at == v.end});
                }
                if (to.size() != views.size())
                    continue;
                if (more.empty() || more.size() == views.size())
                    return false;
                Node n;
                n.kind = Node::Kind::Some;
                n.some = times(more);
                n.of = times(views);
                n.every = everySo(more);
                const size_t asked = questions_.size();
                if (!merge(more, n.yes, depth + 1))
                    return false;
                questions_.resize(asked);
                const int id = int(nodes_.size());
                nodes_.push_back(std::move(n));
                truths_.resize(size_t(id) + 1);
                out.push_back(id);
                for (size_t i = 0; i < views.size(); ++i)
                    views[i].pos = to[i];
                return true;
            }
            return false;
        }

        bool follow(const std::vector<int>& list, const Sequence& q, size_t& pos, std::map<int, size_t>& met) const {
            for (int id : list) {
                const Node& n = nodes_[size_t(id)];
                if (n.kind == Node::Kind::Step) {
                    if (pos >= q.size())
                        return q.cut;
                    if (q.steps[pos].blind != q_[size_t(n.sequence)].steps[n.pos].blind)
                        return false;
                    met[id] = pos++;
                } else if (n.kind == Node::Kind::If) {
                    const auto asked = met.find(n.asked);
                    if (asked == met.end())
                        return false;
                    const Stmt& before = q.at(asked->second);
                    const char t = n.texts.empty() ? truth(before, size_t(n.result)) : before.said.empty() ? '?' : std::find(n.texts.begin(), n.texts.end(), before.said.str()) != n.texts.end() ? 'y' : 'n';
                    if (t == '?' || !follow(t == 'y' ? n.yes : n.no, q, pos, met))
                        return false;
                } else {
                    size_t ahead = pos;
                    std::map<int, size_t> also = met;
                    if (follow(n.yes, q, ahead, also)) {
                        pos = ahead;
                        met = std::move(also);
                    }
                }
            }
            return true;
        }

// by LeakD
        void askAll(const std::vector<int>& list) {
            for (int id : list) {
                Node& n = nodes_[size_t(id)];
                if (n.kind == Node::Kind::If)
                    varOf(n.asked, n.result);
                askAll(n.yes);
                askAll(n.no);
            }
        }

        void write(const std::vector<int>& list, Block& out) {
            for (int id : list) {
                Node n = nodes_[size_t(id)];
                while (n.kind == Node::Kind::Some && n.yes.size() == 1 && nodes_[size_t(n.yes[0])].kind == Node::Kind::Some) {
                    n.some = nodes_[size_t(n.yes[0])].some;
                    n.yes = std::vector<int>(nodes_[size_t(n.yes[0])].yes);
                }
                Stmt st;
                if (n.kind == Node::Kind::Step) {
                    const Way& q = q_[size_t(n.sequence)];
                    st = q.at(n.pos);
                    std::set<int> made;
                    for (const auto& [var, where] : q.local)
                        made.insert(var);
                    if (q.list >= 0)
                        made.insert(q.list);
                    a_.own(st, made);
                    put_.clear();
                    std::vector<Expr*> slots;
                    Hash h;
                    Names names = q.names;
                    a_.print(st, q, names, h, &slots, nullptr);
                    std::map<Expr*, const Expr*> instead;
                    for (const auto& [j, e] : n.slots)
                        if (j < slots.size())
                            instead[slots[j]] = &e;
                    forEachExpr(st, [&](Expr& e) { put(e, q, instead); });
                    for (Block& sub : st.blocks)
                        for (Stmt& inner : sub)
                            putAll(inner, q, instead);
                    for (size_t r = 0; r < st.results.size(); ++r)
                        if (st.results[r] >= 0)
                            st.results[r] = varOf(id, int(r));
                    const std::vector<int>& vars = nodes_[size_t(id)].vars;
                    if (st.results.size() < vars.size())
                        st.results.resize(vars.size(), -1);
                    for (size_t r = 0; r < vars.size(); ++r)
                        if (vars[r] >= 0)
                            st.results[r] = vars[r];
                    st.suspended = false;
                    if (n.varies)
                        st.note += st.note.empty() ? "varies" : ", varies";
                } else {
                    st.kind = Stmt::Kind::Cases;
                    Block yes, no;
                    write(n.yes, yes);
                    write(n.no, no);
                    if (n.kind == Node::Kind::Some) {
                        st.args = {Expr::code("true")};
                        const size_t last = n.every % 10;
                        const bool teen = n.every % 100 / 10 == 1;
                        st.caseNotes = {n.every ? "every " + std::to_string(n.every) + (teen || last > 3 || !last ? "th" : last == 1 ? "st" : last == 2 ? "nd" : "rd") + " time"
                                                : std::to_string(n.some) + " of " + std::to_string(n.of) + (numbers_.empty() ? " times, why is not in the log" : " times that the log tells, why is not in it")};
                        st.blocks.push_back(std::move(yes));
                    } else {
                        Expr when = Expr::variable(varOf(n.asked, n.result));
                        if (!n.texts.empty()) {
                            std::vector<Expr> any;
                            for (const std::string& s : n.texts)
                                any.push_back(Expr::of(Expr::Op::Equals, {when, Expr::string(s)}));
                            when = any.size() == 1 ? any[0] : Expr::of(Expr::Op::Or, std::move(any));
                        }
                        if (yes.empty()) {
                            when = Expr::of(Expr::Op::Not, {std::move(when)});
                            std::swap(yes, no);
                        }
                        st.args = {std::move(when)};
                        st.caseNotes = {""};
                        st.blocks.push_back(std::move(yes));
                        if (!no.empty()) {
                            st.args.emplace_back().op = Expr::Op::None;
                            st.caseNotes.emplace_back();
                            st.blocks.push_back(std::move(no));
                        }
                    }
                }
                out.push_back(std::move(st));
            }
        }

// Discord: prostone_hel - leakd.fr
        void put(Expr& e, const Way& q, const std::map<Expr*, const Expr*>& instead) {
            if (auto other = instead.find(&e); other != instead.end()) {
                e = *other->second;
                return;
            }
            if (q.list >= 0)
                if (auto n = placeIn(e, q.list); n && *n == q.index) {
                    const std::string note = e.note;
                    e = Expr::variable(kItem);
                    e.note = note;
                    return;
                }
            if (isVar(e)) {
                if (auto own = q.local.find(e.var); own != q.local.end())
                    e.var = varOf(own->second.first, own->second.second);
            } else if (e.op == Expr::Op::Function && e.body >= 0 && a_.unused(e.body) && put_.insert(e.body).second) {
                a_.stale(e.body);
                for (Block& run : a_.s_.bodies[size_t(e.body)].invocations)
                    for (Stmt& inner : run)
                        putAll(inner, q, instead);
            }
            for (Expr& k : e.kids)
                put(k, q, instead);
        }
        void putAll(Stmt& st, const Way& q, const std::map<Expr*, const Expr*>& instead) {
            forEachExpr(st, [&](Expr& e) { put(e, q, instead); });
            for (Block& sub : st.blocks)
                for (Stmt& inner : sub)
                    putAll(inner, q, instead);
        }

        void fuse(Block& b) {
            std::map<int, long> uses;
            std::vector<int> made;
            for (Stmt& st : b)
                gather(st, made);
            for (int v : made)
                uses[v] = 0;
            std::set<int> seen;
            for (Stmt& st : b)
                a_.countIn(st, uses, seen);
            fuse(b, uses);
        }
        void fuse(Block& b, const std::map<int, long>& uses) {
            Block out;
            for (Stmt& st : b) {
                for (Block& sub : st.blocks)
                    fuse(sub, uses);
                if (st.kind == Stmt::Kind::Cases && !out.empty() && !st.args.empty()) {
                    const bool negative = st.args[0].op == Expr::Op::Not;
                    Expr& whole = negative ? st.args[0].kids[0] : st.args[0];
                    const bool compares = whole.op == Expr::Op::Equals;
                    Expr& asked = compares ? whole.kids[0] : whole;
                    Stmt& before = out.back();
                    if (asked.op == Expr::Op::Var && asked.var >= 0 && uses.count(asked.var) && uses.at(asked.var) == 1 && !before.results.empty() && before.results[0] == asked.var &&
                        std::all_of(before.results.begin() + 1, before.results.end(), [](int r) { return r < 0; })) {
                        if (before.kind == Stmt::Kind::Define && before.read) {
                            Expr read = before.args[0];
                            asked = std::move(read);
                            out.pop_back();
                        } else if (before.kind == Stmt::Kind::Call && !compares && !before.protect && !before.detached && before.note.empty() && before.frame.empty() && !before.depth) {
                            Stmt question = std::move(before);
                            question.kind = Stmt::Kind::If;
                            question.results.clear();
                            question.answer = negative ? 0 : 1;
                            question.blocks = std::move(st.blocks);
                            out.pop_back();
                            out.push_back(std::move(question));
                            continue;
                        }
                    }
                }
                out.push_back(std::move(st));
            }
            b = std::move(out);
        }
    };

// by LeakD - leakd.fr
    struct Ways {
        std::vector<Way> of;
        size_t tangle = 0;
        std::vector<uint64_t> numbers;
    };
    Ways different(const std::vector<const Sequence*>& all) {
        std::unordered_map<uint64_t, size_t> known;
        Ways ways;
        std::vector<Way>& out = ways.of;
        std::vector<uint64_t> alike;
        std::unordered_map<uint64_t, size_t> group;
        uint64_t last = 0;
        const Block* block = nullptr;
        std::set<uint64_t> patterns;
        uint64_t pattern = 0;
        size_t turns = 0;
        std::vector<uint64_t> shapes;
        auto close = [&] {
            if (turns && patterns.insert(pattern).second)
                ways.tangle += turns;
            pattern = turns = 0;
        };
        for (size_t turn = 0; turn < all.size(); ++turn) {
            const Sequence& q = *all[turn];
            Hash h;
            for (size_t i = 0; i < q.size(); ++i) {
                const uint64_t told = Hash::of(q.at(i).truth.str());
                h.value(q.steps[i].full);
                h.value(told);
                Hash::add(h.blind, q.steps[i].blind);
                Hash::add(h.blind, told);
                Hash::add(h.flags, q.steps[i].flags);
            }
            h.both(q.cut ? "cut" : "whole");
            Hash::add(h.blind, h.flags);
            const uint64_t shape = h.blind;
            if (q.list >= 0)
                Hash::add(h.blind, bitsOf(q.index));
            if (q.list >= 0 && (q.block != block || (!out.empty() && q.index <= lastIndex_)))
                close(), last = 0;
            lastIndex_ = q.index;
            block = q.block;
            if (q.list < 0)
                shapes.push_back(shape);
            if (shape != last) {
                last = shape;
                Hash::add(pattern, shape);
                Hash::add(pattern, bitsOf(q.index));
                turns += q.list >= 0 || q.size();
            }
            auto [it, added] = known.emplace(h.full, out.size());
            if (added && brief_) {
                if (size_t& n = group[h.blind]; n >= kAlike) {
                    const auto like = std::find(alike.begin(), alike.end(), h.blind);
                    it->second = size_t(like - alike.begin());
                    added = false;
                } else {
                    ++n;
                }
            }
            if (added) {
                Way& way = out.emplace_back();
                static_cast<Sequence&>(way) = q;
                prepare(way, way.names);
                way.nodes.assign(way.size(), -1);
                way.indexes = {q.index};
                way.turns = {uint32_t(turn)};
                hear(way, q);
                alike.push_back(h.blind);
            } else {
                Way& like = out[it->second];
                ++like.times;
                like.turns.push_back(uint32_t(turn));
                hear(like, q);
                if (q.list >= 0 && std::find(like.indexes.begin(), like.indexes.end(), q.index) == like.indexes.end())
                    like.indexes.push_back(q.index);
            }
        }
        close();
        for (size_t period = 1; period <= 8 && !shapes.empty() && ways.tangle > period; ++period) {
            bool again = true;
            for (size_t i = period + 3; i < shapes.size() && again; ++i)
                again = shapes[i] == shapes[i - period];
            if (again && shapes.size() > 2 * period + 3)
                ways.tangle = period;
        }
        return ways;
    }
    static constexpr size_t kMaxTexts = 256;
    static void hear(Way& way, const Sequence& q) {
        for (size_t i = 0; i < q.size(); ++i)
            if (const Stmt& st = q.at(i); !st.said.empty())
                if (std::set<std::string>& all = way.said[i]; all.size() <= kMaxTexts)
                    all.insert(st.said);
    }
    double lastIndex_ = 0;
    static std::vector<const Sequence*> pointers(const std::vector<Sequence>& all) {
        std::vector<const Sequence*> out;
        for (const Sequence& q : all)
            out.push_back(&q);
        return out;
    }

// leakd.fr
    std::unique_ptr<Merger> merged(Ways& different, bool exact = false) {
        std::vector<Way>& ways = different.of;
        if (ways.empty())
            return nullptr;
        if (ways.size() > kMaxWays || spent_ > kMaxSpent || std::any_of(ways.begin(), ways.end(), [](const Way& q) { return q.size() > kMaxSteps; })) {
            unsaid_ += !exact;
            return nullptr;
        }
        size_t statements = 0;
        for (const Way& q : ways)
            statements += q.size();
        statements = std::max(statements, different.tangle * statements / ways.size());
        for (const bool loose : {false, true}) {
            if (loose && (exact || !brief_ || different.tangle <= kTangle))
                break;
            auto m = std::make_unique<Merger>(*this, ways, different.numbers, loose);
            const bool said = m->run();
            spent_ += m->work();
            if (said && (!loose || m->written() * 3 < statements))
                return m;
        }
        return nullptr;
    }

    struct Listing {
        size_t block = 0, def = 0;
        int list = -1;
        int depth = 0;
        std::string site;
        std::vector<Sequence> items;
        size_t end = 0;
        bool usable = true;
    };

    static bool lists(const Stmt& st) {
        static constexpr std::string_view names[] = {"GetPlayers", "GetChildren", "GetDescendants", "GetTagged", "GetPartsInPart", "GetPartBoundsInBox", "GetPartBoundsInRadius", "GetTouchingParts", "GetConnections"};
        return st.kind == Stmt::Kind::Call && !st.results.empty() && st.results[0] >= 0 && !st.protect && !st.detached &&
               std::find(std::begin(names), std::end(names), std::string_view(st.method)) != std::end(names);
    }
    static bool waits(const Stmt& st) {
        if (st.kind != Stmt::Kind::Call || st.detached)
            return false;
        if (!st.method.empty())
            return st.method == "Wait";
        return (st.target.op == Expr::Op::Code && st.target.text == "wait") || (st.target.op == Expr::Op::Field && st.target.text == "wait");
    }
    static void way(const Expr& e, std::string& out) {
        if (e.op == Expr::Op::Index)
            out += '@';
        else if (e.op == Expr::Op::Var)
            out += 'V';
        else
            out += e.text + char('A' + int(e.op));
        if (e.op != Expr::Op::Index)
            for (const Expr& k : e.kids)
                way(k, out);
    }

// by Prostone
    bool items(std::vector<Block*>& blocks) {
        std::vector<Listing> all;
        std::map<int, size_t> of;
        std::vector<std::vector<std::vector<std::pair<int, double>>>> mentions(blocks.size());
        for (size_t b = 0; b < blocks.size(); ++b) {
            Block& block = *blocks[b];
            std::map<std::string, int> turn;
            mentions[b].resize(block.size());
            for (size_t i = 0; i < block.size(); ++i) {
                std::set<int> seen;
                if (!of.empty())
                    places(block[i], of, mentions[b][i], seen);
                if (waits(block[i]))
                    turn.clear();
                if (!lists(block[i]))
                    continue;
                Listing l;
                l.block = b;
                l.def = i;
                l.list = block[i].results[0];
                for (const auto& [list, n] : mentions[b][i])
                    l.depth = std::max(l.depth, all[of[list]].depth + 1);
                l.site = block[i].method + "/" + std::to_string(l.depth) + "/";
                way(block[i].target, l.site);
                l.site += "/" + std::to_string(turn[l.site]++);
                of[l.list] = all.size();
                all.push_back(std::move(l));
            }
        }
        for (size_t k = 0; k < all.size(); ++k) {
            Listing& l = all[k];
            Block& block = *blocks[l.block];
            l.end = block.size();
            for (size_t other = k + 1; other < all.size() && all[other].block == l.block; ++other)
                if (all[other].site == l.site) {
                    l.end = all[other].def;
                    break;
                }
            for (size_t i = l.def + 1; i < l.end; ++i) {
                const std::vector<std::pair<int, double>>& here = mentions[l.block][i];
                const auto mine = std::find_if(here.begin(), here.end(), [&](const auto& m) { return m.first == l.list; });
                if (mine == here.end())
                    continue;
                if (l.items.empty() || mine->second > l.items.back().index) {
                    if (!l.items.empty())
                        l.items.back().to = i;
                    Sequence q;
                    q.block = &block;
                    q.from = i;
                    q.to = i + 1;
                    q.list = l.list;
                    q.index = mine->second;
                    l.items.push_back(std::move(q));
                } else if (mine->second < l.items.back().index) {
                    l.end = i;
                    break;
                } else {
                    l.items.back().to = i + 1;
                }
            }
            if (!l.items.empty())
                l.items.back().to = lastOf(block, l.items.back(), l.end);
        }
        int deepest = -1;
        for (const Listing& l : all)
            if (!l.items.empty())
                deepest = std::max(deepest, l.depth);
        if (deepest < 0)
            return false;
        std::map<std::string, std::vector<size_t>> sites;
        for (size_t k = 0; k < all.size(); ++k)
            if (all[k].depth == deepest)
                sites[all[k].site].push_back(k);
        struct Change {
            size_t block, from, to;
            Block with;
        };
        std::vector<Change> changes;
        for (auto& [site, which] : sites)
            for (Change& c : loopsOf<Change>(blocks, all, which))
                changes.push_back(std::move(c));
        std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.block != b.block ? a.block < b.block : a.from > b.from; });
        size_t in = blocks.size(), begins = 0;
        for (Change& c : changes) {
            if (c.block == in && c.to > begins)
                continue;
            in = c.block;
            begins = c.from;
            replace(*blocks[c.block], c.from, c.to, std::move(c.with));
        }
        return !changes.empty();
    }

// made by Prostone - leakd.fr
    void replace(Block& b, size_t from, size_t to, Block with) {
        changed_ = true;
        wholes_.clear();
        for (size_t i = from; i < to; ++i)
            direct(b[i], -1);
        for (Stmt& st : with)
            direct(st, 1);
        const size_t same = std::min(to - from, with.size());
        std::move(with.begin(), with.begin() + std::ptrdiff_t(same), b.begin() + std::ptrdiff_t(from));
        if (same < to - from)
            b.erase(b.begin() + std::ptrdiff_t(from + same), b.begin() + std::ptrdiff_t(to));
        else
            b.insert(b.begin() + std::ptrdiff_t(from + same), std::make_move_iterator(with.begin() + std::ptrdiff_t(same)), std::make_move_iterator(with.end()));
    }

    void places(Stmt& st, const std::map<int, size_t>& of, std::vector<std::pair<int, double>>& out, std::set<int>& seen) {
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if (x.op == Expr::Op::Index && x.kids[0].op == Expr::Op::Var && x.kids[1].op == Expr::Op::Number && of.count(x.kids[0].var))
                    out.emplace_back(x.kids[0].var, x.kids[1].num);
                else if (x.op == Expr::Op::Function && x.body >= 0 && seen.insert(x.body).second) {
                    const Shape& s = *shape(x.body);
                    if (const Whole* w = s.round ? whole({x.body}) : nullptr) {
                        for (const auto& [list, turn] : of)
                            for (auto it = w->items.lower_bound({list, -std::numeric_limits<double>::infinity()}); it != w->items.end() && it->first == list; ++it)
                                out.push_back(*it);
                        return;
                    }
                    for (const auto& [var, item] : s.from)
                        if (!std::isnan(item) && of.count(var))
                            out.emplace_back(var, item);
                }
            });
        });
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                places(inner, of, out, seen);
    }

    size_t lastOf(Block& block, const Sequence& q, size_t end) {
        std::set<int> mine;
        size_t last = q.to, known = q.from;
        for (size_t i = q.from; i < end && i < q.from + kMaxSteps; ++i) {
            bool uses = false;
            std::set<int> seen;
            scan(block[i], [&](int v) { uses = uses || mine.count(v); }, [](int) {}, [&](int body) {
                if (uses || mine.empty() || !seen.insert(body).second)
                    return;
                const Shape& s = *shape(body);
                for (const auto& [var, n] : s.uses)
                    uses = uses || mine.count(var);
                if (s.round) {
                    const Whole* w = whole({body});
                    uses = uses || !w || std::any_of(mine.begin(), mine.end(), [&](int v) { return w->counts.count(v) != 0; });
                }
            });
            if (i >= last && !uses && i > last + 6)
                break;
            if (uses || i < last) {
                last = std::max(last, i + 1);
                for (; known <= i; ++known)
                    for (int r : block[known].results)
                        if (r >= 0)
                            mine.insert(r);
            }
        }
        return last;
    }

// LeakD Env Logger
    template <class Change>
    std::vector<Change> loopsOf(std::vector<Block*>& blocks, std::vector<Listing>& all, const std::vector<size_t>& which) {
        std::vector<const Sequence*> whole;
        std::vector<size_t> used;
        size_t several = 0;
        for (size_t k : which) {
            Listing& l = all[k];
            for (Sequence& q : l.items) {
                q.cut = &q == &l.items.back() && q.to == blocks[l.block]->size() && blocks[l.block]->back().suspended;
                l.usable = l.usable && q.size() <= kMaxSteps && !escapes(*q.block, q.from, q.to);
                if (l.usable)
                    prepare(q);
            }
            if (!l.usable || l.items.empty())
                continue;
            used.push_back(k);
            several += l.items.size() > 1;
            for (size_t i = 0; i + 1 < l.items.size(); ++i)
                whole.push_back(&l.items[i]);
        }
        if (used.empty())
            return {};
        if (!whole.empty()) {
            Ways ways = different(whole);
            if (std::unique_ptr<Merger> text = merged(ways))
                for (size_t k : used) {
                    Sequence& q = all[k].items.back();
                    Sequence longer = q;
                    longer.to = std::min(all[k].end, q.from + kMaxSteps);
                    prepare(longer);
                    longer.cut = longer.to == blocks[all[k].block]->size() && blocks[all[k].block]->back().suspended;
                    if (const size_t length = text->follows(longer); length != std::string::npos && length >= 1 && !escapes(*q.block, q.from, q.from + length)) {
                        q.to = q.from + length;
                        q.cut = longer.cut && q.to == longer.to;
                        prepare(q);
                    }
                }
        }
        const auto rest = [&](size_t k) { return all[k].end - std::min(all[k].end, all[k].items.back().to); };
        const size_t bare = size_t(std::count_if(used.begin(), used.end(), [&](size_t k) { return !rest(k); }));
        if (brief_ && bare < used.size() && bare * 10 >= used.size() * 9)
            for (size_t k : used) {
                Sequence& q = all[k].items.back();
                if (const size_t more = rest(k); more && more <= 8 && !escapes(*q.block, q.from, q.to + more)) {
                    q.to += more;
                    prepare(q);
                }
            }
        std::vector<const Sequence*> every;
        for (size_t k : used)
            for (const Sequence& q : all[k].items)
                every.push_back(&q);
        if (every.size() < 2)
            return {};
        Ways ways = different(every);
        if (!several && ways.of.size() < 2)
            return {};
        std::unique_ptr<Merger> text = merged(ways);
        if (!text)
            return {};
        const Block body = text->write();
        std::vector<Change> out;
        double from = INFINITY;
        std::set<double> rows;
        bool toEnd = true, whole_ = true;
        for (size_t k : used) {
            const Listing& l = all[k];
            from = std::min(from, l.items.front().index);
            const int entries = s_.vars[size_t(l.list)].entries;
            toEnd = toEnd && entries >= 0 && l.items.back().index == double(entries);
            for (size_t i = 0; i < l.items.size(); ++i) {
                rows.insert(l.items[i].index);
                whole_ = whole_ && l.items[i].index == l.items[0].index + double(i);
            }
        }
        for (size_t k : used)
            whole_ = whole_ && all[k].items.front().index == from;
        bool may = false;
        for (size_t k : used)
            for (const double n : rows)
                may = may || s_.vars[size_t(all[k].list)].entries < 0 || n > double(s_.vars[size_t(all[k].list)].entries);
        for (size_t k : which) {
            const Listing& l = all[k];
            if (!l.usable)
                continue;
            const int entries = s_.vars[size_t(l.list)].entries;
            if (l.items.empty() && !(toEnd && whole_ && entries >= 0 && double(entries) < from))
                continue;
            const size_t start = l.items.empty() ? l.def + 1 : l.items.front().from, stop = l.items.empty() ? start : l.items.back().to;
            Change c;
            c.block = l.block;
            c.from = start;
            c.to = stop;
            c.with = {loop(blocks[l.block]->at(l.def), l, *text, body, from, toEnd, whole_, rows, may)};
            out.push_back(std::move(c));
        }
        return out;
    }

// by LeakD
    Stmt loop(const Stmt& def, const Listing& l, const Merger& text, const Block& like, double from, bool toEnd, bool whole, const std::set<double>& rows, bool may) {
        const std::string hint = def.method == "GetPlayers" ? "player" : def.method == "GetChildren" ? "child" : def.method == "GetDescendants" ? "descendant" : "item";
        Block body = like;
        std::vector<int> defined;
        for (Stmt& st : body)
            gather(st, defined);
        const std::set<int> made(defined.begin(), defined.end());
        for (Stmt& st : body)
            own(st, made);
        const int item = s_.newVar(hint);
        Stmt loop;
        loop.kind = Stmt::Kind::Loop;
        const Expr list = Expr::variable(l.list);
        const int entries = s_.vars[size_t(l.list)].entries;
        int row = -1;
        if (!text.columns() && whole && toEnd && from == 1) {
            s_.vars[size_t(item)].local = false;
            loop.loop = Stmt::LoopKind::Each;
            loop.var = item;
            loop.args = {list};
        } else {
            Expr place;
            if (!text.columns() && whole) {
                loop.loop = Stmt::LoopKind::Numeric;
                loop.var = s_.newVar("i", false);
                loop.args = {Expr::number(from), toEnd ? Expr::of(Expr::Op::Size, {list}) : Expr::number(l.items.back().index)};
                place = Expr::variable(loop.var);
            } else {
                loop.loop = Stmt::LoopKind::Each;
                Expr table;
                table.op = Expr::Op::Table;
                auto add = [](Expr& t, Expr e) {
                    t.kids.emplace_back().op = Expr::Op::None;
                    t.kids.push_back(std::move(e));
                };
                for (const double n : rows) {
                    if (!text.columns()) {
                        add(table, Expr::number(n));
                        continue;
                    }
                    Expr tuple;
                    tuple.op = Expr::Op::Table;
                    add(tuple, Expr::number(n));
                    for (size_t c = 0; c < text.columns(); ++c) {
                        const auto known = text.column(c).find(n);
                        add(tuple, known != text.column(c).end() ? known->second : Expr::code("nil"));
                    }
                    add(table, std::move(tuple));
                }
                loop.args = {std::move(table)};
                row = loop.var = s_.newVar(text.columns() ? "row" : "i", false);
                place = text.columns() ? Expr::index(Expr::variable(row), Expr::number(1)) : Expr::variable(row);
            }
            Stmt take;
            take.kind = Stmt::Kind::Define;
            take.read = true;
            take.args = {Expr::index(list, std::move(place))};
            take.results = {item};
            if (may && loop.loop == Stmt::LoopKind::Each) {
                Stmt there;
                there.kind = Stmt::Kind::Cases;
                there.args = {Expr::variable(item)};
                there.caseNotes = {""};
                there.blocks.push_back(std::move(body));
                body.clear();
                body.push_back(std::move(there));
            }
            body.insert(body.begin(), std::move(take));
        }
        settled_.clear();
        for (Stmt& st : body)
            settle(st, item, row);
        loop.blocks.push_back(std::move(body));
        Block one;
        one.push_back(std::move(loop));
        one = fresh(std::move(one));
        return std::move(one[0]);
    }

// Discord: prostone_hel - leakd.fr
    void settle(Stmt& st, int item, int row) {
        forEachExpr(st, [&](Expr& e) { settle(e, item, row); });
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                settle(inner, item, row);
    }
    void settle(Expr& e, int item, int row) {
        if (e.op == Expr::Op::Var && e.var == kItem) {
            e.var = item;
        } else if (e.op == Expr::Op::Var && e.var <= kColumn) {
            const std::string note = e.note;
            e = Expr::index(Expr::variable(row), Expr::number(double(kColumn - e.var + 2)));
            e.note = note;
            return;
        } else if (e.op == Expr::Op::Function && e.body >= 0 && unused(e.body) && settled_.insert(e.body).second) {
            stale(e.body);
            for (Block& run : s_.bodies[size_t(e.body)].invocations)
                for (Stmt& inner : run)
                    settle(inner, item, row);
        }
        for (Expr& k : e.kids)
            settle(k, item, row);
    }

    bool holdsItself(const Sequence& q) {
        bool round = false;
        for (size_t i = 0; i < q.size(); ++i)
            scan(q.at(i), [](int) {}, [](int) {}, [&](int body) { round = round || shape(body)->round; });
        return round;
    }

    void rounds(Block& b) {
        if (b.size() < 12)
            return;
        std::unordered_map<uint64_t, std::vector<size_t>> at;
        Sequence plain;
        plain.block = &b;
        for (size_t i = 0; i < b.size(); ++i)
            if (waits(b[i])) {
                Hash h;
                Names none;
                print(b[i], plain, none, h, nullptr, nullptr);
                at[h.full].push_back(i);
            }
        const std::vector<size_t>* anchors = nullptr;
        for (const auto& [like, where] : at)
            if (!anchors || where.size() > anchors->size() || (where.size() == anchors->size() && where[0] < (*anchors)[0]))
                anchors = &where;
        if (!anchors || anchors->size() < 4)
            return;
        const std::vector<size_t> starts = *anchors;
        std::vector<Sequence> all;
        size_t first = 0;
        for (size_t k = 0; k < starts.size(); ++k) {
            Sequence q;
            q.block = &b;
            q.from = starts[k];
            q.to = k + 1 < starts.size() ? starts[k + 1] : b.size();
            q.cut = k + 1 == starts.size();
            if (q.size() > kMaxSteps || (!q.cut && escapes(b, q.from, q.to))) {
                all.clear();
                first = k + 1;
                continue;
            }
            prepare(q);
            all.push_back(std::move(q));
        }
        if (all.size() < 4)
            return;
        Sequence tail = all.back();
        all.pop_back();
        Ways ways = different(pointers(all));
        if (ways.of.size() < 2 && !holdsItself(all[0]))
            return;
        uint64_t more = 0;
        const size_t waiting = size_t(std::count_if(b.begin() + ptrdiff_t(all[0].from), b.begin() + ptrdiff_t(all[0].to), [](const Stmt& st) { return waits(st); }));
        for (const Sequence& q : all) {
            ways.numbers.push_back(ways.numbers.size() + more / waiting);
            for (size_t i = q.from; i < q.to; ++i)
                more += b[i].more;
        }
        if (!more)
            ways.numbers.clear();
        std::unique_ptr<Merger> text = merged(ways);
        if (!text)
            return;
        tail.cut = b.back().suspended;
        size_t end = tail.from;
        if (const size_t length = text->follows(tail); length != std::string::npos && !escapes(b, tail.from, tail.from + length))
            end = tail.from + length;
        const bool forever = end == b.size() && tail.cut;
        Stmt loop;
        loop.kind = Stmt::Kind::Loop;
        size_t half = size_t(end > tail.from);
        for (size_t i = tail.from; i < end; ++i)
            more += b[i].more;
        if (more)
            half = (size_t(more) + size_t(std::count_if(b.begin() + ptrdiff_t(tail.from), b.begin() + ptrdiff_t(end), [](const Stmt& st) { return waits(st); }))) / waiting;
        const size_t times = all.size() + half;
        for (size_t i = starts[first]; i < end; ++i)
            b[i].more = 0;
        if (forever) {
            loop.loop = Stmt::LoopKind::While;
            loop.note = std::to_string(times) + "+ times";
        } else {
            loop.loop = Stmt::LoopKind::Numeric;
            loop.var = s_.newVar("_", false);
            loop.args = {Expr::number(1), Expr::number(double(times))};
        }
        loop.blocks.push_back(fresh(text->write()));
        Block with;
        with.push_back(std::move(loop));
        replace(b, starts[first], end, std::move(with));
    }

// by LeakD - leakd.fr
    static bool yields(const Block& b) {
        return std::any_of(b.begin(), b.end(), [](const Stmt& st) { return st.suspended || waits(st) || st.method == "WaitForChild" || std::any_of(st.blocks.begin(), st.blocks.end(), [](const Block& s) { return yields(s); }); });
    }

    void runs(Body& body) {
        const size_t count = body.invocations.size();
        if (count < 2 || body.stacked || body.metamethod)
            return;
        std::vector<size_t> makers;
        std::map<std::string, std::vector<size_t>> told;
        for (size_t i = 0; i < count; ++i) {
            Block& run = body.invocations[i];
            if (run.size() > kMaxSteps)
                return;
            if (escapes(run, 0, run.size())) {
                makers.push_back(i);
                if (makers.size() > 4)
                    return;
                continue;
            }
            std::string key;
            if (i < body.told.size())
                for (const Body::Told& t : body.told[i])
                    if (t.kind != 'o')
                        key += std::to_string(t.var) + t.member + '\1' + t.kind + t.value + '\2';
            told[key].push_back(i);
        }
        if (told.empty() || (told.size() > 1 && !makers.empty()))
            return;
        std::vector<char> gone(count, 0);
        struct Text {
            std::vector<size_t> which;
            Ways ways;
            std::unique_ptr<Merger> text;
        };
        std::deque<Text> texts;
        static const std::set<std::string> frames = {"onRenderStepped", "onHeartbeat", "onStepped", "onPreRender", "onPreAnimation", "onPreSimulation", "onPostSimulation"};
        const bool itself = body.observed && frames.count(body.hint) != 0;
        const auto isExplored = [&](size_t i) { return !itself && i < body.synthetic.size() && body.synthetic[i]; };
        std::vector<std::vector<size_t>> groups;
        for (auto& [key, which] : told)
            groups.push_back(std::move(which));
        for (size_t g = 0; g < groups.size(); ++g) {
            std::vector<size_t> which = groups[g];
            if (which.size() < 2)
                continue;
            const auto explored = std::stable_partition(which.begin(), which.end(), [&](size_t i) { return !isExplored(i); });
            const bool both = explored != which.begin() && explored != which.end();
            std::vector<Sequence> all;
            for (size_t i : which) {
                Sequence q;
                q.block = &body.invocations[i];
                q.to = q.block->size();
                q.cut = q.to && q.block->back().suspended;
                prepare(q);
                all.push_back(std::move(q));
            }
            Ways ways = different(pointers(all));
            if (ways.of.size() < 2)
                continue;
            if (!body.skipped.empty() && which.size() == count) {
                for (size_t i = 0; i < count; ++i)
                    ways.numbers.push_back(body.numberOf(which[i]) - 1);
            }
            texts.push_back({which, std::move(ways), nullptr});
            Text& t = texts.back();
            t.text = merged(t.ways, both);
            if (t.text)
                continue;
            if (!both || !makers.empty())
                return;
            texts.pop_back();
            groups.emplace_back(which.begin(), explored);
            groups.emplace_back(explored, which.end());
        }
        for (Text& t : texts) {
            Block one = fresh(t.text->write());
            const std::vector<size_t>& which = t.which;
            for (size_t i : which)
                gone[i] = i != which[0];
            replace(body.invocations[which[0]], 0, body.invocations[which[0]].size(), std::move(one));
            if (which[0] < body.numbers.size())
                body.numbers[which[0]].clear();
        }
        if (std::none_of(gone.begin(), gone.end(), [](char g) { return g != 0; }))
            return;
        if (!makers.empty()) {
            const size_t shown = texts.empty() ? groups[0][0] : texts[0].which[0];
            bool yielding = false;
            for (size_t i : makers)
                yielding = yielding || yields(body.invocations[i]);
            yielding = yielding || yields(body.invocations[shown]);
            Block one;
            int counter = s_.newVar(body.hint + "Count");
            body.counters.push_back(counter);
            Stmt step;
            step.kind = Stmt::Kind::Increment;
            step.var = counter;
            one.push_back(std::move(step));
            if (yielding) {
                Stmt copy;
                copy.kind = Stmt::Kind::Define;
                copy.keep = true;
                copy.args = {Expr::variable(counter)};
                counter = s_.newVar("run");
                copy.results = {counter};
                one.push_back(std::move(copy));
            }
            Stmt branch;
            branch.kind = Stmt::Kind::Cases;
            for (size_t i : makers) {
                for (int v : left(body.invocations[i], 0, body.invocations[i].size()))
                    if (v >= 0)
                        s_.vars[size_t(v)].kept = true;
                branch.args.push_back(Expr::of(Expr::Op::Equals, {Expr::variable(counter), Expr::number(double(body.numberOf(i)))}));
                branch.caseNotes.emplace_back();
                branch.blocks.push_back(std::move(body.invocations[i]));
                body.invocations[i].clear();
            }
            branch.args.emplace_back().op = Expr::Op::None;
            branch.caseNotes.emplace_back();
            branch.blocks.push_back(std::move(body.invocations[shown]));
            one.push_back(std::move(branch));
            uses_.resize(s_.vars.size(), 0);
            for (size_t i = 0; i < count; ++i)
                gone[i] = 1;
            gone[shown] = 0;
            body.invocations[shown] = std::move(one);
        }
        auto cut = [&](auto& list) {
            size_t to = 0;
            for (size_t i = 0; i < list.size(); ++i)
                if (i >= count || !gone[i]) {
                    if (to != i)
                        list[to] = std::move(list[i]);
                    ++to;
                }
            list.resize(to);
        };
        for (size_t i = 0; i < count; ++i)
            if (gone[i])
                for (Stmt& st : body.invocations[i])
                    direct(st, -1);
        body.skipped.clear();
        cut(body.invocations);
        cut(body.numbers);
        cut(body.given);
        cut(body.told);
        cut(body.synthetic);
        cut(body.cases);
        cut(body.game);
        cut(body.callers);
        cut(body.passed);
    }
};

// leakd.fr
}

void tellByAnswers(Script& script, bool brief) { Answers(script, brief).run(); }

}
