#pragma once

#include "liquid_glass/core/material.hpp"
#include "liquid_glass/renderer/dual_kawase.hpp"
#include "liquid_glass/renderer/surface_field.hpp"

#include <array>
#include <cstdint>

namespace liquid_glass::renderer {

enum class LayerMode : std::uint8_t {
    physical_stack,
    shared_backdrop,
    native_solid,
    compatibility_blur,
};

struct Interaction final {
    std::array<float, 2> pointer_uv{0.5F, 0.5F};
    std::array<float, 2> velocity_px{};
    float pressure{};
    bool hovered{};
    bool pressed{};
};

class ElasticResponse final {
public:
    void reset() noexcept;
    void set_target(std::array<float, 2> target) noexcept { target_ = target; }
    [[nodiscard]] std::array<float, 2> advance(float delta_seconds, float response) noexcept;
    [[nodiscard]] std::array<float, 2> value() const noexcept { return value_; }

private:
    std::array<float, 2> value_{};
    std::array<float, 2> velocity_{};
    std::array<float, 2> target_{};
};

[[nodiscard]] Image composite_reference(
    const Image& sharp,
    const Image& blurred,
    const SurfaceField& field,
    const core::MaterialSettings& material,
    const Interaction& interaction,
    LayerMode mode,
    float time_seconds) noexcept;

}  // namespace liquid_glass::renderer
