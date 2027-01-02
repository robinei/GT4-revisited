#include "gt4r/menu/helper_threads.h"

#include <cstdlib>
#include <deque>
#include <thread>
#include <vector>

#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#endif

namespace gt4r::menu {

void HelperJob::complete() {
    {
        const std::lock_guard<std::mutex> lock(m_);
        state_.store(kDone, std::memory_order_release);
    }
    cv_.notify_all();
}

void HelperJob::finish() {
    if (claim()) {
        work_();
        work_ = nullptr;
        return complete();
    }
    std::unique_lock<std::mutex> lock(m_);
    cv_.wait(lock, [this] { return done(); });
}

bool HelperJob::cancel() {
    if (!claim()) return false;
    work_ = nullptr;
    complete();
    return true;
}

// Two threads (the Vita's cores besides the one the game runs on), started when first given work, ended at exit.
struct HelperPool {
    static constexpr int kThreads = 2;
    std::mutex m;
    std::condition_variable wake;
    std::deque<std::shared_ptr<HelperJob>> now, later;
    std::vector<std::thread> threads;
    bool quit = false;

    ~HelperPool() {
        {
            const std::lock_guard<std::mutex> lock(m);
            quit = true;
        }
        wake.notify_all();
        for (std::thread& t : threads) t.join();
    }
    void add(std::shared_ptr<HelperJob> job, bool slow) {
        {
            const std::lock_guard<std::mutex> lock(m);
            (slow ? later : now).push_back(std::move(job));
            if (threads.empty())
                for (int i = 0; i < kThreads; ++i) threads.emplace_back([this] { run(); });
        }
        wake.notify_one();
    }
    void run() {
#if defined(__vita__)
        sceKernelChangeThreadCpuAffinityMask(0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2); // (not the game's core)
#endif
        for (;;) {
            std::shared_ptr<HelperJob> job;
            {
                std::unique_lock<std::mutex> lock(m);
                wake.wait(lock, [this] { return quit || !now.empty() || !later.empty(); });
                if (quit) return;
                std::deque<std::shared_ptr<HelperJob>>& q = now.empty() ? later : now;
                job = std::move(q.front());
                q.pop_front();
            }
            if (job->claim()) {
                job->work_();
                job->work_ = nullptr;
                job->complete();
            }
        }
    }
};

bool menu_helpers() {
#if defined(__vita__)
    return true;
#else
    static const bool on = [] {
        const char* e = std::getenv("GT4R_MENU_HELPERS");
        return e && *e && *e != '0';
    }();
    return on;
#endif
}

std::atomic<int>& pictures_decoding() {
    static std::atomic<int> n{0};
    return n;
}

void start_helper_job(std::shared_ptr<HelperJob> job, bool later) {
    static HelperPool pool;
    pool.add(std::move(job), later);
}

} // namespace gt4r::menu
