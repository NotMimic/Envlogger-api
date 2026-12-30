// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/hashes.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rbx::services::hashes {
namespace {

template <class T, bool BigEndian>
T read(const uint8_t* p) {
    T v = 0;
    for (size_t i = 0; i < sizeof(T); ++i)
        v |= T(p[i]) << 8 * (BigEndian ? sizeof(T) - 1 - i : i);
    return v;
}

template <class T, bool BigEndian>
std::string write(const T* words, size_t bytes) {
    std::string out(bytes, '\0');
    for (size_t i = 0; i < bytes; ++i) {
        size_t at = i % sizeof(T);
        out[i] = char(words[i / sizeof(T)] >> 8 * (BigEndian ? sizeof(T) - 1 - at : at));
    }
    return out;
}

template <bool BigEndian, class Block>
void eachBlock(std::string_view data, Block block) {
    const auto* p = reinterpret_cast<const uint8_t*>(data.data());
    size_t left = data.size();
    for (; left >= 64; left -= 64, p += 64)
        block(p);
    uint8_t tail[128] = {};
    std::copy_n(p, left, tail);
    tail[left] = 0x80;
    const size_t size = left < 56 ? 64 : 128;
    const uint64_t bits = uint64_t(data.size()) * 8;
    for (int i = 0; i < 8; ++i)
        tail[size - 8 + i] = uint8_t(bits >> 8 * (BigEndian ? 7 - i : i));
    for (size_t at = 0; at < size; at += 64)
        block(tail + at);
}

// made by Prostone - leakd.fr
constexpr uint32_t kIv256[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

}

std::string md5(std::string_view data) {
    static const std::array<uint32_t, 64> k = [] {
        std::array<uint32_t, 64> out{};
        for (int i = 0; i < 64; ++i)
            out[i] = uint32_t(std::floor(std::fabs(std::sin(double(i + 1))) * 4294967296.0));
        return out;
    }();
    constexpr int shifts[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    eachBlock<false>(data, [&](const uint8_t* p) {
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i) {
            uint32_t f;
            int g;
            switch (i / 16) {
            case 0: f = (b & c) | (~b & d), g = i; break;
            case 1: f = (d & b) | (~d & c), g = (5 * i + 1) % 16; break;
            case 2: f = b ^ c ^ d, g = (3 * i + 5) % 16; break;
            default: f = c ^ (b | ~d), g = 7 * i % 16;
            }
            f += a + k[i] + read<uint32_t, false>(p + 4 * g);
            a = d, d = c, c = b;
            b += std::rotl(f, shifts[i / 16][i % 4]);
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d;
    });
    return write<uint32_t, false>(h, 16);
}

std::string sha1(std::string_view data) {
    uint32_t h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    eachBlock<true>(data, [&](const uint8_t* p) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = read<uint32_t, true>(p + 4 * i);
        for (int i = 16; i < 80; ++i)
            w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f = i < 20 ? ((b & c) | (~b & d)) + 0x5a827999
                       : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1
                       : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc
                                : (b ^ c ^ d) + 0xca62c1d6;
            uint32_t next = std::rotl(a, 5) + f + e + w[i];
            e = d, d = c, c = std::rotl(b, 30), b = a, a = next;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    });
    return write<uint32_t, true>(h, 20);
}

// LeakD Env Logger
std::string sha256(std::string_view data) {
    static constexpr uint32_t k[64] = {0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8];
    std::copy_n(kIv256, 8, h);
    eachBlock<true>(data, [&](const uint8_t* p) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = read<uint32_t, true>(p + 4 * i);
        for (int i = 16; i < 64; ++i) {
            uint32_t a = w[i - 15], b = w[i - 2];
            w[i] = w[i - 16] + w[i - 7] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3)) + (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10));
        }
        uint32_t v[8];
        std::copy_n(h, 8, v);
        for (int i = 0; i < 64; ++i) {
            uint32_t t1 = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            uint32_t t2 = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            std::copy_backward(v, v + 7, v + 8);
            v[4] += t1;
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i)
            h[i] += v[i];
    });
    return write<uint32_t, true>(h, 32);
}

