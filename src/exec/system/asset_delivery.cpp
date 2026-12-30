// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/asset_delivery.h"

#include "core/identity.h"
#include "core/json.h"
#include "core/kept_files.h"
#include "engine/services/media_files.h"
#include "exec/system/beside.h"
#include "exec/system/net.h"

#include <algorithm>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>

namespace rbx::exec::system {
namespace {

namespace fs = std::filesystem;

constexpr const char* kApi = "https://apis.roblox.com/asset-delivery-api/v1/assetId/";
constexpr uintmax_t kMaxKept = uintmax_t(200) << 20;
constexpr size_t kMaxFile = size_t(64) << 20;

fs::path folder() {
    const fs::path settings = identity::settingsFolder();
    return settings.empty() ? settings : settings / "assets";
}

Shelf shelf() {
    return {folder(), kMaxKept, kMaxFile, [](const std::string& name) {
                return !name.empty() && name.size() <= 18 && std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; });
            }};
}

std::string refusal(int status) {
    const std::string answered = "Roblox answered " + std::to_string(status);
    switch (status) {
    case 401: return answered + ": the asset key is not valid";
    case 403: return answered + ": the asset key may not read it";
    case 404: return answered + ": no such asset";
    case 429: return answered + ": too many requests";
    default: return answered;
    }
}

// by LeakD
bool mayAsk(const Config& config, const std::string& address) {
    const std::optional<net::Url> url = net::parseUrl(address);
    return url && net::allowed(config, *url);
}

Delivery load(const Config& config, int64_t id, std::chrono::steady_clock::time_point deadline) {
    Delivery out;
    net::Request where;
    where.url = kApi + std::to_string(id);
    where.redirects = 0;
    where.secure = where.unseen = true;
    if (!mayAsk(config, where.url))
        return out;
    where.headers = {{"x-api-key", config.assetKey}, {"Accept", "application/json"}};
    const net::Response said = net::perform(config, where, deadline);
    out.contacted = said.contacted;
    if (!said.ok) {
        out.origin = "Roblox could not be asked: " + said.error;
        return out;
    }
    if (said.status != 200) {
        out.origin = refusal(said.status);
        return out;
    }
    std::string error;
    const std::optional<json::Value> answer = json::parse(said.body, &error);
    net::Request file;
    file.url = answer && answer->type == json::Value::Type::Object ? answer->getString("location") : std::string();
    file.redirects = 2;
    file.secure = file.unseen = true;
    if (!file.url.starts_with("https://")) {
        out.origin = "Roblox gave no address for it";
        return out;
    }
    net::Response got = net::perform(config, file, deadline);
    out.contacted.insert(out.contacted.end(), got.contacted.begin(), got.contacted.end());
    if (!got.ok || got.status != 200 || got.body.empty()) {
        out.origin = "the address Roblox gave " + (!got.ok ? "could not be asked: " + got.error : got.status != 200 ? "answered " + std::to_string(got.status) : std::string("gave nothing"));
        return out;
    }
    if (got.body.starts_with("\x1f\x8b")) {
        std::optional<std::string> whole = services::files::gunzip(got.body, kMaxFile);
        if (!whole) {
            out.origin = "the file Roblox gave cannot be unpacked";
            return out;
        }
        got.body = std::move(*whole);
    }
    out.found = true;
    out.origin = "Roblox";
    out.body = std::move(got.body);
    return out;
}

// Discord: prostone_hel - leakd.fr
struct Job {
    std::shared_ptr<const Config> config;
    int64_t id;
    std::chrono::steady_clock::time_point deadline;
    bool ahead = false;
    enum class State { Waiting, Loading, Done } state = State::Waiting;
    Delivery result;
};
struct Beside {
    std::mutex mutex;
    std::condition_variable ended;
    std::map<int64_t, std::shared_ptr<Job>> jobs;
    size_t aheadFiles = 0, aheadBytes = 0;
};
constexpr size_t kAheadFiles = 50, kAheadBytes = size_t(100) << 20;
Beside& jobsBeside() {
    static Beside& all = *new Beside;
    return all;
}

