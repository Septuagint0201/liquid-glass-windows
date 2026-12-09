#include "liquid_glass/renderer/conformance.hpp"
#include "liquid_glass/renderer/compositor.hpp"
#include "liquid_glass/renderer/dual_kawase.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using liquid_glass::renderer::CalibrationFormat;
using liquid_glass::renderer::CalibrationReadback;
using liquid_glass::renderer::CalibrationRequirement;
using liquid_glass::renderer::CalibrationScenario;
using liquid_glass::renderer::ConformanceExecutionPlan;
using liquid_glass::renderer::DynamicFrameSample;
using liquid_glass::renderer::DynamicStimulus;
using liquid_glass::renderer::Image;
using liquid_glass::renderer::MetricResult;
using liquid_glass::renderer::SurfaceField;
using liquid_glass::renderer::SurfaceGeometry;
using liquid_glass::renderer::SurfaceShape;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

[[nodiscard]] double metric(const MetricResult& result, std::string_view name) {
    for (const auto& measurement : result.measurements) {
        if (measurement.name == name) {
            return measurement.value;
        }
    }
    std::cerr << "FAIL: missing measurement " << name << '\n';
    std::exit(EXIT_FAILURE);
}

[[nodiscard]] CalibrationReadback readback(
    Image pixels,
    CalibrationFormat format = CalibrationFormat::linear_rgba_float) {
    return {std::move(pixels), format};
}

[[nodiscard]] Image blur(const Image& sharp) {
    liquid_glass::renderer::DualKawaseGraph graph;
    require(graph.rebuild(sharp.width(), sharp.height(), {.levels = 3U}),
        "calibration blur graph must rebuild");
    require(graph.execute(sharp), "calibration blur graph must execute");
    return graph.blurred();
}

[[nodiscard]] Image isolated_refraction(
    const CalibrationScenario& scenario,
    const Image& grid,
    float refraction_px) {
    using namespace liquid_glass::renderer;
    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::capsule;
    geometry.width = 0.82F;
    geometry.height = 0.72F;
    SurfaceField field(scenario.width, scenario.height);
    field.rasterize(geometry);

    liquid_glass::core::MaterialSettings material{};
    material.blur_mix = 0.0F;
    material.refraction_px = refraction_px;
    material.dispersion_px = 0.0F;
    material.opacity = 1.0F;
    material.rim_strength = 0.0F;
    material.specular_strength = 0.0F;
    material.noise_strength = 0.0F;
    material.tint = {1.0F, 1.0F, 1.0F, 1.0F};
    return composite_reference(
        grid,
        grid,
        field,
        material,
        {},
        LayerMode::physical_stack,
        0.0F);
}

[[nodiscard]] MetricResult optical_edge_result(
    CalibrationScenario scenario,
    SurfaceShape shape) {
    using namespace liquid_glass::renderer;
    scenario.shape = shape;
    const Image neutral = make_calibration_pattern(scenario);

    SurfaceGeometry geometry{};
    geometry.shape = shape;
    geometry.width = 0.72F;
    geometry.height = 0.62F;
    geometry.corner_radius = 0.14F;
    SurfaceField render_field(scenario.width, scenario.height);
    render_field.rasterize(geometry);

    liquid_glass::core::MaterialSettings control_material{};
    control_material.blur_mix = 0.0F;
    control_material.refraction_px = 0.0F;
    control_material.dispersion_px = 0.0F;
    control_material.opacity = 1.0F;
    control_material.rim_strength = 0.0F;
    control_material.specular_strength = 0.0F;
    control_material.noise_strength = 0.0F;
    control_material.tint = {1.0F, 1.0F, 1.0F, 1.0F};
    auto edge_material = control_material;
    edge_material.rim_strength = scenario.requested_effect_amount;

    const Image control = composite_reference(
        neutral,
        neutral,
        render_field,
        control_material,
        {},
        LayerMode::physical_stack,
        0.0F);
    const Image output = composite_reference(
        neutral,
        neutral,
        render_field,
        edge_material,
        {},
        LayerMode::physical_stack,
        0.0F);

    SurfaceField analysis_field(scenario.width / 2U, scenario.height / 2U);
    analysis_field.rasterize(geometry);
    return measure_optical_edge(
        scenario,
        analysis_field,
        readback(control),
        readback(output));
}

[[nodiscard]] Image solid(std::uint32_t width, std::uint32_t height, float value) {
    return Image(width, height, {value, value * 0.8F, value * 0.6F, 1.0F});
}

