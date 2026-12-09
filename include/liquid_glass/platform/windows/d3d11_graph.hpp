#pragma once

#include "liquid_glass/core/material.hpp"
#include "liquid_glass/platform/windows/d3d11_backend.hpp"
#include "liquid_glass/renderer/compositor.hpp"
#include "liquid_glass/renderer/surface_field.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

struct ID3D11PixelShader;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;
struct ID3D11VertexShader;

namespace liquid_glass::platform::windows {

struct ShaderBytecode final {
    const std::uint8_t* data{};
    std::size_t size{};
};

struct BlurShaderBytecode final {
    ShaderBytecode fullscreen_vs{};
    ShaderBytecode downsample_ps{};
    ShaderBytecode upsample_ps{};
};

struct CompositeShaderBytecode final {
    ShaderBytecode fullscreen_vs{};
    ShaderBytecode composite_ps{};
};

enum class D3D11GraphWorkingFormat : std::uint8_t {
    automatic,
    rgba16_float,
    bgra8_unorm,
};

struct D3D11GraphDescription final {
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t levels{4U};
    D3D11GraphWorkingFormat working_format{D3D11GraphWorkingFormat::automatic};
};

enum class D3D11TwoLayerBackdropSource : std::uint8_t {
    frozen_base,
    first_composited,
};

// LayerMode resolves to a source-routing command plan rather than a shader
// permutation. Runtime execution consumes these fields directly; constexpr
// inspection is only source-contract evidence, never proof of GPU execution.
struct D3D11TwoLayerRouting final {
    bool valid{};
    D3D11TwoLayerBackdropSource second_sharp_source{
        D3D11TwoLayerBackdropSource::frozen_base};
    D3D11TwoLayerBackdropSource second_blur_source{
        D3D11TwoLayerBackdropSource::frozen_base};
    bool uses_physical_ping_pong{};
    bool normalizes_base_to_opaque{};
    bool redraws_first_to_transparent_output{};
};

[[nodiscard]] constexpr D3D11TwoLayerRouting d3d11_two_layer_routing(
    renderer::LayerMode mode) noexcept {
    switch (mode) {
    case renderer::LayerMode::physical_stack:
        return {
            true,
            D3D11TwoLayerBackdropSource::first_composited,
            D3D11TwoLayerBackdropSource::first_composited,
            true,
            true,
            true,
        };
    case renderer::LayerMode::shared_backdrop:
        return {
            true,
            D3D11TwoLayerBackdropSource::frozen_base,
            D3D11TwoLayerBackdropSource::frozen_base,
            false,
            false,
            false,
        };
    case renderer::LayerMode::native_solid:
    case renderer::LayerMode::compatibility_blur:
        return {};
    }
    return {};
}

template <typename Value>
[[nodiscard]] constexpr Value d3d11_select_two_layer_backdrop(
    D3D11TwoLayerBackdropSource source,
    Value frozen_base,
    Value first_composited) noexcept {
    switch (source) {
    case D3D11TwoLayerBackdropSource::frozen_base:
        return frozen_base;
    case D3D11TwoLayerBackdropSource::first_composited:
        return first_composited;
    }
    return {};
}

struct D3D11GlassLayer final {
    ID3D11ShaderResourceView* surface_field{};
    core::MaterialConstants material{};
};

[[nodiscard]] constexpr bool d3d11_surface_field_extent_is_compatible(
    std::uint32_t field_width,
    std::uint32_t field_height,
    std::uint32_t output_width,
    std::uint32_t output_height) noexcept {
    if (field_width < 2U || field_height < 2U || output_width == 0U ||
        output_height == 0U) {
        return false;
    }
    const std::uint64_t width_projection =
        static_cast<std::uint64_t>(field_width) * output_height;
    const std::uint64_t height_projection =
        static_cast<std::uint64_t>(field_height) * output_width;
    const std::uint64_t difference = width_projection >= height_projection
        ? width_projection - height_projection
        : height_projection - width_projection;
    // Integer form of 2*difference <= min(output_width, output_height).
    // Division first avoids overflow and admits at most half a quantized field
    // pixel of aspect error after nearest-integer downscaling.
    const std::uint64_t tolerance =
        static_cast<std::uint64_t>(
            output_width < output_height ? output_width : output_height) /
        2U;
    return difference <= tolerance;
}

// Physical Stack normalizes the captured base to opaque before composing G1;
// Desktop Duplication does not define captured alpha as one. This constexpr
// seed is shared by the implementation and source-contract tests.
struct D3D11OpaqueBackdropSeed final {
    std::array<std::uint16_t, 4> surface_field_half{};
    core::MaterialConstants material{};
};

[[nodiscard]] constexpr D3D11OpaqueBackdropSeed d3d11_opaque_backdrop_seed() noexcept {
    D3D11OpaqueBackdropSeed seed{};
    // R16_FLOAT: {coverage=1, encoded normal=(0.5, 0.5), edge=0}.
    seed.surface_field_half = {0x3C00U, 0x3800U, 0x3800U, 0x0000U};
    seed.material.optics[3] = 1.0F;
    seed.material.tint = {1.0F, 1.0F, 1.0F, 1.0F};
    return seed;
}

enum class D3D11TwoLayerWorkingFormat : std::uint8_t {
    unavailable,
    rgba16_float,
    bgra8_unorm,
};

struct D3D11TwoLayerFormatSupport final {
    bool rgba16_float{};
    bool bgra8_unorm{};
};

[[nodiscard]] constexpr D3D11TwoLayerWorkingFormat d3d11_two_layer_working_format(
    D3D11GraphWorkingFormat requested,
    D3D11TwoLayerFormatSupport support) noexcept {
    switch (requested) {
    case D3D11GraphWorkingFormat::automatic:
        if (support.rgba16_float) {
            return D3D11TwoLayerWorkingFormat::rgba16_float;
        }
        return support.bgra8_unorm
            ? D3D11TwoLayerWorkingFormat::bgra8_unorm
            : D3D11TwoLayerWorkingFormat::unavailable;
    case D3D11GraphWorkingFormat::rgba16_float:
        return support.rgba16_float
            ? D3D11TwoLayerWorkingFormat::rgba16_float
            : D3D11TwoLayerWorkingFormat::unavailable;
    case D3D11GraphWorkingFormat::bgra8_unorm:
        return support.bgra8_unorm
            ? D3D11TwoLayerWorkingFormat::bgra8_unorm
            : D3D11TwoLayerWorkingFormat::unavailable;
    }
    return D3D11TwoLayerWorkingFormat::unavailable;
}

enum class D3D11TwoLayerTargetFormat : std::uint8_t {
    bgra8_unorm,
    rgba8_unorm,
    bgra8_srgb,
    rgba8_srgb,
    rgb10a2_unorm,
    rgba16_float,
    typeless,
    other,
};

[[nodiscard]] constexpr bool d3d11_two_layer_target_format_is_reviewed_baseline_unorm(
    D3D11TwoLayerTargetFormat format) noexcept {
    return format == D3D11TwoLayerTargetFormat::bgra8_unorm ||
        format == D3D11TwoLayerTargetFormat::rgba8_unorm;
}

enum class D3D11TwoLayerTargetColorSpace : std::uint8_t {
    unknown,
    baseline_sdr,
};

// baseline_sdr is a caller attestation that the target belongs to the reviewed
// SDR composition path. It is not independent proof of transfer metadata or
// linear-light processing.
[[nodiscard]] constexpr bool d3d11_two_layer_target_contract_is_accepted(
    D3D11TwoLayerTargetFormat format,
    D3D11TwoLayerTargetColorSpace color_space) noexcept {
    return color_space == D3D11TwoLayerTargetColorSpace::baseline_sdr &&
        d3d11_two_layer_target_format_is_reviewed_baseline_unorm(format);
}

struct D3D11TwoLayerStateModel final {
    std::uint32_t width{};
    std::uint32_t height{};
    D3D11TwoLayerWorkingFormat working_format{
        D3D11TwoLayerWorkingFormat::unavailable};
    bool ready{};
};

// Allocation failures cannot be forced portably without replacing the process
// allocator. This model keeps the required boundary decision executable in
// ordinary unit tests: only a complete candidate may commit, while allocation
// and unexpected exceptions report failure and preserve the current graph.
enum class D3D11CandidateBuildOutcome : std::uint8_t {
    complete,
    invalid,
    allocation_failure,
    unexpected_exception,
};

struct D3D11CandidateCommitDecision final {
    bool commit_candidate{};
    bool report_success{};
    bool preserve_current{true};
};

[[nodiscard]] constexpr D3D11CandidateCommitDecision d3d11_candidate_commit_decision(
    D3D11CandidateBuildOutcome outcome) noexcept {
    if (outcome == D3D11CandidateBuildOutcome::complete) {
        return {true, true, false};
    }
    return {};
}

[[nodiscard]] constexpr D3D11TwoLayerStateModel d3d11_two_layer_resize_commit(
    D3D11TwoLayerStateModel current,
    D3D11TwoLayerStateModel candidate,
    bool candidate_complete) noexcept {
    return candidate_complete && candidate.ready ? candidate : current;
}

// Resource identities are resolved from the caller's views before any draw or
// copy. A ready graph has already allocated ping/pong, so every identity is
// required. The two fields may intentionally share one read-only texture, but
// no external source may alias a writable graph target.
struct D3D11TwoLayerResourceIdentity final {
    const void* frozen_base{};
    const void* first_surface_field{};
    const void* second_surface_field{};
    const void* transparent_target{};
    const void* base_blurred{};
    const void* physical_blurred{};
    const void* physical_ping{};
    const void* physical_pong{};
};

// The pointer-bearing identity set above is intentionally transient. This
// pointer-free result is safe to retain in an execution trace and records
// exactly which in-process role-identity checks were performed.
struct D3D11TwoLayerResourceRoleValidation final {
    bool checked{};
    bool required_roles_present{};
    bool frozen_base_distinct_from_surface_fields{};
    bool external_sources_distinct_from_writable_targets{};
    bool writable_targets_pairwise_distinct{};
    bool valid{};
};

// Stable role identifiers are the only resource identity allowed to escape
// render execution. They describe ownership/graph role, never an address or
// COM interface value, so traces remain safe to retain and serialize.
enum class D3D11TwoLayerResourceId : std::uint8_t {
    unavailable,
    caller_frozen_base,
    caller_first_surface_field,
    caller_second_surface_field,
    caller_transparent_target,
    graph_base_blurred,
    graph_physical_blurred,
    graph_physical_c1,
    graph_physical_c2,
};

struct D3D11TwoLayerResourceIdTrace final {
    D3D11TwoLayerResourceId frozen_base{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId first_surface_field{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId second_surface_field{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId transparent_target{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId base_blurred{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId physical_blurred{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId physical_c1{D3D11TwoLayerResourceId::unavailable};
    D3D11TwoLayerResourceId physical_c2{D3D11TwoLayerResourceId::unavailable};
};

[[nodiscard]] constexpr bool d3d11_two_layer_resource_ids_are_complete(
    const D3D11TwoLayerResourceIdTrace& ids) noexcept {
    return ids.frozen_base == D3D11TwoLayerResourceId::caller_frozen_base &&
        ids.first_surface_field == D3D11TwoLayerResourceId::caller_first_surface_field &&
        ids.second_surface_field == D3D11TwoLayerResourceId::caller_second_surface_field &&
        ids.transparent_target == D3D11TwoLayerResourceId::caller_transparent_target &&
        ids.base_blurred == D3D11TwoLayerResourceId::graph_base_blurred &&
        ids.physical_blurred == D3D11TwoLayerResourceId::graph_physical_blurred &&
        ids.physical_c1 == D3D11TwoLayerResourceId::graph_physical_c1 &&
        ids.physical_c2 == D3D11TwoLayerResourceId::graph_physical_c2;
}

[[nodiscard]] constexpr D3D11TwoLayerResourceRoleValidation
d3d11_validate_two_layer_resource_roles(
    const D3D11TwoLayerResourceIdentity& resources) noexcept {
    D3D11TwoLayerResourceRoleValidation result{};
    result.checked = true;
    result.required_roles_present = resources.frozen_base != nullptr &&
        resources.first_surface_field != nullptr &&
        resources.second_surface_field != nullptr &&
        resources.transparent_target != nullptr && resources.base_blurred != nullptr &&
        resources.physical_blurred != nullptr && resources.physical_ping != nullptr &&
        resources.physical_pong != nullptr;
    result.frozen_base_distinct_from_surface_fields = resources.frozen_base != nullptr &&
        resources.first_surface_field != nullptr && resources.second_surface_field != nullptr &&
        resources.frozen_base != resources.first_surface_field &&
        resources.frozen_base != resources.second_surface_field;

    const std::array external_sources{
        resources.frozen_base,
        resources.first_surface_field,
        resources.second_surface_field,
    };
    const std::array writable_targets{
        resources.transparent_target,
        resources.base_blurred,
        resources.physical_blurred,
        resources.physical_ping,
        resources.physical_pong,
    };
    result.external_sources_distinct_from_writable_targets = true;
    for (const void* source : external_sources) {
        for (const void* writable : writable_targets) {
            if (source == nullptr || writable == nullptr || source == writable) {
                result.external_sources_distinct_from_writable_targets = false;
            }
        }
    }
    result.writable_targets_pairwise_distinct = true;
    for (std::size_t left = 0; left < writable_targets.size(); ++left) {
        if (writable_targets[left] == nullptr) {
            result.writable_targets_pairwise_distinct = false;
            continue;
        }
        for (std::size_t right = left + 1U; right < writable_targets.size(); ++right) {
            if (writable_targets[right] == nullptr ||
                writable_targets[left] == writable_targets[right]) {
                result.writable_targets_pairwise_distinct = false;
            }
        }
    }
    result.valid = result.required_roles_present &&
        result.frozen_base_distinct_from_surface_fields &&
        result.external_sources_distinct_from_writable_targets &&
        result.writable_targets_pairwise_distinct;
    return result;
}

[[nodiscard]] constexpr bool d3d11_two_layer_resources_are_non_aliasing(
    const D3D11TwoLayerResourceIdentity& resources) noexcept {
    return d3d11_validate_two_layer_resource_roles(resources).valid;
}

enum class D3D11TwoLayerResolvedSource : std::uint8_t {
    unavailable,
    frozen_base,
    frozen_base_blur,
    first_composited,
    first_composited_blur,
};

enum class D3D11TwoLayerStageState : std::uint8_t {
    not_applicable,
    not_executed,
    executed,
};

// StageState records which D3D11 commands the graph issued; it is not a GPU
// completion fence. ReadbackState records which graph-owned SRVs are eligible
// for a caller-managed copy/query/readback after a successful render.
enum class D3D11TwoLayerReadbackState : std::uint8_t {
    unavailable,
    available,
    not_applicable,
};

struct D3D11TwoLayerStageTrace final {
    D3D11TwoLayerStageState frozen_base_blur{D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState opaque_base_normalization{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState first_layer_to_intermediate{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState first_composite_blur{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState second_layer_to_intermediate{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState physical_ping_pong{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState first_layer_to_transparent_output{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState second_layer_to_transparent_output{
        D3D11TwoLayerStageState::not_executed};
    D3D11TwoLayerStageState transparent_redraw{
        D3D11TwoLayerStageState::not_executed};
};

struct D3D11TwoLayerReadbackTrace final {
    // Only graph-owned SRVs appear here. The caller owns frozen_base and the
    // transparent final RTV, so neither is represented as a graph readback.
    D3D11TwoLayerReadbackState base_blurred{
        D3D11TwoLayerReadbackState::unavailable};
    D3D11TwoLayerReadbackState physical_c1{
        D3D11TwoLayerReadbackState::unavailable};
    D3D11TwoLayerReadbackState physical_c1_blur{
        D3D11TwoLayerReadbackState::unavailable};
    // Internal opaque C2; the caller owns and reads the transparent final RTV.
    D3D11TwoLayerReadbackState physical_stack_output{
        D3D11TwoLayerReadbackState::unavailable};
};

struct D3D11TwoLayerExecutionTrace final {
    bool valid{};
    std::uint64_t execution_sequence{};
    renderer::LayerMode mode{renderer::LayerMode::native_solid};
    D3D11TwoLayerResolvedSource resolved_second_sharp_source{
        D3D11TwoLayerResolvedSource::unavailable};
    D3D11TwoLayerResolvedSource resolved_second_blur_source{
        D3D11TwoLayerResolvedSource::unavailable};
    D3D11TwoLayerWorkingFormat working_format{D3D11TwoLayerWorkingFormat::unavailable};
    D3D11TwoLayerTargetFormat target_format{D3D11TwoLayerTargetFormat::other};
    D3D11TwoLayerTargetColorSpace target_color_space{
        D3D11TwoLayerTargetColorSpace::unknown};
    bool caller_sdr_attested{};
    bool target_contract_accepted{};
    D3D11TwoLayerResourceRoleValidation resource_roles{};
    D3D11TwoLayerResourceIdTrace resource_ids{};
    D3D11TwoLayerStageTrace stages{};
    D3D11TwoLayerReadbackTrace readbacks{};
};

[[nodiscard]] constexpr std::uint64_t d3d11_next_execution_sequence(
    std::uint64_t current) noexcept {
    return current == std::numeric_limits<std::uint64_t>::max() ? 0U : current + 1U;
}

[[nodiscard]] constexpr D3D11TwoLayerResolvedSource d3d11_resolved_sharp_source(
    D3D11TwoLayerBackdropSource source) noexcept {
    switch (source) {
    case D3D11TwoLayerBackdropSource::frozen_base:
        return D3D11TwoLayerResolvedSource::frozen_base;
    case D3D11TwoLayerBackdropSource::first_composited:
        return D3D11TwoLayerResolvedSource::first_composited;
    }
    return D3D11TwoLayerResolvedSource::unavailable;
}

[[nodiscard]] constexpr D3D11TwoLayerResolvedSource d3d11_resolved_blur_source(
    D3D11TwoLayerBackdropSource source) noexcept {
    switch (source) {
    case D3D11TwoLayerBackdropSource::frozen_base:
        return D3D11TwoLayerResolvedSource::frozen_base_blur;
    case D3D11TwoLayerBackdropSource::first_composited:
        return D3D11TwoLayerResolvedSource::first_composited_blur;
    }
    return D3D11TwoLayerResolvedSource::unavailable;
}

[[nodiscard]] constexpr bool d3d11_two_layer_execution_trace_is_complete(
    const D3D11TwoLayerExecutionTrace& trace) noexcept {
    if (!trace.valid || trace.execution_sequence == 0U || !trace.caller_sdr_attested ||
        trace.working_format == D3D11TwoLayerWorkingFormat::unavailable ||
        !trace.target_contract_accepted ||
        !d3d11_two_layer_target_contract_is_accepted(
            trace.target_format,
            trace.target_color_space) ||
        !trace.resource_roles.checked || !trace.resource_roles.required_roles_present ||
        !trace.resource_roles.frozen_base_distinct_from_surface_fields ||
        !trace.resource_roles.external_sources_distinct_from_writable_targets ||
        !trace.resource_roles.writable_targets_pairwise_distinct ||
        !trace.resource_roles.valid ||
        !d3d11_two_layer_resource_ids_are_complete(trace.resource_ids) ||
        trace.stages.frozen_base_blur != D3D11TwoLayerStageState::executed ||
        trace.stages.first_layer_to_transparent_output !=
            D3D11TwoLayerStageState::executed ||
        trace.stages.second_layer_to_transparent_output !=
            D3D11TwoLayerStageState::executed ||
        trace.readbacks.base_blurred != D3D11TwoLayerReadbackState::available) {
        return false;
    }
    if (trace.mode == renderer::LayerMode::shared_backdrop) {
        return trace.resolved_second_sharp_source ==
                D3D11TwoLayerResolvedSource::frozen_base &&
            trace.resolved_second_blur_source ==
                D3D11TwoLayerResolvedSource::frozen_base_blur &&
            trace.stages.opaque_base_normalization ==
                D3D11TwoLayerStageState::not_applicable &&
            trace.stages.first_layer_to_intermediate ==
                D3D11TwoLayerStageState::not_applicable &&
            trace.stages.first_composite_blur ==
                D3D11TwoLayerStageState::not_applicable &&
            trace.stages.second_layer_to_intermediate ==
                D3D11TwoLayerStageState::not_applicable &&
            trace.stages.physical_ping_pong == D3D11TwoLayerStageState::not_applicable &&
            trace.stages.transparent_redraw == D3D11TwoLayerStageState::not_applicable &&
            trace.readbacks.physical_c1 == D3D11TwoLayerReadbackState::not_applicable &&
            trace.readbacks.physical_c1_blur ==
                D3D11TwoLayerReadbackState::not_applicable &&
            trace.readbacks.physical_stack_output ==
                D3D11TwoLayerReadbackState::not_applicable;
    }
    if (trace.mode == renderer::LayerMode::physical_stack) {
        return trace.resolved_second_sharp_source ==
                D3D11TwoLayerResolvedSource::first_composited &&
            trace.resolved_second_blur_source ==
                D3D11TwoLayerResolvedSource::first_composited_blur &&
            trace.stages.opaque_base_normalization == D3D11TwoLayerStageState::executed &&
            trace.stages.first_layer_to_intermediate ==
                D3D11TwoLayerStageState::executed &&
            trace.stages.first_composite_blur == D3D11TwoLayerStageState::executed &&
            trace.stages.second_layer_to_intermediate ==
                D3D11TwoLayerStageState::executed &&
            trace.stages.physical_ping_pong == D3D11TwoLayerStageState::executed &&
            trace.stages.transparent_redraw == D3D11TwoLayerStageState::executed &&
            trace.readbacks.physical_c1 == D3D11TwoLayerReadbackState::available &&
            trace.readbacks.physical_c1_blur == D3D11TwoLayerReadbackState::available &&
            trace.readbacks.physical_stack_output == D3D11TwoLayerReadbackState::available;
    }
    return false;
}

class D3D11DualKawaseGraph final {
public:
    D3D11DualKawaseGraph() noexcept;
    ~D3D11DualKawaseGraph();
    D3D11DualKawaseGraph(const D3D11DualKawaseGraph&) = delete;
    D3D11DualKawaseGraph& operator=(const D3D11DualKawaseGraph&) = delete;

    [[nodiscard]] bool initialize(
        D3D11Device& device,
        const D3D11GraphDescription& description,
        const BlurShaderBytecode& shaders) noexcept;
    [[nodiscard]] bool resize(
        D3D11Device& device,
        const D3D11GraphDescription& description) noexcept;
    [[nodiscard]] bool execute(
        ID3D11DeviceContext* context,
        ID3D11ShaderResourceView* sharp) noexcept;
    [[nodiscard]] ID3D11ShaderResourceView* blurred() const noexcept;
    [[nodiscard]] bool ready() const noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class D3D11CompositePass final {
public:
    D3D11CompositePass() noexcept;
    ~D3D11CompositePass();
    D3D11CompositePass(const D3D11CompositePass&) = delete;
    D3D11CompositePass& operator=(const D3D11CompositePass&) = delete;

    [[nodiscard]] bool initialize(
        D3D11Device& device,
        const CompositeShaderBytecode& shaders) noexcept;
    [[nodiscard]] bool render(
        ID3D11DeviceContext* context,
        ID3D11ShaderResourceView* sharp,
        ID3D11ShaderResourceView* blurred,
        ID3D11ShaderResourceView* surface_field,
        ID3D11RenderTargetView* target,
        const core::MaterialConstants& material,
        std::uint32_t width,
        std::uint32_t height) noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class D3D11SurfaceFieldTexture final {
public:
    D3D11SurfaceFieldTexture() noexcept;
    ~D3D11SurfaceFieldTexture();
    D3D11SurfaceFieldTexture(const D3D11SurfaceFieldTexture&) = delete;
    D3D11SurfaceFieldTexture& operator=(const D3D11SurfaceFieldTexture&) = delete;

    [[nodiscard]] bool initialize(
        D3D11Device& device,
        std::uint32_t width,
        std::uint32_t height) noexcept;
    [[nodiscard]] bool update(
        ID3D11DeviceContext* context,
        const renderer::SurfaceField& field) noexcept;
    [[nodiscard]] ID3D11ShaderResourceView* srv() const noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Executes a frozen-base, two-layer optical graph and writes a transparent
// premultiplied glass overlay to the caller-provided target. In Physical Stack
// mode the class also retains the full-frame first and final composited backdrops
// used by the ping-pong route; they are unavailable in Shared Backdrop mode.
// target_color_space is mandatory caller attestation, not format-derived color
// metadata. unknown and any target outside the reviewed baseline SDR UNORM
// contract fail closed. Every render attempt invalidates the preceding trace
// and readable-SRV gates at entry; only a fully completed Shared or Physical
// route publishes a new non-zero sequence. base_blurred is readable after
// either route, while C1, Blur(C1), and internal opaque C2 are Physical-only.
class D3D11TwoLayerGraph final {
public:
    D3D11TwoLayerGraph() noexcept;
    ~D3D11TwoLayerGraph();
    D3D11TwoLayerGraph(const D3D11TwoLayerGraph&) = delete;
    D3D11TwoLayerGraph& operator=(const D3D11TwoLayerGraph&) = delete;

    [[nodiscard]] bool initialize(
        D3D11Device& device,
        const D3D11GraphDescription& description,
        const BlurShaderBytecode& blur_shaders,
        const CompositeShaderBytecode& composite_shaders) noexcept;
    [[nodiscard]] bool resize(
        D3D11Device& device,
        const D3D11GraphDescription& description) noexcept;
    [[nodiscard]] bool render(
        ID3D11DeviceContext* context,
        ID3D11ShaderResourceView* frozen_base,
        const D3D11GlassLayer& first,
        const D3D11GlassLayer& second,
        ID3D11RenderTargetView* transparent_target,
        D3D11TwoLayerTargetColorSpace target_color_space,
        renderer::LayerMode mode) noexcept;

    [[nodiscard]] ID3D11ShaderResourceView* base_blurred() const noexcept;
    // Physical-only readable intermediates. physical_stack_output is the
    // internal opaque C2 ping-pong result, not the caller-owned transparent
    // composition target.
    [[nodiscard]] ID3D11ShaderResourceView* first_composited() const noexcept;
    [[nodiscard]] ID3D11ShaderResourceView* first_composited_blurred() const noexcept;
    [[nodiscard]] ID3D11ShaderResourceView* physical_stack_output() const noexcept;
    [[nodiscard]] const D3D11TwoLayerExecutionTrace& last_execution_trace() const noexcept;
    [[nodiscard]] D3D11TwoLayerWorkingFormat working_format() const noexcept;
    [[nodiscard]] bool ready() const noexcept;
    void shutdown() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace liquid_glass::platform::windows
