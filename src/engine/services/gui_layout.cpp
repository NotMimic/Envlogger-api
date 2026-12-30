// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/camera.h"
#include "engine/services/gui_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

namespace rbx::services {
void humanoidsMoved();
namespace gui {
namespace {

constexpr double kTopBar = 58.0;
constexpr double kTopBarButtons = 208;
constexpr int kMaxDepth = 500;
constexpr int kMaxNested = 24;
constexpr int kMaxRefined = 3;
constexpr int kListPasses = 12;
constexpr double kPi = 3.14159265358979323846;
constexpr double kHuge = 1e7;

template <class T>
T read(const Instance& inst, const char* name) {
    if (inst.styled)
        if (const Variant* given = styledValue(inst, name))
            if (const T* p = std::get_if<T>(given))
                return *p;
    if (const Variant* held = heldProperty(inst, name)) {
        const T* p = std::get_if<T>(held);
        return p ? *p : T{};
    }
    Variant v = getProperty(inst, name);
    if (const T* p = std::get_if<T>(&v))
        return *p;
    return T{};
}
UDim2 udim2Of(const Instance& i, const char* name) { return read<UDim2>(i, name); }
UDim udimOf(const Instance& i, const char* name) { return read<UDim>(i, name); }
Vector2 vector2Of(const Instance& i, const char* name) { return read<Vector2>(i, name); }
double numberOf(const Instance& i, const char* name) { return read<double>(i, name); }
bool boolOf(const Instance& i, const char* name) { return read<bool>(i, name); }
std::string_view itemOf(const Instance& i, const char* name) {
    EnumValue e = read<EnumValue>(i, name);
    return e.item ? std::string_view(e.item->name) : std::string_view();
}

// by LeakD - leakd.fr
double finite(double v) { return std::isfinite(v) ? std::clamp(v, -kHuge, kHuge) : 0; }

World::Measured measure(Env& env, const InstanceRef& object, double areaW, double areaH, int depth);
Slot freeSlot(Env& env, const InstanceRef& child, const Area& area, int depth);
Arrangement arrangeLayout(Env& env, const InstanceRef& layout, const InstanceRef& container, const Area& area, int depth);

struct Padding {
    double left = 0, top = 0, right = 0, bottom = 0;
};

Padding paddingOf(const Instance& container, double width, double height) {
    Padding out;
    if (InstanceRef pad = component(container, "UIPadding")) {
        auto side = [&](const char* name, double extent) {
            UDim u = udimOf(*pad, name);
            return finite(u.scale * extent + u.offset);
        };
        out = {side("PaddingLeft", width), side("PaddingTop", height), side("PaddingRight", width),
            side("PaddingBottom", height)};
    }
    return out;
}

Area contentArea(const Instance& container, double width, double height) {
    Padding p = paddingOf(container, width, height);
    double left = p.left, top = p.top, right = width - p.right, bottom = height - p.bottom;
    if (right < left)
        std::swap(left, right);
    if (bottom < top)
        std::swap(top, bottom);
    return {left, top, right - left, bottom - top};
}

Vector2 anchorOf(const Instance& object) {
    Vector2 a = vector2Of(object, "AnchorPoint");
    auto unit = [](float v) { return v > 0 ? std::min(v, 1.0f) : 0.0f; };
    return {unit(a.x), unit(a.y)};
}

double uiScale(const Instance& object) {
    InstanceRef scale = component(object, "UIScale");
    double s = scale ? numberOf(*scale, "Scale") : 1.0;
    return std::isfinite(s) ? std::clamp(s, 1e-7, 1000.0) : 1.0;
}

// leakd.fr
Slot scaled(const Instance& object, uint64_t id, Box box) {
    const Vector2 anchor = anchorOf(object);
    double s = uiScale(object);
    if (s != 1.0) {
        double ax = box.x + anchor.x * box.w, ay = box.y + anchor.y * box.h;
        box.w *= s;
        box.h *= s;
        box.x = ax - anchor.x * box.w;
        box.y = ay - anchor.y * box.h;
    }
    return {id, box, s};
}

bool limitsOf(const Instance& object, Vector2& min, Vector2& max) {
    InstanceRef limit = component(object, "UISizeConstraint");
    if (!limit)
        return false;
    min = vector2Of(*limit, "MinSize");
    max = vector2Of(*limit, "MaxSize");
    return min.x <= max.x && min.y <= max.y;
}

void clampToLimits(const Instance& object, double& w, double& h) {
    Vector2 min, max;
    if (limitsOf(object, min, max)) {
        w = std::clamp(w, double(min.x), double(max.x));
        h = std::clamp(h, double(min.y), double(max.y));
    }
}

void applyAspect(const Instance& object, double areaW, double areaH, double& w, double& h) {
    InstanceRef aspect = component(object, "UIAspectRatioConstraint");
    if (!aspect)
        return;
    double r = numberOf(*aspect, "AspectRatio");
    if (!(r > 0) || !std::isfinite(r))
        return;
    if (itemOf(*aspect, "AspectType") == "ScaleWithParentSize") {
        if (itemOf(*aspect, "DominantAxis") == "Height")
            w = h * r;
        else
            h = w / r;
        double fit = 1;
        if (w > areaW)
            fit = std::max(0.0, areaW / w);
        if (h > areaH)
            fit = std::min(fit, std::max(0.0, areaH / h));
        w *= fit;
        h *= fit;
    } else if (w > h * r) {
        w = h * r;
    } else {
        h = w / r;
    }
}

// by Prostone
Vector2 extents(Env& env, const InstanceRef& object, const Area& area, double wrap, int depth) {
    double right = 0, bottom = 0;
    if (InstanceRef layout = layoutOf(*object)) {
        Arrangement a = arrangeLayout(env, layout, object, area, depth);
        right = a.reachW >= 0 ? a.reachW : a.contentW;
        bottom = a.reachH >= 0 ? a.reachH : a.contentH;
    } else {
        for (const InstanceRef& child : guiChildren(*object)) {
            if (!boolOf(*child, "Visible"))
                continue;
            Slot slot = freeSlot(env, child, area, depth);
            right = std::max(right, slot.box.x + slot.box.w - area.x);
            bottom = std::max(bottom, slot.box.y + slot.box.h - area.y);
        }
    }
    Vector2 text = textBoundsOf(env, *object, wrap);
    return {float(std::max(right, double(text.x))), float(std::max(bottom, double(text.y)))};
}

World::Measured measure(Env& env, const InstanceRef& object, double areaW, double areaH, int depth) {
    World& w = world(env);
    auto known = w.measured.find(object->id);
    if (known != w.measured.end() && known->second.areaW == areaW && known->second.areaH == areaH)
        return known->second;
    UDim2 size = udim2Of(*object, "Size");
    std::string_view constraint = itemOf(*object, "SizeConstraint");
    double baseX = constraint == "RelativeYY" ? areaH : areaW;
    double baseY = constraint == "RelativeXX" ? areaW : areaH;
    double width = finite(size.x.scale * baseX + size.x.offset);
    double height = finite(size.y.scale * baseY + size.y.offset);
    clampToLimits(*object, width, height);
    applyAspect(*object, areaW, areaH, width, height);
    World::Measured out;
    out.areaW = areaW;
    out.areaH = areaH;
    out.baseW = width;
    out.baseH = height;
    std::string_view automatic = itemOf(*object, "AutomaticSize");
    bool autoX = automatic == "X" || automatic == "XY", autoY = automatic == "Y" || automatic == "XY";
    if ((autoX || autoY) && depth < kMaxNested) {
        if (known != w.measured.end() && known->second.baseW == width && known->second.baseH == height) {
            known->second.areaW = areaW;
            known->second.areaH = areaH;
            return known->second;
        }
        const InstanceRef layout = layoutOf(*object);
        const bool list = layout && layout->isA("UIListLayout"), pages = layout && layout->isA("UIPageLayout");
        const Padding pad = paddingOf(*object, width, height);
        const double padW = pad.left + pad.right, padH = pad.top + pad.bottom;
        const Area own = contentArea(*object, width, height);
        const double wrap = autoX ? 0 : std::max(1.0, own.w);
        Area area{autoX ? std::min(0.0, width) : 0, autoY ? std::min(0.0, height) : 0,
            autoX ? list ? width - padW : std::abs(width) : own.w, autoY ? list ? height - padH : std::abs(height) : own.h, autoX, autoY};
        if (pages) {
            area.w = autoX ? areaW : area.w;
            area.h = autoY ? areaH : area.h;
        }
        const Vector2 first = extents(env, object, area, wrap, depth + 1);
        Vector2 last = first;
        const int passes = depth >= kMaxRefined ? 1 : list && depth == 0 ? kListPasses : 2;
        for (int pass = 1;; ++pass) {
            Area next = area;
            if (autoX)
                next.w = std::max(last.x - area.x, width - padW);
            if (autoY)
                next.h = std::max(last.y - area.y, height - padH);
            const bool same = next.w == area.w && next.h == area.h;
            area = next;
            if (same || pass >= passes)
                break;
            const Vector2 before = std::exchange(last, extents(env, object, area, wrap, depth + 1));
            if ((before.x == last.x && before.y == last.y) || pass + 1 >= passes)
                break;
        }
        const bool scrolls = object->isA("ScrollingFrame");
        if (autoX) {
            out.innerW = scrolls ? -1 : area.w;
            out.innerX = scrolls ? 0 : area.x;
            width = std::max({width, first.x + padW, double(last.x)});
        }
        if (autoY) {
            out.innerH = scrolls ? -1 : area.h;
            out.innerY = scrolls ? 0 : area.y;
            height = std::max({height, first.y + padH, double(last.y)});
        }
    }
    out.size = {float(finite(width)), float(finite(height))};
    w.measured[object->id] = out;
    return out;
}

// made by Prostone - leakd.fr
Slot freeSlot(Env& env, const InstanceRef& child, const Area& area, int depth) {
    World::Measured m = measure(env, child, area.w, area.h, depth);
    UDim2 position = udim2Of(*child, "Position");
    Vector2 anchor = anchorOf(*child);
    auto spot = [](const UDim& p, double extent, float anchor, float size) {
        const float at = p.scale * float(extent) + float(p.offset);
        return double(at - anchor * size);
    };
    Box box{finite(area.x + spot(position.x, area.w, anchor.x, m.size.x)), finite(area.y + spot(position.y, area.h, anchor.y, m.size.y)),
        m.size.x, m.size.y};
    Slot slot = scaled(*child, child->id, box);
    slot.inner(m);
    return slot;
}

Slot staleSlot(const InstanceRef& object, double w, double h) {
    Slot slot;
    slot.child = object->id;
    slot.scale = uiScale(*object);
    slot.box = {0, 0, w * slot.scale, h * slot.scale};
    slot.stale = true;
    return slot;
}

double alignFactor(std::string_view alignment) {
    return alignment == "Center" ? 0.5 : alignment == "Right" || alignment == "Bottom" || alignment == "End" ? 1.0 : 0.0;
}

struct Item {
    InstanceRef object;
    double main = 0, cross = 0, scale = 1;
    double grow = 0, shrink = 0;
    double least = 0, most = kHuge;
    std::string_view align;
    World::Measured measured;
    double own = 0;
};

double flexLine(std::vector<Item>& items, size_t begin, size_t end, double free) {
    const bool grows = free > 0;
    auto weight = [&](const Item& item) { return grows ? item.grow : item.shrink * item.own; };
    std::vector<bool> fixed(end - begin, false);
    double rest = free;
    for (size_t round = begin; round < end; ++round) {
        double total = 0;
        for (size_t i = begin; i < end; ++i)
            total += fixed[i - begin] ? 0 : weight(items[i]);
        if (!(total > 0))
            break;
        bool met = false;
        double given = 0;
        for (size_t i = begin; i < end; ++i) {
            Item& item = items[i];
            if (fixed[i - begin] || !(weight(item) > 0))
                continue;
            const float wanted = float(item.own) + float(rest) * float(weight(item) / total);
            const double got = std::clamp(double(wanted), item.least, std::max(item.least, item.most));
            if (got != wanted) {
                met = fixed[i - begin] = true;
                item.main = got;
                given += got - item.own;
            }
        }
        if (met) {
            rest -= given;
            if (grows != (rest > 0))
                break;
            continue;
        }
        for (size_t i = begin; i < end; ++i)
            if (!fixed[i - begin] && weight(items[i]) > 0)
                items[i].main = float(items[i].own) + float(rest) * float(weight(items[i]) / total);
        return 0;
    }
    return rest;
}

// LeakD Env Logger
std::pair<double, double> distribute(std::string_view flex, double free, size_t count, double factor) {
    if (free > 0 && count > 0) {
        if (flex == "SpaceBetween" && count > 1)
            return {0.0, free / double(count - 1)};
        if (flex == "SpaceAround")
            return {free / double(count) / 2, free / double(count)};
        if (flex == "SpaceEvenly")
            return {free / double(count + 1), free / double(count + 1)};
    }
    return {free * factor, 0.0};
}

Arrangement arrangeList(Env& env, const InstanceRef& layout, const InstanceRef& container, const Area& area, int depth) {
    Arrangement out;
    bool horizontal = itemOf(*layout, "FillDirection") == "Horizontal";
    std::string_view mainFlex = itemOf(*layout, horizontal ? "HorizontalFlex" : "VerticalFlex");
    std::string_view crossFlex = itemOf(*layout, horizontal ? "VerticalFlex" : "HorizontalFlex");
    double mainSpace = horizontal ? area.w : area.h, crossSpace = horizontal ? area.h : area.w;
    UDim padding = udimOf(*layout, "Padding");
    double gapMain = finite(padding.scale * mainSpace + padding.offset);
    double gapCross = finite(padding.scale * crossSpace + padding.offset);
    double mainFactor = alignFactor(itemOf(*layout, horizontal ? "HorizontalAlignment" : "VerticalAlignment"));
    double crossFactor = alignFactor(itemOf(*layout, horizontal ? "VerticalAlignment" : "HorizontalAlignment"));
    std::string_view lineAlign = itemOf(*layout, "ItemLineAlignment");
    bool wraps = boolOf(*layout, "Wraps");

    std::vector<Item> items;
    for (const InstanceRef& object : sortedItems(env, *layout, *container, true)) {
        World::Measured m = measure(env, object, area.w, area.h, depth);
        Vector2 size = m.size;
        if (!boolOf(*object, "Visible")) {
            Slot slot = staleSlot(object, size.x, size.y);
            slot.inner(m);
            out.add(slot);
            continue;
        }
        Item item;
        item.object = object;
        item.measured = m;
        item.scale = uiScale(*object);
        item.main = (horizontal ? size.x : size.y) * item.scale;
        item.cross = (horizontal ? size.y : size.x) * item.scale;
        item.own = item.main;
        if (Vector2 least, most; limitsOf(*object, least, most)) {
            item.least = std::max(0.0, (horizontal ? least.x : least.y) * item.scale);
            item.most = std::min(kHuge, (horizontal ? most.x : most.y) * item.scale);
        }
        if (InstanceRef flex = component(*object, "UIFlexItem")) {
            std::string_view mode = itemOf(*flex, "FlexMode");
            if (mode == "Grow")
                item.grow = 1;
            else if (mode == "Shrink")
                item.shrink = 1;
            else if (mode == "Fill")
                item.grow = item.shrink = 1;
            else if (mode == "Custom") {
                item.grow = std::max(0.0, numberOf(*flex, "GrowRatio"));
                item.shrink = std::max(0.0, numberOf(*flex, "ShrinkRatio"));
            }
            item.align = itemOf(*flex, "ItemLineAlignment");
        } else if (mainFlex == "Fill") {
            item.grow = item.shrink = 1;
        }
        items.push_back(std::move(item));
    }
    size_t n = items.size();
    if (!n)
        return out;
    auto place = [&](const Item& item, double at, double c, double cross) {
        Box box = horizontal ? Box{area.x + at, area.y + c, item.main, cross} : Box{area.x + c, area.y + at, cross, item.main};
        Slot slot{item.object->id, box, item.scale};
        slot.inner(item.measured);
        if (item.main != item.own)
            (horizontal ? slot.innerW : slot.innerH) = -1;
        if (cross != item.cross)
            (horizontal ? slot.innerH : slot.innerW) = -1;
        out.add(slot);
    };

// by LeakD
    std::vector<std::pair<size_t, size_t>> lines;
    if (wraps) {
        size_t begin = 0;
        double used = 0;
        for (size_t i = 0; i < n; ++i) {
            double need = items[i].main + (i > begin ? gapMain : 0);
            if (i > begin && used + need > mainSpace + 1e-6) {
                lines.emplace_back(begin, i);
                begin = i;
                used = items[i].main;
            } else {
                used += need;
            }
        }
        lines.emplace_back(begin, n);
    } else {
        lines.emplace_back(0, n);
    }

    std::vector<double> lineCross, lineMain, lineFree;
    for (auto [begin, end] : lines) {
        double sum = gapMain * double(end - begin - 1), cross = 0;
        for (size_t i = begin; i < end; ++i)
            sum += items[i].main;
        double free = flexLine(items, begin, end, mainSpace - sum);
        double used = gapMain * double(end - begin - 1);
        for (size_t i = begin; i < end; ++i) {
            used += items[i].main;
            cross = std::max(cross, items[i].cross);
        }
        lineCross.push_back(cross);
        lineMain.push_back(used);
        lineFree.push_back(free);
    }

    double totalCross = gapCross * double(lines.size() - 1);
    for (double c : lineCross)
        totalCross += c;
    double crossStart = 0, crossGap = 0;
    double contentCross = totalCross;
    double crossFree = crossSpace - totalCross;
    if (crossFlex == "Fill" && crossFree > 0) {
        for (double& c : lineCross)
            c += crossFree / double(lines.size());
        contentCross = crossSpace;
        crossFree = 0;
    }
    std::tie(crossStart, crossGap) = distribute(crossFlex, crossFree, lines.size(), crossFactor);

// Discord: prostone_hel - leakd.fr
    double crossAt = crossStart, contentMain = 0;
    for (size_t line = 0; line < lines.size(); ++line) {
        auto [begin, end] = lines[line];
        auto [start, gap] = distribute(mainFlex, lineFree[line], end - begin, mainFactor);
        double step = gapMain + gap;
        if (mainFlex.starts_with("Space") && end - begin > 1) {
            auto [first, spread] = distribute(mainFlex, lineFree[line] + gapMain * double(end - begin - 1), end - begin, mainFactor);
            if (spread >= gapMain) {
                start = first;
                step = spread;
            }
        }
        double at = start;
        for (size_t i = begin; i < end; ++i) {
            const Item& item = items[i];
            std::string_view align = !item.align.empty() && item.align != "Automatic" ? item.align : lineAlign;
            double cross = item.cross, offset;
            if (align == "Stretch" || (align == "Automatic" && crossFlex == "Fill")) {
                cross = lineCross[line];
                offset = 0;
            } else {
                double factor = align == "Start" ? 0.0 : align == "Center" ? 0.5 : align == "End" ? 1.0 : crossFactor;
                offset = (lineCross[line] - cross) * factor;
            }
            place(item, at, crossAt + offset, cross);
            at += item.main + step;
        }
        contentMain = std::max(contentMain, lineMain[line]);
        crossAt += lineCross[line] + gapCross + crossGap;
    }
    out.contentW = horizontal ? contentMain : contentCross;
    out.contentH = horizontal ? contentCross : contentMain;
    return out;
}

Arrangement arrangeGrid(Env& env, const InstanceRef& layout, const InstanceRef& container, const Area& area, int) {
    Arrangement out;
    UDim2 cellSize = udim2Of(*layout, "CellSize"), cellGap = udim2Of(*layout, "CellPadding");
    double cw = std::max(0.0, finite(cellSize.x.scale * area.w + cellSize.x.offset));
    double ch = std::max(0.0, finite(cellSize.y.scale * area.h + cellSize.y.offset));
    double px = finite(cellGap.x.scale * area.w + cellGap.x.offset);
    double py = finite(cellGap.y.scale * area.h + cellGap.y.offset);
    out.cellW = cw;
    out.cellH = ch;
    std::vector<InstanceRef> items;
    for (InstanceRef& object : sortedItems(env, *layout, *container, true)) {
        if (boolOf(*object, "Visible"))
            items.push_back(std::move(object));
        else
            out.add(staleSlot(object, cw, ch));
    }
    int n = int(std::min<size_t>(items.size(), 1'000'000));
    if (!n)
        return out;
    bool horizontal = itemOf(*layout, "FillDirection") != "Vertical";
    double space = horizontal ? area.w : area.h, step = horizontal ? cw + px : ch + py;
    double pad = horizontal ? px : py;
    const bool open = horizontal ? area.openW : area.openH;
    int perLine = step > 0 && !open ? int(std::clamp(std::floor((space + pad) / step + 1e-6), 1.0, 1e6)) : n;
    int most = int(std::clamp(numberOf(*layout, "FillDirectionMaxCells"), 0.0, 1e6));
    if (most > 0)
        perLine = std::min(perLine, most);
    int lineCount = (n + perLine - 1) / perLine;
    out.columns = horizontal ? std::min(perLine, n) : lineCount;
    out.rows = horizontal ? lineCount : std::min(perLine, n);
    double blockW = out.columns * cw + (out.columns - 1) * px, blockH = out.rows * ch + (out.rows - 1) * py;
    double ox = area.x + (area.w - blockW) * alignFactor(itemOf(*layout, "HorizontalAlignment"));
    double oy = area.y + (area.h - blockH) * alignFactor(itemOf(*layout, "VerticalAlignment"));
    std::string_view corner = itemOf(*layout, "StartCorner");
    bool flipX = corner == "TopRight" || corner == "BottomRight";
    bool flipY = corner == "BottomLeft" || corner == "BottomRight";
    for (int i = 0; i < n; ++i) {
        int major = i % perLine, minor = i / perLine;
        int column = horizontal ? major : minor, row = horizontal ? minor : major;
        if (flipX)
            column = out.columns - 1 - column;
        if (flipY)
            row = out.rows - 1 - row;
        Box box{ox + column * (cw + px), oy + row * (ch + py), cw, ch};
        out.add(scaled(*items[i], items[i]->id, box));
    }
    out.contentW = blockW;
    out.contentH = blockH;
    return out;
}

// by LeakD - leakd.fr
Arrangement arrangeTable(Env& env, const InstanceRef& layout, const InstanceRef& container, const Area& area, int depth) {
    Arrangement out;
    std::vector<InstanceRef> majors;
    size_t total = 0;
    for (InstanceRef& major : sortedItems(env, *layout, *container, true)) {
        const bool seen = boolOf(*major, "Visible");
        if (!seen)
            out.add(staleSlot(major, area.w, area.h));
        if (seen) {
            majors.push_back(std::move(major));
            continue;
        }
        std::vector<Slot>& slots = out.cells[major->id];
        for (const InstanceRef& cell : sortedItems(env, *layout, *major, true))
            if (++total <= 100'000) {
                Vector2 size = measure(env, cell, area.w, area.h, depth).size;
                slots.push_back(staleSlot(cell, size.x, size.y));
            }
    }
    if (majors.empty())
        return out;
    const bool columnMajor = itemOf(*layout, "MajorAxis") == "ColumnMajor";
    const bool sideways = columnMajor != (itemOf(*layout, "FillDirection") == "Horizontal");
    const bool fillAlong = boolOf(*layout, "FillEmptySpaceColumns"), fillAcross = boolOf(*layout, "FillEmptySpaceRows");
    UDim2 padding = udim2Of(*layout, "Padding");
    double px = finite(padding.x.scale * area.w + padding.x.offset);
    double py = finite(padding.y.scale * area.h + padding.y.offset);
    double alongGap = sideways ? py : px, acrossGap = sideways ? px : py;
    double alignX = alignFactor(itemOf(*layout, "HorizontalAlignment")), alignY = alignFactor(itemOf(*layout, "VerticalAlignment"));
    std::vector<std::vector<InstanceRef>> cells;
    std::vector<double> along, across, together;
    std::vector<double> inputs{area.w, area.h, px, py, alignX, alignY, double(columnMajor), double(sideways), double(fillAlong),
        double(fillAcross)};
    for (const InstanceRef& major : majors) {
        cells.emplace_back();
        double largest = 0, sum = 0;
        std::vector<Slot>& slots = out.cells[major->id];
        for (InstanceRef& cell : sortedItems(env, *layout, *major, true)) {
            if (++total > 100'000)
                break;
            Vector2 size = measure(env, cell, area.w, area.h, depth).size;
            if (!boolOf(*cell, "Visible")) {
                slots.push_back(staleSlot(cell, size.x, size.y));
                continue;
            }
            const size_t c = cells.back().size();
            double length = sideways ? size.y : size.x, wide = sideways ? size.x : size.y;
            if (along.size() <= c)
                along.push_back(0);
            along[c] = std::max(along[c], length);
            largest = std::max(largest, wide);
            sum += wide + (c ? acrossGap : 0);
            inputs.push_back(length);
            inputs.push_back(wide);
            cells.back().push_back(std::move(cell));
        }
        inputs.push_back(-1);
        across.push_back(largest);
        together.push_back(sum);
    }
    if (depth == 0) {
        auto [entry, first] = world(env).tables.try_emplace(layout->id);
        TableState& state = entry->second;
        if (first || state.inputs != inputs) {
            state.turned = !first && state.sideways != sideways;
            state.sideways = sideways;
            state.inputs = std::move(inputs);
        }
        if (state.turned)
            across = together;
    }
    auto sum = [](const std::vector<double>& sizes) {
        double s = 0;
        for (double v : sizes)
            s += v;
        return s;
    };
    auto fill = [&](std::vector<double>& sizes, double gap, double space) {
        float used = float(sum(sizes)), free = float(space - gap * double(sizes.empty() ? 0 : sizes.size() - 1)) - used;
        if (!(used > 0 && free > 0))
            return false;
        for (double& v : sizes)
            v = float(v) + float(v) / used * free;
        return true;
    };
    const bool filledAlong = fillAlong && fill(along, alongGap, sideways ? area.h : area.w);
    const bool filledAcross = fillAcross && fill(across, acrossGap, sideways ? area.w : area.h);
    double alongTotal = sum(along) + alongGap * double(along.empty() ? 0 : along.size() - 1);
    double acrossTotal = sum(across) + acrossGap * double(across.size() - 1);
    double width = sideways ? acrossTotal : alongTotal, height = sideways ? alongTotal : acrossTotal;
    double ox = area.x + (area.w - width) * ((sideways ? filledAcross : filledAlong) ? 1 : alignX);
    double oy = area.y + (area.h - height) * ((sideways ? filledAlong : filledAcross) ? 1 : alignY);
    double at = 0;
    for (size_t m = 0; m < majors.size(); ++m) {
        Box major = sideways ? Box{ox + at, oy, across[m], alongTotal} : Box{ox, oy + at, alongTotal, across[m]};
        out.add({majors[m]->id, major, 1.0});
        std::vector<Slot>& slots = out.cells[majors[m]->id];
        const Padding pad = paddingOf(*majors[m], major.w, major.h);
        double cellAt = 0;
        for (size_t c = 0; c < cells[m].size(); ++c) {
            Box box = sideways ? Box{pad.left, pad.top + cellAt, across[m], along[c]}
                               : Box{pad.left + cellAt, pad.top, along[c], across[m]};
            slots.push_back({cells[m][c]->id, box, 1.0});
            cellAt += along[c] + alongGap;
        }
        at += across[m] + acrossGap;
    }
    out.contentW = width;
    out.contentH = height;
    return out;
}

// leakd.fr
Arrangement arrangePages(Env& env, const InstanceRef& layout, const InstanceRef& container, const Area& area, int depth) {
    Arrangement out;
    std::vector<InstanceRef> items;
    for (InstanceRef& object : sortedItems(env, *layout, *container, true)) {
        if (boolOf(*object, "Visible")) {
            items.push_back(std::move(object));
            continue;
        }
        World::Measured m = measure(env, object, area.w, area.h, depth);
        Slot slot = staleSlot(object, m.size.x, m.size.y);
        slot.inner(m);
        out.add(slot);
    }
    if (items.empty())
        return out;
    bool horizontal = itemOf(*layout, "FillDirection") != "Vertical";
    double mainSpace = horizontal ? area.w : area.h;
    UDim padding = udimOf(*layout, "Padding");
    double gap = finite(padding.scale * mainSpace + padding.offset);
    double hx = alignFactor(itemOf(*layout, "HorizontalAlignment"));
    double vy = alignFactor(itemOf(*layout, "VerticalAlignment"));
    Page& page = world(env).pages[layout->id];
    InstanceRef current = page.current.lock();
    size_t index = 0;
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i] == current)
            index = i;
    double count = double(items.size());
    if (!current || items[index] != current) {
        page.current = items[index];
        page.turned = double(index);
    }
    if (std::fmod(page.turned, count) != double(index) && std::fmod(page.turned, count) + count != double(index))
        page.turned = double(index);
    double shown = pageIndex(page, page.turned);
    const bool round = boolOf(*layout, "Circular") && boolOf(*layout, "Animated");
    if (round) {
        shown = std::fmod(shown, count);
        shown += shown < 0 ? count : 0;
    }
    double breadth = 0, longest = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        World::Measured m = measure(env, items[i], area.w, area.h, depth);
        Vector2 size = m.size;
        double offset = double(i) - shown;
        if (round && count > 1 && std::abs(offset) >= count / 2)
            offset += offset > 0 ? -count : count;
        double x = area.x + (area.w - size.x) * hx, y = area.y + (area.h - size.y) * vy;
        (horizontal ? x : y) += offset * (mainSpace + gap);
        Slot slot = scaled(*items[i], items[i]->id, {x, y, size.x, size.y});
        slot.inner(m);
        out.add(slot);
        breadth = std::max(breadth, double(horizontal ? size.y : size.x));
        longest = std::max(longest, double(horizontal ? size.x : size.y));
    }
    out.contentW = horizontal ? area.w * count + gap * (count - 1) : area.w;
    out.contentH = horizontal ? area.h : area.h * count + gap * (count - 1);
    out.reachW = horizontal ? longest : breadth;
    out.reachH = horizontal ? breadth : longest;
    return out;
}

// by Prostone
Arrangement arrangeLayout(Env& env, const InstanceRef& layout, const InstanceRef& container, const Area& area, int depth) {
    if (layout->isA("UIListLayout"))
        return arrangeList(env, layout, container, area, depth);
    if (layout->isA("UIGridLayout"))
        return arrangeGrid(env, layout, container, area, depth);
    if (layout->isA("UITableLayout"))
        return arrangeTable(env, layout, container, area, depth);
    if (layout->isA("UIPageLayout"))
        return arrangePages(env, layout, container, area, depth);
    return {};
}

Vector2 viewportSize(Env& env) {
    InstanceRef workspace = getService(env, "Workspace");
    InstanceRef camera = workspace ? link(*workspace, "CurrentCamera") : nullptr;
    if (camera) {
        Variant size = getProperty(*camera, "ViewportSize");
        if (const Vector2* v = std::get_if<Vector2>(&size))
            return *v;
    }
    return {1920, 1009};
}

bool onScreen(const Instance& layer) {
    const bool inWorld = spatial(layer);
    int depth = 0;
    for (InstanceRef p = layer.parent.lock(); p && depth < kMaxDepth; p = p->parent.lock(), ++depth) {
        std::string_view name = p->cls->name;
        if (name == "PlayerGui" || name == "CoreGui" || (inWorld && name == "Workspace"))
            return true;
    }
    return false;
}

InstanceRef adorned(const Instance& gui) {
    InstanceRef part = link(gui, "Adornee");
    return part ? part : gui.parent.lock();
}

Vector2 surfaceSize(World& w, const Instance& gui) {
    Vector2 size;
    if (itemOf(gui, "SizingMode") != "PixelsPerStud") {
        size = vector2Of(gui, "CanvasSize");
    } else if (InstanceRef part = adorned(gui); part && part->isA("BasePart")) {
        const Vector3 studs = partSize(*part);
        const std::string_view face = itemOf(gui, "Face");
        const bool flat = face == "Top" || face == "Bottom", side = face == "Left" || face == "Right";
        const float perStud = float(numberOf(gui, "PixelsPerStud"));
        size = {(flat || side ? studs.z : studs.x) * perStud, (flat ? studs.x : studs.y) * perStud};
    } else {
        auto kept = w.kept.find(gui.id);
        return kept != w.kept.end() ? kept->second : vector2Of(gui, "AbsoluteSize");
    }
    size = {std::max(0.0f, float(finite(size.x))), std::max(0.0f, float(finite(size.y)))};
    return w.kept[gui.id] = size;
}

// made by Prostone - leakd.fr
Vector2 billboardSize(Env& env, const Instance& gui) {
    UDim2 size = udim2Of(gui, "Size");
    InstanceRef part = adorned(gui);
    double perStud = 0;
    InstanceRef workspace = getService(env, "Workspace");
    InstanceRef camera = workspace ? link(*workspace, "CurrentCamera") : nullptr;
    if (part && camera && (part->isA("BasePart") || part->isA("Attachment"))) {
        Vector3 at = part->isA("BasePart") ? partCFrame(*part).position : worldPivot(part).position;
        Vector3 eye = cframeOf(*camera, "CFrame").position;
        double dx = at.x - eye.x, dy = at.y - eye.y, dz = at.z - eye.z;
        double distance = std::max(0.1, std::sqrt(dx * dx + dy * dy + dz * dz));
        double fov = std::clamp(numberOf(*camera, "FieldOfView"), 1.0, 120.0);
        perStud = viewportSize(env).y / 2 / std::tan(fov / 2 * kPi / 180) / distance;
    }
    return {float(std::max(0.0, finite(size.x.scale * perStud + size.x.offset))),
        float(std::max(0.0, finite(size.y.scale * perStud + size.y.offset)))};
}

Placed placeLayer(Env& env, const InstanceRef& layer) {
    Placed out;
    const bool rendered = onScreen(*layer);
    const bool surface = layer->isA("SurfaceGuiBase");
    if (!rendered && !surface && !(layer->isA("ScreenGui") && env.game && layer->isDescendantOf(env.game.get()))) {
        const auto kept = world(env).kept.find(layer->id);
        const Vector2 size = kept != world(env).kept.end() ? kept->second : vector2Of(*layer, "AbsoluteSize");
        out.box = {0, 0, size.x, size.y};
        out.uw = size.x;
        out.uh = size.y;
        return out;
    }
    Vector2 view = viewportSize(env);
    if (layer->isA("ScreenGui")) {
        out.inset = float(kTopBar);
        std::string_view insets = itemOf(*layer, "ScreenInsets");
        if (insets == "TopbarSafeInsets")
            out.box = {kTopBarButtons, -kTopBar, view.x - kTopBarButtons, kTopBar};
        else if (boolOf(*layer, "IgnoreGuiInset") || insets == "None" || insets == "DeviceSafeInsets")
            out.box = {0, -kTopBar, view.x, view.y};
        else
            out.box = {0, 0, view.x, view.y - kTopBar};
    } else if (surface) {
        const Vector2 size = surfaceSize(world(env), *layer);
        out.box = {0, 0, size.x, size.y};
    } else if (layer->isA("BillboardGui")) {
        const Vector2 size = world(env).kept[layer->id];
        out.box = {0, 0, size.x, size.y};
    } else {
        out.box = {0, 0, view.x, view.y};
    }
    out.k = uiScale(*layer);
    out.uw = finite(out.box.w / out.k);
    out.uh = finite(out.box.h / out.k);
    out.rendered = rendered;
    return out;
}

// LeakD Env Logger
bool isTableRow(const Instance& container, InstanceRef& table) {
    table = containerOf(container);
    if (!table)
        return false;
    InstanceRef layout = layoutOf(*table);
    return layout && layout->isA("UITableLayout");
}
bool isTableRow(World& w, const Instance& container, InstanceRef& table) {
    int& row = w.holders[container.id].row;
    if (row != 0) {
        table = containerOf(container);
        row = table && !w.holders[table->id].bare && isTableRow(container, table);
    }
    return row == 1;
}

Area areaOf(Env& env, const InstanceRef& container, const Placed& at) {
    if (const World::Holder& known = world(env).holders[container->id]; known.measured)
        return known.area;
    double width = at.uw, height = at.uh;
    if (container->isA("ScrollingFrame")) {
        Scroll s = scrollOf(env, container, at.uw, at.uh, at.k);
        width = s.areaW;
        height = s.areaH;
    }
    Area area = contentArea(*container, width, height);
    if (at.innerW >= 0) {
        area.w = at.innerW;
        area.x += at.innerX;
    }
    if (at.innerH >= 0) {
        area.h = at.innerH;
        area.y += at.innerY;
    }
    World::Holder& known = world(env).holders[container->id];
    known.measured = true;
    return known.area = area;
}

Placed placeChild(Env& env, const InstanceRef& container, const Placed& at, const InstanceRef& child) {
    Placed out;
    if (!container) {
        Slot slot = freeSlot(env, child, {}, 0);
        double x = 0, y = 0;
        if (const auto kept = world(env).stayed.find(child->id); kept != world(env).stayed.end()) {
            x = kept->second.position.x.offset - kept->second.anchor.x * slot.box.w;
            y = kept->second.position.y.offset - kept->second.anchor.y * slot.box.h;
        }
        InstanceRef layer = child->parent.lock();
        for (int depth = 0; layer && depth < kMaxDepth && !layer->isA("LayerCollector"); ++depth)
            layer = layer->parent.lock();
        if (layer && layer->isA("LayerCollector"))
            out.inset = placeLayer(env, layer).inset;
        out.box = {finite(x), finite(y - out.inset), finite(slot.box.w), finite(slot.box.h)};
        out.uw = finite(slot.box.w / slot.scale);
        out.uh = finite(slot.box.h / slot.scale);
        out.innerW = slot.innerW, out.innerH = slot.innerH, out.innerX = slot.innerX, out.innerY = slot.innerY;
        out.k = slot.scale;
        out.own = out.rotation = finite(numberOf(*child, "Rotation"));
        return out;
    }
    double originX = 0, originY = 0;
    if (container->isA("ScrollingFrame")) {
        Scroll s = scrollOf(env, container, at.uw, at.uh, at.k);
        originX = s.left - s.x;
        originY = -s.y;
        const std::string_view border = itemOf(*container, "BorderMode");
        const double inside = border == "Inset" ? 1 : border == "Middle" ? 0.5 : 0;
        const double by = inside * std::clamp(finite(numberOf(*container, "BorderSizePixel")), 0.0, kHuge);
        originX += by;
        originY += by;
    }
    Slot slot;
    bool placed = false;
    InstanceRef table;
    if (isTableRow(world(env), *container, table)) {
        if (const Arrangement* a = arrangement(env, table)) {
            if (auto row = a->cells.find(container->id); row != a->cells.end())
                for (const Slot& cell : row->second)
                    if (cell.child == child->id) {
                        slot = cell;
                        placed = true;
                        break;
                    }
        }
    }
    if (!placed) {
        const InstanceRef folder = child->parent.lock();
        if (const Arrangement* a = arrangement(env, folder && folder != container && layoutOf(*folder) ? folder : container))
            if (const Slot* s = a->find(child->id)) {
                slot = *s;
                placed = true;
            }
    }
    if (!placed)
        slot = freeSlot(env, child, areaOf(env, container, at), 0);
    std::unordered_map<uint64_t, Vector2>& spots = world(env).spots;
    if (slot.stale) {
        auto was = spots.find(child->id);
        const Vector2 spot = was == spots.end() ? Vector2{} : was->second;
        const Area area = was == spots.end() ? areaOf(env, container, at) : Area{};
        slot.box.x = area.x + spot.x;
        slot.box.y = area.y + spot.y;
    } else {
        spots[child->id] = {float(slot.box.x), float(slot.box.y)};
    }
    auto corner = [](double from, double by, double size, float inset) {
        const float half = float(size) * 0.5f, centre = float(from + inset) + float(by) + half;
        return finite(double(centre - half) - inset);
    };
    out.inset = at.inset;
    const double w = finite(at.k * slot.box.w), h = finite(at.k * slot.box.h);
    out.box = {corner(at.box.x, at.k * (originX + slot.box.x), w, 0),
        corner(at.box.y, at.k * (originY + slot.box.y), h, at.inset), w, h};
    out.uw = finite(slot.box.w / slot.scale);
    out.uh = finite(slot.box.h / slot.scale);
    out.innerW = slot.innerW, out.innerH = slot.innerH, out.innerX = slot.innerX, out.innerY = slot.innerY;
    out.k = std::clamp(at.k * slot.scale, 1e-9, 1e9);
    out.own = finite(numberOf(*child, "Rotation"));
    out.rotation = at.rotation + out.own;
    out.turned = at.turned || at.own != 0;
    if (container->isA("GuiObject") && boolOf(*container, "ClipsDescendants"))
        out.clip = container;
    else
        out.clip = at.clip;
    out.rendered = at.rendered;
    return out;
}

// by LeakD
void forget(World& w, uint64_t id) {
    w.placed.erase(id);
    w.arranged.erase(id);
    w.measured.erase(id);
    w.scrolls.erase(id);
    w.holders.erase(id);
}

class Reach {
public:
    InstanceRef of(InstanceRef object, bool inside) {
        InstanceRef container = inside ? object : InstanceRef();
        for (int depth = 0; depth <= kMaxDepth; ++depth) {
            if (!container) {
                if (object->isA("LayerCollector"))
                    return object;
                container = containerOf(*object);
                if (!container)
                    return object;
                inside = false;
            }
            const Goes goes = goesBy(*container);
            if (!goes.further)
                return goes.beside ? container : inside ? InstanceRef() : object;
            object = std::exchange(container, InstanceRef());
        }
        return object;
    }

private:
    struct Goes {
        bool beside, further;
    };
    std::unordered_map<uint64_t, Goes> known_;

