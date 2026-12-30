// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::services::files {

struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;
};
struct Vertex {
    Vector3 position, normal;
    Vector2 uv;
    std::array<uint8_t, 4> color{255, 255, 255, 255};
};
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::array<uint32_t, 3>> faces;
};

bool isPng(std::string_view bytes);
std::optional<std::string> gunzip(std::string_view bytes, size_t most);
size_t pngMemory(std::string_view bytes);
bool readPng(std::string_view bytes, Image& out);
bool readMesh(std::string_view bytes, Mesh& out);

}
