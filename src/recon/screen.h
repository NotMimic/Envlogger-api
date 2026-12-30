// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include <map>
#include <string>
#include <vector>

namespace rbx::recon {

class Screen {
public:
    explicit Screen(const log::Events& events);

    std::string controlOf(uint32_t callbackId) const;

    std::vector<std::string> summary() const;

    std::string wordsOf(uint64_t id) const;
    bool isControl(uint64_t id) const { return controls_.count(id) != 0; }

private:
    struct Node {
        std::string cls, path, parentPath, text;
        uint64_t parent = 0;
        bool created = false;
        std::vector<uint64_t> children;
    };

    Node* node(const log::Value& v);
    const Node* find(uint64_t id) const;
    std::string textBelow(uint64_t id, int depth, uint64_t skip, size_t& budget) const;
    std::string textBefore(uint64_t id) const;
    std::string describe(uint64_t id) const;
    uint64_t rootOf(uint64_t id) const;

    std::map<uint64_t, Node> nodes_;
    std::vector<uint64_t> order_;
    std::map<uint32_t, std::pair<uint64_t, std::string>> connections_;
    std::map<uint64_t, std::pair<std::string, std::string>> controls_;
    std::vector<std::string> windows_;
};

}
