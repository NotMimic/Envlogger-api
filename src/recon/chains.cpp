// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace rbx::recon {
namespace {

using Op = Expr::Op;
using Kind = Stmt::Kind;

class Chains {
public:
    explicit Chains(Script& s) : s_(s) {}

    void run() {
        look();
        pages();
        for (size_t b = 1; b < s_.bodies.size(); ++b)
            if (at_[b].places == 1 && !joined_[b])
                join(int(b));
        size_t left = kMostSteady;
        for (size_t b = 1; b < s_.bodies.size() && left; ++b)
            if (plain(b) && s_.bodies[b].invocations.size() > 1)
                left -= steady(int(b));
        look();
        count();
        for (size_t b = 1; b < s_.bodies.size(); ++b)
            if (plain(b) && s_.bodies[b].invocations.size() > 1)
                oneRun(int(b));
        if (!same_.empty())
            for (Body& body : s_.bodies)
                for (Block& run : body.invocations)
                    rewrite(run, same_, {}, 0);
    }

private:
    static constexpr size_t kMostSteady = 64;
    static constexpr size_t kPage = 8;
    static constexpr size_t kMostSteps = 2'000'000;

// by LeakD
    Script& s_;
    struct Place {
        int places = 0;
        int body = -1;
        std::string how;
    };
    std::vector<Place> at_;
    std::vector<std::vector<int>> inner_;
    std::vector<std::set<std::string>> shapes_;
    std::vector<size_t> longest_;
    std::vector<char> joined_;

    struct At {
        int body = 0;
        size_t place = 0;
    };
    static constexpr uint32_t kReads = 1, kMakes = 2;
    bool indexed_ = false;
    std::vector<At> runs_;
    std::vector<std::vector<int>> ids_;
    std::vector<std::vector<uint32_t>> met_;
    std::vector<std::vector<int>> holders_;
    std::unordered_map<int, std::vector<int>> above_;
    std::unordered_map<int, int> makers_;

    template <class E, class F>
    static void walk(E& e, F&& f) {
        f(e);
        for (auto& k : e.kids)
            walk(k, f);
    }
    template <class B, class F>
    static void eachStmt(B& block, F&& f) {
        for (auto& st : block) {
            f(st);
            for (auto& sub : st.blocks)
                eachStmt(sub, f);
        }
    }

    static bool literal(const std::string& s) { return s == "true" || s == "false" || s == "nil" || s.starts_with("Enum."); }

    static void shape(const Expr& e, std::string& out) {
        out += char('A' + int(e.op));
        if (e.op == Op::Code)
            out += literal(e.text) ? "." : e.text;
        else if (e.op == Op::Field || e.op == Op::Construct)
            out += e.text;
        out += '(';
        for (const Expr& k : e.kids)
            shape(k, out);
        out += ')';
    }

// Discord: prostone_hel - leakd.fr
    static void shape(const Stmt& st, std::string& out) {
        out += char('a' + int(st.kind));
        out += st.method + '\1';
        shape(st.target, out);
        for (const Expr& a : st.args)
            shape(a, out);
        out += std::to_string(st.results.size()) + (st.protect ? "p" : "");
        for (const Block& sub : st.blocks) {
            out += '{';
            for (const Stmt& inner : sub)
                shape(inner, out);
            out += '}';
        }
    }

    void index() {
        if (std::exchange(indexed_, true))
            return;
        ids_.assign(s_.bodies.size(), {});
        holders_.assign(s_.bodies.size(), {});
        met_.assign(s_.vars.size(), {});
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            for (size_t k = 0; k < s_.bodies[b].invocations.size(); ++k) {
                const int id = int(runs_.size());
                runs_.push_back({int(b), k});
                ids_[b].push_back(id);
                const auto meet = [&](int var, uint32_t how) {
                    if (var < 0)
                        return;
                    if (size_t(var) >= met_.size())
                        met_.resize(size_t(var) + 1);
                    auto& all = met_[size_t(var)];
                    if (!all.empty() && all.back() / 4 == uint32_t(id))
                        all.back() |= how;
                    else
                        all.push_back(uint32_t(id) * 4 + how);
                };
                eachStmt(s_.bodies[b].invocations[k], [&](const Stmt& st) {
                    for (int r : st.results)
                        meet(r, kMakes);
                    meet(st.var, 0);
                    forEachExpr(st, [&](const Expr& e) {
                        walk(e, [&](const Expr& x) {
                            if (x.op == Op::Var || x.op == Op::Linear)
                                meet(x.var, kReads);
                            else if (x.op == Op::Function && x.body > 0 && (holders_[size_t(x.body)].empty() || holders_[size_t(x.body)].back() != id))
                                holders_[size_t(x.body)].push_back(id);
                        });
                    });
                });
            }
    }
    const std::vector<uint32_t>& met(int var) const {
        static const std::vector<uint32_t> none;
        return var < 0 || size_t(var) >= met_.size() ? none : met_[size_t(var)];
    }
    Block& block(int id) { return s_.bodies[size_t(runs_[size_t(id)].body)].invocations[runs_[size_t(id)].place]; }
    const Block& block(int id) const { return s_.bodies[size_t(runs_[size_t(id)].body)].invocations[runs_[size_t(id)].place]; }
    int maker(int var) {
        const auto [it, fresh] = makers_.try_emplace(var, -1);
        int& body = it->second;
        if (!fresh)
            return body;
        for (const uint32_t m : met(var))
            if (const int b = runs_[m / 4].body; (m & kMakes) && (body < 0 || b < body))
                body = b;
        return body;
    }
    std::vector<int> runsOf(const std::set<int>& vars, const std::set<int>& functions) const {
        std::set<int> all;
        for (int var : vars)
            for (const uint32_t m : met(var))
                all.insert(int(m / 4));
        for (int f : functions)
            all.insert(holders_[size_t(f)].begin(), holders_[size_t(f)].end());
        std::vector<int> out(all.begin(), all.end());
        std::sort(out.begin(), out.end(), [&](int a, int b) { return std::pair(runs_[size_t(a)].body, runs_[size_t(a)].place) < std::pair(runs_[size_t(b)].body, runs_[size_t(b)].place); });
        return out;
    }

// by LeakD - leakd.fr
    bool plain(size_t b) const {
        const Body& body = s_.bodies[b];
        return !body.hook && !body.metamethod && !body.stacked && !body.elsewhere && body.cases.empty();
    }

