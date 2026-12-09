#pragma once

#include "liquid_glass/core/material.hpp"
#include "liquid_glass/renderer/image.hpp"
#include "liquid_glass/renderer/surface_field.hpp"
#include "liquid_glass/validation/marker_protocol.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace liquid_glass::renderer {

enum class CalibrationRequirement : std::uint8_t {
    lg_r2_blur,
    lg_r3_refraction,
    lg_r4_optical_edge,
    lg_r5_dynamic_response,
};

enum class CalibrationPattern : std::uint8_t {
    vertical_edge,
    centered_impulse,
    rule_grid,
    neutral,
};

enum class CalibrationFormat : std::uint8_t {
    unknown,
    linear_rgba_float,
    srgb_rgba_float,
};

enum class MetricEligibility : std::uint8_t {
    eligible,
    not_run,
};

enum class DynamicStimulus : std::uint8_t {
    none,
    background,
    move,
    resize,
    hover,
    press,
};

struct CalibrationScenario final {
    CalibrationRequirement requirement{CalibrationRequirement::lg_r2_blur};
    CalibrationPattern pattern{CalibrationPattern::vertical_edge};
    std::uint32_t width{96U};
    std::uint32_t height{64U};
    std::uint32_t feature_spacing_px{12U};
    SurfaceShape shape{SurfaceShape::capsule};
    float requested_effect_amount{};
};

enum class ConformanceRouting : std::uint8_t {
    physical_stack,
    shared_backdrop,
};

enum class ConformanceLayerSource : std::uint8_t {
    frozen_base,
    frozen_base_blur,
    first_composite,
    first_composite_blur,
};

struct ConformanceRoutingContract final {
    ConformanceLayerSource second_sharp_source{ConformanceLayerSource::first_composite};
    ConformanceLayerSource second_blur_source{ConformanceLayerSource::first_composite_blur};
    bool opaque_base_normalization{true};
    bool c1_intermediate{true};
    bool redraw_first_to_transparent_output{true};
};

enum class ConformancePhase : std::uint8_t {
    control,
    effect,
    effect_low,
    effect_high,
    baseline,
    stimulus,
    settle,
};

struct ConformanceRegion final {
    std::uint32_t x{};
    std::uint32_t y{};
    std::uint32_t width{};
    std::uint32_t height{};

    [[nodiscard]] bool operator==(const ConformanceRegion&) const noexcept = default;
};

enum class ConformanceEvidenceApplicability : std::uint8_t {
    required,
    not_applicable,
};

enum class ConformanceResourceRole : std::uint8_t {
    frozen_base,
    frozen_base_blur,
    physical_c1,
    physical_c1_blur,
    final_output,
};

