// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/gui_internal.h"
#include "engine/signal.h"

#include <algorithm>
#include <utility>
#include <cmath>

namespace rbx::services {
namespace {

using gui::World;

InstanceRef layoutContainer(const InstanceRef& layout) {
    InstanceRef container = layout->parent.lock();
    if (!container || gui::layoutOf(*container) != layout)
        return nullptr;
    return container;
}

Vector2 contentSize(Env& env, const InstanceRef& layout) {
    InstanceRef container = layoutContainer(layout);
    if (!container)
        return {};
    double k = gui::place(env, container).k;
    const gui::Arrangement* a = gui::arrangement(env, container);
    return a ? Vector2{float(a->contentW * k), float(a->contentH * k)} : Vector2{};
}

Vector2 cellSize(Env& env, const InstanceRef& layout) {
    InstanceRef container = layoutContainer(layout);
    double k = container ? gui::place(env, container).k : 1;
    const gui::Arrangement* a = container ? gui::arrangement(env, container) : nullptr;
    if (!a)
        return {100, 100};
    return {float(a->cellW * k), float(a->cellH * k)};
}

Vector2 cellCount(Env& env, const InstanceRef& layout) {
    InstanceRef container = layoutContainer(layout);
    const gui::Arrangement* a = container ? gui::arrangement(env, container) : nullptr;
    return a ? Vector2{float(a->columns), float(a->rows)} : Vector2{};
}

struct ScrollSizes {
    Vector2 window, canvas;
};

// made by Prostone - leakd.fr
ScrollSizes scrollSizes(Env& env, const InstanceRef& frame) {
    gui::Placed p = gui::place(env, frame);
    if (!p.rendered)
        return {};
    gui::Scroll s = gui::scrollOf(env, frame, p.uw, p.uh, p.k);
    return {{float(s.windowW * p.k), float(s.windowH * p.k)}, {float(s.canvasW * p.k), float(s.canvasH * p.k)}};
}

void report(lua_State* L, Env& env, World& w, const InstanceRef& object);

bool watched(const Instance& object) { return object.isA("GuiBase2d") || object.isA("UIGridStyleLayout"); }

InstanceRef quietLayer(Env& env, const InstanceRef& self) {
    InstanceRef layer = self;
    for (int depth = 0; layer && !layer->isA("LayerCollector"); layer = layer->parent.lock())
        if (++depth > 500)
            return nullptr;
    if (!layer || layer->isA("SurfaceGuiBase"))
        return layer;
    return layer->isA("ScreenGui") && env.game && !layer->isDescendantOf(env.game.get()) ? layer : nullptr;
}

Env& settled(lua_State* L, const InstanceRef& self) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    ++w.reads;
    if (w.clamping)
        return env;
    if (const InstanceRef layer = quietLayer(env, self)) {
        if (std::exchange(w.told[layer->id], w.generation) == w.generation)
            return env;
        std::vector<InstanceRef> objects{layer};
        layer->collectDescendants(objects);
        for (const InstanceRef& object : objects)
            if (watched(*object) && !env.expired())
                report(L, env, w, object);
    } else if (w.flushQueued && w.readTold < 50) {
        const uint64_t before = w.changes;
        report(L, env, w, self);
        w.readTold += w.changes != before;
        w.left.insert(self->id);
    }
    return env;
}

// LeakD Env Logger
void getAbsolutePosition(lua_State* L, const InstanceRef& self) {
    GuiRect r = guiRect(settled(L, self), self);
    dt::push(L, Vector2{float(r.x), float(r.y)});
}

void getAbsoluteSize(lua_State* L, const InstanceRef& self) {
    GuiRect r = guiRect(settled(L, self), self);
    dt::push(L, Vector2{float(r.width), float(r.height)});
}

void getAbsoluteRotation(lua_State* L, const InstanceRef& self) {
    lua_pushnumber(L, float(guiRect(settled(L, self), self).rotation));
}

void getContentSize(lua_State* L, const InstanceRef& self) { dt::push(L, contentSize(settled(L, self), self)); }
void getCellSize(lua_State* L, const InstanceRef& self) { dt::push(L, cellSize(settled(L, self), self)); }
void getCellCount(lua_State* L, const InstanceRef& self) { dt::push(L, cellCount(settled(L, self), self)); }

Rect rawRect(Env& env, const InstanceRef& object) {
    const GuiRect r = guiRect(env, object);
    const double y = r.y + gui::place(env, object).inset;
    return {{float(r.x), float(y)}, {float(r.x + r.width), float(y + r.height)}};
}
void getRawRect(lua_State* L, const InstanceRef& self) { dt::push(L, rawRect(settled(L, self), self)); }

void getClippedRect(lua_State* L, const InstanceRef& self) {
    Env& env = settled(L, self);
    InstanceRef clip = gui::place(env, self).clip.lock();
    for (InstanceRef at = self; !clip && at; at = at->parent.lock())
        clip = at->isA("LayerCollector") ? at : nullptr;
    dt::push(L, clip ? rawRect(env, clip) : Rect{});
}

void getGroupScale(lua_State* L, const InstanceRef& self) { lua_pushnumber(L, float(gui::place(settled(L, self), self).k)); }

struct Bars {
    Vector2 most;
    Rect vertical, horizontal;
};
Bars barsOf(Env& env, const InstanceRef& frame) {
    const gui::Placed p = gui::place(env, frame);
    if (!p.rendered)
        return {};
    const gui::Scroll s = gui::scrollOf(env, frame, p.uw, p.uh, p.k);
    const Rect box = rawRect(env, frame);
    const double thick = std::max(0.0, number(*frame, "ScrollBarThickness")) * p.k;
    Bars out{{float(s.farX * p.k), float(s.farY * p.k)}, {}, {}};
    auto span = [&](double window, double canvas, double at, double far) {
        const double length = std::min(window, std::max(2 * thick + 1, window * window / std::max(1.0, canvas)));
        return std::pair{std::floor(far > 0 ? (window - length) * at / far : 0), std::floor(length)};
    };
    if (s.vertical && thick > 0) {
        const auto [from, length] = span(s.windowH * p.k, s.canvasH * p.k, s.y, s.farY);
        const bool left = std::string_view(std::get<EnumValue>(getProperty(*frame, "VerticalScrollBarPosition")).item->name) == "Left";
        const double x = left ? box.min.x : box.max.x - thick;
        out.vertical = {{float(x), float(box.min.y + from)}, {float(x + thick), float(box.min.y + from + length)}};
    }
    if (s.horizontal && thick > 0) {
        const auto [from, length] = span(s.windowW * p.k, s.canvasW * p.k, s.x, s.farX);
        out.horizontal = {{float(box.min.x + from), float(box.max.y - thick)}, {float(box.min.x + from + length), box.max.y}};
    }
    return out;
}
void getMaxCanvas(lua_State* L, const InstanceRef& self) { dt::push(L, barsOf(settled(L, self), self).most); }
void getVerticalBar(lua_State* L, const InstanceRef& self) { dt::push(L, barsOf(settled(L, self), self).vertical); }
void getHorizontalBar(lua_State* L, const InstanceRef& self) { dt::push(L, barsOf(settled(L, self), self).horizontal); }

// by LeakD
int screenSpaceBounds(lua_State* L) {
    Rect at = billboardBounds(envOf(L), self(L)).value_or(Rect{});
    for (float* v : {&at.min.x, &at.min.y, &at.max.x, &at.max.y})
        *v = std::round(*v);
    dt::push(L, at);
    return 1;
}

void getWindowSize(lua_State* L, const InstanceRef& self) { dt::push(L, scrollSizes(settled(L, self), self).window); }
void getCanvasSize(lua_State* L, const InstanceRef& self) { dt::push(L, scrollSizes(settled(L, self), self).canvas); }

bool canvasPositionRule(lua_State* L, const InstanceRef& self, Variant& value) {
    Vector2* position = std::get_if<Vector2>(&value);
    if (!position)
        return true;
    Env& env = settled(L, self);
    gui::Placed p = gui::place(env, self);
    if (!p.rendered) {
        gui::world(env).asked[self->id] = *position;
        *position = {};
        return true;
    }
    gui::world(env).asked.erase(self->id);
    gui::Scroll s = gui::scrollOf(env, self, p.uw, p.uh, p.k);
    auto within = [](float v, double far) { return v > 0 ? float(std::min<double>(v, far)) : 0.0f; };
    *position = {within(position->x, s.farX * p.k), within(position->y, s.farY * p.k)};
    return true;
}

void getTopbarInset(lua_State* L, const InstanceRef&) { dt::push(L, gui::topbarInset(envOf(L))); }

bool listens(const Instance& object, const char* changed) {
    auto heard = [&](const char* name) {
        auto it = object.signals.find(name);
        return it != object.signals.end() && it->second->hasListeners();
    };
    return heard("Changed") || heard(changed);
}

void reportPages(lua_State* L, Env& env, World& w, const InstanceRef& layout, gui::Reported& last) {
    InstanceRef container = layoutContainer(layout);
    if (!container || !gui::place(env, container).rendered)
        return;
    std::vector<InstanceRef> items = gui::sortedItems(env, *layout, *container);
    if (items.empty())
        return;
    if (!last.paged)
        fire(L, layout, "Stopped", {InstanceRef()});
    last.paged = true;
    const gui::Placed at = gui::place(env, container);
    const bool clips = flag(*container, "ClipsDescendants");
    std::map<uint64_t, bool> shown;
    constexpr double kEdge = 1e-6;
    if (const gui::Arrangement* a = clips ? gui::arrangement(env, container) : nullptr)
        for (const InstanceRef& item : items)
            if (const gui::Slot* slot = a->find(item->id))
                shown[item->id] = slot->box.x + slot->box.w > kEdge && slot->box.y + slot->box.h > kEdge &&
                                  slot->box.x < at.uw - kEdge && slot->box.y < at.uh - kEdge;
    gui::Page& page = w.pages[layout->id];
    const std::map<uint64_t, bool> before = std::exchange(page.shown, shown);
    for (const InstanceRef& item : items) {
        const auto now = shown.find(item->id);
        const auto was = before.find(item->id);
        if (now != shown.end() && now->second != (was == before.end() || was->second))
            fire(L, layout, now->second ? "PageEnter" : "PageLeave", {item});
    }
    if (InstanceRef current = page.current.lock(); current && page.announced.lock() != current) {
        page.announced = current;
        fireChanged(L, layout, "CurrentPage");
    }
}

// Discord: prostone_hel - leakd.fr
void report(lua_State* L, Env& env, World& w, const InstanceRef& object) {
    if (!object->isA("GuiBase2d") && !object->isA("UIGridStyleLayout"))
        return;
    gui::Reported& last = w.reported[object->id];
    last.object = object;
    last.gone = false;
    last.seen = w.flushes;
    auto tell = [&](const char* property) {
        ++w.changes;
        fireChanged(L, object, property);
    };
    auto update = [&](double& was, double now, const char* property) {
        if (was == now || (std::isnan(was) && std::isnan(now)))
            return;
        was = now;
        tell(property);
    };
    if (object->isA("GuiBase2d")) {
        GuiRect r = guiRect(env, object);
        r.y += gui::place(env, object).inset;
        bool moved = last.x != float(r.x) || last.y != float(r.y);
        bool sized = last.w != float(r.width) || last.h != float(r.height);
        last.x = float(r.x);
        last.y = float(r.y);
        last.w = float(r.width);
        last.h = float(r.height);
        if (moved)
            tell("AbsolutePosition");
        if (sized)
            tell("AbsoluteSize");
        update(last.rotation, float(r.rotation), "AbsoluteRotation");
        if (object->isA("ScrollingFrame")) {
            ScrollSizes s = scrollSizes(env, object);
            bool window = last.windowW != s.window.x || last.windowH != s.window.y;
            bool canvas = last.canvasW != s.canvas.x || last.canvasH != s.canvas.y;
            last.windowW = s.window.x;
            last.windowH = s.window.y;
            last.canvasW = s.canvas.x;
            last.canvasH = s.canvas.y;
            if (window)
                tell("AbsoluteWindowSize");
            if (canvas)
                tell("AbsoluteCanvasSize");
            if (gui::Placed p = gui::place(env, object); p.rendered) {
                gui::Scroll at = gui::scrollOf(env, object, p.uw, p.uh, p.k);
                Variant property = getProperty(*object, "CanvasPosition");
                const Vector2* now = std::get_if<Vector2>(&property);
                const Vector2 most{float(at.farX * p.k), float(at.farY * p.k)};
                if (now && (now->x > most.x || now->y > most.y)) {
                    w.clamping = true;
                    setProperty(L, object, "CanvasPosition", Vector2{std::min(now->x, most.x), std::min(now->y, most.y)});
                    w.clamping = false;
                }
            }
        }
        if (object->isA("TextLabel") || object->isA("TextButton") || object->isA("TextBox")) {
            const auto stands = [&] { return std::hash<std::string>{}(services::text(*object, "Text")) ^ std::hash<double>{}(services::number(*object, "TextSize")) | 1; };
            if (!listens(*object, "Changed:TextBounds") && !listens(*object, "Changed:TextFits")) {
                last.textKnown = false;
                last.textUnheard = stands();
                return;
            }
            std::pair<Vector2, bool> text = gui::textLayoutOf(env, object);
            bool known = last.textKnown;
            bool bounds = !known || last.textW != text.first.x || last.textH != text.first.y;
            bool fits = !known || last.fits != text.second;
            last.textKnown = true;
            last.textW = text.first.x;
            last.textH = text.first.y;
            last.fits = text.second;
            if (!known && !sized && std::exchange(last.textUnheard, 0) == stands())
                return;
            if (bounds)
                tell("TextBounds");
            if (fits)
                tell("TextFits");
        }
    } else {
        Vector2 content = contentSize(env, object);
        bool changed = last.contentW != content.x || last.contentH != content.y;
        last.contentW = content.x;
        last.contentH = content.y;
        if (changed)
            tell("AbsoluteContentSize");
        if (object->isA("UIGridLayout")) {
            Vector2 cell = cellSize(env, object), count = cellCount(env, object);
            bool sized = last.cellW != cell.x || last.cellH != cell.y;
            bool counted = last.columns != count.x || last.rows != count.y;
            last.cellW = cell.x;
            last.cellH = cell.y;
            last.columns = count.x;
            last.rows = count.y;
            if (sized)
                tell("AbsoluteCellSize");
            if (counted)
                tell("AbsoluteCellCount");
        }
        if (object->isA("UIPageLayout"))
            reportPages(L, env, w, object, last);
    }
}

// by LeakD - leakd.fr
void collectStirred(const InstanceRef& host, const std::unordered_set<uint64_t>& whole, const std::unordered_set<uint64_t>& alone,
    const std::unordered_set<uint64_t>& above, std::vector<InstanceRef>& out) {
    std::vector<std::pair<const InstanceRef*, bool>> stack{{&host, false}};
    bool first = true;
    while (!stack.empty()) {
        auto [at, within] = stack.back();
        stack.pop_back();
        const InstanceRef& object = *at;
        within = within || whole.contains(object->id);
        if ((within || alone.contains(object->id)) && (!first || object->isA("LayerCollector")))
            out.push_back(object);
        first = false;
        if (within || above.contains(object->id))
            for (auto it = object->children.rbegin(); it != object->children.rend(); ++it)
                stack.emplace_back(&*it, within);
    }
}

void flush(lua_State* L) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    w.flushQueued = false;
    w.readTold = 0;
    ++w.flushes;
    InstanceRef player = localPlayer(env);
    InstanceRef playerGui = player ? player->findFirstChildOfClass("PlayerGui") : nullptr;
    InstanceRef coreGui = env.game ? env.game->findFirstChildOfClass("CoreGui") : nullptr;
    std::vector<InstanceRef> roots{playerGui, coreGui};
    std::erase_if(w.layers, [](const std::weak_ptr<Instance>& layer) { return layer.expired(); });
    for (const std::weak_ptr<Instance>& weak : w.layers) {
        InstanceRef layer = weak.lock();
        if (layer && !layer->isA("SurfaceGuiBase") && !(playerGui && layer->isDescendantOf(playerGui.get())) &&
            !(coreGui && layer->isDescendantOf(coreGui.get())))
            roots.push_back(layer);
    }
    gui::settle(env);
    const bool everything = std::exchange(w.allStirred, false);
    const std::unordered_set<uint64_t> left = std::exchange(w.left, {});
    std::unordered_set<uint64_t> whole, alone, above;
    if (!everything) {
        auto climb = [&above](InstanceRef at) {
            while ((at = at->parent.lock()) && above.insert(at->id).second)
                ;
        };
        for (const std::weak_ptr<Instance>& weak : w.stirred)
            if (const InstanceRef top = weak.lock(); top && whole.insert(top->id).second)
                climb(top);
        std::erase_if(w.heard, [&](const auto& entry) {
            const InstanceRef object = entry.second.lock();
            if (object && alone.insert(object->id).second)
                climb(object);
            return !object;
        });
    }
    w.stirred.clear();
    std::vector<InstanceRef> objects;
    for (const InstanceRef& host : roots) {
        if (!host)
            continue;
        std::vector<InstanceRef> below;
        if (!everything) {
            collectStirred(host, whole, alone, above, below);
        } else {
            if (host->isA("LayerCollector"))
                below.push_back(host);
            host->collectDescendants(below);
        }
        for (InstanceRef& d : below)
            if (watched(*d))
                objects.push_back(std::move(d));
    }
    for (const InstanceRef& object : objects) {
        if (env.expired())
            return;
        report(L, env, w, object);
    }
    auto onScreen = [&roots](const InstanceRef& object) {
        for (InstanceRef at = object; at; at = at->parent.lock())
            if (std::find(roots.begin(), roots.end(), at) != roots.end())
                return true;
        return false;
    };
    std::vector<InstanceRef> gone;
    for (auto it = w.reported.begin(); it != w.reported.end();) {
        if (it->second.seen == w.flushes || it->second.gone || (!everything && !left.contains(it->first))) {
            it = it->second.object.expired() ? w.reported.erase(it) : std::next(it);
            continue;
        }
        InstanceRef object = it->second.object.lock();
        if (!object) {
            it = w.reported.erase(it);
            continue;
        }
        if (quietLayer(env, object) || (!everything && onScreen(object))) {
            ++it;
            continue;
        }
        gone.push_back(std::move(object));
        ++it;
    }
    for (const InstanceRef& object : gone) {
        if (env.expired())
            return;
        report(L, env, w, object);
        w.reported[object->id].gone = true;
    }
}

