// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include "core/text.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#endif

namespace rbx::log::repeats {

inline uint64_t mix(uint64_t hash, uint64_t word) {
    hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
    return hash ^ hash >> 32;
}
inline uint64_t hashOf(std::string_view s) {
    uint64_t hash = s.size() * 0xD6E8FEB86659FD93ull, word = 0;
    size_t i = 0;
    for (; i + 8 <= s.size(); i += 8) {
        std::memcpy(&word, s.data() + i, 8);
        hash = mix(hash, word);
    }
    word = 0;
    std::memcpy(&word, s.data() + i, s.size() - i);
    return mix(hash, word);
}

inline std::string_view content(std::string_view line) {
    size_t start = line.find("] ");
    if (start != std::string_view::npos)
        line.remove_prefix(start + 2);
    if (!line.empty() && line.back() == '\n')
        line.remove_suffix(1);
    return line;
}

// by LeakD
inline std::string_view unmarked(std::string_view text) {
    constexpr std::string_view kMark = " [explorer]";
    if (text.ends_with(kMark))
        text.remove_suffix(kMark.size());
    return text;
}

inline std::string_view stampOf(std::string_view line) { return line.substr(0, line.find(']') + 1); }

inline std::string_view unscoped(std::string_view text) {
    if (text.starts_with("  #"))
        if (size_t space = text.find(' ', 3); space != std::string_view::npos)
            text.remove_prefix(space + 1);
    return text;
}

inline bool digit(char c) { return c >= '0' && c <= '9'; }

inline size_t nextNumber(std::string_view s, size_t i) {
#if defined(_M_X64) || defined(__x86_64__)
    for (; i + 16 <= s.size(); i += 16) {
        const __m128i bytes = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s.data() + i));
        const __m128i digits = _mm_and_si128(_mm_cmpgt_epi8(bytes, _mm_set1_epi8('0' - 1)), _mm_cmplt_epi8(bytes, _mm_set1_epi8('9' + 1)));
        const __m128i parentheses = _mm_cmpeq_epi8(_mm_or_si128(bytes, _mm_set1_epi8(1)), _mm_set1_epi8(')'));
        if (const unsigned found = unsigned(_mm_movemask_epi8(_mm_or_si128(digits, parentheses)))) return i + size_t(std::countr_zero(found));
    }
#endif
    while (i < s.size() && !digit(s[i]) && s[i] != '(' && s[i] != ')')
        ++i;
    return i;
}

struct Shape {
    uint64_t still = 0, bare = 0;
    uint64_t moved = 0;
};
inline Shape shapeOf(std::string_view s) {
    thread_local std::string still, bare;
    still.clear();
    bare.clear();
    int made = 0;
    size_t whole = 0;
    for (size_t i = 0; i < s.size();) {
        const size_t next = nextNumber(s, i);
        still.append(s, i, next - i);
        bare.append(s, i, next - i);
        if (next < s.size() && s[next] == '(' && still.ends_with("Color3.fromRGB"))
            for (std::string* text : {&still, &bare})
                text->replace(text->size() - 7, 7, "new");
        if ((i = next) == s.size())
            break;
        const char c = s[i];
        if (!digit(c)) {
            if (c == '(') {
                std::string_view before = s.substr(0, i);
                if (made || before.ends_with(".new") || before.ends_with(".fromRGB") || before.ends_with(".fromScale") ||
                    before.ends_with(".fromOffset"))
                    ++made;
            } else if (made) {
                --made;
            }
            still += c;
            bare += c;
            ++i;
            continue;
        }
        const bool minus = i && s[i - 1] == '-' && (i == 1 || s[i - 2] == ' ' || s[i - 2] == '(' || s[i - 2] == ',');
        size_t end = i;
        bool fraction = false;
        while (end < s.size() && (digit(s[end]) || (s[end] == '.' && end + 1 < s.size() && digit(s[end + 1])) ||
                                     (s[end] == 'e' && end + 2 < s.size() && (s[end + 1] == '-' || s[end + 1] == '+')))) {
            fraction = fraction || s[end] == '.' || s[end] == 'e';
            end += s[end] == 'e' ? 2 : 1;
        }
        if (minus)
            bare.pop_back();
        bare += '#';
        if (minus && (fraction || made))
            still.pop_back();
        if (fraction || made || s.substr(0, i).ends_with(" -> #"))
            still += '#';
        else
            still.append(s, i, end - i);
        whole = still.size();
        i = end;
    }
    const uint64_t kept = hashOf(still);
    size_t first = whole;
    while (first && digit(still[first - 1]))
        --first;
    return {kept, hashOf(bare), first < whole ? hashOf(still.replace(first, whole - first, 1, '#')) : kept};
}

// Discord: prostone_hel - leakd.fr
inline bool onlyAsks(std::string_view name) {
    for (std::string_view asks : {"checkcaller", "getnamecallmethod", "get_namecall_method", "getcallingscript", "getgenv", "getrenv",
             "isexecutorclosure", "iscclosure", "islclosure", "isnewcclosure", "debug.getinfo", "debug.info"})
        if (name == asks)
            return true;
    return false;
}

inline bool frameSignal(std::string_view target) { return target.starts_with("game.RunService."); }

inline bool onlyLooks(std::string_view name) {
    static const std::unordered_set<std::string_view> names = {"IsA", "FindFirstChild", "FindFirstChildOfClass",
        "FindFirstChildWhichIsA", "FindFirstAncestor", "FindFirstAncestorOfClass", "FindFirstAncestorWhichIsA", "GetChildren",
        "GetDescendants", "GetFullName", "GetAttribute", "GetAttributes", "GetTags", "HasTag", "IsDescendantOf", "IsAncestorOf",
        "GetService", "FindService", "GetPlayers", "GetPlayerFromCharacter", "GetMouse", "GetMouseLocation", "GetState",
        "GetTextSize", "GetTextBoundsAsync", "GenerateGUID", "GetPropertyChangedSignal", "GetAttributeChangedSignal",
        "WorldToViewportPoint", "WorldToScreenPoint", "DistanceFromCharacter", "GetPivot", "GetBoundingBox", "GetExtentsSize",
        "ScreenPointToRay", "ViewportPointToRay", "Raycast", "Blockcast", "Spherecast", "Shapecast", "GetPartsInPart",
        "GetPartBoundsInBox", "GetPartBoundsInRadius", "GetPartsObscuringTarget", "GetTouchingParts",
        "gethui", "get_hidden_gui", "cloneref", "compareinstances", "checkcaller", "getgenv", "getrenv", "identifyexecutor",
        "getexecutorname", "isfile", "isfolder"};
    return names.count(name) != 0;
}

inline std::string_view looked(std::string_view rest) {
    const auto word = [](char c) { return digit(c) || c == '_' || ((c | 32) >= 'a' && (c | 32) <= 'z'); };
    if (rest.starts_with("GET ")) {
        rest = rest.substr(0, rest.find(" -> "));
        size_t start = rest.size();
        while (start && word(rest[start - 1]))
            --start;
        return rest.substr(start);
    }
    if (!rest.starts_with("CALL ") || rest.find(" !! ") != std::string_view::npos)
        return {};
    if (const std::string_view called = rest.substr(5, rest.find('(', 5) - 5); onlyAsks(called))
        return called;
    for (size_t open = rest.find('('); open != std::string_view::npos; open = rest.find('(', open + 1)) {
        size_t start = open;
        while (start && word(rest[start - 1]))
            --start;
        if (start < open && rest[start - 1] == ':' && onlyLooks(rest.substr(start, open - start)))
            return rest.substr(start, open - start);
    }
    return {};
}

