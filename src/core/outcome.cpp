// LeakD Env Logger - by Prostone - leakd.fr
#include "core/outcome.h"

#include "core/keywords.h"
#include "core/text.h"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace rbx::log {
namespace {

constexpr double kQuietSeconds = 0.5;
constexpr size_t kWentOn = 40;
constexpr size_t kWentOnPrinting = 12;

std::string shown(std::string_view text, size_t limit = 160) {
    std::string out = "\"";
    for (char c : text::prefix(text, limit))
        out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
    return out + (text.size() > limit ? "...\"" : "\"");
}

const Value* field(const Value& table, std::string_view name) {
    for (const auto& [key, value] : table.entries.list())
        if (key.type == Value::Type::String && key.str == name)
            return &value;
    return nullptr;
}

const std::string* textOf(const Value& v) { return v.type == Value::Type::String ? &v.str : nullptr; }

std::string saidBy(const Event& e) {
    if (e.member == "Kick")
        return !e.args.empty() && textOf(e.args[0]) ? e.args[0].str : std::string();
    if (e.member != "SetCore" || e.args.size() < 2 || !textOf(e.args[0]) || e.args[0].str != "SendNotification")
        return {};
    std::string out;
    for (std::string_view name : {"Title", "Text"})
        if (const Value* part = field(e.args[1], name); part && textOf(*part))
            out += (out.empty() ? "" : ": ") + part->str;
    return out;
}

std::string hostOf(std::string_view url) {
    if (size_t scheme = url.find("://"); scheme != std::string_view::npos)
        url.remove_prefix(scheme + 3);
    return std::string(url.substr(0, url.find_first_of("/?#:")));
}

// by LeakD - leakd.fr
std::string withoutQuery(const std::string& url) {
    size_t query = url.find('?');
    return query == std::string::npos ? url.substr(0, 512) : url.substr(0, std::min<size_t>(query, 512)) + "?...";
}

}

void Outcome::act(const Event& e) {
    Action& a = last_[actions_++ % kRemembered];
    a.kind = e.kind;
    a.time = e.time;
    a.target = e.kind == Kind::Set ? "set " : e.kind == Kind::Get ? "read " : "";
    if (e.kind == Kind::Http && !e.args.empty())
        a.target += "request " + withoutQuery(e.args[0].str);
    else if (e.kind == Kind::Load)
        a.target += "loadstring";
    else
        a.target += text::prefix(e.target, 200);
}

std::string Outcome::lastActions() const {
    std::string out;
    std::string_view before;
    for (size_t i = actions_ > kRemembered ? actions_ - kRemembered : 0; i < actions_; ++i) {
        const Action& a = last_[i % kRemembered];
        if (a.target == before)
            continue;
        out += (out.empty() ? "" : ", ") + a.target;
        before = a.target;
    }
    return out;
}

std::string Outcome::stuck() const {
    const double quiet = std::chrono::duration<double>(std::chrono::steady_clock::now() - lastAt_).count();
    if (quiet < kQuietSeconds)
        return {};
    char seconds[32];
    std::snprintf(seconds, sizeof seconds, "%.1f", quiet);
    std::string out = std::string("the script did nothing that can be logged for the last ") + seconds + " s: a loop that never waits";
    const std::string before = lastActions();
    out += !before.empty() ? ". The last things it did before: " + before : printed_ ? ". It had only printed before" : ". It had done nothing before";
    return out + ". Protected scripts stop this way when a check of theirs fails, and long decoding looks the same: --timeout gives it "
                 "more time, --hookop=builtin shows what it asked just before";
}

// leakd.fr
std::string Outcome::gaveUp(const std::string& text, const char* how) const {
    const std::string before = lastActions();
    return "the script refused to go on (" + std::string(how) + " " + shown(text) + "). " +
           (before.empty() ? std::string("It had done nothing before") : "The last things it did before: " + before) +
           ". --hookop=builtin shows the built-in functions it asked, and what they answered";
}

