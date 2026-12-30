// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/suppose_parts.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace rbx::suppose {
void nameLibrary(lua_State* L, const InstanceRef& module);
void pushMadeMember(lua_State* L, const InstanceRef& module, int library, const std::string& member, int argument);
namespace {

constexpr const char* kSignal = R"lua(
local made, library, module, start = ...
local Connection = {}
Connection.__index = Connection
function Connection:Disconnect()
	self.Connected = false
	local list = self._signal._list
	local at = table.find(list, self)
	if at then table.remove(list, at) end
end
Connection.Destroy = Connection.Disconnect

local Signal = {}
Signal.__index = Signal
function Signal.new() return setmetatable({ _list = {} }, Signal) end
function Signal.Is(value) return type(value) == "table" and getmetatable(value) == Signal end
Signal.isSignal = Signal.Is
function Signal.Wrap(event)
	local signal = Signal.new()
	signal._from = event:Connect(function(...) signal:Fire(...) end)
	return signal
end
function Signal:Connect(fn)
	local connection = setmetatable({ Connected = true, _fn = fn, _signal = self }, Connection)
	table.insert(self._list, 1, connection)
	return connection
end
function Signal:Once(fn)
	local connection
	connection = self:Connect(function(...)
		connection:Disconnect()
		fn(...)
	end)
	return connection
end
Signal.ConnectOnce = Signal.Once
function Signal:Fire(...)
	for _, connection in table.clone(self._list) do
		if connection.Connected then start(connection._fn, ...) end
	end
end
Signal.FireDeferred = Signal.Fire
function Signal:Wait()
	local thread = coroutine.running()
	self:Once(function(...) start(thread, ...) end)
	return coroutine.yield()
end
function Signal:GetConnections() return table.clone(self._list) end
function Signal:DisconnectAll()
	for _, connection in table.clone(self._list) do connection:Disconnect() end
end
function Signal:Destroy()
	self:DisconnectAll()
	if self._from then self._from:Disconnect() end
end
return Signal
)lua";

// by Prostone
constexpr const char* kPromise = R"lua(
local made, library, module, start = ...
local Promise = { Status = { Started = "Started", Resolved = "Resolved", Rejected = "Rejected", Cancelled = "Cancelled" } }
Promise.__index = Promise

local function settle(self, status, ...)
	if self._status ~= "Started" then return end
	self._status, self._values = status, table.pack(...)
	for _, waiting in self._waiting do waiting() end
	table.clear(self._waiting)
end
local function resolve(self, first, ...)
	if Promise.is(first) then
		first:_when(function() settle(self, first._status, table.unpack(first._values, 1, first._values.n)) end)
	else
		settle(self, "Resolved", first, ...)
	end
end
function Promise:_when(fn)
	if self._status == "Started" then table.insert(self._waiting, fn) else fn() end
end
local function empty() return setmetatable({ _status = "Started", _waiting = {} }, Promise) end
local function run(self, fn, ...)
	local result = table.pack(pcall(fn, ...))
	if not result[1] then settle(self, "Rejected", result[2]) end
	return result
end
function Promise.new(executor)
	local self = empty()
	local function onCancel(hook) self._cancel = hook return self._status == "Cancelled" end
	start(run, self, executor, function(...) resolve(self, ...) end, function(...) settle(self, "Rejected", ...) end, onCancel)
	return self
end
function Promise.defer(executor)
	return Promise.new(function(...) task.wait() executor(...) end)
end
function Promise.resolve(...) local self = empty() resolve(self, ...) return self end
function Promise.reject(...) local self = empty() settle(self, "Rejected", ...) return self end
function Promise.is(value) return type(value) == "table" and getmetatable(value) == Promise end
function Promise.try(fn, ...)
	local given = table.pack(...)
	return Promise.new(function(done) done(fn(table.unpack(given, 1, given.n))) end)
end
function Promise.promisify(fn) return function(...) return Promise.try(fn, ...) end end
function Promise.delay(seconds) return Promise.new(function(done) done(task.wait(seconds)) end) end
function Promise.fromEvent(event, predicate)
	return Promise.new(function(done)
		local connection
		connection = event:Connect(function(...)
			if predicate and not predicate(...) then return end
			connection:Disconnect()
			done(...)
		end)
	end)
