// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/cframe_math.h"
#include "datatypes/internal.h"

namespace rbx::dt {
namespace {

using math::Mat;

CFrame& self(lua_State* L) { return checkUD<CFrame>(L, 1, kTagCFrame, "CFrame"); }
CFrame& arg(lua_State* L, int idx) { return checkUD<CFrame>(L, idx, kTagCFrame, "CFrame"); }
CFrame& reflectSelf(lua_State* L) { return reflectUD<CFrame>(L, 1, kTagCFrame, "CoordinateFrame"); }
int ret(lua_State* L, const CFrame& c) {
    pushUD(L, kTagCFrame, c);
    return 1;
}
int retRotation(lua_State* L, const Mat& m, const Vector3& p = {}) { return ret(L, CFrame{p, m}); }
int retVec(lua_State* L, const Vector3& v) {
    pushVec(L, v);
    return 1;
}
int retNumbers(lua_State* L, const float* v, int n) {
    for (int i = 0; i < n; ++i)
        lua_pushnumber(L, v[i]);
    return n;
}

int getPosition(lua_State* L) { return retVec(L, self(L).position); }
int getRotation(lua_State* L) { return retRotation(L, self(L).r); }
int getX(lua_State* L) { return lua_pushnumber(L, self(L).position.x), 1; }
int getY(lua_State* L) { return lua_pushnumber(L, self(L).position.y), 1; }
int getZ(lua_State* L) { return lua_pushnumber(L, self(L).position.z), 1; }
int getLook(lua_State* L) { return retVec(L, math::neg(math::column(self(L).r, 2))); }
int getRight(lua_State* L) { return retVec(L, math::column(self(L).r, 0)); }
int getUp(lua_State* L) { return retVec(L, math::column(self(L).r, 1)); }
int getBack(lua_State* L) { return retVec(L, math::column(self(L).r, 2)); }

int inverse(lua_State* L) { return ret(L, math::inverse(reflectSelf(L))); }
int lerpMethod(lua_State* L) {
    CFrame a = reflectSelf(L);
    float t = float(reflectNumber(L, 3));
    CFrame b = reflectUD<CFrame>(L, 2, kTagCFrame, "CoordinateFrame");
    return ret(L, math::lerp(a, b, t));
}
int orthonormalizeMethod(lua_State* L) {
    CFrame a = self(L);
    return retRotation(L, math::orthonormalize(a.r), a.position);
}

// by LeakD
template <class F>
int eachCFrame(lua_State* L, F f) {
    CFrame a = self(L);
    int top = lua_gettop(L);
    if (top < 2)
        return ret(L, f(a, CFrame{}));
    luaL_checkstack(L, top, "too many arguments");
    for (int i = 2; i <= top; ++i)
        ret(L, f(a, arg(L, i)));
    return top - 1;
}
template <class F>
int eachVector(lua_State* L, F f) {
    CFrame a = self(L);
    int top = lua_gettop(L);
    if (top < 2)
        return retVec(L, f(a, Vector3{}));
    luaL_checkstack(L, top, "too many arguments");
    for (int i = 2; i <= top; ++i)
        retVec(L, f(a, toVec(checkVector3(L, i))));
    return top - 1;
}
int toWorldSpace(lua_State* L) {
    return eachCFrame(L, [](const CFrame& a, const CFrame& b) { return math::compose(a, b); });
}
int toObjectSpace(lua_State* L) {
    return eachCFrame(L, [](const CFrame& a, const CFrame& b) { return math::compose(math::inverse(a), b); });
}
int pointToWorldSpace(lua_State* L) {
    return eachVector(L, [](const CFrame& a, const Vector3& v) { return math::add(math::apply(a.r, v), a.position); });
}
int pointToObjectSpace(lua_State* L) {
    return eachVector(L, [](const CFrame& a, const Vector3& v) { return math::pointToObjectSpace(a, v); });
}
int vectorToWorldSpace(lua_State* L) {
    return eachVector(L, [](const CFrame& a, const Vector3& v) { return math::apply(a.r, v); });
}
int vectorToObjectSpace(lua_State* L) {
    return eachVector(L, [](const CFrame& a, const Vector3& v) { return math::apply(math::transpose(a.r), v); });
}

void componentsOf(const CFrame& c, float out[12]) {
    out[0] = c.position.x;
    out[1] = c.position.y;
    out[2] = c.position.z;
    for (int i = 0; i < 9; ++i)
        out[3 + i] = c.r[i];
}
int getComponents(lua_State* L) {
    float v[12];
    componentsOf(self(L), v);
    luaL_checkstack(L, 12, "components");
    return retNumbers(L, v, 12);
}

// Discord: prostone_hel - leakd.fr
int eulerOfOrder(lua_State* L, const CFrame& a, int order) {
    float out[3];
    math::toEuler(a.r, order, out);
    return retNumbers(L, out, 3);
}
int toEulerAngles(lua_State* L) {
    CFrame a = self(L);
    return eulerOfOrder(L, a, lua_isnone(L, 2) ? 0 : strictEnum(L, 2, "RotationOrder")->value);
}
int toEulerAnglesXYZ(lua_State* L) { return eulerOfOrder(L, self(L), 0); }
int toEulerAnglesYXZ(lua_State* L) { return eulerOfOrder(L, self(L), 3); }

int toAxisAngle(lua_State* L) {
    Vector3 axis;
    float angle = 0;
    math::toAxisAngle(self(L).r, axis, angle);
    pushVec(L, axis);
    lua_pushnumber(L, angle);
    return 2;
}

int fuzzyEqMethod(lua_State* L) {
    int top = lua_gettop(L);
    if (top < 2 || top > 3)
        rawError(L, "Invalid number of arguments: " + std::to_string(top) + ", CFrame.FuzzyEq expects 2 or 3.");
    CFrame a = self(L);
    CFrame b = arg(L, 2);
    float eps = 1e-5f;
    if (top == 3) {
        double e = luaL_checknumber(L, 3);
        if (e > 0.1 || e < 0)
            rawError(L, "The eps value provided to FuzzyEq should be a small positive value <= 0.1");
        eps = float(e);
    }
    const Vector3 &p = a.position, &q = b.position;
    bool same = math::fuzzyEq(p.x, q.x, eps) && math::fuzzyEq(p.y, q.y, eps) && math::fuzzyEq(p.z, q.z, eps);
    for (int i = 0; i < 3; ++i)
        same = same && math::magnitude(math::sub(math::column(a.r, i), math::column(b.r, i))) <= eps;
    lua_pushboolean(L, same);
    return 1;
}

int angleBetweenMethod(lua_State* L) {
    int top = lua_gettop(L);
    if (top != 2)
        rawError(L, "Invalid number of arguments. CFrame:AngleBetween expected 2, got " + std::to_string(top) + ".");
    CFrame a = self(L);
    lua_pushnumber(L, math::angleBetween(a.r, arg(L, 2).r));
    return 1;
}

// by LeakD - leakd.fr
int create(lua_State* L) {
    int n = lua_gettop(L);
    auto num = [L](int i) { return float(numberOrZero(L, i)); };
    switch (n) {
    case 0: return ret(L, CFrame{});
    case 1: {
        CFrame c;
        c.position = toVec(checkVector3(L, 1));
        return ret(L, c);
    }
    case 2: {
        Vector3 from = toVec(checkVector3(L, 1));
        Vector3 to = toVec(checkVector3(L, 2));
        return retRotation(L, math::lookAtLegacy(from, to), from);
    }
    case 3: {
        CFrame c;
        c.position = {num(1), num(2), num(3)};
        return ret(L, c);
    }
    case 7: return retRotation(L, math::fromQuaternion(num(4), num(5), num(6), num(7)), {num(1), num(2), num(3)});
    case 12: {
        CFrame c;
        c.position = {num(1), num(2), num(3)};
        for (int i = 0; i < 9; ++i)
            c.r[i] = num(4 + i);
        return ret(L, c);
    }
    default: rawError(L, "Invalid number of arguments: " + std::to_string(n));
    }
}

int lookAt(lua_State* L) {
    Vector3 from = toVec(checkVector3(L, 1));
    Vector3 to = toVec(checkVector3(L, 2));
    Vector3 up = lua_isnoneornil(L, 3) ? Vector3{0, 1, 0} : toVec(checkVector3(L, 3));
    return retRotation(L, math::lookRotation(math::unit(math::sub(to, from)), up), from);
}

int lookAlong(lua_State* L) {
    Vector3 from = toVec(checkVector3(L, 1));
    Vector3 direction = toVec(checkVector3(L, 2));
    Vector3 up = lua_isnoneornil(L, 3) ? Vector3{0, 1, 0} : toVec(checkVector3(L, 3));
    return retRotation(L, math::lookRotation(math::unit(direction), up), from);
}

// leakd.fr
int eulerConstructor(lua_State* L, int order) {
    float rz = float(reflectNumber(L, 3));
    float ry = float(reflectNumber(L, 2));
    float rx = float(reflectNumber(L, 1));
    return retRotation(L, math::fromEuler(rx, ry, rz, order));
}
int anglesXYZ(lua_State* L) { return eulerConstructor(L, 0); }
int anglesYXZ(lua_State* L) { return eulerConstructor(L, 3); }
int fromEulerAngles(lua_State* L) {
    const int order = lua_isnone(L, 4) ? 0 : strictEnum(L, 4, "RotationOrder")->value;
    float rz = float(luaL_checknumber(L, 3));
    float ry = float(luaL_checknumber(L, 2));
    float rx = float(luaL_checknumber(L, 1));
    return retRotation(L, math::fromEuler(rx, ry, rz, order));
}

int fromAxisAngle(lua_State* L) {
    float angle = float(reflectNumber(L, 2));
    Vector3 axis = toVec(reflectVector3(L, 1));
    return retRotation(L, math::fromAxisAngle(axis, angle));
}

int fromMatrix(lua_State* L) {
    Vector3 p = toVec(checkVector3(L, 1));
    Vector3 x = toVec(checkVector3(L, 2));
    Vector3 y = toVec(checkVector3(L, 3));
    Vector3 z = lua_isnoneornil(L, 4) ? math::direction(math::cross(x, y)) : toVec(checkVector3(L, 4));
    return retRotation(L, math::fromColumns(x, y, z), p);
}

int fromRotationBetweenVectors(lua_State* L) {
    Vector3 from = toVec(checkVector3(L, 1));
    Vector3 to = toVec(checkVector3(L, 2));
    return retRotation(L, math::rotationBetween(from, to));
}

int eq(lua_State* L) {
    const CFrame* a = testUD<CFrame>(L, 1, kTagCFrame);
    const CFrame* b = testUD<CFrame>(L, 2, kTagCFrame);
    bool same = a && b;
    if (same) {
        float x[12], y[12];
        componentsOf(*a, x);
        componentsOf(*b, y);
        for (int i = 0; i < 12; ++i)
            same = same && x[i] == y[i];
    }
    lua_pushboolean(L, same);
    return 1;
}

// by Prostone
int mulMeta(lua_State* L) {
    CFrame a = arg(L, 1);
    if (const CFrame* b = testUD<CFrame>(L, 2, kTagCFrame))
        return ret(L, math::compose(a, *b));
    Vector3 v = toVec(checkVector3(L, 2));
    return retVec(L, math::add(math::apply(a.r, v), a.position));
}

int addMeta(lua_State* L) {
    CFrame a = arg(L, 1);
    a.position = math::add(a.position, toVec(checkVector3(L, 2)));
    return ret(L, a);
}

int subMeta(lua_State* L) {
    CFrame a = arg(L, 1);
    a.position = math::sub(a.position, toVec(checkVector3(L, 2)));
    return ret(L, a);
}

int toStringMeta(lua_State* L) {
    std::string s = toString(Variant(self(L)));
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

const Member kProps[] = {{"Position", getPosition}, {"p", getPosition}, {"Rotation", getRotation}, {"X", getX}, {"Y", getY},
    {"Z", getZ}, {"x", getX}, {"y", getY}, {"z", getZ}, {"LookVector", getLook}, {"lookVector", getLook},
    {"RightVector", getRight}, {"rightVector", getRight}, {"UpVector", getUp}, {"upVector", getUp}, {"XVector", getRight},
    {"YVector", getUp}, {"ZVector", getBack}};

const Member kMethods[] = {{"Inverse", inverse}, {"inverse", inverse}, {"Lerp", lerpMethod}, {"lerp", lerpMethod},
    {"Orthonormalize", orthonormalizeMethod}, {"ToWorldSpace", toWorldSpace}, {"toWorldSpace", toWorldSpace},
    {"ToObjectSpace", toObjectSpace}, {"toObjectSpace", toObjectSpace}, {"PointToWorldSpace", pointToWorldSpace},
    {"pointToWorldSpace", pointToWorldSpace}, {"PointToObjectSpace", pointToObjectSpace},
    {"pointToObjectSpace", pointToObjectSpace}, {"VectorToWorldSpace", vectorToWorldSpace},
    {"vectorToWorldSpace", vectorToWorldSpace}, {"VectorToObjectSpace", vectorToObjectSpace},
    {"vectorToObjectSpace", vectorToObjectSpace}, {"GetComponents", getComponents}, {"components", getComponents},
    {"ToEulerAngles", toEulerAngles}, {"toEulerAngles", toEulerAngles}, {"ToEulerAnglesXYZ", toEulerAnglesXYZ},
    {"toEulerAnglesXYZ", toEulerAnglesXYZ}, {"ToEulerAnglesYXZ", toEulerAnglesYXZ},
    {"toEulerAnglesYXZ", toEulerAnglesYXZ}, {"ToOrientation", toEulerAnglesYXZ}, {"toOrientation", toEulerAnglesYXZ},
    {"ToAxisAngle", toAxisAngle}, {"toAxisAngle", toAxisAngle},
    {"FuzzyEq", fuzzyEqMethod}, {"AngleBetween", angleBetweenMethod}};

}

// made by Prostone - leakd.fr
void openCFrame(lua_State* L, int env) {
    static const TypeDef def{.tag = kTagCFrame, .name = "CFrame", .props = kProps, .methods = kMethods, .eq = eq,
        .add = addMeta, .sub = subMeta, .mul = mulMeta, .tostring = toStringMeta};
    registerType(L, def);

    static const Member functions[] = {{"new", create}, {"lookAt", lookAt}, {"lookAlong", lookAlong},
        {"fromEulerAngles", fromEulerAngles}, {"Angles", anglesXYZ}, {"fromEulerAnglesXYZ", anglesXYZ},
        {"fromEulerAnglesYXZ", anglesYXZ}, {"fromOrientation", anglesYXZ}, {"fromAxisAngle", fromAxisAngle},
        {"fromMatrix", fromMatrix}, {"fromRotationBetweenVectors", fromRotationBetweenVectors}};
    beginLib(L, functions);
    ret(L, CFrame{});
    lua_setfield(L, -2, "identity");
    endLib(L, env, "CFrame");
}

}
