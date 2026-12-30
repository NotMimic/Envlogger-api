// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/services/account.h"
#include "engine/services/assets.h"
#include "engine/services/physics_api.h"
#include "engine/services/session.h"
#include "engine/signal.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace rbx::services {
void teamMoved(lua_State* L);
namespace {

namespace math = dt::math;

constexpr double kRequestTime = 0.08;

struct HumanoidData {
    int move = 0;
    std::string state = "Running";
    std::string asked;
    std::vector<std::string> disabled;
};
struct PlayerData {
    InstanceRef mouse;
    bool teaming = false;
    std::weak_ptr<Instance> tool, clicked[2], hovered;
    double lastInput = 0, idleAt = 120;
    std::map<double, std::string> names;
    std::set<std::string> steering;
    bool steers = false;
};

class Idling final : public Ambient {
public:
    explicit Idling(Env& env) : env_(env) {}
    double next(double) override {
        const InstanceRef player = localPlayer(env_);
        return player ? stateOf<PlayerData>(player).idleAt : HUGE_VAL;
    }
    bool wanted(double) override { return false; }
    void advance(lua_State* L, double now) override {
        const InstanceRef player = localPlayer(env_);
        if (!player || now < stateOf<PlayerData>(player).idleAt)
            return;
        PlayerData& data = stateOf<PlayerData>(player);
        data.idleAt = now + 30;
        fire(L, player, "Idled", {now - data.lastInput});
    }

// leakd.fr
private:
    Env& env_;
};

int push(lua_State* L, const InstanceRef& inst) {
    pushInstance(L, inst);
    return 1;
}

int pushString(lua_State* L, const std::string& s) {
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

std::vector<InstanceRef> childrenOfClass(const InstanceRef& parent, const char* cls) {
    std::vector<InstanceRef> out;
    if (parent)
        for (const InstanceRef& c : parent->children)
            if (c->isA(cls))
                out.push_back(c);
    return out;
}

int getPlayers(lua_State* L) {
    pushInstances(L, childrenOfClass(self(L), "Player"));
    return 1;
}

int getPlayerFromCharacter(lua_State* L) {
    if (lua_isnone(L, 2))
        missingArgument(L, 1);
    InstanceRef model = lua_isnil(L, 2) ? nullptr : checkObject(L, 2);
    for (const InstanceRef& p : childrenOfClass(self(L), "Player"))
        if (model && link(*p, "Character") == model)
            return push(L, p);
    return push(L, nullptr);
}

int getPlayerByUserId(lua_State* L) {
    double id = checkNumber(L, 2, "User");
    for (const InstanceRef& p : childrenOfClass(self(L), "Player"))
        if (number(*p, "UserId") == id)
            return push(L, p);
    return push(L, nullptr);
}

// by Prostone
bool sameName(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower((unsigned char)x) == std::tolower((unsigned char)y);
    });
}

