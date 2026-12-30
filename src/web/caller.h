// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <filesystem>

namespace web {

enum class Caller { Other, Engine, Gone };

Caller callerOf(int from, int port, const std::filesystem::path& engine);

void newConnection();
Caller callerOnce(int from, int port, const std::filesystem::path& engine);

}
