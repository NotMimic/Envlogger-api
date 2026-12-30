// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/services/services.h"
#include "exec/exec.h"
#include "exec/system/crypto.h"

#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rbx::exec::closures {
namespace {

char kLoadedKey;
char kGameThreadsKey;
lua_CFunction gRequire = nullptr;

void serialise(const Proto* p, std::string& out) {
    auto raw = [&](const void* data, size_t size) { out.append(static_cast<const char*>(data), size); };
    out += char(p->numparams);
    out += char(p->is_vararg);
    out += char(p->nups);
    for (int i = 0; i < p->sizek; ++i) {
        const TValue* k = &p->k[i];
        out += char(ttype(k));
        if (ttisboolean(k)) {
            out += char(bvalue(k));
        } else if (ttisnumber(k)) {
            double n = nvalue(k);
            raw(&n, sizeof n);
        } else if (ttisvector(k)) {
            raw(vvalue(k), sizeof(float) * 3);
        } else if (ttisstring(k)) {
            uint32_t len = uint32_t(tsvalue(k)->len);
            raw(&len, sizeof len);
            raw(svalue(k), len);
        }
    }
    raw(p->code, size_t(p->sizecode) * sizeof(Instruction));
}

// by Prostone
std::string sha384(std::string_view data) {
    namespace crypto = system::crypto;
    return crypto::hex(crypto::digest(crypto::Hash::Sha384, data));
}

Closure* luaFunctionArgument(lua_State* L) {
    needType(L, 1, LUA_TFUNCTION);
    return pushCode(L, 1);
}

int getfunctionhash(lua_State* L) {
    const Closure* function = luaFunctionArgument(L);
    if (function->isC)
        argumentError(L, 1, "lua closure expected");
    std::string hash = protoHash(L, function->l.p);
    lua_pushlstring(L, hash.data(), hash.size());
    return 1;
}

int dumpbytecode(lua_State* L) {
    const Closure* function = luaFunctionArgument(L);
    if (function->isC)
        return 0;
    std::string dump = dumpProto(function->l.p);
    lua_pushlstring(L, dump.data(), dump.size());
    return 1;
}

InstanceRef scriptArgument(lua_State* L, bool readsOnly = false) {
    InstanceRef script = toInstance(L, 1);
    if (!script) {
        if (lua_isnone(L, 1))
            luaL_error(L, "missing argument #1 (Instance expected)");
        expected(L, 1, "Instance");
    }
    if (!script->isA("LuaSourceContainer"))
        expected(L, 1, readsOnly ? "ModuleScript/LocalScript/Script/CoreScript" : "ModuleScript/LocalScript/Script");
    return script;
}

struct ClientScript {
    std::string_view path;
    bool listed, running, loaded;
};
constexpr ClientScript kClientScripts[] = {
    {"Character/Animate", true, true, false},
    {"PlayerScripts/LocalScript", true, true, false},
    {"PlayerScripts/PlayerModule", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule", true, true, true},
    {"PlayerScripts/PlayerModule/CameraModule/BaseCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/BaseOcclusion", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/CameraInput", true, true, true},
    {"PlayerScripts/PlayerModule/CameraModule/CameraToggleStateController", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/CameraUI", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/CameraUtils", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/ClassicCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/Invisicam", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/LegacyCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/MouseLockController", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/OrbitalCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/Poppercam", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/TransparencyController", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/VRBaseCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/VRCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/VRCameraTeleportDetector", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/VRVehicleCamera", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/VehicleCamera", true, true, true},
    {"PlayerScripts/PlayerModule/CameraModule/VehicleCamera/VehicleCameraConfig", false, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/VehicleCamera/VehicleCameraCore", true, false, true},
    {"PlayerScripts/PlayerModule/CameraModule/ZoomController", true, true, true},
    {"PlayerScripts/PlayerModule/CameraModule/ZoomController/Popper", true, true, true},
    {"PlayerScripts/PlayerModule/CommonUtils/CameraWrapper", true, false, true},
    {"PlayerScripts/PlayerModule/CommonUtils/CharacterUtil", true, false, true},
    {"PlayerScripts/PlayerModule/CommonUtils/ConnectionUtil", true, false, true},
    {"PlayerScripts/PlayerModule/CommonUtils/FlagUtil", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule", true, true, true},
    {"PlayerScripts/PlayerModule/ControlModule/AvatarAbilitiesInterface", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/BaseCharacterController", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/ClickToMoveController", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/ClickToMoveDisplay", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/DynamicThumbstick", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/Gamepad", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/Keyboard", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/TouchJump", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/TouchThumbstick", true, false, true},
    {"PlayerScripts/PlayerModule/ControlModule/VehicleController", true, false, true},
    {"PlayerScripts/RbxCharacterSounds", true, true, false},
    {"PlayerScripts/RbxCharacterSounds/AtomicBinding", true, false, true},
};

// made by Prostone - leakd.fr
std::string clientPath(const InstanceRef& script, const std::string& me) {
    std::string path = script->name;
    for (InstanceRef p = script->parent.lock(); p; p = p->parent.lock()) {
        if (p->isA("PlayerScripts"))
            return "PlayerScripts/" + path;
        if (p->isA("Model") && p->findFirstChildOfClass("Humanoid"))
            return p->name == me ? "Character/" + path : std::string();
        path = p->name + "/" + path;
    }
    return {};
}

bool known(lua_State* L, const InstanceRef& script) {
    return script->id < stateOf(L).firstScriptInstance;
}

bool gameOwned(lua_State* L, const InstanceRef& script) {
    return !envOf(L).scriptsRun() && (known(L, script) || script->builtIn);
}

const ClientScript* clientEntry(lua_State* L, const InstanceRef& script) {
    if (!gameOwned(L, script))
        return nullptr;
    const std::string path = clientPath(script, envOf(L).config.player.name);
    for (const ClientScript& entry : kClientScripts)
        if (path == entry.path)
            return &entry;
    return nullptr;
}

constexpr const char* kAnimate = R"lua(local body = script.Parent
local owner = body:FindFirstChildOfClass("Humanoid")
local sets, spoken, manager, watched = {}, {}, nil, {}
local layers = { base = { name = "", speed = 1 }, tool = { name = "", speed = 1 } }
local state = { stance = "Standing", emote = false, air = 0, tool = "None", toolUntil = 0, clock = 0 }

local function wrap(value, limit) return value % limit end
local function clamp(value) return math.clamp(value, 0, 1) end
local function mix(a, b, at) return a + (b - a) * clamp(at) end
local function decode(text, at) return tonumber(string.sub(text, at * 6 + 1, at * 6 + 6), 16) / 16777215 end
local function sample(text, at) return mix(decode(text, at // 1), decode(text, wrap(at // 1 + 1, #text // 6)), at % 1) end
)lua";
constexpr const char* kAnimateRest = R"lua(local function say(text)
	if spoken[text] then return end
	spoken[text] = true
	warn(string.format("[%s] %s", script.Name, text))
end
local function option(name, fallback)
	local value = script:GetAttribute(name)
	return if value == nil then fallback else value
end
local function halt(layer, fade)
	if layer.track then
		layer.track:Stop(fade or 0)
		layer.track:Destroy()
	end
	if layer.marker then layer.marker:Disconnect() end
	local before = layer.name
	layer.name, layer.track, layer.marker, layer.source = "", nil, nil, nil
	return before
end
local function start(layer, source, name, fade, humanoid, reached)
	if layer.source == source then return layer.track end
	halt(layer, fade)
	local animator = humanoid:FindFirstChildOfClass("Animator")
	if not animator then return say("no Animator in " .. humanoid.Name) end
	local ok, track = pcall(animator.LoadAnimation, animator, source)
	if not ok then return say(track) end
	layer.source, layer.name, layer.track = source, name, track
	layer.marker = track.KeyframeReached:Connect(reached)
	track:Play(fade)
	track:AdjustSpeed(layer.speed)
	return track
end
local function pick(name)
	local set = sets[name]
	if not set or #set == 0 then return say("nothing to play for " .. tostring(name)) end
	return set[rollAnimation(name)].anim
end
local function stand(stance, name, fade)
	state.stance = stance
	if name then playAnimation(name, option("Fade" .. stance, fade or 0.1), owner) end
end

function getHeightScale()
	if owner and owner.RigType == Enum.HumanoidRigType.R15 then return math.max(owner.HipHeight, 0.05) / 2 end
	return 1
end
function findExistingAnimationInSet(set, anim)
	for index, entry in set or {} do
		if anim and entry.anim.AnimationId == anim.AnimationId then return index end
	end
	return 0
end
function configureAnimationSet(name, list)
	local set = {}
	local holder = script:FindFirstChild(name)
	for _, child in holder and holder:GetChildren() or {} do
		if child:IsA("Animation") and findExistingAnimationInSet(set, child) == 0 then
			table.insert(set, { anim = child, weight = child:GetAttribute("Weight") or 1 })
		end
	end
	for _, id in if #set > 0 then {} else list or {} do
		local made = Instance.new("Animation")
		made.Name, made.AnimationId = name, "rbxassetid://" .. id
		table.insert(set, { anim = made, weight = 1 })
	end
	sets[name] = set
end
function scriptChildModified(child)
	if sets[child.Name] then configureAnimationSet(child.Name) end
end
function rollAnimation(name)
	local total, set = 0, sets[name] or {}
	for _, entry in set do total += entry.weight end
	local at = math.random() * total
	for index, entry in set do
		at -= entry.weight
		if at <= 0 then return index end
	end
	return 1
end
function setAnimationSpeed(speed)
	layers.base.speed = speed
	if layers.base.track then layers.base.track:AdjustSpeed(speed) end
end
function keyFrameReachedFunc(frame)
	if frame ~= "End" then return end
	if state.emote then
		state.emote = false
		return stand("Standing", "idle", 0.15)
	end
	playAnimation(layers.base.name, 0.15, owner)
end
function toolKeyFrameReachedFunc(frame)
	if frame == "End" then playToolAnimation(layers.tool.name, 0, owner) end
end
function playAnimation(name, fade, humanoid)
	local source = pick(name)
	if source then
		start(layers.base, source, name, fade, humanoid, keyFrameReachedFunc)
		state.emote = false
	end
end
function playEmote(anim, fade, humanoid)
	state.emote = start(layers.base, anim, anim.Name, fade, humanoid, keyFrameReachedFunc) ~= nil
end
function playToolAnimation(name, fade, humanoid, priority)
	local source = pick(name)
	local track = source and start(layers.tool, source, name, fade, humanoid, toolKeyFrameReachedFunc)
	if track and priority then track.Priority = priority end
end
function stopToolAnimations()
	return halt(layers.tool)
end
function stopAllAnimations()
	local before = halt(layers.base)
	state.emote = false
	return if before == "" then "idle" else before
end
function onRunning(speed)
	if speed <= 0.75 * getHeightScale() then return if state.emote then nil else stand("Standing", "idle", 0.2) end
	stand("Running", if speed > 10 then "run" else "walk", 0.2)
	setAnimationSpeed(speed / (16 * getHeightScale()))
end
function onDied() stand("Dead") end
function onJumping()
	state.air = 0.31
	stand("Jumping", "jump")
end
function onClimbing(speed)
	stand("Climbing", "climb")
	setAnimationSpeed(speed / (5 * getHeightScale()))
end
function onGettingUp() stand("GettingUp") end
function onFreeFall() stand("FreeFall", if state.air > 0 then nil else "fall", 0.2) end
function onFallingDown() stand("FallingDown") end
function onSeated() stand("Seated", "sit", 0.5) end
function onPlatformStanding() stand("PlatformStanding") end
function onSwimming(speed)
	local moving = speed > getHeightScale()
	stand(if moving then "Swimming" else "Standing", if moving then "swim" else "swimidle", 0.4)
	setAnimationSpeed(if moving then speed / 10 else 1)
end
function getToolAnim(tool)
	local message = tool:FindFirstChild("toolanim")
	return if message and message:IsA("StringValue") then message else nil
end
function animateTool()
	local kind = string.lower(state.tool)
	playToolAnimation("tool" .. kind, if kind == "none" then 0.1 else 0, owner, Enum.AnimationPriority[if kind == "none" then "Idle" else "Action"])
end
function stepAnimate(now)
	state.air -= now - state.clock
	state.clock = now
	if state.stance == "Dead" then return stopAllAnimations() end
	local tool = body:FindFirstChildOfClass("Tool")
	if not (tool and tool:FindFirstChild("Handle")) then
		state.tool = "None"
		return stopToolAnimations()
	end
	local message = getToolAnim(tool)
	if message then
		state.tool, state.toolUntil = message.Value, now + 0.3
		message.Parent = nil
	elseif now > state.toolUntil then
		state.tool = "None"
	end
	animateTool()
end
function resetManagerListeners()
	for _, connection in watched do connection:Disconnect() end
	table.clear(watched)
end
function teardownManager()
	resetManagerListeners()
	manager = nil
end
function setupManager(found)
	resetManagerListeners()
	manager = found
	watched[1] = found.Destroying:Connect(teardownManager)
	watched[2] = found:GetPropertyChangedSignal("ActiveController"):Connect(function()
		local active = manager and manager.ActiveController
		local handler = active and ({ GroundController = onRunning, AirController = onFreeFall, ClimbController = onClimbing, SwimController = onSwimming })[active.ClassName]
		if handler then handler(owner and owner.WalkSpeed or 0) end
	end)
end
function processIfManagerBelongsToCharacter(found)
	local ours = found:IsA("ControllerManager") and found:IsDescendantOf(body)
	if ours then setupManager(found) end
	return ours
end
function lookForControllerManager()
	for _, found in body:GetDescendants() do
		if found:IsA("ControllerManager") and processIfManagerBelongsToCharacter(found) then return end
	end
end

configureAnimationSet("idle", { 507766666, 507766951 })
configureAnimationSet("walk", { 507777826 })
configureAnimationSet("run", { 507767714 })
configureAnimationSet("swim", { 507784897 })
configureAnimationSet("swimidle", { 507785072 })
configureAnimationSet("jump", { 507765000 })
configureAnimationSet("fall", { 507767968 })
configureAnimationSet("climb", { 507765644 })
configureAnimationSet("sit", { 2506281703 })
configureAnimationSet("toolnone", { 507768375 })
configureAnimationSet("toolslash", { 522635514 })
configureAnimationSet("toollunge", { 522638767 })
)lua";

// LeakD Env Logger
std::string animateSource() {
    constexpr int kJoints = 38;
    auto curve = [](uint32_t seed, size_t length) {
        std::string out;
        for (uint32_t x = seed * 7919 + 12345; out.size() < length;) {
            x = x * 1103515245 + 12345;
            char digits[8];
            std::snprintf(digits, sizeof digits, "%06x", (x >> 8) & 0xffffff);
            out += digits;
        }
        out.resize(length);
        return out;
    };
    std::string out = std::string(kAnimate) + "local function curves()\n\treturn {\n";
    for (int i = 0; i < kJoints; ++i)
        out += "\t\tJoint" + std::to_string(i + 1) + " = \"" + curve(i, i ? 240 : 932) + "\",\n";
    return out + "\t\t\"" + curve(kJoints, 240) + "\",\n\t}\nend\n" + kAnimateRest;
}

std::string standInSource(const Instance& script) {
    if (script.name == "Animate" && script.isA("LocalScript"))
        return animateSource();
    std::string id;
    for (char c : script.name.substr(0, 64))
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_')
            id += c;
    if (id.empty() || std::isdigit(static_cast<unsigned char>(id[0])))
        id = "Module" + id;
    std::string head = "local Players = game:GetService(\"Players\")\nlocal RunService = game:GetService(\"RunService\")\n\n";
    if (!script.isA("ModuleScript"))
        return head + "local player = Players.LocalPlayer\nlocal " + id + " = {}\n" + id + ".Player = player\n" + id +
               ".Character = player.Character\n";
    return head + "local " + id + " = {}\n" + id + ".__index = " + id + "\n\nfunction " + id +
           ".new()\n\treturn setmetatable({}, " + id + ")\nend\n\nreturn " + id + "\n";
}

std::string sourceOf(lua_State* L, const InstanceRef& script) {
    if (gameOwned(L, script))
        return standInSource(*script);
    if (!envOf(L).scriptsRun())
        return {};
    Variant value = getProperty(*script, "Source");
    const std::string* source = std::get_if<std::string>(&value);
    return source ? *source : std::string();
}

// by LeakD
std::string bytecodeOf(lua_State* L, const InstanceRef& script) {
    std::string source = sourceOf(L, script);
    if (source.empty())
        return {};
    static const char* kMutableGlobals[] = {"game", "workspace", "_G", "shared", nullptr};
    lua_CompileOptions options{};
    options.optimizationLevel = 1;
    options.debugLevel = 1;
    options.vectorLib = "Vector3";
    options.vectorCtor = "new";
    options.vectorType = "Vector3";
    options.mutableGlobals = kMutableGlobals;
    size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &options, &size);
    std::string out = bytecode && size && bytecode[0] != 0 ? std::string(bytecode, size) : std::string();
    std::free(bytecode);
    return out;
}

void pushStringOrNil(lua_State* L, const std::string& value) {
    if (value.empty())
        lua_pushnil(L);
    else
        lua_pushlstring(L, value.data(), value.size());
}

int getscriptbytecode(lua_State* L) {
    InstanceRef script = scriptArgument(L, true);
    std::string bytecode = bytecodeOf(L, script);
    if (bytecode.empty() && !envOf(L).scriptsRun())
        lua_pushliteral(L, "");
    else
        pushStringOrNil(L, bytecode);
    return 1;
}

int getscripthash(lua_State* L) {
    InstanceRef script = scriptArgument(L, true);
    std::string bytecode = bytecodeOf(L, script);
    pushStringOrNil(L, bytecode.empty() ? std::string() : sha384(bytecode));
    return 1;
}

int getscriptclosure(lua_State* L) {
    InstanceRef script = scriptArgument(L);
    if (!envOf(L).scriptsRun() && !gameOwned(L, script)) {
        if (script->isA("ModuleScript"))
            pushInstance(L, script);
        else
            lua_pushnil(L);
        return 1;
    }
    std::string source = sourceOf(L, script);
    lua_settop(L, 1);
    if (source.empty()) {
        lua_pushnil(L);
        return 1;
    }
    lua_rawcheckstack(L, 4);
    lua_State* co = envOf(L).newScriptThread(L, threadInfo(L).identity);
    pushInstance(co, script);
    lua_setfield(co, LUA_GLOBALSINDEX, "script");
    std::string error;
    bool compiled = compileAndLoad(co, "=" + script->fullName(), source, 0, error);
    if (!gameOwned(L, script))
        codeLoaded(L, "getscriptclosure", script->fullName(), source, compiled ? co : nullptr, error);
    if (!compiled) {
        lua_pushnil(L);
        return 1;
    }
    if (gameOwned(L, script))
        ownStrings(co, -1);
    lua_xmove(co, L, 1);
    setMark(L, Mark::Executor, -1);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int decompile(lua_State* L) {
    std::string out = "-- Decompiled with Potassium's decompiler.\n\n";
    if (InstanceRef script = toInstance(L, 1)) {
        scriptArgument(L, true);
        if (!envOf(L).scriptsRun() && !gameOwned(L, script))
            out = "-- Empty bytecode";
        else
            out += decompiled(L, sourceOf(L, script), INT_MAX);
    } else if (lua_isfunction(L, 1)) {
        const Closure* function = luaFunctionArgument(L);
        int number = 0;
        if (function->isC)
            out += "-- Deserialization failed: \"Parsing Error: Error { input: [], code: Eof }\"";
        else if (const std::string* source = sourceOfFunction(L, function, number))
            out += decompiled(L, *source, number);
        else
            out += "Decompilation failed";
    } else if (lua_type(L, 1) == LUA_TSTRING) {
        out += "Decompilation failed";
    } else {
        scriptArgument(L, true);
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

std::vector<InstanceRef> gameScripts(Env& env) {
    std::vector<InstanceRef> all, out;
    if (env.game)
        env.game->collectDescendants(all);
    for (const InstanceRef& instance : all) {
        if (!instance->isA("LuaSourceContainer") || instance->isA("CoreScript"))
            continue;
        bool hidden = false, character = false;
        for (InstanceRef p = instance->parent.lock(); p && !hidden; p = p->parent.lock()) {
            hidden = p->isA("CoreGui") || p->isA("CorePackages") || p->isA("ScriptContext") || p->isA("StarterPlayer");
            character = character || (p->isA("Model") && p->findFirstChildOfClass("Humanoid"));
        }
        if (!hidden && !(character && instance->isA("Script") && !instance->isA("LocalScript")))
            out.push_back(instance);
    }
    return out;
}

std::vector<InstanceRef> allScripts(Env& env) {
    std::vector<InstanceRef> out = gameScripts(env);
    if (!env.scriptsRun())
        for (const std::weak_ptr<Instance>& weak : env.instances)
            if (InstanceRef instance = weak.lock())
                if (instance->isA("LuaSourceContainer") && instance->parent.expired())
                    out.push_back(std::move(instance));
    return out;
}

// by LeakD - leakd.fr
void pushInstanceList(lua_State* L, const std::vector<InstanceRef>& instances) {
    lua_createtable(L, int(instances.size()), 0);
    int n = 0;
    for (const InstanceRef& instance : instances) {
        pushInstance(L, instance);
        lua_rawseti(L, -2, ++n);
    }
}

bool playerScript(const InstanceRef& script) {
    if (script->isA("CoreScript") || (script->isA("Script") && !script->isA("LocalScript")))
        return false;
    for (InstanceRef p = script->parent.lock(); p; p = p->parent.lock())
        if (p->isA("CoreGui") || p->isA("CorePackages") || p->isA("ScriptContext"))
            return false;
    return true;
}

enum class Listing { Scripts, Running, Loaded };

std::vector<InstanceRef> clientScripts(lua_State* L, Listing listing) {
    Env& env = envOf(L);
    std::vector<InstanceRef> all, out;
    if (env.game)
        env.game->collectDescendants(all);
    for (const InstanceRef& script : all) {
        if (!script->isA("LuaSourceContainer") || !(known(L, script) || script->builtIn))
            continue;
        const ClientScript* entry = clientEntry(L, script);
        bool listed = entry && (listing == Listing::Scripts ? entry->listed
                                   : listing == Listing::Running ? entry->running
                                                                 : entry->loaded);
        if (!listed && listing == Listing::Scripts && isInstanceCached(L, *script))
            listed = playerScript(script);
        if (listed)
            out.push_back(script);
    }
    return out;
}

std::vector<InstanceRef> requiredSince(lua_State* L, const std::vector<InstanceRef>& game) {
    std::vector<InstanceRef> out;
    lua_rawcheckstack(L, 2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLoadedKey);
    for (int i = 1, count = lua_objlen(L, -1); i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        InstanceRef module = toInstance(L, -1);
        lua_pop(L, 1);
        if (module && std::find(game.begin(), game.end(), module) == game.end())
            out.push_back(module);
    }
    lua_pop(L, 1);
    return out;
}

// leakd.fr
int getscripts(lua_State* L) {
    lua_settop(L, 0);
    if (envOf(L).scriptsRun()) {
        pushInstanceList(L, allScripts(envOf(L)));
        return 1;
    }
    std::vector<InstanceRef> list = clientScripts(L, Listing::Scripts);
    for (const InstanceRef& script : allScripts(envOf(L)))
        if (!known(L, script) && !script->builtIn)
            list.push_back(script);
    pushInstanceList(L, list);
    return 1;
}

int getloadedmodules(lua_State* L) {
    lua_settop(L, 0);
    std::vector<InstanceRef> list = clientScripts(L, Listing::Loaded);
    for (InstanceRef& module : requiredSince(L, list))
        list.push_back(std::move(module));
    pushInstanceList(L, list);
    return 1;
}

int getrunningscripts(lua_State* L) {
    std::vector<InstanceRef> running;
    if (!envOf(L).scriptsRun()) {
        lua_settop(L, 0);
        running = clientScripts(L, Listing::Running);
        for (InstanceRef& module : requiredSince(L, clientScripts(L, Listing::Loaded)))
            running.push_back(std::move(module));
        pushInstanceList(L, running);
        return 1;
    }
    for (const InstanceRef& script : gameScripts(envOf(L))) {
        if (!script->isA("LocalScript"))
            continue;
        Variant enabled = getProperty(*script, "Enabled");
        if (const bool* on = std::get_if<bool>(&enabled); on && !*on)
            continue;
        for (InstanceRef p = script->parent.lock(); p; p = p->parent.lock()) {
            bool character = p->isA("Model") && p->findFirstChildOfClass("Humanoid");
            if (p->isA("Player") || p->isA("ReplicatedFirst") || character) {
                running.push_back(script);
                break;
            }
        }
    }
    pushInstanceList(L, running);
    return 1;
}

// by Prostone
void recordLoaded(lua_State* L, const InstanceRef& module) {
    lua_rawcheckstack(L, 4);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLoadedKey);
    pushInstance(L, module);
    lua_pushvalue(L, -1);
    lua_rawget(L, -3);
    if (lua_isnil(L, -1)) {
        lua_pushvalue(L, -2);
        lua_rawseti(L, -4, lua_objlen(L, -4) + 1);
        lua_pushvalue(L, -2);
        lua_pushboolean(L, true);
        lua_rawset(L, -5);
    }
    lua_pop(L, 3);
}

int recordingRequire(lua_State* L) {
    InstanceRef module = toInstance(L, 1);
    bool isModule = module && module->isA("ModuleScript");
    if (isModule && !envOf(L).scriptsRun())
        recordLoaded(L, module);
    int results = gRequire(L);
    if (!isModule)
        return results;
    recordLoaded(L, module);
    return results;
}

bool pushEmptyEnvironment(lua_State* L, const InstanceRef& script) {
    lua_rawcheckstack(L, 6);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLoadedKey);
    pushInstance(L, script);
    lua_rawget(L, -2);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 2);
        return false;
    }
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_createtable(L, 0, 3);
        lua_getref(L, envOf(L).renvRef);
        for (const char* name : {"_G", "shared"}) {
            lua_rawgetfield(L, -1, name);
            lua_rawsetfield(L, -3, name);
        }
        lua_pop(L, 1);
        pushInstance(L, script);
        lua_rawsetfield(L, -2, "script");
        pushInstance(L, script);
        lua_pushvalue(L, -2);
        lua_rawset(L, -4);
    } else {
        lua_remove(L, -2);
        return true;
    }
    lua_remove(L, -2);
    return true;
}

// made by Prostone - leakd.fr
lua_State* pushGameThread(lua_State* L, const InstanceRef& script) {
    lua_rawcheckstack(L, 5);
    const ClientScript* entry = clientEntry(L, script);
    if (!entry || !entry->running) {
        lua_pushnil(L);
        return nullptr;
    }
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kGameThreadsKey);
    pushInstance(L, script);
    lua_rawget(L, -2);
    if (lua_isthread(L, -1)) {
        lua_remove(L, -2);
        return lua_tothread(L, -1);
    }
    lua_pop(L, 1);
    lua_State* co = lua_newthread(L);
    setMark(L, Mark::Foreign, -1);
    pushInstance(L, script);
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);
    lua_remove(L, -2);
    ThreadInfo& info = threadInfo(co);
    info.identity = 2;
    info.script = script;
    info.internal = true;
    lua_createtable(co, 0, 3);
    lua_getref(co, envOf(L).renvRef);
    for (const char* name : {"_G", "shared"}) {
        lua_rawgetfield(co, -1, name);
        lua_rawsetfield(co, -3, name);
    }
    lua_createtable(co, 0, 2);
    lua_insert(co, -2);
    lua_rawsetfield(co, -2, "__index");
    lua_pushliteral(co, "The metatable is locked");
    lua_rawsetfield(co, -2, "__metatable");
    lua_setmetatable(co, -2);
    pushInstance(co, script);
    lua_rawsetfield(co, -2, "script");
    lua_replace(co, LUA_GLOBALSINDEX);
    std::string error;
    if (script->name == "Animate" && compileAndLoad(co, "=" + script->fullName(), animateSource(), 0, error)) {
        Recording recording(envOf(L));
        ownStrings(co, -1);
        const std::set<std::string, std::less<>> before = heapStrings(L);
        lua_resume(co, L, 0);
        for (const std::string& text : heapStrings(L))
            if (!before.contains(text))
                ownString(L, text);
    }
    info.internal = false;
    return co;
}

// LeakD Env Logger
int getsenv(lua_State* L) {
    InstanceRef script = scriptArgument(L);
    lua_settop(L, 1);
    lua_rawcheckstack(L, 6);
    if (!envOf(L).scriptsRun()) {
        if (lua_State* co = pushGameThread(L, script)) {
            lua_pushvalue(co, LUA_GLOBALSINDEX);
            lua_xmove(co, L, 1);
            return 1;
        }
        if (!gameOwned(L, script) && script->isA("ModuleScript") && pushEmptyEnvironment(L, script))
            return 1;
        luaL_error(L, "invalid argument #1 to '%s' (inactive script)", std::string(calledName(L)).c_str());
    }
    GcPause pause(L);
    for (GCObject* object : liveObjects(L, {LUA_TFUNCTION})) {
        if (object->cl.isC)
            continue;
        pushObject(L, object);
        if (isGameClosure(L, -1) && !hasMark(L, Mark::Executor, -1)) {
            lua_getfenv(L, -1);
            lua_rawgetfield(L, -1, "script");
            if (toInstance(L, -1) == script) {
                lua_pop(L, 1);
                return 1;
            }
        }
        lua_settop(L, 1);
    }
    luaL_error(L, "invalid argument #1 to '%s' (inactive script)", std::string(calledName(L)).c_str());
}

bool pushScriptThread(lua_State* L, const InstanceRef& script) {
    GcPause pause(L);
    for (GCObject* object : liveObjects(L, {LUA_TTHREAD})) {
        pushObject(L, object);
        if (threadInfo(lua_tothread(L, -1)).script == script)
            return true;
        lua_pop(L, 1);
    }
    return false;
}

int getscriptthread(lua_State* L) {
    InstanceRef script = scriptArgument(L);
    lua_settop(L, 1);
    if (gameOwned(L, script))
        pushGameThread(L, script);
    else if (!pushScriptThread(L, script))
        lua_pushnil(L);
    return 1;
}

// by LeakD
int getscriptfromthread(lua_State* L) {
    needType(L, 1, LUA_TTHREAD);
    pushInstance(L, threadInfo(lua_tothread(L, 1)).script);
    return 1;
}

int getcallingscript(lua_State* L) {
    lua_pushthread(L);
    bool foreign = hasMark(L, Mark::Foreign, -1);
    pushInstance(L, foreign ? threadInfo(L).script : InstanceRef());
    return 1;
}

}

