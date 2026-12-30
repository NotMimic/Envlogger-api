// LeakD Env Logger - by Prostone - leakd.fr
#include "api/api_db.h"
#include "engine/env.h"
#include "engine/internal.h"

#include "lapi.h"
#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rbx {
namespace {

constexpr size_t kShortest = 3;
constexpr size_t kLongest = 4096;
constexpr size_t kCandidates = 100'000;
constexpr size_t kReported = 200;
constexpr size_t kPieceOf = 16;
constexpr size_t kAlike = 10;

template <typename Visit>
void forEachString(lua_State* L, Visit visit) {
    luaM_visitgco(L, &visit, [](void* context, lua_Page*, GCObject* object) {
        if (object->gch.tt == LUA_TSTRING) {
            const TString* s = gco2ts(object);
            if (!s->hash && !s->next)
                return false;
            (*static_cast<Visit*>(context))(std::string_view(getstr(s), s->len));
        }
        return false;
    });
}

// by LeakD
bool readable(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        if (c < 0x80) {
            if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7f)
                return false;
            ++i;
            continue;
        }
        size_t n = (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
        if (!n || c < 0xc2 || i + n > s.size())
            return false;
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80)
                return false;
        i += n;
    }
    return true;
}

bool hasWord(std::string_view s) {
    bool letter = false;
    for (unsigned char c : s) {
        if (c >= 0x80)
            return true;
        bool isLetter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (isLetter && letter)
            return true;
        letter = isLetter;
    }
    return false;
}

constexpr std::string_view kRuntimeMessages[] = {"Tamper Detected!", "unknown VM opcode: ", "'for' initial value must be a number",
    "'for' limit must be a number", "'for' step must be a number", "__gc"};

size_t position(std::string_view s) {
    for (size_t colon = s.find(':'); colon != std::string_view::npos && colon < 256; colon = s.find(':', colon + 1)) {
        size_t end = colon + 1;
        while (end < s.size() && std::isdigit(static_cast<unsigned char>(s[end])))
            ++end;
        if (colon && end > colon + 1 && s.substr(end, 2) == ": ")
            return end + 2;
    }
    return 0;
}

// Discord: prostone_hel - leakd.fr
bool traceback(std::string_view s) {
    if (s.find('\n') == std::string_view::npos)
        return false;
    while (!s.empty()) {
        const std::string_view line = s.substr(0, s.find('\n'));
        s.remove_prefix(std::min(s.size(), line.size() + 1));
        const size_t space = line.find(' ', line.find(':') == std::string_view::npos ? 0 : line.find(':'));
        const std::string_view place = line.substr(0, space);
        const size_t colon = place.rfind(':');
        if (line == "[C]" || line.starts_with("[C] function "))
            continue;
        if (!colon || colon == std::string_view::npos || colon + 1 == place.size() ||
            !std::all_of(place.begin() + ptrdiff_t(colon) + 1, place.end(), [](unsigned char c) { return std::isdigit(c); }) ||
            (space != std::string_view::npos && !line.substr(space).starts_with(" function ")))
            return false;
    }
    return true;
}

bool refusal(std::string_view s) {
    for (std::string_view start : {"invalid argument #", "missing argument #", "attempt to ", "Unable to assign property ", "Unable to create an Instance of type ",
             "stack overflow", "C stack overflow", "not enough memory", "cannot resume ", "Script timeout: exhausted allowed execution time",
             "Expected ':' not '.' calling member function ", "The current thread cannot "})
        if (s.starts_with(start))
            return true;
    return s.find(" is not a valid member of ") != std::string_view::npos || (s.starts_with("Argument ") && s.ends_with("missing or nil")) || s.find(" expected, got ") != std::string_view::npos ||
           s.find(" is not a valid EnumItem") != std::string_view::npos;
}

bool enumItem(std::string_view s) {
    if (!s.starts_with("Enum."))
        return false;
    s.remove_prefix(5);
    const size_t dot = s.find('.');
    const api::Enum* type = api::findEnum(s.substr(0, dot));
    return type && (dot == std::string_view::npos || type->byName(s.substr(dot + 1)));
}

