// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/gui.h"
#include "engine/services/media.h"
#include "engine/services/memory_charge.h"
#include "engine/services/selector.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>

namespace rbx::services {
namespace {

struct Values : std::map<std::string, Variant> {
    size_t bytes = 0;
};

struct StyleData {
    Values properties;
    Values transitions;
    std::set<std::weak_ptr<Instance>, std::owner_less<>> dropped;
    MemoryCharge charge;
};

StyleData& dataOf(const InstanceRef& inst) { return stateOf<StyleData>(inst); }

void ruleWritten(lua_State* L, const InstanceRef& rule);

std::shared_ptr<void> copyData(const Instance& source) {
    auto copy = std::static_pointer_cast<StyleData>(copyState<StyleData>(source));
    if (copy)
        copy->dropped.clear();
    return copy;
}

std::optional<Variant> storable(lua_State* L, int idx) {
    std::optional<Variant> v = lua_isnoneornil(L, idx) ? Variant() : dt::toVariant(L, idx);
    if (!v || std::holds_alternative<InstanceRef>(*v))
        return std::nullopt;
    return v;
}

// Discord: prostone_hel - leakd.fr
size_t weight(const std::string& name, const Variant& v) {
    const std::string* s = std::get_if<std::string>(&v);
    return 64 + name.size() + (s ? s->size() : 0);
}

void store(Values& values, const std::string& name, const Variant& value) {
    if (auto was = values.find(name); was != values.end()) {
        values.bytes -= weight(name, was->second);
        values.erase(was);
    }
    if (value.index() != 0) {
        values.bytes += weight(name, value);
        values[name] = value;
    }
}

void storeOne(lua_State* L, StyleData& data, Values& values, const std::string& name, const Variant& value) {
    if (value.index() != 0 && !fitsMemory(L, envOf(L), weight(name, value)))
        raiseError(L, "not enough memory");
    store(values, name, value);
    data.charge.set(L, data.properties.bytes + data.transitions.bytes);
}

void storeAll(lua_State* L, StyleData& data, Values& values, int idx, bool (*accepts)(const Variant&)) {
    Values next;
    for (int it = 0; (it = lua_rawiter(L, idx, it)) >= 0; lua_pop(L, 2)) {
        if (lua_type(L, -2) != LUA_TSTRING)
            continue;
        size_t size = 0;
        const char* name = lua_tolstring(L, -2, &size);
        if (std::optional<Variant> v = storable(L, lua_gettop(L)); v && accepts(*v))
            store(next, std::string(name, size), *v);
        if (!fitsMemory(L, envOf(L), next.bytes))
            raiseError(L, "not enough memory");
    }
    values = std::move(next);
    data.charge.set(L, data.properties.bytes + data.transitions.bytes);
}

int pushAll(lua_State* L, const Values& values) {
    lua_createtable(L, 0, int(values.size()));
    for (const auto& [name, value] : values) {
        pushText(L, name);
        dt::push(L, value);
        lua_rawset(L, -3);
    }
    return 1;
}

// by LeakD - leakd.fr
int pushOne(lua_State* L, const Values& values, const std::string& name) {
    auto it = values.find(name);
    dt::push(L, it == values.end() ? Variant() : it->second);
    return 1;
}

bool anything(const Variant&) { return true; }
bool isTransition(const Variant& v) {
    return std::holds_alternative<TweenInfo>(v) || std::holds_alternative<std::string>(v) || v.index() == 0;
}

std::vector<InstanceRef> rulesOf(const InstanceRef& base) {
    std::vector<InstanceRef> out;
    const StyleData& data = dataOf(base);
    for (const InstanceRef& child : base->children)
        if (child->isA("StyleRule") && !data.dropped.count(child))
            out.push_back(child);
    std::stable_sort(out.begin(), out.end(), [](const InstanceRef& a, const InstanceRef& b) { return number(*a, "Priority") < number(*b, "Priority"); });
    return out;
}

int getStyleRules(lua_State* L) {
    pushInstances(L, rulesOf(self(L)));
    return 1;
}

int insertStyleRule(lua_State* L) {
    Args args(L);
    InstanceRef base = self(L), rule = args.object(1);
    if (!rule)
        raiseError(L, "InsertStyleRule(): Expected StyleRule, got nil");
    if (args.given(2))
        setProperty(L, rule, "Priority", args.num(2));
    dataOf(base).dropped.erase(rule);
    setParent(L, rule, base);
    fire(L, base, "StyleRulesChanged");
    return 0;
}

std::vector<InstanceRef> instancesAt(lua_State* L, int idx, const char* className) {
    std::vector<InstanceRef> out;
    if (!lua_istable(L, idx))
        castError(L, idx, "Array");
    for (int i = 1, n = lua_objlen(L, idx); i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        InstanceRef inst = toInstance(L, -1);
        if (!inst)
            raiseError(L, "Unable to cast value to Object");
        if (!inst->isA(className))
            raiseError(L, std::string("Expected ") + className + " at index " + std::to_string(i - 1) + ", got " + inst->cls->name);
        lua_pop(L, 1);
        out.push_back(inst);
    }
    return out;
}

// leakd.fr
int setStyleRules(lua_State* L) {
    Args args(L);
    InstanceRef base = self(L);
    std::vector<InstanceRef> rules = instancesAt(L, Args::at(1), "StyleRule");
    for (const InstanceRef& old : rulesOf(base))
        if (std::find(rules.begin(), rules.end(), old) == rules.end())
            setParent(L, old, nullptr);
    auto& dropped = dataOf(base).dropped;
    dropped.clear();
    for (size_t i = 0; i < rules.size(); ++i) {
        setProperty(L, rules[i], "Priority", double(i));
        if (rules[i]->parent.lock() == base)
            dropped.insert(rules[i]);
        else
            setParent(L, rules[i], base);
    }
    fire(L, base, "StyleRulesChanged");
    return 0;
}

std::vector<InstanceRef> derivesOf(const InstanceRef& sheet) {
    std::vector<InstanceRef> links, out;
    for (const InstanceRef& child : sheet->children)
        if (child->isA("StyleDerive"))
            links.push_back(child);
    std::stable_sort(links.begin(), links.end(), [](const InstanceRef& a, const InstanceRef& b) { return number(*a, "Priority") < number(*b, "Priority"); });
    for (const InstanceRef& derive : links)
        if (InstanceRef from = link(*derive, "StyleSheet"))
            out.push_back(from);
    return out;
}

int getDerives(lua_State* L) {
    pushInstances(L, derivesOf(self(L)));
    return 1;
}

int setDerives(lua_State* L) {
    Args args(L);
    InstanceRef sheet = self(L);
    std::vector<InstanceRef> from = instancesAt(L, Args::at(1), "StyleSheet");
    for (const InstanceRef& child : std::vector<InstanceRef>(sheet->children))
        if (child->isA("StyleDerive"))
            destroy(L, child);
    for (size_t i = 0; i < from.size(); ++i) {
        InstanceRef derive = make(envOf(L), nullptr, "StyleDerive", ("Derive from " + from[i]->name).c_str());
        derive->properties["StyleSheet"] = from[i];
        derive->properties["Priority"] = double(i);
        setParent(L, derive, sheet);
    }
    return 0;
}

// by Prostone
int getProperties(lua_State* L) { return pushAll(L, dataOf(self(L)).properties); }

int getPropertyMethod(lua_State* L) {
    Args args(L);
    return pushOne(L, dataOf(self(L)).properties, args.str(1));
}

int setPropertyMethod(lua_State* L) {
    Args args(L);
    InstanceRef rule = self(L);
    if (std::optional<Variant> v = storable(L, Args::at(2))) {
        storeOne(L, dataOf(rule), dataOf(rule).properties, args.str(1), *v);
        ruleWritten(L, rule);
    }
    return 0;
}

int setProperties(lua_State* L) {
    Args args(L);
    InstanceRef rule = self(L);
    storeAll(L, dataOf(rule), dataOf(rule).properties, Args::at(1), anything);
    ruleWritten(L, rule);
    return 0;
}

int getPropertyTransitions(lua_State* L) { return pushAll(L, dataOf(self(L)).transitions); }

int getDefaultPropertyTransition(lua_State* L) { return pushOne(L, dataOf(self(L)).transitions, "*"); }

void setTransition(lua_State* L, const std::string& property, int idx) {
    StyleData& data = dataOf(self(L));
    if (std::optional<Variant> v = storable(L, idx); v && isTransition(*v))
        storeOne(L, data, data.transitions, property, *v);
}

int setPropertyTransition(lua_State* L) {
    Args args(L);
    setTransition(L, args.str(1), Args::at(2));
    return 0;
}

int setDefaultPropertyTransition(lua_State* L) {
    setTransition(L, "*", Args::at(1));
    return 0;
}

// made by Prostone - leakd.fr
int setPropertyTransitions(lua_State* L) {
    Args args(L);
    StyleData& data = dataOf(self(L));
    storeAll(L, data, data.transitions, Args::at(1), isTransition);
    return 0;
}

int getConditions(lua_State* L) { return pushAll(L, dataOf(self(L)).properties); }

int getCondition(lua_State* L) {
    Args args(L);
    return pushOne(L, dataOf(self(L)).properties, args.str(1));
}

int setCondition(lua_State* L) {
    Args args(L);
    StyleData& data = dataOf(self(L));
    if (std::optional<Variant> v = storable(L, Args::at(2)))
        storeOne(L, data, data.properties, args.str(1), *v);
    stylesTouched(L);
    return 0;
}

int setConditions(lua_State* L) {
    Args args(L);
    StyleData& data = dataOf(self(L));
    storeAll(L, data, data.properties, Args::at(1), anything);
    stylesTouched(L);
    return 0;
}

Variant valueOf(lua_State* L, const InstanceRef& inst, const char* property) {
    const api::Member* member = inst ? inst->cls->findMember(property) : nullptr;
    if (!member || member->kind != api::MemberKind::Property)
        return {};
    pushProperty(L, inst, property);
    Variant out = dt::toVariant(L, -1).value_or(Variant());
    lua_pop(L, 1);
    return out;
}

bool conditionHolds(lua_State* L, const InstanceRef& parent, const std::string& name, const Variant& wanted) {
    const Vector2* limit = std::get_if<Vector2>(&wanted);
    Vector2 size;
    if (parent->isA("GuiBase2d"))
        if (Variant v = valueOf(L, parent, "AbsoluteSize"); std::holds_alternative<Vector2>(v))
            size = std::get<Vector2>(v);
    if (name == "MinSize")
        return limit && size.x >= limit->x && size.y >= limit->y;
    if (name == "MaxSize")
        return limit && size.x < limit->x && size.y < limit->y;
    if (name == "AspectRatioRange") {
        const NumberRange* range = std::get_if<NumberRange>(&wanted);
        return range && size.y > 0 && size.x / size.y >= range->min && size.x / size.y < range->max;
    }
    const char* service = name == "PreferredInput" ? "UserInputService" : "GuiService";
    if (name != "PreferredInput" && name != "PreferredTextSize" && name != "ReducedMotionEnabled" && name != "ViewportDisplaySize")
        return true;
    return dt::repr(valueOf(L, getService(envOf(L), service), name.c_str())) == dt::repr(wanted);
}

// LeakD Env Logger
void getIsActive(lua_State* L, const InstanceRef& query) {
    Env& env = envOf(L);
    InstanceRef parent = query->parent.lock();
    const Values& conditions = dataOf(query).properties;
    bool active = parent && parent->isDescendantOf(env.game.get()) && !conditions.empty() &&
                  std::all_of(conditions.begin(), conditions.end(), [&](const auto& c) { return conditionHolds(L, parent, c.first, c.second); });
    lua_pushboolean(L, active);
}

constexpr int kMaxSheets = 256;
std::atomic<bool> anyLink{false};

struct Applied {
    std::vector<std::weak_ptr<Instance>> links, objects;
    std::set<uint64_t> written;
    enum { No, Later, Soon } queued = No;
};

Applied* appliedIn(Env& env) {
    InstanceRef service = getService(env, "StylingService");
    return service ? &stateOf<Applied>(service) : nullptr;
}

std::vector<InstanceRef> withDerived(const InstanceRef& sheet) {
    std::vector<InstanceRef> out, pending{sheet};
    while (!pending.empty() && out.size() < size_t(kMaxSheets)) {
        InstanceRef next = pending.back();
        pending.pop_back();
        if (std::find(out.begin(), out.end(), next) != out.end())
            continue;
        out.push_back(next);
        for (const InstanceRef& from : derivesOf(next))
            pending.push_back(from);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

struct FlatRule {
    std::vector<selector::Complex> selectors;
    const Values* properties;
    uint64_t id;
};

void flatten(const InstanceRef& base, const std::vector<selector::Complex>* outer, int depth, std::vector<FlatRule>& out) {
    for (const InstanceRef& rule : rulesOf(base)) {
        if (out.size() >= 20'000)
            return;
        std::vector<selector::Complex> own, joined;
        try {
            own = selector::parse(text(*rule, "Selector"), {.styles = true});
        } catch (const selector::Error&) {
            continue;
        }
        if (!outer)
            joined = std::move(own);
        else
            for (const selector::Complex& above : *outer)
                for (const selector::Complex& here : own)
                    if (joined.size() < 1000)
                        joined.push_back(selector::nested(above, here));
        out.push_back({std::move(joined), &dataOf(rule).properties, rule->id});
        if (depth < 32) {
            const std::vector<selector::Complex> mine = out.back().selectors;
            flatten(rule, &mine, depth + 1, out);
        }
    }
}

// by LeakD
struct Sheet {
    std::vector<InstanceRef> sheets;
    std::vector<FlatRule> rules;

    explicit Sheet(const InstanceRef& sheet) : sheets(withDerived(sheet)) {
        for (const InstanceRef& each : sheets)
            flatten(each, nullptr, 0, rules);
    }

    Variant resolve(Variant value) const {
        for (int depth = 0; depth < 8; ++depth) {
            const std::string* token = std::get_if<std::string>(&value);
            if (!token || token->size() < 2 || (*token)[0] != '$')
                break;
            const std::string name = token->substr(1);
            Variant found;
            for (const InstanceRef& sheet : sheets)
                if (auto it = sheet->attributes.find(name); it != sheet->attributes.end())
                    found = it->second;
            if (found.index() == 0)
                return Variant();
            value = found;
        }
        return value;
    }
};

const api::Member* propertyNamed(const Instance& inst, const std::string& name) {
    const api::Member* member = name.find('\0') == std::string::npos ? inst.cls->findMember(name) : nullptr;
    return member && member->kind == api::MemberKind::Property ? member : nullptr;
}

using Given = std::map<std::string, Variant, std::less<>>;

void take(const Sheet& sheet, const Instance& inst, const Values& values, Given& out) {
    for (const auto& [name, value] : values) {
        const api::Member* member = propertyNamed(inst, name);
        if (!member || (member->flags & api::kReadOnly) || std::string_view(member->name) == "Name" || std::string_view(member->name) == "Parent")
            continue;
        Variant given = sheet.resolve(value);
        if (given.index() != 0 && given.index() == getProperty(inst, *member).index())
            out[member->name] = std::move(given);
    }
}

// Discord: prostone_hel - leakd.fr
struct Look {
    Given values;
    std::map<std::string, Given> parts;
    bool told = false;
};

Look lookOf(lua_State* L, const Sheet& sheet, const InstanceRef& inst, const std::set<uint64_t>& written) {
    Look out;
    for (const FlatRule& rule : sheet.rules)
        for (const selector::Complex& each : rule.selectors) {
            if ((rule.properties->empty() && !written.contains(rule.id)) || !selector::matches(L, each, inst, envOf(L).game))
                continue;
            if (each.pseudo.empty()) {
                out.told = out.told || written.contains(rule.id);
                take(sheet, *inst, *rule.properties, out.values);
                continue;
            }
            const std::string className = each.pseudo.substr(0, each.pseudo.find('#'));
            const api::Class* cls = api::findClass(className);
            if (!cls || !cls->isA("UIBase"))
                continue;
            Instance like;
            like.cls = cls;
            take(sheet, like, *rule.properties, out.parts[each.pseudo]);
        }
    return out;
}

bool sameGiven(const Given& a, const Given& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) {
        return x.first == y.first && x.second.index() == y.second.index() && dt::repr(x.second) == dt::repr(y.second);
    });
}

size_t bytesOf(const Given& values) {
    size_t out = 0;
    for (const auto& [name, value] : values)
        out += 64 + name.size() + variantBytes(value);
    return out;
}

void wear(lua_State* L, const InstanceRef& inst, Look look) {
    Env& env = envOf(L);
    size_t before = 0, now = bytesOf(look.values);
    for (const auto& [_, values] : look.parts)
        now += bytesOf(values);
    if (inst->styled) {
        before = bytesOf(inst->styled->values);
        for (const auto& [_, part] : inst->styled->parts)
            before += part->styled ? bytesOf(part->styled->values) : 0;
    }
    if (now > before && !fitsMemory(L, env, now - before))
        return;
    holds(env, *inst, before, now);
    if (!inst->styled) {
        if (look.values.empty() && look.parts.empty())
            return;
        inst->styled = std::make_shared<Styled>();
    }
    Styled& styled = *inst->styled;
    bool parts = styled.parts.size() != look.parts.size();
    std::map<std::string, InstanceRef> made;
    for (auto& [pseudo, values] : look.parts) {
        InstanceRef& part = made[pseudo];
        if (auto was = styled.parts.find(pseudo); was != styled.parts.end())
            part = was->second;
        if (!part) {
            const size_t hash = pseudo.find('#');
            part = createInstance(env, pseudo.substr(0, hash));
            if (hash != std::string::npos)
                part->name = pseudo.substr(hash + 1);
        }
        if (!part->styled)
            part->styled = std::make_shared<Styled>();
        parts = parts || !sameGiven(part->styled->values, values);
        part->styled->values = std::move(values);
    }
    std::vector<std::string> changed;
    for (const auto& [name, value] : look.values)
        if (auto was = styled.values.find(name); was == styled.values.end() || dt::repr(was->second) != dt::repr(value))
            changed.push_back(name);
    for (const auto& [name, _] : styled.values)
        if (!look.values.count(name))
            changed.push_back(name);
    styled.values = std::move(look.values);
    styled.parts = std::move(made);
    if (!changed.empty() || look.told) {
        fire(L, inst, "StyledPropertiesChanged");
        for (const std::string& name : changed)
            fire(L, inst, ("Styled:" + name).c_str());
    }
    if (!changed.empty() || parts)
        guiRestyled(L, inst);
}

// by LeakD - leakd.fr
int applyStyles(lua_State* L) {
    Env& env = envOf(L);
    Applied* applied = appliedIn(env);
    if (!applied)
        return 0;
    if (std::exchange(applied->queued, Applied::No) == Applied::No)
        return 0;
    const std::set<uint64_t> written = std::exchange(applied->written, {});
    std::vector<std::pair<size_t, InstanceRef>> roots;
    std::erase_if(applied->links, [&](const std::weak_ptr<Instance>& weak) {
        const InstanceRef styleLink = weak.lock();
        if (!styleLink || styleLink->destroyed)
            return true;
        const InstanceRef root = styleLink->parent.lock();
        if (!root || !styleLink->isDescendantOf(env.game.get()) || root->findFirstChildOfClass("StyleLink") != styleLink)
            return false;
        size_t depth = 0;
        for (InstanceRef at = root; at; at = at->parent.lock())
            ++depth;
        roots.emplace_back(depth, styleLink);
        return false;
    });
    std::stable_sort(roots.begin(), roots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::map<const Instance*, std::unique_ptr<Sheet>> sheets;
    std::vector<InstanceRef> order;
    std::unordered_map<uint64_t, const Sheet*> under;
    for (const auto& [_, styleLink] : roots) {
        const InstanceRef sheet = link(*styleLink, "StyleSheet"), root = styleLink->parent.lock();
        const Sheet* rules = nullptr;
        if (sheet && sheet->isDescendantOf(env.game.get())) {
            std::unique_ptr<Sheet>& read = sheets[sheet.get()];
            if (!read)
                read = std::make_unique<Sheet>(sheet);
            rules = read.get();
        }
        std::vector<InstanceRef> all{root};
        root->collectDescendants(all);
        for (const InstanceRef& inst : all) {
            if (!inst->isA("GuiObject") && !inst->isA("UIBase"))
                continue;
            if (under.insert_or_assign(inst->id, rules).second)
                order.push_back(inst);
        }
    }
    for (const std::weak_ptr<Instance>& weak : applied->objects)
        if (const InstanceRef inst = weak.lock(); inst && under.try_emplace(inst->id, nullptr).second)
            order.push_back(inst);
    applied->objects.clear();
    for (const InstanceRef& inst : order) {
        if (env.expired())
            break;
        const Sheet* sheet = under[inst->id];
        wear(L, inst, sheet && !inst->destroyed ? lookOf(L, *sheet, inst, written) : Look{});
        if (inst->styled && (!inst->styled->values.empty() || !inst->styled->parts.empty()))
            applied->objects.push_back(inst);
        else
            inst->styled.reset();
    }
    return 0;
}

// leakd.fr
int getStyled(lua_State* L) {
    Args args(L);
    InstanceRef inst = self(L);
    const std::string& name = args.str(1);
    if (args.given(2)) {
        std::string selector = args.str(2);
        std::erase_if(selector, [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
        if (!inst->isA("GuiBase2d") && !propertyNamed(*inst, name))
            raiseError(L, "GetStyled(): No such property named `" + name + "`");
        if (!inst->isA("GuiBase2d"))
            raiseError(L, std::string("GetStyled(): Selectors are not supported on class ") + inst->cls->name);
        const auto part = inst->styled && selector.starts_with("::") ? inst->styled->parts.find(selector.substr(2)) : std::map<std::string, InstanceRef>::iterator();
        if (!inst->styled || !selector.starts_with("::") || part == inst->styled->parts.end())
            raiseError(L, "GetStyled: Instance has no active styles, cannot resolve selector '" + args.str(2) + "'");
        inst = part->second;
    }
    const api::Member* member = propertyNamed(*inst, name);
    if (!member || !isScriptable(L, *inst, *member))
        raiseError(L, "GetStyled(): No such property named `" + name + "`");
    const Variant* styled = styledValue(*inst, member->name);
    dt::push(L, styled ? *styled : readProperty(inst, member->name));
    return 1;
}

int getStyledPropertyChangedSignal(lua_State* L) {
    Args args(L);
    InstanceRef inst = self(L);
    const api::Member* member = propertyNamed(*inst, args.str(1));
    if (!member || !isScriptable(L, *inst, *member))
        raiseError(L, args.str(1) + " is not a valid property name.");
    SignalRef signal = instanceSignal(inst, std::string("Styled:") + member->name);
    signal->shown = std::string(member->name) + "Changed";
    pushSignal(L, signal);
    return 1;
}

void stylesHook(lua_State* L, const InstanceRef&, const Variant&) { stylesTouched(L); }

void ruleWritten(lua_State* L, const InstanceRef& rule) {
    stylesTouched(L);
    if (Applied* applied = anyLink.load(std::memory_order_relaxed) ? appliedIn(envOf(L)) : nullptr; applied && applied->queued != Applied::No)
        applied->written.insert(rule->id);
}

int applyLater(lua_State* L) {
    if (Applied* applied = appliedIn(envOf(L)); applied && applied->queued == Applied::Later)
        deferCall(envOf(L), applyStyles, 0);
    return 0;
}

// by Prostone
void queueStyles(lua_State* L, bool later) {
    if (!anyLink.load(std::memory_order_relaxed))
        return;
    Env& env = envOf(L);
    Applied* applied = appliedIn(env);
    if (!applied || applied->queued == Applied::Soon || (later && applied->queued == Applied::Later) || (applied->links.empty() && applied->objects.empty()))
        return;
    applied->queued = later ? Applied::Later : Applied::Soon;
    deferCall(env, later ? applyLater : applyStyles, 0);
}

void meetLink(Env& env, const InstanceRef& styleLink) {
    Applied* applied = appliedIn(env);
    if (!applied)
        return;
    anyLink = true;
    if (std::none_of(applied->links.begin(), applied->links.end(), [&](const std::weak_ptr<Instance>& l) { return l.lock() == styleLink; }))
        applied->links.push_back(styleLink);
}

void linkChanged(lua_State* L, const InstanceRef& linked, const Variant&) {
    meetLink(envOf(L), linked);
    stylesTouched(L);
}

int queryDescendantsMethod(lua_State* L) {
    size_t size = 0;
    const char* text = luaL_checklstring(L, 2, &size);
    pushInstances(L, queryDescendants(L, self(L), std::string(text, size)));
    return 1;
}

}

std::vector<InstanceRef> queryDescendants(lua_State* L, const InstanceRef& root, std::string_view text) {
    std::vector<selector::Complex> list;
    std::string error;
    try {
        list = selector::parse(text, {});
    } catch (const selector::Error& e) {
        error = e.message;
    }
    if (!error.empty())
        raiseError(L, error);
    std::vector<InstanceRef> all, out;
    if (!list.empty())
        root->collectDescendants(all);
    std::erase_if(all, [&](const InstanceRef& d) { return !isVisible(L, *d); });
    for (const selector::Complex& selector : list)
        for (const InstanceRef& inst : all)
            if (selector::matches(L, selector, inst, root))
                out.push_back(inst);
    return out;
}

// made by Prostone - leakd.fr
const Variant* styledValue(const Instance& inst, std::string_view name) {
    if (!inst.styled)
        return nullptr;
    const auto given = inst.styled->values.find(name);
    if (given == inst.styled->values.end())
        return nullptr;
    const Variant *own = heldProperty(inst, name), *fresh = defaultProperty(inst, name);
    return own && fresh && own != fresh && dt::repr(*own) != dt::repr(*fresh) ? nullptr : &given->second;
}

void stylesTouched(lua_State* L) { queueStyles(L, false); }

void styleLinksMoved(lua_State* L, const std::vector<InstanceRef>& subtree) {
    bool styles = false;
    for (const InstanceRef& inst : subtree) {
        if (inst->isA("StyleLink"))
            meetLink(envOf(L), inst);
        styles = styles || inst->cls->name == std::string_view("StyleLink") || inst->isA("StyleBase") || inst->isA("StyleDerive") || inst->isA("StyleQuery");
    }
    queueStyles(L, !styles);
}

void openStyles() {
    for (const char* cls : {"StyleRule", "StyleQuery"})
        registerStateCopy(cls, copyData);
    registerMethod("StyleBase", "GetStyleRules", getStyleRules);
    registerMethod("StyleBase", "InsertStyleRule", insertStyleRule);
    registerMethod("StyleBase", "SetStyleRules", setStyleRules);
    registerMethod("StyleSheet", "GetDerives", getDerives);
    registerMethod("StyleSheet", "SetDerives", setDerives);
    registerMethod("StyleRule", "GetProperties", getProperties);
    registerMethod("StyleRule", "GetProperty", getPropertyMethod);
    registerMethod("StyleRule", "SetProperty", setPropertyMethod, nullptr, false);
    registerMethod("StyleRule", "SetProperties", setProperties);
    registerMethod("StyleRule", "GetPropertyTransitions", getPropertyTransitions);
    registerMethod("StyleRule", "GetDefaultPropertyTransition", getDefaultPropertyTransition);
    registerMethod("StyleRule", "SetPropertyTransition", setPropertyTransition, nullptr, false);
    registerMethod("StyleRule", "SetDefaultPropertyTransition", setDefaultPropertyTransition);
    registerMethod("StyleRule", "SetPropertyTransitions", setPropertyTransitions);
    registerMethod("StyleQuery", "GetCondition", getCondition);
    registerMethod("StyleQuery", "GetConditions", getConditions);
    registerMethod("StyleQuery", "SetCondition", setCondition, nullptr, false);
    registerMethod("StyleQuery", "SetConditions", setConditions);
    registerProperty("StyleQuery", "IsActive", getIsActive, nullptr);
    registerPropertyHook("StyleLink", "StyleSheet", linkChanged);
    for (const auto& [cls, property] : {std::pair<const char*, const char*>{"StyleRule", "*"}, {"StyleDerive", "*"}, {"StyleQuery", "*"},
             {"GuiObject", "GuiState"}, {"GuiBase2d", "Name"}})
        registerPropertyHook(cls, property, stylesHook);
    registerMethod("Instance", "GetStyled", getStyled);
    registerMethod("Instance", "GetStyledPropertyChangedSignal", getStyledPropertyChangedSignal);
    registerMethod("Instance", "QueryDescendants", queryDescendantsMethod);
}

// LeakD Env Logger
}
