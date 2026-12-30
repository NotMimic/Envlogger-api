// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"
#include "exec/instances/playermodule_members.h"

#include "engine/internal.h"
#include "engine/signal.h"

#include "lua.h"
#include "lualib.h"
#include "lstate.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::exec::instances {
namespace {

constexpr const char* kControls = R"lua(
local humanoid, seated, playerGui, moveFunction, Keyboard, Base = ...

function Keyboard.new(_priority)
	return setmetatable({ enabled = false, moveVector = Vector3.zero, isJumping = false }, Keyboard)
end

function Keyboard:Enable(enable)
	self.enabled = enable
	return true
end

function Base:GetMoveVector()
	return self.moveVector
end

function Base:GetIsJumping()
	return self.isJumping
end

local ControlModule = {}
ControlModule.__index = ControlModule

function ControlModule.new()
	local self = setmetatable({}, ControlModule)
	self.controllers = {}
	self.activeControlModule = Keyboard
	self.activeController = Keyboard.new()
	self.controllers[Keyboard] = self.activeController
	self.activeController:Enable(true)
	self.controlsEnabled = true
	self.currentTorsoAngle = 0
	self.inputMoveVector = Vector3.zero
	self.humanoid = humanoid
	self.humanoidSeatedConn = seated
	self.moveFunction = moveFunction
	self.playerGui = playerGui
	self.vehicleController = { enabled = false }
	return self
end

function ControlModule:GetMoveVector()
	if self.activeController then
		return self.activeController:GetMoveVector()
	end
	return Vector3.zero
end

function ControlModule:GetActiveController()
	return self.activeController
end

function ControlModule:UpdateActiveControlModuleEnabled()
	if self.activeController then
		self.activeController:Enable(self.controlsEnabled)
	end
end

function ControlModule:Enable(enable)
	if enable == nil then
		enable = true
	end
	self.controlsEnabled = enable
	self:UpdateActiveControlModuleEnabled()
end

function ControlModule:Disable()
	self.controlsEnabled = false
	self:UpdateActiveControlModuleEnabled()
end

function ControlModule:SelectComputerMovementModule()
	return Keyboard, true
end

function ControlModule:SelectTouchModule()
	return nil, false
end

function ControlModule:SwitchToController(controlModule)
	self.activeControlModule = controlModule
	self.activeController = controlModule and self.controllers[controlModule] or nil
	self:UpdateActiveControlModuleEnabled()
end

function ControlModule:GetClickToMoveController()
	if not self.clickToMoveController then
		self.clickToMoveController = {}
	end
	return self.clickToMoveController
end

function ControlModule:OnCharacterAdded(character)
	self.humanoid = character:FindFirstChildOfClass("Humanoid")
end

function ControlModule:OnCharacterRemoving(_character)
	self.humanoid = nil
end

function ControlModule:OnHumanoidSeated(_active, _seat) end

function ControlModule:OnRenderStepped(_dt) end

function ControlModule:UpdateMovementMode() end

function ControlModule:UpdateTouchGuiVisibility() end

function ControlModule:CreateTouchGuiContainer() end

function ControlModule:GetEstimatedVRTorsoFrame()
	return CFrame.new()
end

function ControlModule:calculateRawMoveVector(_, moveVector)
	return moveVector
end

function ControlModule:updateVRMoveVector(moveVector)
	return moveVector
end

return ControlModule.new()
)lua";

// made by Prostone - leakd.fr
constexpr const char* kPlayerModule = R"lua(
local controls = ...
local cameras = {}

local PlayerModule = {}
PlayerModule.__index = PlayerModule

function PlayerModule.new()
	local self = setmetatable({}, PlayerModule)
	self.cameras = cameras
	self.controls = controls
	return self
end

function PlayerModule:GetCameras()
	return self.cameras
end

function PlayerModule:GetControls()
	return self.controls
end

function PlayerModule:GetClickToMoveController()
	return self.controls:GetClickToMoveController()
end

return PlayerModule.new(), cameras
)lua";

lua_State* moduleThread(Env& env, const InstanceRef& script) {
    lua_State* L = env.L;
    lua_State* co = lua_newthread(L);
    ThreadInfo& info = threadInfo(co);
    info.identity = 2;
    info.script = script;
    info.internal = true;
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
    return co;
}

// LeakD Env Logger
char kModulesKey;
char kSeatedKey;

struct Originals {
    std::weak_ptr<Instance> scripts, module, controls, cameras;
    std::vector<std::weak_ptr<Instance>> others;
    lua_State* main = nullptr;
};
thread_local Originals originals;

void publish(lua_State* L, const InstanceRef& module, lua_State* from, int idx) {
    if (!module)
        return;
    idx = lua_absindex(from, idx);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kModulesKey);
    pushInstance(L, module);
    lua_xpush(from, L, idx);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}

bool run(lua_State* co, const std::string& path, const char* source, int nargs, int nresults) {
    std::string error;
    if (!compileAndLoad(co, "=" + path, source, 0, error))
        return false;
    ownStrings(co, -1);
    lua_insert(co, -(nargs + 1));
    return lua_pcall(co, nargs, nresults, 0) == LUA_OK;
}

void pushModule(lua_State* L, int modules, const char* path, lua_State* to) {
    lua_rawgetfield(L, modules, path);
    if (to != L)
        lua_xmove(L, to, 1);
}

