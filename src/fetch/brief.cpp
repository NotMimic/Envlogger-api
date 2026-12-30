// LeakD Env Logger - by Prostone - leakd.fr
#include "fetch/collector.h"

#include "core/log.h"
#include "engine/env.h"
#include "engine/scheduler.h"
#include "exec/system/net.h"
#include "fetch/names.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace rbx::fetch {

namespace net = exec::system::net;

namespace {

constexpr int kSame = 3, kAlike = 20;
constexpr int kErrors = 200;

log::Value word(std::string text) {
    log::Value v;
    v.type = log::Value::Type::Datatype;
    v.text = std::move(text);
    return v;
}

}

void Collector::record(log::Event&& event) {
    event.time = env_->scheduler->time();
    event.seq = env_->nextSeq++;
    env_->log.emit(std::move(event));
}

void Collector::tellRequest(const char* via, const net::Request& request, const net::Response& response, const Asker& by) {
    const std::string to = request.method + " " + request.url;
    if (lines_.size() > 10'000 || ++lines_[to] > kSame || ++lines_[to.substr(0, to.find('?')) + "?"] > kAlike)
        return;
    log::Event e;
    e.kind = log::Kind::Http;
    e.target = via + (by.file < 0 ? std::string() : ", " + place(by));
    const std::string url = shareable(request.url);
    e.args.push_back(log::captureString(url.data(), url.size()));
    e.message = request.method;
    if (std::string_view(response.source) == "simulated" && response.ok) {
        e.results.push_back(word("not sent"));
    } else if (response.ok) {
        e.results.push_back(word(std::to_string(response.status) + (response.status >= 400 && !response.statusMessage.empty() ? " " + shownText(response.statusMessage, 60) : "") +
                                 ", " + sizeText(response.body.size())));
    } else {
        e.failed = true;
        e.message += ": " + shareable(shownText(response.error, 300));
    }
    record(std::move(e));
}

// leakd.fr
void Collector::tellLoad(int index, const char* via, const Asker& by) {
    const File& file = files_[index];
    log::Event e;
    e.kind = log::Kind::Load;
    e.target = (file.name.empty() ? tag(index) + ", not kept" : file.name) + (by.file < 0 ? "" : ", by " + place(by)) + " ";
    e.args.push_back(word(via));
    if (!file.compiled) {
        e.failed = true;
        e.message = shareable(file.note.empty() ? file.error : file.note);
    }
    record(std::move(e));
}

void Collector::tellError(int file, const std::string& message) {
    const std::string text = shareable(shownText(readable(message)));
    if (lines_.size() > 10'000 || ++lines_["error " + text] > 1 || ++lines_["errors"] > kErrors)
        return;
    log::Event e;
    e.kind = log::Kind::Error;
    e.message = text;
    if (file >= 0)
        e.target = tag(file);
    record(std::move(e));
}

void Collector::tellKick(int file, const std::string& message) {
    log::Event e;
    e.kind = log::Kind::Call;
    e.member = "Kick";
    e.target = "Kick" + (file < 0 ? std::string() : " by " + tag(file)) + " ";
    const std::string text = shareable(message);
    e.args.push_back(log::captureString(text.data(), text.size()));
    record(std::move(e));
}

std::string Collector::ending() const {
    if (whole_ || files_.empty())
        return state_;
    if (!kicks_.empty() && kicks_.back().first >= 0 && lastStage() == kicks_.back().first)
        return "kicked";
    if (codes_ < keyBox_)
        return "a key is wanted";
    if (lastStage() && mainScript() < 0)
        return "main script not reached";
    static constexpr std::string_view kAssets = "assetdelivery.roblox.com";
    size_t missed = 0;
    for (const Failure& f : failures_)
        missed += (f.method == "GET" || f.method == "HEAD") && f.url.find(kAssets) == std::string::npos &&
                  std::none_of(files_.begin(), files_.end(), [&](const File& file) { return std::find(file.urls.begin(), file.urls.end(), f.url) != file.urls.end(); });
    for (const auto& [name, host] : hosts_)
        if (name != kAssets)
            missed += host.urls.size();
    return !missed ? "all fetched" : files_.size() == 1 ? "nothing fetched" : std::to_string(missed) + " not fetched";
}

// by Prostone
std::string Collector::ending(bool ok) {
    if (whole_ || env_->hostMemoryEnded || (env_->expired() && !stopped_))
        return {};
    std::lock_guard lock(mutex_);
    return ok ? ending() : "the script raised an error";
}

}
