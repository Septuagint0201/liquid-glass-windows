#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "liquid_glass/core/material.hpp"
#include "liquid_glass/platform/windows/d3d11_backend.hpp"
#include "liquid_glass_windows_live_provenance.hpp"
#include "windows_live_support.hpp"

#if defined(LIQUID_GLASS_HAS_EMBEDDED_SHADERS)
#include "liquid_glass/platform/windows/d3d11_graph.hpp"
#include "liquid_glass/platform/windows/embedded_shaders.hpp"
#include "liquid_glass/renderer/surface_field.hpp"
#endif

#include <windows.h>
#include <bcrypt.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

#ifndef LIQUID_GLASS_BUILD_TYPE
#define LIQUID_GLASS_BUILD_TYPE "unknown"
#endif

namespace {

using Clock = std::chrono::steady_clock;
using Microsoft::WRL::ComPtr;
using liquid_glass::platform::windows::D3D11Device;
using liquid_glass::platform::windows::DesktopFrameFreshness;
using liquid_glass::platform::windows::DesktopDuplicationResult;
using liquid_glass::platform::windows::DesktopDuplicationSession;
using liquid_glass::platform::windows::DesktopOutputGeometry;
using liquid_glass::platform::windows::DirectCompositionPresenter;
using liquid_glass::platform::windows::GpuTimestampBeginResult;
using liquid_glass::platform::windows::GpuTimestampQueries;
using liquid_glass::platform::windows::GpuTimestampStatistics;
using liquid_glass::platform::windows::PresentResult;
using liquid_glass::platform::windows::PresentStatus;
namespace live_provenance = liquid_glass::harness::live_provenance;
namespace live_support = liquid_glass::harness::live_support;

constexpr std::uint32_t kDefaultDurationMs = 10'000U;
constexpr std::uint32_t kDefaultFrameLimit = 180U;
constexpr std::uint32_t kDefaultWarmupFrames = 30U;
constexpr std::uint32_t kMaximumDurationMs = 60'000U;
constexpr std::uint32_t kMaximumFrameLimit = 3'600U;
constexpr std::uint32_t kAcquireTimeoutMs = 100U;
constexpr std::uint32_t kGpuFinalDrainWallClockMs = 25U;
constexpr std::uint32_t kGpuFinalDrainAttemptLimit = 8U;
constexpr std::uint32_t kGpuFinalDrainSleepMs = 1U;

// Desktop-derived pixel publication threat model:
//
// * A stale/pointer-only duplication frame could be mistaken for the requested
//   stimulus. Each candidate is therefore bound to a pre-paint QPC and must
//   carry LastPresentTime > request QPC plus AccumulatedFrames > 0.
// * A shifted/rotated/partially occluded foreign surface could satisfy a few
//   probes. Spatially separated, oriented markers encode the same random 32-bit
//   nonce plus their expected slot, while a nonce-driven dense pattern is
//   checked across every RGB pixel. Client rectangles and adjacent z-order must
//   also remain unchanged; all of those checks apply to the exact crop.
// * The glass overlay could recursively enter Desktop Duplication. A separate
//   marker namespace is rendered at every slot, WDA_EXCLUDEFROMCAPTURE is read
//   back for every candidate, and no overlay marker may decode in that frame.
// * Straight-alpha or corrupt readback could produce invalid composition
//   evidence. The complete RGBA image must satisfy finite/range checks and
//   RGB <= A + one 8-bit LSB before any file is created.
// * A stale binary or partial write could be misattributed. Publication also
//   requires a known clean build, writes only an attested 32-bit TGA temporary,
//   then atomically publishes evidence/capture and the COMPLETE manifest last.
//
// Failure of any conjunct immediately clears the overlay and verifies
// removal of this run's desktop-derived temporary/final members. A deletion
// failure is reported as cleanup_incomplete with package-relative residual
// names, forces failure, and leaves no completion manifest or admissible LG
// PASS. These conditions authorize only a local Harness evidence artifact;
// they do not establish broader desktop or system-UI support.

std::atomic_bool stop_requested{false};

enum class RunDisposition : std::uint8_t {
    pass,
    fail,
    not_run,
    blocked,
};

[[nodiscard]] const char* state_name(RunDisposition state) noexcept {
    switch (state) {
    case RunDisposition::pass:
        return "PASS";
    case RunDisposition::fail:
        return "FAIL";
    case RunDisposition::not_run:
        return "NOT RUN";
    case RunDisposition::blocked:
        return "BLOCKED";
    }
    return "FAIL";
}

[[maybe_unused, nodiscard]] const char* present_status_name(PresentStatus status) noexcept {
    switch (status) {
    case PresentStatus::presented:
        return "presented";
    case PresentStatus::occluded:
        return "occluded";
    case PresentStatus::device_removed:
        return "device_removed";
    case PresentStatus::device_reset:
        return "device_reset";
    case PresentStatus::failure:
        return "failure";
    }
    return "failure";
}

[[maybe_unused, nodiscard]] live_support::CandidateFrameFreshness attestation_freshness(
    DesktopFrameFreshness freshness) noexcept {
    switch (freshness) {
    case DesktopFrameFreshness::content:
        return live_support::CandidateFrameFreshness::content;
    case DesktopFrameFreshness::pointer_only:
        return live_support::CandidateFrameFreshness::pointer_only;
    case DesktopFrameFreshness::none:
        return live_support::CandidateFrameFreshness::none;
    case DesktopFrameFreshness::invalid:
        return live_support::CandidateFrameFreshness::invalid;
    }
    return live_support::CandidateFrameFreshness::invalid;
}

struct Options final {
    std::filesystem::path output_dir{"captures/m1-live"};
    std::uint32_t duration_ms{kDefaultDurationMs};
    std::uint32_t frame_limit{kDefaultFrameLimit};
    std::uint32_t warmup_frames{kDefaultWarmupFrames};
    std::uint32_t output_index{};
    std::uint32_t width{960U};
    std::uint32_t height{540U};
    bool debug_layer{};
    bool output_dir_explicit{};
};

struct Check final {
    RunDisposition state{RunDisposition::not_run};
    std::string detail{"not attempted"};
};

struct Statistics final {
    std::size_t samples{};
    double median{};
    double p95{};
    double p99{};
    double maximum{};
    double mean{};
};

struct AdapterEvidence final {
    std::string description{"unknown"};
    std::uint32_t vendor_id{};
    std::uint32_t device_id{};
    std::uint64_t dedicated_video_memory{};
};

struct PairedSample final {
    std::uint32_t nonce{};
    std::uint64_t acquisition_sequence{};
    std::uint64_t content_sequence{};
    std::int64_t request_qpc{};
    std::int64_t last_present_qpc{};
    std::uint32_t accumulated_frames{};
    std::uint64_t crop_digest{};
    std::uint64_t output_digest{};
    std::size_t background_markers{};
    std::size_t overlay_markers{};
};

struct RunEvidence final {
    RunDisposition run_status{RunDisposition::not_run};
    // This source-stage runner can create candidate evidence, but an
    // independent acceptance record owns the formal LG-R1 decision.
    RunDisposition formal_lg_r1_status{RunDisposition::not_run};
    std::string stop_reason{"not started"};
    Options options{};
    DesktopOutputGeometry output{};
    live_support::PixelRect background_client{};
    live_support::PixelRect overlay_client{};
    std::uint32_t surface_left{};
    std::uint32_t surface_top{};
    std::uint32_t surface_width{};
    std::uint32_t surface_height{};
    std::uint32_t field_width{};
    std::uint32_t field_height{};
    std::uint32_t duplication_width{};
    std::uint32_t duplication_height{};
    std::uint32_t duplication_format{};
    std::uint32_t feature_level{};
    bool fp16{};
    AdapterEvidence adapter{};
    std::string os_version{"unknown"};
    std::string architecture{"unknown"};
    bool on_ac_power{};
    bool dpi_awareness_pmv2{};
    liquid_glass::core::MaterialSettings material{};
    std::uint64_t acquire_attempts{};
    std::uint64_t valid_frames{};
    std::uint64_t pointer_only_frames{};
    std::uint64_t stale_frames{};
    std::uint64_t attestation_failures{};
    std::uint64_t affinity_failures{};
    std::uint64_t overlay_leaks{};
    std::uint64_t sentinel_render_failures{};
    std::uint64_t topology_failures{};
    std::uint64_t owned_pattern_pixels{};
    std::uint64_t owned_pattern_mismatches{};
    std::uint8_t owned_pattern_maximum_error{};
    std::uint64_t wait_timeouts{};
    std::uint64_t access_lost{};
    std::uint64_t device_removed{};
    std::uint64_t device_reset{};
    std::uint64_t protected_frames{};
    std::uint64_t acquisition_failures{};
    std::uint64_t present_failures{};
    std::uint64_t cleanup_present_failures{};
    std::uint64_t graph_failures{};
    std::int32_t last_acquire_hresult{};
    std::int32_t last_present_hresult{};
    std::string last_present_status{"not_attempted"};
    std::int32_t device_removed_reason{};
    std::uint64_t first_sequence{};
    std::uint64_t last_sequence{};
    std::int64_t first_present_qpc{};
    std::int64_t last_present_qpc{};
    std::int64_t last_request_qpc{};
    std::uint64_t accumulated_provider_frames{};
    GpuTimestampStatistics gpu_queries{};
    std::uint32_t gpu_drain_attempts{};
    double gpu_drain_elapsed_ms{};
    std::int32_t gpu_last_query_hresult{};
    bool gpu_query_ring_initialized{};
    bool gpu_query_ring_failed{};
    bool gpu_drain_complete{};
    std::uint64_t capture_samples{};
    std::optional<std::uint64_t> first_static_digest{};
    std::optional<std::uint64_t> second_static_digest{};
    std::optional<std::uint64_t> final_capture_digest{};
    std::filesystem::path capture_path{};
    bool marker_attested{};
    bool alpha_checked{};
    live_support::PremultipliedAlphaReport alpha{};
    std::vector<PairedSample> paired_samples{};
    Statistics acquire_timing{};
    Statistics submission_timing{};
    Statistics present_timing{};
    Statistics gpu_timing{};
    std::map<std::string, Check> checks{};
};

[[nodiscard]] bool parse_unsigned(
    std::string_view text,
    std::uint32_t minimum,
    std::uint32_t maximum,
    std::uint32_t& output) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint64_t value{};
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return false;
        }
        value = value * 10U + static_cast<std::uint64_t>(character - '0');
        if (value > maximum) {
            return false;
        }
    }
    if (value < minimum) {
        return false;
    }
    output = static_cast<std::uint32_t>(value);
    return true;
}

void print_usage() {
    std::cout
        << "Usage: liquid_glass_windows_live [options]\n"
        << "  --output-dir PATH       relative path below ignored captures/\n"
        << "  --duration-ms N         250..60000 (default 10000)\n"
        << "  --frames N              2..3600 successful frames (default 180)\n"
        << "  --warmup-frames N       0..3599 (default 30)\n"
        << "  --output-index N        DXGI adapter output index (default 0)\n"
        << "  --width N               surface width >=112 pixels (default 960)\n"
        << "  --height N              surface height >=112 pixels (default 540)\n"
        << "  --debug-layer           request the D3D11 debug layer\n"
        << "  --help                  print this text without running\n";
}

[[nodiscard]] bool parse_options(int argc, char** argv, Options& options, bool& help) {
    help = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument{argv[index]};
        if (argument == "--help") {
            help = true;
            return true;
        }
        if (argument == "--debug-layer") {
            options.debug_layer = true;
            continue;
        }
        if (index + 1 >= argc) {
            std::cerr << "FAIL: missing value for " << argument << '\n';
            return false;
        }
        const std::string_view value{argv[++index]};
        if (argument == "--output-dir") {
            if (value.empty()) {
                return false;
            }
            options.output_dir = std::filesystem::path{std::string{value}};
            options.output_dir_explicit = true;
        } else if (argument == "--duration-ms") {
            if (!parse_unsigned(value, 250U, kMaximumDurationMs, options.duration_ms)) {
                return false;
            }
        } else if (argument == "--frames") {
            if (!parse_unsigned(value, 2U, kMaximumFrameLimit, options.frame_limit)) {
                return false;
            }
        } else if (argument == "--warmup-frames") {
            if (!parse_unsigned(value, 0U, kMaximumFrameLimit - 1U, options.warmup_frames)) {
                return false;
            }
        } else if (argument == "--output-index") {
            if (!parse_unsigned(value, 0U, 63U, options.output_index)) {
                return false;
            }
        } else if (argument == "--width") {
            if (!parse_unsigned(
                    value,
                    live_support::minimum_owned_surface_extent,
                    16'384U,
                    options.width)) {
                return false;
            }
        } else if (argument == "--height") {
            if (!parse_unsigned(
                    value,
                    live_support::minimum_owned_surface_extent,
                    16'384U,
                    options.height)) {
                return false;
            }
        } else {
            std::cerr << "FAIL: unknown option " << argument << '\n';
            return false;
        }
    }
    if (!live_support::paired_sample_budget_valid(
            options.frame_limit,
            options.warmup_frames)) {
        std::cerr << "FAIL: --frames must leave at least two frames after warm-up\n";
        return false;
    }
    return true;
}

