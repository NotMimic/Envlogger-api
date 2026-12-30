// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace rbx::services::draco {

struct Attribute {
    uint32_t id = 0;
    int components = 0;
    std::vector<float> values;
};
struct Mesh {
    uint32_t points = 0;
    bool inOrder = false;
    std::vector<std::array<uint32_t, 3>> faces;
    std::vector<Attribute> attributes;

    const Attribute* find(uint32_t id) const {
        for (const Attribute& a : attributes)
            if (a.id == id)
                return &a;
        return nullptr;
    }
};

bool read(std::string_view bytes, uint32_t most, Mesh& out);

}
