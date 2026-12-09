#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace liquid_glass::core {

struct MaterialSettings final {
    float blur_mix{0.72F};
    float refraction_px{8.0F};
    float dispersion_px{1.5F};
    float opacity{0.82F};

    float rim_strength{0.32F};
    float specular_strength{0.28F};
    float roughness{0.34F};
    float noise_strength{0.018F};

    std::array<float, 4> tint{0.94F, 0.98F, 1.0F, 1.0F};
    float response{0.55F};
};

// Mirrors the four float4 registers in shaders/liquid_glass_common.hlsli.
// Keep this POD type free of Windows, Windhawk, and symbol-resolution types.
struct alignas(16) MaterialConstants final {
    std::array<float, 4> optics{};
    std::array<float, 4> lighting{};
    std::array<float, 4> tint{};
    std::array<float, 4> dynamics{};
};

[[nodiscard]] MaterialSettings normalize(MaterialSettings settings) noexcept;

[[nodiscard]] MaterialConstants make_constants(
    const MaterialSettings& settings,
    std::array<float, 2> motion_px,
    float time_seconds) noexcept;

static_assert(std::is_standard_layout_v<MaterialConstants>);
static_assert(std::is_trivially_copyable_v<MaterialConstants>);
static_assert(sizeof(MaterialConstants) == 64U);
static_assert(alignof(MaterialConstants) == 16U);

}  // namespace liquid_glass::core
