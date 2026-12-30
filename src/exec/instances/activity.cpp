// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"
#include "exec/instances/common.h"

#include "engine/engine.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/services.h"

#include "lua.h"
#include "lualib.h"

#include "lapi.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rbx::services {
void bindGameStep(lua_State* L, const InstanceRef& runService, const std::string& name, double priority);
}

namespace rbx::exec::instances {
namespace {

constexpr const char* kControlModule = R"lua(
local script, character = ...
local Players = game:GetService("Players")
local VRService = game:GetService("VRService")
local humanoid = character:FindFirstChildOfClass("Humanoid")
return function()
	local headset = VRService.VREnabled
	local player = Players.LocalPlayer
	local camera = workspace.CurrentCamera
	local facing = camera.CFrame
	local mounted = VRService.VREnabled
	local state = humanoid:GetState()
end
)lua";

constexpr const char* kCameraModule = R"lua(
local script, character = ...
local Players = game:GetService("Players")
local UserInputService = game:GetService("UserInputService")
local VRService = game:GetService("VRService")
local settings = UserSettings():GetService("UserGameSettings")
local humanoid = character:FindFirstChildOfClass("Humanoid")
local root = character:FindFirstChild("HumanoidRootPart")
local params = RaycastParams.new()
params.FilterType = Enum.RaycastFilterType.Exclude
params.FilterDescendantsInstances = { character }
local corners = { Vector2.new(0, 0), Vector2.new(1, 0), Vector2.new(0, 1), Vector2.new(1, 1) }
return function()
	-- What the camera follows, and how.
	local camera = game.Workspace.CurrentCamera
	local subject = camera.CameraSubject or humanoid
	local seated = subject:IsA("VehicleSeat")
	local skating = subject:IsA("SkateboardPlatform")
	local walking = subject:IsA("Humanoid")
	local state = humanoid:GetState()
	local rig = humanoid.RigType
	local scaling = humanoid.AutomaticScalingEnabled
	local torso = humanoid.RootPart
	local solid = root:IsA("BasePart")
	local height = root.Size
	local place = root.CFrame
	local offset = humanoid.CameraOffset
	-- The player's settings.
	local movement = settings.ComputerMovementMode
	local sensitivity = settings.GamepadCameraSensitivity
	local rotation = settings.RotationType
	local invert = settings:GetCameraYInvertValue()
	local mouse = UserInputService.MouseBehavior
	local headset = VRService.VREnabled
	-- Where the camera is and where it goes.
	local frame = game.Workspace.CurrentCamera.CFrame
	local focus = game.Workspace.CurrentCamera.Focus
	local current = Players.LocalPlayer.Character
	local holder = humanoid.Parent
	state = humanoid:GetState()
	torso = humanoid.RootPart
	place = root.CFrame
	local view = workspace.CurrentCamera
	frame = view.CFrame
	focus = view.Focus
	local lens = view.CoordinateFrame
	subject = workspace.CurrentCamera.CameraSubject
	torso = humanoid.RootPart
	-- What stands between them: a ray through each corner of the screen.
	local screen = workspace.CurrentCamera.ViewportSize
	for _, corner in corners do
		local ray = view:ViewportPointToRay(screen.X * corner.X, screen.Y * corner.Y)
		local result = workspace:Raycast(ray.Origin, ray.Direction * 512, params)
	end
	frame = game.Workspace.CurrentCamera.CFrame
end
)lua";

// by Prostone
constexpr const char* kCharacterSounds = R"lua(
local script, character = ...
local humanoid = character:FindFirstChildOfClass("Humanoid")
local root = character:FindFirstChild("HumanoidRootPart")
local sound = root:FindFirstChild("Running") or root
return function(moving)
	local velocity = root.AssemblyLinearVelocity
	local routed = sound:IsA("AudioPlayer")
	if moving then
		local direction = humanoid.MoveDirection
	end
end
)lua";