[[nodiscard]] std::string json_escape(std::string_view value) {
    std::ostringstream output;
    for (const char raw_character : value) {
        const auto character = static_cast<unsigned char>(raw_character);
        switch (character) {
        case '"':
            output << "\\\"";
            break;
        case '\\':
            output << "\\\\";
            break;
        case '\b':
            output << "\\b";
            break;
        case '\f':
            output << "\\f";
            break;
        case '\n':
            output << "\\n";
            break;
        case '\r':
            output << "\\r";
            break;
        case '\t':
            output << "\\t";
            break;
        default:
            if (character < 0x20U) {
                output << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                       << static_cast<unsigned>(character) << std::dec;
            } else {
                output << static_cast<char>(character);
            }
        }
    }
    return output.str();
}

[[nodiscard]] std::string wide_to_utf8(std::wstring_view value) {
    if (value.empty()) {
        return {};
    }
    const int required = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (required <= 0) {
        return "unavailable";
    }
    std::string output(static_cast<std::size_t>(required), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            value.data(),
            static_cast<int>(value.size()),
            output.data(),
            required,
            nullptr,
            nullptr) != required) {
        return "unavailable";
    }
    return output;
}

[[maybe_unused, nodiscard]] Statistics summarize(std::vector<double> values) {
    Statistics result{};
    if (values.empty()) {
        return result;
    }
    std::sort(values.begin(), values.end());
    result.samples = values.size();
    const auto percentile = [&values](double fraction) {
        const double rank = std::ceil(fraction * static_cast<double>(values.size()));
        const std::size_t index = static_cast<std::size_t>(std::max(rank, 1.0)) - 1U;
        return values[std::min(index, values.size() - 1U)];
    };
    result.median = percentile(0.50);
    result.p95 = percentile(0.95);
    result.p99 = percentile(0.99);
    result.maximum = values.back();
    result.mean = std::accumulate(values.begin(), values.end(), 0.0) /
        static_cast<double>(values.size());
    return result;
}

[[nodiscard]] std::string native_architecture() {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    switch (info.wProcessorArchitecture) {
    case PROCESSOR_ARCHITECTURE_AMD64:
        return "x64";
    case PROCESSOR_ARCHITECTURE_ARM64:
        return "arm64";
    case PROCESSOR_ARCHITECTURE_INTEL:
        return "x86";
    default:
        return "unknown";
    }
}

[[maybe_unused, nodiscard]] AdapterEvidence query_adapter(ID3D11Device* device) {
    AdapterEvidence result{};
    if (device == nullptr) {
        return result;
    }
    ComPtr<IDXGIDevice> dxgi_device;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC description{};
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) ||
        FAILED(dxgi_device->GetAdapter(&adapter)) ||
        FAILED(adapter->GetDesc(&description))) {
        return result;
    }
    result.description = wide_to_utf8(description.Description);
    result.vendor_id = description.VendorId;
    result.device_id = description.DeviceId;
    result.dedicated_video_memory = static_cast<std::uint64_t>(description.DedicatedVideoMemory);
    return result;
}

void write_statistics(std::ostream& stream, const Statistics& value, std::string_view indent) {
    stream << indent << "{\"samples\":" << value.samples
           << ",\"median_ms\":" << value.median
           << ",\"p95_ms\":" << value.p95
           << ",\"p99_ms\":" << value.p99
           << ",\"max_ms\":" << value.maximum
           << ",\"mean_ms\":" << value.mean << '}';
}

[[nodiscard]] bool write_evidence(
    const RunEvidence& evidence,
    const std::filesystem::path& path) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        std::cerr << "FAIL: cannot write " << path.string() << '\n';
        return false;
    }
    const live_support::SourceProvenance provenance{
        live_provenance::source_revision,
        live_provenance::source_dirty,
    };
    stream << std::fixed << std::setprecision(6);
    stream << "{\n"
           << "  \"schema\":\"liquid-glass-m1-live-evidence/v4\",\n"
           << "  \"package_manifest\":\"manifest.json\",\n"
           << "  \"runner_status\":\"" << state_name(evidence.run_status) << "\",\n"
           << "  \"formal_lg_r1_status\":\""
           << state_name(evidence.formal_lg_r1_status) << "\",\n"
           << "  \"formal_lg_r1_detail\":\"independent acceptance review is required; "
              "runner output is candidate evidence only\",\n"
           << "  \"stop_reason\":\"" << json_escape(evidence.stop_reason) << "\",\n"
           << "  \"source\":{\"revision\":\""
           << json_escape(provenance.revision) << "\",\"known\":"
           << (live_support::revision_is_known(provenance.revision) ? "true" : "false")
           << ",\"dirty\":" << (provenance.dirty ? "true" : "false")
           << ",\"exact_build_eligible\":"
           << (live_support::exact_build_eligible(provenance) ? "true" : "false")
           << ",\"build_type\":\"" << json_escape(LIQUID_GLASS_BUILD_TYPE) << "\"},\n"
           << "  \"runtime\":{\"windows\":\"" << json_escape(evidence.os_version)
           << "\",\"architecture\":\"" << json_escape(evidence.architecture)
           << "\",\"adapter\":\"" << json_escape(evidence.adapter.description)
           << "\",\"vendor_id\":" << evidence.adapter.vendor_id
           << ",\"device_id\":" << evidence.adapter.device_id
           << ",\"dedicated_video_memory\":" << evidence.adapter.dedicated_video_memory
           << ",\"feature_level\":" << evidence.feature_level
           << ",\"fp16\":" << (evidence.fp16 ? "true" : "false")
           << ",\"ac_power\":" << (evidence.on_ac_power ? "true" : "false")
           << ",\"dpi_awareness_pmv2\":"
           << (evidence.dpi_awareness_pmv2 ? "true" : "false") << "},\n"
           << "  \"configuration\":{\"output_index\":" << evidence.options.output_index
           << ",\"duration_ms\":" << evidence.options.duration_ms
           << ",\"frame_limit\":" << evidence.options.frame_limit
           << ",\"warmup_frames\":" << evidence.options.warmup_frames
           << ",\"layer_execution\":\"single-surface prerequisite only\""
           << ",\"blur_levels\":4,\"presentation\":\"vsync\""
           << ",\"material\":{\"blur_mix\":" << evidence.material.blur_mix
           << ",\"refraction_px\":" << evidence.material.refraction_px
           << ",\"dispersion_px\":" << evidence.material.dispersion_px
           << ",\"opacity\":" << evidence.material.opacity
           << ",\"rim_strength\":" << evidence.material.rim_strength
           << ",\"specular_strength\":" << evidence.material.specular_strength
           << ",\"roughness\":" << evidence.material.roughness
           << ",\"noise_strength\":" << evidence.material.noise_strength
           << ",\"response\":" << evidence.material.response << "}},\n"
           << "  \"geometry\":{\"desktop\":{\"left\":" << evidence.output.left
           << ",\"top\":" << evidence.output.top << ",\"width\":" << evidence.output.width
           << ",\"height\":" << evidence.output.height
           << ",\"rotation\":" << evidence.output.rotation
           << ",\"duplication_texture_width\":" << evidence.duplication_width
           << ",\"duplication_texture_height\":" << evidence.duplication_height
           << ",\"duplication_texture_format\":" << evidence.duplication_format
           << "},\"surface\":{\"left\":"
           << evidence.surface_left << ",\"top\":" << evidence.surface_top
           << ",\"width\":" << evidence.surface_width << ",\"height\":"
           << evidence.surface_height << "},\"background_client\":{\"left\":"
           << evidence.background_client.left << ",\"top\":" << evidence.background_client.top
           << ",\"width\":" << evidence.background_client.width << ",\"height\":"
           << evidence.background_client.height << "},\"overlay_client\":{\"left\":"
           << evidence.overlay_client.left << ",\"top\":" << evidence.overlay_client.top
           << ",\"width\":" << evidence.overlay_client.width << ",\"height\":"
           << evidence.overlay_client.height << "},\"field\":{\"width\":" << evidence.field_width
           << ",\"height\":" << evidence.field_height << "}},\n"
           << "  \"provider\":{\"attempts\":" << evidence.acquire_attempts
           << ",\"valid_frames\":" << evidence.valid_frames
           << ",\"pointer_only_frames\":" << evidence.pointer_only_frames
           << ",\"stale_frames\":" << evidence.stale_frames
           << ",\"attestation_failures\":" << evidence.attestation_failures
           << ",\"affinity_failures\":" << evidence.affinity_failures
           << ",\"overlay_leaks\":" << evidence.overlay_leaks
           << ",\"sentinel_render_failures\":" << evidence.sentinel_render_failures
           << ",\"topology_failures\":" << evidence.topology_failures
           << ",\"owned_pattern_pixels\":" << evidence.owned_pattern_pixels
           << ",\"owned_pattern_mismatches\":" << evidence.owned_pattern_mismatches
           << ",\"owned_pattern_maximum_channel_error\":"
           << static_cast<unsigned>(evidence.owned_pattern_maximum_error)
           << ",\"wait_timeouts\":" << evidence.wait_timeouts
           << ",\"access_lost\":" << evidence.access_lost
           << ",\"device_removed\":" << evidence.device_removed
           << ",\"device_reset\":" << evidence.device_reset
           << ",\"protected_frames\":" << evidence.protected_frames
           << ",\"failures\":" << evidence.acquisition_failures
           << ",\"last_hresult\":" << evidence.last_acquire_hresult
           << ",\"first_sequence\":" << evidence.first_sequence
           << ",\"last_sequence\":" << evidence.last_sequence
           << ",\"first_present_qpc\":" << evidence.first_present_qpc
           << ",\"last_present_qpc\":" << evidence.last_present_qpc
           << ",\"last_request_qpc\":" << evidence.last_request_qpc
           << ",\"accumulated_frames\":" << evidence.accumulated_provider_frames << "},\n"
           << "  \"render\":{\"present_failures\":" << evidence.present_failures
           << ",\"cleanup_present_failures\":" << evidence.cleanup_present_failures
           << ",\"graph_failures\":" << evidence.graph_failures
           << ",\"last_present_hresult\":" << evidence.last_present_hresult
           << ",\"last_present_status\":\""
           << json_escape(evidence.last_present_status) << "\""
           << ",\"device_removed_reason\":" << evidence.device_removed_reason
           << ",\"gpu_query_ring\":{\"capacity\":"
           << liquid_glass::platform::windows::gpu_timestamp_query_ring_capacity
           << ",\"initialized\":"
           << (evidence.gpu_query_ring_initialized ? "true" : "false")
           << ",\"failed\":" << (evidence.gpu_query_ring_failed ? "true" : "false")
           << ",\"last_hresult\":" << evidence.gpu_last_query_hresult
           << ",\"submitted\":" << evidence.gpu_queries.submitted
           << ",\"pending\":" << evidence.gpu_queries.pending
           << ",\"resolved_valid\":" << evidence.gpu_queries.resolved_valid
           << ",\"disjoint\":" << evidence.gpu_queries.disjoint
           << ",\"failed_samples\":" << evidence.gpu_queries.failed
           << ",\"dropped\":" << evidence.gpu_queries.dropped
           << ",\"drain_attempts\":" << evidence.gpu_drain_attempts
           << ",\"drain_attempt_limit\":" << kGpuFinalDrainAttemptLimit
           << ",\"drain_wall_clock_limit_ms\":" << kGpuFinalDrainWallClockMs
           << ",\"drain_elapsed_ms\":" << evidence.gpu_drain_elapsed_ms
           << ",\"drain_complete\":"
           << (evidence.gpu_drain_complete ? "true" : "false") << '}'
           << ",\"timing_method\":\"frame-delayed fixed-capacity timestamp/disjoint "
              "ring; GetData(DONOTFLUSH); diagnostic only; no production or RTX 4080 baseline "
              "claim\"},\n"
           << "  \"timing\":{\n    \"acquire\":";
    write_statistics(stream, evidence.acquire_timing, "");
    stream << ",\n    \"cpu_submission\":";
    write_statistics(stream, evidence.submission_timing, "");
    stream << ",\n    \"present\":";
    write_statistics(stream, evidence.present_timing, "");
    stream << ",\n    \"gpu_graph\":";
    write_statistics(stream, evidence.gpu_timing, "");
    stream << "\n  },\n"
           << "  \"capture\":{\"samples\":" << evidence.capture_samples
           << ",\"path\":\"" << json_escape(evidence.capture_path.generic_string()) << "\"";
    if (evidence.first_static_digest.has_value()) {
        stream << ",\"first_static_digest\":\"0x" << std::hex
               << *evidence.first_static_digest << std::dec << "\"";
    }
    if (evidence.second_static_digest.has_value()) {
        stream << ",\"second_static_digest\":\"0x" << std::hex
               << *evidence.second_static_digest << std::dec << "\"";
    }
    if (evidence.final_capture_digest.has_value()) {
        stream << ",\"final_digest\":\"0x" << std::hex
               << *evidence.final_capture_digest << std::dec << "\"";
    }
    stream << ",\"marker_attested\":" << (evidence.marker_attested ? "true" : "false")
           << ",\"alpha_checked\":" << (evidence.alpha_checked ? "true" : "false")
           << ",\"alpha\":{\"valid_image\":"
           << (evidence.alpha.valid_image ? "true" : "false")
           << ",\"finite_and_in_range\":"
           << (evidence.alpha.finite_and_in_range ? "true" : "false")
           << ",\"passed\":" << (evidence.alpha.passed ? "true" : "false")
           << ",\"pixels\":" << evidence.alpha.pixels
           << ",\"violations\":" << evidence.alpha.violations
           << ",\"alpha_min\":" << static_cast<unsigned>(evidence.alpha.alpha_min)
           << ",\"alpha_max\":" << static_cast<unsigned>(evidence.alpha.alpha_max)
           << ",\"maximum_excess\":"
           << static_cast<unsigned>(evidence.alpha.maximum_excess) << "}"
           << ",\"paired_samples\":[";
    for (std::size_t index = 0; index < evidence.paired_samples.size(); ++index) {
        const auto& sample = evidence.paired_samples[index];
        stream << (index == 0U ? "" : ",")
               << "{\"nonce\":" << sample.nonce
               << ",\"acquisition_sequence\":" << sample.acquisition_sequence
               << ",\"content_sequence\":" << sample.content_sequence
               << ",\"request_qpc\":" << sample.request_qpc
               << ",\"last_present_qpc\":" << sample.last_present_qpc
               << ",\"accumulated_frames\":" << sample.accumulated_frames
               << ",\"crop_digest\":\"0x" << std::hex << sample.crop_digest
               << "\",\"output_digest\":\"0x" << sample.output_digest << std::dec << "\""
               << ",\"background_markers\":" << sample.background_markers
               << ",\"overlay_markers\":" << sample.overlay_markers << "}";
    }
    stream << "]},\n  \"checks\":{\n";
    std::size_t check_index{};
    for (const auto& [name, check] : evidence.checks) {
        stream << "    \"" << json_escape(name) << "\":{\"state\":\""
               << state_name(check.state) << "\",\"detail\":\""
               << json_escape(check.detail) << "\"}"
               << (++check_index == evidence.checks.size() ? "\n" : ",\n");
    }
    stream << "  }\n}\n";
    stream.flush();
    if (!stream.good()) {
        stream.close();
        return false;
    }
    stream.close();
    return !stream.fail();
}

