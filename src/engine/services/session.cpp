// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/session.h"
#include "engine/services/physics_api.h"

#include "core/json.h"
#include "engine/services/client_values.h"
#include "engine/services/common.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <set>

namespace rbx::services {

void messageComes(lua_State* L, const InstanceRef& channel, const InstanceRef& message);
std::string messageId(Env& env);
namespace {

namespace math = dt::math;

constexpr double kNever = std::numeric_limits<double>::infinity();
constexpr double kGround = 2.9980252;
constexpr float kSpawnX = 4.491562f, kSpawnZ = 2.44438f;
constexpr double kPlayerSpeed = 16, kNpcSpeed = 8;
constexpr size_t kMaxInstances = 2000, kMaxNpcs = 50, kMaxSends = 200, kMaxPlayers = 100;
constexpr int kMaxDepth = 32;
constexpr double kRoundTrip = 0.09;

constexpr const char* kArena = R"json({
  "teams": [{"name": "Red", "color": "Bright red"}, {"name": "Blue", "color": "Bright blue"}],
  "leaderstats": [{"name": "Kills", "type": "IntValue"}, {"name": "Coins", "type": "IntValue", "min": 0, "max": 500}],
  "tools": ["Sword"],
  "instances": [
    {"parent": "ReplicatedStorage", "class": "Folder", "name": "Remotes", "children": [
      {"class": "RemoteEvent", "name": "Damage"},
      {"class": "RemoteEvent", "name": "Purchase"},
      {"class": "RemoteEvent", "name": "Notify"},
      {"class": "RemoteFunction", "name": "GetData"}]},
    {"parent": "ReplicatedStorage", "class": "StringValue", "name": "GameState", "properties": {"Value": "InProgress"}},
    {"parent": "Workspace", "class": "Folder", "name": "Map", "children": [
      {"class": "Part", "name": "Wall", "properties": {"Size": {"Vector3": [40, 12, 2]}, "CFrame": {"CFrame": [30, 6, -25]}, "Anchored": true}},
      {"class": "Part", "name": "Wall", "properties": {"Size": {"Vector3": [2, 12, 40]}, "CFrame": {"CFrame": [-35, 6, 20]}, "Anchored": true}},
      {"class": "Part", "name": "Platform", "properties": {"Size": {"Vector3": [20, 1, 20]}, "CFrame": {"CFrame": [45, 8, 40]}, "Anchored": true}}]},
    {"parent": "Workspace", "class": "Folder", "name": "Coins", "children": [
      {"class": "Part", "name": "Coin", "properties": {"Size": {"Vector3": [2, 2, 0.5]}, "CFrame": {"CFrame": [20, 2, 15]}, "Anchored": true, "CanCollide": false, "Color": {"Color3": [255, 204, 0]}}, "attributes": {"Value": 5}},
      {"class": "Part", "name": "Coin", "properties": {"Size": {"Vector3": [2, 2, 0.5]}, "CFrame": {"CFrame": [-18, 2, -30]}, "Anchored": true, "CanCollide": false, "Color": {"Color3": [255, 204, 0]}}, "attributes": {"Value": 5}},
      {"class": "Part", "name": "Coin", "properties": {"Size": {"Vector3": [2, 2, 0.5]}, "CFrame": {"CFrame": [50, 10, 40]}, "Anchored": true, "CanCollide": false, "Color": {"Color3": [255, 204, 0]}}, "attributes": {"Value": 10}}]}
  ],
  "npcs": [{"name": "Zombie", "count": 3, "parent": "Workspace.Enemies", "health": 100, "walk": true}],
  "remotes": [
    {"path": "ReplicatedStorage.Remotes.GetData", "returns": [{"Coins": 120, "Level": 4, "Inventory": ["Sword"]}]},
    {"path": "ReplicatedStorage.Remotes.Purchase", "reply": [{"remote": "ReplicatedStorage.Remotes.Notify", "args": ["Not enough coins"]}]},
    {"path": "ReplicatedStorage.Remotes.Notify", "send": [{"at": 2, "args": ["Welcome to the arena!"]}, {"every": 20, "args": ["Round in progress"]}]}
  ]
})json";

// LeakD Env Logger
const char* const kWords[] = {"Shadow", "Blox", "Ninja", "Pixel", "Turbo", "Luna", "Frost", "Comet", "Echo", "Nova",
    "Rocket", "Maple", "Viper", "Sunny", "Cosmo", "Pebble", "Falcon", "Mango", "Onyx", "Zippy"};
const char* const kEndings[] = {"Gamer", "Wolf", "King", "Star", "Builder", "Fox", "Panda", "Rider", "Craft", "Master",
    "Bee", "Knight", "Pro", "Dash", "Kitty", "Storm"};
const char* const kChat[] = {"gg", "hi", "anyone wanna trade?", "lol", "where is everyone", "brb", "nice",
    "wait for me", "how do you get coins", "this game is fun", "ok", "follow me", "noob", "ty"};
const Color3 kSkins[] = {{0.9098f, 0.7255f, 0.5843f}, {0.8000f, 0.5569f, 0.4118f}, {0.6863f, 0.5804f, 0.5137f},
    {0.9176f, 0.7216f, 0.5725f}, {0.4863f, 0.3608f, 0.2745f}, {0.9961f, 0.8588f, 0.6941f}};

struct Random {
    std::mt19937_64 engine;
    explicit Random(uint64_t seed) : engine(seed) {}
    double unit() { return double(engine() >> 11) * 0x1.0p-53; }
    double range(double lo, double hi) { return lo + (hi - lo) * unit(); }
    size_t index(size_t n) { return n ? size_t(engine() % n) : 0; }
};

struct Body {
    std::weak_ptr<Instance> model, root, humanoid;
    std::vector<std::pair<std::weak_ptr<Instance>, CFrame>> parts;
    Vector3 from, to;
    double start = 0, end = 0, rest = 1;
    float yaw = 0;
    double speed = kPlayerSpeed;
    bool walks = true;
    double radius = 90;

