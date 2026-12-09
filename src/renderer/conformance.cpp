#include "liquid_glass/renderer/conformance.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace liquid_glass::renderer {
namespace {

constexpr double luminance_red = 0.2126;
constexpr double luminance_green = 0.7152;
constexpr double luminance_blue = 0.0722;

[[nodiscard]] double linear_channel(float channel, CalibrationFormat format) noexcept {
    const double value = static_cast<double>(channel);
    if (format != CalibrationFormat::srgb_rgba_float) {
        return value;
    }
    return value <= 0.04045
        ? value / 12.92
        : std::pow((value + 0.055) / 1.055, 2.4);
}

[[nodiscard]] double luminance(const Rgba& pixel, CalibrationFormat format) noexcept {
    return linear_channel(pixel.r, format) * luminance_red +
        linear_channel(pixel.g, format) * luminance_green +
        linear_channel(pixel.b, format) * luminance_blue;
}

[[nodiscard]] MetricResult not_run(
    CalibrationRequirement requirement,
    std::string reason) {
    return {requirement, MetricEligibility::not_run, std::move(reason), {}};
}

[[nodiscard]] MetricResult measured(
    CalibrationRequirement requirement,
    std::vector<Measurement> measurements,
    std::string isolation) {
    return {
        requirement,
        MetricEligibility::eligible,
        "structurally eligible raw measurement; " + std::move(isolation) +
            "; no acceptance threshold evaluated",
        std::move(measurements),
    };
}

[[nodiscard]] bool valid_format(CalibrationFormat format) noexcept {
    return format == CalibrationFormat::linear_rgba_float ||
        format == CalibrationFormat::srgb_rgba_float;
}

[[nodiscard]] std::uint64_t minimum_qpc_ticks_for_us(
    std::uint64_t duration_us,
    std::uint64_t qpc_frequency) noexcept {
    constexpr std::uint64_t microseconds_per_second = 1000000ULL;
    const std::uint64_t whole_seconds = duration_us / microseconds_per_second;
    const std::uint64_t remainder_us = duration_us % microseconds_per_second;
    if (whole_seconds != 0U &&
        qpc_frequency > std::numeric_limits<std::uint64_t>::max() / whole_seconds) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    const std::uint64_t whole_ticks = whole_seconds * qpc_frequency;
    const std::uint64_t frequency_quotient = qpc_frequency / microseconds_per_second;
    const std::uint64_t frequency_remainder = qpc_frequency % microseconds_per_second;
    if (remainder_us != 0U &&
        frequency_quotient >
            (std::numeric_limits<std::uint64_t>::max() - whole_ticks) / remainder_us) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    const std::uint64_t whole_remainder_ticks = remainder_us * frequency_quotient;
    const std::uint64_t fractional_remainder_ticks =
        (remainder_us * frequency_remainder + microseconds_per_second - 1U) /
        microseconds_per_second;
    if (fractional_remainder_ticks >
        std::numeric_limits<std::uint64_t>::max() - whole_ticks -
            whole_remainder_ticks) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return whole_ticks + whole_remainder_ticks + fractional_remainder_ticks;
}

[[nodiscard]] bool same_resolved_renderer_input(
    const ResolvedRendererInput& first,
    const ResolvedRendererInput& second) noexcept {
    return first.material.blur_mix == second.material.blur_mix &&
        first.material.refraction_px == second.material.refraction_px &&
        first.material.dispersion_px == second.material.dispersion_px &&
        first.material.opacity == second.material.opacity &&
        first.material.rim_strength == second.material.rim_strength &&
        first.material.specular_strength == second.material.specular_strength &&
        first.material.roughness == second.material.roughness &&
        first.material.noise_strength == second.material.noise_strength &&
        first.material.tint == second.material.tint &&
        first.material.response == second.material.response &&
        first.geometry.shape == second.geometry.shape &&
        first.geometry.center_x == second.geometry.center_x &&
        first.geometry.center_y == second.geometry.center_y &&
        first.geometry.width == second.geometry.width &&
        first.geometry.height == second.geometry.height &&
        first.geometry.corner_radius == second.geometry.corner_radius &&
        first.geometry.inset == second.geometry.inset &&
        first.geometry.group == second.geometry.group &&
        first.target_width_px == second.target_width_px &&
        first.target_height_px == second.target_height_px &&
        first.motion_px == second.motion_px &&
        first.time_seconds == second.time_seconds &&
        first.interaction.hovered == second.interaction.hovered &&
        first.interaction.pressed == second.interaction.pressed &&
        first.interaction.pressure == second.interaction.pressure &&
        first.interaction.motion_px == second.interaction.motion_px &&
        first.backdrop_variant == second.backdrop_variant;
}

[[nodiscard]] bool compatible_field_aspect(
    const SurfaceField& field,
    std::uint32_t output_width,
    std::uint32_t output_height) noexcept {
    if (field.width() < 2U || field.height() < 2U ||
        output_width == 0U || output_height == 0U) {
        return false;
    }
    const std::uint64_t projected_width =
        static_cast<std::uint64_t>(field.width()) * output_height;
    const std::uint64_t projected_height =
        static_cast<std::uint64_t>(field.height()) * output_width;
    const std::uint64_t difference = projected_width >= projected_height
        ? projected_width - projected_height
        : projected_height - projected_width;
    // Equivalent to 2 * difference <= min(output dimensions), without overflow.
    return difference <= static_cast<std::uint64_t>(
        std::min(output_width, output_height)) / 2U;
}

[[nodiscard]] bool image_payload_matches_dimensions(const Image& image) noexcept {
    const std::size_t width = static_cast<std::size_t>(image.width());
    const std::size_t height = static_cast<std::size_t>(image.height());
    if (width == 0U || height == 0U ||
        width > std::numeric_limits<std::size_t>::max() / height) {
        return false;
    }
    return image.pixels().size() == width * height;
}

[[nodiscard]] bool finite_image(const Image& image) noexcept {
    if (!image_payload_matches_dimensions(image)) {
        return false;
    }
    return std::ranges::all_of(image.pixels(), [](const Rgba& pixel) {
        return std::isfinite(pixel.r) && std::isfinite(pixel.g) &&
            std::isfinite(pixel.b) && std::isfinite(pixel.a);
    });
}

[[nodiscard]] std::string validate_pair(
    const CalibrationScenario& scenario,
    const CalibrationReadback& first,
    const CalibrationReadback& second) {
    if (scenario.width == 0U || scenario.height == 0U) {
        return "scenario dimensions must be non-zero";
    }
    if (!std::isfinite(scenario.requested_effect_amount)) {
        return "requested effect amount must be finite";
    }
    if (!valid_format(first.format) || !valid_format(second.format)) {
        return "readback format must be known";
    }
    if (first.format != second.format) {
        return "readback format mismatch";
    }
    if (first.pixels.empty() || second.pixels.empty()) {
        return "readback image is empty";
    }
    if (first.pixels.width() != second.pixels.width() ||
        first.pixels.height() != second.pixels.height()) {
        return "readback dimensions mismatch";
    }
    if (first.pixels.width() != scenario.width ||
        first.pixels.height() != scenario.height) {
        return "readback dimensions do not match the calibration scenario";
    }
    if (!image_payload_matches_dimensions(first.pixels) ||
        !image_payload_matches_dimensions(second.pixels)) {
        return "readback pixel payload size does not match image dimensions";
    }
    if (!finite_image(first.pixels) || !finite_image(second.pixels)) {
        return "readback contains a non-finite channel";
    }
    return {};
}

[[nodiscard]] double linear_rgb_rms_difference(
    const Image& first,
    const Image& second,
    CalibrationFormat format) noexcept {
    double squared_sum{};
    const std::size_t pixel_count = first.pixels().size();
    for (std::size_t index = 0; index < pixel_count; ++index) {
        const Rgba& a = first.pixels()[index];
        const Rgba& b = second.pixels()[index];
        const double dr = linear_channel(b.r, format) - linear_channel(a.r, format);
        const double dg = linear_channel(b.g, format) - linear_channel(a.g, format);
        const double db = linear_channel(b.b, format) - linear_channel(a.b, format);
        squared_sum += dr * dr + dg * dg + db * db;
    }
    const double channel_count = static_cast<double>(pixel_count) * 3.0;
    return channel_count == 0.0 ? 0.0 : std::sqrt(squared_sum / channel_count);
}

[[nodiscard]] std::vector<double> horizontal_luminance_profile(
    const Image& image,
    CalibrationFormat format) {
    std::vector<double> profile(image.width(), 0.0);
    for (std::uint32_t x = 0; x < image.width(); ++x) {
        for (std::uint32_t y = 0; y < image.height(); ++y) {
            profile[x] += luminance(image.at(x, y), format);
        }
        profile[x] /= static_cast<double>(image.height());
    }
    return profile;
}

struct TransitionMetrics final {
    bool eligible{};
    double width_10_90_px{};
    double spread_px{};
    double gradient_energy{};
};

[[nodiscard]] double crossing_position(
    const std::vector<double>& normalized,
    double target) noexcept {
    for (std::size_t index = 0; index + 1U < normalized.size(); ++index) {
        const double first = normalized[index];
        const double second = normalized[index + 1U];
        if (first <= target && second >= target && second > first) {
            const double amount = (target - first) / (second - first);
            return static_cast<double>(index) + amount;
        }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

[[nodiscard]] TransitionMetrics transition_metrics(
    const Image& image,
    CalibrationFormat format) {
    const std::vector<double> profile = horizontal_luminance_profile(image, format);
    if (profile.size() < 3U) {
        return {};
    }
    const auto [minimum, maximum] = std::ranges::minmax_element(profile);
    const double range = *maximum - *minimum;
    if (!(range > std::numeric_limits<double>::epsilon())) {
        return {};
    }

    const bool increasing = profile.back() >= profile.front();
    std::vector<double> normalized(profile.size(), 0.0);
    for (std::size_t index = 0; index < profile.size(); ++index) {
        const double value = (profile[index] - *minimum) / range;
        normalized[index] = increasing ? value : 1.0 - value;
    }
    const double low = crossing_position(normalized, 0.1);
    const double high = crossing_position(normalized, 0.9);
    if (!std::isfinite(low) || !std::isfinite(high)) {
        return {};
    }

    double weight_sum{};
    double weighted_position{};
    for (std::size_t index = 0; index + 1U < profile.size(); ++index) {
        const double weight = std::abs(profile[index + 1U] - profile[index]);
        const double position = static_cast<double>(index) + 0.5;
        weight_sum += weight;
        weighted_position += weight * position;
    }
    if (!(weight_sum > std::numeric_limits<double>::epsilon())) {
        return {};
    }
    const double centroid = weighted_position / weight_sum;
    double variance{};
    for (std::size_t index = 0; index + 1U < profile.size(); ++index) {
        const double weight = std::abs(profile[index + 1U] - profile[index]);
        const double offset = static_cast<double>(index) + 0.5 - centroid;
        variance += weight * offset * offset;
    }
    variance /= weight_sum;
    return {true, std::abs(high - low), std::sqrt(std::max(variance, 0.0)), weight_sum};
}

struct ImpulseMetrics final {
    bool eligible{};
    double centroid_x{};
    double centroid_y{};
    double spread_px{};
    double energy{};
};

[[nodiscard]] ImpulseMetrics impulse_metrics(
    const Image& image,
    CalibrationFormat format) noexcept {
    double background = std::numeric_limits<double>::infinity();
    for (const Rgba& pixel : image.pixels()) {
        background = std::min(background, luminance(pixel, format));
    }
    double weight_sum{};
    double weighted_x{};
    double weighted_y{};
    for (std::uint32_t y = 0; y < image.height(); ++y) {
        for (std::uint32_t x = 0; x < image.width(); ++x) {
            const double weight = std::max(luminance(image.at(x, y), format) - background, 0.0);
            weight_sum += weight;
            weighted_x += weight * (static_cast<double>(x) + 0.5);
            weighted_y += weight * (static_cast<double>(y) + 0.5);
        }
    }
    if (!(weight_sum > std::numeric_limits<double>::epsilon())) {
        return {};
    }
    const double centroid_x = weighted_x / weight_sum;
    const double centroid_y = weighted_y / weight_sum;
    double variance{};
    for (std::uint32_t y = 0; y < image.height(); ++y) {
        for (std::uint32_t x = 0; x < image.width(); ++x) {
            const double weight = std::max(luminance(image.at(x, y), format) - background, 0.0);
            const double dx = static_cast<double>(x) + 0.5 - centroid_x;
            const double dy = static_cast<double>(y) + 0.5 - centroid_y;
            variance += weight * (dx * dx + dy * dy);
        }
    }
    variance /= weight_sum;
    return {true, centroid_x, centroid_y, std::sqrt(std::max(variance, 0.0)), weight_sum};
}

[[nodiscard]] int stimulus_index(DynamicStimulus stimulus) noexcept {
    switch (stimulus) {
    case DynamicStimulus::background:
        return 0;
    case DynamicStimulus::move:
        return 1;
    case DynamicStimulus::resize:
        return 2;
    case DynamicStimulus::hover:
        return 3;
    case DynamicStimulus::press:
        return 4;
    case DynamicStimulus::none:
        return -1;
    }
    return -2;
}

[[nodiscard]] double resampled_linear_rgb_rms_difference(
    const Image& first,
    const Image& second,
    CalibrationFormat format) noexcept {
    if (first.width() == second.width() && first.height() == second.height()) {
        return linear_rgb_rms_difference(first, second, format);
    }
    const std::uint32_t width = std::min(first.width(), second.width());
    const std::uint32_t height = std::min(first.height(), second.height());
    double squared_sum{};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5F) / static_cast<float>(width);
            const float v = (static_cast<float>(y) + 0.5F) / static_cast<float>(height);
            const Rgba a = first.sample(u, v);
            const Rgba b = second.sample(u, v);
            const double dr = linear_channel(b.r, format) - linear_channel(a.r, format);
            const double dg = linear_channel(b.g, format) - linear_channel(a.g, format);
            const double db = linear_channel(b.b, format) - linear_channel(a.b, format);
            squared_sum += dr * dr + dg * dg + db * db;
        }
    }
    const double channel_count = static_cast<double>(width) * static_cast<double>(height) * 3.0;
    return channel_count == 0.0 ? 0.0 : std::sqrt(squared_sum / channel_count);
}

}  // namespace

