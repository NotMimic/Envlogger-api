// LeakD Env Logger - by Prostone - leakd.fr
#include "web/runs.h"

#include "engine/effort.h"
#include "web/asset_key.h"
#include "web/process.h"
#include "web/util.h"
#include "web/walls.h"

#include "core/config.h"
#include "core/identity.h"
#include "core/json.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <stop_token>

namespace web {
namespace {

constexpr const char* kScript = "script.luau";
constexpr const char* kLog = "log.txt";
constexpr const char* kRecords = "events.jsonl";
constexpr const char* kTexts = "texts.bin";
constexpr uint64_t kMostText = 64u << 20;
constexpr std::chrono::milliseconds kGlance{10}, kStretch{40};
constexpr uint64_t kLongFold = 2u << 20;
constexpr const char* kFolded = "log.folded.txt";
constexpr const char* kRebuilt = "reconstructed.luau";
constexpr const char* kFetched = "files";
constexpr const char* kAbout = "run.json";

int furtherRun(const std::filesystem::path& directory) {
    const std::string begins = std::string(kLog) + ".run-";
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        const std::u8string name = it->path().filename().u8string();
        const std::string_view text(reinterpret_cast<const char*>(name.data()), name.size());
        if (int run = 0; text.starts_with(begins) && std::from_chars(text.data() + begins.size(), text.data() + text.size(), run).ec == std::errc()) return run;
    }
    return 0;
}

uint64_t sizeOf(const std::filesystem::path& file) {
    std::error_code ec;
    auto size = std::filesystem::file_size(file, ec);
    return ec ? 0 : size;
}

// by Prostone
std::string crashName(unsigned long code) {
    const char* name = nullptr;
    switch (code) {
    case 0xC0000005: name = "access violation"; break;
    case 0xC00000FD: name = "stack overflow"; break;
    case 0xC0000409: name = "aborted"; break;
    case 0xC0000374: name = "heap corruption"; break;
    case 0xC000001D: name = "illegal instruction"; break;
    case 0xC0000094: name = "integer division by zero"; break;
    case 0xC0000017: name = "out of memory"; break;
    case 0xC0000135: name = "a DLL is missing"; break;
    case 0x80000003: name = "breakpoint"; break;
    default: break;
    }
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string text = "exit code 0x";
    for (int shift = 28; shift >= 0; shift -= 4) text += hex[(code >> shift) & 0xF];
    return name ? std::string(name) + ", " + text : text;
}

Status judge(const ProcessOutcome& process, const LogSummary& log, const ServerConfig& config, int timeout,
    std::string& detail) {
    const std::string limit = std::to_string(timeout) + " s";
    std::string says = process.errorOutput.substr(0, 1000);
    while (!says.empty() && (says.back() == '\n' || says.back() == '\r')) says.pop_back();
    if (!process.started) {
        detail = process.error;
        return Status::EngineError;
    }
    if (process.cancelled) {
        detail = "You stopped it";
        return Status::Stopped;
    }
    if (process.timedOut) {
        detail = log.ended ? "The script had ended, but rebuilding it took too long and the engine was stopped. The log "
                             "is complete"
                           : "The engine did not stop by itself and was killed";
        return Status::TimeLimit;
    }
    if (process.memoryLimit) {
        detail = "The engine reached its " + std::to_string(config.jobMemoryMB) + " MB process limit";
        return Status::MemoryLimit;
    }
    unsigned long code = process.exitCode;
    if (code == 2) {
        detail = says.empty() ? "The engine refused its settings" : says;
        return Status::EngineError;
    }
    if (code != 0 && code != 1 && code != 3) {
        detail = "The engine crashed (" + crashName(code) + ")";
        return Status::Crashed;
    }
    if (code == 3) {
        if (log.timeLimit) {
            detail = "The script was still busy after " + limit + " and the engine was ended";
            return Status::TimeLimit;
        }
        if (says.find("bad alloc") != std::string::npos || says.find("bad_alloc") != std::string::npos) {
            detail = "The engine ran out of memory";
            return Status::MemoryLimit;
        }
        detail = says.empty() ? "The engine stopped with a fatal error" : "The engine stopped: " + says;
        return Status::Crashed;
    }
    if (!log.ended && !log.logFull) {
        detail = "The engine exited before finishing the log" + (says.empty() ? std::string() : ": " + says);
        return Status::Crashed;
    }
    if (log.timeLimit) {
        detail = log.machineBusy ? "The computer was busy: the script got less than its " + limit + " and was stopped" : "The script was still running after " + limit + " and was stopped";
        return Status::TimeLimit;
    }
    if (log.memoryError) {
        detail = log.memoryWhy.empty() ? "The script ran out of memory (limit " + std::to_string(config.memoryMB) + " MB)"
                                       : "The run took more memory than this computer can spare, and was ended. The log is complete up to there";
        return Status::MemoryLimit;
    }
    if (!log.hangs.empty()) {
        detail = "The script hangs and was stopped: " + log.hangs;
        return Status::EndlessLoop;
    }
    if (code == 1) {
        if (log.logFull && process.seconds >= timeout) {
            detail = "The script was still running after " + limit + " and was stopped";
            return Status::TimeLimit;
        }
        if (log.errors.empty()) detail = "The script raised an error that was not recorded";
        else if (log.errors.front().empty()) detail = "The script raised an error value the log shows no text for";
        else detail = log.errors.front();
        return Status::ScriptError;
    }
    if (size_t errors = log.counts[kError])
        detail = std::to_string(errors) + (errors == 1 ? " error was" : " errors were") + " raised inside callbacks";
    return Status::Finished;
}

// made by Prostone - leakd.fr
void hide(std::string& text, const std::string& secret, std::string_view shown) {
    if (secret.size() < 4) return;
    for (size_t at = 0; (at = text.find(secret, at)) != std::string::npos; at += shown.size()) text.replace(at, secret.size(), shown);
}

void hideProxy(std::string& text, const std::string& proxy) {
    if (proxy.empty()) return;
    const size_t start = proxy.find("://") + 3, at = proxy.rfind('@');
    const std::string host = proxy.substr(at == std::string::npos ? start : at + 1);
    hide(text, proxy.substr(start), "<proxy>");
    hide(text, host, "<proxy>");
    hide(text, host.substr(0, host.rfind(':')), "<proxy>");
    if (at == std::string::npos) return;
    const std::string account = proxy.substr(start, at - start), password = account.substr(account.find(':') + 1);
    hide(text, account, "<proxy account>");
    hide(text, password, "<proxy password>");
    hide(text, account.substr(0, account.find(':')), "<proxy account>");
    std::string plain;
    for (size_t i = 0; i < password.size(); ++i) {
        unsigned value = 0;
        if (password[i] == '%' && i + 2 < password.size() && std::from_chars(&password[i + 1], &password[i + 1] + 2, value, 16).ec == std::errc()) i += 2;
        else value = static_cast<unsigned char>(password[i]);
        plain += char(value);
    }
    hide(text, plain, "<proxy password>");
}

bool isRunId(const std::string& name) {
    return name.size() == 32 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
}

}

