#include "liquid_glass/renderer/conformance_executor.hpp"

#include "liquid_glass/validation/marker_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

using namespace liquid_glass::renderer;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

[[nodiscard]] CalibrationReadback image(
    std::uint32_t width,
    std::uint32_t height,
    float value) {
    return {
        Image(width, height, {value, value * 0.8F, value * 0.6F, 1.0F}),
        CalibrationFormat::srgb_rgba_float,
    };
}

[[nodiscard]] CalibrationReadback patterned_image(
    const CalibrationScenario& scenario,
    float seed) {
    const float base = clamp01(seed);
    const float high = clamp01(seed + 0.45F);
    const Rgba base_pixel{base, base * 0.8F, base * 0.6F, 1.0F};
    const Rgba high_pixel{high, high * 0.8F, high * 0.6F, 1.0F};
    Image pixels(scenario.width, scenario.height, base_pixel);
    switch (scenario.pattern) {
    case CalibrationPattern::vertical_edge:
        for (std::uint32_t y = 0U; y < scenario.height; ++y) {
            for (std::uint32_t x = scenario.width / 2U; x < scenario.width; ++x) {
                pixels.at(x, y) = high_pixel;
            }
        }
        break;
    case CalibrationPattern::centered_impulse:
        pixels.at(scenario.width / 2U, scenario.height / 2U) = high_pixel;
        break;
    case CalibrationPattern::rule_grid:
        for (std::uint32_t y = 0U; y < scenario.height; ++y) {
            for (std::uint32_t x = 0U; x < scenario.width; ++x) {
                if (x % scenario.feature_spacing_px == 0U ||
                    y % scenario.feature_spacing_px == 0U) {
                    pixels.at(x, y) = high_pixel;
                }
            }
        }
        break;
    case CalibrationPattern::neutral:
        break;
    }
    return {std::move(pixels), CalibrationFormat::srgb_rgba_float};
}

struct FakePlatform final {
    static constexpr std::size_t no_reserved_output_ordinal =
        std::numeric_limits<std::size_t>::max();

    std::uint64_t qpc{1000000U};
    std::uint64_t identities{1U};
    std::size_t callback_calls{};
    std::size_t reserve_static_output_ordinal{no_reserved_output_ordinal};
    std::size_t reserve_static_output_pixels{};
    std::size_t reserve_dynamic_output_ordinal{no_reserved_output_ordinal};
    std::size_t reserve_dynamic_output_pixels{};
    bool repeat_dynamic_nonce{};
    bool repeat_dynamic_nonce_nonadjacent{};
    bool repeat_dynamic_sequence_nonadjacent{};
    bool repeat_dynamic_output_nonadjacent{};
    bool corrupt_output_digest{};
    bool corrupt_route{};
    bool extra_route_event{};
    bool alias_resource_identity{};
    bool non_monotonic_qpc{};
    bool zero_qpc{};
    bool throw_clock{};
    bool throw_provider{};
    bool throw_renderer{};
    bool throw_evidence{};
    bool return_false_provider{};
    bool return_false_renderer{};
    bool return_false_evidence{};
    bool fail_provider_midway{};
    bool fail_renderer_midway{};
    bool omit_required_readback{};
    bool omit_evidence_resource{};
    bool invalid_provider_marker{};
    bool invalid_provider_freshness{};
    bool invalid_provider_digest{};

