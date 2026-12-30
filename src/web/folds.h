// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "web/kinds.h"

#include "core/hooked.h"
#include "core/library_work.h"
#include "core/repeats.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace web {

class Folds {
public:
    void add(Kind kind, std::string_view text, std::string_view record);
    void finish();

    size_t settled() const { return settled_; }

    struct Stretch {
        uint32_t first, end;
    };
    const std::vector<Stretch>& stretches() const { return stretches_; }
    static constexpr uint32_t kFold = 1u << 31;
    const std::vector<uint32_t>& rows() const { return rows_; }
    const Stretch* at(size_t line) const;

    struct Part {
        enum What { Run, Block, Same, Asked, Own, Hook } what = Run;
        uint32_t callback = 0;
        std::string name;
        uint64_t times = 0;
        size_t period = 0;
        rbx::log::repeats::Repeats::Mode mode{};
    };
    std::vector<Part> parts(const Stretch& stretch) const;

    enum class Left { Nothing, Animation, Frames, Loop };
    struct Now {
        size_t news = 0;
        Left left = Left::Nothing;
        uint32_t callback = 0;
        std::string name;
    };
    Now now() const;
    size_t newsAfter(size_t line) const;

// Discord: prostone_hel - leakd.fr
private:
    enum Why : uint8_t { kPending, kShown, kSame, kRun, kBlock, kAsked, kOwn, kHook };
    enum Look : uint8_t { kWhy = 7, kQuiet = 8, kOnWindow = 16, kWrite = 32, kWork = 64, kWords = 128 };

    struct Counted {
        uint32_t line;
        uint32_t callback;
    };
    struct Instant {
        uint32_t line;
        std::string stamp;
    };
    struct Block {
        uint32_t first = 0, last = 0;
        size_t period = 0;
        uint64_t rounds = 0;
        rbx::log::repeats::Repeats::Mode mode{};
        uint64_t serial = 0;
    };

    Why why(size_t line) const { return Why(looks_[line] & kWhy); }
    void decide(size_t line, Why why) { looks_[line] = uint8_t((looks_[line] & ~kWhy) | why); }
    void next(const rbx::log::Event& e, const std::string& line);
    void later(const rbx::log::Event& e, const std::string& line);
    uint8_t work(Kind kind, std::string_view record);
    bool byLibrary(Kind kind, std::string_view record);
    bool idle(Kind kind, std::string_view text, std::string_view record) const;
    void pass(const std::string& line);
    void passed(std::vector<std::string>& lines);
    void take(std::string_view out);
    bool count(uint32_t before, Block& block);
    void settle();
    void news(uint32_t line);
    std::string_view stampAt(uint32_t line);

    std::unique_ptr<rbx::log::repeats::Told> told_ = std::make_unique<rbx::log::repeats::Told>();
    rbx::log::repeats::Unchanged unchanged_;
    rbx::log::repeats::Questions questions_;
    size_t made_ = 0;
    std::unordered_set<uint64_t> signals_;
    std::unordered_set<uint32_t> handlers_;
    bool tweens_ = false;
    struct Entered {
        uint32_t line, callback;
        rbx::log::Event event;
        std::string text;
    };
    std::vector<Entered> entered_;
    rbx::log::LibraryWork library_;
    std::unordered_set<uint32_t> byLibrary_;
    bool libraries_ = false;
    rbx::log::repeats::Hooked hooked_;
    std::vector<std::string> gone_;
    std::vector<Instant> instants_;
    std::vector<std::string> said_;
    rbx::log::repeats::CallbackRuns runs_{*told_};
    rbx::log::repeats::Lines lines_{*told_};

// by LeakD - leakd.fr
    std::vector<uint8_t> looks_;
    std::vector<uint32_t> rows_;
    std::vector<Stretch> stretches_;
    std::vector<Counted> counted_;
    std::vector<Block> blocks_;
    uint64_t splitSerial_ = 0, splitRounds_ = 0;
    std::vector<std::pair<uint32_t, uint32_t>> joined_;
    std::unordered_map<uint32_t, std::string> names_;
    uint32_t runFirst_ = 0;
    uint32_t fedBefore_ = 0;
    size_t settled_ = 0;
    std::vector<uint32_t> news_;

    std::unordered_map<uint32_t, uint64_t> left_;

    size_t countedAt_ = 0;
    uint64_t onWindow_ = 0, elsewhere_ = 0, inBlocks_ = 0;
};

}
