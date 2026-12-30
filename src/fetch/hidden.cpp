// LeakD Env Logger - by Prostone - leakd.fr
#define _CRT_SECURE_NO_WARNINGS
#include "fetch/hidden.h"

#include "core/text.h"

#include <algorithm>
#include <cstdio>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rbx::fetch {
namespace {

constexpr std::string_view kMask = "***";
constexpr size_t kMinToken = 24;
constexpr size_t kMinPiece = 16;
constexpr size_t kMinStart = 4;
constexpr size_t kMaxTokens = 2000;
constexpr size_t kMinNamed = 8;
constexpr size_t kMaxField = 2048;
constexpr size_t kMaxScanned = size_t(1) << 18;
constexpr size_t kBlock = size_t(1) << 20;

bool isWord(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-'; }

bool isToken(std::string_view s) {
    return s.size() >= kMinToken && std::any_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }) &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return isWord(c) || c == '%' || c == '+' || c == '/' || c == '='; }) &&
           s.find("%2F") == s.npos && s.find("%2f") == s.npos;
}

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    return out;
}

bool holdsAny(const std::string& name, std::initializer_list<std::string_view> words) {
    return std::any_of(words.begin(), words.end(), [&](std::string_view word) { return name.find(word) != name.npos; });
}

// leakd.fr
}

void Hidden::add(std::string_view token) {
    if (tokens_.size() < kMaxTokens && std::find(tokens_.begin(), tokens_.end(), token) == tokens_.end())
        tokens_.insert(std::find_if(tokens_.begin(), tokens_.end(), [&](const std::string& t) { return t.size() < token.size(); }), std::string(token));
}

void Hidden::field(std::string_view named, std::string_view value) {
    const std::string name = lowered(named);
    if (value.size() < kMinNamed || value.size() > kMaxField || name == "author" || holdsAny(name, {"hash", "sha", "version", "build", "job", "url"}))
        return;
    const bool said = holdsAny(name, {"token", "ticket", "secret", "session", "signature", "password", "cookie", "jwt", "nonce", "challenge", "credential", "auth", "proof"});
    if (said ? value.find_first_of(" \t{}<>") == value.npos && value.find_first_of("0123456789") != value.npos : isToken(value))
        add(value);
}

void Hidden::body(std::string_view text) {
    text = text.substr(0, kMaxScanned);
    if (const size_t first = text.find_first_not_of(" \t\r\n"); first == text.npos || (text[first] != '{' && text[first] != '[')) {
        if (text.find_first_of(" \t\r\n") != text.npos)
            return;
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find('&', at), text.size()), equals = text.find('=', at);
            if (equals < end)
                field(text.substr(at, equals - at), text.substr(equals + 1, end - equals - 1));
            at = end + 1;
        }
        return;
    }
    std::string_view name;
    for (size_t at = 0; (at = text.find('"', at)) != text.npos;) {
        size_t end = at + 1;
        while (end < text.size() && text[end] != '"')
            end += text[end] == '\\' ? 2 : 1;
        if (end >= text.size())
            break;
        const std::string_view string = text.substr(at + 1, end - at - 1);
        at = end + 1;
        const size_t next = text.find_first_not_of(" \t\r\n", at);
        if (next != text.npos && text[next] == ':') {
            name = string;
        } else if (!name.empty()) {
            field(name, string);
            if (next == text.npos || text[next] != ',' )
                name = {};
        }
    }
}

// by Prostone
void Hidden::header(std::string_view named, std::string_view value) {
    const std::string name = lowered(named);
    if (name.starts_with("roblox-") || name.starts_with("potassium-") || name.starts_with("content-"))
        return;
    if (name.find("cookie") != name.npos) {
        for (size_t at = 0; at < value.size();) {
            const size_t end = std::min(value.find(';', at), value.size()), equals = value.find('=', at);
            if (equals < end)
                field("cookie", value.substr(equals + 1, end - equals - 1));
            at = end + 1;
        }
    } else {
        const size_t blank = value.rfind(' ');
        field(name, value.substr(blank == value.npos ? 0 : blank + 1));
    }
}

void Hidden::address(std::string_view url) {
    for (size_t at = url.find('?'); at != url.npos;) {
        const size_t end = url.find_first_of("&;#", at + 1);
        std::string_view pair = url.substr(at + 1, end == url.npos ? end : end - at - 1);
        const std::string_view token = pair.substr(std::min(pair.find('=') + 1, pair.size()));
        if (isToken(token))
            add(token);
        at = end;
    }
}

std::string Hidden::clean(std::string text) const {
    if (tokens_.empty())
        return text;
    for (const std::string& token : tokens_)
        for (size_t at = 0; (at = text.find(token, at)) != text.npos; at += kMask.size())
            text.replace(at, token.size(), kMask);
    for (size_t at = 0; (at = text.find("\"...", at)) != text.npos; ++at)
        for (const std::string& token : tokens_) {
            size_t n = std::min(token.size() - 1, at);
            while (n >= kMinStart && text.compare(at - n, n, token, 0, n) != 0)
                --n;
            if (n < kMinStart)
                continue;
            text.replace(at - n, n, kMask);
            at = at - n + kMask.size();
            break;
        }
    std::string out;
    size_t from = 0;
    for (size_t at = 0; at < text.size();) {
        if (!isWord((unsigned char)text[at])) {
            ++at;
            continue;
        }
        size_t end = at;
        while (end < text.size() && isWord((unsigned char)text[end]))
            ++end;
        size_t start = at > 0 && text[at - 1] == '\\' ? at + 1 : at;
        const std::string_view piece = std::string_view(text).substr(start, end - start);
        if (piece.size() >= kMinPiece &&
            std::any_of(tokens_.begin(), tokens_.end(), [&](const std::string& t) { return t.find(piece) != t.npos; })) {
            out.append(text, from, start - from).append(kMask);
            from = end;
        }
        at = end;
    }
    return from ? out.append(text, from) : text;
}

// made by Prostone - leakd.fr
bool Hidden::cleanFile(const std::string& path) const {
    if (tokens_.empty())
        return true;
    std::FILE* file = text::openFile(path, "r+b");
    if (!file)
        return false;
    std::string rest, block(kBlock, '\0');
    long long read = 0, written = 0;
    bool ok = true;
#ifdef _WIN32
    auto seek = [&](long long to) { return _fseeki64(file, to, SEEK_SET) == 0; };
#else
    auto seek = [&](long long to) { return fseeko(file, off_t(to), SEEK_SET) == 0; };
#endif
    while (ok) {
        ok = seek(read);
        const size_t n = ok ? std::fread(block.data(), 1, block.size(), file) : 0;
        ok = ok && !std::ferror(file);
        read += (long long)n;
        rest.append(block, 0, n);
        const size_t whole = n ? rest.rfind('\n') + 1 : rest.size();
        if (ok && whole) {
            const std::string line = clean(rest.substr(0, whole));
            ok = seek(written) && std::fwrite(line.data(), 1, line.size(), file) == line.size();
            written += (long long)line.size();
            rest.erase(0, whole);
        }
        if (!n)
            break;
    }
    ok = std::fflush(file) == 0 && ok;
#ifdef _WIN32
    ok = ok && _chsize_s(_fileno(file), written) == 0;
#else
    ok = ok && ftruncate(fileno(file), off_t(written)) == 0;
#endif
    return std::fclose(file) == 0 && ok;
}

}