constexpr const char* kAnimate = R"lua(
local script, character, track = ...
local humanoid = character:FindFirstChildOfClass("Humanoid")
local dampening = script:FindFirstChild("ScaleDampeningPercent") or script:FindFirstChildOfClass("NumberValue")
local steps = 0
return function(moving, replaced)
	local holder = character.Parent
	if replaced then return end -- the script's own stepAnimate runs instead
	local tool = character:FindFirstChildOfClass("Tool")
	if not moving or not track then
		steps = 0
		return
	end
	-- Walking: each step looks at the track, the speed is fitted to the
	-- character's height about three times a second.
	local looped = track.Looped
	if steps % 3 == 0 and dampening then
		local scaling = humanoid.AutomaticScalingEnabled
		local height = humanoid.HipHeight
		local percent = dampening.Value
	end
	if steps % 9 == 0 then
		local reached = track.KeyframeReached
	end
	steps += 1
end
)lua";

struct Job {
    const char* source;
    const char* module;
    double period;
    std::weak_ptr<Instance> script;
    int factoryRef = 0;
    int functionRef = 0;
    int threadRef = 0;
    double due = 0;
    int errors = 0;
};

// made by Prostone - leakd.fr
constexpr int kMaxReported = 3;
constexpr double kHookWindow = 0.5;

InstanceRef childPath(InstanceRef at, std::string_view path) {
    while (at && !path.empty()) {
        std::string_view name = path.substr(0, path.find('.'));
        path.remove_prefix(std::min(path.size(), name.size() + 1));
        at = at->findFirstChild(name);
    }
    return at;
}

InstanceRef characterOf(const InstanceRef& player) {
    if (!player)
        return nullptr;
    Variant value = getProperty(*player, "Character");
    const InstanceRef* model = std::get_if<InstanceRef>(&value);
    return model ? *model : nullptr;
}

void gameGlobals(lua_State* co, const InstanceRef& script) {
    lua_newtable(co);
    pushInstance(co, script);
    lua_setfield(co, -2, "script");
    lua_newtable(co);
    lua_pushvalue(co, LUA_GLOBALSINDEX);
    lua_setfield(co, -2, "__index");
    lua_pushliteral(co, "The metatable is locked");
    lua_setfield(co, -2, "__metatable");
    lua_setmetatable(co, -2);
    lua_replace(co, LUA_GLOBALSINDEX);
}

class Activity final : public Ambient {
public:
    explicit Activity(Env& env) : env_(env) {
        captureMetamethods();
    }

    void compile(const InstanceRef& player, const InstanceRef& character) {
        lua_State* L = env_.L;
        for (Job& job : jobs_) {
            InstanceRef script = scriptOf(job, player, character);
            if (!script)
                continue;
            lua_rawcheckstack(L, 4);
            int top = lua_gettop(L);
            lua_State* co = lua_newthread(L);
            gameGlobals(co, script);
            std::string error;
            if (compileAndLoad(co, "=" + script->fullName(), job.source, 0, error))
                job.factoryRef = lua_ref(co, -1);
            lua_settop(L, top);
        }
    }

// LeakD Env Logger
    double next(double now) override {
        return noticed() ? now : std::numeric_limits<double>::infinity();
    }

    bool wanted(double now) override {
        if (!env_.config.exploreCallbacks || !noticed())
            return false;
        if (hookedSince_ < 0)
            hookedSince_ = now;
        return now < hookedSince_ + kHookWindow;
    }

    void advance(lua_State*, double now) override {
        if (!noticed())
            return;
        InstanceRef player = services::getService(env_, "Players")->findFirstChildOfClass("Player");
        InstanceRef character = characterOf(player);
        if (!character || character->destroyed)
            return;
        if (character != character_.lock())
            bind(player, character);
        const bool moving = isMoving(character);
        for (Job& job : jobs_) {
            if (env_.expired())
                return;
            if (job.period > 0) {
                if (now < job.due)
                    continue;
                job.due = std::max(job.due + job.period, now);
            }
            const bool replaced = !job.module && pushReplacedStep();
            run(job, moving, replaced);
            if (replaced) {
                runReplacedStep(job, now);
                lua_pop(env_.L, 1);
            }
        }
    }

private:
    bool noticed() {
        if (hooked())
            return true;
        if (!pushReplacedStep())
            return false;
        lua_pop(env_.L, 1);
        return true;
    }

// by LeakD
    bool pushReplacedStep() {
        InstanceRef character = character_.lock();
        if (!character)
            character = characterOf(services::getService(env_, "Players")->findFirstChildOfClass("Player"));
        InstanceRef script = character ? character->findFirstChild("Animate") : nullptr;
        lua_State* L = env_.L;
        if (!script || !closures::pushGameGlobals(L, script))
            return false;
        lua_rawgetfield(L, -1, "stepAnimate");
        lua_remove(L, -2);
        if (lua_isfunction(L, -1)) {
            auto& targets = closures::stateOf(L).targets;
            auto hook = targets.find(lua_topointer(L, -1));
            lua_Debug info = {};
            lua_getinfo(L, -1, "s", &info);
            if ((hook != targets.end() && hook->second.installed) || !info.source || info.source != "=" + script->fullName())
                return true;
        }
        lua_pop(L, 1);
        return false;
    }

