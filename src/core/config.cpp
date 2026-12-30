// LeakD Env Logger - by Prostone - leakd.fr
#define _CRT_SECURE_NO_WARNINGS
#include "core/config.h"

#include "core/identity.h"
#include "core/json.h"
#include "core/text.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace rbx {
namespace {

constexpr int64_t kMaxId = int64_t(1) << 53;
constexpr size_t kMaxPathLength = 4096;
constexpr size_t kMaxUrl = 8192;
constexpr size_t kMaxFile = 16 << 20;
constexpr size_t kMaxList = 1000;
constexpr size_t kMaxAssets = 100000;

constexpr std::string_view kPlatforms[] = {"Windows", "OSX", "IOS", "Android", "XBoxOne", "PS4", "PS3", "XBox360",
    "WiiU", "NX", "Ouya", "AndroidTV", "Chromecast", "Linux", "SteamOS", "WebOS", "DOS", "BeOS", "UWP", "PS5", "MetaOS",
    "Web", "None"};
constexpr std::string_view kMemberships[] = {"None", "BuildersClub", "TurboBuildersClub", "OutrageousBuildersClub", "Premium"};
constexpr std::string_view kCreatorTypes[] = {"User", "Group"};
constexpr std::string_view kContexts[] = {"executor", "localscript"};
constexpr std::string_view kPresets[] = {"none", "arena"};

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isAlnum(char c) { return isLetter(c) || isDigit(c); }

bool hasControl(std::string_view s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

std::string shown(double v) {
    char buf[32];
    return std::string(buf, std::to_chars(buf, buf + sizeof buf, v).ptr);
}

// by LeakD
bool readFile(const std::string& path, std::string& out, std::string& error) {
    std::FILE* file = text::openFile(path, "rb");
    if (!file) {
        error = "cannot open '" + path + "': " + std::strerror(errno);
        return false;
    }
    out.clear();
    char buf[65536];
    size_t n = 0;
    while (out.size() <= kMaxFile && (n = std::fread(buf, 1, sizeof buf, file)) > 0) out.append(buf, n);
    bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed) error = "cannot read '" + path + "'";
    else if (out.size() > kMaxFile) error = "'" + path + "' is larger than 16 MiB";
    return !failed && out.size() <= kMaxFile;
}

bool readAssetKey(const std::string& path, std::string& key) {
    std::FILE* file = text::openFile(path, "rb");
    if (!file) return false;
    char data[8192];
    std::string line(data, std::fread(data, 1, sizeof data, file));
    std::fclose(file);
    if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
    line.erase(std::min(line.find_first_of("\r\n"), line.size()));
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
    line.erase(0, line.find_first_not_of(" \t") == std::string::npos ? line.size() : line.find_first_not_of(" \t"));
    if (line.size() < 16 || line.size() > 4096 || std::any_of(line.begin(), line.end(), [](unsigned char c) { return c <= 0x20 || c >= 0x7F; })) return false;
    key = std::move(line);
    return true;
}

struct Input {
    std::string name;
    const std::string* arg;
    const json::Value* json;
    std::string& error;

    bool fail(const std::string& what) {
        error = name + ": " + what;
        return false;
    }

    template <class T>
    bool integer(T& out, int64_t lo, int64_t hi) {
        if (!arg && json->type != json::Value::Type::Number) return fail("expected an integer");
        const std::string& s = arg ? *arg : json->string;
        int64_t v = 0;
        auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
        bool whole = !s.empty() && end == s.data() + s.size();
        bool tooLarge = whole && ec == std::errc::result_out_of_range;
        if (!whole || ec != std::errc()) {
            if (!tooLarge && (arg || std::trunc(json->number) != json->number)) return fail("expected an integer, got '" + s + "'");
            if (tooLarge || !(std::fabs(json->number) <= static_cast<double>(kMaxId))) v = hi < INT64_MAX ? hi + 1 : lo - 1;
            else v = static_cast<int64_t>(json->number);
        }
        if (v < lo || v > hi) return fail("must be between " + std::to_string(lo) + " and " + std::to_string(hi));
        out = static_cast<T>(v);
        return true;
    }

// Discord: prostone_hel - leakd.fr
    bool number(double& out, double lo, double hi) {
        double v = 0;
        if (arg) {
            auto [end, ec] = std::from_chars(arg->data(), arg->data() + arg->size(), v);
            if (arg->empty() || end != arg->data() + arg->size() || ec != std::errc())
                return fail("expected a number, got '" + *arg + "'");
        } else if (json->type == json::Value::Type::Number) {
            v = json->number;
        } else {
            return fail("expected a number");
        }
        if (!(v >= lo && v <= hi)) return fail("must be between " + shown(lo) + " and " + shown(hi));
        out = v;
        return true;
    }

    bool string(std::string& out, size_t max) {
        if (!arg && json->type != json::Value::Type::String) return fail("expected a string");
        const std::string& s = arg ? *arg : json->string;
        if (s.size() > max) return fail("longer than " + std::to_string(max) + " bytes");
        if (s.find('\0') != std::string::npos) return fail("contains a NUL byte");
        out = s;
        return true;
    }

    bool line(std::string& out, size_t max) {
        std::string s;
        if (!string(s, max)) return false;
        if (hasControl(s)) return fail("contains control characters");
        out = std::move(s);
        return true;
    }

    bool boolean(bool& out) {
        if (arg || json->type != json::Value::Type::Bool) return fail("expected true or false");
        out = json->boolean;
        return true;
    }