    [[nodiscard]] ConformanceExecutorOptions options(
        bool dynamic,
        ConformanceRouting routing) {
        ConformanceExecutorOptions options{};
        options.qpc_frequency = 1000000U;
        options.execute_dynamic_schedule = dynamic;
        options.requested_routing = routing;
        options.provenance = {
            "test-source",
            "test-graph",
            "test-shader",
            false,
        };
        options.clock = [this]() {
            ++callback_calls;
            if (throw_clock) {
                throw std::runtime_error{"clock callback failure"};
            }
            if (zero_qpc) {
                return std::uint64_t{};
            }
            return non_monotonic_qpc ? qpc : qpc += 16000U;
        };
        options.provider = [this](
            const ConformanceExecutionRequest& request,
            ConformanceProviderFrame& frame) {
            ++callback_calls;
            if (throw_provider) {
                throw std::runtime_error{"provider callback failure"};
            }
            if (return_false_provider) {
                return false;
            }
            if (fail_provider_midway && !request.is_dynamic() && request.ordinal == 3U) {
                return false;
            }
            const std::uint32_t width = request.is_dynamic()
                ? request.dynamic_frame->renderer_input.target_width_px
                : request.case_contract.scenario.width;
            const std::uint32_t height = request.is_dynamic()
                ? request.dynamic_frame->renderer_input.target_height_px
                : request.case_contract.scenario.height;
            const std::uint32_t serial = request.is_dynamic()
                ? static_cast<std::uint32_t>(request.ordinal + 1000U)
                : static_cast<std::uint32_t>(request.ordinal + 1U);
            const auto sharp = image(width, height, 0.15F);
            std::uint32_t nonce = serial;
            if (repeat_dynamic_nonce && request.is_dynamic() && request.ordinal > 0U) {
                nonce = 1000U;
            } else if (repeat_dynamic_nonce_nonadjacent && request.is_dynamic() &&
                       request.ordinal >= 2U) {
                nonce = request.ordinal % 2U == 0U ? 1000U : 1001U;
            }
            std::uint64_t content_sequence = serial;
            if (repeat_dynamic_sequence_nonadjacent && request.is_dynamic() &&
                request.ordinal >= 2U) {
                content_sequence = request.ordinal % 2U == 0U ? 1000U : 1001U;
            }
            frame = {};
            frame.sharp = sharp;
            frame.sharp_digest = digest_calibration_readback(frame.sharp);
            frame.nonce = nonce;
            frame.content_sequence = content_sequence;
            frame.marker_schema_version =
                liquid_glass::validation::marker_protocol::schema_version;
            frame.freshness = ConformanceFreshness::content;
            if (invalid_provider_marker) {
                frame.marker_schema_version = 0U;
            }
            if (invalid_provider_freshness) {
                frame.freshness = ConformanceFreshness::none;
            }
            if (invalid_provider_digest) {
                frame.sharp_digest ^= 1U;
            }
            return true;
        };
        options.renderer = [this](
            const ConformanceExecutionRequest& request,
            const ConformanceProviderFrame& provider,
            ConformanceRenderResult& result) {
            ++callback_calls;
            if (throw_renderer) {
                throw std::runtime_error{"renderer callback failure"};
            }
            if (return_false_renderer) {
                return false;
            }
            if (fail_renderer_midway && request.is_dynamic() && request.ordinal == 10U) {
                return false;
            }
            const std::uint32_t width = request.is_dynamic()
                ? request.dynamic_frame->renderer_input.target_width_px
                : request.case_contract.scenario.width;
            const std::uint32_t height = request.is_dynamic()
                ? request.dynamic_frame->renderer_input.target_height_px
                : request.case_contract.scenario.height;
            std::uint32_t output_ordinal = request.is_dynamic()
                ? request.dynamic_frame->frame_ordinal
                : static_cast<std::uint32_t>(request.ordinal);
            if (repeat_dynamic_output_nonadjacent && request.is_dynamic() &&
                request.ordinal >= 2U && request.ordinal % 2U == 0U) {
                output_ordinal = 0U;
            }
            const float seed =
                0.2F + static_cast<float>(output_ordinal) * 0.001F;
            auto output_scenario = request.case_contract.scenario;
            if (request.is_dynamic()) {
                output_scenario.width = width;
                output_scenario.height = height;
            }
            const auto output = patterned_image(output_scenario, seed);
            result = {};
            result.output = output;
            result.readbacks.reserve(request.case_contract.evidence.required_readbacks.size());
            result.output_digest = corrupt_output_digest
                ? 1U
                : digest_calibration_readback(result.output);
            const auto reserve_ordinal = request.is_dynamic()
                ? reserve_dynamic_output_ordinal
                : reserve_static_output_ordinal;
            const auto reserve_pixels = request.is_dynamic()
                ? reserve_dynamic_output_pixels
                : reserve_static_output_pixels;
            if (request.ordinal == reserve_ordinal && reserve_pixels != 0U) {
                result.output.pixels.reserve(reserve_pixels);
            }
            for (const auto role : request.case_contract.evidence.required_readbacks) {
                if (omit_required_readback && role == ConformanceResourceRole::final_output) {
                    continue;
                }
                result.readbacks.emplace_back();
                auto& resource = result.readbacks.back();
                resource.role = role;
                if (role == ConformanceResourceRole::frozen_base) {
                    resource.readback = provider.sharp;
                } else if (role == ConformanceResourceRole::final_output) {
                    resource.readback = output;
                } else {
                    resource.readback = image(
                        width,
                        height,
                        seed + static_cast<float>(role) * 0.01F);
                }
                resource.digest = digest_calibration_readback(resource.readback);
            }
            return true;
        };
        options.evidence = [this](
            const ConformanceEvidenceRequest& request,
            ConformanceExecutionEvidence& evidence) {
            ++callback_calls;
            if (throw_evidence) {
                throw std::runtime_error{"evidence callback failure"};
            }
            if (return_false_evidence) {
                return false;
            }
            const auto& execution = request.execution;
            const auto& contract = execution.case_contract;
            evidence = {};
            evidence.case_id = contract.case_id;
            evidence.routing = contract.routing;
            evidence.freshness = request.provider.freshness;
            evidence.provider_nonce = request.provider.nonce;
            evidence.provider_content_sequence = request.provider.content_sequence;
            evidence.provider_qpc_ticks = execution.qpc_ticks;
            evidence.graph_revision = "test-graph";
            evidence.shader_revision = "test-shader";
            evidence.source_revision = "test-source";
            if (contract.routing == ConformanceRouting::physical_stack) {
                evidence.route_trace = {
                    {0U, ConformanceResourceRole::frozen_base,
                        ConformanceResourceRole::frozen_base_blur,
                        corrupt_route ? ConformanceResourceRole::final_output
                                      : ConformanceResourceRole::physical_c1,
                        0U},
                    {1U, ConformanceResourceRole::physical_c1,
                        ConformanceResourceRole::physical_c1_blur,
                        ConformanceResourceRole::final_output, 1U},
                };
            } else {
                evidence.route_trace = {
                    {0U, ConformanceResourceRole::frozen_base,
                        ConformanceResourceRole::frozen_base_blur,
                        ConformanceResourceRole::final_output, 0U},
                    {1U, ConformanceResourceRole::frozen_base,
                        ConformanceResourceRole::frozen_base_blur,
                        ConformanceResourceRole::final_output, 1U},
                };
            }
            if (extra_route_event) {
                evidence.route_trace.push_back({
                    2U,
                    ConformanceResourceRole::frozen_base,
                    ConformanceResourceRole::frozen_base_blur,
                    ConformanceResourceRole::final_output,
                    2U,
                });
            }
            for (const auto& readback : request.render.readbacks) {
                evidence.resources.push_back({
                    readback.role,
                    alias_resource_identity ? 1U : identities++,
                    readback.digest,
                    ConformanceStorageFormat::rgba16_float,
                    ConformanceTransferFunction::srgb,
                    ConformanceColorSpace::baseline_sdr,
                });
            }
            if (omit_evidence_resource && !evidence.resources.empty()) {
                evidence.resources.pop_back();
            }
            return true;
        };
        return options;
    }
};

