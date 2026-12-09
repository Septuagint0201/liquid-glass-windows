#pragma once

#include "liquid_glass/renderer/backdrop.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11Texture2D;
struct IDXGISwapChain1;

namespace liquid_glass::platform::windows {

struct DeviceNegotiationCapabilities final {
    std::uint32_t feature_level{};
    bool bgra_support{};
    bool fp16_render_target{};
};

enum class DesktopDuplicationResult : std::uint8_t {
    none,
    valid,
    pointer_only,
    wait_timeout,
    access_lost,
    device_removed,
    device_reset,
    protected_content,
    failure,
};

enum class DesktopFrameFreshness : std::uint8_t {
    none,
    content,
    pointer_only,
    invalid,
};

[[nodiscard]] DesktopFrameFreshness classify_desktop_frame_freshness(
    std::int64_t last_present_time_qpc,
    std::uint32_t accumulated_frames,
    std::uint32_t metadata_bytes) noexcept;

enum class PresentStatus : std::uint8_t {
    presented,
    occluded,
    device_removed,
    device_reset,
    failure,
};

struct PresentResult final {
    PresentStatus status{PresentStatus::failure};
    std::int32_t native_result{};

    [[nodiscard]] bool presented() const noexcept {
        return status == PresentStatus::presented;
    }
};

[[nodiscard]] PresentResult classify_present_result(std::int32_t native_result) noexcept;

enum class PresenterResizeStage : std::uint8_t {
    ready,
    output_unbound,
    context_flushed,
    render_target_released,
    buffers_resized,
    render_target_recreated,
    failed,
};

[[nodiscard]] bool valid_presenter_resize_transition(
    PresenterResizeStage from,
    PresenterResizeStage to) noexcept;

class D3D11Device final {
public:
    D3D11Device() noexcept;
    ~D3D11Device();
    D3D11Device(const D3D11Device&) = delete;
    D3D11Device& operator=(const D3D11Device&) = delete;

