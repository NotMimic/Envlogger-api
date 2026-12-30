// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "recon/ir.h"

#include <algorithm>
#include <functional>
#include <set>

namespace rbx::recon {
namespace {

constexpr size_t kLarge = 150;

void eachBlock(Block& block, const std::function<void(Block&)>& f) {
    for (Stmt& st : block)
        for (Block& inner : st.blocks)
            eachBlock(inner, f);
    f(block);
}

bool plain(const Stmt& st) {
    return !st.protect && !st.exhausted && !st.suspended && !st.detached && !st.removed && !st.depth && st.frame.empty();
}

bool still(const Expr& e, int var) {
    using Op = Expr::Op;
    if (e.op == Op::Function || e.op == Op::Source || e.op == Op::Invoke || e.op == Op::None || e.var == var || !e.note.empty() || e.unknown || e.partial)
        return false;
    return std::all_of(e.kids.begin(), e.kids.end(), [&](const Expr& k) { return still(k, var); });
}

bool makes(const Expr& target) {
    return target.op == Expr::Op::Code ? target.text == "Instance.new"
                                       : target.op == Expr::Op::Field && target.text == "new" && target.kids.size() == 1 && target.kids[0].op == Expr::Op::Code && target.kids[0].text == "Instance";
}

const api::Class* created(const Stmt& st) {
    if (st.kind != Stmt::Kind::Call || !st.method.empty() || !makes(st.target) || !plain(st) ||
        st.results.size() != 1 || st.results[0] < 0 || st.args.empty() || st.args.size() > 2 || st.args[0].op != Expr::Op::String)
        return nullptr;
    const api::Class* cls = api::findClass(st.args[0].text);
    return cls && (cls->isA("GuiBase") || cls->isA("UIBase")) ? cls : nullptr;
}

std::string_view meaning(std::string_view property) {
    if (property == "Font" || property == "FontFace" || property == "FontSize")
        return "Font";
    if (property == "TextWrap" || property == "TextWrapped")
        return "TextWrapped";
    return property.ends_with("Color3") ? property.substr(0, property.size() - 1) : property;
}

// LeakD Env Logger
void dress(Block& block, int make) {
    Block out;
    out.reserve(block.size());
    for (size_t i = 0; i < block.size(); ++i) {
        out.push_back(std::move(block[i]));
        Stmt& made = out.back();
        if (!created(made))
            continue;
        const int var = made.results[0];
        Expr parent = made.args.size() > 1 ? made.args[1] : Expr::code("nil");
        bool placed = made.args.size() > 1;
        Expr properties = Expr::of(Expr::Op::Table, {});
        std::set<std::string_view> seen;
        size_t next = i + 1;
        for (; next < block.size(); ++next) {
            const Stmt& st = block[next];
            if (st.kind != Stmt::Kind::Assign || !plain(st) || !st.lead.empty() || !st.note.empty() || st.target.op != Expr::Op::Field || st.target.kids.size() != 1 ||
                st.target.kids[0].op != Expr::Op::Var || st.target.kids[0].var != var || st.args.size() != 1 || !still(st.args[0], var))
                break;
            const std::string& name = st.target.text;
            const bool nothing = st.args[0].op == Expr::Op::Code && st.args[0].text == "nil";
            if (nothing || (name == "Parent" ? placed : !isIdentifier(name) || !seen.insert(meaning(name)).second))
                break;
            if (name == "Parent") {
                parent = st.args[0];
                placed = true;
            } else {
                properties.kids.push_back(Expr::string(name));
                properties.kids.push_back(st.args[0]);
            }
        }
        if (next - i < 3)
            continue;
        properties.dense = true;
        made.target = Expr::variable(make);
        made.args = {std::move(made.args[0]), std::move(parent), std::move(properties)};
        if (made.args[2].kids.empty())
            made.args.pop_back();
        i = next - 1;
    }
    block = std::move(out);
}

}

// by LeakD
static size_t objectsIn(const Block& block, size_t times) {
    size_t n = 0;
    for (const Stmt& st : block) {
        if (created(st))
            n += times;
        size_t rounds = 1;
        if (st.kind == Stmt::Kind::Loop && st.loop == Stmt::LoopKind::Each && st.args[0].op == Expr::Op::Table)
            rounds = st.args[0].kids.size() / 2;
        else if (st.kind == Stmt::Kind::Loop && st.loop == Stmt::LoopKind::Numeric && st.args.size() == 2 && st.args[0].op == Expr::Op::Number && st.args[1].op == Expr::Op::Number)
            rounds = size_t(std::clamp(st.args[1].num - st.args[0].num + 1, 1.0, 1e4));
        for (const Block& sub : st.blocks)
            n += objectsIn(sub, times * rounds);
    }
    return n;
}

void dressWindows(Script& script) {
    size_t objects = 0;
    const auto all = [&](const std::function<void(Block&)>& f) {
        for (Body& body : script.bodies)
            eachBlock(body.block, f);
    };
    for (Body& body : script.bodies)
        objects += objectsIn(body.block, 1);
    if (objects < kLarge || script.bodies.empty())
        return;
    const int make = script.newVar("make");
    all([&](Block& block) { dress(block, make); });
    Stmt define;
    define.kind = Stmt::Kind::Define;
    define.results = {make};
    define.keep = true;
    Expr body = Expr::code({});
    body.op = Expr::Op::Source;
    body.text = log::functionDefinition("", "make", "(class, parent, properties)\n"
                                                    "\tlocal object = Instance.new(class)\n"
                                                    "\tfor property, value in properties or {} do object[property] = value end\n"
                                                    "\tobject.Parent = parent\n"
                                                    "\treturn object\n"
                                                    "end");
    define.args = {std::move(body)};
    script.bodies[0].block.insert(script.bodies[0].block.begin(), std::move(define));
}

}

// Discord: prostone_hel - leakd.fr
