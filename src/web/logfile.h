// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "web/folds.h"
#include "web/kinds.h"
#include "web/said.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace web {

struct LogSummary {
    std::array<size_t, kKindCount> counts{};
    bool ended = false;
    bool timeLimit = false;
    bool machineBusy = false;
    bool logFull = false;
    bool memoryError = false;
    std::string hangs;
    std::string memoryWhy;
    long long firstError = -1;
    std::vector<std::string> errors;
};

struct LogFold {
    size_t end = 0;
    size_t inside = 0;
    bool open = false;
    uint32_t from = 0, to = 0;
    std::vector<Folds::Part> parts;
};

struct LogRow {
    size_t line = 0;
    std::string text;
    bool supposed = false;
    bool inside = false;
    std::optional<LogFold> fold;
};

// LeakD Env Logger
struct LogQuery {
    uint32_t mask = ~0u;
    std::string text;
    size_t from = 0, count = 200;
    std::optional<size_t> at;
    bool end = false;
    size_t first = 0, last = SIZE_MAX;
    bool folded = false, reveal = false;
    std::vector<uint32_t> turned;
};

struct LogPage {
    size_t matched = 0;
    size_t lines = 0;
    size_t from = 0;
    std::vector<LogRow> rows;
    std::optional<size_t> opened;
};

struct LogSlices {
    std::vector<size_t> starts;
    struct Fold {
        uint32_t slice = 0;
        uint64_t times = 0;
    };
    std::vector<Fold> folds;
};

class EventLog {
public:
    void load(const std::filesystem::path& text, const std::filesystem::path& records);
    void follow(const std::filesystem::path& text, const std::filesystem::path& records, std::chrono::milliseconds most);
    void complete(EventLog& followed, const std::filesystem::path& text, const std::filesystem::path& records);

    size_t lines() const { return kinds_.size(); }
    uint64_t read() const { return textOffsets_.empty() ? 0 : textOffsets_.back(); }
    size_t supposed() const { return supposed_.size(); }
    const LogSummary& summary() const { return summary_; }

    LogPage page(const LogQuery& query);

    const Folds& folds() const { return folds_; }
    const Said& said() const { return said_; }
    uint32_t timeOf(size_t line) const { return line < times_.size() ? times_[line] : 0; }

// by LeakD
    std::vector<LogRow> tail(size_t count, size_t max) const;

    bool event(size_t line, std::string& text, std::string& record, bool& recordTruncated);

    LogSlices slices(size_t buckets, bool folded) const;
    void trace(const LogSlices& slices, std::string& out) const;
    void timing(const LogSlices& slices, std::string& out) const;

private:
    struct View {
        uint32_t mask = 0;
        std::string text;
        std::vector<uint32_t> lines;
        size_t upTo = 0;
        std::vector<uint32_t> rows, before;
        size_t foldedTo = SIZE_MAX;
    };
    View& view(uint32_t mask, const std::string& text);
    void fold(View& view) const;
    LogPage foldedPage(const LogQuery& query, View* view);
    static constexpr size_t kMaxRow = 8 << 10;
    void readRow(std::ifstream& in, LogRow& row, size_t max = kMaxRow) const;
    void fill(std::string& record, size_t line) const;
    void take(std::string_view line, std::string_view record);
    void advance(bool whole, std::chrono::milliseconds most = {});
    bool begin(const std::filesystem::path& text, const std::filesystem::path& records);
    void clear();
    std::string read(const std::filesystem::path& file, const std::vector<uint64_t>& offsets, size_t n, size_t max,
        bool* truncated) const;

    std::filesystem::path textFile_, recordFile_;
    std::vector<uint64_t> textOffsets_, recordOffsets_;
    std::vector<uint8_t> kinds_;
    std::vector<uint32_t> times_;
    std::vector<uint32_t> supposed_;
    struct Long {
        uint32_t line;
        uint64_t number;
    };
    std::vector<Long> long_;
    std::string head_, recordHead_;
    Folds folds_;
    Said said_;
    LogSummary summary_;
    std::mutex mutex_;
    std::vector<View> views_;
};

// Discord: prostone_hel - leakd.fr
}
