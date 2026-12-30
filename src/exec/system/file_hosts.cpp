// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/file_hosts.h"

#include "core/identity.h"
#include "core/json.h"
#include "core/kept_files.h"
#include "core/secrets.h"
#include "engine/services/hashes.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <map>
#include <mutex>

namespace rbx::exec::system::net {
namespace {

using Clock = std::chrono::steady_clock;
using Wall = std::chrono::sys_seconds;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    return out;
}
Wall now() { return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()); }

std::string headerOf(const Headers& headers, std::string_view name) {
    std::string out;
    for (const auto& [n, value] : headers)
        if (lower(n) == name)
            out = value;
    return out;
}

constexpr std::array<std::string_view, 12> kMonths{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
constexpr std::array<std::string_view, 7> kDays{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
constexpr size_t kDateLength = 29;

std::optional<Wall> dateIn(std::string_view s) {
    if (s.size() < kDateLength || s.substr(3, 2) != ", " || s.substr(25, 4) != " GMT" || s[7] != ' ' || s[11] != ' ' || s[16] != ' ' || s[19] != ':' || s[22] != ':')
        return std::nullopt;
    for (size_t at : {5, 6, 12, 13, 14, 15, 17, 18, 20, 21, 23, 24})
        if (s[at] < '0' || s[at] > '9')
            return std::nullopt;
    const auto month = std::find(kMonths.begin(), kMonths.end(), s.substr(8, 3));
    const auto two = [&](size_t at) { return unsigned(s[at] - '0') * 10 + unsigned(s[at + 1] - '0'); };
    const std::chrono::year_month_day day{std::chrono::year(int(two(12) * 100 + two(14))), std::chrono::month(unsigned(month - kMonths.begin()) + 1), std::chrono::day(two(5))};
    if (month == kMonths.end() || !day.ok())
        return std::nullopt;
    return std::chrono::sys_days(day) + std::chrono::hours(two(17)) + std::chrono::minutes(two(20)) + std::chrono::seconds(two(23));
}

// by Prostone
std::string dateText(Wall at) {
    const auto day = std::chrono::floor<std::chrono::days>(at);
    const std::chrono::year_month_day date{day};
    const std::chrono::hh_mm_ss time{at - day};
    char text[48];
    std::snprintf(text, sizeof text, "%s, %02u %s %04d %02d:%02d:%02d GMT", std::string(kDays[std::chrono::weekday(day).c_encoding()]).c_str(), unsigned(date.day()),
        std::string(kMonths[unsigned(date.month()) - 1]).c_str(), int(date.year()), int(time.hours().count()), int(time.minutes().count()), int(time.seconds().count()));
    return text;
}

void moveDates(std::string& value, std::chrono::seconds by) {
    for (size_t comma = value.find(", "); comma != std::string::npos; comma = value.find(", ", comma + 1))
        if (comma >= 3)
            if (const std::optional<Wall> date = dateIn(std::string_view(value).substr(comma - 3)))
                value.replace(comma - 3, kDateLength, dateText(*date + by));
}

struct Site {
    std::string_view host, within;
};
constexpr Site kSites[] = {{"raw.githubusercontent.com", ""}, {"gist.githubusercontent.com", ""}, {"media.githubusercontent.com", ""}, {"github.com", "/blob/"},
    {"github.com", "/raw/"}, {"github.com", "/releases/"}, {"cdn.jsdelivr.net", ""}, {"unpkg.com", ""}, {"cdnjs.cloudflare.com", ""}, {"raw.githack.com", ""},
    {"rawcdn.githack.com", ""}, {"cdn.statically.io", ""}, {"gitlab.com", "/raw/"}, {"codeberg.org", "/raw/"}, {"bitbucket.org", "/raw/"}, {"pastebin.com", "/raw/"}};

struct Address {
    std::string folder, file, query;
};
Address split(const std::string& address) {
    const size_t question = std::min(address.find('?'), address.size()), slash = address.rfind('/', question);
    return {address.substr(0, slash + 1), address.substr(slash + 1, question - slash - 1), question < address.size() ? address.substr(question + 1) : std::string()};
}
bool simple(std::string_view name) {
    return name.size() >= 3 && name.size() <= 128 && std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '_' || c == '-'; });
}

