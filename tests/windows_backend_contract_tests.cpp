#include "liquid_glass/platform/windows/d3d11_backend.hpp"

#include <windows.h>
#include <dxgi.h>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <type_traits>

namespace {

namespace windows = liquid_glass::platform::windows;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void test_present_classification() {
    require(windows::classify_present_result(S_OK).status == windows::PresentStatus::presented,
        "S_OK must classify as presented");
    require(windows::classify_present_result(DXGI_STATUS_OCCLUDED).status ==
            windows::PresentStatus::occluded,
        "DXGI_STATUS_OCCLUDED must remain distinct from successful presentation");
    require(windows::classify_present_result(DXGI_ERROR_DEVICE_REMOVED).status ==
            windows::PresentStatus::device_removed,
        "device removal must retain its typed reason");
    require(windows::classify_present_result(DXGI_ERROR_DEVICE_RESET).status ==
            windows::PresentStatus::device_reset,
        "device reset must retain its typed reason");
    require(windows::classify_present_result(E_FAIL).status == windows::PresentStatus::failure,
        "unclassified failing HRESULTs must fail closed");
}

void test_allocation_free_default_and_failed_initialization_state() {
    static_assert(std::is_nothrow_default_constructible_v<windows::D3D11Device>);
    static_assert(std::is_nothrow_default_constructible_v<windows::DesktopDuplicationSession>);
    static_assert(std::is_nothrow_default_constructible_v<windows::DirectCompositionPresenter>);
    static_assert(std::is_nothrow_default_constructible_v<windows::GpuTimestampQueries>);

    windows::D3D11Device device;
    require(!device.ready() && device.device() == nullptr && device.context() == nullptr,
        "default D3D11Device construction must remain allocation-free and not ready");

    windows::DesktopDuplicationSession duplication;
    require(!duplication.initialize(device, 0U) &&
            duplication.output_geometry().width == 0U,
        "failed duplication initialization must not leave a pseudo-ready output");

    windows::DirectCompositionPresenter presenter;
    require(!presenter.initialize(device, nullptr, 640U, 480U) &&
            presenter.resize_stage() == windows::PresenterResizeStage::failed &&
            presenter.render_target() == nullptr && !presenter.present().presented(),
        "failed presenter initialization must expose no target or presentable state");

    windows::GpuTimestampQueries timestamps;
    require(!timestamps.initialize(device) && !timestamps.ready() && timestamps.failed() &&
            timestamps.last_native_result() == static_cast<std::int32_t>(E_INVALIDARG),
        "failed timestamp initialization must remain typed without a pseudo-ready query ring");
    timestamps.shutdown();
    require(!timestamps.ready() && !timestamps.failed() &&
            timestamps.last_native_result() == 0,
        "explicit timestamp shutdown must clear the failed initialization report");
}

void test_desktop_frame_freshness() {
    require(windows::classify_desktop_frame_freshness(0, 0U, 0U) ==
            windows::DesktopFrameFreshness::pointer_only,
        "zero LastPresentTime must be classified as pointer-only");
    require(windows::classify_desktop_frame_freshness(0, 3U, 0U) ==
            windows::DesktopFrameFreshness::invalid,
        "mixed zero presentation and non-zero accumulation must fail closed");
    require(windows::classify_desktop_frame_freshness(0, 0U, 16U) ==
            windows::DesktopFrameFreshness::invalid,
        "mixed zero presentation and non-zero desktop metadata must fail closed");
    require(windows::classify_desktop_frame_freshness(42, 1U, 0U) ==
            windows::DesktopFrameFreshness::content,
        "positive presentation time plus accumulated content must classify as content");
    require(windows::classify_desktop_frame_freshness(42, 1U, 16U) ==
            windows::DesktopFrameFreshness::content,
        "desktop metadata may accompany a fresh accumulated content frame");
    require(windows::classify_desktop_frame_freshness(42, 0U, 0U) ==
            windows::DesktopFrameFreshness::invalid,
        "a timestamp without accumulated content must fail closed");
    require(windows::classify_desktop_frame_freshness(-1, 1U, 0U) ==
            windows::DesktopFrameFreshness::invalid,
        "negative provider timestamps must fail closed");
    require(windows::classify_desktop_frame_freshness(0, 3U, 16U) ==
            windows::DesktopFrameFreshness::invalid,
        "any mixed pointer/content tuple must remain invalid");
}

void test_resize_transition_contract() {
    using enum windows::PresenterResizeStage;
    require(windows::valid_presenter_resize_transition(ready, output_unbound),
        "resize must begin by unbinding the output merger");
    require(windows::valid_presenter_resize_transition(output_unbound, context_flushed),
        "resize must flush after unbinding");
    require(windows::valid_presenter_resize_transition(context_flushed, render_target_released),
        "resize must release its RTV after the flush");
    require(windows::valid_presenter_resize_transition(render_target_released, buffers_resized),
        "ResizeBuffers must follow release of back-buffer references");
    require(windows::valid_presenter_resize_transition(buffers_resized, render_target_recreated) &&
            windows::valid_presenter_resize_transition(render_target_recreated, ready),
        "a successful resize must recreate the RTV before returning ready");
    require(windows::valid_presenter_resize_transition(
            render_target_released, render_target_recreated),
        "a failed ResizeBuffers call may reacquire the unchanged back buffer");
    require(!windows::valid_presenter_resize_transition(ready, buffers_resized),
        "the contract must reject ResizeBuffers while output references remain bound");
    require(!windows::valid_presenter_resize_transition(output_unbound, render_target_released),
        "the contract must reject releasing the RTV before the context flush");

    windows::DirectCompositionPresenter uninitialized;
    require(uninitialized.resize_stage() == failed && !uninitialized.resize(640U, 480U),
        "an uninitialized presenter must remain failed instead of attempting ResizeBuffers");
}

void test_gpu_timestamp_ring_state_contract() {
    windows::GpuTimestampRingState wrap{};
    for (std::size_t expected = 0U;
         expected < windows::gpu_timestamp_query_ring_capacity;
         ++expected) {
        const std::size_t slot = windows::gpu_timestamp_reserve_slot(wrap);
        require(slot == expected, "ring cursor must visit each fixed slot in order");
        require(windows::gpu_timestamp_submit_slot(wrap, slot),
            "a recording slot must become pending exactly once");
        require(windows::gpu_timestamp_resolve_slot(
                wrap, slot, windows::GpuTimestampResolution::valid),
            "a pending timestamp must resolve to a valid sample");
    }
    require(windows::gpu_timestamp_reserve_slot(wrap) == 0U,
        "the fixed-capacity cursor must wrap without reallocating");
    require(windows::gpu_timestamp_submit_slot(wrap, 0U),
        "the wrapped slot must remain reusable after resolution");
    require(windows::gpu_timestamp_resolve_slot(
            wrap, 0U, windows::GpuTimestampResolution::valid),
        "the wrapped sample must resolve normally");
    require(wrap.statistics.submitted ==
            windows::gpu_timestamp_query_ring_capacity + 1U &&
            wrap.statistics.resolved_valid == wrap.statistics.submitted &&
            windows::gpu_timestamp_ring_drained(wrap),
        "wrap must preserve submitted/resolved accounting and leave no in-flight slot");

    windows::GpuTimestampRingState full{};
    std::array<std::size_t, windows::gpu_timestamp_query_ring_capacity> slots{};
    for (std::size_t index = 0U; index < slots.size(); ++index) {
        slots[index] = windows::gpu_timestamp_reserve_slot(full);
        require(slots[index] == index &&
                windows::gpu_timestamp_submit_slot(full, slots[index]),
            "each capacity slot must accept one pending sample");
    }
    require(windows::gpu_timestamp_reserve_slot(full) ==
            windows::gpu_timestamp_query_no_slot &&
            full.statistics.dropped == 1U &&
            full.statistics.pending == windows::gpu_timestamp_query_ring_capacity,
        "a full ring must drop the new measurement without overwriting in-flight slots");

    require(windows::gpu_timestamp_resolve_slot(
            full, slots[5], windows::GpuTimestampResolution::valid) &&
            windows::gpu_timestamp_resolve_slot(
                full, slots[0], windows::GpuTimestampResolution::not_ready),
        "polling must permit later slots to resolve while an earlier slot stays pending");
    require(full.statistics.resolved_valid == 1U &&
            full.statistics.pending == windows::gpu_timestamp_query_ring_capacity - 1U,
        "out-of-order readiness must update only the ready slot");
    require(windows::gpu_timestamp_reserve_slot(full) == slots[5] &&
            windows::gpu_timestamp_submit_slot(full, slots[5]),
        "only the resolved slot may be reused after a full-ring drop");
    require(windows::gpu_timestamp_resolve_slot(
            full, slots[5], windows::GpuTimestampResolution::disjoint) &&
            full.statistics.disjoint == 1U,
        "a disjoint sample must be explicit and must never become a duration");
    require(windows::gpu_timestamp_resolve_slot(
            full, slots[6], windows::GpuTimestampResolution::failed) &&
            full.statistics.failed == 1U,
        "a failed sample must be counted separately from disjoint and valid samples");
    require(!windows::gpu_timestamp_ring_drained(full),
        "remaining pending samples must keep a bounded drain incomplete");
    windows::gpu_timestamp_fail_pending(full);
    require(!full.operational && full.statistics.pending == 0U &&
            full.statistics.submitted == full.statistics.resolved_valid +
                full.statistics.disjoint + full.statistics.failed &&
            windows::gpu_timestamp_ring_drained(full),
        "fatal query failure must fail closed, classify every submitted slot, and drain the ring");

    windows::gpu_timestamp_reset_state(full);
    require(full.operational && full.next_slot == 0U &&
            full.statistics.submitted == 0U && full.statistics.pending == 0U &&
            full.statistics.resolved_valid == 0U && full.statistics.disjoint == 0U &&
            full.statistics.failed == 0U && full.statistics.dropped == 0U &&
            windows::gpu_timestamp_ring_drained(full),
        "explicit reset must restore an empty operational ring and clear all counters");
}

}  // namespace

int main() {
    test_allocation_free_default_and_failed_initialization_state();
    test_present_classification();
    test_desktop_frame_freshness();
    test_resize_transition_contract();
    test_gpu_timestamp_ring_state_contract();
    std::cout << "PASS: D3D11 present, resize, freshness, and non-blocking "
                 "timestamp-ring state contracts\n";
    return EXIT_SUCCESS;
}
