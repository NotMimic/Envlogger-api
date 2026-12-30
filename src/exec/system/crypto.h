// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace rbx::exec::system::crypto {

enum class Hash { Md5, Sha1, Sha224, Sha256, Sha384, Sha512, Sha3_224, Sha3_256, Sha3_384, Sha3_512 };
std::optional<Hash> parseHash(std::string_view name);
std::string digest(Hash hash, std::string_view data);
std::string hmac(Hash hash, std::string_view key, std::string_view data);
std::string hex(std::string_view bytes);

std::string base64Encode(std::string_view data);
std::string base64Decode(std::string_view text);

enum class Mode { Cbc, Ecb, Ctr, Cfb, Ofb, Gcm };
std::optional<Mode> parseMode(std::string_view name);
std::optional<std::string> encrypt(Mode mode, std::string_view key, std::string_view iv, std::string_view data, const char** why = nullptr);
std::optional<std::string> decrypt(Mode mode, std::string_view key, std::string_view iv, std::string_view data, const char** why = nullptr);

}
