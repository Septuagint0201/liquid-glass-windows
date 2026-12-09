#include "liquid_glass/validation/marker_protocol.hpp"

#include <cstdlib>
#include <iostream>
#include <type_traits>

namespace {

namespace protocol = liquid_glass::validation::marker_protocol;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void test_frozen_schema_and_positive_word() {
    static_assert(protocol::schema_id == "liquid-glass-validation-marker/v1");
    static_assert(protocol::schema_version == 1U);
    static_assert(protocol::slot_count == 5U);
    static_assert(protocol::grid_extent == 8U);
    static_assert(protocol::cell_capacity == 64U);
    static_assert(protocol::payload_bits == 48U && protocol::crc_bits == 16U);
    static_assert(protocol::nonce_offset == 0U && protocol::nonce_bits == 32U);
    static_assert(protocol::slot_offset == 32U && protocol::slot_bits == 3U);
    static_assert(protocol::plane_offset == 35U && protocol::plane_bits == 1U);
    static_assert(protocol::orientation_offset == 36U && protocol::orientation_bits == 4U);
    static_assert(protocol::magic_offset == 40U && protocol::magic_bits == 8U);
    static_assert(protocol::crc_offset == 48U && protocol::crc_bits == 16U);
    static_assert(noexcept(protocol::encode(
        0U, 0U, protocol::MarkerPlane::background)));
    static_assert(noexcept(protocol::decode(0U, {})));

    constexpr std::uint32_t nonce = 0xA51C39E7U;
    constexpr std::uint8_t slot = 2U;
    constexpr std::uint64_t word = protocol::encode(
        nonce, slot, protocol::MarkerPlane::background);
    static_assert(word == 0x3E30D692A51C39E7ULL);
    constexpr auto decoded = protocol::decode(word, {
        nonce,
        slot,
        protocol::MarkerPlane::background,
        protocol::schema_version,
    });
    static_assert(decoded.valid());
    require(decoded.nonce == nonce && decoded.slot == slot &&
            decoded.plane == protocol::MarkerPlane::background &&
            decoded.orientation == protocol::orientation_for_slot(slot) &&
            decoded.magic == protocol::schema_magic,
        "the frozen v1 marker word must decode every payload field exactly");
}

void test_version_slot_and_plane_rejection() {
    constexpr std::uint32_t nonce = 0x13579BDFU;
    constexpr std::uint8_t slot = 1U;
    constexpr auto background = protocol::MarkerPlane::background;
    constexpr std::uint64_t word = protocol::encode(nonce, slot, background);

    require(protocol::decode(word, {nonce, slot, background, 2U}).status ==
            protocol::DecodeStatus::unsupported_schema_version,
        "an unsupported marker schema version must fail closed");
    require(protocol::encode(nonce, 5U, background) == 0U,
        "an encoder slot outside the five-slot contract must be rejected");

    const std::uint64_t invalid_slot_payload =
        (word & protocol::payload_mask & ~protocol::slot_mask) |
        (std::uint64_t{7U} << protocol::slot_offset);
    require(protocol::decode(
                protocol::seal_payload(invalid_slot_payload),
                {nonce, slot, background, protocol::schema_version}).status ==
            protocol::DecodeStatus::invalid_slot,
        "a CRC-valid encoded slot outside the five-slot contract must fail closed");
    require(protocol::decode(
                protocol::encode(nonce, 3U, background),
                {nonce, slot, background, protocol::schema_version}).status ==
            protocol::DecodeStatus::slot_mismatch,
        "a valid marker bound to another slot must not satisfy this slot");

    require(protocol::decode(
                protocol::encode(nonce, slot, protocol::MarkerPlane::overlay),
                {nonce, slot, background, protocol::schema_version}).status ==
            protocol::DecodeStatus::plane_mismatch,
        "an overlay marker must not decode in the background plane");
    const auto invalid_plane = static_cast<protocol::MarkerPlane>(2U);
    require(protocol::encode(nonce, slot, invalid_plane) == 0U &&
            protocol::decode(
                word, {nonce, slot, invalid_plane, protocol::schema_version}).status ==
                protocol::DecodeStatus::invalid_plane,
        "a plane outside the one-bit background/overlay contract must be rejected");
}

void test_grid_capacity_and_bit_order() {
    static_assert(protocol::valid_cell(0U, 0U));
    static_assert(protocol::valid_cell(7U, 7U));
    static_assert(!protocol::valid_cell(8U, 0U));
    static_assert(!protocol::valid_cell(0U, 8U));
    static_assert(protocol::bit_index(0U, 0U) == 0U);
    static_assert(protocol::bit_index(7U, 7U) == 63U);
    static_assert(protocol::valid_bit_index(63U));
    static_assert(!protocol::valid_bit_index(64U));
    static_assert(protocol::bit_column(63U) == 7U);
    static_assert(protocol::bit_row(63U) == 7U);
    static_assert(noexcept(protocol::valid_cell(0U, 0U)));
    static_assert(noexcept(protocol::valid_bit_index(0U)));
    static_assert(noexcept(protocol::bit_index(0U, 0U)));
    static_assert(noexcept(protocol::bit_column(0U)));
    static_assert(noexcept(protocol::bit_row(0U)));

    for (std::uint32_t bit = 0U; bit < protocol::cell_capacity; ++bit) {
        const auto column = protocol::bit_column(bit);
        const auto row = protocol::bit_row(bit);
        require(protocol::valid_cell(column, row) &&
                protocol::bit_index(column, row) == bit,
            "every v1 marker cell must map bijectively to one 64-bit word bit");
    }
}

void test_orientation_magic_and_crc_rejection() {
    constexpr std::uint32_t nonce = 0x2468ACE0U;
    constexpr std::uint8_t slot = 4U;
    constexpr auto plane = protocol::MarkerPlane::overlay;
    constexpr std::uint64_t word = protocol::encode(nonce, slot, plane);
    constexpr protocol::DecodeRequest request{
        nonce,
        slot,
        plane,
        protocol::schema_version,
    };

    const std::uint64_t wrong_orientation = protocol::seal_payload(
        (word & protocol::payload_mask) ^
        (std::uint64_t{1U} << protocol::orientation_offset));
    require(protocol::decode(wrong_orientation, request).status ==
            protocol::DecodeStatus::orientation_mismatch,
        "a CRC-valid orientation mutation must fail slot orientation validation");

    const std::uint64_t wrong_magic = protocol::seal_payload(
        (word & protocol::payload_mask) ^
        (std::uint64_t{1U} << protocol::magic_offset));
    require(protocol::decode(wrong_magic, request).status ==
            protocol::DecodeStatus::magic_mismatch,
        "a CRC-valid schema magic mutation must fail protocol validation");

    const std::uint64_t stale_crc = word ^ (std::uint64_t{1U} << protocol::nonce_offset);
    require(protocol::decode(stale_crc, request).status ==
            protocol::DecodeStatus::crc_mismatch,
        "a payload mutation without a new CRC must fail CRC16 validation");
}

}  // namespace

int main() {
    test_frozen_schema_and_positive_word();
    test_version_slot_and_plane_rejection();
    test_orientation_magic_and_crc_rejection();
    test_grid_capacity_and_bit_order();
    std::cout << "PASS: platform-independent validation marker protocol v1\n";
    return EXIT_SUCCESS;
}