    static CFrame facing(Vector3 at, float yaw) {
        CFrame cf;
        cf.position = at;
        float c = std::cos(yaw), s = std::sin(yaw);
        cf.r = {c, 0, s, 0, 1, 0, -s, 0, c};
        return cf;
    }

    void attach(const InstanceRef& m) {
        model = m;
        root = m->findFirstChild("HumanoidRootPart");
        humanoid = m->findFirstChildOfClass("Humanoid");
        parts.clear();
        InstanceRef base = root.lock();
        if (!base)
            return;
        CFrame origin = math::inverse(partCFrame(*base));
        for (const InstanceRef& part : partsUnder(m))
            parts.emplace_back(part, math::compose(origin, partCFrame(*part)));
    }

// by LeakD
    void put(const CFrame& at) {
        for (auto& [weak, relative] : parts)
            if (InstanceRef part = weak.lock())
                part->properties["CFrame"] = math::compose(at, relative);
        if (InstanceRef m = model.lock())
            m->properties["WorldPivot"] = at;
    }

    Vector3 position(double now) const {
        if (now <= start || end <= start)
            return from;
        float t = float(std::min(1.0, (now - start) / (end - start)));
        return math::add(from, math::scale(math::sub(to, from), t));
    }

    void stand(Vector3 at, double now, Random& rng) {
        from = to = at;
        start = end = now;
        rest = rng.range(0.5, 3);
        yaw = float(rng.range(-3.14159, 3.14159));
        put(facing(at, yaw));
    }

    void stop(double now) {
        from = to = position(now);
        start = end = now;
        rest = 1e9;
    }

    void walk(double now, Random& rng) {
        if (!walks)
            return;
        for (int guard = 0; now >= end + rest && guard < 1000; ++guard) {
            from = to;
            double angle = rng.range(0, 6.28318), reach = radius * std::sqrt(rng.unit());
            to = {kSpawnX + float(reach * std::cos(angle)), from.y, kSpawnZ + float(reach * std::sin(angle))};
            Vector3 way = math::sub(to, from);
            double distance = math::magnitude(way);
            yaw = float(std::atan2(-way.x, -way.z));
            start = end + rest;
            end = start + std::max(0.1, distance / speed);
            rest = rng.range(0.3, 4);
        }
        InstanceRef base = root.lock();
        if (!base)
            return;
        bool moving = now > start && now < end;
        Vector3 way = math::sub(to, from);
        float length = math::magnitude(way);
        Vector3 direction = moving && length > 0 ? math::scale(way, 1 / length) : Vector3{};
        put(facing(position(now), yaw));
        base->properties["AssemblyLinearVelocity"] = math::scale(direction, float(speed));
        base->properties["Velocity"] = math::scale(direction, float(speed));
        if (InstanceRef h = humanoid.lock())
            h->properties["MoveDirection"] = direction;
    }
};

// Discord: prostone_hel - leakd.fr
struct Other {
    std::weak_ptr<Instance> player;
    Body body;
    Color3 skin;
    Vector3 home;
    double respawnAt = kNever;
};

struct Arrival {
    std::weak_ptr<Instance> model;
    std::vector<InstanceRef> rest;
    InstanceRef primary;
    double at = 0;
};

struct Send {
    double at = 0, every = 0;
    std::string path;
    const json::Value* args = nullptr;
};

struct Rule {
    std::string path;
    const json::Value* returns = nullptr;
    const json::Value* reply = nullptr;
};

struct Stat {
    std::string name, type, text;
    double lo = 0, hi = 0;
};

class Session final : public Ambient {
public:
    explicit Session(Env& env)
        : env_(env), rng_((env.config.randomSeed ? env.config.randomSeed : uint64_t(env.unixStart * 1e6)) * 0x2545F4914F6CDD1Dull + 7) {}

    void build() {
        const std::string& preset = env_.config.gamePreset;
        if (preset == "arena") {
            std::string error;
            if (auto parsed = json::parse(kArena, &error))
                preset_ = std::make_shared<const json::Value>(std::move(*parsed));
        }
        std::vector<const json::Value*> worlds;
        if (preset_)
            worlds.push_back(preset_.get());
        if (env_.config.world)
            worlds.push_back(env_.config.world.get());

// by LeakD - leakd.fr
        for (const json::Value* world : worlds) {
            checkKeys(*world);
            buildTeams(*world);
            readStats(*world);
            readTools(*world);
        }
        for (const json::Value* world : worlds) {
            buildInstances(*world);
            readRemotes(*world);
            readChat(*world);
        }
        populate(worlds);
        for (const json::Value* world : worlds)
            buildNpcs(*world);

        if (!others_.empty()) {
            joins_ = {rng_.range(4, 9), rng_.range(30, 45)};
            leaveAt_ = rng_.range(14, 25);
            combatAt_ = rng_.range(2, 5);
            chatAt_ = rng_.range(3, 8);
        }
    }

    double next(double now) override {
        noticeDeath(now);
        double at = kNever;
        for (const Arrival& arrival : arrivals_)
            at = std::min(at, arrival.at);
        if (!joins_.empty() && hearsJoins())
            at = std::min(at, joins_.front());
        if (hearsLeaves())
            at = std::min(at, leaveAt_);
        bool combat = hearsCombat();
        if (combat)
            at = std::min(at, combatAt_);
        for (const Other& other : others_) {
            InstanceRef player = other.player.lock();
            if (player && (combat || hears(player, {"CharacterAdded"})))
                at = std::min(at, other.respawnAt);
        }
        if (hearsChat())
            at = std::min(at, chatAt_);
        for (const Send& send : sends_)
            if (InstanceRef remote = find(send.path); remote && hears(remote, {"OnClientEvent"}))
                at = std::min(at, send.at);
        if (InstanceRef player = localPlayer(env_); player && hears(player, {"CharacterAdded", "CharacterRemoving"}))
            at = std::min(at, localRespawn_);
        return at;
    }

// leakd.fr
    bool wanted(double now) override {
        double at = next(now);
        return at < env_.config.simulatedSeconds;
    }

