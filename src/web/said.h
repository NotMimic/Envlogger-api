// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "web/folds.h"

#include "core/outcome.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace web {

class Said {
public:
    void add(uint32_t n, uint32_t ms, Kind kind, std::string_view text, std::string_view record);

    struct Words {
        uint32_t line = 0, at = 0;
        std::string text;
        const char* how = "";
        bool explorer = false;
        bool asks = false;
        int weight = 0;
    };
    std::vector<Words> words(const Folds& folds) const;
    std::string note() const;
    size_t noteLine() const { return noteLine_; }

private:
    void keep(Words words);

    rbx::log::Outcome outcome_;
    std::vector<Words> last_;
    std::unordered_map<uint64_t, bool> labels_;
    std::string note_;
    size_t noteLine_ = SIZE_MAX;
    size_t looked_ = 0;
    bool used_ = false;
    bool ended_ = false;
};

}

// by LeakD
