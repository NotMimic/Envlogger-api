// LeakD Env Logger - by Prostone - leakd.fr
#include "core/whole_texts.h"

#include "core/log.h"
#include "core/secrets.h"
#include "core/text.h"

namespace rbx::log::whole {

bool open(const std::string& path) {
    Store& all = store();
    std::lock_guard lock(all.mutex);
    if (path.empty()) return true;
    all.file = text::openFile(path, "wb");
    return all.file != nullptr;
}

uint64_t keep(std::string_view text) {
    Store& all = store();
    std::lock_guard lock(all.mutex);
    if (all.read + text.size() > kMostRead) return 0;
    all.read += text.size();
    const uint64_t id = textHash(text);
    if (all.texts.contains(id)) return id;
    if (all.bytes + text.size() > kMost) return 0;
    try {
        std::string mine(text);
        secrets::hide(mine);
        all.bytes += text.size();
        const std::string& kept = all.texts.emplace(id, std::move(mine)).first->second;
        if (all.file) {
            std::fprintf(all.file, "%llu %zu\n", static_cast<unsigned long long>(id), kept.size());
            std::fwrite(kept.data(), 1, kept.size(), all.file);
            std::fputc('\n', all.file);
            std::fflush(all.file);
        }
        return id;
    } catch (const std::bad_alloc&) {
        return 0;
    }
}

}
