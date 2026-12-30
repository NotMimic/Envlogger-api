// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/ir.h"
#include "recon/screen.h"

#include "api/api_db.h"
#include "core/deeds.h"
#include "core/outcome.h"
#include "core/method.h"
#include "core/text.h"
#include "core/whole_texts.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace rbx::recon {
namespace {

using log::Event;
using log::Kind;
using log::Value;
using Type = Value::Type;

constexpr size_t kMaxStatements = 2'500'000;
constexpr size_t kMinResultString = 8;
constexpr size_t kMinReadString = 16;
constexpr size_t kSharedString = 64 * 1024;
constexpr int kMaxTableDepth = 8;
constexpr size_t kMaxParams = 16;
constexpr size_t kMaxUpdates = 32;
constexpr size_t kMinSplice = 12;
constexpr size_t kMaxSplice = 256;
constexpr size_t kMaxCut = 2000;
constexpr size_t kMaxSplices = 64;
constexpr size_t kMinShortRead = 3;

// LeakD Env Logger
using RefKey = std::pair<Type, uint64_t>;

bool isReference(const Value& v) {
    switch (v.type) {
    case Type::Instance:
    case Type::Table:
    case Type::Function:
    case Type::Thread:
    case Type::Userdata:
    case Type::Signal:
    case Type::Datatype:
    case Type::Buffer: return v.id != 0;
    default: return false;
    }
}

RefKey refKey(const Value& v) {
    return {v.type, v.id};
}

struct RefHash {
    size_t operator()(const RefKey& key) const { return std::hash<uint64_t>()(key.second * 16 + uint64_t(key.first)); }
};

size_t stringLength(const Value& v) {
    return std::max(v.length, v.str.size());
}

uint64_t hashOf(const Value& v) {
    return v.whole ? v.whole : v.id;
}
std::string stringKey(const Value& v) {
    if (v.truncated && !v.recipe.empty())
        return '\2' + v.recipe;
    if (v.truncated && hashOf(v))
        return '\1' + std::to_string(hashOf(v));
    return v.str + '\0' + std::to_string(stringLength(v));
}
bool sameText(const Value& a, const Value& b) {
    return stringLength(a) == stringLength(b) && a.str == b.str && (!a.truncated || !b.truncated || (a.recipe == b.recipe && (!a.recipe.empty() || hashOf(a) == hashOf(b))));
}

bool sameValue(const Value& a, const Value& b, int depth = 0) {
    if (a.type != b.type || a.str != b.str || a.entries.size() != b.entries.size() || depth > kMaxTableDepth)
        return false;
    if (a.type == Type::String)
        return sameText(a, b);
    if (a.type == Type::Number)
        return a.number == b.number || (a.number != a.number && b.number != b.number);
    if (a.type == Type::Boolean)
        return a.number == b.number;
    if (a.type != Type::Table && (a.id != b.id || (!a.id && a.text != b.text)))
        return false;
    if (a.entries.held() != b.entries.held())
        for (size_t i = 0; i < a.entries.size(); ++i)
            if (!sameValue(a.entries[i].first, b.entries[i].first, depth + 1) ||
                !sameValue(a.entries[i].second, b.entries[i].second, depth + 1))
                return false;
    return true;
}

// by LeakD
void raiseAgain(Stmt& s, const std::string& message) {
    size_t name = ownChunk(message);
    size_t at = name ? message.find(": ", name + 1) : std::string::npos;
    s.target = Expr::code("error");
    if (at != std::string::npos && message.find_first_not_of("0123456789", name + 1) == at) {
        s.args = {Expr::string(message.substr(at + 2))};
        s.note = "line " + message.substr(name + 1, at - name - 1);
        return;
    }
    s.args = {Expr::string(message), Expr::number(0)};
}

std::string_view stripPosition(std::string_view m) {
    for (size_t colon = m.find(':'); colon != std::string_view::npos && colon < 256; colon = m.find(':', colon + 1)) {
        size_t i = colon + 1;
        while (i < m.size() && m[i] >= '0' && m[i] <= '9')
            ++i;
        if (i > colon + 1 && i + 1 < m.size() && m[i] == ':' && m[i + 1] == ' ')
            return m.substr(i + 2);
    }
    return m;
}

bool oneOf(std::string_view s, std::initializer_list<std::string_view> list) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

bool isSpawn(std::string_view target) {
    return oneOf(target, {"task.spawn", "task.defer", "task.delay", "spawn", "Spawn", "delay", "Delay"});
}

bool isGlobalWrite(const Event& e) {
    return e.kind == Kind::Set && e.receiver.type == Type::Nil;
}

bool isKnownGlobal(std::string_view name) {
    static const std::set<std::string_view> names = {
        "assert", "collectgarbage", "error", "gcinfo", "getfenv", "getmetatable", "ipairs", "loadstring", "newproxy",
        "next", "pairs", "pcall", "print", "rawequal", "rawget", "rawlen", "rawset", "require", "select", "setfenv",
        "setmetatable", "tonumber", "tostring", "type", "typeof", "unpack", "xpcall", "warn", "tick", "time",
        "elapsedTime", "wait", "delay", "spawn", "version", "printidentity", "settings", "UserSettings",
        "getgenv", "getrenv", "getsenv", "getreg", "getgc", "getinstances", "getnilinstances", "getscripts",
        "getrunningscripts", "getloadedmodules", "getcallingscript", "getscriptbytecode", "getscripthash",
        "hookfunction", "replaceclosure", "hookmetamethod", "newcclosure", "newlclosure", "clonefunction",
        "iscclosure", "islclosure", "isexecutorclosure", "checkcaller", "restorefunction", "getnamecallmethod",
        "setnamecallmethod", "getrawmetatable", "setrawmetatable", "setreadonly", "isreadonly", "identifyexecutor",
        "getexecutorname", "request", "http_request", "setclipboard", "toclipboard", "queue_on_teleport", "readfile",
        "writefile", "appendfile", "loadfile", "dofile", "isfile", "isfolder", "makefolder", "listfiles", "delfile",
        "delfolder", "getconnections", "firesignal", "fireclickdetector", "firetouchinterest",
        "fireproximityprompt", "gethui", "getcustomasset", "isrbxactive", "getthreadidentity",
        "setthreadidentity", "cloneref", "compareinstances", "gethiddenproperty", "sethiddenproperty",
        "isscriptable", "setscriptable", "getcallbackvalue", "getfpscap", "setfpscap", "messagebox",
        "mouse1click", "mouse1press", "mouse1release", "mousemoverel", "mousemoveabs", "mousescroll",
        "keypress", "keyrelease", "lz4compress", "lz4decompress"};
    return names.count(name) != 0;
}

// Discord: prostone_hel - leakd.fr
bool isLibraryMember(std::string_view name) {
    size_t dot = name.find('.');
    return dot != std::string_view::npos && isIdentifier(name.substr(dot + 1)) &&
           oneOf(name.substr(0, dot), {"task", "crypt", "debug", "cache", "oth", "psm", "raknet", "Drawing", "DrawingImmediate",
                                          "WebSocket", "websocket", "Regex", "coroutine", "buffer", "bit32", "math", "string", "table", "os",
                                          "utf8", "vector", "Instance", "Vector2", "Vector3", "Vector2int16", "Vector3int16", "CFrame",
                                          "Color3", "BrickColor", "UDim", "UDim2", "Rect", "Ray", "Region3", "Region3int16", "TweenInfo",
                                          "NumberRange", "NumberSequence", "NumberSequenceKeypoint", "ColorSequence",
                                          "ColorSequenceKeypoint", "Random", "DateTime", "Font", "PhysicalProperties", "RaycastParams",
                                          "OverlapParams", "Content", "SharedTable", "Path2DControlPoint", "PathWaypoint", "Axes", "Faces"});
}

bool isKnownTable(std::string_view name) {
    return oneOf(name, {"getrenv()", "getgenv()", "getfenv()", "_G", "shared", "getrenv()._G", "getrenv().shared", "string",
                           "math", "table", "coroutine", "bit32", "buffer", "utf8", "os", "debug", "task", "vector"});
}

bool searchesHeap(std::string_view member) {
    return oneOf(member, {"getgc", "filtergc", "getreg", "getregistry", "getinstances", "getnilinstances", "getallthreads"});
}

bool hasCycle(const Value& v) {
    if (v.type != Type::Table)
        return false;
    if (v.text == "<cycle>" || isKnownTable(v.text))
        return v.text == "<cycle>";
    return std::any_of(v.entries.begin(), v.entries.end(),
        [](const auto& e) { return hasCycle(e.first) || hasCycle(e.second); });
}

bool isMethodName(std::string_view name) {
    static const std::set<std::string_view> methods = [] {
        std::set<std::string_view> out;
        for (const api::Class& cls : api::allClasses())
            for (const api::Member& m : cls.ownMembers())
                if (m.kind == api::MemberKind::Function)
                    out.insert(m.name);
        return out;
    }();
    return methods.count(name) != 0;
}

std::string_view libraryOf(std::string_view name) {
    static const std::pair<std::string_view, std::string_view> libraries[] = {
        {"math", " abs acos asin atan atan2 ceil clamp cos cosh deg exp floor fmod frexp ldexp log log10 max min modf noise pow rad random randomseed round sign sin sinh sqrt tan tanh lerp "},
        {"string", " byte char find format gmatch gsub len lower match pack packsize rep reverse split sub upper "},
        {"table", " clear clone concat create freeze getn insert isfrozen maxn move remove sort foreach foreachi "},
        {"coroutine", " close isyieldable resume running status wrap yield "},
        {"os", " clock date difftime "},
        {"debug", " info traceback "},
        {"utf8", " charpattern codepoint codes len "},
        {"bit32", " arshift band bnot bor bxor btest extract lrotate lshift replace rrotate rshift countlz countrz byteswap "}};
    std::string word = " " + std::string(name) + " ";
    for (const auto& [library, names] : libraries)
        if (names.find(word) != std::string_view::npos)
            return library;
    return {};
}

// by LeakD - leakd.fr
bool isService(std::string_view className) {
    const api::Class* cls = api::findClass(className);
    return cls && (cls->flags & api::kService);
}

std::string classHint(const Value& r) {
    switch (r.type) {
    case Type::Instance:
        return identifierFrom(r.str, "instance", isService(r.str));
    case Type::Table: return "result";
    case Type::Function: return "fn";
    case Type::String: return "text";
    case Type::Thread: return "thread";
    case Type::Signal: return "signal";
    case Type::Datatype: return "content";
    case Type::Userdata: return identifierFrom(r.text, "object");
    default: return "value";
    }
}

bool meaningfulName(std::string_view s) {
    if (s.size() < 3 || s.size() > 40 || !isIdentifier(s) || s[0] == '_' || oneOf(s, {"callback", "func", "function"}))
        return false;
    return std::any_of(s.begin(), s.end(), [](char c) { return std::string_view("aeiouyAEIOUY").find(c) != std::string_view::npos; }) &&
           std::any_of(s.begin(), s.end(), [](char c) { return std::string_view("lI1O0_").find(c) == std::string_view::npos; });
}

std::string resultHint(const Event& e, const Value& r) {
    const std::string& m = e.member;
    size_t first = log::calledAsMethod(e) ? 1 : 0;
    std::string name = e.args.size() <= first || e.args[first].type != Type::String ? std::string() : e.args[first].str;
    static const std::pair<std::string_view, std::string_view> named[] = {{"gethwid", "hwid"}, {"get_hwid", "hwid"},
        {"identifyexecutor", "executorName"}, {"getexecutorname", "executorName"}, {"JSONDecode", "data"},
        {"readfile", "contents"}, {"listfiles", "files"}, {"Raycast", "hit"},
        {"GenerateGUID", "guid"}, {"GetProductInfo", "productInfo"}, {"Create", "tween"}, {"GetFullName", "fullName"}};
    for (const auto& [member, hint] : named)
        if (m == member && r.type != Type::Instance)
            return std::string(hint);
    if (m == "gethui" || m == "get_hidden_gui")
        return "hui";
    if (!name.empty()) {
        if (oneOf(m, {"GetService", "FindService"}))
            return identifierFrom(name, "service", true);
        if (oneOf(m, {"WaitForChild", "FindFirstChild", "FindFirstChildOfClass", "FindFirstChildWhichIsA",
                "FindFirstAncestor", "FindFirstAncestorOfClass", "FindFirstAncestorWhichIsA"}))
            return identifierFrom(name, classHint(r));
        if (m == "new")
            return identifierFrom(name, classHint(r));
    }
    if (m == "GetChildren") return "children";
    if (m == "GetDescendants") return "descendants";
    if (m == "GetPlayers") return "players";
    if (oneOf(m, {"GetConnections", "getconnections"})) return "connections";
    if (oneOf(m, {"HttpGet", "HttpGetAsync", "HttpPost", "HttpPostAsync", "RequestAsync", "request", "http_request"}))
        return "response";
    if (m == "loadstring") return "chunk";
    if (m == "getgenv") return "genv";
    if (m == "getrenv") return "renv";
    if (m == "getrawmetatable") return "metatable";
    if (m == "Clone") return classHint(r) + "Copy";
    if (r.type == Type::Datatype || r.type == Type::Vector)
        return m.starts_with("Get") && m.size() > 5 ? identifierFrom(m.substr(3), "value") : m.ends_with("Point") ? "point" : "value";
    return classHint(r);
}

// leakd.fr
std::string paramHint(const std::string& signal, size_t i, const Value& v) {
    static const std::map<std::string, std::vector<std::string>> names = {
        {"__index", {"self", "key"}}, {"__newindex", {"self", "key", "value"}}, {"packet", {"packet"}},
        {"BindAction", {"actionName", "inputState", "inputObject"}},
        {"BindActionAtPriority", {"actionName", "inputState", "inputObject"}}, {"BindToRenderStep", {"deltaTime"}},
        {"OnClientEvent", {}}, {"PlayerAdded", {"player"}}, {"PlayerRemoving", {"player"}}, {"CharacterAdded", {"character"}},
        {"CharacterRemoving", {"character"}}, {"CharacterAppearanceLoaded", {"character"}}, {"Touched", {"otherPart"}},
        {"TouchEnded", {"otherPart"}}, {"InputBegan", {"input", "gameProcessed"}},
        {"InputEnded", {"input", "gameProcessed"}}, {"InputChanged", {"input", "gameProcessed"}},
        {"Heartbeat", {"deltaTime"}}, {"RenderStepped", {"deltaTime"}}, {"PreRender", {"deltaTime"}},
        {"PreSimulation", {"deltaTime"}}, {"PostSimulation", {"deltaTime"}}, {"PreAnimation", {"deltaTime"}},
        {"Stepped", {"runTime", "deltaTime"}}, {"Chatted", {"message", "recipient"}}, {"ChildAdded", {"child"}},
        {"ChildRemoved", {"child"}}, {"DescendantAdded", {"descendant"}}, {"DescendantRemoving", {"descendant"}},
        {"HealthChanged", {"health"}}};
    auto it = names.find(signal);
    if (it != names.end() && i < it->second.size())
        return it->second[i];
    switch (v.type) {
    case Type::Instance: return classHint(v);
    case Type::String: return "text";
    case Type::Number: return "number";
    case Type::Boolean: return "flag";
    case Type::Table: return "data";
    default: return "arg";
    }
}

struct Invocation {
    int body = 0;
    size_t index = 0;
    int parent = 0;
    FewMap<RefKey, int> params;
    FewMap<std::string, int> paramStrings;
    FewMap<std::string, int> paramTypes;
    FewMap<double, int> paramNumbers;
    FewMap<RefKey, Expr> reached;
    std::vector<std::pair<uint64_t, size_t>> nest;
    std::vector<Stmt> captures;
    Note pending;
};

using Loc = std::pair<int, size_t>;

class Builder {
public:
    Builder(const log::Events& events, bool brief) : events_(events), brief_(brief), definitionBytes_(brief ? 6'000 : 100'000) {}
    Script run();

// by Prostone
private:
    const log::Events& events_;
    size_t reading_ = 0;
    Script s_;
    std::vector<Invocation> invs_;
    bool namecallHooked_ = false;
    std::vector<std::pair<std::string, Expr>> splices_;
    struct Recent {
        Value value;
        Expr expr;
    };
    std::map<int, std::vector<Recent>> recent_;
    std::set<int> created_;
    std::set<std::string> identities_;
    uint64_t entered_ = 0;
    std::set<std::string> simulated_;
    std::map<std::string, int> createdHints_;
    std::vector<std::pair<int, std::string>> renames_;
    std::vector<std::pair<int, std::string>> controlNames_;
    struct Said {
        int var;
        std::string words, cls;
    };
    std::vector<Said> texts_;
    std::map<RefKey, int> refs_;
    std::map<int, RefKey> boundKey_;
    class Places {
    public:
        struct List {
            int var = -1;
            bool whole = false;
        };
        struct Place {
            std::unique_ptr<Expr> path;
            List* list = nullptr;
            double at = 0;
            Expr get() const { return path ? *path : Expr::index(Expr::variable(list->var), Expr::number(at)); }
        };
        const Place* find(const RefKey& key) const {
            const auto it = of_.find(key);
            return it == of_.end() ? nullptr : &it->second;
        }
        bool count(const RefKey& key) const { return of_.count(key) != 0; }
        void erase(const RefKey& key) {
            if (const auto it = of_.find(key); it != of_.end()) {
                leave(it->second);
                of_.erase(it);
            }
        }
        void set(const RefKey& key, Expr path) {
            Place& place = of_[key];
            leave(place);
            place = {std::make_unique<Expr>(std::move(path))};
        }
        void add(const RefKey& key, Expr path) {
            if (!of_.count(key))
                set(key, std::move(path));
        }
        bool setList(const Value& r, int var) {
            const void* const contents = r.entries.held();
            if (!contents)
                return false;
            const auto [it, added] = lists_.try_emplace(contents);
            List& list = it->second;
            if (added && !std::all_of(r.entries.begin(), r.entries.end(), [](const auto& e) { return e.first.type == Type::Number && e.second.type == Type::Instance && e.second.id; }))
                list.var = -2;
            if (list.var == -2)
                return false;
            list.var = var;
            if (list.whole)
                return true;
            for (const auto& [k, item] : r.entries) {
                Place& place = of_[refKey(item)];
                if (place.list != &list)
                    leave(place);
                place.path.reset();
                place.list = &list;
                place.at = k.number;
            }
            list.whole = true;
            return true;
        }
        template <class F>
        void eraseIf(int var, F&& mentions) {
            for (auto it = of_.begin(); it != of_.end();)
                if (it->second.path ? mentions(*it->second.path) : it->second.list->var == var) {
                    leave(it->second);
                    it = of_.erase(it);
                } else {
                    ++it;
                }
        }
        std::vector<std::pair<RefKey, Expr>> written() const {
            std::vector<std::pair<RefKey, Expr>> out;
            for (const auto& [key, place] : of_)
                if (place.path)
                    out.emplace_back(key, *place.path);
            std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            return out;
        }

// made by Prostone - leakd.fr
    private:
        static void leave(Place& place) {
            if (place.list)
                place.list->whole = false;
        }
        std::unordered_map<RefKey, Place, RefHash> of_;
        std::unordered_map<const void*, List> lists_;
    };
    Places entries_;
    std::map<std::string, Expr> strings_;
    std::map<uint64_t, const std::string*> wholeTexts_;
    bool wholeTextsRead_ = false;
    std::set<std::string> passed_;
    std::map<double, Expr> numbers_;
    std::map<int, Value> snapshots_;
    std::map<std::string, Value> madeUp_;
    std::map<uint64_t, std::string> bufferBytes_;
    std::map<std::string, int> classVars_;
    std::map<std::string, std::map<uint64_t, std::string>> paths_;
    std::map<uint64_t, std::string> pathOf_;
    int genvVar_ = -1;
    int renvVar_ = -1;
    std::set<int> genvVars_;
    std::optional<Screen> screen_;
    std::map<std::string, Expr> typed_;
    std::map<uint64_t, const Value*> described_;
    const bool brief_;
    size_t definitionBytes_;
    std::set<uint64_t> building_;
    bool heapSearch_ = false;
    bool heapListing_ = false;
    bool keepOrder_ = false, orderLost_ = false;
    int socket_ = -1;
    std::map<RefKey, std::pair<int, int>> lastParam_;
    std::map<uint64_t, int> functionBody_;
    std::map<uint32_t, int> callbackBody_;
    std::map<uint32_t, int> registrar_;
    std::map<uint32_t, std::string> signalName_;
    std::map<std::string, int> callbackTargets_;
    std::map<std::pair<uint64_t, std::string>, int> callbackMembers_;
    std::map<uint64_t, const Event*> pendingInvokes_;
    std::map<uint64_t, int> invokeBodies_;
    std::map<uint32_t, const Event*> invokes_;
    std::map<uint64_t, size_t> returns_;
    static constexpr uint64_t kBefore = 8;
    std::map<uint64_t, const Event*> senders_;
    std::map<int, int> bodyRegistrar_;
    std::map<uint32_t, int> connectionVar_;
    std::map<uint32_t, int> current_;
    std::map<uint32_t, std::vector<int>> active_;
    std::vector<std::pair<int, uint32_t>> spawned_;
    bool truncated_ = false;
    std::vector<uint32_t> open_;
    std::map<uint64_t, Loc> calls_;
    std::map<int, std::pair<uint64_t, std::string>> lastCall_;
    std::set<std::string> returning_;
    std::map<Loc, std::string> failures_;
    struct HookRun {
        int run;
        const Event* trigger;
        std::string method;
        std::vector<Value> args;
        size_t start;
    };
    std::map<uint32_t, std::vector<HookRun>> hookRuns_;
    std::map<Loc, const Event*> forwarded_;
    static constexpr size_t kMaxGiven = 1'000'000;
    static constexpr size_t kMaxAnswers = 60'000;
    size_t answers_ = 0, texts_kept_ = 0;

// LeakD Env Logger
    static std::string saying(const std::vector<Value>& results) {
        return results.size() == 1 && results[0].type == Type::String && results[0].str.size() <= 60 ? results[0].str : std::string();
    }
    static std::string truths(const std::vector<Value>& results) {
        std::string out;
        for (size_t i = 0; i < results.size() && i < 4; ++i)
            out += results[i].type == Type::Nil || (results[i].type == Type::Boolean && results[i].number == 0) ? 'n' : 'y';
        return out;
    }
    size_t given_ = 0;
    std::set<std::pair<int, size_t>> explorersErrors_;
    std::set<const Event*> hookedReads_;
    std::map<const Event*, int> triggers_;
    std::set<uint64_t> destroyed_;
    std::map<int, Loc> closures_;
    std::map<uint32_t, std::vector<log::Value>> enterArgs_;
    struct Spawn {
        Loc loc;
        uint32_t callback;
        uint64_t function;
    };
    std::vector<Spawn> spawns_;
    std::set<uint64_t> actingFunctions_;
    std::vector<size_t> leaveOf_;
    std::unordered_map<RefKey, size_t, RefHash> lastUses_;
    struct Uses {
        std::unordered_map<uint64_t, std::vector<std::pair<uint32_t, uint32_t>>> of;
        bool read = false;

        size_t firstUse(const log::Events& events, uint64_t id, uint32_t scope, size_t from, size_t to) {
            if (!std::exchange(read, true))
                for (size_t i = 0; i < events.size(); ++i) {
                    if (events[i].receiver.type == Type::Instance)
                        of[events[i].receiver.id].emplace_back(uint32_t(i), events[i].scope);
                    for (const Value& a : events[i].args)
                        if (a.type == Type::Instance)
                            of[a.id].emplace_back(uint32_t(i), events[i].scope);
                }
            const auto uses = of.find(id);
            if (uses == of.end())
                return SIZE_MAX;
            for (auto use = std::lower_bound(uses->second.begin(), uses->second.end(), std::pair(uint32_t(from), uint32_t(0)));
                 use != uses->second.end() && use->first < to; ++use)
                if (use->second == scope)
                    return use->first;
            return SIZE_MAX;
        }
    } instances_;
    std::map<uint32_t, size_t> lastOfScope_;
    std::set<uint32_t> acting_;
    std::set<std::string> globals_;
    std::map<uint32_t, int> silent_;
    std::map<uint32_t, int> listed_;
    size_t statements_ = 0, skipped_ = 0;
    std::string ended_;
    uint32_t lastScope_ = 0;
    bool mainGoesOn_ = false;

// by LeakD
    Block& block(int inv) { return s_.bodies[invs_[inv].body].invocations[invs_[inv].index]; }
    Stmt& at(Loc loc) { return block(loc.first)[loc.second]; }

