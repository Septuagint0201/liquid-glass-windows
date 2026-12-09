#include "liquid_glass/platform/windows/d3d11_backend.hpp"

#if defined(LIQUID_GLASS_HAS_EMBEDDED_SHADERS)
#include "liquid_glass/platform/windows/d3d11_graph.hpp"
#include "liquid_glass/platform/windows/embedded_shaders.hpp"
#endif

#include <windows.h>

#include <cstdlib>
#include <iostream>

namespace {

LRESULT CALLBACK probe_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

int main() {
    using liquid_glass::platform::windows::D3D11Device;
    using liquid_glass::platform::windows::DesktopDuplicationSession;
    using liquid_glass::platform::windows::DirectCompositionPresenter;
    using liquid_glass::platform::windows::GpuTimestampQueries;

    D3D11Device device;
    if (!device.initialize(false)) {
        std::cerr << "BLOCKED: D3D11 hardware device unavailable\n";
        return EXIT_SUCCESS;
    }
    GpuTimestampQueries timing;
    const bool timing_ready = timing.initialize(device);
    std::cout << "PASS: D3D11 device feature_level=0x" << std::hex
              << device.capabilities().feature_level << std::dec
              << " fp16=" << (device.capabilities().fp16_render_target ? "yes" : "no")
              << " gpu_timing=" << (timing_ready ? "ready" : "unavailable") << '\n';

    DesktopDuplicationSession duplication;
    if (!duplication.initialize(device, 0U)) {
        std::cout << "BLOCKED: Desktop Duplication output 0 unavailable\n";
    } else {
        const auto frame = duplication.acquire(100U);
        std::cout << (frame.status == liquid_glass::renderer::BackdropStatus::valid
                ? "PASS: Desktop Duplication acquired a live frame"
                : "BLOCKED: Desktop Duplication did not provide a live frame")
                  << '\n';
        duplication.release();
    }

    const wchar_t class_name[] = L"LiquidGlassM1ProbeWindow";
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = probe_window_proc;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.lpszClassName = class_name;
    RegisterClassW(&window_class);
    HWND window = CreateWindowExW(
        0U,
        class_name,
        L"Liquid Glass M1 Probe",
        WS_OVERLAPPEDWINDOW,
        0,
        0,
        320,
        200,
        nullptr,
        nullptr,
        window_class.hInstance,
        nullptr);
    DirectCompositionPresenter presenter;
    const bool presenter_ready = presenter.initialize(device, window, 320U, 200U);
    std::cout << (presenter_ready
        ? "PASS: DirectComposition presenter initialized"
        : "BLOCKED: DirectComposition presenter unavailable") << '\n';

#if defined(LIQUID_GLASS_HAS_EMBEDDED_SHADERS)
    const auto shaders = liquid_glass::platform::windows::embedded_shaders();
    liquid_glass::platform::windows::D3D11DualKawaseGraph blur_graph;
    const bool blur_ready = blur_graph.initialize(
        device,
        liquid_glass::platform::windows::D3D11GraphDescription{320U, 200U, 4U},
        shaders.blur);
    liquid_glass::platform::windows::D3D11CompositePass composite;
    const bool composite_ready = composite.initialize(device, shaders.composite);
    std::cout << ((blur_ready && composite_ready)
        ? "PASS: embedded SM5 shader graph initialized"
        : "FAIL: embedded SM5 shader graph initialization") << '\n';
#else
    std::cout << "NOT RUN: embedded SM5 shader graph (configure with "
        "LIQUID_GLASS_VALIDATE_SHADERS=ON)\n";
#endif

    presenter.shutdown();
    if (window != nullptr) {
        DestroyWindow(window);
    }
    UnregisterClassW(class_name, window_class.hInstance);
    return EXIT_SUCCESS;
}
