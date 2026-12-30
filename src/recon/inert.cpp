// LeakD Env Logger - by Prostone - leakd.fr
#include "core/repeats.h"
#include "recon/ir.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace rbx::recon {
namespace {

constexpr size_t kMuch = 200, kShown = 8;
constexpr size_t kSoon = 64;

bool oneOf(std::string_view s, std::initializer_list<std::string_view> names) { return std::find(names.begin(), names.end(), s) != names.end(); }

bool gives(std::string_view method) {
    return log::repeats::onlyLooks(method) ||
           oneOf(method, {"GetService", "FindService", "GetMass", "GetTextSize", "GetExtentsSize", "GetBoundingBox", "JSONEncode", "JSONDecode", "GenerateGUID", "UrlEncode",
                             "GetValue", "GetValueAtTime", "GetRotationAtTime", "FormatByKey", "Translate", "GetTranslator", "GetTranslatorForPlayer", "GetTranslatorForLocaleAsync",
                             "QueryDescendants", "IsKeyDown", "GetGainAt", "ReadPixelsBuffer", "GetEntries", "GetGuiInset", "GetConnectedParts", "GetTouchingParts", "Raycast",
                             "PointToObjectSpace", "PointToWorldSpace", "ToObjectSpace", "ToWorldSpace", "WorldToViewportPoint", "WorldToScreenPoint", "ViewportPointToRay",
                             "ScreenPointToRay", "GetNoCollisionConstraints", "GetJoints", "CreatePath", "GetPlatform", "GetLastInputType", "GetStringForKeyCode", "GetPivot"});
}
bool makes(std::string_view method) {
    return oneOf(method, {"Clone", "CreateMeshPartAsync", "CreateEditableMesh", "CreateEditableMeshAsync", "CreateEditableImage", "CreateEditableImageAsync", "UnionAsync",
                             "SubtractAsync", "IntersectAsync", "CreateHumanoidModelFromDescription", "CreateHumanoidModelFromDescriptionAsync"});
}

std::string pathOf(const Expr& e) {
    if (e.op == Expr::Op::Code)
        return e.text;
    if (e.op == Expr::Op::Field && e.kids.size() == 1)
        if (std::string base = pathOf(e.kids[0]); !base.empty())
            return base + "." + e.text;
    return {};
}

bool plainFunction(const std::string& path) {
    for (std::string_view library : {"string.", "math.", "table.", "bit32.", "buffer.", "utf8.", "vector.", "coroutine.status", "coroutine.running", "os.clock", "os.time", "os.date"})
        if (path.starts_with(library))
            return true;
    return oneOf(path, {"type", "typeof", "tostring", "tonumber", "select", "rawequal", "rawlen", "rawget", "next", "getmetatable", "setmetatable", "newproxy", "checkcaller", "iscclosure",
                           "islclosure", "isexecutorclosure", "isourclosure", "newcclosure", "newlclosure", "clonefunction", "identifyexecutor", "getexecutorname", "getnamecallmethod",
                           "cloneref", "compareinstances", "getthreadidentity", "getidentity", "gethwid", "tick", "time", "elapsedTime", "gcinfo",
                           "debug.info", "debug.getinfo", "debug.getupvalue", "debug.getupvalues", "debug.getconstant", "debug.getconstants", "debug.getproto", "debug.getprotos",
                           "getupvalue", "getupvalues", "getconstant", "getconstants", "getproto", "getprotos", "getinfo", "getfunctionhash"});
}

// leakd.fr
const Expr* rootOf(const Expr& e) {
    const Expr* at = &e;
    while ((at->op == Expr::Op::Field || at->op == Expr::Op::Index) && !at->kids.empty())
        at = &at->kids[0];
    return at->op == Expr::Op::Var && at->var >= 0 ? at : nullptr;
}

class Inert {
public:
    explicit Inert(Script& script) : s_(script), needed_(script.vars.size(), 0), own_(script.vars.size(), 0), fleeting_(script.vars.size(), 0) {}

