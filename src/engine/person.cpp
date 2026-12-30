// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/person.h"

#include "api/api_db.h"
#include "core/hash_set.h"
#include "core/log.h"
#include "core/deeds.h"
#include "core/outcome.h"
#include "core/repeats.h"
#include "core/text.h"
#include "datatypes/datatypes.h"
#include "engine/effort.h"
#include "engine/env.h"
#include "engine/instance.h"
#include "engine/scheduler.h"
#include "engine/services/common.h"
#include "engine/services/gui.h"
#include "engine/services/gui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace rbx {

Hands gHands;
void (*gDrawn)(lua_State*, std::vector<Drawn>&) = nullptr;

namespace person {

void (*heard)(lua_State*, const log::Event&) = nullptr;

namespace {

namespace gui = services::gui;
namespace repeats = log::repeats;
using repeats::counts;
using repeats::uiClass;
using services::flag;
using services::GuiRect;

constexpr double kQuiet = 5;
constexpr double kFrame = 1.0 / 60.0, kTopBar = 58.0;
constexpr size_t kUses = 240;
constexpr double kSpan = 45.0;
constexpr double kLater = 10;
constexpr int kAlike = 6;
constexpr int kAgain = 2, kAgainAtMost = 24;
constexpr int kNumbered = 20;
constexpr int kMute = 3;
constexpr size_t kOptions = 5;
constexpr size_t kDid = 6, kShort = 120;
constexpr size_t kHeard = 60;
constexpr double kCost = 3.0, kShare = 0.3;
constexpr int kIdle = 3;
constexpr double kDear = 0.1e-3, kVeryDear = 0.25e-3;
constexpr size_t kObjects = 6000;
constexpr size_t kLines = 400;

// made by Prostone - leakd.fr
struct Point {
    double x = 0, y = 0;
};
struct Box {
    double x = 0, y = 0, x2 = 0, y2 = 0;
    double w() const { return x2 - x; }
    double h() const { return y2 - y; }
    bool empty() const { return w() < 2 || h() < 2; }
    Box cut(const Box& o) const { return {std::max(x, o.x), std::max(y, o.y), std::min(x2, o.x2), std::min(y2, o.y2)}; }
};
Box boxOf(const GuiRect& r) { return {r.x, r.y, r.x + r.width, r.y + r.height}; }

std::string plain(std::string_view text, bool rich) {
    std::string out;
    for (size_t i = 0; i < text.size() && out.size() < 400; ++i) {
        const char c = text[i];
        if (rich && c == '<')
            if (const size_t end = text.find('>', i); end != std::string_view::npos && end - i < 200) {
                i = end;
                continue;
            }
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (!out.empty() && out.back() != ' ')
                out += ' ';
        } else {
            out += c;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

bool words(std::string_view s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) { return ((c | 32) >= 'a' && (c | 32) <= 'z') || c >= 0x80; });
}

std::optional<double> numberIn(std::string_view s) {
    for (size_t i = 0; i < s.size(); ++i)
        if (repeats::digit(s[i])) {
            const size_t from = i && s[i - 1] == '-' ? i - 1 : i;
            return std::strtod(std::string(s.substr(from, 40)).c_str(), nullptr);
        }
    return std::nullopt;
}

// LeakD Env Logger
std::string keyIn(std::string_view s) {
    std::string name;
    for (char c : s)
        if (c != '[' && c != ']' && c != ' ')
            name += c;
    static const api::Enum* const keys = api::findEnum("KeyCode");
    if (name.size() > 1 && name.size() < 20 && !keys->byName(name))
        for (const api::EnumItem& item : keys->all())
            if (std::string_view(item.name).size() == name.size() &&
                std::equal(name.begin(), name.end(), std::string_view(item.name).begin(), [](char a, char b) { return (a | 32) == (b | 32); })) {
                name = item.name;
                break;
            }
    if (!name.empty() && name.size() < 20 && name != "None" && name != "Unknown" && keys->byName(name))
        return name;
    const size_t colon = s.rfind(": ");
    return colon == std::string_view::npos ? std::string() : keyIn(s.substr(colon + 2));
}

bool asksKey(std::string_view s) {
    std::string low;
    for (char c : s)
        if (c != ' ' && c != '[' && c != ']')
            low += c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    const auto has = [&](std::string_view word) { return low.find(word) != std::string::npos; };
    return low == ".." || low == "..." || low == "\xe2\x80\xa6" || (has("press") && has("key")) || has("anykey") || has("waitingfor") || low.starts_with("listening");
}

std::string inQuotes(std::string_view s) { return log::captureString(s.data(), std::min<size_t>(s.size(), 200)).text; }

std::string joined(const std::vector<std::string>& parts, const char* between) {
    std::string out;
    for (const std::string& part : parts)
        out += (out.empty() ? "" : between) + part;
    return out;
}

std::string brief(const log::Event& e) {
    if (e.receiver.text.starts_with("Drawing_"))
        return "draws on the screen";
    log::Event one = e;
    one.synthetic = one.supposed = false;
    one.scope = 0;
    one.callbackId = 0;
    if (e.kind == log::Kind::Http) {
        one.results.clear();
        one.target.clear();
        one.receiver = {};
        one.args.resize(std::min<size_t>(one.args.size(), 1));
    }
    std::string line(repeats::content(log::formatLine(one)));
    const auto after = [&](std::string_view head, const char* say) {
        if (!line.starts_with(head))
            return false;
        line = say + line.substr(head.size());
        return true;
    };
    after("PRINT ", "print ") || after("WARN ", "warn ") || after("ERROR ", "error ") || after("SET ", "") || after("CALL ", "") || after("HTTP ", "") ||
        after("HOOK ", "") || after("HINT ", "") || after("LOAD ", "") || after("CONNECT ", "");
    if (e.kind == log::Kind::Call || e.kind == log::Kind::Load || e.kind == log::Kind::Connect || e.kind == log::Kind::Hook)
        if (const size_t arrow = line.rfind(" -> "); arrow != std::string::npos)
            line.resize(arrow);
    for (char& c : line)
        if (c == '\n' || c == '\r')
            c = ' ';
    if (line.size() > kShort)
        line = std::string(text::prefix(line, kShort)) + "...";
    return line;
}

// by LeakD
struct Use {
    std::string how;
    std::vector<std::string> did;
    size_t more = 0;
    std::unordered_set<uint64_t> known;
    bool same(const Use& o) const { return did == o.did && more == o.more; }
};

struct Control {
    std::weak_ptr<Instance> object;
    uint64_t id = 0;
    std::string cls, kind = "button";
    std::string label, value, note, range;
    std::vector<std::string> options;
    size_t allOptions = 0;
    std::vector<Use> uses;
    uint64_t opens = 0;
    uint64_t named = 0;
    std::vector<uint64_t> states;
    std::vector<uint64_t> claims;
    std::vector<uint32_t> handlers;
    bool used = false, option = false;
    bool returned = false;
    bool alike = false;
    bool again = false;
    bool replaced = false;
    bool news = false;
    int tries = 0;
};

bool told(const Control& c) {
    return std::any_of(c.uses.begin(), c.uses.end(), [](const Use& u) { return !u.did.empty(); });
}

struct Seen {
    uint64_t parent = 0;
    const api::Class* cls = nullptr;
    std::string name, text, hint, colour;
    std::vector<std::string> said;
    GuiRect r;
    double x = 0, y = 0;
    Box part;
    bool drawn = false, layer = false, shown = false, clicks = false, area = false, opaque = false;
    bool read() const { return opaque && (drawn || r.width < 2 || r.height < 2); }
    uint32_t writes = 0;
    int rank = 9;
    uint32_t rankAt = 0;
    int backs = 0;
    std::vector<uint64_t> children;
};

// Discord: prostone_hel - leakd.fr
uint64_t formOf(std::string_view text) {
    std::string bare;
    for (size_t i = 0; i < text.size(); ++i) {
        bare += text[i];
        if (text[i] == '"')
            for (++i; i < text.size() && text[i] != '"'; ++i)
                i += text[i] == '\\';
    }
    return repeats::shapeOf(bare).bare;
}

struct Item {
    InstanceRef object;
    Box part;
    bool clicks = false, area = false;
};

bool ends(std::string text);

class Person {
public:
    explicit Person(Env& env) : env_(env), L(env.L), ours_(env.firstScriptInstance) {}

    double use(const Typed& typed);
    double close();
    void show();
    void useDrawn();
    Vector2 aside(const Vector2& view, double& took);
    void keyBegins(const std::string& key);
    void keyEnds();
    bool isLast(const Instance& o) const { return last_.count(o.id) > 0; }
    void hear(lua_State* thread, const log::Event& e);
    void glance(double at);
    HashSet before;
    void typing(const log::Event& e);

private:
    struct Typing {
        std::string last, whole;
        int steps = 0;
    };
    std::unordered_map<uint64_t, Typing> typing_;

    double now() const { return env_.scheduler->time(); }
    bool costly() const { return effort::seconds() - cost_ > std::max(kCost, cost_ * kShare); }
    bool over() {
        if (!stopped_ && (spent_ >= kSpan || uses_ >= kUses || costly()))
            stopped_ = true;
        return stopped_ || env_.expired();
    }
    void frames(int n, int longer = 1) {
        longer = std::max(longer, slow_);
        while (n > 0 && !env_.expired()) {
            const int all = std::min(n, longer);
            n -= all;
            const auto spent = [&] { return now() - env_.scheduler->waited(); };
            const double from = spent(), cost = effort::seconds();
            env_.scheduler->step(all * kFrame);
            spent_ += spent() - from;
            price_ += (effort::seconds() - cost - price_) / 16;
        }
    }
    double price_ = 0;
    int slow_ = 1;
    int resting() const { return slow_ > 1 ? 2 * kIdle : kIdle; }

// by LeakD - leakd.fr
    bool ours(const Instance& o) const { return o.id >= ours_; }
    static bool hears(const Instance& o, std::string_view event) {
        const auto it = o.signals.find(event);
        return it != o.signals.end() &&
               std::any_of(it->second->connections.begin(), it->second->connections.end(), [](const ConnectionRef& c) { return c->connected && c->funcRef; });
    }
    static bool clicksOn(const Instance& o) {
        if (o.isA("TextBox"))
            return flag(o, "TextEditable") || hears(o, "FocusLost");
        if (o.signals.empty())
            return false;
        for (std::string_view event : {"MouseButton1Click", "MouseButton1Down", "MouseButton1Up", "Activated", "InputBegan"})
            if (hears(o, event))
                return true;
        return false;
    }
    static bool takesClicks(const Instance& o) {
        return hears(o, "MouseButton1Click") || hears(o, "Activated") || hears(o, "MouseButton1Down") || hears(o, "MouseButton1Up");
    }
    static bool handle(const Instance& o, bool holds, double height) {
        return !o.isA("TextBox") && !takesClicks(o) && (holds || (height >= 24 && hears(o, "InputChanged")));
    }
    static bool pressed(const Instance& o) {
        return !hears(o, "MouseButton1Click") && !hears(o, "Activated") && !hears(o, "MouseButton1Up");
    }
    static std::string textOf(const Instance& o) {
        if (!o.isA("TextLabel") && !o.isA("TextButton") && !o.isA("TextBox"))
            return {};
        return plain(services::text(o, "Text"), flag(o, "RichText"));
    }
    void scan();
    bool look(const InstanceRef& o, uint64_t parent, const Box& window, int depth, bool layer);
    const Item* item(uint64_t id) const {
        const auto it = at_.find(id);
        return it == at_.end() ? nullptr : &items_[it->second];
    }
    bool inSight(uint64_t id) const {
        const Item* i = item(id);
        return i && !i->part.empty();
    }
    std::optional<Point> reach(const InstanceRef& o) const;
    bool control(const Item& i) const { return i.clicks && !i.area && !i.part.empty(); }

    struct Named {
        std::string text;
        InstanceRef from, scope;
        bool above = false;
    };
    Named nameOf(const InstanceRef& o, const std::unordered_set<uint64_t>& values) const;
    InstanceRef scopeOf(const InstanceRef& o, const Named& named) const;

// leakd.fr
    using Texts = std::map<uint64_t, std::string>;
    static void each(const InstanceRef& top, const std::function<void(const InstanceRef&)>& f, size_t& budget) {
        if (!budget)
            return;
        --budget;
        f(top);
        for (const InstanceRef& child : top->children)
            each(child, f, budget);
    }
    static Texts textsOf(const InstanceRef& top);
    static std::map<uint64_t, std::string> looksOf(const InstanceRef& top);
    static std::string lookOf(const Instance& o);
    struct Watched {
        uint32_t writes = 0;
        uint64_t look = 0;
    };
    std::unordered_map<uint64_t, Watched> watched_;
    size_t watchedChildren_ = 0;
    bool moves(const InstanceRef& top);

    void moveTo(const Point& p) {
        gHands.move(L, p.x, p.y);
        mouse_ = p;
        frames(1);
    }
    void press() {
        gHands.button(L, 1, true);
        frames(1);
    }
    void release() {
        gHands.button(L, 1, false);
        frames(1);
    }
    void tap(const std::string& key) {
        gHands.key(L, key, true);
        frames(3);
        gHands.key(L, key, false);
        frames(1);
    }
    void settle(const InstanceRef& what, double longest = 1.6, bool turns = true);
    bool turned_ = false;
    struct Stood {
        std::unordered_set<uint64_t> objects;
        std::map<uint64_t, std::string> texts;
    };
    std::optional<Stood> stood_;
    std::vector<uint64_t> shown_;
    void remember();
    void notice(Use& use);

// by Prostone
    struct Change {
        std::vector<InstanceRef> fresh;
        std::vector<uint64_t> opened, closed;
        size_t left = 0, were = 0;
        bool turned = false;
        uint64_t from = 0;
    };
    struct Sight {
        std::unordered_map<uint64_t, Box> containers;
        std::unordered_set<uint64_t> controls;
    };
    Sight sight() const;
    Change since(const Sight& before);
    Change atRest(const Sight& before);
    void shownAgain(Control& c, const std::string& key, const InstanceRef& scope, const Sight& before) {
        rest();
        if (const Change now = since(before); now.were < 3 || now.left * 3 > now.were)
            return;
        c.uses.back().did.insert(c.uses.back().did.begin(), "hides the window");
        tap(key);
        settle(scope);
        rest();
    }
    void rest() {
        scan();
        for (int turn = 0; turn < 15 && !env_.expired(); ++turn) {
            const auto was = sight().containers;
            frames(4);
            scan();
            const auto now = sight().containers;
            if (now.size() == was.size() && std::all_of(now.begin(), now.end(), [&](const auto& one) {
                    const auto old = was.find(one.first);
                    return old != was.end() && std::abs(old->second.x - one.second.x) + std::abs(old->second.y - one.second.y) + std::abs(old->second.x2 - one.second.x2) +
                                                       std::abs(old->second.y2 - one.second.y2) < 1; }))
                break;
        }
    }

