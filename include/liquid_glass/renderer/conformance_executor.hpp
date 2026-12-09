#pragma once

#include "liquid_glass/renderer/conformance.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace liquid_glass::renderer {

// Retaining every static and dynamic output is an explicit diagnostic mode.
// The bound applies to allocated pixel storage (vector capacity) only;
// route/evidence metadata is retained independently.  The default execution
// path is compact and keeps this storage at zero.
inline constexpr std::size_t conformance_executor_hard_max_retained_output_bytes =
    static_cast<std::size_t>(512ULL * 1024ULL * 1024ULL);
// Route/evidence metadata is bounded independently from pixel payloads. The
// same hard ceiling keeps callback-provided strings and vector capacities from
// accumulating without limit across the 34 static cases and 75-frame schedule.
inline constexpr std::size_t conformance_executor_hard_max_metadata_bytes =
    conformance_executor_hard_max_retained_output_bytes;

// The executor is a source-stage orchestration boundary.  It owns no D3D,
// window, Windhawk, or symbol-resolution state.  Platform adapters provide
// the callbacks below and the executor only accepts evidence that is bound to
// the frozen plan.
enum class ConformanceExecutionStatus : std::uint8_t {
    completed,
    failed,
    not_run,
    blocked,
};

// A source-stage executor never decides an LG gate.  Formal decisions belong
// to an independent review of the exact evidence package and human review.
enum class ConformanceFormalGateStatus : std::uint8_t {
    not_run,
};

struct ConformanceExecutorProvenance final {
    std::string source_revision{};
    std::string graph_revision{};
    std::string shader_revision{};
    bool source_dirty{true};
};

struct ConformanceProviderFrame final {
    CalibrationReadback sharp{};
    std::uint64_t sharp_digest{};
    std::uint32_t nonce{};
    std::uint64_t content_sequence{};
    std::uint32_t marker_schema_version{};
    ConformanceFreshness freshness{ConformanceFreshness::none};
};

struct ConformanceResourceReadback final {
    ConformanceResourceRole role{ConformanceResourceRole::final_output};
    CalibrationReadback readback{};
    std::uint64_t digest{};
};

struct ConformanceRenderResult final {
    CalibrationReadback output{};
    std::uint64_t output_digest{};
    std::vector<ConformanceResourceReadback> readbacks{};
};

struct ConformanceExecutionRequest final {
    const ConformanceExecutionCase& case_contract;
    const DynamicFrameContract* dynamic_frame{};
    std::size_t ordinal{};
    std::size_t total{};
    std::uint64_t qpc_ticks{};

    [[nodiscard]] bool is_dynamic() const noexcept {
        return dynamic_frame != nullptr;
    }
};

struct ConformanceEvidenceRequest final {
    const ConformanceExecutionRequest& execution;
    const ConformanceProviderFrame& provider;
    const ConformanceRenderResult& render;
};

// All callbacks are synchronous. A platform adapter that needs full readbacks
// or metadata for later visual review must copy/store them during the callback;
// the executor may release or move every callback-owned payload as soon as the
// callback returns. Callbacks must not retain references to the request,
// provider, renderer result, or evidence output objects.

using ConformanceClockCallback = std::function<std::uint64_t()>;
using ConformanceProviderCallback = std::function<
    bool(const ConformanceExecutionRequest&, ConformanceProviderFrame&)>;
using ConformanceRendererCallback = std::function<
    bool(
        const ConformanceExecutionRequest&,
        const ConformanceProviderFrame&,
        ConformanceRenderResult&)>;
using ConformanceEvidenceCallback = std::function<
    bool(const ConformanceEvidenceRequest&, ConformanceExecutionEvidence&)>;

struct ConformanceExecutorOptions final {
    std::uint64_t qpc_frequency{};
    bool execute_dynamic_schedule{};
    std::optional<ConformanceRouting> requested_routing{};
    ConformanceExecutorProvenance provenance{};
    ConformanceClockCallback clock{};
    ConformanceProviderCallback provider{};
    ConformanceRendererCallback renderer{};
    ConformanceEvidenceCallback evidence{};
    // Compact mode (false) is the default. When enabled, the executor moves
    // validated output images into the result after analysis, subject to the
    // checked aggregate byte limit below. Callback and retained route/evidence
    // metadata are always subject to the independent hard metadata budget.
    bool retain_output_images{false};
    std::size_t max_retained_output_bytes{
        conformance_executor_hard_max_retained_output_bytes};
};

struct ConformanceCaseExecution final {
    std::string case_id{};
    // Empty in compact mode.  When output retention is enabled this contains
    // the validated final output image for this case.
    CalibrationReadback output{};
    std::uint64_t output_digest{};
    ConformanceExecutionEvidence evidence{};
};

struct ConformanceDynamicExecution final {
    DynamicFrameSample sample{};
    ConformanceExecutionEvidence evidence{};
};

struct ConformanceExecutionResult final {
    ConformanceExecutionStatus status{ConformanceExecutionStatus::not_run};
    std::string reason{"execution not attempted"};
    ConformancePlanValidation plan_validation{};
    ConformanceRouting routing{ConformanceRouting::physical_stack};
    bool dynamic_requested{};
    bool candidate_eligible{};
    bool outputs_retained{};
    std::size_t estimated_output_bytes{};
    std::size_t retained_output_bytes{};
    // Allocated route/evidence metadata storage retained by the result. This
    // is bounded independently from pixel storage, including compact mode.
    std::size_t retained_metadata_bytes{};
    std::vector<ConformanceCaseExecution> cases{};
    std::vector<ConformanceDynamicExecution> dynamic_frames{};
    // These are raw, structurally eligible measurements only.  They are not
    // formal gate decisions and must never be promoted to PASS by this API.
    std::vector<MetricResult> candidate_metrics{};
    MetricResult dynamic_metric{
        CalibrationRequirement::lg_r5_dynamic_response,
        MetricEligibility::not_run,
        "LG-R5 candidate analysis not requested",
        {}};
    std::array<ConformanceFormalGateStatus, 5U> formal_gates{
        ConformanceFormalGateStatus::not_run,
        ConformanceFormalGateStatus::not_run,
        ConformanceFormalGateStatus::not_run,
        ConformanceFormalGateStatus::not_run,
        ConformanceFormalGateStatus::not_run};

    [[nodiscard]] bool completed() const noexcept {
        return status == ConformanceExecutionStatus::completed;
    }
};

class ConformanceExecutor final {
public:
    explicit ConformanceExecutor(ConformanceExecutorOptions options);

    [[nodiscard]] ConformanceExecutionResult execute(
        const ConformanceExecutionPlan& plan) const noexcept;

private:
    ConformanceExecutorOptions options_{};
};

[[nodiscard]] ConformanceExecutionResult execute_conformance_plan(
    const ConformanceExecutionPlan& plan,
    const ConformanceExecutorOptions& options) noexcept;

}  // namespace liquid_glass::renderer
