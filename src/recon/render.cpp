// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"

#include "core/code_lines.h"
#include "core/log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

namespace rbx::recon {
namespace {

constexpr size_t kMaxLocals = 150;
constexpr size_t kMaxCaptured = 180;
constexpr size_t kMaxStatements = 100'000;
constexpr size_t kMaxBytes = 5u << 20;
constexpr int kMaxDepth = 40;
constexpr size_t kInlineTable = 90;
constexpr size_t kManyItems = 16, kFilledLine = 100;

using Path = std::vector<std::pair<const Block*, size_t>>;

struct Use {
    Path common;
    Path def;
    int defs = 0;
    bool selfUse = false;
    bool captured = false;
    bool seen = false;
    bool inTable = false;
    bool declaredInline = false;
    int function = 0;
    int order = 0;
};

class Renderer {
public:
    explicit Renderer(Script& script) : s_(script), uses_(script.vars.size()) {}

    std::string run() {
        reserve();
        Path path;
        collect(s_.bodies[0].block, path, 0);
        place();
        name();
        std::string out = "-- This script was logged by LeakD Env Logger Private\n";
        for (const std::string& line : s_.header)
            out += "-- " + line + "\n";
        if (overflow_)
            out += "local vars = {}\n";
        out += "\n";
        for (const std::string& line : s_.bodies[0].lead)
            out += "-- " + line + "\n";
        block(out, s_.bodies[0].block, 0);
        return out;
    }

// by Prostone
private:
    Script& s_;
    std::vector<Use> uses_;
    std::map<std::pair<const Block*, size_t>, std::vector<int>> before_;
    std::map<const Block*, std::vector<int>> declared_;
    std::set<std::string> reserved_;
    bool overflow_ = false;
    int order_ = 0;
    int functions_ = 0;
    std::map<const Block*, int> functionOf_;
    size_t statements_ = 0, bytes_ = 0;
    int depth_ = 0;

    void reserveWords(const Expr& e) {
        std::string declarations, name, rest;
        if (!log::parseFunctionDefinition(e.text, declarations, name, rest))
            return;
        std::set<std::string> own(e.names.begin(), e.names.end());
        own.insert(e.selves.begin(), e.selves.end());
        own.insert(name);
        auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; };
        auto part = [&](char c) { return letter(c) || std::isdigit(static_cast<unsigned char>(c)); };
        for (const std::string* text : {&declarations, &rest})
            for (size_t i = 0; i < text->size();) {
                if (!letter((*text)[i])) {
                    ++i;
                    continue;
                }
                size_t end = i;
                while (end < text->size() && part((*text)[end]))
                    ++end;
                std::string word = text->substr(i, end - i);
                if (!own.count(word))
                    reserved_.insert(std::move(word));
                i = end;
            }
    }

    std::string fromSource(const Expr& e, int indent) {
        std::string declarations, name, rest;
        if (!log::parseFunctionDefinition(e.text, declarations, name, rest))
            return "function(...) --[[ body unknown ]] end";
        if (e.names.empty() && e.selves.empty() && declarations.empty() && name.empty())
            return "function" + rest;
        std::string inner = tabs(indent + 1);
        rest = code::indented(rest, "", inner);
        std::string out = "(function(";
        for (size_t i = 0; i < e.names.size(); ++i)
            out += (i ? ", " : "") + e.names[i];
        out += ")\n";
        if (!declarations.empty())
            out += inner + code::indented(declarations, "", inner);
        std::vector<std::string> assigned;
        for (const std::string& self : e.selves)
            if (self != name)
                assigned.push_back(self);
        for (const std::string& self : assigned)
            out += inner + "local " + self + "\n";
        if (!name.empty()) {
            out += inner + "local function " + name + rest + "\n";
            for (const std::string& self : assigned)
                out += inner + self + " = " + name + "\n";
            out += inner + "return " + name + "\n";
        } else if (!assigned.empty()) {
            out += inner + assigned[0] + " = function" + rest + "\n";
            for (size_t i = 1; i < assigned.size(); ++i)
                out += inner + assigned[i] + " = " + assigned[0] + "\n";
            out += inner + "return " + assigned[0] + "\n";
        } else {
            out += inner + "return function" + rest + "\n";
        }
        return out + tabs(indent) + "end)(" + list(e.kids, indent) + ")";
    }

// made by Prostone - leakd.fr
    bool declaresAsIs(const Stmt& st, int var) {
        std::string declarations, name, rest;
        const Expr& e = st.args[0];
        return e.op == Expr::Op::Source && e.names.empty() && e.selves.size() <= 1 && inlineHere(var) &&
               log::parseFunctionDefinition(e.text, declarations, name, rest) && declarations.empty() &&
               name == nameOf(var) && (e.selves.empty() || e.selves[0] == name);
    }

