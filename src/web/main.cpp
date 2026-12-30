// LeakD Env Logger - by Prostone - leakd.fr
#include "web/app.h"
#include "web/caller.h"
#include "web/keeper.h"
#include "web/util.h"

#include "core/identity.h"
#include "core/json.h"

#include <httplib.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

#include <windows.h>
#include <shellapi.h>

#ifndef RBXENV_WEB_ASSETS
#define RBXENV_WEB_ASSETS "web"
#endif

namespace web {

void listenOn(httplib::Server& server, socket_t socket);
template <auto Member>
struct Reach {
    friend void listenOn(httplib::Server& server, socket_t socket) { server.*Member = socket; }
};
template struct Reach<&httplib::Server::svr_sock_>;

}

namespace {

constexpr int kFirstPort = 47830, kLastPort = 47849;
constexpr int kReservedPort = 47821;

const char* const kUsage = R"(rbxenv-web - run scripts through rbxenv from a local web page

usage: rbxenv-web [options]

  --open, --no-open     open the page in the browser (off)
  --port N              listen on 127.0.0.1:N; 0 = any free port (default: 47830 or the next free one)
  --dist DIR            the folder of versions to serve and follow (default: the one this program is in)
  --engine FILE         rbxenv.exe to run, that one only (default without versions: the one built next to this program)
  --assets DIR          the front end's files, with --engine
  --temp-dir DIR        where submissions and results are kept while running
  --max-concurrent N    engines running at once (2)
  --max-queue N         runs waiting beyond those (8)
  --keep-runs N         finished runs kept (5)
  --max-script-mb N     largest script accepted (16)
  --memory-mb N         script memory limit of the engine (1024)
  --max-log-mb N        log size limit of the engine (256)
  --job-memory-mb N     memory limit of an engine process (3072)
  --spare-mb N          what the computer keeps free: runs wait for more, and one that holds much ends when less
                        is left (a 32nd part of what it has, 256 to 1024); 0: runs do not wait
  --grace SECONDS       allowed beyond the time limit before the engine is killed (45)
  --internet, --no-internet
                        may a run that asks for it download from any public host? (yes)
  --proxy URL           http://user:password@host:port, or https://KEY@HOST for a relay (relay/worker.js): all
                        that runs send goes through it, never directly, and may then be anything, POST and
                        WebSockets included. Better in the environment variable RBXENV_PROXY, or in the first
                        line of proxy.txt in the settings folder: other programs do not see it there
  --check               start, answer one request and end: does the version in this program's folder work?

With versions, the next run takes a new engine as soon as a build has put it in the folder, and a
new server program takes over on the same port once nothing runs.
)";

// by LeakD
httplib::Server* gServer = nullptr;
HANDLE gStopped = nullptr;
std::atomic<bool> gStopping{false};

BOOL WINAPI onConsoleEvent(DWORD) {
    gStopping = true;
    if (gServer) gServer->stop();
    WaitForSingleObject(gStopped, 4000);
    return TRUE;
}

std::filesystem::path programDirectory() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
    return std::filesystem::path(path).parent_path();
}

bool isOurs(const std::wstring& name) {
    return name.size() == 16 && name.find_first_not_of(L"0123456789abcdef") == std::wstring::npos;
}

void removeStale(const std::filesystem::path& base) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code local;
        if (!isOurs(it->path().filename().wstring()) || it->is_symlink(local)) continue;
        std::filesystem::path lock = it->path() / "owner.lock";
        bool owned = std::filesystem::exists(lock, local) && !DeleteFileW(lock.c_str());
        if (!owned && it->is_directory(local) && !local) std::filesystem::remove_all(it->path(), local);
    }
}

bool number(const std::wstring& text, int& out, int lo, int hi) {
    std::string s = web::narrow(text);
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return !s.empty() && ec == std::errc() && end == s.data() + s.size() && out >= lo && out <= hi;
}

