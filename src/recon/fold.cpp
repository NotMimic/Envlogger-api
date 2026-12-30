// LeakD Env Logger - by Prostone - leakd.fr
#include "core/deeds.h"
#include "recon/ir.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <iterator>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rbx::recon {
namespace {

constexpr size_t kMaxPeriod = 160;
constexpr size_t kMaxList = 200;
constexpr size_t kMaxVarying = 3;
constexpr size_t kMaxShown = 8;
constexpr size_t kMaxSlots = 24;
constexpr size_t kMaxPath = 500;
constexpr size_t kMoving = 24;
constexpr size_t kLongList = 200;
constexpr size_t kDrawn = 40;
constexpr size_t kGrid = 4;
constexpr size_t kMaxCases = 16;
constexpr size_t kMaxListed = 128;
constexpr int kMaxDepth = 32;
constexpr const char* kAndSoOn = ", and so on";

}

bool sameExpr(const Expr& a, const Expr& b) {
    if (a.op != b.op || a.var != b.var || a.body != b.body || a.text != b.text || a.kids.size() != b.kids.size() ||
        a.note != b.note)
        return false;
    if (a.op == Expr::Op::Number || a.op == Expr::Op::Linear)
        if (!((a.num == b.num && std::signbit(a.num) == std::signbit(b.num)) || (a.num != a.num && b.num != b.num)) ||
            a.add != b.add)
            return false;
    for (size_t i = 0; i < a.kids.size(); ++i)
        if (!sameExpr(a.kids[i], b.kids[i]))
            return false;
    return true;
}

// by LeakD - leakd.fr
namespace {

struct Canon {
    std::string shape;
    std::vector<Expr*> slots;
    std::map<int, int> locals;
    bool blind = false;
};

struct Progression {
    enum class Kind { Constant, Number, String } kind = Kind::Constant;
    bool near = false;
    double first = 0, step = 0;
    std::string prefix, suffix;
};

bool parseCounter(std::string_view s, double& out) {
    if (s.empty() || s.size() > 15 || (s.size() > 1 && s[0] == '0'))
        return false;
    out = 0;
    for (char c : s) {
        if (c < '0' || c > '9')
            return false;
        out = out * 10 + (c - '0');
    }
    return true;
}

bool negativeZero(double n) { return n == 0 && std::signbit(n); }

bool writtenExactly(const Progression& p, size_t k, double at) {
    return p.step * (at + double(k)) + (p.first - p.step * at) == p.first + p.step * double(k);
}

double tidy(double n) {
    char digits[40];
    std::snprintf(digits, sizeof digits, "%.10g", n);
    return std::strtod(digits, nullptr);
}

std::optional<Progression> progression(const Expr& a, const Expr& b, double at = 1, bool near = false) {
    Progression p;
    if (sameExpr(a, b))
        return p;
    if (a.op == Expr::Op::Number && b.op == Expr::Op::Number) {
        p.kind = Progression::Kind::Number;
        p.first = a.num;
        p.step = b.num - a.num;
        if (near && (a.num != std::floor(a.num) || b.num != std::floor(b.num)) && std::abs(a.num) < 1e9 && std::abs(b.num) < 1e9) {
            const double step = tidy(p.step), thousandths = step * 10'000;
            if (std::abs(step) >= 1e-4 && std::abs(thousandths - std::round(thousandths)) < 1e-6 * std::max(1.0, std::abs(thousandths))) {
                p.near = true;
                p.first = tidy(a.num);
                p.step = step;
                return p;
            }
        }
        if (negativeZero(a.num) || negativeZero(b.num) || !std::isfinite(p.first) || !std::isfinite(p.step) || p.step == 0 || p.first + p.step != b.num ||
            !writtenExactly(p, 0, at) || !writtenExactly(p, 1, at))
            return std::nullopt;
        return p;
    }
    if (a.op != Expr::Op::String || b.op != Expr::Op::String || !a.note.empty() || !b.note.empty())
        return std::nullopt;
    const std::string &x = a.text, &y = b.text;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t head = 0, tail = 0, limit = std::min(x.size(), y.size());
    while (head < limit && x[head] == y[head])
        ++head;
    while (head > 0 && digit(x[head - 1]))
        --head;
    while (tail < limit - head && x[x.size() - 1 - tail] == y[y.size() - 1 - tail])
        ++tail;
    while (tail > 0 && digit(x[x.size() - tail]))
        --tail;
    double m = 0, n = 0;
    if (!parseCounter(std::string_view(x).substr(head, x.size() - head - tail), m) ||
        !parseCounter(std::string_view(y).substr(head, y.size() - head - tail), n) || m == n)
        return std::nullopt;
    p.kind = Progression::Kind::String;
    p.first = m;
    p.step = n - m;
    p.prefix = x.substr(0, head);
    p.suffix = x.substr(x.size() - tail);
    return p;
}

// leakd.fr
bool follows(const Progression& p, const Expr& first, const Expr& value, size_t k, double at = 1) {
    if (p.kind == Progression::Kind::Constant)
        return sameExpr(first, value);
    double expected = p.first + p.step * double(k);
    if (p.near)
        return value.op == Expr::Op::Number && std::abs(value.num - expected) <= 1e-6 * std::max(1.0, std::abs(expected));
    if (p.kind == Progression::Kind::Number)
        return value.op == Expr::Op::Number && value.num == expected && !negativeZero(value.num) && writtenExactly(p, k, at);
    if (value.op != Expr::Op::String || !value.note.empty() || expected < 0)
        return false;
    return value.text == p.prefix + numberText(expected) + p.suffix;
}

Expr progressionExpr(const Progression& p, int var, double mul, double add) {
    Expr linear;
    linear.op = Expr::Op::Linear;
    linear.var = var;
    linear.num = p.near ? tidy(mul) : mul;
    linear.add = p.near ? tidy(add) : add;
    if (p.kind == Progression::Kind::Number)
        return linear;
    if (p.prefix.empty() && p.suffix.empty())
        return Expr::of(Expr::Op::Invoke, {Expr::code("tostring"), std::move(linear)});
    Expr e;
    e.op = Expr::Op::Concat;
    e.kids = {Expr::string(p.prefix), std::move(linear), Expr::string(p.suffix)};
    return e;
}

bool listable(const Expr& e) {
    switch (e.op) {
    case Expr::Op::Number:
    case Expr::Op::String:
    case Expr::Op::Var: return true;
    case Expr::Op::Construct:
        return std::all_of(e.kids.begin(), e.kids.end(), [](const Expr& k) { return k.op == Expr::Op::Number; });
    case Expr::Op::Code: return !e.unknown && e.text != "nil" && e.text != "...";
    default: return false;
    }
}

std::string bareLead(const std::string& line) {
    const size_t from = line.find('"'), to = line.rfind('"');
    return from == std::string::npos || to == from ? line : line.substr(to);
}

// by Prostone
void leadsOf(Stmt& st, std::vector<std::string*>& out) {
    for (std::string& line : st.lead)
        out.push_back(&line);
    for (Block& sub : st.blocks)
        for (Stmt& inner : sub)
            leadsOf(inner, out);
}

class Numbering {
public:
    void clear() {
        vars.clear();
        ++round_;
    }
    int find(int var) const { return size_t(var) < marks_.size() && marks_[var].first == round_ ? marks_[var].second : -1; }
    int add(int var) {
        if (const int known = find(var); known >= 0)
            return known;
        if (size_t(var) >= marks_.size())
            marks_.resize(size_t(var) + size_t(var) / 2 + 16);
        marks_[var] = {round_, int(vars.size())};
        vars.push_back(var);
        return int(vars.size()) - 1;
    }
    std::vector<int> vars;

private:
    std::vector<std::pair<uint32_t, int>> marks_;
    uint32_t round_ = 1;
};

struct Token {
    enum class Kind { End, Value, Var, Linear, Assigned, Define } kind;
    int var;
    uint64_t text;
    Expr* slot;
};

struct Form {
    bool made = false, braces = false;
    std::vector<Token> tokens;
    std::vector<int> defines;
    std::vector<std::pair<int, long>> reads;
};

// made by Prostone - leakd.fr
struct Round {
    std::vector<uint64_t> shape;
    std::vector<Expr*> slots;
    std::vector<int> defined;
    bool braces = false;
};

struct Plan {
    size_t period = 0, count = 0;
    bool list = false;
    std::vector<Progression> slots;
    std::vector<size_t> varying;
    std::vector<std::vector<Expr*>> rows;
    std::set<size_t> movingSlots;
    std::set<size_t> moving;
    std::map<size_t, int> carried;
    std::vector<int> last;
    bool grid = false;
    size_t coverage() const { return period * count; }
    bool same() const {
        return !list && carried.empty() && moving.empty() && std::all_of(slots.begin(), slots.end(), [](const Progression& p) { return p.kind == Progression::Kind::Constant; });
    }
};

class Simplifier {
public:
    Simplifier(Script& script, bool brief) : s_(script), brief_(brief) {}

    void run() {
        countRefs();
        merged_.assign(s_.bodies.size(), 0);
        countAllUses();
        lookWhenMade();
        dropUnused();
        for (Body& body : s_.bodies)
            for (Block& b : body.invocations)
                filterLoops(b);
        dropQuestions();
        inlineReads();
        inlineWrappers();
        if (brief_)
            evenUses();
        for (size_t body = s_.bodies.size(); body-- > 1;) {
            mergeRuns(int(body));
            if (s_.bodies[body].hook)
                hookArguments(s_.bodies[body]);
            foldBody(int(body));
        }
        mergeRuns(0);
        foldBody(0);
        if (!originals_.empty())
            dropOriginals();
        std::map<int, long> uses;
        for (Body& body : s_.bodies)
            for (Stmt& st : body.block)
                countStmt(st, uses, true);
        for (Body& body : s_.bodies)
            makeWhenMissing(body.block, uses);
        nameFunctions();
        releaseLarge();
        if (brief_)
            cutDescents();
    }

// LeakD Env Logger
    void rollRuns() {
        countRefs();
        merged_.assign(s_.bodies.size(), 0);
        countAllUses();
        for (size_t body = 1; body < s_.bodies.size(); ++body)
            rolling(s_.bodies[body], s_.bodies[body].invocations);
    }

    void relateRuns() {
        countRefs();
        merged_.assign(s_.bodies.size(), 0);
        countAllUses();
        for (size_t body = 1; body < s_.bodies.size(); ++body)
            if (s_.bodies[body].invocations.size() >= 3 && !s_.bodies[body].params.empty())
                relate(s_.bodies[body], s_.bodies[body].invocations);
    }

    void again() {
        countRefs();
        merged_.assign(s_.bodies.size(), 1);
        countAllUses();
        lookWhenMade();
        fold(s_.bodies[0].block, 0, true);
    }

private:
    void foldBody(int body) {
        fold(s_.bodies[size_t(body)].block, 0, true);
        if (!brief_)
            return;
        noteLists(body);
        if (keepInTables(body))
            fold(s_.bodies[size_t(body)].block, 0, true);
    }

    Script& s_;
    const bool brief_;
    int longRounds_ = 0;
    std::vector<int> refs_;
    std::vector<char> merged_;
    std::vector<long> uses_;

    std::vector<Block*> blocksOf(int body) {
        std::vector<Block*> out;
        if (merged_[body]) {
            out.push_back(&s_.bodies[body].block);
        } else {
            for (Block& b : s_.bodies[body].invocations)
                out.push_back(&b);
        }
        return out;
    }

// by LeakD
    std::vector<Block*> allBlocks(int body) {
        std::vector<Block*> out = blocksOf(body);
        for (size_t i = 0; i < out.size(); ++i)
            for (Stmt& st : *out[i])
                for (Block& sub : st.blocks)
                    out.push_back(&sub);
        return out;
    }

    void hookArguments(Body& body) {
        size_t kept = body.metamethod ? 1 : 0;
        if (body.params.size() <= kept)
            return;
        std::vector<int> rest(body.params.begin() + kept, body.params.end());
        body.params.resize(kept);
        std::map<int, long> read;
        for (Stmt& st : body.block)
            countStmt(st, read, true);
        while (!rest.empty() && !read.count(rest.back()))
            rest.pop_back();
        if (rest.empty())
            return;
        for (int v : rest)
            s_.vars[v].local = true;
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.args.push_back(Expr::code("..."));
        def.results = std::move(rest);
        body.block.insert(body.block.begin(), std::move(def));
    }

    static void walk(Expr& e, const std::function<void(Expr&)>& f) {
        f(e);
        for (Expr& k : e.kids)
            walk(k, f);
    }

    static void eachStmt(Block& block, const std::function<void(Stmt&)>& f) {
        for (Stmt& st : block) {
            f(st);
            for (Block& sub : st.blocks)
                eachStmt(sub, f);
        }
    }

// Discord: prostone_hel - leakd.fr
    void countRefs() {
        refs_.assign(s_.bodies.size(), 0);
        for (Body& body : s_.bodies)
            for (Block& b : body.invocations)
                eachStmt(b, [&](Stmt& st) {
                    forEachExpr(st, [&](Expr& e) {
                        walk(e, [&](Expr& x) {
                            if (x.op == Expr::Op::Function && x.body >= 0)
                                ++refs_[x.body];
                        });
                    });
                });
    }

    void countStmt(Stmt& st, std::map<int, long>& out, bool functions, int depth = 0) {
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if ((x.op == Expr::Op::Var || x.op == Expr::Op::Linear) && x.var >= 0)
                    ++out[x.var];
                else if (functions && x.op == Expr::Op::Function && x.body >= 0 && refs_[x.body] == 1 && depth < kMaxDepth)
                    for (Block* b : blocksOf(x.body))
                        for (Stmt& inner : *b)
                            countStmt(inner, out, true, depth + 1);
            });
        });
        if ((st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch) && st.var >= 0)
            ++out[st.var];
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                countStmt(inner, out, functions, depth);
    }

    void countAllUses() {
        std::map<int, long> counts;
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (Block* b : blocksOf(int(body)))
                for (Stmt& st : *b)
                    countStmt(st, counts, false);
        uses_.assign(s_.vars.size(), 0);
        for (auto [var, n] : counts)
            uses_[var] = n;
    }

    long used(int var) const { return size_t(var) < uses_.size() ? uses_[var] : 0; }

// by LeakD - leakd.fr
    void releaseLarge() {
        if (std::none_of(s_.vars.begin(), s_.vars.end(), [](const Var& v) { return v.large; }))
            return;
        Block& main = s_.bodies[0].block;
        std::map<int, size_t> last;
        std::set<int> captured;
        const auto large = [&](int v) { return v >= 0 && s_.vars[size_t(v)].large; };
        for (size_t i = 0; i < main.size(); ++i) {
            std::map<int, long> direct, deep;
            countStmt(main[i], direct, false);
            countStmt(main[i], deep, true);
            for (const auto& [v, n] : deep)
                if (large(v)) {
                    last[v] = i;
                    if (n != direct[v])
                        captured.insert(v);
                }
        }
        for (size_t body = 1; body < s_.bodies.size(); ++body)
            for (Stmt& st : s_.bodies[body].block) {
                std::map<int, long> used;
                countStmt(st, used, false);
                for (const auto& [v, n] : used)
                    if (large(v))
                        captured.insert(v);
            }
        std::map<size_t, std::vector<int>> over;
        for (const auto& [v, i] : last)
            if (!captured.count(v) && i + 1 < main.size())
                over[i].push_back(v);
        if (over.empty())
            return;
        Block out;
        out.reserve(main.size() + last.size());
        for (size_t i = 0; i < main.size(); ++i) {
            out.push_back(std::move(main[i]));
            const auto here = over.find(i);
            for (size_t k = here == over.end() ? 0 : here->second.size(); k-- > 0;) {
                Stmt s;
                s.kind = Stmt::Kind::Assign;
                s.target = Expr::variable(here->second[k]);
                s.args.push_back(Expr::code("nil"));
                s.note = "";
                out.push_back(std::move(s));
            }
        }
        main = std::move(out);
    }

// leakd.fr
    void cutDescents() {
        constexpr size_t kDeep = 8, kLongest = 4;
        std::vector<int> stands(s_.bodies.size());
        walkTree([&](Expr& e, const Path&, const std::vector<char>&) {
            if (e.op == Expr::Op::Function && e.body > 0)
                ++stands[e.body];
        });
        std::vector<std::vector<Expr*>> held(s_.bodies.size());
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            eachStmt(s_.bodies[b].block, [&](Stmt& st) {
                forEachExpr(st, [&](Expr& e) {
                    walk(e, [&](Expr& x) {
                        if (x.op == Expr::Op::Function && x.body > 0 && stands[x.body] == 1)
                            held[b].push_back(&x);
                    });
                });
            });
        const auto look = [&](int body) {
            std::string text;
            eachStmt(s_.bodies[body].block, [&](Stmt& st) {
                text += std::to_string(int(st.kind)) + st.method + '\1' + std::to_string(st.args.size()) + '\1';
                forEachExpr(st, [&](Expr& e) {
                    walk(e, [&](Expr& x) { text += char('A' + int(x.op)) + (x.op == Expr::Op::Field || x.op == Expr::Op::Code || x.op == Expr::Op::String ? x.text : std::string()); });
                });
                text += '\2';
            });
            return text;
        };
        const auto only = [&](int body) {
            Expr* one = nullptr;
            for (Expr* e : held[body])
                if (e->body >= 0 && !s_.bodies[e->body].block.empty()) {
                    if (one)
                        return static_cast<Expr*>(nullptr);
                    one = e;
                }
            return one;
        };
        std::vector<char> seen(s_.bodies.size());
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            for (Expr* start : held[b]) {
                std::vector<Expr*> chain;
                for (Expr* at = start; at && at->body >= 0 && !seen[at->body]; at = only(at->body)) {
                    seen[at->body] = 1;
                    chain.push_back(at);
                }
                if (chain.size() < kDeep)
                    continue;
                std::vector<std::string> looks;
                for (const Expr* e : chain)
                    looks.push_back(look(e->body));
                bool cut = false;
                for (size_t from = 0; from < kLongest && !cut; ++from)
                    for (size_t round = 1; round <= kLongest && !cut; ++round) {
                        size_t same = 0;
                        while (from + same + round < looks.size() && looks[from + same] == looks[from + same + round])
                            ++same;
                        if (same < 4 * round)
                            continue;
                        Expr* rest = chain[from + 2 * round];
                        rest->body = -1;
                        rest->note = "and so on, " + std::to_string(same / round - 1) + " more" + (from + same + round < chain.size() ? ", then something else" : "");
                        cut = true;
                    }
            }
    }

// by Prostone
    std::set<int> originals_;
    void dropOriginals() {
        countAllUses();
        std::function<void(Block&)> tidy = [&](Block& b) {
            for (Stmt& st : b) {
                if (st.kind == Stmt::Kind::Define && st.read && originals_.count(st.results[0]) && !used(st.results[0])) {
                    st.removed = true;
                } else if (st.kind == Stmt::Kind::Call && std::any_of(st.results.begin(), st.results.end(), [&](int r) { return originals_.count(r); })) {
                    for (int& r : st.results)
                        if (r >= 0 && !used(r))
                            r = -1;
                    while (!st.results.empty() && st.results.back() < 0)
                        st.results.pop_back();
                }
                for (Block& sub : st.blocks)
                    tidy(sub);
            }
            std::erase_if(b, [](const Stmt& st) { return st.removed; });
        };
        for (Body& body : s_.bodies)
            tidy(body.block);
    }

    static bool idle(Stmt& st) {
        const bool list = st.kind == Stmt::Kind::Loop && st.loop == Stmt::LoopKind::Each && !st.blocks.empty();
        if ((st.kind != Stmt::Kind::Cases && !list) || !st.lead.empty() || st.removed || std::any_of(st.blocks.begin(), st.blocks.end(), [](const Block& b) { return !b.empty(); }))
            return false;
        bool acts = false;
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                using Op = Expr::Op;
                acts = acts || !(x.op == Op::Code || x.op == Op::Number || x.op == Op::String || x.op == Op::Var || x.op == Op::Linear || x.op == Op::Not || x.op == Op::Equals ||
                                   x.op == Op::Or || x.op == Op::None);
            });
        });
        return !acts;
    }

    void dropUnused() {
        for (const Body& body : s_.bodies)
            if (body.metamethod && body.oldVar >= 0 && !body.invocations.empty())
                originals_.insert(body.oldVar);
        for (bool changed = true; changed;) {
            changed = false;
            for (size_t body = s_.bodies.size(); body-- > 0;) {
                std::vector<Block*> all = allBlocks(int(body));
                for (Block* b : all | std::views::reverse) {
                    for (size_t i = b->size(); i-- > 0;) {
                        Stmt& st = (*b)[i];
                        if (st.kind == Stmt::Kind::Cases && st.blocks.size() > 1 && st.blocks.back().empty() && st.args.back().op == Expr::Op::None) {
                            st.blocks.pop_back();
                            st.args.pop_back();
                            st.caseNotes.resize(st.blocks.size());
                        }
                        if (!idle(st) && (st.kind != Stmt::Kind::Define || st.keep || st.removed || used(st.results[0]) > 0 ||
                                             st.args[0].op == Expr::Op::Function || originals_.count(st.results[0])))
                            continue;
                        std::map<int, long> freed;
                        countStmt(st, freed, false);
                        for (auto [var, n] : freed)
                            uses_[var] -= n;
                        changed = true;
                        if (!st.dropNote.empty()) {
                            Stmt note;
                            note.kind = Stmt::Kind::Comment;
                            note.lead.push_back(std::move(st.dropNote));
                            st = std::move(note);
                            continue;
                        }
                        st.removed = true;
                    }
                    std::erase_if(*b, [](const Stmt& st) { return st.removed; });
                }
            }
        }
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (Block* b : allBlocks(int(body)))
                for (Stmt& st : *b) {
                    if (st.kind != Stmt::Kind::Call)
                        continue;
                    for (int& r : st.results)
                        if (r >= 0 && used(r) == 0 && !originals_.count(r))
                            r = -1;
                    while (!st.results.empty() && st.results.back() < 0)
                        st.results.pop_back();
                }
    }

// made by Prostone - leakd.fr
    void makeWhenMissing(Block& b, const std::map<int, long>& uses) {
        for (Stmt& st : b)
            for (Block& sub : st.blocks)
                makeWhenMissing(sub, uses);
        auto calls = [](const Stmt& st, std::initializer_list<std::string_view> names) {
            return st.kind == Stmt::Kind::Call && st.method.empty() && st.target.op == Expr::Op::Code && !st.protect && !st.detached && st.lead.empty() && !st.args.empty() &&
                   std::find(names.begin(), names.end(), std::string_view(st.target.text)) != names.end();
        };
        for (size_t i = 0; i + 1 < b.size(); ++i) {
            Stmt& asked = b[i];
            if (asked.answer != 0 || !asked.results.empty() || !asked.note.empty() || !calls(asked, {"isfile", "isfolder"}))
                continue;
            const bool folder = asked.target.text == "isfolder";
            size_t made = i + 1;
            if (!folder && made + 1 < b.size() && b[made].kind == Stmt::Kind::Call && b[made].results.size() == 1 && b[made].results[0] >= 0 && b[made].lead.empty() &&
                !b[made].protect && !b[made].detached && uses.count(b[made].results[0]) && uses.at(b[made].results[0]) == 1 && b[made + 1].args.size() == 2 && b[made + 1].args[1].op == Expr::Op::Var &&
                b[made + 1].args[1].var == b[made].results[0])
                ++made;
            if (!(folder ? calls(b[made], {"makefolder"}) : calls(b[made], {"writefile"})) || !sameExpr(b[made].args[0], asked.args[0]))
                continue;
            Stmt test = std::move(asked);
            test.kind = Stmt::Kind::If;
            test.blocks.emplace_back(std::make_move_iterator(b.begin() + std::ptrdiff_t(i + 1)), std::make_move_iterator(b.begin() + std::ptrdiff_t(made + 1)));
            b[i] = std::move(test);
            b.erase(b.begin() + std::ptrdiff_t(i + 1), b.begin() + std::ptrdiff_t(made + 1));
        }
    }

    static bool asks(const Stmt& st) {
        return st.kind == Stmt::Kind::Call && st.answer >= 0 && !st.method.empty() && st.results.empty() && !st.protect && !st.detached &&
               st.note.empty() && st.lead.empty() &&
               (st.target.op == Expr::Op::Var || (st.target.op == Expr::Op::Index && st.target.kids[0].op == Expr::Op::Var && st.target.kids[1].op == Expr::Op::Number));
    }

    void filterLoops(Block& b) {
        if (b.size() < 6 || std::none_of(b.begin(), b.end(), asks))
            return;
        Block out;
        for (size_t i = 0; i < b.size();) {
            size_t end = i;
            if (std::optional<Stmt> loop = asks(b[i]) ? filterLoop(b, i, end) : std::nullopt) {
                out.push_back(std::move(*loop));
                i = end;
                continue;
            }
            for (end = std::max(end, i + 1); i < end; ++i)
                out.push_back(std::move(b[i]));
        }
        b = std::move(out);
    }

