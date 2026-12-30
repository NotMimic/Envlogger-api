// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace rbx::exec::system::lz4 {

std::string compress(std::string_view data);
bool decompress(std::string_view block, size_t maxSize, std::string& out);

std::string decompressInto(std::string_view block, size_t size);

}