std::string blake2b(std::string_view data) {
    constexpr uint64_t iv[8] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
        0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    constexpr uint8_t sigma[10][16] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
        {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3}, {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
        {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8}, {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
        {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9}, {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
        {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10}, {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
        {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}};
    uint64_t h[8];
    std::copy_n(iv, 8, h);
    h[0] ^= 0x01010000 ^ 32;
    size_t done = 0;
    do {
        const size_t take = std::min<size_t>(128, data.size() - done);
        uint8_t block[128] = {};
        if (take)
            std::memcpy(block, data.data() + done, take);
        done += take;
        uint64_t m[16], v[16];
        for (int i = 0; i < 16; ++i)
            m[i] = read<uint64_t, false>(block + 8 * i);
        std::copy_n(h, 8, v);
        std::copy_n(iv, 8, v + 8);
        v[12] ^= done;
        if (done == data.size())
            v[14] = ~v[14];
        auto g = [&](int a, int b, int c, int d, uint64_t x, uint64_t y) {
            v[a] += v[b] + x, v[d] = std::rotr(v[d] ^ v[a], 32), v[c] += v[d], v[b] = std::rotr(v[b] ^ v[c], 24);
            v[a] += v[b] + y, v[d] = std::rotr(v[d] ^ v[a], 16), v[c] += v[d], v[b] = std::rotr(v[b] ^ v[c], 63);
        };
        for (int round = 0; round < 12; ++round) {
            const uint8_t* s = sigma[round % 10];
            for (int i = 0; i < 4; ++i)
                g(i, 4 + i, 8 + i, 12 + i, m[s[2 * i]], m[s[2 * i + 1]]);
            for (int i = 0; i < 4; ++i)
                g(i, 4 + (i + 1) % 4, 8 + (i + 2) % 4, 12 + (i + 3) % 4, m[s[8 + 2 * i]], m[s[9 + 2 * i]]);
        }
        for (int i = 0; i < 8; ++i)
            h[i] ^= v[i] ^ v[8 + i];
    } while (done < data.size());
    return write<uint64_t, false>(h, 32);
}

// by LeakD
namespace {

enum : uint32_t { kChunkStart = 1, kChunkEnd = 2, kParent = 4, kRoot = 8 };
using Words = std::array<uint32_t, 8>;

Words compress(const Words& cv, const uint32_t (&block)[16], uint64_t counter, uint32_t size, uint32_t flags) {
    constexpr int permutation[16] = {2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8};
    uint32_t m[16], v[16];
    std::copy_n(block, 16, m);
    std::copy_n(cv.data(), 8, v);
    std::copy_n(kIv256, 4, v + 8);
    v[12] = uint32_t(counter), v[13] = uint32_t(counter >> 32), v[14] = size, v[15] = flags;
    auto g = [&](int a, int b, int c, int d, uint32_t x, uint32_t y) {
        v[a] += v[b] + x, v[d] = std::rotr(v[d] ^ v[a], 16), v[c] += v[d], v[b] = std::rotr(v[b] ^ v[c], 12);
        v[a] += v[b] + y, v[d] = std::rotr(v[d] ^ v[a], 8), v[c] += v[d], v[b] = std::rotr(v[b] ^ v[c], 7);
    };
    for (int round = 0; round < 7; ++round) {
        for (int i = 0; i < 4; ++i)
            g(i, 4 + i, 8 + i, 12 + i, m[2 * i], m[2 * i + 1]);
        for (int i = 0; i < 4; ++i)
            g(i, 4 + (i + 1) % 4, 8 + (i + 2) % 4, 12 + (i + 3) % 4, m[8 + 2 * i], m[9 + 2 * i]);
        uint32_t next[16];
        for (int i = 0; i < 16; ++i)
            next[i] = m[permutation[i]];
        std::copy_n(next, 16, m);
    }
    Words out;
    for (int i = 0; i < 8; ++i)
        out[i] = v[i] ^ v[i + 8];
    return out;
}

Words iv3() {
    Words out;
    std::copy_n(kIv256, 8, out.data());
    return out;
}

Words chunk(std::string_view data, uint64_t index, uint32_t root) {
    Words cv = iv3();
    size_t at = 0;
    do {
        const size_t take = std::min<size_t>(64, data.size() - at);
        uint8_t bytes[64] = {};
        if (take)
            std::memcpy(bytes, data.data() + at, take);
        uint32_t block[16];
        for (int i = 0; i < 16; ++i)
            block[i] = read<uint32_t, false>(bytes + 4 * i);
        const bool last = at + take == data.size();
        cv = compress(cv, block, index, uint32_t(take), (at ? 0 : kChunkStart) | (last ? kChunkEnd | root : 0));
        at += take;
    } while (at < data.size());
    return cv;
}

// Discord: prostone_hel - leakd.fr
Words parent(const Words& left, const Words& right, uint32_t root) {
    uint32_t block[16];
    std::copy_n(left.data(), 8, block);
    std::copy_n(right.data(), 8, block + 8);
    return compress(iv3(), block, 0, 64, kParent | root);
}

}

std::string blake3(std::string_view data) {
    constexpr size_t kChunk = 1024;
    Words out;
    if (data.size() <= kChunk) {
        out = chunk(data, 0, kRoot);
    } else {
        std::vector<Words> stack;
        const uint64_t chunks = (data.size() + kChunk - 1) / kChunk;
        for (uint64_t i = 0; i + 1 < chunks; ++i) {
            Words cv = chunk(data.substr(size_t(i) * kChunk, kChunk), i, 0);
            for (uint64_t n = i + 1; !(n & 1); n >>= 1) {
                cv = parent(stack.back(), cv, 0);
                stack.pop_back();
            }
            stack.push_back(cv);
        }
        out = chunk(data.substr(size_t(chunks - 1) * kChunk), chunks - 1, 0);
        while (!stack.empty()) {
            Words left = stack.back();
            stack.pop_back();
            out = parent(left, out, stack.empty() ? kRoot : 0);
        }
    }
    return write<uint32_t, false>(out.data(), 32);
}

}