    template <size_t N>
    bool oneOf(std::string& out, const std::string_view (&allowed)[N]) {
        std::string s;
        if (!string(s, 64)) return false;
        if (std::find(std::begin(allowed), std::end(allowed), s) == std::end(allowed)) {
            std::string list;
            for (std::string_view item : allowed) list += (list.empty() ? "" : ", ") + std::string(item);
            return fail("'" + s + "' is not one of " + list);
        }
        out = std::move(s);
        return true;
    }
};

// by LeakD - leakd.fr
bool isGuid(std::string_view s) {
    if (s.size() != 36) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? c != '-' : !(isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

bool normalizeHost(std::string& host) {
    if (host.ends_with('.')) host.pop_back();
    if (host.empty() || host.size() > 253) return false;
    for (char& c : host)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (host.front() == '[')
        return host.size() > 2 && host.back() == ']' &&
               host.find_first_not_of("0123456789abcdef:.", 1) == host.size() - 1;
    size_t label = 0;
    for (char c : host) {
        if (c == '.') {
            if (!label) return false;
            label = 0;
        } else if ((!isAlnum(c) && c != '-' && c != '_') || ++label > 63) {
            return false;
        }
    }
    return label > 0;
}

bool addHost(std::vector<std::string>& hosts, Input& in) {
    std::string host;
    if (!in.line(host, 260)) return false;
    if (!normalizeHost(host)) return in.fail("expected a host name such as example.com, not a URL or port: '" + host + "'");
    if (std::find(hosts.begin(), hosts.end(), host) != hosts.end()) return true;
    if (hosts.size() >= kMaxList) return in.fail("too many hosts");
    hosts.push_back(std::move(host));
    return true;
}

bool allowHosts(Config& cfg, Input& in) {
    if (in.arg) return addHost(cfg.httpAllow, in);
    if (in.json->type != json::Value::Type::Array) return in.fail("expected an array of host names");
    std::vector<std::string> hosts;
    for (const json::Value& item : in.json->array) {
        Input one{in.name, nullptr, &item, in.error};
        if (!addHost(hosts, one)) return false;
    }
    cfg.httpAllow = std::move(hosts);
    return true;
}

// leakd.fr
bool checkUrl(const std::string& url, Input& in) {
    if (!(url.starts_with("http://") || url.starts_with("https://")) || url.size() > kMaxUrl || hasControl(url) ||
        url.find(' ') != std::string::npos)
        return in.fail("expected an http:// or https:// URL, got '" + std::string(text::prefix(url, 200)) + "'");
    return true;
}

bool isHeaderName(std::string_view s) {
    return !s.empty() && s.size() <= 256 &&
           std::all_of(s.begin(), s.end(), [](char c) { return isAlnum(c) || (c && std::strchr("!#$%&'*+-.^_`|~", c)); });
}

bool readMock(const json::Value& j, HttpMock& mock, const std::string& name, std::string& error) {
    Input in{name, nullptr, &j, error};
    if (j.type != json::Value::Type::Object) return in.fail("expected an object with status, body and headers");
    for (const auto& [field, value] : j.object) {
        Input item{name + "." + field, nullptr, &value, error};
        if (field == "status") {
            if (!item.integer(mock.status, 100, 599)) return false;
        } else if (field == "body") {
            if (value.type != json::Value::Type::String) return item.fail("expected a string");
            mock.body = value.string;
        } else if (field == "headers") {
            if (value.type != json::Value::Type::Object || value.object.size() > 100)
                return item.fail("expected an object of at most 100 headers");
            for (const auto& [header, content] : value.object) {
                if (!isHeaderName(header)) return item.fail("invalid header name '" + header + "'");
                if (content.type != json::Value::Type::String || content.string.size() > kMaxUrl ||
                    content.string.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos)
                    return item.fail("header '" + header + "' must be a single-line string");
                mock.headers[header] = content.string;
            }
        } else {
            return item.fail("unknown key");
        }
    }
    return true;
}

bool readMocks(Config& cfg, Input& in) {
    if (in.json->type != json::Value::Type::Object || in.json->object.size() > kMaxList)
        return in.fail("expected an object mapping URLs to responses");
    for (const auto& [url, value] : in.json->object) {
        if (!checkUrl(url, in)) return false;
        HttpMock mock;
        if (!readMock(value, mock, in.name + "[" + url + "]", in.error)) return false;
        cfg.httpMocks[url] = std::move(mock);
    }
    return true;
}

// by Prostone
bool readAccount(Config& cfg, Input& in) {
    if (in.arg || in.json->type != json::Value::Type::Object) return in.fail("expected an object");
    cfg.account = std::make_shared<const json::Value>(*in.json);
    return true;
}

bool readWorld(Config& cfg, Input& in) {
    if (in.arg) {
        std::string source, error;
        if (!readFile(*in.arg, source, error)) return in.fail(error);
        std::optional<json::Value> parsed = json::parse(source, &error);
        if (!parsed) return in.fail(error);
        if (parsed->type != json::Value::Type::Object) return in.fail("the top level must be an object");
        cfg.world = std::make_shared<const json::Value>(std::move(*parsed));
        return true;
    }
    if (in.json->type != json::Value::Type::Object) return in.fail("expected an object");
    cfg.world = std::make_shared<const json::Value>(*in.json);
    return true;
}

bool setHookOps(Config& cfg, Input& in) {
    static constexpr std::string_view kNames[] = {"default", "all", "math", "compare", "concat", "len", "bit", "string", "table", "buffer", "vector", "builtin"};
    if (!in.arg && in.json->type == json::Value::Type::Bool) {
        cfg.hookOps = in.json->boolean ? "default" : "";
        return true;
    }
    std::string list;
    if (!in.line(list, 200)) return false;
    for (size_t at = 0; at <= list.size();) {
        size_t end = std::min(list.find(',', at), list.size());
        std::string word = list.substr(at, end - at);
        if (std::find(std::begin(kNames), std::end(kNames), word) == std::end(kNames)) {
            std::string names;
            for (std::string_view name : kNames) names += (names.empty() ? "" : ", ") + std::string(name);
            return in.fail("'" + word + "' is not one of " + names);
        }
        at = end + 1;
    }
    cfg.hookOps = std::move(list);
    return true;
}

bool isGlobalName(std::string_view name) {
    for (std::string_view table : {"_G.", "shared."})
        if (name.starts_with(table)) {
            name.remove_prefix(table.size());
            break;
        }
    return !name.empty() && name.size() <= 100 && !isDigit(name[0]) &&
           std::all_of(name.begin(), name.end(), [](char c) { return isAlnum(c) || c == '_'; });
}

// made by Prostone - leakd.fr
bool addGlobal(Config& cfg, std::string_view name, json::Value value, Input& in) {
    if (!isGlobalName(name))
        return in.fail("expected NAME, _G.NAME or shared.NAME, got '" + std::string(text::prefix(name, 100)) + "'");
    std::erase_if(cfg.globals, [&](const auto& global) { return global.first == name; });
    if (cfg.globals.size() >= kMaxList) return in.fail("too many globals");
    cfg.globals.emplace_back(name, std::move(value));
    return true;
}

bool setGlobals(Config& cfg, Input& in) {
    if (in.arg) {
        size_t equals = in.arg->find('=');
        if (equals == std::string::npos) return in.fail("expected NAME=VALUE");
        json::Value value;
        value.type = json::Value::Type::String;
        value.string = in.arg->substr(equals + 1);
        return addGlobal(cfg, std::string_view(*in.arg).substr(0, equals), std::move(value), in);
    }
    if (in.json->type != json::Value::Type::Object) return in.fail("expected an object mapping names to values");
    for (const auto& [name, value] : in.json->object)
        if (!addGlobal(cfg, name, value, in)) return false;
    return true;
}

bool addTyped(Config& cfg, std::string box, const std::string& typed, Input& in) {
    if (box.size() > 200 || typed.size() > 16384 || typed.find('\0') != std::string::npos)
        return in.fail("expected a name of at most 200 bytes and a text of at most 16384");
    for (char& c : box)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    std::erase_if(cfg.typed, [&](const auto& other) { return other.first == box; });
    if (cfg.typed.size() >= kMaxList) return in.fail("too many texts");
    cfg.typed.emplace_back(std::move(box), typed);
    return true;
}

bool setTyped(Config& cfg, Input& in) {
    if (in.arg) return addTyped(cfg, "", *in.arg, in);
    if (in.json->type == json::Value::Type::String) return addTyped(cfg, "", in.json->string, in);
    if (in.json->type != json::Value::Type::Object) return in.fail("expected a text, or an object mapping text boxes to texts");
    for (const auto& [box, value] : in.json->object) {
        if (value.type != json::Value::Type::String) return in.fail("expected a text for '" + box + "'");
        if (!addTyped(cfg, box, value.string, in)) return false;
    }
    return true;
}

// LeakD Env Logger
bool setTypedIn(Config& cfg, Input& in) {
    size_t equals = in.arg->find('=');
    if (!equals || equals == std::string::npos) return in.fail("expected BOX=TEXT");
    return addTyped(cfg, in.arg->substr(0, equals), in.arg->substr(equals + 1), in);
}

std::filesystem::path toPath(const std::string& s) {
    return text::validUtf8(s) ? std::filesystem::path(std::u8string(s.begin(), s.end())) : std::filesystem::path(s);
}

std::optional<int64_t> assetId(std::string_view s) {
    int64_t id = 0;
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), id);
    return !s.empty() && isDigit(s.front()) && end == s.data() + s.size() && ec == std::errc() && id > 0 ? std::optional(id)
                                                                                                        : std::nullopt;
}

bool addAsset(Config& cfg, std::string_view id, const std::string& path, Input& in) {
    std::optional<int64_t> number = assetId(id);
    if (!number) return in.fail("expected an asset id, got '" + std::string(text::prefix(id, 100)) + "'");
    std::error_code ec;
    if (path.size() > kMaxPathLength || path.find('\0') != std::string::npos || !std::filesystem::is_regular_file(toPath(path), ec))
        return in.fail("no such file: '" + std::string(text::prefix(path, 200)) + "'");
    if (cfg.assets.size() >= kMaxAssets) return in.fail("too many assets");
    cfg.assets[*number] = path;
    return true;
}

bool setAssets(Config& cfg, Input& in) {
    if (in.arg) {
        size_t equals = in.arg->find('=');
        if (equals == std::string::npos) return in.fail("expected ID=FILE, got '" + std::string(text::prefix(*in.arg, 200)) + "'");
        return addAsset(cfg, std::string_view(*in.arg).substr(0, equals), in.arg->substr(equals + 1), in);
    }
    if (in.json->type != json::Value::Type::Object) return in.fail("expected an object mapping asset ids to files");
    for (const auto& [id, value] : in.json->object) {
        if (value.type != json::Value::Type::String) return in.fail("expected a file name for asset " + id);
        if (!addAsset(cfg, id, value.string, in)) return false;
    }
    return true;
}

bool setAssetFolder(Config& cfg, Input& in) {
    std::string folder;
    if (!in.string(folder, kMaxPathLength)) return false;
    if (folder.empty()) return true;
    std::error_code ec;
    std::filesystem::directory_iterator it(toPath(folder), ec);
    if (ec) return in.fail("cannot read the folder '" + folder + "'");
    std::vector<std::filesystem::path> files;
    for (; !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
        std::error_code ignored;
        if (files.size() >= kMaxAssets) return in.fail("too many files in '" + folder + "'");
        if (it->is_regular_file(ignored)) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const std::filesystem::path& file : files) {
        std::u8string stem = file.stem().u8string(), path = file.u8string();
        if (std::optional<int64_t> id = assetId(std::string(stem.begin(), stem.end())))
            cfg.assets.emplace(*id, std::string(path.begin(), path.end()));
    }
    return true;
}

// by LeakD
struct Setting {
    const char* key;
    const char* flag;
    bool (*set)(Config&, Input&);
};

const Setting kSettings[] = {
    {"placeId", "--place-id", [](Config& c, Input& in) { return in.integer(c.placeId, 0, kMaxId); }},
    {"gameId", "--game-id", [](Config& c, Input& in) { return in.integer(c.gameId, 0, kMaxId); }},
    {"jobId", "--job-id",
        [](Config& c, Input& in) {
            std::string s;
            if (!in.line(s, 64)) return false;
            if (!s.empty() && !isGuid(s)) return in.fail("expected a GUID (8-4-4-4-12 hex digits) or an empty string");
            c.jobId = std::move(s);
            return true;
        }},
    {"placeVersion", "--place-version", [](Config& c, Input& in) { return in.integer(c.placeVersion, 0, INT32_MAX); }},
    {"creatorId", "--creator-id", [](Config& c, Input& in) { return in.integer(c.creatorId, 0, kMaxId); }},
    {"creatorType", "--creator-type", [](Config& c, Input& in) { return in.oneOf(c.creatorType, kCreatorTypes); }},
    {"player.userId", "--user-id", [](Config& c, Input& in) { return in.integer(c.player.userId, -kMaxId, kMaxId); }},
    {"player.name", "--user-name",
        [](Config& c, Input& in) {
            std::string s;
            if (!in.line(s, 20)) return false;
            if (s.empty() || !std::all_of(s.begin(), s.end(), [](char ch) { return isAlnum(ch) || ch == '_'; }))
                return in.fail("expected 1 to 20 letters, digits or underscores");
            c.player.name = std::move(s);
            return true;
        }},
    {"player.displayName", "--display-name",
        [](Config& c, Input& in) {
            std::string s;
            if (!in.line(s, 80)) return false;
            if (!text::validUtf8(s)) return in.fail("must be valid UTF-8");
            auto points = std::count_if(s.begin(), s.end(), [](char ch) { return (static_cast<unsigned char>(ch) & 0xC0) != 0x80; });
            if (points < 1 || points > 20) return in.fail("expected 1 to 20 characters");
            c.player.displayName = std::move(s);
            return true;
        }},
    {"player.accountAge", "--account-age", [](Config& c, Input& in) { return in.integer(c.player.accountAge, 0, 100000); }},
    {"player.membershipType", "--membership",
        [](Config& c, Input& in) { return in.oneOf(c.player.membershipType, kMemberships); }},
    {"platform", "--platform", [](Config& c, Input& in) { return in.oneOf(c.platform, kPlatforms); }},
    {"locale", "--locale",
        [](Config& c, Input& in) {
            std::string s;
            if (!in.line(s, 16)) return false;
            if (s.size() < 2 || !std::all_of(s.begin(), s.end(), [](char ch) { return isAlnum(ch) || ch == '-' || ch == '_'; }))
                return in.fail("expected a locale id such as en-us");
            c.systemLocale = std::move(s);
            return true;
        }},
    {"executor.name", "--executor",
        [](Config& c, Input& in) {
            std::string s;
            if (!in.line(s, 64)) return false;
            if (s.empty()) return in.fail("must not be empty");
            c.executorName = std::move(s);
            return true;
        }},
    {"executor.version", "--executor-version", [](Config& c, Input& in) { return in.line(c.executorVersion, 64); }},
    {"executor.hwid", "--hwid",
        [](Config&, Input& in) {
            std::string s;
            if (!in.line(s, 256)) return false;
            if (s.size() < 8 || std::any_of(s.begin(), s.end(), [](unsigned char c) { return c <= 0x20 || c > 0x7E || c == '"' || c == '\\'; }))
                return in.fail("expected 8 to 256 characters without spaces or quotes");
            identity::typedHwid() = std::move(s);
            return true;
        }},
    {"executor.clientId", "--client-id",
        [](Config&, Input& in) {
            std::string s;
            if (!in.line(s, 64)) return false;
            if (!isGuid(s)) return in.fail("expected what GetClientId() gives: a GUID (8-4-4-4-12 hex digits), without braces");
            for (char& c : s)
                c = c >= 'a' && c <= 'f' ? char(c - 'a' + 'A') : c;
            identity::typedClientId() = std::move(s);
            return true;
        }},
    {"executor.identity", "--identity", [](Config& c, Input& in) { return in.integer(c.threadIdentity, 0, 8); }},
    {"limits.timeoutSeconds", "--timeout", [](Config& c, Input& in) { return in.number(c.timeoutSeconds, 0.001, 86400); }},
    {"limits.simulatedSeconds", "--sim-time", [](Config& c, Input& in) { c.paced = false; return in.number(c.simulatedSeconds, 0, 1e7); }},
    {"limits.memoryMB", "--memory-mb", [](Config& c, Input& in) { return in.integer(c.memoryLimitMB, 16, 65536); }},
    {"limits.processMB", "--process-mb", [](Config& c, Input& in) { return in.integer(c.processMemoryMB, 128, 1048576); }},
    {"limits.spareMB", "--spare-mb", [](Config& c, Input& in) { return in.integer(c.spareMemoryMB, 0, 1048576); }},
    {"limits.maxLogMB", "--max-log-mb", [](Config& c, Input& in) { return in.integer(c.maxLogMB, 1, 65536); }},
    {"limits.maxEvents", "--max-events", [](Config& c, Input& in) { return in.integer(c.maxEvents, 1, 100000000); }},
    {"http.allow", "--allow-host", allowHosts},
    {"http.internet", nullptr, [](Config& c, Input& in) { return in.boolean(c.internet); }},
    {"http.allowAll", nullptr, [](Config& c, Input& in) { return in.boolean(c.httpEverything); }},
    {"http.relayOnly", nullptr, [](Config& c, Input& in) { return in.boolean(c.relayOnly) && (c.ownAddress = !c.relayOnly, true); }},
    {"http.proxy", "--proxy",
        [](Config& c, Input& in) {
            std::string address, error;
            if (!in.string(address, kMaxUrl)) return false;
            return setProxy(c, address, error) || in.fail(error);
        }},
    {"http.mocks", nullptr, readMocks},
    {"http.cache", nullptr, [](Config& c, Input& in) { return in.boolean(c.httpCache); }},
    {"http.downloadSeconds", "--download-seconds", [](Config& c, Input& in) { return in.integer(c.downloadSeconds, 1, 3600); }},
    {"http.record", "--http-record", [](Config& c, Input& in) { return in.string(c.httpRecordDir, kMaxPathLength); }},
    {"http.replay", "--http-replay", [](Config& c, Input& in) { return in.string(c.httpReplayDir, kMaxPathLength); }},
    {"assets.keyFile", "--asset-key-file",
        [](Config& c, Input& in) {
            std::string path;
            if (!in.string(path, kMaxPathLength)) return false;
            return readAssetKey(path, c.assetKey) || in.fail("expected a file whose first line is an Open Cloud key");
        }},
    {"assets.files", "--asset", setAssets},
    {"assets.folder", "--assets", setAssetFolder},
    {"assets.standIns", nullptr, [](Config& c, Input& in) { return in.boolean(c.assetStandIns); }},
    {"globals", "--global", setGlobals},
    {"typed", "--type", setTyped},
    {"log.path", "--log", [](Config& c, Input& in) { return in.string(c.logPath, kMaxPathLength); }},
    {"log.jsonl", "--jsonl", [](Config& c, Input& in) { return in.string(c.jsonlPath, kMaxPathLength); }},
    {"log.texts", "--texts", [](Config& c, Input& in) { return in.string(c.textsPath, kMaxPathLength); }},
    {"log.stdout", nullptr, [](Config& c, Input& in) { return in.boolean(c.logToStdout); }},
    {"log.reads", nullptr, [](Config& c, Input& in) { return in.boolean(c.logReads); }},
    {"log.fold", nullptr, [](Config& c, Input& in) { return in.boolean(c.logFold); }},
    {"log.count", nullptr, [](Config& c, Input& in) { return in.boolean(c.logCount); }},
    {"explore", nullptr, [](Config& c, Input& in) { return in.boolean(c.exploreCallbacks); }},
    {"hookop", nullptr, setHookOps},
    {"gameScripts", nullptr, [](Config& c, Input& in) { return in.boolean(c.gameScripts); }},
    {"gameActivity", nullptr, [](Config& c, Input& in) { return in.boolean(c.gameActivity); }},
    {"players", "--players", [](Config& c, Input& in) { return in.integer(c.otherPlayers, 0, 100); }},
    {"gamePreset", "--game-preset", [](Config& c, Input& in) { return in.oneOf(c.gamePreset, kPresets); }},
    {"world", "--world", readWorld},
    {"account", nullptr, readAccount},
    {"suppose", nullptr, [](Config& c, Input& in) { return in.boolean(c.supposeMissing); }},
    {"supposeRuns", "--suppose-runs", [](Config& c, Input& in) { return in.integer(c.supposeRuns, 1, 100); }},
    {"supposeSeconds", "--suppose-seconds", [](Config& c, Input& in) { return in.integer(c.supposeSeconds, 0, 3600); }},
    {"reconstruct", "--reconstruct", [](Config& c, Input& in) { return in.string(c.reconstructPath, kMaxPathLength); }},
    {"script", "--script", [](Config& c, Input& in) { return in.string(c.scriptPath, kMaxPathLength); }},
    {"context", "--context", [](Config& c, Input& in) { return in.oneOf(c.context, kContexts); }},
    {"chunkName", "--chunk-name", [](Config& c, Input& in) { return in.line(c.chunkName, 256); }},
    {"seed", "--seed",
        [](Config& c, Input& in) {
            if (!in.arg && in.json->type != json::Value::Type::Number) return in.fail("expected an unsigned integer");
            const std::string& s = in.arg ? *in.arg : in.json->string;
            uint64_t v = 0;
            auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
            if (s.empty() || end != s.data() + s.size() || ec != std::errc())
                return in.fail("expected an unsigned 64-bit integer, got '" + s + "'");
            c.randomSeed = v;
            return true;
        }},
};

// Discord: prostone_hel - leakd.fr
struct Switch {
    const char* flag;
    bool Config::*field;
    bool value;
};

constexpr Switch kSwitches[] = {
    {"--stdout", &Config::logToStdout, true},
    {"--no-stdout", &Config::logToStdout, false},
    {"--reads", &Config::logReads, true},
    {"--no-reads", &Config::logReads, false},
    {"--fold", &Config::logFold, true},
    {"--no-fold", &Config::logFold, false},
    {"--http-cache", &Config::httpCache, true},
    {"--no-http-cache", &Config::httpCache, false},
    {"--count-repeats", &Config::logCount, true},
    {"--explore", &Config::exploreCallbacks, true},
    {"--no-explore", &Config::exploreCallbacks, false},
    {"--stand-ins", &Config::assetStandIns, true},
    {"--no-stand-ins", &Config::assetStandIns, false},
    {"--suppose", &Config::supposeMissing, true},
    {"--no-suppose", &Config::supposeMissing, false},
    {"--game-scripts", &Config::gameScripts, true},
    {"--no-game-scripts", &Config::gameScripts, false},
    {"--internet", &Config::internet, true},
    {"--no-internet", &Config::internet, false},
    {"--allow-all", &Config::httpEverything, true},
    {"--relay-only", &Config::relayOnly, true},
    {"--own-address", &Config::ownAddress, true},
    {"--game-activity", &Config::gameActivity, true},
    {"--no-game-activity", &Config::gameActivity, false},
};

const Setting* findKey(std::string_view key) {
    for (const Setting& s : kSettings)
        if (key == s.key) return &s;
    return nullptr;
}

const Setting* findFlag(std::string_view flag) {
    for (const Setting& s : kSettings)
        if (s.flag && flag == s.flag) return &s;
    return nullptr;
}

// by LeakD - leakd.fr
bool applyKey(const std::string& key, const json::Value& value, Config& cfg, std::string& error) {
    const Setting* setting = findKey(key);
    if (!setting) {
        error = "unknown key '" + key + "'";
        return false;
    }
    Input in{key, nullptr, &value, error};
    return setting->set(cfg, in);
}

bool applyFile(const json::Value& root, Config& cfg, std::string& error) {
    if (root.type != json::Value::Type::Object) {
        error = "the top level must be an object";
        return false;
    }
    for (const auto& [key, value] : root.object) {
        if (key == "player" || key == "executor" || key == "limits" || key == "http" || key == "log" || key == "assets") {
            if (value.type != json::Value::Type::Object) {
                error = key + ": expected an object";
                return false;
            }
            for (const auto& [sub, item] : value.object)
                if (!applyKey(key + "." + sub, item, cfg, error)) return false;
        } else if (key.find('.') != std::string::npos) {
            error = "unknown key '" + key + "'";
            return false;
        } else if (!applyKey(key, value, cfg, error)) {
            return false;
        }
    }
    return true;
}

class Files {
public:
    bool same(const std::string& a, const std::string& b) {
        if (a.empty() || b.empty()) return false;
        if (a == b) return true;
        const Seen &first = seen(a), &second = seen(b);
        std::error_code ec;
        if (first.there && second.there && std::filesystem::equivalent(toPath(a), toPath(b), ec) && !ec) return true;
        return !first.place.empty() && first.place == second.place;
    }

private:
    struct Seen {
        bool there = false;
        std::filesystem::path::string_type place;
    };
    const Seen& seen(const std::string& s) {
        const auto [it, fresh] = seen_.try_emplace(s);
        if (fresh) {
            std::error_code ignored;
            it->second.there = std::filesystem::exists(toPath(s), ignored) || ignored;
            it->second.place = std::filesystem::weakly_canonical(std::filesystem::absolute(toPath(s), ignored), ignored).native();
#ifdef _WIN32
            for (wchar_t& c : it->second.place) c = wchar_t(std::towlower(c));
#endif
        }
        return it->second;
    }
    std::map<std::string, Seen> seen_;
};

// leakd.fr
}

