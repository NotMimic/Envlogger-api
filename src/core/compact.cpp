// LeakD Env Logger - by Prostone - leakd.fr
#include "core/compact.h"

#include "api/api_db.h"
#include "core/hooked.h"
#include "core/inner.h"
#include "core/library_work.h"
#include "core/repeats.h"

#include <cstring>
#include <map>

namespace rbx::log {
namespace {

using namespace repeats;

bool uiClass(std::string_view name) {
    const api::Class* cls = api::findClass(name);
    return cls && (cls->isA("GuiBase") || cls->isA("UIBase"));
}

std::string shownValue(std::string_view line, size_t most = 80) {
    size_t at = line.find(" = ");
    if (at == std::string_view::npos)
        return {};
    line.remove_prefix(at + 3);
    while (!line.empty() && line.back() == '\n')
        line.remove_suffix(1);
    if (line.ends_with(" [explorer]"))
        line.remove_suffix(11);
    return std::string(text::prefix(line, most)) + (line.size() > most ? "..." : "");
}

class UiTree {
public:
    explicit UiTree(Told& told) : told_(told) {}

    bool handler(const Event& e) const {
        return open() && handler_ ? true : e.kind == Kind::Enter && !e.synthetic && (open() ? !synthetic_ : handlers_.count(e.callbackId) != 0) && setOff(e.target);
    }

    bool add(const Event& e, const std::string& line, std::vector<std::string>& passed) {
        if (handler(e) && (e.kind == Kind::Enter || (e.kind == Kind::Leave && !e.failed && e.results.empty()))) {
            if (open() && stampOf(line) != stampOf(lines_[0]) && !handler_)
                flush(passed);
            handler_ += e.kind == Kind::Enter ? 1 : -1;
            runs_ += e.kind == Kind::Enter;
            return gather(line, passed);
        }
        if (open() && aside(e))
            return gather(line, passed);
        if (open() && beside(e) && stampOf(line) == stampOf(lines_[0])) {
            if (handler_)
                return gather(line, passed);
            lines_.push_back(line);
            gathered_.push_back(false);
            if (++looked_ >= kLooked || lines_.size() >= kLines)
                flush(passed);
            return true;
        }
        const bool creates = creation(e);
        const bool changes = e.kind == Kind::Set && !e.failed && e.receiver.id && known_.count(e.receiver.id);
        if (!lines_.empty() && e.scope != scope_ && !handler_)
            flush(passed);
        if (lines_.empty() ? !creates && !changes : !creates && !about(e) && !quiet(e)) {
            flush(passed);
            return false;
        }
        if (lines_.empty()) {
            scope_ = e.scope;
            synthetic_ = e.synthetic;
        }
        lines_.push_back(line);
        if (creates || about(e)) {
            record(e, line);
            gathered_.push_back(true);
            ++writes_;
            looked_ = 0;
        } else {
            if (e.kind == Kind::Call && e.results.size() == 1 && e.results[0].type == Value::Type::Signal)
                signals_[e.results[0].text] = e.receiver;
            gathered_.push_back(handler_ > 0);
            ++looked_;
        }
        if (lines_.size() >= kLines || nodes_.size() >= kNodes || looked_ >= kLooked)
            flush(passed);
        return true;
    }

// made by Prostone - leakd.fr
    void flush(std::vector<std::string>& passed) {
        if (lines_.empty())
            return;
        const size_t ui = lines_.size() - looked_;
        if (created_ >= 3 || (writes_ >= 8 && writes_ >= 2 * nodes_.size())) {
            for (size_t i = 0; i < ui; ++i)
                if (!gathered_[i])
                    passed.push_back(std::move(lines_[i]));
                else
                    told_.done(lines_[i]);
            render(passed);
            passed.insert(passed.end(), lines_.begin() + ptrdiff_t(ui), lines_.end());
        } else {
            for (size_t i = 0; i < lines_.size(); ++i)
                if (i + 1 < lines_.size() && runs_ && content(lines_[i]).starts_with("ENTER #") && content(lines_[i + 1]).starts_with("LEAVE #"))
                    passed.push_back(CallbackRuns::atOnce(lines_[i++]));
                else
                    passed.push_back(std::move(lines_[i]));
        }
        lines_.clear();
        gathered_.clear();
        nodes_.clear();
        order_.clear();
        signals_.clear();
        created_ = writes_ = looked_ = runs_ = measured_ = 0;
        handler_ = 0;
        scope_ = 0;
        synthetic_ = false;
    }

private:
    static constexpr size_t kLines = 40'000;
    static constexpr size_t kNodes = 4000;
    static constexpr size_t kLooked = 256;
    static constexpr size_t kProperties = 6;
    static constexpr size_t kKnown = 100'000;
    static constexpr size_t kControl = 4, kExamples = 3;
    static constexpr size_t kAlike = 2, kAlikeLines = 40;

