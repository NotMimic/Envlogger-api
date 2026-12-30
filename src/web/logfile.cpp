// LeakD Env Logger - by Prostone - leakd.fr
#include "web/logfile.h"

#include "web/record.h"

#include "core/json.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <fstream>
#include <functional>
#if defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#endif

namespace web {

const char* const kKindNames[kKindCount] = {"START", "GET", "SET", "CALL", "RET", "HOOK", "CONNECT", "DISCONNECT",
    "ENTER", "LEAVE", "HTTP", "ERROR", "PRINT", "WARN", "STR", "LOAD", "UNIMPL", "LIMIT", "END", "OP", "HINT", "USE", "WINDOW", "LIB", "REPEAT", "OTHER"};

namespace {

constexpr size_t kBlock = 1 << 20;
constexpr size_t kMaxRecord = 256 << 10;
constexpr size_t kLongRecord = 1024;
constexpr size_t kMaxViews = 4;
constexpr size_t kFew = 1000;
constexpr size_t kMaxErrors = 5;
constexpr size_t kMaxFolds = 80;
constexpr size_t kMaxWaits = 120;
constexpr size_t kHead = 4096;
constexpr uint32_t kShortWait = 100;

class LineReader {
public:
    LineReader(const std::filesystem::path& file, uint64_t from) : in_(file, std::ios::binary), start_(from), base_(from) {
        in_.seekg(std::streamoff(from));
    }
    bool open() const { return in_.is_open(); }
    bool next(std::string_view& line, uint64_t& end, bool whole) {
        carry_.clear();
        bool carried = false;
        for (;;) {
            if (at_ == size_) {
                base_ += size_;
                at_ = size_ = 0;
                if (block_.empty()) block_.resize(kBlock);
                in_.read(block_.data(), std::streamsize(block_.size()));
                size_ = size_t(in_.gcount());
                if (!size_) {
                    if (!whole || base_ == start_) return false;
                    line = carry_;
                    end = start_ = base_;
                    return true;
                }
            }
            const char* from = block_.data() + at_;
            const void* found = std::memchr(from, '\n', size_ - at_);
            const size_t length = found ? size_t(static_cast<const char*>(found) - from) : size_ - at_;
            if (found && !carried) {
                line = std::string_view(from, length);
            } else {
                if (carry_.size() < kMaxRecord) carry_.append(from, std::min(length, kMaxRecord));
                carried = true;
                line = carry_;
            }
            at_ += length + (found != nullptr);
            if (found) {
                end = start_ = base_ + at_;
                return true;
            }
        }
    }

// made by Prostone - leakd.fr
private:
    std::ifstream in_;
    std::vector<char> block_;
    std::string carry_;
    uint64_t start_, base_;
    size_t at_ = 0, size_ = 0;
};

uint32_t parseTime(std::string_view line, uint32_t before) {
    if (line.size() < 7 || line.front() != '[') return before;
    uint64_t ms = 0;
    int decimals = -1;
    for (size_t i = 1; i < line.size() && i < 16; ++i) {
        const char c = line[i];
        if (c == ']') return decimals == 3 && ms < UINT32_MAX ? std::max(uint32_t(ms), before) : before;
        if (c == '.' && decimals < 0) decimals = 0;
        else if (c >= '0' && c <= '9') ms = ms * 10 + uint64_t(c - '0'), decimals += decimals >= 0;
        else return before;
    }
    return before;
}

Kind parseKind(std::string_view line, std::string_view& rest) {
    rest = {};
    size_t i = line.find("] ");
    if (i == std::string_view::npos) return kOther;
    i += 2;
    while (i < line.size() && line[i] == ' ') ++i;
    if (i < line.size() && line[i] == '#') {
        while (i < line.size() && line[i] != ' ') ++i;
        while (i < line.size() && line[i] == ' ') ++i;
    }
    size_t end = line.find(' ', i);
    std::string_view word = line.substr(i, end == std::string_view::npos ? std::string_view::npos : end - i);
    if (end != std::string_view::npos) rest = line.substr(end + 1);
    for (int k = 0; k < kOther; ++k)
        if (word == kKindNames[k]) return Kind(k);
    for (std::string_view library : {"MATH", "BIT", "STRING", "TABLE", "BUFFER", "VECTOR"})
        if (word == library) return kOperation;
    return kOther;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

size_t findLowered(std::string_view text, std::string_view lowered, size_t from) {
    const size_t n = lowered.size();
    if (!n || text.size() < n) return n ? std::string_view::npos : from;
    const size_t end = text.size() - n + 1;
    const auto here = [&](size_t at) {
        for (size_t i = 0; i < n; ++i)
            if (lower(text[at + i]) != lowered[i]) return false;
        return true;
    };
#if defined(_M_X64) || defined(__x86_64__)
    const auto fold = [](char c) { return _mm_set1_epi8(c >= 'a' && c <= 'z' ? 0x20 : 0); };
    const __m128i first = _mm_set1_epi8(lowered.front()), last = _mm_set1_epi8(lowered.back());
    const __m128i foldFirst = fold(lowered.front()), foldLast = fold(lowered.back());
    for (; from + n - 1 + 16 <= text.size(); from += 16) {
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(text.data() + from));
        const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(text.data() + from + n - 1));
        unsigned found = unsigned(_mm_movemask_epi8(_mm_and_si128(_mm_cmpeq_epi8(_mm_or_si128(a, foldFirst), first), _mm_cmpeq_epi8(_mm_or_si128(b, foldLast), last))));
        for (; found; found &= found - 1)
            if (const size_t at = from + size_t(std::countr_zero(found)); here(at)) return at;
    }
#endif
    for (; from < end; ++from)
        if (here(from)) return from;
    return std::string_view::npos;
}

// LeakD Env Logger
bool contains(std::string_view text, std::string_view lowered) { return findLowered(text, lowered, 0) != std::string_view::npos; }

uint64_t numberOf(std::string_view record) {
    constexpr std::string_view kSeq = "\"seq\":";
    const size_t at = record.substr(0, 128).find(kSeq);
    return at == std::string_view::npos ? 0 : wholeNumber(record.substr(at + kSeq.size()));
}

size_t startOfEnd(size_t rows, size_t count) {
    const size_t half = std::max<size_t>(1, count / 2);
    return rows > count ? ((rows - 1) / half - 1) * half : 0;
}

}

