// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/observer.h"
#include "fetch/hidden.h"
#include "fetch/snippet.h"

#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct Closure;
struct Proto;

namespace rbx {
class Env;
}

namespace rbx::fetch {

struct Limits {
    size_t maxFiles = 500;
    size_t maxBytes = size_t(200) << 20;
    size_t maxRequests = 500;
    size_t maxRepeats = 5;
};

struct Posting {
    std::vector<std::string> hosts;
    bool needsKey = false;
    std::string notice;
};

struct Asker {
    int file = -1;
    int line = 0;
    std::string via;
};

// LeakD Env Logger
struct File {
    std::string name;
    std::string base;
    int number = 0;
    bool data = false;
    bool code = false;
    std::string origin;
    std::string label;
    std::vector<std::string> urls;
    int status = 0;
    int from = -1;
    size_t size = 0;
    std::string sha256;
    std::string chunk;
    bool compiled = false;
    int loads = 0, runs = 0;
    int downloads = 0;
    std::string error;
    std::string note;
    Asker requestedBy, loadedBy;
    std::vector<int> started;
    bool handed = false;
    bool acted = false;
    bool kicked = false;
    bool touched = false;
    bool holdsKey = false;
    bool busy = false;
    bool loadsCode = false, asks = false, connects = false;
    bool namesLoad = false, namesAsk = false, namesConnect = false, namesWait = false;
    bool decodes = false, readsGlobals = false;
};

bool loadsByName(const Proto* function);

class Collector final : public CodeObserver {
public:
    Collector(std::string folder, Limits limits, std::vector<Key> keys = {}, Posting posting = {}, bool whole = false);
    ~Collector() override;

    void attach(Env& env);
    bool finish(const std::string& why);
    const std::string& report() const { return report_; }
    const std::vector<File>& files() const { return files_; }
    const Hidden& hidden() const { return hidden_; }

// by LeakD
    bool answer(const exec::system::net::Request& request, exec::system::net::Response& response) override;
    void answered(lua_State* L, const char* via, const exec::system::net::Request& request,
        const exec::system::net::Response& response) override;
    void notContacted(lua_State* L, const char* via, const std::string& url) override;
    void given(lua_State* L, const char* via, const std::string& name, const std::string& contents) override;
    void loaded(lua_State* L, const char* via, const std::string& chunkName, const std::string& source, lua_State* holder,
        const std::string& error) override;
    void raised(lua_State* L, const std::string& message) override;
    void happened(lua_State* L, const log::Event& event) override;
    bool brief() const override { return !whole_; }
    bool wants(const char* function) override;
    bool explores(lua_State* L, int function) override;
    End ends(double now) override;
    bool ended() const override { return stopped_; }
    std::string ending(bool ok) override;

private:
    struct Function {
        int file;
        int size;
        bool main;
        bool running;
        bool loads = false;
        bool asked = false;
    };
    enum class Coming { Nothing, Perhaps, Loads };
    struct Place {
        int count = 0;
        double last = 0;
    };
    struct Failure {
        std::string method, url, error;
        int status = 0, count = 0;
        Asker by;
        std::vector<std::string> headers;
        std::string body;
        size_t bodySize = 0;
        std::vector<std::string> identity;
    };
    struct Carried {
        std::string key, how, where, method, url;
        bool sent = false;
        int status = 0;
    };
    struct Posted {
        std::string method, url, error, body, answer;
        std::vector<std::string> headers, identity;
        size_t bodySize = 0, answerSize = 0;
        int status = 0;
        int file = -1;
        Asker by;
    };
    struct Said {
        std::string method, url, message, refusal;
        int status = 0;
        bool accepted = false;
        int file = -1;
    };
    struct Host {
        std::vector<std::string> urls;
        int count = 0;
    };
    struct Repeat {
        size_t sent = 0;
        std::shared_ptr<exec::system::net::Response> last;
    };

// Discord: prostone_hel - leakd.fr
    static void readNames(File& file, const Proto* main);
    Function* kept(const Proto* function);
    void news(lua_State* L);
    void came(lua_State* L, bool code);
    bool another(const std::string& place, int most);
    bool runsAsProgram() const;
    void follow();
    bool hidden(const File& file, bool waits) const;
    Coming reach(const Closure* function);
    Coming ahead(const lua_State* co);
    const Closure* functionAt(int ref) const;
    void look();
    void working();

