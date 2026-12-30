// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/screen.h"

#include "api/api_db.h"
#include "recon/ir.h"

#include <algorithm>
#include <set>

namespace rbx::recon {
namespace {

using log::Event;
using log::Kind;
using log::Value;

constexpr size_t kObjects = 20000;
constexpr size_t kRoots = 8;
constexpr size_t kTexts = 60;
constexpr size_t kBeside = 16;
constexpr size_t kTextShown = 48;
constexpr size_t kChildren = 1000;
constexpr size_t kControls = 4 * kTexts;

bool uiClass(const std::string& name) {
    const api::Class* cls = api::findClass(name);
    return cls && (cls->isA("GuiBase") || cls->isA("UIBase"));
}

bool blank(const std::string& s) { return s.find_first_not_of(" \t\r\n") == std::string::npos; }

bool hasLetter(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) { return (c | 32) >= 'a' && (c | 32) <= 'z' || c >= 0x80; });
}

std::string shown(const std::string& text) {
    std::string cut = text.substr(0, kTextShown);
    while (cut.size() < text.size() && !cut.empty() && (static_cast<unsigned char>(text[cut.size()]) & 0xC0) == 0x80)
        cut.pop_back();
    return commentText(quote(cut), 200) + (cut.size() < text.size() ? "..." : "");
}

}

Screen::Node* Screen::node(const Value& v) {
    if (v.type != Value::Type::Instance || !v.id)
        return nullptr;
    auto it = nodes_.find(v.id);
    if (it != nodes_.end())
        return &it->second;
    if (nodes_.size() >= kObjects || !uiClass(v.str))
        return nullptr;
    Node& n = nodes_[v.id];
    n.cls = v.str;
    n.path = v.text;
    order_.push_back(v.id);
    return &n;
}

