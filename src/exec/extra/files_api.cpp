// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/assets.h"
#include "exec/extra/extra.h"
#include "exec/instances/common.h"
#include "exec/system/crypto.h"
#include "exec/system/net.h"
#include "exec/system/system.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>

namespace rbx::exec::extra {
namespace {

namespace sys = rbx::exec::system;

constexpr double kDialogSeconds = 0.5;
constexpr size_t kMaxListed = 10000;

struct Assets {
    sys::Vfs files;
};

Assets& assetsOf(lua_State* L) {
    return instances::moduleState<Assets>(L);
}

template <class Change>
bool charged(lua_State* L, size_t incoming, Change change) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + incoming > env.memoryLimit)
        return false;
    sys::Vfs& files = assetsOf(L).files;
    size_t before = files.bytes();
    bool ok = change(files);
    env.engineBytes += files.bytes();
    env.engineBytes -= std::min(env.engineBytes, before);
    return ok;
}

sys::Vfs::Path assetPath(lua_State* L, int idx) {
    sys::Vfs::Path path = sys::Vfs::parse(sys::checkString(L, idx));
    if (path.outside() || path.trailingDot || path.trailingSlash || path.parts.empty())
        sys::fail(L, "invalid asset name");
    return path;
}

// Discord: prostone_hel - leakd.fr
std::string assetId(lua_State* L, const sys::Vfs::Path& path) {
    std::string id = sys::stateOf(L).assetSalt + "/asset";
    for (const std::string& part : path.parts)
        for (char c : "/" + part)
            id += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return "rbxasset://" + sys::crypto::hex(sys::crypto::digest(sys::crypto::Hash::Md5, id)) + "/" + path.parts.back();
}

int writecustomasset(lua_State* L) {
    sys::Vfs::Path path = assetPath(L, 1);
    std::string data = sys::checkString(L, 2);
    if (!charged(L, data.size(), [&](sys::Vfs& files) { return files.write(path.parts, data); }))
        sys::fail(L, "could not write the asset");
    std::string id = assetId(L, path);
    assets::registerContents(L, id, data);
    sys::pushString(L, id);
    return 1;
}

int retrievecustomasset(lua_State* L) {
    sys::Vfs::Path path = assetPath(L, 1);
    if (assetsOf(L).files.entry(path.parts) == sys::Vfs::Entry::File)
        sys::pushString(L, assetId(L, path));
    else
        lua_pushnil(L);
    return 1;
}

int iscustomasset(lua_State* L) {
    sys::Vfs::Path path = assetPath(L, 1);
    lua_pushboolean(L, assetsOf(L).files.entry(path.parts) == sys::Vfs::Entry::File);
    return 1;
}

int deletecustomasset(lua_State* L) {
    sys::Vfs::Path path = assetPath(L, 1);
    bool there = assetsOf(L).files.entry(path.parts) == sys::Vfs::Entry::File;
    if (there)
        charged(L, 0, [&](sys::Vfs& files) { return files.remove(path.parts); });
    lua_pushboolean(L, there);
    return 1;
}

