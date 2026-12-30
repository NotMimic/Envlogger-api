// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/vfs.h"

#include "core/text.h"

#include <algorithm>
#include <cstdint>

namespace rbx::exec::system {
namespace {

std::u16string key(std::string_view name) {
    std::u16string out;
    for (size_t i = 0; i < name.size();) {
        uint32_t cp = 0;
        size_t n = text::utf8Sequence(name, i, cp);
        if (!n) {
            out += static_cast<char16_t>(static_cast<unsigned char>(name[i++]));
            continue;
        }
        i += n;
        if ((cp >= 'a' && cp <= 'z') || (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) || (cp >= 0x3B1 && cp <= 0x3C9 && cp != 0x3C2) ||
            (cp >= 0x430 && cp <= 0x44F))
            cp -= 0x20;
        else if (cp >= 0x450 && cp <= 0x45F)
            cp -= 0x50;
        if (cp > 0xFFFF) {
            out += static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            out += static_cast<char16_t>(cp);
        }
    }
    return out;
}

bool validName(const std::string& name) {
    if (name.empty() || key(name).size() > 255)
        return false;
    return std::none_of(name.begin(), name.end(), [](char c) {
        return static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"|?*").find(c) != std::string_view::npos;
    });
}

bool blockedExtension(const std::string& name) {
    static constexpr std::string_view blocked[] = {"bat", "cab", "cmd", "com", "cpl", "dll", "exe", "hta", "img", "inf", "iso",
        "js", "jse", "lnk", "msc", "msi", "msp", "pif", "ps1", "psd1", "py", "rar", "reg", "scf", "scr", "url", "vb", "vbe",
        "vbs", "ws", "wsf", "wsh", "xml", "zip", "7z"};
    size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0)
        return false;
    std::string ext = name.substr(dot + 1);
    for (char& c : ext)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return std::find(std::begin(blocked), std::end(blocked), ext) != std::end(blocked);
}

// by LeakD
}

Vfs::Path Vfs::parse(std::string_view text) {
    Path path;
    text = text.substr(0, text.find('\0'));
    text = text.substr(0, 32768);
    auto separator = [](char c) { return c == '/' || c == '\\'; };
    if (!text.empty() && separator(text.front()))
        path.rooted = true;
    if (text.size() >= 2 && text[1] == ':' && ((text[0] | 0x20) >= 'a' && (text[0] | 0x20) <= 'z')) {
        path.drive = true;
        text.remove_prefix(2);
        path.rooted = !text.empty() && separator(text.front());
    }
    path.trailingSlash = !text.empty() && separator(text.back());
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = start;
        while (end < text.size() && !separator(text[end]))
            ++end;
        std::string part(text.substr(start, end - start));
        start = end + 1;
        if (part.empty())
            continue;
        path.folder = path.parts;
        path.last = part;
        if (part == ".")
            continue;
        if (part == "..") {
            if (path.parts.empty())
                ++path.above;
            else
                path.parts.pop_back();
            continue;
        }
        path.trailingBlank = part.back() == ' ';
        while (!part.empty() && part.back() == ' ')
            part.pop_back();
        path.trailingDot = !part.empty() && part.back() == '.';
        while (!part.empty() && part.back() == '.')
            part.pop_back();
        path.parts.push_back(std::move(part));
    }
    path.blocked = !path.parts.empty() && blockedExtension(path.parts.back());
    if (path.trailingSlash) {
        path.folder = path.parts;
        path.last.clear();
    }
    return path;
}

// Discord: prostone_hel - leakd.fr
Vfs::Vfs() {
    root_.folder = true;
}

const Vfs::Node* Vfs::find(const std::vector<std::string>& parts) const {
    const Node* node = &root_;
    for (const std::string& part : parts) {
        auto it = node->children.find(key(part));
        if (it == node->children.end())
            return nullptr;
        node = it->second.get();
    }
    return node;
}

Vfs::Node* Vfs::find(const std::vector<std::string>& parts) {
    return const_cast<Node*>(static_cast<const Vfs*>(this)->find(parts));
}

Vfs::Entry Vfs::entry(const std::vector<std::string>& parts) const {
    const Node* node = find(parts);
    return !node ? Entry::None : node->folder ? Entry::Folder : Entry::File;
}

const std::string* Vfs::read(const std::vector<std::string>& parts) const {
    const Node* node = find(parts);
    return node && !node->folder ? &node->data : nullptr;
}

Vfs::Node* Vfs::makeFolder(const std::vector<std::string>& parts, size_t count) {
    if (count > kMaxDepth)
        return nullptr;
    Node* node = &root_;
    for (size_t i = 0; i < count; ++i) {
        auto it = node->children.find(key(parts[i]));
        if (it == node->children.end()) {
            if (!validName(parts[i]) || entries_ >= kMaxEntries)
                return nullptr;
            auto child = std::make_unique<Node>();
            child->name = parts[i];
            child->folder = true;
            it = node->children.emplace(key(parts[i]), std::move(child)).first;
            ++entries_;
        }
        node = it->second.get();
        if (!node->folder)
            return nullptr;
    }
    return node;
}

// by LeakD - leakd.fr
bool Vfs::makeFolders(const std::vector<std::string>& parts) {
    return makeFolder(parts, parts.size()) != nullptr;
}

bool Vfs::write(const std::vector<std::string>& parts, std::string_view data) {
    if (parts.empty() || !validName(parts.back()) || data.size() > kMaxBytes)
        return false;
    Node* folder = makeFolder(parts, parts.size() - 1);
    if (!folder)
        return false;
    auto it = folder->children.find(key(parts.back()));
    size_t old = it != folder->children.end() ? it->second->data.size() : 0;
    if (bytes_ - old + data.size() > kMaxBytes)
        return false;
    if (it == folder->children.end()) {
        if (entries_ >= kMaxEntries)
            return false;
        auto child = std::make_unique<Node>();
        child->name = parts.back();
        it = folder->children.emplace(key(parts.back()), std::move(child)).first;
        ++entries_;
    } else if (it->second->folder) {
        return false;
    }
    it->second->data = std::string(data);
    bytes_ = bytes_ - old + data.size();
    return true;
}

bool Vfs::append(const std::vector<std::string>& parts, std::string_view data) {
    Node* node = find(parts);
    if (!node || node->folder || bytes_ + data.size() > kMaxBytes)
        return false;
    node->data.append(data);
    bytes_ += data.size();
    return true;
}

void Vfs::release(const Node& node) {
    --entries_;
    bytes_ -= node.data.size();
    for (const auto& [_, child] : node.children)
        release(*child);
}

// leakd.fr
bool Vfs::remove(const std::vector<std::string>& parts) {
    if (parts.empty())
        return false;
    std::vector<std::string> parentParts(parts.begin(), parts.end() - 1);
    Node* parent = find(parentParts);
    if (!parent)
        return false;
    auto it = parent->children.find(key(parts.back()));
    if (it == parent->children.end())
        return false;
    release(*it->second);
    parent->children.erase(it);
    return true;
}

std::vector<std::string> Vfs::named(const std::vector<std::string>& parts) const {
    std::vector<std::string> out = parts;
    const Node* node = &root_;
    for (std::string& name : out) {
        auto it = node->children.find(key(name));
        if (it == node->children.end())
            break;
        node = it->second.get();
        name = node->name;
    }
    return out;
}

std::vector<std::string> Vfs::list(const std::vector<std::string>& parts) const {
    std::vector<std::string> names;
    if (const Node* node = find(parts))
        for (const auto& [_, child] : node->children)
            names.push_back(child->name);
    return names;
}

}