    Goes goesBy(const Instance& container) {
        auto [it, fresh] = known_.try_emplace(container.id);
        if (fresh) {
            const std::string_view size = itemOf(container, "AutomaticSize"), canvas = itemOf(container, "AutomaticCanvasSize");
            InstanceRef table;
            it->second = {layoutOf(container) || (!canvas.empty() && canvas != "None"),
                (!size.empty() && size != "None") || isTableRow(container, table)};
        }
        return it->second;
    }
};

// Discord: prostone_hel - leakd.fr
void forgetTouched(World& w) {
    Reach reach;
    std::unordered_set<uint64_t> done;
    std::vector<const Instance*> stack;
    for (const World::Touched& touched : w.touched) {
        forget(w, touched.id);
        const InstanceRef object = touched.object.lock();
        const InstanceRef top = object ? reach.of(object, touched.inside) : nullptr;
        if (!top || done.contains(top->id))
            continue;
        w.stirred.push_back(top);
        stack.push_back(top.get());
        while (!stack.empty()) {
            const Instance* at = stack.back();
            stack.pop_back();
            if (!done.insert(at->id).second)
                continue;
            forget(w, at->id);
            for (const InstanceRef& child : at->children)
                stack.push_back(child.get());
        }
    }
    w.touched.clear();
}

void refresh(Env& env, World& w) {
    if (w.cached == w.generation)
        return;
    const Vector2 view = viewportSize(env);
    if (view.x != w.view.x || view.y != w.view.y || w.built != built() || w.placed.size() > w.purge)
        w.all = true;
    w.view = view;
    w.built = built();
    for (const std::weak_ptr<Instance>& weak : w.layers)
        if (const InstanceRef layer = weak.lock(); layer && !w.all)
            touch(w, layer);
    if (w.touched.size() > 64 && w.touched.size() * 2 > w.placed.size())
        w.all = true;
    w.drawn.clear();
    if (w.all) {
        w.placed.clear();
        w.arranged.clear();
        w.measured.clear();
        w.scrolls.clear();
        w.holders.clear();
        w.touched.clear();
        w.stirred.clear();
        w.all = false;
        w.allStirred = true;
        w.purge = std::max<size_t>(20'000, w.reported.size() * 2);
    } else {
        forgetTouched(w);
    }
    constexpr size_t kMost = 200'000;
    if (w.ranks.size() > kMost)
        w.ranks.clear();
    if (w.spots.size() > kMost)
        w.spots.clear();
    if (w.stayed.size() > kMost)
        w.stayed.clear();
    if (w.asked.size() > kMost)
        w.asked.clear();
    if (w.tables.size() > kMost)
        w.tables.clear();
    if (w.bars.size() > kMost)
        w.bars.clear();
    if (w.kept.size() > kMost)
        w.kept.clear();
    if (w.texts.size() > kMost)
        w.texts.clear();
    if (w.told.size() > kMost)
        w.told.clear();
    w.cached = w.generation;
}

// by LeakD - leakd.fr
}

World& world(Env& env) {
    if (!env.guiWorld)
        env.guiWorld = std::make_shared<World>();
    return *static_cast<World*>(env.guiWorld.get());
}

namespace {
std::atomic<uint64_t> builds{0};
}
uint64_t built() { return builds.load(std::memory_order_relaxed); }

bool spatial(const Instance& layer) { return layer.isA("BillboardGui") || layer.isA("SurfaceGuiBase"); }

bool isPlaced(const Instance& object) { return object.isA("GuiObject") || object.isA("LayerCollector"); }

void touch(World& w, const InstanceRef& object, bool inside) {
    if (w.all)
        return;
    InstanceRef at = object;
    if (const InstanceRef folder = object ? object->parent.lock() : nullptr; folder && folder->isA("Folder")) {
        bool& bare = w.holders[folder->id].bare;
        if (object->isA("UIBase") || (!bare && layoutOf(*folder))) {
            w.all = true;
            return;
        }
        bare = true;
    }
    if (object && object->isA("UIBase")) {
        at = object->parent.lock();
        inside = false;
        if (!at || !isPlaced(*at))
            return;
    }
    if (!at || !isPlaced(*at)) {
        w.all = true;
        return;
    }
    if (w.touched.empty() || w.touched.back().id != at->id || w.touched.back().inside != inside)
        w.touched.push_back({at->id, at, inside});
}

InstanceRef component(const Instance& object, const char* className) {
    for (const InstanceRef& child : object.children)
        if (child->isA(className))
            return child;
    if (object.styled)
        for (const auto& [_, part] : object.styled->parts)
            if (part->isA(className))
                return part;
    return nullptr;
}

// leakd.fr
InstanceRef layoutOf(const Instance& container) { return component(container, "UIGridStyleLayout"); }

InstanceRef containerOf(const Instance& object) {
    InstanceRef p = object.parent.lock();
    for (int depth = 0; p && depth < 64; ++depth) {
        if (p->isA("GuiObject") || p->isA("LayerCollector"))
            return p;
        if (!p->isA("Folder"))
            return nullptr;
        p = p->parent.lock();
    }
    return nullptr;
}

void takenOut(World& w, const Instance& object) {
    w.stayed[object.id] = {udim2Of(object, "Position"), anchorOf(object)};
}

std::vector<InstanceRef> guiChildren(const Instance& container) {
    std::vector<InstanceRef> out;
    std::vector<std::pair<const Instance*, size_t>> stack{{&container, 0}};
    while (!stack.empty()) {
        auto& [node, next] = stack.back();
        if (next >= node->children.size()) {
            stack.pop_back();
            continue;
        }
        const InstanceRef& child = node->children[next++];
        if (child->isA("GuiObject"))
            out.push_back(child);
        else if (child->isA("Folder") && stack.size() < 16)
            stack.emplace_back(child.get(), 0);
    }
    return out;
}

std::vector<InstanceRef> sortedItems(Env& env, const Instance& layout, const Instance& container, bool hidden) {
    std::unordered_map<uint64_t, Rank>& ranks = world(env).ranks;
    std::vector<std::pair<size_t, InstanceRef>> kept;
    for (const InstanceRef& child : container.children)
        if (child->isA("GuiObject")) {
            auto was = ranks.find(child->id);
            const bool known = was != ranks.end() && was->second.layout == layout.id && was->second.container == container.id;
            kept.emplace_back(known ? was->second.at : (size_t(1) << 40) + kept.size(), child);
        }
    std::stable_sort(kept.begin(), kept.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<InstanceRef> items;
    if (itemOf(layout, "SortOrder") == "Custom") {
        for (auto& [_, item] : kept)
            items.push_back(std::move(item));
    } else if (itemOf(layout, "SortOrder") == "LayoutOrder") {
        std::vector<std::pair<double, size_t>> keys;
        for (size_t i = 0; i < kept.size(); ++i)
            keys.emplace_back(numberOf(*kept[i].second, "LayoutOrder"), i);
        std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [_, i] : keys)
            items.push_back(kept[i].second);
    } else {
        std::stable_sort(kept.begin(), kept.end(), [](const auto& a, const auto& b) { return a.second->name < b.second->name; });
        for (auto& [_, item] : kept)
            items.push_back(std::move(item));
    }
    for (size_t i = 0; i < items.size(); ++i)
        ranks[items[i]->id] = {layout.id, container.id, uint32_t(i)};
    if (!hidden)
        std::erase_if(items, [](const InstanceRef& item) { return !boolOf(*item, "Visible"); });
    return items;
}

// by Prostone
Scroll scrollOf(Env& env, const InstanceRef& frame, double width, double height, double k, int depth) {
    World& w = world(env);
    refresh(env, w);
    if (auto it = w.scrolls.find(frame->id); it != w.scrolls.end())
        return it->second;
    Scroll s;
    Area outer;
    if (InstanceRef container = containerOf(*frame))
        if (auto at = w.placed.find(container->id); at != w.placed.end())
            outer = areaOf(env, container, at->second);
    const double thickness = std::clamp(finite(numberOf(*frame, "ScrollBarThickness")), 0.0, kHuge) +
                             std::clamp(finite(numberOf(*frame, "BorderSizePixel")), 0.0, kHuge);
    UDim2 canvas = udim2Of(*frame, "CanvasSize");
    double cw = finite(canvas.x.scale * outer.w + canvas.x.offset), ch = finite(canvas.y.scale * outer.h + canvas.y.offset);
    std::string_view automatic = itemOf(*frame, "AutomaticCanvasSize"), direction = itemOf(*frame, "ScrollingDirection");
    std::string_view insetV = itemOf(*frame, "VerticalScrollBarInset"), insetH = itemOf(*frame, "HorizontalScrollBarInset");
    bool autoX = automatic == "X" || automatic == "XY", autoY = automatic == "Y" || automatic == "XY";
    auto takes = [](std::string_view inset, bool shown) { return inset == "Always" || (inset == "ScrollBar" && shown); };
    auto kind = [](std::string_view inset) { return inset == "Always" ? 2.0 : inset == "ScrollBar" ? 1.0 : 0.0; };

    ScrollState& state = w.bars[frame->id];
    std::vector<double> inputs{width, height, cw, ch, thickness, kind(insetV), kind(insetH), double(autoX), double(autoY)};
    if (state.inputs != inputs) {
        state.direction = direction;
        state.inputs = std::move(inputs);
    }
    const bool wide = state.direction != "Y", tall = state.direction != "X";
    auto settle = [&](double fullW, double fullH) {
        s.vertical = s.horizontal = false;
        for (int round = 0; round < 2; ++round) {
            s.vertical = tall && fullH > height - (takes(insetH, s.horizontal) ? thickness : 0);
            s.horizontal = wide && fullW > width - (takes(insetV, s.vertical) ? thickness : 0);
        }
        s.areaW = std::max(cw, width - (takes(insetV, s.vertical) ? thickness : 0));
        s.areaH = std::max(ch, height - (takes(insetH, s.horizontal) ? thickness : 0));
    };
    settle(cw, ch);
    double reachW = 0, reachH = 0;
    if ((autoX || autoY) && depth < kMaxNested) {
        Area area = contentArea(*frame, s.areaW, s.areaH);
        Padding pad = paddingOf(*frame, s.areaW, s.areaH);
        Vector2 reach = extents(env, frame, {0, 0, area.w, area.h}, 0, depth + 1);
        reachW = autoX ? finite(reach.x + pad.left + pad.right) : 0;
        reachH = autoY ? finite(reach.y + pad.top + pad.bottom) : 0;
        settle(std::max(cw, reachW), std::max(ch, reachH));
    }
    s.canvasW = std::max(s.areaW, reachW);
    s.canvasH = std::max(s.areaH, reachH);
    s.windowW = std::max(0.0, width - (s.vertical ? thickness : 0));
    s.windowH = std::max(0.0, height - (s.horizontal ? thickness : 0));
    s.farX = s.canvasW > width ? std::max(0.0, s.canvasW - s.windowW) : 0;
    s.farY = s.canvasH > height ? std::max(0.0, s.canvasH - s.windowH) : 0;
    Vector2 position = vector2Of(*frame, "CanvasPosition");
    s.x = std::clamp(finite(position.x / k), 0.0, s.farX);
    s.y = std::clamp(finite(position.y / k), 0.0, s.farY);
    s.left = takes(insetV, s.vertical) && itemOf(*frame, "VerticalScrollBarPosition") == "Left" ? thickness : 0;
    w.scrolls[frame->id] = s;
    return s;
}

// made by Prostone - leakd.fr
double pageIndex(Page& page, double target) {
    if (!page.animating)
        return target;
    const double t = page.duration > 0 ? page.elapsed / page.duration : 1;
    if (t >= 1) {
        page.animating = false;
        return target;
    }
    return page.from + (target - page.from) * easeAlpha(std::max(0.0, t), page.style, page.direction);
}

bool drawBoard(Env& env, const InstanceRef& gui) {
    const InstanceRef part = adorned(*gui);
    if (!boolOf(*gui, "Enabled") || !onScreen(*gui) || !part || !(part->isA("BasePart") || part->isA("Attachment")))
        return false;
    const Vector2 size = billboardSize(env, *gui);
    Vector2& kept = world(env).kept[gui->id];
    const bool changed = kept.x != size.x || kept.y != size.y;
    kept = size;
    return changed;
}

void settle(Env& env) { refresh(env, world(env)); }

Placed place(Env& env, const InstanceRef& object) {
    World& w = world(env);
    refresh(env, w);
    if (auto it = w.placed.find(object->id); it != w.placed.end())
        return it->second;
    std::vector<InstanceRef> chain{object};
    InstanceRef at = object;
    while (!at->isA("LayerCollector") && !w.placed.count(at->id)) {
        at = containerOf(*at);
        if (!at)
            break;
        if (chain.size() > kMaxDepth) {
            w.placed[object->id] = {};
            return {};
        }
        chain.push_back(at);
    }
    size_t i = chain.size() - 1;
    Placed current;
    if (auto it = w.placed.find(chain[i]->id); it != w.placed.end())
        current = it->second;
    else
        current = w.placed[chain[i]->id] =
            chain[i]->isA("LayerCollector") ? placeLayer(env, chain[i]) : placeChild(env, nullptr, {}, chain[i]);
    while (i-- > 0) {
        if (auto it = w.placed.find(chain[i]->id); it != w.placed.end()) {
            current = it->second;
            continue;
        }
        current = placeChild(env, chain[i + 1], current, chain[i]);
        w.placed[chain[i]->id] = current;
    }
    return current;
}

// LeakD Env Logger
const Arrangement* arrangement(Env& env, const InstanceRef& container) {
    World& w = world(env);
    refresh(env, w);
    if (auto it = w.arranged.find(container->id); it != w.arranged.end())
        return &it->second;
    bool& bare = w.holders[container->id].bare;
    if (bare)
        return nullptr;
    InstanceRef layout = layoutOf(*container);
    if (!layout) {
        bare = true;
        return nullptr;
    }
    const InstanceRef frame = isPlaced(*container) ? container : containerOf(*container);
    if (!frame)
        return nullptr;
    Placed at = place(env, frame);
    Arrangement a = arrangeLayout(env, layout, container, areaOf(env, frame, at), 0);
    return &(w.arranged[container->id] = std::move(a));
}

Rect topbarInset(Env& env) {
    return {{float(kTopBarButtons), 0}, {viewportSize(env).x, float(kTopBar)}};
}

Vector2 roomOf(Env& env, const InstanceRef& object) {
    Area area = areaOf(env, object, place(env, object));
    return {float(area.w), float(area.h)};
}

}