    [[nodiscard]] bool initialize(bool enable_debug_layer) noexcept;
    void shutdown() noexcept;
    [[nodiscard]] bool ready() const noexcept;
    [[nodiscard]] ID3D11Device* device() const noexcept;
    [[nodiscard]] ID3D11DeviceContext* context() const noexcept;
    [[nodiscard]] const DeviceNegotiationCapabilities& capabilities() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct GpuBackdropFrame final {
    ID3D11Texture2D* texture{};
    std::uint64_t sequence{};
    std::uint64_t acquisition_sequence{};
    std::uint64_t content_sequence{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int64_t last_present_time_qpc{};
    std::int64_t last_mouse_update_time_qpc{};
    std::uint32_t accumulated_frames{};
    std::uint32_t metadata_bytes{};
    std::int32_t native_result{};
    liquid_glass::renderer::BackdropStatus status{
        liquid_glass::renderer::BackdropStatus::unavailable};
    DesktopDuplicationResult result{DesktopDuplicationResult::none};
    DesktopFrameFreshness freshness{DesktopFrameFreshness::none};
    bool hdr{};
};

struct DesktopOutputGeometry final {
    std::int32_t left{};
    std::int32_t top{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t rotation{};
};

class DesktopDuplicationSession final {
public:
    DesktopDuplicationSession() noexcept;
    ~DesktopDuplicationSession();
    DesktopDuplicationSession(const DesktopDuplicationSession&) = delete;
    DesktopDuplicationSession& operator=(const DesktopDuplicationSession&) = delete;

    [[nodiscard]] bool initialize(D3D11Device& device, std::uint32_t output_index) noexcept;
    [[nodiscard]] GpuBackdropFrame acquire(std::uint32_t timeout_ms) noexcept;
    [[nodiscard]] DesktopOutputGeometry output_geometry() const noexcept;
    void release() noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class DirectCompositionPresenter final {
public:
    DirectCompositionPresenter() noexcept;
    ~DirectCompositionPresenter();
    DirectCompositionPresenter(const DirectCompositionPresenter&) = delete;
    DirectCompositionPresenter& operator=(const DirectCompositionPresenter&) = delete;

    [[nodiscard]] bool initialize(
        D3D11Device& device,
        void* native_window,
        std::uint32_t width,
        std::uint32_t height) noexcept;
    [[nodiscard]] PresentResult present() noexcept;
    [[nodiscard]] bool resize(std::uint32_t width, std::uint32_t height) noexcept;
    [[nodiscard]] PresenterResizeStage resize_stage() const noexcept;
    [[nodiscard]] ID3D11RenderTargetView* render_target() const noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

inline constexpr std::size_t gpu_timestamp_query_ring_capacity = 8U;
inline constexpr std::size_t gpu_timestamp_query_no_slot =
    gpu_timestamp_query_ring_capacity;

enum class GpuTimestampSlotPhase : std::uint8_t {
    available,
    recording,
    pending,
};

enum class GpuTimestampResolution : std::uint8_t {
    not_ready,
    valid,
    disjoint,
    failed,
};

struct GpuTimestampStatistics final {
    std::uint64_t submitted{};
    std::uint64_t pending{};
    std::uint64_t resolved_valid{};
    std::uint64_t disjoint{};
    std::uint64_t failed{};
    std::uint64_t dropped{};
};

// Pure state model shared by the D3D11 implementation and contract tests. A
// pending slot is never overwritten. Resolution may happen out of submission
// order because every poll inspects every pending slot once with DONOTFLUSH.
struct GpuTimestampRingState final {
    std::array<GpuTimestampSlotPhase, gpu_timestamp_query_ring_capacity> slots{};
    std::size_t next_slot{};
    GpuTimestampStatistics statistics{};
    bool operational{true};
};

[[nodiscard]] constexpr std::size_t gpu_timestamp_reserve_slot(
    GpuTimestampRingState& state) noexcept {
    if (!state.operational) {
        return gpu_timestamp_query_no_slot;
    }
    for (std::size_t offset = 0U; offset < state.slots.size(); ++offset) {
        const std::size_t slot = (state.next_slot + offset) % state.slots.size();
        if (state.slots[slot] == GpuTimestampSlotPhase::available) {
            state.slots[slot] = GpuTimestampSlotPhase::recording;
            state.next_slot = (slot + 1U) % state.slots.size();
            return slot;
        }
    }
    ++state.statistics.dropped;
    return gpu_timestamp_query_no_slot;
}

[[nodiscard]] constexpr bool gpu_timestamp_submit_slot(
    GpuTimestampRingState& state,
    std::size_t slot) noexcept {
    if (!state.operational || slot >= state.slots.size() ||
        state.slots[slot] != GpuTimestampSlotPhase::recording) {
        return false;
    }
    state.slots[slot] = GpuTimestampSlotPhase::pending;
    ++state.statistics.submitted;
    ++state.statistics.pending;
    return true;
}

[[nodiscard]] constexpr bool gpu_timestamp_resolve_slot(
    GpuTimestampRingState& state,
    std::size_t slot,
    GpuTimestampResolution resolution) noexcept {
    if (!state.operational || slot >= state.slots.size() ||
        state.slots[slot] != GpuTimestampSlotPhase::pending) {
        return false;
    }
    if (resolution == GpuTimestampResolution::not_ready) {
        return true;
    }
    state.slots[slot] = GpuTimestampSlotPhase::available;
    --state.statistics.pending;
    switch (resolution) {
    case GpuTimestampResolution::valid:
        ++state.statistics.resolved_valid;
        return true;
    case GpuTimestampResolution::disjoint:
        ++state.statistics.disjoint;
        return true;
    case GpuTimestampResolution::failed:
        ++state.statistics.failed;
        return true;
    case GpuTimestampResolution::not_ready:
        return true;
    }
    return false;
}

constexpr void gpu_timestamp_fail_pending(GpuTimestampRingState& state) noexcept {
    for (auto& slot : state.slots) {
        if (slot == GpuTimestampSlotPhase::pending) {
            ++state.statistics.failed;
            --state.statistics.pending;
        }
        slot = GpuTimestampSlotPhase::available;
    }
    state.operational = false;
}

[[nodiscard]] constexpr bool gpu_timestamp_ring_drained(
    const GpuTimestampRingState& state) noexcept {
    if (state.statistics.pending != 0U) {
        return false;
    }
    for (const auto slot : state.slots) {
        if (slot != GpuTimestampSlotPhase::available) {
            return false;
        }
    }
    return true;
}

constexpr void gpu_timestamp_reset_state(GpuTimestampRingState& state) noexcept {
    state = {};
}

enum class GpuTimestampBeginResult : std::uint8_t {
    recording,
    dropped,
    failed,
};

struct GpuTimingSample final {
    std::uint64_t frame_id{};
    double milliseconds{};
};

struct GpuTimestampPollResult final {
    std::array<GpuTimingSample, gpu_timestamp_query_ring_capacity> valid_samples{};
    std::size_t valid_sample_count{};
    std::int32_t native_result{};
    bool fatal_error{};
};

class GpuTimestampQueries final {
public:
    GpuTimestampQueries() noexcept;
    ~GpuTimestampQueries();
    GpuTimestampQueries(const GpuTimestampQueries&) = delete;
    GpuTimestampQueries& operator=(const GpuTimestampQueries&) = delete;

    [[nodiscard]] bool initialize(D3D11Device& device) noexcept;
    [[nodiscard]] GpuTimestampBeginResult begin(
        ID3D11DeviceContext* context,
        std::uint64_t frame_id) noexcept;
    [[nodiscard]] bool end(ID3D11DeviceContext* context) noexcept;
    [[nodiscard]] GpuTimestampPollResult poll(ID3D11DeviceContext* context) noexcept;
    [[nodiscard]] GpuTimestampStatistics statistics() const noexcept;
    [[nodiscard]] bool ready() const noexcept;
    [[nodiscard]] bool failed() const noexcept;
    [[nodiscard]] std::int32_t last_native_result() const noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool initialization_failed_{};
    std::int32_t initialization_native_result_{};
};

}  // namespace liquid_glass::platform::windows