    void runReplacedStep(Job& job, double now) {
        lua_State* L = env_.L;
        InstanceRef script = job.script.lock();
        if (!script)
            return;
        auto& targets = closures::stateOf(L).targets;
        auto hook = targets.find(lua_topointer(L, -1));
        const bool hookedStep = hook != targets.end() && hook->second.installed;
        lua_rawcheckstack(L, 2);
        lua_State* co = lua_newthread(L);
        closures::setMark(L, closures::Mark::Foreign, -1);
        ThreadInfo& info = threadInfo(co);
        info.identity = 2;
        info.script = script;
        info.scope = 0;
        info.game = hookedStep;
        lua_rawcheckstack(co, 3);
        lua_xpush(L, co, -2);
        lua_pushnumber(co, now);
        log::Event run;
        if (!hookedStep) {
            stepId_ = stepId_ ? stepId_ : env_.nextCallbackId++;
            info.scope = stepId_;
            run.kind = log::Kind::Enter;
            run.callbackId = stepId_;
            run.target = script->fullName() + ".stepAnimate";
            run.args.push_back(log::capture(co, -1));
            run.synthetic = run.game = true;
            logEvent(co, run);
        }
        env_.scheduler->resume(co, L, 1);
        if (!hookedStep) {
            run.kind = log::Kind::Leave;
            run.args.clear();
            logEvent(co, run);
        }
        lua_pop(L, 1);
    }

// Discord: prostone_hel - leakd.fr
    static bool isMoving(const InstanceRef& character) {
        InstanceRef root = character->findFirstChild("HumanoidRootPart");
        if (!root)
            return false;
        Variant value = getProperty(*root, "AssemblyLinearVelocity");
        const Vector3* v = std::get_if<Vector3>(&value);
        return v && v->x * v->x + v->z * v->z > 0.25f;
    }

    InstanceRef heldTrack() const {
        InstanceRef any;
        for (const std::weak_ptr<Instance>& weak : env_.instances)
            if (InstanceRef track = weak.lock(); track && track->builtIn && track->isA("AnimationTrack")) {
                if (track->name == "WalkAnim")
                    return track;
                any = any ? any : track;
            }
        return any;
    }

    void captureMetamethods() {
        lua_State* L = env_.L;
        lua_rawcheckstack(L, 3);
        pushInstance(L, env_.game);
        lua_getmetatable(L, -1);
        for (size_t i = 0; i < std::size(kMetamethods); ++i) {
            lua_rawgetfield(L, -1, kMetamethods[i]);
            original_[i] = {lua_topointer(L, -1), lua_tocfunction(L, -1)};
            lua_pop(L, 1);
        }
        metatable_ = lua_ref(L, -1);
        lua_pop(L, 2);
    }

