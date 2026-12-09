#include "windows_live_support.hpp"

#include <chrono>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

namespace live_support = liquid_glass::harness::live_support;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

class TemporaryTree final {
public:
    TemporaryTree() {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        root_ = std::filesystem::temp_directory_path() /
            ("liquid-glass-live-support-" + std::to_string(nonce));
        require(std::filesystem::create_directories(root_ / ".git"),
            "temporary mock source root must be created");
    }

    ~TemporaryTree() {
        std::error_code ignored;
        std::filesystem::remove_all(root_, ignored);
    }

    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }

private:
    std::filesystem::path root_{};
};

void write_text(const std::filesystem::path& path, std::string_view value) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(stream), "test fixture file must open");
    stream << value;
    require(stream.good(), "test fixture file must be written");
}

[[nodiscard]] std::string read_text(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

[[nodiscard]] std::vector<std::uint8_t> read_bytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

void paint_marker_word(
    live_support::RgbaImage& image,
    const live_support::MarkerLayout& layout,
    const live_support::MarkerPlacement& placement,
    live_support::MarkerPlane plane,
    std::uint32_t nonce,
    std::uint8_t encoded_slot) {
    const std::uint64_t word = live_support::encode_marker_word(nonce, encoded_slot, plane);
    for (std::uint32_t bit = 0U; bit < 64U; ++bit) {
        const auto color = live_support::marker_color(
            plane,
            (word & (std::uint64_t{1U} << bit)) != 0U);
        const std::uint32_t cell_x = bit % live_support::marker_grid_extent;
        const std::uint32_t cell_y = bit / live_support::marker_grid_extent;
        for (std::uint32_t y = 0U; y < layout.cell_size; ++y) {
            for (std::uint32_t x = 0U; x < layout.cell_size; ++x) {
                const std::uint32_t pixel_x = placement.left + cell_x * layout.cell_size + x;
                const std::uint32_t pixel_y = placement.top + cell_y * layout.cell_size + y;
                image.pixels[static_cast<std::size_t>(pixel_y) * image.width + pixel_x] = color;
            }
        }
    }
}

void paint_marker_set(
    live_support::RgbaImage& image,
    const live_support::MarkerLayout& layout,
    live_support::MarkerPlane plane,
    std::uint32_t nonce) {
    for (const auto& placement : layout.placements) {
        paint_marker_word(image, layout, placement, plane, nonce, placement.slot);
    }
}

enum class MarkerTransform : std::uint8_t {
    rotate_90,
    rotate_180,
    mirror_horizontal,
};

void transform_marker(
    live_support::RgbaImage& image,
    const live_support::MarkerLayout& layout,
    const live_support::MarkerPlacement& placement,
    MarkerTransform transform) {
    const std::uint32_t extent = layout.cell_size * live_support::marker_grid_extent;
    std::vector<live_support::Rgba8> source(static_cast<std::size_t>(extent) * extent);
    for (std::uint32_t y = 0U; y < extent; ++y) {
        for (std::uint32_t x = 0U; x < extent; ++x) {
            source[static_cast<std::size_t>(y) * extent + x] = image.pixels[
                static_cast<std::size_t>(placement.top + y) * image.width + placement.left + x];
        }
    }
    for (std::uint32_t y = 0U; y < extent; ++y) {
        for (std::uint32_t x = 0U; x < extent; ++x) {
            std::uint32_t source_x{};
            std::uint32_t source_y{};
            switch (transform) {
            case MarkerTransform::rotate_90:
                source_x = y;
                source_y = extent - 1U - x;
                break;
            case MarkerTransform::rotate_180:
                source_x = extent - 1U - x;
                source_y = extent - 1U - y;
                break;
            case MarkerTransform::mirror_horizontal:
                source_x = extent - 1U - x;
                source_y = y;
                break;
            }
            image.pixels[
                static_cast<std::size_t>(placement.top + y) * image.width + placement.left + x] =
                source[static_cast<std::size_t>(source_y) * extent + source_x];
        }
    }
}

[[nodiscard]] live_support::RgbaImage marker_image(
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t nonce) {
    live_support::RgbaImage result{
        width,
        height,
        std::vector<live_support::Rgba8>(
            static_cast<std::size_t>(width) * height,
            live_support::Rgba8{7U, 9U, 11U, 255U}),
    };
    for (std::uint32_t y = 0U; y < height; ++y) {
        for (std::uint32_t x = 0U; x < width; ++x) {
            result.pixels[static_cast<std::size_t>(y) * width + x] =
                live_support::owned_background_color(x, y, nonce);
        }
    }
    return result;
}

live_support::EvidenceDirectoryRequest request_for(
    const TemporaryTree& tree,
    const std::filesystem::path& path,
    bool explicit_path) {
    return {tree.root(), tree.root(), path, explicit_path};
}

void test_provenance() {
    const std::string revision(40U, 'a');
    require(live_support::revision_is_known(revision),
        "a 40-digit hexadecimal revision must be known");
    require(!live_support::revision_is_known(std::string(40U, '0')),
        "an all-zero revision must remain unknown");
    require(!live_support::revision_is_known("unknown"),
        "a placeholder revision must remain unknown");
    require(live_support::exact_build_eligible({revision, false}),
        "a known clean revision must be exact-build eligible");
    require(!live_support::exact_build_eligible({revision, true}),
        "a dirty revision must not be exact-build eligible");
    require(live_support::paired_sample_budget_valid(2U, 0U) &&
            live_support::paired_sample_budget_valid(32U, 30U),
        "two post-warmup frames must satisfy the paired-sample budget");
    require(!live_support::paired_sample_budget_valid(2U, 1U) &&
            !live_support::paired_sample_budget_valid(1U, 2U),
        "an impossible paired-sample budget must be rejected before runtime");
}

void test_client_crop_mapping() {
    const live_support::PixelRect output{-1920, 0, 1920U, 1080U};
    const live_support::PixelRect client{-1440, 200, 960U, 540U};
    const auto mapping = live_support::map_matching_client_rects(
        output, client, client, 960U, 540U);
    require(mapping.valid && mapping.source_left == 480U && mapping.source_top == 200U,
        "matching physical clients must map exactly into output coordinates");

    auto overlay = client;
    ++overlay.left;
    require(!live_support::map_matching_client_rects(
        output, client, overlay, 960U, 540U).valid,
        "mismatched client rectangles must fail closed");
    require(!live_support::map_matching_client_rects(
        output, client, client, 959U, 540U).valid,
        "implicit scaling must be rejected");
    const live_support::PixelRect outside{-1440, 900, 960U, 540U};
    require(!live_support::map_matching_client_rects(
        output, outside, outside, 960U, 540U).valid,
        "a client not fully contained by the selected output must be rejected");
}

void test_marker_attestation() {
    constexpr std::uint32_t width = 320U;
    constexpr std::uint32_t height = 240U;
    constexpr std::uint32_t nonce = 0xA51C39E7U;
    const auto layout = live_support::make_marker_layout(width, height);
    require(layout.valid, "a review-size surface must fit five spatial nonce markers");
    require(!live_support::make_marker_layout(64U, 64U).valid,
        "a surface below the documented owned-pattern minimum must be rejected");
    for (std::size_t left = 0U; left < layout.placements.size(); ++left) {
        require(layout.placements[left].slot == left,
            "marker layout must preserve the oriented slot identity");
        for (std::size_t right = left + 1U; right < layout.placements.size(); ++right) {
            require(layout.placements[left].left != layout.placements[right].left ||
                    layout.placements[left].top != layout.placements[right].top,
                "marker sampling positions must be spatially distinct");
        }
    }

    auto image = marker_image(width, height, nonce);
    paint_marker_set(image, layout, live_support::MarkerPlane::background, nonce);
    const auto background = live_support::decode_marker_set(
        image.pixels, width, height, layout, live_support::MarkerPlane::background, nonce);
    const auto absent_overlay = live_support::decode_marker_set(
        image.pixels, width, height, layout, live_support::MarkerPlane::overlay, nonce);
    require(background.all_exact && background.exact_markers ==
            live_support::marker_slot_count && background.decoded_nonce == nonce,
        "all background slots must decode the requested nonce exactly");
    require(absent_overlay.exact_markers == 0U,
        "the background palette must not decode as the overlay sentinel namespace");
    const auto owned = live_support::validate_owned_background(image, layout, nonce);
    require(owned.valid_image && owned.passed && owned.mismatches == 0U,
        "the entire nonce-driven background ROI must validate pixel by pixel");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 101,
                .freshness = live_support::CandidateFrameFreshness::content,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = owned,
            }) ==
            live_support::CandidateAttestationStatus::pass,
        "a fresh owned background with no overlay sentinel must attest");

    auto misplaced = image;
    paint_marker_word(
        misplaced,
        layout,
        layout.placements[0],
        live_support::MarkerPlane::background,
        nonce,
        layout.placements[1].slot);
    const auto misplaced_decode = live_support::decode_marker_set(
        misplaced.pixels, width, height, layout,
        live_support::MarkerPlane::background, nonce);
    require(!misplaced_decode.all_exact && misplaced_decode.exact_markers ==
            live_support::marker_slot_count - 1U,
        "a marker carrying the wrong positional/orientation slot must fail closed");

    auto bit_flipped = image;
    const auto& placement = layout.placements[2];
    constexpr std::uint32_t bit = 17U;
    const std::uint64_t word = live_support::encode_marker_word(
        nonce, placement.slot, live_support::MarkerPlane::background);
    const auto opposite = live_support::marker_color(
        live_support::MarkerPlane::background,
        (word & (std::uint64_t{1U} << bit)) == 0U);
    const std::uint32_t cell_x = bit % live_support::marker_grid_extent;
    const std::uint32_t cell_y = bit / live_support::marker_grid_extent;
    for (std::uint32_t y = 0U; y < layout.cell_size; ++y) {
        for (std::uint32_t x = 0U; x < layout.cell_size; ++x) {
            const std::uint32_t pixel_x = placement.left + cell_x * layout.cell_size + x;
            const std::uint32_t pixel_y = placement.top + cell_y * layout.cell_size + y;
            bit_flipped.pixels[static_cast<std::size_t>(pixel_y) * width + pixel_x] = opposite;
        }
    }
    require(!live_support::decode_marker_set(
                bit_flipped.pixels, width, height, layout,
                live_support::MarkerPlane::background, nonce).all_exact,
        "a single encoded-cell bit flip must invalidate the marker CRC");

    for (const auto transform : std::array{
            MarkerTransform::rotate_90,
            MarkerTransform::rotate_180,
            MarkerTransform::mirror_horizontal}) {
        auto transformed = image;
        transform_marker(transformed, layout, layout.placements[3], transform);
        require(!live_support::decode_marker_set(
                    transformed.pixels, width, height, layout,
                    live_support::MarkerPlane::background, nonce).all_exact,
            "rotated or mirrored marker words must fail direction/position validation");
    }

    auto overlay_leak = image;
    paint_marker_word(
        overlay_leak,
        layout,
        layout.placements[4],
        live_support::MarkerPlane::overlay,
        nonce,
        layout.placements[4].slot);
    const auto leaked_background = live_support::decode_marker_set(
        overlay_leak.pixels, width, height, layout,
        live_support::MarkerPlane::background, nonce);
    const auto leaked_overlay = live_support::decode_marker_set(
        overlay_leak.pixels, width, height, layout,
        live_support::MarkerPlane::overlay, nonce);
    require(leaked_overlay.exact_markers == 1U &&
            live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 101,
                .freshness = live_support::CandidateFrameFreshness::content,
                .background = leaked_background,
                .overlay = leaked_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = live_support::validate_owned_background(
                    overlay_leak, layout, nonce),
            }) ==
                live_support::CandidateAttestationStatus::overlay_marker_leak,
        "one exact captured overlay sentinel must veto the whole candidate");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 0,
                .freshness = live_support::CandidateFrameFreshness::pointer_only,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = owned,
            }) ==
            live_support::CandidateAttestationStatus::pointer_only,
        "pointer-only metadata must not attest as desktop content");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 100,
                .freshness = live_support::CandidateFrameFreshness::content,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = owned,
            }) ==
            live_support::CandidateAttestationStatus::stale_timestamp,
        "a candidate timestamp not newer than its request must be stale");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 101,
                .freshness = live_support::CandidateFrameFreshness::invalid,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = owned,
            }) ==
            live_support::CandidateAttestationStatus::invalid_freshness,
        "an explicitly invalid backend freshness classification must fail closed");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 101,
                .freshness = live_support::CandidateFrameFreshness::none,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = owned,
            }) ==
            live_support::CandidateAttestationStatus::invalid_freshness,
        "missing backend freshness must fail closed rather than being reclassified");

    auto polluted = image;
    for (std::uint32_t y = 96U; y < 112U; ++y) {
        for (std::uint32_t x = 104U; x < 120U; ++x) {
            polluted.pixels[static_cast<std::size_t>(y) * width + x] =
                {255U, 0U, 0U, 255U};
        }
    }
    const auto polluted_report = live_support::validate_owned_background(
        polluted, layout, nonce);
    require(!polluted_report.passed && polluted_report.mismatches == 256U,
        "a foreign local rectangle must invalidate full-ROI ownership");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 101,
                .freshness = live_support::CandidateFrameFreshness::content,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = true,
                .owned_pattern = polluted_report,
            }) == live_support::CandidateAttestationStatus::owned_pattern_mismatch,
        "a locally polluted ROI must never authorize pixel persistence");
    require(live_support::evaluate_candidate_attestation({
                .capture_affinity_active = true,
                .request_qpc = 100,
                .last_present_qpc = 101,
                .freshness = live_support::CandidateFrameFreshness::content,
                .background = background,
                .overlay = absent_overlay,
                .calibration_topology_valid = false,
                .owned_pattern = owned,
            }) == live_support::CandidateAttestationStatus::topology_mismatch,
        "changed calibration z-order or rectangles must fail closed");
}

