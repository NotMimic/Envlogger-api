// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/net.h"
#include "exec/system/ahead.h"
#include "exec/system/beside.h"
#include "exec/system/crypto.h"
#include "exec/system/file_hosts.h"
#include "exec/system/outgoing.h"
#include "exec/system/race.h"
#include "exec/system/remembered.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <winhttp.h>
#endif

namespace rbx::exec::system::net {
namespace {

constexpr size_t kMaxResponse = 16u << 20;
constexpr int kMaxRedirects = 50;
constexpr int kStepMs = 10000;
constexpr size_t kMaxAsked = 400, kMaxAskedOfHost = 150, kMaxTaken = size_t(512) << 20;

using Clock = std::chrono::steady_clock;

int stepTime(Clock::time_point deadline) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return static_cast<int>(std::clamp<long long>(left, 0, kStepMs));
}

// by Prostone
std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

#ifdef _WIN32
std::wstring widen(std::string_view s) {
    int size = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(size > 0 ? size : 0, L'\0');
    if (size > 0)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

std::string narrow(const wchar_t* s, size_t length) {
    int size = WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? size : 0, '\0');
    if (size > 0)
        WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(length), out.data(), size, nullptr, nullptr);
    return out;
}

bool privateV4(const unsigned char* a) {
    return a[0] == 0 || a[0] == 10 || a[0] == 127 || (a[0] == 100 && (a[1] & 0xC0) == 64) || (a[0] == 169 && a[1] == 254) ||
           (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) || (a[0] == 198 && (a[1] & 0xFE) == 18) || a[0] >= 224 ||
           (a[0] == 192 && a[1] == 0 && (a[2] == 0 || a[2] == 2)) || (a[0] == 192 && a[1] == 88 && a[2] == 99) || (a[0] == 198 && a[1] == 51 && a[2] == 100) ||
           (a[0] == 203 && a[1] == 0 && a[2] == 113) || (a[0] == 168 && a[1] == 63 && a[2] == 129 && a[3] == 16);
}

struct Own {
    std::vector<std::pair<std::vector<unsigned char>, unsigned>> places;

    Own() {
        using List = ULONG(WINAPI*)(ULONG, ULONG, void*, IP_ADAPTER_ADDRESSES*, ULONG*);
        HMODULE module = LoadLibraryExW(L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const List list = module ? reinterpret_cast<List>(reinterpret_cast<void*>(GetProcAddress(module, "GetAdaptersAddresses"))) : nullptr;
        std::vector<ULONG64> room(4096);
        ULONG size = 0, error = ERROR_BUFFER_OVERFLOW;
        for (int attempt = 0; list && error == ERROR_BUFFER_OVERFLOW && attempt < 4; ++attempt) {
            room.resize(std::max<size_t>(room.size(), size / sizeof(ULONG64) + 1));
            size = static_cast<ULONG>(room.size() * sizeof(ULONG64));
            error = list(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME, nullptr,
                reinterpret_cast<IP_ADAPTER_ADDRESSES*>(room.data()), &size);
        }
        if (error != ERROR_SUCCESS)
            return;
        for (auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(room.data()); adapter; adapter = adapter->Next)
            for (auto* one = adapter->FirstUnicastAddress; one; one = one->Next) {
                const sockaddr* address = one->Address.lpSockaddr;
                if (address->sa_family == AF_INET) {
                    const auto* a = reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in*>(address)->sin_addr);
                    places.push_back({{a, a + 4}, 32});
                } else if (address->sa_family == AF_INET6) {
                    const auto* a = reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr);
                    places.push_back({{a, a + 16}, std::clamp<unsigned>(one->OnLinkPrefixLength, 48, 128)});
                }
            }
    }
    bool holds(const unsigned char* address, size_t size) const {
        return std::any_of(places.begin(), places.end(), [&](const auto& place) {
            const auto& [own, bits] = place;
            if (own.size() != size || std::memcmp(own.data(), address, bits / 8) != 0)
                return false;
            return bits % 8 == 0 || ((own[bits / 8] ^ address[bits / 8]) >> (8 - bits % 8)) == 0;
        });
    }
};

// made by Prostone - leakd.fr
bool isOwn(const unsigned char* address, size_t size) {
    static std::mutex& one = *new std::mutex;
    static Own* own = nullptr;
    static Clock::time_point read;
    std::lock_guard lock(one);
    if (!own || Clock::now() - read > std::chrono::seconds(30)) {
        delete std::exchange(own, new Own);
        read = Clock::now();
    }
    return own->holds(address, size);
}
bool closedV4(const unsigned char* a) { return privateV4(a) || isOwn(a, 4); }

bool privateAddress(const sockaddr* address) {
    if (address->sa_family == AF_INET)
        return closedV4(reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in*>(address)->sin_addr));
    if (address->sa_family != AF_INET6)
        return true;
    const unsigned char* a = reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr);
    static const unsigned char mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    static const unsigned char nat64[12] = {0, 0x64, 0xFF, 0x9B};
    if (std::memcmp(a, mapped, 12) == 0 || std::memcmp(a, nat64, 12) == 0)
        return closedV4(a + 12);
    if ((a[0] & 0xE0) != 0x20)
        return true;
    if (a[0] == 0x20 && a[1] == 0x02)
        return closedV4(a + 2);
    if ((a[0] == 0x20 && a[1] == 0x01 && (a[2] < 2 || (a[2] == 0x0D && a[3] == 0xB8))) || (a[0] == 0x3F && a[1] == 0xFF))
        return true;
    if ((a[8] & 0xFD) == 0 && a[9] == 0 && a[10] == 0x5E && a[11] == 0xFE)
        return true;
    return isOwn(a, 16);
}

struct Resolver {
    using Startup = int(WSAAPI*)(WORD, LPWSADATA);
    using Lookup = int(WSAAPI*)(const char*, const char*, const addrinfo*, addrinfo**);
    using Release = void(WSAAPI*)(addrinfo*);
    using Write = INT(WSAAPI*)(LPSOCKADDR, DWORD, LPWSAPROTOCOL_INFOW, LPWSTR, LPDWORD);
    Lookup lookup = nullptr;
    Release release = nullptr;
    Write write = nullptr;