// LeakD Env Logger
    std::optional<Stmt> filterLoop(Block& b, size_t from, size_t& end) {
        const Stmt& first = b[from];
        auto question = [&](const Stmt& st) {
            Block bare(1);
            bare[0].args = st.args;
            return exact(bare, 0, 1);
        };
        const std::string asked = question(first);
        auto same = [&](const Stmt& st) {
            return asks(st) && st.method == first.method && st.args.size() == first.args.size() && st.target.op == first.target.op &&
                   (st.target.op != Expr::Op::Index || st.target.kids[0].var == first.target.kids[0].var) && question(st) == asked;
        };
        size_t length = 0;
        end = from;
        for (size_t p = from; p < b.size() && same(b[p]); ++p) {
            end = p + 1;
            if (b[p].answer) {
                size_t next = p + 1;
                while (next < b.size() && next - p <= kMaxPeriod && !same(b[next]))
                    ++next;
                if (next < b.size() && same(b[next]))
                    length = next - p - 1;
                break;
            }
        }
        if (!length)
            return std::nullopt;
        const int item = s_.newVar("item", false);
        uses_.resize(s_.vars.size(), 0);
        std::vector<size_t> yes;
        std::vector<Expr> items;
        std::string like;
        Block body;
        size_t at = from;
        while (at < b.size() && same(b[at])) {
            const size_t stop = at + 1 + (b[at].answer ? length : 0);
            if (stop > b.size())
                break;
            if (b[at].answer) {
                Block one(b.begin() + std::ptrdiff_t(at) + 1, b.begin() + std::ptrdiff_t(stop));
                bool plain = std::none_of(one.begin(), one.end(), same) && selfContained(b, at + 1, length);
                for (Stmt& st : one)
                    plain = plain && put(st, b[at].target, item);
                const std::string text = plain ? exact(one, 0, one.size()) : std::string();
                if (!plain || (!yes.empty() && text != like))
                    break;
                if (yes.empty()) {
                    like = text;
                    body = std::move(one);
                }
                yes.push_back(at);
            }
            items.push_back(b[at].target);
            at = stop;
        }
        end = at;
        if (items.size() < 4 || yes.empty() || yes.size() == items.size() || items.size() > (first.target.op == Expr::Op::Var ? kMaxList : SIZE_MAX))
            return std::nullopt;
        Stmt loop;
        loop.kind = Stmt::Kind::Loop;
        loop.loop = Stmt::LoopKind::Each;
        loop.var = item;
        Expr asker = Expr::variable(item);
        if (first.target.op == Expr::Op::Index) {
            const int list = first.target.kids[0].var;
            const double start = first.target.kids[1].num;
            for (size_t k = 0; k < items.size(); ++k)
                if (items[k].kids[1].num != start + double(k))
                    return std::nullopt;
            if (start == 1 && s_.vars[size_t(list)].entries == int(items.size())) {
                const std::string& hint = s_.vars[size_t(list)].hint;
                s_.vars[size_t(item)].hint = hint == "children" ? "child" : hint == "players" ? "player" : hint == "descendants" ? "descendant" : "item";
                loop.args = {Expr::variable(list)};
            } else {
                s_.vars[size_t(item)].hint = "i";
                loop.loop = Stmt::LoopKind::Numeric;
                loop.args = {Expr::number(start), Expr::number(start + double(items.size()) - 1)};
                Expr counter;
                counter.op = Expr::Op::Linear;
                counter.var = item;
                counter.num = 1;
                asker = Expr::index(Expr::variable(list), std::move(counter));
                for (Stmt& st : body)
                    replace(st, Expr::variable(item), asker);
            }
        } else {
            Expr list;
            list.op = Expr::Op::Table;
            for (Expr& each : items) {
                Expr none;
                none.op = Expr::Op::None;
                list.kids.push_back(std::move(none));
                list.kids.push_back(std::move(each));
            }
            loop.args = {std::move(list)};
        }
        Stmt test;
        test.kind = Stmt::Kind::If;
        test.target = std::move(asker);
        test.method = first.method;
        test.args = first.args;
        test.blocks.push_back(std::move(body));
        loop.blocks.push_back({std::move(test)});
        std::map<int, long> gone, come;
        for (size_t k = from; k < at; ++k)
            countStmt(b[k], gone, true);
        countStmt(loop, come, true);
        for (auto [var, n] : gone)
            uses_[size_t(var)] -= n;
        for (auto [var, n] : come)
            uses_[size_t(var)] += n;
        return loop;
    }

// by LeakD
    static void replace(Expr& e, const Expr& what, const Expr& with) {
        if (sameExpr(e, what)) {
            e = with;
            return;
        }
        for (Expr& k : e.kids)
            replace(k, what, with);
    }
    static void replace(Stmt& st, const Expr& what, const Expr& with) {
        forEachExpr(st, [&](Expr& e) { replace(e, what, with); });
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                replace(inner, what, with);
    }
    static bool put(Stmt& st, const Expr& object, int item) {
        bool plain = true;
        forEachExpr(st, [&](Expr& e) { walk(e, [&](Expr& x) { plain = plain && !(x.op == Expr::Op::Function && x.body >= 0); }); });
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                plain = put(inner, object, item) && plain;
        if (plain)
            replace(st, object, Expr::variable(item));
        return plain;
    }

    void dropQuestions() {
        constexpr size_t kLong = 30'000, kMany = 1000, kKept = 100;
        auto question = [&](const Stmt& st) {
            static constexpr std::string_view names[] = {"IsA", "IsDescendantOf", "IsAncestorOf", "GetAttribute", "GetAttributes", "HasTag", "GetTags", "GetFullName"};
            return st.kind == Stmt::Kind::Call && !st.protect && st.results.empty() && st.note.empty() && st.lead.empty() && st.target.op == Expr::Op::Var &&
                   std::find(std::begin(names), std::end(names), std::string_view(st.method)) != std::end(names);
        };
        std::map<std::string, size_t> asked;
        size_t all = 0, statements = 0;
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (Block* b : blocksOf(int(body))) {
                all += size_t(std::count_if(b->begin(), b->end(), question));
                statements += b->size();
            }
        if (all <= kMany || statements < kLong)
            return;
        size_t kept = 0;
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (Block* b : blocksOf(int(body)))
                std::erase_if(*b, [&](Stmt& st) {
                    if (!question(st) || ++kept <= kKept)
                        return false;
                    std::map<int, long> freed;
                    countStmt(st, freed, true);
                    for (auto [var, n] : freed)
                        uses_[var] -= n;
                    ++asked[st.method];
                    return true;
                });
        std::string line = "left out: " + std::to_string(all - kKept) + " more questions the script does nothing visible with (";
        for (const auto& [method, n] : asked)
            line += (line.back() == '(' ? "" : ", ") + method + " " + std::to_string(n);
        s_.header.push_back(line + ")");
    }

// Discord: prostone_hel - leakd.fr
    void inlineReads() {
        constexpr int kMaxInlined = 100;
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (Block* b : allBlocks(int(body))) {
                size_t next = SIZE_MAX;
                int inlined = 0;
                for (size_t i = b->size(); i-- > 0;) {
                    Stmt& st = (*b)[i];
                    if (st.read && next != SIZE_MAX && inlined < kMaxInlined && used(st.results[0]) == 1) {
                        int var = st.results[0];
                        Expr* found = nullptr;
                        forEachExpr((*b)[next], [&](Expr& e) {
                            walk(e, [&](Expr& x) {
                                if (x.op == Expr::Op::Var && x.var == var)
                                    found = &x;
                            });
                        });
                        if (found) {
                            *found = st.args[0];
                            uses_[var] = 0;
                            st.removed = true;
                            ++inlined;
                            continue;
                        }
                    }
                    if (st.kind != Stmt::Kind::Comment) {
                        next = i;
                        inlined = 0;
                    }
                }
                std::erase_if(*b, [](const Stmt& st) { return st.removed; });
            }
    }

    void inlineWrappers() {
        constexpr int kMaxNested = 8;
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (Block* b : allBlocks(int(body))) {
                int nested = 0;
                for (size_t i = 0; i + 1 < b->size(); ++i) {
                    const int held = std::exchange(nested, 0);
                    if (held >= kMaxNested)
                        continue;
                    Stmt& made = (*b)[i];
                    size_t at = i + 1;
                    if ((*b)[at].kind == Stmt::Kind::Define && (*b)[at].read && at + 1 < b->size() && (*b)[at].args[0].op == Expr::Op::Field)
                        ++at;
                    Stmt& next = (*b)[at];
                    if (made.kind != Stmt::Kind::Call || (next.kind != Stmt::Kind::Call && next.kind != Stmt::Kind::Assign) || made.protect || made.results.size() != 1 ||
                        made.results[0] < 0 || used(made.results[0]) != 1 || !made.method.empty() || !made.lead.empty() ||
                        !made.note.empty() || made.target.op != Expr::Op::Code ||
                        (made.target.text != "newcclosure" && made.target.text != "newlclosure"))
                        continue;
                    int var = made.results[0];
                    for (Expr& a : next.args)
                        if (a.op == Expr::Op::Var && a.var == var) {
                            Expr call;
                            call.op = Expr::Op::Construct;
                            call.text = made.target.text;
                            call.kids = made.args;
                            a = std::move(call);
                            uses_[var] = 0;
                            made.removed = true;
                            nested = held + 1;
                            break;
                        }
                }
                std::erase_if(*b, [](const Stmt& st) { return st.removed; });
            }
    }

// by LeakD - leakd.fr
    void canon(Expr& e, Canon& c, int depth) {
        std::string& o = c.shape;
        if (brief_ && e.varies) {
            o += '~';
            return;
        }
        bool number = e.op == Expr::Op::Number || (e.op == Expr::Op::Var && !c.locals.count(e.var));
        o += number && !c.blind ? '#' : char('A' + int(e.op));
        if (!e.note.empty())
            o += e.note + '\1';
        switch (e.op) {
        case Expr::Op::Number:
        case Expr::Op::String:
            if (!c.blind)
                c.slots.push_back(&e);
            break;
        case Expr::Op::Var:
            if (!c.blind) {
                auto it = c.locals.find(e.var);
                if (it != c.locals.end()) {
                    o += 'L' + std::to_string(it->second);
                } else {
                    c.slots.push_back(&e);
                }
            }
            break;
        case Expr::Op::Linear:
            if (auto it = c.locals.find(e.var); it != c.locals.end())
                o += 'L' + std::to_string(it->second);
            else if (!c.blind)
                o += std::to_string(e.var);
            o += ',' + numberText(e.num) + ',' + numberText(e.add);
            for (Expr& k : e.kids)
                canon(k, c, depth);
            break;
        case Expr::Op::Function:
            if (e.body < 0)
                break;
            if (refs_[e.body] != 1 || depth >= kMaxDepth) {
                o += std::to_string(e.body);
                break;
            }
            {
                Body& body = s_.bodies[e.body];
                o += body.vararg ? 'v' : '-';
                if (!brief_ || !body.lists.empty())
                    o += !body.counters.empty() ? std::to_string(e.body) : std::string();
                else
                    for (int counter : body.counters)
                        define(counter, c);
                for (int p : body.params)
                    define(p, c);
                for (Block* b : blocksOf(e.body)) {
                    o += '{';
                    for (Stmt& st : *b)
                        canon(st, c, depth + 1);
                    o += '}';
                }
            }
            break;
        default:
            o += e.text + '\2';
            o += std::to_string(e.kids.size()) + '(';
            for (Expr& k : e.kids)
                canon(k, c, depth);
            o += ')';
        }
    }

// leakd.fr
    static void define(int var, Canon& c) {
        if (var < 0) {
            c.shape += '-';
            return;
        }
        int ordinal = c.locals.emplace(var, int(c.locals.size())).first->second;
        c.shape += 'D' + (c.blind ? std::string() : std::to_string(ordinal));
    }

    void canon(Stmt& st, Canon& c, int depth) {
        std::string& o = c.shape;
        o += 'S';
        o += char('0' + int(st.kind));
        o += char('0' + int(st.loop));
        o += st.protect ? 'p' : '-';
        o += st.detached ? 'c' : '-';
        o += st.exhausted ? 'x' : '-';
        o += st.method + '\3' + st.note + '\3';
        for (const std::string& line : st.lead)
            o += (depth || !brief_ ? line : bareLead(line)) + '\3';
        for (int r : st.results)
            define(r, c);
        if (st.kind == Stmt::Kind::Assign && st.target.op == Expr::Op::Var) {
            auto it = c.locals.find(st.target.var);
            o += it != c.locals.end() ? "=L" + std::to_string(it->second)
                                      : "=" + (c.blind ? std::string() : std::to_string(st.target.var));
        } else {
            canon(st.target, c, depth);
        }
        o += std::to_string(st.args.size()) + ':';
        for (Expr& a : st.args)
            canon(a, c, depth);
        o += std::to_string(st.frame.size()) + ';' + std::to_string(st.depth) + (st.underNative ? "n;" : ";");
        for (Expr& r : st.frame)
            canon(r, c, depth);
        if (st.kind == Stmt::Kind::Loop)
            define(st.var, c);
        else if (auto it = c.locals.find(st.var); brief_ && it != c.locals.end())
            o += 'l' + std::to_string(it->second);
        else if (st.var >= 0)
            o += 'v' + std::to_string(st.var);
        for (auto [from, to] : st.ranges)
            o += std::to_string(from) + '-' + std::to_string(to) + ',';
        for (const std::vector<std::string>& names : st.names) {
            for (const std::string& name : names)
                o += std::to_string(name.size()) + ':' + name;
            o += '|';
        }
        for (int caller : st.callers)
            o += caller ? 'o' : 'g';
        for (Block& sub : st.blocks) {
            o += '{';
            for (Stmt& inner : sub)
                canon(inner, c, depth);
            o += '}';
        }
    }

// by Prostone
    Canon canonRange(Block& b, size_t from, size_t n) {
        Canon c;
        for (size_t i = from; i < from + n; ++i)
            canon(b[i], c, 0);
        return c;
    }

    class FormWriter {
    public:
        FormWriter(Simplifier& s, Form& out) : s_(s), out_(out) {}

        void write(Stmt& st, int depth) {
            text_ += 'S';
            text_ += char('0' + int(st.kind));
            text_ += char('0' + int(st.loop));
            text_ += st.protect ? 'p' : '-';
            text_ += st.detached ? 'c' : '-';
            text_ += st.exhausted ? 'x' : '-';
            text_ += st.method;
            text_ += '\3';
            text_ += st.note;
            text_ += '\3';
            for (const std::string& line : st.lead)
                text_ += (depth || !s_.brief_ ? line : bareLead(line)) + '\3';
            for (int r : st.results)
                define(r);
            if (st.kind == Stmt::Kind::Assign && st.target.op == Expr::Op::Var)
                token(Token::Kind::Assigned, st.target.var);
            else
                write(st.target, depth);
            number(st.args.size(), ':');
            for (Expr& a : st.args)
                write(a, depth);
            number(st.frame.size(), ';');
            number(st.underNative ? -st.depth : st.depth, ';');
            for (Expr& r : st.frame)
                write(r, depth);
            if (st.kind == Stmt::Kind::Loop)
                define(st.var);
            else if (st.var >= 0 && s_.brief_)
                token(Token::Kind::Assigned, st.var);
            else if (st.var >= 0)
                text_ += 'v', number(st.var, ' ');
            for (auto [from, to] : st.ranges)
                number(from, '-'), number(to, ',');
            for (const std::vector<std::string>& names : st.names) {
                for (const std::string& name : names)
                    number(name.size(), ':'), text_ += name;
                text_ += '|';
            }
            for (int caller : st.callers)
                text_ += caller ? 'o' : 'g';
            for (Block& sub : st.blocks)
                write(sub, depth);
        }

// made by Prostone - leakd.fr
        void end() { token(Token::Kind::End); }

    private:
        void write(Block& b, int depth) {
            text_ += '{';
            for (Stmt& inner : b)
                write(inner, depth);
            text_ += '}';
        }

        void write(Expr& e, int depth) {
            if (s_.brief_ && e.varies) {
                text_ += '~';
                return;
            }
            if (e.op == Expr::Op::Number)
                token(Token::Kind::Value, -1, &e);
            else if (e.op == Expr::Op::Var)
                token(Token::Kind::Var, e.var, &e);
            else
                text_ += char('A' + int(e.op));
            if (!e.note.empty())
                text_ += e.note, text_ += '\1';
            switch (e.op) {
            case Expr::Op::Number:
            case Expr::Op::Var: break;
            case Expr::Op::String: token(Token::Kind::Value, -1, &e); break;
            case Expr::Op::Linear:
                token(Token::Kind::Linear, e.var);
                text_ += numberText(e.num) + ',' + numberText(e.add);
                for (Expr& k : e.kids)
                    write(k, depth);
                break;
            case Expr::Op::Function:
                if (e.body < 0)
                    break;
                if (s_.refs_[e.body] != 1 || depth >= kMaxDepth) {
                    number(e.body, ' ');
                    break;
                }
                text_ += s_.s_.bodies[e.body].vararg ? 'v' : '-';
                if (!s_.brief_ || !s_.s_.bodies[e.body].lists.empty()) {
                    if (!s_.s_.bodies[e.body].counters.empty())
                        number(e.body, ' ');
                } else {
                    for (int counter : s_.s_.bodies[e.body].counters)
                        define(counter);
                }
                for (int p : s_.s_.bodies[e.body].params)
                    define(p);
                for (Block* b : s_.blocksOf(e.body))
                    write(*b, depth + 1);
                break;
            default:
                text_ += e.text;
                text_ += '\2';
                number(e.kids.size(), '(');
                for (Expr& k : e.kids)
                    write(k, depth);
                text_ += ')';
            }
        }

// LeakD Env Logger
        void define(int var) {
            if (var < 0)
                text_ += '-';
            else
                token(Token::Kind::Define, var);
        }

        template <class N> void number(N n, char after) {
            char digits[24];
            text_.append(digits, std::to_chars(digits, digits + sizeof digits, n).ptr);
            text_ += after;
        }

        void token(Token::Kind kind, int var = -1, Expr* slot = nullptr) {
            out_.braces = out_.braces || text_.find('{') != std::string::npos;
            out_.tokens.push_back({kind, var, std::hash<std::string>()(text_), slot});
            text_.clear();
        }

        Simplifier& s_;
        Form& out_;
        std::string text_;
    };

    using Forms = std::vector<Form>;

    Form& formOf(Block& b, Forms& forms, size_t i) {
        Form& f = forms[i];
        if (f.made)
            return f;
        f.made = true;
        FormWriter writer(*this, f);
        writer.write(b[i], 0);
        writer.end();
        std::set<int> defines;
        collectDefined(b[i], defines, 0);
        f.defines.assign(defines.begin(), defines.end());
        std::map<int, long> reads;
        countStmt(b[i], reads, true);
        f.reads.assign(reads.begin(), reads.end());
        return f;
    }

    bool roundAt(Block& b, Forms& forms, size_t from, size_t n, const Round* like, Round& out) {
        auto mix = [](uint64_t text, uint64_t kind, uint64_t n) {
            uint64_t h = (text ^ (n + 1) * 0x9E3779B97F4A7C15ull) * 0xFF51AFD7ED558CCDull + kind;
            return (h ^ h >> 32) * 0xC4CEB9FE1A85EC53ull;
        };
        enum : uint64_t { kEnd, kValue, kLocal, kLinear, kOuterLinear, kAssigned, kOuterAssigned, kDefined };
        numbers_.clear();
        size_t at = 0;
        for (size_t i = from; i < from + n; ++i) {
            const Form& f = formOf(b, forms, i);
            out.braces = out.braces || f.braces;
            for (const Token& t : f.tokens) {
                uint64_t h = 0;
                switch (t.kind) {
                case Token::Kind::End: h = mix(t.text, kEnd, 0); break;
                case Token::Kind::Value:
                    h = mix(t.text, kValue, 0);
                    out.slots.push_back(t.slot);
                    break;
                case Token::Kind::Var:
                    if (const int local = numbers_.find(t.var); local >= 0) {
                        h = mix(t.text, kLocal, uint64_t(local));
                    } else {
                        h = mix(t.text, kValue, 0);
                        out.slots.push_back(t.slot);
                    }
                    break;
                case Token::Kind::Linear:
                case Token::Kind::Assigned: {
                    const int local = numbers_.find(t.var);
                    h = mix(t.text, (t.kind == Token::Kind::Linear ? kLinear : kAssigned) + (local < 0), uint64_t(int64_t(local < 0 ? t.var : local)));
                    break;
                }
                case Token::Kind::Define: h = mix(t.text, kDefined, uint64_t(numbers_.add(t.var))); break;
                }
                if (!like)
                    out.shape.push_back(h);
                else if (at == like->shape.size() || like->shape[at++] != h)
                    return false;
            }
        }
        if (like && at != like->shape.size())
            return false;
        out.defined = numbers_.vars;
        return true;
    }

// by LeakD
    bool unlike(Block& b, Forms& forms, size_t i, size_t period, size_t most) {
        size_t differing = 0;
        bool counts = true;
        for (size_t at = i; at < i + period; ++at) {
            const Form &x = formOf(b, forms, at), &y = formOf(b, forms, at + period);
            if (x.tokens.size() != y.tokens.size())
                return true;
            for (size_t t = 0; t < x.tokens.size(); ++t) {
                const Token &one = x.tokens[t], &other = y.tokens[t];
                if (one.kind != Token::Kind::Value || other.kind != Token::Kind::Value || sameExpr(*one.slot, *other.slot))
                    continue;
                ++differing;
                counts = counts && progression(*one.slot, *other.slot);
                if (!counts && differing > most)
                    return true;
            }
        }
        return false;
    }

    void countReads(Block& b, Forms& forms, size_t from, size_t n) {
        readers_.clear();
        reads_.clear();
        for (size_t i = from; i < from + n; ++i)
            for (auto [var, count] : formOf(b, forms, i).reads) {
                const size_t k = size_t(readers_.add(var));
                if (k == reads_.size())
                    reads_.push_back(0);
                reads_[k] += count;
            }
    }

    long readThere(int var) const {
        const int k = readers_.find(var);
        return k < 0 ? 0 : reads_[k];
    }

    bool selfContained(Block& b, Forms& forms, size_t from, size_t n) {
        countReads(b, forms, from, n);
        for (size_t i = from; i < from + n; ++i)
            for (int var : forms[i].defines)
                if (readThere(var) != used(var))
                    return false;
        return true;
    }

// Discord: prostone_hel - leakd.fr
    Numbering numbers_, readers_;
    std::vector<long> reads_;

    void collectDefined(Stmt& st, std::set<int>& out, int depth) {
        for (int r : st.results)
            if (r >= 0)
                out.insert(r);
        forEachExpr(st, [&](Expr& e) {
            walk(e, [&](Expr& x) {
                if (x.op == Expr::Op::Function && x.body >= 0 && refs_[x.body] == 1 && depth < kMaxDepth)
                    for (Block* sub : blocksOf(x.body))
                        for (Stmt& inner : *sub)
                            collectDefined(inner, out, depth + 1);
            });
        });
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                collectDefined(inner, out, depth);
    }

    bool selfContained(Block& b, size_t from, size_t n) {
        std::set<int> defined;
        std::map<int, long> inside;
        for (size_t i = from; i < from + n; ++i) {
            collectDefined(b[i], defined, 0);
            countStmt(b[i], inside, true);
        }
        return std::all_of(defined.begin(), defined.end(), [&](int var) {
            auto it = inside.find(var);
            return (it == inside.end() ? 0 : it->second) == used(var) || s_.vars[size_t(var)].rolls;
        });
    }

    static std::vector<int> definedBy(const Canon& c) {
        std::vector<int> out(c.locals.size());
        for (auto [var, ordinal] : c.locals)
            out[ordinal] = var;
        return out;
    }

    std::map<size_t, int> carriedSlots(const Round& first, const Round& second) {
        std::map<size_t, int> out;
        if (first.defined.empty() || first.braces)
            return out;
        numbers_.clear();
        for (int var : first.defined)
            numbers_.add(var);
        for (size_t j = 0; j < second.slots.size(); ++j) {
            const Expr& now = *second.slots[j];
            const Expr& before = *first.slots[j];
            if (now.op != Expr::Op::Var || before.op != Expr::Op::Var || now.var == before.var)
                continue;
            if (const int r = numbers_.find(now.var); r >= 0)
                out[j] = r;
        }
        return out;
    }

// by LeakD - leakd.fr
    bool passesOn(Block& b, Forms& forms, size_t from, size_t n, const std::vector<int>& defined, const std::map<size_t, int>& carried) {
        countReads(b, forms, from, n);
        std::vector<long> next(defined.size());
        for (const auto& [slot, r] : carried)
            ++next[r];
        for (size_t r = 0; r < defined.size(); ++r)
            if (used(defined[r]) != readThere(defined[r]) + next[r])
                return false;
        return true;
    }

    static void assigned(const Stmt& st, std::set<int>& out) {
        if (st.kind == Stmt::Kind::Assign && st.target.op == Expr::Op::Var)
            out.insert(st.target.var);
        for (const Block& sub : st.blocks)
            for (const Stmt& inner : sub)
                assigned(inner, out);
    }

    std::optional<Plan> verify(Block& b, Forms& forms, size_t i, size_t period, size_t reps) {
        const bool tall = period >= 10;
        const size_t values = brief_ && (reps >= 4 || tall) ? kMaxShown : kMaxVarying;
        const size_t most = values == kMaxShown ? kMaxSlots : values;
        if (unlike(b, forms, i, period, most))
            return std::nullopt;
        Round first, c;
        roundAt(b, forms, i, period, nullptr, first);
        if (!roundAt(b, forms, i + period, period, &first, c))
            return std::nullopt;
        std::map<size_t, int> carried;
        if (reps >= 3)
            carried = carriedSlots(first, c);
        if (carried.empty() && !selfContained(b, forms, i, period))
            return std::nullopt;
        std::vector<std::vector<int>> defined{first.defined};
        std::vector<std::vector<Expr*>> rows{first.slots};
        std::vector<Progression> slots;
        std::set<size_t> varying;
        size_t progressionCount = 1;
        bool alive = true, unlistable = false;
        for (size_t k = 1; k < reps; ++k) {
            size_t at = i + k * period;
            if (k > 1)
                c = {};
            if ((k > 1 && !roundAt(b, forms, at, period, &first, c)) || (carried.empty() && !selfContained(b, forms, at, period)))
                break;
            if (!carried.empty()) {
                bool follows = std::all_of(carried.begin(), carried.end(), [&](const auto& slot) {
                    const Expr& e = *c.slots[slot.first];
                    return e.op == Expr::Op::Var && e.var == defined.back()[slot.second];
                });
                if (!follows || !passesOn(b, forms, at - period, period, defined.back(), carried))
                    break;
            }
            defined.push_back(std::move(c.defined));
            for (size_t j = 0; j < c.slots.size(); ++j) {
                if (carried.count(j)) {
                    if (k == 1 && alive)
                        slots.emplace_back();
                    continue;
                }
                if (!sameExpr(*c.slots[j], *first.slots[j]) && varying.size() <= most)
                    varying.insert(j);
                if (varying.count(j))
                    unlistable = unlistable || !still(*c.slots[j]) || !still(*first.slots[j]);
                if (!alive)
                    continue;
                if (k == 1) {
                    if (auto p = progression(*first.slots[j], *c.slots[j], 1, brief_))
                        slots.push_back(*p);
                    else
                        alive = false;
                } else if (!follows(slots[j], *first.slots[j], *c.slots[j], k)) {
                    alive = false;
                }
            }
            rows.push_back(std::move(c.slots));
            if (alive)
                progressionCount = k + 1;
            else if ((unlistable || varying.size() > most || rows.size() >= kMaxList) && !(brief_ && progressionCount >= kGrid && rows.size() < 2 * progressionCount))
                break;
        }
        const bool grid = brief_ && carried.empty() && progressionCount >= kGrid && rows.size() >= 2 * progressionCount && again(rows, progressionCount);

// leakd.fr
        if (brief_ && progressionCount < 5 && std::any_of(slots.begin(), slots.end(), [](const Progression& p) { return p.kind == Progression::Kind::Number && p.step != std::floor(p.step); }))
            progressionCount = 1;
        size_t minimum = period >= 3 ? 2 : 3;
        size_t listCount = std::min(rows.size(), kMaxList);
        bool canList = !varying.empty() && varying.size() <= most && listCount >= (varying.size() > kMaxVarying && !tall ? 4 : minimum);
        if (canList && varying.size() > values) {
            std::vector<size_t> columns;
            for (size_t j : varying)
                if (std::none_of(columns.begin(), columns.end(), [&](size_t c) {
                        return std::all_of(rows.begin(), rows.begin() + std::ptrdiff_t(listCount), [&](const auto& row) { return sameExpr(*row[c], *row[j]); });
                    }))
                    columns.push_back(j);
            canList = columns.size() <= values;
        }
        if (brief_ && progressionCount == 2 && std::any_of(slots.begin(), slots.end(), [](const Progression& p) {
                return p.kind == Progression::Kind::Number && (p.step != std::floor(p.step) || p.first != std::floor(p.first)); }))
            progressionCount = 1;
        std::set<int> written;
        for (size_t at = i; canList && at < i + period * listCount; ++at)
            assigned(b[at], written);
        if (!written.empty())
            for (size_t j : varying)
                for (size_t k = 0; canList && k < listCount; ++k)
                    walk(*rows[k][j], [&](Expr& x) {
                        canList = canList && !((x.op == Expr::Op::Var || x.op == Expr::Op::Linear) && written.count(x.var));
                    });
        for (size_t j : varying)
            for (size_t k = 0; canList && k < listCount; ++k)
                canList = still(*rows[k][j]) && !madeAfter(*rows[k][j], b[i].seq);
        Plan plan;
        plan.period = period;
        if (progressionCount >= minimum && (!canList || grid || progressionCount * 2 >= listCount)) {
            plan.grid = grid;
            plan.count = progressionCount;
            plan.slots = std::move(slots);
        } else if (canList) {
            plan.count = listCount;
            plan.list = true;
            plan.varying.assign(varying.begin(), varying.end());
        } else {
            return std::nullopt;
        }
        rows.resize(plan.count);
        plan.rows = std::move(rows);
        if (!carried.empty()) {
            if (plan.count < 3)
                return std::nullopt;
            plan.carried = std::move(carried);
            plan.last = defined[plan.count - 1];
        }
        return plan;
    }