void EventLog::take(std::string_view line, std::string_view record) {
    std::string_view rest;
    Kind kind = parseKind(line, rest);
    ++summary_.counts[kind];
    switch (kind) {
    case kEnd:
        summary_.ended = true;
        if (rest.starts_with("stopped: time limit")) summary_.timeLimit = true;
        else if (rest.starts_with("stopped: real time limit")) summary_.timeLimit = summary_.machineBusy = true;
        else if (rest.starts_with("stopped: endless loop") || rest.starts_with("stopped: it kicked")) summary_.hangs = rest.substr(9);
        if (rest.starts_with("stopped: memory limit") || rest.starts_with("stopped: no memory left") || rest.starts_with("stopped: not enough memory")) summary_.memoryError = true;
        break;
    case kLimit:
        if (rest.starts_with("time limit") || rest.starts_with("real time limit") || rest.starts_with("hard time limit")) summary_.timeLimit = true;
        if (rest.starts_with("log limit")) summary_.logFull = true;
        if (rest.starts_with("memory limit reached")) summary_.memoryWhy = std::string(rest.substr(0, std::min<size_t>(rest.find(','), 60)));
        break;
    case kError:
        if (summary_.firstError < 0) summary_.firstError = static_cast<long long>(kinds_.size());
        if (rest.starts_with("not enough memory")) summary_.memoryError = true;
        if (summary_.errors.size() < kMaxErrors) summary_.errors.emplace_back(rest.substr(0, 600));
        break;
    default: break;
    }
    const uint32_t n = uint32_t(kinds_.size());
    kinds_.push_back(uint8_t(kind));
    times_.push_back(parseTime(line, times_.empty() ? 0 : times_.back()));
    if (record.find("\"supposed\":true") != std::string_view::npos) supposed_.push_back(n);
    if (record.size() >= kLongRecord) long_.push_back({n, numberOf(record)});
    folds_.add(kind, line, record);
    said_.add(n, times_.back(), kind, line, record);
}

// by LeakD
void EventLog::clear() {
    kinds_.clear();
    times_.clear();
    supposed_.clear();
    long_.clear();
    views_.clear();
    textOffsets_.clear();
    recordOffsets_.clear();
    head_.clear();
    recordHead_.clear();
    folds_ = Folds();
    said_ = Said();
    summary_ = LogSummary{};
}