bool readProxy(std::string& proxy) {
    auto made = [](std::string_view s, std::string_view also) {
        return !s.empty() && std::all_of(s.begin(), s.end(), [&](unsigned char c) { return std::isalnum(c) || also.find(char(c)) != also.npos; });
    };
    constexpr std::string_view kScheme = "http://", kRelay = "https://", kTests = "relay:http://";
    if (proxy.ends_with('/')) proxy.pop_back();
    if (proxy.size() > 2048) return false;
    const std::string_view whole = proxy;
    if (whole.starts_with("relay:http://127.0.0.1:")) return made(whole.substr(kTests.size()), ".-:");
    if (whole.starts_with(kRelay)) {
        const size_t at = whole.find('@');
        return at != whole.npos && made(whole.substr(kRelay.size(), at - kRelay.size()), "-_") && made(whole.substr(at + 1), ".-:");
    }
    if (proxy.find("://") == std::string::npos) proxy.insert(0, kScheme);
    if (!proxy.starts_with(kScheme) || std::any_of(proxy.begin(), proxy.end(), [](unsigned char c) { return c <= 0x20 || c >= 0x7F; })) return false;
    const size_t at = proxy.rfind('@');
    if (at != std::string::npos) {
        const size_t named = proxy.find(':', kScheme.size());
        if (named == kScheme.size() || named > at) return false;
    }
    const std::string host = proxy.substr(at == std::string::npos ? kScheme.size() : at + 1);
    const size_t colon = host.rfind(':');
    int port = 0;
    return colon != std::string::npos && made(std::string_view(host).substr(0, colon), ".-_") && number(web::widen(host.substr(colon + 1)), port, 1, 65535);
}

// Discord: prostone_hel - leakd.fr
std::wstring variable(const wchar_t* name) {
    std::wstring value(32767, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), DWORD(value.size())));
    return value;
}

std::filesystem::path settingsFolder() {
    std::filesystem::path folder = variable(L"RBXENV_SETTINGS");
    if (folder.empty())
        if (folder = variable(L"LOCALAPPDATA"); !folder.empty()) folder /= L"rbxenv";
    return folder;
}

bool settingsProxy(std::wstring& proxy) {
    const std::filesystem::path folder = settingsFolder();
    if (folder.empty()) return true;
    std::error_code ec;
    if (std::filesystem::status(folder / L"proxy.txt", ec).type() == std::filesystem::file_type::not_found) return true;
    std::ifstream in(folder / L"proxy.txt", std::ios::binary);
    std::string line;
    std::getline(in, line);
    if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(0, 1);
    proxy = web::widen(line);
    return !line.empty();
}

bool portTaken(int port) {
    SOCKET probe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (probe == INVALID_SOCKET) return false;
    int on = 1;
    setsockopt(probe, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_in every{};
    every.sin_family = AF_INET;
    every.sin_port = htons(static_cast<u_short>(port));
    bool taken = bind(probe, reinterpret_cast<const sockaddr*>(&every), sizeof every) != 0;
    closesocket(probe);
    return taken;
}

SOCKET listenAt(int& port) {
    if (port && portTaken(port)) return INVALID_SOCKET;
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) return sock;
    int on = 1;
    setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(static_cast<u_short>(port));
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof local;
    if (bind(sock, reinterpret_cast<const sockaddr*>(&local), size) != 0 || listen(sock, SOMAXCONN) != 0 ||
        getsockname(sock, reinterpret_cast<sockaddr*>(&local), &size) != 0) {
        closesocket(sock);
        return INVALID_SOCKET;
    }
    port = ntohs(local.sin_port);
    SetHandleInformation(HANDLE(sock), HANDLE_FLAG_INHERIT, 0);
    return sock;
}

// by LeakD - leakd.fr
std::string address(int port) { return "http://127.0.0.1:" + std::to_string(port) + "/"; }

std::string nameOf(const std::filesystem::path& folder) {
    std::wstring path = folder.wstring();
    CharLowerW(path.data());
    uint64_t hash = 14695981039346656037ull;
    for (wchar_t c : path) hash = (hash ^ uint16_t(c)) * 1099511628211ull;
    std::string out;
    for (int shift = 60; shift >= 0; shift -= 4) out += "0123456789abcdef"[(hash >> shift) & 15];
    return out;
}

bool alreadyServed(int port, const std::string& home) {
    httplib::Client client("127.0.0.1", port);
    client.set_connection_timeout(1);
    client.set_read_timeout(2);
    auto reply = client.Get("/api/info");
    if (!reply || reply->status != 200) return false;
    std::optional<rbx::json::Value> info = rbx::json::parse(reply->body);
    return info && !home.empty() && info->getString("home") == home;
}

std::atomic<int> gOwed{0};
thread_local bool tOwes = false;