// by Prostone
    size_t halfRound(Block& b, Forms& forms, const std::vector<size_t>& hashes, size_t i, size_t end, const Plan& plan) {
        std::set<int> defined;
        std::map<int, long> inside;
        for (size_t at = end; !plan.list && plan.carried.empty() && at < std::min(b.size(), end + plan.period) && hashes[at] == hashes[i + (at - end)]; ++at) {
            collectDefined(b[at], defined, 0);
            countStmt(b[at], inside, true);
            if (b[at].more)
                return goesOn(b, forms, i, end, plan, at + 1) && std::none_of(defined.begin(), defined.end(), [&](int var) { return used(var) > (inside.count(var) ? inside[var] : 0); }) ? at + 1 : end;
        }
        return end;
    }

    bool goesOn(Block& b, Forms& forms, size_t i, size_t end, const Plan& plan, size_t to) {
        const size_t seen = to - end;
        Round head, tail;
        roundAt(b, forms, i, seen, nullptr, head);
        if (!roundAt(b, forms, end, seen, &head, tail) || tail.slots.size() != head.slots.size())
            return false;
        for (size_t j = 0; j < tail.slots.size(); ++j)
            if (!plan.movingSlots.count(j) && !(j < plan.slots.size() ? follows(plan.slots[j], *head.slots[j], *tail.slots[j], plan.count) : sameExpr(*head.slots[j], *tail.slots[j])))
                return false;
        return true;
    }

    static bool again(const std::vector<std::vector<Expr*>>& rows, size_t n) {
        for (size_t j = 0; j < rows[0].size(); ++j)
            for (size_t k = 1; k < n; ++k) {
                const Expr &from = *rows[0][j], &to = *rows[k][j], &start = *rows[n][j], &there = *rows[n + k][j];
                if (!(sameExpr(from, to) && sameExpr(start, there)) &&
                    !(to.op == Expr::Op::Number && there.op == Expr::Op::Number && from.op == Expr::Op::Number && start.op == Expr::Op::Number &&
                        std::abs((to.num - from.num) - (there.num - start.num)) <= 1e-6 * std::max(1.0, std::abs(there.num))))
                    return false;
            }
        return true;
    }

    static bool waits(const Stmt& st) {
        return st.kind == Stmt::Kind::Call && (st.method == "Wait" || (st.method.empty() && (st.target.op == Expr::Op::Field || st.target.op == Expr::Op::Code) && st.target.text == "wait")) ||
               std::any_of(st.blocks.begin(), st.blocks.end(), [](const Block& sub) { return std::any_of(sub.begin(), sub.end(), waits); });
    }

    static size_t waitsIn(const Stmt& st) {
        if (st.kind == Stmt::Kind::Call)
            return waits(st);
        size_t n = 0;
        for (const Block& sub : st.blocks)
            for (const Stmt& inner : sub)
                n += waitsIn(inner);
        if (st.kind == Stmt::Kind::Loop && st.loop == Stmt::LoopKind::Numeric && st.args.size() == 2 && st.args[0].op == Expr::Op::Number && st.args[1].op == Expr::Op::Number)
            n *= size_t(std::max(1.0, st.args[1].num - st.args[0].num + 1));
        return n;
    }

// made by Prostone - leakd.fr
    static std::string wordsOf(std::string text) {
        std::erase_if(text, [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
        return text;
    }

    static bool unforeseen(const std::vector<double>& numbers) {
        const size_t n = numbers.size();
        size_t many = 0, chance = 0, even = 0, whole = 0;
        double most = 0;
        bool rising = true;
        for (size_t k = 0; k < n; ++k) {
            const double x = numbers[k];
            char text[40];
            std::snprintf(text, sizeof text, "%.6g", x);
            const double close = std::strtod(text, nullptr);
            const bool single = double(float(x)) == x;
            many += close != x && !(single && float(close) == float(x));
            std::snprintf(text, sizeof text, "%.9g", x);
            chance += !single && std::strtod(text, nullptr) != x;
            whole += x == std::floor(x) && std::fabs(x) < 100'000;
            if (k) {
                const double step = x - numbers[k - 1];
                rising = rising && step > 0;
                most = std::max(most, step);
                even += k > 1 && std::fabs(step - (numbers[k - 1] - numbers[k - 2])) <= 1e-6 * std::fabs(step) + (single ? 3e-7 : 2e-15) * std::fabs(x);
            }
        }
        if (n < 2 || even * 4 >= n)
            return false;
        const bool clock = rising && many * 4 >= n * 3 && most * double(n - 1) <= 8 * (numbers.back() - numbers.front());
        return clock || chance * 4 >= n * 3 || (whole == n ? n * 2 >= kLongList : n >= kLongList && many * 4 >= n * 3);
    }

    static bool counted(const std::vector<double>& numbers) {
        for (size_t k = 0; k < numbers.size(); ++k)
            if (numbers[k] != std::floor(numbers[k]) || (k > 1 && numbers[k] - numbers[k - 1] != numbers[1] - numbers[0]))
                return false;
        return true;
    }

    std::optional<Plan> movingLoop(Block& b, Forms& forms, size_t i, size_t period, size_t reps) {
        if (!brief_ || reps < kMoving || (period > 40 && (reps * period * 2 < b.size() || ++longRounds_ > 200)) || (reps < kDrawn && std::none_of(b.begin() + std::ptrdiff_t(i), b.begin() + std::ptrdiff_t(i + period), waits)) || !selfContained(b, forms, i, period))
            return std::nullopt;
        std::vector<size_t> at;
        std::unordered_map<const Expr*, const Stmt*> holders;
        std::unordered_set<const Expr*> places;
        const std::function<void(Stmt&)> hold = [&](Stmt& st) {
            forEachExpr(st, [&](Expr& e) { 
                walk(e, [&](Expr& x) {
                    holders[&x] = &st;
                    if (x.op == Expr::Op::Index && x.kids.size() > 1)
                        places.insert(&x.kids[1]);
                });
            });
            for (Block& sub : st.blocks)
                for (Stmt& inner : sub)
                    hold(inner);
        };
        for (size_t k = 0; k < period; ++k) {
            Round upTo;
            roundAt(b, forms, i, k + 1, nullptr, upTo);
            at.resize(upTo.slots.size(), k);
            hold(b[i + k]);
        }
        Round first;
        roundAt(b, forms, i, period, nullptr, first);
        Plan plan;
        plan.period = period;
        plan.count = 1;
        std::map<size_t, std::vector<double>> series;
        for (size_t k = 1; k < reps; ++k) {
            Round now;
            if (!roundAt(b, forms, i + k * period, period, &first, now) || !selfContained(b, forms, i + k * period, period))
                break;
            std::set<size_t> moved, slots;
            std::set<const Stmt*> drawn;
            const auto holder = [&](size_t j) -> const Stmt& {
                const auto it = holders.find(first.slots[j]);
                return it != holders.end() ? *it->second : b[i + at[j]];
            };
            for (size_t j = 0; j < first.slots.size(); ++j) {
                const Expr &x = *now.slots[j], &y = *first.slots[j];
                if (x.op == Expr::Op::Number && y.op == Expr::Op::Number && x.num != y.num && (x.num != std::floor(x.num) || y.num != std::floor(y.num)) && holder(j).kind == Stmt::Kind::Call)
                    drawn.insert(&holder(j));
            }
            const auto moves = [&](size_t j) {
                if (sameExpr(*now.slots[j], *first.slots[j]))
                    return true;
                slots.insert(j);
                const Stmt& st = holder(j);
                moved.insert(at[j]);
                if (now.slots[j]->op != first.slots[j]->op)
                    return false;
                const bool number = now.slots[j]->op == Expr::Op::Number, text = now.slots[j]->op == Expr::Op::String;
                if (st.kind == Stmt::Kind::Assign && st.target.op != Expr::Op::Var && (number || (text && wordsOf(now.slots[j]->text) == wordsOf(first.slots[j]->text))))
                    return true;
                if (number && (st.kind == Stmt::Kind::Loop || places.count(first.slots[j])))
                    return true;
                if (!drawn.count(&st) || !(number || (text && wordsOf(now.slots[j]->text) == wordsOf(first.slots[j]->text) && !now.slots[j]->text.starts_with("rbx"))))
                    return false;
                if (number)
                    series[j].push_back(now.slots[j]->num);
                return true;
            };
            bool all = true;
            for (size_t j = 0; j < first.slots.size() && all; ++j)
                all = moves(j);
            if (!all)
                break;
            plan.moving.insert(moved.begin(), moved.end());
            plan.movingSlots.insert(slots.begin(), slots.end());
            ++plan.count;
        }
        if (plan.count < kMoving || plan.moving.empty())
            return std::nullopt;
        for (const auto& [slot, numbers] : series)
            if (!unforeseen(numbers) && !counted(numbers))
                return std::nullopt;
        plan.slots.resize(first.slots.size());
        return plan;
    }

// LeakD Env Logger
    void sameColours(Block& b) {
        const auto each = [](Block& all, const std::function<void(const std::string&, Expr&)>& f) {
            for (Stmt& st : all)
                if (st.kind == Stmt::Kind::Assign && st.target.op != Expr::Op::Var && st.args.size() == 1 && st.args[0].op == Expr::Op::Construct && st.args[0].kids.size() == 3 && st.args[0].text.starts_with("Color3."))
                    f(st.target.text + (st.target.kids.size() > 1 ? st.target.kids[1].text : std::string()), st.args[0]);
        };
        std::map<std::string, size_t> parts;
        each(b, [&](const std::string& property, Expr& colour) { parts[property] += colour.text == "Color3.new"; });
        each(b, [&](const std::string& property, Expr& colour) {
            if (colour.text != "Color3.fromRGB" || parts[property] < 3)
                return;
            for (const Expr& k : colour.kids)
                if (k.op != Expr::Op::Number || std::fmod(k.num, 51) != 0)
                    return;
            colour.text = "Color3.new";
            for (Expr& k : colour.kids)
                k.num = std::round(k.num / 51) / 5;
        });
    }

    static size_t cycleOf(const Plan& plan) {
        if (!plan.list || !plan.carried.empty())
            return 0;
        for (size_t cycle = 2; cycle * 2 <= plan.count; ++cycle) {
            bool again = true;
            for (size_t k = cycle; again && k < plan.count; ++k)
                again = std::all_of(plan.varying.begin(), plan.varying.end(), [&](size_t j) { return sameExpr(*plan.rows[k][j], *plan.rows[k - cycle][j]); });
            if (again)
                return cycle;
        }
        return 0;
    }

    size_t makeLoop(Block& b, size_t i, const Plan& plan, bool forever, Block& out, size_t to) {
        uint64_t more = 0;
        for (size_t at = i; at < to; ++at)
            more += std::exchange(b[at].more, 0);
        if (more) {
            const auto waits = [&](size_t from, size_t end) {
                size_t n = 0;
                for (; from < end; ++from)
                    n += waitsIn(b[from]);
                return n;
            };
            more = (more + waits(i + plan.coverage(), to) - (forever && to > i + plan.coverage())) / std::max<size_t>(waits(i, i + plan.period), 1);
        }
        const size_t count = plan.count + size_t(more);
        size_t cycle = cycleOf(plan);
        if (!forever && cycle && plan.count % cycle)
            cycle = 0;
        const bool around = forever && plan.list;
        forever = forever && !plan.list;
        for (size_t at = i + plan.period; at < (forever ? i + plan.coverage() : to); ++at) {
            std::map<int, long> gone;
            countStmt(b[at], gone, true);
            for (auto [var, n] : gone)
                if (size_t(var) < uses_.size())
                    uses_[var] -= n;
        }
        Block body(b.begin() + i, b.begin() + i + plan.period);
        for (size_t k = 0; k < plan.period; ++k) {
            std::vector<std::string*> mine, theirs;
            leadsOf(body[k], mine);
            for (size_t at = i + k + plan.period; !mine.empty() && at < i + plan.coverage(); at += plan.period) {
                theirs.clear();
                leadsOf(b[at], theirs);
                for (size_t l = 0; l < mine.size() && l < theirs.size(); ++l)
                    if (*mine[l] != *theirs[l]) {
                        if (mine[l]->starts_with("Text") && !theirs[l]->starts_with("Text"))
                            *mine[l] = *theirs[l];
                        if (!mine[l]->ends_with(kAndSoOn))
                            *mine[l] += kAndSoOn;
                    }
            }
            if (plan.moving.count(k))
                body[k].note += body[k].note.empty() ? "varies" : ", varies";
        }
        Canon c = canonRange(body, 0, body.size());
        for (size_t j : plan.movingSlots)
            c.slots[j]->varies = true;
        Stmt loop;
        loop.kind = Stmt::Kind::Loop;
        bool indexed = false;

// by LeakD
        if (plan.list) {
            loop.loop = Stmt::LoopKind::Each;
            std::vector<size_t> shown, column;
            for (size_t j : plan.varying) {
                size_t same = 0;
                while (same < shown.size() && !std::all_of(plan.rows.begin(), plan.rows.end(), [&](const auto& row) { return sameExpr(*row[shown[same]], *row[j]); }))
                    ++same;
                if (same == shown.size())
                    shown.push_back(j);
                column.push_back(same);
            }
            std::vector<std::optional<Progression>> counts(shown.size());
            std::vector<size_t> listed, place(shown.size(), 0);
            for (size_t n = 0; n < shown.size(); ++n) {
                const Expr &one = *plan.rows[0][shown[n]], &two = *plan.rows[1][shown[n]];
                if (brief_ && !forever && plan.rows.size() > 3)
                    counts[n] = progression(one, two);
                for (size_t k = 0; k < plan.rows.size() && counts[n]; ++k)
                    if (counts[n]->kind == Progression::Kind::Constant || !follows(*counts[n], one, *plan.rows[k][shown[n]], k))
                        counts[n].reset();
                if (!counts[n]) {
                    place[n] = listed.size();
                    listed.push_back(shown[n]);
                }
            }
            if (listed.empty()) {
                listed = shown;
                counts.assign(shown.size(), std::nullopt);
                std::iota(place.begin(), place.end(), size_t(0));
            }
            const bool counted = listed.size() < shown.size();
            shown = listed;
            bool single = shown.size() == 1;
            int item = s_.newVar(single ? "value" : "item", false);
            loop.var = item;
            const int index = counted ? s_.newVar("i", false) : -1;
            if (counted) {
                loop.results = {index};
                uses_.resize(s_.vars.size(), 0);
            }
            Expr list;
            list.op = Expr::Op::Table;
            for (const auto& row : plan.rows) {
                if (cycle && &row == &plan.rows[cycle])
                    break;
                Expr none;
                none.op = Expr::Op::None;
                list.kids.push_back(none);
                if (single) {
                    list.kids.push_back(*row[shown[0]]);
                    continue;
                }
                Expr tuple;
                tuple.op = Expr::Op::Table;
                for (size_t j : shown) {
                    tuple.kids.push_back(none);
                    tuple.kids.push_back(*row[j]);
                }
                list.kids.push_back(std::move(tuple));
            }
            std::map<int, long> moved;
            Stmt holder;
            holder.args.push_back(list);
            countStmt(holder, moved, false);
            holder.args.clear();
            for (size_t j : plan.varying)
                holder.args.push_back(*plan.rows[0][j]);
            std::map<int, long> replaced;
            countStmt(holder, replaced, false);
            for (auto [var, n] : moved)
                if (size_t(var) < uses_.size())
                    uses_[var] += n;
            for (auto [var, n] : replaced)
                if (size_t(var) < uses_.size())
                    uses_[var] -= n;
            loop.args.push_back(std::move(list));
            for (size_t k = 0; k < plan.varying.size(); ++k)
                if (const std::optional<Progression>& p = counts[column[k]]) {
                    *c.slots[plan.varying[k]] = progressionExpr(*p, index, p->step, p->first - p->step);
                    ++uses_[size_t(index)];
                } else {
                    *c.slots[plan.varying[k]] =
                        single ? Expr::variable(item) : Expr::index(Expr::variable(item), Expr::number(double(place[column[k]] + 1)));
                }
        } else {
            const Progression* shared = nullptr;
            bool same = true;
            for (const Progression& p : plan.slots) {
                if (p.kind == Progression::Kind::Constant)
                    continue;
                if (!shared)
                    shared = &p;
                else
                    same = same && p.first == shared->first && p.step == shared->step;
            }
            indexed = shared != nullptr;
            int var = s_.newVar(indexed ? "i" : "_", false);
            loop.var = var;
            bool direct = indexed && same && !forever && (!more || shared->step == std::floor(shared->step));
            if (direct) {
                double value = shared->first;
                for (size_t k = 0; k < plan.count && direct; ++k, value += shared->step)
                    direct = value == shared->first + shared->step * double(k);
            }
            double from = direct ? shared->first : 1;
            double step = direct ? shared->step : 1;
            double to = from + step * double(count - 1);
            loop.args = {Expr::number(from), Expr::number(to)};
            if (step != 1)
                loop.args.push_back(Expr::number(step));
            for (size_t j = 0; j < plan.slots.size(); ++j) {
                const Progression& p = plan.slots[j];
                if (p.kind != Progression::Kind::Constant)
                    *c.slots[j] = progressionExpr(p, var, direct ? 1 : p.step, direct ? 0 : p.first - p.step);
            }
        }

// Discord: prostone_hel - leakd.fr
        if (forever) {
            loop.loop = Stmt::LoopKind::While;
            loop.args.clear();
            loop.note = std::to_string(count) + "+ times";
            if (indexed) {
                s_.vars[loop.var].local = true;
                uses_.resize(s_.vars.size(), 0);
                Stmt zero;
                zero.kind = Stmt::Kind::Define;
                zero.args.push_back(Expr::number(0));
                zero.results.push_back(loop.var);
                out.push_back(std::move(zero));
                Stmt step;
                step.kind = Stmt::Kind::Increment;
                step.var = loop.var;
                body.insert(body.begin(), std::move(step));
            }
            loop.var = -1;
        }
        Block after;
        if (!plan.carried.empty())
            carry(plan, c, body, out, after);
        loop.blocks.push_back(std::move(body));
        if (loop.loop == Stmt::LoopKind::Numeric && indexed)
            overCollection(loop);
        if (cycle) {
            Stmt outer;
            outer.kind = Stmt::Kind::Loop;
            const std::string times = std::to_string(count / cycle);
            if (around) {
                outer.loop = Stmt::LoopKind::While;
                outer.note = times + "+ times";
            } else {
                outer.loop = Stmt::LoopKind::Numeric;
                outer.var = s_.newVar("_", false);
                outer.args = {Expr::number(1), Expr::number(double(count / cycle))};
            }
            outer.blocks.emplace_back().push_back(std::move(loop));
            loop = std::move(outer);
        } else if (plan.list) {
            loop.more = more;
        }
        size_t index = out.size();
        out.push_back(std::move(loop));
        out.insert(out.end(), after.begin(), after.end());
        return index;
    }

// by LeakD - leakd.fr
    void carry(const Plan& plan, Canon& c, Block& body, Block& before, Block& after) {
        std::vector<int> head = definedBy(c);
        std::map<std::pair<int, int>, int> nodes;
        auto define = [](int var, Expr value) {
            Stmt s;
            s.kind = Stmt::Kind::Define;
            s.args.push_back(std::move(value));
            s.results.push_back(var);
            return s;
        };
        auto use = [&](int var, long n) {
            uses_.resize(std::max(uses_.size(), s_.vars.size()), 0);
            uses_[var] += n;
        };
        std::vector<Stmt> next;
        for (auto [slot, r] : plan.carried) {
            Expr initial = *c.slots[slot];
            auto [it, added] = nodes.emplace(std::make_pair(r, initial.var), -1);
            if (added) {
                it->second = s_.newVar(s_.vars[head[r]].hint);
                before.push_back(define(it->second, initial));
                Stmt assign;
                assign.kind = Stmt::Kind::Assign;
                assign.target = Expr::variable(it->second);
                assign.args.push_back(Expr::variable(head[r]));
                next.push_back(std::move(assign));
                use(it->second, 1);
                use(head[r], 1);
            }
            *c.slots[slot] = Expr::variable(it->second);
            use(it->second, 1);
        }
        body.insert(body.end(), next.begin(), next.end());
        for (size_t r = 0; r < head.size(); ++r)
            if (plan.last[r] != head[r] && used(plan.last[r]) > 0) {
                after.push_back(define(plan.last[r], Expr::variable(head[r])));
                use(head[r], 1);
            }
    }

    void overCollection(Stmt& loop) {
        if (loop.args.size() != 2 || loop.args[0].num != 1)
            return;
        int counter = loop.var, table = -1;
        std::vector<Expr*> accesses;
        bool other = false;
        std::function<void(Expr&, int)> scan = [&](Expr& e, int depth) {
            if (e.op == Expr::Op::Index && e.kids[0].op == Expr::Op::Var && e.kids[1].op == Expr::Op::Linear &&
                e.kids[1].var == counter && e.kids[1].num == 1 && e.kids[1].add == 0 &&
                (table < 0 || table == e.kids[0].var)) {
                table = e.kids[0].var;
                accesses.push_back(&e);
                return;
            }
            if (e.op == Expr::Op::Linear && e.var == counter)
                other = true;
            if (e.op == Expr::Op::Function && e.body >= 0 && refs_[e.body] == 1 && depth < kMaxDepth)
                for (Block* b : blocksOf(e.body))
                    eachStmt(*b, [&](Stmt& st) { forEachExpr(st, [&](Expr& x) { scan(x, depth + 1); }); });
            for (Expr& k : e.kids)
                scan(k, depth);
        };
        eachStmt(loop.blocks[0], [&](Stmt& st) { forEachExpr(st, [&](Expr& x) { scan(x, 0); }); });
        if (other || table < 0 || s_.vars[table].entries != int(loop.args[1].num))
            return;
        bool inside = false;
        eachStmt(loop.blocks[0], [&](Stmt& st) {
            inside = inside || std::find(st.results.begin(), st.results.end(), table) != st.results.end() ||
                     (st.kind == Stmt::Kind::Assign && st.target.op == Expr::Op::Var && st.target.var == table);
        });
        if (inside)
            return;
        const std::string& hint = s_.vars[table].hint;
        int item = s_.newVar(hint == "children" ? "child" : hint == "players" ? "player"
                             : hint == "descendants" ? "descendant" : "item", false);
        for (Expr* e : accesses)
            *e = Expr::variable(item);
        loop.loop = Stmt::LoopKind::Each;
        loop.var = item;
        loop.args = {Expr::variable(table)};
    }

// leakd.fr
    void fold(Block& b, int depth, bool functionBody) {
        if (depth > kMaxDepth)
            return;
        for (Stmt& st : b)
            for (Block& sub : st.blocks)
                fold(sub, depth + 1, false);
        if (b.size() < 2)
            return;
        if (brief_)
            sameColours(b);
        for (int turn = 0; turn < 3; ++turn)
            if (foldOnce(b, depth, functionBody) < kGrid || !brief_)
                break;
    }
    size_t foldOnce(Block& b, int depth, bool functionBody) {
        const size_t n = b.size();
        size_t loops = 0;
        if (n < 2)
            return 0;

        std::vector<size_t> hashes(n), whole(n);
        for (size_t i = 0; i < n; ++i) {
            Canon c;
            c.blind = true;
            canon(b[i], c, 0);
            hashes[i] = std::hash<std::string>()(c.shape);
            whole[i] = std::hash<std::string>()(exact(b, i, 1));
        }
        struct Candidate {
            uint32_t period = 0, reps = 0;
            size_t gain() const { return period ? size_t(reps - 1) * period : 0; }
        };
        std::vector<std::array<Candidate, 4>> candidates(n);
        for (size_t period = 1; period <= std::min(kMaxPeriod, n / 2); ++period) {
            size_t run = 0, same = 0;
            for (size_t i = n - period; i-- > 0;) {
                same = whole[i] == whole[i + period] ? same + 1 : 0;
                if (Candidate c{uint32_t(period), uint32_t(same / period + 1)}; c.reps >= 2 && c.gain() > candidates[i][3].gain())
                    candidates[i][3] = c;
                run = hashes[i] == hashes[i + period] ? run + 1 : 0;
                size_t reps = run / period + 1;
                Candidate c{uint32_t(period), uint32_t(reps)};
                if (reps < 2 || c.gain() < 2)
                    continue;
                auto& best = candidates[i];
                if (c.gain() > best[0].gain()) {
                    best[1] = best[0];
                    best[0] = c;
                } else if (c.gain() > best[1].gain()) {
                    best[1] = c;
                }
                if (!best[2].period && reps >= 3)
                    best[2] = c;
            }
        }

// by Prostone
        Block out;
        Forms forms(n);
        for (size_t i = 0; i < n;) {
            std::optional<Plan> chosen;
            for (const Candidate& c : candidates[i]) {
                if (!c.period || (chosen && chosen->period == c.period))
                    continue;
                auto plan = verify(b, forms, i, c.period, c.reps);
                if (!plan || (plan->count - 1) * plan->period < 2)
                    continue;
                const auto grid = [](const Plan& one, const Plan& other) { return one.grid && !(other.same() && other.coverage() >= 2 * one.coverage()); };
                bool better = !chosen || (plan->grid != chosen->grid ? (plan->grid ? grid(*plan, *chosen) : !grid(*chosen, *plan)) : plan->coverage() > chosen->coverage()) ||
                              (plan->coverage() == chosen->coverage() &&
                                  (plan->list < chosen->list || (plan->list == chosen->list && plan->period < chosen->period)));
                if (better)
                    chosen = std::move(plan);
            }
            const auto useful = [&](const Candidate& c) {
                const size_t most = size_t(c.reps) * c.period;
                return !chosen || (!chosen->grid && most > chosen->coverage() * 2) || (chosen->list && chosen->count >= kMoving && most >= chosen->coverage());
            };
            for (const Candidate& c : candidates[i])
                if (c.period && c.reps >= kMoving && useful(c))
                    if (auto plan = movingLoop(b, forms, i, c.period, c.reps);
                        plan && (!chosen || (!chosen->grid && plan->coverage() > chosen->coverage() * 2) || (chosen->list && chosen->count >= kMoving && plan->coverage() >= chosen->coverage())))
                        chosen = std::move(plan);
            if (!chosen) {
                out.push_back(std::move(b[i]));
                forms[i] = {};
                ++i;
                continue;
            }
            size_t end = i + chosen->coverage();
            bool forever = false;
            if (functionBody && (!chosen->list || cycleOf(*chosen)) && n - end < chosen->period && b[n - 1].suspended) {
                forever = true;
                for (size_t at = end; at < n; ++at)
                    forever = forever && hashes[at] == hashes[i + (at - end)];
            }
            forever = forever && chosen->carried.empty() && goesOn(b, forms, i, end, *chosen, n);
            if (!forever)
                end = halfRound(b, forms, hashes, i, end, *chosen);
            size_t added = makeLoop(b, i, *chosen, forever, out, forever ? n : end);
            ++loops;
            fold(out[added].blocks[0], depth + 1, false);
            std::fill(forms.begin() + std::ptrdiff_t(i), forms.begin() + std::ptrdiff_t(end), Form{});
            i = forever ? n : end;
            if (i < n && b[i].kind == Stmt::Kind::Loop && b[i].loop == Stmt::LoopKind::While &&
                b[i].note.find("time limit") != std::string::npos)
                out[added].note = "never ends";
        }
        b = std::move(out);
        return loops;
    }

// made by Prostone - leakd.fr
    void discard(Block& b) {
        for (Stmt& st : b) {
            std::map<int, long> gone;
            countStmt(st, gone, true);
            for (auto [var, n] : gone)
                if (size_t(var) < uses_.size())
                    uses_[var] -= n;
        }
    }

    void passAll(Body& body, std::vector<Block>& runs) {
        auto all = [](const Stmt& st) { return !st.args.empty() && st.args.back().op == Expr::Op::Code && st.args.back().text == "..."; };
        struct Same {
            std::set<int> counts;
            std::vector<Stmt*> calls;
            bool whole = false;
        };
        std::map<std::string, Same> calls;
        for (Block& run : runs)
            for (Stmt& st : run) {
                const bool whole = all(st);
                if ((st.kind != Stmt::Kind::Call && st.kind != Stmt::Kind::Return) || (st.tail < 0 && !whole) || int(st.args.size()) < st.tail)
                    continue;
                Block bare(1);
                bare[0].method = st.method;
                bare[0].target = st.kind == Stmt::Kind::Return && st.var >= 0 ? Expr::variable(st.var) : st.target;
                bare[0].args.assign(st.args.begin(), st.args.end() - (whole ? 1 : st.tail));
                Same& same = calls[exact(bare, 0, 1)];
                same.whole = same.whole || whole;
                if (!whole) {
                    same.counts.insert(st.tail);
                    same.calls.push_back(&st);
                }
            }
        for (auto& [call, same] : calls) {
            if (!same.whole && same.counts.size() < 2)
                continue;
            for (Stmt* st : same.calls) {
                for (int i = 0; i < st->tail; ++i) {
                    walk(st->args.back(), [&](Expr& x) {
                        if ((x.op == Expr::Op::Var || x.op == Expr::Op::Linear) && x.var >= 0 && size_t(x.var) < uses_.size())
                            --uses_[size_t(x.var)];
                    });
                    st->args.pop_back();
                }
                st->args.push_back(Expr::code("..."));
                st->tail = -1;
            }
        }
        for (Block& run : runs) {
            if (run.empty() || run.back().kind != Stmt::Kind::Call || run.back().swallowed || !forwarding(run.back(), body.oldVar))
                continue;
            Stmt& last = run.back();
            last.kind = Stmt::Kind::Return;
            last.var = body.oldVar;
            ++uses_[size_t(body.oldVar)];
        }
    }

// LeakD Env Logger
    void answersAsNumbers(std::vector<Block>& runs, bool on) {
        for (Block& run : runs)
            eachStmt(run, [&](Stmt& st) {
                forEachExpr(st, [&](Expr& e) {
                    walk(e, [&](Expr& x) {
                        if (on && x.op == Expr::Op::Code && x.note.empty() && (x.text == "true" || x.text == "false")) {
                            x.op = Expr::Op::Number;
                            x.num = x.text == "true";
                            x.text = kAnswer;
                        } else if (!on && x.op == Expr::Op::Number && x.text == kAnswer) {
                            x.op = Expr::Op::Code;
                            x.text = x.num != 0 ? "true" : "false";
                            x.num = 0;
                        }
                    });
                });
            });
    }
    static constexpr const char* kAnswer = "answer";

    void relate(Body& body, std::vector<Block>& runs) {
        constexpr size_t kFew = 3, kMost = 20'000, kSources = 96;
        if (runs.empty() || runs.size() > kMost || (body.given.empty() && (body.numbers.empty() || runs.size() < kFew)))
            return;
        answersAsNumbers(runs, true);
        struct Shown {
            std::vector<Expr*> slots;
            std::vector<size_t> at;
        };
        std::vector<Shown> shown(runs.size());
        std::map<std::string, std::vector<size_t>> alike;
        for (size_t i = 0; i < runs.size(); ++i) {
            Canon c;
            for (size_t k = 0; k < runs[i].size(); ++k) {
                canon(runs[i][k], c, 0);
                shown[i].at.resize(c.slots.size(), k);
            }
            shown[i].slots = std::move(c.slots);
            alike[std::move(c.shape)].push_back(i);
        }
        for (auto& [shape, group] : alike)
            if (group.size() >= kFew || !body.given.empty())
                relateAlike(body, runs, group, [&](size_t run) -> auto& { return shown[run]; }, kSources);
        answersAsNumbers(runs, false);
    }

// by LeakD
    struct Source {
        int param = -1;
        size_t statement = 0;
        int result = 0;
        std::string field;
        bool flag = false;
        std::vector<double> values;
    };

    template <class Slots>
    void relateAlike(Body& body, std::vector<Block>& runs, const std::vector<size_t>& group, Slots shown, size_t most) {
        auto singular = [](const std::vector<double>& v) {
            return std::all_of(v.begin(), v.end(), [](double n) { return std::isfinite(n) && std::abs(n) < 1e9 && std::abs(n * 1000 - std::round(n * 1000)) > 1e-4; });
        };
        auto moves = [&](const std::vector<double>& v) {
            return (group.size() > 2 && std::any_of(v.begin(), v.end(), [&](double n) { return n != v[0]; })) || singular(v);
        };
        std::vector<Source> sources;
        const size_t one = group[0];
        if (one < body.numbers.size())
            for (const auto& [param, n] : body.numbers[one]) {
                Source s;
                s.param = param;
                for (size_t run : group) {
                    if (run >= body.numbers.size() || !body.numbers[run].count(param))
                        break;
                    s.values.push_back(body.numbers[run].at(param));
                }
                if (s.values.size() == group.size() && moves(s.values))
                    sources.push_back(std::move(s));
            }
        std::map<size_t, std::vector<const Body::Given*>> ordered;
        auto of = [&](size_t run, uint64_t seq) {
            std::vector<const Body::Given*>& all = ordered[run];
            if (all.empty()) {
                for (const Body::Given& g : body.given[run])
                    all.push_back(&g);
                std::stable_sort(all.begin(), all.end(), [](const Body::Given* a, const Body::Given* b) { return a->seq < b->seq; });
            }
            const auto from = std::lower_bound(all.begin(), all.end(), seq, [](const Body::Given* a, uint64_t s) { return a->seq < s; });
            return std::ranges::subrange(from, std::upper_bound(from, all.end(), seq, [](uint64_t s, const Body::Given* a) { return s < a->seq; }));
        };
        auto given = [&](size_t run, uint64_t seq, const Body::Given& like) -> const Body::Given* {
            if (run >= body.given.size())
                return nullptr;
            for (const Body::Given* g : of(run, seq))
                if (g->result == like.result && g->flag == like.flag && std::string_view(g->field) == like.field)
                    return g;
            return nullptr;
        };
        if (one < body.given.size())
            for (size_t k = 0; k < runs[one].size() && sources.size() < most; ++k) {
                if (runs[one][k].kind != Stmt::Kind::Call || !runs[one][k].seq || runs[one][k].detached)
                    continue;
                for (const Body::Given* result : of(one, runs[one][k].seq)) {
                    const Body::Given& g = *result;
                    Source s;
                    s.statement = k;
                    s.result = g.result;
                    s.field = g.field;
                    s.flag = g.flag;
                    for (size_t run : group) {
                        const Body::Given* there = given(run, runs[run][k].seq, g);
                        if (!there)
                            break;
                        s.values.push_back(there->num);
                    }
                    if (s.values.size() == group.size() && moves(s.values))
                        sources.push_back(std::move(s));
                }
            }
        if (sources.empty())
            return;
        const size_t slots = shown(one).slots.size();
        for (size_t j = 0; j < slots; ++j) {
            std::vector<double> values;
            bool answer = false, plain = true;
            for (size_t run : group) {
                const Expr& e = *shown(run).slots[j];
                if (e.op == Expr::Op::Number && e.note.empty()) {
                    values.push_back(e.num);
                    if (values.size() == 1)
                        answer = e.text == kAnswer;
                    plain = plain && answer == (e.text == kAnswer);
                } else if (e.op == Expr::Op::Var && run < body.numbers.size() && body.numbers[run].count(e.var)) {
                    values.push_back(body.numbers[run].at(e.var));
                    plain = plain && !answer;
                } else {
                    plain = false;
                }
                if (!plain)
                    break;
            }
            if (!plain || !moves(values))
                continue;
            std::optional<Expr> best;
            const Source* from = nullptr;
            int cost = INT_MAX;
            for (const Source& s : sources) {
                if (s.flag != answer || (s.param < 0 && s.statement >= shown(one).at[j]))
                    continue;
                double by = 1, more = 0;
                if (!goesWith(s.values, values, answer, by, more))
                    continue;
                const int price = (by != 1 ? 2 : 0) + (more != 0 ? 1 : 0);
                if (price < cost || (price == cost && from && from->param < 0 && s.param < 0)) {
                    cost = price;
                    from = &s;
                    Expr made;
                    made.op = Expr::Op::Linear;
                    made.num = by;
                    made.add = more;
                    best = std::move(made);
                }
            }
            if (!best)
                continue;
            for (size_t run : group) {
                Expr base;
                int var = from->param;
                if (var < 0) {
                    Stmt& st = runs[run][from->statement];
                    if (st.results.size() <= size_t(from->result))
                        st.results.resize(size_t(from->result) + 1, -1);
                    int& result = st.results[size_t(from->result)];
                    if (result < 0) {
                        const bool screen = st.method == "WorldToViewportPoint" || st.method == "WorldToScreenPoint";
                        result = s_.newVar(from->flag ? (screen ? "onScreen" : "answer") : from->field.empty() ? "number" : screen ? "point" : "position");
                        uses_.resize(s_.vars.size(), 0);
                    }
                    var = result;
                }
                base = Expr::variable(var);
                if (!from->field.empty())
                    base = Expr::field(std::move(base), from->field);
                Expr& slot = *shown(run).slots[j];
                if (slot.op == Expr::Op::Var && size_t(slot.var) < uses_.size())
                    --uses_[size_t(slot.var)];
                ++uses_[size_t(var)];
                if (best->num == 1 && best->add == 0) {
                    slot = std::move(base);
                } else {
                    slot = *best;
                    if (from->param >= 0)
                        slot.var = var;
                    else
                        slot.kids = {std::move(base)};
                }
            }
        }
    }

// Discord: prostone_hel - leakd.fr
    static bool goesWith(const std::vector<double>& a, const std::vector<double>& b, bool answer, double& by, double& more) {
        auto holds = [&](bool exactly) {
            for (size_t i = 0; i < a.size(); ++i) {
                const double made = a[i] * by + more;
                if (made != b[i] && (exactly || float(made) != float(b[i])) && (exactly || std::abs(made - b[i]) > 2e-6 * std::max(1.0, std::abs(b[i]))))
                    return false;
            }
            return true;
        };
        auto written = [](double n) { return std::isfinite(n) && std::abs(n) < 1e6 && std::abs(n * 1000 - std::round(n * 1000)) < 1e-6; };
        by = 1;
        more = 0;
        if (holds(true))
            return true;
        if (answer)
            return false;
        size_t other = 0;
        std::set<double> different;
        for (size_t i = 0; i < a.size() && different.size() < 3; ++i) {
            different.insert(a[i]);
            if (a[i] != a[0] && !other)
                other = i;
        }
        if (different.size() < 3)
            return false;
        more = std::round((b[0] - a[0]) * 1000) / 1000;
        if (written(more) && holds(false))
            return true;
        by = (b[other] - b[0]) / (a[other] - a[0]);
        more = b[0] - by * a[0];
        if (!written(by) || !written(more) || by == 0)
            return false;
        by = std::round(by * 1000) / 1000;
        more = std::round(more * 1000) / 1000;
        return holds(true);
    }

    std::vector<uint64_t> bornAt_;
    void lookWhenMade() {
        bornAt_.assign(s_.vars.size(), 0);
        for (Body& body : s_.bodies) {
            const auto look = [&](Block& run) {
                uint64_t now = 0;
                eachStmt(run, [&](Stmt& st) {
                    now = std::max(now, st.seq);
                    for (int r : st.results)
                        if (r >= 0 && now && (!bornAt_[size_t(r)] || now < bornAt_[size_t(r)]))
                            bornAt_[size_t(r)] = now;
                });
            };
            look(body.block);
            for (Block& run : body.invocations)
                look(run);
        }
    }
    bool madeAfter(const Expr& e, uint64_t seq) const {
        return seq && e.op == Expr::Op::Var && size_t(e.var) < bornAt_.size() && bornAt_[size_t(e.var)] > seq;
    }

// by LeakD - leakd.fr
    bool still(const Expr& e) const { return listable(e) && !(e.op == Expr::Op::Var && s_.vars[size_t(e.var)].moves); }

    std::optional<Block> moving(Body& body, std::vector<Block>& runs) {
        std::map<std::string, std::vector<size_t>> alike;
        for (size_t i = 0; i < runs.size(); ++i)
            alike[canonRange(runs[i], 0, runs[i].size()).shape].push_back(i);
        const std::vector<size_t>* most = nullptr;
        for (const auto& [shape, group] : alike)
            if (!most || group.size() > most->size())
                most = &group;
        if (most->size() * 10 < runs.size() * 6 || most->size() <= kMaxCases || runs[(*most)[0]].empty())
            return std::nullopt;
        const std::vector<int> left = leaves(runs[(*most)[0]]);
        if (!left.empty() && !brief_)
            return std::nullopt;
        for (size_t i : *most)
            if (leaves(runs[i]) != left)
                return std::nullopt;
        Block& shown = runs[(*most)[0]];
        markMoving(runs, *most);
        if (const size_t others = runs.size() - most->size())
            body.lead.push_back(std::to_string(others) + (others == 1 ? " other run, different" : " other runs, different"));
        Block out = shown;
        for (Block& run : runs)
            if (&run != &shown)
                discard(run);
        fold(out, 1, false);
        return out;
    }

    std::optional<Block> usualRun(Body& body, std::vector<Block>& runs, const std::string& of) {
        std::vector<size_t> makers;
        std::map<std::string, std::vector<size_t>> alike;
        size_t ran = 0;
        bool yielding = false;
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].empty())
                continue;
            ++ran;
            yielding = yielding || yields(runs[i]);
            if (selfContained(runs[i], 0, runs[i].size()))
                alike[canonRange(runs[i], 0, runs[i].size()).shape].push_back(i);
            else if (makers.push_back(i); makers.size() > 4)
                return std::nullopt;
        }
        const std::vector<size_t>* best = nullptr;
        size_t most = 0;
        for (const size_t enough : {std::max<size_t>(3, ran / 100), size_t(1)}) {
            for (const auto& [shape, group] : alike) {
                if (group.size() < enough)
                    continue;
                std::set<std::string> kinds;
                for (Stmt& st : runs[group[0]]) {
                    Canon one;
                    one.blind = true;
                    canon(st, one, 0);
                    kinds.insert(std::move(one.shape));
                }
                if (!best || kinds.size() > most || (kinds.size() == most && group.size() > best->size())) {
                    best = &group;
                    most = kinds.size();
                }
            }
            if (best)
                break;
        }
        if (!best)
            return std::nullopt;
        const size_t shown = (*best)[0];
        markMoving(runs, *best);
        Block out;
        const std::string what = std::to_string(ran - makers.size()) + " runs in " + std::to_string(alike.size()) + " ways: a usual one, the fullest";
        if (makers.empty()) {
            body.lead.push_back(what);
            out = runs[shown];
        } else {
            const int counter = countRun(body, of, yielding, out);
            Stmt branch;
            branch.kind = Stmt::Kind::Cases;
            for (size_t i : makers) {
                branch.args.push_back(Expr::of(Expr::Op::Equals, {Expr::variable(counter), Expr::number(double(&runs == &body.invocations ? body.numberOf(i) : i + 1))}));
                ++uses_[size_t(counter)];
                branch.caseNotes.emplace_back();
                branch.blocks.push_back(runs[i]);
            }
            branch.args.emplace_back().op = Expr::Op::None;
            branch.caseNotes.push_back(what);
            branch.blocks.push_back(runs[shown]);
            for (Block& sub : branch.blocks)
                fold(sub, 1, false);
            out.push_back(std::move(branch));
        }
        for (size_t i = 0; i < runs.size(); ++i)
            if (i != shown && std::find(makers.begin(), makers.end(), i) == makers.end())
                discard(runs[i]);
        return out;
    }

