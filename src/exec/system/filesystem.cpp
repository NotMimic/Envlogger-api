// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/crypto.h"
#include "exec/system/system.h"

#include "engine/engine.h"
#include "engine/observer.h"
#include "engine/scheduler.h"
#include "engine/services/assets.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>

namespace rbx::exec::system {
namespace {

template <class Change>
bool charged(lua_State* L, size_t incoming, Change change) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + incoming > env.memoryLimit)
        return false;
    Vfs& vfs = stateOf(L).vfs;
    size_t before = vfs.bytes();
    bool ok = change(vfs);
    env.engineBytes += vfs.bytes();
    env.engineBytes -= std::min(env.engineBytes, before);
    return ok;
}

bool unseen(lua_State* L, const Vfs::Path& path) {
    return path.refused() || path.trailingBlank || stateOf(L).vfs.entry(path.folder) == Vfs::Entry::None;
}

bool folderUnseen(lua_State* L, const Vfs::Path& path) {
    return path.outside() || path.blocked || stateOf(L).vfs.entry(path.folder) == Vfs::Entry::None;
}

const std::string& existing(lua_State* L, const Vfs::Path& path) {
    const std::string* data = path.trailingSlash ? nullptr : stateOf(L).vfs.read(path.parts);
    if (!data)
        fail(L, "file does not exist");
    return *data;
}

int readfile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (unseen(L, path)) {
        lua_pushnil(L);
        return 1;
    }
    const std::string& data = existing(L, path);
    if (CodeObserver* observer = envOf(L).observer.get())
        observer->given(L, "readfile", path.parts.back(), data);
    pushString(L, data);
    return 1;
}

// LeakD Env Logger
int writefile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    std::string data = checkString(L, 2);
    if (path.refused())
        fail(L, "invalid file path");
    if (path.trailingSlash || !charged(L, data.size(), [&](Vfs& vfs) { return vfs.write(path.parts, data); }))
        fail(L, "could not create or write to file");
    return 0;
}

int appendfile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    std::string data = checkString(L, 2);
    if (unseen(L, path) || path.parts.empty())
        return 0;
    existing(L, path);
    if (!charged(L, data.size(), [&](Vfs& v) { return v.append(path.parts, data); }))
        fail(L, "could not create or write to file");
    return 0;
}

int isfile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    lua_pushboolean(L, !unseen(L, path) && !path.trailingSlash && stateOf(L).vfs.entry(path.parts) == Vfs::Entry::File);
    return 1;
}

int isfolder(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    bool found = false;
    if (!path.rooted) {
        if (path.drive || path.above)
            found = path.above <= 1 && path.parts.empty();
        else
            found = !folderUnseen(L, path) && stateOf(L).vfs.entry(path.parts) == Vfs::Entry::Folder;
    }
    lua_pushboolean(L, found);
    return 1;
}

int makefolder(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (path.drive || path.above)
        return 0;
    if (!charged(L, 0, [&](Vfs& vfs) { return vfs.makeFolders(path.parts); }))
        fail(L, "could not create directory");
    return 0;
}

// by LeakD
int listfiles(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (folderUnseen(L, path)) {
        lua_pushnil(L);
        return 1;
    }
    Vfs& vfs = stateOf(L).vfs;
    if (vfs.entry(path.parts) != Vfs::Entry::Folder)
        fail(L, "directory does not exist");
    std::string prefix;
    for (const std::string& part : vfs.named(path.folder))
        prefix += part + '\\';
    if (!path.last.empty())
        prefix += path.last + '\\';
    std::vector<std::string> names = vfs.list(path.parts);
    lua_createtable(L, static_cast<int>(names.size()), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        pushString(L, prefix + names[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int delfile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (unseen(L, path))
        return 0;
    existing(L, path);
    charged(L, 0, [&](Vfs& vfs) { return vfs.remove(path.parts); });
    return 0;
}

int delfolder(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (folderUnseen(L, path) || path.parts.empty())
        return 0;
    if (stateOf(L).vfs.entry(path.parts) != Vfs::Entry::Folder)
        fail(L, "file does not exist");
    charged(L, 0, [&](Vfs& vfs) { return vfs.remove(path.parts); });
    return 0;
}

int loadfile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (unseen(L, path)) {
        lua_pushnil(L);
        return 1;
    }
    std::string source = existing(L, path);
    std::string error;
    bool ok = compileForCaller(L, "@" + path.parts.back(), source, error);
    codeLoaded(L, "loadfile", path.parts.back(), source, ok ? L : nullptr, error);
    if (ok)
        return 1;
    lua_pushnil(L);
    pushString(L, error);
    return 2;
}

// Discord: prostone_hel - leakd.fr
int dofile(lua_State* L) {
    Vfs::Path path = Vfs::parse(checkString(L, 1));
    if (unseen(L, path))
        return 0;
    std::string source = existing(L, path);
    Env& env = envOf(L);
    lua_State* co = env.newScriptThread(L, threadInfo(L).identity);
    threadInfo(co).scope = env.nextCallbackId++;
    if (env.log.enabled && !threadInfo(L).internal) {
        log::Event load;
        load.kind = log::Kind::Load;
        load.seq = env.nextSeq++;
        load.target = "dofile";
        load.callbackId = threadInfo(co).scope;
        load.args.push_back(log::captureString(source.data(), source.size()));
        logEvent(L, std::move(load));
    }
    std::string error;
    bool ok = compileAndLoad(co, "@" + env.mainChunk, source, 0, error);
    codeLoaded(L, "dofile", path.parts.back(), source, ok ? co : nullptr, error);
    if (ok) {
        env.scheduler->queueChunk(co, 0);
    } else {
        pushString(co, error);
        reportUncaughtError(env, co);
    }
    lua_pop(L, 1);
    return 0;
}

int getcustomasset(lua_State* L) {
    std::string text = checkString(L, 1);
    Vfs::Path path = Vfs::parse(text);
    State& state = stateOf(L);
    if (path.refused() || path.trailingSlash || state.vfs.entry(path.parts) != Vfs::Entry::File)
        fail(L, "file \"" + text.substr(0, text.find('\0')) + "\" does not exist");
    const std::string id = "rbxasset://" + crypto::hex(crypto::digest(crypto::Hash::Md5, state.assetSalt)) + "/" + state.vfs.named(path.parts).back();
    assets::registerContents(L, id, *state.vfs.read(path.parts));
    pushString(L, id);
    return 1;
}

void openFilesystem(Env& env) {
    global(env, "readfile", readfile);
    global(env, "writefile", writefile);
    global(env, "appendfile", appendfile);
    global(env, "listfiles", listfiles);
    global(env, "makefolder", makefolder);
    global(env, "isfile", isfile);
    global(env, "isfolder", isfolder);
    global(env, "delfile", delfile);
    global(env, "delfolder", delfolder);
    global(env, "loadfile", loadfile);
    global(env, "dofile", dofile);
    global(env, "getcustomasset", getcustomasset);
    global(env, "getsynasset", getcustomasset);
}

// by LeakD - leakd.fr
const Module kModule{openFilesystem};

}
}
