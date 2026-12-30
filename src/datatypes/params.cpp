// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/instance.h"

#include <cmath>
#include <cstdio>
#include <unordered_set>

namespace rbx::dt {
namespace {

constexpr int kMaxFiltered = 100000;

struct RaycastResultData {
    InstanceRef instance;
    Vector3 position, normal;
    const api::EnumItem* material = nullptr;
    float distance = 0;
};

struct Waypoint {
    Vector3 position;
    int action = 0;
    std::string label;
};

int retString(lua_State* L, const std::string& s) {
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}
int retBool(lua_State* L, bool b) { return lua_pushboolean(L, b), 1; }
int retVec(lua_State* L, const Vector3& v) {
    pushVec(L, v);
    return 1;
}

QueryParams& query(lua_State* L) {
    if (QueryParams* p = testUD<QueryParams>(L, 1, kTagRaycastParams))
        return *p;
    return checkUD<QueryParams>(L, 1, kTagOverlapParams, "OverlapParams");
}

void readTable(lua_State* L, int idx, std::vector<InstanceRef>& out, std::unordered_set<const void*>& seen, int depth) {
    idx = lua_absindex(L, idx);
    if (!seen.insert(lua_topointer(L, idx)).second)
        return;
    lua_rawcheckstack(L, 2);
    const int n = lua_objlen(L, idx);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, idx, i);
        if (InstanceRef item = toInstance(L, -1))
            out.push_back(std::move(item));
        else if (lua_istable(L, -1) && depth < 1000)
            readTable(L, -1, out, seen, depth + 1);
        else if (!lua_isnil(L, -1))
            rawError(L, "Invalid value type; table must only contain Instances and other tables");
        lua_pop(L, 1);
        if (out.size() > size_t(kMaxFiltered))
            rawError(L, "too many instances in the filter list");
    }
}

// made by Prostone - leakd.fr
std::vector<InstanceRef> readList(lua_State* L, int idx) {
    if (!lua_istable(L, idx))
        rawError(L, "Invalid value type; expected a table");
    std::vector<InstanceRef> out;
    std::unordered_set<const void*> seen;
    readTable(L, idx, out, seen, 0);
    return out;
}