    void look() {
        const size_t n = s_.bodies.size();
        at_.assign(n, {});
        inner_.assign(n, {});
        shapes_.assign(n, {});
        longest_.assign(n, 0);
        joined_.assign(n, 0);
        for (size_t b = 0; b < n; ++b)
            for (const Block& run : s_.bodies[b].invocations) {
                std::map<std::string, int> taken;
                eachStmt(run, [&](const Stmt& st) {
                    auto see = [&](const Expr& e) {
                        walk(e, [&](const Expr& x) {
                            if (x.op != Op::Function || x.body <= 0)
                                return;
                            std::string how = st.method + '\1' + (st.target.op == Op::Field || st.target.op == Op::Code ? st.target.text : std::string());
                            how += '\1' + std::to_string(taken[how]++);
                            Place& p = at_[size_t(x.body)];
                            ++p.places;
                            p.body = int(b);
                            p.how = std::move(how);
                            inner_[b].push_back(x.body);
                        });
                    };
                    see(st.target);
                    for (const Expr& a : st.args)
                        see(a);
                    for (const Expr& r : st.frame)
                        see(r);
                });
                if (b && !run.empty()) {
                    std::string out;
                    for (const Stmt& st : run)
                        shape(st, out);
                    shapes_[b].insert(std::move(out));
                    longest_[b] = std::max(longest_[b], run.size());
                }
            }
    }

// leakd.fr
    bool copyOf(int inner, int outer) const {
        const auto i = size_t(inner), o = size_t(outer);
        return at_[i].places == 1 && plain(i) && at_[i].how == at_[o].how && s_.bodies[i].hint == s_.bodies[o].hint &&
               std::any_of(shapes_[i].begin(), shapes_[i].end(), [&](const std::string& s) { return shapes_[o].count(s) != 0; });
    }

    void join(int first) {
        if (!plain(size_t(first)) || shapes_[size_t(first)].empty())
            return;
        std::vector<int> all{first};
        for (size_t k = 0; k < all.size(); ++k)
            for (int inner : inner_[size_t(all[k])])
                if (copyOf(inner, all[k]))
                    all.push_back(inner);
        if (all.size() < 2 || (all.size() < 3 && longest_[size_t(first)] < 5))
            return;
        const size_t ran = all.size();
        for (size_t k = 0; k < ran; ++k)
            for (int inner : inner_[size_t(all[k])])
                if (at_[size_t(inner)].places == 1 && plain(size_t(inner)) && shapes_[size_t(inner)].empty() && at_[size_t(inner)].how == at_[size_t(first)].how)
                    all.push_back(inner);
        index();
        std::map<int, int> to;
        if (!carried(all, ran, true, to) && (to.clear(), !carried(all, ran, false, to)))
            return;
        move(to);
        one(all, std::move(to));
    }

    void one(const std::vector<int>& all, std::map<int, int> to) {
        index();
        known_ = false;
        const int first = all[0];
        Body& one = s_.bodies[size_t(first)];
        for (int b : all)
            for (size_t i = one.params.size(); i < s_.bodies[size_t(b)].params.size(); ++i)
                one.params.push_back(s_.bodies[size_t(b)].params[i]);
        for (int b : all)
            for (size_t i = 0; i < s_.bodies[size_t(b)].params.size(); ++i)
                if (const int p = s_.bodies[size_t(b)].params[i]; p != one.params[i])
                    to[p] = one.params[i];
        const std::set<int> copies(all.begin() + 1, all.end());
        rename(to, copies, first);
        gather(all, to);
        for (Body& body : s_.bodies)
            if (copies.count(body.parent))
                body.parent = first;
        for (int b : all)
            joined_[size_t(b)] = 1;
    }

// by Prostone
    void rename(const std::map<int, int>& to, const std::set<int>& copies, int first) {
        makers_.clear();
        std::set<int> vars;
        for (auto [var, name] : to)
            vars.insert(var);
        for (int id : runsOf(vars, copies))
            rewrite(block(id), to, copies, first);
        std::map<int, std::vector<uint32_t>> more;
        for (auto [var, name] : to)
            if (var != name && var >= 0 && size_t(var) < met_.size()) {
                auto& all = more[name];
                all.insert(all.end(), met_[size_t(var)].begin(), met_[size_t(var)].end());
                met_[size_t(var)].clear();
            }
        for (auto& [name, all] : more) {
            if (name < 0)
                continue;
            if (size_t(name) >= met_.size())
                met_.resize(size_t(name) + 1);
            auto& now = met_[size_t(name)];
            now.insert(now.end(), all.begin(), all.end());
            std::sort(now.begin(), now.end());
            size_t n = 0;
            for (const uint32_t m : now)
                if (n && now[n - 1] / 4 == m / 4)
                    now[n - 1] |= m;
                else
                    now[n++] = m;
            now.resize(n);
        }
        if (copies.empty())
            return;
        auto& holders = holders_[size_t(first)];
        for (int c : copies)
            if (c != first) {
                holders.insert(holders.end(), holders_[size_t(c)].begin(), holders_[size_t(c)].end());
                holders_[size_t(c)].clear();
            }
        std::sort(holders.begin(), holders.end());
        holders.erase(std::unique(holders.begin(), holders.end()), holders.end());
        above_.clear();
    }

    static void rewrite(Block& run, const std::map<int, int>& to, const std::set<int>& copies, int first) {
        auto put = [&](int& var) {
            if (auto it = to.find(var); it != to.end())
                var = it->second;
        };
        eachStmt(run, [&](Stmt& st) {
            for (int& r : st.results)
                put(r);
            put(st.var);
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Op::Var || x.op == Op::Linear)
                        put(x.var);
                    else if (x.op == Op::Function && copies.count(x.body))
                        x.body = first;
                });
            });
        });
    }

