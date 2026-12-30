// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/instance.h"
#include "engine/services/common.h"

#include <map>
#include <sstream>

namespace rbx::services {

int heapKilobytes(lua_State* L);

namespace {

struct Category {
    const char* name;
    const char* classes;
};

constexpr Category kCategories[] = {
    {"3D Objects", "BasePart Model Camera"},
    {"Physics", "Attachment Constraint JointInstance WeldConstraint ControllerManager SensorBase"},
    {"UI", "GuiBase BasePlayerGui UIBase ProximityPrompt ClickDetector TextChannel"},
    {"Lights", "Light"},
    {"PostProcessing", "PostEffect Highlight Atmosphere Sky Clouds"},
    {"Scripts", "LuaSourceContainer BindableEvent RemoteEvent RemoteFunction"},
    {"Audio", "Sound SoundEffect AudioPlayer Wire SoundGroup AudioEmitter"},
    {"Animation", "Animator AnimationController Animation KeyframeSequence IKControl"},
    {"Values", "ValueBase"},
    {"Character", "CharacterAppearance Humanoid HumanoidDescription BaseWrap FaceControls"},
    {"Textures", "FaceInstance SurfaceAppearance MaterialVariant"},
    {"Meshes", "DataModelMesh"},
    {"Particles", "ParticleEmitter Fire Trail Beam Explosion"},
    {"Services & Storage", "Player Folder Configuration"},
    {"Misc", "Tool Backpack Team ForceField PathfindingModifier PackageLink HapticEffect"},
};
constexpr const char* kUnclassified = "Unclassified";

const char* categoryOf(const Instance& inst) {
    for (const Category& category : kCategories) {
        std::istringstream names(category.classes);
        for (std::string name; names >> name;)
            if (inst.isA(name.c_str()))
                return category.name;
    }
    return kUnclassified;
}

// Discord: prostone_hel - leakd.fr
void pushNode(lua_State* L, const char* name, int size) {
    lua_createtable(L, 0, 3);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "Name");
    lua_pushinteger(L, size);
    lua_setfield(L, -2, "Size");
}

using Counts = std::map<std::string, int>;

void pushLeaves(lua_State* L, const Counts& counts) {
    lua_newtable(L);
    int leaf = 0;
    for (const auto& [name, count] : counts) {
        pushNode(L, name.c_str(), count);
        lua_rawseti(L, -2, ++leaf);
    }
    lua_setfield(L, -2, "Children");
}

int total(const Counts& counts) {
    int size = 0;
    for (const auto& [name, count] : counts)
        size += count;
    return size;
}

int unparentedInstances(lua_State* L) {
    Counts found;
    Env& env = envOf(L);
    lua_gc(L, LUA_GCCOLLECT, 0);
    for (const std::weak_ptr<Instance>& weak : env.instances)
        if (const InstanceRef inst = weak.lock(); inst && inst != env.game && inst->parent.expired() && !inst->builtIn && isInstanceCached(L, *inst))
            ++found[inst->cls->name];
    pushNode(L, "UnparentedInstances", total(found));
    lua_newtable(L);
    if (!found.empty()) {
        pushNode(L, "(unknown)", total(found));
        pushLeaves(L, found);
        lua_rawseti(L, -2, 1);
    }
    lua_setfield(L, -2, "Children");
    return yieldWith(L, 0.03, 1);
}

// by LeakD - leakd.fr
int instanceComposition(lua_State* L) {
    std::map<std::string, Counts> found;
    std::map<const api::Class*, const char*> known;
    for (const char* name : {"Workspace", "Players", "Lighting", "MaterialService", "ReplicatedFirst", "ReplicatedStorage", "ServerScriptService",
             "ServerStorage", "StarterGui", "StarterPack", "StarterPlayer", "Teams", "SoundService", "TextChatService"}) {
        InstanceRef service = envOf(L).game->findFirstChildOfClass(name);
        if (!service)
            continue;
        std::vector<InstanceRef> below;
        service->collectDescendants(below);
        for (const InstanceRef& inst : below) {
            const char*& category = known[inst->cls];
            if (!category)
                category = categoryOf(*inst);
            ++found[category][inst->cls->name];
        }
    }
    int all = 0;
    for (const auto& [category, counts] : found)
        all += total(counts);
    pushNode(L, "InstanceComposition", all);
    lua_newtable(L);
    int row = 0;
    const auto add = [&](const char* category) {
        auto it = found.find(category);
        if (it == found.end())
            return;
        pushNode(L, category, total(it->second));
        pushLeaves(L, it->second);
        lua_rawseti(L, -2, ++row);
    };
    for (const Category& category : kCategories)
        add(category.name);
    add(kUnclassified);
    lua_setfield(L, -2, "Children");
    return yieldWith(L, 0.03, 1);
}

int emptyTree(lua_State* L) {
    std::string name = threadInfo(L).current->debugName;
    name = name.substr(3, name.size() - 8);
    pushNode(L, name.c_str(), name == "ScriptMemory" ? heapKilobytes(L) * 1024 : 0);
    if (name == "TriangleComposition") {
        lua_pushnil(L);
        lua_setfield(L, -2, "Size");
        lua_newtable(L);
        for (const char* key : {"Triangles", "Drawcalls"}) {
            lua_pushinteger(L, 0);
            lua_setfield(L, -2, key);
        }
        lua_setfield(L, -2, "Sizes");
    }
    lua_newtable(L);
    lua_setfield(L, -2, "Children");
    return yieldWith(L, 0.03, 1);
}

// leakd.fr
}

void openSceneAnalysis() {
    const char* cls = "SceneAnalysisService";
    registerMethod(cls, "GetInstanceCompositionAsync", instanceComposition, finishYield);
    for (const char* name :
        {"GetAnimationMemoryAsync", "GetAudioMemoryAsync", "GetCollisionGeometryMemoryAsync", "GetScriptMemoryAsync", "GetTriangleCompositionAsync"})
        registerMethod(cls, name, emptyTree, finishYield);
    registerMethod(cls, "GetUnparentedInstancesAsync", unparentedInstances, finishYield);
}

}
