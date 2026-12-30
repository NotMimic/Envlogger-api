// LeakD Env Logger - by Prostone - leakd.fr
#include "fetch/pretty.h"

#include "Luau/Ast.h"
#include "Luau/Lexer.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rbx::fetch {
namespace {

constexpr size_t kMaxSource = size_t(8) << 20;
constexpr int kMaxIndent = 40;

using Luau::Lexeme;

struct Token {
    int type;
    size_t begin, end;
};

struct Offsets {
    std::vector<size_t> lines{0};
    size_t size;
    explicit Offsets(std::string_view s) : size(s.size()) {
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] == '\n')
                lines.push_back(i + 1);
    }
    size_t of(const Luau::Position& p) const { return p.line < lines.size() ? std::min(size, lines[p.line] + p.column) : size; }
};

bool isComment(int type) { return type == Lexeme::Comment || type == Lexeme::BlockComment; }

std::vector<Token> tokensOf(const std::string& source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::Lexer lexer(source.data(), source.size(), names);
    lexer.setSkipComments(false);
    Offsets offsets(source);
    std::vector<Token> out;
    for (Lexeme token = lexer.next(); token.type != Lexeme::Eof; token = lexer.next())
        out.push_back({int(token.type), offsets.of(token.location.begin), offsets.of(token.location.end)});
    return out;
}

// by LeakD
struct Layout : Luau::AstVisitor {
    const Offsets& offsets;
    std::unordered_map<size_t, int> starts;
    std::vector<std::pair<size_t, int>> ends;
    int depth = 0;
    explicit Layout(const Offsets& o) : offsets(o) {}

    bool visit(Luau::AstStatBlock* block) override {
        for (Luau::AstStat* stat : block->body) {
            starts.emplace(offsets.of(stat->location.begin), depth);
            ++depth;
            stat->visit(this);
            --depth;
        }
        if (depth > 0 && block->body.size > 0)
            ends.emplace_back(offsets.of(block->body.data[block->body.size - 1]->location.end), depth);
        return false;
    }
};

bool closes(int type) {
    return type == Lexeme::ReservedEnd || type == Lexeme::ReservedElse || type == Lexeme::ReservedElseif || type == Lexeme::ReservedUntil;
}

bool sameTokens(const std::string& a, const std::vector<Token>& ta, const std::string& b, const std::vector<Token>& tb) {
    return std::equal(ta.begin(), ta.end(), tb.begin(), tb.end(), [&](const Token& x, const Token& y) {
        return x.type == y.type && std::string_view(a).substr(x.begin, x.end - x.begin) == std::string_view(b).substr(y.begin, y.end - y.begin);
    });
}

}

std::optional<std::string> pretty(const std::string& source) {
    if (source.size() > kMaxSource)
        return std::nullopt;
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseResult parsed = Luau::Parser::parse(source.data(), source.size(), names, allocator, Luau::ParseOptions());
    if (!parsed.errors.empty() || !parsed.root)
        return std::nullopt;
    Offsets offsets(source);
    Layout layout(offsets);
    parsed.root->visit(&layout);
    std::vector<Token> tokens = tokensOf(source);

// Discord: prostone_hel - leakd.fr
    std::unordered_map<size_t, int> closers;
    for (auto [end, depth] : layout.ends) {
        auto at = std::lower_bound(tokens.begin(), tokens.end(), end, [](const Token& t, size_t offset) { return t.begin < offset; });
        while (at != tokens.end() && (isComment(at->type) || at->type == ';'))
            ++at;
        if (at == tokens.end() || !closes(at->type))
            return std::nullopt;
        closers.emplace(at->begin, depth);
    }

    std::string out;
    out.reserve(source.size() * 2);
    std::vector<int> open{0};
    size_t before = 0;
    for (size_t i = 0; i < tokens.size(); ++i) {
        const Token& token = tokens[i];
        std::string_view gap = std::string_view(source).substr(before, token.begin - before);
        const size_t breaks = std::count(gap.begin(), gap.end(), '\n');
        size_t next = i;
        while (next < tokens.size() && isComment(tokens[next].type))
            ++next;
        auto start = next < tokens.size() ? layout.starts.find(tokens[next].begin) : layout.starts.end();
        auto closer = next < tokens.size() ? closers.find(tokens[next].begin) : closers.end();
        const bool comment = isComment(token.type);
        int indent = -1;
        if (start != layout.starts.end()) {
            if (!comment || breaks)
                indent = start->second;
            if (!comment)
                open.resize(size_t(start->second) + 1), open.back() = 0;
        } else if (closer != closers.end()) {
            if (!comment)
                open.resize(size_t(closer->second));
            if (!comment || breaks)
                indent = closer->second - (comment ? 0 : 1);
        } else if (breaks) {
            bool closing = token.type == ')' || token.type == '}' || token.type == ']';
            indent = int(open.size()) - 1 + (closing ? std::max(open.back() - 1, 0) : std::max(open.back(), 1));
            if (next == tokens.size())
                indent = 0;
        }
        if (token.type == '(' || token.type == '{' || token.type == '[')
            ++open.back();
        else if ((token.type == ')' || token.type == '}' || token.type == ']') && open.back() > 0)
            --open.back();
        if (i == 0)
            indent = -1;
        if (indent >= 0)
            out.append(breaks > 1 ? 2 : 1, '\n').append(size_t(std::min(indent, kMaxIndent)), '\t');
        else if (i && !gap.empty())
            out += ' ';
        out.append(source, token.begin, token.end - token.begin);
        before = token.end;
    }
    out += '\n';
    if (!sameTokens(source, tokens, out, tokensOf(out)))
        return std::nullopt;
    Luau::ParseResult again = Luau::Parser::parse(out.data(), out.size(), names, allocator, Luau::ParseOptions());
    return again.errors.empty() ? std::optional(std::move(out)) : std::nullopt;
}

// by LeakD - leakd.fr
}