bool couldBeName(const std::string& name) {
    return name.size() >= 3 && name.size() <= 20 &&
           std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

int getUserIdFromName(lua_State* L) {
    std::string name = checkString(L, 2);
    const PlayerConfig& me = envOf(L).config.player;
    double id = 0;
    InstanceRef other;
    for (const InstanceRef& p : childrenOfClass(self(L), "Player"))
        if (sameName(name, p->name))
            other = p;
    if (other && !sameName(name, me.name)) {
        id = number(*other, "UserId");
    } else if (sameName(name, me.name)) {
        id = double(me.userId);
    } else if (sameName(name, "Roblox")) {
        id = 1;
    } else if (!couldBeName(name)) {
        raiseError(L, "Players:GetUserIdFromNameAsync failed: unknown user");
    } else {
        uint32_t hash = 2166136261u;
        for (char c : name)
            hash = (hash ^ uint32_t(std::tolower((unsigned char)c))) * 16777619u;
        id = double(100000000u + hash % 900000000u);
        if (const InstanceRef me = localPlayer(envOf(L)); me && stateOf<PlayerData>(me).names.size() < 1000)
            stateOf<PlayerData>(me).names.try_emplace(id, name);
    }
    lua_pushnumber(L, id);
    return yieldWith(L, kRequestTime, 1);
}

int getNameFromUserId(lua_State* L) {
    double id = checkNumber(L, 2, "User");
    if (!(id > 0 && id < 1e16) && id != double(envOf(L).config.player.userId))
        raiseError(L, "Players:GetNameFromUserIdAsync failed: unknown user");
    pushString(L, userName(envOf(L), id));
    return yieldWith(L, kRequestTime, 1);
}

// made by Prostone - leakd.fr
int getUserThumbnail(lua_State* L) {
    double id = checkNumber(L, 2, "User");
    const api::EnumItem* type = checkEnum(L, 3, "ThumbnailType");
    const api::EnumItem* size = checkEnum(L, 4, "ThumbnailSize");
    std::string pixels = std::string(size->name).substr(4);
    size_t x = pixels.find('x');
    std::string kind = type->name;
    kind = kind == "HeadShot" ? "AvatarHeadShot" : kind == "AvatarThumbnail" ? "Avatar" : kind;
    std::string url = "rbxthumb://type=" + kind + "&id=" + std::to_string((long long)std::clamp(id, 0.0, 1e16)) +
                      "&w=" + pixels.substr(0, x) + "&h=" + (x == std::string::npos ? pixels : pixels.substr(x + 1));
    pushString(L, url);
    lua_pushboolean(L, true);
    return yieldWith(L, kRequestTime, 2);
}

int createModelFromDescription(lua_State* L) {
    InstanceRef description = checkObject(L, 2);
    if (!description->isA("HumanoidDescription"))
        raiseError(L, "Argument 1 is invalid: expected 'HumanoidDescription' instance type");
    const api::EnumItem* rig = checkEnum(L, 3, "HumanoidRigType");
    if (!lua_isnoneornil(L, 4))
        checkEnum(L, 4, "AssetTypeVerification");
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + (1u << 20) > env.memoryLimit || env.instanceCount > 500'000)
        raiseError(L, "not enough memory");
    InstanceRef model = buildDescriptionRig(env, std::string_view(rig->name) == "R15");
    InstanceRef humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
    if (!humanoid)
        raiseError(L, "not enough memory");
    if (InstanceRef applied = cloneTree(L, description)) {
        applied->name = "HumanoidDescription";
        setParent(nullptr, applied, humanoid);
    }
    push(L, model);
    return yieldWith(L, kRequestTime, 1);
}

int kick(lua_State* L) {
    if (!lua_isnoneornil(L, 2))
        checkString(L, 2);
    if (self(L) != localPlayer(envOf(L)))
        raiseError(L, "Cannot kick a non-local Player from a LocalScript");
    return 0;
}

// LeakD Env Logger
int getBanHistory(lua_State* L) {
    checkNumber(L, 2, "User");
    raiseError(L, "GetBanHistoryAsync() can only be called on the server");
}

int loadCharacter(lua_State* L) {
    raiseError(L, "LoadCharacter can only be called by the backend server");
}

char kUserConstructor, kUsers;

void getUser(lua_State* L, const InstanceRef& player) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kUsers);
    lua_rawgetp(L, -1, player.get());
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        pushKept(L, &kUserConstructor);
        if (lua_isfunction(L, -1)) {
            lua_pushnumber(L, number(*player, "UserId"));
            lua_call(L, 1, 1);
        }
        lua_pushvalue(L, -1);
        lua_rawsetp(L, -3, player.get());
    }
    lua_remove(L, -2);
}

void setUser(lua_State* L, const InstanceRef& player, int idx) {
    idx = lua_absindex(L, idx);
    if (!dt::userIdOf(L, idx))
        raiseError(L, "Unable to assign property User. User expected, got " + castName(L, idx));
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kUsers);
    lua_pushvalue(L, idx);
    lua_rawsetp(L, -2, player.get());
    lua_pop(L, 1);
}

int getNetworkPing(lua_State* L) {
    if (self(L) != localPlayer(envOf(L))) {
        lua_pushnumber(L, -1);
        return 1;
    }
    double t = envOf(L).scheduler->time();
    lua_pushnumber(L, 0.046 + 0.004 * std::sin(t * 1.7));
    return 1;
}

// by LeakD
int distanceFromCharacter(lua_State* L) {
    Vector3 point = checkVector(L, 2);
    InstanceRef model = link(*self(L), "Character");
    InstanceRef head = model ? model->findFirstChild("Head") : nullptr;
    lua_pushnumber(L, head ? math::magnitude(math::sub(partCFrame(*head).position, point)) : 0.0);
    return 1;
}

const InstanceRef& mouseOf(Env& env, const InstanceRef& player) {
    PlayerData& data = stateOf<PlayerData>(player);
    if (!data.mouse)
        data.mouse = make(env, nullptr, "PlayerMouse", "Instance");
    return data.mouse;
}

int getMouse(lua_State* L) {
    if (self(L) != localPlayer(envOf(L))) {
        lua_pushnil(L);
        return 1;
    }
    return push(L, mouseOf(envOf(L), self(L)));
}

int getJoinData(lua_State* L) {
    lua_newtable(L);
    return 1;
}

int hasAppearanceLoaded(lua_State* L) {
    lua_pushboolean(L, true);
    return 1;
}

InstanceRef rootOf(const InstanceRef& humanoid) {
    InstanceRef model = humanoid->parent.lock();
    if (!model)
        return nullptr;
    if (InstanceRef root = link(*model, "PrimaryPart"))
        return root;
    return model->findFirstChild("HumanoidRootPart");
}

