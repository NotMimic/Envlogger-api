// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/account.h"

#include <algorithm>
#include <cmath>

namespace rbx::services {

std::mt19937_64 simulated(Env& env, std::string_view key) {
    uint64_t hash = 0xcbf29ce484222325ull;
    auto mix = [&](const void* data, size_t size) {
        for (size_t i = 0; i < size; ++i)
            hash = (hash ^ static_cast<const unsigned char*>(data)[i]) * 0x100000001b3ull;
    };
    uint64_t seed = env.config.randomSeed;
    int64_t user = env.config.player.userId;
    mix(&seed, sizeof seed);
    mix(&user, sizeof user);
    mix(key.data(), key.size());
    return std::mt19937_64(hash);
}

const json::Value* accountValue(Env& env, std::string_view key) {
    return env.config.account ? env.config.account->find(key) : nullptr;
}

double accountNumber(Env& env, std::string_view key, double fallback) {
    const json::Value* v = accountValue(env, key);
    return v && v->type == json::Value::Type::Number ? v->number : fallback;
}

bool accountFlag(Env& env, std::string_view key, bool fallback) {
    const json::Value* v = accountValue(env, key);
    return v && v->type == json::Value::Type::Bool ? v->boolean : fallback;
}

bool accountHas(Env& env, std::string_view key, double id) {
    if (const json::Value* v = accountValue(env, key))
        for (const json::Value& item : v->array)
            if (item.type == json::Value::Type::Number && item.number == id)
                return true;
    return false;
}

void setField(lua_State* L, const char* name, double value) {
    lua_pushnumber(L, value);
    lua_setfield(L, -2, name);
}
void setField(lua_State* L, const char* name, const std::string& value) {
    lua_pushlstring(L, value.data(), value.size());
    lua_setfield(L, -2, name);
}
void setFlag(lua_State* L, const char* name, bool value) {
    lua_pushboolean(L, value);
    lua_setfield(L, -2, name);
}

// by Prostone
double userArgument(lua_State* L, int idx) {
    double id = checkNumber(L, idx, "User");
    return std::isfinite(id) ? std::trunc(std::clamp(id, -1e18, 1e18)) : 0;
}

namespace {

constexpr double kRequestTime = 0.12;

const char* const kFirst[] = {"Shadow", "Blox", "Ninja", "Pixel", "Turbo", "Luna", "Frost", "Comet", "Echo", "Nova",
    "Rocket", "Maple", "Viper", "Sunny", "Cosmo", "Pebble", "Falcon", "Mango", "Onyx", "Zippy"};
const char* const kLast[] = {"Gamer", "Wolf", "King", "Star", "Builder", "Fox", "Panda", "Rider", "Craft", "Master",
    "Bee", "Knight", "Pro", "Dash", "Kitty", "Storm"};

struct Friend {
    double id = 0;
    std::string name, display;
};

std::vector<Friend> friendsOf(Env& env, double userId) {
    std::mt19937_64 random = simulated(env, "friends:" + std::to_string((long long)userId));
    int count = 8;
    if (userId == double(env.config.player.userId))
        count = int(std::clamp(accountNumber(env, "friends", count), 0.0, 1000.0));
    std::vector<Friend> out;
    for (int i = 0; i < count; ++i) {
        std::string first = kFirst[random() % std::size(kFirst)], last = kLast[random() % std::size(kLast)];
        Friend f;
        f.id = double(100'000'000 + random() % 4'000'000'000ull);
        f.name = first + last + std::to_string(random() % 1000);
        f.display = random() % 2 ? first + " " + last : first;
        out.push_back(std::move(f));
    }
    return out;
}

InstanceRef playerById(Env& env, double id) {
    if (InstanceRef players = getService(env, "Players"))
        for (const InstanceRef& child : players->children)
            if (child->isA("Player") && number(*child, "UserId") == id)
                return child;
    return nullptr;
}

}

// made by Prostone - leakd.fr
std::string userName(Env& env, double id) {
    const PlayerConfig& me = env.config.player;
    if (id == double(me.userId))
        return me.name;
    if (InstanceRef player = playerById(env, id))
        return player->name;
    for (const Friend& f : friendsOf(env, double(me.userId)))
        if (f.id == id)
            return f.name;
    if (const std::string known = knownName(env, id); !known.empty())
        return known;
    return id == 1 ? "Roblox" : "User" + std::to_string((long long)id);
}

std::string displayName(Env& env, double id) {
    const PlayerConfig& me = env.config.player;
    if (id == double(me.userId))
        return me.displayName;
    if (InstanceRef player = playerById(env, id))
        return text(*player, "DisplayName");
    for (const Friend& f : friendsOf(env, double(me.userId)))
        if (f.id == id)
            return f.display;
    return userName(env, id);
}

std::vector<Group> groupsOf(Env& env, double userId) {
    std::vector<Group> out;
    if (userId != double(env.config.player.userId))
        return out;
    if (const json::Value* list = accountValue(env, "groups"))
        for (const json::Value& item : list->array) {
            auto get = [&](const char* name) { return item.find(name); };
            const json::Value* id = get("id");
            if (!id || id->type != json::Value::Type::Number || out.size() >= 200)
                continue;
            Group g{id->number, "Group", "Member", 1};
            if (const json::Value* v = get("name"); v && v->type == json::Value::Type::String)
                g.name = v->string;
            if (const json::Value* v = get("role"); v && v->type == json::Value::Type::String)
                g.role = v->string;
            if (const json::Value* v = get("rank"); v && v->type == json::Value::Type::Number)
                g.rank = int(std::clamp(v->number, 0.0, 255.0));
            out.push_back(std::move(g));
        }
    return out;
}

// LeakD Env Logger
namespace {

struct PagesData {
    int ref = LUA_NOREF;
    int count = 0, current = 0;
};

int getCurrentPage(lua_State* L) {
    const PagesData& data = stateOf<PagesData>(self(L));
    lua_newtable(L);
    if (data.ref == LUA_NOREF)
        return 1;
    int out = lua_gettop(L);
    lua_getref(L, data.ref);
    lua_rawgeti(L, -1, data.current + 1);
    if (lua_istable(L, -1))
        for (int i = 1, n = lua_objlen(L, -1); i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            lua_rawseti(L, out, i);
        }
    lua_settop(L, out);
    return 1;
}

int advanceToNextPage(lua_State* L) {
    PagesData& data = stateOf<PagesData>(self(L));
    if (data.current + 1 >= data.count)
        raiseError(L, "No pages to advance to");
    ++data.current;
    return yieldWith(L, kRequestTime, 0);
}

}

void pushPages(lua_State* L, const char* className) {
    InstanceRef pages = make(envOf(L), nullptr, className);
    if (!pages)
        raiseError(L, "not enough memory");
    PagesData& data = stateOf<PagesData>(pages);
    ownTable(L, -1);
    data.count = std::max(1, int(lua_objlen(L, -1)));
    data.ref = lua_ref(L, -1);
    lua_pop(L, 1);
    pushInstance(L, pages);
}

// by LeakD
namespace {

int getFriends(lua_State* L) {
    double id = userArgument(L, 2);
    Env& env = envOf(L);
    std::vector<Friend> friends = friendsOf(env, id);
    constexpr size_t kPage = 200;
    lua_newtable(L);
    for (size_t i = 0, page = 1; i < friends.size() || page == 1; ++page) {
        lua_newtable(L);
        for (int n = 1; n <= int(kPage) && i < friends.size(); ++n, ++i) {
            const Friend& f = friends[i];
            lua_createtable(L, 0, 6);
            setField(L, "Id", f.id);
            setField(L, "Username", f.name);
            setField(L, "DisplayName", f.display);
            setFlag(L, "IsOnline", false);
            setFlag(L, "AvatarFinal", true);
            setField(L, "AvatarUri", std::string());
            lua_rawseti(L, -2, n);
        }
        lua_rawseti(L, -2, int(page));
    }
    pushPages(L, "FriendPages");
    return yieldWith(L, kRequestTime, 1);
}

char kBrickColorNew;

Color3 skinOf(Env& env, double id) {
    static const Color3 kSkins[] = {{0.9098f, 0.7255f, 0.5843f}, {0.8000f, 0.5569f, 0.4118f}, {0.6863f, 0.5804f, 0.5137f},
        {0.9176f, 0.7216f, 0.5725f}, {0.4863f, 0.3608f, 0.2745f}, {0.9961f, 0.8588f, 0.6941f}};
    std::mt19937_64 random = simulated(env, "skin:" + std::to_string((long long)id));
    return kSkins[random() % std::size(kSkins)];
}

InstanceRef descriptionOf(lua_State* L, double id) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + (64u << 10) > env.memoryLimit)
        raiseError(L, "not enough memory");
    InstanceRef description = make(env, nullptr, "HumanoidDescription");
    if (!description)
        raiseError(L, "not enough memory");
    Color3 skin = skinOf(env, id);
    for (const char* part : {"HeadColor", "LeftArmColor", "RightArmColor", "LeftLegColor", "RightLegColor", "TorsoColor"})
        setProperty(L, description, part, skin);
    return description;
}

// Discord: prostone_hel - leakd.fr
InstanceRef modelOf(lua_State* L, double id) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + (1u << 20) > env.memoryLimit)
        raiseError(L, "not enough memory");
    InstanceRef model = buildDescriptionRig(env, true);
    InstanceRef humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
    if (!humanoid)
        raiseError(L, "not enough memory");
    setParent(nullptr, descriptionOf(L, id), humanoid);
    model->name = userName(env, id);
    return model;
}