    struct Node {
        std::string cls, name, path, parentPath, stamp;
        uint64_t parent = 0;
        bool created = false, drawing = false;
        bool member = false;
        std::vector<std::pair<std::string, std::string>> properties;
        std::vector<std::string> connections;
    };

// LeakD Env Logger
    bool open() const { return !lines_.empty(); }

    static bool setOff(std::string_view target) {
        if (target.ends_with("\"]"))
            return target.find("[\"Changed:") != std::string_view::npos || target.find("[\"AttributeChanged:") != std::string_view::npos;
        for (std::string_view name : {".DescendantAdded", ".DescendantRemoving", ".ChildAdded", ".ChildRemoved", ".AncestryChanged", ".Destroying", ".Changed", ".AttributeChanged"})
            if (target.ends_with(name))
                return true;
        return false;
    }

    bool beside(const Event& e) const {
        if ((e.scope != scope_ && !handler_) || e.failed)
            return false;
        return (e.kind == Kind::Connect && !signals_.count(e.receiver.text)) ||
               (e.kind == Kind::Call && (e.target == "task.defer" || e.target == "task.delay" || (e.member == "Create" && e.receiver.str == "TweenService") || (e.member == "Play" && e.receiver.str == "Tween")));
    }

    bool gather(const std::string& line, std::vector<std::string>& passed) {
        lines_.push_back(line);
        gathered_.push_back(true);
        if (lines_.size() >= kLines)
            flush(passed);
        return true;
    }

    bool aside(const Event& e) {
        static constexpr std::string_view kMeasure = "GetTextBoundsParams";
        if (e.failed || (e.scope != scope_ && !handler_))
            return false;
        if (e.kind == Kind::Call && e.member == "GetTextBoundsAsync") {
            ++measured_;
            return true;
        }
        return e.receiver.str == kMeasure ? e.kind == Kind::Set || e.kind == Kind::Get || e.member == "Destroy"
                                          : e.kind == Kind::Call && e.target == "Instance.new" && e.results.size() == 1 && e.results[0].str == kMeasure;
    }

    static bool drawing(const Event& e) {
        return e.kind == Kind::Call && !e.failed && e.target == "Drawing.new" && e.results.size() == 1 && e.results[0].id;
    }

    static bool attribute(const Event& e) {
        return e.kind == Kind::Call && !e.failed && (e.member == "SetAttribute" || e.member == "AddTag") && !e.args.empty() &&
               e.receiver.type == Value::Type::Instance && uiClass(e.receiver.str);
    }

// by LeakD
    static bool quiet(const Event& e) {
        return !e.failed && (e.kind == Kind::Get || (e.kind == Kind::Call && onlyLooks(e.member)));
    }

    static bool creation(const Event& e) {
        return drawing(e) ||
               (e.kind == Kind::Call && !e.failed && e.results.size() == 1 && e.results[0].type == Value::Type::Instance &&
                   e.results[0].id && (e.target == "Instance.new" || e.member == "Clone") && uiClass(e.results[0].str));
    }