    void reserve() {
        static constexpr const char* names[] = {"and", "break", "do", "else", "elseif", "end", "false", "for",
            "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while",
            "continue", "type", "export", "game", "Game", "workspace", "Workspace", "script", "print", "warn",
            "error", "pcall", "xpcall", "ipairs", "pairs", "next", "select", "unpack", "typeof", "tostring",
            "tonumber", "require", "loadstring", "wait", "spawn", "delay", "tick", "time", "task", "math", "string",
            "table", "os", "coroutine", "debug", "buffer", "bit32", "utf8", "vector", "Instance", "Enum", "Vector3",
            "Vector2", "CFrame", "Color3", "UDim", "UDim2", "BrickColor", "TweenInfo", "Ray", "Region3",
            "NumberRange", "NumberSequence", "ColorSequence", "Rect", "Random", "DateTime", "Font", "Faces", "Axes",
            "_G", "shared", "getfenv", "setfenv", "getgenv", "request", "vars", "_", "ballast"};
        reserved_.insert(std::begin(names), std::end(names));
        reserved_.insert(s_.reserved.begin(), s_.reserved.end());
    }

    void mention(int var, const Path& path, int function, bool definition) {
        if (var < 0 || !s_.vars[var].local)
            return;
        Use& u = uses_[var];
        if (!u.seen) {
            u.seen = true;
            u.common = path;
            u.function = function;
            u.order = order_++;
        } else {
            size_t k = 0;
            while (k < u.common.size() && k < path.size() && u.common[k].first == path[k].first) {
                if (u.common[k].second != path[k].second) {
                    u.common[k].second = std::min(u.common[k].second, path[k].second);
                    ++k;
                    break;
                }
                ++k;
            }
            u.common.resize(k);
        }
        if (definition) {
            if (!u.defs++)
                u.def = path;
        } else if (u.defs && path.size() >= u.def.size() && std::equal(u.def.begin(), u.def.end(), path.begin())) {
            u.selfUse = true;
        }
        if (function != u.function)
            u.captured = true;
    }

// LeakD Env Logger
    void collect(const Expr& e, Path& path, int function) {
        if (e.op == Expr::Op::Source)
            reserveWords(e);
        if (e.op == Expr::Op::Var || e.op == Expr::Op::Linear)
            mention(e.var, path, function, false);
        else if (e.op == Expr::Op::Code && isIdentifier(e.text))
            reserved_.insert(e.text);
        else if (e.op == Expr::Op::Function && e.body >= 0 && path.size() < kMaxDepth)
            collect(s_.bodies[e.body].block, path, ++functions_);
        for (const Expr& k : e.kids)
            collect(k, path, function);
    }

    void collect(const Block& b, Path& path, int function) {
        functionOf_[&b] = function;
        for (size_t i = 0; i < b.size(); ++i) {
            const Stmt& st = b[i];
            path.emplace_back(&b, i);
            for (int r : st.results)
                mention(r, path, function, true);
            if (st.kind == Stmt::Kind::Increment || st.kind == Stmt::Kind::Branch || st.kind == Stmt::Kind::Return)
                mention(st.var, path, function, false);
            forEachExpr(st, [&](const Expr& e) { collect(e, path, function); });
            if (path.size() < kMaxDepth)
                for (const Block& sub : st.blocks)
                    collect(sub, path, function);
            path.pop_back();
        }
    }

    static bool definesNamedFunction(const Stmt& st) {
        return st.kind == Stmt::Kind::Define && !st.args.empty() && st.args[0].op == Expr::Op::Function;
    }

    void place() {
        std::vector<int> order;
        for (size_t v = 0; v < uses_.size(); ++v)
            if (uses_[v].seen)
                order.push_back(int(v));
        std::sort(order.begin(), order.end(), [&](int a, int b) { return uses_[a].order < uses_[b].order; });
        std::map<int, size_t> locals;
        size_t captured = 0;
        for (int v : order) {
            Use& u = uses_[v];
            if (s_.vars[v].kept && !u.common.empty() && !u.def.empty()) {
                const int function = functionOf_[u.def.back().first];
                if (function && functionOf_[u.common.back().first] == function) {
                    while (u.common.size() > 1 && functionOf_[u.common.back().first] == function)
                        u.common.pop_back();
                    u.captured = true;
                }
            }
            if (u.common.empty())
                continue;
            auto [blockPtr, index] = u.common.back();
            size_t& count = locals[functionOf_[blockPtr]];
            if (count >= kMaxLocals || (u.captured && captured >= kMaxCaptured)) {
                u.inTable = true;
                overflow_ = true;
                continue;
            }
            ++count;
            captured += u.captured;
            declared_[blockPtr].push_back(v);
            const Stmt& first = (*blockPtr)[index];
            u.declaredInline = u.defs == 1 && u.common.size() == u.def.size() && u.common.back() == u.def.back() &&
                               (!u.selfUse || definesNamedFunction(first));
            if (!u.declaredInline)
                before_[{blockPtr, index}].push_back(v);
        }
    }

// by LeakD
    std::set<std::string> active_;
    std::map<std::string, int> next_;

