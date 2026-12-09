#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <unordered_set>

namespace liquid_glass::taskbar {

enum class SurfaceEventKind : std::uint8_t {
    create,
    geometry,
    interaction,
    style,
    device_lost,
    destroy,
};

struct SurfaceSnapshot final {
    std::uint64_t surface_id{};
    std::uint64_t sequence{};
    std::uint32_t pixel_width{};
    std::uint32_t pixel_height{};
    float dpi_scale{1.0F};
    float pointer_x{};
    float pointer_y{};
    bool visible{};
    bool hovered{};
    bool pressed{};
};

struct SurfaceEvent final {
    SurfaceEventKind kind{SurfaceEventKind::geometry};
    SurfaceSnapshot snapshot{};
};

class SnapshotQueue final {
public:
    explicit SnapshotQueue(std::size_t capacity) noexcept;

    [[nodiscard]] bool push(SurfaceEvent event) noexcept;
    [[nodiscard]] bool pop(SurfaceEvent& event) noexcept;
    void clear() noexcept;

    [[nodiscard]] std::size_t size() const noexcept { return events_.size(); }
    [[nodiscard]] bool resync_required() const noexcept { return resync_required_; }

private:
    [[nodiscard]] static bool coalescible(SurfaceEventKind kind) noexcept;
    [[nodiscard]] bool erase_oldest_coalescible() noexcept;

    std::size_t capacity_{};
    std::deque<SurfaceEvent> events_{};
    std::unordered_set<std::uint64_t> live_surfaces_{};
    bool resync_required_{};
};

}  // namespace liquid_glass::taskbar