void guiBuilt(const Instance& object) {
    if (std::string_view(object.cls->name) == "Humanoid")
        humanoidsMoved();
    if (!object.isA("GuiBase2d") && !object.isA("UIBase"))
        return;
    InstanceRef top = object.parent.lock();
    while (InstanceRef above = top ? top->parent.lock() : nullptr)
        top = std::move(above);
    if (top && top->isA("DataModel"))
        ++gui::builds;
}

GuiRect guiRect(Env& env, const InstanceRef& object) {
    GuiRect out;
    gui::Placed p = gui::place(env, object);
    double cx = p.box.x + p.box.w / 2, cy = p.box.y + p.box.h / 2;
    InstanceRef at = object;
    for (int depth = 0; p.turned && depth < gui::kMaxDepth; ++depth) {
        at = gui::containerOf(*at);
        if (!at || at->isA("LayerCollector"))
            break;
        gui::Placed a = gui::place(env, at);
        const double degrees = gui::numberOf(*at, "Rotation");
        if (degrees == 0 || !std::isfinite(degrees))
            continue;
        double r = degrees * gui::kPi / 180, c = std::cos(r), s = std::sin(r);
        double ox = a.box.x + a.box.w / 2, oy = a.box.y + a.box.h / 2;
        double dx = cx - ox, dy = cy - oy;
        cx = ox + dx * c - dy * s;
        cy = oy + dx * s + dy * c;
    }
    out.x = cx - p.box.w / 2;
    out.y = cy - p.box.h / 2;
    out.width = p.box.w;
    out.height = p.box.h;
    out.rotation = p.rotation;
    out.rendered = p.rendered;
    return out;
}

