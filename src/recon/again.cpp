// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include <algorithm>
#include <set>
#include <utility>

namespace rbx::recon {
namespace {

using Op = Expr::Op;
using Kind = Stmt::Kind;

constexpr size_t kMany = 16;

class SetAgain {
public:
    explicit SetAgain(Script& s) : s_(s) {}

    void run() {
        for (Body& body : s_.bodies)
            for (Block& run : body.invocations) {
                uint64_t now = 0;
                gather(run, now);
            }
        if (acts_.size() < kMany * 3)
            return;
        std::stable_sort(acts_.begin(), acts_.end(), [](const Act& a, const Act& b) { return a.seq < b.seq; });
        std::map<std::string, std::string> is;
        std::set<int> moved;
        for (const Act& act : acts_) {
            for (int var : act.given)
                moved.insert(var);
            if (!act.st)
                continue;
            std::string value;
            text(act.st->args[0], value);
            auto [it, first] = is.emplace(std::to_string(act.var) + '.' + act.st->target.text, value);
            if (!first && it->second == value && !moved.count(act.var))
                same_.insert(act.st);
            it->second = std::move(value);
        }
        if (same_.size() < kMany)
            return;
        for (Body& body : s_.bodies)
            for (Block& run : body.invocations)
                drop(run);
    }

// by Prostone
private:
    Script& s_;
    struct Act {
        uint64_t seq = 0;
        Stmt* st = nullptr;
        int var = -1;
        std::vector<int> given;
    };
    std::vector<Act> acts_;
    std::set<const Stmt*> same_;

    static bool look(const std::string& property) {
        for (std::string_view end : {"Color3", "Color", "Transparency", "Font", "FontFace"})
            if (property.ends_with(end))
                return true;
        return false;
    }

    static bool plain(const Expr& e) {
        switch (e.op) {
        case Op::Code: return !e.unknown;
        case Op::Number:
        case Op::String: return true;
        case Op::None: return true;
        case Op::Construct:
        case Op::Table: return std::all_of(e.kids.begin(), e.kids.end(), plain);
        default: return false;
        }
    }

    static void text(const Expr& e, std::string& out) {
        out += char('A' + int(e.op)) + e.text + '\1';
        if (e.op == Op::Number)
            out += numberText(e.num);
        for (const Expr& k : e.kids)
            text(k, out);
        out += '\2';
    }

    static int objectOf(const Stmt& st) {
        return st.kind == Kind::Assign && !st.protect && st.lead.empty() && st.note.empty() && st.target.op == Op::Field && look(st.target.text) &&
                       st.target.kids[0].op == Op::Var && st.args.size() == 1 && plain(st.args[0])
                   ? st.target.kids[0].var
                   : -1;
    }

// made by Prostone - leakd.fr
    static void values(const Expr& e, bool owner, std::vector<int>& out) {
        if (e.op == Op::Var && !owner)
            out.push_back(e.var);
        for (const Expr& k : e.kids)
            values(k, e.op == Op::Field && &k == e.kids.data(), out);
    }

    void gather(Block& b, uint64_t& now) {
        for (Stmt& st : b) {
            now = std::max(now, st.seq);
            Act act;
            act.seq = now;
            act.var = objectOf(st);
            if (act.var >= 0)
                act.st = &st;
            else if (st.kind == Kind::Call) {
                if (!st.method.empty())
                    values(st.target, false, act.given);
                for (const Expr& a : st.args)
                    values(a, false, act.given);
            }
            if (act.st || !act.given.empty())
                acts_.push_back(std::move(act));
            for (Block& sub : st.blocks)
                gather(sub, now);
        }
    }

    void drop(Block& b) {
        for (Stmt& st : b)
            for (Block& sub : st.blocks)
                drop(sub);
        bool any = false;
        for (size_t i = 0; i < b.size();) {
            size_t end = i, idle = 0;
            std::set<std::string_view> properties;
            for (; end < b.size() && objectOf(b[end]) >= 0; ++end)
                if (same_.count(&b[end])) {
                    ++idle;
                    properties.insert(b[end].target.text);
                }
            if (idle >= kMany && properties.size() > 1) {
                bool said = false;
                for (size_t k = i; k < end; ++k) {
                    if (!same_.count(&b[k]))
                        continue;
                    if (std::exchange(said, true)) {
                        b[k].removed = true;
                        continue;
                    }
                    b[k] = Stmt();
                    b[k].kind = Kind::Comment;
                    b[k].lead.push_back("colours and the like, set again to what they were");
                }
                any = true;
            }
            i = std::max(end, i + 1);
        }
        if (any)
            std::erase_if(b, [](const Stmt& st) { return st.removed; });
    }
};

// LeakD Env Logger
}

void dropSetAgain(Script& script) { SetAgain(script).run(); }

}