struct ThrowingCopyClock final {
    const bool* throw_on_copy{};

    explicit ThrowingCopyClock(const bool* flag) noexcept
        : throw_on_copy(flag) {}

    ThrowingCopyClock(const ThrowingCopyClock& other)
        : throw_on_copy(other.throw_on_copy) {
        if (throw_on_copy != nullptr && *throw_on_copy) {
            throw std::runtime_error{"options copy failure"};
        }
    }

    ThrowingCopyClock(ThrowingCopyClock&&) noexcept = default;
    ThrowingCopyClock& operator=(const ThrowingCopyClock&) = default;
    ThrowingCopyClock& operator=(ThrowingCopyClock&&) noexcept = default;

    [[nodiscard]] std::uint64_t operator()() const noexcept {
        return 1U;
    }
};

void test_route_and_dynamic_execution(ConformanceRouting routing) {
    FakePlatform fake{};
    const auto plan = make_conformance_execution_plan(routing);
    const auto result = execute_conformance_plan(plan, fake.options(true, routing));
    if (result.status != ConformanceExecutionStatus::completed) {
        std::cerr << "route=" << static_cast<unsigned>(routing)
                  << " reason=" << result.reason << '\n';
    }
    require(result.status == ConformanceExecutionStatus::completed,
        "valid fake platform must complete the requested route");
    require(result.candidate_eligible && result.cases.size() == 34U,
        "executor must execute every frozen case");
    require(result.dynamic_frames.size() == conformance_dynamic_frame_count,
        "executor must execute the complete 75-frame dynamic schedule");
    require(result.dynamic_metric.requirement ==
            CalibrationRequirement::lg_r5_dynamic_response,
        "dynamic result must remain a raw LG-R5 candidate metric");
    for (const auto status : result.formal_gates) {
        require(status == ConformanceFormalGateStatus::not_run,
            "executor must never synthesize a formal LG gate decision");
    }
}

