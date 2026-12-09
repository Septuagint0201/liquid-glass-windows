#pragma once
#include <atomic>

namespace lg_runtime {
// One dispatcher activation per TAP. A rejected pending delegate may still be
// delivered, but cannot enter UI work after the worker sees it as retired.
// Once entered, only the UI owner may acknowledge that cleanup has finished.
class UiActivation final {
    enum class Stage { idle, queued, executing, active, retired };
    std::atomic<Stage> stage_{Stage::idle};
public:
    bool queue() noexcept {
        auto expected=Stage::idle;
        return stage_.compare_exchange_strong(expected,Stage::queued);
    }
    bool enter() noexcept {
        auto expected=Stage::queued;
        return stage_.compare_exchange_strong(expected,Stage::executing);
    }
    void started() noexcept {
        auto expected=Stage::executing;
        (void)stage_.compare_exchange_strong(expected,Stage::active);
    }
    bool reject_pending() noexcept {
        auto expected=Stage::queued;
        return stage_.compare_exchange_strong(expected,Stage::retired);
    }
    void retire_ui() noexcept {
        auto expected=Stage::active;
        if(!stage_.compare_exchange_strong(expected,Stage::retired)) {
            expected=Stage::executing;
            (void)stage_.compare_exchange_strong(expected,Stage::retired);
        }
    }
    bool requested() const noexcept { return stage_.load()!=Stage::idle; }
    bool finished() const noexcept { return stage_.load()==Stage::retired; }
};
}
