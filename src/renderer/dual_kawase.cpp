#include "liquid_glass/renderer/dual_kawase.hpp"

#include <algorithm>
#include <cstddef>
#include <new>
#include <utility>

namespace liquid_glass::renderer {
namespace {

// Texture UVs address texel centers at (index + 0.5) / extent, as in the HLSL
// LinearClamp sampler. Image::sample has a different endpoint-based contract.
[[nodiscard]] Rgba sample_texture(const Image& image, float u, float v) noexcept {
    const float x = std::clamp(u * static_cast<float>(image.width()) - 0.5F,
        0.0F, static_cast<float>(image.width() - 1U));
    const float y = std::clamp(v * static_cast<float>(image.height()) - 0.5F,
        0.0F, static_cast<float>(image.height() - 1U));
    const auto x0 = static_cast<std::uint32_t>(x);
    const auto y0 = static_cast<std::uint32_t>(y);
    const auto x1 = std::min(x0 + 1U, image.width() - 1U);
    const auto y1 = std::min(y0 + 1U, image.height() - 1U);
    return lerp(
        lerp(image.at(x0, y0), image.at(x1, y0), x - static_cast<float>(x0)),
        lerp(image.at(x0, y1), image.at(x1, y1), x - static_cast<float>(x0)),
        y - static_cast<float>(y0));
}

void accumulate(Rgba& sum, Rgba sample, float weight) noexcept {
    sum.r += sample.r * weight;
    sum.g += sample.g * weight;
    sum.b += sample.b * weight;
}

}  // namespace

bool DualKawaseGraph::rebuild(
    std::uint32_t width,
    std::uint32_t height,
    DualKawaseConfig config) noexcept {
    if (width == 0U || height == 0U) {
        return false;
    }

    try {
        const std::uint32_t levels = std::clamp(config.levels, 1U, 8U);
        std::vector<Image> candidate_down;
        std::vector<Image> candidate_up;
        candidate_down.reserve(levels);
        candidate_up.reserve(levels);
        std::uint32_t level_width = width;
        std::uint32_t level_height = height;
        for (std::uint32_t index = 0; index < levels; ++index) {
            level_width = std::max((level_width + 1U) / 2U, 1U);
            level_height = std::max((level_height + 1U) / 2U, 1U);
            candidate_down.emplace_back(level_width, level_height);
            if (level_width == 1U && level_height == 1U) {
                break;
            }
        }
        if (candidate_down.empty()) {
            return false;
        }

        // up_[0] is the full-size commit candidate. Higher entries match the
        // next larger downsample level. Every execute scratch image is therefore
        // allocated here, before the graph becomes visible to its caller.
        candidate_up.emplace_back(width, height);
        for (std::size_t index = 1U; index < candidate_down.size(); ++index) {
            candidate_up.emplace_back(
                candidate_down[index - 1U].width(),
                candidate_down[index - 1U].height());
        }
        Image candidate_blurred(width, height);

        down_.swap(candidate_down);
        up_.swap(candidate_up);
        using std::swap;
        swap(blurred_, candidate_blurred);
        width_ = width;
        height_ = height;
        format_ = config.format;
        ready_ = true;
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (...) {
        return false;
    }
}

void DualKawaseGraph::downsample(const Image& source, Image& destination) noexcept {
    if (source.empty() || destination.empty()) {
        return;
    }
    for (std::uint32_t y = 0; y < destination.height(); ++y) {
        for (std::uint32_t x = 0; x < destination.width(); ++x) {
            const float u = (static_cast<float>(x) + 0.5F) /
                static_cast<float>(destination.width());
            const float v = (static_cast<float>(y) + 0.5F) /
                static_cast<float>(destination.height());
            const float du = 0.5F / static_cast<float>(source.width());
            const float dv = 0.5F / static_cast<float>(source.height());
            Rgba color{};
            accumulate(color, sample_texture(source, u, v), 4.0F);
            accumulate(color, sample_texture(source, u - du, v - dv), 1.0F);
            accumulate(color, sample_texture(source, u + du, v - dv), 1.0F);
            accumulate(color, sample_texture(source, u - du, v + dv), 1.0F);
            accumulate(color, sample_texture(source, u + du, v + dv), 1.0F);
            destination.at(x, y) = {color.r * 0.125F, color.g * 0.125F,
                color.b * 0.125F, 1.0F};
        }
    }
}

void DualKawaseGraph::upsample(const Image& source, Image& destination) noexcept {
    if (source.empty() || destination.empty()) {
        return;
    }
    for (std::uint32_t y = 0; y < destination.height(); ++y) {
        for (std::uint32_t x = 0; x < destination.width(); ++x) {
            const float u = (static_cast<float>(x) + 0.5F) /
                static_cast<float>(destination.width());
            const float v = (static_cast<float>(y) + 0.5F) /
                static_cast<float>(destination.height());
            const float du = 1.0F / static_cast<float>(source.width());
            const float dv = 1.0F / static_cast<float>(source.height());
            Rgba color{};
            accumulate(color, sample_texture(source, u - du, v), 1.0F);
            accumulate(color, sample_texture(source, u + du, v), 1.0F);
            accumulate(color, sample_texture(source, u, v - dv), 1.0F);
            accumulate(color, sample_texture(source, u, v + dv), 1.0F);
            accumulate(color, sample_texture(source, u - du, v - dv), 0.5F);
            accumulate(color, sample_texture(source, u + du, v - dv), 0.5F);
            accumulate(color, sample_texture(source, u - du, v + dv), 0.5F);
            accumulate(color, sample_texture(source, u + du, v + dv), 0.5F);
            destination.at(x, y) = {color.r / 6.0F, color.g / 6.0F,
                color.b / 6.0F, 1.0F};
        }
    }
}

bool DualKawaseGraph::execute(const Image& sharp) noexcept {
    if (!ready_ || sharp.empty() || sharp.width() != width_ || sharp.height() != height_ ||
        down_.empty() || up_.size() != down_.size() ||
        up_[0].width() != width_ || up_[0].height() != height_) {
        return false;
    }
    try {
        const Image* source = &sharp;
        for (std::size_t index = 0; index < down_.size(); ++index) {
            downsample(*source, down_[index]);
            source = &down_[index];
        }
        source = &down_.back();
        for (std::size_t index = down_.size(); index-- > 0U;) {
            Image& destination = up_[index];
            upsample(*source, destination);
            source = &destination;
        }
        using std::swap;
        swap(blurred_, up_[0]);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (...) {
        return false;
    }
}

}  // namespace liquid_glass::renderer
