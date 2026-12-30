// LeakD Env Logger - by Prostone - leakd.fr
#include "fetch/collector.h"

#include "core/identity.h"
#include "core/json.h"
#include "core/log.h"
#include "core/outcome.h"
#include "core/secrets.h"
#include "core/text.h"
#include "engine/env.h"
#include "exec/system/crypto.h"
#include "exec/system/net.h"
#include "exec/system/outgoing.h"
#include "fetch/names.h"

#include "lua.h"
#include "lualib.h"

#include "lbytecode.h"
#include "ldebug.h"
#include "lobject.h"
#include "lstate.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <thread>

namespace rbx::fetch {

namespace net = exec::system::net;

namespace {

constexpr size_t kMaxUrls = 20;
constexpr size_t kMaxFailures = 200;
constexpr size_t kMaxKicks = 5;
constexpr size_t kMaxCarried = 40, kMaxSaid = 20, kMaxWarnings = 5;
constexpr size_t kMaxBody = 4000;
constexpr size_t kMaxSpeech = size_t(1) << 14;
constexpr size_t kMaxHosts = 200;
constexpr size_t kMaxPosts = 200;
constexpr size_t kMaxMentioned = 300;
constexpr size_t kMaxHeld = size_t(32) << 20;
constexpr size_t kMinPart = 64;
constexpr size_t kOnTheSpot = 24;
constexpr size_t kMaxPath = 259;
constexpr size_t kAroundBase = 18;
constexpr size_t kMaxFunctions = 2'000'000;
constexpr int kMaxBuilt = 40;

// made by Prostone - leakd.fr
std::filesystem::path toPath(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string hostOf(const std::string& url) {
    std::optional<net::Url> parsed = net::parseUrl(url);
    return parsed ? parsed->host : std::string();
}

bool readOnly(const std::string& method) { return method == "GET" || method == "HEAD"; }

bool isWebPage(std::string_view text) {
    std::string start(trimmed(text).substr(0, 14));
    for (char& c : start)
        c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    return start.starts_with("<!doctype html") || start.starts_with("<html");
}

std::string number(size_t n) {
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "%03zu", n);
    return buffer;
}

void addOnce(std::vector<std::string>& list, const std::string& item, size_t max) {
    if (list.size() < max && std::find(list.begin(), list.end(), item) == list.end())
        list.push_back(item);
}

template <class F>
void eachProto(const Proto* main, F&& f) {
    std::vector<const Proto*> pending{main};
    while (!pending.empty()) {
        const Proto* p = pending.back();
        pending.pop_back();
        f(p);
        for (int i = 0; i < p->sizep; ++i)
            pending.push_back(p->p[i]);
    }
}

const Proto* codeOf(const Proto* p) {
    return p->userdata ? static_cast<const Proto*>(p->userdata) : p;
}

// LeakD Env Logger
const Proto* protoOnTop(lua_State* L) {
    return lua_isLfunction(L, -1) ? clvalue(L->top - 1)->l.p : nullptr;
}

std::string messageOf(const std::string& body, bool& accepted, bool& refused) {
    accepted = refused = false;
    if (body.empty() || body.size() > kMaxSpeech)
        return {};
    std::string error;
    if (std::optional<json::Value> v = body[body.find_first_not_of(" \t\r\n") == body.npos ? 0 : body.find_first_not_of(" \t\r\n")] == '{'
                                           ? json::parse(body, &error) : std::nullopt; v && v->type == json::Value::Type::Object) {
        for (const char* name : {"success", "valid", "ok", "authenticated", "authorized"})
            if (const json::Value* flag = v->find(name); flag && flag->type == json::Value::Type::Bool)
                (flag->boolean ? accepted : refused) = true;
        for (const json::Value* object : std::initializer_list<const json::Value*>{&*v, v->find("error"), v->find("data")})
            if (object && object->type == json::Value::Type::Object)
                for (const char* name : {"message", "error", "reason", "msg", "detail", "description"})
                    if (std::string text = object->getString(name); !text.empty())
                        return shownText(text, 300);
        return {};
    }
    if (body.size() > 300 || body.find_first_of("<>{}=()") != body.npos)
        return {};
    return shownText(trimmed(body), 300);
}

std::string siteOf(const std::string& host) {
    if (host.find_first_not_of("0123456789.") == host.npos || host.find(':') != host.npos)
        return host;
    size_t dot = host.rfind('.');
    dot = dot == host.npos || !dot ? host.npos : host.rfind('.', dot - 1);
    return dot == host.npos ? host : host.substr(dot + 1);
}

bool ours(lua_State* L) {
    const ThreadInfo& info = threadInfo(L);
    return !info.internal && !info.game;
}

}

Collector::Collector(std::string folder, Limits limits, std::vector<Key> keys, Posting posting, bool whole)
    : folder_(std::move(folder)), limits_(limits), keys_(std::move(keys)), posting_(std::move(posting)),
      maxBase_(std::clamp<size_t>(kMaxPath - std::min(kMaxPath, toPath(folder_).native().size() + kAroundBase), 12, 90)), whole_(whole) {}
Collector::~Collector() {
    if (!writer_.joinable())
        return;
    {
        std::lock_guard lock(mutex_);
        closing_ = true;
    }
    changed_.notify_all();
    writer_.join();
}

// by LeakD
void Collector::attach(Env& env) {
    env_ = &env;
    if (!env.config.httpRelay.empty())
        seen_ = "the address of your relay, not this computer's";
    else if (!env.config.httpProxy.empty())
        seen_ = "the address your proxy goes out with";
    lua_Callbacks* callbacks = lua_callbacks(env.L);
    interrupt_ = callbacks->interrupt;
    callbacks->interrupt = safepoint;
    chunkLoaded_ = env.chunkLoaded;
    env.chunkLoaded = chunkLoaded;
}

void Collector::safepoint(lua_State* L, int gc) {
    Env& env = envOf(L);
    Collector& self = static_cast<Collector&>(*env.observer);
    if (gc < 0 && ttisfunction(L->ci->func)) {
        const Closure* function = clvalue(L->ci->func);
        if (!function->isC && function->l.p->is_vararg) {
            auto it = self.functions_.find(codeOf(function->l.p));
            if (it != self.functions_.end() && it->second.main && it->second.size == function->l.p->sizecode) {
                Function& file = it->second;
                if (!file.running) {
                    file.running = true;
                    ++self.files_[file.file].runs;
                    self.files_[file.file].handed = false;
                }
                if (LUAU_INSN_OP(L->ci->savedpc[-1]) == LOP_RETURN)
                    file.running = false;
            }
        }
    }
    if (self.did_ && !self.whole_ && gc < 0 && (++self.points_ & 4095) == 0)
        self.working();
    if (self.interrupt_)
        self.interrupt_(L, gc);
}

void Collector::chunkLoaded(lua_State* L, const std::string& source) {
    Collector& self = static_cast<Collector&>(*envOf(L).observer);
    if (const Proto* main = protoOnTop(L); main && !self.functions_.empty())
        eachProto(main, [&](const Proto* p) { self.functions_.erase(p); });
    if (self.chunkLoaded_)
        self.chunkLoaded_(L, source);
}

// Discord: prostone_hel - leakd.fr
Asker Collector::caller(lua_State* L, const char* via) const {
    Asker by;
    by.via = via;
    for (CallInfo* ci = L->ci; ci > L->base_ci; --ci) {
        if (!isLua(ci))
            continue;
        Proto* p = ci_func(ci)->l.p;
        auto it = functions_.find(codeOf(p));
        if (it == functions_.end() || it->second.size != p->sizecode)
            continue;
        by.file = it->second.file;
        by.line = p->lineinfo ? luaG_getline(p, pcRel(ci->savedpc, p)) : 0;
        break;
    }
    return by;
}

int Collector::find(const std::string& contents, std::string& sha256) const {
    sha256 = exec::system::crypto::hex(exec::system::crypto::digest(exec::system::crypto::Hash::Sha256, contents));
    auto it = byHash_.find(sha256);
    return it == byHash_.end() ? -1 : it->second;
}

std::string Collector::write(const std::string& folder, const std::string& name, const std::string& contents, std::string& note) {
    std::error_code ec;
    if (!folder.empty())
        std::filesystem::create_directory(toPath(folder_ + "/" + folder), ec);
    const std::string relative = folder.empty() ? name : folder + "/" + name;
    std::FILE* file = text::openFile(folder_ + "/" + relative, "wbx");
    bool ok = file && std::fwrite(contents.data(), 1, contents.size(), file) == contents.size();
    ok = (file && std::fclose(file) == 0) && ok;
    if (ok)
        return relative;
    if (file)
        std::filesystem::remove(toPath(folder_ + "/" + relative), ec);
    note = "could not be written to the disk";
    return {};
}

int Collector::add(const std::string& contents, std::string sha256, bool code, std::string base) {
    size_t& count = code ? codes_ : others_;
    const size_t room = code ? limits_.maxBytes : limits_.maxBytes / 4 * 3;
    if (count >= limits_.maxFiles || bytes_ + contents.size() > room) {
        ++omitted_;
        return -1;
    }
    File file;
    file.code = code;
    file.size = contents.size();
    file.sha256 = sha256;
    base = cleanName(base, maxBase_);
    if (base.empty())
        base = "file";
    file.data = !code;
    file.number = int(count) + (code ? 0 : 1);
    file.name = code ? write("", number(file.number) + "_" + codeName(base), contents, file.note)
                     : write("data", number(file.number) + "_" + dataName(base, contents), contents, file.note);
    file.base = std::move(base);
    const std::string &hwid = identity::typedHwid(), &clientId = identity::typedClientId();
    file.holdsKey = std::any_of(keys_.begin(), keys_.end(), [&](const Key& key) { return key.value.size() >= secrets::kShortest && contents.find(key.value) != contents.npos; }) ||
                    (!hwid.empty() && contents.find(hwid) != contents.npos) || (!clientId.empty() && contents.find(clientId) != contents.npos);
    ++count;
    bytes_ += contents.size();
    int index = int(files_.size());
    files_.push_back(std::move(file));
    byHash_.emplace(std::move(sha256), index);
    return index;
}

// by LeakD - leakd.fr
void Collector::promote(int index) {
    File& file = files_[index];
    if (file.code || codes_ >= limits_.maxFiles) {
        file.code = true;
        return;
    }
    file.code = true;
    std::string name = number(codes_) + "_" + codeName(file.base);
    std::error_code ec;
    if (!file.name.empty())
        std::filesystem::rename(toPath(folder_ + "/" + file.name), toPath(folder_ + "/" + name), ec);
    if (!ec) {
        if (size_t(file.number) == others_)
            --others_;
        file.data = false;
        file.number = int(codes_);
        if (!file.name.empty())
            file.name = name;
    }
    ++codes_;
}

bool Collector::answer(const net::Request& request, net::Response& response) {
    std::optional<net::Url> url = net::parseUrl(request.url);
    if (!url || env_->config.httpMocks.contains(request.url) || !net::mayLeave(env_->config, request.method, *url) || !net::allowed(env_->config, *url))
        return false;
    std::lock_guard lock(mutex_);
    auto it = repeats_.find(request.method + " " + request.url);
    if (readOnly(request.method) && it != repeats_.end() && it->second.sent >= limits_.maxRepeats && it->second.last) {
        response = *it->second.last;
        again_ = true;
        return true;
    }
    const bool full = !readOnly(request.method) && posted_.size() + leavingPosts_ >= kMaxPosts;
    if (sent_ + leavingAll_ < limits_.maxRequests && received_ < limits_.maxBytes && !full) {
        ++leaving_[request.method + " " + request.url];
        ++leavingAll_;
        leavingPosts_ += !readOnly(request.method);
        return false;
    }
    response = net::Response{};
    response.error = "not sent, a limit of fetch is reached (" +
                     (full ? std::to_string(kMaxPosts) + " POST requests" : sent_ + leavingAll_ < limits_.maxRequests ? sizeText(limits_.maxBytes) + " received" : std::to_string(limits_.maxRequests) + " requests") + ")";
    response.curlError = "Could not connect to server";
    return true;
}

// leakd.fr
void Collector::answered(lua_State* L, const char* via, const net::Request& request, const net::Response& response) {
    Recording recording(*env_);
    std::lock_guard lock(mutex_);
    if (finished_)
        return;
    if (const auto left = leaving_.find(request.method + " " + request.url); left != leaving_.end()) {
        --leavingAll_;
        leavingPosts_ -= !readOnly(request.method);
        if (!--left->second)
            leaving_.erase(left);
    }
    const bool again = std::exchange(again_, false);
    const std::string_view source = response.source;
    Asker by = caller(L, via);
    if (!whole_) {
        came(L, false);
        if (another(request.method + " " + request.url.substr(0, request.url.find('?')), 5))
            news(L);
        tellRequest(via, request, response, by);
    }
    if (requested_.size() < 10'000)
        requested_.insert(request.url);
    hidden_.address(request.url);
    if (!readOnly(request.method)) {
        for (const auto& [name, value] : request.headers)
            hidden_.header(name, value);
        hidden_.body(request.body);
    }
    const bool sent = source != "simulated";
    if (carry(request, response.ok ? response.status : 0, sent) | (sent && hear(request, response, by.file)))
        save();
    if (source == "live" && !again) {
        contacted_.insert(response.contacted.begin(), response.contacted.end());
        ++sent_;
        received_ += response.body.size();
        if (repeats_.size() < 10'000) {
            Repeat& repeat = repeats_[request.method + " " + request.url];
            ++repeat.sent;
            held_ -= repeat.last ? repeat.last->body.size() : 0;
            repeat.last.reset();
            if (held_ + response.body.size() <= kMaxHeld) {
                repeat.last = std::make_shared<net::Response>(response);
                held_ += response.body.size();
            }
        }
    }
    if (!response.refusedHost.empty())
        refuse(response.refusedHost, request.url);
    const bool posted = !readOnly(request.method) && source == "live" && !response.contacted.empty();
    if (posted) {
        for (const auto& [name, value] : response.headers)
            hidden_.header(name, value);
        hidden_.body(response.body);
        Posted p;
        p.method = request.method, p.url = request.url, p.by = by;
        p.status = response.ok ? response.status : 0;
        p.error = response.ok ? std::string() : response.error;
        for (const auto& [name, value] : request.headers)
            p.headers.push_back(startOf(name + ": " + value, 500));
        p.body = startOf(request.body, kMaxBody), p.bodySize = request.body.size();
        p.answer = startOf(response.body, kMaxBody), p.answerSize = response.body.size();
        p.identity = identityIn(request);
        posted_.push_back(std::move(p));
        save();
    }
    if (source == "simulated" && response.ok) {
        if (readOnly(request.method) ? refuse(hostOf(request.url), request.url) : fail(withheld_, request, 0, "", by))
            save();
        return;
    }
    if (!response.ok || response.status >= 400) {
        if (fail(failures_, request, response.status, response.ok ? response.statusMessage : response.error, by))
            save();
        return;
    }
    if (response.body.empty())
        return;
    std::string sha256;
    int index = find(response.body, sha256);
    const bool known = index >= 0;
    if (!known)
        index = add(response.body, sha256, false, nameOfUrl(shareable(request.url)));
    if (index < 0)
        return;
    File& file = files_[index];
    if (!known)
        file.origin = "download";
    if (file.urls.empty()) {
        file.status = response.status;
        file.requestedBy = by;
    }
    addOnce(file.urls, request.url, kMaxUrls);
    ++file.downloads;
    if (posted)
        posted_.back().file = index;
    if (!known || posted)
        save();
}

// by Prostone
void Collector::notContacted(lua_State*, const char*, const std::string& url) {
    std::lock_guard lock(mutex_);
    if (finished_)
        return;
    if (refuse(hostOf(url), url)) {
        news(nullptr);
        save();
    }
}

void Collector::given(lua_State* L, const char* via, const std::string& name, const std::string& contents) {
    if (contents.empty() || !ours(L))
        return;
    Recording recording(*env_);
    std::lock_guard lock(mutex_);
    if (finished_)
        return;
    std::string sha256;
    if (find(contents, sha256) >= 0)
        return;
    int index = add(contents, sha256, false, cleanName(shareable(name), 80));
    if (index < 0)
        return;
    File& file = files_[index];
    const std::string_view how = via;
    file.origin = how == "readfile" ? "file" : how == "queue_on_teleport" ? "queue" : "asset";
    file.label = shownText(name, 300);
    file.requestedBy = caller(L, via);
    news(L);
    save();
}

void Collector::loaded(lua_State* L, const char* via, const std::string& chunkName, const std::string& source, lua_State* holder,
    const std::string& error) {
    if (!ours(L))
        return;
    Recording recording(*env_);
    std::lock_guard lock(mutex_);
    if (finished_)
        return;
    const bool input = files_.empty();
    if (input)
        input_ = env_->mainChunk;
    if (source.empty() && !input)
        return;
    const std::string_view how = via;
    Asker by;
    if (!input) {
        by = caller(L, via);
        came(L, true);
    }
    std::string chunk = chunkName;
    if (!chunk.empty() && (chunk[0] == '@' || chunk[0] == '='))
        chunk.erase(0, 1);
    std::string sha256;
    int index = find(source, sha256);
    const bool known = index >= 0;
    if (!known) {
        int from = -1;
        for (const auto& [key, repeat] : repeats_)
            if (repeat.last && repeat.last->body.size() >= kMinPart &&
                (source.starts_with(repeat.last->body) || source.ends_with(repeat.last->body))) {
                std::string ignored;
                from = find(repeat.last->body, ignored);
                break;
            }
        std::string name, origin = "built";
        if (input) {
            name = "input", origin = "input";
        } else if (how == "require" || how == "getscriptclosure") {
            name = cleanName(chunk, 80), origin = "module";
        } else if (how == "loadfile" || how == "dofile") {
            name = cleanName(chunk, 80), origin = "file";
        } else if (from >= 0 && !files_[from].urls.empty()) {
            name = "changed_" + nameOfUrl(shareable(files_[from].urls.front()));
        } else if (std::string given = cleanName(shownText(chunk, 80), 60); !given.empty() && how == "loadstring") {
            name = given;
        }
        if (name.empty())
            name = by.file >= 0 ? "built_by_" + tag(by.file) + "_line_" + std::to_string(by.line) : "built";
        if (input) {
            const std::string kept = withoutKeys(source, keys_);
            if (kept != source)
                find(kept, sha256);
            index = add(kept, sha256, true, name);
            if (index >= 0 && kept != source)
                files_[index].note = "your key is replaced by its name";
        } else {
            index = add(source, sha256, true, cleanName(shareable(name), 90));
        }
        if (index < 0)
            return;
        files_[index].origin = origin;
        files_[index].from = from;
        if (origin == "module" || origin == "file")
            files_[index].label = shownText(chunk, 300);
    }
    if (by.file >= 0 && by.file != index && (how == "loadstring" || how == "loadfile" || how == "dofile")) {
        std::vector<int>& started = files_[by.file].started;
        if (std::find(started.begin(), started.end(), index) == started.end())
            started.push_back(index);
        files_[by.file].handed = true;
    }
    File& file = files_[index];
    const bool first = file.loads++ == 0;
    if (first) {
        if (!file.code)
            promote(index);
        file.chunk = input || chunk == input_ ? "script" : utf8(std::string_view(chunk).substr(0, 300));
        file.compiled = holder != nullptr;
        if (!holder)
            file.error = shownText(readable(error));
        if (by.file < 0 && file.requestedBy.file >= 0) {
            by.file = file.requestedBy.file;
            by.line = file.requestedBy.line;
        }
        file.loadedBy = by;
        if (!holder && isWebPage(source))
            file.note = "a web page, not a script";
        for (std::string& url : urlsIn(source, kMaxMentioned))
            hidden_.address(url), addOnce(mentioned_, url, kMaxMentioned);
    }
    if (functions_.size() > kMaxFunctions)
        functions_.clear();
    if (const Proto* main = holder ? protoOnTop(holder) : nullptr)
        eachProto(main, [&](const Proto* p) { functions_[p] = {index, p->sizecode, p == main, false, !whole_ && loadsByName(p)}; });
    if (!first)
        return;
    if (!whole_) {
        if (const Proto* main = holder ? protoOnTop(holder) : nullptr)
            readNames(file, main);
        if (file.origin != "built" || ++places_["built " + std::to_string(by.file) + " " + std::to_string(by.line)].count <= kMaxBuilt)
            news(L);
        follow();
        if (!input || !holder)
            tellLoad(index, via, by);
    }
    save();
}

// made by Prostone - leakd.fr
void Collector::raised(lua_State* L, const std::string& message) {
    if (!ours(L))
        return;
    std::lock_guard lock(mutex_);
    if (finished_)
        return;
    Asker at = caller(L, "");
    if (stopped_)
        return;
    if (!whole_)
        tellError(at.file, message);
    if (at.file < 0 || !files_[at.file].error.empty())
        return;
    files_[at.file].error = shownText(readable(message));
    follow();
    save();
}

std::string Collector::shareable(std::string text) const {
    secrets::hide(text);
    return hidden_.clean(std::move(text));
}

std::string Collector::startOf(std::string_view text, size_t size) const {
    constexpr size_t kLooked = size_t(1) << 16, kLongest = 10'000;
    const bool cut = text.size() > kLooked;
    std::string out = shareable(utf8(text.substr(0, kLooked)));
    if (cut)
        out.resize(out.size() > kLongest ? out.size() - kLongest : 0);
    return out.substr(0, size);
}

void Collector::happened(lua_State* L, const log::Event& event) {
    if (event.kind == log::Kind::Hint && (event.target == log::kLeftEmpty || event.target == log::kTypedPlaceholder)) {
        std::lock_guard lock(mutex_);
        keyBox_ = codes_ + 1;
        return;
    }
    const bool kick = event.kind == log::Kind::Call && event.member == "Kick";
    const bool warns = event.kind == log::Kind::Output && event.target == "warn";
    const bool calls = event.kind == log::Kind::Call && (event.member == "FireServer" || event.member == "InvokeServer");
    if (!kick && !warns && !calls && event.kind != log::Kind::Set && event.kind != log::Kind::Connect && event.kind != log::Kind::Hook)
        return;
    auto ofGame = [](const std::string& path) { return path == "workspace" || path.starts_with("game.") || path.starts_with("workspace."); };
    const bool touches = event.kind == log::Kind::Set && (ofGame(event.target) || (!event.args.empty() && ofGame(event.args[0].text)));
    const bool listens = event.kind == log::Kind::Connect;
    const bool works = calls || event.kind == log::Kind::Hook || (listens && ofGame(event.target)) ||
                       (event.kind == log::Kind::Set && event.target.starts_with("Drawing."));
    if ((event.synthetic && (whole_ || !(works || touches))) || !ours(L))
        return;
    std::lock_guard lock(mutex_);
    if (finished_)
        return;
    int nearest = -1;
    for (CallInfo* ci = L->ci; ci > L->base_ci; --ci) {
        if (!isLua(ci))
            continue;
        const Proto* p = ci_func(ci)->l.p;
        auto it = functions_.find(codeOf(p));
        if (it == functions_.end() || it->second.size != p->sizecode)
            continue;
        File& file = files_[it->second.file];
        if (nearest < 0) {
            nearest = it->second.file;
            file.connects = file.connects || listens;
        }
        file.busy = file.busy || works || touches;
        if (!event.synthetic) {
            file.acted = file.acted || (file.handed && !warns && !calls);
            file.touched = file.touched || touches;
        }
        if (it->second.main)
            break;
    }
    if (nearest >= 0 && !whole_ && (works || touches) && !std::exchange(did_, true))
        news(nullptr);
    if (nearest >= 0 && !program_ && !whole_)
        follow();
    if (event.synthetic)
        return;
    if (warns && nearest >= 0 && warnings_.size() < kMaxWarnings) {
        std::string text = shownText(!event.message.empty() ? event.message : event.args.empty() ? std::string() : event.args[0].str, 300);
        if (!text.empty() && std::none_of(warnings_.begin(), warnings_.end(), [&](const auto& w) { return w.second == text; })) {
            warnings_.emplace_back(nearest, std::move(text));
            save();
        }
    }
    if (!kick || kicks_.size() >= kMaxKicks)
        return;
    if (nearest >= 0)
        files_[nearest].kicked = true;
    kicks_.emplace_back(nearest, event.args.empty() ? std::string() : shownText(event.args[0].str, 500));
    if (!whole_) {
        did_ = true;
        news(L);
        follow();
        tellKick(nearest, kicks_.back().second);
    }
    save();
}

// LeakD Env Logger
int Collector::lastStage() const {
    int at = 0;
    for (size_t steps = 0; steps < files_.size(); ++steps) {
        const File& file = files_[at];
        if (file.started.size() != 1 || file.acted || file.kicked || !file.error.empty())
            break;
        at = file.started[0];
    }
    return at;
}

bool Collector::mayWait(int at) const {
    return at > 0 && !files_[at].touched &&
           std::none_of(files_[at].started.begin(), files_[at].started.end(), [&](int f) { return !files_[f].urls.empty(); });
}

bool Collector::partOf(int asker, int at) const {
    return asker == at || std::find(files_[at].started.begin(), files_[at].started.end(), asker) != files_[at].started.end();
}

const Collector::Said* Collector::denial(int at) const {
    if (mayWait(at))
        for (const Said& s : said_)
            if (!s.refusal.empty() && partOf(s.file, at))
                return &s;
    return nullptr;
}

std::set<std::string> Collector::sitesOf(int at) const {
    std::set<std::string> sites;
    for (int f = at, steps = 0; f > 0 && steps < 100; f = files_[f].loadedBy.file, ++steps) {
        for (const std::string& url : files_[f].urls)
            sites.insert(siteOf(hostOf(url)));
        if (files_[f].from >= 0)
            for (const std::string& url : files_[files_[f].from].urls)
                sites.insert(siteOf(hostOf(url)));
    }
    return sites;
}

const Collector::Failure* Collector::gate(int at) const {
    if (withheld_.empty() || !mayWait(at))
        return nullptr;
    const std::set<std::string> sites = sitesOf(at);
    for (const Failure& f : withheld_) {
        if (partOf(f.by.file, at) && sites.contains(siteOf(hostOf(f.url))))
            return &f;
    }
    return nullptr;
}

// by LeakD
const Collector::Posted* Collector::asked(int at) const {
    if (posted_.empty() || !mayWait(at))
        return nullptr;
    const std::set<std::string> sites = sitesOf(at);
    for (auto p = posted_.rbegin(); p != posted_.rend(); ++p)
        if (partOf(p->by.file, at) && sites.contains(siteOf(hostOf(p->url))))
            return &*p;
    return nullptr;
}

int Collector::mainScript() const {
    if (files_.empty())
        return -1;
    const int at = lastStage();
    return at > 0 && !files_[at].kicked && !gate(at) && !denial(at) && !asked(at) ? at : -1;
}

std::string Collector::readable(std::string message) const {
    for (size_t at = 0; !input_.empty() && (at = message.find(input_, at)) != std::string::npos; at += 6)
        message.replace(at, input_.size(), "script");
    return message;
}

bool Collector::refuse(const std::string& host, const std::string& url) {
    if (host.empty() || (hosts_.size() >= kMaxHosts && !hosts_.contains(host)))
        return false;
    Host& entry = hosts_[host];
    ++entry.count;
    const size_t before = entry.urls.size();
    addOnce(entry.urls, url, kMaxUrls);
    return entry.urls.size() > before;
}

std::vector<std::string> Collector::identityIn(const net::Request& request) const {
    std::string headers;
    for (const auto& [name, value] : request.headers)
        headers += value + "\n";
    std::vector<std::string> out;
    for (const auto& [text, where] : std::initializer_list<std::pair<const std::string*, const char*>>{
             {&request.url, " in the address"}, {&headers, " in the headers"}, {&request.body, " in the body"}})
        for (const secrets::Form& form : secrets::forms()) {
            const char* name = form.shown.starts_with("<hwid") ? "gethwid()" : form.shown.starts_with("<client id") ? "GetClientId()" : nullptr;
            if (name && text->find(form.bytes) != text->npos)
                addOnce(out, std::string(name) + where, 10);
        }
    return out;
}

// Discord: prostone_hel - leakd.fr
bool Collector::carry(const net::Request& request, int status, bool sent) {
    if (keys_.empty() || carried_.size() >= kMaxCarried)
        return false;
    std::vector<std::pair<std::string, const std::string*>> places{{"address", &request.url}, {"body", &request.body}};
    for (const auto& [name, value] : request.headers)
        places.emplace_back("header " + shownText(name, 60), &value);
    bool any = false;
    auto found = [&](const std::string& key, const std::string& how, const std::string& where) {
        const std::string url = shareable(request.url.substr(0, request.url.find('?')));
        for (Carried& c : carried_)
            if (c.key == key && c.where == where && c.method == request.method && c.url == url && c.sent == sent)
                return;
        carried_.push_back({key, how, where, request.method, url, sent, status});
        any = true;
    };
    for (const auto& [where, text] : places) {
        for (const secrets::Form& form : secrets::forms())
            if (text->find(form.bytes) != text->npos) {
                const size_t comma = form.shown.find(", ");
                if (form.shown.starts_with("<hwid") || form.shown.starts_with("<client id"))
                    continue;
                found(form.shown.substr(1, (comma == form.shown.npos ? form.shown.size() - 1 : comma) - 1),
                    comma == form.shown.npos ? "as it is" : form.shown.substr(comma + 2, form.shown.size() - comma - 3), where);
                break;
            }
        for (const Key& key : keys_) {
            if (key.value.size() < secrets::kShortest && findKey(*text, key.value) != std::string::npos)
                found(key.name, "as it is", where);
            namespace crypto = exec::system::crypto;
            for (auto [hash, name] : {std::pair{crypto::Hash::Sha256, "its SHA-256"}, {crypto::Hash::Sha512, "its SHA-512"}, {crypto::Hash::Sha1, "its SHA-1"}, {crypto::Hash::Md5, "its MD5"}})
                if (const std::string digest = text->size() >= 16 ? crypto::digest(hash, key.value) : std::string();
                    !digest.empty() && (text->find(crypto::hex(digest)) != text->npos || text->find(crypto::base64Encode(digest)) != text->npos))
                    found(key.name, name, where);
        }
    }
    return any;
}

bool Collector::hear(const net::Request& request, const net::Response& response, int file) {
    if (!response.ok || said_.size() >= kMaxSaid)
        return false;
    bool accepted, refused;
    Said said{request.method, request.url.substr(0, request.url.find('?')), messageOf(response.body, accepted, refused), {}, response.status, false, file};
    said.refusal = refusalIn(said.message);
    if (said.refusal.empty() && (refused || (response.status >= 400 && !said.message.empty())))
        said.refusal = "refused";
    said.accepted = accepted && said.refusal.empty();
    if (said.message.empty() && !said.accepted && said.refusal.empty())
        return false;
    for (const Said& s : said_)
        if (s.url == said.url && s.message == said.message && s.status == said.status)
            return false;
    said_.push_back(std::move(said));
    return true;
}

// by LeakD - leakd.fr
bool Collector::fail(std::vector<Failure>& list, const net::Request& request, int status, const std::string& error, Asker by) {
    for (Failure& f : list)
        if (f.url == request.url && f.method == request.method) {
            ++f.count;
            return false;
        }
    if (list.size() >= kMaxFailures)
        return false;
    list.push_back({request.method, request.url, error, status, 1, std::move(by), {}, {}, 0, {}});
    if (&list == &withheld_) {
        Failure& f = list.back();
        for (const auto& [name, value] : request.headers)
            f.headers.push_back(startOf(name + ": " + value, 500));
        f.body = startOf(request.body, kMaxBody);
        f.bodySize = request.body.size();
        f.identity = identityIn(request);
    }
    return true;
}

namespace {

bool isIn(const std::vector<std::string>& hosts, const std::string& host) { return std::find(hosts.begin(), hosts.end(), host) != hosts.end(); }

class Object {
public:
    explicit Object(std::string& out) : out_(out) { out_ += '{'; }
    ~Object() { out_ += '}'; }
    Object(const Object&) = delete;
    std::string& key(const char* name) {
        out_ += first_ ? "\"" : ", \"";
        first_ = false;
        out_ += name;
        return out_ += "\": ";
    }
    void field(const char* name, std::string_view text) { json::escapeString(key(name), utf8(text)); }
    void field(const char* name, const char* text) { field(name, std::string_view(text)); }
    void number(const char* name, long long n) { key(name) += std::to_string(n); }
    void flag(const char* name, bool on) { key(name) += on ? "true" : "false"; }
    void list(const char* name, const std::vector<std::string>& items) {
        key(name) += '[';
        for (size_t i = 0; i < items.size(); ++i) {
            if (i)
                out_ += ", ";
            json::escapeString(out_, utf8(items[i]));
        }
        out_ += ']';
    }
    void asker(const char* name, const Asker& by) {
        key(name);
        if (by.via.empty()) {
            out_ += "null";
            return;
        }
        Object o(out_);
        if (by.file >= 0)
            o.number("file", by.file);
        else
            o.key("file") += "null";
        o.number("line", by.line);
        o.field("via", by.via);
    }

// leakd.fr
private:
    std::string& out_;
    bool first_ = true;
};

bool replaceFile(const std::string& folder, const std::string& name, const std::string& contents) {
    const std::string path = folder + "/" + name, next = path + ".new";
    std::FILE* file = text::openFile(next, "wb");
    bool ok = file && std::fwrite(contents.data(), 1, contents.size(), file) == contents.size();
    ok = (file && std::fclose(file) == 0) && ok;
    std::error_code ec;
    if (ok)
        std::filesystem::rename(toPath(next), toPath(path), ec);
    return ok && !ec;
}

std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items)
        out += (out.empty() ? "" : ", ") + item;
    return out;
}

std::string times(int count) { return count == 1 ? std::string() : " " + std::to_string(count) + " times"; }

}

