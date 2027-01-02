#pragma once

// Work the menus hand to helper threads (the Vita's two other cores): a page's pictures decoded while a transition holds the
// page out of sight, the showroom figures worked out while the menus are idle. A job runs once, on a helper or, when the
// thread that needs it gets there first, on that thread (finish()); its result is read once done() says so.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>

namespace gt4r::menu {

class HelperJob {
public:
    explicit HelperJob(std::function<void()> work) : work_(std::move(work)) {}
    HelperJob(const HelperJob&) = delete;
    HelperJob& operator=(const HelperJob&) = delete;

    // Whether its work has run (or it was dropped): what it made may be read.
    bool done() const { return state_.load(std::memory_order_acquire) == kDone; }
    // Runs its work here when no helper has started it, else waits for the helper.
    void finish();
    // Dropped when no helper has started it (its work never runs; true); a running one finishes.
    bool cancel();

private:
    friend struct HelperPool;
    static constexpr int kQueued = 0, kRunning = 1, kDone = 2;
    bool claim() {
        int e = kQueued;
        return state_.compare_exchange_strong(e, kRunning, std::memory_order_acq_rel);
    }
    void complete();
    std::function<void()> work_;
    std::atomic<int> state_{kQueued};
    std::mutex m_;
    std::condition_variable cv_;
};

// Whether the menus decode pictures and work out figures on helper threads: on the Vita; elsewhere with
// GT4R_MENU_HELPERS=1 (the pictures and figures are the same; a page's pictures are only ready a few pictures later).
bool menu_helpers();
// Pictures on the helpers for a page drawn out of sight (Project::image's, the page drawer's disc pictures): what a
// transition waiting for the page waits for.
std::atomic<int>& pictures_decoding();
// Queued for the helpers (started the first time). A picture's job goes before any `later` job not yet started (the
// figures: a slice of them at a time).
void start_helper_job(std::shared_ptr<HelperJob> job, bool later = false);

} // namespace gt4r::menu