const char* statusName(Status status) {
    switch (status) {
    case Status::Finished: return "finished";
    case Status::ScriptError: return "script_error";
    case Status::EndlessLoop: return "endless_loop";
    case Status::TimeLimit: return "time_limit";
    case Status::MemoryLimit: return "memory_limit";
    case Status::Crashed: return "crashed";
    case Status::EngineError: return "engine_error";
    case Status::Stopped: return "stopped";
    }
    return "engine_error";
}

// LeakD Env Logger
Run::~Run() {
    std::error_code ec;
    if (!directory.empty()) std::filesystem::remove_all(directory, ec);
}

RunManager::RunManager(const ServerConfig& config, const Versions& versions) : config_(config), versions_(versions) {
    adopt();
    for (int i = 0; i < config_.maxConcurrent; ++i) workers_.emplace_back([this] { work(); });
    after_ = std::thread([this] { later(); });
}

RunManager::~RunManager() { shutdown(); }

void RunManager::shutdown() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        for (auto& [id, run] : runs_) run->cancel = true;
    }
    join();
    std::lock_guard lock(mutex_);
    queue_.clear();
    finished_.clear();
    runs_.clear();
}

void RunManager::join() {
    leaving_ = true;
    wake_.notify_all();
    chores_.notify_all();
    for (std::thread& worker : workers_)
        if (worker.joinable()) worker.join();
    if (after_.joinable()) after_.join();
}

