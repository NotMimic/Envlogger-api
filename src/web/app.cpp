// LeakD Env Logger - by Prostone - leakd.fr
#include "web/app.h"
#include "web/asset_key.h"
#include "web/caller.h"

#include "web/util.h"

#include "core/config.h"
#include "core/identity.h"
#include "core/kept_files.h"
#include "core/text.h"

#include <httplib.h>

#include <algorithm>
#include <charconv>
#include <fstream>

namespace web {
namespace {

using httplib::Request;
using httplib::Response;

constexpr size_t kMaxHosts = 20;
constexpr size_t kMaxRows = 500;
constexpr size_t kMaxQuery = 200;
constexpr size_t kMaxTurned = 500;
constexpr size_t kMaxParts = 4;
constexpr size_t kTraceBuckets = 600;
constexpr size_t kMaxDrained = 64u << 20;
constexpr int64_t kMaxId = int64_t(1) << 53;
constexpr size_t kMaxDrafts = 4;
constexpr std::chrono::seconds kDraftLife{120};
constexpr int kMaxFollowers = 8;
constexpr int kMaxWait = 1000;
constexpr size_t kLiveBuckets = 300, kLiveRows = 40, kLiveRowBytes = 400;

void sendJson(Response& res, int status, const std::string& body) {
    res.status = status;
    res.set_content(body, "application/json; charset=utf-8");
}

void sendError(Response& res, int status, std::string_view message) {
    Json json;
    json.beginObject().field("error", message).endObject();
    sendJson(res, status, json.str());
}

// made by Prostone - leakd.fr
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

std::string lowered(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), lower);
    return s;
}

bool isAlnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

template <class T>
bool parseInteger(std::string_view s, T& out, T lo, T hi) {
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return !s.empty() && ec == std::errc() && end == s.data() + s.size() && out >= lo && out <= hi;
}

bool isPlainLine(std::string_view s, size_t max) {
    return s.size() <= max && rbx::text::validUtf8(s) &&
           std::none_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

bool normalizeHost(std::string& host) {
    if (host.ends_with('.')) host.pop_back();
    if (host.empty() || host.size() > 253 || host.front() == '-') return false;
    host = lowered(host);
    if (host.front() == '[')
        return host.size() > 2 && host.back() == ']' && host.find_first_not_of("0123456789abcdef:.", 1) == host.size() - 1;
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

bool isHardwareId(std::string_view s) {
    return s.size() >= 8 && s.size() <= 256 && std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return c > 0x20 && c < 0x7F && c != '"' && c != '\'' && c != '\\';
    });
}

