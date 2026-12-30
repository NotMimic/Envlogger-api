// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <vector>

namespace rbx {

struct Config;
namespace log {
struct Event;
struct Value;
}

namespace secrets {

struct Form {
    std::string bytes;
    std::string shown;
    std::string expression;
    std::string global;
};

inline std::vector<Form>& forms() {
    static std::vector<Form> list;
    return list;
}

constexpr size_t kShortest = 8;

void take(const Config& config);
void hide(std::string& text);
void hide(log::Event& event);
void hide(log::Value& value);
void reveal(std::string& text);

}
}
