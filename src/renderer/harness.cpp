#include "liquid_glass/renderer/harness.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <functional>
#include <new>
#include <type_traits>
#include <utility>

namespace liquid_glass::renderer {

static_assert(std::is_nothrow_move_assignable_v<SurfaceField>);
static_assert(std::is_nothrow_move_assignable_v<Image>);
static_assert(std::is_nothrow_move_assignable_v<DualKawaseGraph>);

ReferenceHarness::ReferenceHarness(
    std::uint32_t width,
    std::uint32_t height) noexcept
    : width_(width), height_(height), provider_(width, height) {}

bool ReferenceHarness::initialize() noexcept {
    if (state_ == RuntimeState::destroyed || width_ == 0U || height_ == 0U) {
        return false;
    }
    const RuntimeState previous_state = state_;
    state_ = RuntimeState::creating;
    if (!rebuild_resources(width_, height_)) {
        state_ = previous_state == RuntimeState::ready
            ? RuntimeState::ready
            : RuntimeState::disabled;
        return false;
    }
    state_ = RuntimeState::ready;
    return true;
}

bool ReferenceHarness::rebuild_resources(
    std::uint32_t width,
    std::uint32_t height) noexcept {
    if (std::exchange(fail_next_resource_build_for_testing_, false) ||
        width == 0U || height == 0U) {
        return false;
    }
    try {
        SurfaceField candidate_field(width, height);
        Image candidate_output(width, height);
        DualKawaseGraph candidate_blur{};
        if (!candidate_blur.rebuild(width, height, {.levels = 4U})) {
            return false;
        }

        field_ = std::move(candidate_field);
        output_ = std::move(candidate_output);
        blur_ = std::move(candidate_blur);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    } catch (...) {
        return false;
    }
}

bool ReferenceHarness::resize(
    std::uint32_t width,
    std::uint32_t height) noexcept {
    if (state_ == RuntimeState::destroyed || width == 0U || height == 0U) {
        return false;
    }
    if (!rebuild_resources(width, height)) {
        return false;
    }
    width_ = width;
    height_ = height;
    provider_ = StaticTestProvider(width, height);
    return true;
}

bool ReferenceHarness::render(
    float time_seconds,
    const core::MaterialSettings& material,
    const SurfaceGeometry& geometry,
    const Interaction& interaction) noexcept {
    if (state_ != RuntimeState::ready) {
        return false;
    }
    timer_.begin();
    field_.rasterize(geometry);
    BackdropFrame candidate_frame = provider_.acquire(static_cast<double>(time_seconds));
    if (!candidate_frame.usable()) {
        Image candidate_output{};
        if (!std::exchange(fail_next_fallback_build_for_testing_, false)) {
            candidate_output = composite_reference(
                {},
                {},
                field_,
                material,
                interaction,
                LayerMode::native_solid,
                time_seconds);
        }
        if (candidate_output.empty()) {
            // An unusable backdrop may never leave the previous optical frame
            // observable. Emptying the output is nothrow and makes failure
            // explicit even if the native fallback candidate could not allocate.
            output_ = {};
            frame_ = std::move(candidate_frame);
            state_ = RuntimeState::disabled;
            timing_ = timer_.end();
            return false;
        }
        frame_ = std::move(candidate_frame);
        output_ = std::move(candidate_output);
        state_ = frame_.status == BackdropStatus::occluded
            ? RuntimeState::suspended
            : RuntimeState::ready;
        timing_ = timer_.end();
        return false;
    }
    if (!blur_.execute(candidate_frame.sharp)) {
        state_ = RuntimeState::disabled;
        timing_ = timer_.end();
        return false;
    }
    Image candidate_output = composite_reference(
        candidate_frame.sharp,
        blur_.blurred(),
        field_,
        material,
        interaction,
        layer_mode_,
        time_seconds);
    if (candidate_output.empty()) {
        timing_ = timer_.end();
        return false;
    }
    frame_ = std::move(candidate_frame);
    output_ = std::move(candidate_output);
    timing_ = timer_.end();
    return true;
}

bool ReferenceHarness::save_ppm(const std::string& path) const noexcept {
    try {
        if (output_.empty()) {
            return false;
        }
        std::ofstream stream(path, std::ios::binary);
        if (!stream) {
            return false;
        }
        stream << "P6\n" << output_.width() << ' ' << output_.height() << "\n255\n";
        for (const Rgba pixel : output_.pixels()) {
            const std::array<char, 3> bytes{
                static_cast<char>(clamp01(pixel.r) * 255.0F),
                static_cast<char>(clamp01(pixel.g) * 255.0F),
                static_cast<char>(clamp01(pixel.b) * 255.0F),
            };
            stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        return stream.good();
    } catch (const std::bad_alloc&) {
        return false;
    } catch (...) {
        return false;
    }
}

std::uint64_t ReferenceHarness::capture_digest() const noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const Rgba pixel : output_.pixels()) {
        const auto update = [&hash](float value) {
            const auto quantized = static_cast<std::uint32_t>(clamp01(value) * 65535.0F);
            for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
                hash ^= static_cast<std::uint8_t>((quantized >> shift) & 0xFFU);
                hash *= 1099511628211ULL;
            }
        };
        update(pixel.r);
        update(pixel.g);
        update(pixel.b);
        update(pixel.a);
    }
    return hash;
}

void ReferenceHarness::suspend() noexcept {
    if (state_ == RuntimeState::ready) {
        state_ = RuntimeState::suspended;
    }
}

void ReferenceHarness::simulate_device_loss() noexcept {
    if (state_ == RuntimeState::ready || state_ == RuntimeState::suspended) {
        state_ = RuntimeState::device_lost;
    }
}

bool ReferenceHarness::recover() noexcept {
    if (state_ != RuntimeState::device_lost && state_ != RuntimeState::suspended) {
        return state_ == RuntimeState::ready;
    }
    const RuntimeState previous_state = state_;
    state_ = RuntimeState::recreating;
    if (!rebuild_resources(width_, height_)) {
        state_ = previous_state;
        return false;
    }
    state_ = RuntimeState::ready;
    return true;
}

}  // namespace liquid_glass::renderer
