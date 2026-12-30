// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/assets.h"
#include "engine/services/account.h"

#include "core/text.h"
#include "engine/observer.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace rbx::assets {
namespace {

using namespace services;

constexpr double kLoadTime = 0.1;
constexpr size_t kMaxAsset = size_t(64) << 20;
constexpr size_t kMaxHeld = size_t(128) << 20;
constexpr size_t kMaxRegistered = size_t(64) << 20;
constexpr const char* kActive = "active://";

struct Store {
    std::map<std::string, std::shared_ptr<const std::string>> registered;
    size_t registeredBytes = 0;
    std::map<std::string, Contents> held;
    size_t heldBytes = 0;
    std::map<std::string, InstanceRef> animations;
    std::vector<InstanceRef> active;
    std::map<std::string, const char*> statuses;
    std::set<std::string> told;
};

Store& storeOf(Env& env) {
    if (!env.assets)
        env.assets = std::make_shared<Store>();
    return *static_cast<Store*>(env.assets.get());
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return out;
}

// by LeakD - leakd.fr
std::shared_ptr<const std::string> readFile(const std::string& path) {
    std::FILE* file = text::openFile(path, "rb");
    if (!file)
        return nullptr;
    auto out = std::make_shared<std::string>();
    char part[1 << 16];
    size_t n;
    while (out->size() <= kMaxAsset && (n = std::fread(part, 1, sizeof part, file)) > 0)
        out->append(part, n);
    bool ok = !std::ferror(file) && out->size() <= kMaxAsset;
    std::fclose(file);
    return ok ? out : nullptr;
}

std::string shown(const std::string& address) { return address.substr(0, 200); }

void note(lua_State* L, const char* via, const std::string& address, const std::string& answer, bool madeUp) {
    Env& env = envOf(L);
    if (!env.log.enabled || threadInfo(L).internal)
        return;
    log::Event e;
    e.kind = log::Kind::Http;
    e.seq = env.nextSeq++;
    e.target = via;
    e.message = "GET";
    e.args.push_back(log::captureString(address.data(), address.size()));
    log::Value said;
    said.type = log::Value::Type::Userdata;
    said.text = answer;
    e.results.push_back(std::move(said));
    std::string_view source = madeUp ? "simulated" : "supplied";
    e.results.push_back(log::captureString(source.data(), source.size()));
    logEvent(L, std::move(e));
}

std::string remedy(const std::string& address) {
    if (std::optional<int64_t> id = idOf(address)) {
        std::string number = std::to_string(*id);
        return "asset " + number + " is not supplied: use --asset " + number + "=FILE, or --assets FOLDER with " + number +
               ".rbxm in it";
    }
    if (address.starts_with("http://") || address.starts_with("https://"))
        return "not supplied: use --http-mock URL FILE, or --allow-host";
    return "not an asset the environment has";
}

// leakd.fr
bool namesAsset(const std::string& address) {
    return idOf(address) || address.starts_with("http://") || address.starts_with("https://");
}

std::string checkAddress(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        missingArgument(L, idx - 1);
    return lua_isstring(L, idx) ? checkString(L, idx) : std::string();
}

size_t activeIndex(const std::string& address) {
    size_t index = 0;
    std::string_view digits = std::string_view(address).substr(std::string_view(kActive).size());
    auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), index);
    return digits.empty() || error != std::errc() || end != digits.data() + digits.size() ? SIZE_MAX : index;
}

[[noreturn]] void unknownActive(lua_State* L, const std::string& address) {
    raiseError(L, "Unknown 'active' animation: '" + shown(address) + "'");
}

model::Limits limitsFor(const Env& env) {
    model::Limits limits;
    size_t used = env.memoryUsed + env.engineBytes;
    limits.memory = std::min(limits.memory, env.memoryLimit > used ? (env.memoryLimit - used) / 2 : 0);
    limits.file = kMaxAsset;
    return limits;
}

