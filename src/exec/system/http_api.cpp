// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/asset_delivery.h"
#include "exec/closures/common.h"
#include "exec/system/awaited.h"
#include "exec/system/crypto.h"
#include "exec/system/file_hosts.h"
#include "exec/system/net.h"
#include "exec/system/system.h"

#include "engine/instance.h"
#include "engine/internal.h"
#include "engine/observer.h"
#include "engine/scheduler.h"
#include "engine/services/assets.h"
#include "core/identity.h"
#include "core/own.h"

#include "lua.h"
#include "lualib.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>

namespace rbx::exec::system {
namespace {

constexpr size_t kMaxBody = 256u << 20;

void pushHeaders(lua_State* L, const net::Headers& headers) {
    lua_newtable(L);
    std::map<std::string, std::string> sorted;
    for (const auto& [name, value] : headers)
        sorted[name] = value;
    for (const auto& [name, value] : sorted) {
        pushString(L, name);
        pushString(L, value);
        lua_rawset(L, -3);
    }
}

void pushResponse(lua_State* L, const net::Response& response) {
    lua_rawcheckstack(L, 6);
    lua_createtable(L, 0, 5);
    pushString(L, response.body);
    lua_rawsetfield(L, -2, "Body");
    pushHeaders(L, response.headers);
    lua_rawsetfield(L, -2, "Headers");
    lua_pushinteger(L, response.status);
    lua_rawsetfield(L, -2, "StatusCode");
    pushString(L, response.statusMessage);
    lua_rawsetfield(L, -2, "StatusMessage");
    lua_pushboolean(L, response.status >= 200 && response.status < 400);
    lua_rawsetfield(L, -2, "Success");
}

// by LeakD
bool sameName(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
        [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

std::string headerSafe(std::string s) {
    std::erase_if(s, [](char c) { return c == '\r' || c == '\n' || c == '\0'; });
    return s;
}

net::Request onWire(lua_State* L, net::Request request, bool identify) {
    const Config& config = envOf(L).config;
    auto add = [&](const char* name, std::string value) {
        if (std::none_of(request.headers.begin(), request.headers.end(), [&](const auto& h) { return sameName(h.first, name); }))
            request.headers.emplace_back(name, headerSafe(std::move(value)));
    };
    add("Accept", "*/*");
    add("Roblox-Game-Id", config.jobId);
    add("Roblox-Session-Id", "{\"GameId\":\"" + config.jobId + "\"}");
    if (identify) {
        const std::string& hwid = identity::current(config.randomSeed).hwid;
        std::erase_if(request.headers, [](const auto& h) { return sameName(h.first, "Potassium-Fingerprint") || sameName(h.first, "Potassium-User-Identifier"); });
        add("Potassium-Fingerprint", hwid);
        add("Potassium-User-Identifier", hwid);
    }
    if (!request.body.empty() || request.method == "POST")
        add("Content-Type", "application/x-www-form-urlencoded");
    return request;
}

net::Request withoutOwner(lua_State* L, net::Request request, const std::string& host) {
    keepOwner(L, request.url, true, host);
    keepOwner(L, request.body, true, host);
    for (auto& [name, value] : request.headers)
        keepOwner(L, value, true, host);
    return request;
}

void withoutOwner(lua_State* L, const net::Request& request, net::Response& response) {
    const std::string_view source = response.source;
    if (source == "simulated")
        return;
    const Config& config = envOf(L).config;
    const std::optional<net::Url> url = net::parseUrl(request.url);
    const std::string host = url ? url->host : std::string("the server");
    if (source == "live" && config.httpRelay.empty() && config.httpProxy.empty())
        own::learn(request.url, response.body);
    keepOwner(L, response.body, false, host);
    for (auto& [name, value] : response.headers)
        keepOwner(L, value, false, host);
}

// Discord: prostone_hel - leakd.fr
net::Response exchange(lua_State* L, const char* via, const net::Request& request) {
    Env& env = envOf(L);
    net::Response response;
    if (!env.observer || !env.observer->answer(request, response))
        response = net::perform(env.config, request, env.deadline);
    if (env.observer)
        env.observer->answered(L, via, request, response);
    return response;
}

void record(lua_State* L, const char* via, const net::Request& request, net::Response& response, uint64_t seq, uint32_t scope = 0) {
    if (!response.ok) {
        response.status = 0;
        response.statusMessage = response.curlError;
    }
    if (!envOf(L).log.enabled || threadInfo(L).internal)
        return;
    log::Event e;
    e.kind = log::Kind::Http;
    e.seq = seq;
    e.scope = scope;
    e.target = via;
    e.message = request.method;
    e.args.push_back(log::captureString(request.url.data(), request.url.size()));
    lua_rawcheckstack(L, 2);
    pushHeaders(L, request.headers);
    e.args.push_back(log::capture(L, -1));
    lua_pop(L, 1);
    e.args.push_back(log::captureString(request.body.data(), request.body.size()));
    if (response.ok) {
        pushResponse(L, response);
        e.results.push_back(log::capture(L, -1));
        lua_pop(L, 1);
        std::string_view source = response.source;
        e.results.push_back(log::captureString(source.data(), source.size()));
    } else {
        e.failed = true;
        e.message += ": " + response.error;
    }
    logEvent(L, std::move(e));
}

using Give = int (*)(lua_State* L, const net::Response& response);

class Sent final : public Awaited {
public:
    Sent(lua_State* L, const char* via, const net::Request& request, net::Request wire, Give give)
        : response(), via_(via), request_(request), wire_(std::move(wire)), give_(give), settings_(networkOf(L)), deadline_(envOf(L).deadline),
          seq_(envOf(L).nextSeq++), scope_(threadInfo(L).scope) {
        response.error = lost_.error = "not enough memory";
        response.curlError = lost_.curlError = "Could not connect to server";
    }
    net::Response response;

// by LeakD - leakd.fr
private:
    void work() override { response = net::ask(*settings_, wire_, deadline_); }
    void tell(lua_State* L, bool came) override {
        net::Response& got = came ? response : lost_;
        if (!came)
            lost_.error = "no answer before the end of the run", lost_.curlError = "Timeout was reached", lost_.source = "live";
        const bool alone = L == envOf(L).L;
        withoutOwner(L, request_, got);
        if (CodeObserver* observer = envOf(L).observer.get())
            observer->answered(L, via_, wire_, got);
        record(L, via_, request_, got, seq_, alone ? scope_ : 0);
    }
    int give(lua_State* L, bool came) override { return give_(L, came ? response : lost_); }

    const char* via_;
    net::Request request_, wire_;
    Give give_;
    std::shared_ptr<const Config> settings_;
    std::chrono::steady_clock::time_point deadline_;
    uint64_t seq_;
    uint32_t scope_;
    net::Response lost_;
};

std::string codeAsking(lua_State* L) {
    State& state = stateOf(L);
    for (const CallInfo* ci = L->ci; ci > L->base_ci; --ci) {
        int number = 0;
        const std::string* text = ttisfunction(ci->func) && !clvalue(ci->func)->isC ? closures::sourceOfFunction(L, clvalue(ci->func), number) : nullptr;
        if (!text)
            continue;
        std::string& code = state.codes[text];
        if (code.empty())
            code = crypto::hex(crypto::digest(crypto::Hash::Sha256, *text));
        return code;
    }
    return {};
}

class InVain final : public Outside {
public:
    bool arrived() const override { return false; }
    double patience(double) const override { return 0; }
    bool owed(double) const override { return false; }
    bool deliver(lua_State*) override { return true; }
    void leave(lua_State* L) override {
        const size_t files = net::askedInVain();
        if (!files || !envOf(L).log.enabled)
            return;
        log::Event e;
        e.kind = log::Kind::Hint;
        e.message = std::to_string(files) + (files == 1 ? " file was" : " files were") + " asked for ahead of the script, which did not ask for " + (files == 1 ? "it" : "them");
        logEvent(L, std::move(e));
    }
};

// leakd.fr
void askAhead(lua_State* L, const net::Request& like, const std::vector<std::string>& addresses) {
    if (addresses.empty())
        return;
    if (!std::exchange(stateOf(L).tellsAhead, true))
        envOf(L).scheduler->addOutside(std::make_shared<InVain>());
    net::askAhead(networkOf(L), like, addresses, envOf(L).deadline);
}

void askListed(lua_State* L, const net::Request& wire) {
    constexpr int kLooks = 8;
    constexpr size_t kMostListed = 64;
    State& state = stateOf(L);
    if (state.addressLooks >= kLooks || !net::plainKind(*networkOf(L), wire) || !net::givesFiles(wire.url))
        return;
    const std::string host = wire.url.substr(0, wire.url.find('/', 8) + 1);
    const std::vector<std::string> others = textsBeside(L, wire.url, [&](std::string_view s) { return s.starts_with(host) && net::givesFiles(std::string(s)); }, kMostListed);
    state.addressLooks += !others.empty();
    askAhead(L, wire, others);
}

void (*chunkLoadedBefore)(lua_State* L, const std::string& source) = nullptr;
void chunkLoaded(lua_State* L, const std::string& source) {
    if (chunkLoadedBefore)
        chunkLoadedBefore(L, source);
    const Config& config = envOf(L).config;
    if (!config.httpCache || envOf(L).observer || (!config.internet && config.httpAllow.empty()))
        return;
    constexpr size_t kFew = 8;
    std::vector<std::string> written;
    for (size_t at = source.find("HttpGet"); at != std::string::npos && written.size() <= kFew; at = source.find("HttpGet", at + 7)) {
        size_t begin = at + 7;
        begin += source.compare(begin, 5, "Async") == 0 ? 5 : 0;
        const auto blank = [&] { return begin < source.size() && (source[begin] == ' ' || source[begin] == '('); };
        while (blank())
            ++begin;
        if (begin >= source.size() || (source[begin] != '"' && source[begin] != '\''))
            continue;
        const size_t end = source.find_first_of("\"'\\\n", begin + 1);
        if (end == std::string::npos || source[end] != source[begin])
            continue;
        if (std::string address = source.substr(begin + 1, end - begin - 1); net::givesFiles(address) && std::find(written.begin(), written.end(), address) == written.end())
            written.push_back(std::move(address));
    }
    if (written.size() < 2 || written.size() > kFew)
        return;
    net::Request like;
    like.headers = net::plainHeaders(*networkOf(L), 'g');
    askAhead(L, like, written);
}

// by Prostone
int send(lua_State* L, const char* via, const net::Request& asked, bool identify, Give give, const char* refusal = nullptr) {
    Env& env = envOf(L);
    std::optional<net::Request> cleaned;
    if (const std::optional<net::Url> url = net::parseUrl(asked.url); url && !refusal && net::allowed(env.config, *url))
        cleaned = withoutOwner(L, asked, url->host);
    const net::Request& request = cleaned ? *cleaned : asked;
    net::Response response;
    if (refusal) {
        response.error = refusal;
    } else {
        net::Request wire = onWire(L, request, identify);
        if (!env.observer || !env.observer->answer(wire, response)) {
            bool earlier = false;
            std::optional<net::Response> known = net::known(env.config, wire, &earlier);
            if (!known) {
                wire.by = codeAsking(L);
                askListed(L, wire);
            }
            if (!known || earlier) {
                const double seconds = known ? known->seconds : 0;
                auto sent = std::make_shared<Sent>(L, via, request, std::move(wire), give);
                if (known)
                    sent->response = std::move(*known);
                return waitFor(L, std::move(sent), seconds, known.has_value());
            }
            response = std::move(*known);
            withoutOwner(L, request, response);
        }
        if (env.observer)
            env.observer->answered(L, via, wire, response);
    }
    record(L, via, request, response, env.nextSeq++);
    return yieldResults(L, give(L, response), kLatency);
}

void checkUrl(lua_State* L, std::string_view url) {
    if (!url.starts_with("http://") && !url.starts_with("https://"))
        fail(L, "invalid protocol");
}

std::string userAgent(lua_State* L) {
    const Config& config = envOf(L).config;
    return config.executorName + "/" + config.executorVersion;
}

// made by Prostone - leakd.fr
[[noreturn]] void badRequest(lua_State* L, const char* what) {
    luaL_argerrorL(L, 1, what);
}

std::optional<std::string> textField(lua_State* L, const char* name, const char* mistake) {
    lua_getfield(L, 1, name);
    std::optional<std::string> out;
    if (lua_isstring(L, -1)) {
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        out = std::string(s, len);
    } else if (!lua_isnil(L, -1)) {
        badRequest(L, mistake);
    }
    lua_pop(L, 1);
    return out;
}

net::Headers pairsField(lua_State* L, const char* name, const char* notTable, const char* notText) {
    lua_getfield(L, 1, name);
    net::Headers out;
    if (lua_istable(L, -1)) {
        int table = lua_gettop(L);
        for (int it = 0; (it = lua_rawiter(L, table, it)) >= 0;) {
            if (!lua_isstring(L, -2) || !lua_isstring(L, -1))
                badRequest(L, notText);
            if (lua_type(L, -2) == LUA_TNUMBER) {
                lua_pushliteral(L, "invalid key to 'next'");
                lua_error(L);
            }
            size_t keyLength = 0, valueLength = 0;
            const char* key = lua_tolstring(L, -2, &keyLength);
            const char* value = lua_tolstring(L, -1, &valueLength);
            if (keyLength > 65536 || valueLength > 65536)
                badRequest(L, notText);
            out.emplace_back(headerSafe(std::string(key, keyLength)), headerSafe(std::string(value, valueLength)));
            lua_pop(L, 2);
        }
    } else if (!lua_isnil(L, -1)) {
        badRequest(L, notTable);
    }
    lua_pop(L, 1);
    std::sort(out.begin(), out.end());
    return out;
}

// LeakD Env Logger
bool knownMethod(std::string_view method) {
    return method == "GET" || method == "POST" || method == "PUT" || method == "DELETE" || method == "PATCH" || method == "HEAD" ||
           method == "OPTIONS";
}

int request(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 1);
    net::Request r;
    lua_getfield(L, 1, "Url");
    if (lua_isnil(L, -1))
        fail(L, "Url required");
    if (!lua_isstring(L, -1))
        fail(L, "invalid protocol");
    size_t length = 0;
    const char* url = lua_tolstring(L, -1, &length);
    if (length > 65536)
        fail(L, "invalid protocol");
    r.url.assign(url, std::min(length, std::strlen(url)));
    lua_pop(L, 1);
    checkUrl(L, r.url);
    lua_getfield(L, 1, "Method");
    if (lua_isstring(L, -1)) {
        size_t len = 0;
        const char* method = lua_tolstring(L, -1, &len);
        r.method.assign(method, len);
        for (char& c : r.method)
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');
    }
    lua_pop(L, 1);
    r.headers = pairsField(L, "Headers", "headers must be a table", "header key and value must be strings");
    std::string cookies;
    for (const auto& [name, value] : pairsField(L, "Cookies", "cookies must be a table", "cookie key and value must be strings"))
        cookies += (cookies.empty() ? "" : "; ") + name + "=" + value;
    r.body = textField(L, "Body", "body must be a string").value_or("");
    if (r.body.size() > kMaxBody)
        fail(L, "request body too large");
    if (r.method != "POST" && r.method != "PUT" && r.method != "PATCH")
        r.body.clear();
    auto given = [&](const char* name) { return std::any_of(r.headers.begin(), r.headers.end(), [&](const auto& h) { return sameName(h.first, name); }); };
    if (!cookies.empty() && !given("Cookie"))
        r.headers.emplace_back("Cookie", cookies);
    if (std::none_of(r.headers.begin(), r.headers.end(), [](const auto& h) { return h.first == "User-Agent"; }))
        r.headers.insert(r.headers.begin(), {"User-Agent", userAgent(L)});
    return send(L, "request", r, true, [](lua_State* to, const net::Response& response) {
        pushResponse(to, response);
        return 1;
    }, knownMethod(r.method) ? nullptr : "unknown method");
}

// by LeakD
}

void keepOwner(lua_State* L, std::string& text, bool leaves, const std::string& host) {
    const std::string found = own::hide(text, leaves ? own::Way::Out : own::Way::In);
    if (found.empty() || !stateOf(L).keptBack.insert((leaves ? "to " : "from ") + host + " " + found).second)
        return;
    log::Event e;
    e.kind = log::Kind::Hint;
    e.message = (leaves ? "taken out of what is sent to " : "taken out of the answer of ") + host + ": " + found;
    logEvent(L, std::move(e));
}

int fetch(lua_State* L, const char* via, const net::Request& r) {
    if (r.url.find("http://") == std::string::npos && r.url.find("https://") == std::string::npos)
        fail(L, "invalid protocol");
    return send(L, via, r, false, [](lua_State* to, const net::Response& response) {
        pushString(to, response.status >= 400 ? std::string_view() : std::string_view(response.body));
        return 1;
    });
}

namespace {

int httpget(lua_State* L) {
    int at = lua_isstring(L, 1) ? 1 : 2;
    if (!lua_isstring(L, at))
        luaL_typeerrorL(L, 2, "string");
    size_t len = 0;
    const char* url = lua_tolstring(L, at, &len);
    if (len > 65536)
        fail(L, "invalid protocol");
    net::Request r;
    r.url.assign(url, std::min(len, std::strlen(url)));
    r.headers.emplace_back("User-Agent", "Roblox/WinInet");
    return fetch(L, lua_type(L, 1) == LUA_TUSERDATA ? "game:HttpGet" : "httpget", r);
}

int httpPostAsync(lua_State* L) {
    if (lua_gettop(L) < 3)
        raiseError(L, "Argument 2 missing or nil");
    raiseError(L, "Game:HttpPostAsync is only available in non-networked DMs");
}

class Objects final : public Awaited {
public:
    explicit Objects(const std::string& url) : url_(url) {}

// Discord: prostone_hel - leakd.fr
private:
    void work() override {}
    void tell(lua_State*, bool) override {}
    int give(lua_State* L, bool) override {
        lua_rawcheckstack(L, 6);
        services::pushInstances(L, assets::objectsOf(L, url_, "GetObjects"));
        return 1;
    }
    std::string url_;
};

int loadObjects(lua_State* L, const std::string& url) {
    if (assets::begin(L, url))
        return waitFor(L, std::make_shared<Objects>(url), kLatency, true);
    lua_rawcheckstack(L, 6);
    services::pushInstances(L, assets::objectsOf(L, url, "GetObjects"));
    return yieldResults(L, 1, kLatency);
}

bool mayBegin(const Config& config, int64_t id) {
    return !config.assetKey.empty() && !config.httpMocks.contains("https://assetdelivery.roblox.com/v1/asset/?id=" + std::to_string(id));
}

void beginNamed(lua_State* L, int64_t asked) {
    constexpr int kLooks = 8;
    Env& env = envOf(L);
    State& state = stateOf(L);
    if (state.assetLooks >= kLooks)
        return;
    ++state.assetLooks;
    std::vector<int64_t> ids = numbersBeside(L, asked);
    std::erase_if(ids, [&](int64_t id) { return !mayBegin(env.config, id) || env.config.assets.contains(id); });
    eachHeapString(L, [&](std::string_view s) {
        if (s.size() > 13 && s.size() <= 100 && (s[0] == 'r' || s[0] == 'h') && ids.size() < 1000)
            if (const std::optional<int64_t> id = assets::idOf(s); id && mayBegin(env.config, *id) && !env.config.assets.contains(*id))
                ids.push_back(*id);
    });
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    beginAhead(networkOf(L), ids, env.deadline);
}

bool beginDownload(lua_State* L, int64_t id, bool ahead) {
    const Env& env = envOf(L);
    if (!mayBegin(env.config, id))
        return false;
    if (ahead) {
        beginAhead(networkOf(L), {id}, env.deadline);
        return false;
    }
    const bool begun = beginDelivery(networkOf(L), id, env.deadline);
    beginNamed(L, id);
    return begun;
}

// by LeakD - leakd.fr
bool download(lua_State* L, const std::string& url, std::string& body, std::string& origin) {
    const Config& config = envOf(L).config;
    static constexpr const char* kNoKey = "Roblox answered 401: no asset key";
    static bool noKey = false;
    const bool ofRoblox = assets::idOf(url) && !config.httpMocks.contains(url);
    if (ofRoblox && !config.assetKey.empty()) {
        Delivery got = deliver(networkOf(L), *assets::idOf(url), envOf(L).deadline);
        if (CodeObserver* observer = envOf(L).observer.get(); observer && !got.contacted.empty()) {
            net::Request asked;
            asked.url = url;
            net::Response told;
            told.ok = got.found;
            told.error = got.origin;
            told.status = got.found ? 200 : 0;
            told.body = got.body;
            told.source = "live";
            told.contacted = got.contacted;
            observer->answered(L, "asset", asked, told);
        }
        if (got.found || !got.origin.empty()) {
            origin = std::move(got.origin);
            body = std::move(got.body);
            return got.found;
        }
    } else if (ofRoblox && noKey) {
        origin = kNoKey;
        return false;
    }
    std::optional<net::Url> parsed = net::parseUrl(url);
    if (!config.httpMocks.contains(url) && !(parsed && net::allowed(config, *parsed))) {
        if (CodeObserver* observer = envOf(L).observer.get())
            observer->notContacted(L, "asset", url);
        return false;
    }
    net::Request request;
    request.url = url;
    request.headers.emplace_back("User-Agent", "Roblox/WinInet");
    net::Response response = exchange(L, "asset", request);
    if (response.ok && response.status == 401 && ofRoblox) {
        noKey = true;
        origin = kNoKey;
        return false;
    }
    if (!response.ok || response.status >= 400) {
        origin = url + (response.ok ? " answered " + std::to_string(response.status) : ": " + response.error);
        return false;
    }
    origin = url;
    body = std::move(response.body);
    return true;
}

// leakd.fr
int getobjects(lua_State* L) {
    if (lua_gettop(L) == 1 && lua_type(L, 1) == LUA_TSTRING)
        return loadObjects(L, checkString(L, 1));
    if (!lua_isstring(L, 2))
        luaL_typeerrorL(L, 2, "string");
    size_t size = 0;
    const char* address = lua_tolstring(L, 2, &size);
    return loadObjects(L, std::string(address, size));
}

int dangerousCall(lua_State* L) {
    luaL_error(L, "dangerous call");
}

void openHttp(Env& env) {
    global(env, "request", request, resumeResults);
    global(env, "http_request", request, resumeResults);
    defineInLibrary(env, "http", "request", request, nullptr, resumeResults);
    global(env, "httpget", httpget, resumeResults);
    global(env, "HttpGet", httpget, resumeResults);
    global(env, "getobjects", getobjects, resumeResults);
    env.download = download;
    env.beginDownload = beginDownload;
    chunkLoadedBefore = env.chunkLoaded;
    env.chunkLoaded = chunkLoaded;
    if (env.config.context != "executor")
        return;
    lua_State* L = env.L;
    pushGenv(env);
    lua_rawgetfield(L, -1, "HttpGet");
    hookInstanceMethod(L, "HttpGet", -1, httpget, resumeResults);
    hookInstanceMethod(L, "httpGet", -1, httpget, resumeResults);
    hookInstanceMethod(L, "HttpGetAsync", -1, httpget, resumeResults, true);
    lua_rawgetfield(L, -2, "getobjects");
    hookInstanceMethod(L, "GetObjects", -1, getobjects, resumeResults);
    lua_pop(L, 3);
    registerMethod("DataModel", "HttpPostAsync", httpPostAsync);
    for (const char* name : {"GetAsync", "PostAsync", "RequestAsync"})
        registerMethod("HttpService", name, dangerousCall, nullptr, false);
    for (const char* name : {"PromptBulkPurchase", "PromptBundlePurchase", "PromptCancelSubscription",
             "PromptGamePassPurchase", "PromptPremiumPurchase", "PromptProductPurchase", "PromptPurchase",
             "PromptSubscriptionPurchase", "GetSubscriptionProductInfoAsync", "GetUserSubscriptionPaymentHistoryAsync",
             "GetUserSubscriptionStatusAsync", "PlayerOwnsAsset", "PlayerOwnsBundle"})
        registerMethod("MarketplaceService", name, dangerousCall, nullptr, false);
    registerMethod("CaptureService", "StartUploadCaptureAsync", dangerousCall, nullptr, false);
    hideInstanceMember(L, "GetObjectsAsync");
}

// by Prostone
const Module kModule{openHttp};

}
}