// made by Prostone - leakd.fr
    void gather(const std::vector<int>& all, const std::map<int, int>& to) {
        struct Run {
            uint64_t seq = 0;
            Block block;
            std::map<int, double> numbers;
            std::vector<Body::Given> given;
            std::vector<Body::Told> told;
            char synthetic = 0, game = 0;
            int caller = -1, passed = 0, id = 0;
        };
        auto name = [&](int var) {
            auto it = to.find(var);
            return it == to.end() ? var : it->second;
        };
        std::vector<Run> runs;
        Body& one = s_.bodies[size_t(all[0])];
        bool game = false, callers = false, passed = false;
        for (int b : all) {
            Body& body = s_.bodies[size_t(b)];
            game = game || !body.game.empty();
            callers = callers || !body.callers.empty();
            passed = passed || !body.passed.empty();
            uint64_t last = runs.empty() || b == all[0] ? 0 : runs.back().seq;
            for (size_t i = 0; i < body.invocations.size(); ++i) {
                Run run;
                run.block = std::move(body.invocations[i]);
                for (const Stmt& st : run.block)
                    if (st.seq) {
                        last = st.seq;
                        break;
                    }
                run.seq = last;
                if (i < body.numbers.size())
                    for (auto [var, value] : body.numbers[i])
                        run.numbers[name(var)] = value;
                if (i < body.given.size())
                    run.given = std::move(body.given[i]);
                if (i < body.told.size()) {
                    run.told = std::move(body.told[i]);
                    for (Body::Told& t : run.told)
                        t.var = name(t.var);
                }
                run.synthetic = i < body.synthetic.size() ? body.synthetic[i] : char(0);
                run.game = i < body.game.size() ? body.game[i] : char(0);
                run.caller = i < body.callers.size() ? body.callers[i] : -1;
                run.passed = i < body.passed.size() ? body.passed[i] : 0;
                run.id = ids_[size_t(b)][i];
                runs.push_back(std::move(run));
            }
            one.vararg = one.vararg || body.vararg;
            one.executed = one.executed || body.executed;
            one.spawned = one.spawned || body.spawned;
            one.observed = one.observed || body.observed;
            one.explored = one.explored || body.explored;
            if (b != all[0]) {
                if (body.executed && body.lead.empty())
                    one.lead.clear();
                body.invocations.clear();
                body.numbers.clear();
                body.given.clear();
                body.told.clear();
                body.synthetic.clear();
            }
            ids_[size_t(b)].clear();
        }
        std::stable_sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.seq < b.seq; });
        one.invocations.clear();
        one.numbers.clear();
        one.given.clear();
        one.told.clear();
        one.synthetic.clear();
        one.game.clear();
        one.callers.clear();
        one.passed.clear();
        for (Run& run : runs) {
            runs_[size_t(run.id)] = {all[0], one.invocations.size()};
            ids_[size_t(all[0])].push_back(run.id);
            one.invocations.push_back(std::move(run.block));
            one.numbers.push_back(std::move(run.numbers));
            one.given.push_back(std::move(run.given));
            one.told.push_back(std::move(run.told));
            one.synthetic.push_back(run.synthetic);
            if (game)
                one.game.push_back(run.game);
            if (callers)
                one.callers.push_back(run.caller);
            if (passed)
                one.passed.push_back(run.passed);
        }
    }

// LeakD Env Logger
    bool carried(const std::vector<int>& all, size_t ran, bool others, std::map<int, int>& to) {
        for (size_t k = 1; k < ran; ++k) {
            const int inner = all[k], outer = at_[size_t(inner)].body;
            for (const Block& run : s_.bodies[size_t(inner)].invocations)
                for (const Block& before : s_.bodies[size_t(outer)].invocations)
                    for (size_t i = 0; i < std::min(run.size(), before.size()); ++i) {
                        std::string x, y;
                        shape(before[i], x);
                        shape(run[i], y);
                        if (x != y)
                            break;
                        std::vector<int> was, is;
                        variables(before[i], was);
                        variables(run[i], is);
                        for (size_t v = 0; v < std::min(was.size(), is.size()); ++v) {
                            if (was[v] == is[v])
                                continue;
                            const int made = maker(is[v]), old = maker(was[v]);
                            if (made < 0 || old < 0 || made != outer || old != at_[size_t(outer)].body)
                                continue;
                            const auto first = to.find(was[v]);
                            const int name = first == to.end() ? was[v] : first->second;
                            if (is[v] != name && to.emplace(is[v], name).first->second != name)
                                return false;
                        }
                    }
        }
        if (others)
            left(all, ran, to);
        return latest(to);
    }

    bool steady(int b) {
        std::vector<const Block*> runs;
        for (const Block& run : s_.bodies[size_t(b)].invocations)
            if (!run.empty())
                runs.push_back(&run);
        if (runs.size() < 2)
            return false;
        index();
        std::map<int, size_t> madeIn;
        for (size_t k = 0; k < runs.size(); ++k)
            eachStmt(*runs[k], [&](const Stmt& st) {
                for (int r : st.results)
                    if (r >= 0)
                        madeIn.emplace(r, k);
            });
        bool whole = true;
        for (const auto [any, others] : {std::pair(true, true), std::pair(false, true), std::pair(false, false)}) {
            std::map<int, int> to;
            std::set<int> named;
            for (size_t k = 1; k < runs.size(); ++k)
                alike(*runs[k - 1], *runs[k], [&](const Stmt& before, const Stmt& now) {
                    std::vector<int> was, is;
                    variables(before, was);
                    variables(now, is);
                    for (size_t v = 0; v < std::min(was.size(), is.size()); ++v) {
                        const auto made = madeIn.find(is[v]), old = madeIn.find(was[v]);
                        if (was[v] == is[v] || was[v] < 0 || is[v] < 0 || (made != madeIn.end() && made->second == k) || (old != madeIn.end() && old->second == k - 1))
                            continue;
                        if (!any && (made == madeIn.end() || made->second != k - 1 || (k == 1 ? old != madeIn.end() : old == madeIn.end() || old->second != k - 2)))
                            continue;
                        if (!s_.vars[size_t(was[v])].local || !s_.vars[size_t(is[v])].local)
                            continue;
                        const auto first = to.find(was[v]);
                        const int name = first == to.end() ? was[v] : first->second;
                        if (is[v] != name && !named.count(is[v])) {
                            to.emplace(is[v], name);
                            named.insert(name);
                        }
                    }
                });
            if (others)
                left({b}, 1, to);
            if (to.empty())
                return !whole && last(b);
            if (!latest(to)) {
                whole = false;
                continue;
            }
            move(to);
            known_ = false;
            rename(to, {}, 0);
            if (!whole)
                last(b);
            return true;
        }
        return last(b);
    }