end
function Promise.all(list)
	return Promise.new(function(done, fail)
		local values, left = {}, #list
		if left == 0 then done(values) end
		for i, each in list do
			each:andThen(function(value)
				values[i] = value
				left -= 1
				if left == 0 then done(values) end
			end, fail)
		end
	end)
end
function Promise.race(list)
	return Promise.new(function(done, fail) for _, each in list do each:andThen(done, fail) end end)
end
Promise.any = Promise.race
function Promise.each(list, fn)
	return Promise.new(function(done)
		local values = {}
		for i, each in list do
			if Promise.is(each) then each = each:expect() end
			local value = fn(each, i)
			values[i] = if Promise.is(value) then value:expect() else value
		end
		done(values)
	end)
end
function Promise:andThen(onResolved, onRejected)
	local after = empty()
	self:_when(function()
		if self._status == "Cancelled" then return settle(after, "Cancelled") end
		local handler = if self._status == "Resolved" then onResolved else onRejected
		if not handler then return settle(after, self._status, table.unpack(self._values, 1, self._values.n)) end
		start(function()
			local result = run(after, handler, table.unpack(self._values, 1, self._values.n))
			if result[1] then resolve(after, table.unpack(result, 2, result.n)) end
		end)
	end)
	return after
end
function Promise:catch(onRejected) return self:andThen(nil, onRejected) end
function Promise:finally(fn)
	return self:andThen(function(...) fn(self._status) return ... end, function(...) fn(self._status) return Promise.reject(...) end)
end
function Promise:tap(fn) return self:andThen(function(...) fn(...) return ... end) end
function Promise:andThenCall(fn, ...)
	local given = table.pack(...)
	return self:andThen(function() return fn(table.unpack(given, 1, given.n)) end)
end
function Promise:andThenReturn(...)
	local given = table.pack(...)
	return self:andThen(function() return table.unpack(given, 1, given.n) end)
end
function Promise:awaitStatus()
	if self._status == "Started" then
		local thread = coroutine.running()
		self:_when(function() start(thread) end)
		coroutine.yield()
	end
	return self._status, table.unpack(self._values or {}, 1, self._values and self._values.n or 0)
end
function Promise:await()
	local result = table.pack(self:awaitStatus())
	return result[1] == "Resolved", table.unpack(result, 2, result.n)
end
function Promise:expect()
	local result = table.pack(self:awaitStatus())
	if result[1] ~= "Resolved" then error(result[2], 2) end
	return table.unpack(result, 2, result.n)
end
function Promise:timeout(seconds, reason)
	return Promise.race({ self, Promise.delay(seconds):andThen(function() return Promise.reject(reason or "Timed out") end) })
end
function Promise:cancel()
	if self._status == "Started" and self._cancel then self._cancel() end
	settle(self, "Cancelled")
end
function Promise:getStatus() return self._status end
return Promise
)lua";

// made by Prostone - leakd.fr
constexpr const char* kCleaner = R"lua(
local made, library, module, start = ...
local Cleaner = {}
local function clean(object, method)
	if type(object) == "function" then
		object()
	elseif type(object) == "thread" then
		pcall(task.cancel, object)
	elseif type(method) == "string" then
		object[method](object)
	elseif typeof(object) == "RBXScriptConnection" then
		object:Disconnect()
	elseif typeof(object) == "Instance" then
		object:Destroy()
	elseif type(object) == "table" then
		local fn = object.Destroy or object.Disconnect or object.Cleanup or object.cancel
		if fn then fn(object) end
	end
end
local methods = {}
Cleaner.__index = function(self, key)
	local kept = rawget(self, "_named")[key]
	if kept then return kept[1] end
	return methods[key]
end
Cleaner.__newindex = function(self, key, value)
	local named = rawget(self, "_named")
	local before = named[key]
	named[key] = if value == nil then nil else { value }
	if before then clean(before[1], before[2]) end