int descriptionFromUserId(lua_State* L) {
    pushInstance(L, descriptionOf(L, userArgument(L, 2)));
    return yieldWith(L, kRequestTime, 1);
}

int descriptionFromOutfitId(lua_State* L) {
    pushInstance(L, descriptionOf(L, checkNumber(L, 2, "int64")));
    return yieldWith(L, kRequestTime, 1);
}

int modelFromUserId(lua_State* L) {
    pushInstance(L, modelOf(L, userArgument(L, 2)));
    return yieldWith(L, kRequestTime, 1);
}

int characterAppearance(lua_State* L) {
    double id = userArgument(L, 2);
    Env& env = envOf(L);
    InstanceRef model = make(env, nullptr, "Model", "CharacterAppearance");
    InstanceRef colors = model ? make(env, model, "BodyColors", "Body Colors") : nullptr;
    if (!colors)
        raiseError(L, "not enough memory");
    Color3 skin = skinOf(env, id);
    for (const char* part : {"HeadColor3", "LeftArmColor3", "RightArmColor3", "LeftLegColor3", "RightLegColor3", "TorsoColor3"})
        setProperty(L, colors, part, skin);
    pushInstance(L, model);
    return yieldWith(L, kRequestTime, 1);
}

int characterAppearanceInfo(lua_State* L) {
    double id = userArgument(L, 2);
    Env& env = envOf(L);
    std::mt19937_64 random = simulated(env, "appearance:" + std::to_string((long long)id));
    lua_createtable(L, 0, 8);

// by LeakD - leakd.fr
    lua_newtable(L);
    static const std::pair<int, const char*> kTypes[] = {{8, "Hat"}, {41, "HairAccessory"}, {11, "Shirt"}, {12, "Pants"}};
    int n = 0;
    for (const auto& [type, name] : kTypes) {
        lua_createtable(L, 0, 3);
        setField(L, "id", double(100'000'000 + random() % 900'000'000));
        setField(L, "name", std::string(name));
        lua_createtable(L, 0, 2);
        setField(L, "id", double(type));
        setField(L, "name", std::string(name));
        lua_setfield(L, -2, "assetType");
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "assets");

    char hex[8];
    Color3 skin = skinOf(env, id);
    std::snprintf(hex, sizeof hex, "%02X%02X%02X", int(skin.r * 255 + 0.5f), int(skin.g * 255 + 0.5f), int(skin.b * 255 + 0.5f));
    lua_createtable(L, 0, 6);
    for (const char* part : {"headColor3", "leftArmColor3", "leftLegColor3", "rightArmColor3", "rightLegColor3", "torsoColor3"})
        setField(L, part, std::string(hex));
    lua_setfield(L, -2, "bodyColor3s");

    pushKept(L, &kBrickColorNew);
    dt::push(L, skin);
    lua_call(L, 1, 1);
    std::optional<Variant> nearest = dt::toVariant(L, -1);
    lua_pop(L, 1);
    const BrickColor* brick = nearest ? std::get_if<BrickColor>(&*nearest) : nullptr;
    lua_createtable(L, 0, 6);
    for (const char* part : {"headColorId", "leftArmColorId", "leftLegColorId", "rightArmColorId", "rightLegColorId", "torsoColorId"})
        setField(L, part, double(brick ? brick->number : BrickColor{}.number));
    lua_setfield(L, -2, "bodyColors");

    lua_createtable(L, 0, 6);
    for (const auto& [name, value] : {std::pair<const char*, double>{"bodyType", 0}, {"depth", 1}, {"head", 1}, {"height", 1},
             {"proportion", 0}, {"width", 1}})
        setField(L, name, value);
    lua_setfield(L, -2, "scales");

    setFlag(L, "defaultPantsApplied", false);
    setFlag(L, "defaultShirtApplied", false);
    lua_newtable(L);
    lua_setfield(L, -2, "emotes");
    setField(L, "playerAvatarType", std::string("R15"));
    return yieldWith(L, kRequestTime, 1);
}

