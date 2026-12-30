// LeakD Env Logger - by Prostone - leakd.fr
#include "recon/recon.h"

#include "recon/ir.h"

#include <cstdio>
#include <new>
#include <utility>

namespace rbx::recon {

std::string readSecrets(std::string script);

namespace {

std::string seconds(double time) {
    char text[32];
    std::snprintf(text, sizeof text, "%.3f", time);
    return text;
}

void shorten(log::Events& events, size_t count) {
    if (events.size() <= count)
        return;
    log::Event last = std::move(events.back());
    events.shorten(count);
    if (last.kind == log::Kind::End)
        events.push_back(std::move(last));
}

std::string rebuilt(const log::Events& events, log::Events* own, bool brief) {
    constexpr size_t kLeast = 1000;
    const size_t all = events.size();
    const double end = all ? events[all - 1].time : 0;
    for (size_t count = all;; count /= 2) {
        try {
            if (own)
                shorten(*own, count);
            const double upTo = count && count < all ? events[count - 1].time : end;
            Script script = build(events, brief);
            if (count < all)
                script.header.push_back("only its beginning: no memory to rebuild what came after " + seconds(upTo) + " of " + seconds(end) + " s, see the log");
            if (own)
                shorten(*own, count / 2);
            simplify(script, brief);
            if (brief)
                dressWindows(script);
            return readSecrets(render(script));
        } catch (const std::bad_alloc&) {
            if (!own || count / 2 < kLeast)
                return "-- not rebuilt: out of memory\n";
        }
    }
}

// by LeakD - leakd.fr
}

std::string reconstruct(const log::Events& events, bool brief) { return rebuilt(events, nullptr, brief); }
std::string reconstruct(log::Events&& events, bool brief) { return rebuilt(events, &events, brief); }

}