    std::string allocate(const std::string& hint) {
        std::string base = isIdentifier(hint) ? hint : "value";
        int& k = next_[base];
        for (;; ++k) {
            std::string candidate = k ? base + std::to_string(k + 1) : base;
            if (!reserved_.count(candidate) && !active_.count(candidate)) {
                active_.insert(candidate);
                return candidate;
            }
        }
    }

    void release(const std::vector<int>& vars) {
        for (int v : vars) {
            const std::string& name = s_.vars[v].name;
            active_.erase(name);
            const std::string& hint = s_.vars[v].hint;
            next_[isIdentifier(hint) ? hint : "value"] = 0;
        }
    }

    void name() {
        std::set<std::string> fields;
        std::map<std::string, int> count;
        for (size_t v = 0; v < uses_.size(); ++v)
            if (uses_[v].inTable) {
                std::string base = isIdentifier(s_.vars[v].hint) ? s_.vars[v].hint : "value";
                std::string candidate = base;
                while (!fields.insert(candidate).second)
                    candidate = base + std::to_string(++count[base] + 1);
                s_.vars[v].name = "vars." + candidate;
            }
        nameBlock(s_.bodies[0].block, 0);
    }

    void nameBlock(const Block& b, int depth) {
        std::vector<int> mine;
        if (auto it = declared_.find(&b); it != declared_.end())
            mine = it->second;
        for (int v : mine)
            s_.vars[v].name = allocate(s_.vars[v].hint);
        for (const Stmt& st : b) {
            forEachExpr(st, [&](const Expr& e) { nameExpr(e, depth); });
            std::vector<int> header;
            if (st.kind == Stmt::Kind::Loop)
                for (int r : st.results) {
                    s_.vars[r].name = allocate(s_.vars[r].hint);
                    header.push_back(r);
                }
            if (st.kind == Stmt::Kind::Loop && st.var >= 0 && !s_.vars[st.var].local && s_.vars[st.var].hint != "_") {
                s_.vars[st.var].name = allocate(s_.vars[st.var].hint);
                header.push_back(st.var);
            }
            if (depth < kMaxDepth)
                for (const Block& sub : st.blocks)
                    nameBlock(sub, depth + 1);
            release(header);
        }
        release(mine);
    }

// Discord: prostone_hel - leakd.fr
    void nameExpr(const Expr& e, int depth) {
        if (e.op == Expr::Op::Function && e.body >= 0 && depth < kMaxDepth) {
            Body& body = s_.bodies[e.body];
            for (int p : body.params)
                s_.vars[p].name = allocate(s_.vars[p].hint);
            nameBlock(body.block, depth + 1);
            release(body.params);
        }
        for (const Expr& k : e.kids)
            nameExpr(k, depth);
    }

    const std::string& nameOf(int var) const {
        static const std::string unused = "_";
        return var < 0 || s_.vars[var].name.empty() ? unused : s_.vars[var].name;
    }

    static std::string tabs(int n) { return std::string(size_t(std::max(n, 0)), '\t'); }

    std::string prefix(const Expr& e, int indent) {
        std::string out = expr(e, indent);
        bool plain = e.op == Expr::Op::Var || e.op == Expr::Op::Field || e.op == Expr::Op::Index ||
                     e.op == Expr::Op::Construct || e.op == Expr::Op::Invoke ||
                     (e.op == Expr::Op::Code && e.text != "nil" && e.text != "true" && e.text != "false" &&
                         !e.text.empty() && (std::isalpha(static_cast<unsigned char>(e.text[0])) || e.text[0] == '_'));
        return plain && e.note.empty() ? out : "(" + out + ")";
    }

    static std::string bracketed(const std::string& key) {
        return !key.empty() && key[0] == '[' ? "[ " + key + " ]" : "[" + key + "]";
    }