std::string Outcome::decision(const Use& use) {
    if (!use.request.url.empty())
        return "after asking " + withoutQuery(use.request.url) + " (" + use.request.method + ", " + use.request.answer + ")";
    if (!use.file.empty())
        return "after reading the file " + shown(use.file, 100) + ", with no request";
    return "without asking any server: the script itself decides";
}

Outcome::Use& Outcome::useOf(uint32_t scope) {
    auto own = scope ? uses_.find(scope) : uses_.end();
    return own != uses_.end() ? own->second : uses_[lastUse_];
}

const Outcome::Use* Outcome::checked() const {
    const Use* found = nullptr;
    for (const auto& [scope, use] : uses_)
        if (!use.control.empty() && (!found || !use.request.url.empty() || (scope == lastUse_ && found->request.url.empty())))
            found = &use;
    return found;
}

std::string Outcome::keyCheck() const {
    if ((box_.empty() && refusal_.text.empty()) || done_ > kWentOn)
        return {};
    if (refusal_.text.empty() && (opened_ || ((closed_ || box_ == "the console") && typedAs_ == kTypedByUser)))
        return {};
    std::string out = "this script asks for a key and did not go past it: ";
    if (!refusal_.text.empty()) {
        out += refusal_.how + " " + shown(refusal_.text) + " " + refusal_.decided;
        if (!refusal_.control.empty())
            out += " (when " + refusal_.control + " was used)";
    } else if (const Use* use = checked()) {
        out += "using " + use->control + " led nowhere, " + decision(*use);
    } else {
        out += "it waits for one in " + box_;
    }
    if (typedAs_ == kTypedPlaceholder)
        out += ". No key was given: " + shown(typedText_, 60) + " was typed in " + box_;
    else if (typedAs_ == kLeftEmpty)
        out += ". No key was given, and " + box_ + " was left empty because a real host may be asked";
    else if (typedAs_ == kTypedByUser)
        out += ". The text given with --type was typed in " + box_;
    if (typedAs_ != kTypedByUser)
        out += ". If you have a key, give it with --type KEY, or with --global NAME=KEY when the script takes it from a variable (script_key)";
    for (const auto& [_, use] : uses_)
        if (use.request.answer.find("simulated") != std::string::npos)
            return out + ". Only the real server can tell whether a key is good: --allow-host " + hostOf(use.request.url) + " lets the script ask it";
    return out;
}