void EventLog::advance(bool whole, std::chrono::milliseconds most) {
    if (textOffsets_.empty()) textOffsets_.push_back(0);
    if (recordOffsets_.empty()) recordOffsets_.push_back(0);
    LineReader text(textFile_, textOffsets_.back()), records(recordFile_, recordOffsets_.back());
    std::string_view line, record;
    uint64_t end = 0;
    bool more = records.open();
    const auto until = std::chrono::steady_clock::now() + most;
    while (more && recordOffsets_.size() - 1 < kinds_.size())
        if ((more = records.next(record, end, whole))) recordOffsets_.push_back(end);
    for (size_t taken = 1;; ++taken) {
        if (!whole && taken % 64 == 0 && std::chrono::steady_clock::now() > until) return;
        record = {};
        if (more && (more = records.next(record, end, whole))) recordOffsets_.push_back(end);
        if (!whole && records.open() && !more) return;
        if (!text.next(line, end, whole)) {
            if (!whole && !record.empty()) recordOffsets_.pop_back();
            return;
        }
        take(line, record);
        textOffsets_.push_back(end);
    }
}

void EventLog::load(const std::filesystem::path& text, const std::filesystem::path& records) {
    clear();
    textFile_ = text;
    recordFile_ = records;
    advance(true);
    folds_.finish();
}

// Discord: prostone_hel - leakd.fr
namespace {

bool replaced(const std::filesystem::path& file, std::string& head, const std::vector<uint64_t>& offsets) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::string now(kHead, '\0');
    in.read(now.data(), std::streamsize(now.size()));
    now.resize(size_t(in.gcount()));
    in.close();
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(file, ec);
    const bool other = !now.starts_with(head) || (!ec && !offsets.empty() && size < offsets.back());
    head = std::move(now);
    return other;
}

}

bool EventLog::begin(const std::filesystem::path& text, const std::filesystem::path& records) {
    textFile_ = text;
    recordFile_ = records;
    std::error_code ec;
    if (!std::filesystem::exists(text, ec)) return false;
    std::string head = head_, recordHead = recordHead_;
    const bool other = replaced(text, head, textOffsets_), otherRecords = replaced(records, recordHead, recordOffsets_);
    if (other || otherRecords) clear();
    head_ = std::move(head);
    recordHead_ = std::move(recordHead);
    return true;
}

void EventLog::follow(const std::filesystem::path& text, const std::filesystem::path& records, std::chrono::milliseconds most) {
    if (begin(text, records)) advance(false, most);
}

void EventLog::complete(EventLog& followed, const std::filesystem::path& text, const std::filesystem::path& records) {
    textOffsets_ = std::move(followed.textOffsets_);
    recordOffsets_ = std::move(followed.recordOffsets_);
    kinds_ = std::move(followed.kinds_);
    times_ = std::move(followed.times_);
    supposed_ = std::move(followed.supposed_);
    long_ = std::move(followed.long_);
    head_ = std::move(followed.head_);
    recordHead_ = std::move(followed.recordHead_);
    folds_ = std::move(followed.folds_);
    said_ = std::move(followed.said_);
    summary_ = std::move(followed.summary_);
    views_ = std::move(followed.views_);
    if (!begin(text, records)) clear();
    advance(true);
    folds_.finish();
}