const std::unordered_set<std::string_view>& apiNames() {
    static const std::unordered_set<std::string_view> names = [] {
        std::unordered_set<std::string_view> out;
        for (const api::Class& cls : api::allClasses()) {
            out.insert(cls.name);
            for (const api::Member& m : cls.ownMembers())
                out.insert(m.name);
        }
        for (const api::Enum& type : api::allEnums()) {
            out.insert(type.name);
            for (uint32_t i = 0; i < type.itemCount; ++i)
                out.insert(type.items[i].name);
        }
        return out;
    }();
    return names;
}
bool ofTheApi(std::string_view s) { return apiNames().count(s) != 0; }

// by LeakD - leakd.fr
double wordLike(std::string_view s) {
    static const std::array<float, 26 * 26> table = [] {
        std::array<float, 26 * 26> out{};
        double all = 0;
        auto each = [](std::string_view text, auto&& f) {
            int before = -1;
            for (char c : text) {
                const int letter = c >= 'a' && c <= 'z' ? c - 'a' : c >= 'A' && c <= 'Z' ? c - 'A' : -1;
                if (letter >= 0 && before >= 0)
                    f(size_t(before * 26 + letter));
                before = letter;
            }
        };
        for (std::string_view name : apiNames())
            each(name, [&](size_t pair) { ++out[pair], ++all; });
        for (float& n : out)
            n = float(std::log2((n + 0.5) / all * out.size()));
        return out;
    }();
    double sum = 0;
    int pairs = 0, before = -1;
    for (char c : s) {
        const int letter = c >= 'a' && c <= 'z' ? c - 'a' : c >= 'A' && c <= 'Z' ? c - 'A' : -1;
        if (letter >= 0 && before >= 0)
            sum += table[size_t(before * 26 + letter)], ++pairs;
        before = letter;
    }
    return pairs ? sum / pairs : -99;
}

bool hexadecimal(std::string_view s) {
    bool letter = false, figure = false, large = false, small = false;
    for (char c : s) {
        if (c >= '0' && c <= '9')
            figure = true;
        else if (c >= 'a' && c <= 'f')
            letter = small = true;
        else if (c >= 'A' && c <= 'F')
            letter = large = true;
        else
            return false;
    }
    return s.size() >= 6 && letter && figure && !(large && small);
}

// leakd.fr
bool shuffledLetters(std::string_view s) {
    size_t syllables = 0, usual = 0, letters = 0, marks = 0;
    unsigned scripts = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        uint32_t code = n == 1 ? c : c & (0x7Fu >> n);
        for (size_t k = 1; k < n && i + k < s.size(); ++k)
            code = code << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        i += n;
        if (code == ' ')
            return false;
        ++letters;
        marks += (code >= 0x300 && code < 0x370) || (code >= 0x610 && code < 0x61B) || (code >= 0x64B && code < 0x660) || code == 0x93C || (code >= 0x1AB0 && code < 0x1B00) || (code >= 0x1DC0 && code < 0x1E00);
        if (code >= 0xAC00 && code <= 0xD7A3) {
            ++syllables;
            const uint32_t end = (code - 0xAC00) % 28;
            usual += end == 0 || end == 1 || end == 4 || end == 8 || end == 16 || end == 17 || end == 19 || end == 20 || end == 21;
        }
        scripts |= code < 0x80 ? 1u : code < 0x250 ? 2u : code >= 0x370 && code < 0x400 ? 4u : code >= 0x400 && code < 0x530 ? 8u : code >= 0x3040 && code < 0xA000 ? 16u : code >= 0xAC00 && code <= 0xD7A3 ? 32u : 0u;
    }
    if (marks && letters == marks + 1)
        return true;
    const int apart = int((scripts & 3) != 0) + int((scripts & 4) != 0) + int((scripts & 8) != 0) + int((scripts & 16) != 0) + int((scripts & 32) != 0);
    return letters >= 4 && (apart >= 3 || (syllables >= 4 && usual * 10 < syllables * 6));
}

