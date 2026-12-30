// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/account.h"
#include "engine/services/assets.h"
#include "engine/services/media.h"

#include "core/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rbx::services {
namespace {

constexpr double kCreateTime = 0.03, kRequestTime = 0.12;
constexpr int kMaxSide = 1024;

enum SourceType { kNone, kUri, kObject, kOpaque };

std::string method(lua_State* L) {
    const ApiDesc* desc = threadInfo(L).current;
    return std::string("AssetService:") + (desc ? desc->debugName : "");
}

bool standsIn(lua_State* L, const std::string& address) {
    if (!envOf(L).config.assetStandIns)
        return false;
    if (address.starts_with("rbxasset://") || address.starts_with("rbxthumb://"))
        return true;
    const std::optional<int64_t> id = assets::idOf(address);
    return id && *id >= 1000;
}

constexpr int kLoading = -1;
bool loaded = false;

bool mustLoad(lua_State* L, const std::string& address) { return !loaded && assets::begin(L, address); }

template <lua_CFunction Method>
int finishLoading(lua_State* L, int status) {
    const int n = finishYield(L, status);
    if (n != kLoading)
        return n;
    struct Second {
        Second() { loaded = true; }
        ~Second() { loaded = false; }
    } second;
    return Method(L);
}

// Discord: prostone_hel - leakd.fr
int giveObject(lua_State* L, const InstanceRef& object, double seconds = kCreateTime) {
    pushInstance(L, object);
    return loaded ? 1 : yieldWith(L, seconds, 1);
}

int createEditableImage(lua_State* L) {
    Args args(L);
    Vector2 size{512, 512};
    if (pushField(L, Args::at(1), "Size")) {
        std::optional<Variant> value = dt::toVariant(L, -1);
        const Vector2* given = value ? std::get_if<Vector2>(&*value) : nullptr;
        if (!given)
            raiseError(L, method(L) + ": Size Val should be a Vector2");
        size = *given;
        lua_pop(L, 1);
    }
    if (!(size.x >= 1 && size.y >= 1))
        raiseError(L, method(L) + " expects size.X and size.Y to be positive");
    if (!(size.x < kMaxSide + 1 && size.y < kMaxSide + 1))
        raiseError(L, method(L) + " expects size.X and size.Y to be less than 1024");
    pushInstance(L, makeImage(L, int(size.x), int(size.y)));
    return 1;
}

InstanceRef copyImage(lua_State* L, const ImageData& from) {
    InstanceRef copy = makeImage(L, from.width, from.height);
    if (copy)
        imageOf(copy)->pixels = from.pixels;
    return copy;
}

InstanceRef suppliedImage(lua_State* L, const std::string& address) {
    const assets::Contents contents = assets::contentsOf(L, address);
    if (!contents.bytes)
        return nullptr;
    const size_t memory = files::pngMemory(*contents.bytes);
    if (!memory && contents.downloaded && (contents.bytes->starts_with("\xff\xd8") || contents.bytes->starts_with("RIFF") || contents.bytes->starts_with("DDS ") || contents.bytes->starts_with("\xabKTX")))
        return nullptr;
    if (!memory)
        raiseError(L, "Failed to load texture, unexpected format");
    MemoryCharge work;
    work.set(L, memory);
    files::Image image;
    if (!files::readPng(*contents.bytes, image))
        raiseError(L, "Failed to load texture " + address);
    while (image.width > kMaxSide || image.height > kMaxSide) {
        files::Image half;
        half.width = std::max(1, image.width / 2);
        half.height = std::max(1, image.height / 2);
        half.pixels.resize(size_t(half.width) * half.height * 4);
        for (int y = 0; y < half.height; ++y)
            for (int x = 0; x < half.width; ++x)
                for (int c = 0; c < 4; ++c) {
                    auto at = [&](int dx, int dy) {
                        const int sx = std::min(x * 2 + dx, image.width - 1), sy = std::min(y * 2 + dy, image.height - 1);
                        return int(image.pixels[(size_t(sy) * image.width + sx) * 4 + c]);
                    };
                    half.pixels[(size_t(y) * half.width + x) * 4 + c] = uint8_t((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1)) / 4);
                }
        image = std::move(half);
    }
    InstanceRef made = makeImage(L, image.width, image.height);
    if (!made)
        raiseError(L, "not enough memory");
    imageOf(made)->pixels = std::move(image.pixels);
    return made;
}