bool readOptions(const Request& req, const ServerConfig& config, RunOptions& out, std::string& error) {
    static constexpr std::string_view known[] = {
        "mode", "followAll", "hookop", "suppose", "keepDownloads", "internet", "key", "hwid", "allowPost", "noKey", "context", "executorName", "executorVersion", "placeId", "userName", "timeout", "allowHosts"};
    out.timeoutSeconds = std::min(out.timeoutSeconds, config.maxTimeoutSeconds);
    for (const auto& [name, value] : req.params) {
        if (std::find(std::begin(known), std::end(known), name) == std::end(known)) {
            error = "Unknown option";
            return false;
        }
        if (req.params.count(name) > 1) {
            error = name + " is given twice";
            return false;
        }
        if (value.empty()) continue;
        if (name == "mode") {
            if (value != "log" && value != "fetch") {
                error = "Mode must be log or fetch";
                return false;
            }
            out.fetch = value == "fetch";
        } else if (name == "followAll" || name == "hookop" || name == "noKey" || name == "suppose" || name == "internet" || name == "keepDownloads") {
            if (value != "0" && value != "1") {
                error = name + " must be 0 or 1";
                return false;
            }
            if (value == "1" && !config.internet && (name == "internet" || name == "followAll")) {
                error = "This server lets no run contact any public host: it was started with --no-internet";
                return false;
            }
            (name == "hookop" ? out.operations : name == "noKey" ? out.noKey : name == "suppose" ? out.suppose : name == "internet" ? out.internet : name == "keepDownloads" ? out.keepDownloads : out.followAll) = value == "1";
        } else if (name == "key") {
            if (!isPlainLine(value, 4096)) {
                error = "A key is at most 4096 bytes of text on one line";
                return false;
            }
            out.key = value;
        } else if (name == "hwid") {
            if (!isHardwareId(value)) {
                error = "A hardware id is 8 to 256 characters without spaces, quotes or backslashes";
                return false;
            }
            out.hwid = value;
        } else if (name == "allowPost") {
            out.allowPost = value;
            if (!normalizeHost(out.allowPost) || out.allowPost.find('.') == std::string::npos) {
                error = "Send POST requests takes one host name such as api.example.com, not a URL or a port";
                return false;
            }
        } else if (name == "context") {
            if (value != "executor" && value != "localscript") {
                error = "Run as must be executor or localscript";
                return false;
            }
            out.context = value;
        } else if (name == "executorName" || name == "executorVersion") {
            if (!isPlainLine(value, 64)) {
                error = "Executor name and version are at most 64 bytes of text on one line";
                return false;
            }
            (name == "executorName" ? out.executorName : out.executorVersion) = value;
        } else if (name == "placeId") {
            int64_t id = 0;
            if (!parseInteger<int64_t>(value, id, 0, kMaxId)) {
                error = "Place ID must be a whole number of 0 or more";
                return false;
            }
            out.placeId = std::to_string(id);
        } else if (name == "userName") {
            if (value.size() > 20 ||
                !std::all_of(value.begin(), value.end(), [](char c) { return isAlnum(c) || c == '_'; })) {
                error = "User name is 1 to 20 letters, digits or underscores";
                return false;
            }
            out.userName = value;
        } else if (name == "timeout") {
            if (!parseInteger(value, out.timeoutSeconds, 1, config.maxTimeoutSeconds)) {
                error = "Time limit is a whole number from 1 to " + std::to_string(config.maxTimeoutSeconds) + " seconds";
                return false;
            }
        } else {
            if (value.size() > 4096) {
                error = "Too many hosts";
                return false;
            }
            std::string host;
            auto take = [&] {
                if (host.empty()) return true;
                if (!normalizeHost(host)) {
                    error = "Allow real HTTP takes host names such as example.com, not URLs or ports";
                    return false;
                }
                if (std::find(out.allowHosts.begin(), out.allowHosts.end(), host) == out.allowHosts.end())
                    out.allowHosts.push_back(host);
                host.clear();
                if (out.allowHosts.size() > kMaxHosts) {
                    error = "At most " + std::to_string(kMaxHosts) + " hosts";
                    return false;
                }
                return true;
            };
            for (char c : value) {
                if (c == ',' || c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                    if (!take()) return false;
                } else {
                    host += c;
                }
            }
            if (!take()) return false;
        }
    }
    if (out.noKey && !out.key.empty()) {
        error = "Either give a key or say that this link needs none";
        return false;
    }
    return true;
}

// LeakD Env Logger
void describe(Json& json, const RunOptions& options) {
    json.key("options").beginObject();
    json.field("mode", options.fetch ? "fetch" : "log");
    json.field("followAll", options.followAll);
    json.field("hookop", options.operations);
    json.field("suppose", options.suppose);
    json.field("keepDownloads", options.keepDownloads);
    json.field("internet", options.internet);
    json.field("proxy", options.proxied);
    json.field("context", options.context);
    json.field("executorName", options.executorName);
    json.field("executorVersion", options.executorVersion);
    json.field("placeId", options.placeId);
    json.field("userName", options.userName);
    json.field("timeout", options.timeoutSeconds);
    json.key("allowHosts").beginArray();
    for (const std::string& host : options.allowHosts) json.value(host);
    json.endArray().endObject();
}

void counts(Json& json, const LogSummary& log) {
    json.key("counts").beginObject();
    for (int k = 0; k < kKindCount; ++k)
        if (log.counts[k]) json.field(kKindNames[k], log.counts[k]);
    json.endObject();
}

std::string shapeOf(const EventLog& log, size_t buckets, bool folded) {
    const LogSlices slices = log.slices(buckets, folded);
    std::string shape = ",\"trace\":";
    log.trace(slices, shape);
    shape += ',';
    log.timing(slices, shape);
    if (!folded) return shape;
    shape += ",\"starts\":[";
    for (size_t i = 0; i < slices.starts.size(); ++i) shape += (i ? "," : "") + std::to_string(slices.starts[i]);
    shape += "],\"folds\":[";
    for (size_t i = 0; i < slices.folds.size(); ++i)
        shape += (i ? ",[" : "[") + std::to_string(slices.folds[i].slice) + ',' + std::to_string(slices.folds[i].times) + ']';
    return shape + ']';
}

