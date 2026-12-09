#pragma once

#include <bit>
#include <cstdint>

namespace liquid_glass::platform::windows {

// IEEE binary16 storage used by the Surface Field texture. Kept independent of
// D3D so the exact conversion used by uploads can be tested without a device.
[[nodiscard]] constexpr std::uint16_t float_to_half_bits(float value) noexcept {
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const std::uint32_t sign = (bits >> 16U) & 0x8000U;
    const std::uint32_t exponent = (bits >> 23U) & 0xFFU;
    const std::uint32_t mantissa = bits & 0x7FFFFFU;
    if (exponent == 0xFFU) {
        return static_cast<std::uint16_t>(sign | (mantissa == 0U ? 0x7C00U : 0x7E00U));
    }
    const int adjusted = static_cast<int>(exponent) - 127 + 15;
    if (adjusted >= 31) {
        return static_cast<std::uint16_t>(sign | 0x7C00U);
    }
    if (adjusted <= 0) {
        if (adjusted < -10) {
            return static_cast<std::uint16_t>(sign);
        }
        const std::uint32_t significand = mantissa | 0x800000U;
        const unsigned shift = static_cast<unsigned>(14 - adjusted);
        const std::uint32_t truncated = significand >> shift;
        const std::uint32_t halfway = 1U << (shift - 1U);
        const std::uint32_t remainder = significand & ((1U << shift) - 1U);
        const std::uint32_t rounded = truncated +
            static_cast<std::uint32_t>(remainder > halfway ||
                (remainder == halfway && (truncated & 1U) != 0U));
        return static_cast<std::uint16_t>(sign | rounded);
    }
    // Addition lets a rounded mantissa carry into the exponent. Bitwise OR
    // would halve values just below powers of two when the old exponent is odd.
    const std::uint32_t rounded_mantissa =
        (mantissa + 0xFFFU + ((mantissa >> 13U) & 1U)) >> 13U;
    const std::uint32_t magnitude =
        (static_cast<std::uint32_t>(adjusted) << 10U) + rounded_mantissa;
    return static_cast<std::uint16_t>(sign | magnitude);
}

}  // namespace liquid_glass::platform::windows
