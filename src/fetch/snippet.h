// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rbx::fetch {

std::string cleanPaste(std::string text, std::vector<std::string>& notes);

struct Key {
    std::string name;
    std::string given;
    std::string value;
};
std::vector<Key> keysIn(const std::string& source);
bool looksLikeKey(std::string_view name, std::string_view value);

bool isPlaceholder(std::string_view key);

void hideKeys(const std::vector<Key>& keys);
void hideIdentity(const std::string& hwid, const std::string& clientId);
std::string withoutKeys(std::string text, const std::vector<Key>& keys);
size_t findKey(std::string_view text, std::string_view key, size_t from = 0);

std::string quoted(std::string_view text);

std::string refusalIn(std::string_view text);

}