// by LeakD
    void pages() {
        const auto taken = [&](size_t b) { return s_.bodies[b].hint + '\1' + at_[b].how.substr(0, at_[b].how.rfind('\1')); };
        const auto draws = [&](size_t b) { return plain(b) && at_[b].places == 1 && longest_[b] >= kPage; };
        std::map<std::string, std::vector<int>> kinds;
        for (size_t b = 1; b < s_.bodies.size(); ++b)
            if (draws(b))
                for (const std::string& shape : shapes_[b])
                    kinds[taken(b) + '\1' + shape].push_back(int(b));
        size_t left = kMostSteady;
        std::set<int> drawn;
        for (const auto& [does, those] : kinds) {
            if (those.size() < 2 || !left)
                continue;
            std::vector<Block*> runs;
            const std::string_view shaped = std::string_view(does).substr(taken(size_t(those[0])).size() + 1);
            for (int b : those)
                for (Block& run : s_.bodies[size_t(b)].invocations) {
                    std::string out;
                    for (const Stmt& st : run)
                        shape(st, out);
                    if (out == shaped)
                        runs.push_back(&run);
                }
            --left;
            if (last(runs))
                drawn.insert(those.begin(), those.end());
        }
        if (drawn.empty())
            return;
        look();
        std::map<std::string, int> first;
        std::map<int, int> with;
        const std::function<int(int)> root = [&](int b) {
            const auto it = with.try_emplace(b, b).first;
            return it->second == b ? b : it->second = root(it->second);
        };
        for (int b : drawn)
            for (const Block& run : s_.bodies[size_t(b)].invocations)
                if (run.size() >= kPage) {
                    const auto [it, fresh] = first.emplace(taken(size_t(b)) + '\1' + words(s_.bodies[size_t(b)], run), b);
                    if (!fresh && root(b) != root(it->second))
                        with[std::max(root(b), root(it->second))] = std::min(root(b), root(it->second));
                }
        std::map<int, std::vector<int>> groups;
        for (const auto& [b, up] : std::map<int, int>(with))
            groups[root(b)].push_back(b);
        bool joined = false;
        for (const auto& [head, those] : groups)
            if (those.size() > 1)
                one(those, {}), joined = true;
        if (joined)
            look();
    }

// Discord: prostone_hel - leakd.fr
    std::map<int, int> same_;
    std::vector<long> total_;

    void count() {
        total_.assign(s_.vars.size(), 0);
        for (const Body& body : s_.bodies)
            for (const Block& run : body.invocations)
                occurrences(run, total_);
    }
    static void occurrences(const Block& run, std::vector<long>& out) {
        eachStmt(run, [&](const Stmt& st) {
            forEachExpr(st, [&](const Expr& e) {
                walk(e, [&](const Expr& x) {
                    if (x.var >= 0)
                        ++out[size_t(x.var)];
                });
            });
        });
    }

    struct Parts {
        std::vector<int> own;
        std::vector<Expr*> literals;
        std::vector<Stmt*> all;
    };
    static Parts partsOf(Block& run) {
        Parts out;
        std::set<int> seen;
        eachStmt(run, [&](Stmt& st) {
            out.all.push_back(&st);
            forEachExpr(st, [&](Expr& e) {
                walk(e, [&](Expr& x) {
                    if (x.op == Op::Function && x.body > 0)
                        out.literals.push_back(&x);
                });
            });
            for (int r : st.results)
                if (r >= 0 && seen.insert(r).second)
                    out.own.push_back(r);
        });
        return out;
    }

    void oneRun(int b) {
        Body& body = s_.bodies[size_t(b)];
        std::vector<Block>& runs = body.invocations;
        const std::string does = words(body, runs[0], &same_);
        if (runs[0].empty() || std::any_of(runs.begin() + 1, runs.end(), [&](const Block& run) { return run.empty() || words(body, run, &same_) != does; }))
            return;
        const Parts first = partsOf(runs[0]);
        if (first.literals.empty() || held(b, runs[0], first))
            return;
        std::map<int, int> to = same_;
        std::vector<int> chosen;
        for (const Expr* e : first.literals)
            chosen.push_back(e->body);
        for (size_t k = 1; k < runs.size(); ++k) {
            const Parts other = partsOf(runs[k]);
            if (other.own.size() != first.own.size() || other.literals.size() != chosen.size() || held(b, runs[k], other))
                return;
            for (size_t v = 0; v < first.own.size(); ++v)
                if (other.own[v] != first.own[v])
                    to[other.own[v]] = first.own[v];
            for (size_t f = 0; f < chosen.size(); ++f) {
                const int x = chosen[f], y = other.literals[f]->body;
                if (begins(y, x, to, 0))
                    continue;
                if (!begins(x, y, to, 0))
                    return;
                chosen[f] = y;
            }
        }
        for (size_t k = 0; k < runs.size(); ++k) {
            const Parts other = partsOf(runs[k]);
            for (size_t f = 0; f < chosen.size(); ++f) {
                Body& one = s_.bodies[size_t(chosen[f])];
                const Body& was = s_.bodies[size_t(other.literals[f]->body)];
                one.executed = one.executed || was.executed;
                one.spawned = one.spawned || was.spawned;
                one.observed = one.observed || was.observed;
                one.explored = one.explored || was.explored;
            }
            for (size_t i = 0; k && i < std::min(first.all.size(), other.all.size()); ++i) {
                if (first.all[i]->lead.empty())
                    first.all[i]->lead = other.all[i]->lead;
                if (first.all[i]->note.empty())
                    first.all[i]->note = other.all[i]->note;
            }
        }
        for (size_t f = 0; f < chosen.size(); ++f)
            first.literals[f]->body = chosen[f];
        same_ = std::move(to);
        const auto one = [](auto& list) {
            if (list.size() > 1)
                list.erase(list.begin() + 1, list.end());
        };
        one(runs);
        one(body.numbers);
        one(body.given);
        one(body.told);
        one(body.synthetic);
        one(body.game);
        one(body.callers);
        one(body.passed);
    }

// by LeakD - leakd.fr
    bool held(int b, const Block& run, const Parts& parts) {
        std::vector<long> here(s_.vars.size(), 0);
        occurrences(run, here);
        std::set<int> seen{b};
        std::vector<int> those;
        for (const Expr* e : parts.literals)
            those.push_back(e->body);
        while (!those.empty()) {
            const int f = those.back();
            those.pop_back();
            if (!seen.insert(f).second)
                continue;
            for (const Block& inner : s_.bodies[size_t(f)].invocations) {
                occurrences(inner, here);
                eachStmt(inner, [&](const Stmt& st) {
                    forEachExpr(st, [&](const Expr& e) {
                        walk(e, [&](const Expr& x) {
                            if (x.op == Op::Function && x.body > 0)
                                those.push_back(x.body);
                        });
                    });
                });
            }
        }
        return std::any_of(parts.own.begin(), parts.own.end(), [&](int v) { return !s_.vars[size_t(v)].moves && here[size_t(v)] != total_[size_t(v)]; });
    }

    bool begins(int a, int b, const std::map<int, int>& to, size_t deep) {
        if (a == b)
            return true;
        Body &x = s_.bodies[size_t(a)], &y = s_.bodies[size_t(b)];
        if (deep > 8 || at_[size_t(a)].places != 1 || !plain(size_t(a)) || !plain(size_t(b)) || x.hint != y.hint || x.params.size() > y.params.size())
            return false;
        std::vector<Block*> did, does;
        for (Block& run : x.invocations)
            did.push_back(&run);
        for (Block& run : y.invocations)
            does.push_back(&run);
        if (did.size() > does.size())
            return false;
        for (size_t i = 0; i < did.size(); ++i) {
            if (words(x, *did[i], &to) != words(y, *does[i], &to))
                return false;
            const Parts was = partsOf(*did[i]), is = partsOf(*does[i]);
            if (was.own.size() != is.own.size() || was.literals.size() != is.literals.size())
                return false;
            if (was.literals.empty())
                continue;
            std::map<int, int> more = to;
            for (size_t v = 0; v < was.own.size(); ++v)
                more.emplace(was.own[v], is.own[v]);
            for (size_t f = 0; f < was.literals.size(); ++f)
                if (!begins(was.literals[f]->body, is.literals[f]->body, more, deep + 1))
                    return false;
        }
        return true;
    }