    void advance(lua_State* L, double now) override {
        respawnLocal(L, now);
        completeArrivals(L, now);
        for (Other& other : others_)
            if (now >= other.respawnAt)
                respawn(L, other);
        if (!joins_.empty() && now >= joins_.front()) {
            joins_.erase(joins_.begin());
            join(L, now);
        }
        if (now >= leaveAt_) {
            leaveAt_ = kNever;
            leave(L);
        }
        if (now >= combatAt_) {
            combatAt_ = now + rng_.range(1.5, 4);
            combat(L, now);
        }
        if (now >= chatAt_) {
            chatAt_ = now + rng_.range(4, 11);
            chatter(L);
        }
        deliver(L, now);
        for (Other& other : others_)
            other.body.walk(now, rng_);
        for (Body& npc : npcs_)
            npc.walk(now, rng_);
    }

    void heard(lua_State* L, const InstanceRef& remote) {
        const Rule* rule = ruleFor(remote);
        if (!rule || !rule->reply || rule->reply->type != json::Value::Type::Array)
            return;
        double now = envOf(L).scheduler->time();
        for (const json::Value& reply : rule->reply->array) {
            if (sends_.size() >= kMaxSends)
                break;
            std::string path = reply.getString("remote");
            double delay = std::clamp(reply.getNumber("delay", kRoundTrip), 0.0, 1e6);
            if (!path.empty())
                sends_.push_back({now + delay, 0, path, reply.find("args")});
        }
    }

// by Prostone
    double answer(lua_State* L, const InstanceRef& remote, int& results) {
        const Rule* rule = ruleFor(remote);
        if (!rule)
            return -1;
        heard(L, remote);
        if (!rule->returns || rule->returns->type != json::Value::Type::Array)
            return -1;
        results = 0;
        for (const json::Value& value : rule->returns->array) {
            if (results >= 16)
                break;
            push(L, value, 0);
            ++results;
        }
        return kRoundTrip + 0.02 * rng_.unit();
    }

private:

    void warn(const std::string& message) {
        if (env_.notices.size() < 20)
            env_.notices.push_back("the world given: " + message);
    }

    static const json::Value* list(const json::Value& world, const char* key) {
        const json::Value* found = world.find(key);
        return found && found->type == json::Value::Type::Array ? found : nullptr;
    }

    void checkKeys(const json::Value& world) {
        static constexpr std::string_view known[] = {
            "teams", "leaderstats", "tools", "instances", "npcs", "remotes", "chat", "players"};
        for (const auto& [key, value] : world.object) {
            if (std::find(std::begin(known), std::end(known), std::string_view(key)) == std::end(known))
                warn("unknown key '" + key + "'");
            else if (value.type != json::Value::Type::Array)
                warn("'" + key + "' must be an array");
        }
    }

    void buildTeams(const json::Value& world) {
        const json::Value* teams = list(world, "teams");
        InstanceRef service = teams ? getService(env_, "Teams") : nullptr;
        if (!service)
            return;
        for (const json::Value& spec : teams->array) {
            if (teams_.size() >= 32)
                break;
            std::string name = spec.getString("name", "Team");
            InstanceRef team = make(env_, service, "Team", name.c_str());
            team->properties["TeamColor"] = brickColor(spec.getString("color", "White"));
            team->properties["AutoAssignable"] = true;
            teams_.push_back(team);
        }
    }

// made by Prostone - leakd.fr
    BrickColor brickColor(const std::string& name) {
        lua_State* L = env_.L;
        static char key;
        keepConstructor(env_, &key, "BrickColor", "new");
        pushKept(L, &key);
        BrickColor out{1};
        if (lua_isfunction(L, -1)) {
            lua_pushlstring(L, name.data(), name.size());
            if (lua_pcall(L, 1, 1, 0) == LUA_OK)
                if (auto value = dt::toVariant(L, -1))
                    if (const BrickColor* color = std::get_if<BrickColor>(&*value))
                        out = *color;
        }
        lua_pop(L, 1);
        return out;
    }

    void readStats(const json::Value& world) {
        if (const json::Value* stats = list(world, "leaderstats"))
            for (const json::Value& spec : stats->array) {
                if (stats_.size() >= 16)
                    break;
                Stat stat;
                stat.name = spec.getString("name", "Score");
                stat.type = spec.getString("type", "IntValue");
                if (stat.type != "IntValue" && stat.type != "NumberValue" && stat.type != "StringValue") {
                    warn("leaderstats type '" + stat.type + "' is not IntValue, NumberValue or StringValue");
                    stat.type = "IntValue";
                }
                stat.lo = spec.getNumber("min", spec.getNumber("value", 0));
                stat.hi = std::max(stat.lo, spec.getNumber("max", stat.lo));
                stat.text = spec.getString("value", "");
                stats_.push_back(std::move(stat));
            }
        std::string order;
        for (size_t i = 0; i < stats_.size(); ++i) {
            order += i ? "," : "";
            json::escapeString(order, stats_[i].name);
            order += ":" + std::to_string(i);
        }
        if (InstanceRef kept = getService(env_, "RobloxReplicatedStorage")->findFirstChild("LeaderstatsOrder"); kept && !order.empty())
            kept->properties["Value"] = "{" + order + "}";
    }

    void readTools(const json::Value& world) {
        if (const json::Value* tools = list(world, "tools"))
            for (const json::Value& tool : tools->array)
                if (tool.type == json::Value::Type::String && tools_.size() < 16)
                    tools_.push_back(tool.string);
    }

// LeakD Env Logger
    void readChat(const json::Value& world) {
        if (const json::Value* lines = list(world, "chat"))
            for (const json::Value& line : lines->array)
                if (line.type == json::Value::Type::String && chat_.size() < 200)
                    chat_.push_back(line.string.substr(0, 200));
    }

