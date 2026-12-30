// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rbx {

struct Shelf {
    std::filesystem::path folder;
    uintmax_t most = 0;
    size_t mostOfOne = 0;
    bool (*ours)(const std::string& name);
};
bool readKept(const Shelf& shelf, const std::string& name, std::string& out);
void keepFile(const Shelf& shelf, const std::string& name, const std::string& body);
uintmax_t emptyShelf(const Shelf& shelf, bool count = false);

Shelf httpCacheShelf();

}