// leakd.fr
    static std::string words(const Body& body, const Block& run, const std::map<int, int>* to = nullptr) {
        std::map<int, int> own;
        for (int p : body.params)
            own.emplace(p, int(own.size()));
        std::string out;
        const auto name = [&](int var) {
            const auto it = own.find(var);
            if (const auto other = to ? to->find(var) : std::map<int, int>::const_iterator(); to && it == own.end() && other != to->end())
                var = other->second;
            out += it == own.end() ? "v" + std::to_string(var) : "o" + std::to_string(it->second);
        };
        const std::function<void(const Expr&)> say = [&](const Expr& e) {
            out += char('A' + int(e.op));
            if (e.op == Op::Var || e.op == Op::Linear)
                name(e.var);
            if (e.op == Op::Number || e.op == Op::Linear)
                out += numberText(e.num) + "+" + numberText(e.add);
            out += e.text + '\1' + e.note.str() + '(';
            for (const Expr& k : e.kids)
                say(k);
            out += ')';
        };
        eachStmt(run, [&](const Stmt& st) {
            out += char('a' + int(st.kind)) + st.method + '\1' + std::to_string(st.blocks.size()) + (st.protect ? "p" : "") + (st.detached ? "d" : "") + (st.suspended ? "s" : "");
            forEachExpr(st, say);
            for (int r : st.results) {
                own.emplace(r, int(own.size()));
                name(r);
            }
            if (st.var >= 0)
                name(st.var);
        });
        return out;
    }

    struct Made {
        int body = 0;
        size_t run = 0, at = 0, result = 0;
        Block* block = nullptr;
        uint64_t seq = 0;
        bool top = false;
    };
    struct Spot {
        Expr* read;
        int var;
    };

// by Prostone
    bool last(int b) {
        std::vector<Block*> runs;
        for (Block& run : s_.bodies[size_t(b)].invocations)
            if (!run.empty())
                runs.push_back(&run);
        return last(runs);
    }

    bool last(const std::vector<Block*>& runs) {
        std::map<int, size_t> own;
        for (size_t k = 0; k < runs.size(); ++k)
            eachStmt(*runs[k], [&](const Stmt& st) {
                for (int r : st.results)
                    own.emplace(r, k);
            });
        std::map<int, int> with;
        const std::function<int(int)> root = [&](int v) {
            const auto it = with.try_emplace(v, v).first;
            return it->second == v ? v : it->second = root(it->second);
        };
        std::set<std::pair<std::string, size_t>> places;
        std::vector<std::pair<int, uint64_t>> reads;
        for (size_t k = 1; k < runs.size(); ++k) {
            uint64_t then = 0, when = 0;
            alike(*runs[k - 1], *runs[k], [&](const Stmt& before, const Stmt& now) {
                then = std::max(then, before.seq);
                when = std::max(when, now.seq);
                std::vector<int> was, is;
                variables(before, was);
                variables(now, is);
                for (size_t v = 0; v < std::min(was.size(), is.size()); ++v) {
                    if (was[v] == is[v] || was[v] < 0 || is[v] < 0 || !s_.vars[size_t(was[v])].local || !s_.vars[size_t(is[v])].local)
                        continue;
                    const auto made = own.find(is[v]), old = own.find(was[v]);
                    if ((made != own.end() && made->second == k) || (old != own.end() && old->second == k - 1))
                        continue;
                    with[root(is[v])] = root(was[v]);
                    std::string does;
                    shape(now, does);
                    places.emplace(std::move(does), v);
                    reads.emplace_back(was[v], then);
                    reads.emplace_back(is[v], when);
                }
            });
        }
        if (places.empty())
            return false;
        std::map<int, std::vector<int>> groups;
        for (const auto& [v, up] : std::map<int, int>(with))
            groups[root(v)].push_back(v);
        whenMade();
        std::map<int, std::map<uint64_t, int>> order;
        for (const auto& [v, up] : with)
            order[root(v)].emplace(made_[size_t(v)].seq, v);
        std::set<int> older;
        for (const auto& [v, now] : reads) {
            const auto& those = order[root(v)];
            const auto next = those.upper_bound(now);
            if (next == those.begin() || std::prev(next)->second != v)
                older.insert(root(v));
        }
        bool any = false;
        for (const auto& [first, those] : groups)
            if (those.size() > 1 && !older.count(first))
                any = lastOf(runs, those, places) || any;
        return any;
    }

