#pragma once

#include "liquid_glass/renderer/backdrop.hpp"
#include "liquid_glass/renderer/compositor.hpp"
#include "liquid_glass/renderer/dual_kawase.hpp"
#include "liquid_glass/renderer/surface_field.hpp"
#include "liquid_glass/renderer/timing.hpp"

#include <cstdint>
#include <string>

namespace liquid_glass::renderer {

enum class RuntimeState : std::uint8_t {
    uninitialized,
    creating,
    ready,
    suspended,
    device_lost,
    recreating,
    disabled,
    destroyed,
};

class ReferenceHarness final {
public:
    ReferenceHarness(std::uint32_t width, std::uint32_t height) noexcept;

    [[nodiscard]] bool initialize() noexcept;
    [[nodiscard]] bool resize(std::uint32_t width, std::uint32_t height) noexcept;
    [[nodiscard]] bool render(
        float time_seconds,
        const core::MaterialSettings& material,
        const SurfaceGeometry& geometry,
        const Interaction& interaction = {}) noexcept;
    [[nodiscard]] bool save_ppm(const std::string& path) const noexcept;
    [[nodiscard]] std::uint64_t capture_digest() const noexcept;
    [[nodiscard]] const FrameTiming& last_timing() const noexcept { return timing_; }

    void set_layer_mode(LayerMode mode) noexcept { layer_mode_ = mode; }
    void set_provider_status(BackdropStatus status) noexcept { provider_.set_status(status); }
    void suspend() noexcept;
    void simulate_device_loss() noexcept;
    [[nodiscard]] bool recover() noexcept;

    // Deterministic transaction seam for unit tests. It models a candidate
    // resource-build failure before commit; it is not evidence of a real OOM.
    void fail_next_resource_build_for_testing() noexcept {
        fail_next_resource_build_for_testing_ = true;
    }

    // Deterministic fallback transaction seam. It rejects the candidate before
    // composition; it is not evidence of a real allocation failure or OOM.
    void fail_next_fallback_build_for_testing() noexcept {
        fail_next_fallback_build_for_testing_ = true;
    }

    [[nodiscard]] RuntimeState state() const noexcept { return state_; }
    [[nodiscard]] const Image& output() const noexcept { return output_; }
    [[nodiscard]] const BackdropFrame& last_frame() const noexcept { return frame_; }

private:
    bool rebuild_resources(std::uint32_t width, std::uint32_t height) noexcept;

    std::uint32_t width_{};
    std::uint32_t height_{};
    RuntimeState state_{RuntimeState::uninitialized};
    LayerMode layer_mode_{LayerMode::physical_stack};
    StaticTestProvider provider_;
    DualKawaseGraph blur_{};
    SurfaceField field_{};
    BackdropFrame frame_{};
    Image output_{};
    CpuFrameTimer timer_{};
    FrameTiming timing_{};
    bool fail_next_resource_build_for_testing_{};
    bool fail_next_fallback_build_for_testing_{};
};

}  // namespace liquid_glass::renderer
