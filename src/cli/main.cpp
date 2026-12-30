// LeakD Env Logger - by Prostone - leakd.fr
#include "cli/arguments.h"
#include "cli/memory.h"
#include "cli/outputs.h"
#include "core/compact.h"
#include "core/config.h"
#include "core/http_store.h"
#include "core/identity.h"
#include "core/kept_files.h"
#include "core/own.h"
#include "core/secrets.h"
#include "core/text.h"
#include "core/whole_texts.h"
#include "engine/cpu_time.h"
#include "engine/engine.h"
#include "engine/effort.h"
#include "engine/env.h"
#include "engine/scheduler.h"
#include "exec/exec.h"
#include "exec/system/remembered.h"
#include "fetch/fetch.h"
#ifdef RBXENV_HAS_RECON
#include "recon/recon.h"
#endif
#include "rounds/rounds.h"

#include <cerrno>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// by LeakD
namespace {

constexpr size_t kMaxScriptBytes = 64u << 20;

bool readFile(const std::string& path, std::string& out) {
    std::FILE* file = rbx::text::openFile(path, "rb");
    if (!file)
        return false;
    out.clear();
    char chunk[1 << 16];
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, file)) > 0 && out.size() <= kMaxScriptBytes)
        out.append(chunk, n);
    bool ok = !std::ferror(file) && out.size() <= kMaxScriptBytes;
    std::fclose(file);
    return ok;
}

std::string readAsText(std::string& source) {
    if (source.starts_with("\xEF\xBB\xBF")) {
        source.erase(0, 3);
        return "the file starts with a byte order mark: left out, as editors do";
    }
    const bool little = source.starts_with("\xFF\xFE");
    if ((!little && !source.starts_with("\xFE\xFF")) || source.size() % 2)
        return {};
    auto unit = [&](size_t i) { return uint32_t(uint8_t(source[i + (little ? 0 : 1)])) | uint32_t(uint8_t(source[i + (little ? 1 : 0)])) << 8; };
    std::string out;
    out.reserve(source.size() / 2);
    for (size_t i = 2; i < source.size(); i += 2) {
        uint32_t c = unit(i);
        if (c >= 0xD800 && c <= 0xDFFF) {
            const uint32_t low = c <= 0xDBFF && i + 3 < source.size() ? unit(i + 2) : 0;
            if (low < 0xDC00 || low > 0xDFFF)
                return {};
            c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
            i += 2;
        }
        if (c < 0x80)
            out += char(c);
        else if (c < 0x800)
            out += {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
        else if (c < 0x10000)
            out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
        else
            out += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 0x3F)), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
    }
    source = std::move(out);
    return "the file is UTF-16: run as UTF-8, as editors give it";
}

// Discord: prostone_hel - leakd.fr
bool writeFile(const std::string& path, const std::string& data) {
    std::FILE* file = rbx::text::openFile(path, "wb");
    if (!file)
        return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), file) == data.size();
    return std::fclose(file) == 0 && ok;
}

#ifdef RBXENV_HAS_RECON
void notRebuilt(const rbx::Config& config, const char* why, double time) {
    writeFile(config.reconstructPath, std::string("-- not rebuilt: ") + why + ". The log is whole\n");
    char line[200];
    std::snprintf(line, sizeof line, "[%.3f] LIMIT not rebuilt: %s\n", time, why);
    if (std::FILE* log = config.logPath.empty() ? nullptr : rbx::text::openFile(config.logPath, "ab")) {
        std::fputs(line, log);
        std::fclose(log);
    }
    if (config.logToStdout) {
        std::fputs(line, stdout);
        std::fflush(stdout);
    }
}
#endif