void RunManager::later() {
    std::unique_lock lock(mutex_);
    for (;;) {
        chores_.wait(lock, [this] { return stopping_ || !unread_.empty() || toFold_; });
        if (stopping_) return;
        std::shared_ptr<Run> read, fold;
        if (!unread_.empty()) {
            read = std::move(unread_.back());
            unread_.pop_back();
        } else {
            fold = std::exchange(toFold_, nullptr);
            if (!roomy()) fold.reset();
        }
        lock.unlock();
        if (read && read.use_count() > 1) readLog(*read);
        if (fold) folded(*fold);
        read.reset();
        fold.reset();
        lock.lock();
    }
}

// by LeakD
bool RunManager::closeWhenIdle(const std::function<bool()>& giveUp) {
    std::unique_lock lock(mutex_);
    while (pending_ || stopping_) {
        idle_.wait_for(lock, std::chrono::milliseconds(200));
        if (giveUp()) return false;
    }
    closing_ = true;
    return true;
}

bool RunManager::closing() {
    std::lock_guard lock(mutex_);
    return closing_;
}

void RunManager::leave() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    join();
    int order = 0;
    for (const std::string& id : finished_) {
        Run& run = *runs_[id];
        const RunOptions& options = run.options;
        const Outcome& outcome = run.outcome;
        Json json;
        json.beginObject().field("order", ++order).field("build", run.build);
        json.field("engineBuilt", static_cast<long long>(run.engineBuilt));
        json.field("fetch", options.fetch).field("followAll", options.followAll).field("operations", options.operations);
        json.field("suppose", options.suppose).field("internet", options.internet).field("proxied", options.proxied);
        json.field("keepDownloads", options.keepDownloads);
        json.field("context", options.context).field("executorName", options.executorName);
        json.field("executorVersion", options.executorVersion).field("placeId", options.placeId);
        json.field("userName", options.userName).field("timeout", options.timeoutSeconds);
        json.key("allowHosts").beginArray();
        for (const std::string& host : options.allowHosts) json.value(host);
        json.endArray();
        json.field("status", statusName(outcome.status)).field("detail", outcome.detail);
        json.field("exitCode", outcome.exitCode).field("seconds", outcome.seconds).endObject();
        std::ofstream(run.directory / kAbout, std::ios::binary) << json.str();
        run.directory.clear();
    }
    std::lock_guard lock(mutex_);
    runs_.clear();
    finished_.clear();
}

