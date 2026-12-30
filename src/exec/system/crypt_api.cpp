// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/crypto.h"
#include "exec/system/lz4.h"
#include "exec/system/system.h"
#include "engine/internal.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>

namespace rbx::exec::system {
namespace {

constexpr size_t kMaxInput = 16u << 20;
constexpr int kMaxRandom = 1024;

std::string input(lua_State* L, int idx) {
    std::string data = checkString(L, idx);
    if (data.size() > kMaxInput)
        fail(L, "data is too large");
    return data;
}

int decoded(lua_State* L, const char* via, const std::string& data) {
    logDecoded(L, via, data);
    pushString(L, data);
    return 1;
}

std::string randomBytes(lua_State* L, size_t count) {
    std::mt19937_64& rng = stateOf(L).random;
    std::string out(count, '\0');
    for (size_t i = 0; i < count; ++i)
        out[i] = static_cast<char>(rng() & 0xFF);
    return out;
}

size_t randomSize(lua_State* L, int fallback) {
    if (fallback >= 0 && lua_isnoneornil(L, 1))
        return static_cast<size_t>(fallback);
    if (!lua_isnumber(L, 1))
        luaL_typeerrorL(L, 1, "number");
    const double size = std::trunc(lua_tonumber(L, 1));
    if (size < 0)
        luaL_argerrorL(L, 1, "negative size specified");
    if (!(size <= kMaxRandom))
        luaL_argerrorL(L, 1, "exceeded maximum size");
    return static_cast<size_t>(size);
}

// by LeakD
std::string textOrNumber(lua_State* L, int idx) {
    if (!lua_isstring(L, idx))
        luaL_typeerrorL(L, idx, "string");
    size_t length = 0;
    const char* text = luaL_tolstring(L, idx, &length);
    std::string out(text, std::min(length, kMaxInput + 1));
    lua_pop(L, 1);
    if (out.size() > kMaxInput)
        fail(L, "data is too large");
    return out;
}

std::string cText(std::string text) {
    text.resize(std::min(text.size(), text.find('\0')));
    return text;
}

int base64encode(lua_State* L) {
    pushString(L, crypto::base64Encode(input(L, 1)));
    return 1;
}

int base64decode(lua_State* L) {
    return decoded(L, "base64decode", crypto::base64Decode(input(L, 1)));
}

int lz4compress(lua_State* L) {
    pushString(L, lz4::compress(input(L, 1)));
    return 1;
}

int lz4decompress(lua_State* L) {
    std::string data = input(L, 1);
    double limit = checkNumber(L, 2);
    if (!(limit >= 0 && limit <= double(kMaxInput)))
        fail(L, "invalid size");
    if (!fitsMemory(L, envOf(L), static_cast<size_t>(limit)))
        fail(L, "data is too large");
    return decoded(L, "lz4decompress", lz4::decompressInto(data, static_cast<size_t>(limit)));
}

crypto::Hash parseAlgorithm(lua_State* L, const std::string& name, int reported) {
    std::optional<crypto::Hash> hash = crypto::parseHash(name);
    if (!hash)
        luaL_argerrorL(L, reported, "invalid hash algorithm");
    return *hash;
}

// Discord: prostone_hel - leakd.fr
int hash(lua_State* L) {
    std::string data = textOrNumber(L, 1);
    crypto::Hash algorithm = parseAlgorithm(L, textOrNumber(L, 2), 1);
    pushString(L, crypto::hex(crypto::digest(algorithm, data)));
    return 1;
}

int hmac(lua_State* L) {
    std::string key = cText(input(L, 1));
    std::string data = input(L, 2);
    crypto::Hash algorithm = parseAlgorithm(L, cText(checkString(L, 3)), 3);
    pushString(L, crypto::base64Encode(crypto::hmac(algorithm, key, data)));
    return 1;
}

[[noreturn]] void cipherError(lua_State* L, const std::string& message) {
    luaL_where(L, 1);
    std::string where = lua_tostring(L, -1);
    lua_pop(L, 1);
    fail(L, where + message);
}

crypto::Mode modeArgument(lua_State* L, int idx) {
    if (lua_isnoneornil(L, idx))
        return crypto::Mode::Cbc;
    std::string name = cText(textOrNumber(L, idx));
    std::optional<crypto::Mode> mode = crypto::parseMode(name);
    if (!mode) {
        for (char& c : name)
            c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
        cipherError(L, "'" + name + "' is not a supported decryption mode");
    }
    return *mode;
}

std::string keyArgument(lua_State* L, int idx) {
    std::string key = crypto::base64Decode(input(L, idx));
    if (key.size() != 16 && key.size() != 24 && key.size() != 32)
        cipherError(L, "Key must be 16/24/32 bytes, given: " + std::to_string(key.size()));
    return key;
}

std::string vector(std::string iv, crypto::Mode mode) {
    if (mode != crypto::Mode::Gcm)
        iv.resize(16, '\0');
    return iv;
}

// by LeakD - leakd.fr
[[noreturn]] void refused(lua_State* L, const char* why) {
    if (std::string_view(why).starts_with("StreamTransformationFilter"))
        fail(L, why);
    cipherError(L, why);
}

int encrypt(lua_State* L) {
    std::string data = input(L, 1);
    std::string key = keyArgument(L, 2);
    const bool own = !lua_isnoneornil(L, 3);
    std::string given = own ? textOrNumber(L, 3) : std::string();
    crypto::Mode mode = modeArgument(L, 4);
    std::string iv = own ? crypto::base64Decode(given) : randomBytes(L, mode == crypto::Mode::Gcm ? 12 : 16);
    const char* why = "";
    std::optional<std::string> out = crypto::encrypt(mode, key, vector(iv, mode), data, &why);
    if (!out)
        refused(L, why);
    pushString(L, crypto::base64Encode(*out));
    pushString(L, crypto::base64Encode(iv));
    return 2;
}

int decrypt(lua_State* L) {
    std::string data = crypto::base64Decode(input(L, 1));
    std::string key = keyArgument(L, 2);
    std::string iv = crypto::base64Decode(input(L, 3));
    crypto::Mode mode = modeArgument(L, 4);
    const char* why = "";
    std::optional<std::string> out = crypto::decrypt(mode, key, vector(iv, mode), data, &why);
    if (!out)
        refused(L, why);
    return decoded(L, "crypt.decrypt", *out);
}

int generatebytes(lua_State* L) {
    pushString(L, crypto::base64Encode(randomBytes(L, randomSize(L, -1))));
    return 1;
}

int generatekey(lua_State* L) {
    pushString(L, crypto::base64Encode(randomBytes(L, 32)));
    return 1;
}

int random(lua_State* L) {
    pushString(L, randomBytes(L, randomSize(L, 1024)));
    return 1;
}

// leakd.fr
void openCrypt(Env& env) {
    global(env, "base64encode", base64encode);
    global(env, "base64_encode", base64encode);
    global(env, "base64decode", base64decode);
    global(env, "base64_decode", base64decode);
    global(env, "lz4compress", lz4compress);
    global(env, "lz4decompress", lz4decompress);

    defineInLibrary(env, "base64", "encode", base64encode);
    defineInLibrary(env, "base64", "decode", base64decode);

    static constexpr std::pair<const char*, lua_CFunction> functions[] = {{"base64encode", base64encode},
        {"base64_encode", base64encode}, {"base64decode", base64decode}, {"base64_decode", base64decode},
        {"lz4compress", lz4compress}, {"lz4decompress", lz4decompress}, {"hash", hash}, {"hmac", hmac}, {"encrypt", encrypt},
        {"decrypt", decrypt}, {"generatebytes", generatebytes}, {"generatekey", generatekey}, {"random", random}};
    for (const auto& [name, fn] : functions)
        defineInLibrary(env, "crypt", name, fn);

    lua_State* L = env.L;
    pushGenv(env);
    lua_rawgetfield(L, -1, "crypt");
    lua_rawgetfield(L, -2, "base64");
    lua_rawsetfield(L, -2, "base64");
    lua_pop(L, 2);
}

const Module kModule{openCrypt};

}
}
