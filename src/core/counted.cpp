// LeakD Env Logger - by Prostone - leakd.fr
#include "core/counted.h"

#include "core/repeats.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <cstdio>
#include <limits>

namespace rbx::log {
namespace {

using repeats::digit;
using repeats::mix;

constexpr double kFree = std::numeric_limits<double>::quiet_NaN();
constexpr size_t kLong = 2048;
constexpr size_t kFewEntries = 24;
constexpr size_t kMostEntries = 1024;
constexpr int kDeep = 6;
constexpr size_t kWays = 1000;
constexpr size_t kOwed = 10'000;
constexpr uint64_t kCallback = uint64_t(1) << 63;

bool hex(char c) { return digit(c) || ((c | 32) >= 'a' && (c | 32) <= 'f'); }
bool letter(char c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }

bool waits(std::string_view target) { return target == "task.wait" || target == "wait" || target.ends_with(":Wait"); }

double asNumber(uint64_t hash) { return double(hash >> 11); }

}

void Counted::text(uint64_t& h, std::string_view s, bool numbers) {
    if (s.size() > kLong) {
        if (numbers)
            number(asNumber(textHash(s)));
        s = s.substr(0, kLong / 4);
    }
    size_t i = 0;
    while (i < s.size()) {
        size_t next = i;
        do
            next = repeats::nextNumber(s, next);
        while (next < s.size() && !digit(s[next]) && ++next);
        if (next >= s.size())
            break;
        size_t from = next;
        while (from > i && hex(s[from - 1]))
            --from;
        if (!from || !letter(s[from - 1])) {
            size_t to = next;
            while (to < s.size() && (hex(s[to]) || s[to] == '-'))
                ++to;
            if (to - from >= 8 && (to == s.size() || !letter(s[to])) && std::any_of(s.begin() + ptrdiff_t(from), s.begin() + ptrdiff_t(to), letter)) {
                h = mix(mix(h, repeats::hashOf(s.substr(i, from - i))), 0xfe);
                if (numbers)
                    number(asNumber(textHash(s.substr(from, to - from))));
                i = to;
                continue;
            }
        }
        const bool minus = next > i && s[next - 1] == '-' && (next == 1 || s[next - 2] == ' ' || s[next - 2] == '(' || s[next - 2] == ',');
        size_t end = next;
        double value = 0, place = 0;
        for (; end < s.size(); ++end) {
            if (digit(s[end]))
                value = place ? value + (s[end] - '0') * place : value * 10 + (s[end] - '0'), place /= 10;
            else if (s[end] == '.' && !place && end + 1 < s.size() && digit(s[end + 1]))
                place = 0.1;
            else
                break;
        }
        if (end + 2 < s.size() && s[end] == 'e' && (s[end + 1] == '-' || s[end + 1] == '+') && digit(s[end + 2])) {
            int power = 0;
            const bool down = s[end + 1] == '-';
            for (end += 2; end < s.size() && digit(s[end]) && power < 1000; ++end)
                power = power * 10 + (s[end] - '0');
            value *= std::pow(10.0, down ? -power : power);
        }
        h = mix(mix(h, repeats::hashOf(s.substr(i, next - minus - i))), '#');
        if (numbers)
            number(minus ? -value : value);
        i = end;
    }
    h = mix(h, repeats::hashOf(s.substr(i)));
}

// by LeakD - leakd.fr
void Counted::value(uint64_t& h, const Value& v, int depth, bool numbers, bool objects) {
    using T = Value::Type;
    h = mix(h, uint64_t(v.type) + 1);
    switch (v.type) {
    case T::Nil: break;
    case T::Number:
        if (numbers)
            number(v.number);
        break;
    case T::String: text(h, v.str, numbers); break;
    case T::Buffer:
        if (numbers)
            number(double(v.length));
        break;
    case T::Table: {
        Entries::Held* held = v.entries.held();
        const bool few = v.entries.size() <= kFewEntries;
        if (objects && held && held->recurring && !few && held->words) {
            h = mix(h, held->words);
            break;
        }
        uint64_t inside = v.entries.size() + 1;
        size_t left = kMostEntries;
        if (depth < kDeep)
            for (const auto& [key, item] : v.entries.list()) {
                if (!left--)
                    break;
                value(inside, key, depth + 1, numbers && few, objects);
                value(inside, item, depth + 1, numbers && few, objects);
            }
        if (objects && held && held->recurring && !few)
            held->words = uint32_t(inside) | 1;
        h = mix(h, objects && held && held->recurring && !few ? held->words : inside);
        break;
    }
    case T::Function:
        text(h, v.text, false);
        if (!v.str.empty())
            text(h, v.str, false);
        break;
    case T::Datatype:
        if (std::string_view s = v.text; s.starts_with("Color3.fromRGB(")) {
            h = mix(h, repeats::hashOf("Color3.new"));
            text(h, s.substr(14), numbers);
            break;
        }
        [[fallthrough]];
    default:
        if (objects || (v.type != T::Instance && v.type != T::Userdata && v.type != T::Signal))
            text(h, v.text, numbers);
    }
}

// leakd.fr
Counted::Shape Counted::shape(const Event& e) {
    Shape out;
    uint64_t h = uint64_t(e.kind) * 4 + e.failed * 2 + e.detached;
    const std::string_view target = e.target;
    out.deed = mix(h, repeats::hashOf(e.member.empty() ? target.substr(target.find_last_of(".:") + 1) : std::string_view(e.member)));
    out.asks = e.kind == Kind::Get || (e.kind == Kind::Call && repeats::onlyLooks(e.member));
    if (target.empty())
        text(h, e.receiver.text);
    text(h, target);
    text(h, e.member);
    const bool said = e.kind == Kind::Output || e.kind == Kind::Error;
    if (said) {
        text(h, e.message, false);
        number(asNumber(textHash(e.message)));
    } else {
        text(h, e.message);
    }
    if ((e.kind == Kind::Enter || e.kind == Kind::Leave || e.kind == Kind::Disconnect) && e.callbackId)
        number(e.callbackId);
    const bool frame = e.kind == Kind::Enter && repeats::frameSignal(target), waited = e.kind == Kind::Return && waits(target);
    const auto all = [&](const std::vector<Value>& values, bool times) {
        h = mix(h, values.size());
        for (const Value& v : values)
            if (times && v.type == Value::Type::Number)
                number(kFree);
            else
                value(h, v, 0, !said);
    };
    all(e.args, frame);
    all(e.results, waited);
    out.words = h;
    return out;
}

uint64_t Counted::loosely(const Event& e) {
    uint64_t h = mix(uint64_t(e.kind) * 2 + e.failed, e.args.size());
    text(h, e.receiver.type == Value::Type::Nil || e.member.empty() ? e.target : e.member, false);
    text(h, e.message, false);
    for (const Value& v : e.args)
        value(h, v, 0, false, false);
    for (const Value& v : e.results)
        if (e.kind == Kind::Leave || v.type == Value::Type::Boolean)
            value(h, v, 0, false, false);
        else
            h = mix(h, uint64_t(v.type));
    return h;
}

// by Prostone
bool Counted::always(const Event& e) {
    return e.kind == Kind::Http || e.kind == Kind::Load || e.kind == Kind::Hint || e.kind == Kind::Use || e.kind == Kind::String || e.kind == Kind::Limit;
}

bool Counted::alike(Way& way) {
    const size_t n = numbers_.size();
    if (way.last.size() != n) {
        const bool first = !way.rounds;
        way.last = numbers_;
        way.step.assign(n, 0);
        ++way.rounds;
        return first;
    }
    bool out = true;
    for (size_t i = 0; i < n; ++i) {
        const double now = numbers_[i], step = now - way.last[i];
        if (now == way.last[i] || (std::isnan(now) && std::isnan(way.last[i])))
            continue;
        if (!(std::abs(step - way.step[i]) <= 1e-6 * std::max(1.0, std::abs(now)))) {
            out = false;
            way.step[i] = step;
        }
        way.last[i] = now;
    }
    ++way.rounds;
    if (!out)
        ++way.jumps;
    return out && way.jumps < kJumps;
}

void Counted::note(const Value& v) {
    if (v.id && v.type != Value::Type::String)
        known_.insert(v.id);
}

void Counted::owed(uint64_t id, std::vector<Event>& out) {
    const auto it = owed_.find(id);
    if (it == owed_.end())
        return;
    Event e = std::move(it->second);
    owed_.erase(it);
    write(std::move(e), out);
}

void Counted::owedBy(const Value& v, std::vector<Event>& out) {
    if (v.id && v.type != Value::Type::String && !known_.count(v.id))
        owed(v.id, out);
    if (v.type == Value::Type::Table && !v.entries.empty())
        for (const auto& [key, item] : v.entries.list())
            if (item.id && item.type != Value::Type::String && !known_.count(item.id))
                owed(item.id, out);
}

// made by Prostone - leakd.fr
void Counted::write(Event&& e, std::vector<Event>& out) {
    if (!owed_.empty()) {
        owedBy(e.receiver, out);
        for (const Value& v : e.args)
            owedBy(v, out);
        if (e.callbackId)
            owed(kCallback | e.callbackId, out);
        if (e.scope && e.scope != e.callbackId)
            owed(kCallback | e.scope, out);
    }
    if (e.kind == Kind::Return && !asked_.empty())
        if (const auto it = asked_.find(e.scope); it != asked_.end()) {
            if (it->second.seq == e.seq)
                out.push_back(std::move(it->second));
            asked_.erase(it);
        }
    note(e.receiver);
    for (const std::vector<Value>* values : {&e.args, &e.results})
        for (const Value& v : *values)
            note(v);
    out.push_back(std::move(e));
}

void Counted::leave(Event&& e) {
    const auto owe = [&](uint64_t id, Event&& event) {
        if (owed_.size() >= kOwed)
            for (; !owing_.empty() && owed_.size() >= kOwed; owing_.pop_front())
                owed_.erase(owing_.front());
        if (owed_.insert_or_assign(id, std::move(event)).second)
            owing_.push_back(id);
    };
    if (e.kind != Kind::Call && e.kind != Kind::Connect && e.kind != Kind::Hook)
        return;
    if (e.callbackId)
        return owe(kCallback | e.callbackId, std::move(e));
    for (const Value& v : e.results)
        if (v.id && (v.type == Value::Type::Instance || v.type == Value::Type::Userdata) && !known_.count(v.id))
            return owe(v.id, std::move(e));
    if (e.kind == Kind::Call && e.results.empty() && e.seq && !e.failed && !waits(e.target) && asked_.size() < kOwed)
        asked_.insert_or_assign(e.scope, std::move(e));
}

void Counted::tell(Own& own, double time, std::vector<Event>& out) {
    if (!own.left)
        return;
    Event e;
    e.kind = Kind::Repeat;
    e.time = time;
    e.callbackId = own.callback;
    e.scope = own.scope;
    e.target = own.target;
    for (const double n : {double(own.left), own.since, double(own.size)}) {
        Value& v = e.args.emplace_back();
        v.type = Value::Type::Number;
        v.number = n;
    }
    own.left = 0;
    out.push_back(std::move(e));
}

// LeakD Env Logger
void Counted::begins(const Turn& turn) {
    if (depth_++)
        return;
    turn_ = turn;
    if (!turn.place)
        return;
    if (places_.size() >= kKept || owns_.size() >= kKept)
        if (!places_.count(turn.place) || !owns_.count(mix(turn.place, turn.callback ? turn.callback : turn.scope))) {
            turn_.place = 0;
            return;
        }
    place_ = &places_[turn.place];
    const auto [own, fresh] = owns_.try_emplace(mix(turn.place, turn.callback ? turn.callback : turn.scope));
    own_ = &own->second;
    if (fresh) {
        own_->callback = turn.callback;
        own_->scope = turn.scope;
        own_->order = ++order_;
        ++place_->owners;
        if (!turn.callback)
            threads_[turn.scope].push_back(own_);
    }
    few_ = place_->rounds >= kAlike && (own_->rounds >= kEach || place_->owners >= kMany);
    writing_ = (own_->rounds < kEach || (own_->rounds < kFirst && own_->events < kFirstEvents)) && !few_;
}

void Counted::tellAll(std::vector<Event>& out, double time) {
    if (!own_->callback && (own_->left || !own_->rounds))
        for (Own* other : threads_[own_->scope])
            tell(*other, time, out);
    tell(*own_, time, out);
}

void Counted::let(std::vector<Event>& out, double time) {
    writing_ = true;
    tellAll(out, time);
    for (Event& e : held_)
        write(std::move(e), out);
    held_.clear();
}

bool Counted::fresh(const Shape& s) const {
    return own_->events < (s.asks ? kPlenty : kMuch) ? !place_->words.count(s.words) : !place_->deeds.count(s.deed);
}

// by LeakD
void Counted::take(Event&& e, std::vector<Event>& out) {
    const bool over = e.kind == Kind::End || e.kind == Kind::Window;
    if (over || e.kind == Kind::Limit)
        close(e.time, over, out);
    if (!depth_ || !turn_.place)
        return write(std::move(e), out);
    if (e.kind == Kind::Enter && !size_ && own_->callback && e.callbackId == own_->callback && own_->target.empty())
        own_->target = e.target;
    if (within(e, out))
        return;
    const Shape s = shape(e);
    shapes_.push_back(s);
    way_ = mix(way_, s.words);
    if (!size_++ && writing_)
        tellAll(out, e.time);
    goesOn(std::move(e), s, out);
}

void Counted::goesOn(Event&& e, const Shape& s, std::vector<Event>& out) {
    if (!writing_) {
        if (!always(e) && !fresh(s) && held_.size() < kHeld) {
            held_.push_back(std::move(e));
            return;
        }
        let(out, e.time);
    }
    write(std::move(e), out);
}

bool Counted::within(Event& e, std::vector<Event>& out) {
    if (e.kind == Kind::Enter && e.callbackId && size_ && e.callbackId != turn_.callback)
        inside_.push_back({e.callbackId, 0, false, {}});
    if (inside_.empty())
        return false;
    Inside& now = inside_.back();
    now.kind = mix(now.kind, loosely(e));
    now.always = now.always || always(e);
    const bool over = e.kind == Kind::Leave && e.callbackId == now.callback;
    now.events.push_back(std::move(e));
    if (over)
        leaves(out);
    else if (++heldInside_ > kHeld)
        unfold(out);
    return true;
}

// Discord: prostone_hel - leakd.fr
void Counted::leaves(std::vector<Event>& out) {
    Inside run = std::move(inside_.back());
    inside_.pop_back();
    if (inside_.empty())
        heldInside_ = 0;
    const uint64_t kind = mix(run.kind, run.callback);
    const bool full = kinds_.size() >= kKept && !kinds_.count(kind);
    unsigned& written = full ? kinds_[0] : kinds_[kind];
    const bool more = run.always || full || written < (run.events.front().target.starts_with("game.__") ? kHooked : kFirst);
    written += more;
    if (!inside_.empty()) {
        Inside& around = inside_.back();
        around.kind = mix(around.kind, run.kind);
        around.always = around.always || run.always;
    }
    if (!more) {
        Own& hook = hooks_[run.callback];
        if (!hook.order) {
            hook.callback = run.callback;
            hook.target = run.events.front().target;
            hook.order = ++order_;
        }
        if (!hook.left++)
            hook.since = run.events.front().time;
        hook.size = run.events.size();
        for (Event& e : run.events)
            leave(std::move(e));
    } else if (!inside_.empty()) {
        Inside& around = inside_.back();
        around.events.insert(around.events.end(), std::make_move_iterator(run.events.begin()), std::make_move_iterator(run.events.end()));
    }
    if (!inside_.empty())
        return;
    const Shape s{kind, kind, true};
    shapes_.push_back(s);
    way_ = mix(way_, kind);
    ++size_;
    if (more)
        for (Event& e : run.events)
            goesOn(std::move(e), s, out);
}

void Counted::unfold(std::vector<Event>& out) {
    std::vector<Event> all;
    for (Inside& run : inside_)
        all.insert(all.end(), std::make_move_iterator(run.events.begin()), std::make_move_iterator(run.events.end()));
    inside_.clear();
    heldInside_ = 0;
    for (Event& e : all) {
        const Shape s = shape(e);
        shapes_.push_back(s);
        way_ = mix(way_, s.words);
        ++size_;
        goesOn(std::move(e), s, out);
    }
}

// by LeakD - leakd.fr
void Counted::ends(double time, std::vector<Event>& out) {
    if (--depth_)
        return;
    if (turn_.place)
        unfold(out);
    if (!turn_.place || !size_) {
        place_ = nullptr, own_ = nullptr;
        return;
    }
    Own& own = *own_;
    if (own.ways.size() >= kWays && !own.ways.count(way_))
        own.ways.clear();
    const bool jumped = !alike(own.ways[way_]);
    const unsigned turned = own.way != way_ ? ++own.turns[mix(own.way, way_)] : kFirst + 1;
    own.way = way_;
    if (own.turns.size() > kKept)
        own.turns.clear();
    if (!writing_ && !few_ && ((turned <= kFirst && own.events < kTurned) || (jumped && own.moved < kMoved && own.movedEvents < kMovedEvents)))
        let(out, time);
    if (writing_) {
        ++own.rounds;
        ++place_->rounds;
        own.events += size_;
        if (jumped)
            ++own.moved, own.movedEvents += size_;
        for (const Shape& s : shapes_)
            if (place_->words.size() < kKept) {
                place_->words.insert(s.words);
                place_->deeds.insert(s.deed);
            }
    } else {
        if (!own.left++)
            own.since = held_.front().time;
        own.size = size_;
        for (Event& e : held_)
            leave(std::move(e));
        held_.clear();
        if (own.left == own.limit) {
            own.limit *= 10;
            tell(own, time, out);
        }
    }
    shapes_.clear();
    numbers_.clear();
    way_ = 0;
    size_ = 0;
    place_ = nullptr, own_ = nullptr;
}

// leakd.fr
void Counted::stop(std::vector<Event>& out) {
    if (depth_ && turn_.place)
        unfold(out);
    if (!held_.empty())
        let(out, held_.back().time);
}

void Counted::close(double time, bool over, std::vector<Event>& out) {
    if (depth_ && turn_.place) {
        unfold(out);
        if (!writing_)
            let(out, time);
    }
    if (!over)
        return;
    std::vector<Own*> all;
    for (auto& [_, own] : owns_)
        if (own.left)
            all.push_back(&own);
    for (auto& [_, hook] : hooks_)
        if (hook.left)
            all.push_back(&hook);
    std::sort(all.begin(), all.end(), [](const Own* a, const Own* b) { return a->order < b->order; });
    for (Own* own : all)
        tell(*own, time, out);
}

}