// leakd.fr
int isInGroup(lua_State* L) {
    double group = checkNumber(L, 2, "int64");
    std::vector<Group> groups = groupsOf(envOf(L), number(*self(L), "UserId"));
    lua_pushboolean(L, std::any_of(groups.begin(), groups.end(), [&](const Group& g) { return g.id == group; }));
    return yieldWith(L, kRequestTime, 1);
}

int rankInGroup(lua_State* L) {
    double group = checkNumber(L, 2, "int64");
    int rank = 0;
    for (const Group& g : groupsOf(envOf(L), number(*self(L), "UserId")))
        if (g.id == group)
            rank = g.rank;
    lua_pushnumber(L, rank);
    return yieldWith(L, kRequestTime, 1);
}

int roleInGroup(lua_State* L) {
    double group = checkNumber(L, 2, "int64");
    std::string role = "Guest";
    for (const Group& g : groupsOf(envOf(L), number(*self(L), "UserId")))
        if (g.id == group)
            role = g.role;
    lua_pushlstring(L, role.data(), role.size());
    return yieldWith(L, kRequestTime, 1);
}

int isFriendsWith(lua_State* L) {
    double other = checkNumber(L, 2, "int64");
    std::vector<Friend> friends = friendsOf(envOf(L), number(*self(L), "UserId"));
    lua_pushboolean(L, std::any_of(friends.begin(), friends.end(), [&](const Friend& f) { return f.id == other; }));
    return yieldWith(L, kRequestTime, 1);
}

