// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "Luau/Lexer.h"

#include <string>
#include <string_view>
#include <vector>

namespace rbx::code {

template <class F>
void eachWord(std::string_view text, F&& f) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::Lexer lexer(text.data(), text.size(), names);
    lexer.setSkipComments(false);
    while (lexer.next().type != Luau::Lexeme::Eof)
        if (!f(lexer.current()))
            return;
}

inline std::string indented(std::string_view text, std::string_view from, std::string_view to) {
    std::vector<bool> content;
    eachWord(text, [&](const Luau::Lexeme& word) {
        if (word.location.end.line > word.location.begin.line) {
            content.resize(word.location.end.line + 1);
            for (unsigned line = word.location.begin.line + 1; line <= word.location.end.line; ++line)
                content[line] = true;
        }
        return true;
    });
    std::string out;
    for (size_t at = 0, line = 0; at < text.size(); ++line) {
        size_t end = text.find('\n', at);
        end = end == std::string_view::npos ? text.size() : end + 1;
        std::string_view row = text.substr(at, end - at);
        if (line && !(line < content.size() && content[line])) {
            if (!from.empty() && row.starts_with(from))
                row.remove_prefix(from.size());
            if (row != "\n")
                out += to;
        }
        out += row;
        at = end;
    }
    return out;
}

// by Prostone
}
