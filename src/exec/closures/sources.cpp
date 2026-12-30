// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"
#include "exec/exec.h"

#include "core/code_lines.h"
#include "core/log.h"
#include "core/text.h"

#include "Luau/Ast.h"
#include "Luau/Lexer.h"
#include "Luau/Parser.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>

namespace rbx::exec::closures {
namespace {

constexpr size_t kMaxSources = 64u << 20;
constexpr size_t kMaxDefinition = 1u << 20;
constexpr int kMaxUpvalueDepth = 4;

struct Function {
    std::string declarations;
    std::string name;
    std::string rest;
    int line = 0;
    size_t parameters = 0;
    std::vector<std::string> upvalues;
};

struct Chunk {
    std::string source;
    int optimization = 1;
    bool analysed = false;
    std::vector<std::optional<Function>> functions;
};

// made by Prostone - leakd.fr
struct Sources {
    std::unordered_map<const Proto*, std::shared_ptr<Chunk>> protos;
    std::unordered_map<std::string, std::shared_ptr<Chunk>> chunks;
    size_t bytes = 0;
};

Sources& sourcesOf(lua_State* L) {
    State& state = stateOf(L);
    if (!state.sources)
        state.sources = std::make_shared<Sources>();
    return *static_cast<Sources*>(state.sources.get());
}

template <class F>
void eachProto(const Proto* proto, F&& f) {
    std::vector<const Proto*> pending{proto};
    while (!pending.empty()) {
        const Proto* p = pending.back();
        pending.pop_back();
        f(p);
        for (int i = 0; i < p->sizep; ++i)
            pending.push_back(p->p[i]);
    }
}

void remember(lua_State* L, const std::string& source) {
    if (!lua_isLfunction(L, -1))
        return;
    Sources& sources = sourcesOf(L);
    const Proto* main = clvalue(L->top - 1)->l.p;
    std::shared_ptr<Chunk> chunk;
    if (auto it = sources.chunks.find(source); it != sources.chunks.end()) {
        chunk = it->second;
    } else if (sources.bytes + source.size() <= kMaxSources) {
        chunk = std::make_shared<Chunk>();
        chunk->source = source;
        chunk->optimization = envOf(L).config.context == "executor" ? 1 : 2;
        sources.bytes += source.size();
        sources.chunks.emplace(source, chunk);
    }
    eachProto(main, [&](const Proto* p) {
        if (chunk)
            sources.protos[p] = chunk;
        else
            sources.protos.erase(p);
    });
}

// LeakD Env Logger
struct Functions : Luau::AstVisitor {
    std::vector<Luau::AstExprFunction*> list;
    bool visit(Luau::AstExprFunction* node) override {
        node->body->visit(this);
        list.push_back(node);
        return false;
    }
    bool visit(Luau::AstStatTypeFunction*) override { return false; }
};

struct Declaration {
    Luau::AstNode* node;
    Luau::AstLocal* bound;
};
struct Declarations : Luau::AstVisitor {
    std::map<Luau::AstLocal*, Declaration> of;
    bool visit(Luau::AstStatLocal* node) override {
        for (Luau::AstLocal* local : node->vars)
            of[local] = {node, nullptr};
        return true;
    }
    bool visit(Luau::AstStatLocalFunction* node) override {
        of[node->name] = {node, nullptr};
        return true;
    }
    bool visit(Luau::AstStatIf* node) override { return condition(node->conditionLocal, node->condition); }
    bool visit(Luau::AstStatWhile* node) override { return condition(node->conditionLocal, node->condition); }
    bool visit(Luau::AstExprIfElse* node) override { return condition(node->conditionLocal, node->condition); }
    bool condition(Luau::AstLocal* local, Luau::AstExpr* value) {
        if (local)
            of[local] = {value, local};
        return true;
    }
};

struct Locals : Luau::AstVisitor {
    std::vector<Luau::AstLocal*> used;
    std::set<Luau::AstLocal*> seen;
    bool visit(Luau::AstExprLocal* node) override {
        if (seen.insert(node->local).second)
            used.push_back(node->local);
        return false;
    }
};

// by LeakD
struct Text {
    const std::string& source;
    std::vector<size_t> lines{0};
    explicit Text(const std::string& s) : source(s) {
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] == '\n')
                lines.push_back(i + 1);
    }
    size_t offset(const Luau::Position& p) const {
        return p.line < lines.size() ? std::min(source.size(), lines[p.line] + p.column) : source.size();
    }
    std::string indentation(const Luau::Position& p) const {
        if (p.line >= lines.size())
            return {};
        size_t a = lines[p.line], b = a;
        while (b < source.size() && (source[b] == ' ' || source[b] == '\t'))
            ++b;
        return source.substr(a, b - a);
    }
    std::string slice(const Luau::Location& l) const {
        size_t a = offset(l.begin), b = offset(l.end);
        return b > a ? source.substr(a, b - a) : std::string();
    }
};