std::vector<InstanceRef> parse(lua_State* L, const std::string& bytes, std::string& error) {
    model::Document document;
    if (!model::read(bytes, limitsFor(envOf(L)), document, error))
        return {};
    return load(L, document);
}

std::string summary(const std::vector<InstanceRef>& objects) {
    std::string out;
    for (size_t i = 0; i < objects.size() && i < 5; ++i)
        out += (i ? ", " : "") + std::string(objects[i]->cls->name) + " \"" + objects[i]->name.substr(0, 60) + "\"";
    return out + (objects.size() > 5 ? ", ..." : "");
}

void showScripts(lua_State* L, CodeObserver& observer, const char* via, const std::string& address,
    const std::vector<InstanceRef>& objects) {
    for (const InstanceRef& root : objects) {
        std::vector<InstanceRef> all{root};
        root->collectDescendants(all);
        for (const InstanceRef& inst : all) {
            if (!inst->isA("LuaSourceContainer"))
                continue;
            Variant source = getProperty(*inst, "Source");
            if (const std::string* code = std::get_if<std::string>(&source); code && !code->empty())
                observer.given(L, via, shown(address) + " " + inst->fullName(), *code);
        }
    }
}

// by Prostone
}

std::optional<int64_t> idOf(std::string_view address) {
    std::string s = lower(address);
    size_t at;
    if (s.starts_with("rbxassetid://")) {
        at = 13;
    } else if (s.starts_with("http://") || s.starts_with("https://")) {
        size_t host = s.find("://") + 3;
        size_t path = std::min(s.find('/', host), s.size());
        std::string_view name = std::string_view(s).substr(host, path - host);
        if (name != "roblox.com" && !name.ends_with(".roblox.com"))
            return std::nullopt;
        size_t query = s.find('?', path);
        if (query == std::string::npos || s.substr(path, query - path).find("asset") == std::string::npos)
            return std::nullopt;
        at = s.find("?id=", query);
        if (at == std::string::npos)
            at = s.find("&id=", query);
        if (at == std::string::npos)
            return std::nullopt;
        at += 4;
    } else {
        return std::nullopt;
    }
    int64_t id = 0;
    size_t digits = 0;
    for (; at < s.size() && s[at] >= '0' && s[at] <= '9'; ++at, ++digits) {
        if (digits == 18)
            return std::nullopt;
        id = id * 10 + (s[at] - '0');
    }
    bool ends = at == s.size() || s[at] == '&';
    return digits && ends && id > 0 ? std::optional(id) : std::nullopt;
}

void registerContents(lua_State* L, const std::string& address, const std::string& bytes) {
    Store& store = storeOf(envOf(L));
    if (auto it = store.registered.find(address); it != store.registered.end()) {
        if (*it->second == bytes)
            return;
        store.registeredBytes -= it->second->size();
        store.registered.erase(it);
    }
    if (bytes.size() > kMaxRegistered)
        return;
    if (store.registeredBytes + bytes.size() > kMaxRegistered || store.registered.size() >= 10'000) {
        store.registered.clear();
        store.registeredBytes = 0;
    }
    store.registeredBytes += bytes.size();
    store.registered[address] = std::make_shared<const std::string>(bytes);
    store.animations.erase(address);
}

// made by Prostone - leakd.fr
Contents contentsOf(lua_State* L, const std::string& address) {
    Env& env = envOf(L);
    Store& store = storeOf(env);
    if (auto it = store.registered.find(address); it != store.registered.end())
        return {it->second, "made by the script"};
    std::optional<int64_t> id = idOf(address);
    const std::string key = id ? "rbxassetid://" + std::to_string(*id) : address;
    if (auto it = store.held.find(key); it != store.held.end())
        return it->second;
    Contents out;
    if (id) {
        if (auto it = env.config.assets.find(*id); it != env.config.assets.end()) {
            out.bytes = readFile(it->second);
            out.origin = out.bytes ? it->second : "cannot read " + it->second;
        }
    }
    if (!out.bytes && out.origin.empty() && env.download && (id || address.starts_with("http"))) {
        std::string body;
        const std::string url = id ? "https://assetdelivery.roblox.com/v1/asset/?id=" + std::to_string(*id) : address;
        if (env.download(L, url, body, out.origin) && body.size() <= kMaxAsset)
            out.bytes = std::make_shared<const std::string>(std::move(body)), out.downloaded = true;
    }
    if (out.bytes || !out.origin.empty()) {
        size_t size = key.size() + (out.bytes ? out.bytes->size() : 0);
        if (store.heldBytes + size > kMaxHeld) {
            store.held.clear();
            store.heldBytes = 0;
        }
        store.heldBytes += size;
        store.held[key] = out;
    }
    return out;
}

