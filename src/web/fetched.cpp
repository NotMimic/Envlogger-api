// LeakD Env Logger - by Prostone - leakd.fr
#include "web/fetched.h"

#include "core/json.h"

#include <algorithm>
#include <array>
#include <fstream>

#include <windows.h>

namespace web {
namespace {

constexpr size_t kMaxIndex = 16u << 20;

bool plainName(std::string_view name) {
    if (name.starts_with("data/")) name.remove_prefix(5);
    return !name.empty() && name.size() < 200 && name.front() >= '0' && name.front() <= '9' && name.back() != '.' &&
           name.find("..") == std::string_view::npos && std::all_of(name.begin(), name.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
           });
}

uint32_t crc32(uint32_t crc, const char* data, size_t size) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    for (size_t i = 0; i < size; ++i) crc = table[(crc ^ static_cast<unsigned char>(data[i])) & 0xFF] ^ (crc >> 8);
    return crc;
}

struct Record {
    std::string bytes;
    Record& u16(uint32_t v) { bytes += char(v), bytes += char(v >> 8); return *this; }
    Record& u32(uint32_t v) { return u16(v & 0xFFFF).u16(v >> 16); }
};

}

// made by Prostone - leakd.fr
ZipWriter::ZipWriter(const std::filesystem::path& file) : out_(_wfopen(file.c_str(), L"wb")), ok_(out_ != nullptr) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    date_ = uint16_t((now.wYear - 1980) << 9 | now.wMonth << 5 | now.wDay);
    time_ = uint16_t(now.wHour << 11 | now.wMinute << 5 | now.wSecond / 2);
}

ZipWriter::~ZipWriter() {
    if (out_) std::fclose(out_);
}

bool ZipWriter::add(const std::string& name, const std::filesystem::path& source) {
    std::ifstream in(source, std::ios::binary);
    if (!ok_ || !in || entries_.size() >= 65'000) return false;
    auto header = [&](uint32_t crc, uint32_t size) {
        return Record().u32(0x04034B50).u16(20).u16(0).u16(0).u16(time_).u16(date_).u32(crc).u32(size).u32(size)
                   .u16(uint32_t(name.size())).u16(0).bytes + name;
    };
    const uint64_t start = at_;
    std::string head = header(0, 0);
    ok_ = std::fwrite(head.data(), 1, head.size(), out_) == head.size();
    uint32_t crc = ~0u;
    uint64_t size = 0;
    std::vector<char> chunk(1 << 16);
    while (ok_ && in) {
        in.read(chunk.data(), std::streamsize(chunk.size()));
        size_t n = size_t(in.gcount());
        if (!n) break;
        crc = crc32(crc, chunk.data(), n);
        size += n;
        ok_ = std::fwrite(chunk.data(), 1, n, out_) == n;
    }
    at_ = start + head.size() + size;
    if (at_ >= 0xFFFFFFFFull) ok_ = false;
    if (!ok_) return false;
    head = header(~crc, uint32_t(size));
    ok_ = _fseeki64(out_, int64_t(start), SEEK_SET) == 0 && std::fwrite(head.data(), 1, head.size(), out_) == head.size() &&
          _fseeki64(out_, int64_t(at_), SEEK_SET) == 0;
    entries_.push_back({name, ~crc, uint32_t(size), uint32_t(start)});
    return ok_;
}

bool ZipWriter::finish() {
    std::string directory;
    for (const Entry& e : entries_)
        directory += Record().u32(0x02014B50).u16(20).u16(20).u16(0).u16(0).u16(time_).u16(date_).u32(e.crc).u32(e.size)
                         .u32(e.size).u16(uint32_t(e.name.size())).u16(0).u16(0).u16(0).u16(0).u32(0).u32(e.offset).bytes + e.name;
    std::string end = Record().u32(0x06054B50).u16(0).u16(0).u16(uint32_t(entries_.size())).u16(uint32_t(entries_.size()))
                          .u32(uint32_t(directory.size())).u32(uint32_t(at_)).u16(0).bytes;
    directory += end;
    ok_ = ok_ && at_ + directory.size() < 0xFFFFFFFFull && std::fwrite(directory.data(), 1, directory.size(), out_) == directory.size();
    if (out_) ok_ = std::fclose(out_) == 0 && ok_;
    out_ = nullptr;
    return ok_;
}

// LeakD Env Logger
bool Fetched::load(const std::filesystem::path& folder) {
    folder_ = folder;
    std::error_code unused;
    if (std::filesystem::symlink_status(folder, unused).type() != std::filesystem::file_type::directory) return false;
    if (const auto data = std::filesystem::symlink_status(folder / "data", unused).type();
        data != std::filesystem::file_type::directory && data != std::filesystem::file_type::not_found) return false;
    std::ifstream in(folder / "index.json", std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.empty() || text.size() > kMaxIndex) return false;
    std::optional<rbx::json::Value> index = rbx::json::parse(text, nullptr, 16);
    const rbx::json::Value* files = index ? index->find("files") : nullptr;
    if (!files || files->type != rbx::json::Value::Type::Array) return false;
    for (const rbx::json::Value& file : files->array) {
        std::string name = file.getString("file");
        std::error_code ec;
        uint64_t size = plainName(name) ? std::filesystem::file_size(folder / name, ec) : 0;
        if (!plainName(name) || ec) name.clear();
        else ++kept_, bytes_ += size;
        names_.push_back(std::move(name));
    }
    index_ = std::move(text);
    return true;
}

bool Fetched::zip(const std::filesystem::path& log, std::filesystem::path& out) {
    std::lock_guard lock(mutex_);
    out = folder_.parent_path() / "fetched.zip";
    if (zipped_) return true;
    ZipWriter writer(out);
    for (const std::string& name : names_)
        if (!name.empty() && !writer.add(name, folder_ / name)) return false;
    if (!writer.add("index.json", folder_ / "index.json") || !writer.add("index.txt", folder_ / "index.txt")) return false;
    std::error_code ec;
    if (std::filesystem::exists(log, ec) && !writer.add("log.txt", log)) return false;
    zipped_ = writer.finish();
    return zipped_;
}

}
