// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <string>
#include <string_view>

namespace rbx::services::hashes {

std::string md5(std::string_view data);
std::string sha1(std::string_view data);
std::string sha256(std::string_view data);
std::string blake2b(std::string_view data);
std::string blake3(std::string_view data);

}
