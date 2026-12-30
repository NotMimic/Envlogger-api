// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct lua_State;
struct Closure;
struct Proto;
struct LuaTable;

namespace rbx {

class Env;

class Libraries {
public:
    Libraries(Env& env, lua_State* L);
    ~Libraries();
    void loaded(lua_State* holder);
    bool quiet(const lua_State* L) const;
    void safepoint(lua_State* L);
    void happened(lua_State* L, log::Event& event);

private:
    struct Chunk {
        const Proto* main = nullptr;
        uint16_t number = 0;
        bool library = false, over = false;
        std::string name;
    };
    struct Run {
        const lua_State* L = nullptr;
        int depth = 0;
        const Closure* function = nullptr;
        uint64_t seq = 0;
        uint16_t number = 0, chunk = 0;
        uint32_t callback = 0, scope = 0;
        std::string target, member, made;
    };
    struct Callback {
        uint32_t id = 0;
        std::string label;
    };

// made by Prostone - leakd.fr
    bool isLibrary(size_t chunk) const { return chunk && chunks_[chunk].library; }
    void look(lua_State* L);
    void began(Run&& run);
    Run ended(size_t at);
    void rest();
    void settle(const lua_State* L, int depth);
    void opened(lua_State* L, size_t chunk, int first, int count);
    void called(lua_State* L, const Closure* function, int depth, int given);
    void entered(lua_State* L, int frame);
    void close(lua_State* L, Run run, int first, int count, bool failed);
    void tell(lua_State* L, log::Event&& event);
    std::string pathOf(int table);
    std::string holderOf(const Closure* function, std::string& key, uint64_t& holder);
    void remember(int table, const std::string& name);
    std::string freshName(std::string name);
    void nameFunctions(int value, const std::string& label, int level);
    void dress(log::Value& v, int level) const;
    bool holdsNamed(const log::Value& v, int level) const;
    uint16_t during(const lua_State* L, size_t chunk, uint32_t scope) const;
    uint16_t next() { return uint16_t(numbers_ < 0xFFFF ? ++numbers_ : 0xFFFF); }

    Env& env_;
    lua_State* own_ = nullptr;
    std::vector<Chunk> chunks_;
    size_t pending_ = 0;
    std::vector<Run> runs_;
    const lua_State* last_ = nullptr;
    int lastDepth_ = 0;
    std::unordered_map<uint64_t, std::string> names_;
    std::unordered_map<std::string, int> used_;
    std::unordered_map<uint64_t, Callback> callbacks_;
    std::unordered_map<uint32_t, uint16_t> within_;
    std::unordered_map<const Proto*, size_t> told_;
    int objects_ = 0;
    int kept_ = 0;
    size_t all_ = 0;
    uint32_t numbers_ = 0;
    bool telling_ = false, full_ = false;
};

extern constinit thread_local Libraries *gLibraries, *gWatched;
void openLibraries(Env& env, lua_State* L);
void closeLibraries(Env& env);

}

// LeakD Env Logger