void tellState(lua_State* L, const InstanceRef& humanoid, const std::string& state, bool in) {
    static constexpr std::pair<std::string_view, const char*> events[] = {{"FallingDown", "FallingDown"}, {"GettingUp", "GettingUp"},
        {"PlatformStanding", "PlatformStanding"}, {"Ragdoll", "Ragdoll"}, {"StrafingNoPhysics", "Strafing"}, {"Jumping", "Jumping"},
        {"Freefall", "FreeFalling"}, {"Landed", "FreeFalling"}};
    if (state == "Running") {
        const InstanceRef root = rootOf(humanoid);
        const Vector3 v = root ? vectorOf(*root, "AssemblyLinearVelocity") : Vector3{};
        const double speed = std::hypot(v.x, v.z);
        return fire(L, humanoid, "Running", {std::isfinite(speed) && speed >= 1e-3 ? double(float(speed)) : 0.0});
    }
    if (state == "Dead")
        return fire(L, humanoid, "Died");
    if (state == "Seated")
        return fire(L, humanoid, "Seated", {in, in ? link(*humanoid, "SeatPart") : InstanceRef{}});
    for (const auto& [name, event] : events)
        if (name == state)
            fire(L, humanoid, event, {in});
}

// Discord: prostone_hel - leakd.fr
void changeState(lua_State* L, const InstanceRef& humanoid, const std::string& next) {
    HumanoidData& data = stateOf<HumanoidData>(humanoid);
    if (data.state == next)
        return;
    const std::string before = data.state;
    data.state = next;
    tellState(L, humanoid, before, false);
    tellState(L, humanoid, next, true);
    fire(L, humanoid, "StateChanged", {enumValue("HumanoidStateType", before.c_str()), enumValue("HumanoidStateType", next.c_str())});
}

bool isSimulated(lua_State* L, const InstanceRef& humanoid);

void die(lua_State* L, const InstanceRef& humanoid) {
    if (stateOf<HumanoidData>(humanoid).state != "Dead" && humanoidStateEnabled(humanoid, "Dead") &&
        humanoid->isDescendantOf(getService(envOf(L), "Workspace").get()) && !humanoidActs(L, humanoid))
        changeState(L, humanoid, "Dead");
}

void setHealth(lua_State* L, const InstanceRef& humanoid, double health) {
    double max = number(*humanoid, "MaxHealth");
    if (!std::isnan(health))
        health = std::clamp(health, 0.0, std::max(max, 0.0));
    if (health == number(*humanoid, "Health"))
        return;
    setProperty(L, humanoid, "Health", health);
    fire(L, humanoid, "HealthChanged", {health});
    if (health <= 0)
        die(L, humanoid);
}

void registerHealth() {
    registerProperty(
        "Humanoid", "Health", [](lua_State* L, const InstanceRef& s) { lua_pushnumber(L, number(*s, "Health")); },
        [](lua_State* L, const InstanceRef& s, int idx) {
            if (lua_type(L, idx) != LUA_TNUMBER)
                raiseError(L, std::string("Unable to assign property Health. float expected, got ") + luaL_typename(L, idx));
            setHealth(L, s, float(lua_tonumber(L, idx)));
        });
    registerPropertyHook("Humanoid", "MaxHealth", [](lua_State* L, const InstanceRef& s, const Variant&) {
        fire(L, s, "HealthChanged", {number(*s, "Health")});
    });
}

bool shielded(const InstanceRef& humanoid) {
    if (const InstanceRef root = rootOf(humanoid); root && root->findFirstChildOfClass("ForceField"))
        return true;
    for (InstanceRef at = humanoid->parent.lock(); at && !at->isA("Workspace"); at = at->parent.lock())
        if (at->findFirstChildOfClass("ForceField"))
            return true;
    return false;
}

// by LeakD - leakd.fr
int takeDamage(lua_State* L) {
    InstanceRef humanoid = self(L);
    double amount = checkNumber(L, 2);
    if (!shielded(humanoid))
        setHealth(L, humanoid, number(*humanoid, "Health") - amount);
    return 0;
}

bool isSimulated(lua_State* L, const InstanceRef& humanoid) {
    InstanceRef workspace = getService(envOf(L), "Workspace");
    return rootOf(humanoid) && workspace && humanoid->isDescendantOf(workspace.get());
}

bool isUnknownState(lua_State* L, int idx) {
    return lua_type(L, idx) == LUA_TSTRING && !api::findEnum("HumanoidStateType")->byName(lua_tostring(L, idx));
}

int changeStateMethod(lua_State* L) {
    if (isUnknownState(L, 2))
        return 0;
    const api::EnumItem* state = lua_isnoneornil(L, 2) ? api::findEnum("HumanoidStateType")->byName("None")
                                                       : checkEnum(L, 2, "HumanoidStateType");
    InstanceRef humanoid = self(L);
    if (std::string_view(state->name) == "None" || !isSimulated(L, humanoid) || !humanoidStateEnabled(humanoid, state->name))
        return 0;
    if (std::string_view(state->name) == "Dead") {
        setHealth(L, humanoid, 0);
        die(L, humanoid);
    } else if (humanoidActs(L, humanoid)) {
        stateOf<HumanoidData>(humanoid).asked = state->name;
    } else {
        changeState(L, humanoid, state->name);
    }
    return 0;
}

