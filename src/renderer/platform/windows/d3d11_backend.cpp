#include "liquid_glass/platform/windows/d3d11_backend.hpp"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>

namespace liquid_glass::platform::windows {
namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] bool succeeded(HRESULT result) noexcept {
    return SUCCEEDED(result);
}

[[nodiscard]] bool create_swap_chain_render_target(
    IDXGISwapChain1* swap_chain,
    ComPtr<ID3D11RenderTargetView>& render_target) noexcept {
    render_target.Reset();
    if (swap_chain == nullptr) {
        return false;
    }
    ComPtr<ID3D11Texture2D> back_buffer;
    if (!succeeded(swap_chain->GetBuffer(0U, IID_PPV_ARGS(&back_buffer)))) {
        return false;
    }
    ComPtr<ID3D11Device> device;
    back_buffer->GetDevice(&device);
    return device != nullptr && succeeded(device->CreateRenderTargetView(
        back_buffer.Get(),
        nullptr,
        &render_target));
}

}  // namespace

PresentResult classify_present_result(std::int32_t native_result) noexcept {
    const auto result = static_cast<HRESULT>(native_result);
    if (result == DXGI_STATUS_OCCLUDED) {
        return {PresentStatus::occluded, native_result};
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED) {
        return {PresentStatus::device_removed, native_result};
    }
    if (result == DXGI_ERROR_DEVICE_RESET) {
        return {PresentStatus::device_reset, native_result};
    }
    if (SUCCEEDED(result)) {
        return {PresentStatus::presented, native_result};
    }
    return {PresentStatus::failure, native_result};
}

DesktopFrameFreshness classify_desktop_frame_freshness(
    std::int64_t last_present_time_qpc,
    std::uint32_t accumulated_frames,
    std::uint32_t metadata_bytes) noexcept {
    // DXGI's pointer-only S_OK metadata boundary is conservative here: no
    // desktop presentation time, no accumulated desktop frame, and no desktop
    // move/dirty-rect metadata. Mixed zero/non-zero tuples are invalid rather
    // than silently advancing the content stream.
    if (last_present_time_qpc == 0 && accumulated_frames == 0U && metadata_bytes == 0U) {
        return DesktopFrameFreshness::pointer_only;
    }
    if (last_present_time_qpc > 0 && accumulated_frames > 0U) {
        return DesktopFrameFreshness::content;
    }
    return DesktopFrameFreshness::invalid;
}

bool valid_presenter_resize_transition(
    PresenterResizeStage from,
    PresenterResizeStage to) noexcept {
    switch (from) {
    case PresenterResizeStage::ready:
        return to == PresenterResizeStage::output_unbound ||
            to == PresenterResizeStage::failed;
    case PresenterResizeStage::output_unbound:
        return to == PresenterResizeStage::context_flushed ||
            to == PresenterResizeStage::failed;
    case PresenterResizeStage::context_flushed:
        return to == PresenterResizeStage::render_target_released ||
            to == PresenterResizeStage::failed;
    case PresenterResizeStage::render_target_released:
        return to == PresenterResizeStage::buffers_resized ||
            to == PresenterResizeStage::render_target_recreated ||
            to == PresenterResizeStage::failed;
    case PresenterResizeStage::buffers_resized:
        return to == PresenterResizeStage::render_target_recreated ||
            to == PresenterResizeStage::failed;
    case PresenterResizeStage::render_target_recreated:
        return to == PresenterResizeStage::ready ||
            to == PresenterResizeStage::failed;
    case PresenterResizeStage::failed:
        return to == PresenterResizeStage::ready;
    }
    return false;
}

struct D3D11Device::Impl final {
    ComPtr<ID3D11Device> device{};
    ComPtr<ID3D11DeviceContext> context{};
    DeviceNegotiationCapabilities capabilities{};
};

D3D11Device::D3D11Device() noexcept = default;
D3D11Device::~D3D11Device() { shutdown(); }

