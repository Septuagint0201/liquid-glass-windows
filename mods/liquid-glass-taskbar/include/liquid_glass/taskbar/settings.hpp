#pragma once

#include "liquid_glass/taskbar/adapter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace liquid_glass::taskbar {

enum class MaterialPreset : std::uint8_t {
    clear,
    regular,
    readable,
    expressive,
};

enum class QualityProfile : std::uint8_t {
    visual_first,
    balanced,
    power_saver,
    compatibility_blur,
    custom,
};

enum class ConflictMode : std::uint8_t {
    override_effect,
    compatible,
};

struct PackageSettings final {
    MaterialPreset material{MaterialPreset::clear};
    QualityProfile quality{QualityProfile::visual_first};
    QualityProfile battery_quality{QualityProfile::balanced};
    ConflictMode conflict{ConflictMode::override_effect};
    std::array<bool, 5> adapter_enabled{true, true, true, true, true};
    bool accessible_overdrive{};
    bool switch_quality_on_battery{};
    bool pending_validation_override{};
    bool override_confirmed{};
};

struct ResolvedAdapterPolicy final {
    bool enabled{};
    bool allow_private_hooks{};
    bool full_liquid_glass{};
    QualityProfile quality{QualityProfile::visual_first};
};

[[nodiscard]] constexpr std::size_t adapter_index(AdapterKind kind) noexcept {
    return static_cast<std::size_t>(kind);
}

[[nodiscard]] ResolvedAdapterPolicy resolve_policy(
    const PackageSettings& settings,
    AdapterKind kind,
    bool on_battery,
    bool live_backdrop_available) noexcept;

}  // namespace liquid_glass::taskbar
