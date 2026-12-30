// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace web {

class ZipWriter {
public:
    explicit ZipWriter(const std::filesystem::path& file);
    ~ZipWriter();
    ZipWriter(const ZipWriter&) = delete;
    bool add(const std::string& name, const std::filesystem::path& source);
    bool finish();

private:
    struct Entry {
        std::string name;
        uint32_t crc, size, offset;
    };
    std::FILE* out_;
    std::vector<Entry> entries_;
    uint64_t at_ = 0;
    bool ok_;
    uint16_t date_ = 0, time_ = 0;
};

class Fetched {
public:
    bool load(const std::filesystem::path& folder);
    bool loaded() const { return !index_.empty(); }
    const std::string& index() const { return index_; }
    size_t count() const { return kept_; }
    uint64_t bytes() const { return bytes_; }
    std::string name(size_t id) const { return id < names_.size() ? names_[id] : std::string(); }
    std::filesystem::path folder() const { return folder_; }
    bool zip(const std::filesystem::path& log, std::filesystem::path& out);

private:
    std::filesystem::path folder_;
    std::string index_;
    std::vector<std::string> names_;
    size_t kept_ = 0;
    uint64_t bytes_ = 0;
    std::mutex mutex_;
    bool zipped_ = false;
};

// LeakD Env Logger
}