    Resolver() {
        HMODULE module = LoadLibraryExW(L"ws2_32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            return;
        auto load = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(module, name)); };
        auto startup = reinterpret_cast<Startup>(load("WSAStartup"));
        WSADATA data;
        if (!startup || startup(MAKEWORD(2, 2), &data) != 0)
            return;
        lookup = reinterpret_cast<Lookup>(load("getaddrinfo"));
        release = reinterpret_cast<Release>(load("freeaddrinfo"));
        write = reinterpret_cast<Write>(load("WSAAddressToStringW"));
    }
};

// LeakD Env Logger
enum class Place { Public, Private, Unknown };

Place placeOf(const std::string& host, bool written = false) {
    static const Resolver resolver;
    addrinfo* list = nullptr;
    addrinfo numbers{};
    numbers.ai_flags = AI_NUMERICHOST;
    if (!resolver.lookup || resolver.lookup(host.c_str(), nullptr, written ? &numbers : nullptr, &list) != 0 || !list)
        return Place::Unknown;
    bool safe = true;
    for (addrinfo* a = list; a; a = a->ai_next)
        safe = safe && !privateAddress(a->ai_addr);
    resolver.release(list);
    return safe ? Place::Public : Place::Private;
}

std::vector<std::string> addressesOf(const std::string& host) {
    static const Resolver resolver;
    addrinfo* list = nullptr;
    std::vector<std::string> out;
    if (!resolver.lookup || resolver.lookup(host.c_str(), nullptr, nullptr, &list) != 0)
        return out;
    for (addrinfo* a = list; a; a = a->ai_next) {
        wchar_t text[64];
        DWORD size = DWORD(std::size(text));
        if (resolver.write && resolver.write(a->ai_addr, DWORD(a->ai_addrlen), nullptr, text, &size) == 0 && size > 1)
            if (std::string one = narrow(text, size - 1); std::find(out.begin(), out.end(), one) == out.end())
                out.push_back(std::move(one));
    }
    resolver.release(list);
    return out;
}

std::wstring widenBytes(std::string_view s) {
    std::wstring out;
    for (char c : s)
        out += static_cast<wchar_t>(static_cast<unsigned char>(c));
    return out;
}

std::string narrowBytes(const wchar_t* s, size_t length) {
    std::string out;
    for (size_t i = 0; i < length; ++i)
        out += s[i] < 256 ? static_cast<char>(s[i]) : '?';
    return out;
}

// by LeakD
struct Handle {
    HINTERNET h = nullptr;
    Handle(HINTERNET handle) : h(handle) {}
    ~Handle() {
        if (h)
            WinHttpCloseHandle(h);
    }
    operator HINTERNET() const { return h; }
};