int isBestFriend(lua_State* L) {
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}

int friendsOnline(lua_State* L) {
    double limit = optNumber(L, 2, 200, "int");
    Env& env = envOf(L);
    std::vector<Friend> friends = friendsOf(env, number(*self(L), "UserId"));
    double online = std::clamp(std::min(accountNumber(env, "friendsOnline", 0), limit), 0.0, double(friends.size()));
    lua_newtable(L);
    for (int i = 0; i < int(online); ++i) {
        const Friend& f = friends[size_t(i)];
        lua_createtable(L, 0, 6);
        setField(L, "VisitorId", f.id);
        setField(L, "UserName", f.name);
        setField(L, "DisplayName", f.display);
        setFlag(L, "IsOnline", true);
        setField(L, "LastLocation", std::string("Website"));
        setField(L, "LocationType", 0.0);
        lua_rawseti(L, -2, i + 1);
    }
    return yieldWith(L, kRequestTime, 1);
}

// by Prostone
int friendsWhoPlayed(lua_State* L) {
    lua_newtable(L);
    int count = 0;
    for (const Friend& f : friendsOf(envOf(L), number(*self(L), "UserId"))) {
        if (count == 2)
            break;
        lua_pushnumber(L, f.id);
        lua_rawseti(L, -2, ++count);
    }
    return yieldWith(L, kRequestTime, 1);
}