    void readRemotes(const json::Value& world) {
        const json::Value* remotes = list(world, "remotes");
        if (!remotes)
            return;
        for (const json::Value& spec : remotes->array) {
            std::string path = spec.getString("path");
            if (path.empty()) {
                warn("a remote has no 'path'");
                continue;
            }
            if (!find(path))
                warn("remote '" + path + "' does not exist");
            if (rules_.size() < kMaxSends)
                rules_.push_back({path, spec.find("returns"), spec.find("reply")});
            if (const json::Value* sends = list(spec, "send"))
                for (const json::Value& send : sends->array) {
                    if (sends_.size() >= kMaxSends)
                        break;
                    double every = std::max(0.0, send.getNumber("every", 0));
                    if (every > 0)
                        every = std::max(every, 0.1);
                    double at = std::clamp(send.getNumber("at", every), 0.0, 1e7);
                    sends_.push_back({at, every, path, send.find("args")});
                }
        }
    }

    InstanceRef find(const std::string& path) {
        std::string_view rest = path;
        if (rest.starts_with("game."))
            rest.remove_prefix(5);
        InstanceRef at;
        while (!rest.empty()) {
            std::string_view name = rest.substr(0, rest.find('.'));
            rest.remove_prefix(std::min(rest.size(), name.size() + 1));
            if (!at) {
                at = env_.game->findFirstChild(name);
                if (!at)
                    at = getService(env_, name);
            } else {
                at = at->findFirstChild(name);
            }
            if (!at)
                return nullptr;
        }
        return at;
    }

// by LeakD
    InstanceRef folder(const std::string& path) {
        std::string_view rest = path;
        if (rest.starts_with("game."))
            rest.remove_prefix(5);
        std::string_view service = rest.substr(0, rest.find('.'));
        rest.remove_prefix(std::min(rest.size(), service.size() + 1));
        InstanceRef at = getService(env_, service == "workspace" ? "Workspace" : service);
        while (at && !rest.empty()) {
            std::string_view name = rest.substr(0, rest.find('.'));
            rest.remove_prefix(std::min(rest.size(), name.size() + 1));
            InstanceRef child = at->findFirstChild(name);
            at = child ? child : make(env_, at, "Folder", std::string(name).c_str());
        }
        return at;
    }

    void push(lua_State* L, const json::Value& value, int depth) {
        lua_rawcheckstack(L, 4);
        using Type = json::Value::Type;
        if (depth > kMaxDepth) {
            lua_pushnil(L);
            return;
        }
        switch (value.type) {
        case Type::Null: lua_pushnil(L); return;
        case Type::Bool: lua_pushboolean(L, value.boolean); return;
        case Type::Number: lua_pushnumber(L, value.number); return;
        case Type::String: lua_pushlstring(L, value.string.data(), value.string.size()); return;
        case Type::Array:
            lua_createtable(L, int(std::min<size_t>(value.array.size(), 10000)), 0);
            for (size_t i = 0; i < value.array.size() && i < 10000; ++i) {
                push(L, value.array[i], depth + 1);
                lua_rawseti(L, -2, int(i + 1));
            }
            return;
        case Type::Object: break;
        }
        if (value.object.size() == 1 && pushTyped(L, value.object[0].first, value.object[0].second))
            return;
        lua_createtable(L, 0, int(std::min<size_t>(value.object.size(), 10000)));
        for (size_t i = 0; i < value.object.size() && i < 10000; ++i) {
            lua_pushlstring(L, value.object[i].first.data(), value.object[i].first.size());
            push(L, value.object[i].second, depth + 1);
            lua_rawset(L, -3);
        }
    }

// Discord: prostone_hel - leakd.fr
    bool pushTyped(lua_State* L, const std::string& type, const json::Value& value) {
        std::vector<float> n;
        if (value.type == json::Value::Type::Array)
            for (const json::Value& item : value.array)
                n.push_back(float(item.number));
        if (type == "Vector3" && n.size() == 3) {
            dt::push(L, Variant(Vector3{n[0], n[1], n[2]}));
        } else if (type == "Color3" && n.size() == 3) {
            dt::push(L, Variant(Color3{n[0] / 255, n[1] / 255, n[2] / 255}));
        } else if (type == "CFrame" && (n.size() == 3 || n.size() == 12)) {
            CFrame cf;
            cf.position = {n[0], n[1], n[2]};
            if (n.size() == 12)
                std::copy(n.begin() + 3, n.end(), cf.r.begin());
            dt::push(L, Variant(cf));
        } else if (type == "BrickColor" && value.type == json::Value::Type::String) {
            dt::push(L, Variant(brickColor(value.string)));
        } else if (type == "Instance" && value.type == json::Value::Type::String) {
            pushInstance(L, find(value.string));
        } else if (type == "Enum" && value.type == json::Value::Type::String) {
            size_t dot = value.string.find('.');
            std::string name = value.string.substr(0, dot);
            std::string item = dot == std::string::npos ? std::string() : value.string.substr(dot + 1);
            Variant v = api::findEnum(name) ? enumValue(name.c_str(), item.c_str()) : Variant();
            dt::push(L, v);
        } else {
            return false;
        }
        return true;
    }