void pushList(lua_State* L, const std::vector<InstanceRef>& list) {
    lua_createtable(L, int(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        pushInstance(L, list[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
}

int getFilter(lua_State* L) {
    pushList(L, query(L).filterDescendants);
    return 1;
}
int getInclude(lua_State* L) {
    const QueryParams& p = query(L);
    if (p.include)
        pushList(L, *p.include);
    else
        lua_pushnil(L);
    return 1;
}
int getExclude(lua_State* L) {
    const QueryParams& p = query(L);
    if (p.exclude)
        pushList(L, *p.exclude);
    else
        lua_pushnil(L);
    return 1;
}
int getFilterType(lua_State* L) {
    pushEnumByValue(L, "RaycastFilterType", query(L).filterType);
    return 1;
}
int getIgnoreWater(lua_State* L) { return retBool(L, query(L).ignoreWater); }
int getRespect(lua_State* L) { return retBool(L, query(L).respectCanCollide); }
int getBruteForce(lua_State* L) { return retBool(L, query(L).bruteForceAllSlow); }
int getGroup(lua_State* L) { return retString(L, query(L).collisionGroup); }
int getMaxParts(lua_State* L) { return lua_pushinteger(L, query(L).maxParts), 1; }
int getMargin(lua_State* L) { return lua_pushnumber(L, query(L).margin), 1; }
int getSizeGradient(lua_State* L) { return lua_pushnumber(L, query(L).sizeGradient), 1; }
int getTolerance(lua_State* L) { return lua_pushnumber(L, query(L).tolerance), 1; }

// LeakD Env Logger
int addToFilter(lua_State* L) {
    QueryParams& p = query(L);
    if (InstanceRef single = toInstance(L, 2))
        p.filterDescendants.push_back(std::move(single));
    else if (lua_istable(L, 2)) {
        std::vector<InstanceRef> more = readList(L, 2);
        if (p.filterDescendants.size() + more.size() > size_t(kMaxFiltered))
            rawError(L, "too many instances in the filter list");
        p.filterDescendants.insert(p.filterDescendants.end(), more.begin(), more.end());
    } else
        rawError(L, "Expected a table or Instance");
    charge(L, 1, 1, p.filterDescendants.size() * sizeof(InstanceRef));
    return 0;
}

[[noreturn]] void rangeError(lua_State* L, const char* format, double value) {
    char text[128];
    std::snprintf(text, sizeof(text), format, value);
    rawError(L, text);
}

int queryNewIndex(lua_State* L) {
    QueryParams& p = query(L);
    bool overlap = testUD<QueryParams>(L, 1, kTagOverlapParams) != nullptr;
    const char* type = overlap ? "OverlapParams" : "RaycastParams";
    std::string_view key = textKey(L, 2);
    if (key == "FilterDescendantsInstances") {
        p.filterDescendants = readList(L, 3);
        charge(L, 1, 1, p.filterDescendants.size() * sizeof(InstanceRef));
    } else if (key == "IncludeInstances" || key == "ExcludeInstances") {
        const bool include = key == "IncludeInstances";
        std::optional<std::vector<InstanceRef>> list;
        if (!lua_isnoneornil(L, 3))
            list = readList(L, 3);
        const size_t size = list ? list->size() : 0;
        (include ? p.include : p.exclude) = std::move(list);
        charge(L, 1, include ? 3 : 4, size * sizeof(InstanceRef));
    } else if (key == "FilterType") {
        const EnumValue* e = testEnumItem(L, 3);
        if (!e)
            rawError(L, "Invalid value for enum 'RaycastFilterType'");
        if (std::string_view(e->type->name) != "RaycastFilterType")
            rawError(L, std::string("Invalid type '") + e->type->name + "' for enum 'RaycastFilterType'");
        p.filterType = e->item->value;
    } else if (key == "CollisionGroup") {
        size_t length = 0;
        const char* group = luaL_checklstring(L, 3, &length);
        p.collisionGroup.assign(group, length);
        charge(L, 1, 2, p.collisionGroup.size());
    } else if (key == "RespectCanCollide") {
        p.respectCanCollide = lua_toboolean(L, 3) != 0;
    } else if (key == "BruteForceAllSlow") {
        p.bruteForceAllSlow = lua_toboolean(L, 3) != 0;
    } else if (key == "IgnoreWater" && !overlap) {
        p.ignoreWater = lua_toboolean(L, 3) != 0;
    } else if (key == "Margin" && !overlap) {
        const double v = luaL_checknumber(L, 3);
        if (!(v >= 0 && std::isfinite(v)))
            rangeError(L, "Margin must be finite and greater than or equal to 0, got %f", v);
        p.margin = float(v);
    } else if (key == "SizeGradient" && !overlap) {
        const double v = luaL_checknumber(L, 3);
        if (!(v >= -1 && std::isfinite(v)))
            rangeError(L, "SizeGradient must be finite and greater than or equal to -1, got %f", v);
        p.sizeGradient = float(v);
    } else if (key == "Tolerance" && overlap) {
        const double v = luaL_checknumber(L, 3);
        if (!(float(v) >= 0 && float(v) <= 0.05f))
            rangeError(L, "Tolerance outside bounds: Expected 0 - 0.050000, got %f", v);
        p.tolerance = float(v);
    } else if (key == "MaxParts" && overlap) {
        p.maxParts = toInt32(numberOrZero(L, 3));
    } else {
        rawError(L, std::string(key) + " is not a valid member of " + type);
    }
    return 0;
}

// by LeakD
template <int Tag>
int queryNew(lua_State* L) {
    newUD<QueryParams>(L, Tag);
    return 1;
}

RaycastResultData& result(lua_State* L) {
    return checkUD<RaycastResultData>(L, 1, kTagRaycastResult, "RaycastResult");
}
int resultInstance(lua_State* L) {
    pushInstance(L, result(L).instance);
    return 1;
}
int resultPosition(lua_State* L) { return retVec(L, result(L).position); }
int resultNormal(lua_State* L) { return retVec(L, result(L).normal); }
int resultDistance(lua_State* L) { return lua_pushnumber(L, result(L).distance), 1; }
int resultMaterial(lua_State* L) {
    const RaycastResultData& r = result(L);
    if (r.material)
        pushEnumItem(L, api::findEnum("Material"), r.material);
    else
        lua_pushnil(L);
    return 1;
}

Waypoint& waypoint(lua_State* L) { return checkUD<Waypoint>(L, 1, kTagPathWaypoint, "PathWaypoint"); }
int waypointPosition(lua_State* L) { return retVec(L, waypoint(L).position); }
int waypointLabel(lua_State* L) { return retString(L, waypoint(L).label); }
int waypointAction(lua_State* L) {
    pushEnumByValue(L, "PathWaypointAction", waypoint(L).action);
    return 1;
}
int waypointNew(lua_State* L) {
    Waypoint w;
    if (lua_gettop(L) >= 1)
        w.position = toVec(checkVector3(L, 1));
    if (!lua_isnoneornil(L, 2)) {
        const api::Enum* actions = api::findEnum("PathWaypointAction");
        const api::EnumItem* item = nullptr;
        if (const EnumValue* e = testEnumItem(L, 2))
            item = e->type == actions ? e->item : nullptr;
        else if (lua_type(L, 2) == LUA_TSTRING)
            item = actions->byName(lua_tostring(L, 2));
        if (item)
            w.action = item->value;
    }
    if (!lua_isnoneornil(L, 3)) {
        size_t length = 0;
        const char* label = luaL_checklstring(L, 3, &length);
        w.label.assign(label, length);
    }
    size_t bytes = w.label.size();
    pushUD(L, kTagPathWaypoint, std::move(w));
    charge(L, -1, 1, bytes);
    return 1;
}
int waypointEq(lua_State* L) {
    const Waypoint* a = testUD<Waypoint>(L, 1, kTagPathWaypoint);
    const Waypoint* b = testUD<Waypoint>(L, 2, kTagPathWaypoint);
    lua_pushboolean(L, a && b && std::memcmp(&a->position, &b->position, sizeof(Vector3)) == 0 && a->action == b->action &&
                           a->label == b->label);
    return 1;
}

// Discord: prostone_hel - leakd.fr
int resultEq(lua_State* L) {
    const RaycastResultData* a = testUD<RaycastResultData>(L, 1, kTagRaycastResult);
    const RaycastResultData* b = testUD<RaycastResultData>(L, 2, kTagRaycastResult);
    auto same = [](const Vector3& x, const Vector3& y) { return x.x == y.x && x.y == y.y && x.z == y.z; };
    lua_pushboolean(L, a && b && a->instance == b->instance && same(a->position, b->position) && same(a->normal, b->normal) &&
                           a->material == b->material && a->distance == b->distance);
    return 1;
}

std::string boolText(bool b) { return b ? "true" : "false"; }

int toStringMeta(lua_State* L) {
    auto text = [](const Vector3& v) { return fmt9(v.x) + ", " + fmt9(v.y) + ", " + fmt9(v.z); };
    if (const Waypoint* w = testUD<Waypoint>(L, 1, kTagPathWaypoint)) {
        const api::Enum* e = api::findEnum("PathWaypointAction");
        const api::EnumItem* action = e ? e->byValue(w->action) : nullptr;
        return retString(L, "{" + text(w->position) + "}, " + (action ? action->name : "") + ", " + w->label);
    }
    if (const RaycastResultData* r = testUD<RaycastResultData>(L, 1, kTagRaycastResult)) {
        return retString(L, "RaycastResult{" + (r->instance ? r->instance->name : std::string()) + " @ " +
                                text(r->position) + "; normal = " + text(r->normal) +
                                "; material = " + (r->material ? r->material->name : "") + "}");
    }
    const QueryParams& p = query(L);
    bool overlap = testUD<QueryParams>(L, 1, kTagOverlapParams) != nullptr;
    std::string s = overlap ? "OverlapParams{MaxParts=" + std::to_string(p.maxParts) + ", Tolerance=" + fmt6(p.tolerance)
                            : "RaycastParams{IgnoreWater=" + boolText(p.ignoreWater) + ", Margin=" + fmt6(p.margin) +
                                  ", SizeGradient=" + fmt6(p.sizeGradient);
    s += ", BruteForceAllSlow=" + boolText(p.bruteForceAllSlow) + ", RespectCanCollide=" + boolText(p.respectCanCollide) +
         ", CollisionGroup=" + p.collisionGroup + ", FilterDescendantsInstances={";
    if (p.filterDescendants.size() == 1 && p.filterDescendants[0])
        s += p.filterDescendants[0]->name;
    else if (!p.filterDescendants.empty())
        s += std::to_string(p.filterDescendants.size()) + " instances...";
    return retString(L, s + "}}");
}

template <int Tag>
int queryEq(lua_State* L) {
    const QueryParams* a = testUD<QueryParams>(L, 1, Tag);
    const QueryParams* b = testUD<QueryParams>(L, 2, Tag);
    lua_pushboolean(L, a && b && a->filterDescendants == b->filterDescendants && a->include == b->include &&
                           a->exclude == b->exclude && a->collisionGroup == b->collisionGroup &&
                           a->filterType == b->filterType && a->maxParts == b->maxParts && a->margin == b->margin &&
                           a->sizeGradient == b->sizeGradient && a->tolerance == b->tolerance &&
                           a->ignoreWater == b->ignoreWater && a->respectCanCollide == b->respectCanCollide &&
                           a->bruteForceAllSlow == b->bruteForceAllSlow);
    return 1;
}

// by LeakD - leakd.fr
const Member kRaycastProps[] = {{"FilterDescendantsInstances", getFilter}, {"FilterType", getFilterType},
    {"IgnoreWater", getIgnoreWater}, {"CollisionGroup", getGroup}, {"RespectCanCollide", getRespect},
    {"BruteForceAllSlow", getBruteForce}, {"Margin", getMargin}, {"SizeGradient", getSizeGradient},
    {"IncludeInstances", getInclude}, {"ExcludeInstances", getExclude}};
const Member kOverlapProps[] = {{"FilterDescendantsInstances", getFilter}, {"FilterType", getFilterType},
    {"MaxParts", getMaxParts}, {"CollisionGroup", getGroup}, {"RespectCanCollide", getRespect},
    {"BruteForceAllSlow", getBruteForce}, {"Tolerance", getTolerance}, {"IncludeInstances", getInclude},
    {"ExcludeInstances", getExclude}};
const Member kQueryMethods[] = {{"AddToFilter", addToFilter}};
const Member kResultProps[] = {{"Instance", resultInstance}, {"Position", resultPosition}, {"Normal", resultNormal},
    {"Material", resultMaterial}, {"Distance", resultDistance}};
const Member kWaypointProps[] = {{"Position", waypointPosition}, {"Action", waypointAction}, {"Label", waypointLabel}};

}

const QueryParams* toRaycastParams(lua_State* L, int idx) { return testUD<QueryParams>(L, idx, kTagRaycastParams); }
const QueryParams* toOverlapParams(lua_State* L, int idx) { return testUD<QueryParams>(L, idx, kTagOverlapParams); }

std::vector<Setting> settings(lua_State* L, int idx) {
    using Kind = Setting::Kind;
    const QueryParams* ray = toRaycastParams(L, idx);
    const QueryParams* p = ray ? ray : toOverlapParams(L, idx);
    if (!p)
        return catalogSettings(L, idx);
    std::vector<Setting> out;
    auto flag = [&](const char* name, bool set) {
        if (set)
            out.push_back({name, Kind::Flag, 1});
    };
    auto number = [&](const char* name, double value) {
        if (value != 0)
            out.push_back({name, Kind::Number, value});
    };
    auto objects = [&](const char* name, const std::vector<InstanceRef>* list) {
        if (list)
            out.push_back({name, Kind::Objects, 0, {}, list});
    };
    const api::Enum* types = api::findEnum("RaycastFilterType");
    if (const api::EnumItem* type = p->filterType && types ? types->byValue(p->filterType) : nullptr)
        out.push_back({"FilterType", Kind::Item, 0, "Enum.RaycastFilterType." + std::string(type->name)});
    objects("FilterDescendantsInstances", p->filterDescendants.empty() ? nullptr : &p->filterDescendants);
    objects("IncludeInstances", p->include ? &*p->include : nullptr);
    objects("ExcludeInstances", p->exclude ? &*p->exclude : nullptr);
    if (p->collisionGroup != "Default")
        out.push_back({"CollisionGroup", Kind::Text, 0, p->collisionGroup});
    flag("RespectCanCollide", p->respectCanCollide);
    flag("BruteForceAllSlow", p->bruteForceAllSlow);
    flag("IgnoreWater", p->ignoreWater);
    number("Margin", p->margin);
    number("SizeGradient", p->sizeGradient);
    number("MaxParts", p->maxParts);
    number("Tolerance", p->tolerance);
    return out;
}

// leakd.fr
bool copyParams(lua_State* L, int idx) {
    if (const RaycastResultData* hit = testUD<RaycastResultData>(L, idx, kTagRaycastResult)) {
        pushUD(L, kTagRaycastResult, RaycastResultData(*hit));
        return true;
    }
    if (const Waypoint* point = testUD<Waypoint>(L, idx, kTagPathWaypoint)) {
        const size_t bytes = point->label.size();
        pushUD(L, kTagPathWaypoint, Waypoint(*point));
        if (bytes)
            charge(L, -1, 1, bytes);
        return true;
    }
    for (int tag : {int(kTagRaycastParams), int(kTagOverlapParams)})
        if (const QueryParams* params = testUD<QueryParams>(L, idx, tag)) {
            pushUD(L, tag, QueryParams(*params));
            return true;
        }
    return false;
}

void pushRaycastResult(lua_State* L, const InstanceRef& instance, const Vector3& position, const Vector3& normal,
    const api::EnumItem* material, float distance) {
    pushUD(L, kTagRaycastResult, RaycastResultData{instance, position, normal, material, distance});
}

void openParams(lua_State* L, int env) {
    static const TypeDef raycastDef{.tag = kTagRaycastParams, .name = "RaycastParams", .props = kRaycastProps,
        .methods = kQueryMethods, .eq = queryEq<kTagRaycastParams>, .tostring = toStringMeta, .newindex = queryNewIndex,
        .dtor = destroyUD<QueryParams>};
    static const TypeDef overlapDef{.tag = kTagOverlapParams, .name = "OverlapParams", .props = kOverlapProps,
        .methods = kQueryMethods, .eq = queryEq<kTagOverlapParams>, .tostring = toStringMeta, .newindex = queryNewIndex,
        .dtor = destroyUD<QueryParams>};
    static const TypeDef resultDef{.tag = kTagRaycastResult, .name = "RaycastResult", .props = kResultProps,
        .eq = resultEq, .tostring = toStringMeta, .dtor = destroyUD<RaycastResultData>, .quoted = true};
    static const TypeDef waypointDef{.tag = kTagPathWaypoint, .name = "PathWaypoint", .props = kWaypointProps,
        .eq = waypointEq, .tostring = toStringMeta, .dtor = destroyUD<Waypoint>, .quoted = true};
    for (const TypeDef* def : {&raycastDef, &overlapDef, &resultDef, &waypointDef})
        registerType(L, *def);

    const std::pair<const char*, lua_CFunction> libs[] = {{"RaycastParams", queryNew<kTagRaycastParams>},
        {"OverlapParams", queryNew<kTagOverlapParams>}, {"PathWaypoint", waypointNew}};
    for (const auto& [name, fn] : libs) {
        const Member functions[] = {{"new", fn}};
        beginLib(L, functions);
        endLib(L, env, name);
    }
}

// by Prostone
}