Image make_calibration_pattern(const CalibrationScenario& scenario) {
    if (scenario.width == 0U || scenario.height == 0U ||
        !std::isfinite(scenario.requested_effect_amount)) {
        return {};
    }
    Image image(scenario.width, scenario.height, {0.0F, 0.0F, 0.0F, 1.0F});
    switch (scenario.pattern) {
    case CalibrationPattern::vertical_edge:
        if (scenario.width < 3U) {
            return {};
        }
        for (std::uint32_t y = 0; y < scenario.height; ++y) {
            for (std::uint32_t x = scenario.width / 2U; x < scenario.width; ++x) {
                image.at(x, y) = {1.0F, 1.0F, 1.0F, 1.0F};
            }
        }
        break;
    case CalibrationPattern::centered_impulse:
        image.at(scenario.width / 2U, scenario.height / 2U) = {1.0F, 1.0F, 1.0F, 1.0F};
        break;
    case CalibrationPattern::rule_grid:
        if (scenario.feature_spacing_px < 2U) {
            return {};
        }
        for (std::uint32_t y = 0; y < scenario.height; ++y) {
            for (std::uint32_t x = 0; x < scenario.width; ++x) {
                if (x % scenario.feature_spacing_px == 0U ||
                    y % scenario.feature_spacing_px == 0U) {
                    image.at(x, y) = {1.0F, 1.0F, 1.0F, 1.0F};
                }
            }
        }
        break;
    case CalibrationPattern::neutral:
        image = Image(scenario.width, scenario.height, {0.25F, 0.25F, 0.25F, 1.0F});
        break;
    }
    return image;
}

MetricResult measure_blur(
    const CalibrationScenario& scenario,
    const CalibrationReadback& sharp,
    const CalibrationReadback& output) {
    if (scenario.requirement != CalibrationRequirement::lg_r2_blur) {
        return not_run(scenario.requirement, "scenario is not an LG-R2 blur calibration");
    }
    if (scenario.pattern != CalibrationPattern::vertical_edge &&
        scenario.pattern != CalibrationPattern::centered_impulse) {
        return not_run(scenario.requirement, "LG-R2 requires an edge or impulse pattern");
    }
    if (const std::string reason = validate_pair(scenario, sharp, output); !reason.empty()) {
        return not_run(scenario.requirement, reason);
    }
    const bool opaque_roi = std::ranges::all_of(
        sharp.pixels.pixels(),
        [](const Rgba& pixel) { return pixel.a == 1.0F; }) &&
        std::ranges::all_of(
            output.pixels.pixels(),
            [](const Rgba& pixel) { return pixel.a == 1.0F; });
    if (!opaque_roi) {
        return not_run(
            scenario.requirement,
            "LG-R2 requires an opaque full-coverage alpha-normalized ROI");
    }

    std::vector<Measurement> values{
        {"requested_effect_amount", scenario.requested_effect_amount},
        {"linear_rgb_rms_difference",
            linear_rgb_rms_difference(sharp.pixels, output.pixels, sharp.format)},
    };
    if (scenario.pattern == CalibrationPattern::vertical_edge) {
        const TransitionMetrics sharp_metrics = transition_metrics(sharp.pixels, sharp.format);
        const TransitionMetrics output_metrics = transition_metrics(output.pixels, output.format);
        if (!sharp_metrics.eligible || !output_metrics.eligible) {
            return not_run(scenario.requirement, "insufficient edge transition samples");
        }
        values.insert(values.end(), {
            {"sharp_transition_width_10_90_px", sharp_metrics.width_10_90_px},
            {"output_transition_width_10_90_px", output_metrics.width_10_90_px},
            {"transition_width_delta_px",
                output_metrics.width_10_90_px - sharp_metrics.width_10_90_px},
            {"sharp_transition_spread_px", sharp_metrics.spread_px},
            {"output_transition_spread_px", output_metrics.spread_px},
            {"transition_spread_delta_px", output_metrics.spread_px - sharp_metrics.spread_px},
            {"sharp_gradient_energy", sharp_metrics.gradient_energy},
            {"output_gradient_energy", output_metrics.gradient_energy},
        });
    } else {
        const ImpulseMetrics sharp_metrics = impulse_metrics(sharp.pixels, sharp.format);
        const ImpulseMetrics output_metrics = impulse_metrics(output.pixels, output.format);
        if (!sharp_metrics.eligible || !output_metrics.eligible) {
            return not_run(scenario.requirement, "insufficient impulse energy samples");
        }
        values.insert(values.end(), {
            {"sharp_impulse_spread_px", sharp_metrics.spread_px},
            {"output_impulse_spread_px", output_metrics.spread_px},
            {"impulse_spread_delta_px", output_metrics.spread_px - sharp_metrics.spread_px},
            {"sharp_impulse_energy", sharp_metrics.energy},
            {"output_impulse_energy", output_metrics.energy},
            {"output_impulse_centroid_x_px", output_metrics.centroid_x},
            {"output_impulse_centroid_y_px", output_metrics.centroid_y},
        });
    }
    return measured(
        scenario.requirement,
        std::move(values),
        "caller-provided blur-only isolation is not independently verified");
}

MetricResult measure_refraction(
    const CalibrationScenario& scenario,
    const CalibrationReadback& control,
    const CalibrationReadback& output) {
    if (scenario.requirement != CalibrationRequirement::lg_r3_refraction) {
        return not_run(scenario.requirement, "scenario is not an LG-R3 refraction calibration");
    }
    if (scenario.pattern != CalibrationPattern::rule_grid) {
        return not_run(scenario.requirement, "LG-R3 requires a rule-grid pattern");
    }
    if (scenario.width < 3U || scenario.height < 3U) {
        return not_run(scenario.requirement, "insufficient grid samples for a spatial gradient");
    }
    if (const std::string reason = validate_pair(scenario, control, output); !reason.empty()) {
        return not_run(scenario.requirement, reason);
    }

    double luminance_delta_squared{};
    double gradient_squared{};
    double peak_channel_delta{};
    std::size_t samples{};
    for (std::uint32_t y = 1U; y + 1U < scenario.height; ++y) {
        for (std::uint32_t x = 1U; x + 1U < scenario.width; ++x) {
            const double delta = luminance(output.pixels.at(x, y), output.format) -
                luminance(control.pixels.at(x, y), control.format);
            const double gx = (luminance(control.pixels.at(x + 1U, y), control.format) -
                luminance(control.pixels.at(x - 1U, y), control.format)) * 0.5;
            const double gy = (luminance(control.pixels.at(x, y + 1U), control.format) -
                luminance(control.pixels.at(x, y - 1U), control.format)) * 0.5;
            luminance_delta_squared += delta * delta;
            gradient_squared += gx * gx + gy * gy;
            const Rgba& a = control.pixels.at(x, y);
            const Rgba& b = output.pixels.at(x, y);
            peak_channel_delta = std::max({
                peak_channel_delta,
                std::abs(linear_channel(b.r, output.format) -
                    linear_channel(a.r, control.format)),
                std::abs(linear_channel(b.g, output.format) -
                    linear_channel(a.g, control.format)),
                std::abs(linear_channel(b.b, output.format) -
                    linear_channel(a.b, control.format)),
            });
            ++samples;
        }
    }
    if (samples == 0U || !(gradient_squared > std::numeric_limits<double>::epsilon())) {
        return not_run(scenario.requirement, "grid control has insufficient gradient energy");
    }
    const double sample_count = static_cast<double>(samples);
    return measured(scenario.requirement, {
        {"requested_refraction_px", scenario.requested_effect_amount},
        {"linear_rgb_rms_difference",
            linear_rgb_rms_difference(control.pixels, output.pixels, control.format)},
        {"luminance_rms_difference", std::sqrt(luminance_delta_squared / sample_count)},
        {"gradient_normalized_displacement_px",
            std::sqrt(luminance_delta_squared / gradient_squared)},
        {"peak_rgb_channel_difference", peak_channel_delta},
        {"control_grid_gradient_energy", gradient_squared},
    }, "caller-provided refraction-only isolation is not independently verified");
}

MetricResult measure_optical_edge(
    const CalibrationScenario& scenario,
    const SurfaceField& field,
    const CalibrationReadback& control,
    const CalibrationReadback& output) {
    if (scenario.requirement != CalibrationRequirement::lg_r4_optical_edge) {
        return not_run(scenario.requirement, "scenario is not an LG-R4 optical-edge calibration");
    }
    if (const std::string reason = validate_pair(scenario, control, output); !reason.empty()) {
        return not_run(scenario.requirement, reason);
    }
    if (!compatible_field_aspect(field, scenario.width, scenario.height)) {
        return not_run(
            scenario.requirement,
            "Surface Field aspect ratio mismatch or resolution is too small");
    }

    double coverage_weight{};
    double coverage_x{};
    double coverage_y{};
    double edge_weight{};
    double edge_delta{};
    double edge_delta_squared{};
    double normal_length{};
    double normal_x_second{};
    double normal_y_second{};
    double normal_cross_absolute{};
    for (std::uint32_t y = 0; y < scenario.height; ++y) {
        for (std::uint32_t x = 0; x < scenario.width; ++x) {
            const float u = (static_cast<float>(x) + 0.5F) /
                static_cast<float>(scenario.width);
            const float v = (static_cast<float>(y) + 0.5F) /
                static_cast<float>(scenario.height);
            const SurfaceSample sample = field.sample_uv(u, v);
            if (!std::isfinite(sample.coverage) || !std::isfinite(sample.normal_x) ||
                !std::isfinite(sample.normal_y) || !std::isfinite(sample.edge) ||
                !std::isfinite(sample.thickness)) {
                return not_run(scenario.requirement, "Surface Field contains a non-finite sample");
            }
            const double coverage = static_cast<double>(sample.coverage);
            coverage_weight += coverage;
            coverage_x += coverage * (static_cast<double>(x) + 0.5);
            coverage_y += coverage * (static_cast<double>(y) + 0.5);

            const double edge = static_cast<double>(sample.edge);
            const double nx = static_cast<double>(sample.normal_x);
            const double ny = static_cast<double>(sample.normal_y);
            const double delta = luminance(output.pixels.at(x, y), output.format) -
                luminance(control.pixels.at(x, y), control.format);
            edge_weight += edge;
            edge_delta += edge * delta;
            edge_delta_squared += edge * delta * delta;
            normal_length += edge * std::sqrt(nx * nx + ny * ny);
            normal_x_second += edge * nx * nx;
            normal_y_second += edge * ny * ny;
            normal_cross_absolute += edge * std::abs(nx * ny);
        }
    }
    if (!(coverage_weight > std::numeric_limits<double>::epsilon())) {
        return not_run(scenario.requirement, "Surface Field has insufficient coverage samples");
    }
    if (!(edge_weight > std::numeric_limits<double>::epsilon())) {
        return not_run(scenario.requirement, "Surface Field has insufficient edge-band samples");
    }

    const double centroid_x = coverage_x / coverage_weight;
    const double centroid_y = coverage_y / coverage_weight;
    double variance_x{};
    double variance_y{};
    for (std::uint32_t y = 0; y < scenario.height; ++y) {
        for (std::uint32_t x = 0; x < scenario.width; ++x) {
            const float u = (static_cast<float>(x) + 0.5F) /
                static_cast<float>(scenario.width);
            const float v = (static_cast<float>(y) + 0.5F) /
                static_cast<float>(scenario.height);
            const double coverage = static_cast<double>(field.sample_uv(u, v).coverage);
            const double dx = static_cast<double>(x) + 0.5 - centroid_x;
            const double dy = static_cast<double>(y) + 0.5 - centroid_y;
            variance_x += coverage * dx * dx;
            variance_y += coverage * dy * dy;
        }
    }
    variance_x /= coverage_weight;
    variance_y /= coverage_weight;

    return measured(scenario.requirement, {
        {"requested_optical_edge_amount", scenario.requested_effect_amount},
        {"coverage_weight_sum_px", coverage_weight},
        {"coverage_centroid_x_px", centroid_x},
        {"coverage_centroid_y_px", centroid_y},
        {"coverage_variance_x_px2", variance_x},
        {"coverage_variance_y_px2", variance_y},
        {"edge_weight_sum_px", edge_weight},
        {"coverage_to_edge_weight_ratio_px", coverage_weight / edge_weight},
        {"edge_weighted_luminance_delta_mean", edge_delta / edge_weight},
        {"edge_weighted_luminance_delta_rms",
            std::sqrt(edge_delta_squared / edge_weight)},
        {"edge_weighted_normal_length_mean", normal_length / edge_weight},
        {"edge_weighted_normal_x_second_moment", normal_x_second / edge_weight},
        {"edge_weighted_normal_y_second_moment", normal_y_second / edge_weight},
        {"edge_weighted_normal_xy_absolute_moment", normal_cross_absolute / edge_weight},
    }, "caller-provided optical-edge-only isolation is not independently verified");
}

