// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/regex.h"

#include <algorithm>
#include <cctype>
#include <memory>

namespace rbx::exec::system {
namespace {

constexpr size_t kMaxPattern = 20000;
constexpr size_t kMaxProgram = 40000;
constexpr int kMaxNesting = 200;
constexpr int kMaxGroups = 17;
constexpr int kMaxRepeat = 100000;
constexpr int kMaxEmitted = 200000;
constexpr size_t kMaxSteps = 10000000;
constexpr size_t kMaxBacktrack = 100000;

bool wordByte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

}

struct Regex::Parser {
    struct Node {
        enum Kind { Atom, Assert, Concat, Alternative, Group, Repeat, Look, Back } kind;
        int value = 0;
        int min = 0, max = 0;
        bool greedy = true;
        std::vector<std::unique_ptr<Node>> kids;
    };
    using Ptr = std::unique_ptr<Node>;

    Regex& regex;
    std::string_view text;
    size_t at = 0;
    int groups = 1;
    int depth = 0;
    int emitted = 0;
    std::string error;

    bool more() const { return at < text.size(); }
    Ptr fail(const char* message) {
        if (error.empty())
            error = message;
        return nullptr;
    }
    static Ptr node(Node::Kind kind, int value = 0) {
        auto n = std::make_unique<Node>();
        n->kind = kind;
        n->value = value;
        return n;
    }
    Ptr atom(Set set) {
        regex.classes_.push_back(std::move(set));
        return node(Node::Atom, static_cast<int>(regex.classes_.size() - 1));
    }

// by LeakD - leakd.fr
    Ptr alternative() {
        if (++depth > kMaxNesting)
            return fail("pattern is nested too deeply");
        Ptr result = node(Node::Alternative);
        for (;;) {
            Ptr branch = node(Node::Concat);
            while (more() && text[at] != '|' && text[at] != ')') {
                Ptr item = repeated();
                if (!item)
                    return nullptr;
                branch->kids.push_back(std::move(item));
            }
            result->kids.push_back(std::move(branch));
            if (!more() || text[at] != '|')
                break;
            ++at;
        }
        --depth;
        return result;
    }

    bool number(int& out) {
        size_t start = at;
        out = 0;
        while (more() && text[at] >= '0' && text[at] <= '9' && out <= kMaxRepeat)
            out = out * 10 + (text[at++] - '0');
        return at > start;
    }

    Ptr repeated() {
        Ptr item = single();
        if (!item || !more())
            return item;
        int min = 0, max = -1;
        char c = text[at];
        if (c == '*') ++at;
        else if (c == '+') min = 1, ++at;
        else if (c == '?') max = 1, ++at;
        else if (c == '{') {
            ++at;
            if (!number(min))
                return fail("invalid repetition count");
            max = min;
            if (more() && text[at] == ',') {
                ++at;
                if (!number(max))
                    max = -1;
            }
            if (!more() || text[at] != '}')
                return fail("invalid repetition count");
            ++at;
            if (min > kMaxRepeat || max > kMaxRepeat || (max >= 0 && max < min))
                return fail("invalid repetition count");
        } else {
            return item;
        }
        if (item->kind == Node::Assert || item->kind == Node::Look)
            return fail("nothing to repeat");
        Ptr result = node(Node::Repeat);
        result->min = min;
        result->max = max;
        if (more() && text[at] == '?')
            result->greedy = false, ++at;
        if (more() && (text[at] == '*' || text[at] == '+' || text[at] == '?' || text[at] == '{'))
            return fail("nothing to repeat");
        result->kids.push_back(std::move(item));
        return result;
    }

// leakd.fr
    static void addRange(Set& set, unsigned char from, unsigned char to) {
        for (int c = from; c <= to; ++c)
            set[c] = true;
    }

