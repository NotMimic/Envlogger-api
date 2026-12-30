// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include "core/deeds.h"
#include "core/hooked.h"
#include "core/repeats.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rbx::log::repeats {

class Inner {
public:
    static constexpr size_t kLarge = 40;

    explicit Inner(Told& told) : told_(told) {}

    bool large() const { return made_ >= kLarge; }

    bool hides(const Event& e, const std::string& line, std::vector<Held>& go) {
        const bool own = learn(e);
        if (!large())
            return false;
        const std::string_view rest = unscoped(content(line));
        if (idles(e, rest)) {
            ++idle_;
            if (!entered_.empty())
                entered_.back().own = true;
            return true;
        }
        Scope& scope = scopes_[e.scope];
        if (e.kind == Kind::Return && waited(rest)) {
            if (scope.back)
                go.push_back(std::move(*scope.back));
            scope.back = Held{e, line};
            scope.own = false;
            scope.round = true;
            return true;
        }
        if (e.kind == Kind::Call && callsWait(rest)) {
            const std::optional<Held> back = std::exchange(scope.back, std::nullopt);
            scope.round = false;
            if (back && scope.own)
                return true;
            if (back)
                go.push_back(*back);
            return !back && !entered_.empty() && entered_.back().callback == e.scope && entered_.back().own;
        }
        if (e.kind == Kind::Enter) {
            left_.erase(e.callbackId);
            entered_.push_back({e.callbackId, false, {e, line}});
            return true;
        }
        if (e.kind == Kind::Leave && !entered_.empty() && entered_.back().callback == e.callbackId && !e.failed && e.results.empty()) {
            Entered run = std::move(entered_.back());
            entered_.pop_back();
            const bool windows = run.own || (e.synthetic && !e.game) || handlers_.count(e.callbackId) || run.held.event.target.starts_with("game.UserInputService.");
            if (windows) {
                ++runs_;
                left_[e.callbackId] = std::move(run.held.line);
                return true;
            }
            for (Entered& around : entered_)
                go.push_back(std::move(around.held));
            entered_.clear();
            go.push_back(std::move(run.held));
            return false;
        }
        if (own && gather(e, line)) {
            scope.own = scope.own || scope.back;
            if (!entered_.empty())
                entered_.back().own = true;
            return true;
        }
        if (!scope.round && asksAgain(e, rest)) {
            ++reads_;
            return true;
        }
        std::vector<std::string> built;
        flush(built);
        if (const auto it = left_.find(e.scope); it != left_.end()) {
            if (!it->second.empty() && e.kind != Kind::Leave)
                built.push_back(std::string(stampOf(line)) + it->second.substr(stampOf(it->second).size()));
            left_.erase(it);
        }
        for (std::string& text : built)
            go.push_back({{}, std::move(text), true});
        if (scope.back)
            go.push_back(std::move(*std::exchange(scope.back, std::nullopt)));
        for (Entered& run : entered_)
            go.push_back(std::move(run.held));
        entered_.clear();
        return false;
    }

// by Prostone
    void flush(std::vector<std::string>& out) {
        if (built_ && (!words_.empty() || !roots_.empty())) {
            std::string head = std::string(stamp_) + " UI " + (scope_ ? "#" + std::to_string(scope_) + " " : "") + std::to_string(built_) + (built_ == 1 ? " object built" : " objects built");
            for (size_t i = 0; i < roots_.size() && i < 4; ++i)
                head += (i ? ", " : ", ") + roots_[i];
            if (roots_.empty() && !place_.empty())
                head += " in " + std::string(text::prefix(place_, 160));
            std::string now = head + (words_.empty() ? "" : ": ");
            bool any = false;
            for (const std::string& word : words_) {
                if (any && now.size() + word.size() > 3000) {
                    out.push_back(now + (synthetic_ ? " [explorer]\n" : "\n"));
                    now = std::string(stamp_) + " UI   and ";
                    any = false;
                }
                now += (any ? ", " : "") + word;
                any = true;
            }
            out.push_back(now + (synthetic_ ? " [explorer]\n" : "\n"));
        }
        built_ = 0;
        words_.clear();
        roots_.clear();
        fresh_.clear();
        place_.clear();
    }