bool noise(std::string_view s) {
    if (hexadecimal(s) || shuffledLetters(s))
        return true;
    if (s.size() > 40 || s.find("://") != std::string_view::npos || s.substr(1, s.size() - 2).find(' ') != std::string_view::npos || ofTheApi(s))
        return false;
    size_t signs = 0, foreign = 0, turns = 0;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
    auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
    for (size_t i = 0; i < s.size(); ++i) {
        foreign += (static_cast<unsigned char>(s[i]) & 0xC0) == 0xC0;
        signs += static_cast<unsigned char>(s[i]) < 0x80 && !digit(s[i]) && !lower(s[i]) && !upper(s[i]) && std::string_view(" _.-").find(s[i]) == std::string_view::npos;
        turns += i && (digit(s[i - 1]) != digit(s[i]) || (lower(s[i - 1]) && upper(s[i])));
    }
    if (foreign)
        return s.size() < 8 && std::any_of(s.begin(), s.end(), [&](char c) { return static_cast<unsigned char>(c) < 0x80; });
    return signs * 3 > s.size() || wordLike(s) < -2.4 || (s.size() > 4 && turns * 20 > (s.size() - 1) * 9);
}

// by Prostone
size_t leaveScrapsOut(std::vector<const std::string*>& kept) {
    constexpr size_t kMany = 20, kPiece = 8;
    std::unordered_map<std::string_view, bool> pieces;
    for (const std::string* s : kept)
        if (s->size() < kPiece && !ofTheApi(*s))
            pieces.emplace(*s, false);
    auto within = [&](std::string_view whole) {
        for (size_t n = kShortest; n < kPiece; ++n)
            for (size_t i = 0; i + n <= whole.size() && n < whole.size(); ++i)
                if (auto piece = pieces.find(whole.substr(i, n)); piece != pieces.end())
                    piece->second = true;
    };
    if (pieces.size() >= kMany) {
        for (const std::string* s : kept)
            if (s->size() <= 64)
                within(*s);
        for (std::string_view name : apiNames())
            within(name);
    }
    std::vector<const std::string*> whole;
    for (const std::string* s : kept) {
        const auto piece = pieces.find(*s);
        if (!(piece != pieces.end() && piece->second) && !noise(*s))
            whole.push_back(s);
    }
    const size_t scraps = kept.size() - whole.size();
    if (scraps < kMany)
        return 0;
    kept = std::move(whole);
    return scraps;
}

int rank(std::string_view s) {
    if (s.find("://") != std::string_view::npos || s.find(".gg/") != std::string_view::npos || s.find(".com/") != std::string_view::npos)
        return 0;
    if (s.size() >= 8 && s.size() <= 300 && s.find(' ') != std::string_view::npos)
        return 1;
    return ofTheApi(s) ? 3 : 2;
}

bool boilerplate(std::string_view s, const std::set<std::string_view>& all) {
    if (s == "true" || s == "false" || enumItem(s) || traceback(s))
        return true;
    std::string_view words = s;
    while (const size_t at = position(words))
        words.remove_prefix(at);
    if (refusal(words) || (words.size() < s.size() && (words.empty() || all.count(words))))
        return true;
    if (size_t address = s.find(": 0x"); address != std::string_view::npos && s.size() == address + 20)
        for (std::string_view type : {"function", "table", "thread", "userdata", "buffer"})
            if (s.starts_with(type) && type.size() == address)
                return true;
    for (std::string_view message : kRuntimeMessages)
        if (message.find(s) != std::string_view::npos && all.count(message))
            return true;
    size_t at = s.ends_with(": ") ? s.size() - 2 : s.find(": attempt to ");
    if (at == std::string_view::npos || at == 0)
        return false;
    size_t digits = at;
    while (digits > 0 && std::isdigit(static_cast<unsigned char>(s[digits - 1])))
        --digits;
    return digits < at && digits > 0 && s[digits - 1] == ':';
}