    bool escape(Set& set, int& literal) {
        if (!more())
            return fail("trailing backslash"), false;
        char c = text[at++];
        literal = -1;
        Set named(256, false);
        switch (c) {
        case 'd': case 'D': addRange(named, '0', '9'); break;
        case 'w': case 'W':
            for (int b = 0; b < 256; ++b)
                named[b] = wordByte(static_cast<unsigned char>(b));
            break;
        case 's': case 'S':
            for (char space : std::string_view(" \t\n\v\f\r"))
                named[static_cast<unsigned char>(space)] = true;
            break;
        case 'n': literal = '\n'; return true;
        case 'r': literal = '\r'; return true;
        case 't': literal = '\t'; return true;
        case 'f': literal = '\f'; return true;
        case 'v': literal = '\v'; return true;
        case '0':
            if (more() && text[at] >= '0' && text[at] <= '9')
                return fail("trailing backslash"), false;
            literal = 0;
            return true;
        case 'c': {
            const char letter = more() ? static_cast<char>(text[at] | 0x20) : '\0';
            if (letter < 'a' || letter > 'z')
                return fail("trailing backslash"), false;
            literal = text[at++] & 31;
            return true;
        }
        case 'u': {
            int code = 0;
            for (int i = 0; i < 4; ++i, ++at) {
                const char h = more() ? text[at] : '\0';
                const int digit = h >= '0' && h <= '9' ? h - '0' : (h | 0x20) >= 'a' && (h | 0x20) <= 'f' ? (h | 0x20) - 'a' + 10 : -1;
                if (digit < 0)
                    return fail("invalid hexadecimal escape"), false;
                code = code * 16 + digit;
            }
            if (code > 255)
                return fail("invalid hexadecimal escape"), false;
            literal = code;
            return true;
        }
        case 'x': {
            auto hex = [](char h) {
                return h >= '0' && h <= '9' ? h - '0' : (h | 0x20) >= 'a' && (h | 0x20) <= 'f' ? (h | 0x20) - 'a' + 10 : -1;
            };
            if (at + 2 > text.size() || hex(text[at]) < 0 || hex(text[at + 1]) < 0)
                return fail("invalid hexadecimal escape"), false;
            literal = hex(text[at]) * 16 + hex(text[at + 1]);
            at += 2;
            return true;
        }
        default:
            if (c >= '1' && c <= '9')
                return fail("backreferences are not supported"), false;
            literal = static_cast<unsigned char>(c);
            return true;
        }
        bool negated = c >= 'A' && c <= 'Z';
        for (int b = 0; b < 256; ++b)
            set[b] = set[b] || named[b] != negated;
        return true;
    }

// by Prostone
    bool namedClass(Set& set) {
        size_t end = text.find(":]", at + 2);
        if (end == std::string_view::npos)
            return fail("unterminated character class"), false;
        std::string name(text.substr(at + 2, end - at - 2));
        for (char& c : name)
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        static constexpr std::pair<std::string_view, int (*)(int)> classes[] = {{"alnum", std::isalnum},
            {"alpha", std::isalpha}, {"cntrl", std::iscntrl}, {"digit", std::isdigit}, {"d", std::isdigit},
            {"graph", std::isgraph}, {"lower", std::islower}, {"print", std::isprint}, {"punct", std::ispunct},
            {"space", std::isspace}, {"s", std::isspace}, {"upper", std::isupper}, {"xdigit", std::isxdigit}};
        bool known = name == "blank" || name == "w";
        for (int b = 0; b < 128; ++b)
            set[b] = set[b] || (name == "blank" && (b == ' ' || b == '\t')) ||
                     (name == "w" && wordByte(static_cast<unsigned char>(b)));
        for (const auto& [candidate, test] : classes)
            if (name == candidate) {
                known = true;
                for (int b = 0; b < 128; ++b)
                    set[b] = set[b] || test(b) != 0;
            }
        if (!known)
            return fail("unknown character class name"), false;
        at = end + 2;
        return true;
    }

    bool collated(Set& set, char kind) {
        const char close[] = {kind, ']', '\0'};
        const size_t end = text.find(close, at + 2);
        if (end == std::string_view::npos)
            return fail("unterminated character class"), false;
        if (end != at + 3)
            return fail("unknown collating element"), false;
        const unsigned char c = static_cast<unsigned char>(text[at + 2]);
        set[c] = true;
        if (kind == '=')
            set[static_cast<unsigned char>(std::tolower(c))] = set[static_cast<unsigned char>(std::toupper(c))] = true;
        at = end + 2;
        return true;
    }

    bool rangeAfterClass() const { return at + 1 < text.size() && text[at] == '-' && text[at + 1] != ']'; }

