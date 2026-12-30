// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "datatypes/materials.h"

#include <algorithm>

namespace rbx::dt {
namespace {

constexpr const char* kFamilyRoot = "rbxasset://fonts/families/";

struct LegacyFont {
    int value;
    const char* family;
    int weight;
    int style;
};
const LegacyFont kLegacyFonts[] = {{0, "LegacyArial", 400, 0}, {1, "Arial", 400, 0}, {2, "Arial", 700, 0},
    {3, "SourceSansPro", 400, 0}, {4, "SourceSansPro", 700, 0}, {5, "SourceSansPro", 300, 0},
    {6, "SourceSansPro", 400, 1}, {7, "AccanthisADFStd", 400, 0}, {8, "Guru", 400, 0}, {9, "ComicNeueAngular", 400, 0},
    {10, "Inconsolata", 400, 0}, {11, "HighwayGothic", 400, 0}, {12, "Zekton", 400, 0}, {13, "PressStart2P", 400, 0},
    {14, "Balthazar", 400, 0}, {15, "RomanAntique", 400, 0}, {16, "SourceSansPro", 600, 0}, {17, "GothamSSm", 400, 0},
    {18, "GothamSSm", 500, 0}, {19, "GothamSSm", 700, 0}, {20, "GothamSSm", 900, 0}, {21, "AmaticSC", 400, 0},
    {22, "Bangers", 400, 0}, {23, "Creepster", 400, 0}, {24, "DenkOne", 400, 0}, {25, "Fondamento", 400, 0},
    {26, "FredokaOne", 400, 0}, {27, "GrenzeGotisch", 400, 0}, {28, "IndieFlower", 400, 0}, {29, "JosefinSans", 400, 0},
    {30, "Jura", 400, 0}, {31, "Kalam", 400, 0}, {32, "LuckiestGuy", 400, 0}, {33, "Merriweather", 400, 0},
    {34, "Michroma", 400, 0}, {35, "Nunito", 400, 0}, {36, "Oswald", 400, 0}, {37, "PatrickHand", 400, 0},
    {38, "PermanentMarker", 400, 0}, {39, "Roboto", 400, 0}, {40, "RobotoCondensed", 400, 0},
    {41, "RobotoMono", 400, 0}, {42, "Sarpanch", 400, 0}, {43, "SpecialElite", 400, 0}, {44, "TitilliumWeb", 400, 0},
    {45, "Ubuntu", 400, 0}, {46, "BuilderSans", 400, 0}, {47, "BuilderSans", 500, 0}, {48, "BuilderSans", 700, 0},
    {49, "BuilderSans", 800, 0}, {50, "Arimo", 400, 0}, {51, "Arimo", 700, 0}};

Font& font(lua_State* L) { return checkUD<Font>(L, 1, kTagFont, "Font"); }
int retFont(lua_State* L, Font f) {
    size_t bytes = f.family.size();
    pushUD(L, kTagFont, std::move(f));
    charge(L, -1, 1, bytes);
    return 1;
}

int getFamily(lua_State* L) {
    const Font& f = font(L);
    lua_pushlstring(L, f.family.data(), f.family.size());
    return 1;
}
int getWeight(lua_State* L) {
    pushEnumByValue(L, "FontWeight", font(L).weight);
    return 1;
}
int getStyle(lua_State* L) {
    pushEnumByValue(L, "FontStyle", font(L).style);
    return 1;
}
int getBold(lua_State* L) { return lua_pushboolean(L, font(L).weight >= 600), 1; }

// by Prostone
int newIndex(lua_State* L) {
    Font& f = font(L);
    std::string_view key = textKey(L, 2);
    if (key == "Family") {
        f.family = luaL_checkstring(L, 3);
        charge(L, 1, 1, f.family.size());
    } else if (key == "Weight") {
        f.weight = uint16_t(strictEnum(L, 3, "FontWeight")->value);
    } else if (key == "Style") {
        f.style = uint8_t(strictEnum(L, 3, "FontStyle")->value);
    } else if (key == "Bold") {
        luaL_checktype(L, 3, LUA_TBOOLEAN);
        bool bold = lua_toboolean(L, 3) != 0;
        if (bold && f.weight < 600)
            f.weight = 700;
        else if (!bold && f.weight >= 600)
            f.weight = 400;
    } else {
        rawError(L, std::string(key) + " is not a valid member of Font");
    }
    return 0;
}

void readWeightStyle(lua_State* L, int idx, Font& f) {
    if (!lua_isnone(L, idx))
        f.weight = uint16_t(strictEnum(L, idx, "FontWeight")->value);
    if (!lua_isnone(L, idx + 1))
        f.style = uint8_t(strictEnum(L, idx + 1, "FontStyle")->value);
}

int fontNew(lua_State* L) {
    Font f;
    f.family = luaL_checkstring(L, 1);
    readWeightStyle(L, 2, f);
    return retFont(L, std::move(f));
}
int fontFromName(lua_State* L) {
    const std::string name = luaL_checkstring(L, 1);
    Font f;
    readWeightStyle(L, 2, f);
    const auto allowed = [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    };
    if (name.empty() || !std::all_of(name.begin(), name.end(), allowed))
        rawError(L, "Name passed to Font.fromName must only contain alphanumeric characters, underscores, and hyphens.");
    f.family = kFamilyRoot + name + ".json";
    return retFont(L, std::move(f));
}
int fontFromId(lua_State* L) {
    const int64_t id = toInt64(luaL_checknumber(L, 1));
    Font f;
    readWeightStyle(L, 2, f);
    if (id <= 0)
        rawError(L, "ID passed to Font.fromId must be greater than zero.");
    f.family = "rbxassetid://" + std::to_string(id);
    return retFont(L, std::move(f));
}
int fontFromEnum(lua_State* L) {
    const api::EnumItem* item = strictEnum(L, 1, "Font");
    for (const LegacyFont& legacy : kLegacyFonts)
        if (legacy.value == item->value)
            return retFont(L, Font{kFamilyRoot + std::string(legacy.family) + ".json", uint16_t(legacy.weight),
                                  uint8_t(legacy.style)});
    luaL_error(L, "Enum.Font.%s can't be passed to Font.fromEnum", item->name);
}

// made by Prostone - leakd.fr
int fontEq(lua_State* L) {
    const Font* a = testUD<Font>(L, 1, kTagFont);
    const Font* b = testUD<Font>(L, 2, kTagFont);
    lua_pushboolean(L, a && b && a->family == b->family && a->weight == b->weight && a->style == b->style);
    return 1;
}

PhysicalProperties& physical(lua_State* L) {
    return checkUD<PhysicalProperties>(L, 1, kTagPhysicalProperties, "PhysicalProperties");
}
int getDensity(lua_State* L) { return lua_pushnumber(L, physical(L).density), 1; }
int getFriction(lua_State* L) { return lua_pushnumber(L, physical(L).friction), 1; }
int getElasticity(lua_State* L) { return lua_pushnumber(L, physical(L).elasticity), 1; }
int getFrictionWeight(lua_State* L) { return lua_pushnumber(L, physical(L).frictionWeight), 1; }
int getElasticityWeight(lua_State* L) { return lua_pushnumber(L, physical(L).elasticityWeight), 1; }
int getAcoustic(lua_State* L) { return lua_pushnumber(L, physical(L).acousticAbsorption), 1; }

int physicalNew(lua_State* L) {
    int n = lua_gettop(L);
    PhysicalProperties p;
    if (n == 1) {
        if (const EnumValue* e = testEnumItem(L, 1)) {
            if (std::string_view(e->type->name) != "Material")
                rawError(L, "PhysicalProperties.new with 1 argument expects Enum.Material inputs");
            p = materialProperties(e->item->value);
        } else {
            p = {0, 0, 0, 0, 0, 0};
        }
    } else if (n == 3 || n == 5 || n == 6) {
        auto num = [L](int i, float low, float high) { return std::clamp(float(numberOrZero(L, i)), low, high); };
        p.density = num(1, 0.0001f, 100.0f);
        p.friction = num(2, 0.0f, 2.0f);
        p.elasticity = num(3, 0.0f, 1.0f);
        p.frictionWeight = n >= 5 ? num(4, 0.0f, 100.0f) : 1.0f;
        p.elasticityWeight = n >= 5 ? num(5, 0.0f, 100.0f) : 1.0f;
        p.acousticAbsorption = n >= 6 ? num(6, 0.0f, 1.0f) : 1.0f;
    } else {
        rawError(L, "Invalid number of arguments: " + std::to_string(n) +
                        ". Four ways to call PhysicalProperties.new:\n"
                        "\t\t\t\t\t1. new(material: Material)  -- returns default properties for the given material\n"
                        "\t\t\t\t\t2. new(density: number, friction: number, elasticity: number)\n"
                        "\t\t\t\t\t3. new(density: number, friction: number, elasticity: number, frictionWeight: number, elasticityWeight: number)\n"
                        "\t\t\t\t\t4. new(density: number, friction: number, elasticity: number, frictionWeight: number, elasticityWeight: number, acousticAbsorption: number)\n");
    }
    pushUD(L, kTagPhysicalProperties, p);
    return 1;
}

// LeakD Env Logger
int physicalEq(lua_State* L) {
    const PhysicalProperties* a = testUD<PhysicalProperties>(L, 1, kTagPhysicalProperties);
    const PhysicalProperties* b = testUD<PhysicalProperties>(L, 2, kTagPhysicalProperties);
    lua_pushboolean(L, a && b && a->density == b->density && a->friction == b->friction && a->elasticity == b->elasticity &&
                           a->frictionWeight == b->frictionWeight && a->elasticityWeight == b->elasticityWeight &&
                           a->acousticAbsorption == b->acousticAbsorption);
    return 1;
}

int toStringMeta(lua_State* L) {
    std::string s;
    if (const Font* f = testUD<Font>(L, 1, kTagFont))
        s = toString(Variant(*f));
    else
        s = toString(Variant(physical(L)));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

const Member kFontProps[] = {{"Family", getFamily}, {"Weight", getWeight}, {"Style", getStyle}, {"Bold", getBold}};
const Member kPhysicalProps[] = {{"Density", getDensity}, {"Friction", getFriction}, {"Elasticity", getElasticity},
    {"FrictionWeight", getFrictionWeight}, {"ElasticityWeight", getElasticityWeight},
    {"AcousticAbsorption", getAcoustic}};

}

std::optional<Font> fontFromEnumValue(int value) {
    for (const LegacyFont& legacy : kLegacyFonts)
        if (legacy.value == value)
            return Font{kFamilyRoot + std::string(legacy.family) + ".json", uint16_t(legacy.weight), uint8_t(legacy.style)};
    return std::nullopt;
}

void openFont(lua_State* L, int env) {
    static const TypeDef fontDef{.tag = kTagFont, .name = "Font", .props = kFontProps, .eq = fontEq,
        .tostring = toStringMeta, .newindex = newIndex, .dtor = destroyUD<Font>, .quoted = true};
    static const TypeDef physicalDef{.tag = kTagPhysicalProperties, .name = "PhysicalProperties",
        .props = kPhysicalProps, .eq = physicalEq, .tostring = toStringMeta, .quoted = true};
    registerType(L, fontDef);
    registerType(L, physicalDef);

    static const Member fontLib[] = {{"new", fontNew}, {"fromEnum", fontFromEnum}, {"fromName", fontFromName},
        {"fromId", fontFromId}};
    beginLib(L, fontLib);
    endLib(L, env, "Font");
    beginLib(L, {});
    lua_pushnil(L);
    lua_pushcclosure(L, physicalNew, "new", 1);
    lua_setfield(L, -2, "new");
    endLib(L, env, "PhysicalProperties");
}

// by LeakD
}