void test_digest_stability() {
    auto readback = image(512U, 320U, 0.31F);
    const auto first = digest_calibration_readback(readback);
    const auto second = digest_calibration_readback(readback);
    require(first != 0U && first == second,
        "digest must be stable for repeated reads of the same payload");
    auto copy = readback;
    require(digest_calibration_readback(copy) == first,
        "digest must survive a value copy without depending on storage identity");
    copy.pixels.at(0U, 0U).r += 0.01F;
    require(digest_calibration_readback(copy) != first,
        "digest must change when a pixel payload changes");
}

void expect_status(
    const ConformanceExecutionPlan& plan,
    ConformanceExecutorOptions options,
    ConformanceExecutionStatus expected,
    const char* message) {
    const auto result = execute_conformance_plan(plan, std::move(options));
    require(result.status == expected, message);
}

template <typename Configure>
void expect_first_callback_failure(
    const ConformanceExecutionPlan& plan,
    Configure&& configure,
    const char* message) {
    FakePlatform fake{};
    configure(fake);
    const auto result = execute_conformance_plan(
        plan,
        fake.options(false, ConformanceRouting::physical_stack));
    require(result.status == ConformanceExecutionStatus::failed, message);
    require(result.cases.empty(), "a first-callback failure must not publish partial cases");
}