// made by Prostone - leakd.fr
const Screen::Node* Screen::find(uint64_t id) const {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

Screen::Screen(const log::Events& events) {
    std::map<uint64_t, uint64_t> signals;
    auto parentOf = [&](Node& child, uint64_t id, const Value* parent) {
        if (child.parent == id)
            return;
        if (auto old = nodes_.find(child.parent); old != nodes_.end())
            std::erase(old->second.children, id);
        child.parent = 0;
        child.parentPath.clear();
        if (!parent || parent->type != Value::Type::Instance)
            return;
        child.parentPath = parent->text;
        child.parent = parent->id;
        if (Node* p = node(*parent); p && parent->id != id && p->children.size() < kChildren)
            p->children.push_back(id);
    };
    for (const Event& e : events) {
        switch (e.kind) {
        case Kind::Get:
            if (!e.results.empty() && e.results[0].type == Value::Type::Signal && e.results[0].id &&
                e.receiver.type == Value::Type::Instance)
                signals[e.results[0].id] = e.receiver.id;
            break;
        case Kind::Call: {
            bool creates = e.target == "Instance.new" || e.member == "Clone";
            if (!creates || e.failed || e.results.size() != 1)
                break;
            if (e.synthetic)
                break;
            const Value& made = e.results[0];
            Node* n = node(made);
            if (!n)
                break;
            n->created = true;
            if (e.member == "Clone") {
                if (const Node* source = find(e.receiver.id); source && source != n)
                    n->text = source->text;
            } else if (e.args.size() > 1) {
                parentOf(*n, made.id, &e.args[1]);
            }
            break;
        }
        case Kind::Set: {
            if (e.failed || e.synthetic || e.args.empty())
                break;
            Node* n = node(e.receiver);
            if (!n)
                break;
            const Value& v = e.args[0];
            if (e.member == "Parent")
                parentOf(*n, e.receiver.id, &v);
            else if ((e.member == "Text" || (e.member == "PlaceholderText" && n->text.empty())) &&
                     v.type == Value::Type::String && n->text.empty() && !blank(v.str))
                n->text = v.str.substr(0, 200);
            break;
        }
        case Kind::Connect: {
            auto signal = signals.find(e.receiver.id);
            if (signal == signals.end() || !e.callbackId)
                break;
            std::string name = e.receiver.text.substr(e.receiver.text.rfind('.') + 1);
            connections_[e.callbackId] = {signal->second, std::move(name)};
            break;
        }
        case Kind::Window: {
            windows_.push_back(e.message);
            if (e.args.size() < 2)
                break;
            for (const auto& [_, control] : e.args[1].entries) {
                const Value *object = nullptr, *kind = nullptr, *words = nullptr;
                for (const auto& [key, item] : control.entries)
                    (key.str == "o" ? object : key.str == "k" ? kind : words) = &item;
                if (object && kind && words && object->id)
                    controls_[object->id] = {kind->str, words->str};
            }
            break;
        }
        default: break;
        }
    }
}

// LeakD Env Logger
std::string Screen::wordsOf(uint64_t id) const {
    if (auto control = controls_.find(id); control != controls_.end() && hasLetter(control->second.second))
        return control->second.second.substr(0, 24) + " " + control->second.first;
    const Node* n = find(id);
    return n && n->text.size() <= 30 && hasLetter(n->text) ? n->text : std::string();
}

std::string Screen::textBelow(uint64_t id, int depth, uint64_t skip, size_t& budget) const {
    std::vector<uint64_t> level{id}, next;
    for (int d = 0; d < depth && !level.empty(); ++d) {
        for (uint64_t at : level) {
            const Node* n = find(at);
            if (!n)
                continue;
            for (uint64_t child : n->children) {
                if (child == skip)
                    continue;
                if (!budget)
                    return {};
                --budget;
                if (const Node* c = find(child); c && !c->text.empty())
                    return c->text;
                next.push_back(child);
            }
        }
        level.swap(next);
        next.clear();
    }
    return {};
}

std::string Screen::textBefore(uint64_t id) const {
    for (int level = 0; level < 2; ++level) {
        const Node* n = find(id);
        const Node* parent = n ? find(n->parent) : nullptr;
        if (!parent)
            return {};
        auto at = std::find(parent->children.begin(), parent->children.end(), id);
        while (at != parent->children.begin() && at != parent->children.end()) {
            --at;
            const Node* sibling = find(*at);
            if (!sibling)
                continue;
            if (!sibling->text.empty())
                return sibling->text;
            size_t budget = kBeside;
            if (std::string text = textBelow(*at, 2, 0, budget); !text.empty())
                return text;
        }
        id = n->parent;
    }
    return {};
}

// by LeakD
std::string Screen::describe(uint64_t id) const {
    const Node* n = find(id);
    if (!n)
        return {};
    if (!n->text.empty() && hasLetter(n->text))
        return n->cls + " " + shown(n->text);
    std::string how = " showing ", text = n->text;
    size_t budget = 64;
    if (text.empty()) {
        text = textBelow(id, 3, 0, budget);
        how = " holding the text ";
    }
    if (text.empty() && find(n->parent)) {
        size_t count = 0;
        std::vector<uint64_t> todo{n->parent};
        while (!todo.empty() && count <= kBeside) {
            const Node* p = find(todo.back());
            todo.pop_back();
            if (!p)
                continue;
            count += p->children.size();
            todo.insert(todo.end(), p->children.begin(), p->children.end());
        }
        if (count <= kBeside) {
            budget = kBeside;
            const Node* p = find(n->parent);
            text = !p->text.empty() ? p->text : textBelow(n->parent, 3, id, budget);
            how = " beside the text ";
        }
    }
    std::string out = text.empty() ? std::string() : n->cls + how + shown(text);
    if (text.empty() || !hasLetter(text)) {
        if (std::string before = textBefore(id); !before.empty() && before != text)
            out = (out.empty() ? n->cls : out + ",") + " after the text " + shown(before);
    }
    return out;
}

std::string Screen::controlOf(uint32_t callbackId) const {
    auto it = connections_.find(callbackId);
    if (it == connections_.end())
        return {};
    if (auto control = controls_.find(it->second.first); control != controls_.end() && !control->second.second.empty())
        return control->second.first + " " + shown(control->second.second);
    return describe(it->second.first);
}

// Discord: prostone_hel - leakd.fr
uint64_t Screen::rootOf(uint64_t id) const {
    for (int depth = 0; depth < 64; ++depth) {
        const Node* n = find(id);
        const Node* parent = n ? find(n->parent) : nullptr;
        if (!parent || !parent->created)
            return id;
        id = n->parent;
    }
    return id;
}

std::vector<std::string> Screen::summary() const {
    if (!windows_.empty()) {
        constexpr size_t kLines = 150;
        std::vector<std::string> out{"Windows, with what the logger saw each control do:"};
        for (size_t i = 0; i < windows_.size() && i < kLines; ++i)
            out.push_back("  " + commentText(windows_[i], 300));
        if (windows_.size() > kLines)
            out.push_back("  and " + std::to_string(windows_.size() - kLines) + " more lines in the log");
        return out;
    }
    std::map<uint64_t, std::vector<std::string>> texts;
    std::vector<uint64_t> roots;
    std::set<std::pair<uint64_t, std::string>> seen;
    for (uint64_t id : order_) {
        const Node& n = nodes_.at(id);
        if (!n.created || n.text.empty() || !hasLetter(n.text))
            continue;
        uint64_t root = rootOf(id);
        if (!texts.count(root))
            roots.push_back(root);
        std::vector<std::string>& list = texts[root];
        std::string text = shown(n.text);
        if (seen.emplace(root, text).second)
            list.push_back(std::move(text));
    }
    std::vector<std::string> out;
    if (roots.empty())
        return out;
    out.push_back("On screen:");
    auto wrap = [&](const std::string& head, const std::vector<std::string>& items) {
        std::string line = head;
        for (size_t i = 0; i < items.size() && i < kTexts; ++i) {
            if (line.size() + items[i].size() > 100 && line.find('"') != std::string::npos) {
                out.push_back(line);
                line = "      ";
            }
            line += items[i] + (i + 1 < items.size() ? ", " : "");
        }
        if (items.size() > kTexts)
            line += "+" + std::to_string(items.size() - kTexts) + " more";
        out.push_back(line);
    };
    for (size_t i = 0; i < roots.size() && i < kRoots; ++i) {
        const Node* n = find(roots[i]);
        std::string head = "  " + n->cls;
        if (!n->parentPath.empty())
            head += " in " + commentText(n->parentPath, 80);
        wrap(head + ": ", texts[roots[i]]);
    }
    if (roots.size() > kRoots)
        out.push_back("  and " + std::to_string(roots.size() - kRoots) + " more");
    std::vector<std::pair<std::string, std::string>> controls;
    for (const auto& [callback, connection] : connections_) {
        std::string what = describe(connection.first);
        if (what.empty())
            continue;
        auto same = std::find_if(controls.begin(), controls.end(), [&](const auto& c) { return c.first == what; });
        if (same == controls.end() && controls.size() >= kControls)
            break;
        if (same == controls.end())
            controls.emplace_back(what, connection.second);
        else if ((", " + same->second + ",").find(", " + connection.second + ",") == std::string::npos)
            same->second += ", " + connection.second;
    }
    if (!controls.empty())
        out.push_back("Controls:");
    for (size_t i = 0; i < controls.size() && i < kTexts; ++i)
        out.push_back("  " + controls[i].first + ": " + commentText(controls[i].second, 120));
    if (controls.size() > kTexts)
        out.push_back("  and " + std::to_string(controls.size() - kTexts) + " more");
    return out;
}

// by LeakD - leakd.fr
}