    bool run() {
        Block& main = s_.bodies[0].block;
        findOwn(main);
        findFleeting(main);
        for (changed_ = true; changed_;) {
            changed_ = false;
            std::set<int> seen;
            for (Stmt& st : main)
                judge(st, seen);
        }
        size_t all = 0;
        for (const Stmt& st : main)
            if (inert(st) && !waits(st))
                all += tally(st);
        size_t statements = 0;
        for (const Stmt& st : main)
            statements += size(st);
        if (all < kMuch || all * 4 < statements)
            return false;
        std::string line = "left out: " + std::to_string(all) + " steps on objects nobody sees (";
        std::vector<std::pair<size_t, std::string>> most;
        for (const auto& [name, n] : counted_)
            most.emplace_back(n, name);
        std::sort(most.begin(), most.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (size_t i = 0; i < most.size() && i < 6; ++i)
            line += (i ? ", " : "") + most[i].second + " " + std::to_string(most[i].first);
        s_.header.push_back(line + (most.size() > 6 ? ", ..." : "") + ")");
        leaveOut(main);
        return true;
    }

private:
    Script& s_;
    std::vector<char> needed_, own_;
    std::vector<char> fleeting_;
    std::map<std::string, size_t> counted_;
    bool changed_ = false;

// by Prostone
    bool needed(int var) const { return var < 0 || size_t(var) >= needed_.size() || needed_[size_t(var)] != 0; }
    bool own(int var) const { return var >= 0 && size_t(var) < own_.size() && own_[size_t(var)] != 0; }

    static bool waits(const Stmt& st) {
        const std::string path = st.kind == Stmt::Kind::Call && st.method.empty() ? pathOf(st.target) : std::string();
        return (path == "task.wait" || path == "wait") && std::all_of(st.results.begin(), st.results.end(), [](int r) { return r < 0; }) &&
               (st.args.empty() || (st.args.size() == 1 && st.args[0].op == Expr::Op::Number));
    }

    static size_t rows(const Stmt& st) {
        const bool list = st.kind == Stmt::Kind::Loop && st.loop == Stmt::LoopKind::Each && !st.args.empty() && st.args[0].op == Expr::Op::Table;
        return list && st.args[0].kids.size() >= 16 ? st.args[0].kids.size() / 2 : 1;
    }
    static size_t size(const Stmt& st) {
        size_t n = 0;
        for (const Block& sub : st.blocks)
            for (const Stmt& inner : sub)
                n += size(inner);
        return n * rows(st) + (st.kind != Stmt::Kind::Comment);
    }

    void findFleeting(Block& b) {
        for (size_t i = 0; i < b.size(); ++i) {
            for (Block& sub : b[i].blocks)
                findFleeting(sub);
            const int made = b[i].kind == Stmt::Kind::Call && b[i].method.empty() && b[i].results.size() == 1 && pathOf(b[i].target) == "Instance.new" ? b[i].results[0] : -1;
            if (made < 0 || size_t(made) >= fleeting_.size())
                continue;
            for (size_t k = i + 1; k < b.size() && k - i <= kSoon && !b[k].suspended && !pauses(b[k]); ++k)
                if (b[k].kind == Stmt::Kind::Call && b[k].method == "Destroy" && b[k].target.op == Expr::Op::Var && b[k].target.var == made) {
                    fleeting_[size_t(made)] = 1;
                    break;
                }
        }
    }

    void findOwn(Block& b) {
        for (Stmt& st : b) {
            bool made = false;
            if (st.kind == Stmt::Kind::Define && !st.args.empty()) {
                const Expr* root = rootOf(st.args[0]);
                made = (root && own(root->var)) || st.args[0].op == Expr::Op::Construct;
            } else if (st.kind == Stmt::Kind::Call) {
                const Expr* root = rootOf(st.target);
                made = st.method.empty() ? pathOf(st.target) == "Instance.new" || pathOf(st.target).starts_with("buffer.") : makes(st.method) || (root && own(root->var));
            }
            if (made)
                for (int r : st.results)
                    if (r >= 0 && size_t(r) < own_.size())
                        own_[size_t(r)] = 1;
            for (Block& sub : st.blocks)
                findOwn(sub);
            forEachExpr(st, [&](Expr& e) { inFunctions(e, [&](Block& inner) { findOwn(inner); }); });
        }
    }
    void inFunctions(Expr& e, const std::function<void(Block&)>& f) {
        if (e.op == Expr::Op::Function && e.body >= 0 && entered_.insert(e.body).second)
            f(s_.bodies[size_t(e.body)].block);
        for (Expr& k : e.kids)
            inFunctions(k, f);
    }
    std::set<int> entered_;

// made by Prostone - leakd.fr
    bool quiet(const Expr& e) const {
        if (e.op == Expr::Op::Function)
            return e.body < 0 || inert(s_.bodies[size_t(e.body)].block, true);
        return std::all_of(e.kids.begin(), e.kids.end(), [&](const Expr& k) { return quiet(k); });
    }
    bool inert(const Block& b, bool function) const {
        if (depth_ > 12)
            return false;
        ++depth_;
        const bool around = std::exchange(inside_, inside_ || function);
        const bool all = std::all_of(b.begin(), b.end(), [&](const Stmt& st) { return (inside_ && (st.kind == Stmt::Kind::Return || pauses(st))) || inert(st); });
        inside_ = around;
        --depth_;
        return all;
    }
    mutable int depth_ = 0;
    mutable bool inside_ = false;
    bool pauses(const Stmt& st) const {
        const std::string path = st.kind == Stmt::Kind::Call && st.method.empty() ? pathOf(st.target) : std::string();
        return (path == "task.wait" || path == "wait") && std::none_of(st.results.begin(), st.results.end(), [&](int r) { return r >= 0 && needed(r); }) &&
               std::all_of(st.args.begin(), st.args.end(), [&](const Expr& e) { return quiet(e); });
    }

    bool inert(const Stmt& st) const {
        if (st.kind == Stmt::Kind::Call && st.keep)
            return false;
        if (std::any_of(st.results.begin(), st.results.end(), [&](int r) { return r >= 0 && needed(r); }))
            return false;
        if (st.suspended)
            return false;
        if (st.protect && st.note.starts_with("raised"))
            return true;
        switch (st.kind) {
        case Stmt::Kind::Comment: return true;
        case Stmt::Kind::Define: return true;
        case Stmt::Kind::Increment: return !needed(st.var);
        case Stmt::Kind::Assign: {
            if (st.target.op == Expr::Op::Var)
                return !needed(st.target.var);
            const Expr* root = rootOf(st.target);
            if (!root || !own(root->var) || needed(root->var) || !quiet(st.args[0]))
                return false;
            return st.target.op != Expr::Op::Field || st.target.text != "Parent" || (st.args[0].op == Expr::Op::Code && st.args[0].text == "nil") || ownValue(st.args[0]) ||
                   (st.target.kids[0].op == Expr::Op::Var && fleeting_[size_t(root->var)]);
        }
        case Stmt::Kind::Call: return inertCall(st);
        case Stmt::Kind::If: return inertCall(st) && nested(st);
        case Stmt::Kind::Cases:
        case Stmt::Kind::Loop: return std::all_of(st.args.begin(), st.args.end(), [&](const Expr& e) { return quiet(e); }) && nested(st);
        default: return false;
        }
    }
    bool nested(const Stmt& st) const {
        return std::all_of(st.blocks.begin(), st.blocks.end(), [&](const Block& b) { return inert(b, false); });
    }
    bool ownValue(const Expr& e) const {
        const Expr* root = rootOf(e);
        return root && own(root->var) && !needed(root->var);
    }

// LeakD Env Logger
    bool inertCall(const Stmt& st) const {
        if (!st.frame.empty() || st.depth > 0)
            return false;
        if (!std::all_of(st.args.begin(), st.args.end(), [&](const Expr& e) { return quiet(e); }))
            return false;
        if (!st.method.empty())
            return gives(st.method) || makes(st.method) || (ownValue(st.target) && !oneOf(st.method, {"FireServer", "InvokeServer"}));
        const std::string path = pathOf(st.target);
        if (path == "Instance.new")
            return st.args.size() < 2 || ownValue(st.args[1]);
        return plainFunction(path) || oneOf(path, {"task.spawn", "task.defer", "task.delay", "spawn", "delay"});
    }

    void judge(Stmt& st, std::set<int>& seen) {
        if (inert(st) || waits(st))
            return;
        need(st, seen);
    }
    void need(int var) {
        if (var >= 0 && size_t(var) < needed_.size() && !needed_[size_t(var)]) {
            needed_[size_t(var)] = 1;
            changed_ = true;
        }
    }
    void need(const Expr& e, std::set<int>& seen) {
        if (e.op == Expr::Op::Var || e.op == Expr::Op::Linear)
            need(e.var);
        else if (e.op == Expr::Op::Function && e.body >= 0 && seen.insert(e.body).second)
            for (Stmt& inner : s_.bodies[size_t(e.body)].block)
                need(inner, seen);
        for (const Expr& k : e.kids)
            need(k, seen);
    }
    void need(Stmt& st, std::set<int>& seen) {
        forEachExpr(st, [&](Expr& e) { need(e, seen); });
        for (int r : st.results)
            need(r);
        if (st.kind != Stmt::Kind::Loop)
            need(st.var);
        for (Block& sub : st.blocks)
            for (Stmt& inner : sub)
                need(inner, seen);
    }

    size_t tally(const Stmt& st, size_t times = 1) {
        if (st.kind == Stmt::Kind::Call) {
            std::string name = !st.method.empty() ? st.method : pathOf(st.target);
            counted_[st.protect ? "refused " + name : name] += times;
        } else if (st.kind == Stmt::Kind::Assign) {
            counted_["writes"] += times;
        }
        const size_t round = rows(st);
        size_t n = 0;
        for (const Block& sub : st.blocks)
            for (const Stmt& inner : sub)
                n += tally(inner, times * round);
        return n * round + (st.kind != Stmt::Kind::Comment);
    }

// by LeakD
    void leaveOut(Block& b) {
        Block out;
        for (size_t i = 0; i < b.size();) {
            size_t end = i, left = 0, last = i;
            while (end < b.size() && (inert(b[end]) || waits(b[end]))) {
                if (!waits(b[end])) {
                    left += size(b[end]);
                    last = end + 1;
                }
                ++end;
            }
            if (!left) {
                out.push_back(std::move(b[i++]));
                continue;
            }
            double seconds = 0;
            size_t times = 0;
            const Stmt* wait = nullptr;
            for (size_t k = i; k < last; ++k)
                if (waits(b[k])) {
                    seconds += b[k].args.empty() ? 1.0 / 60 : b[k].args[0].num;
                    ++times;
                    wait = &b[k];
                }
            if (left >= kShown) {
                Stmt note;
                note.kind = Stmt::Kind::Comment;
                note.lead.push_back(std::to_string(left) + " steps left out");
                out.push_back(std::move(note));
            }
            if (times) {
                Stmt all = *wait;
                if (times > 1) {
                    all.args = {Expr::number(std::max(0.02, std::round(seconds * 100) / 100))};
                    all.note = std::to_string(times) + " waits in one";
                }
                out.push_back(std::move(all));
            }
            i = last;
        }
        b = std::move(out);
    }
};

}

// Discord: prostone_hel - leakd.fr
bool leaveOutInert(Script& script) { return Inert(script).run(); }

}
