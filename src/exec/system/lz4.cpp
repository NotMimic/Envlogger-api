// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/lz4.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rbx::exec::system::lz4 {
namespace {

constexpr size_t kMinMatch = 4;
constexpr size_t kLastLiterals = 5;
constexpr size_t kMatchSafety = 12;
constexpr size_t kMaxDistance = 65535;
constexpr size_t kSmallInput = 65536 + 11;

uint32_t read32(const unsigned char* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

void writeLength(std::string& out, size_t length) {
    for (; length >= 255; length -= 255)
        out += '\xFF';
    out += static_cast<char>(length);
}

}

std::string compress(std::string_view data) {
    const unsigned char* base = reinterpret_cast<const unsigned char*>(data.data());
    const size_t size = data.size();
    const bool small = size < kSmallInput;
    std::string out;
    out.reserve(size + size / 255 + 16);
    size_t anchor = 0;

    if (size > kMatchSafety) {
        std::vector<uint32_t> table(small ? 8192 : 4096, 0);
        auto hash = [&](size_t i) -> uint32_t {
            if (small)
                return (read32(base + i) * 2654435761u) >> (32 - 13);
            uint64_t v = 0;
            std::memcpy(&v, base + i, 8);
            return static_cast<uint32_t>(((v << 24) * 889523592379ull) >> (64 - 12));
        };
        const size_t lastStart = size - kMatchSafety + 1;
        const size_t matchLimit = size - kLastLiterals;
        size_t ip = 0;
        table[hash(0)] = 0;
        ++ip;
        uint32_t forwardHash = hash(ip);
        bool searching = true;
        size_t match = 0;
        while (searching) {
            size_t forward = ip;
            size_t step = 1;
            size_t attempts = 1u << 6;
            for (;;) {
                uint32_t h = forwardHash;
                size_t current = forward;
                size_t candidate = table[h];
                ip = forward;
                forward += step;
                step = attempts++ >> 6;
                if (forward > lastStart) {
                    searching = false;
                    break;
                }
                forwardHash = hash(forward);
                table[h] = static_cast<uint32_t>(current);
                if (candidate + kMaxDistance < current)
                    continue;
                if (read32(base + candidate) == read32(base + ip)) {
                    match = candidate;
                    break;
                }
            }
            if (!searching)
                break;
            while (ip > anchor && match > 0 && base[ip - 1] == base[match - 1]) {
                --ip;
                --match;
            }
            size_t literals = ip - anchor;
            size_t token = out.size();
            out += static_cast<char>((literals >= 15 ? 15 : literals) << 4);
            if (literals >= 15)
                writeLength(out, literals - 15);
            out.append(data.substr(anchor, literals));
            for (;;) {
                size_t offset = ip - match;
                out += static_cast<char>(offset & 0xFF);
                out += static_cast<char>(offset >> 8);
                size_t length = 0;
                while (ip + kMinMatch + length < matchLimit && base[ip + kMinMatch + length] == base[match + kMinMatch + length])
                    ++length;
                ip += length + kMinMatch;
                out[token] = static_cast<char>(static_cast<unsigned char>(out[token]) + (length >= 15 ? 15 : length));
                if (length >= 15)
                    writeLength(out, length - 15);
                anchor = ip;
                if (ip >= lastStart) {
                    searching = false;
                    break;
                }
                table[hash(ip - 2)] = static_cast<uint32_t>(ip - 2);
                uint32_t h = hash(ip);
                size_t candidate = table[h];
                table[h] = static_cast<uint32_t>(ip);
                if (candidate + kMaxDistance < ip || read32(base + candidate) != read32(base + ip))
                    break;
                match = candidate;
                token = out.size();
                out += '\0';
            }
            if (searching)
                forwardHash = hash(++ip);
        }
    }

// Discord: prostone_hel - leakd.fr
    size_t rest = size - anchor;
    out += static_cast<char>((rest >= 15 ? 15 : rest) << 4);
    if (rest >= 15)
        writeLength(out, rest - 15);
    out.append(data.substr(anchor));
    return out;
}

bool decompress(std::string_view block, size_t maxSize, std::string& out) {
    out.clear();
    size_t in = 0;
    auto byte = [&]() { return static_cast<unsigned char>(block[in++]); };
    auto extend = [&](size_t& length) {
        unsigned char b = 255;
        while (b == 255) {
            if (in >= block.size() || length > maxSize)
                return false;
            b = byte();
            length += b;
        }
        return true;
    };
    while (in < block.size()) {
        unsigned char token = byte();
        size_t literals = token >> 4;
        if (literals == 15 && !extend(literals))
            return false;
        if (literals > block.size() - in || literals > maxSize - out.size())
            return false;
        out.append(block.substr(in, literals));
        in += literals;
        if (in == block.size())
            return true;
        if (block.size() - in < 2)
            return false;
        size_t offset = byte();
        offset |= static_cast<size_t>(byte()) << 8;
        size_t length = token & 15;
        if (length == 15 && !extend(length))
            return false;
        length += kMinMatch;
        if (offset == 0 || offset > out.size() || length > maxSize - out.size())
            return false;
        size_t from = out.size() - offset;
        for (size_t i = 0; i < length; ++i)
            out += out[from + i];
    }
    return false;
}

// by LeakD - leakd.fr
std::string decompressInto(std::string_view block, size_t size) {
    std::string out(size, '\0');
    if (!size || block.empty())
        return out;
    using Pos = ptrdiff_t;
    const Pos iend = static_cast<Pos>(block.size()), oend = static_cast<Pos>(size);
    constexpr Pos kFastDistance = 64;
    Pos ip = 0, op = 0;
    auto byte = [&](Pos at) { return static_cast<unsigned char>(block[static_cast<size_t>(at)]); };
    auto literals = [&](Pos n) {
        for (Pos i = 0; i < n && op + i < oend && ip + i < iend; ++i)
            out[static_cast<size_t>(op + i)] = block[static_cast<size_t>(ip + i)];
    };
    auto match = [&](Pos at, Pos offset, Pos n) {
        for (Pos i = 0; i < n && at + i < oend; ++i)
            out[static_cast<size_t>(at + i)] = offset ? out[static_cast<size_t>(at + i - offset)] : '\0';
    };
    auto rounded = [](Pos n, Pos word) { return (std::max<Pos>(n, 1) + word - 1) / word * word; };
    auto variable = [&](Pos limit, bool check) -> Pos {
        Pos length = 0;
        if (check && ip >= limit)
            return -1;
        for (;;) {
            if (ip >= iend)
                return -1;
            const unsigned char b = byte(ip++);
            length += b;
            if (ip > limit)
                return -1;
            if (b != 255)
                return length;
        }
    };
    bool fast = oend >= kFastDistance;
    for (;;) {
        if (ip >= iend)
            return out;
        const int token = byte(ip++);
        Pos length = token >> 4, offset = 0;
        bool shortcut = false, copied = false;
        if (fast) {
            if (length == 15) {
                const Pos more = variable(iend - 15, true);
                if (more < 0)
                    return out;
                length += more;
                if (op + length <= oend - 32 && ip + length <= iend - 32) {
                    literals(rounded(length, 32));
                    copied = true;
                }
            } else if (ip <= iend - 17) {
                literals(16);
                copied = true;
            }
            fast = copied;
        } else if (length != 15 && ip < iend - 16 && op <= oend - 32) {
            literals(16);
            shortcut = copied = true;
        } else if (length == 15) {
            const Pos more = variable(iend - 15, true);
            if (more < 0)
                return out;
            length += more;
        }
        if (!copied) {
            if (op + length > oend - 12 || ip + length > iend - 8) {
                if (ip + length == iend && op + length <= oend)
                    literals(length);
                return out;
            }
            literals(rounded(length, 8));
        }
        ip += length;
        op += length;
        offset = byte(ip) | byte(ip + 1) << 8;
        ip += 2;
        length = token & 15;
        const bool extended = length == 15;
        if (shortcut && !extended && offset >= 8 && offset <= op) {
            match(op, offset, 18);
            op += length + 4;
            continue;
        }
        if (extended) {
            const Pos more = variable(iend - 4, false);
            if (more < 0)
                return out;
            length += more;
        }
        length += 4;
        if (fast) {
            if (extended && offset > op)
                return out;
            if (op + length < oend - kFastDistance) {
                if (!extended && offset <= op && offset >= 8) {
                    match(op, offset, 18);
                } else {
                    if (offset > op)
                        return out;
                    match(op, offset, rounded(length, offset < 16 ? 8 : 32));
                }
                op += length;
                continue;
            }
            fast = false;
        }
        if (offset > op)
            return out;
        const Pos end = op + length;
        match(op, offset, 8);
        if (end > oend - 12) {
            if (end > oend - 5)
                return out;
            const Pos limit = oend - 7;
            if (op + 8 < limit)
                match(op + 8, offset, rounded(limit - op - 8, 8));
            match(op, offset, length);
        } else {
            match(op + 8, offset, 8);
            if (length > 16)
                match(op + 16, offset, rounded(length - 16, 8));
        }
        op = end;
    }
}

// leakd.fr
}