[[nodiscard]] std::vector<DynamicFrameSample> scheduled_frames(
    const ConformanceExecutionPlan& plan) {
    using namespace liquid_glass::renderer;

    constexpr std::uint64_t qpc_frequency = 1000000ULL;
    constexpr std::uint64_t qpc_origin = 1000000ULL;
    std::vector<DynamicFrameSample> frames;
    frames.reserve(plan.dynamic_frame_schedule.size());
    for (const auto& contract : plan.dynamic_frame_schedule) {
        DynamicFrameSample result{};
        result.case_id = contract.case_id;
        result.comparison_group_id = contract.comparison_group_id;
        result.analysis_sequence_id = contract.analysis_sequence_id;
        result.routing = contract.routing;
        result.phase = contract.phase;
        result.stimulus = contract.stimulus;
        result.frame_ordinal = contract.frame_ordinal;
        result.phase_frame_ordinal = contract.phase_frame_ordinal;
        result.qpc_ticks = qpc_origin + contract.minimum_elapsed_us * qpc_frequency / 1000000ULL;
        result.elapsed_us = contract.minimum_elapsed_us;
        result.content_sequence = static_cast<std::uint64_t>(contract.frame_ordinal) + 1ULL;
        result.provider_nonce = contract.frame_ordinal + 1U;
        result.renderer_input = contract.renderer_input;
        result.renderer_input_digest = contract.renderer_input_digest;
        result.marker_schema_version = liquid_glass::validation::marker_protocol::schema_version;
        result.graph_revision = "synthetic-test-graph";
        result.shader_revision = "synthetic-test-shader";
        result.source_revision = "synthetic-test-source";
        result.output = readback(
            solid(
                contract.renderer_input.target_width_px,
                contract.renderer_input.target_height_px,
                0.01F * static_cast<float>(contract.frame_ordinal + 1U)),
            CalibrationFormat::srgb_rgba_float);
        frames.push_back(std::move(result));
    }
    for (auto& frame : frames) {
        frame.output_digest = digest_calibration_readback(frame.output);
    }
    return frames;
}

void test_lg_r2_blur_measurements() {
    using namespace liquid_glass::renderer;
    CalibrationScenario edge{};
    edge.requirement = CalibrationRequirement::lg_r2_blur;
    edge.pattern = CalibrationPattern::vertical_edge;
    edge.width = 64U;
    edge.height = 20U;
    edge.requested_effect_amount = 3.0F;
    const Image sharp_edge = make_calibration_pattern(edge);
    const MetricResult zero = measure_blur(
        edge,
        readback(sharp_edge),
        readback(sharp_edge));
    const MetricResult blurred = measure_blur(
        edge,
        readback(sharp_edge),
        readback(blur(sharp_edge)));
    require(zero.is_eligible() && blurred.is_eligible(),
        "edge blur measurements must be structurally eligible");
    require(metric(zero, "linear_rgb_rms_difference") == 0.0,
        "zero blur must have zero RGB difference");
    require(metric(blurred, "linear_rgb_rms_difference") > 0.0,
        "non-zero blur must change the edge image");
    require(metric(blurred, "output_transition_width_10_90_px") >
            metric(zero, "output_transition_width_10_90_px"),
        "non-zero blur must widen the 10-90 transition");
    require(metric(blurred, "output_transition_spread_px") >
            metric(zero, "output_transition_spread_px"),
        "non-zero blur must widen the gradient second moment");
    require(blurred.reason.find("no acceptance threshold") != std::string::npos,
        "eligible metrics must not claim conformance PASS");

    CalibrationScenario impulse = edge;
    impulse.pattern = CalibrationPattern::centered_impulse;
    impulse.width = 65U;
    impulse.height = 65U;
    const Image sharp_impulse = make_calibration_pattern(impulse);
    const MetricResult impulse_zero = measure_blur(
        impulse,
        readback(sharp_impulse),
        readback(sharp_impulse));
    const MetricResult impulse_blur = measure_blur(
        impulse,
        readback(sharp_impulse),
        readback(blur(sharp_impulse)));
    require(impulse_zero.is_eligible() && impulse_blur.is_eligible(),
        "impulse blur measurements must be structurally eligible");
    require(metric(impulse_zero, "output_impulse_spread_px") == 0.0,
        "unblurred centered impulse must have zero radial spread");
    require(metric(impulse_blur, "output_impulse_spread_px") > 0.0,
        "blurred impulse must have non-zero radial spread");

    Image half_edge = sharp_edge;
    for (std::uint32_t y = 0; y < half_edge.height(); ++y) {
        for (std::uint32_t x = half_edge.width() / 2U; x < half_edge.width(); ++x) {
            half_edge.at(x, y) = {0.5F, 0.5F, 0.5F, 1.0F};
        }
    }
    const MetricResult linear_encoded = measure_blur(
        edge,
        readback(sharp_edge),
        readback(half_edge));
    const MetricResult srgb_encoded = measure_blur(
        edge,
        readback(sharp_edge, CalibrationFormat::srgb_rgba_float),
        readback(half_edge, CalibrationFormat::srgb_rgba_float));
    require(linear_encoded.is_eligible() && srgb_encoded.is_eligible() &&
            metric(srgb_encoded, "linear_rgb_rms_difference") >
                metric(linear_encoded, "linear_rgb_rms_difference"),
        "declared sRGB readbacks must be linearized before RGB measurement");
}