    void apply(const InstanceRef& instance, const json::Value& spec) {
        lua_State* L = env_.L;
        if (const json::Value* properties = spec.find("properties"))
            for (const auto& [name, value] : properties->object) {
                if (name == "Name") {
                    if (value.type == json::Value::Type::String)
                        instance->name = value.string;
                    continue;
                }
                const api::Member* member = instance->cls->findMember(name);
                if (!member || member->kind != api::MemberKind::Property || name == "Parent") {
                    warn("'" + name + "' is not a property of " + instance->cls->name);
                    continue;
                }
                lua_rawcheckstack(L, 4);
                int top = lua_gettop(L);
                push(L, value, 0);
                std::optional<Variant> converted = dt::convert(L, -1, member->type);
                lua_settop(L, top);
                if (converted)
                    instance->properties[member->name] = std::move(*converted);
                else
                    warn(std::string("wrong type for ") + instance->cls->name + "." + name);
            }
        if (const json::Value* attributes = spec.find("attributes"))
            for (const auto& [name, value] : attributes->object) {
                lua_rawcheckstack(L, 4);
                int top = lua_gettop(L);
                push(L, value, 0);
                if (auto converted = dt::toVariant(L, -1))
                    instance->attributes[name] = std::move(*converted);
                lua_settop(L, top);
            }
        if (const json::Value* tags = list(spec, "tags"))
            for (const json::Value& tag : tags->array)
                if (tag.type == json::Value::Type::String)
                    instance->tags.push_back(tag.string);
        std::sort(instance->tags.begin(), instance->tags.end());
    }

// by LeakD - leakd.fr
    void buildInstance(const InstanceRef& parent, const json::Value& spec, int depth) {
        if (!parent || depth > kMaxDepth || built_ >= kMaxInstances)
            return;
        std::string cls = spec.getString("class", "Folder");
        const api::Class* found = api::findClass(cls);
        if (!found || (found->flags & (api::kService | api::kNotCreatable))) {
            warn("class '" + cls + "' cannot be created");
            return;
        }
        std::string name = spec.getString("name", cls);
        InstanceRef instance = make(env_, nullptr, found->name, name.c_str());
        if (!instance)
            return;
        ++built_;
        apply(instance, spec);
        setParent(nullptr, instance, parent);
        if (const json::Value* children = list(spec, "children"))
            for (const json::Value& child : children->array)
                buildInstance(instance, child, depth + 1);
    }

    void buildInstances(const json::Value& world) {
        if (const json::Value* instances = list(world, "instances"))
            for (const json::Value& spec : instances->array) {
                std::string path = spec.getString("parent", "Workspace");
                InstanceRef parent = folder(path);
                if (!parent)
                    warn("no such parent '" + path + "'");
                buildInstance(parent, spec, 0);
            }
    }

    void buildNpcs(const json::Value& world) {
        const json::Value* npcs = list(world, "npcs");
        if (!npcs)
            return;
        for (const json::Value& spec : npcs->array) {
            int count = int(std::clamp(spec.getNumber("count", 1), 0.0, double(kMaxNpcs)));
            std::string name = spec.getString("name", "NPC");
            InstanceRef parent = folder(spec.getString("parent", "Workspace"));
            for (int i = 0; i < count && npcs_.size() < kMaxNpcs && parent; ++i) {
                InstanceRef model = buildDescriptionRig(env_, true);
                if (!model)
                    break;
                model->name = name;
                if (InstanceRef humanoid = model->findFirstChildOfClass("Humanoid")) {
                    double health = std::max(1.0, spec.getNumber("health", 100));
                    humanoid->properties["MaxHealth"] = health;
                    humanoid->properties["Health"] = health;
                    humanoid->properties["DisplayName"] = name;
                }
                Body body;
                body.attach(model);
                body.speed = std::clamp(spec.getNumber("speed", kNpcSpeed), 0.1, 100.0);
                body.walks = spec.getBool("walk", true);
                body.radius = std::clamp(spec.getNumber("radius", 70), 1.0, 2000.0);
                Vector3 at = somewhere(body.radius);
                if (const json::Value* position = list(spec, "position"); position && position->array.size() == 3)
                    at = {float(position->array[0].number) + 4.0f * float(i), float(position->array[1].number),
                        float(position->array[2].number)};
                body.stand(at, 0, rng_);
                setParent(nullptr, model, parent);
                npcs_.push_back(std::move(body));
            }
        }
    }

// leakd.fr
    Vector3 somewhere(double radius) {
        double angle = rng_.range(0, 6.28318), reach = rng_.range(12, std::max(13.0, radius));
        return {kSpawnX + float(reach * std::cos(angle)), float(kGround), kSpawnZ + float(reach * std::sin(angle))};
    }

    PlayerConfig invent() {
        InstanceRef players = getService(env_, "Players");
        PlayerConfig config;
        for (int attempt = 0; attempt < 100; ++attempt) {
            std::string first = kWords[rng_.index(std::size(kWords))];
            std::string second = kEndings[rng_.index(std::size(kEndings))];
            config.name = first + second;
            if (rng_.unit() < 0.6)
                config.name += std::to_string(rng_.index(rng_.unit() < 0.5 ? 100 : 10000));
            if (rng_.unit() < 0.2)
                config.name = "xX_" + first + "_Xx" + std::to_string(rng_.index(100));
            config.displayName = rng_.unit() < 0.5 ? config.name : first + (rng_.unit() < 0.5 ? second : "");
            if (config.name.size() > 20)
                config.name.resize(20);
            if (config.displayName.size() > 20)
                config.displayName.resize(20);
            config.userId = int64_t(rng_.range(1e8, 8e9));
            bool taken = players->findFirstChild(config.name) != nullptr || config.userId == env_.config.player.userId;
            if (!taken)
                break;
        }
        config.accountAge = int(rng_.range(30, 2500));
        config.membershipType = rng_.unit() < 0.1 ? "Premium" : "None";
        return config;
    }

    void giveStats(const InstanceRef& player) {
        if (stats_.empty())
            return;
        InstanceRef folder = make(env_, nullptr, "Folder", "leaderstats");
        for (const Stat& stat : stats_) {
            InstanceRef value = make(env_, folder, stat.type.c_str(), stat.name.c_str());
            double number = std::floor(rng_.range(stat.lo, stat.hi + 1));
            if (stat.type == "StringValue")
                value->properties["Value"] = stat.text;
            else
                value->properties["Value"] = std::min(number, stat.hi);
        }
        setParent(nullptr, folder, player);
    }

// by Prostone
    void giveTools(const InstanceRef& backpack) {
        for (const std::string& name : tools_) {
            InstanceRef tool = make(env_, nullptr, "Tool", name.c_str());
            InstanceRef handle = make(env_, tool, "Part", "Handle");
            handle->properties["Size"] = Vector3{1, 0.8f, 4};
            setParent(nullptr, tool, backpack);
        }
    }

    void joinTeam(const InstanceRef& player, const InstanceRef& team) {
        player->properties["Team"] = team;
        player->properties["Neutral"] = false;
        player->properties["TeamColor"] = team->properties["TeamColor"];
    }