MetricResult measure_dynamic_response(
    const ConformanceExecutionPlan& plan,
    std::uint64_t qpc_frequency,
    std::span<const DynamicFrameSample> frames) {
    if (plan.dynamic_frame_schedule.size() != conformance_dynamic_frame_count) {
        return not_run(
            CalibrationRequirement::lg_r5_dynamic_response,
            "deterministic 75-frame R5 schedule is incomplete; LG-R5 is NOT RUN");
    }
    if (!validate_conformance_execution_plan(plan).is_valid()) {
        return not_run(
            CalibrationRequirement::lg_r5_dynamic_response,
            "R5 execution plan is not a canonical executable contract; LG-R5 is NOT RUN");
    }
    const auto scenario_item = std::ranges::find_if(plan.cases, [](const auto& item) {
        return item.scenario.requirement == CalibrationRequirement::lg_r5_dynamic_response;
    });
    if (scenario_item == plan.cases.end()) {
        return not_run(
            CalibrationRequirement::lg_r5_dynamic_response,
            "plan contains no LG-R5 scenario");
    }
    const CalibrationScenario& scenario = scenario_item->scenario;
    if (scenario.requirement != CalibrationRequirement::lg_r5_dynamic_response) {
        return not_run(scenario.requirement, "scenario is not an LG-R5 dynamic calibration");
    }
    if (scenario.width == 0U || scenario.height == 0U) {
        return not_run(scenario.requirement, "scenario dimensions must be non-zero");
    }
    if (!std::isfinite(scenario.requested_effect_amount)) {
        return not_run(scenario.requirement, "requested effect amount must be finite");
    }
    if (qpc_frequency == 0U) {
        return not_run(scenario.requirement, "QPC frequency must be non-zero");
    }
    if (frames.size() != plan.dynamic_frame_schedule.size()) {
        return not_run(
            scenario.requirement,
            "R5 evidence must contain exactly the scheduled 75 frames");
    }

    CalibrationFormat format = frames.front().output.format;
    if (!valid_format(format)) {
        return not_run(scenario.requirement, "readback format must be known");
    }
    if (frames.front().output.pixels.width() != scenario.width ||
        frames.front().output.pixels.height() != scenario.height) {
        return not_run(
            scenario.requirement,
            "initial dynamic readback dimensions do not match the calibration scenario");
    }
    std::uint64_t dimension_changes{};
    for (std::size_t index = 0; index < frames.size(); ++index) {
        const DynamicFrameSample& frame = frames[index];
        const DynamicFrameContract& contract = plan.dynamic_frame_schedule[index];
        if (frame.case_id != contract.case_id ||
            frame.comparison_group_id != contract.comparison_group_id ||
            frame.analysis_sequence_id != contract.analysis_sequence_id ||
            frame.routing != contract.routing || frame.phase != contract.phase ||
            frame.stimulus != contract.stimulus ||
            frame.frame_ordinal != contract.frame_ordinal ||
            frame.phase_frame_ordinal != contract.phase_frame_ordinal) {
            return not_run(scenario.requirement, "R5 frame metadata does not match schedule");
        }
        if (!std::isfinite(frame.renderer_input.time_seconds)) {
            return not_run(scenario.requirement, "resolved renderer time must be finite");
        }
        if (!same_resolved_renderer_input(frame.renderer_input, contract.renderer_input) ||
            frame.renderer_input_digest == 0U ||
            frame.renderer_input_digest != contract.renderer_input_digest ||
            frame.renderer_input_digest != digest_resolved_renderer_input(frame.renderer_input)) {
            return not_run(scenario.requirement, "resolved renderer input or digest drifted from schedule");
        }
        if (frame.marker_schema_version != validation::marker_protocol::schema_version ||
            frame.provider_nonce == 0U || frame.content_sequence == 0U ||
            frame.output_digest == 0U || frame.graph_revision.empty() ||
            frame.shader_revision.empty() || frame.source_revision.empty()) {
            return not_run(scenario.requirement, "R5 frame freshness, marker, digest, or revision evidence is missing");
        }
        if (frame.output.format != format || frame.output.format != CalibrationFormat::srgb_rgba_float) {
            return not_run(scenario.requirement, "dynamic readback format mismatch");
        }
        if (!finite_image(frame.output.pixels)) {
            return not_run(
                scenario.requirement,
                "dynamic readback is empty, malformed, or non-finite");
        }
        if (frame.output.pixels.width() != contract.renderer_input.target_width_px ||
            frame.output.pixels.height() != contract.renderer_input.target_height_px) {
            return not_run(scenario.requirement, "dynamic readback dimensions do not match scheduled renderer input");
        }
        if (frame.output_digest != digest_calibration_readback(frame.output)) {
            return not_run(scenario.requirement, "dynamic output digest does not bind its readback");
        }
        if (index == 0U) {
            if (frame.elapsed_us != 0U || frame.qpc_ticks == 0U) {
                return not_run(scenario.requirement, "first R5 frame must establish a non-zero QPC origin");
            }
        } else {
            const DynamicFrameSample& previous = frames[index - 1U];
            if (frame.qpc_ticks <= previous.qpc_ticks) {
                return not_run(scenario.requirement, "QPC ticks must increase strictly");
            }
            const std::uint64_t expected_elapsed_us = elapsed_us_from_qpc(
                frames.front().qpc_ticks,
                frame.qpc_ticks,
                qpc_frequency);
            if (frame.elapsed_us != expected_elapsed_us ||
                frame.elapsed_us < contract.minimum_elapsed_us) {
                return not_run(scenario.requirement, "R5 elapsed time is not QPC-derived or violates schedule");
            }
            if (frame.content_sequence <= previous.content_sequence) {
                return not_run(scenario.requirement, "R5 content sequence must advance for every recorded frame");
            }
            if (frame.provider_nonce == previous.provider_nonce ||
                frame.output_digest == previous.output_digest) {
                return not_run(scenario.requirement, "R5 nonce or output digest repeated across recorded frames");
            }
        }
        const bool dimensions_changed = index > 0U &&
            (frame.output.pixels.width() != frames[index - 1U].output.pixels.width() ||
                frame.output.pixels.height() != frames[index - 1U].output.pixels.height());
        const bool group_baseline_reset = index > 0U &&
            contract.phase == ConformancePhase::baseline &&
            contract.phase_frame_ordinal == 0U &&
            contract.comparison_group_id != plan.dynamic_frame_schedule[index - 1U]
                .comparison_group_id &&
            plan.dynamic_frame_schedule[index - 1U].phase == ConformancePhase::settle;
        if (dimensions_changed && frame.stimulus != DynamicStimulus::resize &&
            !group_baseline_reset) {
            return not_run(
                scenario.requirement,
                "dynamic readback dimensions changed outside a resize stimulus or group reset");
        }
        if (dimensions_changed) {
            ++dimension_changes;
        }
    }

    // The schedule's global minimum timestamps prevent early individual
    // frames, but cannot by themselves prove that a delayed phase occupied
    // its declared capture interval. Bind every phase's first and last
    // observed QPC ticks to its sampling contract.
    std::size_t phase_begin = 0U;
    for (const auto& item : plan.cases) {
        if (item.scenario.requirement != CalibrationRequirement::lg_r5_dynamic_response) {
            continue;
        }
        const std::size_t current_phase_begin = phase_begin;
        while (phase_begin < plan.dynamic_frame_schedule.size() &&
            plan.dynamic_frame_schedule[phase_begin].case_id == item.case_id) {
            ++phase_begin;
        }
        if (phase_begin == current_phase_begin ||
            phase_begin - current_phase_begin < item.sampling.minimum_samples) {
            return not_run(
                scenario.requirement,
                "R5 phase contains fewer frames than its sampling contract");
        }
        const std::uint64_t required_duration_us =
            static_cast<std::uint64_t>(item.sampling.minimum_duration_ms) * 1000ULL;
        const std::uint64_t required_ticks =
            minimum_qpc_ticks_for_us(required_duration_us, qpc_frequency);
        const std::uint64_t observed_ticks =
            frames[phase_begin - 1U].qpc_ticks - frames[current_phase_begin].qpc_ticks;
        if (observed_ticks < required_ticks) {
            return not_run(
                scenario.requirement,
                "R5 phase did not cover its required QPC capture duration");
        }
    }
    if (phase_begin != frames.size()) {
        return not_run(
            scenario.requirement,
            "R5 schedule contains frames outside its declared dynamic phases");
    }

    constexpr std::array<const char*, 5> stimulus_names{
        "background", "move", "resize", "hover", "press"};
    std::array<std::uint64_t, stimulus_names.size()> stimulus_counts{};
    std::array<double, stimulus_names.size()> stimulus_delta_sums{};
    std::uint64_t stale_pairs{};
    std::uint64_t dropped_sequences{};
    std::uint64_t sequence_advances{};
    std::uint64_t identical_pairs{};
    std::uint64_t background_stale_pairs{};
    double interval_sum{};
    double interval_squared_sum{};
    double interval_max{};
    double delta_sum{};
    double delta_max{};
    double rate_sum{};
    double rate_max{};
    double rate_jump_sum{};
    double rate_jump_max{};
    std::uint64_t rate_jump_count{};
    double previous_rate{};
    bool have_previous_rate{};

    for (std::size_t index = 1U; index < frames.size(); ++index) {
        const DynamicFrameSample& previous = frames[index - 1U];
        const DynamicFrameSample& current = frames[index];
        const double interval_seconds = static_cast<double>(
            current.qpc_ticks - previous.qpc_ticks) / static_cast<double>(qpc_frequency);
        const double delta = resampled_linear_rgb_rms_difference(
            previous.output.pixels,
            current.output.pixels,
            format);
        const double rate = delta / interval_seconds;
        interval_sum += interval_seconds;
        interval_squared_sum += interval_seconds * interval_seconds;
        interval_max = std::max(interval_max, interval_seconds);
        delta_sum += delta;
        delta_max = std::max(delta_max, delta);
        rate_sum += rate;
        rate_max = std::max(rate_max, rate);
        if (delta == 0.0) {
            ++identical_pairs;
        }
        if (have_previous_rate) {
            const double jump = std::abs(rate - previous_rate);
            rate_jump_sum += jump;
            rate_jump_max = std::max(rate_jump_max, jump);
            ++rate_jump_count;
        }
        previous_rate = rate;
        have_previous_rate = true;

        const std::uint64_t sequence_delta = current.content_sequence - previous.content_sequence;
        ++sequence_advances;
        dropped_sequences += sequence_delta - 1U;

        const int label = stimulus_index(current.stimulus);
        if (label >= 0) {
            ++stimulus_counts[static_cast<std::size_t>(label)];
            stimulus_delta_sums[static_cast<std::size_t>(label)] += delta;
        }
    }
    if (std::ranges::any_of(stimulus_counts, [](std::uint64_t count) { return count == 0U; })) {
        return not_run(scenario.requirement, "one or more required stimulus labels have no frame pair");
    }

    const double pair_count = static_cast<double>(frames.size() - 1U);
    const double interval_mean = interval_sum / pair_count;
    const double interval_variance = std::max(
        interval_squared_sum / pair_count - interval_mean * interval_mean,
        0.0);
    std::vector<Measurement> values{
        {"frame_count", static_cast<double>(frames.size())},
        {"duration_seconds", static_cast<double>(frames.back().qpc_ticks -
            frames.front().qpc_ticks) / static_cast<double>(qpc_frequency)},
        {"qpc_interval_mean_ms", interval_mean * 1000.0},
        {"qpc_interval_rms_jitter_ms", std::sqrt(interval_variance) * 1000.0},
        {"qpc_interval_max_ms", interval_max * 1000.0},
        {"content_stale_pair_count", static_cast<double>(stale_pairs)},
        {"background_stale_pair_count", static_cast<double>(background_stale_pairs)},
        {"content_dropped_sequence_count", static_cast<double>(dropped_sequences)},
        {"content_sequence_advance_count", static_cast<double>(sequence_advances)},
        {"dimension_change_count", static_cast<double>(dimension_changes)},
        {"output_identical_pair_count", static_cast<double>(identical_pairs)},
        {"output_linear_rgb_rms_delta_mean", delta_sum / pair_count},
        {"output_linear_rgb_rms_delta_max", delta_max},
        {"output_linear_rgb_rms_rate_mean_per_second", rate_sum / pair_count},
        {"output_linear_rgb_rms_rate_max_per_second", rate_max},
        {"output_linear_rgb_rms_rate_jump_mean_per_second", rate_jump_count == 0U
                ? 0.0
                : rate_jump_sum / static_cast<double>(rate_jump_count)},
        {"output_linear_rgb_rms_rate_jump_max_per_second", rate_jump_max},
    };
    for (std::size_t index = 0; index < stimulus_names.size(); ++index) {
        const std::string prefix = std::string{"stimulus_"} + stimulus_names[index];
        values.push_back({prefix + "_pair_count", static_cast<double>(stimulus_counts[index])});
        values.push_back({
            prefix + "_linear_rgb_rms_delta_mean",
            stimulus_delta_sums[index] / static_cast<double>(stimulus_counts[index]),
        });
    }
    return measured(
        scenario.requirement,
        std::move(values),
        "caller-provided stimulus and capture provenance is not independently verified; raw analysis is not an LG-R5 PASS");
}