    bool hooked() const {
        lua_State* L = env_.L;
        lua_rawcheckstack(L, 2);
        lua_getref(L, metatable_);
        bool changed = false;
        for (size_t i = 0; i < std::size(kMetamethods) && !changed; ++i) {
            lua_rawgetfield(L, -1, kMetamethods[i]);
            changed = lua_topointer(L, -1) != original_[i].first || lua_tocfunction(L, -1) != original_[i].second;
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        return changed;
    }

// by LeakD - leakd.fr
    static InstanceRef scriptOf(const Job& job, const InstanceRef& player, const InstanceRef& character) {
        if (!job.module)
            return character ? character->findFirstChild("Animate") : nullptr;
        return childPath(player ? player->findFirstChild("PlayerScripts") : nullptr, job.module);
    }

    void release(int& ref) {
        if (ref)
            lua_unref(env_.L, ref);
        ref = 0;
    }

    void bind(const InstanceRef& player, const InstanceRef& character) {
        character_ = character;
        lua_State* L = env_.L;
        for (Job& job : jobs_) {
            release(job.functionRef);
            InstanceRef script = scriptOf(job, player, character);
            job.script = script;
            job.errors = 0;
            if (!script || !job.factoryRef)
                continue;
            lua_rawcheckstack(L, 4);
            int top = lua_gettop(L);
            lua_State* co = lua_newthread(L);
            ThreadInfo& info = threadInfo(co);
            info.identity = 2;
            info.script = script;
            info.internal = true;
            lua_getref(co, job.factoryRef);
            lua_getfenv(co, -1);
            pushInstance(co, script);
            lua_rawsetfield(co, -2, "script");
            lua_pop(co, 1);
            pushInstance(co, script);
            pushInstance(co, character);
            pushInstance(co, heldTrack());
            if (lua_pcall(co, 3, 1, 0) == LUA_OK && lua_isfunction(co, -1))
                job.functionRef = lua_ref(co, -1);
            lua_settop(L, top);
        }
    }

    lua_State* thread(Job& job) {
        lua_State* L = env_.L;
        if (job.threadRef) {
            lua_getref(L, job.threadRef);
            lua_State* co = lua_tothread(L, -1);
            lua_pop(L, 1);
            if (co && lua_status(co) != LUA_YIELD && lua_status(co) != LUA_BREAK) {
                lua_resetthread(co);
                return co;
            }
            release(job.threadRef);
        }
        lua_rawcheckstack(L, 2);
        lua_State* co = lua_newthread(L);
        closures::setMark(L, closures::Mark::Foreign, -1);
        job.threadRef = lua_ref(L, -1);
        lua_pop(L, 1);
        return co;
    }

// leakd.fr
    void run(Job& job, bool moving, bool replaced) {
        InstanceRef script = job.script.lock();
        if (!job.functionRef || !script)
            return;
        lua_State* co = thread(job);
        ThreadInfo& info = threadInfo(co);
        info.identity = 2;
        info.script = script;
        info.scope = 0;
        info.game = true;
        info.gameHooks.clear();
        info.yields.clear();
        lua_rawcheckstack(co, 4);
        lua_getref(co, job.functionRef);
        lua_pushboolean(co, moving);
        lua_pushboolean(co, replaced);
        int status = lua_resume(co, env_.L, 2);
        if (status != LUA_OK && status != LUA_YIELD && status != LUA_BREAK && job.errors < kMaxReported) {
            ++job.errors;
            info.game = false;
            info.gameHooks.clear();
            reportUncaughtError(env_, co);
        }
    }

    static constexpr const char* kMetamethods[] = {"__index", "__newindex", "__namecall"};
    Env& env_;
    int metatable_ = 0;
    std::pair<const void*, lua_CFunction> original_[std::size(kMetamethods)]{};
    std::weak_ptr<Instance> character_;
    double hookedSince_ = -1;
    uint32_t stepId_ = 0;
    Job jobs_[4] = {{kControlModule, "PlayerModule.ControlModule", 0}, {kCameraModule, "PlayerModule.CameraModule", 0},
        {kCharacterSounds, "RbxCharacterSounds", 0}, {kAnimate, nullptr, 0.11}};
};

void connect(std::vector<ConnectionRef>& made, const InstanceRef& instance, const char* signal, int count) {
    if (!instance)
        return;
    SignalRef s = instanceSignal(instance, signal);
    for (int i = 0; i < count; ++i) {
        auto connection = std::make_shared<Connection>();
        connection->signal = s;
        connection->foreign = true;
        s->connections.push_back(connection);
        made.push_back(connection);
    }
}

// by Prostone
std::vector<ConnectionRef> connectGameScripts(Env& env, const InstanceRef& player, const InstanceRef& character) {
    std::vector<ConnectionRef> made;
    InstanceRef input = services::getService(env, "UserInputService");
    InstanceRef players = services::getService(env, "Players");
    InstanceRef run = services::getService(env, "RunService");
    InstanceRef humanoid = character ? character->findFirstChildOfClass("Humanoid") : nullptr;
    connect(made, input, "InputBegan", 59);
    connect(made, input, "InputChanged", 53);
    connect(made, input, "InputEnded", 63);
    connect(made, input, "WindowFocused", 2);
    connect(made, input, "TextBoxFocused", 4);
    connect(made, humanoid, "Died", 4);
    connect(made, humanoid, "StateChanged", 2);
    connect(made, player, "CharacterAdded", 18);
    connect(made, player, "Idled", 2);
    connect(made, players, "PlayerAdded", 11);
    connect(made, players, "PlayerRemoving", 12);
    connect(made, run, "RenderStepped", 4);
    connect(made, run, "Stepped", 2);
    return made;
}

void bindGameSteps(Env& env, const InstanceRef& player) {
    lua_State* L = env.L;
    const InstanceRef run = services::getService(env, "RunService");
    std::vector<InstanceRef> all;
    if (const InstanceRef root = player ? player->findFirstChild("PlayerScripts") : nullptr)
        root->collectDescendants(all);
    struct Step {
        const char *module, *name;
        double priority;
    };
    for (const Step& step : {Step{"ControlModule", "ControlScriptRenderstep", 100}, Step{"CameraModule", "cameraRenderUpdate", 200}}) {
        const auto script = std::find_if(all.begin(), all.end(), [&](const InstanceRef& i) { return i->name == step.module && closures::ranGameScript(L, i); });
        if (script == all.end())
            continue;
        lua_rawcheckstack(L, 2);
        lua_State* co = lua_newthread(L);
        ThreadInfo& info = threadInfo(co);
        info.identity = 2;
        info.script = *script;
        gameGlobals(co, closures::listedGameScript(L, *script) ? *script : nullptr);
        std::string error;
        if (compileAndLoad(co, "=" + (*script)->fullName(), "return function(dt) end", 0, error) && lua_pcall(co, 0, 1, 0) == LUA_OK)
            services::bindGameStep(co, run, step.name, step.priority);
        lua_settop(co, 0);
        lua_pop(L, 1);
    }
}

// made by Prostone - leakd.fr
class Keeper {
public:
    explicit Keeper(lua_State* L) : L(L) {
        lua_rawcheckstack(L, 2);
        const int category = L->activememcat;
        lua_setmemcat(L, kInternalMemcat);
        lua_newtable(L);
        lua_setmemcat(L, category);
        ref_ = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    void keep(lua_State* from) {
        lua_rawcheckstack(L, 2);
        lua_getref(L, ref_);
        if (from == L)
            lua_insert(L, -2);
        else
            lua_xmove(from, L, 1);
        lua_rawseti(L, -2, ++count_);
        lua_pop(L, 1);
    }
    void keep(const InstanceRef& instance) {
        if (!instance)
            return;
        pushInstance(L, instance);
        keep(L);
    }

private:
    lua_State* L;
    int ref_ = 0, count_ = 0;
};

struct Kept {
    const char *className, *name;
    int count;
};
constexpr Kept kUnparented[] = {{"BindableEvent", "Event", 6}, {"AnimationTrack", "dance", 3}, {"AnimationTrack", "dance2", 3},
    {"AnimationTrack", "dance3", 3}, {"AnimationTrack", "idle", 2}, {"AnimationTrack", "Animation1", 1},
    {"AnimationTrack", "RunAnim", 1}, {"AnimationTrack", "Swim", 1}, {"AnimationTrack", "SwimIdle", 1},
    {"AnimationTrack", "WalkAnim", 1}, {"AnimationTrack", "cheer", 1}, {"AnimationTrack", "climb", 1},
    {"AnimationTrack", "fall", 1}, {"AnimationTrack", "jump", 1}, {"AnimationTrack", "laugh", 1},
    {"AnimationTrack", "point", 1}, {"AnimationTrack", "sit", 1}, {"AnimationTrack", "toollunge", 1},
    {"AnimationTrack", "toolnone", 1}, {"AnimationTrack", "toolslash", 1}, {"AnimationTrack", "wave", 1},
    {"Animation", "Animation", 1}, {"Animation", "anim", 1}, {"Folder", "Folder", 1}, {"KeyframeSequence", "seq", 1},
    {"Part", "EndWaypoint", 1}, {"Part", "FailureWaypoint", 1}, {"Part", "TrailDot", 1}};
constexpr const char* kMetServices[] = {"AnimationClipProvider", "CollectionService", "ContextActionService", "GroupService",
    "GuiService", "KeyframeSequenceProvider", "Lighting", "PathfindingService", "Players", "RunService", "SoundService",
    "StarterGui", "TweenService", "UserInputService", "VRService", "VirtualUser", "Workspace"};
constexpr int kMetAnimations = 26, kMetSounds = 9;

// LeakD Env Logger
void holdInstances(Env& env, Keeper& keeper, const InstanceRef& player, const InstanceRef& character) {
    lua_State* L = env.L;
    for (const Kept& kept : kUnparented)
        for (int i = 0; i < kept.count; ++i) {
            InstanceRef instance = createInstance(env, kept.className);
            instance->builtIn = true;
            instance->name = kept.name;
            if (instance->isA("AnimationTrack"))
                instance->properties["Looped"] = instance->name == "WalkAnim" || instance->name == "RunAnim" || instance->name == "idle";
            keeper.keep(instance);
        }
    for (const char* name : kMetServices)
        keeper.keep(env.game->findFirstChildOfClass(name));
    keeper.keep(env.game);
    keeper.keep(services::userSettingsObject(env)->findFirstChildOfClass("UserGameSettings"));
    keeper.keep(services::getService(env, "Workspace")->findFirstChildOfClass("Camera"));
    keeper.keep(player);
    std::vector<InstanceRef> below;
    if (player) {
        keeper.keep(player->findFirstChildOfClass("PlayerGui"));
        if (InstanceRef scripts = player->findFirstChild("PlayerScripts"))
            scripts->collectDescendants(below);
    }
    if (character) {
        keeper.keep(character);
        character->collectDescendants(below);
    }
    int animations = 0, sounds = 0;
    for (const InstanceRef& instance : below) {
        InstanceRef parent = instance->parent.lock();
        if (instance->isA("LuaSourceContainer") ? closures::listedGameScript(L, instance)
            : instance->isA("Animation")        ? ++animations <= kMetAnimations
            : instance->isA("Sound")            ? ++sounds <= kMetSounds
                                                : instance->isA("MeshPart") || instance->isA("Humanoid") || instance->isA("Animator") ||
                                                      instance->name == "HumanoidRootPart" || (parent && parent->name == "Animate" && instance->isA("NumberValue")))
            keeper.keep(instance);
    }
}

constexpr int kFunctions = 856, kNamed = 557;
constexpr int kTables = 666;
constexpr int kNativeFunctions = 200;

constexpr const char* kModules = R"lua(
local functions, tables, named = ...
local makers = {
	function(id) local function Enable(on) if on ~= nil then id = on end return id end return Enable end,
	function(id) local function Update(_, dt) return dt and id * dt end return Update end,
	function(id) local function GetValue() return id end return GetValue end,
	function(id) local function OnChanged(value) id = value end return OnChanged end,
	function(id) local function Reset(self) if self then self.Value = id end end return Reset end,
	function(id) local function IsActive(self) return self ~= nil and self.Id == id end return IsActive end,
	function(id) local function OnInputBegan(input, taken) return not taken and input or id end return OnInputBegan end,
	function(id) local function Cleanup(list) if list then table.clear(list) end return id end return Cleanup end,
}
local unnamed = {
	function(id) return function() return id end end,
	function(id) return function(value) if value then id = value end return id end end,
	function(id) return function(list) return list and list[id] end end,
}
local kept, records = table.create(functions), table.create(tables)
for i = 1, functions do
	local from = if i <= named then makers else unnamed
	kept[i] = from[i % #from + 1](i)
end
for i = 1, tables do
	records[i] = { Id = i, Enabled = i % 3 ~= 0 }
end
return kept, records
)lua";

// by LeakD
constexpr const char* kValues = R"lua(
local held = {}
local function hold(count, make)
	for i = 1, count do table.insert(held, make(i)) end
end
-- 100 enums, named one by one (reading them all would keep them all), whose
-- items add up to the recorded 812.
local names = [[
KeyCode UserInputType UserInputState HumanoidStateType Material CameraType CameraMode RotationType
ComputerMovementMode TouchMovementMode ComputerCameraMovementMode TouchCameraMovementMode
DevComputerMovementMode DevTouchMovementMode DevComputerCameraMovementMode DevTouchCameraMovementMode
DevCameraOcclusionMode MouseBehavior RaycastFilterType RenderPriority SavedQualitySetting
ActivePayerStatus EasingDirection PoseEasingStyle PoseEasingDirection PlaybackState AnimationPriority
HumanoidRigType PathStatus PathWaypointAction NormalId Axis PartType SurfaceType Font FontWeight
FontStyle TextXAlignment TextYAlignment TextTruncate ScaleType SizeConstraint AutomaticSize
FillDirection HorizontalAlignment VerticalAlignment SortOrder StartCorner ZIndexBehavior ScreenInsets
SafeAreaCompatibility BorderMode ScreenOrientation OverrideMouseIconBehavior SwipeDirection ModifierKey
PreferredInput UserCFrame VRTouchpad VRTouchpadMode ContextActionResult ContextActionPriority
CoreGuiType MessageType AdornCullingMode MembershipType CreatorType ThumbnailType ThumbnailSize
RollOffMode AdUnitStatus ListenerType PlayerActions ConnectionState AccessModifierType TeleportState
TeleportResult AgeCheckStatus HttpContentType Technology Status CollisionFidelity RenderFidelity
JointCreationMode ActuatorType ActuatorRelativeTo ForceLimitMode AlignType VelocityConstraintMode
ExplosionType HandlesStyle DialogTone DialogPurpose InfoType ProductPurchaseDecision CameraPanMode
ButtonStyle FrameStyle InOut LeftRight]]
for name in string.gmatch(names, "%S+") do
	local enum = Enum[name]
	table.insert(held, enum)
	for _, item in enum:GetEnumItems() do table.insert(held, item) end
end
hold(24, function(i) return Vector2.new(i, i / 2) end)
hold(17, function(i) return CFrame.new(i, 0, -i) end)
hold(7, function() return RaycastParams.new() end)
hold(2, function(i) return TweenInfo.new(i / 10) end)
hold(1, function() return OverlapParams.new() end)
hold(1, function() return UDim2.fromScale(1, 1) end)
hold(1, function() return Color3.new(1, 1, 1) end)
hold(5, function() return newproxy() end)
return held
)lua";
constexpr size_t kHeldConnections = 155;
constexpr int kHeldSignals = 4;
constexpr int kReferences[] = {507, 294, 47, 118};

int referenced(lua_State* L, int type) {
    int n = 0;
    lua_rawcheckstack(L, 3);
    lua_pushnil(L);
    while (lua_next(L, LUA_REGISTRYINDEX)) {
        if (lua_type(L, -2) == LUA_TNUMBER && lua_type(L, -1) == type &&
            (type == LUA_TNUMBER || !closures::isInternalObject(gcvalue(luaA_toobject(L, -1)))))
            ++n;
        lua_pop(L, 1);
    }
    return n;
}

// Discord: prostone_hel - leakd.fr
int gameNative(lua_State*) {
    return 0;
}

void populate(Env& env, Keeper& keeper, const std::vector<ConnectionRef>& connections, const InstanceRef& player,
    const InstanceRef& character) {
    lua_State* L = env.L;
    std::vector<InstanceRef> all, scripts;
    for (const InstanceRef& root : {player ? player->findFirstChild("PlayerScripts") : nullptr, character})
        if (root)
            root->collectDescendants(all);
    for (const InstanceRef& instance : all)
        if (closures::ranGameScript(L, instance))
            scripts.push_back(instance);
    int shares = 0;
    auto share = [](const InstanceRef& script) {
        return script->name == "CameraModule" || script->name == "ControlModule" ? 6 : 1;
    };
    for (const InstanceRef& script : scripts)
        shares += share(script);
    int functions = kFunctions, tables = kTables, named = kNamed;
    int registered = referenced(L, LUA_TFUNCTION), recorded = referenced(L, LUA_TTABLE);
    for (const InstanceRef& script : scripts) {
        int part = share(script);
        int myFunctions = functions * part / shares, myTables = tables * part / shares, myNamed = named * part / shares;
        shares -= part;
        functions -= myFunctions;
        tables -= myTables;
        named -= myNamed;
        lua_rawcheckstack(L, 6);
        int top = lua_gettop(L);
        lua_State* co = lua_newthread(L);
        ThreadInfo& info = threadInfo(co);
        info.identity = 2;
        info.script = script;
        info.internal = true;
        gameGlobals(co, closures::listedGameScript(L, script) ? script : nullptr);
        std::string error;
        if (compileAndLoad(co, "=" + script->fullName(), kModules, 0, error)) {
            lua_pushinteger(co, myFunctions);
            lua_pushinteger(co, myTables);
            lua_pushinteger(co, myNamed);
            if (lua_pcall(co, 3, 2, 0) == LUA_OK) {
                lua_rawcheckstack(co, 4);
                for (int i = 1; i <= myFunctions && registered < kReferences[1]; i += 2, ++registered) {
                    lua_rawgeti(co, -2, i);
                    lua_ref(co, -1);
                    lua_pop(co, 1);
                }
                for (int i = 1; i <= myTables && recorded < kReferences[2]; i += 7, ++recorded) {
                    lua_rawgeti(co, -1, i);
                    lua_ref(co, -1);
                    lua_pop(co, 1);
                }
                keeper.keep(co);
                keeper.keep(co);
            }
        }
        lua_settop(L, top);
    }
    lua_rawcheckstack(L, 6);
    for (int i = referenced(L, LUA_TTHREAD); i < kReferences[0]; ++i) {
        lua_newthread(L);
        lua_ref(L, -1);
        lua_pop(L, 1);
    }
    for (size_t i = 0; i < connections.size() && i < kHeldConnections; ++i) {
        pushConnection(L, connections[i]);
        keeper.keep(L);
    }
    for (int i = 0; i < kHeldSignals; ++i) {
        pushSignal(L, connections.empty() ? nullptr : connections[i * connections.size() / kHeldSignals]->signal.lock());
        keeper.keep(L);
    }
    lua_createtable(L, kNativeFunctions, 0);
    for (int i = 1; i <= kNativeFunctions; ++i) {
        lua_pushcfunction(L, gameNative, nullptr);
        lua_rawseti(L, -2, i);
    }
    keeper.keep(L);
    lua_State* co = lua_newthread(L);
    threadInfo(co).internal = true;
    std::string error;
    if (!scripts.empty() && compileAndLoad(co, "=" + scripts[0]->fullName(), kValues, 0, error)) {
        if (lua_pcall(co, 0, 1, 0) == LUA_OK)
            keeper.keep(co);
    }
    lua_pop(L, 1);
    std::vector<int> places;
    for (int i = referenced(L, LUA_TNUMBER); i < kReferences[3]; ++i) {
        lua_pushboolean(L, true);
        places.push_back(lua_ref(L, -1));
        lua_pop(L, 1);
    }
    for (int place : places)
        lua_unref(L, place);
    lua_gc(L, LUA_GCCOLLECT, 0);
}

// by LeakD - leakd.fr
void openActivity(Env& env) {
    if (!env.config.gameActivity)
        return;
    InstanceRef players = services::getService(env, "Players");
    InstanceRef player = players ? players->findFirstChildOfClass("Player") : nullptr;
    InstanceRef character = characterOf(player);
    std::vector<ConnectionRef> connections = connectGameScripts(env, player, character);
    bindGameSteps(env, player);
    Keeper keeper(env.L);
    holdInstances(env, keeper, player, character);
    populate(env, keeper, connections, player, character);
    auto activity = std::make_shared<Activity>(env);
    activity->compile(player, character);
    env.scheduler->addAmbient(activity);
}

const Module kModule{openActivity, 100};

}
}
