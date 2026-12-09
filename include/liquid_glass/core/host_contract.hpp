#pragma once

#include <cstdint>

namespace liquid_glass::core {

inline constexpr std::uint32_t host_contract_version = 1U;

enum class SurfaceKind : std::uint8_t {
    dwm,
    taskbar,
    start_menu,
    explorer,
};

enum class CompatibilityState : std::uint8_t {
    unknown,
    supported,
    unsupported_build,
    symbols_unavailable,
    host_unavailable,
};

struct HostSurfaceSnapshot final {
    std::uint32_t contract_version{host_contract_version};
    SurfaceKind kind{SurfaceKind::explorer};
    std::uintptr_t native_window{};
    std::uint32_t pixel_width{};
    std::uint32_t pixel_height{};
    float dpi_scale{1.0F};
    bool visible{};
};

// Implemented by a single mod adapter. Private symbols and hook handles remain
// behind this interface and must never be exposed in HostSurfaceSnapshot.
class HostAdapter {
public:
    virtual ~HostAdapter() = default;

    [[nodiscard]] virtual CompatibilityState probe() noexcept = 0;
    [[nodiscard]] virtual bool start() noexcept = 0;
    [[nodiscard]] virtual bool poll(HostSurfaceSnapshot& snapshot) noexcept = 0;
    virtual void stop() noexcept = 0;
};

}  // namespace liquid_glass::core