// leakd.fr
    void markMoving(std::vector<Block>& runs, const std::vector<size_t>& group) {
        Block& shown = runs[group[0]];
        std::vector<size_t> at;
        Canon first;
        for (size_t k = 0; k < shown.size(); ++k) {
            canon(shown[k], first, 0);
            at.resize(first.slots.size(), k);
        }
        std::set<size_t> moved;
        for (size_t n = 1; n < group.size(); ++n) {
            const Canon there = canonRange(runs[group[n]], 0, runs[group[n]].size());
            for (size_t j = 0; j < first.slots.size(); ++j)
                if (!sameExpr(*first.slots[j], *there.slots[j])) {
                    moved.insert(at[j]);
                    first.slots[j]->varies = first.slots[j]->op != Expr::Op::Var;
                }
        }
        for (size_t k : moved)
            shown[k].note += shown[k].note.empty() ? "varies" : ", varies";
    }

    void rolling(Body& body, std::vector<Block>& runs) {
        constexpr size_t kRuns = 24, kMost = 64;
        if (!brief_ || runs.size() < kRuns || body.metamethod)
            return;
        struct Made {
            size_t run, at;
        };
        struct Read {
            long times = 0;
            size_t last = 0;
        };
        std::unordered_map<int, Made> made;
        std::vector<std::map<int, Read>> reads(runs.size());
        for (size_t k = 0; k < runs.size(); ++k)
            for (size_t at = 0; at < runs[k].size(); ++at) {
                std::map<int, long> read;
                countStmt(runs[k][at], read, false);
                for (auto [var, n] : read)
                    reads[k][var] = {reads[k][var].times + n, at};
                for (int var : runs[k][at].results)
                    if (var >= 0 && !made.emplace(var, Made{k, at}).second)
                        return;
            }
        std::vector<std::vector<int>> thrown(runs.size());
        std::map<int, long> seen;
        for (size_t k = 0; k < runs.size(); ++k)
            for (const auto& [var, read] : reads[k]) {
                const auto of = made.find(var);
                if (of == made.end())
                    continue;
                seen[var] += read.times;
                if (of->second.run == k)
                    continue;
                if (of->second.run + 1 != k)
                    return;
                thrown[of->second.run].push_back(var);
            }
        size_t full = 0;
        for (std::vector<int>& vars : thrown) {
            if (vars.size() > kMost || std::any_of(vars.begin(), vars.end(), [&](int var) { return seen[var] != used(var); }))
                return;
            std::sort(vars.begin(), vars.end(), [&](int a, int b) { return made[a].at < made[b].at; });
            full += !vars.empty();
        }
        if (full * 4 < runs.size() * 3)
            return;
        for (size_t k = 1; k < runs.size(); ++k)
            for (size_t s = 0; s < thrown[k].size() && s < thrown[k - 1].size(); ++s)
                if (reads[k][thrown[k - 1][s]].last >= made[thrown[k][s]].at)
                    return;
        std::vector<int> shared;
        std::unordered_map<int, int> instead;
        for (const std::vector<int>& vars : thrown)
            for (size_t s = 0; s < vars.size(); ++s) {
                if (s == shared.size()) {
                    shared.push_back(s_.newVar(s_.vars[size_t(vars[s])].hint));
                    s_.vars[size_t(shared[s])].kept = true;
                    uses_.resize(s_.vars.size(), 0);
                }
                instead[vars[s]] = shared[s];
                uses_[size_t(shared[s])] += used(vars[s]);
                uses_[size_t(vars[s])] = 0;
            }
        const auto swap = [&](int& var) {
            if (const auto it = instead.find(var); it != instead.end())
                var = it->second;
        };
        for (Block& run : runs)
            eachStmt(run, [&](Stmt& st) {
                for (int& var : st.results)
                    swap(var);
                forEachExpr(st, [&](Expr& e) {
                    walk(e, [&](Expr& x) {
                        if (x.op == Expr::Op::Var || x.op == Expr::Op::Linear)
                            swap(x.var);
                    });
                });
            });
        for (int var : shared)
            s_.vars[size_t(var)].rolls = true;
    }

// by Prostone
    static int askedFirst(const Block& run) {
        return run.size() == 1 && run[0].kind == Stmt::Kind::Cases && run[0].args.size() == 1 && run[0].args[0].op == Expr::Op::Var && run[0].blocks.size() == 1 ? run[0].args[0].var : -1;
    }

    void mergeRuns(int id) {
        Body& body = s_.bodies[size_t(id)];
        std::vector<Block>& runs = body.invocations;
        const int flag = runs.size() > 1 && !body.hook ? askedFirst(runs[0]) : -1;
        if (flag < 0 || std::any_of(runs.begin(), runs.end(), [&](const Block& run) { return askedFirst(run) != flag; }))
            return mergeAll(id);
        Stmt question = std::move(runs[0][0]);
        runs[0] = std::move(question.blocks[0]);
        for (size_t i = 1; i < runs.size(); ++i) {
            Block inner = std::move(runs[i][0].blocks[0]);
            runs[i] = std::move(inner);
        }
        uses_[size_t(flag)] -= long(runs.size()) - 1;
        mergeAll(id);
        question.blocks[0] = std::move(body.block);
        body.block.clear();
        body.block.push_back(std::move(question));
    }

    void mergeAll(int id) {
        Body& body = s_.bodies[id];
        std::vector<Block>& runs = body.invocations;
        if (body.hook && !body.metamethod && body.oldVar >= 0)
            passAll(body, runs);
        relate(body, runs);
        if (!body.metamethod)
            dropEmptyCalls(body, runs);
        if (!runs.empty() && hookRuns(body, runs)) {
            runs.clear();
            merged_[id] = 1;
            return;
        }
        if (runs.size() <= 1) {
            if (!runs.empty())
                body.block = std::move(runs[0]);
            runs.clear();
            merged_[id] = 1;
            return;
        }
        auto key = [&](Block& run, size_t length, size_t) {
            std::string out = exact(run, 0, length);
            std::set<int> defined;
            std::map<int, long> inside;
            for (Stmt& st : run) {
                collectDefined(st, defined, 0);
                countStmt(st, inside, true);
            }
            for (int var : defined)
                if ((inside.count(var) ? inside[var] : 0) != used(var))
                    out += '\5' + std::to_string(var);
            return out;
        };
        unifyParameters(body, runs);
        joinHandles(body, runs);
        size_t longest = 0;
        for (size_t i = 1; i < runs.size(); ++i)
            if (runs[i].size() > runs[longest].size())
                longest = i;

// made by Prostone - leakd.fr
        std::vector<std::string> keys;
        for (size_t i = 0; i < runs.size(); ++i)
            keys.push_back(key(runs[i], runs[i].size(), i));
        for (size_t i = 0; i < runs.size(); ++i)
            if (!runs[i].empty() && runs[i].back().suspended && runs[i].size() < runs[longest].size() &&
                key(runs[longest], runs[i].size(), longest) == keys[i])
                keys[i] = keys[longest];

        std::map<std::string, size_t> distinct;
        for (size_t i = 0; i < runs.size(); ++i) {
            auto [it, added] = distinct.emplace(keys[i], i);
            if (!added && runs[i].size() > runs[it->second].size())
                it->second = i;
        }
        std::vector<size_t> like(runs.size());
        for (size_t i = 0; i < runs.size(); ++i)
            like[i] = distinct[keys[i]];

        if (distinct.size() == 1) {
            for (size_t i = 0; i < runs.size(); ++i)
                if (i != longest)
                    discard(runs[i]);
            body.block = std::move(runs[longest]);
        } else if (std::optional<Expr> goes = distinct.size() == 2 ? untilNumber(body, runs) : std::nullopt) {
            Stmt branch;
            branch.kind = Stmt::Kind::Cases;
            walk(*goes, [&](Expr& x) {
                if (x.op == Expr::Op::Var)
                    ++uses_[size_t(x.var)];
            });
            branch.args = {std::move(*goes)};
            branch.caseNotes = {""};
            for (size_t i = 0; i < runs.size(); ++i)
                if (i != longest)
                    discard(runs[i]);
            branch.blocks.push_back(std::move(runs[longest]));
            body.block.clear();
            body.block.push_back(std::move(branch));
        } else {
            std::vector<char> explored(body.synthetic.begin(), body.synthetic.begin() + std::ptrdiff_t(std::min(body.synthetic.size(), runs.size())));
            std::optional<Block> told = byWhatTheyWereTold(body, runs, like, explored);
            if (!told)
                told = byKey(body, runs, like, explored);
            body.block = told ? std::move(*told) : byTurns(body, runs, like, body.hint, explored);
        }
        runs.clear();
        merged_[id] = 1;
    }

