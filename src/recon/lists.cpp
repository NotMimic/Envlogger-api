// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include <algorithm>
#include <optional>
#include <set>
#include <unordered_map>

namespace rbx::recon {
namespace {

using Op = Expr::Op;
using Kind = Stmt::Kind;

template <class F>
void walk(const Expr& e, F&& f) {
    f(e);
    for (const Expr& k : e.kids)
        walk(k, f);
}

class Lists {
public:
    explicit Lists(Script& s) : s_(s) {}

    void run() {
        for (size_t b = 1; b < s_.bodies.size(); ++b) {
            const Body& body = s_.bodies[b];
            if (!body.hook && !body.metamethod && body.invocations.size() >= kRuns)
                keep(int(b));
        }
    }

private:
    static constexpr size_t kRuns = 24, kMost = 64;

    struct Made {
        size_t run, at;
    };
    struct Plan {
        size_t place = 0;
        std::vector<std::vector<int>> gone;
        std::vector<std::vector<int>> kept;
        const Stmt* how = nullptr;
    };

// made by Prostone - leakd.fr
    Script& s_;
    std::vector<long> uses_;

    static bool simple(const Stmt& st) { return st.kind == Kind::Call && !st.protect && !st.detached && !st.suspended && st.blocks.empty() && st.frame.empty(); }

    static bool makes(const Stmt& st) { return simple(st) && st.results.size() == 1 && st.results[0] >= 0; }
    static bool sameMaker(const Stmt& a, const Stmt& b) {
        return a.method == b.method && sameExpr(a.target, b.target) && a.args.size() == b.args.size() &&
               std::equal(a.args.begin(), a.args.end(), b.args.begin(), [](const Expr& x, const Expr& y) { return sameExpr(x, y); });
    }

    template <class F>
    static void eachVar(const Stmt& st, F&& f) {
        forEachExpr(st, [&](const Expr& e) {
            walk(e, [&](const Expr& x) {
                if ((x.op == Op::Var || x.op == Op::Linear) && x.var >= 0)
                    f(x.var);
            });
        });
        for (const Block& sub : st.blocks)
            for (const Stmt& inner : sub)
                eachVar(inner, f);
    }

    long uses(int var) {
        if (uses_.empty()) {
            uses_.assign(s_.vars.size(), 0);
            for (const Body& body : s_.bodies)
                for (const Block& run : body.invocations)
                    for (const Stmt& st : run)
                        eachVar(st, [&](int v) { ++uses_[size_t(v)]; });
        }
        return size_t(var) < uses_.size() ? uses_[size_t(var)] : 0;
    }

    std::optional<Plan> plan(const std::vector<Block>& runs) {
        std::unordered_map<int, Made> made;
        for (size_t k = 0; k < runs.size(); ++k)
            for (size_t at = 0; at < runs[k].size(); ++at)
                if (makes(runs[k][at]) && !made.emplace(runs[k][at].results[0], Made{k, at}).second)
                    return std::nullopt;
        Plan p;
        p.gone.resize(runs.size());
        p.kept.resize(runs.size());
        const auto takes = [&](const Stmt& st, size_t k) {
            if (!simple(st) || st.method.empty() || !st.args.empty() || !st.results.empty() || st.target.op != Op::Var || (p.how && p.how->method != st.method))
                return false;
            const auto of = made.find(st.target.var);
            return of != made.end() && of->second.run + 1 == k;
        };
        std::set<size_t> sizes;
        std::vector<const Stmt*> makers;
        for (size_t k = 1; k < runs.size(); ++k) {
            size_t at = 0;
            while (at < runs[k].size() && !takes(runs[k][at], k))
                ++at;
            if (at == runs[k].size()) {
                sizes.insert(0);
                continue;
            }
            if (p.how && p.place != at)
                return std::nullopt;
            p.place = at;
            for (; at < runs[k].size() && takes(runs[k][at], k); ++at) {
                const Stmt& st = runs[k][at];
                p.how = &st;
                p.gone[k].push_back(st.target.var);
                const Made& of = made.at(st.target.var);
                const Stmt& maker = runs[of.run][of.at];
                if (std::none_of(makers.begin(), makers.end(), [&](const Stmt* m) { return sameMaker(*m, maker); }))
                    makers.push_back(&maker);
            }
            sizes.insert(p.gone[k].size());
            if (p.gone[k].size() > kMost || makers.size() > 8)
                return std::nullopt;
        }
        if (!p.how || sizes.size() < 2)
            return std::nullopt;
        std::unordered_map<int, long> own;
        for (size_t k = 0; k < runs.size(); ++k) {
            if (runs[k].size() < p.place)
                return std::nullopt;
            for (const Stmt& st : runs[k])
                if (makes(st) && std::any_of(makers.begin(), makers.end(), [&](const Stmt* m) { return sameMaker(*m, st); }))
                    p.kept[k].push_back(st.results[0]);
            if (k + 1 < runs.size() && p.kept[k] != p.gone[k + 1])
                return std::nullopt;
            own.clear();
            for (const Stmt& st : runs[k])
                eachVar(st, [&](int v) { ++own[v]; });
            for (int var : p.kept[k])
                if (own[var] + (k + 1 < runs.size()) != uses(var))
                    return std::nullopt;
        }
        return p;
    }

// LeakD Env Logger
    struct Place {
        Block* block = nullptr;
        size_t at = 0;
        int found = 0;
    };
    Place placeOf(int id) {
        Place place;
        for (Body& body : s_.bodies)
            for (Block& run : body.invocations)
                for (size_t at = 0; at < run.size(); ++at) {
                    bool here = false;
                    const auto look = [&](const Stmt& st) {
                        forEachExpr(st, [&](const Expr& e) { walk(e, [&](const Expr& x) { here = here || (x.op == Op::Function && x.body == id); }); });
                    };
                    look(run[at]);
                    for (const Block& sub : run[at].blocks)
                        for (const Stmt& inner : sub)
                            look(inner);
                    if (here)
                        place = {&run, at, place.found + 1};
                }
        return place;
    }