    Ptr bracket() {
        Set set(256, false);
        bool negated = more() && text[at] == '^';
        at += negated;
        while (more() && text[at] != ']') {
            if (text.substr(at, 2) == "[:") {
                if (!namedClass(set))
                    return nullptr;
                continue;
            }
            if (text.substr(at, 2) == "[." || text.substr(at, 2) == "[=") {
                if (!collated(set, text[at + 1]))
                    return nullptr;
                continue;
            }
            int from = static_cast<unsigned char>(text[at++]);
            if (from == '\\') {
                if (more() && text[at] == 'b')
                    from = '\b', ++at;
                else if (!escape(set, from))
                    return nullptr;
                if (from < 0) {
                    if (rangeAfterClass())
                        return fail("invalid range in character class");
                    continue;
                }
            }
            int to = from;
            if (at + 1 < text.size() && text[at] == '-' && text[at + 1] != ']') {
                ++at;
                to = static_cast<unsigned char>(text[at++]);
                if (to == '\\' && (!escape(set, to) || to < 0))
                    return fail("invalid range in character class");
                if (to < from)
                    return fail("invalid range in character class");
            }
            addRange(set, static_cast<unsigned char>(from), static_cast<unsigned char>(to));
        }
        if (!more())
            return fail("unterminated character class");
        ++at;
        if (negated)
            set.flip();
        return atom(std::move(set));
    }

// made by Prostone - leakd.fr
    Ptr single() {
        char c = text[at++];
        Set set(256, false);
        switch (c) {
        case '.':
            set.assign(256, true);
            set['\n'] = set['\r'] = false;
            return atom(std::move(set));
        case '^': return node(Node::Assert, Instruction::LineStart);
        case '$': return node(Node::Assert, Instruction::LineEnd);
        case '[': return bracket();
        case '*': case '+': case '?': case '{': return fail("nothing to repeat");
        case ']': return fail("unterminated character class");
        case '}': return fail("unmatched }");
        case '(': {
            int group = -1;
            if (text.substr(at, 2) == "?:")
                at += 2;
            else if (text.substr(at, 2) == "?=" || text.substr(at, 2) == "?!") {
                bool negated = text[at + 1] == '!';
                at += 2;
                Ptr inner = alternative();
                if (!inner)
                    return nullptr;
                if (!more() || text[at] != ')')
                    return fail("unterminated group");
                ++at;
                Ptr result = node(Node::Look, negated);
                result->kids.push_back(std::move(inner));
                return result;
            }
            else if (more() && text[at] == '?')
                return fail("nothing to repeat");
            else if (groups >= kMaxGroups)
                return fail("too many groups");
            else
                group = groups++;
            Ptr inner = alternative();
            if (!inner)
                return nullptr;
            if (!more() || text[at] != ')')
                return fail("unterminated group");
            ++at;
            Ptr result = node(Node::Group, group);
            result->kids.push_back(std::move(inner));
            return result;
        }
        case '\\': {
            if (more() && text[at] >= '1' && text[at] <= '9') {
                int group = 0;
                if (!number(group) || group >= groups)
                    return fail("backreferences are not supported");
                return node(Node::Back, group);
            }
            if (more() && (text[at] == 'b' || text[at] == 'B'))
                return node(Node::Assert, text[at++] == 'b' ? Instruction::WordBoundary : Instruction::NotWordBoundary);
            int literal = -1;
            if (!escape(set, literal))
                return nullptr;
            if (literal >= 0)
                set[literal] = true;
            return atom(std::move(set));
        }
        default:
            set[static_cast<unsigned char>(c)] = true;
            return atom(std::move(set));
        }
    }

// LeakD Env Logger
    int push(Instruction::Op op, int x = 0, int y = 0) {
        regex.program_.push_back({op, x, y});
        return static_cast<int>(regex.program_.size() - 1);
    }
    int here() const { return static_cast<int>(regex.program_.size()); }