    Control& of(const InstanceRef& o);
    void begin(Control& c, std::string how, const std::string& what = {});
    void end(Control& c, const InstanceRef& scope);
    void useOne(const InstanceRef& o, int depth);
    void useLeft(const InstanceRef& o, int depth);
    void useRight(Control& c, const InstanceRef& o, const InstanceRef& scope);
    void useBox(Control& c, const InstanceRef& o, const Named& named);
    bool slides(Control& c, const InstanceRef& o, const InstanceRef& scope, const Texts& texts);
    bool list(Control& c, const InstanceRef& o, const InstanceRef& scope, const Texts& texts, const Change& change, int depth);
    bool page(Control& c, const Change& change);
    bool firstTab(const Control& c, uint64_t from);
    std::vector<std::pair<uint64_t, uint64_t>> unclaimed_;
    void comeBack(Control& c, const InstanceRef& o, const Change& change);
    void finish(Control& c, const InstanceRef& o, const Texts& changed);
    void walk(int upTo);
    bool goBack(int upTo);
    bool roll(const InstanceRef& o);
    int rank(const Item& i) const;
    bool corner(const Item& i) const;
    void leave(const InstanceRef& o, bool answer);
    std::unordered_set<uint64_t> last_;
    bool closing_ = false;
    bool sibling(const Control& c) const;

// made by Prostone - leakd.fr
    struct Out;
    void write(Out& out, uint64_t id, int depth);
    void writeControl(Out& out, Control& c, int depth);
    std::vector<uint64_t> reading(const Seen& s) const;
    size_t weigh(uint64_t id, int depth) const;
    size_t controlsIn(uint64_t id, int depth) const;

    Env& env_;
    lua_State* L;
    uint64_t ours_;
    double cost_ = 0;
    double spent_ = 0;
    size_t uses_ = 0;
    bool stopped_ = false;
    Point mouse_;
    const Typed* typed_ = nullptr;

    std::vector<Item> items_;
    std::unordered_map<uint64_t, size_t> at_;
    std::map<uint64_t, Seen> seen_;
    std::vector<uint64_t> tops_;
    std::map<uint64_t, Control> controls_;
    std::vector<uint64_t> order_;
    std::unordered_map<uint64_t, uint64_t> pages_;
    std::unordered_map<uint32_t, uint64_t> handlers_;

    struct Glimpse {
        uint64_t id = 0;
        std::vector<std::string> said;
        double from = 0, to = 0;
        uint32_t writes = 0;
        bool here = true, gone = false;
    };
    std::vector<Glimpse> glimpses_;
    std::unordered_map<uint64_t, size_t> glimpseOf_;
    double nextGlance_ = 0, heardAt_ = 0;
    bool large_ = false;
    void showGone();
    void tidy();

    struct Row {
        uint64_t did = 0;
        int same = 0;
    };
    struct Again {
        uint64_t did = 0;
        int same = 0, times = 0;
        std::string kind;
        bool replaced = false;
    };
    std::unordered_map<uint64_t, Again> again_;
    static std::pair<uint64_t, uint64_t> placeOf(const Instance& o) {
        const auto bare = [](std::string_view text) { return repeats::shapeOf(text).bare; };
        const std::string text = textOf(o);
        uint64_t h = repeats::mix(repeats::hashOf(o.cls->name), repeats::hashOf(text)), n = repeats::mix(repeats::hashOf(o.cls->name), bare(text));
        const Instance* at = &o;
        for (InstanceRef up = o.parent.lock(); up && !at->isA("LayerCollector"); up = up->parent.lock()) {
            size_t before = 0;
            for (const InstanceRef& child : up->children) {
                if (child.get() == at)
                    break;
                before += child->cls == at->cls && child->name == at->name;
            }
            h = repeats::mix(repeats::mix(h, repeats::hashOf(at->name)), before);
            n = repeats::mix(n, bare(at->name));
            at = up.get();
        }
        return {repeats::mix(h, repeats::hashOf(at->name)), repeats::mix(n, bare(at->name)) ^ 1};
    }
    std::unordered_map<uint64_t, Row> rows_;
    std::unordered_map<uint64_t, uint64_t> openedBy_;
    int idleLabels_ = 0;
    void opened(const Control& c, const Change& change, const Sight& before) {
        for (const InstanceRef& n : change.fresh)
            for (InstanceRef up = n; up && !up->isA("LayerCollector"); up = up->parent.lock())
                if (!before.containers.count(up->id))
                    openedBy_.try_emplace(up->id, c.id);
    }
    bool touched(uint64_t id, std::vector<std::string>& names, int depth = 0) const;
    bool once_ = false;
    uint64_t rowOf(const Instance& o, bool mute) const {
        InstanceRef up = o.parent.lock();
        if (const InstanceRef above = up && mute ? up->parent.lock() : nullptr; above && above->isA("GuiObject"))
            up = above;
        const GuiRect r = item(o.id) ? services::guiRect(env_, items_[at_.at(o.id)].object) : GuiRect{};
        return repeats::mix(repeats::mix(up ? up->id : 0, repeats::hashOf(o.cls->name)), uint64_t(std::round(r.width)) << 20 | uint64_t(std::round(r.height)));
    }

// LeakD Env Logger
    double scannedAt_ = -1;
    size_t scannedOf_ = 0;
    std::unordered_map<uint32_t, size_t> loops_;