// made by Prostone - leakd.fr
}

namespace {

int64_t idIn(const TValue* v) {
    double n = 0;
    if (ttisnumber(v)) {
        n = nvalue(v);
    } else if (ttisstring(v)) {
        const std::string_view s(svalue(v), tsvalue(v)->len);
        if (s.empty() || s.size() > 15 || s.find_first_not_of("0123456789") != s.npos)
            return 0;
        for (const char c : s)
            n = n * 10 + (c - '0');
    }
    return n >= 1000 && n <= 1e15 && n == std::floor(n) ? int64_t(n) : 0;
}

template <class F>
void eachValue(const LuaTable* t, F&& f) {
    for (int i = 0; i < t->sizearray; ++i)
        f(&t->array[i]);
    for (int i = 0; i < sizenode(t); ++i)
        f(gval(gnode(t, i)));
}

}

std::vector<int64_t> numbersBeside(lua_State* L, int64_t number) {
    struct Search {
        global_State* g;
        int64_t number;
        std::vector<int64_t> out;
    } search{L->global, number, {}};
    luaM_visitgco(L, &search, [](void* context, lua_Page*, GCObject* object) {
        constexpr size_t kMostInOne = 200, kMost = 1000;
        Search& s = *static_cast<Search*>(context);
        if (object->gch.tt != LUA_TTABLE || isdead(s.g, object) || s.out.size() >= kMost)
            return false;
        const LuaTable* t = &object->h;
        bool holds = false;
        eachValue(t, [&](const TValue* v) { holds = holds || idIn(v) == s.number; });
        size_t taken = 0;
        if (holds)
            eachValue(t, [&](const TValue* v) {
                if (const int64_t id = idIn(v); id && id != s.number && taken < kMostInOne)
                    s.out.push_back(id), ++taken;
            });
        return false;
    });
    return std::move(search.out);
}

// LeakD Env Logger
namespace {

template <class F>
void eachPair(const LuaTable* t, F&& f) {
    int left = 4000;
    for (int i = 0; i < t->sizearray && left-- > 0; ++i)
        if (!f(static_cast<const TKey*>(nullptr), i + 1, &t->array[i]))
            return;
    for (int i = 0; i < sizenode(t) && left-- > 0; ++i)
        if (const LuaNode* node = gnode(t, i); !ttisnil(gval(node)) && !f(gkey(node), 0, gval(node)))
            return;
}
template <class V>
bool isText(const V* v, std::string_view text) {
    return ttisstring(v) && tsvalue(v)->len == text.size() && std::memcmp(svalue(v), text.data(), text.size()) == 0;
}

struct Held {
    const LuaTable* table;
    std::string name;
};
struct TableSearch {
    global_State* g;
    std::function<bool(const LuaTable*)> visit;
    bool over = false;
};
void eachTable(lua_State* L, const std::function<bool(const LuaTable*)>& visit) {
    TableSearch search{L->global, visit};
    luaM_visitgco(L, &search, [](void* context, lua_Page*, GCObject* object) {
        TableSearch& s = *static_cast<TableSearch*>(context);
        if (!s.over && object->gch.tt == LUA_TTABLE && !isdead(s.g, object))
            s.over = !s.visit(&object->h);
        return false;
    });
}

}