int getState(lua_State* L) {
    InstanceRef humanoid = self(L);
    const std::string& state = stateOf<HumanoidData>(humanoid).state;
    bool dead = state == "Dead";
    const char* told = flag(*humanoid, "EvaluateStateMachine") ? state.c_str() : "FallingDown";
    dt::push(L, enumValue("HumanoidStateType", dead ? "Dead" : isSimulated(L, humanoid) ? told : "None"));
    return 1;
}

// leakd.fr
int setStateEnabled(lua_State* L) {
    InstanceRef humanoid = self(L);
    bool enabled = optBool(L, 3);
    if (isUnknownState(L, 2))
        return 0;
    const api::EnumItem* state = checkEnum(L, 2, "HumanoidStateType");
    if (std::string_view(state->name) == "None")
        return 0;
    std::vector<std::string>& off = stateOf<HumanoidData>(humanoid).disabled;
    std::erase(off, state->name);
    if (!enabled)
        off.push_back(state->name);
    if (isSimulated(L, humanoid))
        humanoidActs(L, humanoid);
    fire(L, humanoid, "StateEnabledChanged", {enumValue("HumanoidStateType", state->name), enabled});
    return 0;
}

int getStateEnabled(lua_State* L) {
    if (isUnknownState(L, 2)) {
        lua_pushboolean(L, 1);
        return 1;
    }
    const api::EnumItem* state = checkEnum(L, 2, "HumanoidStateType");
    const std::vector<std::string>& off = stateOf<HumanoidData>(self(L)).disabled;
    lua_pushboolean(L, std::find(off.begin(), off.end(), state->name) == off.end());
    return 1;
}

int arrive(lua_State* L) {
    InstanceRef humanoid = toInstance(L, lua_upvalueindex(1));
    const float* target = lua_tovector(L, lua_upvalueindex(2));
    if (!humanoid || humanoid->destroyed || stateOf<HumanoidData>(humanoid).move != lua_tointeger(L, lua_upvalueindex(3)))
        return 0;
    if (InstanceRef root = rootOf(humanoid)) {
        CFrame cf = partCFrame(*root);
        cf.position = {target[0], cf.position.y, target[2]};
        movePart(L, root, cf);
    }
    fire(L, humanoid, "MoveToFinished", {true});
    return 0;
}

int moveTo(lua_State* L) {
    InstanceRef humanoid = self(L);
    Vector3 target = checkVector(L, 2);
    const InstanceRef part = lua_isnoneornil(L, 3) ? nullptr : checkClass(L, 3, "BasePart");
    HumanoidData& data = stateOf<HumanoidData>(humanoid);
    setProperty(L, humanoid, "WalkToPoint", target);
    setProperty(L, humanoid, "WalkToPart", part);
    InstanceRef root = rootOf(humanoid);
    double distance = 0;
    if (root) {
        Vector3 delta = math::sub(target, partCFrame(*root).position);
        distance = std::sqrt(double(delta.x) * delta.x + double(delta.z) * delta.z);
    }
    double speed = number(*humanoid, "WalkSpeed");
    Env& env = envOf(L);
    if (isSimulated(L, humanoid)) {
        ++data.move;
        walkTo(L, humanoid, target, part);
        return 0;
    }
    pushInstance(env.L, humanoid);
    lua_pushvector(env.L, target.x, target.y, target.z);
    lua_pushinteger(env.L, ++data.move);
    delayCall(env, speed > 0 ? std::min(8.0, distance / speed) : 8.0, arrive, 3);
    return 0;
}

// by Prostone
int moveDirection(lua_State* L) {
    Vector3 direction = checkVector(L, 2);
    if (optBool(L, 3))
        direction = seenFrom(L, direction);
    float length = math::magnitude(direction);
    setProperty(L, self(L), "MoveDirection", length > 1 ? math::scale(direction, 1 / length) : direction);
    return 0;
}

int getMoveVelocity(lua_State* L) {
    InstanceRef humanoid = self(L);
    dt::push(L, math::scale(vectorOf(*humanoid, "MoveDirection"), float(number(*humanoid, "WalkSpeed"))));
    return 1;
}

void platformStands(lua_State* L, const InstanceRef& humanoid, const Variant& value) {
    const bool on = std::get_if<bool>(&value) && std::get<bool>(value);
    if (isSimulated(L, humanoid) && !humanoidActs(L, humanoid) && humanoidState(humanoid) != "Dead" &&
        on != (humanoidState(humanoid) == "PlatformStanding"))
        changeState(L, humanoid, on ? "PlatformStanding" : "Running");
}

