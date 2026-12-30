// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/services/common.h"
#include "engine/services/media_files.h"
#include "engine/services/memory_charge.h"

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace rbx::services {

class Args {
public:
    explicit Args(lua_State* L);

    static int at(int i) { return i + 1; }
    bool given(int i) const;
    double num(int i) const;
    int integer(int i) const;
    bool flag(int i) const;
    const std::string& str(int i) const;
    InstanceRef object(int i) const;
    const api::EnumItem* item(int i) const;
    template <class T>
    const T& get(int i) const {
        static const T empty{};
        const T* value = std::get_if<T>(&value_(i));
        return value ? *value : empty;
    }

private:
    const Variant& value_(int i) const;
    lua_State* L_;
    std::vector<Variant> values_;
};

Variant checkValue(lua_State* L, int idx, const api::ValueType& type);

bool pushField(lua_State* L, int table, const char* key);
std::optional<Variant> option(lua_State* L, int table, const char* key, const api::ValueType& type);
const api::EnumItem* enumOption(lua_State* L, int table, const char* key, const char* enumName);

// by LeakD
void pushText(lua_State* L, std::string_view text);
void pushNumbers(lua_State* L, const std::vector<double>& list);
void pushStrings(lua_State* L, const std::vector<std::string>& list);
template <class T>
void pushValues(lua_State* L, const std::vector<T>& list) {
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        dt::push(L, Variant(list[i]));
        lua_rawseti(L, -2, int(i + 1));
    }
}
void setField(lua_State* L, const char* key, const Variant& value);
std::string_view bufferAt(lua_State* L, int idx);
void pushBuffer(lua_State* L, std::string_view bytes);

struct ImageData {
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;
    MemoryCharge charge;
};
ImageData* imageOf(const InstanceRef& object);
InstanceRef makeImage(lua_State* L, int width, int height);
void openEditableImage();

struct MeshData;
MeshData* meshOf(const InstanceRef& object);
InstanceRef makeMesh(lua_State* L, const MeshData* copyOf, bool fixedSize);
struct MeshBounds {
    Vector3 size, centre;
    int triangles = 0;
};
MeshBounds meshBounds(const MeshData& mesh);
struct MeshTriangle {
    std::array<Vector3, 3> position;
    std::array<Vector2, 3> uv;
};
std::vector<MeshTriangle> meshTriangles(const MeshData& mesh);
Vector3 closestWeights(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c);
InstanceRef makeBoxMesh(lua_State* L, const Vector3& size, bool fixedSize);
InstanceRef makeMeshFrom(lua_State* L, const files::Mesh& file, bool fixedSize);
void openEditableMesh();

struct MeshPartOptions {
    const api::EnumItem* collision = nullptr;
    const api::EnumItem* render = nullptr;
    const api::EnumItem* fluid = nullptr;
};
InstanceRef meshPartOf(lua_State* L, const MeshData& mesh, const MeshPartOptions& options);
void copyGeometry(lua_State* L, const Instance& from, const InstanceRef& to);

// Discord: prostone_hel - leakd.fr
void openAssetService();
void openVoxels();
void openSolidModelling();
void openEncoding();
void openReflectionService(Env& env);
void openStyles();
void openAvatar();
void openEffects();
void fillUserGameSettings(const InstanceRef& settings);
void openMedia(Env& env);

std::vector<InstanceRef> queryDescendants(lua_State* L, const InstanceRef& root, std::string_view selector);
void stylesTouched(lua_State* L);
void styleLinksMoved(lua_State* L, const std::vector<InstanceRef>& subtree);

}