// by LeakD
Vector2 guiUnscaledSize(Env& env, const InstanceRef& object) {
    gui::Placed p = gui::place(env, object);
    return {float(p.uw), float(p.uh)};
}

static std::atomic<uint64_t> gScreensMoved{1};
void guiScreensMoved() { gScreensMoved.fetch_add(1, std::memory_order_relaxed); }

std::vector<InstanceRef> guiScreens(Env& env) {
    std::vector<InstanceRef> out;
    InstanceRef player = localPlayer(env);
    InstanceRef hosts[] = {player ? player->findFirstChildOfClass("PlayerGui") : nullptr,
        env.game ? env.game->findFirstChildOfClass("CoreGui") : nullptr};
    gui::World::Screens& known = gui::world(env).screens;
    const uint64_t moves = gScreensMoved.load(std::memory_order_relaxed);
    const bool same = known.at == moves && known.host[0] == (hosts[0] ? hosts[0]->id : 0) && known.host[1] == (hosts[1] ? hosts[1]->id : 0);
    known.at = moves;
    for (int i = 0; i < 2 && !same; ++i) {
        const InstanceRef& host = hosts[i];
        known.host[i] = host ? host->id : 0;
        known.all[i].clear();
        if (!host)
            continue;
        std::vector<const InstanceRef*> left;
        const auto push = [&left](const std::vector<InstanceRef>& children) {
            for (auto it = children.rbegin(); it != children.rend(); ++it)
                left.push_back(&*it);
        };
        const api::Class* last = nullptr;
        bool collects = false;
        for (push(host->children); !left.empty();) {
            const InstanceRef& d = *left.back();
            left.pop_back();
            push(d->children);
            if (d->cls != last) {
                last = d->cls;
                collects = d->isA("LayerCollector");
            }
            if (collects)
                known.all[i].push_back(d);
        }
    }
    for (const auto& all : known.all) {
        std::vector<std::pair<double, InstanceRef>> layers;
        for (const std::weak_ptr<Instance>& weak : all) {
            if (const InstanceRef d = weak.lock()) {
                Variant enabled = getProperty(*d, "Enabled");
                const bool* on = std::get_if<bool>(&enabled);
                if (!on || *on) {
                    Variant order = getProperty(*d, "DisplayOrder");
                    const double* n = std::get_if<double>(&order);
                    layers.emplace_back(gui::spatial(*d) ? -HUGE_VAL : n ? *n : 0, d);
                }
            }
        }
        std::stable_sort(layers.begin(), layers.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto& [_, layer] : layers)
            out.push_back(layer);
    }
    return out;
}