bool pushGameGlobals(lua_State* L, const InstanceRef& script) {
    lua_rawcheckstack(L, 4);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kGameThreadsKey);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    pushInstance(L, script);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    lua_State* co = lua_tothread(L, -1);
    if (co) {
        lua_rawcheckstack(co, 1);
        lua_pushvalue(co, LUA_GLOBALSINDEX);
        lua_xmove(co, L, 1);
        lua_remove(L, -2);
        return true;
    }
    lua_pop(L, 1);
    return false;
}

namespace {

void openScripts(Env& env) {
    lua_State* L = env.L;
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kLoadedKey);
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kGameThreadsKey);
    stateOf(L).firstScriptInstance = env.nextInstanceId;
    lua_getref(L, env.renvRef);
    pushGenv(env);
    for (int table : {lua_gettop(L) - 1, lua_gettop(L)}) {
        lua_rawgetfield(L, table, "require");
        if (lua_iscfunction(L, -1)) {
            Closure* require = closureAt(L, -1);
            if (require->c.f != recordingRequire)
                gRequire = require->c.f;
            require->c.f = recordingRequire;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 2);

// Discord: prostone_hel - leakd.fr
    defineGlobal(env, "getfunctionhash", getfunctionhash);
    defineGlobal(env, "dumpbytecode", dumpbytecode);
    defineGlobal(env, "getscriptbytecode", getscriptbytecode);
    defineGlobal(env, "dumpstring", getscriptbytecode);
    defineGlobal(env, "getscripthash", getscripthash);
    defineGlobal(env, "getscriptclosure", getscriptclosure);
    defineGlobal(env, "getscriptfunction", getscriptclosure);
    defineGlobal(env, "decompile", decompile);
    defineGlobal(env, "getscripts", getscripts);
    defineGlobal(env, "getrunningscripts", getrunningscripts);
    defineGlobal(env, "getloadedmodules", getloadedmodules);
    defineGlobal(env, "getsenv", getsenv);
    defineGlobal(env, "getscriptthread", getscriptthread);
    defineGlobal(env, "getscriptfromthread", getscriptfromthread);
    defineGlobal(env, "getcallingscript", getcallingscript);
}