end
function Cleaner.new() return setmetatable({ _list = {}, _named = {} }, Cleaner) end
Cleaner.instanceof = function(value) return type(value) == "table" and getmetatable(value) == Cleaner end
Cleaner.Is, Cleaner.isMaid = Cleaner.instanceof, Cleaner.instanceof

function methods:Add(object, method, index)
	if index ~= nil then
		self[index] = nil
		rawget(self, "_named")[index] = { object, method }
	else
		table.insert(rawget(self, "_list"), { object, method })
	end
	return object
end
function methods:GiveTask(object) table.insert(rawget(self, "_list"), { object }) return #rawget(self, "_list") end
methods.giveTask = methods.GiveTask
function methods:GivePromise(promise) self:Add(promise, "cancel") return promise end
methods.AddPromise = methods.GivePromise
function methods:Connect(signal, fn) return self:Add(signal:Connect(fn)) end
function methods:Construct(class, ...) return self:Add(if type(class) == "table" then class.new(...) else class(...)) end
function methods:Clone(instance) return self:Add(instance:Clone()) end
function methods:Extend() return self:Add(Cleaner.new(), "Destroy") end
function methods:BindToRenderStep(name, priority, fn)
	local service = game:GetService("RunService")
	service:BindToRenderStep(name, priority, fn)
	self:Add(function() service:UnbindFromRenderStep(name) end)
end
function methods:Get(index) return self[index] end
function methods:Remove(index)
	local list = rawget(self, "_list")
	for i, entry in list do
		if entry[1] == index then
			table.remove(list, i)
			clean(entry[1], entry[2])
			return true
		end
	end
	self[index] = nil
	return self
end
function methods:Cleanup()
	local named = rawget(self, "_named")
	for key in table.clone(named) do self[key] = nil end
	local list = rawget(self, "_list")
	while #list > 0 do
		local entry = table.remove(list)
		clean(entry[1], entry[2])
	end
end
for _, name in { "Clean", "DoCleaning", "doCleaning", "Destroy", "destroy" } do methods[name] = methods.Cleanup end
function methods:LinkToInstance(instance) return self:Add(instance.Destroying:Connect(function() self:Cleanup() end)) end
methods.AttachToInstance = methods.LinkToInstance
return Cleaner
)lua";

// LeakD Env Logger
constexpr const char* kFusion = R"lua(
local made, library, module, start = ...
local Fusion = {}
local Children, Ref, Cleanup = { type = "Children" }, { type = "Ref" }, { type = "Cleanup" }
Fusion.Children, Fusion.Ref, Fusion.Cleanup, Fusion.Out = Children, Ref, Cleanup, function(name) return { type = "Out", name = name } end

local State = {}
State.__index = State
local function state(value) return setmetatable({ _value = value, _hears = {} }, State) end
local function isState(value) return type(value) == "table" and getmetatable(value) == State end
local function peek(value) if isState(value) then return value._value end return value end
Fusion.peek = peek
function State:get() return self._value end
function State:set(value)
	if self._value == value then return end
	self._value = value
	for _, fn in table.clone(self._hears) do fn() end
end
function State:onChange(fn)
	table.insert(self._hears, fn)
	return function() local at = table.find(self._hears, fn) if at then table.remove(self._hears, at) end end
end
State.onBind = State.onChange

-- With version 0.3 a scope comes first.
local scopes = setmetatable({}, { __mode = "k" })
local function given(first, ...) if type(first) == "table" and scopes[first] then return ... end return first, ... end

function Fusion.Value(...) return state((given(...))) end
function Fusion.Computed(...)
	local fn = given(...)
	local out = state(nil)
	local seen = {}
	local function compute()
		local function use(value)
			if isState(value) and not seen[value] then
				seen[value] = true
				table.insert(value._hears, compute)
			end
			return peek(value)
		end
		local ok, value = pcall(fn, use, out)
		if not ok then error(value, 0) end
		out:set(value)
	end
	compute()
	return out
