// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/system/beside.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace rbx::exec::system {
namespace {

constexpr int kMost = 40;
constexpr int kMostLater = 32;
constexpr std::chrono::seconds kLinger{2};

struct Pool {
    std::mutex mutex;
    std::condition_variable more;
    std::deque<std::function<void()>> soon, later;
    int threads = 0, idle = 0, lateWork = 0;
    bool some() const { return !soon.empty() || (!later.empty() && lateWork < kMostLater); }
};
Pool& pool() {
    static Pool& one = *new Pool;
    return one;
}

void run() {
    Pool& all = pool();
    std::unique_lock lock(all.mutex);
    for (;;) {
        ++all.idle;
        const bool some = all.more.wait_for(lock, kLinger, [&] { return all.some(); });
        --all.idle;
        if (!some)
            break;
        const bool late = all.soon.empty();
        all.lateWork += late;
        auto& queue = late ? all.later : all.soon;
        std::function<void()> work = std::move(queue.front());
        queue.pop_front();
        lock.unlock();
        try {
            work();
        } catch (const std::exception&) {
        }
        work = nullptr;
        lock.lock();
        all.lateWork -= late;
    }
    --all.threads;
}

// by Prostone
}

bool beside(std::function<void()> work, bool soon) {
    Pool& all = pool();
    {
        std::lock_guard lock(all.mutex);
        if (all.idle <= int(all.soon.size() + all.later.size()) && all.threads < kMost) {
            try {
                std::thread(run).detach();
                ++all.threads;
            } catch (const std::system_error&) {
                if (!all.threads)
                    return false;
            }
        }
        (soon ? all.soon : all.later).push_back(std::move(work));
    }
    all.more.notify_one();
    return true;
}

}
