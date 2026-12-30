// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/awaited.h"
#include "exec/system/beside.h"
#include "exec/system/net.h"
#include "exec/system/race.h"
#include "exec/system/system.h"

#include "core/tags.h"
#include "engine/binding.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/signal.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <iterator>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace rbx::exec::system {
namespace {

constexpr size_t kMaxMessage = 1u << 20;
constexpr size_t kMaxSockets = 32;
constexpr size_t kMaxQueued = 8u << 20;
constexpr size_t kMostAtOnce = 4096;
constexpr int kMaxReconnects = 4;
constexpr double kAnswer = 3, kLeastAnswer = 1, kSlower = 10;
constexpr double kUnasked = 1.5, kUnaskedInAll = 2.5, kFaster = 8;
constexpr int kMostMadeUp = 60;
constexpr double kStillSilent = 0.5;

// by LeakD - leakd.fr
#ifdef _WIN32
class WinSocket {
public:
    struct Message {
        std::string text;
        std::chrono::steady_clock::time_point at;
    };

    static std::shared_ptr<WinSocket> open(const net::Url& url, const Config& config) {
        if (net::direct(config, url)) {
            auto socket = std::make_shared<WinSocket>();
            return socket->start(url, net::addressAllowed(config, url)) ? socket : nullptr;
        }
        if (config.httpRelay.empty())
            return nullptr;
        const std::optional<net::Url> relay = net::parseUrl(config.httpRelay);
        std::string path;
        for (const char c : url.path) {
            char escaped[4];
            std::snprintf(escaped, sizeof escaped, "%%%02X", static_cast<unsigned char>(c));
            path += static_cast<unsigned char>(c) < 128 ? std::string(1, c) : std::string(escaped);
        }
        const std::string headers = "X-Relay-Key: " + config.httpRelayKey + "\r\nX-Relay-Target: " + url.scheme + " " + url.host + " " +
                                    std::to_string(url.port) + " " + path + "\r\n";
        if (!relay)
            return nullptr;
        return net::race<std::shared_ptr<WinSocket>>(
            [relay, headers](const net::Lane& lane) {
                auto one = std::make_shared<WinSocket>();
                return one->start(*relay, true, headers, lane) ? one : nullptr;
            },
            std::chrono::steady_clock::now() + net::kReady)
            .value_or(nullptr);
    }

    ~WinSocket() {
        close();
        if (writer_.joinable()) {
            bool all;
            {
                std::unique_lock lock(outLock_);
                all = room_.wait_for(lock, deaf_ ? std::chrono::seconds(0) : kStall, [this] { return written_; });
            }
            end(all);
            writer_.join();
        }
        if (reader_.joinable())
            reader_.join();
        for (HINTERNET handle : {connection_, session_})
            if (handle)
                WinHttpCloseHandle(handle);
    }

// leakd.fr
    void send(std::string&& message) {
        std::unique_lock lock(outLock_);
        if (closing_ || deaf_)
            return;
        if (!room_.wait_for(lock, kStall, [this] { return unsent_ < kMaxQueued || written_; }) || written_) {
            deaf_ = true;
            return;
        }
        try {
            if (!writer_.joinable())
                writer_ = std::thread([this] { write(); });
        } catch (const std::system_error&) {
            deaf_ = true;
            return;
        }
        unsent_ += message.size() + kEach;
        outgoing_.push_back(std::move(message));
        toSend_.notify_one();
    }

    void close() {
        {
            std::lock_guard lock(outLock_);
            if (closing_.exchange(true))
                return;
            toSend_.notify_one();
        }
        if (!writer_.joinable())
            end(true);
        std::lock_guard queue(queueLock_);
        ended_ = true;
        taken_.notify_all();
    }

    bool arrived() const { return something_.load(std::memory_order_acquire); }
    std::chrono::steady_clock::time_point firstAt() {
        std::lock_guard lock(queueLock_);
        return queue_.empty() ? std::chrono::steady_clock::time_point() : queue_.front().at;
    }