end
function Fusion.Observer(...)
	local watched = given(...)
	return { onChange = function(_, fn) return if isState(watched) then watched:onChange(fn) else function() end end,
		onBind = function(_, fn) fn() return if isState(watched) then watched:onChange(fn) else function() end end }
end
local function follow(...)
	local goal = given(...)
	if not isState(goal) then return state(goal) end
	local out = state(goal._value)
	goal:onChange(function() out:set(goal._value) end)
	return out
end
Fusion.Spring, Fusion.Tween = follow, follow
local function each(pick)
	return function(...)
		local list, fn = given(...)
		local out = {}
		for key, value in peek(list) do
			local a, b = pick(fn, key, value)
			if a ~= nil then out[a] = b end
		end
		return state(out)
	end
end
Fusion.ForValues = each(function(fn, key, value) return key, (fn(value, value)) end)
Fusion.ForKeys = each(function(fn, key, value) return (fn(key, key)), value end)
Fusion.ForPairs = each(function(fn, key, value) return fn(key, value, value) end)
function Fusion.OnEvent(name) return { type = "OnEvent", name = name } end
function Fusion.OnChange(name) return { type = "OnChange", name = name } end
function Fusion.Attribute(name) return { type = "Attribute", name = name } end

local function put(parent, child)
	child = peek(child)
	if typeof(child) == "Instance" then
		child.Parent = parent
	elseif type(child) == "table" then
		for _, one in child do put(parent, one) end
	end
end
local function apply(instance, props)
	local parent
	for key, value in props do
		if key == "Parent" then
			parent = value
		elseif type(key) == "string" then
			instance[key] = peek(value)
			if isState(value) then value:onChange(function() instance[key] = value._value end) end
		elseif key.type == "Children" then
			put(instance, value)
			if isState(value) then value:onChange(function() put(instance, value) end) end
		elseif key.type == "OnEvent" then
			instance[key.name]:Connect(value)
		elseif key.type == "OnChange" then
			instance:GetPropertyChangedSignal(key.name):Connect(function() value(instance[key.name]) end)
		elseif key.type == "Attribute" then
			instance:SetAttribute(key.name, peek(value))
		elseif key.type == "Ref" and isState(value) then
			value:set(instance)
		end
	end
	if parent then instance.Parent = peek(parent) end
	return instance
end
function Fusion.New(...)
	local class = given(...)
	return function(props) return apply(Instance.new(class), props or {}) end
end
function Fusion.Hydrate(...)
	local instance = given(...)
	return function(props) return apply(instance, props or {}) end
end
function Fusion.scoped(...)
	local scope = {}
	scopes[scope] = true
	for _, methods in { Fusion, ... } do
		for name, value in methods do scope[name] = value end
	end
	return scope
end
function Fusion.innerScope(scope) return Fusion.scoped(scope) end
function Fusion.doCleanup() end
Fusion.cleanup, Fusion.cleanupScope = Fusion.doCleanup, Fusion.doCleanup
return Fusion
)lua";

// by LeakD
constexpr const char* kReact = R"lua(
local made, library, module, start = ...
local React = { None = {}, Children = { type = "Children" }, Ref = { type = "Ref" } }
local function keyed(kind) return setmetatable({}, { __index = function(_, name) return { type = kind, name = name } end }) end
React.Event, React.Change = keyed("Event"), keyed("Change")
React.Portal, React.Fragment = { type = "Portal" }, { type = "Fragment" }
local current -- the component being drawn, for hooks

function React.createElement(component, props, ...)
	local children = select("#", ...) > 1 and { ... } or (...)
	return { _element = true, component = component, props = props or {}, children = children }
end
function React.createFragment(children) return React.createElement(React.Fragment, nil, children) end
function React.createRef() return { current = nil, getValue = function(self) return self.current end } end
function React.createBinding(value)
	local binding = { _binding = true, getValue = function() return value end }
	function binding:map(fn) return { _binding = true, getValue = function() return fn(value) end } end
	return binding, function(new) value = new end