[[maybe_unused]] BOOL WINAPI console_control_handler(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT) {
        stop_requested.store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}

struct PatternState final {
    std::uint32_t nonce{};
};

class ScopedPaint final {
public:
    explicit ScopedPaint(HWND window) noexcept
        : window_(window), dc_(BeginPaint(window, &paint_)) {}
    ~ScopedPaint() noexcept {
        if (dc_ != nullptr) {
            EndPaint(window_, &paint_);
        }
    }

    ScopedPaint(const ScopedPaint&) = delete;
    ScopedPaint& operator=(const ScopedPaint&) = delete;

    [[nodiscard]] HDC dc() const noexcept { return dc_; }

private:
    HWND window_{};
    PAINTSTRUCT paint_{};
    HDC dc_{};
};

void draw_background_marker_set(
    HDC dc,
    const RECT& client,
    std::uint32_t nonce) noexcept {
    if (client.right <= client.left || client.bottom <= client.top) {
        return;
    }
    const auto layout = live_support::make_marker_layout(
        static_cast<std::uint32_t>(client.right - client.left),
        static_cast<std::uint32_t>(client.bottom - client.top));
    if (!layout.valid) {
        return;
    }
    const auto zero = live_support::marker_color(live_support::MarkerPlane::background, false);
    const auto one = live_support::marker_color(live_support::MarkerPlane::background, true);
    const HBRUSH zero_brush = CreateSolidBrush(RGB(zero.red, zero.green, zero.blue));
    const HBRUSH one_brush = CreateSolidBrush(RGB(one.red, one.green, one.blue));
    if (zero_brush == nullptr || one_brush == nullptr) {
        if (zero_brush != nullptr) {
            DeleteObject(zero_brush);
        }
        if (one_brush != nullptr) {
            DeleteObject(one_brush);
        }
        return;
    }
    for (const auto& placement : layout.placements) {
        const std::uint64_t word = live_support::encode_marker_word(
            nonce,
            placement.slot,
            live_support::MarkerPlane::background);
        for (std::uint32_t bit = 0U; bit < 64U; ++bit) {
            const std::uint32_t column = bit % live_support::marker_grid_extent;
            const std::uint32_t row = bit / live_support::marker_grid_extent;
            const LONG left = static_cast<LONG>(
                placement.left + column * layout.cell_size);
            const LONG top = static_cast<LONG>(
                placement.top + row * layout.cell_size);
            const RECT cell{
                left,
                top,
                static_cast<LONG>(left + static_cast<LONG>(layout.cell_size)),
                static_cast<LONG>(top + static_cast<LONG>(layout.cell_size)),
            };
            FillRect(dc, &cell, (word & (std::uint64_t{1U} << bit)) != 0U
                ? one_brush
                : zero_brush);
        }
    }
    DeleteObject(one_brush);
    DeleteObject(zero_brush);
}