// LeakD Env Logger
    std::optional<Expr> untilNumber(const Body& body, const std::vector<Block>& runs) {
        if (!brief_ || body.numbers.size() < runs.size() || runs.size() < 4)
            return std::nullopt;
        for (const auto& [param, value] : body.numbers[0]) {
            constexpr double kFar = std::numeric_limits<double>::infinity();
            double least[2] = {kFar, kFar}, most[2] = {-kFar, -kFar};
            bool all = true;
            for (size_t i = 0; i < runs.size() && all; ++i) {
                const auto it = body.numbers[i].find(param);
                all = it != body.numbers[i].end();
                if (all) {
                    const size_t did = !runs[i].empty();
                    least[did] = std::min(least[did], it->second);
                    most[did] = std::max(most[did], it->second);
                }
            }
            if (!all || most[0] == -kFar || least[1] == most[1] || least[1] == kFar)
                continue;
            Expr number = Expr::variable(param);
            if (most[0] < least[1])
                return Expr::of(Expr::Op::Above, {std::move(number), Expr::number(most[0])});
            if (least[0] > most[1])
                return Expr::of(Expr::Op::Above, {Expr::number(least[0]), std::move(number)});
        }
        return std::nullopt;
    }

    std::string exact(Block& run, size_t from, size_t n) {
        Canon c = canonRange(run, from, n);
        std::string out = c.shape;
        for (Expr* slot : c.slots) {
            Canon one;
            one.blind = true;
            canon(*slot, one, 0);
            out += '\4' + one.shape;
            if (slot->op == Expr::Op::Number)
                out += numberText(slot->num);
            else if (slot->op == Expr::Op::Var)
                out += 'v' + std::to_string(slot->var);
            else
                out += std::to_string(slot->text.size()) + ':' + slot->text;
        }
        return out;
    }

// by LeakD
    static bool preamble(const Stmt& st) {
        return st.kind == Stmt::Kind::Call && st.method.empty() && st.results.empty() && st.target.op == Expr::Op::Code &&
               (st.target.text == "getnamecallmethod" || st.target.text == "get_namecall_method" ||
                   st.target.text == "checkcaller");
    }

    static bool forwarding(const Stmt& st, int old) {
        bool call = st.kind == Stmt::Kind::Return ? st.var == old
                    : st.kind == Stmt::Kind::Call && st.method.empty() && !st.protect && st.results.empty() &&
                          st.target.op == Expr::Op::Var && st.target.var == old;
        return call && !st.args.empty() && st.args.back().op == Expr::Op::Code && st.args.back().text == "...";
    }

    struct HookRun {
        size_t end = 0;
        bool forwards = false, game = false, explored = false;
        int caller = -1;
        std::string name, note;
        std::string acts;
        bool acting = false;
        size_t asked = SIZE_MAX;
        std::vector<char> taken;
    };
    struct HookTree {
        Body& body;
        std::vector<Block>& runs;
        std::vector<HookRun> info;
        bool namecall = false;
        int method = -1;
        bool returns = false;
        std::vector<int> made;
    };
    struct HookPlan {
        enum class Kind { Same, Caller, Names, Count };
        Kind kind = Kind::Same;
        size_t from = 0, head = 0;
        size_t shown = 0;
        std::vector<size_t> counted;
        size_t cost = 0;
        std::string key;
        std::vector<HookPlan> parts;
        std::vector<int> callers;
        std::vector<std::vector<std::string>> names;
        std::vector<std::string> notes;
        bool nothing = false;
    };

// Discord: prostone_hel - leakd.fr
    static bool looks(const Stmt& st) {
        static const std::set<std::string_view> queries = {"checkcaller", "getnamecallmethod", "get_namecall_method",
            "getcallingscript", "getthreadidentity", "isexecutorclosure", "iscclosure", "islclosure", "isnewcclosure",
            "getrawmetatable", "identifyexecutor", "getinfo", "debug.info", "debug.traceback", "IsA", "IsDescendantOf",
            "IsAncestorOf", "FindFirstChild", "FindFirstChildOfClass", "FindFirstChildWhichIsA", "FindFirstAncestor",
            "FindFirstAncestorOfClass", "FindFirstAncestorWhichIsA", "GetService", "FindService", "GetChildren",
            "GetDescendants", "GetFullName", "GetAttribute", "GetAttributes", "GetPlayers", "GetPlayerFromCharacter",
            "GetState"};
        if (st.kind == Stmt::Kind::Comment ||
            (st.kind == Stmt::Kind::Define && (st.read || st.args[0].op == Expr::Op::Invoke)))
            return true;
        return st.kind == Stmt::Kind::Call && !st.protect &&
               queries.count(!st.method.empty() ? st.method : st.target.op == Expr::Op::Code ? st.target.text : std::string());
    }

    static bool ends(const Block& b) {
        return !b.empty() && (b.back().kind == Stmt::Kind::Return ||
                                 (b.back().kind == Stmt::Kind::Call && !b.back().protect && b.back().method.empty() &&
                                     b.back().target.op == Expr::Op::Code && b.back().target.text == "error"));
    }

    std::optional<HookPlan> planHook(HookTree& t, const std::vector<size_t>& which, size_t from, bool method, bool own,
        bool named, bool sided) {
        std::vector<size_t> full, game;
        for (size_t i : which)
            (t.info[i].game ? game : full).push_back(i);
        HookPlan p;
        p.from = p.head = from;
        if (full.empty()) {
            full.swap(game);
            p.from = p.head = 0;
        }
        const HookRun& first = t.info[full[0]];
        p.shown = full[0];
        auto exactly = [&](size_t i, size_t at) {
            const HookRun& run = t.info[i];
            return exact(t.runs[i], at, run.end - at) + (run.forwards ? "" : "\6stops") + '\7' + run.note;
        };
        for (; p.head < first.end && preamble(t.runs[full[0]][p.head]); ++p.head) {
            std::string question = exact(t.runs[full[0]], p.head, 1);
            if (!std::all_of(full.begin(), full.end(), [&](size_t i) {
                    return p.head < t.info[i].end && exact(t.runs[i], p.head, 1) == question;
                }))
                break;
            (t.runs[full[0]][p.head].target.text == "checkcaller" ? own : method) = true;
        }
        p.key = exactly(full[0], p.from);
        p.cost = first.end - p.head;
        p.nothing = p.from == first.end && first.forwards && first.note.empty();
        const bool same =
            std::all_of(full.begin(), full.end(), [&](size_t i) { return exactly(i, p.from) == p.key; }) &&
            std::all_of(game.begin(), game.end(), [&](size_t i) { return t.info[i].acts == first.acts; });
        std::vector<std::string> order;
        std::map<std::string, std::vector<size_t>> groups;
        for (size_t i : which) {
            auto [it, added] = groups.try_emplace(t.info[i].name);
            if (added)
                order.push_back(t.info[i].name);
            it->second.push_back(i);
        }
        const bool nameable = !named && (!t.namecall || method || first.game);
        const bool quiet = game.empty() && std::all_of(full.begin(), full.end(), [&](size_t i) { return t.info[i].explored; });
        if (same && !(first.acting && nameable && (quiet || order.size() == 1)))
            return p;

// by LeakD - leakd.fr
        std::optional<HookPlan> best;
        auto offer = [&](HookPlan q) {
            if (!best || q.cost < best->cost)
                best = std::move(q);
        };
        if (own && !sided && !same) {
            std::vector<size_t> mine, theirs;
            for (size_t i : which)
                (t.info[i].caller == 1 ? mine : theirs).push_back(i);
            if (!mine.empty() && !theirs.empty()) {
                auto a = planHook(t, mine, p.head, method, true, named, true);
                auto b = planHook(t, theirs, p.head, method, true, named, true);
                if (a && b) {
                    HookPlan q = p;
                    q.kind = HookPlan::Kind::Caller;
                    q.nothing = false;
                    q.cost = a->cost + b->cost + 1;
                    q.parts = {std::move(*a), std::move(*b)};
                    q.callers = {1, 0};
                    offer(std::move(q));
                }
            }
        }
        if (nameable) {
            HookPlan q = p;
            q.kind = HookPlan::Kind::Names;
            q.nothing = false;
            q.cost = 0;
            bool fits = true;
            for (const std::string& name : order) {
                const std::vector<size_t>& group = groups[name];
                auto all = [&](bool HookRun::*what) {
                    return std::all_of(group.begin(), group.end(), [&](size_t i) { return t.info[i].*what; });
                };
                if (name.empty() && all(&HookRun::game))
                    continue;
                auto part = planHook(t, group, p.head, method, own, true, sided);
                if (!part || (name.empty() && !part->nothing)) {
                    fits = false;
                    break;
                }
                if (part->nothing)
                    continue;
                std::string note = all(&HookRun::game)       ? "game calls"
                                   : all(&HookRun::explored) ? "not called by the script"
                                                             : "";
                size_t like = 0;
                while (like < q.parts.size() && (q.parts[like].kind != HookPlan::Kind::Same ||
                                                    part->kind != HookPlan::Kind::Same || q.parts[like].key != part->key))
                    ++like;
                if (like < q.parts.size()) {
                    q.names[like].push_back(name);
                    if (q.notes[like] != note)
                        q.notes[like].clear();
                    continue;
                }
                q.cost += part->cost + 1;
                q.parts.push_back(std::move(*part));
                q.names.push_back({name});
                q.notes.push_back(std::move(note));
            }
            if (fits && q.parts.size() <= kMaxCases)
                offer(std::move(q));
        }
        if (!best) {
            HookPlan q = p;
            q.nothing = false;
            q.cost += 1000;
            if (!first.game && full.size() > 1) {
                q.kind = HookPlan::Kind::Count;
                q.counted = full;
            }
            offer(std::move(q));
        }
        return best;
    }

// leakd.fr
    Stmt takeHook(HookTree& t, size_t run, size_t at) {
        t.info[run].taken[at] = 1;
        Stmt st = t.runs[run][at];
        if (t.method >= 0 && at == t.info[run].asked)
            st.results = {t.method};
        return st;
    }

    void writeHook(HookTree& t, const HookPlan& p, Block& out, int method, int own) {
        for (size_t at = p.from; at < p.head; ++at) {
            Stmt st = takeHook(t, p.shown, at);
            bool caller = st.target.text == "checkcaller";
            int var = !caller && t.method >= 0 ? t.method : s_.newVar(caller ? "own" : "method");
            uses_.resize(s_.vars.size(), 0);
            t.made.push_back(var);
            (caller ? own : method) = var;
            st.results = {var};
            out.push_back(std::move(st));
        }
        auto stop = [&](Block& b, const HookRun& run) {
            if (!run.note.empty()) {
                Stmt note;
                note.kind = Stmt::Kind::Comment;
                note.lead.push_back(run.note);
                b.push_back(std::move(note));
            }
            if (!run.forwards && t.returns && !ends(b)) {
                Stmt back;
                back.kind = Stmt::Kind::Return;
                b.push_back(std::move(back));
            }
        };
        if (p.kind == HookPlan::Kind::Same) {
            for (size_t at = p.head; at < t.info[p.shown].end; ++at)
                out.push_back(takeHook(t, p.shown, at));
            stop(out, t.info[p.shown]);
            return;
        }
        if (p.kind == HookPlan::Kind::Count) {
            std::vector<Block> runs;
            std::vector<size_t> like;
            std::vector<char> explored;
            std::map<std::string, size_t> distinct;
            for (size_t i : p.counted) {
                explored.push_back(t.info[i].explored);
                Block& run = runs.emplace_back();
                for (size_t at = p.head; at < t.info[i].end; ++at)
                    run.push_back(takeHook(t, i, at));
                stop(run, t.info[i]);
                like.push_back(distinct.emplace(exact(run, 0, run.size()), runs.size() - 1).first->second);
            }
            std::string name = t.info[p.counted[0]].name;
            bool one = std::all_of(p.counted.begin(), p.counted.end(), [&](size_t i) { return t.info[i].name == name; });
            Block turns = byTurns(t.body, runs, like, one && !name.empty() ? identifierFrom(name, t.body.hint) : t.body.hint, explored);
            std::move(turns.begin(), turns.end(), std::back_inserter(out));
            return;
        }
        Stmt branch;
        branch.kind = Stmt::Kind::Branch;
        const bool names = p.kind == HookPlan::Kind::Names;
        for (size_t c = 0; c < p.parts.size(); ++c) {
            Block sub;
            if (!p.parts[c].nothing)
                writeHook(t, p.parts[c], sub, method, own);
            if (sub.empty())
                continue;
            fold(sub, 1, false);
            branch.blocks.push_back(std::move(sub));
            if (names) {
                branch.names.push_back(p.names[c]);
                branch.caseNotes.push_back(p.notes[c]);
            } else {
                branch.callers.push_back(p.callers[c]);
            }
        }
        if (branch.blocks.empty())
            return;
        if (names && t.namecall && method < 0) {
            Stmt ask;
            ask.target = Expr::code("getnamecallmethod");
            method = t.method >= 0 ? t.method : s_.newVar("method");
            uses_.resize(s_.vars.size(), 0);
            ask.results = {method};
            out.push_back(std::move(ask));
        }
        branch.var = !names ? own : t.namecall ? method : t.body.params[1];
        ++uses_[branch.var];
        out.push_back(std::move(branch));
    }

// by Prostone
    bool hookRuns(Body& body, std::vector<Block>& runs) {
        if (!body.metamethod || body.event.empty() || body.cases.size() < runs.size() || body.oldVar < 0)
            return false;
        HookTree t{body, runs, {}, body.event == "__namecall"};
        if (!t.namecall && ((body.event != "__index" && body.event != "__newindex") || body.params.size() < 2))
            return false;
        const size_t count = runs.size();
        for (Block& run : runs)
            if (!selfContained(run, 0, run.size()))
                return false;

        std::vector<size_t> askedAt(count, SIZE_MAX);
        for (size_t i = 0; i < count; ++i) {
            if (!runs[i].empty() && runs[i].back().kind == Stmt::Kind::Call) {
                std::vector<int>& results = runs[i].back().results;
                if (std::all_of(results.begin(), results.end(), [&](int r) { return r < 0 || !used(r); }))
                    results.clear();
            }
            if (!runs[i].empty() && runs[i].back().kind == Stmt::Kind::Call && !runs[i].back().swallowed && forwarding(runs[i].back(), body.oldVar)) {
                Stmt& last = runs[i].back();
                last.kind = Stmt::Kind::Return;
                last.var = body.oldVar;
                last.target = Expr();
                last.suspended = false;
            }
            if (!t.namecall)
                continue;
            int held = -1;
            bool known = i < body.game.size() && body.game[i];
            for (Stmt& st : runs[i]) {
                if (!known) {
                    known = st.kind == Stmt::Kind::Call && st.method.empty() && !st.protect && st.target.op == Expr::Op::Code &&
                            (st.target.text == "getnamecallmethod" || st.target.text == "get_namecall_method");
                    if (known && st.results.size() == 1) {
                        long direct = 0;
                        for (Stmt& other : runs[i])
                            forEachExpr(other, [&](Expr& e) {
                                walk(e, [&](Expr& x) { direct += x.op == Expr::Op::Var && x.var == st.results[0]; });
                            });
                        if (direct != used(st.results[0]))
                            break;
                        held = st.results[0];
                        st.results.clear();
                    }
                    if (known)
                        askedAt[i] = size_t(&st - runs[i].data());
                    continue;
                }
                const bool sets = st.target.op == Expr::Op::Code && st.target.text == "setnamecallmethod" && st.args.size() == 1;
                forEachExpr(st, [&](Expr& e) {
                    walk(e, [&](Expr& x) {
                        const bool same = x.op == Expr::Op::Var && x.var == held && held >= 0;
                        if (!same && !(sets && x.op == Expr::Op::String && x.text == body.cases[i]))
                            return;
                        if (t.method < 0) {
                            t.method = s_.newVar("method");
                            uses_.resize(s_.vars.size(), 0);
                            t.made.push_back(t.method);
                        }
                        if (same)
                            --uses_[size_t(held)];
                        ++uses_[size_t(t.method)];
                        x = Expr::variable(t.method);
                    });
                });
            }
        }

// made by Prostone - leakd.fr
        for (size_t i = 0; t.namecall && i < count; ++i)
            for (size_t k = 0; body.params.size() > 1 && i < body.passed.size() && body.passed[i] == 1 && k < runs[i].size(); ++k) {
                Stmt& st = runs[i][k];
                if (st.args.empty() || st.args.back().op != Expr::Op::Var || st.args.back().var != body.params[1])
                    continue;
                bool all = false;
                for (size_t j = 0; j < count && !all; ++j) {
                    if (body.cases[j] != body.cases[i] || k >= runs[j].size())
                        continue;
                    const Stmt& other = runs[j][k];
                    all = other.args.size() == st.args.size() && other.method == st.method && other.kind == st.kind &&
                          sameExpr(other.target, st.target) && other.args.back().op == Expr::Op::Code &&
                          other.args.back().text == "...";
                }
                if (all) {
                    --uses_[size_t(body.params[1])];
                    st.args.back() = Expr::code("...");
                }
            }

        std::string forward;
        bool mine = false, theirs = false, asked = false;
        for (size_t i = 0; i < count; ++i) {
            HookRun run;
            Block& b = runs[i];
            run.taken.assign(b.size(), 0);
            run.asked = askedAt[i];
            run.end = b.size();
            run.name = body.cases[i];
            run.game = i < body.game.size() && body.game[i];
            run.explored = i < body.synthetic.size() && body.synthetic[i];
            run.caller = run.game ? 0 : i < body.callers.size() ? body.callers[i] : -1;
            if (!b.empty() && !b.back().swallowed && forwarding(b.back(), body.oldVar)) {
                std::string note = std::move(b.back().note);
                b.back().note.clear();
                std::string last = exact(b, b.size() - 1, 1);
                if (forward.empty())
                    forward = last;
                if (last == forward) {
                    run.forwards = true;
                    run.note = std::move(note);
                    --run.end;
                } else {
                    b.back().note = std::move(note);
                }
            }
            for (size_t k = 0; k < run.end; ++k) {
                const bool restores = t.method >= 0 && b[k].kind == Stmt::Kind::Call && b[k].target.op == Expr::Op::Code &&
                                      b[k].target.text == "setnamecallmethod" && b[k].args.size() == 1 &&
                                      b[k].args[0].op == Expr::Op::Var && b[k].args[0].var == t.method;
                if (looks(b[k]) || restores)
                    continue;
                run.acting = true;
                run.acts += char('0' + int(b[k].kind)) + b[k].method + '\1' + b[k].target.text + '\1';
                if (ends({b[k]}) && b[k].kind == Stmt::Kind::Call && !b[k].args.empty())
                    run.acts += b[k].args[0].text;
            }
            if (!run.forwards)
                run.acts += "\6stops";
            run.acting = run.acting || !run.forwards;
            mine = mine || run.caller == 1;
            theirs = theirs || run.caller == 0;
            asked = asked || (!run.game && run.caller >= 0);
            t.info.push_back(std::move(run));
        }
        std::vector<size_t> all(count);
        for (size_t i = 0; i < count; ++i)
            all[i] = i;
        const bool onlyErrors = std::all_of(t.info.begin(), t.info.end(), [&](const HookRun& run) {
            return run.game && run.name.empty() && run.acts == t.info[0].acts;
        });
        std::optional<HookPlan> plan = planHook(t, all, 0, false, false, false, false);
        if (!plan)
            return false;
        int ownVar = -1;
        Block out;
        if (onlyErrors) {
            HookPlan same;
            HookPlan q;
            q.kind = HookPlan::Kind::Caller;
            q.parts = {std::move(same)};
            q.callers = {0};
            plan = std::move(q);
            ownVar = s_.newVar("own");
            uses_.resize(s_.vars.size(), 0);
            Stmt ask;
            ask.target = Expr::code("checkcaller");
            ask.results = {ownVar};
            out.push_back(std::move(ask));
            body.lead.push_back("raised on game calls");
        }
        bool acting = std::any_of(t.info.begin(), t.info.end(), [](const HookRun& run) { return run.acting; });
        if (acting && asked && theirs && !mine && plan->head > plan->from) {
            size_t at = plan->from;
            while (at < plan->head && runs[plan->shown][at].target.text != "checkcaller")
                ++at;
            if (at < plan->head) {
                HookPlan other = *plan;
                other.from = other.head;
                HookPlan q = std::move(*plan);
                q.kind = HookPlan::Kind::Caller;
                q.parts = {std::move(other)};
                q.callers = {0};
                plan = std::move(q);
                body.lead.push_back("only seen with checkcaller() false");
            }
        }
        for (size_t i = 0; i < count; ++i) {
            const HookRun& lost = t.info[i];
            if (onlyErrors || !lost.game || !lost.name.empty() || runs[i].empty() || runs[i][0].args.empty() ||
                std::any_of(t.info.begin(), t.info.end(),
                    [&](const HookRun& run) { return !run.name.empty() && run.acts == lost.acts; }))
                continue;
            body.lead.push_back("raised on some game calls: " + commentText(quote(runs[i][0].args[0].text), 120));
            break;
        }
        bool found = !forward.empty();
        t.returns = found || plan->kind != HookPlan::Kind::Same;

// LeakD Env Logger
        writeHook(t, *plan, out, -1, ownVar);
        if (found) {
            for (size_t i = 0; i < count; ++i)
                if (t.info[i].forwards) {
                    out.push_back(takeHook(t, i, t.info[i].end));
                    break;
                }
        } else if (t.returns) {
            Stmt s;
            s.kind = Stmt::Kind::Return;
            s.var = body.oldVar;
            s.args = {Expr::variable(body.params[0]), Expr::code("...")};
            s.note = "not seen";
            ++uses_[size_t(body.oldVar)];
            ++uses_[size_t(body.params[0])];
            out.push_back(std::move(s));
        }
        std::function<bool(const Block&)> defines = [&](const Block& b) {
            return std::any_of(b.begin(), b.end(), [&](const Stmt& st) {
                return (st.results.size() == 1 && st.results[0] == t.method) ||
                       std::any_of(st.blocks.begin(), st.blocks.end(), defines);
            });
        };
        if (t.method >= 0 && used(t.method) && !defines(out)) {
            Stmt ask;
            ask.target = Expr::code("getnamecallmethod");
            ask.results = {t.method};
            out.insert(out.begin(), std::move(ask));
        }
        std::function<void(Block&)> tidy = [&](Block& b) {
            for (Stmt& st : b) {
                if (st.results.size() == 1 && !used(st.results[0]) &&
                    std::find(t.made.begin(), t.made.end(), st.results[0]) != t.made.end())
                    st.results.clear();
                for (Block& sub : st.blocks)
                    tidy(sub);
            }
        };
        tidy(out);
        for (size_t i = 0; i < count; ++i) {
            Block unused;
            for (size_t k = 0; k < runs[i].size(); ++k)
                if (!t.info[i].taken[k])
                    unused.push_back(std::move(runs[i][k]));
            discard(unused);
        }
        body.block = std::move(out);
        return true;
    }

// by LeakD
    void unifyParameters(Body& body, std::vector<Block>& runs) {
        if (body.numbers.empty())
            return;
        auto valueIs = [&](size_t run, const Expr& var, const Expr& number) {
            if (var.op != Expr::Op::Var || number.op != Expr::Op::Number || run >= body.numbers.size())
                return false;
            auto it = body.numbers[run].find(var.var);
            return it != body.numbers[run].end() && it->second == number.num;
        };
        std::vector<std::pair<size_t, std::string>> shapes;
        for (size_t k = 0; k < runs.size(); ++k) {
            Canon c = canonRange(runs[k], 0, runs[k].size());
            auto like = std::find_if(shapes.begin(), shapes.end(), [&](const auto& s) { return s.second == c.shape; });
            if (like == shapes.end()) {
                if (shapes.size() < kMaxCases)
                    shapes.emplace_back(k, std::move(c.shape));
                continue;
            }
            Canon first = canonRange(runs[like->first], 0, runs[like->first].size());
            for (size_t j = 0; j < c.slots.size() && j < first.slots.size(); ++j) {
                auto use = [&](Expr& number, const Expr& var) {
                    number = var;
                    if (size_t(var.var) < uses_.size())
                        ++uses_[var.var];
                };
                if (valueIs(k, *first.slots[j], *c.slots[j]))
                    use(*c.slots[j], *first.slots[j]);
                else if (valueIs(like->first, *c.slots[j], *first.slots[j]))
                    use(*first.slots[j], *c.slots[j]);
            }
        }
    }

    int counterFor(Body& body, const std::string& of) {
        body.counters.push_back(s_.newVar(of + "Count"));
        uses_.resize(s_.vars.size(), 0);
        return body.counters.back();
    }

    static bool yields(Block& run) {
        bool out = false;
        eachStmt(run, [&](Stmt& st) {
            out = out || st.suspended || st.method == "Wait" || st.method == "WaitForChild" ||
                  (st.target.op == Expr::Op::Field && st.target.text == "wait") ||
                  (st.target.op == Expr::Op::Code && st.target.text == "wait");
        });
        return out;
    }

