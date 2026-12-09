#include "liquid_glass/renderer/backdrop.hpp"

#include <algorithm>
#include <cmath>
#include <new>

namespace liquid_glass::renderer {

StaticTestProvider::StaticTestProvider(
    std::uint32_t width,
    std::uint32_t height) noexcept
    : width_(width), height_(height) {}

BackdropFrame StaticTestProvider::acquire(double time_seconds) noexcept {
    BackdropFrame frame{};
    frame.sequence = ++sequence_;
    frame.timestamp_seconds = std::isfinite(time_seconds) ? time_seconds : 0.0;
    frame.status = status_;
    if (status_ != BackdropStatus::valid) {
        return frame;
    }
    try {
        frame.sharp.resize(width_, height_, {0.0F, 0.0F, 0.0F, 1.0F});
        if (frame.sharp.empty()) {
            frame.status = BackdropStatus::invalid;
            return frame;
        }

        const float phase = static_cast<float>(frame.timestamp_seconds * 0.65);
        for (std::uint32_t y = 0; y < height_; ++y) {
            for (std::uint32_t x = 0; x < width_; ++x) {
                const float u = static_cast<float>(x) /
                    static_cast<float>(std::max(width_, 2U) - 1U);
                const float v = static_cast<float>(y) /
                    static_cast<float>(std::max(height_, 2U) - 1U);
                const float wave =
                    0.5F + 0.5F * std::sin((u * 8.0F + phase) + v * 3.0F);
                const float grid =
                    (static_cast<int>(x / 8U) + static_cast<int>(y / 8U)) % 2 == 0
                    ? 0.035F
                    : -0.035F;
                frame.sharp.at(x, y) = clamp_rgba({
                    clamp01(0.08F + 0.35F * u + 0.24F * wave + grid),
                    clamp01(0.13F + 0.38F * v + 0.20F * (1.0F - wave)),
                    clamp01(0.20F + 0.45F * (1.0F - u) + 0.12F * wave),
                    1.0F,
                });
            }
        }
        return frame;
    } catch (const std::bad_alloc&) {
        frame.sharp = {};
        frame.status = BackdropStatus::invalid;
        return frame;
    } catch (...) {
        frame.sharp = {};
        frame.status = BackdropStatus::invalid;
        return frame;
    }
}

void StaticTestProvider::reset() noexcept { sequence_ = 0U; }

}  // namespace liquid_glass::renderer