LRESULT background_window_proc_impl(
    HWND window,
    UINT message,
    WPARAM wparam,
    LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(
            window,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* state = reinterpret_cast<PatternState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_ERASEBKGND) {
        return 1;
    }
    if (message == WM_PAINT) {
        ScopedPaint paint{window};
        const HDC dc = paint.dc();
        if (dc == nullptr) {
            return 0;
        }
        RECT client{};
        GetClientRect(window, &client);
        const std::uint32_t nonce = state == nullptr ? 0U : state->nonce;
        const LONG tile = static_cast<LONG>(live_support::owned_pattern_tile_extent);
        const HBRUSH brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        for (LONG y = 0; y < client.bottom; y += tile) {
            for (LONG x = 0; x < client.right; x += tile) {
                const auto color = live_support::owned_background_color(
                    static_cast<std::uint32_t>(x),
                    static_cast<std::uint32_t>(y),
                    nonce);
                if (brush == nullptr) {
                    continue;
                }
                SetDCBrushColor(dc, RGB(color.red, color.green, color.blue));
                const RECT rectangle{
                    x,
                    y,
                    std::min(x + tile, client.right),
                    std::min(y + tile, client.bottom),
                };
                FillRect(dc, &rectangle, brush);
            }
        }
        draw_background_marker_set(dc, client, nonce);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CALLBACK background_window_proc(
    HWND window,
    UINT message,
    WPARAM wparam,
    LPARAM lparam) noexcept {
    try {
        return background_window_proc_impl(window, message, wparam, lparam);
    } catch (...) {
        stop_requested.store(true, std::memory_order_relaxed);
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

LRESULT overlay_window_proc_impl(
    HWND window,
    UINT message,
    WPARAM wparam,
    LPARAM lparam) {
    if (message == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    if (message == WM_CLOSE) {
        stop_requested.store(true, std::memory_order_relaxed);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CALLBACK overlay_window_proc(
    HWND window,
    UINT message,
    WPARAM wparam,
    LPARAM lparam) noexcept {
    try {
        return overlay_window_proc_impl(window, message, wparam, lparam);
    } catch (...) {
        stop_requested.store(true, std::memory_order_relaxed);
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

class TestWindows final {
public:
    ~TestWindows() { shutdown(); }

    [[nodiscard]] bool initialize(
        std::int32_t left,
        std::int32_t top,
        std::uint32_t width,
        std::uint32_t height) {
        shutdown();
        instance_ = GetModuleHandleW(nullptr);
        background_class_ = L"LiquidGlassM1LiveBackground";
        overlay_class_ = L"LiquidGlassM1LiveOverlay";
        WNDCLASSW background_class{};
        background_class.lpfnWndProc = background_window_proc;
        background_class.hInstance = instance_;
        background_class.lpszClassName = background_class_.c_str();
        WNDCLASSW overlay_class{};
        overlay_class.lpfnWndProc = overlay_window_proc;
        overlay_class.hInstance = instance_;
        overlay_class.lpszClassName = overlay_class_.c_str();
        if (RegisterClassW(&background_class) == 0U) {
            return false;
        }
        background_registered_ = true;
        if (RegisterClassW(&overlay_class) == 0U) {
            return false;
        }
        overlay_registered_ = true;
        constexpr DWORD background_ex_style =
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        constexpr DWORD overlay_ex_style =
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
            WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP;
        background_ = CreateWindowExW(
            background_ex_style,
            background_class_.c_str(),
            L"Liquid Glass M1 Calibration Background",
            WS_POPUP,
            left,
            top,
            static_cast<int>(width),
            static_cast<int>(height),
            nullptr,
            nullptr,
            instance_,
            &pattern_);
        overlay_ = CreateWindowExW(
            overlay_ex_style,
            overlay_class_.c_str(),
            L"Liquid Glass M1 Live Surface",
            WS_POPUP,
            left,
            top,
            static_cast<int>(width),
            static_cast<int>(height),
            nullptr,
            nullptr,
            instance_,
            nullptr);
        if (background_ == nullptr || overlay_ == nullptr) {
            return false;
        }
        ShowWindow(background_, SW_SHOWNOACTIVATE);
        UpdateWindow(background_);
        ShowWindow(overlay_, SW_SHOWNOACTIVATE);
        return true;
    }

    [[nodiscard]] bool exclude_overlay_from_capture() noexcept {
        if (overlay_ == nullptr ||
            SetWindowDisplayAffinity(overlay_, WDA_EXCLUDEFROMCAPTURE) == FALSE) {
            return false;
        }
        DWORD affinity{};
        return GetWindowDisplayAffinity(overlay_, &affinity) != FALSE &&
            affinity == WDA_EXCLUDEFROMCAPTURE;
    }

    [[nodiscard]] bool capture_exclusion_active() const noexcept {
        if (overlay_ == nullptr) {
            return false;
        }
        DWORD affinity{};
        return GetWindowDisplayAffinity(overlay_, &affinity) != FALSE &&
            affinity == WDA_EXCLUDEFROMCAPTURE;
    }

    [[nodiscard]] bool paint_nonce(std::uint32_t nonce) noexcept {
        pattern_.nonce = nonce;
        if (background_ != nullptr) {
            InvalidateRect(background_, nullptr, FALSE);
            UpdateWindow(background_);
            GdiFlush();
            return true;
        }
        return false;
    }

    [[nodiscard]] bool pump_messages() noexcept {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0U, 0U, PM_REMOVE) != FALSE) {
            if (message.message == WM_QUIT) {
                return false;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return true;
    }

    [[nodiscard]] HWND overlay() const noexcept { return overlay_; }

    [[nodiscard]] bool client_rectangles(
        live_support::PixelRect& background,
        live_support::PixelRect& overlay) const noexcept {
        return physical_client_rect(background_, background) &&
            physical_client_rect(overlay_, overlay);
    }

    [[nodiscard]] bool calibration_topology_matches(
        const live_support::PixelRect& expected_background,
        const live_support::PixelRect& expected_overlay) const noexcept {
        live_support::PixelRect background{};
        live_support::PixelRect overlay{};
        return background_ != nullptr && overlay_ != nullptr &&
            IsWindowVisible(background_) != FALSE && IsWindowVisible(overlay_) != FALSE &&
            client_rectangles(background, overlay) &&
            live_support::same_rect(background, expected_background) &&
            live_support::same_rect(overlay, expected_overlay) &&
            GetWindow(overlay_, GW_HWNDNEXT) == background_ &&
            GetWindow(background_, GW_HWNDPREV) == overlay_;
    }

    void show_overlay() noexcept {
        if (overlay_ != nullptr) {
            ShowWindow(overlay_, SW_SHOWNOACTIVATE);
        }
    }

    void hide_overlay() noexcept {
        if (overlay_ != nullptr) {
            ShowWindow(overlay_, SW_HIDE);
        }
    }

    void shutdown() noexcept {
        if (overlay_ != nullptr) {
            DestroyWindow(overlay_);
            overlay_ = nullptr;
        }
        if (background_ != nullptr) {
            DestroyWindow(background_);
            background_ = nullptr;
        }
        if (overlay_registered_) {
            UnregisterClassW(overlay_class_.c_str(), instance_);
            overlay_registered_ = false;
        }
        if (background_registered_) {
            UnregisterClassW(background_class_.c_str(), instance_);
            background_registered_ = false;
        }
    }

private:
    [[nodiscard]] static bool physical_client_rect(
        HWND window,
        live_support::PixelRect& output) noexcept {
        RECT client{};
        if (window == nullptr || GetClientRect(window, &client) == FALSE) {
            return false;
        }
        POINT top_left{client.left, client.top};
        POINT bottom_right{client.right, client.bottom};
        if (ClientToScreen(window, &top_left) == FALSE ||
            ClientToScreen(window, &bottom_right) == FALSE ||
            bottom_right.x <= top_left.x || bottom_right.y <= top_left.y) {
            return false;
        }
        output = {
            top_left.x,
            top_left.y,
            static_cast<std::uint32_t>(bottom_right.x - top_left.x),
            static_cast<std::uint32_t>(bottom_right.y - top_left.y),
        };
        return true;
    }

    HINSTANCE instance_{};
    HWND background_{};
    HWND overlay_{};
    std::wstring background_class_{};
    std::wstring overlay_class_{};
    PatternState pattern_{};
    bool background_registered_{};
    bool overlay_registered_{};
};

#if defined(LIQUID_GLASS_HAS_EMBEDDED_SHADERS)

[[nodiscard]] std::optional<std::uint32_t> generate_candidate_nonce(
    std::uint32_t previous) noexcept {
    for (std::uint32_t attempt = 0U; attempt < 8U; ++attempt) {
        std::uint32_t nonce{};
        const NTSTATUS status = BCryptGenRandom(
            nullptr,
            reinterpret_cast<PUCHAR>(&nonce),
            static_cast<ULONG>(sizeof(nonce)),
            BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        if (status >= 0 && nonce != 0U && nonce != previous) {
            return nonce;
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool draw_overlay_marker_set(
    ID3D11DeviceContext* context,
    ID3D11RenderTargetView* render_target,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t nonce) {
    if (context == nullptr || render_target == nullptr) {
        return false;
    }
    const auto layout = live_support::make_marker_layout(width, height);
    if (!layout.valid) {
        return false;
    }
    ComPtr<ID3D11DeviceContext1> context1;
    if (FAILED(context->QueryInterface(IID_PPV_ARGS(&context1)))) {
        return false;
    }
    constexpr std::array<float, 4> transparent{};
    context->ClearRenderTargetView(render_target, transparent.data());
    std::array<std::vector<D3D11_RECT>, 2> rectangles{};
    for (const auto& placement : layout.placements) {
        const std::uint64_t word = live_support::encode_marker_word(
            nonce,
            placement.slot,
            live_support::MarkerPlane::overlay);
        for (std::uint32_t bit = 0U; bit < 64U; ++bit) {
            const std::uint32_t column = bit % live_support::marker_grid_extent;
            const std::uint32_t row = bit / live_support::marker_grid_extent;
            const LONG left = static_cast<LONG>(
                placement.left + column * layout.cell_size);
            const LONG top = static_cast<LONG>(
                placement.top + row * layout.cell_size);
            rectangles[(word & (std::uint64_t{1U} << bit)) != 0U ? 1U : 0U].push_back({
                left,
                top,
                static_cast<LONG>(left + static_cast<LONG>(layout.cell_size)),
                static_cast<LONG>(top + static_cast<LONG>(layout.cell_size)),
            });
        }
    }
    for (std::size_t value = 0U; value < rectangles.size(); ++value) {
        const auto color = live_support::marker_color(
            live_support::MarkerPlane::overlay,
            value != 0U);
        const std::array<float, 4> clear_color{
            static_cast<float>(color.red) / 255.0F,
            static_cast<float>(color.green) / 255.0F,
            static_cast<float>(color.blue) / 255.0F,
            1.0F,
        };
        context1->ClearView(
            render_target,
            clear_color.data(),
            rectangles[value].data(),
            static_cast<UINT>(rectangles[value].size()));
    }
    return true;
}

class CroppedBackdrop final {
public:
    [[nodiscard]] bool update(
        ID3D11Device* device,
        ID3D11DeviceContext* context,
        ID3D11Texture2D* source,
        std::uint32_t source_left,
        std::uint32_t source_top,
        std::uint32_t width,
        std::uint32_t height) noexcept {
        if (device == nullptr || context == nullptr || source == nullptr || width == 0U ||
            height == 0U) {
            return false;
        }
        D3D11_TEXTURE2D_DESC source_description{};
        source->GetDesc(&source_description);
        if (source_left > source_description.Width || source_top > source_description.Height ||
            width > source_description.Width - source_left ||
            height > source_description.Height - source_top ||
            source_description.SampleDesc.Count != 1U) {
            return false;
        }
        if (texture_ == nullptr || width_ != width || height_ != height ||
            format_ != source_description.Format) {
            D3D11_TEXTURE2D_DESC description{};
            description.Width = width;
            description.Height = height;
            description.MipLevels = 1U;
            description.ArraySize = 1U;
            description.Format = source_description.Format;
            description.SampleDesc.Count = 1U;
            description.Usage = D3D11_USAGE_DEFAULT;
            description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
            if (FAILED(device->CreateTexture2D(&description, nullptr, &texture)) ||
                FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &view))) {
                return false;
            }
            texture_ = std::move(texture);
            view_ = std::move(view);
            width_ = width;
            height_ = height;
            format_ = source_description.Format;
        }
        const D3D11_BOX source_box{
            source_left,
            source_top,
            0U,
            source_left + width,
            source_top + height,
            1U,
        };
        context->CopySubresourceRegion(texture_.Get(), 0U, 0U, 0U, 0U, source, 0U, &source_box);
        return true;
    }

    [[nodiscard]] ID3D11ShaderResourceView* view() const noexcept { return view_.Get(); }
    [[nodiscard]] ID3D11Texture2D* texture() const noexcept { return texture_.Get(); }

private:
    ComPtr<ID3D11Texture2D> texture_{};
    ComPtr<ID3D11ShaderResourceView> view_{};
    std::uint32_t width_{};
    std::uint32_t height_{};
    DXGI_FORMAT format_{DXGI_FORMAT_UNKNOWN};
};

struct CaptureResult final {
    bool success{};
    std::uint64_t digest{};
    live_support::RgbaImage image{};
};

// A staging copy is not CPU-readable merely because CopyResource returned:
// the command is only queued at that point.  Keep the three milestones
// explicit so a future asynchronous capture path cannot accidentally Map a
// pending resource.  The ring is deliberately fixed-size; a full ring drops
// the submission instead of overwriting a GPU-pending slot.
enum class ReadbackSlotState : std::uint8_t {
    free,
    submitted,
    gpu_complete,
    failed,
};

class D3D11ReadbackRing final {
public:
    static constexpr std::size_t capacity = 3U;

    [[nodiscard]] bool initialize(
        ID3D11Device* device,
        const D3D11_TEXTURE2D_DESC& source_description) noexcept {
        if (device == nullptr || source_description.Width == 0U ||
            source_description.Height == 0U || source_description.SampleDesc.Count != 1U) {
            return false;
        }
        D3D11_TEXTURE2D_DESC staging_description = source_description;
        staging_description.Usage = D3D11_USAGE_STAGING;
        staging_description.BindFlags = 0U;
        staging_description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        staging_description.MiscFlags = 0U;
        D3D11_QUERY_DESC query_description{};
        query_description.Query = D3D11_QUERY_EVENT;
        for (auto& slot : slots_) {
            if (FAILED(device->CreateTexture2D(
                    &staging_description, nullptr, &slot.staging)) ||
                FAILED(device->CreateQuery(&query_description, &slot.completion))) {
                reset();
                return false;
            }
            slot.state = ReadbackSlotState::free;
        }
        initialized_ = true;
        return true;
    }

    void reset() noexcept {
        for (auto& slot : slots_) {
            slot.staging.Reset();
            slot.completion.Reset();
            slot.state = ReadbackSlotState::free;
        }
        initialized_ = false;
    }

    [[nodiscard]] bool submit(
        ID3D11DeviceContext* context,
        ID3D11Texture2D* source) noexcept {
        if (!initialized_ || context == nullptr || source == nullptr) {
            return false;
        }
        Slot* free_slot = nullptr;
        for (auto& slot : slots_) {
            if (slot.state == ReadbackSlotState::free) {
                free_slot = &slot;
                break;
            }
        }
        if (free_slot == nullptr) {
            return false;
        }
        // This is command submission only.  No CPU read is attempted until
        // poll() observes the event query's S_OK completion.
        context->CopyResource(free_slot->staging.Get(), source);
        context->End(free_slot->completion.Get());
        free_slot->state = ReadbackSlotState::submitted;
        // Flush submits the copy/query batch to the driver; it does not wait
        // for completion.  Completion remains solely query-driven below.
        context->Flush();
        return true;
    }

    enum class PollResult : std::uint8_t {
        pending,
        ready,
        failed,
    };

    [[nodiscard]] PollResult poll(
        ID3D11DeviceContext* context,
        std::size_t& ready_index) noexcept {
        ready_index = 0U;
        if (!initialized_ || context == nullptr) {
            return PollResult::failed;
        }
        bool pending = false;
        for (std::size_t index = 0U; index < slots_.size(); ++index) {
            auto& slot = slots_[index];
            if (slot.state != ReadbackSlotState::submitted) {
                continue;
            }
            BOOL complete = FALSE;
            const HRESULT result = context->GetData(
                slot.completion.Get(),
                &complete,
                static_cast<UINT>(sizeof(complete)),
                D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (result == S_OK && complete != FALSE) {
                slot.state = ReadbackSlotState::gpu_complete;
                ready_index = index;
                return PollResult::ready;
            }
            if (result == S_FALSE) {
                pending = true;
                continue;
            }
            slot.state = ReadbackSlotState::failed;
            return PollResult::failed;
        }
        return pending ? PollResult::pending : PollResult::failed;
    }

    [[nodiscard]] ID3D11Texture2D* staging(std::size_t index) const noexcept {
        return index < slots_.size() && slots_[index].state == ReadbackSlotState::gpu_complete
            ? slots_[index].staging.Get()
            : nullptr;
    }

    void release(std::size_t index) noexcept {
        if (index < slots_.size()) {
            slots_[index].state = ReadbackSlotState::free;
        }
    }

private:
    struct Slot final {
        ComPtr<ID3D11Texture2D> staging{};
        ComPtr<ID3D11Query> completion{};
        ReadbackSlotState state{ReadbackSlotState::free};
    };

    std::array<Slot, capacity> slots_{};
    bool initialized_{};
};

[[nodiscard]] CaptureResult capture_texture(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    ID3D11Texture2D* source) {
    CaptureResult result{};
    if (device == nullptr || context == nullptr || source == nullptr) {
        return result;
    }
    D3D11_TEXTURE2D_DESC description{};
    source->GetDesc(&description);
    const bool bgra = description.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
        description.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool rgba = description.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
        description.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if ((!bgra && !rgba) || description.SampleDesc.Count != 1U) {
        return result;
    }
    const std::uint64_t pixel_count =
        static_cast<std::uint64_t>(description.Width) * description.Height;
    if (description.Width == 0U || description.Height == 0U ||
        pixel_count > std::numeric_limits<std::size_t>::max()) {
        return result;
    }
    // Complete every potentially-throwing CPU allocation before Map. Once the
    // staging texture is mapped, the copy loop and digest are allocation-free.
    result.image.width = description.Width;
    result.image.height = description.Height;
    result.image.pixels.resize(static_cast<std::size_t>(pixel_count));
    D3D11ReadbackRing readback_ring;
    if (!readback_ring.initialize(device, description) ||
        !readback_ring.submit(context, source)) {
        return result;
    }

    // Query polling is bounded and non-flushing.  A timeout is a failed
    // readback, never permission to Map stale staging memory.
    constexpr auto timeout = std::chrono::milliseconds{1'000};
    const auto deadline = Clock::now() + timeout;
    std::size_t ready_index{};
    while (Clock::now() < deadline) {
        const auto poll_result = readback_ring.poll(context, ready_index);
        if (poll_result == D3D11ReadbackRing::PollResult::ready) {
            break;
        }
        if (poll_result == D3D11ReadbackRing::PollResult::failed) {
            return result;
        }
        std::this_thread::yield();
    }
    ID3D11Texture2D* staging = readback_ring.staging(ready_index);
    if (staging == nullptr) {
        return result;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging, 0U, D3D11_MAP_READ, 0U, &mapped))) {
        return result;
    }
    struct ScopedUnmap final {
        ID3D11DeviceContext* context{};
        ID3D11Texture2D* texture{};
        ~ScopedUnmap() noexcept {
            if (context != nullptr && texture != nullptr) {
                context->Unmap(texture, 0U);
            }
        }
    } unmap{context, staging};
    for (std::uint32_t y = 0U; y < description.Height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(mapped.pData) +
            static_cast<std::size_t>(y) * mapped.RowPitch;
        for (std::uint32_t x = 0U; x < description.Width; ++x) {
            const auto* pixel = row + static_cast<std::size_t>(x) * 4U;
            result.image.pixels[static_cast<std::size_t>(y) * description.Width + x] = bgra
                ? live_support::Rgba8{pixel[2], pixel[1], pixel[0], pixel[3]}
                : live_support::Rgba8{pixel[0], pixel[1], pixel[2], pixel[3]};
        }
    }
    readback_ring.release(ready_index);
    result.digest = live_support::rgba_digest(result.image.pixels);
    result.success = true;
    return result;
}

[[nodiscard]] CaptureResult capture_render_target(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    ID3D11RenderTargetView* render_target) {
    if (device == nullptr || context == nullptr || render_target == nullptr) {
        return {};
    }
    ComPtr<ID3D11Resource> resource;
    render_target->GetResource(&resource);
    ComPtr<ID3D11Texture2D> source;
    if (resource == nullptr || FAILED(resource.As(&source))) {
        return {};
    }
    context->OMSetRenderTargets(0U, nullptr, nullptr);
    return capture_texture(device, context, source.Get());
}

void initialize_checks(RunEvidence& evidence) {
    constexpr std::array names{
        "capture_artifact",
        "capture_feedback_exclusion",
        "desktop_duplication",
        "dpi_client_mapping",
        "direct_composition",
        "embedded_shader_graph",
        "gpu_timing",
        "lg_r1_candidate_evidence",
        "lg_r1_live_background",
        "lg_r2_blur",
        "lg_r3_refraction",
        "lg_r4_optical_edge",
        "lg_r5_dynamic_response",
        "physical_stack_multilayer",
        "renderer_device_recovery",
        "shared_backdrop_multilayer",
        "strict_m1_gate",
    };
    for (const std::string_view name : names) {
        evidence.checks.emplace(std::string{name}, Check{});
    }
}

void set_check(
    RunEvidence& evidence,
    std::string_view name,
    RunDisposition state,
    std::string detail) {
    evidence.checks[std::string{name}] = Check{state, std::move(detail)};
}

[[nodiscard]] bool poll_gpu_timing(
    GpuTimestampQueries& timing,
    ID3D11DeviceContext* context,
    RunEvidence& evidence,
    std::vector<double>& samples) {
    const auto poll = timing.poll(context);
    evidence.gpu_last_query_hresult = poll.native_result;
    for (std::size_t index = 0U; index < poll.valid_sample_count; ++index) {
        const auto& sample = poll.valid_samples[index];
        if (sample.frame_id > evidence.options.warmup_frames) {
            samples.push_back(sample.milliseconds);
        }
    }
    evidence.gpu_queries = timing.statistics();
    if (poll.fatal_error) {
        evidence.gpu_query_ring_failed = true;
        set_check(evidence, "gpu_timing", RunDisposition::fail,
            "timestamp query ring failed closed; raw HRESULT and failed/pending counts are recorded");
        return false;
    }
    return true;
}

void drain_gpu_timing(
    GpuTimestampQueries& timing,
    ID3D11DeviceContext* context,
    RunEvidence& evidence,
    std::vector<double>& samples) {
    if (!evidence.gpu_query_ring_initialized) {
        return;
    }
    const auto started = Clock::now();
    const auto deadline = started + std::chrono::milliseconds(kGpuFinalDrainWallClockMs);
    while (timing.statistics().pending != 0U &&
        evidence.gpu_drain_attempts < kGpuFinalDrainAttemptLimit &&
        Clock::now() < deadline) {
        ++evidence.gpu_drain_attempts;
        if (!poll_gpu_timing(timing, context, evidence, samples)) {
            break;
        }
        if (timing.statistics().pending == 0U) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kGpuFinalDrainSleepMs));
    }
    evidence.gpu_drain_elapsed_ms = std::chrono::duration<double, std::milli>(
        Clock::now() - started).count();
    evidence.gpu_queries = timing.statistics();
    evidence.gpu_query_ring_failed = timing.failed();
    evidence.gpu_last_query_hresult = timing.last_native_result();
    evidence.gpu_drain_complete = evidence.gpu_queries.pending == 0U &&
        !evidence.gpu_query_ring_failed;
}

[[nodiscard]] RunDisposition execute_live(RunEvidence& evidence) {
    evidence.os_version = "unknown";
    evidence.architecture = native_architecture();
    SYSTEM_POWER_STATUS power{};
    if (GetSystemPowerStatus(&power) != FALSE) {
        evidence.on_ac_power = power.ACLineStatus == 1U;
    }
    if (!evidence.dpi_awareness_pmv2) {
        evidence.stop_reason = "Per-Monitor V2 DPI awareness could not be verified";
        set_check(evidence, "dpi_client_mapping", RunDisposition::blocked,
            "physical client coordinates are not trustworthy without verified PMv2 awareness");
        return RunDisposition::blocked;
    }

    D3D11Device device;
    if (!device.initialize(evidence.options.debug_layer)) {
        evidence.stop_reason = "D3D11 hardware device unavailable";
        set_check(evidence, "embedded_shader_graph", RunDisposition::blocked,
            "D3D11 hardware device unavailable");
        return RunDisposition::blocked;
    }
    evidence.feature_level = device.capabilities().feature_level;
    evidence.fp16 = device.capabilities().fp16_render_target;
    evidence.adapter = query_adapter(device.device());

    DesktopDuplicationSession duplication;
    if (!duplication.initialize(device, evidence.options.output_index)) {
        evidence.stop_reason = "Desktop Duplication initialization failed";
        set_check(evidence, "desktop_duplication", RunDisposition::blocked,
            "selected adapter output is unavailable");
        return RunDisposition::blocked;
    }
    evidence.output = duplication.output_geometry();
    if (evidence.output.width == 0U || evidence.output.height == 0U) {
        evidence.stop_reason = "Desktop Duplication returned empty output geometry";
        set_check(evidence, "desktop_duplication", RunDisposition::fail,
            "provider metadata has zero dimensions");
        return RunDisposition::fail;
    }
    if (evidence.output.rotation != static_cast<std::uint32_t>(DXGI_MODE_ROTATION_IDENTITY)) {
        evidence.stop_reason = "rotated Desktop Duplication output is unsupported by this crop runner";
        set_check(evidence, "desktop_duplication", RunDisposition::blocked,
            "only identity output rotation has a reviewed surface-to-desktop mapping");
        return RunDisposition::blocked;
    }
    set_check(evidence, "desktop_duplication", RunDisposition::pass,
        "provider initialized; per-frame freshness is evaluated separately");

    if (evidence.options.width > evidence.output.width ||
        evidence.options.height > evidence.output.height) {
        evidence.stop_reason = "requested surface is not fully contained by the selected output";
        set_check(evidence, "dpi_client_mapping", RunDisposition::blocked,
            "surface dimensions are never clamped or scaled by the live runner");
        return RunDisposition::blocked;
    }
    evidence.surface_width = evidence.options.width;
    evidence.surface_height = evidence.options.height;
    evidence.surface_left = (evidence.output.width - evidence.surface_width) / 2U;
    evidence.surface_top = (evidence.output.height - evidence.surface_height) / 2U;

    TestWindows windows;
    const std::int32_t window_left = evidence.output.left +
        static_cast<std::int32_t>(evidence.surface_left);
    const std::int32_t window_top = evidence.output.top +
        static_cast<std::int32_t>(evidence.surface_top);
    if (!windows.initialize(
            window_left,
            window_top,
            evidence.surface_width,
            evidence.surface_height)) {
        evidence.stop_reason = "calibration/overlay windows could not be created";
        set_check(evidence, "direct_composition", RunDisposition::blocked,
            "native Harness window creation failed");
        return RunDisposition::blocked;
    }
    if (!windows.client_rectangles(evidence.background_client, evidence.overlay_client)) {
        evidence.stop_reason = "physical client rectangles could not be queried";
        set_check(evidence, "dpi_client_mapping", RunDisposition::blocked,
            "GetClientRect plus ClientToScreen failed for a Harness window");
        return RunDisposition::blocked;
    }
    const live_support::PixelRect output_rect{
        evidence.output.left,
        evidence.output.top,
        evidence.output.width,
        evidence.output.height,
    };
    const auto crop_mapping = live_support::map_matching_client_rects(
        output_rect,
        evidence.background_client,
        evidence.overlay_client,
        evidence.options.width,
        evidence.options.height);
    if (!crop_mapping.valid) {
        evidence.stop_reason = "physical client-to-output crop mapping was rejected";
        set_check(evidence, "dpi_client_mapping", RunDisposition::blocked,
            std::string{crop_mapping.reason});
        return RunDisposition::blocked;
    }
    evidence.surface_left = crop_mapping.source_left;
    evidence.surface_top = crop_mapping.source_top;
    evidence.surface_width = crop_mapping.width;
    evidence.surface_height = crop_mapping.height;
    set_check(evidence, "dpi_client_mapping", RunDisposition::pass,
        "verified PMv2 clients are identical, unscaled, and fully contained by the selected output");
    if (!windows.exclude_overlay_from_capture()) {
        evidence.stop_reason = "overlay capture exclusion unavailable";
        set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
            "WDA_EXCLUDEFROMCAPTURE failed; recursive self-capture is not allowed");
        return RunDisposition::blocked;
    }
    set_check(evidence, "capture_feedback_exclusion", RunDisposition::not_run,
        "display-affinity round trip passed; sentinel attestation pending");

    DirectCompositionPresenter presenter;
    if (!presenter.initialize(
            device,
            windows.overlay(),
            evidence.surface_width,
            evidence.surface_height) ||
        presenter.render_target() == nullptr) {
        evidence.stop_reason = "DirectComposition presenter initialization failed";
        set_check(evidence, "direct_composition", RunDisposition::blocked,
            "composition swap chain or render target unavailable");
        return RunDisposition::blocked;
    }
    set_check(evidence, "direct_composition", RunDisposition::pass,
        "PREMULTIPLIED composition swap chain and render target initialized");

    const auto marker_layout = live_support::make_marker_layout(
        evidence.surface_width,
        evidence.surface_height);
    if (!marker_layout.valid) {
        evidence.stop_reason = "surface cannot carry the required spatial nonce markers";
        set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
            std::string{marker_layout.reason});
        return RunDisposition::blocked;
    }
    set_check(evidence, "capture_feedback_exclusion", RunDisposition::not_run,
        "WDA round trip passed; multi-point per-candidate attestation pending");

    const auto shader_set = liquid_glass::platform::windows::embedded_shaders();
    liquid_glass::platform::windows::D3D11DualKawaseGraph blur_graph;
    liquid_glass::platform::windows::D3D11CompositePass composite;
    if (!blur_graph.initialize(
            device,
            {
                evidence.surface_width,
                evidence.surface_height,
                4U,
            },
            shader_set.blur) ||
        !composite.initialize(device, shader_set.composite)) {
        evidence.stop_reason = "embedded shader graph initialization failed";
        set_check(evidence, "embedded_shader_graph", RunDisposition::fail,
            "reviewed bytecode could not initialize the Dual Kawase/composite graph");
        return RunDisposition::fail;
    }

    evidence.field_width = std::min(evidence.surface_width, 512U);
    evidence.field_height = std::max(
        1U,
        static_cast<std::uint32_t>(std::lround(
            static_cast<double>(evidence.surface_height) *
            static_cast<double>(evidence.field_width) /
            static_cast<double>(evidence.surface_width))));
    liquid_glass::renderer::SurfaceField surface_field(
        evidence.field_width,
        evidence.field_height);
    liquid_glass::platform::windows::D3D11SurfaceFieldTexture field_texture;
    if (!field_texture.initialize(device, evidence.field_width, evidence.field_height)) {
        evidence.stop_reason = "GPU Surface Field texture initialization failed";
        set_check(evidence, "embedded_shader_graph", RunDisposition::fail,
            "R16G16B16A16 Surface Field texture unavailable");
        return RunDisposition::fail;
    }
    set_check(evidence, "embedded_shader_graph", RunDisposition::not_run,
        "reviewed graph initialized; live execution pending");

    GpuTimestampQueries gpu_queries;
    bool gpu_timing_enabled = gpu_queries.initialize(device);
    evidence.gpu_query_ring_initialized = gpu_timing_enabled;
    evidence.gpu_query_ring_failed = gpu_queries.failed();
    evidence.gpu_last_query_hresult = gpu_queries.last_native_result();
    evidence.gpu_queries = gpu_queries.statistics();
    if (!gpu_timing_enabled) {
        set_check(evidence, "gpu_timing", RunDisposition::blocked,
            "fixed-capacity timestamp/disjoint query-ring creation unavailable");
    }

    CroppedBackdrop cropped;
    liquid_glass::core::MaterialSettings material{};
    evidence.material = material;
    liquid_glass::renderer::SurfaceGeometry geometry{};
    geometry.shape = liquid_glass::renderer::SurfaceShape::capsule;
    geometry.width = 0.78F;
    geometry.height = 0.44F;

    std::vector<double> acquire_times;
    std::vector<double> submission_times;
    std::vector<double> present_times;
    std::vector<double> gpu_times;
    const auto started = Clock::now();
    const auto deadline = started + std::chrono::milliseconds(evidence.options.duration_ms);
    const std::uint32_t post_warmup_frames =
        evidence.options.frame_limit - evidence.options.warmup_frames;
    const std::uint32_t dynamic_start = evidence.options.warmup_frames +
        std::max(3U, post_warmup_frames / 2U);
    const std::uint32_t first_pair_index = evidence.options.warmup_frames + 1U;
    const std::uint32_t second_pair_index = evidence.options.warmup_frames + 2U;
    bool fatal_failure{};
    bool fatal_blocked{};
    std::uint32_t previous_nonce{};
    std::optional<std::uint32_t> pending_nonce;
    std::int64_t pending_request_qpc{};
    std::optional<live_support::RgbaImage> publication_candidate{};
    const auto clear_overlay = [&]() {
        constexpr std::array<float, 4> clear_color{};
        device.context()->ClearRenderTargetView(presenter.render_target(), clear_color.data());
        const PresentResult result = presenter.present();
        evidence.last_present_hresult = result.native_result;
        evidence.last_present_status = present_status_name(result.status);
        if (!result.presented()) {
            ++evidence.cleanup_present_failures;
            windows.hide_overlay();
        }
        // Keep the empty window visible during retries. Hiding/showing an
        // excluded window on 22631 marks subsequent duplication frames as
        // ProtectedContentMaskedOut and can sustain a rejection loop. No
        // desktop-derived pixels survive this clear; normal exit hides it.
        return result.presented();
    };

    while (!stop_requested.load(std::memory_order_relaxed) &&
        Clock::now() < deadline && evidence.valid_frames < evidence.options.frame_limit) {
        if (!windows.pump_messages() || (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
            stop_requested.store(true, std::memory_order_relaxed);
            break;
        }
        // Resolve only measurements submitted by earlier iterations. Every
        // pending slot is inspected once with DONOTFLUSH; the current frame's
        // query is not begun until after this poll.
        if (gpu_timing_enabled &&
            !poll_gpu_timing(gpu_queries, device.context(), evidence, gpu_times)) {
            gpu_timing_enabled = false;
        }
        const bool affinity_before = windows.capture_exclusion_active();
        if (!affinity_before) {
            ++evidence.affinity_failures;
            evidence.stop_reason = "WDA_EXCLUDEFROMCAPTURE was lost before a candidate";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::fail,
                "capture affinity must be revalidated for every candidate");
            (void)clear_overlay();
            fatal_failure = true;
            break;
        }
        // Desktop Duplication may deliver an earlier composed frame even after
        // DwmFlush. Keep one stimulus in flight until its exact owned pixels
        // arrive; replacing the nonce on every rejected frame can starve this
        // pipeline forever. All existing per-acquisition attestations remain.
        const auto nonce = pending_nonce.has_value()
            ? pending_nonce : generate_candidate_nonce(previous_nonce);
        if (!nonce.has_value()) {
            evidence.stop_reason = "secure candidate nonce generation failed";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                "BCryptGenRandom could not produce a distinct non-zero nonce");
            (void)clear_overlay();
            fatal_failure = true;
            fatal_blocked = true;
            break;
        }
        previous_nonce = *nonce;
        pending_nonce = nonce;
        if (!draw_overlay_marker_set(
                device.context(),
                presenter.render_target(),
                evidence.surface_width,
                evidence.surface_height,
                *nonce)) {
            ++evidence.sentinel_render_failures;
            evidence.stop_reason = "overlay sentinel request could not be rendered";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                "D3D11.1 multi-point sentinel rendering failed");
            (void)clear_overlay();
            fatal_failure = true;
            fatal_blocked = true;
            break;
        }
        const auto local_sentinel = capture_render_target(
            device.device(), device.context(), presenter.render_target());
        const auto local_overlay_decode = local_sentinel.success
            ? live_support::decode_marker_set(
                local_sentinel.image.pixels,
                local_sentinel.image.width,
                local_sentinel.image.height,
                marker_layout,
                live_support::MarkerPlane::overlay,
                *nonce)
            : live_support::MarkerSetDecode{};
        const auto local_background_decode = local_sentinel.success
            ? live_support::decode_marker_set(
                local_sentinel.image.pixels,
                local_sentinel.image.width,
                local_sentinel.image.height,
                marker_layout,
                live_support::MarkerPlane::background,
                *nonce)
            : live_support::MarkerSetDecode{};
        if (!local_sentinel.success || !local_overlay_decode.all_exact ||
            local_overlay_decode.decoded_nonce != *nonce ||
            local_background_decode.exact_markers != 0U) {
            ++evidence.sentinel_render_failures;
            evidence.stop_reason = "overlay sentinel positive readback failed";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                "presenter RTV did not contain all five exact overlay nonce words before Present");
            (void)clear_overlay();
            fatal_failure = true;
            fatal_blocked = true;
            break;
        }
        windows.show_overlay();
        const PresentResult sentinel_present = presenter.present();
        evidence.last_present_hresult = sentinel_present.native_result;
        evidence.last_present_status = present_status_name(sentinel_present.status);
        if (sentinel_present.status == PresentStatus::occluded) {
            ++evidence.present_failures;
            evidence.stop_reason = "overlay sentinel presenter is occluded";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                "multi-point sentinel could not be presented before exclusion testing");
            windows.hide_overlay();
            fatal_failure = true;
            fatal_blocked = true;
            break;
        }
        if (!sentinel_present.presented() || FAILED(DwmFlush())) {
            ++evidence.present_failures;
            evidence.stop_reason = "overlay sentinel presentation failed";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::fail,
                "typed Present or DwmFlush failed before candidate acquisition");
            (void)clear_overlay();
            fatal_failure = true;
            break;
        }
        const bool affinity_after_sentinel = windows.capture_exclusion_active();
        LARGE_INTEGER request_counter{};
        request_counter.QuadPart = pending_request_qpc;
        if (!affinity_after_sentinel ||
            (pending_request_qpc == 0 &&
                (QueryPerformanceCounter(&request_counter) == FALSE || request_counter.QuadPart <= 0 ||
                    !windows.paint_nonce(*nonce) || FAILED(DwmFlush())))) {
            if (!affinity_after_sentinel) {
                ++evidence.affinity_failures;
            }
            evidence.stop_reason = "fresh owned background request could not be established";
            set_check(evidence, "capture_feedback_exclusion",
                affinity_after_sentinel ? RunDisposition::blocked : RunDisposition::fail,
                "sentinel-first WDA, QPC, GDI paint, or DwmFlush contract failed");
            (void)clear_overlay();
            fatal_failure = true;
            fatal_blocked = affinity_after_sentinel;
            break;
        }
        pending_request_qpc = request_counter.QuadPart;
        evidence.last_request_qpc = request_counter.QuadPart;

        const auto acquire_started = Clock::now();
        const auto frame = duplication.acquire(kAcquireTimeoutMs);
        const double acquire_ms = std::chrono::duration<double, std::milli>(
            Clock::now() - acquire_started).count();
        ++evidence.acquire_attempts;
        evidence.last_acquire_hresult = frame.native_result;
        switch (frame.result) {
        case DesktopDuplicationResult::wait_timeout:
            ++evidence.wait_timeouts;
            (void)clear_overlay();
            continue;
        case DesktopDuplicationResult::pointer_only:
            // AcquireNextFrame may report pointer metadata without new desktop
            // content. The backend has already released this frame; it must not
            // advance valid/content evidence or become a paired sample.
            ++evidence.pointer_only_frames;
            (void)clear_overlay();
            continue;
        case DesktopDuplicationResult::access_lost:
            ++evidence.access_lost;
            evidence.stop_reason = "Desktop Duplication access lost";
            fatal_failure = true;
            break;
        case DesktopDuplicationResult::device_removed:
            ++evidence.device_removed;
            evidence.stop_reason = "D3D11 device removed during acquisition";
            fatal_failure = true;
            break;
        case DesktopDuplicationResult::device_reset:
            ++evidence.device_reset;
            evidence.stop_reason = "D3D11 device reset during acquisition";
            fatal_failure = true;
            break;
        case DesktopDuplicationResult::protected_content:
            ++evidence.protected_frames;
            (void)clear_overlay();
            continue;
        case DesktopDuplicationResult::failure:
        case DesktopDuplicationResult::none:
            ++evidence.acquisition_failures;
            evidence.stop_reason = "Desktop Duplication acquisition failed";
            fatal_failure = true;
            break;
        case DesktopDuplicationResult::valid:
            break;
        }
        if (fatal_failure) {
            (void)clear_overlay();
            break;
        }

        D3D11_TEXTURE2D_DESC captured_description{};
        frame.texture->GetDesc(&captured_description);
        if (evidence.duplication_width == 0U) {
            evidence.duplication_width = captured_description.Width;
            evidence.duplication_height = captured_description.Height;
            evidence.duplication_format = static_cast<std::uint32_t>(captured_description.Format);
        } else if (evidence.duplication_width != captured_description.Width ||
            evidence.duplication_height != captured_description.Height ||
            evidence.duplication_format != static_cast<std::uint32_t>(captured_description.Format)) {
            duplication.release();
            evidence.stop_reason = "Desktop Duplication texture geometry/format changed during run";
            ++evidence.graph_failures;
            (void)clear_overlay();
            fatal_failure = true;
            break;
        }

        if (!cropped.update(
                device.device(),
                device.context(),
                frame.texture,
                evidence.surface_left,
                evidence.surface_top,
                evidence.surface_width,
                evidence.surface_height)) {
            duplication.release();
            ++evidence.graph_failures;
            evidence.stop_reason = "captured desktop region did not map to the Harness surface";
            (void)clear_overlay();
            fatal_failure = true;
            break;
        }
        duplication.release();

        // This CPU readback remains process-local until every ownership and
        // freshness conjunct below passes. No digest is recorded and no file is
        // created from an unattested image.
        const auto crop_capture = capture_texture(
            device.device(), device.context(), cropped.texture());
        if (!crop_capture.success) {
            ++evidence.attestation_failures;
            evidence.stop_reason = "candidate crop readback failed";
            set_check(evidence, "capture_feedback_exclusion", RunDisposition::fail,
                "the exact acquired crop could not be decoded for ownership");
            (void)clear_overlay();
            fatal_failure = true;
            break;
        }
        const bool affinity_after = windows.capture_exclusion_active();
        const auto background_decode = live_support::decode_marker_set(
            crop_capture.image.pixels,
            crop_capture.image.width,
            crop_capture.image.height,
            marker_layout,
            live_support::MarkerPlane::background,
            *nonce);
        const auto overlay_decode = live_support::decode_marker_set(
            crop_capture.image.pixels,
            crop_capture.image.width,
            crop_capture.image.height,
            marker_layout,
            live_support::MarkerPlane::overlay,
            *nonce);
        const bool topology_valid = windows.calibration_topology_matches(
            evidence.background_client,
            evidence.overlay_client);
        const auto owned_pattern = live_support::validate_owned_background(
            crop_capture.image,
            marker_layout,
            *nonce);
        evidence.owned_pattern_pixels += owned_pattern.pixels;
        evidence.owned_pattern_mismatches += owned_pattern.mismatches;
        evidence.owned_pattern_maximum_error = std::max(
            evidence.owned_pattern_maximum_error,
            owned_pattern.maximum_channel_error);
        const auto attestation = live_support::evaluate_candidate_attestation({
            .capture_affinity_active =
                affinity_before && affinity_after_sentinel && affinity_after,
            .request_qpc = request_counter.QuadPart,
            .last_present_qpc = frame.last_present_time_qpc,
            .freshness = attestation_freshness(frame.freshness),
            .background = background_decode,
            .overlay = overlay_decode,
            .calibration_topology_valid = topology_valid,
            .owned_pattern = owned_pattern,
        });
        if (attestation != live_support::CandidateAttestationStatus::pass) {
            ++evidence.attestation_failures;
            switch (attestation) {
            case live_support::CandidateAttestationStatus::affinity_missing:
                ++evidence.affinity_failures;
                evidence.stop_reason =
                    "WDA_EXCLUDEFROMCAPTURE was lost during candidate acquisition";
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::fail,
                    "display affinity changed before the candidate could be attested");
                fatal_failure = true;
                break;
            case live_support::CandidateAttestationStatus::pointer_only:
                ++evidence.pointer_only_frames;
                break;
            case live_support::CandidateAttestationStatus::stale_timestamp:
                ++evidence.stale_frames;
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                    "provider timestamp did not follow the marker request QPC");
                break;
            case live_support::CandidateAttestationStatus::invalid_freshness:
                ++evidence.stale_frames;
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                    "provider frame did not report accumulated desktop content");
                break;
            case live_support::CandidateAttestationStatus::background_marker_mismatch:
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                    "owned five-point nonce/slot/orientation/CRC marker set did not decode");
                break;
            case live_support::CandidateAttestationStatus::overlay_marker_leak:
                ++evidence.overlay_leaks;
                evidence.stop_reason = "excluded overlay marker leaked into Desktop Duplication";
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::fail,
                    "one or more exact overlay sentinel words were captured");
                fatal_failure = true;
                break;
            case live_support::CandidateAttestationStatus::topology_mismatch:
                ++evidence.topology_failures;
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                    "owned client rectangles or adjacent overlay/background z-order changed");
                break;
            case live_support::CandidateAttestationStatus::owned_pattern_mismatch:
                set_check(evidence, "capture_feedback_exclusion", RunDisposition::blocked,
                    "full-ROI nonce-driven background validation found foreign or unknown pixels");
                break;
            case live_support::CandidateAttestationStatus::pass:
                break;
            }
            (void)clear_overlay();
            if (fatal_failure) {
                break;
            }
            continue;
        }

        ++evidence.valid_frames;
        pending_nonce.reset();
        pending_request_qpc = 0;
        evidence.marker_attested = true;
        if (evidence.first_sequence == 0U) {
            evidence.first_sequence = frame.content_sequence;
        }
        evidence.last_sequence = frame.content_sequence;
        if (evidence.first_present_qpc == 0) {
            evidence.first_present_qpc = frame.last_present_time_qpc;
        }
        evidence.last_present_qpc = frame.last_present_time_qpc;
        evidence.accumulated_provider_frames += frame.accumulated_frames;
        set_check(evidence, "capture_feedback_exclusion", RunDisposition::pass,
            "per-candidate WDA, topology, full-ROI ownership, and five-point nonce attestation passed");

        const bool pair_sample = evidence.valid_frames == first_pair_index ||
            evidence.valid_frames == second_pair_index;

        const float elapsed_seconds = std::chrono::duration<float>(Clock::now() - started).count();
        std::array<float, 2> motion{};
        const bool dynamic_phase = evidence.valid_frames >= dynamic_start;
        if (dynamic_phase) {
            geometry.center_x = 0.5F + 0.055F * std::sin(elapsed_seconds * 2.1F);
            geometry.width = 0.78F - 0.035F * (0.5F + 0.5F * std::sin(elapsed_seconds * 3.7F));
            geometry.height = 0.44F + 0.025F * std::sin(elapsed_seconds * 2.8F);
            motion = {
                7.0F * std::cos(elapsed_seconds * 2.1F),
                3.0F * std::sin(elapsed_seconds * 2.8F),
            };
        }
        surface_field.rasterize(geometry);
        if (!field_texture.update(device.context(), surface_field)) {
            ++evidence.graph_failures;
            evidence.stop_reason = "Surface Field upload failed";
            fatal_failure = true;
            break;
        }

        bool gpu_measurement_recording{};
        if (gpu_timing_enabled) {
            const auto begin_result = gpu_queries.begin(
                device.context(),
                evidence.valid_frames);
            gpu_measurement_recording = begin_result == GpuTimestampBeginResult::recording;
            if (begin_result == GpuTimestampBeginResult::failed) {
                gpu_timing_enabled = false;
                evidence.gpu_query_ring_failed = gpu_queries.failed();
                evidence.gpu_last_query_hresult = gpu_queries.last_native_result();
                evidence.gpu_queries = gpu_queries.statistics();
                set_check(evidence, "gpu_timing", RunDisposition::fail,
                    "timestamp query begin failed closed; no duration was synthesized");
            }
        }
        const auto submission_started = Clock::now();
        const bool graph_ok = blur_graph.execute(device.context(), cropped.view()) &&
            composite.render(
                device.context(),
                cropped.view(),
                blur_graph.blurred(),
                field_texture.srv(),
                presenter.render_target(),
                liquid_glass::core::make_constants(
                    material,
                    motion,
                    dynamic_phase ? elapsed_seconds : 0.0F),
                evidence.surface_width,
                evidence.surface_height);
        const double submission_ms = std::chrono::duration<double, std::milli>(
            Clock::now() - submission_started).count();
        if (!graph_ok) {
            if (gpu_measurement_recording && !gpu_queries.end(device.context())) {
                evidence.gpu_query_ring_failed = gpu_queries.failed();
                evidence.gpu_last_query_hresult = gpu_queries.last_native_result();
                evidence.gpu_queries = gpu_queries.statistics();
            }
            ++evidence.graph_failures;
            evidence.stop_reason = "Dual Kawase/composite execution failed";
            fatal_failure = true;
            break;
        }
        set_check(evidence, "embedded_shader_graph", RunDisposition::pass,
            "cropped live sharp texture -> embedded Dual Kawase -> Surface Field -> composite executed");
        if (gpu_measurement_recording && !gpu_queries.end(device.context())) {
            evidence.gpu_query_ring_failed = gpu_queries.failed();
            evidence.gpu_last_query_hresult = gpu_queries.last_native_result();
            evidence.gpu_queries = gpu_queries.statistics();
            if (gpu_queries.failed()) {
                gpu_timing_enabled = false;
                set_check(evidence, "gpu_timing", RunDisposition::fail,
                    "timestamp query end failed closed; no duration was synthesized");
            }
        }

        if (pair_sample) {
            auto output_capture = capture_render_target(
                device.device(), device.context(), presenter.render_target());
            if (!output_capture.success) {
                ++evidence.graph_failures;
                evidence.stop_reason = "render target RGBA readback failed";
                set_check(evidence, "capture_artifact", RunDisposition::fail,
                    "paired output could not be checked before persistence");
                (void)clear_overlay();
                fatal_failure = true;
                break;
            }
            const auto alpha = live_support::validate_premultiplied_alpha(
                output_capture.image);
            evidence.alpha_checked = true;
            if (evidence.alpha.pixels == 0U) {
                evidence.alpha = alpha;
            } else {
                evidence.alpha.valid_image = evidence.alpha.valid_image && alpha.valid_image;
                evidence.alpha.finite_and_in_range =
                    evidence.alpha.finite_and_in_range && alpha.finite_and_in_range;
                evidence.alpha.passed = evidence.alpha.passed && alpha.passed;
                evidence.alpha.pixels += alpha.pixels;
                evidence.alpha.violations += alpha.violations;
                evidence.alpha.alpha_min = std::min(evidence.alpha.alpha_min, alpha.alpha_min);
                evidence.alpha.alpha_max = std::max(evidence.alpha.alpha_max, alpha.alpha_max);
                evidence.alpha.maximum_excess = std::max(
                    evidence.alpha.maximum_excess,
                    alpha.maximum_excess);
            }
            if (!alpha.valid_image || !alpha.finite_and_in_range || !alpha.passed) {
                evidence.stop_reason = "render target is not valid premultiplied RGBA8";
                set_check(evidence, "capture_artifact", RunDisposition::fail,
                    "RGB exceeded alpha by more than one 8-bit LSB or readback was invalid");
                (void)clear_overlay();
                fatal_failure = true;
                break;
            }
            ++evidence.capture_samples;
            evidence.paired_samples.push_back(PairedSample{
                background_decode.decoded_nonce,
                frame.acquisition_sequence,
                frame.content_sequence,
                request_counter.QuadPart,
                frame.last_present_time_qpc,
                frame.accumulated_frames,
                crop_capture.digest,
                output_capture.digest,
                background_decode.exact_markers,
                overlay_decode.exact_markers,
            });
            publication_candidate = std::move(output_capture.image);
            if (!evidence.first_static_digest.has_value()) {
                evidence.first_static_digest = output_capture.digest;
            } else if (!evidence.second_static_digest.has_value()) {
                evidence.second_static_digest = output_capture.digest;
            }
        }

        const auto present_started = Clock::now();
        windows.show_overlay();
        const PresentResult present_result = presenter.present();
        evidence.last_present_hresult = present_result.native_result;
        evidence.last_present_status = present_status_name(present_result.status);
        const double present_ms = std::chrono::duration<double, std::milli>(
            Clock::now() - present_started).count();
        if (present_result.status == PresentStatus::occluded) {
            ++evidence.present_failures;
            evidence.stop_reason = "DirectComposition presenter is occluded";
            set_check(evidence, "direct_composition", RunDisposition::blocked,
                "DXGI_STATUS_OCCLUDED; overlay was cleared or hidden");
            (void)clear_overlay();
            fatal_failure = true;
            fatal_blocked = true;
            break;
        }
        if (!present_result.presented()) {
            ++evidence.present_failures;
            const HRESULT removed_reason = device.device()->GetDeviceRemovedReason();
            evidence.device_removed_reason = static_cast<std::int32_t>(removed_reason);
            if (present_result.status == PresentStatus::device_removed) {
                ++evidence.device_removed;
            } else if (present_result.status == PresentStatus::device_reset) {
                ++evidence.device_reset;
            }
            evidence.stop_reason = "DirectComposition Present failed";
            set_check(evidence, "direct_composition", RunDisposition::fail,
                "typed Present failure, raw HRESULT, and device-removal reason are recorded");
            fatal_failure = true;
            break;
        }
        if (evidence.valid_frames > evidence.options.warmup_frames) {
            acquire_times.push_back(acquire_ms);
            submission_times.push_back(submission_ms);
            present_times.push_back(present_ms);
        }
    }

    // Record the final visible-state check before hiding destroys its observable
    // affinity. Publication below uses an already attested immutable CPU image;
    // it does not acquire or render any new desktop content after this point.
    const bool capture_exclusion_before_cleanup = windows.capture_exclusion_active();
    (void)clear_overlay();
    windows.hide_overlay();

    // The final drain is bounded by both attempts and wall clock. It never
    // flushes the context and never converts unresolved slots into zeroes.
    drain_gpu_timing(gpu_queries, device.context(), evidence, gpu_times);

    evidence.acquire_timing = summarize(std::move(acquire_times));
    evidence.submission_timing = summarize(std::move(submission_times));
    evidence.present_timing = summarize(std::move(present_times));
    evidence.gpu_timing = summarize(std::move(gpu_times));

    const std::uint64_t classified_queries = evidence.gpu_queries.pending +
        evidence.gpu_queries.resolved_valid + evidence.gpu_queries.disjoint +
        evidence.gpu_queries.failed;
    if (!evidence.gpu_query_ring_initialized) {
        // Initialization already supplied the more specific BLOCKED reason.
    } else if (evidence.gpu_query_ring_failed ||
        classified_queries != evidence.gpu_queries.submitted) {
        set_check(evidence, "gpu_timing", RunDisposition::fail,
            "timestamp ring failed or its submitted/classified accounting is inconsistent");
    } else if (!evidence.gpu_drain_complete || evidence.gpu_queries.pending != 0U) {
        set_check(evidence, "gpu_timing", RunDisposition::blocked,
            "bounded DONOTFLUSH drain ended with pending samples; no zero duration or p95 PASS was recorded");
    } else if (evidence.gpu_timing.samples == 0U) {
        set_check(evidence, "gpu_timing", RunDisposition::not_run,
            "no valid post-warmup GPU sample resolved; numeric zero is not a measurement");
    } else if (evidence.gpu_queries.disjoint != 0U ||
        evidence.gpu_queries.failed != 0U || evidence.gpu_queries.dropped != 0U) {
        set_check(evidence, "gpu_timing", RunDisposition::blocked,
            "valid diagnostic samples exist, but disjoint/failed/dropped measurements prevent a timing PASS");
    } else {
        set_check(evidence, "gpu_timing", RunDisposition::pass,
            "all submitted measurements resolved through the frame-delayed DONOTFLUSH ring");
    }

    const bool paired_fresh_change = evidence.paired_samples.size() >= 2U &&
        evidence.paired_samples[0].nonce != 0U &&
        evidence.paired_samples[1].nonce != 0U &&
        evidence.paired_samples[0].nonce != evidence.paired_samples[1].nonce &&
        evidence.paired_samples[0].last_present_qpc >
            evidence.paired_samples[0].request_qpc &&
        evidence.paired_samples[1].last_present_qpc >
            evidence.paired_samples[1].request_qpc &&
        evidence.paired_samples[1].acquisition_sequence >
            evidence.paired_samples[0].acquisition_sequence &&
        evidence.paired_samples[1].content_sequence >
            evidence.paired_samples[0].content_sequence &&
        evidence.paired_samples[0].accumulated_frames > 0U &&
        evidence.paired_samples[1].accumulated_frames > 0U &&
        evidence.paired_samples[0].background_markers == live_support::marker_slot_count &&
        evidence.paired_samples[1].background_markers == live_support::marker_slot_count &&
        evidence.paired_samples[0].overlay_markers == 0U &&
        evidence.paired_samples[1].overlay_markers == 0U &&
        evidence.paired_samples[0].crop_digest != evidence.paired_samples[1].crop_digest &&
        evidence.paired_samples[0].output_digest != evidence.paired_samples[1].output_digest;
    const live_support::SourceProvenance provenance{
        live_provenance::source_revision,
        live_provenance::source_dirty,
    };
    const bool exact_build = live_support::exact_build_eligible(provenance);
    const bool lg_r1_candidate = !fatal_failure && evidence.marker_attested &&
        paired_fresh_change;
    if (!exact_build) {
        set_check(evidence, "lg_r1_candidate_evidence", RunDisposition::not_run,
            "build-time source revision is unknown or dirty; candidate evidence is ineligible");
        set_check(evidence, "lg_r1_live_background", RunDisposition::not_run,
            "formal LG-R1 remains NOT RUN; exact-build candidate evidence is ineligible");
    } else if (lg_r1_candidate) {
        set_check(evidence, "lg_r1_candidate_evidence", RunDisposition::not_run,
            "owned live-background pair is in memory; atomic evidence publication has not completed");
        set_check(evidence, "lg_r1_live_background", RunDisposition::not_run,
            "formal LG-R1 remains NOT RUN pending independent acceptance review");
    } else {
        set_check(evidence, "lg_r1_candidate_evidence", RunDisposition::not_run,
            "two same-frame owned nonce/input/output pairs were not established");
        set_check(evidence, "lg_r1_live_background", RunDisposition::not_run,
            "formal LG-R1 remains NOT RUN; no eligible candidate evidence exists");
    }

    evidence.capture_path.clear();
    const bool alpha_pass = evidence.alpha_checked && evidence.alpha.valid_image &&
        evidence.alpha.finite_and_in_range && evidence.alpha.passed;
    if (fatal_failure) {
        if (evidence.checks["capture_artifact"].state != RunDisposition::fail) {
            set_check(evidence, "capture_artifact", fatal_blocked
                    ? RunDisposition::blocked
                    : RunDisposition::not_run,
                "run stopped before an attested alpha-safe candidate could be published");
        }
    } else if (!exact_build) {
        set_check(evidence, "capture_artifact", RunDisposition::not_run,
            "unknown or dirty build provenance forbids desktop-derived pixel persistence");
    } else if (!paired_fresh_change || !publication_candidate.has_value()) {
        set_check(evidence, "capture_artifact", RunDisposition::blocked,
            "two distinct fully attested nonce/input/output pairs are required before persistence");
    } else if (!alpha_pass) {
        set_check(evidence, "capture_artifact", RunDisposition::fail,
            "premultiplied RGBA validation did not pass for every paired output");
        fatal_failure = true;
    } else {
        if (!capture_exclusion_before_cleanup) {
            ++evidence.affinity_failures;
            set_check(evidence, "capture_artifact", RunDisposition::fail,
                "display affinity was lost before atomic TGA publication");
            fatal_failure = true;
        } else {
            const auto temporary_capture = evidence.options.output_dir / "final.tga.tmp";
            const auto tga = live_support::write_tga32(
                temporary_capture,
                *publication_candidate);
            if (!tga.written()) {
                set_check(evidence, "capture_artifact", RunDisposition::fail,
                    std::string{"32-bit TGA temporary publication failed: "} +
                        live_support::tga_write_reason(tga.reason));
                if (tga.status == live_support::TgaWriteStatus::cleanup_incomplete) {
                    set_check(evidence, "lg_r1_candidate_evidence", RunDisposition::fail,
                        "pixel-temporary cleanup_incomplete; no candidate evidence is admissible");
                }
                fatal_failure = true;
            } else {
                evidence.capture_path = "final.tga";
                evidence.final_capture_digest = live_support::rgba_digest(
                    publication_candidate->pixels);
                set_check(evidence, "capture_artifact", RunDisposition::pass,
                    "attested premultiplied RGBA8 was written to a private 32-bit TGA temporary");
                set_check(evidence, "lg_r1_candidate_evidence", RunDisposition::pass,
                    "two fresh owned nonce/input/output pairs passed technical checks and await atomic candidate packaging");
                set_check(evidence, "lg_r1_live_background", RunDisposition::not_run,
                    "formal LG-R1 remains NOT RUN pending independent acceptance review of the candidate package");
            }
        }
    }

    set_check(evidence, "lg_r2_blur", RunDisposition::not_run,
        "graph execution is recorded, but calibrated blur-spread measurement and human review remain");
    set_check(evidence, "lg_r3_refraction", RunDisposition::not_run,
        "parameter-isolated calibrated displacement measurement remains");
    set_check(evidence, "lg_r4_optical_edge", RunDisposition::not_run,
        "multi-shape edge metrics and human visual review remain");
    set_check(evidence, "lg_r5_dynamic_response", RunDisposition::not_run,
        "continuity thresholds for move/resize/hover/press remain unfrozen and unmeasured");
    set_check(evidence, "physical_stack_multilayer", RunDisposition::not_run,
        "single-surface graph does not implement ordered two-layer resampling");
    set_check(evidence, "shared_backdrop_multilayer", RunDisposition::not_run,
        "single-surface graph cannot prove independent two-layer Shared Backdrop semantics");
    set_check(evidence, "renderer_device_recovery", RunDisposition::not_run,
        "failure reasons are preserved, but live recreate/resize fault injection is not in this runner");
    set_check(evidence, "strict_m1_gate", RunDisposition::not_run,
        "LG-R2 through LG-R5, multi-layer modes, recovery, baseline-device performance, and human review remain");

    if (fatal_blocked) {
        return RunDisposition::blocked;
    }
    if (fatal_failure) {
        return RunDisposition::fail;
    }
    if (evidence.valid_frames == 0U) {
        evidence.stop_reason = evidence.wait_timeouts > 0U
            ? "no live desktop frame arrived before the bounded run ended"
            : "no usable desktop frame";
        return RunDisposition::blocked;
    }
    if (evidence.checks["capture_artifact"].state != RunDisposition::pass) {
        evidence.stop_reason =
            "capture publication prerequisites did not pass; no desktop-derived pixels were persisted";
        return evidence.checks["capture_artifact"].state == RunDisposition::not_run
            ? RunDisposition::not_run
            : RunDisposition::blocked;
    }
    if (stop_requested.load(std::memory_order_relaxed)) {
        evidence.stop_reason = "safe exit requested by Escape, window close, or console control";
    } else if (evidence.valid_frames >= evidence.options.frame_limit) {
        evidence.stop_reason = "successful frame limit reached";
    } else {
        evidence.stop_reason = "duration limit reached";
    }
    return RunDisposition::pass;
}