// leakd.fr
void changedHook(lua_State* L, const InstanceRef& self, const Variant&) {
    guiChanged(L, self);
    if (self->isA("SurfaceGuiBase"))
        gui::place(envOf(L), self);
}

void cameraHook(lua_State* L, const InstanceRef&, const Variant&) { guiCameraMoved(L); }

void nothingHook(lua_State*, const InstanceRef&, const Variant&) {}

}

void guiCameraMoved(lua_State* L) {
    World& w = gui::world(envOf(L));
    w.boardsQueued = w.boards;
}

void guiFrameDrawn(Env& env) {
    World& w = gui::world(env);
    lua_State* L = env.L;
    if (std::exchange(w.boardsQueued, false)) {
        InstanceRef changed;
        const std::vector<std::weak_ptr<Instance>> layers = w.layers;
        for (const std::weak_ptr<Instance>& weak : layers)
            if (InstanceRef layer = weak.lock(); layer && layer->isA("BillboardGui"))
                if (gui::drawBoard(env, layer))
                    changed = std::move(layer);
        if (changed)
            guiChanged(L, changed);
        w.boardsQueued = false;
    }
    if (w.flushQueued)
        flush(L);
}

void guiPartSized(lua_State* L, const InstanceRef& part) {
    World& w = gui::world(envOf(L));
    if (w.layers.empty())
        return;
    std::vector<InstanceRef> on;
    for (const std::weak_ptr<Instance>& weak : w.layers)
        if (InstanceRef layer = weak.lock(); layer && layer->isA("SurfaceGuiBase"))
            if (const InstanceRef adornee = link(*layer, "Adornee"); (adornee ? adornee : layer->parent.lock()) == part)
                on.push_back(std::move(layer));
    if (!on.empty())
        guiChanged(L, on.front());
    for (const InstanceRef& layer : on)
        gui::place(envOf(L), layer);
}

