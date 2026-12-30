// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"

#include <atomic>
#include <optional>
#include <string>
#include <string_view>

namespace rbx::log {

constexpr size_t kMaxString = 64 * 1024;
constexpr size_t kMaxTotalEntries = 1024;
constexpr int kMaxLevels = 100'000;
constexpr int kMaxWidth = 4;
constexpr size_t kMaxRecipe = 64 * 1024;

extern std::atomic<size_t> stringLimit;

enum class Escape {
    Quoted,
    Plain,
    Code,
};
void escape(std::string& out, std::string_view s, Escape mode);
void appendQuoted(std::string& out, std::string_view s);
std::string quote(std::string_view s);
std::string bufferText(std::string_view bytes);
bool isIdentifier(std::string_view s);
void appendMember(std::string& path, std::string_view name);
std::string numberText(double n);

std::string stringRecipe(std::string_view s);
void forgetRecipes();

bool alike(const Value& a, const Value& b);

}