class Taken final : public httplib::TaskQueue {
public:
    explicit Taken(httplib::TaskQueue* pool) : pool_(pool) {}
    bool enqueue(std::function<void()> serve) override {
        ++gOwed;
        const bool taken = pool_->enqueue([serve = std::move(serve)] {
            tOwes = true;
            web::newConnection();
            serve();
            answered();
        });
        if (!taken) --gOwed;
        return taken;
    }
    void shutdown() override { pool_->shutdown(); }
    void on_idle() override { pool_->on_idle(); }
    static void answered() {
        if (std::exchange(tOwes, false)) --gOwed;
    }

// leakd.fr
private:
    std::unique_ptr<httplib::TaskQueue> pool_;
};

int serve(web::ServerConfig config, web::VersionPtr version, const std::filesystem::path& dist, SOCKET sock,
    int port, bool worker, const web::WorkerPlan& plan) {
    config.port = port;
    httplib::Server server;
    web::Versions versions(version);
    web::RunManager runs(config, versions);
    web::Site site{config, versions, runs, port};
    if (worker) site.program = version->server;
    site.refusedServer = plan.refused;
    web::setUpServer(server, site);
    server.new_task_queue = [usual = server.new_task_queue] { return new Taken(usual()); };
    server.set_logger([](const httplib::Request&, const httplib::Response&) { Taken::answered(); });
    web::listenOn(server, sock);
    if (!dist.empty()) versions.follow(dist);
    gServer = &server;

    std::atomic<bool> handOver{false};
    std::thread mover([&] {
        for (uint64_t seen = 0; worker && !versions.closed(); seen = versions.wait(seen, std::chrono::hours(1))) {
            if (!site.outdated(*versions.current())) continue;
            const uint64_t now = versions.serial();
            auto changed = [&] { return versions.closed() || versions.serial() != now; };
            while (!changed() && (site.sending || !site.drafts.empty())) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (changed() || !runs.closeWhenIdle(changed)) continue;
            int nowhere = 0;
            web::listenOn(server, listenAt(nowhere));
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            do std::this_thread::sleep_for(std::chrono::milliseconds(250));
            while (!versions.closed() && (site.sending || (gOwed > 0 && std::chrono::steady_clock::now() < until)));
            handOver = true;
            versions.close();
            server.stop();
            return;
        }
    });
    if (plan.ready) SetEvent(HANDLE(plan.ready));
    if (!gStopping) server.listen_after_bind();
    versions.close();
    mover.join();
    if (handOver && !gStopping) runs.leave();
    else runs.shutdown();
    gServer = nullptr;
    return handOver && !gStopping ? web::kHandOver : 0;
}

// by Prostone
int check(web::ServerConfig config, web::VersionPtr version, const std::filesystem::path& directory) {
    int port = 0;
    SOCKET sock = listenAt(port);
    if (sock == INVALID_SOCKET) return 1;
    config.directory = directory;
    config.maxConcurrent = 1;
    int answers = 0;
    std::thread client([&] {
        httplib::Client http("127.0.0.1", port);
        http.set_read_timeout(10);
        for (const char* path : {"/", "/app.js", "/style.css", "/api/info"}) {
            auto reply = http.Get(path);
            answers += reply && reply->status == 200 && !reply->body.empty();
        }
        gStopping = true;
        if (gServer) gServer->stop();
    });
    serve(config, version, {}, sock, port, false, {});
    client.join();
    std::printf("%s\n", answers == 4 ? "the server answers" : "the server does not answer");
    return answers == 4 ? 0 : 1;
}

}