void test_lg_r3_refraction_measurements() {
    using namespace liquid_glass::renderer;
    CalibrationScenario scenario{};
    scenario.requirement = CalibrationRequirement::lg_r3_refraction;
    scenario.pattern = CalibrationPattern::rule_grid;
    scenario.width = 96U;
    scenario.height = 64U;
    scenario.feature_spacing_px = 16U;
    const Image grid = make_calibration_pattern(scenario);
    const Image control = isolated_refraction(scenario, grid, 0.0F);

    CalibrationScenario zero_scenario = scenario;
    zero_scenario.requested_effect_amount = 0.0F;
    const MetricResult zero = measure_refraction(
        zero_scenario,
        readback(control),
        readback(control));
    CalibrationScenario low_scenario = scenario;
    low_scenario.requested_effect_amount = 1.0F;
    const MetricResult low = measure_refraction(
        low_scenario,
        readback(control),
        readback(isolated_refraction(scenario, grid, 1.0F)));
    CalibrationScenario high_scenario = scenario;
    high_scenario.requested_effect_amount = 3.0F;
    const MetricResult high = measure_refraction(
        high_scenario,
        readback(control),
        readback(isolated_refraction(scenario, grid, 3.0F)));
    require(zero.is_eligible() && low.is_eligible() && high.is_eligible(),
        "isolated grid refraction measurements must be eligible");
    require(metric(zero, "gradient_normalized_displacement_px") == 0.0,
        "zero refraction must have zero displacement proxy");
    require(metric(low, "gradient_normalized_displacement_px") > 0.0,
        "low refraction must have a non-zero displacement proxy");
    require(metric(high, "gradient_normalized_displacement_px") >
            metric(low, "gradient_normalized_displacement_px"),
        "higher isolated refraction must increase the displacement proxy");
    require(metric(high, "linear_rgb_rms_difference") >
            metric(low, "linear_rgb_rms_difference"),
        "higher isolated refraction must increase the grid RGB difference");
}

void test_lg_r4_optical_edge_measurements() {
    using namespace liquid_glass::renderer;
    CalibrationScenario scenario{};
    scenario.requirement = CalibrationRequirement::lg_r4_optical_edge;
    scenario.pattern = CalibrationPattern::neutral;
    scenario.width = 160U;
    scenario.height = 96U;
    scenario.requested_effect_amount = 0.35F;

    const MetricResult circle = optical_edge_result(scenario, SurfaceShape::circle);
    const MetricResult capsule = optical_edge_result(scenario, SurfaceShape::capsule);
    const MetricResult rounded = optical_edge_result(scenario, SurfaceShape::rounded_rectangle);
    require(circle.is_eligible() && capsule.is_eligible() && rounded.is_eligible(),
        "all three analytic shapes must produce eligible optical-edge measurements");
    require(metric(circle, "edge_weighted_luminance_delta_rms") > 0.0 &&
            metric(capsule, "edge_weighted_luminance_delta_rms") > 0.0 &&
            metric(rounded, "edge_weighted_luminance_delta_rms") > 0.0,
        "rim isolation must produce measurable edge-band response");
    const double circle_coverage = metric(circle, "coverage_weight_sum_px");
    const double capsule_coverage = metric(capsule, "coverage_weight_sum_px");
    const double rounded_coverage = metric(rounded, "coverage_weight_sum_px");
    require(circle_coverage != capsule_coverage && capsule_coverage != rounded_coverage &&
            circle_coverage != rounded_coverage,
        "circle, capsule, and rounded rectangle must have distinct raw shape coverage");
    require(metric(circle, "edge_weighted_normal_x_second_moment") !=
            metric(capsule, "edge_weighted_normal_x_second_moment"),
        "shape normal moments must distinguish circle from capsule");
}

void test_lg_r4_quantized_field_aspect() {
    using namespace liquid_glass::renderer;
    CalibrationScenario scenario{};
    scenario.requirement = CalibrationRequirement::lg_r4_optical_edge;
    scenario.pattern = CalibrationPattern::neutral;
    scenario.width = 1000U;
    scenario.height = 777U;

    SurfaceGeometry geometry{};
    geometry.shape = SurfaceShape::rounded_rectangle;
    geometry.corner_radius = 0.12F;
    SurfaceField rounded_field(512U, 398U);
    rounded_field.rasterize(geometry);
    const CalibrationReadback control = readback(solid(1000U, 777U, 0.2F));
    const CalibrationReadback output = readback(solid(1000U, 777U, 0.3F));
    const MetricResult rounded = measure_optical_edge(
        scenario,
        rounded_field,
        control,
        output);
    require(rounded.is_eligible(),
        "half-field-pixel resize quantization must preserve LG-R4 eligibility");

    SurfaceField mismatch(512U, 300U);
    mismatch.rasterize(geometry);
    require(!measure_optical_edge(scenario, mismatch, control, output).is_eligible(),
        "a genuine Surface Field aspect mismatch must be NOT RUN");
    SurfaceField degenerate(1U, 1U);
    degenerate.rasterize(geometry);
    require(!measure_optical_edge(scenario, degenerate, control, output).is_eligible(),
        "an extremely low-resolution Surface Field must be NOT RUN");
}

void test_lg_r5_dynamic_measurements() {
    using namespace liquid_glass::renderer;
    require(
        elapsed_us_from_qpc(0U, std::numeric_limits<std::uint64_t>::max(), 1U) ==
            std::numeric_limits<std::uint64_t>::max(),
        "QPC elapsed conversion must saturate instead of overflowing");
    require(elapsed_us_from_qpc(10U, 9U, 1U) == 0U &&
            elapsed_us_from_qpc(0U, 1U, 0U) == 0U,
        "invalid QPC intervals must fail closed");
    const auto plan = make_conformance_execution_plan(ConformanceRouting::physical_stack);
    const auto frames = scheduled_frames(plan);
    const MetricResult result = measure_dynamic_response(plan, 1000000U, frames);
    require(result.is_eligible() && metric(result, "frame_count") == 75.0,
        "LG-R5 deterministic schedule must produce an eligible 75-frame raw analysis");
    require(metric(result, "output_linear_rgb_rms_delta_mean") > 0.0,
        "LG-R5 synthetic output must contain a measurable dynamic response");
}