void test_retention_and_payload_limits() {
    const auto physical = make_conformance_execution_plan(ConformanceRouting::physical_stack);

    FakePlatform compact_fake{};
    const auto compact = execute_conformance_plan(
        physical,
        compact_fake.options(false, ConformanceRouting::physical_stack));
    require(compact.completed() && !compact.outputs_retained &&
            compact.retained_output_bytes == 0U && compact.cases.size() == 34U &&
            compact.cases.front().output.pixels.empty(),
        "compact execution must release static output pixel payloads");

    FakePlatform retained_fake{};
    auto retained_options = retained_fake.options(false, ConformanceRouting::physical_stack);
    retained_options.retain_output_images = true;
    const auto retained = execute_conformance_plan(physical, std::move(retained_options));
    if (!retained.completed() || retained.retained_output_bytes != retained.estimated_output_bytes) {
        std::cerr << "retention reason=" << retained.reason
                  << " actual_bytes=" << retained.retained_output_bytes
                  << " estimated_bytes=" << retained.estimated_output_bytes << '\n';
    }
    require(retained.completed() && retained.outputs_retained &&
            retained.retained_output_bytes == retained.estimated_output_bytes &&
            retained.retained_output_bytes != 0U &&
            !retained.cases.front().output.pixels.empty(),
        "explicit retention mode must publish bounded static output payloads");

    FakePlatform low_limit_fake{};
    auto low_limit_options = low_limit_fake.options(false, ConformanceRouting::physical_stack);
    low_limit_options.retain_output_images = true;
    low_limit_options.max_retained_output_bytes = 1U;
    const auto low_limit = execute_conformance_plan(physical, std::move(low_limit_options));
    require(low_limit.status == ConformanceExecutionStatus::blocked &&
            low_limit_fake.callback_calls == 0U,
        "a retention limit below the preflight estimate must block before callbacks");

    FakePlatform high_limit_fake{};
    auto high_limit_options = high_limit_fake.options(false, ConformanceRouting::physical_stack);
    high_limit_options.retain_output_images = true;
    high_limit_options.max_retained_output_bytes =
        conformance_executor_hard_max_retained_output_bytes + 1U;
    const auto high_limit = execute_conformance_plan(physical, std::move(high_limit_options));
    require(high_limit.status == ConformanceExecutionStatus::blocked &&
            high_limit_fake.callback_calls == 0U,
        "a retention limit above the hard maximum must block before callbacks");

    const auto static_pixel_count = static_cast<std::size_t>(
        physical.cases.front().scenario.width) *
        static_cast<std::size_t>(physical.cases.front().scenario.height);
    constexpr std::size_t reserved_extra_pixels = 32U;

    FakePlatform capacity_fake{};
    capacity_fake.reserve_static_output_ordinal = 0U;
    capacity_fake.reserve_static_output_pixels =
        static_pixel_count + reserved_extra_pixels;
    auto capacity_options = capacity_fake.options(false, ConformanceRouting::physical_stack);
    capacity_options.retain_output_images = true;
    const auto capacity_result = execute_conformance_plan(
        physical, std::move(capacity_options));
    require(capacity_result.completed() && capacity_result.outputs_retained &&
            capacity_result.retained_output_bytes >=
                capacity_result.estimated_output_bytes +
                    reserved_extra_pixels * sizeof(Rgba),
        "retained output accounting must include vector capacity, not only logical pixels");

    // The executor must account for the capacity observed in this execution.
    // A second run cannot be required to reproduce implementation-defined
    // allocator capacity exactly, even with the same reserve request.

    FakePlatform actual_limit_fake{};
    actual_limit_fake.reserve_static_output_ordinal = 0U;
    actual_limit_fake.reserve_static_output_pixels =
        static_pixel_count + reserved_extra_pixels;
    auto actual_limit_options = actual_limit_fake.options(
        false, ConformanceRouting::physical_stack);
    actual_limit_options.retain_output_images = true;
    actual_limit_options.max_retained_output_bytes =
        capacity_result.estimated_output_bytes +
        (reserved_extra_pixels - 1U) * sizeof(Rgba);
    require(actual_limit_options.max_retained_output_bytes >
            capacity_result.estimated_output_bytes,
        "capacity overflow fixture must remain above the logical preflight estimate");
    const auto actual_limit_result = execute_conformance_plan(
        physical, std::move(actual_limit_options));
    require(actual_limit_result.status == ConformanceExecutionStatus::failed &&
            actual_limit_result.cases.empty() &&
            actual_limit_result.dynamic_frames.empty() &&
            actual_limit_result.candidate_metrics.empty() &&
            actual_limit_result.dynamic_metric.measurements.empty() &&
            !actual_limit_result.outputs_retained &&
            actual_limit_result.retained_output_bytes == 0U,
        "actual retained capacity above the limit must fail and clear the result transactionally");

    const auto dynamic_pixel_count = static_cast<std::size_t>(
        physical.dynamic_frame_schedule.front().renderer_input.target_width_px) *
        static_cast<std::size_t>(
            physical.dynamic_frame_schedule.front().renderer_input.target_height_px);
    FakePlatform baseline_dynamic_fake{};
    auto baseline_dynamic_options = baseline_dynamic_fake.options(
        true, ConformanceRouting::physical_stack);
    baseline_dynamic_options.retain_output_images = true;
    const auto baseline_dynamic = execute_conformance_plan(
        physical, std::move(baseline_dynamic_options));
    if (!baseline_dynamic.completed()) {
        std::cerr << "dynamic retention reason=" << baseline_dynamic.reason
                  << " estimated_bytes=" << baseline_dynamic.estimated_output_bytes
                  << " retained_bytes=" << baseline_dynamic.retained_output_bytes << '\n';
    }
    require(baseline_dynamic.completed() && baseline_dynamic.outputs_retained,
        "dynamic capacity fixture requires a valid retained baseline");

    FakePlatform combined_limit_fake{};
    combined_limit_fake.reserve_static_output_ordinal = 0U;
    combined_limit_fake.reserve_static_output_pixels =
        static_pixel_count + reserved_extra_pixels;
    combined_limit_fake.reserve_dynamic_output_ordinal = 0U;
    combined_limit_fake.reserve_dynamic_output_pixels =
        dynamic_pixel_count + reserved_extra_pixels;
    auto combined_limit_options = combined_limit_fake.options(
        true, ConformanceRouting::physical_stack);
    combined_limit_options.retain_output_images = true;
    combined_limit_options.max_retained_output_bytes =
        baseline_dynamic.estimated_output_bytes +
        (2U * reserved_extra_pixels - 1U) * sizeof(Rgba);
    require(combined_limit_options.max_retained_output_bytes >
            baseline_dynamic.estimated_output_bytes,
        "combined capacity overflow fixture must remain above the logical preflight estimate");
    const auto combined_limit_result = execute_conformance_plan(
        physical, std::move(combined_limit_options));
    require(combined_limit_result.status == ConformanceExecutionStatus::failed &&
            combined_limit_result.cases.empty() &&
            combined_limit_result.dynamic_frames.empty() &&
            combined_limit_result.candidate_metrics.empty() &&
            combined_limit_result.dynamic_metric.measurements.empty() &&
            !combined_limit_result.outputs_retained &&
            combined_limit_result.retained_output_bytes == 0U,
        "static and dynamic retained capacity must share one bounded transactional budget");
}

