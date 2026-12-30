// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "Luau/Ast.h"
#include "Luau/Lexer.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace rbx::exec::closures {
namespace {

using namespace Luau;

constexpr int kMaxNesting = 150;
constexpr size_t kMaxText = 16u << 20;

struct Survey : AstVisitor {
    std::vector<AstExprFunction*> functions;
    std::set<AstLocal*> written, captured;

    void writes(AstExpr* target) {
        if (AstExprLocal* local = target->as<AstExprLocal>())
            written.insert(local->local);
    }
    bool visit(AstExprFunction* node) override {
        node->body->visit(this);
        functions.push_back(node);
        return false;
    }
    bool visit(AstStatTypeFunction*) override { return false; }
    bool visit(AstExprLocal* node) override {
        if (node->upvalue)
            captured.insert(node->local);
        return true;
    }
    bool visit(AstStatAssign* node) override {
        for (AstExpr* target : node->vars)
            writes(target);
        return true;
    }
    bool visit(AstStatCompoundAssign* node) override {
        writes(node->var);
        return true;
    }
    bool visit(AstStatFunction* node) override {
        writes(node->name);
        return true;
    }
};

// made by Prostone - leakd.fr
struct Upvalues : AstVisitor {
    const AstExprFunction* function;
    std::vector<AstLocal*> list;
    explicit Upvalues(const AstExprFunction* f) : function(f) {}
    bool visit(AstExprLocal* node) override {
        if (node->upvalue && node->local->functionDepth < function->functionDepth &&
            std::find(list.begin(), list.end(), node->local) == list.end())
            list.push_back(node->local);
        return true;
    }
};

struct Writer {
    const std::string& source;
    const Survey& survey;
    uint64_t address;
    std::map<AstLocal*, std::string> names;
    int counter = 0, nesting = 0;
    size_t written = 0;
    std::vector<size_t> lines{0};

    Writer(const std::string& text, const Survey& s, uint64_t firstAddress) : source(text), survey(s), address(firstAddress) {
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n')
                lines.push_back(i + 1);
    }

    std::string slice(const Location& at) const {
        auto offset = [&](const Position& p) {
            return p.line < lines.size() ? std::min(source.size(), lines[p.line] + p.column) : source.size();
        };
        const size_t from = offset(at.begin), to = offset(at.end);
        return to > from ? source.substr(from, to - from) : std::string();
    }

    std::string unnamed() {
        const std::string name = "UNNAMED_" + std::to_string(address);
        address += 48;
        return name;
    }
    const std::string& nameOf(AstLocal* local) {
        std::string& name = names[local];
        if (name.empty())
            name = unnamed();
        return name;
    }
    void declare(AstLocal* local, char kind) {
        names[local] = (survey.captured.count(local) ? 'u' : kind) + std::to_string(++counter);
    }

// LeakD Env Logger
    static std::string margin(int depth) { return std::string(size_t(depth) * 4, ' '); }

    static std::string quoted(const char* data, size_t size) {
        std::string out = "\"";
        for (size_t i = 0; i < size; ++i) {
            const unsigned char c = static_cast<unsigned char>(data[i]);
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 32 || c == 127) {
                    char code[8];
                    std::snprintf(code, sizeof code, "\\%03d", c);
                    out += code;
                } else {
                    out += char(c);
                }
            }
        }
        return out + "\"";
    }
    static std::string number(double value) {
        char text[40];
        for (int digits = 15; digits <= 17; ++digits) {
            std::snprintf(text, sizeof text, "%.*g", digits, value);
            if (std::strtod(text, nullptr) == value)
                break;
        }
        return text;
    }

    std::string join(const AstArray<AstExpr*>& list, int depth) {
        std::string out;
        for (AstExpr* e : list)
            out += (out.empty() ? "" : ", ") + expression(e, depth);
        return out;
    }

    std::string table(AstExprTable* node, int depth) {
        if (node->items.size == 0)
            return "{}";
        const bool plain = std::all_of(node->items.begin(), node->items.end(),
            [](const AstExprTable::Item& item) { return item.kind == AstExprTable::Item::Kind::List && !item.value->is<AstExprFunction>(); });
        std::string out = plain ? "{ " : "{\n";
        for (size_t i = 0; i < node->items.size; ++i) {
            const AstExprTable::Item& item = node->items.data[i];
            const char* after = i + 1 < node->items.size ? "," : "";
            if (!plain)
                out += margin(depth + 1);
            if (item.kind == AstExprTable::Item::Kind::Record) {
                const AstArray<char>& key = item.key->as<AstExprConstantString>()->value;
                out += std::string(key.data, key.size) + " = ";
            } else if (item.kind == AstExprTable::Item::Kind::General) {
                out += "[" + expression(item.key, depth + 1) + "] = ";
            }
            out += expression(item.value, depth + 1) + after + (plain ? " " : "\n");
        }
        return out + (plain ? "" : margin(depth)) + "}";
    }

