#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace liquid_glass::validation::marker_protocol {

inline constexpr std::string_view schema_id{"liquid-glass-validation-marker/v1"};
inline constexpr std::uint8_t schema_version = 1U;
inline constexpr std::uint8_t schema_magic = 0xD6U;
inline constexpr std::uint8_t orientation_seed = 0xBU;
inline constexpr std::uint16_t crc16_initial = 0xFFFFU;
inline constexpr std::uint16_t crc16_polynomial = 0x1021U;
inline constexpr bool crc16_payload_bytes_little_endian = true;

inline constexpr std::size_t slot_count = 5U;
inline constexpr std::uint32_t grid_extent = 8U;
inline constexpr std::uint32_t cell_capacity = grid_extent * grid_extent;
inline constexpr std::uint32_t word_bits = 64U;
inline constexpr std::uint32_t payload_bits = 48U;
inline constexpr std::uint32_t crc_bits = 16U;

inline constexpr std::uint32_t nonce_offset = 0U;
inline constexpr std::uint32_t nonce_bits = 32U;
inline constexpr std::uint32_t slot_offset = nonce_offset + nonce_bits;
inline constexpr std::uint32_t slot_bits = 3U;
inline constexpr std::uint32_t plane_offset = slot_offset + slot_bits;
inline constexpr std::uint32_t plane_bits = 1U;
inline constexpr std::uint32_t orientation_offset = plane_offset + plane_bits;
inline constexpr std::uint32_t orientation_bits = 4U;
inline constexpr std::uint32_t magic_offset = orientation_offset + orientation_bits;
inline constexpr std::uint32_t magic_bits = 8U;
inline constexpr std::uint32_t crc_offset = payload_bits;

inline constexpr std::uint64_t payload_mask = (std::uint64_t{1U} << payload_bits) - 1U;

[[nodiscard]] constexpr std::uint64_t field_mask(
    std::uint32_t bits,
    std::uint32_t offset) noexcept {
    return ((std::uint64_t{1U} << bits) - 1U) << offset;
}

inline constexpr std::uint64_t nonce_mask = field_mask(nonce_bits, nonce_offset);
inline constexpr std::uint64_t slot_mask = field_mask(slot_bits, slot_offset);
inline constexpr std::uint64_t plane_mask = field_mask(plane_bits, plane_offset);
inline constexpr std::uint64_t orientation_mask =
    field_mask(orientation_bits, orientation_offset);
inline constexpr std::uint64_t magic_mask = field_mask(magic_bits, magic_offset);
inline constexpr std::uint64_t crc_mask = field_mask(crc_bits, crc_offset);

static_assert(cell_capacity == word_bits);
static_assert(nonce_offset == 0U && nonce_bits == 32U);
static_assert(slot_offset == 32U && slot_bits == 3U);
static_assert(plane_offset == 35U && plane_bits == 1U);
static_assert(orientation_offset == 36U && orientation_bits == 4U);
static_assert(magic_offset == 40U && magic_bits == 8U);
static_assert(crc_offset == 48U && crc_bits == 16U);
static_assert(magic_offset + magic_bits == payload_bits);
static_assert(payload_bits + crc_bits == word_bits);
static_assert(slot_count <= (std::size_t{1U} << slot_bits));
static_assert((nonce_mask | slot_mask | plane_mask | orientation_mask | magic_mask) ==
    payload_mask);
static_assert((payload_mask | crc_mask) == ~std::uint64_t{});

enum class MarkerPlane : std::uint8_t {
    background = 0U,
    overlay = 1U,
};

[[nodiscard]] constexpr bool valid_slot(std::uint8_t slot) noexcept {
    return static_cast<std::size_t>(slot) < slot_count;
}

[[nodiscard]] constexpr bool valid_plane(MarkerPlane plane) noexcept {
    return plane == MarkerPlane::background || plane == MarkerPlane::overlay;
}

[[nodiscard]] constexpr bool valid_cell(
    std::uint32_t column,
    std::uint32_t row) noexcept {
    return column < grid_extent && row < grid_extent;
}

[[nodiscard]] constexpr bool valid_bit_index(std::uint32_t bit_index) noexcept {
    return bit_index < cell_capacity;
}