struct Head {
    size_t begin = std::string::npos, paren = std::string::npos;
};
Head headOf(const std::string& function) {
    Head head;
    Text text(function);
    bool keyword = false;
    code::eachWord(function, [&](const Luau::Lexeme& word) {
        if (!keyword)
            keyword = word.type == Luau::Lexeme::ReservedFunction;
        else if (word.type == '<' && head.begin == std::string::npos)
            head.begin = text.offset(word.location.begin);
        else if (word.type == '(')
            head.paren = text.offset(word.location.begin);
        return head.paren == std::string::npos;
    });
    if (head.begin == std::string::npos)
        head.begin = head.paren;
    return head;
}

// Discord: prostone_hel - leakd.fr
std::map<int, std::vector<std::string>> upvalueNames(const Chunk& chunk) {
    std::map<int, std::vector<std::string>> out;
    lua_CompileOptions options{};
    options.optimizationLevel = chunk.optimization;
    options.debugLevel = 2;
    options.vectorLib = "Vector3";
    options.vectorCtor = "new";
    options.vectorType = "Vector3";
    static const char* kMutableGlobals[] = {"game", "workspace", "_G", "shared", nullptr};
    options.mutableGlobals = kMutableGlobals;
    size_t size = 0;
    char* bytecode = luau_compile(chunk.source.data(), chunk.source.size(), &options, &size);
    if (!bytecode)
        return out;
    lua_State* scratch = luaL_newstate();
    if (scratch && luau_load(scratch, "=source", bytecode, size, 0) == 0 && lua_isLfunction(scratch, -1))
        eachProto(clvalue(scratch->top - 1)->l.p, [&](const Proto* p) {
            std::vector<std::string>& names = out[p->bytecodeid];
            for (int i = 0; i < p->sizeupvalues; ++i)
                names.emplace_back(p->upvalues[i] ? getstr(p->upvalues[i]) : "");
        });
    if (scratch)
        lua_close(scratch);
    std::free(bytecode);
    return out;
}

void analyse(Chunk& chunk) {
    chunk.analysed = true;
    Luau::Allocator allocator;
    Luau::AstNameTable table(allocator);
    Luau::ParseResult parsed =
        Luau::Parser::parse(chunk.source.data(), chunk.source.size(), table, allocator, Luau::ParseOptions());
    if (!parsed.errors.empty() || !parsed.root)
        return;
    Functions functions;
    parsed.root->visit(&functions);
    Declarations declarations;
    parsed.root->visit(&declarations);
    std::map<int, std::vector<std::string>> names = upvalueNames(chunk);
    Text text(chunk.source);
    chunk.functions.resize(functions.list.size());
    for (size_t id = 0; id < functions.list.size(); ++id) {
        Luau::AstExprFunction* node = functions.list[id];
        Function f;
        f.line = int(node->location.begin.line) + 1;
        f.parameters = node->args.size + (node->self ? 1 : 0);
        if (node->debugname.value)
            f.name = node->debugname.value;
        std::string whole = text.slice(node->location);
        const Head head = headOf(whole);
        if (head.paren == std::string::npos)
            continue;
        if (node->self)
            whole.insert(head.paren + 1, node->args.size || node->vararg ? "self, " : "self");
        f.rest = code::indented(std::string_view(whole).substr(head.begin), text.indentation(node->location.begin), "");
        f.upvalues = names[int(id)];
        std::map<size_t, std::string> wanted;
        Locals pending;
        node->body->visit(&pending);
        std::set<Luau::AstLocal*> inside;
        for (size_t i = 0; i < pending.used.size() && i < 256; ++i) {
            Luau::AstLocal* local = pending.used[i];
            auto found = declarations.of.find(local);
            if (found == declarations.of.end() || node->location.encloses(local->location) ||
                std::find(f.upvalues.begin(), f.upvalues.end(), std::string(local->name.value)) != f.upvalues.end())
                continue;
            const Declaration& declaration = found->second;
            std::string& written = wanted[text.offset(declaration.node->location.begin)];
            if (!written.empty())
                continue;
            written = text.slice(declaration.node->location);
            if (declaration.bound)
                written = "local " + std::string(declaration.bound->name.value) + " = (" + written + ")";
            declaration.node->visit(&pending);
        }
        for (const auto& [place, written] : wanted)
            f.declarations += written + "\n";
        if (f.declarations.find('\1') == std::string::npos)
            chunk.functions[id] = std::move(f);
    }
}