// by LeakD - leakd.fr
inline uint32_t scopeOf(std::string_view text) {
    uint32_t n = 0;
    if (text.starts_with("  #"))
        for (size_t i = 3; i < text.size() && digit(text[i]); ++i)
            n = n * 10 + uint32_t(text[i] - '0');
    return n;
}

inline bool callsWait(std::string_view rest) {
    return rest.starts_with("CALL wait(") || rest.starts_with("CALL task.wait(") ||
           (rest.starts_with("CALL game.RunService.") && rest.find(":Wait(") != std::string_view::npos);
}
inline bool waited(std::string_view rest) {
    return rest.starts_with("RET wait ") || rest.starts_with("RET task.wait ") ||
           (rest.starts_with("RET game.RunService.") && rest.find(":Wait ") != std::string_view::npos);
}

inline std::string_view calledIn(std::string_view rest) {
    const auto word = [](char c) { return digit(c) || c == '_' || c == '.' || ((c | 32) >= 'a' && (c | 32) <= 'z'); };
    const size_t begins = rest.find(' ') + 1;
    for (size_t open = rest.find_first_of("(-"); open != std::string_view::npos; open = rest.find_first_of("(-", open + 1)) {
        size_t end = open;
        while (end && rest[end - 1] == ' ')
            --end;
        size_t start = end;
        while (start && word(rest[start - 1]))
            --start;
        if (start < end && (start == begins || rest[start - 1] == ':'))
            return rest.substr(start, end - start);
    }
    return {};
}

inline std::string_view shows(std::string_view rest) {
    if (!rest.starts_with("SET ") || rest.find(" !! ") != std::string_view::npos)
        return {};
    rest = rest.substr(0, rest.find(" = "));
    return rest.ends_with(".Text") || rest.ends_with(".PlaceholderText") || rest.ends_with(".ContentText") || rest.ends_with(".Title") ? rest : std::string_view();
}

inline bool tells(std::string_view rest) {
    for (std::string_view kind : {"PRINT ", "WARN ", "ERROR ", "HTTP ", "LOAD ", "HOOK ", "UNIMPL "})
        if (rest.starts_with(kind))
            return true;
    if (rest.starts_with("SET "))
        return !shows(rest).empty();
    if (!rest.starts_with("CALL ") && !rest.starts_with("RET "))
        return false;
    const std::string_view name = calledIn(rest);
    static constexpr std::string_view kOutward[] = {"server", "client", "fire", "invoke", "kick", "teleport", "purchase", "prompt", "http", "request",
        "websocket", "send", "publish", "async", "clipboard", "writefile", "appendfile", "delfile", "delfolder", "makefolder", "loadstring", "loadfile",
        "dofile", "setcore", "chat", "notif", "message", "rconsole", "queue", "saveinstance", "setfflag", "hook", "shutdown", "ban"};
    if (onlyLooks(name))
        return false;
    std::string lower(name);
    for (char& c : lower)
        c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    const auto holds = [&](std::string_view part) { return lower.find(part) != std::string::npos; };
    if ((lower.starts_with("is") || lower.starts_with("get") || lower.starts_with("find")) && !holds("http") && !holds("request") && !holds("async"))
        return false;
    return std::any_of(std::begin(kOutward), std::end(kOutward), holds);
}

// leakd.fr
inline uint64_t deedOf(std::string_view rest);

inline std::string withoutGuids(std::string_view s) {
    constexpr size_t kLong = 36;
    std::string out;
    for (size_t i = 0; i < s.size();) {
        bool guid = i + kLong <= s.size() && s[i + 8] == '-' && s[i + 13] == '-' && s[i + 18] == '-' && s[i + 23] == '-';
        for (size_t k = 0; guid && k < kLong; ++k)
            guid = digit(s[i + k]) || ((s[i + k] | 32) >= 'a' && (s[i + k] | 32) <= 'f') || ((k == 8 || k == 13 || k == 18 || k == 23) && s[i + k] == '-');
        if (guid)
            out += '#', i += kLong;
        else
            out += s[i++];
    }
    return out;
}
class Told {
public:
    static constexpr unsigned kInFull = 50;
    static constexpr unsigned kShows = 20;

    void see(const std::string& line) {
        const std::string_view text = content(line), rest = unscoped(text);
        if (!tells(rest))
            return;
        if (exact_.size() < kExact && !exact_.insert(hashOf(rest)).second)
            return;
        const uint64_t form = rest.starts_with("CALL fire") ? deedOf(rest) : shapeOf(rest.size() > 36 && rest.find('-') != std::string_view::npos ? std::string_view(withoutGuids(rest)) : rest).bare;
        auto known = words_.find(form);
        if (known == words_.end()) {
            if (words_.size() < kWords)
                words_.emplace(form, Words{1, 0, 100, std::string(rest.substr(0, 200)), {}}), order_.push_back(form);
        } else if (Words& w = known->second; w.shown < (shows(rest).empty() ? kInFull : kShows)) {
            ++w.shown;
        } else {
            if (spare_.size() >= kSpare)
                spare_.clear();
            spare_[hashOf(line)] = form;
            w.last = text;
            if (++w.left > w.milestone) {
                notes_.push_back(note(stampOf(line), w, " so far"));
                w.milestone *= 10;
            }
            return;
        }
        due_.insert(hashOf(line));
    }
    bool due(const std::string& line) const { return !due_.empty() && due_.count(hashOf(line)); }
    void done(std::string_view line) {
        if (due_.empty() && spare_.empty())
            return;
        const uint64_t hash = hashOf(line);
        due_.erase(hash);
        if (auto it = spare_.find(hash); it != spare_.end()) {
            Words& w = words_[it->second];
            --w.left;
            if (w.last == content(line))
                w.last.clear();
            spare_.erase(it);
        }
    }

// by Prostone
    std::vector<std::string> notes() { return std::exchange(notes_, {}); }
    void report(std::string_view stamp, std::vector<std::string>& out) {
        for (const uint64_t form : order_)
            if (Words& w = words_[form]; w.left) {
                out.push_back(note(stamp, w, ""));
                w.left = 0;
            }
        spare_.clear();
    }

private:
    static constexpr size_t kExact = 1'000'000, kWords = 100'000, kSpare = 100'000;
    struct Words {
        unsigned shown;
        uint64_t left, milestone;
        std::string first, last;
    };
    static std::string note(std::string_view stamp, const Words& w, const char* suffix) {
        return std::string(stamp) + " REPEAT " + std::to_string(w.left) + " more like \"" + w.first + "\" with other " + (w.first.starts_with("CALL fire") ? "objects" : "numbers") +
               (w.last.empty() ? std::string() : ", the last one" + std::string(suffix) + ": " + std::string(unscoped(w.last))) + "\n";
    }
    std::unordered_set<uint64_t> exact_, due_;
    std::unordered_map<uint64_t, uint64_t> spare_;
    std::unordered_map<uint64_t, Words> words_;
    std::vector<uint64_t> order_;
    std::vector<std::string> notes_;
};