    std::string linear(const Expr& e, int indent) {
        const std::string v = e.kids.empty() ? nameOf(e.var) : prefix(e.kids[0], indent);
        if (e.num == 1)
            return e.add == 0 ? v : v + (e.add > 0 ? " + " : " - ") + numberText(std::abs(e.add));
        if (e.num == -1 && e.add != 0)
            return numberText(e.add) + " - " + v;
        std::string product = v + " * " + numberText(std::abs(e.num));
        if (e.num > 0)
            return e.add == 0 ? product : product + (e.add > 0 ? " + " : " - ") + numberText(std::abs(e.add));
        return e.add == 0 ? v + " * " + numberText(e.num) : numberText(e.add) + " - " + product;
    }

    std::string list(const std::vector<Expr>& values, int indent) {
        std::string out;
        for (size_t i = 0; i < values.size(); ++i) {
            if (i)
                out += ", ";
            out += expr(values[i], indent);
            if (out.size() > kMaxBytes)
                break;
        }
        return out;
    }

// by LeakD - leakd.fr
    std::string expr(const Expr& e, int indent) {
        std::string out;
        switch (e.op) {
        case Expr::Op::Code: out = e.text; break;
        case Expr::Op::Number: out = numberText(e.num); break;
        case Expr::Op::String: out = stringLiteral(e.text); break;
        case Expr::Op::Var: out = nameOf(e.var); break;
        case Expr::Op::Field:
            out = prefix(e.kids[0], indent);
            out += isIdentifier(e.text) ? "." + e.text : bracketed(quote(e.text));
            break;
        case Expr::Op::Index: out = prefix(e.kids[0], indent) + bracketed(expr(e.kids[1], indent)); break;
        case Expr::Op::Construct: out = e.text + "(" + list(e.kids, indent) + ")"; break;
        case Expr::Op::Invoke:
            out = prefix(e.kids[0], indent) + "(" + list(std::vector<Expr>(e.kids.begin() + 1, e.kids.end()), indent) + ")";
            break;
        case Expr::Op::Table: return table(e, indent);
        case Expr::Op::Function: return function(e, indent);
        case Expr::Op::Source: out = fromSource(e, indent); break;
        case Expr::Op::Linear: out = linear(e, indent); break;
        case Expr::Op::Concat:
            for (const Expr& k : e.kids) {
                if (k.op == Expr::Op::String && k.text.empty())
                    continue;
                if (!out.empty())
                    out += " .. ";
                const bool number = k.op == Expr::Op::Invoke && k.kids.size() == 2 && k.kids[0].op == Expr::Op::Code && k.kids[0].text == "tostring" && k.kids[1].op == Expr::Op::Linear &&
                                    std::count_if(e.kids.begin(), e.kids.end(), [](const Expr& o) { return o.op != Expr::Op::String || !o.text.empty(); }) > 1;
                out += expr(number ? k.kids[1] : k, indent);
            }
            break;
        case Expr::Op::Not:
            if (const Expr& k = e.kids[0]; k.op == Expr::Op::Equals)
                out = expr(k.kids[0], indent) + " ~= " + expr(k.kids[1], indent);
            else
                out = k.op == Expr::Op::Or ? "not (" + expr(k, indent) + ")" : "not " + expr(k, indent);
            break;
        case Expr::Op::Equals: out = expr(e.kids[0], indent) + " == " + expr(e.kids[1], indent); break;
        case Expr::Op::Above: out = expr(e.kids[0], indent) + " > " + expr(e.kids[1], indent); break;
        case Expr::Op::Or:
            for (const Expr& k : e.kids)
                out += (out.empty() ? "" : " or ") + expr(k, indent);
            break;
        case Expr::Op::Size: out = "#" + prefix(e.kids[0], indent); break;
        case Expr::Op::None: break;
        }
        if (!e.note.empty())
            out += " --[[ " + commentText(e.note) + " ]]";
        return out;
    }

// leakd.fr
    std::string table(const Expr& e, int indent) {
        std::vector<std::string> items;
        size_t length = 0;
        bool multiline = false;
        for (size_t i = 0; i + 1 < e.kids.size() && length < kMaxBytes; i += 2) {
            const Expr& key = e.kids[i];
            std::string item;
            if (key.op == Expr::Op::String && key.note.empty() && isIdentifier(key.text))
                item = key.text + " = ";
            else if (key.op != Expr::Op::None)
                item = bracketed(expr(key, indent + 1)) + " = ";
            item += expr(e.kids[i + 1], indent + 1);
            length += item.size() + 2;
            multiline = multiline || item.find('\n') != std::string::npos;
            items.push_back(std::move(item));
        }
        std::string note = e.note.empty() ? std::string() : "--[[ " + commentText(e.note) + " ]]";
        if (items.empty())
            return note.empty() ? "{}" : "{ " + note + " }";
        std::string out = "{";
        bool split = multiline || length > kInlineTable;
        const bool filled = split && !multiline && (e.dense || (items.size() > kManyItems && e.kids[0].op != Expr::Op::String && length / items.size() < kFilledLine / 4));
        size_t column = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            if (filled) {
                if (!column || column + items[i].size() > kFilledLine) {
                    out += "\n" + tabs(indent + 1);
                    column = 0;
                } else {
                    out += ' ';
                }
                out += items[i] + ",";
                column += items[i].size() + 2;
            } else if (split)
                out += "\n" + tabs(indent + 1) + items[i] + ",";
            else
                out += (i ? ", " : "") + items[i];
        }
        if (!note.empty())
            out += (split ? "\n" + tabs(indent + 1) : " ") + note;
        if (split)
            out += "\n" + tabs(indent);
        return out + "}";
    }

// by Prostone
    std::string parameters(const Body& body) {
        std::string out;
        for (int p : body.params)
            out += (out.empty() ? "" : ", ") + nameOf(p);
        if (body.vararg)
            out += out.empty() ? "..." : ", ...";
        return "(" + out + ")";
    }