// Discord: prostone_hel - leakd.fr
void RunManager::adopt() {
    std::vector<std::pair<long long, std::shared_ptr<Run>>> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(config_.directory, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string id = narrow(it->path().filename().wstring());
        std::error_code local;
        if (!isRunId(id) || !it->is_directory(local)) continue;
        auto run = std::make_shared<Run>();
        run->id = id;
        run->directory = it->path();
        std::ifstream file(run->directory / kAbout, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        file.close();
        std::optional<rbx::json::Value> json = rbx::json::parse(text, nullptr, 8);
        if (!json) continue;
        RunOptions& options = run->options;
        options.fetch = json->getBool("fetch");
        options.followAll = json->getBool("followAll");
        options.operations = json->getBool("operations");
        options.suppose = json->getBool("suppose", true);
        options.keepDownloads = json->getBool("keepDownloads", true);
        options.internet = json->getBool("internet");
        options.proxied = json->getBool("proxied");
        options.context = json->getString("context", options.context);
        options.executorName = json->getString("executorName");
        options.executorVersion = json->getString("executorVersion");
        options.placeId = json->getString("placeId");
        options.userName = json->getString("userName");
        options.timeoutSeconds = int(json->getInt("timeout", options.timeoutSeconds));
        if (const rbx::json::Value* hosts = json->find("allowHosts"))
            for (const rbx::json::Value& host : hosts->array) options.allowHosts.push_back(host.string);
        const std::string status = json->getString("status");
        for (Status s : {Status::Finished, Status::ScriptError, Status::EndlessLoop, Status::TimeLimit, Status::MemoryLimit, Status::Crashed, Status::Stopped})
            if (status == statusName(s)) run->outcome.status = s;
        run->outcome.detail = json->getString("detail");
        run->outcome.exitCode = static_cast<unsigned long>(json->getInt("exitCode"));
        run->outcome.seconds = json->getNumber("seconds");
        run->build = int(json->getInt("build"));
        run->engineBuilt = json->getInt("engineBuilt");
        measure(*run);
        run->unread = true;
        run->state = State::Done;
        found.emplace_back(json->getInt("order"), std::move(run));
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [order, run] : found) {
        finished_.push_back(run->id);
        unread_.push_back(run);
        runs_[run->id] = std::move(run);
    }
    evict();
}

// by LeakD - leakd.fr
void RunManager::gather(Run& run) {
    readLog(run);
    measure(run);
}

void RunManager::readLog(Run& run) {
    std::lock_guard live(run.liveMutex);
    if (run.whole) return;
    EventLog none;
    run.log.complete(run.live ? *run.live : none, run.directory / kLog, run.directory / kRecords);
    run.live.reset();
    run.whole = true;
    run.unread = false;
}

void RunManager::measure(Run& run) {
    run.outcome.logBytes = sizeOf(run.directory / kLog);
    run.outcome.recordBytes = sizeOf(run.directory / kRecords);
    run.outcome.scriptBytes = sizeOf(run.directory / kRebuilt);
    if (run.options.fetch) run.fetched.load(run.directory / kFetched);
}

bool RunManager::live(Run& run, const std::function<void(EventLog&)>& look) {
    std::lock_guard live(run.liveMutex);
    {
        std::lock_guard lock(mutex_);
        if (run.state != State::Running) return false;
    }
    if (run.whole) return look(run.log), true;
    follow(run, kGlance);
    look(*run.live);
    return true;
}

void RunManager::follow(Run& run, std::chrono::milliseconds most) {
    if (!run.live) run.live = std::make_unique<EventLog>();
    run.live->follow(run.directory / kLog, run.directory / kRecords, most);
}

void RunManager::await(const Run& run, std::chrono::milliseconds most, bool begins) {
    constexpr int kMaxAwaiting = 4;
    const auto end = std::chrono::steady_clock::now() + most;
    std::unique_lock lock(mutex_);
    if (awaiting_ >= kMaxAwaiting) return;
    ++awaiting_;
    while (run.state != State::Done && !stopping_ && std::chrono::steady_clock::now() < end) {
        if (begins && run.state == State::Running) {
            lock.unlock();
            const bool begun = sizeOf(run.directory / kLog) > 0;
            lock.lock();
            if (begun) break;
        }
        idle_.wait_until(lock, begins ? std::min(end, std::chrono::steady_clock::now() + std::chrono::milliseconds(10)) : end);
    }
    --awaiting_;
}

// leakd.fr
std::shared_ptr<Run> RunManager::submit(const std::string& source, RunOptions options, std::string& error) {
    {
        std::lock_guard lock(mutex_);
        if (closing_) {
            error = "The server is changing to a new version. Try again in a moment";
            return nullptr;
        }
        if (stopping_ || pending_ >= size_t(config_.maxConcurrent) + size_t(config_.maxQueue)) {
            error = "Too many runs are waiting. Stop one or try again in a moment";
            return nullptr;
        }
        ++pending_;
    }
    auto run = std::make_shared<Run>();
    run->id = randomHex(16);
    run->options = std::move(options);
    run->options.proxied = !config_.proxy.empty();
    run->directory = config_.directory / run->id;
    std::error_code ec;
    bool stored = std::filesystem::create_directories(run->directory, ec) && !ec;
    if (stored) {
        std::ofstream file(run->directory / kScript, std::ios::binary);
        file.write(source.data(), std::streamsize(source.size()));
        file.close();
        stored = !file.fail();
    }
    std::lock_guard lock(mutex_);
    if (!stored) {
        --pending_;
        error = "The script could not be written to the temporary directory";
        return nullptr;
    }
    runs_[run->id] = run;
    queue_.push_back(run);
    wake_.notify_one();
    return run;
}

std::shared_ptr<Run> RunManager::find(const std::string& id) {
    std::shared_ptr<Run> run;
    {
        std::lock_guard lock(mutex_);
        auto it = runs_.find(id);
        if (it != runs_.end()) run = it->second;
    }
    if (run && run->unread) readLog(*run);
    return run;
}

// by Prostone
void RunManager::cancel(const std::string& id) {
    std::shared_ptr<Run> run;
    {
        std::lock_guard lock(mutex_);
        auto it = runs_.find(id);
        if (it == runs_.end() || it->second->state == State::Done) return;
        run = it->second;
        run->cancel = true;
        auto queued = std::find(queue_.begin(), queue_.end(), run);
        if (queued == queue_.end()) return;
        queue_.erase(queued);
    }
    std::error_code ec;
    std::filesystem::remove(run->directory / kScript, ec);
    run->outcome.status = Status::Stopped;
    run->outcome.detail = "Stopped before it started";
    finish(run);
}

std::string RunManager::quiet(std::string text, const RunOptions& options) const {
    hide(text, options.key, "<script_key>");
    hide(text, options.hwid, "<hwid>");
    hide(text, options.allowPost, "that host");
    hideProxy(text, config_.proxy);
    return text;
}

RunSnapshot RunManager::snapshot(const Run& run) {
    RunSnapshot out;
    std::lock_guard lock(mutex_);
    out.state = run.state;
    if (run.state == State::Queued) {
        for (size_t i = 0; i < queue_.size(); ++i)
            if (queue_[i].get() == &run) out.queuePosition = int(i + 1);
        out.noMemory = running_ < config_.maxConcurrent && !roomy();
    } else if (run.state == State::Running) {
        out.elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - run.started).count();
        out.logBytes = sizeOf(run.directory / kLog);
        out.further = furtherRun(run.directory);
    }
    return out;
}