// by LeakD
    std::string function(AstExprFunction* node, int depth) {
        std::string head = "(";
        auto add = [&](const std::string& name) { head += (head.size() > 1 ? ", " : "") + name; };
        if (node->self) {
            declare(node->self, 'p');
            add(names[node->self]);
        }
        for (AstLocal* argument : node->args) {
            declare(argument, 'p');
            add(names[argument]);
        }
        if (node->vararg)
            add("...");
        std::string out = head + ") -- Line: " + std::to_string(node->location.begin.line + 1) + "\n";
        Upvalues upvalues(node);
        node->body->visit(&upvalues);
        if (!upvalues.list.empty()) {
            out += margin(depth + 1) + "-- upvalues: ";
            for (size_t i = 0; i < upvalues.list.size(); ++i) {
                AstLocal* local = upvalues.list[i];
                const bool copied = local->functionDepth + 1 == node->functionDepth && !survey.written.count(local);
                out += (i ? ", " : "") + nameOf(local) + (copied ? " (copy)" : " (ref)");
            }
            out += "\n";
        }
        return out + block(node->body, depth + 1) + margin(depth) + "end";
    }

    std::string expression(AstExpr* node, int depth) {
        if (++nesting > kMaxNesting) {
            --nesting;
            return "...";
        }
        std::string out = written < kMaxText ? expressionText(node, depth) : std::string("...");
        --nesting;
        return out;
    }

    std::string expressionText(AstExpr* node, int depth) {
        if (auto* e = node->as<AstExprGroup>())
            return "(" + expression(e->expr, depth) + ")";
        if (node->is<AstExprConstantNil>())
            return "nil";
        if (auto* e = node->as<AstExprConstantBool>())
            return e->value ? "true" : "false";
        if (auto* e = node->as<AstExprConstantNumber>())
            return number(e->value);
        if (auto* e = node->as<AstExprConstantString>())
            return quoted(e->value.data, e->value.size);
        if (auto* e = node->as<AstExprLocal>())
            return nameOf(e->local);
        if (auto* e = node->as<AstExprGlobal>())
            return e->name.value;
        if (node->is<AstExprVarargs>())
            return "...";
        if (auto* e = node->as<AstExprCall>()) {
            std::string called;
            if (auto* method = e->self ? e->func->as<AstExprIndexName>() : nullptr)
                called = expression(method->expr, depth) + ":" + method->index.value;
            else
                called = expression(e->func, depth);
            return called + "(" + join(e->args, depth) + ")";
        }
        if (auto* e = node->as<AstExprIndexName>())
            return expression(e->expr, depth) + "." + e->index.value;
        if (auto* e = node->as<AstExprIndexExpr>()) {
            std::string out = expression(e->expr, depth) + "[";
            out += expression(e->index, depth);
            return out + "]";
        }
        if (auto* e = node->as<AstExprFunction>())
            return "function" + function(e, depth);
        if (auto* e = node->as<AstExprTable>())
            return table(e, depth);
        if (auto* e = node->as<AstExprUnary>())
            return toString(e->op) + (e->op == AstExprUnary::Op::Not ? " " : "") + expression(e->expr, depth);
        if (auto* e = node->as<AstExprBinary>()) {
            const std::string left = expression(e->left, depth);
            return left + " " + toString(e->op) + " " + expression(e->right, depth);
        }
        if (auto* e = node->as<AstExprTypeAssertion>())
            return expression(e->expr, depth);
        if (auto* e = node->as<AstExprIfElse>()) {
            std::string out = "if " + expression(e->condition, depth);
            out += " then " + expression(e->trueExpr, depth);
            out += " else " + expression(e->falseExpr, depth);
            return out;
        }
        if (auto* e = node->as<AstExprInterpString>()) {
            std::string text;
            for (size_t i = 0; i < e->strings.size; ++i) {
                for (char c : e->strings.data[i])
                    text += c == '%' ? std::string("%%") : std::string(1, c);
                if (i + 1 < e->strings.size)
                    text += "%*";
            }
            return "(" + quoted(text.data(), text.size()) + "):format(" + join(e->expressions, depth) + ")";
        }
        return slice(node->location);
    }