std::vector<std::string> Collector::unvisited() const {
    std::vector<std::string> out;
    for (const std::string& url : mentioned_)
        if (!requested_.contains(url))
            out.push_back(url);
    return out;
}

std::string Collector::indexJson() const {
    auto shown = [&](const std::string& text) { return shareable(text); };
    auto all = [&](std::vector<std::string> list) {
        for (std::string& text : list)
            text = shown(text);
        return list;
    };
    std::string out = "{\n\"state\": ";
    json::escapeString(out, state_);
    char seconds[32];
    std::snprintf(seconds, sizeof seconds, "%.2f", seconds_);
    out += ",\n\"ending\": ";
    json::escapeString(out, state_ == "done" ? ending() : state_);
    out += ",\n\"finished\": " + std::string(finished_ ? "true" : "false") + ",\n\"seconds\": " + seconds + ",\n\"main\": " + (mainScript() < 0 ? std::string("null") : std::to_string(mainScript())) + ",\n\"files\": [";
    for (size_t i = 0; i < files_.size(); ++i) {
        const File& f = files_[i];
        out += i ? ",\n  " : "\n  ";
        Object o(out);
        o.number("id", (long long)i);
        o.number("number", f.number);
        if (f.name.empty())
            o.key("file") += "null";
        else
            o.field("file", f.name);
        o.flag("code", f.code);
        o.field("origin", f.origin);
        if (!f.label.empty())
            o.field("label", shown(f.label));
        if (!f.urls.empty()) {
            o.field("url", shown(f.urls.front()));
            if (f.urls.size() > 1)
                o.list("alsoFrom", all({f.urls.begin() + 1, f.urls.end()}));
            o.number("status", f.status);
            o.number("downloads", f.downloads);
            o.asker("requestedBy", f.requestedBy);
        } else if (!f.requestedBy.via.empty()) {
            o.asker("requestedBy", f.requestedBy);
        }
        if (f.from >= 0)
            o.number("builtFrom", f.from);
        o.number("size", (long long)f.size);
        o.field("sha256", f.sha256);
        if (f.code) {
            o.asker("loadedBy", f.loadedBy);
            o.field("chunkName", shown(f.chunk));
            o.flag("compiled", f.compiled);
            o.flag("executed", f.runs > 0);
            o.number("loads", f.loads);
            o.number("runs", f.runs);
        }
        if (!f.error.empty())
            o.field("error", shown(f.error));
        if (!f.note.empty())
            o.field("note", f.note);
        if (f.holdsKey)
            o.flag("holdsKey", true);
    }
    auto requests = [&](const char* name, const std::vector<Failure>& list, bool reason) {
        out += "\n],\n\"" + std::string(name) + "\": [";
        for (size_t i = 0; i < list.size(); ++i) {
            const Failure& f = list[i];
            out += i ? ",\n  " : "\n  ";
            Object o(out);
            o.field("method", f.method);
            o.field("url", shown(f.url));
            if (reason) {
                o.number("status", f.status);
                o.field("error", shown(f.error));
            }
            o.number("count", f.count);
            o.asker("requestedBy", f.by);
            if (!reason) {
                o.list("headers", all(f.headers));
                o.field("body", shown(f.body));
                o.number("bodySize", (long long)f.bodySize);
                o.list("identity", f.identity);
            }
        }
    };
    requests("failed", failures_, true);
    requests("notSent", withheld_, false);
    out += "\n],\n\"posted\": [";
    for (size_t i = 0; i < posted_.size(); ++i) {
        const Posted& p = posted_[i];
        out += i ? ",\n  " : "\n  ";
        Object o(out);
        o.field("method", p.method);
        o.field("url", shown(p.url));
        o.number("status", p.status);
        o.field("error", shown(p.error));
        o.asker("requestedBy", p.by);
        o.list("headers", p.headers);
        o.field("body", p.body);
        o.number("bodySize", (long long)p.bodySize);
        o.list("identity", p.identity);
        o.field("answer", p.answer);
        o.number("answerSize", (long long)p.answerSize);
        if (p.file < 0)
            o.key("answerFile") += "null";
        else
            o.number("answerFile", p.file);
    }
    out += "\n],\n\"posting\": ";
    if (posting_.hosts.empty()) {
        out += "null";
    } else {
        Object o(out);
        o.list("hosts", posting_.hosts);
        o.flag("needsKey", posting_.needsKey);
        o.field("notice", posting_.notice);
    }
    out += ",\n\"waitsFor\": ";
    if (const Failure* f = files_.empty() ? nullptr : gate(lastStage())) {
        Object o(out);
        o.number("file", lastStage());
        o.field("method", f->method);
        o.field("url", shown(f->url));
        o.flag("needsKey", posting_.needsKey && f->method == "POST" && isIn(posting_.hosts, hostOf(f->url)));
    } else {
        out += "null";
    }
    auto items = [&](const char* name, size_t n, auto&& write) {
        out += ",\n\"" + std::string(name) + "\": [";
        for (size_t i = 0; i < n; ++i) {
            out += i ? ",\n  " : "\n  ";
            Object o(out);
            write(o, i);
        }
        out += "\n]";
    };
    items("keys", keys_.size(), [&](Object& o, size_t i) {
        o.field("name", keys_[i].name);
        o.field("given", keys_[i].given);
        o.number("length", (long long)keys_[i].value.size());
        o.flag("hidden", keys_[i].value.size() >= secrets::kShortest);
    });
    items("carriedKey", carried_.size(), [&](Object& o, size_t i) {
        const Carried& c = carried_[i];
        o.field("key", c.key);
        o.field("as", c.how);
        o.field("where", c.where);
        o.field("method", c.method);
        o.field("url", c.url);
        o.flag("sent", c.sent);
        o.number("status", c.status);
    });
    items("answers", said_.size(), [&](Object& o, size_t i) {
        const Said& s = said_[i];
        o.field("method", s.method);
        o.field("url", shown(s.url));
        o.number("status", s.status);
        o.field("message", shown(s.message));
        o.flag("accepted", s.accepted);
        o.field("refusal", s.refusal);
    });
    items("warnings", warnings_.size(), [&](Object& o, size_t i) {
        o.number("file", warnings_[i].first);
        o.field("message", shown(warnings_[i].second));
    });
    out += ",\n\"kicks\": [";
    for (size_t i = 0; i < kicks_.size(); ++i) {
        out += i ? ",\n  " : "\n  ";
        Object o(out);
        if (kicks_[i].first < 0)
            o.key("file") += "null";
        else
            o.number("file", kicks_[i].first);
        o.field("message", shown(kicks_[i].second));
    }
    out += "\n],\n\"notFetched\": [";
    size_t n = 0;
    for (const auto& [host, entry] : hosts_) {
        out += n++ ? ",\n  " : "\n  ";
        Object o(out);
        o.field("host", host);
        o.number("count", entry.count);
        o.list("urls", all(entry.urls));
    }
    out += "\n],\n";
    std::string rest;
    {
        Object o(rest);
        o.list("notRequested", all(unvisited()));
        o.list("contacted", {contacted_.begin(), contacted_.end()});
        o.number("omitted", (long long)omitted_);
    }
    return out + rest.substr(1) + "\n";
}

