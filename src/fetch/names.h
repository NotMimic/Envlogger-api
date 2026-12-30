// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rbx::fetch {

std::string cleanName(std::string_view text, size_t max);

std::string nameOfUrl(std::string_view url);
std::string subjectOfUrl(std::string_view url);

std::string codeName(std::string name);
std::string dataName(std::string name, std::string_view contents);

std::string shownUrl(std::string_view url, size_t max = 2000);
std::string shownText(std::string_view text, size_t max = 500);
std::string utf8(std::string_view bytes);
std::string sizeText(size_t bytes);

std::vector<std::string> urlsIn(std::string_view text, size_t max);
bool isUrl(std::string_view text);
std::string_view trimmed(std::string_view text);

bool restoreQuotes(std::string& code);

}