    bool about(const Event& e) const {
        switch (e.kind) {
        case Kind::Set:
        case Kind::Get:
            return !e.failed && ((e.receiver.type == Value::Type::Instance && uiClass(e.receiver.str)) ||
                                    (e.receiver.type == Value::Type::Userdata && known_.count(e.receiver.id)));
        case Kind::Connect: return signals_.count(e.receiver.text) != 0 && e.callbackId;
        case Kind::Call: return attribute(e);
        default: return false;
        }
    }

    Node& node(const Value& object) {
        auto [it, added] = nodes_.try_emplace(object.id);
        if (added) {
            it->second.cls = object.str;
            it->second.path = object.text;
            it->second.drawing = object.type == Value::Type::Userdata;
            order_.push_back(object.id);
        } else if (it->second.drawing) {
            it->second.path = object.text;
        }
        return it->second;
    }

    void record(const Event& e, const std::string& line) {
        if (creation(e)) {
            Node& n = node(e.results[0]);
            n.created = n.member = true;
            n.stamp = stampOf(line);
            ++created_;
            if (known_.size() < kKnown)
                known_.insert(e.results[0].id);
            if (n.drawing) {
                n.cls = e.args.empty() ? std::string() : e.args[0].str.substr(0, 32);
                return;
            }
            if (e.target == "Instance.new" && e.args.size() > 1 && e.args[1].type == Value::Type::Instance) {
                n.parent = e.args[1].id;
                n.parentPath = e.args[1].text;
            }
            return;
        }
        if (attribute(e)) {
            Node& n = node(e.receiver);
            if (n.stamp.empty())
                n.stamp = stampOf(line);
            const bool tag = e.member == "AddTag";
            n.properties.emplace_back(tag ? "tag" : "attribute " + std::string(text::prefix(e.args[0].str, 60)),
                std::string(text::prefix(tag ? e.args[0].text : e.args.size() > 1 ? e.args[1].text : "nil", 80)));
            return;
        }
        if (e.kind == Kind::Get) {
            if (!e.results.empty() && e.results[0].type == Value::Type::Signal)
                signals_[e.results[0].text] = e.receiver;
            return;
        }
        if (e.kind == Kind::Connect) {
            const Value& owner = signals_[e.receiver.text];
            std::string_view signal = e.receiver.text;
            if (const size_t quoted = signal.rfind("[\"Changed:"); quoted != std::string_view::npos && signal.ends_with("\"]"))
                signal = signal.substr(quoted + 2, signal.size() - quoted - 4);
            else
                signal.remove_prefix(std::min(signal.size(), signal.rfind('.') + 1));
            Node& n = node(owner);
            if (n.stamp.empty())
                n.stamp = stampOf(line);
            n.connections.push_back(std::string(signal) + " -> #" + std::to_string(e.callbackId));
            if (handlers_.size() < kKnown)
                handlers_.insert(e.callbackId);
            return;
        }
        Node& n = node(e.receiver);
        if (n.stamp.empty())
            n.stamp = stampOf(line);
        static const Value kNone;
        const Value& v = e.args.empty() ? kNone : e.args[0];
        if (e.member == "Name" && v.type == Value::Type::String) {
            n.name = shownValue(line);
        } else if (e.member == "Parent") {
            n.parent = v.type == Value::Type::Instance ? v.id : 0;
            n.parentPath = v.type == Value::Type::Instance ? v.text : std::string();
            n.member = n.created || (n.parent && known_.count(e.receiver.id));
        } else {
            const bool text = isText(e.member);
            std::string value = shownValue(line, text ? 1000 : 80);
            auto found = std::find_if(n.properties.begin(), n.properties.end(), [&](const auto& p) { return p.first == e.member; });
            if (found != n.properties.end() && text && found->second != value && found->second != "\"\"")
                found->second += ", then " + value;
            else if (found != n.properties.end())
                found->second = std::move(value);
            else
                n.properties.emplace_back(e.member, std::move(value));
        }
    }

// Discord: prostone_hel - leakd.fr
    static bool isText(std::string_view property) { return property == "Text" || property == "PlaceholderText" || property == "Title"; }

