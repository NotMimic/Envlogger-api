// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include <deque>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace rbx::recon {
namespace {

using Op = Expr::Op;
using Kind = Stmt::Kind;

class AskedOnce {
public:
    explicit AskedOnce(Script& s) : s_(s) {}

    bool run() {
        for (Body& body : s_.bodies) {
            others_.insert(body.params.begin(), body.params.end());
            others_.insert(body.counters.begin(), body.counters.end());
            others_.insert({body.nameVar, body.oldVar});
            for (auto& [var, list] : body.lists) {
                others_.insert(var);
                everyVar(list, [&](int v) { others_.insert(v); });
            }
            gather(body.block);
        }
        for (const int var : others_)
            holds_.erase(var);
        if (asked_ < 2)
            return false;
        walk(false);
        for (size_t b = 0; b < s_.bodies.size(); ++b)
            if (!met_.count(int(b)))
                eachVar(s_.bodies[b].block, [&](int v) { stay_.insert(v); });
        walk(true);
        return dropped_ != 0;
    }

private:
    Script& s_;
    std::map<int, std::string> holds_;
    std::set<int> others_, stay_;
    std::map<int, size_t> stands_;
    std::set<int> met_;
    size_t asked_ = 0, dropped_ = 0;

// by LeakD
    struct Reach {
        std::map<std::string, int> held;
    };
    struct Place {
        int body;
        Reach reach;
    };
    std::deque<Place> later_;

    static std::string asks(const Stmt& st) {
        if (st.kind != Kind::Call || st.results.size() > 1 || st.protect || st.detached || st.exhausted || st.suspended || st.keep || !st.frame.empty() || st.depth)
            return {};
        const auto game = [](const Expr& e) { return e.op == Op::Code && e.text == "game"; };
        if (st.method == "GetService")
            return game(st.target) && st.args.size() == 1 && st.args[0].op == Op::String ? "s" + st.args[0].text : std::string();
        if (!st.method.empty())
            return {};
        if (st.target.op == Op::Field && st.target.text == "GetService")
            return game(st.target.kids[0]) && st.args.size() == 2 && game(st.args[0]) && st.args[1].op == Op::String ? "s" + st.args[1].text : std::string();
        return st.args.empty() && st.target.op == Op::Code && (st.target.text == "getgenv" || st.target.text == "getrenv" || st.target.text == "gethui") ? st.target.text : std::string();
    }

    template <class F>
    static void everyVar(Expr& e, F&& f) {
        if (e.var >= 0 && (e.op == Op::Var || e.op == Op::Linear))
            f(e.var);
        for (Expr& k : e.kids)
            everyVar(k, f);
    }
    template <class F>
    static void eachVar(Block& b, F&& f) {
        for (Stmt& st : b) {
            forEachExpr(st, [&](Expr& e) { everyVar(e, f); });
            for (Block& sub : st.blocks)
                eachVar(sub, f);
        }
    }

    void functions(const Expr& e, const std::function<void(int)>& f) const {
        if (e.op == Op::Function && e.body >= 0)
            f(e.body);
        for (const Expr& k : e.kids)
            functions(k, f);
    }

// Discord: prostone_hel - leakd.fr
    void gather(Block& b) {
        for (Stmt& st : b) {
            const std::string what = asks(st);
            asked_ += !what.empty();
            for (const int r : st.results)
                if (r >= 0 && (what.empty() || holds_.emplace(r, what).first->second != what))
                    others_.insert(r);
            others_.insert(st.var);
            if (st.kind == Kind::Assign && st.target.op == Op::Var)
                others_.insert(st.target.var);
            forEachExpr(st, [&](Expr& e) { functions(e, [&](int body) { ++stands_[body]; }); });
            for (Block& sub : st.blocks)
                gather(sub);
        }
    }

    void walk(bool change) {
        met_ = {0};
        block(s_.bodies[0].block, {}, change, true);
        while (!later_.empty()) {
            const Place next = std::move(later_.front());
            later_.pop_front();
            block(s_.bodies[size_t(next.body)].block, next.reach, change, false);
        }
    }

    void block(Block& b, Reach reach, bool change, bool main) {
        for (Stmt& st : b) {
            forEachExpr(st, [&](Expr& e) {
                use(e, reach, change);
                functions(e, [&](int body) {
                    if (met_.insert(body).second)
                        later_.push_back({body, stands_[body] > 1 && !main ? Reach() : reach});
                });
            });
            for (Block& sub : st.blocks)
                block(sub, reach, change, false);
            const std::string what = asks(st);
            if (what.empty())
                continue;
            const int var = st.results.empty() ? -1 : st.results[0];
            const auto held = reach.held.find(what);
            const bool known = var >= 0 && holds_.count(var);
            if (var >= 0 ? known && !stay_.count(var) && held != reach.held.end() && held->second >= 0 : held != reach.held.end()) {
                if (change && st.lead.empty() && st.note.empty()) {
                    st.removed = true;
                    ++dropped_;
                }
                continue;
            }
            if (known)
                stay_.insert(var);
            if (held == reach.held.end() || held->second < 0)
                reach.held[what] = known ? var : -1;
        }
        if (change)
            std::erase_if(b, [](const Stmt& st) { return st.removed && !asks(st).empty(); });
    }

// by LeakD - leakd.fr
    void use(Expr& e, const Reach& reach, bool change) {
        everyVar(e, [&](int& var) {
            const auto what = holds_.find(var);
            if (what == holds_.end() || stay_.count(var))
                return;
            const auto held = reach.held.find(what->second);
            if (held == reach.held.end() || held->second < 0)
                stay_.insert(var);
            else if (change)
                var = held->second;
        });
    }
};

}

bool askOnce(Script& script) { return AskedOnce(script).run(); }

}