bool loadConfigFile(const std::string& path, Config& cfg, std::string& error) {
    std::string content;
    if (!readFile(path, content, error)) return false;
    std::string problem;
    std::optional<json::Value> root = json::parse(content, &problem, 32);
    Config next = cfg;
    if (!root || !applyFile(*root, next, problem)) {
        error = "config file '" + path + "': " + problem;
        return false;
    }
    cfg = std::move(next);
    return true;
}

bool parseCommandLine(int argc, const char* const* argv, Config& cfg, std::string& error, bool& help) {
    struct Flag {
        const Setting* setting = nullptr;
        const Switch* toggle = nullptr;
        std::string name, value, file;
    };
    help = false;
    cfg.paced = true;
    std::vector<std::string> configFiles;
    std::vector<Flag> flags;
    bool onlyOperands = false, hasScript = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (!onlyOperands && arg == "--") {
            onlyOperands = true;
            continue;
        }
        if (!onlyOperands && (arg == "-h" || arg == "--help")) {
            help = true;
            return true;
        }
        if (onlyOperands || arg.size() < 2 || arg[0] != '-') {
            if (hasScript) {
                error = "more than one script: '" + arg + "'";
                return false;
            }
            hasScript = true;
            flags.push_back({findFlag("--script"), nullptr, "script", arg, {}});
            continue;
        }

// by Prostone
        size_t equals = arg.find('=');
        bool inlineValue = equals != std::string::npos;
        std::string name = arg.substr(0, equals);
        auto operand = [&](std::string& out, bool mayBeInline) {
            if (mayBeInline && inlineValue) out = arg.substr(equals + 1);
            else if (i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--")) out = argv[++i];
            else {
                error = name + ": missing value";
                return false;
            }
            return true;
        };

        auto toggle = std::find_if(std::begin(kSwitches), std::end(kSwitches), [&](const Switch& s) { return name == s.flag; });
        if (toggle != std::end(kSwitches)) {
            if (inlineValue) {
                error = name + ": takes no value";
                return false;
            }
            flags.push_back({nullptr, toggle, name, {}, {}});
        } else if (name == "--hookop") {
            flags.push_back({findKey("hookop"), nullptr, name, inlineValue ? arg.substr(equals + 1) : "default", {}});
        } else if (name == "--config") {
            if (!operand(configFiles.emplace_back(), true)) return false;
        } else if (name == "--http-mock") {
            Flag flag{nullptr, nullptr, name, {}, {}};
            if (!operand(flag.value, true) || !operand(flag.file, false)) return false;
            flags.push_back(std::move(flag));
        } else if (name == "--type-in") {
            static constexpr Setting typedIn{nullptr, "--type-in", setTypedIn};
            Flag flag{&typedIn, nullptr, name, {}, {}};
            if (!operand(flag.value, true)) return false;
            flags.push_back(std::move(flag));
        } else if (const Setting* setting = findFlag(name)) {
            Flag flag{setting, nullptr, name, {}, {}};
            if (!operand(flag.value, true)) return false;
            if (name == "--script") {
                if (hasScript) {
                    error = "more than one script: '" + flag.value + "'";
                    return false;
                }
                hasScript = true;
            }
            flags.push_back(std::move(flag));
        } else {
            error = "unknown option '" + name + "' (see --help)";
            return false;
        }
    }

// made by Prostone - leakd.fr
    Config next = cfg;
    for (const std::string& path : configFiles)
        if (!loadConfigFile(path, next, error)) return false;
    for (const Flag& flag : flags) {
        Input in{flag.name, &flag.value, nullptr, error};
        if (flag.toggle) {
            next.*(flag.toggle->field) = flag.toggle->value;
        } else if (flag.setting) {
            if (!flag.setting->set(next, in)) return false;
        } else {
            HttpMock mock;
            std::string problem;
            if (!checkUrl(flag.value, in)) return false;
            if (!readFile(flag.file, mock.body, problem)) return in.fail(problem);
            next.httpMocks[flag.value] = std::move(mock);
        }
    }

    const std::pair<const std::string*, const char*> outputs[] = {
        {&next.logPath, "--log"}, {&next.jsonlPath, "--jsonl"}, {&next.textsPath, "--texts"}, {&next.reconstructPath, "--reconstruct"}};
    std::vector<std::string> given = configFiles;
    for (const Flag& flag : flags) {
        if (flag.name == "--http-mock") given.push_back(flag.file);
        if (flag.name == "--world") given.push_back(flag.value);
        if (flag.name == "--asset") given.push_back(flag.value.substr(std::min(flag.value.find('='), flag.value.size() - 1) + 1));
    }
    Files files;
    for (size_t i = 0; i < std::size(outputs); ++i) {
        const auto [output, name] = outputs[i];
        if (files.same(*output, next.scriptPath)) {
            error = std::string(name) + " would overwrite the script '" + next.scriptPath + "'";
            return false;
        }
        for (const std::string& input : given)
            if (files.same(*output, input)) {
                error = std::string(name) + " would overwrite '" + input + "', which is read for this run";
                return false;
            }
        for (size_t k = i + 1; k < std::size(outputs); ++k)
            if (files.same(*output, *outputs[k].first)) {
                error = std::string(name) + " and " + outputs[k].second + " cannot be the same file";
                return false;
            }
    }
    cfg = std::move(next);
    return true;
}

