// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/types.h"
#include "datatypes/cframe_math.h"

#include <optional>
#include <string>

struct lua_State;

namespace rbx::dt {

enum class CurveKind { Float, Rotation, Value };

struct CurveKey {
    float time = 0;
    Variant value;
    math::Quat rotation;
    bool kept = false;
    int interpolation = 0;
    std::optional<float> leftTangent, rightTangent;
};

struct ControlPoint {
    UDim2 position, left, right;
};

const CurveKey* testCurveKey(lua_State* L, int idx, CurveKind kind);
const ControlPoint* testControlPoint(lua_State* L, int idx);
void pushCurveKey(lua_State* L, CurveKind kind, const CurveKey& key);
void pushControlPoint(lua_State* L, const ControlPoint& point);

std::string curveTypeRepr(lua_State* L, int idx);

void openCurveTypes(lua_State* L, int env);

}