int main() {
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_CHAR) {
        static const UINT codePage = GetConsoleOutputCP();
        std::atexit([] {
            if (codePage)
                SetConsoleOutputCP(codePage);
        });
        SetConsoleOutputCP(CP_UTF8);
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    WSADATA sockets;
    WSAStartup(MAKEWORD(2, 2), &sockets);

    web::ServerConfig config;
    std::filesystem::path engine, assets = web::widen(RBXENV_WEB_ASSETS), tempBase, dist, state;
    std::optional<web::WorkerPlan> plan;
    std::vector<std::wstring> passed;
    int port = -1;
    bool open = false, checking = false;

// made by Prostone - leakd.fr
    std::wstring proxy = variable(L"RBXENV_PROXY");

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i) {
        std::wstring name = argv[i];
        if (name == L"--help" || name == L"-h") {
            std::fputs(kUsage, stdout);
            return 0;
        }
        if (name == L"--open" || name == L"--no-open") {
            open = name == L"--open";
            continue;
        }
        if (name == L"--check") {
            checking = true;
            continue;
        }
        if (name == L"--internet" || name == L"--no-internet") {
            config.internet = name == L"--internet";
            passed.push_back(name);
            continue;
        }
        if (i + 1 >= argc) {
            std::fprintf(stderr, "error: unknown option or missing value: %s\n", web::narrow(name).c_str());
            return 2;
        }
        std::wstring value = argv[++i];
        if (name == L"--proxy") {
            proxy = value;
            continue;
        }
        int n = 0;
        bool ok = true, repeat = false;
        if (name == L"--engine") engine = value;
        else if (name == L"--assets") assets = value;
        else if (name == L"--dist") dist = value;
        else if (name == L"--temp-dir") tempBase = value;
        else if (name == L"--state") state = value;
        else if (name == L"--worker") ok = (plan = web::WorkerPlan::parse(value)).has_value();
        else if (name == L"--port") ok = number(value, port, 0, 65535);
        else if ((repeat = true, name == L"--max-concurrent")) ok = number(value, config.maxConcurrent, 1, 16);
        else if (name == L"--max-queue") ok = number(value, config.maxQueue, 0, 64);
        else if (name == L"--keep-runs") ok = number(value, config.keepRuns, 1, 100);
        else if (name == L"--max-script-mb") ok = number(value, n, 1, 64), config.maxScriptBytes = size_t(n) << 20;
        else if (name == L"--memory-mb") ok = number(value, config.memoryMB, 16, 65536);
        else if (name == L"--max-log-mb") ok = number(value, config.maxLogMB, 1, 4096);
        else if (name == L"--job-memory-mb") ok = number(value, config.jobMemoryMB, 32, 65536);
        else if (name == L"--spare-mb") ok = number(value, config.spareMB, 0, 1'048'576);
        else if (name == L"--grace") ok = number(value, config.graceSeconds, 0, 3600);
        else ok = false;
        if (!ok) {
            std::fprintf(stderr, "error: bad option %s %s (see --help)\n", web::narrow(name).c_str(),
                web::narrow(value).c_str());
            return 2;
        }
        if (repeat) passed.push_back(name), passed.push_back(value);
    }
    LocalFree(argv);
    const bool given = !proxy.empty(), told = given || settingsProxy(proxy);
    config.proxy = web::narrow(proxy);
    if (const std::filesystem::path folder = settingsFolder(); !folder.empty()) config.assetKeyFile = folder / L"assets.txt";
    if (!told || (!config.proxy.empty() && !readProxy(config.proxy))) {
        std::fprintf(stderr, "error: %s must be written http://host:port or http://user:password@host:port, or https://KEY@HOST for a relay%s\n",
            given ? "the proxy" : "the proxy in the first line of proxy.txt, in the settings folder,", given ? "" : ". Delete the file to go without one");
        return 2;
    }
    std::error_code kept;
    if (!given && !config.proxy.empty() && !std::filesystem::exists(settingsFolder() / L"relay-only.txt", kept)) rbx::identity::keepRelayOnly(true);
    SetEnvironmentVariableW(L"RBXENV_PROXY", given ? web::widen(config.proxy).c_str() : nullptr);
    if (port == kReservedPort) {
        std::fprintf(stderr, "error: port %d is kept for another application\n", kReservedPort);
        return 2;
    }

