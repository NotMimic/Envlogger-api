// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"
#include "exec/extra/ciphers.h"
#include "exec/extra/extra.h"
#include "exec/system/crypto.h"
#include "exec/system/net.h"
#include "exec/system/system.h"

#include "engine/binding.h"

#include "lua.h"
#include "lualib.h"

#include <zstd.h>

#include <algorithm>
#include <memory>

namespace rbx::exec::extra {
namespace {

namespace sys = rbx::exec::system;
namespace crypto = rbx::exec::system::crypto;

constexpr size_t kMaxInput = 16u << 20;
constexpr size_t kChunk = 128u << 10;
constexpr size_t kMaxDerived = 255 * 32;

std::string input(lua_State* L, int idx) {
    std::string data = sys::checkString(L, idx);
    if (data.size() > kMaxInput)
        sys::fail(L, "data is too large");
    return data;
}

int httppost(lua_State* L) {
    sys::net::Request r;
    r.url = sys::checkString(L, 1);
    r.method = "POST";
    r.body = input(L, 2);
    std::string type = lua_isnoneornil(L, 3) ? std::string("*/*") : sys::checkString(L, 3);
    if (type.size() > 1024 || type.find_first_of(std::string_view("\r\n\0", 3)) != std::string::npos)
        sys::fail(L, "invalid content type");
    const Config& config = envOf(L).config;
    r.headers.emplace_back("User-Agent", config.executorName + "/" + config.executorVersion);
    r.headers.emplace_back("Content-Type", type);
    return sys::fetch(L, "httppost", r);
}

// leakd.fr
struct CContextDeleter {
    void operator()(ZSTD_CCtx* c) const { ZSTD_freeCCtx(c); }
};
struct DContextDeleter {
    void operator()(ZSTD_DCtx* d) const { ZSTD_freeDCtx(d); }
};

constexpr int kMaxLevel = 19;
constexpr int kMaxWindowLog = 24;

std::string compress(Env& env, const std::string& data, int level, const char*& error) {
    std::unique_ptr<ZSTD_CCtx, CContextDeleter> context(ZSTD_createCCtx());
    std::string out;
    if (!context || ZSTD_isError(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_compressionLevel, level)) ||
        ZSTD_isError(ZSTD_CCtx_setPledgedSrcSize(context.get(), data.size()))) {
        error = "failed to compress data";
        return out;
    }
    std::string buffer(ZSTD_CStreamOutSize(), '\0');
    size_t offset = 0;
    for (;;) {
        size_t size = std::min(kChunk, data.size() - offset);
        ZSTD_inBuffer in{data.data() + offset, size, 0};
        offset += size;
        bool last = offset == data.size();
        size_t left = 0;
        do {
            ZSTD_outBuffer chunk{buffer.data(), buffer.size(), 0};
            left = ZSTD_compressStream2(context.get(), &chunk, &in, last ? ZSTD_e_end : ZSTD_e_continue);
            if (ZSTD_isError(left) || env.expired()) {
                error = "failed to compress data";
                return {};
            }
            out.append(buffer.data(), chunk.pos);
        } while (last ? left != 0 : in.pos < in.size);
        if (last)
            return out;
    }
}

std::string decompress(Env& env, const std::string& data, const char*& error) {
    std::unique_ptr<ZSTD_DCtx, DContextDeleter> context(ZSTD_createDCtx());
    std::string out;
    if (!context || ZSTD_isError(ZSTD_DCtx_setParameter(context.get(), ZSTD_d_windowLogMax, kMaxWindowLog))) {
        error = "failed to decompress data";
        return out;
    }
    std::string buffer(ZSTD_DStreamOutSize(), '\0');
    ZSTD_inBuffer in{data.data(), data.size(), 0};
    size_t left = 1;
    while (in.pos < in.size || left != 0) {
        ZSTD_outBuffer chunk{buffer.data(), buffer.size(), 0};
        size_t before = in.pos;
        left = ZSTD_decompressStream(context.get(), &chunk, &in);
        if (ZSTD_isError(left) || env.expired() || (chunk.pos == 0 && in.pos == before)) {
            error = "failed to decompress data";
            return {};
        }
        if (chunk.pos > kMaxInput - out.size()) {
            error = "decompressed data is too large";
            return {};
        }
        out.append(buffer.data(), chunk.pos);
    }
    return out;
}

// by Prostone
int zstdcompress(lua_State* L) {
    std::string data = input(L, 1);
    double level = lua_isnoneornil(L, 2) ? ZSTD_CLEVEL_DEFAULT : sys::checkNumber(L, 2);
    if (!(level >= -1e9 && level <= 1e9))
        sys::fail(L, "invalid compression level");
    const char* error = nullptr;
    std::string out = compress(envOf(L), data, std::clamp(static_cast<int>(level), -100, kMaxLevel), error);
    if (error)
        sys::fail(L, error);
    sys::pushString(L, out);
    return 1;
}

int zstddecompress(lua_State* L) {
    std::string data = input(L, 1);
    const char* error = nullptr;
    std::string out = decompress(envOf(L), data, error);
    if (error)
        sys::fail(L, error);
    sys::logDecoded(L, "zstddecompress", out);
    sys::pushString(L, out);
    return 1;
}

int derive(lua_State* L) {
    std::string data = input(L, 1);
    double length = sys::checkNumber(L, 2);
    if (!(length >= 1 && length <= kMaxDerived))
        sys::fail(L, "invalid size");
    std::string key = crypto::hmac(crypto::Hash::Sha256, std::string(32, '\0'), data);
    std::string block, out;
    size_t wanted = static_cast<size_t>(length);
    for (int i = 1; out.size() < wanted; ++i) {
        block += static_cast<char>(i);
        block = crypto::hmac(crypto::Hash::Sha256, key, block);
        out += block;
    }
    out.resize(wanted);
    sys::pushString(L, out);
    return 1;
}

const Cipher& cipherArgument(lua_State* L, int idx) {
    const Cipher* cipher = findCipher(sys::checkString(L, idx));
    if (!cipher)
        sys::fail(L, "invalid cipher");
    return *cipher;
}

// made by Prostone - leakd.fr
int customEncrypt(lua_State* L) {
    const Cipher& cipher = cipherArgument(L, 1);
    std::string data = input(L, 2);
    std::string key = crypto::base64Decode(input(L, 3));
    std::string iv = crypto::base64Decode(input(L, 4));
    std::optional<std::string> out = cipherEncrypt(cipher, key, iv, data);
    if (!out)
        sys::fail(L, "invalid key or iv length");
    sys::pushString(L, crypto::base64Encode(*out));
    return 1;
}

int customDecrypt(lua_State* L) {
    const Cipher& cipher = cipherArgument(L, 1);
    std::string data = crypto::base64Decode(input(L, 2));
    std::string key = crypto::base64Decode(input(L, 3));
    std::string iv = crypto::base64Decode(input(L, 4));
    std::optional<std::string> out = cipherDecrypt(cipher, key, iv, data);
    if (!out)
        sys::fail(L, "failed to decrypt data");
    sys::logDecoded(L, "crypt.custom.decrypt", *out);
    sys::pushString(L, *out);
    return 1;
}

int customHash(lua_State* L) {
    std::optional<crypto::Hash> algorithm = crypto::parseHash(sys::checkString(L, 1));
    if (!algorithm)
        sys::fail(L, "invalid hash algorithm");
    sys::pushString(L, crypto::hex(crypto::digest(*algorithm, input(L, 2))));
    return 1;
}

void open(Env& env) {
    if (!enabled(env))
        return;
    defineGlobal(env, "httppost", httppost, nullptr, sys::resumeResults);
    defineGlobal(env, "zstdcompress", zstdcompress);
    defineGlobal(env, "zstddecompress", zstddecompress);
    defineInLibrary(env, "crypt", "derive", derive);

    lua_State* L = env.L;
    pushGenv(env);
    lua_rawgetfield(L, -1, "crypt");
    lua_createtable(L, 0, 3);
    auto add = [&](const char* logName, const char* name, lua_CFunction fn) {
        pushApiFunction(L, logName, name, fn);
        closures::setMark(L, closures::Mark::Executor, -1);
        lua_rawsetfield(L, -2, name);
    };
    add("crypt.custom.encrypt", "encrypt", customEncrypt);
    add("crypt.custom.decrypt", "decrypt", customDecrypt);
    add("crypt.custom.hash", "hash", customHash);
    lua_setreadonly(L, -1, true);
    lua_rawsetfield(L, -2, "custom");
    lua_pop(L, 2);
}

// LeakD Env Logger
const Module kModule{open, kOrder};

}
}
