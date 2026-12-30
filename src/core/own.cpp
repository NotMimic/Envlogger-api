// LeakD Env Logger - by Prostone - leakd.fr
#include "core/own.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <lmcons.h>
#endif

namespace rbx::own {
namespace {

char little(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool hexadecimal(char c) { return digit(c) || (little(c) >= 'a' && little(c) <= 'f'); }
bool wordly(char c) { return digit(c) || (little(c) >= 'a' && little(c) <= 'z') || c == '_'; }

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        c = little(c);
    return out;
}

bool common(const std::string& name) {
    if (name.size() < 4)
        return true;
    static constexpr std::string_view words[] = {"user", "users", "admin", "administrator", "administrateur", "owner", "guest", "test", "tester", "public",
        "default", "root", "home", "desktop", "laptop", "windows", "server", "computer", "localhost", "ubuntu", "debian", "player", "roblox", "main",
        "name", "local", "system", "work", "office", "gamer", "games", "game", "master", "runner", "vagrant", "docker", "azureuser", "runneradmin"};
    return std::find(std::begin(words), std::end(words), lowered(name)) != std::end(words);
}

// by Prostone
std::string sixText(const unsigned char* a) {
    uint16_t part[8];
    for (int i = 0; i < 8; ++i)
        part[i] = uint16_t(a[2 * i] << 8 | a[2 * i + 1]);
    int from = -1, length = 1;
    for (int i = 0; i < 8; ++i) {
        int n = 0;
        while (i + n < 8 && !part[i + n])
            ++n;
        if (n > length)
            from = i, length = n;
        i += n;
    }
    std::string out;
    char text[8];
    for (int i = 0; i < 8; ++i) {
        if (i == from) {
            out += "::";
            i += length - 1;
            continue;
        }
        if (!out.empty() && out.back() != ':')
            out += ':';
        std::snprintf(text, sizeof text, "%x", unsigned(part[i]));
        out += text;
    }
    return out;
}

#ifdef _WIN32
std::string narrow(const wchar_t* s, int length) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, s, length, nullptr, 0, nullptr, nullptr);
    std::string out(size > 0 ? size_t(size) : 0, '\0');
    if (size > 0)
        WideCharToMultiByte(CP_UTF8, 0, s, length, out.data(), size, nullptr, nullptr);
    return out;
}

std::string variable(const wchar_t* name) {
    wchar_t value[1024];
    const DWORD n = GetEnvironmentVariableW(name, value, DWORD(std::size(value)));
    return n && n < std::size(value) ? narrow(value, int(n)) : std::string();
}

void readAddresses(std::vector<std::string>& out) {
    const HMODULE module = LoadLibraryExW(L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module)
        return;
    using Ask = ULONG(WINAPI*)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
    const auto ask = reinterpret_cast<Ask>(reinterpret_cast<void*>(GetProcAddress(module, "GetAdaptersAddresses")));
    ULONG size = 32768;
    std::vector<uint64_t> room;
    ULONG code = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; ask && attempt < 4 && code == ERROR_BUFFER_OVERFLOW; ++attempt) {
        room.assign(size / 8 + 1, 0);
        code = ask(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME, nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(room.data()), &size);
    }
    if (code == ERROR_SUCCESS)
        for (const IP_ADAPTER_ADDRESSES* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(room.data()); adapter; adapter = adapter->Next)
            for (const IP_ADAPTER_UNICAST_ADDRESS* one = adapter->FirstUnicastAddress; one; one = one->Next) {
                const sockaddr* at = one->Address.lpSockaddr;
                std::string text;
                if (at && at->sa_family == AF_INET) {
                    const auto* a = reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in*>(at)->sin_addr);
                    char four[16];
                    std::snprintf(four, sizeof four, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
                    if (a[0] != 127 && a[0] != 0)
                        text = four;
                } else if (at && at->sa_family == AF_INET6) {
                    text = sixText(reinterpret_cast<const unsigned char*>(&reinterpret_cast<const sockaddr_in6*>(at)->sin6_addr));
                    if (text == "::1" || text == "::")
                        text.clear();
                }
                if (!text.empty() && std::find(out.begin(), out.end(), text) == out.end())
                    out.push_back(text);
            }
    FreeLibrary(module);
}
#endif

// made by Prostone - leakd.fr
Names read() {
    Names out;
#ifdef _WIN32
    out.home = variable(L"USERPROFILE");
    if (out.home.empty())
        if (const std::string local = variable(L"LOCALAPPDATA"); lowered(local).ends_with("\\appdata\\local"))
            out.home = local.substr(0, local.size() - 14);
    wchar_t name[UNLEN + 1];
    DWORD length = DWORD(std::size(name));
    if (GetUserNameW(name, &length) && length > 1)
        out.user = narrow(name, int(length - 1));
    for (const COMPUTER_NAME_FORMAT kind : {ComputerNamePhysicalDnsHostname, ComputerNamePhysicalNetBIOS, ComputerNameDnsHostname, ComputerNameNetBIOS}) {
        wchar_t computer[256];
        length = DWORD(std::size(computer));
        if (GetComputerNameExW(kind, computer, &length) && length)
            if (const std::string one = lowered(narrow(computer, int(length))); std::find(out.computers.begin(), out.computers.end(), one) == out.computers.end())
                out.computers.push_back(one);
    }
    readAddresses(out.addresses);
#else
    if (const char* home = std::getenv("HOME"))
        out.home = home;
    if (const char* user = std::getenv("USER"))
        out.user = user;
#endif
    if (out.home.size() < 4)
        out.home.clear();
    if (common(out.user))
        out.user.clear();
    std::erase_if(out.computers, common);
    return out;
}

