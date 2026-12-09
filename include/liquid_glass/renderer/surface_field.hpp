#pragma once

#include "liquid_glass/renderer/image.hpp"

#include <cstdint>
#include <vector>

namespace liquid_glass::renderer {

// SurfaceField::edge is non-zero within this signed-distance support radius.
// Calibration ROI construction and rasterization share this contract so a
// platform runner never has to copy the implementation's former 0.06 literal.
inline constexpr float surface_field_optical_edge_support_normalized = 0.06F;

[[nodiscard]] constexpr float surface_field_optical_edge_support_px(
    std::uint32_t width,
    std::uint32_t height) noexcept {
    const std::uint32_t metric = width < height ? width : height;
    return surface_field_optical_edge_support_normalized * static_cast<float>(metric);
}

enum class SurfaceShape : std::uint8_t {
    capsule,
    rounded_rectangle,
    circle,
};

struct SurfaceGeometry final {
    SurfaceShape shape{SurfaceShape::capsule};
    // Center and extents are normalized independently against the output axes.
    // corner_radius and inset are normalized against the output's shorter
    // physical-pixel axis so the resulting SDF remains isotropic.
    float center_x{0.5F};
    float center_y{0.5F};
    float width{0.8F};
    float height{0.5F};
    float corner_radius{0.2F};
    float inset{0.0F};
    std::uint16_t group{};
};

struct SurfaceSample final {
    float coverage{};
    // Signed optical slope: magnitude grows from zero on the shape's core to
    // one at its rounded contour. Consumers must not normalize it to unit length.
    float normal_x{};
    float normal_y{};
    float edge{};
    float thickness{};
    std::uint16_t group{};
};

class SurfaceField final {
public:
    SurfaceField() = default;
    SurfaceField(std::uint32_t width, std::uint32_t height) { resize(width, height); }

    void resize(std::uint32_t width, std::uint32_t height);
    void rasterize(const SurfaceGeometry& geometry) noexcept;

    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }
    [[nodiscard]] SurfaceSample sample(std::uint32_t x, std::uint32_t y) const noexcept;
    [[nodiscard]] SurfaceSample sample_uv(float u, float v) const noexcept;

private:
    std::uint32_t width_{};
    std::uint32_t height_{};
    std::vector<SurfaceSample> samples_{};
};

}  // namespace liquid_glass::renderer