void work(const std::shared_ptr<Job>& job) {
    Beside& all = jobsBeside();
    {
        std::lock_guard lock(all.mutex);
        if (job->state != Job::State::Waiting)
            return;
        if (job->ahead && all.aheadBytes >= kAheadBytes) {
            all.jobs.erase(job->id);
            return;
        }
        job->state = Job::State::Loading;
    }
    Delivery result;
    try {
        result = load(*job->config, job->id, job->deadline);
        if (result.found)
            keepFile(shelf(), std::to_string(job->id), result.body);
    } catch (const std::exception&) {
        result = {};
        result.origin = "not enough memory";
    }
    std::lock_guard lock(all.mutex);
    if (job->ahead)
        all.aheadBytes += result.body.size();
    job->result = std::move(result);
    job->state = Job::State::Done;
    all.ended.notify_all();
}

// by LeakD - leakd.fr
bool isHere(int64_t id) {
    std::error_code ec;
    const fs::path kept = folder();
    return !kept.empty() && fs::exists(kept / std::to_string(id), ec);
}

}

bool beginDelivery(const std::shared_ptr<const Config>& config, int64_t id, std::chrono::steady_clock::time_point deadline) {
    Beside& all = jobsBeside();
    const auto begun = [&] {
        const auto at = all.jobs.find(id);
        if (at == all.jobs.end() || at->second->state == Job::State::Waiting)
            return false;
        at->second->ahead = false;
        return true;
    };
    {
        std::lock_guard lock(all.mutex);
        if (begun())
            return true;
    }
    if (isHere(id) || !mayAsk(*config, kApi + std::to_string(id)))
        return false;
    std::shared_ptr<Job> job;
    {
        std::lock_guard lock(all.mutex);
        if (begun())
            return true;
        std::shared_ptr<Job>& known = all.jobs[id];
        if (known && !known->ahead)
            return true;
        if (!known)
            known = std::make_shared<Job>(Job{config, id, deadline});
        known->ahead = false;
        job = known;
    }
    beside([job] { work(job); });
    return true;
}

void beginAhead(const std::shared_ptr<const Config>& config, const std::vector<int64_t>& ids, std::chrono::steady_clock::time_point deadline) {
    Beside& all = jobsBeside();
    for (const int64_t id : ids) {
        if (isHere(id) || !mayAsk(*config, kApi + std::to_string(id)))
            continue;
        std::shared_ptr<Job> job;
        {
            std::lock_guard lock(all.mutex);
            if (all.aheadFiles >= kAheadFiles || all.aheadBytes >= kAheadBytes)
                return;
            std::shared_ptr<Job>& known = all.jobs[id];
            if (known)
                continue;
            job = known = std::make_shared<Job>(Job{config, id, deadline, true});
            ++all.aheadFiles;
        }
        beside([job] { work(job); }, false);
    }
}

// leakd.fr
Delivery deliver(const std::shared_ptr<const Config>& config, int64_t id, std::chrono::steady_clock::time_point deadline) {
    Delivery out;
    Beside& all = jobsBeside();
    std::shared_ptr<Job> job;
    {
        std::lock_guard lock(all.mutex);
        if (const auto at = all.jobs.find(id); at != all.jobs.end()) {
            job = at->second;
            job->ahead = false;
            all.jobs.erase(at);
        }
    }
    if (!job && readKept(shelf(), std::to_string(id), out.body)) {
        out.found = true;
        out.origin = "Roblox, kept from an earlier run";
        return out;
    }
    if (!job)
        job = std::make_shared<Job>(Job{config, id, deadline});
    work(job);
    std::unique_lock lock(all.mutex);
    if (all.ended.wait_until(lock, deadline, [&] { return job->state == Job::State::Done; }))
        return std::move(job->result);
    out.origin = "time limit reached";
    return out;
}

}
