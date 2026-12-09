#include "liquid_glass/platform/windows/d3d11_graph.hpp"
#include "liquid_glass/platform/windows/float16.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>
#include <utility>
#include <vector>

namespace liquid_glass::platform::windows {
namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] bool succeeded(HRESULT result) noexcept { return SUCCEEDED(result); }

[[nodiscard]] bool graph_format_supports(
    ID3D11Device* device,
    DXGI_FORMAT format,
    UINT required) noexcept {
    if (device == nullptr || format == DXGI_FORMAT_UNKNOWN) {
        return false;
    }
    D3D11_FEATURE_DATA_FORMAT_SUPPORT support{};
    support.InFormat = format;
    return succeeded(device->CheckFeatureSupport(
               D3D11_FEATURE_FORMAT_SUPPORT,
               &support,
               sizeof(support))) &&
        (support.OutFormatSupport & required) == required;
}

[[nodiscard]] DXGI_FORMAT resolve_graph_format(
    D3D11Device& device,
    D3D11GraphWorkingFormat requested) noexcept {
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    switch (requested) {
    case D3D11GraphWorkingFormat::automatic:
        format = device.capabilities().fp16_render_target
            ? DXGI_FORMAT_R16G16B16A16_FLOAT
            : DXGI_FORMAT_R8G8B8A8_UNORM;
        break;
    case D3D11GraphWorkingFormat::rgba16_float:
        format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        break;
    case D3D11GraphWorkingFormat::bgra8_unorm:
        format = DXGI_FORMAT_B8G8R8A8_UNORM;
        break;
    }
    constexpr UINT required =
        D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
    return graph_format_supports(device.device(), format, required)
        ? format
        : DXGI_FORMAT_UNKNOWN;
}

struct TextureView final {
    ComPtr<ID3D11Texture2D> texture{};
    ComPtr<ID3D11ShaderResourceView> srv{};
    ComPtr<ID3D11RenderTargetView> rtv{};
    std::uint32_t width{};
    std::uint32_t height{};
};

[[nodiscard]] bool create_texture(
    ID3D11Device* device,
    std::uint32_t width,
    std::uint32_t height,
    DXGI_FORMAT format,
    TextureView& output) noexcept {
    if (device == nullptr || width == 0U || height == 0U) {
        return false;
    }
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = 1U;
    description.ArraySize = 1U;
    description.Format = format;
    description.SampleDesc.Count = 1U;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (!succeeded(device->CreateTexture2D(&description, nullptr, &output.texture))) {
        return false;
    }
    if (!succeeded(device->CreateShaderResourceView(
            output.texture.Get(), nullptr, &output.srv)) ||
        !succeeded(device->CreateRenderTargetView(
            output.texture.Get(), nullptr, &output.rtv))) {
        output = {};
        return false;
    }
    output.width = width;
    output.height = height;
    return true;
}

void draw_fullscreen(
    ID3D11DeviceContext* context,
    ID3D11VertexShader* vertex_shader,
    ID3D11PixelShader* pixel_shader,
    ID3D11RenderTargetView* target,
    ID3D11ShaderResourceView* source,
    ID3D11Buffer* constants,
    ID3D11SamplerState* sampler,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    const D3D11_VIEWPORT viewport{
        0.0F,
        0.0F,
        static_cast<float>(width),
        static_cast<float>(height),
        0.0F,
        1.0F,
    };
    context->RSSetViewports(1U, &viewport);
    context->OMSetRenderTargets(1U, &target, nullptr);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertex_shader, nullptr, 0U);
    context->PSSetShader(pixel_shader, nullptr, 0U);
    context->PSSetShaderResources(0U, 1U, &source);
    context->PSSetConstantBuffers(1U, 1U, &constants);
    context->PSSetSamplers(0U, 1U, &sampler);
    context->Draw(3U, 0U);
    ID3D11ShaderResourceView* null_resource = nullptr;
    context->PSSetShaderResources(0U, 1U, &null_resource);
}

struct FrameConstants final {
    std::array<float, 2> inverse_size{};
    std::array<float, 2> padding{};
};

}  // namespace

struct D3D11DualKawaseGraph::Impl final {
    ID3D11Device* device{};
    DXGI_FORMAT format{DXGI_FORMAT_R8G8B8A8_UNORM};
    std::uint32_t width{};
    std::uint32_t height{};
    ComPtr<ID3D11VertexShader> fullscreen_vs{};
    ComPtr<ID3D11PixelShader> downsample_ps{};
    ComPtr<ID3D11PixelShader> upsample_ps{};
    ComPtr<ID3D11Buffer> constants{};
    ComPtr<ID3D11SamplerState> sampler{};
    std::vector<TextureView> levels{};
    TextureView blurred{};
};

D3D11DualKawaseGraph::D3D11DualKawaseGraph() noexcept = default;
D3D11DualKawaseGraph::~D3D11DualKawaseGraph() { shutdown(); }

namespace {

template <typename ImplType>
[[nodiscard]] bool build_dual_kawase_targets(
    ImplType& candidate,
    D3D11Device& device,
    const D3D11GraphDescription& description) {
    const DXGI_FORMAT format = resolve_graph_format(device, description.working_format);
    if (candidate.device == nullptr || format == DXGI_FORMAT_UNKNOWN ||
        description.width == 0U || description.height == 0U) {
        return false;
    }

    std::vector<TextureView> levels;
    const std::uint32_t count = std::clamp(description.levels, 1U, 8U);
    levels.reserve(count);
    std::uint32_t width = description.width;
    std::uint32_t height = description.height;
    for (std::uint32_t index = 0; index < count; ++index) {
        width = std::max((width + 1U) / 2U, 1U);
        height = std::max((height + 1U) / 2U, 1U);
        TextureView level{};
        if (!create_texture(candidate.device, width, height, format, level)) {
            return false;
        }
        levels.push_back(std::move(level));
        if (width == 1U && height == 1U) {
            break;
        }
    }

    TextureView blurred{};
    if (levels.empty() || !create_texture(
            candidate.device,
            description.width,
            description.height,
            format,
            blurred)) {
        return false;
    }
    candidate.width = description.width;
    candidate.height = description.height;
    candidate.format = format;
    candidate.levels = std::move(levels);
    candidate.blurred = std::move(blurred);
    return true;
}

}  // namespace