std::vector<std::string> pieces(std::string_view path, size_t most) {
    std::vector<std::string> out;
    for (size_t at = 1; at <= path.size() && !path.empty();) {
        const size_t end = out.size() + 1 == most ? path.size() : std::min(path.find('/', at), path.size());
        out.emplace_back(path.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

// made by Prostone - leakd.fr
std::string gitHubs(const std::string& address) {
    constexpr std::string_view kHub = "https://github.com";
    if (!address.starts_with(kHub))
        return {};
    const size_t question = std::min(address.find('?'), address.size());
    const std::vector<std::string> part = pieces(std::string_view(address).substr(kHub.size(), question - kHub.size()), 5);
    if (part.size() != 5 || part[4].empty())
        return {};
    const std::string place = "/" + part[0] + "/" + part[1] + "/";
    if (part[2] == "raw" && question == address.size())
        return "https://raw.githubusercontent.com" + place + part[3] + "/" + part[4];
    if (part[2] != "blob" || address.substr(question) != "?raw=true")
        return {};
    const std::string& name = part[3];
    const bool version = !name.empty() && (std::isdigit(static_cast<unsigned char>(name[0])) || (name[0] == 'v' && name.size() > 1 && std::isdigit(static_cast<unsigned char>(name[1]))));
    return std::string(kHub) + place + "raw/refs/" + (version ? "tags/" : "heads/") + name + "/" + part[4];
}

struct Folder {
    enum class State { Nothing, Asking, Known } state = State::Nothing;
    int failures = 0;
    std::string file, last;
    Headers redirects;
    Wall at{};
};
struct Told {
    std::mutex mutex;
    std::condition_variable found;
    std::map<std::string, std::string> to;
    std::map<std::string, std::string> folders;
    std::map<std::string, Folder> ways;
};
Told& told() {
    static Told& all = *new Told;
    return all;
}
constexpr size_t kMostTold = 5000;

std::string stepOf(Told& all, const std::string& from) {
    if (const auto at = all.to.find(from); at != all.to.end())
        return at->second;
    const Address address = split(from);
    if (const auto at = all.folders.find(address.folder + "?" + address.query); at != all.folders.end() && !address.file.empty())
        return at->second + address.file;
    return gitHubs(from);
}

// LeakD Env Logger
std::string renamed(std::string text, const std::string& from, const std::string& to) {
    const std::string old = "/" + from;
    for (size_t at = text.find(old); at != std::string::npos; at = text.find(old, at)) {
        const size_t end = at + old.size();
        if (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '.' || text[end] == '-' || text[end] == '_')) {
            at = end;
            continue;
        }
        text.replace(at + 1, from.size(), to);
        at += 1 + to.size();
    }
    return text;
}

constexpr long long kForGood = -1, kMostSeconds = 7 * 86400;

bool commitIn(const std::string& address) {
    size_t length = 0;
    for (size_t at = 8; at <= address.size(); ++at) {
        const char c = at < address.size() ? address[at] : '/';
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) {
            ++length;
        } else {
            const char before = address[at - length - 1];
            if (length == 40 && (before == '/' || before == '@') && (c == '/' || c == '?'))
                return true;
            length = 0;
            while (at < address.size() && address[at] != '/' && address[at] != '@')
                ++at;
        }
    }
    return false;
}

std::optional<long long> lifetime(const std::string& address, const Headers& headers) {
    if (!headerOf(headers, "set-cookie").empty())
        return std::nullopt;
    std::string vary = lower(headerOf(headers, "vary")) + ",";
    for (size_t at = 0, comma; (comma = vary.find(',', at)) != std::string::npos; at = comma + 1) {
        std::string name = vary.substr(at, comma - at);
        std::erase(name, ' ');
        if (!name.empty() && name != "accept-encoding" && name != "authorization" && name != "origin" && name != "cookie")
            return std::nullopt;
    }
    std::string control = lower(headerOf(headers, "cache-control"));
    std::erase(control, ' ');
    long long life = 0;
    bool forGood = commitIn(address);
    control += ',';
    for (size_t at = 0, comma; (comma = control.find(',', at)) != std::string::npos; at = comma + 1) {
        const std::string word = control.substr(at, comma - at);
        if (word.starts_with("no-store") || word.starts_with("private") || word.starts_with("no-cache"))
            return std::nullopt;
        if (word.starts_with("max-age="))
            life = std::clamp<long long>(std::strtoll(word.c_str() + 8, nullptr, 10), 0, kMostSeconds);
        forGood = forGood || word == "immutable";
    }
    if (forGood)
        return kForGood;
    if (!life && headerOf(headers, "etag").empty() && headerOf(headers, "last-modified").empty())
        return std::nullopt;
    return life;
}

// by LeakD
long long ageOf(const Headers& headers) {
    long long age = 0;
    for (const char* name : {"age", "source-age"})
        age = std::max(age, std::strtoll(headerOf(headers, name).c_str(), nullptr, 10));
    return age;
}

std::string hexOf(std::string_view bytes) {
    std::string out;
    for (const unsigned char c : bytes)
        (out += "0123456789abcdef"[c >> 4]) += "0123456789abcdef"[c & 15];
    return out;
}
std::string nameOf(const std::string& address) { return "a-" + hexOf(services::hashes::sha256(address)).substr(0, 40); }

}