void test_premultiplied_alpha_and_tga() {
    live_support::RgbaImage valid{
        2U,
        1U,
        {
            {11U, 10U, 9U, 10U},
            {1U, 2U, 3U, 255U},
        },
    };
    const auto valid_report = live_support::validate_premultiplied_alpha(valid);
    require(valid_report.valid_image && valid_report.finite_and_in_range &&
            valid_report.passed && valid_report.violations == 0U &&
            valid_report.alpha_min == 10U && valid_report.alpha_max == 255U &&
            valid_report.maximum_excess == 1U,
        "one 8-bit LSB of premultiplied quantization tolerance must pass and be reported");

    auto invalid = valid;
    invalid.pixels[0] = {12U, 0U, 0U, 10U};
    const auto invalid_report = live_support::validate_premultiplied_alpha(invalid);
    require(invalid_report.valid_image && !invalid_report.passed &&
            invalid_report.violations == 1U && invalid_report.maximum_excess == 2U,
        "RGB exceeding alpha by two LSBs must fail premultiplied validation");
    auto bad_size = valid;
    bad_size.width = 3U;
    require(!live_support::validate_premultiplied_alpha(bad_size).valid_image,
        "an inconsistent RGBA extent must fail before pixel inspection");

    TemporaryTree tree;
    const auto tga = tree.root() / "valid.tga.tmp";
    const auto written = live_support::write_tga32(tga, valid);
    require(written.written() && written.cleanup.complete(),
        "a valid premultiplied RGBA image must write as TGA32");
    const auto bytes = read_bytes(tga);
    require(bytes.size() == 18U + 8U && bytes[2] == 2U &&
            bytes[12] == 2U && bytes[13] == 0U && bytes[14] == 1U &&
            bytes[15] == 0U && bytes[16] == 32U && bytes[17] == 0x28U,
        "TGA must be uncompressed 32-bit top-left RGBA with eight alpha bits");
    require(bytes[18] == 9U && bytes[19] == 10U && bytes[20] == 11U &&
            bytes[21] == 10U,
        "TGA pixels must preserve BGRA channel order including alpha");
    require(live_support::write_tga32(tga, valid).status ==
            live_support::TgaWriteStatus::rejected,
        "TGA writer must never overwrite an existing temporary or final member");

    const auto rejected = tree.root() / "rejected.tga.tmp";
    require(live_support::write_tga32(rejected, invalid).status ==
            live_support::TgaWriteStatus::rejected &&
            !std::filesystem::exists(rejected),
        "failed premultiplied validation must leave no pixel file behind");
}

