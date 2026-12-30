// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/instances/common.h"

#include "engine/internal.h"
#include "engine/services/assets.h"
#include "exec/system/system.h"

#include "lua.h"
#include "lualib.h"

#include <set>
#include <string>
#include <vector>

namespace rbx::exec::instances {
namespace {

constexpr size_t kMaxFile = size_t(64) << 20;

struct Options {
    std::string fileName;
    bool decompile = false;
    bool nilInstances = false;
    bool removeCharacters = true;
    bool savePlayers = false;
    bool ignoreDefaults = true;
    bool isolateStarterPlayer = true;
    std::set<std::string> ignoredNames = {"Chat", "CoreGui", "CorePackages"};
    std::set<const Instance*> ignored;
};

bool flag(lua_State* L, int table, const char* name, bool fallback) {
    lua_rawgetfield(L, table, name);
    bool value = lua_isboolean(L, -1) ? lua_toboolean(L, -1) != 0 : fallback;
    lua_pop(L, 1);
    return value;
}

Options readOptions(lua_State* L, int table) {
    Options options;
    lua_rawgetfield(L, table, "FileName");
    if (lua_type(L, -1) == LUA_TSTRING)
        options.fileName = lua_tostring(L, -1);
    lua_pop(L, 1);
    options.decompile = flag(L, table, "Decompile", options.decompile);
    options.nilInstances = flag(L, table, "NilInstances", options.nilInstances);
    options.removeCharacters = flag(L, table, "RemovePlayerCharacters", options.removeCharacters);
    options.savePlayers = flag(L, table, "SavePlayers", options.savePlayers);
    options.ignoreDefaults = flag(L, table, "IgnoreDefaultProps", options.ignoreDefaults);
    options.isolateStarterPlayer = flag(L, table, "IsolateStarterPlayer", options.isolateStarterPlayer);
    lua_rawgetfield(L, table, "DecompileIgnore");
    if (lua_istable(L, -1)) {
        options.ignoredNames.clear();
        for (int it = 0; (it = lua_rawiter(L, -1, it)) >= 0; lua_pop(L, 2)) {
            if (lua_type(L, -1) == LUA_TSTRING)
                options.ignoredNames.insert(lua_tostring(L, -1));
            else if (InstanceRef instance = toInstance(L, -1))
                options.ignored.insert(instance.get());
        }
    }
    lua_pop(L, 1);
    return options;
}

// by LeakD - leakd.fr
bool leftAsIs(const Options& options, const InstanceRef& script) {
    for (InstanceRef at = script; at; at = at->parent.lock())
        if (options.ignored.count(at.get()) || options.ignoredNames.count(at->name) || options.ignoredNames.count(at->cls->name))
            return true;
    return false;
}

struct Decompiler {
    int ref = 0;
};

std::string decompiled(lua_State* L, const InstanceRef& script) {
    lua_rawcheckstack(L, 3);
    lua_getref(L, moduleState<Decompiler>(L).ref);
    pushInstance(L, script);
    Quietly quietly(L);
    lua_pcall(L, 1, 1, 0);
    size_t size = 0;
    const char* text = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &size) : "";
    std::string source(text, size);
    lua_pop(L, 1);
    return source;
}

void setSource(model::Document& document, size_t item, std::string source) {
    const uint32_t name = document.intern("Source");
    model::Value value{model::Type::String, std::move(source), 0};
    for (model::Property& property : document.items[item].properties)
        if (property.name == name) {
            property.value = std::move(value);
            return;
        }
    document.items[item].properties.push_back({name, std::move(value)});
}

template <class Belongs>
void intoFolder(model::Document& document, const char* name, Belongs belongs) {
    const int32_t folder = int32_t(document.items.size());
    bool any = false;
    for (int32_t i = 0; i < folder; ++i)
        if (belongs(size_t(i))) {
            document.items[i].parent = folder;
            any = true;
        }
    if (!any)
        return;
    model::Item item{document.intern("Folder")};
    item.properties.push_back({document.intern("Name"), {model::Type::String, std::string(name), 0}});
    document.items.push_back(std::move(item));
    document.order.push_back(folder);
}

// leakd.fr
void tellSaved(lua_State* L, const std::string& name, size_t objects, size_t scripts, size_t bytes) {
    if (!envOf(L).log.enabled || threadInfo(L).internal)
        return;
    log::Event e;
    e.kind = log::Kind::Hint;
    e.message = "saveinstance wrote \"" + name + "\" in the script's own workspace folder, not on this computer: " +
                std::to_string(objects) + " objects, " + std::to_string(scripts) + " of them scripts, " + std::to_string(bytes) + " bytes";
    logEvent(L, std::move(e));
}

int saveinstance(lua_State* L) {
    InstanceRef object = toInstance(L, 1);
    const int table = lua_istable(L, 1) ? 1 : 2;
    if (object && object->isA("DataModel"))
        object = nullptr;
    const Options options = lua_istable(L, table) ? readOptions(L, table) : Options();

    Env& env = envOf(L);
    std::set<const Instance*> playerCharacters;
    if (InstanceRef players = service(L, "Players"))
        for (const InstanceRef& player : players->children) {
            if (!player->isA("Player"))
                continue;
            Variant model = getProperty(*player, "Character");
            if (const InstanceRef* found = std::get_if<InstanceRef>(&model); found && *found)
                playerCharacters.insert(found->get());
        }
    std::vector<InstanceRef> roots = object ? std::vector<InstanceRef>{object} : env.game->children;
    if (!object && options.nilInstances)
        for (const std::weak_ptr<Instance>& weak : env.instances)
            if (InstanceRef instance = weak.lock();
                instance && instance->parent.expired() && !instance->isA("DataModel") && isInstanceCached(L, *instance))
                roots.push_back(instance);

    assets::SaveOptions what;
    what.defaults = !options.ignoreDefaults;
    std::vector<const Instance*> kept;
    what.keep = [&](const Instance& instance) {
        const bool person = instance.isA("Player") || playerCharacters.count(&instance);
        const bool wanted = &instance == object.get() || (instance.isA("Player") ? options.savePlayers : !options.removeCharacters);
        const bool keep = person ? wanted : instance.archivable;
        if (keep)
            kept.push_back(&instance);
        return keep;
    };
    model::Document document;
    if (!assets::save(roots, what, document) || kept.size() != document.items.size())
        raiseError(L, "saveinstance: the place is too large");

// by Prostone
    size_t scripts = 0;
    for (size_t i = 0; i < kept.size(); ++i) {
        if (!kept[i]->isA("LuaSourceContainer"))
            continue;
        ++scripts;
        if (!options.decompile)
            continue;
        InstanceRef script = std::const_pointer_cast<Instance>(kept[i]->shared_from_this());
        if (!leftAsIs(options, script))
            setSource(document, i, decompiled(L, script));
    }
    if (!object) {
        intoFolder(document, "Nil Instances", [&](size_t i) { return document.items[i].parent < 0 && kept[i]->parent.expired(); });
        if (options.isolateStarterPlayer)
            intoFolder(document, "StarterPlayer", [&](size_t i) {
                const int32_t parent = document.items[i].parent;
                return parent >= 0 && size_t(parent) < kept.size() && kept[parent]->isA("StarterPlayer");
            });
    }
    const std::string text = model::writeXml(document, kMaxFile);
    if (text.empty())
        raiseError(L, "saveinstance: the place is too large");

    std::string name = options.fileName.empty() ? "place_" + std::to_string(env.config.placeId) : options.fileName;
    if (!name.ends_with(".rbxlx") && !name.ends_with(".rbxmx"))
        name += object ? ".rbxmx" : ".rbxlx";
    system::Vfs::Path path = system::Vfs::parse(name);
    if (path.refused() || !system::stateOf(L).vfs.write(path.parts, text))
        raiseError(L, "saveinstance: cannot write '" + name + "'");
    tellSaved(L, name, kept.size(), scripts, text.size());
    lua_newthread(L);
    return 1;
}

void open(Env& env) {
    defineGlobal(env, "saveinstance", saveinstance);
}

void keepDecompiler(Env& env) {
    lua_State* L = env.L;
    pushGenv(env);
    lua_rawgetfield(L, -1, "decompile");
    moduleState<Decompiler>(L).ref = lua_ref(L, -1);
    lua_pop(L, 2);
}

// made by Prostone - leakd.fr
const Module kModule{open};
const Module kDecompiler{keepDecompiler, 90};

}
}