// by Prostone
namespace {
void await(Env& env, World& w) {
    if (!w.listened || !w.flushQueued || w.awaited || !env.scheduler)
        return;
    w.awaited = true;
    env.scheduler->addRenderHook([](lua_State* L) { return gui::world(envOf(L)).awaited = false; });
}

void moved(lua_State* L) {
    Env& env = envOf(L);
    World& w = gui::world(env);
    ++w.generation;
    w.boardsQueued = w.boards;
    w.flushQueued = true;
    await(env, w);
}

InstanceRef holderOf(const InstanceRef& object) {
    if (!object || gui::isPlaced(*object))
        return object;
    return gui::containerOf(*object);
}
}

void guiChanged(lua_State* L, const InstanceRef& object) {
    gui::touch(gui::world(envOf(L)), object);
    moved(L);
}

void guiRestyled(lua_State* L, const InstanceRef& object) {
    gui::world(envOf(L)).texts.erase(object->id);
    guiChanged(L, object);
}

void guiHeard(lua_State* L, const InstanceRef& object) {
    if (!watched(*object))
        return;
    World& w = gui::world(envOf(L));
    if (object->isA("TextLabel") || object->isA("TextButton") || object->isA("TextBox"))
        w.heard.try_emplace(object->id, object);
    w.listened = true;
    await(envOf(L), w);
}