// by LeakD - leakd.fr
InstanceRef suppliedMesh(lua_State* L, const std::string& address, bool fixedSize) {
    const assets::Contents contents = assets::contentsOf(L, address);
    if (!contents.bytes)
        return nullptr;
    MemoryCharge work;
    work.set(L, contents.bytes->size() * 6);
    files::Mesh mesh;
    InstanceRef made = files::readMesh(*contents.bytes, mesh) ? makeMeshFrom(L, mesh, fixedSize) : nullptr;
    if (!made && contents.downloaded && contents.bytes->starts_with("version "))
        return nullptr;
    if (!made)
        raiseError(L, "Failed to load mesh " + address);
    return made;
}

int createEditableImageAsync(lua_State* L) {
    Args args(L);
    const Content& content = args.get<Content>(1);
    if (content.sourceType == kObject || content.sourceType == kOpaque) {
        const ImageData* from = imageOf(content.object);
        if (!from)
            raiseError(L, method(L) + ": Object is expected to be an EditableImage");
        return giveObject(L, copyImage(L, *from));
    }
    if (mustLoad(L, content.uri))
        return yieldWith(L, kRequestTime, kLoading);
    if (InstanceRef supplied = content.uri.empty() ? nullptr : suppliedImage(L, content.uri))
        return giveObject(L, supplied, kRequestTime);
    if (content.uri.ends_with(".dds"))
        raiseError(L, "Failed to load texture, unexpected format");
    if (!standsIn(L, content.uri))
        raiseError(L, "Failed to load texture " + content.uri);
    assets::tellStandIn(L, method(L), content.uri, "a transparent image", ".png");
    return giveObject(L, makeImage(L, 512, 512), kRequestTime);
}

int createEditableMesh(lua_State* L) {
    Args args(L);
    pushInstance(L, makeMesh(L, nullptr, false));
    return 1;
}

int createEditableMeshAsync(lua_State* L) {
    Args args(L);
    const Content& content = args.get<Content>(1);
    std::optional<Variant> fixed = option(L, Args::at(2), "FixedSize", {api::TypeCategory::Primitive, "bool"});
    if (content.sourceType == kObject || content.sourceType == kOpaque) {
        const MeshData* from = meshOf(content.object);
        if (!from)
            raiseError(L, method(L) + ": Object is expected to be an EditableMesh.");
        return giveObject(L, makeMesh(L, from, fixed ? std::get<bool>(*fixed) : content.sourceType == kObject));
    }
    const bool fixedSize = fixed && std::get<bool>(*fixed);
    if (mustLoad(L, content.uri))
        return yieldWith(L, kRequestTime, kLoading);
    if (InstanceRef supplied = content.uri.empty() ? nullptr : suppliedMesh(L, content.uri, fixedSize))
        return giveObject(L, supplied, kRequestTime);
    if (!standsIn(L, content.uri))
        raiseError(L, "Failed to load mesh " + content.uri);
    assets::tellStandIn(L, method(L), content.uri, "a stand-in box", ".mesh");
    return giveObject(L, makeBoxMesh(L, {2, 2, 2}, fixedSize), kRequestTime);
}

// leakd.fr
int createDataModelContent(lua_State* L) {
    Args args(L);
    const Content& content = args.get<Content>(1);
    InstanceRef copy;
    if (content.sourceType == kObject) {
        if (const ImageData* image = imageOf(content.object))
            copy = copyImage(L, *image);
        else if (const MeshData* mesh = meshOf(content.object))
            copy = makeMesh(L, mesh, false);
    }
    if (content.sourceType != kObject || (!imageOf(content.object) && !meshOf(content.object)))
        raiseError(L, "The input content type is not supported by AssetService::CreateDataModelContentAsync yet!");
    dt::push(L, enumValue("CreateContentResult", copy ? "Success" : "StorageLimitExceeded"));
    dt::push(L, copy ? Content{kOpaque, {}, copy} : Content{});
    return yieldWith(L, kCreateTime, 2);
}

int meshPartFrom(lua_State* L, const Content& content, const MeshPartOptions& options);

int createMeshPart(lua_State* L) {
    Args args(L);
    const Content& content = args.get<Content>(1);
    MeshPartOptions options;
    if (lua_istable(L, Args::at(2)))
        for (int it = 0; (it = lua_rawiter(L, Args::at(2), it)) >= 0; lua_pop(L, 2)) {
            const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
            const api::EnumItem** slot = key == "CollisionFidelity" ? &options.collision
                                         : key == "RenderFidelity"  ? &options.render
                                         : key == "FluidFidelity"   ? &options.fluid
                                                                    : nullptr;
            if (!slot)
                raiseError(L, "'" + key + "' is not a valid MeshPart creation option");
            std::optional<Variant> value = dt::toVariant(L, -1);
            const EnumValue* e = value ? std::get_if<EnumValue>(&*value) : nullptr;
            if (!e || e->type != api::findEnum(key))
                raiseError(L, "'" + key + "' should be of type 'Enum." + key + "'");
            *slot = e->item;
        }
    return meshPartFrom(L, content, options);
}