    void report(std::string_view stamp, std::vector<std::string>& out) {
        flush(out);
        for (auto& [id, scope] : scopes_)
            scope.back.reset();
        for (Entered& run : entered_)
            out.push_back(std::move(run.held.line));
        entered_.clear();
        const std::pair<size_t, const char*> counts[] = {{writes_, "writes"}, {reads_, "reads"}, {tweens_, "tweens"}, {connections_, "connections"}, {runs_, "handler runs"}, {idle_, "steps of the explorer"}};
        std::string text;
        for (const auto& [n, what] : counts)
            if (n)
                text += (text.empty() ? "" : ", ") + std::to_string(n) + " " + what;
        if (!text.empty())
            out.push_back(std::string(stamp) + " REPEAT the windows' own work is only in the JSON Lines: " + text + "\n");
        writes_ = reads_ = tweens_ = connections_ = runs_ = idle_ = 0;
    }

private:
    static bool ui(const Value& v) {
        if (v.type != Value::Type::Instance)
            return false;
        const api::Class* cls = api::findClass(v.str);
        return cls && (cls->isA("GuiBase") || cls->isA("UIBase"));
    }
    static bool layer(const Value& v) {
        const api::Class* cls = api::findClass(v.str);
        return cls && cls->isA("LayerCollector");
    }
    static bool text(std::string_view member) { return member == "Text" || member == "PlaceholderText" || member == "Title" || member == "ContentText"; }
    static constexpr size_t kKnown = 200'000;

// made by Prostone - leakd.fr
    bool learn(const Event& e) {
        const bool on = ui(e.receiver);
        switch (e.kind) {
        case Kind::Get:
            if (on && !e.results.empty() && e.results[0].type == Value::Type::Signal && signals_.size() < kKnown)
                signals_.insert(hashOf(e.results[0].text));
            return on || e.receiver.str == "InputObject" || e.receiver.str == "PlayerMouse" || e.receiver.str == "Mouse";
        case Kind::Set:
            if (e.failed)
                return on && large() && ++refused_[shapeOf(e.message).bare] > 3;
            return on && !(layer(e.receiver) && (e.member == "Enabled" || e.member == "Parent"));
        case Kind::Call: {
            if (e.failed)
                return false;
            const bool one = e.results.size() == 1;
            if (one && ui(e.results[0]) && (e.target == "Instance.new" || e.member == "Clone")) {
                ++made_;
                return true;
            }
            if (e.member == "Create" && e.receiver.str == "TweenService" && !e.args.empty() && ui(e.args[0])) {
                if (one && tweening_.size() < kKnown)
                    tweening_.insert(e.results[0].id);
                return true;
            }
            if (e.receiver.str == "Tween")
                return tweening_.count(e.receiver.id) != 0;
            if (on && one && e.results[0].type == Value::Type::Signal && signals_.size() < kKnown)
                signals_.insert(hashOf(e.results[0].text));
            if (on)
                return !(layer(e.receiver) && (e.member == "Destroy" || e.member == "Remove"));
            return e.receiver.str == "GetTextBoundsParams" || e.member == "GetTextSize" || e.member == "GetTextBoundsAsync" ||
                   (one && e.results[0].str == "GetTextBoundsParams") || e.target == "RBXScriptConnection:Disconnect";
        }
        case Kind::Connect:
            if (signals_.count(hashOf(e.receiver.text))) {
                if (handlers_.size() < kKnown)
                    handlers_.insert(e.callbackId);
                return true;
            }
            if (large() && ++alike_[hashOf(e.target)] > 3) {
                handlers_.insert(e.callbackId);
                return true;
            }
            return false;
        case Kind::Disconnect: return handlers_.count(e.callbackId) != 0;
        default: return false;
        }
    }

// LeakD Env Logger
    bool gather(const Event& e, const std::string& line) {
        switch (e.kind) {
        case Kind::Set:
            ++writes_;
            if (e.failed)
                return true;
            if (text(e.member) && !fresh_.count(e.receiver.id)) {
                if (told_.due(line) && said_.insert(hashOf(unscoped(content(line)))).second)
                    return --writes_, false;
            } else if (text(e.member) && !e.args.empty() && said_.size() < kKnown && said_.insert(hashOf(e.args[0].text)).second) {
                open(e, line);
                std::string word = std::string(unscoped(content(line)));
                word.erase(0, word.find(" = ") + 3);
                if (word.ends_with(" [explorer]"))
                    word.resize(word.size() - 11);
                if (word != "\"\"")
                    words_.push_back(std::move(word));
                told_.done(line);
            } else if (e.member == "Parent" && place_.empty() && fresh_.count(e.receiver.id) && !e.args.empty() && !fresh_.count(e.args[0].id)) {
                place_ = e.args[0].text;
            } else if (e.member == "Name" && layer(e.receiver) && !e.args.empty()) {
                for (std::string& root : roots_)
                    if (root == e.receiver.str)
                        root += " " + e.args[0].text;
            }
            return true;
        case Kind::Get: return ++reads_, true;
        case Kind::Call:
            if (e.results.size() == 1 && ui(e.results[0]) && (e.target == "Instance.new" || e.member == "Clone")) {
                open(e, line);
                ++built_;
                fresh_.insert(e.results[0].id);
                if (layer(e.results[0]))
                    roots_.push_back(e.results[0].str);
                if (place_.empty() && e.args.size() > 1 && e.args[1].type == Value::Type::Instance && !fresh_.count(e.args[1].id))
                    place_ = e.args[1].text;
            } else {
                ++(e.member == "Create" || e.member.starts_with("Tween") || e.receiver.str == "Tween" ? tweens_ : reads_);
            }
            return true;
        default: return ++connections_, true;
        }
    }