namespace {

[[nodiscard]] const char* routing_name(ConformanceRouting routing) noexcept {
    switch (routing) {
    case ConformanceRouting::physical_stack:
        return "physical";
    case ConformanceRouting::shared_backdrop:
        return "shared";
    }
    return nullptr;
}

constexpr std::uint32_t calibration_width = 512U;
constexpr std::uint32_t calibration_height = 320U;
constexpr std::uint32_t resized_width = 576U;
constexpr std::uint32_t resized_height = 360U;
constexpr std::uint32_t marker_cell_size = 4U;
constexpr std::uint32_t marker_extent =
    marker_cell_size * conformance_marker_grid_extent;
constexpr std::size_t conformance_case_count = 34U;

struct InventoryEntry final {
    std::string_view case_suffix;
    std::string_view group_suffix;
    CalibrationRequirement requirement;
    CalibrationPattern pattern;
    SurfaceShape shape;
    ConformancePhase phase;
    DynamicStimulus stimulus;
};

// This inventory is deliberately independent of the generator loops below.
// It fixes every stable ID, group role, requirement, pattern, shape, phase, and
// dynamic label so a generator omission cannot validate against itself.
constexpr std::array<InventoryEntry, conformance_case_count> expected_inventory{{
    {"lg-r2-edge/control", "lg-r2-edge", CalibrationRequirement::lg_r2_blur,
        CalibrationPattern::vertical_edge, SurfaceShape::capsule,
        ConformancePhase::control, DynamicStimulus::none},
    {"lg-r2-edge/effect", "lg-r2-edge", CalibrationRequirement::lg_r2_blur,
        CalibrationPattern::vertical_edge, SurfaceShape::capsule,
        ConformancePhase::effect, DynamicStimulus::none},
    {"lg-r2-impulse/control", "lg-r2-impulse", CalibrationRequirement::lg_r2_blur,
        CalibrationPattern::centered_impulse, SurfaceShape::capsule,
        ConformancePhase::control, DynamicStimulus::none},
    {"lg-r2-impulse/effect", "lg-r2-impulse", CalibrationRequirement::lg_r2_blur,
        CalibrationPattern::centered_impulse, SurfaceShape::capsule,
        ConformancePhase::effect, DynamicStimulus::none},
    {"lg-r3-grid/zero", "lg-r3-grid", CalibrationRequirement::lg_r3_refraction,
        CalibrationPattern::rule_grid, SurfaceShape::capsule,
        ConformancePhase::control, DynamicStimulus::none},
    {"lg-r3-grid/low", "lg-r3-grid", CalibrationRequirement::lg_r3_refraction,
        CalibrationPattern::rule_grid, SurfaceShape::capsule,
        ConformancePhase::effect_low, DynamicStimulus::none},
    {"lg-r3-grid/high", "lg-r3-grid", CalibrationRequirement::lg_r3_refraction,
        CalibrationPattern::rule_grid, SurfaceShape::capsule,
        ConformancePhase::effect_high, DynamicStimulus::none},
    {"lg-r4-capsule-rim/control", "lg-r4-capsule-rim",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::capsule, ConformancePhase::control, DynamicStimulus::none},
    {"lg-r4-capsule-rim/effect", "lg-r4-capsule-rim",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::capsule, ConformancePhase::effect, DynamicStimulus::none},
    {"lg-r4-capsule-specular/control", "lg-r4-capsule-specular",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::capsule, ConformancePhase::control, DynamicStimulus::none},
    {"lg-r4-capsule-specular/effect", "lg-r4-capsule-specular",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::capsule, ConformancePhase::effect, DynamicStimulus::none},
    {"lg-r4-circle-rim/control", "lg-r4-circle-rim",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::circle, ConformancePhase::control, DynamicStimulus::none},
    {"lg-r4-circle-rim/effect", "lg-r4-circle-rim",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::circle, ConformancePhase::effect, DynamicStimulus::none},
    {"lg-r4-circle-specular/control", "lg-r4-circle-specular",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::circle, ConformancePhase::control, DynamicStimulus::none},
    {"lg-r4-circle-specular/effect", "lg-r4-circle-specular",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::circle, ConformancePhase::effect, DynamicStimulus::none},
    {"lg-r4-rounded-rectangle-rim/control", "lg-r4-rounded-rectangle-rim",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::rounded_rectangle, ConformancePhase::control,
        DynamicStimulus::none},
    {"lg-r4-rounded-rectangle-rim/effect", "lg-r4-rounded-rectangle-rim",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::rounded_rectangle, ConformancePhase::effect,
        DynamicStimulus::none},
    {"lg-r4-rounded-rectangle-specular/control", "lg-r4-rounded-rectangle-specular",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::rounded_rectangle, ConformancePhase::control,
        DynamicStimulus::none},
    {"lg-r4-rounded-rectangle-specular/effect", "lg-r4-rounded-rectangle-specular",
        CalibrationRequirement::lg_r4_optical_edge, CalibrationPattern::neutral,
        SurfaceShape::rounded_rectangle, ConformancePhase::effect,
        DynamicStimulus::none},
    {"lg-r5-background/baseline", "lg-r5-background",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::baseline, DynamicStimulus::background},
    {"lg-r5-background/stimulus", "lg-r5-background",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::stimulus, DynamicStimulus::background},
    {"lg-r5-background/settle", "lg-r5-background",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::settle, DynamicStimulus::background},
    {"lg-r5-move/baseline", "lg-r5-move",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::baseline, DynamicStimulus::move},
    {"lg-r5-move/stimulus", "lg-r5-move",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::stimulus, DynamicStimulus::move},
    {"lg-r5-move/settle", "lg-r5-move",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::settle, DynamicStimulus::move},
    {"lg-r5-resize/baseline", "lg-r5-resize",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::baseline, DynamicStimulus::resize},
    {"lg-r5-resize/stimulus", "lg-r5-resize",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::stimulus, DynamicStimulus::resize},
    {"lg-r5-resize/settle", "lg-r5-resize",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::settle, DynamicStimulus::resize},
    {"lg-r5-hover/baseline", "lg-r5-hover",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::baseline, DynamicStimulus::hover},
    {"lg-r5-hover/stimulus", "lg-r5-hover",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::stimulus, DynamicStimulus::hover},
    {"lg-r5-hover/settle", "lg-r5-hover",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::settle, DynamicStimulus::hover},
    {"lg-r5-press/baseline", "lg-r5-press",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::baseline, DynamicStimulus::press},
    {"lg-r5-press/stimulus", "lg-r5-press",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::stimulus, DynamicStimulus::press},
    {"lg-r5-press/settle", "lg-r5-press",
        CalibrationRequirement::lg_r5_dynamic_response, CalibrationPattern::rule_grid,
        SurfaceShape::capsule, ConformancePhase::settle, DynamicStimulus::press},
}};

[[nodiscard]] ConformanceRoutingContract routing_contract(
    ConformanceRouting routing) noexcept {
    if (routing == ConformanceRouting::shared_backdrop) {
        return {
            ConformanceLayerSource::frozen_base,
            ConformanceLayerSource::frozen_base_blur,
            false,
            false,
            false,
        };
    }
    return {
        ConformanceLayerSource::first_composite,
        ConformanceLayerSource::first_composite_blur,
        true,
        true,
        true,
    };
}

[[nodiscard]] ConformanceEvidenceRequirements evidence_contract(
    ConformanceRouting routing) {
    ConformanceEvidenceRequirements evidence{};
    if (routing == ConformanceRouting::physical_stack) {
        evidence.required_readbacks = {
            ConformanceResourceRole::frozen_base,
            ConformanceResourceRole::frozen_base_blur,
            ConformanceResourceRole::physical_c1,
            ConformanceResourceRole::physical_c1_blur,
            ConformanceResourceRole::final_output,
        };
    } else {
        evidence.required_readbacks = {
            ConformanceResourceRole::frozen_base,
            ConformanceResourceRole::frozen_base_blur,
            ConformanceResourceRole::final_output,
        };
    }
    return evidence;
}

[[nodiscard]] core::MaterialSettings isolated_material() noexcept {
    core::MaterialSettings material{};
    material.blur_mix = 0.0F;
    material.refraction_px = 0.0F;
    material.dispersion_px = 0.0F;
    material.opacity = 1.0F;
    material.rim_strength = 0.0F;
    material.specular_strength = 0.0F;
    material.roughness = 0.5F;
    material.noise_strength = 0.0F;
    material.tint = {1.0F, 1.0F, 1.0F, 1.0F};
    material.response = 0.55F;
    return material;
}

[[nodiscard]] core::MaterialSettings fixed_first_layer_material() noexcept {
    auto material = isolated_material();
    material.blur_mix = 0.45F;
    material.refraction_px = 2.0F;
    material.opacity = 0.62F;
    material.rim_strength = 0.08F;
    material.tint = {0.92F, 0.97F, 1.0F, 1.0F};
    return material;
}

[[nodiscard]] SurfaceGeometry calibration_geometry(SurfaceShape shape) noexcept {
    SurfaceGeometry geometry{};
    geometry.shape = shape;
    geometry.center_x = 0.5F;
    geometry.center_y = 0.5F;
    switch (shape) {
    case SurfaceShape::capsule:
        geometry.width = 0.76F;
        geometry.height = 0.58F;
        break;
    case SurfaceShape::circle:
        geometry.width = 0.56F;
        geometry.height = 0.56F;
        break;
    case SurfaceShape::rounded_rectangle:
        geometry.width = 0.68F;
        geometry.height = 0.52F;
        break;
    }
    geometry.corner_radius = 0.14F;
    geometry.group = 2U;
    return geometry;
}

[[nodiscard]] SurfaceGeometry fixed_first_layer_geometry() noexcept {
    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::rounded_rectangle;
    geometry.center_x = 0.38F;
    geometry.center_y = 0.5F;
    geometry.width = 0.54F;
    geometry.height = 0.46F;
    geometry.corner_radius = 0.12F;
    geometry.group = 1U;
    return geometry;
}

[[nodiscard]] std::vector<ConformanceRegion> marker_rects(
    std::uint32_t width,
    std::uint32_t height) {
    return {
        {0U, 0U, marker_extent, marker_extent},
        {width - marker_extent, 0U, marker_extent, marker_extent},
        {0U, height - marker_extent, marker_extent, marker_extent},
        {width - marker_extent, height - marker_extent, marker_extent, marker_extent},
        {(width - marker_extent) / 2U, 0U, marker_extent, marker_extent},
    };
}

[[nodiscard]] ConformanceRegion measurement_roi_for(
    const SurfaceGeometry& geometry,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    const double metric = static_cast<double>(std::min(width, height));
    const double inset = static_cast<double>(geometry.inset) * metric;
    const double half_width = std::max(
        static_cast<double>(geometry.width) * width * 0.5 - inset,
        0.001 * metric);
    const double half_height = std::max(
        static_cast<double>(geometry.height) * height * 0.5 - inset,
        0.001 * metric);
    const double center_x = static_cast<double>(geometry.center_x) * width;
    const double center_y = static_cast<double>(geometry.center_y) * height;
    const double shape_half_width = geometry.shape == SurfaceShape::circle
        ? std::min(half_width, half_height)
        : half_width;
    const double shape_half_height = geometry.shape == SurfaceShape::circle
        ? std::min(half_width, half_height)
        : half_height;
    const double padding = std::ceil(
        static_cast<double>(surface_field_optical_edge_support_px(width, height)) +
        static_cast<double>(conformance_max_calibration_refraction_px) +
        static_cast<double>(conformance_sampling_safety_px));
    const std::uint32_t left = static_cast<std::uint32_t>(std::max(
        std::floor(center_x - shape_half_width - padding), 0.0));
    const std::uint32_t top = static_cast<std::uint32_t>(std::max(
        std::floor(center_y - shape_half_height - padding), 0.0));
    const std::uint32_t right = static_cast<std::uint32_t>(std::min(
        std::ceil(center_x + shape_half_width + padding),
        static_cast<double>(width)));
    const std::uint32_t bottom = static_cast<std::uint32_t>(std::min(
        std::ceil(center_y + shape_half_height + padding),
        static_cast<double>(height)));
    return {left, top, right - left, bottom - top};
}

void refresh_spatial_contract(ConformanceExecutionCase& item) {
    item.marker_cell_size_px = marker_cell_size;
    item.marker_extent_px = marker_extent;
    item.marker_rects = marker_rects(item.scenario.width, item.scenario.height);
    item.measurement_roi = measurement_roi_for(
        item.layers[item.measured_layer_index].geometry,
        item.scenario.width,
        item.scenario.height);
}

[[nodiscard]] ConformanceExecutionCase base_case(
    ConformanceRouting routing,
    std::string group,
    std::string leaf,
    std::uint32_t sequence,
    CalibrationRequirement requirement,
    CalibrationPattern pattern,
    SurfaceShape shape,
    ConformancePhase phase) {
    const std::string prefix = std::string{routing_name(routing)} + "/";
    ConformanceExecutionCase result{};
    result.case_id = prefix + group + "/" + leaf;
    result.comparison_group_id = prefix + group;
    result.sequence_index = sequence;
    result.scenario.requirement = requirement;
    result.scenario.pattern = pattern;
    result.scenario.width = calibration_width;
    result.scenario.height = calibration_height;
    result.scenario.feature_spacing_px = 12U;
    result.scenario.shape = shape;
    result.routing = routing;
    result.routing_contract = routing_contract(routing);
    result.evidence = evidence_contract(routing);
    result.phase = phase;
    result.layers[0U] = {fixed_first_layer_material(), fixed_first_layer_geometry()};
    result.layers[1U] = {isolated_material(), calibration_geometry(shape)};
    result.measured_layer_index = 1U;
    refresh_spatial_contract(result);
    return result;
}

void add_r2_cases(ConformanceExecutionPlan& plan, std::uint32_t& sequence) {
    for (const auto& [name, pattern] : std::array{
             std::pair{"lg-r2-edge", CalibrationPattern::vertical_edge},
             std::pair{"lg-r2-impulse", CalibrationPattern::centered_impulse}}) {
        auto control = base_case(
            plan.routing, name, "control", sequence++,
            CalibrationRequirement::lg_r2_blur, pattern,
            SurfaceShape::capsule, ConformancePhase::control);
        auto effect = base_case(
            plan.routing, name, "effect", sequence++,
            CalibrationRequirement::lg_r2_blur, pattern,
            SurfaceShape::capsule, ConformancePhase::effect);
        effect.scenario.requested_effect_amount = 1.0F;
        effect.layers[effect.measured_layer_index].material.blur_mix = 1.0F;
        plan.cases.push_back(std::move(control));
        plan.cases.push_back(std::move(effect));
    }
}

void add_r3_cases(ConformanceExecutionPlan& plan, std::uint32_t& sequence) {
    for (const auto& [leaf, phase, amount] : std::array{
             std::tuple{"zero", ConformancePhase::control, 0.0F},
             std::tuple{"low", ConformancePhase::effect_low, 2.0F},
             std::tuple{"high", ConformancePhase::effect_high, 6.0F}}) {
        auto item = base_case(
            plan.routing, "lg-r3-grid", leaf, sequence++,
            CalibrationRequirement::lg_r3_refraction,
            CalibrationPattern::rule_grid, SurfaceShape::capsule, phase);
        item.scenario.requested_effect_amount = amount;
        item.layers[item.measured_layer_index].material.refraction_px = amount;
        plan.cases.push_back(std::move(item));
    }
}

void add_r4_cases(ConformanceExecutionPlan& plan, std::uint32_t& sequence) {
    for (const auto& [name, shape] : std::array{
             std::pair{"capsule", SurfaceShape::capsule},
             std::pair{"circle", SurfaceShape::circle},
             std::pair{"rounded-rectangle", SurfaceShape::rounded_rectangle}}) {
        for (const std::string_view term : std::array<std::string_view, 2>{"rim", "specular"}) {
            const std::string group = std::string{"lg-r4-"} + name + "-" +
                std::string{term};
            auto control = base_case(
                plan.routing, group, "control", sequence++,
                CalibrationRequirement::lg_r4_optical_edge,
                CalibrationPattern::neutral, shape, ConformancePhase::control);
            auto effect = base_case(
                plan.routing, group, "effect", sequence++,
                CalibrationRequirement::lg_r4_optical_edge,
                CalibrationPattern::neutral, shape, ConformancePhase::effect);
            if (term == "rim") {
                effect.scenario.requested_effect_amount = 0.35F;
                effect.layers[effect.measured_layer_index].material.rim_strength = 0.35F;
            } else {
                effect.scenario.requested_effect_amount = 0.20F;
                effect.layers[effect.measured_layer_index].material.specular_strength = 0.20F;
            }
            plan.cases.push_back(std::move(control));
            plan.cases.push_back(std::move(effect));
        }
    }
}

void apply_dynamic_state(
    ConformanceExecutionCase& item,
    DynamicStimulus stimulus,
    ConformancePhase phase) {
    item.stimulus = stimulus;
    const bool active = phase == ConformancePhase::stimulus;
    const bool settle = phase == ConformancePhase::settle;
    item.sampling = phase == ConformancePhase::baseline
        ? ConformanceSamplingContract{3U, 32U, true}
        : ConformanceSamplingContract{6U, 80U, true};
    switch (stimulus) {
    case DynamicStimulus::background:
        if (active || settle) {
            item.stimulus_value = 1.0F;
            item.backdrop_variant = 1U;
        }
        break;
    case DynamicStimulus::move:
        if (active || settle) {
            item.stimulus_value = 1.0F;
            item.layers[item.measured_layer_index].geometry.center_x = 0.54F;
        }
        if (active) {
            item.interaction.motion_px = {8.0F, 0.0F};
        }
        break;
    case DynamicStimulus::resize:
        if (active || settle) {
            item.stimulus_value = 1.0F;
            item.scenario.width = resized_width;
            item.scenario.height = resized_height;
        }
        break;
    case DynamicStimulus::hover:
        if (active || settle) {
            item.stimulus_value = 1.0F;
            item.interaction.hovered = true;
        }
        break;
    case DynamicStimulus::press:
        item.interaction.hovered = true;
        if (active) {
            item.stimulus_value = 1.0F;
            item.interaction.pressed = true;
            item.interaction.pressure = 1.0F;
        }
        break;
    case DynamicStimulus::none:
        break;
    }
    refresh_spatial_contract(item);
}

void add_r5_cases(ConformanceExecutionPlan& plan, std::uint32_t& sequence) {
    for (const auto& [name, stimulus] : std::array{
             std::pair{"background", DynamicStimulus::background},
             std::pair{"move", DynamicStimulus::move},
             std::pair{"resize", DynamicStimulus::resize},
             std::pair{"hover", DynamicStimulus::hover},
             std::pair{"press", DynamicStimulus::press}}) {
        const std::string group = std::string{"lg-r5-"} + name;
        for (const auto& [leaf, phase] : std::array{
                 std::pair{"baseline", ConformancePhase::baseline},
                 std::pair{"stimulus", ConformancePhase::stimulus},
                 std::pair{"settle", ConformancePhase::settle}}) {
            auto item = base_case(
                plan.routing, group, leaf, sequence++,
                CalibrationRequirement::lg_r5_dynamic_response,
                CalibrationPattern::rule_grid, SurfaceShape::capsule, phase);
            item.scenario.requested_effect_amount = 1.0F;
            item.analysis_sequence_id = std::string{routing_name(plan.routing)} +
                "/lg-r5-dynamic-sequence";
            apply_dynamic_state(item, stimulus, phase);
            plan.cases.push_back(std::move(item));
        }
    }
}

[[nodiscard]] ResolvedRendererInput resolved_renderer_input_for(
    const ConformanceExecutionCase& item,
    std::uint32_t frame_ordinal) noexcept {
    ResolvedRendererInput input{};
    input.material = item.layers[item.measured_layer_index].material;
    input.geometry = item.layers[item.measured_layer_index].geometry;
    input.target_width_px = item.scenario.width;
    input.target_height_px = item.scenario.height;
    input.motion_px = item.interaction.motion_px;
    input.time_seconds = static_cast<float>(
        static_cast<double>(frame_ordinal * conformance_dynamic_frame_interval_us) /
        1000000.0);
    input.interaction = item.interaction;
    input.backdrop_variant = item.backdrop_variant;
    return input;
}

void add_r5_dynamic_frame_schedule(ConformanceExecutionPlan& plan) {
    plan.dynamic_frame_schedule.clear();
    plan.dynamic_frame_schedule.reserve(conformance_dynamic_frame_count);

    std::uint32_t frame_ordinal{};
    for (const auto& item : plan.cases) {
        if (item.scenario.requirement != CalibrationRequirement::lg_r5_dynamic_response) {
            continue;
        }

        std::uint32_t frame_count{};
        switch (item.phase) {
        case ConformancePhase::baseline:
            frame_count = static_cast<std::uint32_t>(
                conformance_dynamic_baseline_frame_count);
            break;
        case ConformancePhase::stimulus:
        case ConformancePhase::settle:
            frame_count = static_cast<std::uint32_t>(
                conformance_dynamic_transition_frame_count);
            break;
        default:
            continue;
        }

        for (std::uint32_t phase_frame_ordinal = 0U;
             phase_frame_ordinal < frame_count;
             ++phase_frame_ordinal) {
            DynamicFrameContract frame{};
            frame.case_id = item.case_id;
            frame.comparison_group_id = item.comparison_group_id;
            frame.analysis_sequence_id = item.analysis_sequence_id;
            frame.routing = item.routing;
            frame.phase = item.phase;
            frame.stimulus = item.stimulus;
            frame.frame_ordinal = frame_ordinal;
            frame.phase_frame_ordinal = phase_frame_ordinal;
            frame.minimum_elapsed_us =
                static_cast<std::uint64_t>(frame_ordinal) *
                conformance_dynamic_frame_interval_us;
            frame.renderer_input = resolved_renderer_input_for(item, frame_ordinal);
            frame.renderer_input_digest =
                digest_resolved_renderer_input(frame.renderer_input);
            plan.dynamic_frame_schedule.push_back(std::move(frame));
            ++frame_ordinal;
        }
    }
}

[[nodiscard]] bool finite_material(const core::MaterialSettings& material) noexcept {
    return std::isfinite(material.blur_mix) && std::isfinite(material.refraction_px) &&
        std::isfinite(material.dispersion_px) && std::isfinite(material.opacity) &&
        std::isfinite(material.rim_strength) && std::isfinite(material.specular_strength) &&
        std::isfinite(material.roughness) && std::isfinite(material.noise_strength) &&
        std::isfinite(material.response) &&
        std::ranges::all_of(material.tint, [](float value) { return std::isfinite(value); });
}

[[nodiscard]] bool finite_geometry(const SurfaceGeometry& geometry) noexcept {
    return std::isfinite(geometry.center_x) && std::isfinite(geometry.center_y) &&
        std::isfinite(geometry.width) && std::isfinite(geometry.height) &&
        std::isfinite(geometry.corner_radius) && std::isfinite(geometry.inset);
}

[[nodiscard]] bool region_inside(
    const ConformanceRegion& region,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    return region.width != 0U && region.height != 0U &&
        static_cast<std::uint64_t>(region.x) + region.width <= width &&
        static_cast<std::uint64_t>(region.y) + region.height <= height;
}

[[nodiscard]] bool regions_overlap(
    const ConformanceRegion& first,
    const ConformanceRegion& second) noexcept {
    const std::uint64_t first_right = static_cast<std::uint64_t>(first.x) + first.width;
    const std::uint64_t first_bottom = static_cast<std::uint64_t>(first.y) + first.height;
    const std::uint64_t second_right = static_cast<std::uint64_t>(second.x) + second.width;
    const std::uint64_t second_bottom = static_cast<std::uint64_t>(second.y) + second.height;
    return first.x < second_right && second.x < first_right &&
        first.y < second_bottom && second.y < first_bottom;
}

[[nodiscard]] bool same_material(
    const core::MaterialSettings& first,
    const core::MaterialSettings& second) noexcept {
    return first.blur_mix == second.blur_mix &&
        first.refraction_px == second.refraction_px &&
        first.dispersion_px == second.dispersion_px &&
        first.opacity == second.opacity && first.rim_strength == second.rim_strength &&
        first.specular_strength == second.specular_strength &&
        first.roughness == second.roughness &&
        first.noise_strength == second.noise_strength && first.tint == second.tint &&
        first.response == second.response;
}

[[nodiscard]] bool same_geometry(
    const SurfaceGeometry& first,
    const SurfaceGeometry& second) noexcept {
    return first.shape == second.shape && first.center_x == second.center_x &&
        first.center_y == second.center_y && first.width == second.width &&
        first.height == second.height && first.corner_radius == second.corner_radius &&
        first.inset == second.inset && first.group == second.group;
}

[[nodiscard]] bool same_region(
    const ConformanceRegion& first,
    const ConformanceRegion& second) noexcept {
    return first.x == second.x && first.y == second.y &&
        first.width == second.width && first.height == second.height;
}

[[nodiscard]] bool same_routing_contract(
    const ConformanceRoutingContract& first,
    const ConformanceRoutingContract& second) noexcept {
    return first.second_sharp_source == second.second_sharp_source &&
        first.second_blur_source == second.second_blur_source &&
        first.opaque_base_normalization == second.opaque_base_normalization &&
        first.c1_intermediate == second.c1_intermediate &&
        first.redraw_first_to_transparent_output ==
            second.redraw_first_to_transparent_output;
}

[[nodiscard]] bool same_layer(
    const ConformanceLayerState& first,
    const ConformanceLayerState& second) noexcept {
    return same_material(first.material, second.material) &&
        same_geometry(first.geometry, second.geometry);
}

[[nodiscard]] bool same_interaction(
    const ConformanceInteractionInput& first,
    const ConformanceInteractionInput& second) noexcept {
    return first.hovered == second.hovered && first.pressed == second.pressed &&
        first.pressure == second.pressure && first.motion_px == second.motion_px;
}

[[nodiscard]] bool same_sampling(
    const ConformanceSamplingContract& first,
    const ConformanceSamplingContract& second) noexcept {
    return first.minimum_samples == second.minimum_samples &&
        first.minimum_duration_ms == second.minimum_duration_ms &&
        first.vsync_cadence == second.vsync_cadence;
}

[[nodiscard]] bool complete_evidence_contract(
    const ConformanceEvidenceRequirements& evidence,
    ConformanceRouting routing) noexcept {
    const auto required = [](ConformanceEvidenceApplicability value) noexcept {
        return value == ConformanceEvidenceApplicability::required;
    };
    if (!required(evidence.live_capture) || !required(evidence.gpu_readback) ||
        !required(evidence.human_review) || !required(evidence.actual_route_trace) ||
        !required(evidence.layer_material_geometry_provenance) ||
        !required(evidence.provider_freshness_nonce_provenance) ||
        !required(evidence.format_color_space_attestation) ||
        !required(evidence.graph_shader_source_revision)) {
        return false;
    }
    const std::array physical_roles{
        ConformanceResourceRole::frozen_base,
        ConformanceResourceRole::frozen_base_blur,
        ConformanceResourceRole::physical_c1,
        ConformanceResourceRole::physical_c1_blur,
        ConformanceResourceRole::final_output,
    };
    const std::array shared_roles{
        ConformanceResourceRole::frozen_base,
        ConformanceResourceRole::frozen_base_blur,
        ConformanceResourceRole::final_output,
    };
    return routing == ConformanceRouting::physical_stack
        ? std::ranges::equal(evidence.required_readbacks, physical_roles)
        : std::ranges::equal(evidence.required_readbacks, shared_roles);
}

[[nodiscard]] bool roi_contains_surface_boundary(
    const ConformanceRegion& roi,
    const SurfaceGeometry& geometry,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    const double metric = static_cast<double>(std::min(width, height));
    const double inset = static_cast<double>(geometry.inset) * metric;
    const double half_width = std::max(
        static_cast<double>(geometry.width) * width * 0.5 - inset,
        0.001 * metric);
    const double half_height = std::max(
        static_cast<double>(geometry.height) * height * 0.5 - inset,
        0.001 * metric);
    const double shape_half_width = geometry.shape == SurfaceShape::circle
        ? std::min(half_width, half_height)
        : half_width;
    const double shape_half_height = geometry.shape == SurfaceShape::circle
        ? std::min(half_width, half_height)
        : half_height;
    const double padding = std::ceil(
        static_cast<double>(surface_field_optical_edge_support_px(width, height)) +
        static_cast<double>(conformance_max_calibration_refraction_px) +
        static_cast<double>(conformance_sampling_safety_px));
    const double left = static_cast<double>(geometry.center_x) * width -
        shape_half_width - padding;
    const double right = static_cast<double>(geometry.center_x) * width +
        shape_half_width + padding;
    const double top = static_cast<double>(geometry.center_y) * height -
        shape_half_height - padding;
    const double bottom = static_cast<double>(geometry.center_y) * height +
        shape_half_height + padding;
    const double roi_right = static_cast<double>(roi.x) + roi.width;
    const double roi_bottom = static_cast<double>(roi.y) + roi.height;
    return left >= 0.0 && top >= 0.0 && right <= width && bottom <= height &&
        static_cast<double>(roi.x) <= left && static_cast<double>(roi.y) <= top &&
        roi_right >= right && roi_bottom >= bottom;
}

[[nodiscard]] bool valid_marker_contract(const ConformanceExecutionCase& item) noexcept {
    if (item.marker_rects.size() != conformance_marker_count ||
        item.marker_cell_size_px < 2U || item.marker_extent_px == 0U ||
        static_cast<std::uint64_t>(item.marker_cell_size_px) *
                conformance_marker_grid_extent != item.marker_extent_px) {
        return false;
    }
    for (std::size_t index = 0U; index < item.marker_rects.size(); ++index) {
        const auto& marker = item.marker_rects[index];
        if (marker.width != item.marker_extent_px || marker.height != item.marker_extent_px ||
            !region_inside(marker, item.scenario.width, item.scenario.height) ||
            regions_overlap(marker, item.measurement_roi)) {
            return false;
        }
        for (std::size_t prior = 0U; prior < index; ++prior) {
            if (regions_overlap(marker, item.marker_rects[prior])) {
                return false;
            }
        }
    }
    return true;
}

enum MaterialDifference : std::uint32_t {
    material_blur = 1U << 0U,
    material_refraction = 1U << 1U,
    material_dispersion = 1U << 2U,
    material_opacity = 1U << 3U,
    material_rim = 1U << 4U,
    material_specular = 1U << 5U,
    material_roughness = 1U << 6U,
    material_noise = 1U << 7U,
    material_tint = 1U << 8U,
    material_response = 1U << 9U,
};

[[nodiscard]] std::uint32_t material_difference_mask(
    const core::MaterialSettings& first,
    const core::MaterialSettings& second) noexcept {
    std::uint32_t result{};
    result |= first.blur_mix == second.blur_mix ? 0U : material_blur;
    result |= first.refraction_px == second.refraction_px ? 0U : material_refraction;
    result |= first.dispersion_px == second.dispersion_px ? 0U : material_dispersion;
    result |= first.opacity == second.opacity ? 0U : material_opacity;
    result |= first.rim_strength == second.rim_strength ? 0U : material_rim;
    result |= first.specular_strength == second.specular_strength ? 0U : material_specular;
    result |= first.roughness == second.roughness ? 0U : material_roughness;
    result |= first.noise_strength == second.noise_strength ? 0U : material_noise;
    result |= first.tint == second.tint ? 0U : material_tint;
    result |= first.response == second.response ? 0U : material_response;
    return result;
}

[[nodiscard]] bool fixed_non_material_pair_inputs(
    const ConformanceExecutionCase& first,
    const ConformanceExecutionCase& second) noexcept {
    return first.routing == second.routing &&
        same_routing_contract(first.routing_contract, second.routing_contract) &&
        same_layer(first.layers[0U], second.layers[0U]) &&
        same_geometry(first.layers[1U].geometry, second.layers[1U].geometry) &&
        first.scenario.pattern == second.scenario.pattern &&
        first.scenario.width == second.scenario.width &&
        first.scenario.height == second.scenario.height &&
        first.scenario.feature_spacing_px == second.scenario.feature_spacing_px &&
        first.scenario.shape == second.scenario.shape &&
        first.backdrop_variant == second.backdrop_variant &&
        same_interaction(first.interaction, second.interaction) &&
        same_sampling(first.sampling, second.sampling) &&
        same_region(first.measurement_roi, second.measurement_roi) &&
        first.marker_rects == second.marker_rects;
}

[[nodiscard]] bool isolated_second_material(
    const core::MaterialSettings& material,
    std::uint32_t allowed_difference) noexcept {
    const core::MaterialSettings baseline = isolated_material();
    return (material_difference_mask(material, baseline) & ~allowed_difference) == 0U;
}

void hash_byte(std::uint64_t& digest, std::uint8_t value) noexcept {
    digest ^= value;
    digest *= 1099511628211ULL;
}

void hash_u32(std::uint64_t& digest, std::uint32_t value) noexcept {
    for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
        hash_byte(digest, static_cast<std::uint8_t>((value >> shift) & 0xFFU));
    }
}