void buildOthers(Env& env, const InstanceRef& scripts) {
    lua_State* L = env.L;
    lua_rawcheckstack(L, 8);
    lua_newtable(L);
    const int modules = lua_gettop(L);
    const std::string root = scripts->fullName() + ".";
    for (size_t i = 0; i < std::size(kGameModules); ++i) {
        const GameModule& entry = kGameModules[i];
        const InstanceRef script = originals.others[i].lock();
        lua_State* co = moduleThread(env, script ? script : scripts);
        lua_newtable(co);
        lua_pushcfunction(co, [](lua_State* from) {
            pushSignal(from, makeSignal("Event"));
            return 1;
        }, nullptr);
        if (run(co, root + entry.path, entry.source, 2, 1)) {
            publish(L, script, co, -1);
            lua_xmove(co, L, 1);
            lua_rawsetfield(L, modules, entry.path);
        }
        lua_settop(L, modules);
    }
    for (const GameModule& entry : kGameModules) {
        if (!entry.parent)
            continue;
        pushModule(L, modules, entry.path, L);
        pushModule(L, modules, entry.parent, L);
        if (lua_istable(L, -2) && lua_istable(L, -1))
            lua_setmetatable(L, -2);
        lua_settop(L, modules);
    }
}

// by LeakD
void build(Env& env, const InstanceRef& module) {
    lua_State* L = env.L;
    lua_rawcheckstack(L, 8);
    int top = lua_gettop(L);
    InstanceRef player = localPlayer(L);
    if (!player)
        return;
    InstanceRef controlScript = originals.controls.lock();
    InstanceRef cameraScript = originals.cameras.lock();

    Variant characterValue = getProperty(*player, "Character");
    const InstanceRef* character = std::get_if<InstanceRef>(&characterValue);
    InstanceRef humanoid = character && *character ? (*character)->findFirstChildOfClass("Humanoid") : nullptr;
    InstanceRef playerGui = player->findFirstChildOfClass("PlayerGui");

    int category = L->activememcat;
    lua_setmemcat(L, kInternalMemcat);
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kModulesKey);
    const std::string path = module->fullName();
    const InstanceRef scripts = originals.scripts.lock();
    buildOthers(env, scripts ? scripts : module);
    const int modules = lua_gettop(L);
    InstanceRef controlOwner = controlScript ? controlScript : module;
    lua_State* controls = moduleThread(env, controlOwner);
    if (humanoid)
        pushInstance(controls, humanoid);
    else
        lua_pushnil(controls);
    lua_rawgetp(controls, LUA_REGISTRYINDEX, &kSeatedKey);
    if (playerGui)
        pushInstance(controls, playerGui);
    else
        lua_pushnil(controls);
    pushMember(L, player, "Move");
    lua_xpush(L, controls, -1);
    lua_pop(L, 1);
    pushModule(L, modules, "PlayerModule.ControlModule.Keyboard", controls);
    pushModule(L, modules, "PlayerModule.ControlModule.BaseCharacterController", controls);
    if (run(controls, path + ".ControlModule", kControls, 6, 1)) {
        lua_State* main = moduleThread(env, module);
        lua_xpush(controls, main, -1);
        if (run(main, path, kPlayerModule, 1, 2)) {
            publish(L, module, main, -2);
            publish(L, cameraScript, main, -1);
            publish(L, controlScript, controls, -1);
        }
    }
    lua_setmemcat(L, category);
    lua_settop(L, top);
}

// Discord: prostone_hel - leakd.fr
bool moduleValue(lua_State* L, const InstanceRef& asked) {
    InstanceRef module = originals.module.lock();
    Env& env = envOf(L);
    if (!module || originals.main != env.L)
        return false;
    const auto isAsked = [&](const std::weak_ptr<Instance>& other) { return other.lock() == asked; };
    if (!asked || (asked != module && !isAsked(originals.controls) && !isAsked(originals.cameras) &&
                      std::none_of(originals.others.begin(), originals.others.end(), isAsked)))
        return false;
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kModulesKey);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        build(env, module);
        lua_rawgetp(L, LUA_REGISTRYINDEX, &kModulesKey);
    }
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return false;
    }
    pushInstance(L, asked);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (!lua_isnil(L, -1))
        return true;
    lua_pop(L, 1);
    return false;
}

void open(Env& env) {
    originals = {};
    InstanceRef player = localPlayer(env.L);
    InstanceRef scripts = player ? player->findFirstChildOfClass("PlayerScripts") : nullptr;
    InstanceRef module = scripts ? scripts->findFirstChild("PlayerModule") : nullptr;
    if (!module || !module->isA("ModuleScript"))
        return;
    originals.module = module;
    originals.controls = module->findFirstChild("ControlModule");
    originals.cameras = module->findFirstChild("CameraModule");
    originals.main = env.L;
    originals.scripts = scripts;
    for (const GameModule& entry : kGameModules) {
        InstanceRef at = scripts;
        for (std::string_view rest = entry.path; at && !rest.empty();) {
            const size_t dot = std::min(rest.find('.'), rest.size());
            at = at->findFirstChild(std::string(rest.substr(0, dot)));
            rest.remove_prefix(std::min(dot + 1, rest.size()));
        }
        originals.others.push_back(at && at->isA("ModuleScript") ? at : nullptr);
    }
    gameModuleValue = moduleValue;

// by LeakD - leakd.fr
    lua_State* L = env.L;
    Variant characterValue = getProperty(*player, "Character");
    const InstanceRef* character = std::get_if<InstanceRef>(&characterValue);
    InstanceRef humanoid = character && *character ? (*character)->findFirstChildOfClass("Humanoid") : nullptr;
    if (!humanoid)
        return;
    auto connection = std::make_shared<Connection>();
    SignalRef signal = instanceSignal(humanoid, "Seated");
    connection->signal = signal;
    connection->foreign = true;
    signal->connections.push_back(connection);
    pushConnection(L, connection);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kSeatedKey);
}

const Module kModule{open, 50};

}
}