    void open(const Event& e, const std::string& line) {
        if (built_ || !words_.empty())
            return;
        stamp_ = stampOf(line);
        scope_ = e.scope;
        synthetic_ = e.synthetic;
    }

// by LeakD
    bool asksAgain(const Event& e, std::string_view rest) {
        const bool polls = e.kind == Kind::Call && (e.member == "IsKeyDown" || e.member == "IsMouseButtonPressed" || e.member == "GetFocusedTextBox" || e.member == "GetMouseLocation" ||
                                                       e.member == "GetKeysPressed" || e.member == "GetMouseButtonsPressed" || e.member == "GetGuiInset");
        if (e.failed || (e.kind != Kind::Get && !polls && !(e.kind == Kind::Call && (onlyLooks(e.member) || onlyAsks(e.target)))))
            return false;
        if (rest.ends_with(" [explorer]"))
            rest.remove_suffix(11);
        if (polls)
            rest = rest.substr(0, rest.rfind(" -> "));
        return asked_.size() < kKnown && !asked_.insert(hashOf(rest)).second;
    }

    struct Scope {
        std::optional<Held> back;
        bool own = false;
        bool round = false;
    };
    struct Entered {
        uint32_t callback;
        bool own;
        Held held;
    };

    Told& told_;
    size_t made_ = 0;
    std::unordered_set<uint64_t> signals_, tweening_, asked_, fresh_, said_;
    std::unordered_set<uint32_t> handlers_;
    std::unordered_map<uint64_t, unsigned> alike_;
    std::map<uint32_t, Scope> scopes_;
    std::vector<Entered> entered_;
    std::unordered_map<uint32_t, std::string> left_;
    std::unordered_map<uint64_t, unsigned> refused_;
    size_t built_ = 0;
    std::vector<std::string> words_, roots_;
    std::string stamp_, place_;
    uint32_t scope_ = 0;
    bool synthetic_ = false;
    size_t writes_ = 0, reads_ = 0, tweens_ = 0, connections_ = 0, runs_ = 0, idle_ = 0;
};

}