// made by Prostone - leakd.fr
    void forget() {
        indexed_ = false;
        runs_.clear();
        makers_.clear();
        above_.clear();
    }

    std::vector<Made> made_;
    bool known_ = false;

    void whenMade() {
        if (std::exchange(known_, true))
            return;
        made_.assign(s_.vars.size(), {});
        std::vector<char> given(s_.vars.size(), 0);
        for (size_t m = 0; m < s_.bodies.size(); ++m)
            for (size_t j = 0; j < s_.bodies[m].invocations.size(); ++j) {
                uint64_t now = 0;
                const std::function<void(Block&, bool)> go = [&](Block& block, bool top) {
                    for (size_t i = 0; i < block.size(); ++i) {
                        now = std::max(now, block[i].seq);
                        for (size_t r = 0; r < block[i].results.size(); ++r)
                            if (const int v = block[i].results[r]; v >= 0)
                                made_[size_t(v)] = std::exchange(given[size_t(v)], 1) ? Made{} : Made{int(m), j, i, r, &block, now, top};
                        for (Block& sub : block[i].blocks)
                            go(sub, false);
                    }
                };
                go(s_.bodies[m].invocations[j], true);
            }
    }

    bool lastOf(const std::vector<Block*>& runs, const std::vector<int>& those, const std::set<std::pair<std::string, size_t>>& places) {
        whenMade();
        std::map<int, Made> made;
        std::set<int> wanted(those.begin(), those.end());
        const auto find = [&] {
            made.clear();
            for (int v : wanted)
                if (size_t(v) < made_.size() && made_[size_t(v)].block && made_[size_t(v)].seq)
                    made.emplace(v, made_[size_t(v)]);
            return made.size() == wanted.size();
        };
        if (!find())
            return false;
        std::set<int> more = wanted;
        for (const auto& [v, one] : made) {
            if (!one.top || !one.body)
                continue;
            const auto there = [&](const Block& run) {
                size_t i = 0;
                if (&run != one.block)
                    alike(*one.block, run, [&](const Stmt&, const Stmt& st) {
                        if (i++ == one.at && one.result < st.results.size() && st.results[one.result] >= 0 && s_.vars[size_t(st.results[one.result])].local)
                            more.insert(st.results[one.result]);
                    });
            };
            for (const Block& run : s_.bodies[size_t(one.body)].invocations)
                there(run);
            if (std::find(runs.begin(), runs.end(), one.block) != runs.end())
                for (const Block* run : runs)
                    there(*run);
        }
        const std::set<int> least = wanted;
        index();
        for (const std::set<int>* set : std::initializer_list<const std::set<int>*>{&more, &least}) {
            std::map<int, int> to;
            for (int v : *set)
                if (v != *set->begin())
                    to.emplace(v, *set->begin());
            wanted = *set;
            if (!find() || !latest(to))
                continue;
            move(to);
            known_ = false;
            rename(to, {}, 0);
            return true;
        }
        std::vector<Spot> spots;
        for (const std::set<int>* set : std::initializer_list<const std::set<int>*>{&more, &least}) {
            wanted = *set;
            if (find() && found(std::set<const Block*>(runs.begin(), runs.end()), made, places, spots))
                break;
            spots.clear();
        }
        std::set<int> read;
        for (const Spot& spot : spots)
            read.insert(spot.var);
        if (read.size() < 2)
            return false;
        std::string hint = s_.vars[size_t(those[0])].hint;
        if (!hint.empty() && hint[0] >= 'a' && hint[0] <= 'z')
            hint[0] = char(hint[0] - 32);
        known_ = false;
        const int name = s_.newVar("last" + hint);
        s_.vars[size_t(name)].moves = true;
        for (const Spot& spot : spots)
            spot.read->var = name;
        std::map<Block*, std::vector<std::pair<size_t, int>>> puts;
        for (const auto& [v, one] : made) {
            size_t at = one.at + 1;
            while (at < one.block->size() && setsOf((*one.block)[at], v))
                ++at;
            puts[one.block].emplace_back(at, v);
        }
        for (auto& [block, list] : puts) {
            std::sort(list.rbegin(), list.rend());
            for (auto [at, v] : list) {
                Stmt put;
                put.kind = Kind::Assign;
                put.target = Expr::variable(name);
                put.args.push_back(Expr::variable(v));
                put.seq = (*block)[at - 1].seq;
                block->insert(block->begin() + ptrdiff_t(at), std::move(put));
            }
        }
        forget();
        return true;
    }

// LeakD Env Logger
    static bool setsOf(const Stmt& st, int var) {
        return st.kind == Kind::Assign && st.target.op == Op::Field && !st.target.kids.empty() && st.target.kids[0].op == Op::Var && st.target.kids[0].var == var;
    }

    bool found(const std::set<const Block*>& runs, const std::map<int, Made>& made, const std::set<std::pair<std::string, size_t>>& places, std::vector<Spot>& out) {
        std::map<uint64_t, int> order;
        for (const auto& [v, one] : made)
            if (!order.emplace(one.seq, v).second)
                return false;
        bool all = true;
        for (size_t m = 0; m < s_.bodies.size() && all; ++m)
            for (size_t j = 0; j < s_.bodies[m].invocations.size() && all; ++j) {
                uint64_t now = 0;
                const bool must = runs.count(&s_.bodies[m].invocations[j]) != 0;
                eachStmt(s_.bodies[m].invocations[j], [&](Stmt& st) {
                    now = std::max(now, st.seq);
                    std::vector<Expr*> used;
                    bool some = false;
                    forEachExpr(st, [&](Expr& e) {
                        walk(e, [&](Expr& x) {
                            if (x.op == Op::Var || x.op == Op::Linear)
                                used.push_back(&x), some = some || made.count(x.var);
                        });
                    });
                    if (!some)
                        return;
                    std::string does;
                    shape(st, does);
                    for (size_t v = 0; v < used.size(); ++v) {
                        const auto it = made.find(used[v]->var);
                        if (it == made.end() || !places.count({does, v}) || (it->second.body == int(m) && it->second.run == j))
                            continue;
                        const auto next = order.upper_bound(now);
                        const bool is = used[v]->op == Op::Var && next != order.begin() && std::prev(next)->second == used[v]->var;
                        if (is)
                            out.push_back({used[v], used[v]->var});
                        else if (must)
                            all = false;
                    }
                });
            }
        return all;
    }

    void move(const std::map<int, int>& to) {
        for (auto [var, name] : to)
            s_.vars[size_t(name)].moves = true;
    }

// by LeakD
    template <class F>
    static void alike(const Block& a, const Block& b, F&& f) {
        for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
            std::string x, y;
            shape(a[i], x);
            shape(b[i], y);
            if (x != y)
                return;
            f(a[i], b[i]);
        }
    }

    bool latest(const std::map<int, int>& to) const {
        if (to.empty())
            return true;
        std::map<int, std::map<uint64_t, int>> defs;
        struct Read {
            int var;
            uint64_t seq;
        };
        std::vector<Read> reads;
        std::set<int> names, both;
        for (auto [var, name] : to) {
            names.insert(name);
            both.insert({var, name});
        }
        auto named = [&](int var) {
            auto it = to.find(var);
            return it != to.end() ? it->second : names.count(var) ? var : -1;
        };
        for (int id : runsOf(both, {})) {
            uint64_t now = 0;
            eachStmt(block(id), [&](const Stmt& st) {
                now = std::max(now, st.seq);
                for (int r : st.results)
                    if (const int name = r < 0 ? -1 : named(r); name >= 0)
                        defs[name][now] = r;
                forEachExpr(st, [&](const Expr& e) {
                    walk(e, [&](const Expr& x) {
                        if ((x.op == Op::Var || x.op == Op::Linear) && x.var >= 0 && named(x.var) >= 0)
                            reads.push_back({x.var, now});
                    });
                });
            });
        }
        return std::all_of(reads.begin(), reads.end(), [&](const Read& r) {
            const std::map<uint64_t, int>& made = defs[named(r.var)];
            const auto it = made.upper_bound(r.seq);
            return it != made.begin() && std::prev(it)->second == r.var;
        });
    }

