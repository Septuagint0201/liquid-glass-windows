// Test-only fixed input. No capture item, pool, session or native capture counter writes.
#pragma once
#include "live_glass_pipeline.hpp"
#include <vector>
#if defined(_DEBUG) || defined(LG_RUNTIME_PROFILE) || defined(LG_RUNTIME_OWNED_TEST) || defined(LG_RUNTIME_DUAL_DISPLAY) || defined(LG_RUNTIME_AUTO_HIDE) || defined(LG_RUNTIME_HIGH_REFRESH) || defined(LG_RUNTIME_PENDING_FRAME) || defined(LG_RUNTIME_LATEST_CAPTURE) || defined(LG_RUNTIME_CREDIT_NATIVE) || defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_ITEM_CACHE_TEST)
#error Static source ablation must be release native alone.
#endif
namespace lg_live {
class StaticSource {
    w::D3D11Device& device_;
    com_ptr<ID3D11Texture2D> crop_;
    HMONITOR monitor_{}; RECT monitor_rect_{}; UINT x_{},y_{},width_{},height_{};
public:
    unsigned accepted{};
    StaticSource(w::D3D11Device& device, RECT roi):device_(device) {
        using winrt::check_hresult;
        monitor_=MonitorFromRect(&roi,MONITOR_DEFAULTTONULL); MONITORINFO info{}; info.cbSize=sizeof(info);
        demand(monitor_ && GetMonitorInfoW(monitor_,&info) && roi.left>=info.rcMonitor.left && roi.top>=info.rcMonitor.top
            && roi.right<=info.rcMonitor.right && roi.bottom<=info.rcMonitor.bottom && roi.right>roi.left && roi.bottom>roi.top,L"capture ROI");
        monitor_rect_=info.rcMonitor; x_=roi.left-info.rcMonitor.left; y_=roi.top-info.rcMonitor.top;
        width_=roi.right-roi.left; height_=roi.bottom-roi.top;
        com_ptr<IDXGIDevice> dxgi; check_hresult(device.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put())); bool sdr{};
        for (UINT i=0;;++i) {
            com_ptr<IDXGIOutput> output; auto hr=adapter->EnumOutputs(i,output.put()); if (hr==DXGI_ERROR_NOT_FOUND) break; check_hresult(hr);
            auto modern=output.as<IDXGIOutput6>(); DXGI_OUTPUT_DESC1 desc{}; check_hresult(modern->GetDesc1(&desc));
            if (desc.Monitor==monitor_) sdr=desc.AttachedToDesktop && desc.Rotation==DXGI_MODE_ROTATION_IDENTITY
                && desc.ColorSpace==DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        }
        demand(sdr,L"only same-adapter unrotated SDR monitor is validated");
        com_ptr<ID3D10Multithread> threading; check_hresult(device.context()->QueryInterface(__uuidof(ID3D10Multithread),threading.put_void()));
        threading->SetMultithreadProtected(TRUE);

        demand(width_>=2 && height_>=2 && width_<=8192 && height_<=2048,L"bounded static input");
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=width_;desc.Height=height_;desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
        const std::vector<uint32_t> pixels(size_t(width_)*height_,0xff808080u);
        D3D11_SUBRESOURCE_DATA initial{pixels.data(),width_*4,0};
        check_hresult(device.device()->CreateTexture2D(&desc,&initial,crop_.put()));
    }
    void reset_epoch() noexcept {}
    ID3D11Texture2D* texture() const {return crop_.get();}
    // Synthetic frames are always current; the credit pacer's age bound never trips.
    long long timestamp() const {return clock_ticks();}
    bool poll() {
        winrt::check_hresult(device_.device()->GetDeviceRemovedReason());
        MONITORINFO info{};info.cbSize=sizeof(info);
        demand(GetMonitorInfoW(monitor_,&info) && EqualRect(&monitor_rect_,&info.rcMonitor),L"static monitor geometry changed");
        if(!crop_)return false;
        ++accepted;return true; // Synthetic availability; existing FramePacer limits presents.
    }
    void stop() noexcept {crop_=nullptr;}
    bool frozen() const {return false;} // Never captures, so never needs a still backdrop.
};
}
