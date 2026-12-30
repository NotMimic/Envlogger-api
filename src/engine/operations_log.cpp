// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/operations_internal.h"

#include "core/log_text.h"

#include "lua.h"
#include "lualib.h"

#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltm.h"
#include "ludata.h"

#include <charconv>
#include <cmath>

namespace rbx::operations {
namespace {

std::string numberText(double n) {
    char buffer[32];
    return std::string(buffer, std::to_chars(buffer, buffer + sizeof buffer, n).ptr);
}

std::string counted(uint64_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3;)
        s.insert(at -= 3, 1, ',');
    return s;
}

std::string times(uint64_t n) { return n == 1 ? std::string("once") : counted(n) + " times"; }

}

const char* nameOf(lua_State* L, Spy& spy, const Closure* function, const TValue* first) {
    if (spy.names.size() > kMaxNames)
        return "function";
    if (first && L->namecall) {
        const TValue* method = luaT_gettmbyobj(L, first, TM_NAMECALL);
        if (ttisfunction(method) && clvalue(method) == function)
            return spy.names.insert(std::string(":") + getstr(L->namecall)).first->c_str();
    }
    const TString* name = function->c.debugname;
    return name && name->len ? spy.names.insert(getstr(name)).first->c_str() : "function";
}

// Discord: prostone_hel - leakd.fr
void read(lua_State* L, const TValue* o, Operand& out, size_t keep, bool rich) {
    out.number = 0;
    out.length = 0;
    out.text.clear();
    switch (ttype(o)) {
    case LUA_TNIL: out.type = Type::Nil; return;
    case LUA_TBOOLEAN:
        out.type = Type::Boolean;
        out.number = bvalue(o);
        return;
    case LUA_TNUMBER:
        out.type = Type::Number;
        out.number = nvalue(o);
        return;
    case LUA_TSTRING:
        out.type = Type::String;
        out.length = tsvalue(o)->len;
        out.text.assign(svalue(o), std::min(out.length, keep));
        return;
    case LUA_TBUFFER:
        out.type = Type::Buffer;
        out.length = bufvalue(o)->len;
        return;
    case LUA_TFUNCTION: {
        out.type = Type::Function;
        out.text = "function";
        Spy& spy = spyOf(envOf(L));
        if (rich && wanted(spy, kBuiltin) && clvalue(o)->isC) {
            auto known = spy.libraries.find(clvalue(o));
            out.text = known != spy.libraries.end() ? known->second.name : nameOf(L, spy, clvalue(o), nullptr);
        }
        return;
    }
    case LUA_TTHREAD:
        out.type = Type::Thread;
        out.text = "thread";
        return;
    case LUA_TTABLE:
        out.type = Type::Table;
        out.text = "{...}";
        break;
    default:
        out.type = Type::Userdata;
        out.text = "userdata";
        break;
    }
    if (!rich || (ttype(o) != LUA_TTABLE && ttype(o) != LUA_TVECTOR && ttype(o) != LUA_TUSERDATA))
        return;
    lua_State* own = envOf(L).L;
    setobj(own, own->top, o);
    own->top++;
    if (ttype(o) == LUA_TTABLE) {
        if (const char* known = knownTableName(own, -1))
            out.text = known;
    } else if (ttype(o) != LUA_TUSERDATA || lua_userdatatag(own, -1) != UTAG_PROXY) {
        log::Value v = log::glance(own, -1);
        out.type = v.type;
        out.text = std::move(v.text);
    }
    own->top--;
}

// by LeakD - leakd.fr
static void fill(log::Value& v, const Operand& o) {
    v.type = o.type;
    v.number = 0;
    v.id = 0;
    v.length = 0;
    v.truncated = false;
    v.text.clear();
    v.str.clear();
    v.recipe.clear();
    switch (o.type) {
    case Type::Number:
        v.number = o.number;
        v.text = log::numberText(o.number);
        return;
    case Type::String:
        v.str = o.text;
        v.length = o.length;
        v.truncated = o.text.size() < o.length;
        log::appendQuoted(v.text, v.str);
        return;
    case Type::Nil: v.text = "nil"; return;
    case Type::Boolean:
        v.number = o.number;
        v.text = o.number != 0 ? "true" : "false";
        return;
    default:
        v.text = o.text;
        v.length = o.length;
    }
}

void Fold::value(size_t i, const Operand& o) {
    if (o.type == Type::Number)
        return number(i, o.number);
    if (over[i] == Over::Nothing) {
        first[i] = o;
        over[i] = Over::Same;
    } else if (over[i] != Over::Same || !(o == first[i])) {
        over[i] = Over::Mixed;
    }
}