// LeakD Env Logger
int optionOperands(std::string_view flag) {
    return flag == "--http-mock" ? 2 : flag == "--config" || flag == "--type-in" || findFlag(flag) ? 1 : 0;
}

const char* usageText() {
    return R"(rbxenv - run a Luau script in a reproduction of Roblox and log everything it does

   *  LeakD Env Logger
  *** made by Prostone  |  https://leakd.fr  |  Discord: prostone_hel
   *

usage: rbxenv [options] script.luau
       rbxenv fetch [options] 'loadstring(game:HttpGet("https://..."))()'
                           keep every file a loadstring downloads and runs
                           (rbxenv fetch --help)

Settings are applied in this order: defaults, --config files, command line flags.

  -h, --help               show this help
  --config FILE            load settings from a JSON file (see config.example.json)
  --script FILE            script to run (same as the positional argument)
  --chunk-name NAME        chunk name of the script (default: the executor's)
  --context NAME           executor: run as an executor script; localscript: as a game
                           LocalScript, identity 2, no executor functions (executor)
  --                       everything after this is the script path

place
  --place-id N             game.PlaceId (1818)
  --game-id N              game.GameId, the universe id (13058)
  --job-id GUID            game.JobId, or "" (a new one for each run)
  --place-version N        game.PlaceVersion (1)
  --creator-id N           game.CreatorId (1)
  --creator-type TYPE      User or Group (User)

player
  --user-id N              LocalPlayer.UserId (1)
  --user-name NAME         LocalPlayer.Name, 1-20 letters, digits, _ (Player)
  --display-name NAME      LocalPlayer.DisplayName, 1-20 characters (Player)
  --account-age DAYS       LocalPlayer.AccountAge (365)
  --membership TYPE        None or Premium (None)
  --platform NAME          Enum.Platform name: Windows, OSX, IOS, Android, ... (Windows)

server (simulated; docs/world.md)
  --players N              other players in the server, 0-100 (5)
  --game-preset NAME       a built-in game to run against: none or arena (none)
  --world FILE             a game described in JSON: instances, NPCs, teams, remotes
  --suppose, --no-suppose  when the script stops for want of what its game would hold (a folder,
                           a module, a remote...), run it again with that made up, and give the
                           log of the furthest run, which says what was supposed (on)
  --suppose-runs N         runs at most, the first and faithful one included, 1-100 (12)
  --suppose-seconds N      real time for all the others together, 0-3600
                           (0: twice what the first took and 3 s, 10 s at most)
  --game-activity, --no-game-activity
                           the game's own scripts keep calling the engine (on)
  --locale ID              LocalizationService.SystemLocaleId (en-us)

executor
  --executor NAME          name reported by identifyexecutor() (Potassium)
  --executor-version V     version reported by identifyexecutor() (v2.7.6)
  --hwid TEXT              gethwid(), when a key of yours is tied to your own (made up at random once
                           for this installation, and kept: servers know it by that)
  --client-id GUID         RbxAnalyticsService:GetClientId(), the same way: some services tie a key to it
  --identity N             thread identity, 0-8 (8)

limits
  --timeout SECONDS        what the script may cost, in seconds of an ordinary PC (30): counted by what it
                           executes, so that a busy PC gives the same log. In real time three times that at most
  --sim-time SECONDS       virtual time the scheduler may advance, exactly; without it 60, less once only
                           the same comes again and costs something, more for a wait still to end
  --memory-mb N            script memory limit, 16-65536 (1024)
  --process-mb N           memory limit of the whole program, log included (3072)
  --spare-mb N             what this computer keeps free: a run that holds more than 384 MB ends when
                           less is left (0: a 32nd part of what it has, 256 to 1024)
  --max-log-mb N           log size limit, 1-65536 (256)
  --max-events N           logged events limit (2000000)

what you give the script (a key of yours, settings)
  --global NAME=VALUE      set a global before the script runs, as NAME = "VALUE" above it would
                           (script_key=...; also _G.NAME=... and shared.NAME=...); repeatable.
                           The value is a string; "globals" in the config file takes any type
  --type TEXT              what to type in the script's key box before its buttons are used (in
                           every text box when none asks for a key)
  --type-in BOX=TEXT       the same for the text boxes whose name or placeholder contains BOX;
                           repeatable. With no text given, a key box gets one that is plainly
                           no key, or nothing when a real host may be contacted

network (simulated unless you ask for it)
  --internet               really download: GET and HEAD go to any public host, which sees your
                           address (or the proxy's). Everything else, WebSockets included, stays
                           simulated but for the hosts of --allow-host. Local and private addresses
                           are refused
  --allow-host HOST        really contact this host, whatever the request; repeatable
  --allow-all              let everything leave, POST and WebSockets included, to any public host.
                           Needs --proxy: whoever the script writes to sees the proxy's address
  --proxy URL              send all of it through this proxy, never around it:
                           http://NAME:PASSWORD@HOST:PORT, or https://KEY@HOST for a relay of yours
                           (relay/worker.js; WebSockets go through a relay only). The environment
                           variable RBXENV_PROXY does the same and does not show in the list of processes
  --relay-only, --own-address
                           without a relay or a proxy nothing real is asked, or it is and servers see your
                           own address. Default: relay-only.txt in the settings folder ("on" or "off"),
                           else relay-only once there is a proxy.txt
  --http-cache, --no-http-cache
                           files of GitHub, jsDelivr and the like that a script asks for one after the other are
                           asked for together, and kept in the settings folder ("http-cache", 200 MB at most) as
                           long as the site allows (on). The log says "cached" when no server was asked. Nothing
                           with a key, a token or a cookie is kept
  --empty-http-cache       remove what was kept, and nothing else (alone on the command line)
  --download-seconds N     real time for the whole answer of an internet server, 1-3600 (60). One that
                           sends nothing for 10 s is given up before
  --http-mock URL FILE     answer URL with status 200 and the content of FILE; repeatable
                           (status and headers: "http.mocks" in the config file)
  --http-record DIR        keep in DIR what real hosts answer (needs --internet or --allow-host)
  --http-replay DIR        answer the recorded URLs from DIR, without the network
                           (mocks win over it; other hosts stay simulated)

assets (never downloaded unless the network is allowed: --internet)
  --asset-key-file FILE    your Open Cloud key, on the first line of FILE. Without one Roblox gives no
                           asset. It goes to apis.roblox.com alone; what is loaded is kept, 200 MB at most
  --asset ID=FILE          model file (.rbxm, .rbxmx) that game:GetObjects("rbxassetid://ID")
                           and animations load; repeatable
  --assets FOLDER          the same for every file of FOLDER named after an id (123.rbxm)
  --stand-ins, --no-stand-ins
                           for an asset not supplied, return an object that takes the shape
                           the script expects of it instead of nothing (on)

output
  --log FILE               write the text log to FILE
  --jsonl FILE             write the events as JSON Lines to FILE
  --texts FILE             write the long texts the log cuts to FILE, whole, each once
  --stdout, --no-stdout    print the text log (on)
  --reads, --no-reads      log GET events (on)
  --fold, --no-fold        text log: show lines repeated again and again as a count (on);
                           the JSON Lines keep every event
  --count-repeats          both logs: a handler or a loop that does the same again and again is
                           written about twenty times, then one line says how often (not with
                           --hookop)
  --explore, --no-explore  fire recorded connections and hooks once the script idles (on)
  --hookop[=LIST]          log the script's operations with their values, and at the end what it
                           compared (key checks). LIST: math, compare, concat, len, bit, string,
                           table, buffer, vector, builtin (every other built-in function it
                           calls or member it reads, with the answer), or all, which also keeps
                           what is left out as noise. Default: all kinds but len, table and
                           builtin. The run takes longer
  --game-scripts, --no-game-scripts
                           let modules the script creates be required, as those of the
                           game would; a real client compiles none of them (off)
  --reconstruct FILE       write a readable script rebuilt from the run
  --seed N                 random seed, 0 = from the clock (0)

Options also accept the --name=value form.
)";
}