void describe(Json& json, const std::vector<Folds::Part>& parts) {
    using Mode = rbx::log::repeats::Repeats::Mode;
    json.key("parts").beginArray();
    size_t listed = 0;
    for (const Folds::Part& part : parts) {
        if (++listed > kMaxParts) break;
        json.beginObject().field("what", part.what == Folds::Part::Run ? "run" : part.what == Folds::Part::Block ? "block" : part.what == Folds::Part::Asked ? "asked" : part.what == Folds::Part::Own ? "own" : part.what == Folds::Part::Hook ? "hook" : "same");
        json.field("times", static_cast<long long>(part.times));
        if (part.what == Folds::Part::Run) json.field("callback", static_cast<long long>(part.callback)).field("name", part.name);
        if (part.what == Folds::Part::Block)
            json.field("period", part.period).field("how", part.mode == Mode::Exact ? "same" : part.mode == Mode::Reads ? "objects" : "values");
        json.endObject();
    }
    json.endArray().field("more", parts.size() - std::min(parts.size(), kMaxParts));
}

// by LeakD
void tell(Json& json, const EventLog& log, const std::function<std::string(std::string)>& quiet) {
    const Folds& folds = log.folds();
    json.field("rows", folds.rows().size());
    const Folds::Now now = folds.now();
    json.key("news").beginObject().field("line", now.news).field("at", static_cast<long long>(log.timeOf(now.news))).endObject();
    json.field("left", now.left == Folds::Left::Animation ? "animation" : now.left == Folds::Left::Frames ? "frames" : now.left == Folds::Left::Loop ? "loop" : "");
    if (now.callback) json.key("by").beginObject().field("callback", static_cast<long long>(now.callback)).field("name", now.name).endObject();
    json.key("said").beginArray();
    for (const Said::Words& words : log.said().words(folds)) {
        json.beginObject().field("line", static_cast<long long>(words.line)).field("at", static_cast<long long>(words.at));
        json.field("text", quiet(words.text)).field("how", words.how).field("explorer", words.explorer).field("asks", words.asks).endObject();
    }
    json.endArray();
    const std::string note = log.said().note();
    if (note.empty()) return;
    json.key("note").beginObject().field("text", quiet(note)).key("line");
    if (log.said().noteLine() == SIZE_MAX) json.null();
    else json.value(log.said().noteLine());
    json.endObject();
}

void describe(Json& json, const Site& site, const Version& version) {
    json.field("build", version.build).field("timeMs", static_cast<long long>(version.timeMs)).field("page", version.page);
    for (const auto& [name, list] : {std::pair{"changed", &version.changed}, std::pair{"sources", &version.sources}}) {
        json.key(name).beginArray();
        for (const std::string& item : *list) json.value(item);
        json.endArray();
    }
    json.field("server", site.outdated(version) ? "moving" : version.build && version.build == site.refusedServer ? "kept" : "same");
}

std::string runStatus(RunManager& runs, Run& run, bool folded) {
    RunSnapshot snapshot = runs.snapshot(run);
    const auto quiet = [&](std::string text) { return runs.quiet(std::move(text), run.options); };
    std::string shape;
    Json json;
    json.beginObject();
    json.field("id", run.id);
    describe(json, run.options);
    if (snapshot.state == State::Queued) {
        json.field("state", "queued").field("queuePosition", snapshot.queuePosition).field("noMemory", snapshot.noMemory);
    } else if (snapshot.state == State::Running) {
        json.field("state", "running").field("elapsed", snapshot.elapsed).field("logBytes", snapshot.logBytes);
        runs.live(run, [&](EventLog& log) {
            json.field("lines", log.lines());
            if (log.summary().ended) json.field("ended", true).field("further", snapshot.further);
            counts(json, log.summary());
            json.key("tail").beginArray();
            for (const LogRow& row : log.tail(kLiveRows, kLiveRowBytes)) json.beginArray().value(row.line).value(row.text).endArray();
            json.endArray();
            tell(json, log, quiet);
            shape = shapeOf(log, kLiveBuckets, folded);
        });
    } else {
        const Outcome& outcome = run.outcome;
        const LogSummary& log = run.log.summary();
        json.field("state", "done");
        json.field("engineBuiltMs", static_cast<long long>(run.engineBuilt));
        json.field("build", run.build);
        tell(json, run.log, quiet);
        json.key("result").beginObject();
        json.field("status", statusName(outcome.status));
        json.field("detail", outcome.detail);
        json.field("exitCode", outcome.exitCode);
        json.field("seconds", outcome.seconds);
        json.field("lines", run.log.lines());
        json.field("logTruncated", log.logFull);
        json.field("supposed", run.log.supposed());
        json.key("firstError");
        if (log.firstError < 0) json.null();
        else json.value(log.firstError);
        counts(json, log);
        json.key("files").beginObject();
        json.field("log", outcome.logBytes).field("jsonl", outcome.recordBytes).field("script", outcome.scriptBytes);
        json.field("fetched", run.fetched.count());
        json.endObject();
        json.endObject();
        shape = shapeOf(run.log, kTraceBuckets, folded);
    }
    json.endObject();
    std::string out = json.take();
    out.insert(out.size() - 1, shape);
    return out;
}