// by Prostone
std::string Collector::tag(int file) const {
    return (files_[file].data ? "data/" : "") + number(size_t(files_[file].number));
}

std::string Collector::place(const Asker& by) const {
    if (by.via.empty())
        return "you";
    return by.file < 0 ? "unknown" : tag(by.file) + ", line " + std::to_string(by.line);
}

std::string Collector::indexText() const {
    struct Row {
        std::string name, size, result, by;
    };
    std::vector<const File*> order;
    for (const File& f : files_)
        order.push_back(&f);
    std::stable_sort(order.begin(), order.end(), [](const File* a, const File* b) {
        return a->data != b->data ? !a->data : a->number < b->number;
    });
    std::vector<Row> rows;
    size_t ran = 0, codes = 0;
    for (const File* f : order) {
        Row row;
        row.name = f->name.empty() ? tag(int(f - files_.data())) + " not kept: " + f->note : f->name;
        if (row.name.size() > 72)
            row.name = row.name.substr(0, 44) + "..." + row.name.substr(row.name.size() - 25);
        row.size = sizeText(f->size);
        ran += f->runs > 0;
        codes += f->code;
        if (!f->code)
            row.result = f->origin == "queue" ? "queued, not run" : "not run";
        else if (!f->compiled)
            row.result = f->note.empty() ? "does not compile" : f->note;
        else
            row.result = f->runs ? "ran" + times(f->runs) + (f->error.empty() ? "" : ", error") : "loaded, not run";
        row.by = place(f->code ? f->loadedBy : f->requestedBy);
        rows.push_back(std::move(row));
    }
    size_t name = 4, size = 4, result = 6;
    for (const Row& r : rows) {
        name = std::max(name, r.name.size());
        size = std::max(size, r.size.size());
        result = std::max(result, r.result.size());
    }
    auto pad = [](std::string s, size_t width, bool right = false) {
        s.insert(right ? 0 : s.size(), width > s.size() ? width - s.size() : 0, ' ');
        return s;
    };
    char seconds[32];
    std::snprintf(seconds, sizeof seconds, "%.1f s", seconds_);
    std::string out = std::to_string(ran) + (ran == 1 ? " file ran" : " files ran");
    if (codes > ran)
        out += ", " + std::to_string(codes - ran) + " loaded only";
    if (rows.size() > codes)
        out += ", " + std::to_string(rows.size() - codes) + " not run";
    out += " (" + (state_ == "done" ? ending() : state_) + ", " + seconds + ")\n\n";
    out += pad("File", name) + "  " + pad("Size", size, true) + "  " + pad("Result", result) + "  Loaded by\n";
    for (const Row& r : rows)
        out += pad(r.name, name) + "  " + pad(r.size, size, true) + "  " + pad(r.result, result) + "  " + r.by + "\n";

// made by Prostone - leakd.fr
    if (int main = mainScript(); main >= 0) {
        const File& f = files_[main];
        out += "\nMain script: " + (f.name.empty() ? tag(main) + ", not kept" : f.name) + " (" + sizeText(f.size) + ", SHA-256 " + f.sha256 + ")\n";
    } else if (const Failure* f = files_.empty() ? nullptr : gate(lastStage())) {
        const std::string host = hostOf(f->url);
        out += "\nMain script: not reached. " + tag(lastStage()) + " asks its server with " + f->method + " first (" + shareable(shownUrl(f->url, 200)) + "), ";
        if (posting_.needsKey && f->method == "POST" && isIn(posting_.hosts, host))
            out += "which was not sent: this link needs a key. Give it with --key KEY, or in the snippet (--no-key when the link needs none)\n";
        else
            out += std::string(isIn(posting_.hosts, host) ? "and a POST leaves over https only" : "and only GET and HEAD leave this computer") + ". What it would have sent is in index.json, notSent" +
                   (f->identity.empty() ? "" : " (with " + joined(f->identity) + ")") +
                   (f->method == "POST" && !isIn(posting_.hosts, host) && !net::takesMessages(host) ? ". With your own key, --allow-post " + shownUrl(host) + " sends it: see rbxenv fetch --help" : "") + "\n";
    } else if (const Said* s = files_.empty() ? nullptr : denial(lastStage())) {
        out += "\nMain script: not given. The server refused" + (s->refusal == "refused" ? std::string() : " (" + s->refusal + ")") + "\n";
    } else if (const Posted* p = files_.empty() ? nullptr : asked(lastStage())) {
        out += "\nMain script: not reached, unless it is " + tag(lastStage()) + ": it asked its server with POST (" + shareable(shownUrl(p->url, 200)) + ", " +
               (p->status ? std::to_string(p->status) : shownText(p->error, 100)) + ") and loaded nothing from the answer\n";
    }

    if (!posting_.hosts.empty()) {
        std::string list;
        for (size_t i = 0; i < posted_.size(); ++i) {
            const Posted& p = posted_[i];
            auto same = [&](const Posted& q) { return q.url == p.url && q.status == p.status && q.error == p.error; };
            if (std::any_of(posted_.begin(), posted_.begin() + std::ptrdiff_t(i), same))
                continue;
            list += "  sent: " + shownText(p.method, 20) + " " + shownUrl(p.url, 200) + ", " + (p.status ? std::to_string(p.status) : shownText(p.error, 200)) +
                    times(int(std::count_if(posted_.begin(), posted_.end(), same))) + " (" + place(p.by) + ")\n";
        }
        std::map<std::string, std::vector<std::string>> got;
        for (const Posted& p : posted_)
            for (const std::string& item : p.identity)
                addOnce(got[hostOf(p.url)], item, 10);
        for (const auto& [host, items] : got)
            list += "  " + shownUrl(host) + " got " + joined(items) + "\n";
        out += "\n" + posting_.notice + "\n" + shareable(list);
        if (!posting_.needsKey)
            out += posted_.empty() ? "  none was sent\n" : "  what each sent and got is in index.json, posted\n";
    }

    std::string keys;
    for (const Key& key : keys_) {
        keys += "key: " + key.name + ", " + (key.given == "argument" ? "given to the chunk" : key.given == "address" ? "written in the address" : "set as a global") + " (" +
                std::to_string(key.value.size()) + " characters" + (key.value.size() < secrets::kShortest ? ", too short to be hidden in the log" : "") + ")\n";
    }
    for (const Carried& c : carried_)
        keys += "  " + c.key + " " + (c.sent ? "went" : "would have gone") + " to " + c.method + " " + shownUrl(c.url, 160) + ", " +
                (c.where == "address" ? "in the address" : c.where == "body" ? "in the body" : "in the " + c.where) + (c.how == "as it is" ? "" : " (" + c.how + ")") + "\n";
    if (!keys_.empty() && carried_.empty())
        keys += "  not seen in any request, as it is, encoded or hashed (a loader can send it scrambled)\n";
    if (!keys.empty())
        out += "\n" + shareable(keys);

// LeakD Env Logger
    std::string errors;
    for (const Said& s : said_)
        errors += "answer of " + shownUrl(s.url, 160) + ": " + (s.message.empty() ? std::to_string(s.status) : s.message) +
                  (s.accepted ? " (accepted)" : s.refusal.empty() ? "" : s.refusal == "refused" ? " (refused)" : " (refused: " + s.refusal + ")") + "\n";
    for (const auto& [file, message] : kicks_) {
        const std::string why = refusalIn(message);
        errors += "the player was kicked by " + (file < 0 ? std::string("the script") : tag(file)) + (message.empty() ? "" : ": " + message) + (why.empty() ? "" : " (refused: " + why + ")") + "\n";
    }
    for (const auto& [file, message] : warnings_)
        errors += "warning of " + tag(file) + ": " + message + "\n";
    for (const File* f : order)
        if (f->holdsKey)
            errors += (keys_.empty() ? "your --hwid or --client-id is written in " : "your key is written in ") + tag(int(f - files_.data())) + ": do not share that file\n";
    for (const File* f : order)
        if (!f->error.empty())
            errors += "error in " + tag(int(f - files_.data())) + ": " + shownText(f->error, 300) + "\n";
    for (const Failure& f : failures_)
        errors += "failed: " + (f.method == "GET" ? "" : f.method + " ") + shownUrl(f.url, 200) + ", " +
                  (f.status ? std::to_string(f.status) + " " : "") + shownText(f.error, 200) + times(f.count) + " (" + place(f.by) + ")\n";
    for (const Failure& f : withheld_)
        errors += "not sent: " + shownText(f.method, 20) + " " + shownUrl(f.url, 200) + times(f.count) + " (" + place(f.by) +
                  "). Only GET and HEAD leave this computer\n";
    for (const auto& [host, entry] : hosts_)
        errors += "not fetched: " + shownUrl(host) + ", add --allow-host " + shownUrl(host) + " (" + std::to_string(entry.count) +
                  (entry.count == 1 ? " request, " : " requests, ") + shownUrl(entry.urls.front(), 120) + ")\n";
    if (omitted_)
        errors += "not kept: " + std::to_string(omitted_) + " more files, past the limits (--max-files, --max-mb)\n";
    if (size_t others = unvisited().size())
        errors += "also written in this code and not requested: " + std::to_string(others) +
                  (others == 1 ? " address" : " addresses") + ", listed in index.json\n";
    if (!errors.empty())
        out += "\n" + shareable(errors);
    if (!contacted_.empty()) {
        std::string hosts;
        for (const std::string& host : contacted_)
            hosts += (hosts.empty() ? "" : ", ") + shownUrl(host);
        out += "\nContacted: " + hosts + ". These servers saw " + seen_ + "\n";
    }
    return out;
}

