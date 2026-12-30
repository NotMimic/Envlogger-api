// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#ifdef _WIN32
#include "exec/system/net.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace rbx::exec::system::net {

constexpr std::chrono::milliseconds kAgain[] = {std::chrono::milliseconds(1000), std::chrono::milliseconds(3000)};
constexpr std::chrono::seconds kReady{8};

template <class Result>
std::optional<Result> race(std::function<Result(const Lane&)> attempt, std::chrono::steady_clock::time_point deadline) {
    struct All {
        std::shared_ptr<Lane::Start> start = std::make_shared<Lane::Start>();
        std::function<Result(const Lane&)> attempt;
        std::mutex mutex;
        std::condition_variable news;
        std::optional<Result> sent, failed;
        int running = 0;
        bool over = false;
    };
    const auto all = std::make_shared<All>();
    all->attempt = std::move(attempt);
    auto begin = [&all](int who) {
        auto run = [all, who] {
            std::optional<Result> result;
            try {
                result.emplace(all->attempt(Lane{all->start, who}));
            } catch (const std::exception&) {
            }
            std::lock_guard lock(all->mutex);
            --all->running;
            if (all->start->sender == who)
                all->sent = std::move(result), all->over = true;
            else if (!all->failed)
                all->failed = std::move(result);
            all->news.notify_all();
        };
        {
            std::lock_guard lock(all->mutex);
            ++all->running;
        }
        try {
            std::thread(run).detach();
        } catch (const std::system_error&) {
            run();
        }
    };
    const auto begun = std::chrono::steady_clock::now(), last = std::min(deadline, begun + kReady);
    int who = 1;
    begin(who);
    std::unique_lock lock(all->mutex);
    auto free = [&] { return all->start->sender == 0; };
    for (;;) {
        const auto next = who <= int(std::size(kAgain)) ? std::min(last, begun + kAgain[who - 1]) : last;
        all->news.wait_until(lock, next, [&] { return all->over || (!all->running && free()); });
        if (!all->over && !free())
            all->news.wait(lock, [&] { return all->over; });
        if (all->over)
            return std::move(all->sent);
        if (!all->running)
            return std::move(all->failed);
        if (std::chrono::steady_clock::now() < next)
            continue;
        if (next < last) {
            lock.unlock();
            begin(++who);
            lock.lock();
        } else if (int nobody = 0; all->start->sender.compare_exchange_strong(nobody, -1)) {
            return std::nullopt;
        }
    }
}

// by LeakD
}
#endif
