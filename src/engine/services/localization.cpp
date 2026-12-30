// LeakD Env Logger - by Prostone - leakd.fr
#include "core/json.h"
#include "engine/internal.h"
#include "engine/services/common.h"
#include "engine/services/localized_text.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string_view>
#include <tuple>

namespace rbx::services {
namespace {

struct Entry {
    std::string key, source, context, example;
    std::map<std::string, std::string> values;

    size_t size() const {
        size_t n = 128 + key.size() + source.size() + context.size() + example.size();
        for (const auto& [locale, value] : values)
            n += 64 + locale.size() + value.size();
        return n;
    }
};
class Places {
public:
    void enter(const std::string& source) {
        if (auto known = of_.find(source); known != of_.end()) {
            ++known->second.second;
            return;
        }
        size_t place = of_.size() + free_.size();
        if (!free_.empty()) {
            place = *free_.begin();
            free_.erase(free_.begin());
        }
        of_.emplace(source, std::pair{place, size_t(1)});
    }
    void leave(const std::string& source) {
        const auto known = of_.find(source);
        if (known == of_.end() || --known->second.second)
            return;
        free_.insert(known->second.first);
        of_.erase(known);
    }
    size_t of(const std::string& source) const { return of_.at(source).first; }

// by LeakD
private:
    std::map<std::string, std::pair<size_t, size_t>> of_;
    std::set<size_t> free_;
};

struct TableData {
    std::vector<Entry> entries;
    Places places;

    size_t size() const {
        size_t n = 0;
        for (const Entry& e : entries)
            n += e.size();
        return n;
    }
    void push(Entry e) {
        places.enter(e.source);
        entries.push_back(std::move(e));
    }
    void drop(size_t i) {
        places.leave(entries[i].source);
        entries.erase(entries.begin() + std::ptrdiff_t(i));
    }
};
struct TranslatorData {
    std::weak_ptr<Instance> table;
    bool oneTable = false;
};

constexpr double kRequestTime = 0.12;
constexpr size_t kMaxEntries = 10'000;
constexpr size_t kMaxText = 64 * 1024;

void counts(lua_State* L, size_t before, size_t now) {
    Env& env = envOf(L);
    if (now > before && !fitsMemory(L, env, now - before))
        raiseError(L, "not enough memory");
    holds(env, *self(L), before, now);
}

std::string limited(std::string s) {
    if (s.size() > kMaxText)
        s.resize(kMaxText);
    return s;
}
std::string argument(lua_State* L, int idx) { return limited(checkString(L, idx)); }

// Discord: prostone_hel - leakd.fr
std::string field(lua_State* L, int table, const char* name) {
    lua_rawgetfield(L, table, name);
    size_t size = 0;
    const char* data = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &size) : "";
    std::string out(data, std::min(size, kMaxText));
    lua_pop(L, 1);
    return out;
}

std::string normal(std::string locale) {
    for (char& c : locale)
        c = c == '_' ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
    return locale;
}

Entry* find(TableData& data, const std::string& key, const std::string& source, const std::string& context) {
    for (Entry& e : data.entries)
        if (key.empty() ? e.key.empty() && e.source == source && e.context == context : e.key == key)
            return &e;
    return nullptr;
}

std::string refusal(const std::string& key, const std::string& source) {
    if (key.empty() && source.empty())
        return "Cannot create entry with empty source text and no key.";
    std::vector<localized::Piece> pieces;
    const std::string problem = localized::split(source, pieces);
    return problem.empty() ? "" : "\"" + source + "\". " + problem;
}

Entry& add(lua_State* L, TableData& data, const std::string& key, const std::string& source, const std::string& context) {
    if (data.entries.size() >= kMaxEntries)
        raiseError(L, "not enough memory");
    Entry e{key, source, context, "", {}};
    counts(L, 0, e.size());
    data.push(std::move(e));
    return data.entries.back();
}

TableData& tableOf(lua_State* L) { return stateOf<TableData>(self(L)); }

void ownFields(lua_State* L) {
    for (const char* name : {"Key", "Source", "Context", "Example", "Values"})
        ownString(L, name);
}

// by LeakD - leakd.fr
std::string at(int index) { return "Entry at index " + std::to_string(index); }

std::string sameTuple(int index, const Entry& e) {
    return at(index) + " has the same (key) or (key,source,context) tuple as another entry. key: \"" + e.key + "\", source: \"" + e.source +
           "\", context: \"" + e.context + "\"";
}

std::string entryField(lua_State* L, int table, const char* name, int index) {
    lua_rawgetfield(L, table, name);
    if (!lua_isnil(L, -1) && lua_type(L, -1) != LUA_TSTRING)
        raiseError(L, at(index) + " had invalid Key/Source/Context: " + at(index) + " \"" + name + "\" was not a string.");
    lua_pop(L, 1);
    return field(L, table, name);
}

bool isList(lua_State* L, int idx) {
    if (lua_objlen(L, idx) > 0)
        return true;
    lua_pushnil(L);
    if (lua_next(L, idx) == 0)
        return true;
    lua_pop(L, 2);
    return false;
}

int setEntries(lua_State* L) {
    ownFields(L);
    TableData& data = tableOf(L);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2) || !isList(L, 2))
        raiseError(L, "entries was not an array.");
    const int n = std::min<int>(lua_objlen(L, 2), int(kMaxEntries));
    TableData made;
    size_t bytes = 0;
    lua_rawcheckstack(L, 8);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        const int t = lua_gettop(L);
        if (!lua_istable(L, t) || isList(L, t))
            raiseError(L, at(i) + " was not a table.");
        Entry e;
        e.key = entryField(L, t, "Key", i);
        e.source = entryField(L, t, "Source", i);
        e.context = entryField(L, t, "Context", i);
        if (const std::string problem = refusal(e.key, e.source); !problem.empty())
            raiseError(L, at(i) + " had invalid Key/Source/Context: " + problem);
        e.example = field(L, t, "Example");
        lua_rawgetfield(L, t, "Values");
        if (lua_isnil(L, -1))
            raiseError(L, at(i) + " had was missing \"Values\".");
        if (!lua_istable(L, -1) || lua_objlen(L, -1) > 0)
            raiseError(L, at(i) + " [\"Values\"] was not a table.");
        lua_pushnil(L);
        while (e.values.size() < 256 && lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING) {
                const std::string locale = limited(lua_tostring(L, -2));
                if (lua_type(L, -1) != LUA_TSTRING)
                    raiseError(L, at(i) + " \"" + locale + "\" was not a string.");
                if (const std::string value = limited(lua_tostring(L, -1)); !value.empty() && !locale.empty())
                    e.values[normal(locale)] = value;
            }
            lua_pop(L, 1);
        }
        lua_settop(L, t - 1);
        if (find(made, e.key, e.source, e.context)) {
            if (!e.key.empty())
                raiseError(L, sameTuple(i, e));
            continue;
        }
        bytes += e.size();
        if (bytes > (16u << 20))
            raiseError(L, "not enough memory");
        made.push(std::move(e));
    }
    counts(L, data.size(), bytes);
    data = std::move(made);
    return 0;
}