[[nodiscard]] constexpr std::uint32_t bit_index(
    std::uint32_t column,
    std::uint32_t row) noexcept {
    return row * grid_extent + column;
}

[[nodiscard]] constexpr std::uint32_t bit_column(std::uint32_t index) noexcept {
    return index % grid_extent;
}

[[nodiscard]] constexpr std::uint32_t bit_row(std::uint32_t index) noexcept {
    return index / grid_extent;
}

[[nodiscard]] constexpr std::uint8_t orientation_for_slot(std::uint8_t slot) noexcept {
    return static_cast<std::uint8_t>((orientation_seed ^ slot) & 0x0FU);
}

[[nodiscard]] constexpr std::uint16_t crc16(std::uint64_t payload) noexcept {
    std::uint16_t crc = crc16_initial;
    const std::uint64_t bounded_payload = payload & payload_mask;
    for (std::uint32_t byte_index = 0U; byte_index < payload_bits / 8U; ++byte_index) {
        crc ^= static_cast<std::uint16_t>(static_cast<std::uint8_t>(
            (bounded_payload >> (byte_index * 8U)) & 0xFFU)) << 8U;
        for (std::uint32_t bit = 0U; bit < 8U; ++bit) {
            crc = (crc & 0x8000U) != 0U
                ? static_cast<std::uint16_t>((crc << 1U) ^ crc16_polynomial)
                : static_cast<std::uint16_t>(crc << 1U);
        }
    }
    return crc;
}

// Evidence stores this digest alongside the marker schema version. It covers
// every fixed v1 layout and algorithm choice used to decode a marker word, so
// a capture produced by a different protocol cannot be relabeled as v1.
inline constexpr std::uint32_t protocol_digest_version = 1U;

constexpr void hash_protocol_byte(
    std::uint64_t& digest,
    std::uint8_t value) noexcept {
    digest ^= value;
    digest *= 1099511628211ULL;
}

constexpr void hash_protocol_u64(
    std::uint64_t& digest,
    std::uint64_t value) noexcept {
    for (std::uint32_t byte = 0U; byte < 8U; ++byte) {
        hash_protocol_byte(
            digest,
            static_cast<std::uint8_t>((value >> (byte * 8U)) & 0xFFU));
    }
}

constexpr void hash_protocol_string(
    std::uint64_t& digest,
    std::string_view value) noexcept {
    hash_protocol_u64(digest, static_cast<std::uint64_t>(value.size()));
    for (const char character : value) {
        hash_protocol_byte(digest, static_cast<std::uint8_t>(character));
    }
}

[[nodiscard]] constexpr std::uint64_t compute_protocol_digest() noexcept {
    std::uint64_t digest = 14695981039346656037ULL;
    hash_protocol_u64(digest, protocol_digest_version);
    hash_protocol_string(digest, schema_id);
    hash_protocol_u64(digest, schema_version);
    hash_protocol_u64(digest, schema_magic);
    hash_protocol_u64(digest, orientation_seed);
    hash_protocol_u64(digest, slot_count);
    hash_protocol_u64(digest, grid_extent);
    hash_protocol_u64(digest, cell_capacity);
    hash_protocol_u64(digest, word_bits);
    hash_protocol_u64(digest, payload_bits);
    hash_protocol_u64(digest, crc_bits);
    hash_protocol_u64(digest, nonce_offset);
    hash_protocol_u64(digest, nonce_bits);
    hash_protocol_u64(digest, slot_offset);
    hash_protocol_u64(digest, slot_bits);
    hash_protocol_u64(digest, plane_offset);
    hash_protocol_u64(digest, plane_bits);
    hash_protocol_u64(digest, orientation_offset);
    hash_protocol_u64(digest, orientation_bits);
    hash_protocol_u64(digest, magic_offset);
    hash_protocol_u64(digest, magic_bits);
    hash_protocol_u64(digest, crc_offset);
    hash_protocol_u64(digest, payload_mask);
    hash_protocol_u64(digest, nonce_mask);
    hash_protocol_u64(digest, slot_mask);
    hash_protocol_u64(digest, plane_mask);
    hash_protocol_u64(digest, orientation_mask);
    hash_protocol_u64(digest, magic_mask);
    hash_protocol_u64(digest, crc_mask);
    hash_protocol_u64(digest, crc16_initial);
    hash_protocol_u64(digest, crc16_polynomial);
    hash_protocol_u64(digest, crc16_payload_bytes_little_endian ? 1U : 0U);
    hash_protocol_u64(digest, static_cast<std::uint8_t>(MarkerPlane::background));
    hash_protocol_u64(digest, static_cast<std::uint8_t>(MarkerPlane::overlay));
    return digest;
}

