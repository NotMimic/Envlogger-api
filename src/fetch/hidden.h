// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rbx::fetch {

class Hidden {
public:
    void address(std::string_view url);
    void body(std::string_view text);
    void header(std::string_view name, std::string_view value);
    std::string clean(std::string text) const;
    bool cleanFile(const std::string& path) const;

private:
    void add(std::string_view token);
    void field(std::string_view name, std::string_view value);

    std::vector<std::string> tokens_;
};

}