struct ConformanceEvidenceRequirements final {
    ConformanceEvidenceApplicability live_capture{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability gpu_readback{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability human_review{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability actual_route_trace{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability layer_material_geometry_provenance{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability provider_freshness_nonce_provenance{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability format_color_space_attestation{
        ConformanceEvidenceApplicability::required};
    ConformanceEvidenceApplicability graph_shader_source_revision{
        ConformanceEvidenceApplicability::required};
    std::vector<ConformanceResourceRole> required_readbacks{};
};

struct ConformanceLayerState final {
    core::MaterialSettings material{};
    SurfaceGeometry geometry{};
};

struct ConformanceInteractionInput final {
    bool hovered{};
    bool pressed{};
    float pressure{};
    std::array<float, 2> motion_px{};
};

struct ConformanceSamplingContract final {
    std::uint32_t minimum_samples{1U};
    std::uint32_t minimum_duration_ms{};
    bool vsync_cadence{};
};

struct ResolvedRendererInput final {
    core::MaterialSettings material{};
    SurfaceGeometry geometry{};
    std::uint32_t target_width_px{};
    std::uint32_t target_height_px{};
    std::array<float, 2> motion_px{};
    float time_seconds{};
    ConformanceInteractionInput interaction{};
    std::uint32_t backdrop_variant{};
};

struct DynamicFrameContract final {
    std::string case_id{};
    std::string comparison_group_id{};
    std::string analysis_sequence_id{};
    ConformanceRouting routing{ConformanceRouting::physical_stack};
    ConformancePhase phase{ConformancePhase::baseline};
    DynamicStimulus stimulus{DynamicStimulus::none};
    std::uint32_t frame_ordinal{};
    std::uint32_t phase_frame_ordinal{};
    // Lower bound relative to the first frame's QPC timestamp for the whole
    // dynamic sequence, rather than an offset local to this phase. The
    // analyzer separately verifies each phase's observed QPC duration.
    std::uint64_t minimum_elapsed_us{};
    ResolvedRendererInput renderer_input{};
    std::uint64_t renderer_input_digest{};
};

enum class ConformanceFreshness : std::uint8_t {
    none,
    content,
};

enum class ConformanceStorageFormat : std::uint8_t {
    unknown,
    rgba16_float,
    bgra8_unorm,
    rgba8_unorm,
};

enum class ConformanceTransferFunction : std::uint8_t {
    unknown,
    linear,
    srgb,
};

enum class ConformanceColorSpace : std::uint8_t {
    unknown,
    baseline_sdr,
    extended_linear,
};

struct ConformanceResourceAttestation final {
    ConformanceResourceRole role{ConformanceResourceRole::frozen_base};
    std::uint64_t resource_identity{};
    std::uint64_t readback_digest{};
    ConformanceStorageFormat storage_format{ConformanceStorageFormat::unknown};
    ConformanceTransferFunction transfer{ConformanceTransferFunction::unknown};
    ConformanceColorSpace color_space{ConformanceColorSpace::unknown};
};

struct ConformanceRouteEvent final {
    std::uint32_t ordinal{};
    ConformanceResourceRole sharp_source{ConformanceResourceRole::frozen_base};
    ConformanceResourceRole blur_source{ConformanceResourceRole::frozen_base_blur};
    ConformanceResourceRole output{ConformanceResourceRole::final_output};
    std::uint32_t layer_index{};
};

// Typed result storage is deliberately separate from requirements. Empty or
// zero-initialized members are missing evidence, never successful evidence.
struct ConformanceExecutionEvidence final {
    std::string case_id{};
    ConformanceRouting routing{ConformanceRouting::physical_stack};
    ConformanceFreshness freshness{ConformanceFreshness::none};
    std::uint32_t provider_nonce{};
    std::uint64_t provider_content_sequence{};
    std::uint64_t provider_qpc_ticks{};
    std::vector<ConformanceRouteEvent> route_trace{};
    std::vector<ConformanceResourceAttestation> resources{};
    std::string graph_revision{};
    std::string shader_revision{};
    std::string source_revision{};
};

// Convert a monotonic QPC interval to whole microseconds without overflowing
// an integer multiplication. Saturation keeps malformed or very long test
// intervals fail-closed instead of wrapping into a smaller elapsed time.
[[nodiscard]] inline std::uint64_t elapsed_us_from_qpc(
    std::uint64_t first_qpc,
    std::uint64_t current_qpc,
    std::uint64_t frequency) noexcept {
    if (current_qpc < first_qpc || frequency == 0U) {
        return 0U;
    }
    const long double delta = static_cast<long double>(current_qpc - first_qpc);
    const long double elapsed = delta * 1000000.0L /
        static_cast<long double>(frequency);
    if (elapsed >= static_cast<long double>(std::numeric_limits<std::uint64_t>::max())) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return static_cast<std::uint64_t>(elapsed);
}

inline constexpr std::size_t conformance_layer_count = 2U;
inline constexpr std::size_t conformance_marker_count =
    validation::marker_protocol::slot_count;
inline constexpr std::uint32_t conformance_marker_grid_extent =
    validation::marker_protocol::grid_extent;
inline constexpr std::uint32_t conformance_plan_schema_version = 3U;
inline constexpr std::size_t conformance_dynamic_stimulus_count = 5U;
inline constexpr std::size_t conformance_dynamic_frame_count = 75U;
inline constexpr std::size_t conformance_dynamic_baseline_frame_count = 3U;
inline constexpr std::size_t conformance_dynamic_transition_frame_count = 6U;
inline constexpr std::uint64_t conformance_dynamic_frame_interval_us = 16000ULL;
inline constexpr std::uint64_t conformance_dynamic_baseline_duration_us = 32000ULL;
inline constexpr std::uint64_t conformance_dynamic_transition_duration_us = 80000ULL;
inline constexpr std::uint32_t conformance_max_calibration_refraction_px = 6U;
inline constexpr std::uint32_t conformance_sampling_safety_px = 2U;
// Fixed independently from the generator after schema review. Inventory only
// covers stable IDs/roles; contract covers every executable plan field.
inline constexpr std::uint64_t physical_conformance_inventory_digest =
    5937398466117274539ULL;
inline constexpr std::uint64_t shared_conformance_inventory_digest =
    5920422866113593032ULL;
inline constexpr std::uint64_t physical_conformance_contract_digest =
    10864615031486114045ULL;
inline constexpr std::uint64_t shared_conformance_contract_digest =
    5279606507421979429ULL;

// A case is an execution contract, not captured evidence. Marker/nonce pixels
// are confined to the five marker_rects and must never enter measurement_roi.
// comparison_group_id names a two- or three-state comparison set; R5 cases also
// share one analysis_sequence_id spanning all five stimuli.
struct ConformanceExecutionCase final {
    std::string case_id{};
    std::string comparison_group_id{};
    std::string analysis_sequence_id{};
    std::uint32_t sequence_index{};
    CalibrationScenario scenario{};
    ConformanceRouting routing{ConformanceRouting::physical_stack};
    ConformanceRoutingContract routing_contract{};
    ConformancePhase phase{ConformancePhase::control};
    std::array<ConformanceLayerState, conformance_layer_count> layers{};
    std::uint32_t measured_layer_index{1U};
    DynamicStimulus stimulus{DynamicStimulus::none};
    float stimulus_value{};
    std::uint32_t backdrop_variant{};
    ConformanceInteractionInput interaction{};
    ConformanceSamplingContract sampling{};
    ConformanceRegion measurement_roi{};
    std::uint32_t marker_cell_size_px{4U};
    std::uint32_t marker_extent_px{32U};
    std::vector<ConformanceRegion> marker_rects{};
    CalibrationFormat expected_readback_format{CalibrationFormat::srgb_rgba_float};
    ConformanceEvidenceRequirements evidence{};
};

struct ConformanceExecutionPlan final {
    std::uint32_t schema_version{conformance_plan_schema_version};
    std::uint64_t inventory_digest{};
    std::uint64_t contract_digest{};
    ConformanceRouting routing{ConformanceRouting::physical_stack};
    std::vector<ConformanceExecutionCase> cases{};
    std::vector<DynamicFrameContract> dynamic_frame_schedule{};
};

enum class ConformancePlanEligibility : std::uint8_t {
    valid,
    not_run,
};

struct ConformancePlanValidation final {
    ConformancePlanEligibility eligibility{ConformancePlanEligibility::not_run};
    std::string reason{"validation not attempted"};

    [[nodiscard]] bool is_valid() const noexcept {
        return eligibility == ConformancePlanEligibility::valid;
    }
};

struct CalibrationReadback final {
    Image pixels{};
    CalibrationFormat format{CalibrationFormat::unknown};
};

struct Measurement final {
    std::string name{};
    double value{};
};

struct MetricResult final {
    CalibrationRequirement requirement{CalibrationRequirement::lg_r2_blur};
    MetricEligibility eligibility{MetricEligibility::not_run};
    std::string reason{"measurement not attempted"};
    std::vector<Measurement> measurements{};

    [[nodiscard]] bool is_eligible() const noexcept {
        return eligibility == MetricEligibility::eligible;
    }
};

struct DynamicFrameSample final {
    std::string case_id{};
    std::string comparison_group_id{};
    std::string analysis_sequence_id{};
    ConformanceRouting routing{ConformanceRouting::physical_stack};
    ConformancePhase phase{ConformancePhase::baseline};
    DynamicStimulus stimulus{DynamicStimulus::none};
    std::uint32_t frame_ordinal{};
    std::uint32_t phase_frame_ordinal{};
    std::uint64_t qpc_ticks{};
    std::uint64_t elapsed_us{};
    std::uint64_t content_sequence{};
    std::uint32_t provider_nonce{};
    ResolvedRendererInput renderer_input{};
    std::uint64_t renderer_input_digest{};
    std::uint64_t output_digest{};
    // Each recorded frame must bind to the public marker schema used to
    // establish source/output freshness. Zero is missing evidence.
    std::uint32_t marker_schema_version{};
    std::string graph_revision{};
    std::string shader_revision{};
    std::string source_revision{};
    CalibrationReadback output{};
};

// Pattern generation is deterministic and has no live-provider provenance.
// An empty image means the scenario cannot produce the requested pattern.
[[nodiscard]] Image make_calibration_pattern(const CalibrationScenario& scenario);

// These analyzers return raw measurements only. eligible means the inputs are
// structurally suitable for measurement; it never means an LG gate passed.
// The caller must record the exact material constants and graph routing used;
// an image pair cannot independently prove that the requested effect was the
// only parameter changed.
//
// LG-R2 requires an opaque, full-coverage, alpha-normalized ROI. The pair may
// differ only in blur; refraction, dispersion, rim, specular, noise, and
// dynamics are disabled.
[[nodiscard]] MetricResult measure_blur(
    const CalibrationScenario& scenario,
    const CalibrationReadback& sharp,
    const CalibrationReadback& output);

// control and output must differ only in the requested refraction parameter;
// blur, dispersion, lighting, noise, geometry, and capture routing stay fixed.
[[nodiscard]] MetricResult measure_refraction(
    const CalibrationScenario& scenario,
    const CalibrationReadback& control,
    const CalibrationReadback& output);

// control and output must use the same Surface Field and backdrop. The field
// supplies geometric edge and normal weights; only optical-edge terms differ.
[[nodiscard]] MetricResult measure_optical_edge(
    const CalibrationScenario& scenario,
    const SurfaceField& field,
    const CalibrationReadback& control,
    const CalibrationReadback& output);

[[nodiscard]] MetricResult measure_dynamic_response(
    const ConformanceExecutionPlan& plan,
    std::uint64_t qpc_frequency,
    std::span<const DynamicFrameSample> frames);

[[nodiscard]] std::uint64_t digest_calibration_readback(
    const CalibrationReadback& readback) noexcept;

// Stable digest of every renderer-facing input field. The live controller
// records this independently; the analyzer rejects either payload or digest
// drift from the frozen schedule.
[[nodiscard]] std::uint64_t digest_resolved_renderer_input(
    const ResolvedRendererInput& input) noexcept;

// Generates the complete deterministic LG-R2--R5 live execution contract for
// one routing mode. Structural validity/metric eligibility is never a PASS.
[[nodiscard]] ConformanceExecutionPlan make_conformance_execution_plan(
    ConformanceRouting routing);

// Fails closed for missing/duplicate cases, invalid IDs/numbers/regions,
// routing mismatches, control/effect isolation pollution, or invalid sequence
// and phase ordering. It validates a plan only; no live capture is performed.
[[nodiscard]] ConformancePlanValidation validate_conformance_execution_plan(
    const ConformanceExecutionPlan& plan);

}  // namespace liquid_glass::renderer
