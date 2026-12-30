// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/system.h"

#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <new>
#include <optional>
#include <string>

namespace rbx::exec::system {
namespace {

constexpr int kTagPacket = 80;
constexpr size_t kMaxHooks = 64;
constexpr size_t kMaxPacket = 1u << 20;

char kHooksKey;

struct Packet {
    std::string data;
    int priority = 1, reliability = 3, channel = 0;
};

std::optional<std::string> bytesAt(lua_State* L, int idx) {
    size_t size = 0;
    if (lua_type(L, idx) == LUA_TSTRING) {
        const char* text = lua_tolstring(L, idx, &size);
        return std::string(text, size);
    }
    if (const void* data = lua_tobuffer(L, idx, &size))
        return std::string(static_cast<const char*>(data), size);
    if (!lua_istable(L, idx))
        return std::nullopt;
    std::string out;
    const int count = lua_objlen(L, idx);
    lua_rawcheckstack(L, 1);
    for (int i = 1; i <= count && out.size() <= kMaxPacket; ++i) {
        lua_rawgeti(L, idx, i);
        const double byte = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : -1;
        lua_pop(L, 1);
        if (!(byte >= 0 && byte <= 255))
            luaL_argerrorL(L, idx, "list of bytes expected");
        out += static_cast<char>(static_cast<int>(byte));
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
std::string checkBytes(lua_State* L, int idx) {
    std::optional<std::string> bytes = bytesAt(L, idx);
    if (!bytes)
        luaL_typeerrorL(L, idx, "buffer");
    if (bytes->size() > kMaxPacket)
        luaL_argerrorL(L, idx, "packet is too large");
    return *std::move(bytes);
}

void logBytes(lua_State* L, const char* via, int idx, const std::string& bytes) {
    Env& env = envOf(L);
    if (lua_type(L, idx) != LUA_TBUFFER || bytes.empty() || !env.log.enabled || threadInfo(L).internal)
        return;
    log::Event e;
    e.kind = log::Kind::String;
    e.seq = env.nextSeq++;
    e.target = via;
    e.args.push_back(log::captureString(bytes.data(), bytes.size()));
    logEvent(L, std::move(e));
}

Packet& checkPacket(lua_State* L, int idx) {
    void* packet = lua_touserdatatagged(L, idx, kTagPacket);
    if (!packet)
        luaL_typeerrorL(L, idx, "RakNetPacket");
    return *static_cast<Packet*>(packet);
}

int packetSetData(lua_State* L) {
    Packet& packet = checkPacket(L, 1);
    std::string bytes = checkBytes(L, 2);
    logBytes(L, "RakNetPacket:SetData", 2, bytes);
    packet.data = std::move(bytes);
    return 0;
}

int packetBlock(lua_State* L) {
    checkPacket(L, 1);
    return 0;
}

int packetIndex(lua_State* L) {
    const Packet& packet = checkPacket(L, 1);
    const std::string_view key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
    if (key == "PacketId")
        lua_pushinteger(L, packet.data.empty() ? 0 : static_cast<unsigned char>(packet.data[0]));
    else if (key == "Size")
        lua_pushinteger(L, static_cast<int>(packet.data.size()));
    else if (key == "Priority")
        lua_pushinteger(L, packet.priority);
    else if (key == "Reliability")
        lua_pushinteger(L, packet.reliability);
    else if (key == "OrderingChannel")
        lua_pushinteger(L, packet.channel);
    else if (key == "AsString")
        pushString(L, packet.data);
    else if (key == "AsBuffer")
        std::copy(packet.data.begin(), packet.data.end(), static_cast<char*>(lua_newbuffer(L, packet.data.size())));
    else if (key == "AsArray") {
        lua_createtable(L, static_cast<int>(packet.data.size()), 0);
        for (size_t i = 0; i < packet.data.size(); ++i) {
            lua_pushinteger(L, static_cast<unsigned char>(packet.data[i]));
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
    } else if (key == "SetData")
        pushApi(L, describeApi("RakNetPacket:SetData", "SetData", packetSetData, nullptr, true, nullptr), 0);
    else if (key == "Block")
        pushApi(L, describeApi("RakNetPacket:Block", "Block", packetBlock, nullptr, true, nullptr), 0);
    else
        lua_pushnil(L);
    return 1;
}

// by LeakD - leakd.fr
void pushPacket(lua_State* L, unsigned char id) {
    lua_rawcheckstack(L, 2);
    Packet* packet = new (lua_newuserdatatagged(L, sizeof(Packet), kTagPacket)) Packet();
    packet->data = std::string{static_cast<char>(id), 0, 0, 0, 0};
    lua_rawgetfield(L, LUA_REGISTRYINDEX, "RakNetPacket");
    lua_setmetatable(L, -2);
}

void openPackets(Env& env) {
    lua_State* L = env.L;
    lua_rawcheckstack(L, 3);
    lua_setuserdatadtor(L, kTagPacket, [](lua_State*, void* memory) { static_cast<Packet*>(memory)->~Packet(); });
    lua_rawgetfield(L, LUA_REGISTRYINDEX, "RakNetPacket");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_createtable(L, 0, 2);
        lua_pushliteral(L, "RakNetPacket");
        lua_rawsetfield(L, -2, "__type");
        lua_pushvalue(L, -1);
        lua_rawsetfield(L, LUA_REGISTRYINDEX, "RakNetPacket");
    }
    lua_pushcfunction(L, packetIndex, nullptr);
    lua_rawsetfield(L, -2, "__index");
    lua_pop(L, 1);
}

void pushHooks(lua_State* L, const char* direction) {
    lua_rawcheckstack(L, 3);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kHooksKey);
    lua_rawgetfield(L, -1, direction);
    lua_remove(L, -2);
}

uint32_t hookId(lua_State* L, int idx) {
    idx = lua_absindex(L, idx);
    pushHooks(L, "ids");
    lua_pushvalue(L, idx);
    lua_rawget(L, -2);
    uint32_t id = static_cast<uint32_t>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    if (!id) {
        id = envOf(L).nextCallbackId++;
        lua_pushvalue(L, idx);
        lua_pushnumber(L, id);
        lua_rawset(L, -3);
    }
    lua_pop(L, 1);
    return id;
}

// leakd.fr
void runHooks(Env& env) {
    lua_State* L = env.L;
    if (env.observer && !env.observer->explores(L, 0))
        return;
    for (const char* direction : {"send", "receive"}) {
        pushHooks(L, direction);
        const int list = lua_gettop(L);
        for (int i = 1; i <= lua_objlen(L, list); ++i) {
            for (unsigned char id : {0x1B, 0x83, 0x85, 0x86}) {
                if (env.expired())
                    break;
                lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
                lua_rawgeti(L, list, i);
                if (!lua_isfunction(L, -1)) {
                    lua_pop(L, 2);
                    break;
                }
                const uint32_t scope = hookId(L, -1);
                threadInfo(co).scope = scope;
                lua_xmove(L, co, 1);
                pushPacket(co, id);
                log::Event enter;
                enter.kind = log::Kind::Enter;
                enter.callbackId = scope;
                enter.target = std::string("raknet ") + direction + " hook";
                enter.args.push_back(log::capture(co, -1));
                logEvent(co, std::move(enter));
                env.scheduler->resume(co, L, 1);
                log::Event leave;
                leave.kind = log::Kind::Leave;
                leave.callbackId = scope;
                logEvent(co, std::move(leave));
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
}

int addHook(lua_State* L, const char* direction, const char* via) {
    if (!lua_isfunction(L, 1))
        return 0;
    pushHooks(L, direction);
    suppressCallLog(L);
    size_t count = lua_objlen(L, -1);
    if (count >= kMaxHooks)
        fail(L, "too many hooks");
    Env& env = envOf(L);
    State& state = stateOf(L);
    if (!state.raknetExplored) {
        state.raknetExplored = true;
        env.explorations.push_back(runHooks);
    }
    lua_pushvalue(L, 1);
    lua_rawseti(L, -2, int(count + 1));
    if (env.log.enabled && !threadInfo(L).internal) {
        log::Event e;
        e.kind = log::Kind::Hook;
        e.seq = env.nextSeq++;
        e.target = via;
        e.callbackId = hookId(L, 1);
        e.args.push_back(log::capture(L, 1));
        logEvent(L, std::move(e));
    }
    return 0;
}

// by Prostone
int removeHook(lua_State* L, const char* direction) {
    if (!lua_isfunction(L, 1))
        return 0;
    pushHooks(L, direction);
    int list = lua_gettop(L);
    int count = lua_objlen(L, list);
    int kept = 0;
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, list, i);
        if (lua_rawequal(L, -1, 1))
            lua_pop(L, 1);
        else
            lua_rawseti(L, list, ++kept);
    }
    for (int i = kept + 1; i <= count; ++i) {
        lua_pushnil(L);
        lua_rawseti(L, list, i);
    }
    return 0;
}

int addSendHook(lua_State* L) {
    return addHook(L, "send", "raknet.add_send_hook");
}
int addReceiveHook(lua_State* L) {
    return addHook(L, "receive", "raknet.add_receive_hook");
}
int removeSendHook(lua_State* L) {
    return removeHook(L, "send");
}
int removeReceiveHook(lua_State* L) {
    return removeHook(L, "receive");
}

int raknetSend(lua_State* L) {
    if (lua_type(L, 1) == LUA_TBUFFER)
        logBytes(L, "raknet.send", 1, checkBytes(L, 1));
    return 0;
}

void openRaknet(Env& env) {
    lua_State* L = env.L;
    lua_newtable(L);
    lua_newtable(L);
    lua_rawsetfield(L, -2, "send");
    lua_newtable(L);
    lua_rawsetfield(L, -2, "receive");
    lua_newtable(L);
    lua_createtable(L, 0, 1);
    lua_pushliteral(L, "k");
    lua_rawsetfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_rawsetfield(L, -2, "ids");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kHooksKey);
    pushOpenLibrary(env, "raknet");
    setApiFunction(L, -1, "raknet.add_send_hook", "add_send_hook", addSendHook);
    setApiFunction(L, -1, "raknet.add_receive_hook", "add_receive_hook", addReceiveHook);
    setApiFunction(L, -1, "raknet.remove_send_hook", "remove_send_hook", removeSendHook);
    setApiFunction(L, -1, "raknet.remove_receive_hook", "remove_receive_hook", removeReceiveHook);
    setApiFunction(L, -1, "raknet.send", "send", raknetSend);
    lua_setreadonly(L, -1, true);
    lua_pop(L, 1);
}

// made by Prostone - leakd.fr
const Module kModule{openRaknet};
const Module kPackets{openPackets, 1000};

}
}