    void record(log::Event&& event);
    void tellRequest(const char* via, const exec::system::net::Request& request, const exec::system::net::Response& response, const Asker& by);
    void tellLoad(int file, const char* via, const Asker& by);
    void tellError(int file, const std::string& message);
    void tellKick(int file, const std::string& message);
    std::string ending() const;

    static void safepoint(lua_State* L, int gc);
    static void chunkLoaded(lua_State* L, const std::string& source);

    Asker caller(lua_State* L, const char* via) const;
    int find(const std::string& contents, std::string& sha256) const;
    int add(const std::string& contents, std::string sha256, bool code, std::string base);
    void promote(int file);
    std::string write(const std::string& folder, const std::string& name, const std::string& contents, std::string& note);
    bool refuse(const std::string& host, const std::string& url);
    bool fail(std::vector<Failure>& list, const exec::system::net::Request& request, int status, const std::string& error, Asker by);
    bool carry(const exec::system::net::Request& request, int status, bool sent);
    std::vector<std::string> identityIn(const exec::system::net::Request& request) const;
    bool hear(const exec::system::net::Request& request, const exec::system::net::Response& response, int file);
    std::set<std::string> sitesOf(int file) const;
    const Failure* gate(int file) const;
    const Posted* asked(int file) const;
    const Said* denial(int file) const;
    bool mayWait(int file) const;
    bool partOf(int asker, int file) const;
    std::string readable(std::string message) const;
    void save();
    bool writeIndex(std::unique_lock<std::timed_mutex>* lock);
    void writeOn();
    std::string indexJson() const;
    std::string indexText() const;
    std::string tag(int file) const;
    std::string place(const Asker& by) const;
    std::vector<std::string> unvisited() const;
    int lastStage() const;
    int mainScript() const;
    std::string shareable(std::string text) const;
    std::string startOf(std::string_view text, size_t size) const;

// by LeakD - leakd.fr
    const std::string folder_;
    const Limits limits_;
    Hidden hidden_;
    const std::vector<Key> keys_;
    const Posting posting_;
    std::vector<Posted> posted_;
    std::vector<Carried> carried_;
    std::vector<Said> said_;
    std::vector<std::pair<int, std::string>> warnings_;
    const size_t maxBase_;
    Env* env_ = nullptr;
    void (*interrupt_)(lua_State*, int) = nullptr;
    void (*chunkLoaded_)(lua_State*, const std::string&) = nullptr;
    std::string input_;

    mutable std::timed_mutex mutex_;
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
    std::string state_ = "running";
    double seconds_ = 0;
    bool finished_ = false;
    std::string report_;

    std::vector<File> files_;
    std::unordered_map<std::string, int> byHash_;
    std::unordered_map<const Proto*, Function> functions_;
    size_t codes_ = 0, others_ = 0;
    size_t bytes_ = 0;
    size_t omitted_ = 0;

    size_t saves_ = 0;
    std::thread writer_;
    std::condition_variable_any changed_;
    bool unsaved_ = false, closing_ = false;
    std::chrono::steady_clock::duration made_{};
    std::timed_mutex writing_;

    std::map<std::string, Repeat> repeats_;
    size_t sent_ = 0, received_ = 0, held_ = 0;
    std::map<std::string, size_t> leaving_;
    size_t leavingAll_ = 0, leavingPosts_ = 0;
    bool again_ = false;
    std::set<std::string> contacted_;
    const char* seen_ = "the IP address of this computer";
    std::set<std::string> requested_;
    std::vector<std::string> mentioned_;
    std::map<std::string, Host> hosts_;
    std::vector<Failure> failures_;
    std::vector<Failure> withheld_;
    std::vector<std::pair<int, std::string>> kicks_;

// leakd.fr
    const bool whole_;
    bool did_ = false;
    bool program_ = false;
    bool over_ = false;
    std::vector<bool> alive_;
    bool stopped_ = false;
    double newsAt_ = 0, lookAt_ = 0, busyLook_ = 0;
    std::chrono::steady_clock::time_point newsReal_ = std::chrono::steady_clock::now();
    const Proto* newsFrom_ = nullptr;
    Coming coming_ = Coming::Perhaps;
    int handlers_ = 0;
    size_t keyBox_ = 0;
    unsigned points_ = 0;
    std::unordered_map<std::string, Place> places_;
    std::unordered_map<const void*, int> told_;
    std::unordered_map<std::string, int> lines_;
};

}