Headers plainHeaders(const Config& config, char kind) {
    Headers out{{"User-Agent", kind == 'r' ? config.executorName + "/" + config.executorVersion : "Roblox/WinInet"}, {"Accept", "*/*"}, {"Roblox-Game-Id", config.jobId},
        {"Roblox-Session-Id", "{\"GameId\":\"" + config.jobId + "\"}"}};
    if (kind == 'r')
        for (const char* name : {"Potassium-Fingerprint", "Potassium-User-Identifier"})
            out.emplace_back(name, identity::current(config.randomSeed).hwid);
    return out;
}

char plainKind(const Config& config, const Request& request) {
    if (!config.httpCache || config.httpReadOnly || !config.httpRecordDir.empty() || request.method != "GET" || !request.body.empty() || request.redirects >= 0 || request.unseen)
        return 0;
    return request.headers == plainHeaders(config, 'g') ? 'g' : request.headers == plainHeaders(config, 'r') ? 'r' : 0;
}

bool givesFiles(const std::string& address) {
    const std::optional<Url> url = parseUrl(address);
    if (!url || url->scheme != "https" || url->port != 443 || !url->user.empty())
        return false;
    const size_t question = std::min(url->path.find('?'), url->path.size());
    const std::string path = url->path.substr(0, question), query = url->path.substr(std::min(question + 1, url->path.size()));
    if (std::none_of(std::begin(kSites), std::end(kSites), [&](const Site& site) { return url->host == site.host && path.find(site.within) != std::string::npos; }) ||
        path.find_first_of("=;&") != std::string::npos)
        return false;
    for (size_t at = 0; at < query.size();) {
        const size_t end = std::min(query.find('&', at), query.size()), equal = query.find('=', at);
        const std::string name = query.substr(at, std::min(equal, end) - at), value = equal < end ? query.substr(equal + 1, end - equal - 1) : std::string();
        static constexpr std::string_view kKnown[] = {"raw", "plain", "inline", "ref", "ref_type", "v", "ver", "version"};
        if (std::find(std::begin(kKnown), std::end(kKnown), name) == std::end(kKnown) || value.size() > 40 ||
            std::any_of(value.begin(), value.end(), [](unsigned char c) { return !std::isalnum(c) && c != '.' && c != '_' && c != '-' && c != '/'; }))
            return false;
        at = end + 1;
    }
    return std::none_of(secrets::forms().begin(), secrets::forms().end(), [&](const secrets::Form& form) { return address.find(form.bytes) != std::string::npos; });
}

// Discord: prostone_hel - leakd.fr
void toldRedirect(const std::string& from, const std::string& to) {
    if (!givesFiles(from) || !givesFiles(to) || from == to)
        return;
    Told& all = told();
    const Address a = split(from), b = split(to);
    std::lock_guard lock(all.mutex);
    if (all.to.size() >= kMostTold)
        return;
    all.to[from] = to;
    if (a.file == b.file && b.query.empty() && !a.file.empty())
        all.folders[a.folder + "?" + a.query] = b.folder;
}

std::vector<std::string> leadsTo(const std::string& address) {
    std::vector<std::string> out;
    Told& all = told();
    std::lock_guard lock(all.mutex);
    for (std::string at = stepOf(all, address); !at.empty() && out.size() < 4 && at != address && std::find(out.begin(), out.end(), at) == out.end(); at = stepOf(all, at))
        out.push_back(at);
    return out;
}

std::vector<std::string> toldFrom(const std::string& address) {
    std::vector<std::string> out;
    Told& all = told();
    std::lock_guard lock(all.mutex);
    for (auto at = all.to.find(address); at != all.to.end() && out.size() < 4; at = all.to.find(at->second))
        out.push_back(at->second);
    return out;
}

