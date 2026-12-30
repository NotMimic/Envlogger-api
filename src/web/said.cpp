// LeakD Env Logger - by Prostone - leakd.fr
#include "web/said.h"

#include "web/record.h"

#include "core/json.h"
#include "core/keywords.h"
#include "core/text.h"

#include <algorithm>
#include <optional>

namespace web {
namespace {

using rbx::keywords::containsAny;
using rbx::log::Event;
using rbx::log::Value;

constexpr size_t kKept = 24;
constexpr size_t kWentOn = 40;
constexpr size_t kShown = 240;
constexpr size_t kLabels = 50'000;
constexpr size_t kLooked = 100'000;

std::string_view after(std::string_view text, std::string_view kind) {
    const size_t at = text.find(kind);
    return at == std::string_view::npos ? std::string_view() : text.substr(at + kind.size());
}

std::string oneLine(std::string_view text) {
    std::string out;
    for (char c : rbx::text::prefix(text, kShown)) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + (text.size() > kShown ? "..." : "");
}

bool hasWords(std::string_view text) {
    size_t letters = 0;
    for (char c : text) letters += rbx::keywords::letter(c) || static_cast<unsigned char>(c) >= 0x80;
    return letters >= 3;
}

// LeakD Env Logger
int weigh(std::string_view text, bool& asks) {
    std::string low = rbx::keywords::lowered(text);
    for (std::string_view fine : {"no error", "without error", "0 error", "no issue"})
        for (size_t at; (at = low.find(fine)) != std::string::npos;) low.erase(at, fine.size());
    asks = false;
    if (rbx::keywords::refuses(text) && rbx::keywords::aboutKey(text)) {
        asks = !containsAny(low, {"invalid", "incorrect", "wrong", "expired", "not valid", "isn't valid", "blacklist", "unauthori", "denied",
                                     "no key", "missing", "bad key", "revoked", "mismatch", "not found", "rejected", "failed"});
        return asks ? 3 : 5;
    }
    if (containsAny(low, {"banned", "blacklisted", "expired", "not whitelisted", "hwid", "unauthori", "not authori", "revoked"})) return 5;
    if (rbx::keywords::aboutTampering(text) ||
        containsAny(low, {"not supported", "unsupported", "isn't supported", "outdated", "out of date", "update required", "wrong game",
                             "wrong place", "different game", "only works", "maintenance", "discontinued", "patched", "too many requests", "rate limit"}))
        return 4;
    if (containsAny(low, {"error", "failed", "cannot", "can't", "could not", "couldn't", "unable to", "crashed", "timed out", "invalid",
                             "incorrect", "denied", "rejected", "not found"}))
        return 3;
    if (containsAny(low, {"stopped", "aborted", "cancelled", "canceled", "nothing was", "terminated", "shutting down", "shut down", "goodbye"})) return 1;
    return 0;
}

bool alike(std::string_view a, std::string_view b) {
    auto words = [](std::string_view text) {
        std::unordered_set<std::string> out;
        std::string word;
        for (char c : rbx::keywords::lowered(text) + " ") {
            if (rbx::keywords::letter(c) || static_cast<unsigned char>(c) >= 0x80) word += c;
            else if (word.size() > 1) out.insert(std::exchange(word, {}));
            else word.clear();
        }
        return out;
    };
    const auto left = words(a), right = words(b);
    size_t both = 0;
    for (const std::string& word : left) both += right.count(word);
    return both * 5 >= std::min(left.size(), right.size()) * 3;
}

std::string bytes(const rbx::json::Value& object, const char* name) {
    const rbx::json::Value* v = object.find(name);
    return v && v->type == rbx::json::Value::Type::String ? v->string : std::string();
}

Value valueOf(const rbx::json::Value& json, int depth) {
    Value out;
    const std::string type = bytes(json, "ty");
    out.type = type == "string"     ? Value::Type::String
               : type == "number"   ? Value::Type::Number
               : type == "table"    ? Value::Type::Table
               : type == "Instance" ? Value::Type::Instance
                                    : Value::Type::Nil;
    out.str = bytes(json, "s");
    out.text = bytes(json, "text");
    out.number = json.getNumber("n");
    if (const rbx::json::Value* entries = json.find("e"); entries && depth < 2)
        for (const rbx::json::Value& pair : entries->array)
            if (pair.array.size() == 2) out.entries.emplace_back(valueOf(pair.array[0], depth + 1), valueOf(pair.array[1], depth + 1));
    return out;
}

// by LeakD
std::optional<Event> eventOf(Kind kind, std::string_view record) {
    using K = rbx::log::Kind;
    std::optional<rbx::json::Value> json = rbx::json::parse(std::string(record));
    if (!json) return std::nullopt;
    Event e;
    e.kind = kind == kSet ? K::Set : kind == kHttp ? K::Http : kind == kLoad ? K::Load : kind == kHint ? K::Hint : kind == kEnter ? K::Enter
             : kind == kConnect ? K::Connect : kind == kHook ? K::Hook : kind == kError ? K::Error : K::Call;
    e.time = json->getNumber("t");
    e.scope = uint32_t(json->getNumber("scope"));
    e.callbackId = uint32_t(json->getNumber("cb"));
    e.target = bytes(*json, "target");
    e.member = bytes(*json, "member");
    e.message = bytes(*json, "msg");
    e.failed = json->getBool("failed");
    e.synthetic = json->getBool("synth");
    e.game = json->getBool("game");
    if (const rbx::json::Value* receiver = json->find("recv")) e.receiver = valueOf(*receiver, 0);
    if (const rbx::json::Value* args = json->find("args"))
        for (const rbx::json::Value& arg : args->array) e.args.push_back(valueOf(arg, 0));
    if (const rbx::json::Value* results = json->find("results"))
        for (const rbx::json::Value& result : results->array) e.results.push_back(valueOf(result, 0));
    return e;
}

const std::string* field(const Value& table, std::string_view name) {
    for (const auto& [key, value] : table.entries)
        if (key.type == Value::Type::String && key.str == name && value.type == Value::Type::String) return &value.str;
    return nullptr;
}

}

void Said::keep(Words words) {
    if (!words.weight || words.text.empty()) return;
    if (!last_.empty() && last_.back().text == words.text && last_.back().how == words.how) return;
    if (last_.size() >= kKept) last_.erase(last_.begin());
    last_.push_back(std::move(words));
}

void Said::add(uint32_t n, uint32_t ms, Kind kind, std::string_view text, std::string_view record) {
    std::vector<std::string> hints;
    Words words;
    words.line = n;
    words.at = ms;
    words.explorer = text.ends_with(" [explorer]");

// Discord: prostone_hel - leakd.fr
    switch (kind) {
    case kPrint:
    case kWarn:
    case kError: {
        std::string_view said = after(text, kind == kPrint ? " PRINT " : kind == kWarn ? " WARN " : " ERROR ");
        if (words.explorer) said.remove_suffix(11);
        words.weight = weigh(said, words.asks);
        if (!words.weight && kind == kError) words.weight = 3;
        if (!words.weight || !hasWords(said)) return;
        words.how = kind == kPrint ? "print" : kind == kWarn ? "warning" : "error";
        words.text = oneLine(said);
        Event e;
        e.kind = kind == kError ? rbx::log::Kind::Error : rbx::log::Kind::Output;
        e.message = std::string(said);
        e.time = ms / 1000.0;
        members(record, [&](std::string_view name, std::string_view value) {
            if (name == "scope") e.scope = uint32_t(wholeNumber(value));
            else if (name == "game") e.game = true;
        });
        outcome_.note(e, hints);
        return keep(std::move(words));
    }
    case kHint: {
        const std::string_view said = after(text, " HINT ");
        for (std::string_view start : {"this script asks for a key", "the script refused to go on", "the script kicked the player", "the script did nothing that can be logged"})
            if (said.starts_with(start)) {
                note_ = std::string(said);
                noteLine_ = n;
            }
        break;
    }
    case kEnd: ended_ = true; return;
    case kSet: {
        std::string_view member, args, receiver;
        members(record, [&](std::string_view name, std::string_view value) {
            if (name == "member") member = value;
            else if (name == "args") args = value;
            else if (name == "recv") receiver = value;
            else if (name == "synth") words.explorer = true;
        });
        if (member != "\"Text\"" && member != "\"PlaceholderText\"") {
            if (!used_) return;
            break;
        }
        std::string_view written;
        members(firstElement(args), [&](std::string_view name, std::string_view value) {
            if (name == "s") written = value;
        });
        uint64_t label = 0;
        members(receiver, [&](std::string_view name, std::string_view value) {
            if (name == "id") label = wholeNumber(value);
        });
        if (written.size() < 5 || !hasWords(written)) return;
        std::optional<rbx::json::Value> plain = rbx::json::parse(std::string(written));
        if (!plain) return;
        const std::string& said = plain->string;
        if (labels_.size() >= kLabels) labels_.clear();
        const bool changed = !labels_.try_emplace(label, true).second;
        words.weight = weigh(said, words.asks);
        if (!changed && (words.weight < 5 || said.find(' ') == std::string::npos) && !words.asks) words.weight = 0;
        if (!words.weight) {
            if (!used_ || !rbx::keywords::refuses(said)) return;
            break;
        }
        words.how = "window";
        words.text = oneLine(said);
        keep(std::move(words));
        break;
    }
    case kCall:
        if (!used_ && text.find("SetCore(") == std::string_view::npos && text.find(":Kick(") == std::string_view::npos &&
            text.find("readfile(") == std::string_view::npos && text.find("isfile(") == std::string_view::npos && text.find(":Destroy(") == std::string_view::npos)
            return;
        break;
    case kEnter:
        if (record.find("\"synth\":true") == std::string_view::npos) return;
        used_ = true;
        break;
    case kHttp:
    case kLoad: break;
    case kConnect:
    case kHook:
        if (kind == kConnect && !used_) {
            Event e;
            e.kind = rbx::log::Kind::Connect;
            members(record, [&](std::string_view name, std::string_view value) {
                if (name == "cb") e.callbackId = uint32_t(wholeNumber(value));
            });
            return outcome_.note(e, hints);
        }
        if (!used_) return;
        break;
    default: return;
    }

// by LeakD - leakd.fr
    if (++looked_ > kLooked) return;
    std::optional<Event> e = eventOf(kind, record);
    if (!e) return;
    outcome_.note(*e, hints);
    if (kind != kCall) return;
    std::string said;
    if (e->member == "Kick" && !e->args.empty()) {
        said = e->args[0].str;
        words.how = "kick";
    } else if (e->member == "SetCore" && e->args.size() > 1 && e->args[0].str == "SendNotification") {
        words.how = "notice";
        for (std::string_view name : {"Title", "Text"})
            if (const std::string* part = field(e->args[1], name)) said += (said.empty() ? "" : ": ") + *part;
    }
    if (said.empty()) return;
    words.explorer = words.explorer || e->synthetic;
    words.weight = std::max(weigh(said, words.asks), e->member == "Kick" ? 4 : 0);
    words.text = oneLine(said);
    keep(std::move(words));
}

std::vector<Said::Words> Said::words(const Folds& folds) const {
    auto spoken = [](const Words& w) { return std::string_view(w.how) == "print" || std::string_view(w.how) == "warning" || std::string_view(w.how) == "error"; };
    std::vector<const Words*> recent;
    for (const Words& w : last_)
        if (folds.newsAfter(w.line) <= kWentOn) recent.push_back(&w);
    if (recent.empty()) return {};
    const Words* best = *std::min_element(recent.begin(), recent.end(), [&](const Words* a, const Words* b) {
        if (a->weight != b->weight) return a->weight > b->weight;
        const bool left = spoken(*a) || std::string_view(a->how) == "notice", right = spoken(*b) || std::string_view(b->how) == "notice";
        return left != right ? right : a->line < b->line;
    });
    std::vector<Words> out{*best};
    for (auto it = recent.rbegin(); it != recent.rend(); ++it)
        if (*it != best && spoken(**it) != spoken(*best) && !alike((*it)->text, best->text)) {
            out.push_back(**it);
            break;
        }
    return out;
}

std::string Said::note() const {
    if (!note_.empty() || ended_) return note_;
    rbx::log::Outcome outcome = outcome_;
    std::vector<std::string> hints;
    Event end;
    end.kind = rbx::log::Kind::End;
    outcome.note(end, hints);
    return hints.empty() ? std::string() : hints.front();
}

// leakd.fr
}
