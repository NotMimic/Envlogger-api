// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/config.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rbx::exec::system::net {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct Url {
    std::string scheme;
    std::string host;
    std::string path;
    std::string user;
    int port = 0;
};
std::optional<Url> parseUrl(std::string_view url);

bool allowed(const Config& config, const Url& url);
bool socketAllowed(const Config& config, const Url& url);
bool reachable(const Config& config, const Url& url, std::string& error);
bool addressAllowed(const Config& config, const Url& url);
bool direct(const Config& config, const Url& url);

#ifdef _WIN32
bool asksNoCertificateAddress(void* request);

struct Lane {
    struct Start {
        std::atomic<int> sender{0};
        std::mutex mutex;
        std::string first;
    };
    std::shared_ptr<Start> start;
    int who = 0;
    bool take() const {
        int nobody = 0;
        return !start || start->sender.compare_exchange_strong(nobody, who) || nobody == who;
    }
};
void lead(void* request, const Url& relay, const Lane& lane);

// made by Prostone - leakd.fr
class AddressGuard {
public:
    AddressGuard() = default;
    AddressGuard(const AddressGuard&) = delete;
    ~AddressGuard() { disarm(); }
    bool arm(void* request, bool anywhere = false, Lane lane = {});
    uintptr_t context() const { return request_ ? reinterpret_cast<uintptr_t>(this) : 0; }
    bool refused() const { return refused_; }
    bool beaten() const { return beaten_; }
    bool closed() const { return refused_ || beaten_; }
    bool connected() const { return connected_ || sent_; }
    bool sent() const { return sent_; }
    bool kept() const { return sent_ && !connected_; }
    bool answered() const { return answered_; }
    void disarm();

private:
    struct Callback;
    void* request_ = nullptr;
    Lane lane_;
    bool anywhere_ = false, refused_ = false, beaten_ = false, connected_ = false, sent_ = false, answered_ = false;
};
#endif

struct Request {
    std::string url;
    std::string method = "GET";
    Headers headers;
    std::string body;
    int redirects = -1;
    bool secure = false;
    std::string by;
    bool ahead = false;
    bool unseen = false;
};

struct Response {
    bool ok = false;
    std::string error;
    std::string curlError;
    int status = 0;
    std::string statusMessage;
    Headers headers;
    std::string body;
    const char* source = "simulated";
    std::string refusedHost;
    std::vector<std::string> contacted;
    double seconds = 0;
};

// LeakD Env Logger
std::shared_ptr<const Config> settingsOf(const Config& config);

std::optional<Response> known(const Config& config, const Request& request, bool* earlier = nullptr);
Response ask(const Config& config, const Request& request, std::chrono::steady_clock::time_point deadline);
void askAhead(const std::shared_ptr<const Config>& config, const Request& like, const std::vector<std::string>& addresses, std::chrono::steady_clock::time_point deadline);
size_t askedInVain();
Response perform(const Config& config, const Request& request, std::chrono::steady_clock::time_point deadline);

const char* statusText(int status);

}