// Discord: prostone_hel - leakd.fr
    void left(const std::vector<int>& all, size_t ran, std::map<int, int>& to) {
        std::vector<const Block*> runs;
        std::set<std::pair<size_t, size_t>> places;
        const std::set<int> apart(all.begin(), all.end());
        size_t steps = 0;
        for (size_t k = 0; k < ran; ++k)
            for (int id : ids_[size_t(all[k])]) {
                const Block& run = block(id);
                if (run.empty())
                    continue;
                runs.push_back(&run);
                size_t i = 0;
                alike(*runs[0], run, [&](const Stmt&, const Stmt& st) {
                    for (size_t r = 0; r < st.results.size(); ++r)
                        if (st.results[r] >= 0 && !places.count({i, r}) && others(st.results[r], id, apart, steps))
                            places.emplace(i, r);
                    ++i;
                });
            }
        for (size_t k = 1; k < runs.size() && !places.empty(); ++k) {
            size_t i = 0;
            alike(*runs[0], *runs[k], [&](const Stmt& before, const Stmt& now) {
                for (size_t r = 0; r < now.results.size(); ++r) {
                    const int was = before.results[r], is = now.results[r];
                    if (was < 0 || is < 0 || was == is || to.count(is) || !places.count({i, r}))
                        continue;
                    const auto known = to.find(was);
                    to.emplace(is, known == to.end() ? was : known->second);
                }
                ++i;
            });
        }
    }

    bool others(int var, int run, const std::set<int>& apart, size_t& steps) {
        for (const uint32_t m : met(var))
            if ((m & kReads) && int(m / 4) != run && !within(runs_[m / 4].body, run, apart, steps))
                return true;
        return false;
    }
    bool within(int body, int run, const std::set<int>& apart, size_t& steps) {
        std::vector<int> look{body};
        std::set<int> seen{body};
        for (size_t k = 0; k < look.size(); ++k) {
            const int f = look[k];
            if (f <= 0 || apart.count(f))
                continue;
            const std::vector<int>& holders = holders_[size_t(f)];
            if (std::binary_search(holders.begin(), holders.end(), run))
                return true;
            auto [it, fresh] = above_.try_emplace(f);
            if (fresh) {
                for (int h : holders)
                    it->second.push_back(runs_[size_t(h)].body);
                std::sort(it->second.begin(), it->second.end());
                it->second.erase(std::unique(it->second.begin(), it->second.end()), it->second.end());
            }
            if ((steps += it->second.size() + 1) > kMostSteps)
                return false;
            for (int up : it->second)
                if (seen.insert(up).second)
                    look.push_back(up);
        }
        return false;
    }

// by LeakD - leakd.fr
    static void variables(const Stmt& st, std::vector<int>& out) {
        forEachExpr(st, [&](const Expr& e) {
            walk(e, [&](const Expr& x) {
                if (x.op == Op::Var || x.op == Op::Linear)
                    out.push_back(x.var);
            });
        });
    }
};

class Drags {
public:
    explicit Drags(Script& s) : s_(s) {}

    void run() {
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            for (Block& run : s_.bodies[b].invocations)
                look(run);
    }

private:
    Script& s_;
    struct Heard {
        size_t at = 0;
        std::string signal;
        int function = 0;
    };
    struct Three {
        std::string moves, press, release;
        std::ptrdiff_t toPress = 0, toRelease = 0;
        bool operator<(const Three& o) const { return std::tie(moves, press, release, toPress, toRelease) < std::tie(o.moves, o.press, o.release, o.toPress, o.toRelease); }
    };

    static bool any(std::string_view of, std::initializer_list<std::string_view> names) { return std::find(names.begin(), names.end(), of) != names.end(); }
    static bool moves(std::string_view s) { return any(s, {"InputChanged", "RenderStepped", "Heartbeat", "Stepped", "PreRender", "Move", "TouchMoved", "MouseMoved"}); }
    static bool presses(std::string_view s) { return any(s, {"InputBegan", "MouseButton1Down", "DragBegin", "Button1Down"}); }
    static bool releases(std::string_view s) { return any(s, {"InputEnded", "MouseButton1Up", "DragStopped", "Button1Up"}); }

    std::vector<Heard> heard(const Block& run) const {
        std::vector<Heard> out;
        for (size_t i = 0; i < run.size(); ++i) {
            const Stmt& st = run[i];
            if (st.kind == Stmt::Kind::Call && (st.method == "Connect" || st.method == "connect") && st.target.op == Expr::Op::Field && !st.args.empty() &&
                st.args[0].op == Expr::Op::Function && st.args[0].body > 0)
                out.push_back({i, st.target.text, st.args[0].body});
        }
        return out;
    }

// leakd.fr
    static bool acts(const Block& run) {
        return std::any_of(run.begin(), run.end(), [](const Stmt& st) { return st.kind != Stmt::Kind::Comment && !(st.kind == Stmt::Kind::Define && st.read); });
    }

    static bool mine(const Body& body, size_t run) {
        if (run < body.told.size())
            for (const Body::Told& t : body.told[run])
                if (t.member == "UserInputType")
                    return t.value.ends_with("MouseButton1") || t.value.ends_with("Touch");
        return true;
    }
    static uint64_t when(const Body& body, size_t run) { return run < body.began.size() ? body.began[run] : 0; }