std::vector<std::string> textsBeside(lua_State* L, std::string_view text, const std::function<bool(std::string_view)>& wanted, size_t most) {
    std::vector<Held> held;
    eachTable(L, [&](const LuaTable* t) {
        eachPair(t, [&](const TKey* key, int, const TValue* value) {
            if (isText(value, text))
                held.push_back({t, key && ttisstring(key) ? std::string(svalue(key), tsvalue(key)->len) : std::string()});
            else if (key && isText(key, text))
                held.push_back({t, {}});
            else
                return true;
            return false;
        });
        return held.size() < 8;
    });
    std::vector<std::string> out;
    const auto take = [&](const auto* v) {
        if (!ttisstring(v) || out.size() >= most)
            return;
        const std::string_view s(svalue(v), tsvalue(v)->len);
        if (s != text && s.size() <= 2000 && wanted(s) && std::find(out.begin(), out.end(), s) == out.end())
            out.emplace_back(s);
    };
    for (const Held& one : held)
        eachPair(one.table, [&](const TKey* key, int, const TValue* value) {
            if (key)
                take(key);
            take(value);
            return out.size() < most;
        });
    if (std::none_of(held.begin(), held.end(), [](const Held& one) { return !one.name.empty(); }))
        return out;
    eachTable(L, [&](const LuaTable* list) {
        const Held* record = nullptr;
        eachPair(list, [&](const TKey*, int, const TValue* value) {
            if (ttistable(value))
                for (const Held& one : held)
                    record = hvalue(value) == one.table && !one.name.empty() ? &one : record;
            return !record;
        });
        if (record)
            eachPair(list, [&](const TKey*, int, const TValue* value) {
                if (ttistable(value))
                    eachPair(hvalue(value), [&](const TKey* key, int, const TValue* field) {
                        if (!key || !isText(key, record->name))
                            return true;
                        take(field);
                        return false;
                    });
                return out.size() < most;
            });
        return out.size() < most;
    });
    return out;
}

// by LeakD
void eachHeapString(lua_State* L, const std::function<void(std::string_view)>& visit) {
    forEachString(L, visit);
}

std::set<std::string, std::less<>> heapStrings(lua_State* L) {
    std::set<std::string, std::less<>> out;
    forEachString(L, [&](std::string_view s) { out.emplace(s); });
    return out;
}

void ownString(lua_State* L, std::string_view text) {
    auto& shown = envOf(L).shownStrings;
    if (shown.size() < 1'000'000)
        shown.insert(std::hash<std::string_view>{}(text));
}

void ownStrings(lua_State* L, int idx) {
    const TValue* function = luaA_toobject(L, idx);
    if (!function || !ttisfunction(function) || clvalue(function)->isC)
        return;
    auto& shown = envOf(L).shownStrings;
    auto own = [&](const TString* s) {
        if (s)
            shown.insert(std::hash<std::string_view>{}(std::string_view(getstr(s), s->len)));
    };
    std::vector<const Proto*> open{clvalue(function)->l.p};
    while (!open.empty()) {
        const Proto* p = open.back();
        open.pop_back();
        own(p->debugname);
        for (int i = 0; i < p->sizelocvars; ++i)
            own(p->locvars[i].varname);
        for (int i = 0; i < p->sizeupvalues; ++i)
            own(p->upvalues[i]);
        for (int i = 0; i < p->sizek; ++i)
            if (ttisstring(&p->k[i]))
                own(tsvalue(&p->k[i]));
        open.insert(open.end(), p->p, p->p + p->sizep);
    }
}

void ownTable(lua_State* L, int idx, int depth) {
    if (!lua_istable(L, idx) || !lua_checkstack(L, 4))
        return;
    idx = lua_absindex(L, idx);
    for (int at = 0; (at = lua_rawiter(L, idx, at)) >= 0;) {
        for (int each : {-2, -1})
            if (lua_type(L, each) == LUA_TSTRING) {
                size_t length = 0;
                const char* text = lua_tolstring(L, each, &length);
                ownString(L, {text, length});
            }
        if (depth > 0)
            ownTable(L, -1, depth - 1);
        lua_pop(L, 2);
    }
}

// Discord: prostone_hel - leakd.fr
namespace {

std::string withoutNumbers(std::string_view s) {
    std::string out;
    for (char c : s)
        if (c < '0' || c > '9')
            out += c;
        else if (out.empty() || out.back() != '#')
            out += '#';
    return out;
}

}

