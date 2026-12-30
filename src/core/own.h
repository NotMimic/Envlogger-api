// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rbx::own {

struct Names {
    std::string home;
    std::string user;
    std::vector<std::string> computers;
    std::vector<std::string> addresses;
};
const Names& names();
void setNames(Names names);

void known(std::string_view text);

enum class Way { Out, In };
std::string hide(std::string& text, Way way);

void learn(std::string_view url, std::string_view answer);

std::string shown(const std::string& path);

}
