#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace liquid_glass::renderer {

struct Rgba final {
    float r{};
    float g{};
    float b{};
    float a{1.0F};
};

[[nodiscard]] inline float clamp01(float value) noexcept {
    return std::clamp(
        std::isfinite(value) ? value : 0.0F,
        0.0F,
        1.0F);
}

[[nodiscard]] inline Rgba clamp_rgba(Rgba value) noexcept {
    value.r = clamp01(value.r);
    value.g = clamp01(value.g);
    value.b = clamp01(value.b);
    value.a = clamp01(value.a);
    return value;
}

[[nodiscard]] inline Rgba lerp(Rgba a, Rgba b, float amount) noexcept {
    const float t = clamp01(amount);
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t,
    };
}

// An image of width() x height() pixels, row by row. Its storage always holds exactly
// width() * height() pixels: resize() is the only way to change either, a moved-from image is
// empty (0 x 0), and pixels() is a span whose length cannot change.
class Image final {
public:
    Image() = default;
    Image(std::uint32_t width, std::uint32_t height, Rgba fill = {}) {
        resize(width, height, fill);
    }

    Image(const Image&) = default;
    // Copy and swap: a failed copy leaves this image as it was.
    Image& operator=(const Image& other) {
        if (this != &other) {
            Image copy{other};
            swap(copy);
        }
        return *this;
    }
    Image(Image&& other) noexcept
        : width_{std::exchange(other.width_, 0U)},
          height_{std::exchange(other.height_, 0U)},
          pixels_{std::exchange(other.pixels_, {})} {}
    Image& operator=(Image&& other) noexcept {
        if (this != &other) {
            width_ = std::exchange(other.width_, 0U);
            height_ = std::exchange(other.height_, 0U);
            pixels_ = std::exchange(other.pixels_, {});
        }
        return *this;
    }
    ~Image() = default;

    void swap(Image& other) noexcept {
        std::swap(width_, other.width_);
        std::swap(height_, other.height_);
        pixels_.swap(other.pixels_);
    }

    void resize(std::uint32_t width, std::uint32_t height, Rgba fill = {}) {
        const std::size_t width_size = static_cast<std::size_t>(width);
        const std::size_t height_size = static_cast<std::size_t>(height);
        if (height_size != 0U &&
            width_size > std::numeric_limits<std::size_t>::max() / height_size) {
            throw std::length_error("image dimensions overflow pixel count");
        }
        const std::size_t pixel_count = width_size * height_size;
        if (pixel_count > pixels_.max_size()) {
            throw std::length_error("image dimensions exceed vector capacity");
        }

        // Build the replacement before publishing dimensions so allocation or
        // length failures leave the existing image fully usable.
        std::vector<Rgba> replacement(pixel_count, fill);
        pixels_.swap(replacement);
        width_ = width;
        height_ = height;
    }

    [[nodiscard]] bool empty() const noexcept {
        return width_ == 0U || height_ == 0U;
    }

    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }

    // One pixel; coordinates past an edge are clamped to it. An empty image has no pixel:
    // at() throws std::out_of_range for it.
    [[nodiscard]] Rgba& at(std::uint32_t x, std::uint32_t y) {
        require_pixels();
        return pixels_[index(x, y)];
    }

    [[nodiscard]] const Rgba& at(std::uint32_t x, std::uint32_t y) const {
        require_pixels();
        return pixels_[index(x, y)];
    }

    // All width() * height() pixels, row by row. The span's elements can be written; its
    // length cannot change.
    [[nodiscard]] std::span<const Rgba> pixels() const noexcept { return pixels_; }
    [[nodiscard]] std::span<Rgba> pixels() noexcept { return pixels_; }

    // The allocated storage, in pixels (at least width() * height()), for memory accounting.
    [[nodiscard]] std::size_t capacity() const noexcept { return pixels_.capacity(); }
    // Allocates storage for at least this many pixels without changing the image.
    void reserve(std::size_t pixel_capacity) { pixels_.reserve(pixel_capacity); }

    [[nodiscard]] Rgba sample(float u, float v) const noexcept {
        if (empty()) {
            return {};
        }

        const float x = clamp01(u) * static_cast<float>(width_ - 1U);
        const float y = clamp01(v) * static_cast<float>(height_ - 1U);
        const auto x0 = static_cast<std::uint32_t>(x);
        const auto y0 = static_cast<std::uint32_t>(y);
        const auto x1 = std::min(x0 + 1U, width_ - 1U);
        const auto y1 = std::min(y0 + 1U, height_ - 1U);
        const float tx = x - static_cast<float>(x0);
        const float ty = y - static_cast<float>(y0);
        const Rgba top = lerp(pixels_[index(x0, y0)], pixels_[index(x1, y0)], tx);
        const Rgba bottom = lerp(pixels_[index(x0, y1)], pixels_[index(x1, y1)], tx);
        return lerp(top, bottom, ty);
    }

private:
    void require_pixels() const {
        if (empty()) {
            throw std::out_of_range("an empty image has no pixel");
        }
    }

    [[nodiscard]] std::size_t index(std::uint32_t x, std::uint32_t y) const noexcept {
        const auto safe_x = std::min(x, width_ - 1U);
        const auto safe_y = std::min(y, height_ - 1U);
        return static_cast<std::size_t>(safe_y) * static_cast<std::size_t>(width_) +
            static_cast<std::size_t>(safe_x);
    }

    std::uint32_t width_{};
    std::uint32_t height_{};
    std::vector<Rgba> pixels_{};
};

}  // namespace liquid_glass::renderer