void test_invalid_inputs_are_not_run() {
    using namespace liquid_glass::renderer;
    CalibrationScenario blur_scenario{};
    blur_scenario.requirement = CalibrationRequirement::lg_r2_blur;
    blur_scenario.pattern = CalibrationPattern::vertical_edge;
    blur_scenario.width = 32U;
    blur_scenario.height = 16U;
    const Image sharp = make_calibration_pattern(blur_scenario);

    const MetricResult size_mismatch = measure_blur(
        blur_scenario,
        readback(sharp),
        readback(Image(31U, 16U, {1.0F, 1.0F, 1.0F, 1.0F})));
    require(!size_mismatch.is_eligible() &&
            size_mismatch.reason.find("dimensions") != std::string::npos,
        "dimension mismatch must return an explicit NOT RUN reason");
    const MetricResult format_mismatch = measure_blur(
        blur_scenario,
        readback(sharp),
        readback(sharp, CalibrationFormat::srgb_rgba_float));
    require(!format_mismatch.is_eligible() &&
            format_mismatch.reason.find("format mismatch") != std::string::npos,
        "format mismatch must return an explicit NOT RUN reason");

    Image non_finite = sharp;
    non_finite.at(0U, 0U).r = std::numeric_limits<float>::quiet_NaN();
    const MetricResult finite = measure_blur(
        blur_scenario,
        readback(sharp),
        readback(non_finite));
    require(!finite.is_eligible() && finite.reason.find("non-finite") != std::string::npos,
        "non-finite readback must return an explicit NOT RUN reason");

    // A payload that disagrees with its image's dimensions cannot be built any more (Image keeps
    // them equal; renderer_tests checks it).

    const auto dynamic = make_conformance_execution_plan(ConformanceRouting::physical_stack);
    auto too_short = scheduled_frames(dynamic);
    too_short.resize(2U);
    const MetricResult insufficient = measure_dynamic_response(dynamic, 1000000U, too_short);
    require(!insufficient.is_eligible() &&
            insufficient.reason.find("schedule") != std::string::npos,
        "dynamic analysis must return an explicit NOT RUN reason while its schedule is pending");

    auto shortened_stimulus_phase = scheduled_frames(dynamic);
    const std::uint64_t qpc_origin = shortened_stimulus_phase.front().qpc_ticks;
    for (std::size_t index = 3U; index <= 8U; ++index) {
        const std::uint64_t elapsed_us = 120000ULL +
            static_cast<std::uint64_t>(index - 3U) * 2000ULL;
        shortened_stimulus_phase[index].qpc_ticks = qpc_origin + elapsed_us;
        shortened_stimulus_phase[index].elapsed_us = elapsed_us;
    }
    const MetricResult shortened_phase = measure_dynamic_response(
        dynamic,
        1000000U,
        shortened_stimulus_phase);
    require(!shortened_phase.is_eligible() &&
            shortened_phase.reason.find("capture duration") != std::string::npos,
        "a delayed phase that spans less than its declared duration must be NOT RUN");
}