bool D3D11DualKawaseGraph::initialize(
    D3D11Device& device,
    const D3D11GraphDescription& description,
    const BlurShaderBytecode& shaders) noexcept {
    try {
        auto replacement = std::make_unique<Impl>();
        replacement->device = device.device();
        if (replacement->device == nullptr || shaders.fullscreen_vs.data == nullptr ||
            shaders.downsample_ps.data == nullptr || shaders.upsample_ps.data == nullptr ||
            shaders.fullscreen_vs.size == 0U || shaders.downsample_ps.size == 0U ||
            shaders.upsample_ps.size == 0U ||
            !build_dual_kawase_targets(*replacement, device, description)) {
            return false;
        }
        if (!succeeded(replacement->device->CreateVertexShader(
                shaders.fullscreen_vs.data,
                shaders.fullscreen_vs.size,
                nullptr,
                &replacement->fullscreen_vs)) ||
            !succeeded(replacement->device->CreatePixelShader(
                shaders.downsample_ps.data,
                shaders.downsample_ps.size,
                nullptr,
                &replacement->downsample_ps)) ||
            !succeeded(replacement->device->CreatePixelShader(
                shaders.upsample_ps.data,
                shaders.upsample_ps.size,
                nullptr,
                &replacement->upsample_ps))) {
            return false;
        }
        D3D11_BUFFER_DESC constant_description{};
        constant_description.ByteWidth = sizeof(FrameConstants);
        constant_description.Usage = D3D11_USAGE_DEFAULT;
        constant_description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (!succeeded(replacement->device->CreateBuffer(
                &constant_description,
                nullptr,
                &replacement->constants))) {
            return false;
        }
        D3D11_SAMPLER_DESC sampler_description{};
        sampler_description.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler_description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.MaxLOD = D3D11_FLOAT32_MAX;
        if (!succeeded(replacement->device->CreateSamplerState(
                &sampler_description,
                &replacement->sampler))) {
            return false;
        }
        impl_.swap(replacement);
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::complete).report_success;
    } catch (const std::bad_alloc&) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::allocation_failure).report_success;
    } catch (...) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::unexpected_exception).report_success;
    }
}

bool D3D11DualKawaseGraph::resize(
    D3D11Device& device,
    const D3D11GraphDescription& description) noexcept {
    if (impl_ == nullptr || impl_->device == nullptr || impl_->device != device.device() ||
        description.width == 0U || description.height == 0U) {
        return false;
    }
    try {
        auto replacement = std::make_unique<Impl>();
        replacement->device = impl_->device;
        replacement->fullscreen_vs = impl_->fullscreen_vs;
        replacement->downsample_ps = impl_->downsample_ps;
        replacement->upsample_ps = impl_->upsample_ps;
        replacement->constants = impl_->constants;
        replacement->sampler = impl_->sampler;
        if (!build_dual_kawase_targets(*replacement, device, description)) {
            return false;
        }
        impl_.swap(replacement);
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::complete).report_success;
    } catch (const std::bad_alloc&) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::allocation_failure).report_success;
    } catch (...) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::unexpected_exception).report_success;
    }
}

bool D3D11DualKawaseGraph::execute(
    ID3D11DeviceContext* context,
    ID3D11ShaderResourceView* sharp) noexcept {
    if (!ready() || context == nullptr || sharp == nullptr) {
        return false;
    }
    // Blur is a replace operation. Explicitly detach caller blend state at
    // both boundaries so the pyramid cannot inherit source-over from a prior
    // composite pass and does not leak that dependency to its caller.
    context->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    FrameConstants constants{};
    ID3D11ShaderResourceView* source = sharp;
    std::uint32_t source_width = impl_->width;
    std::uint32_t source_height = impl_->height;
    for (TextureView& level : impl_->levels) {
        constants.inverse_size = {
            1.0F / static_cast<float>(source_width),
            1.0F / static_cast<float>(source_height),
        };
        context->UpdateSubresource(impl_->constants.Get(), 0U, nullptr, &constants, 0U, 0U);
        draw_fullscreen(
            context,
            impl_->fullscreen_vs.Get(),
            impl_->downsample_ps.Get(),
            level.rtv.Get(),
            source,
            impl_->constants.Get(),
            impl_->sampler.Get(),
            level.width,
            level.height);
        source = level.srv.Get();
        source_width = level.width;
        source_height = level.height;
    }
    for (std::size_t index = impl_->levels.size(); index-- > 0U;) {
        ID3D11RenderTargetView* target = index == 0U
            ? impl_->blurred.rtv.Get()
            : impl_->levels[index - 1U].rtv.Get();
        const std::uint32_t target_width = index == 0U
            ? impl_->blurred.width
            : impl_->levels[index - 1U].width;
        const std::uint32_t target_height = index == 0U
            ? impl_->blurred.height
            : impl_->levels[index - 1U].height;
        constants.inverse_size = {
            1.0F / static_cast<float>(source_width),
            1.0F / static_cast<float>(source_height),
        };
        context->UpdateSubresource(impl_->constants.Get(), 0U, nullptr, &constants, 0U, 0U);
        draw_fullscreen(
            context,
            impl_->fullscreen_vs.Get(),
            impl_->upsample_ps.Get(),
            target,
            source,
            impl_->constants.Get(),
            impl_->sampler.Get(),
            target_width,
            target_height);
        source = target == impl_->blurred.rtv.Get()
            ? impl_->blurred.srv.Get()
            : impl_->levels[index - 1U].srv.Get();
        source_width = target_width;
        source_height = target_height;
    }
    context->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
    return true;
}

ID3D11ShaderResourceView* D3D11DualKawaseGraph::blurred() const noexcept {
    return impl_ == nullptr ? nullptr : impl_->blurred.srv.Get();
}

bool D3D11DualKawaseGraph::ready() const noexcept {
    return impl_ != nullptr && impl_->device != nullptr && impl_->fullscreen_vs != nullptr &&
        impl_->downsample_ps != nullptr && impl_->upsample_ps != nullptr &&
        impl_->constants != nullptr && impl_->sampler != nullptr && !impl_->levels.empty() &&
        impl_->blurred.srv != nullptr;
}

void D3D11DualKawaseGraph::shutdown() noexcept { impl_.reset(); }

struct D3D11CompositePass::Impl final {
    ID3D11Device* device{};
    ComPtr<ID3D11VertexShader> fullscreen_vs{};
    ComPtr<ID3D11PixelShader> composite_ps{};
    ComPtr<ID3D11Buffer> material_constants{};
    ComPtr<ID3D11Buffer> frame_constants{};
    ComPtr<ID3D11SamplerState> sampler{};
};

D3D11CompositePass::D3D11CompositePass() noexcept = default;
D3D11CompositePass::~D3D11CompositePass() { shutdown(); }

bool D3D11CompositePass::initialize(
    D3D11Device& device,
    const CompositeShaderBytecode& shaders) noexcept {
    try {
        auto replacement = std::make_unique<Impl>();
        replacement->device = device.device();
        if (replacement->device == nullptr || shaders.fullscreen_vs.data == nullptr ||
            shaders.composite_ps.data == nullptr || shaders.fullscreen_vs.size == 0U ||
            shaders.composite_ps.size == 0U ||
            !succeeded(replacement->device->CreateVertexShader(
                shaders.fullscreen_vs.data,
                shaders.fullscreen_vs.size,
                nullptr,
                &replacement->fullscreen_vs)) ||
            !succeeded(replacement->device->CreatePixelShader(
                shaders.composite_ps.data,
                shaders.composite_ps.size,
                nullptr,
                &replacement->composite_ps))) {
            return false;
        }
        D3D11_BUFFER_DESC constant_description{};
        constant_description.ByteWidth = sizeof(core::MaterialConstants);
        constant_description.Usage = D3D11_USAGE_DEFAULT;
        constant_description.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (!succeeded(replacement->device->CreateBuffer(
                &constant_description,
                nullptr,
                &replacement->material_constants))) {
            return false;
        }
        constant_description.ByteWidth = sizeof(FrameConstants);
        if (!succeeded(replacement->device->CreateBuffer(
                &constant_description,
                nullptr,
                &replacement->frame_constants))) {
            return false;
        }
        D3D11_SAMPLER_DESC sampler_description{};
        sampler_description.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler_description.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.MaxLOD = D3D11_FLOAT32_MAX;
        if (!succeeded(replacement->device->CreateSamplerState(
                &sampler_description,
                &replacement->sampler))) {
            return false;
        }
        impl_.swap(replacement);
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::complete).report_success;
    } catch (const std::bad_alloc&) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::allocation_failure).report_success;
    } catch (...) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::unexpected_exception).report_success;
    }
}

