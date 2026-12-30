// LeakD Env Logger - by Prostone - leakd.fr
#include "web/folds.h"

#include "web/record.h"

#include "core/deeds.h"
#include "core/inner.h"

#include <algorithm>
#include <charconv>

namespace web {
namespace {

using rbx::log::Event;
using Mode = rbx::log::repeats::Repeats::Mode;

rbx::log::Kind eventKind(Kind kind) {
    using K = rbx::log::Kind;
    switch (kind) {
    case kStart: return K::Start;
    case kGet: return K::Get;
    case kSet: return K::Set;
    case kReturn: return K::Return;
    case kHook: return K::Hook;
    case kConnect: return K::Connect;
    case kDisconnect: return K::Disconnect;
    case kEnter: return K::Enter;
    case kLeave: return K::Leave;
    case kHttp: return K::Http;
    case kError: return K::Error;
    case kPrint:
    case kWarn: return K::Output;
    case kString: return K::String;
    case kLoad: return K::Load;
    case kUnimplemented: return K::Unimplemented;
    case kLimit: return K::Limit;
    case kEnd: return K::End;
    case kHint: return K::Hint;
    case kOperation: return K::Op;
    case kUse: return K::Use;
    case kWindow: return K::Window;
    case kLibrary: return K::Library;
    case kRepeat: return K::Repeat;
    default: return K::Call;
    }
}

// by LeakD
bool onWindow(std::string_view cls) {
    if (cls.starts_with("\"UI")) return true;
    for (std::string_view name : {"\"Frame\"", "\"TextLabel\"", "\"TextButton\"", "\"TextBox\"", "\"ImageLabel\"", "\"ImageButton\"",
             "\"ScrollingFrame\"", "\"CanvasGroup\"", "\"ViewportFrame\"", "\"VideoFrame\"", "\"ScreenGui\"", "\"BillboardGui\"", "\"SurfaceGui\""})
        if (cls == name) return true;
    return false;
}

uint32_t numberOf(std::string_view line) {
    return line.size() > 2 && line.front() == '[' ? uint32_t(wholeNumber(line.substr(1))) : 0;
}

bool note(std::string_view line) { return line.substr(std::min(line.find(']'), line.size())).starts_with("] REPEAT "); }

}

uint8_t Folds::work(Kind kind, std::string_view record) {
    if (kind != kGet && kind != kSet && kind != kCall && kind != kConnect && kind != kDisconnect) return 0;
    std::string_view cls, on, member, made, first, signal, target;
    uint32_t callback = 0;
    const auto classOf = [](std::string_view value, std::string_view* text) {
        std::string_view cls, type;
        members(value, [&](std::string_view field, std::string_view of) {
            if (field == "ty") type = of;
            else if (field == "s") cls = of;
            else if (field == "text" && text) *text = of;
        });
        return type == "\"Instance\"" ? cls : type == "\"signal\"" ? type : std::string_view();
    };
    bool failed = false;
    members(record, [&](std::string_view name, std::string_view value) {
        if (name == "recv") cls = classOf(value, &on);
        else if (name == "member") member = value;
        else if (name == "target") target = value;
        else if (name == "args") first = classOf(firstElement(value), nullptr);
        else if (name == "results") made = classOf(firstElement(value), &signal);
        else if (name == "cb") callback = uint32_t(wholeNumber(value));
        else if (name == "failed") failed = true;
    });
    constexpr size_t kLarge = rbx::log::repeats::Inner::kLarge;
    const auto known = [](std::string_view text) { return rbx::log::repeats::hashOf(text); };
    const auto when = [&](bool own) { return uint8_t(own && made_ >= kLarge ? kWork : 0); };
    const bool window = onWindow(cls), layer = window && cls.ends_with("Gui\"");
    if (window && made == "\"signal\"" && signals_.size() < 100'000) signals_.insert(known(signal));
    if (failed) return 0;
    switch (kind) {
    case kGet: return when(window || cls == "\"InputObject\"" || cls == "\"PlayerMouse\"");
    case kSet: {
        const uint8_t own = when(window && !(layer && (member == "\"Enabled\"" || member == "\"Parent\"")));
        return own ? uint8_t(own | kWords) : own;
    }
    case kCall:
        if (onWindow(made) && (target == "\"Instance.new\"" || member == "\"Clone\"")) return ++made_, when(true);
        if (member == "\"Create\"" && target.find("TweenService") != std::string_view::npos) return tweens_ = onWindow(first), when(tweens_);
        if (cls == "\"Tween\"") return when(tweens_);
        return when(window && !(layer && member == "\"Destroy\""));
    case kConnect:
        if (!signals_.count(known(on))) return 0;
        handlers_.insert(callback);
        return when(true);
    default: return when(handlers_.count(callback) != 0);
    }
}

// Discord: prostone_hel - leakd.fr
bool Folds::idle(Kind kind, std::string_view text, std::string_view record) const {
    using rbx::log::Value;
    if (made_ < rbx::log::repeats::Inner::kLarge || (kind != kGet && kind != kSet && kind != kCall && kind != kReturn && kind != kConnect && kind != kDisconnect)) return false;
    Event e;
    e.kind = eventKind(kind);
    e.synthetic = true;
    const auto bare = [](std::string_view quoted) { return std::string(quoted.size() > 1 && quoted.front() == '"' ? quoted.substr(1, quoted.size() - 2) : quoted); };
    const auto read = [&](std::string_view from, Value& to) {
        members(from, [&](std::string_view field, std::string_view of) {
            if (field == "ty") to.type = of == "\"Instance\"" ? Value::Type::Instance : of == "\"signal\"" ? Value::Type::Signal : of == "\"userdata\"" ? Value::Type::Userdata : Value::Type::Nil;
            else if (field == "s") to.str = bare(of);
            else if (field == "text") to.text = bare(of);
        });
    };
    members(record, [&](std::string_view name, std::string_view value) {
        if (name == "recv") read(value, e.receiver);
        else if (name == "member") e.member = bare(value);
        else if (name == "target") e.target = bare(value);
        else if (name == "args") read(firstElement(value), e.args.emplace_back());
        else if (name == "results") read(firstElement(value), e.results.emplace_back());
        else if (name == "failed") e.failed = true;
    });
    return rbx::log::repeats::idles(e, rbx::log::repeats::unscoped(rbx::log::repeats::content(text)));
}

bool Folds::byLibrary(Kind kind, std::string_view record) {
    libraries_ |= kind == kLibrary;
    if (!libraries_ || (kind != kLibrary && record.find("\"lib\":") == std::string_view::npos)) return false;
    Event e;
    e.kind = eventKind(kind);
    const auto word = [](std::string_view value) { return value.size() > 2 ? std::string(value.substr(1, value.size() - 2)) : std::string(); };
    members(record, [&](std::string_view name, std::string_view value) {
        if (name == "seq") e.seq = wholeNumber(value);
        else if (name == "scope") e.scope = uint32_t(wholeNumber(value));
        else if (name == "cb") e.callbackId = uint32_t(wholeNumber(value));
        else if (name == "lib") e.library = uint16_t(wholeNumber(value));
        else if (name == "target") e.target = word(value);
        else if (name == "member") e.member = word(value);
        else if (name == "failed") e.failed = true;
        else if (name == "recv") members(value, [&](std::string_view field, std::string_view of) {
            if (field == "ty" && of == "\"Instance\"") e.receiver.type = rbx::log::Value::Type::Instance;
        });
    });
    return library_.hides(e);
}

// by LeakD - leakd.fr
void Folds::add(Kind kind, std::string_view text, std::string_view record) {
    const uint32_t n = uint32_t(looks_.size());
    looks_.push_back(kPending);
    if (kind == kRepeat) {
        std::vector<rbx::log::repeats::Held> go;
        hooked_.flush(go);
        for (const auto& other : go) next(other.event, other.line);
        for (const Entered& handler : std::exchange(entered_, {})) later(handler.event, handler.text);
        std::vector<std::string> lines;
        const size_t held = runs_.held();
        runs_.letGo(lines);
        std::unordered_set<uint32_t> said;
        for (const std::string& line : lines)
            if (!note(line)) said.insert(numberOf(line));
        if (said.size() < held) {
            for (uint32_t i = runFirst_; i < n; ++i)
                if (why(i) == kPending && !said.count(i)) decide(i, kRun);
            counted_.push_back({n - 1, runs_.counted().callback});
        }
        passed(lines);
        uint32_t who = 0;
        std::string name;
        double times = 0;
        members(record, [&](std::string_view field, std::string_view value) {
            if (field == "cb" || (field == "scope" && !who)) who = uint32_t(wholeNumber(value));
            else if (field == "target" && value.size() > 2) name = std::string(value.substr(1, value.size() - 2));
            else if (field == "args") members(firstElement(value), [&](std::string_view of, std::string_view count) { if (of == "n") std::from_chars(count.data(), count.data() + count.size(), times); });
        });
        left_[who] += uint64_t(times);
        if (!name.empty()) names_.try_emplace(who, name);
        looks_[n] |= kQuiet;
        decide(n, kShown);
        if (instants_.empty() || instants_.back().stamp != text.substr(0, text.find("] "))) instants_.push_back({n, std::string(text.substr(0, text.find("] ")))});
        return settle();
    }

    Event e;
    e.kind = eventKind(kind);
    if (kind == kSet || kind == kEnter || kind == kLeave) {
        members(record, [&](std::string_view name, std::string_view value) {
            if (name == "cb") e.callbackId = uint32_t(wholeNumber(value));
            else if (name == "target" && value.size() > 2) e.target = std::string(value.substr(1, value.size() - 2));
            else if (name == "member" || name == "member64") e.member = std::string(value);
            else if (name == "failed") e.failed = true;
            else if (name == "results") e.results.resize(1);
            else if (name == "msg" || name == "msg64") e.message = std::string(value.substr(0, 16));
            else if (name == "args" && kind == kSet) {
                e.args.resize(1);
                e.args[0].str = std::string(firstElement(value));
            } else if (name == "recv") {
                members(value, [&](std::string_view field, std::string_view of) {
                    if (field == "id") e.receiver.id = wholeNumber(of);
                    else if (field == "s" && onWindow(of)) looks_[n] |= kOnWindow;
                });
            }
        });
    }
    e.game = text.ends_with(" [game]");
    e.synthetic = text.ends_with(" [explorer]");
    looks_[n] |= work(kind, record);
    if (byLibrary(kind, record)) byLibrary_.insert(n);
    if (e.synthetic && !(looks_[n] & kWork) && idle(kind, text, record)) looks_[n] |= kWork;
    if (kind == kSet) looks_[n] |= kWrite;
    if (kind == kStart || kind == kEnd || kind == kLimit || kind == kHint || kind == kWindow || kind == kString || text.ends_with(" [explorer]")) looks_[n] |= kQuiet;

// leakd.fr
    std::string line = "[" + std::to_string(n) + "]";
    if (size_t close = text.find("] "); close != std::string_view::npos) line += text.substr(close + 1);
    else line += ' ', line += text;
    line += '\n';

    if (const std::string_view stamp = text.substr(0, text.find("] ")); instants_.empty() || instants_.back().stamp != stamp) instants_.push_back({n, std::string(stamp)});

    std::vector<rbx::log::repeats::Held> go;
    bool held = false;
    if (kind == kLimit || kind == kEnd) {
        hooked_.flush(go);
    } else {
        hooked_.tell(&gone_);
        held = hooked_.holds(e, line, go);
    }
    for (const auto& other : go) next(other.event, other.line);
    for (const std::string& other : gone_) {
        const uint32_t was = numberOf(other);
        looks_[was] |= kQuiet;
        decide(was, kHook);
    }
    gone_.clear();
    if (!held) next(e, line);
}

void Folds::next(const Event& e, const std::string& line) {
    const uint32_t n = numberOf(line);
    using K = rbx::log::Kind;
    std::vector<std::string> out;
    const auto shown = [&] {
        for (const Entered& handler : std::exchange(entered_, {})) later(handler.event, handler.text);
    };
    if (e.kind == K::Limit || e.kind == K::End) {
        shown();
        runs_.flush(out);
        passed(out);
        pass(line);
        return settle();
    }
    told_->see(line);
    told_->notes();
    if ((looks_[n] & kWork) && !((looks_[n] & kWords) && told_->due(line))) {
        looks_[n] |= kQuiet;
        decide(n, kOwn);
        return settle();
    }
    if (e.kind == K::Enter && (handlers_.count(e.callbackId) || (e.synthetic && !e.game)) && made_ >= rbx::log::repeats::Inner::kLarge) {
        entered_.push_back({n, e.callbackId, e, line});
        return;
    }
    if (e.kind == K::Leave && !entered_.empty() && entered_.back().callback == e.callbackId && !e.failed && e.results.empty()) {
        for (const uint32_t of : {entered_.back().line, n}) {
            looks_[of] |= kQuiet;
            decide(of, kOwn);
        }
        entered_.pop_back();
        return settle();
    }
    shown();
    if (byLibrary_.erase(n)) {
        looks_[n] |= kQuiet;
        decide(n, kOwn);
        return settle();
    }
    later(e, line);
}

// by Prostone
void Folds::later(const Event& e, const std::string& line) {
    const uint32_t n = numberOf(line);
    using K = rbx::log::Kind;
    std::vector<std::string> out;
    if (unchanged_.hides(e, line) && !told_->due(line)) {
        if (runs_.inFrame()) looks_[n] |= kQuiet;
        decide(n, kSame);
        return settle();
    }
    const bool frame = runs_.inFrame(), taken = runs_.add(e, line, out, false, lines_.repeats().counting().period != 0);
    if (const auto& counted = runs_.counted(); counted.any) {
        std::vector<uint32_t> said;
        for (const std::string& other : out)
            if (!note(other)) said.push_back(numberOf(other));
        for (uint32_t i = runFirst_, end = counted.before ? n : n + 1; i < end; ++i)
            if (why(i) == kPending && std::find(said.begin(), said.end(), i) == said.end()) decide(i, kRun);
        counted_.push_back({counted.before ? n - 1 : n, counted.callback});
        names_.try_emplace(counted.callback, counted.name);
    }
    if (taken) {
        if (e.kind == K::Enter && runs_.inFrame() && !names_.count(e.callbackId)) names_[e.callbackId] = e.target;
        if ((frame || runs_.inFrame()) && (e.kind == K::Enter || e.kind == K::Leave || e.kind == K::Get || e.kind == K::Set)) looks_[n] |= kQuiet;
        if (runs_.held() == 1) runFirst_ = n;
        if (!runs_.counted().any && e.kind == K::Leave && !out.empty() && !runs_.held() && numberOf(out.back()) != n) {
            joined_.push_back({n, numberOf(out.back())});
        }
        passed(out);
        return settle();
    }
    passed(out);
    pass(line);
    settle();
}

void Folds::passed(std::vector<std::string>& lines) {
    for (const std::string& line : lines)
        if (!note(line)) pass(line);
}

void Folds::pass(const std::string& line) {
    using rbx::log::repeats::Lines;
    std::string out;
    const uint32_t n = numberOf(line);
    lines_.add(line, out);
    if (lines_.joined() == Lines::Joined::BeforeIntoThis) joined_.push_back({fedBefore_, n});
    else if (lines_.joined() == Lines::Joined::ThisIntoBefore) joined_.push_back({n, fedBefore_});
    fedBefore_ = n;
    take(out);
}

// made by Prostone - leakd.fr
bool Folds::count(uint32_t before, Block& block) {
    bool any = false;
    for (uint32_t i = uint32_t(settled_); i < before; ++i) {
        if (why(i) != kPending || std::any_of(joined_.begin(), joined_.end(), [i](const auto& pair) { return pair.first == i; })) continue;
        decide(i, kBlock);
        if (!any && !block.rounds) block.first = i;
        block.last = i;
        any = true;
    }
    return any;
}

void Folds::take(std::string_view out) {
    Block passing;
    for (size_t at = 0; at < out.size();) {
        const size_t end = std::min(out.find('\n', at), out.size());
        const std::string_view line = out.substr(at, end - at);
        at = end + 1;
        if (note(line)) {
            if (line.ends_with(" so far")) continue;
            if (!blocks_.empty() && blocks_.back().serial) {
                blocks_.back().serial = 0;
                continue;
            }
            constexpr std::string_view kLast = "the last ";
            const size_t words = line.find(kLast), comma = line.find(", ");
            if (words == std::string_view::npos || comma == std::string_view::npos) continue;
            passing.period = std::max<size_t>(1, size_t(wholeNumber(line.substr(words + kLast.size()))));
            passing.rounds = wholeNumber(line.substr(comma + 2));
            passing.mode = line.ends_with("values aside") ? Mode::Loose : line.ends_with("or values") ? Mode::Reads : Mode::Exact;
            continue;
        }
        const uint32_t n = numberOf(line);
        if (n >= looks_.size()) continue;
        Block block;
        if (count(n, block)) {
            if (const auto going = lines_.repeats().counting(); !passing.rounds && going.period) {
                if (splitSerial_ != going.serial) splitRounds_ = 0;
                splitSerial_ = going.serial;
                passing.period = going.period;
                passing.mode = going.mode;
                passing.rounds = std::max<uint64_t>(1, going.rounds - splitRounds_);
                splitRounds_ = going.rounds;
                if (!blocks_.empty() && blocks_.back().serial == going.serial) {
                    blocks_.back().serial = 0;
                    blocks_.back().last = block.last;
                    passing.rounds = 0;
                }
            }
            if (passing.rounds) {
                passing.first = block.first;
                passing.last = block.last;
                blocks_.push_back(passing);
            }
            passing = {};
        } else if (!blocks_.empty() && blocks_.back().serial && blocks_.back().rounds && blocks_.back().serial == lines_.repeats().counting().serial) {
            blocks_.back().serial = 0;
            splitSerial_ = lines_.repeats().counting().serial;
            splitRounds_ = lines_.repeats().counting().rounds;
        }
        told_->done(out.substr(size_t(line.data() - out.data()), line.size() + 1));
        if (why(n) == kPending) {
            said_.clear();
            decide(n, questions_.hides(line, stampAt(n), said_) ? kAsked : kShown);
        }
    }
    const auto counting = lines_.repeats().counting();
    if (!counting.period || !counting.rounds) return;
    if (blocks_.empty() || blocks_.back().serial != counting.serial) {
        Block& block = blocks_.emplace_back();
        block.first = block.last = fedBefore_;
        block.serial = counting.serial;
        block.period = counting.period;
        block.mode = counting.mode;
    }
    Block& block = blocks_.back();
    const uint64_t rounds = counting.rounds - (counting.serial == splitSerial_ ? splitRounds_ : 0);
    if (block.rounds == rounds) return;
    const auto& waiting = lines_.repeats().waiting();
    count(waiting.empty() ? fedBefore_ + (lines_.holds() ? 0 : 1) : numberOf(waiting.front()), block);
    block.rounds = rounds;
}

// LeakD Env Logger
void Folds::finish() {
    std::vector<rbx::log::repeats::Held> go;
    hooked_.flush(go);
    for (const auto& other : go) next(other.event, other.line);
    for (const Entered& handler : std::exchange(entered_, {})) decide(handler.line, kShown);
    std::vector<std::string> lines;
    runs_.flush(lines);
    passed(lines);
    std::string out;
    lines_.finish(out);
    take(out);
    settle();
    for (size_t i = settled_; i < looks_.size(); ++i)
        if (why(i) == kPending) decide(i, kShown);
    settle();
}

std::string_view Folds::stampAt(uint32_t line) {
    size_t at = 0;
    while (at + 1 < instants_.size() && instants_[at + 1].line <= line) ++at;
    instants_.erase(instants_.begin(), instants_.begin() + ptrdiff_t(at));
    return instants_.front().stamp;
}

void Folds::news(uint32_t line) {
    news_.push_back(line);
    countedAt_ = counted_.size();
    left_.clear();
    onWindow_ = elsewhere_ = inBlocks_ = 0;
}

void Folds::settle() {
    if (!joined_.empty())
        std::erase_if(joined_, [&](const auto& pair) {
            const Why by = why(pair.second);
            if (by == kPending) return false;
            if (why(pair.first) == kPending) decide(pair.first, by);
            return true;
        });
    for (; settled_ < looks_.size(); ++settled_) {
        const uint32_t n = uint32_t(settled_);
        const uint8_t look = looks_[n];
        const Why reason = Why(look & kWhy);
        if (reason == kPending) return;
        if (look & kWrite) ++(look & kOnWindow ? onWindow_ : elsewhere_);
        if (reason == kShown) {
            rows_.push_back(n);
            if (!(look & kQuiet)) news(n);
            continue;
        }
        if (reason == kBlock) ++inBlocks_;
        if (!stretches_.empty() && stretches_.back().end == n) {
            if (++stretches_.back().end == stretches_.back().first + 2) rows_.back() |= kFold;
        } else {
            stretches_.push_back({n, n + 1});
            rows_.push_back(n);
        }
    }
}

// by LeakD
size_t Folds::newsAfter(size_t line) const {
    return size_t(news_.end() - std::upper_bound(news_.begin(), news_.end(), line, [](size_t value, uint32_t n) { return value < n; }));
}

const Folds::Stretch* Folds::at(size_t line) const {
    auto after = std::upper_bound(stretches_.begin(), stretches_.end(), line, [](size_t value, const Stretch& s) { return value < s.first; });
    return after != stretches_.begin() && line < (after - 1)->end ? &*(after - 1) : nullptr;
}

std::vector<Folds::Part> Folds::parts(const Stretch& stretch) const {
    std::vector<Part> out;
    auto counted = std::lower_bound(counted_.begin(), counted_.end(), stretch.first, [](const Counted& c, uint32_t line) { return c.line < line; });
    std::unordered_map<uint32_t, size_t> place;
    for (; counted != counted_.end() && counted->line < stretch.end; ++counted) {
        auto [it, added] = place.try_emplace(counted->callback, out.size());
        if (added) {
            Part& part = out.emplace_back();
            part.callback = counted->callback;
            if (auto name = names_.find(counted->callback); name != names_.end()) part.name = name->second;
        }
        ++out[it->second].times;
    }
    std::stable_sort(out.begin(), out.end(), [](const Part& a, const Part& b) { return a.times > b.times; });
    auto block = std::lower_bound(blocks_.begin(), blocks_.end(), stretch.first, [](const Block& b, uint32_t line) { return b.last < line; });
    for (; block != blocks_.end() && block->first < stretch.end; ++block) {
        if (!block->rounds) continue;
        Part& part = out.emplace_back();
        part.what = Part::Block;
        part.times = block->rounds;
        part.period = block->period;
        part.mode = block->mode;
    }
    if (out.empty()) {
        for (const auto [reason, what] : {std::pair{kSame, Part::Same}, std::pair{kAsked, Part::Asked}, std::pair{kOwn, Part::Own}, std::pair{kHook, Part::Hook}}) {
            uint64_t times = 0;
            for (uint32_t i = stretch.first; i < stretch.end; ++i) times += why(i) == reason;
            if (!times) continue;
            Part& part = out.emplace_back();
            part.what = what;
            part.times = times;
        }
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
Folds::Now Folds::now() const {
    Now out;
    out.news = news_.empty() ? 0 : news_.back();
    std::unordered_map<uint32_t, uint64_t> ran;
    for (size_t i = countedAt_; i < counted_.size(); ++i) ++ran[counted_[i].callback];
    for (const auto& [who, times] : left_) ran[who] += times;
    uint64_t most = 0;
    for (const auto& [callback, times] : ran)
        if (times > most || (times == most && callback < out.callback)) most = times, out.callback = callback;
    if (auto name = names_.find(out.callback); name != names_.end()) out.name = name->second;
    if (inBlocks_) out.left = Left::Loop;
    else if (most) out.left = elsewhere_ || !onWindow_ ? Left::Frames : Left::Animation;
    return out;
}

}
