// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/draco.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace rbx::services::draco {
namespace {

struct Damaged {};

void need(bool ok) {
    if (!ok)
        throw Damaged{};
}

class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    std::string_view take(uint64_t n) {
        need(n <= data_.size() - at_);
        at_ += size_t(n);
        return data_.substr(at_ - size_t(n), size_t(n));
    }
    template <class T>
    T raw() {
        T v;
        std::memcpy(&v, take(sizeof v).data(), sizeof v);
        return v;
    }
    uint8_t byte() { return raw<uint8_t>(); }
    uint64_t varint() {
        uint64_t v = 0;
        for (int shift = 0;; shift += 7) {
            need(shift < 64);
            const uint8_t b = byte();
            v |= uint64_t(b & 127) << shift;
            if (!(b & 128))
                return v;
        }
    }
    uint32_t count(uint64_t most) {
        const uint64_t v = varint();
        need(v <= most);
        return uint32_t(v);
    }
    std::string_view rest() const { return data_.substr(at_); }

// LeakD Env Logger
private:
    std::string_view data_;
    size_t at_ = 0;
};

class Bits {
public:
    explicit Bits(std::string_view data) : data_(data) {}
    uint32_t read(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++at_) {
            need(at_ / 8 < data_.size());
            v |= uint32_t(uint8_t(data_[at_ / 8]) >> (at_ % 8) & 1) << i;
        }
        return v;
    }
    size_t bytes() const { return (at_ + 7) / 8; }

private:
    std::string_view data_;
    size_t at_ = 0;
};

class Ans {
public:
    Ans() = default;
    Ans(std::string_view data, uint32_t base) : data_(data), base_(base) {
        need(!data.empty());
        const size_t bytes = size_t(uint8_t(data.back()) >> 6) + 1;
        need(bytes <= data.size());
        at_ = data.size() - bytes;
        for (size_t i = 0; i < bytes; ++i)
            state_ |= uint32_t(uint8_t(data[at_ + i])) << (8 * i);
        state_ &= (1u << (8 * bytes - 2)) - 1;
        state_ += base;
        need(state_ < base * 256);
    }
    bool bit(uint8_t zero) {
        refill();
        const uint32_t p = 256u - zero, quotient = state_ / 256, rest = state_ % 256, below = quotient * p;
        const bool one = rest < p;
        state_ = one ? below + rest : state_ - below - p;
        return one;
    }
    void refill() {
        while (state_ < base_ && at_ > 0)
            state_ = state_ * 256 + uint8_t(data_[--at_]);
    }
    uint32_t state() const { return state_; }
    void set(uint32_t state) { state_ = state; }

// by LeakD
private:
    std::string_view data_;
    size_t at_ = 0;
    uint32_t state_ = 0, base_ = 0;
};

class AnsBits {
public:
    explicit AnsBits(Reader& in) {
        zero_ = in.byte();
        const std::string_view data = in.take(in.varint());
        ans_ = Ans(data, 4096);
    }
    bool next() { return ans_.bit(zero_); }

private:
    uint8_t zero_ = 0;
    Ans ans_;
};

class Symbols {
public:
    Symbols(Reader& in, int precision) : precision_(1u << precision) {
        const uint32_t n = in.count(1u << 20);
        symbols_.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            const uint8_t data = in.byte();
            const int token = data & 3;
            if (token == 3) {
                need(i + (data >> 2) < n);
                i += data >> 2;
                continue;
            }
            uint32_t p = data >> 2;
            for (int b = 0; b < token; ++b)
                p |= uint32_t(in.byte()) << (8 * (b + 1) - 2);
            symbols_[i].share = p;
        }
        if (n) {
            uint32_t sum = 0;
            of_.reserve(precision_);
            for (uint32_t i = 0; i < n; ++i) {
                symbols_[i].before = sum;
                need(symbols_[i].share <= precision_ - sum);
                sum += symbols_[i].share;
                of_.resize(sum, i);
            }
            need(sum == precision_);
        }
        ans_ = Ans(in.take(in.varint()), precision_ * 4);
    }
    uint32_t next() {
        need(!of_.empty());
        ans_.refill();
        const uint32_t quotient = ans_.state() / precision_, rest = ans_.state() % precision_, symbol = of_[rest];
        ans_.set(quotient * symbols_[symbol].share + rest - symbols_[symbol].before);
        return symbol;
    }

// Discord: prostone_hel - leakd.fr
private:
    struct Symbol {
        uint32_t share = 0, before = 0;
    };
    uint32_t precision_;
    std::vector<Symbol> symbols_;
    std::vector<uint32_t> of_;
    Ans ans_;
};