void guiDetached(lua_State* L, const std::vector<InstanceRef>& nodes) {
    World& w = gui::world(envOf(L));
    const InstanceRef& root = nodes.front();
    if (const InstanceRef holder = holderOf(root))
        gui::touch(w, holder);
    bool any = false;
    for (size_t i = 1; i < nodes.size(); ++i) {
        if (gui::isPlaced(*nodes[i]))
            gui::touch(w, nodes[i]);
        if (nodes[i]->isA("GuiObject"))
            gui::takenOut(w, *nodes[i]);
        if (watched(*nodes[i]))
            w.left.insert(nodes[i]->id);
        any = any || nodes[i]->isA("GuiBase2d");
    }
    if (any)
        moved(L);
    gui::dropFocus(L);
}

// made by Prostone - leakd.fr
uint64_t guiReads(Env& env) { return gui::world(env).reads; }

void guiMoved(lua_State* L, const std::vector<InstanceRef>& subtree, const InstanceRef& from) {
    bool gui = false;
    for (const InstanceRef& i : subtree) {
        if (!i->isA("GuiBase2d") && !i->isA("UIBase"))
            continue;
        if (Env& env = envOf(L); i->isA("GuiObject") && env.scheduler) {
            World& w = gui::world(env);
            const double now = env.scheduler->time();
            if (w.seen.size() > 200'000)
                std::erase_if(w.seen, [&](const auto& entry) { return entry.second.shown < now - 2 && entry.second.clicked < now - 2; });
            auto [entry, first] = w.seen.try_emplace(i->id);
            entry->second.shown = now;
            if (first)
                entry->second.clicked = now;
            if (!gui) {
                w.ranks.erase(i->id);
                w.spots.erase(i->id);
            }
        }
        gui = true;
        if (!i->isA("SurfaceGuiBase") && !i->isA("BillboardGui"))
            continue;
        World& w = gui::world(envOf(L));
        w.boards = w.boards || i->isA("BillboardGui");
        if (w.layers.size() < 4096 && std::none_of(w.layers.begin(), w.layers.end(),
                                          [&](const std::weak_ptr<Instance>& l) { return l.lock() == i; }))
            w.layers.push_back(i);
    }
    if (gui) {
        World& w = gui::world(envOf(L));
        const InstanceRef& front = subtree.front();
        const InstanceRef before = holderOf(from), after = holderOf(front->parent.lock());
        if (before && !after && (gui::isPlaced(*from) || from->isA("Folder")))
            for (const InstanceRef& i : subtree) {
                InstanceRef up = i->isA("GuiObject") ? i : nullptr;
                while (up && up != front && (up = up->parent.lock()) && up != front && up->isA("Folder")) {}
                if (up == front && (i == front || front->isA("Folder")))
                    gui::takenOut(w, *i);
            }
        if (front->isA("UIBase") && std::none_of(subtree.begin(), subtree.end(), [](const InstanceRef& i) { return i->isA("GuiBase2d"); })) {
            for (const InstanceRef& changed : {from, front->parent.lock()})
                if (changed && gui::isPlaced(*changed))
                    gui::touch(w, changed);
        } else if (gui::isPlaced(*front) || (!before && !after)) {
            for (const InstanceRef& i : subtree)
                if (gui::isPlaced(*i)) {
                    gui::touch(w, i);
                    if (i == front)
                        break;
                }
            if (before)
                gui::touch(w, before, true);
        } else {
            w.all = true;
        }
        for (const InstanceRef& i : subtree)
            if (watched(*i))
                w.left.insert(i->id);
        moved(L);
        if (!w.asked.empty())
            for (const InstanceRef& i : subtree)
                if (const auto asked = w.asked.find(i->id); asked != w.asked.end() && gui::place(envOf(L), i).rendered)
                    setProperty(L, i, "CanvasPosition", Vector2(asked->second));
        gui::dropFocus(L, &subtree);
        if (const InstanceRef& game = envOf(L).game; game && !front->isDescendantOf(game.get()))
            selectionLeft(L, subtree, from);
    }
    for (const InstanceRef& i : subtree)
        if (gui && i->isA("SurfaceGuiBase"))
            gui::place(envOf(L), i);
}

// LeakD Env Logger
void openGui(Env& env) {
    if (InstanceRef service = getService(env, "GuiService")) {
        service->properties["CoreEffectFolder"] = make(env, nullptr, "Folder", "VRCoreEffectParts");
        service->properties["CoreGuiFolder"] = make(env, nullptr, "Folder", "VRCorePanelParts");
    }
    registerProperty("GuiBase2d", "AbsolutePosition", getAbsolutePosition, nullptr);
    registerProperty("GuiBase2d", "AbsoluteSize", getAbsoluteSize, nullptr);
    registerProperty("GuiBase2d", "AbsoluteRotation", getAbsoluteRotation, nullptr);
    registerProperty("UIGridStyleLayout", "AbsoluteContentSize", getContentSize, nullptr);
    registerProperty("UIGridLayout", "AbsoluteCellSize", getCellSize, nullptr);
    registerProperty("UIGridLayout", "AbsoluteCellCount", getCellCount, nullptr);
    registerProperty("ScrollingFrame", "AbsoluteWindowSize", getWindowSize, nullptr);
    registerProperty("ScrollingFrame", "MaxCanvasPosition", getMaxCanvas, nullptr);
    registerProperty("ScrollingFrame", "VerticalBarRect", getVerticalBar, nullptr);
    registerProperty("ScrollingFrame", "HorizontalBarRect", getHorizontalBar, nullptr);
    registerProperty("GuiBase2d", "RawRect2D", getRawRect, nullptr);
    registerProperty("GuiBase2d", "ClippedRect", getClippedRect, nullptr);
    registerProperty("GuiBase2d", "TotalGroupScale", getGroupScale, nullptr);
    registerMethod("BillboardGui", "GetScreenSpaceBounds", screenSpaceBounds);
    registerProperty("ScrollingFrame", "AbsoluteCanvasSize", getCanvasSize, nullptr);
    registerPropertyRule("ScrollingFrame", "CanvasPosition", canvasPositionRule);
    registerProperty("GuiService", "TopbarInset", getTopbarInset, nullptr);
    for (const char* cls : {"GuiBase2d", "UIBase"})
        registerPropertyHook(cls, "*", changedHook);
    registerPropertyHook("Camera", "*", cameraHook);
    registerPropertyHook("Camera", "ViewportSize", changedHook);
    for (const char* cls : {"UIGradient", "UIStroke", "UICorner"})
        registerPropertyHook(cls, "*", nothingHook);
    for (const char* property : {"BackgroundColor3", "BackgroundTransparency", "BorderColor3", "TextColor3", "TextTransparency", "TextStrokeColor3",
             "TextStrokeTransparency", "PlaceholderColor3", "ImageColor3", "ImageTransparency", "ImageRectOffset", "ScrollBarImageColor3",
             "ScrollBarImageTransparency", "GroupColor3", "GroupTransparency"})
        registerQuietProperty("GuiBase2d", property);
    openGuiInput(env);
    openGuiSort();
}

}