bool D3D11Device::initialize(bool enable_debug_layer) noexcept {
    try {
    auto replacement = std::make_unique<Impl>();
    // No driver worker threads: measured in Explorer (NVIDIA, 2026-11-16), a device without
    // this flag started 102 driver threads that stayed for the device's life. The glass is a
    // few full-screen passes a frame and has no use for them.
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
#if defined(_DEBUG)
    if (enable_debug_layer) {
        flags |= D3D11_CREATE_DEVICE_DEBUG;
    }
#else
    (void)enable_debug_layer;
#endif
    constexpr std::array feature_levels{
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
    };
    D3D_FEATURE_LEVEL selected{};
    HRESULT result = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        feature_levels.data(),
        static_cast<UINT>(feature_levels.size()),
        D3D11_SDK_VERSION,
        replacement->device.GetAddressOf(),
        &selected,
        replacement->context.GetAddressOf());
    if (result == E_INVALIDARG) {
        constexpr std::array fallback_levels{
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
        };
        result = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            fallback_levels.data(),
            static_cast<UINT>(fallback_levels.size()),
            D3D11_SDK_VERSION,
            replacement->device.GetAddressOf(),
            &selected,
            replacement->context.GetAddressOf());
    }
    if (!succeeded(result)) {
        return false;
    }
    replacement->capabilities.feature_level = static_cast<std::uint32_t>(selected);
    replacement->capabilities.bgra_support = true;
    D3D11_FEATURE_DATA_FORMAT_SUPPORT support{};
    support.InFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    const HRESULT support_result = replacement->device->CheckFeatureSupport(
        D3D11_FEATURE_FORMAT_SUPPORT,
        &support,
        sizeof(support));
    replacement->capabilities.fp16_render_target = succeeded(support_result) &&
        (support.OutFormatSupport & D3D11_FORMAT_SUPPORT_RENDER_TARGET) != 0U &&
        (support.OutFormatSupport & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) != 0U;
    impl_ = std::move(replacement);
    return true;
    } catch (...) {
        return false;
    }
}

void D3D11Device::shutdown() noexcept { impl_.reset(); }
bool D3D11Device::ready() const noexcept { return impl_ != nullptr && impl_->device != nullptr; }
ID3D11Device* D3D11Device::device() const noexcept { return impl_ == nullptr ? nullptr : impl_->device.Get(); }
ID3D11DeviceContext* D3D11Device::context() const noexcept { return impl_ == nullptr ? nullptr : impl_->context.Get(); }
const DeviceNegotiationCapabilities& D3D11Device::capabilities() const noexcept {
    static const DeviceNegotiationCapabilities empty{};
    return impl_ == nullptr ? empty : impl_->capabilities;
}