void Fold::other(lua_State* L, size_t i, const TValue* o, size_t keep, bool rich) {
    if (over[i] == Over::SameNumber || over[i] == Over::Numbers) {
        over[i] = Over::Mixed;
        return;
    }
    if (over[i] == Over::Same && ttisstring(o) && first[i].type == Type::String) {
        const size_t length = tsvalue(o)->len, kept = std::min(length, keep);
        if (length != first[i].length || kept != first[i].text.size() || std::memcmp(svalue(o), first[i].text.data(), kept) != 0)
            over[i] = Over::Mixed;
        return;
    }
    static thread_local Operand read_;
    read(L, o, read_, keep, rich);
    value(i, read_);
}

// leakd.fr
static std::string shownOperand(const Operand& o, size_t max = 60) {
    switch (o.type) {
    case Type::Nil: return "nil";
    case Type::Boolean: return o.number != 0 ? "true" : "false";
    case Type::Number: return numberText(o.number);
    case Type::Buffer: return "buffer(" + std::to_string(o.length) + ")";
    case Type::String: {
        std::string text = log::captureString(o.text.data(), std::min(o.text.size(), max)).text;
        return o.length > max ? text + "...(" + std::to_string(o.length) + ")" : text;
    }
    default: return o.text;
    }
}

static std::string shownRange(const Fold& fold, size_t i) {
    const Operand& first = fold.first[i];
    switch (fold.over[i]) {
    case Fold::Over::Nothing: return "?";
    case Fold::Over::SameNumber:
    case Fold::Over::Same: return shownOperand(first);
    case Fold::Over::Numbers: return numberText(fold.low[i]) + ".." + numberText(fold.high[i]);
    default: return first.type == Type::String ? "string" : first.type == Type::Boolean ? "true or false" : "value";
    }
}

bool commonWord(const Operand& o) {
    static const std::unordered_set<std::string_view> words = {"string", "number", "table", "function", "boolean", "nil", "userdata", "thread",
        "vector", "buffer", "Instance", "EnumItem", "Vector3", "CFrame", "Color3", "UDim2", "RBXScriptSignal", "C", "Lua", "#", ""};
    return o.type == Type::String && o.text.size() <= std::strlen("RBXScriptSignal") && words.contains(o.text);
}

bool unusual(const Operand& o) {
    return o.type == Type::Number && (std::fabs(o.number) >= 1000 || o.number != std::floor(o.number));
}

static void tell(lua_State* L, Spy& spy, const Site& site, const Pending& p, std::span<const Operand> results, bool failed, const char* note, bool quiet) {
    if (quiet && spy.events >= spy.maxEvents)
        return;
    ++spy.events;
    static thread_local log::Event e;
    e.time = 0;
    e.kind = log::Kind::Op;
    e.target = site.name;
    e.member = site.operation ? "" : kCategoryNames[site.category];
    const size_t kept = std::min(p.count, kMaxOperands);
    e.args.resize(kept);
    for (size_t i = 0; i < kept; ++i)
        fill(e.args[i], p.operands[i]);
    e.results.resize(results.size());
    for (size_t i = 0; i < results.size(); ++i)
        fill(e.results[i], results[i]);
    e.failed = failed;
    e.scope = p.scope;
    e.synthetic = e.game = false;
    e.message.clear();
    auto add = [&](std::string_view text) { (e.message += e.message.empty() ? "" : ", ") += text; };
    if (site.line)
        (e.message += "line ") += std::to_string(site.line);
    if (p.count > kept)
        add(std::to_string(p.count) + " values in all");
    if (*note)
        add(note);
    e.quiet = quiet;
    logEvent(L, std::move(e));
}

// by Prostone
static void say(lua_State* L, const char* member, std::string message) {
    log::Event e;
    e.kind = log::Kind::Op;
    e.member = member;
    e.message = std::move(message);
    logEvent(L, std::move(e));
}

void remember(Spy& spy, Site& site, const Operand& a, const Operand& b, bool equal) {
    if (site.pair && site.pair->a == a && site.pair->b == b) {
        ++site.pair->runs;
        site.pair->equal += equal;
        return;
    }
    int rank = 0;
    if (a.type == Type::String || b.type == Type::String)
        rank = commonWord(a) || commonWord(b) ? 1 : a.type == b.type ? 4 : 3;
    else if (unusual(a) || unusual(b))
        rank = 2;
    if (!rank)
        return;
    uint64_t key = b.hash(a.hash(0xCBF29CE484222325ull));
    auto it = spy.pairs.find(key);
    if (it == spy.pairs.end()) {
        if (spy.pairs.size() >= kMaxPairs)
            return;
        it = spy.pairs.emplace(key, Pair{a, b, site.name, 0, 0, site.line, rank, site.pairs++ / kPairsInTurn}).first;
        spy.pairOrder.push_back(key);
    }
    ++it->second.runs;
    it->second.equal += equal;
    if (it->second.a == a && it->second.b == b)
        site.pair = &it->second;
}

