// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/crypto.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rbx::exec::system::crypto {
namespace {

using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;

u32 rotl(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
u32 rotr(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
u64 rotr(u64 x, int n) { return (x >> n) | (x << (64 - n)); }

std::string padded(std::string_view data, size_t block, size_t lengthBytes, bool bigEndian) {
    std::string out(data);
    out += '\x80';
    while (out.size() % block != block - lengthBytes)
        out += '\0';
    u64 bits = static_cast<u64>(data.size()) * 8;
    for (size_t i = 0; i < lengthBytes; ++i) {
        size_t shift = bigEndian ? (lengthBytes - 1 - i) * 8 : i * 8;
        out += static_cast<char>(shift < 64 ? (bits >> shift) & 0xFF : 0);
    }
    return out;
}

template <class Word>
Word load(const char* p, bool bigEndian) {
    Word w = 0;
    for (size_t i = 0; i < sizeof(Word); ++i)
        w |= static_cast<Word>(static_cast<u8>(p[i])) << (8 * (bigEndian ? sizeof(Word) - 1 - i : i));
    return w;
}

template <class Word>
std::string store(const Word* words, size_t count, bool bigEndian) {
    std::string out;
    for (size_t w = 0; w < count; ++w)
        for (size_t i = 0; i < sizeof(Word); ++i)
            out += static_cast<char>((words[w] >> (8 * (bigEndian ? sizeof(Word) - 1 - i : i))) & 0xFF);
    return out;
}

// Discord: prostone_hel - leakd.fr
std::string md5(std::string_view data) {
    static constexpr u32 k[64] = {0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
        0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
        0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9,
        0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0,
        0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static constexpr int s[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    u32 h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    std::string message = padded(data, 64, 8, false);
    for (size_t off = 0; off < message.size(); off += 64) {
        u32 m[16];
        for (int i = 0; i < 16; ++i)
            m[i] = load<u32>(message.data() + off + i * 4, false);
        u32 a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i) {
            u32 f;
            int g;
            if (i < 16) f = (b & c) | (~b & d), g = i;
            else if (i < 32) f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
            else if (i < 48) f = b ^ c ^ d, g = (3 * i + 5) % 16;
            else f = c ^ (b | ~d), g = (7 * i) % 16;
            u32 next = d;
            d = c;
            c = b;
            b += rotl(a + f + k[i] + m[g], s[(i / 16) * 4 + i % 4]);
            a = next;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
    }
    return store(h, 4, false);
}

std::string sha1(std::string_view data) {
    u32 h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::string message = padded(data, 64, 8, true);
    for (size_t off = 0; off < message.size(); off += 64) {
        u32 w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = load<u32>(message.data() + off + i * 4, true);
        for (int i = 16; i < 80; ++i)
            w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            u32 f, k;
            if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
            else f = b ^ c ^ d, k = 0xCA62C1D6;
            u32 t = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }
    return store(h, 5, true);
}

// by LeakD - leakd.fr
constexpr u64 k512[80] = {0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c,
    0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694, 0xe49b69c19ef14ad2,
    0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65, 0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4,
    0x76f988da831153b5, 0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2,
    0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b, 0xa2bfe8a14cf10364,
    0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a,
    0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63,
    0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72,
    0x8cc702081a6439ec, 0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae,
    0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c, 0x4cc5d4becb3e42b6,
    0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817};

std::string sha256(std::string_view data, std::array<u32, 8> h, size_t words) {
    std::string message = padded(data, 64, 8, true);
    for (size_t off = 0; off < message.size(); off += 64) {
        u32 w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = load<u32>(message.data() + off + i * 4, true);
        for (int i = 16; i < 64; ++i) {
            u32 s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            u32 s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::array<u32, 8> v = h;
        for (int i = 0; i < 64; ++i) {
            u32 t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) +
                     static_cast<u32>(k512[i] >> 32) + w[i];
            u32 t2 = (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j)
                v[j] = v[j - 1];
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i)
            h[i] += v[i];
    }
    return store(h.data(), words, true);
}

std::string sha512(std::string_view data, std::array<u64, 8> h, size_t words) {
    std::string message = padded(data, 128, 16, true);
    for (size_t off = 0; off < message.size(); off += 128) {
        u64 w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = load<u64>(message.data() + off + i * 8, true);
        for (int i = 16; i < 80; ++i) {
            u64 s0 = rotr(w[i - 15], 1) ^ rotr(w[i - 15], 8) ^ (w[i - 15] >> 7);
            u64 s1 = rotr(w[i - 2], 19) ^ rotr(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::array<u64, 8> v = h;
        for (int i = 0; i < 80; ++i) {
            u64 t1 = v[7] + (rotr(v[4], 14) ^ rotr(v[4], 18) ^ rotr(v[4], 41)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k512[i] + w[i];
            u64 t2 = (rotr(v[0], 28) ^ rotr(v[0], 34) ^ rotr(v[0], 39)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j)
                v[j] = v[j - 1];
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i)
            h[i] += v[i];
    }
    return store(h.data(), words, true);
}

// leakd.fr
std::string sha3(std::string_view data, size_t outputBytes) {
    static constexpr u64 rc[24] = {0x0000000000000001, 0x0000000000008082, 0x800000000000808a, 0x8000000080008000,
        0x000000000000808b, 0x0000000080000001, 0x8000000080008081, 0x8000000000008009, 0x000000000000008a, 0x0000000000000088,
        0x0000000080008009, 0x000000008000000a, 0x000000008000808b, 0x800000000000008b, 0x8000000000008089, 0x8000000000008003,
        0x8000000000008002, 0x8000000000000080, 0x000000000000800a, 0x800000008000000a, 0x8000000080008081, 0x8000000000008080,
        0x0000000080000001, 0x8000000080008008};
    static constexpr int rotation[24] = {1, 3, 6, 10, 15, 21, 28, 36, 45, 55, 2, 14, 27, 41, 56, 8, 25, 43, 62, 18, 39, 61, 20, 44};
    static constexpr int lane[24] = {10, 7, 11, 17, 18, 3, 5, 16, 8, 21, 24, 4, 15, 23, 19, 13, 12, 2, 20, 14, 22, 9, 6, 1};
    size_t rate = 200 - 2 * outputBytes;
    std::string message(data);
    message += '\x06';
    message.resize((message.size() + rate - 1) / rate * rate, '\0');
    message.back() = static_cast<char>(static_cast<u8>(message.back()) | 0x80);
    u64 a[25] = {};
    for (size_t off = 0; off < message.size(); off += rate) {
        for (size_t i = 0; i < rate / 8; ++i)
            a[i] ^= load<u64>(message.data() + off + i * 8, false);
        for (u64 constant : rc) {
            u64 c[5], d;
            for (int x = 0; x < 5; ++x)
                c[x] = a[x] ^ a[x + 5] ^ a[x + 10] ^ a[x + 15] ^ a[x + 20];
            for (int x = 0; x < 5; ++x) {
                d = c[(x + 4) % 5] ^ ((c[(x + 1) % 5] << 1) | (c[(x + 1) % 5] >> 63));
                for (int y = 0; y < 25; y += 5)
                    a[x + y] ^= d;
            }
            u64 current = a[1];
            for (int i = 0; i < 24; ++i) {
                u64 next = a[lane[i]];
                a[lane[i]] = (current << rotation[i]) | (current >> (64 - rotation[i]));
                current = next;
            }
            for (int y = 0; y < 25; y += 5) {
                for (int x = 0; x < 5; ++x)
                    c[x] = a[y + x];
                for (int x = 0; x < 5; ++x)
                    a[y + x] = c[x] ^ (~c[(x + 1) % 5] & c[(x + 2) % 5]);
            }
            a[0] ^= constant;
        }
    }
    return store(a, 25, false).substr(0, outputBytes);
}

size_t blockSize(Hash hash) {
    switch (hash) {
    case Hash::Sha384:
    case Hash::Sha512: return 128;
    case Hash::Sha3_224: return 144;
    case Hash::Sha3_256: return 136;
    case Hash::Sha3_384: return 104;
    case Hash::Sha3_512: return 72;
    default: return 64;
    }
}

// by Prostone
u8 xtime(u8 x) { return static_cast<u8>((x << 1) ^ ((x >> 7) * 0x1B)); }

u8 multiply(u8 a, u8 b) {
    u8 r = 0;
    for (; b; b >>= 1, a = xtime(a))
        if (b & 1)
            r ^= a;
    return r;
}

struct Boxes {
    u8 s[256];
    u8 inverse[256];
    u8 by9[256], by11[256], by13[256], by14[256];
    Boxes() {
        u8 p = 1, q = 1;
        do {
            p = static_cast<u8>(p ^ xtime(p));
            q = static_cast<u8>(q ^ (q << 1));
            q = static_cast<u8>(q ^ (q << 2));
            q = static_cast<u8>(q ^ (q << 4));
            if (q & 0x80)
                q ^= 0x09;
            u8 x = static_cast<u8>(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^ ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
            s[p] = static_cast<u8>(x ^ 0x63);
        } while (p != 1);
        s[0] = 0x63;
        for (int i = 0; i < 256; ++i) {
            inverse[s[i]] = static_cast<u8>(i);
            by9[i] = multiply(static_cast<u8>(i), 9);
            by11[i] = multiply(static_cast<u8>(i), 11);
            by13[i] = multiply(static_cast<u8>(i), 13);
            by14[i] = multiply(static_cast<u8>(i), 14);
        }
    }
};

const Boxes& boxes() {
    static const Boxes b;
    return b;
}

using Block = std::array<u8, 16>;

struct Aes {
    std::vector<u8> roundKeys;
    int rounds = 0;

// made by Prostone - leakd.fr
    explicit Aes(std::string_view key) {
        const Boxes& b = boxes();
        int words = static_cast<int>(key.size() / 4);
        rounds = words + 6;
        roundKeys.assign(key.begin(), key.end());
        u8 rcon = 1;
        for (int i = words; i < 4 * (rounds + 1); ++i) {
            u8 t[4];
            std::memcpy(t, &roundKeys[(i - 1) * 4], 4);
            if (i % words == 0) {
                u8 first = t[0];
                t[0] = static_cast<u8>(b.s[t[1]] ^ rcon);
                t[1] = b.s[t[2]];
                t[2] = b.s[t[3]];
                t[3] = b.s[first];
                rcon = xtime(rcon);
            } else if (words > 6 && i % words == 4) {
                for (u8& x : t)
                    x = b.s[x];
            }
            for (int j = 0; j < 4; ++j)
                roundKeys.push_back(static_cast<u8>(roundKeys[(i - words) * 4 + j] ^ t[j]));
        }
    }

    void addKey(Block& state, int round) const {
        for (int i = 0; i < 16; ++i)
            state[i] ^= roundKeys[round * 16 + i];
    }

    Block encryptBlock(Block state) const {
        const Boxes& b = boxes();
        addKey(state, 0);
        for (int round = 1; round <= rounds; ++round) {
            Block t;
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    t[c * 4 + r] = b.s[state[((c + r) % 4) * 4 + r]];
            if (round < rounds) {
                for (int c = 0; c < 4; ++c) {
                    u8* v = &t[c * 4];
                    u8 a0 = v[0], all = static_cast<u8>(v[0] ^ v[1] ^ v[2] ^ v[3]);
                    v[0] ^= all ^ xtime(static_cast<u8>(v[0] ^ v[1]));
                    v[1] ^= all ^ xtime(static_cast<u8>(v[1] ^ v[2]));
                    v[2] ^= all ^ xtime(static_cast<u8>(v[2] ^ v[3]));
                    v[3] ^= all ^ xtime(static_cast<u8>(v[3] ^ a0));
                }
            }
            state = t;
            addKey(state, round);
        }
        return state;
    }

// LeakD Env Logger
    Block decryptBlock(Block state) const {
        const Boxes& b = boxes();
        addKey(state, rounds);
        for (int round = rounds - 1; round >= 0; --round) {
            Block t;
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    t[((c + r) % 4) * 4 + r] = b.inverse[state[c * 4 + r]];
            state = t;
            addKey(state, round);
            if (round > 0) {
                for (int c = 0; c < 4; ++c) {
                    u8* v = &state[c * 4];
                    u8 a0 = v[0], a1 = v[1], a2 = v[2], a3 = v[3];
                    v[0] = static_cast<u8>(b.by14[a0] ^ b.by11[a1] ^ b.by13[a2] ^ b.by9[a3]);
                    v[1] = static_cast<u8>(b.by9[a0] ^ b.by14[a1] ^ b.by11[a2] ^ b.by13[a3]);
                    v[2] = static_cast<u8>(b.by13[a0] ^ b.by9[a1] ^ b.by14[a2] ^ b.by11[a3]);
                    v[3] = static_cast<u8>(b.by11[a0] ^ b.by13[a1] ^ b.by9[a2] ^ b.by14[a3]);
                }
            }
        }
        return state;
    }
};

Block blockAt(std::string_view data, size_t offset) {
    Block block{};
    if (offset < data.size())
        std::memcpy(block.data(), data.data() + offset, std::min<size_t>(16, data.size() - offset));
    return block;
}

void append(std::string& out, const Block& block, size_t count = 16) {
    out.append(reinterpret_cast<const char*>(block.data()), count);
}

void increment(Block& counter, int bytes) {
    for (int i = 15; i >= 16 - bytes; --i)
        if (++counter[i])
            break;
}

std::string stream(const Aes& aes, Mode mode, Block feedback, std::string_view data, bool decrypting) {
    std::string out;
    out.reserve(data.size());
    for (size_t off = 0; off < data.size(); off += 16) {
        size_t n = std::min<size_t>(16, data.size() - off);
        Block pad = aes.encryptBlock(feedback);
        Block block = blockAt(data, off);
        Block result = block;
        for (size_t i = 0; i < n; ++i)
            result[i] ^= pad[i];
        append(out, result, n);
        if (mode == Mode::Ctr)
            increment(feedback, 16);
        else if (mode == Mode::Ofb)
            feedback = pad;
        else
            feedback = decrypting ? block : result;
    }
    return out;
}

// by LeakD
Block gfMultiply(const Block& x, const Block& h) {
    const auto word = [](const Block& b, size_t at) { return load<u64>(reinterpret_cast<const char*>(b.data()) + at, true); };
    const u64 bits[2] = {word(x, 0), word(x, 8)};
    u64 z[2] = {0, 0}, high = word(h, 0), low = word(h, 8);
    for (u64 half : bits)
        for (int i = 63; i >= 0; --i) {
            const u64 taken = 0 - (half >> i & 1), carry = 0 - (low & 1);
            z[0] ^= high & taken;
            z[1] ^= low & taken;
            low = low >> 1 | high << 63;
            high = high >> 1 ^ (carry & 0xE100000000000000);
        }
    Block out;
    for (size_t i = 0; i < 16; ++i)
        out[i] = static_cast<u8>(z[i / 8] >> (56 - 8 * (i % 8)));
    return out;
}

Block ghash(const Block& h, std::string_view data) {
    Block y{};
    auto mix = [&](const Block& block) {
        for (int i = 0; i < 16; ++i)
            y[i] ^= block[i];
        y = gfMultiply(y, h);
    };
    for (size_t off = 0; off < data.size(); off += 16)
        mix(blockAt(data, off));
    Block lengths{};
    u64 bits = static_cast<u64>(data.size()) * 8;
    for (int i = 0; i < 8; ++i)
        lengths[15 - i] = static_cast<u8>(bits >> (8 * i));
    mix(lengths);
    return y;
}

struct Gcm {
    Block h, start;
};

Gcm gcmSetup(const Aes& aes, std::string_view iv) {
    Gcm g;
    g.h = aes.encryptBlock(Block{});
    if (iv.size() == 12) {
        g.start = blockAt(iv, 0);
        g.start[15] = 1;
    } else {
        g.start = ghash(g.h, iv);
    }
    return g;
}

// Discord: prostone_hel - leakd.fr
std::string gcmCrypt(const Aes& aes, const Gcm& g, std::string_view data) {
    Block counter = g.start;
    std::string out;
    out.reserve(data.size());
    for (size_t off = 0; off < data.size(); off += 16) {
        increment(counter, 4);
        Block pad = aes.encryptBlock(counter);
        Block block = blockAt(data, off);
        size_t n = std::min<size_t>(16, data.size() - off);
        for (size_t i = 0; i < n; ++i)
            block[i] ^= pad[i];
        append(out, block, n);
    }
    return out;
}

std::string gcmTag(const Aes& aes, const Gcm& g, std::string_view cipher) {
    Block tag = ghash(g.h, cipher);
    Block mask = aes.encryptBlock(g.start);
    for (int i = 0; i < 16; ++i)
        tag[i] ^= mask[i];
    std::string out;
    append(out, tag);
    return out;
}

bool validSizes(Mode mode, std::string_view key, std::string_view iv) {
    if (key.size() != 16 && key.size() != 24 && key.size() != 32)
        return false;
    return mode == Mode::Ecb || (mode == Mode::Gcm ? !iv.empty() : iv.size() == 16);
}

const char* const kNoVector = "IV must be non-empty for GCM";

std::nullopt_t refuse(const char** why, const char* reason) {
    if (why)
        *why = reason;
    return std::nullopt;
}

bool equalFold(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i] >= 'A' && a[i] <= 'Z' ? static_cast<char>(a[i] + 32) : a[i];
        if (x != b[i])
            return false;
    }
    return true;
}

// by LeakD - leakd.fr
}

std::optional<Hash> parseHash(std::string_view name) {
    static constexpr std::pair<std::string_view, Hash> names[] = {{"md5", Hash::Md5}, {"sha1", Hash::Sha1},
        {"sha224", Hash::Sha224}, {"sha256", Hash::Sha256}, {"sha384", Hash::Sha384}, {"sha512", Hash::Sha512},
        {"sha3-224", Hash::Sha3_224}, {"sha3_224", Hash::Sha3_224}, {"sha3-256", Hash::Sha3_256}, {"sha3_256", Hash::Sha3_256},
        {"sha3-384", Hash::Sha3_384}, {"sha3_384", Hash::Sha3_384}, {"sha3-512", Hash::Sha3_512}, {"sha3_512", Hash::Sha3_512}};
    for (const auto& [text, hash] : names)
        if (equalFold(name, text))
            return hash;
    return std::nullopt;
}

std::string digest(Hash hash, std::string_view data) {
    switch (hash) {
    case Hash::Md5: return md5(data);
    case Hash::Sha1: return sha1(data);
    case Hash::Sha224:
        return sha256(data, {0xc1059ed8, 0x367cd507, 0x3070dd17, 0xf70e5939, 0xffc00b31, 0x68581511, 0x64f98fa7, 0xbefa4fa4}, 7);
    case Hash::Sha256:
        return sha256(data, {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}, 8);
    case Hash::Sha384:
        return sha512(data, {0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939, 0x67332667ffc00b31,
                                0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4}, 6);
    case Hash::Sha512:
        return sha512(data, {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1, 0x510e527fade682d1,
                                0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179}, 8);
    case Hash::Sha3_224: return sha3(data, 28);
    case Hash::Sha3_256: return sha3(data, 32);
    case Hash::Sha3_384: return sha3(data, 48);
    case Hash::Sha3_512: return sha3(data, 64);
    }
    return {};
}

std::string hmac(Hash hash, std::string_view key, std::string_view data) {
    size_t block = blockSize(hash);
    std::string k = key.size() > block ? digest(hash, key) : std::string(key);
    k.resize(block, '\0');
    std::string inner(k), outer(k);
    for (size_t i = 0; i < block; ++i) {
        inner[i] ^= 0x36;
        outer[i] ^= 0x5C;
    }
    inner.append(data);
    outer += digest(hash, inner);
    return digest(hash, outer);
}

// leakd.fr
std::string hex(std::string_view bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (char c : bytes) {
        out += digits[static_cast<u8>(c) >> 4];
        out += digits[static_cast<u8>(c) & 15];
    }
    return out;
}

static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(std::string_view data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        u32 n = 0;
        for (size_t k = 0; k < 3; ++k)
            n = (n << 8) | (i + k < data.size() ? static_cast<u8>(data[i + k]) : 0);
        size_t chars = std::min<size_t>(data.size() - i, 3) + 1;
        for (size_t k = 0; k < 4; ++k)
            out += k < chars ? kAlphabet[(n >> (18 - 6 * k)) & 63] : '=';
    }
    return out;
}

std::string base64Decode(std::string_view text) {
    static const std::array<int8_t, 256> values = [] {
        std::array<int8_t, 256> all;
        all.fill(-1);
        for (int i = 0; i < 64; ++i)
            all[static_cast<u8>(kAlphabet[i])] = static_cast<int8_t>(i);
        return all;
    }();
    std::string out;
    out.reserve(text.size() / 4 * 3);
    u32 n = 0;
    int bits = 0;
    for (char c : text) {
        const int value = values[static_cast<u8>(c)];
        if (value < 0)
            continue;
        n = (n << 6) | static_cast<u32>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((n >> bits) & 0xFF);
        }
    }
    return out;
}

// by Prostone
std::optional<Mode> parseMode(std::string_view name) {
    static constexpr std::pair<std::string_view, Mode> names[] = {
        {"cbc", Mode::Cbc}, {"ecb", Mode::Ecb}, {"ctr", Mode::Ctr}, {"cfb", Mode::Cfb}, {"ofb", Mode::Ofb}, {"gcm", Mode::Gcm}};
    for (const auto& [text, mode] : names)
        if (equalFold(name, text))
            return mode;
    return std::nullopt;
}

std::optional<std::string> encrypt(Mode mode, std::string_view key, std::string_view iv, std::string_view data, const char** why) {
    if (!validSizes(mode, key, iv))
        return refuse(why, kNoVector);
    Aes aes(key);
    if (mode == Mode::Gcm) {
        Gcm g = gcmSetup(aes, iv);
        std::string out = gcmCrypt(aes, g, data);
        return out + gcmTag(aes, g, out);
    }
    if (mode != Mode::Cbc && mode != Mode::Ecb)
        return stream(aes, mode, blockAt(iv, 0), data, false);
    std::string padded(data);
    size_t pad = 16 - data.size() % 16;
    padded.append(pad, static_cast<char>(pad));
    std::string out;
    out.reserve(padded.size());
    Block previous = blockAt(iv, 0);
    for (size_t off = 0; off < padded.size(); off += 16) {
        Block block = blockAt(padded, off);
        if (mode == Mode::Cbc)
            for (int i = 0; i < 16; ++i)
                block[i] ^= previous[i];
        previous = aes.encryptBlock(block);
        append(out, previous);
    }
    return out;
}

std::optional<std::string> decrypt(Mode mode, std::string_view key, std::string_view iv, std::string_view data, const char** why) {
    if (!validSizes(mode, key, iv))
        return refuse(why, kNoVector);
    Aes aes(key);
    if (mode == Mode::Gcm) {
        if (data.size() < 16)
            return refuse(why, "ciphertext too short for GCM tag");
        Gcm g = gcmSetup(aes, iv);
        std::string_view cipher = data.substr(0, data.size() - 16);
        if (gcmTag(aes, g, cipher) != data.substr(cipher.size()))
            return refuse(why, "GCM authentication failed");
        return gcmCrypt(aes, g, cipher);
    }
    if (mode != Mode::Cbc && mode != Mode::Ecb)
        return stream(aes, mode, blockAt(iv, 0), data, true);
    if (data.empty() || data.size() % 16)
        return refuse(why, mode == Mode::Cbc ? "ciphertext length must be a non-zero multiple of 16"
                                             : "StreamTransformationFilter: ciphertext length is not a multiple of block size");
    const char* badPadding = mode == Mode::Cbc ? "bad PKCS padding" : "StreamTransformationFilter: invalid PKCS #7 block padding found";
    std::string out;
    out.reserve(data.size());
    Block previous = blockAt(iv, 0);
    for (size_t off = 0; off < data.size(); off += 16) {
        Block block = blockAt(data, off);
        Block plain = aes.decryptBlock(block);
        if (mode == Mode::Cbc)
            for (int i = 0; i < 16; ++i)
                plain[i] ^= previous[i];
        previous = block;
        append(out, plain);
    }
    u8 pad = static_cast<u8>(out.back());
    if (pad == 0 || pad > 16)
        return refuse(why, badPadding);
    for (size_t i = out.size() - pad; i < out.size(); ++i)
        if (static_cast<u8>(out[i]) != pad)
            return refuse(why, badPadding);
    out.resize(out.size() - pad);
    return out;
}

// made by Prostone - leakd.fr
}