    Loc push(int inv, Stmt stmt) {
        if (stmt.kind == Stmt::Kind::Call || stmt.kind == Stmt::Kind::Assign)
            recent_.erase(inv);
        if (!invs_[inv].pending.empty() && stmt.kind == Stmt::Kind::Call) {
            stmt.lead.push_back(std::move(invs_[inv].pending));
            invs_[inv].pending.clear();
        }
        ++statements_;
        block(inv).push_back(std::move(stmt));
        return {inv, block(inv).size() - 1};
    }

    void comment(int inv, std::string text) {
        Stmt s;
        s.kind = Stmt::Kind::Comment;
        s.lead.push_back(std::move(text));
        push(inv, std::move(s));
    }

    void nest(Loc loc) {
        uint64_t seq = at(loc).seq;
        if (!seq)
            return;
        auto& stack = invs_[loc.first].nest;
        while (!stack.empty() && stack.back().first > seq) {
            Stmt& inner = block(loc.first)[stack.back().second];
            inner.removed = true;
            for (int v : inner.results) {
                if (auto key = boundKey_.find(v); key != boundKey_.end())
                    if (auto it = refs_.find(key->second); it != refs_.end() && it->second == v)
                        refs_.erase(it);
                if (v >= 0)
                    forget(v);
            }
            stack.pop_back();
        }
        stack.emplace_back(seq, loc.second);
    }

    void forget(int var) {
        std::function<bool(const Expr&)> mentions = [&](const Expr& e) {
            return (e.op == Expr::Op::Var && e.var == var) || std::any_of(e.kids.begin(), e.kids.end(), mentions);
        };
        entries_.eraseIf(var, mentions);
        std::erase_if(strings_, [&](const auto& entry) { return mentions(entry.second); });
        std::erase_if(typed_, [&](const auto& entry) { return mentions(entry.second); });
        std::erase_if(numbers_, [&](const auto& entry) { return mentions(entry.second); });
    }

// Discord: prostone_hel - leakd.fr
    int newInvocation(int body, int parent) {
        s_.bodies[body].invocations.emplace_back();
        Invocation inv;
        inv.body = body;
        inv.index = s_.bodies[body].invocations.size() - 1;
        inv.parent = parent;
        invs_.push_back(std::move(inv));
        return int(invs_.size()) - 1;
    }

    int newBody(const Value* fn) {
        if (fn && fn->id) {
            auto it = functionBody_.find(fn->id);
            if (it != functionBody_.end())
                return it->second;
        }
        s_.bodies.emplace_back();
        int body = int(s_.bodies.size()) - 1;
        s_.bodies[body].parent = -1;
        if (fn) {
            if (!fn->text.empty())
                s_.bodies[body].hint = identifierFrom(fn->text, "callback");
            if (fn->id)
                functionBody_[fn->id] = body;
        }
        return body;
    }

    void registerBody(int body, int inv) {
        Body& b = s_.bodies[body];
        if (b.parent < 0 && invs_[inv].body != body) {
            b.parent = invs_[inv].body;
            bodyRegistrar_[body] = inv;
        }
    }

    void seen(uint64_t id, const std::string& path, const std::string& className) {
        if (!id || path.empty())
            return;
        std::string& last = pathOf_[id];
        if (last == path)
            return;
        if (!last.empty())
            paths_[last].erase(id);
        last = path;
        paths_[path][id] = className;
    }

// by LeakD - leakd.fr
    void seenWrite(const Event& e, const Value& written) {
        const Value& r = e.receiver;
        if (r.type != Type::Instance)
            return;
        Path p = parsePath(r.text);
        if (p.root.empty())
            return;
        std::string name = p.names.empty() ? p.root : p.names.back();
        if (e.member == "Name" && written.type == Type::String && isIdentifier(written.str)) {
            size_t cut = r.text.size() - std::min(r.text.size(), name.size());
            seen(r.id, p.names.empty() ? written.str : r.text.substr(0, cut) + written.str, r.str);
        } else if (e.member == "Parent" && written.type == Type::Instance && isIdentifier(name)) {
            seen(r.id, written.text + "." + name, r.str);
        }
    }

    Expr signal(const Value& v, int inv) {
        if (auto e = lookup(v, inv))
            return *e;
        Path p = parsePath(v.text);
        if (socket_ >= 0 && oneOf(v.text, {"OnMessage", "OnClose"})) {
            Expr e = Expr::field(Expr::variable(socket_), v.text);
            e.note = "assumed";
            return e;
        }
        if (p.root.empty() || p.names.empty())
            return Expr::missing("signal " + commentText(v.text));
        std::string event = p.names.back();
        p.names.pop_back();
        std::string suffix = isIdentifier(event) ? "." + event : "[" + quote(event) + "]";
        if (v.text.size() > suffix.size() && v.text.ends_with(suffix)) {
            Value owner;
            owner.type = Type::Instance;
            owner.text = v.text.substr(0, v.text.size() - suffix.size());
            std::vector<Expr> found;
            auto at = paths_.find(owner.text);
            if (at != paths_.end())
                for (const auto& [id, className] : at->second) {
                    const api::Class* cls = api::findClass(className);
                    const api::Member* m = cls ? cls->findMember(event) : nullptr;
                    if (!m || m->kind != api::MemberKind::Event)
                        continue;
                    owner.id = id;
                    owner.str = className;
                    if (auto e = lookup(owner, inv))
                        found.push_back(*e);
                }
            if (!found.empty()) {
                Expr e = Expr::field(found.back(), event);
                if (found.size() > 1)
                    e.note = "assumed";
                return e;
            }
        }
        if (!p.rooted)
            return Expr::missing("signal " + commentText(v.text));
        return Expr::field(pathExpr(p), event);
    }

// leakd.fr
    void bind(const RefKey& key, int var) {
        refs_[key] = var;
        entries_.erase(key);
        lastParam_.erase(key);
    }

    std::optional<Expr> lookup(const Value& v, int inv) {
        if (!v.id)
            return std::nullopt;
        RefKey key = refKey(v);
        for (int i = inv; i > 0; i = invs_[i].parent < i ? invs_[i].parent : 0) {
            auto it = invs_[i].params.find(key);
            if (it != invs_[i].params.end())
                return Expr::variable(it->second);
            if (auto item = invs_[i].reached.find(key); item != invs_[i].reached.end())
                return item->second;
        }
        if (auto it = refs_.find(key); it != refs_.end())
            return Expr::variable(it->second);
        if (const auto* place = entries_.find(key))
            return place->get();
        auto it = lastParam_.find(key);
        if (it != lastParam_.end() && !(v.type == Type::Instance && parsePath(v.text).rooted)) {
            auto [owner, param] = it->second;
            int var = s_.newVar(s_.vars[param].hint);
            Stmt def;
            def.kind = Stmt::Kind::Define;
            def.args.push_back(Expr::variable(param));
            def.results.push_back(var);
            invs_[owner].captures.push_back(std::move(def));
            refs_[key] = var;
            return Expr::variable(var);
        }
        return std::nullopt;
    }

    template <class Map, class K>
    std::optional<Expr> lookupParam(int inv, Map Invocation::*member, const K& key) {
        for (int i = inv; i > 0; i = invs_[i].parent < i ? invs_[i].parent : 0) {
            auto it = (invs_[i].*member).find(key);
            if (it != (invs_[i].*member).end())
                return Expr::variable(it->second);
        }
        return std::nullopt;
    }

// by Prostone
    std::optional<Expr> recentRead(const Value& v, int inv) const {
        auto it = recent_.find(inv);
        if (it != recent_.end())
            for (const Recent& read : it->second)
                if (sameValue(read.value, v))
                    return read.expr;
        return std::nullopt;
    }

    std::optional<Expr> aroundRead(const std::string& text, int inv) const {
        const auto it = recent_.find(inv);
        if (it == recent_.end())
            return std::nullopt;
        auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        std::vector<const Recent*> reads;
        for (const Recent& read : it->second)
            reads.push_back(&read);
        std::reverse(reads.begin(), reads.end());
        std::stable_sort(reads.begin(), reads.end(), [](const Recent* a, const Recent* b) { return a->value.str.size() > b->value.str.size(); });
        for (const Recent* one : reads) {
            const Recent& read = *one;
            const std::string* all = read.value.truncated ? log::whole::find(read.value.whole) : &read.value.str;
            if (!all)
                continue;
            const std::string& part = *all;
            if (read.value.type != Type::String || part.size() < 4 || part.size() >= text.size())
                continue;
            const size_t at = text.find(part), after = at + part.size();
            if (at == std::string::npos || text.find(part, at + 1) != std::string::npos || (at && word(text[at - 1]) && word(part[0])) ||
                (after < text.size() && word(text[after]) && word(part.back())))
                continue;
            Expr e;
            e.op = Expr::Op::Concat;
            e.kids = {Expr::string(text.substr(0, at)), read.expr, Expr::string(text.substr(after))};
            return e;
        }
        return std::nullopt;
    }

    std::optional<Expr> splice(const std::string& text, int depth) const {
        if (depth > 3)
            return std::nullopt;
        const std::pair<std::string, Expr>* longest = nullptr;
        for (const auto& one : splices_)
            if (one.first.size() != text.size() && (!longest || one.first.size() >= longest->first.size()) && text.find(one.first) != std::string::npos)
                longest = &one;
        if (longest) {
            const auto& [part, expr] = *longest;
            const size_t at = text.find(part);
            auto piece = [&](std::string s) {
                auto made = splice(s, depth + 1);
                return made ? *made : Expr::string(std::move(s));
            };
            Expr e;
            e.op = Expr::Op::Concat;
            e.kids = {piece(text.substr(0, at)), expr, piece(text.substr(at + part.size()))};
            return e;
        }
        return std::nullopt;
    }

// made by Prostone - leakd.fr
    void addSplice(const Value& r, const Expr& expr) {
        if (r.type == Type::String && !r.truncated && r.str.size() <= 1u << 16)
            for (auto& [part, from] : splices_)
                if (r.str.size() > part.size() && r.str.starts_with(part)) {
                    part = r.str;
                    from = expr;
                    return;
                }
        if (r.type == Type::String && !r.truncated && r.str.size() >= kMinSplice && r.str.size() <= kMaxSplice &&
            splices_.size() < kMaxSplices &&
            std::count_if(r.str.begin(), r.str.end(), [](char c) { return c >= '0' && c <= '9'; }) >= 2)
            splices_.emplace_back(r.str, expr);
    }

    Expr value(const Value& v, int inv, int depth = 0) {
        if (v.type == Type::String || v.type == Type::Number || v.type == Type::Datatype || v.type == Type::Vector)
            if (auto e = recentRead(v, inv))
                return *e;
        switch (v.type) {
        case Type::Nil: {
            Expr e = Expr::code("nil");
            if (v.truncated)
                e.note = "values unknown";
            return e;
        }
        case Type::Boolean: return Expr::code(v.number != 0 ? "true" : "false");
        case Type::Number: {
            if (auto p = lookupParam(inv, &Invocation::paramNumbers, v.number))
                return *p;
            if (auto it = numbers_.find(v.number); it != numbers_.end())
                return it->second;
            return Expr::number(v.number);
        }
        case Type::String: {
            if (auto p = lookupParam(inv, &Invocation::paramStrings, v.str))
                return *p;
            if (v.str.size() >= kMinResultString)
                if (auto it = strings_.find(stringKey(v)); it != strings_.end())
                    return it->second;
            const std::string* whole = v.truncated && !isRecipe(v.recipe) ? wholeText(v) : nullptr;
            if (whole)
                if (auto e = aroundRead(*whole, inv))
                    return *e;
            if (whole || (v.truncated && isRecipe(v.recipe))) {
                if (!whole)
                    return stringLength(v) < kSharedString && !starved() ? fromRecipe(v.recipe) : large(v, inv);
                int var = s_.newVar("text");
                s_.vars[var].large = true;
                Stmt def;
                def.kind = Stmt::Kind::Define;
                def.args.push_back(Expr::string(*whole));
                def.results.push_back(var);
                if (invs_[inv].body == 0)
                    push(inv, std::move(def));
                else
                    invs_[0].captures.push_back(std::move(def));
                bindString(v, Expr::variable(var));
                return Expr::variable(var);
            }
            if (!v.truncated)
                if (auto e = aroundRead(v.str, inv))
                    return *e;
            if (!v.truncated && v.str.size() > kMinSplice)
                if (auto e = splice(v.str, 0))
                    return *e;
            Expr e = Expr::string(v.truncated ? std::string(rbx::text::prefix(v.str, kMaxCut)) : v.str);
            if (v.truncated) {
                e.note = "cut: " + std::to_string(e.text.size()) + " of " + std::to_string(stringLength(v)) + " bytes";
                e.partial = true;
            }
            return e;
        }
        case Type::Instance: seen(v.id, v.text, v.str); return instance(v, inv);
        case Type::Table: return table(v, inv, depth);
        case Type::Function: return function(v, inv);
        case Type::Signal: return signal(v, inv);
        case Type::Thread:
        case Type::Userdata: {
            if (auto e = lookup(v, inv))
                return *e;
            if (v.text == "Enums")
                return Expr::code("Enum");
            if (v.text == "PathWaypoint") {
                Expr e;
                e.op = Expr::Op::Construct;
                e.text = "PathWaypoint.new";
                e.kids = {Expr::code("Vector3.zero")};
                e.note = "position unknown";
                return e;
            }
            if (oneOf(v.text, {"RaycastParams", "OverlapParams", "SharedTable", "CatalogSearchParams", "Random"})) {
                Expr e;
                e.op = Expr::Op::Construct;
                e.text = v.text + ".new";
                if (v.text != "SharedTable" && v.text != "Random")
                    return settings(v, std::move(e), inv);
                e.note = v.text == "SharedTable" ? "contents unknown" : "seed unknown";
                return e;
            }
            if (v.type == Type::Thread && v.id)
                return Expr::variable(standInThread(v, inv));
            if (v.type == Type::Userdata && v.text == "userdata" && v.id) {
                Expr made;
                made.op = Expr::Op::Construct;
                made.text = "newproxy";
                made.note = "unknown userdata";
                int var = define(std::move(made), "proxy", inv);
                bind(refKey(v), var);
                standIns_.insert(var);
                return Expr::variable(var);
            }
            return Expr::missing(v.type == Type::Thread ? "thread" : "userdata " + commentText(v.text));
        }
        case Type::Buffer: {
            auto known = bufferBytes_.find(v.id);
            if (known == bufferBytes_.end() || known->second == v.str)
                if (auto e = lookup(v, inv))
                    return *e;
            Expr e;
            e.op = Expr::Op::Construct;
            e.text = "buffer.fromstring";
            const std::string* whole = v.truncated ? log::whole::find(v.whole) : nullptr;
            e.kids.push_back(Expr::string(whole ? *whole : v.str));
            if (v.truncated && !whole)
                e.note = "truncated buffer";
            return e;
        }
        case Type::Datatype:
            if (v.id) {
                if (auto e = lookup(v, inv))
                    return *e;
                return Expr::missing("content");
            }
            if (!v.entries.empty()) {
                Expr object = value(v.entries[0].second, inv, depth + 1);
                if (object.unknown)
                    return object;
                Expr e;
                e.op = Expr::Op::Construct;
                e.text = v.text.substr(0, v.text.find('('));
                e.kids.push_back(std::move(object));
                return e;
            }
            [[fallthrough]];
        case Type::Vector: return datatypeExpr(v.text);
        }
        return Expr::missing("value");
    }

// LeakD Env Logger
    static Expr pathExpr(const Path& p) {
        Expr e = Expr::code(p.root);
        for (const std::string& name : p.names)
            e = Expr::field(std::move(e), name);
        return e;
    }

    int standInThread(const Value& v, int inv) {
        int var = s_.newVar("thread");
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.args.push_back(Expr::code("coroutine.create(function() while true do coroutine.yield() end end)"));
        def.results.push_back(var);
        def.note = "unknown coroutine";
        push(inv, std::move(def));
        standIns_.insert(var);
        if (v.id)
            bind(refKey(v), var);
        return var;
    }

    Expr instance(const Value& v, int inv) {
        if (auto e = lookup(v, inv))
            return *e;
        Path p = parsePath(v.text);
        if (p.rooted)
            return pathExpr(p);
        if (v.str == "LocalScript" && v.text == "LocalScript")
            return Expr::code("script");
        return Expr::missing("instance " + commentText(v.text, 80) + " (" + commentText(v.str, 40) + ")");
    }

    Expr table(const Value& v, int inv, int depth) {
        if (v.text == "<cycle>")
            return Expr::missing("cyclic table");
        if (isKnownTable(v.text)) {
            if (auto e = lookup(v, inv))
                return *e;
            return Expr::code(v.text);
        }
        if (v.id) {
            auto it = refs_.find(refKey(v));
            if (it != refs_.end()) {
                int var = it->second;
                auto snap = snapshots_.find(var);
                if (snap == snapshots_.end() || sameValue(snap->second, v))
                    return Expr::variable(var);
                if (v.truncated || snap->second.truncated) {
                    Expr e = Expr::variable(var);
                    e.note = "may have changed";
                    return e;
                }
                if (update(var, snap->second, v, inv, depth))
                    return Expr::variable(var);
            } else if (auto e = lookup(v, inv)) {
                return *e;
            } else if (const size_t at = v.text.rfind('['); at != std::string::npos && madeUp_.count(v.text.substr(0, at))) {
                Expr list = table(madeUp_.at(v.text.substr(0, at)), inv, depth + 1);
                if (list.op != Expr::Op::Table)
                    return Expr::index(std::move(list), Expr::number(std::atof(v.text.c_str() + at + 1)));
            }
        }
        if (depth == 0 && v.levels > 0)
            return nested(v, inv);
        if (depth == 0 && hasCycle(v))
            return cyclic(v, inv);
        if (depth >= kMaxTableDepth)
            return Expr::missing("deeply nested table");
        Expr t;
        t.op = Expr::Op::Table;
        std::vector<size_t> listed(v.entries.size());
        for (size_t i = 0; i < listed.size(); ++i)
            listed[i] = i;
        if (keepOrder_ && v.entries.size() > 1) {
            if (auto order = listingOrder(v.entries))
                listed = std::move(*order);
            else
                orderLost_ = true;
        }
        double next = 1;
        for (size_t i : listed) {
            const auto& [key, item] = v.entries[i];
            if (key.type == Type::Number && next > 1 && next == double(t.kids.size() / 2 + 1) && key.number > next &&
                key.number <= next + 2)
                for (; next < key.number; next += 1) {
                    Expr none;
                    none.op = Expr::Op::None;
                    t.kids.push_back(std::move(none));
                    t.kids.push_back(Expr::code("nil"));
                }
            if (key.type == Type::Number && key.number == next) {
                next += 1;
                Expr none;
                none.op = Expr::Op::None;
                t.kids.push_back(std::move(none));
            } else {
                Expr k = value(key, inv, depth + 1);
                if (k.unknown || (k.op == Expr::Op::Code && k.text == "nil")) {
                    t.note = "one key unknown";
                    continue;
                }
                t.kids.push_back(std::move(k));
            }
            t.kids.push_back(value(item, inv, depth + 1));
        }
        if (v.truncated) {
            t.note = "more entries";
            t.partial = true;
        }
        return t;
    }

// by LeakD
    std::optional<Expr> lookupNamed(const Value& v, int inv) {
        RefKey key = refKey(v);
        for (int i = inv; i > 0; i = invs_[i].parent < i ? invs_[i].parent : 0)
            if (auto it = invs_[i].params.find(key); it != invs_[i].params.end())
                return Expr::variable(it->second);
        if (auto it = refs_.find(key); it != refs_.end())
            return Expr::variable(it->second);
        return std::nullopt;
    }

    struct Given {
        int inv = 0, var = -1;
        std::vector<std::pair<std::string, std::string>> held;
    };
    std::unordered_map<uint64_t, std::vector<Given>> settings_;
    static std::string fingerprint(const Value& v) {
        std::string out = std::to_string(int(v.type)) + ":" + (v.id ? std::to_string(v.id) : v.text + v.str);
        for (const auto& [key, item] : v.entries)
            out += "[" + fingerprint(key) + "=" + fingerprint(item) + "]";
        return out;
    }
    Expr settings(const Value& v, Expr made, int inv) {
        if (v.entries.empty() || !v.id)
            return made;
        std::vector<std::pair<std::string, std::string>> now;
        for (const auto& [key, item] : v.entries)
            now.emplace_back(key.str, fingerprint(item));
        std::vector<Given>& known = settings_[v.id];
        Given* set = nullptr;
        for (int i = inv; !set; i = invs_[i].parent < i ? invs_[i].parent : 0) {
            for (Given& s : known)
                if (s.inv == i && std::all_of(s.held.begin(), s.held.end(), [&](const auto& was) {
                        return std::any_of(now.begin(), now.end(), [&](const auto& is) { return is.first == was.first; }); }))
                    set = &s;
            if (i <= 0)
                break;
        }
        if (!set) {
            const std::string hint = v.text == "CatalogSearchParams" ? "searchParams" : v.text == "OverlapParams" ? "overlapParams" : "raycastParams";
            const int var = define(std::move(made), hint, inv);
            known.push_back({inv, var, {}});
            set = &known.back();
        }
        const int var = set->var;
        std::vector<std::pair<std::string, std::string>> before = std::move(set->held);
        set->held = now;
        for (const auto& [key, item] : v.entries) {
            const std::pair<std::string, std::string> is{key.str, fingerprint(item)};
            if (!isIdentifier(key.str) || std::find(before.begin(), before.end(), is) != before.end())
                continue;
            Stmt assign;
            assign.kind = Stmt::Kind::Assign;
            assign.target = Expr::field(Expr::variable(var), key.str);
            assign.args.push_back(value(item, inv));
            push(inv, std::move(assign));
        }
        return Expr::variable(var);
    }

// Discord: prostone_hel - leakd.fr
    int define(Expr value, std::string hint, int inv) {
        int var = s_.newVar(std::move(hint));
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.args.push_back(std::move(value));
        def.results.push_back(var);
        push(inv, std::move(def));
        return var;
    }

    Expr nested(const Value& v, int inv) {
        Expr empty;
        empty.op = Expr::Op::Table;
        int var = define(std::move(empty), "nested", inv);
        Stmt wrap;
        wrap.kind = Stmt::Kind::Assign;
        wrap.target = Expr::variable(var);
        Expr t;
        t.op = Expr::Op::Table;
        for (int i = 0; i < v.width; ++i) {
            Expr none;
            none.op = Expr::Op::None;
            t.kids.push_back(std::move(none));
            t.kids.push_back(Expr::variable(var));
        }
        wrap.args.push_back(std::move(t));
        Stmt loop;
        loop.kind = Stmt::Kind::Loop;
        loop.var = s_.newVar("_", false);
        loop.args = {Expr::number(1), Expr::number(v.levels)};
        loop.blocks.push_back({std::move(wrap)});
        push(inv, std::move(loop));
        if (v.id) {
            bind(refKey(v), var);
            snapshots_[var] = v;
        }
        return Expr::variable(var);
    }