    static Stmt tableCall(const char* name, std::vector<Expr> args) {
        Stmt st;
        st.target = Expr::field(Expr::code("table"), name);
        st.args = std::move(args);
        return st;
    }

    void keep(int id) {
        std::vector<Block>& runs = s_.bodies[size_t(id)].invocations;
        const std::optional<Plan> p = plan(runs);
        if (!p)
            return;
        const Place place = placeOf(id);
        if (place.found != 1)
            return;
        std::set<std::string> hints;
        for (const std::vector<int>& vars : p->kept)
            for (int var : vars)
                hints.insert(s_.vars[size_t(var)].hint);
        const std::string one = hints.size() == 1 ? *hints.begin() : "drawing";
        const int list = s_.newVar(one + (one.ends_with("s") || one.ends_with("x") ? "es" : "s"));
        const Stmt how = *p->how;
        for (size_t k = 0; k < runs.size(); ++k) {
            Block out;
            out.reserve(runs[k].size() + p->kept[k].size() + 2);
            std::vector<size_t> last(p->kept[k].size(), 0);
            for (size_t at = 0; at < runs[k].size(); ++at) {
                const auto note = [&](int v) {
                    if (const auto it = std::find(p->kept[k].begin(), p->kept[k].end(), v); it != p->kept[k].end())
                        last[size_t(it - p->kept[k].begin())] = at;
                };
                eachVar(runs[k][at], note);
                if (makes(runs[k][at]))
                    note(runs[k][at].results[0]);
            }
            for (size_t at = 0; at <= runs[k].size(); ++at) {
                if (at == p->place) {
                    Stmt loop;
                    loop.kind = Kind::Loop;
                    loop.loop = Stmt::LoopKind::Each;
                    loop.var = s_.newVar(one, false);
                    loop.args = {Expr::variable(list)};
                    Stmt away = how;
                    away.target = Expr::variable(loop.var);
                    loop.blocks = {Block{std::move(away)}};
                    out.push_back(std::move(loop));
                    out.push_back(tableCall("clear", {Expr::variable(list)}));
                    at += p->gone[k].size();
                }
                if (at >= runs[k].size())
                    break;
                out.push_back(std::move(runs[k][at]));
                for (size_t i = 0; i < last.size(); ++i)
                    if (last[i] == at)
                        out.push_back(tableCall("insert", {Expr::variable(list), Expr::variable(p->kept[k][i])}));
            }
            runs[k] = std::move(out);
        }
        Stmt first;
        first.kind = Kind::Define;
        first.args.emplace_back().op = Op::Table;
        first.results = {list};
        place.block->insert(place.block->begin() + std::ptrdiff_t(place.at), std::move(first));
        uses_.clear();
    }
};

// by LeakD
}

void keepInLists(Script& script) { Lists(script).run(); }

}