#endif

[[nodiscard]] bool enable_and_verify_pmv2() noexcept {
    (void)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const DPI_AWARENESS_CONTEXT current = GetThreadDpiAwarenessContext();
    return current != nullptr && AreDpiAwarenessContextsEqual(
        current,
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
}

class EvidencePackageGuard final {
public:
    explicit EvidencePackageGuard(const live_support::EvidencePackageFiles& files) noexcept
        : files_(&files) {}
    ~EvidencePackageGuard() noexcept {
        if (armed_ && files_ != nullptr) {
            if (published_) {
                (void)live_support::abort_published_evidence_package(
                    *files_, published_has_capture_);
            } else {
                (void)live_support::discard_evidence_package(*files_);
            }
        }
    }

    EvidencePackageGuard(const EvidencePackageGuard&) = delete;
    EvidencePackageGuard& operator=(const EvidencePackageGuard&) = delete;

    [[nodiscard]] live_support::EvidenceCleanupResult cleanup() noexcept {
        armed_ = false;
        if (files_ == nullptr) {
            return {};
        }
        if (published_) {
            return live_support::abort_published_evidence_package(
                *files_, published_has_capture_).cleanup;
        }
        return live_support::discard_evidence_package(*files_);
    }

    [[nodiscard]] live_support::EvidencePackageResult abort() noexcept {
        armed_ = false;
        if (files_ == nullptr) {
            return {
                live_support::EvidencePackageStatus::failed,
                {},
                live_support::EvidencePackageReason::unexpected_exception,
            };
        }
        return published_
            ? live_support::abort_published_evidence_package(
                  *files_, published_has_capture_)
            : live_support::abort_evidence_package(*files_);
    }

    void mark_published(bool has_capture) noexcept {
        published_ = true;
        published_has_capture_ = has_capture;
    }

    void dismiss() noexcept { armed_ = false; }

private:
    const live_support::EvidencePackageFiles* files_{};
    bool armed_{true};
    bool published_{};
    bool published_has_capture_{};
};

class ConsoleControlGuard final {
public:
    ConsoleControlGuard() noexcept
        : installed_(SetConsoleCtrlHandler(console_control_handler, TRUE) != FALSE) {}
    ~ConsoleControlGuard() noexcept {
        if (installed_) {
            (void)SetConsoleCtrlHandler(console_control_handler, FALSE);
        }
    }

    ConsoleControlGuard(const ConsoleControlGuard&) = delete;
    ConsoleControlGuard& operator=(const ConsoleControlGuard&) = delete;

private:
    bool installed_{};
};

}  // namespace