// Discord: prostone_hel - leakd.fr
    int countRun(Body& body, const std::string& of, bool yielding, Block& out) {
        int counter = counterFor(body, of);
        Stmt step;
        step.kind = Stmt::Kind::Increment;
        step.var = counter;
        out.push_back(std::move(step));
        if (!yielding)
            return counter;
        int local = s_.newVar("run");
        uses_.resize(s_.vars.size(), 0);
        Stmt copy;
        copy.kind = Stmt::Kind::Define;
        copy.args.push_back(Expr::variable(counter));
        copy.results.push_back(local);
        out.push_back(std::move(copy));
        return local;
    }

    struct Cluster {
        size_t start = 0, length = 1;
        std::set<size_t> listed;
        std::vector<Progression> slots;
        size_t every = 0;
        bool counts() const {
            return std::any_of(slots.begin(), slots.end(),
                [](const Progression& p) { return p.kind != Progression::Kind::Constant; });
        }
    };

    std::vector<int> leaves(Block& run) {
        std::set<int> defined;
        std::map<int, long> inside;
        for (Stmt& st : run) {
            collectDefined(st, defined, 0);
            countStmt(st, inside, true);
        }
        std::vector<int> out;
        for (int var : defined)
            if (auto it = inside.find(var); (it == inside.end() ? 0 : it->second) != used(var))
                out.push_back(var);
        return out;
    }

    const Body* numbered_ = nullptr;
    double numberOf(size_t run) const { return double(numbered_ ? numbered_->numberOf(run) : run + 1); }
    double lastLike(size_t run) const { return double(numbered_ ? numbered_->lastLike(run) : run + 1); }
    Cluster cluster(std::vector<Block>& runs, size_t start, const std::vector<size_t>& like) {
        Cluster out;
        out.start = start;
        const std::vector<int> left = leaves(runs[start]);
        if (!left.empty() && !brief_)
            return out;
        Canon first = canonRange(runs[start], 0, runs[start].size());
        for (size_t k = start + 1; k < runs.size(); ++k) {
            if (like[k] == like[start] && runs[k].size() < runs[start].size() && !out.counts()) {
                ++out.length;
                continue;
            }
            if (runs[k].size() != runs[start].size() || leaves(runs[k]) != left)
                break;
            Canon c = canonRange(runs[k], 0, runs[k].size());
            if (c.shape != first.shape || c.slots.size() != first.slots.size())
                break;
            bool fits = std::all_of(left.begin(), left.end(), [&](int var) { return c.locals[var] == first.locals[var]; });
            std::vector<Progression> slots = out.slots;
            for (size_t j = 0; j < c.slots.size() && fits; ++j) {
                if (slots.size() <= j) {
                    auto p = numberOf(k) - numberOf(start) == 1 ? progression(*first.slots[j], *c.slots[j], numberOf(start)) : std::optional<Progression>();
                    if (!p && sameExpr(*first.slots[j], *c.slots[j]))
                        p.emplace();
                    fits = p.has_value();
                    if (fits)
                        slots.push_back(*p);
                } else {
                    fits = follows(slots[j], *first.slots[j], *c.slots[j], size_t(numberOf(k) - numberOf(start)), numberOf(start));
                }
            }
            if (!fits)
                break;
            out.slots = std::move(slots);
            ++out.length;
        }
        if (out.counts() && out.length < 3) {
            out.length = 1;
            out.slots.clear();
        }
        return out;
    }

// by LeakD - leakd.fr
    void listValues(std::vector<Block>& runs, std::vector<Cluster>& clusters) {
        constexpr size_t kFew = 4, kSlots = 4;
        struct Look {
            Canon form;
            bool alone = false;
        };
        std::vector<std::unique_ptr<Look>> looks(runs.size());
        const auto lookAt = [&](size_t k) -> const Look& {
            if (!looks[k])
                looks[k] = std::make_unique<Look>(Look{canonRange(runs[k], 0, runs[k].size()), selfContained(runs[k], 0, runs[k].size())});
            return *looks[k];
        };
        std::vector<Cluster> out;
        for (size_t i = 0; i < clusters.size();) {
            Block& run = runs[clusters[i].start];
            Cluster one;
            one.start = clusters[i].start;
            one.length = 0;
            size_t j = i;
            if (!run.empty() && lookAt(one.start).alone) {
                const Canon& first = lookAt(one.start).form;
                for (; j < clusters.size(); ++j) {
                    std::set<size_t> listed = one.listed;
                    bool fits = true;
                    for (size_t k = clusters[j].start; k < clusters[j].start + clusters[j].length && fits; ++k) {
                        const Canon& c = lookAt(k).form;
                        fits = c.shape == first.shape && c.slots.size() == first.slots.size() && lookAt(k).alone;
                        for (size_t s = 0; fits && s < c.slots.size(); ++s)
                            if (!sameExpr(*c.slots[s], *first.slots[s])) {
                                listed.insert(s);
                                fits = listed.size() <= kSlots && plainValue(*c.slots[s]) && plainValue(*first.slots[s]);
                            }
                    }
                    if (!fits)
                        break;
                    one.listed = std::move(listed);
                    one.length += clusters[j].length;
                }
            }
            if (j - i < kFew || one.length > kMaxListed) {
                out.push_back(std::move(clusters[i++]));
                continue;
            }
            out.push_back(std::move(one));
            i = j;
        }
        clusters = std::move(out);
    }
    bool measured(std::vector<Block>& runs, const std::set<size_t>& slots) {
        std::map<size_t, std::vector<double>> series;
        for (Block& run : runs) {
            const Canon c = canonRange(run, 0, run.size());
            for (size_t s : slots) {
                if (c.slots[s]->op != Expr::Op::Number)
                    return false;
                series[s].push_back(c.slots[s]->num);
            }
        }
        const auto whole = [](const auto& s) { return std::all_of(s.second.begin(), s.second.end(), [](double x) { return x == std::floor(x); }); };
        return !std::all_of(series.begin(), series.end(), whole) && std::all_of(series.begin(), series.end(), [](const auto& s) { return unforeseen(s.second); });
    }
    static bool plainValue(const Expr& e) { return e.note.empty() && (e.op == Expr::Op::Number || (e.op == Expr::Op::String && e.text.size() <= 60)); }

// leakd.fr
    static std::string listHint(Block& run, size_t slot, const std::function<Canon(Block&, size_t)>& upTo) {
        for (size_t k = 0; k < run.size(); ++k)
            if (upTo(run, k + 1).slots.size() > slot) {
                const Expr& to = run[k].target;
                return run[k].kind == Stmt::Kind::Assign && to.op == Expr::Op::Field ? identifierFrom(to.text + " values", "values") : "values";
            }
        return "values";
    }

    void eachSoMany(const std::vector<Block>& runs, std::vector<Cluster>& clusters, const std::vector<size_t>& like) {
        std::map<size_t, std::vector<size_t>> same;
        for (size_t i = 0; i < clusters.size(); ++i)
            if (clusters[i].length == 1 && clusters[i].listed.empty() && !runs[clusters[i].start].empty())
                same[like[clusters[i].start]].push_back(i);
        std::set<size_t> gone;
        for (const auto& [run, all] : same) {
            if (all.size() < 3)
                continue;
            const auto number = [&](size_t i) { return size_t(numberOf(clusters[i].start)); };
            const size_t every = number(all[1]) - number(all[0]);
            bool so = every > 1 && number(all[0]) <= every;
            for (size_t k = clusters[all.back()].start + 1; k < runs.size() && so; ++k)
                so = size_t(numberOf(k)) != number(all.back()) + every;
            for (size_t i = 1; i < all.size() && so; ++i)
                so = number(all[i]) - number(all[i - 1]) == every;
            if (!so)
                continue;
            clusters[all[0]].every = every;
            gone.insert(all.begin() + 1, all.end());
        }
        size_t at = 0;
        std::erase_if(clusters, [&](const Cluster&) { return gone.count(at++) != 0; });
    }

    Block caseBlock(Body& body, std::vector<Block>& runs, const Cluster& c, int counter) {
        Block& run = runs[c.start];
        if (!c.listed.empty()) {
            std::map<size_t, Expr> lists;
            for (size_t slot : c.listed) {
                Expr list;
                list.op = Expr::Op::Table;
                lists.emplace(slot, std::move(list));
            }
            for (size_t k = c.start; k < c.start + c.length; ++k) {
                const Canon canon = canonRange(runs[k], 0, runs[k].size());
                for (auto& [slot, list] : lists) {
                    list.kids.emplace_back().op = Expr::Op::None;
                    list.kids.push_back(*canon.slots[slot]);
                }
            }
            const Canon canon = canonRange(run, 0, run.size());
            const std::vector<Expr*> slots = canon.slots;
            std::map<size_t, int> vars;
            for (auto& [slot, list] : lists) {
                auto same = std::find_if(vars.begin(), vars.end(), [&](const auto& v) { return sameExpr(lists.at(v.first), list); });
                const int var = same != vars.end() ? same->second : s_.newVar(listHint(run, slot, [&](Block& b, size_t n) { return canonRange(b, 0, n); }));
                uses_.resize(s_.vars.size(), 0);
                if (same == vars.end())
                    body.lists.emplace_back(var, list);
                vars.emplace(slot, var);
            }
            for (auto [slot, var] : vars) {
                Expr which = Expr::variable(counter);
                if (c.start) {
                    which.op = Expr::Op::Linear;
                    which.num = 1;
                    which.add = -double(c.start);
                }
                ++uses_[size_t(var)];
                ++uses_[size_t(counter)];
                *slots[slot] = Expr::index(Expr::variable(var), std::move(which));
            }
            return run;
        }
        if (c.counts()) {
            Canon canon = canonRange(run, 0, run.size());
            for (size_t j = 0; j < c.slots.size(); ++j) {
                const Progression& p = c.slots[j];
                if (p.kind != Progression::Kind::Constant)
                    *canon.slots[j] = progressionExpr(p, counter, p.step, p.first - p.step * numberOf(c.start));
            }
        }
        return run;
    }

// by Prostone
    struct Question {
        int var = -1;
        std::string member;
    };
    struct ToldPlan {
        size_t run = SIZE_MAX;
        Question asked;
        std::vector<ToldPlan> parts;
        std::vector<std::vector<const Body::Told*>> values;
        std::vector<size_t> runs;
        size_t cost = 0;
        size_t cases() const {
            size_t n = parts.empty();
            for (const ToldPlan& p : parts)
                n += p.cases();
            return n;
        }
    };

    static const Body::Told* toldOf(const Body& body, size_t run, const Question& q) {
        static const Body::Told nothing{-1, {}, 'n', "nil"};
        if (run < body.told.size())
            for (const Body::Told& t : body.told[run])
                if (t.var == q.var && t.member == q.member)
                    return &t;
        return q.member.empty() ? &nothing : nullptr;
    }

    std::optional<ToldPlan> planTold(const Body& body, const std::vector<Block>& runs, const std::vector<size_t>& like,
        const std::vector<size_t>& which, int depth) {
        ToldPlan p;
        p.runs = which;
        if (std::all_of(which.begin(), which.end(), [&](size_t i) { return like[i] == like[which[0]]; })) {
            p.run = *std::max_element(which.begin(), which.end(), [&](size_t a, size_t b) { return runs[a].size() < runs[b].size(); });
            return p;
        }
        if (depth == 3)
            return std::nullopt;
        std::vector<Question> questions;
        if (which[0] < body.told.size())
            for (const Body::Told& t : body.told[which[0]])
                if (!t.member.empty())
                    questions.push_back({t.var, t.member});
        for (int param : body.params)
            questions.push_back({param, {}});
        std::optional<ToldPlan> best;
        for (Question& q : questions) {
            std::vector<std::pair<const Body::Told*, std::vector<size_t>>> groups;
            bool fits = true;
            for (size_t i : which) {
                const Body::Told* t = toldOf(body, i, q);
                fits = t && t->kind != 'o';
                if (!fits)
                    break;
                auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first->kind == t->kind && g.first->value == t->value; });
                if (group == groups.end())
                    group = groups.insert(t->kind == 'b' && t->value == "true" ? groups.begin() : groups.end(), {t, {}});
                group->second.push_back(i);
            }
            if (!fits || groups.size() < 2)
                continue;
            ToldPlan made;
            made.asked = q;
            made.runs = which;
            made.cost = !q.member.empty() ? 0 : groups[0].first->kind == 's' ? 2 : 1;
            for (auto& [value, group] : groups) {
                std::optional<ToldPlan> part = planTold(body, runs, like, group, depth + 1);
                fits = part.has_value();
                if (!fits)
                    break;
                size_t same = 0;
                while (same < made.parts.size() && (part->run == SIZE_MAX || made.parts[same].run == SIZE_MAX || like[made.parts[same].run] != like[part->run]))
                    ++same;
                if (same < made.parts.size()) {
                    made.values[same].push_back(value);
                    std::vector<size_t>& all = made.parts[same].runs;
                    all.insert(all.end(), group.begin(), group.end());
                    if (runs[part->run].size() > runs[made.parts[same].run].size())
                        made.parts[same].run = part->run;
                    continue;
                }
                made.cost += part->cost + 4;
                made.values.push_back({value});
                made.parts.push_back(std::move(*part));
                if (made.parts.size() > kMaxCases) {
                    fits = false;
                    break;
                }
            }
            if (fits && (!best || made.cost < best->cost))
                best = std::move(made);
        }
        return best;
    }

// made by Prostone - leakd.fr
    std::optional<Block> byWhatTheyWereTold(Body& body, std::vector<Block>& runs, const std::vector<size_t>& like, const std::vector<char>& explored) {
        if (body.metamethod || body.told.empty())
            return std::nullopt;
        std::map<std::string, size_t> asked;
        std::vector<char> own(runs.size(), 0);
        for (size_t i = 0; i < runs.size(); ++i) {
            std::string key;
            if (i < body.told.size())
                for (const Body::Told& t : body.told[i])
                    key += std::to_string(t.var) + t.member + '\1' + t.kind + std::to_string(t.value.size()) + ':' + t.value;
            auto [it, added] = asked.emplace(std::move(key), i);
            if (!added && like[it->second] != like[i])
                return std::nullopt;
            const bool script = i >= explored.size() || !explored[i] || own[it->second];
            if (runs[i].size() > runs[it->second].size())
                it->second = i;
            own[it->second] = script;
            if (asked.size() > 256)
                return std::nullopt;
        }
        std::vector<size_t> which;
        for (const auto& [key, i] : asked)
            which.push_back(i);
        std::sort(which.begin(), which.end());
        std::optional<ToldPlan> plan = planTold(body, runs, like, which, 0);
        if (!plan || plan->parts.empty())
            return std::nullopt;
        size_t turns = 0, next = 0;
        for (; next < runs.size() && turns < plan->cases(); ++turns)
            next += cluster(runs, next, like).length;
        if (next >= runs.size() && turns < plan->cases())
            return std::nullopt;
        keepAcross(runs);
        std::vector<char> kept(runs.size(), 0);
        const bool scripts = std::any_of(which.begin(), which.end(), [&](size_t i) { return own[i] != 0; });
        Block out = writeTold(body, runs, *plan, own, scripts, kept);
        for (size_t k = 0; k < runs.size(); ++k)
            if (!kept[k])
                discard(runs[k]);
        return out;
    }

    std::optional<Block> byKey(Body& body, std::vector<Block>& runs, const std::vector<size_t>& like, const std::vector<char>& explored) {
        constexpr size_t kKeys = 8;
        if (body.metamethod)
            return std::nullopt;
        const Body::Told* asked = nullptr;
        std::vector<std::string> keys(runs.size());
        for (size_t i = 0; i < runs.size() && i < body.told.size(); ++i)
            for (const Body::Told& t : body.told[i])
                if (t.kind == 'e' && !t.member.empty() && t.value.starts_with("Enum.KeyCode.") && (!asked || (t.var == asked->var && t.member == asked->member))) {
                    asked = &t;
                    keys[i] = t.value;
                    break;
                }
        if (!asked)
            return std::nullopt;
        const auto quiet = [](const Block& run) {
            return std::all_of(run.begin(), run.end(), [](const Stmt& st) {
                return st.read || st.kind == Stmt::Kind::Comment || (st.kind == Stmt::Kind::Call && log::repeats::asks(st.method)); });
        };
        std::set<std::string> busy;
        for (size_t i = 0; i < runs.size(); ++i)
            if (!quiet(runs[i])) {
                if (keys[i].empty())
                    return std::nullopt;
                busy.insert(keys[i]);
            }
        std::vector<std::pair<std::string, std::vector<size_t>>> groups;
        bool idle = false, differ = false;
        for (size_t i = 0; i < runs.size(); ++i) {
            if (!busy.count(keys[i]))
                continue;
            auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == keys[i]; });
            if (group == groups.end())
                group = groups.insert(groups.end(), {keys[i], {}});
            else if (like[group->second.back()] != like[i] && group->second.size() > kKeys)
                return std::nullopt;
            group->second.push_back(i);
            differ = differ || like[i] != like[groups.front().second.front()];
        }
        const auto grouped = [&](const std::string& key) { return std::any_of(groups.begin(), groups.end(), [&](const auto& g) { return g.first == key; }); };
        for (size_t i = 0; i < runs.size(); ++i)
            idle = idle || (quiet(runs[i]) && !keys[i].empty() && !grouped(keys[i]));
        if (groups.empty() || groups.size() > kKeys || (!idle && (groups.size() < 2 || !differ)))
            return std::nullopt;
        const Expr subject = Expr::field(Expr::variable(asked->var), asked->member);
        keepAcross(runs);
        const bool scripts = std::find(explored.begin(), explored.end(), 0) != explored.end();
        Stmt branch;
        branch.kind = Stmt::Kind::Cases;
        for (auto& [key, those] : groups) {
            std::vector<Block> own;
            std::vector<size_t> alike;
            std::vector<char> by;
            size_t longest = 0;
            for (size_t i : those) {
                const auto first = std::find_if(those.begin(), those.end(), [&](size_t j) { return like[j] == like[i]; });
                alike.push_back(size_t(first - those.begin()));
                by.push_back(i < explored.size() && explored[i]);
                own.push_back(std::move(runs[i]));
                runs[i].clear();
                if (own.back().size() > own[longest].size())
                    longest = own.size() - 1;
            }
            Block block;
            if (std::all_of(alike.begin(), alike.end(), [](size_t a) { return a == 0; })) {
                for (size_t k = 0; k < own.size(); ++k)
                    if (k != longest)
                        discard(own[k]);
                block = std::move(own[longest]);
                fold(block, 1, false);
            } else {
                block = byTurns(body, own, alike, "key" + key.substr(key.rfind('.') + 1), by);
            }
            Expr when = Expr::of(Expr::Op::Equals, {subject, Expr::code(key)});
            walk(when, [&](Expr& x) {
                if (x.op == Expr::Op::Var)
                    ++uses_[size_t(x.var)];
            });
            branch.args.push_back(std::move(when));
            branch.caseNotes.push_back(scripts && std::all_of(by.begin(), by.end(), [](char e) { return e != 0; }) ? "not called by the script" : "");
            branch.blocks.push_back(std::move(block));
        }
        Block out;
        out.push_back(std::move(branch));
        return out;
    }

// LeakD Env Logger
    Block writeTold(Body& body, std::vector<Block>& runs, const ToldPlan& p, const std::vector<char>& own, bool scripts, std::vector<char>& kept) {
        if (p.run != SIZE_MAX) {
            kept[p.run] = 1;
            return runs[p.run];
        }
        std::vector<Block> cases;
        for (const ToldPlan& part : p.parts)
            cases.push_back(writeTold(body, runs, part, own, scripts, kept));
        const Expr subject = p.asked.member.empty() ? Expr::variable(p.asked.var) : Expr::field(Expr::variable(p.asked.var), p.asked.member);
        Block out, tail;
        if (std::none_of(cases.begin(), cases.end(), [](const Block& b) { return b.empty(); })) {
            Sharing s{body, subject};
            for (size_t c = 0; c < cases.size(); ++c) {
                s.told.push_back(p.values[c].size() == 1 ? p.values[c][0] : nullptr);
                s.runs.push_back(p.parts[c].run);
                literalsAsSlots(cases[c], true);
            }
            out = shareFirst(cases, s);
            tail = shareLast(cases, s);
            for (Block& b : cases)
                literalsAsSlots(b, false);
            literalsAsSlots(out, false);
            literalsAsSlots(tail, false);
        }
        bool flag = true, off = false, nothing = false, apart = false;
        for (const auto& values : p.values) {
            bool here = false, none = false;
            for (const Body::Told* t : values) {
                flag = flag && (t->kind == 'b' || t->kind == 'n');
                here = here || (t->kind == 'b' && t->value == "false");
                none = none || t->kind == 'n';
            }
            off = off || here;
            nothing = nothing || none;
            apart = apart || here != none;
        }
        apart = apart && off && nothing;
        Stmt branch;
        branch.kind = Stmt::Kind::Cases;
        for (size_t c = 0; c < cases.size(); ++c) {
            if (cases[c].empty())
                continue;
            std::vector<Expr> any;
            for (const Body::Told* t : p.values[c]) {
                Expr one = subject;
                if (t->kind == 'b' && t->value == "true") {
                } else if (flag && !apart) {
                    if (t->kind == 'n' && std::any_of(p.values[c].begin(), p.values[c].end(), [](const Body::Told* v) { return v->kind == 'b' && v->value == "false"; }))
                        continue;
                    one = Expr::of(Expr::Op::Not, {subject});
                } else {
                    one = Expr::of(Expr::Op::Equals, {subject, t->kind == 's' ? Expr::string(t->value) : Expr::code(t->value)});
                }
                any.push_back(std::move(one));
            }
            Expr when = any.size() == 1 ? std::move(any[0]) : Expr::of(Expr::Op::Or, std::move(any));
            if (flag && !apart && !branch.args.empty()) {
                when = Expr();
                when.op = Expr::Op::None;
            }
            walk(when, [&](Expr& x) {
                if (x.op == Expr::Op::Var)
                    ++uses_[size_t(x.var)];
            });
            branch.args.push_back(std::move(when));
            const std::vector<size_t>& those = p.parts[c].runs;
            branch.caseNotes.push_back(scripts && std::none_of(those.begin(), those.end(), [&](size_t i) { return own[i] != 0; })
                                           ? "not called by the script" : "");
            fold(cases[c], 1, false);
            branch.blocks.push_back(std::move(cases[c]));
        }
        if (!branch.blocks.empty())
            out.push_back(std::move(branch));
        out.insert(out.end(), std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
        return out;
    }

// by LeakD
    struct Sharing {
        const Body& body;
        const Expr& subject;
        std::vector<const Body::Told*> told;
        std::vector<size_t> runs;
    };

    static constexpr char kLiteral = '\1';
    static void literalsAsSlots(Block& b, bool on) {
        eachStmt(b, [&](Stmt& st) {
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (on && x.op == Expr::Op::Code && x.note.empty() && !x.unknown &&
                        (x.text == "true" || x.text == "false" || x.text == "nil" || x.text.starts_with("Enum."))) {
                        x.op = Expr::Op::Number;
                        x.text.insert(x.text.begin(), kLiteral);
                    } else if (!on && x.op == Expr::Op::Number && !x.text.empty() && x.text[0] == kLiteral) {
                        x.op = Expr::Op::Code;
                        x.text.erase(x.text.begin());
                    }
                });
            });
        });
    }

    bool agree(const std::vector<Canon>& cases, size_t slot, const Sharing& s, std::optional<Expr>& written) const {
        auto at = [&](size_t c) -> const Expr& { return *cases[c].slots[slot]; };
        auto all = [&](auto&& holds) {
            for (size_t c = 0; c < cases.size(); ++c)
                if (!holds(c))
                    return false;
            return true;
        };
        if (all([&](size_t c) { return sameExpr(at(0), at(c)); }))
            return true;
        const bool argument = s.subject.op == Expr::Op::Var;
        auto literal = [&](size_t c) { return at(c).op == Expr::Op::Number && !at(c).text.empty() && at(c).text[0] == kLiteral ? at(c).text.substr(1) : std::string(); };
        if (all([&](size_t c) {
                if (argument && sameExpr(at(c), s.subject))
                    return true;
                return s.told[c] && (s.told[c]->kind == 's' ? at(c).op == Expr::Op::String && at(c).note.empty() && at(c).text == s.told[c]->value
                                                             : literal(c) == s.told[c]->value);
            })) {
            written = s.subject;
            return true;
        }
        if (all([&](size_t c) { return s.told[c] && s.told[c]->kind == 'b' && literal(c) == (s.told[c]->value == "true" ? "false" : "true"); })) {
            written = Expr::of(Expr::Op::Not, {s.subject});
            return true;
        }
        for (size_t c = 0; c < cases.size(); ++c) {
            const Expr& var = at(c);
            if (var.op != Expr::Op::Var)
                continue;
            if (!all([&](size_t other) {
                    if (sameExpr(at(other), var))
                        return true;
                    const size_t run = s.runs[other];
                    if (at(other).op != Expr::Op::Number || !at(other).text.empty() || run >= s.body.numbers.size())
                        return false;
                    auto it = s.body.numbers[run].find(var.var);
                    return it != s.body.numbers[run].end() && it->second == at(other).num;
                }))
                return false;
            written = var;
            return true;
        }
        return false;
    }

// Discord: prostone_hel - leakd.fr
    bool agreeFrom(const std::vector<Canon>& forms, const std::vector<size_t>& shapes, size_t slots, const Sharing& s,
        std::vector<std::pair<size_t, Expr>>& written) const {
        for (const Canon& c : forms)
            if (c.slots.size() != forms[0].slots.size() ||
                std::string_view(c.shape).substr(shapes[size_t(&c - forms.data())]) != std::string_view(forms[0].shape).substr(shapes[0]))
                return false;
        for (size_t j = slots; j < forms[0].slots.size(); ++j) {
            std::optional<Expr> e;
            if (!agree(forms, j, s, e))
                return false;
            if (e)
                written.emplace_back(j, std::move(*e));
        }
        return true;
    }

    void writeShared(Canon& first, const std::vector<std::pair<size_t, Expr>>& written) {
        for (const auto& [j, e] : written) {
            Expr copy = e;
            auto count = [&](Expr& x, long n) {
                walk(x, [&](Expr& y) {
                    if (y.op == Expr::Op::Var && size_t(y.var) < uses_.size())
                        uses_[size_t(y.var)] += n;
                });
            };
            count(*first.slots[j], -1);
            count(copy, 1);
            *first.slots[j] = std::move(copy);
        }
    }

    bool escapes(Stmt& st, const std::map<int, long>& inside) {
        std::set<int> defined;
        collectDefined(st, defined, 0);
        return std::any_of(defined.begin(), defined.end(), [&](int var) {
            auto it = inside.find(var);
            return (it == inside.end() ? 0 : it->second) != used(var);
        });
    }

    std::vector<std::map<int, long>> usesInside(std::vector<Block>& cases) {
        std::vector<std::map<int, long>> out(cases.size());
        for (size_t c = 0; c < cases.size(); ++c)
            for (Stmt& st : cases[c])
                countStmt(st, out[c], true);
        return out;
    }