void test_evidence_directories() {
    TemporaryTree tree;
    const auto first = live_support::create_evidence_directory(
        request_for(tree, "captures/m1-live", false));
    const auto second = live_support::create_evidence_directory(
        request_for(tree, "captures/m1-live", false));
    require(first.success && second.success && first.run_directory != second.run_directory,
        "default evidence runs must receive unique directories");
    require(live_support::path_is_within(first.captures_root, first.run_directory),
        "a run directory must remain within canonical captures");

    const auto explicit_first = live_support::create_evidence_directory(
        request_for(tree, "captures/review/run-a", true));
    const auto explicit_second = live_support::create_evidence_directory(
        request_for(tree, "captures/review/run-a", true));
    require(explicit_first.success && !explicit_second.success,
        "an explicit evidence destination must never be reused");

    const auto traversal = live_support::create_evidence_directory(
        request_for(tree, "captures/../escape", true));
    require(!traversal.success, "dot-component path traversal must be rejected");
    const auto absolute = live_support::create_evidence_directory(
        request_for(tree, tree.root() / "captures/absolute", true));
    require(!absolute.success, "absolute evidence destinations must be rejected");

    auto outside_request = request_for(tree, "captures/outside-cwd", true);
    outside_request.current_working_directory = std::filesystem::temp_directory_path();
    require(!live_support::create_evidence_directory(outside_request).success,
        "a current directory outside the build-time source root must be rejected");

    std::error_code link_error;
    const auto link_target = tree.root() / "link-target";
    std::filesystem::create_directory(link_target, link_error);
    if (!link_error) {
        const auto link = tree.root() / "captures" / "linked-output";
        std::filesystem::create_directory_symlink(link_target, link, link_error);
        if (!link_error) {
            require(!live_support::create_evidence_directory(
                request_for(tree, "captures/linked-output/run", true)).success,
                "a reparse or symlink evidence component must be rejected");
        }
    }
}

