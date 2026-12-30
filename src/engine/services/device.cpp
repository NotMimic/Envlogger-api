// LeakD Env Logger - by Prostone - leakd.fr
#include "core/tags.h"
#include "engine/internal.h"
#include "engine/scheduler.h"
#include "engine/services/account.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace rbx::services {
namespace {

constexpr double kRequestTime = 0.12;

int nothing(lua_State*) { return 0; }

int no(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}

int identityFrame(lua_State* L) {
    checkEnum(L, 2, "UserCFrame");
    dt::push(L, CFrame{});
    return 1;
}

void captureTells(lua_State* L, const char* event) {
    fire(L, getService(envOf(L), "CaptureService"), event, {enumValue("CaptureType", "Screenshot")});
}

int deliverCapture(lua_State* L) {
    Env& env = envOf(L);
    lua_State* co = env.newScriptThread(L, env.config.threadIdentity);
    const uint32_t id = uint32_t(lua_tointeger(L, lua_upvalueindex(2)));
    threadInfo(co).scope = id;
    int given = 0;
    lua_pushvalue(L, lua_upvalueindex(1));
    for (int i = 3; i <= 4; ++i)
        if (!lua_isnil(L, lua_upvalueindex(i))) {
            lua_pushvalue(L, lua_upvalueindex(i));
            ++given;
        }
    lua_xmove(L, co, given + 1);
    env.scheduler->deferHandler(co, given, id, {});
    captureTells(L, "CaptureEnded");
    return 0;
}

// by Prostone
struct CaptureData {
    int taken = 0;
};

template <class Push>
int capture(lua_State* L, Push push) {
    checkFunction(L, 2);
    Env& env = envOf(L);
    if (++stateOf<CaptureData>(self(L)).taken > 1000)
        return 0;
    captureTells(L, "CaptureBegan");
    const uint32_t id = env.nextCallbackId++;
    logConnection(L, id, lua_gettop(L));
    lua_pushvalue(L, 2);
    lua_pushinteger(L, int(id));
    push(env);
    lua_xmove(L, env.L, 4);
    delayCall(env, 1.0 / 30, deliverCapture, 4);
    return 0;
}

int takeCapture(lua_State* L) {
    return capture(L, [L](Env& env) {
        const InstanceRef made = make(env, nullptr, "ScreenshotCapture");
        made->properties["CaptureTime"] = DateTime{int64_t(env.unixSeconds() * 1000)};
        made->properties["CaptureType"] = enumValue("CaptureType", "Screenshot");
        made->properties["SourcePlaceId"] = getProperty(*env.game, "PlaceId");
        made->properties["SourceUniverseId"] = getProperty(*env.game, "GameId");
        dt::push(L, enumValue("ScreenshotCaptureResult", "Success"));
        pushInstance(L, made);
    });
}

int captureScreenshot(lua_State* L) {
    return capture(L, [L](Env&) {
        lua_pushnil(L);
        lua_pushstring(L, ("rbxtemp://" + std::to_string(stateOf<CaptureData>(self(L)).taken)).c_str());
    });
}

int requestNavigation(lua_State* L) {
    const CFrame to = checkCFrame(L, 2);
    fire(L, self(L), "NavigationRequested", {to, enumValue("UserCFrame", checkEnum(L, 3, "UserCFrame")->name)});
    return 0;
}

// made by Prostone - leakd.fr
int galleryPermission(lua_State* L) {
    checkEnum(L, 2, "CaptureGalleryPermission");
    lua_pushboolean(L, false);
    return yieldWith(L, kRequestTime, 1);
}

int readGallery(lua_State* L) {
    dt::push(L, enumValue("ReadCapturesFromGalleryResult", "NeedPermission"));
    lua_newtable(L);
    return yieldWith(L, kRequestTime, 2);
}

int startUpload(lua_State* L) {
    dt::push(L, enumValue("UploadCaptureResult", "NeedPermission"));
    lua_pushliteral(L, "");
    return yieldWith(L, kRequestTime, 2);
}

int startVideo(lua_State* L) {
    checkFunction(L, 2);
    dt::push(L, enumValue("VideoCaptureStartedResult", "NoDeviceSupport"));
    return yieldWith(L, kRequestTime, 1);
}

struct VRData {
    std::map<int, std::string> touchpads;
};

int getTouchpadMode(lua_State* L) {
    int pad = checkEnum(L, 2, "VRTouchpad")->value;
    const std::map<int, std::string>& modes = stateOf<VRData>(self(L)).touchpads;
    auto it = modes.find(pad);
    dt::push(L, enumValue("VRTouchpadMode", it == modes.end() ? "VirtualThumbstick" : it->second.c_str()));
    return 1;
}

int setTouchpadMode(lua_State* L) {
    const api::EnumItem* pad = checkEnum(L, 2, "VRTouchpad");
    const api::EnumItem* mode = checkEnum(L, 3, "VRTouchpadMode");
    stateOf<VRData>(self(L)).touchpads[pad->value] = mode->name;
    fire(L, self(L), "TouchpadModeChanged",
        {enumValue("VRTouchpad", pad->name), enumValue("VRTouchpadMode", mode->name)});
    return 0;
}

// LeakD Env Logger
int userCFrameEnabled(lua_State* L) {
    checkEnum(L, 2, "UserCFrame");
    return no(L);
}

struct MotorData {
    std::map<std::pair<int, int>, int> values;
};

int setMotor(lua_State* L) {
    MotorData& data = stateOf<MotorData>(self(L));
    std::pair<int, int> key{checkEnum(L, 2, "UserInputType")->value, checkEnum(L, 3, "VibrationMotor")->value};
    int count = std::clamp(lua_gettop(L) - 3, 0, 8);
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; ++i) {
        if (lua_type(L, 4 + i) == LUA_TNUMBER && std::abs(lua_tonumber(L, 4 + i)) <= std::numeric_limits<float>::max())
            lua_pushnumber(L, float(lua_tonumber(L, 4 + i)));
        else
            lua_pushvalue(L, 4 + i);
        lua_rawseti(L, -2, i + 1);
    }
    if (auto it = data.values.find(key); it != data.values.end())
        lua_unref(L, it->second);
    data.values[key] = lua_ref(L, -1);
    lua_pop(L, 1);
    return 0;
}