// by LeakD - leakd.fr
EventLog::View& EventLog::view(uint32_t mask, const std::string& text) {
    for (size_t i = 0; i < views_.size(); ++i)
        if (views_[i].mask == mask && views_[i].text == text) {
            std::rotate(views_.begin() + i, views_.begin() + i + 1, views_.end());
            break;
        }
    if (views_.empty() || views_.back().mask != mask || views_.back().text != text) {
        if (views_.size() >= kMaxViews) views_.erase(views_.begin());
        views_.push_back({mask, text, {}, 0, {}, {}, SIZE_MAX});
    }
    View& view = views_.back();
    if (view.upTo == kinds_.size()) return view;
    if (text.empty()) {
        for (size_t i = view.upTo; i < kinds_.size(); ++i)
            if (mask >> kinds_[i] & 1) view.lines.push_back(uint32_t(i));
    } else {
        std::string needle = text;
        std::transform(needle.begin(), needle.end(), needle.begin(), lower);
        size_t looked = 0;
        for (int k = 0; k < kKindCount; ++k) looked += mask >> k & 1 ? summary_.counts[k] : 0;
        if (looked < kFew) {
            std::ifstream in(textFile_, std::ios::binary);
            for (LogRow row{view.upTo}; row.line < kinds_.size() && in; ++row.line) {
                if (!(mask >> kinds_[row.line] & 1)) continue;
                readRow(in, row);
                if (contains(row.text, needle)) view.lines.push_back(uint32_t(row.line));
            }
            view.upTo = kinds_.size();
            return view;
        }
        std::ifstream in(textFile_, std::ios::binary);
        std::string block;
        const size_t total = needle.find('\n') == std::string::npos ? kinds_.size() : 0;
        for (size_t i = view.upTo; i < total && in;) {
            const uint64_t from = textOffsets_[i];
            const auto after = std::upper_bound(textOffsets_.begin() + ptrdiff_t(i) + 1, textOffsets_.begin() + ptrdiff_t(total) + 1, from + kBlock);
            const size_t stop = std::max(i + 1, size_t(after - textOffsets_.begin()) - 1);
            block.resize(size_t(textOffsets_[stop] - from));
            in.seekg(std::streamoff(from));
            in.read(block.data(), std::streamsize(block.size()));
            block.resize(size_t(in.gcount()));
            for (size_t at = 0; (at = findLowered(block, needle, at)) != std::string::npos; at = size_t(textOffsets_[i] - from)) {
                while (textOffsets_[i + 1] - from <= at) ++i;
                if (mask >> kinds_[i] & 1) view.lines.push_back(uint32_t(i));
                if (++i >= stop) break;
            }
            i = stop;
        }
    }
    view.upTo = kinds_.size();
    return view;
}

// leakd.fr
void EventLog::fold(View& view) const {
    const size_t settled = folds_.settled();
    if (view.foldedTo == settled) return;
    view.foldedTo = settled;
    view.rows.clear();
    view.before.clear();
    const auto& stretches = folds_.stretches();
    auto stretch = stretches.begin();
    uint32_t inside = 0;
    for (size_t i = 0; i < view.lines.size() && view.lines[i] < settled;) {
        const uint32_t line = view.lines[i];
        while (stretch != stretches.end() && stretch->end <= line) ++stretch;
        size_t end = i + 1;
        if (stretch != stretches.end() && line >= stretch->first)
            while (end < view.lines.size() && view.lines[end] < stretch->end) ++end;
        view.before.push_back(inside);
        if (end - i > 1) {
            view.rows.push_back(stretch->first | Folds::kFold);
            inside += uint32_t(end - i);
        } else {
            view.rows.push_back(line);
        }
        i = end;
    }
}