    Expr cyclic(const Value& v, int inv) {
        struct Back {
            Expr holder;
            const Value* key;
            const Value* item;
        };
        std::vector<Back> backs;
        std::map<uint64_t, Expr> paths;
        int var = s_.newVar("data");
        auto back = [](const Value& t) { return t.type == Type::Table && t.text == "<cycle>"; };
        auto keyed = [](const Value& k) {
            if (k.type == Type::Number)
                return Expr::number(k.number);
            return Expr::string(k.str);
        };
        std::function<Value(const Value&, const Expr&)> strip = [&](const Value& t, const Expr& path) {
            Value out = t;
            out.entries.clear();
            paths.emplace(t.id, path);
            for (const auto& [k, item] : t.entries) {
                if (!back(k) && k.type != Type::Number && k.type != Type::String)
                    continue;
                if (back(k) || back(item)) {
                    backs.push_back({path, &k, &item});
                    continue;
                }
                bool name = k.type == Type::String && !k.truncated && isIdentifier(k.str);
                Expr access = name ? Expr::field(path, k.str) : Expr::index(path, keyed(k));
                out.entries.emplace_back(k, item.type == Type::Table && !isKnownTable(item.text) ? strip(item, access) : item);
            }
            return out;
        };
        Value plain = strip(v, Expr::variable(var));
        plain.id = 0;
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.args.push_back(table(plain, inv, 1));
        def.results.push_back(var);
        push(inv, std::move(def));
        for (const Back& b : backs) {
            auto reach = [&](const Value& t) -> std::optional<Expr> {
                auto it = paths.find(t.id);
                if (it == paths.end())
                    return std::nullopt;
                return it->second;
            };
            std::optional<Expr> key = back(*b.key) ? reach(*b.key) : std::optional<Expr>(keyed(*b.key));
            std::optional<Expr> item = back(*b.item) ? reach(*b.item) : std::optional<Expr>(value(*b.item, inv, 1));
            if (!key || !item)
                continue;
            Stmt s;
            s.kind = Stmt::Kind::Assign;
            s.target = !back(*b.key) && b.key->type == Type::String && isIdentifier(b.key->str)
                           ? Expr::field(b.holder, b.key->str)
                           : Expr::index(b.holder, std::move(*key));
            s.args.push_back(std::move(*item));
            push(inv, std::move(s));
        }
        if (v.id) {
            bind(refKey(v), var);
            snapshots_[var] = v;
        }
        return Expr::variable(var);
    }

// by LeakD - leakd.fr
    bool update(int var, Value& old, const Value& now, int inv, int depth) {
        auto simple = [](const Value& k) { return k.type == Type::String || k.type == Type::Number; };
        std::vector<std::pair<const Value*, const Value*>> changes;
        auto find = [](const Value& t, const Value& k) -> const Value* {
            for (const auto& [key, item] : t.entries)
                if (sameValue(key, k))
                    return &item;
            return nullptr;
        };
        if (old.entries.size() > 1024 || now.entries.size() > 1024)
            return false;
        for (const auto& [k, item] : now.entries) {
            const Value* before = find(old, k);
            if (!before || !sameValue(*before, item)) {
                if (!simple(k))
                    return false;
                changes.emplace_back(&k, &item);
            }
        }
        for (const auto& [k, item] : old.entries)
            if (!find(now, k)) {
                if (!simple(k))
                    return false;
                changes.emplace_back(&k, nullptr);
            }
        if (changes.empty() || changes.size() > kMaxUpdates)
            return false;
        for (auto [k, item] : changes) {
            Stmt s;
            s.kind = Stmt::Kind::Assign;
            Expr base = Expr::variable(var);
            s.target = k->type == Type::String && isIdentifier(k->str) ? Expr::field(base, k->str)
                                                                       : Expr::index(base, value(*k, inv, depth + 1));
            s.args.push_back(item ? value(*item, inv, depth + 1) : Expr::code("nil"));
            s.note = "changed since";
            push(inv, std::move(s));
        }
        old = now;
        return true;
    }

    Expr function(const Value& v, int inv) {
        if (auto e = lookup(v, inv))
            return *e;
        if (auto it = functionBody_.find(v.id); v.id && it != functionBody_.end())
            return Expr::function(it->second);
        if (auto it = described_.find(v.id); v.id && it != described_.end())
            if (auto e = fromDefinition(*it->second, inv))
                return *e;
        const std::string& name = v.text;
        if (v.closure) {
            Expr e = Expr::function(-1);
            e.note = name.empty() ? "never ran" : "unknown: " + commentText(name, 60);
            return e;
        }
        if (isKnownGlobal(name))
            return Expr::code(name);
        if (isLibraryMember(name))
            return dotted(name);
        if (size_t dot = name.find('.'); dot != std::string::npos && libraryOf(name.substr(dot + 1)) != std::string_view() &&
                                         isIdentifier(name.substr(0, dot)))
            return dotted(name);
        if (std::string_view library = libraryOf(name); !library.empty())
            return Expr::field(Expr::code(std::string(library)), name);
        if (isIdentifier(name) && name[0] >= 'A' && name[0] <= 'Z') {
            auto hasMethod = [&](std::string_view className) {
                const api::Class* cls = api::findClass(className);
                const api::Member* m = cls ? cls->findMember(name) : nullptr;
                return m && m->kind == api::MemberKind::Function;
            };
            if (hasMethod("DataModel"))
                return Expr::field(Expr::code("game"), name);
            for (const auto& [className, var] : classVars_)
                if (hasMethod(className))
                    return Expr::field(Expr::variable(var), name);
        }
        Expr e = Expr::function(-1);
        e.note = name.empty() ? "never ran" : "unknown: " + commentText(name, 60);
        return e;
    }

// leakd.fr
    void collectDescribed(const Value& v, int depth = 0) {
        if (depth > kMaxTableDepth)
            return;
        if (v.type == Type::Function && v.id && !v.str.empty())
            described_.emplace(v.id, &v);
        for (const auto& [k, item] : v.entries) {
            collectDescribed(k, depth + 1);
            collectDescribed(item, depth + 1);
        }
    }

    static size_t heldBy(const Value& v) {
        size_t n = 0;
        for (const auto& [key, item] : v.entries)
            n += 8 + key.str.size() + item.str.size() + heldBy(item);
        return n;
    }

    std::optional<Expr> fromDefinition(const Value& v, int inv) {
        std::string declarations, name, rest;
        if (!log::parseFunctionDefinition(v.str, declarations, name, rest))
            return std::nullopt;
        if (const bool game = declarations.starts_with(log::kOfTheGame); game && brief_) {
            Expr left = Expr::function(-1);
            left.note = "of the game";
            return left;
        }
        if (!isDefinition(declarations, name, rest) ||
            !std::all_of(v.entries.begin(), v.entries.end(),
                [](const auto& upvalue) { return isIdentifier(upvalue.first.str); }) ||
            !building_.insert(v.id).second)
            return std::nullopt;
        if (const size_t cost = v.str.size() + heldBy(v); cost > definitionBytes_) {
            building_.erase(v.id);
            Expr left = Expr::function(-1);
            left.note = "its code is in the log";
            return left;
        } else {
            definitionBytes_ -= cost;
        }
        Expr source;
        source.op = Expr::Op::Source;
        source.text = v.str;
        for (const auto& [upvalue, item] : v.entries) {
            if (item.type == Type::Function && item.id == v.id) {
                source.selves.push_back(upvalue.str);
                continue;
            }
            source.names.push_back(upvalue.str);
            Expr held = item.type == Type::Table && !isKnownTable(item.text) && item.id ? shared(item, inv) : value(item, inv);
            source.kids.push_back(std::move(held));
        }
        building_.erase(v.id);
        int var = s_.newVar(identifierFrom(name, "target"));
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.keep = true;
        def.lead.push_back("never ran");
        def.args.push_back(std::move(source));
        def.results.push_back(var);
        push(inv, std::move(def));
        remember(v, var, inv);
        return Expr::variable(var);
    }

// by Prostone
    void remember(const Value& v, int var, int inv) {
        if (invs_[inv].body == 0)
            bind(refKey(v), var);
        else
            invs_[inv].params[refKey(v)] = var;
    }

    Expr shared(const Value& v, int inv) {
        if (auto e = lookup(v, inv))
            return *e;
        Expr contents = table(v, inv, 0);
        if (contents.op == Expr::Op::Var)
            return contents;
        int var = define(std::move(contents), "data", inv);
        remember(v, var, inv);
        snapshots_[var] = v;
        return Expr::variable(var);
    }

    void makeFound(const Event& e, int inv) {
        auto make = [&](const Value& r) {
            if (!r.id || lookup(r, inv) || functionBody_.count(r.id))
                return;
            if (r.type == Type::Function && described_.count(r.id)) {
                fromDefinition(*described_[r.id], inv);
            } else if (r.type == Type::Table && !isKnownTable(r.text) && !r.truncated && !r.entries.empty()) {
                Expr contents = table(r, inv, 0);
                if (contents.op == Expr::Op::Var)
                    return;
                Stmt def;
                def.kind = Stmt::Kind::Define;
                def.keep = true;
                int var = s_.newVar("data");
                def.args.push_back(std::move(contents));
                def.results.push_back(var);
                push(inv, std::move(def));
                remember(r, var, inv);
                snapshots_[var] = r;
            }
        };
        bool one = e.args.size() > 2 && e.args[2].type == Type::Boolean && e.args[2].number != 0;
        for (const Value& r : e.results) {
            if (one)
                make(r);
            else if (r.type == Type::Table)
                for (const auto& [k, item] : r.entries)
                    make(item);
        }
    }

// made by Prostone - leakd.fr
    static constexpr size_t kNear = 64;
    bool largeFound_ = false;
    std::unordered_map<std::string, std::vector<size_t>> largeGiven_;
    std::unordered_map<std::string, std::tuple<size_t, int, int>> largeHeld_;
    void findLarge(const Value& v, size_t event, int depth) {
        if (v.type == Type::String && v.truncated && !v.recipe.empty() && stringLength(v) >= kSharedString)
            largeGiven_[v.recipe].push_back(event);
        if (depth < 32)
            for (const auto& [key, item] : v.entries) {
                findLarge(key, event, depth + 1);
                findLarge(item, event, depth + 1);
            }
    }
    bool starved() const { return reading_ < events_.size() && events_[reading_].failed && ranOutOfHeap(events_[reading_]); }
    Expr large(const Value& v, int inv) {
        if (!std::exchange(largeFound_, true))
            for (size_t i = 0; i < events_.size(); ++i)
                for (const Value& a : events_[i].args)
                    findLarge(a, i, 0);
        const std::vector<size_t>& at = largeGiven_[v.recipe];
        size_t from = size_t(std::lower_bound(at.begin(), at.end(), reading_) - at.begin()), to = from;
        while (from > 0 && from < at.size() && at[from] - at[from - 1] <= kNear)
            --from;
        while (to + 1 < at.size() && at[to + 1] - at[to] <= kNear)
            ++to;
        if ((from >= at.size() || from == to) && !starved())
            return fromRecipe(v.recipe);
        const size_t since = from < at.size() ? at[from] : reading_;
        const std::tuple<size_t, int> here(since, inv);
        if (const auto held = largeHeld_.find(v.recipe); held != largeHeld_.end() && std::tuple(std::get<0>(held->second), std::get<1>(held->second)) == here)
            return Expr::variable(std::get<2>(held->second));
        const int var = s_.newVar("text");
        s_.vars[var].large = true;
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.args.push_back(fromRecipe(v.recipe));
        def.results.push_back(var);
        push(inv, std::move(def));
        largeHeld_.insert_or_assign(v.recipe, std::tuple(since, inv, var));
        return Expr::variable(var);
    }

    static Expr fromRecipe(const std::string& recipe) {
        if (recipe.size() < 2 || recipe.front() != '(' || recipe.back() != ')')
            return Expr::code(recipe);
        const std::string_view all = std::string_view(recipe).substr(1, recipe.size() - 2);
        std::vector<Expr> parts;
        for (size_t from = 0, at = 0; at <= all.size(); ++at) {
            if (at < all.size() && all[at] == '"')
                for (++at; at < all.size() && all[at] != '"'; ++at)
                    at += all[at] == '\\';
            else if (at >= all.size() || all.substr(at, 4) == " .. ") {
                const std::string_view part = all.substr(from, at - from);
                const bool plain = part.size() >= 2 && part.front() == '"' && part.back() == '"' && part.find('\\') == std::string_view::npos;
                parts.push_back(plain ? Expr::string(std::string(part.substr(1, part.size() - 2))) : Expr::code(std::string(part)));
                from = at + 4;
                at += 3;
            }
        }
        return Expr::of(Expr::Op::Concat, std::move(parts));
    }

// LeakD Env Logger
    const std::string* wholeText(const Value& v) {
        if (const std::string* kept = log::whole::find(v.whole))
            return kept;
        if (!v.id)
            return nullptr;
        if (!wholeTextsRead_) {
            wholeTextsRead_ = true;
            for (const Event& e : events_)
                for (const std::vector<Value>* values : {&e.args, &e.results})
                    for (const Value& item : *values)
                        readWholeTexts(item, 0);
        }
        auto it = wholeTexts_.find(v.id);
        return it != wholeTexts_.end() && it->second->size() == stringLength(v) ? it->second : nullptr;
    }

    void readWholeTexts(const Value& v, int depth) {
        if (v.type == Type::String && !v.truncated && v.str.size() >= 512)
            wholeTexts_.try_emplace(log::textHash(v.str), &v.str);
        if (depth < 32)
            for (const auto& [key, item] : v.entries) {
                readWholeTexts(key, depth + 1);
                readWholeTexts(item, depth + 1);
            }
    }

    void bindString(const Value& r, Expr e) {
        if (!passed_.count(stringKey(r)))
            strings_[stringKey(r)] = std::move(e);
    }

    void bindEntries(const Expr& base, const Value& r, int depth) {
        for (const auto& [k, item] : r.entries) {
            bool named = k.type == Type::String && !k.truncated && isIdentifier(k.str);
            if (!named && k.type != Type::Number && k.type != Type::String)
                continue;
            Expr access = named ? Expr::field(base, k.str)
                                : Expr::index(base, k.type == Type::Number ? Expr::number(k.number) : Expr::string(k.str));
            if (isReference(item) && !heapSearch_)
                entries_.set(refKey(item), access);
            else if (isReference(item) && item.type != Type::Table && item.type != Type::Buffer &&
                     !(item.type == Type::Function && (!item.closure || heapListing_)))
                entries_.add(refKey(item), access);
            if (item.type == Type::Userdata)
                typed_.insert_or_assign(item.text, access);
            else if (item.type == Type::String && item.str.size() >= kMinResultString && !heapSearch_)
                bindString(item, access);
            if (item.type == Type::Table && depth < 2)
                bindEntries(access, item, depth + 1);
        }
    }

// by LeakD
    void bindVar(const Value& given, int var) {
        const auto loaded = given.type == Type::Table && given.entries.empty() ? contents_.find(given.id) : contents_.end();
        const Value& r = loaded == contents_.end() ? given : *loaded->second;
        bind(refKey(r), var);
        boundKey_[var] = refKey(r);
        if (r.type == Type::Userdata)
            typed_.insert_or_assign(r.text, Expr::variable(var));
        if (r.type == Type::Buffer)
            bufferBytes_[r.id] = r.str;
        if (r.type == Type::Table) {
            snapshots_[var] = r;
            if (contents_.count(r.id))
                snapshots_[var].entries.clear();
            s_.vars[var].entries = r.truncated ? -1 : int(r.entries.size());
            if (!heapSearch_ && entries_.setList(r, var))
                return;
            for (const auto& [k, item] : r.entries) {
                if (isReference(item) && !heapSearch_)
                    entries_.erase(refKey(item));
                if (item.type == Type::Userdata && !heapSearch_)
                    refs_.erase(refKey(item));
            }
            bindEntries(Expr::variable(var), r, 0);
        } else if (r.type == Type::Instance) {
            classVars_[r.str] = var;
            seen(r.id, r.text, r.str);
        }
    }

    bool knownOutside(const Value& r, int inv) const { return r.type == Type::Instance && invs_[inv].body != 0 && refs_.count(refKey(r)); }

    static std::vector<double> components(std::string_view text) {
        std::vector<double> out;
        if (!text.starts_with("Vector2.new(") && !text.starts_with("Vector3.new("))
            return out;
        const char *at = text.data() + 12, *const end = text.data() + text.size();
        for (double n = 0; at < end && out.size() < 3;) {
            const auto [next, problem] = std::from_chars(at, end, n);
            if (problem != std::errc())
                return {};
            out.push_back(n);
            for (at = next; at < end && (*at == ',' || *at == ' ' || *at == ')'); ++at) {
            }
        }
        return out;
    }

// Discord: prostone_hel - leakd.fr
    void noteGiven(const Event& e, int inv) {
        const int body = invs_[inv].body;
        if (!e.seq || given_ >= kMaxGiven)
            return;
        std::vector<std::vector<Body::Given>>& runs = s_.bodies[body].given;
        runs.resize(std::max(runs.size(), invs_[inv].index + 1));
        std::vector<Body::Given>& run = runs[invs_[inv].index];
        for (size_t i = 0; i < e.results.size() && i < 8 && run.size() < 100'000; ++i) {
            const Value& r = e.results[i];
            const size_t before = run.size();
            if (r.type == Type::Number && std::isfinite(r.number)) {
                run.push_back({e.seq, int(i), "", r.number, false});
            } else if (r.type == Type::Boolean) {
                run.push_back({e.seq, int(i), "", r.number != 0 ? 1.0 : 0.0, true});
            } else if (r.type == Type::Vector || r.type == Type::Datatype) {
                static constexpr const char* kFields[] = {"X", "Y", "Z"};
                const std::vector<double> parts = components(r.text);
                for (size_t k = 0; k < parts.size(); ++k)
                    run.push_back({e.seq, int(i), kFields[k], parts[k], false});
            }
            given_ += run.size() - before;
        }
    }

    std::set<int> standIns_;
    bool givenStandIn(const Stmt& st) const {
        std::function<bool(const Expr&)> madeUp = [&](const Expr& e) {
            return e.unknown || (e.op == Expr::Op::Var && standIns_.count(e.var)) || std::any_of(e.kids.begin(), e.kids.end(), madeUp);
        };
        return madeUp(st.target) || std::any_of(st.args.begin(), st.args.end(), madeUp);
    }