#ifdef _WIN32
void giveUpRights() {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    PROCESS_MITIGATION_CHILD_PROCESS_POLICY children{};
    children.NoChildProcessCreation = 1;
    SetProcessMitigationPolicy(ProcessChildProcessPolicy, &children, sizeof children);
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY extensions{};
    extensions.DisableExtensionPoints = 1;
    SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &extensions, sizeof extensions);
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY images{};
    images.NoRemoteImages = images.NoLowMandatoryLabelImages = images.PreferSystem32Images = 1;
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &images, sizeof images);
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
    PROCESS_MITIGATION_DYNAMIC_CODE_POLICY code{};
    code.ProhibitDynamicCode = 1;
    SetProcessMitigationPolicy(ProcessDynamicCodePolicy, &code, sizeof code);
    PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY signatures{};
    signatures.MicrosoftSignedOnly = 1;
    SetProcessMitigationPolicy(ProcessSignaturePolicy, &signatures, sizeof signatures);
#endif
}

// by LeakD - leakd.fr
UINT gCodePage = 0;
void useConsole() {
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_CHAR && GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_CHAR)
        return;
    gCodePage = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
}
void restoreConsole() {
    if (gCodePage)
        SetConsoleOutputCP(gCodePage);
}
#else
void restoreConsole() {}
#endif

class Watchdog {
public:
    Watchdog(rbx::Env& env, double seconds, std::function<void()> last) {
        thread_ = std::thread([this, &env, seconds, last = std::move(last), memory = rbx::cli::MemoryWatch(env.config)]() mutable {
            auto limit = std::chrono::steady_clock::now() + std::chrono::duration<double>(rbx::effort::realLimit(seconds) + seconds + 5);
            while (!over(std::chrono::milliseconds(50))) {
                if (!env.stopRequested)
                    if (const int spent = memory.tooMuch()) {
                        env.memorySpent = spent;
                        env.stopRequested = true;
                    }
                if (std::chrono::steady_clock::now() > limit + std::chrono::nanoseconds(env.watchedNs)) {
                    env.stopRequested = true;
                    if (over(std::chrono::seconds(2)))
                        return;
                    try {
                        rbx::log::Event e;
                        e.kind = rbx::log::Kind::Limit;
                        e.message = "hard time limit: process terminated";
                        env.log.emit(e);
                    } catch (const std::exception&) {
                    }
                    env.log.flush();
                    if (last)
                        last();
                    restoreConsole();
                    std::_Exit(3);
                }
            }
        });
    }
    ~Watchdog() {
        {
            std::lock_guard lock(mutex_);
            done_ = true;
        }
        ended_.notify_all();
        thread_.join();
    }

// leakd.fr
private:
    bool over(std::chrono::milliseconds within) {
        std::unique_lock lock(mutex_);
        return ended_.wait_for(lock, within, [this] { return done_; });
    }

    std::mutex mutex_;
    std::condition_variable ended_;
    bool done_ = false;
    std::thread thread_;
};

class RebuildLimit {
public:
    explicit RebuildLimit(std::function<void(const char*)> last) : last_(std::move(last)) {
        now = this;
        thread_ = std::thread([this] {
            constexpr double kWork = 35;
            constexpr std::chrono::seconds kReal(120);
            const double before = rbx::cpuSeconds();
            const auto until = std::chrono::steady_clock::now() + kReal;
            std::unique_lock lock(mutex_);
            while (!ended_.wait_for(lock, std::chrono::milliseconds(500), [this] { return done_ || crashed_; }) && rbx::cpuSeconds() - before < kWork &&
                   std::chrono::steady_clock::now() < until) {
            }
            if (!done_)
                last_(crashed_ ? "the rebuilding failed" : "it took too long");
        });
        if (const char* fault = std::getenv("RBXENV_FAULT"); fault && std::string_view(fault) == "rebuild")
            *static_cast<volatile int*>(nullptr) = 1;
    }
    void crashed() {
        {
            std::lock_guard lock(mutex_);
            crashed_ = true;
        }
        ended_.notify_all();
        std::this_thread::sleep_for(std::chrono::seconds(10));
    }
    ~RebuildLimit() {
        now = nullptr;
        {
            std::lock_guard lock(mutex_);
            done_ = true;
        }
        ended_.notify_all();
        thread_.join();
    }
    static inline std::atomic<RebuildLimit*> now = nullptr;

// by Prostone
private:
    const std::function<void(const char*)> last_;
    bool crashed_ = false;
    std::mutex mutex_;
    std::condition_variable ended_;
    bool done_ = false;
    std::thread thread_;
};