inline std::string_view hookedQuestion(std::string_view rest) {
    if (!rest.starts_with("ENTER #") || !rest.substr(0, rest.find('(')).ends_with(".__namecall"))
        return {};
    const std::string_view method = rest.substr(rest.rfind(' ') + 1);
    return onlyLooks(method) ? method : std::string_view();
}

class Questions {
public:
    static constexpr unsigned kShown = 64;

    bool hides(std::string_view line, std::string_view stamp, std::vector<std::string>& out) {
        const std::string_view rest = unscoped(content(line)), hooked = hookedQuestion(rest), name = hooked.empty() ? looked(rest) : hooked;
        if (!entered_.empty() && rest.starts_with("LEAVE #") && rest.find(' ', 7) == std::string_view::npos && callback(rest) == callback(unscoped(content(entered_.back())))) {
            entered_.pop_back();
            return true;
        }
        const auto written = [&] {
            for (std::string& entered : entered_)
                out.push_back(std::move(entered));
            entered_.clear();
            return false;
        };
        if (name.empty() || (rest.starts_with("GET ") && rest.find(" -> ") == std::string_view::npos))
            return written();
        if (stamp != instant_) {
            instant_ = stamp;
            now_.clear();
        }
        const char* const past = name.data() + name.size();
        const std::string_view given = rest.substr(size_t(past - rest.data()));
        const std::string_view asked = given.starts_with("(\"") && name != "IsA" ? given.substr(0, given.find('"', 2)) : std::string_view();
        if (++now_[mix(hashOf(name), hashOf(asked))] <= kShown)
            return written();
        auto [it, added] = hidden_.try_emplace(std::string(name), 0);
        if (added && hidden_.size() <= kNames)
            out.push_back(std::string(stampOf(line)) + " REPEAT " + it->first + ": asked of many objects at once, only counted from here on\n");
        if (hooked.empty())
            ++it->second;
        else
            entered_.emplace_back(line);
        return true;
    }

// made by Prostone - leakd.fr
    void report(std::string_view stamp, std::vector<std::string>& out) {
        std::vector<std::pair<uint64_t, std::string>> counted;
        uint64_t total = 0;
        for (auto& [name, n] : hidden_)
            if (n) {
                counted.emplace_back(n, name);
                total += n;
                n = 0;
            }
        if (counted.empty())
            return;
        std::sort(counted.begin(), counted.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        std::string text = std::string(stamp) + " REPEAT " + std::to_string(total) + " more questions asked of many objects at once:";
        for (size_t i = 0; i < counted.size() && i < kListed; ++i)
            text += (i ? ", " : " ") + counted[i].second + " " + std::to_string(counted[i].first);
        if (counted.size() > kListed)
            text += ", and " + std::to_string(counted.size() - kListed) + " other kinds";
        out.push_back(text + "\n");
    }

private:
    static std::string_view callback(std::string_view rest) {
        rest.remove_prefix(std::min(rest.size(), rest.find('#')));
        return rest.substr(0, std::min(rest.find_first_not_of("0123456789", 1), rest.size()));
    }

    static constexpr size_t kNames = 40, kListed = 12;
    std::vector<std::string> entered_;
    std::string instant_;
    std::unordered_map<uint64_t, unsigned> now_;
    std::unordered_map<std::string, uint64_t> hidden_;
};

class Unchanged {
public:
    static constexpr unsigned kShown = 3;

    bool hides(const Event& e, const std::string& line) {
        if (e.kind == Kind::Set && e.failed && !e.member.empty()) {
            if (refused_.size() >= kProperties)
                refused_.clear();
            Refused& r = refused_[mix(hashOf(e.member), hashOf(std::string_view(e.message).substr(0, 15)))];
            if (r.member.empty())
                r.member = e.member;
            if (++r.seen <= kShown) {
                r.on.insert(e.receiver.str);
                return false;
            }
            ++r.hidden;
            if (!r.on.count(e.receiver.str))
                r.on.insert(e.receiver.str), r.others.push_back(e.receiver.str);
            return true;
        }
        if (e.kind != Kind::Set || e.failed || e.args.empty() || !e.receiver.id || e.member.empty())
            return false;
        if (writes_.size() >= kProperties)
            writes_.clear();
        Write& w = writes_[mix(hashOf(e.member), e.receiver.id)];
        const Value& v = e.args[0];
        const uint64_t value = mix(mix(mix(mix(mix(hashOf(v.str), hashOf(v.text)), std::bit_cast<uint64_t>(v.number == 0 ? 0.0 : v.number)), v.id), v.length), uint64_t(v.type));
        if (!w.seen || w.value != value) {
            w.seen = true;
            w.value = value;
            w.same = 1;
            return false;
        }
        if (++w.same <= kShown)
            return false;
        if (!w.hidden++)
            w.what = std::string(unscoped(content(line)).substr(0, 200));
        return true;
    }

// LeakD Env Logger
    void report(std::string_view stamp, std::vector<std::string>& out) {
        reportRefused(stamp, out);
        std::vector<const Write*> counted;
        uint64_t total = 0;
        for (const auto& [property, w] : writes_)
            if (w.hidden) {
                counted.push_back(&w);
                total += w.hidden;
            }
        if (counted.empty())
            return;
        std::sort(counted.begin(), counted.end(), [](const Write* a, const Write* b) {
            return a->hidden != b->hidden ? a->hidden > b->hidden : a->what < b->what;
        });
        std::string head = std::string(stamp) + " REPEAT " + std::to_string(total) +
                           " writes gave a property the value it already had\n";
        out.push_back(std::move(head));
        for (size_t i = 0; i < counted.size() && i < kListed; ++i)
            out.push_back(std::string(stamp) + " REPEAT   " + counted[i]->what + " (" + std::to_string(counted[i]->hidden) +
                          " more times)\n");
        if (counted.size() > kListed)
            out.push_back(std::string(stamp) + " REPEAT   and " + std::to_string(counted.size() - kListed) + " other properties\n");
        for (auto& [property, w] : writes_)
            w.hidden = 0;
    }

private:
    void reportRefused(std::string_view stamp, std::vector<std::string>& out) {
        std::vector<Refused*> counted;
        for (auto& [property, r] : refused_)
            if (r.hidden)
                counted.push_back(&r);
        std::sort(counted.begin(), counted.end(), [](const Refused* a, const Refused* b) { return a->hidden != b->hidden ? a->hidden > b->hidden : a->member < b->member; });
        for (Refused* r : counted) {
            std::string text = std::string(stamp) + " REPEAT " + std::to_string(r->hidden) + " more writes of " + r->member + " were refused, like those above";
            for (size_t i = 0; i < r->others.size() && i < 2 * kListed; ++i)
                text += (i ? ", " : ", also on ") + r->others[i];
            if (r->others.size() > 2 * kListed)
                text += ", and " + std::to_string(r->others.size() - 2 * kListed) + " other classes";
            out.push_back(text + "\n");
            r->hidden = 0;
            r->others.clear();
        }
    }

// by LeakD
    static constexpr size_t kProperties = 100'000;
    static constexpr size_t kListed = 8;
    struct Refused {
        std::string member;
        unsigned seen = 0;
        uint64_t hidden = 0;
        std::unordered_set<std::string> on;
        std::vector<std::string> others;
    };
    std::unordered_map<uint64_t, Refused> refused_;
    struct Write {
        bool seen = false;
        uint64_t value = 0;
        unsigned same = 0;
        uint64_t hidden = 0;
        std::string what;
    };
    std::unordered_map<uint64_t, Write> writes_;
};

inline uint64_t deedOf(std::string_view rest) {
    const std::string_view kind = rest.substr(0, rest.find(' '));
    if (kind == "ENTER" || kind == "LEAVE" || kind == "PRINT" || kind == "WARN")
        return hashOf(kind);
    const size_t refused = rest.find(" !! ");
    const uint64_t failed = refused == std::string_view::npos ? 0 : shapeOf(rest.substr(refused)).bare;
    if (kind == "GET" || kind == "SET") {
        rest = rest.substr(0, std::min(rest.find(kind == "GET" ? " -> " : " = "), refused));
        return mix(mix(hashOf(kind), hashOf(rest.substr(rest.rfind('.') + 1))), failed);
    }
    if (kind == "CALL" || kind == "RET" || kind == "CONNECT") {
        const std::string_view name = calledIn(rest);
        if (name.empty())
            return hashOf(rest);
        const std::string_view given = rest.substr(size_t(name.data() + name.size() - rest.data()));
        return mix(mix(mix(hashOf(kind), hashOf(name)), given.starts_with("(\"") && !tells(rest) ? hashOf(given.substr(0, given.find('"', 2))) : 0), failed);
    }
    return shapeOf(rest).bare;
}

class Alike {
public:
    static constexpr size_t kFew = 2, kSome = 6;

