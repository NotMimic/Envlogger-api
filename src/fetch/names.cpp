// LeakD Env Logger - by Prostone - leakd.fr
#include "fetch/names.h"

#include "core/text.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rbx::fetch {
namespace {

bool isAlnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

bool endsWith(std::string_view s, std::string_view end) {
    return s.size() > end.size() &&
           std::equal(end.begin(), end.end(), s.end() - end.size(), [](char a, char b) { return a == lower(b); });
}

std::string_view withoutScheme(std::string_view url) {
    size_t at = url.find("://");
    return at == std::string_view::npos ? url : url.substr(at + 3);
}

bool endsUrl(char c) {
    unsigned char u = static_cast<unsigned char>(c);
    return u <= 0x20 || u >= 0x7F || std::strchr("\"'`<>()[]{},;\\|", c) != nullptr;
}

bool startsUrl(std::string_view text, size_t at) {
    auto is = [&](std::string_view scheme) {
        return text.size() - at > scheme.size() &&
               std::equal(scheme.begin(), scheme.end(), text.begin() + at, [](char a, char b) { return a == lower(b); });
    };
    return is("http://") || is("https://");
}

}

std::string cleanName(std::string_view text, size_t max) {
    std::string out;
    for (char c : text.substr(0, 4096)) {
        char kept = isAlnum(c) || c == '-' || c == '.' ? c : '_';
        if ((kept == '_' || kept == '.') && !out.empty() && (out.back() == '_' || out.back() == '.')) {
            if (kept == '_' && out.back() == '.')
                out.back() = '_';
            continue;
        }
        out += kept;
    }
    auto trim = [&] {
        size_t start = out.find_first_not_of("._-");
        out.erase(0, std::min(start, out.size()));
        while (!out.empty() && (out.back() == '.' || out.back() == '_' || out.back() == '-'))
            out.pop_back();
    };
    trim();
    if (out.size() > max) {
        size_t tail = max / 2;
        out = out.substr(0, max - tail - 1) + '_' + out.substr(out.size() - tail);
        trim();
    }
    return out;
}

// made by Prostone - leakd.fr
std::string nameOfUrl(std::string_view url) {
    std::string rest(withoutScheme(url));
    if (size_t at = rest.find("/refs/heads/"); at != std::string::npos)
        rest.erase(at, std::strlen("/refs/heads"));
    if (size_t query = rest.find('?'); query != std::string::npos) {
        size_t dot = rest.find_last_of("./", query);
        if (dot != std::string::npos && rest[dot] == '.' && dot > rest.find('/') && query - dot > 1 && query - dot <= 6 &&
            std::all_of(rest.begin() + dot + 1, rest.begin() + query, isAlnum))
            return cleanName(rest.substr(0, dot) + "_" + rest.substr(query + 1), 84) + rest.substr(dot, query - dot);
    }
    return cleanName(rest, 90);
}

std::string subjectOfUrl(std::string_view url) {
    std::string_view rest = withoutScheme(url);
    rest = rest.substr(0, rest.find_first_of("?#"));
    size_t slash = rest.find('/');
    std::string_view host = rest.substr(0, slash);
    std::string_view path = slash == std::string_view::npos ? std::string_view() : rest.substr(slash + 1);
    if (host.ends_with("githubusercontent.com") || host == "github.com" || host == "gitlab.com") {
        size_t owner = path.find('/');
        size_t project = owner == std::string_view::npos ? owner : path.find('/', owner + 1);
        if (std::string name = cleanName(path.substr(0, project), 50); !name.empty())
            return name;
    }
    return cleanName(rest, 50);
}

std::string codeName(std::string name) {
    return endsWith(name, ".lua") || endsWith(name, ".luau") ? name : name + ".lua";
}

std::string dataName(std::string name, std::string_view contents) {
    static constexpr std::string_view passive[] = {".lua", ".luau", ".json", ".txt", ".csv", ".md", ".png", ".jpg", ".jpeg",
        ".gif", ".webp", ".bmp", ".mp3", ".ogg", ".wav", ".webm", ".mp4", ".rbxm", ".rbxmx"};
    if (std::any_of(std::begin(passive), std::end(passive), [&](std::string_view end) { return endsWith(name, end); }))
        return name;
    std::string_view start = contents.substr(0, 4096);
    bool text = std::none_of(start.begin(), start.end(), [](char c) {
        return static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\r' && c != '\t';
    });
    return name + (text ? ".txt" : ".bin");
}

std::string shownUrl(std::string_view url, size_t max) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (char c : url) {
        if (out.size() >= max)
            return out + "...";
        unsigned char u = static_cast<unsigned char>(c);
        if (u > 0x20 && u < 0x7F)
            out += c;
        else
            (out += '%') += {hex[u >> 4], hex[u & 15]};
    }
    return out;
}