    void look(Block& run) {
        const std::vector<Heard> all = heard(run);
        std::set<Three> known;
        std::vector<std::array<size_t, 3>> found;
        std::set<size_t> done;
        for (size_t m = 0; m < all.size(); ++m) {
            if (!moves(all[m].signal) || !sometimes(all[m].function))
                continue;
            size_t best = SIZE_MAX;
            std::array<size_t, 3> those{};
            for (size_t p = 0; p < all.size(); ++p)
                for (size_t r = 0; presses(all[p].signal) && r < all.size(); ++r) {
                    const size_t far = distance(p, m) + distance(r, m) + (p > m ? kFar : 0) + (r < p ? 1 : 0);
                    if (releases(all[r].signal) && far < best && far <= 2 * kFar && held(all[m].function, all[p].function, all[r].function))
                        best = far, those = {m, p, r};
                }
            if (best == SIZE_MAX)
                continue;
            found.push_back(those);
            done.insert(m);
            known.insert(three(all, those));
        }
        if (found.empty())
            return;
        for (size_t m = 0; m < all.size(); ++m)
            if (moves(all[m].signal) && !done.count(m) && !acted(all[m].function))
                for (const Three& k : known) {
                    const size_t p = find(all, std::ptrdiff_t(all[m].at) + k.toPress), r = find(all, std::ptrdiff_t(all[m].at) + k.toRelease);
                    if (p < all.size() && r < all.size() && !(three(all, {m, p, r}) < k) && !(k < three(all, {m, p, r}))) {
                        found.push_back({m, p, r});
                        break;
                    }
                }
        std::vector<std::pair<size_t, int>> defines;
        for (const auto& [m, p, r] : found) {
            const int flag = s_.newVar("dragging");
            set(s_.bodies[size_t(all[p].function)], flag, true);
            set(s_.bodies[size_t(all[r].function)], flag, false);
            ask(s_.bodies[size_t(all[m].function)], flag);
            defines.emplace_back(std::min({all[m].at, all[p].at, all[r].at}), flag);
        }
        std::sort(defines.rbegin(), defines.rend());
        for (const auto& [at, flag] : defines) {
            Stmt define;
            define.kind = Stmt::Kind::Define;
            define.results.push_back(flag);
            define.args.push_back(Expr::code("false"));
            define.seq = run[at].seq;
            run.insert(run.begin() + std::ptrdiff_t(at), std::move(define));
        }
    }

// by Prostone
    static constexpr size_t kFar = 24;
    static size_t distance(size_t a, size_t b) { return a > b ? a - b : b - a; }
    static Three three(const std::vector<Heard>& all, const std::array<size_t, 3>& t) {
        const auto far = [&](size_t i) { return std::ptrdiff_t(all[t[i]].at) - std::ptrdiff_t(all[t[0]].at); };
        return {all[t[0]].signal, all[t[1]].signal, all[t[2]].signal, far(1), far(2)};
    }
    static size_t find(const std::vector<Heard>& all, std::ptrdiff_t at) {
        return size_t(std::find_if(all.begin(), all.end(), [&](const Heard& h) { return std::ptrdiff_t(h.at) == at; }) - all.begin());
    }

    bool acted(int f) const {
        const Body& body = s_.bodies[size_t(f)];
        return std::any_of(body.invocations.begin(), body.invocations.end(), acts);
    }
    bool sometimes(int f) const {
        const Body& body = s_.bodies[size_t(f)];
        return !body.hook && acted(f) && !std::all_of(body.invocations.begin(), body.invocations.end(), acts);
    }

    bool held(int moves, int press, int release) const {
        if (moves == press || moves == release || press == release)
            return false;
        const Body &m = s_.bodies[size_t(moves)], &p = s_.bodies[size_t(press)], &r = s_.bodies[size_t(release)];
        std::map<uint64_t, bool> now;
        for (size_t i = 0; i < p.invocations.size(); ++i)
            if (when(p, i) && mine(p, i))
                now[when(p, i)] = true;
        for (size_t i = 0; i < r.invocations.size(); ++i)
            if (when(r, i) && mine(r, i))
                now[when(r, i)] = false;
        size_t did = 0, idle = 0;
        for (size_t i = 0; i < m.invocations.size(); ++i) {
            const uint64_t at = when(m, i);
            const auto next = now.upper_bound(at);
            const bool on = at && next != now.begin() && std::prev(next)->second;
            if (acts(m.invocations[i])) {
                if (!on)
                    return false;
                ++did;
            } else {
                idle += on;
            }
        }
        return did && idle <= did;
    }

// made by Prostone - leakd.fr
    static std::string button(const Body& body) {
        for (size_t i = 0; i < body.told.size(); ++i)
            for (const Body::Told& t : body.told[i])
                if (t.member == "UserInputType" && !body.params.empty() && t.var == body.params[0] && mine(body, i) && when(body, i))
                    return t.value;
        return {};
    }

    static void set(Body& body, int flag, bool on) {
        Stmt put;
        put.kind = Stmt::Kind::Assign;
        put.target = Expr::variable(flag);
        put.args.push_back(Expr::code(on ? "true" : "false"));
        std::vector<Block>& runs = body.invocations;
        const auto one = [&](size_t i) { return when(body, i) && mine(body, i); };
        size_t first = 0;
        while (first < runs.size() && !one(first))
            ++first;
        if (first == runs.size())
            return;
        if (std::none_of(runs.begin(), runs.end(), acts)) {
            if (const std::string value = button(body); !value.empty()) {
                Stmt question;
                question.kind = Stmt::Kind::Cases;
                question.args.push_back(Expr::of(Expr::Op::Equals, {Expr::field(Expr::variable(body.params[0]), "UserInputType"), Expr::code(value)}));
                question.caseNotes = {""};
                question.blocks.push_back({std::move(put)});
                put = std::move(question);
            }
            std::vector<char> gone(runs.size(), 1);
            gone[first] = 0;
            keep(body, gone);
            runs[0].clear();
            runs[0].push_back(std::move(put));
            return;
        }
        for (size_t i = 0; i < runs.size(); ++i) {
            if (!one(i))
                continue;
            Block& run = runs[i];
            size_t at = 0;
            while (at < run.size() && run[at].kind == Stmt::Kind::Define && run[at].read)
                ++at;
            Stmt now = put;
            now.seq = at < run.size() ? run[at].seq : at ? run[at - 1].seq : 0;
            run.insert(run.begin() + std::ptrdiff_t(at), std::move(now));
        }
    }

// LeakD Env Logger
    static void ask(Body& body, int flag) {
        std::vector<char> gone(body.invocations.size(), 0);
        for (size_t i = 0; i < body.invocations.size(); ++i) {
            Block& run = body.invocations[i];
            if (!acts(run)) {
                gone[i] = 1;
                continue;
            }
            Stmt question;
            question.kind = Stmt::Kind::Cases;
            question.args.push_back(Expr::variable(flag));
            question.caseNotes = {""};
            question.seq = run.front().seq;
            question.blocks.push_back(std::move(run));
            run = {};
            run.push_back(std::move(question));
        }
        keep(body, gone);
    }

    static void keep(Body& body, const std::vector<char>& gone) {
        const auto cut = [&](auto& list) {
            size_t n = 0;
            for (size_t i = 0; i < list.size(); ++i)
                if (i >= gone.size() || !gone[i]) {
                    if (n != i)
                        list[n] = std::move(list[i]);
                    ++n;
                }
            list.resize(n);
        };
        cut(body.invocations);
        cut(body.numbers);
        cut(body.given);
        cut(body.told);
        cut(body.synthetic);
        cut(body.game);
        cut(body.callers);
        cut(body.passed);
        cut(body.began);
    }
};

}

// by LeakD
void whileHeld(Script& script) { Drags(script).run(); }

void joinChains(Script& script) { Chains(script).run(); }

}