// leakd.fr
std::vector<const Entry*> inOrder(const TableData& data) {
    std::vector<std::pair<size_t, const Entry*>> ranked;
    for (const Entry& e : data.entries)
        ranked.emplace_back(data.places.of(e.source), &e);
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return std::tie(a.first, a.second->context, a.second->key) < std::tie(b.first, b.second->context, b.second->key);
    });
    std::vector<const Entry*> out;
    for (const auto& [_, entry] : ranked)
        out.push_back(entry);
    return out;
}

void pushEntry(lua_State* L, const Entry& e) {
    lua_rawcheckstack(L, 6);
    lua_createtable(L, 0, 5);
    for (const auto& [name, value] : {std::pair<const char*, const std::string&>{"Key", e.key}, {"Source", e.source},
             {"Context", e.context}, {"Example", e.example}}) {
        lua_pushlstring(L, value.data(), value.size());
        lua_setfield(L, -2, name);
    }
    lua_createtable(L, 0, int(e.values.size()));
    for (const auto& [locale, value] : e.values) {
        lua_pushlstring(L, locale.data(), locale.size());
        lua_pushlstring(L, value.data(), value.size());
        lua_rawset(L, -3);
    }
    lua_setfield(L, -2, "Values");
}

int pushEntries(lua_State* L, const TableData& data) {
    ownFields(L);
    lua_createtable(L, int(data.entries.size()), 0);
    int i = 0;
    for (const Entry* e : inOrder(data)) {
        pushEntry(L, *e);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

int getEntries(lua_State* L) { return pushEntries(L, tableOf(L)); }

void setValue(lua_State* L, Entry& e, const std::string& locale, const std::string& value) {
    const std::string name = normal(locale);
    const auto old = e.values.find(name);
    const bool kept = !value.empty() && !name.empty();
    counts(L, old == e.values.end() ? 0 : name.size() + old->second.size() + 64, kept ? name.size() + value.size() + 64 : 0);
    if (kept)
        e.values[name] = value;
    else
        e.values.erase(name);
}

// by Prostone
const std::string* valueFor(const Entry& e, const std::string& locale) {
    const auto found = e.values.find(normal(locale));
    return found == e.values.end() ? nullptr : &found->second;
}

void refuseText(lua_State* L, const std::string& value) {
    std::vector<localized::Piece> pieces;
    if (const std::string problem = localized::split(value, pieces); !problem.empty())
        raiseError(L, problem);
}

void refuseEntry(lua_State* L, const std::string& key, const std::string& source) {
    if (const std::string problem = refusal(key, source); !problem.empty())
        raiseError(L, problem);
}

int setEntryValue(lua_State* L) {
    TableData& data = tableOf(L);
    const std::string key = argument(L, 2), source = argument(L, 3), context = argument(L, 4), locale = argument(L, 5), value = argument(L, 6);
    refuseEntry(L, key, source);
    refuseText(L, value);
    Entry* e = find(data, key, source, context);
    setValue(L, e ? *e : add(L, data, key, source, context), locale, value);
    return 0;
}

template <std::string Entry::*member>
int setEntryField(lua_State* L) {
    TableData& data = tableOf(L);
    const std::string key = argument(L, 2), source = argument(L, 3), context = argument(L, 4), value = argument(L, 5);
    refuseEntry(L, key, source);
    Entry* e = find(data, key, source, context);
    Entry changed = e ? *e : Entry{key, source, context, "", {}};
    changed.*member = value;
    refuseEntry(L, changed.key, changed.source);
    if (const Entry* other = find(data, changed.key, changed.source, changed.context); other && other != e)
        raiseError(L, "The modified entry would conflict with an existing entry.");
    if (e) {
        counts(L, e->size(), changed.size());
        data.places.leave(e->source);
        data.places.enter(changed.source);
        *e = std::move(changed);
    } else
        add(L, data, changed.key, changed.source, changed.context);
    return 0;
}

// made by Prostone - leakd.fr
int setEntryExample(lua_State* L) {
    const std::string key = argument(L, 2), source = argument(L, 3), context = argument(L, 4), value = argument(L, 5);
    refuseEntry(L, key, source);
    if (Entry* e = find(tableOf(L), key, source, context)) {
        counts(L, e->example.size(), value.size());
        e->example = value;
    }
    return 0;
}

int removeEntry(lua_State* L) {
    TableData& data = tableOf(L);
    std::string key = argument(L, 2), source = argument(L, 3), context = argument(L, 4);
    if (Entry* e = find(data, key, source, context)) {
        counts(L, e->size(), 0);
        data.drop(size_t(e - data.entries.data()));
    }
    return 0;
}

int removeEntryValue(lua_State* L) {
    TableData& data = tableOf(L);
    std::string key = argument(L, 2), source = argument(L, 3), context = argument(L, 4), locale = argument(L, 5);
    if (Entry* e = find(data, key, source, context))
        setValue(L, *e, locale, "");
    return 0;
}

int removeTargetLocale(lua_State* L) {
    std::string locale = argument(L, 2);
    for (Entry& e : tableOf(L).entries)
        if (const auto value = e.values.find(locale); value != e.values.end()) {
            counts(L, locale.size() + value->second.size() + 64, 0);
            e.values.erase(value);
        }
    return 0;
}

int removeKey(lua_State* L) {
    TableData& data = tableOf(L);
    const std::string key = argument(L, 2);
    if (Entry* e = key.empty() ? nullptr : find(data, key, "", "")) {
        counts(L, e->size(), 0);
        data.drop(size_t(e - data.entries.data()));
    }
    return 0;
}

// LeakD Env Logger
int setEntry(lua_State* L) {
    TableData& data = tableOf(L);
    const std::string key = argument(L, 2), locale = argument(L, 3), value = argument(L, 4);
    refuseEntry(L, key, "");
    refuseText(L, value);
    Entry* found = find(data, key, "", "");
    setValue(L, found ? *found : add(L, data, key, "", ""), locale, value);
    return 0;
}

int getString(lua_State* L) {
    const std::string locale = argument(L, 2), key = argument(L, 3);
    const Entry* e = key.empty() ? nullptr : find(tableOf(L), key, "", "");
    if (!e)
        raiseError(L, "LocalizationTable does not contain key \"" + key + "\"");
    const std::string* value = valueFor(*e, locale);
    if (!value)
        raiseError(L, "LocalizationTable entry with key \"" + key + "\" does not contain locale \"" + locale + "\"");
    lua_pushlstring(L, value->data(), value->size());
    return 1;
}

int getContents(lua_State* L) {
    json::Value root;
    root.type = json::Value::Type::Array;
    auto str = [](const std::string& s) {
        json::Value v;
        v.type = json::Value::Type::String;
        v.string = s;
        return v;
    };
    for (const Entry* entry : inOrder(tableOf(L))) {
        const Entry& e = *entry;
        json::Value item, values;
        item.type = values.type = json::Value::Type::Object;
        for (const auto& [locale, value] : e.values)
            values.object.emplace_back(locale, str(value));
        for (const auto& [name, value] : {std::pair<const char*, const std::string&>{"key", e.key}, {"context", e.context},
                 {"examples", e.example}, {"source", e.source}})
            if (!value.empty())
                item.object.emplace_back(name, str(value));
        item.object.emplace_back("values", std::move(values));
        root.array.push_back(std::move(item));
    }
    std::string out = json::stringify(root);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

// by LeakD
int setContents(lua_State* L) {
    TableData& data = tableOf(L);
    std::string text = checkString(L, 2);
    if (text.size() > (4u << 20))
        raiseError(L, "not enough memory");
    std::optional<json::Value> root = json::parse(text);
    if (!root)
        raiseError(L, "JSON parse error: Invalid value.");
    if (root->type != json::Value::Type::Array)
        raiseError(L, "Root is not an array");
    TableData made;
    size_t bytes = 0;
    int index = 0;
    for (const json::Value& item : root->array) {
        ++index;
        if (item.type != json::Value::Type::Object || made.entries.size() >= kMaxEntries)
            continue;
        auto get = [&](const char* name) {
            const json::Value* v = item.find(name);
            return v && v->type == json::Value::Type::String ? limited(v->string) : std::string();
        };
        Entry e{get("key"), get("source"), get("context"), get("examples"), {}};
        if (e.example.empty())
            e.example = get("example");
        if (const std::string problem = refusal(e.key, e.source); !problem.empty())
            raiseError(L, problem);
        const json::Value* values = item.find("values");
        if (!values)
            raiseError(L, "Entry does not have \"values\"");
        for (const auto& [locale, value] : values->object) {
            if (value.type != json::Value::Type::String || e.values.size() >= 256)
                continue;
            std::vector<localized::Piece> pieces;
            if (const std::string problem = localized::split(value.string, pieces); !problem.empty())
                raiseError(L, "Entry had invalid value \"" + value.string + "\" for locale \"" + locale + "\": " + problem);
            if (!value.string.empty())
                e.values[normal(limited(locale))] = limited(value.string);
        }
        if (find(made, e.key, e.source, e.context))
            raiseError(L, sameTuple(index, e));
        bytes += e.size();
        made.push(std::move(e));
    }
    counts(L, data.size(), bytes);
    data = std::move(made);
    return 0;
}

// Discord: prostone_hel - leakd.fr
InstanceRef newTranslator(lua_State* L, const std::string& locale) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + (256u << 10) > env.memoryLimit)
        raiseError(L, "not enough memory");
    InstanceRef translator = make(env, nullptr, "Translator", "Instance");
    if (!translator)
        raiseError(L, "not enough memory");
    translator->properties["LocaleId"] = normal(locale.substr(0, 1024));
    return translator;
}

int getTableTranslator(lua_State* L) {
    InstanceRef table = self(L);
    InstanceRef translator = newTranslator(L, checkString(L, 2));
    TranslatorData& data = stateOf<TranslatorData>(translator);
    data.table = table;
    data.oneTable = true;
    pushInstance(L, translator);
    return 1;
}

std::vector<InstanceRef> gameTables(lua_State* L) {
    std::vector<InstanceRef> out, open;
    if (InstanceRef service = getService(envOf(L), "LocalizationService"))
        open.push_back(service);
    const auto below = [&open](const InstanceRef& node) {
        for (const InstanceRef& child : node->children)
            if (child->isA("LocalizationTable"))
                open.push_back(child);
    };
    while (!open.empty() && out.size() < 10'000) {
        const InstanceRef node = std::move(open.back());
        open.pop_back();
        if (node->isA("LocalizationTable"))
            out.push_back(node);
        below(node);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

std::vector<InstanceRef> rootTables(InstanceRef object) {
    std::vector<InstanceRef> out;
    for (; object && out.empty(); object = object->parent.lock())
        if (object->isA("GuiBase2d"))
            for (InstanceRef node = link(*object, "RootLocalizationTable"); node; node = node->parent.lock())
                if (node->isA("LocalizationTable"))
                    out.push_back(node);
    return out;
}

// by LeakD - leakd.fr
std::vector<InstanceRef> sources(lua_State* L, const InstanceRef& translator) {
    const TranslatorData& data = stateOf<TranslatorData>(translator);
    if (!data.oneTable)
        return gameTables(L);
    std::vector<InstanceRef> out;
    for (InstanceRef node = data.table.lock(); node; node = node->parent.lock())
        if (node->isA("LocalizationTable"))
            out.push_back(node);
    return out;
}

std::string language(const std::string& locale) { return normal(locale.substr(0, locale.find_first_of("-_"))); }

const std::string* textFor(const Entry& e, const std::string& locale) {
    if (const std::string* value = valueFor(e, locale))
        return value;
    const std::string wanted = language(locale);
    if (const std::string* value = valueFor(e, wanted))
        return value;
    for (const auto& [name, value] : e.values)
        if (language(name) == wanted)
            return &value;
    return nullptr;
}

std::string filled(lua_State* L, const std::string& text, int args, const std::string& locale) {
    std::vector<localized::Piece> pieces;
    if (const std::string problem = localized::split(text, pieces); !problem.empty())
        raiseError(L, problem);
    return localized::fill(L, pieces, args, locale);
}

int formatByKey(lua_State* L) {
    InstanceRef translator = self(L);
    std::string key = argument(L, 2);
    std::string locale = text(*translator, "LocaleId");
    if (!key.empty())
        for (const InstanceRef& table : sources(L, translator)) {
            const bool own = language(text(*table, "SourceLocaleId")) == language(locale);
            for (const Entry& e : stateOf<TableData>(table).entries) {
                const std::string* value = e.key == key ? textFor(e, locale) : nullptr;
                if (!value && own && e.key == key && !e.source.empty())
                    value = &e.source;
                if (value) {
                    std::string out = filled(L, *value, 3, locale);
                    lua_pushlstring(L, out.data(), out.size());
                    return 1;
                }
            }
        }
    raiseError(L, "Key " + key + " not found for locale " + locale);
}

// leakd.fr
int translate(lua_State* L) {
    InstanceRef translator = self(L);
    if (lua_gettop(L) >= 2 && lua_isnil(L, 2))
        raiseError(L, "Context must be an Instance.");
    const InstanceRef from = checkObject(L, 2);
    std::string source = checkString(L, 3);
    std::string locale = text(*translator, "LocaleId");
    if (!source.empty()) {
        const std::string place = from->fullName();
        for (const InstanceRef& table : sources(L, translator)) {
            const std::string* found = nullptr;
            size_t most = 0;
            for (const Entry* e : inOrder(stateOf<TableData>(table)))
                if (e->source == source)
                    if (const std::string* value = textFor(*e, locale)) {
                        const auto ends = std::mismatch(e->context.rbegin(), e->context.rend(), place.rbegin(), place.rend());
                        const size_t alike = e->context == place ? std::string::npos : size_t(ends.first - e->context.rbegin());
                        if (!found || alike >= most) {
                            found = value;
                            most = alike;
                        }
                    }
            if (found) {
                lua_pushlstring(L, found->data(), found->size());
                return 1;
            }
        }
        for (const InstanceRef& table : sources(L, translator))
            for (const Entry* e : inOrder(stateOf<TableData>(table))) {
                std::vector<localized::Piece> pieces;
                const std::string* value = textFor(*e, locale);
                if (!value || e->source.find('{') == std::string::npos || !localized::split(e->source, pieces).empty())
                    continue;
                const auto values = localized::recognize(pieces, source);
                if (!values)
                    continue;
                std::vector<localized::Piece> target;
                if (!localized::split(*value, target).empty())
                    continue;
                std::string out;
                for (const localized::Piece& piece : target) {
                    if (!piece.parameter) {
                        out += piece.text;
                        continue;
                    }
                    size_t at = 0;
                    for (const localized::Piece& known : pieces) {
                        if (!known.parameter)
                            continue;
                        if (known.text == piece.text) {
                            out += (*values)[at];
                            break;
                        }
                        ++at;
                    }
                }
                lua_pushlstring(L, out.data(), out.size());
                return 1;
            }
    }
    lua_pushlstring(L, source.data(), source.size());
    return 1;
}

// by Prostone
std::string playerLocale(lua_State* L) {
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    if (lua_isnil(L, 2))
        raiseError(L, "Player cannot be nil");
    InstanceRef player = checkObject(L, 2);
    if (!player->isA("Player"))
        raiseError(L, "Instance was not a player");
    return text(*player, "LocaleId");
}

int getTranslatorForPlayer(lua_State* L) {
    pushInstance(L, newTranslator(L, playerLocale(L)));
    return 1;
}

int getTranslatorForPlayerAsync(lua_State* L) {
    if (lua_isnil(L, 2))
        missingArgument(L, 1);
    pushInstance(L, newTranslator(L, playerLocale(L)));
    return yieldWith(L, kRequestTime, 1);
}

int getTranslatorForLocaleAsync(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    size_t size = 0;
    const char* data = luaL_tolstring(L, 2, &size);
    std::string locale(data, std::min<size_t>(size, 1024));
    lua_pop(L, 1);
    if (locale.size() < 2)
        raiseError(L, "Too few characters in locale id!");
    pushInstance(L, newTranslator(L, locale));
    return yieldWith(L, kRequestTime, 1);
}

int getTableEntries(lua_State* L) {
    std::vector<InstanceRef> tables = lua_isnoneornil(L, 2) ? std::vector<InstanceRef>() : rootTables(checkObject(L, 2));
    for (InstanceRef& table : gameTables(L))
        tables.push_back(std::move(table));
    lua_createtable(L, int(tables.size()) + 1, 0);
    int i = 0;
    for (const InstanceRef& table : tables) {
        pushEntries(L, stateOf<TableData>(table));
        lua_rawseti(L, -2, ++i);
    }
    lua_newtable(L);
    lua_rawseti(L, -2, ++i);
    return 1;
}

// made by Prostone - leakd.fr
int getCorescriptLocalizations(lua_State* L) {
    InstanceRef gui = getService(envOf(L), "CoreGui");
    std::vector<InstanceRef> tables;
    if (InstanceRef table = gui ? gui->findFirstChild("CoreScriptLocalization") : nullptr)
        tables.push_back(table);
    pushInstances(L, tables);
    return 1;
}

}

void openLocalization() {
    registerStateCopy("LocalizationTable", copyState<TableData>);

    registerMethod("LocalizationTable", "SetEntries", setEntries);
    registerMethod("LocalizationTable", "GetEntries", getEntries);
    registerMethod("LocalizationTable", "SetEntryValue", setEntryValue);
    registerMethod("LocalizationTable", "SetEntryContext", setEntryField<&Entry::context>);
    registerMethod("LocalizationTable", "SetEntryExample", setEntryExample);
    registerMethod("LocalizationTable", "SetEntryKey", setEntryField<&Entry::key>);
    registerMethod("LocalizationTable", "SetEntrySource", setEntryField<&Entry::source>);
    registerMethod("LocalizationTable", "RemoveEntry", removeEntry);
    registerMethod("LocalizationTable", "RemoveEntryValue", removeEntryValue);
    registerMethod("LocalizationTable", "RemoveTargetLocale", removeTargetLocale);
    registerMethod("LocalizationTable", "RemoveKey", removeKey);
    registerMethod("LocalizationTable", "SetEntry", setEntry);
    registerMethod("LocalizationTable", "GetString", getString);
    registerMethod("LocalizationTable", "GetContents", getContents);
    registerMethod("LocalizationTable", "SetContents", setContents);
    registerMethod("LocalizationTable", "GetTranslator", getTableTranslator);

    registerMethod("Translator", "FormatByKey", formatByKey);
    registerMethod("Translator", "Translate", translate);

    registerMethod("LocalizationService", "GetTranslatorForPlayer", getTranslatorForPlayer);
    registerMethod("LocalizationService", "GetTranslatorForPlayerAsync", getTranslatorForPlayerAsync, finishYield);
    registerMethod("LocalizationService", "GetTranslatorForLocaleAsync", getTranslatorForLocaleAsync, finishYield);
    registerMethod("LocalizationService", "GetTableEntries", getTableEntries);
    registerMethod("LocalizationService", "GetCorescriptLocalizations", getCorescriptLocalizations);
}

}