// by LeakD - leakd.fr
    Block shareFirst(std::vector<Block>& cases, const Sharing& s) {
        const std::vector<std::map<int, long>> inside = usesInside(cases);
        std::vector<Canon> forms(cases.size());
        size_t n = 0, defined = 0;
        for (;; ++n) {
            std::vector<size_t> shapes;
            const size_t slots = forms[0].slots.size();
            bool fits = true;
            for (size_t c = 0; c < cases.size() && fits; ++c) {
                fits = n < cases[c].size() && !escapes(cases[c][n], inside[c]) && cases[c][n].suspended == cases[0][n].suspended;
                if (!fits)
                    break;
                shapes.push_back(forms[c].shape.size());
                canon(cases[c][n], forms[c], 0);
            }
            std::vector<std::pair<size_t, Expr>> written;
            if (!fits || !agreeFrom(forms, shapes, slots, s, written))
                break;
            writeShared(forms[0], written);
            defined = forms[0].locals.size();
        }
        Block out(std::make_move_iterator(cases[0].begin()), std::make_move_iterator(cases[0].begin() + std::ptrdiff_t(n)));
        cases[0].erase(cases[0].begin(), cases[0].begin() + std::ptrdiff_t(n));
        std::vector<int> names(defined, -1);
        for (auto [var, ordinal] : forms[0].locals)
            if (size_t(ordinal) < defined)
                names[size_t(ordinal)] = var;
        for (size_t c = 1; c < cases.size(); ++c) {
            Block gone(std::make_move_iterator(cases[c].begin()), std::make_move_iterator(cases[c].begin() + std::ptrdiff_t(n)));
            cases[c].erase(cases[c].begin(), cases[c].begin() + std::ptrdiff_t(n));
            discard(gone);
            std::map<int, int> to;
            for (auto [var, ordinal] : forms[c].locals)
                if (size_t(ordinal) < defined && names[size_t(ordinal)] != var)
                    to[var] = names[size_t(ordinal)];
            std::set<int> seen;
            if (!to.empty())
                rename(cases[c], to, seen);
        }
        return out;
    }

    Block shareLast(std::vector<Block>& cases, const Sharing& s) {
        constexpr size_t kMost = 64;
        const std::vector<std::map<int, long>> inside = usesInside(cases);
        size_t n = 0;
        auto formsOf = [&](size_t length) {
            std::vector<Canon> forms;
            for (Block& b : cases)
                forms.push_back(canonRange(b, b.size() - length, length));
            return forms;
        };
        const std::vector<size_t> whole(cases.size(), 0);
        while (n < kMost) {
            bool fits = true;
            for (size_t c = 0; c < cases.size() && fits; ++c) {
                fits = n < cases[c].size();
                if (!fits)
                    break;
                Stmt& st = cases[c][cases[c].size() - 1 - n];
                fits = !escapes(st, inside[c]) && st.suspended == cases[0][cases[0].size() - 1 - n].suspended;
            }
            std::vector<std::pair<size_t, Expr>> written;
            if (!fits || !agreeFrom(formsOf(n + 1), whole, 0, s, written))
                break;
            ++n;
        }
        if (!n)
            return {};
        std::vector<Canon> forms = formsOf(n);
        std::vector<std::pair<size_t, Expr>> written;
        agreeFrom(forms, whole, 0, s, written);
        writeShared(forms[0], written);
        Block out(std::make_move_iterator(cases[0].end() - std::ptrdiff_t(n)), std::make_move_iterator(cases[0].end()));
        for (size_t c = 0; c < cases.size(); ++c) {
            Block gone(std::make_move_iterator(cases[c].end() - std::ptrdiff_t(n)), std::make_move_iterator(cases[c].end()));
            cases[c].resize(cases[c].size() - n);
            if (c)
                discard(gone);
        }
        return out;
    }

// leakd.fr
    void rename(Block& b, const std::map<int, int>& to, std::set<int>& seen) {
        auto put = [&](int& var) {
            if (auto it = to.find(var); it != to.end()) {
                --uses_[size_t(var)];
                ++uses_[size_t(it->second)];
                var = it->second;
            }
        };
        for (Stmt& st : b) {
            for (int& r : st.results)
                if (auto it = to.find(r); it != to.end())
                    r = it->second;
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Expr::Op::Var || x.op == Expr::Op::Linear)
                        put(x.var);
                    else if (x.op == Expr::Op::Function && x.body >= 0 && seen.insert(x.body).second)
                        for (Block* inner : blocksOf(x.body))
                            rename(*inner, to, seen);
                });
            });
            if (st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch)
                put(st.var);
            for (Block& sub : st.blocks)
                rename(sub, to, seen);
        }
    }

    void joinHandles(const Body& body, std::vector<Block>& runs) {
        if (body.metamethod || runs.size() < 3 || runs.size() > 256)
            return;
        std::vector<std::map<int, long>> reads(runs.size());
        std::vector<std::vector<int>> left(runs.size());
        bool any = false;
        auto look = [&](size_t i) {
            reads[i].clear();
            left[i].clear();
            std::set<int> defined;
            for (Stmt& st : runs[i]) {
                collectDefined(st, defined, 0);
                countStmt(st, reads[i], true);
            }
            for (int var : defined)
                if ((reads[i].count(var) ? reads[i][var] : 0) != used(var))
                    left[i].push_back(var);
            any = any || !left[i].empty();
        };
        for (size_t i = 0; i < runs.size(); ++i)
            look(i);
        if (!any)
            return;
        auto within = [&](int var, size_t from, size_t to) {
            long n = 0;
            for (size_t i = from; i < to; ++i)
                if (auto it = reads[i].find(var); it != reads[i].end())
                    n += it->second;
            return n == used(var);
        };
        std::map<std::string, size_t> last;
        for (size_t j = 0; j < runs.size(); ++j) {
            Canon now = canonRange(runs[j], 0, runs[j].size());
            auto [it, added] = last.emplace(now.shape, j);
            const size_t i = std::exchange(it->second, j);
            if (added || left[j].empty() || left[i].empty())
                continue;
            const Canon before = canonRange(runs[i], 0, runs[i].size());
            bool fits = before.slots.size() == now.slots.size();
            for (size_t s = 0; s < now.slots.size() && fits; ++s)
                fits = sameExpr(*before.slots[s], *now.slots[s]);
            std::map<int, int> to;
            for (auto [var, ordinal] : now.locals)
                for (auto [old, place] : before.locals)
                    if (place == ordinal && old != var)
                        to[var] = old;
            for (int var : left[j])
                fits = fits && to.count(var) && within(to[var], 0, j) && within(var, j, runs.size());
            for (int var : left[i])
                fits = fits && std::any_of(to.begin(), to.end(), [&](const auto& t) { return t.second == var; }) && within(var, 0, j);
            if (!fits)
                continue;
            std::erase_if(to, [&](const auto& t) { return std::find(left[j].begin(), left[j].end(), t.first) == left[j].end(); });
            std::set<int> seen;
            for (auto [var, old] : to)
                s_.vars[size_t(old)].moves = true;
            for (size_t k = j; k < runs.size(); ++k)
                rename(runs[k], to, seen);
            for (size_t k = j; k < runs.size(); ++k)
                look(k);
        }
    }

// by Prostone
    void dropEmptyCalls(Body& body, std::vector<Block>& runs) {
        std::vector<size_t> reps;
        std::set<std::string> shapes;
        for (size_t i = 0; i < runs.size() && reps.size() < kMaxCases; ++i)
            if (i >= body.synthetic.size() || !body.synthetic[i])
                if (shapes.insert(canonRange(runs[i], 0, runs[i].size()).shape).second)
                    reps.push_back(i);
        if (reps.empty())
            return;
        auto cut = [](auto& list, size_t i) {
            if (i < list.size())
                list.erase(list.begin() + std::ptrdiff_t(i));
        };
        for (size_t i = std::min(runs.size(), body.synthetic.size()); i-- > 0;) {
            if (!body.synthetic[i] || !selfContained(runs[i], 0, runs[i].size()) ||
                std::none_of(body.params.begin(), body.params.end(), [&](int p) { return toldOf(body, i, {p, {}})->kind == 'n'; }))
                continue;
            if (std::none_of(reps.begin(), reps.end(), [&](size_t r) { return sameWithNil(body, runs[r], runs[i], i); }))
                continue;
            discard(runs[i]);
            cut(runs, i);
            cut(body.synthetic, i);
            cut(body.numbers, i);
            cut(body.given, i);
            cut(body.told, i);
            for (size_t& r : reps)
                r -= r > i;
        }
    }

    bool sameWithNil(const Body& body, const Block& run, const Block& empty, size_t index) {
        if (empty.size() > run.size() || !std::all_of(run.begin() + std::ptrdiff_t(empty.size()), run.end(), [](const Stmt& st) {
                return st.kind == Stmt::Kind::Return || st.kind == Stmt::Kind::Comment; }))
            return false;
        Block a(run.begin(), run.begin() + std::ptrdiff_t(empty.size())), b = empty;
        std::map<int, long> read;
        for (Stmt& st : a)
            countStmt(st, read, true);
        for (Stmt& st : a) {
            for (int& r : st.results)
                if (r >= 0 && !read.count(r))
                    r = -1;
            while (!st.results.empty() && st.results.back() < 0)
                st.results.pop_back();
        }
        literalsAsSlots(a, true);
        literalsAsSlots(b, true);
        const Canon x = canonRange(a, 0, a.size()), y = canonRange(b, 0, b.size());
        if (x.shape != y.shape || x.slots.size() != y.slots.size())
            return false;
        for (size_t j = 0; j < x.slots.size(); ++j)
            if (!sameExpr(*x.slots[j], *y.slots[j]) &&
                !(x.slots[j]->op == Expr::Op::Var && y.slots[j]->op == Expr::Op::Number && y.slots[j]->text == std::string(1, kLiteral) + "nil" &&
                    std::find(body.params.begin(), body.params.end(), x.slots[j]->var) != body.params.end() &&
                    toldOf(body, index, {x.slots[j]->var, {}})->kind == 'n'))
                return false;
        return true;
    }

// made by Prostone - leakd.fr
    void keepAcross(std::vector<Block>& runs) {
        for (Block& run : runs) {
            std::set<int> defined;
            std::map<int, long> inside;
            for (Stmt& st : run) {
                collectDefined(st, defined, 0);
                countStmt(st, inside, true);
            }
            for (int var : defined)
                if (inside.count(var) ? used(var) > inside[var] : used(var) > 0)
                    s_.vars[size_t(var)].kept = true;
        }
    }

    Block byTurns(Body& body, std::vector<Block>& runs, const std::vector<size_t>& like, const std::string& of, std::vector<char> explored) {
        explored.resize(runs.size());
        keepAcross(runs);
        numbered_ = &runs == &body.invocations && !body.skipped.empty() ? &body : nullptr;
        std::vector<Cluster> clusters;
        size_t next = 0;
        while (next < runs.size() && clusters.size() <= kMaxListed) {
            clusters.push_back(cluster(runs, next, like));
            next += clusters.back().length;
        }
        size_t period = 0, lead = 0, trail = 0;
        const auto takeTurns = [&](size_t least, size_t most) {
            for (size_t odd = 0; odd <= 3 && !period && clusters.size() > 1; ++odd)
                for (size_t before = 0; before <= odd && !period; ++before)
                    for (size_t p = least; p <= most && !period && runs.size() >= odd + (odd ? 4 : 2) * p; ++p) {
                        const size_t stop = runs.size() - (odd - before);
                        const auto turn = [&](size_t k) { return size_t(numberOf(k) - numberOf(before)) % p; };
                        bool repeats = turn(before + p - 1) == p - 1 && std::any_of(like.begin() + ptrdiff_t(before + 1), like.begin() + ptrdiff_t(before + p), [&](size_t l) { return l != like[before]; });
                        for (size_t k = before + p; k < stop && repeats; ++k)
                            repeats = like[k] == like[before + turn(k)];
                        for (size_t k = 0; k < runs.size() && repeats; ++k)
                            repeats = (k >= before && k < stop) || !runs[k].empty();
                        if (repeats) {
                            period = p;
                            lead = before;
                            trail = odd - before;
                        }
                    }
        };
        takeTurns(2, 4);
        if (!period && next >= runs.size()) {
            std::vector<Cluster> found = clusters;
            listValues(runs, found);
            if (!numbered_)
                clusters = std::move(found);
            else if (std::any_of(found.begin(), found.end(), [](const Cluster& c) { return !c.listed.empty(); }))
                if (std::optional<Block> one = moving(body, runs))
                    return *std::move(one);
        }
        if (!period && brief_ && next >= runs.size())
            eachSoMany(runs, clusters, like);
        size_t cases = 0, shown = 0;
        for (; shown < clusters.size() && (runs[clusters[shown].start].empty() || cases < kMaxCases); ++shown)
            cases += !runs[clusters[shown].start].empty();
        if (!period && brief_ && clusters.size() == 1 && clusters[0].length == runs.size() && runs.size() >= kDrawn && measured(runs, clusters[0].listed)) {
            std::vector<size_t> all;
            for (size_t k = 0; k < runs.size(); ++k)
                all.push_back(k);
            markMoving(runs, all);
            for (size_t k = 1; k < runs.size(); ++k)
                discard(runs[k]);
            return runs[0];
        }
        if (!period && shown < clusters.size())
            if (std::optional<Block> one = moving(body, runs); one || (brief_ && (one = usualRun(body, runs, of))))
                return *std::move(one);
        if (!period && shown < clusters.size())
            takeTurns(5, kMaxCases);
        Block out;
        bool yielding = false;
        for (Block& run : runs)
            yielding = yielding || yields(run);
        int counter = countRun(body, of, yielding, out);
        const bool scripts = std::find(explored.begin(), explored.end(), 0) != explored.end();
        auto noteOn = [&](size_t from, size_t to) {
            return scripts && std::all_of(explored.begin() + std::ptrdiff_t(from), explored.begin() + std::ptrdiff_t(to), [](char e) { return e != 0; })
                       ? std::string("not called by the script") : std::string();
        };

// LeakD Env Logger
        std::vector<char> kept(runs.size(), 0);
        Stmt branch;
        branch.kind = Stmt::Kind::Branch;
        branch.var = counter;
        branch.note = "";
        if (period) {
            next = runs.size();
            for (size_t k = 0; k < runs.size(); ++k)
                if (k < lead || k >= runs.size() - trail) {
                    branch.ranges.emplace_back(int(numberOf(k)), int(numberOf(k)));
                    branch.blocks.push_back(runs[k]);
                    kept[k] = 1;
                }
            for (size_t k = lead; k < lead + period; ++k) {
                branch.ranges.emplace_back(int(k + 1), -int(period));
                branch.blocks.push_back(runs[k]);
                kept[k] = 1;
            }
        } else {
            if (shown < clusters.size()) {
                next = clusters[shown].start;
                clusters.resize(shown);
            }
            if (next < runs.size())
                body.lead.push_back(std::to_string(runs.size() - next) + " more, different");
            for (const Cluster& c : clusters) {
                branch.caseNotes.push_back(noteOn(c.start, c.start + c.length));
                branch.ranges.emplace_back(int(numberOf(c.start)), c.every ? -int(c.every) : int(lastLike(c.start + c.length - 1)));
                branch.blocks.push_back(caseBlock(body, runs, c, counter));
                kept[c.start] = 1;
            }
        }
        for (size_t k = 0; k < runs.size(); ++k)
            if (!kept[k])
                discard(runs[k]);
        for (Block& sub : branch.blocks)
            fold(sub, 1, false);
        if (!period && branch.blocks.size() == 1 && next >= runs.size() && clusters[0].listed.empty())
            out.insert(out.end(), branch.blocks[0].begin(), branch.blocks[0].end());
        else
            out.push_back(std::move(branch));
        return out;
    }

    static constexpr size_t kFewRuns = 3;
    static constexpr size_t kBack = 60;
    static constexpr size_t kKinds = 16;

// by LeakD
    struct Handler {
        int body = -1;
        Block* block = nullptr;
        size_t at = 0;
    };
    struct Likeness {
        std::map<int, int> vars;
        std::map<std::string, std::string> texts;
        size_t length = 0;
    };

    static bool onlyExplored(const Body& body) { return !body.observed && !body.hook && !body.metamethod && body.cases.empty(); }

    void cutRuns(Body& body, const std::vector<char>& gone) {
        auto cut = [&](auto& list) {
            size_t to = 0;
            for (size_t i = 0; i < list.size(); ++i)
                if (i >= gone.size() || !gone[i]) {
                    if (to != i)
                        list[to] = std::move(list[i]);
                    ++to;
                }
            list.resize(to);
        };
        for (size_t i = 0; i < body.invocations.size(); ++i)
            if (gone[i])
                discard(body.invocations[i]);
        body.skipped.clear();
        cut(body.invocations);
        cut(body.numbers);
        cut(body.given);
        cut(body.told);
        cut(body.synthetic);
        cut(body.game);
        cut(body.callers);
        cut(body.passed);
    }

    bool toldApart(Body& body) {
        struct Asked {
            size_t runs = 0;
            std::map<std::string, std::string> did;
            std::set<std::string> ways;
            bool one = true, named = false;
        };
        std::map<std::pair<int, std::string>, Asked> asked;
        const size_t n = body.invocations.size();
        for (size_t i = 0; i < n && i < body.told.size(); ++i) {
            const std::string way = body.invocations[i].empty() ? std::string() : exact(body.invocations[i], 0, body.invocations[i].size());
            std::set<std::pair<int, std::string>> here;
            for (const Body::Told& t : body.told[i])
                if (t.kind != 'o' && here.insert({t.var, t.member}).second) {
                    Asked& a = asked[{t.var, t.member}];
                    ++a.runs;
                    a.named = a.named || t.kind == 'e' || t.kind == 's';
                    const bool same = a.did.emplace(t.value, way).first->second == way;
                    a.one = a.one && same;
                    a.ways.insert(way);
                }
        }
        return std::any_of(asked.begin(), asked.end(), [&](const auto& a) {
            return (a.second.named && a.second.did.size() > 1) || (a.second.runs == n && a.second.one && a.second.ways.size() > 1);
        });
    }

// Discord: prostone_hel - leakd.fr
    static bool hearsAll(const Body& body) {
        static const std::set<std::string> names = {"onInputChanged", "onInputBegan", "onInputEnded", "onRenderStepped", "onHeartbeat", "onStepped", "onPreRender", "onPreAnimation",
            "onPreSimulation", "onPostSimulation", "onMove", "onMouseMoved", "onTouchMoved", "onChanged", "onKeyDown", "onKeyUp"};
        return names.count(body.hint) != 0;
    }

    void fewerRuns(Body& body) {
        const int flag = body.invocations.empty() ? -1 : askedFirst(body.invocations[0]);
        if (flag < 0 || std::any_of(body.invocations.begin(), body.invocations.end(), [&](const Block& run) { return askedFirst(run) != flag; }))
            return fewer(body, kFewRuns);
        const Stmt question = [&] {
            Stmt st = body.invocations[0][0];
            st.blocks[0].clear();
            return st;
        }();
        for (Block& run : body.invocations) {
            Block inner = std::move(run[0].blocks[0]);
            run = std::move(inner);
        }
        const size_t before = body.invocations.size();
        fewer(body, 1);
        uses_[size_t(flag)] -= long(before - body.invocations.size());
        for (Block& run : body.invocations) {
            Stmt st = question;
            st.blocks[0] = std::move(run);
            run.clear();
            run.push_back(std::move(st));
        }
    }

    void fewer(Body& body, size_t few) {
        std::vector<Block>& runs = body.invocations;
        if (runs.size() < 2 || std::all_of(runs.begin(), runs.end(), [](const Block& run) { return run.empty(); }) || toldApart(body))
            return;
        if (hearsAll(body) && std::any_of(runs.begin(), runs.end(), [](const Block& run) { return run.empty(); }))
            return;
        std::vector<char> gone(runs.size(), 0);
        std::set<std::string> seen;
        std::map<std::string, std::vector<size_t>> alike;
        bool idle = false;
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].empty()) {
                gone[i] = 1;
                idle = true;
            } else if (selfContained(runs[i], 0, runs[i].size())) {
                if (!seen.insert(exact(runs[i], 0, runs[i].size())).second) {
                    gone[i] = 1;
                } else {
                    literalsAsSlots(runs[i], true);
                    alike[canonRange(runs[i], 0, runs[i].size()).shape].push_back(i);
                }
            }
        }
        for (const auto& [shape, group] : alike)
            if (group.size() > few) {
                markMoving(runs, group);
                for (size_t k = 1; k < group.size(); ++k)
                    gone[group[k]] = 1;
            }
        for (Block& run : runs)
            literalsAsSlots(run, false);
        cutRuns(body, gone);
        if (idle)
            body.lead.push_back("nothing the other times");
    }

// by LeakD - leakd.fr
    template <class Map, class K>
    static bool stands(Map& map, const K& from, const K& to) { return map.emplace(from, to).first->second == to; }

    static bool alikeBut(const Expr& a, const Expr& b, Likeness& l) {
        if (a.op != b.op || a.kids.size() != b.kids.size())
            return false;
        auto literal = [](const std::string& s) { return s == "true" || s == "false" || s == "nil" || s.starts_with("Enum."); };
        switch (a.op) {
        case Expr::Op::Number:
        case Expr::Op::Function: break;
        case Expr::Op::Var:
        case Expr::Op::Linear:
            if (!stands(l.vars, a.var, b.var))
                return false;
            break;
        case Expr::Op::String:
            if (!stands(l.texts, a.text, b.text))
                return false;
            break;
        default:
            if (a.text != b.text && !(a.op == Expr::Op::Code && literal(a.text) && literal(b.text)))
                return false;
        }
        for (size_t i = 0; i < a.kids.size(); ++i)
            if (!alikeBut(a.kids[i], b.kids[i], l))
                return false;
        return true;
    }

    static bool alikeBut(const Stmt& a, const Stmt& b, Likeness& l) {
        if (a.kind != b.kind || a.loop != b.loop || a.method != b.method || a.args.size() != b.args.size() || a.results.size() != b.results.size() ||
            a.blocks.size() != b.blocks.size() || a.protect != b.protect || (a.var < 0) != (b.var < 0) || !alikeBut(a.target, b.target, l))
            return false;
        for (size_t i = 0; i < a.args.size(); ++i)
            if (!alikeBut(a.args[i], b.args[i], l))
                return false;
        for (size_t i = 0; i < a.results.size(); ++i)
            if ((a.results[i] < 0) != (b.results[i] < 0) || (a.results[i] >= 0 && !stands(l.vars, a.results[i], b.results[i])))
                return false;
        if (a.var >= 0 && !stands(l.vars, a.var, b.var))
            return false;
        for (size_t i = 0; i < a.blocks.size(); ++i) {
            if (a.blocks[i].size() != b.blocks[i].size())
                return false;
            for (size_t k = 0; k < a.blocks[i].size(); ++k)
                if (!alikeBut(a.blocks[i][k], b.blocks[i][k], l))
                    return false;
        }
        return true;
    }

// leakd.fr
    static Likeness likeness(const Handler& a, const Handler& b) {
        Likeness out;
        while (out.length < kBack && out.length <= std::min(a.at, b.at)) {
            Likeness next = out;
            if (!alikeBut((*a.block)[a.at - out.length], (*b.block)[b.at - out.length], next))
                break;
            out = std::move(next);
            ++out.length;
        }
        return out;
    }

    static std::string saidOf(const std::string& text, const Likeness& l) {
        if (auto it = l.texts.find(text); it != l.texts.end())
            return it->second;
        const std::pair<const std::string, std::string>* longest = nullptr;
        for (const auto& t : l.texts)
            if (t.first.size() >= 3 && (!longest || t.first.size() > longest->first.size()) && text.find(t.first) != std::string::npos)
                longest = &t;
        if (!longest)
            return text;
        std::string out = text;
        for (size_t at = 0; (at = out.find(longest->first, at)) != std::string::npos; at += longest->second.size())
            out.replace(at, longest->first.size(), longest->second);
        return out;
    }

    std::optional<Block> asOf(const Block& run, const Body& from, const Body& to, Likeness l, const std::function<bool(int)>& shared) {
        if (from.params.size() != to.params.size())
            return std::nullopt;
        for (size_t i = 0; i < from.params.size(); ++i)
            l.vars[from.params[i]] = to.params[i];
        Block out = run;
        std::set<int> made;
        for (Stmt& st : out)
            collectDefined(st, made, 0);
        for (int v : made) {
            const Var copy = s_.vars[size_t(v)];
            s_.vars.push_back(copy);
            l.vars[v] = int(s_.vars.size()) - 1;
        }
        uses_.resize(s_.vars.size(), 0);
        bool fits = true;
        auto put = [&](int& var) {
            if (var < 0)
                return;
            if (auto it = l.vars.find(var); it != l.vars.end())
                var = it->second;
            else
                fits = fits && shared(var);
        };
        eachStmt(out, [&](Stmt& st) {
            for (int& r : st.results)
                put(r);
            put(st.var);
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Expr::Op::Function)
                        fits = false;
                    else if (x.op == Expr::Op::Var || x.op == Expr::Op::Linear)
                        put(x.var);
                    else if (x.op == Expr::Op::String)
                        x.text = saidOf(x.text, l);
                });
            });
        });
        return fits ? std::optional<Block>(std::move(out)) : std::nullopt;
    }