    Use* current_ = nullptr;
    std::vector<Use> keys_;
    struct Mark {
        Drawn drawn;
        Control control;
    };
    std::vector<Mark> marks_;
    void meetDrawn();
    bool mouseHeard() const;
    size_t inSight_ = 0;
    double later_ = 0;
    std::unordered_set<lua_State*> sleepers_;
    std::unordered_map<lua_State*, double> waits_, others_;
    std::unordered_map<uint32_t, int> rounds_;
};

void Person::scan() {
    if (!items_.empty() && scannedAt_ == now() && scannedOf_ == env_.log.count())
        return;
    scannedAt_ = now();
    scannedOf_ = env_.log.count();
    items_.clear();
    at_.clear();
    for (auto& [id, s] : seen_)
        s.shown = false;
    Box window{0, -kTopBar, 1920, 1080 - kTopBar};
    if (const InstanceRef workspace = services::getService(env_, "Workspace"))
        if (const InstanceRef camera = services::link(*workspace, "CurrentCamera")) {
            Variant size = services::readProperty(camera, "ViewportSize");
            if (const Vector2* v = std::get_if<Vector2>(&size); v && v->x > 1 && v->y > 1)
                window = {0, -kTopBar, v->x, v->y - kTopBar};
        }
    for (const InstanceRef& layer : services::guiScreens(env_)) {
        if (ours(*layer)) {
            look(layer, 0, gui::spatial(*layer) ? Box{-1e5, -1e5, 1e5, 1e5} : window, 0, true);
            continue;
        }
        for (const InstanceRef& child : layer->children)
            if (ours(*child) && child->isA("GuiObject"))
                look(child, 0, window, 0, false);
    }
}

// by LeakD
bool Person::look(const InstanceRef& o, uint64_t parent, const Box& window, int depth, bool layer) {
    if (depth > 60)
        return false;
    const bool object = o->isA("GuiObject");
    uint64_t under = parent;
    Box inside = window;
    size_t at = SIZE_MAX;
    bool clicks = false;
    if (object || layer) {
        if (object && !flag(*o, "Visible"))
            return false;
        const GuiRect r = services::guiRect(env_, o);
        const Box own = boxOf(r), part = own.cut(window);
        if (object && (o->isA("ScrollingFrame") || o->isA("CanvasGroup") || flag(*o, "ClipsDescendants")))
            inside = part;
        clicks = object && clicksOn(*o);
        if (object) {
            at = items_.size();
            at_[o->id] = at;
            items_.push_back({o, part, clicks, false});
        }
        auto [it, added] = seen_.try_emplace(o->id);
        if (added && seen_.size() > kObjects) {
            seen_.erase(it);
        } else {
            Seen& s = it->second;
            under = o->id;
            if (added) {
                s.cls = o->cls;
                s.layer = layer;
                if (!parent)
                    tops_.push_back(o->id);
            }
            if (s.parent != parent || added) {
                if (const auto old = seen_.find(s.parent); old != seen_.end())
                    std::erase(old->second.children, o->id);
                s.parent = parent;
                if (parent)
                    seen_[parent].children.push_back(o->id);
            }
            s.shown = true;
            s.x = r.x;
            s.y = r.y;
            s.clicks = s.clicks || clicks;
            if (closing_ ? !s.drawn : !part.empty() || !s.drawn) {
                s.r = r;
                s.part = part;
                s.drawn = s.drawn || !part.empty();
            }
            if (added || s.writes != o->properties.writes() || s.name != o->name) {
                s.writes = o->properties.writes();
                s.name = o->name;
                std::string text = textOf(*o);
                if (const auto t = typing_.find(o->id); t != typing_.end() && t->second.steps >= 4 && !text.empty())
                    if (std::string whole = plain(t->second.whole, false); whole.size() > text.size() && whole.starts_with(text))
                        text = std::move(whole);
                s.opaque = s.opaque || (!text.empty() && services::number(*o, "TextTransparency") < 0.98);
                if (!s.text.empty() && s.text != text && words(s.text) && s.said.size() < 8 && std::find(s.said.begin(), s.said.end(), s.text) == s.said.end())
                    s.said.push_back(s.text);
                s.text = std::move(text);
                if (o->isA("TextBox"))
                    s.hint = plain(services::text(*o, "PlaceholderText"), false);
                if (object && services::number(*o, "BackgroundTransparency") < 0.95) {
                    const Variant colour = getProperty(*o, "BackgroundColor3");
                    if (const Color3* c = std::get_if<Color3>(&colour)) {
                        char hex[8];
                        const auto byte = [](float v) { return unsigned(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); };
                        std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", byte(c->r), byte(c->g), byte(c->b));
                        s.colour = hex;
                    }
                } else {
                    s.colour.clear();
                }
            }
        }
    }
    std::vector<std::pair<std::pair<double, double>, InstanceRef>> kids;
    for (const InstanceRef& child : o->children)
        if (child->isA("GuiObject")) {
            const GuiRect r = services::guiRect(env_, child);
            kids.push_back({{std::round(r.y / 4), r.x}, child});
        } else if (child->isA("Folder") || child->isA("Configuration") || child->isA("Model")) {
            kids.push_back({{-1e9, 0}, child});
        }
    std::stable_sort(kids.begin(), kids.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    bool holds = false;
    for (const auto& [_, child] : kids)
        holds = look(child, under, inside, depth + 1, false) || holds;
    if (at != SIZE_MAX && clicks && handle(*o, holds, items_[at].part.h())) {
        items_[at].area = true;
        if (const auto s = seen_.find(o->id); s != seen_.end())
            s->second.area = true;
    }
    return holds || (clicks && !o->isA("TextBox"));
}

// Discord: prostone_hel - leakd.fr
std::optional<Point> Person::reach(const InstanceRef& o) const {
    const Item* i = item(o->id);
    if (!i || i->part.empty())
        return std::nullopt;
    static constexpr std::pair<double, double> kPlaces[] = {{0.5, 0.5}, {0.25, 0.5}, {0.75, 0.5}, {0.08, 0.5}, {0.92, 0.5}, {0.5, 0.2}, {0.5, 0.8}};
    for (const auto& [along, down] : kPlaces) {
        const Point p{std::floor(i->part.x + i->part.w() * along), std::floor(i->part.y + i->part.h() * down + kTopBar)};
        const std::vector<InstanceRef> hit = gui::reached(gui::objectsUnder(env_, p.x, p.y));
        if (std::find(hit.begin(), hit.end(), o) != hit.end())
            return p;
    }
    return std::nullopt;
}

Person::Named Person::nameOf(const InstanceRef& o, const std::unordered_set<uint64_t>& values) const {
    const Item* own = item(o->id);
    const GuiRect mine = own ? services::guiRect(env_, o) : GuiRect{};
    InstanceRef up = o;
    for (int level = 0; up && up->isA("GuiObject") && level < 8; ++level, up = up->parent.lock()) {
        const GuiRect room = services::guiRect(env_, up);
        const bool list = up != o && room.height > 60 && room.height > mine.height * 2.5;
        Named best;
        double bestY = 0, bestX = 0;
        size_t budget = 400;
        const std::function<void(const InstanceRef&, bool)> visit = [&](const InstanceRef& at, bool foreign) {
            if (!budget)
                return;
            --budget;
            const Item* i = item(at->id);
            if (at->isA("GuiObject") && !i)
                return;
            if (i && i->clicks && !i->area && at != o && !o->isDescendantOf(at.get()) && !at->isDescendantOf(o.get()))
                foreign = true;
            if (!foreign && i && !at->isA("TextBox") && !values.count(at->id)) {
                const std::string text = textOf(*at);
                if (words(text)) {
                    const GuiRect r = services::guiRect(env_, at);
                    const bool holds = at == o || o->isDescendantOf(at.get());
                    if (list && !holds) {
                        const bool over = r.y + r.height <= mine.y + 2 && mine.y - (r.y + r.height) <= 24 && r.x + r.width >= mine.x && r.x <= mine.x + mine.width;
                        if (over && (best.text.empty() || r.y > bestY))
                            best = {text, at, up, true}, bestY = r.y;
                    } else if (best.text.empty() || r.y < bestY - 2 || (std::abs(r.y - bestY) <= 2 && r.x < bestX)) {
                        best = {text, at, up, false};
                        bestY = r.y;
                        bestX = r.x;
                    }
                }
            }
            for (const InstanceRef& child : at->children)
                visit(child, foreign);
        };
        visit(up, false);
        if (best.above) {
            const GuiRect head = services::guiRect(env_, best.from);
            for (const Item& i : items_) {
                if (!i.clicks || i.area || i.part.empty() || i.object == o || i.object->isDescendantOf(o.get()) || o->isDescendantOf(i.object.get()))
                    continue;
                const GuiRect r = services::guiRect(env_, i.object);
                if (std::abs(r.y - mine.y) < 4 && r.x + r.width > head.x && r.x < head.x + head.width)
                    return {};
            }
        }
        if (!best.text.empty())
            return best;
    }
    return {};
}

// by LeakD - leakd.fr
InstanceRef Person::scopeOf(const InstanceRef& o, const Named& named) const {
    if (named.scope && !named.above)
        return named.scope;
    InstanceRef scope = o;
    for (InstanceRef up = o->parent.lock(); up && up->isA("GuiObject"); up = up->parent.lock()) {
        if (services::guiRect(env_, up).height > 140)
            break;
        bool others = false;
        size_t budget = 200;
        each(up, [&](const InstanceRef& at) {
            const Item* i = item(at->id);
            others = others || (i && i->clicks && !i->area && at != o && !at->isDescendantOf(o.get()) && !o->isDescendantOf(at.get()));
        }, budget);
        if (others)
            break;
        scope = up;
    }
    return scope;
}

Person::Texts Person::textsOf(const InstanceRef& top) {
    Texts out;
    size_t budget = 300;
    each(top, [&](const InstanceRef& o) {
        if (o->isA("TextLabel") || o->isA("TextButton") || o->isA("TextBox"))
            out[o->id] = textOf(*o);
    }, budget);
    return out;
}

std::string Person::lookOf(const Instance& o) {
    static constexpr const char* kObject[] = {"Visible", "BackgroundColor3", "BackgroundTransparency", "Position", "Size", "Rotation"};
    static constexpr const char* kImage[] = {"Image", "ImageColor3", "ImageTransparency", "ImageRectOffset"};
    static constexpr const char* kText[] = {"Text", "TextColor3", "TextTransparency"};
    static constexpr const char* kStroke[] = {"Color", "Transparency", "Enabled"};
    std::string look;
    const auto add = [&](const auto& names) {
        for (const char* name : names)
            look += dt::repr(getProperty(o, name)) + '\n';
    };
    if (o.isA("GuiObject"))
        add(kObject);
    if (o.isA("ImageLabel") || o.isA("ImageButton"))
        add(kImage);
    else if (o.isA("TextLabel") || o.isA("TextButton"))
        add(kText);
    else if (o.isA("UIStroke"))
        add(kStroke);
    return look;
}

// leakd.fr
std::map<uint64_t, std::string> Person::looksOf(const InstanceRef& top) {
    std::map<uint64_t, std::string> out;
    size_t budget = 200;
    each(top, [&](const InstanceRef& o) {
        if (std::string look = lookOf(*o); !look.empty())
            out[o->id] = std::move(look);
    }, budget);
    return out;
}

bool Person::moves(const InstanceRef& top) {
    size_t budget = 200, children = 0;
    bool moved = false;
    each(top, [&](const InstanceRef& o) {
        children += o->children.size();
        const auto [at, added] = watched_.try_emplace(o->id);
        Watched& known = at->second;
        if (known.writes == o->properties.writes())
            return;
        known.writes = o->properties.writes();
        if (added)
            return;
        const uint64_t look = repeats::hashOf(lookOf(*o));
        moved = moved || look != known.look;
        known.look = look;
    }, budget);
    return std::exchange(watchedChildren_, children) != children || moved;
}

void Person::settle(const InstanceRef& what, double longest, bool turns) {
    const double from = now();
    watched_.clear();
    if (what)
        moves(what);
    int still = 0;
    double turn = 0;
    for (const auto& [thread, end] : others_)
        if (turns && end - from <= 1.1)
            turn = std::max(turn, end);
    const auto heard = [&] { return current_ ? current_->did.size() + current_->more : 0; };
    bool waiting = false, came = false, idle = false;
    size_t before = 0;
    while (!env_.expired()) {
        const int step = idle ? resting() : slow_;
        frames(step, step);
        const double at = now();
        if (what && moves(what))
            still = 0, came = came || waiting;
        else
            still += step;
        if (at - from >= longest)
            break;
        double until = from;
        for (const auto& [thread, end] : waits_)
            until = std::max(until, end);
        idle = still >= 4 && at - from >= 0.1;
        if (idle && at <= until + kFrame && current_ && !stood_) {
            remember();
            scan();
            notice(*current_);
        }
        if (!idle || at <= until + kFrame)
            continue;
        if (at > turn + kFrame)
            break;
        if (!std::exchange(waiting, true))
            before = heard();
    }
    turned_ = came || (waiting && heard() != before);
}

// by Prostone
Person::Sight Person::sight() const {
    Sight out;
    for (const Item& i : items_) {
        if (control(i))
            out.controls.insert(i.object->id);
        if (!i.part.empty() && !i.object->children.empty())
            out.containers.emplace(i.object->id, i.part);
    }
    return out;
}

Person::Change Person::since(const Sight& before) {
    scan();
    const Sight after = sight();
    Change out;
    out.were = before.controls.size();
    for (const Item& i : items_)
        if (control(i)) {
            ++out.left;
            if (!before.controls.count(i.object->id))
                out.fresh.push_back(i.object);
        }
    const auto size = [](const Box& b) { return b.w() * b.h(); };
    for (const Item& i : items_)
        if (const auto now = after.containers.find(i.object->id); now != after.containers.end() && !before.containers.count(i.object->id) && size(now->second) > 15'000)
            out.opened.push_back(i.object->id);
    for (const auto& [id, box] : before.containers)
        if (!after.containers.count(id) && size(box) > 15'000)
            out.closed.push_back(id);
    for (uint64_t open : out.opened)
        for (uint64_t gone : out.closed) {
            const Box &a = after.containers.at(open), &b = before.containers.at(gone);
            if (!out.turned && std::abs(a.x - b.x) < 40 && std::abs(a.y - b.y) < 80 && std::abs(a.w() - b.w()) < 80)
                out.turned = true, out.from = gone;
        }
    return out;
}

Person::Change Person::atRest(const Sight& before) {
    Change change = since(before);
    const auto places = [&] {
        std::vector<Box> out;
        for (const InstanceRef& o : change.fresh)
            if (const Item* i = item(o->id))
                out.push_back(i->part);
        for (uint64_t id : change.opened)
            if (const Item* i = item(id))
                out.push_back(i->part);
        return out;
    };
    std::vector<Box> was = places();
    for (int turn = 0; turn < 15 && !was.empty() && !env_.expired(); ++turn) {
        frames(4);
        change = since(before);
        std::vector<Box> now = places();
        if (now.size() == was.size() && std::equal(now.begin(), now.end(), was.begin(), [](const Box& a, const Box& b) {
                return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.x2 - b.x2) + std::abs(a.y2 - b.y2) < 1; }))
            break;
        was = std::move(now);
    }
    return change;
}

// made by Prostone - leakd.fr
Control& Person::of(const InstanceRef& o) {
    auto [it, added] = controls_.try_emplace(o->id);
    Control& c = it->second;
    if (added) {
        c.object = o;
        c.id = o->id;
        c.cls = o->cls->name;
        if (o->isA("TextBox"))
            c.kind = "box";
        for (const auto& [name, signal] : o->signals)
            for (const ConnectionRef& connection : signal->connections)
                if (connection->id && (signal->name == "Activated" || signal->name == "FocusLost" || signal->name.starts_with("MouseButton") || signal->name.starts_with("Input") ||
                                          signal->name == "TouchTap" || signal->name == "SecondaryActivated")) {
                    c.handlers.push_back(connection->id);
                    handlers_[connection->id] = o->id;
                }
        order_.push_back(o->id);
    }
    return c;
}

void Person::begin(Control& c, std::string how, const std::string& what) {
    ++uses_;
    slow_ = price_ >= kVeryDear ? 3 : price_ >= kDear ? 2 : 1;
    stood_.reset();
    shown_.clear();
    for (const auto& [thread, until] : waits_)
        if (until <= now() + kLater)
            later_ = std::max(later_, until);
    waits_.clear();
    rounds_.clear();
    c.uses.push_back({std::move(how), {}, 0, {}});
    current_ = nullptr;
    log::Event e;
    e.kind = log::Kind::Use;
    e.member = c.uses.back().how;
    e.target = c.label;
    if (const InstanceRef o = c.object.lock()) {
        pushInstance(L, o);
        e.receiver = log::capture(L, -1);
        lua_pop(L, 1);
    }
    const InstanceRef named = c.label.empty() ? c.object.lock() : nullptr;
    e.message = c.uses.back().how + " " + (!what.empty() ? what : !c.label.empty() ? inQuotes(c.label) : named && named->name != c.cls ? "(" + std::string(text::prefix(named->name, 60)) + ")" : c.cls);
    logEvent(L, std::move(e));
    current_ = &c.uses.back();
}

// LeakD Env Logger
void Person::remember() {
    if (stood_)
        return;
    stood_.emplace();
    for (const Item& i : items_)
        if (!i.part.empty())
            stood_->objects.insert(i.object->id);
    for (const auto& [id, s] : seen_)
        if (!s.text.empty())
            stood_->texts[id] = s.text;
}

void Person::notice(Use& use) {
    std::vector<const Item*> came;
    for (const Item& i : items_)
        if (!i.part.empty() && !stood_->objects.count(i.object->id)) {
            if (i.clicks && !i.area)
                return;
            if (const auto s = seen_.find(i.object->id); s != seen_.end() && s->second.opaque && words(s->second.text) && std::find(shown_.begin(), shown_.end(), i.object->id) == shown_.end())
                came.push_back(&i);
        }
    for (const Item* i : came)
        if (shown_.size() < 3) {
            shown_.push_back(i->object->id);
            use.did.push_back("shows " + inQuotes(textOf(*i->object)));
        }
}

void Person::end(Control& c, const InstanceRef& scope) {
    Use* const use = current_;
    current_ = nullptr;
    if (!use)
        return;
    remember();
    const std::map<uint64_t, std::string>& were = stood_->texts;
    scan();
    notice(*use);
    size_t told = 0;
    for (const Item& i : items_) {
        if (i.part.empty() || i.clicks || (scope && (i.object == scope || i.object->isDescendantOf(scope.get()))))
            continue;
        const auto s = seen_.find(i.object->id);
        if (s == seen_.end() || !words(s->second.text))
            continue;
        const auto old = were.find(i.object->id);
        if (old == were.end() || old->second == s->second.text)
            continue;
        if (++told <= 3)
            use->did.push_back("shows " + inQuotes(s->second.text));
        else
            ++use->more;
    }
    c.claims.insert(c.claims.end(), shown_.begin(), shown_.end());
    shown_.clear();
    stood_.reset();
}

// by LeakD
void Person::glance(double at) {
    size_t left = 20'000, clicks = 0;
    for (Glimpse& g : glimpses_)
        g.here = false;
    const std::function<void(const InstanceRef&)> look = [&](const InstanceRef& o) {
        if (!left || !--left)
            return;
        if (o->isA("GuiObject")) {
            if (!flag(*o, "Visible"))
                return;
            clicks += clicksOn(*o);
            if (const auto known = glimpseOf_.find(o->id); known != glimpseOf_.end() && glimpses_[known->second].writes == o->properties.writes()) {
                glimpses_[known->second].here = true;
            } else if (std::string text = textOf(*o); words(text) && services::number(*o, "TextTransparency") < 0.98 && (known != glimpseOf_.end() || glimpses_.size() < 5'000)) {
                const auto [place, added] = glimpseOf_.try_emplace(o->id, glimpses_.size());
                if (added) {
                    glimpses_.emplace_back().id = o->id;
                    glimpses_.back().from = at;
                }
                Glimpse& g = glimpses_[place->second];
                g.here = true;
                g.writes = o->properties.writes();
                if (!g.said.empty() && (text.starts_with(g.said.back()) || repeats::shapeOf(text).bare == repeats::shapeOf(g.said.back()).bare))
                    g.said.back() = std::move(text);
                else if (std::find(g.said.begin(), g.said.end(), text) == g.said.end() && g.said.size() < 6)
                    g.said.push_back(std::move(text));
            }
        }
        for (const InstanceRef& child : o->children)
            look(child);
    };
    for (const InstanceRef& layer : services::guiScreens(env_)) {
        if (ours(*layer)) {
            look(layer);
            continue;
        }
        for (const InstanceRef& child : layer->children)
            if (ours(*child) && child->isA("GuiObject"))
                look(child);
    }
    if (clicks >= 10 && !std::exchange(large_, true))
        env_.scheduler->setQuiet(kQuiet);
    nextGlance_ = left ? at + (left < 18'000 ? 1.0 : 0.1) : HUGE_VAL;
    for (Glimpse& g : glimpses_) {
        if (!g.here && !g.gone && left)
            g.to = at;
        g.gone = !g.here && (g.gone || left);
    }
}

// Discord: prostone_hel - leakd.fr
void Person::typing(const log::Event& e) {
    if (e.args.empty() || !e.receiver.id || e.args[0].type != log::Value::Type::String)
        return;
    const std::string& now = e.args[0].str;
    if (now.size() > 400 || now.size() != e.args[0].length || (typing_.size() >= 2'000 && !typing_.count(e.receiver.id)))
        return;
    Typing& t = typing_[e.receiver.id];
    const bool goesOn = now.size() > t.last.size() && now.size() <= t.last.size() + 4 && now.starts_with(t.last);
    if (goesOn && now.size() > t.whole.size())
        t.whole = now, ++t.steps;
    else if (!t.whole.starts_with(now))
        t.whole.clear(), t.steps = 0;
    t.last = now;
}

void Person::hear(lua_State* thread, const log::Event& e) {
    using log::Kind;
    const ThreadInfo& info = threadInfo(thread);
    if (info.game || info.internal)
        return;
    if (e.kind == Kind::Set && e.member == "Text" && !e.failed)
        typing(e);
    if (!env_.exploring) {
        if (now() > heardAt_) {
            if (heardAt_ >= nextGlance_ || (nextGlance_ < HUGE_VAL && now() - heardAt_ > 0.25))
                glance(heardAt_);
            heardAt_ = now();
        }
        if (e.kind == Kind::Call && e.member == "SetCore" && !e.failed && e.args.size() > 1 && e.args[0].str == "SendNotification" && glimpses_.size() < 5'000) {
            Glimpse& g = glimpses_.emplace_back();
            g.from = g.to = now();
            g.here = false;
            g.gone = true;
            for (const char* part : {"Title", "Text"})
                for (const auto& [key, value] : e.args[1].entries)
                    if (key.str == part && !value.str.empty())
                        g.said.push_back(plain(value.str, false));
        }
    }
    const bool waits = e.kind == Kind::Call && !e.failed && (e.target == "task.wait" || e.target == "wait");
    if (e.kind == Kind::Return && (e.target == "task.wait" || e.target == "wait")) {
        waits_.erase(thread);
        others_.erase(thread);
        return;
    }
    if (waits) {
        const double until = now() + (e.args.empty() ? kFrame : std::max(e.args[0].number, kFrame));
        if (!env_.exploring)
            sleepers_.insert(thread);
        else if (!info.explored && until <= now() + kLater && sleepers_.insert(thread).second)
            later_ = std::max(later_, until);
        if (!info.explored)
            others_[thread] = until;
        else if (++rounds_[e.scope] <= 24)
            waits_[thread] = until;
        return;
    }
    if (repeats::frameSignal(e.target) && (e.kind == Kind::Connect || e.kind == Kind::Enter) && loops_.size() < 100'000)
        loops_.try_emplace(e.callbackId, e.kind == Kind::Connect && env_.exploring ? uses_ : 0);
    if (e.kind == Kind::Enter && !current_ && env_.exploring) {
        if (const auto handler = handlers_.find(e.callbackId); handler != handlers_.end())
            if (const auto c = controls_.find(handler->second); c != controls_.end() && c->second.uses.empty())
                c->second.uses.push_back({"run", {}, 0, {}});
        return;
    }
    switch (e.kind) {
    case Kind::Set:
    case Kind::Call:
    case Kind::Http:
    case Kind::Output:
    case Kind::Error:
    case Kind::Load:
    case Kind::Connect:
    case Kind::Hook: break;
    case Kind::Hint:
        if (e.member == log::kEndlessLoop)
            break;
        return;
    default: return;
    }
    const uint64_t what = repeats::mix(repeats::hashOf(e.target), uint64_t(e.kind) + (e.kind == Kind::Output ? repeats::shapeOf(e.message).bare : 0));
    if (!env_.exploring) {
        if (before.size() < 200'000)
            before.insert(what);
        return;
    }
    if (e.kind != Kind::Hint && !counts(e))
        return;
    const auto loop = loops_.find(e.scope);
    const bool fresh = before.insert(what);
    if ((!info.explored || (loop != loops_.end() && loop->second != uses_)) && !fresh)
        return;
    Use* use = current_;
    if (!use)
        if (const auto handler = handlers_.find(e.scope); handler != handlers_.end())
            if (const auto c = controls_.find(handler->second); c != controls_.end()) {
                if (c->second.uses.empty())
                    c->second.uses.push_back({"run", {}, 0, {}});
                use = &c->second.uses.back();
            }
    if (!use)
        return;
    std::string text = brief(e);
    if (use->known.size() < 5'000 && !use->known.insert(e.kind == Kind::Output ? repeats::hashOf(text) : repeats::shapeOf(text).bare).second)
        return;
    if (use->did.size() >= kHeard)
        ++use->more;
    else
        use->did.push_back(std::move(text));
}

// by LeakD - leakd.fr
void Person::useBox(Control& c, const InstanceRef& o, const Named& named) {
    c.kind = "box";
    c.used = true;
    c.value = textOf(*o);
    std::optional<std::string> text = typed_ && *typed_ ? (*typed_)(o, true) : std::nullopt;
    const bool given = text.has_value();
    if (!text) {
        if (!flag(*o, "TextEditable"))
            return;
        const std::string says = services::text(*o, "Text") + " " + services::text(*o, "PlaceholderText");
        text = numberIn(says) ? "42" : "hello";
    } else if (text->empty()) {
        c.note = "left empty";
        return;
    }
    const std::optional<Point> p = reach(o);
    if (!p)
        return;
    const size_t were = sight().controls.size();
    begin(c, "type");
    c.uses.back().how = given ? "typed" : inQuotes(*text);
    moveTo(*p);
    press();
    release();
    gHands.key(L, "LeftControl", true);
    frames(4);
    gHands.key(L, "V", true);
    gHands.paste(L, *text);
    frames(4);
    gHands.key(L, "V", false);
    frames(1);
    gHands.key(L, "LeftControl", false);
    frames(2);
    tap("Return");
    const InstanceRef scope = scopeOf(o, named);
    settle(scope);
    end(c, scope);
    if (!given && !numberIn(*text) && o->isDescendantOf(env_.game.get()) && sight().controls.size() < were) {
        if (const std::optional<Point> again = reach(o)) {
            c.note = "filters what is shown";
            moveTo(*again);
            press();
            release();
            tap("Backspace");
            tap("Return");
            settle(scope);
            scan();
        }
    }
}

// leakd.fr
bool Person::slides(Control& c, const InstanceRef& o, const InstanceRef& scope, const Texts& texts) {
    const auto moved = [&]() -> uint64_t {
        for (const auto& [id, text] : textsOf(scope))
            if (const auto old = texts.find(id); old != texts.end() && old->second != text && numberIn(text) && numberIn(old->second) && keyIn(text).empty())
                return id;
        return 0;
    };
    const uint64_t shown = moved();
    if (!shown)
        return false;
    const Item* i = item(o->id);
    if (!i)
        return false;
    Box rail = i->part;
    for (InstanceRef up = o; up && up->isA("GuiObject") && rail.w() < 60; up = up->parent.lock())
        if (const Item* at = item(up->id))
            rail = at->part;
    const double y = mouse_.y;
    std::string most = texts.at(shown);
    const size_t slash = most.rfind('/');
    most = slash != std::string::npos && numberIn(std::string_view(most).substr(slash)) && numberIn(std::string_view(most).substr(0, slash)) ? most.substr(slash) : std::string();
    const auto bare = [&](std::string text) {
        if (!most.empty() && text.size() > most.size() && text.ends_with(most))
            text.resize(text.size() - most.size());
        while (!text.empty() && text.back() == ' ')
            text.pop_back();
        return text;
    };
    const auto read = [&] {
        const Texts now = textsOf(scope);
        const auto it = now.find(shown);
        return it == now.end() ? std::string() : bare(it->second);
    };
    c.kind = "slider";
    c.value = bare(texts.at(shown));
    c.claims.push_back(shown);
    c.states.push_back(shown);
    const auto label = [](const std::string& text) { return "at " + text; };
    c.uses.back().how = label(read());
    std::string ends[2];
    for (int side = 0; side < 2 && !env_.expired(); ++side) {
        begin(c, side ? "drag to the end" : "drag to the start");
        for (int more = 1; more <= 3; ++more)
            moveTo({side ? rail.x2 + more : rail.x - more, y});
        frames(1);
        ends[side] = read();
        c.uses.back().how = label(ends[side]);
    }
    release();
    settle(scope);
    end(c, scope);
    c.range = ends[0] + " to " + ends[1];
    if (c.uses.size() >= 3)
        if (Use& first = c.uses[c.uses.size() - 3]; first.did.size() <= 1 && !c.uses.back().did.empty())
            c.uses.erase(c.uses.end() - 3);
    return true;
}

// by Prostone
bool Person::list(Control& c, const InstanceRef& o, const InstanceRef& scope, const Texts& texts, const Change& change, int depth) {
    std::vector<InstanceRef> choices;
    std::vector<std::string> names;
    bool plainWords = true;
    const char* cls = nullptr;
    for (const InstanceRef& n : change.fresh) {
        if (std::any_of(choices.begin(), choices.end(), [&](const InstanceRef& c) { return n->isDescendantOf(c.get()); }))
            continue;
        std::string name = textOf(*n);
        size_t budget = 60;
        if (!words(name) && !numberIn(name))
            each(n, [&](const InstanceRef& at) {
                if (name.empty() && inSight(at->id))
                    name = textOf(*at);
            }, budget);
        if (ends(name))
            continue;
        plainWords = plainWords && !name.empty() && !n->isA("TextBox") && (!cls || std::string_view(cls) == n->cls->name);
        cls = n->cls->name;
        choices.push_back(n);
        names.push_back(std::move(name));
    }
    if (!plainWords || choices.empty())
        return false;
    const auto pick = [&](size_t k) {
        const InstanceRef& n = choices[k];
        std::optional<Point> p = n->isDescendantOf(env_.game.get()) ? reach(n) : std::nullopt;
        if (!p) {
            if (const std::optional<Point> open = reach(o)) {
                moveTo(*open);
                press();
                release();
                settle(scope);
                for (int wait = 0; wait < 30 && !p; wait += slow_) {
                    if (services::guiShown(env_, n)) {
                        scan();
                        p = reach(n);
                    }
                    if (!p)
                        frames(slow_);
                }
                scan();
            }
        }
        if (!p)
            return false;
        begin(c, "choose", inQuotes(names[k]));
        c.uses.back().how = inQuotes(names[k]);
        moveTo(*p);
        press();
        release();
        settle(scope);
        end(c, scope);
        return true;
    };
    bool value = false;
    size_t tried = 0;
    const Sight open = sight();
    for (size_t k = 0; k < choices.size() && tried < kOptions && !over(); ++k) {
        if (!pick(k))
            break;
        ++tried;
        for (const auto& [id, text] : textsOf(scope))
            if (const auto old = texts.find(id); old != texts.end() && old->second != text && text.find(names[k]) != std::string::npos) {
                if (!value)
                    c.value = old->second;
                value = true;
                c.claims.push_back(id);
                c.states.push_back(id);
            }
        if (value || tried > 1 || choices.size() < 2)
            continue;
        const Change then = since(open);
        if (then.fresh.empty() || !inSight(choices[1]->id) || !inSight(choices[0]->id))
            continue;
        Control& first = of(choices[0]);
        first.used = true;
        first.label = names[0];
        first.uses.push_back(std::move(c.uses.back()));
        first.uses.back().how = "click";
        c.uses.pop_back();
        if (!page(first, then))
            first.note = "opens more";
        for (const InstanceRef& n : then.fresh)
            if (n->isDescendantOf(env_.game.get()))
                useOne(n, depth + 1);
        return false;
    }
    if (!tried)
        return false;
    c.kind = value ? "dropdown" : "list";
    c.allOptions = choices.size();
    for (size_t k = 0; k < choices.size(); ++k) {
        if (c.options.size() < 40)
            c.options.push_back(names[k]);
        Control& one = of(choices[k]);
        one.used = one.option = true;
        size_t budget = 60;
        each(choices[k], [&](const InstanceRef& at) {
            if (at != choices[k])
                if (const Item* i = item(at->id); i && i->clicks) {
                    Control& in = of(at);
                    in.used = in.option = true;
                }
        }, budget);
    }
    if (tried < choices.size())
        c.note = std::to_string(tried) + " of " + std::to_string(choices.size()) + " tried";
    if (std::any_of(choices.begin(), choices.end(), [&](const InstanceRef& n) { return inSight(n->id); }))
        if (const std::optional<Point> p = reach(o)) {
            moveTo(*p);
            press();
            release();
            settle(scope);
            scan();
        }
    return true;
}

// made by Prostone - leakd.fr
bool Person::page(Control& c, const Change& change) {
    if (change.opened.empty())
        return false;
    const Item* i = item(change.opened.front());
    if (!change.turned && (!i || change.fresh.empty() || i->part.w() < 200 || i->part.h() < 200))
        return false;
    if (i && !change.turned)
        for (const Item& other : items_)
            if (control(other) && other.object->id != c.id && !other.object->isDescendantOf(i->object.get()) && !i->object->isDescendantOf(other.object.get()))
                if (const double x = (other.part.x + other.part.x2) / 2, y = (other.part.y + other.part.y2) / 2;
                    x > i->part.x && x < i->part.x2 && y > i->part.y && y < i->part.y2)
                    return false;
    c.kind = "tab";
    c.opens = change.opened.front();
    pages_[c.opens] = c.id;
    uint64_t from = change.from;
    if (const auto s = seen_.find(c.opens); !from && s != seen_.end())
        if (const auto up = seen_.find(s->second.parent); up != seen_.end()) {
            size_t others = 0;
            for (uint64_t beside : up->second.children)
                if (const auto b = seen_.find(beside); beside != c.opens && b != seen_.end() && b->second.drawn && b->second.cls == s->second.cls && !pages_.count(beside) && controlsIn(beside, 0))
                    from = beside, ++others;
            if (others != 1)
                from = 0;
        }
    if (from && !firstTab(c, from))
        unclaimed_.emplace_back(from, c.id);
    return true;
}

bool Person::firstTab(const Control& c, uint64_t from) {
    const auto up = [&](uint64_t id) {
        const auto s = seen_.find(id);
        return s == seen_.end() || s->second.layer ? 0 : s->second.parent;
    };
    if (pages_.count(from))
        return true;
    const uint64_t beside = up(c.id), above = up(beside);
    Control* first = nullptr;
    size_t count = 0;
    for (auto& [id, other] : controls_)
        if (id != c.id && other.used && !other.opens && !other.option && other.kind == "button" && other.note.empty() && !told(other) && !other.uses.empty() && other.cls == c.cls &&
            beside && (up(id) == beside || (above && up(up(id)) == above)))
            first = &other, ++count;
    if (count != 1)
        return false;
    first->kind = "tab";
    first->opens = from;
    pages_[from] = first->id;
    return true;
}

// LeakD Env Logger
void Person::comeBack(Control& c, const InstanceRef& o, const Change& change) {
    if (change.were < 3 || change.left * 3 > change.were)
        return;
    c.note = "hides the window";
    std::vector<InstanceRef> tries = change.fresh;
    tries.push_back(o);
    for (const InstanceRef& way : tries) {
        const std::optional<Point> p = way->isDescendantOf(env_.game.get()) ? reach(way) : std::nullopt;
        if (!p)
            continue;
        const Sight before = sight();
        Control& back = of(way);
        if (back.label.empty())
            if (const Named named = nameOf(way, {}); named.from) {
                back.label = named.text;
                back.named = named.from->id;
            }
        back.used = true;
        begin(back, "click");
        moveTo(*p);
        press();
        release();
        settle(way);
        end(back, way);
        if (since(before).left * 3 > change.were) {
            if (way != o)
                back.note = "shows the window";
            return;
        }
    }
}

void Person::finish(Control& c, const InstanceRef& o, const Texts& changed) {
    std::unordered_set<uint64_t> values(c.states.begin(), c.states.end());
    for (const auto& [id, _] : changed)
        values.insert(id);
    if (c.named && !values.count(c.named))
        return;
    if (c.kind == "slider" || c.kind == "dropdown" || c.kind == "key")
        if (const Named named = nameOf(o, values); !named.text.empty()) {
            c.label = named.text;
            c.named = named.from->id;
            c.claims.push_back(named.from->id);
        }
}

// by LeakD
void Person::useRight(Control& c, const InstanceRef& o, const InstanceRef& scope) {
    const bool any = c.kind == "button" && !c.opens && !o->isA("TextBox") && hears(*o, "InputBegan") && !takesClicks(*o) &&
                     (!told(c) || holds(env_, *o, "InputBegan", "MouseButton2"));
    if (!any && !hears(*o, "MouseButton2Click") && !hears(*o, "SecondaryActivated") && !hears(*o, "MouseButton2Down") && !hears(*o, "MouseButton2Up"))
        return;
    scan();
    const std::optional<Point> p = o->isDescendantOf(env_.game.get()) && !over() ? reach(o) : std::nullopt;
    if (!p)
        return;
    const Sight before = sight();
    const auto push = [&] {
        moveTo(*p);
        gHands.button(L, 2, true);
        frames(2);
        gHands.button(L, 2, false);
        frames(1);
        settle(scope);
    };
    begin(c, "right click");
    push();
    end(c, scope);
    const Change change = since(before);
    std::vector<std::string> names;
    for (const InstanceRef& n : change.fresh)
        if (const std::string name = textOf(*n); !name.empty() && names.size() < 12)
            names.push_back(inQuotes(name));
    if (names.empty())
        return;
    opened(c, change, before);
    c.uses.back().did.insert(c.uses.back().did.begin(), "opens " + joined(names, ", "));
    push();
    scan();
}

void Person::useOne(const InstanceRef& o, int depth) {
    bool mute = !o->isA("TextBox") && textOf(*o).empty();
    if (mute)
        if (const Named named = nameOf(o, {}); !named.text.empty() && !named.above)
            mute = false;
    const uint64_t list = rowOf(*o, mute);
    once_ = mute && rows_[list].same > 1;
    if (rows_[list].same >= (mute ? kMute : kAlike)) {
        if (Control& c = of(o); !c.used) {
            c.used = c.alike = true;
            c.label = textOf(*o);
        }
        return;
    }
    const bool heading = o->isA("TextLabel");
    if (heading && idleLabels_ >= kMute) {
        of(o).used = true;
        return;
    }
    const auto [place, numbered] = placeOf(*o);
    if (const Again& made = again_[place]; made.same >= kAgain || made.times >= kAgainAtMost) {
        if (Control& c = of(o); !c.used)
            c.used = c.again = true;
        return;
    }
    if (const Again& made = again_[numbered]; made.same >= (made.replaced ? 2 * kNumbered : kNumbered)) {
        if (Control& c = of(o); !c.used) {
            c.used = c.alike = true;
            c.kind = made.kind;
            c.label = nameOf(o, {}).text;
        }
        return;
    }
    uint64_t shown = 1;
    for (const Item& i : items_)
        if (!i.part.empty())
            if (const std::string text = textOf(*i.object); !text.empty())
                shown = repeats::mix(shown, repeats::hashOf(text));
    const size_t before = uses_;
    useLeft(o, depth);
    const auto c = controls_.find(o->id);
    if (c != controls_.end() && uses_ != before) {
        uint64_t form = 1, exact = shown;
        for (const Use& use : c->second.uses)
            for (const std::string& did : use.did)
                form = repeats::mix(form, formOf(did)), exact = repeats::mix(exact, repeats::hashOf(did));
        const auto note = [&](uint64_t key, uint64_t did) {
            Again& made = again_[key];
            ++made.times;
            made.same = did == made.did && c->second.kind == made.kind ? made.same + 1 : 1;
            made.did = did;
            made.kind = c->second.kind;
            made.replaced = c->second.replaced;
        };
        note(place, c->second.replaced ? exact : form);
        if (c->second.news)
            again_[numbered] = {};
        else
            note(numbered, form);
    }
    if (c == controls_.end() || uses_ == before)
        return;
    if (heading)
        idleLabels_ = told(c->second) || !c->second.note.empty() || c->second.opens || c->second.kind != "button" ? -1000 : idleLabels_ + 1;
    if (c->second.used && !c->second.option && c->second.kind != "box")
        useRight(c->second, o, scopeOf(o, nameOf(o, {})));
    uint64_t did = 0;
    if (c->second.kind == "button" && c->second.uses.size() == 1 && !c->second.replaced)
        for (const std::string& each : c->second.uses.front().did)
            did = repeats::mix(did + 1, formOf(each));
    if (mute && c->second.kind == "button" && c->second.note.empty() && !c->second.opens && !c->second.uses.empty()) {
        did = 0;
        for (const std::string& each : c->second.uses.front().did)
            if (each != "looks different")
                did = repeats::mix(did + 1, std::any_of(each.begin(), each.end(), [](char ch) { return ch == '#' || (ch >= '0' && ch <= '9'); }) ? formOf(each) : repeats::hashOf(each));
    }
    Row& now = rows_[list];
    now.same = did && did == now.did ? now.same + 1 : did ? 1 : 0;
    now.did = did;
}

// Discord: prostone_hel - leakd.fr
void Person::useLeft(const InstanceRef& o, int depth) {
    Control& c = of(o);
    const bool once = std::exchange(once_, false);
    if (c.used || over() || depth > 5)
        return;
    std::optional<Point> p = reach(o);
    if (!p) {
        ++c.tries;
        return;
    }
    const Named named = nameOf(o, {});
    c.label = named.text;
    if (named.from) {
        c.named = named.from->id;
        c.claims.push_back(named.from->id);
    }
    if (o->isA("TextBox"))
        return useBox(c, o, named);
    c.used = true;
    for (const InstanceRef& hit : gui::reached(gui::objectsUnder(env_, p->x, p->y)))
        if (const Item* i = item(hit->id); hit != o && i && i->clicks && !i->area && !hit->isA("TextBox") && (hit->isDescendantOf(o.get()) || o->isDescendantOf(hit.get()))) {
            Control& same = of(hit);
            same.used = same.option = true;
            c.handlers.insert(c.handlers.end(), same.handlers.begin(), same.handlers.end());
        }
    const InstanceRef scope = scopeOf(o, named);
    const uint64_t own = placeOf(*o).second;
    const bool byPress = pressed(*o);
    moveTo(*p);
    frames(1);
    const Texts texts = textsOf(scope);
    const auto look = looksOf(scope);
    const Sight before = sight();
    const auto alive = [&] { return o->isDescendantOf(env_.game.get()); };
    std::vector<ConnectionRef> answers;
    for (std::string_view event : {"MouseButton1Click", "Activated"})
        if (const auto it = o->signals.find(event); it != o->signals.end())
            std::copy_if(it->second->connections.begin(), it->second->connections.end(), std::back_inserter(answers), [](const ConnectionRef& a) { return a->connected && a->funcRef; });
    const bool stands = alive() && !answers.empty();

    begin(c, "click");
    press();
    if (byPress && alive() && slides(c, o, scope, texts)) {
        finish(c, o, {});
        return;
    }
    release();
    c.replaced = !alive();
    if (c.replaced && stands && std::none_of(answers.begin(), answers.end(), [](const ConnectionRef& a) { return a->ran; })) {
        const std::vector<InstanceRef> hit = gui::reached(gui::objectsUnder(env_, p->x, p->y));
        if (std::any_of(hit.begin(), hit.end(), [&](const InstanceRef& now) { return now->cls == o->cls && textOf(*now) == textOf(*o) && takesClicks(*now); })) {
            press();
            release();
        }
    }
    settle(scope);
    end(c, scope);
    if (!alive()) {
        c.note = "goes away";
        return;
    }
    const Change change = atRest(before);
    c.news = !change.opened.empty() || std::any_of(change.fresh.begin(), change.fresh.end(), [&](const InstanceRef& n) { return placeOf(*n).second != own; });
    const bool turned = turned_;
    const Texts after = textsOf(scope);
    Texts changed;
    for (const auto& [id, text] : after)
        if (const auto old = texts.find(id); old != texts.end() && old->second != text)
            changed[id] = old->second;

// by LeakD - leakd.fr
    if (page(c, change)) {
        const InstanceRef opened = [&]() -> InstanceRef {
            const Item* i = item(c.opens);
            return i ? i->object : nullptr;
        }();
        for (const InstanceRef& n : change.fresh)
            if (opened && n->isDescendantOf(opened.get()))
                if (const Item* i = item(n->id); i && rank(*i) == 1)
                    useOne(n, depth + 1);
        return;
    }
    for (const auto& [id, was] : changed)
        if (static constexpr const char* kNew = "J"; keyIn(was).empty() && asksKey(after.at(id)) && !over()) {
            tap(kNew);
            settle(scope);
            const Texts given = textsOf(scope);
            const auto now = given.find(id);
            c.states.push_back(id);
            if (now == given.end() || keyIn(now->second) != kNew) {
                c.note = "waits for a key";
                return;
            }
            c.kind = "key";
            c.value = was;
            c.claims.push_back(id);
            begin(c, std::string("key ") + kNew);
            tap(kNew);
            settle(scope);
            end(c, scope);
            c.uses.back().how = std::string(kNew) + " pressed";
            shownAgain(c, kNew, scope, before);
            finish(c, o, {});
            return;
        }
    for (const auto& [id, was] : changed)
        if (const std::string key = keyIn(was); !key.empty() && keyIn(after.at(id)).empty() && (asksKey(after.at(id)) || !words(after.at(id)))) {
            c.kind = "key";
            c.value = was;
            c.claims.push_back(id);
            c.states.push_back(id);
            tap(key);
            settle(scope);
            begin(c, "key " + key);
            tap(key);
            settle(scope);
            end(c, scope);
            c.uses.back().how = key + " pressed";
            shownAgain(c, key, scope, before);
            finish(c, o, {});
            return;
        }
    if (!change.fresh.empty()) {
        if (change.left * 3 <= change.were && change.were >= 3)
            return comeBack(c, o, change);
        if (list(c, o, scope, texts, change, depth)) {
            finish(c, o, {});
            return;
        }
        c.note = "opens more";
        opened(c, change, before);
        std::vector<InstanceRef> fresh = change.fresh;
        std::stable_partition(fresh.begin(), fresh.end(), [&](const InstanceRef& n) {
            const Item* i = item(n->id);
            return !i || rank(*i) != 4;
        });
        for (const InstanceRef& n : fresh)
            if (n->isDescendantOf(env_.game.get()) && !ends(nameOf(n, {}).text))
                useOne(n, depth + 1);
        return;
    }
    comeBack(c, o, change);
    if (!c.note.empty())
        return;
    const auto moved = looksOf(scope);
    const Use& first = c.uses.back();
    const bool grave = std::any_of(first.did.begin(), first.did.end(), [](const std::string& s) {
        return s.find(":Kick(") != std::string::npos || s.find(":Teleport") != std::string::npos || s.starts_with("error ") || s.find("http") != std::string::npos; });
    const auto tell = [&](Use& use, const Texts& from, const Texts& to, bool looks) {
        std::vector<std::string> said;
        for (const auto& [id, text] : to)
            if (const auto old = from.find(id); old != from.end() && old->second != text && !text.empty() && said.size() < 2)
                if (std::string is = "text " + inQuotes(text); (said.empty() || said[0] != is) && std::find(use.did.begin(), use.did.end(), "shows " + inQuotes(text)) == use.did.end())
                    said.push_back(std::move(is));
        use.did.insert(use.did.begin(), said.begin(), said.end());
        if (looks && use.did.empty() && !use.more)
            use.did.push_back("looks different");
    };
    scan();
    p = reach(o);
    if (grave || once || !p || over()) {
        tell(c.uses.back(), texts, after, moved != look);
        return;
    }
    begin(c, "click again");
    if (p->x != mouse_.x || p->y != mouse_.y)
        moveTo(*p);
    press();
    bool slid = false;
    if (byPress) {
        const GuiRect stood = services::guiRect(env_, o);
        moveTo({p->x + 12, p->y});
        moveTo({p->x + 13, p->y});
        slid = alive() && slides(c, o, scope, after);
        const GuiRect stands = alive() ? services::guiRect(env_, o) : stood;
        if (!slid && stands.x - stood.x >= 8 && std::abs(stands.y - stood.y) < 1) {
            moveTo(*p);
            release();
            settle(scope);
            current_ = nullptr;
            c.uses.clear();
            c.claims.clear();
            c.label.clear();
            c.named = 0;
            if (const auto s = seen_.find(o->id); s != seen_.end())
                s->second.area = true;
            return;
        }
    }
    if (slid) {
        c.uses.erase(c.uses.begin());
        finish(c, o, {});
        return;
    }
    release();
    settle(scope, 1.6, turned);
    end(c, scope);
    if (!alive()) {
        tell(c.uses[c.uses.size() - 2], texts, after, moved != look);
        return;
    }
    const auto back = looksOf(scope);
    const Texts last = textsOf(scope);
    size_t returned = 0;
    for (const auto& [id, was] : look) {
        const auto then = moved.find(id), now = back.find(id);
        returned += then != moved.end() && now != back.end() && then->second != was && now->second == was;
    }
    Use &one = c.uses[c.uses.size() - 2], &two = c.uses.back();
    if (one.same(two) && !returned) {
        c.uses.pop_back();
        tell(c.uses.back(), texts, after, moved != look);
        return;
    }
    const auto says = [](const Use& u, const char* word) {
        return std::any_of(u.did.begin(), u.did.end(), [&](const std::string& s) { return s.find(word) != std::string::npos; });
    };
    const bool offFirst = says(one, "false") && says(two, "true");
    if (returned || offFirst || (says(one, "true") && says(two, "false"))) {
        c.kind = "toggle";
        one.how = offFirst ? "off" : "on";
        two.how = offFirst ? "on" : "off";
        c.value = offFirst ? "on" : "off";
        for (const auto& [id, was] : changed)
            if (words(was) && was == c.label && !offFirst)
                c.value.clear();
    }
    tell(one, texts, after, moved != look);
    tell(two, after, last, back != moved);
}

// leakd.fr
bool Person::corner(const Item& i) const {
    if (i.part.w() > 48 || i.part.h() > 48)
        return false;
    InstanceRef window = i.object;
    for (InstanceRef up = window->parent.lock(); up && !up->isA("LayerCollector"); up = up->parent.lock())
        if (const Item* at = item(up->id); at && at->part.w() < 1500)
            window = up;
    const Item* w = item(window->id);
    return w && w->part.w() > 120 && w->part.h() > 60 && (i.part.x + i.part.x2) / 2 > w->part.x + w->part.w() * 0.7 && i.part.y - w->part.y < 60;
}

bool ends(std::string text) {
    for (char& ch : text)
        ch = ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch;
    for (std::string_view word : {"unload", "destroy", "exit", "quit", "kill"})
        if (text.starts_with(word))
            for (std::string_view what : {"", " gui", " ui", " script", " hub", " menu", " cheat"})
                if (text.substr(word.size()) == what)
                    return !what.empty() || word != "kill";
    return false;
}

bool leaves(std::string text) {
    for (char& ch : text)
        ch = ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch;
    for (std::string_view word : {"exit", "close", "quit", "cancel", "unload", "destroy", "x", "destroy gui", "destroy ui", "close gui", "close ui", "close menu", "unload ui", "unload gui",
             "unload script", "kill gui", "kill ui", "kill script"})
        if (text == word)
            return true;
    return false;
}

int Person::rank(const Item& i) const {
    if (services::guiDismisses(*i.object) || (i.object->isA("GuiButton") && leaves(textOf(*i.object))))
        return 4;
    if (i.object->isA("TextBox"))
        return typed_ && *typed_ && (*typed_)(i.object, false) ? 0 : 2;
    bool wordy = false;
    size_t budget = 80;
    std::string only;
    each(i.object, [&](const InstanceRef& at) {
        const Item* s = item(at->id);
        std::string text = s && !s->part.empty() ? textOf(*at) : std::string();
        if (!text.empty())
            only = std::exchange(wordy, true) ? std::string() : std::move(text);
    }, budget);
    if (i.object->isA("GuiButton") && leaves(only))
        return 4;
    if (!wordy && corner(i))
        return 4;
    if (wordy)
        return 1;
    const Named named = nameOf(i.object, {});
    return !named.text.empty() && !named.above && services::guiRect(env_, named.scope).height < 100 ? 1 : 3;
}

// by Prostone
bool Person::sibling(const Control& c) const {
    const InstanceRef o = c.object.lock();
    if (!o || !c.used || c.option)
        return false;
    const InstanceRef up = o->parent.lock();
    for (const auto& [page, by] : pages_)
        if (const auto tab = controls_.find(by); tab != controls_.end())
            if (const InstanceRef t = tab->second.object.lock()) {
                const InstanceRef beside = t->parent.lock();
                if (up && beside && (up == beside || (up->parent.lock() == beside->parent.lock() && t->cls == o->cls)))
                    return true;
            }
    return false;
}

bool Person::roll(const InstanceRef& o) {
    InstanceRef list = o->parent.lock();
    while (list && !(list->isA("ScrollingFrame") && inSight(list->id)))
        list = list->parent.lock();
    if (!list)
        return false;
    const Box view = item(list->id)->part;
    double last = 1e9;
    moveTo({std::floor(view.x + view.w() / 2), std::floor(view.y + view.h() / 2 + kTopBar)});
    for (int turn = 0; turn < 30 && !over(); ++turn) {
        const GuiRect r = services::guiRect(env_, o);
        const double y = r.y + r.height / 2;
        if (y > view.y + 4 && y < view.y2 - 4)
            break;
        if (std::abs(y - last) < 1)
            return false;
        last = y;
        gHands.wheel(L, y < view.y);
        frames(12);
    }
    for (int wait = 0; wait < 10 && !env_.expired(); ++wait) {
        const double y = services::guiRect(env_, o).y;
        frames(4);
        if (std::abs(services::guiRect(env_, o).y - y) < 0.5)
            break;
    }
    scan();
    return inSight(o->id);
}

// made by Prostone - leakd.fr
bool Person::goBack(int upTo) {
    std::set<uint64_t> away;
    std::vector<InstanceRef> below;
    for (const Item& i : items_)
        if (i.clicks && !i.area && i.part.empty())
            if (const Control& c = of(i.object); !c.used && c.tries < 3)
                below.push_back(i.object);
    for (const InstanceRef& o : below) {
        const Item* i = item(o->id);
        if (!i || rank(*i) > upTo)
            continue;
        ++of(o).tries;
        if (roll(o))
            return true;
    }
    for (const auto& [id, s] : seen_) {
        if (!s.clicks || s.area || s.shown || !s.drawn || s.rank > upTo)
            continue;
        if (const auto c = controls_.find(id); c != controls_.end() && (c->second.used || c->second.tries >= 3 || c->second.object.expired()))
            continue;
        uint64_t top = id;
        for (uint64_t up = s.parent; up && seen_.count(up) && !seen_.at(up).shown; up = seen_.at(up).parent)
            top = up;
        if (seen_.at(top).backs < 3)
            away.insert(top);
    }
    if (away.empty())
        return false;
    for (uint64_t id : away)
        ++seen_.at(id).backs;
    const auto click = [&](Control& c) {
        const InstanceRef o = c.object.lock();
        const std::optional<Point> p = o ? reach(o) : std::nullopt;
        if (!p || over())
            return false;
        const Sight before = sight();
        moveTo(*p);
        press();
        release();
        settle(o);
        const Change change = since(before);
        if (page(c, change))
            c.note.clear();
        return std::any_of(away.begin(), away.end(), [&](uint64_t id) { return seen_.at(id).shown; });
    };
    for (uint64_t id : away)
        if (const auto tab = pages_.find(id); tab != pages_.end())
            if (click(controls_.at(tab->second)))
                return true;
    for (size_t k = 0; k < order_.size(); ++k)
        if (Control& c = controls_.at(order_[k]); !c.opens && !c.returned && sibling(c)) {
            c.returned = true;
            if (click(c))
                return true;
        }
    return false;
}

// LeakD Env Logger
void Person::walk(int upTo) {
    for (int round = 0; round < 200 && !over(); ++round) {
        scan();
        std::vector<InstanceRef> todo;
        int least = upTo + 1;
        for (const Item& i : items_) {
            if (!control(i))
                continue;
            if (const auto c = controls_.find(i.object->id); c != controls_.end() && (c->second.used || c->second.tries >= 3))
                continue;
            const auto s = seen_.find(i.object->id);
            const bool known = s != seen_.end() && s->second.rank != 9 && s->second.rankAt == i.object->properties.writes();
            const int k = known ? s->second.rank : rank(i);
            if (s != seen_.end()) {
                s->second.rank = k;
                s->second.rankAt = i.object->properties.writes();
            }
            if (k > upTo || k > least)
                continue;
            if (k < least)
                todo.clear();
            least = k;
            todo.push_back(i.object);
        }
        if (todo.empty() && !goBack(upTo))
            break;
        if (least == 3)
            std::reverse(todo.begin(), todo.end());
        for (const InstanceRef& o : todo) {
            if (!o->isDescendantOf(env_.game.get()))
                continue;
            useOne(o, 0);
        }
    }
}

double Person::use(const Typed& typed) {
    const double spent = spent_;
    if (!gHands.move || !gHands.button || !gHands.key || !gHands.paste || env_.expired())
        return 0;
    typed_ = &typed;
    std::vector<ConnectionRef> keys;
    for (const auto& weak : env_.connectedSignals)
        if (const SignalRef signal = weak.lock(); signal && (signal->name == "InputBegan" || signal->name == "InputEnded"))
            if (const InstanceRef owner = signal->owner.lock(); owner && (owner->isA("UserInputService") || owner->isA("Mouse")))
                for (const ConnectionRef& c : signal->connections)
                    if (!c->ran)
                        keys.push_back(c);
    if (nextGlance_ < HUGE_VAL)
        glance(heardAt_);
    nextGlance_ = HUGE_VAL;
    scan();
    if (std::any_of(items_.begin(), items_.end(), [](const Item& i) { return i.clicks && !i.area; })) {
        frames(3);
        scan();
    }
    if (std::any_of(items_.begin(), items_.end(), [&](const Item& i) { return control(i); })) {
        cost_ = effort::seconds();
        price_ = std::max(price_, cost_ / double(std::max<uint64_t>(effort::gCount.frames, 600)));
        stopped_ = false;
        for (int upTo = 0; upTo <= 3; ++upTo)
            walk(upTo);
        for (int again = 0; again < 3 && !over(); ++again) {
            for (const auto& [thread, until] : waits_)
                if (until <= now() + kLater)
                    later_ = std::max(later_, until);
            if (later_ <= now())
                break;
            waits_.clear();
            while (now() <= later_ && !over())
                frames(resting(), resting());
            frames(3);
            const size_t used = uses_;
            for (int upTo = 0; upTo <= 3; ++upTo)
                walk(upTo);
            if (uses_ == used)
                break;
        }
        scan();
        for (const Item& i : items_)
            if (i.clicks && !i.area)
                if (!of(i.object).used && control(i) && rank(i) == 4)
                    last_.insert(i.object->id);
    }
    std::vector<InstanceRef> others;
    for (const auto& weak : env_.connectedSignals)
        if (const SignalRef signal = weak.lock())
            if (const InstanceRef owner = signal->owner.lock(); owner && ours(*owner) && owner->isA("GuiObject") && clicksOn(*owner)) {
                bool holds = false;
                size_t budget = 200;
                each(owner, [&](const InstanceRef& in) { holds = holds || (in != owner && in->isA("GuiObject") && !in->isA("TextBox") && clicksOn(*in)); }, budget);
                if (!handle(*owner, holds, 0))
                    others.push_back(owner);
            }
    for (const InstanceRef& o : others)
        of(o);
    typed_ = nullptr;
    if (cost_ <= 0)
        cost_ = effort::seconds();
    useDrawn();
    for (const ConnectionRef& c : keys)
        c->ran = false;
    items_.clear();
    at_.clear();
    return spent_ - spent;
}

// by LeakD
void Person::leave(const InstanceRef& o, bool answer) {
    scan();
    const std::optional<Point> p = o->isDescendantOf(env_.game.get()) ? reach(o) : std::nullopt;
    if (!p || env_.expired())
        return;
    Control& c = of(o);
    c.used = true;
    if (const Named named = nameOf(o, {}); named.scope == o)
        c.label = named.text;
    const Sight before = sight();
    begin(c, "click");
    moveTo(*p);
    press();
    release();
    settle(o, answer ? 1.0 : 0.4);
    end(c, o);
    const Change change = since(before);
    if (change.left * 3 <= change.were) {
        comeBack(c, o, change);
        if (sight().controls.size() * 3 <= change.were)
            c.note = "closes the window";
    } else if (!answer && !change.fresh.empty()) {
        c.note = "opens more";
        opened(c, change, before);
        const auto refuses = [&](const InstanceRef& at) {
            const std::string text = nameOf(at, {}).text;
            return text.empty() || text == "No" || text.find("ancel") != std::string::npos;
        };
        int answers = 0;
        for (const InstanceRef& n : change.fresh)
            if (!n->isA("TextBox") && !refuses(n) && ++answers <= 3)
                leave(n, true);
    }
}

double Person::close() {
    const double spent = spent_;
    if (!gHands.move || env_.expired())
        return 0;
    static const Typed none;
    typed_ = &none;
    scan();
    std::vector<InstanceRef> last;
    for (const Item& i : items_)
        if (control(i) && rank(i) == 4)
            if (const auto c = controls_.find(i.object->id); c == controls_.end() || !c->second.used)
                last.push_back(i.object);
    closing_ = true;
    for (const InstanceRef& o : last)
        leave(o, false);
    typed_ = nullptr;
    items_.clear();
    at_.clear();
    return spent_ - spent;
}

// Discord: prostone_hel - leakd.fr
void Person::meetDrawn() {
    if (!gDrawn || env_.expired())
        return;
    std::vector<Drawn> now, then;
    gDrawn(L, now);
    if (now.empty())
        return;
    frames(3);
    gDrawn(L, then);
    for (const Drawn& d : now)
        if (d.kind == "Text" && words(d.text) && marks_.size() < 80 &&
            std::any_of(then.begin(), then.end(), [&](const Drawn& t) { return t.number == d.number && t.x == d.x && t.y == d.y; }) &&
            std::none_of(marks_.begin(), marks_.end(), [&](const Mark& m) { return m.drawn.number == d.number; })) {
            Mark mark{d, {}};
            mark.control.cls = "Drawing";
            mark.control.label = plain(d.text, false);
            marks_.push_back(std::move(mark));
        }
}

bool Person::mouseHeard() const {
    for (const auto& weak : env_.connectedSignals)
        if (const SignalRef signal = weak.lock(); signal && (signal->name == "InputBegan" || signal->name == "Button1Down" || signal->name == "Button1Up" || signal->name == "InputEnded"))
            if (const InstanceRef owner = signal->owner.lock(); owner && !owner->isA("GuiObject"))
                for (const ConnectionRef& c : signal->connections)
                    if (c->connected && c->funcRef)
                        return true;
    return false;
}

void Person::useDrawn() {
    meetDrawn();
    if (marks_.empty() || !mouseHeard())
        return;
    const auto looks = [&] {
        std::vector<Drawn> all;
        gDrawn(L, all);
        std::map<uint64_t, std::string> out;
        for (const Drawn& d : all)
            out[d.number] = d.text + d.colour + std::to_string(int(d.x)) + "," + std::to_string(int(d.y)) + "," + std::to_string(int(d.width));
        return out;
    };
    for (size_t k = 0; k < marks_.size() && k < 40 && !over(); ++k) {
        Control& c = marks_[k].control;
        const Drawn d = marks_[k].drawn;
        if (std::exchange(c.used, true))
            continue;
        const Point middle{std::floor(d.x + d.width / 2), std::floor(d.y + d.height / 2)};
        const auto click = [&](const char* how) {
            begin(c, how);
            moveTo(middle);
            press();
            release();
            settle(nullptr);
            current_ = nullptr;
        };
        const auto before = looks();
        click("click");
        const auto after = looks();
        if (after == before && c.uses.back().did.empty()) {
            c.uses.clear();
            continue;
        }
        if (over())
            return;
        click("click again");
        if (after != before && looks() == before) {
            c.kind = "toggle";
            c.value = "off";
            c.uses[0].how = "on";
            c.uses[1].how = "off";
        } else if (c.uses[0].same(c.uses[1])) {
            c.uses.pop_back();
        }
    }
}

// by LeakD - leakd.fr
Vector2 Person::aside(const Vector2& view, double& took) {
    const double spent = spent_;
    current_ = nullptr;
    settle(nullptr);
    scan();
    Vector2 out{view.x / 2, view.y / 2};
    static constexpr std::pair<double, double> kPlaces[] = {{0.5, 0.5}, {0.8, 0.5}, {0.2, 0.5}, {0.5, 0.85}, {0.9, 0.9}, {0.1, 0.9}, {0.95, 0.3}, {0.05, 0.3}};
    for (const auto& [x, y] : kPlaces) {
        const Vector2 at{float(std::floor(view.x * x)), float(std::floor(view.y * y))};
        if (std::none_of(items_.begin(), items_.end(), [&](const Item& i) {
                return i.clicks && at.x >= i.part.x && at.x <= i.part.x2 && at.y >= i.part.y + kTopBar && at.y <= i.part.y2 + kTopBar; })) {
            out = at;
            break;
        }
    }
    items_.clear();
    at_.clear();
    took += spent_ - spent;
    return out;
}

void Person::keyBegins(const std::string& key) {
    current_ = nullptr;
    if (keys_.size() >= 60)
        return;
    scan();
    inSight_ = sight().controls.size();
    keys_.push_back({key, {}, 0, {}});
    current_ = &keys_.back();
}

void Person::keyEnds() {
    Use* const use = std::exchange(current_, nullptr);
    if (!use || env_.expired())
        return;
    scan();
    const size_t now = sight().controls.size();
    if (inSight_ >= 1 && now * 3 <= inSight_)
        use->did.insert(use->did.begin(), "hides the window");
    else if (now >= 1 && inSight_ * 3 <= now)
        use->did.insert(use->did.begin(), "shows the window");
    items_.clear();
    at_.clear();
    const auto same = std::find_if(keys_.begin(), keys_.end() - 1, [&](const Use& u) { return u.how == use->how; });
    if (use->did.empty()) {
        keys_.pop_back();
    } else if (same != keys_.end() - 1) {
        for (std::string& did : use->did)
            if (std::find(same->did.begin(), same->did.end(), did) == same->did.end())
                same->did.push_back(std::move(did));
        same->more += use->more;
        keys_.pop_back();
    }
}

// leakd.fr
struct Person::Out {
    std::vector<std::pair<int, std::string>> lines;
    log::Entries::List boxes, controls;
    std::unordered_set<uint64_t> claimed, done;
    uint64_t top = 0;
    std::string title;
    size_t left = 0;
    size_t silent = 0, unused = 0, like = 0;
    size_t again = 0;
    bool drawn = false, blind = false;

    void shorten() {
        const auto kindOf = [&](size_t k) {
            const std::string& text = lines[k].second;
            return repeats::mix(repeats::hashOf(std::string_view(text).substr(0, text.find('"'))), uint64_t(lines[k].first));
        };
        const auto alone = [&](size_t k) { return k + 1 >= lines.size() || lines[k + 1].first <= lines[k].first; };
        std::vector<std::pair<int, std::string>> kept;
        std::vector<size_t> now(lines.size() + 1);
        for (size_t k = 0; k < lines.size();) {
            size_t end = k;
            const uint64_t form = formOf(lines[k].second), kind = kindOf(k);
            while (end < lines.size() && !lines[k].second.starts_with('"') && alone(end) && lines[end].first == lines[k].first && lines[end].second.find('"') != std::string::npos &&
                   (formOf(lines[end].second) == form || (lines[end].second.ends_with(": like those above") && kindOf(end) == kind)))
                ++end;
            const size_t whole = end - k > 6 ? 3 : std::max<size_t>(end - k, 1);
            for (size_t i = 0; i < whole; ++i) {
                now[k + i] = kept.size();
                kept.push_back(std::move(lines[k + i]));
            }
            if (k + whole < end) {
                std::string names;
                size_t listed = 0;
                for (size_t i = k + whole; i < end; ++i) {
                    now[i] = kept.size();
                    const std::string& text = lines[i].second;
                    const size_t from = text.find('"'), to = text.find('"', from + 1);
                    if (listed < 40 && to != std::string::npos)
                        names += (listed++ ? ", " : "") + text.substr(from, to - from + 1);
                }
                kept.emplace_back(lines[k + whole].first, "+" + std::to_string(end - k - whole) + " like these: " + names + (listed < end - k - whole ? "..." : ""));
            }
            k += whole + (end - k > whole ? end - k - whole : 0);
        }
        now[lines.size()] = kept.size();
        for (auto& [_, box] : boxes)
            for (auto& [key, value] : box.entries.edit())
                if (key.str == "n") {
                    value.number = double(now[std::min(size_t(value.number), lines.size())]);
                    value.text = std::to_string(int64_t(value.number));
                }
        lines = std::move(kept);
        if (lines.size() > kLines) {
            left += lines.size() - kLines;
            lines.resize(kLines);
        }
    }

// by Prostone
    void line(int depth, std::string text) {
        if (lines.size() < kLines * 5)
            lines.emplace_back(depth, std::move(text));
        else
            ++left;
    }
};

std::vector<uint64_t> Person::reading(const Seen& s) const {
    std::vector<uint64_t> out;
    for (uint64_t id : s.children)
        if (seen_.count(id))
            out.push_back(id);
    std::stable_sort(out.begin(), out.end(), [&](uint64_t a, uint64_t b) {
        const Seen &x = seen_.at(a), &y = seen_.at(b);
        const double u = std::round(x.y / 4), v = std::round(y.y / 4);
        return u != v ? u < v : x.x < y.x;
    });
    return out;
}

void Person::writeControl(Out& out, Control& c, int depth) {
    if (!c.label.empty()) {
        const auto name = [](std::string_view text) { return log::captureString(text.data(), text.size()); };
        log::Value one, object, index;
        object.type = log::Value::Type::Instance;
        object.id = c.id;
        object.str = object.text = c.cls;
        one.type = log::Value::Type::Table;
        one.entries = log::Entries::List{{name("o"), object}, {name("k"), name(c.kind)}, {name("w"), name(text::prefix(c.label, 80))}};
        index.type = log::Value::Type::Number;
        index.number = double(out.controls.size() + 1);
        index.text = std::to_string(out.controls.size() + 1);
        out.controls.emplace_back(std::move(index), std::move(one));
    }
    const auto seen = seen_.find(c.id);
    std::string line = c.kind == "box" ? "text box" : c.kind;
    if (!c.label.empty())
        line += " " + inQuotes(c.label);
    else if (seen != seen_.end() && !seen->second.name.empty() && seen->second.name != c.cls)
        line += " (" + std::string(text::prefix(seen->second.name, 60)) + ")";
    else if (seen == seen_.end() || seen->second.hint.empty())
        line += " (no words)";
    if (seen != seen_.end() && !seen->second.hint.empty())
        line += " (" + std::string(text::prefix(seen->second.hint, 80)) + ")";
    if (c.kind == "slider")
        line += ", " + c.range + ", at " + (c.value.empty() ? "?" : c.value);
    else if (c.kind == "toggle" && !c.value.empty())
        line += ", " + c.value;
    else if ((c.kind == "dropdown" || c.kind == "key" || c.kind == "box") && !c.value.empty())
        line += ", " + (c.kind == "key" ? c.value : inQuotes(c.value));
    std::vector<std::string> beside;
    for (const uint64_t id : c.claims)
        if (const auto s = seen_.find(id); s != seen_.end())
            out.claimed.insert(id);
    if (seen != seen_.end()) {
        std::vector<uint64_t> todo{c.id};
        for (size_t k = 0; k < todo.size() && k < 60; ++k) {
            const Seen& s = seen_.at(todo[k]);
            if (s.read() && !s.text.empty() && s.cls && std::string_view(s.cls->name) != "TextBox" && words(s.text) && s.text != c.label && s.text != c.value && !out.claimed.count(todo[k]) &&
                beside.size() < 3 && std::find(beside.begin(), beside.end(), inQuotes(s.text)) == beside.end() && !c.opens)
                beside.push_back(inQuotes(s.text));
            out.claimed.insert(todo[k]);
            for (const uint64_t child : reading(s))
                if (const auto inner = controls_.find(child); inner == controls_.end() || inner->second.option)
                    todo.push_back(child);
        }
    }
    if (!beside.empty() && c.kind != "dropdown")
        line += " -- " + joined(beside, ", ");
    if (!c.options.empty())
        line += ": " + [&] {
            std::vector<std::string> names;
            for (const std::string& option : c.options)
                names.push_back(inQuotes(option));
            return joined(names, ", ");
        }() + (c.allOptions > c.options.size() ? ", +" + std::to_string(c.allOptions - c.options.size()) + " more" : "");
    if (!c.note.empty())
        line += " (" + c.note + ")";
    const auto saidOf = [](const Use& u) {
        const std::vector<std::string> first(u.did.begin(), u.did.begin() + ptrdiff_t(std::min(u.did.size(), kDid)));
        const size_t more = u.more + u.did.size() - first.size();
        return joined(first, "; ") + (more ? "; +" + std::to_string(more) + " more" : "");
    };
    std::vector<const Use*> told;
    for (const Use& u : c.uses)
        if (!u.did.empty())
            told.push_back(&u);
    if (c.uses.empty() && c.kind != "tab" && c.note.empty()) {
        out.line(depth, line + (stopped_ ? " (not used: no time left)" : seen != seen_.end() && !seen->second.drawn ? " (not used: out of sight)" : " (not used)"));
        return;
    }
    if (told.empty()) {
        out.line(depth, line + (c.kind == "tab" || !c.note.empty() || !c.options.empty() ? "" : ": nothing seen"));
        return;
    }
    if (told.size() == 1 && (told[0]->how.starts_with("click") || told[0]->how == "run") && line.size() + saidOf(*told[0]).size() < 160) {
        out.line(depth, line + ": " + saidOf(*told[0]));
        return;
    }
    out.line(depth, line);
    for (const Use* u : told)
        out.line(depth + 1, u->how + ": " + saidOf(*u));
}

// made by Prostone - leakd.fr
size_t Person::controlsIn(uint64_t id, int depth) const {
    const auto it = seen_.find(id);
    if (it == seen_.end() || depth > 60)
        return 0;
    const auto c = controls_.find(id);
    size_t n = c != controls_.end() ? !c->second.option && !it->second.area : it->second.clicks && !it->second.area;
    for (uint64_t child : it->second.children)
        n += controlsIn(child, depth + 1);
    return n;
}

size_t Person::weigh(uint64_t id, int depth) const {
    const auto it = seen_.find(id);
    if (it == seen_.end() || depth > 60)
        return 0;
    const Seen& s = it->second;
    if (const auto c = controls_.find(id); c != controls_.end() ? !c->second.option && (!s.area || told(c->second)) : s.clicks && !s.area)
        return 1;
    size_t n = s.read() && words(s.text) ? 1 : 0;
    for (uint64_t child : s.children)
        n += weigh(child, depth + 1);
    return n;
}

void Person::write(Out& out, uint64_t id, int depth) {
    const auto it = seen_.find(id);
    if (it == seen_.end() || depth > 40 || !out.done.insert(id).second)
        return;
    const Seen& s = it->second;
    if (s.drawn && !s.layer && !out.blind && out.boxes.size() < 400 && (!s.colour.empty() || !s.text.empty())) {
        const auto number = [](double v) {
            log::Value n;
            n.type = log::Value::Type::Number;
            n.number = std::round(v);
            n.text = std::to_string(int64_t(std::clamp(n.number, -1e9, 1e9)));
            return n;
        };
        const auto name = [](std::string_view text) { return log::captureString(text.data(), text.size()); };
        log::Value box;
        box.type = log::Value::Type::Table;
        log::Entries::List list;
        list.emplace_back(name("x"), number(s.r.x));
        list.emplace_back(name("y"), number(s.r.y));
        list.emplace_back(name("w"), number(s.r.width));
        list.emplace_back(name("h"), number(s.r.height));
        if (!s.colour.empty())
            list.emplace_back(name("c"), name(s.colour));
        if (!s.text.empty())
            list.emplace_back(name("t"), name(text::prefix(s.text, 60)));
        list.emplace_back(name("n"), number(double(out.lines.size())));
        box.entries = std::move(list);
        out.boxes.emplace_back(number(double(out.boxes.size() + 1)), std::move(box));
    }
    const auto known = controls_.find(id);
    if (known != controls_.end() && known->second.option) {
        for (uint64_t child : reading(s))
            if (controlsIn(child, 0))
                write(out, child, depth);
        return;
    }
    if (known != controls_.end() ? !s.area || told(known->second) : s.clicks && !s.area) {
        Control unused;
        if (known == controls_.end()) {
            unused.id = id;
            unused.cls = s.cls ? s.cls->name : "";
            if (unused.cls == "TextBox")
                unused.kind = "box";
            std::vector<uint64_t> todo{id};
            for (size_t k = 0; k < todo.size() && k < 40 && unused.label.empty(); ++k)
                if (const auto in = seen_.find(todo[k]); in != seen_.end()) {
                    if (words(in->second.text) && unused.kind != "box")
                        unused.label = in->second.text;
                    todo.insert(todo.end(), in->second.children.begin(), in->second.children.end());
                }
        }
        Control& c = known == controls_.end() ? unused : known->second;
        if (c.kind == "button" && c.label.empty() && c.note.empty() && c.options.empty() && !c.opens &&
            std::all_of(c.uses.begin(), c.uses.end(), [](const Use& u) { return u.did.empty(); })) {
            size_t within = 0;
            for (uint64_t child : reading(s))
                within += weigh(child, 0);
            if (!within)
                ++(c.uses.empty() ? out.unused : out.silent);
            for (uint64_t child : reading(s))
                write(out, child, depth);
            return;
        }
        if (c.again) {
            ++out.again;
            return;
        }
        if (c.alike && c.label.empty() && c.kind != "box") {
            ++out.like;
            return;
        }
        if (c.alike) {
            out.line(depth, (c.kind == "box" ? "text box " : c.kind + " ") + (c.label.empty() ? "(no words)" : inQuotes(c.label)) + ": like those above");
            return;
        }
        writeControl(out, c, depth);
        if (c.opens)
            if (const auto page = seen_.find(c.opens); page != seen_.end() && !out.done.count(c.opens)) {
                out.done.insert(c.opens);
                const bool blind = std::exchange(out.blind, out.blind || out.drawn);
                for (uint64_t child : reading(page->second))
                    write(out, child, depth + 1);
                out.blind = blind;
                out.drawn = true;
            }
        for (uint64_t child : reading(s))
            if (weigh(child, 0) && (!out.claimed.count(child) || controls_.count(child)))
                write(out, child, depth + 1);
        return;
    }
    if (const auto tab = pages_.find(id); tab != pages_.end() && controls_.count(tab->second)) {
        out.done.erase(id);
        return;
    }
    int inner = depth;
    if (s.read() && words(s.text) && !out.claimed.count(id)) {
        if (out.title.empty() && (out.lines.empty() || (out.lines.size() < 5 && std::all_of(out.lines.begin(), out.lines.end(), [](const auto& l) {
                return l.first > 1 || l.second.find('"') == std::string::npos; }))))
            out.title = s.text;
        else
            out.line(depth, inQuotes(s.text) + [&] {
                std::string before;
                for (size_t k = s.said.size() > 2 ? s.said.size() - 2 : 0; k < s.said.size(); ++k)
                    before += (before.empty() ? " (before: " : ", ") + inQuotes(text::prefix(s.said[k], 60));
                return before.empty() ? before : before + ")";
            }());
    }
    const std::vector<uint64_t> kids = reading(s);
    const size_t from = out.lines.size();
    for (uint64_t child : kids)
        write(out, child, inner);
    if (id != out.top && s.children.size() > 1 && out.lines.size() > from + 1 && out.lines[from].second.starts_with('"') && out.lines[from].first == depth &&
        std::any_of(out.lines.begin() + ptrdiff_t(from) + 1, out.lines.end(), [](const auto& l) { return !l.second.starts_with('"'); }))
        for (size_t k = from + 1; k < out.lines.size(); ++k)
            ++out.lines[k].first;
}

// LeakD Env Logger
void Person::showGone() {
    std::unordered_set<std::string> known;
    for (const auto& [id, s] : seen_)
        if (!s.text.empty())
            known.insert(s.text);
    std::vector<std::pair<const Glimpse*, std::string>> lines;
    for (const Glimpse& g : glimpses_) {
        if (!g.gone || seen_.count(g.id))
            continue;
        std::string text;
        for (const std::string& said : g.said)
            if (known.insert(said).second)
                text += (text.empty() ? "" : g.id ? ", then " : ", ") + inQuotes(said);
        if (text.empty())
            continue;
        if (!lines.empty() && std::abs(lines.back().first->from - g.from) < 0.5 && std::abs(lines.back().first->to - g.to) < 0.5 && lines.back().second.size() + text.size() < 300)
            lines.back().second += ", " + text;
        else
            lines.emplace_back(&g, std::move(text));
    }
    if (lines.empty())
        return;
    const auto say = [&](std::string message) {
        log::Event e;
        e.kind = log::Kind::Window;
        e.message = std::move(message);
        logEvent(L, std::move(e));
    };
    say("shown for a while");
    constexpr size_t kLines = 40;
    for (size_t i = 0; i < lines.size() && i < kLines; ++i) {
        char at[40];
        std::snprintf(at, sizeof(at), "  %.1f s: ", lines[i].first->from);
        say(at + lines[i].second);
    }
    if (lines.size() > kLines)
        say("  +" + std::to_string(lines.size() - kLines) + " more");
}

void Person::tidy() {
    const auto may = [](const std::string& did) {
        for (std::string_view told : {"print ", "warn ", "error ", "text ", "shows ", "opens ", "looks ", "hides "})
            if (did.starts_with(told))
                return false;
        return did.find("http") == std::string::npos && !repeats::tells("CALL " + did);
    };
    const auto shape = [](const std::string& did) { return repeats::shapeOf(did).bare; };
    std::unordered_map<uint64_t, std::unordered_set<uint64_t>> by;
    size_t telling = 0;
    for (auto& [id, c] : controls_) {
        if (std::any_of(c.uses.begin(), c.uses.end(), [](const Use& u) { return u.how != "run"; }))
            std::erase_if(c.uses, [](const Use& u) { return u.how == "run"; });
        bool any = false;
        for (const Use& u : c.uses)
            for (const std::string& did : u.did)
                if (may(did))
                    any = true, by[shape(did)].insert(id);
        telling += any;
    }
    const auto upkeep = [&](const std::string& did) {
        if (!may(did))
            return false;
        const auto n = by.find(shape(did));
        return n != by.end() && n->second.size() >= 3 && n->second.size() * 3 >= telling;
    };
    for (auto& [id, c] : controls_) {
        for (Use& u : c.uses) {
            std::erase_if(u.did, upkeep);
            if (c.kind == "key")
                for (std::string& did : u.did)
                    if (did.find("UserInputService.InputBegan:Connect(") != std::string::npos)
                        did = "waits for a key";
        }
        for (size_t k = 1; k < c.uses.size();)
            if (c.uses[k].how == c.uses[k - 1].how && c.uses[k].did == c.uses[k - 1].did)
                c.uses.erase(c.uses.begin() + ptrdiff_t(k));
            else
                ++k;
        std::vector<uint64_t> todo{id};
        for (size_t k = 0; k < todo.size() && k < 40 && c.label.empty(); ++k)
            if (const auto in = seen_.find(todo[k]); in != seen_.end() && (!k || !controls_.count(todo[k]))) {
                if (words(in->second.text) && c.kind != "box" && c.cls != "TextBox")
                    c.label = in->second.text;
                todo.insert(todo.end(), in->second.children.begin(), in->second.children.end());
            }
    }
    for (const auto& [from, by] : unclaimed_)
        if (const auto c = controls_.find(by); c != controls_.end())
            firstTab(c->second, from);
    const auto up = [&](uint64_t id) {
        const auto s = seen_.find(id);
        return s == seen_.end() ? 0 : s->second.parent;
    };
    for (auto& [id, c] : controls_)
        if (c.opens && c.kind == "tab" &&
            std::none_of(controls_.begin(), controls_.end(), [&, id = id](const auto& other) {
                return other.first != id && other.second.opens && (up(other.first) == up(id) || (up(up(id)) && up(up(other.first)) == up(up(id))));
            })) {
            c.kind = "button";
            if (c.note.empty())
                c.note = "opens";
        }
    for (Use& key : keys_)
        std::erase_if(key.did, upkeep);
    const auto formed = [](const std::vector<std::string>& did) {
        uint64_t h = 1;
        for (std::string each : did) {
            for (const auto& [word, with] : {std::pair{"false", "?"}, std::pair{"true", "?"}})
                for (size_t at = each.find(word); at != std::string::npos; at = each.find(word))
                    each.replace(at, std::string_view(word).size(), with);
            h = repeats::mix(h, formOf(each));
        }
        return h;
    };
    std::erase_if(keys_, [&](const Use& key) {
        if (key.did.empty())
            return true;
        for (auto& [_, c] : controls_)
            for (size_t k = 0; c.kind == "key" && k < c.uses.size(); ++k)
                if (c.uses[k].how == key.how + " pressed" && formed(c.uses[k].did) == formed(key.did)) {
                    if (c.uses[k].did != key.did && std::none_of(c.uses.begin(), c.uses.end(), [&](const Use& u) { return u.did == key.did; }))
                        c.uses.insert(c.uses.begin() + ptrdiff_t(k) + 1, {key.how + " again", key.did, key.more, {}});
                    return true;
                }
        return false;
    });
}

// by LeakD
bool Person::touched(uint64_t id, std::vector<std::string>& names, int depth) const {
    const auto s = seen_.find(id);
    if (s == seen_.end() || depth > 60)
        return false;
    const auto c = controls_.find(id);
    if (c != controls_.end() && !c->second.uses.empty())
        return true;
    if (c != controls_.end() ? !c->second.option : s->second.clicks && !s->second.area) {
        std::string name = c != controls_.end() ? c->second.label : std::string();
        std::vector<uint64_t> in{id};
        for (size_t k = 0; k < in.size() && k < 40 && !words(name); ++k)
            if (const auto at = seen_.find(in[k]); at != seen_.end()) {
                name = at->second.text;
                in.insert(in.end(), at->second.children.begin(), at->second.children.end());
            }
        if (words(name) && names.size() < 12)
            names.push_back(inQuotes(name));
    }
    return std::any_of(s->second.children.begin(), s->second.children.end(), [&](uint64_t child) { return touched(child, names, depth + 1); });
}

void Person::show() {
    current_ = nullptr;
    if (!env_.expired()) {
        if (nextGlance_ < HUGE_VAL)
            glance(heardAt_);
        scan();
        if (const InstanceRef world = services::getService(env_, "Workspace")) {
            std::vector<InstanceRef> all;
            world->collectDescendants(all);
            for (const InstanceRef& o : all)
                if (o->isA("LayerCollector") && ours(*o) && flag(*o, "Enabled"))
                    look(o, 0, Box{-1e5, -1e5, 1e5, 1e5}, 0, true);
        }
    }
    items_.clear();
    at_.clear();
    showGone();
    std::erase_if(controls_, [&](const auto& known) {
        const Control& c = known.second;
        const auto s = seen_.find(c.id);
        const bool heading = c.used && c.cls == "TextLabel" && c.kind == "button" && c.note.empty() && !c.opens && !c.option && c.options.empty() && !told(c) && s != seen_.end();
        if (heading)
            s->second.clicks = false;
        return heading;
    });
    for (auto& [id, c] : controls_)
        if (c.kind == "toggle")
            for (Use& use : c.uses)
                if (use.did.size() == 1 && use.did[0] == "looks different")
                    use.did.clear();
    std::unordered_set<uint64_t> claimed;
    std::map<uint64_t, std::set<Control*>> wanted;
    for (auto& [id, c] : controls_)
        for (uint64_t text : c.claims)
            wanted[text].insert(&c);
    const auto above = [&](uint64_t control, uint64_t text) {
        int up = 0;
        for (uint64_t at = text; at && up < 60; ++up) {
            if (at == control)
                return up;
            const auto s = seen_.find(at);
            at = s == seen_.end() ? 0 : s->second.parent;
        }
        return -1;
    };
    const auto acts = [](const Control& c) { return c.kind != "button" || std::any_of(c.uses.begin(), c.uses.end(), [](const Use& u) { return !u.did.empty(); }); };
    for (auto& [text, by] : wanted) {
        Control* owner = by.size() == 1 ? *by.begin() : nullptr;
        int least = 60;
        for (Control* c : by)
            if (const int up = owner ? -1 : above(c->id, text); up >= 0 && up < least)
                least = up, owner = c;
        if (!owner && std::count_if(by.begin(), by.end(), [&](const Control* c) { return acts(*c); }) == 1)
            owner = *std::find_if(by.begin(), by.end(), [&](const Control* c) { return acts(*c); });
        if (owner)
            claimed.insert(text);
        for (Control* c : by)
            if (c != owner) {
                if (c->named == text)
                    c->label.clear();
                std::erase(c->claims, text);
            }
    }
    tidy();
    struct Panel {
        uint64_t id;
        std::string where;
    };
    std::vector<Panel> panels;
    const std::function<void(uint64_t, const std::string&, int)> open = [&](uint64_t id, const std::string& where, int depth) {
        const Seen& s = seen_.at(id);
        const bool sheet = s.layer || (depth < 4 && s.colour.empty() && s.text.empty() && !controls_.count(id) && s.r.width > 1500 && s.r.height > 700);
        size_t direct = 0;
        for (uint64_t child : s.children)
            if (const auto c = seen_.find(child); c != seen_.end())
                direct += (!c->second.area && (controls_.count(child) || c->second.clicks)) || !c->second.text.empty();
        if (!sheet || direct) {
            panels.push_back({id, where});
            return;
        }
        for (uint64_t child : reading(s))
            open(child, where, depth + 1);
    };
    for (uint64_t top : tops_)
        if (const auto s = seen_.find(top); s != seen_.end())
            open(top, std::string(s->second.cls ? s->second.cls->name : "ScreenGui") + (s->second.name.empty() || (s->second.cls && s->second.name == s->second.cls->name) ? "" : " " + inQuotes(s->second.name)), 0);
    std::map<std::string, size_t> alike;
    std::unordered_map<uint64_t, int> shown;
    size_t more = 0, remade = 0;
    std::vector<std::string> closed;
    std::vector<std::pair<const Panel*, std::vector<std::string>>> unused;
    std::unordered_set<std::string> usedIn;
    for (const Panel& panel : panels)
        if (std::vector<std::string> names; touched(panel.id, names))
            usedIn.insert(panel.where);
        else
            unused.emplace_back(&panel, std::move(names));
    std::unordered_set<uint64_t> left;
    for (const auto& [panel, names] : unused) {
        if (names.empty() || names.size() > 10 || seen_.at(panel->id).layer || !usedIn.count(panel->where))
            continue;
        left.insert(panel->id);
        const auto by = openedBy_.find(panel->id);
        const auto c = by == openedBy_.end() ? controls_.end() : controls_.find(by->second);
        if (c == controls_.end() || c->second.uses.empty()) {
            closed.push_back(joined(names, ", "));
            continue;
        }
        if (std::none_of(c->second.uses.begin(), c->second.uses.end(), [](const Use& u) { return !u.did.empty() && u.did[0].starts_with("opens "); }))
            c->second.uses.front().did.insert(c->second.uses.front().did.begin(), "opens " + joined(names, ", "));
        if (c->second.note == "opens more")
            c->second.note.clear();
    }
    for (const Panel& panel : panels) {
        if (left.count(panel.id))
            continue;
        Out out;
        out.claimed = claimed;
        out.top = panel.id;
        write(out, panel.id, 1);
        if (out.again && out.lines.empty()) {
            ++remade;
            continue;
        }
        if (out.lines.empty() && out.title.empty())
            continue;
        const auto silent = [&](size_t n, const char* what) {
            if (n)
                out.line(1, "+" + std::to_string(n) + (n == 1 ? " button" : " buttons") + " without words" + what);
        };
        silent(out.silent, ": nothing seen");
        silent(out.unused, ", not used");
        silent(out.like, ", like those above");
        out.shorten();
        const Seen& s = seen_.at(panel.id);
        const bool spatial = panel.where.starts_with("BillboardGui") || panel.where.starts_with("SurfaceGui");
        if (spatial && ++alike[panel.where + std::to_string(out.lines.size())] > 3) {
            ++more;
            continue;
        }
        if (!spatial) {
            std::string whole = panel.where + '\n' + out.title;
            for (const auto& [depth, text] : out.lines)
                whole += '\n' + text;
            if (++shown[repeats::shapeOf(whole).bare] > 3) {
                ++remade;
                continue;
            }
        }
        log::Event head;
        head.kind = log::Kind::Window;
        head.target = out.title;
        head.member = panel.where;
        head.message = (out.title.empty() ? "" : inQuotes(out.title) + " in ") + panel.where;
        if (s.r.width >= 1 && !s.layer)
            head.message += ", " + std::to_string(int(std::round(s.r.width))) + "x" + std::to_string(int(std::round(s.r.height)));
        if (const auto by = openedBy_.find(panel.id); by != openedBy_.end())
            if (const auto c = controls_.find(by->second); c != controls_.end() && !c->second.label.empty())
                head.message += ", opened by " + inQuotes(c->second.label);
        log::Value drawing;
        drawing.type = log::Value::Type::Table;
        drawing.entries = std::move(out.boxes);
        head.args.push_back(std::move(drawing));
        log::Value controls;
        controls.type = log::Value::Type::Table;
        controls.entries = std::move(out.controls);
        head.args.push_back(std::move(controls));
        logEvent(L, std::move(head));
        for (const auto& [depth, text] : out.lines) {
            log::Event e;
            e.kind = log::Kind::Window;
            e.message = std::string(size_t(std::clamp(depth, 1, 20)) * 2, ' ') + text;
            logEvent(L, std::move(e));
        }
        if (out.left) {
            log::Event e;
            e.kind = log::Kind::Window;
            e.message = "  +" + std::to_string(out.left) + " more lines";
            logEvent(L, std::move(e));
        }
    }
    const auto say = [&](std::string message) {
        log::Event e;
        e.kind = log::Kind::Window;
        e.message = std::move(message);
        logEvent(L, std::move(e));
    };
    if (more)
        say("+" + std::to_string(more) + " more in the world, like those above");
    if (remade)
        say("+" + std::to_string(remade) + (remade == 1 ? " more window" : " more windows") + " like those above");
    if (!closed.empty())
        say("other menus, not used: " + joined(closed, "; "));
    if (marks_.empty())
        meetDrawn();
    if (!marks_.empty())
        say("drawn on the screen (Drawing)");
    Out drawn;
    for (Mark& mark : marks_)
        if (mark.control.uses.empty())
            drawn.line(1, inQuotes(mark.control.label));
        else
            writeControl(drawn, mark.control, 1);
    for (const auto& [depth, text] : drawn.lines)
        say(std::string(size_t(depth) * 2, ' ') + text);
    if (!keys_.empty())
        say("keys");
    for (const Use& key : keys_)
        say("  key " + key.how + ": " + joined(key.did, "; ") + (key.more ? "; +" + std::to_string(key.more) + " more" : ""));
}

// Discord: prostone_hel - leakd.fr
Person& personOf(Env& env) {
    if (!env.person)
        env.person = std::make_shared<Person>(env);
    return *static_cast<Person*>(env.person.get());
}

void listen(lua_State* thread, const log::Event& event) {
    if (const auto& person = envOf(thread).person)
        static_cast<Person*>(person.get())->hear(thread, event);
}

}

void watch(Env& env) {
    env.person = std::make_shared<Person>(env);
    heard = listen;
}

double use(Env& env, const Typed& typed) { return personOf(env).use(typed); }
double close(Env& env) { return personOf(env).close(); }

Vector2 aside(Env& env, const Vector2& view, double& took) { return personOf(env).aside(view, took); }
bool isLast(Env& env, const Instance& o) { return personOf(env).isLast(o); }
void keyBegins(Env& env, const std::string& key) { personOf(env).keyBegins(key); }
void keyEnds(Env& env) { personOf(env).keyEnds(); }

void show(Env& env) {
    heard = nullptr;
    personOf(env).show();
}

}
}
