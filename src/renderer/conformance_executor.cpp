#include "liquid_glass/renderer/conformance_executor.hpp"

#include "liquid_glass/validation/marker_protocol.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace liquid_glass::renderer {
namespace {

constexpr std::size_t conformance_static_metric_count = 10U;

[[nodiscard]] bool checked_add_size(
    std::size_t left,
    std::size_t right,
    std::size_t& result) noexcept {
    if (right > std::numeric_limits<std::size_t>::max() - left) {
        return false;
    }
    result = left + right;
    return true;
}

[[nodiscard]] bool checked_mul_size(
    std::size_t left,
    std::size_t right,
    std::size_t& result) noexcept {
    if (left != 0U && right > std::numeric_limits<std::size_t>::max() / left) {
        return false;
    }
    result = left * right;
    return true;
}

[[nodiscard]] bool image_payload_bytes(
    std::uint32_t width,
    std::uint32_t height,
    std::size_t& result) noexcept {
    std::size_t pixel_count{};
    return checked_mul_size(
               static_cast<std::size_t>(width),
               static_cast<std::size_t>(height),
               pixel_count) &&
        checked_mul_size(pixel_count, sizeof(Rgba), result);
}

[[nodiscard]] bool readback_payload_bytes(
    const CalibrationReadback& readback,
    std::size_t& result) noexcept {
    return checked_mul_size(readback.pixels.pixels().size(), sizeof(Rgba), result);
}

[[nodiscard]] bool readback_storage_bytes(
    const CalibrationReadback& readback,
    std::size_t& result) noexcept {
    return checked_mul_size(readback.pixels.capacity(), sizeof(Rgba), result);
}

[[nodiscard]] bool string_storage_bytes(
    const std::string& value,
    std::size_t& result) noexcept {
    return checked_mul_size(value.capacity(), sizeof(std::string::value_type), result);
}

template <typename T>
[[nodiscard]] bool vector_storage_bytes(
    const std::vector<T>& values,
    std::size_t& result) noexcept {
    return checked_mul_size(values.capacity(), sizeof(T), result);
}

[[nodiscard]] bool add_metadata_storage(
    std::size_t& total,
    std::size_t bytes) noexcept {
    return checked_add_size(total, bytes, total) &&
        total <= conformance_executor_hard_max_metadata_bytes;
}

[[nodiscard]] bool evidence_metadata_bytes(
    const ConformanceExecutionEvidence& evidence,
    std::size_t& result) noexcept {
    result = 0U;
    std::size_t bytes{};
    return string_storage_bytes(evidence.case_id, bytes) &&
        add_metadata_storage(result, bytes) &&
        vector_storage_bytes(evidence.route_trace, bytes) &&
        add_metadata_storage(result, bytes) &&
        vector_storage_bytes(evidence.resources, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(evidence.graph_revision, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(evidence.shader_revision, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(evidence.source_revision, bytes) &&
        add_metadata_storage(result, bytes);
}

[[nodiscard]] bool render_metadata_bytes(
    const ConformanceRenderResult& render,
    std::size_t& result) noexcept {
    return vector_storage_bytes(render.readbacks, result) &&
        result <= conformance_executor_hard_max_metadata_bytes;
}

[[nodiscard]] bool dynamic_sample_metadata_bytes(
    const DynamicFrameSample& sample,
    std::size_t& result) noexcept {
    result = 0U;
    std::size_t bytes{};
    return string_storage_bytes(sample.case_id, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(sample.comparison_group_id, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(sample.analysis_sequence_id, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(sample.graph_revision, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(sample.shader_revision, bytes) &&
        add_metadata_storage(result, bytes) &&
        string_storage_bytes(sample.source_revision, bytes) &&
        add_metadata_storage(result, bytes);
}

[[nodiscard]] bool case_execution_metadata_bytes(
    const ConformanceCaseExecution& execution,
    std::size_t& result) noexcept {
    result = 0U;
    std::size_t bytes{};
    std::size_t evidence_bytes{};
    return string_storage_bytes(execution.case_id, bytes) &&
        add_metadata_storage(result, bytes) &&
        evidence_metadata_bytes(execution.evidence, evidence_bytes) &&
        add_metadata_storage(result, evidence_bytes) &&
        result <= conformance_executor_hard_max_metadata_bytes;
}

[[nodiscard]] bool dynamic_execution_metadata_bytes(
    const ConformanceDynamicExecution& execution,
    std::size_t& result) noexcept {
    result = 0U;
    std::size_t sample_bytes{};
    std::size_t evidence_bytes{};
    return dynamic_sample_metadata_bytes(execution.sample, sample_bytes) &&
        add_metadata_storage(result, sample_bytes) &&
        evidence_metadata_bytes(execution.evidence, evidence_bytes) &&
        add_metadata_storage(result, evidence_bytes) &&
        result <= conformance_executor_hard_max_metadata_bytes;
}

[[nodiscard]] bool add_retained_output_storage(
    const CalibrationReadback& readback,
    std::size_t configured_limit,
    std::size_t& total) noexcept {
    std::size_t storage_bytes{};
    std::size_t candidate_total{};
    if (!readback_storage_bytes(readback, storage_bytes) ||
        !checked_add_size(total, storage_bytes, candidate_total) ||
        candidate_total > configured_limit ||
        candidate_total > conformance_executor_hard_max_retained_output_bytes) {
        return false;
    }
    total = candidate_total;
    return true;
}

[[nodiscard]] bool estimate_output_payload_bytes(
    const ConformanceExecutionPlan& plan,
    bool include_dynamic,
    std::size_t& result) noexcept {
    result = 0U;
    for (const auto& item : plan.cases) {
        std::size_t image_bytes{};
        if (!image_payload_bytes(item.scenario.width, item.scenario.height, image_bytes) ||
            !checked_add_size(result, image_bytes, result)) {
            return false;
        }
    }
    if (!include_dynamic) {
        return true;
    }
    for (const auto& frame : plan.dynamic_frame_schedule) {
        std::size_t image_bytes{};
        if (!image_payload_bytes(
                frame.renderer_input.target_width_px,
                frame.renderer_input.target_height_px,
                image_bytes) ||
            !checked_add_size(result, image_bytes, result)) {
            return false;
        }
    }
    return true;
}

void release_readback_payload(CalibrationReadback& readback) noexcept {
    readback = {};
}

template <typename T>
void release_vector_storage(std::vector<T>& values) noexcept {
    std::vector<T>{}.swap(values);
}

[[nodiscard]] bool valid_calibration_format(CalibrationFormat format) noexcept {
    return format == CalibrationFormat::linear_rgba_float ||
        format == CalibrationFormat::srgb_rgba_float;
}

[[nodiscard]] bool finite_readback(const CalibrationReadback& readback) noexcept {
    if (!valid_calibration_format(readback.format) || readback.pixels.empty()) {
        return false;
    }
    for (const Rgba& pixel : readback.pixels.pixels()) {
        if (!std::isfinite(pixel.r) || !std::isfinite(pixel.g) ||
            !std::isfinite(pixel.b) || !std::isfinite(pixel.a) ||
            pixel.r < 0.0F || pixel.r > 1.0F || pixel.g < 0.0F || pixel.g > 1.0F ||
            pixel.b < 0.0F || pixel.b > 1.0F || pixel.a < 0.0F || pixel.a > 1.0F) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool known_resource_role(ConformanceResourceRole role) noexcept {
    switch (role) {
    case ConformanceResourceRole::frozen_base:
    case ConformanceResourceRole::frozen_base_blur:
    case ConformanceResourceRole::physical_c1:
    case ConformanceResourceRole::physical_c1_blur:
    case ConformanceResourceRole::final_output:
        return true;
    }
    return false;
}

[[nodiscard]] bool known_storage_format(ConformanceStorageFormat format) noexcept {
    switch (format) {
    case ConformanceStorageFormat::rgba16_float:
    case ConformanceStorageFormat::bgra8_unorm:
    case ConformanceStorageFormat::rgba8_unorm:
        return true;
    case ConformanceStorageFormat::unknown:
        return false;
    }
    return false;
}

[[nodiscard]] bool known_transfer(ConformanceTransferFunction transfer) noexcept {
    return transfer == ConformanceTransferFunction::linear ||
        transfer == ConformanceTransferFunction::srgb;
}

[[nodiscard]] bool known_color_space(ConformanceColorSpace color_space) noexcept {
    return color_space == ConformanceColorSpace::baseline_sdr ||
        color_space == ConformanceColorSpace::extended_linear;
}

[[nodiscard]] std::uint32_t expected_width(
    const ConformanceExecutionRequest& request) noexcept {
    return request.is_dynamic()
        ? request.dynamic_frame->renderer_input.target_width_px
        : request.case_contract.scenario.width;
}

[[nodiscard]] std::uint32_t expected_height(
    const ConformanceExecutionRequest& request) noexcept {
    return request.is_dynamic()
        ? request.dynamic_frame->renderer_input.target_height_px
        : request.case_contract.scenario.height;
}

[[nodiscard]] bool expected_readback_shape(
    const CalibrationReadback& readback,
    const ConformanceExecutionRequest& request,
    std::size_t& expected_pixel_count) noexcept {
    if (!valid_calibration_format(readback.format) || readback.pixels.empty() ||
        readback.format != request.case_contract.expected_readback_format ||
        readback.pixels.width() != expected_width(request) ||
        readback.pixels.height() != expected_height(request)) {
        return false;
    }
    if (!checked_mul_size(
            static_cast<std::size_t>(expected_width(request)),
            static_cast<std::size_t>(expected_height(request)),
            expected_pixel_count)) {
        return false;
    }
    return readback.pixels.pixels().size() == expected_pixel_count;
}

[[nodiscard]] bool expected_readback(
    const CalibrationReadback& readback,
    const ConformanceExecutionRequest& request) noexcept {
    // Reject malformed dimensions before any full-image finite scan or digest
    // work.  This keeps a hostile/accidental oversized callback payload from
    // turning validation into an unbounded linear pass.
    std::size_t expected_pixel_count{};
    if (!expected_readback_shape(readback, request, expected_pixel_count)) {
        return false;
    }
    return finite_readback(readback);
}

[[nodiscard]] bool callback_payload_within_limit(
    const ConformanceProviderFrame& provider,
    const ConformanceRenderResult& render,
    const ConformanceExecutionRequest& request,
    std::string& reason);

[[nodiscard]] const ConformanceResourceReadback* find_readback(
    const std::vector<ConformanceResourceReadback>& readbacks,
    ConformanceResourceRole role) noexcept {
    const auto found = std::ranges::find_if(
        readbacks,
        [role](const auto& item) { return item.role == role; });
    return found == readbacks.end() ? nullptr : &*found;
}

[[nodiscard]] bool route_event_is_valid(
    const ConformanceRouteEvent& event,
    std::uint32_t expected_ordinal) noexcept {
    return event.ordinal == expected_ordinal && event.layer_index < 2U &&
        known_resource_role(event.sharp_source) &&
        known_resource_role(event.blur_source) &&
        known_resource_role(event.output);
}

[[nodiscard]] bool route_trace_matches(
    const ConformanceExecutionEvidence& evidence,
    ConformanceRouting routing) noexcept {
    if (evidence.route_trace.size() != 2U) {
        return false;
    }
    for (std::size_t index = 0U; index < evidence.route_trace.size(); ++index) {
        if (!route_event_is_valid(
                evidence.route_trace[index],
                static_cast<std::uint32_t>(index))) {
            return false;
        }
        if (evidence.route_trace[index].layer_index != index) {
            return false;
        }
    }

    bool first_layer_seen = false;
    bool second_layer_seen = false;
    for (const auto& event : evidence.route_trace) {
        if (routing == ConformanceRouting::physical_stack) {
            if (event.layer_index == 0U &&
                event.sharp_source == ConformanceResourceRole::frozen_base &&
                event.blur_source == ConformanceResourceRole::frozen_base_blur &&
                event.output == ConformanceResourceRole::physical_c1) {
                first_layer_seen = true;
            }
            if (event.layer_index == 1U &&
                event.sharp_source == ConformanceResourceRole::physical_c1 &&
                event.blur_source == ConformanceResourceRole::physical_c1_blur &&
                event.output == ConformanceResourceRole::final_output) {
                second_layer_seen = true;
            }
            // Physical evidence must not silently route the second layer from
            // the frozen base or publish a fabricated shared-only trace.
            if (event.layer_index == 1U &&
                (event.sharp_source == ConformanceResourceRole::frozen_base ||
                 event.blur_source == ConformanceResourceRole::frozen_base_blur)) {
                return false;
            }
        } else if (routing == ConformanceRouting::shared_backdrop) {
            if ((event.layer_index == 0U || event.layer_index == 1U) &&
                event.sharp_source == ConformanceResourceRole::frozen_base &&
                event.blur_source == ConformanceResourceRole::frozen_base_blur &&
                event.output == ConformanceResourceRole::final_output) {
                if (event.layer_index == 0U) {
                    first_layer_seen = true;
                } else {
                    second_layer_seen = true;
                }
            }
            if (event.sharp_source == ConformanceResourceRole::physical_c1 ||
                event.sharp_source == ConformanceResourceRole::physical_c1_blur ||
                event.blur_source == ConformanceResourceRole::physical_c1 ||
                event.blur_source == ConformanceResourceRole::physical_c1_blur ||
                event.output == ConformanceResourceRole::physical_c1 ||
                event.output == ConformanceResourceRole::physical_c1_blur) {
                return false;
            }
        }
    }
    return first_layer_seen && second_layer_seen;
}

[[nodiscard]] bool resource_roles_are_exact(
    const ConformanceExecutionCase& contract,
    const ConformanceRenderResult& render,
    const ConformanceExecutionEvidence& evidence,
    const ConformanceExecutionRequest& request,
    std::uint64_t provider_sharp_digest,
    std::string& reason) {
    const auto& required = contract.evidence.required_readbacks;
    if (evidence.resources.size() != required.size() ||
        render.readbacks.size() != required.size()) {
        reason = "required resource/readback count is incomplete";
        return false;
    }

    std::vector<ConformanceResourceRole> seen{};
    seen.reserve(required.size());
    for (std::size_t index = 0U; index < required.size(); ++index) {
        const ConformanceResourceRole expected_role = required[index];
        const auto& attestation = evidence.resources[index];
        if (attestation.role != expected_role || !known_resource_role(attestation.role)) {
            reason = "resource attestation order or role does not match the plan";
            return false;
        }
        if (std::ranges::find(seen, attestation.role) != seen.end()) {
            reason = "duplicate resource attestation";
            return false;
        }
        seen.push_back(attestation.role);

        const auto& readback = render.readbacks[index];
        // The reason is intentionally descriptive for source-stage diagnosis;
        // it never promotes this evidence to a gate decision.
        if (readback.role != expected_role || !expected_readback(readback.readback, request)) {
            reason = "resource readback is missing, malformed, or digest-mismatched (role=" +
                std::to_string(static_cast<unsigned>(expected_role)) + ", declared=" +
                std::to_string(readback.digest) + ", actual=deferred, readback_role=" +
                std::to_string(static_cast<unsigned>(readback.role)) + ", ordinal=" +
                std::to_string(request.ordinal) + ", dynamic=" +
                (request.is_dynamic() ? "1" : "0") + ")";
            return false;
        }
        const std::uint64_t actual_digest = digest_calibration_readback(readback.readback);
        if (readback.digest == 0U || readback.digest != actual_digest) {
            reason = "resource readback is missing, malformed, or digest-mismatched (role=" +
                std::to_string(static_cast<unsigned>(expected_role)) + ", declared=" +
                std::to_string(readback.digest) + ", actual=" +
                std::to_string(actual_digest) + ", readback_role=" +
                std::to_string(static_cast<unsigned>(readback.role)) + ", ordinal=" +
                std::to_string(request.ordinal) + ", dynamic=" +
                (request.is_dynamic() ? "1" : "0") + ")";
            return false;
        }
        if (attestation.resource_identity == 0U ||
            attestation.readback_digest == 0U ||
            attestation.readback_digest != readback.digest ||
            !known_storage_format(attestation.storage_format) ||
            !known_transfer(attestation.transfer) ||
            !known_color_space(attestation.color_space)) {
            reason = "resource attestation is incomplete or does not bind its readback";
            return false;
        }
        const ConformanceTransferFunction expected_transfer =
            readback.readback.format == CalibrationFormat::linear_rgba_float
            ? ConformanceTransferFunction::linear
            : ConformanceTransferFunction::srgb;
        if (attestation.transfer != expected_transfer) {
            reason = "resource transfer-function attestation mismatches readback format";
            return false;
        }
        for (const auto prior : evidence.resources | std::views::take(index)) {
            if (prior.resource_identity == attestation.resource_identity) {
                reason = "resource identities alias across required roles";
                return false;
            }
        }
    }

    const auto* final_readback = find_readback(render.readbacks, ConformanceResourceRole::final_output);
    if (final_readback == nullptr || final_readback->digest != render.output_digest) {
        reason = "final-output resource does not bind renderer output";
        return false;
    }
    const auto* base_readback = find_readback(render.readbacks, ConformanceResourceRole::frozen_base);
    if (base_readback == nullptr || base_readback->digest != provider_sharp_digest) {
        reason = "frozen-base readback is not bound to provider frame";
        return false;
    }
    return true;
}

[[nodiscard]] bool dynamic_contract_matches_case(
    const DynamicFrameContract& frame,
    const ConformanceExecutionCase& item) noexcept {
    return frame.case_id == item.case_id && frame.comparison_group_id ==
            item.comparison_group_id && frame.analysis_sequence_id ==
            item.analysis_sequence_id && frame.routing == item.routing &&
        frame.phase == item.phase && frame.stimulus == item.stimulus &&
        frame.renderer_input_digest != 0U &&
        frame.renderer_input_digest == digest_resolved_renderer_input(frame.renderer_input);
}

[[nodiscard]] bool provider_frame_valid(
    const ConformanceProviderFrame& provider,
    const ConformanceExecutionRequest& request,
    std::string& reason) {
    if (provider.freshness != ConformanceFreshness::content ||
        provider.nonce == 0U || provider.content_sequence == 0U) {
        reason = "provider frame is missing content freshness, nonce, or sequence";
        return false;
    }
    if (provider.marker_schema_version != validation::marker_protocol::schema_version) {
        reason = "provider marker schema is missing or incompatible";
        return false;
    }
    std::size_t provider_payload_bytes{};
    std::size_t provider_storage_bytes{};
    if (!expected_readback_shape(provider.sharp, request, provider_payload_bytes) ||
        !readback_payload_bytes(provider.sharp, provider_payload_bytes) ||
        !readback_storage_bytes(provider.sharp, provider_storage_bytes) ||
        provider_storage_bytes > conformance_executor_hard_max_retained_output_bytes) {
        reason = "provider payload is malformed or exceeds the callback byte limit";
        return false;
    }
    if (!expected_readback(provider.sharp, request) || provider.sharp_digest == 0U ||
        provider.sharp_digest != digest_calibration_readback(provider.sharp)) {
        reason = "provider sharp frame is malformed or digest-mismatched (ordinal=" +
            std::to_string(request.ordinal) + ", dynamic=" +
            (request.is_dynamic() ? "1" : "0") + ")";
        return false;
    }
    return true;
}

[[nodiscard]] bool render_result_valid(
    const ConformanceRenderResult& render,
    const ConformanceProviderFrame& provider,
    const ConformanceExecutionRequest& request,
    std::string& reason) {
    if (!callback_payload_within_limit(provider, render, request, reason)) {
        return false;
    }
    std::size_t render_metadata{};
    if (!render_metadata_bytes(render, render_metadata)) {
        reason = "renderer metadata exceeds the callback safety limit";
        return false;
    }
    std::size_t expected_output_pixels{};
    const bool output_shape = expected_readback_shape(
        render.output, request, expected_output_pixels);
    const bool output_finite = output_shape && finite_readback(render.output);
    const std::uint64_t actual_output_digest =
        digest_calibration_readback(render.output);
    if (!output_finite || render.output_digest == 0U ||
        render.output_digest != actual_output_digest) {
        reason = "renderer output is malformed or digest-mismatched (declared=" +
            std::to_string(render.output_digest) + ", actual=" +
            std::to_string(actual_output_digest) + ", ordinal=" +
            std::to_string(request.ordinal) + ", dynamic=" +
            (request.is_dynamic() ? "1" : "0") + ", format=" +
            std::to_string(static_cast<unsigned>(render.output.format)) +
            ", width=" + std::to_string(render.output.pixels.width()) +
            ", height=" + std::to_string(render.output.pixels.height()) +
            ", pixels=" + std::to_string(render.output.pixels.pixels().size()) +
            ", expected_pixels=" + std::to_string(expected_output_pixels) +
            ", finite=" + (output_finite ? "1" : "0") + ")";
        return false;
    }
    if (render.readbacks.empty()) {
        reason = "renderer returned no required resource readbacks";
        return false;
    }
    bool saw_base = false;
    bool saw_output = false;
    for (std::size_t index = 0U; index < render.readbacks.size(); ++index) {
        const auto& readback = render.readbacks[index];
        if (!known_resource_role(readback.role)) {
            reason = "renderer resource readback has an unknown role";
            return false;
        }
        if (!expected_readback(readback.readback, request)) {
            reason = "renderer resource readback format, dimensions, or pixels are invalid";
            return false;
        }
        const std::uint64_t actual_digest = digest_calibration_readback(readback.readback);
        if (readback.digest == 0U || readback.digest != actual_digest) {
            reason = "renderer resource readback digest is malformed or mismatched (role=" +
                std::to_string(static_cast<unsigned>(readback.role)) + ", declared=" +
                std::to_string(readback.digest) + ", actual=" +
                std::to_string(actual_digest) + ", ordinal=" +
                std::to_string(request.ordinal) + ", dynamic=" +
                (request.is_dynamic() ? "1" : "0") + ")";
            return false;
        }
        for (const auto& prior : render.readbacks | std::views::take(index)) {
            if (prior.role == readback.role) {
                reason = "renderer returned duplicate resource roles";
                return false;
            }
        }
        if (readback.role == ConformanceResourceRole::frozen_base) {
            saw_base = true;
            if (readback.digest != provider.sharp_digest) {
                reason = "renderer frozen-base readback does not bind provider frame";
                return false;
            }
        }
        if (readback.role == ConformanceResourceRole::final_output) {
            saw_output = true;
            if (readback.digest != render.output_digest) {
                reason = "renderer final-output readback does not bind output";
                return false;
            }
        }
    }
    if (!saw_base || !saw_output) {
        reason = "renderer omitted frozen-base or final-output readback";
        return false;
    }
    return true;
}

[[nodiscard]] bool evidence_valid(
    const ConformanceEvidenceRequest& request,
    const ConformanceExecutionEvidence& evidence,
    std::uint64_t provider_sharp_digest,
    const ConformanceExecutorProvenance& provenance,
    std::string& reason) {
    const auto& execution = request.execution;
    const auto& contract = execution.case_contract;
    std::size_t metadata_bytes{};
    if (!evidence_metadata_bytes(evidence, metadata_bytes)) {
        reason = "route evidence metadata exceeds the callback safety limit";
        return false;
    }
    if (evidence.case_id != contract.case_id || evidence.routing != contract.routing) {
        reason = "route evidence identifies the wrong case or routing";
        return false;
    }
    if (evidence.freshness != ConformanceFreshness::content ||
        evidence.provider_nonce != request.provider.nonce ||
        evidence.provider_content_sequence != request.provider.content_sequence ||
        evidence.provider_qpc_ticks != execution.qpc_ticks) {
        reason = "route evidence is stale or does not bind provider/QPC provenance";
        return false;
    }
    if (evidence.graph_revision.empty() || evidence.shader_revision.empty() ||
        evidence.source_revision.empty() || evidence.graph_revision != provenance.graph_revision ||
        evidence.shader_revision != provenance.shader_revision ||
        evidence.source_revision != provenance.source_revision) {
        reason = "route evidence source/graph/shader revision mismatches provenance";
        return false;
    }
    if (!route_trace_matches(evidence, contract.routing)) {
        reason = "route trace is missing, reordered, or uses the wrong layer topology";
        return false;
    }
    return resource_roles_are_exact(
        contract,
        request.render,
        evidence,
        execution,
        provider_sharp_digest,
        reason);
}

[[nodiscard]] const ConformanceExecutionCase* case_for_dynamic_frame(
    const ConformanceExecutionPlan& plan,
    const DynamicFrameContract& frame) noexcept {
    const auto found = std::ranges::find_if(
        plan.cases,
        [&frame](const auto& item) { return item.case_id == frame.case_id; });
    if (found == plan.cases.end()) {
        return nullptr;
    }
    return &*found;
}

[[nodiscard]] bool add_callback_payload_bytes(
    std::size_t& total,
    std::size_t bytes) noexcept {
    return checked_add_size(total, bytes, total) &&
        total <= conformance_executor_hard_max_retained_output_bytes;
}

[[nodiscard]] bool expected_callback_payload_within_limit(
    std::uint32_t width,
    std::uint32_t height,
    std::size_t required_readback_count) noexcept {
    std::size_t image_bytes{};
    if (!image_payload_bytes(width, height, image_bytes)) {
        return false;
    }
    std::size_t callback_image_count{};
    if (!checked_add_size(required_readback_count, 2U, callback_image_count)) {
        return false;
    }
    std::size_t callback_bytes{};
    return checked_mul_size(image_bytes, callback_image_count, callback_bytes) &&
        callback_bytes <= conformance_executor_hard_max_retained_output_bytes;
}

[[nodiscard]] bool expected_plan_callback_payload_within_limit(
    const ConformanceExecutionPlan& plan,
    bool include_dynamic) noexcept {
    for (const auto& item : plan.cases) {
        if (!expected_callback_payload_within_limit(
                item.scenario.width,
                item.scenario.height,
                item.evidence.required_readbacks.size())) {
            return false;
        }
    }
    if (!include_dynamic) {
        return true;
    }
    for (const auto& frame : plan.dynamic_frame_schedule) {
        const auto* item = case_for_dynamic_frame(plan, frame);
        if (item == nullptr ||
            !expected_callback_payload_within_limit(
                frame.renderer_input.target_width_px,
                frame.renderer_input.target_height_px,
                item->evidence.required_readbacks.size())) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool callback_payload_within_limit(
    const ConformanceProviderFrame& provider,
    const ConformanceRenderResult& render,
    const ConformanceExecutionRequest& request,
    std::string& reason) {
    const auto& required = request.case_contract.evidence.required_readbacks;
    if (render.readbacks.size() != required.size()) {
        reason = "renderer returned a readback count different from the frozen plan";
        return false;
    }

    std::size_t total_bytes{};
    std::size_t payload_bytes{};
    std::size_t storage_bytes{};
    if (!expected_readback_shape(provider.sharp, request, payload_bytes) ||
        !readback_payload_bytes(provider.sharp, payload_bytes) ||
        !readback_storage_bytes(provider.sharp, storage_bytes) ||
        !add_callback_payload_bytes(total_bytes, storage_bytes)) {
        reason = "provider payload is malformed or exceeds the callback byte limit";
        return false;
    }
    if (!expected_readback_shape(render.output, request, payload_bytes) ||
        !readback_payload_bytes(render.output, payload_bytes) ||
        !readback_storage_bytes(render.output, storage_bytes) ||
        !add_callback_payload_bytes(total_bytes, storage_bytes)) {
        reason = "renderer output payload is malformed or exceeds the callback byte limit";
        return false;
    }
    for (std::size_t index = 0U; index < render.readbacks.size(); ++index) {
        const auto& readback = render.readbacks[index];
        if (readback.role != required[index] || !known_resource_role(readback.role)) {
            reason = "renderer readback roles do not match the frozen plan";
            return false;
        }
        if (!expected_readback_shape(readback.readback, request, payload_bytes) ||
            !readback_payload_bytes(readback.readback, payload_bytes) ||
            !readback_storage_bytes(readback.readback, storage_bytes) ||
            !add_callback_payload_bytes(total_bytes, storage_bytes)) {
            reason = "renderer readback payload is malformed or exceeds the callback byte limit";
            return false;
        }
    }
    return true;
}

void clear_result_output_payloads(ConformanceExecutionResult& result) noexcept {
    for (auto& item : result.cases) {
        release_readback_payload(item.output);
    }
    for (auto& item : result.dynamic_frames) {
        release_readback_payload(item.sample.output);
    }
    result.outputs_retained = false;
    result.retained_output_bytes = 0U;
    result.retained_metadata_bytes = 0U;
}

void clear_published_results(ConformanceExecutionResult& result) noexcept {
    clear_result_output_payloads(result);
    release_vector_storage(result.cases);
    release_vector_storage(result.dynamic_frames);
    release_vector_storage(result.candidate_metrics);
    release_vector_storage(result.dynamic_metric.measurements);
    result.dynamic_metric.requirement = CalibrationRequirement::lg_r5_dynamic_response;
    result.dynamic_metric.eligibility = MetricEligibility::not_run;
    result.dynamic_metric.reason.clear();
}

void set_failure(
    ConformanceExecutionResult& result,
    ConformanceExecutionStatus status,
    std::string_view reason) noexcept {
    result.status = status;
    try {
        result.reason.assign(reason);
    } catch (...) {
        // Keep this recovery path allocation-free. The status and payload
        // cleanup below still communicate the fail-closed outcome.
        result.reason.clear();
    }
    result.candidate_eligible = false;
    clear_published_results(result);
}

void set_callback_failure(
    ConformanceExecutionResult& result,
    ConformanceExecutionStatus status,
    std::string_view fallback) {
    const std::string detail = result.reason;
    if (!detail.empty() && detail != "execution not attempted") {
        set_failure(result, status, detail);
    } else {
        set_failure(result, status, fallback);
    }
}

[[nodiscard]] bool invoke_clock(
    const ConformanceClockCallback& callback,
    std::uint64_t& ticks) noexcept {
    try {
        ticks = callback();
        return true;
    } catch (...) {
        return false;
    }
}

[[nodiscard]] bool invoke_provider(
    const ConformanceProviderCallback& callback,
    const ConformanceExecutionRequest& request,
    ConformanceProviderFrame& frame) noexcept {
    try {
        return callback(request, frame);
    } catch (...) {
        frame = {};
        return false;
    }
}

[[nodiscard]] bool invoke_renderer(
    const ConformanceRendererCallback& callback,
    const ConformanceExecutionRequest& request,
    const ConformanceProviderFrame& provider,
    ConformanceRenderResult& render) noexcept {
    try {
        return callback(request, provider, render);
    } catch (...) {
        render = {};
        return false;
    }
}

[[nodiscard]] bool invoke_evidence(
    const ConformanceEvidenceCallback& callback,
    const ConformanceEvidenceRequest& request,
    ConformanceExecutionEvidence& evidence) noexcept {
    try {
        return callback(request, evidence);
    } catch (...) {
        evidence = {};
        return false;
    }
}

[[nodiscard]] bool append_candidate_metrics(
    const ConformanceExecutionPlan& plan,
    std::span<const CalibrationReadback> outputs,
    ConformanceExecutionResult& result) {
    if (result.cases.size() != plan.cases.size() || outputs.size() != plan.cases.size()) {
        return false;
    }
    const auto metric_pair = [&outputs, &result](
        std::size_t first,
        std::size_t second,
        CalibrationRequirement requirement,
        const ConformanceExecutionPlan& source_plan) {
        const auto& scenario = source_plan.cases[first].scenario;
        const CalibrationReadback& first_output = outputs[first];
        const CalibrationReadback& second_output = outputs[second];
        switch (requirement) {
        case CalibrationRequirement::lg_r2_blur:
            result.candidate_metrics.push_back(measure_blur(
                scenario, first_output, second_output));
            break;
        case CalibrationRequirement::lg_r3_refraction:
            result.candidate_metrics.push_back(measure_refraction(
                scenario, first_output, second_output));
            break;
        case CalibrationRequirement::lg_r4_optical_edge: {
            const auto& item = source_plan.cases[first];
            SurfaceField field(item.scenario.width, item.scenario.height);
            field.rasterize(item.layers[item.measured_layer_index].geometry);
            result.candidate_metrics.push_back(measure_optical_edge(
                item.scenario,
                field,
                first_output,
                second_output));
            break;
        }
        case CalibrationRequirement::lg_r5_dynamic_response:
            break;
        }
    };

    metric_pair(0U, 1U, CalibrationRequirement::lg_r2_blur, plan);
    metric_pair(2U, 3U, CalibrationRequirement::lg_r2_blur, plan);
    metric_pair(4U, 5U, CalibrationRequirement::lg_r3_refraction, plan);
    metric_pair(4U, 6U, CalibrationRequirement::lg_r3_refraction, plan);
    for (std::size_t index = 7U; index < 19U; index += 2U) {
        metric_pair(index, index + 1U, CalibrationRequirement::lg_r4_optical_edge, plan);
    }
    return true;
}

}  // namespace

ConformanceExecutor::ConformanceExecutor(ConformanceExecutorOptions options)
    : options_(std::move(options)) {}

ConformanceExecutionResult ConformanceExecutor::execute(
    const ConformanceExecutionPlan& plan) const noexcept {
    ConformanceExecutionResult result{};
    result.routing = plan.routing;
    result.dynamic_requested = options_.execute_dynamic_schedule;

    try {
        result.plan_validation = validate_conformance_execution_plan(plan);
        if (!result.plan_validation.is_valid()) {
            set_failure(
                result,
                ConformanceExecutionStatus::not_run,
                result.plan_validation.reason);
            return result;
        }
        if (options_.requested_routing.has_value() &&
            options_.requested_routing.value() != plan.routing) {
            set_failure(
                result,
                ConformanceExecutionStatus::failed,
                "requested routing does not match the frozen plan");
            return result;
        }
        if (options_.qpc_frequency == 0U || !options_.clock || !options_.provider ||
            !options_.renderer || !options_.evidence) {
            set_failure(
                result,
                ConformanceExecutionStatus::blocked,
                "clock, provider, renderer, evidence, or QPC frequency is unavailable");
            return result;
        }
        if (options_.provenance.source_dirty || options_.provenance.source_revision.empty() ||
            options_.provenance.graph_revision.empty() ||
            options_.provenance.shader_revision.empty()) {
            set_failure(
                result,
                ConformanceExecutionStatus::blocked,
                "clean source/graph/shader provenance is required before execution");
            return result;
        }

        if (!estimate_output_payload_bytes(
                plan,
                options_.execute_dynamic_schedule,
                result.estimated_output_bytes)) {
            set_failure(
                result,
                ConformanceExecutionStatus::blocked,
                "output payload size estimate overflowed before callbacks");
            return result;
        }
        if (!expected_plan_callback_payload_within_limit(
                plan,
                options_.execute_dynamic_schedule)) {
            set_failure(
                result,
                ConformanceExecutionStatus::blocked,
                "expected provider/renderer callback payload exceeds the hard safety limit");
            return result;
        }
        if (options_.retain_output_images) {
            if (options_.max_retained_output_bytes == 0U ||
                options_.max_retained_output_bytes >
                    conformance_executor_hard_max_retained_output_bytes) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::blocked,
                    "retained output byte limit is zero or exceeds the hard safety limit");
                return result;
            }
            if (result.estimated_output_bytes > options_.max_retained_output_bytes) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::blocked,
                    "estimated retained output payload exceeds the configured byte limit");
                return result;
            }
        }

        result.cases.reserve(plan.cases.size());
        std::vector<CalibrationReadback> static_outputs{};
        static_outputs.reserve(plan.cases.size());
        std::size_t retained_output_storage_bytes{};
        std::size_t retained_metadata_bytes{};
        std::uint64_t previous_qpc{};
        bool have_qpc = false;
        for (std::size_t index = 0U; index < plan.cases.size(); ++index) {
            const auto& item = plan.cases[index];
            std::uint64_t qpc{};
            if (!invoke_clock(options_.clock, qpc) || qpc == 0U ||
                (have_qpc && qpc <= previous_qpc)) {
                set_failure(result, ConformanceExecutionStatus::failed,
                    "clock returned missing or non-monotonic QPC evidence");
                return result;
            }
            previous_qpc = qpc;
            have_qpc = true;
            const ConformanceExecutionRequest request{
                item, nullptr, index, plan.cases.size(), qpc};
            ConformanceProviderFrame provider{};
            if (!invoke_provider(options_.provider, request, provider) ||
                !provider_frame_valid(provider, request, result.reason)) {
                set_callback_failure(result, ConformanceExecutionStatus::failed,
                    "provider callback returned invalid or stale evidence");
                return result;
            }
            ConformanceRenderResult render{};
            const bool renderer_ok = invoke_renderer(options_.renderer, request, provider, render);
            if (!renderer_ok ||
                !render_result_valid(render, provider, request, result.reason)) {
                set_callback_failure(result, ConformanceExecutionStatus::failed,
                    "renderer callback returned invalid or incomplete evidence");
                return result;
            }
            const ConformanceEvidenceRequest evidence_request{request, provider, render};
            ConformanceExecutionEvidence evidence{};
            if (!invoke_evidence(options_.evidence, evidence_request, evidence) ||
                !evidence_valid(
                    evidence_request,
                    evidence,
                    provider.sharp_digest,
                    options_.provenance,
                    result.reason)) {
                set_callback_failure(result, ConformanceExecutionStatus::failed,
                    "evidence callback returned missing, stale, or mismatched evidence");
                return result;
            }
            static_outputs.push_back(std::move(render.output));
            if (options_.retain_output_images &&
                !add_retained_output_storage(
                    static_outputs.back(),
                    options_.max_retained_output_bytes,
                    retained_output_storage_bytes)) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::failed,
                    "actual retained static output storage exceeded its configured or hard limit");
                return result;
            }
            result.cases.push_back({item.case_id, {}, render.output_digest,
                std::move(evidence)});
            std::size_t case_metadata_bytes{};
            if (!case_execution_metadata_bytes(
                    result.cases.back(), case_metadata_bytes) ||
                !add_metadata_storage(retained_metadata_bytes, case_metadata_bytes)) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::failed,
                    "actual retained static metadata exceeded the hard safety limit");
                return result;
            }
        }

        if (!append_candidate_metrics(plan, static_outputs, result)) {
            set_failure(result, ConformanceExecutionStatus::failed,
                "candidate metric collection failed closed");
            return result;
        }

        // Static metrics no longer need their pixel payload in compact mode;
        // release it before the dynamic schedule starts to cap peak memory.
        if (!options_.retain_output_images) {
            release_vector_storage(static_outputs);
        }

        if (options_.execute_dynamic_schedule) {
            std::vector<ConformanceDynamicExecution> pending_dynamic{};
            pending_dynamic.reserve(plan.dynamic_frame_schedule.size());
            std::uint64_t first_dynamic_qpc{};
            std::uint64_t previous_dynamic_qpc{};
            std::uint64_t previous_sequence{};
            std::set<std::uint64_t> dynamic_sequences{};
            std::set<std::uint32_t> dynamic_nonces{};
            std::set<std::uint64_t> dynamic_output_digests{};
            for (std::size_t index = 0U; index < plan.dynamic_frame_schedule.size(); ++index) {
                const auto& contract = plan.dynamic_frame_schedule[index];
                const auto* item = case_for_dynamic_frame(plan, contract);
                if (item == nullptr || !dynamic_contract_matches_case(contract, *item)) {
                    set_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic schedule case identity or input digest mismatch");
                    return result;
                }
                std::uint64_t qpc{};
                if (!invoke_clock(options_.clock, qpc) || qpc == 0U ||
                    (have_qpc && qpc <= previous_qpc)) {
                    set_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic clock returned missing or non-monotonic QPC evidence");
                    return result;
                }
                previous_qpc = qpc;
                have_qpc = true;
                if (index == 0U) {
                    first_dynamic_qpc = qpc;
                } else if (qpc <= previous_dynamic_qpc) {
                    set_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic schedule frames are reordered or share a QPC timestamp");
                    return result;
                }
                previous_dynamic_qpc = qpc;
                const ConformanceExecutionRequest request{
                    *item, &contract, index, plan.dynamic_frame_schedule.size(), qpc};
                ConformanceProviderFrame provider{};
                if (!invoke_provider(options_.provider, request, provider) ||
                    !provider_frame_valid(provider, request, result.reason)) {
                    set_callback_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic provider callback returned invalid evidence");
                    return result;
                }
                if (provider.content_sequence <= previous_sequence ||
                    !dynamic_sequences.insert(provider.content_sequence).second ||
                    !dynamic_nonces.insert(provider.nonce).second) {
                    set_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic provider sequence or nonce is stale/repeated");
                    return result;
                }
                ConformanceRenderResult render{};
                const bool renderer_ok = invoke_renderer(
                    options_.renderer, request, provider, render);
                if (!renderer_ok ||
                    !render_result_valid(render, provider, request, result.reason)) {
                    set_callback_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic renderer callback returned invalid evidence");
                    return result;
                }
                if (!dynamic_output_digests.insert(render.output_digest).second) {
                    set_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic renderer output digest repeated (stale frame)");
                    return result;
                }
                const ConformanceEvidenceRequest evidence_request{request, provider, render};
                ConformanceExecutionEvidence evidence{};
                if (!invoke_evidence(options_.evidence, evidence_request, evidence) ||
                    !evidence_valid(
                        evidence_request,
                        evidence,
                        provider.sharp_digest,
                        options_.provenance,
                        result.reason)) {
                    set_callback_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic evidence callback returned missing or mismatched evidence");
                    return result;
                }
                DynamicFrameSample sample{};
                sample.case_id = contract.case_id;
                sample.comparison_group_id = contract.comparison_group_id;
                sample.analysis_sequence_id = contract.analysis_sequence_id;
                sample.routing = contract.routing;
                sample.phase = contract.phase;
                sample.stimulus = contract.stimulus;
                sample.frame_ordinal = contract.frame_ordinal;
                sample.phase_frame_ordinal = contract.phase_frame_ordinal;
                sample.qpc_ticks = qpc;
                sample.elapsed_us = elapsed_us_from_qpc(
                    first_dynamic_qpc, qpc, options_.qpc_frequency);
                if (sample.elapsed_us < contract.minimum_elapsed_us) {
                    set_failure(result, ConformanceExecutionStatus::failed,
                        "dynamic QPC elapsed time is earlier than the frozen schedule");
                    return result;
                }
                sample.content_sequence = provider.content_sequence;
                sample.provider_nonce = provider.nonce;
                sample.renderer_input = contract.renderer_input;
                sample.renderer_input_digest = contract.renderer_input_digest;
                sample.output_digest = render.output_digest;
                sample.marker_schema_version = provider.marker_schema_version;
                sample.graph_revision = evidence.graph_revision;
                sample.shader_revision = evidence.shader_revision;
                sample.source_revision = evidence.source_revision;
                sample.output = std::move(render.output);
                pending_dynamic.push_back({std::move(sample), std::move(evidence)});
                std::size_t dynamic_metadata_bytes{};
                if (!dynamic_execution_metadata_bytes(
                        pending_dynamic.back(), dynamic_metadata_bytes) ||
                    !add_metadata_storage(retained_metadata_bytes, dynamic_metadata_bytes)) {
                    set_failure(
                        result,
                        ConformanceExecutionStatus::failed,
                        "actual retained dynamic metadata exceeded the hard safety limit");
                    return result;
                }
                if (options_.retain_output_images &&
                    !add_retained_output_storage(
                        pending_dynamic.back().sample.output,
                        options_.max_retained_output_bytes,
                        retained_output_storage_bytes)) {
                    set_failure(
                        result,
                        ConformanceExecutionStatus::failed,
                        "actual retained dynamic output storage exceeded its configured or hard limit");
                    return result;
                }
                previous_sequence = provider.content_sequence;
            }
            if (pending_dynamic.size() != conformance_dynamic_frame_count) {
                set_failure(result, ConformanceExecutionStatus::failed,
                    "dynamic executor did not produce the complete 75-frame schedule");
                return result;
            }
            std::vector<DynamicFrameSample> samples{};
            samples.reserve(pending_dynamic.size());
            for (auto& frame : pending_dynamic) {
                samples.push_back(std::move(frame.sample));
            }
            result.dynamic_metric = measure_dynamic_response(
                plan, options_.qpc_frequency, samples);
            result.dynamic_frames.reserve(pending_dynamic.size());
            for (std::size_t index = 0U; index < pending_dynamic.size(); ++index) {
                if (!options_.retain_output_images) {
                    release_readback_payload(samples[index].output);
                }
                result.dynamic_frames.push_back({
                    std::move(samples[index]),
                    std::move(pending_dynamic[index].evidence)});
            }
        }

        std::size_t recomputed_retained_metadata_bytes{};
        for (const auto& item : result.cases) {
            std::size_t item_metadata_bytes{};
            if (!case_execution_metadata_bytes(item, item_metadata_bytes) ||
                !add_metadata_storage(recomputed_retained_metadata_bytes, item_metadata_bytes)) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::failed,
                    "recomputed retained static metadata exceeded the hard safety limit");
                return result;
            }
        }
        for (const auto& item : result.dynamic_frames) {
            std::size_t item_metadata_bytes{};
            if (!dynamic_execution_metadata_bytes(item, item_metadata_bytes) ||
                !add_metadata_storage(recomputed_retained_metadata_bytes, item_metadata_bytes)) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::failed,
                    "recomputed retained dynamic metadata exceeded the hard safety limit");
                return result;
            }
        }
        if (recomputed_retained_metadata_bytes != retained_metadata_bytes) {
            set_failure(
                result,
                ConformanceExecutionStatus::failed,
                "retained metadata accounting changed during publication");
            return result;
        }
        result.retained_metadata_bytes = recomputed_retained_metadata_bytes;

