// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/internal.h"
#include "engine/binding.h"
#include "engine/no_yield.h"
#include "engine/services/gui_internal.h"

namespace rbx::services {
namespace {

constexpr const char* kFunction = "CustomSortFunction";
constexpr const char* kLogId = "CustomSortFunctionId";

struct Runs {
    uint32_t id = 0;
    bool given = false;
    std::vector<std::pair<log::Event, log::Event>> waiting;

    void add(lua_State* L, log::Event enter, log::Event leave) {
        enter.kind = log::Kind::Enter;
        leave.kind = log::Kind::Leave;
        if (id)
            tell(L, enter, leave);
        else if (given && waiting.size() < 10'000)
            waiting.push_back({std::move(enter), std::move(leave)});
    }
    void tell(lua_State* L, log::Event& enter, log::Event& leave) {
        enter.callbackId = leave.callbackId = id;
        logEvent(L, std::move(enter));
        logEvent(L, std::move(leave));
    }
    void connect(lua_State* L, const std::string& error = {}) {
        id = envOf(L).nextCallbackId++;
        if (error.empty()) {
            logConnection(L, id, 2);
        } else {
            log::Event e;
            e.kind = log::Kind::Connect;
            e.seq = envOf(L).nextSeq++;
            e.callbackId = id;
            e.receiver = log::capture(L, 1);
            e.member = threadInfo(L).current->debugName;
            e.target = e.receiver.text + ":" + e.member;
            e.args.push_back(log::capture(L, 2));
            e.failed = true;
            e.message = error;
            suppressCallLog(L);
            logEvent(L, std::move(e));
        }
        for (auto& [enter, leave] : waiting)
            tell(L, enter, leave);
        waiting.clear();
    }
    [[noreturn]] void fail(lua_State* L, const std::string& error) {
        if (given)
            connect(L, error);
        raiseError(L, error);
    }
};

// leakd.fr
bool custom(const InstanceRef& layout) { return dt::repr(getProperty(*layout, "SortOrder")) == "Enum.SortOrder.Custom"; }

bool before(lua_State* L, Runs& runs, const InstanceRef& a, const InstanceRef& b) {
    lua_rawcheckstack(L, 4);
    lua_pushvalue(L, -1);
    log::Event enter, leave;
    for (const InstanceRef& item : {a, b}) {
        pushInstance(L, item);
        enter.args.push_back(log::capture(L, -1));
    }
    const ApiDesc* method = threadInfo(L).current;
    bool failed;
    {
        NoYield still(L);
        failed = lua_pcall(L, 2, 1, 0) != LUA_OK;
    }
    threadInfo(L).current = method;
    if (failed) {
        leave.failed = true;
        leave.message = dt::variantText(L, -1);
    } else {
        leave.results.push_back(log::capture(L, -1));
    }
    runs.add(L, std::move(enter), std::move(leave));
    if (failed)
        runs.fail(L, "Custom sort callback generated an error: " + dt::variantText(L, -1));
    if (!lua_isboolean(L, -1))
        runs.fail(L, "Custom sort callback did not return bool");
    const bool answer = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return answer;
}

void sort(lua_State* L, Runs& runs, std::vector<InstanceRef>& items, size_t from, size_t to) {
    if (to - from < 2)
        return;
    const size_t middle = from + (to - from) / 2;
    sort(L, runs, items, from, middle);
    sort(L, runs, items, middle, to);
    std::vector<InstanceRef> merged;
    size_t a = from, b = middle;
    while (a < middle && b < to)
        merged.push_back(items[before(L, runs, items[b], items[a]) ? b++ : a++]);
    merged.insert(merged.end(), items.begin() + a, items.begin() + middle);
    merged.insert(merged.end(), items.begin() + b, items.begin() + to);
    std::copy(merged.begin(), merged.end(), items.begin() + from);
}

// by Prostone
void applyOrder(lua_State* L, Runs& runs, const InstanceRef& layout) {
    InstanceRef container = layout->parent.lock();
    if (!container || !custom(layout) || !layout->callbacks.count(kFunction))
        return;
    std::vector<InstanceRef> items;
    for (const InstanceRef& child : container->children)
        if (child->isA("GuiObject"))
            items.push_back(child);
    pushCallback(L, *layout, kFunction);
    sort(L, runs, items, 0, items.size());
    lua_pop(L, 1);
    gui::World& w = gui::world(envOf(L));
    for (size_t i = 0; i < items.size(); ++i)
        w.ranks[items[i]->id] = {layout->id, container->id, uint32_t(i)};
    guiChanged(L, layout);
}

int applyLayout(lua_State* L) {
    InstanceRef layout = self(L);
    Runs runs;
    if (pushCallback(L, *layout, kLogId))
        runs.id = uint32_t(lua_tointeger(L, -1));
    applyOrder(L, runs, layout);
    return 0;
}

int setCustomSortFunction(lua_State* L) {
    InstanceRef layout = self(L);
    if (lua_gettop(L) >= 2 && lua_isnil(L, 2))
        raiseError(L, "Empty sort function");
    if (lua_isnone(L, 2)) {
        lua_pushnil(L);
        keepValue(L, layout, kFunction, -1);
        return 0;
    }
    checkFunction(L, 2);
    lua_settop(L, 2);
    keepValue(L, layout, kFunction, 2);
    Runs runs;
    runs.given = true;
    applyOrder(L, runs, layout);
    lua_settop(L, 2);
    runs.connect(L);
    lua_pushinteger(L, int(runs.id));
    keepValue(L, layout, kLogId, -1);
    return 0;
}

// made by Prostone - leakd.fr
}

void openGuiSort() {
    registerMethod("UIGridStyleLayout", "ApplyLayout", applyLayout);
    registerMethod("UIGridStyleLayout", "SetCustomSortFunction", setCustomSortFunction);
}

}