int run_application(int argc, char** argv) {
    Options options{};
    bool help{};
    if (!parse_options(argc, argv, options, help)) {
        print_usage();
        return EXIT_FAILURE;
    }
    if (help) {
        print_usage();
        return EXIT_SUCCESS;
    }

    std::error_code path_error;
    const auto current_working_directory = std::filesystem::current_path(path_error);
    if (path_error) {
        std::cerr << "FAIL: current working directory is unavailable: "
                  << path_error.message() << '\n';
        return EXIT_FAILURE;
    }
    const auto evidence_directory = live_support::create_evidence_directory({
        live_provenance::source_root,
        current_working_directory,
        options.output_dir,
        options.output_dir_explicit,
    });
    if (!evidence_directory.success) {
        std::cerr << "FAIL: evidence directory rejected: "
                  << evidence_directory.reason << '\n';
        return EXIT_FAILURE;
    }
    options.output_dir = evidence_directory.run_directory;
    const auto package = live_support::package_files(options.output_dir, ".tga");
    if (!package.valid) {
        std::cerr << "FAIL: internal evidence package format is invalid\n";
        return EXIT_FAILURE;
    }
    EvidencePackageGuard package_guard{package};
    try {

    RunEvidence evidence{};
    evidence.options = options;
    evidence.dpi_awareness_pmv2 = enable_and_verify_pmv2();
#if defined(LIQUID_GLASS_HAS_EMBEDDED_SHADERS)
    initialize_checks(evidence);
    stop_requested.store(false, std::memory_order_relaxed);
    ConsoleControlGuard console_control;
    evidence.run_status = execute_live(evidence);
#else
    evidence.os_version = "unknown";
    evidence.architecture = native_architecture();
    evidence.run_status = RunDisposition::not_run;
    evidence.stop_reason =
        "embedded shaders unavailable; configure LIQUID_GLASS_VALIDATE_SHADERS=ON";
    evidence.checks.emplace(
        "embedded_shader_graph",
        Check{RunDisposition::not_run, "build does not contain reviewed embedded SM5 bytecode"});
    evidence.checks.emplace(
        "strict_m1_gate",
        Check{RunDisposition::not_run, "live graph was not executed"});
#endif

    if (!write_evidence(evidence, package.evidence_temporary)) {
        const auto cleanup = package_guard.cleanup();
        if (!cleanup.complete()) {
            std::cerr << "FAIL: cleanup_incomplete after evidence write failure; residual_members=[";
            for (std::size_t index = 0U; index < cleanup.residual_count(); ++index) {
                std::cerr << (index == 0U ? "" : ",") << cleanup.residual_member(index);
            }
            std::cerr << "]\n";
        }
        return EXIT_FAILURE;
    }
    const bool has_capture = evidence.final_capture_digest.has_value();

    int exit_code = EXIT_FAILURE;
    switch (evidence.run_status) {
    case RunDisposition::pass:
        exit_code = EXIT_SUCCESS;
        break;
    case RunDisposition::fail:
        exit_code = EXIT_FAILURE;
        break;
    case RunDisposition::blocked:
        exit_code = 2;
        break;
    case RunDisposition::not_run:
        exit_code = 3;
        break;
    }
    // Complete all path conversions and report allocation before the package
    // publication point. After publication the guard remains armed until the
    // prebuilt report has been emitted and the function can return normally.
    std::ostringstream final_report_stream;
    final_report_stream << "RUNNER " << state_name(evidence.run_status)
                        << ": Windows live Harness - "
                        << evidence.stop_reason << '\n'
                        << "Formal LG-R1: "
                        << state_name(evidence.formal_lg_r1_status)
                        << " (independent acceptance review required)\n"
                        << "Evidence: " << package.evidence_final.string() << '\n'
                        << "Manifest: " << package.manifest_final.string() << '\n';
    const std::string final_report = final_report_stream.str();

    const auto package_result = live_support::finalize_evidence_package(
        package,
        has_capture,
        state_name(evidence.run_status),
        state_name(evidence.formal_lg_r1_status));
    if (!package_result.published()) {
        std::cerr << "FAIL: evidence package could not be completed: "
                  << live_support::evidence_package_reason(package_result.reason);
        if (!package_result.cleanup.complete()) {
            std::cerr << "; cleanup_incomplete; residual_members=[";
            for (std::size_t index = 0U;
                 index < package_result.cleanup.residual_count();
                 ++index) {
                std::cerr << (index == 0U ? "" : ",")
                          << package_result.cleanup.residual_member(index);
            }
            std::cerr << ']';
        }
        std::cerr << '\n';
        return EXIT_FAILURE;
    }
    package_guard.mark_published(has_capture);
    std::cout << final_report;
    package_guard.dismiss();
    return exit_code;
    } catch (...) {
        const auto aborted = package_guard.abort();
        std::cerr << "FAIL: live Harness aborted by an exception; no completion manifest is admissible";
        if (!aborted.cleanup.complete()) {
            std::cerr << "; cleanup_incomplete; residual_members=[";
            for (std::size_t index = 0U; index < aborted.cleanup.residual_count(); ++index) {
                std::cerr << (index == 0U ? "" : ",")
                          << aborted.cleanup.residual_member(index);
            }
            std::cerr << ']';
        }
        std::cerr << '\n';
        return EXIT_FAILURE;
    }
}

int main(int argc, char** argv) noexcept {
    try {
        return run_application(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "FAIL: unhandled live Harness exception: " << error.what() << '\n';
    } catch (...) {
        std::cerr << "FAIL: unhandled live Harness exception\n";
    }
    return EXIT_FAILURE;
}