    std::string functionRest(const Body& body, int indent) {
        std::string out = parameters(body);
        if (depth_ >= kMaxDepth)
            return out + " --[[ too deep ]] end";
        if (body.block.empty() && body.executed && !body.reads.empty()) {
            std::string read;
            for (const Body::Read& r : body.reads) {
                const std::string of = r.var < 0 ? "" : nameOf(r.var);
                if (of != "_")
                    read += (read.empty() ? "" : ", ") + (of.empty() ? "" : of + ".") + r.member + (r.value.empty() ? "" : " (" + r.value + ")");
            }
            if (read.empty())
                read = "values";
            out += "\n";
            for (const std::string& line : body.lead)
                out += tabs(indent + 1) + "-- " + line + "\n";
            return out + tabs(indent + 1) + "-- only read " + read + "\n" +
                   tabs(indent) + "end";
        }
        if (body.block.empty() && body.lead.empty())
            return out + (body.executed  ? " --[[ nothing seen ]] end"
                          : body.spawned ? " --[[ nothing seen ]] end"
                                         : " --[[ never ran ]] end");
        out += "\n";
        for (const std::string& line : body.lead)
            out += tabs(indent + 1) + "-- " + line + "\n";
        ++depth_;
        block(out, body.block, indent + 1);
        --depth_;
        return out + tabs(indent) + "end";
    }

    std::string function(const Expr& e, int indent) {
        if (e.body < 0)
            return "function(...) --[[ " + commentText(e.note.empty() ? "unknown" : e.note) + " ]] end";
        return "function" + functionRest(s_.bodies[e.body], indent);
    }

// made by Prostone - leakd.fr
    std::string call(const Stmt& st, int indent) {
        std::string target = prefix(st.target, indent);
        if (st.method.empty())
            return target + "(" + list(st.args, indent) + ")";
        if (isIdentifier(st.method))
            return target + ":" + st.method + "(" + list(st.args, indent) + ")";
        std::string args = list(st.args, indent);
        return target + bracketed(quote(st.method)) + "(" + target + (args.empty() ? "" : ", " + args) + ")";
    }

    static std::string wrapped(const std::string& statement, int indent) {
        if (statement.find('\n') == std::string::npos)
            return "pcall(function() " + statement + " end)";
        std::string inner;
        for (char c : statement) {
            inner += c;
            if (c == '\n')
                inner += '\t';
        }
        if (statement.find("[[") != std::string::npos || statement.find("[=") != std::string::npos)
            inner = statement;
        return "pcall(function()\n" + tabs(indent + 1) + inner + "\n" + tabs(indent) + "end)";
    }

    static std::string separated(const std::string& statement) {
        return !statement.empty() && statement[0] == '(' ? "do " + statement + " end" : statement;
    }

    bool inlineHere(int var) const { return var >= 0 && uses_[var].declaredInline; }

