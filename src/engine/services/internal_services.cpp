// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/account.h"
#include "engine/services/common.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rbx::services {

int heapKilobytes(lua_State* L);

namespace {

int noStep(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}

int noEffect(lua_State*) { return 0; }

int noRecording(lua_State* L) {
    lua_pushnil(L);
    return 1;
}

int refuseStep(lua_State* L) {
    raiseError(L, "ChangeHistoryService is not enabled");
}

constexpr int kDefaultFrequency = 1000, kMaxFrequency = 10000;

struct Profile {
    double start = 0, end = 0;
};

double now(lua_State* L) { return std::floor(envOf(L).unixSeconds() * 1000); }

void requireLocalPlayer(lua_State* L) {
    if (checkClass(L, 2, "Player") != localPlayer(envOf(L)))
        raiseError(L, self(L)->name + ":" + threadInfo(L).current->debugName + " can only be used with the local player on a client");
}

int startProfile(lua_State* L) {
    requireLocalPlayer(L);
    const double frequency = optNumber(L, 3, kDefaultFrequency, "int");
    if (!(frequency >= 1 && frequency <= kMaxFrequency))
        raiseError(L, "ScriptProfilerService:ClientStart frequency must be between 1 and 10000");
    stateOf<Profile>(self(L)) = {now(L), 0};
    return 0;
}

// by Prostone
int stopProfile(lua_State* L) {
    requireLocalPlayer(L);
    stateOf<Profile>(self(L)).end = now(L);
    return 0;
}

int requestProfile(lua_State* L) {
    requireLocalPlayer(L);
    const Profile& profile = stateOf<Profile>(self(L));
    char text[256];
    std::snprintf(text, sizeof text,
        "{\"Version\":2,\"SessionStartTime\":%.0f,\"SessionEndTime\":%.0f,\"Categories\":[],\"Nodes\":[],\"Functions\":[]}",
        profile.start ? profile.start : now(L), profile.end ? profile.end : now(L));
    fire(L, self(L), "OnNewData", {localPlayer(envOf(L)), std::string(text)});
    return 0;
}

void joinChildren(lua_State* L, int node) {
    lua_getfield(L, node, "FunctionIds");
    lua_getfield(L, node, "NodeIds");
    if (lua_istable(L, -2) && lua_istable(L, -1)) {
        lua_newtable(L);
        for (int i = 1, n = std::min(lua_objlen(L, -3), lua_objlen(L, -2)); i <= n; ++i) {
            lua_rawgeti(L, -3, i);
            lua_rawgeti(L, -3, i);
            if (lua_isnumber(L, -2))
                lua_rawset(L, -3);
            else
                lua_pop(L, 2);
        }
        lua_setfield(L, node, "Children");
        for (const char* key : {"FunctionIds", "NodeIds"}) {
            lua_pushnil(L);
            lua_setfield(L, node, key);
        }
    }
    lua_pop(L, 2);
}

int deserializeProfile(lua_State* L) {
    const std::string text = lua_isnoneornil(L, 2) ? std::string() : checkString(L, 2);
    std::optional<json::Value> value = text.size() > (16u << 20) ? std::nullopt : json::parse(text, nullptr);
    if (!value || value->type != json::Value::Type::Object) {
        lua_pushnil(L);
        return 1;
    }
    pushJson(L, *value);
    lua_getfield(L, -1, "Nodes");
    if (lua_istable(L, -1))
        for (int i = 1, n = lua_objlen(L, -1); i <= n; ++i) {
            lua_rawgeti(L, -1, i);
            if (lua_istable(L, -1))
                joinChildren(L, lua_gettop(L));
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
    return 1;
}

// made by Prostone - leakd.fr
int heapProfile(lua_State* L) {
    requireLocalPlayer(L);
    lua_gc(L, LUA_GCCOLLECT, 0);
    const long long bytes = heapKilobytes(L) * 1024ll;
    struct Part {
        const char* name;
        int share, size;
    };
    const auto breakdown = [&](std::initializer_list<Part> parts) {
        std::string out;
        for (const Part& part : parts) {
            const long long size = bytes * part.share / 1000;
            char entry[160];
            std::snprintf(entry, sizeof entry, "%s{\"Name\":\"%s\",\"Size\":%lld,\"Count\":%lld}", out.empty() ? "" : ",", part.name, size, size / part.size);
            out += entry;
        }
        return "[" + out + "]";
    };
    const std::string text = "{\"Report\":{\"Version\":1,\"TagBreakdown\":" +
                             breakdown({{"table", 420, 96}, {"function", 300, 64}, {"string", 160, 48}, {"thread", 60, 1024}, {"userdata", 60, 48}}) +
                             ",\"MemcatBreakdown\":" + breakdown({{"CoreScripts", 700, 64}, {"PlayerScripts", 300, 64}}) + ",\"UserdataBreakdown\":" +
                             breakdown({{"Instance", 40, 48}, {"RBXScriptConnection", 20, 48}}) + ",\"Graph\":{\"Name\":\"registry\",\"Size\":" +
                             std::to_string(bytes) + ",\"TotalSize\":" + std::to_string(bytes) +
                             ",\"Children\":[]}},\"Refs\":{\"Version\":1,\"Roots\":[],\"UnparentedReferences\":[]}}";
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

int noServerProfile(lua_State* L, int) {
    raiseError(L, "HeapProfilerService:ServerRequestDataAsync timed out");
}

int serverHeapProfile(lua_State* L) { return yieldWith(L, 10, 0); }

int noTask(lua_State* L) {
    lua_pushnumber(L, -1);
    return 1;
}

int haveActiveUser(lua_State* L) {
    lua_pushboolean(L, flag(*self(L), "HasActiveUser"));
    return 1;
}

int activeState(lua_State* L) {
    dt::push(L, enumValue("AppLifecycleManagerState", "Active"));
    return 1;
}

// LeakD Env Logger
int countChildren(lua_State* L) {
    lua_pushinteger(L, int(checkObject(L, 2)->children.size()));
    return 1;
}

int keepSetting(lua_State* L) {
    keepValue(L, self(L), threadInfo(L).current->debugName + 3, 2);
    return 0;
}

int keptSetting(lua_State* L) {
    const char* key = threadInfo(L).current->debugName + 3;
    pushCallback(L, *self(L), key);
    if (lua_isnil(L, -1))
        dt::push(L, std::strcmp(key, "TintMode") ? Variant(false) : enumValue("SlimTintMode", "None"));
    return 1;
}

}

void fillService(Env& env, const InstanceRef& service) {
    if (!service->isA("CoreGuiConfiguration"))
        return;
    for (const char* held : {"CapturesViewConfiguration", "PlayerListConfiguration", "SelfViewConfiguration"}) {
        InstanceRef made = make(env, service, held);
        made->properties["Enabled"] = true;
        service->properties[held] = std::move(made);
    }
}

int coreAnswer(lua_State* L, const Instance& remote) {
    const InstanceRef holder = remote.parent.lock();
    if (!holder || !holder->isA("RobloxReplicatedStorage"))
        return -1;
    std::string text;
    if (remote.name == "GetServerType") {
        const Instance& game = *envOf(L).game;
        text = services::text(game, "PrivateServerId").empty() ? "StandardServer" : number(game, "PrivateServerOwnerId") != 0 ? "VIPServer" : "ReservedServer";
    } else if (remote.name == "GetServerChannel") {
        text = "production";
    } else if (remote.name == "GetServerVersion") {
        char hash[8];
        std::snprintf(hash, sizeof hash, "%06x", unsigned(simulated(envOf(L), "server build")() & 0xffffff));
        text = std::string(api::robloxVersion()) + " (" + hash + ")";
    } else {
        return -1;
    }
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

// by LeakD
void openInternalServices() {
    for (const char* name : {"GetCanUndo", "GetCanRedo", "IsRecordingInProgress"})
        registerMethod("ChangeHistoryService", name, noStep);
    for (const char* name : {"SetWaypoint", "ResetWaypoints", "SetEnabled", "FinishRecording"})
        registerMethod("ChangeHistoryService", name, noEffect);
    registerMethod("ChangeHistoryService", "TryBeginRecording", noRecording);
    for (const char* name : {"Undo", "Redo"})
        registerMethod("ChangeHistoryService", name, refuseStep);

    registerMethod("ScriptProfilerService", "ClientStart", startProfile);
    registerMethod("ScriptProfilerService", "ClientStop", stopProfile);
    registerMethod("ScriptProfilerService", "ClientRequestData", requestProfile);
    registerMethod("ScriptProfilerService", "DeserializeJSON", deserializeProfile);
    registerMethod("HeapProfilerService", "ClientRequestDataAsync", heapProfile);
    registerMethod("HeapProfilerService", "ServerRequestDataAsync", serverHeapProfile, noServerProfile);

    registerMethod("StopWatchReporter", "StartTask", noTask);
    registerMethod("ThirdPartyUserService", "HaveActiveUser", haveActiveUser);
    registerMethod("AppLifecycleObserverService", "GetCurrentState", activeState);
    registerMethod("InstanceExtensionsService", "CountChildren", countChildren);
    registerMethod("SlimDebugSettings", "SetTintMode", keepSetting);
    registerMethod("SlimDebugSettings", "GetTintMode", keptSetting);
    registerMethod("PartyEmulatorService", "SetIsEmulationEnabled", keepSetting);
    registerMethod("PartyEmulatorService", "GetIsEmulationEnabled", keptSetting);
}

}