        if (options_.retain_output_images) {
            std::size_t recomputed_retained_storage_bytes{};
            for (std::size_t index = 0U; index < static_outputs.size(); ++index) {
                result.cases[index].output = std::move(static_outputs[index]);
                if (!add_retained_output_storage(
                        result.cases[index].output,
                        options_.max_retained_output_bytes,
                        recomputed_retained_storage_bytes)) {
                    set_failure(
                        result,
                        ConformanceExecutionStatus::failed,
                        "recomputed retained static output storage exceeded its configured or hard limit");
                    return result;
                }
            }
            for (const auto& item : result.dynamic_frames) {
                if (!add_retained_output_storage(
                        item.sample.output,
                        options_.max_retained_output_bytes,
                        recomputed_retained_storage_bytes)) {
                    set_failure(
                        result,
                        ConformanceExecutionStatus::failed,
                        "recomputed retained dynamic output storage exceeded its configured or hard limit");
                    return result;
                }
            }
            if (recomputed_retained_storage_bytes != retained_output_storage_bytes) {
                set_failure(
                    result,
                    ConformanceExecutionStatus::failed,
                    "retained output storage accounting changed during publication");
                return result;
            }
            result.retained_output_bytes = recomputed_retained_storage_bytes;
            result.outputs_retained = true;
        }