void sits(lua_State* L, const InstanceRef& humanoid, const Variant& value) {
    const bool on = std::get<bool>(value);
    if (!on && !seatAtWork() && link(*humanoid, "SeatPart"))
        return leaveSeat(L, humanoid);
    if (seatAtWork() || link(*humanoid, "SeatPart") || !isSimulated(L, humanoid) || (on && !humanoidStateEnabled(humanoid, "Seated"))
        || humanoidActs(L, humanoid) || humanoidState(humanoid) == "Dead" || on == (humanoidState(humanoid) == "Seated"))
        return;
    changeState(L, humanoid, on ? "Seated" : "Running");
}

void getMoveDirection(lua_State* L, const InstanceRef& humanoid) {
    const Vector3 way = vectorOf(*humanoid, "MoveDirection");
    const float length = math::magnitude(way);
    dt::push(L, length > 0 ? math::scale(way, 1 / length) : way);
}

void walksTo(lua_State* L, const InstanceRef& humanoid, const Variant& value) {
    if (const Vector3* point = std::get_if<Vector3>(&value); point && isSimulated(L, humanoid))
        walkTo(L, humanoid, *point, link(*humanoid, "WalkToPart"));
}

void putAway(lua_State* L, const InstanceRef& model) {
    InstanceRef backpack;
    for (const InstanceRef& player : childrenOfClass(getService(envOf(L), "Players"), "Player"))
        if (link(*player, "Character") == model)
            backpack = player->findFirstChild("Backpack");
    for (const InstanceRef& tool : childrenOfClass(model, "Tool"))
        setParent(L, tool, backpack);
}

// made by Prostone - leakd.fr
int equipTool(lua_State* L) {
    InstanceRef humanoid = self(L);
    InstanceRef tool = checkObject(L, 2);
    InstanceRef model = humanoid->parent.lock();
    if (!tool->isA("Tool") || !model || tool->parent.lock() == model)
        return 0;
    putAway(L, model);
    setParent(L, tool, model);
    return 0;
}

int unequipTools(lua_State* L) {
    if (const InstanceRef model = self(L)->parent.lock())
        putAway(L, model);
    return 0;
}

int getAccessories(lua_State* L) {
    pushInstances(L, childrenOfClass(self(L)->parent.lock(), "Accoutrement"));
    return 1;
}

int addAccessory(lua_State* L) {
    InstanceRef humanoid = self(L);
    InstanceRef accessory = checkObject(L, 2);
    if (!accessory->isA("Accoutrement"))
        raiseError(L, "AddAccessory should be passed a valid Accessory object.");
    if (InstanceRef model = humanoid->parent.lock())
        setParent(L, accessory, model);
    return 0;
}

int getAppliedDescription(lua_State* L) {
    InstanceRef current = self(L)->findFirstChildOfClass("HumanoidDescription");
    return push(L, current ? cloneTree(L, current) : make(envOf(L), nullptr, "HumanoidDescription"));
}

int getTeams(lua_State* L) {
    pushInstances(L, childrenOfClass(self(L), "Team"));
    return 1;
}

int getTeamPlayers(lua_State* L) {
    InstanceRef team = self(L);
    if (const InstanceRef holder = team->parent.lock(); !holder || !holder->isA("Teams"))
        raiseError(L, "Team:GetPlayers() failed because team must be a child of the Teams service");
    std::vector<InstanceRef> out;
    InstanceRef players = getService(envOf(L), "Players");
    for (const InstanceRef& p : childrenOfClass(players, "Player"))
        if (link(*p, "Team") == team)
            out.push_back(p);
    pushInstances(L, out);
    return 1;
}

// LeakD Env Logger
int colorOf(const Instance& inst) {
    const Variant color = getProperty(inst, "TeamColor");
    const BrickColor* brick = std::get_if<BrickColor>(&color);
    return brick ? brick->number : -1;
}

InstanceRef teamOf(Env& env, int color) {
    for (const InstanceRef& team : childrenOfClass(getService(env, "Teams"), "Team"))
        if (colorOf(*team) == color)
            return team;
    return nullptr;
}

bool joinTeam(lua_State* L, const InstanceRef& player, Variant& value) {
    const InstanceRef* given = std::get_if<InstanceRef>(&value);
    const InstanceRef team = given ? *given : nullptr, before = link(*player, "Team");
    PlayerData& data = stateOf<PlayerData>(player);
    if (!data.teaming) {
        if (const InstanceRef holder = team ? team->parent.lock() : nullptr; team && (!holder || !holder->isA("Teams")))
            raiseError(L, "Setting Player.Team failed because team must be a child of the Teams service");
        struct Guard {
            bool& on;
            ~Guard() { on = false; }
        } guard{data.teaming = true};
        if (team)
            setProperty(L, player, "TeamColor", getProperty(*team, "TeamColor"));
        setProperty(L, player, "Neutral", !team);
    }
    if (before == team)
        return false;
    if (before)
        fire(L, before, "PlayerRemoved", {player});
    if (team)
        fire(L, team, "PlayerAdded", {player});
    return true;
}

