// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <string_view>

struct lua_State;

namespace rbx {

namespace exec::system::net {
struct Request;
struct Response;
}
namespace log {
struct Event;
}

class CodeObserver {
public:
    virtual ~CodeObserver() = default;

    virtual bool answer(const exec::system::net::Request& request, exec::system::net::Response& response) = 0;
    virtual void answered(lua_State* L, const char* via, const exec::system::net::Request& request,
        const exec::system::net::Response& response) = 0;
    virtual void notContacted(lua_State* L, const char* via, const std::string& url) = 0;

    virtual void given(lua_State* L, const char* via, const std::string& name, const std::string& contents) = 0;

    virtual void loaded(lua_State* L, const char* via, const std::string& chunkName, const std::string& source,
        lua_State* holder, const std::string& error) = 0;
    virtual void raised(lua_State* L, const std::string& message) = 0;
    virtual void happened(lua_State* L, const log::Event& event) = 0;

    virtual bool brief() const { return false; }
    virtual bool wants(const char*) { return true; }
    virtual bool explores(lua_State*, int) { return true; }
    enum class End { No, Idle, Now };
    virtual End ends(double) { return End::No; }
    virtual bool ended() const { return false; }
    virtual std::string ending(bool) { return {}; }
};

void codeLoaded(lua_State* L, const char* via, const std::string& chunkName, const std::string& source, lua_State* holder,
    const std::string& error);

}

// by Prostone
