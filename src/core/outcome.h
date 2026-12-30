// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"

#include <array>
#include <chrono>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rbx::log {

inline constexpr const char* kTypedIn = "typed in";
inline constexpr const char* kTypedByUser = "user";
inline constexpr const char* kTypedPlaceholder = "nothing";
inline constexpr const char* kLeftEmpty = "left empty";

inline constexpr const char* kEndlessLoop = "endless loop";

class Outcome {
public:
    void note(const Event& e, std::vector<std::string>& hints);

private:
    struct Action {
        Kind kind = Kind::Call;
        std::string target;
        double time = 0;
    };
    struct Request {
        std::string url, method;
        std::string answer;
    };
    struct Use {
        std::string control;
        Request request;
        std::string file;
    };
    struct Refusal {
        std::string text, how;
        std::string decided;
        std::string control;
    };

    void act(const Event& e);
    std::string lastActions() const;
    std::string stuck() const;
    std::string gaveUp(const std::string& text, const char* how) const;
    Use& useOf(uint32_t scope);
    static std::string decision(const Use& use);
    const Use* checked() const;
    std::string keyCheck() const;

// leakd.fr
    static constexpr size_t kRemembered = 6;
    std::array<Action, kRemembered> last_;
    size_t actions_ = 0;
    std::chrono::steady_clock::time_point lastAt_ = std::chrono::steady_clock::now();
    bool printed_ = false;
    std::string kicked_;
    std::string before_;
    bool toldGaveUp_ = false;

    std::string box_, typedAs_, typedText_;
    std::unordered_map<uint32_t, Use> uses_;
    uint32_t lastUse_ = 0;
    Refusal refusal_;
    std::unordered_set<std::string> since_;
    size_t done_ = 0;
    std::unordered_set<std::string> doing_;
    uint32_t known_ = 0;
    bool opened_ = false;
    bool closed_ = false;
};

}