    std::deque<Message> take(bool& ended, size_t most) {
        std::deque<Message> out;
        std::lock_guard lock(queueLock_);
        if (queue_.size() <= most) {
            out = std::exchange(queue_, {});
        } else {
            out.insert(out.end(), std::make_move_iterator(queue_.begin()), std::make_move_iterator(queue_.begin() + most));
            queue_.erase(queue_.begin(), queue_.begin() + most);
        }
        for (const Message& message : out)
            queued_ -= message.text.size() + kEach;
        ended = ended_ && queue_.empty();
        something_.store(!queue_.empty(), std::memory_order_release);
        taken_.notify_all();
        return out;
    }

// by Prostone
private:
    bool start(const net::Url& url, bool anywhere, const std::string& headers = {}, const net::Lane& lane = {}) {
        const std::wstring added(headers.begin(), headers.end());
        std::wstring host(url.host.begin(), url.host.end()), path(url.path.begin(), url.path.end());
        session_ = WinHttpOpen(L"", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session_)
            return false;
        WinHttpSetTimeouts(session_, 5000, 5000, 5000, 0);
        connection_ = WinHttpConnect(session_, host.c_str(), static_cast<INTERNET_PORT>(url.port), 0);
        if (!connection_)
            return false;
        HINTERNET request = WinHttpOpenRequest(connection_, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, url.scheme == "wss" || url.scheme == "https" ? WINHTTP_FLAG_SECURE : 0);
        if (!request)
            return false;
        DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
        DWORD patience = 5000;
        WinHttpSetOption(request, WINHTTP_OPTION_RECEIVE_TIMEOUT, &patience, sizeof patience);
        net::asksNoCertificateAddress(request);
        net::lead(request, url, lane);
        net::AddressGuard guard;
        if (((anywhere && !lane.start) || guard.arm(request, anywhere, lane)) && WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
            WinHttpSendRequest(request, added.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : added.c_str(), static_cast<DWORD>(added.size()), nullptr, 0, 0,
                guard.context()) &&
            WinHttpReceiveResponse(request, nullptr))
            socket_ = WinHttpWebSocketCompleteUpgrade(request, 0);
        guard.disarm();
        if (!guard.closed())
            WinHttpCloseHandle(request);
        if (!socket_)
            return false;
        reader_ = std::thread([this] { read(); });
        return true;
    }

    void read() {
        try {
            receive();
        } catch (const std::exception&) {
        }
        {
            std::lock_guard lock(queueLock_);
            ended_ = true;
            something_.store(true, std::memory_order_release);
        }
        bell().ring();
    }

// made by Prostone - leakd.fr
    void receive() {
        std::vector<char> chunk(65536);
        std::string message;
        for (;;) {
            DWORD got = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
            if (WinHttpWebSocketReceive(socket_, chunk.data(), static_cast<DWORD>(chunk.size()), &got, &type) != NO_ERROR ||
                type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE || message.size() + got > kMaxMessage)
                break;
            message.append(chunk.data(), got);
            if (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE)
                continue;
            {
                std::unique_lock lock(queueLock_);
                taken_.wait(lock, [this] { return ended_ || queued_ < kMaxQueued; });
                if (ended_)
                    break;
                queued_ += message.size() + kEach;
                queue_.push_back({std::move(message), std::chrono::steady_clock::now()});
                something_.store(true, std::memory_order_release);
            }
            message.clear();
            bell().ring();
        }
    }