    static std::string details(const Node& n) {
        std::vector<const std::pair<std::string, std::string>*> ordered;
        for (const char* first : {"Text", "PlaceholderText", "Title", "Image", "Visible"})
            for (const auto& p : n.properties)
                if (p.first == first)
                    ordered.push_back(&p);
        for (const auto& p : n.properties)
            if (!isText(p.first) && p.first != "Image" && p.first != "Visible")
                ordered.push_back(&p);
        std::string out;
        for (size_t i = 0; i < ordered.size() && i < kProperties; ++i)
            out += (i ? ", " : "") + ordered[i]->first + "=" + ordered[i]->second;
        if (ordered.size() > kProperties)
            out += ", +" + std::to_string(ordered.size() - kProperties) + " more";
        for (const std::string& connection : n.connections)
            out += (out.empty() ? "on " : "; on ") + connection;
        return out.empty() ? out : ": " + out;
    }

    static std::string title(const Node& n) {
        if (n.drawing)
            return n.path.starts_with("Drawing_") ? n.path : "Drawing " + n.cls;
        std::string out = n.cls;
        if (!n.name.empty())
            out += " " + n.name;
        else if (!n.created && n.path != n.cls)
            out += " " + std::string(text::prefix(n.path, 200));
        return out;
    }

    void render(std::vector<std::string>& passed) {
        std::string lead = " UI " + (scope_ ? "#" + std::to_string(scope_) + " " : std::string());
        std::string tail = synthetic_ ? " [explorer]\n" : "\n";
        std::map<uint64_t, std::vector<uint64_t>> children;
        std::vector<uint64_t> roots;
        for (uint64_t id : order_) {
            const Node& n = nodes_[id];
            if (!n.member)
                continue;
            auto parent = nodes_.find(n.parent);
            if (n.parent != id && parent != nodes_.end() && parent->second.member)
                children[n.parent].push_back(id);
            else
                roots.push_back(id);
        }
        auto objects = [](size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); };
        std::string count = created_ ? objects(created_) + " built" : std::string();
        if (size_t changed = nodes_.size() - created_)
            count += created_ ? ", " + std::to_string(changed) + " changed" : objects(changed) + " changed";
        if (runs_)
            count += ", " + std::to_string(runs_) + (runs_ == 1 ? " handler run" : " handler runs");
        if (measured_)
            count += ", " + std::to_string(measured_) + (measured_ == 1 ? " text measured" : " texts measured");
        passed.push_back(std::string(stampOf(lines_[0])) + lead + count + " (every write is in the JSON Lines)" + tail);
        std::unordered_set<uint64_t> printed;
        std::map<std::string, size_t> bare;
        std::unordered_map<uint64_t, uint64_t> looks;
        std::function<uint64_t(uint64_t, int)> look = [&](uint64_t id, int depth) -> uint64_t {
            if (auto known = looks.find(id); known != looks.end() || depth > 32)
                return known != looks.end() ? known->second : 0;
            looks[id] = 0;
            const Node& n = nodes_[id];
            uint64_t h = mix(hashOf(n.cls), n.created);
            for (const auto& [name, value] : n.properties)
                h = mix(mix(h, hashOf(name)), name == "Text" || name == "Image" ? 0 : shapeOf(value).bare);
            for (const std::string& connection : n.connections)
                h = mix(h, hashOf(connection.substr(0, connection.find(" -> "))));
            if (auto below = children.find(id); below != children.end())
                for (uint64_t child : below->second)
                    h = mix(h, look(child, depth + 1));
            return looks[id] = h;
        };
        std::function<size_t(uint64_t, int)> size = [&](uint64_t id, int depth) {
            size_t n = 1;
            if (auto below = children.find(id); below != children.end() && depth <= 32)
                for (uint64_t child : below->second)
                    n += size(child, depth + 1);
            return n;
        };
        std::function<void(uint64_t, int, std::string&, bool)> read = [&](uint64_t at, int deep, std::string& texts, bool below) {
            printed.insert(at);
            for (const auto& [name, value] : nodes_[at].properties)
                if (!below && isText(name) && value.size() > 2)
                    texts += (texts.empty() ? "" : ", ") + value;
            if (auto kids = children.find(at); kids != children.end() && deep <= 32)
                for (uint64_t child : kids->second)
                    read(child, deep + 1, texts, false);
        };
        struct Alike {
            size_t shown = 0, more = 0;
            size_t written = 0, objects = 0;
            std::string first, texts;
        };
        const auto say = [&](std::string line, std::string_view texts, int depth) {
            constexpr size_t kLine = 3000;
            for (bool first = true; first || !texts.empty(); first = false) {
                size_t end = texts.size() <= kLine ? texts.size() : texts.rfind(", ", kLine);
                end = end == std::string_view::npos || !end ? texts.size() : end;
                passed.push_back(line + std::string(texts.substr(0, end)) + tail);
                texts.remove_prefix(std::min(texts.size(), end == texts.size() ? end : end + 2));
                line = std::string(stampOf(lines_[0])) + lead + std::string(size_t(depth) * 2 + 2, ' ') + "and ";
            }
        };
        const auto told = [&](std::vector<Alike*>& more, int depth) {
            for (const Alike* a : more)
                say(std::string(stampOf(lines_[0])) + lead + std::string(size_t(depth) * 2 + 2, ' ') + std::to_string(a->more) + " more like " +
                                 a->first + (a->objects > a->more ? " (" + std::to_string(a->objects) + " objects)" : std::string()) +
                                 (a->texts.empty() ? std::string() : ": "), a->texts, depth);
        };
        const auto another = [&](std::unordered_map<uint64_t, Alike>& seen, std::vector<Alike*>& more, uint64_t id, int depth) {
            Alike& a = seen[look(id, 0)];
            if (!a.shown)
                a.first = title(nodes_[id]);
            if (a.shown < kAlike || a.written < kAlikeLines) {
                ++a.shown;
                a.written += size(id, depth);
                return false;
            }
            if (!a.more++)
                more.push_back(&a);
            a.objects += size(id, depth);
            read(id, depth, a.texts, false);
            return true;
        };
        std::function<void(uint64_t, int)> walk = [&](uint64_t id, int depth) {
            if (depth > 32 || !printed.insert(id).second)
                return;
            const Node& n = nodes_[id];
            auto below = children.find(id);
            std::string about = details(n);
            if (n.created && n.name.empty() && about.empty() && !n.parent && below == children.end()) {
                ++bare[n.drawing ? "Drawing " + n.cls : n.cls];
                return;
            }
            std::string line = n.stamp + lead + std::string(size_t(depth) * 2 + 2, ' ') + title(n);
            if (depth == 0 && !n.drawing)
                line += n.parentPath.empty() ? std::string(" (no parent)") : " in " + std::string(text::prefix(n.parentPath, 200));
            line += about;
            if (const size_t objects = size(id, depth); objects >= kControl) {
                if (examples_.size() >= kKnown)
                    examples_.clear();
                auto& [times, first] = examples_[look(id, 0)];
                if (times >= kExamples) {
                    std::string texts;
                    read(id, depth, texts, true);
                    say(std::string(text::prefix(line, 3000)) + " -- with " + std::to_string(objects - 1) + " objects below, as in " + first + (texts.empty() ? "" : ": "), texts, depth);
                    return;
                }
                if (!times++)
                    first = title(n);
            }
            passed.push_back(std::string(text::prefix(line, 4000)) + tail);
            if (below != children.end()) {
                std::unordered_map<uint64_t, Alike> seen;
                std::vector<Alike*> more;
                for (uint64_t child : below->second)
                    if (!another(seen, more, child, depth + 1))
                        walk(child, depth + 1);
                told(more, depth + 1);
            }
        };
        std::unordered_map<uint64_t, Alike> seen;
        std::vector<Alike*> more;
        for (uint64_t id : roots) {
            const Node& n = nodes_[id];
            const bool empty = n.created && n.name.empty() && n.properties.empty() && n.connections.empty() && !n.parent && !children.count(id);
            if (empty || !another(seen, more, id, 0))
                walk(id, 0);
        }
        told(more, 0);
        for (uint64_t id : order_)
            if (nodes_[id].member)
                walk(id, 0);
        if (!bare.empty()) {
            std::string line = std::string(stampOf(lines_[0])) + lead + "  nothing set yet:";
            for (const auto& [cls, n] : bare)
                line += (line.back() == ':' ? " " : ", ") + std::to_string(n) + " " + cls;
            passed.push_back(std::string(text::prefix(line, 4000)) + tail);
        }
        std::unordered_map<uint64_t, size_t> changed;
        std::vector<std::pair<std::string, uint64_t>> counted;
        for (uint64_t id : order_) {
            const Node& n = nodes_[id];
            if (n.member || (n.properties.empty() && n.connections.empty() && n.name.empty() && n.parentPath.empty()))
                continue;
            uint64_t what = hashOf(n.cls);
            std::string names;
            bool texts = false;
            for (const auto& [name, value] : n.properties) {
                texts = texts || isText(name);
                what = mix(what, hashOf(name));
                names += (names.empty() ? "" : ", ") + name;
            }
            if (!texts && n.connections.empty() && n.name.empty() && n.parentPath.empty() && ++changed[what] > kAlikeLines) {
                if (changed[what] == kAlikeLines + 1)
                    counted.emplace_back(n.cls + ": " + names, what);
                continue;
            }
            std::string line = n.stamp + lead + "  set " + std::string(text::prefix(n.path, 400));
            if (!n.name.empty())
                line += " Name=" + n.name;
            if (!n.parentPath.empty())
                line += " Parent=" + std::string(text::prefix(n.parentPath, 200));
            line += details(n);
            passed.push_back(std::string(text::prefix(line, 4000)) + tail);
        }
        for (const auto& [names, what] : counted)
            passed.push_back(std::string(stampOf(lines_[0])) + lead + "  set the same of " + std::to_string(changed[what] - kAlikeLines) + " more " + std::string(text::prefix(names, 300)) + tail);
    }

// by LeakD - leakd.fr
    Told& told_;
    std::vector<std::string> lines_;
    std::vector<bool> gathered_;
    std::unordered_set<uint64_t> known_;
    std::unordered_set<uint32_t> handlers_;
    std::unordered_map<uint64_t, std::pair<size_t, std::string>> examples_;
    std::unordered_map<uint64_t, Node> nodes_;
    std::vector<uint64_t> order_;
    std::map<std::string, Value> signals_;
    size_t created_ = 0, writes_ = 0, looked_ = 0;
    size_t runs_ = 0, measured_ = 0;
    int handler_ = 0;
    uint32_t scope_ = 0;
    bool synthetic_ = false;
};

}