void hash_u64(std::uint64_t& digest, std::uint64_t value) noexcept {
    for (std::uint32_t shift = 0U; shift < 64U; shift += 8U) {
        hash_byte(digest, static_cast<std::uint8_t>((value >> shift) & 0xFFU));
    }
}

void hash_float(std::uint64_t& digest, float value) noexcept {
    hash_u32(digest, std::bit_cast<std::uint32_t>(value));
}

void hash_bool(std::uint64_t& digest, bool value) noexcept {
    hash_byte(digest, value ? 1U : 0U);
}

void hash_string(std::uint64_t& digest, std::string_view value) noexcept {
    for (const char character : value) {
        hash_byte(digest, static_cast<std::uint8_t>(
            static_cast<unsigned char>(character)));
    }
    hash_byte(digest, 0xFFU);
}

[[nodiscard]] std::uint64_t inventory_digest(const ConformanceExecutionPlan& plan) noexcept {
    std::uint64_t digest = 14695981039346656037ULL;
    hash_u32(digest, plan.schema_version);
    hash_byte(digest, static_cast<std::uint8_t>(plan.routing));
    hash_u64(digest, static_cast<std::uint64_t>(plan.cases.size()));
    for (const auto& item : plan.cases) {
        hash_string(digest, item.case_id);
        hash_string(digest, item.comparison_group_id);
        hash_string(digest, item.analysis_sequence_id);
        hash_u32(digest, item.sequence_index);
        hash_byte(digest, static_cast<std::uint8_t>(item.scenario.requirement));
        hash_byte(digest, static_cast<std::uint8_t>(item.scenario.pattern));
        hash_byte(digest, static_cast<std::uint8_t>(item.scenario.shape));
        hash_byte(digest, static_cast<std::uint8_t>(item.phase));
        hash_byte(digest, static_cast<std::uint8_t>(item.stimulus));
    }
    return digest;
}