    void see(const Event& e, const std::string& line) {
        ended_ = 0;
        begins_ = false;
        if (e.kind == Kind::Enter && e.callbackId) {
            if (open_.size() >= kDeep)
                open_.erase(open_.begin());
            open_.push_back({e.callbackId, signalOf(e.target), 1});
            part();
            return;
        }
        if (open_.empty())
            return;
        if (e.kind == Kind::Leave && open_.back().callback == e.callbackId) {
            const Open run = open_.back();
            open_.pop_back();
            ended_ = e.failed || !e.results.empty() ? 0 : run.did;
            if (ended_ && runs_.size() < kKnown)
                runs_[mix(run.signal, run.did)].insert(run.callback);
            if (!open_.empty())
                open_.back().did = mix(open_.back().did, run.did);
            return;
        }
        open_.back().did = mix(open_.back().did, deedOf(unmarked(unscoped(content(line)))));
        part();
    }

// Discord: prostone_hel - leakd.fr
    bool begins() const { return begins_; }
    bool known(uint64_t signal, uint32_t callback) const {
        const auto it = ended_ ? runs_.find(mix(signal, ended_)) : runs_.end();
        return it != runs_.end() && it->second.size() - it->second.count(callback) >= needed(signal);
    }
    static uint64_t signalOf(std::string_view target) {
        return frameSignal(target) ? mix(hashOf(target), 1) << 1 | 1 : hashOf(target.substr(target.rfind('.') + 1)) << 1;
    }

private:
    static size_t needed(uint64_t signal) { return signal & 1 ? kFew : kSome; }
    void part() {
        const uint64_t at = mix(open_.back().signal, open_.back().did);
        const auto it = parts_.size() < kKnown ? parts_.try_emplace(at, 0).first : parts_.find(at);
        begins_ = it != parts_.end() && ++it->second > needed(open_.back().signal);
    }
    static constexpr size_t kDeep = 16, kKnown = 50'000;
    struct Open {
        uint32_t callback;
        uint64_t signal, did;
    };
    std::vector<Open> open_;
    uint64_t ended_ = 0;
    bool begins_ = false;
    std::unordered_map<uint64_t, std::unordered_set<uint32_t>> runs_;
    std::unordered_map<uint64_t, unsigned> parts_;
};

class CallbackRuns {
public:
    explicit CallbackRuns(const Told& told) : told_(&told) {}

    bool add(const Event& e, const std::string& line, std::vector<std::string>& passed, bool aside = false, bool counting = false) {
        counted_ = {};
        counting_ = counting;
        alike_.see(e, line);
        const bool taken = pass(e, line, passed) || (!aside && step(e, line, passed));
        const std::string_view text = content(line);
        if (alone_.rounds && !pass_ && !counting) {
            if (scopeOf(text) != alone_.scope) {
                alone_ = {};
            } else {
                if (alone_.deeds.size() < kShapes)
                    alone_.deeds.insert(deedOf(unmarked(unscoped(text))));
                ++alone_.size;
            }
        }
        waits_ = callsWait(unscoped(text));
        lastScope_ = scopeOf(text);
        if (e.kind == Kind::Call)
            starts(unscoped(text));
        return taken;
    }

// by LeakD - leakd.fr
    struct Counted {
        bool any = false, before = false;
        uint32_t callback = 0;
        std::string_view name;
    };
    const Counted& counted() const { return counted_; }
    bool inFrame() const { return run_ && run_->frame; }
    bool inRun() const { return run_.has_value(); }
    size_t held() const { return run_ ? run_->lines.size() : pass_ ? pass_->lines.size() : 0; }

    void flush(std::vector<std::string>& passed) {
        if (pass_)
            leave(passed);
        if (!run_)
            return;
        passed.insert(passed.end(), run_->lines.begin(), run_->lines.end());
        if (run_->frame)
            remember(*run_);
        run_.reset();
    }

    void letGo(std::vector<std::string>& passed) {
        if (pass_ && pass_->lines.size() == 1) {
            passed.push_back(std::move(pass_->lines[0]));
            pass_.reset();
        }
        flush(passed);
    }

    void report(std::string_view stamp, std::vector<std::string>& out) {
        std::vector<Known*> counted;
        for (auto& [key, k] : known_)
            if (k.hidden > k.reported)
                counted.push_back(&k);
        std::sort(counted.begin(), counted.end(), [](const Known* a, const Known* b) { return a->callback != b->callback ? a->callback < b->callback : a->name < b->name; });
        std::map<std::string, std::pair<std::vector<uint32_t>, uint64_t>> like;
        for (Known* k : counted) {
            if (!k->written && k->callback) {
                auto& [who, runs] = like[frameSignal(k->name) ? k->name : k->name.substr(k->name.rfind('.') + 1)];
                who.push_back(k->callback);
                runs += k->hidden - k->reported;
            } else {
                out.push_back(note(stamp, *k, ""));
            }
            k->reported = k->hidden;
        }
        for (const auto& [name, group] : like) {
            const auto& [who, runs] = group;
            std::string text = std::string(stamp) + " REPEAT " + std::to_string(who.size()) + (who.size() == 1 ? " more handler of " : " more handlers of ") + std::string(text::prefix(name, 200)) +
                               " did what those above do, objects and values aside, " + std::to_string(runs) + (runs == 1 ? " time:" : " times:");
            for (size_t i = 0; i < who.size() && i < 40; ++i)
                text += (i ? ", #" : " #") + std::to_string(who[i]);
            out.push_back(text + (who.size() > 40 ? "...\n" : "\n"));
        }
    }

// leakd.fr
    static std::string atOnce(const std::string& enter) {
        std::string line = enter.substr(0, enter.size() - 1);
        size_t at = line.find(" ENTER #");
        if (at != std::string::npos)
            line.replace(at, 7, " RUN ");
        return line + " (nothing logged in it)\n";
    }

private:
    static constexpr unsigned kVariants = 8;
    static constexpr unsigned kWritten = 64;
    static constexpr unsigned kPasses = 1000;
    static constexpr unsigned kOften = 20;
    static constexpr size_t kLines = 400;
    static constexpr size_t kCallbacks = 4096;
    static constexpr size_t kThreads = 20'000;
    static constexpr std::string_view kThread = " -> thread [#";
    static constexpr size_t kRun = 2000;
    static constexpr size_t kLongRun = 50'000;
    static constexpr unsigned kAlone = 12;
    static constexpr size_t kAloneLines = 150;
    static constexpr size_t kShapes = 4096;