struct Compactor::Impl {
    LibraryWork library;
    Hooked hooked;
    Told told;
    Inner inner{told};
    Unchanged unchanged;
    CallbackRuns runs{told};
    UiTree tree{told};
    Questions questions;
    Lines rest{told};
    std::string stamp = "[0.000]";
    bool windows = false;

    void write(std::vector<std::string>& lines, std::string& out) {
        if (lines.empty())
            return;
        std::vector<std::string> before;
        tree.flush(before);
        for (const std::string& line : before)
            put(line, out);
        for (const std::string& line : lines)
            put(line, out);
        lines.clear();
    }

    void put(const std::string& line, std::string& out) {
        written.clear();
        rest.add(line, written);
        sift(out);
    }

// leakd.fr
    void sift(std::string& out) {
        const std::string_view all = written;
        for (size_t at = 0; at < all.size();) {
            const size_t end = std::min(all.find('\n', at), all.size() - 1) + 1;
            const std::string_view line = all.substr(at, end - at);
            at = end;
            said.clear();
            const bool hidden = questions.hides(line, stampOf(line), said);
            for (const std::string& more : said)
                out += more;
            if (!hidden) {
                out += line;
                told.done(line);
            }
        }
    }
    std::string written;
    std::vector<std::string> said;

    void release(std::string& out) {
        std::vector<Held> held;
        hooked.flush(held);
        for (const Held& h : held)
            next(h.event, h.line, out);
    }