void test_atomic_package() {
    static_assert(std::is_nothrow_copy_constructible_v<live_support::EvidenceCleanupResult>);
    static_assert(noexcept(live_support::abort_evidence_package(
        std::declval<const live_support::EvidencePackageFiles&>())));
    static_assert(noexcept(live_support::abort_published_evidence_package(
        std::declval<const live_support::EvidencePackageFiles&>(), true)));
    TemporaryTree tree;
    const auto directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-a", true));
    require(directory.success, "package directory must be created");
    const auto files = live_support::package_files(directory.run_directory, ".tga");
    require(files.valid, "alpha-capable TGA must be an allowed capture extension");
    require(!live_support::package_files(directory.run_directory, "../escape").valid,
        "capture extensions containing path syntax must be rejected");
    write_text(files.evidence_temporary, "{\"runner_status\":\"PASS\"}\n");
    write_text(files.capture_temporary, "temporary TGA fixture");
    const auto published = live_support::finalize_evidence_package(
        files, true, "PASS", "NOT RUN");
    require(published.published() && published.cleanup.complete(),
        "a complete temporary package must publish atomically");
    require(std::filesystem::exists(files.evidence_final) &&
            std::filesystem::exists(files.capture_final) &&
            std::filesystem::exists(files.manifest_final),
        "published package members and completion manifest must exist");
    const std::string manifest = read_text(files.manifest_final);
    require(manifest.find("\"schema\":\"liquid-glass-evidence-package/v2\"") !=
                std::string::npos &&
            manifest.find("\"package_status\":\"COMPLETE\"") != std::string::npos &&
            manifest.find("\"runner_status\":\"PASS\"") != std::string::npos &&
            manifest.find("\"formal_lg_r1_status\":\"NOT RUN\"") != std::string::npos &&
            manifest.find("\"run_status\"") == std::string::npos,
        "completion manifest must be published last with COMPLETE status");
    const auto post_publication_abort =
        live_support::abort_published_evidence_package(files, true);
    require(post_publication_abort.status == live_support::EvidencePackageStatus::failed &&
            post_publication_abort.cleanup.complete() &&
            post_publication_abort.reason ==
                live_support::EvidencePackageReason::unexpected_exception &&
            !std::filesystem::exists(files.manifest_final) &&
            !std::filesystem::exists(files.evidence_final) &&
            !std::filesystem::exists(files.capture_final),
        "a modeled post-publication exception must revoke the manifest and all published members");

    const auto published_cleanup_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-published-cleanup", true));
    require(published_cleanup_directory.success,
        "post-publication cleanup-failure package directory must be created");
    const auto published_cleanup_files = live_support::package_files(
        published_cleanup_directory.run_directory, ".tga");
    write_text(published_cleanup_files.evidence_temporary, "published evidence");
    require(live_support::finalize_evidence_package(
                published_cleanup_files, false, "PASS", "NOT RUN").published(),
        "post-publication cleanup fixture must first publish a complete package");
    std::error_code replacement_error;
    require(std::filesystem::remove(
                published_cleanup_files.manifest_final, replacement_error) &&
            !replacement_error && std::filesystem::create_directory(
                published_cleanup_files.manifest_final, replacement_error) &&
            !replacement_error,
        "a non-empty manifest-name directory must model an undeletable published member");
    write_text(
        published_cleanup_files.manifest_final / "held-open-fixture", "fixture");
    const auto published_cleanup_incomplete =
        live_support::abort_published_evidence_package(published_cleanup_files, false);
    require(published_cleanup_incomplete.status ==
                live_support::EvidencePackageStatus::cleanup_incomplete &&
            published_cleanup_incomplete.cleanup.residual_count() == 1U &&
            published_cleanup_incomplete.cleanup.residual_member(0U) == "manifest.json" &&
            !std::filesystem::exists(published_cleanup_files.evidence_final) &&
            !std::filesystem::is_regular_file(published_cleanup_files.manifest_final),
        "post-publication cleanup failure must stay typed without leaving an admissible PASS manifest");

    const auto collision_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-b", true));
    require(collision_directory.success, "collision package directory must be created");
    const auto collision_files = live_support::package_files(
        collision_directory.run_directory, ".tga");
    write_text(collision_files.evidence_temporary, "new evidence");
    write_text(collision_files.evidence_final, "preexisting evidence");
    require(!live_support::finalize_evidence_package(
        collision_files, false, "NOT RUN", "NOT RUN").published(),
        "a final-name collision must fail instead of overwriting");
    require(read_text(collision_files.evidence_final) == "preexisting evidence",
        "collision handling must preserve preexisting final evidence");
    require(!std::filesystem::exists(collision_files.evidence_temporary),
        "collision handling must clean only this run's temporary file");

    const auto incomplete_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-c", true));
    require(incomplete_directory.success, "incomplete package directory must be created");
    const auto incomplete_files = live_support::package_files(
        incomplete_directory.run_directory, ".tga");
    write_text(incomplete_files.capture_temporary, "unpublishable pixels");
    require(!live_support::finalize_evidence_package(
                incomplete_files, true, "BLOCKED", "NOT RUN").published() &&
            !std::filesystem::exists(incomplete_files.capture_temporary) &&
            !std::filesystem::exists(incomplete_files.capture_final),
        "a failed package must remove this run's pixel temporary and publish no final capture");

    const auto cleanup_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-d", true));
    require(cleanup_directory.success, "cleanup-failure package directory must be created");
    const auto cleanup_files = live_support::package_files(
        cleanup_directory.run_directory, ".tga");
    require(std::filesystem::create_directory(cleanup_files.capture_temporary),
        "a non-empty directory must stand in for an undeletable temporary member");
    write_text(cleanup_files.capture_temporary / "held-open-fixture", "fixture");
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto cleanup_failed = live_support::finalize_evidence_package(
            cleanup_files, false, "FAIL", "NOT RUN");
        require(cleanup_failed.status == live_support::EvidencePackageStatus::cleanup_incomplete &&
                !cleanup_failed.published() &&
                cleanup_failed.cleanup.residual_count() == 1U &&
                cleanup_failed.cleanup.residual_member(0U) == "final.tga.tmp" &&
                cleanup_failed.reason ==
                    live_support::EvidencePackageReason::unexpected_capture_cleanup_failed &&
                !std::filesystem::exists(cleanup_files.manifest_final),
            "repeatable deletion failure must stay typed, list only a relative member, and publish no manifest");
    }

    const auto formal_pass_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-formal-pass", true));
    require(formal_pass_directory.success,
        "formal-pass rejection package directory must be created");
    const auto formal_pass_files = live_support::package_files(
        formal_pass_directory.run_directory, ".tga");
    write_text(formal_pass_files.evidence_temporary, "candidate evidence");
    const auto forbidden_formal_pass = live_support::finalize_evidence_package(
        formal_pass_files, false, "PASS", "PASS");
    require(!forbidden_formal_pass.published() &&
            forbidden_formal_pass.reason == live_support::EvidencePackageReason::invalid_request &&
            !std::filesystem::exists(formal_pass_files.evidence_temporary) &&
            !std::filesystem::exists(formal_pass_files.evidence_final) &&
            !std::filesystem::exists(formal_pass_files.manifest_final),
        "the source-stage package writer must reject an unreviewed formal LG-R1 PASS");

    const auto abort_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-e", true));
    require(abort_directory.success, "exception-abort package directory must be created");
    const auto abort_files = live_support::package_files(abort_directory.run_directory, ".tga");
    write_text(abort_files.evidence_temporary, "partial evidence");
    write_text(abort_files.capture_temporary, "private pixels");
    const auto aborted = live_support::abort_evidence_package(abort_files);
    require(aborted.status == live_support::EvidencePackageStatus::failed &&
            aborted.cleanup.complete() &&
            aborted.reason == live_support::EvidencePackageReason::unexpected_exception &&
            !std::filesystem::exists(abort_files.evidence_temporary) &&
            !std::filesystem::exists(abort_files.capture_temporary) &&
            !std::filesystem::exists(abort_files.manifest_final),
        "executable exception fencing must discard private temporaries and never publish a manifest");

    const auto abort_failure_directory = live_support::create_evidence_directory(
        request_for(tree, "captures/package/run-f", true));
    require(abort_failure_directory.success,
        "exception cleanup-failure package directory must be created");
    const auto abort_failure_files = live_support::package_files(
        abort_failure_directory.run_directory, ".tga");
    require(std::filesystem::create_directory(abort_failure_files.capture_temporary),
        "a non-empty private temporary directory must model exception cleanup failure");
    write_text(abort_failure_files.capture_temporary / "held-open-fixture", "fixture");
    const auto aborted_incomplete = live_support::abort_evidence_package(abort_failure_files);
    require(aborted_incomplete.status ==
                live_support::EvidencePackageStatus::cleanup_incomplete &&
            aborted_incomplete.cleanup.residual_count() == 1U &&
            aborted_incomplete.cleanup.residual_member(0U) == "final.tga.tmp" &&
            !std::filesystem::exists(abort_failure_files.manifest_final),
        "exception cleanup failure must remain typed and report only the relative residual member");
}

}  // namespace

int main() {
    test_provenance();
    test_client_crop_mapping();
    test_marker_attestation();
    test_premultiplied_alpha_and_tga();
    test_evidence_directories();
    test_atomic_package();
    std::cout << "PASS: Windows live provenance, crop, and evidence contracts\n";
    return EXIT_SUCCESS;
}