bool D3D11CompositePass::render(
    ID3D11DeviceContext* context,
    ID3D11ShaderResourceView* sharp,
    ID3D11ShaderResourceView* blurred,
    ID3D11ShaderResourceView* surface_field,
    ID3D11RenderTargetView* target,
    const core::MaterialConstants& material,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    if (impl_ == nullptr || context == nullptr || sharp == nullptr || blurred == nullptr ||
        surface_field == nullptr || target == nullptr || width == 0U || height == 0U ||
        impl_->fullscreen_vs == nullptr || impl_->composite_ps == nullptr ||
        impl_->material_constants == nullptr || impl_->frame_constants == nullptr ||
        impl_->sampler == nullptr) {
        return false;
    }
    const FrameConstants frame_constants{
        {
            1.0F / static_cast<float>(width),
            1.0F / static_cast<float>(height),
        },
        {},
    };
    context->UpdateSubresource(
        impl_->material_constants.Get(),
        0U,
        nullptr,
        &material,
        0U,
        0U);
    context->UpdateSubresource(
        impl_->frame_constants.Get(),
        0U,
        nullptr,
        &frame_constants,
        0U,
        0U);
    const D3D11_VIEWPORT viewport{
        0.0F,
        0.0F,
        static_cast<float>(width),
        static_cast<float>(height),
        0.0F,
        1.0F,
    };
    context->RSSetViewports(1U, &viewport);
    context->OMSetRenderTargets(1U, &target, nullptr);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(impl_->fullscreen_vs.Get(), nullptr, 0U);
    context->PSSetShader(impl_->composite_ps.Get(), nullptr, 0U);
    const std::array<ID3D11ShaderResourceView*, 3> resources{sharp, blurred, surface_field};
    context->PSSetShaderResources(0U, 3U, resources.data());
    context->PSSetConstantBuffers(0U, 1U, impl_->material_constants.GetAddressOf());
    context->PSSetConstantBuffers(1U, 1U, impl_->frame_constants.GetAddressOf());
    context->PSSetSamplers(0U, 1U, impl_->sampler.GetAddressOf());
    context->Draw(3U, 0U);
    const std::array<ID3D11ShaderResourceView*, 3> null_resources{};
    context->PSSetShaderResources(0U, 3U, null_resources.data());
    return true;
}

void D3D11CompositePass::shutdown() noexcept { impl_.reset(); }

struct D3D11SurfaceFieldTexture::Impl final {
    ComPtr<ID3D11Texture2D> texture{};
    ComPtr<ID3D11ShaderResourceView> srv{};
    std::vector<std::uint16_t> staging{};
    std::uint32_t width{};
    std::uint32_t height{};
};

D3D11SurfaceFieldTexture::D3D11SurfaceFieldTexture() noexcept = default;
D3D11SurfaceFieldTexture::~D3D11SurfaceFieldTexture() { shutdown(); }

bool D3D11SurfaceFieldTexture::initialize(
    D3D11Device& device,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    try {
        if (!device.ready() || width == 0U || height == 0U) {
            return false;
        }
        const std::size_t pixel_count =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        if (pixel_count / static_cast<std::size_t>(width) != height ||
            pixel_count > std::vector<std::uint16_t>{}.max_size() / 4U) {
            return false;
        }
        auto replacement = std::make_unique<Impl>();
        replacement->staging.resize(pixel_count * 4U);
        D3D11_TEXTURE2D_DESC description{};
        description.Width = width;
        description.Height = height;
        description.MipLevels = 1U;
        description.ArraySize = 1U;
        description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        description.SampleDesc.Count = 1U;
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (!succeeded(device.device()->CreateTexture2D(
                &description,
                nullptr,
                &replacement->texture)) ||
            !succeeded(device.device()->CreateShaderResourceView(
                replacement->texture.Get(),
                nullptr,
                &replacement->srv))) {
            return false;
        }
        replacement->width = width;
        replacement->height = height;
        impl_.swap(replacement);
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::complete).report_success;
    } catch (const std::bad_alloc&) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::allocation_failure).report_success;
    } catch (...) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::unexpected_exception).report_success;
    }
}

bool D3D11SurfaceFieldTexture::update(
    ID3D11DeviceContext* context,
    const renderer::SurfaceField& field) noexcept {
    if (impl_ == nullptr || context == nullptr || impl_->texture == nullptr ||
        field.width() != impl_->width || field.height() != impl_->height ||
        impl_->staging.size() !=
            static_cast<std::size_t>(impl_->width) * impl_->height * 4U) {
        return false;
    }
    try {
        for (std::uint32_t y = 0; y < impl_->height; ++y) {
            for (std::uint32_t x = 0; x < impl_->width; ++x) {
                const auto sample = field.sample(x, y);
                const std::array<float, 4> values{
                    sample.coverage,
                    sample.normal_x * 0.5F + 0.5F,
                    sample.normal_y * 0.5F + 0.5F,
                    sample.edge,
                };
                const std::size_t base =
                    (static_cast<std::size_t>(y) * static_cast<std::size_t>(impl_->width) + x) * 4U;
                for (std::size_t channel = 0; channel < values.size(); ++channel) {
                    impl_->staging[base + channel] = float_to_half_bits(values[channel]);
                }
            }
        }
        const D3D11_BOX box{
            0U,
            0U,
            0U,
            impl_->width,
            impl_->height,
            1U,
        };
        context->UpdateSubresource(
            impl_->texture.Get(),
            0U,
            &box,
            impl_->staging.data(),
            impl_->width * 4U * sizeof(std::uint16_t),
            0U);
        return true;
    } catch (const std::bad_alloc&) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::allocation_failure).report_success;
    } catch (...) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::unexpected_exception).report_success;
    }
}

ID3D11ShaderResourceView* D3D11SurfaceFieldTexture::srv() const noexcept {
    return impl_ == nullptr ? nullptr : impl_->srv.Get();
}

void D3D11SurfaceFieldTexture::shutdown() noexcept { impl_.reset(); }