void reportDecodedStrings(lua_State* L, const std::set<std::string, std::less<>>& before) {
    Env& env = envOf(L);
    if (!env.log.enabled)
        return;
    std::unordered_set<std::string_view> untagged;
    for (const std::string& known : before)
        if (known.size() > kShortest)
            untagged.insert(std::string_view(known).substr(1));
    std::set<std::string_view> all;
    forEachString(L, [&](std::string_view s) { all.insert(s); });
    auto step = [&](std::string_view s) {
        int looked = 0;
        for (auto it = all.upper_bound(s); it != all.end() && it->starts_with(s) && looked < 64; ++it, ++looked)
            if (it->size() == s.size() + 1)
                return true;
        return false;
    };
    std::vector<std::string> found;
    forEachString(L, [&](std::string_view s) {
        if (found.size() >= kCandidates || s.size() < kShortest || s.size() > kLongest)
            return;
        if (size_t(std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; })) < kShortest)
            return;
        auto known = before.lower_bound(s);
        if (known != before.end() && std::string_view(*known).starts_with(s))
            return;
        if (untagged.count(s) || step(s) || boilerplate(s, all))
            return;
        if (!env.shownStrings.count(std::hash<std::string_view>{}(s)) && readable(s) && hasWord(s))
            found.emplace_back(s);
    });
    std::sort(found.begin(), found.end());
    std::vector<const std::string*> kept;
    for (size_t i = 0; i < found.size(); ++i)
        if (i + 1 == found.size() || found[i + 1].compare(0, found[i].size(), found[i]) != 0)
            kept.push_back(&found[i]);
    const size_t reported = env.allDecoded ? kCandidates : kReported;
    size_t alike = 0;
    if (!env.allDecoded) {
        std::unordered_map<std::string_view, std::vector<const std::string*>> begin;
        for (const std::string* s : kept)
            if (s->size() >= kPieceOf)
                begin[std::string_view(*s).substr(0, kPieceOf)].push_back(s);
        std::unordered_set<const std::string*> pieces;
        for (std::string_view whole : all)
            if (whole.size() > kPieceOf && !begin.empty() && env.shownStrings.count(std::hash<std::string_view>{}(whole)))
                for (size_t at = 0; at + kPieceOf < whole.size(); ++at)
                    if (const auto found_ = begin.find(whole.substr(at, kPieceOf)); found_ != begin.end())
                        for (const std::string* s : found_->second)
                            if (s->size() < whole.size() && whole.substr(at, s->size()) == *s)
                                pieces.insert(s);
        std::erase_if(kept, [&](const std::string* s) { return pieces.count(s) != 0; });
        std::unordered_map<std::string, size_t> forms;
        std::erase_if(kept, [&](const std::string* s) { return s->find("://") == std::string::npos && ++forms[withoutNumbers(*s)] > kAlike && ++alike; });
    }
    const size_t scraps = env.allDecoded ? 0 : leaveScrapsOut(kept);
    if (kept.size() > reported) {
        std::vector<std::pair<int, const std::string*>> ranked;
        for (const std::string* s : kept)
            ranked.emplace_back(rank(*s), s);
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::sort(ranked.begin(), ranked.begin() + ptrdiff_t(reported), [](const auto& a, const auto& b) { return *a.second < *b.second; });
        for (size_t i = 0; i < kept.size(); ++i)
            kept[i] = ranked[i].second;
    }
    for (size_t i = 0; i < kept.size() && i < reported; ++i) {
        log::Event e;
        e.kind = log::Kind::String;
        e.seq = env.nextSeq++;
        e.target = "decoded";
        e.args.push_back(log::captureString(kept[i]->data(), kept[i]->size()));
        if (i + 1 == std::min(reported, kept.size())) {
            const size_t more = kept.size() - (i + 1);
            if (more + scraps + alike)
                e.message = std::to_string(more + scraps + alike) + " more not listed" + (scraps ? ", " + std::to_string(scraps) + " of them scraps" : "") +
                            (alike ? ", " + std::to_string(alike) + " like these with other numbers" : "");
        }
        logEvent(L, std::move(e));
    }
}

// by LeakD - leakd.fr
}