// Discord: prostone_hel - leakd.fr
uint32_t kindMask(const std::string& list) {
    uint32_t mask = 0;
    size_t start = 0;
    while (start <= list.size()) {
        size_t end = std::min(list.find(',', start), list.size());
        std::string_view name(list.data() + start, end - start);
        for (int k = 0; k < kKindCount; ++k)
            if (name == kKindNames[k]) mask |= 1u << k;
        start = end + 1;
    }
    return mask;
}

void sendFile(Site& site, Response& res, const std::shared_ptr<Run>& run, const std::filesystem::path& file,
    uint64_t size, const char* type) {
    struct Source {
        explicit Source(std::atomic<int>& n) : sending(n) { ++sending; }
        ~Source() { --sending; }
        std::atomic<int>& sending;
        std::shared_ptr<Run> run;
        std::ifstream file;
    };
    auto source = std::make_shared<Source>(site.sending);
    source->run = run;
    source->file.open(file, std::ios::binary);
    if (!source->file) return sendError(res, 404, "That file was not written by this run");
    res.status = 200;
    if (!size) return res.set_content("", type);
    res.set_content_provider(size_t(size), type, [source](size_t offset, size_t length, httplib::DataSink& sink) {
        std::ifstream& stream = source->file;
        std::vector<char> buffer(std::min<size_t>(length, 1 << 16));
        stream.clear();
        stream.seekg(std::streamoff(offset));
        stream.read(buffer.data(), std::streamsize(buffer.size()));
        std::streamsize n = stream.gcount();
        return n > 0 && sink.write(buffer.data(), size_t(n));
    });
}

}

void Drafts::forgetOld() {
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(drafts_, [&](const auto& draft) { return now - draft.second.made > kDraftLife; });
}

// by LeakD - leakd.fr
std::string Drafts::put(std::string body) {
    std::lock_guard lock(mutex_);
    forgetOld();
    if (drafts_.size() >= kMaxDrafts) return {};
    std::string id = randomHex(16);
    drafts_[id] = {std::move(body), std::chrono::steady_clock::now()};
    return id;
}

bool Drafts::take(const std::string& id, std::string& body) {
    std::lock_guard lock(mutex_);
    forgetOld();
    auto it = drafts_.find(id);
    if (it == drafts_.end()) return false;
    body = std::move(it->second.body);
    drafts_.erase(it);
    return true;
}

bool Drafts::empty() {
    std::lock_guard lock(mutex_);
    forgetOld();
    return drafts_.empty();
}

