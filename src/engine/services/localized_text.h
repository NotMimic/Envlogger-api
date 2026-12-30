// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace rbx::services::localized {

enum class Format { None, Int, Fixed, Hex, UpperHex, Num, Translate, DateTime, Iso8601, ShortTime, ShortDate, ShortDateTime };

struct Piece {
    std::string text;
    bool parameter = false;
    int index = 0;
    Format format = Format::None;
};

std::string split(std::string_view text, std::vector<Piece>& pieces);

std::string fill(lua_State* L, const std::vector<Piece>& pieces, int args, const std::string& locale);

std::optional<std::vector<std::string>> recognize(const std::vector<Piece>& pieces, std::string_view filled);

}
