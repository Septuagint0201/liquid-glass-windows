#pragma once

#include "liquid_glass/validation/marker_protocol.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace liquid_glass::harness::live_support {

struct SourceProvenance final {
    std::string revision{};
    bool dirty{true};
};

[[nodiscard]] bool revision_is_known(std::string_view revision) noexcept;
[[nodiscard]] bool exact_build_eligible(const SourceProvenance& provenance) noexcept;

struct Rgba8 final {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
    std::uint8_t alpha{};
};

struct RgbaImage final {
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<Rgba8> pixels{};
};

namespace marker_protocol = liquid_glass::validation::marker_protocol;
using MarkerPlane = marker_protocol::MarkerPlane;

inline constexpr std::string_view marker_protocol_schema = marker_protocol::schema_id;
inline constexpr std::uint8_t marker_protocol_version = marker_protocol::schema_version;
inline constexpr std::size_t marker_slot_count = marker_protocol::slot_count;
inline constexpr std::uint32_t marker_grid_extent = marker_protocol::grid_extent;
inline constexpr std::uint32_t marker_cell_capacity = marker_protocol::cell_capacity;
inline constexpr std::uint32_t owned_pattern_tile_extent = 16U;
inline constexpr std::uint32_t minimum_owned_surface_extent = 112U;

static_assert(marker_slot_count == 5U);
static_assert(marker_grid_extent == 8U);
static_assert(marker_cell_capacity == 64U);
static_assert(marker_protocol::payload_bits == 48U);
static_assert(marker_protocol::crc_bits == 16U);
static_assert(marker_protocol::crc_offset == marker_protocol::payload_bits);
static_assert(marker_protocol::cell_capacity == marker_protocol::word_bits);

[[nodiscard]] bool paired_sample_budget_valid(
    std::uint32_t frame_limit,
    std::uint32_t warmup_frames) noexcept;

struct MarkerPlacement final {
    std::uint8_t slot{};
    std::uint32_t left{};
    std::uint32_t top{};
};

struct MarkerLayout final {
    bool valid{};
    std::uint32_t cell_size{};
    std::array<MarkerPlacement, marker_slot_count> placements{};
    std::string_view reason{};
};

[[nodiscard]] MarkerLayout make_marker_layout(
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t cell_size = 4U) noexcept;
[[nodiscard]] std::uint64_t encode_marker_word(
    std::uint32_t nonce,
    std::uint8_t slot,
    MarkerPlane plane) noexcept;
[[nodiscard]] Rgba8 marker_color(MarkerPlane plane, bool one) noexcept;
[[nodiscard]] Rgba8 owned_background_color(
    std::uint32_t x,
    std::uint32_t y,
    std::uint32_t nonce) noexcept;

struct MarkerSetDecode final {
    bool all_exact{};
    std::uint32_t expected_nonce{};
    std::uint32_t decoded_nonce{};
    std::size_t exact_markers{};
    std::size_t invalid_markers{};
    std::string_view reason{};
};

[[nodiscard]] MarkerSetDecode decode_marker_set(
    std::span<const Rgba8> pixels,
    std::uint32_t width,
    std::uint32_t height,
    const MarkerLayout& layout,
    MarkerPlane plane,
    std::uint32_t expected_nonce) noexcept;

struct OwnedPatternReport final {
    bool valid_image{};
    bool passed{};
    std::uint64_t pixels{};
    std::uint64_t mismatches{};
    std::uint8_t maximum_channel_error{};
};

[[nodiscard]] OwnedPatternReport validate_owned_background(
    const RgbaImage& image,
    const MarkerLayout& layout,
    std::uint32_t expected_nonce) noexcept;

enum class CandidateAttestationStatus : std::uint8_t {
    pass,
    affinity_missing,
    pointer_only,
    stale_timestamp,
    invalid_freshness,
    background_marker_mismatch,
    overlay_marker_leak,
    topology_mismatch,
    owned_pattern_mismatch,
};

// Closed, platform-independent input to the evidence policy. The Windows
// runner must explicitly map the backend result into this enum; raw DXGI
// tuples are never reinterpreted by the support library.
enum class CandidateFrameFreshness : std::uint8_t {
    none,
    content,
    pointer_only,
    invalid,
};

struct CandidateAttestationInput final {
    bool capture_affinity_active{};
    std::int64_t request_qpc{};
    std::int64_t last_present_qpc{};
    CandidateFrameFreshness freshness{CandidateFrameFreshness::none};
    MarkerSetDecode background{};
    MarkerSetDecode overlay{};
    bool calibration_topology_valid{};
    OwnedPatternReport owned_pattern{};
};

[[nodiscard]] CandidateAttestationStatus evaluate_candidate_attestation(
    const CandidateAttestationInput& input) noexcept;

struct PremultipliedAlphaReport final {
    bool valid_image{};
    bool finite_and_in_range{};
    bool passed{};
    std::uint64_t pixels{};
    std::uint64_t violations{};
    std::uint8_t alpha_min{};
    std::uint8_t alpha_max{};
    std::uint8_t maximum_excess{};
};

[[nodiscard]] PremultipliedAlphaReport validate_premultiplied_alpha(
    const RgbaImage& image) noexcept;
[[nodiscard]] std::uint64_t rgba_digest(std::span<const Rgba8> pixels) noexcept;

enum class EvidenceCleanupStatus : std::uint8_t {
    complete,
    incomplete,
};

struct EvidenceCleanupResult final {
    EvidenceCleanupStatus status{EvidenceCleanupStatus::complete};
    static constexpr std::size_t maximum_residual_members = 6U;
    static constexpr std::size_t maximum_member_name = 63U;
    struct RelativeMember final {
        std::array<char, maximum_member_name + 1U> name{};
        std::uint8_t length{};