void findTeam(lua_State* L, const InstanceRef& player) {
    PlayerData& data = stateOf<PlayerData>(player);
    if (data.teaming)
        return;
    InstanceRef team;
    if (!flag(*player, "Neutral")) {
        const InstanceRef before = link(*player, "Team"), holder = before ? before->parent.lock() : nullptr;
        const int color = colorOf(*player);
        team = holder && holder->isA("Teams") && colorOf(*before) == color ? before : teamOf(envOf(L), color);
    }
    data.teaming = true;
    setProperty(L, player, "Team", team);
    data.teaming = false;
}

// by LeakD
void teamAsked(lua_State* L, const InstanceRef& player, const Variant&) { findTeam(L, player); }

void teamRecolored(lua_State* L, const InstanceRef&, const Variant&) { teamMoved(L); }

bool inUse(const InstanceRef& tool) {
    const InstanceRef holder = tool->parent.lock();
    return flag(*tool, "Enabled") && holder && holder->findFirstChildOfClass("Humanoid");
}

int activate(lua_State* L) {
    if (const InstanceRef tool = self(L); inUse(tool))
        fire(L, tool, "Activated");
    return 0;
}

int deactivate(lua_State* L) {
    if (const InstanceRef tool = self(L); inUse(tool))
        fire(L, tool, "Deactivated");
    return 0;
}

}

InstanceRef playerMouse(Env& env) {
    const InstanceRef player = localPlayer(env);
    return player ? mouseOf(env, player) : nullptr;
}

std::string humanoidState(const InstanceRef& humanoid) { return stateOf<HumanoidData>(humanoid).state; }

std::string humanoidAsked(const InstanceRef& humanoid) { return std::exchange(stateOf<HumanoidData>(humanoid).asked, {}); }

void setHumanoidState(lua_State* L, const InstanceRef& humanoid, const char* state) {
    if (humanoidStateEnabled(humanoid, state))
        changeState(L, humanoid, state);
}

void teamMoved(lua_State* L) {
    for (const InstanceRef& player : childrenOfClass(getService(envOf(L), "Players"), "Player"))
        findTeam(L, player);
}

namespace {

InstanceRef handleOf(const InstanceRef& tool) {
    const InstanceRef handle = tool->findFirstChild("Handle");
    return handle && handle->isA("BasePart") ? handle : nullptr;
}

// Discord: prostone_hel - leakd.fr
InstanceRef gripOf(const InstanceRef& tool, const InstanceRef& model) {
    const InstanceRef handle = handleOf(tool);
    for (const char* name : {"RightHand", "Right Arm"})
        if (const InstanceRef hand = model && handle ? model->findFirstChild(name) : nullptr)
            for (const InstanceRef& child : hand->children)
                if (child->name == "RightGrip" && child->isA("Weld") && link(*child, "Part1") == handle)
                    return child;
    return nullptr;
}

void grip(lua_State* L, const InstanceRef& tool, const InstanceRef& model) {
    const InstanceRef handle = handleOf(tool);
    InstanceRef hand = model->findFirstChild("RightHand");
    if (!hand)
        hand = model->findFirstChild("Right Arm");
    if (!handle || !hand || !hand->isA("BasePart"))
        return;
    const InstanceRef weld = make(envOf(L), nullptr, "Weld", "RightGrip"), at = hand->findFirstChild("RightGripAttachment");
    setProperty(L, weld, "C0", at && at->isA("Attachment") ? cframeOf(*at, "CFrame") : CFrame{});
    setProperty(L, weld, "C1", cframeOf(*tool, "Grip"));
    setProperty(L, weld, "Part0", hand);
    setProperty(L, weld, "Part1", handle);
    setParent(L, weld, hand);
}

void gripMoved(lua_State* L, const InstanceRef& tool, const Variant& value) {
    if (const InstanceRef weld = gripOf(tool, tool->parent.lock()))
        writeProperty(L, weld, "C1", value);
}

}

void toolMoved(lua_State* L, const InstanceRef& tool, const InstanceRef& from, const InstanceRef& to) {
    const InstanceRef player = localPlayer(envOf(L)), mine = player ? link(*player, "Character") : nullptr;
    const auto isCharacter = [](const InstanceRef& model) { return model && model->isA("Model") && model->findFirstChildOfClass("Humanoid"); };
    const InstanceRef actions = getService(envOf(L), "ContextActionService");
    if (const InstanceRef weld = gripOf(tool, from))
        destroy(L, weld);
    const bool works = !flag(*tool, "RequiresHandle") || handleOf(tool);
    if (works && isCharacter(to))
        grip(L, tool, to);
    if (!works)
        return;
    if (isCharacter(from)) {
        fire(L, tool, "Unequipped");
        if (from == mine)
            fire(L, actions, "LocalToolUnequipped", {tool});
    }
    if (isCharacter(to)) {
        fire(L, tool, "Equipped", {to == mine ? mouseOf(envOf(L), player) : InstanceRef{}});
        if (to == mine)
            fire(L, actions, "LocalToolEquipped", {tool});
    }
}