// Discord: prostone_hel - leakd.fr
namespace {

bool visibleFlag(const Instance& i) { return !i.isA("GuiObject") || gui::boolOf(i, "Visible"); }

std::vector<InstanceRef> drawOrder(const InstanceRef& screen) {
    Variant behaviour = getProperty(*screen, "ZIndexBehavior");
    const EnumValue* e = std::get_if<EnumValue>(&behaviour);
    bool global = e && e->item && std::string_view(e->item->name) == "Global";
    std::vector<InstanceRef> out;
    auto zIndex = [](const InstanceRef& i) { return gui::numberOf(*i, "ZIndex"); };
    std::vector<InstanceRef> stack;
    auto push = [&](const InstanceRef& parent) {
        std::vector<std::pair<double, InstanceRef>> children;
        for (InstanceRef& child : gui::guiChildren(*parent))
            if (visibleFlag(*child))
                children.emplace_back(global ? 0.0 : zIndex(child), child);
        std::stable_sort(children.begin(), children.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            stack.push_back(std::move(it->second));
    };
    push(screen);
    while (!stack.empty() && out.size() < 100'000) {
        InstanceRef node = std::move(stack.back());
        stack.pop_back();
        out.push_back(node);
        push(node);
    }
    if (global) {
        std::vector<std::pair<double, InstanceRef>> keyed;
        for (InstanceRef& node : out)
            keyed.emplace_back(zIndex(node), node);
        std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < keyed.size(); ++i)
            out[i] = std::move(keyed[i].second);
    }
    return out;
}

bool inside(const GuiRect& r, double x, double y) {
    double px = x, py = y;
    if (r.rotation != 0) {
        double cx = r.x + r.width / 2, cy = r.y + r.height / 2;
        double a = -r.rotation * gui::kPi / 180, c = std::cos(a), s = std::sin(a);
        px = cx + (x - cx) * c - (y - cy) * s;
        py = cy + (x - cx) * s + (y - cy) * c;
    }
    return px >= r.x && px < r.x + r.width && py >= r.y && py < r.y + r.height;
}

// by LeakD - leakd.fr
bool clipped(Env& env, const InstanceRef& object, double x, double y) {
    InstanceRef at = gui::place(env, object).clip.lock();
    for (int depth = 0; at && depth < gui::kMaxDepth; ++depth) {
        if (!inside(guiRect(env, at), x, y))
            return true;
        at = gui::place(env, at).clip.lock();
    }
    return false;
}

float axisOf(const Vector3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

bool hidden(Env& env, const Vector3& eye, const Vector3& along, const InstanceRef& own) {
    std::vector<InstanceRef> ignored;
    if (own)
        ignored.push_back(own);
    return bool(firstSeen(env, eye, along, ignored).part);
}

std::optional<Vector2> onSurface(Env& env, const InstanceRef& layer, const Instance& part, const InstanceRef& own, double x, double y) {
    static constexpr struct {
        std::string_view name;
        int out, across, down;
        float way, left, top;
    } kFaces[] = {{"Front", 2, 0, 1, -1, 1, 1}, {"Back", 2, 0, 1, 1, -1, 1}, {"Right", 0, 2, 1, 1, 1, 1}, {"Left", 0, 2, 1, -1, -1, 1},
        {"Top", 1, 2, 0, 1, 1, -1}, {"Bottom", 1, 2, 0, -1, 1, 1}};
    const std::string_view name = gui::itemOf(*layer, "Face");
    const auto* face = std::find_if(std::begin(kFaces), std::end(kFaces), [&](const auto& f) { return f.name == name; });
    if (face == std::end(kFaces))
        return std::nullopt;
    const Ray ray = windowRay(env, float(x), float(y));
    const CFrame at = partCFrame(part);
    const Vector3 half = dt::math::scale(partSize(part), 0.5f), from = dt::math::pointToObjectSpace(at, ray.origin),
                  way = dt::math::apply(dt::math::transpose(at.r), ray.direction);
    const float toward = axisOf(way, face->out);
    const float far = (face->way * axisOf(half, face->out) - axisOf(from, face->out)) / toward;
    const double most = gui::numberOf(*layer, "MaxDistance");
    if (!(toward * face->way < 0) || !(far > 0) || !std::isfinite(far) || (most > 0 && far > most))
        return std::nullopt;
    const Vector3 met = dt::math::add(from, dt::math::scale(way, far));
    const float across = 0.5f - face->left * axisOf(met, face->across) / (2 * axisOf(half, face->across)),
                down = 0.5f - face->top * axisOf(met, face->down) / (2 * axisOf(half, face->down));
    if (!(across >= 0 && across < 1 && down >= 0 && down < 1))
        return std::nullopt;
    if (!gui::boolOf(*layer, "AlwaysOnTop") && hidden(env, ray.origin, dt::math::scale(ray.direction, far), own))
        return std::nullopt;
    const GuiRect canvas = guiRect(env, layer);
    return Vector2{float(across * canvas.width), float(down * canvas.height)};
}

// leakd.fr
std::optional<Vector2> onBillboard(Env& env, const InstanceRef& layer, const Instance& part, const InstanceRef& own, double x, double y) {
    const InstanceRef world = getService(env, "Workspace"), camera = world ? link(*world, "CurrentCamera") : nullptr;
    if (!camera || (link(*layer, "PlayerToHideFrom") && link(*layer, "PlayerToHideFrom") == localPlayer(env)))
        return std::nullopt;
    const CFrame eye = cframeOf(*camera, "CFrame");
    const bool solid = part.isA("BasePart");
    const CFrame at = solid ? partCFrame(part) : worldPivot(own);
    const Vector3 half = solid ? dt::math::scale(partSize(part), 0.5f) : Vector3{};
    auto extents = [&](const dt::math::Mat& axes) {
        Vector3 out;
        for (int i = 0; i < 3; ++i) {
            const Vector3 axis = dt::math::column(axes, i);
            float reach = 0;
            for (int k = 0; k < 3; ++k)
                reach += std::fabs(dt::math::dot(axis, dt::math::column(at.r, k))) * axisOf(half, k);
            (i == 0 ? out.x : i == 1 ? out.y : out.z) = reach;
        }
        return out;
    };
    auto times = [](const Vector3& a, const Vector3& b) { return Vector3{a.x * b.x, a.y * b.y, a.z * b.z}; };
    const Vector3 seen = dt::math::add(vectorOf(*layer, "StudsOffset"), times(vectorOf(*layer, "ExtentsOffset"), extents(eye.r)));
    const Vector3 beside = dt::math::add(vectorOf(*layer, "StudsOffsetWorldSpace"), times(vectorOf(*layer, "ExtentsOffsetWorldSpace"), extents(CFrame{}.r)));
    const Vector3 centre = dt::math::add(at.position, dt::math::add(dt::math::apply(eye.r, seen), beside));
    const Vector3 spot = inWindow(env, centre), along = dt::math::sub(centre, eye.position);
    if (!(spot.z > 0) || dt::math::magnitude(along) > gui::numberOf(*layer, "MaxDistance"))
        return std::nullopt;
    if (!gui::boolOf(*layer, "AlwaysOnTop") && hidden(env, eye.position, along, nullptr))
        return std::nullopt;
    const GuiRect box = guiRect(env, layer);
    const Vector2 shift = gui::vector2Of(*layer, "SizeOffset");
    return Vector2{float(x - spot.x + box.width * (0.5 - shift.x)), float(y - spot.y + box.height * (0.5 + shift.y))};
}

}

std::vector<InstanceRef> guiObjectsAt(Env& env, const InstanceRef& screen, double x, double y, double radius) {
    gui::World& w = gui::world(env);
    gui::refresh(env, w);
    if (gui::spatial(*screen)) {
        const InstanceRef part = gui::adorned(*screen);
        const bool surface = screen->isA("SurfaceGuiBase");
        if (!part || !(part->isA("BasePart") || (!surface && part->isA("Attachment"))))
            return {};
        const double down = y + gui::kTopBar;
        const std::optional<Vector2> at = surface ? onSurface(env, screen, *part, part, x, down) : onBillboard(env, screen, *part, part, x, down);
        if (!at)
            return {};
        x = at->x;
        y = at->y;
    }
    return guiObjectsOn(env, screen, x, y, radius);
}

// by Prostone
std::optional<Rect> billboardBounds(Env& env, const InstanceRef& layer) {
    const InstanceRef part = gui::adorned(*layer);
    if (!part || !(part->isA("BasePart") || part->isA("Attachment")))
        return std::nullopt;
    const std::optional<Vector2> corner = onBillboard(env, layer, *part, part, 0, 0);
    if (!corner)
        return std::nullopt;
    const GuiRect box = guiRect(env, layer);
    return Rect{{-corner->x, -corner->y}, {float(box.width - corner->x), float(box.height - corner->y)}};
}

std::vector<InstanceRef> guiObjectsOn(Env& env, const InstanceRef& screen, double x, double y, double radius) {
    gui::World& w = gui::world(env);
    gui::refresh(env, w);
    auto [entry, fresh] = w.drawn.try_emplace(screen->id);
    if (fresh) {
        std::vector<InstanceRef> order = drawOrder(screen);
        entry->second.assign(order.begin(), order.end());
    }
    std::vector<InstanceRef> out;
    for (auto at = entry->second.rbegin(); at != entry->second.rend(); ++at) {
        InstanceRef object = at->lock();
        if (!object)
            continue;
        GuiRect r = guiRect(env, object);
        if (!r.rendered)
            continue;
        double px = x, py = y;
        if (radius > 0) {
            px = std::clamp(x, r.x, r.x + std::max(0.0, r.width - 0.5));
            py = std::clamp(y, r.y, r.y + std::max(0.0, r.height - 0.5));
            if (std::hypot(px - x, py - y) > radius)
                continue;
        }
        if (inside(r, px, py) && !clipped(env, object, px, py))
            out.push_back(object);
    }
    return out;
}

bool guiShown(Env& env, const InstanceRef& object) {
    InstanceRef at = object;
    for (int depth = 0; at && depth < gui::kMaxDepth; ++depth) {
        if (at->isA("LayerCollector")) {
            Variant v = getProperty(*at, "Enabled");
            const bool* on = std::get_if<bool>(&v);
            return (!on || *on) && gui::place(env, at).rendered;
        }
        if (at->isA("GuiObject") && !visibleFlag(*at))
            return false;
        at = gui::containerOf(*at);
    }
    return false;
}

// made by Prostone - leakd.fr
}
