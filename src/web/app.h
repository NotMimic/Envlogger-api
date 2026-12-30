// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "web/runs.h"
#include "web/versions.h"

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>

namespace httplib {
class Server;
}

namespace web {

class Drafts {
public:
    std::string put(std::string body);
    bool take(const std::string& id, std::string& body);
    bool empty();

private:
    struct Draft {
        std::string body;
        std::chrono::steady_clock::time_point made;
    };
    void forgetOld();
    std::mutex mutex_;
    std::map<std::string, Draft> drafts_;
};

struct Site {
    const ServerConfig& config;
    Versions& versions;
    RunManager& runs;
    int port = 0;
    std::string program;
    int refusedServer = 0;
    Drafts drafts;
    std::atomic<int> sending{0};
    std::atomic<int> followers{0};

    bool outdated(const Version& version) const {
        return !program.empty() && version.server != program && version.build != refusedServer;
    }
};

// LeakD Env Logger
void setUpServer(httplib::Server& server, Site& site);

}