std::vector<uint32_t> readSymbols(Reader& in, size_t count, int components) {
    std::vector<uint32_t> out;
    if (!count)
        return out;
    out.reserve(count);
    if (const uint8_t scheme = in.byte(); scheme == 0) {
        Symbols lengths(in, 12);
        Bits bits(in.rest());
        while (out.size() < count) {
            const uint32_t length = lengths.next();
            need(length <= 32);
            for (int c = 0; c < components; ++c)
                out.push_back(bits.read(int(length)));
        }
        in.take(bits.bytes());
    } else {
        need(scheme == 1);
        const int longest = in.byte();
        need(longest >= 1 && longest <= 18);
        Symbols symbols(in, std::clamp(3 * longest / 2, 12, 20));
        while (out.size() < count)
            out.push_back(symbols.next());
    }
    return out;
}

constexpr int kNone = -1;
int next(int corner) { return corner < 0 ? corner : corner % 3 == 2 ? corner - 2 : corner + 1; }
int previous(int corner) { return corner < 0 ? corner : corner % 3 == 0 ? corner + 2 : corner - 1; }

struct Corners {
    std::vector<int> opposite, vertex;
    std::vector<int> leftMost;

    int across(int c) const { return c < 0 ? kNone : opposite[size_t(c)]; }
    int swingLeft(int c) const { return next(across(next(c))); }
    int swingRight(int c) const { return previous(across(previous(c))); }
    int left(int c) const { return across(previous(c)); }
    int right(int c) const { return across(next(c)); }
    int at(int c) const { return vertex[size_t(c)]; }
    bool open(int v) const { return leftMost[size_t(v)] < 0 || swingLeft(leftMost[size_t(v)]) < 0; }
    void join(int a, int b) { opposite[size_t(a)] = b, opposite[size_t(b)] = a; }
};

// by LeakD - leakd.fr
struct Layout {
    const Corners* corners = nullptr;
    std::vector<int> cornerOf;
    std::vector<int> valueOf;

    void visited(int vertex, int corner) {
        valueOf[size_t(vertex)] = int(cornerOf.size());
        cornerOf.push_back(corner);
    }
};

class Walk {
public:
    Walk(const Corners& corners, Layout& out) : corners_(corners), out_(out), faces_(corners.vertex.size() / 3), vertices_(corners.leftMost.size()) {
        out.corners = &corners;
        out.valueOf.assign(vertices_.size(), kNone);
    }

    void depthFirst() {
        for (size_t f = 0; f < faces_.size(); ++f) {
            if (faces_[f])
                continue;
            std::vector<int> stack{int(3 * f)};
            meet(next(stack[0])), meet(previous(stack[0]));
            while (!stack.empty()) {
                int c = stack.back();
                if (seen(c)) {
                    stack.pop_back();
                    continue;
                }
                for (;;) {
                    faces_[size_t(c / 3)] = true;
                    if (const int v = corners_.at(c); !vertices_[size_t(v)]) {
                        const bool open = corners_.open(v);
                        meet(c);
                        if (!open) {
                            c = corners_.right(c);
                            need(c >= 0);
                            continue;
                        }
                    }
                    const int right = corners_.right(c), left = corners_.left(c);
                    if (seen(right) && seen(left)) {
                        stack.pop_back();
                        break;
                    }
                    if (seen(right)) {
                        c = left;
                    } else if (seen(left)) {
                        c = right;
                    } else {
                        stack.back() = left;
                        stack.push_back(right);
                        break;
                    }
                }
            }
        }
    }

// leakd.fr
    void byDegree() {
        std::vector<int> degree(vertices_.size(), 0);
        std::vector<int> stacks[3];
        for (size_t f = 0; f < faces_.size(); ++f) {
            const int first = int(3 * f);
            if (faces_[f])
                continue;
            size_t best = 0;
            stacks[0].push_back(first);
            meet(next(first)), meet(previous(first)), meet(first);
            const auto pop = [&] {
                for (size_t i = best; i < 3; ++i)
                    if (!stacks[i].empty()) {
                        const int c = stacks[i].back();
                        stacks[i].pop_back();
                        best = i;
                        return c;
                    }
                return kNone;
            };
            const auto priority = [&](int c) -> size_t {
                const size_t v = size_t(corners_.at(c));
                return vertices_[v] ? 0 : ++degree[v] > 1 ? 1 : 2;
            };
            const auto push = [&](int c, size_t p) {
                stacks[p].push_back(c);
                best = std::min(best, p);
            };
            for (int c; (c = pop()) >= 0;) {
                if (seen(c))
                    continue;
                for (;;) {
                    faces_[size_t(c / 3)] = true;
                    meet(c);
                    const int right = corners_.right(c), left = corners_.left(c);
                    const bool rightSeen = seen(right);
                    if (!seen(left)) {
                        const size_t p = priority(left);
                        if (rightSeen && p <= best) {
                            c = left;
                            continue;
                        }
                        push(left, p);
                    }
                    if (!rightSeen) {
                        const size_t p = priority(right);
                        if (p <= best) {
                            c = right;
                            continue;
                        }
                        push(right, p);
                    }
                    break;
                }
            }
        }
    }

// by Prostone
private:
    bool seen(int corner) const { return corner < 0 || faces_[size_t(corner / 3)]; }
    void meet(int corner) {
        const int v = corners_.at(corner);
        need(v >= 0);
        if (!vertices_[size_t(v)]) {
            vertices_[size_t(v)] = true;
            out_.visited(v, corner);
        }
    }