    void end(bool told) {
        if (!socket_ || over_.exchange(true))
            return;
        if (told)
            WinHttpWebSocketShutdown(socket_, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
        WinHttpCloseHandle(socket_);
    }

    void write() {
        std::unique_lock lock(outLock_);
        for (bool good = true; good;) {
            toSend_.wait(lock, [this] { return closing_ || !outgoing_.empty(); });
            if (outgoing_.empty())
                break;
            const std::deque<std::string> some = std::exchange(outgoing_, {});
            for (const std::string& message : some) {
                lock.unlock();
                good = good && sendNow(message);
                lock.lock();
                unsent_ -= message.size() + kEach;
                room_.notify_all();
            }
        }
        written_ = true;
        room_.notify_all();
        lock.unlock();
        if (closing_)
            end(true);
    }

// LeakD Env Logger
    bool sendNow(const std::string& message) {
        constexpr size_t kPiece = 32768;
        size_t sent = 0;
        for (size_t pieces = std::max<size_t>(message.size() / kPiece, 1); pieces > 0; --pieces) {
            const size_t size = pieces > 1 ? kPiece : message.size() - sent;
            if (over_ || WinHttpWebSocketSend(socket_, pieces > 1 ? WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE : WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                             size ? const_cast<char*>(message.data() + sent) : nullptr, static_cast<DWORD>(size)) != NO_ERROR)
                return false;
            sent += size;
        }
        return true;
    }

    static constexpr size_t kEach = 64;
    static constexpr std::chrono::seconds kStall{2};
    HINTERNET session_ = nullptr, connection_ = nullptr, socket_ = nullptr;
    std::atomic<bool> over_{false};
    std::mutex outLock_;
    std::condition_variable toSend_, room_;
    std::deque<std::string> outgoing_;
    size_t unsent_ = 0;
    std::atomic<bool> closing_{false};
    bool deaf_ = false, written_ = false;
    std::thread writer_;
    std::mutex queueLock_;
    std::condition_variable taken_;
    std::deque<Message> queue_;
    size_t queued_ = 0;
    bool ended_ = false;
    std::atomic<bool> something_{false};
    std::thread reader_;
};
#endif

SignalRef shownAs(SignalRef signal, const char* name) {
    signal->shown = name;
    return signal;
}

struct Socket {
    SignalRef onMessage = shownAs(makeSignal("OnMessage"), "Event");
    SignalRef onClose = shownAs(makeSignal("OnClose"), "Event");
    bool closed = false;
    net::Url url;
    int reconnects = 0;
#ifdef _WIN32
    using Clock = std::chrono::steady_clock;
    std::shared_ptr<WinSocket> live;
    Clock::time_point opened{}, heard{}, asked{};
    double trip = 0;
    size_t owing = 0;
    double window = 0;
    double slowest = 0;
    int silences = 0;
    double askedClock = 0;
    int madeUp = 0;
    double unasked = 0;
    bool spoke = false;
    bool ever = false;
    bool silentOne = false;

// by LeakD
    static double since(Clock::time_point then) { return std::chrono::duration<double>(Clock::now() - then).count(); }
    bool answerDue() const { return owing && since(asked) < window; }
    double greeting() const { return spoke ? 0 : std::clamp(trip * 4, 0.1, 1.0) - since(opened); }
    double asLong() const { return slowest > 0 ? std::clamp(slowest * kSlower, kLeastAnswer, kAnswer) : kAnswer; }

    void open(double took) {
        trip = took;
        opened = heard = Clock::now();
        spoke = false;
        owing = 0;
    }
    void ask(double now) {
        if (!answerDue()) {
            askedClock = now;
            silences += owing > 0;
            owing = 0;
            window = silences ? 1.0 / double(1 << std::min(silences, 20)) : asLong();
            asked = Clock::now();
        }
        ++owing;
    }
    void hear(size_t answers, double now) {
        heard = Clock::now();
        spoke = ever = true;
        silentOne = false;
        if (!owing || !answers)
            return;
        slowest = std::max(slowest, since(asked));
        silences = 0;
        owing -= std::min(owing, answers);
        asked = heard;
        askedClock = now;
        window = asLong();
    }
    Clock::time_point firstAnswer() const { return asked + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(trip / 8)); }
#endif
};
using SocketRef = std::shared_ptr<Socket>;

SocketRef* socketAt(lua_State* L, int idx) {
    return static_cast<SocketRef*>(lua_touserdatatagged(L, idx, kTagWebSocket));
}

SocketRef checkSocket(lua_State* L, int idx) {
    SocketRef* socket = socketAt(L, idx);
    if (!socket)
        luaL_typeerrorL(L, idx, "WebSocket");
    return *socket;
}

// Discord: prostone_hel - leakd.fr
void closeSocket(lua_State* L, Socket& socket) {
    if (socket.closed)
        return;
    socket.closed = true;
#ifdef _WIN32
    if (socket.live) {
        socket.live->close();
        --stateOf(L).openSockets;
    }
#endif
    socket.onClose->fire(L, [](lua_State*) { return 0; });
}

int socketSend(lua_State* L) {
    SocketRef* at = socketAt(L, 1);
    if (!at)
        return 0;
    SocketRef socket = *at;
    std::string text = checkMethodString(L, 2);
    if (text.size() > kMaxMessage)
        fail(L, "message too large");
    if (socket->closed)
        return 0;
#ifdef _WIN32
    if (socket->live) {
        socket->ask(envOf(L).scheduler->time());
        keepOwner(L, text, true, socket->url.host);
        socket->live->send(std::move(text));
    }
#endif
    return 0;
}

int socketClose(lua_State* L) {
    if (SocketRef* socket = socketAt(L, 1))
        closeSocket(L, **socket);
    return 0;
}

int socketIndex(lua_State* L) {
    SocketRef socket = checkSocket(L, 1);
    std::string_view key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
    if (key == "Send")
        pushApi(L, describeApi("WebSocket:Send", "Send", socketSend, nullptr, true, nullptr), 0, "");
    else if (key == "Close")
        pushApi(L, describeApi("WebSocket:Close", "Close", socketClose, nullptr, true, nullptr), 0, "");
    else if (key == "OnMessage" && !socket->closed)
        pushSignal(L, socket->onMessage);
    else if (key == "OnClose" && !socket->closed)
        pushSignal(L, socket->onClose);
    else
        lua_pushnil(L);
    return 1;
}

// by LeakD - leakd.fr
#ifdef _WIN32
class Line final : public Outside {
public:
    explicit Line(SocketRef socket) : socket_(std::move(socket)) {
        const auto known = manners().find(address());
        if (known == manners().end())
            return;
        socket_->slowest = known->second.slowest;
        socket_->silences = known->second.asked;
        socket_->silentOne = known->second.silent;
    }
    ~Line() override {
        const Socket& s = *socket_;
        if (manners().size() < 1000 && s.reconnects == 0)
            manners()[address()] = {s.slowest, !s.ever, s.silences > 0 || (s.owing > 0 && !s.answerDue())};
    }