end
function React.joinBindings(all) return { _binding = true, getValue = function() local out = {} for k, b in all do out[k] = b:getValue() end return out end } end
function React.forwardRef(fn) return function(props) return fn(props, props.ref) end end
function React.memo(component) return component end
function React.oneChild(children) return children and select(2, next(children)) end
function React.createContext(default)
	local context = { value = default }
	context.Provider = function(props) context.value = props.value return React.createFragment(props[React.Children] or props.children) end
	context.Consumer = function(props) return props.render(context.value) end
	return context
end

local Component = {}
Component.__index = Component
function Component:extend(name)
	local class = setmetatable({ _class = name, setState = Component.setState }, Component)
	class.__index = class
	return class
end
function Component:setState(new)
	if type(new) == "function" then new = new(self.state, self.props) end
	for key, value in new or {} do self.state[key] = if value == React.None then nil else value end
	if self._draw then self._draw() end
end
React.Component, React.PureComponent = Component, Component

local mount
local function mountAll(children, parent, made)
	if type(children) ~= "table" then return end
	if children._element then return mount(children, parent, nil, made) end
	for name, child in children do
		if type(child) == "table" then mount(child, parent, if type(name) == "string" then name else nil, made) end
	end
end
-- Draws once more after a change, and no more than so often: a drawing may cause another.
local function drawn(render, parent, name, all)
	local mine, times, busy = {}, 0, false
	local function draw()
		if busy or times > 30 then return end
		busy, times = true, times + 1
		for _, instance in mine do instance:Destroy() end
		table.clear(mine)
		mountAll(render(), parent, mine)
		busy = false
	end
	draw()
	for _, instance in mine do
		if name then instance.Name = name end
		table.insert(all, instance)
	end
	return draw
end
function mount(element, parent, name, all)
	if type(element) ~= "table" or not element._element then return mountAll(element, parent, all) end
	local component, props = element.component, table.clone(element.props)
	local children = element.children or props[React.Children] or props.children
	if type(component) == "string" then
		local instance = Instance.new(component)
		if name then instance.Name = name end
		for key, value in props do
			if type(value) == "table" and value._binding then value = value:getValue() end
			if type(key) == "table" and key.type == "Event" then
				instance[key.name]:Connect(function(...) value(instance, ...) end)
			elseif type(key) == "table" and key.type == "Change" then
				instance:GetPropertyChangedSignal(key.name):Connect(function() value(instance) end)
			elseif key == React.Ref or key == "ref" then
				if type(value) == "function" then value(instance) else value.current = instance end
			elseif type(key) == "string" and key ~= "children" and key ~= "key" then
				instance[key] = value
			end
		end
		mountAll(children, instance, {})
		instance.Parent = parent
		table.insert(all, instance)
	elseif component == React.Portal then
		mountAll(children, props.target, all)
	elseif component == React.Fragment then
		mountAll(children, parent, all)
	elseif type(component) == "function" then
		props.children = children
		local hooks = {}
		local draw
		draw = drawn(function()
			local before = current
			current = { hooks = hooks, at = 0, effects = {}, redraw = function() if draw then draw() end end }
			local mine = current
			local tree = component(props)
			current = before
			for _, effect in mine.effects do start(effect) end
			return tree
		end, parent, name, all)
	elseif type(component) == "table" and component._class then
		props[React.Children] = children
		for key, value in component.defaultProps or {} do if props[key] == nil then props[key] = value end end
		local self = setmetatable({ props = props, state = {} }, component)
		if component.init then self:init(props) end
		self._draw = drawn(function() return self:render() end, parent, name, all)
		if component.didMount then start(component.didMount, self) end
	end
end
function React.mount(element, parent, name)
	local all = {}
	mount(element, parent, name, all)
	return { all = all, parent = parent }
end
function React.unmount(tree) for _, instance in tree.all do instance:Destroy() end end
function React.update(tree, element) React.unmount(tree) return React.mount(element, tree.parent) end
function React.createRoot(parent)
	local tree
	return { render = function(_, element) if tree then React.unmount(tree) end tree = React.mount(element, parent) end,
		unmount = function() if tree then React.unmount(tree) end end }
end
React.createBlockingRoot, React.createLegacyRoot = React.createRoot, React.createRoot
function React.createPortal(children, target) return React.createElement(React.Portal, { target = target }, children) end