// LeakD Env Logger
std::string shownText(std::string_view text, size_t max) {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        if (out.size() >= max)
            return out + "...";
        uint32_t cp = 0;
        size_t n = text::utf8Sequence(text, i, cp);
        bool invisible = (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F) ||
                         cp == 0xFEFF || cp == 0xAD;
        if (!n || cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) {
            if (!out.empty() && out.back() != ' ')
                out += ' ';
        } else if (!invisible) {
            out.append(text.substr(i, n));
        }
        i += n ? n : 1;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

std::string utf8(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size();) {
        uint32_t cp = 0;
        size_t n = text::utf8Sequence(bytes, i, cp);
        if (n)
            out.append(bytes.substr(i, n));
        else
            out += "\xEF\xBF\xBD";
        i += n ? n : 1;
    }
    return out;
}

std::string sizeText(size_t bytes) {
    char buffer[32];
    if (bytes < 1024)
        std::snprintf(buffer, sizeof buffer, "%zu B", bytes);
    else if (bytes < 1024 * 1024)
        std::snprintf(buffer, sizeof buffer, bytes < 10240 ? "%.1f KB" : "%.0f KB", double(bytes) / 1024);
    else
        std::snprintf(buffer, sizeof buffer, "%.1f MB", double(bytes) / 1048576);
    return buffer;
}

// by LeakD
std::vector<std::string> urlsIn(std::string_view text, size_t max) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size() && out.size() < max;) {
        const void* found = std::memchr(text.data() + at, ':', text.size() - at);
        if (!found)
            break;
        size_t colon = size_t(static_cast<const char*>(found) - text.data());
        at = colon + 1;
        size_t start = std::string_view::npos;
        for (size_t scheme : {size_t(4), size_t(5)})
            if (colon >= scheme && startsUrl(text, colon - scheme))
                start = colon - scheme;
        if (start == std::string_view::npos)
            continue;
        size_t end = colon + 3;
        while (end < text.size() && end - start < 2048 && !endsUrl(text[end]))
            ++end;
        std::string url(text.substr(start, end - start));
        while (!url.empty() && (url.back() == '.' || url.back() == ':'))
            url.pop_back();
        at = end;
        if (url.size() > colon + 3 - start && std::find(out.begin(), out.end(), url) == out.end())
            out.push_back(std::move(url));
    }
    return out;
}

std::string_view trimmed(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF"))
        text.remove_prefix(3);
    size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos)
        return {};
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

bool isUrl(std::string_view text) {
    return startsUrl(text, 0) && std::none_of(text.begin(), text.end(), [](char c) {
        unsigned char u = static_cast<unsigned char>(c);
        return u <= 0x20 || u == 0x7F || c == '"' || c == '\'' || c == '\\';
    });
}

bool restoreQuotes(std::string& code) {
    if (code.find_first_of("\"'`") != std::string::npos || code.find("[[") != std::string::npos || code.find("[=") != std::string::npos)
        return false;
    std::string out;
    bool changed = false;
    for (size_t at = 0; at < code.size();) {
        size_t before = out.find_last_not_of(" \t");
        if (!startsUrl(code, at) || before == std::string::npos || (out[before] != '(' && out[before] != ',')) {
            out += code[at++];
            continue;
        }
        size_t end = at;
        while (end < code.size() && !endsUrl(code[end]))
            ++end;
        out += '"' + code.substr(at, end - at) + '"';
        at = end;
        changed = true;
    }
    if (!changed)
        return false;
    auto isWord = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-'; };
    auto assigned = [&](const std::string& word) {
        for (size_t at = 0; (at = out.find(word, at)) != out.npos; at += word.size()) {
            const size_t next = out.find_first_not_of(" \t", at + word.size());
            if ((at == 0 || !isWord(out[at - 1])) && next != out.npos && out[next] == '=' && out.compare(next, 2, "==") != 0)
                return true;
        }
        return false;
    };
    for (size_t at = 0; (at = out.find_first_of("=(", at)) != out.npos; ++at) {
        const size_t before = at ? out.find_last_not_of(" \t", at - 1) : out.npos, start = out.find_first_not_of(" \t", at + 1);
        if (before == out.npos || start == out.npos || !isWord(out[start]) || out[start] == '-')
            continue;
        size_t end = start;
        while (end < out.size() && isWord(out[end]))
            ++end;
        const size_t next = out.find_first_not_of(" \t", end);
        const bool given = out[at] == '=' ? isWord(out[before]) || out[before] == ']' : out[before] == ')' && next != out.npos && out[next] == ')';
        const std::string word = out.substr(start, end - start);
        const bool number = word.find_first_not_of("0123456789") == word.npos;
        if (!given || word == "nil" || word == "true" || word == "false" || word == "loadstring" || word == "game" || number || assigned(word) ||
            (next != out.npos && (out[next] == '(' || out[next] == '.' || out[next] == ':' || out[next] == '[')))
            continue;
        out.insert(end, 1, '"').insert(start, 1, '"');
        at = end + 1;
    }
    code = std::move(out);
    return true;
}

// Discord: prostone_hel - leakd.fr
}
