// LeakD Env Logger - by Prostone - leakd.fr
#include "web/versions.h"

#include "web/util.h"

#include "core/json.h"

#include <algorithm>
#include <fstream>

#include <windows.h>

namespace web {
namespace {

constexpr size_t kMaxAsset = 4u << 20;
constexpr size_t kHeld = 3;

std::string readFile(const std::filesystem::path& path, size_t most) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, 0, nullptr);
    std::string out;
    if (file == INVALID_HANDLE_VALUE) return out;
    char buffer[1 << 14];
    DWORD n = 0;
    while (out.size() < most && ReadFile(file, buffer, sizeof buffer, &n, nullptr) && n) out.append(buffer, n);
    CloseHandle(file);
    return out;
}

const char* typeOf(const std::string& extension) {
    if (extension == ".html") return "text/html; charset=utf-8";
    if (extension == ".js") return "text/javascript; charset=utf-8";
    if (extension == ".css") return "text/css; charset=utf-8";
    if (extension == ".svg") return "image/svg+xml";
    if (extension == ".woff2") return "font/woff2";
    if (extension == ".webp") return "image/webp";
    if (extension == ".bin") return "application/octet-stream";
    if (extension == ".luau") return "text/plain; charset=utf-8";
    return nullptr;
}

bool plainName(const std::string& name) {
    return !name.empty() && name.size() < 64 && name.front() != '.' && std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    });
}

// leakd.fr
std::vector<std::string> textList(const rbx::json::Value& json, const char* name) {
    std::vector<std::string> out;
    if (const rbx::json::Value* list = json.find(name))
        for (const rbx::json::Value& item : list->array)
            if (out.size() < 40) out.push_back(item.string.substr(0, 200));
    return out;
}

}

bool loadAssets(const std::filesystem::path& directory, Assets& out, std::string& page, std::string& error) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = narrow(it->path().filename().wstring());
        const char* type = typeOf(narrow(it->path().extension().wstring()));
        if (!type || !plainName(name) || !it->is_regular_file(ec)) continue;
        const std::string route = name == "index.html" ? "/" : name == "example.luau" ? "/api/example" : "/" + name;
        out[route] = {type, readFile(it->path(), kMaxAsset)};
    }
    for (const auto& [route, file] : {std::pair{"/", "index.html"}, std::pair{"/app.js", "app.js"},
             std::pair{"/style.css", "style.css"}, std::pair{"/api/example", "example.luau"}}) {
        auto asset = out.find(route);
        if (asset == out.end() || asset->second.body.empty()) {
            error = std::string("cannot read ") + file;
            return false;
        }
    }
    uint64_t hash = 14695981039346656037ull;
    auto add = [&](std::string_view text) {
        for (unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
        hash = (hash ^ 0xFF) * 1099511628211ull;
    };
    for (const auto& [route, asset] : out) add(route), add(asset.body);
    page.clear();
    for (int shift = 60; shift >= 0; shift -= 4) page += "0123456789abcdef"[(hash >> shift) & 15];
    std::string& html = out["/"].body;
    const std::string mark = "%PAGE%";
    for (size_t at = 0; (at = html.find(mark, at)) != std::string::npos; at += page.size()) html.replace(at, mark.size(), page);
    return true;
}

int currentBuild(const std::filesystem::path& dist) {
    std::string text = readFile(dist / "current.txt", 64);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos) return 0;
    return std::stoi(text);
}

// by Prostone
std::filesystem::path versionFolder(const std::filesystem::path& dist, int build) {
    return dist / "versions" / std::to_string(build);
}

VersionPtr loadVersion(const std::filesystem::path& dist, int build, std::string& error) {
    const std::filesystem::path folder = versionFolder(dist, build), about = folder / "version.json";
    HANDLE lease = CreateFileW(about.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (lease == INVALID_HANDLE_VALUE) {
        error = "version " + std::to_string(build) + " is not in " + narrow(dist.wstring());
        return nullptr;
    }
    auto version = std::make_shared<Version>();
    version->lease = std::shared_ptr<void>(lease, CloseHandle);
    std::optional<rbx::json::Value> json = rbx::json::parse(readFile(about, 1 << 20));
    std::error_code ec;
    version->build = build;
    version->engine = folder / "rbxenv.exe";
    if (!json || json->getInt("build") != build || !std::filesystem::is_regular_file(version->engine, ec)) {
        error = "version " + std::to_string(build) + " is not complete";
        return nullptr;
    }
    version->timeMs = json->getInt("timeMs");
    version->server = json->getString("server");
    version->changed = textList(*json, "changed");
    version->sources = textList(*json, "sources");
    if (!loadAssets(folder / "web", version->assets, version->page, error)) return nullptr;
    return version;
}

Versions::Versions(VersionPtr first) { held_.push_back(std::move(first)); }

Versions::~Versions() {
    close();
    if (watcher_.joinable()) watcher_.join();
    if (stop_) CloseHandle(stop_);
}

void Versions::follow(const std::filesystem::path& dist) {
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    watcher_ = std::thread([this, dist] { watch(dist); });
}

VersionPtr Versions::current() const {
    std::lock_guard lock(mutex_);
    return held_.front();
}

// made by Prostone - leakd.fr
VersionPtr Versions::holding(const std::string& page) const {
    std::lock_guard lock(mutex_);
    for (const VersionPtr& version : held_)
        if (version->page == page) return version;
    return held_.front();
}

uint64_t Versions::wait(uint64_t seen, std::chrono::milliseconds patience) const {
    std::unique_lock lock(mutex_);
    changed_.wait_for(lock, patience, [&] { return closed_ || serial_ != seen; });
    return serial_;
}

uint64_t Versions::serial() const {
    std::lock_guard lock(mutex_);
    return serial_;
}

void Versions::close() {
    {
        std::lock_guard lock(mutex_);
        closed_ = true;
        if (stop_) SetEvent(stop_);
    }
    changed_.notify_all();
}

bool Versions::closed() const {
    std::lock_guard lock(mutex_);
    return closed_;
}

void Versions::watch(std::filesystem::path dist) {
    HANDLE change = FindFirstChangeNotificationW(dist.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    const bool told = change != INVALID_HANDLE_VALUE;
    HANDLE handles[] = {stop_, change};
    for (;;) {
        const int build = currentBuild(dist);
        if (build && build != current()->build) {
            std::string error;
            if (VersionPtr next = loadVersion(dist, build, error)) {
                {
                    std::lock_guard lock(mutex_);
                    held_.push_front(std::move(next));
                    if (held_.size() > kHeld) held_.pop_back();
                    ++serial_;
                }
                changed_.notify_all();
            }
        }
        DWORD woken = WaitForMultipleObjects(told ? 2 : 1, handles, FALSE, told ? INFINITE : 5000);
        if (woken == WAIT_OBJECT_0) break;
        if (told && woken == WAIT_OBJECT_0 + 1 && !FindNextChangeNotification(change)) break;
    }
    if (told) FindCloseChangeNotification(change);
}

// LeakD Env Logger
}