    struct Run {
        uint64_t key = 0;
        uint32_t scope = 0;
        bool frame = false;
        bool writing = false;
        bool plain = false;
        int depth = 0;
        std::vector<std::string> lines;
        std::vector<uint64_t> fine, coarse, deeds;
        uint64_t signal = 0;
        bool like = false;
        bool rest = false;
        std::string name;
    };
    struct Known {
        std::unordered_set<uint64_t> lines, runs, deeds, moves;
        unsigned written = 0;
        size_t wrote = 0;
        uint64_t hidden = 0, reported = 0, milestone = 100;
        uint32_t callback = 0;
        std::string name;
    };

// by Prostone
    bool step(const Event& e, const std::string& line, std::vector<std::string>& passed) {
        if (!run_) {
            if (e.kind != Kind::Enter || !e.callbackId)
                return false;
            run_.emplace();
            run_->key = e.callbackId;
            const bool often = frameSignal(e.target) || (!e.target.starts_with("game.__") && ran_.size() < kThreads && ++ran_[e.callbackId] > kOften);
            run_->signal = Alike::signalOf(e.target);
            const bool room = known_.size() < kCallbacks || known_.count(e.callbackId);
            run_->frame = often && room;
            run_->like = !run_->frame && room && alike_.begins() && !e.target.starts_with("game.__");
            run_->name = run_->like ? e.target : std::string();
            if (run_->frame) {
                Known& k = known_[e.callbackId];
                k.callback = e.callbackId;
                k.name = e.target;
                take(line, passed);
            } else {
                run_->lines.push_back(line);
            }
            return true;
        }
        if (e.kind == Kind::Leave && e.callbackId == run_->key && run_->depth == 0) {
            run_->plain = !e.failed && e.message.empty() && e.results.empty();
            take(line, passed);
            end(passed);
            return true;
        }
        if (!run_->frame) {
            if (run_->like && e.kind != Kind::Enter && alike_.begins() && run_->lines.size() < kRun) {
                run_->lines.push_back(line);
                return true;
            }
            flush(passed);
            return step(e, line, passed);
        }
        if (e.kind == Kind::Limit || e.kind == Kind::End) {
            flush(passed);
            return false;
        }
        if (e.kind == Kind::Enter) {
            if (e.callbackId == run_->key) {
                ++run_->depth;
            } else if (frameSignal(e.target)) {
                flush(passed);
                return step(e, line, passed);
            }
        } else if (e.kind == Kind::Leave && e.callbackId == run_->key) {
            --run_->depth;
        }
        take(line, passed);
        return true;
    }

// made by Prostone - leakd.fr
    bool pass(const Event& e, const std::string& line, std::vector<std::string>& passed) {
        if (pass_ && !goesOn(e, line)) {
            if (pass_->depth == 0 && rests_.size() < kThreads)
                rests_[pass_->scope] = pass_->key;
            leave(passed);
        }
        if (!pass_) {
            if (run_)
                return false;
            uint64_t key = passBegins(e, line);
            const auto rest = rests_.empty() || e.kind == Kind::Enter || e.kind == Kind::Leave ? rests_.end() : rests_.find(scopeOf(content(line)));
            const bool goes = !key && rest != rests_.end() && known_.count(rest->second);
            if (goes)
                key = rest->second;
            if (rest != rests_.end())
                rests_.erase(rest);
            if (!key)
                return false;
            pass_.emplace();
            pass_->key = key;
            pass_->rest = goes;
            pass_->scope = scopeOf(content(line));
            Known& k = known_[key];
            if (k.name.empty()) {
                k.callback = pass_->scope;
                k.name = passName_;
            }
            if (alone_.began) {
                k.deeds = std::move(alone_.deeds);
                k.wrote = kLines;
                alone_ = {};
            }
        }
        Run& now = *pass_;
        const bool inside = now.depth > 0;
        if (e.kind == Kind::Enter)
            ++now.depth;
        else if (e.kind == Kind::Leave && inside)
            --now.depth;
        const std::string_view rest = unscoped(content(line));
        const Shape shape = shapeOf(unmarked(rest.substr(0, rest.rfind(kThread))));
        const bool over = !inside && callsWait(rest);
        Known& k = known_[now.key];
        now.coarse.push_back(shape.bare);
        now.fine.push_back(fineOf(k, shape));
        now.deeds.push_back(deedOf(unmarked(rest)));
        const bool whole = k.wrote < kLines;
        const bool isNew = whole ? k.written < kPasses && !k.lines.count(shape.bare) : k.deeds.size() < kShapes && !k.deeds.count(now.deeds.back());
        if (!now.writing && (isNew || now.lines.size() >= (whole ? kRun : kLongRun))) {
            now.writing = true;
            passed.insert(passed.end(), now.lines.begin(), now.lines.end());
            now.lines.clear();
        }
        if (now.writing) {
            if (over)
                leave(passed);
            return false;
        }
        now.lines.push_back(line);
        if (over && counted_.any) {
            passed.insert(passed.end(), now.lines.begin(), now.lines.end());
            remember(now);
            pass_.reset();
        } else if (over) {
            leave(passed);
            counted_.before = false;
        }
        return true;
    }

// LeakD Env Logger
    void leave(std::vector<std::string>& passed) {
        Run now = std::move(*pass_);
        pass_.reset();
        Known& k = known_[now.key];
        if (!now.writing && (k.runs.size() >= kVariants || k.wrote >= kLines || k.runs.count(runHash(now)))) {
            count(k, now, passed);
            counted_.before = true;
            return;
        }
        passed.insert(passed.end(), now.lines.begin(), now.lines.end());
        remember(now);
    }

    bool goesOn(const Event& e, const std::string& line) const {
        switch (e.kind) {
        case Kind::Limit:
        case Kind::End:
        case Kind::Hint:
        case Kind::Use:
        case Kind::Window:
        case Kind::Repeat:
        case Kind::String:
        case Kind::Start: return false;
        case Kind::Enter: return !frameSignal(e.target);
        case Kind::Leave: return pass_->depth > 0;
        default: return pass_->depth > 0 || scopeOf(content(line)) == pass_->scope;
        }
    }