// LeakD Env Logger
    std::error_code ec;
    const std::filesystem::path self = programDirectory();
    int own = 0;
    if (engine.empty() && std::filesystem::exists(self / "version.json", ec)) {
        std::string name = web::narrow(self.filename().wstring());
        number(web::widen(name), own, 1, 999'999'999);
        if (dist.empty() && own) dist = self.parent_path().parent_path();
    }
    web::VersionPtr version;
    std::string error;
    if (checking) {
        auto candidate = std::make_shared<web::Version>();
        candidate->engine = engine.empty() ? self / "rbxenv.exe" : engine;
        if (!std::filesystem::is_regular_file(candidate->engine, ec)) {
            std::fprintf(stderr, "error: there is no engine: %s\n", web::narrow(candidate->engine.wstring()).c_str());
            return 1;
        }
        const bool given = assets != std::filesystem::path(web::widen(RBXENV_WEB_ASSETS));
        if (web::loadAssets(given ? assets : self / "web", candidate->assets, candidate->page, error)) version = candidate;
    } else if (!dist.empty()) {
        dist = std::filesystem::absolute(dist, ec).lexically_normal();
        config.home = nameOf(dist);
        version = web::loadVersion(dist, plan && own ? own : web::currentBuild(dist), error);
        if (!version && own) version = web::loadVersion(dist, own, error);
    } else {
        auto given = std::make_shared<web::Version>();
        const bool beside = engine.empty() && std::filesystem::is_regular_file(self / "rbxenv.exe", ec);
        if (beside && assets == std::filesystem::path(web::widen(RBXENV_WEB_ASSETS))) assets = self / "web";
        if (beside) engine = self / "rbxenv.exe";
        given->engine = engine.empty() ? self / ".." / "cli" / "rbxenv.exe" : engine;
        given->engine = std::filesystem::absolute(given->engine, ec).lexically_normal();
        given->timeMs = web::fileTimeMs(given->engine);
        if (!std::filesystem::is_regular_file(given->engine, ec)) {
            std::fprintf(stderr, "error: the engine is not built: %s\n", web::narrow(given->engine.wstring()).c_str());
            return 1;
        }
        if (web::loadAssets(assets, given->assets, given->page, error)) version = given;
        else error += " in " + web::narrow(assets.wstring());
    }
    if (!version) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }

    gStopped = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (plan) {
        config.directory = state;
        SetConsoleCtrlHandler(onConsoleEvent, TRUE);
        SetHandleInformation(HANDLE(plan->socket), HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(HANDLE(plan->ready), HANDLE_FLAG_INHERIT, 0);
        const int code = serve(config, version, dist, SOCKET(plan->socket), port, true, *plan);
        SetEvent(gStopped);
        return code;
    }

// by LeakD
    tempBase = (tempBase.empty() ? std::filesystem::temp_directory_path(ec) : tempBase) / "rbxenv-web";
    std::filesystem::create_directories(tempBase, ec);
    removeStale(tempBase);
    config.directory = tempBase / web::randomHex(8);
    std::filesystem::create_directories(config.directory, ec);
    HANDLE lock = CreateFileW((config.directory / "owner.lock").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (ec || lock == INVALID_HANDLE_VALUE) {
        std::fprintf(stderr, "error: cannot create the temporary directory %s\n",
            web::narrow(config.directory.wstring()).c_str());
        return 1;
    }

    int result = 0;
    if (checking) {
        result = check(config, version, config.directory);
    } else if (open && port < 0 && !dist.empty() && portTaken(kFirstPort) && alreadyServed(kFirstPort, config.home)) {
        std::printf("rbxenv web is already running at %s\nIt takes new versions by itself.\n", address(kFirstPort).c_str());
        ShellExecuteW(nullptr, L"open", web::widen(address(kFirstPort)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        SOCKET sock = INVALID_SOCKET;
        if (port >= 0) {
            sock = listenAt(port);
        } else {
            for (int candidate = kFirstPort; sock == INVALID_SOCKET && candidate <= kLastPort; ++candidate) {
                port = candidate;
                sock = listenAt(port);
                if (sock == INVALID_SOCKET) std::printf("port %d is in use, trying the next one\n", candidate);
            }
            if (sock == INVALID_SOCKET) {
                port = 0;
                sock = listenAt(port);
            }
        }
        if (sock == INVALID_SOCKET) {
            std::fprintf(stderr, "error: port %d is already in use by another program. Close it or use --port 0\n", port);
            result = 1;
        } else {
            const std::string url = address(port);
            std::printf("rbxenv web is running at %s\n", url.c_str());
            if (dist.empty()) std::printf("engine: %s\n", web::narrow(version->engine.wstring()).c_str());
            else std::printf("version: %d, new ones are taken from %s\n", version->build, web::narrow(dist.wstring()).c_str());
            std::printf("Close this window or press Ctrl+C to stop it.\n");
            std::fflush(stdout);
            SetConsoleCtrlHandler(onConsoleEvent, TRUE);
            if (dist.empty() || !own) {
                if (open) ShellExecuteW(nullptr, L"open", web::widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                result = serve(config, version, dist, sock, port, false, {});
            } else {
                web::KeeperTask task{dist, own, passed, uintptr_t(sock), open ? web::widen(url) : std::wstring()};
                for (const std::wstring& argument : {std::wstring(L"--dist"), dist.wstring(), std::wstring(L"--state"),
                         config.directory.wstring(), std::wstring(L"--port"), std::to_wstring(port)})
                    task.arguments.push_back(argument);
                version.reset();
                std::string unused;
                const web::VersionPtr held = web::loadVersion(dist, own, unused);
                result = web::keepServer(task, gStopping);
                closesocket(sock);
            }
        }
    }
    CloseHandle(lock);
    std::filesystem::remove_all(config.directory, ec);
    SetEvent(gStopped);
    return result;
}

// Discord: prostone_hel - leakd.fr