    std::string callStatement(const Stmt& st, int indent, std::string& extra) {
        std::string text = call(st, indent);
        std::string names;
        bool anyInline = false, allInline = true;
        for (int r : st.results) {
            names += (names.empty() ? "" : ", ") + nameOf(r);
            if (r >= 0) {
                anyInline = anyInline || inlineHere(r);
                allInline = allInline && inlineHere(r);
            }
        }
        if (st.protect) {
            if (st.direct) {
                std::string function = prefix(st.target, indent);
                std::string args = list(st.args, indent);
                if (!st.method.empty()) {
                    args = function + (args.empty() ? "" : ", " + args);
                    function += isIdentifier(st.method) ? "." + st.method : bracketed(quote(st.method));
                }
                text = "pcall(" + function + (args.empty() ? "" : ", " + args) + ")";
                if (names.empty())
                    return text;
            }
            if (names.empty())
                return wrapped(text, indent);
            std::string protectedCall = st.direct ? text : "pcall(function() return " + text + " end)";
            if (anyInline && allInline)
                return "local ok, " + names + " = " + protectedCall;
            for (int r : st.results)
                if (inlineHere(r))
                    extra += tabs(indent) + "local " + nameOf(r) + "\n";
            return names + " = select(2, " + protectedCall + ")";
        }
        if (names.empty())
            return text;
        if (anyInline && allInline)
            return "local " + names + " = " + text;
        for (int r : st.results)
            if (inlineHere(r))
                extra += tabs(indent) + "local " + nameOf(r) + "\n";
        return names + " = " + text;
    }

// LeakD Env Logger
    std::string registers(const Stmt& st, int indent) {
        std::string names, values;
        for (size_t i = 0; i < st.frame.size(); ++i) {
            names += (i ? ", " : "") + ("register" + std::to_string(i + 1));
            values += (i ? ", " : "") + expr(st.frame[i], indent);
        }
        return tabs(indent) + "local " + names + "\n" + tabs(indent) + names + " = " + values + "\n";
    }

    void framed(std::string& out, const Stmt& st, int indent) {
        const std::string body = "function()\n" + registers(st, indent + 1) + tabs(indent + 1) + call(st, indent + 1) + "\n" + tabs(indent) + "end";
        line(out, indent, st.protect ? "pcall(" + body + ")" : "do (" + body + ")() end", st.note);
    }

    void nestedCall(std::string& out, const Stmt& st, int indent) {
        std::string extra;
        std::string statement = st.protect && st.direct ? callStatement(st, indent + st.depth, extra)
                                                       : call(st, indent + st.depth);
        std::string outermost = "function()\n" + (st.frame.empty() ? std::string() : registers(st, indent + 1));
        if (!st.frame.empty() && st.depth > 1)
            outermost.insert(outermost.size() - 1, ";");
        std::string body = (st.depth == 1 ? outermost : "function()\n") + tabs(indent + st.depth) + statement + "\n";
        for (int i = st.depth - 1; i >= 1; --i)
            body = (i == 1 ? outermost : "function()\n") + tabs(indent + i) + "(" + body + tabs(indent + i) + "end)()\n";
        body += tabs(indent) + "end";
        std::string note = st.note;
        line(out, indent, (st.protect && !st.direct) || st.underNative ? "pcall(" + body + ")" : "do (" + body + ")() end", note);
    }

    std::string condition(const Stmt& st, size_t c, bool ordered) {
        const std::string& n = nameOf(st.var);
        if (!st.callers.empty())
            return (st.callers[c] ? "" : "not ") + n;
        if (!st.names.empty()) {
            std::string out;
            for (const std::string& name : st.names[c])
                out += (out.empty() ? "" : " or ") + n + " == " + quote(name);
            return out;
        }
        auto [from, to] = st.ranges[c];
        if (to < 0)
            return n + " % " + std::to_string(-to) + " == " + std::to_string(from % -to);
        if (from == to)
            return n + " == " + std::to_string(from);
        if (from == 1 || (ordered && c > 0))
            return n + " <= " + std::to_string(to);
        return n + " >= " + std::to_string(from) + " and " + n + " <= " + std::to_string(to);
    }

// by LeakD
    void line(std::string& out, int indent, const std::string& text, const std::string& note = {}) {
        out += tabs(indent);
        if (note.empty()) {
            out += text;
        } else {
            size_t firstEnd = text.find('\n');
            if (firstEnd == std::string::npos || text.find("[[") < firstEnd || text.find("[=") < firstEnd)
                out += text + " -- " + note;
            else
                out += text.substr(0, firstEnd) + " -- " + note + text.substr(firstEnd);
        }
        out += '\n';
        bytes_ += text.size() < 4096 ? text.size() : 4096;
    }

    const Block& together(const Stmt& st, std::string& when, std::string& note, int indent) {
        const Block* body = &st.blocks[0];
        bool either = st.kind == Stmt::Kind::Cases && st.args[0].op == Expr::Op::Or;
        while (body->size() == 1) {
            const Stmt& inner = (*body)[0];
            const bool question = inner.kind == Stmt::Kind::If;
            if ((!question && inner.kind != Stmt::Kind::Cases) || inner.blocks.size() != 1 || !inner.lead.empty() || before_.count({body, 0}))
                break;
            std::string more = question ? (inner.answer == 0 ? "not " : "") + call(inner, indent) : expr(inner.args[0], indent);
            if (when == "true") {
                when = std::move(more);
                either = !question && inner.args[0].op == Expr::Op::Or;
            } else if (more != "true") {
                if (!question && inner.args[0].op == Expr::Op::Or)
                    more = "(" + more + ")";
                when = (either ? "(" + when + ")" : when) + " and " + more;
                either = false;
            }
            if (note.empty())
                note = question ? inner.note.str() : inner.caseNotes[0];
            body = &inner.blocks[0];
        }
        return *body;
    }