void test_exact_payload_and_callback_failures() {
    const auto physical = make_conformance_execution_plan(ConformanceRouting::physical_stack);

    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.zero_qpc = true; },
        "a zero QPC callback result must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.return_false_provider = true; },
        "a provider callback returning false must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.return_false_renderer = true; },
        "a renderer callback returning false must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.return_false_evidence = true; },
        "an evidence callback returning false must fail closed");

    // A pixel payload shorter or longer than its image's dimensions can no longer be built
    // (Image keeps them equal; renderer_tests checks it), so it is not a callback case here.
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.omit_required_readback = true; },
        "an omitted required readback must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.omit_evidence_resource = true; },
        "an omitted evidence resource must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.invalid_provider_marker = true; },
        "an invalid provider marker schema must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.invalid_provider_freshness = true; },
        "missing provider freshness must fail closed");
    expect_first_callback_failure(
        physical,
        [](FakePlatform& fake) { fake.invalid_provider_digest = true; },
        "a provider digest mismatch must fail closed");
}

void test_transactional_failure_cleanup() {
    const auto physical = make_conformance_execution_plan(ConformanceRouting::physical_stack);

    FakePlatform static_failure{};
    static_failure.fail_provider_midway = true;
    const auto static_result = execute_conformance_plan(
        physical,
        static_failure.options(false, ConformanceRouting::physical_stack));
    require(static_result.status == ConformanceExecutionStatus::failed &&
            static_result.cases.empty() && static_result.dynamic_frames.empty() &&
            static_result.candidate_metrics.empty() && !static_result.outputs_retained &&
            static_result.retained_output_bytes == 0U,
        "a mid-plan provider failure must publish no partial static result");

    FakePlatform dynamic_failure{};
    dynamic_failure.fail_renderer_midway = true;
    const auto dynamic_result = execute_conformance_plan(
        physical,
        dynamic_failure.options(true, ConformanceRouting::physical_stack));
    require(dynamic_result.status == ConformanceExecutionStatus::failed &&
            dynamic_result.cases.empty() && dynamic_result.dynamic_frames.empty() &&
            dynamic_result.candidate_metrics.empty() && !dynamic_result.outputs_retained &&
            dynamic_result.retained_output_bytes == 0U &&
            dynamic_result.dynamic_metric.eligibility == MetricEligibility::not_run &&
            dynamic_result.dynamic_metric.measurements.empty(),
        "a mid-schedule renderer failure must publish no partial dynamic result");
}