int userInfos(lua_State* L) {
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    Env& env = envOf(L);
    int n = std::min(lua_objlen(L, 2), 200);
    lua_createtable(L, n, 0);
    int out = lua_gettop(L), found = 0;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        double id = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : 0;
        lua_pop(L, 1);
        if (!(id > 0 && id < 1e16))
            continue;
        lua_createtable(L, 0, 4);
        setField(L, "Id", std::trunc(id));
        setField(L, "Username", userName(env, std::trunc(id)));
        setField(L, "DisplayName", displayName(env, std::trunc(id)));
        setFlag(L, "HasVerifiedBadge", id == 1 && env.config.player.userId != 1);
        lua_rawseti(L, out, ++found);
    }
    return yieldWith(L, kRequestTime, 1);
}

int getGroups(lua_State* L) {
    double user = checkNumber(L, 2, "int64");
    std::vector<Group> groups = groupsOf(envOf(L), user);
    lua_createtable(L, int(groups.size()), 0);
    int i = 0;
    for (const Group& g : groups) {
        lua_createtable(L, 0, 8);
        setField(L, "Id", g.id);
        setField(L, "Name", g.name);
        setField(L, "EmblemUrl", std::string());
        setField(L, "EmblemId", 0.0);
        setField(L, "Rank", double(g.rank));
        setField(L, "Role", g.role);
        setFlag(L, "IsPrimary", i == 0);
        setFlag(L, "IsInClan", false);
        lua_rawseti(L, -2, ++i);
    }
    return yieldWith(L, kRequestTime, 1);
}

// made by Prostone - leakd.fr
int getGroupInfo(lua_State* L) {
    double id = checkNumber(L, 2, "int64");
    Env& env = envOf(L);
    std::string name = "Group";
    std::map<int, std::string> roles = {{1, "Member"}, {254, "Admin"}, {255, "Owner"}};
    bool own = false;
    for (const Group& g : groupsOf(env, double(env.config.player.userId)))
        if (g.id == id) {
            name = g.name;
            roles[g.rank] = g.role;
            own = g.rank == 255;
        }
    std::mt19937_64 random = simulated(env, "group:" + std::to_string((long long)std::clamp(id, -1e18, 1e18)));
    const double other = double(100'000'000 + random() % 4'000'000'000ull), owner = own ? double(env.config.player.userId) : other;
    lua_createtable(L, 0, 6);
    setField(L, "Id", id);
    setField(L, "Name", name);
    setField(L, "Description", std::string());
    setField(L, "EmblemUrl", std::string());
    lua_createtable(L, 0, 2);
    setField(L, "Id", owner);
    setField(L, "Name", userName(env, owner));
    lua_setfield(L, -2, "Owner");
    lua_newtable(L);
    int i = 0;
    for (const auto& [rank, role] : roles) {
        lua_createtable(L, 0, 2);
        setField(L, "Name", role);
        setField(L, "Rank", double(rank));
        lua_rawseti(L, -2, ++i);
    }
    lua_setfield(L, -2, "Roles");
    return yieldWith(L, kRequestTime, 1);
}

int groupList(lua_State* L) {
    checkNumber(L, 2, "int64");
    lua_createtable(L, 1, 0);
    lua_newtable(L);
    lua_rawseti(L, -2, 1);
    pushPages(L, "StandardPages");
    return yieldWith(L, kRequestTime, 1);
}

int rolesInGroup(lua_State* L) {
    double user = userArgument(L, 2), group = checkNumber(L, 3, "int64");
    Env& env = envOf(L);
    std::vector<Group> groups = groupsOf(env, user);
    auto member = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.id == group; });
    lua_createtable(L, 0, 2);
    setFlag(L, "IsMember", member != groups.end());
    lua_newtable(L);
    if (member != groups.end()) {
        std::mt19937_64 random = simulated(env, "role:" + std::to_string((long long)member->id) + ":" + member->role);
        lua_createtable(L, 0, 3);
        setField(L, "Id", double(1'000'000 + random() % 900'000'000));
        setField(L, "Name", member->role);
        setField(L, "Rank", double(member->rank));
        lua_rawseti(L, -2, 1);
    }
    lua_setfield(L, -2, "Roles");
    return yieldWith(L, kRequestTime, 1);
}

// LeakD Env Logger
int promptJoinGroup(lua_State* L) {
    checkNumber(L, 2, "int64");
    dt::push(L, enumValue("GroupMembershipStatus", "None"));
    return yieldWith(L, kRequestTime, 1);
}