bool RunManager::roomy() const {
    MEMORYSTATUSEX machine{};
    machine.dwLength = sizeof machine;
    if (!config_.spareMB || !GlobalMemoryStatusEx(&machine)) return true;
    const uint64_t left = std::min(machine.ullAvailPhys, machine.ullAvailPageFile) >> 20;
    const uint64_t spare = config_.spareMB > 0 ? uint64_t(config_.spareMB) : std::clamp<uint64_t>(machine.ullTotalPhys >> 25, 256, 1024);
    return left >= (running_ ? spare + 512 : spare / 2 + 128);
}

// made by Prostone - leakd.fr
void RunManager::work() {
    constexpr std::chrono::seconds kPatience{30};
    for (;;) {
        std::shared_ptr<Run> run;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            for (const auto since = std::chrono::steady_clock::now(); !stopping_ && !queue_.empty() && !roomy();) {
                if (!running_ && std::chrono::steady_clock::now() - since > kPatience) break;
                wake_.wait_for(lock, std::chrono::milliseconds(300));
            }
            if (stopping_) return;
            if (queue_.empty()) continue;
            ++running_;
            run = queue_.front();
            queue_.pop_front();
            run->state = State::Running;
            run->started = std::chrono::steady_clock::now();
        }
        try {
            execute(*run);
        } catch (const std::exception& e) {
            run->outcome.status = Status::EngineError;
            run->outcome.detail = std::string("The server could not handle this run: ") + e.what();
        }
        std::error_code ec;
        std::filesystem::remove(run->directory / kScript, ec);
        finish(run);
    }
}