        result.status = ConformanceExecutionStatus::completed;
        const bool static_metrics_eligible =
            result.candidate_metrics.size() == conformance_static_metric_count &&
            std::ranges::all_of(
                result.candidate_metrics,
                [](const MetricResult& metric) { return metric.is_eligible(); });
        const bool dynamic_metric_eligible =
            !options_.execute_dynamic_schedule || result.dynamic_metric.is_eligible();
        result.candidate_eligible = static_metrics_eligible && dynamic_metric_eligible;
        if (result.candidate_eligible) {
            result.reason = options_.execute_dynamic_schedule
                ? "34 cases and the complete 75-frame schedule executed; candidate evidence only; formal LG gates remain NOT RUN"
                : "34 cases executed; candidate evidence only; formal LG gates remain NOT RUN";
        } else {
            result.reason = options_.execute_dynamic_schedule
                ? "execution completed, but one or more raw static/dynamic candidate metrics are not eligible; formal LG gates remain NOT RUN"
                : "execution completed, but one or more raw static candidate metrics are not eligible; formal LG gates remain NOT RUN";
        }
        return result;
    } catch (...) {
        set_failure(result, ConformanceExecutionStatus::failed,
            "executor encountered an unexpected exception and failed closed");
        return result;
    }
}

ConformanceExecutionResult execute_conformance_plan(
    const ConformanceExecutionPlan& plan,
    const ConformanceExecutorOptions& options) noexcept {
    try {
        return ConformanceExecutor(options).execute(plan);
    } catch (...) {
        ConformanceExecutionResult result{};
        set_failure(result, ConformanceExecutionStatus::failed,
            "executor construction failed closed");
        return result;
    }
}

}  // namespace liquid_glass::renderer
