#include "liquid_glass/renderer/surface_field.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace liquid_glass::renderer {
namespace {

struct Vec2 final {
    float x{};
    float y{};
};

struct PixelGeometry final {
    SurfaceShape shape{SurfaceShape::capsule};
    Vec2 center{};
    float half_width{};
    float half_height{};
    float corner_radius{};
    std::uint16_t group{};
};

[[nodiscard]] float length(Vec2 value) noexcept {
    return std::sqrt(value.x * value.x + value.y * value.y);
}

[[nodiscard]] float signed_distance(
    Vec2 point,
    const PixelGeometry& geometry) noexcept {
    const Vec2 relative{
        point.x - geometry.center.x,
        point.y - geometry.center.y,
    };

    if (geometry.shape == SurfaceShape::circle) {
        return length(relative) - std::min(geometry.half_width, geometry.half_height);
    }

    const float radius = geometry.shape == SurfaceShape::capsule
        ? std::min(geometry.half_height, geometry.half_width)
        : std::clamp(
              geometry.corner_radius,
              0.0F,
              std::min(geometry.half_width, geometry.half_height));
    const float body_half_width = std::max(geometry.half_width - radius, 0.0F);
    const Vec2 box{
        std::abs(relative.x) - body_half_width,
        std::abs(relative.y) - std::max(geometry.half_height - radius, 0.0F),
    };
    const Vec2 outside{std::max(box.x, 0.0F), std::max(box.y, 0.0F)};
    const float inside = std::min(std::max(box.x, box.y), 0.0F);
    return length(outside) + inside - radius;
}

[[nodiscard]] SurfaceSample evaluate(
    Vec2 point,
    const PixelGeometry& geometry,
    float metric_scale) noexcept {
    const float distance = signed_distance(point, geometry);
    const float antialias = 0.0125F * metric_scale;
    const float coverage = clamp01(0.5F - distance / antialias);
    const float edge = clamp01(
        1.0F - std::abs(distance) /
            (surface_field_optical_edge_support_normalized * metric_scale));

    // A unit SDF gradient flips at the medial axis. Using it as a lens slope
    // skips 2 * refraction_px of backdrop at a capsule's centerline. Instead
    // measure the vector from the rounded shape's core, divided by its radius:
    // zero on the core, continuous through the lens, unit length at the rim.
    const float radius = geometry.shape == SurfaceShape::rounded_rectangle
        ? std::clamp(geometry.corner_radius, 0.0F,
              std::min(geometry.half_width, geometry.half_height))
        : std::min(geometry.half_width, geometry.half_height);
    const Vec2 relative{point.x - geometry.center.x, point.y - geometry.center.y};
    const Vec2 core = geometry.shape == SurfaceShape::circle
        ? Vec2{}
        : Vec2{std::max(geometry.half_width - radius, 0.0F),
              std::max(geometry.half_height - radius, 0.0F)};
    const Vec2 slope{
        relative.x - std::clamp(relative.x, -core.x, core.x),
        relative.y - std::clamp(relative.y, -core.y, core.y),
    };
    const float magnitude = std::max({length(slope), radius, 0.0001F * metric_scale});

    return {
        coverage,
        slope.x / magnitude,
        slope.y / magnitude,
        edge,
        clamp01(1.0F - std::abs(distance) / (0.25F * metric_scale)),
        geometry.group,
    };
}

}  // namespace

void SurfaceField::resize(std::uint32_t width, std::uint32_t height) {
    const std::size_t width_size = static_cast<std::size_t>(width);
    const std::size_t height_size = static_cast<std::size_t>(height);
    if (height_size != 0U &&
        width_size > std::numeric_limits<std::size_t>::max() / height_size) {
        throw std::length_error("surface-field dimensions overflow sample count");
    }
    const std::size_t sample_count = width_size * height_size;
    if (sample_count > samples_.max_size()) {
        throw std::length_error("surface-field dimensions exceed vector capacity");
    }

    // Publish the dimensions only after the replacement storage is ready. If
    // allocation or length validation fails, the previous field remains
    // internally consistent and safe to sample/rasterize.
    std::vector<SurfaceSample> replacement(sample_count, SurfaceSample{});
    samples_.swap(replacement);
    width_ = width;
    height_ = height;
}

void SurfaceField::rasterize(const SurfaceGeometry& geometry) noexcept {
    if (width_ == 0U || height_ == 0U) {
        return;
    }
    const float width = static_cast<float>(width_);
    const float height = static_cast<float>(height_);
    const float metric_scale = std::min(width, height);
    const float minimum_half_extent = 0.001F * metric_scale;
    const float inset = geometry.inset * metric_scale;
    const PixelGeometry pixel_geometry{
        geometry.shape,
        {geometry.center_x * width, geometry.center_y * height},
        std::max(geometry.width * width * 0.5F - inset, minimum_half_extent),
        std::max(geometry.height * height * 0.5F - inset, minimum_half_extent),
        geometry.corner_radius * metric_scale,
        geometry.group,
    };
    for (std::uint32_t y = 0; y < height_; ++y) {
        for (std::uint32_t x = 0; x < width_; ++x) {
            samples_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + x] =
                evaluate(
                    {static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F},
                    pixel_geometry,
                    metric_scale);
        }
    }
}

SurfaceSample SurfaceField::sample(std::uint32_t x, std::uint32_t y) const noexcept {
    if (width_ == 0U || height_ == 0U || samples_.empty()) {
        return {};
    }
    const auto safe_x = std::min(x, width_ - 1U);
    const auto safe_y = std::min(y, height_ - 1U);
    return samples_[static_cast<std::size_t>(safe_y) * static_cast<std::size_t>(width_) + safe_x];
}

SurfaceSample SurfaceField::sample_uv(float u, float v) const noexcept {
    if (width_ == 0U || height_ == 0U) {
        return {};
    }
    const auto x = static_cast<std::uint32_t>(clamp01(u) * static_cast<float>(width_ - 1U));
    const auto y = static_cast<std::uint32_t>(clamp01(v) * static_cast<float>(height_ - 1U));
    return sample(x, y);
}

}  // namespace liquid_glass::renderer
