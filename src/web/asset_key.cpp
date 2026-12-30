// LeakD Env Logger - by Prostone - leakd.fr
#include "web/asset_key.h"

#include <windows.h>

#include <algorithm>
#include <fstream>

namespace web {

bool isAssetKey(const std::string& text) {
    return text.size() >= 16 && text.size() <= 4096 && std::all_of(text.begin(), text.end(), [](unsigned char c) { return c > 0x20 && c < 0x7F; });
}

bool hasAssetKey(const std::filesystem::path& file) {
    if (file.empty()) return false;
    std::ifstream in(file, std::ios::binary);
    std::string line;
    std::getline(in, line);
    if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
    line.erase(0, std::min(line.find_first_not_of(" \t"), line.size()));
    return isAssetKey(line);
}

bool saveAssetKey(const std::filesystem::path& file, const std::string& key) {
    if (file.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::filesystem::path next = file;
    next += L".new";
    {
        std::ofstream out(next, std::ios::binary | std::ios::trunc);
        out << key << "\n";
        out.close();
        if (out.fail()) return std::filesystem::remove(next, ec), false;
    }
    if (MoveFileExW(next.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(next, ec);
    return false;
}

bool removeAssetKey(const std::filesystem::path& file) {
    std::error_code ec;
    std::filesystem::remove(file, ec);
    return !std::filesystem::exists(file, ec);
}

// by LeakD
}
