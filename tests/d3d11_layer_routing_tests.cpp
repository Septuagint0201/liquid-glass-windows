#include "liquid_glass/platform/windows/d3d11_graph.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <type_traits>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

}  // namespace

int main() {
    using liquid_glass::platform::windows::D3D11CandidateBuildOutcome;
    using liquid_glass::platform::windows::D3D11CompositePass;
    using liquid_glass::platform::windows::D3D11DualKawaseGraph;
    using liquid_glass::platform::windows::D3D11GraphWorkingFormat;
    using liquid_glass::platform::windows::D3D11SurfaceFieldTexture;
    using liquid_glass::platform::windows::D3D11TwoLayerBackdropSource;
    using liquid_glass::platform::windows::D3D11TwoLayerFormatSupport;
    using liquid_glass::platform::windows::D3D11TwoLayerExecutionTrace;
    using liquid_glass::platform::windows::D3D11TwoLayerReadbackState;
    using liquid_glass::platform::windows::D3D11TwoLayerResolvedSource;
    using liquid_glass::platform::windows::D3D11TwoLayerResourceIdentity;
    using liquid_glass::platform::windows::D3D11TwoLayerResourceId;
    using liquid_glass::platform::windows::D3D11TwoLayerStageState;
    using liquid_glass::platform::windows::D3D11TwoLayerStateModel;
    using liquid_glass::platform::windows::D3D11TwoLayerTargetColorSpace;
    using liquid_glass::platform::windows::D3D11TwoLayerTargetFormat;
    using liquid_glass::platform::windows::D3D11TwoLayerWorkingFormat;
    using liquid_glass::platform::windows::D3D11TwoLayerGraph;
    using liquid_glass::platform::windows::d3d11_candidate_commit_decision;
    using liquid_glass::platform::windows::d3d11_opaque_backdrop_seed;
    using liquid_glass::platform::windows::d3d11_next_execution_sequence;
    using liquid_glass::platform::windows::d3d11_surface_field_extent_is_compatible;
    using liquid_glass::platform::windows::d3d11_resolved_blur_source;
    using liquid_glass::platform::windows::d3d11_resolved_sharp_source;
    using liquid_glass::platform::windows::d3d11_select_two_layer_backdrop;
    using liquid_glass::platform::windows::d3d11_two_layer_resize_commit;
    using liquid_glass::platform::windows::d3d11_two_layer_routing;
    using liquid_glass::platform::windows::d3d11_two_layer_resources_are_non_aliasing;
    using liquid_glass::platform::windows::d3d11_two_layer_execution_trace_is_complete;
    using liquid_glass::platform::windows::d3d11_validate_two_layer_resource_roles;
    using liquid_glass::platform::windows::d3d11_two_layer_target_contract_is_accepted;
    using liquid_glass::platform::windows::d3d11_two_layer_target_format_is_reviewed_baseline_unorm;
    using liquid_glass::platform::windows::d3d11_two_layer_working_format;
    using liquid_glass::renderer::LayerMode;

    static_assert(std::is_nothrow_default_constructible_v<D3D11DualKawaseGraph>);
    static_assert(std::is_nothrow_default_constructible_v<D3D11CompositePass>);
    static_assert(std::is_nothrow_default_constructible_v<D3D11SurfaceFieldTexture>);
    static_assert(std::is_nothrow_default_constructible_v<D3D11TwoLayerGraph>);
    static_assert(d3d11_next_execution_sequence(0U) == 1U);
    static_assert(d3d11_next_execution_sequence(41U) == 42U);
    static_assert(d3d11_next_execution_sequence(
                      std::numeric_limits<std::uint64_t>::max()) == 0U);

    constexpr auto complete_candidate =
        d3d11_candidate_commit_decision(D3D11CandidateBuildOutcome::complete);
    constexpr auto invalid_candidate =
        d3d11_candidate_commit_decision(D3D11CandidateBuildOutcome::invalid);
    constexpr auto allocation_failure =
        d3d11_candidate_commit_decision(D3D11CandidateBuildOutcome::allocation_failure);
    constexpr auto unexpected_exception =
        d3d11_candidate_commit_decision(D3D11CandidateBuildOutcome::unexpected_exception);
    static_assert(complete_candidate.commit_candidate && complete_candidate.report_success &&
        !complete_candidate.preserve_current);
    static_assert(!invalid_candidate.commit_candidate && !invalid_candidate.report_success &&
        invalid_candidate.preserve_current);
    static_assert(!allocation_failure.commit_candidate && !allocation_failure.report_success &&
        allocation_failure.preserve_current);
    static_assert(!unexpected_exception.commit_candidate &&
        !unexpected_exception.report_success && unexpected_exception.preserve_current);

    constexpr auto physical = d3d11_two_layer_routing(LayerMode::physical_stack);
    static_assert(physical.valid);
    static_assert(
        physical.second_sharp_source == D3D11TwoLayerBackdropSource::first_composited);
    static_assert(
        physical.second_blur_source == D3D11TwoLayerBackdropSource::first_composited);
    static_assert(physical.uses_physical_ping_pong);
    static_assert(physical.normalizes_base_to_opaque);
    static_assert(physical.redraws_first_to_transparent_output);
    static_assert(d3d11_select_two_layer_backdrop(
                      physical.second_sharp_source,
                      11,
                      22) == 22);

    constexpr auto shared = d3d11_two_layer_routing(LayerMode::shared_backdrop);
    static_assert(shared.valid);
    static_assert(
        shared.second_sharp_source == D3D11TwoLayerBackdropSource::frozen_base);
    static_assert(
        shared.second_blur_source == D3D11TwoLayerBackdropSource::frozen_base);
    static_assert(!shared.uses_physical_ping_pong);
    static_assert(!shared.normalizes_base_to_opaque);
    static_assert(!shared.redraws_first_to_transparent_output);
    static_assert(d3d11_select_two_layer_backdrop(
                      shared.second_blur_source,
                      11,
                      22) == 11);
    static_assert(d3d11_resolved_sharp_source(shared.second_sharp_source) ==
        D3D11TwoLayerResolvedSource::frozen_base);
    static_assert(d3d11_resolved_blur_source(shared.second_blur_source) ==
        D3D11TwoLayerResolvedSource::frozen_base_blur);
    static_assert(d3d11_resolved_sharp_source(physical.second_sharp_source) ==
        D3D11TwoLayerResolvedSource::first_composited);
    static_assert(d3d11_resolved_blur_source(physical.second_blur_source) ==
        D3D11TwoLayerResolvedSource::first_composited_blur);
    static_assert(d3d11_resolved_sharp_source(
                      static_cast<D3D11TwoLayerBackdropSource>(255U)) ==
        D3D11TwoLayerResolvedSource::unavailable);
    static_assert(d3d11_resolved_blur_source(
                      static_cast<D3D11TwoLayerBackdropSource>(255U)) ==
        D3D11TwoLayerResolvedSource::unavailable);

    constexpr auto native = d3d11_two_layer_routing(LayerMode::native_solid);
    constexpr auto compatibility =
        d3d11_two_layer_routing(LayerMode::compatibility_blur);
    require(!native.valid && !compatibility.valid,
        "fallback modes must not impersonate two-layer Liquid Glass routing");

    constexpr auto opaque_seed = d3d11_opaque_backdrop_seed();
    static_assert(opaque_seed.surface_field_half[0] == 0x3C00U);
    static_assert(opaque_seed.surface_field_half[1] == 0x3800U);
    static_assert(opaque_seed.surface_field_half[2] == 0x3800U);
    static_assert(opaque_seed.surface_field_half[3] == 0x0000U);
    static_assert(opaque_seed.material.optics[0] == 0.0F);
    static_assert(opaque_seed.material.optics[1] == 0.0F);
    static_assert(opaque_seed.material.optics[2] == 0.0F);
    static_assert(opaque_seed.material.optics[3] == 1.0F);
    static_assert(opaque_seed.material.lighting[0] == 0.0F);
    static_assert(opaque_seed.material.tint[0] == 1.0F);
    static_assert(opaque_seed.material.tint[3] == 1.0F);

    constexpr D3D11TwoLayerFormatSupport both_formats{true, true};
    constexpr D3D11TwoLayerFormatSupport only_fp16{true, false};
    constexpr D3D11TwoLayerFormatSupport only_bgra{false, true};
    constexpr D3D11TwoLayerFormatSupport no_formats{};
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::automatic,
                      both_formats) == D3D11TwoLayerWorkingFormat::rgba16_float);
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::automatic,
                      only_bgra) == D3D11TwoLayerWorkingFormat::bgra8_unorm);
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::automatic,
                      no_formats) == D3D11TwoLayerWorkingFormat::unavailable);
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::rgba16_float,
                      only_bgra) == D3D11TwoLayerWorkingFormat::unavailable);
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::rgba16_float,
                      only_fp16) == D3D11TwoLayerWorkingFormat::rgba16_float);
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::bgra8_unorm,
                      both_formats) == D3D11TwoLayerWorkingFormat::bgra8_unorm);
    static_assert(d3d11_two_layer_working_format(
                      D3D11GraphWorkingFormat::bgra8_unorm,
                      only_fp16) == D3D11TwoLayerWorkingFormat::unavailable);

    static_assert(d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::bgra8_unorm));
    static_assert(d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::rgba8_unorm));
    static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::bgra8_srgb));
    static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::rgba8_srgb));
    static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::rgb10a2_unorm));
    static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::rgba16_float));
    static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::typeless));
    static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
        D3D11TwoLayerTargetFormat::other));
    static_assert(d3d11_two_layer_target_contract_is_accepted(
        D3D11TwoLayerTargetFormat::bgra8_unorm,
        D3D11TwoLayerTargetColorSpace::baseline_sdr));
    static_assert(d3d11_two_layer_target_contract_is_accepted(
        D3D11TwoLayerTargetFormat::rgba8_unorm,
        D3D11TwoLayerTargetColorSpace::baseline_sdr));
    static_assert(!d3d11_two_layer_target_contract_is_accepted(
        D3D11TwoLayerTargetFormat::bgra8_unorm,
        D3D11TwoLayerTargetColorSpace::unknown));
    static_assert(!d3d11_two_layer_target_contract_is_accepted(
        D3D11TwoLayerTargetFormat::rgba8_unorm,
        D3D11TwoLayerTargetColorSpace::unknown));
    static_assert(!d3d11_two_layer_target_contract_is_accepted(
        D3D11TwoLayerTargetFormat::bgra8_srgb,
        D3D11TwoLayerTargetColorSpace::baseline_sdr));
    static_assert(!d3d11_two_layer_target_contract_is_accepted(
        D3D11TwoLayerTargetFormat::rgba16_float,
        D3D11TwoLayerTargetColorSpace::baseline_sdr));

    constexpr D3D11TwoLayerStateModel current_state{
        960U,
        540U,
        D3D11TwoLayerWorkingFormat::rgba16_float,
        true,
    };
    constexpr D3D11TwoLayerStateModel candidate_state{
        1280U,
        720U,
        D3D11TwoLayerWorkingFormat::bgra8_unorm,
        true,
    };
    constexpr auto failed_resize =
        d3d11_two_layer_resize_commit(
            current_state,
            candidate_state,
            allocation_failure.commit_candidate);
    static_assert(failed_resize.width == current_state.width);
    static_assert(failed_resize.height == current_state.height);
    static_assert(failed_resize.working_format == current_state.working_format);
    static_assert(failed_resize.ready == current_state.ready);
    constexpr auto exception_resize =
        d3d11_two_layer_resize_commit(
            current_state,
            candidate_state,
            unexpected_exception.commit_candidate);
    static_assert(exception_resize.width == current_state.width);
    static_assert(exception_resize.height == current_state.height);
    static_assert(exception_resize.working_format == current_state.working_format);
    static_assert(exception_resize.ready == current_state.ready);
    constexpr auto committed_resize =
        d3d11_two_layer_resize_commit(
            current_state,
            candidate_state,
            complete_candidate.commit_candidate);
    static_assert(committed_resize.width == candidate_state.width);
    static_assert(committed_resize.height == candidate_state.height);
    static_assert(committed_resize.working_format == candidate_state.working_format);
    static_assert(committed_resize.ready);
    constexpr D3D11TwoLayerStateModel incomplete_candidate{
        1280U,
        720U,
        D3D11TwoLayerWorkingFormat::bgra8_unorm,
        false,
    };
    static_assert(d3d11_two_layer_resize_commit(
                      current_state,
                      incomplete_candidate,
                      true).width == current_state.width);

    static_assert(d3d11_surface_field_extent_is_compatible(960U, 540U, 960U, 540U));
    static_assert(d3d11_surface_field_extent_is_compatible(512U, 288U, 960U, 540U));
    static_assert(d3d11_surface_field_extent_is_compatible(512U, 398U, 1000U, 777U));
    static_assert(!d3d11_surface_field_extent_is_compatible(512U, 397U, 1000U, 777U));
    static_assert(!d3d11_surface_field_extent_is_compatible(1U, 1U, 1U, 1U));
    static_assert(!d3d11_surface_field_extent_is_compatible(1U, 2U, 1U, 2U));
    static_assert(d3d11_surface_field_extent_is_compatible(2U, 2U, 2U, 2U));
    static_assert(!d3d11_surface_field_extent_is_compatible(1U, 1U, 16U, 9U));
    static_assert(!d3d11_surface_field_extent_is_compatible(0U, 0U, 960U, 540U));

    int identities[8]{};
    D3D11TwoLayerResourceIdentity resources{
        &identities[0],
        &identities[1],
        &identities[2],
        &identities[3],
        &identities[4],
        &identities[5],
        nullptr,
        nullptr,
    };
    require(!d3d11_two_layer_resources_are_non_aliasing(resources),
        "a ready graph must not omit its transactionally allocated ping/pong resources");
    resources.physical_ping = &identities[6];
    resources.physical_pong = &identities[7];
    require(d3d11_two_layer_resources_are_non_aliasing(resources),
        "complete distinct graph resources must pass the alias contract");

    resources.second_surface_field = resources.first_surface_field;
    require(d3d11_two_layer_resources_are_non_aliasing(resources),
        "two read-only layers may intentionally share one Surface Field texture");
    resources.second_surface_field = &identities[2];

    resources.transparent_target = resources.frozen_base;
    require(!d3d11_two_layer_resources_are_non_aliasing(resources),
        "transparent target must not alias the frozen base");
    resources.transparent_target = &identities[3];

    resources.physical_ping = resources.frozen_base;
    require(!d3d11_two_layer_resources_are_non_aliasing(resources),
        "frozen base must not alias a Physical Stack writable texture");
    resources.physical_ping = &identities[6];

    resources.first_surface_field = resources.base_blurred;
    require(!d3d11_two_layer_resources_are_non_aliasing(resources),
        "Surface Field must not alias an internal blur target");
    resources.first_surface_field = &identities[1];

    resources.physical_pong = resources.physical_ping;
    require(!d3d11_two_layer_resources_are_non_aliasing(resources),
        "Physical ping and pong must be distinct resources");
    resources.physical_pong = &identities[7];
    require(d3d11_two_layer_resources_are_non_aliasing(resources),
        "fully distinct graph resources must pass the alias contract");

    const auto validated_roles = d3d11_validate_two_layer_resource_roles(resources);
    require(validated_roles.checked && validated_roles.required_roles_present &&
            validated_roles.frozen_base_distinct_from_surface_fields &&
            validated_roles.external_sources_distinct_from_writable_targets &&
            validated_roles.writable_targets_pairwise_distinct && validated_roles.valid,
        "traceable role validation must retain results without retaining pointer values");

    D3D11TwoLayerExecutionTrace shared_trace{};
    shared_trace.valid = true;
    shared_trace.execution_sequence = 1U;
    shared_trace.mode = LayerMode::shared_backdrop;
    shared_trace.resolved_second_sharp_source = D3D11TwoLayerResolvedSource::frozen_base;
    shared_trace.resolved_second_blur_source = D3D11TwoLayerResolvedSource::frozen_base_blur;
    shared_trace.working_format = D3D11TwoLayerWorkingFormat::rgba16_float;
    shared_trace.target_format = D3D11TwoLayerTargetFormat::bgra8_unorm;
    shared_trace.target_color_space = D3D11TwoLayerTargetColorSpace::baseline_sdr;
    shared_trace.caller_sdr_attested = true;
    shared_trace.target_contract_accepted = true;
    shared_trace.resource_roles = validated_roles;
    shared_trace.resource_ids = {
        D3D11TwoLayerResourceId::caller_frozen_base,
        D3D11TwoLayerResourceId::caller_first_surface_field,
        D3D11TwoLayerResourceId::caller_second_surface_field,
        D3D11TwoLayerResourceId::caller_transparent_target,
        D3D11TwoLayerResourceId::graph_base_blurred,
        D3D11TwoLayerResourceId::graph_physical_blurred,
        D3D11TwoLayerResourceId::graph_physical_c1,
        D3D11TwoLayerResourceId::graph_physical_c2,
    };
    shared_trace.stages.frozen_base_blur = D3D11TwoLayerStageState::executed;
    shared_trace.stages.opaque_base_normalization = D3D11TwoLayerStageState::not_applicable;
    shared_trace.stages.first_layer_to_intermediate = D3D11TwoLayerStageState::not_applicable;
    shared_trace.stages.first_composite_blur = D3D11TwoLayerStageState::not_applicable;
    shared_trace.stages.second_layer_to_intermediate =
        D3D11TwoLayerStageState::not_applicable;
    shared_trace.stages.physical_ping_pong = D3D11TwoLayerStageState::not_applicable;
    shared_trace.stages.first_layer_to_transparent_output =
        D3D11TwoLayerStageState::executed;
    shared_trace.stages.second_layer_to_transparent_output =
        D3D11TwoLayerStageState::executed;
    shared_trace.stages.transparent_redraw = D3D11TwoLayerStageState::not_applicable;
    shared_trace.readbacks.base_blurred = D3D11TwoLayerReadbackState::available;
    shared_trace.readbacks.physical_c1 = D3D11TwoLayerReadbackState::not_applicable;
    shared_trace.readbacks.physical_c1_blur = D3D11TwoLayerReadbackState::not_applicable;
    shared_trace.readbacks.physical_stack_output = D3D11TwoLayerReadbackState::not_applicable;
    require(d3d11_two_layer_execution_trace_is_complete(shared_trace),
        "Shared trace must distinguish frozen-base execution from absent Physical C1");
    D3D11TwoLayerExecutionTrace rejected_trace = shared_trace;
    rejected_trace.execution_sequence = 0U;
    require(!d3d11_two_layer_execution_trace_is_complete(rejected_trace),
        "sequence zero is reserved for invalid/unpublished execution evidence");
    rejected_trace = shared_trace;
    rejected_trace.caller_sdr_attested = false;
    require(!d3d11_two_layer_execution_trace_is_complete(rejected_trace),
        "runtime evidence must include the caller's baseline-SDR attestation");
    rejected_trace = shared_trace;
    rejected_trace.resource_roles.external_sources_distinct_from_writable_targets = false;
    require(!d3d11_two_layer_execution_trace_is_complete(rejected_trace),
        "runtime evidence must reject an external source aliasing a writable target");
    rejected_trace = shared_trace;
    rejected_trace.resource_ids.physical_c2 = D3D11TwoLayerResourceId::unavailable;
    require(!d3d11_two_layer_execution_trace_is_complete(rejected_trace),
        "trace resource IDs must be complete before evidence publication");
    rejected_trace = shared_trace;
    rejected_trace.resolved_second_blur_source =
        D3D11TwoLayerResolvedSource::first_composited_blur;
    require(!d3d11_two_layer_execution_trace_is_complete(rejected_trace),
        "Shared evidence must describe the actually resolved frozen-base blur");
    shared_trace.readbacks.base_blurred = D3D11TwoLayerReadbackState::unavailable;
    require(!d3d11_two_layer_execution_trace_is_complete(shared_trace),
        "a trace must not publish before the graph-owned base blur is readable");
    shared_trace.readbacks.base_blurred = D3D11TwoLayerReadbackState::available;
    shared_trace.readbacks.physical_c1 = D3D11TwoLayerReadbackState::available;
    require(!d3d11_two_layer_execution_trace_is_complete(shared_trace),
        "Shared trace must reject a fabricated Physical C1 readback");

    D3D11TwoLayerExecutionTrace physical_trace = shared_trace;
    physical_trace.mode = LayerMode::physical_stack;
    physical_trace.resolved_second_sharp_source =
        D3D11TwoLayerResolvedSource::first_composited;
    physical_trace.resolved_second_blur_source =
        D3D11TwoLayerResolvedSource::first_composited_blur;
    physical_trace.stages.opaque_base_normalization = D3D11TwoLayerStageState::executed;
    physical_trace.stages.first_layer_to_intermediate = D3D11TwoLayerStageState::executed;
    physical_trace.stages.first_composite_blur = D3D11TwoLayerStageState::executed;
    physical_trace.stages.second_layer_to_intermediate = D3D11TwoLayerStageState::executed;
    physical_trace.stages.physical_ping_pong = D3D11TwoLayerStageState::executed;
    physical_trace.stages.transparent_redraw = D3D11TwoLayerStageState::executed;
    physical_trace.readbacks.physical_c1 = D3D11TwoLayerReadbackState::available;
    physical_trace.readbacks.physical_c1_blur = D3D11TwoLayerReadbackState::available;
    physical_trace.readbacks.physical_stack_output = D3D11TwoLayerReadbackState::available;
    require(d3d11_two_layer_execution_trace_is_complete(physical_trace),
        "Physical trace must require opaque C1, Blur(C1), ping-pong, and transparent redraw");
    physical_trace.stages.transparent_redraw = D3D11TwoLayerStageState::not_executed;
    require(!d3d11_two_layer_execution_trace_is_complete(physical_trace),
        "an incomplete Physical trace must never be publishable");