// by LeakD
bool setProxy(Config& config, const std::string& address, std::string& error) {
    std::string rest = address, user;
    const bool here = rest.starts_with("relay:http://127.0.0.1:");
    if (here || rest.starts_with("https://")) {
        error = "expected https://KEY@HOST for the relay";
        rest.erase(0, here ? 13 : 8);
        if (rest.ends_with('/')) rest.pop_back();
        const size_t at = rest.find('@') == std::string::npos ? rest.size() : rest.find('@');
        const std::string key = here ? "tests" : rest.substr(0, at), host = here ? rest : rest.substr(std::min(at + 1, rest.size()));
        auto made = [](const std::string& s, const char* also) {
            return !s.empty() && std::all_of(s.begin(), s.end(), [&](char c) { return isAlnum(c) || std::string_view(also).find(c) != std::string_view::npos; });
        };
        if (!made(key, "-_") || !made(host, ".-:")) return false;
        config.httpRelay = (here ? "http://" : "https://") + host + "/";
        config.httpRelayKey = key;
        config.httpProxy.clear(), config.httpProxyUser.clear();
        error.clear();
        return true;
    }
    error = "expected http://HOST:PORT or http://NAME:PASSWORD@HOST:PORT for the proxy, or https://KEY@HOST for a relay";
    if (rest.find("://") != std::string::npos) {
        if (!rest.starts_with("http://")) {
            error += " (socks proxies are not supported)";
            return false;
        }
        rest.erase(0, 7);
    }
    if (rest.ends_with('/')) rest.pop_back();
    if (const size_t at = rest.rfind('@'); at != std::string::npos) {
        const std::string typed = rest.substr(0, at);
        rest.erase(0, at + 1);
        for (size_t i = 0; i < typed.size(); ++i) {
            unsigned value = 0;
            if (typed[i] == '%' && i + 2 < typed.size() &&
                std::from_chars(typed.data() + i + 1, typed.data() + i + 3, value, 16).ptr == typed.data() + i + 3) {
                user += char(value);
                i += 2;
            } else {
                user += typed[i];
            }
        }
        if (user.find(':') == std::string::npos || user.starts_with(':')) return false;
    }
    const size_t colon = rest.rfind(':');
    unsigned port = 0;
    if (colon == std::string::npos || colon == 0 ||
        std::from_chars(rest.data() + colon + 1, rest.data() + rest.size(), port).ptr != rest.data() + rest.size() || port == 0 || port > 65535 ||
        !std::all_of(rest.begin(), rest.begin() + std::ptrdiff_t(colon), [](char c) { return isAlnum(c) || c == '.' || c == '-' || c == '_'; }))
        return false;
    config.httpProxy = std::move(rest);
    config.httpProxyUser = std::move(user);
    config.httpRelay.clear(), config.httpRelayKey.clear();
    error.clear();
    return true;
}

// Discord: prostone_hel - leakd.fr
}