    void next(const Event& e, const std::string& line, std::string& out);
    void after(const Event& e, const std::string& line, std::string& out);

    void settle(std::string& out) {
        release(out);
        std::vector<std::string> lines;
        runs.flush(lines);
        write(lines, out);
        inner.report(stamp, lines);
        write(lines, out);
        tree.flush(lines);
        for (const std::string& line : lines)
            put(line, out);
        lines.clear();
        written.clear();
        rest.finish(written);
        sift(out);
        if (std::string work = library.report(stamp); !work.empty())
            lines.push_back(std::move(work));
        told.report(stamp, lines);
        runs.report(stamp, lines);
        hooked.report(stamp, lines);
        questions.report(stamp, lines);
        unchanged.report(stamp, lines);
        for (const std::string& line : lines)
            rest.add(line, out);
    }
};

// by Prostone
Compactor::Compactor() : impl_(std::make_unique<Impl>()) {}
Compactor::~Compactor() = default;

void Compactor::add(const Event& e, const std::string& line, std::string& out) {
    Impl& c = *impl_;
    c.stamp = stampOf(line);
    if (e.kind == Kind::Limit || e.kind == Kind::End) {
        c.settle(out);
        c.rest.add(line, out);
        return;
    }
    if (e.kind == Kind::Window) {
        if (!std::exchange(c.windows, true))
            c.settle(out);
        out += line;
        return;
    }
    if (e.kind == Kind::Repeat) {
        c.release(out);
        std::vector<std::string> lines;
        c.runs.letGo(lines);
        c.write(lines, out);
        c.tree.flush(lines);
        for (const std::string& each : lines)
            c.put(each, out);
        out += line;
        return;
    }
    std::vector<Held> go;
    const bool held = c.hooked.holds(e, line, go);
    for (const Held& h : go)
        c.next(h.event, h.line, out);
    if (!held)
        c.next(e, line, out);
}

