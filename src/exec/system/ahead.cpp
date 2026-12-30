// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/ahead.h"

#include "core/json.h"
#include "core/kept_files.h"
#include "exec/system/beside.h"
#include "exec/system/file_hosts.h"

#include <algorithm>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace rbx::exec::system::net {
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMostOfCode = 60, kMostAhead = 150, kMostBytes = size_t(100) << 20;
constexpr int kForgotten = 5;

struct Wanted {
    std::string address;
    char kind = 'g';
    std::vector<std::string> to;
    int missed = 0;
};
struct Code {
    std::vector<Wanted> before, now;
    bool saving = false, news = false;
};
struct Early {
    enum class State { Waiting, Asking, Done } state = State::Waiting;
    Response response;
};
struct All {
    std::mutex mutex;
    std::condition_variable done;
    std::map<std::string, Code> codes;
    std::map<std::string, std::shared_ptr<Early>> early;
    std::set<std::string> asked;
    size_t begun = 0, bytes = 0;
};
All& all() {
    static All& one = *new All;
    return one;
}

// made by Prostone - leakd.fr
std::string nameOf(const std::string& code) { return "n-" + code.substr(0, 40); }

std::vector<Wanted> notesOf(const std::string& code) {
    std::vector<Wanted> out;
    std::string text;
    if (!readKept(httpCacheShelf(), nameOf(code), text))
        return out;
    const std::optional<json::Value> notes = json::parse(text);
    const json::Value* list = notes ? notes->find("asked") : nullptr;
    if (!list || notes->getInt("format") != 1 || list->type != json::Value::Type::Array)
        return out;
    for (const json::Value& one : list->array) {
        Wanted wanted{one.getString("address"), one.getString("kind") == "r" ? 'r' : 'g', {}, int(one.getInt("missed"))};
        if (out.size() >= kMostOfCode || !givesFiles(wanted.address))
            continue;
        if (const json::Value* to = one.find("to"); to && to->type == json::Value::Type::Array)
            for (const json::Value& address : to->array)
                wanted.to.push_back(address.string);
        out.push_back(std::move(wanted));
    }
    return out;
}

std::string written(const Code& code) {
    std::vector<Wanted> list = code.now;
    for (Wanted wanted : code.before)
        if (std::none_of(code.now.begin(), code.now.end(), [&](const Wanted& w) { return w.address == wanted.address && w.kind == wanted.kind; }) && ++wanted.missed < kForgotten)
            list.push_back(std::move(wanted));
    if (list.size() > kMostOfCode)
        list.resize(kMostOfCode);
    std::string out = "{\"format\":1,\"asked\":[";
    for (const Wanted& wanted : list) {
        out += out.back() == '[' ? "\n{\"address\":" : ",\n{\"address\":";
        json::escapeString(out, wanted.address);
        out += std::string(",\"kind\":\"") + wanted.kind + "\",\"missed\":" + std::to_string(wanted.missed) + ",\"to\":[";
        for (size_t i = 0; i < wanted.to.size(); ++i) {
            out += i ? "," : "";
            json::escapeString(out, wanted.to[i]);
        }
        out += "]}";
    }
    return out + "]}\n";
}

void note(const std::string& by, Wanted wanted) {
    All& a = all();
    {
        std::lock_guard lock(a.mutex);
        Code& code = a.codes[by];
        if (code.now.size() >= kMostOfCode || std::any_of(code.now.begin(), code.now.end(), [&](const Wanted& w) { return w.address == wanted.address && w.kind == wanted.kind; }))
            return;
        code.now.push_back(std::move(wanted));
        code.news = true;
        if (std::exchange(code.saving, true))
            return;
    }
    beside([by] {
        All& a = all();
        for (;;) {
            std::string text;
            {
                std::lock_guard lock(a.mutex);
                Code& code = a.codes[by];
                if (!std::exchange(code.news, false)) {
                    code.saving = false;
                    return;
                }
                text = written(code);
            }
            keepFile(httpCacheShelf(), nameOf(by), text);
        }
    }, false);
}

// LeakD Env Logger
void begin(const std::shared_ptr<const Config>& config, const std::vector<Wanted>& list, Clock::time_point deadline, Reach reach) {
    All& a = all();
    for (const Wanted& wanted : list) {
        std::string from = wanted.address;
        for (const std::string& to : wanted.to) {
            toldRedirect(from, to);
            from = to;
        }
        const std::optional<Url> url = parseUrl(wanted.address);
        if (!url || !allowed(*config, *url))
            continue;
        auto early = std::make_shared<Early>();
        {
            std::lock_guard lock(a.mutex);
            const std::string key = wanted.kind + wanted.address;
            if (a.begun >= kMostAhead || !a.asked.insert(key).second)
                continue;
            a.early[key] = early;
            ++a.begun;
        }
        Request request;
        request.url = wanted.address;
        request.headers = plainHeaders(*config, wanted.kind);
        request.ahead = true;
        beside([early, config, request, deadline, reach] {
            All& a = all();
            {
                std::lock_guard lock(a.mutex);
                if (early->state != Early::State::Waiting || a.bytes >= kMostBytes)
                    return;
                early->state = Early::State::Asking;
            }
            Response response;
            try {
                response = reach(*config, request, deadline);
            } catch (const std::exception&) {
            }
            {
                std::lock_guard lock(a.mutex);
                a.bytes += response.body.size();
                early->response = std::move(response);
                early->state = Early::State::Done;
            }
            a.done.notify_all();
        }, false);
    }
}

// by LeakD
}

void beginAhead(const std::shared_ptr<const Config>& config, const Request& like, const std::vector<std::string>& addresses, Clock::time_point deadline, Reach reach) {
    const char kind = plainKind(*config, like);
    std::vector<Wanted> list;
    for (const std::string& address : addresses)
        if (kind && givesFiles(address))
            list.push_back({address, kind, {}});
    begin(config, list, deadline, reach);
}

size_t askedInVain() {
    All& a = all();
    std::lock_guard lock(a.mutex);
    return size_t(std::count_if(a.early.begin(), a.early.end(), [](const auto& one) { return one.second->state != Early::State::Waiting; }));
}

Response askedAhead(const Config& config, const Request& request, Clock::time_point deadline, Reach reach) {
    const char kind = plainKind(config, request);
    if (!kind || !givesFiles(request.url))
        return reach(config, request, deadline);
    All& a = all();
    bool first;
    {
        std::lock_guard lock(a.mutex);
        a.asked.insert(kind + request.url);
        first = !request.by.empty() && a.codes.size() < 500 && a.codes.try_emplace(request.by).second;
    }
    if (first) {
        std::vector<Wanted> before = notesOf(request.by);
        {
            std::lock_guard lock(a.mutex);
            a.codes[request.by].before = before;
        }
        begin(settingsOf(config), before, deadline, reach);
    }
    std::optional<Response> response;
    {
        std::unique_lock lock(a.mutex);
        if (const auto at = a.early.find(kind + request.url); at != a.early.end()) {
            const std::shared_ptr<Early> early = at->second;
            a.early.erase(at);
            if (early->state == Early::State::Waiting)
                early->state = Early::State::Asking;
            else if (a.done.wait_until(lock, deadline, [&] { return early->state == Early::State::Done; }) && early->response.ok)
                response = early->response;
        }
    }
    if (!response)
        response = reach(config, request, deadline);
    if (response->ok && !request.by.empty())
        note(request.by, {request.url, kind, toldFrom(request.url)});
    return std::move(*response);
}

// Discord: prostone_hel - leakd.fr
}