    InstanceRef makePlayer(const PlayerConfig& config, const InstanceRef& team) {
        InstanceRef player = make(env_, nullptr, "Player", config.name.c_str());
        playerProperties(env_, player, config);
        player->properties["LocaleId"] = std::string();
        player->properties["DeviceTrustLevel"] = enumValue("PlayerDeviceTrustLevel", "Pending");
        player->properties["MaximumSimulationRadius"] = 1000.0;
        make(env_, player, "StarterGear");
        InstanceRef backpack = make(env_, player, "Backpack");
        giveTools(backpack);
        giveStats(player);
        if (team)
            joinTeam(player, team);
        return player;
    }

    InstanceRef teamFor() {
        return teams_.empty() ? nullptr : teams_[teamTurn_++ % teams_.size()];
    }

    void joinChannels(const InstanceRef& player) {
        for (const char* path : {"TextChatService.TextChannels.RBXSystem", "TextChatService.TextChannels.RBXGeneral"})
            if (InstanceRef channel = find(path))
                setParent(nullptr, textSourceOf(env_, channel, player), channel);
    }

    void leaveChannels(lua_State* L, const InstanceRef& player) {
        for (const char* path : {"TextChatService.TextChannels.RBXSystem", "TextChatService.TextChannels.RBXGeneral"})
            if (InstanceRef channel = find(path))
                setParent(L, textSourceOf(env_, channel, player), nullptr);
    }

// made by Prostone - leakd.fr
    void bring(lua_State* L, const InstanceRef& player, const InstanceRef& model, bool joining) {
        InstanceRef old = link(*player, "Character");
        if (old && !old->destroyed) {
            setParent(L, old, nullptr);
            renewBackpack(L, player);
            if (player == localPlayer(env_))
                renewGui(L, player);
        } else {
            old = nullptr;
        }
        Arrival arrival{model, {}, link(*model, "PrimaryPart"), env_.scheduler->time() + 1.0 / 60};
        const std::vector<InstanceRef> children(model->children.begin(), model->children.end());
        bool humanoid = false;
        for (const InstanceRef& child : children) {
            if (child->isA("BasePart") || (humanoid && !joining)) {
                setParent(nullptr, child, nullptr);
                arrival.rest.push_back(child);
            }
            humanoid = humanoid || child->isA("Humanoid");
        }
        model->properties.erase("PrimaryPart");
        setParent(L, model, getService(env_, "Workspace"));
        if (old)
            fire(L, player, "CharacterRemoving", {old});
        fire(L, player, "CharacterAdded", {model});
        setProperty(L, player, "Character", InstanceRef(model));
        arrivals_.push_back(std::move(arrival));
    }

    void completeArrivals(lua_State* L, double now) {
        for (size_t i = 0; i < arrivals_.size();) {
            if (now < arrivals_[i].at) {
                ++i;
                continue;
            }
            Arrival arrival = std::move(arrivals_[i]);
            arrivals_.erase(arrivals_.begin() + i);
            InstanceRef model = arrival.model.lock();
            if (!model || model->destroyed)
                continue;
            for (const InstanceRef& child : arrival.rest)
                setParent(L, child, model);
            if (arrival.primary)
                setProperty(L, model, "PrimaryPart", InstanceRef(arrival.primary));
        }
    }

// LeakD Env Logger
    void spawn(lua_State* L, Other& other, bool joining = false) {
        InstanceRef player = other.player.lock();
        if (!player)
            return;
        InstanceRef model = buildCharacter(env_, player, nullptr);
        applyClientCharacter(model);
        std::vector<InstanceRef> descendants;
        model->collectDescendants(descendants);
        for (const InstanceRef& part : descendants) {
            if (part->isA("MeshPart") && part->parent.lock() == model)
                part->properties["Color"] = other.skin;
            if (part->isA("BodyColors"))
                for (const char* key : {"HeadColor3", "LeftArmColor3", "LeftLegColor3", "RightArmColor3", "RightLegColor3", "TorsoColor3"})
                    part->properties[key] = other.skin;
        }
        if (!tools_.empty() && rng_.unit() < 0.5)
            if (InstanceRef backpack = player->findFirstChildOfClass("Backpack"))
                if (InstanceRef tool = backpack->findFirstChildOfClass("Tool")) {
                    InstanceRef hand = model->findFirstChild("RightHand");
                    if (InstanceRef handle = tool->findFirstChild("Handle"); handle && hand)
                        handle->properties["CFrame"] = partCFrame(*hand);
                    setParent(nullptr, tool, model);
                }
        other.body.attach(model);
        other.body.stand(other.home, env_.scheduler->time(), rng_);
        if (L) {
            bring(L, player, model, joining);
            return;
        }
        setParent(nullptr, model, getService(env_, "Workspace"));
        player->properties["Character"] = model;
    }

    void addOther(const PlayerConfig& config, const InstanceRef& team, const Vector3* home) {
        InstanceRef player = makePlayer(config, team);
        setParent(nullptr, player, getService(env_, "Players"));
        joinChannels(player);
        Other other;
        other.player = player;
        other.skin = kSkins[rng_.index(std::size(kSkins))];
        other.home = home ? *home : somewhere(100);
        other.body.walks = !home;
        others_.push_back(std::move(other));
        spawn(nullptr, others_.back());
    }

// by LeakD
    void populate(const std::vector<const json::Value*>& worlds) {
        InstanceRef local = localPlayer(env_);
        InstanceRef players = getService(env_, "Players");
        if (local) {
            giveStats(local);
            if (InstanceRef team = teamFor())
                joinTeam(local, team);
            if (InstanceRef backpack = local->findFirstChildOfClass("Backpack"))
                giveTools(backpack);
        }
        if (!tools_.empty())
            giveTools(getService(env_, "StarterPack"));
        size_t wanted = std::min<size_t>(std::max(env_.config.otherPlayers, 0), kMaxPlayers);
        for (const json::Value* world : worlds)
            if (const json::Value* named = list(*world, "players"))
                for (const json::Value& spec : named->array) {
                    if (others_.size() >= kMaxPlayers)
                        break;
                    PlayerConfig config = invent();
                    config.name = spec.getString("name", config.name).substr(0, 20);
                    config.displayName = spec.getString("displayName", config.name).substr(0, 80);
                    config.userId = spec.getInt("userId", config.userId);
                    InstanceRef team;
                    std::string teamName = spec.getString("team");
                    for (const InstanceRef& t : teams_)
                        if (t->name == teamName)
                            team = t;
                    Vector3 home;
                    const json::Value* position = list(spec, "position");
                    if (position && position->array.size() == 3)
                        home = {float(position->array[0].number), float(position->array[1].number), float(position->array[2].number)};
                    addOther(config, team ? team : teamFor(), position ? &home : nullptr);
                }
        while (others_.size() < wanted)
            addOther(invent(), teamFor(), nullptr);
        setPlayerCount(players);
    }

