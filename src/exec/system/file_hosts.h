// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "exec/system/net.h"

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace rbx::exec::system::net {

char plainKind(const Config& config, const Request& request);
Headers plainHeaders(const Config& config, char kind);
bool givesFiles(const std::string& address);

std::vector<std::string> leadsTo(const std::string& address);
void toldRedirect(const std::string& from, const std::string& to);
std::vector<std::string> toldFrom(const std::string& address);

struct Way {
    std::string last;
    Headers redirects;
    bool first = false;
};
Way wayOf(const std::string& address, std::chrono::steady_clock::time_point deadline);
void wayFound(const std::string& address, const std::string& last, const Headers& redirects);

struct KeptAnswer {
    Response response;
    bool fresh = false;
    std::string etag, modified;
};
std::optional<KeptAnswer> keptAnswer(const std::string& address);
void keepAnswer(const std::string& address, const Response& response);
Response stillTheSame(KeptAnswer&& kept, const Response& said);

}