HINTERNET lasting(const std::wstring& proxy) {
    static std::mutex& one = *new std::mutex;
    static std::map<std::wstring, HINTERNET>& all = *new std::map<std::wstring, HINTERNET>;
    std::lock_guard lock(one);
    HINTERNET& session = all[proxy];
    if (!session)
        session = WinHttpOpen(L"", proxy.empty() ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_NAMED_PROXY,
            proxy.empty() ? WINHTTP_NO_PROXY_NAME : proxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
    return session;
}

struct Proxy {
    std::string at, user;
};

Response exchangeOnce(const Proxy& by, const Url& url, const Request& request, Clock::time_point deadline, bool anywhere, bool& ended, const Lane& lane = {}) {
    const bool proxied = !by.at.empty() && !(anywhere && placeOf(url.host) == Place::Private);
    Response response;
    const int timeoutMs = std::max(1, stepTime(deadline));
    const AddressGuard* watching = nullptr;
    auto failed = [&](const char* step) {
        DWORD code = GetLastError();
        response = Response{};
        if (watching && watching->refused()) {
            response.error = "refusing a local or private address for " + url.host;
            response.curlError = "Could not connect to server";
            return response;
        }
        response.error = watching && watching->beaten() ? "another connection was first" : std::string(step) + " failed (" + std::to_string(code) + ")";
        const bool connected = watching && watching->connected(), answered = watching && watching->answered();
        ended = watching && watching->kept() && !answered && (code == ERROR_WINHTTP_CONNECTION_ERROR || code == ERROR_WINHTTP_INVALID_SERVER_RESPONSE);
        if (proxied && !connected)
            response.error = "the proxy did not answer (" + std::to_string(code) + ")";
        response.curlError = code == ERROR_WINHTTP_NAME_NOT_RESOLVED ? "Could not resolve hostname"
                             : code == ERROR_WINHTTP_TIMEOUT         ? "Timeout was reached"
                             : code == ERROR_WINHTTP_SECURE_FAILURE || (url.scheme == "https" && connected && !watching->sent()) ? "SSL connect error"
                             : answered                              ? "Weird server reply"
                             : connected                             ? "Server returned nothing (no headers, no data)"
                                                                     : "Could not connect to server";
        return response;
    };
    const std::wstring proxy = proxied ? widen(by.at) : std::wstring();
    Handle own(request.unseen ? nullptr : WinHttpOpen(L"", proxied ? WINHTTP_ACCESS_TYPE_NAMED_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY,
        proxied ? proxy.c_str() : WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    const HINTERNET session = request.unseen ? lasting(proxy) : own.h;
    if (!session)
        return failed("open");
    if (own)
        WinHttpSetTimeouts(own, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    Handle connection(WinHttpConnect(session, widen(url.host).c_str(), static_cast<INTERNET_PORT>(url.port), 0));
    if (!connection)
        return failed("connect");
    Handle handle(WinHttpOpenRequest(connection, widen(request.method).c_str(), widen(url.path).c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        (url.scheme == "https" ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_ESCAPE_DISABLE | WINHTTP_FLAG_ESCAPE_DISABLE_QUERY));
    if (!handle)
        return failed("request");
    if (!own)
        WinHttpSetTimeouts(handle, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    lead(handle, url, lane);
    AddressGuard guard;
    watching = &guard;
    struct Release {
        const AddressGuard& guard;
        Handle& handle;
        ~Release() {
            if (guard.closed())
                handle.h = nullptr;
        }
    } release{guard, handle};
    if (!guard.arm(handle, anywhere || proxied, lane))
        return failed("callback");
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    const bool named407 = proxied && !by.user.empty();
    DWORD features = WINHTTP_DISABLE_COOKIES | (named407 ? 0 : WINHTTP_DISABLE_AUTHENTICATION);
    DWORD logon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    if (!WinHttpSetOption(handle, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never) ||
        !WinHttpSetOption(handle, WINHTTP_OPTION_DISABLE_FEATURE, &features, sizeof features) ||
        !WinHttpSetOption(handle, WINHTTP_OPTION_AUTOLOGON_POLICY, &logon, sizeof logon))
        return failed("options");
    if (url.scheme == "https" && !asksNoCertificateAddress(handle) && proxied)
        return failed("certificate options");
    if (request.unseen && url.scheme == "https") {
        DWORD http2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
        WinHttpSetOption(handle, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &http2, sizeof http2);
    }
    std::vector<std::string> named;
    for (const auto& [name, value] : request.headers) {
        std::wstring line = widenBytes(name + ": " + value);
        const bool again = lower(name) != "user-agent" && std::find(named.begin(), named.end(), lower(name)) != named.end();
        WinHttpAddRequestHeaders(handle, line.c_str(), static_cast<DWORD>(line.size()),
            WINHTTP_ADDREQ_FLAG_ADD | (again ? 0 : WINHTTP_ADDREQ_FLAG_REPLACE));
        named.push_back(lower(name));
    }
    if (!url.user.empty() && std::find(named.begin(), named.end(), "authorization") == named.end()) {
        std::wstring line = widenBytes("Authorization: Basic " + crypto::base64Encode(url.user));
        WinHttpAddRequestHeaders(handle, line.c_str(), static_cast<DWORD>(line.size()), WINHTTP_ADDREQ_FLAG_ADD);
    }
    WinHttpAddRequestHeaders(handle, L"Connection:", static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_REPLACE);
    DWORD length = static_cast<DWORD>(request.body.size());
    DWORD status = 0, size = sizeof status;
    for (bool again = false;; again = true) {
        if (!WinHttpSendRequest(handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                const_cast<char*>(length ? request.body.data() : nullptr), length, length, guard.context()) ||
            !WinHttpReceiveResponse(handle, nullptr))
            return failed("send");
        size = sizeof status;
        if (!WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                &size, WINHTTP_NO_HEADER_INDEX))
            return failed("status");
        if (status != HTTP_STATUS_PROXY_AUTH_REQ || !proxied)
            break;
        const size_t colon = by.user.find(':');
        if (again || !named407 ||
            !WinHttpSetCredentials(handle, WINHTTP_AUTH_TARGET_PROXY, WINHTTP_AUTH_SCHEME_BASIC, widen(by.user.substr(0, colon)).c_str(),
                widen(by.user.substr(colon + 1)).c_str(), nullptr)) {
            response.error = named407 ? "the proxy refused its name and password" : "the proxy asks for a name and a password";
            response.curlError = "Could not connect to server";
            return response;
        }
    }
    response.status = static_cast<int>(status);
    std::vector<wchar_t> raw(32768);
    response.statusMessage = statusText(response.status);
    size = static_cast<DWORD>(raw.size() * sizeof(wchar_t));
    if (WinHttpQueryHeaders(handle, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &size,
            WINHTTP_NO_HEADER_INDEX)) {
        std::string text = narrowBytes(raw.data(), size / sizeof(wchar_t));
        size_t start = text.find("\r\n");
        while (start != std::string::npos) {
            start += 2;
            size_t end = text.find("\r\n", start);
            std::string line = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            size_t colon = line.find(": ");
            if (colon != std::string::npos && colon > 0 && colon + 2 < line.size())
                response.headers.emplace_back(line.substr(0, colon), line.substr(colon + 2));
            start = end;
        }
    }
    std::vector<char> chunk(65536);
    for (;;) {
        DWORD patience = static_cast<DWORD>(stepTime(deadline)), available = 0, got = 0;
        if (!patience) {
            response = Response{};
            response.error = "the response took too long";
            response.curlError = "Timeout was reached";
            return response;
        }
        WinHttpSetOption(handle, WINHTTP_OPTION_RECEIVE_TIMEOUT, &patience, sizeof patience);
        if (!WinHttpQueryDataAvailable(handle, &available))
            return failed("read");
        if (!available)
            break;
        if (!WinHttpReadData(handle, chunk.data(), std::min(available, static_cast<DWORD>(chunk.size())), &got))
            return failed("read");
        if (!got)
            break;
        if (response.body.size() + got > kMaxResponse) {
            response.error = "response too large";
            return response;
        }
        response.body.append(chunk.data(), got);
    }
    for (const auto& [name, value] : response.headers) {
        if (lower(name) != "content-length" || request.method == "HEAD" || response.status == 204 || response.status == 205 || response.status == 304)
            continue;
        if (response.body.size() < std::strtoull(value.c_str(), nullptr, 10)) {
            response.error = "the answer was cut short";
            response.curlError = "Transferred a partial file";
            return response;
        }
    }
    response.ok = true;
    return response;
}

// Discord: prostone_hel - leakd.fr
Response exchange(const Config& config, const Url& url, const Request& request, Clock::time_point deadline, bool anywhere, bool harmless) {
    for (int attempt = 0;; ++attempt) {
        bool ended = false;
        Response response = exchangeOnce({config.httpProxy, config.httpProxyUser}, url, request, deadline, anywhere, ended);
        if (!ended || !harmless || attempt == 3)
            return response;
    }
}

Response exchangeWithRelay(const Url& relay, Request request, Clock::time_point deadline, bool harmless) {
    struct Got {
        Response response;
        bool ended = false;
    };
    const auto held = std::make_shared<const Request>(std::move(request));
    for (int attempt = 0;; ++attempt) {
        std::optional<Got> got = race<Got>(
            [held, relay, deadline](const Lane& lane) {
                Got one;
                one.response = exchangeOnce({}, relay, *held, deadline, true, one.ended, lane);
                return one;
            },
            deadline);
        if (!got) {
            Response none;
            none.error = "no connection in time";
            none.curlError = "Timeout was reached";
            return none;
        }
        if (!got->ended || !harmless || attempt == 3)
            return std::move(got->response);
    }
}
#endif

#ifdef _WIN32
Response relayed(const Config& config, const Url& url, const Request& request, Clock::time_point deadline) {
    Response response;
    auto failed = [&](std::string error, const char* curlError) {
        response = Response{};
        response.error = std::move(error);
        response.curlError = curlError;
        return response;
    };
    const std::optional<Url> relay = parseUrl(config.httpRelay);
    if (!relay)
        return failed("the relay's address cannot be read", "Could not connect to server");
    Request outer{config.httpRelay, "POST", {{"X-Relay-Key", config.httpRelayKey}, {"Content-Type", "application/octet-stream"}}, {}};
    outer.unseen = true;
    std::string& text = outer.body;
    text = request.method + " " + url.scheme + " " + url.host + " " + std::to_string(url.port) + " " + url.path + "\n";
    auto given = [&](const char* name) {
        return std::any_of(request.headers.begin(), request.headers.end(), [&](const auto& h) { return lower(h.first) == name; });
    };
    auto add = [&](const std::string& name, const std::string& value) {
        std::string line = name + ": " + value;
        std::erase_if(line, [](char c) { return c == '\r' || c == '\n' || c == '\0'; });
        text += line + "\n";
    };
    if (!given("host")) {
        const std::string host = url.host.find(':') != std::string::npos ? "[" + url.host + "]" : url.host;
        add("Host", url.port == (url.scheme == "https" ? 443 : 80) ? host : host + ":" + std::to_string(url.port));
    }
    if (!url.user.empty() && !given("authorization"))
        add("Authorization", "Basic " + crypto::base64Encode(url.user));
    for (const auto& [name, value] : request.headers)
        if (const std::string known = lower(name); known != "content-length" && known != "transfer-encoding" && name.find_first_of(" \t:") == std::string::npos)
            add(name, value);
    if (!request.body.empty() || request.method == "POST")
        add("Content-Length", std::to_string(request.body.size()));
    text += "\n" + request.body;

// by LeakD - leakd.fr
    Response answer = exchangeWithRelay(*relay, std::move(outer), deadline, request.method == "GET" || request.method == "HEAD");
    if (!answer.ok)
        return failed("the relay did not answer: " + answer.error, answer.curlError == "Timeout was reached" ? "Timeout was reached" : "Could not connect to server");
    if (std::none_of(answer.headers.begin(), answer.headers.end(), [](const auto& h) { return lower(h.first) == "x-relay"; }))
        return failed(answer.status == 404 ? "the relay refused its key" : "the relay answered " + std::to_string(answer.status), "Could not connect to server");
    std::string& data = answer.body;
    size_t end = data.find('\n');
    if (end == std::string::npos)
        return failed("the relay's answer cannot be read", "Could not connect to server");
    if (data.starts_with("0 ")) {
        const std::string reason = data.substr(2, end - 2);
        if (reason == "resolve")
            return failed("could not resolve host " + url.host, "Could not resolve hostname");
        if (reason == "private")
            return failed("refusing a local or private address for " + url.host, "Could not connect to server");
        if (reason == "tls")
            return failed("the relay does not accept the certificate of " + url.host, "SSL connect error");
        if (reason == "timeout")
            return failed(url.host + " did not answer in time", "Timeout was reached");
        if (reason == "connect")
            return failed("the relay could not connect to " + url.host, "Could not connect to server");
        return failed(url.host + " ended the connection", "Server returned nothing (no headers, no data)");
    }
    response.status = std::atoi(data.c_str());
    response.statusMessage = statusText(response.status);
    size_t length = std::string::npos;
    for (;;) {
        const size_t start = end + 1;
        end = data.find('\n', start);
        if (end == std::string::npos)
            return failed("the relay's answer cannot be read", "Could not connect to server");
        if (end == start)
            break;
        const std::string line = data.substr(start, end - start);
        const size_t colon = line.find(": ");
        if (colon == std::string::npos || colon == 0 || colon + 2 >= line.size())
            continue;
        response.headers.emplace_back(line.substr(0, colon), line.substr(colon + 2));
        if (lower(line.substr(0, colon)) == "content-length")
            length = std::strtoull(line.c_str() + colon + 2, nullptr, 10);
    }
    data.erase(0, end + 1);
    response.body = std::move(data);
    if (length != std::string::npos && response.body.size() < length && request.method != "HEAD" && response.status != 204 && response.status != 304) {
        response.error = "the answer was cut short";
        response.curlError = "Transferred a partial file";
        return response;
    }
    response.ok = true;
    return response;
}
#endif

// leakd.fr
std::string redirected(const Url& from, const std::string& location) {
    if (location.find("://") != std::string::npos)
        return location;
    std::string host = from.host.find(':') != std::string::npos ? "[" + from.host + "]" : from.host;
    std::string origin = from.scheme + "://" + host + ":" + std::to_string(from.port);
    if (location.rfind("//", 0) == 0)
        return from.scheme + ":" + location;
    if (!location.empty() && location.front() == '/')
        return origin + location;
    std::string directory = from.path.substr(0, from.path.find('?'));
    directory = directory.substr(0, directory.rfind('/') + 1);
    return origin + directory + location;
}

}

namespace {

int hexDigit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1;
}

std::string cleanPath(std::string_view path) {
    std::vector<std::string_view> kept;
    bool folder = true;
    for (size_t start = path.starts_with('/') ? 1 : 0; start <= path.size() && !path.empty();) {
        const size_t end = std::min(path.find('/', start), path.size());
        const std::string_view part = path.substr(start, end - start);
        folder = part == "." || part == "..";
        if (part == "..") {
            if (!kept.empty())
                kept.pop_back();
        } else if (part != ".") {
            kept.push_back(part);
        }
        start = end + 1;
    }
    std::string out;
    for (std::string_view part : kept) {
        out += '/';
        for (char c : part) {
            const unsigned char byte = static_cast<unsigned char>(c);
            if (byte < 128) {
                out += c;
                continue;
            }
            static constexpr char digits[] = "0123456789abcdef";
            (out += '%') += digits[byte >> 4];
            out += digits[byte & 15];
        }
    }
    return folder || out.empty() ? out + "/" : out;
}

// by Prostone
}

std::optional<Url> parseUrl(std::string_view text) {
    if (text.size() > 8192)
        return std::nullopt;
    for (char c : text)
        if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
            return std::nullopt;
    size_t colon = text.find("://");
    if (colon == std::string_view::npos)
        return std::nullopt;
    Url url;
    url.scheme = lower(text.substr(0, colon));
    if (url.scheme == "http" || url.scheme == "ws")
        url.port = 80;
    else if (url.scheme == "https" || url.scheme == "wss")
        url.port = 443;
    else
        return std::nullopt;
    std::string_view rest = text.substr(colon + 3);
    size_t end = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, end);
    std::string_view tail = end == std::string_view::npos ? std::string_view() : rest.substr(end);
    if (const size_t at = authority.rfind('@'); at != std::string_view::npos) {
        const std::string_view user = authority.substr(0, at);
        for (size_t i = 0; i < user.size(); ++i) {
            const int high = i + 2 < user.size() && user[i] == '%' ? hexDigit(user[i + 1]) : -1, low = high < 0 ? -1 : hexDigit(user[i + 2]);
            url.user += low < 0 ? user[i] : static_cast<char>(high * 16 + low);
            i += low < 0 ? 0 : 2;
        }
        if (user.find(':') == std::string_view::npos)
            url.user += ':';
        authority = authority.substr(at + 1);
    }
    if (authority.empty() || authority.find('\\') != std::string_view::npos || url.user.find_first_of("\r\n") != std::string::npos)
        return std::nullopt;
    std::string_view port;
    if (authority.front() == '[') {
        size_t close = authority.find(']');
        if (close == std::string_view::npos)
            return std::nullopt;
        url.host = lower(authority.substr(1, close - 1));
        port = authority.substr(close + 1);
        if (!port.empty() && port.front() != ':')
            return std::nullopt;
        if (url.host.find_first_not_of("0123456789abcdef:.") != std::string::npos)
            return std::nullopt;
    } else {
        size_t at = authority.find(':');
        url.host = lower(authority.substr(0, at));
        port = at == std::string_view::npos ? std::string_view() : authority.substr(at);
        if (url.host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-._") != std::string::npos)
            return std::nullopt;
    }
    if (url.host.empty())
        return std::nullopt;
    if (port.size() > 1) {
        int value = 0;
        for (char c : port.substr(1)) {
            if (c < '0' || c > '9' || value > 65535)
                return std::nullopt;
            value = value * 10 + (c - '0');
        }
        if (value > 65535)
            return std::nullopt;
        url.port = value;
    }
    tail = tail.substr(0, tail.find('#'));
    const size_t question = std::min(tail.find('?'), tail.size());
    url.path = cleanPath(tail.substr(0, question)) + std::string(tail.substr(question));
    return url;
}

// made by Prostone - leakd.fr
namespace {

bool listed(const std::vector<std::string>& hosts, const Url& url) {
    std::string withPort = url.host + ":" + std::to_string(url.port);
    return std::any_of(hosts.begin(), hosts.end(), [&](const std::string& entry) {
        std::string name = lower(entry);
        return name == url.host || name == withPort || name == "[" + url.host + "]";
    });
}

}

bool addressAllowed(const Config& config, const Url& url) {
    return (url.host == "localhost" || url.host.find(':') != std::string::npos ||
               url.host.find_first_not_of("0123456789.") == std::string::npos) &&
           listed(config.httpAllow, url);
}

bool direct(const Config& config, const Url& url) {
    if (config.httpRelay.empty() && config.httpProxy.empty() && !config.relayOnly)
        return true;
#ifdef _WIN32
    return addressAllowed(config, url) && placeOf(url.host) == Place::Private;
#else
    return addressAllowed(config, url);
#endif
}

#ifdef _WIN32
bool asksNoCertificateAddress(void* request) {
    constexpr DWORD kChainFlags = 148;
    DWORD quiet = 0x00002000 | 0x80000000;
    return WinHttpSetOption(request, kChainFlags, &quiet, sizeof quiet) != FALSE;
}

void lead(void* request, const Url& relay, const Lane& lane) {
    if (!lane.start)
        return;
    constexpr DWORD kResolutionHostname = 165;
    static std::mutex& one = *new std::mutex;
    static std::map<std::string, std::string>& best = *new std::map<std::string, std::string>;
    std::string to;
    if (lane.who == 1) {
        {
            std::lock_guard lock(one);
            to = best[relay.host];
        }
        std::lock_guard lock(lane.start->mutex);
        lane.start->first = to;
    } else {
        std::vector<std::string> all = addressesOf(relay.host);
        if (all.empty())
            return;
        {
            std::lock_guard lock(lane.start->mutex);
            const std::string first = lane.start->first.empty() ? all.front() : lane.start->first;
            std::stable_partition(all.begin(), all.end(), [&](const std::string& address) { return address != first; });
        }
        to = all[size_t(lane.who - 2) % all.size()];
        std::lock_guard lock(one);
        best[relay.host] = to;
    }
    std::wstring wide = widen(to);
    if (!wide.empty())
        WinHttpSetOption(request, kResolutionHostname, wide.data(), DWORD(wide.size()));
}

// LeakD Env Logger
struct AddressGuard::Callback {
    static void CALLBACK notify(HINTERNET handle, DWORD_PTR context, DWORD status, LPVOID information, DWORD) {
        AddressGuard* self = reinterpret_cast<AddressGuard*>(context);
        if (!self || self->closed())
            return;
        if (status == WINHTTP_CALLBACK_STATUS_SENDING_REQUEST && !self->lane_.take()) {
            self->beaten_ = true;
            WinHttpCloseHandle(handle);
            return;
        }
        self->connected_ = self->connected_ || status == WINHTTP_CALLBACK_STATUS_CONNECTED_TO_SERVER;
        self->sent_ = self->sent_ || status == WINHTTP_CALLBACK_STATUS_SENDING_REQUEST;
        if (status == WINHTTP_CALLBACK_STATUS_RESPONSE_RECEIVED && information)
            self->answered_ = self->answered_ || *static_cast<const DWORD*>(information) > 0;
        if (status != WINHTTP_CALLBACK_STATUS_CONNECTING_TO_SERVER || !information || self->anywhere_)
            return;
        const wchar_t* address = static_cast<const wchar_t*>(information);
        if (placeOf(narrow(address, std::wcslen(address))) == Place::Public)
            return;
        if (!self->refused_)
            WinHttpCloseHandle(handle);
        self->refused_ = true;
    }
};

constexpr DWORD kWatched = WINHTTP_CALLBACK_FLAG_CONNECT_TO_SERVER | WINHTTP_CALLBACK_FLAG_SEND_REQUEST | WINHTTP_CALLBACK_FLAG_RECEIVE_RESPONSE;

bool AddressGuard::arm(void* request, bool anywhere, Lane lane) {
    if (WinHttpSetStatusCallback(request, Callback::notify, kWatched, 0) == WINHTTP_INVALID_STATUS_CALLBACK)
        return false;
    request_ = request;
    anywhere_ = anywhere;
    lane_ = std::move(lane);
    return true;
}

void AddressGuard::disarm() {
    if (request_ && !closed())
        WinHttpSetStatusCallback(request_, nullptr, kWatched, 0);
    request_ = nullptr;
}
#endif

bool allowed(const Config& config, const Url& url) {
    return config.httpAnyPublic || config.internet || listed(config.httpAllow, url) || listed(config.httpPublic, url);
}

// by LeakD
bool socketAllowed(const Config& config, const Url& url) {
    if (config.httpRelay.empty() && !direct(config, url))
        return false;
    if (config.httpEverything)
        return true;
    if (config.httpReadOnly)
        return false;
    return config.internet ? listed(config.httpAllow, url) : allowed(config, url);
}

bool reachable(const Config& config, const Url& url, std::string& error) {
#ifdef _WIN32
    if (config.httpRelay.empty() && config.httpProxy.empty() && !direct(config, url)) {
        error = "nothing leaves this computer without your relay (--own-address allows it)";
        return false;
    }
    if (addressAllowed(config, url)) {
        static const int page = [] { const char* port = std::getenv("RBXENV_PAGE_PORT"); return port ? std::atoi(port) : 0; }();
        if (((url.port < 47830 || url.port > 47849) && url.port != page) || placeOf(url.host) == Place::Public)
            return true;
        error = "refusing the page of the logger on " + url.host;
        return false;
    }
    std::string name = url.host;
    while (name.ends_with('.'))
        name.pop_back();
    const std::string last = name.substr(name.rfind('.') + 1);
    const bool carried = !config.httpRelay.empty() ||
                         (!config.httpProxy.empty() && placeOf(config.httpProxy.substr(0, config.httpProxy.rfind(':'))) != Place::Private);
    Place place = placeOf(carried ? name : url.host, carried);
    if (carried && place == Place::Unknown) {
        if (!name.empty() && last != "localhost" && last != "local")
            return true;
        place = Place::Private;
    }
    if (place == Place::Unknown)
        error = "could not resolve host " + url.host;
    else if (place == Place::Private)
        error = "refusing a local or private address for " + url.host;
    return place == Place::Public;
#else
    error = "network access is only implemented on Windows";
    return false;
#endif
}

// Discord: prostone_hel - leakd.fr
const char* statusText(int status) {
    switch (status) {
    case 100: return "Continue";
    case 101: return "Switching Protocols";
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 203: return "Non-Authoritative Information";
    case 204: return "No Content";
    case 205: return "Reset Content";
    case 206: return "Partial Content";
    case 207: return "Multi-Status";
    case 208: return "Already Reported";
    case 226: return "IM Used";
    case 300: return "Multiple Choices";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 303: return "See Other";
    case 304: return "Not Modified";
    case 305: return "Use Proxy";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 402: return "Payment Required";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 406: return "Not Acceptable";
    case 407: return "Proxy Authentication Required";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 411: return "Length Required";
    case 412: return "Precondition Failed";
    case 413: return "Content Too Large";
    case 414: return "URI Too Long";
    case 415: return "Unsupported Media Type";
    case 416: return "Range Not Satisfiable";
    case 417: return "Expectation Failed";
    case 418: return "I'm a teapot";
    case 421: return "Misdirected Request";
    case 422: return "Unprocessable Content";
    case 423: return "Locked";
    case 424: return "Failed Dependency";
    case 425: return "Too Early";
    case 426: return "Upgrade Required";
    case 428: return "Precondition Required";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 451: return "Unavailable For Legal Reasons";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    case 505: return "HTTP Version Not Supported";
    case 506: return "Variant Also Negotiates";
    case 507: return "Insufficient Storage";
    case 508: return "Loop Detected";
    case 510: return "Not Extended";
    case 511: return "Network Authentication Required";
    default: return "";
    }
}

// by LeakD - leakd.fr
bool mayLeave(const Config& config, const std::string& method, const Url& url) {
    if (method == "GET" || method == "HEAD" || config.httpEverything)
        return true;
    if (!config.httpReadOnly)
        return !config.internet || listed(config.httpAllow, url);
    const std::vector<std::string>& hosts = postHosts();
    return method == "POST" && std::find(hosts.begin(), hosts.end(), lower(url.host)) != hosts.end() && (url.scheme == "https" || addressAllowed(config, url));
}

namespace {

std::mutex shared;

std::optional<Response> withoutAsking(const Config& config, const Request& request) {
    Response response;
    auto mock = config.httpMocks.find(request.url);
    if (mock != config.httpMocks.end()) {
        response.ok = true;
        response.source = "mock";
        response.status = mock->second.status;
        response.statusMessage = statusText(response.status);
        response.headers.assign(mock->second.headers.begin(), mock->second.headers.end());
        response.body = mock->second.body;
        return response;
    }
    std::optional<Url> url = parseUrl(request.url);
    if (!url || (url->scheme != "http" && url->scheme != "https")) {
        response.error = "invalid URL";
        response.curlError = "URL using bad/illegal format or missing URL";
        return response;
    }
    if (url->port == 0) {
        response.error = "port 0";
        response.curlError = "Could not connect to server";
        return response;
    }
    if (!mayLeave(config, request.method, *url) || !allowed(config, *url)) {
        if (url->host.ends_with(".invalid")) {
            response.error = "could not resolve host " + url->host;
            response.curlError = "Could not resolve hostname";
            return response;
        }
        response.ok = true;
        response.status = 200;
        response.statusMessage = "OK";
        response.headers = {{"Connection", "keep-alive"}, {"Content-Length", "0"}};
        return response;
    }
    return std::nullopt;
}

// leakd.fr
struct Had {
    std::map<std::string, size_t> ofHost;
    std::atomic<size_t> asked = 0, taken = 0;
};
Had& had() {
    static Had& all = *new Had;
    return all;
}

bool mayAsk(const Config& config, const Url& url, bool ahead, std::string& error) {
    if (!reachable(config, url, error))
        return false;
    Had& all = had();
    if (config.httpReadOnly && !listed(config.httpAllow, url) && all.taken >= kMaxTaken) {
        error = "this run received enough: " + std::to_string(all.taken >> 20) + " MB";
        return false;
    }
    if (!config.internet || ahead || listed(config.httpAllow, url))
        return true;
    std::lock_guard lock(shared);
    if (all.asked >= kMaxAsked || all.taken >= kMaxTaken) {
        error = "this run asked the internet for enough: " + std::to_string(all.asked) + " requests, " + std::to_string(all.taken >> 20) + " MB";
        return false;
    }
    if (all.ofHost[url.host] >= kMaxAskedOfHost) {
        error = "this run asked " + url.host + " " + std::to_string(kMaxAskedOfHost) + " times: no more (allow it with --allow-host)";
        return false;
    }
    ++all.asked, ++all.ofHost[url.host];
    return true;
}

Response oneHop(const Config& config, const std::string& address, const Url& url, const Request& request, Clock::time_point deadline, bool files) {
    Response response;
    std::optional<KeptAnswer> kept = files ? keptAnswer(address) : std::nullopt;
    if (kept && kept->fresh)
        return std::move(kept->response);
#ifdef _WIN32
    std::optional<Request> whether;
    if (kept && (!kept->etag.empty() || !kept->modified.empty())) {
        whether = request;
        whether->headers.emplace_back(kept->etag.empty() ? "If-Modified-Since" : "If-None-Match", kept->etag.empty() ? kept->modified : kept->etag);
    }
    const Request& sent = whether ? *whether : request;
    const bool anywhere = addressAllowed(config, url);
    response = config.httpRelay.empty() || (anywhere && placeOf(url.host) == Place::Private) ? exchange(config, url, sent, deadline, anywhere, sent.method == "GET" || sent.method == "HEAD")
                                                                                             : relayed(config, url, sent, deadline);
    if (!request.ahead)
        had().taken += response.body.size();
    if (whether && response.ok && response.status == 304)
        response = stillTheSame(std::move(*kept), response);
    if (files && response.ok && response.status == 200)
        beside([address, response] { keepAnswer(address, response); }, false);
#else
    response.error = "network access is only implemented on Windows";
#endif
    response.source = "live";
    return response;
}

// by Prostone
struct Hop {
    std::mutex mutex;
    std::condition_variable news;
    std::optional<Response> response;

    Response wait(Clock::time_point deadline) {
        std::unique_lock lock(mutex);
        if (news.wait_until(lock, deadline, [this] { return response.has_value(); }))
            return *response;
        Response late;
        late.error = "time limit reached";
        late.curlError = "Timeout was reached";
        return late;
    }
};

class Shortcuts {
public:
    Shortcuts(const Config& config, const Request& request, Clock::time_point deadline)
        : config_(config), request_(request), deadline_(deadline), files_(plainKind(config, request) && givesFiles(request.url)) {}
    ~Shortcuts() {
        if (first_)
            wayFound(request_.url, {}, {});
    }
    bool files() const { return files_; }

    std::optional<Response> straight() {
        const std::vector<std::string> next = files_ ? leadsTo(request_.url) : std::vector<std::string>();
        if (next.empty())
            return std::nullopt;
        begin(next.back());
        Way way = wayOf(request_.url, deadline_);
        first_ = way.first;
        if (!way.last.empty()) {
            begin(way.last);
            if (std::optional<Response> response = answered(way.last); response && response->ok && response->status == 200) {
                response->headers.insert(response->headers.begin(), way.redirects.begin(), way.redirects.end());
                return response;
            }
        }
        for (const std::string& address : next)
            begin(address);
        return std::nullopt;
    }
    std::optional<Response> answered(const std::string& address) {
        const auto at = hops_.find(address);
        return at == hops_.end() ? std::nullopt : std::optional<Response>(at->second->wait(deadline_));
    }
    void redirect(const std::string& from, const std::string& to) {
        if (files_)
            toldRedirect(from, to);
    }
    void end(const std::string& last, const Response& response, const Headers& redirects) {
        if (std::exchange(first_, false))
            wayFound(request_.url, response.ok && response.status == 200 && last != request_.url ? last : std::string(), redirects);
    }

// made by Prostone - leakd.fr
private:
    void begin(const std::string& address) {
        const std::optional<Url> url = parseUrl(address);
        std::string error;
        if (hops_.contains(address) || !url || !givesFiles(address) || !allowed(config_, *url) || !mayAsk(config_, *url, true, error))
            return;
        if (!held_)
            held_ = settingsOf(config_);
        auto hop = std::make_shared<Hop>();
        try {
            std::thread([hop, config = held_, address, url = *url, request = request_, deadline = deadline_] {
                Response response;
                try {
                    response = oneHop(*config, address, url, request, deadline, true);
                } catch (const std::exception&) {
                    response.error = "not enough memory";
                }
                std::lock_guard lock(hop->mutex);
                hop->response = std::move(response);
                hop->news.notify_all();
            }).detach();
        } catch (const std::system_error&) {
            return;
        }
        hops_[address] = hop;
    }

    const Config& config_;
    const Request& request_;
    const Clock::time_point deadline_;
    const bool files_;
    bool first_ = false;
    std::shared_ptr<const Config> held_;
    std::map<std::string, std::shared_ptr<Hop>> hops_;
};

Response follow(const Config& config, const Request& request, Clock::time_point deadline, std::vector<std::string>& contacted) {
    Response response;
    std::optional<Url> url = parseUrl(request.url);
    if (config.httpReadOnly || config.internet)
        deadline = std::min(deadline, Clock::now() + std::chrono::seconds(config.downloadSeconds));
    const std::string postedTo = url->host;
    Request next = request;
    Headers earlier;
    auto refused = [&](std::string error) {
        response = Response{};
        response.source = "live";
        response.error = std::move(error);
        response.curlError = "Could not connect to server";
        return response;
    };
    std::string address = request.url;
    Shortcuts shortcuts(config, request, deadline);
    bool asked = false;
    const int most = request.redirects < 0 ? kMaxRedirects : request.redirects;
    for (int hop = 0; hop <= most; ++hop) {
        if (request.secure && url->scheme != "https")
            return refused("refusing an address without https on " + url->host);
        if (!allowed(config, *url)) {
            refused("redirect to a host that is not allowed: " + url->host);
            response.refusedHost = url->host;
            return response;
        }
        std::string error;
        if (!stepTime(deadline)) {
            response = Response{};
            response.error = "time limit reached";
            return response;
        }
        if (!mayAsk(config, *url, request.ahead, error))
            return refused(std::move(error));
        if (!hop)
            if (std::optional<Response> straight = shortcuts.straight()) {
                if (std::string_view(straight->source) == "live")
                    contacted.push_back(url->host);
                return std::move(*straight);
            }
        std::optional<Response> there = shortcuts.answered(address);
        response = there && there->ok ? std::move(*there) : oneHop(config, address, *url, next, deadline, shortcuts.files() && givesFiles(address));
        if (std::string_view(response.source) == "live") {
            asked = true;
            if (!response.error.starts_with("refusing"))
                contacted.push_back(url->host);
        }
        std::optional<std::string> location;
        if (response.ok && response.status >= 300 && response.status < 400)
            for (const auto& [name, value] : response.headers)
                if (lower(name) == "location") {
                    location = value;
                    break;
                }
        if (!location)
            shortcuts.end(address, response, earlier);
        response.headers.insert(response.headers.begin(), earlier.begin(), earlier.end());
        if (!location) {
            response.source = asked ? "live" : response.source;
            return response;
        }
        earlier = response.headers;
        const std::string to = redirected(*url, *location);
        shortcuts.redirect(address, to);
        address = to;
        url = parseUrl(address);
        if (!url || (url->scheme != "http" && url->scheme != "https")) {
            response.ok = false;
            response.error = "invalid redirect";
            return response;
        }
        if (response.status == 301 || response.status == 302 || response.status == 303) {
            if (next.method == "POST")
                next.method = "GET";
            next.body.clear();
            std::erase_if(next.headers, [](const auto& h) { return lower(h.first) == "content-type" && h.second == "application/x-www-form-urlencoded"; });
        }
        if ((config.httpReadOnly || config.internet) && !config.httpEverything && request.method == "POST" && lower(url->host) != lower(postedTo))
            next.headers.clear();
        if (!mayLeave(config, next.method, *url))
            return refused("a " + next.method + " redirected to a host it is not allowed for: " + url->host);
    }
    response = Response{};
    response.source = "live";
    response.error = "too many redirects";
    response.curlError = "Number of redirects hit maximum amount";
    return response;
}

// LeakD Env Logger
Response reached(const Config& config, const Request& request, Clock::time_point deadline) {
    std::vector<std::string> contacted;
    Response response = follow(config, request, deadline, contacted);
    response.contacted = std::move(contacted);
    return response;
}

}

namespace {

struct Remembered {
    std::atomic<bool> on = false;
    std::map<std::string, std::pair<std::vector<Response>, size_t>> answers;
    size_t bytes = 0;
};
Remembered& remembered() {
    static Remembered& all = *new Remembered;
    return all;
}
constexpr size_t kMaxRemembered = 256u << 20;

}

std::string rememberedAs(const Request& request) {
    std::string key = request.method + "\n" + request.url + "\n";
    for (const auto& [name, value] : request.headers)
        key += name + ": " + value + "\n";
    return key += "\n" + request.body;
}

void startRun() {
    remembered().on = true;
    std::lock_guard lock(shared);
    for (auto& [_, answers] : remembered().answers)
        answers.second = 0;
}

std::shared_ptr<const Config> settingsOf(const Config& config) {
    auto out = std::make_shared<Config>();
    out->httpAllow = config.httpAllow, out->httpPublic = config.httpPublic;
    out->httpAnyPublic = config.httpAnyPublic, out->httpReadOnly = config.httpReadOnly;
    out->internet = config.internet, out->httpEverything = config.httpEverything;
    out->httpProxy = config.httpProxy, out->httpProxyUser = config.httpProxyUser;
    out->httpRelay = config.httpRelay, out->httpRelayKey = config.httpRelayKey;
    out->relayOnly = config.relayOnly;
    out->assetKey = config.assetKey;
    out->httpCache = config.httpCache && config.httpRecordDir.empty();
    out->downloadSeconds = config.downloadSeconds;
    out->jobId = config.jobId, out->randomSeed = config.randomSeed;
    out->executorName = config.executorName, out->executorVersion = config.executorVersion;
    return out;
}

// by LeakD
std::optional<Response> known(const Config& config, const Request& request, bool* earlier) {
    if (std::optional<Response> response = withoutAsking(config, request))
        return response;
    if (!remembered().on)
        return std::nullopt;
    const std::string key = rememberedAs(request);
    std::lock_guard lock(shared);
    auto before = remembered().answers.find(key);
    if (before == remembered().answers.end() || before->second.second >= before->second.first.size())
        return std::nullopt;
    if (earlier)
        *earlier = true;
    return before->second.first[before->second.second++];
}

Response ask(const Config& config, const Request& request, Clock::time_point deadline) {
    const Clock::time_point begun = Clock::now();
    Response response = askedAhead(config, request, deadline, reached);
    response.seconds = std::chrono::duration<double>(Clock::now() - begun).count();
    if (const std::string_view source = response.source; remembered().on && (source == "live" || source == "cached")) {
        const std::string key = rememberedAs(request);
        std::lock_guard lock(shared);
        if (remembered().bytes + response.body.size() < kMaxRemembered) {
            remembered().bytes += response.body.size() + key.size();
            auto& [given, next] = remembered().answers[key];
            given.push_back(response);
            if (next + 1 == given.size())
                ++next;
        }
    }
    return response;
}

void askAhead(const std::shared_ptr<const Config>& config, const Request& like, const std::vector<std::string>& addresses, Clock::time_point deadline) {
    std::vector<std::string> news;
    Request one = like;
    for (const std::string& address : addresses) {
        one.url = address;
        const std::string key = rememberedAs(one);
        std::lock_guard lock(shared);
        if (!remembered().answers.contains(key))
            news.push_back(address);
    }
    beginAhead(config, like, news, deadline, reached);
}

// Discord: prostone_hel - leakd.fr
Response perform(const Config& config, const Request& request, Clock::time_point deadline) {
    std::optional<Response> response = known(config, request);
    return response ? std::move(*response) : ask(config, request, deadline);
}

}