Way wayOf(const std::string& address, Clock::time_point deadline) {
    const Address its = split(address);
    if (!simple(its.file) || leadsTo(address).empty())
        return {};
    const Clock::time_point until = std::min(deadline, Clock::now() + std::chrono::seconds(3));
    Told& all = told();
    std::unique_lock lock(all.mutex);
    Folder& folder = all.ways[its.folder + "?" + its.query];
    all.found.wait_until(lock, until, [&] { return folder.state != Folder::State::Asking || folder.failures > 1; });
    if (folder.state == Folder::State::Known && now() - folder.at < std::chrono::minutes(10)) {
        Way way;
        way.last = renamed(folder.last, folder.file, its.file);
        for (const auto& [name, value] : folder.redirects) {
            way.redirects.emplace_back(name, renamed(value, folder.file, its.file));
            moveDates(way.redirects.back().second, now() - folder.at);
        }
        return way;
    }
    if (folder.state == Folder::State::Asking)
        return {};
    folder.state = Folder::State::Asking;
    return {{}, {}, true};
}

// by LeakD - leakd.fr
void wayFound(const std::string& address, const std::string& last, const Headers& redirects) {
    const Address its = split(address);
    Told& all = told();
    {
        std::lock_guard lock(all.mutex);
        Folder& folder = all.ways[its.folder + "?" + its.query];
        const Address end = split(last);
        if (end.file == its.file && end.query.empty()) {
            folder = {Folder::State::Known, 0, its.file, last, redirects, now()};
        } else {
            folder.state = Folder::State::Nothing;
            ++folder.failures;
        }
    }
    all.found.notify_all();
}

std::optional<KeptAnswer> keptAnswer(const std::string& address) {
    std::string whole;
    if (!readKept(httpCacheShelf(), nameOf(address), whole))
        return std::nullopt;
    const size_t line = whole.find('\n');
    if (line == std::string::npos)
        return std::nullopt;
    const std::optional<json::Value> about = json::parse(std::string_view(whole).substr(0, line));
    if (!about || about->type != json::Value::Type::Object || about->getInt("format") != 1 || about->getString("address") != address)
        return std::nullopt;
    KeptAnswer out;
    out.response.body = whole.substr(line + 1);
    if (hexOf(services::hashes::sha256(out.response.body)) != about->getString("sha256"))
        return std::nullopt;
    const json::Value* headers = about->find("headers");
    if (!headers || headers->type != json::Value::Type::Array)
        return std::nullopt;
    for (const json::Value& pair : headers->array)
        if (pair.type == json::Value::Type::Array && pair.array.size() == 2)
            out.response.headers.emplace_back(pair.array[0].string, pair.array[1].string);
    out.response.ok = true;
    out.response.status = 200;
    out.response.statusMessage = statusText(200);
    out.response.source = "cached";
    out.etag = headerOf(out.response.headers, "etag");
    out.modified = headerOf(out.response.headers, "last-modified");
    const std::optional<long long> life = lifetime(address, out.response.headers);
    const long long since = now().time_since_epoch().count() - about->getInt("at");
    if (!life || since < 0)
        return std::nullopt;
    out.fresh = *life == kForGood || ageOf(out.response.headers) + since < *life;
    if (out.fresh)
        for (auto& [name, value] : out.response.headers) {
            const std::string known = lower(name);
            if (known == "date" || known == "expires")
                moveDates(value, std::chrono::seconds(since));
            else if (known == "age" || known == "source-age")
                value = std::to_string(std::strtoll(value.c_str(), nullptr, 10) + since);
        }
    return out;
}

// leakd.fr
void keepAnswer(const std::string& address, const Response& response) {
    if (!response.ok || response.status != 200 || !lifetime(address, response.headers))
        return;
    std::string about = "{\"format\":1,\"address\":";
    json::escapeString(about, address);
    about += ",\"at\":" + std::to_string(now().time_since_epoch().count()) + ",\"sha256\":\"" + hexOf(services::hashes::sha256(response.body)) + "\",\"headers\":[";
    for (size_t i = 0; i < response.headers.size(); ++i) {
        about += i ? ",[" : "[";
        json::escapeString(about, response.headers[i].first);
        about += ',';
        json::escapeString(about, response.headers[i].second);
        about += ']';
    }
    keepFile(httpCacheShelf(), nameOf(address), about + "]}\n" + response.body);
}

Response stillTheSame(KeptAnswer&& kept, const Response& said) {
    Response out = std::move(kept.response);
    Headers news;
    for (const auto& header : said.headers)
        if (const std::string name = lower(header.first); !name.starts_with("content-") && name != "transfer-encoding")
            news.push_back(header);
    std::erase_if(out.headers, [&](const auto& h) { return std::any_of(news.begin(), news.end(), [&](const auto& n) { return lower(n.first) == lower(h.first); }); });
    out.headers.insert(out.headers.end(), news.begin(), news.end());
    out.source = "live";
    return out;
}

}
