// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/selector.h"

#include "datatypes/internal.h"
#include "engine/services/media.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace rbx::services::selector {
namespace {

constexpr int kMaxDepth = 32;
constexpr size_t kMaxFilters = 4096;

class Parser {
public:
    Parser(std::string_view text, const Options& options) : text_(text), options_(options) {}

    std::vector<Complex> run() {
        skip();
        if (done())
            return {};
        std::vector<Complex> out = list(0);
        if (!done())
            fail(std::string("Unexpected trailing character: '") + text_[at_] + "'");
        return out;
    }

private:
    std::string_view text_;
    const Options& options_;
    size_t at_ = 0;
    size_t filters_ = 0;

    [[noreturn]] static void fail(std::string message) { throw Error{std::move(message)}; }
    bool done() const { return at_ >= text_.size(); }
    char peek(size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    void skip() {
        while (!done() && std::isspace(uint8_t(text_[at_])))
            ++at_;
    }
    bool take(char c) {
        if (done() || text_[at_] != c)
            return false;
        ++at_;
        return true;
    }
    static bool isWord(char c) { return std::isalnum(uint8_t(c)) || c == '_' || c == '-'; }
    std::string word() {
        size_t from = at_;
        while (!done() && isWord(text_[at_]))
            ++at_;
        return std::string(text_.substr(from, at_ - from));
    }
    std::string word(const char* what) {
        std::string out = word();
        if (out.empty())
            fail(std::string("Expected identifier for ") + what);
        return out;
    }

// by LeakD - leakd.fr
    std::vector<Complex> list(int depth) {
        std::vector<Complex> out;
        do
            out.push_back(complex(depth));
        while (take(','));
        return out;
    }

    bool combinator(Compound::Relation& relation) {
        skip();
        if (!take('>'))
            return false;
        relation = take('>') ? Compound::Relation::Descendant : Compound::Relation::Child;
        return true;
    }

    Complex complex(int depth) {
        skip();
        if (done())
            fail("Expected at least one combinator or a filter");
        Complex out;
        Compound::Relation relation = Compound::Relation::Descendant;
        out.relative = combinator(relation);
        do {
            Compound part;
            if (!pseudoNext())
                part = compound(depth);
            part.relation = relation;
            out.parts.push_back(std::move(part));
        } while (combinator(relation));
        if (pseudoNext()) {
            at_ += 2;
            out.pseudo = word("a pseudo-instance name");
            skip();
            if (take('#'))
                out.pseudo += "#" + word("a name");
            skip();
        }
        return out;
    }

    bool pseudoNext() {
        skip();
        return options_.styles && peek() == ':' && peek(1) == ':';
    }

// leakd.fr
    Compound compound(int depth) {
        Compound out;
        Filter filter;
        for (skip(); next(filter, depth); skip()) {
            if (++filters_ > kMaxFilters)
                fail("Selector is too long");
            out.filters.push_back(std::exchange(filter, Filter{}));
        }
        if (out.filters.empty())
            fail("Expected at least one filter");
        return out;
    }

    bool next(Filter& out, int depth) {
        if (isWord(peek())) {
            out.kind = Filter::Kind::Class;
            out.name = word();
            return true;
        }
        if (take('.')) {
            out.kind = Filter::Kind::Tag;
            out.name = word("a tag name");
            return true;
        }
        if (take('#')) {
            out.kind = Filter::Kind::Name;
            out.name = word("a name");
            return true;
        }
        if (take('[')) {
            member(out);
            return true;
        }
        if (take('@')) {
            if (!options_.styles)
                fail("StyleQuery filters are not allowed");
            out.kind = Filter::Kind::Query;
            out.name = word("a style query name");
            return true;
        }
        if (peek() == ':' && peek(1) == ':') {
            if (!options_.styles)
                fail("Pseudo-instance selectors are not allowed");
            return false;
        }
        if (take(':')) {
            pseudo(out, depth);
            return true;
        }
        return false;
    }

// by Prostone
    void member(Filter& out) {
        skip();
        const bool attribute = take('$');
        out.kind = attribute ? Filter::Kind::Attribute : Filter::Kind::Property;
        out.name = word(attribute ? "an attribute name" : "a property name");
        skip();
        if (peek() == '=' || peek() == '<' || peek() == '>') {
            out.comparison = text_[at_++];
            if (out.comparison != '=' && take('='))
                out.comparison = out.comparison == '<' ? 'l' : 'g';
            skip();
            if (take('"')) {
                size_t end = text_.find('"', at_);
                if (end == std::string_view::npos)
                    fail("Expected '\"' to complete a string literal");
                out.value = std::string(text_.substr(at_, end - at_));
                at_ = end + 1;
            } else {
                size_t from = at_;
                while (!done() && (isWord(text_[at_]) || text_[at_] == '.'))
                    ++at_;
                out.value = std::string(text_.substr(from, at_ - from));
                if (out.value.empty())
                    fail(attribute ? "Expected an attribute value" : "Expected a property value");
            }
            skip();
        } else if (!attribute) {
            fail("comparison operator expected after property name");
        }
        if (!take(']'))
            fail("Expected ']' to complete a property filter");
    }

    void pseudo(Filter& out, int depth) {
        out.name = word("a pseudo-class name");
        const bool radius = out.name == "in-radius";
        if (out.name != "not" && out.name != "has" && !radius) {
            if (!options_.styles)
                fail("Pseudo-class '" + out.name + "' filter is not supported");
            out.kind = Filter::Kind::State;
            return;
        }
        if (!take('('))
            fail("'(' expected after '" + out.name + "'");
        if (depth >= kMaxDepth)
            fail("Selector is nested too deeply");
        if (radius) {
            skip();
            size_t from = at_;
            while (!done() && (isWord(text_[at_]) || text_[at_] == '.'))
                ++at_;
            const std::string number(text_.substr(from, at_ - from));
            if (number.empty())
                fail("Expected a radius");
            char* end = nullptr;
            out.radius = std::strtod(number.c_str(), &end);
            if (*end || std::isnan(out.radius))
                fail("Invalid number '" + number + "'");
            if (out.radius < 0)
                fail("':in-radius' radius must be non-negative, got '" + number + "'");
            skip();
            if (!take(','))
                fail("':in-radius' requires a comma after the radius, e.g. :in-radius(20, .SafeZone)");
        }
        out.kind = radius ? Filter::Kind::InRadius : out.name == "not" ? Filter::Kind::Not : Filter::Kind::Has;
        out.list = list(depth + 1);
        skip();
        if (!take(')'))
            fail(std::string("Expected ')' to complete ") + (radius ? "an '" : "a '") + out.name + "' filter");
    }
};

// made by Prostone - leakd.fr
bool compare(char comparison, double a, double b) {
    switch (comparison) {
    case '<': return a < b;
    case '>': return a > b;
    case 'l': return a <= b;
    case 'g': return a >= b;
    default: return a == b;
    }
}

bool compareValue(lua_State* L, const Variant& value, const Filter& filter, const std::string& what) {
    if (const double* n = std::get_if<double>(&value)) {
        char* end = nullptr;
        double wanted = std::strtod(filter.value.c_str(), &end);
        return end != filter.value.c_str() && !*end && compare(filter.comparison, *n, wanted);
    }
    const bool* b = std::get_if<bool>(&value);
    const std::string* s = std::get_if<std::string>(&value);
    const EnumValue* e = std::get_if<EnumValue>(&value);
    if (!b && !s && !e)
        raiseError(L, what + " is not supported for comparison");
    if (filter.comparison != '=')
        raiseError(L, what + " does not support ordered comparison");
    if (b)
        return filter.value == (*b ? "true" : "false");
    return s ? *s == filter.value : e->item && filter.value == e->item->name;
}

std::string attributeType(lua_State* L, const Variant& value) {
    if (std::holds_alternative<std::string>(value))
        return "String";
    if (std::holds_alternative<bool>(value))
        return "Bool";
    dt::push(L, value);
    std::string name = dt::typeOfName(L, -1);
    lua_pop(L, 1);
    return name;
}

bool filterMatches(lua_State* L, const Filter& filter, const InstanceRef& inst, const InstanceRef& scope);

bool compoundMatches(lua_State* L, const Compound& compound, const InstanceRef& inst, const InstanceRef& scope) {
    return std::all_of(compound.filters.begin(), compound.filters.end(),
        [&](const Filter& f) { return filterMatches(L, f, inst, scope); });
}

// LeakD Env Logger
bool partsMatch(lua_State* L, const Complex& selector, size_t last, const InstanceRef& inst, const InstanceRef& scope) {
    if (envOf(L).expired() || !compoundMatches(L, selector.parts[last], inst, scope))
        return false;
    const bool child = selector.parts[last].relation == Compound::Relation::Child;
    if (last == 0)
        return !selector.relative || !child || inst->parent.lock() == scope;
    for (InstanceRef above = inst->parent.lock(); above && above != scope; above = above->parent.lock()) {
        if (partsMatch(L, selector, last - 1, above, scope))
            return true;
        if (child)
            return false;
    }
    return false;
}

std::optional<Vector3> positionOf(const Instance& inst) {
    if (inst.isA("BasePart"))
        return partCFrame(inst).position;
    return std::nullopt;
}

bool filterMatches(lua_State* L, const Filter& filter, const InstanceRef& inst, const InstanceRef& scope) {
    auto any = [&](const InstanceRef& candidate, const InstanceRef& from) {
        return std::any_of(filter.list.begin(), filter.list.end(), [&](const Complex& c) { return matches(L, c, candidate, from); });
    };
    switch (filter.kind) {
    case Filter::Kind::Class: return inst->isA(filter.name);
    case Filter::Kind::Name: return inst->name == filter.name;
    case Filter::Kind::Tag: return std::find(inst->tags.begin(), inst->tags.end(), filter.name) != inst->tags.end();
    case Filter::Kind::Attribute: {
        auto it = inst->attributes.find(filter.name);
        return it != inst->attributes.end() &&
               (!filter.comparison || compareValue(L, it->second, filter, "Attribute " + filter.name + " of type " + attributeType(L, it->second)));
    }
    case Filter::Kind::Property: {
        const api::Member* member = inst->cls->findMember(filter.name);
        if (!member || member->kind != api::MemberKind::Property || !isScriptable(L, *member) || !canAccess(L, member->read))
            return false;
        const bool object = member->type.category == api::TypeCategory::Class;
        const std::string what = "Property " + filter.name + " of type " + (object ? "RefType" : member->type.name);
        if (object)
            raiseError(L, what + " is not supported for comparison");
        return compareValue(L, readProperty(inst, member->name), filter, what);
    }
    case Filter::Kind::Not: return !any(inst, scope);
    case Filter::Kind::Has: {
        std::vector<InstanceRef> below;
        inst->collectDescendants(below);
        return std::any_of(below.begin(), below.end(), [&](const InstanceRef& d) { return any(d, inst); });
    }
    case Filter::Kind::InRadius: {
        InstanceRef world = getService(envOf(L), "Workspace");
        std::optional<Vector3> here = inst->isDescendantOf(world.get()) ? positionOf(*inst) : std::nullopt;
        if (!here)
            return false;
        std::vector<InstanceRef> all;
        scope->collectDescendants(all);
        return std::any_of(all.begin(), all.end(), [&](const InstanceRef& other) {
            std::optional<Vector3> there = other != inst ? positionOf(*other) : std::nullopt;
            return there && dt::math::magnitude(dt::math::sub(*there, *here)) <= filter.radius && any(other, scope);
        });
    }
    case Filter::Kind::State: {
        const api::Member* member = inst->cls->findMember("GuiState");
        const Variant state = member ? getProperty(*inst, member->name) : Variant();
        const EnumValue* e = std::get_if<EnumValue>(&state);
        const bool still = member && !std::get<bool>(getProperty(*inst, "Interactable"));
        return e && e->item && (filter.name == (still ? std::string_view("NonInteractable") : std::string_view(e->item->name)) || filter.name == "NonDefault" || filter.name == "Default");
    }
    case Filter::Kind::Query:
        return std::any_of(inst->children.begin(), inst->children.end(), [&](const InstanceRef& c) {
            return c->isA("StyleQuery") && c->name == filter.name && std::get<bool>(readProperty(c, "IsActive"));
        });
    }
    return false;
}

// by LeakD
}

std::vector<Complex> parse(std::string_view text, const Options& options) {
    return Parser(text, options).run();
}

Complex nested(const Complex& outer, const Complex& inner) {
    Complex out = outer;
    size_t from = 0;
    const bool names = !inner.parts.empty() && !inner.parts.front().filters.empty() && inner.parts.front().filters.front().kind == Filter::Kind::Class;
    if (!inner.relative && !names && !inner.parts.empty() && !out.parts.empty()) {
        const std::vector<Filter>& more = inner.parts[from++].filters;
        out.parts.back().filters.insert(out.parts.back().filters.end(), more.begin(), more.end());
    }
    out.parts.insert(out.parts.end(), inner.parts.begin() + from, inner.parts.end());
    if (!inner.pseudo.empty())
        out.pseudo = inner.pseudo;
    return out;
}

bool matches(lua_State* L, const Complex& selector, const InstanceRef& inst, const InstanceRef& scope) {
    return !selector.parts.empty() && partsMatch(L, selector, selector.parts.size() - 1, inst, scope);
}

}