struct D3D11TwoLayerGraph::Impl final {
    ID3D11Device* device{};
    std::uint32_t width{};
    std::uint32_t height{};
    D3D11DualKawaseGraph base_blur{};
    D3D11DualKawaseGraph physical_blur{};
    D3D11CompositePass composite{};
    TextureView opaque_surface_field{};
    ComPtr<ID3D11BlendState> premultiplied_source_over{};
    std::array<TextureView, 2> physical_stack{};
    D3D11TwoLayerWorkingFormat working_format{D3D11TwoLayerWorkingFormat::unavailable};
    DXGI_FORMAT physical_stack_format{DXGI_FORMAT_UNKNOWN};
    std::vector<std::uint8_t> blur_fullscreen_vs{};
    std::vector<std::uint8_t> blur_downsample_ps{};
    std::vector<std::uint8_t> blur_upsample_ps{};
    std::vector<std::uint8_t> composite_fullscreen_vs{};
    std::vector<std::uint8_t> composite_ps{};
    bool initialized{};
    bool base_valid{};
    bool physical_valid{};
    std::uint64_t execution_sequence{};
    D3D11TwoLayerExecutionTrace last_execution_trace{};

    void invalidate_execution_evidence() noexcept {
        base_valid = false;
        physical_valid = false;
        last_execution_trace = {};
    }

    [[nodiscard]] bool publish_execution_evidence(
        const D3D11TwoLayerExecutionTrace& trace) noexcept {
        if (!d3d11_two_layer_execution_trace_is_complete(trace) ||
            trace.execution_sequence != d3d11_next_execution_sequence(execution_sequence)) {
            return false;
        }
        last_execution_trace = trace;
        base_valid = true;
        physical_valid = trace.mode == renderer::LayerMode::physical_stack;
        execution_sequence = trace.execution_sequence;
        return true;
    }
};

namespace {

constexpr D3D11OpaqueBackdropSeed kOpaqueBackdropSeed = d3d11_opaque_backdrop_seed();

[[nodiscard]] constexpr DXGI_FORMAT working_dxgi_format(
    D3D11TwoLayerWorkingFormat format) noexcept {
    switch (format) {
    case D3D11TwoLayerWorkingFormat::rgba16_float:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case D3D11TwoLayerWorkingFormat::bgra8_unorm:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case D3D11TwoLayerWorkingFormat::unavailable:
        return DXGI_FORMAT_UNKNOWN;
    }
    return DXGI_FORMAT_UNKNOWN;
}

[[nodiscard]] constexpr D3D11GraphWorkingFormat blur_working_format(
    D3D11TwoLayerWorkingFormat format) noexcept {
    switch (format) {
    case D3D11TwoLayerWorkingFormat::rgba16_float:
        return D3D11GraphWorkingFormat::rgba16_float;
    case D3D11TwoLayerWorkingFormat::bgra8_unorm:
        return D3D11GraphWorkingFormat::bgra8_unorm;
    case D3D11TwoLayerWorkingFormat::unavailable:
        return D3D11GraphWorkingFormat::automatic;
    }
    return D3D11GraphWorkingFormat::automatic;
}

[[nodiscard]] bool copy_shader_bytecode(
    ShaderBytecode source,
    std::vector<std::uint8_t>& destination) {
    if (source.data == nullptr || source.size == 0U) {
        return false;
    }
    destination.assign(source.data, source.data + source.size);
    return true;
}

[[nodiscard]] ShaderBytecode shader_bytecode_view(
    const std::vector<std::uint8_t>& storage) noexcept {
    return {storage.data(), storage.size()};
}

[[nodiscard]] D3D11TwoLayerFormatSupport query_two_layer_format_support(
    ID3D11Device* device) noexcept {
    constexpr UINT required =
        D3D11_FORMAT_SUPPORT_RENDER_TARGET |
        D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
        D3D11_FORMAT_SUPPORT_BLENDABLE;
    return {
        graph_format_supports(device, DXGI_FORMAT_R16G16B16A16_FLOAT, required),
        graph_format_supports(device, DXGI_FORMAT_B8G8R8A8_UNORM, required),
    };
}

[[nodiscard]] bool create_opaque_surface_field(
    ID3D11Device* device,
    TextureView& output) noexcept {
    output = {};
    if (device == nullptr) {
        return false;
    }
    D3D11_TEXTURE2D_DESC description{};
    description.Width = 1U;
    description.Height = 1U;
    description.MipLevels = 1U;
    description.ArraySize = 1U;
    description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    description.SampleDesc.Count = 1U;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA initial_data{
        kOpaqueBackdropSeed.surface_field_half.data(),
        static_cast<UINT>(sizeof(kOpaqueBackdropSeed.surface_field_half)),
        0U,
    };
    if (!succeeded(device->CreateTexture2D(
            &description,
            &initial_data,
            &output.texture)) ||
        !succeeded(device->CreateShaderResourceView(
            output.texture.Get(),
            nullptr,
            &output.srv))) {
        output = {};
        return false;
    }
    output.width = 1U;
    output.height = 1U;
    return true;
}

[[nodiscard]] bool texture_from_view(
    ID3D11ShaderResourceView* view,
    ComPtr<ID3D11Texture2D>& texture) noexcept {
    texture.Reset();
    if (view == nullptr) {
        return false;
    }
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    return resource != nullptr && succeeded(resource.As(&texture));
}

[[nodiscard]] bool is_whole_texture_view(ID3D11ShaderResourceView* view) noexcept {
    if (view == nullptr) {
        return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC description{};
    view->GetDesc(&description);
    return description.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D &&
        description.Texture2D.MostDetailedMip == 0U &&
        description.Texture2D.MipLevels == 1U;
}

[[nodiscard]] bool is_first_mip_target(ID3D11RenderTargetView* view) noexcept {
    if (view == nullptr) {
        return false;
    }
    D3D11_RENDER_TARGET_VIEW_DESC description{};
    view->GetDesc(&description);
    return description.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D &&
        description.Texture2D.MipSlice == 0U;
}

[[nodiscard]] bool texture_belongs_to_device(
    ID3D11Texture2D* texture,
    ID3D11Device* expected) noexcept {
    if (texture == nullptr || expected == nullptr) {
        return false;
    }
    ComPtr<ID3D11Device> owner;
    texture->GetDevice(&owner);
    return owner.Get() == expected;
}

[[nodiscard]] bool context_belongs_to_device(
    ID3D11DeviceContext* context,
    ID3D11Device* expected) noexcept {
    if (context == nullptr || expected == nullptr) {
        return false;
    }
    ComPtr<ID3D11Device> owner;
    context->GetDevice(&owner);
    return owner.Get() == expected;
}

[[nodiscard]] bool is_supported_sdr_backdrop_format(DXGI_FORMAT format) noexcept {
    // The graph does not yet carry color-space metadata or tone mapping. Keep
    // HDR, typeless, sRGB, and other non-baseline inputs fail-closed.
    return format == DXGI_FORMAT_B8G8R8A8_UNORM ||
        format == DXGI_FORMAT_R8G8B8A8_UNORM;
}

[[nodiscard]] constexpr D3D11TwoLayerTargetFormat classify_target_format(
    DXGI_FORMAT format) noexcept {
    switch (format) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return D3D11TwoLayerTargetFormat::bgra8_unorm;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        return D3D11TwoLayerTargetFormat::rgba8_unorm;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return D3D11TwoLayerTargetFormat::bgra8_srgb;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return D3D11TwoLayerTargetFormat::rgba8_srgb;
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return D3D11TwoLayerTargetFormat::rgb10a2_unorm;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return D3D11TwoLayerTargetFormat::rgba16_float;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return D3D11TwoLayerTargetFormat::typeless;
    default:
        return D3D11TwoLayerTargetFormat::other;
    }
}

static_assert(d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    classify_target_format(DXGI_FORMAT_B8G8R8A8_UNORM)));
static_assert(d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    classify_target_format(DXGI_FORMAT_R8G8B8A8_UNORM)));
static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    classify_target_format(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)));
static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    classify_target_format(DXGI_FORMAT_R10G10B10A2_UNORM)));
static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    classify_target_format(DXGI_FORMAT_R16G16B16A16_FLOAT)));
static_assert(!d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    classify_target_format(DXGI_FORMAT_B8G8R8A8_TYPELESS)));