    const Corners& corners_;
    Layout& out_;
    std::vector<bool> faces_, vertices_;
};

struct Described {
    uint32_t id = 0;
    int type = 0, kind = 0, components = 0, coding = 0;
    int data = 0;
    std::vector<int32_t> whole;
    std::vector<float> values;
    bool read = true;
};

class File {
public:
    File(std::string_view bytes, uint32_t most, Mesh& out) : in_(bytes), most_(most), out_(out) {}

    void read() {
        need(in_.take(5) == "DRACO");
        const int major = in_.byte(), minor = in_.byte(), geometry = in_.byte(), method = in_.byte();
        need(major == 2 && minor == 2 && geometry == 1 && method <= 1);
        if (in_.raw<uint16_t>() & 0x8000) {
            for (uint32_t n = in_.count(256); n; --n)
                in_.varint(), skipNotes(0);
            skipNotes(0);
        }
        out_.inOrder = method == 0;
        if (method == 0)
            listed();
        else
            edgeBreaker();
        attributes(method == 1);
    }

// made by Prostone - leakd.fr
private:
    Reader in_;
    const uint32_t most_;
    Mesh& out_;
    Corners corners_;
    std::vector<Corners> seamed_;
    std::vector<std::vector<bool>> seams_;
    std::vector<int> pointOf_;
    size_t total_ = 0;

    void skipNotes(int depth) {
        need(depth < 16);
        for (uint32_t n = in_.count(4096); n; --n)
            in_.take(in_.byte()), in_.take(in_.varint());
        for (uint32_t n = in_.count(4096); n; --n)
            in_.take(in_.byte()), skipNotes(depth + 1);
    }

    void listed() {
        const uint32_t faces = in_.count(most_);
        out_.points = in_.count(most_);
        const int method = in_.byte();
        out_.faces.resize(faces);
        if (method == 0) {
            const std::vector<uint32_t> steps = readSymbols(in_, size_t(faces) * 3, 1);
            int64_t last = 0;
            for (size_t i = 0; i < steps.size(); ++i) {
                const int64_t step = steps[i] >> 1;
                last += steps[i] & 1 ? -step : step;
                need(last >= 0 && last < int64_t(out_.points));
                out_.faces[i / 3][i % 3] = uint32_t(last);
            }
            return;
        }
        need(method == 1);
        for (auto& face : out_.faces)
            for (uint32_t& i : face) {
                i = out_.points < 256 ? in_.byte() : out_.points < 1u << 16 ? in_.raw<uint16_t>() : out_.points < 1u << 21 ? uint32_t(in_.varint()) : in_.raw<uint32_t>();
                need(i < out_.points);
            }
    }