#if defined(_WIN32)
    D3D11TwoLayerGraph graph_object{};
    require(!graph_object.last_execution_trace().valid &&
            graph_object.base_blurred() == nullptr &&
            graph_object.first_composited() == nullptr &&
            graph_object.first_composited_blurred() == nullptr &&
            graph_object.physical_stack_output() == nullptr,
        "a nullable Windows graph object must expose invalid evidence before execution");
    require(!graph_object.render(
                nullptr,
                nullptr,
                {},
                {},
                nullptr,
                D3D11TwoLayerTargetColorSpace::baseline_sdr,
                LayerMode::physical_stack) &&
            !graph_object.last_execution_trace().valid &&
            graph_object.last_execution_trace().execution_sequence == 0U &&
            graph_object.base_blurred() == nullptr &&
            graph_object.first_composited() == nullptr &&
            graph_object.first_composited_blurred() == nullptr &&
            graph_object.physical_stack_output() == nullptr,
        "a failed Windows graph call must not retain a trace or readable SRV");
#endif

    std::cout
        << "PASS: D3D11 two-layer source routing plan, opaque-base, "
           "target color-space attestation, format allowlists, transactional "
           "allocation-boundary/resize models, nullable graph construction, "
           "field extent, resource-alias contracts, and typed execution trace\n";
    return EXIT_SUCCESS;
}