    uint64_t passBegins(const Event& e, const std::string& line) {
        if (e.kind == Kind::Enter || e.kind == Kind::Leave)
            return 0;
        const std::string_view text = content(line);
        const uint32_t scope = scopeOf(text);
        auto thread = started_.find(scope);
        const bool first = scope && thread != started_.end() && thread->second.second;
        if (first)
            thread->second.second = false;
        else if (e.kind != Kind::Return || !waited(unscoped(text)))
            return 0;
        passName_ = thread != started_.end() ? thread->second.first : std::string();
        const uint64_t key = mix(hashOf(passName_), first ? 1 : passName_.empty() ? 3 + uint64_t(scope) : 2) | uint64_t(1) << 63;
        if (known_.count(key))
            return key;
        if (known_.size() >= kCallbacks)
            return 0;
        if (first || !waits_ || lastScope_ != scope)
            return key;
        if (alone_.scope != scope || !alone_.rounds) {
            alone_ = {};
            alone_.scope = scope;
        }
        if (counting_)
            return 0;
        alone_.began = alone_.rounds > kAlone || (alone_.rounds && alone_.size >= kAloneLines);
        ++alone_.rounds;
        return alone_.began ? key : 0;
    }

// by LeakD
    void starts(std::string_view rest) {
        const size_t at = rest.rfind(kThread), open = rest.find('(');
        if (at == std::string_view::npos || open >= at)
            return;
        std::string_view given = rest.substr(open + 1, at - open - 1);
        if (rest.substr(0, open).ends_with("delay"))
            given.remove_prefix(std::min(given.size(), given.find(", ") + 2));
        uint32_t thread = 0;
        for (size_t i = at + kThread.size(); i < rest.size() && digit(rest[i]); ++i)
            thread = thread * 10 + uint32_t(rest[i] - '0');
        if (started_.size() >= kThreads)
            started_.clear();
        started_[thread] = {std::string(given.substr(0, std::min(given.find_first_of(",)"), size_t(60)))), true};
    }

    static std::string note(std::string_view stamp, const Known& k, const char* suffix) {
        return std::string(stamp) + " REPEAT " + (k.callback ? "#" + std::to_string(k.callback) + " " : std::string()) +
               (k.name.empty() ? std::string("a loop that waits") : std::string(text::prefix(k.name, 256))) +
               " ran " + std::to_string(k.hidden) + " more times like its runs above, values aside" + suffix + "\n";
    }

    void count(Known& k, const Run& run, std::vector<std::string>& passed) {
        for (const std::string& line : run.lines)
            if (told_->due(line))
                passed.push_back(line);
        counted_ = {true, false, k.callback, k.name};
        if (run.rest && k.hidden)
            return;
        if (++k.hidden == k.milestone && k.written) {
            passed.push_back(note(run.lines.empty() ? std::string_view() : stampOf(run.lines.back()), k, " so far"));
            k.milestone *= 10;
        }
    }

    void take(const std::string& line, std::vector<std::string>& passed) {
        if (!run_->frame) {
            run_->lines.push_back(line);
            return;
        }
        Known& k = known_[run_->key];
        const Shape shape = shapeOf(unmarked(content(line)));
        const uint64_t coarse = shape.bare;
        run_->coarse.push_back(coarse);
        run_->deeds.push_back(deedOf(unmarked(unscoped(content(line)))));
        run_->fine.push_back(tells(unscoped(content(line))) ? shape.bare : fineOf(k, shape));
        if (run_->writing) {
            passed.push_back(line);
            return;
        }
        run_->lines.push_back(line);
        const bool fresh = k.wrote < kLines ? k.written < kWritten && !k.lines.count(coarse) : k.deeds.size() < kShapes && !k.deeds.count(run_->deeds.back());
        if ((fresh && !alike_.begins() && !alike_.known(run_->signal, uint32_t(run_->key))) || run_->lines.size() >= kRun) {
            run_->writing = true;
            passed.insert(passed.end(), run_->lines.begin(), run_->lines.end());
            run_->lines.clear();
        }
    }

// Discord: prostone_hel - leakd.fr
    static uint64_t fineOf(Known& k, const Shape& shape) {
        if (shape.moved == shape.still && k.moves.size() < kShapes)
            k.moves.insert(shape.still);
        return k.moves.count(shape.moved) ? shape.moved : shape.still;
    }

    static uint64_t runHash(const Run& run) {
        uint64_t h = run.fine.size();
        for (uint64_t line : run.fine)
            h = mix(h, line);
        return h;
    }

    void remember(const Run& run) {
        Known& k = known_[run.key];
        if (k.lines.size() < kShapes)
            k.lines.insert(run.coarse.begin(), run.coarse.end());
        if (k.runs.size() < kShapes)
            k.runs.insert(runHash(run));
        if (k.deeds.size() < kShapes)
            k.deeds.insert(run.deeds.begin(), run.deeds.end());
        ++k.written;
        k.wrote += run.coarse.size();
    }

    void end(std::vector<std::string>& passed) {
        if (!run_->frame && run_->like && run_->plain && alike_.known(run_->signal, uint32_t(run_->key))) {
            Known& k = known_[run_->key];
            k.callback = uint32_t(run_->key);
            k.name = run_->name;
            count(k, *run_, passed);
            run_.reset();
            return;
        }
        if (!run_->frame) {
            if (run_->lines.size() == 2 && run_->plain)
                passed.push_back(atOnce(run_->lines[0]));
            else
                passed.insert(passed.end(), run_->lines.begin(), run_->lines.end());
            run_.reset();
            return;
        }
        Known& k = known_[run_->key];
        if (!run_->writing && (alike_.known(run_->signal, uint32_t(run_->key)) || !(k.wrote < kLines && k.written < kWritten && k.runs.size() < kVariants && !k.runs.count(runHash(*run_))))) {
            count(k, *run_, passed);
            run_.reset();
            return;
        }
        passed.insert(passed.end(), run_->lines.begin(), run_->lines.end());
        remember(*run_);
        run_.reset();
    }

// by LeakD - leakd.fr
    const Told* told_;
    struct Alone {
        uint32_t scope = 0;
        unsigned rounds = 0;
        size_t size = 0;
        bool began = false;
        std::unordered_set<uint64_t> deeds;
    };
    Alone alone_;
    bool counting_ = false;
    Alike alike_;
    std::optional<Run> run_, pass_;
    Counted counted_;
    std::unordered_map<uint64_t, Known> known_;
    std::unordered_map<uint32_t, std::pair<std::string, bool>> started_;
    std::unordered_map<uint32_t, uint64_t> rests_;
    std::unordered_map<uint32_t, unsigned> ran_;
    std::string passName_;
    bool waits_ = false;
    uint32_t lastScope_ = 0;
};

class Repeats {
public:
    explicit Repeats(const Told& told) : told_(&told) {}

    enum class Mode { Exact, Loose, Reads, Numbers, Deeds };
    struct Count {
        size_t period = 0;
        uint64_t rounds = 0;
        Mode mode = Mode::Exact;
        uint64_t serial = 0;
    };
    Count counting() const { return {period_, rounds_, mode_ == Mode::Deeds ? Mode::Reads : mode_, serial_}; }
    const std::vector<std::string>& waiting() const { return held_; }