void hash_material(std::uint64_t& digest, const core::MaterialSettings& material) noexcept {
    hash_float(digest, material.blur_mix);
    hash_float(digest, material.refraction_px);
    hash_float(digest, material.dispersion_px);
    hash_float(digest, material.opacity);
    hash_float(digest, material.rim_strength);
    hash_float(digest, material.specular_strength);
    hash_float(digest, material.roughness);
    hash_float(digest, material.noise_strength);
    for (const float value : material.tint) {
        hash_float(digest, value);
    }
    hash_float(digest, material.response);
}

void hash_geometry(std::uint64_t& digest, const SurfaceGeometry& geometry) noexcept {
    hash_byte(digest, static_cast<std::uint8_t>(geometry.shape));
    hash_float(digest, geometry.center_x);
    hash_float(digest, geometry.center_y);
    hash_float(digest, geometry.width);
    hash_float(digest, geometry.height);
    hash_float(digest, geometry.corner_radius);
    hash_float(digest, geometry.inset);
    hash_u32(digest, geometry.group);
}

void hash_region(std::uint64_t& digest, const ConformanceRegion& region) noexcept {
    hash_u32(digest, region.x);
    hash_u32(digest, region.y);
    hash_u32(digest, region.width);
    hash_u32(digest, region.height);
}

void hash_interaction(
    std::uint64_t& digest,
    const ConformanceInteractionInput& interaction) noexcept {
    hash_bool(digest, interaction.hovered);
    hash_bool(digest, interaction.pressed);
    hash_float(digest, interaction.pressure);
    for (const float value : interaction.motion_px) {
        hash_float(digest, value);
    }
}

