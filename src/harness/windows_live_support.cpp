#include "windows_live_support.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <system_error>
#include <vector>

namespace liquid_glass::harness::live_support {
namespace {

constexpr std::uint32_t kMarkerMinimumCellSize = 4U;
constexpr int kMarkerColorTolerance = 72;
constexpr std::uint8_t kOwnedPatternColorTolerance = 8U;

[[nodiscard]] bool color_near(const Rgba8& value, const Rgba8& expected) noexcept {
    return std::abs(static_cast<int>(value.red) - static_cast<int>(expected.red)) <=
            kMarkerColorTolerance &&
        std::abs(static_cast<int>(value.green) - static_cast<int>(expected.green)) <=
            kMarkerColorTolerance &&
        std::abs(static_cast<int>(value.blue) - static_cast<int>(expected.blue)) <=
            kMarkerColorTolerance;
}

[[nodiscard]] bool classify_marker_cell(
    std::span<const Rgba8> pixels,
    std::uint32_t width,
    std::uint32_t height,
    const MarkerPlacement& placement,
    std::uint32_t cell_size,
    std::uint32_t cell_x,
    std::uint32_t cell_y,
    MarkerPlane plane,
    bool& one) noexcept {
    const std::uint32_t inset = std::max(1U, cell_size / 4U);
    const std::uint32_t left = placement.left + cell_x * cell_size + inset;
    const std::uint32_t top = placement.top + cell_y * cell_size + inset;
    const std::uint32_t right = placement.left + (cell_x + 1U) * cell_size - inset;
    const std::uint32_t bottom = placement.top + (cell_y + 1U) * cell_size - inset;
    if (left >= right || top >= bottom || right > width || bottom > height ||
        pixels.size() != static_cast<std::size_t>(width) * height) {
        return false;
    }
    std::uint64_t red{};
    std::uint64_t green{};
    std::uint64_t blue{};
    std::uint64_t count{};
    for (std::uint32_t y = top; y < bottom; ++y) {
        for (std::uint32_t x = left; x < right; ++x) {
            const auto& pixel = pixels[static_cast<std::size_t>(y) * width + x];
            red += pixel.red;
            green += pixel.green;
            blue += pixel.blue;
            ++count;
        }
    }
    if (count == 0U) {
        return false;
    }
    const Rgba8 average{
        static_cast<std::uint8_t>(red / count),
        static_cast<std::uint8_t>(green / count),
        static_cast<std::uint8_t>(blue / count),
        255U,
    };
    const bool near_zero = color_near(average, marker_color(plane, false));
    const bool near_one = color_near(average, marker_color(plane, true));
    if (near_zero == near_one) {
        return false;
    }
    one = near_one;
    return true;
}

[[nodiscard]] bool decode_marker_word(
    std::span<const Rgba8> pixels,
    std::uint32_t width,
    std::uint32_t height,
    const MarkerPlacement& placement,
    std::uint32_t cell_size,
    MarkerPlane plane,
    std::uint32_t expected_nonce,
    std::uint32_t& decoded_nonce) noexcept {
    std::uint64_t word{};
    for (std::uint32_t bit_index = 0U;
         bit_index < marker_protocol::cell_capacity;
         ++bit_index) {
        bool one{};
        if (!classify_marker_cell(
                pixels,
                width,
                height,
                placement,
                cell_size,
                marker_protocol::bit_column(bit_index),
                marker_protocol::bit_row(bit_index),
                plane,
                one)) {
            return false;
        }
        if (one) {
            word |= std::uint64_t{1U} << bit_index;
        }
    }
    const auto decoded = marker_protocol::decode(word, {
        expected_nonce,
        placement.slot,
        plane,
        marker_protocol_version,
    });
    if (decoded.valid()) {
        decoded_nonce = decoded.nonce;
    }
    return decoded.valid();
}

[[nodiscard]] std::int64_t right_edge(const PixelRect& rectangle) noexcept {
    return static_cast<std::int64_t>(rectangle.left) + rectangle.width;
}

[[nodiscard]] std::int64_t bottom_edge(const PixelRect& rectangle) noexcept {
    return static_cast<std::int64_t>(rectangle.top) + rectangle.height;
}

[[nodiscard]] bool component_equal(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept {
#if defined(_WIN32)
    const std::wstring& left_value = left.native();
    const std::wstring& right_value = right.native();
    return CompareStringOrdinal(
        left_value.c_str(),
        static_cast<int>(left_value.size()),
        right_value.c_str(),
        static_cast<int>(right_value.size()),
        TRUE) == CSTR_EQUAL;
#else
    return left == right;
#endif
}

[[nodiscard]] bool is_reparse_or_symlink(
    const std::filesystem::path& path,
    std::error_code& error) {
    error.clear();
    const auto status = std::filesystem::symlink_status(path, error);
    if (error) {
        return false;
    }
    if (std::filesystem::is_symlink(status)) {
        return true;
    }
#if defined(_WIN32)
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return false;
    }
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0U;
#else
    return false;
#endif
}

[[nodiscard]] bool validate_existing_directory(
    const std::filesystem::path& path,
    std::string& reason) {
    std::error_code error;
    if (!std::filesystem::exists(path, error) || error ||
        !std::filesystem::is_directory(path, error) || error) {
        reason = "required directory does not exist: " + path.generic_string();
        return false;
    }
    if (is_reparse_or_symlink(path, error)) {
        reason = "reparse points and symlinks are forbidden: " + path.generic_string();
        return false;
    }
    if (error) {
        reason = "cannot inspect directory attributes: " + path.generic_string();
        return false;
    }
    return true;
}

[[nodiscard]] bool validate_no_reparse_components(
    const std::filesystem::path& path,
    std::string& reason) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error).lexically_normal();
    if (error) {
        reason = "cannot resolve path for reparse inspection: " + path.generic_string();
        return false;
    }
    std::filesystem::path current = absolute.root_path();
    for (const auto& component : absolute.relative_path()) {
        current /= component;
        if (is_reparse_or_symlink(current, error)) {
            reason = "reparse points and symlinks are forbidden: " + current.generic_string();
            return false;
        }
        if (error) {
            reason = "cannot inspect path component attributes: " + current.generic_string();
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool ensure_child_directory(
    const std::filesystem::path& canonical_captures_root,
    const std::filesystem::path& path,
    std::string& reason) {
    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        if (error || !validate_existing_directory(path, reason)) {
            return false;
        }
    } else {
        error.clear();
        if (!std::filesystem::create_directory(path, error) || error) {
            reason = "cannot create evidence directory component: " + path.generic_string();
            return false;
        }
        if (!validate_existing_directory(path, reason)) {
            return false;
        }
    }
    error.clear();
    const auto canonical_path = std::filesystem::canonical(path, error);
    if (error || !path_is_within(canonical_captures_root, canonical_path)) {
        reason = "evidence path escaped canonical captures root";
        return false;
    }
    return true;
}

[[nodiscard]] std::string unique_run_name(std::uint32_t attempt) {
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
#if defined(_WIN32)
    const std::uint32_t process_id = GetCurrentProcessId();
#else
    const std::uint32_t process_id = 0U;
#endif
    std::ostringstream value;
    value << "run-" << milliseconds << '-' << process_id << '-' << attempt;
    return value.str();
}

void assign_relative_member(
    EvidenceCleanupResult::RelativeMember& destination,
    const std::filesystem::path& path) noexcept {
    const auto& native = path.native();
    std::size_t start = native.size();
    while (start > 0U && native[start - 1U] !=
            static_cast<std::filesystem::path::value_type>('/') &&
        native[start - 1U] != static_cast<std::filesystem::path::value_type>('\\')) {
        --start;
    }
    std::size_t length{};
    for (std::size_t index = start;
         index < native.size() && length < EvidenceCleanupResult::maximum_member_name;
         ++index) {
        const auto value = static_cast<std::uint32_t>(native[index]);
        if (value < 0x20U || value > 0x7EU) {
            length = 0U;
            break;
        }
        destination.name[length++] = static_cast<char>(value);
    }
    if (length == 0U) {
        constexpr std::string_view fallback{"unknown_member"};
        std::copy(fallback.begin(), fallback.end(), destination.name.begin());
        length = fallback.size();
    }
    destination.length = static_cast<std::uint8_t>(length);
    destination.name[length] = '\0';
}

void record_cleanup_residual(
    EvidenceCleanupResult& result,
    const std::filesystem::path& path) noexcept {
    EvidenceCleanupResult::RelativeMember member{};
    assign_relative_member(member, path);
    for (std::size_t index = 0U; index < result.residual_member_count; ++index) {
        if (result.residual_members[index].view() == member.view()) {
            result.status = EvidenceCleanupStatus::incomplete;
            return;
        }
    }
    if (result.residual_member_count < result.residual_members.size()) {
        result.residual_members[result.residual_member_count++] = member;
    } else {
        result.residual_overflow = true;
    }
    result.status = EvidenceCleanupStatus::incomplete;
}

void remove_if_present(
    const std::filesystem::path& path,
    EvidenceCleanupResult& result) noexcept {
    if (path.empty()) {
        return;
    }
    try {
        std::error_code error;
        const bool existed = std::filesystem::exists(path, error);
        if (error) {
            record_cleanup_residual(result, path);
            return;
        }
        if (!existed) {
            return;
        }
        const bool removed = std::filesystem::remove(path, error);
        if (removed && !error) {
            return;
        }
        error.clear();
        const bool remains = std::filesystem::exists(path, error);
        if (error || remains) {
            record_cleanup_residual(result, path);
        }
    } catch (...) {
        record_cleanup_residual(result, path);
    }
}

[[nodiscard]] EvidenceCleanupResult discard_temporary_files(
    const EvidencePackageFiles& files) noexcept {
    EvidenceCleanupResult result{};
    remove_if_present(files.manifest_temporary, result);
    remove_if_present(files.evidence_temporary, result);
    remove_if_present(files.capture_temporary, result);
    return result;
}

void merge_cleanup(
    EvidenceCleanupResult& destination,
    const EvidenceCleanupResult& source) noexcept {
    for (std::size_t source_index = 0U;
         source_index < source.residual_member_count;
         ++source_index) {
        const auto member = source.residual_members[source_index];
        bool found{};
        for (std::size_t destination_index = 0U;
             destination_index < destination.residual_member_count;
             ++destination_index) {
            found = found ||
                destination.residual_members[destination_index].view() == member.view();
        }
        if (!found && destination.residual_member_count < destination.residual_members.size()) {
            destination.residual_members[destination.residual_member_count++] = member;
        } else if (!found) {
            destination.residual_overflow = true;
        }
    }
    destination.residual_overflow = destination.residual_overflow || source.residual_overflow;
    if (!source.complete()) {
        destination.status = EvidenceCleanupStatus::incomplete;
    }
}

[[nodiscard]] bool destination_exists(
    const std::filesystem::path& path,
    std::error_code& error) {
    error.clear();
    const bool exists = std::filesystem::exists(path, error);
    return exists || static_cast<bool>(error);
}

[[nodiscard]] bool valid_run_status(std::string_view status) noexcept {
    return status == "PASS" || status == "FAIL" || status == "NOT RUN" ||
        status == "BLOCKED";
}

[[nodiscard]] bool valid_source_stage_formal_lg_r1_status(
    std::string_view status) noexcept {
    return status == "NOT RUN";
}

[[nodiscard]] bool valid_capture_extension(std::string_view extension) noexcept {
    return extension == ".ppm" || extension == ".pam" || extension == ".tga";
}

}  // namespace

bool revision_is_known(std::string_view revision) noexcept {
    if (revision.size() != 40U && revision.size() != 64U) {
        return false;
    }
    bool nonzero{};
    for (const char raw_character : revision) {
        const auto character = static_cast<unsigned char>(raw_character);
        if (std::isxdigit(character) == 0) {
            return false;
        }
        nonzero = nonzero || character != static_cast<unsigned char>('0');
    }
    return nonzero;
}

bool exact_build_eligible(const SourceProvenance& provenance) noexcept {
    return revision_is_known(provenance.revision) && !provenance.dirty;
}

bool paired_sample_budget_valid(
    std::uint32_t frame_limit,
    std::uint32_t warmup_frames) noexcept {
    return frame_limit >= warmup_frames && frame_limit - warmup_frames >= 2U;
}

MarkerLayout make_marker_layout(
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t cell_size) noexcept {
    MarkerLayout result{};
    result.cell_size = cell_size;
    if (cell_size < kMarkerMinimumCellSize || cell_size > 1'024U) {
        result.reason = "marker cell size is unsupported";
        return result;
    }
    const std::uint32_t marker_size = cell_size * marker_grid_extent;
    const std::uint32_t margin = std::max(cell_size * 2U, 8U);
    if (width < marker_size * 3U + margin * 2U ||
        height < marker_size * 3U + margin * 2U) {
        result.reason = "surface is too small for five separated nonce markers";
        return result;
    }
    const std::uint32_t right = width - margin - marker_size;
    const std::uint32_t bottom = height - margin - marker_size;
    const std::uint32_t center_x = (width - marker_size) / 2U;
    const std::uint32_t center_y = (height - marker_size) / 2U;
    result.placements = {{
        {0U, margin, margin},
        {1U, right, margin},
        {2U, right, bottom},
        {3U, margin, bottom},
        {4U, center_x, center_y},
    }};
    result.valid = true;
    return result;
}

std::uint64_t encode_marker_word(
    std::uint32_t nonce,
    std::uint8_t slot,
    MarkerPlane plane) noexcept {
    return marker_protocol::encode(nonce, slot, plane);
}

Rgba8 marker_color(MarkerPlane plane, bool one) noexcept {
    if (plane == MarkerPlane::background) {
        return one ? Rgba8{224U, 238U, 58U, 255U} : Rgba8{18U, 52U, 96U, 255U};
    }
    return one ? Rgba8{24U, 238U, 226U, 255U} : Rgba8{235U, 24U, 198U, 255U};
}

Rgba8 owned_background_color(
    std::uint32_t x,
    std::uint32_t y,
    std::uint32_t nonce) noexcept {
    const std::uint32_t tile_x = x / owned_pattern_tile_extent;
    const std::uint32_t tile_y = y / owned_pattern_tile_extent;
    std::uint32_t mixed = nonce ^ (tile_x * 0x9E3779B9U) ^
        (tile_y * 0x85EBCA6BU) ^ ((tile_x + tile_y) * 0xC2B2AE35U);
    mixed ^= mixed >> 16U;
    mixed *= 0x7FEB352DU;
    mixed ^= mixed >> 15U;
    mixed *= 0x846CA68BU;
    mixed ^= mixed >> 16U;
    return {
        static_cast<std::uint8_t>(28U + (mixed & 0x7FU)),
        static_cast<std::uint8_t>(36U + ((mixed >> 8U) & 0x7FU)),
        static_cast<std::uint8_t>(44U + ((mixed >> 16U) & 0x7FU)),
        255U,
    };
}

MarkerSetDecode decode_marker_set(
    std::span<const Rgba8> pixels,
    std::uint32_t width,
    std::uint32_t height,
    const MarkerLayout& layout,
    MarkerPlane plane,
    std::uint32_t expected_nonce) noexcept {
    MarkerSetDecode result{};
    result.expected_nonce = expected_nonce;
    if (!layout.valid || pixels.size() != static_cast<std::size_t>(width) * height) {
        result.reason = "marker image or layout is invalid";
        result.invalid_markers = marker_slot_count;
        return result;
    }
    std::uint32_t unanimous_nonce{};
    for (const auto& placement : layout.placements) {
        std::uint32_t decoded_nonce{};
        if (decode_marker_word(
                pixels,
                width,
                height,
                placement,
                layout.cell_size,
                plane,
                expected_nonce,
                decoded_nonce)) {
            if (result.exact_markers == 0U) {
                unanimous_nonce = decoded_nonce;
            } else if (decoded_nonce != unanimous_nonce) {
                ++result.invalid_markers;
                continue;
            }
            ++result.exact_markers;
        } else {
            ++result.invalid_markers;
        }
    }
    result.all_exact = result.exact_markers == marker_slot_count;
    if (result.all_exact) {
        result.decoded_nonce = unanimous_nonce;
    }
    if (!result.all_exact) {
        result.reason = "one or more spatial marker words failed nonce/slot/orientation/CRC validation";
    }
    return result;
}

OwnedPatternReport validate_owned_background(
    const RgbaImage& image,
    const MarkerLayout& layout,
    std::uint32_t expected_nonce) noexcept {
    OwnedPatternReport result{};
    const std::uint64_t expected_pixels =
        static_cast<std::uint64_t>(image.width) * image.height;
    if (!layout.valid || image.width == 0U || image.height == 0U ||
        expected_pixels != image.pixels.size()) {
        return result;
    }

    for (const auto& placement : layout.placements) {
        const std::uint64_t marker_extent =
            static_cast<std::uint64_t>(layout.cell_size) * marker_grid_extent;
        if (static_cast<std::uint64_t>(placement.left) + marker_extent > image.width ||
            static_cast<std::uint64_t>(placement.top) + marker_extent > image.height) {
            return result;
        }
    }

    result.valid_image = true;
    result.pixels = expected_pixels;
    for (std::uint32_t y = 0U; y < image.height; ++y) {
        for (std::uint32_t x = 0U; x < image.width; ++x) {
            Rgba8 wanted = owned_background_color(x, y, expected_nonce);
            for (const auto& placement : layout.placements) {
                const std::uint32_t marker_extent = layout.cell_size * marker_grid_extent;
                if (x < placement.left || y < placement.top ||
                    x >= placement.left + marker_extent ||
                    y >= placement.top + marker_extent) {
                    continue;
                }
                const std::uint32_t cell_x = (x - placement.left) / layout.cell_size;
                const std::uint32_t cell_y = (y - placement.top) / layout.cell_size;
                const std::uint32_t bit = marker_protocol::bit_index(cell_x, cell_y);
                const std::uint64_t word = encode_marker_word(
                    expected_nonce,
                    placement.slot,
                    MarkerPlane::background);
                wanted = marker_color(
                    MarkerPlane::background,
                    (word & (std::uint64_t{1U} << bit)) != 0U);
                break;
            }
            const auto& actual = image.pixels[static_cast<std::size_t>(y) * image.width + x];
            const std::uint8_t maximum_error = static_cast<std::uint8_t>(std::max({
                std::abs(static_cast<int>(actual.red) - static_cast<int>(wanted.red)),
                std::abs(static_cast<int>(actual.green) - static_cast<int>(wanted.green)),
                std::abs(static_cast<int>(actual.blue) - static_cast<int>(wanted.blue)),
            }));
            result.maximum_channel_error = std::max(
                result.maximum_channel_error,
                maximum_error);
            if (maximum_error > kOwnedPatternColorTolerance) {
                ++result.mismatches;
            }
        }
    }
    result.passed = result.mismatches == 0U;
    return result;
}

CandidateAttestationStatus evaluate_candidate_attestation(
    const CandidateAttestationInput& input) noexcept {
    if (!input.capture_affinity_active) {
        return CandidateAttestationStatus::affinity_missing;
    }
    if (!input.calibration_topology_valid) {
        return CandidateAttestationStatus::topology_mismatch;
    }
    if (input.freshness == CandidateFrameFreshness::pointer_only) {
        return CandidateAttestationStatus::pointer_only;
    }
    if (input.freshness != CandidateFrameFreshness::content) {
        return CandidateAttestationStatus::invalid_freshness;
    }
    if (input.request_qpc <= 0 || input.last_present_qpc <= input.request_qpc) {
        return CandidateAttestationStatus::stale_timestamp;
    }
    if (input.overlay.exact_markers != 0U) {
        return CandidateAttestationStatus::overlay_marker_leak;
    }
    if (!input.background.all_exact) {
        return CandidateAttestationStatus::background_marker_mismatch;
    }
    if (!input.owned_pattern.valid_image || !input.owned_pattern.passed) {
        return CandidateAttestationStatus::owned_pattern_mismatch;
    }
    return CandidateAttestationStatus::pass;
}

std::uint64_t rgba_digest(std::span<const Rgba8> pixels) noexcept {
    std::uint64_t digest = 14695981039346656037ULL;
    for (const auto& pixel : pixels) {
        for (const std::uint8_t channel :
            std::array{pixel.red, pixel.green, pixel.blue, pixel.alpha}) {
            digest ^= channel;
            digest *= 1099511628211ULL;
        }
    }
    return digest;
}

PremultipliedAlphaReport validate_premultiplied_alpha(const RgbaImage& image) noexcept {
    PremultipliedAlphaReport result{};
    const std::uint64_t expected = static_cast<std::uint64_t>(image.width) * image.height;
    if (image.width == 0U || image.height == 0U || expected != image.pixels.size()) {
        return result;
    }
    result.valid_image = true;
    result.finite_and_in_range = true;
    result.pixels = expected;
    result.alpha_min = 255U;
    for (const auto& pixel : image.pixels) {
        result.alpha_min = std::min(result.alpha_min, pixel.alpha);
        result.alpha_max = std::max(result.alpha_max, pixel.alpha);
        const std::uint8_t maximum_rgb = std::max({pixel.red, pixel.green, pixel.blue});
        const std::uint8_t excess = maximum_rgb > pixel.alpha
            ? static_cast<std::uint8_t>(maximum_rgb - pixel.alpha)
            : 0U;
        result.maximum_excess = std::max(result.maximum_excess, excess);
        if (excess > 1U) {
            ++result.violations;
        }
    }
    result.passed = result.violations == 0U;
    return result;
}

const char* tga_write_reason(TgaWriteReason reason) noexcept {
    switch (reason) {
    case TgaWriteReason::none:
        return "none";
    case TgaWriteReason::invalid_input:
        return "TGA input is invalid or not premultiplied RGBA8";
    case TgaWriteReason::destination_unavailable:
        return "TGA destination already exists or cannot be inspected";
    case TgaWriteReason::create_failed:
        return "TGA temporary file could not be created";
    case TgaWriteReason::write_failed:
        return "TGA temporary write failed";
    case TgaWriteReason::close_failed:
        return "TGA temporary close failed";
    case TgaWriteReason::length_verification_failed:
        return "TGA temporary length verification failed";
    case TgaWriteReason::unexpected_exception:
        return "TGA write aborted by an exception";
    }
    return "unknown TGA failure";
}

TgaWriteResult write_tga32(
    const std::filesystem::path& path,
    const RgbaImage& image) noexcept {
    TgaWriteResult result{};
    const auto fail_after_creation = [&](TgaWriteReason reason) noexcept {
        result.reason = reason;
        remove_if_present(path, result.cleanup);
        result.status = result.cleanup.complete()
            ? TgaWriteStatus::failed
            : TgaWriteStatus::cleanup_incomplete;
        return result;
    };
    try {
    const auto report = validate_premultiplied_alpha(image);
    if (!report.valid_image || !report.finite_and_in_range || !report.passed ||
        image.width > 65'535U || image.height > 65'535U) {
        result.status = TgaWriteStatus::rejected;
        result.reason = TgaWriteReason::invalid_input;
        return result;
    }
    std::error_code error;
    if (std::filesystem::exists(path, error) || error) {
        result.status = TgaWriteStatus::rejected;
        result.reason = TgaWriteReason::destination_unavailable;
        return result;
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        return fail_after_creation(TgaWriteReason::create_failed);
    }
    std::array<std::uint8_t, 18> header{};
    header[2] = 2U;
    header[12] = static_cast<std::uint8_t>(image.width & 0xFFU);
    header[13] = static_cast<std::uint8_t>((image.width >> 8U) & 0xFFU);
    header[14] = static_cast<std::uint8_t>(image.height & 0xFFU);
    header[15] = static_cast<std::uint8_t>((image.height >> 8U) & 0xFFU);
    header[16] = 32U;
    header[17] = 0x28U;
    stream.write(reinterpret_cast<const char*>(header.data()),
        static_cast<std::streamsize>(header.size()));
    for (const auto& pixel : image.pixels) {
        const std::array<std::uint8_t, 4> bgra{
            pixel.blue,
            pixel.green,
            pixel.red,
            pixel.alpha,
        };
        stream.write(reinterpret_cast<const char*>(bgra.data()),
            static_cast<std::streamsize>(bgra.size()));
    }
    stream.flush();
    if (!stream.good()) {
        stream.close();
        return fail_after_creation(TgaWriteReason::write_failed);
    }
    stream.close();
    if (stream.fail()) {
        return fail_after_creation(TgaWriteReason::close_failed);
    }
    error.clear();
    const std::uintmax_t expected_size = 18U +
        static_cast<std::uintmax_t>(image.width) * image.height * 4U;
    const std::uintmax_t actual_size = std::filesystem::file_size(path, error);
    if (error || actual_size != expected_size) {
        return fail_after_creation(TgaWriteReason::length_verification_failed);
    }
    result.status = TgaWriteStatus::written;
    result.reason = TgaWriteReason::none;
    return result;
    } catch (...) {
        return fail_after_creation(TgaWriteReason::unexpected_exception);
    }
}

bool same_rect(const PixelRect& left, const PixelRect& right) noexcept {
    return left.left == right.left && left.top == right.top && left.width == right.width &&
        left.height == right.height;
}

bool contains_rect(const PixelRect& outer, const PixelRect& inner) noexcept {
    if (outer.width == 0U || outer.height == 0U || inner.width == 0U || inner.height == 0U) {
        return false;
    }
    return static_cast<std::int64_t>(inner.left) >= outer.left &&
        static_cast<std::int64_t>(inner.top) >= outer.top &&
        right_edge(inner) <= right_edge(outer) && bottom_edge(inner) <= bottom_edge(outer);
}

CropMapping map_matching_client_rects(
    const PixelRect& output,
    const PixelRect& background,
    const PixelRect& overlay,
    std::uint32_t requested_width,
    std::uint32_t requested_height) noexcept {
    CropMapping result{};
    if (!same_rect(background, overlay)) {
        result.reason = "background and overlay physical client rectangles differ";
        return result;
    }
    if (overlay.width != requested_width || overlay.height != requested_height) {
        result.reason = "physical client size differs from the requested surface; scaling is forbidden";
        return result;
    }
    if (!contains_rect(output, overlay)) {
        result.reason = "physical client rectangle is outside the selected output";
        return result;
    }
    result.valid = true;
    result.source_left = static_cast<std::uint32_t>(
        static_cast<std::int64_t>(overlay.left) - output.left);
    result.source_top = static_cast<std::uint32_t>(
        static_cast<std::int64_t>(overlay.top) - output.top);
    result.width = overlay.width;
    result.height = overlay.height;
    return result;
}

bool path_is_within(
    const std::filesystem::path& parent,
    const std::filesystem::path& child) {
    const auto normalized_parent = parent.lexically_normal();
    const auto normalized_child = child.lexically_normal();
    auto parent_component = normalized_parent.begin();
    auto child_component = normalized_child.begin();
    for (; parent_component != normalized_parent.end(); ++parent_component, ++child_component) {
        if (child_component == normalized_child.end() ||
            !component_equal(*parent_component, *child_component)) {
            return false;
        }
    }
    return true;
}

EvidenceDirectoryResult create_evidence_directory(
    const EvidenceDirectoryRequest& request) {
    EvidenceDirectoryResult result{};
    if (!validate_no_reparse_components(request.source_root, result.reason) ||
        !validate_no_reparse_components(request.current_working_directory, result.reason)) {
        return result;
    }
    std::error_code error;
    result.source_root = std::filesystem::canonical(request.source_root, error);
    if (error || !validate_existing_directory(result.source_root, result.reason)) {
        if (result.reason.empty()) {
            result.reason = "build-time source root is unavailable";
        }
        return result;
    }
    if (!std::filesystem::exists(result.source_root / ".git", error) || error) {
        result.reason = "build-time source root is not a Git worktree";
        return result;
    }
    const auto canonical_cwd = std::filesystem::canonical(
        request.current_working_directory,
        error);
    if (error || !path_is_within(result.source_root, canonical_cwd)) {
        result.reason = "current working directory is outside the build-time source root";
        return result;
    }

    const auto captures_candidate = result.source_root / "captures";
    if (std::filesystem::exists(captures_candidate, error)) {
        if (error || !validate_existing_directory(captures_candidate, result.reason)) {
            return result;
        }
    } else {
        error.clear();
        if (!std::filesystem::create_directory(captures_candidate, error) || error ||
            !validate_existing_directory(captures_candidate, result.reason)) {
            if (result.reason.empty()) {
                result.reason = "cannot create canonical captures root";
            }
            return result;
        }
    }
    result.captures_root = std::filesystem::canonical(captures_candidate, error);
    if (error || !path_is_within(result.source_root, result.captures_root)) {
        result.reason = "canonical captures root escaped the source tree";
        return result;
    }

    auto raw_requested = request.requested_relative_path;
    if (raw_requested.empty()) {
        raw_requested = std::filesystem::path{"captures"} / "m1-live";
    }
    for (const auto& raw_component : raw_requested) {
        if (raw_component == std::filesystem::path{"."} ||
            raw_component == std::filesystem::path{".."} || raw_component.empty()) {
            result.reason = "dot or empty evidence path components are forbidden";
            return result;
        }
    }
    auto requested = raw_requested.lexically_normal();
    if (requested.is_absolute()) {
        result.reason = "absolute evidence paths are forbidden";
        return result;
    }
    auto component = requested.begin();
    if (component == requested.end() || *component != std::filesystem::path{"captures"}) {
        result.reason = "evidence path must begin with captures/";
        return result;
    }
    ++component;
    if (component == requested.end()) {
        result.reason = "the captures root itself cannot be a run directory";
        return result;
    }

    std::filesystem::path parent = result.captures_root;
    std::vector<std::filesystem::path> components;
    for (; component != requested.end(); ++component) {
        if (*component == std::filesystem::path{"."} ||
            *component == std::filesystem::path{".."} || component->empty()) {
            result.reason = "dot or empty evidence path components are forbidden";
            return result;
        }
        components.push_back(*component);
    }
    const std::size_t parent_count = request.explicit_path
        ? components.size() - 1U
        : components.size();
    for (std::size_t index = 0U; index < parent_count; ++index) {
        parent /= components[index];
        if (!ensure_child_directory(result.captures_root, parent, result.reason)) {
            return result;
        }
    }

    if (request.explicit_path) {
        const auto run_candidate = parent / components.back();
        error.clear();
        if (std::filesystem::exists(run_candidate, error) || error) {
            result.reason = "explicit evidence directory already exists";
            return result;
        }
        if (!std::filesystem::create_directory(run_candidate, error) || error) {
            result.reason = "cannot create explicit evidence directory";
            return result;
        }
        result.run_directory = std::filesystem::canonical(run_candidate, error);
    } else {
        for (std::uint32_t attempt = 0U; attempt < 100U; ++attempt) {
            const auto run_candidate = parent / unique_run_name(attempt);
            error.clear();
            if (std::filesystem::create_directory(run_candidate, error) && !error) {
                result.run_directory = std::filesystem::canonical(run_candidate, error);
                break;
            }
            if (error && error != std::errc::file_exists) {
                result.reason = "cannot create unique evidence directory";
                return result;
            }
        }
    }
    if (error || result.run_directory.empty() ||
        !path_is_within(result.captures_root, result.run_directory) ||
        !validate_existing_directory(result.run_directory, result.reason)) {
        if (result.reason.empty()) {
            result.reason = "new evidence directory failed canonical containment checks";
        }
        return result;
    }
    result.success = true;
    return result;
}

EvidencePackageFiles package_files(
    const std::filesystem::path& run_directory,
    std::string_view capture_extension) {
    std::string extension{capture_extension};
    if (extension.empty() || extension.front() != '.') {
        extension.insert(extension.begin(), '.');
    }
    if (!valid_capture_extension(extension)) {
        return {};
    }
    return {
        true,
        run_directory / "evidence.json.tmp",
        run_directory / "evidence.json",
        run_directory / ("final" + extension + ".tmp"),
        run_directory / ("final" + extension),
        run_directory / "manifest.json.tmp",
        run_directory / "manifest.json",
    };
}

EvidenceCleanupResult discard_evidence_package(const EvidencePackageFiles& files) noexcept {
    // This public cleanup is deliberately limited to temporary members. Final
    // names may predate this run, so deleting them would violate no-overwrite.
    return discard_temporary_files(files);
}

EvidencePackageResult abort_evidence_package(const EvidencePackageFiles& files) noexcept {
    EvidencePackageResult result{};
    result.cleanup = discard_temporary_files(files);
    result.status = result.cleanup.complete()
        ? EvidencePackageStatus::failed
        : EvidencePackageStatus::cleanup_incomplete;
    result.reason = EvidencePackageReason::unexpected_exception;
    return result;
}

EvidencePackageResult abort_published_evidence_package(
    const EvidencePackageFiles& files,
    bool has_capture) noexcept {
    EvidencePackageResult result{};
    // The manifest is the package's admissibility marker and must disappear
    // before any member cleanup that could fail.
    remove_if_present(files.manifest_final, result.cleanup);
    remove_if_present(files.evidence_final, result.cleanup);
    if (has_capture) {
        remove_if_present(files.capture_final, result.cleanup);
    }
    merge_cleanup(result.cleanup, discard_temporary_files(files));
    result.status = result.cleanup.complete()
        ? EvidencePackageStatus::failed
        : EvidencePackageStatus::cleanup_incomplete;
    result.reason = EvidencePackageReason::unexpected_exception;
    return result;
}

const char* evidence_package_reason(EvidencePackageReason reason) noexcept {
    switch (reason) {
    case EvidencePackageReason::none:
        return "none";
    case EvidencePackageReason::invalid_request:
        return "invalid evidence package paths or run status";
    case EvidencePackageReason::unexpected_capture_cleanup_failed:
        return "unexpected capture temporary could not be removed";
    case EvidencePackageReason::incomplete_or_collision:
        return "temporary package is incomplete or a final member already exists";
    case EvidencePackageReason::capture_publish_failed:
        return "atomic capture publish failed";
    case EvidencePackageReason::evidence_publish_failed:
        return "atomic evidence publish failed";
    case EvidencePackageReason::manifest_create_failed:
        return "completion manifest temporary file could not be created";
    case EvidencePackageReason::manifest_write_failed:
        return "completion manifest temporary write failed";
    case EvidencePackageReason::manifest_close_failed:
        return "completion manifest temporary close failed";
    case EvidencePackageReason::manifest_publish_failed:
        return "atomic completion manifest publish failed";
    case EvidencePackageReason::unexpected_exception:
        return "evidence package publication aborted by an exception";
    case EvidencePackageReason::published:
        return "evidence package published and completion manifest committed last";
    }
    return "unknown evidence package failure";
}

EvidencePackageResult finalize_evidence_package(
    const EvidencePackageFiles& files,
    bool has_capture,
    std::string_view runner_status,
    std::string_view formal_lg_r1_status) noexcept {
    EvidencePackageResult result{};
    bool capture_published{};
    bool evidence_published{};
    bool manifest_published{};
    const auto rollback = [&](EvidencePackageReason reason) noexcept {
        if (manifest_published) {
            remove_if_present(files.manifest_final, result.cleanup);
        }
        if (evidence_published) {
            remove_if_present(files.evidence_final, result.cleanup);
        }
        if (capture_published) {
            remove_if_present(files.capture_final, result.cleanup);
        }
        merge_cleanup(result.cleanup, discard_temporary_files(files));
        result.status = result.cleanup.complete()
            ? EvidencePackageStatus::failed
            : EvidencePackageStatus::cleanup_incomplete;
        result.reason = reason;
        return result;
    };
    try {
    if (!files.valid || !valid_run_status(runner_status) ||
        !valid_source_stage_formal_lg_r1_status(formal_lg_r1_status)) {
        return rollback(EvidencePackageReason::invalid_request);
    }
    if (!has_capture) {
        remove_if_present(files.capture_temporary, result.cleanup);
        if (!result.cleanup.complete()) {
            return rollback(EvidencePackageReason::unexpected_capture_cleanup_failed);
        }
    }
    std::error_code error;
    const bool final_collision = destination_exists(files.evidence_final, error) ||
        destination_exists(files.manifest_final, error) ||
        (has_capture && destination_exists(files.capture_final, error));
    if (final_collision || !std::filesystem::is_regular_file(files.evidence_temporary, error) ||
        error || (has_capture &&
            (!std::filesystem::is_regular_file(files.capture_temporary, error) || error))) {
        return rollback(EvidencePackageReason::incomplete_or_collision);
    }

    if (has_capture) {
        error.clear();
        std::filesystem::rename(files.capture_temporary, files.capture_final, error);
        if (error) {
            return rollback(EvidencePackageReason::capture_publish_failed);
        }
        capture_published = true;
    }
    error.clear();
    std::filesystem::rename(files.evidence_temporary, files.evidence_final, error);
    if (error) {
        return rollback(EvidencePackageReason::evidence_publish_failed);
    }
    evidence_published = true;

    {
        std::ofstream manifest(files.manifest_temporary, std::ios::binary | std::ios::trunc);
        if (!manifest) {
            return rollback(EvidencePackageReason::manifest_create_failed);
        }
        manifest << "{\n"
                 << "  \"schema\":\"liquid-glass-evidence-package/v2\",\n"
                 << "  \"package_status\":\"COMPLETE\",\n"
                 << "  \"runner_status\":\"" << runner_status << "\",\n"
                 << "  \"formal_lg_r1_status\":\"" << formal_lg_r1_status << "\",\n"
                 << "  \"formal_lg_r1_detail\":\"independent acceptance review is required; "
                    "runner output is candidate evidence only\",\n"
                 << "  \"evidence\":\"evidence.json\",\n"
                 << "  \"capture\":";
        if (has_capture) {
            manifest << '"' << files.capture_final.filename().generic_string() << '"';
        } else {
            manifest << "null";
        }
        manifest << "\n}\n";
        manifest.flush();
        if (!manifest.good()) {
            manifest.close();
            return rollback(EvidencePackageReason::manifest_write_failed);
        }
        manifest.close();
        if (manifest.fail()) {
            return rollback(EvidencePackageReason::manifest_close_failed);
        }
    }
    error.clear();
    std::filesystem::rename(files.manifest_temporary, files.manifest_final, error);
    if (error) {
        return rollback(EvidencePackageReason::manifest_publish_failed);
    }
    manifest_published = true;
    result.status = EvidencePackageStatus::published;
    result.reason = EvidencePackageReason::published;
    return result;
    } catch (...) {
        return rollback(EvidencePackageReason::unexpected_exception);
    }
}

}  // namespace liquid_glass::harness::live_support