inline constexpr std::uint64_t protocol_digest = compute_protocol_digest();
static_assert(protocol_digest != 0U);

[[nodiscard]] constexpr std::uint64_t seal_payload(std::uint64_t payload) noexcept {
    const std::uint64_t bounded_payload = payload & payload_mask;
    return bounded_payload | (static_cast<std::uint64_t>(crc16(bounded_payload)) << crc_offset);
}

[[nodiscard]] constexpr std::uint64_t encode(
    std::uint32_t nonce,
    std::uint8_t slot,
    MarkerPlane plane) noexcept {
    if (!valid_slot(slot) || !valid_plane(plane)) {
        return 0U;
    }
    std::uint64_t payload = nonce;
    payload |= static_cast<std::uint64_t>(slot) << slot_offset;
    payload |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(plane)) << plane_offset;
    payload |= static_cast<std::uint64_t>(orientation_for_slot(slot)) << orientation_offset;
    payload |= static_cast<std::uint64_t>(schema_magic) << magic_offset;
    return seal_payload(payload);
}

enum class DecodeStatus : std::uint8_t {
    valid,
    unsupported_schema_version,
    invalid_slot,
    invalid_plane,
    crc_mismatch,
    nonce_mismatch,
    slot_mismatch,
    plane_mismatch,
    orientation_mismatch,
    magic_mismatch,
};

struct DecodeRequest final {
    std::uint32_t nonce{};
    std::uint8_t slot{};
    MarkerPlane plane{MarkerPlane::background};
    std::uint8_t version{schema_version};
};

struct DecodeResult final {
    DecodeStatus status{DecodeStatus::crc_mismatch};
    std::uint32_t nonce{};
    std::uint8_t slot{};
    MarkerPlane plane{MarkerPlane::background};
    std::uint8_t orientation{};
    std::uint8_t magic{};
    std::uint16_t crc{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return status == DecodeStatus::valid;
    }
};

[[nodiscard]] constexpr DecodeResult decode(
    std::uint64_t word,
    DecodeRequest expected) noexcept {
    const std::uint64_t payload = word & payload_mask;
    DecodeResult result{};
    result.nonce = static_cast<std::uint32_t>((payload & nonce_mask) >> nonce_offset);
    result.slot = static_cast<std::uint8_t>((payload & slot_mask) >> slot_offset);
    result.plane = static_cast<MarkerPlane>((payload & plane_mask) >> plane_offset);
    result.orientation = static_cast<std::uint8_t>(
        (payload & orientation_mask) >> orientation_offset);
    result.magic = static_cast<std::uint8_t>((payload & magic_mask) >> magic_offset);
    result.crc = static_cast<std::uint16_t>((word & crc_mask) >> crc_offset);

    if (expected.version != schema_version) {
        result.status = DecodeStatus::unsupported_schema_version;
    } else if (!valid_slot(expected.slot) || !valid_slot(result.slot)) {
        result.status = DecodeStatus::invalid_slot;
    } else if (!valid_plane(expected.plane) || !valid_plane(result.plane)) {
        result.status = DecodeStatus::invalid_plane;
    } else if (result.crc != crc16(payload)) {
        result.status = DecodeStatus::crc_mismatch;
    } else if (result.nonce != expected.nonce) {
        result.status = DecodeStatus::nonce_mismatch;
    } else if (result.slot != expected.slot) {
        result.status = DecodeStatus::slot_mismatch;
    } else if (result.plane != expected.plane) {
        result.status = DecodeStatus::plane_mismatch;
    } else if (result.orientation != orientation_for_slot(result.slot)) {
        result.status = DecodeStatus::orientation_mismatch;
    } else if (result.magic != schema_magic) {
        result.status = DecodeStatus::magic_mismatch;
    } else {
        result.status = DecodeStatus::valid;
    }
    return result;
}

}  // namespace liquid_glass::validation::marker_protocol