void Collector::save() {
    if (saves_ < kOnTheSpot) {
        ++saves_;
        writeIndex(nullptr);
        return;
    }
    unsaved_ = true;
    try {
        if (!writer_.joinable())
            writer_ = std::thread([this] { writeOn(); });
    } catch (const std::system_error&) {
    }
    changed_.notify_all();
}

// by LeakD
bool Collector::writeIndex(std::unique_lock<std::timed_mutex>* lock) {
    const bool last = finished_;
    const auto began = std::chrono::steady_clock::now();
    seconds_ = std::chrono::duration<double>(began - started_).count();
    std::string json = indexJson(), table = indexText();
    if (last)
        report_ = table;
    std::unique_lock files(writing_, std::chrono::seconds(2));
    if (!files.owns_lock())
        return false;
    made_ = std::chrono::steady_clock::now() - began;
    if (lock)
        lock->unlock();
    for (const auto& [name, contents] : {std::pair{"index.json", &json}, std::pair{"index.txt", &table}})
        for (int attempt = 0; !replaceFile(folder_, name, *contents) && last && attempt < 20; ++attempt)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    return true;
}

void Collector::writeOn() {
    constexpr int kRest = 4;
    std::unique_lock lock(mutex_);
    for (;;) {
        changed_.wait(lock, [this] { return unsaved_ || closing_; });
        if (closing_ || finished_)
            return;
        unsaved_ = false;
        try {
            writeIndex(&lock);
        } catch (const std::exception&) {
        }
        if (!lock.owns_lock())
            lock.lock();
        changed_.wait_for(lock, made_ * kRest, [this] { return closing_ || finished_; });
    }
}

bool Collector::finish(const std::string& why) {
    std::unique_lock lock(mutex_, std::chrono::seconds(2));
    if (!lock.owns_lock())
        return false;
    if (finished_)
        return true;
    finished_ = true;
    state_ = why;
    changed_.notify_all();
    return writeIndex(&lock);
}

// Discord: prostone_hel - leakd.fr
}
