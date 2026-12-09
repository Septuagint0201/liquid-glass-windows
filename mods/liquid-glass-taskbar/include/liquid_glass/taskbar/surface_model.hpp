#pragma once

#include <cstdint>
#include <vector>

namespace liquid_glass::taskbar {

struct RectF final {
    float left{};
    float top{};
    float right{};
    float bottom{};

    [[nodiscard]] float width() const noexcept { return right - left; }
    [[nodiscard]] float height() const noexcept { return bottom - top; }
};

struct TaskbarLayoutInput final {
    float pixel_width{};
    float pixel_height{};
    float dpi_scale{1.0F};
    float content_left{};
    float content_right{};
    float horizontal_inset_dip{8.0F};
    float vertical_inset_dip{3.0F};
};

struct TaskbarLayoutResult final {
    RectF glass{};
    float corner_radius{};
    float content_shift_left{};
    float content_shift_right{};
    bool constrained{};
};

[[nodiscard]] TaskbarLayoutResult compute_fixed_capsule(
    const TaskbarLayoutInput& input) noexcept;

struct InteractionInput final {
    bool hovered{};
    bool pressed{};
    bool open{};
    float pointer_velocity_x{};
};

struct InteractionOutput final {
    float expansion{};
    float compression{};
    float inertial_highlight{};
};

class InteractionResponse final {
public:
    void reset() noexcept;
    [[nodiscard]] InteractionOutput advance(
        const InteractionInput& input,
        float delta_seconds) noexcept;

private:
    float value_{};
    float velocity_{};
    float highlight_{};
};

[[nodiscard]] std::vector<float> optical_coupling(
    const std::vector<float>& icon_centers,
    float pointer_x,
    float radius) noexcept;

}  // namespace liquid_glass::taskbar