    void setPlayerCount(const InstanceRef& players) {
        double count = 0;
        for (const InstanceRef& child : players->children)
            count += child->isA("Player");
        players->properties["NumPlayers"] = count;
    }

// Discord: prostone_hel - leakd.fr
    static bool hears(const InstanceRef& instance, std::initializer_list<const char*> events) {
        if (!instance)
            return false;
        for (const char* name : events)
            if (auto it = instance->signals.find(name); it != instance->signals.end() && it->second->hasListeners())
                return true;
        return false;
    }

    bool hearsJoins() {
        return hears(getService(env_, "Players"), {"PlayerAdded", "ChildAdded", "DescendantAdded"}) ||
               hears(env_.game, {"DescendantAdded"}) || hears(getService(env_, "Workspace"), {"ChildAdded", "DescendantAdded"});
    }

    bool hearsLeaves() {
        return !others_.empty() && leaveAt_ < kNever &&
               (hears(getService(env_, "Players"), {"PlayerRemoving", "ChildRemoved", "DescendantRemoving"}) ||
                   hears(getService(env_, "Workspace"), {"ChildRemoved", "DescendantRemoving"}));
    }

    bool hearsCombat() {
        for (const Other& other : others_) {
            if (hears(other.player.lock(), {"CharacterAdded", "CharacterRemoving"}))
                return true;
            if (hears(other.body.humanoid.lock(), {"Died", "HealthChanged", "StateChanged"}))
                return true;
        }
        return false;
    }

    bool hearsChat() {
        if (others_.empty())
            return false;
        if (hears(getService(env_, "TextChatService"), {"MessageReceived"}) ||
            hears(find("TextChatService.TextChannels.RBXGeneral"), {"MessageReceived"}))
            return true;
        return std::any_of(others_.begin(), others_.end(),
            [](const Other& o) { return hears(o.player.lock(), {"Chatted"}); });
    }

    double respawnDelay() {
        Variant value = getProperty(*getService(env_, "Players"), "RespawnTime");
        const double* seconds = std::get_if<double>(&value);
        return seconds ? std::clamp(*seconds, 0.1, 60.0) : 3.0;
    }

// by LeakD - leakd.fr
    void respawn(lua_State* L, Other& other) {
        other.respawnAt = kNever;
        InstanceRef player = other.player.lock();
        if (!player)
            return;
        const bool first = !link(*player, "Character");
        if (other.body.walks)
            other.home = somewhere(100);
        spawn(L, other, first);
    }

    void renewBackpack(lua_State* L, const InstanceRef& player) {
        if (InstanceRef backpack = player->findFirstChildOfClass("Backpack"))
            destroy(L, backpack);
        InstanceRef backpack = make(env_, nullptr, "Backpack");
        giveTools(backpack);
        setParent(L, backpack, player);
    }

    void renewGui(lua_State* L, const InstanceRef& player) {
        const InstanceRef gui = player->findFirstChildOfClass("PlayerGui"), starter = getService(env_, "StarterGui");
        if (!gui)
            return;
        const auto stays = [](const Instance& inst) { return inst.isA("LayerCollector") && !flag(inst, "ResetOnSpawn"); };
        for (const InstanceRef& child : std::vector<InstanceRef>(gui->children))
            if (!stays(*child))
                destroy(L, child);
        for (const InstanceRef& child : std::vector<InstanceRef>(starter->children))
            if (!stays(*child) || copied_.insert(child->id).second)
                if (InstanceRef copy = cloneTree(L, child))
                    setParent(L, copy, gui);
    }

    void noticeDeath(double now) {
        if (localRespawn_ != kNever)
            return;
        InstanceRef model = character(env_);
        InstanceRef humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
        if (humanoid && humanoidState(humanoid) == "Dead")
            localRespawn_ = now + respawnDelay();
    }

    void respawnLocal(lua_State* L, double now) {
        noticeDeath(now);
        InstanceRef player = localPlayer(env_);
        if (now < localRespawn_ || !player)
            return;
        localRespawn_ = kNever;
        InstanceRef workspace = getService(env_, "Workspace");
        InstanceRef model = buildCharacter(env_, player, nullptr);
        applyClientCharacter(model);
        bring(L, player, model, false);
        if (InstanceRef camera = link(*workspace, "CurrentCamera"))
            if (InstanceRef next = model->findFirstChildOfClass("Humanoid"))
                setProperty(L, camera, "CameraSubject", InstanceRef(next));
    }

// leakd.fr
    void join(lua_State* L, double now) {
        if (others_.size() >= kMaxPlayers)
            return;
        InstanceRef players = getService(env_, "Players");
        InstanceRef player = makePlayer(invent(), teamFor());
        Other other;
        other.player = player;
        other.skin = kSkins[rng_.index(std::size(kSkins))];
        other.home = somewhere(100);
        other.respawnAt = now + rng_.range(0.3, 1.2);
        others_.push_back(std::move(other));
        fire(L, players, "PlayerAdded", {player});
        setParent(L, player, players);
        joinChannels(player);
        setPlayerCount(players);
    }

