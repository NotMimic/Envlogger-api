// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace rbx::exec::extra {

struct Cipher;
const Cipher* findCipher(std::string_view name);
std::optional<std::string> cipherEncrypt(const Cipher& cipher, std::string_view key, std::string_view iv, std::string_view data);
std::optional<std::string> cipherDecrypt(const Cipher& cipher, std::string_view key, std::string_view iv, std::string_view data);

}