        [[nodiscard]] std::string_view view() const noexcept {
            return {name.data(), length};
        }
    };
    std::array<RelativeMember, maximum_residual_members> residual_members{};
    std::uint8_t residual_member_count{};
    bool residual_overflow{};

    [[nodiscard]] bool complete() const noexcept {
        return status == EvidenceCleanupStatus::complete;
    }

    [[nodiscard]] std::size_t residual_count() const noexcept {
        return residual_member_count;
    }

    [[nodiscard]] std::string_view residual_member(std::size_t index) const noexcept {
        return index < residual_member_count ? residual_members[index].view() : std::string_view{};
    }
};

enum class TgaWriteStatus : std::uint8_t {
    written,
    rejected,
    failed,
    cleanup_incomplete,
};

enum class TgaWriteReason : std::uint8_t {
    none,
    invalid_input,
    destination_unavailable,
    create_failed,
    write_failed,
    close_failed,
    length_verification_failed,
    unexpected_exception,
};

struct TgaWriteResult final {
    TgaWriteStatus status{TgaWriteStatus::failed};
    EvidenceCleanupResult cleanup{};
    TgaWriteReason reason{TgaWriteReason::none};

    [[nodiscard]] bool written() const noexcept {
        return status == TgaWriteStatus::written;
    }
};

[[nodiscard]] const char* tga_write_reason(TgaWriteReason reason) noexcept;

[[nodiscard]] TgaWriteResult write_tga32(
    const std::filesystem::path& path,
    const RgbaImage& image) noexcept;

struct PixelRect final {
    std::int32_t left{};
    std::int32_t top{};
    std::uint32_t width{};
    std::uint32_t height{};
};

[[nodiscard]] bool same_rect(const PixelRect& left, const PixelRect& right) noexcept;
[[nodiscard]] bool contains_rect(const PixelRect& outer, const PixelRect& inner) noexcept;

struct CropMapping final {
    bool valid{};
    std::uint32_t source_left{};
    std::uint32_t source_top{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::string_view reason{};
};

[[nodiscard]] CropMapping map_matching_client_rects(
    const PixelRect& output,
    const PixelRect& background,
    const PixelRect& overlay,
    std::uint32_t requested_width,
    std::uint32_t requested_height) noexcept;

[[nodiscard]] bool path_is_within(
    const std::filesystem::path& parent,
    const std::filesystem::path& child);

struct EvidenceDirectoryRequest final {
    std::filesystem::path source_root{};
    std::filesystem::path current_working_directory{};
    std::filesystem::path requested_relative_path{};
    bool explicit_path{};
};

struct EvidenceDirectoryResult final {
    bool success{};
    std::filesystem::path source_root{};
    std::filesystem::path captures_root{};
    std::filesystem::path run_directory{};
    std::string reason{};
};

// Creates a brand-new run directory. Existing explicit destinations are an
// error; default destinations receive a unique run name. All paths are rooted
// at the build-time source tree's canonical captures/ directory.
[[nodiscard]] EvidenceDirectoryResult create_evidence_directory(
    const EvidenceDirectoryRequest& request);

struct EvidencePackageFiles final {
    bool valid{};
    std::filesystem::path evidence_temporary{};
    std::filesystem::path evidence_final{};
    std::filesystem::path capture_temporary{};
    std::filesystem::path capture_final{};
    std::filesystem::path manifest_temporary{};
    std::filesystem::path manifest_final{};
};

[[nodiscard]] EvidencePackageFiles package_files(
    const std::filesystem::path& run_directory,
    std::string_view capture_extension);

enum class EvidencePackageStatus : std::uint8_t {
    published,
    failed,
    cleanup_incomplete,
};

enum class EvidencePackageReason : std::uint8_t {
    none,
    invalid_request,
    unexpected_capture_cleanup_failed,
    incomplete_or_collision,
    capture_publish_failed,
    evidence_publish_failed,
    manifest_create_failed,
    manifest_write_failed,
    manifest_close_failed,
    manifest_publish_failed,
    unexpected_exception,
    published,
};

struct EvidencePackageResult final {
    EvidencePackageStatus status{EvidencePackageStatus::failed};
    EvidenceCleanupResult cleanup{};
    EvidencePackageReason reason{EvidencePackageReason::none};

    [[nodiscard]] bool published() const noexcept {
        return status == EvidencePackageStatus::published;
    }
};

[[nodiscard]] const char* evidence_package_reason(EvidencePackageReason reason) noexcept;

// Renames already-written temporary files and publishes the completion
// manifest last. The source-stage runner can only publish formal_lg_r1_status
// as NOT RUN: independent acceptance owns a formal LG gate decision. On
// failure it verifies removal of this run's temporary files and only those
// final members that this invocation successfully published. Residual member
// names are package-relative filenames, never absolute paths.
[[nodiscard]] EvidencePackageResult finalize_evidence_package(
    const EvidencePackageFiles& files,
    bool has_capture,
    std::string_view runner_status,
    std::string_view formal_lg_r1_status) noexcept;

// Used by executable-level exception fences before publication begins. It
// never creates or renames a manifest and reports cleanup failure without
// allocating residual-member strings.
[[nodiscard]] EvidencePackageResult abort_evidence_package(
    const EvidencePackageFiles& files) noexcept;

// Used only after finalize_evidence_package returned published for this exact
// invocation. It removes the completion manifest first, then this invocation's
// final and temporary members, and preserves typed cleanup-incomplete details.
[[nodiscard]] EvidencePackageResult abort_published_evidence_package(
    const EvidencePackageFiles& files,
    bool has_capture) noexcept;

[[nodiscard]] EvidenceCleanupResult discard_evidence_package(
    const EvidencePackageFiles& files) noexcept;

}  // namespace liquid_glass::harness::live_support
