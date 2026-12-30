// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <filesystem>
#include <string>

namespace web {

bool isAssetKey(const std::string& text);
bool hasAssetKey(const std::filesystem::path& file);
bool saveAssetKey(const std::filesystem::path& file, const std::string& key);
bool removeAssetKey(const std::filesystem::path& file);

}