#ifdef _WIN32
rbx::log::Logger* gLog = nullptr;
rbx::fetch::Session* gFetch = nullptr;
rbx::cli::Outputs* gOutputs = nullptr;
std::function<void()>* gRebuild = nullptr;
LONG WINAPI flushLog(EXCEPTION_POINTERS*) {
    if (gLog) {
        gLog->flushOnCrash();
        if (HANDLE writing = CreateThread(nullptr, 0, [](LPVOID log) -> DWORD {
                static_cast<rbx::log::Logger*>(log)->writeHeld();
                return 0;
            }, gLog, 0, nullptr)) {
            WaitForSingleObject(writing, 2000);
            CloseHandle(writing);
        }
    }
    if (RebuildLimit* limit = RebuildLimit::now.exchange(nullptr))
        limit->crashed();
    if (gOutputs) {
        HANDLE showing = CreateThread(nullptr, 0, [](LPVOID outputs) -> DWORD {
            static_cast<rbx::cli::Outputs*>(outputs)->show();
            return 0;
        }, gOutputs, 0, nullptr);
        if (showing) {
            WaitForSingleObject(showing, 5000);
            CloseHandle(showing);
        }
    }
    if (std::function<void()>* rebuild = std::exchange(gRebuild, nullptr)) {
        HANDLE rebuilding = CreateThread(nullptr, 0, [](LPVOID kept) -> DWORD {
            (*static_cast<std::function<void()>*>(kept))();
            return 0;
        }, rebuild, 0, nullptr);
        if (rebuilding) {
            WaitForSingleObject(rebuilding, 20'000);
            CloseHandle(rebuilding);
        }
    }
    if (gFetch) {
        HANDLE closing = CreateThread(nullptr, 0, [](LPVOID session) -> DWORD {
            static_cast<rbx::fetch::Session*>(session)->finish("the environment crashed");
            static_cast<rbx::fetch::Session*>(session)->cleanLog();
            return 0;
        }, gFetch, 0, nullptr);
        if (closing) {
            WaitForSingleObject(closing, 5000);
            CloseHandle(closing);
        }
    }
    restoreConsole();
    return EXCEPTION_CONTINUE_SEARCH;
}

// made by Prostone - leakd.fr
BOOL WINAPI interrupted(DWORD) {
    if (gOutputs) {
        if (gLog)
            gLog->flush();
        gOutputs->show();
    }
    restoreConsole();
    return FALSE;
}
#endif

class CommandLine final : public rbx::rounds::Host {
public:
    CommandLine(const rbx::Config& config, const rbx::log::Options& options) : config_(config), outputs_(options) {
#ifdef _WIN32
        gOutputs = &outputs_;
        gRebuild = &rebuildKept_;
        SetUnhandledExceptionFilter(flushLog);
        SetConsoleCtrlHandler(interrupted, TRUE);
#endif
    }
    ~CommandLine() override {
#ifdef _WIN32
        SetConsoleCtrlHandler(interrupted, FALSE);
        gOutputs = nullptr;
        gRebuild = nullptr;
        gLog = nullptr;
#endif
    }

    bool open(rbx::Env& env, int run, std::string& error) override {
        if (!outputs_.open(env.log, run, error))
            return false;
#ifdef _WIN32
        gLog = &env.log;
#endif
        env.log.setKeepEvents(!config_.reconstructPath.empty());
        rbx::exec::system::net::startRun();
        return true;
    }
    void prepare(rbx::Env& env) override { rbx::exec::openExecutor(env); }
    bool play(rbx::Env& env, const std::string& source) override {
        bool ok;
        {
            Watchdog watchdog(env, env.config.timeoutSeconds, [this] {
                outputs_.show();
                if (outputs_.kept()) {
                    rebuildKept_();
                    restoreConsole();
                    std::_Exit(ok_ ? 0 : 1);
                }
            });
            ok = rbx::runScript(env, source);
        }
        env.log.flush();
#ifdef _WIN32
        gLog = nullptr;
#endif
        return ok;
    }
    void keep(int run, bool ok, rbx::log::Events&& events) override {
        ok_ = ok;
        outputs_.keep(run);
        events_ = std::move(events);
        if (events_.size() > kManyEvents)
            rebuild();
    }
    void drop(int run) override { outputs_.drop(run); }
    void add(const rbx::log::Event& event) override {
        outputs_.add(event);
        if (event.supposed)
            added_ += "\n--   " + event.message.substr(0, 400);
    }

// LeakD Env Logger
    bool finish() {
        bool written = rebuild();
#ifdef RBXENV_HAS_RECON
        if (written && !added_.empty() && !config_.reconstructPath.empty()) {
            const std::string more = "\n-- With what it looked for made up it also does, and this is not in the script above:" + added_ + "\n";
            if (std::FILE* file = rbx::text::openFile(config_.reconstructPath, "ab")) {
                written = std::fwrite(more.data(), 1, more.size(), file) == more.size();
                written = std::fclose(file) == 0 && written;
            }
        }
#endif
        outputs_.show();
        return written;
    }

private:
    bool rebuild() {
#ifdef RBXENV_HAS_RECON
        if (config_.reconstructPath.empty() || events_.empty())
            return written_;
        std::string script;
        {
            RebuildLimit limit([this, time = events_.back().time](const char* why) {
                outputs_.show();
                notRebuilt(config_, why, time);
                restoreConsole();
                std::_Exit(ok_ ? 0 : 1);
            });
            script = rbx::recon::reconstruct(std::move(events_), true);
        }
        written_ = writeFile(config_.reconstructPath, script);
        events_ = {};
#endif
        return written_;
    }

    static constexpr size_t kManyEvents = 600'000;
    const rbx::Config& config_;
    rbx::cli::Outputs outputs_;
    rbx::log::Events events_;
    std::string added_;
    bool ok_ = false, written_ = true;
    std::function<void()> rebuildKept_ = [this] {
        try {
            rebuild();
        } catch (const std::exception&) {
        }
    };
};

// by LeakD
int runInRounds(const rbx::Config& config, const std::string& source, const rbx::log::Options& options) {
    try {
        CommandLine host(config, options);
        const rbx::rounds::Result result = rbx::rounds::run(config, source, host);
        if (!result.error.empty()) {
            std::fprintf(stderr, "error: %s\n", result.error.c_str());
            return 2;
        }
        if (!host.finish()) {
            std::fprintf(stderr, "error: cannot write %s\n", config.reconstructPath.c_str());
            return 2;
        }
        return result.ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
        return 3;
    }
}

int foldLog(const char* log, const char* events, const char* out) {
    const auto path = [](std::string_view name) { return std::filesystem::path(std::u8string(name.begin(), name.end())); };
    std::ifstream lines(path(log), std::ios::binary), records(path(events), std::ios::binary);
    std::ofstream to(path(out), std::ios::binary);
    if (!lines || !records || !to) {
        std::fprintf(stderr, "error: cannot open %s\n", !lines ? log : !records ? events : out);
        return 2;
    }
    std::string line, record, text;
    rbx::log::Compactor compactor;
    bool known = true;
    while (std::getline(lines, line)) {
        rbx::log::Event event;
        if (known && std::getline(records, record) && rbx::log::fromJson(record, event)) {
            compactor.add(event, line + '\n', text);
        } else {
            if (std::exchange(known, false)) compactor.finish(text);
            text += line + '\n';
        }
        to << text;
        text.clear();
    }
    if (known) compactor.finish(text);
    to << text;
    return to.flush() ? 0 : 2;
}

// Discord: prostone_hel - leakd.fr
int run(int argc, char** argv) {
#ifdef _WIN32
    giveUpRights();
    useConsole();
    std::atexit(restoreConsole);
    std::vector<std::string> utf8;
    std::vector<char*> pointers;
    for (const std::wstring& wide : rbx::cli::splitArguments(GetCommandLineW())) {
        int size = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string arg(size > 0 ? size - 1 : 0, '\0');
        if (size > 1)
            WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, arg.data(), size, nullptr, nullptr);
        utf8.push_back(std::move(arg));
    }
    for (std::string& arg : utf8)
        pointers.push_back(arg.data());
    argc = int(pointers.size());
    argv = pointers.data();
#endif
    if (argc == 5 && std::string_view(argv[1]) == "--fold-log")
        return foldLog(argv[2], argv[3], argv[4]);
    if (argc == 2 && std::string_view(argv[1]) == "--empty-http-cache") {
        std::printf("%.1f MB removed\n", double(rbx::emptyShelf(rbx::httpCacheShelf())) / (1 << 20));
        return 0;
    }
    rbx::Config config;
    std::string error, source;
    rbx::fetch::Session session;
    const bool fetching = argc > 1 && std::string_view(argv[1]) == "fetch";
    if (fetching) {
        if (int code = session.prepare(argc - 1, argv + 1, config, source); code >= 0)
            return code;
    } else {
        bool help = false;
        if (!rbx::parseCommandLine(argc, argv, config, error, help)) {
            std::fprintf(stderr, "error: %s\nrbxenv --help lists the options\n", error.c_str());
            return 2;
        }
        if (!help && config.scriptPath.empty() && argc > 1) {
            std::fprintf(stderr, "error: no script given\nrbxenv --help lists the options\n");
            return 2;
        }
        if (help || config.scriptPath.empty()) {
            std::fputs(rbx::usageText(), help ? stdout : stderr);
            return help ? 0 : 2;
        }
        errno = 0;
        if (!readFile(config.scriptPath, source)) {
            const std::string why = source.size() > kMaxScriptBytes ? "larger than " + std::to_string(kMaxScriptBytes >> 20) + " MB"
                                                                    : errno ? std::strerror(errno) : "it is not a file";
            std::fprintf(stderr, "error: cannot read %s: %s\n", config.scriptPath.c_str(), why.c_str());
            return 2;
        }
        config.headHint = readAsText(source);
    }

// by LeakD - leakd.fr
    if (const char* proxy = std::getenv("RBXENV_PROXY"); proxy && *proxy && config.httpProxy.empty() && config.httpRelay.empty() && !rbx::setProxy(config, proxy, error)) {
        std::fprintf(stderr, "error: RBXENV_PROXY: %s\n", error.c_str());
        return 2;
    }
    if (config.httpEverything && config.httpProxy.empty() && config.httpRelay.empty()) {
        std::fprintf(stderr, "error: --allow-all needs a proxy, whose address is seen instead of yours: --proxy URL or RBXENV_PROXY\n");
        return 2;
    }
    config.internet = config.internet || config.httpEverything;
    config.relayOnly = !config.ownAddress && (config.relayOnly || rbx::identity::relayOnly());
    if (config.relayOnly && (config.internet || fetching) && config.httpProxy.empty() && config.httpRelay.empty()) {
        std::fprintf(stderr, "error: nothing goes on the internet without your relay: --proxy URL or RBXENV_PROXY. With --own-address servers see your own address\n");
        return 2;
    }
    rbx::cli::holdMemory(config);
    if (config.internet || fetching || !config.httpAllow.empty()) {
        rbx::own::known(source);
        for (const std::string& host : config.httpAllow)
            rbx::own::known(host);
        for (const std::string* text : {&config.player.name, &config.player.displayName})
            rbx::own::known(*text);
        for (const auto& [_, value] : config.globals)
            rbx::own::known(value.string);
        for (const auto& [_, text] : config.typed)
            rbx::own::known(text);
    }
    rbx::secrets::take(config);
    if (std::string problem = rbx::identity::begin(config, fetching || config.internet || !config.httpAllow.empty()); !problem.empty())
        std::fprintf(stderr, "warning: %s\n", problem.c_str());
    if (fetching)
        session.hideKeys();
    if (fetching)
        rbx::fetch::hideIdentity(rbx::identity::current(config.randomSeed).hwid, rbx::identity::current(config.randomSeed).clientId);
    else
        rbx::fetch::hideIdentity(rbx::identity::typedHwid(), rbx::identity::typedClientId());

    if (!config.httpRecordDir.empty() && config.httpAllow.empty() && !config.internet) {
        std::fprintf(stderr, "error: --http-record keeps what real hosts answer: give --internet or --allow-host\n");
        return 2;
    }
    if (!config.httpReplayDir.empty() && !rbx::loadReplay(config.httpReplayDir, config, error)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 2;
    }

// leakd.fr
    rbx::log::Options options;
    options.textPath = config.logPath;
    options.jsonlPath = config.jsonlPath;
    if (!rbx::log::whole::open(config.textsPath)) {
        std::fprintf(stderr, "error: cannot write %s\n", config.textsPath.c_str());
        return 2;
    }
    options.toStdout = config.logToStdout;
    options.reads = config.logReads;
    options.maxBytes = config.maxLogMB << 20;
    options.maxEvents = config.maxEvents;
    options.fold = config.logFold;
    options.count = config.logCount && config.hookOps.empty();
    options.httpRecord = config.httpRecordDir;
    if (!config.httpRecordDir.empty())
        rbx::log::setCaptureStringLimit(rbx::HttpStore::kMaxBody);
    if (!fetching && config.supposeMissing)
        return runInRounds(config, source, options);

    struct Cleaner {
        rbx::fetch::Session* session;
        ~Cleaner() {
            if (session)
                session->cleanLog();
        }
    } cleaner{fetching ? &session : nullptr};
    try {
        rbx::Env env(config);
        if (!env.log.open(options, error)) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 2;
        }
#ifdef _WIN32
        gLog = &env.log;
        SetUnhandledExceptionFilter(flushLog);
#endif
        env.log.setKeepEvents(!config.reconstructPath.empty());
        rbx::exec::openExecutor(env);
        if (fetching) {
            session.attach(env);
#ifdef _WIN32
            gFetch = &session;
#endif
        }
        bool ok;
        {
            std::function<void()> last;
            if (fetching)
                last = [&session] { session.finish("time limit reached, the environment was stuck"), session.cleanLog(); };
            Watchdog watchdog(env, config.timeoutSeconds, std::move(last));
            ok = rbx::runScript(env, source);
        }
        if (fetching)
            session.finish(env.hostMemoryEnded ? "no memory left" : env.expired() && !session.ended() ? "time limit reached"
                           : !env.scheduler->hung().empty() && !session.ended() ? "endless loop"
                           : ok ? "done" : "the script raised an error");
#ifdef RBXENV_HAS_RECON
        if (!config.reconstructPath.empty()) {
            std::string script;
            env.log.flush();
            {
                RebuildLimit limit([&, time = env.scheduler->time()](const char* why) {
                    notRebuilt(config, why, time);
                    restoreConsole();
                    std::_Exit(ok ? 0 : 1);
                });
                script = rbx::recon::reconstruct(env.log.takeEvents(), true);
            }
            if (!writeFile(config.reconstructPath, script)) {
                std::fprintf(stderr, "error: cannot write %s\n", config.reconstructPath.c_str());
                return 2;
            }
        }
#endif
        env.log.flush();
#ifdef _WIN32
        gLog = nullptr;
        gFetch = nullptr;
#endif
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        if (fetching)
            session.finish("the environment failed");
        std::fprintf(stderr, "fatal: %s\n", e.what());
        return 3;
    }
}

// by Prostone
}

int main(int argc, char** argv) {
    const int code = run(argc, argv);
#if defined(_WIN32) && !defined(__SANITIZE_ADDRESS__)
    std::fflush(nullptr);
    restoreConsole();
    TerminateProcess(GetCurrentProcess(), UINT(code));
#endif
    return code;
}
