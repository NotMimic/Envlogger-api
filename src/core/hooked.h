// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/repeats.h"

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rbx::log::repeats {

struct Held {
    Event event;
    std::string line;
    bool raw = false;
};

class Hooked {
public:
    static constexpr unsigned kShown = 3;

    bool holds(const Event& e, const std::string& line, std::vector<Held>& go) {
        if (stack_.empty() && !begins(e))
            return false;
        const std::string_view rest = unscoped(content(line));
        if (!stack_.empty() && stack_.back().left) {
            Run& run = stack_.back();
            if (rest != run.passed) {
                flush(go);
                return holds(e, line, go);
            }
            Known& known = known_[run.hook];
            if (known.shown < kShown) {
                ++known.shown;
                flush(go);
                return false;
            }
            ++known.times;
            ++known.methods[run.method];
            if (gone_)
                for (Held& held : run.lines)
                    gone_->push_back(std::move(held.line));
            stack_.pop_back();
            return !stack_.empty() && passes(e, line, rest, go);
        }
        if (begins(e)) {
            if (stack_.size() >= 16)
                flush(go);
            Run& run = stack_.emplace_back();
            run.hook = e.callbackId;
            run.method = e.message;
            Known& known = known_[run.hook];
            if (known.name.empty())
                known.name = e.target;
            run.lines.push_back({e, line});
            return true;
        }
        Run& run = stack_.back();
        if (rest.starts_with("CALL getnamecallmethod(") || rest.starts_with("CALL checkcaller(")) {
            run.lines.push_back({e, line});
            return true;
        }
        if (e.kind == Kind::Leave && e.callbackId == run.hook && !e.failed && !run.passed.empty()) {
            run.lines.push_back({e, line});
            return run.left = true;
        }
        return passes(e, line, rest, go);
    }

// LeakD Env Logger
    void flush(std::vector<Held>& go) {
        for (Run& run : stack_)
            for (Held& held : run.lines)
                go.push_back(std::move(held));
        stack_.clear();
    }

    void tell(std::vector<std::string>* gone) { gone_ = gone; }

    void report(std::string_view stamp, std::vector<std::string>& out) {
        for (auto& [id, known] : known_) {
            if (!known.times)
                continue;
            std::vector<std::pair<uint64_t, std::string_view>> most;
            for (const auto& [method, n] : known.methods)
                if (!method.empty())
                    most.emplace_back(n, method);
            std::stable_sort(most.begin(), most.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            std::string text = std::string(stamp) + " REPEAT hook #" + std::to_string(id) + " " + known.name + " let " + std::to_string(known.times) + " more calls go on as they were";
            for (size_t i = 0; i < most.size() && i < kListed; ++i)
                text += (i ? ", " : ": ") + std::string(most[i].second) + " " + std::to_string(most[i].first);
            if (most.size() > kListed)
                text += ", and " + std::to_string(most.size() - kListed) + " other methods";
            out.push_back(text + "\n");
            known.times = 0;
            known.methods.clear();
        }
    }

private:
    static constexpr size_t kListed = 12;
    struct Run {
        uint32_t hook = 0;
        std::string method;
        std::vector<Held> lines;
        std::string passed;
        bool left = false;
    };
    struct Known {
        std::string name;
        unsigned shown = 0;
        uint64_t times = 0;
        std::map<std::string, uint64_t> methods;
    };

// by LeakD
    static bool begins(const Event& e) {
        return e.kind == Kind::Enter && !e.game && (e.target.ends_with(".__namecall") || e.target.ends_with(".__index") || e.target.ends_with(".__newindex"));
    }

    bool passes(const Event& e, const std::string& line, std::string_view rest, std::vector<Held>& go) {
        Run& run = stack_.back();
        if (run.passed.empty() && (e.kind == Kind::Call || e.kind == Kind::Get || e.kind == Kind::Set)) {
            run.passed = rest;
            run.lines.push_back({e, line});
            return true;
        }
        flush(go);
        return false;
    }

    std::vector<Run> stack_;
    std::map<uint32_t, Known> known_;
    std::vector<std::string>* gone_ = nullptr;
};

}