// by LeakD - leakd.fr
const Function* functionOf(lua_State* L, const Proto* proto) {
    Sources& sources = sourcesOf(L);
    auto it = sources.protos.find(proto);
    if (it == sources.protos.end())
        return nullptr;
    Chunk& chunk = *it->second;
    if (!chunk.analysed)
        analyse(chunk);
    size_t id = size_t(proto->bytecodeid);
    if (proto->bytecodeid < 0 || id >= chunk.functions.size() || !chunk.functions[id])
        return nullptr;
    const Function& f = *chunk.functions[id];
    if (f.line != proto->linedefined || f.parameters != proto->numparams)
        return nullptr;
    return &f;
}

void describe(lua_State* L, int idx, log::Value& v, int depth) {
    if (!lua_isLfunction(L, idx) || !lua_checkstack(L, 8))
        return;
    int top = lua_gettop(L);
    idx = lua_absindex(L, idx);
    Closure* closure = nullptr;
    const auto& targets = stateOf(L).targets;
    if (auto hooked = targets.find(closureAt(L, idx)); hooked != targets.end() && hooked->second.originalRef) {
        lua_getref(L, hooked->second.originalRef);
        closure = closureAt(L, -1);
    } else {
        closure = pushCode(L, idx);
    }
    if (closure && !closure->isC) {
        const Proto* proto = closure->l.p;
        const Function* f = functionOf(L, proto);
        if (f && f->declarations.size() + f->rest.size() <= kMaxDefinition && int(f->upvalues.size()) == proto->nups) {
            v.str = log::functionDefinition((isExecutorClosure(L, idx) ? std::string() : std::string(log::kOfTheGame)) + f->declarations, f->name, f->rest);
            int function = lua_gettop(L);
            for (int n = 1; n <= proto->nups; ++n) {
                if (!lua_getupvalue(L, function, n))
                    break;
                log::Value name = log::captureString(f->upvalues[n - 1].data(), f->upvalues[n - 1].size());
                log::Value value = log::capture(L, -1);
                if (lua_rawequal(L, -1, function) || lua_rawequal(L, -1, idx))
                    value.id = v.id;
                else if (lua_isLfunction(L, -1) && depth < kMaxUpvalueDepth && log::firstDescription(value.id))
                    describe(L, -1, value, depth + 1);
                v.entries.emplace_back(std::move(name), std::move(value));
                lua_pop(L, 1);
            }
        }
    }
    lua_settop(L, top);
}

// leakd.fr
void describeFunction(lua_State* L, int idx, log::Value& v) {
    describe(L, idx, v, 0);
}

void openSources(Env& env) {
    env.chunkLoaded = remember;
    log::setFunctionDescriber(describeFunction);
}

const Module kModule{openSources, -10};

}

const std::string* sourceOfFunction(lua_State* L, const Closure* function, int& number) {
    const Proto* p = function->l.p;
    if (p->userdata)
        p = static_cast<const Proto*>(p->userdata);
    Sources& sources = sourcesOf(L);
    auto it = sources.protos.find(p);
    if (it == sources.protos.end())
        return nullptr;
    number = p->bytecodeid;
    return &it->second->source;
}
}