    void add(const std::string& line, std::string& out) {
        std::string_view key = signature(line);
        if (period_) {
            const uint64_t looked = mode_ == Mode::Exact ? hashOf(key) : mode_ == Mode::Loose ? loose(key, shapeOf(key)) : mode_ == Mode::Reads ? question(key) : mode_ == Mode::Deeds ? deed(key) : said(key) ? 0 : shapeOf(key).bare;
            if (looked == pattern_[held_.size()] || (looked && mode_ == Mode::Deeds && shifted(looked))) {
                said_.push_back(told_->due(line));
                if (said_.back())
                    out += line;
                if (spare_.empty()) {
                    held_.push_back(line);
                } else {
                    held_.push_back(std::move(spare_.back()));
                    spare_.pop_back();
                    held_.back() = line;
                }
                if (held_.size() < period_)
                    return;
                spare_.swap(held_);
                held_.clear();
                said_.clear();
                ++rounds_;
                stamp_ = stampOf(line);
                if (rounds_ == milestone_) {
                    note(out, " so far");
                    milestone_ *= 10;
                }
                return;
            }
            finish(out);
            add(line, out);
            return;
        }
        const Shape shape = shapeOf(key);
        write(line, {hashOf(key), loose(key, shape), said(key) ? 0 : shape.bare, question(key), deed(key)}, callsWait(unscoped(key)), out);
    }

// leakd.fr
    void finish(std::string& out) {
        if (!period_)
            return;
        if (rounds_)
            note(out, "");
        std::vector<std::string> rest;
        rest.swap(held_);
        const std::vector<bool> said = std::exchange(said_, {});
        period_ = 0;
        first_ = now_;
        for (size_t i = 0; i < rest.size(); ++i)
            if (!said[i])
                add(rest[i], out);
    }

private:
    static constexpr size_t kPeriod = 256;
    static constexpr size_t kRounds = 3;
    static constexpr size_t kReadPeriod = 96;
    static constexpr size_t kReadRounds = 8;
    static constexpr size_t kNumberRounds = 100;
    static constexpr size_t kDeedRounds = 16;
    static constexpr size_t kDeedLines = 60;
    static constexpr size_t kDeedAlone = 50, kSaidAlone = 200;

    static std::string_view signature(std::string_view line) {
        std::string_view text = content(line);
        std::string_view rest = unscoped(text);
        if (rest.starts_with("RET task.wait ") || rest.starts_with("RET wait ") ||
            (rest.starts_with("RET game.RunService.") && rest.find(":Wait ") != std::string_view::npos))
            if (size_t arrow = text.find(" -> "); arrow != std::string_view::npos)
                return text.substr(0, arrow);
        if (rest.starts_with("ENTER ") && rest.find(" game.RunService.") != std::string_view::npos)
            if (size_t open = text.find('('); open != std::string_view::npos)
                return text.substr(0, open);
        if (rest.starts_with("CALL ") || rest.starts_with("CONNECT "))
            for (std::string_view made : {" -> thread [#", " -> #"})
                if (size_t arrow = text.rfind(made); arrow != std::string_view::npos && text.find('"', arrow) == std::string_view::npos)
                    return text.substr(0, arrow);
        return text;
    }

    static uint64_t question(std::string_view key) {
        const bool explored = key.ends_with(" [explorer]");
        if (explored)
            key.remove_suffix(11);
        std::string_view rest = unscoped(key);
        const uint64_t scope = hashOf(key.substr(0, key.size() - rest.size()));
        std::string_view name = looked(rest);
        if (rest.starts_with("LEAVE #")) {
            return rest.find(' ', 7) == std::string_view::npos ? mix(hashOf(rest), 1) : 0;
        } else if (rest.starts_with("ENTER #")) {
            const std::string_view run = rest.substr(0, rest.find(' ', 7));
            const std::string_view hooked = rest.substr(run.size(), rest.find('(', run.size()) - run.size());
            name = hooked.ends_with(".__index") ? hooked : hookedQuestion(rest);
            return name.empty() ? 0 : mix(hashOf(run), hashOf(name));
        } else if (rest.starts_with("RUN #")) {
            rest = rest.substr(0, rest.find('('));
            const size_t quoted = rest.ends_with("\"]") ? rest.rfind("[\"") : std::string_view::npos;
            name = rest.substr(quoted != std::string_view::npos ? quoted : rest.rfind('.') + 1);
        } else if (rest.starts_with("DISCONNECT #") || rest == "CALL RBXScriptConnection:Disconnect()") {
            name = rest.substr(0, 10);
        }
        if (name.empty())
            return 0;
        const uint64_t asked = mix(mix(hashOf(name), scope), explored);
        return asked ? asked : 1;
    }

// by Prostone
    static uint64_t deed(std::string_view key) {
        const std::string_view rest = unmarked(unscoped(key));
        if (said(rest) || rest.find(" game.__") != std::string_view::npos)
            return 0;
        const uint64_t did = ofMany(rest) ? deedOf(rest) : shapeOf(rest).bare;
        return mix(hashOf(key.substr(0, key.size() - unscoped(key).size())), did) | 1;
    }
    static bool ofMany(std::string_view rest) { return rest.starts_with("GET ") || rest.starts_with("SET Drawing_") || rest.starts_with("CALL Drawing.new(") || !looked(rest).empty(); }

    static uint64_t loose(std::string_view key, const Shape& shape) {
        const std::string_view rest = unscoped(key), shown = shows(rest);
        if (!shown.empty())
            return mix(hashOf(key.substr(0, key.size() - rest.size())), hashOf(shown));
        return tells(rest) ? shape.bare : shape.still;
    }

    static bool said(std::string_view key) {
        std::string_view rest = unscoped(key);
        return rest.starts_with("PRINT ") || rest.starts_with("WARN ") || rest.starts_with("ERROR ");
    }

    struct Track {
        std::array<uint64_t, kPeriod> hashes{};
        std::array<uint64_t, kPeriod> before{};
        std::array<uint64_t, 2 * kPeriod> last{};
        std::array<uint64_t, kPeriod + 1> until{};
        std::array<uint32_t, kPeriod + 1> streak{};
        std::array<uint16_t, kPeriod> held{};
        std::array<uint64_t, kPeriod + 1> sums{};
        size_t holding = 0;