struct Held {
    std::mutex mutex;
    std::optional<Names> names;
};
Held& held() {
    static Held& one = *new Held;
    return one;
}

size_t rarest(std::string_view name) {
    constexpr std::string_view kOften = " etaoinsrlhdcum.fpg_wybv,k-x/j\\q:z";
    size_t best = 0, rank = 0;
    for (size_t i = 0; i < name.size(); ++i)
        if (const size_t at = std::min(kOften.find(name[i]), kOften.size()); at > rank)
            best = i, rank = at;
    return best;
}

// LeakD Env Logger
template <class Ends>
size_t find(std::string_view text, std::string_view name, size_t from, Ends ends) {
    if (name.empty())
        return std::string_view::npos;
    const size_t mark = rarest(name);
    for (size_t at = from + mark; at < text.size(); ++at) {
        const void* const next = std::memchr(text.data() + at, name[mark], text.size() - at);
        if (!next)
            break;
        at = size_t(static_cast<const char*>(next) - text.data());
        const size_t start = at - mark, end = start + name.size();
        if (end > text.size())
            break;
        if (text.compare(start, name.size(), name) == 0 && ends(start ? text[start - 1] : '\0', end < text.size() ? text[end] : '\0', end + 1 < text.size() ? text[end + 1] : '\0'))
            return start;
    }
    return std::string_view::npos;
}

bool wordEnds(char before, char after, char) { return !wordly(before) && !wordly(after); }
bool anyEnds(char, char after, char) { return !wordly(after); }
bool fourEnds(char before, char after, char next) { return !digit(before) && before != '.' && !digit(after) && !(after == '.' && digit(next)); }
bool sixEnds(char before, char after, char) { return !hexadecimal(before) && before != ':' && !hexadecimal(after) && after != ':'; }

template <class Ends>
bool replace(std::string& text, std::string& low, const std::string& name, std::string_view with, Ends ends) {
    size_t at = find(low, name, 0, ends);
    if (at == std::string::npos)
        return false;
    std::string out;
    size_t from = 0;
    for (; at != std::string::npos; at = find(low, name, from, ends)) {
        out.append(text, from, at - from);
        out += with;
        from = at + name.size();
    }
    out.append(text, from, std::string::npos);
    text = std::move(out);
    low = lowered(text);
    return true;
}

bool six(const std::string& address) { return address.find(':') != std::string::npos; }

bool privateFour(const std::string& a) {
    return a.starts_with("10.") || a.starts_with("192.168.") || a.starts_with("169.254.") || a.starts_with("100.") ||
           (a.starts_with("172.") && a.size() > 6 && std::atoi(a.c_str() + 4) >= 16 && std::atoi(a.c_str() + 4) < 32);
}

// by LeakD
std::vector<std::pair<std::string, std::string>> writings(const std::string& home) {
    std::vector<std::pair<std::string, std::string>> out;
    const size_t name = home.find_last_of("\\/");
    const std::string other = home.substr(0, name + 1) + "user";
    auto with = [](std::string s, std::string_view sign) {
        std::string made;
        for (char c : s)
            c == '\\' ? made += sign : made += c;
        return made;
    };
    for (std::string_view sign : {"\\", "/", "\\\\", "%5c", "%2f"})
        if (std::pair<std::string, std::string> one{lowered(with(home, sign)), with(other, sign)}; std::find(out.begin(), out.end(), one) == out.end())
            out.push_back(std::move(one));
    return out;
}

bool tellsWhoAsks(std::string_view host, std::string_view path) {
    if (path.find("/cdn-cgi/trace") != std::string_view::npos)
        return true;
    for (std::string_view site : {"ipify.org", "icanhazip.com", "ifconfig.me", "ifconfig.co", "ifconfig.io", "ipinfo.io", "ip-api.com", "ipapi.co", "ipapi.is", "ipapi.com",
             "ipwho.is", "ipwhois.app", "ipwhois.io", "checkip.amazonaws.com", "checkip.dyndns.org", "ident.me", "tnedi.me", "ipecho.net", "myexternalip.com", "wtfismyip.com",
             "myip.com", "my-ip.io", "seeip.org", "ip.sb", "freegeoip.app", "geojs.io", "db-ip.com", "httpbin.org", "httpbingo.org", "httpbun.com", "ipgeolocation.io",
             "bigdatacloud.net", "iplocation.net", "ip2location.io", "ipdata.co", "extreme-ip-lookup.com", "jsonip.com", "ipaddress.sh", "l2.io", "2ip.io", "eth0.me"})
        if (host == site || (host.size() > site.size() && host.ends_with(site) && host[host.size() - site.size() - 1] == '.'))
            return true;
    return false;
}