bool RunManager::wholeText(const Run& run, uint64_t id, std::string& out) const {
    std::ifstream in(run.directory / kTexts, std::ios::binary);
    for (uint64_t at = 0, length = 0; in >> at >> length && length <= kMostText;) {
        in.get();
        if (at != id) {
            in.seekg(std::streamoff(length) + 1, std::ios::cur);
            continue;
        }
        out.resize(size_t(length));
        return bool(in.read(out.data(), std::streamsize(length)));
    }
    return false;
}

// LeakD Env Logger
std::filesystem::path RunManager::folded(Run& run) {
    const std::filesystem::path out = run.directory / kFolded;
    std::lock_guard lock(run.foldMutex);
    std::error_code ec;
    if (std::filesystem::exists(out, ec)) return out;
    if (!run.unfoldable) {
        const std::string begun = std::string(kFolded) + ".tmp";
        ProcessLimits limits;
        limits.hardTimeoutSeconds = 60;
        limits.memoryBytes = size_t(config_.jobMemoryMB) << 20;
        limits.network = false;
        const ProcessOutcome process = runProcess(versions_.current()->engine, {"--fold-log", kLog, kRecords, begun}, run.directory, limits, leaving_);
        if (process.started && !process.exitCode && !process.timedOut && !process.memoryLimit) std::filesystem::rename(run.directory / begun, out, ec);
        else std::filesystem::remove(run.directory / begun, ec);
        if (std::filesystem::exists(out, ec)) return out;
        run.unfoldable = !process.cancelled;
    }
    return run.directory / kLog;
}