void tellStandIn(lua_State* L, const std::string& via, const std::string& address, const std::string& what, const char* file) {
    std::set<std::string>& told = storeOf(envOf(L)).told;
    if (told.size() > 10'000 || !told.insert(what + " " + shown(address)).second)
        return;
    const Contents contents = contentsOf(L, address);
    note(L, via.c_str(), shown(address), what + " (" + (contents.bytes ? "its file is of a kind not read yet" : !contents.origin.empty() ? contents.origin
         : std::string("not supplied: use --asset ID=FILE") + file) + ")", true);
}

bool begin(lua_State* L, const std::string& address) {
    const Env& env = envOf(L);
    const Store& store = storeOf(envOf(L));
    const std::optional<int64_t> id = idOf(address);
    return id && env.beginDownload && !store.registered.contains(address) && !store.held.contains("rbxassetid://" + std::to_string(*id)) && !env.config.assets.contains(*id) &&
           env.beginDownload(L, *id, false);
}

// LeakD Env Logger
std::vector<InstanceRef> objectsOf(lua_State* L, const std::string& address, const char* via) {
    Env& env = envOf(L);
    Contents contents = contentsOf(L, address);
    if (contents.bytes) {
        std::string error;
        std::vector<InstanceRef> objects = parse(L, *contents.bytes, error);
        size_t roots = objects.size();
        objects.resize(std::min<size_t>(roots, 1));
        if (env.observer)
            showScripts(L, *env.observer, via, address, objects);
        note(L, via, address,
            !error.empty() ? contents.origin + ": " + error
                           : std::to_string(objects.size()) + " from " + contents.origin + ": " + summary(objects) +
                                 (roots > 1 ? ", the first of its " + std::to_string(roots) + " roots" : ""), false);
        return objects;
    }
    std::string why = contents.origin.empty() ? remedy(address) : contents.origin;
    bool invented = mayExist(env, address);
    note(L, via, address, (invented ? "a stand-in Model (" : "nothing (") + why + ")", namesAsset(address));
    if (!invented)
        return {};
    return {standIn(env, shown(address))};
}

bool mayExist(const Env& env, const std::string& address) { return env.config.assetStandIns && namesAsset(address); }

InstanceRef animationOf(lua_State* L, const std::string& address) {
    Store& store = storeOf(envOf(L));
    if (address.starts_with(kActive)) {
        size_t index = activeIndex(address);
        return index < store.active.size() ? store.active[index] : nullptr;
    }
    std::optional<int64_t> id = idOf(address);
    const std::string key = id ? "rbxassetid://" + std::to_string(*id) : address;
    if (auto it = store.animations.find(key); it != store.animations.end())
        return it->second;
    InstanceRef found;
    if (Contents contents = contentsOf(L, address); contents.bytes) {
        std::string error;
        for (const InstanceRef& root : parse(L, *contents.bytes, error)) {
            std::vector<InstanceRef> all{root};
            root->collectDescendants(all);
            for (const InstanceRef& inst : all)
                if (!found && inst->isA("AnimationClip"))
                    found = inst;
        }
    }
    if (found) {
        setParent(nullptr, found, nullptr);
        if (store.animations.size() >= 1000)
            store.animations.clear();
        store.animations[key] = found;
    }
    return found;
}

// by LeakD
void checkAnimationId(lua_State* L, const std::string& address) {
    const std::string s = lower(address.substr(0, 32));
    const char* problem = nullptr;
    if (s.empty()) {
        problem = "null id";
    } else if (s.starts_with("rbxassetid://")) {
        if (s.size() == 13 || s[13] < '0' || s[13] > '9')
            problem = " assetid does not start with a number";
    } else if (s.starts_with(kActive)) {
        if (!animationOf(L, address))
            unknownActive(L, address);
    } else if (!s.starts_with("rbxasset://") && !s.starts_with("rbxthumb://") && !s.starts_with("http://") && !s.starts_with("https://")) {
        problem = "unknown AssetId protocol";
    }
    if (problem)
        raiseError(L, std::string("Invalid animation id '<error: ") + problem + ">': ");
}

std::vector<std::pair<double, InstanceRef>> keyframesOf(const Instance& animation) {
    std::vector<std::pair<double, InstanceRef>> out;
    for (const InstanceRef& child : animation.children)
        if (child->isA("Keyframe"))
            out.emplace_back(number(*child, "Time"), child);
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

namespace {

std::string whyNone(lua_State* L, const std::string& address) {
    const Contents contents = contentsOf(L, address);
    return contents.origin.empty() ? remedy(address) : contents.origin;
}

constexpr int kLoading = -1;
bool loaded = false;

template <lua_CFunction Method>
int again(lua_State* L) {
    struct Second {
        Second() { loaded = true; }
        ~Second() { loaded = false; }
    } second;
    return Method(L);
}

// Discord: prostone_hel - leakd.fr
int getObjects(lua_State* L) {
    const std::string address = checkAddress(L, 2);
    if (!loaded && begin(L, address))
        return yieldWith(L, kLoadTime, kLoading);
    pushInstances(L, objectsOf(L, address, "GetObjects"));
    return loaded ? 1 : yieldWith(L, kLoadTime, 1);
}

int finishObjects(lua_State* L, int status) {
    const int n = finishYield(L, status);
    return n == kLoading ? again<getObjects>(L) : n;
}

int loadLocalAsset(lua_State* L) {
    std::vector<InstanceRef> objects = objectsOf(L, checkAddress(L, 2), "InsertService:LoadLocalAsset");
    pushInstance(L, objects.empty() ? nullptr : objects.front());
    return 1;
}

int loadAsset(lua_State* L) {
    checkNumber(L, 2, "int64");
    raiseError(L, "InsertService cannot be used to load assets from the client");
}

template <lua_CFunction Method>
int finishAnimation(lua_State* L, int status) {
    int n = finishYield(L, status);
    if (n == kLoading)
        n = again<Method>(L);
    if (n == 0)
        raiseError(L, "Animation failed to load, assetId: %s");
    return 1;
}

int getAnimation(lua_State* L, const char* via, const char* className) {
    if (!lua_isnoneornil(L, 2) && lua_type(L, 2) != LUA_TSTRING)
        castError(L, 2, "ContentId");
    std::string address = checkString(L, 2);
    checkAnimationId(L, address);
    const bool active = address.starts_with(kActive);
    if (active && std::string_view(className) == "KeyframeSequence")
        unknownActive(L, address);
    if (!active && !loaded && begin(L, address))
        return yieldWith(L, kLoadTime, kLoading);
    InstanceRef animation = animationOf(L, address);
    if (active) {
        pushInstance(L, animation);
        return 1;
    }
    if (animation && animation->isA(className)) {
        note(L, via, address, summary({animation}) + " from " + contentsOf(L, address).origin, false);
        animation = cloneTree(L, animation);
    } else if (contentsOf(L, address).bytes || !mayExist(envOf(L), address)) {
        note(L, via, address, "nothing (" + (contentsOf(L, address).bytes ? "no animation in the file" : whyNone(L, address)) + ")",
            namesAsset(address));
        return loaded ? 0 : yieldWith(L, kLoadTime, 0);
    } else {
        note(L, via, address, "an empty KeyframeSequence (" + whyNone(L, address) + ")", true);
        animation = make(envOf(L), nullptr, "KeyframeSequence");
    }
    pushInstance(L, animation);
    return loaded ? 1 : yieldWith(L, kLoadTime, 1);
}

// by LeakD - leakd.fr
int getKeyframeSequence(lua_State* L) { return getAnimation(L, "KeyframeSequenceProvider:GetKeyframeSequenceAsync", "KeyframeSequence"); }
int getAnimationClip(lua_State* L) { return getAnimation(L, "AnimationClipProvider:GetAnimationClipAsync", "AnimationClip"); }

template <lua_CFunction Get>
int animationById(lua_State* L) {
    const double id = checkNumber(L, 2, "int64");
    const std::string address = "rbxassetid://" + std::to_string(std::isfinite(id) ? int64_t(std::clamp(id, -9e18, 9e18)) : 0);
    lua_pushlstring(L, address.data(), address.size());
    lua_replace(L, 2);
    return Get(L);
}

int animationsOf(lua_State* L) {
    lua_newtable(L);
    lua_newtable(L);
    lua_rawseti(L, -2, 1);
    pushPages(L, "InventoryPages");
    return yieldWith(L, kLoadTime, 1);
}

template <const char* Text>
int refuseAnimation(lua_State* L) {
    checkObject(L, 2);
    raiseError(L, Text);
}
constexpr char kRegisterSequence[] = "Usage error: RegisterKeyframeSequence can only be called in Studio.";
constexpr char kRegisterActiveSequence[] = "Usage error: RegisterActiveKeyframeSequence can only be used in Solo mode.";
constexpr char kRegisterClip[] = "Usage error: RegisterAnimationClip can only be called in Studio.";

int registerActiveClip(lua_State* L) {
    InstanceRef clip = checkObject(L, 2);
    if (!clip->isA("AnimationClip"))
        raiseError(L, "Argument must be an 'AnimationClip' object");
    std::vector<InstanceRef>& active = storeOf(envOf(L)).active;
    if (active.size() >= 100'000)
        raiseError(L, "not enough memory");
    std::string address = kActive + std::to_string(active.size());
    active.push_back(clip);
    lua_pushlstring(L, address.data(), address.size());
    return 1;
}

struct Load {
    std::string address;
    bool animation = false;
    bool found = false;
    double seconds = 0.03;
};

// leakd.fr
void addLoads(const Instance& inst, std::vector<Load>& out) {
    for (const auto& [name, value] : inst.properties) {
        const api::Member* member = inst.cls->findMember(name);
        const std::string* address = std::get_if<std::string>(&value);
        if (member && address && !address->empty() && std::string_view(member->type.name) == "ContentId" && name != "HoverImage")
            out.push_back({*address, inst.isA("Animation")});
    }
}

bool isAssetId(const std::string& address) { return idOf(address) || lower(address.substr(0, 13)) == "rbxassetid://"; }

bool leftForLater(const Env& env, const std::string& address) { return !env.config.assetKey.empty() && env.config.assetStandIns && idOf(address); }

void finish(lua_State* L, Load& load) {
    const std::string& address = load.address;
    std::shared_ptr<const std::string> bytes = leftForLater(envOf(L), address) ? nullptr : contentsOf(L, address).bytes;
    load.found = bytes || mayExist(envOf(L), address) || address.starts_with("rbxthumb://") ||
                 (address.starts_with("rbxasset://") && address.find('/', 11) != std::string::npos);
    if (!load.found && isAssetId(address))
        load.seconds = 0.32;
    else if (load.animation)
        load.seconds = 0.02;
    else if (bytes && bytes->starts_with("<roblox"))
        load.seconds = 0.05;
}

std::string_view statusOf(Env& env, const std::string& address) {
    const std::map<std::string, const char*>& statuses = storeOf(env).statuses;
    const auto it = statuses.find(address);
    return it != statuses.end() ? it->second : address.starts_with("rbxasset://") ? "None" : "Failure";
}

std::string statusSignal(const std::string& address) {
    size_t digits = address.size();
    while (digits > 0 && address[digits - 1] >= '0' && address[digits - 1] <= '9')
        --digits;
    return (digits < address.size() ? address.substr(digits) : address).substr(0, 256) + "AssetFetchStatusChanged";
}

void rememberStatus(lua_State* L, const Load& load) {
    std::map<std::string, const char*>& statuses = storeOf(envOf(L)).statuses;
    if (statuses.size() > 200'000)
        statuses.clear();
    if (load.address.size() > 4096)
        return;
    const std::string before(statusOf(envOf(L), load.address));
    const char* status = load.found ? "Success" : isAssetId(load.address) ? "Loading" : "Failure";
    statuses[load.address] = status;
    if (before != status)
        fire(L, getService(envOf(L), "ContentProvider"), statusSignal(load.address).c_str(), {enumValue("AssetFetchStatus", status)});
}

// by Prostone
int fetchStatusSignal(lua_State* L) {
    pushSignal(L, instanceSignal(self(L), statusSignal(checkString(L, 2))));
    return 1;
}

int preloadAsync(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    if (!lua_isnoneornil(L, 3) && !lua_isfunction(L, 3))
        castError(L, 3, "Function");
    Env& env = envOf(L);
    std::vector<Load> loads;
    constexpr size_t kMostLoads = 200'000, kMostText = 64 << 20;
    const int count = int(std::min<size_t>(lua_objlen(L, 2), kMostLoads));
    size_t held = 0;
    std::set<const Instance*> seen;
    for (int i = 1; i <= count && loads.size() < kMostLoads && held < kMostText; ++i) {
        lua_rawgeti(L, 2, i);
        if (InstanceRef inst = toInstance(L, -1)) {
            std::vector<InstanceRef> all;
            if (!seen.count(inst.get())) {
                all.push_back(inst);
                inst->collectDescendants(all);
            }
            for (const InstanceRef& each : all)
                if (seen.insert(each.get()).second)
                    addLoads(*each, loads);
        } else if (lua_type(L, -1) != LUA_TSTRING) {
            castError(L, lua_gettop(L), "ContentId");
        } else {
            size_t length = 0;
            const char* text = lua_tolstring(L, -1, &length);
            if (length)
                held += loads.emplace_back(Load{std::string(text, std::min<size_t>(length, 4096))}).address.size();
        }
        lua_pop(L, 1);
    }
    if (loads.empty())
        return 0;
    std::vector<int64_t> missing;
    for (Load& load : loads) {
        finish(L, load);
        rememberStatus(L, load);
        if (leftForLater(env, load.address) && env.beginDownload && !storeOf(env).registered.contains(load.address) && !env.config.assets.contains(*idOf(load.address)))
            env.beginDownload(L, *idOf(load.address), true);
        if (std::optional<int64_t> id = idOf(load.address); id && !leftForLater(env, load.address) && !contentsOf(L, load.address).bytes && missing.size() < 1000 &&
                                                            std::find(missing.begin(), missing.end(), *id) == missing.end())
            missing.push_back(*id);
    }
    const uint32_t callback = lua_isfunction(L, 3) ? env.nextCallbackId++ : 0;
    if (callback)
        logConnection(L, callback, std::min(lua_gettop(L), 3));
    if (!missing.empty()) {
        std::string list;
        for (size_t i = 0; i < missing.size() && i < 10; ++i)
            list += (i ? ", " : "") + std::to_string(missing[i]);
        const std::string why = contentsOf(L, "rbxassetid://" + std::to_string(missing.front())).origin;
        note(L, "ContentProvider:PreloadAsync", "rbxassetid://" + std::to_string(missing.front()),
            std::string(env.config.assetStandIns ? "reported as loaded" : "reported as failed") +
                "; " + (why.empty() ? "not supplied (--asset ID=FILE)" : why) + ": " + list + (missing.size() > 10 ? ", ..." : ""), true);
    }
    std::stable_sort(loads.begin(), loads.end(), [](const Load& a, const Load& b) { return a.seconds < b.seconds; });
    for (size_t i = 0; callback && i < loads.size() && !env.expired(); ++i) {
        lua_State* co = lua_newthread(L);
        lua_pushvalue(L, 3);
        lua_pushlstring(L, loads[i].address.data(), loads[i].address.size());
        lua_xmove(L, co, 2);
        dt::push(co, enumValue("AssetFetchStatus", loads[i].found ? "Success" : "Failure"));
        runCallback(L, co, callback);
        lua_pop(L, 1);
    }
    return yieldWith(L, loads.back().seconds, 0);
}

// made by Prostone - leakd.fr
int preload(lua_State* L) {
    Load load{checkString(L, 2)};
    finish(L, load);
    rememberStatus(L, load);
    return 0;
}

int getAssetFetchStatus(lua_State* L) {
    dt::push(L, enumValue("AssetFetchStatus", std::string(statusOf(envOf(L), checkString(L, 2))).c_str()));
    return 1;
}

int serializeInstances(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2))
        raiseError(L, "Unable to cast value to Objects");
    int count = lua_objlen(L, 2);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        if (!toInstance(L, -1))
            raiseError(L, "Unable to cast value to Object");
        lua_pop(L, 1);
    }
    raiseError(L, "serialize has been removed from the client");
}

int deserializeInstances(lua_State* L) {
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    size_t size = 0;
    const void* data = lua_tobuffer(L, 2, &size);
    if (!data)
        castError(L, 2, "buffer");
    std::string error, bytes(static_cast<const char*>(data), std::min(size, kMaxAsset + 1));
    std::vector<InstanceRef> objects = parse(L, bytes, error);
    if (!error.empty())
        raiseError(L, "Failed to deserialize instances: " + error);
    pushInstances(L, objects);
    return 1;
}

}

void openAssets() {
    registerMethod("DataModel", "GetObjects", getObjects, finishObjects);
    registerMethod("InsertService", "LoadLocalAsset", loadLocalAsset);
    registerMethod("InsertService", "LoadAsset", loadAsset);
    registerMethod("InsertService", "LoadAssetVersion", loadAsset);
    registerMethod("KeyframeSequenceProvider", "GetKeyframeSequenceAsync", getKeyframeSequence, finishAnimation<getKeyframeSequence>);
    registerMethod("KeyframeSequenceProvider", "RegisterKeyframeSequence", refuseAnimation<kRegisterSequence>);
    registerMethod("KeyframeSequenceProvider", "RegisterActiveKeyframeSequence", refuseAnimation<kRegisterActiveSequence>);
    registerMethod("AnimationClipProvider", "GetAnimationClipAsync", getAnimationClip, finishAnimation<getAnimationClip>);
    registerMethod("KeyframeSequenceProvider", "GetKeyframeSequenceById", animationById<getKeyframeSequence>, finishAnimation<getKeyframeSequence>);
    registerMethod("AnimationClipProvider", "GetAnimationClipById", animationById<getAnimationClip>, finishAnimation<getAnimationClip>);
    registerMethod("AnimationClipProvider", "RegisterAnimationClip", refuseAnimation<kRegisterClip>);
    registerMethod("AnimationClipProvider", "RegisterActiveAnimationClip", registerActiveClip);
    for (const char* cls : {"KeyframeSequenceProvider", "AnimationClipProvider"})
        for (const char* name : {"GetAnimations", "GetAnimationsAsync"})
            registerMethod(cls, name, animationsOf, finishYield);
    registerMethod("ContentProvider", "PreloadAsync", preloadAsync, finishYield);
    registerMethod("ContentProvider", "Preload", preload);
    registerMethod("ContentProvider", "GetAssetFetchStatus", getAssetFetchStatus);
    registerMethod("ContentProvider", "GetAssetFetchStatusChangedSignal", fetchStatusSignal);
    registerMethod("SerializationService", "SerializeInstancesAsync", serializeInstances);
    registerMethod("SerializationService", "DeserializeInstancesAsync", deserializeInstances);
}

// LeakD Env Logger
}
