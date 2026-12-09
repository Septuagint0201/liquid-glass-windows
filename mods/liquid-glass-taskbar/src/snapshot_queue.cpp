#include "liquid_glass/taskbar/snapshot_queue.hpp"

#include <algorithm>
#include <utility>

namespace liquid_glass::taskbar {

SnapshotQueue::SnapshotQueue(std::size_t capacity) noexcept
    : capacity_(std::max(capacity, std::size_t{1U})) {}

bool SnapshotQueue::coalescible(SurfaceEventKind kind) noexcept {
    return kind == SurfaceEventKind::geometry ||
        kind == SurfaceEventKind::interaction ||
        kind == SurfaceEventKind::style;
}

bool SnapshotQueue::erase_oldest_coalescible() noexcept {
    const auto position = std::find_if(events_.begin(), events_.end(), [](const SurfaceEvent& event) {
        return coalescible(event.kind);
    });
    if (position == events_.end()) {
        return false;
    }
    events_.erase(position);
    return true;
}

bool SnapshotQueue::push(SurfaceEvent event) noexcept {
    if (resync_required_) {
        return false;
    }
    const bool is_create = event.kind == SurfaceEventKind::create;
    const bool is_destroy = event.kind == SurfaceEventKind::destroy;
    const bool is_device_lost = event.kind == SurfaceEventKind::device_lost;
    const bool surface_live = live_surfaces_.contains(event.snapshot.surface_id);
    if ((is_create && surface_live) || (!is_create && !is_device_lost && !surface_live)) {
        resync_required_ = true;
        return false;
    }
    if (is_destroy) {
        std::erase_if(events_, [&event](const SurfaceEvent& queued) {
            return queued.snapshot.surface_id == event.snapshot.surface_id &&
                coalescible(queued.kind);
        });
    }
    if (coalescible(event.kind)) {
        for (auto existing = events_.rbegin(); existing != events_.rend(); ++existing) {
            if (existing->snapshot.surface_id != event.snapshot.surface_id) {
                continue;
            }
            if (existing->kind == SurfaceEventKind::create ||
                existing->kind == SurfaceEventKind::destroy) {
                break;
            }
            if (existing->kind == event.kind) {
                *existing = std::move(event);
                return true;
            }
        }
    }
    if (events_.size() >= capacity_ && !erase_oldest_coalescible()) {
        resync_required_ = true;
        return false;
    }
    events_.push_back(std::move(event));
    if (is_create) {
        live_surfaces_.insert(events_.back().snapshot.surface_id);
    } else if (is_destroy) {
        live_surfaces_.erase(events_.back().snapshot.surface_id);
    }
    return true;
}

bool SnapshotQueue::pop(SurfaceEvent& event) noexcept {
    if (events_.empty()) {
        return false;
    }
    event = std::move(events_.front());
    events_.pop_front();
    return true;
}

void SnapshotQueue::clear() noexcept {
    events_.clear();
    live_surfaces_.clear();
    resync_required_ = false;
}

}  // namespace liquid_glass::taskbar
