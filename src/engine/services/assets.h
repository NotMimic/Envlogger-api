// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/model/document.h"
#include "engine/services/common.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::assets {

struct SaveOptions {
    bool defaults = true;
    std::function<bool(const Instance&)> keep;
    size_t memory = size_t(256) << 20;
};
bool save(const std::vector<InstanceRef>& roots, const SaveOptions& options, model::Document& out);

std::vector<InstanceRef> load(lua_State* L, const model::Document& document);

std::optional<int64_t> idOf(std::string_view address);

struct Contents {
    std::shared_ptr<const std::string> bytes;
    std::string origin;
    bool downloaded = false;
};
Contents contentsOf(lua_State* L, const std::string& address);
bool begin(lua_State* L, const std::string& address);

void tellStandIn(lua_State* L, const std::string& via, const std::string& address, const std::string& what, const char* file);

void registerContents(lua_State* L, const std::string& address, const std::string& bytes);

std::vector<InstanceRef> objectsOf(lua_State* L, const std::string& address, const char* via);

bool mayExist(const Env& env, const std::string& address);

InstanceRef animationOf(lua_State* L, const std::string& address);
void checkAnimationId(lua_State* L, const std::string& address);
std::vector<std::pair<double, InstanceRef>> keyframesOf(const Instance& animation);

InstanceRef standIn(Env& env, const std::string& address);

// leakd.fr
}