void hash_resolved_input(
    std::uint64_t& digest,
    const ResolvedRendererInput& input) noexcept {
    hash_material(digest, input.material);
    hash_geometry(digest, input.geometry);
    hash_u32(digest, input.target_width_px);
    hash_u32(digest, input.target_height_px);
    for (const float value : input.motion_px) {
        hash_float(digest, value);
    }
    hash_float(digest, input.time_seconds);
    hash_interaction(digest, input.interaction);
    hash_u32(digest, input.backdrop_variant);
}

[[nodiscard]] std::uint64_t contract_digest(const ConformanceExecutionPlan& plan) noexcept {
    std::uint64_t digest = 14695981039346656037ULL;
    hash_u32(digest, plan.schema_version);
    hash_byte(digest, static_cast<std::uint8_t>(plan.routing));
    hash_u64(digest, static_cast<std::uint64_t>(plan.cases.size()));
    for (const auto& item : plan.cases) {
        hash_string(digest, item.case_id);
        hash_string(digest, item.comparison_group_id);
        hash_string(digest, item.analysis_sequence_id);
        hash_u32(digest, item.sequence_index);
        hash_byte(digest, static_cast<std::uint8_t>(item.scenario.requirement));
        hash_byte(digest, static_cast<std::uint8_t>(item.scenario.pattern));
        hash_u32(digest, item.scenario.width);
        hash_u32(digest, item.scenario.height);
        hash_u32(digest, item.scenario.feature_spacing_px);
        hash_byte(digest, static_cast<std::uint8_t>(item.scenario.shape));
        hash_float(digest, item.scenario.requested_effect_amount);
        hash_byte(digest, static_cast<std::uint8_t>(item.routing));
        hash_byte(digest, static_cast<std::uint8_t>(item.routing_contract.second_sharp_source));
        hash_byte(digest, static_cast<std::uint8_t>(item.routing_contract.second_blur_source));
        hash_bool(digest, item.routing_contract.opaque_base_normalization);
        hash_bool(digest, item.routing_contract.c1_intermediate);
        hash_bool(digest, item.routing_contract.redraw_first_to_transparent_output);
        hash_byte(digest, static_cast<std::uint8_t>(item.phase));
        for (const auto& layer : item.layers) {
            hash_material(digest, layer.material);
            hash_geometry(digest, layer.geometry);
        }
        hash_u64(digest, static_cast<std::uint64_t>(item.measured_layer_index));
        hash_byte(digest, static_cast<std::uint8_t>(item.stimulus));
        hash_float(digest, item.stimulus_value);
        hash_u32(digest, item.backdrop_variant);
        hash_interaction(digest, item.interaction);
        hash_u32(digest, item.sampling.minimum_samples);
        hash_u32(digest, item.sampling.minimum_duration_ms);
        hash_bool(digest, item.sampling.vsync_cadence);
        hash_region(digest, item.measurement_roi);
        hash_u32(digest, item.marker_cell_size_px);
        hash_u32(digest, item.marker_extent_px);
        hash_u64(digest, static_cast<std::uint64_t>(item.marker_rects.size()));
        for (const auto& marker : item.marker_rects) {
            hash_region(digest, marker);
        }
        hash_byte(digest, static_cast<std::uint8_t>(item.expected_readback_format));
        hash_byte(digest, static_cast<std::uint8_t>(item.evidence.live_capture));
        hash_byte(digest, static_cast<std::uint8_t>(item.evidence.gpu_readback));
        hash_byte(digest, static_cast<std::uint8_t>(item.evidence.human_review));
        hash_byte(digest, static_cast<std::uint8_t>(item.evidence.actual_route_trace));
        hash_byte(digest, static_cast<std::uint8_t>(
            item.evidence.layer_material_geometry_provenance));
        hash_byte(digest, static_cast<std::uint8_t>(
            item.evidence.provider_freshness_nonce_provenance));
        hash_byte(digest, static_cast<std::uint8_t>(
            item.evidence.format_color_space_attestation));
        hash_byte(digest, static_cast<std::uint8_t>(
            item.evidence.graph_shader_source_revision));
        hash_u64(digest, static_cast<std::uint64_t>(item.evidence.required_readbacks.size()));
        for (const auto role : item.evidence.required_readbacks) {
            hash_byte(digest, static_cast<std::uint8_t>(role));
        }
    }
    hash_u64(digest, static_cast<std::uint64_t>(plan.dynamic_frame_schedule.size()));
    for (const auto& frame : plan.dynamic_frame_schedule) {
        hash_string(digest, frame.case_id);
        hash_string(digest, frame.comparison_group_id);
        hash_string(digest, frame.analysis_sequence_id);
        hash_byte(digest, static_cast<std::uint8_t>(frame.routing));
        hash_byte(digest, static_cast<std::uint8_t>(frame.phase));
        hash_byte(digest, static_cast<std::uint8_t>(frame.stimulus));
        hash_u32(digest, frame.frame_ordinal);
        hash_u32(digest, frame.phase_frame_ordinal);
        hash_u64(digest, frame.minimum_elapsed_us);
        hash_resolved_input(digest, frame.renderer_input);
        hash_u64(digest, frame.renderer_input_digest);
    }
    return digest;
}

[[nodiscard]] std::uint64_t expected_inventory_digest(
    ConformanceRouting routing) noexcept {
    return routing == ConformanceRouting::physical_stack
        ? physical_conformance_inventory_digest
        : shared_conformance_inventory_digest;
}

[[nodiscard]] std::uint64_t expected_contract_digest(
    ConformanceRouting routing) noexcept {
    return routing == ConformanceRouting::physical_stack
        ? physical_conformance_contract_digest
        : shared_conformance_contract_digest;
}