void RunManager::execute(Run& run) {
    const RunOptions& options = run.options;
    std::vector<std::string> args;
    if (options.fetch) args = {"fetch", std::string("--out=") + kFetched};
    if (options.fetch && options.followAll) args.push_back("--follow-all");
    if (options.fetch && !options.key.empty()) args.push_back("--key=" + options.key);
    if (options.fetch && !options.hwid.empty()) args.push_back("--hwid=" + options.hwid);
    if (options.fetch && !options.allowPost.empty()) {
        args.push_back("--allow-post=" + options.allowPost);
        if (options.noKey) args.push_back("--no-key");
    }
    args.insert(args.end(), {
        "--no-stdout",
        "--no-fold",
        "--count-repeats",
        std::string("--log=") + kLog,
        std::string("--jsonl=") + kRecords,
        std::string("--texts=") + kTexts,
        "--timeout=" + std::to_string(options.timeoutSeconds),
        "--memory-mb=" + std::to_string(config_.memoryMB),
        "--max-log-mb=" + std::to_string(config_.maxLogMB),
        "--process-mb=" + std::to_string(std::max(config_.jobMemoryMB, 128)),
        "--max-events=" + std::to_string(config_.maxEvents),
        "--context=" + options.context,
    });
    if (!options.fetch) args.push_back(std::string("--reconstruct=") + kRebuilt);
    if (options.operations && !options.fetch) args.push_back("--hookop");
    const bool rounds = options.suppose && !options.fetch;
    if (!options.fetch) args.push_back(rounds ? "--suppose" : "--no-suppose");
    if (!options.fetch && !options.keepDownloads) args.push_back("--no-http-cache");
    if (!options.executorName.empty()) args.push_back("--executor=" + options.executorName);
    if (!options.executorVersion.empty()) args.push_back("--executor-version=" + options.executorVersion);
    if (!options.placeId.empty()) args.push_back("--place-id=" + options.placeId);
    if (!options.userName.empty()) args.push_back("--user-name=" + options.userName);
    for (const std::string& host : options.allowHosts) args.push_back("--allow-host=" + host);
    if (options.internet && config_.internet) args.push_back(config_.proxy.empty() ? "--internet" : "--allow-all");
    if (config_.spareMB > 0) args.push_back("--spare-mb=" + std::to_string(config_.spareMB));
    if (config_.proxy.empty()) args.push_back(rbx::identity::relayOnly() ? "--relay-only" : "--own-address");
    if (hasAssetKey(config_.assetKeyFile)) args.push_back("--asset-key-file=" + narrow(config_.assetKeyFile.wstring()));
    args.push_back("--");
    args.push_back(kScript);

// by LeakD
    ProcessLimits limits;
    limits.hardTimeoutSeconds = (options.fetch ? double(options.timeoutSeconds) : rbx::effort::realLimit(options.timeoutSeconds)) * (options.operations && !options.fetch ? 4 : 1) * (rounds ? 2 : 1) + config_.graceSeconds;
    limits.memoryBytes = size_t(config_.jobMemoryMB) << 20;
    const VersionPtr version = versions_.current();
    run.build = version->build;
    run.engineBuilt = fileTimeMs(version->engine);
    if (config_.port) limits.environment.emplace_back("RBXENV_PAGE_PORT", std::to_string(config_.port));
    limits.network = options.fetch || !options.allowHosts.empty() || (options.internet && config_.internet) || hasAssetKey(config_.assetKeyFile);
    const std::filesystem::path settings = rbx::identity::settingsFolder();
    std::error_code ec;
    if (!settings.empty()) {
        std::call_once(settled_, [&] {
            rbx::Config unused;
            if (!std::filesystem::exists(settings / "identity.json", ec)) rbx::identity::begin(unused, true);
            openToLow(settings / "assets");
            openToLow(settings / "http-cache");
        });
        if (!limits.network) {
            const std::filesystem::path own = run.directory / "settings";
            std::filesystem::create_directory(own, ec);
            std::filesystem::copy_file(settings / "identity.json", own / "identity.json", ec);
            limits.environment.emplace_back("RBXENV_SETTINGS", narrow(own.wstring()));
        }
    }
    if (!config_.proxy.empty()) limits.environment.emplace_back("RBXENV_PROXY", config_.proxy);
    std::jthread reader([&](std::stop_token over) {
        std::mutex own;
        std::condition_variable_any pause;
        std::unique_lock lock(own);
        for (uint64_t seen = 0; !over.stop_requested(); pause.wait_for(lock, over, std::chrono::milliseconds(5), [] { return false; })) {
            const uint64_t size = sizeOf(run.directory / kLog);
            if (size == seen) continue;
            std::lock_guard live(run.liveMutex);
            try {
                follow(run, kStretch);
                if (run.live->read() >= size) seen = size;
            } catch (const std::exception&) {
                run.live.reset();
                return;
            }
        }
    });
    ProcessOutcome process = runProcess(version->engine, args, run.directory, limits, run.cancel);
    reader.request_stop();
    reader.join();
    process.errorOutput = quiet(std::move(process.errorOutput), options);
    if (!process.wallProblem.empty() && !told_.exchange(true)) {
        std::printf("Windows refused the wall around the engine (%s): it runs with %s\n", process.wallProblem.c_str(),
            std::string_view(process.wall) == "none" ? "your rights" : "low integrity");
        std::fflush(stdout);
    }

// Discord: prostone_hel - leakd.fr
    gather(run);
    run.outcome.status = judge(process, run.log.summary(), config_, options.timeoutSeconds, run.outcome.detail);
    run.outcome.exitCode = process.exitCode;
    run.outcome.seconds = process.seconds;
    run.outcome.detail = quiet(std::move(run.outcome.detail), options);
}

void RunManager::finish(const std::shared_ptr<Run>& run) {
    {
        std::lock_guard lock(mutex_);
        if (run->state == State::Running) --running_;
        run->state = State::Done;
        finished_.push_back(run->id);
        --pending_;
        evict();
        if (!run->options.fetch && run->outcome.recordBytes > kLongFold) toFold_ = run;
    }
    idle_.notify_all();
    chores_.notify_one();
    std::lock_guard live(run->liveMutex);
    run->live.reset();
}

void RunManager::evict() {
    auto stored = [this] {
        uint64_t total = 0;
        for (const std::string& id : finished_) {
            const Run& run = *runs_[id];
            total += run.outcome.logBytes + run.outcome.recordBytes + run.outcome.scriptBytes + 2 * run.fetched.bytes();
        }
        return total;
    };
    while (finished_.size() > 1 && (finished_.size() > size_t(config_.keepRuns) || stored() > config_.maxStoredBytes)) {
        runs_.erase(finished_.front());
        finished_.pop_front();
    }
}

}
