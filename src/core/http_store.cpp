// LeakD Env Logger - by Prostone - leakd.fr
#define _CRT_SECURE_NO_WARNINGS
#include "core/http_store.h"

#include "core/json.h"
#include "core/secrets.h"
#include "core/text.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

namespace rbx {
namespace {

constexpr size_t kMaxIndex = 8u << 20;
constexpr size_t kMaxUrl = 64 * 1024;

std::filesystem::path path(const std::string& utf8) {
    if (text::validUtf8(utf8))
        return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
    return std::filesystem::path(utf8);
}

bool readAll(const std::string& file, size_t limit, std::string& out) {
    std::FILE* f = text::openFile(file, "rb");
    if (!f)
        return false;
    out.clear();
    char chunk[1 << 16];
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, f)) > 0 && out.size() <= limit)
        out.append(chunk, n);
    bool ok = !std::ferror(f) && out.size() <= limit;
    std::fclose(f);
    return ok;
}

size_t bodyNumber(std::string_view name) {
    if (name.size() < 7 || name.size() > 15 || name[0] != 'r' || !name.ends_with(".body"))
        return 0;
    size_t n = 0;
    for (char c : name.substr(1, name.size() - 6)) {
        if (c < '0' || c > '9')
            return 0;
        n = n * 10 + size_t(c - '0');
    }
    return n;
}

// by LeakD
struct Entry {
    std::string url, method, file;
    int status = 200;
    std::map<std::string, std::string> headers;
};

bool readIndex(const std::string& dir, std::vector<Entry>& out, std::string& error) {
    std::string index;
    std::string file = dir + "/index.jsonl";
    std::error_code ec;
    if (!std::filesystem::exists(path(file), ec))
        return true;
    if (!readAll(file, kMaxIndex, index)) {
        error = "cannot read " + file;
        return false;
    }
    for (size_t at = 0; at < index.size() && out.size() < HttpStore::kMaxEntries;) {
        size_t end = index.find('\n', at);
        std::string line = index.substr(at, end == std::string::npos ? std::string::npos : end - at);
        at = end == std::string::npos ? index.size() : end + 1;
        std::optional<json::Value> j = json::parse(line, nullptr, 8);
        if (!j || j->type != json::Value::Type::Object)
            continue;
        Entry e;
        e.url = j->getString("url");
        e.method = j->getString("method", "GET");
        e.file = j->getString("file");
        e.status = int(j->getInt("status", 200));
        if (e.url.empty() || e.url.size() > kMaxUrl || !bodyNumber(e.file) || e.status < 100 || e.status > 999)
            continue;
        if (const json::Value* headers = j->find("headers"); headers && headers->type == json::Value::Type::Object)
            for (const auto& [name, value] : headers->object)
                if (value.type == json::Value::Type::String)
                    secrets::reveal(e.headers[name] = value.string);
        secrets::reveal(e.url);
        out.push_back(std::move(e));
    }
    return true;
}

}

bool HttpStore::open(const std::string& dir, std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(path(dir), ec);
    if (dir.empty() || !std::filesystem::is_directory(path(dir), ec)) {
        error = "cannot create the directory '" + dir + "' for --http-record";
        return false;
    }
    dir_ = dir;
    std::vector<Entry> kept;
    if (!readIndex(dir_, kept, error))
        return false;
    if (std::string index; readAll(dir_ + "/index.jsonl", kMaxIndex, index) && !index.empty() && index.back() != '\n') {
        std::FILE* f = text::openFile(dir_ + "/index.jsonl", "ab");
        bool ok = f && std::fputc('\n', f) != EOF;
        if (f)
            ok = std::fclose(f) == 0 && ok;
        if (!ok) {
            error = "cannot write " + dir_ + "/index.jsonl";
            return false;
        }
    }
    for (const Entry& e : kept) {
        next_ = std::max(next_, bodyNumber(e.file) + 1);
        uintmax_t size = std::filesystem::file_size(path(dir_ + "/" + e.file), ec);
        total_ += ec ? 0 : size_t(std::min<uintmax_t>(size, kMaxBody));
    }
    return true;
}

// Discord: prostone_hel - leakd.fr
bool HttpStore::save(std::string_view asked, std::string_view method, int status,
    const std::vector<std::pair<std::string, std::string>>& headers, std::string_view answered, std::string& error) {
    std::string url(asked.substr(0, kMaxUrl + 1)), body(answered.substr(0, kMaxBody + 1));
    secrets::hide(url);
    secrets::hide(body);
    if (dir_.empty() || url.empty() || url.size() > kMaxUrl || body.size() > kMaxBody || total_ + body.size() > kMaxTotal ||
        next_ > kMaxEntries) {
        error = "not recorded: the response or the directory is over the size limits";
        return false;
    }
    std::string name = "r" + std::to_string(next_) + ".body";
    std::FILE* f = text::openFile(dir_ + "/" + name, "wb");
    bool ok = f && std::fwrite(body.data(), 1, body.size(), f) == body.size();
    ok = (f && std::fclose(f) == 0) && ok;
    if (!ok) {
        error = "not recorded: cannot write " + dir_ + "/" + name;
        return false;
    }
    ++next_;
    total_ += body.size();
    std::string line = "{\"url\":";
    json::escapeString(line, text::validUtf8(url) ? url : std::string_view());
    line += ",\"method\":";
    json::escapeString(line, text::validUtf8(method) ? method : std::string_view("GET"));
    line += ",\"status\":" + std::to_string(status) + ",\"file\":\"" + name + "\",\"headers\":{";
    bool first = true;
    for (const auto& [key, value] : headers) {
        if (!text::validUtf8(key) || !text::validUtf8(value))
            continue;
        if (!first)
            line += ',';
        first = false;
        json::escapeString(line, key);
        line += ':';
        std::string shown = value;
        secrets::hide(shown);
        json::escapeString(line, shown);
    }
    line += "}}\n";
    std::FILE* index = text::openFile(dir_ + "/index.jsonl", "ab");
    ok = index && std::fwrite(line.data(), 1, line.size(), index) == line.size();
    ok = (index && std::fclose(index) == 0) && ok;
    if (!ok)
        error = "not recorded: cannot write " + dir_ + "/index.jsonl";
    return ok;
}

// by LeakD - leakd.fr
bool loadReplay(const std::string& dir, Config& config, std::string& error) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(path(dir), ec)) {
        error = "--http-replay: '" + dir + "' is not a directory";
        return false;
    }
    std::vector<Entry> entries;
    if (!readIndex(dir, entries, error))
        return false;
    std::map<std::string, const Entry*> chosen;
    for (const Entry& e : entries) {
        const Entry*& kept = chosen[e.url];
        if (!kept || e.method == "GET" || kept->method != "GET")
            kept = &e;
    }
    size_t total = 0;
    for (const auto& [url, e] : chosen) {
        if (config.httpMocks.count(url))
            continue;
        HttpMock mock;
        if (!readAll(dir + "/" + e->file, HttpStore::kMaxBody, mock.body) || (total += mock.body.size()) > HttpStore::kMaxTotal) {
            error = "--http-replay: cannot read " + dir + "/" + e->file + " (or the recording is too large)";
            return false;
        }
        secrets::reveal(mock.body);
        mock.status = e->status;
        mock.headers = e->headers;
        config.httpMocks[url] = std::move(mock);
    }
    return true;
}

}