int insertMeshPart(lua_State* L) {
    const std::string address = checkString(L, 2);
    MeshPartOptions options;
    options.collision = checkEnum(L, 3, "CollisionFidelity");
    options.render = checkEnum(L, 4, "RenderFidelity");
    return meshPartFrom(L, Content{kUri, address}, options);
}

// by Prostone
int meshPartFrom(lua_State* L, const Content& content, const MeshPartOptions& options) {
    InstanceRef object = content.object;
    if (content.sourceType == kUri) {
        if (mustLoad(L, content.uri))
            return yieldWith(L, kRequestTime, kLoading);
        object = suppliedMesh(L, content.uri, true);
        if (!object) {
            if (!standsIn(L, content.uri))
                raiseError(L, "Failed to load mesh " + content.uri);
            assets::tellStandIn(L, method(L), content.uri, "a stand-in box", ".mesh");
            object = makeBoxMesh(L, {2, 2, 2}, true);
        }
    } else if (content.sourceType == kNone) {
        raiseError(L, "Invalid Content.SourceType (None)");
    }
    const MeshData* mesh = meshOf(object);
    if (!mesh)
        raiseError(L, "Invalid Content.Object. Expected EditableMesh, got Object");
    if (!meshBounds(*mesh).triangles)
        raiseError(L, "Invalid mesh. Cannot create a MeshPart from an empty mesh. Mesh has no faces.");
    InstanceRef part = meshPartOf(L, *mesh, options);
    part->properties["MeshContent"] = content;
    if (content.sourceType == kUri)
        part->properties["MeshId"] = content.uri;
    return giveObject(L, part);
}

int applyMesh(lua_State* L) {
    Args args(L);
    InstanceRef part = self(L), from = args.object(1);
    if (!from && lua_isnoneornil(L, Args::at(1)))
        missingArgument(L, 1);
    if (!from || !from->isA("MeshPart"))
        raiseError(L, "ApplyMesh requires an MeshPart object");
    copyGeometry(L, *from, part);
    return 0;
}

int notYetEnabled(lua_State* L) {
    const ApiDesc* desc = threadInfo(L).current;
    raiseError(L, std::string(self(L)->cls->name) + ":" + (desc ? desc->debugName : "") + " is not yet enabled");
}

int withMaps(lua_State* L, const char* className, const std::string& name, std::initializer_list<const char*> keys, const char* suffix) {
    std::vector<std::pair<std::string, Content>> maps;
    for (const char* key : keys) {
        if (!pushField(L, Args::at(1), key))
            continue;
        std::optional<Variant> value = dt::toVariant(L, -1);
        lua_pop(L, 1);
        const Content* content = value ? std::get_if<Content>(&*value) : nullptr;
        if (!content || content->sourceType != kObject || !imageOf(content->object))
            raiseError(L, name + ": " + key + " value should be an EditableImage Content");
        maps.emplace_back(std::string(key) + suffix, *content);
    }
    if (maps.empty())
        raiseError(L, name + ": No Content Maps provided");
    InstanceRef made = createInstance(envOf(L), className);
    for (const auto& [property, content] : maps)
        setProperty(L, made, property, content);
    return giveObject(L, made);
}

// made by Prostone - leakd.fr
constexpr std::initializer_list<const char*> kDecalMaps = {
    "TextureContent", "NormalMapContent", "MetalnessMapContent", "RoughnessMapContent", "EmissiveMaskContent"};

int createDecal(lua_State* L) {
    Args args(L);
    return withMaps(L, "Decal", method(L), kDecalMaps, "");
}

int createTexture(lua_State* L) {
    Args args(L);
    return withMaps(L, "Texture", method(L), kDecalMaps, "");
}

int createSurface(lua_State* L) {
    Args args(L);
    return withMaps(L, "SurfaceAppearance", "AssetService:CreateSurfaceAppearance",
        {"ColorMap", "NormalMap", "MetalnessMap", "RoughnessMap", "EmissiveMask"}, "Content");
}

int getBundleDetails(lua_State* L) {
    Args args(L);
    if (!(args.num(1) >= 1))
        raiseError(L, "HTTP 400");
    lua_newtable(L);
    setField(L, "Id", args.num(1));
    setField(L, "Name", std::string("Bundle"));
    setField(L, "Description", std::string());
    setField(L, "BundleType", std::string("BodyParts"));
    for (const char* list : {"Items", "PriceDiscountDetails"}) {
        lua_newtable(L);
        lua_rawsetfield(L, -2, list);
    }
    return yieldWith(L, kRequestTime, 1);
}