    void leave(lua_State* L) {
        if (others_.empty())
            return;
        size_t at = rng_.index(others_.size());
        InstanceRef player = others_[at].player.lock();
        others_.erase(others_.begin() + at);
        if (!player)
            return;
        InstanceRef players = getService(env_, "Players");
        if (InstanceRef model = link(*player, "Character"); model && !model->destroyed) {
            setParent(L, model, nullptr);
            fire(L, player, "CharacterRemoving", {model});
        }
        player->properties.erase("Character");
        fire(L, players, "PlayerRemoving", {player, enumValue("PlayerExitReason", "Unknown")});
        leaveChannels(L, player);
        setParent(L, player, nullptr);
        setPlayerCount(players);
    }

    void combat(lua_State* L, double now) {
        std::vector<size_t> alive;
        for (size_t i = 0; i < others_.size(); ++i) {
            InstanceRef humanoid = others_[i].body.humanoid.lock();
            if (humanoid && !humanoid->destroyed && number(*humanoid, "Health") > 0)
                alive.push_back(i);
        }
        if (alive.empty())
            return;
        size_t victim = alive[rng_.index(alive.size())];
        InstanceRef humanoid = others_[victim].body.humanoid.lock();
        double health = std::max(0.0, number(*humanoid, "Health") - std::floor(rng_.range(15, 55)));
        size_t attacker = others_.size() > 1 ? alive[rng_.index(alive.size())] : victim;
        changeHealth(L, humanoid, health);
        if (health > 0)
            return;
        others_[victim].body.stop(now);
        others_[victim].respawnAt = now + respawnDelay();
        InstanceRef killer = attacker != victim ? others_[attacker].player.lock() : nullptr;
        if (InstanceRef board = killer ? killer->findFirstChild("leaderstats") : nullptr)
            for (const char* name : {"Kills", "KOs"})
                if (InstanceRef kills = board->findFirstChild(name))
                    setProperty(L, kills, "Value", number(*kills, "Value") + 1);
    }

// by Prostone
    void chatter(lua_State* L) {
        if (others_.empty())
            return;
        InstanceRef player = others_[rng_.index(others_.size())].player.lock();
        if (!player)
            return;
        std::string line = chat_.empty() ? std::string(kChat[rng_.index(std::size(kChat))]) : chat_[rng_.index(chat_.size())];
        InstanceRef chat = getService(env_, "TextChatService");
        InstanceRef channel = find("TextChatService.TextChannels.RBXGeneral");
        if (!channel) {
            fire(L, player, "Chatted", {line});
            return;
        }
        InstanceRef message = make(env_, nullptr, "TextChatMessage");
        message->properties["Text"] = line;
        message->properties["MessageId"] = messageId(env_);
        message->properties["TextChannel"] = channel;
        message->properties["Status"] = enumValue("TextChatMessageStatus", "Success");
        message->properties["TextSource"] = textSourceOf(env_, channel, player);
        message->properties["PrefixText"] = text(*player, "DisplayName");
        messageComes(L, channel, message);
        fire(L, chat, "MessageReceived", {message});
        fire(L, channel, "MessageReceived", {message});
        fire(L, player, "Chatted", {line});
    }

    void deliver(lua_State* L, double now) {
        for (size_t i = 0; i < sends_.size() && !env_.expired(); ++i) {
            if (sends_[i].at > now)
                continue;
            Send send = sends_[i];
            if (send.every > 0) {
                while (sends_[i].at <= now)
                    sends_[i].at += send.every;
            } else {
                sends_.erase(sends_.begin() + i);
                --i;
            }
            InstanceRef remote = find(send.path);
            if (!remote)
                continue;
            auto it = remote->signals.find("OnClientEvent");
            if (it == remote->signals.end())
                continue;
            it->second->fire(L, [&](lua_State* s) {
                int n = 0;
                if (send.args && send.args->type == json::Value::Type::Array)
                    for (const json::Value& arg : send.args->array) {
                        if (n >= 16)
                            break;
                        push(s, arg, 0);
                        ++n;
                    }
                return n;
            });
        }
    }

// made by Prostone - leakd.fr
    const Rule* ruleFor(const InstanceRef& remote) {
        std::string path = remote->fullName();
        for (auto it = rules_.rbegin(); it != rules_.rend(); ++it) {
            std::string_view wanted = it->path;
            if (wanted.starts_with("game."))
                wanted.remove_prefix(5);
            if (wanted == path)
                return &*it;
        }
        return nullptr;
    }

    Env& env_;
    Random rng_;
    std::shared_ptr<const json::Value> preset_;
    std::vector<InstanceRef> teams_;
    size_t teamTurn_ = 0;
    std::vector<Stat> stats_;
    std::vector<std::string> tools_, chat_;
    std::vector<Rule> rules_;
    std::vector<Send> sends_;
    std::vector<Other> others_;
    std::vector<Body> npcs_;
    std::vector<double> joins_;
    double leaveAt_ = kNever, combatAt_ = kNever, chatAt_ = kNever, localRespawn_ = kNever;
    std::vector<Arrival> arrivals_;
    std::set<uint64_t> copied_;
    size_t built_ = 0;
};

struct Holder {
    std::shared_ptr<Session> session;
};

Session* sessionOf(Env& env) {
    InstanceRef players = getService(env, "Players");
    return players ? stateOf<Holder>(players).session.get() : nullptr;
}

}

void openSession(Env& env) {
    InstanceRef players = getService(env, "Players");
    if (!players)
        return;
    auto session = std::make_shared<Session>(env);
    session->build();
    stateOf<Holder>(players).session = session;
    env.scheduler->addAmbient(session);
    promptsBuilt(env);
}

// LeakD Env Logger
void serverHeard(lua_State* L, const InstanceRef& remote) {
    if (Session* session = sessionOf(envOf(L)))
        session->heard(L, remote);
}

double serverAnswer(lua_State* L, const InstanceRef& remote, int& results) {
    Session* session = sessionOf(envOf(L));
    return session ? session->answer(L, remote, results) : -1;
}

}
