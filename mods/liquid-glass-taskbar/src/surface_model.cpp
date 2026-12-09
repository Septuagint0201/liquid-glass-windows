#include "liquid_glass/taskbar/surface_model.hpp"

#include <algorithm>
#include <cmath>

namespace liquid_glass::taskbar {

TaskbarLayoutResult compute_fixed_capsule(const TaskbarLayoutInput& input) noexcept {
    TaskbarLayoutResult result{};
    const float scale = std::clamp(input.dpi_scale, 0.5F, 4.0F);
    const float width = std::max(input.pixel_width, 1.0F);
    const float height = std::max(input.pixel_height, 1.0F);
    float horizontal = std::max(input.horizontal_inset_dip * scale, 0.0F);
    float vertical = std::max(input.vertical_inset_dip * scale, 0.0F);
    vertical = std::min(vertical, height * 0.35F);
    horizontal = std::min(horizontal, width * 0.2F);

    result.glass = {horizontal, vertical, width - horizontal, height - vertical};
    if (result.glass.width() < result.glass.height()) {
        const float correction = (result.glass.height() - result.glass.width()) * 0.5F;
        result.glass.left = std::max(0.0F, result.glass.left - correction);
        result.glass.right = std::min(width, result.glass.right + correction);
        result.constrained = true;
    }
    result.corner_radius = std::max(
        0.0F,
        std::min(result.glass.height(), result.glass.width()) * 0.5F);

    const float safe_left = result.glass.left + result.corner_radius * 0.42F;
    const float safe_right = result.glass.right - result.corner_radius * 0.42F;
    result.content_shift_left = std::max(0.0F, safe_left - input.content_left);
    result.content_shift_right = std::max(0.0F, input.content_right - safe_right);
    result.constrained = result.constrained ||
        result.content_shift_left > 0.0F || result.content_shift_right > 0.0F;
    return result;
}

void InteractionResponse::reset() noexcept {
    value_ = 0.0F;
    velocity_ = 0.0F;
    highlight_ = 0.0F;
}

InteractionOutput InteractionResponse::advance(
    const InteractionInput& input,
    float delta_seconds) noexcept {
    const float dt = std::clamp(delta_seconds, 0.0F, 0.05F);
    float target = input.open ? 0.55F : 0.0F;
    target += input.hovered ? 0.30F : 0.0F;
    target -= input.pressed ? 0.70F : 0.0F;
    const int steps = std::max(1, static_cast<int>(std::ceil(dt * 240.0F)));
    const float step = steps > 0 ? dt / static_cast<float>(steps) : 0.0F;
    for (int index = 0; index < steps; ++index) {
        const float acceleration = (target - value_) * 54.0F - velocity_ * 13.0F;
        velocity_ += acceleration * step;
        value_ += velocity_ * step;
        value_ = std::clamp(value_, -1.0F, 1.2F);
    }
    const float normalized_velocity = std::clamp(
        input.pointer_velocity_x / 1800.0F,
        -1.0F,
        1.0F);
    const float highlight_mix = 1.0F - std::exp(-18.0F * dt);
    highlight_ += (normalized_velocity - highlight_) * highlight_mix;
    return {
        std::max(value_, 0.0F) * 0.035F,
        std::max(-value_, 0.0F) * 0.055F,
        highlight_ * 0.18F,
    };
}

std::vector<float> optical_coupling(
    const std::vector<float>& icon_centers,
    float pointer_x,
    float radius) noexcept {
    std::vector<float> weights(icon_centers.size(), 0.0F);
    const float safe_radius = std::max(radius, 1.0F);
    for (std::size_t index = 0; index < icon_centers.size(); ++index) {
        const float normalized = std::abs(icon_centers[index] - pointer_x) / safe_radius;
        weights[index] = std::exp(-normalized * normalized * 2.0F);
    }
    return weights;
}

}  // namespace liquid_glass::taskbar