void record(lua_State* L, Spy& spy, Pending& p, std::span<const Operand> results, bool failed, const char* note) {
    Site& site = spy.sites[p.site];
    const size_t kept = std::min(p.count, kMaxOperands);
    bool visible = site.shown < (p.telling || failed ? kTellingLines : kFirstLines) && spy.shown < kMaxShown;
    if (visible) {
        uint64_t hash = 0xCBF29CE484222325ull;
        for (size_t i = 0; i < kept; ++i)
            hash = p.operands[i].hash(hash);
        uint32_t mark = uint32_t(hash ^ hash >> 32) ^ uint32_t(failed);
        visible = std::find(site.seen.begin(), site.seen.end(), mark) == site.seen.end();
        if (visible)
            site.seen.push_back(mark);
    }
    if (visible) {
        ++site.shown;
        ++spy.shown;
    } else {
        if (!site.fold)
            site.fold = std::make_unique<Fold>();
        Fold& fold = *site.fold;
        ++fold.more;
        fold.raised = fold.raised && failed;
        fold.count = uint8_t(std::min(kept, Fold::kOperands));
        for (size_t i = 0; i < fold.count; ++i)
            fold.value(i, p.operands[i]);
        if (!results.empty())
            fold.value(Fold::kResult, results[0]);
    }
    tell(L, spy, site, p, results, failed, note, !visible);
}

// made by Prostone - leakd.fr
void drop(lua_State* L, Spy& spy, Thread& t, const char* why) {
    while (t.used)
        record(L, spy, t.pending[--t.used], {}, true, why);
}

void summary(lua_State* L, const Spy& spy) {
    if (!spy.total)
        return;

    std::vector<const Pair*> pairs;
    for (uint64_t key : spy.pairOrder)
        pairs.push_back(&spy.pairs.at(key));
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair* a, const Pair* b) { return a->rank != b->rank ? a->rank > b->rank : a->turn < b->turn; });
    for (size_t i = 0; i < std::min(pairs.size(), kShownPairs); ++i) {
        const Pair& pair = *pairs[i];
        std::string result = pair.equal == 0 ? "false" : pair.equal == pair.runs ? "true" : "true " + times(pair.equal) + " of " + counted(pair.runs);
        say(L, "", "compared " + shownOperand(pair.a, 200) + " " + pair.name + " " + shownOperand(pair.b, 200) + " -> " + result +
                       (pair.equal == 0 || pair.equal == pair.runs ? ", " + times(pair.runs) : "") +
                       (pair.line ? " (line " + std::to_string(pair.line) + ")" : ""));
    }
    if (pairs.size() > kShownPairs)
        say(L, "", "compared " + counted(pairs.size() - kShownPairs) + " more pairs of values");

    std::vector<const Site*> folded;
    for (const Site& site : spy.sites)
        if (site.fold && site.fold->more)
            folded.push_back(&site);
    std::stable_sort(folded.begin(), folded.end(), [](const Site* a, const Site* b) { return a->fold->more > b->fold->more; });
    for (size_t i = 0; i < std::min(folded.size(), kShownFolds); ++i) {
        const Site& site = *folded[i];
        const Fold& fold = *site.fold;
        std::string line;
        if (site.operation) {
            if (fold.count == 1)
                line = site.name;
            for (size_t n = 0; n < fold.count; ++n)
                line += (n ? std::string(" ") + site.name + " " : "") + shownRange(fold, n);
        } else {
            line = std::string(site.name) + "(";
            for (size_t n = 0; n < fold.count; ++n)
                line += (n ? ", " : "") + shownRange(fold, n);
            line += ")";
        }
        if (fold.over[Fold::kResult] != Fold::Over::Nothing)
            line += " -> " + shownRange(fold, Fold::kResult);
        if (fold.raised)
            line += " !!";
        say(L, site.operation ? "" : kCategoryNames[site.category],
            line + "  (" + counted(fold.more) + (fold.more == 1 ? " more time" : " more times") + (site.line ? ", line " + std::to_string(site.line) : "") + ")");
    }
    std::string totals = counted(spy.total) + (spy.total == 1 ? " operation" : " operations");
    if (folded.size() > kShownFolds)
        totals += ", repeated in " + counted(folded.size() - kShownFolds) + " more places";
    if (spy.dispatched)
        totals += ", " + counted(spy.dispatched) + " comparisons of an obfuscator's dispatch loop left out (--hookop=all keeps them)";
    if (spy.events >= spy.maxEvents)
        totals += ", the JSON Lines hold the first " + counted(spy.maxEvents);
    if (spy.unfollowed)
        totals += ", " + counted(spy.unfollowed) + " only counted: too many places";
    say(L, "", totals + " in all");
}

// LeakD Env Logger
}
