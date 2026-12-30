// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/hashes.h"
#include "engine/services/media.h"

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

#include <algorithm>
#include <vector>

namespace rbx::services {
namespace {

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr unsigned long long kLargest = 1ull << 30;

std::string digest(const api::EnumItem* algorithm, std::string_view data) {
    switch (algorithm->value) {
    case 0: return hashes::blake2b(data);
    case 1: return hashes::blake3(data);
    case 2: return hashes::md5(data);
    case 3: return hashes::sha1(data);
    default: return hashes::sha256(data);
    }
}

int computeBufferHash(lua_State* L) {
    Args args(L);
    pushBuffer(L, digest(args.item(2), bufferAt(L, Args::at(1))));
    return 1;
}

int computeStringHash(lua_State* L) {
    Args args(L);
    pushText(L, digest(args.item(2), args.str(1)));
    return 1;
}

int base64Encode(lua_State* L) {
    Args args(L);
    std::string_view in = bufferAt(L, Args::at(1));
    const size_t size = (in.size() + 2) / 3 * 4;
    if (!fitsMemory(L, envOf(L), size))
        raiseError(L, "not enough memory");
    auto* out = static_cast<char*>(lua_newbuffer(L, size));
    for (size_t i = 0; i < in.size(); i += 3) {
        const size_t left = in.size() - i;
        uint32_t bits = uint32_t(uint8_t(in[i])) << 16 | (left > 1 ? uint32_t(uint8_t(in[i + 1])) << 8 : 0) | (left > 2 ? uint8_t(in[i + 2]) : 0);
        *out++ = kAlphabet[bits >> 18];
        *out++ = kAlphabet[bits >> 12 & 63];
        *out++ = left > 1 ? kAlphabet[bits >> 6 & 63] : '=';
        *out++ = left > 2 ? kAlphabet[bits & 63] : '=';
    }
    return 1;
}

// by Prostone
int base64Decode(lua_State* L) {
    Args args(L);
    std::string_view in = bufferAt(L, Args::at(1));
    static const std::array<int8_t, 256> values = [] {
        std::array<int8_t, 256> out;
        out.fill(-1);
        for (int i = 0; i < 64; ++i)
            out[uint8_t(kAlphabet[i])] = int8_t(i);
        return out;
    }();
    size_t text = in.size();
    for (int i = 0; i < 2 && text && in[text - 1] == '='; ++i)
        --text;
    const size_t padding = in.size() - text;
    if (in.size() % 4 || std::any_of(in.begin(), in.begin() + text, [](char c) { return values[uint8_t(c)] < 0; }))
        raiseError(L, "Base64Decode: input is not a base64 string");
    const size_t size = in.size() / 4 * 3 - padding;
    if (!fitsMemory(L, envOf(L), size))
        raiseError(L, "not enough memory");
    auto* out = static_cast<uint8_t*>(lua_newbuffer(L, size));
    uint32_t bits = 0;
    int have = 0;
    for (size_t i = 0; i < text; ++i) {
        bits = bits << 6 | uint32_t(values[uint8_t(in[i])]);
        have += 6;
        if (have >= 8) {
            have -= 8;
            *out++ = uint8_t(bits >> have);
        }
    }
    return 1;
}

int compressBuffer(lua_State* L) {
    Args args(L);
    std::string_view in = bufferAt(L, Args::at(1));
    const int level = args.integer(3);
    if (level < -7 || level > 22)
        raiseError(L, "CompressBuffer: unsupported compression level for Zstd");
    MemoryCharge work;
    const size_t bound = ZSTD_compressBound(in.size());
    const size_t needed = bound + ZSTD_estimateCCtxSize_usingCParams(ZSTD_getCParams(level, in.size(), 0));
    work.set(L, needed);
    std::vector<char> out(bound);
    ZSTD_CCtx* context = ZSTD_createCCtx();
    if (!context)
        raiseError(L, "not enough memory");
    const size_t size = ZSTD_compressCCtx(context, out.data(), out.size(), in.data(), in.size(), level);
    ZSTD_freeCCtx(context);
    if (ZSTD_isError(size))
        raiseError(L, std::string("CompressBuffer: compression failed - ") + ZSTD_getErrorName(size));
    pushBuffer(L, {out.data(), size});
    return 1;
}

// made by Prostone - leakd.fr
int getDecompressedBufferSize(lua_State* L) {
    Args args(L);
    std::string_view in = bufferAt(L, Args::at(1));
    const unsigned long long size = ZSTD_getFrameContentSize(in.data(), in.size());
    if (size <= kLargest)
        lua_pushnumber(L, double(size));
    else
        lua_pushnil(L);
    return 1;
}

int decompressBuffer(lua_State* L) {
    Args args(L);
    std::string_view in = bufferAt(L, Args::at(1));
    auto failed = [&](size_t code) { raiseError(L, std::string("DecompressBuffer: decompression failed - ") + ZSTD_getErrorName(code)); };
    const unsigned long long size = ZSTD_getFrameContentSize(in.data(), in.size());
    if (size > kLargest)
        failed(size_t(size));
    if (!fitsMemory(L, envOf(L), size_t(size)))
        raiseError(L, "not enough memory");
    char empty = 0;
    void* out = lua_newbuffer(L, size_t(size));
    const size_t got = ZSTD_decompress(size ? out : &empty, size_t(size), in.data(), in.size());
    if (ZSTD_isError(got))
        failed(got);
    return 1;
}

}

void openEncoding() {
    registerMethod("EncodingService", "ComputeBufferHash", computeBufferHash);
    registerMethod("EncodingService", "ComputeStringHash", computeStringHash, nullptr, false);
    registerMethod("EncodingService", "Base64Encode", base64Encode);
    registerMethod("EncodingService", "Base64Decode", base64Decode);
    registerMethod("EncodingService", "CompressBuffer", compressBuffer);
    registerMethod("EncodingService", "DecompressBuffer", decompressBuffer);
    registerMethod("EncodingService", "GetDecompressedBufferSize", getDecompressedBufferSize);
}

}