int getMotor(lua_State* L) {
    const MotorData& data = stateOf<MotorData>(self(L));
    std::pair<int, int> key{checkEnum(L, 2, "UserInputType")->value, checkEnum(L, 3, "VibrationMotor")->value};
    auto it = data.values.find(key);
    if (it == data.values.end())
        return 0;
    lua_getref(L, it->second);
    int list = lua_gettop(L), count = lua_objlen(L, list);
    for (int i = 1; i <= count; ++i)
        lua_rawgeti(L, list, i);
    return count;
}

int motorQuery(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    checkEnum(L, 3, "VibrationMotor");
    return no(L);
}

// by LeakD
int vibrationQuery(lua_State* L) {
    checkEnum(L, 2, "UserInputType");
    return no(L);
}

struct WaveData {
    std::vector<int> keys;
};

bool isCustom(const Instance& effect) { return enumNumber(effect, "Type") == 0; }

double timeOfKey(lua_State* L, int idx) {
    lua_getfield(L, idx, "Time");
    double time = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return std::isfinite(time) ? time : 0;
}

int setWaveformKeys(lua_State* L) {
    if (!lua_istable(L, 2))
        castError(L, 2, "Array");
    WaveData& data = stateOf<WaveData>(self(L));
    if (!isCustom(*self(L)))
        raiseError(L, "Cannot modify non-custom haptic effect!");
    std::vector<std::pair<double, int>> keys;
    int n = std::min(lua_objlen(L, 2), 1000);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        if (!lua_touserdatatagged(L, -1, kTagFloatCurveKey))
            castError(L, lua_gettop(L), "FloatCurveKey");
        lua_pop(L, 1);
    }
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        keys.emplace_back(timeOfKey(L, lua_gettop(L)), lua_ref(L, -1));
        lua_pop(L, 1);
    }
    std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (int ref : data.keys)
        lua_unref(L, ref);
    data.keys.clear();
    for (const auto& [_, ref] : keys)
        data.keys.push_back(ref);
    return 0;
}

// Discord: prostone_hel - leakd.fr
int getWaveformKeys(lua_State* L) {
    const WaveData& data = stateOf<WaveData>(self(L));
    if (!isCustom(*self(L)))
        raiseError(L, "HapticEffect.Type is not Custom");
    lua_createtable(L, int(data.keys.size()), 0);
    for (size_t i = 0; i < data.keys.size(); ++i) {
        lua_getref(L, data.keys[i]);
        lua_rawseti(L, -2, int(i) + 1);
    }
    return 1;
}