    void edgeBreaker() {
        enum { C = 0, S = 1, L = 3, R = 5, E = 7 };
        const int traversal = in_.byte();
        need(traversal == 0 || traversal == 2);
        const uint32_t vertices = in_.count(most_), faces = in_.count(most_);
        const int groups = int(in_.raw<uint8_t>());
        need(groups <= 16);
        const uint32_t symbols = in_.count(faces), splits = in_.count(symbols);
        need(vertices <= faces * 3);
        const size_t mostVertices = size_t(vertices) + splits;

// LeakD Env Logger
        struct Split {
            uint32_t source, split;
            bool right;
        };
        std::vector<Split> events(in_.count(faces));
        uint32_t last = 0;
        for (Split& e : events) {
            const uint64_t source = last + in_.varint(), back = in_.varint();
            need(source < symbols && back <= source);
            e.source = last = uint32_t(source);
            e.split = uint32_t(source - back);
        }
        if (!events.empty()) {
            Bits bits(in_.rest());
            for (Split& e : events)
                e.right = bits.read(1) != 0;
            in_.take(bits.bytes());
        }

        Bits plain(traversal == 0 ? in_.take(in_.varint()) : std::string_view());
        AnsBits starts(in_);
        std::vector<AnsBits> seamBits;
        for (int g = 0; g < groups; ++g)
            seamBits.emplace_back(in_);
        std::vector<uint32_t> contexts[6];
        std::vector<int> valence;
        int context = kNone;
        if (traversal == 2) {
            valence.assign(mostVertices, 0);
            for (std::vector<uint32_t>& symbolsOf : contexts)
                symbolsOf = readSymbols(in_, in_.count(symbols), 1);
        }

        corners_.opposite.assign(size_t(faces) * 3, kNone);
        corners_.vertex.assign(size_t(faces) * 3, kNone);
        std::vector<int>& leftMost = corners_.leftMost;
        std::vector<bool> hole(mostVertices, true);
        std::vector<int> active;
        std::unordered_map<uint32_t, int> later;
        const auto add = [&](int corner) {
            need(leftMost.size() < mostVertices);
            corners_.vertex[size_t(corner)] = int(leftMost.size());
            leftMost.push_back(corner);
        };
        const auto put = [&](int corner, int vertex) { corners_.vertex[size_t(corner)] = vertex; };
        uint64_t turns = 0;
        const auto isOpen = [&](int corner) { return corner >= 0 && corners_.opposite[size_t(corner)] < 0; };

// by LeakD
        for (uint32_t s = 0; s < symbols; ++s) {
            int symbol;
            if (traversal == 0) {
                symbol = int(plain.read(1));
                if (symbol)
                    symbol |= int(plain.read(2)) << 1;
            } else if (context < 0) {
                symbol = E;
            } else {
                static constexpr int kSymbol[] = {C, S, L, R, E};
                need(!contexts[context].empty() && contexts[context].back() < 5);
                symbol = kSymbol[contexts[context].back()];
                contexts[context].pop_back();
            }
            const int corner = int(3 * s);
            bool mayWait = false;
            if (symbol == E) {
                add(corner), add(corner + 1), add(corner + 2);
                active.push_back(corner);
                mayWait = true;
            } else {
                need(!active.empty());
                int a = active.back();
                if (symbol == S) {
                    const int b = active.back();
                    active.pop_back();
                    if (const auto it = later.find(s); it != later.end())
                        active.push_back(it->second);
                    need(!active.empty());
                    a = active.back();
                    need(a != b && isOpen(a) && isOpen(b));
                    corners_.join(a, corner + 2), corners_.join(b, corner + 1);
                    const int p = corners_.at(previous(a)), before = corners_.at(previous(b));
                    put(corner, p), put(corner + 1, corners_.at(next(a))), put(corner + 2, before);
                    leftMost[size_t(before)] = corner + 2;
                    int n = next(b);
                    const int gone = corners_.at(n), first = n;
                    need(gone != p);
                    if (traversal == 2)
                        valence[size_t(p)] += valence[size_t(gone)];
                    leftMost[size_t(p)] = leftMost[size_t(gone)];
                    do {
                        put(n, p);
                        n = corners_.swingLeft(n);
                        need(n != first && ++turns < 100'000 + 64ull * faces);
                    } while (n >= 0);
                    leftMost[size_t(gone)] = kNone;
                } else if (symbol == C) {
                    const int x = corners_.at(next(a));
                    const int b = next(leftMost[size_t(x)]);
                    need(b >= 0 && a != b && isOpen(a) && isOpen(b));
                    const int before = corners_.at(previous(a)), after = corners_.at(next(b));
                    need(x != before && x != after);
                    corners_.join(a, corner + 1), corners_.join(b, corner + 2);
                    put(corner, x), put(corner + 1, after), put(corner + 2, before);
                    leftMost[size_t(before)] = corner + 2;
                    hole[size_t(x)] = false;
                } else {
                    need(symbol == L || symbol == R);
                    need(isOpen(a));
                    const int across = symbol == R ? corner + 2 : corner + 1, l = symbol == R ? corner + 1 : corner, r = symbol == R ? corner : corner + 2;
                    corners_.join(across, a);
                    add(across);
                    const int right = corners_.at(previous(a));
                    put(r, right);
                    leftMost[size_t(right)] = r;
                    put(l, corners_.at(next(a)));
                    mayWait = true;
                }
                active.back() = corner;
            }
            if (traversal == 2) {
                const auto more = [&](int c, int by) { valence[size_t(corners_.at(c))] += by; };
                more(corner + 1, symbol == L || symbol == E ? 2 : 1);
                more(corner + 2, symbol == R || symbol == E ? 2 : 1);
                if (symbol != C && symbol != S)
                    more(corner, symbol == E ? 2 : 1);
                context = std::clamp(valence[size_t(corners_.at(corner + 1))], 2, 7) - 2;
            }
            if (mayWait) {
                const uint32_t mine = symbols - s - 1;
                for (; !events.empty() && events.back().source == mine; events.pop_back())
                    later[symbols - events.back().split - 1] = events.back().right ? next(active.back()) : previous(active.back());
            }
        }

// Discord: prostone_hel - leakd.fr
        uint32_t made = symbols;
        for (; !active.empty(); active.pop_back()) {
            if (!starts.next())
                continue;
            need(made < faces);
            const int a = active.back(), n = corners_.at(next(a)), b = next(leftMost[size_t(n)]);
            need(b >= 0);
            const int x = corners_.at(next(b)), c = next(leftMost[size_t(x)]);
            need(c >= 0 && a != b && a != c && b != c && isOpen(a) && isOpen(b) && isOpen(c));
            const int p = corners_.at(next(c)), corner = int(3 * made++);
            corners_.join(corner, a), corners_.join(corner + 1, b), corners_.join(corner + 2, c);
            put(corner, x), put(corner + 1, p), put(corner + 2, n);
            hole[size_t(x)] = hole[size_t(p)] = hole[size_t(n)] = false;
        }
        need(made == faces);

        for (size_t v = 0; v < leftMost.size(); ++v)
            if (hole[v] && leftMost[v] >= 0) {
                const int first = leftMost[v];
                int c = first, to = corners_.swingLeft(c);
                for (; to >= 0 && to != first; to = corners_.swingLeft(to))
                    c = to;
                if (to != first)
                    leftMost[v] = c;
            }
        for (int g = 0; g < groups; ++g)
            seams_.emplace_back(size_t(faces) * 3, false);
        for (int c = 0; c < int(faces) * 3; ++c) {
            const int across = corners_.across(c);
            if (across >= 0 && across / 3 < c / 3)
                continue;
            for (int g = 0; g < groups; ++g)
                if (across < 0 || seamBits[size_t(g)].next()) {
                    seams_[size_t(g)][size_t(c)] = true;
                    if (across >= 0)
                        seams_[size_t(g)][size_t(across)] = true;
                }
        }
        for (int g = 0; g < groups; ++g)
            seamed_.push_back(cut(seams_[size_t(g)]));
        assignPoints();
        out_.faces.resize(faces);
        for (size_t c = 0; c < pointOf_.size(); ++c)
            out_.faces[c / 3][c % 3] = uint32_t(pointOf_[c]);
    }

// by LeakD - leakd.fr
    Corners cut(const std::vector<bool>& seam) const {
        Corners out;
        out.opposite = corners_.opposite;
        for (size_t c = 0; c < seam.size(); ++c)
            if (seam[c])
                out.opposite[c] = kNone;
        out.vertex.assign(seam.size(), kNone);
        for (const int start : corners_.leftMost) {
            if (start < 0)
                continue;
            int first = start;
            for (int c = out.swingLeft(first); c >= 0 && c != start; c = out.swingLeft(c))
                first = c;
            if (out.swingLeft(first) >= 0)
                first = start;
            int vertex = int(out.leftMost.size());
            out.leftMost.push_back(first);
            out.vertex[size_t(first)] = vertex;
            for (int c = corners_.swingRight(first); c >= 0 && c != first; c = corners_.swingRight(c)) {
                if (seam[size_t(next(c))]) {
                    vertex = int(out.leftMost.size());
                    out.leftMost.push_back(c);
                }
                out.vertex[size_t(c)] = vertex;
            }
        }
        need(std::none_of(out.vertex.begin(), out.vertex.end(), [](int v) { return v < 0; }));
        return out;
    }

    void assignPoints() {
        if (seamed_.empty()) {
            pointOf_ = corners_.vertex;
            std::vector<int> number(corners_.leftMost.size(), kNone);
            int points = 0;
            for (int& v : pointOf_) {
                need(v >= 0);
                int& n = number[size_t(v)];
                if (n < 0)
                    n = points++;
                v = n;
            }
            out_.points = uint32_t(points);
            return;
        }
        pointOf_.assign(corners_.vertex.size(), kNone);
        int points = 0;
        const auto parted = [&](int a, int b) {
            return std::any_of(seamed_.begin(), seamed_.end(), [&](const Corners& t) { return t.at(a) != t.at(b); });
        };
        for (const int start : corners_.leftMost) {
            if (start < 0)
                continue;
            int first = start;
            if (!corners_.open(corners_.at(start)))
                for (int c = corners_.swingRight(start), before = start; c >= 0 && c != start; before = c, c = corners_.swingRight(c))
                    if (parted(before, c)) {
                        first = c;
                        break;
                    }
            pointOf_[size_t(first)] = points++;
            for (int c = corners_.swingRight(first), before = first; c >= 0 && c != first; before = c, c = corners_.swingRight(c))
                pointOf_[size_t(c)] = parted(before, c) ? points++ : pointOf_[size_t(before)];
        }
        out_.points = uint32_t(points);
        need(out_.points <= most_);
        need(std::none_of(pointOf_.begin(), pointOf_.end(), [](int p) { return p < 0; }));
    }

// leakd.fr
    struct Group {
        int data = kNone;
        bool ofCorners = false;
        int traversal = 0;
        std::vector<Described> attributes;
        Layout layout;
        size_t values = 0;
    };

    void attributes(bool joined) {
        std::vector<Group> groups(in_.byte());
        if (joined)
            for (Group& g : groups) {
                g.data = in_.raw<int8_t>();
                g.ofCorners = in_.byte() == 1;
                g.traversal = in_.byte();
                need(g.data < int(seamed_.size()) && g.traversal <= 1 && (!g.ofCorners || g.data >= 0));
            }
        for (Group& g : groups) {
            g.attributes.resize(in_.count(64));
            for (Described& a : g.attributes) {
                a.type = in_.byte();
                a.kind = in_.byte();
                a.components = in_.byte();
                in_.byte();
                a.id = in_.count(UINT32_MAX);
                need(a.components >= 1 && a.components <= 16);
            }
            for (Described& a : g.attributes)
                a.coding = in_.byte();
        }
        const Group* positions = nullptr;
        for (Group& g : groups) {
            if (joined) {
                Walk walk(g.ofCorners ? seamed_[size_t(g.data)] : corners_, g.layout);
                g.traversal == 0 ? walk.depthFirst() : walk.byDegree();
                g.values = g.layout.cornerOf.size();
            } else {
                g.values = out_.points;
            }
            for (Described& a : g.attributes)
                values(g, a, positions);
            for (Described& a : g.attributes)
                fractions(a);
            if (!positions && std::any_of(g.attributes.begin(), g.attributes.end(), [](const Described& a) { return a.type == 0; }))
                positions = &g;
            for (Described& a : g.attributes)
                give(g, a);
        }
    }

// by Prostone
    static size_t sizeOf(int kind) {
        static constexpr size_t kSize[] = {0, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 1};
        need(kind >= 1 && kind <= 11);
        return kSize[kind];
    }

    void values(const Group& g, Described& a, const Group* positions) {
        const size_t count = g.values * size_t(a.components);
        total_ += count;
        need(total_ <= size_t(most_) * 32);
        if (a.coding == 0) {
            const size_t size = sizeOf(a.kind);
            const std::string_view data = in_.take(uint64_t(count) * size);
            a.values.resize(count);
            for (size_t i = 0; i < count; ++i)
                a.values[i] = number(data.data() + i * size, a.kind);
            return;
        }
        need(a.coding <= 3);
        const bool normals = a.coding == 3;
        const int components = normals ? 2 : a.components;
        const size_t n = g.values * size_t(components);
        const int method = in_.raw<int8_t>();
        const int transform = method == -2 ? 0 : in_.raw<int8_t>();
        std::vector<uint32_t> symbols;
        if (in_.byte()) {
            symbols = readSymbols(in_, n, components);
        } else {
            const size_t size = in_.byte();
            need(size >= 1 && size <= 4);
            const std::string_view data = in_.take(uint64_t(n) * size);
            symbols.assign(n, 0);
            for (size_t i = 0; i < n; ++i)
                std::memcpy(&symbols[i], data.data() + i * size, size);
        }
        std::vector<int32_t>& out = a.whole;
        out.resize(n);
        for (size_t i = 0; i < n; ++i)
            out[i] = symbols[i] & 1 ? -int32_t(symbols[i] >> 1) - 1 : int32_t(symbols[i] >> 1);

        std::vector<bool> creases[4], orientations;
        if (method == 4) {
            for (std::vector<bool>& of : creases)
                if (const uint32_t flags = in_.count(uint64_t(most_) * 16)) {
                    AnsBits bits(in_);
                    of.reserve(flags);
                    for (uint32_t i = 0; i < flags; ++i)
                        of.push_back(bits.next());
                }
        } else if (method == 5) {
            const int32_t flags = in_.raw<int32_t>();
            need(flags >= 0 && uint32_t(flags) <= most_ * 3);
            AnsBits bits(in_);
            bool same = true;
            for (int32_t i = 0; i < flags; ++i) {
                if (!bits.next())
                    same = !same;
                orientations.push_back(same);
            }
        }
        if (normals) {
            if (transform)
                in_.take(8);
            if (method == 6)
                AnsBits skipped(in_);
            a.read = false;
            return;
        }
        if (method == -2)
            return;
        need(transform == 1);
        const int32_t low = in_.raw<int32_t>(), high = in_.raw<int32_t>();
        need(low <= high && int64_t(high) - low < INT32_MAX);
        const int64_t span = int64_t(high) - low + 1;
        const auto settle = [&](size_t value, const int64_t* foretold) {
            for (int c = 0; c < components; ++c) {
                int32_t& v = out[value * size_t(components) + size_t(c)];
                int64_t sum = std::clamp<int64_t>(foretold[c], low, high) + v;
                sum += sum > high ? -span : sum < low ? span : 0;
                v = int32_t(sum);
            }
        };
        int64_t foretold[16];
        const auto as = [&](size_t value) {
            for (int c = 0; c < components; ++c)
                foretold[c] = out[value * size_t(components) + size_t(c)];
        };
        const bool mesh = g.layout.corners != nullptr;
        need(method == 0 || (mesh && (method == 1 || method == 4 || method == 5)));
        const Layout& layout = g.layout;
        const auto beside = [&](size_t value, int corner, int64_t* to) {
            const Corners& t = *layout.corners;
            const int over = t.across(corner);
            if (over < 0)
                return false;
            const int o = layout.valueOf[size_t(t.at(over))], n1 = layout.valueOf[size_t(t.at(next(over)))], p = layout.valueOf[size_t(t.at(previous(over)))];
            if (o < 0 || n1 < 0 || p < 0 || size_t(o) >= value || size_t(n1) >= value || size_t(p) >= value)
                return false;
            for (int c = 0; c < components; ++c)
                to[c] = int64_t(out[size_t(n1 * components + c)]) + out[size_t(p * components + c)] - out[size_t(o * components + c)];
            return true;
        };
        size_t creaseAt[4] = {};
        const Described* place = nullptr;
        if (method == 5) {
            need(components == 2 && positions);
            for (const Described& p : positions->attributes)
                if (p.type == 0 && p.components == 3 && !p.whole.empty())
                    place = &p;
            need(place != nullptr);
        }
        for (size_t v = 0; v < g.values; ++v) {
            std::fill_n(foretold, components, 0);
            if (method == 5) {
                foretellCoordinate(layout, positions->layout, *place, out, v, orientations, foretold);
            } else if (v) {
                bool known = false;
                if (method == 1) {
                    known = beside(v, layout.cornerOf[v], foretold);
                } else if (method == 4) {
                    int64_t each[4][16], sum[16] = {};
                    int found = 0, used = 0;
                    const Corners& t = *layout.corners;
                    const int start = layout.cornerOf[v];
                    bool left = true;
                    for (int c = start; c >= 0;) {
                        if (beside(v, c, each[found]) && ++found == 4)
                            break;
                        c = left ? t.swingLeft(c) : t.swingRight(c);
                        if (c == start)
                            break;
                        if (c < 0 && left) {
                            left = false;
                            c = t.swingRight(start);
                        }
                    }
                    for (int i = 0; i < found; ++i) {
                        const std::vector<bool>& of = creases[found - 1];
                        size_t& at = creaseAt[found - 1];
                        need(at < of.size());
                        if (of[at++])
                            continue;
                        ++used;
                        for (int c = 0; c < components; ++c)
                            sum[c] += each[i][c];
                    }
                    if ((known = used > 0))
                        for (int c = 0; c < components; ++c)
                            foretold[c] = sum[c] / used;
                }
                if (!known)
                    as(v - 1);
            }
            settle(v, foretold);
        }
    }

// made by Prostone - leakd.fr
    static void foretellCoordinate(const Layout& layout, const Layout& placeLayout, const Described& place, const std::vector<int32_t>& out, size_t v, std::vector<bool>& orientations, int64_t* to) {
        const Corners& t = *layout.corners;
        const int corner = layout.cornerOf[v];
        const int n = layout.valueOf[size_t(t.at(next(corner)))], p = layout.valueOf[size_t(t.at(previous(corner)))];
        const auto known = [&](int value) { return value >= 0 && size_t(value) < v; };
        const auto coordinate = [&](int value, int c) { return int64_t(out[size_t(value * 2 + c)]); };
        if (known(n) && known(p)) {
            const int64_t nu[2] = {coordinate(n, 0), coordinate(n, 1)}, pu[2] = {coordinate(p, 0), coordinate(p, 1)};
            if (nu[0] == pu[0] && nu[1] == pu[1]) {
                to[0] = pu[0], to[1] = pu[1];
                return;
            }
            const auto position = [&](int value, int64_t (&of)[3]) {
                const int c = layout.cornerOf[size_t(value)], at = placeLayout.valueOf[size_t(placeLayout.corners->at(c))];
                need(at >= 0);
                for (int i = 0; i < 3; ++i)
                    of[i] = place.whole[size_t(at * 3 + i)];
            };
            int64_t tip[3], np[3], pp[3];
            position(int(v), tip), position(n, np), position(p, pp);
            using U = uint64_t;
            U side[3], from[3], squared = 0, along = 0;
            for (int i = 0; i < 3; ++i) {
                side[i] = U(pp[i]) - U(np[i]);
                from[i] = U(tip[i]) - U(np[i]);
                squared += side[i] * side[i];
                along += from[i] * side[i];
            }
            if (squared) {
                const U pn[2] = {U(pu[0]) - U(nu[0]), U(pu[1]) - U(nu[1])};
                U away = 0;
                for (int i = 0; i < 3; ++i) {
                    const U foot = U(np[i]) + U(int64_t(along * side[i]) / int64_t(squared));
                    const U d = U(tip[i]) - foot;
                    away += d * d;
                }
                const U root = squareRoot(away * squared);
                need(!orientations.empty());
                const bool same = orientations.back();
                orientations.pop_back();
                const U turned[2] = {pn[1] * root, (U(0) - pn[0]) * root};
                for (int c = 0; c < 2; ++c) {
                    const U x = U(nu[c]) * squared + pn[c] * along;
                    to[c] = int32_t(int64_t(same ? x + turned[c] : x - turned[c]) / int64_t(squared));
                }
                return;
            }
        }
        if (known(n)) {
            to[0] = coordinate(n, 0), to[1] = coordinate(n, 1);
        } else if (v) {
            to[0] = coordinate(int(v) - 1, 0), to[1] = coordinate(int(v) - 1, 1);
        }
    }

// LeakD Env Logger
    static uint64_t squareRoot(uint64_t n) {
        if (!n)
            return 0;
        uint64_t root = 1;
        for (uint64_t left = n; left >= 2; left /= 4)
            root *= 2;
        do
            root = (root + n / root) / 2;
        while (root * root > n);
        return root;
    }

    void fractions(Described& a) {
        if (a.coding == 3) {
            in_.byte();
            return;
        }
        if (a.coding == 1) {
            a.values.resize(a.whole.size());
            for (size_t i = 0; i < a.whole.size(); ++i)
                a.values[i] = a.kind == 2 ? float(uint8_t(a.whole[i])) : a.kind == 1 ? float(int8_t(a.whole[i])) : float(a.whole[i]);
            return;
        }
        if (a.coding != 2)
            return;
        float low[16];
        for (int c = 0; c < a.components; ++c)
            low[c] = in_.raw<float>();
        const float range = in_.raw<float>();
        const int bits = in_.byte();
        need(bits >= 1 && bits <= 30);
        const float step = range / float((1u << bits) - 1);
        a.values.resize(a.whole.size());
        for (size_t i = 0; i < a.whole.size(); ++i)
            a.values[i] = float(a.whole[i]) * step + low[i % size_t(a.components)];
    }

    static float number(const char* at, int kind) {
        const auto as = [&]<class T>(T v) {
            std::memcpy(&v, at, sizeof v);
            return float(v);
        };
        switch (kind) {
        case 1: return as(int8_t{});
        case 2: case 11: return as(uint8_t{});
        case 3: return as(int16_t{});
        case 4: return as(uint16_t{});
        case 5: return as(int32_t{});
        case 6: return as(uint32_t{});
        case 7: return as(int64_t{});
        case 8: return as(uint64_t{});
        case 9: return as(float{});
        default: return as(double{});
        }
    }

// by LeakD
    void give(const Group& g, Described& a) {
        if (!a.read)
            return;
        Attribute out{a.id, a.components, {}};
        if (!g.layout.corners) {
            out.values = std::move(a.values);
        } else {
            out.values.resize(size_t(out_.points) * size_t(a.components));
            for (size_t c = 0; c < pointOf_.size(); ++c) {
                const int value = g.layout.valueOf[size_t(g.layout.corners->at(int(c)))];
                need(value >= 0);
                std::copy_n(a.values.begin() + std::ptrdiff_t(value) * a.components, a.components, out.values.begin() + std::ptrdiff_t(pointOf_[c]) * a.components);
            }
        }
        out_.attributes.push_back(std::move(out));
        a.values = {};
        if (a.type != 0)
            a.whole = {};
    }
};

}

bool read(std::string_view bytes, uint32_t most, Mesh& out) {
    try {
        File(bytes, most, out).read();
        return true;
    } catch (const Damaged&) {
        out = {};
        return false;
    }
}

}