// by Prostone
void Outcome::note(const Event& e, std::vector<std::string>& hints) {
    if (e.kind == Kind::End) {
        std::string said = keyCheck();
        if (!kicked_.empty() && said.find(kicked_) == std::string::npos)
            hints.push_back("the script kicked the player: " + kicked_);
        if (!before_.empty())
            hints.push_back("the last things it did before the endless loop: " + before_ + ". Protected scripts stop this way when a check of theirs fails: --hookop=builtin shows what it asked just before");
        if (!said.empty())
            hints.push_back(std::move(said));
        return;
    }
    if (e.kind == Kind::Limit) {
        if (e.message.starts_with("time limit reached") || e.message.starts_with("real time limit reached"))
            if (std::string said = stuck(); !said.empty())
                hints.push_back(std::move(said));
        return;
    }
    if (e.kind == Kind::Hint) {
        if (e.member == kEndlessLoop && !e.synthetic && before_.empty() && e.message.starts_with(kEndlessLoop))
            before_ = lastActions();
        if (e.member == kTypedIn && box_.empty()) {
            box_ = e.receiver.text;
            typedAs_ = e.target;
            typedText_ = e.results.empty() ? std::string() : e.results[0].str;
        }
        return;
    }
    if (e.game)
        return;
    lastAt_ = std::chrono::steady_clock::now();
    printed_ = printed_ || e.kind == Kind::Output;
    if (e.kind == Kind::Enter) {
        if (e.synthetic && !box_.empty()) {
            opened_ = opened_ || (known_ && e.callbackId > known_);
            lastUse_ = e.callbackId;
            if (uses_.size() < 1000)
                uses_[lastUse_].control = std::string(text::prefix(e.target, 200));
            if (done_ <= kWentOn) {
                done_ = 0;
                doing_.clear();
            }
        }
        return;
    }
    if (e.kind == Kind::Leave || e.kind == Kind::Return || e.kind == Kind::String || e.kind == Kind::Start || e.kind == Kind::Disconnect)
        return;

// made by Prostone - leakd.fr
    std::string said;
    const char* how = "it showed";
    if (e.kind == Kind::Error) {
        said = e.message;
        how = "it raised";
    } else if (e.kind == Kind::Output) {
        said = e.message;
        how = "it printed";
    } else if (e.kind == Kind::Call) {
        said = saidBy(e);
        if (e.member == "Kick" && e.target.starts_with("game.Players.LocalPlayer")) {
            how = "it kicked the player with";
            if (!e.synthetic && !e.failed && kicked_.empty())
                kicked_ = said.empty() ? "without a word" : shown(said, 300);
        }
    } else if (e.kind == Kind::Set && lastUse_ && !e.args.empty() && (e.member == "Text" || e.member == "PlaceholderText") && textOf(e.args[0])) {
        said = e.args[0].str;
    }
    if (!refusal_.text.empty() && !lastUse_ && refusal_.how == "it printed" && said != refusal_.text) {
        since_.insert(std::string(text::prefix(e.kind == Kind::Output ? e.message : e.target, 100)));
        if (since_.size() > kWentOnPrinting) {
            refusal_ = {};
            since_.clear();
        }
    }
    if (!said.empty()) {
        if (keywords::refuses(said) && (lastUse_ || keywords::aboutKey(said))) {
            if (refusal_.text.empty()) {
                const Use& use = useOf(e.scope);
                refusal_ = {said, how, decision(use), use.control};
            }
        } else if (!toldGaveUp_ && (e.kind == Kind::Error || e.member == "Kick") && keywords::aboutTampering(said)) {
            toldGaveUp_ = true;
            hints.push_back(gaveUp(said, e.kind == Kind::Error ? "error" : "Kick"));
        }
    }

    if (e.kind == Kind::Http && !e.args.empty()) {
        Request& request = useOf(e.scope).request;
        request.url = e.args[0].str;
        request.method = e.message.substr(0, e.message.find(':'));
        const Value* status = e.results.empty() ? nullptr : field(e.results[0], "StatusCode");
        const Value* body = e.results.empty() ? nullptr : field(e.results[0], "Body");
        const bool simulated = e.results.size() > 1 && e.results[1].str == "simulated";
        request.answer = e.failed    ? "which failed"
                          : simulated ? "simulated: answered with nothing"
                          : "answered " + (status ? std::to_string(int(status->number)) : std::string("?")) +
                                (body && !body->str.empty() ? " " + shown(body->str, 60) : ", nothing");
    } else if (e.kind == Kind::Call && (e.target == "readfile" || e.target == "isfile") && !e.args.empty() && textOf(e.args[0])) {
        useOf(e.scope).file = e.args[0].str;
    }
    if (e.kind == Kind::Connect && !lastUse_)
        known_ = std::max(known_, e.callbackId);
    if (e.member == "Destroy" && !e.receiver.text.empty() && box_.starts_with(e.receiver.text))
        closed_ = true;
    if (lastUse_) {
        if (e.kind == Kind::Load && !e.failed)
            done_ += kWentOn + 1;
        else if (e.target == "Instance.new")
            ++done_;
        else if ((e.kind == Kind::Call || e.kind == Kind::Set || e.kind == Kind::Connect || e.kind == Kind::Hook) && done_ <= kWentOn &&
                 doing_.insert(std::string(text::prefix(e.target, 200))).second)
            ++done_;
    }
    if (e.kind != Kind::Error && e.kind != Kind::Output && e.kind != Kind::Unimplemented)
        act(e);
}

// LeakD Env Logger
}