// by LeakD - leakd.fr
InstanceRef detectorAt(lua_State* L, const InstanceRef& mouse, const InstanceRef& model) {
    pushProperty(L, mouse, "Target");
    const InstanceRef part = toInstance(L, -1), root = model ? model->findFirstChild("HumanoidRootPart") : nullptr;
    lua_pop(L, 1);
    if (!part || !root)
        return nullptr;
    for (InstanceRef at = part; at && !at->isA("WorldRoot"); at = at->parent.lock())
        if (InstanceRef detector = at->findFirstChildOfClass("ClickDetector")) {
            const Vector3 way = math::sub(cframeOf(*part, "CFrame").position, cframeOf(*root, "CFrame").position);
            return math::magnitude(way) <= number(*detector, "MaxActivationDistance") ? detector : nullptr;
        }
    return nullptr;
}

void worldClicked(lua_State* L, bool left, bool down, bool control) {
    Env& env = envOf(L);
    const InstanceRef player = localPlayer(env), model = character(env);
    if (!player)
        return;
    PlayerData& data = stateOf<PlayerData>(player);
    if (left && down && !control)
        if (const InstanceRef tool = model ? model->findFirstChildOfClass("Tool") : nullptr; tool && flag(*tool, "Enabled")
            && !flag(*tool, "ManualActivationOnly") && (!flag(*tool, "RequiresHandle") || tool->findFirstChild("Handle"))) {
            data.tool = tool;
            fire(L, tool, "Activated");
        }
    if (const InstanceRef tool = data.tool.lock(); left && !down && tool) {
        data.tool.reset();
        fire(L, tool, "Deactivated");
    }
    const InstanceRef detector = detectorAt(L, mouseOf(env, player), model), before = data.clicked[!left].lock();
    data.clicked[!left].reset();
    if (down)
        data.clicked[!left] = detector;
    else if (detector && detector == before)
        fire(L, detector, left ? "MouseClick" : "RightMouseClick", {player});
}

void worldHovered(lua_State* L) {
    Env& env = envOf(L);
    const InstanceRef player = localPlayer(env);
    const auto hovers = [](const std::weak_ptr<Signal>& weak) {
        const SignalRef signal = weak.lock();
        return signal && signal->name.starts_with("MouseHover");
    };
    if (!player || std::none_of(env.connectedSignals.begin(), env.connectedSignals.end(), hovers))
        return;
    PlayerData& data = stateOf<PlayerData>(player);
    const InstanceRef before = data.hovered.lock(), now = detectorAt(L, mouseOf(env, player), character(env));
    if (before == now)
        return;
    data.hovered = now;
    if (before)
        fire(L, before, "MouseHoverLeave", {player});
    if (now)
        fire(L, now, "MouseHoverEnter", {player});
}

// leakd.fr
void jumpRequested(lua_State* L) {
    const InstanceRef model = character(envOf(L)), humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
    if (!model)
        return;
    fire(L, getService(envOf(L), "UserInputService"), "JumpRequest");
    if (humanoid)
        setProperty(L, humanoid, "Jump", true);
}

Vector3 seenFrom(lua_State* L, const Vector3& direction);

static bool steer(lua_State* L) {
    const InstanceRef player = localPlayer(envOf(L)), model = character(envOf(L));
    const InstanceRef humanoid = model ? model->findFirstChildOfClass("Humanoid") : nullptr;
    if (!player)
        return false;
    PlayerData& data = stateOf<PlayerData>(player);
    const auto held = [&](const char* key, const char* other) { return float(data.steering.count(key) || data.steering.count(other)); };
    const Vector3 way{held("D", "D") - held("A", "A"), 0, held("S", "Down") - held("W", "Up")};
    const float length = math::magnitude(way);
    if (humanoid)
        setProperty(L, humanoid, "MoveDirection", length > 0 ? seenFrom(L, math::scale(way, 1 / length)) : Vector3{});
    if (const InstanceRef seat = humanoid ? link(*humanoid, "SeatPart") : nullptr; seat && seat->isA("VehicleSeat")) {
        writeProperty(L, seat, "ThrottleFloat", double(-way.z));
        writeProperty(L, seat, "SteerFloat", double(way.x));
    }
    data.steers = !data.steering.empty();
    return data.steers;
}