local function hook(make)
	return function(...)
		local owner = current
		if not owner then return make({}, ...) end
		owner.at += 1
		local kept = owner.hooks[owner.at]
		if not kept then kept = {} owner.hooks[owner.at] = kept end
		kept.owner = owner
		return make(kept, ...)
	end
end
React.useState = hook(function(kept, initial)
	if not kept.set then
		kept.value = if type(initial) == "function" then initial() else initial
		kept.set = function(new)
			if type(new) == "function" then new = new(kept.value) end
			if new == kept.value then return end
			kept.value = new
			if kept.owner then kept.owner.redraw() end
		end
	end
	return kept.value, kept.set
end)
React.useReducer = hook(function(kept, reducer, initial)
	if kept.state == nil then kept.state = initial end
	return kept.state, function(action) kept.state = reducer(kept.state, action) if kept.owner then kept.owner.redraw() end end
end)
React.useRef = hook(function(kept, initial) if not kept.ref then kept.ref = { current = initial } end return kept.ref end)
React.useBinding = hook(function(kept, initial) if not kept.pair then kept.pair = { React.createBinding(initial) } end return kept.pair[1], kept.pair[2] end)
React.useEffect = hook(function(kept, fn) if not kept.done then kept.done = true if kept.owner then table.insert(kept.owner.effects, fn) end end end)
React.useLayoutEffect = React.useEffect
React.useMemo = hook(function(kept, fn) if not kept.value then kept.value = { fn() } end return kept.value[1] end)
React.useCallback = function(fn) return fn end
React.useContext = function(context) return context.value end
return React
)lua";

// Discord: prostone_hel - leakd.fr
constexpr const char* kKnit = R"lua(
local made, library, module, start = ...
local Promise = library("Promise")
local Knit = { Player = game.Players.LocalPlayer, Util = {} }
local controllers, order, started = {}, {}, nil
function Knit.CreateController(definition)
	controllers[definition.Name] = definition
	table.insert(order, definition)
	return definition
end
Knit.CreateService = function(definition) definition.Client = definition.Client or {} return Knit.CreateController(definition) end
function Knit.AddControllers(parent)
	local out = {}
	for _, child in parent:GetChildren() do if child:IsA("ModuleScript") then table.insert(out, require(child)) end end
	return out
end
Knit.AddControllersDeep = Knit.AddControllers
Knit.AddServices, Knit.AddServicesDeep = Knit.AddControllers, Knit.AddControllers
function Knit.GetController(name) return controllers[name] or made(Knit, "GetController", name) end
function Knit.GetService(name) return controllers[name] or made(Knit, "GetService", name) end
function Knit.Start()
	if started then return started end
	started = Promise.new(function(done)
		for _, each in order do if type(each.KnitInit) == "function" then each:KnitInit() end end
		for _, each in order do if type(each.KnitStart) == "function" then start(each.KnitStart, each) end end
		done()
	end)
	return started
end
function Knit.OnStart() return started or Promise.resolve() end
return Knit
)lua";

constexpr const char* kNet = R"lua(
local made, library, module, start = ...
local Net = {}
function Net:RemoteEvent(name) return module:WaitForChild("RE/" .. name) end
function Net:UnreliableRemoteEvent(name) return module:WaitForChild("URE/" .. name) end
function Net:RemoteFunction(name) return module:WaitForChild("RF/" .. name) end
function Net:Connect(name, handler) return self:RemoteEvent(name).OnClientEvent:Connect(handler) end
function Net:Invoke(name, ...) return self:RemoteFunction(name):InvokeServer(...) end
return Net
)lua";

constexpr const char* kLoader = R"lua(
local made, library, module, start = ...
local Loader = {}
local function load(list, predicate)
	local out = {}
	for _, child in list do
		if child:IsA("ModuleScript") and (not predicate or predicate(child)) then out[child.Name] = require(child) end
	end
	return out