// by Prostone
    bool sameAct(Block a, Block b) {
        for (Block* block : {&a, &b})
            eachStmt(*block, [](Stmt& st) {
                st.note.clear();
                forEachExpr(st, [](Expr& e) { walk(e, [](Expr& x) { x.varies = false; }); });
            });
        const Canon x = canonRange(a, 0, a.size()), y = canonRange(b, 0, b.size());
        if (x.shape != y.shape || x.slots.size() != y.slots.size())
            return false;
        for (size_t i = 0; i < x.slots.size(); ++i)
            if (!sameExpr(*x.slots[i], *y.slots[i]))
                return false;
        return true;
    }

    static void sayAlike(Block& from, Block& to) {
        std::vector<Stmt*> a, b;
        eachStmt(from, [&](Stmt& st) { a.push_back(&st); });
        eachStmt(to, [&](Stmt& st) { b.push_back(&st); });
        for (size_t i = 0; i < a.size() && a.size() == b.size(); ++i) {
            b[i]->note = a[i]->note;
            std::vector<Expr*> x, y;
            forEachExpr(*a[i], [&](Expr& e) { walk(e, [&](Expr& k) { x.push_back(&k); }); });
            forEachExpr(*b[i], [&](Expr& e) { walk(e, [&](Expr& k) { y.push_back(&k); }); });
            for (size_t k = 0; k < x.size() && x.size() == y.size(); ++k)
                y[k]->varies = x[k]->varies;
        }
    }

    static bool didNothing(const Body& body) {
        return std::all_of(body.invocations.begin(), body.invocations.end(), [](const Block& run) { return run.empty(); });
    }

    void giveRuns(const Handler& a, const Handler& b, const Likeness& l) {
        const Body& from = s_.bodies[size_t(a.body)];
        Body& to = s_.bodies[size_t(b.body)];
        if (didNothing(to)) {
            cutRuns(to, std::vector<char>(to.invocations.size(), 1));
            to.reads.clear();
        }
        std::map<int, int> params;
        for (size_t i = 0; i < from.params.size(); ++i)
            params[from.params[i]] = to.params[i];
        for (size_t k = to.invocations.size(); k < from.invocations.size(); ++k) {
            std::optional<Block> run = asOf(from.invocations[k], from, to, l, [](int) { return true; });
            std::map<int, long> reads;
            for (Stmt& st : *run)
                countStmt(st, reads, true);
            for (auto [var, n] : reads)
                uses_[size_t(var)] += n;
            to.invocations.push_back(std::move(*run));
            to.numbers.resize(k);
            to.numbers.emplace_back();
            if (k < from.numbers.size())
                for (auto [var, value] : from.numbers[k])
                    if (auto it = params.find(var); it != params.end())
                        to.numbers.back()[it->second] = value;
            to.told.resize(k);
            to.told.emplace_back();
            if (k < from.told.size())
                for (Body::Told t : from.told[k])
                    if (auto it = params.find(t.var); it != params.end()) {
                        t.var = it->second;
                        to.told.back().push_back(std::move(t));
                    }
            to.synthetic.resize(k, 1);
            to.synthetic.push_back(1);
        }
        to.executed = to.explored = true;
        to.lead = from.lead;
    }

// made by Prostone - leakd.fr
    void evenRows(std::vector<Handler> rows) {
        std::map<int, size_t> definedAt;
        for (size_t i = 0; i < rows[0].block->size(); ++i) {
            std::set<int> made;
            collectDefined((*rows[0].block)[i], made, 0);
            for (int v : made)
                definedAt.emplace(v, i);
        }
        auto runsOf = [&](const Handler& h) -> std::vector<Block>& { return s_.bodies[size_t(h.body)].invocations; };
        std::vector<Handler> unknown;
        std::erase_if(rows, [&](const Handler& h) {
            const bool nothing = didNothing(s_.bodies[size_t(h.body)]);
            if (nothing)
                unknown.push_back(h);
            return nothing;
        });
        for (size_t kind = 0; kind < kKinds && !rows.empty(); ++kind) {
            const Handler full = *std::max_element(rows.begin(), rows.end(), [&](const Handler& a, const Handler& b) { return runsOf(a).size() < runsOf(b).size(); });
            const size_t most = runsOf(full).size();
            std::vector<std::pair<Handler, Likeness>> same;
            size_t against = 0;
            std::erase_if(rows, [&](const Handler& h) {
                if (h.body == full.body)
                    return true;
                Likeness l = likeness(full, h);
                bool fits = l.length > 1;
                for (size_t k = 0; k < most && fits; ++k) {
                    const std::optional<Block> run = asOf(runsOf(full)[k], s_.bodies[size_t(full.body)], s_.bodies[size_t(h.body)], l, [](int) { return true; });
                    fits = run && (k >= runsOf(h).size() || sameAct(*run, runsOf(h)[k]));
                }
                if (fits)
                    same.emplace_back(h, std::move(l));
                else
                    against = std::max(against, l.length);
                return fits;
            });
            if (same.empty())
                continue;
            std::erase_if(unknown, [&](const Handler& h) {
                const Body& body = s_.bodies[size_t(h.body)];
                const Expr &its = (*h.block)[h.at].target, &other = (*full.block)[full.at].target;
                if (body.explored && !(its.kids.size() == 1 && other.kids.size() == 1 && sameExpr(its.kids[0], other.kids[0])))
                    return false;
                Likeness l = likeness(full, h);
                if (l.length < 2 || l.length <= against)
                    return false;
                auto shared = [&](int var) {
                    auto it = definedAt.find(var);
                    return it == definedAt.end() || it->second + l.length <= std::min(full.at, h.at);
                };
                for (const Block& run : runsOf(full))
                    if (!asOf(run, s_.bodies[size_t(full.body)], body, l, shared))
                        return false;
                same.emplace_back(h, std::move(l));
                return true;
            });
            std::vector<size_t> seen(most, 1);
            for (const auto& [h, l] : same)
                for (size_t k = 0; k < most; ++k)
                    seen[k] += k < runsOf(h).size() && !didNothing(s_.bodies[size_t(h.body)]);
            for (const auto& [h, l] : same) {
                if (runsOf(h).size() < most || didNothing(s_.bodies[size_t(h.body)]))
                    giveRuns(full, h, l);
                for (size_t k = 0; k < most; ++k)
                    sayAlike(runsOf(full)[k], runsOf(h)[k]);
            }
            same.emplace_back(full, Likeness());
            for (const auto& [h, l] : same)
                for (size_t k = 0; k < most; ++k)
                    if (seen[k] < same.size() && !runsOf(h)[k].empty())
                        if (const std::string said = runsOf(h)[k][0].note; said.find("seen in ") == std::string::npos)
                            runsOf(h)[k][0].note = said + (said.empty() ? "seen in " : ", seen in ") + std::to_string(seen[k]) + " of " + std::to_string(same.size());
        }
    }

// LeakD Env Logger
    void evenUses() {
        for (Body& body : s_.bodies)
            if (body.explored && onlyExplored(body))
                fewerRuns(body);
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            for (Block* block : allBlocks(int(b))) {
                std::map<std::string, std::vector<Handler>> rows;
                for (size_t i = 0; i < block->size(); ++i) {
                    Stmt& st = (*block)[i];
                    if (st.kind != Stmt::Kind::Call || st.method.empty() || st.args.empty() || st.target.op != Expr::Op::Field)
                        continue;
                    const Expr& f = st.args.back();
                    if (f.op == Expr::Op::Function && f.body > 0 && refs_[size_t(f.body)] == 1 && onlyExplored(s_.bodies[size_t(f.body)]))
                        rows[st.method + '\1' + st.target.text].push_back({f.body, block, i});
                }
                for (auto& [event, list] : rows)
                    if (list.size() > 2)
                        evenRows(std::move(list));
            }
    }

    static constexpr size_t kFewListed = 4;
    static constexpr int kMostTables = 32;
    std::map<int, std::set<int>> listing_;
    int tables_ = 0;

    struct Listed {
        Expr* table = nullptr;
        size_t column = 0;
        bool rows = false;
        std::vector<int> vars;
    };

    std::vector<Listed> listsIn(int body) {
        std::vector<Listed> out;
        for (Block* b : allBlocks(body))
            for (Stmt& st : *b) {
                if (st.kind != Stmt::Kind::Loop || st.loop != Stmt::LoopKind::Each || st.args.empty() || st.args[0].op != Expr::Op::Table)
                    continue;
                Expr& table = st.args[0];
                const size_t rows = table.kids.size() / 2;
                if (rows < kFewListed || !std::all_of(table.kids.begin(), table.kids.end(), [&](const Expr& e) { return ((&e - table.kids.data()) & 1) || e.op == Expr::Op::None; }))
                    continue;
                const bool tuples = table.kids[1].op == Expr::Op::Table;
                const size_t columns = tuples ? table.kids[1].kids.size() / 2 : 1;
                for (size_t c = 0; c < columns; ++c) {
                    Listed l{&table, c, tuples, {}};
                    for (size_t r = 0; r < rows; ++r) {
                        const Expr& row = table.kids[r * 2 + 1];
                        const Expr* e = !tuples ? &row : row.op == Expr::Op::Table && row.kids.size() == columns * 2 ? &row.kids[c * 2 + 1] : nullptr;
                        if (!e || e->op != Expr::Op::Var || !e->note.empty())
                            break;
                        l.vars.push_back(e->var);
                    }
                    if (l.vars.size() == rows)
                        out.push_back(std::move(l));
                }
            }
        return out;
    }

// by LeakD
    void noteLists(int body) {
        for (const Listed& l : listsIn(body))
            for (int var : l.vars)
                listing_[var].insert(body);
    }

    std::string nameOfAll(const std::vector<int>& vars) const {
        std::string common = s_.vars[size_t(vars[0])].hint;
        for (int var : vars) {
            const std::string& hint = s_.vars[size_t(var)].hint;
            size_t n = 0;
            while (n < std::min(common.size(), hint.size()) && common[common.size() - 1 - n] == hint[hint.size() - 1 - n])
                ++n;
            common.erase(0, common.size() - n);
        }
        if (common.size() < s_.vars[size_t(vars[0])].hint.size()) {
            size_t word = 0;
            while (word < common.size() && !(common[word] >= 'A' && common[word] <= 'Z'))
                ++word;
            common.erase(0, word);
        }
        if (common.size() < 3)
            return "items";
        if (common[0] >= 'A' && common[0] <= 'Z')
            common[0] = char(common[0] + 32);
        return common.back() == 's' ? common + "List" : common + "s";
    }

    static uint64_t timeOf(const Block& b) {
        for (const Stmt& st : b) {
            if (st.seq)
                return st.seq;
            for (const Block& sub : st.blocks)
                if (const uint64_t inner = timeOf(sub))
                    return inner;
        }
        return 0;
    }

    bool keepInTables(int id) {
        Block& block = s_.bodies[size_t(id)].block;
        std::map<int, size_t> madeAt;
        std::set<int> bodies;
        for (size_t i = 0; i < block.size(); ++i)
            for (int r : block[i].results)
                if (r >= 0 && !madeAt.emplace(r, i).second)
                    return false;
        for (const auto& [var, i] : madeAt)
            if (auto it = listing_.find(var); it != listing_.end())
                bodies.insert(it->second.begin(), it->second.end());
        bool any = false;
        for (int round = 0; !bodies.empty() && round < kFewRuns && tables_ < kMostTables; ++round) {
            std::vector<int> master;
            for (int b : bodies)
                for (Listed& l : listsIn(b)) {
                    if (l.vars.size() <= master.size())
                        continue;
                    size_t last = 0;
                    if (std::all_of(l.vars.begin(), l.vars.end(), [&](const int& var) {
                            auto it = madeAt.find(var);
                            const bool next = it != madeAt.end() && !s_.vars[size_t(var)].kept && !s_.vars[size_t(var)].moves && (&var == l.vars.data() || it->second > last);
                            last = next ? it->second : last;
                            return next;
                        }))
                        master = l.vars;
                }
            if (master.size() < kFewListed || !oneTable(id, master, madeAt))
                break;
            any = true;
            madeAt.clear();
            for (size_t i = 0; i < block.size(); ++i)
                for (int r : block[i].results)
                    if (r >= 0)
                        madeAt.emplace(r, i);
        }
        return any;
    }

// Discord: prostone_hel - leakd.fr
    bool madeAlike(Block& block, const std::vector<size_t>& starts, size_t longest) {
        const auto looks = [&](size_t from, size_t to) {
            Canon c;
            c.blind = true;
            for (size_t i = from; i < std::min(to, block.size()); ++i)
                canon(block[i], c, 0);
            return c.shape;
        };
        const auto texts = [&](size_t i) {
            std::string out = looks(i, i + 1);
            forEachExpr(block[i], [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Expr::Op::String)
                        out += x.text + '\1';
                });
            });
            return out;
        };
        const std::string first = texts(starts[0]);
        if (!std::all_of(starts.begin(), starts.end(), [&](size_t i) { return texts(i) == first; }))
            return false;
        size_t alike = 0;
        std::string before;
        for (size_t k = 0; k < starts.size(); ++k) {
            std::string now = looks(starts[k], k + 1 < starts.size() ? starts[k + 1] : starts[k] + longest);
            alike += k && now == before;
            before = std::move(now);
        }
        return alike * 2 >= starts.size() - 1;
    }

    bool oneTable(int id, const std::vector<int>& master, const std::map<int, size_t>& madeAt) {
        Block& block = s_.bodies[size_t(id)].block;
        std::map<int, size_t> place;
        std::vector<size_t> starts;
        std::vector<uint64_t> times;
        for (int var : master) {
            place.emplace(var, place.size());
            starts.push_back(madeAt.at(var));
            times.push_back(block[starts.back()].seq);
        }
        std::vector<int> roundOf(block.size(), -1);
        size_t longest = 0;
        for (size_t k = 0; k + 1 < starts.size(); ++k)
            longest = std::max(longest, starts[k + 1] - starts[k]);
        for (size_t k = 0; k < starts.size(); ++k)
            for (size_t i = starts[k]; i < (k + 1 < starts.size() ? starts[k + 1] : std::min(block.size(), starts[k] + longest)); ++i)
                roundOf[i] = int(k);
        if (!madeAlike(block, starts, longest))
            return false;
        struct Use {
            Expr* at;
            int var;
        };
        std::vector<Use> others;
        std::map<int, long> found;
        std::vector<char> entered(s_.bodies.size(), 0);
        std::function<void(Expr&, int)> look;
        std::function<void(Block&, int)> lookAll = [&](Block& b, int round) {
            for (Stmt& st : b) {
                forEachExpr(st, [&](Expr& e) { look(e, round); });
                if (st.var >= 0 && place.count(st.var))
                    ++found[st.var], others.push_back({nullptr, st.var});
                for (Block& sub : st.blocks)
                    lookAll(sub, round);
            }
        };
        look = [&](Expr& e, int round) {
            if (e.op == Expr::Op::Function && e.body >= 0 && refs_[size_t(e.body)] == 1 && !entered[size_t(e.body)]) {
                entered[size_t(e.body)] = 1;
                for (Block* b : blocksOf(e.body))
                    lookAll(*b, round);
            } else if ((e.op == Expr::Op::Var || e.op == Expr::Op::Linear) && place.count(e.var)) {
                ++found[e.var];
                if (int(place[e.var]) != round)
                    others.push_back({e.op == Expr::Op::Var ? &e : nullptr, e.var});
            }
            for (Expr& k : e.kids)
                look(k, round);
        };
        for (size_t i = 0; i < block.size(); ++i)
            for (Stmt* st = &block[i]; st; st = nullptr) {
                forEachExpr(*st, [&](Expr& e) { look(e, roundOf[i]); });
                if (st->var >= 0 && place.count(st->var))
                    return false;
                for (Block& sub : st->blocks)
                    lookAll(sub, roundOf[i]);
            }
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            if (int(b) != id && !entered[b])
                for (Block* other : blocksOf(int(b)))
                    lookAll(*other, -1);
        for (int var : master)
            if (found[var] != used(var))
                return false;
        if (std::any_of(others.begin(), others.end(), [](const Use& u) { return !u.at; }))
            return false;

// by LeakD - leakd.fr
        const int table = s_.newVar(nameOfAll(master));
        uses_.resize(s_.vars.size(), 0);
        ++tables_;
        std::set<const Expr*> gone;
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            for (Listed& l : listsIn(int(b))) {
                if (l.rows || l.vars.size() > master.size() || !std::equal(l.vars.begin(), l.vars.end(), master.begin()))
                    continue;
                uint64_t when = 0;
                for (Block* in : allBlocks(int(b)))
                    for (Stmt& st : *in)
                        if (st.kind == Stmt::Kind::Loop && !st.args.empty() && &st.args[0] == l.table)
                            when = timeOf(st.blocks.empty() ? Block() : st.blocks[0]);
                const size_t there = size_t(std::count_if(times.begin(), times.end(), [&](uint64_t t) { return t && t < when; }));
                if (!when || there != l.vars.size())
                    continue;
                for (Expr& e : l.table->kids)
                    gone.insert(&e);
                for (int var : l.vars)
                    --uses_[size_t(var)];
                ++uses_[size_t(table)];
                std::erase_if(others, [&](const Use& u) { return gone.count(u.at) != 0; });
                Expr whole = Expr::variable(table);
                *l.table = std::move(whole);
                gone.clear();
            }
        for (const Use& u : others) {
            const std::string note = u.at->note;
            *u.at = Expr::index(Expr::variable(table), Expr::number(double(place[u.var] + 1)));
            u.at->note = note;
            --uses_[size_t(u.var)];
            ++uses_[size_t(table)];
        }
        Block out;
        for (size_t i = 0, k = 0; i < block.size(); ++i) {
            if (i == starts[0]) {
                Stmt made;
                made.kind = Stmt::Kind::Define;
                made.args.emplace_back().op = Expr::Op::Table;
                made.args[0].text.clear();
                made.results.push_back(table);
                out.push_back(std::move(made));
            }
            const int round = roundOf[i];
            out.push_back(std::move(block[i]));
            if (round < 0 || size_t(round) != k)
                continue;
            const Stmt* next = i + 1 < block.size() ? &block[i + 1] : nullptr;
            if (next && next->kind == Stmt::Kind::Assign && next->target.op == Expr::Op::Field && next->target.kids[0].op == Expr::Op::Var && next->target.kids[0].var == master[k])
                continue;
            Stmt put;
            put.keep = true;
            put.target = Expr::code("table.insert");
            put.args = {Expr::variable(table), Expr::variable(master[k])};
            put.seq = out.back().seq;
            out.push_back(std::move(put));
            ++uses_[size_t(table)];
            ++uses_[size_t(master[k])];
            ++k;
        }
        block = std::move(out);
        return true;
    }

// leakd.fr
    using Path = std::vector<std::pair<Block*, size_t>>;

    std::map<int, int> namedBy_;

    void visit(Block& block, Path& path, std::vector<char>& entered, std::vector<char>& inside,
        const std::function<void(Expr&, const Path&, const std::vector<char>&)>& f) {
        if (path.size() > kMaxPath)
            return;
        for (size_t i = 0; i < block.size(); ++i) {
            path.emplace_back(&block, i);
            forEachExpr(block[i], [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    f(x, path, inside);
                    int body = -1;
                    if (x.op == Expr::Op::Function)
                        body = x.body;
                    else if (x.op == Expr::Op::Var)
                        if (auto it = namedBy_.find(x.var); it != namedBy_.end())
                            body = it->second;
                    if (body >= 0 && !entered[body]) {
                        entered[body] = 1;
                        inside[body] = 1;
                        visit(s_.bodies[body].block, path, entered, inside, f);
                        inside[body] = 0;
                    }
                });
            });
            for (Block& sub : block[i].blocks)
                visit(sub, path, entered, inside, f);
            path.pop_back();
        }
    }

    void walkTree(const std::function<void(Expr&, const Path&, const std::vector<char>&)>& f) {
        Path path;
        std::vector<char> entered(s_.bodies.size(), 0), inside(s_.bodies.size(), 0);
        visit(s_.bodies[0].block, path, entered, inside, f);
    }

    void eachLiteral(Block& block, const std::function<void(Expr&)>& f) {
        for (Stmt& st : block) {
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Expr::Op::Function && x.body >= 0)
                        f(x);
                });
            });
            for (Block& sub : st.blocks)
                eachLiteral(sub, f);
        }
    }

// by Prostone
    void countPlaces(std::vector<int>& refs, std::vector<char>& recursive, std::vector<char>& entered) {
        struct Step {
            int body = 0;
            std::vector<int> inner;
            size_t next = 0;
        };
        std::vector<char> inside(s_.bodies.size(), 0);
        std::vector<Step> steps;
        auto enter = [&](int body) {
            entered[size_t(body)] = inside[size_t(body)] = 1;
            Step step{body};
            eachLiteral(s_.bodies[size_t(body)].block, [&](Expr& e) { step.inner.push_back(e.body); });
            steps.push_back(std::move(step));
        };
        enter(0);
        while (!steps.empty()) {
            Step& step = steps.back();
            if (step.next == step.inner.size()) {
                inside[size_t(step.body)] = 0;
                steps.pop_back();
                continue;
            }
            const auto body = size_t(step.inner[step.next++]);
            ++refs[body];
            if (inside[body])
                recursive[body] = 1;
            if (!entered[body])
                enter(int(body));
        }
    }

    void nameFunctions() {
        std::vector<int> refs(s_.bodies.size(), 0);
        std::vector<char> recursive(s_.bodies.size(), 0), entered(s_.bodies.size(), 0);
        countPlaces(refs, recursive, entered);
        std::vector<int> named;
        for (size_t b = 1; b < s_.bodies.size(); ++b)
            if (refs[b] && (refs[b] > 1 || recursive[b] || !s_.bodies[b].counters.empty() || s_.bodies[b].keepName)) {
                s_.bodies[b].nameVar = s_.newVar(s_.bodies[b].hint);
                namedBy_[s_.bodies[b].nameVar] = int(b);
                named.push_back(int(b));
            }
        if (named.empty())
            return;
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            if (entered[b])
                eachLiteral(s_.bodies[b].block, [&](Expr& e) {
                    if (s_.bodies[size_t(e.body)].nameVar >= 0)
                        e = Expr::variable(s_.bodies[size_t(e.body)].nameVar);
                });
        std::map<int, Path> common;
        walkTree([&](Expr& e, const Path& path, const std::vector<char>& inside) {
            if (e.op != Expr::Op::Var)
                return;
            auto body = namedBy_.find(e.var);
            if (body == namedBy_.end() || inside[body->second])
                return;
            auto [it, first] = common.emplace(body->second, path);
            if (first)
                return;
            Path& shared = it->second;
            size_t k = 0;
            while (k < shared.size() && k < path.size() && shared[k].first == path[k].first) {
                if (shared[k].second != path[k].second) {
                    shared[k].second = std::min(shared[k].second, path[k].second);
                    ++k;
                    break;
                }
                ++k;
            }
            shared.resize(k);
        });
        for (int b : named)
            common.try_emplace(b, Path{{&s_.bodies[0].block, 0}});
        std::map<Block*, std::vector<std::pair<size_t, int>>> places;
        for (const auto& [body, path] : common)
            if (!path.empty())
                places[path.back().first].emplace_back(path.back().second, body);
        for (auto& [block, list] : places) {
            std::sort(list.rbegin(), list.rend());
            for (auto [index, b] : list) {
                Stmt def;
                def.kind = Stmt::Kind::Define;
                def.args.push_back(Expr::function(b));
                def.results.push_back(s_.bodies[b].nameVar);
                auto at = block->insert(block->begin() + index, std::move(def));
                for (auto list = s_.bodies[b].lists.rbegin(); list != s_.bodies[b].lists.rend(); ++list) {
                    Stmt values;
                    values.kind = Stmt::Kind::Define;
                    values.args.push_back(list->second);
                    values.results.push_back(list->first);
                    at = block->insert(at, std::move(values));
                }
                for (int counter : s_.bodies[b].counters) {
                    Stmt zero;
                    zero.kind = Stmt::Kind::Define;
                    zero.args.push_back(Expr::number(0));
                    zero.results.push_back(counter);
                    at = block->insert(at, std::move(zero));
                }
            }
        }
    }
};

// made by Prostone - leakd.fr
}

namespace {

void numbersThatTell(Script& script) {
    for (Body& body : script.bodies) {
        std::map<std::pair<int, std::string>, std::pair<std::set<std::string>, size_t>> seen;
        for (const auto& run : body.told)
            for (const Body::Told& t : run)
                if (t.kind == 'i') {
                    auto& [values, runs] = seen[{t.var, t.member}];
                    values.insert(t.value);
                    ++runs;
                }
        for (auto& run : body.told)
            for (Body::Told& t : run)
                if (t.kind == 'i')
                    if (const auto& [values, runs] = seen[{t.var, t.member}]; values.size() < 2 || values.size() > 4 || values.size() == runs)
                        t.kind = 'o', t.value.clear();
    }
}

class ChunkName {
public:
    explicit ChunkName(Script& script) : s_(script) {}
    void run() {
        for (Body& body : s_.bodies)
            each(body.block, [&](Expr& e) { count(e); });
        const auto most = std::max_element(times_.begin(), times_.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        if (most == times_.end())
            return;
        name_ = most->first;
        var_ = s_.newVar("chunkName");
        for (Body& body : s_.bodies)
            each(body.block, [&](Expr& e) { write(e); });
        Stmt define;
        define.kind = Stmt::Kind::Define;
        define.args.push_back(Expr::string(name_));
        define.results.push_back(var_);
        define.note = "this script in its errors";
        Block& main = s_.bodies[0].block;
        main.insert(main.begin(), std::move(define));
    }

private:
    Script& s_;
    std::map<std::string, size_t> times_;
    std::string name_;
    int var_ = -1;

// LeakD Env Logger
    template <class F>
    void each(Block& b, F&& f) {
        for (Stmt& st : b) {
            forEachExpr(st, [&](Expr& e) { each(e, f); });
            for (Block& sub : st.blocks)
                each(sub, f);
        }
    }
    template <class F>
    void each(Expr& e, F&& f) {
        for (Expr& k : e.kids)
            each(k, f);
        if (e.op == Expr::Op::String && e.text.size() <= 4096)
            f(e);
    }
    void count(const Expr& e) {
        for (size_t at = e.text.find('\xe2'); at != std::string::npos; at = e.text.find('\xe2', at + 3))
            if (const size_t length = ownChunk(std::string_view(e.text).substr(at))) {
                ++times_[e.text.substr(at, length)];
                at += length - 3;
            }
    }
    void write(Expr& e) {
        const size_t at = e.text.find(name_);
        if (at == std::string::npos)
            return;
        Expr rest = Expr::string(e.text.substr(at + name_.size()));
        write(rest);
        Expr made = Expr::of(Expr::Op::Concat, {Expr::string(e.text.substr(0, at)), Expr::variable(var_), std::move(rest)});
        made.note = std::move(e.note);
        made.partial = e.partial;
        made.unknown = e.unknown;
        e = std::move(made);
    }
};

}

void simplify(Script& script, bool brief) {
    if (brief) {
        whileHeld(script);
        keepInLists(script);
        Simplifier(script, brief).rollRuns();
    }
    if (brief) {
        dropSetAgain(script);
        joinChains(script);
    }
    numbersThatTell(script);
    if (brief)
        Simplifier(script, brief).relateRuns();
    tellByAnswers(script, brief);
    Simplifier(script, brief).run();
    const bool asked = brief && askOnce(script);
    if (brief && (leaveOutInert(script) || asked))
        Simplifier(script, brief).again();
    ChunkName(script).run();
}

// by LeakD
}