const exec::Module kModule{openScripts};

}

lua_State* newGameCaller(lua_State* L) {
    Env& env = envOf(L);
    std::vector<InstanceRef> running;
    if (!env.scriptsRun())
        running = clientScripts(L, Listing::Running);
    auto found = std::find_if(running.begin(), running.end(),
        [](const InstanceRef& s) { return s->isA("LocalScript") && s->name != "Animate" && s->name != "RbxCharacterSounds"; });
    lua_rawcheckstack(L, 3);
    lua_State* co = env.newScriptThread(L, 2);
    setMark(L, Mark::Foreign, -1);
    ThreadInfo& info = threadInfo(co);
    info.scope = 0;
    info.script = found != running.end() ? *found : running.empty() ? nullptr : running.front();
    if (info.script) {
        if (lua_State* own = pushGameThread(L, info.script)) {
            lua_rawcheckstack(own, 1);
            lua_pushvalue(own, LUA_GLOBALSINDEX);
            lua_xmove(own, co, 1);
            lua_replace(co, LUA_GLOBALSINDEX);
        }
        lua_pop(L, 1);
    }
    return co;
}

// by LeakD - leakd.fr
bool listedGameScript(lua_State* L, const InstanceRef& script) {
    const ClientScript* entry = clientEntry(L, script);
    return entry && entry->listed;
}

bool ranGameScript(lua_State* L, const InstanceRef& script) {
    return clientEntry(L, script) != nullptr;
}

std::string protoHash(lua_State*, const Proto* proto) {
    std::string contents;
    serialise(proto, contents);
    return sha384(contents);
}

}