[[nodiscard]] bool same_case_contract(
    const ConformanceExecutionCase& first,
    const ConformanceExecutionCase& second) noexcept {
    if (first.case_id != second.case_id ||
        first.comparison_group_id != second.comparison_group_id ||
        first.analysis_sequence_id != second.analysis_sequence_id ||
        first.sequence_index != second.sequence_index || first.routing != second.routing ||
        !same_routing_contract(first.routing_contract, second.routing_contract) ||
        first.phase != second.phase || first.measured_layer_index != second.measured_layer_index ||
        first.stimulus != second.stimulus || first.stimulus_value != second.stimulus_value ||
        first.backdrop_variant != second.backdrop_variant ||
        !same_interaction(first.interaction, second.interaction) ||
        !same_sampling(first.sampling, second.sampling) ||
        !same_region(first.measurement_roi, second.measurement_roi) ||
        first.marker_cell_size_px != second.marker_cell_size_px ||
        first.marker_extent_px != second.marker_extent_px ||
        first.marker_rects != second.marker_rects ||
        first.expected_readback_format != second.expected_readback_format) {
        return false;
    }
    if (first.scenario.requirement != second.scenario.requirement ||
        first.scenario.pattern != second.scenario.pattern ||
        first.scenario.width != second.scenario.width ||
        first.scenario.height != second.scenario.height ||
        first.scenario.feature_spacing_px != second.scenario.feature_spacing_px ||
        first.scenario.shape != second.scenario.shape ||
        first.scenario.requested_effect_amount != second.scenario.requested_effect_amount) {
        return false;
    }
    for (std::size_t layer = 0U; layer < first.layers.size(); ++layer) {
        if (!same_layer(first.layers[layer], second.layers[layer])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool same_dynamic_frame_contract(
    const DynamicFrameContract& first,
    const DynamicFrameContract& second) noexcept {
    return first.case_id == second.case_id &&
        first.comparison_group_id == second.comparison_group_id &&
        first.analysis_sequence_id == second.analysis_sequence_id &&
        first.routing == second.routing && first.phase == second.phase &&
        first.stimulus == second.stimulus &&
        first.frame_ordinal == second.frame_ordinal &&
        first.phase_frame_ordinal == second.phase_frame_ordinal &&
        first.minimum_elapsed_us == second.minimum_elapsed_us &&
        same_resolved_renderer_input(first.renderer_input, second.renderer_input) &&
        first.renderer_input_digest == second.renderer_input_digest;
}

[[nodiscard]] ConformancePlanValidation invalid_plan(std::string reason) {
    return {ConformancePlanEligibility::not_run, std::move(reason)};
}

}  // namespace

std::uint64_t digest_calibration_readback(
    const CalibrationReadback& readback) noexcept {
    std::uint64_t digest = 14695981039346656037ULL;
    hash_byte(digest, static_cast<std::uint8_t>(readback.format));
    hash_u32(digest, readback.pixels.width());
    hash_u32(digest, readback.pixels.height());
    hash_u64(digest, static_cast<std::uint64_t>(readback.pixels.pixels().size()));
    for (const Rgba& pixel : readback.pixels.pixels()) {
        hash_float(digest, pixel.r);
        hash_float(digest, pixel.g);
        hash_float(digest, pixel.b);
        hash_float(digest, pixel.a);
    }
    return digest;
}

std::uint64_t digest_resolved_renderer_input(
    const ResolvedRendererInput& input) noexcept {
    std::uint64_t digest = 14695981039346656037ULL;
    hash_resolved_input(digest, input);
    return digest;
}

ConformanceExecutionPlan make_conformance_execution_plan(ConformanceRouting routing) {
    ConformanceExecutionPlan plan{};
    plan.routing = routing;
    if (routing_name(routing) == nullptr) {
        return plan;
    }
    plan.cases.reserve(conformance_case_count);
    std::uint32_t sequence{};
    add_r2_cases(plan, sequence);
    add_r3_cases(plan, sequence);
    add_r4_cases(plan, sequence);
    add_r5_cases(plan, sequence);
    add_r5_dynamic_frame_schedule(plan);
    plan.inventory_digest = inventory_digest(plan);
    plan.contract_digest = contract_digest(plan);
    return plan;
}

ConformancePlanValidation validate_conformance_execution_plan(
    const ConformanceExecutionPlan& plan) {
    if (routing_name(plan.routing) == nullptr) {
        return invalid_plan("unsupported routing; plan is NOT RUN");
    }
    if (plan.schema_version != conformance_plan_schema_version) {
        return invalid_plan("unsupported conformance schema version; plan is NOT RUN");
    }
    if (plan.cases.size() != expected_inventory.size()) {
        return invalid_plan("missing or excess conformance cases; plan is NOT RUN");
    }
    const std::uint64_t recomputed_inventory_digest = inventory_digest(plan);
    const std::uint64_t recomputed_contract_digest = contract_digest(plan);

    std::array<std::size_t, 4U> requirement_counts{};
    std::array<std::size_t, 3U> r4_shape_counts{};
    std::array<std::size_t, 5U> r5_stimulus_counts{};
    const std::string prefix = std::string{routing_name(plan.routing)} + "/";
    const std::string r5_sequence = prefix + "lg-r5-dynamic-sequence";
    const ConformanceRoutingContract required_routing = routing_contract(plan.routing);
    const ConformanceExecutionPlan canonical = make_conformance_execution_plan(plan.routing);
    if (plan.dynamic_frame_schedule.size() != conformance_dynamic_frame_count ||
        canonical.dynamic_frame_schedule.size() != conformance_dynamic_frame_count) {
        return invalid_plan("deterministic 75-frame R5 schedule is incomplete; plan is NOT RUN");
    }
    for (std::size_t index = 0; index < plan.cases.size(); ++index) {
        const auto& item = plan.cases[index];
        const auto& inventory = expected_inventory[index];
        const std::string expected_case_id = prefix + std::string{inventory.case_suffix};
        const std::string expected_group_id = prefix + std::string{inventory.group_suffix};
        if (std::ranges::any_of(
                plan.cases | std::views::take(index),
                [&](const auto& prior) { return prior.case_id == item.case_id; })) {
            return invalid_plan("duplicate conformance case ID; plan is NOT RUN");
        }
        if (item.case_id != expected_case_id ||
            item.comparison_group_id != expected_group_id) {
            return invalid_plan("missing, unexpected, or reordered stable case/group ID; plan is NOT RUN");
        }
        if (item.routing != plan.routing) {
            return invalid_plan("case routing does not match plan routing; plan is NOT RUN");
        }
        if (!same_routing_contract(item.routing_contract, required_routing)) {
            return invalid_plan("platform-independent two-layer routing contract mismatch; plan is NOT RUN");
        }
        if (!std::isfinite(item.scenario.requested_effect_amount) ||
            !std::isfinite(item.stimulus_value) || !std::isfinite(item.interaction.pressure) ||
            !std::ranges::all_of(item.interaction.motion_px,
                [](float value) { return std::isfinite(value); }) ||
            item.measured_layer_index >= item.layers.size() ||
            !std::ranges::all_of(item.layers, [](const auto& layer) {
                return finite_material(layer.material) && finite_geometry(layer.geometry);
            })) {
            return invalid_plan("non-finite plan value; plan is NOT RUN");
        }
        if (item.interaction.pressure < 0.0F || item.interaction.pressure > 1.0F ||
            (item.interaction.pressed && item.interaction.pressure <= 0.0F) ||
            (!item.interaction.pressed && item.interaction.pressure != 0.0F) ||
            item.sampling.minimum_samples == 0U) {
            return invalid_plan("interaction or sampling renderer input is invalid; plan is NOT RUN");
        }
        if (!region_inside(item.measurement_roi, item.scenario.width, item.scenario.height) ||
            !roi_contains_surface_boundary(
                item.measurement_roi,
                item.layers[item.measured_layer_index].geometry,
                item.scenario.width,
                item.scenario.height)) {
            return invalid_plan(
                "measurement ROI does not contain the analytic surface boundary for " +
                item.case_id + "; plan is NOT RUN");
        }
        if (!valid_marker_contract(item)) {
            return invalid_plan("five-marker capacity/bounds/separation/ROI contract failed; plan is NOT RUN");
        }
        if (!complete_evidence_contract(item.evidence, item.routing)) {
            return invalid_plan("route/provenance/readback/revision evidence contract is incomplete; plan is NOT RUN");
        }
        if (!valid_format(item.expected_readback_format)) {
            return invalid_plan("readback format/color-space attestation is unknown; plan is NOT RUN");
        }
        if (item.sequence_index != index || item.phase != inventory.phase ||
            item.scenario.requirement != inventory.requirement ||
            item.scenario.pattern != inventory.pattern ||
            item.scenario.shape != inventory.shape || item.stimulus != inventory.stimulus) {
            return invalid_plan("independent inventory role/cardinality mismatch; plan is NOT RUN");
        }
        ++requirement_counts[static_cast<std::size_t>(inventory.requirement)];
        if (inventory.requirement == CalibrationRequirement::lg_r4_optical_edge) {
            ++r4_shape_counts[static_cast<std::size_t>(inventory.shape)];
        }
        if (inventory.requirement == CalibrationRequirement::lg_r5_dynamic_response) {
            const int label = stimulus_index(inventory.stimulus);
            if (label < 0 || item.analysis_sequence_id != r5_sequence) {
                return invalid_plan("R5 unified analysis sequence is incomplete; plan is NOT RUN");
            }
            ++r5_stimulus_counts[static_cast<std::size_t>(label)];
        } else if (!item.analysis_sequence_id.empty()) {
            return invalid_plan("non-R5 case entered the dynamic analysis sequence; plan is NOT RUN");
        }
        if (!same_layer(item.layers[0U],
                ConformanceLayerState{fixed_first_layer_material(), fixed_first_layer_geometry()}) ||
            item.layers[0U].geometry.group == item.layers[1U].geometry.group ||
            material_difference_mask(item.layers[0U].material, isolated_material()) == 0U) {
            return invalid_plan("first-layer routing probe is missing or polluted; plan is NOT RUN");
        }
        std::uint32_t allowed_second_material_delta{};
        if (inventory.requirement == CalibrationRequirement::lg_r2_blur &&
            inventory.phase == ConformancePhase::effect) {
            allowed_second_material_delta = material_blur;
        } else if (inventory.requirement == CalibrationRequirement::lg_r3_refraction &&
            inventory.phase != ConformancePhase::control) {
            allowed_second_material_delta = material_refraction;
        } else if (inventory.requirement == CalibrationRequirement::lg_r4_optical_edge &&
            inventory.phase == ConformancePhase::effect) {
            allowed_second_material_delta = inventory.group_suffix.ends_with("-rim")
                ? material_rim
                : material_specular;
        }
        if (!isolated_second_material(
                item.layers[item.measured_layer_index].material,
                allowed_second_material_delta)) {
            return invalid_plan("measured-layer material contains an unrelated effect; plan is NOT RUN");
        }
    }

    if (requirement_counts != std::array<std::size_t, 4U>{4U, 3U, 12U, 15U} ||
        r4_shape_counts != std::array<std::size_t, 3U>{4U, 4U, 4U} ||
        r5_stimulus_counts != std::array<std::size_t, 5U>{3U, 3U, 3U, 3U, 3U}) {
        return invalid_plan("independent requirement/shape/stimulus cardinality mismatch; plan is NOT RUN");
    }

    for (const std::size_t control_index : std::array<std::size_t, 2U>{0U, 2U}) {
        const auto& control = plan.cases[control_index];
        const auto& effect = plan.cases[control_index + 1U];
        if (!fixed_non_material_pair_inputs(control, effect) ||
            material_difference_mask(
                control.layers[1U].material,
                effect.layers[1U].material) != material_blur ||
            control.layers[1U].material.blur_mix != 0.0F ||
            effect.layers[1U].material.blur_mix != 1.0F ||
            control.scenario.requested_effect_amount != 0.0F ||
            effect.scenario.requested_effect_amount != 1.0F) {
            return invalid_plan("R2 blur-only isolation failed; plan is NOT RUN");
        }
    }
    const auto& r3_zero = plan.cases[4U];
    for (const auto [index, amount] :
        std::array{std::pair{5U, 2.0F}, std::pair{6U, 6.0F}}) {
        const auto& effect = plan.cases[index];
        if (!fixed_non_material_pair_inputs(r3_zero, effect) ||
            material_difference_mask(
                r3_zero.layers[1U].material,
                effect.layers[1U].material) != material_refraction ||
            effect.layers[1U].material.refraction_px != amount ||
            effect.scenario.requested_effect_amount != amount) {
            return invalid_plan("R3 refraction-only isolation failed; plan is NOT RUN");
        }
    }
    for (std::size_t control_index = 7U; control_index < 19U; control_index += 2U) {
        const auto& control = plan.cases[control_index];
        const auto& effect = plan.cases[control_index + 1U];
        const bool rim_pair = ((control_index - 7U) % 4U) == 0U;
        const std::uint32_t expected_mask = rim_pair ? material_rim : material_specular;
        const float expected_amount = rim_pair ? 0.35F : 0.20F;
        if (!fixed_non_material_pair_inputs(control, effect) ||
            material_difference_mask(
                control.layers[1U].material,
                effect.layers[1U].material) != expected_mask ||
            !isolated_second_material(effect.layers[1U].material, expected_mask) ||
            effect.scenario.requested_effect_amount != expected_amount ||
            (rim_pair
                ? effect.layers[1U].material.rim_strength != expected_amount
                : effect.layers[1U].material.specular_strength != expected_amount)) {
            return invalid_plan("R4 rim/specular single-variable isolation failed; plan is NOT RUN");
        }
    }

    for (std::size_t group = 0U; group < 5U; ++group) {
        const std::size_t base_index = 19U + group * 3U;
        const auto& baseline = plan.cases[base_index];
        const auto& stimulus = plan.cases[base_index + 1U];
        const auto& settle = plan.cases[base_index + 2U];
        if (baseline.phase != ConformancePhase::baseline ||
            stimulus.phase != ConformancePhase::stimulus ||
            settle.phase != ConformancePhase::settle ||
            baseline.comparison_group_id != stimulus.comparison_group_id ||
            baseline.comparison_group_id != settle.comparison_group_id ||
            baseline.analysis_sequence_id != stimulus.analysis_sequence_id ||
            baseline.analysis_sequence_id != settle.analysis_sequence_id ||
            baseline.sampling.minimum_samples < 3U ||
            baseline.sampling.minimum_duration_ms < 32U ||
            stimulus.sampling.minimum_samples < 6U ||
            stimulus.sampling.minimum_duration_ms < 80U ||
            settle.sampling.minimum_samples < 6U ||
            settle.sampling.minimum_duration_ms < 80U ||
            !baseline.sampling.vsync_cadence || !stimulus.sampling.vsync_cadence ||
            !settle.sampling.vsync_cadence) {
            return invalid_plan("R5 baseline/stimulus/settle sampling contract failed; plan is NOT RUN");
        }
    }

    const auto& background_baseline = plan.cases[19U];
    const auto& background_stimulus = plan.cases[20U];
    const auto& background_settle = plan.cases[21U];
    if (background_baseline.backdrop_variant != 0U ||
        background_stimulus.backdrop_variant != 1U ||
        background_settle.backdrop_variant != 1U ||
        background_baseline.stimulus_value != 0.0F ||
        background_stimulus.stimulus_value != 1.0F ||
        background_settle.stimulus_value != 1.0F) {
        return invalid_plan("R5 background renderer input mapping failed; plan is NOT RUN");
    }
    const auto& move_baseline = plan.cases[22U];
    const auto& move_stimulus = plan.cases[23U];
    const auto& move_settle = plan.cases[24U];
    if (move_baseline.layers[1U].geometry.center_x != 0.5F ||
        move_stimulus.layers[1U].geometry.center_x != 0.54F ||
        move_settle.layers[1U].geometry.center_x != 0.54F ||
        move_baseline.interaction.motion_px != std::array<float, 2>{0.0F, 0.0F} ||
        move_stimulus.interaction.motion_px != std::array<float, 2>{8.0F, 0.0F} ||
        move_settle.interaction.motion_px != std::array<float, 2>{0.0F, 0.0F} ||
        move_baseline.stimulus_value != 0.0F || move_stimulus.stimulus_value != 1.0F ||
        move_settle.stimulus_value != 1.0F) {
        return invalid_plan("R5 move geometry/motion renderer input mapping failed; plan is NOT RUN");
    }
    const auto& resize_baseline = plan.cases[25U];
    const auto& resize_stimulus = plan.cases[26U];
    const auto& resize_settle = plan.cases[27U];
    if (resize_baseline.scenario.width != calibration_width ||
        resize_baseline.scenario.height != calibration_height ||
        resize_stimulus.scenario.width != resized_width ||
        resize_stimulus.scenario.height != resized_height ||
        resize_settle.scenario.width != resized_width ||
        resize_settle.scenario.height != resized_height ||
        resize_baseline.stimulus_value != 0.0F ||
        resize_stimulus.stimulus_value != 1.0F ||
        resize_settle.stimulus_value != 1.0F) {
        return invalid_plan("R5 resize geometry/marker renderer input mapping failed; plan is NOT RUN");
    }
    const auto& hover_baseline = plan.cases[28U];
    const auto& hover_stimulus = plan.cases[29U];
    const auto& hover_settle = plan.cases[30U];
    if (hover_baseline.interaction.hovered || !hover_stimulus.interaction.hovered ||
        !hover_settle.interaction.hovered || hover_stimulus.interaction.pressed ||
        hover_settle.interaction.pressed || hover_baseline.stimulus_value != 0.0F ||
        hover_stimulus.stimulus_value != 1.0F || hover_settle.stimulus_value != 1.0F) {
        return invalid_plan("R5 hover renderer input mapping failed; plan is NOT RUN");
    }
    const auto& press_baseline = plan.cases[31U];
    const auto& press_stimulus = plan.cases[32U];
    const auto& press_settle = plan.cases[33U];
    if (!press_baseline.interaction.hovered || press_baseline.interaction.pressed ||
        !press_stimulus.interaction.hovered || !press_stimulus.interaction.pressed ||
        press_stimulus.interaction.pressure != 1.0F ||
        !press_settle.interaction.hovered || press_settle.interaction.pressed ||
        press_settle.interaction.pressure != 0.0F ||
        press_baseline.stimulus_value != 0.0F || press_stimulus.stimulus_value != 1.0F ||
        press_settle.stimulus_value != 0.0F) {
        return invalid_plan("R5 press/pressure renderer input mapping failed; plan is NOT RUN");
    }

    if (plan.inventory_digest != recomputed_inventory_digest ||
        recomputed_inventory_digest != expected_inventory_digest(plan.routing) ||
        plan.contract_digest != recomputed_contract_digest ||
        recomputed_contract_digest != expected_contract_digest(plan.routing)) {
        return invalid_plan("conformance inventory or contract digest mismatch; plan is NOT RUN");
    }
    for (std::size_t index = 0U; index < plan.cases.size(); ++index) {
        if (!same_case_contract(plan.cases[index], canonical.cases[index])) {
            return invalid_plan("non-canonical execution input or evidence contract; plan is NOT RUN");
        }
    }
    for (std::size_t index = 0U; index < plan.dynamic_frame_schedule.size(); ++index) {
        const auto& frame = plan.dynamic_frame_schedule[index];
        if (frame.renderer_input_digest == 0U ||
            frame.renderer_input_digest != digest_resolved_renderer_input(frame.renderer_input) ||
            !same_dynamic_frame_contract(
                frame, canonical.dynamic_frame_schedule[index])) {
            return invalid_plan(
                "non-canonical deterministic 75-frame R5 schedule; plan is NOT RUN");
        }
    }
    return {
        ConformancePlanEligibility::valid,
        "structurally valid and eligible to execute; route/readback evidence is still absent and no metric threshold or LG PASS evaluated",
    };
}

}  // namespace liquid_glass::renderer