bool hasBadge(Env& env, double user, double badge) {
    return user == double(env.config.player.userId) && accountHas(env, "badges", badge);
}

int userHasBadge(lua_State* L) {
    double user = userArgument(L, 2), badge = checkNumber(L, 3, "int64");
    lua_pushboolean(L, hasBadge(envOf(L), user, badge));
    return yieldWith(L, kRequestTime, 1);
}

int checkUserBadges(lua_State* L) {
    double user = userArgument(L, 2);
    if (!lua_istable(L, 3))
        castError(L, 3, "Array");
    Env& env = envOf(L);
    int n = std::min(lua_objlen(L, 3), 100);
    lua_newtable(L);
    int out = lua_gettop(L), found = 0;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 3, i);
        if (lua_type(L, -1) == LUA_TNUMBER && hasBadge(env, user, lua_tonumber(L, -1)))
            lua_rawseti(L, out, ++found);
        else
            lua_pop(L, 1);
    }
    return yieldWith(L, kRequestTime, 1);
}

int userBadges(lua_State* L) {
    double user = userArgument(L, 2);
    if (!lua_istable(L, 3))
        castError(L, 3, "Array");
    Env& env = envOf(L);
    int n = std::min(lua_objlen(L, 3), 100);
    lua_newtable(L);
    int out = lua_gettop(L), found = 0;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 3, i);
        double badge = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : 0;
        lua_pop(L, 1);
        if (badge == 0 || !hasBadge(env, user, badge))
            continue;
        std::mt19937_64 random = simulated(env, "awarded:" + std::to_string((long long)badge));
        lua_createtable(L, 0, 2);
        setField(L, "BadgeId", badge);
        dt::push(L, DateTime{1'600'000'000'000 + int64_t(random() % 150'000'000'000ull)});
        lua_setfield(L, -2, "AwardedDate");
        lua_rawseti(L, out, ++found);
    }
    return yieldWith(L, kRequestTime, 1);
}

// by LeakD
int badgeInfo(lua_State* L) {
    double id = checkNumber(L, 2, "int64");
    std::mt19937_64 random = simulated(envOf(L), "badge:" + std::to_string((long long)std::clamp(id, -1e18, 1e18)));
    lua_createtable(L, 0, 7);
    setField(L, "Name", std::string("Badge"));
    setField(L, "Description", std::string());
    setField(L, "IconImageId", double(100'000'000 + random() % 900'000'000));
    setFlag(L, "IsEnabled", true);
    double awarded = double(1000 + random() % 1'000'000);
    setField(L, "AwardCount", awarded);
    setField(L, "PastDayAwardCount", std::floor(awarded / 500));
    setField(L, "Rarity", double(1 + random() % 999) / 1000);
    return yieldWith(L, kRequestTime, 1);
}

int awardBadge(lua_State* L) {
    userArgument(L, 2);
    checkNumber(L, 3, "int64");
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}

int badgeDisabled(lua_State* L) {
    checkNumber(L, 2, "int64");
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}

int badgeLegal(lua_State* L) {
    checkNumber(L, 2, "int64");
    lua_pushboolean(L, true);
    return yieldWith(L, kRequestTime, 1);
}

int getPolicyInfo(lua_State* L) {
    const InstanceRef player = checkObject(L, 2);
    if (!player->isA("Player"))
        raiseError(L, "Instance was not a player");
    if (player != localPlayer(envOf(L)))
        raiseError(L, "This method cannot be called on the client for a non-local player");
    const json::Value* policy = accountValue(envOf(L), "policy");
    lua_createtable(L, 0, 12);
    for (const auto& [name, fallback] : {std::pair<const char*, bool>{"AreAdsAllowed", true},
             {"ArePaidRandomItemsRestricted", false}, {"IsContentSharingAllowed", true}, {"IsEligibleToPurchaseCommerceProduct", true},
             {"IsEligibleToPurchaseSubscription", true}, {"IsEndlessContentAutoplayAllowed", true}, {"IsEndlessContentLoadAllowed", true},
             {"IsPaidItemTradingAllowed", true}, {"IsPhotoToAvatarAllowed", true}, {"IsSubjectToChinaPolicies", false}}) {
        const json::Value* given = policy ? policy->find(name) : nullptr;
        setFlag(L, name, given && given->type == json::Value::Type::Bool ? given->boolean : fallback);
    }
    lua_newtable(L);
    lua_setfield(L, -2, "AllowedExternalLinkReferences");
    return yieldWith(L, kRequestTime, 1);
}

// Discord: prostone_hel - leakd.fr
int canViewBrandProject(lua_State* L) { serverOnly(L); }

}

