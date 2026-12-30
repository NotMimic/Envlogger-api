// LeakD Env Logger - by Prostone - leakd.fr
#include "core/kept_files.h"

#include "core/identity.h"
#include "core/text.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <system_error>
#include <vector>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace rbx {
namespace {

namespace fs = std::filesystem;

std::string narrow(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

struct Kept {
    fs::file_time_type used;
    uintmax_t size;
    fs::path file;
};
std::vector<Kept> filesOf(const Shelf& shelf) {
    std::vector<Kept> all;
    std::error_code ec;
    for (fs::directory_iterator it(shelf.folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code local;
        if (shelf.ours(narrow(it->path().filename())) && it->is_regular_file(local))
            all.push_back({it->last_write_time(local), it->file_size(local), it->path()});
    }
    return all;
}

}

bool readKept(const Shelf& shelf, const std::string& name, std::string& out) {
    if (shelf.folder.empty())
        return false;
    const fs::path file = shelf.folder / name;
    std::FILE* f = text::openFile(narrow(file), "rb");
    if (!f)
        return false;
    char part[1 << 16];
    size_t n;
    while (out.size() <= shelf.mostOfOne && (n = std::fread(part, 1, sizeof part, f)) > 0)
        out.append(part, n);
    const bool ok = !std::ferror(f) && !out.empty() && out.size() <= shelf.mostOfOne;
    std::fclose(f);
    if (!ok)
        return out.clear(), false;
    std::error_code ec;
    fs::last_write_time(file, fs::file_time_type::clock::now(), ec);
    return true;
}

// by LeakD
void keepFile(const Shelf& shelf, const std::string& name, const std::string& body) {
    static std::mutex& one = *new std::mutex;
    std::lock_guard lock(one);
    std::error_code ec;
    if (shelf.folder.empty() || body.size() > shelf.mostOfOne || (fs::create_directories(shelf.folder, ec), ec))
        return;
#ifdef _WIN32
    const int me = _getpid();
#else
    const int me = int(getpid());
#endif
    const fs::path next = shelf.folder / (name + "." + std::to_string(me) + ".new");
    std::FILE* f = text::openFile(narrow(next), "wb");
    bool ok = f && std::fwrite(body.data(), 1, body.size(), f) == body.size();
    ok = (f && std::fclose(f) == 0) && ok;
    if (ok)
        fs::rename(next, shelf.folder / name, ec);
    if (!ok || ec) {
        fs::remove(next, ec);
        return;
    }
    std::vector<Kept> all = filesOf(shelf);
    uintmax_t total = 0;
    for (const Kept& kept : all)
        total += kept.size;
    if (total <= shelf.most)
        return;
    std::sort(all.begin(), all.end(), [](const Kept& a, const Kept& b) { return a.used < b.used; });
    for (size_t i = 0; i < all.size() && total > shelf.most; ++i) {
        std::error_code local;
        if (fs::remove(all[i].file, local))
            total -= all[i].size;
    }
}

uintmax_t emptyShelf(const Shelf& shelf, bool count) {
    uintmax_t total = 0;
    if (!shelf.folder.empty())
        for (const Kept& kept : filesOf(shelf)) {
            std::error_code ec;
            if (count || fs::remove(kept.file, ec))
                total += kept.size;
        }
    return total;
}

// Discord: prostone_hel - leakd.fr
Shelf httpCacheShelf() {
    const fs::path settings = identity::settingsFolder();
    return {settings.empty() ? settings : settings / "http-cache", uintmax_t(200) << 20, size_t(16) << 20, [](const std::string& name) {
                return name.size() == 42 && (name.starts_with("a-") || name.starts_with("n-")) && name.find_first_not_of("0123456789abcdef", 2) == std::string::npos;
            }};
}

}