        void add(uint64_t hash, uint64_t now, uint64_t first, size_t longest) {
            const size_t at = size_t(now % kPeriod);
            holding = 0;
            sums[size_t((now + 1) % sums.size())] = sums[size_t(now % sums.size())] + hash;
            if (!hash) {
                hashes[at] = 0;
                return;
            }
            uint64_t& head = last[size_t(hash % last.size())];
            for (uint64_t line = head; line > first && now + 1 - line <= longest; line = before[size_t((line - 1) % kPeriod)]) {
                if (hashes[size_t((line - 1) % kPeriod)] != hash)
                    continue;
                const size_t p = size_t(now + 1 - line);
                streak[p] = until[p] == now && until[p] > first ? streak[p] + 1 : 1;
                until[p] = now + 1;
                held[holding++] = uint16_t(p);
            }
            hashes[at] = hash;
            before[at] = head;
            head = now + 1;
        }
        template <class Fits>
        size_t period(size_t least, size_t rounds, Fits fits) const {
            for (size_t i = 0; i < holding; ++i)
                if (const size_t p = held[i]; p >= least && streak[p] >= rounds * p && fits(p))
                    return p;
            return 0;
        }
    };
    struct Looks {
        uint64_t exact, loose, numbers, read, deed;
    };

// made by Prostone - leakd.fr
    void write(const std::string& line, const Looks& looks, bool wait, std::string& out) {
        const uint64_t now = now_++;
        exact_.add(looks.exact, now, first_, kPeriod);
        loose_.add(looks.loose, now, first_, kPeriod);
        numbers_.add(looks.numbers, now, first_, kPeriod);
        reads_.add(looks.read, now, first_, kReadPeriod);
        deeds_.add(looks.deed, now, first_, kPeriod);
        many_[size_t(now % kPeriod)] = looks.deed && ofMany(unmarked(unscoped(content(line))));
        if (wait)
            waited_ = now + 1;
        out += line;
        const auto any = [](size_t) { return true; };
        if (const size_t p = exact_.period(1, kRounds - 1, any))
            return count(p, Mode::Exact, exact_);
        if (const size_t p = loose_.period(1, kRounds - 1, [&](size_t p) { return waited_ && now + 1 - waited_ < p; }))
            return count(p, Mode::Loose, loose_);
        if (const size_t p = numbers_.period(2, kNumberRounds - 1, any))
            return count(p, Mode::Numbers, numbers_);
        if (const size_t p = reads_.period(1, kReadRounds - 1, any))
            return count(p, Mode::Reads, reads_);
        const size_t alone = deeds_.holding && deeds_.held[0] == 1 ? deeds_.streak[1] + 1 : 1;
        if (alone >= (said(content(line)) ? kSaidAlone : kDeedAlone))
            return count(1, Mode::Deeds, deeds_);
        if (const size_t p = deeds_.period(4, 1, [&](size_t p) {
                for (size_t i = 0; i < deeds_.holding && deeds_.held[i] < p; ++i)
                    if (deeds_.streak[deeds_.held[i]] >= p)
                        return false;
                return (deeds_.streak[p] >= (std::clamp(kDeedLines / p, kRounds, kDeedRounds) - 1) * p || met_.count(roundOf(deeds_, now, p)));
            }))
            return count(p, Mode::Deeds, deeds_);
    }

    void count(size_t p, Mode mode, const Track& track) {
        period_ = p;
        mode_ = mode;
        pattern_.clear();
        for (size_t i = p; i > 0; --i)
            pattern_.push_back(track.hashes[size_t((now_ - i) % kPeriod)]);
        if (mode == Mode::Deeds && p > 1 && met_.size() < 4096)
            met_.insert(roundOf(track, now_ - 1, p));
        objects_ = false;
        for (size_t i = 1; i <= p; ++i)
            objects_ = objects_ || many_[size_t((now_ - i) % kPeriod)];
        rounds_ = 0;
        milestone_ = 100;
        ++serial_;
    }

// LeakD Env Logger
    void note(std::string& out, const char* suffix) const {
        out += stamp_ + " REPEAT ";
        out += period_ == 1 ? std::string("the last line") : "the last " + std::to_string(period_) + " lines";
        out += ", " + std::to_string(rounds_) + " more times" +
               (mode_ == Mode::Loose || mode_ == Mode::Numbers || (mode_ == Mode::Deeds && !objects_) ? ", values aside" : mode_ == Mode::Reads || mode_ == Mode::Deeds ? ", other objects or values" : "") +
               suffix + "\n";
    }

    bool shifted(uint64_t looked) {
        const size_t p = period_, h = held_.size();
        for (size_t by = 1; by < p; ++by) {
            bool fits = pattern_[(h + by) % p] == looked;
            for (size_t i = 0; fits && i < h; ++i)
                fits = pattern_[(i + by) % p] == pattern_[i];
            if (fits) {
                std::rotate(pattern_.begin(), pattern_.begin() + std::ptrdiff_t(by), pattern_.end());
                return true;
            }
        }
        return false;
    }

    static uint64_t roundOf(const Track& track, uint64_t now, size_t p) {
        return track.sums[size_t((now + 1) % track.sums.size())] - track.sums[size_t((now + 1 - p) % track.sums.size())] + p;
    }

    Track exact_, loose_, numbers_, reads_, deeds_;
    std::unordered_set<uint64_t> met_;
    std::array<bool, kPeriod> many_{};
    bool objects_ = false;
    uint64_t now_ = 0, first_ = 0;
    uint64_t waited_ = 0;
    size_t period_ = 0;
    Mode mode_ = Mode::Exact;
    std::vector<uint64_t> pattern_;
    std::vector<std::string> held_, spare_;
    std::vector<bool> said_;
    const Told* told_;
    uint64_t rounds_ = 0, milestone_ = 0, serial_ = 0;
    std::string stamp_;
};

class Lines {
public:
    explicit Lines(const Told& told) : repeats_(told) {}

// by LeakD
    void add(const std::string& line, std::string& out) {
        static constexpr std::string_view kTween = " -> Tween";
        joined_ = Joined::None;
        std::string_view text = content(line);
        if (!held_.empty()) {
            std::string before = std::exchange(held_, {});
            std::string_view first = content(before);
            const std::string_view scope = first.substr(0, first.size() - unscoped(first).size());
            const bool explored = first.ends_with(" [explorer]");
            if (explored)
                first.remove_suffix(11);
            const bool same = text.starts_with(scope) && text.ends_with(" [explorer]") == explored;
            std::string_view next = text.substr(std::min(text.size(), scope.size()));
            std::string_view read = unscoped(first);
            if (same && read.starts_with("GET ") && next.starts_with("CONNECT ") && next.substr(8).starts_with(read.substr(4)) &&
                next.substr(4 + read.size()).starts_with(":")) {
                joined_ = Joined::BeforeIntoThis;
            } else if (same && first.ends_with(kTween) && (next == "CALL Tween:Play()" || next == "CALL Tween:Play() [explorer]")) {
                std::string both(stampOf(before));
                both += " " + std::string(first.substr(0, first.size() - kTween.size())) + ":Play()" + (explored ? " [explorer]\n" : "\n");
                joined_ = Joined::ThisIntoBefore;
                repeats_.add(both, out);
                return;
            } else {
                repeats_.add(before, out);
            }
        }
        std::string_view rest = unscoped(text);
        if (rest.ends_with(" [explorer]"))
            rest.remove_suffix(11);
        if ((rest.starts_with("GET ") && rest.find(" -> ") == std::string_view::npos) ||
            (rest.starts_with("CALL game.TweenService:Create(") && rest.ends_with(kTween)))
            held_ = line;
        else
            repeats_.add(line, out);
    }

    void finish(std::string& out) {
        joined_ = Joined::None;
        if (!held_.empty())
            repeats_.add(std::exchange(held_, {}), out);
        repeats_.finish(out);
    }

    enum class Joined { None, BeforeIntoThis, ThisIntoBefore };
    Joined joined() const { return joined_; }
    bool holds() const { return !held_.empty(); }
    const Repeats& repeats() const { return repeats_; }

// Discord: prostone_hel - leakd.fr
private:
    Repeats repeats_;
    std::string held_;
    Joined joined_ = Joined::None;
};

}