end
function Loader.LoadChildren(parent, predicate) return load(parent:GetChildren(), predicate) end
function Loader.LoadDescendants(parent, predicate) return load(parent:GetDescendants(), predicate) end
function Loader.MatchesName(pattern) return function(child) return child.Name:match(pattern) ~= nil end end
function Loader.SpawnAll(loaded, name)
	for _, each in loaded do
		local method = each[name]
		if method then start(method, each) end
	end
end
return Loader
)lua";

// by LeakD - leakd.fr
struct Library {
    const char* names;
    const char* source;
};
constexpr Library kLibraries[] = {{" signal goodsignal fastsignal simplesignal ", kSignal}, {" promise ", kPromise}, {" janitor maid trove ", kCleaner},
    {" fusion ", kFusion}, {" roact react reactroblox ", kReact}, {" knit knitclient ", kKnit}, {" net ", kNet}, {" loader ", kLoader}};

const char* sourceOf(const std::string& name) {
    std::string small = " ";
    for (char c : name)
        small += char(std::tolower(static_cast<unsigned char>(c)));
    small += ' ';
    for (const Library& library : kLibraries)
        if (small.size() > 2 && name.find(' ') == std::string::npos && std::string_view(library.names).find(small) != std::string_view::npos)
            return library.source;
    return nullptr;
}

int made(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    pushMadeMember(L, toInstance(L, lua_upvalueindex(1)), 1, luaL_checkstring(L, 2), 3);
    return 1;
}

int start(lua_State* L) {
    const int given = lua_gettop(L) - 1;
    lua_State* co = lua_tothread(L, 1);
    if (!co) {
        luaL_checktype(L, 1, LUA_TFUNCTION);
        co = lua_newthread(L);
        threadInfo(co).coroutine = true;
        lua_rawcheckstack(co, given + 1);
        lua_pushvalue(L, 1);
        lua_xmove(L, co, 1);
    }
    lua_rawcheckstack(co, given + 1);
    for (int i = 2; i <= given + 1; ++i)
        lua_pushvalue(L, i);
    lua_xmove(L, co, given);
    envOf(L).scheduler->resume(co, L, given);
    return 0;
}

int missing(lua_State* L) {
    if (lua_type(L, 2) != LUA_TSTRING || lua_tostring(L, 2)[0] == '_')
        return 0;
    pushMadeMember(L, toInstance(L, lua_upvalueindex(1)), 1, lua_tostring(L, 2), 0);
    return 1;
}

// leakd.fr
int library(lua_State* L);

bool pushLibrary(lua_State* L, const InstanceRef& module, const char* source) {
    const int top = lua_gettop(L);
    lua_rawcheckstack(L, 8);
    std::string error;
    if (!compileAndLoad(L, "=" + module->fullName(), source, 0, error))
        return false;
    ownStrings(L, -1);
    for (const std::string& ours : {"=" + module->fullName(), module->fullName(), std::string("made"), std::string("library"), std::string("start")})
        ownString(L, ours);
    pushInstance(L, module);
    lua_pushcclosurek(L, made, "made", 1, nullptr);
    pushInstance(L, module);
    lua_pushcclosurek(L, library, "library", 1, nullptr);
    pushInstance(L, module);
    lua_pushcfunction(L, start, "start");
    if (lua_pcall(L, 4, 1, 0) != LUA_OK || !lua_istable(L, -1)) {
        lua_settop(L, top);
        return false;
    }
    if (!lua_getmetatable(L, -1)) {
        lua_newtable(L);
        pushInstance(L, module);
        lua_pushcclosurek(L, missing, nullptr, 1, nullptr);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
    } else {
        lua_pop(L, 1);
    }
    nameLibrary(L, module);
    return true;
}

int library(lua_State* L) {
    const char* source = sourceOf(luaL_checkstring(L, 1));
    if (!source || !pushLibrary(L, toInstance(L, lua_upvalueindex(1)), source))
        lua_pushnil(L);
    return 1;
}

}

bool libraryValue(lua_State* L, const InstanceRef& module) {
    const char* source = sourceOf(module->name);
    if (!source)
        return false;
    Quietly quietly(L);
    return pushLibrary(L, module, source);
}

// by Prostone
}