[[nodiscard]] bool is_single_sample_texture(
    const D3D11_TEXTURE2D_DESC& description) noexcept {
    return description.MipLevels == 1U && description.ArraySize == 1U &&
        description.SampleDesc.Count == 1U && description.SampleDesc.Quality == 0U;
}

[[nodiscard]] bool copy_resource_compatible(
    const D3D11_TEXTURE2D_DESC& source,
    const D3D11_TEXTURE2D_DESC& destination) noexcept {
    return source.Width == destination.Width && source.Height == destination.Height &&
        source.MipLevels == destination.MipLevels &&
        source.ArraySize == destination.ArraySize && source.Format == destination.Format &&
        source.SampleDesc.Count == destination.SampleDesc.Count &&
        source.SampleDesc.Quality == destination.SampleDesc.Quality &&
        source.Usage == D3D11_USAGE_DEFAULT && destination.Usage == D3D11_USAGE_DEFAULT &&
        source.CPUAccessFlags == 0U && destination.CPUAccessFlags == 0U;
}

void set_premultiplied_source_over(
    ID3D11DeviceContext* context,
    ID3D11BlendState* blend_state,
    bool enabled) noexcept {
    constexpr std::array<float, 4> blend_factor{};
    context->OMSetBlendState(
        enabled ? blend_state : nullptr,
        blend_factor.data(),
        D3D11_DEFAULT_SAMPLE_MASK);
}

}  // namespace

D3D11TwoLayerGraph::D3D11TwoLayerGraph() noexcept = default;
D3D11TwoLayerGraph::~D3D11TwoLayerGraph() { shutdown(); }

bool D3D11TwoLayerGraph::initialize(
    D3D11Device& device,
    const D3D11GraphDescription& description,
    const BlurShaderBytecode& blur_shaders,
    const CompositeShaderBytecode& composite_shaders) noexcept {
    try {
        const std::uint64_t previous_execution_sequence =
            impl_ == nullptr ? 0U : impl_->execution_sequence;
        auto replacement = std::make_unique<Impl>();
        replacement->execution_sequence = previous_execution_sequence;
        replacement->device = device.device();
        if (replacement->device == nullptr || description.width == 0U ||
            description.height == 0U ||
            !copy_shader_bytecode(
                blur_shaders.fullscreen_vs,
                replacement->blur_fullscreen_vs) ||
            !copy_shader_bytecode(
                blur_shaders.downsample_ps,
                replacement->blur_downsample_ps) ||
            !copy_shader_bytecode(
                blur_shaders.upsample_ps,
                replacement->blur_upsample_ps) ||
            !copy_shader_bytecode(
                composite_shaders.fullscreen_vs,
                replacement->composite_fullscreen_vs) ||
            !copy_shader_bytecode(
                composite_shaders.composite_ps,
                replacement->composite_ps)) {
            return false;
        }

        replacement->working_format = d3d11_two_layer_working_format(
            description.working_format,
            query_two_layer_format_support(replacement->device));
        if (replacement->working_format == D3D11TwoLayerWorkingFormat::unavailable) {
            return false;
        }
        D3D11GraphDescription working_description = description;
        working_description.working_format = blur_working_format(replacement->working_format);
        const BlurShaderBytecode owned_blur_shaders{
            shader_bytecode_view(replacement->blur_fullscreen_vs),
            shader_bytecode_view(replacement->blur_downsample_ps),
            shader_bytecode_view(replacement->blur_upsample_ps),
        };
        const CompositeShaderBytecode owned_composite_shaders{
            shader_bytecode_view(replacement->composite_fullscreen_vs),
            shader_bytecode_view(replacement->composite_ps),
        };
        const DXGI_FORMAT resolved_working_format =
            working_dxgi_format(replacement->working_format);
        if (resolved_working_format == DXGI_FORMAT_UNKNOWN ||
            !replacement->base_blur.initialize(
                device,
                working_description,
                owned_blur_shaders) ||
            !replacement->physical_blur.initialize(
                device,
                working_description,
                owned_blur_shaders) ||
            !replacement->composite.initialize(device, owned_composite_shaders) ||
            !create_opaque_surface_field(
                replacement->device,
                replacement->opaque_surface_field) ||
            !create_texture(
                replacement->device,
                description.width,
                description.height,
                resolved_working_format,
                replacement->physical_stack[0]) ||
            !create_texture(
                replacement->device,
                description.width,
                description.height,
                resolved_working_format,
                replacement->physical_stack[1])) {
            return false;
        }
        replacement->physical_stack_format = resolved_working_format;

        D3D11_BLEND_DESC blend_description{};
        D3D11_RENDER_TARGET_BLEND_DESC& target = blend_description.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = D3D11_BLEND_ONE;
        target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = D3D11_BLEND_OP_ADD;
        target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (!succeeded(replacement->device->CreateBlendState(
                &blend_description,
                &replacement->premultiplied_source_over))) {
            return false;
        }

        replacement->width = description.width;
        replacement->height = description.height;
        replacement->initialized = true;
        impl_.swap(replacement);
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::complete).report_success;
    } catch (const std::bad_alloc&) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::allocation_failure).report_success;
    } catch (...) {
        return d3d11_candidate_commit_decision(
            D3D11CandidateBuildOutcome::unexpected_exception).report_success;
    }
}

bool D3D11TwoLayerGraph::resize(
    D3D11Device& device,
    const D3D11GraphDescription& description) noexcept {
    if (!ready() || impl_->device != device.device() || description.width == 0U ||
        description.height == 0U) {
        return false;
    }
    const BlurShaderBytecode blur_shaders{
        shader_bytecode_view(impl_->blur_fullscreen_vs),
        shader_bytecode_view(impl_->blur_downsample_ps),
        shader_bytecode_view(impl_->blur_upsample_ps),
    };
    const CompositeShaderBytecode composite_shaders{
        shader_bytecode_view(impl_->composite_fullscreen_vs),
        shader_bytecode_view(impl_->composite_ps),
    };
    // initialize builds a complete candidate and swaps only after every GPU
    // object succeeds. Failure therefore preserves dimensions, validity, and
    // getters from the old graph. On success, D3D11 defers destruction of
    // resources still referenced by submitted commands, so releasing the old
    // application COM owners needs no blocking Flush/Wait here.
    return initialize(device, description, blur_shaders, composite_shaders);
}

