#pragma once
#include <objbase.h>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace SL {

// Bounded background worker pool (2 threads, FIFO queue, COM initialized once per worker).
// Prevents spawning hundreds/thousands of detached std::threads when browsing large lists.
inline void PostWork(std::function<void()> task) {
    if (!task) return;
    struct Pool {
        std::mutex mx;
        std::condition_variable cv;
        std::deque<std::function<void()>> queue;
        std::vector<std::thread> workers;
        bool started = false;

        void ensureStarted() {
            if (started) return;
            started = true;
            for (int i = 0; i < 2; ++i) {
                workers.emplace_back([this]() {
                    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    for (;;) {
                        std::function<void()> fn;
                        {
                            std::unique_lock<std::mutex> lk(mx);
                            cv.wait(lk, [this]() { return !queue.empty(); });
                            fn = std::move(queue.front());
                            queue.pop_front();
                        }
                        try { fn(); } catch (...) {}
                    }
                });
                workers.back().detach();
            }
        }
    };
    static Pool s_pool;
    {
        std::lock_guard<std::mutex> lk(s_pool.mx);
        s_pool.ensureStarted();
        // Bound queue growth under extreme churn (keep newest/most relevant tasks)
        if (s_pool.queue.size() > 256) s_pool.queue.pop_front();
        s_pool.queue.push_back(std::move(task));
    }
    s_pool.cv.notify_one();
}

} // namespace SL