void setUpServer(httplib::Server& server, Site& site) {
    const ServerConfig& config = site.config;
    RunManager& runs = site.runs;
    Versions& versions = site.versions;
    server.set_idle_interval(0, 100'000);
    server.set_payload_max_length(std::max(kMaxDrained, config.maxScriptBytes + 1));
    server.set_read_timeout(15);
    server.set_write_timeout(30);
    server.set_keep_alive_max_count(100);
    server.set_keep_alive_timeout(5);
    server.set_default_headers({
        {"Content-Security-Policy",
            "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; font-src 'self'; connect-src 'self'; "
            "base-uri 'none'; form-action 'none'; frame-ancestors 'none'"},
        {"X-Content-Type-Options", "nosniff"},
        {"X-Frame-Options", "DENY"},
        {"Referrer-Policy", "no-referrer"},
        {"Cross-Origin-Resource-Policy", "same-origin"},
        {"Cross-Origin-Opener-Policy", "same-origin"},
        {"Cache-Control", "no-store"},
    });

// leakd.fr
    const std::string local = "127.0.0.1:" + std::to_string(site.port), named = "localhost:" + std::to_string(site.port);
    server.set_pre_routing_handler([local, named, port = site.port, &versions](const Request& req, Response& res) {
        auto refuse = [&](int status, const char* why) {
            sendError(res, status, why);
            res.set_header("Connection", "close");
            return httplib::Server::HandlerResponse::Handled;
        };
        std::string host = lowered(req.get_header_value("Host"));
        if (host != local && host != named) return refuse(403, "This server only answers as 127.0.0.1 or localhost");
        if (req.has_header("Origin") &&
            (req.get_header_value_count("Origin") != 1 || lowered(req.get_header_value("Origin")) != "http://" + host))
            return refuse(403, "Requests from other sites are refused");
        if (req.path.starts_with("/api/") && req.has_header("Sec-Fetch-Site")) {
            std::string site = req.get_header_value("Sec-Fetch-Site");
            if (site != "same-origin" && site != "none") return refuse(403, "Requests from other sites are refused");
        }
        if (req.method != "GET" && req.method != "HEAD") {
            if (req.method != "POST" && req.method != "DELETE") return refuse(405, "Method not allowed");
            if (req.get_header_value("X-Rbxenv") != "1") return refuse(403, "Missing X-Rbxenv header");
        }
        if (req.path.starts_with("/api/")) {
            const Caller caller = callerOnce(req.remote_port, port, versions.current()->engine);
            if (caller == Caller::Engine || (caller == Caller::Gone && req.method != "GET" && req.method != "HEAD"))
                return refuse(403, "Requests from a script are refused");
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    const std::string tooLarge = "The script is larger than the " + std::to_string(config.maxScriptBytes >> 20) + " MB limit";
    server.set_error_handler([tooLarge](const Request&, Response& res) {
        if (!res.body.empty()) return;
        if (res.status == 413)
            sendError(res, 413, tooLarge);
        else if (res.status == 404)
            sendError(res, 404, "Not found");
        else
            sendError(res, res.status, "The request was refused");
    });
    server.set_exception_handler([](const Request&, Response& res, std::exception_ptr) {
        sendError(res, 500, "The server failed on this request");
    });

    for (const char* route : {"/", "/:file", "/api/example"})
        server.Get(route, [&versions](const Request& req, Response& res) {
            const VersionPtr version = versions.holding(req.get_param_value("p"));
            auto asset = version->assets.find(req.path);
            if (asset == version->assets.end()) return sendError(res, 404, "Not found");
            res.set_content(asset->second.body, asset->second.type);
        });

// by Prostone
    server.Get("/api/info", [&site, &config, &versions](const Request&, Response& res) {
        const rbx::Config defaults;
        const VersionPtr version = versions.current();
        std::error_code ec;
        Json json;
        json.beginObject();
        json.field("engineFound", std::filesystem::is_regular_file(version->engine, ec));
        json.field("engineBuiltMs", static_cast<long long>(fileTimeMs(version->engine)));
        json.field("home", config.home);
        json.key("version").beginObject();
        describe(json, site, *version);
        json.endObject();
        json.field("maxScriptBytes", config.maxScriptBytes);
        json.field("maxTimeout", config.maxTimeoutSeconds);
        json.field("memoryMB", config.memoryMB);
        json.field("maxLogMB", config.maxLogMB);
        json.field("maxEvents", config.maxEvents);
        json.key("defaults").beginObject();
        json.field("executorName", defaults.executorName);
        json.field("executorVersion", defaults.executorVersion);
        json.field("placeId", static_cast<long long>(defaults.placeId));
        json.field("userName", defaults.player.name);
        json.field("timeout", std::min(int(defaults.timeoutSeconds), config.maxTimeoutSeconds));
        json.endObject();
        json.field("simulatedSeconds", int(defaults.simulatedSeconds));
        json.field("internet", config.internet).field("proxy", !config.proxy.empty());
        json.field("relayOnly", rbx::identity::relayOnly());
        json.field("assetKey", hasAssetKey(config.assetKeyFile));
        json.field("kept", static_cast<long long>(rbx::emptyShelf(rbx::httpCacheShelf(), true)));
        json.field("relay", config.proxy.starts_with("https://") || config.proxy.starts_with("relay:"));
        json.key("kinds").beginArray();
        for (const char* name : kKindNames) json.value(name);
        json.endArray().endObject();
        sendJson(res, 200, json.str());
    });

    server.Get("/api/live", [&site, &versions](const Request&, Response& res) {
        auto place = std::shared_ptr<Site>(&site, [](Site* s) { --s->followers; });
        if (++site.followers > kMaxFollowers) return sendError(res, 503, "Too many pages are open");
        auto seen = std::make_shared<uint64_t>(0);
        res.set_chunked_content_provider("text/event-stream; charset=utf-8", [&site, &versions, place, seen](size_t, httplib::DataSink& sink) {
            if (versions.closed()) return sink.done(), true;
            const uint64_t now = versions.serial();
            if (now == *seen) {
                versions.wait(now, std::chrono::seconds(15));
                if (versions.serial() == now) return versions.closed() || sink.write(": \n\n", 3);
                return true;
            }
            *seen = now;
            Json json;
            json.beginObject();
            describe(json, site, *versions.current());
            json.endObject();
            const std::string message = "retry: 300\nevent: version\ndata: " + json.str() + "\n\n";
            return sink.write(message.data(), message.size());
        });
    });

// made by Prostone - leakd.fr
    auto readBody = [](const httplib::ContentReader& read, size_t most, std::string& body, bool& over) {
        over = false;
        return read([&](const char* data, size_t size) {
            over = over || size > most - body.size();
            if (!over) body.append(data, size);
            return true;
        });
    };

    server.Post("/api/asset-key", [&config, readBody](const Request&, Response& res, const httplib::ContentReader& read) {
        std::string key;
        bool over = false;
        if (!readBody(read, 4096 + 2, key, over)) return res.set_header("Connection", "close");
        while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.pop_back();
        if (over || !isAssetKey(key)) return sendError(res, 400, "This is no Open Cloud key");
        if (!saveAssetKey(config.assetKeyFile, key)) return sendError(res, 500, "The key could not be written");
        sendJson(res, 200, "{}");
    });
    server.Delete("/api/asset-key", [&config](const Request&, Response& res) {
        if (!removeAssetKey(config.assetKeyFile)) return sendError(res, 500, "The key could not be removed");
        sendJson(res, 200, "{}");
    });

    server.Delete("/api/kept", [](const Request&, Response& res) {
        rbx::emptyShelf(rbx::httpCacheShelf());
        sendJson(res, 200, "{}");
    });

    server.Post("/api/relay-only", [readBody](const Request&, Response& res, const httplib::ContentReader& read) {
        std::string on;
        bool over = false;
        if (!readBody(read, 1, on, over)) return res.set_header("Connection", "close");
        if (over || (on != "0" && on != "1")) return sendError(res, 400, "Send 0 or 1");
        if (!rbx::identity::keepRelayOnly(on == "1")) return sendError(res, 500, "The setting could not be written");
        sendJson(res, 200, "{}");
    });

    server.Post("/api/draft", [&site, &config, &runs, readBody](const Request&, Response& res, const httplib::ContentReader& read) {
        std::string body, id;
        bool over = false;
        if (!readBody(read, config.maxScriptBytes + (64u << 10), body, over)) return res.set_header("Connection", "close");
        if (runs.closing()) return sendError(res, 503, "The server is changing to a new version. Try again in a moment");
        if (!over) id = site.drafts.put(std::move(body));
        if (id.empty()) return sendError(res, 413, "The script could not be kept while the page reloads");
        Json json;
        json.beginObject().field("id", id).endObject();
        sendJson(res, 200, json.str());
    });

// LeakD Env Logger
    server.Get("/api/draft/:id", [&site](const Request& req, Response& res) {
        std::string body;
        if (!site.drafts.take(req.path_params.at("id"), body)) return sendError(res, 404, "Nothing was kept");
        res.set_content(body, "application/octet-stream");
    });

    server.Post("/api/runs", [&config, &runs, readBody, tooLarge](const Request& req, Response& res,
                                                  const httplib::ContentReader& read) {
        if (lowered(req.get_header_value("Content-Type")) != "application/octet-stream")
            return sendError(res, 415, "Send the script as application/octet-stream");
        std::string script;
        bool over = false;
        if (!readBody(read, config.maxScriptBytes, script, over)) {
            res.set_header("Connection", "close");
            return;
        }
        if (over) return sendError(res, 413, tooLarge);
        RunOptions options;
        std::string error;
        if (!readOptions(req, config, options, error)) return sendError(res, 400, error);
        if (script.empty()) return sendError(res, 400, "The script is empty");
        if ((options.internet || options.fetch) && config.proxy.empty() && rbx::identity::relayOnly())
            return sendError(res, 400, "There is no relay, and nothing goes on the internet without it: sites would see your IP address. Run options has the switch");
        std::shared_ptr<Run> run = runs.submit(script, std::move(options), error);
        if (!run) return sendError(res, runs.closing() ? 503 : 429, error);
        Json json;
        json.beginObject().field("id", run->id).endObject();
        sendJson(res, 202, json.str());
    });

    auto findRun = [&runs](const Request& req, Response& res) {
        std::shared_ptr<Run> run = runs.find(req.path_params.at("id"));
        if (!run) sendError(res, 404, "This run is gone: the server was restarted or newer runs replaced it");
        return run;
    };
    auto findDone = [&runs, findRun](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findRun(req, res);
        if (run && runs.snapshot(*run).state != State::Done) {
            sendError(res, 409, "This run has not finished");
            run.reset();
        }
        return run;
    };

    server.Get("/api/runs/:id", [&runs, findRun](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findRun(req, res);
        if (!run) return;
        if (int wait = 0; req.has_param("wait")) {
            if (!parseInteger(req.get_param_value("wait"), wait, 0, kMaxWait)) return sendError(res, 400, "wait is from 0 to " + std::to_string(kMaxWait));
            runs.await(*run, std::chrono::milliseconds(wait), req.get_param_value("begins") == "1");
        }
        sendJson(res, 200, runStatus(runs, *run, req.get_param_value("folded") == "1"));
    });

// by LeakD
    server.Delete("/api/runs/:id", [&runs, findRun](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findRun(req, res);
        if (!run) return;
        runs.cancel(run->id);
        sendJson(res, 200, "{}");
    });

    auto withLog = [&runs, findRun](const Request& req, Response& res, const std::function<void(EventLog&)>& look) {
        std::shared_ptr<Run> run = findRun(req, res);
        if (!run) return;
        if (req.get_param_value("live") == "1" && runs.live(*run, look)) return;
        if (runs.snapshot(*run).state != State::Done) return sendError(res, 409, "This run has not finished");
        look(run->log);
    };

    server.Get("/api/runs/:id/events", [withLog](const Request& req, Response& res) {
        LogQuery query;
        constexpr size_t max = size_t(1) << 40;
        if (req.has_param("from") && !parseInteger<size_t>(req.get_param_value("from"), query.from, 0, max))
            return sendError(res, 400, "from is not a position");
        if (req.has_param("count") && !parseInteger<size_t>(req.get_param_value("count"), query.count, 1, kMaxRows))
            return sendError(res, 400, "count is from 1 to " + std::to_string(kMaxRows));
        if (req.has_param("at")) {
            size_t line = 0;
            if (!parseInteger<size_t>(req.get_param_value("at"), line, 0, max))
                return sendError(res, 400, "at is not a line");
            query.at = line;
        }
        if ((req.has_param("first") && !parseInteger<size_t>(req.get_param_value("first"), query.first, 0, max)) ||
            (req.has_param("last") && !parseInteger<size_t>(req.get_param_value("last"), query.last, 0, max)))
            return sendError(res, 400, "first and last are lines");
        if (req.has_param("kinds")) query.mask = kindMask(req.get_param_value("kinds"));
        if (req.has_param("q")) query.text = req.get_param_value("q");
        if (query.text.size() > kMaxQuery) return sendError(res, 400, "The search text is too long");
        query.folded = req.get_param_value("folded") == "1";
        query.reveal = req.get_param_value("reveal") == "1";
        query.end = req.get_param_value("end") == "1";
        const std::string turned = req.get_param_value("turned");
        for (size_t start = 0; start < turned.size() && query.turned.size() <= kMaxTurned;) {
            const size_t end = std::min(turned.find(',', start), turned.size());
            uint32_t line = 0;
            if (!parseInteger<uint32_t>(turned.substr(start, end - start), line, 0, INT32_MAX)) return sendError(res, 400, "turned is a list of lines");
            query.turned.push_back(line);
            start = end + 1;
        }
        if (query.turned.size() > kMaxTurned) return sendError(res, 400, "Too many opened repetitions");
        withLog(req, res, [&](EventLog& log) {
            const LogPage page = log.page(query);
            Json json;
            json.beginObject().field("matched", page.matched).field("from", page.from);
            if (query.folded) json.field("lines", page.lines);
            if (page.opened) json.field("opened", *page.opened);
            json.key("rows").beginArray();
            for (const LogRow& row : page.rows) {
                if (row.fold) {
                    json.beginObject().field("first", row.line).field("end", row.fold->end).field("inside", row.fold->inside).field("open", row.fold->open);
                    json.field("from", static_cast<long long>(row.fold->from)).field("to", static_cast<long long>(row.fold->to));
                    describe(json, row.fold->parts);
                    json.endObject();
                    continue;
                }
                json.beginArray().value(row.line).value(row.text);
                if (row.supposed || row.inside) json.value(row.supposed ? 1 : 0);
                if (row.inside) json.value(1);
                json.endArray();
            }
            json.endArray().endObject();
            sendJson(res, 200, json.str());
        });
    });

// Discord: prostone_hel - leakd.fr
    server.Get("/api/runs/:id/events/:line", [withLog](const Request& req, Response& res) {
        withLog(req, res, [&](EventLog& log) {
            size_t line = 0;
            std::string text, record;
            bool truncated = false;
            if (!parseInteger<size_t>(req.path_params.at("line"), line, 0, size_t(1) << 40) || !log.event(line, text, record, truncated))
                return sendError(res, 404, "No such line");
            Json json;
            json.beginObject().field("line", line).field("text", text).field("record", record);
            json.field("recordTruncated", truncated).endObject();
            sendJson(res, 200, json.str());
        });
    });

    server.Get("/api/runs/:id/fetched", [findDone](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findDone(req, res);
        if (!run) return;
        if (!run->fetched.loaded()) return sendError(res, 404, "This run kept no files");
        sendJson(res, 200, run->fetched.index());
    });

    server.Get("/api/runs/:id/fetched/:n", [&site, &runs, findDone](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findDone(req, res);
        if (!run) return;
        if (!run->fetched.loaded()) return sendError(res, 404, "This run kept no files");
        const std::string& which = req.path_params.at("n");
        std::filesystem::path file;
        std::string name;
        if (which == "zip") {
            if (!run->fetched.zip(runs.folded(*run), file)) return sendError(res, 500, "The zip could not be written");
            name = "fetch-" + run->id.substr(0, 8) + ".zip";
        } else {
            size_t id = 0;
            if (parseInteger<size_t>(which, id, 0, 1 << 20)) name = run->fetched.name(id);
            if (name.empty()) return sendError(res, 404, "No such file");
            file = run->fetched.folder() / name;
            name.erase(0, name.find('/') + 1);
        }
        std::error_code ec;
        uint64_t size = std::filesystem::file_size(file, ec);
        if (ec) return sendError(res, 404, "That file is gone");
        const bool view = req.has_param("view") && which != "zip";
        if (!view) res.set_header("Content-Disposition", "attachment; filename=\"" + name + "\"");
        sendFile(site, res, run, file, size, view ? "text/plain; charset=utf-8" : "application/octet-stream");
    });

// by LeakD - leakd.fr
    server.Get("/api/runs/:id/texts/:n", [&runs, findDone](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findDone(req, res);
        if (!run) return;
        std::string text;
        uint64_t id = 0;
        if (!parseInteger<uint64_t>(req.path_params.at("n"), id, 1, uint64_t(1) << 53) || !runs.wholeText(*run, id, text))
            return sendError(res, 404, "This text was not kept whole");
        res.set_content(std::move(text), "application/octet-stream");
    });

    server.Get("/api/runs/:id/files/:name", [&site, &runs, findDone](const Request& req, Response& res) {
        std::shared_ptr<Run> run = findDone(req, res);
        if (!run) return;
        const std::string& name = req.path_params.at("name");
        std::filesystem::path file;
        const char *suffix, *type = "text/plain; charset=utf-8";
        uint64_t size;
        if (name == "folded") {
            std::error_code ec;
            file = runs.folded(*run), suffix = ".log", size = std::filesystem::file_size(file, ec);
            if (ec) size = 0;
        } else if (name == "log") {
            file = "log.txt", suffix = ".full.log", size = run->outcome.logBytes;
        } else if (name == "jsonl") {
            file = "events.jsonl", suffix = ".jsonl", size = run->outcome.recordBytes;
            type = "application/x-ndjson; charset=utf-8";
        } else if (name == "script") {
            file = "reconstructed.luau", suffix = ".reconstructed.luau", size = run->outcome.scriptBytes;
        } else {
            return sendError(res, 404, "Not found");
        }
        if (!req.has_param("view"))
            res.set_header("Content-Disposition", "attachment; filename=\"run-" + run->id.substr(0, 8) + suffix + "\"");
        sendFile(site, res, run, run->directory / file, size, type);
    });
}

}