bool D3D11TwoLayerGraph::render(
    ID3D11DeviceContext* context,
    ID3D11ShaderResourceView* frozen_base,
    const D3D11GlassLayer& first,
    const D3D11GlassLayer& second,
    ID3D11RenderTargetView* transparent_target,
    D3D11TwoLayerTargetColorSpace target_color_space,
    renderer::LayerMode mode) noexcept {
    if (impl_ == nullptr) {
        return false;
    }
    // A trace always describes the immediately preceding render call. Never
    // leave a prior successful trace or readable intermediate visible while a
    // later attempt is in flight or after it fails.
    impl_->invalidate_execution_evidence();
    if (impl_->device == nullptr || context == nullptr || transparent_target == nullptr) {
        return false;
    }
    if (!context_belongs_to_device(context, impl_->device)) {
        return false;
    }
    ComPtr<ID3D11Resource> target_resource;
    transparent_target->GetResource(&target_resource);
    if (target_resource == nullptr) {
        return false;
    }
    ComPtr<ID3D11Device> target_device;
    target_resource->GetDevice(&target_device);
    if (target_device.Get() != impl_->device) {
        return false;
    }

    constexpr std::array<float, 4> transparent{};
    bool transparent_target_non_aliasing = false;
    set_premultiplied_source_over(context, nullptr, false);
    const auto fail_closed = [&]() noexcept {
        set_premultiplied_source_over(context, nullptr, false);
        if (transparent_target_non_aliasing) {
            context->ClearRenderTargetView(transparent_target, transparent.data());
        }
        impl_->invalidate_execution_evidence();
        return false;
    };

    ComPtr<ID3D11Texture2D> target_texture;
    if (!succeeded(target_resource.As(&target_texture)) ||
        !is_first_mip_target(transparent_target)) {
        return fail_closed();
    }

    D3D11_TEXTURE2D_DESC target_description{};
    D3D11_RENDER_TARGET_VIEW_DESC target_view_description{};
    target_texture->GetDesc(&target_description);
    transparent_target->GetDesc(&target_view_description);
    const D3D11TwoLayerTargetFormat target_format =
        classify_target_format(target_description.Format);
    if (target_description.Width != impl_->width ||
        target_description.Height != impl_->height ||
        !is_single_sample_texture(target_description) ||
        (target_description.BindFlags & D3D11_BIND_RENDER_TARGET) == 0U) {
        return fail_closed();
    }
    const D3D11TwoLayerRouting routing = d3d11_two_layer_routing(mode);
    if (!ready() || frozen_base == nullptr || first.surface_field == nullptr ||
        second.surface_field == nullptr || !routing.valid ||
        target_view_description.Format != target_description.Format ||
        !graph_format_supports(
            impl_->device,
            target_description.Format,
            D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE)) {
        return fail_closed();
    }

    ComPtr<ID3D11Texture2D> base_texture;
    ComPtr<ID3D11Texture2D> first_field_texture;
    ComPtr<ID3D11Texture2D> second_field_texture;
    if (!texture_from_view(frozen_base, base_texture) ||
        !texture_from_view(first.surface_field, first_field_texture) ||
        !texture_from_view(second.surface_field, second_field_texture) ||
        !is_whole_texture_view(frozen_base) ||
        !is_whole_texture_view(first.surface_field) ||
        !is_whole_texture_view(second.surface_field) ||
        !texture_belongs_to_device(base_texture.Get(), impl_->device) ||
        !texture_belongs_to_device(first_field_texture.Get(), impl_->device) ||
        !texture_belongs_to_device(second_field_texture.Get(), impl_->device)) {
        return fail_closed();
    }

    D3D11_TEXTURE2D_DESC base_description{};
    D3D11_TEXTURE2D_DESC first_field_description{};
    D3D11_TEXTURE2D_DESC second_field_description{};
    base_texture->GetDesc(&base_description);
    first_field_texture->GetDesc(&first_field_description);
    second_field_texture->GetDesc(&second_field_description);
    const auto valid_field = [&](const D3D11_TEXTURE2D_DESC& description) noexcept {
        // Surface Fields are normalized-UV inputs and may be lower resolution,
        // but their aspect must match the output to preserve shape geometry.
        return d3d11_surface_field_extent_is_compatible(
                   description.Width,
                   description.Height,
                   impl_->width,
                   impl_->height) &&
            is_single_sample_texture(description) &&
            description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT &&
            (description.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0U;
    };
    if (base_description.Width != impl_->width || base_description.Height != impl_->height ||
        !is_single_sample_texture(base_description) ||
        !is_supported_sdr_backdrop_format(base_description.Format) ||
        (base_description.BindFlags & D3D11_BIND_SHADER_RESOURCE) == 0U ||
        !graph_format_supports(
            impl_->device,
            base_description.Format,
            D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) ||
        !graph_format_supports(
            impl_->device,
            DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) ||
        !valid_field(first_field_description) || !valid_field(second_field_description)) {
        return fail_closed();
    }

    ComPtr<ID3D11Texture2D> base_blurred_texture;
    ComPtr<ID3D11Texture2D> physical_blurred_texture;
    if (!texture_from_view(impl_->base_blur.blurred(), base_blurred_texture) ||
        !texture_from_view(impl_->physical_blur.blurred(), physical_blurred_texture)) {
        return fail_closed();
    }
    D3D11_TEXTURE2D_DESC base_blurred_description{};
    D3D11_TEXTURE2D_DESC physical_blurred_description{};
    base_blurred_texture->GetDesc(&base_blurred_description);
    physical_blurred_texture->GetDesc(&physical_blurred_description);
    const DXGI_FORMAT expected_working_format = working_dxgi_format(impl_->working_format);
    const auto valid_internal_blur = [&](
        ID3D11Texture2D* texture,
        const D3D11_TEXTURE2D_DESC& description) noexcept {
        return texture_belongs_to_device(texture, impl_->device) &&
            description.Width == impl_->width && description.Height == impl_->height &&
            is_single_sample_texture(description) &&
            (description.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0U &&
            (description.BindFlags & D3D11_BIND_RENDER_TARGET) != 0U &&
            graph_format_supports(
                impl_->device,
                description.Format,
                D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
                    D3D11_FORMAT_SUPPORT_RENDER_TARGET);
    };
    if (base_blurred_description.Format != expected_working_format ||
        physical_blurred_description.Format != expected_working_format ||
        !valid_internal_blur(base_blurred_texture.Get(), base_blurred_description) ||
        !valid_internal_blur(physical_blurred_texture.Get(), physical_blurred_description)) {
        return fail_closed();
    }
    const D3D11TwoLayerResourceIdentity resources{
        base_texture.Get(),
        first_field_texture.Get(),
        second_field_texture.Get(),
        target_texture.Get(),
        base_blurred_texture.Get(),
        physical_blurred_texture.Get(),
        impl_->physical_stack[0].texture.Get(),
        impl_->physical_stack[1].texture.Get(),
    };
    const D3D11TwoLayerResourceRoleValidation resource_roles =
        d3d11_validate_two_layer_resource_roles(resources);
    const std::uint64_t next_execution_sequence =
        d3d11_next_execution_sequence(impl_->execution_sequence);
    if (!resource_roles.valid) {
        return fail_closed();
    }
    // Clearing a rejected output is safe only after proving that it does not
    // alias the caller-owned frozen input or either Surface Field.
    transparent_target_non_aliasing = true;
    if (next_execution_sequence == 0U ||
        !d3d11_two_layer_target_contract_is_accepted(
            target_format,
            target_color_space)) {
        return fail_closed();
    }

    D3D11TwoLayerExecutionTrace trace{};
    trace.execution_sequence = next_execution_sequence;
    trace.mode = mode;
    trace.working_format = impl_->working_format;
    trace.target_format = target_format;
    trace.target_color_space = target_color_space;
    trace.caller_sdr_attested =
        target_color_space == D3D11TwoLayerTargetColorSpace::baseline_sdr;
    trace.target_contract_accepted = d3d11_two_layer_target_contract_is_accepted(
        target_format,
        target_color_space);
    trace.resource_roles = resource_roles;
    trace.resource_ids = {
        D3D11TwoLayerResourceId::caller_frozen_base,
        D3D11TwoLayerResourceId::caller_first_surface_field,
        D3D11TwoLayerResourceId::caller_second_surface_field,
        D3D11TwoLayerResourceId::caller_transparent_target,
        D3D11TwoLayerResourceId::graph_base_blurred,
        D3D11TwoLayerResourceId::graph_physical_blurred,
        D3D11TwoLayerResourceId::graph_physical_c1,
        D3D11TwoLayerResourceId::graph_physical_c2,
    };
    context->ClearRenderTargetView(transparent_target, transparent.data());
    if (mode == renderer::LayerMode::shared_backdrop) {
        trace.stages.opaque_base_normalization = D3D11TwoLayerStageState::not_applicable;
        trace.stages.first_layer_to_intermediate = D3D11TwoLayerStageState::not_applicable;
        trace.stages.first_composite_blur = D3D11TwoLayerStageState::not_applicable;
        trace.stages.second_layer_to_intermediate = D3D11TwoLayerStageState::not_applicable;
        trace.stages.physical_ping_pong = D3D11TwoLayerStageState::not_applicable;
        trace.stages.transparent_redraw = D3D11TwoLayerStageState::not_applicable;
        trace.readbacks.physical_c1 = D3D11TwoLayerReadbackState::not_applicable;
        trace.readbacks.physical_c1_blur = D3D11TwoLayerReadbackState::not_applicable;
        trace.readbacks.physical_stack_output =
            D3D11TwoLayerReadbackState::not_applicable;
    }

    const auto render_layer = [&](ID3D11ShaderResourceView* sharp,
                                  ID3D11ShaderResourceView* blurred,
                                  const D3D11GlassLayer& layer,
                                  ID3D11RenderTargetView* target,
                                  bool source_over) noexcept {
        set_premultiplied_source_over(
            context,
            impl_->premultiplied_source_over.Get(),
            source_over);
        return impl_->composite.render(
            context,
            sharp,
            blurred,
            layer.surface_field,
            target,
            layer.material,
            impl_->width,
            impl_->height);
    };

    const auto select_second_sharp = [&]() noexcept -> ID3D11ShaderResourceView* {
        return d3d11_select_two_layer_backdrop(
            routing.second_sharp_source,
            frozen_base,
            impl_->physical_stack[0].srv.Get());
    };
    const auto select_second_blur = [&]() noexcept -> ID3D11ShaderResourceView* {
        return d3d11_select_two_layer_backdrop(
            routing.second_blur_source,
            impl_->base_blur.blurred(),
            impl_->physical_blur.blurred());
    };
    const auto resolved_sharp_source = [&](ID3D11ShaderResourceView* source) noexcept {
        if (source == frozen_base) {
            return D3D11TwoLayerResolvedSource::frozen_base;
        }
        if (source == impl_->physical_stack[0].srv.Get()) {
            return D3D11TwoLayerResolvedSource::first_composited;
        }
        return D3D11TwoLayerResolvedSource::unavailable;
    };
    const auto resolved_blur_source = [&](ID3D11ShaderResourceView* source) noexcept {
        if (source == impl_->base_blur.blurred()) {
            return D3D11TwoLayerResolvedSource::frozen_base_blur;
        }
        if (source == impl_->physical_blur.blurred()) {
            return D3D11TwoLayerResolvedSource::first_composited_blur;
        }
        return D3D11TwoLayerResolvedSource::unavailable;
    };

    set_premultiplied_source_over(context, nullptr, false);
    if (!impl_->base_blur.execute(context, frozen_base)) {
        return fail_closed();
    }
    trace.stages.frozen_base_blur = D3D11TwoLayerStageState::executed;
    trace.readbacks.base_blurred = D3D11TwoLayerReadbackState::available;

    if (!routing.uses_physical_ping_pong) {
        ID3D11ShaderResourceView* second_sharp = select_second_sharp();
        ID3D11ShaderResourceView* second_blur = select_second_blur();
        trace.resolved_second_sharp_source = resolved_sharp_source(second_sharp);
        trace.resolved_second_blur_source = resolved_blur_source(second_blur);
        if (routing.normalizes_base_to_opaque ||
            routing.redraws_first_to_transparent_output || second_sharp == nullptr ||
            second_blur == nullptr ||
            trace.resolved_second_sharp_source !=
                d3d11_resolved_sharp_source(routing.second_sharp_source) ||
            trace.resolved_second_blur_source !=
                d3d11_resolved_blur_source(routing.second_blur_source)) {
            return fail_closed();
        }
        if (!render_layer(
                frozen_base,
                impl_->base_blur.blurred(),
                first,
                transparent_target,
                false)) {
            return fail_closed();
        }
        trace.stages.first_layer_to_transparent_output =
            D3D11TwoLayerStageState::executed;
        if (!render_layer(
                second_sharp,
                second_blur,
                second,
                transparent_target,
                true)) {
            return fail_closed();
        }
        trace.stages.second_layer_to_transparent_output =
            D3D11TwoLayerStageState::executed;
        trace.valid = true;
        set_premultiplied_source_over(context, nullptr, false);
        if (!impl_->publish_execution_evidence(trace)) {
            return fail_closed();
        }
        return true;
    }

    if (!routing.normalizes_base_to_opaque ||
        !routing.redraws_first_to_transparent_output) {
        return fail_closed();
    }

    if (impl_->physical_stack[0].texture == nullptr ||
        impl_->physical_stack[1].texture == nullptr ||
        impl_->physical_stack[0].width != impl_->width ||
        impl_->physical_stack[0].height != impl_->height ||
        impl_->physical_stack[1].width != impl_->width ||
        impl_->physical_stack[1].height != impl_->height ||
        impl_->physical_stack_format != expected_working_format) {
        return fail_closed();
    }

    D3D11_TEXTURE2D_DESC first_stack_description{};
    D3D11_TEXTURE2D_DESC second_stack_description{};
    impl_->physical_stack[0].texture->GetDesc(&first_stack_description);
    impl_->physical_stack[1].texture->GetDesc(&second_stack_description);
    if (!copy_resource_compatible(first_stack_description, second_stack_description)) {
        return fail_closed();
    }

    // Desktop Duplication does not promise meaningful alpha. Normalize B into
    // the FP16-preferred working target with A=1 before source-over G1. This
    // extra fullscreen pass must be included in future Physical timing.
    const D3D11GlassLayer opaque_base{
        impl_->opaque_surface_field.srv.Get(),
        kOpaqueBackdropSeed.material,
    };
    if (!render_layer(
            frozen_base,
            frozen_base,
            opaque_base,
            impl_->physical_stack[0].rtv.Get(),
            false)) {
        return fail_closed();
    }
    trace.stages.opaque_base_normalization = D3D11TwoLayerStageState::executed;
    if (!render_layer(
            frozen_base,
            impl_->base_blur.blurred(),
            first,
            impl_->physical_stack[0].rtv.Get(),
            true)) {
        return fail_closed();
    }
    trace.stages.first_layer_to_intermediate = D3D11TwoLayerStageState::executed;
    trace.readbacks.physical_c1 = D3D11TwoLayerReadbackState::available;
    set_premultiplied_source_over(context, nullptr, false);
    if (!impl_->physical_blur.execute(context, impl_->physical_stack[0].srv.Get())) {
        return fail_closed();
    }
    trace.stages.first_composite_blur = D3D11TwoLayerStageState::executed;
    trace.readbacks.physical_c1_blur = D3D11TwoLayerReadbackState::available;

    // Pong: C2 = G2 source-over C1, where G2 samples C1 and Blur(C1).
    context->CopyResource(
        impl_->physical_stack[1].texture.Get(),
        impl_->physical_stack[0].texture.Get());
    ID3D11ShaderResourceView* second_sharp = select_second_sharp();
    ID3D11ShaderResourceView* second_blur = select_second_blur();
    trace.resolved_second_sharp_source = resolved_sharp_source(second_sharp);
    trace.resolved_second_blur_source = resolved_blur_source(second_blur);
    if (second_sharp == nullptr || second_blur == nullptr ||
        trace.resolved_second_sharp_source !=
            d3d11_resolved_sharp_source(routing.second_sharp_source) ||
        trace.resolved_second_blur_source !=
            d3d11_resolved_blur_source(routing.second_blur_source)) {
        return fail_closed();
    }
    if (!render_layer(
            second_sharp,
            second_blur,
            second,
            impl_->physical_stack[1].rtv.Get(),
            true)) {
        return fail_closed();
    }
    trace.stages.second_layer_to_intermediate = D3D11TwoLayerStageState::executed;
    trace.stages.physical_ping_pong = D3D11TwoLayerStageState::executed;
    trace.readbacks.physical_stack_output = D3D11TwoLayerReadbackState::available;

    // The DirectComposition-facing result stays transparent. Re-render the two
    // deterministic glass layers over a transparent target while retaining C1
    // solely as the Physical Stack optical input for G2.
    context->ClearRenderTargetView(transparent_target, transparent.data());
    if (!render_layer(
            frozen_base,
            impl_->base_blur.blurred(),
            first,
            transparent_target,
            false)) {
        return fail_closed();
    }
    trace.stages.first_layer_to_transparent_output =
        D3D11TwoLayerStageState::executed;
    if (!render_layer(
            second_sharp,
            second_blur,
            second,
            transparent_target,
            true)) {
        return fail_closed();
    }
    trace.stages.second_layer_to_transparent_output =
        D3D11TwoLayerStageState::executed;
    trace.stages.transparent_redraw = D3D11TwoLayerStageState::executed;
    trace.valid = true;
    set_premultiplied_source_over(context, nullptr, false);
    if (!impl_->publish_execution_evidence(trace)) {
        return fail_closed();
    }
    return true;
}

ID3D11ShaderResourceView* D3D11TwoLayerGraph::base_blurred() const noexcept {
    return impl_ != nullptr && impl_->base_valid ? impl_->base_blur.blurred() : nullptr;
}

ID3D11ShaderResourceView* D3D11TwoLayerGraph::first_composited() const noexcept {
    return impl_ != nullptr && impl_->physical_valid
        ? impl_->physical_stack[0].srv.Get()
        : nullptr;
}

ID3D11ShaderResourceView* D3D11TwoLayerGraph::first_composited_blurred() const noexcept {
    return impl_ != nullptr && impl_->physical_valid
        ? impl_->physical_blur.blurred()
        : nullptr;
}

ID3D11ShaderResourceView* D3D11TwoLayerGraph::physical_stack_output() const noexcept {
    return impl_ != nullptr && impl_->physical_valid
        ? impl_->physical_stack[1].srv.Get()
        : nullptr;
}

const D3D11TwoLayerExecutionTrace&
D3D11TwoLayerGraph::last_execution_trace() const noexcept {
    static const D3D11TwoLayerExecutionTrace invalid{};
    return impl_ == nullptr ? invalid : impl_->last_execution_trace;
}

D3D11TwoLayerWorkingFormat D3D11TwoLayerGraph::working_format() const noexcept {
    return impl_ == nullptr
        ? D3D11TwoLayerWorkingFormat::unavailable
        : impl_->working_format;
}

bool D3D11TwoLayerGraph::ready() const noexcept {
    return impl_ != nullptr && impl_->initialized && impl_->device != nullptr &&
        impl_->base_blur.ready() && impl_->physical_blur.ready() &&
        impl_->opaque_surface_field.srv != nullptr &&
        impl_->physical_stack[0].texture != nullptr &&
        impl_->physical_stack[0].srv != nullptr && impl_->physical_stack[0].rtv != nullptr &&
        impl_->physical_stack[1].texture != nullptr &&
        impl_->physical_stack[1].srv != nullptr && impl_->physical_stack[1].rtv != nullptr &&
        impl_->physical_stack[0].width == impl_->width &&
        impl_->physical_stack[0].height == impl_->height &&
        impl_->physical_stack[1].width == impl_->width &&
        impl_->physical_stack[1].height == impl_->height &&
        !impl_->blur_fullscreen_vs.empty() && !impl_->blur_downsample_ps.empty() &&
        !impl_->blur_upsample_ps.empty() && !impl_->composite_fullscreen_vs.empty() &&
        !impl_->composite_ps.empty() &&
        impl_->physical_stack_format == working_dxgi_format(impl_->working_format) &&
        impl_->physical_stack_format != DXGI_FORMAT_UNKNOWN &&
        impl_->premultiplied_source_over != nullptr;
}

void D3D11TwoLayerGraph::shutdown() noexcept { impl_.reset(); }

}  // namespace liquid_glass::platform::windows