int enableCursor(lua_State* L) {
    if (!lua_isnoneornil(L, 2)) {
        InstanceRef at = checkClass(L, 2, "GuiObject");
        while (at && !at->isA("BasePlayerGui"))
            at = at->parent.lock();
        if (!at)
            raiseError(L, "EnableGamepadCursor: guiObject must be a descendant of a BasePlayerGui");
    }
    setProperty(L, self(L), "GamepadCursorEnabled", true);
    return 0;
}

int disableCursor(lua_State* L) {
    setProperty(L, self(L), "GamepadCursorEnabled", false);
    return 0;
}

int insetArea(lua_State* L) {
    std::string_view insets = checkEnum(L, 2, "ScreenInsets")->name;
    Vector2 view{1920, 1080};
    Env& env = envOf(L);
    InstanceRef workspace = getService(env, "Workspace");
    if (InstanceRef camera = workspace ? workspace->findFirstChildOfClass("Camera") : nullptr) {
        Variant size = getProperty(*camera, "ViewportSize");
        if (const Vector2* v = std::get_if<Vector2>(&size))
            view = *v;
    }
    const float bar = 58, buttons = 208;
    Rect area{{0, insets == "CoreUISafeInsets" ? 0 : -bar}, {view.x, view.y - bar}};
    if (insets == "TopbarSafeInsets")
        area = {{buttons, -bar}, {view.x, 0}};
    dt::push(L, area);
    return 1;
}

// by LeakD - leakd.fr
int createVirtualInput(lua_State* L) {
    Env& env = envOf(L);
    if (env.memoryUsed + env.engineBytes + (16u << 10) > env.memoryLimit)
        raiseError(L, "not enough memory");
    InstanceRef input = make(env, nullptr, "VirtualInput");
    if (!input)
        raiseError(L, "not enough memory");
    pushInstance(L, input);
    return 1;
}

}

void openDevice() {
    registerMethod("CaptureService", "CaptureScreenshot", captureScreenshot);
    for (const char* method : {"PromptSaveCapturesToGallery", "PromptShareCapture", "StopVideoCapture"})
        registerMethod("CaptureService", method, nothing);
    registerMethod("CaptureService", "TakeScreenshotCaptureAsync", takeCapture);
    registerMethod("CaptureService", "PromptCaptureGalleryPermissionAsync", galleryPermission, finishYield);
    registerMethod("CaptureService", "ReadCapturesFromGalleryAsync", readGallery, finishYield);
    registerMethod("CaptureService", "StartUploadCaptureAsync", startUpload, finishYield);
    registerMethod("CaptureService", "StartVideoCaptureAsync", startVideo, finishYield);

    registerMethod("VRService", "GetUserCFrame", identityFrame);
    registerMethod("VRService", "GetUserCFrameEnabled", userCFrameEnabled);
    registerMethod("VRService", "GetTouchpadMode", getTouchpadMode);
    registerMethod("VRService", "SetTouchpadMode", setTouchpadMode);
    registerMethod("VRService", "RecenterUserHeadCFrame", nothing);
    registerMethod("VRService", "RequestNavigation", requestNavigation);

    registerMethod("HapticService", "SetMotor", setMotor);
    registerMethod("HapticService", "GetMotor", getMotor);
    registerMethod("HapticService", "IsMotorSupported", motorQuery);
    registerMethod("HapticService", "IsVibrationSupported", vibrationQuery);
    registerMethod("HapticEffect", "Play", nothing);
    registerMethod("HapticEffect", "Stop", nothing);
    registerMethod("HapticEffect", "SetWaveformKeys", setWaveformKeys);
    registerMethod("HapticEffect", "GetWaveformKeys", getWaveformKeys);

    registerMethod("GamepadService", "EnableGamepadCursor", enableCursor);
    registerMethod("GamepadService", "DisableGamepadCursor", disableCursor);

    registerMethod("GuiService", "GetInsetArea", insetArea);
    for (const char* method :
        {"AddSelectionParent", "AddSelectionTuple", "RemoveSelectionGroup", "InspectPlayerFromHumanoidDescription"})
        registerMethod("GuiService", method, nothing);

// leakd.fr
    registerMethod("UserInputService", "CreateVirtualInput", createVirtualInput);
}

}