int getAudioMetadata(lua_State* L) {
    Args args(L);
    const int list = Args::at(1), count = lua_objlen(L, list);
    if (count > 30)
        raiseError(L, "HTTP 400");
    lua_createtable(L, count, 0);
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, list, i);
        const std::string text = lua_isnumber(L, -1) || lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
        lua_pop(L, 1);
        const bool bare = !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
        const std::optional<int64_t> id = assets::idOf(bare ? "rbxassetid://" + text : text);
        lua_newtable(L);
        setField(L, "AssetId", std::to_string(id.value_or(0)));
        if (id && *id > 0) {
            setField(L, "Title", std::string("Audio"));
            setField(L, "Artist", std::string("Roblox"));
            setField(L, "Duration", 60.0);
            setField(L, "AudioType", enumValue("AudioSubType", "SoundEffect"));
        }
        lua_rawseti(L, -2, i);
    }
    return yieldWith(L, kRequestTime, 1);
}

// LeakD Env Logger
int getPackage(lua_State* L) {
    Args args(L);
    raiseError(L, "HTTP 404");
}

int getCreator(lua_State* L) {
    Args args(L);
    raiseError(L, "AssetService:GetCreatorAssetID error: HTTP unknown error (HttpError: DnsResolve)");
}

int getGamePlaces(lua_State* L) {
    lua_newtable(L);
    lua_newtable(L);
    lua_newtable(L);
    setField(L, "Name", envOf(L).game->name);
    setField(L, "PlaceId", double(envOf(L).config.placeId));
    lua_rawseti(L, -2, 1);
    lua_rawseti(L, -2, 1);
    pushPages(L, "StandardPages");
    return yieldWith(L, kRequestTime, 1);
}

int getLatestVersion(lua_State* L) {
    Args args(L);
    const std::optional<int64_t> id = assets::idOf(args.get<Content>(1).uri);
    if (!id || *id <= 0)
        raiseError(L, "HTTP 400");
    dt::push(L, Content{kUri, "rbxassetid://" + std::to_string(*id) + "&version=1"});
    return yieldWith(L, kRequestTime, 1);
}

int loadAsset(lua_State* L) {
    Args args(L);
    raiseError(L, "LoadAssetAsync cannot be used to load assets from the client");
}

int searchAudio(lua_State* L) {
    Args args(L);
    if (!args.object(1))
        raiseError(L, "Unable to cast value to Object");
    lua_newtable(L);
    lua_newtable(L);
    lua_rawseti(L, -2, 1);
    pushPages(L, "AudioPages");
    return yieldWith(L, kRequestTime, 1);
}

// by LeakD
}

void openAssetService() {
    struct Entry {
        const char* name;
        lua_CFunction fn;
        bool yields = true;
    };
    const Entry methods[] = {{"CreateEditableImage", createEditableImage, false}, {"CreateEditableMesh", createEditableMesh, false},
        {"GetComposedDecalLayers", notYetEnabled, false}, {"ComposeDecalAsync", notYetEnabled}, {"CreateDataModelContentAsync", createDataModelContent},
        {"CreateDecalAsync", createDecal}, {"CreateTextureAsync", createTexture},
        {"CreateSurfaceAppearanceAsync", createSurface}, {"GetBundleDetailsAsync", getBundleDetails},
        {"GetAudioMetadataAsync", getAudioMetadata}, {"GetAssetIdsForPackageAsync", getPackage}, {"GetAssetIdsForPackage", getPackage},
        {"GetCreatorAssetID", getCreator}, {"GetGamePlacesAsync", getGamePlaces}, {"GetLatestVersionUriAsync", getLatestVersion},
        {"LoadAssetAsync", loadAsset}, {"SearchAudioAsync", searchAudio}, {"SearchAudio", searchAudio}};
    for (const Entry& entry : methods)
        registerMethod("AssetService", entry.name, entry.fn, entry.yields ? finishYield : nullptr);
    registerMethod("AssetService", "CreateEditableImageAsync", createEditableImageAsync, finishLoading<createEditableImageAsync>);
    registerMethod("AssetService", "CreateEditableMeshAsync", createEditableMeshAsync, finishLoading<createEditableMeshAsync>);
    registerMethod("AssetService", "CreateMeshPartAsync", createMeshPart, finishLoading<createMeshPart>);
    registerMethod("InsertService", "CreateMeshPartAsync", insertMeshPart, finishLoading<insertMeshPart>);
    registerMethod("MeshPart", "ApplyMesh", applyMesh);
    registerMethod("MeshPart", "GetSurfaceSlotsAsync", notYetEnabled);
}

}
