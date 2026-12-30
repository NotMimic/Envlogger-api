// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/suppose.h"

#include "engine/env.h"

#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

namespace rbx::suppose {
namespace {

constexpr size_t kMaxSource = 4u << 20;
constexpr size_t kMaxNamed = 200;
constexpr size_t kShown = 12;

struct Finder : Luau::AstVisitor {
    std::unordered_set<Luau::AstLocal*> places;
    std::unordered_map<Luau::AstLocal*, Luau::AstExprTable*> tables;
    std::vector<double> found;

    bool isPlace(Luau::AstExpr* e) const {
        for (int depth = 0; e && depth < 8; ++depth) {
            if (auto* name = e->as<Luau::AstExprIndexName>())
                return name->index == "PlaceId" || name->index == "GameId" || name->index == "placeId" || name->index == "gameId";
            if (auto* local = e->as<Luau::AstExprLocal>())
                return places.count(local->local) != 0;
            if (auto* group = e->as<Luau::AstExprGroup>())
                e = group->expr;
            else if (auto* call = e->as<Luau::AstExprCall>(); call && call->args.size == 1)
                e = call->args.data[0];
            else
                return false;
        }
        return false;
    }

    void add(Luau::AstExpr* e) {
        double id = 0;
        if (auto* number = e ? e->as<Luau::AstExprConstantNumber>() : nullptr)
            id = number->value;
        else if (auto* text = e ? e->as<Luau::AstExprConstantString>() : nullptr)
            id = std::strtod(std::string(text->value.data, text->value.size).c_str(), nullptr);
        if (id >= 1000 && id < 1e16 && id == std::floor(id) && found.size() < kMaxNamed && std::find(found.begin(), found.end(), id) == found.end())
            found.push_back(id);
    }

// LeakD Env Logger
    void addTable(Luau::AstExpr* e, bool values) {
        if (auto* local = e ? e->as<Luau::AstExprLocal>() : nullptr) {
            auto known = tables.find(local->local);
            if (known != tables.end())
                e = known->second;
        }
        if (auto* table = e ? e->as<Luau::AstExprTable>() : nullptr)
            for (const Luau::AstExprTable::Item& item : table->items) {
                add(item.key);
                if (values)
                    add(item.value);
            }
    }

    bool visit(Luau::AstStatLocal* s) override {
        for (size_t i = 0; i < s->vars.size && i < s->values.size; ++i) {
            if (isPlace(s->values.data[i]))
                places.insert(s->vars.data[i]);
            if (auto* table = s->values.data[i]->as<Luau::AstExprTable>())
                tables[s->vars.data[i]] = table;
        }
        return true;
    }

    bool visit(Luau::AstExprBinary* e) override {
        if (e->op == Luau::AstExprBinary::CompareEq || e->op == Luau::AstExprBinary::CompareNe) {
            if (isPlace(e->left))
                add(e->right);
            if (isPlace(e->right))
                add(e->left);
        }
        return true;
    }

    bool visit(Luau::AstExprIndexExpr* e) override {
        if (isPlace(e->index))
            addTable(e->expr, false);
        return true;
    }

    bool visit(Luau::AstExprCall* e) override {
        auto* name = e->func->as<Luau::AstExprIndexName>();
        if (name && name->index == "find" && e->args.size >= 2 && isPlace(e->args.data[1]))
            addTable(e->args.data[0], true);
        return true;
    }
};

// by LeakD
std::string idText(double id) { return std::to_string(static_cast<long long>(id)); }

}

void tellPlaces(lua_State* L, const std::string& source) {
    Env& env = envOf(L);
    if (!env.log.enabled || source.size() > kMaxSource ||
        (source.find("PlaceId") == std::string::npos && source.find("GameId") == std::string::npos))
        return;
    Recording recording(env);
    std::vector<double> named;
    try {
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        Luau::ParseResult parsed = Luau::Parser::parse(source.data(), source.size(), names, allocator);
        if (!parsed.root || !parsed.errors.empty())
            return;
        Finder finder;
        parsed.root->visit(&finder);
        named = std::move(finder.found);
    } catch (const std::exception&) {
        return;
    }
    if (named.empty())
        return;
    const double place = double(env.config.placeId), universe = double(env.config.gameId);
    const bool here = std::any_of(named.begin(), named.end(), [&](double id) { return id == place || id == universe; });
    std::string list;
    for (size_t i = 0; i < std::min(named.size(), kShown); ++i)
        list += (i ? ", " : "") + idText(named[i]);
    if (named.size() > kShown)
        list += " and " + std::to_string(named.size() - kShown) + " more";
    log::Event e;
    e.kind = log::Kind::Hint;
    e.member = "places";
    for (double id : named) {
        log::Value v;
        v.type = log::Value::Type::Number;
        v.number = id;
        v.text = idText(id);
        e.results.push_back(std::move(v));
        if (e.results.size() == 32)
            break;
    }
    e.message = "the script names places (game.PlaceId, game.GameId): " + list + ". This run is in place " + idText(place) +
                (here ? ", one of them" : ": --place-id N (--game-id N) runs it in another") + "; nothing is fetched about any of them";
    logEvent(L, std::move(e));
}

// Discord: prostone_hel - leakd.fr
}