void steeringKey(lua_State* L, const std::string& key, bool down) {
    static const std::set<std::string> known{"W", "A", "S", "D", "Up", "Down"};
    const InstanceRef player = localPlayer(envOf(L));
    if (!player || !known.count(key))
        return;
    PlayerData& data = stateOf<PlayerData>(player);
    if (down)
        data.steering.insert(key);
    else if (!data.steering.erase(key))
        return;
    if (std::exchange(data.steers, true))
        return;
    envOf(L).scheduler->addFrameHook([](lua_State* main) { return steer(main); });
}

// by Prostone
std::string knownName(Env& env, double id) {
    const InstanceRef player = localPlayer(env);
    if (!player)
        return {};
    const std::map<double, std::string>& names = stateOf<PlayerData>(player).names;
    const auto it = names.find(id);
    return it == names.end() ? std::string() : it->second;
}

void inputSeen(Env& env) {
    if (const InstanceRef player = localPlayer(env)) {
        PlayerData& data = stateOf<PlayerData>(player);
        data.lastInput = env.scheduler->time();
        data.idleAt = data.lastInput + 120;
    }
}

bool humanoidStateEnabled(const InstanceRef& humanoid, const char* state) {
    const std::vector<std::string>& off = stateOf<HumanoidData>(humanoid).disabled;
    return std::find(off.begin(), off.end(), state) == off.end();
}

void changeHealth(lua_State* L, const InstanceRef& humanoid, double health) {
    setHealth(L, humanoid, health);
}

void openPlayers(Env& env) {
    env.scheduler->addAmbient(std::make_shared<Idling>(env));
    registerHealth();
    keepConstructor(env, &kUserConstructor, "User", "fromId");
    lua_newtable(env.L);
    lua_rawsetp(env.L, LUA_REGISTRYINDEX, &kUsers);
    registerProperty("Player", "User", getUser, setUser);

    registerMethod("Players", "GetPlayers", getPlayers);
    registerMethod("Players", "GetBanHistoryAsync", getBanHistory);
    registerMethod("Players", "GetPlayerFromCharacter", getPlayerFromCharacter);
    registerMethod("Players", "GetPlayerByUserId", getPlayerByUserId);
    registerMethod("Players", "GetUserIdFromNameAsync", getUserIdFromName, finishYield);
    registerMethod("Players", "GetNameFromUserIdAsync", getNameFromUserId, finishYield);
    registerMethod("Players", "GetUserThumbnailAsync", getUserThumbnail, finishYield);
    registerMethod("Players", "CreateHumanoidModelFromDescriptionAsync", createModelFromDescription, finishYield);

    registerMethod("Player", "Kick", kick);
    registerMethod("Player", "LoadCharacterAsync", loadCharacter);
    registerMethod("Player", "GetNetworkPing", getNetworkPing);
    registerMethod("Player", "DistanceFromCharacter", distanceFromCharacter);
    registerMethod("Player", "GetMouse", getMouse);
    registerMethod("Player", "GetJoinData", getJoinData);
    registerMethod("Player", "HasAppearanceLoaded", hasAppearanceLoaded);

// made by Prostone - leakd.fr
    registerMethod("Humanoid", "TakeDamage", takeDamage);
    registerMethod("Humanoid", "ChangeState", changeStateMethod);
    registerMethod("Humanoid", "GetState", getState);
    registerMethod("Humanoid", "SetStateEnabled", setStateEnabled);
    registerMethod("Humanoid", "GetStateEnabled", getStateEnabled);
    registerMethod("Humanoid", "MoveTo", moveTo);
    registerMethod("Humanoid", "Move", moveDirection);
    registerMethod("Humanoid", "GetMoveVelocity", getMoveVelocity);
    registerMethod("Humanoid", "EquipTool", equipTool);
    registerMethod("Humanoid", "UnequipTools", unequipTools);
    registerMethod("Humanoid", "GetAccessories", getAccessories);
    registerMethod("Humanoid", "AddAccessory", addAccessory);
    registerMethod("Humanoid", "GetAppliedDescription", getAppliedDescription);

    registerMethod("Teams", "GetTeams", getTeams);
    registerMethod("Team", "GetPlayers", getTeamPlayers);
    registerPropertyRule("Player", "Team", joinTeam);
    registerPropertyHook("Player", "TeamColor", teamAsked);
    registerPropertyHook("Player", "Neutral", teamAsked);
    registerPropertyHook("Humanoid", "WalkToPoint", walksTo);
    registerProperty("Humanoid", "MoveDirection", getMoveDirection, nullptr);
    registerPropertyHook("Team", "TeamColor", teamRecolored);
    registerPropertyHook("Humanoid", "PlatformStand", platformStands);
    registerPropertyHook("Humanoid", "Sit", sits);
    registerPropertyHook("Tool", "Grip", gripMoved);
    registerMethod("Tool", "Activate", activate);
    registerMethod("Tool", "Deactivate", deactivate);
}

}
