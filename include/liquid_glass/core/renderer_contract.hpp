#pragma once

#include "liquid_glass/core/host_contract.hpp"
#include "liquid_glass/core/material.hpp"

#include <array>
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace liquid_glass::core {

inline constexpr std::uint32_t renderer_contract_version = 1U;

struct RendererDevice final {
    std::uint32_t contract_version{renderer_contract_version};
    ID3D11Device* device{};
    ID3D11DeviceContext* immediate_context{};
};

struct RenderFrame final {
    HostSurfaceSnapshot surface{};
    ID3D11ShaderResourceView* backdrop_sharp{};
    ID3D11ShaderResourceView* backdrop_blurred{};
    ID3D11ShaderResourceView* surface_field{};
    ID3D11RenderTargetView* target{};
    std::array<float, 2> motion_px{};
    float time_seconds{};
};

enum class RenderStatus : std::uint8_t {
    rendered,
    skipped,
    device_unavailable,
    invalid_frame,
    device_lost,
};

class Renderer {
public:
    virtual ~Renderer() = default;

    [[nodiscard]] virtual bool initialize(const RendererDevice& device) noexcept = 0;
    [[nodiscard]] virtual RenderStatus render(
        const RenderFrame& frame,
        const MaterialSettings& material) noexcept = 0;
    virtual void trim() noexcept = 0;
    virtual void shutdown() noexcept = 0;
};

}  // namespace liquid_glass::core
