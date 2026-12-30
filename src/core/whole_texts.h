// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace rbx::log::whole {

constexpr size_t kMost = 64u << 20;
constexpr size_t kMostRead = 1u << 30;

struct Store {
    std::mutex mutex;
    std::unordered_map<uint64_t, std::string> texts;
    size_t bytes = 0, read = 0;
    std::FILE* file = nullptr;
};

inline Store& store() {
    static Store* one = new Store;
    return *one;
}

bool open(const std::string& path);
uint64_t keep(std::string_view text);

inline const std::string* find(uint64_t id) {
    Store& all = store();
    std::lock_guard lock(all.mutex);
    const auto it = id ? all.texts.find(id) : all.texts.end();
    return it == all.texts.end() ? nullptr : &it->second;
}

}
