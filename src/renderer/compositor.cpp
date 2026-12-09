#include "liquid_glass/renderer/compositor.hpp"

#include <algorithm>
#include <cmath>
#include <new>

namespace liquid_glass::renderer {
namespace {

[[nodiscard]] float finite_or(float value, float fallback) noexcept {
    return std::isfinite(value) ? value : fallback;
}

[[nodiscard]] float noise(float x, float y) noexcept {
    const float dot = x * 0.06711056F + y * 0.00583715F;
    return std::fmod(
        52.9829189F * std::fmod(dot - std::floor(dot), 1.0F),
        1.0F);
}

[[nodiscard]] Rgba sample_dispersed(
    const Image& source,
    float u,
    float v,
    float direction_x,
    float direction_y,
    float amount_px) noexcept {
    const float width = static_cast<float>(std::max(source.width(), 1U));
    const float height = static_cast<float>(std::max(source.height(), 1U));
    const float du = direction_x * amount_px / width;
    const float dv = direction_y * amount_px / height;
    const Rgba red = source.sample(u + du, v + dv);
    const Rgba green = source.sample(u, v);
    const Rgba blue = source.sample(u - du, v - dv);
    return {red.r, green.g, blue.b, 1.0F};
}

[[nodiscard]] Rgba premultiply_rgba(Rgba value) noexcept {
    value = clamp_rgba(value);
    value.r *= value.a;
    value.g *= value.a;
    value.b *= value.a;
    return value;
}

}  // namespace

void ElasticResponse::reset() noexcept {
    value_ = {};
    velocity_ = {};
    target_ = {};
}

std::array<float, 2> ElasticResponse::advance(
    float delta_seconds,
    float response) noexcept {
    const float dt = std::clamp(finite_or(delta_seconds, 0.0F), 0.0F, 0.1F);
    const float stiffness = 18.0F + 44.0F * clamp01(response);
    const float damping = 7.0F + 8.0F * clamp01(response);
    for (std::size_t index = 0; index < value_.size(); ++index) {
        const float acceleration = (target_[index] - value_[index]) * stiffness -
            velocity_[index] * damping;
        velocity_[index] += acceleration * dt;
        value_[index] += velocity_[index] * dt;
    }
    return value_;
}

Image composite_reference(
    const Image& sharp,
    const Image& blurred,
    const SurfaceField& field,
    const core::MaterialSettings& material,
    const Interaction& interaction,
    LayerMode mode,
    float time_seconds) noexcept {
    try {
        (void)time_seconds;
        const auto safe = core::normalize(material);
        if (mode == LayerMode::native_solid) {
            Image output(field.width(), field.height(), {});
            for (std::uint32_t y = 0; y < output.height(); ++y) {
                for (std::uint32_t x = 0; x < output.width(); ++x) {
                    const SurfaceSample sample = field.sample(x, y);
                    output.at(x, y) = premultiply_rgba({
                        0.12F * safe.tint[0],
                        0.13F * safe.tint[1],
                        0.15F * safe.tint[2],
                        sample.coverage,
                    });
                }
            }
            return output;
        }
        if (sharp.empty() || blurred.empty() || sharp.width() != blurred.width() ||
            sharp.height() != blurred.height()) {
            return {};
        }
        Image output(sharp.width(), sharp.height(), {});
        const float width = static_cast<float>(std::max(sharp.width(), 1U));
        const float height = static_cast<float>(std::max(sharp.height(), 1U));
        const bool compatibility = mode == LayerMode::compatibility_blur;

        for (std::uint32_t y = 0; y < output.height(); ++y) {
            for (std::uint32_t x = 0; x < output.width(); ++x) {
                const float u = (static_cast<float>(x) + 0.5F) / width;
                const float v = (static_cast<float>(y) + 0.5F) / height;
                const SurfaceSample sample = field.sample(x, y);
                // Magnitude encodes lens slope; renormalization recreates the
                // medial-axis discontinuity in both refraction and dispersion.
                const float nx = sample.normal_x;
                const float ny = sample.normal_y;
                const float interaction_x = (interaction.pointer_uv[0] - 0.5F) *
                    (interaction.hovered ? 0.7F : 0.0F);
                const float interaction_y = (interaction.pointer_uv[1] - 0.5F) *
                    (interaction.hovered ? 0.7F : 0.0F);
                const float press = interaction.pressed
                    ? 0.65F + interaction.pressure * 0.35F
                    : 0.0F;
                const float refraction = compatibility
                    ? 0.0F
                    : safe.refraction_px * (1.0F + press * 0.2F);
                const float du = compatibility
                    ? 0.0F
                    : (nx * refraction + interaction_x * safe.response) / width;
                const float dv = compatibility
                    ? 0.0F
                    : (ny * refraction + interaction_y * safe.response) / height;
                const Rgba refracted = sample_dispersed(
                    sharp,
                    u + du,
                    v + dv,
                    nx,
                    ny,
                    compatibility ? 0.0F : safe.dispersion_px);
                const Rgba blur = blurred.sample(u + du, v + dv);
                Rgba glass = compatibility
                    ? blur
                    : lerp(refracted, blur, safe.blur_mix);

                const float fresnel = compatibility
                    ? 0.0F
                    : std::pow(clamp01(sample.edge), 1.45F);
                const float rim = fresnel * safe.rim_strength *
                    (0.70F + 0.30F * (1.0F - press));
                const float specular_exponent =
                    8.0F + (1.0F - safe.roughness) * 120.0F;
                const float half_dot = clamp01(
                    (-nx * 0.35F - ny * 0.45F + 1.0F) /
                    std::sqrt(1.0F + nx * nx + ny * ny));
                const float specular = compatibility
                    ? 0.0F
                    : std::pow(half_dot, specular_exponent) * safe.specular_strength;
                const float grain = compatibility
                    ? 0.0F
                    : (noise(static_cast<float>(x), static_cast<float>(y)) - 0.5F) *
                        safe.noise_strength;
                glass.r = glass.r * safe.tint[0] + rim + specular + grain;
                glass.g = glass.g * safe.tint[1] + rim * 0.97F + specular + grain;
                glass.b = glass.b * safe.tint[2] + rim * 1.04F + specular + grain;
                const float alpha = clamp01(sample.coverage * safe.opacity * safe.tint[3]);
                output.at(x, y) = premultiply_rgba({glass.r, glass.g, glass.b, alpha});
            }
        }
        return output;
    } catch (const std::bad_alloc&) {
        return {};
    } catch (...) {
        return {};
    }
}

}  // namespace liquid_glass::renderer