    bool arrived() const override { return next_ ? next_->done.load(std::memory_order_acquire) : socket_->live && socket_->live->arrived(); }
    double patience(double seconds) const override {
        const Socket& s = *socket_;
        if (s.closed || !listened())
            return 0;
        if (next_)
            return seconds;
        if (s.answerDue())
            return std::min(seconds, std::max(s.window - Socket::since(s.asked), 0.0));
        if (const double greeting = s.greeting(); greeting > 0)
            return std::min(seconds, greeting);
        const double left = std::min((s.silentOne ? kStillSilent : kUnasked) - Socket::since(s.heard), kUnaskedInAll - s.unasked);
        return left > 0 ? std::min(seconds / kFaster, left) : 0;
    }
    void held(double seconds) override {
        if (!next_ && !socket_->answerDue())
            socket_->unasked += seconds;
    }
    bool owed(double) const override { return !socket_->closed && listened() && socket_->answerDue(); }
    bool late(double now) const override { return owed(now); }
    bool wanted() const override { return listened() && (arrived() || patience(1) > 0); }

    bool deliver(lua_State* L) override {
        Socket& s = *socket_;
        if (next_) {
            if (!next_->done.load(std::memory_order_acquire))
                return true;
            s.live = next_->made;
            s.open(next_->seconds);
            next_ = nullptr;
            if (s.live && s.closed)
                s.live->close();
            if (!s.live || s.closed) {
                if (!s.closed)
                    --stateOf(L).openSockets;
                return false;
            }
        }
        if (s.closed || !s.live->arrived())
            return !s.closed;
        const double now = envOf(L).scheduler->time();
        if (const auto at = s.live->firstAt(); s.owing && at >= s.firstAnswer() && s.madeUp < kMostMadeUp &&
                                               now - s.askedClock < std::chrono::duration<double>(at - s.asked).count()) {
            ++s.madeUp;
            return true;
        }
        s.madeUp = 0;
        bool ended = false;
        std::deque<WinSocket::Message> messages = s.live->take(ended, kMostAtOnce);
        for (WinSocket::Message& message : messages)
            keepOwner(L, message.text, false, s.url.host);
        if (!messages.empty())
            s.hear(size_t(std::count_if(messages.begin(), messages.end(), [least = s.firstAnswer()](const WinSocket::Message& m) { return m.at >= least; })), now);
        for (const WinSocket::Message& message : messages)
            s.onMessage->fire(L, [&](lua_State* to) {
                pushString(to, message.text);
                return 1;
            });
        if (!ended)
            return true;
        s.onClose->fire(L, [](lua_State*) { return 0; });
        s.owing = 0;
        if (s.reconnects++ < kMaxReconnects && !envOf(L).expired()) {
            next_ = std::make_shared<Next>();
            if (beside([next = next_, url = s.url, settings = networkOf(L)] {
                    const auto begun = Clock::now();
                    try {
                        next->made = WinSocket::open(url, *settings);
                    } catch (const std::exception&) {
                    }
                    next->seconds = std::chrono::duration<double>(Clock::now() - begun).count();
                    next->done.store(true, std::memory_order_release);
                    bell().ring();
                }))
                return true;
            next_ = nullptr;
        }
        s.live = nullptr;
        --stateOf(L).openSockets;
        return false;
    }

// leakd.fr
private:
    struct Next {
        std::shared_ptr<WinSocket> made;
        double seconds = 0;
        std::atomic<bool> done{false};
    };
    struct Manner {
        double slowest = 0;
        bool silent = false, asked = false;
    };
    static std::map<std::string, Manner>& manners() {
        static std::map<std::string, Manner>& all = *new std::map<std::string, Manner>;
        return all;
    }
    std::string address() const {
        const net::Url& u = socket_->url;
        return u.scheme + "://" + u.host + ":" + std::to_string(u.port) + u.path;
    }
    bool listened() const { return socket_->onMessage->hasListeners() || socket_->onClose->hasListeners(); }