// Discord: prostone_hel - leakd.fr
    std::string loop(const std::string& head, AstStatBlock* body, int depth) {
        return head + " do\n" + block(body, depth + 1) + margin(depth) + "end;";
    }

    void declareLoop(AstLocal* local, const char* name) {
        std::string shown = name;
        for (int n = 2; std::any_of(loopNames.begin(), loopNames.end(), [&](const std::string& used) { return used == shown; }); ++n)
            shown = name + std::to_string(n);
        names[local] = shown;
        loopNames.push_back(shown);
    }
    std::vector<std::string> loopNames;

    std::string branches(AstStatIf* node, int depth) {
        std::string out;
        for (const char* word = "if ";; word = "elseif ") {
            out += word + expression(node->condition, depth) + " then\n";
            out += block(node->thenbody, depth + 1);
            if (AstStatIf* next = node->elsebody ? node->elsebody->as<AstStatIf>() : nullptr) {
                out += margin(depth);
                node = next;
                continue;
            }
            if (AstStatBlock* last = node->elsebody ? node->elsebody->as<AstStatBlock>() : nullptr)
                out += margin(depth) + "else\n" + block(last, depth + 1);
            return out + margin(depth) + "end;";
        }
    }

    std::string statement(AstStat* node, int depth) {
        if (auto* s = node->as<AstStatBlock>())
            return "do\n" + block(s, depth + 1) + margin(depth) + "end;";
        if (auto* s = node->as<AstStatIf>(); s && !s->conditionLocal)
            return branches(s, depth);
        if (auto* s = node->as<AstStatWhile>())
            return loop("while " + expression(s->condition, depth), s->body, depth);
        if (auto* s = node->as<AstStatRepeat>()) {
            const std::string body = block(s->body, depth + 1);
            return "repeat\n" + body + margin(depth) + "until " + expression(s->condition, depth) + ";";
        }
        if (node->is<AstStatBreak>())
            return "break;";
        if (node->is<AstStatContinue>())
            return "continue;";
        if (auto* s = node->as<AstStatReturn>())
            return s->list.size ? "return " + join(s->list, depth) + ";" : "return;";
        if (auto* s = node->as<AstStatExpr>())
            return expression(s->expr, depth) + ";";
        if (auto* s = node->as<AstStatLocal>()) {
            const std::string values = join(s->values, depth);
            std::string out;
            for (AstLocal* local : s->vars) {
                declare(local, 'v');
                out += (out.empty() ? "local " : ", ") + names[local];
            }
            return out + (values.empty() ? "" : " = " + values) + ";";
        }
        if (auto* s = node->as<AstStatLocalFunction>()) {
            names[s->name] = s->name->name.value;
            return "local function " + names[s->name] + function(s->func, depth) + ";";
        }
        if (auto* s = node->as<AstStatFunction>()) {
            const std::string name = expression(s->name, depth);
            return "function " + name + function(s->func, depth) + ";";
        }
        if (auto* s = node->as<AstStatFor>()) {
            std::string head = " = " + expression(s->from, depth);
            head += ", " + expression(s->to, depth);
            if (s->step)
                head += ", " + expression(s->step, depth);
            const size_t used = loopNames.size();
            declareLoop(s->var, "i");
            std::string out = loop("for " + names[s->var] + head, s->body, depth);
            loopNames.resize(used);
            return out;
        }
        if (auto* s = node->as<AstStatForIn>()) {
            const std::string values = join(s->values, depth);
            const size_t used = loopNames.size();
            std::string head;
            for (size_t i = 0; i < s->vars.size; ++i) {
                if (i < 2)
                    declareLoop(s->vars.data[i], i ? "v" : "i");
                else
                    declare(s->vars.data[i], 'v');
                head += (i ? ", " : "for ") + names[s->vars.data[i]];
            }
            std::string out = loop(head + " in " + values, s->body, depth);
            loopNames.resize(used);
            return out;
        }
        if (auto* s = node->as<AstStatAssign>()) {
            const std::string targets = join(s->vars, depth);
            return targets + " = " + join(s->values, depth) + ";";
        }
        if (auto* s = node->as<AstStatCompoundAssign>()) {
            const std::string target = expression(s->var, depth);
            return target + " = " + target + " " + toString(s->op) + " " + expression(s->value, depth) + ";";
        }
        if (node->is<AstStatTypeAlias>() || node->is<AstStatTypeFunction>())
            return {};
        return slice(node->location) + ";";
    }

// by LeakD - leakd.fr
    std::string block(AstStatBlock* node, int depth) {
        std::string out;
        bool tall = false;
        for (AstStat* s : node->body) {
            if (written > kMaxText)
                break;
            const std::string text = statement(s, depth);
            if (text.empty())
                continue;
            const bool tallToo = text.find('\n') != std::string::npos;
            if (!out.empty() && (tall || tallToo))
                out += "\n";
            tall = tallToo;
            out += margin(depth) + text + "\n";
            written += text.size();
        }
        return out;
    }
};

}

std::string decompiled(lua_State* L, const std::string& source, int number) {
    Allocator allocator;
    AstNameTable table(allocator);
    ParseResult parsed = Parser::parse(source.data(), source.size(), table, allocator, ParseOptions());
    if (!parsed.errors.empty() || !parsed.root)
        return "Decompilation failed";
    Survey survey;
    parsed.root->visit(&survey);
    uint64_t& random = stateOf(L).random;
    random = random * 6364136223846793005ull + 1442695040888963407ull;
    Writer writer(source, survey, 1000000000000ull + (random >> 34) * 8);
    AstStatBlock* body = number >= 0 && size_t(number) < survey.functions.size() ? survey.functions[size_t(number)]->body : parsed.root;
    std::string out = writer.block(body, 0);
    if (out.empty())
        return "-- (empty script; the compiled main function has no statements)";
    out.pop_back();
    return out;
}

}
