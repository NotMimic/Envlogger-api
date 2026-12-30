// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::exec::system {

class Regex {
public:
    static constexpr size_t kUnset = static_cast<size_t>(-1);

    bool compile(std::string_view pattern, std::string& error);
    bool search(std::string_view text, size_t from, std::vector<size_t>& captures,
        const std::function<bool()>& cancelled, std::string& limit, bool here = false) const;

private:
    struct Instruction {
        enum Op : uint8_t { Class, Split, Jump, Save, LineStart, LineEnd, WordBoundary, NotWordBoundary, Match,
            Backreference, Lookahead } op;
        int x = 0, y = 0;
    };
    using Set = std::vector<bool>;

    struct Parser;
    struct Attempt;
    bool backtrack(Attempt& attempt, int pc, size_t pos, std::vector<size_t>& slots, int depth) const;
    bool backtracks_ = false;
    std::vector<Instruction> program_;
    std::vector<Set> classes_;
    int slots_ = 2;
};

}