std::string lowered(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// by LeakD - leakd.fr
std::string optionalString(lua_State* L, int idx) {
    return lua_isnoneornil(L, idx) ? std::string() : sys::checkString(L, idx);
}

std::vector<std::string> extensions(std::string_view filter) {
    std::vector<std::string> out;
    size_t at = 0;
    filter = filter.substr(0, 4096);
    while ((at = filter.find("*.", at)) != std::string_view::npos) {
        size_t end = filter.find_first_of("|;, ()", at);
        std::string_view ext = filter.substr(at + 1, end == std::string_view::npos ? end : end - at - 1);
        if (ext == ".*")
            return {};
        if (ext.size() > 1)
            out.push_back(lowered(ext));
        at += 2;
    }
    return out;
}

bool matches(const std::string& name, const std::vector<std::string>& wanted) {
    if (wanted.empty())
        return true;
    std::string lower = lowered(name);
    return std::any_of(wanted.begin(), wanted.end(), [&](const std::string& ext) {
        return lower.size() >= ext.size() && lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0;
    });
}

void collect(const sys::Vfs& files, std::vector<std::string>& parts, const std::string& prefix, sys::Vfs::Entry kind,
    const std::vector<std::string>& wanted, size_t limit, std::vector<std::string>& out) {
    if (parts.size() >= sys::Vfs::kMaxDepth)
        return;
    for (const std::string& name : files.list(parts)) {
        if (out.size() >= limit)
            return;
        parts.push_back(name);
        sys::Vfs::Entry entry = files.entry(parts);
        if (entry == kind && (kind != sys::Vfs::Entry::File || matches(name, wanted)))
            out.push_back(prefix + name);
        if (entry == sys::Vfs::Entry::Folder)
            collect(files, parts, prefix + name + '\\', kind, wanted, limit, out);
        parts.pop_back();
    }
}

// leakd.fr
std::vector<std::string> workspaceEntries(lua_State* L, sys::Vfs::Entry kind, const std::vector<std::string>& wanted, size_t limit) {
    std::vector<std::string> parts, out;
    collect(sys::stateOf(L).vfs, parts, "", kind, wanted, limit, out);
    return out;
}

int answer(lua_State* L, const std::string& path) {
    lua_settop(L, 0);
    if (path.empty())
        lua_pushnil(L);
    else
        sys::pushString(L, path);
    return sys::yieldResults(L, 1, kDialogSeconds);
}

int openfiledialog(lua_State* L) {
    std::string filter = optionalString(L, 1);
    optionalString(L, 2);
    std::vector<std::string> found = workspaceEntries(L, sys::Vfs::Entry::File, extensions(filter), 1);
    return answer(L, found.empty() ? std::string() : found.front());
}

int openfilesdialog(lua_State* L) {
    std::string filter = optionalString(L, 1);
    optionalString(L, 2);
    std::vector<std::string> found = workspaceEntries(L, sys::Vfs::Entry::File, extensions(filter), kMaxListed);
    lua_settop(L, 0);
    lua_createtable(L, static_cast<int>(found.size()), 0);
    for (size_t i = 0; i < found.size(); ++i) {
        sys::pushString(L, found[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return sys::yieldResults(L, 1, kDialogSeconds);
}

int savefiledialog(lua_State* L) {
    optionalString(L, 1);
    std::string name = optionalString(L, 2);
    optionalString(L, 3);
    sys::Vfs::Path path = sys::Vfs::parse(name);
    return answer(L, path.refused() || path.trailingSlash || path.parts.empty() ? std::string() : name);
}

int openfolderdialog(lua_State* L) {
    optionalString(L, 1);
    std::vector<std::string> found = workspaceEntries(L, sys::Vfs::Entry::Folder, {}, 1);
    return answer(L, found.empty() ? std::string() : found.front());
}

// by Prostone
int getfilesize(lua_State* L) {
    sys::Vfs::Path path = sys::Vfs::parse(sys::checkString(L, 1));
    const std::string* data = path.refused() || path.trailingSlash ? nullptr : sys::stateOf(L).vfs.read(path.parts);
    if (!data)
        sys::fail(L, "file does not exist");
    lua_pushnumber(L, static_cast<double>(data->size()));
    return 1;
}

int openurl(lua_State* L) {
    std::optional<sys::net::Url> url = sys::net::parseUrl(sys::checkString(L, 1));
    if (!url || (url->scheme != "http" && url->scheme != "https"))
        sys::fail(L, "invalid URL, expected http:// or https://");
    return 0;
}

int alwaysFalse(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}

void open(Env& env) {
    if (!enabled(env))
        return;
    const ApiDesc& dofile = existing(env, "dofile");
    defineGlobal(env, "runfile", dofile.fn, nullptr, dofile.cont);
    defineGlobal(env, "writecustomasset", writecustomasset);
    defineGlobal(env, "openfiledialog", openfiledialog, nullptr, sys::resumeResults);
    defineGlobal(env, "openfilesdialog", openfilesdialog, nullptr, sys::resumeResults);
    defineGlobal(env, "savefiledialog", savefiledialog, nullptr, sys::resumeResults);
    defineGlobal(env, "openfolderdialog", openfolderdialog, nullptr, sys::resumeResults);

    static constexpr std::pair<const char*, const char*> aliases[] = {{"readarceusfile", "readfile"},
        {"writearceusfile", "writefile"}, {"doarceusfile", "dofile"}, {"listarceusfiles", "listfiles"},
        {"isarceusfile", "isfile"}, {"isarceusfolder", "isfolder"}, {"makearceusfolder", "makefolder"},
        {"deletearceusfile", "delfile"}, {"deletearceusfolder", "delfolder"}};
    for (const auto& [name, global] : aliases) {
        const ApiDesc& desc = existing(env, global);
        defineInLibrary(env, "arceus", name, desc.fn, nullptr, desc.cont);
    }
    static constexpr std::pair<const char*, lua_CFunction> functions[] = {{"getfilesize", getfilesize},
        {"writecustomasset", writecustomasset}, {"retrievecustomasset", retrievecustomasset}, {"iscustomasset", iscustomasset},
        {"deletecustomasset", deletecustomasset}, {"openurl", openurl}, {"is_ios", alwaysFalse}, {"is_vng", alwaysFalse}};
    for (const auto& [name, fn] : functions)
        defineInLibrary(env, "arceus", name, fn);
}

// made by Prostone - leakd.fr
const Module kModule{open, kOrder};

}
}
