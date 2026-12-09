#include "liquid_glass/core/material.hpp"

#include <algorithm>
#include <cmath>

namespace liquid_glass::core {
namespace {

[[nodiscard]] float finite_or(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

[[nodiscard]] float clamp_finite(
    float value,
    float minimum,
    float maximum,
    float fallback) noexcept {
    return std::clamp(finite_or(value, fallback), minimum, maximum);
}

}  // namespace

MaterialSettings normalize(MaterialSettings settings) noexcept {
    const MaterialSettings defaults{};

    settings.blur_mix = clamp_finite(settings.blur_mix, 0.0F, 1.0F, defaults.blur_mix);
    settings.refraction_px =
        clamp_finite(settings.refraction_px, 0.0F, 64.0F, defaults.refraction_px);
    settings.dispersion_px =
        clamp_finite(settings.dispersion_px, 0.0F, 12.0F, defaults.dispersion_px);
    settings.opacity = clamp_finite(settings.opacity, 0.0F, 1.0F, defaults.opacity);
    settings.rim_strength =
        clamp_finite(settings.rim_strength, 0.0F, 2.0F, defaults.rim_strength);
    settings.specular_strength = clamp_finite(
        settings.specular_strength,
        0.0F,
        2.0F,
        defaults.specular_strength);
    settings.roughness =
        clamp_finite(settings.roughness, 0.02F, 1.0F, defaults.roughness);
    settings.noise_strength = clamp_finite(
        settings.noise_strength,
        0.0F,
        0.25F,
        defaults.noise_strength);
    settings.response = clamp_finite(settings.response, 0.0F, 1.0F, defaults.response);

    for (std::size_t index = 0; index < settings.tint.size(); ++index) {
        settings.tint[index] =
            clamp_finite(settings.tint[index], 0.0F, 1.0F, defaults.tint[index]);
    }

    return settings;
}

MaterialConstants make_constants(
    const MaterialSettings& settings,
    std::array<float, 2> motion_px,
    float time_seconds) noexcept {
    const auto safe = normalize(settings);
    motion_px[0] = clamp_finite(motion_px[0], -128.0F, 128.0F, 0.0F);
    motion_px[1] = clamp_finite(motion_px[1], -128.0F, 128.0F, 0.0F);
    time_seconds = finite_or(time_seconds, 0.0F);

    return MaterialConstants{
        .optics = {
            safe.blur_mix,
            safe.refraction_px,
            safe.dispersion_px,
            safe.opacity,
        },
        .lighting = {
            safe.rim_strength,
            safe.specular_strength,
            safe.roughness,
            safe.noise_strength,
        },
        .tint = safe.tint,
        .dynamics = {
            motion_px[0],
            motion_px[1],
            safe.response,
            time_seconds,
        },
    };
}

}  // namespace liquid_glass::core