void Compactor::Impl::next(const Event& e, const std::string& line, std::string& out) {
    Impl& c = *this;
    c.told.see(line);
    std::vector<Held> go;
    const bool hidden = c.inner.hides(e, line, go);
    for (const Held& h : go) {
        if (!h.raw) {
            c.after(h.event, h.line, out);
            continue;
        }
        std::vector<std::string> own;
        c.runs.flush(own);
        own.push_back(h.line);
        c.write(own, out);
    }
    if (!c.library.hides(e) && !hidden)
        c.after(e, line, out);
}

// made by Prostone - leakd.fr
void Compactor::Impl::after(const Event& e, const std::string& line, std::string& out) {
    Impl& c = *this;
    if (c.unchanged.hides(e, line) && !c.told.due(line))
        return;
    for (const std::string& note : c.told.notes())
        out += note;
    std::vector<std::string> passed;
    const bool aside = !c.runs.inRun() && c.tree.handler(e);
    if (c.runs.add(e, line, passed, aside, c.rest.repeats().counting().period != 0)) {
        c.write(passed, out);
        return;
    }
    c.write(passed, out);
    const bool gathered = c.tree.add(e, line, passed);
    for (const std::string& released : passed)
        c.put(released, out);
    if (!gathered)
        c.put(line, out);
}

void Compactor::finish(std::string& out) {
    impl_->settle(out);
    impl_->rest.finish(out);
}

}