std::string EventLog::read(const std::filesystem::path& file, const std::vector<uint64_t>& offsets, size_t n, size_t max,
    bool* truncated) const {
    if (n + 1 >= offsets.size()) return {};
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    uint64_t size = offsets[n + 1] - offsets[n];
    if (truncated) *truncated = size > max + 1;
    std::string out(size_t(std::min<uint64_t>(size, max)), '\0');
    in.seekg(std::streamoff(offsets[n]));
    in.read(out.data(), std::streamsize(out.size()));
    out.resize(size_t(in.gcount()));
    if (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

void EventLog::readRow(std::ifstream& in, LogRow& row, size_t max) const {
    const uint64_t size = textOffsets_[row.line + 1] - textOffsets_[row.line];
    row.text.resize(size_t(std::min<uint64_t>(size, max)));
    in.clear();
    in.seekg(std::streamoff(textOffsets_[row.line]));
    in.read(row.text.data(), std::streamsize(row.text.size()));
    row.text.resize(size_t(in.gcount()));
    if (!row.text.empty() && row.text.back() == '\n') row.text.pop_back();
    row.supposed = std::binary_search(supposed_.begin(), supposed_.end(), row.line);
}

// by Prostone
LogPage EventLog::page(const LogQuery& query) {
    std::lock_guard lock(mutex_);
    constexpr uint32_t all = (1u << kKindCount) - 1;
    const uint32_t mask = query.mask & all;
    View* const filtered = mask == all && query.text.empty() ? nullptr : &view(mask, query.text);
    if (query.folded) return foldedPage(query, filtered);
    auto before = [&](size_t line) {
        if (!filtered) return std::min(line, kinds_.size());
        return size_t(std::lower_bound(filtered->lines.begin(), filtered->lines.end(), line) - filtered->lines.begin());
    };
    const size_t start = before(query.first), stop = std::max(start, before(query.last));
    LogPage page;
    page.matched = page.lines = stop - start;
    page.from = std::min(query.at ? before(std::max(*query.at, query.first)) - start : query.end ? startOfEnd(page.matched, query.count) : query.from, page.matched);
    const size_t end = page.from + std::min(query.count, page.matched - page.from);
    std::ifstream in(textFile_, std::ios::binary);
    for (size_t i = page.from; i < end && in; ++i) readRow(in, page.rows.emplace_back(LogRow{filtered ? filtered->lines[start + i] : start + i}));
    return page;
}

LogPage EventLog::foldedPage(const LogQuery& query, View* view) {
    if (view) fold(*view);
    const std::vector<uint32_t>& rows = view ? view->rows : folds_.rows();
    const size_t settled = folds_.settled();
    const bool open = !query.text.empty();
    const size_t none = rows.size();
    auto firstOf = [&](size_t i) { return size_t(rows[i] & ~Folds::kFold); };
    auto isFold = [&](size_t i) { return (rows[i] & Folds::kFold) != 0; };
    auto rowAt = [&](size_t line) {
        const size_t i = size_t(std::partition_point(rows.begin(), rows.end(), [&](uint32_t row) { return (row & ~Folds::kFold) <= line; }) - rows.begin());
        if (i && isFold(i - 1) && folds_.at(firstOf(i - 1))->end > line) return i - 1;
        return i && firstOf(i - 1) == line ? i - 1 : i;
    };
    auto insideOf = [&](size_t i) {
        const Folds::Stretch& s = *folds_.at(firstOf(i));
        if (!view) return std::pair(size_t(s.first), size_t(s.end - s.first));
        const auto from = std::lower_bound(view->lines.begin(), view->lines.end(), s.first), to = std::lower_bound(from, view->lines.end(), s.end);
        return std::pair(size_t(from - view->lines.begin()), size_t(to - from));
    };

    LogPage page;
    std::vector<std::pair<size_t, size_t>> turned;
    auto turn = [&](size_t line) {
        const size_t i = size_t(std::partition_point(rows.begin(), rows.end(), [&](uint32_t row) { return (row & ~Folds::kFold) < line; }) - rows.begin());
        if (i == none || rows[i] != (uint32_t(line) | Folds::kFold)) return;
        const auto at = std::lower_bound(turned.begin(), turned.end(), std::pair(i, size_t(0)));
        if (at == turned.end() || at->first != i) turned.insert(at, {i, insideOf(i).second});
    };
    for (uint32_t line : query.turned) turn(line);
    auto isOpen = [&](size_t i) {
        const auto at = std::lower_bound(turned.begin(), turned.end(), std::pair(i, size_t(0)));
        return isFold(i) && open != (at != turned.end() && at->first == i);
    };
    auto placeOf = [&](size_t i) {
        size_t place = i;
        if (open) place += i < none ? view->before[i] : none ? view->before[none - 1] + (isFold(none - 1) ? insideOf(none - 1).second : 0) : 0;
        for (const auto& [row, lines] : turned) {
            if (row >= i) break;
            place = open ? place - lines : place + lines;
        }
        return place;
    };

// made by Prostone - leakd.fr
    const size_t a = rowAt(query.first), b = query.last >= settled ? none : std::max(a, size_t(std::partition_point(rows.begin(), rows.end(),
                                                                                        [&](uint32_t row) { return (row & ~Folds::kFold) < query.last; }) - rows.begin()));
    auto matching = [&](size_t line) { return view ? size_t(std::lower_bound(view->lines.begin(), view->lines.end(), std::min(line, settled)) - view->lines.begin()) : std::min(line, settled); };
    page.lines = std::max(matching(query.last), matching(query.first)) - matching(query.first);

    size_t row = a, inner = 0;
    if (query.at) {
        size_t line = std::max(*query.at, query.first);
        if (view) {
            const auto found = std::lower_bound(view->lines.begin(), view->lines.end(), line);
            line = found == view->lines.end() ? settled : *found;
        }
        row = std::min(line < settled ? rowAt(line) : none, b);
        if (row < b && isFold(row)) {
            if (query.reveal && !isOpen(row)) {
                turn(firstOf(row));
                if (isOpen(row)) page.opened = firstOf(row);
                else std::erase_if(turned, [&](const auto& pair) { return pair.first == row; }), page.opened = firstOf(row);
            }
            if (isOpen(row)) {
                const auto [first, lines] = insideOf(row);
                inner = 1 + (view ? size_t(std::lower_bound(view->lines.begin() + first, view->lines.begin() + first + lines, line) - view->lines.begin()) - first : line - first);
            }
        }
    }
    const size_t base = placeOf(a);
    page.matched = placeOf(b) - base;
    if (query.at) {
        page.from = placeOf(row) + inner - base;
    } else {
        page.from = std::min(query.end ? startOfEnd(page.matched, query.count) : query.from, page.matched);
        size_t low = a, high = b;
        while (high - low > 1) {
            const size_t middle = low + (high - low) / 2;
            if (placeOf(middle) - base <= page.from) low = middle;
            else high = middle;
        }
        row = page.from == page.matched ? b : low;
        inner = row < b ? page.from - (placeOf(row) - base) : 0;
    }

    std::ifstream in(textFile_, std::ios::binary);
    while (row < b && page.rows.size() < query.count && in) {
        if (!isFold(row)) {
            readRow(in, page.rows.emplace_back(LogRow{firstOf(row)}));
            ++row;
            continue;
        }
        const auto [first, lines] = insideOf(row);
        const bool opened = isOpen(row);
        if (!inner) {
            const Folds::Stretch& s = *folds_.at(firstOf(row));
            LogRow& out = page.rows.emplace_back(LogRow{s.first});
            out.fold = LogFold{s.end, lines, opened, times_[s.first], times_[s.end - 1], folds_.parts(s)};
        }
        if (opened)
            for (size_t i = inner ? inner - 1 : 0; i < lines && page.rows.size() < query.count; ++i) {
                LogRow& out = page.rows.emplace_back(LogRow{view ? size_t(view->lines[first + i]) : first + i});
                out.inside = true;
                readRow(in, out);
            }
        inner = 0;
        ++row;
    }
    return page;
}

// LeakD Env Logger
std::vector<LogRow> EventLog::tail(size_t count, size_t max) const {
    std::vector<LogRow> out;
    std::ifstream in(textFile_, std::ios::binary);
    for (size_t line = kinds_.size() - std::min(count, kinds_.size()); line < kinds_.size() && in; ++line) readRow(in, out.emplace_back(LogRow{line}), max);
    return out;
}

bool EventLog::event(size_t line, std::string& text, std::string& record, bool& recordTruncated) {
    if (line >= kinds_.size()) return false;
    text = read(textFile_, textOffsets_, line, kMaxRow, nullptr);
    recordTruncated = false;
    record = read(recordFile_, recordOffsets_, line, kMaxRecord, &recordTruncated);
    if (!recordTruncated) fill(record, line);
    return true;
}

void EventLog::fill(std::string& record, size_t line) const {
    constexpr std::string_view kSame = "\"same\":", kId = "\"id\":";
    for (size_t at = 0; (at = record.find(kSame, at)) != std::string::npos;) {
        const uint64_t event = wholeNumber(std::string_view(record).substr(at + kSame.size()));
        const size_t own = record.rfind(kId, at);
        at = std::min(record.find_first_of(",}", at), record.size());
        if (own == std::string::npos) continue;
        const uint64_t id = wholeNumber(std::string_view(record).substr(own + kId.size()));
        for (auto of = std::lower_bound(long_.begin(), long_.end(), line, [](const Long& a, size_t before) { return a.line < before; }); of != long_.begin();) {
            --of;
            if (!event || of->number != event) continue;
            const std::optional<rbx::json::Value> first = rbx::json::parse(read(recordFile_, recordOffsets_, of->line, SIZE_MAX, nullptr));
            if (!first) break;
            const rbx::json::Value* contents = nullptr;
            auto look = [&](const rbx::json::Value* value) {
                if (value && uint64_t(value->getInt("id")) == id && value->find("e")) contents = value->find("e");
            };
            look(first->find("recv"));
            for (const char* list : {"args", "results"})
                if (const rbx::json::Value* values = first->find(list))
                    for (const rbx::json::Value& value : values->array) look(&value);
            if (contents) record.insert(at, ",\"e\":" + rbx::json::stringify(*contents));
            break;
        }
    }
}

LogSlices EventLog::slices(size_t buckets, bool folded) const {
    LogSlices out;
    const size_t total = kinds_.size();
    if (!folded) {
        buckets = std::min(buckets, total);
        for (size_t b = 0; b < buckets; ++b) out.starts.push_back(b * total / buckets);
        return out;
    }
    std::vector<Folds::Stretch> longest;
    const size_t least = std::max<size_t>(8, total / 400);
    for (Folds::Stretch s : folds_.stretches()) {
        if (s.end == folds_.settled()) s.end = uint32_t(total);
        if (s.end - s.first >= least) longest.push_back(s);
    }
    if (longest.size() > kMaxFolds) {
        std::nth_element(longest.begin(), longest.begin() + kMaxFolds, longest.end(), [](const auto& a, const auto& b) { return a.end - a.first > b.end - b.first; });
        longest.resize(kMaxFolds);
        std::sort(longest.begin(), longest.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    size_t rest = total;
    for (const Folds::Stretch& s : longest) rest -= s.end - s.first;
    const size_t each = std::max<size_t>(1, (rest + buckets - 1) / std::max<size_t>(1, buckets));
    auto plain = [&](size_t from, size_t to) {
        const size_t parts = (to - from + each - 1) / each;
        for (size_t p = 0; p < parts; ++p) out.starts.push_back(from + p * (to - from) / parts);
    };
    size_t at = 0;
    for (const Folds::Stretch& s : longest) {
        plain(at, s.first);
        uint64_t times = 0;
        for (const Folds::Part& part : folds_.parts(s)) times = std::max(times, part.times);
        out.folds.push_back({uint32_t(out.starts.size()), times});
        out.starts.push_back(s.first);
        at = s.end;
    }
    plain(at, total);
    return out;
}

// by LeakD
void EventLog::trace(const LogSlices& slices, std::string& out) const {
    const size_t total = kinds_.size(), buckets = slices.starts.size();
    out += '[';
    for (size_t b = 0; b < buckets; ++b) {
        const size_t first = slices.starts[b], last = b + 1 < buckets ? slices.starts[b + 1] : total;
        std::array<uint32_t, kKindCount> counts{};
        for (size_t i = first; i < last; ++i) ++counts[kinds_[i]];
        if (b) out += ',';
        out += '[';
        bool any = false;
        for (int k = 0; k < kKindCount; ++k) {
            if (!counts[k]) continue;
            if (any) out += ',';
            any = true;
            out += std::to_string(k) + ',' + std::to_string(counts[k]);
        }
        out += ']';
    }
    out += ']';
}

void EventLog::timing(const LogSlices& slices, std::string& out) const {
    const size_t total = times_.size(), buckets = slices.starts.size();
    out += "\"times\":[";
    for (size_t b = 0; b < buckets; ++b) {
        if (b) out += ',';
        out += std::to_string(times_[slices.starts[b]]);
    }
    const uint32_t duration = total ? times_.back() : 0;
    out += "],\"duration\":" + std::to_string(duration) + ",\"waits\":[";
    std::vector<std::pair<uint32_t, size_t>> waits;
    const uint32_t least = std::max(kShortWait, duration / 100);
    size_t fold = 0;
    for (size_t i = 1; i < total; ++i) {
        const uint32_t length = times_[i] - times_[i - 1];
        if (length < least) continue;
        while (fold < slices.folds.size() && slices.folds[fold].slice + 1 < buckets && slices.starts[slices.folds[fold].slice + 1] <= i) ++fold;
        if (fold < slices.folds.size() && slices.starts[slices.folds[fold].slice] < i) continue;
        waits.push_back({length, i});
    }
    if (waits.size() > kMaxWaits) {
        std::nth_element(waits.begin(), waits.begin() + kMaxWaits, waits.end(), std::greater<>());
        waits.resize(kMaxWaits);
    }
    std::sort(waits.begin(), waits.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    for (size_t i = 0; i < waits.size(); ++i) {
        if (i) out += ',';
        out += '[' + std::to_string(waits[i].second) + ',' + std::to_string(times_[waits[i].second - 1]) + ',' +
               std::to_string(waits[i].first) + ']';
    }
    out += ']';
    if (supposed_.empty()) return;
    out += ",\"supposed\":[";
    size_t at = 0;
    for (size_t b = 0; b < buckets; ++b) {
        const size_t start = at, end = b + 1 < buckets ? slices.starts[b + 1] : total;
        while (at < supposed_.size() && supposed_[at] < end) ++at;
        if (b) out += ',';
        out += std::to_string(at - start);
    }
    out += ']';
}

// Discord: prostone_hel - leakd.fr
}
