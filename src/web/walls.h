// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <filesystem>
#include <string>

#include <windows.h>

namespace web {

enum class Wall {
    None,
    Low,
    Container,
};
const char* wallName(Wall wall);

class WalledToken {
public:
    WalledToken(Wall wall, const std::filesystem::path& directory);
    ~WalledToken();
    WalledToken(const WalledToken&) = delete;
    WalledToken& operator=(const WalledToken&) = delete;
    HANDLE get() const { return token_; }
    const std::string& problem() const { return problem_; }

private:
    bool make(Wall wall, const std::filesystem::path& directory);
    HANDLE token_ = nullptr;
    std::string problem_;
};

bool openToLow(const std::filesystem::path& folder);

DWORD64 mitigations();

}
