#include "liquid_glass/taskbar/settings.hpp"

namespace liquid_glass::taskbar {
namespace {

[[nodiscard]] QualityProfile battery_profile(QualityProfile requested) noexcept {
    if (requested == QualityProfile::balanced ||
        requested == QualityProfile::power_saver ||
        requested == QualityProfile::compatibility_blur) {
        return requested;
    }
    return QualityProfile::balanced;
}

}  // namespace

ResolvedAdapterPolicy resolve_policy(
    const PackageSettings& settings,
    AdapterKind kind,
    bool on_battery,
    bool live_backdrop_available) noexcept {
    ResolvedAdapterPolicy policy{};
    policy.enabled = settings.adapter_enabled[adapter_index(kind)];
    policy.quality = on_battery && settings.switch_quality_on_battery
        ? battery_profile(settings.battery_quality)
        : settings.quality;
    policy.allow_private_hooks = policy.enabled &&
        settings.conflict == ConflictMode::override_effect;
    policy.full_liquid_glass = policy.allow_private_hooks &&
        live_backdrop_available &&
        policy.quality != QualityProfile::compatibility_blur;
    if (settings.conflict == ConflictMode::compatible) {
        policy.quality = QualityProfile::compatibility_blur;
    }
    return policy;
}

}  // namespace liquid_glass::taskbar
