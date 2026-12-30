// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rbx::exec::system {

class Vfs {
public:
    struct Path {
        std::vector<std::string> parts;
        std::vector<std::string> folder;
        std::string last;
        bool rooted = false;
        bool drive = false;
        int above = 0;
        bool trailingSlash = false;
        bool trailingDot = false;
        bool trailingBlank = false;
        bool blocked = false;

        bool outside() const { return rooted || drive || above; }
        bool refused() const { return outside() || trailingDot || blocked; }
    };
    static Path parse(std::string_view text);

    enum class Entry { None, File, Folder };
    static constexpr size_t kMaxDepth = 128;
    static constexpr size_t kMaxEntries = 1'000'000;
    static constexpr size_t kMaxBytes = 256u << 20;
    static constexpr size_t kEntryBytes = 336;

    Vfs();
    Entry entry(const std::vector<std::string>& parts) const;
    const std::string* read(const std::vector<std::string>& parts) const;
    bool write(const std::vector<std::string>& parts, std::string_view data);
    bool append(const std::vector<std::string>& parts, std::string_view data);
    bool makeFolders(const std::vector<std::string>& parts);
    bool remove(const std::vector<std::string>& parts);
    std::vector<std::string> list(const std::vector<std::string>& parts) const;
    std::vector<std::string> named(const std::vector<std::string>& parts) const;
    size_t bytes() const { return bytes_ + entries_ * kEntryBytes; }

// Discord: prostone_hel - leakd.fr
private:
    struct Node {
        std::string name;
        bool folder = false;
        std::string data;
        std::map<std::u16string, std::unique_ptr<Node>> children;
    };
    const Node* find(const std::vector<std::string>& parts) const;
    Node* find(const std::vector<std::string>& parts);
    Node* makeFolder(const std::vector<std::string>& parts, size_t count);
    void release(const Node& node);

    Node root_;
    size_t entries_ = 0;
    size_t bytes_ = 0;
};

}