void test_fail_closed() {
    const auto physical = make_conformance_execution_plan(ConformanceRouting::physical_stack);

    FakePlatform missing{};
    auto missing_options = missing.options(false, ConformanceRouting::physical_stack);
    missing_options.renderer = {};
    expect_status(physical, std::move(missing_options), ConformanceExecutionStatus::blocked,
        "missing renderer callback must block execution");

    FakePlatform wrong_route{};
    expect_status(physical, wrong_route.options(false, ConformanceRouting::shared_backdrop),
        ConformanceExecutionStatus::failed,
        "requested route mismatch must fail closed");

    FakePlatform dirty{};
    auto dirty_options = dirty.options(false, ConformanceRouting::physical_stack);
    dirty_options.provenance.source_dirty = true;
    expect_status(physical, std::move(dirty_options), ConformanceExecutionStatus::blocked,
        "dirty source provenance must block execution");

    FakePlatform non_monotonic{};
    non_monotonic.non_monotonic_qpc = true;
    expect_status(physical, non_monotonic.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "non-monotonic QPC evidence must fail closed");

    FakePlatform extra_route{};
    extra_route.extra_route_event = true;
    expect_status(physical, extra_route.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "extra route event must fail closed");

    FakePlatform aliased_resource{};
    aliased_resource.alias_resource_identity = true;
    expect_status(physical, aliased_resource.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "aliased resource identities must fail closed");

    FakePlatform bad_nonce{};
    bad_nonce.repeat_dynamic_nonce = true;
    expect_status(physical, bad_nonce.options(true, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "repeated dynamic nonce must fail closed");

    FakePlatform nonadjacent_nonce{};
    nonadjacent_nonce.repeat_dynamic_nonce_nonadjacent = true;
    expect_status(physical, nonadjacent_nonce.options(true, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "non-adjacent repeated dynamic nonce must fail closed");

    FakePlatform nonadjacent_sequence{};
    nonadjacent_sequence.repeat_dynamic_sequence_nonadjacent = true;
    expect_status(physical, nonadjacent_sequence.options(true, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "non-adjacent repeated dynamic content sequence must fail closed");

    FakePlatform nonadjacent_output{};
    nonadjacent_output.repeat_dynamic_output_nonadjacent = true;
    expect_status(physical, nonadjacent_output.options(true, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "non-adjacent repeated dynamic output must fail closed");

    FakePlatform bad_digest{};
    bad_digest.corrupt_output_digest = true;
    expect_status(physical, bad_digest.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "digest mismatch must fail closed");

    FakePlatform bad_route{};
    bad_route.corrupt_route = true;
    expect_status(physical, bad_route.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "wrong route trace must fail closed");

    auto damaged_schedule = physical;
    damaged_schedule.dynamic_frame_schedule[0U].renderer_input_digest ^= 1U;
    FakePlatform damaged_schedule_fake{};
    expect_status(
        damaged_schedule,
        damaged_schedule_fake.options(true, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::not_run,
        "tampered dynamic schedule must be rejected before execution");

    FakePlatform clock_exception{};
    clock_exception.throw_clock = true;
    expect_status(physical, clock_exception.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "clock callback exceptions must fail closed");

    FakePlatform provider_exception{};
    provider_exception.throw_provider = true;
    expect_status(physical, provider_exception.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "provider callback exceptions must fail closed");

    FakePlatform renderer_exception{};
    renderer_exception.throw_renderer = true;
    expect_status(physical, renderer_exception.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "renderer callback exceptions must fail closed");

    FakePlatform evidence_exception{};
    evidence_exception.throw_evidence = true;
    expect_status(physical, evidence_exception.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::failed,
        "evidence callback exceptions must fail closed");

    auto malformed = physical;
    malformed.cases[0U].case_id = "physical-stack/reordered";
    FakePlatform malformed_fake{};
    expect_status(
        malformed,
        malformed_fake.options(false, ConformanceRouting::physical_stack),
        ConformanceExecutionStatus::not_run,
        "invalid frozen plan must be rejected before callbacks run");
}

void test_options_copy_failure_fails_closed() {
    const auto physical = make_conformance_execution_plan(ConformanceRouting::physical_stack);
    FakePlatform fake{};
    auto options = fake.options(false, ConformanceRouting::physical_stack);
    bool throw_on_copy = false;
    options.clock = ThrowingCopyClock{&throw_on_copy};
    throw_on_copy = true;
    const auto result = execute_conformance_plan(physical, options);
    throw_on_copy = false;
    require(result.status == ConformanceExecutionStatus::failed &&
            result.cases.empty() && result.dynamic_frames.empty() &&
            result.candidate_metrics.empty() && !result.outputs_retained &&
            result.retained_output_bytes == 0U,
        "an options copy exception must fail closed without publishing a result");
}

}  // namespace

int main() {
    test_digest_stability();
    test_route_and_dynamic_execution(ConformanceRouting::physical_stack);
    test_route_and_dynamic_execution(ConformanceRouting::shared_backdrop);
    test_fail_closed();
    test_options_copy_failure_fails_closed();
    test_retention_and_payload_limits();
    test_exact_payload_and_callback_failures();
    test_transactional_failure_cleanup();
    std::cout << "PASS: platform-independent conformance executor, two-layer routes, "
                 "75-frame schedule, provenance, digest, freshness, and fail-closed gates\n";
    return EXIT_SUCCESS;
}
