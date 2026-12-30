// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/config.h"

#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rbx {

class HttpStore {
public:
    static constexpr size_t kMaxBody = 16u << 20;
    static constexpr size_t kMaxTotal = 256u << 20;
    static constexpr size_t kMaxEntries = 2000;

    bool open(const std::string& dir, std::string& error);
    bool save(std::string_view url, std::string_view method, int status,
        const std::vector<std::pair<std::string, std::string>>& headers, std::string_view body, std::string& error);

private:
    std::string dir_;
    size_t next_ = 1, total_ = 0;
};

bool loadReplay(const std::string& dir, Config& config, std::string& error);

}
