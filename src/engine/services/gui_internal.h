// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/services/common.h"
#include "engine/services/gui.h"
#include "engine/signal.h"

#include <map>
#include <unordered_map>
#include <unordered_set>

namespace rbx::services::gui {

struct Box {
    double x = 0, y = 0, w = 0, h = 0;
};

struct Placed {
    Box box;
    double uw = 0, uh = 0;
    double innerW = -1, innerH = -1, innerX = 0, innerY = 0;
    double k = 1;
    double rotation = 0;
    bool rendered = false;
    double own = 0;
    bool turned = false;
    float inset = 0;
    std::weak_ptr<Instance> clip;
};

struct Slot {
    uint64_t child = 0;
    Box box;
    double scale = 1;
    double innerW = -1, innerH = -1, innerX = 0, innerY = 0;
    bool stale = false;

    template <class From>
    void inner(const From& from) {
        innerW = from.innerW, innerH = from.innerH, innerX = from.innerX, innerY = from.innerY;
    }
};

struct Arrangement {
    std::vector<Slot> slots;
    std::unordered_map<uint64_t, size_t> index;
    std::unordered_map<uint64_t, std::vector<Slot>> cells;
    double contentW = 0, contentH = 0;
    double cellW = 0, cellH = 0;
    int columns = 0, rows = 0;
    double reachW = -1, reachH = -1;

// Discord: prostone_hel - leakd.fr
    void add(const Slot& slot) {
        index[slot.child] = slots.size();
        slots.push_back(slot);
    }
    const Slot* find(uint64_t child) const {
        auto it = index.find(child);
        return it == index.end() ? nullptr : &slots[it->second];
    }
};

struct Area {
    double x = 0, y = 0, w = 0, h = 0;
    bool openW = false, openH = false;
};

struct Scroll {
    double windowW = 0, windowH = 0, canvasW = 0, canvasH = 0;
    double areaW = 0, areaH = 0;
    double x = 0, y = 0;
    double farX = 0, farY = 0;
    double left = 0;
    bool vertical = false, horizontal = false;
};

struct Page {
    std::weak_ptr<Instance> current;
    double turned = 0;
    double from = 0;
    std::weak_ptr<Instance> announced;
    std::map<uint64_t, bool> shown;
    double elapsed = 0, duration = 0;
    uint64_t run = 0;
    int style = 0, direction = 0;
    bool animating = false;
};

struct Reported {
    std::weak_ptr<Instance> object;
    double x = 0, y = 0, w = 0, h = 0, rotation = 0;
    double contentW = 0, contentH = 0, cellW = 0, cellH = 0, columns = 0, rows = 0;
    double windowW = 0, windowH = 0, canvasW = 0, canvasH = 0;
    double textW = 0, textH = 0;
    bool fits = false;
    bool textKnown = false;
    size_t textUnheard = 0;
    bool gone = false;
    bool paged = false;
    uint64_t seen = 0;
};

// by LeakD - leakd.fr
struct Drag {
    std::weak_ptr<Instance> detector;
    double startX = 0, startY = 0;
    UDim2 position;
    double rotation = 0;
    GuiRect rect;
};

struct DragFunctions {
    ConnectionRef style;
    std::vector<std::pair<double, ConnectionRef>> constraints;
};

struct Seen {
    double shown = 0, clicked = 0;
    int clicks = 0;
};

struct Finger {
    double id = 0;
    double startX = 0, startY = 0, x = 0, y = 0, began = 0;
    std::vector<std::weak_ptr<Instance>> start, over;
    bool processed = false, moved = false, ended = false;
};

struct Touches {
    std::vector<Finger> fingers;
    std::weak_ptr<Instance> pressed;
    enum class Mode { None, Pan, Pinch, Long } mode = Mode::None;
    double since = 0;
    std::vector<std::weak_ptr<Instance>> over;
    std::weak_ptr<Instance> scrolls;
    bool scrolling = false, watching = false;
    double baseX = 0, baseY = 0, canvasX = 0, canvasY = 0, speedX = 0, speedY = 0;
    double glided = 0;
};

struct TableState {
    std::vector<double> inputs;
    bool sideways = false, turned = false;
};

struct ScrollState {
    std::vector<double> inputs;
    std::string direction;
};

// leakd.fr
struct Rank {
    uint64_t layout = 0, container = 0;
    uint32_t at = 0;
};

struct World {
    uint64_t generation = 1;
    uint64_t cached = 0;
    uint64_t reads = 0;
    std::unordered_map<uint64_t, Placed> placed;
    std::unordered_map<uint64_t, Arrangement> arranged;
    struct Measured {
        double areaW = 0, areaH = 0;
        double baseW = 0, baseH = 0;
        double innerW = -1, innerH = -1, innerX = 0, innerY = 0;
        Vector2 size;
    };
    std::unordered_map<uint64_t, Measured> measured;
    std::unordered_map<uint64_t, Scroll> scrolls;
    struct Holder {
        bool measured = false, bare = false;
        int row = -1;
        Area area;
    };
    std::unordered_map<uint64_t, Holder> holders;
    struct Touched {
        uint64_t id;
        std::weak_ptr<Instance> object;
        bool inside;
    };
    std::vector<Touched> touched;
    bool all = true;
    Vector2 view;
    uint64_t built = 0;
    size_t purge = 20'000;
    std::vector<std::weak_ptr<Instance>> stirred;
    bool allStirred = true;
    std::unordered_set<uint64_t> left;
    std::unordered_map<uint64_t, std::weak_ptr<Instance>> heard;
    std::map<uint64_t, Page> pages;
    std::unordered_map<uint64_t, Rank> ranks;
    std::unordered_map<uint64_t, Vector2> spots;
    struct Stayed {
        UDim2 position;
        Vector2 anchor;
    };
    std::unordered_map<uint64_t, Stayed> stayed;
    std::unordered_map<uint64_t, TableState> tables;
    std::unordered_map<uint64_t, ScrollState> bars;
    struct Text {
        uint32_t writes = 0, limitWrites = 0;
        uint64_t limit = 0;
        double k = 0;
        Vector2 room, bounds;
        bool fits = false;
    };
    std::unordered_map<uint64_t, Text> texts;
    std::unordered_map<uint64_t, std::vector<std::weak_ptr<Instance>>> drawn;
    std::unordered_map<uint64_t, Reported> reported;
    uint64_t flushes = 0;
    bool flushQueued = false;
    bool listened = false, awaited = false;
    uint64_t changes = 0;
    int readTold = 0;
    bool clamping = false;
    std::vector<std::weak_ptr<Instance>> layers;
    std::unordered_map<uint64_t, Vector2> kept;
    std::unordered_map<uint64_t, uint64_t> told;
    bool boards = false, boardsQueued = false;
    std::weak_ptr<Instance> focused;
    bool shift = false, control = false;
    std::weak_ptr<Instance> keyPressed;
    std::vector<std::pair<std::weak_ptr<Instance>, const char*>> states;
    std::weak_ptr<Instance> keyClicked, keyInput;
    std::unordered_map<uint64_t, Vector2> asked;
    struct Moved {
        std::weak_ptr<Instance> object;
        double startX = 0, startY = 0;
        UDim2 position;
    } moved;
    struct Rolling {
        std::weak_ptr<Instance> frame;
        double target = 0, at = 0, speed = 0;
    };
    std::vector<Rolling> rolling;
    std::vector<std::weak_ptr<Instance>> hovered;
    std::vector<std::weak_ptr<Instance>> wheeled;
    bool mouseKnown = false;
    double mouseX = 0, mouseY = 0;
    std::weak_ptr<Instance> pressed[2];
    std::vector<std::weak_ptr<Instance>> begun[2];
    std::unordered_map<uint64_t, Seen> seen;
    double frameInput = -1;
    struct Screens {
        uint64_t at = 0;
        uint64_t host[2] = {};
        std::vector<std::weak_ptr<Instance>> all[2];
    } screens;
    Drag drag;
    std::unordered_map<uint64_t, DragFunctions> dragFunctions;
    Touches touches;
};

// by Prostone
World& world(Env& env);
void touch(World& w, const InstanceRef& object, bool inside = false);
void settle(Env& env);
bool isPlaced(const Instance& object);
bool spatial(const Instance& layer);
uint64_t built();
Rect topbarInset(Env& env);

Placed place(Env& env, const InstanceRef& object);
bool drawBoard(Env& env, const InstanceRef& gui);
const Arrangement* arrangement(Env& env, const InstanceRef& container);
Scroll scrollOf(Env& env, const InstanceRef& frame, double width, double height, double k, int depth = 0);
double pageIndex(Page& page, double target);
InstanceRef component(const Instance& object, const char* className);
InstanceRef layoutOf(const Instance& container);
InstanceRef containerOf(const Instance& object);
void takenOut(World& w, const Instance& object);
std::vector<InstanceRef> guiChildren(const Instance& container);

std::vector<InstanceRef> sortedItems(Env& env, const Instance& layout, const Instance& container, bool hidden = false);
Vector2 roomOf(Env& env, const InstanceRef& object);

Vector2 textBoundsOf(Env& env, const Instance& object, double wrap);
std::pair<Vector2, bool> textLayoutOf(Env& env, const InstanceRef& object);
int textCursorAt(Env& env, const InstanceRef& box, double x);

std::vector<InstanceRef> objectsUnder(Env& env, double x, double y, bool finger = false);
std::vector<InstanceRef> reached(const std::vector<InstanceRef>& hit);
bool takes(const std::vector<InstanceRef>& targets);
int countClick(Env& env, const InstanceRef& button);
void dropFocus(lua_State* L, const std::vector<InstanceRef>* subtree = nullptr);
void showState(lua_State* L, const InstanceRef& object, const char* state);
void showStates(lua_State* L);
void pressBox(lua_State* L, const std::vector<InstanceRef>& targets, const InstanceRef& input);
void startDrag(lua_State* L, const std::vector<InstanceRef>& targets, double x, double y);
void moveDrag(lua_State* L, double x, double y);
void endDrag(lua_State* L, double x, double y);

double easeAlpha(double t, int style, int direction);

}