std::string firstPublic(std::string_view text) {
    for (size_t at = 0; at < text.size();) {
        if (!hexadecimal(text[at]) && text[at] != ':') {
            ++at;
            continue;
        }
        size_t end = at;
        while (end < text.size() && (hexadecimal(text[end]) || text[end] == ':' || text[end] == '.'))
            ++end;
        std::string word = lowered(text.substr(at, end - at));
        const bool part = at && wordly(text[at - 1]);
        at = end;
        while (!word.empty() && word.back() == '.')
            word.pop_back();
        if (part)
            continue;
        if (std::count(word.begin(), word.end(), ':') >= 2 && word.find('.') == std::string::npos && word.size() >= 7 && word.find(":::") == std::string::npos) {
            if (word.starts_with('2') || word.starts_with('3'))
                return word;
            continue;
        }
        unsigned a = 0, b = 0, c = 0, d = 0;
        int used = 0;
        if (word.size() <= 15 && std::sscanf(word.c_str(), "%3u.%3u.%3u.%3u%n", &a, &b, &c, &d, &used) == 4 && size_t(used) == word.size() && a < 224 && a != 0 &&
            a != 127 && b < 256 && c < 256 && d < 256 && !privateFour(word))
            return word;
    }
    return {};
}

// Discord: prostone_hel - leakd.fr
}

const Names& names() {
    Held& all = held();
    std::lock_guard lock(all.mutex);
    if (!all.names)
        all.names = read();
    return *all.names;
}

void setNames(Names names) {
    Held& all = held();
    std::lock_guard lock(all.mutex);
    for (std::string& address : names.addresses)
        address = lowered(address);
    all.names = std::move(names);
}

void known(std::string_view given) {
    names();
    const std::string text = lowered(given);
    Held& all = held();
    std::lock_guard lock(all.mutex);
    Names& mine = *all.names;
    if (find(text, lowered(mine.user), 0, wordEnds) != std::string_view::npos)
        mine.user.clear();
    std::erase_if(mine.computers, [&](const std::string& name) { return find(text, lowered(name), 0, wordEnds) != std::string_view::npos; });
    std::erase_if(mine.addresses, [&](const std::string& address) {
        return (six(address) ? find(text, address, 0, sixEnds) : find(text, address, 0, fourEnds)) != std::string_view::npos;
    });
}

std::string hide(std::string& text, Way way) {
    if (text.size() < 4)
        return {};
    const Names mine = names();
    std::string found, low = lowered(text);
    auto note = [&](const char* what) {
        if (found.find(what) == std::string::npos)
            found += (found.empty() ? "" : ", ") + std::string(what);
    };
    for (const std::string& address : mine.addresses)
        if (six(address) ? replace(text, low, address, "2001:db8::10", sixEnds) : replace(text, low, address, privateFour(address) ? "192.168.0.10" : "203.0.113.10", fourEnds))
            note("an address of this computer");
    if (const std::string last = lowered(mine.home.substr(mine.home.find_last_of("\\/") + 1)); !last.empty() && find(low, last, 0, anyEnds) != std::string::npos)
        for (const auto& [home, other] : writings(mine.home))
            if (replace(text, low, home, other, anyEnds))
                note("the folder of its user");
    for (const std::string& name : mine.computers)
        if (replace(text, low, lowered(name), "DESKTOP-PC", wordEnds))
            note("its name");
    if (way == Way::Out && !mine.user.empty() && replace(text, low, lowered(mine.user), "user", wordEnds))
        note("the name of its user");
    return found;
}

// by LeakD - leakd.fr
void learn(std::string_view url, std::string_view answer) {
    size_t start = url.find("://");
    if (start == std::string_view::npos || answer.size() > (64u << 10))
        return;
    start += 3;
    const std::string_view rest = url.substr(start), authority = rest.substr(0, rest.find_first_of("/?#"));
    std::string host = lowered(authority.substr(authority.rfind('@') == std::string_view::npos ? 0 : authority.rfind('@') + 1));
    host.erase(std::min(host.find(':'), host.size()));
    if (!tellsWhoAsks(host, rest))
        return;
    const std::string address = firstPublic(answer);
    if (address.empty() || lowered(url).find(address) != std::string::npos)
        return;
    names();
    Held& all = held();
    std::lock_guard lock(all.mutex);
    if (std::vector<std::string>& list = all.names->addresses; std::find(list.begin(), list.end(), address) == list.end())
        list.push_back(address);
}

std::string shown(const std::string& path) {
    const bool whole = (path.size() > 2 && path[1] == ':') || path.starts_with('/') || path.starts_with('\\');
    const size_t name = path.find_last_of("\\/");
    return whole && name != std::string::npos && name + 1 < path.size() ? path.substr(name + 1) : path;
}

}