    void bindResults(const Event& e, Loc loc) {
        noteGiven(e, loc.first);
        if (!e.failed)
            at(loc).truth = truths(e.results), at(loc).said = saying(e.results);
        std::vector<int> results;
        bool creation = e.target == "Instance.new" || e.member == "Clone";
        heapSearch_ = searchesHeap(e.member);
        heapListing_ = oneOf(e.member, {"getgc", "getreg", "getregistry"});
        for (size_t i = 0; i < e.results.size(); ++i) {
            const Value& r = e.results[i];
            if (e.supposed && r.type == Type::Table)
                madeUp_.insert_or_assign(r.text, r);
            int var = -1;
            if (isReference(r) && refs_.count(refKey(r)) && (e.member == "filtergc" || givenStandIn(at(loc)))) {
                results.push_back(var);
                continue;
            }
            bool stable = !(orderLost_ && e.member == "JSONEncode") && !heapSearch_;
            bool response = r.type == Type::String && oneOf(e.member, {"HttpGet", "HttpGetAsync"});
            if (isReference(r) || response || (r.type == Type::String && r.str.size() >= kMinResultString && stable)) {
                var = s_.newVar(i == 0 ? resultHint(e, r) : classHint(r));
                if (knownOutside(r, loc.first))
                    invs_[loc.first].params[refKey(r)] = var;
                else if (isReference(r))
                    bindVar(r, var);
                else if (r.str.size() >= kMinResultString)
                    bindString(r, Expr::variable(var));
                else
                    recent_[loc.first].push_back({r, Expr::variable(var)});
                if (e.member == "getrenv")
                    renvVar_ = var;
                if (e.member == "getgenv") {
                    genvVar_ = var;
                    genvVars_.insert(var);
                }
                if (e.target.starts_with("WebSocket.") || e.target.starts_with("websocket."))
                    socket_ = var;
            }
            else if ((r.type == Type::Datatype || r.type == Type::Vector) && !heapSearch_ && r.text.find_first_of("123456789") != std::string::npos) {
                var = s_.newVar(resultHint(e, r));
                recent_[loc.first].push_back({r, Expr::variable(var)});
            }
            if (var >= 0 && r.type == Type::String)
                addSplice(r, Expr::variable(var));
            if (var >= 0 && creation && r.type == Type::Instance) {
                created_.insert(var);
                ++createdHints_[s_.vars[var].hint];
                if (screen_ && r.id)
                    if (const std::string words = screen_->wordsOf(r.id); !words.empty()) {
                        const bool control = screen_->isControl(r.id);
                        if (std::string name = identifierFrom(words, ""); control && name.size() > 2)
                            controlNames_.emplace_back(var, std::move(name));
                        else if (!control)
                            texts_.push_back({var, words, r.str});
                    }
            }
            results.push_back(var);
        }
        heapSearch_ = false;
        at(loc).results = std::move(results);
        if (oneOf(e.member, {"GetChildren", "GetDescendants", "GetPlayers", "GetConnections", "getconnections", "GetTagged"}) &&
            !e.results.empty())
            iterated(e, e.results[0], loc.first);
    }

// by LeakD - leakd.fr
    void iterated(const Event& e, const Value& list, int inv) {
        std::map<RefKey, size_t> items;
        std::set<size_t> own;
        for (const auto& [k, item] : list.entries)
            if (item.type == Type::Instance && item.id && k.type == Type::Number) {
                if (item.text == "game.Players.LocalPlayer")
                    own.insert(items.size());
                items.emplace(refKey(item), items.size());
            }
        if (items.size() < 3)
            return;
        std::vector<size_t> first(items.size(), SIZE_MAX);
        const size_t start = reading_ + 1;
        for (const auto& [key, position] : items)
            first[position] = instances_.firstUse(events_, key.second, e.scope, start, start + 20'000);
        size_t ordered = 0, seen = 0;
        const auto order = [&] {
            size_t last = 0;
            for (ordered = seen = 0; ordered < first.size(); ++ordered) {
                if (own.count(ordered))
                    continue;
                if (first[ordered] == SIZE_MAX || (seen && first[ordered] <= last))
                    break;
                last = first[ordered];
                ++seen;
            }
            return ordered >= 3 && seen >= 2;
        };
        std::set<size_t> alone;
        alone.swap(own);
        if (!order()) {
            own.swap(alone);
            if (own.empty() || !order())
                return;
        }
        std::optional<Expr> base;
        FewMap<RefKey, int>& given = invs_[inv].params;
        for (const auto& [key, position] : items)
            if (const auto* entry = own.count(position) ? nullptr : entries_.find(key)) {
                Expr place = entry->get();
                if (place.op == Expr::Op::Index)
                    base = place.kids[0];
                if (auto named = given.find(key); named != given.end()) {
                    const std::vector<int>& params = s_.bodies[invs_[inv].body].params;
                    if (std::find(params.begin(), params.end(), named->second) == params.end())
                        given.erase(key);
                }
                if (invs_[inv].body != 0 && refs_.count(key))
                    invs_[inv].reached.insert_or_assign(key, std::move(place));
                else
                    refs_.erase(key);
            }
        if (list.truncated && base && ordered == items.size() && items.size() == list.entries.size() && list.length > items.size())
            restOf(e, list, *base, items, first.back(), inv);
    }

// leakd.fr
    void restOf(const Event& e, const Value& list, const Expr& base, const std::map<RefKey, size_t>& items, size_t from, int inv) {
        const bool deep = e.member == "GetDescendants";
        if (!deep && e.member != "GetChildren")
            return;
        std::vector<std::string> above = parsePath(e.receiver.text).names, before;
        size_t position = items.size();
        std::set<RefKey> met;
        for (size_t i = from; i < events_.size() && i < from + 1'000'000 && position < list.length; ++i) {
            const Event& next = events_[i];
            if (next.scope != e.scope)
                continue;
            if (next.kind == Kind::Leave || next.kind == Kind::Return || (next.member == e.member && next.receiver.id == e.receiver.id))
                break;
            const Value& object = next.receiver;
            if (object.type != Type::Instance || !object.id || object.id == e.receiver.id)
                continue;
            if (auto known = items.find(refKey(object)); known != items.end()) {
                if (known->second + 1 < items.size())
                    break;
                before = parsePath(object.text).names;
                continue;
            }
            if (!met.insert(refKey(object)).second)
                continue;
            std::vector<std::string> names = parsePath(object.text).names;
            const size_t under = names.size() - std::min<size_t>(names.size(), 1);
            const std::vector<std::string>& along = deep ? before : above;
            if (names.empty() || (deep ? under > along.size() || under < above.size() : under != along.size()) || !std::equal(names.begin(), names.begin() + std::ptrdiff_t(under), along.begin()))
                continue;
            Expr place = Expr::index(base, Expr::number(double(++position)));
            if (invs_[inv].body != 0) {
                invs_[inv].reached.insert_or_assign(refKey(object), std::move(place));
            } else {
                refs_.erase(refKey(object));
                entries_.set(refKey(object), std::move(place));
            }
            before = std::move(names);
        }
        if (position == list.length && base.op == Expr::Op::Var && list.length < INT_MAX)
            s_.vars[size_t(base.var)].entries = int(list.length);
    }

    Expr access(Expr object, const Event& e, int inv) const {
        const int body = invs_[inv].body;
        const Body& b = s_.bodies[body];
        if (b.hook && b.event == "__index" && b.oldVar >= 0)
            if (auto ran = triggers_.find(&e); ran == triggers_.end() || ran->second != body) {
                Expr call;
                call.op = Expr::Op::Invoke;
                call.kids = {Expr::variable(b.oldVar), std::move(object), Expr::string(e.member)};
                return call;
            }
        return Expr::field(std::move(object), e.member);
    }

// by Prostone
    void read(const Event& e, int inv) {
        bool hooked = hookedReads_.count(&e) != 0;
        if (e.results.empty() && !hooked)
            return;
        const Value r = e.results.empty() ? Value() : e.results[0];
        bool id = r.type == Type::Number && r.number >= 1000 &&
                  oneOf(e.member, {"PlaceId", "GameId", "UserId", "CreatorId", "PlaceVersion"});
        if (!hooked)
            noteRead(e, r, inv);
        std::string identity;
        if (!hooked && e.receiver.type == Type::Instance && !e.results.empty() &&
            oneOf(e.member, {"PlaceId", "GameId", "JobId", "CreatorId", "UserId", "AccountAge", "MembershipType"})) {
            identity = "reads " + e.receiver.text + "." + e.member + " (" +
                       commentText(r.type == Type::String ? quote(r.str.substr(0, 60)) : r.text.substr(0, 60), 80) + ")";
            if (!identities_.insert(identity).second)
                identity.clear();
        }
        if (!hooked && !id && !isReference(r) && !(r.type == Type::String && r.str.size() >= kMinReadString) &&
            identity.empty()) {
            bool telling = (r.type == Type::String && r.str.size() >= kMinShortRead) ||
                           (r.type == Type::Number && std::isfinite(r.number) &&
                               (r.number != std::floor(r.number) || std::abs(r.number) >= 1000)) ||
                           ((r.type == Type::Datatype || r.type == Type::Vector) &&
                               (r.text.starts_with("Enum.") || r.text.find_first_of("123456789") != std::string::npos));
            if (telling) {
                Expr from = value(e.receiver, inv);
                if (!from.unknown) {
                    std::vector<Recent>& recent = recent_[inv];
                    if (recent.size() >= 8)
                        recent.erase(recent.begin());
                    recent.push_back({r, access(std::move(from), e, inv)});
                }
            }
            const bool text = r.type == Type::String && !r.str.empty() && r.str.size() <= 60;
            if ((r.type == Type::Boolean || r.type == Type::Nil || text) && !hooked && e.receiver.type == Type::Instance && !s_.bodies[invs_[inv].body].hook &&
                (text ? texts_kept_ : answers_) < kMaxAnswers) {
                if (Expr from = value(e.receiver, inv); !from.unknown) {
                    ++(text ? texts_kept_ : answers_);
                    Stmt def;
                    def.kind = Stmt::Kind::Define;
                    def.read = true;
                    def.seq = e.seq;
                    def.truth = truths({r});
                    def.said = saying({r});
                    def.args.push_back(access(std::move(from), e, inv));
                    def.results.push_back(s_.newVar(identifierFrom(e.member, "value")));
                    push(inv, std::move(def));
                }
            }
            return;
        }
        Expr from = value(e.receiver, inv);
        if (from.unknown)
            return;
        if (!hooked && r.type == Type::Signal && from.op == Expr::Op::Var) {
            refs_.erase(refKey(r));
            entries_.set(refKey(r), access(std::move(from), e, inv));
            return;
        }
        bool service = r.type == Type::Instance && e.member == r.str && isService(r.str);
        std::string hint = e.member == "Parent" ? classHint(r) : identifierFrom(e.member, classHint(r), service);
        int var = s_.newVar(std::move(hint));
        Stmt def;
        def.kind = Stmt::Kind::Define;
        def.keep = hooked && !(readsCounted_ && hookedKeys_[e.member] >= 5);
        def.read = !def.keep;
        def.seq = e.seq;
        def.dropNote = std::move(identity);
        def.truth = truths({r});
        def.args.push_back(access(std::move(from), e, inv));
        def.results.push_back(var);
        nest(push(inv, std::move(def)));
        if (hooked && !isReference(r) && r.type != Type::Nil && r.type != Type::Boolean)
            recent_[inv].push_back({r, Expr::variable(var)});
        if (knownOutside(r, inv))
            invs_[inv].params[refKey(r)] = var;
        else if (isReference(r))
            bindVar(r, var);
        else if (r.type == Type::String && r.str.size() >= kMinReadString) {
            bindString(r, Expr::variable(var));
            addSplice(r, Expr::variable(var));
        } else if (id)
            numbers_[r.number] = Expr::variable(var);
    }

// made by Prostone - leakd.fr
    void noteTold(int inv, int var, const std::string& member, const Value& v) {
        std::vector<std::vector<Body::Told>>& runs = s_.bodies[invs_[inv].body].told;
        runs.resize(std::max(runs.size(), invs_[inv].index + 1));
        std::vector<Body::Told>& run = runs[invs_[inv].index];
        if (run.size() >= 16 || std::any_of(run.begin(), run.end(), [&](const Body::Told& t) { return t.var == var && t.member == member; }))
            return;
        Body::Told t{var, member};
        if (v.type == Type::Boolean)
            t.kind = 'b', t.value = v.text;
        else if (v.type == Type::Nil)
            t.kind = 'n', t.value = "nil";
        else if (v.type == Type::String && !v.truncated && v.str.size() <= 200)
            t.kind = 's', t.value = v.str;
        else if (v.type == Type::Datatype && v.text.starts_with("Enum.") && std::count(v.text.begin(), v.text.end(), '.') == 2)
            t.kind = 'e', t.value = v.text;
        else if (v.type == Type::Number && v.number == std::floor(v.number) && std::abs(v.number) <= 1e6)
            t.kind = 'i', t.value = numberText(v.number + 0.0);
        run.push_back(std::move(t));
    }
    bool nothingDone(int inv) {
        const Block& b = block(inv);
        return b.size() < 64 && std::all_of(b.begin(), b.end(), [](const Stmt& st) {
            return st.read || st.kind == Stmt::Kind::Comment || (st.kind == Stmt::Kind::Call && log::repeats::asks(st.method)); });
    }

    void noteRead(const Event& e, const Value& r, int inv) {
        if (inv <= 0 || e.receiver.type != Type::Instance || !e.receiver.id)
            return;
        auto param = invs_[inv].params.find(refKey(e.receiver));
        const int var = param == invs_[inv].params.end() ? -1 : param->second;
        if (var >= 0 && nothingDone(inv))
            noteTold(inv, var, e.member, r);
        Body& b = s_.bodies[invs_[inv].body];
        if (b.reads.size() >= 4 || (var < 0 && !b.block.empty()))
            return;
        const std::string member = var >= 0 ? e.member : commentText(e.receiver.text, 80) + "." + e.member;
        for (const Body::Read& read : b.reads)
            if (read.var == var && read.member == member)
                return;
        std::string seen = r.type == Type::String ? quote(r.str.substr(0, 60)) : r.text.substr(0, 60);
        b.reads.push_back({var, member, var < 0 && seen == member ? std::string() : commentText(seen, 80)});
    }

    static Expr dotted(const std::string& target) {
        Expr e;
        size_t start = 0;
        for (;;) {
            size_t dot = target.find('.', start);
            std::string part = target.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
            if (!isIdentifier(part))
                return Expr::missing("function " + commentText(target, 80));
            e = start == 0 ? Expr::code(part) : Expr::field(std::move(e), part);
            if (dot == std::string::npos)
                return e;
            start = dot + 1;
        }
    }

// LeakD Env Logger
    bool recordedBy(size_t i, bool (*match)(const Event& candidate, const Event& self)) const {
        const Event& self = events_[i];
        for (int direction : {1, -1}) {
            size_t j = i;
            for (int seen = 0, steps = 0; seen < 8 && steps < 256; ++steps) {
                if ((direction < 0 && j == 0) || (direction > 0 && j + 1 >= events_.size()))
                    break;
                j += direction;
                const Event& c = events_[j];
                if (c.kind == Kind::Get || c.kind == Kind::String)
                    continue;
                ++seen;
                if (c.scope == self.scope && match(c, self))
                    return true;
            }
        }
        return false;
    }

    static bool contains(const std::vector<Value>& values, const std::string& text) {
        for (const Value& v : values) {
            if (v.type == Type::String && v.str == text)
                return true;
            for (const auto& entry : v.entries)
                if (entry.second.type == Type::String && entry.second.str == text)
                    return true;
        }
        return false;
    }

    void list(const Event& e, uint32_t callback, int inv) {
        bool action = e.kind == Kind::Call || e.kind == Kind::Set || e.kind == Kind::Output || e.kind == Kind::Connect ||
                      e.kind == Kind::Hook || e.kind == Kind::Error;
        if (!action || ++listed_[callback] > 20)
            return;
        bool text = e.kind == Kind::Output || e.kind == Kind::Error;
        comment(inv, "  " + commentText(text ? e.target + " " + e.message : e.target, 120));
    }

    void call(const Event& e, size_t index, int inv) {
        if (writtenByHand(e) && !e.failed)
            return putBack(e, inv);
        restored(e);
        if (e.member == "checkcaller" && e.receiver.type == Type::Nil && !e.results.empty()) {
            Body& b = s_.bodies[invs_[inv].body];
            const bool own = e.results[0].number != 0;
            (own ? b.sawOwn : b.sawGame) = true;
            if (invs_[inv].index < b.callers.size())
                b.callers[invs_[inv].index] = own;
        }
        if (!e.failed && oneOf(e.member, {"hookfunction", "hookmetamethod", "replaceclosure"}) &&
            recordedBy(index, [](const Event& c, const Event& self) { return c.kind == Kind::Hook && c.target == self.target; }))
            return;
        if (e.failed && wrongSelf(e, inv))
            return;
        if (!e.failed && socketWithoutSelf(e, inv))
            return;
        if (heldOutside(e, inv))
            return;
        if (e.member == "filtergc" && !e.failed)
            makeFound(e, inv);
        if (e.member == "hookmetamethod")
            remakeMetatable(e, inv);
        if (triggers_.count(&e))
            outlive(e);
        Stmt s;
        s.seq = e.seq;
        s.keep = asksForOne(e) && triggers_.count(&e);
        size_t colon = e.target.find(':');
        size_t first = 0;
        bool unhooked = namecallHooked_ && !triggers_.count(&e) && !s_.bodies[invs_[inv].body].hook && !ranUnseen(e);
        if (log::calledAsMethod(e)) {
            Expr self = value(e.args[0], inv);
            if (unhooked) {
                s.target = Expr::field(std::move(self), e.target);
            } else {
                s.target = std::move(self);
                s.method = e.target;
                first = 1;
            }
        } else if (unhooked && e.receiver.type == Type::Instance && !e.member.empty()) {
            Expr self = value(e.receiver, inv);
            s.target = Expr::field(self, e.member);
            s.args.push_back(std::move(self));
        } else if (e.receiver.type == Type::Table && !e.target.ends_with(":" + e.member)) {
            s.target = memberOfTable(e, inv);
        } else if (e.receiver.type != Type::Nil) {
            s.target = value(e.receiver, inv);
            s.method = e.member;
        } else if (colon != std::string::npos && !e.args.empty() &&
                   (e.args[0].type == Type::Userdata || e.args[0].type == Type::Table) &&
                   isIdentifier(e.target.substr(colon + 1))) {
            s.target = value(e.args[0], inv);
            s.method = e.target.substr(colon + 1);
            first = 1;
        } else if (auto original = metaOriginals_.find(e.target); original != metaOriginals_.end()) {
            s.target = Expr::variable(original->second);
        } else {
            s.target = dotted(e.target);
        }
        if (e.member == "require" && e.failed && e.message.find("non-RobloxScript") != std::string::npos)
            s.target = renvVar_ >= 0 ? Expr::field(Expr::variable(renvVar_), "require") : Expr::code("getrenv().require");

// by LeakD
        keepOrder_ = e.member == "JSONEncode";
        orderLost_ = false;

        int spawned = -1;
        bool spawn = e.receiver.type == Type::Nil && isSpawn(e.target);
        size_t passedFrom = 0;
        size_t fnIndex = spawn ? spawnedArgument(e, passedFrom) : 0;
        bool cancelling = e.target == "task.cancel" && !e.failed && e.args.size() == 1 &&
                          e.args[0].type == Type::Thread && !refs_.count(refKey(e.args[0]));
        for (size_t i = cancelling ? 1 : first; i < e.args.size(); ++i) {
            if (spawn && i == fnIndex && e.args[i].type == Type::Function && !performs(e.args[i], e.callbackId)) {
                spawned = newBody(scriptFunction(e.args[i]));
                registerBody(spawned, inv);
                name(spawned, e.args[i]);
                s.args.push_back(Expr::function(spawned));
            } else {
                s.args.push_back(methodOfNext(e, i, inv).value_or(value(e.args[i], inv)));
            }
        }
        keepOrder_ = false;
        if (s.args.size() == 1)
            if (std::optional<Expr> options = optionsBehindIndex(e, index, s.args[0], inv))
                s.args[0] = *std::move(options);
        if (e.failed && (e.target == "print" || e.target == "warn") && e.message.find("stack overflow") != std::string::npos)
            for (size_t i = first; i < e.args.size() && i - first < s.args.size(); ++i)
                if (e.args[i].type == Type::Table && !isKnownTable(e.args[i].text)) {
                    Expr stand = Expr::code("setmetatable({}, {__tostring = function(self) return tostring(self) end})");
                    stand.note = "unknown table";
                    s.args[i - first] = std::move(stand);
                }
        if (e.failed && e.member == "setrawmetatable" && !s.args.empty() && s.args[0].op == Expr::Op::Table &&
            e.message.ends_with("attempt to modify a readonly table")) {
            Expr frozen;
            frozen.op = Expr::Op::Invoke;
            frozen.kids.push_back(Expr::code("table.freeze"));
            frozen.kids.push_back(std::move(s.args[0]));
            s.args[0] = std::move(frozen);
        }
        if (e.failed && e.message.find("nested too deeply") != std::string::npos)
            for (size_t i = first; i < e.args.size() && i - first < s.args.size(); ++i)
                if (e.args[i].type == Type::Table && !e.args[i].levels && s.args[i - first].op == Expr::Op::Table) {
                    Value deep = e.args[i];
                    deep.entries.clear();
                    deep.levels = 100'000;
                    deep.width = 1;
                    s.args[i - first] = nested(deep, inv);
                }
        if (auto it = triggers_.find(&e); it != triggers_.end() && e.receiver.type == Type::Nil && it->second >= 0)
            if (auto target = hooked_.find(it->second); target != hooked_.end())
                s.target = target->second;
        if (s.target.unknown) {
            comment(inv, "not rebuilt: " + commentText(e.target, 120));
            return;
        }
        std::string_view refusal = stripPosition(e.message);
        if (e.failed && (refusal.starts_with("attempt to yield across") || refusal == "thread is not yieldable")) {
            noYield(std::move(s), e, inv);
            return;
        }
        if (e.failed) {
            s.protect = true;
            s.direct = calledByPcall(e.message);
            s.note = "raised: " + commentText(e.message);
            if (e.receiver.type == Type::Nil && oneOf(e.target, {"print", "warn"}) && s.args.size() == e.args.size())
                for (size_t i = 0; i < e.args.size(); ++i)
                    if (e.args[i].stringable) {
                        const size_t own = ownChunk(e.message);
                        const std::string words = own ? "error(" + quote(stripPosition(e.message)) + ")" : "error(" + quote(e.message) + ", 0)";
                        Expr loud;
                        loud.op = Expr::Op::Construct;
                        loud.text = "setmetatable";
                        loud.kids = {std::move(s.args[i]), Expr::code("{__tostring = function() " + words + " end}")};
                        s.args[i] = std::move(loud);
                        break;
                    }
            if (!s.method.empty() && s.target.op == Expr::Op::Var && refusal.starts_with("invalid argument #") &&
                refusal.find(" to '" + s.method + "' (") != std::string_view::npos) {
                s.args.insert(s.args.begin(), s.target);
                s.target = Expr::field(std::move(s.target), std::exchange(s.method, {}));
            }
        }
        if (e.results.empty() && !e.failed && oneOf(e.member, {"wait", "Wait", "task.wait", "WaitForChild"}))
            s.suspended = true;
        if (!e.failed && answeredWithNothing(e))
            s.note = "simulated: empty";
        if (cancelling)
            cancelled(s, e.args[0], index, inv);

// Discord: prostone_hel - leakd.fr
        if (e.member == "Destroy" && !e.failed && e.receiver.type == Type::Instance)
            destroyed_.insert(e.receiver.id);
        if (e.member == "Invoke" && !e.failed && e.results.empty() && e.receiver.type == Type::Instance &&
            !invokeBodies_.count(e.receiver.id))
            pendingInvokes_[e.receiver.id] = &e;
        bool framed = stackFrame(s, e, inv);
        if (!framed) {
            s.depth = stackDepth(e);
            stackBelow(s, e, inv);
        }
        s.exhausted = e.failed && ranOutOfHeap(e);
        s.detached = e.detached;
        if (!e.failed && e.results.size() == 1 && e.results[0].type == Type::Boolean)
            s.answer = e.results[0].number != 0;
        bool s_at_depth = s.depth > 0;
        Loc loc = push(inv, std::move(s));
        if (e.failed)
            failures_[loc] = e.message;
        if (s_.bodies[invs_[inv].body].hook)
            forwarded_[loc] = &e;
        nest(loc);
        const bool given = spawn && e.results.size() == 1 && e.results[0].type == Type::Thread && e.results[0].id &&
                           std::any_of(e.args.begin(), e.args.end(), [&](const Value& a) { return a.type == Type::Thread && a.id == e.results[0].id; });
        if (!framed && !s_at_depth && !e.detached && !given)
            bindResults(e, loc);
        if (e.seq && !s_at_depth && !framed)
            calls_[e.seq] = loc;
        if (brief_ && e.seq && !s_at_depth && !framed)
            lastCall_[loc.first] = {e.seq, e.target};
        if (oneOf(e.member, {"newcclosure", "newlclosure", "clonefunction"}) && !at(loc).results.empty())
            closures_[at(loc).results[0]] = loc;
        if (spawned >= 0 && e.callbackId) {
            callbackBody_[e.callbackId] = spawned;
            registrar_[e.callbackId] = inv;
            int run = newInvocation(spawned, inv);
            s_.bodies[spawned].spawned = true;
            current_[e.callbackId] = run;
            spawned_.emplace_back(run, e.callbackId);
            std::vector<Value> passed(e.args.begin() + std::min(passedFrom, e.args.size()), e.args.end());
            bindParams(run, spawned, "", passed);
        } else if (spawn && e.callbackId && fnIndex < e.args.size() && performs(e.args[fnIndex], e.callbackId)) {
            performed_.insert(e.callbackId);
        }
        if (spawn && e.callbackId && at(loc).results.empty())
            spawns_.push_back({loc, e.callbackId, spawned >= 0 ? e.args[fnIndex].id : 0});
    }

// by LeakD - leakd.fr
    static bool asksForOne(const Event& e) {
        return (e.member == "GetService" && e.receiver.type == Type::Instance && e.args.size() == 1) ||
               (e.receiver.type == Type::Nil && e.args.empty() && oneOf(e.target, {"getgenv", "getrenv", "gethui"}));
    }
    std::map<RefKey, std::set<int>> askedIn_;
    std::map<std::pair<int, RefKey>, bool> hasOutside_;
    bool heldOutside(const Event& e, int inv) {
        if (!brief_ || !asksForOne(e) || e.failed || e.detached || e.results.size() != 1 || !isReference(e.results[0]) || !e.results[0].id || triggers_.count(&e))
            return false;
        const RefKey key = refKey(e.results[0]);
        std::set<int>& where = askedIn_[key];
        bool outside = false;
        for (int i = inv; i > 0 && !outside;) {
            i = invs_[i].parent < i ? invs_[i].parent : 0;
            outside = where.count(i) != 0;
        }
        const int body = invs_[inv].body;
        if (body != 0 && hasOutside_.try_emplace({body, key}, outside).first->second && lookup(e.results[0], inv))
            return true;
        where.insert(inv);
        return false;
    }

    Expr memberOfTable(const Event& e, int inv) {
        Expr table = value(e.receiver, inv);
        if (table.op == Expr::Op::Table)
            return Expr::missing("value");
        return e.member.empty() ? table : Expr::field(std::move(table), e.member);
    }

    void outlive(const Event& e) {
        if (e.receiver.id)
            lastParam_.erase(refKey(e.receiver));
        for (const Value& a : e.args)
            if (a.id)
                lastParam_.erase(refKey(a));
    }

    bool answeredWithNothing(const Event& e) const {
        if (!oneOf(e.member, {"HttpGet", "HttpGetAsync", "HttpPost", "HttpPostAsync", "GetAsync", "PostAsync", "RequestAsync",
                                  "request", "http_request", "httpget"}))
            return false;
        for (const Value& a : e.args) {
            if (a.type == Type::String && simulated_.count(a.str))
                return true;
            for (const auto& [k, item] : a.entries)
                if (k.str == "Url" && simulated_.count(item.str))
                    return true;
        }
        return false;
    }

// leakd.fr
    bool socketWithoutSelf(const Event& e, int inv) {
        if (socket_ < 0 || !e.target.ends_with(":" + e.member) || e.receiver.type == Type::Userdata ||
            (e.member != "Send" && e.member != "Close"))
            return false;
        bool socketTarget = e.target == "WebSocket:" + e.member ||
                            (e.receiver.type != Type::Nil && e.receiver.type != Type::Instance &&
                                e.target == e.receiver.text + ":" + e.member);
        if (!socketTarget)
            return false;
        Stmt s;
        s.seq = e.seq;
        s.target = Expr::field(Expr::variable(socket_), e.member);
        s.target.note = "assumed";
        if (e.receiver.type != Type::Nil)
            s.args.push_back(value(e.receiver, inv));
        for (const Value& a : e.args)
            s.args.push_back(value(a, inv));
        nest(push(inv, std::move(s)));
        return true;
    }

    bool wrongSelf(const Event& e, int inv) {
        size_t colon = e.target.rfind(':');
        if (colon == std::string::npos || !isIdentifier(e.target.substr(colon + 1)))
            return false;
        std::string method = e.target.substr(colon + 1), type;
        bool object = e.receiver.type == Type::Instance || e.receiver.type == Type::Userdata;
        if (e.receiver.type == Type::Nil) {
            type = e.target.substr(0, colon);
            if (!e.args.empty() && e.args[0].type == Type::Userdata && e.args[0].text.starts_with(type))
                return false;
        } else {
            size_t open = e.message.find('('), space = e.message.find(" expected, got ");
            if (object || open == std::string::npos || space == std::string::npos || space < open)
                return false;
            type = e.message.substr(open + 1, space - open - 1);
            if (type == "userdata" && (method == "Match" || method == "MatchMany" || method == "Replace"))
                type = "RegexObject";
        }
        auto found = typed_.find(type);
        if (found == typed_.end())
            found = typed_.find(type + "Object");
        auto param = invs_[inv].paramTypes.find(type);
        if (found == typed_.end() && param == invs_[inv].paramTypes.end())
            return false;
        Stmt s;
        s.seq = e.seq;
        s.target = Expr::field(found != typed_.end() ? found->second : Expr::variable(param->second), method);
        if (e.receiver.type != Type::Nil)
            s.args.push_back(value(e.receiver, inv));
        for (const Value& a : e.args)
            s.args.push_back(value(a, inv));
        s.protect = true;
        s.direct = calledByPcall(e.message);
        s.note = "raised: " + commentText(e.message);
        Loc loc = push(inv, std::move(s));
        failures_[loc] = e.message;
        nest(loc);
        return true;
    }

// by Prostone
    void noYield(Stmt call, const Event& e, int inv) {
        int body = newBody(nullptr);
        registerBody(body, inv);
        Stmt refuse;
        refuse.kind = Stmt::Kind::Return;
        refuse.args.push_back(Expr::code("false"));
        s_.bodies[body].executed = true;
        s_.bodies[body].invocations.push_back({std::move(call), std::move(refuse)});
        Stmt s;
        s.seq = e.seq;
        s.target = dotted("table.sort");
        Expr two;
        two.op = Expr::Op::Table;
        for (double n : {2.0, 1.0}) {
            Expr none;
            none.op = Expr::Op::None;
            two.kids.push_back(std::move(none));
            two.kids.push_back(Expr::number(n));
        }
        s.args.push_back(std::move(two));
        s.args.push_back(Expr::function(body));
        s.protect = true;
        s.direct = true;
        s.note = "raised: " + commentText(e.message);
        nest(push(inv, std::move(s)));
    }

    static bool calledByPcall(const std::string& message) {
        return message != "thread" && stripPosition(message) == std::string_view(message);
    }

    static bool ranOutOfHeap(const Event& e) {
        if (!stripPosition(e.message).ends_with("not enough memory"))
            return false;
        return std::all_of(e.args.begin(), e.args.end(), [](const Value& v) {
            return (!v.truncated || (v.type == Type::String && v.length < 1 << 20)) && v.levels == 0 && !(v.type == Type::Number && std::abs(v.number) >= 1e6);
        });
    }

    static int stackDepth(const Event& e) {
        if (!oneOf(e.member, {"getconstants", "getconstant", "setconstant", "getupvalues", "getupvalue", "setupvalue",
                                 "getprotos", "getproto", "getinfo", "getstack", "setstack", "setstackhidden", "setname",
                                 "setinfo", "getcallstack"}) ||
            e.args.empty() || e.args[0].type != Type::Number)
            return 0;
        double level = e.args[0].number;
        if (level < 1 || level > 8 || level != int(level) ||
            (e.failed && (e.message.find("level") != std::string::npos ||
                             e.message.find("failed to get function") != std::string::npos ||
                             e.message.find("Lua function expected") != std::string::npos)))
            return 0;
        if (size_t at = e.message.find("argument #"); e.failed && at != std::string::npos &&
                                                      at + 10 < e.message.size() && e.message[at + 10] != '1')
            return 0;
        return int(level) - (e.failed && calledByPcall(e.message) ? 1 : 0);
    }

// made by Prostone - leakd.fr
    bool stackFrame(Stmt& s, const Event& e, int inv) {
        bool set = e.member == "setstack";
        if (!set && e.member != "getstack")
            return false;
        if (e.args.empty() || e.args[0].type != Type::Number || e.args[0].number != 1)
            return false;
        if (e.failed && (e.message.find("level") != std::string::npos ||
                            e.message.find("Lua function expected") != std::string::npos))
            return false;
        std::map<size_t, Expr> held;
        auto index = [&](double n) { return n >= 1 && n <= 200 ? size_t(n) : 0; };
        size_t at = e.args.size() > 1 && e.args[1].type == Type::Number ? index(e.args[1].number) : 0;
        if (set) {
            size_t expected = e.message.find("(");
            if (!at || e.args.size() < 3)
                return false;
            if (!e.failed)
                held[at] = value(e.args[2], inv);
            else if (expected != std::string::npos) {
                std::string type = e.message.substr(expected + 1, e.message.find(' ', expected + 1) - expected - 1);
                held[at] = Expr::code(type == "string" ? "\"\"" : type == "number" ? "0" : type == "boolean" ? "false"
                                      : type == "table" ? "{}" : type == "function" ? "print" : "nil");
            }
        } else if (at && !e.results.empty()) {
            held[at] = value(e.results[0], inv);
        } else if (!at && !e.results.empty() && e.results[0].type == Type::Table) {
            for (const auto& [k, item] : e.results[0].entries)
                if (k.type == Type::Number && index(k.number))
                    held[index(k.number)] = value(item, inv);
        }
        if (held.empty())
            return false;
        for (size_t i = 1; i <= held.rbegin()->first; ++i)
            s.frame.push_back(held.count(i) ? held[i] : Expr::code("nil"));
        return true;
    }

    void stackBelow(Stmt& s, const Event& e, int inv) {
        if (e.member != "setstack" || e.args.size() < 3 || e.args[0].type != Type::Number || e.args[1].type != Type::Number)
            return;
        const double level = e.args[0].number, at = e.args[1].number;
        const auto refused = [&](const char* why) { return e.failed && e.message.find(why) != std::string::npos; };
        const bool type = refused("type mismatch"), native = refused("level points to cclosure");
        if (level < 2 || level > 8 || level != std::floor(level) || at < 1 || at > 200 || at != std::floor(at) || (e.failed && !type && !native && !refused("index out of range")))
            return;
        s.depth = int(level) - (e.failed && calledByPcall(e.message) ? 1 : 0) - native;
        s.underNative = native && s.depth > 0;
        if (e.failed && !type)
            return;
        for (int i = 1; i < int(at); ++i)
            s.frame.push_back(Expr::code("nil"));
        s.frame.push_back(type ? Expr::code(e.args[2].type == Type::Table ? "0" : "{}") : value(e.args[2], inv));
    }

// LeakD Env Logger
    void cancelled(Stmt& cancel, const Value& thread, size_t index, int inv) {
        std::vector<size_t> idle, observable, done;
        for (size_t i = 0; i < spawns_.size(); ++i) {
            auto last = lastOfScope_.find(spawns_[i].callback);
            if (last == lastOfScope_.end()) {
                idle.push_back(i);
                if (actingFunctions_.count(spawns_[i].function))
                    observable.push_back(i);
            } else if (last->second < index) {
                done.push_back(i);
            }
        }
        const std::vector<size_t>& found = observable.size() == 1 ? observable : idle.empty() ? done : idle;
        if (found.size() == 1) {
            Loc loc = spawns_[found[0]].loc;
            int var = s_.newVar("thread");
            at(loc).results = {var};
            bind(refKey(thread), var);
            cancel.args = {Expr::variable(var)};
            cancel.note = "assumed";
            spawns_.erase(spawns_.begin() + found[0]);
            return;
        }
        cancel.args = {Expr::variable(standInThread(thread, inv))};
        cancel.note = "unknown thread";
    }

    void bindParams(int inv, int body, const std::string& signal, const std::vector<Value>& values) {
        for (size_t i = 0; i < std::min(values.size(), kMaxParams); ++i) {
            const Value& v = values[i];
            if (s_.bodies[body].params.size() <= i)
                s_.bodies[body].params.push_back(s_.newVar(paramHint(signal, i, v), false));
            int var = s_.bodies[body].params[i];
            noteTold(inv, var, {}, v);
            if (isReference(v)) {
                invs_[inv].params[refKey(v)] = var;
                lastParam_[refKey(v)] = {inv, var};
                if (v.type == Type::Userdata && !v.text.empty())
                    invs_[inv].paramTypes[v.text] = var;
            } else if (v.type == Type::String && !v.str.empty() && !v.truncated) {
                invs_[inv].paramStrings[v.str] = var;
            } else if (v.type == Type::Number) {
                auto& numbers = s_.bodies[body].numbers;
                numbers.resize(std::max(numbers.size(), invs_[inv].index + 1));
                numbers[invs_[inv].index][var] = v.number;
                if (v.number != 0 && v.number != 1 && v.number != -1)
                    invs_[inv].paramNumbers[v.number] = var;
            }
        }
    }

// by LeakD
    int where(const Event& e, size_t index) {
        uint32_t scope = e.scope;
        if (const auto in = inner_.find(scope); in != inner_.end() && !in->second.empty())
            return current_[in->second.back()];
        if (isGlobalWrite(e)) {
            if (!open_.empty() && scope != open_.back())
                scope = open_.back();
            else if (open_.empty() && lastScope_ != scope && !callFollows(index, scope))
                scope = lastScope_;
        }
        if (!scope)
            return 0;
        if (auto it = current_.find(scope); it != current_.end())
            return it->second;
        return open_.empty() ? 0 : current_[open_.back()];
    }

    bool callFollows(size_t index, uint32_t scope) const {
        for (size_t j = index + 1; j < events_.size() && j < index + 64; ++j) {
            const Event& c = events_[j];
            if (c.kind == Kind::Get || c.kind == Kind::String || isGlobalWrite(c))
                continue;
            return (c.kind == Kind::Call || c.kind == Kind::Output) && c.scope == scope;
        }
        return false;
    }

    void nameAfter(int var, const std::string& name, const std::string& className) {
        std::string_view stem = name;
        while (!stem.empty() && stem.back() >= '0' && stem.back() <= '9')
            stem.remove_suffix(1);
        if (stem.empty() || stem.size() > 30)
            return;
        std::string base = identifierFrom(stem, "");
        if (base.size() < 2)
            return;
        static constexpr std::pair<std::string_view, std::string_view> kinds[] = {{"TextButton", "Button"},
            {"ImageButton", "Button"}, {"TextLabel", "Label"}, {"ImageLabel", "Image"}, {"TextBox", "Box"}, {"Frame", "Frame"},
            {"ScrollingFrame", "Frame"}, {"ScreenGui", "Gui"}, {"RemoteEvent", "Remote"}, {"RemoteFunction", "Remote"}};
        for (const auto& [type, suffix] : kinds) {
            std::string lower;
            for (char c : base)
                lower += char(std::tolower(static_cast<unsigned char>(c)));
            std::string tail;
            for (char c : suffix)
                tail += char(std::tolower(static_cast<unsigned char>(c)));
            if (className == type && !lower.ends_with(tail))
                base += suffix;
        }
        renames_.emplace_back(var, std::move(base));
    }

// Discord: prostone_hel - leakd.fr
    void renameCreated() {
        for (const Said& said : texts_)
            nameAfter(said.var, said.words, said.cls);
        std::set<int> named;
        for (auto* names : {&controlNames_, &renames_})
            for (auto& [var, name] : *names)
                if ((names == &controlNames_ || createdHints_[s_.vars[var].hint] > 1) && named.insert(var).second)
                    s_.vars[var].hint = std::move(name);
    }

    bool writeMayRaise(const Event& e, const Value& v, const api::Class* cls, const api::Member* member) const {
        if (!cls)
            return false;
        if (!member || (member->kind == api::MemberKind::Property && (member->flags & api::kReadOnly)))
            return true;
        if (e.member == "Parent" && (isService(cls->name) || destroyed_.count(e.receiver.id) ||
                                        (v.type == Type::Instance && v.id == e.receiver.id)))
            return true;
        if (member->kind != api::MemberKind::Property)
            return false;
        bool plain = v.type == Type::Number || v.type == Type::Boolean || v.type == Type::String;
        std::string_view type = member->type.name;
        if (member->type.category == api::TypeCategory::Class)
            return plain;
        return member->type.category == api::TypeCategory::DataType && plain && type != "Content" && type != "ContentId";
    }

    bool readsGlobal(const Expr& path, const std::string& key) const {
        if (path.op == Expr::Op::Field && path.text == key && !path.kids.empty()) {
            const Expr& base = path.kids[0];
            if ((base.op == Expr::Op::Var && genvVars_.count(base.var)) ||
                (base.op == Expr::Op::Code && base.text == "getgenv()"))
                return true;
        }
        return std::any_of(path.kids.begin(), path.kids.end(), [&](const Expr& kid) { return readsGlobal(kid, key); });
    }

    bool usedFrom(size_t index, const RefKey& key) {
        if (lastUses_.empty()) {
            std::unordered_map<const log::Entries::Held*, size_t> shared;
            auto use = [&](const Value& v, size_t i) {
                if (v.id)
                    lastUses_[refKey(v)] = std::max(lastUses_[refKey(v)], i);
            };
            auto within = [&](const log::Entries& entries, size_t i) {
                for (const auto& [k, item] : entries) {
                    use(k, i);
                    use(item, i);
                }
            };
            std::unordered_map<const log::Entries::Held*, const log::Entries*> held;
            for (size_t i = 0; i < events_.size(); ++i) {
                use(events_[i].receiver, i);
                for (const std::vector<Value>* values : {&events_[i].args, &events_[i].results})
                    for (const Value& v : *values) {
                        use(v, i);
                        if (v.entries.held() && v.entries.held()->uses > 1) {
                            shared[v.entries.held()] = i;
                            held[v.entries.held()] = &v.entries;
                        } else {
                            within(v.entries, i);
                        }
                    }
            }
            for (const auto& [contents, last] : shared)
                within(*held[contents], last);
            lastUses_.try_emplace(RefKey{Type::Nil, 0}, 0);
        }
        const auto last = lastUses_.find(key);
        return last != lastUses_.end() && last->second >= index;
    }

// by LeakD - leakd.fr
    void keepOverwritten(const std::string& key, size_t index, int inv) {
        std::vector<std::pair<RefKey, Expr>> stale;
        for (auto& [ref, path] : entries_.written())
            if (readsGlobal(path, key))
                stale.emplace_back(ref, std::move(path));
        for (auto& [ref, path] : stale) {
            if (entries_.count(ref) && usedFrom(index + 1, ref))
                bind(ref, define(std::move(path), identifierFrom("original " + key, "original"), inv));
            else
                entries_.erase(ref);
        }
    }

    void set(const Event& e, size_t index) {
        int inv = where(e, index);
        Stmt s;
        s.kind = Stmt::Kind::Assign;
        s.seq = e.seq;
        Value v = e.args.empty() ? Value() : e.args[0];
        if (e.receiver.type == Type::Nil) {
            std::string_view name = e.target;
            std::string table;
            for (std::string_view prefix : {"_G.", "shared."})
                if (name.starts_with(prefix)) {
                    table = prefix.substr(0, prefix.size() - 1);
                    name.remove_prefix(prefix.size());
                    break;
                }
            std::string key(name);
            if (table.empty())
                keepOverwritten(key, index, inv);
            bool expression = key.size() > 2 && key.front() == '[' && key.back() == ']';
            Expr k = expression ? datatypeExpr(key.substr(1, key.size() - 2)) : Expr::string(key);
            Expr base = !table.empty() ? Expr::code(table)
                        : genvVar_ >= 0 ? Expr::variable(genvVar_)
                                        : Expr::code("getgenv()");
            if (!expression && isIdentifier(key)) {
                s.target = Expr::field(std::move(base), key);
            } else if (k.unknown) {
                comment(inv, "not rebuilt: " + commentText(e.target));
                return;
            } else {
                s.target = Expr::index(std::move(base), std::move(k));
            }
            s.args.push_back(value(v, inv));
        } else {
            Expr target = value(e.receiver, inv);
            if (target.unknown) {
                comment(inv, "not rebuilt: " + commentText(e.target, 120));
                return;
            }
            if (v.type == Type::Function && e.member.starts_with("On")) {
                int body = newBody(&v);
                registerBody(body, inv);
                name(body, v);
                callbackTargets_[e.target] = body;
                callbackMembers_[{e.receiver.id, e.member}] = body;
                if (e.member == "OnInvoke")
                    invokeBodies_[e.receiver.id] = body;
                s.args.push_back(Expr::function(body));
            } else {
                s.args.push_back(value(v, inv));
            }
            seenWrite(e, v);
            if (e.member == "Name" && v.type == Type::String && target.op == Expr::Op::Var && created_.erase(target.var))
                nameAfter(target.var, v.str, e.receiver.str);
            size_t dot = e.receiver.type == Type::Userdata ? e.member.find('.') : std::string::npos;
            if (dot != std::string::npos)
                target = Expr::field(std::move(target), e.member.substr(0, dot));
            s.target = Expr::field(std::move(target), dot == std::string::npos ? e.member : e.member.substr(dot + 1));
            const api::Class* cls = e.receiver.type == Type::Instance ? api::findClass(e.receiver.str) : nullptr;
            const api::Member* member = cls ? cls->findMember(e.member) : nullptr;
            if (e.failed || writeMayRaise(e, v, cls, member)) {
                s.protect = true;
                s.note = e.failed ? "raised" : "may raise";
            }
        }
        Loc loc = push(inv, std::move(s));
        if (s_.bodies[invs_[inv].body].hook)
            forwarded_[loc] = &e;
        nest(loc);
    }

// leakd.fr
    static const Value* boundFunction(const Event& e) {
        if (oneOf(e.member, {"BindAction", "BindActionAtPriority", "BindToRenderStep"}))
            for (const Value& a : e.args)
                if (a.type == Type::Function)
                    return &a;
        return nullptr;
    }

    void name(int body, const Value& fn) {
        if (meaningfulName(fn.text))
            s_.bodies[body].keepName = true;
    }

    void connect(const Event& e, size_t index) {
        int inv = where(e, index);
        if (const Value* fn = boundFunction(e)) {
            if (performs(*fn, e.callbackId)) {
                performed_.insert(e.callbackId);
                return;
            }
            int body = newBody(scriptFunction(*fn));
            registerBody(body, inv);
            name(body, *fn);
            callbackBody_[e.callbackId] = body;
            registrar_[e.callbackId] = inv;
            signalName_[e.callbackId] = e.member;
            return;
        }
        Stmt s;
        s.seq = e.seq;
        if (e.receiver.type == Type::Table && !e.target.ends_with(":" + e.member)) {
            s.target = memberOfTable(e, inv);
        } else {
            s.target = value(e.receiver, inv);
            s.method = e.member.empty() ? "Connect" : e.member;
        }
        Path path = parsePath(e.receiver.text);
        std::string signal = path.names.empty() ? std::string() : path.names.back();
        auto handler = std::find_if(e.args.begin(), e.args.end(), [](const Value& a) { return a.type == Type::Function; });
        if (handler == e.args.end())
            handler = e.args.begin();
        for (auto a = e.args.begin(); a != handler; ++a)
            s.args.push_back(value(*a, inv));
        if (!e.args.empty() && performs(*handler, e.callbackId)) {
            performed_.insert(e.callbackId);
            s.args.push_back(value(*handler, inv));
        } else {
            int body = newBody(e.args.empty() ? nullptr : scriptFunction(*handler));
            registerBody(body, inv);
            if (!e.args.empty())
                name(body, *handler);
            if (s_.bodies[body].hint == "callback" && !signal.empty())
                s_.bodies[body].hint = identifierFrom("on " + signal, "callback");
            callbackBody_[e.callbackId] = body;
            registrar_[e.callbackId] = inv;
            signalName_[e.callbackId] = signal;
            s.args.push_back(Expr::function(body));
        }
        if (handler != e.args.end())
            for (auto a = handler + 1; a != e.args.end(); ++a)
                s.args.push_back(value(*a, inv));
        if (s.target.unknown) {
            comment(inv, "not rebuilt: " + commentText(e.receiver.text));
            return;
        }
        if (screen_)
            if (std::string control = screen_->controlOf(e.callbackId); !control.empty())
                s.lead.push_back(control);
        if (e.failed) {
            s.protect = true;
            s.note = "raised: " + commentText(e.message);
            nest(push(inv, std::move(s)));
            return;
        }
        Loc loc = push(inv, std::move(s));
        nest(loc);
        int var = s_.newVar("connection");
        if (!e.results.empty() && e.results[0].id)
            bind(refKey(e.results[0]), var);
        connectionVar_[e.callbackId] = var;
        at(loc).results = {var};
    }

// by Prostone
    void disconnect(const Event& e, size_t index) {
        int inv = where(e, index);
        Stmt s;
        s.seq = e.seq;
        s.method = "Disconnect";
        if (auto it = connectionVar_.find(e.callbackId); it != connectionVar_.end())
            s.target = Expr::variable(it->second);
        else if (auto x = lookup(e.receiver, inv))
            s.target = *x;
        else {
            comment(inv, "a connection was disconnected");
            return;
        }
        nest(push(inv, std::move(s)));
    }

    void enter(const Event& e, size_t index) {
        uint32_t cb = e.callbackId;
        int outer = open_.empty() ? 0 : current_[open_.back()];
        if (!callbackBody_.count(cb) && e.target == "OnInvoke") {
            const Event* call = nullptr;
            if (auto it = pendingInvokes_.find(e.receiver.id); e.receiver.id && it != pendingInvokes_.end()) {
                call = it->second;
                pendingInvokes_.erase(it);
            } else {
                call = invokeOf(index);
            }
            uint64_t function = e.receiver.id ? e.receiver.id : call ? call->receiver.id : 0;
            if (auto it = invokeBodies_.find(function); call && it != invokeBodies_.end()) {
                callbackBody_[cb] = it->second;
                registrar_[cb] = bodyRegistrar_[it->second];
                signalName_[cb] = "OnInvoke";
                invokes_[cb] = call;
            }
        }
        if (!callbackBody_.count(cb) && e.receiver.type == Type::Instance) {
            std::string member = e.target.substr(e.target.rfind('.') + 1);
            if (auto it = callbackMembers_.find({e.receiver.id, member}); it != callbackMembers_.end()) {
                callbackBody_[cb] = it->second;
                registrar_[cb] = bodyRegistrar_[it->second];
                signalName_[cb] = member;
            }
        }
        if (!callbackBody_.count(cb))
            if (auto it = callbackTargets_.find(e.target); it != callbackTargets_.end()) {
                callbackBody_[cb] = it->second;
                registrar_[cb] = bodyRegistrar_[it->second];
                signalName_[cb] = it->first.substr(it->first.rfind('.') + 1);
            }
        auto found = callbackBody_.find(cb);
        if (found == callbackBody_.end()) {
            comment(outer, "ran " + commentText(e.target.empty() ? "a callback" : e.target, 80));
            silent_[cb] = outer;
            return;
        }
        int body = found->second;
        const std::string signal = signalName_[cb];
        if (!e.results.empty() && e.results[0].type == Type::Number)
            s_.bodies[body].invocations.resize(s_.bodies[body].invocations.size() + size_t(std::clamp(e.results[0].number, 0.0, 1e6)));
        int run = newInvocation(body, registrar_[cb]);
        bindParams(run, body, signal, e.args);
        Body& b = s_.bodies[body];
        b.executed = true;
        (e.synthetic && !e.game ? b.explored : b.observed) = true;
        b.synthetic.resize(std::max(b.synthetic.size(), invs_[run].index + 1));
        b.synthetic[invs_[run].index] = e.synthetic && !e.game;
        b.began.resize(std::max(b.began.size(), invs_[run].index + 1));
        b.began[invs_[run].index] = ++entered_;
        if (b.hook && b.metamethod) {
            size_t at = invs_[run].index;
            b.cases.resize(std::max(b.cases.size(), at + 1));
            b.synthetic.resize(std::max(b.synthetic.size(), b.cases.size()));
            bool namecall = signal == "__namecall";
            b.cases[at] = namecall ? e.message
                          : e.args.size() > 1 && e.args[1].type == Type::String && !e.args[1].truncated ? e.args[1].str
                                                                                                       : std::string();
            b.synthetic[at] = e.synthetic && !e.game;
            aboutRun(b, at, e.game, e.args.empty() ? 0 : int(e.args.size()) - 1);
        }
        current_[cb] = run;
        active_[cb].push_back(run);
        if (b.hook) {
            const Event* call = triggerOf(index);
            if (call && call->kind == Kind::Get)
                hookedReads_.insert(call);
            if (!call && !e.synthetic)
                trigger(e, body, outer);
            if (call)
                triggers_.emplace(call, body);
            hookRuns_[cb].push_back({run, call, e.message, e.args, index});
        }
        open_.push_back(cb);
    }

// made by Prostone - leakd.fr
    static void aboutRun(Body& b, size_t at, bool game, int passed) {
        b.game.resize(std::max(b.game.size(), at + 1));
        b.callers.resize(std::max(b.callers.size(), at + 1), -1);
        b.passed.resize(std::max(b.passed.size(), at + 1));
        b.game[at] = game;
        b.passed[at] = passed;
        b.sawGame = b.sawGame || game;
    }

    bool gameError(const Event& e, int inv) {
        if (auto it = callbackBody_.find(e.scope); e.scope && it != callbackBody_.end() && s_.bodies[it->second].hook &&
                                                   s_.bodies[it->second].metamethod &&
                                                   std::find(open_.begin(), open_.end(), e.scope) == open_.end()) {
            int run = newInvocation(it->second, registrar_[e.scope]);
            Body& b = s_.bodies[it->second];
            size_t at = invs_[run].index;
            b.executed = b.observed = true;
            b.cases.resize(std::max(b.cases.size(), at + 1));
            b.synthetic.resize(std::max(b.synthetic.size(), b.cases.size()));
            aboutRun(b, at, true, 0);
            Stmt s;
            s.seq = e.seq;
            raiseAgain(s, e.message);
            push(run, std::move(s));
            return true;
        }
        if (e.scope || e.results.empty())
            return false;
        std::string_view where = e.results[0].str;
        for (std::string_view script : {".PlayerScripts.PlayerModule", ".PlayerScripts.RbxCharacterSounds'", ".Animate'"})
            if (where.starts_with("Script '") && where.substr(0, where.find('\n')).find(script) != std::string_view::npos) {
                if (gameErrors_.insert(e.message).second)
                    comment(inv, "game script error: " + commentText(e.message));
                return true;
            }
        return false;
    }
    std::set<std::string> gameErrors_;

    const Event* invokeOf(size_t index) const {
        uint32_t cb = events_[index].callbackId;
        for (size_t i = index + 1; i < events_.size() && i < index + 100'000; ++i) {
            const Event& c = events_[i];
            if (c.kind == Kind::Call && c.member == "Invoke" && c.scope != cb && c.receiver.type == Type::Instance &&
                (!events_[index].receiver.id || c.receiver.id == events_[index].receiver.id))
                return &c;
        }
        return nullptr;
    }

// LeakD Env Logger
    void raise(int inv, const std::string& message) {
        Block& b = block(inv);
        if (!b.empty()) {
            auto failed = failures_.find({inv, b.size() - 1});
            if (failed != failures_.end() && stripPosition(message).ends_with(stripPosition(failed->second))) {
                b.back().protect = false;
                return;
            }
        }
        Stmt s;
        raiseAgain(s, message);
        if (!b.empty() && b.back().kind == Stmt::Kind::Call && !b.back().protect && sameExpr(b.back().target, s.target) && b.back().note == s.note &&
            b.back().args.size() == s.args.size() && std::equal(s.args.begin(), s.args.end(), b.back().args.begin(), [](const Expr& a, const Expr& c) { return sameExpr(a, c); }))
            return;
        push(inv, std::move(s));
    }

    void endInvoke(uint32_t cb) {
        auto it = invokes_.find(cb);
        if (it == invokes_.end())
            return;
        const Event* call = it->second;
        invokes_.erase(it);
        if (auto later = returns_.find(call->seq); later != returns_.end())
            call = &events_[later->second];
        auto run = current_.find(cb);
        if (run != current_.end() && call->failed)
            raise(run->second, call->message);
        if (run == current_.end() || call->failed || call->results.empty())
            return;
        Stmt s;
        s.kind = Stmt::Kind::Return;
        for (const Value& r : call->results)
            s.args.push_back(value(r, run->second));
        push(run->second, std::move(s));
    }

    const Event* triggerOf(size_t index) const {
        const Event& enter = events_[index];
        if (enter.game)
            return nullptr;
        size_t i = std::min({leaveOf_[index], index + 100'000, events_.size()});
        for (++i; i < events_.size(); ++i) {
            const Event& c = events_[i];
            if (c.kind == Kind::String || (c.kind == Kind::Get && !enter.target.ends_with(".__index")))
                continue;
            bool direct = enter.synthetic && c.synthetic && c.kind == Kind::Call && c.target.starts_with("getrawmetatable(") &&
                          c.target.ends_with(enter.target.substr(std::min(enter.target.size(), enter.target.rfind('.'))));
            bool match = direct                                  ? true
                         : enter.target.ends_with(".__namecall") ? c.kind == Kind::Call && c.member == enter.message
                         : enter.target.ends_with(".__index")    ? c.kind == Kind::Get
                         : enter.target.ends_with(".__newindex") ? c.kind == Kind::Set
                                                                 : c.kind == Kind::Call && c.target == enter.target;
            return match ? &c : nullptr;
        }
        return nullptr;
    }

// by LeakD
    const Event* answerOf(Loc loc) const {
        auto made = forwarded_.find(loc);
        if (made == forwarded_.end())
            return nullptr;
        auto later = made->second->seq ? returns_.find(made->second->seq) : returns_.end();
        return later != returns_.end() ? &events_[later->second] : made->second;
    }

    void endHookRun(uint32_t cb, int body, size_t end) {
        auto it = hookRuns_.find(cb);
        if (it == hookRuns_.end() || it->second.empty())
            return;
        auto ended = std::find_if(it->second.begin(), it->second.end(), [&](const HookRun& run) { return run.run == current_[cb]; });
        if (ended == it->second.end())
            ended = std::prev(it->second.end());
        HookRun hr = std::move(*ended);
        it->second.erase(ended);
        recent_.erase(hr.run);
        const Body& b = s_.bodies[body];
        if (b.oldVar < 0)
            return;
        useOriginal(hr, b, body);
        forwardArguments(hr, b);
        dotCalls(hr.run);
        if (hr.trigger && hr.trigger->failed) {
            if (events_[hr.start].synthetic && !events_[hr.start].game)
                explorersErrors_.emplace(body, invs_[hr.run].index);
            raise(hr.run, hr.trigger->message);
            return;
        }
        if (!hr.trigger && events_[hr.start].synthetic) {
            const Event& leave = events_[end];
            Block& run = block(hr.run);
            if (leave.failed || leave.kind != Kind::Leave || (!run.empty() && forwards(run.back(), b)))
                return;
            bool read = false;
            for (size_t i = hr.start + 1; b.event == "__index" && !read && i < end && hr.args.size() > 1; ++i)
                read = events_[i].kind == Kind::Get && events_[i].scope == cb && events_[i].member == hr.args[1].str &&
                       events_[i].receiver.id == hr.args[0].id;
            read = read || (b.stacked && events_[hr.start].game);
            if (!read && leave.results.empty())
                return;
            Stmt s;
            s.kind = Stmt::Kind::Return;
            if (read) {
                passedRead(hr, b);
                s.var = b.oldVar;
                s.args = {Expr::variable(b.params[0]), Expr::code("...")};
            } else {
                for (const Value& r : leave.results)
                    s.args.push_back(value(r, hr.run));
            }
            push(hr.run, std::move(s));
            return;
        }
        if (hr.trigger && hr.trigger->results.empty() && (hr.trigger->kind == Kind::Call || b.event == "__newindex")) {
            Block& run = block(hr.run);
            if (const Event* answer = run.empty() ? nullptr : answerOf({hr.run, run.size() - 1}); answer && !answer->results.empty()) {
                run.back().swallowed = true;
                return;
            }
            if (!run.empty() && forwards(run.back(), b)) {
                run.back().kind = Stmt::Kind::Return;
                run.back().var = b.oldVar;
                run.back().results.clear();
            }
            return;
        }
        if (!hr.trigger || hr.trigger->results.empty() ||
            (hr.trigger->kind != Kind::Call && hr.trigger->kind != Kind::Get))
            return;
        const bool read = hr.trigger->kind == Kind::Get || (b.event == "__index" && hr.trigger->target.starts_with("getrawmetatable("));
        if (read && (isReference(hr.trigger->results[0]) || readThrough(hr, end))) {
            passedRead(hr, b);
            Stmt s;
            s.kind = Stmt::Kind::Return;
            s.var = b.oldVar;
            if (!b.params.empty())
                s.args.push_back(Expr::variable(b.params[0]));
            s.args.push_back(Expr::code("..."));
            push(hr.run, std::move(s));
            return;
        }
        Block& run = block(hr.run);
        if (!run.empty() && run.back().kind == Stmt::Kind::Call && run.back().method.empty() &&
            run.back().target.op == Expr::Op::Var && run.back().target.var == b.oldVar && !run.back().protect) {
            const std::vector<Value>& given = hr.trigger->results;
            const Event* answer = answerOf({hr.run, run.size() - 1});
            if (answer && answer->results.size() == given.size() &&
                std::equal(given.begin(), given.end(), answer->results.begin(),
                    [](const Value& a, const Value& b) { return sameValue(a, b); })) {
                run.back().kind = Stmt::Kind::Return;
                run.back().var = b.oldVar;
                run.back().results.clear();
                return;
            }
        }
        Stmt s;
        s.kind = Stmt::Kind::Return;
        for (const Value& r : hr.trigger->results)
            s.args.push_back(value(r, hr.run));
        push(hr.run, std::move(s));
    }

// Discord: prostone_hel - leakd.fr
    void endOpenHooks() {
        for (auto& [cb, runs] : hookRuns_) {
            auto body = callbackBody_.find(cb);
            if (body == callbackBody_.end() || s_.bodies[body->second].oldVar < 0)
                continue;
            const Body& b = s_.bodies[body->second];
            for (const HookRun& hr : runs) {
                useOriginal(hr, b, body->second);
                forwardArguments(hr, b);
                dotCalls(hr.run);
                Block& run = block(hr.run);
                if (!run.empty() && forwards(run.back(), b)) {
                    run.back().kind = Stmt::Kind::Return;
                    run.back().var = b.oldVar;
                    run.back().results.clear();
                } else if (b.metamethod && !b.params.empty() && (run.empty() || !run.back().suspended)) {
                    Stmt s;
                    s.kind = Stmt::Kind::Return;
                    s.var = b.oldVar;
                    s.args = {Expr::variable(b.params[0]), Expr::code("...")};
                    push(hr.run, std::move(s));
                }
            }
        }
        hookRuns_.clear();
    }

    void dotCalls(int inv) {
        if (!namecallHooked_)
            return;
        Block& run = block(inv);
        for (size_t i = 0; i < run.size(); ++i) {
            Stmt& s = run[i];
            auto made = forwarded_.find({inv, i});
            if (s.kind != Stmt::Kind::Call || s.method.empty() || made == forwarded_.end() || triggers_.count(made->second) ||
                (made->second->receiver.type != Type::Instance && !log::calledAsMethod(*made->second)))
                continue;
            s.args.insert(s.args.begin(), s.target);
            s.target = Expr::field(std::move(s.target), s.method);
            s.method.clear();
        }
    }

    bool readThrough(const HookRun& hr, size_t end) const {
        const Value& result = hr.trigger->results[0];
        if (hr.args.size() < 2 || hr.args[1].type != Type::String)
            return false;
        for (size_t i = hr.start + 1; i < end && i < hr.start + 1000; ++i) {
            const Event& c = events_[i];
            if (c.kind == Kind::Get && c.member == hr.args[1].str && c.receiver.id == hr.args[0].id && !c.results.empty() &&
                sameValue(c.results[0], result))
                return true;
        }
        return false;
    }

// by LeakD - leakd.fr
    void passedRead(const HookRun& hr, const Body& b) {
        Block& run = block(hr.run);
        for (size_t i = run.size(); i-- > 0;) {
            Stmt& s = run[i];
            if (s.kind == Stmt::Kind::Comment || s.removed)
                continue;
            if (s.kind == Stmt::Kind::Define && s.keep && s.args[0].op == Expr::Op::Invoke && s.args[0].kids.size() == 3 &&
                hr.args.size() > 1 && !b.params.empty() && s.args[0].kids[1].op == Expr::Op::Var &&
                s.args[0].kids[1].var == b.params[0] && s.args[0].kids[2].text == hr.args[1].str) {
                s.keep = false;
                s.read = true;
            }
            return;
        }
    }

    static bool forwards(const Stmt& s, const Body& b) {
        return s.kind == Stmt::Kind::Call && s.method.empty() && !s.protect && s.target.op == Expr::Op::Var &&
               s.target.var == b.oldVar && !s.args.empty() && s.args.back().op == Expr::Op::Code && s.args.back().text == "...";
    }

    void forwardArguments(const HookRun& hr, const Body& b) {
        size_t own = b.metamethod ? 1 : 0;
        if (hr.args.size() < own + (b.metamethod ? 1 : 0))
            return;
        size_t count = hr.args.size() - own;
        Block& run = block(hr.run);
        for (size_t i = 0; i < run.size(); ++i) {
            Stmt& s = run[i];
            auto made = forwarded_.find({hr.run, i});
            if (made == forwarded_.end() || (s.kind != Stmt::Kind::Call && s.kind != Stmt::Kind::Return))
                continue;
            const Event& event = *made->second;
            if (event.args.size() < count || s.args.size() < count ||
                (!s.args.empty() && s.args.back().op == Expr::Op::Code && s.args.back().text == "..."))
                continue;
            if (!std::equal(hr.args.begin() + own, hr.args.end(), event.args.end() - count,
                    [](const Value& x, const Value& y) { return sameValue(x, y); }))
                continue;
            if (count < 2) {
                if (!b.metamethod && s.kind == Stmt::Kind::Call)
                    s.tail = int(count);
                continue;
            }
            s.args.resize(s.args.size() - count);
            s.args.push_back(Expr::code("..."));
        }
    }

// leakd.fr
    void trigger(const Event& e, int body, int outer) {
        auto it = hooked_.find(body);
        if (it == hooked_.end() || s_.bodies[body].metamethod) {
            comment(outer, "the hook ran");
            return;
        }
        Stmt s;
        s.target = it->second;
        for (const Value& a : e.args)
            s.args.push_back(value(a, outer));
        s.note = "runs the hook";
        if (!s.target.unknown)
            push(outer, std::move(s));
    }

    std::map<int, Expr> hooked_;

    void remakeMetatable(const Event& e, int inv) {
        if (e.args.size() < 2 || e.args[1].type != Type::String || !e.args[1].str.starts_with("__"))
            return;
        const Value& object = e.args[0];
        if (object.type != Type::Table || isKnownTable(object.text) || !object.id || refs_.count(refKey(object)) ||
            lookupNamed(object, inv) || entries_.count(refKey(object)))
            return;
        static constexpr std::string_view kNotFunction = "invalid argument #1 (function expected, got ";
        std::optional<Expr> entry;
        if (!e.results.empty() && e.results[0].type == Type::String && e.results[0].str.starts_with(kNotFunction)) {
            std::string_view type = std::string_view(e.results[0].str).substr(kNotFunction.size());
            entry = Expr::code(type == "number)" ? "0" : type == "string)" ? "\"\"" : type == "boolean)" ? "true" : "{}");
        } else if (!e.failed) {
            entry = Expr::function(-1);
            entry->note = "unknown code";
        } else if (e.message.find("(invalid metamethod)") == std::string::npos) {
            return;
        }
        Expr made;
        made.op = Expr::Op::Construct;
        made.text = "setmetatable";
        made.kids.push_back(table(object, inv, 1));
        Expr meta;
        meta.op = Expr::Op::Table;
        if (entry) {
            meta.kids.push_back(Expr::string(e.args[1].str));
            meta.kids.push_back(std::move(*entry));
        }
        made.kids.push_back(std::move(meta));
        made.note = "had a metatable";
        int var = define(std::move(made), "object", inv);
        bind(refKey(object), var);
    }

// by Prostone
    static bool toldOfPackets(const Event& e) {
        return e.kind == Kind::Hook && e.target.starts_with("raknet.") && e.args.size() == 1 && e.args[0].type == Type::Function;
    }

    void packetHook(const Event& e, size_t index) {
        int inv = where(e, index);
        Stmt s;
        s.seq = e.seq;
        s.target = dotted(e.target);
        if (performs(e.args[0], e.callbackId)) {
            performed_.insert(e.callbackId);
            s.args.push_back(value(e.args[0], inv));
        } else {
            int body = newBody(scriptFunction(e.args[0]));
            registerBody(body, inv);
            name(body, e.args[0]);
            if (s_.bodies[body].hint == "callback")
                s_.bodies[body].hint = "onPacket";
            callbackBody_[e.callbackId] = body;
            registrar_[e.callbackId] = inv;
            signalName_[e.callbackId] = "packet";
            s.args.push_back(Expr::function(body));
        }
        nest(push(inv, std::move(s)));
    }

    static bool writtenByHand(const Event& e) {
        return e.target == "rawset" && e.args.size() == 3 && e.args[0].text == "getrawmetatable(game)" && e.args[1].type == Type::String;
    }

    Expr metamethodPlace(const Event& e, int inv, bool wanted, int& old) {
        const Value& table = e.args[0];
        const std::string& name = e.args[1].str;
        Expr base = Expr::code("getrawmetatable(game)");
        const Value* before = nullptr;
        if (auto it = refs_.find(refKey(table)); it != refs_.end()) {
            base = Expr::variable(it->second);
            if (auto snap = snapshots_.find(it->second); snap != snapshots_.end())
                for (auto& [key, item] : snap->second.entries)
                    if (key.type == Type::String && key.str == name)
                        replaced_ = std::exchange(item, e.args[2]), before = &replaced_;
        } else if (auto known = lookup(table, inv)) {
            base = *known;
        }
        Expr place = Expr::field(std::move(base), name);
        if (before && refs_.count(refKey(*before)))
            old = refs_.at(refKey(*before));
        if (wanted && old < 0) {
            old = s_.newVar(identifierFrom("old " + name.substr(name.starts_with("__") ? 2 : 0), "old"));
            Stmt def;
            def.kind = Stmt::Kind::Define;
            def.read = true;
            def.args.push_back(place);
            def.results.push_back(old);
            push(inv, std::move(def));
            if (before && before->id)
                bind(refKey(*before), old);
        }
        return place;
    }
    Value replaced_;

// made by Prostone - leakd.fr
    void putBack(const Event& e, int inv) {
        int old = -1;
        Stmt s;
        s.kind = Stmt::Kind::Assign;
        s.seq = e.seq;
        Expr given = value(e.args[2], inv);
        s.target = metamethodPlace(e, inv, false, old);
        s.args.push_back(std::move(given));
        push(inv, std::move(s));
        metaHooked_.erase(e.args[1].str);
    }

    struct Feed {
        uint32_t first;
        size_t again = 0;
        Loc at{-1, 0};
        struct Run {
            uint32_t hook;
            bool inside;
            int before;
        };
        std::vector<Run> runs{};
    };
    std::vector<Feed> feeds_;
    std::unordered_map<uint32_t, size_t> feedOf_;
    std::set<uint64_t> fed_;

    void findFeeds() {
        constexpr size_t kFeeds = 8;
        std::unordered_map<uint64_t, size_t> of;
        std::map<std::string, size_t> named;
        std::vector<std::pair<uint32_t, size_t>> hooks;
        for (const Event& e : events_) {
            if (e.kind != Kind::Hook || e.failed || !e.callbackId || !oneOf(e.target, {"hookfunction", "replaceclosure"}) || e.args.size() != 2 || e.results.size() != 1)
                continue;
            const Value &on = e.args[0], &with = e.args[1], &back = e.results[0];
            if (!on.closure || !on.id || !with.closure || !back.id || back.type != Type::Function || on.id == with.id || on.text.empty())
                continue;
            size_t feed = feeds_.size();
            if (const auto known = of.find(on.id); known != of.end())
                ++feeds_[feed = known->second].again;
            else if (const auto [same, added] = named.emplace(on.text + '\n' + with.text, feed); !added)
                feed = same->second;
            else
                feeds_.push_back({e.callbackId});
            of[on.id] = of[back.id] = of[with.id] = feed;
            hooks.emplace_back(e.callbackId, feed);
        }
        for (const auto& [hook, feed] : hooks)
            if (feeds_[feed].again >= kFeeds)
                feedOf_.emplace(hook, feed);
        for (const auto& [function, feed] : of)
            if (feeds_[feed].again >= kFeeds)
                fed_.insert(function);
    }

// LeakD Env Logger
    bool hookAgain(const Event& e, size_t index) {
        const auto of = feedOf_.find(e.callbackId);
        if (of == feedOf_.end() || feeds_[of->second].at.first < 0)
            return false;
        const Feed& feed = feeds_[of->second];
        const int body = callbackBody_.at(feed.first), inv = where(e, index);
        Stmt s;
        s.seq = e.seq;
        s.target = at(feed.at).target;
        s.args = at(feed.at).args;
        s.note = "and what these hooks gave back";
        callbackBody_[e.callbackId] = body;
        registrar_[e.callbackId] = inv;
        bind(refKey(e.results[0]), s_.bodies[body].oldVar);
        nest(push(inv, std::move(s)));
        return true;
    }

    bool fed(const Event& e, size_t index) {
        const auto nameless = [&](const Value& v) { return v.closure && v.text.empty() && !functionBody_.count(v.id) && !refs_.count(refKey(v)); };
        if (e.kind == Kind::Call)
            return e.args.size() == 1 && (fed_.count(e.args[0].id) || nameless(e.args[0])) &&
                   oneOf(e.target, {"islclosure", "iscclosure", "isexecutorclosure", "isourclosure", "checkclosure", "isnewcclosure", "isfunctionhooked"});
        if (e.kind != Kind::Enter && e.kind != Kind::Leave)
            return false;
        const auto of = feedOf_.find(e.callbackId);
        if (of == feedOf_.end())
            return false;
        auto& runs = feeds_[of->second].runs;
        const auto now = current_.find(e.callbackId);
        if (e.kind == Kind::Enter) {
            const auto before = index ? feedOf_.find(events_[index - 1].scope) : feedOf_.end();
            const auto outer = runs.empty() ? current_.end() : current_.find(runs.back().hook);
            const bool inside = outer != current_.end() && before != feedOf_.end() && before->second == of->second;
            runs.push_back({e.callbackId, inside, now == current_.end() ? -1 : now->second});
            if (inside)
                current_[e.callbackId] = int(outer->second);
            return inside;
        }
        const auto run = std::find_if(runs.rbegin(), runs.rend(), [&](const auto& one) { return one.hook == e.callbackId; });
        if (run == runs.rend())
            return false;
        const bool inside = run->inside;
        if (inside && run->before >= 0)
            now->second = run->before;
        else if (inside)
            current_.erase(now);
        runs.erase(std::next(run).base());
        return inside;
    }

// by LeakD
    void hook(const Event& e, size_t index) {
        if (toldOfPackets(e))
            return packetHook(e, index);
        if (hookAgain(e, index))
            return;
        int inv = where(e, index);
        const bool byHand = writtenByHand(e);
        const Value* replacement = nullptr;
        for (const Value& a : e.args)
            if (a.type == Type::Function)
                replacement = &a;
        bool metamethod = e.args.size() > 1 && e.args[1].type == Type::String && e.args[1].str.starts_with("__");
        if (metamethod && e.args[1].str == "__namecall")
            namecallHooked_ = true;
        int previous = -1;
        Expr target;
        if (byHand) {
            target = metamethodPlace(e, inv, true, previous);
        } else {
            remakeMetatable(e, inv);
            target = e.args.empty() ? Expr::missing("hook target") : value(e.args[0], inv);
        }
        std::optional<int> held;
        if (replacement)
            if (auto it = refs_.find(refKey(*replacement)); it != refs_.end())
                held = it->second;
        bool self = replacement && e.args.size() > 1 && replacement != &e.args[0] && replacement->id &&
                    replacement->id == e.args[0].id;
        std::optional<Expr> named;
        if (replacement && !held && !self && !metamethod && e.args.size() == 2 && replacement == &e.args[1] &&
            !replacement->closure && !acting_.count(e.callbackId)) {
            Expr known = value(*replacement, inv);
            if (!known.unknown && (known.op == Expr::Op::Field || known.op == Expr::Op::Code))
                named = std::move(known);
        }
        int body = newBody(held || self || !replacement ? nullptr : scriptFunction(*replacement));
        registerBody(body, inv);
        Body& b = s_.bodies[body];
        b.hook = true;
        b.vararg = true;
        b.metamethod = metamethod;
        if (metamethod) {
            b.event = e.args[1].str;
            b.stacked = !metaHooked_.insert(b.event).second;
        }
        if (metamethod && b.params.empty())
            b.params.push_back(s_.newVar("self", false));
        std::string old = "old";
        if (metamethod) {
            old = identifierFrom("old " + e.args[1].str.substr(2), "old");
            b.hint = identifierFrom(e.args[1].str.substr(2) + " hook", "hook");
        } else if (!e.args.empty() && !e.args[0].text.empty()) {
            old = identifierFrom("old " + e.args[0].text, "old");
            b.hint = identifierFrom(e.args[0].text + " hook", "hook");
        }
        if (e.callbackId) {
            callbackBody_[e.callbackId] = body;
            registrar_[e.callbackId] = inv;
            if (metamethod)
                signalName_[e.callbackId] = e.args[1].str;
        }
        Stmt s;
        s.seq = e.seq;
        s.target = byHand ? target : dotted(e.target.empty() ? "hookfunction" : e.target == "hook" ? "oth.hook" : e.target);
        if (byHand)
            s.kind = Stmt::Kind::Assign;
        for (const Value& a : e.args) {
            if (&a != replacement) {
                if (!byHand)
                    s.args.push_back(value(a, inv));
                continue;
            }
            auto made = held ? closures_.find(*held) : closures_.end();
            if (held && made != closures_.end() && !at(made->second).args.empty() &&
                at(made->second).args[0].op == Expr::Op::Function && at(made->second).args[0].body < 0) {
                at(made->second).args[0] = Expr::function(body);
                registerBody(body, made->second.first);
            } else {
                s_.bodies[body].elsewhere = held || named;
            }
            s.args.push_back(held ? Expr::variable(*held) : named ? *named : Expr::function(body));
        }
        if (s.target.unknown || target.unknown) {
            comment(inv, "not rebuilt: " + commentText(e.target));
            return;
        }
        if (!e.args.empty() && !metamethod) {
            if (target.op == Expr::Op::Function && target.body < 0) {
                int var = s_.newVar(identifierFrom(e.args[0].text, "target"));
                Stmt def;
                def.kind = Stmt::Kind::Define;
                def.args.push_back(std::move(target));
                def.results.push_back(var);
                push(inv, std::move(def));
                if (e.args[0].id)
                    bind(refKey(e.args[0]), var);
                target = Expr::variable(var);
            }
            s.args[0] = target;
            if (self)
                s.args[1] = target;
            hooked_[body] = target;
        }
        if (!metamethod && !e.args.empty() && e.args[0].type == Type::Function && e.args[0].id &&
            (target.op == Expr::Op::Field || target.op == Expr::Op::Code) && !refs_.count(refKey(e.args[0])))
            entries_.add(refKey(e.args[0]), target);
        Loc loc = push(inv, std::move(s));
        nest(loc);
        if (byHand) {
            s_.bodies[body].oldVar = previous;
            metaOriginals_.emplace("getrawmetatable(game)." + e.args[1].str, previous);
            return;
        }
        int var = s_.newVar(old);
        if (!e.results.empty() && isReference(e.results[0]))
            bind(refKey(e.results[0]), var);
        s_.bodies[body].oldVar = var;
        if (metamethod && e.args[0].text == "game")
            metaOriginals_.emplace("getrawmetatable(game)." + e.args[1].str, var);
        at(loc).results = {var};
        if (const auto feed = feedOf_.find(e.callbackId); feed != feedOf_.end() && feeds_[feed->second].first == e.callbackId)
            feeds_[feed->second].at = loc;
        if (!metamethod && !e.args.empty() && e.args[0].type == Type::Function &&
            (e.args[0].text == "print" || e.args[0].text == "warn"))
            originals_[e.args[0].text] = {e.args[0].id, e.callbackId, var};
    }

// Discord: prostone_hel - leakd.fr
    struct Original {
        uint64_t target = 0;
        uint32_t hook = 0;
        int var = -1;
    };
    std::map<std::string, Original> originals_;

    void restored(const Event& e) {
        if (e.failed || e.args.empty() || !oneOf(e.member, {"restorefunction", "restorefunc", "unhook"}))
            return;
        std::erase_if(originals_, [&](const auto& entry) { return entry.second.target == e.args[0].id; });
    }

    void forEver(int inv, std::string note) {
        Stmt stuck;
        stuck.kind = Stmt::Kind::Loop;
        stuck.loop = Stmt::LoopKind::While;
        stuck.blocks.emplace_back();
        stuck.note = std::move(note);
        push(inv, std::move(stuck));
    }

    void error(const Event& e, size_t index) {
        int inv = where(e, index);
        if (gameError(e, inv))
            return;
        Block& b = block(inv);
        for (size_t i = b.size(); i-- > 0;) {
            Stmt& s = b[i];
            if (s.removed || s.read || s.kind == Stmt::Kind::Comment)
                continue;
            if (!s.protect)
                break;
            bool same = s.kind == Stmt::Kind::Assign;
            if (auto it = failures_.find({inv, i}); it != failures_.end())
                same = stripPosition(e.message).ends_with(stripPosition(it->second));
            if (!same)
                break;
            s.protect = false;
            s.note = "raised: " + commentText(e.message);
            return;
        }
        if (e.message.find("Script timeout") != std::string::npos) {
            if (stripPosition(e.message) != std::string_view(e.message)) {
                Stmt stuck;
                stuck.target = dotted("string.find");
                Expr subject;
                subject.op = Expr::Op::Construct;
                subject.text = "string.rep";
                subject.kids = {Expr::string("a"), Expr::number(100000)};
                stuck.args = {std::move(subject), Expr::string(".-.-.-.-b$")};
                stuck.note = "time limit";
                push(inv, std::move(stuck));
                return;
            }
            forEver(inv, "time limit");
            return;
        }
        if (e.message == "cannot resume dead coroutine" && e.results.empty()) {
            comment(inv, "cannot resume dead coroutine");
            return;
        }
        Stmt s;
        s.seq = e.seq;
        bool object = !e.args.empty() && e.args[0].type != Type::String;
        if (e.args.empty() && e.results.empty()) {
            raiseAgain(s, e.message);
            s.lead.push_back("did not compile");
        } else if (object) {
            s.target = Expr::code("error");
            s.args = {value(e.args[0], inv), Expr::number(0)};
        } else {
            raiseAgain(s, e.message);
        }
        nest(push(inv, std::move(s)));
    }

// by LeakD - leakd.fr
    void output(const Event& e, size_t index) {
        int inv = where(e, index);
        if (!e.seq || (e.target != "print" && e.target != "warn") || (e.args.empty() && !e.message.empty())) {
            if (e.target != "print" && !e.message.empty())
                comment(inv, "engine: " + commentText(e.message));
            return;
        }
        Stmt s;
        s.seq = e.seq;
        auto original = originals_.find(e.target);
        s.target = original != originals_.end() && e.scope != original->second.hook ? Expr::variable(original->second.var)
                                                                                    : Expr::code(e.target);
        bool literal = e.args.size() < 32;
        for (const Value& a : e.args)
            literal = literal && (a.type == Type::Nil || a.type == Type::Boolean || a.type == Type::Number ||
                                     (a.type == Type::String && !a.truncated) || a.type == Type::Instance ||
                                     a.type == Type::Datatype || a.type == Type::Vector || lookupNamed(a, inv));
        if (literal) {
            for (const Value& a : e.args) {
                s.args.push_back(value(a, inv));
                literal = literal && !s.args.back().unknown;
            }
        }
        if (!literal) {
            s.args = {Expr::string(e.message)};
            s.note = "the text printed";
        }
        bool inHook = s_.bodies[invs_[inv].body].hook;
        Loc loc = push(inv, std::move(s));
        if (inHook && literal)
            forwarded_[loc] = &e;
        nest(loc);
    }

    const Event* neighbour(size_t index, int direction) const {
        const uint32_t scope = events_[index].scope;
        for (int steps = 0; steps < 256 && (direction > 0 ? index + 1 < events_.size() : index > 0); ++steps) {
            const Event& c = events_[index += direction];
            if (c.scope == scope && c.kind != Kind::Get && c.kind != Kind::String)
                return &c;
        }
        return nullptr;
    }

    static bool isRequest(const Event& e) {
        return e.kind == Kind::Call && !e.failed && oneOf(e.member, {"request", "http_request"}) && !e.args.empty() && e.args[0].type == Type::Table;
    }

// leakd.fr
    std::optional<Expr> optionsBehindIndex(const Event& e, size_t index, Expr own, int inv) {
        auto holds = [&](std::string_view key) {
            return std::any_of(e.args[0].entries.begin(), e.args[0].entries.end(), [&](const auto& entry) { return entry.first.str == key; });
        };
        const Event* sent = isRequest(e) && !holds("Url") ? neighbour(index, -1) : nullptr;
        if (sent && sent->kind != Kind::Http)
            if (const auto end = returns_.find(e.seq); end != returns_.end())
                sent = neighbour(end->second, -1);
        if (!sent || sent->kind != Kind::Http || sent->args.size() < 3)
            return std::nullopt;
        auto table = [] {
            Expr t;
            t.op = Expr::Op::Table;
            return t;
        };
        Expr behind = table();
        auto give = [&](const char* key, Expr given) {
            if (holds(key))
                return;
            behind.kids.push_back(Expr::string(key));
            behind.kids.push_back(std::move(given));
        };
        give("Url", value(sent->args[0], inv));
        if (sent->message != "GET")
            give("Method", Expr::string(sent->message));
        Value headers = sent->args[1];
        std::erase_if(headers.entries.edit(), [](const auto& entry) { return entry.first.str == "User-Agent" && entry.second.str.starts_with("Potassium/"); });
        if (!headers.entries.empty())
            give("Headers", value(headers, inv));
        if (!sent->args[2].str.empty())
            give("Body", value(sent->args[2], inv));
        Expr meta = table();
        meta.kids.push_back(Expr::string("__index"));
        meta.kids.push_back(std::move(behind));
        Expr made;
        made.op = Expr::Op::Invoke;
        made.kids.push_back(Expr::code("setmetatable"));
        made.kids.push_back(std::move(own));
        made.kids.push_back(std::move(meta));
        return made;
    }

    void http(const Event& e, size_t index) {
        if (e.args.empty() || e.args[0].type != Type::String)
            return;
        if (const Event* next = e.target == "request" ? neighbour(index, 1) : nullptr; next && isRequest(*next))
            return;
        if (recordedBy(index, [](const Event& c, const Event& self) {
                return c.kind == Kind::Call && contains(c.args, self.args[0].str);
            }))
            return;
        for (uint64_t back = 1; back <= kBefore && back < e.seq; ++back)
            if (const auto call = senders_.find(e.seq - back); call != senders_.end() && call->second->scope == e.scope) {
                if (contains(call->second->args, e.args[0].str) || (e.target == "request" && isRequest(*call->second)))
                    return;
                break;
            }
        int inv = where(e, index);
        const Value& url = e.args[0];
        Stmt s;
        s.seq = e.seq;
        size_t colon = e.target.find(':');
        if (colon != std::string::npos && e.target.substr(0, colon) == "game" && isIdentifier(e.target.substr(colon + 1))) {
            s.target = Expr::code("game");
            s.method = e.target.substr(colon + 1);
            s.args.push_back(value(url, inv));
        } else if (oneOf(e.target, {"request", "http_request", "syn.request", "http.request", "fluxus.request"})) {
            s.target = dotted(e.target);
            Expr t;
            t.op = Expr::Op::Table;
            t.kids.push_back(Expr::string("Url"));
            t.kids.push_back(value(url, inv));
            if (!e.message.empty() && !e.failed) {
                t.kids.push_back(Expr::string("Method"));
                t.kids.push_back(Expr::string(e.message));
            }
            s.args.push_back(std::move(t));
        } else {
            comment(inv, "HTTP " + commentText(e.message, 20) + " " + commentText(url.str));
            return;
        }
        s.protect = e.failed;
        Loc loc = push(inv, std::move(s));
        nest(loc);
        bindResults(e, loc);
    }

// by Prostone
    std::set<uint32_t> libraries_;
    std::set<uint32_t> asked_;
    std::set<uint32_t> itsOwn_;
    std::set<uint32_t> passing_;
    std::map<uint32_t, std::vector<uint32_t>> inner_;
    std::map<uint64_t, Loc> askedAt_;
    std::map<std::string, int> objects_;
    std::unordered_map<uint64_t, const Value*> contents_;

    void findLibraries() {
        for (const Event& e : events_)
            if (e.kind == Kind::Library && e.member.empty())
                for (const Value& r : e.results)
                    if (r.type == Type::Table && !r.entries.empty())
                        contents_.emplace(r.id, &r);
        if (!brief_)
            return;
        std::unordered_map<uint64_t, const Event*> loads;
        for (const Event& e : events_)
            if (e.kind == Kind::Load && !e.failed && !e.args.empty() && !e.results.empty() && e.results[0].id)
                loads[e.results[0].id] = &e;
        std::map<uint32_t, bool> had;
        for (const Event& e : events_) {
            if (e.kind != Kind::Library)
                continue;
            if (!e.member.empty()) {
                if (had.count(e.library) && had[e.library])
                    libraries_.insert(e.library);
                continue;
            }
            const auto load = loads.find(e.receiver.id);
            had[e.library] = load != loads.end() && (load->second->message.starts_with("source downloaded from ") || !load->second->args[0].truncated);
        }
    }
    bool leftOut(uint32_t number) const { return number && (libraries_.count(number) || asked_.count(number)); }

    bool ofLibrary(const Event& e, size_t index) {
        if (e.kind == Kind::Library) {
            if (libraries_.count(e.library)) {
                if (e.member.empty())
                    opened(e, index);
                else
                    ask(e, index);
            }
            return true;
        }
        if (e.kind == Kind::Return)
            if (const auto at = askedAt_.find(e.seq); at != askedAt_.end()) {
                gave(e, at->second);
                askedAt_.erase(at);
                return true;
            }
        if (e.kind == Kind::Enter && e.library) {
            const bool own = e.scope == e.callbackId;
            if (e.receiver.type != Type::Function) {
                if (leftOut(e.library))
                    itsOwn_.insert(e.callbackId);
                return leftOut(e.library);
            }
            if (libraries_.empty()) {
                if (!own)
                    passing_.insert(e.callbackId);
                return !own;
            }
            const int outer = where(e, index), body = newBody(&e.receiver);
            registerBody(body, outer);
            callbackBody_[e.callbackId] = body;
            registrar_[e.callbackId] = bodyRegistrar_.count(body) ? bodyRegistrar_[body] : outer;
            signalName_[e.callbackId] = "callback";
            enter(e, index);
            if (!own)
                inner_[e.scope].push_back(e.callbackId);
            return true;
        }
        if (e.kind == Kind::Leave) {
            if (passing_.count(e.callbackId) || itsOwn_.count(e.callbackId))
                return true;
            if (const auto in = inner_.find(e.scope); in != inner_.end() && !in->second.empty() && in->second.back() == e.callbackId)
                in->second.pop_back();
            return false;
        }
        if (leftOut(e.library)) {
            if (e.callbackId)
                itsOwn_.insert(e.callbackId);
            return true;
        }
        if (itsOwn_.count(e.scope)) {
            const auto in = inner_.find(e.scope);
            return in == inner_.end() || in->second.empty();
        }
        return false;
    }

// made by Prostone - leakd.fr
    void opened(const Event& e, size_t index) {
        const int inv = where(e, index);
        Stmt s;
        s.seq = e.seq;
        s.target = value(e.receiver, inv);
        gave(e, push(inv, std::move(s)));
    }
    void ask(const Event& e, size_t index) {
        const int inv = where(e, index);
        const std::optional<Expr> object = libraryObject(e.receiver);
        if (!object || !isIdentifier(e.member))
            return;
        Stmt s;
        s.seq = e.seq;
        if (e.target.ends_with(":" + e.member)) {
            s.target = *object;
            s.method = e.member;
        } else {
            s.target = Expr::field(*object, e.member);
        }
        for (const Value& a : e.args) {
            givenFunctions(a, inv);
            s.args.push_back(value(a, inv));
        }
        asked_.insert(e.callbackId);
        askedAt_[e.seq] = push(inv, std::move(s));
    }
    void gave(const Event& e, Loc loc) {
        if (e.failed) {
            at(loc).protect = true;
            at(loc).note = "raised";
            return;
        }
        if (std::none_of(e.results.begin(), e.results.end(), [](const Value& r) { return r.type == Type::Table && !r.text.empty(); })) {
            bindResults(e, loc);
            return;
        }
        std::vector<int> results;
        for (const Value& r : e.results) {
            int var = -1;
            if (r.type == Type::Table && !r.text.empty()) {
                if (const auto known = objects_.find(r.text); known == objects_.end()) {
                    std::string name = r.text;
                    for (size_t i = 0; i < name.size() && name[i] >= 'A' && name[i] <= 'Z' && (i == 0 || i + 1 == name.size() || (name[i + 1] >= 'A' && name[i + 1] <= 'Z')); ++i)
                        name[i] = char(name[i] - 'A' + 'a');
                    var = s_.newVar(identifierFrom(name, "object", true));
                    objects_[r.text] = var;
                    bindVar(r, var);
                    s_.vars[size_t(var)].entries = -1;
                }
            }
            results.push_back(var);
        }
        at(loc).results = std::move(results);
    }
    std::optional<Expr> libraryObject(const Value& v) {
        if (v.text.empty())
            return std::nullopt;
        if (const auto known = objects_.find(v.text); known != objects_.end())
            return Expr::variable(known->second);
        std::optional<Expr> e;
        for (size_t from = 0; from <= v.text.size();) {
            const size_t to = std::min(v.text.find('.', from), v.text.size());
            const std::string part = v.text.substr(from, to - from);
            if (!isIdentifier(part))
                return std::nullopt;
            if (e)
                e = Expr::field(std::move(*e), part);
            else if (const auto root = objects_.find(part); root != objects_.end())
                e = Expr::variable(root->second);
            else
                e = Expr::code(part);
            from = to + 1;
        }
        return e;
    }
    void givenFunctions(const Value& v, int inv) {
        if (v.type == Type::Function && v.closure && v.number != 0) {
            const int body = newBody(&v);
            registerBody(body, inv);
            const auto number = uint32_t(v.number);
            callbackBody_[number] = body;
            registrar_[number] = inv;
            signalName_[number] = "callback";
        }
        for (const auto& [key, item] : v.entries)
            givenFunctions(item, inv);
    }

// LeakD Env Logger
    void load(const Event& e, size_t index) {
        std::string target = e.target.empty() ? "loadstring" : e.target;
        if (e.callbackId && oneOf(target, {"run_on_actor", "run_on_thread", "dofile"}))
            silent_[e.callbackId] = where(e, index);
        if (e.args.empty() || target == "require" || target == "dofile")
            return;
        if (recordedBy(index, [](const Event& c, const Event& self) {
                return c.kind == Kind::Call && c.member == (self.target.empty() ? "loadstring" : self.target) &&
                       !c.args.empty() && contains(c.args, self.args[0].str);
            }))
            return;
        int inv = where(e, index);
        Stmt s;
        s.seq = e.seq;
        bool runs = target == "executecode";
        s.target = dotted(runs ? "loadstring" : target);
        for (const Value& a : e.args)
            s.args.push_back(value(a, inv));
        if (runs)
            s.note = "executecode";
        if (s.target.unknown)
            return;
        Loc loc = push(inv, std::move(s));
        nest(loc);
        bindResults(e, loc);
    }

    void finishCall(const Event& e) {
        auto it = calls_.find(e.seq);
        if (it == calls_.end())
            return;
        Loc loc = it->second;
        at(loc).suspended = false;
        if (const auto last = lastCall_.find(loc.first); last != lastCall_.end() && last->second.first == e.seq)
            lastCall_.erase(last);
        if (brief_)
            returning_.insert(e.target);
        if (at(loc).detached && e.callbackId)
            loc = it->second = goesOnAlone(e, loc);
        Stmt& s = at(loc);
        s.detached = false;
        if (e.failed) {
            s.protect = true;
            s.direct = calledByPcall(e.message);
            s.note = "raised: " + commentText(e.message);
            failures_[loc] = e.message;
        }
        if (e.synthetic && !e.failed && !e.message.empty())
            s.note = commentText(e.message);
        bindResults(e, loc);
        if (e.scope && !e.callbackId)
            current_[e.scope] = loc.first;
    }

// by LeakD
    struct Counted {
        double since = 0, until = 0;
        unsigned waits = 0;
    };
    std::map<int, Counted> countedIn_;
    std::map<size_t, std::vector<const Event*>> countedAfter_;
    static double since(const Event& e) { return e.args.size() > 1 ? e.args[1].number : e.time; }
    static uint64_t rounds(const Event& e) { return e.args.empty() || !(e.args[0].number >= 1) ? 0 : uint64_t(e.args[0].number); }
    std::vector<std::pair<double, double>> callsCounted_;
    std::map<std::string, size_t> hookedKeys_;
    bool readsCounted_ = false;
    bool ranUnseen(const Event& call) const {
        return std::any_of(callsCounted_.begin(), callsCounted_.end(), [&](const auto& c) { return call.time >= c.first && call.time <= c.second; });
    }
    void findCounted() {
        for (const Event& e : events_)
            if (e.kind == Kind::Repeat && e.target.ends_with(".__namecall"))
                callsCounted_.emplace_back(since(e), e.time);
            else if (e.kind == Kind::Repeat && e.target.ends_with(".__index"))
                readsCounted_ = true;
            else if (e.kind == Kind::Enter && e.args.size() > 1 && e.target.ends_with(".__index"))
                ++hookedKeys_[e.args[1].str];
        for (size_t i = 0; i < events_.size(); ++i)
            if (const Event& e = events_[i]; e.kind == Kind::Repeat && !e.callbackId && rounds(e))
                for (size_t j = i; j-- > 0;)
                    if (const Event& call = events_[j]; call.kind == Kind::Call && call.scope == e.scope && (e.scope || !call.synthetic) && call.time <= since(e)) {
                        countedAfter_[j].push_back(&e);
                        break;
                    }
    }
    void counted(size_t before) {
        while (!countedAfter_.empty() && countedAfter_.begin()->first < before) {
            const size_t at = countedAfter_.begin()->first;
            if (const auto loc = calls_.find(events_[at].seq); loc != calls_.end())
                for (const Event* e : countedAfter_.begin()->second) {
                    Counted& last = countedIn_[loc->second.first];
                    const bool same = last.waits && since(*e) < (last.since + last.until) / 2;
                    last = {since(*e), e->time, same ? last.waits + 1 : 1};
                    Stmt& wait = this->at(loc->second);
                    wait.more += rounds(*e);
                    wait.waits = std::max(wait.waits, last.waits);
                    if (const auto later = lastOfScope_.find(e->scope); later != lastOfScope_.end() && later->second > at)
                        wait.suspended = false;
                }
            countedAfter_.erase(countedAfter_.begin());
        }
    }
    void countedRuns(const Event& e) {
        if (const auto body = callbackBody_.find(e.callbackId); e.callbackId && rounds(e) && body != callbackBody_.end())
            s_.bodies[body->second].skipped.push_back({s_.bodies[body->second].invocations.size(), rounds(e)});
    }

// Discord: prostone_hel - leakd.fr
    void stillWaiting() {
        for (const auto& [run, call] : lastCall_)
            if (const auto loc = calls_.find(call.first); returning_.count(call.second) && loc != calls_.end() && loc->second.first == run)
                if (Block& b = block(run); loc->second.second + 1 == b.size() && b.back().kind == Stmt::Kind::Call)
                    b.back().suspended = true;
    }

    Loc goesOnAlone(const Event& e, Loc loc) {
        const int body = newBody(nullptr);
        s_.bodies[body].hint = "loop";
        s_.bodies[body].executed = true;
        (e.synthetic ? s_.bodies[body].explored : s_.bodies[body].observed) = true;
        registerBody(body, loc.first);
        const int run = newInvocation(body, loc.first);
        callbackBody_[e.callbackId] = body;
        registrar_[e.callbackId] = loc.first;
        current_[e.callbackId] = run;
        Stmt& start = at(loc);
        Stmt first = std::move(start);
        first.detached = false;
        start = Stmt();
        start.seq = first.seq;
        start.lead = std::move(first.lead);
        first.lead.clear();
        start.target.op = Expr::Op::Construct;
        start.target.text = "coroutine.wrap";
        start.target.kids = {Expr::function(body)};
        return push(run, std::move(first));
    }

    void findFunctions() {
        for (const Event& e : events_) {
            const Value* fn = nullptr;
            if (e.kind == Kind::Connect && boundFunction(e))
                fn = boundFunction(e);
            else if (toldOfPackets(e))
                fn = &e.args[0];
            else if (e.kind == Kind::Connect && !e.args.empty())
                fn = &e.args[0];
            else if (e.kind == Kind::Call && e.receiver.type == Type::Nil && isSpawn(e.target)) {
                size_t from = 0, i = spawnedArgument(e, from);
                fn = i < e.args.size() ? &e.args[i] : nullptr;
            }
            if (fn && fn->type == Type::Function && fn->id && functionBody_.size() < kMaxStatements && !isBuiltin(*fn))
                newBody(fn);
        }
    }

// by LeakD - leakd.fr
    std::optional<Expr> methodOfNext(const Event& e, size_t i, int inv) {
        const Value& fn = e.args[i];
        if (i + 1 >= e.args.size() || e.args[i + 1].type != Type::Instance || !isBuiltin(fn) || !isIdentifier(fn.text) ||
            lookup(fn, inv))
            return std::nullopt;
        const api::Class* cls = api::findClass(e.args[i + 1].str);
        const api::Member* method = cls ? cls->findMember(fn.text) : nullptr;
        if (!method || method->kind != api::MemberKind::Function)
            return std::nullopt;
        Expr object = value(e.args[i + 1], inv);
        if (object.unknown)
            return std::nullopt;
        return Expr::field(std::move(object), fn.text);
    }

    std::set<std::string> metaHooked_;
    std::map<std::string, int> metaOriginals_;

    std::set<uint64_t> made_;
    std::set<uint32_t> registering_;
    std::set<uint32_t> performed_;
    std::deque<Value> anonymous_;

    bool isBuiltin(const Value& v) const {
        if (v.type != Type::Function || v.closure || v.text.empty() || !v.str.empty() || made_.count(v.id))
            return false;
        const std::string& name = v.text;
        size_t dot = name.find('.');
        return isKnownGlobal(name) || isLibraryMember(name) || !libraryOf(name).empty() ||
               (dot != std::string::npos && !libraryOf(name.substr(dot + 1)).empty()) ||
               isMethodName(name);
    }

    bool performs(const Value& fn, uint32_t callback) const { return isBuiltin(fn) && !registering_.count(callback); }

    const Value* scriptFunction(const Value& fn) {
        if (!isBuiltin(fn))
            return &fn;
        anonymous_.push_back(fn);
        anonymous_.back().id = 0;
        return &anonymous_.back();
    }

    size_t spawnedArgument(const Event& e, size_t& from) const {
        size_t i = oneOf(e.target, {"task.delay", "delay", "Delay"}) ? 1 : 0;
        from = i + 1;
        while (i + 1 < e.args.size() && e.args[i + 1].type == Type::Function && isBuiltin(e.args[i]) &&
               oneOf(e.args[i].text, {"pcall", "xpcall", "ypcall"})) {
            from = i + (e.args[i].text == "xpcall" ? 3 : 2);
            ++i;
        }
        return i;
    }

// leakd.fr
    static bool sameValues(const std::vector<Value>& a, size_t from, const std::vector<Value>& b) {
        return a.size() == from + b.size() &&
               std::equal(b.begin(), b.end(), a.begin() + from, [](const Value& x, const Value& y) { return sameValue(x, y); });
    }

    void useOriginal(const HookRun& hr, const Body& b, int body) {
        auto found = hooked_.find(body);
        const Expr* target = found == hooked_.end() ? nullptr : &found->second;
        std::string method = hr.method;
        Block& run = block(hr.run);
        for (size_t i = 0; i < run.size(); ++i) {
            Stmt& s = run[i];
            auto made = forwarded_.find({hr.run, i});
            const Event* event = made == forwarded_.end() ? nullptr : made->second;
            if (auto ran = event ? triggers_.find(event) : triggers_.end(); ran != triggers_.end() && ran->second == body) {
                if (b.metamethod && !s.method.empty())
                    method = s.method;
                continue;
            }
            if (b.metamethod && !b.params.empty()) {
                Expr self = Expr::variable(b.params[0]);
                if (event && !event->failed && s.kind == Stmt::Kind::Call && b.event != "__namecall" &&
                    event->target.starts_with("getrawmetatable(") && event->target.ends_with(")." + b.event) &&
                    event->args.size() > 1 && hr.args.size() > 1 && event->args[0].id == hr.args[0].id &&
                    sameValue(event->args[1], hr.args[1])) {
                    s.target = Expr::variable(b.oldVar);
                    s.args = {self, Expr::code("...")};
                    s.method.clear();
                    continue;
                }
                if (s.kind == Stmt::Kind::Assign && s.target.op == Expr::Op::Field && b.event == "__newindex" && event &&
                    event->receiver.type == Type::Instance && !event->args.empty()) {
                    Expr object = s.target.kids[0], given = std::move(s.args[0]);
                    const bool key = hr.args.size() > 1 && s.target.text == hr.args[1].str;
                    if (key && hr.args.size() > 2 && sameExpr(object, self) && sameValue(event->args[0], hr.args[2]))
                        s.args = {self, Expr::code("...")};
                    else
                        s.args = {std::move(object), key && b.params.size() > 1 ? Expr::variable(b.params[1]) : Expr::string(s.target.text), std::move(given)};
                    s.kind = Stmt::Kind::Call;
                    s.target = Expr::variable(b.oldVar);
                    continue;
                }
                if (s.kind != Stmt::Kind::Call)
                    continue;
                if (s.method.empty() && s.target.op == Expr::Op::Code &&
                    (s.target.text == "setnamecallmethod" || s.target.text == "set_namecall_method") && event &&
                    !event->args.empty())
                    method = event->args[0].str;
                if (method.empty() || s.method != method || !sameExpr(s.target, self))
                    continue;
                if (event && method != hr.method && hr.method != "" && s.note.empty())
                    s.note = "runs :" + method;
                if (event && sameValues(hr.args, 1, event->args))
                    s.args = {Expr::code("...")};
                s.args.insert(s.args.begin(), self);
                s.target = Expr::variable(b.oldVar);
                s.method.clear();
            } else if (target && s.kind == Stmt::Kind::Call) {
                if (s.method.empty() && sameExpr(s.target, *target)) {
                    s.target = Expr::variable(b.oldVar);
                } else if (target->op == Expr::Op::Field && s.method == target->text && sameExpr(s.target, target->kids[0])) {
                    s.args.insert(s.args.begin(), s.target);
                    s.target = Expr::variable(b.oldVar);
                    s.method.clear();
                }
            }
        }
    }

// by Prostone
    static bool hasUnknown(const Expr& e) {
        return e.unknown || e.partial || std::any_of(e.kids.begin(), e.kids.end(), [](const Expr& k) { return hasUnknown(k); });
    }

    static bool inspectsStub(const Stmt& s) {
        return s.target.op == Expr::Op::Field && s.target.kids[0].op == Expr::Op::Code && s.target.kids[0].text == "debug" &&
               std::any_of(s.args.begin(), s.args.end(),
                   [](const Expr& a) { return a.op == Expr::Op::Function && a.body < 0; });
    }

    static void guard(Block& run) {
        for (Stmt& s : run) {
            bool write = s.kind == Stmt::Kind::Assign;
            if ((write || s.kind == Stmt::Kind::Call) && !s.protect &&
                (inspectsStub(s) || std::any_of(s.args.begin(), s.args.end(), [](const Expr& a) { return hasUnknown(a); }))) {
                s.protect = true;
                s.note = "value unknown";
            }
        }
    }

    static void returnLast(Block& run) {
        std::optional<Stmt> last;
        for (const Stmt& s : run)
            if (s.kind == Stmt::Kind::Return)
                last = s;
        if (!last)
            return;
        std::erase_if(run, [](const Stmt& s) { return s.kind == Stmt::Kind::Return; });
        run.push_back(std::move(*last));
    }

    void cutRuns();

    void dropExplorersErrors() {
        std::map<int, std::pair<int, size_t>> definedIn;
        std::function<void(const Block&, const std::pair<int, size_t>&)> defines = [&](const Block& b, const std::pair<int, size_t>& run) {
            for (const Stmt& s : b) {
                for (int r : s.results)
                    if (r >= 0)
                        definedIn[r] = run;
                for (const Block& sub : s.blocks)
                    defines(sub, run);
            }
        };
        std::erase_if(explorersErrors_, [&](const std::pair<int, size_t>& run) {
            const Body& b = s_.bodies[run.first];
            bool seen = false;
            for (size_t i = 0; i < b.invocations.size() && !seen; ++i)
                seen = !(i < b.synthetic.size() && b.synthetic[i]) &&
                       (!b.metamethod || (i < b.cases.size() && run.second < b.cases.size() && b.cases[i] == b.cases[run.second]));
            return !seen || run.second >= b.invocations.size();
        });
        if (explorersErrors_.empty())
            return;
        for (const auto& run : explorersErrors_)
            defines(s_.bodies[run.first].invocations[run.second], run);
        for (size_t body = 0; body < s_.bodies.size(); ++body)
            for (size_t i = 0; i < s_.bodies[body].invocations.size(); ++i) {
                std::function<void(const Expr&)> uses = [&](const Expr& e) {
                    if (e.op == Expr::Op::Var || e.op == Expr::Op::Linear)
                        if (auto from = definedIn.find(e.var); from != definedIn.end() && from->second != std::pair(int(body), i))
                            explorersErrors_.erase(from->second);
                    for (const Expr& k : e.kids)
                        uses(k);
                };
                std::function<void(const Block&)> scan = [&](const Block& b) {
                    for (const Stmt& s : b) {
                        forEachExpr(s, uses);
                        for (const Block& sub : s.blocks)
                            scan(sub);
                    }
                };
                scan(s_.bodies[body].invocations[i]);
            }
        auto cut = [](auto& list, size_t i) {
            if (i < list.size())
                list.erase(list.begin() + std::ptrdiff_t(i));
        };
        for (auto run = explorersErrors_.rbegin(); run != explorersErrors_.rend(); ++run) {
            Body& b = s_.bodies[run->first];
            cut(b.invocations, run->second);
            cut(b.numbers, run->second);
            cut(b.given, run->second);
            cut(b.told, run->second);
            cut(b.cases, run->second);
            cut(b.synthetic, run->second);
            cut(b.game, run->second);
            cut(b.callers, run->second);
            cut(b.passed, run->second);
        }
    }

// made by Prostone - leakd.fr
    void finishHooks() {
        for (size_t body = 1; body < s_.bodies.size(); ++body) {
            Body& b = s_.bodies[body];
            if (b.elsewhere) {
                b.invocations.clear();
                continue;
            }
            if (!b.hook || b.oldVar < 0)
                continue;
            if (!b.invocations.empty())
                continue;
            b.lead.push_back("never ran");
            Stmt s;
            s.kind = Stmt::Kind::Return;
            s.var = b.oldVar;
            if (b.metamethod && !b.params.empty())
                s.args.push_back(Expr::variable(b.params[0]));
            s.args.push_back(Expr::code("..."));
            b.invocations.push_back({std::move(s)});
        }
    }
};

void Builder::cutRuns() {
    for (const auto& [callback, runs] : active_)
        for (int run : runs) {
            Block& b = block(run);
            if (!b.empty())
                b.back().suspended = true;
        }
    std::map<int, std::vector<size_t>> unseen;
    for (const auto& [run, callback] : spawned_)
        if (!lastOfScope_.count(callback) && block(run).empty())
            unseen[invs_[run].body].push_back(invs_[run].index);
    for (auto& [body, indices] : unseen) {
        std::vector<Block>& runs = s_.bodies[body].invocations;
        std::sort(indices.rbegin(), indices.rend());
        for (size_t index : indices)
            if (runs.size() > 1)
                runs.erase(runs.begin() + index);
    }
}

Script Builder::run() {
    s_.bodies.emplace_back();
    newInvocation(0, 0);
    screen_.emplace(events_);
    leaveOf_.assign(events_.size(), events_.size());
    struct Open {
        std::vector<size_t> runs;
        size_t now = SIZE_MAX;
    };
    std::unordered_map<uint32_t, Open> entered;
    std::unordered_map<uint64_t, size_t> callIn;
    for (size_t i = 0; i < events_.size(); ++i) {
        const Event& e = events_[i];
        if (e.kind == Kind::Enter) {
            Open& open = entered[e.callbackId];
            open.runs.push_back(i);
            open.now = i;
        } else if (e.kind == Kind::Call && e.scope && e.seq && e.results.empty()) {
            if (auto open = entered.find(e.scope); open != entered.end() && open->second.now != SIZE_MAX)
                callIn[e.seq] = open->second.now;
        } else if (e.kind == Kind::Return && e.scope) {
            if (auto in = callIn.find(e.seq); in != callIn.end()) {
                entered[e.scope].now = in->second;
                callIn.erase(in);
            }
        } else if (e.kind == Kind::Leave) {
            Open& open = entered[e.callbackId];
            if (open.runs.empty())
                continue;
            auto ended = std::find(open.runs.begin(), open.runs.end(), open.now);
            if (ended == open.runs.end())
                ended = std::prev(open.runs.end());
            leaveOf_[*ended] = i;
            open.runs.erase(ended);
            open.now = open.runs.empty() ? SIZE_MAX : open.runs.back();
        }
    }
    for (const Event& e : events_) {
        if (e.kind == Kind::Call || e.kind == Kind::Hook)
            for (const Value& r : e.results)
                if (r.type == Type::Function && r.id)
                    made_.insert(r.id);
        if (e.scope && e.callbackId && e.callbackId != e.scope)
            registering_.insert(e.scope);
    }
    findFunctions();
    findLibraries();
    if (brief_)
        findFeeds();
    for (const Event& e : events_) {
        for (const Value& v : e.args)
            collectDescribed(v);
        for (const Value& v : e.results)
            collectDescribed(v);
    }
    for (size_t i = 0; i < events_.size(); ++i) {
        const Event& e = events_[i];
        if (e.scope ? e.kind != Kind::Get && e.kind != Kind::Repeat : !e.synthetic && (e.kind == Kind::Call || e.kind == Kind::Return || e.kind == Kind::Set || e.kind == Kind::Output || e.kind == Kind::Error))
            lastOfScope_[e.scope] = i;
        if (e.scope && e.kind != Kind::Enter && e.kind != Kind::Leave)
            acting_.insert(e.scope);
        if (e.kind == Kind::Return)
            returns_[e.seq] = i;
        if (e.kind == Kind::Http && !e.args.empty() && e.results.size() > 1 && e.results[1].str == "simulated")
            simulated_.insert(e.args[0].str);
        for (uint64_t back = 1; e.kind == Kind::Http && back <= kBefore && back < e.seq; ++back)
            senders_[e.seq - back] = nullptr;
    }
    for (size_t i = 0; i < events_.size() && !senders_.empty(); ++i)
        if (events_[i].kind == Kind::Call)
            if (const auto sender = senders_.find(events_[i].seq); sender != senders_.end())
                sender->second = &events_[i];
    std::erase_if(senders_, [](const auto& sender) { return !sender.second; });
    for (const Event& e : events_)
        if (e.kind == Kind::Call && e.receiver.type == Type::Nil && isSpawn(e.target) && e.callbackId &&
            lastOfScope_.count(e.callbackId))
            for (const Value& a : e.args)
                if (a.type == Type::Function)
                    actingFunctions_.insert(a.id);
    findCounted();
    for (size_t i = 0; i < events_.size(); ++i) {
        const Event& e = events_[reading_ = i];
        if (statements_ >= kMaxStatements) {
            skipped_ = events_.size() - i;
            break;
        }
        counted(i);
        if (ofLibrary(e, i) || (!feedOf_.empty() && fed(e, i)))
            continue;
        if (performed_.count(e.scope) || (e.callbackId && performed_.count(e.callbackId) && e.kind != Kind::Disconnect))
            continue;
        auto hidden = silent_.find(e.scope);
        if (hidden == silent_.end() && e.callbackId)
            hidden = silent_.find(e.callbackId);
        if (hidden == silent_.end() && isGlobalWrite(e) && open_.empty() && lastScope_ != e.scope && !callFollows(i, e.scope))
            hidden = silent_.find(lastScope_);
        if (hidden != silent_.end()) {
            if (e.scope && !isGlobalWrite(e))
                lastScope_ = e.scope;
            if (e.callbackId)
                silent_.emplace(e.callbackId, hidden->second);
            list(e, hidden->first, hidden->second);
            continue;
        }
        if (e.synthetic && !e.scope && e.kind == Kind::Return && e.target.ends_with(":Wait") && calls_.count(e.seq))
            mainGoesOn_ = true;
        if (e.synthetic && !e.scope && (e.kind == Kind::Call || (e.kind == Kind::Error && !e.game)) && (!mainGoesOn_ || e.target.starts_with("getrawmetatable(")))
            continue;
        switch (e.kind) {
        case Kind::Start:
            break;
        case Kind::End:
            if (e.message != "done")
                ended_ = e.message.substr(e.message.starts_with("stopped: ") ? 9 : 0);
            break;
        case Kind::Get: read(e, where(e, i)); continue;
        case Kind::String: continue;
        case Kind::Use:
        case Kind::Window:
        case Kind::Library: continue;
        case Kind::Repeat: countedRuns(e); continue;
        case Kind::Hint:
            if (e.member == log::kEndlessLoop)
                forEver(where(e, i), "it hangs here");
            if (e.message.starts_with("the log is filling up") || e.message.starts_with("the log was filling up"))
                comment(where(e, i), "limit: " + commentText(e.message, 60));
            if (e.supposed && s_.header.size() < 80) {
                std::string made = e.message;
                if (constexpr std::string_view later = "supposed from here on: "; made.starts_with(later))
                    made = "supposed " + made.substr(later.size());
                s_.header.push_back(commentText(made.substr(0, made.find(": ")), 200));
            }
            continue;
        case Kind::Op: continue;
        case Kind::Call: call(e, i, where(e, i)); break;
        case Kind::Return: finishCall(e); break;
        case Kind::Set: set(e, i); break;
        case Kind::Connect: connect(e, i); break;
        case Kind::Disconnect: disconnect(e, i); break;
        case Kind::Enter: enter(e, i); break;
        case Kind::Leave: {
            auto it = std::find(open_.rbegin(), open_.rend(), e.callbackId);
            if (it != open_.rend())
                open_.erase(std::next(it).base());
            auto body = callbackBody_.find(e.callbackId);
            if (body != callbackBody_.end() && s_.bodies[body->second].hook)
                endHookRun(e.callbackId, body->second, i);
            else if (e.failed)
                if (auto run = current_.find(e.callbackId); run != current_.end())
                    raise(run->second, e.message);
            if (auto run = current_.find(e.callbackId); !e.failed && !e.results.empty() && run != current_.end() &&
                                                       (body == callbackBody_.end() || !s_.bodies[body->second].hook)) {
                Stmt s;
                s.kind = Stmt::Kind::Return;
                for (const Value& r : e.results)
                    s.args.push_back(value(r, run->second));
                push(run->second, std::move(s));
            }
            endInvoke(e.callbackId);
            if (auto runs = active_.find(e.callbackId); runs != active_.end() && !runs->second.empty()) {
                auto ended = std::find(runs->second.begin(), runs->second.end(), current_[e.callbackId]);
                runs->second.erase(ended != runs->second.end() ? ended : std::prev(runs->second.end()));
                if (!runs->second.empty())
                    current_[e.callbackId] = runs->second.back();
            }
            lastScope_ = open_.empty() ? 0 : open_.back();
            continue;
        }
        case Kind::Hook: hook(e, i); break;
        case Kind::Error: error(e, i); break;
        case Kind::Output: output(e, i); break;
        case Kind::Http: http(e, i); break;
        case Kind::Load: load(e, i); break;
        case Kind::Unimplemented:
            invs_[where(e, i)].pending = e.args.empty() ? "not implemented: " + commentText(e.target)
                                                        : commentText(e.target + " " + e.args[0].str + " " + e.message);
            break;
        case Kind::Limit:
            truncated_ = truncated_ || e.message.starts_with("log limit");
            comment(where(e, i), "limit: " + commentText(e.message, 60));
            break;
        }
        if (e.kind == Kind::Call || e.kind == Kind::Set || e.kind == Kind::Load)
            for (const Value& a : e.args)
                if (a.type == Type::String && a.str.size() >= kMinResultString && !strings_.count(stringKey(a)))
                    passed_.insert(stringKey(a));
        if (!isGlobalWrite(e))
            lastScope_ = e.scope;
    }
    if (skipped_)
        comment(0, std::to_string(skipped_) + " more events not rebuilt");

// LeakD Env Logger
    if (truncated_)
        cutRuns();
    stillWaiting();
    endOpenHooks();
    renameCreated();
    for (Invocation& inv : invs_)
        if (!inv.captures.empty()) {
            Block& b = s_.bodies[inv.body].invocations[inv.index];
            b.insert(b.begin(), inv.captures.begin(), inv.captures.end());
        }
    finishHooks();
    dropExplorersErrors();
    for (Body& body : s_.bodies)
        if (body.explored && !body.observed && body.lead.empty())
            body.lead.push_back("not called by the script");
    for (Body& body : s_.bodies)
        if (body.hook && body.sawOwn && !body.sawGame)
            body.lead.push_back("only seen with checkcaller() true");
    for (Body& body : s_.bodies)
        for (Block& b : body.invocations) {
            std::erase_if(b, [](const Stmt& s) { return s.removed; });
            returnLast(b);
            guard(b);
        }
    for (std::string& line : screen_->summary())
        s_.header.push_back(std::move(line));
    if (!ended_.empty())
        s_.header.push_back("stopped early: " + commentText(ended_));
    s_.reserved.assign(globals_.begin(), globals_.end());
    return std::move(s_);
}

}

Script build(const log::Events& events, bool brief) {
    return Builder(events, brief).run();
}

}