void test_live_execution_plan_and_fail_closed_validator() {
    using namespace liquid_glass::renderer;
    const ConformanceExecutionPlan physical =
        make_conformance_execution_plan(ConformanceRouting::physical_stack);
    const ConformanceExecutionPlan shared =
        make_conformance_execution_plan(ConformanceRouting::shared_backdrop);
    require(physical.cases.size() == 34U && shared.cases.size() == 34U,
        "both routing plans must contain the complete deterministic LG-R2--R5 matrix");
    require(physical.schema_version == conformance_plan_schema_version &&
            shared.schema_version == conformance_plan_schema_version &&
            physical.inventory_digest == physical_conformance_inventory_digest &&
            shared.inventory_digest == shared_conformance_inventory_digest &&
            physical.contract_digest == physical_conformance_contract_digest &&
            shared.contract_digest == shared_conformance_contract_digest,
        "routing-specific inventory and complete contract digests must stay frozen");
    require(physical.inventory_digest != 0U && shared.inventory_digest != 0U &&
            physical.contract_digest != 0U && shared.contract_digest != 0U &&
            physical.inventory_digest != shared.inventory_digest &&
            physical.contract_digest != shared.contract_digest,
        "routing-specific digest domains must be non-zero and distinct");
    require(validate_conformance_execution_plan(physical).is_valid() &&
            validate_conformance_execution_plan(shared).is_valid(),
        "canonical plans with the frozen deterministic R5 schedule must validate");
    constexpr std::array<std::string_view, 34U> case_suffixes{
        "lg-r2-edge/control", "lg-r2-edge/effect",
        "lg-r2-impulse/control", "lg-r2-impulse/effect",
        "lg-r3-grid/zero", "lg-r3-grid/low", "lg-r3-grid/high",
        "lg-r4-capsule-rim/control", "lg-r4-capsule-rim/effect",
        "lg-r4-capsule-specular/control", "lg-r4-capsule-specular/effect",
        "lg-r4-circle-rim/control", "lg-r4-circle-rim/effect",
        "lg-r4-circle-specular/control", "lg-r4-circle-specular/effect",
        "lg-r4-rounded-rectangle-rim/control",
        "lg-r4-rounded-rectangle-rim/effect",
        "lg-r4-rounded-rectangle-specular/control",
        "lg-r4-rounded-rectangle-specular/effect",
        "lg-r5-background/baseline", "lg-r5-background/stimulus",
        "lg-r5-background/settle", "lg-r5-move/baseline",
        "lg-r5-move/stimulus", "lg-r5-move/settle",
        "lg-r5-resize/baseline", "lg-r5-resize/stimulus",
        "lg-r5-resize/settle", "lg-r5-hover/baseline",
        "lg-r5-hover/stimulus", "lg-r5-hover/settle",
        "lg-r5-press/baseline", "lg-r5-press/stimulus", "lg-r5-press/settle",
    };
    for (std::size_t index = 0U; index < case_suffixes.size(); ++index) {
        require(physical.cases[index].case_id ==
                    std::string{"physical/"} + std::string{case_suffixes[index]} &&
                shared.cases[index].case_id ==
                    std::string{"shared/"} + std::string{case_suffixes[index]},
            "the complete routing-specific case-ID inventory and order must stay frozen");
    }

    require(physical.cases.front().routing_contract.second_sharp_source ==
                ConformanceLayerSource::first_composite &&
            physical.cases.front().routing_contract.second_blur_source ==
                ConformanceLayerSource::first_composite_blur &&
            physical.cases.front().routing_contract.opaque_base_normalization &&
            physical.cases.front().routing_contract.c1_intermediate &&
            physical.cases.front().routing_contract.redraw_first_to_transparent_output &&
            shared.cases.front().routing_contract.second_sharp_source ==
                ConformanceLayerSource::frozen_base &&
            shared.cases.front().routing_contract.second_blur_source ==
                ConformanceLayerSource::frozen_base_blur &&
            !shared.cases.front().routing_contract.opaque_base_normalization &&
            !shared.cases.front().routing_contract.c1_intermediate &&
            !shared.cases.front().routing_contract.redraw_first_to_transparent_output,
        "Physical and Shared plans must carry distinct platform-independent two-layer routing semantics");
    require(physical.cases.front().layers.size() == conformance_layer_count &&
            physical.cases.front().layers[0U].geometry.group !=
                physical.cases.front().layers[1U].geometry.group &&
            physical.cases.front().layers[0U].material.blur_mix > 0.0F,
        "every case must contain a non-identity first layer and a separately measured second layer");

    std::array<std::size_t, 4U> requirement_counts{};
    std::array<std::size_t, 3U> r4_shapes{};
    std::array<std::size_t, 5U> r5_stimuli{};
    const auto overlaps = [](const ConformanceRegion& left, const ConformanceRegion& right) {
        return left.x < static_cast<std::uint64_t>(right.x) + right.width &&
            right.x < static_cast<std::uint64_t>(left.x) + left.width &&
            left.y < static_cast<std::uint64_t>(right.y) + right.height &&
            right.y < static_cast<std::uint64_t>(left.y) + left.height;
    };
    for (const auto& item : physical.cases) {
        ++requirement_counts[static_cast<std::size_t>(item.scenario.requirement)];
        if (item.scenario.requirement == CalibrationRequirement::lg_r4_optical_edge) {
            ++r4_shapes[static_cast<std::size_t>(item.scenario.shape)];
        }
        if (item.scenario.requirement == CalibrationRequirement::lg_r5_dynamic_response) {
            ++r5_stimuli[static_cast<std::size_t>(item.stimulus) - 1U];
        }
        require(item.marker_rects.size() == conformance_marker_count &&
                item.marker_extent_px ==
                    item.marker_cell_size_px * conformance_marker_grid_extent,
            "each case must carry five explicitly sized marker rectangles");
        for (std::size_t marker = 0U; marker < item.marker_rects.size(); ++marker) {
            const auto& rect = item.marker_rects[marker];
            require(rect.width == item.marker_extent_px && rect.height == item.marker_extent_px &&
                    static_cast<std::uint64_t>(rect.x) + rect.width <= item.scenario.width &&
                    static_cast<std::uint64_t>(rect.y) + rect.height <= item.scenario.height &&
                    !overlaps(rect, item.measurement_roi),
                "marker rectangles must fit and remain outside the measurement ROI");
            for (std::size_t prior = 0U; prior < marker; ++prior) {
                require(!overlaps(rect, item.marker_rects[prior]),
                    "five nonce markers must be pairwise separated");
            }
        }
        require(item.evidence.actual_route_trace == ConformanceEvidenceApplicability::required &&
                item.evidence.layer_material_geometry_provenance ==
                    ConformanceEvidenceApplicability::required &&
                item.evidence.provider_freshness_nonce_provenance ==
                    ConformanceEvidenceApplicability::required &&
                item.evidence.format_color_space_attestation ==
                    ConformanceEvidenceApplicability::required &&
                item.evidence.graph_shader_source_revision ==
                    ConformanceEvidenceApplicability::required &&
                item.evidence.required_readbacks.size() == 5U,
            "routing, layer, readback, format, and revision evidence must all be required");
    }
    require(shared.cases.front().evidence.required_readbacks ==
                std::vector<ConformanceResourceRole>{
                    ConformanceResourceRole::frozen_base,
                    ConformanceResourceRole::frozen_base_blur,
                    ConformanceResourceRole::final_output,
                },
        "Shared evidence must mark Physical-only C1 resources as not applicable");
    require(requirement_counts == std::array<std::size_t, 4U>{4U, 3U, 12U, 15U} &&
            r4_shapes == std::array<std::size_t, 3U>{4U, 4U, 4U} &&
            r5_stimuli == std::array<std::size_t, 5U>{3U, 3U, 3U, 3U, 3U},
        "independent requirement, R4 shape, and R5 stimulus cardinalities must stay fixed");
    require(physical.cases[7U].measurement_roi != physical.cases[11U].measurement_roi &&
            physical.cases[7U].measurement_roi != physical.cases[15U].measurement_roi &&
            physical.cases[11U].measurement_roi != physical.cases[15U].measurement_roi,
        "each analytic shape must receive a dedicated geometry-derived measurement ROI");
    const auto& capsule_roi = physical.cases[7U].measurement_roi;
    const std::uint32_t expected_padding = static_cast<std::uint32_t>(std::ceil(
        surface_field_optical_edge_support_px(512U, 320U) +
        static_cast<float>(conformance_max_calibration_refraction_px) +
        static_cast<float>(conformance_sampling_safety_px)));
    require(expected_padding == 28U &&
            capsule_roi == ConformanceRegion{33U, 39U, 446U, 242U},
        "measurement ROI must include SurfaceField edge support, 6px refraction, and 2px safety");
    require(physical.cases[26U].measurement_roi ==
                ConformanceRegion{39U, 45U, 498U, 270U},
        "resized calibration ROI must recompute the complete physical-pixel support belt");
    require(conformance_marker_count ==
                liquid_glass::validation::marker_protocol::slot_count &&
            conformance_marker_grid_extent ==
                liquid_glass::validation::marker_protocol::grid_extent,
        "conformance marker capacity must bind to the shared marker protocol");

    require(physical.cases[1U].layers[1U].material.blur_mix == 1.0F &&
            physical.cases[1U].layers[1U].material.refraction_px == 0.0F &&
            physical.cases[5U].layers[1U].material.refraction_px == 2.0F &&
            physical.cases[6U].layers[1U].material.refraction_px == 6.0F &&
            physical.cases[8U].layers[1U].material.rim_strength == 0.35F &&
            physical.cases[8U].layers[1U].material.specular_strength == 0.0F &&
            physical.cases[10U].layers[1U].material.rim_strength == 0.0F &&
            physical.cases[10U].layers[1U].material.specular_strength == 0.20F,
        "R2, R3, rim-only, and specular-only deltas must remain independently attributable");

    const std::string dynamic_sequence = "physical/lg-r5-dynamic-sequence";
    for (std::size_t group = 0U; group < 5U; ++group) {
        const std::size_t base = 19U + group * 3U;
        require(physical.cases[base].phase == ConformancePhase::baseline &&
                physical.cases[base + 1U].phase == ConformancePhase::stimulus &&
                physical.cases[base + 2U].phase == ConformancePhase::settle &&
                physical.cases[base].analysis_sequence_id == dynamic_sequence &&
                physical.cases[base + 1U].analysis_sequence_id == dynamic_sequence &&
                physical.cases[base + 2U].analysis_sequence_id == dynamic_sequence &&
                physical.cases[base].sampling.minimum_samples >= 3U &&
                physical.cases[base + 1U].sampling.minimum_samples >= 6U &&
                physical.cases[base + 2U].sampling.minimum_samples >= 6U &&
                physical.cases[base].sampling.vsync_cadence &&
                physical.cases[base + 1U].sampling.vsync_cadence &&
                physical.cases[base + 2U].sampling.vsync_cadence,
            "all five R5 groups must join one sampled baseline/stimulus/settle sequence");
    }
    require(physical.cases[20U].backdrop_variant == 1U &&
            physical.cases[21U].backdrop_variant == 1U &&
            physical.cases[23U].layers[1U].geometry.center_x == 0.54F &&
            physical.cases[23U].interaction.motion_px == std::array<float, 2>{8.0F, 0.0F} &&
            physical.cases[26U].scenario.width == 576U &&
            physical.cases[26U].scenario.height == 360U &&
            physical.cases[29U].interaction.hovered &&
            physical.cases[30U].interaction.hovered &&
            physical.cases[31U].interaction.hovered &&
            physical.cases[32U].interaction.pressed &&
            physical.cases[32U].interaction.pressure == 1.0F &&
            !physical.cases[33U].interaction.pressed &&
            physical.cases[33U].interaction.pressure == 0.0F,
        "R5 background/move/resize/hover/press renderer inputs must be explicit");

    auto duplicate = physical;
    duplicate.cases[1U].case_id = duplicate.cases[0U].case_id;
    require(!validate_conformance_execution_plan(duplicate).is_valid() &&
            validate_conformance_execution_plan(duplicate).reason.find("duplicate") !=
                std::string::npos,
        "duplicate case IDs must fail closed");

    auto missing = physical;
    missing.cases.pop_back();
    require(!validate_conformance_execution_plan(missing).is_valid() &&
            validate_conformance_execution_plan(missing).reason.find("missing") !=
                std::string::npos,
        "missing cases must fail closed");

    auto non_finite = physical;
    non_finite.cases[0U].layers[1U].material.noise_strength =
        std::numeric_limits<float>::quiet_NaN();
    require(!validate_conformance_execution_plan(non_finite).is_valid() &&
            validate_conformance_execution_plan(non_finite).reason.find("non-finite") !=
                std::string::npos,
        "non-finite plan values must fail closed");

    auto routing_mismatch = physical;
    routing_mismatch.cases[0U].routing = ConformanceRouting::shared_backdrop;
    require(!validate_conformance_execution_plan(routing_mismatch).is_valid() &&
            validate_conformance_execution_plan(routing_mismatch).reason.find("routing") !=
                std::string::npos,
        "case/plan routing mismatch must fail closed");

    auto polluted = physical;
    polluted.cases[1U].layers[1U].material.noise_strength = 0.01F;
    require(!validate_conformance_execution_plan(polluted).is_valid(),
        "an unrelated control/effect material delta must fail closed");

    auto wrong_sequence = physical;
    std::swap(wrong_sequence.cases[0U], wrong_sequence.cases[1U]);
    require(!validate_conformance_execution_plan(wrong_sequence).is_valid(),
        "out-of-order cases must fail closed");

    auto polluted_roi = physical;
    polluted_roi.cases[0U].marker_rects[0U] = polluted_roi.cases[0U].measurement_roi;
    require(!validate_conformance_execution_plan(polluted_roi).is_valid(),
        "marker/nonce pixels must never overlap the measurement ROI");

    auto no_review = physical;
    no_review.cases[0U].evidence.human_review =
        ConformanceEvidenceApplicability::not_applicable;
    require(!validate_conformance_execution_plan(no_review).is_valid() &&
            validate_conformance_execution_plan(no_review).reason.find("evidence") !=
                std::string::npos,
        "missing capture/readback/human evidence requirements must fail closed");

    auto route_trace_missing = physical;
    route_trace_missing.cases[0U].evidence.actual_route_trace =
        ConformanceEvidenceApplicability::not_applicable;
    require(!validate_conformance_execution_plan(route_trace_missing).is_valid(),
        "actual route trace evidence must not be replaceable by the routing enum");

    auto layer_provenance_missing = physical;
    layer_provenance_missing.cases[0U].evidence.layer_material_geometry_provenance =
        ConformanceEvidenceApplicability::not_applicable;
    require(!validate_conformance_execution_plan(layer_provenance_missing).is_valid(),
        "both layers need independently recorded material and geometry provenance");

    auto intermediate_digest_missing = physical;
    intermediate_digest_missing.cases[0U].evidence.required_readbacks.erase(
        intermediate_digest_missing.cases[0U].evidence.required_readbacks.begin() + 2);
    require(!validate_conformance_execution_plan(intermediate_digest_missing).is_valid(),
        "the route-specific C1 intermediate readback must be required independently");

    auto revision_missing = physical;
    revision_missing.cases[0U].evidence.graph_shader_source_revision =
        ConformanceEvidenceApplicability::not_applicable;
    require(!validate_conformance_execution_plan(revision_missing).is_valid(),
        "graph and shader revision evidence must fail closed when incomplete");

    auto routing_semantics = physical;
    routing_semantics.cases[0U].routing_contract.second_sharp_source =
        ConformanceLayerSource::frozen_base;
    require(!validate_conformance_execution_plan(routing_semantics).is_valid(),
        "Physical cases must reject Shared second-layer source semantics");

    auto boundary_crop = physical;
    boundary_crop.cases[7U].measurement_roi.x += 2U;
    boundary_crop.cases[7U].measurement_roi.width -= 2U;
    require(!validate_conformance_execution_plan(boundary_crop).is_valid(),
        "a shape ROI that clips the analytic edge must fail closed");

    auto marker_overlap = physical;
    marker_overlap.cases[0U].marker_rects[1U] = marker_overlap.cases[0U].marker_rects[0U];
    require(!validate_conformance_execution_plan(marker_overlap).is_valid(),
        "overlapping marker rectangles must fail closed");

    auto marker_outside = physical;
    marker_outside.cases[0U].marker_rects[0U].x = marker_outside.cases[0U].scenario.width;
    require(!validate_conformance_execution_plan(marker_outside).is_valid(),
        "an out-of-bounds marker rectangle must fail closed");

    auto marker_capacity = physical;
    marker_capacity.cases[0U].marker_cell_size_px += 1U;
    require(!validate_conformance_execution_plan(marker_capacity).is_valid(),
        "marker cell/extent capacity mismatch must fail closed");

    auto missing_marker = physical;
    missing_marker.cases[0U].marker_rects.pop_back();
    require(!validate_conformance_execution_plan(missing_marker).is_valid(),
        "a plan without exactly five marker rectangles must fail closed");

    auto r3_pollution = physical;
    r3_pollution.cases[5U].layers[1U].material.blur_mix = 0.1F;
    require(!validate_conformance_execution_plan(r3_pollution).is_valid(),
        "R3 must reject a simultaneous blur delta");

    auto r4_combined = physical;
    r4_combined.cases[8U].layers[1U].material.specular_strength = 0.2F;
    require(!validate_conformance_execution_plan(r4_combined).is_valid(),
        "a rim attribution pair must reject a simultaneous specular delta");

    auto split_dynamic_sequence = physical;
    split_dynamic_sequence.cases[28U].analysis_sequence_id =
        "physical/lg-r5-hover-only";
    require(!validate_conformance_execution_plan(split_dynamic_sequence).is_valid(),
        "all R5 stimuli must remain in one analyzer sequence");

    auto insufficient_sampling = physical;
    insufficient_sampling.cases[20U].sampling.minimum_samples = 1U;
    require(!validate_conformance_execution_plan(insufficient_sampling).is_valid(),
        "R5 transition phases must require multiple vsync-paced samples");

    auto insufficient_duration = physical;
    insufficient_duration.cases[20U].sampling.minimum_duration_ms = 1U;
    require(!validate_conformance_execution_plan(insufficient_duration).is_valid(),
        "R5 transition phases must require a non-trivial capture duration");

    auto no_vsync_cadence = physical;
    no_vsync_cadence.cases[20U].sampling.vsync_cadence = false;
    require(!validate_conformance_execution_plan(no_vsync_cadence).is_valid(),
        "R5 samples without vsync cadence must fail closed");

    auto ignored_hover = physical;
    ignored_hover.cases[29U].interaction.hovered = false;
    require(!validate_conformance_execution_plan(ignored_hover).is_valid(),
        "hover metadata without a renderer interaction input must fail closed");

    auto ignored_pressure = physical;
    ignored_pressure.cases[32U].interaction.pressure = 0.0F;
    require(!validate_conformance_execution_plan(ignored_pressure).is_valid(),
        "press metadata without pressure input must fail closed");

    auto invalid_pressure = physical;
    invalid_pressure.cases[32U].interaction.pressure = 1.1F;
    require(!validate_conformance_execution_plan(invalid_pressure).is_valid(),
        "pressure outside the normalized renderer-input range must fail closed");

    auto stale_resize_markers = physical;
    stale_resize_markers.cases[26U].marker_rects = physical.cases[25U].marker_rects;
    require(!validate_conformance_execution_plan(stale_resize_markers).is_valid(),
        "resize phases must regenerate a dimension-matched five-marker layout");

    auto unknown_format = physical;
    unknown_format.cases[0U].expected_readback_format = CalibrationFormat::unknown;
    require(!validate_conformance_execution_plan(unknown_format).is_valid(),
        "unknown readback format/color-space provenance must fail closed");

    auto digest_tamper = physical;
    digest_tamper.inventory_digest ^= 1U;
    require(!validate_conformance_execution_plan(digest_tamper).is_valid() &&
            validate_conformance_execution_plan(digest_tamper).reason.find("digest") !=
                std::string::npos,
        "inventory digest tampering must fail independently of canonical comparison");

    auto contract_digest_tamper = physical;
    contract_digest_tamper.contract_digest ^= 1U;
    require(!validate_conformance_execution_plan(contract_digest_tamper).is_valid() &&
            validate_conformance_execution_plan(contract_digest_tamper).reason.find("digest") !=
                std::string::npos,
        "complete contract digest tampering must fail independently");

    auto executable_contract_tamper = physical;
    executable_contract_tamper.cases[0U].expected_readback_format =
        CalibrationFormat::linear_rgba_float;
    require(!validate_conformance_execution_plan(executable_contract_tamper).is_valid() &&
            validate_conformance_execution_plan(executable_contract_tamper).reason.find(
                "digest") != std::string::npos,
        "a valid-but-different executable field must change the complete contract digest");

    auto schedule_contract_tamper = physical;
    ++schedule_contract_tamper.dynamic_frame_schedule.front().minimum_elapsed_us;
    require(!validate_conformance_execution_plan(schedule_contract_tamper).is_valid() &&
            validate_conformance_execution_plan(schedule_contract_tamper).reason.find("digest") !=
                std::string::npos,
        "the complete contract digest must include every dynamic schedule field");

    auto schema_version = physical;
    ++schema_version.schema_version;
    require(!validate_conformance_execution_plan(schema_version).is_valid(),
        "an unsupported independent schema version must fail closed");

    auto group_tamper = physical;
    group_tamper.cases[0U].comparison_group_id = "physical/lg-r2-wrong";
    require(!validate_conformance_execution_plan(group_tamper).is_valid(),
        "a case placed in the wrong comparison group must fail closed");

    auto first_layer_tamper = physical;
    first_layer_tamper.cases[0U].layers[0U].geometry.center_x += 0.01F;
    require(!validate_conformance_execution_plan(first_layer_tamper).is_valid(),
        "the first-layer routing probe needs stable independent provenance");

    auto unsupported_routing = physical;
    unsupported_routing.routing = static_cast<ConformanceRouting>(255U);
    require(!validate_conformance_execution_plan(unsupported_routing).is_valid(),
        "an unsupported plan routing value must fail closed");
}

}  // namespace

int main() {
    test_lg_r2_blur_measurements();
    test_lg_r3_refraction_measurements();
    test_lg_r4_optical_edge_measurements();
    test_lg_r4_quantized_field_aspect();
    test_lg_r5_dynamic_measurements();
    test_invalid_inputs_are_not_run();
    test_live_execution_plan_and_fail_closed_validator();
    std::cout << "PASS: renderer reference calibration measurements\n";
    return EXIT_SUCCESS;
}