    SocketRef socket_;
    std::shared_ptr<Next> next_;
};
#endif

[[noreturn]] void timedOut(lua_State* L, int seconds) {
    fail(L, "WebSocket timed out after " + std::to_string(seconds) + " seconds");
}

int pushSocket(lua_State* L, SocketRef socket) {
    lua_rawcheckstack(L, 2);
    void* memory = lua_newuserdatataggedwithmetatable(L, sizeof(SocketRef), kTagWebSocket);
    new (memory) SocketRef(std::move(socket));
    return 1;
}

#ifdef _WIN32
class Connecting final : public Awaited {
public:
    Connecting(lua_State* L, const net::Url& url) : url_(url), settings_(networkOf(L)) {}

private:
    void work() override {
        const auto begun = Clock::now();
        std::string error;
        if (net::reachable(*settings_, url_, error))
            live_ = WinSocket::open(url_, *settings_);
        else
            refused_ = true;
        seconds_ = std::chrono::duration<double>(Clock::now() - begun).count();
    }
    void tell(lua_State* L, bool came) override {
        --stateOf(L).openSockets;
        if (came && waiter.expired())
            live_ = nullptr;
    }
    int give(lua_State* L, bool came) override {
        if (!came || !live_)
            timedOut(L, came && refused_ ? 0 : 2);
        SocketRef socket = std::make_shared<Socket>();
        socket->url = url_;
        socket->live = std::move(live_);
        socket->open(seconds_);
        ++stateOf(L).openSockets;
        envOf(L).scheduler->addOutside(std::make_shared<Line>(socket));
        return pushSocket(L, std::move(socket));
    }

// by Prostone
    net::Url url_;
    std::shared_ptr<const Config> settings_;
    std::shared_ptr<WinSocket> live_;
    bool refused_ = false;
    double seconds_ = 0;
};
#endif

int connect(lua_State* L) {
    std::string text = checkString(L, 1);
    std::optional<net::Url> url = net::parseUrl(text);
    if (!url)
        timedOut(L, 0);
    Env& env = envOf(L);
    State& state = stateOf(L);
    if (net::socketAllowed(env.config, *url)) {
        if (state.openSockets >= kMaxSockets)
            fail(L, "WebSocket: too many connections");
#ifdef _WIN32
        ++state.openSockets;
        return waitFor(L, std::make_shared<Connecting>(L, *url));
#else
        fail(L, "WebSocket: network access is only implemented on Windows");
#endif
    }
    SocketRef socket = std::make_shared<Socket>();
    socket->url = *url;
    return yieldResults(L, pushSocket(L, std::move(socket)), kLatency);
}

void destroySocket(lua_State*, void* memory) {
    static_cast<SocketRef*>(memory)->~SocketRef();
}

void openWebSocket(Env& env) {
    lua_State* L = env.L;
    lua_newtable(L);
    lua_pushcfunction(L, socketIndex, "__index");
    lua_rawsetfield(L, -2, "__index");
    lua_pushliteral(L, "WebSocket");
    lua_rawsetfield(L, -2, "__type");
    lua_setuserdatametatable(L, kTagWebSocket);
    lua_setuserdatadtor(L, kTagWebSocket, destroySocket);

    for (const char* library : {"WebSocket", "websocket"}) {
        pushOpenLibrary(env, library);
        for (const char* name : {"connect", "Connect", "new", "New"}) {
            static constexpr const char* logNames[2][4] = {{"WebSocket.connect", "WebSocket.Connect", "WebSocket.new", "WebSocket.New"},
                {"websocket.connect", "websocket.Connect", "websocket.new", "websocket.New"}};
            int row = library[0] == 'w';
            int column = name[0] == 'c' ? 0 : name[0] == 'C' ? 1 : name[0] == 'n' ? 2 : 3;
            setApiFunction(L, -1, logNames[row][column], name, connect, resumeResults);
        }
        lua_pop(L, 1);
    }
}

// made by Prostone - leakd.fr
const Module kModule{openWebSocket};

}
}