    void statement(std::string& out, const Stmt& st, int indent, bool last) {
        for (const std::string& lead : st.lead)
            line(out, indent, "-- " + lead);
        switch (st.kind) {
        case Stmt::Kind::Comment: return;
        case Stmt::Kind::Define: {
            if (st.results.size() > 1) {
                std::string names;
                bool declare = true;
                for (int r : st.results) {
                    names += (names.empty() ? "" : ", ") + nameOf(r);
                    declare = declare && inlineHere(r);
                }
                if (!declare)
                    for (int r : st.results)
                        if (inlineHere(r))
                            line(out, indent, "local " + nameOf(r));
                line(out, indent, (declare ? "local " : "") + names + " = " + expr(st.args[0], indent), st.note);
                return;
            }
            int var = st.results[0];
            if (declaresAsIs(st, var)) {
                std::string declarations, name, rest;
                log::parseFunctionDefinition(st.args[0].text, declarations, name, rest);
                line(out, indent, "local function " + name + code::indented(rest, "", tabs(indent)), st.note);
                return;
            }
            if (definesNamedFunction(st) && st.args[0].body >= 0 && inlineHere(var)) {
                line(out, indent, "local function " + nameOf(var) + functionRest(s_.bodies[st.args[0].body], indent), st.note);
                return;
            }
            std::string value = expr(st.args[0], indent);
            line(out, indent, (inlineHere(var) ? "local " : "") + nameOf(var) + " = " + value, st.note);
            return;
        }
        case Stmt::Kind::Assign: {
            std::string text = expr(st.target, indent) + " = " + expr(st.args[0], indent);
            if (st.protect)
                text = wrapped(text, indent);
            line(out, indent, separated(text), st.note);
            return;
        }
        case Stmt::Kind::Call: {
            if (!st.frame.empty() && !st.depth) {
                framed(out, st, indent);
                return;
            }
            if (st.depth > 0) {
                nestedCall(out, st, indent);
                return;
            }
            std::string extra;
            std::string text = callStatement(st, indent, extra);
            out += extra;
            if (st.detached)
                text = "coroutine.wrap(function() " + text + " end)()";
            std::string note = st.note;
            if (st.detached)
                note += std::string(note.empty() ? "" : "; ") + "in a coroutine";
            if (st.suspended && !st.more)
                note += std::string(note.empty() ? "" : "; ") + "never returned";
            line(out, indent, separated(text), note);
            return;
        }
        case Stmt::Kind::Return: {
            std::string text = st.var >= 0 ? "return " + nameOf(st.var) + "(" + list(st.args, indent) + ")"
                                           : st.args.empty() ? "return" : "return " + list(st.args, indent);
            line(out, indent, last ? text : "do " + text + " end", st.note);
            return;
        }
        case Stmt::Kind::Increment: line(out, indent, nameOf(st.var) + " += 1", st.note); return;
        case Stmt::Kind::Cases: {
            for (size_t c = 0; c < st.blocks.size(); ++c) {
                const Block* body = &st.blocks[c];
                std::string note = st.caseNotes[c];
                if (st.args[c].op == Expr::Op::None) {
                    line(out, indent, "else", note);
                } else {
                    std::string when = expr(st.args[c], indent);
                    if (st.blocks.size() == 1)
                        body = &together(st, when, note, indent);
                    line(out, indent, (c ? "elseif " : "if ") + when + " then", note);
                }
                block(out, *body, indent + 1);
            }
            line(out, indent, "end");
            return;
        }
        case Stmt::Kind::If: {
            std::string when = (st.answer == 0 ? "not " : "") + call(st, indent), note = st.note;
            const Block& body = st.blocks.size() == 1 ? together(st, when, note, indent) : st.blocks[0];
            line(out, indent, "if " + when + " then", note);
            block(out, body, indent + 1);
            if (st.blocks.size() > 1) {
                line(out, indent, "else");
                block(out, st.blocks[1], indent + 1);
            }
            line(out, indent, "end");
            return;
        }
        case Stmt::Kind::Loop: {
            std::string header;
            if (st.loop == Stmt::LoopKind::While)
                header = "while true do";
            else if (st.loop == Stmt::LoopKind::Each)
                header = "for " + (st.results.empty() ? "_" : nameOf(st.results[0])) + ", " + nameOf(st.var) + " in " + expr(st.args[0], indent) + " do";
            else
                header = "for " + nameOf(st.var) + " = " + list(st.args, indent) + " do";
            line(out, indent, header, st.note);
            block(out, st.blocks[0], indent + 1);
            line(out, indent, "end");
            return;
        }
        case Stmt::Kind::Branch: {
            if (!st.callers.empty()) {
                const Stmt* inner = st.blocks.size() == 1 && st.blocks[0].size() == 1 ? &st.blocks[0][0] : nullptr;
                if (inner && inner->kind == Stmt::Kind::Branch && inner->names.size() == 1 && inner->lead.empty() &&
                    !before_.count({&st.blocks[0], 0})) {
                    std::string which = condition(*inner, 0, false);
                    if (inner->names[0].size() > 1)
                        which = "(" + which + ")";
                    line(out, indent, "if " + condition(st, 0, false) + " and " + which + " then", inner->caseNotes[0]);
                    block(out, inner->blocks[0], indent + 1);
                } else {
                    for (size_t c = 0; c < st.blocks.size(); ++c) {
                        line(out, indent, c ? "else" : "if " + condition(st, c, false) + " then");
                        block(out, st.blocks[c], indent + 1);
                    }
                }
                line(out, indent, "end");
                return;
            }
            if (!st.names.empty()) {
                for (size_t c = 0; c < st.blocks.size(); ++c) {
                    line(out, indent, (c ? "elseif " : "if ") + condition(st, c, false) + " then", st.caseNotes[c]);
                    block(out, st.blocks[c], indent + 1);
                }
                line(out, indent, "end");
                return;
            }
            bool printed = false, skipped = false;
            for (size_t c = 0; c < st.blocks.size(); ++c) {
                if (st.blocks[c].empty()) {
                    skipped = true;
                    continue;
                }
                if (printed && !skipped && c + 1 == st.blocks.size() && st.ranges[c].second < 0)
                    line(out, indent, "else");
                else
                    line(out, indent, (printed ? "elseif " : "if ") + condition(st, c, !skipped) + " then",
                        c < st.caseNotes.size() && !st.caseNotes[c].empty() ? st.caseNotes[c] : printed ? std::string() : st.note.str());
                block(out, st.blocks[c], indent + 1);
                printed = true;
            }
            if (printed)
                line(out, indent, "end");
            return;
        }
        }
    }

// Discord: prostone_hel - leakd.fr
    void fillHeap(std::string& out, int indent) {
        line(out, indent, "-- memory was full");
        line(out, indent, "local ballast = table.create(4096)");
        line(out, indent, "pcall(function()");
        line(out, indent + 1, "local size, held = 0, 0");
        line(out, indent + 1, "local function fill()");
        line(out, indent + 2, "local piece = buffer.create(size)");
        line(out, indent + 2, "held += 1");
        line(out, indent + 2, "ballast[held] = piece");
        line(out, indent + 1, "end");
        line(out, indent + 1, "for _, each in {16777216, 1048576, 65536, 4096, 1024} do");
        line(out, indent + 2, "size = each");
        line(out, indent + 2, "while pcall(fill) do end");
        line(out, indent + 1, "end");
        line(out, indent, "end)");
    }

    void block(std::string& out, const Block& b, int indent) {
        if (indent > kMaxDepth) {
            line(out, indent, "-- too deep");
            return;
        }
        for (size_t i = 0; i < b.size(); ++i) {
            if (statements_ >= kMaxStatements || bytes_ >= kMaxBytes) {
                line(out, indent, "-- " + std::to_string(b.size() - i) + " more not shown");
                return;
            }
            ++statements_;
            if (auto it = before_.find({&b, i}); it != before_.end()) {
                std::string names;
                for (int v : it->second)
                    names += (names.empty() ? "" : ", ") + nameOf(v);
                line(out, indent, "local " + names);
            }
            bool exhausted = b[i].exhausted;
            if (exhausted && (i == 0 || !b[i - 1].exhausted))
                fillHeap(out, indent);
            statement(out, b[i], indent, i + 1 == b.size());
            if (b[i].more)
                line(out, indent, "-- and " + std::to_string(b[i].more / b[i].waits) + " more rounds like those above");
            if (exhausted && (i + 1 == b.size() || !b[i + 1].exhausted))
                line(out, indent, "ballast = nil");
        }
    }
};

// by LeakD - leakd.fr
}

std::string render(Script& script) {
    return Renderer(script).run();
}

}