    bool emit(const Node& n) {
        if (regex.program_.size() > kMaxProgram || ++emitted > kMaxEmitted)
            return false;
        auto& program = regex.program_;
        switch (n.kind) {
        case Node::Atom: push(Instruction::Class, n.value); return true;
        case Node::Assert: push(static_cast<Instruction::Op>(n.value)); return true;
        case Node::Concat:
            for (const Ptr& kid : n.kids)
                if (!emit(*kid))
                    return false;
            return true;
        case Node::Alternative: {
            std::vector<int> ends;
            for (size_t i = 0; i < n.kids.size(); ++i) {
                int split = i + 1 < n.kids.size() ? push(Instruction::Split) : -1;
                if (split >= 0)
                    program[split].x = here();
                if (!emit(*n.kids[i]))
                    return false;
                if (split >= 0) {
                    ends.push_back(push(Instruction::Jump));
                    program[split].y = here();
                }
            }
            for (int end : ends)
                program[end].x = here();
            return true;
        }
        case Node::Group: {
            if (n.value >= 0)
                push(Instruction::Save, 2 * n.value);
            if (!emit(*n.kids[0]))
                return false;
            if (n.value >= 0)
                push(Instruction::Save, 2 * n.value + 1);
            return true;
        }
        case Node::Back: push(Instruction::Backreference, n.value); return true;
        case Node::Look: {
            int look = push(Instruction::Lookahead, 0, n.value);
            if (!emit(*n.kids[0]))
                return false;
            push(Instruction::Match);
            program[look].x = here();
            return true;
        }
        case Node::Repeat: {
            for (int i = 0; i < n.min; ++i)
                if (!emit(*n.kids[0]))
                    return false;
            std::vector<int> splits;
            int optional = n.max < 0 ? 1 : n.max - n.min;
            for (int i = 0; i < optional; ++i) {
                splits.push_back(push(Instruction::Split));
                if (!emit(*n.kids[0]))
                    return false;
            }
            if (n.max < 0)
                push(Instruction::Jump, splits[0]);
            for (int split : splits) {
                program[split].x = n.greedy ? split + 1 : here();
                program[split].y = n.greedy ? here() : split + 1;
            }
            return true;
        }
        }
        return false;
    }
};

// by LeakD
bool Regex::compile(std::string_view pattern, std::string& error) {
    program_.clear();
    classes_.clear();
    if (pattern.size() > kMaxPattern) {
        error = "pattern is too long";
        return false;
    }
    Parser parser{*this, pattern};
    Parser::Ptr tree = parser.alternative();
    if (tree && parser.more())
        tree = parser.fail("unmatched )");
    if (!tree) {
        error = parser.error;
        return false;
    }
    slots_ = 2 * parser.groups;
    parser.push(Instruction::Save, 0);
    if (!parser.emit(*tree)) {
        error = "pattern is too large";
        return false;
    }
    parser.push(Instruction::Save, 1);
    parser.push(Instruction::Match);
    backtracks_ = std::any_of(program_.begin(), program_.end(), [](const Instruction& in) {
        return in.op == Instruction::Backreference || in.op == Instruction::Lookahead;
    });
    return true;
}

struct Regex::Attempt {
    std::string_view text;
    size_t notEmptyAt;
    const std::function<bool()>& cancelled;
    std::string& limit;
    size_t steps = 0;
    bool stopped = false;
};

bool Regex::backtrack(Attempt& attempt, int pc, size_t pos, std::vector<size_t>& slots, int depth) const {
    struct Choice {
        int pc;
        size_t pos;
        int slot;
        size_t value;
    };
    std::vector<Choice> choices;
    std::string_view text = attempt.text;
    for (;;) {
        if (++attempt.steps > kMaxSteps) {
            attempt.limit = "complexity";
            return false;
        }
        if (attempt.steps % 4096 == 0 && attempt.cancelled && attempt.cancelled())
            attempt.stopped = true;
        if (attempt.stopped)
            return false;
        if (choices.size() > kMaxBacktrack) {
            attempt.limit = "stack";
            return false;
        }
        const Instruction& in = program_[pc];
        bool ok = true;
        switch (in.op) {
        case Instruction::Class:
            ok = pos < text.size() && classes_[in.x][static_cast<unsigned char>(text[pos])];
            ++pos;
            ++pc;
            break;
        case Instruction::Split:
            choices.push_back({in.y, pos, -1, 0});
            pc = in.x;
            break;
        case Instruction::Jump: pc = in.x; break;
        case Instruction::Save:
            choices.push_back({0, 0, in.x, slots[in.x]});
            slots[in.x] = pos;
            ++pc;
            break;
        case Instruction::LineStart: ok = pos == 0; ++pc; break;
        case Instruction::LineEnd: ok = pos == text.size(); ++pc; break;
        case Instruction::WordBoundary:
        case Instruction::NotWordBoundary: {
            bool before = pos > 0 && wordByte(static_cast<unsigned char>(text[pos - 1]));
            bool after = pos < text.size() && wordByte(static_cast<unsigned char>(text[pos]));
            ok = (before != after) == (in.op == Instruction::WordBoundary);
            ++pc;
            break;
        }
        case Instruction::Backreference: {
            size_t from = slots[2 * in.x], to = slots[2 * in.x + 1];
            if (from != kUnset && to != kUnset && to >= from) {
                std::string_view group = text.substr(from, to - from);
                attempt.steps += group.size();
                ok = text.substr(pos, group.size()) == group;
                pos += group.size();
            }
            ++pc;
            break;
        }
        case Instruction::Lookahead: {
            std::vector<size_t> inner = slots;
            bool found = depth < kMaxNesting && backtrack(attempt, pc + 1, pos, inner, depth + 1);
            if (!attempt.limit.empty() || attempt.stopped)
                return false;
            ok = found != (in.y != 0);
            if (ok && found)
                for (size_t i = 0; i < slots.size(); ++i)
                    if (slots[i] != inner[i]) {
                        choices.push_back({0, 0, static_cast<int>(i), slots[i]});
                        slots[i] = inner[i];
                    }
            pc = in.x;
            break;
        }
        case Instruction::Match:
            if (depth > 0 || pos != attempt.notEmptyAt)
                return true;
            ok = false;
            break;
        }
        while (!ok) {
            if (choices.empty())
                return false;
            Choice choice = choices.back();
            choices.pop_back();
            if (choice.slot >= 0) {
                slots[choice.slot] = choice.value;
            } else {
                pc = choice.pc;
                pos = choice.pos;
                ok = true;
            }
        }
    }
}

// Discord: prostone_hel - leakd.fr
bool Regex::search(std::string_view text, size_t from, std::vector<size_t>& captures,
    const std::function<bool()>& cancelled, std::string& limit, bool here) const {
    if (backtracks_) {
        Attempt attempt{text, here ? from : kUnset, cancelled, limit};
        for (size_t pos = from; pos <= text.size() && limit.empty() && !attempt.stopped && !(here && pos > from); ++pos) {
            std::vector<size_t> slots(slots_, kUnset);
            if (backtrack(attempt, 0, pos, slots, 0)) {
                captures = std::move(slots);
                return true;
            }
        }
        return false;
    }
    struct Thread {
        int pc;
        std::vector<size_t> slots;
    };
    struct Item {
        int pc;
        int slot;
        size_t value;
    };
    std::vector<size_t> visited(program_.size(), 0);
    std::vector<Item> stack;
    std::vector<Thread> current, next;

    auto add = [&](std::vector<Thread>& list, int start, std::vector<size_t>& slots, size_t pos) {
        stack.push_back({start, -1, 0});
        while (!stack.empty()) {
            Item item = stack.back();
            stack.pop_back();
            if (item.slot >= 0) {
                slots[item.slot] = item.value;
                continue;
            }
            int pc = item.pc;
            if (visited[pc] == pos + 1)
                continue;
            visited[pc] = pos + 1;
            const Instruction& in = program_[pc];
            auto go = [&](int target) { stack.push_back({target, -1, 0}); };
            bool before = pos > 0 && wordByte(static_cast<unsigned char>(text[pos - 1]));
            bool after = pos < text.size() && wordByte(static_cast<unsigned char>(text[pos]));
            switch (in.op) {
            case Instruction::Jump: go(in.x); break;
            case Instruction::Split:
                go(in.y);
                go(in.x);
                break;
            case Instruction::Save:
                stack.push_back({0, in.x, slots[in.x]});
                slots[in.x] = pos;
                go(pc + 1);
                break;
            case Instruction::LineStart:
                if (pos == 0) go(pc + 1);
                break;
            case Instruction::LineEnd:
                if (pos == text.size()) go(pc + 1);
                break;
            case Instruction::WordBoundary:
                if (before != after) go(pc + 1);
                break;
            case Instruction::NotWordBoundary:
                if (before == after) go(pc + 1);
                break;
            default: list.push_back({pc, slots});
            }
        }
    };

// by LeakD - leakd.fr
    bool matched = false;
    std::vector<size_t> fresh(slots_, kUnset);
    size_t steps = 0;
    for (size_t pos = from; pos <= text.size(); ++pos) {
        if (!matched && !(here && pos > from))
            add(current, 0, fresh, pos);
        if (current.empty() && (matched || here))
            break;
        next.clear();
        for (Thread& thread : current) {
            const Instruction& in = program_[thread.pc];
            if (in.op == Instruction::Match) {
                if (here && pos == from)
                    continue;
                matched = true;
                captures = thread.slots;
                break;
            }
            if (pos < text.size() && classes_[in.x][static_cast<unsigned char>(text[pos])])
                add(next, thread.pc + 1, thread.slots, pos + 1);
        }
        current.swap(next);
        steps += current.size() + 1;
        if (steps > 4096) {
            steps = 0;
            if (cancelled && cancelled())
                return false;
        }
    }
    return matched;
}

}