void openAccount(Env& env) {
    keepConstructor(env, &kBrickColorNew, "BrickColor", "new");

    registerMethod("Pages", "GetCurrentPage", getCurrentPage);
    registerMethod("Pages", "AdvanceToNextPageAsync", advanceToNextPage, finishYield);
    registerProperty(
        "Pages", "IsFinished",
        [](lua_State* L, const InstanceRef& s) {
            const PagesData& data = stateOf<PagesData>(s);
            lua_pushboolean(L, data.current + 1 >= data.count);
        },
        nullptr);

    registerMethod("Players", "GetFriendsAsync", getFriends, finishYield);
    registerMethod("Players", "GetCharacterAppearanceAsync", characterAppearance, finishYield);
    registerMethod("Players", "GetCharacterAppearanceInfoAsync", characterAppearanceInfo, finishYield);
    registerMethod("Players", "GetHumanoidDescriptionFromUserIdAsync", descriptionFromUserId, finishYield);
    registerMethod("Players", "GetHumanoidDescriptionFromOutfitIdAsync", descriptionFromOutfitId, finishYield);
    registerMethod("Players", "CreateHumanoidModelFromUserIdAsync", modelFromUserId, finishYield);

    registerMethod("Player", "IsInGroupAsync", isInGroup, finishYield);
    registerMethod("Player", "GetRankInGroupAsync", rankInGroup, finishYield);
    registerMethod("Player", "GetRoleInGroupAsync", roleInGroup, finishYield);
    registerMethod("Player", "IsFriendsWithAsync", isFriendsWith, finishYield);
    registerMethod("Player", "isFriendsWith", isFriendsWith, finishYield);
    registerMethod("Player", "IsBestFriendsWith", isBestFriend, finishYield);
    registerMethod("Player", "GetFriendsOnlineAsync", friendsOnline, finishYield);
    registerMethod("Player", "GetFriendsWhoPlayedAsync", friendsWhoPlayed, finishYield);

    registerMethod("UserService", "GetUserInfosByUserIdsAsync", userInfos, finishYield);

    registerMethod("GroupService", "GetGroupsAsync", getGroups, finishYield);
    registerMethod("GroupService", "GetGroupInfoAsync", getGroupInfo, finishYield);
    registerMethod("GroupService", "GetAlliesAsync", groupList, finishYield);
    registerMethod("GroupService", "GetEnemiesAsync", groupList, finishYield);
    registerMethod("GroupService", "GetRolesInGroupAsync", rolesInGroup, finishYield);
    registerMethod("GroupService", "PromptJoinAsync", promptJoinGroup, finishYield);

    registerMethod("BadgeService", "UserHasBadgeAsync", userHasBadge, finishYield);
    registerMethod("BadgeService", "UserHasBadge", userHasBadge, finishYield);
    registerMethod("BadgeService", "CheckUserBadgesAsync", checkUserBadges, finishYield);
    registerMethod("BadgeService", "GetUserBadgesAsync", userBadges, finishYield);
    registerMethod("BadgeService", "GetBadgeInfoAsync", badgeInfo, finishYield);
    registerMethod("BadgeService", "AwardBadgeAsync", awardBadge, finishYield);
    registerMethod("BadgeService", "AwardBadge", awardBadge, finishYield);
    registerMethod("BadgeService", "IsDisabled", badgeDisabled, finishYield);
    registerMethod("BadgeService", "IsLegal", badgeLegal, finishYield);

// by LeakD - leakd.fr
    registerMethod("PolicyService", "GetPolicyInfoForPlayerAsync", getPolicyInfo, finishYield);
    registerMethod("PolicyService", "CanViewBrandProjectAsync", canViewBrandProject);
}

}