struct DesktopDuplicationSession::Impl final {
    ComPtr<IDXGIOutputDuplication> duplication{};
    ComPtr<ID3D11Texture2D> acquired{};
    std::uint64_t acquisition_sequence{};
    std::uint64_t content_sequence{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int32_t left{};
    std::int32_t top{};
    std::uint32_t rotation{};
    bool frame_acquired{};
};

DesktopDuplicationSession::DesktopDuplicationSession() noexcept = default;
DesktopDuplicationSession::~DesktopDuplicationSession() { shutdown(); }

bool DesktopDuplicationSession::initialize(
    D3D11Device& device,
    std::uint32_t output_index) noexcept {
    try {
    auto replacement = std::make_unique<Impl>();
    if (!device.ready()) {
        return false;
    }
    ComPtr<IDXGIDevice> dxgi_device;
    if (!succeeded(device.device()->QueryInterface(IID_PPV_ARGS(&dxgi_device)))) {
        return false;
    }
    ComPtr<IDXGIAdapter> adapter;
    if (!succeeded(dxgi_device->GetAdapter(adapter.GetAddressOf()))) {
        return false;
    }
    ComPtr<IDXGIOutput> output;
    if (!succeeded(adapter->EnumOutputs(output_index, output.GetAddressOf()))) {
        return false;
    }
    ComPtr<IDXGIOutput1> output1;
    if (!succeeded(output.As(&output1))) {
        return false;
    }
    if (!succeeded(output1->DuplicateOutput(device.device(), &replacement->duplication))) {
        return false;
    }
    DXGI_OUTDUPL_DESC duplication_description{};
    replacement->duplication->GetDesc(&duplication_description);
    replacement->rotation = static_cast<std::uint32_t>(duplication_description.Rotation);
    DXGI_OUTPUT_DESC description{};
    if (!succeeded(output->GetDesc(&description)) ||
        description.DesktopCoordinates.right <= description.DesktopCoordinates.left ||
        description.DesktopCoordinates.bottom <= description.DesktopCoordinates.top) {
        return false;
    }
    replacement->left = description.DesktopCoordinates.left;
    replacement->top = description.DesktopCoordinates.top;
    replacement->width = static_cast<std::uint32_t>(description.DesktopCoordinates.right -
        description.DesktopCoordinates.left);
    replacement->height = static_cast<std::uint32_t>(description.DesktopCoordinates.bottom -
        description.DesktopCoordinates.top);
    release();
    impl_ = std::move(replacement);
    return true;
    } catch (...) {
        return false;
    }
}

DesktopOutputGeometry DesktopDuplicationSession::output_geometry() const noexcept {
    if (impl_ == nullptr) {
        return {};
    }
    return {
        impl_->left,
        impl_->top,
        impl_->width,
        impl_->height,
        impl_->rotation,
    };
}

GpuBackdropFrame DesktopDuplicationSession::acquire(std::uint32_t timeout_ms) noexcept {
    GpuBackdropFrame frame{};
    if (impl_ == nullptr || impl_->duplication == nullptr) {
        return frame;
    }
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const HRESULT result = impl_->duplication->AcquireNextFrame(
        timeout_ms,
        &info,
        &resource);
    frame.native_result = static_cast<std::int32_t>(result);
    if (result == DXGI_ERROR_WAIT_TIMEOUT) {
        frame.status = renderer::BackdropStatus::unavailable;
        frame.result = DesktopDuplicationResult::wait_timeout;
        return frame;
    }
    if (result == DXGI_ERROR_ACCESS_LOST) {
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::access_lost;
        return frame;
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED) {
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::device_removed;
        return frame;
    }
    if (result == DXGI_ERROR_DEVICE_RESET) {
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::device_reset;
        return frame;
    }
    if (!succeeded(result)) {
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::failure;
        return frame;
    }
    if (resource == nullptr) {
        // AcquireNextFrame owns the frame after S_OK, even when the resource
        // pointer is unexpectedly null. Release it before returning failure.
        impl_->duplication->ReleaseFrame();
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::failure;
        return frame;
    }
    ++impl_->acquisition_sequence;
    frame.acquisition_sequence = impl_->acquisition_sequence;
    frame.last_present_time_qpc = info.LastPresentTime.QuadPart;
    frame.last_mouse_update_time_qpc = info.LastMouseUpdateTime.QuadPart;
    frame.accumulated_frames = info.AccumulatedFrames;
    frame.metadata_bytes = info.TotalMetadataBufferSize;
    frame.freshness = classify_desktop_frame_freshness(
        frame.last_present_time_qpc,
        frame.accumulated_frames,
        frame.metadata_bytes);
    if (info.ProtectedContentMaskedOut != FALSE) {
        impl_->duplication->ReleaseFrame();
        frame.status = renderer::BackdropStatus::protected_content;
        frame.result = DesktopDuplicationResult::protected_content;
        return frame;
    }
    if (frame.freshness == DesktopFrameFreshness::pointer_only) {
        impl_->duplication->ReleaseFrame();
        frame.status = renderer::BackdropStatus::unavailable;
        frame.result = DesktopDuplicationResult::pointer_only;
        return frame;
    }
    if (frame.freshness != DesktopFrameFreshness::content) {
        impl_->duplication->ReleaseFrame();
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::failure;
        return frame;
    }
    impl_->acquired.Reset();
    if (!succeeded(resource.As(&impl_->acquired))) {
        impl_->duplication->ReleaseFrame();
        frame.status = renderer::BackdropStatus::invalid;
        frame.result = DesktopDuplicationResult::failure;
        return frame;
    }
    impl_->frame_acquired = true;
    ++impl_->content_sequence;
    frame.texture = impl_->acquired.Get();
    frame.sequence = impl_->content_sequence;
    frame.content_sequence = impl_->content_sequence;
    frame.width = impl_->width;
    frame.height = impl_->height;
    frame.status = renderer::BackdropStatus::valid;
    frame.result = DesktopDuplicationResult::valid;
    return frame;
}

void DesktopDuplicationSession::release() noexcept {
    if (impl_ != nullptr && impl_->frame_acquired && impl_->duplication != nullptr) {
        impl_->duplication->ReleaseFrame();
        impl_->frame_acquired = false;
        impl_->acquired.Reset();
    }
}

void DesktopDuplicationSession::shutdown() noexcept {
    release();
    impl_.reset();
}

struct DirectCompositionPresenter::Impl final {
    ComPtr<IDXGISwapChain1> swap_chain{};
    ComPtr<ID3D11RenderTargetView> render_target{};
    ComPtr<ID3D11DeviceContext> context{};
    ComPtr<IDCompositionDevice> composition_device{};
    ComPtr<IDCompositionTarget> target{};
    ComPtr<IDCompositionVisual> visual{};
    HWND window{};
    std::uint32_t width{};
    std::uint32_t height{};
    PresenterResizeStage resize_stage{PresenterResizeStage::failed};
};

DirectCompositionPresenter::DirectCompositionPresenter() noexcept = default;
DirectCompositionPresenter::~DirectCompositionPresenter() { shutdown(); }

bool DirectCompositionPresenter::initialize(
    D3D11Device& device,
    void* native_window,
    std::uint32_t width,
    std::uint32_t height) noexcept {
    try {
    auto replacement = std::make_unique<Impl>();
    replacement->window = static_cast<HWND>(native_window);
    replacement->width = width;
    replacement->height = height;
    if (!device.ready() || replacement->window == nullptr || width == 0U || height == 0U) {
        return false;
    }
    replacement->context = device.context();
    ComPtr<IDXGIDevice> dxgi_device;
    if (!succeeded(device.device()->QueryInterface(IID_PPV_ARGS(&dxgi_device)))) {
        return false;
    }
    if (!succeeded(DCompositionCreateDevice(
            dxgi_device.Get(),
            IID_PPV_ARGS(&replacement->composition_device)))) {
        return false;
    }
    if (!succeeded(replacement->composition_device->CreateTargetForHwnd(
            replacement->window,
            TRUE,
            &replacement->target)) ||
        !succeeded(replacement->composition_device->CreateVisual(&replacement->visual))) {
        return false;
    }
    ComPtr<IDXGIAdapter> adapter;
    if (!succeeded(dxgi_device->GetAdapter(adapter.GetAddressOf()))) {
        return false;
    }
    ComPtr<IDXGIFactory2> factory;
    if (!succeeded(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        return false;
    }
    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = width;
    description.Height = height;
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT;
    description.BufferCount = 2U;
    description.SampleDesc.Count = 1U;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    description.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (!succeeded(factory->CreateSwapChainForComposition(
            device.device(),
            &description,
            nullptr,
            &replacement->swap_chain))) {
        return false;
    }
    if (!create_swap_chain_render_target(
            replacement->swap_chain.Get(), replacement->render_target)) {
        return false;
    }
    if (!succeeded(replacement->visual->SetContent(replacement->swap_chain.Get())) ||
        !succeeded(replacement->target->SetRoot(replacement->visual.Get())) ||
        !succeeded(replacement->composition_device->Commit())) {
        return false;
    }
    replacement->resize_stage = PresenterResizeStage::ready;
    shutdown();
    impl_ = std::move(replacement);
    return true;
    } catch (...) {
        return false;
    }
}

PresentResult DirectCompositionPresenter::present() noexcept {
    if (impl_ == nullptr || impl_->swap_chain == nullptr || impl_->render_target == nullptr ||
        impl_->resize_stage != PresenterResizeStage::ready) {
        return classify_present_result(static_cast<std::int32_t>(E_POINTER));
    }
    return classify_present_result(
        static_cast<std::int32_t>(impl_->swap_chain->Present(1U, 0U)));
}

bool DirectCompositionPresenter::resize(
    std::uint32_t width,
    std::uint32_t height) noexcept {
    if (impl_ == nullptr || impl_->swap_chain == nullptr || impl_->context == nullptr ||
        impl_->resize_stage != PresenterResizeStage::ready || width == 0U || height == 0U) {
        return false;
    }

    // This presenter owns a project-private immediate context. ClearState is
    // intentional: it also releases SRV/UAV bindings that could retain the
    // composition back buffer. A borrowed host context requires a separate
    // save/restore integration and must not use this resize path.
    impl_->context->ClearState();
    impl_->resize_stage = PresenterResizeStage::output_unbound;
    impl_->context->Flush();
    impl_->resize_stage = PresenterResizeStage::context_flushed;
    impl_->render_target.Reset();
    impl_->resize_stage = PresenterResizeStage::render_target_released;
    const HRESULT result = impl_->swap_chain->ResizeBuffers(
        0U,
        width,
        height,
        DXGI_FORMAT_UNKNOWN,
        0U);
    if (succeeded(result)) {
        impl_->resize_stage = PresenterResizeStage::buffers_resized;
    }
    if (succeeded(result) &&
        create_swap_chain_render_target(impl_->swap_chain.Get(), impl_->render_target)) {
        impl_->resize_stage = PresenterResizeStage::render_target_recreated;
        impl_->width = width;
        impl_->height = height;
        impl_->resize_stage = PresenterResizeStage::ready;
        return true;
    }
    // If ResizeBuffers failed, the old buffers remain valid. Reacquire their
    // RTV so the caller may fail closed without leaving the presenter unusable.
    if (FAILED(result)) {
        if (create_swap_chain_render_target(impl_->swap_chain.Get(), impl_->render_target)) {
            impl_->resize_stage = PresenterResizeStage::render_target_recreated;
            impl_->resize_stage = PresenterResizeStage::ready;
        } else {
            impl_->resize_stage = PresenterResizeStage::failed;
            impl_->width = 0U;
            impl_->height = 0U;
        }
    } else {
        // ResizeBuffers already committed the new buffers. RTV recreation has
        // no transactional rollback path: leave no target and mark the
        // presenter unusable until a full initialize succeeds.
        impl_->resize_stage = PresenterResizeStage::failed;
        impl_->width = 0U;
        impl_->height = 0U;
    }
    return false;
}

PresenterResizeStage DirectCompositionPresenter::resize_stage() const noexcept {
    return impl_ == nullptr ? PresenterResizeStage::failed : impl_->resize_stage;
}

ID3D11RenderTargetView* DirectCompositionPresenter::render_target() const noexcept {
    return impl_ == nullptr ? nullptr : impl_->render_target.Get();
}

void DirectCompositionPresenter::shutdown() noexcept {
    if (impl_ != nullptr && impl_->context != nullptr) {
        impl_->context->ClearState();
        impl_->context->Flush();
        impl_->render_target.Reset();
    }
    if (impl_ != nullptr && impl_->composition_device != nullptr) {
        impl_->composition_device->Commit();
    }
    impl_.reset();
}

struct GpuTimestampQueries::Impl final {
    struct Slot final {
        ComPtr<ID3D11Query> disjoint{};
        ComPtr<ID3D11Query> begin{};
        ComPtr<ID3D11Query> end{};
        std::uint64_t frame_id{};
    };

    ComPtr<ID3D11Device> device{};
    std::array<Slot, gpu_timestamp_query_ring_capacity> slots{};
    GpuTimestampRingState state{};
    std::size_t recording_slot{gpu_timestamp_query_no_slot};
    std::int32_t last_native_result{};
    bool initialized{};
};

GpuTimestampQueries::GpuTimestampQueries() noexcept = default;
GpuTimestampQueries::~GpuTimestampQueries() { shutdown(); }

bool GpuTimestampQueries::initialize(D3D11Device& device) noexcept {
    const bool preserve_ready_instance = ready();
    const auto record_initialization_failure = [&](HRESULT result) noexcept {
        if (!preserve_ready_instance) {
            initialization_failed_ = true;
            initialization_native_result_ = static_cast<std::int32_t>(result);
        }
        return false;
    };
    try {
    auto replacement = std::make_unique<Impl>();
    if (!device.ready()) {
        return record_initialization_failure(E_INVALIDARG);
    }
    replacement->device = device.device();
    D3D11_QUERY_DESC disjoint_description{};
    disjoint_description.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    D3D11_QUERY_DESC timestamp_description{};
    timestamp_description.Query = D3D11_QUERY_TIMESTAMP;
    for (auto& slot : replacement->slots) {
        HRESULT result = device.device()->CreateQuery(
            &disjoint_description,
            &slot.disjoint);
        if (SUCCEEDED(result)) {
            result = device.device()->CreateQuery(&timestamp_description, &slot.begin);
        }
        if (SUCCEEDED(result)) {
            result = device.device()->CreateQuery(&timestamp_description, &slot.end);
        }
        if (FAILED(result)) {
            return record_initialization_failure(result);
        }
    }
    replacement->initialized = true;
    impl_ = std::move(replacement);
    initialization_failed_ = false;
    initialization_native_result_ = 0;
    return true;
    } catch (...) {
        return record_initialization_failure(E_OUTOFMEMORY);
    }
}

GpuTimestampBeginResult GpuTimestampQueries::begin(
    ID3D11DeviceContext* context,
    std::uint64_t frame_id) noexcept {
    if (impl_ == nullptr || !impl_->initialized || !impl_->state.operational) {
        return GpuTimestampBeginResult::failed;
    }
    const auto fail_closed = [&](HRESULT result) noexcept {
        impl_->last_native_result = static_cast<std::int32_t>(result);
        gpu_timestamp_fail_pending(impl_->state);
        impl_->recording_slot = gpu_timestamp_query_no_slot;
        return GpuTimestampBeginResult::failed;
    };
    if (context == nullptr || !ready()) {
        return fail_closed(E_POINTER);
    }
    if (impl_->recording_slot != gpu_timestamp_query_no_slot) {
        return fail_closed(E_UNEXPECTED);
    }
    ComPtr<ID3D11Device> context_device;
    context->GetDevice(&context_device);
    if (context_device.Get() != impl_->device.Get()) {
        return fail_closed(E_INVALIDARG);
    }
    const HRESULT device_result = impl_->device->GetDeviceRemovedReason();
    if (FAILED(device_result)) {
        return fail_closed(device_result);
    }
    const std::size_t slot_index = gpu_timestamp_reserve_slot(impl_->state);
    if (slot_index == gpu_timestamp_query_no_slot) {
        return impl_->state.operational
            ? GpuTimestampBeginResult::dropped
            : GpuTimestampBeginResult::failed;
    }
    auto& slot = impl_->slots[slot_index];
    slot.frame_id = frame_id;
    context->Begin(slot.disjoint.Get());
    context->End(slot.begin.Get());
    impl_->recording_slot = slot_index;
    return GpuTimestampBeginResult::recording;
}

bool GpuTimestampQueries::end(ID3D11DeviceContext* context) noexcept {
    if (impl_ == nullptr || !impl_->initialized || !impl_->state.operational) {
        return false;
    }
    const auto fail_closed = [&](HRESULT result) noexcept {
        impl_->last_native_result = static_cast<std::int32_t>(result);
        gpu_timestamp_fail_pending(impl_->state);
        impl_->recording_slot = gpu_timestamp_query_no_slot;
        return false;
    };
    if (context == nullptr || !ready()) {
        return fail_closed(E_POINTER);
    }
    if (impl_->recording_slot == gpu_timestamp_query_no_slot) {
        return fail_closed(E_UNEXPECTED);
    }
    ComPtr<ID3D11Device> context_device;
    context->GetDevice(&context_device);
    if (context_device.Get() != impl_->device.Get()) {
        return fail_closed(E_INVALIDARG);
    }
    const std::size_t slot_index = impl_->recording_slot;
    auto& slot = impl_->slots[slot_index];
    context->End(slot.end.Get());
    context->End(slot.disjoint.Get());
    impl_->recording_slot = gpu_timestamp_query_no_slot;
    if (!gpu_timestamp_submit_slot(impl_->state, slot_index)) {
        return fail_closed(E_UNEXPECTED);
    }
    const HRESULT device_result = impl_->device->GetDeviceRemovedReason();
    return FAILED(device_result) ? fail_closed(device_result) : true;
}

GpuTimestampPollResult GpuTimestampQueries::poll(ID3D11DeviceContext* context) noexcept {
    GpuTimestampPollResult result{};
    if (impl_ == nullptr || !impl_->initialized || !impl_->state.operational) {
        result.fatal_error = failed();
        result.native_result = last_native_result();
        return result;
    }
    const auto fail_closed = [&](HRESULT native_result) noexcept {
        impl_->last_native_result = static_cast<std::int32_t>(native_result);
        gpu_timestamp_fail_pending(impl_->state);
        impl_->recording_slot = gpu_timestamp_query_no_slot;
        result.fatal_error = true;
        result.native_result = impl_->last_native_result;
    };
    if (context == nullptr || !ready()) {
        fail_closed(E_POINTER);
        return result;
    }
    ComPtr<ID3D11Device> context_device;
    context->GetDevice(&context_device);
    if (context_device.Get() != impl_->device.Get()) {
        fail_closed(E_INVALIDARG);
        return result;
    }
    const HRESULT device_result = impl_->device->GetDeviceRemovedReason();
    if (FAILED(device_result)) {
        fail_closed(device_result);
        return result;
    }

    for (std::size_t slot_index = 0U; slot_index < impl_->slots.size(); ++slot_index) {
        if (impl_->state.slots[slot_index] != GpuTimestampSlotPhase::pending) {
            continue;
        }
        auto& slot = impl_->slots[slot_index];
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
        UINT64 begin_timestamp{};
        UINT64 end_timestamp{};
        const HRESULT disjoint_result = context->GetData(
            slot.disjoint.Get(),
            &disjoint,
            sizeof(disjoint),
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        const HRESULT begin_result = context->GetData(
            slot.begin.Get(),
            &begin_timestamp,
            sizeof(begin_timestamp),
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        const HRESULT end_result = context->GetData(
            slot.end.Get(),
            &end_timestamp,
            sizeof(end_timestamp),
            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (FAILED(disjoint_result) || FAILED(begin_result) || FAILED(end_result)) {
            const HRESULT native_result = FAILED(disjoint_result)
                ? disjoint_result
                : (FAILED(begin_result) ? begin_result : end_result);
            fail_closed(native_result);
            return result;
        }
        if (disjoint_result == S_FALSE || begin_result == S_FALSE || end_result == S_FALSE) {
            (void)gpu_timestamp_resolve_slot(
                impl_->state,
                slot_index,
                GpuTimestampResolution::not_ready);
            continue;
        }
        if (disjoint_result != S_OK || begin_result != S_OK || end_result != S_OK) {
            fail_closed(E_FAIL);
            return result;
        }
        if (disjoint.Disjoint != FALSE) {
            (void)gpu_timestamp_resolve_slot(
                impl_->state,
                slot_index,
                GpuTimestampResolution::disjoint);
            continue;
        }
        if (disjoint.Frequency == 0U || end_timestamp < begin_timestamp) {
            (void)gpu_timestamp_resolve_slot(
                impl_->state,
                slot_index,
                GpuTimestampResolution::failed);
            continue;
        }
        result.valid_samples[result.valid_sample_count++] = {
            slot.frame_id,
            static_cast<double>(end_timestamp - begin_timestamp) * 1000.0 /
                static_cast<double>(disjoint.Frequency),
        };
        (void)gpu_timestamp_resolve_slot(
            impl_->state,
            slot_index,
            GpuTimestampResolution::valid);
    }
    result.native_result = impl_->last_native_result;
    return result;
}

GpuTimestampStatistics GpuTimestampQueries::statistics() const noexcept {
    return impl_ == nullptr ? GpuTimestampStatistics{} : impl_->state.statistics;
}

bool GpuTimestampQueries::ready() const noexcept {
    if (impl_ == nullptr || !impl_->initialized || impl_->device == nullptr ||
        !impl_->state.operational) {
        return false;
    }
    for (const auto& slot : impl_->slots) {
        if (slot.disjoint == nullptr || slot.begin == nullptr || slot.end == nullptr) {
            return false;
        }
    }
    return true;
}

bool GpuTimestampQueries::failed() const noexcept {
    return initialization_failed_ || (impl_ != nullptr && !impl_->state.operational);
}

std::int32_t GpuTimestampQueries::last_native_result() const noexcept {
    return impl_ == nullptr ? initialization_native_result_ : impl_->last_native_result;
}

void GpuTimestampQueries::shutdown() noexcept {
    impl_.reset();
    initialization_failed_ = false;
    initialization_native_result_ = 0;
}

}  // namespace liquid_glass::platform::windows
