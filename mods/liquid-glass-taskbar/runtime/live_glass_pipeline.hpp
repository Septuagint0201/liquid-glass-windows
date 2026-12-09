// Shared local runtime WGC -> owned GPU crop -> existing HLSL pipeline.
// No host discovery, CPU image upload, readback, or wait for capture in this path.
#pragma once
#include <d3d11.h>
#include <d3d10.h>
#include <dxgi1_6.h>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>
#include <atomic>
#include <thread>
#include <vector>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include "liquid_glass/platform/windows/d3d11_backend.hpp"
#include "liquid_glass/platform/windows/d3d11_graph.hpp"
#include "liquid_glass/platform/windows/embedded_shaders.hpp"
#include "schedule_diagnostics.hpp"
#include "capture_session_owner.hpp"
#include "capture_guard.hpp"
namespace lg_live {
// Windows' capture session and frame pool are closed with a time limit (capture_guard.hpp, 2026-12-03).
template<> struct CaptureCloser<winrt::Windows::Graphics::Capture::GraphicsCaptureSession> {
    static void close(winrt::Windows::Graphics::Capture::GraphicsCaptureSession& value) { lg_capture::close(value); } };
template<> struct CaptureCloser<winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool> {
    static void close(winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool& value) { lg_capture::close(value); } };
// Captures waiting for frames (2026-12-06). A still screen sends a capture frame only when the desktop is composed.
// The quiet taskbar no longer draws while nothing changes (content_check.hpp), so a capture starting on a still screen
// waited for the taskbar's heartbeat kicks: on the 24H2 VM the taskbar menu's glass came 1177 ms after the menu loaded
// (80-133 ms before). A source starting, or a surface waiting for a clean frame, says so here; while one does, the
// taskbar kicks the desktop's composition on every tick (taskbar_surface.hpp). Any thread of the process.
inline std::atomic<ULONGLONG> frames_wanted_at{};
inline void want_frames() noexcept { frames_wanted_at.store(GetTickCount64(),std::memory_order_relaxed); }
inline bool frames_wanted() noexcept { return GetTickCount64()-frames_wanted_at.load(std::memory_order_relaxed)<100; }
}
#if defined(LG_RUNTIME_ITEM_CACHE_TEST) && (!defined(LG_RUNTIME_OWNED_TEST) || defined(LG_CAPTURE_ITEM_CONTROL_TEST) || defined(LG_CAPTURE_CONSTRUCTION_FAULT_TEST))
#error Runtime item cache is an isolated owned-only candidate.
#endif
#include "capture_item_cache.hpp"
#if defined(LG_CAPTURE_ITEM_CONTROL_TEST) && !defined(LG_RUNTIME_OWNED_TEST)
#error Capture item injection is restricted to the dedicated owned diagnostic build.
#endif
#ifdef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
#include "capture_construction_fault.hpp"
#endif

struct LiveDxgiAccess : IUnknown { virtual HRESULT __stdcall GetInterface(REFIID,void**) = 0; };
__CRT_UUID_DECL(LiveDxgiAccess,0xa9b3d012,0x3df2,0x4ee3,0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1)
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*,::IInspectable**);
namespace lg_live {
namespace w=liquid_glass::platform::windows;
// Capture border (2026-11-17). Windows draws a yellow frame around a monitor that
// is being captured unless the capturing program asks for none and is allowed to. The request is
// asynchronous, so it runs once on a worker thread (never on a UI thread); until it answers, and
// when it is refused (Settings, Privacy & security, Screenshot borders), the frame stays.
// 0 not asked, 1 asking, 2 allowed, 3 refused or unsupported.
// Asked when a process starts (2026-11-24): asked at the first capture instead, every glass
// process's first opening flashed the yellow capture border until the answer came. This affected Start,
// Search, Quick Settings and Notification Center, each with its own shell_glass_host.exe instance.
// A capture made while the answer is still out waits for
// it (MonitorSource: at most border_wait_ms) before it starts.
inline std::atomic<int> borderless_state{0};
inline std::atomic<ULONGLONG> borderless_asked{0},borderless_answered{0};
inline constexpr ULONGLONG border_wait_ms=500;
inline void request_borderless() {
    int expected=0; if(!borderless_state.compare_exchange_strong(expected,1)) return;
    borderless_asked=GetTickCount64();
    try {
        std::thread([]{
            int result=3;
            try {
                winrt::init_apartment(winrt::apartment_type::multi_threaded);
                if(winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession",L"IsBorderRequired")) {
                    const auto access=winrt::Windows::Graphics::Capture::GraphicsCaptureAccess::RequestAccessAsync(
                        winrt::Windows::Graphics::Capture::GraphicsCaptureAccessKind::Borderless).get();
                    if(access==winrt::Windows::Security::Authorization::AppCapabilityAccess::AppCapabilityAccessStatus::Allowed) result=2;
                }
            } catch(...) {}
            try { winrt::uninit_apartment(); } catch(...) {}
            borderless_answered=GetTickCount64(); borderless_state=result;
            wchar_t row[120]{}; swprintf_s(row,L"LiquidGlass capture border: %s, answered %llu ms after it was asked\n",
                result==2 ? L"allowed off" : L"stays (refused or unsupported)",borderless_answered.load()-borderless_asked.load());
            OutputDebugStringW(row);
        }).detach();
    } catch(...) { borderless_answered=GetTickCount64(); borderless_state=3; }
}
// For a log line once the answer is in: "allowed off, answered N ms after it was asked".
inline bool border_answer(wchar_t* row,size_t count) {
    const int state=borderless_state.load(); if(state<2) return false;
    swprintf_s(row,count,L"capture border: %s, answered %llu ms after it was asked",state==2 ? L"allowed off" : L"stays (refused or unsupported)",
        borderless_answered.load()-borderless_asked.load());
    return true;
}
// True once nothing more is to be done for this session (border off, or it cannot be).
inline bool hide_border(winrt::Windows::Graphics::Capture::GraphicsCaptureSession const& session) {
    request_borderless();
    const int state=borderless_state.load();
    if(state==1) return false;
    // With the capture service's time limit (capture_guard.hpp); a service that does not answer is passed on.
    if(state==2) { try { lg_capture::border_off(session); } catch(winrt::hresult_error const& e) { if(e.code()==lg_capture::k_hung) throw; } catch(...) {} }
    return true;
}
// Whether a monitor is driven by a virtual display adapter: one whose device is not on PCI, such
// as a VDD (Root\MttVDD) or a remote-desktop display (Root\GameViewerIddDriver). Such a display is
// watched through screen capture, which leaves out a window excluded from capture: on 2026-11-20
// a remote session on the VDD showed no taskbar with the live backdrop. False when the
// adapter cannot be found (the live backdrop, as before).
inline bool virtual_display(HMONITOR monitor) {
    MONITORINFOEXW info{}; info.cbSize=sizeof(info);
    if(!monitor || !GetMonitorInfoW(monitor,&info)) return false;
    DISPLAY_DEVICEW adapter{}; adapter.cb=sizeof(adapter);
    for(DWORD i=0;i<64 && EnumDisplayDevicesW(nullptr,i,&adapter,0);++i,adapter=DISPLAY_DEVICEW{},adapter.cb=sizeof(adapter))
        if(!_wcsicmp(adapter.DeviceName,info.szDevice)) return adapter.DeviceID[0] && _wcsnicmp(adapter.DeviceID,L"PCI\\",4)!=0;
    return false;
}
// The monitor's colour as Windows composes it (M6 S7, 2026-12-02): HDR on or off, wide colour forced, bits per
// channel; 0 when it cannot be read. When HDR was turned on and then off on the laptop's panel, Windows drew
// its yellow capture frame again round the taskbar's running capture each time, although that capture had asked for
// none and was allowed. A capture made after the change had no frame, so a running one is made again (poll()).
inline unsigned colour_key(HMONITOR monitor) noexcept {
    try {
        MONITORINFOEXW info{}; info.cbSize=sizeof(info);
        if(!monitor || !GetMonitorInfoW(monitor,&info)) return 0;
        UINT32 paths=0,modes=0;
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths,&modes)!=ERROR_SUCCESS || !paths) return 0;
        std::vector<DISPLAYCONFIG_PATH_INFO> path(paths); std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
        if(QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths,path.data(),&modes,mode.data(),nullptr)!=ERROR_SUCCESS) return 0;
        for(UINT32 i=0;i<paths;++i) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(source),path[i].sourceInfo.adapterId,path[i].sourceInfo.id};
            if(DisplayConfigGetDeviceInfo(&source.header)!=ERROR_SUCCESS || _wcsicmp(source.viewGdiDeviceName,info.szDevice)) continue;
            DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO colour{};
            colour.header={DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO,sizeof(colour),path[i].targetInfo.adapterId,path[i].targetInfo.id};
            if(DisplayConfigGetDeviceInfo(&colour.header)!=ERROR_SUCCESS) return 0;
            return 1u | (colour.advancedColorEnabled ? 2u : 0u) | (colour.wideColorEnforced ? 4u : 0u) | (unsigned(colour.bitsPerColorChannel)<<8);
        }
    } catch(...) {}
    return 0;
}
// Only the taskbar draws glass on a monitor in HDR (2026-12-02). This surface
// keeps its native look, and that is not a fault: a family stops trying after a few faults, so File Explorer, the
// tray flyout and Start would have stayed native after HDR went off.
inline constexpr HRESULT hdr_monitor=MAKE_HRESULT(SEVERITY_ERROR,FACILITY_ITF,0x4C48);
// Inside a catch handler only: whether the exception in flight is a refusal that is not a fault: a monitor in HDR, or
// Windows' capture service not answering (capture_guard.hpp, 2026-12-03). The surface keeps its native look and tries
// again later.
inline bool hdr_refusal() noexcept {
    try { throw; } catch(winrt::hresult_error const& e) { const auto c=int32_t(e.code()); return c==int32_t(hdr_monitor) || c==int32_t(lg_capture::k_hung); } catch(...) {}
    return false;
}
// Inside a catch handler only: "where: native, <why> (not a fault)" for that refusal.
inline void quiet_text(wchar_t* row,size_t count,wchar_t const* where) noexcept {
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,count,L"%s: native, %s (not a fault)",where,e.message().c_str()); return; } catch(...) {}
    swprintf_s(row,count,L"%s: native (not a fault)",where);
}
inline bool in_hdr(HMONITOR monitor) noexcept { return (colour_key(monitor)&2u)!=0; }
inline constexpr ULONGLONG colour_check_ms=500;
// Captures made again after a colour change in this process, and the colour of the last one (for a log line).
inline std::atomic<unsigned> colour_restarts{0},colour_last{0};
// A log line when captures were made again since `seen`.
inline bool colour_restart_line(unsigned& seen,wchar_t* row,size_t count) {
    const unsigned now=colour_restarts.load(); if(now==seen) return false; seen=now;
    const unsigned key=colour_last.load();
    swprintf_s(row,count,L"capture made again after a colour change (HDR %s, wide colour %s, %u bits): %u in all",
        (key&2) ? L"on" : L"off",(key&4) ? L"forced" : L"not forced",key>>8,now);
    return true;
}
namespace c=liquid_glass::core;
namespace r=liquid_glass::renderer;
using winrt::com_ptr;
inline void demand(bool value,wchar_t const* reason) { if (!value) throw winrt::hresult_error(E_FAIL,reason); }
// A device kept across a display change (a wake from sleep, a driver reload, a virtual display):
// its adapter is a DXGI snapshot whose outputs no longer name the monitor, so every new capture
// source fails the same-adapter check (seen 2026-11-27 on the desktop's menu thread after a wake).
// Its factory is then no longer current, and the device is to be made again. in_use: a surface
// still draws with it, so only a removed device counts (a new one under that surface would mix two
// devices' resources).
inline bool device_stale(w::D3D11Device& device,bool in_use=false) noexcept {
    try {
        if (!device.ready() || FAILED(device.device()->GetDeviceRemovedReason())) return true;
        if (in_use) return false;
        com_ptr<IDXGIDevice> dxgi; winrt::check_hresult(device.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; winrt::check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory1> factory; winrt::check_hresult(adapter->GetParent(__uuidof(IDXGIFactory1),factory.put_void()));
        return !factory->IsCurrent();
    } catch (...) { return true; }
}
inline long long clock_ticks() {
    LARGE_INTEGER now{},frequency{};
    demand(QueryPerformanceCounter(&now) && QueryPerformanceFrequency(&frequency),L"capture QPC");
    return static_cast<long long>(static_cast<long double>(now.QuadPart)*10000000/frequency.QuadPart);
}
#if defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST)
struct OwnedCaptureItemProvider {
    using Function=winrt::Windows::Graphics::Capture::GraphicsCaptureItem (*)(void*,HMONITOR,IGraphicsCaptureItemInterop*);
    Function get{};
    void* context{};
};
#endif
struct NativeCaptureObserver : CaptureOwnerNullObserver {
 static void succeeded(CaptureOwnedResource kind) noexcept {
  if(kind==CaptureOwnedResource::session)lg_runtime::native_counts::add(lg_runtime::native_counts::sessions_closed);
 }
 static void failed(CaptureOwnedResource) noexcept {lg_runtime::native_counts::add(lg_runtime::native_counts::close_failures);}
};
class MonitorSource {
    using Pool=winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool;
    using CaptureSession=winrt::Windows::Graphics::Capture::GraphicsCaptureSession;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
    lg_runtime::item_cache_test::SourceLifetime source_lifetime_;
#endif
#ifdef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
    capture_fault::Retirement retirement_;
#endif
    w::D3D11Device& device_;
    // The taskbar's capture may start on a monitor in HDR (2026-12-02); every other surface keeps its native
    // look there.
    bool allow_hdr_{};
    // The monitor's colour when the capture was made (colour_key), and when it was last read.
    unsigned colour_{}; ULONGLONG colour_checked_{};
    com_ptr<ID3D11Texture2D> crop_;
    HMONITOR monitor_{}; RECT monitor_rect_{}; UINT x_{},y_{},width_{},height_{};
    long long minimum_{},last_{}; ULONGLONG last_arrival_{},last_poll_{};
    // What thaw() needs to start the capture again after a freeze (production sources).
    RECT roi_{}; bool dispatcher_pool_{}; lg_runtime::CaptureItemCache* cache_{}; unsigned cache_slot_{}; HWND host_{};
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice wrapped_{nullptr};
    bool frozen_{}; unsigned skip_{};
    // Constructed before the body and retired before crop/device references.
    // It closes partial pool/session state even when this constructor throws.
#if defined(LG_RUNTIME_ITEM_CACHE_TEST)
    CaptureSessionOwner<lg_runtime::item_cache_test::TrackedResource<Pool,lg_runtime::item_cache_test::Resource::pool>,
        lg_runtime::item_cache_test::TrackedResource<CaptureSession,lg_runtime::item_cache_test::Resource::session>> capture_;
#elif defined(LG_CAPTURE_CONSTRUCTION_FAULT_TEST)
    CaptureSessionOwner<Pool,CaptureSession,capture_fault::Observer> capture_;
#else
    CaptureSessionOwner<Pool,CaptureSession,NativeCaptureObserver> capture_;
#endif
public:
    bool native_counted_{};
    unsigned accepted{},stale{};
    // Number of new backdrop pictures. A frozen backdrop (remote review) adds to accepted on
    // every poll for the pacer, but its picture does not change.
    unsigned content{};
#if defined(LG_RUNTIME_ITEM_CACHE_TEST)
    MonitorSource(w::D3D11Device& device,RECT roi,lg_runtime::CaptureItemCache& item_cache,unsigned slot,bool dispatcher_pool=false,HWND host=nullptr)
        :source_lifetime_(slot),device_(device) {
#elif defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST)
    MonitorSource(w::D3D11Device& device,RECT roi,OwnedCaptureItemProvider const& item_provider,bool dispatcher_pool=false):device_(device) {
#else
    MonitorSource(w::D3D11Device& device,RECT roi,bool dispatcher_pool=false,lg_runtime::CaptureItemCache* production_cache=nullptr,unsigned cache_slot=0,HWND host=nullptr,bool allow_hdr=false)
        :device_(device),allow_hdr_(allow_hdr) {
#endif
        using namespace winrt; using namespace Windows;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
        capture_.pool.bind(slot); capture_.session.bind(slot);
#endif
        monitor_=MonitorFromRect(&roi,MONITOR_DEFAULTTONULL); MONITORINFO info{}; info.cbSize=sizeof(info);
        demand(monitor_ && GetMonitorInfoW(monitor_,&info) && roi.left>=info.rcMonitor.left && roi.top>=info.rcMonitor.top
            && roi.right<=info.rcMonitor.right && roi.bottom<=info.rcMonitor.bottom && roi.right>roi.left && roi.bottom>roi.top,L"capture ROI");
        monitor_rect_=info.rcMonitor; x_=roi.left-info.rcMonitor.left; y_=roi.top-info.rcMonitor.top;
        width_=roi.right-roi.left; height_=roi.bottom-roi.top;
        com_ptr<IDXGIDevice> dxgi; check_hresult(device.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put())); bool placed{},dxgi_hdr{},dxgi_sdr{};
        for (UINT i=0;;++i) {
            com_ptr<IDXGIOutput> output; auto hr=adapter->EnumOutputs(i,output.put()); if (hr==DXGI_ERROR_NOT_FOUND) break; check_hresult(hr);
            auto modern=output.as<IDXGIOutput6>(); DXGI_OUTPUT_DESC1 desc{}; check_hresult(modern->GetDesc1(&desc));
            if (desc.Monitor==monitor_) {
                placed=desc.AttachedToDesktop && desc.Rotation==DXGI_MODE_ROTATION_IDENTITY;
                dxgi_hdr=desc.ColorSpace==DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020; dxgi_sdr=desc.ColorSpace==DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
            }
        }
        // HDR as the monitor is now (the display configuration). DXGI's description is a snapshot taken when
        // the device was made: on 2026-12-02 a shell glass host made in HDR still read HDR there after HDR was
        // turned off, and Notification Center and Quick Settings were refused at their next opening. Only when
        // the display configuration cannot be read does DXGI's colour space decide.
        const unsigned colour=colour_key(monitor_);
        const bool hdr=colour ? (colour&2u)!=0 : dxgi_hdr;
        if(placed && hdr && !allow_hdr_) throw winrt::hresult_error(hdr_monitor,L"the monitor is in HDR: no glass there");
        const bool sdr=placed && (hdr ? allow_hdr_ : (colour || dxgi_sdr));
        demand(sdr,allow_hdr_ ? L"only a same-adapter unrotated monitor in SDR or HDR is validated" : L"only same-adapter unrotated SDR monitor is validated");
        com_ptr<ID3D10Multithread> threading; check_hresult(device.context()->QueryInterface(__uuidof(ID3D10Multithread),threading.put_void()));
        threading->SetMultithreadProtected(TRUE);
        auto factory=get_activation_factory<Graphics::Capture::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
        Graphics::Capture::GraphicsCaptureItem item{nullptr};
        // This reference is let go on the release thread, however the constructor ends (capture_guard.hpp).
        struct LetGo { Graphics::Capture::GraphicsCaptureItem& item; ~LetGo() { lg_capture::retire(item); } } let_go{item};
#if defined(LG_RUNTIME_ITEM_CACHE_TEST)
        item=item_cache.get(slot,monitor_,monitor_rect_,roi,factory.get(),device.device(),host);
#elif defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST)
        demand(item_provider.get && item_provider.context,L"owned capture item provider required");
        item=item_provider.get(item_provider.context,monitor_,factory.get());
        demand(bool(item),L"owned capture item provider returned null");
#else
        if(production_cache) item=production_cache->get(cache_slot,monitor_,monitor_rect_,roi,factory.get(),device.device(),host);
        else item=lg_capture::make_monitor_item(monitor_);   // with the service's time limit
#endif
        demand(item.Size().Width==monitor_rect_.right-monitor_rect_.left && item.Size().Height==monitor_rect_.bottom-monitor_rect_.top,L"capture physical size");
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=width_; desc.Height=height_; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE; // Read by the taskbar's content check (content_check.hpp).
        check_hresult(device.device()->CreateTexture2D(&desc,nullptr,crop_.put()));
        Graphics::DirectX::Direct3D11::IDirect3DDevice wrapped{nullptr};
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),reinterpret_cast<::IInspectable**>(put_abi(wrapped))));
        wrapped_=wrapped; roi_=roi; dispatcher_pool_=dispatcher_pool;
#if !defined(LG_RUNTIME_ITEM_CACHE_TEST) && !(defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST))
        cache_=production_cache; cache_slot_=cache_slot; host_=host;
#endif
        capture_.pool=dispatcher_pool ? Pool::Create(wrapped,Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size())
            : Pool::CreateFreeThreaded(wrapped,Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
#ifdef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
        capture_fault::checkpoint(capture_fault::Stage::pool_created);
#endif
        unsigned count_slot=0;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
        count_slot=slot;
#elif !defined(LG_CAPTURE_ITEM_CONTROL_TEST)
        count_slot=cache_slot;
#endif
        lg_runtime::native_counts::writer().pool(count_slot);
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
        capture_.session=capture_.pool.CreateCaptureSession(item);
        capture_.session.IsCursorCaptureEnabled(false);
#else
        // Made (cursor off) with the capture service's time limit (capture_guard.hpp, 2026-12-03).
        capture_.session=lg_capture::make_session(capture_.pool,item);
#endif
        lg_runtime::native_counts::add(lg_runtime::native_counts::sessions_created);
#ifdef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
        capture_fault::checkpoint(capture_fault::Stage::session_created);
#endif
        colour_=colour_key(monitor_); colour_checked_=GetTickCount64();
        begin_capture();
#ifdef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
        capture_fault::checkpoint(capture_fault::Stage::start_returned);
#endif
        reset_epoch(); native_counted_=true; lg_runtime::native_counts::writer().source(count_slot);
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
        source_lifetime_.constructed();
#endif
    }
    void reset_epoch() { minimum_=clock_ticks(); last_arrival_=GetTickCount64(); }
    ULONGLONG last_arrival() const { return last_arrival_; } // GetTickCount64 of the last accepted frame (or epoch)
    unsigned idle_logs_{};
    // Whether the monitor's source is being scanned out: its scan line, read three times a few
    // milliseconds apart through the display driver interface, moves. False when it cannot be read.
    static bool scanning(HMONITOR monitor) {
        struct Open { wchar_t DeviceName[32]; UINT hAdapter; LUID AdapterLuid; UINT VidPnSourceId; };
        struct Scan { UINT hAdapter; UINT VidPnSourceId; BOOL InVerticalBlank; UINT ScanLine; };
        struct Close { UINT hAdapter; };
        using OpenFn=LONG(APIENTRY*)(Open*); using ScanFn=LONG(APIENTRY*)(Scan*); using CloseFn=LONG(APIENTRY*)(Close*);
        static const HMODULE gdi=GetModuleHandleW(L"gdi32.dll");
        static const auto open=gdi ? reinterpret_cast<OpenFn>(reinterpret_cast<void*>(GetProcAddress(gdi,"D3DKMTOpenAdapterFromGdiDisplayName"))) : nullptr;
        static const auto scan=gdi ? reinterpret_cast<ScanFn>(reinterpret_cast<void*>(GetProcAddress(gdi,"D3DKMTGetScanLine"))) : nullptr;
        static const auto close=gdi ? reinterpret_cast<CloseFn>(reinterpret_cast<void*>(GetProcAddress(gdi,"D3DKMTCloseAdapter"))) : nullptr;
        MONITORINFOEXW info{}; info.cbSize=sizeof(info);
        if (!open || !scan || !close || !GetMonitorInfoW(monitor,&info)) return false;
        Open adapter{}; wcsncpy_s(adapter.DeviceName,info.szDevice,_TRUNCATE);
        if (open(&adapter)!=0) return false;
        bool moved{}; UINT first{}; bool have{};
        for (int i=0;i<3 && !moved;++i) {
            Scan s{adapter.hAdapter,adapter.VidPnSourceId,FALSE,0};
            if (scan(&s)==0) { if (have && s.ScanLine!=first) moved=true; else if (!have) { first=s.ScanLine; have=true; } }
            Sleep(2);
        }
        Close done{adapter.hAdapter}; close(&done);
        return moved;
    }
    ID3D11Texture2D* texture() const { return crop_.get(); }
    // Still backdrop: keep the last captured picture and end the capture, so the surface can
    // become capture-visible without the glass sampling itself.
    void freeze() { capture_.close(); frozen_=true; skip_=0; }
    bool frozen() const { return frozen_; }
    // Live again (backdrop hot-swap): the capture starts anew. The caller has excluded the window
    // from capture again; the first two frames may have been composed before that took effect,
    // so they are dropped and the still picture stays in the crop until a clean frame comes.
    void thaw() {
        demand(frozen_,L"capture thaw without a freeze");
#if defined(LG_RUNTIME_ITEM_CACHE_TEST) || (defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST))
        throw winrt::hresult_error(E_NOTIMPL,L"capture thaw is not built into test sources");
#else
        start_session();
        frozen_=false; skip_=2; last_poll_=0; reset_epoch();
#endif
    }
#if !(defined(LG_RUNTIME_ITEM_CACHE_TEST) || (defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST)))
    // A new capture of the same monitor (thaw, a colour change); the old one is closed by the caller.
    void start_session() {
        using namespace winrt; using namespace Windows;
        auto factory=get_activation_factory<Graphics::Capture::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
        Graphics::Capture::GraphicsCaptureItem item{nullptr};
        struct LetGo { Graphics::Capture::GraphicsCaptureItem& item; ~LetGo() { lg_capture::retire(item); } } let_go{item};
        if(cache_) item=cache_->get(cache_slot_,monitor_,monitor_rect_,roi_,factory.get(),device_.device(),host_);
        else item=lg_capture::make_monitor_item(monitor_);   // with the service's time limit
        demand(item && item.Size().Width==monitor_rect_.right-monitor_rect_.left && item.Size().Height==monitor_rect_.bottom-monitor_rect_.top,L"capture physical size");
        capture_.pool=dispatcher_pool_ ? Pool::Create(wrapped_,Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size())
            : Pool::CreateFreeThreaded(wrapped_,Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
        lg_runtime::native_counts::writer().pool(cache_slot_);
        capture_.session=lg_capture::make_session(capture_.pool,item);   // with the service's time limit
        lg_runtime::native_counts::add(lg_runtime::native_counts::sessions_created);
        colour_=colour_key(monitor_); colour_checked_=GetTickCount64();
        begin_capture();
    }
    // The monitor's colour changed while the capture ran (colour_key): the capture is made again,
    // so Windows does not draw its frame round it. The crop keeps the last picture until a new
    // frame comes; the window stays excluded, so no frame is dropped.
    void restart_capture() {
        capture_.close(); start_session(); last_poll_=0; reset_epoch();
        colour_last=colour_; ++colour_restarts;
        OutputDebugStringW(L"LiquidGlass capture made again: the monitor's colour changed\n");
    }
#endif
    // Never ahead of the clock: pacers treat a future source time as invalid.
    long long timestamp() const { return frozen_ ? clock_ticks() : std::min(last_,clock_ticks()); }
    bool border_done_{};
    // A capture whose session is made while Windows has not yet answered the frame request starts
    // at the first poll after the answer, or after border_wait_ms with the frame.
    bool start_pending_{}; ULONGLONG pending_since_{};
    // Started with the capture service's time limit (capture_guard.hpp, 2026-12-03).
    void start_now() {
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
        capture_.session.StartCapture();
#else
        lg_capture::start(capture_.session);
#endif
    }
    void begin_capture() {
        border_done_=hide_border(capture_.session);
        if(!border_done_) { start_pending_=true; pending_since_=GetTickCount64(); return; }
        start_pending_=false; start_now();
    }
    bool poll(w::GpuTimestampQueries* timing=nullptr,lg_runtime::SourcePollCounts* counts=nullptr) {
        winrt::check_hresult(device_.device()->GetDeviceRemovedReason());
        if(start_pending_) {
            if(!capture_.session) start_pending_=false; // frozen or closed before it started
            else {
                border_done_=hide_border(capture_.session);
                if(!border_done_ && GetTickCount64()-pending_since_<border_wait_ms) return false;
                start_pending_=false; start_now(); last_poll_=0; reset_epoch();
            }
        }
        else if(!border_done_ && capture_.session) border_done_=hide_border(capture_.session);
        MONITORINFO info{}; info.cbSize=sizeof(info);
        demand(GetMonitorInfoW(monitor_,&info) && EqualRect(&monitor_rect_,&info.rcMonitor),L"capture monitor geometry changed");
#if !(defined(LG_RUNTIME_ITEM_CACHE_TEST) || (defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST)))
        // The monitor's colour, read every colour_check_ms while the capture runs (HDR turned on or off).
        if(!frozen_ && !start_pending_ && capture_.session && GetTickCount64()-colour_checked_>=colour_check_ms) {
            colour_checked_=GetTickCount64();
            if(const unsigned colour=colour_key(monitor_); colour && colour!=colour_) { if(colour_) restart_capture(); else colour_=colour; }
        }
#endif
        if (frozen_) { ++accepted; return true; } // Still backdrop; the pacer limits presents.
        // While the capture service does not answer (capture_guard.hpp), the capture ends: the surface keeps its
        // native look (not a fault) and is tried again when the service answers. A frame's release waits there too.
        if (lg_capture::hung()) throw winrt::hresult_error(lg_capture::k_hung,L"the capture service does not answer: the capture ends");
        // The gap since the previous poll tells a stalled tick from a capture that stopped.
        const auto tick=GetTickCount64(); const auto poll_gap=last_poll_ ? tick-last_poll_ : 0; last_poll_=tick;
        // Starting (its first frames are dropped by the surfaces) or after a thaw: frames wanted, for 2 s at most (a
        // monitor that is not scanned out sends none however often the desktop is kicked).
        if ((accepted<=2 || skip_) && tick-last_arrival_<2000) want_frames();
        // No frame could be taken while no tick ran. On 2026-11-19 the taskbar thread's XAML
        // frame loop paused for 5 and 7.7 s with Task View up (no Rendering call, no timer tick),
        // and this check, run first when it came back, ended the session twice ("no frame 5125 ms,
        // previous poll 5125 ms ago"): the glass was down until the keeper's next session. After
        // a gap of a second the window starts again here; a capture that really stopped still
        // faults 1.5 s later.
        if (poll_gap>=1000) last_arrival_=tick;
        // A monitor that is not being scanned out sends no frames either, and that is not a broken
        // capture. 2026-11-19 22:28-22:45: the monitor off, and a standalone capture also got no
        // frame in 3 s. Every new session ended after 3 s and the keeper backed off to 300 s, so
        // the taskbar would have stayed native for minutes after the monitor came back. After
        // 1.5 s of silence the monitor's scan line is sampled: if it does not move (or cannot be
        // read), nothing is being shown and the session waits; if it moves, the monitor is
        // driven, the taskbar's kicks have the desktop composed, and no frame means a broken
        // capture, which still faults. (DWM's composition counters read 1-3 with the monitor on
        // or off, so they cannot tell.)
        if (tick-last_arrival_>1500 && !scanning(monitor_)) {
            if (idle_logs_<20) { ++idle_logs_; OutputDebugStringW(L"LiquidGlass capture waits: the monitor is not being scanned out\n"); }
            last_arrival_=tick;
        }
        if (tick-last_arrival_>1500) {
            wchar_t text[96]{};
            swprintf_s(text,L"capture freshness timeout: no frame %u ms, previous poll %u ms ago",
                unsigned(std::min<ULONGLONG>(tick-last_arrival_,999999)),unsigned(std::min<ULONGLONG>(poll_gap,999999)));
            throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT),text);
        }
        if (!capture_.pool) return false;
        // Default: first valid frame. Experimental latest-frame build may inspect
        // both pool slots. Copy once; never wait or pump messages for a frame.
        // Frames are let go on the release thread (capture_guard.hpp): a frame can hold the capture item's last
        // reference, and that release waits on the capture service.
        using Frame=winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame;
        lg_capture::Retiring<Frame> selected;
        long long selected_stamp=last_;
        for (unsigned attempt=0;attempt<2;++attempt) {
            lg_capture::Retiring<Frame> frame{capture_.pool.TryGetNextFrame()};
            if (!frame) { if(counts) ++counts->empty; break; }
            if(counts) ++counts->dequeued;
            const auto stamp=frame->SystemRelativeTime().count(),now=clock_ticks();
            if (stamp<minimum_ || stamp<=selected_stamp || now-stamp>2500000) {
                if(counts) {
                    if(stamp<minimum_) ++counts->epoch;
                    else if(stamp<=selected_stamp) ++counts->repeat;
                    else ++counts->old;
                }
                ++stale; frame->Close(); continue;
            }
            // Frame times can lead the clock slightly (observed >10 ms during an
            // auto-hide session; likely a target-display time). Only a clearly
            // wrong clock domain faults; timestamp() caps the lead for pacing.
            demand(stamp<=now+2500000,L"capture timestamp in future");
            const auto size=frame->ContentSize();
            demand(size.Width==monitor_rect_.right-monitor_rect_.left && size.Height==monitor_rect_.bottom-monitor_rect_.top,L"capture resized");
            if(selected) selected->Close();
            selected.reset(frame.take()); selected_stamp=stamp;
#ifndef LG_RUNTIME_LATEST_CAPTURE
            break;
#endif
        }
        if(selected && skip_) { // After thaw(): composed before the exclusion took effect.
            --skip_; ++stale; selected->Close(); last_=selected_stamp; last_arrival_=GetTickCount64(); return false;
        }
        if(selected) {
            com_ptr<ID3D11Texture2D> borrowed;
            winrt::check_hresult(selected->Surface().as<LiveDxgiAccess>()->GetInterface(__uuidof(ID3D11Texture2D),borrowed.put_void()));
            D3D11_TEXTURE2D_DESC desc{}; borrowed->GetDesc(&desc); com_ptr<ID3D11Device> owner; borrowed->GetDevice(owner.put());
            demand(owner.get()==device_.device() && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM && desc.SampleDesc.Count==1
                && desc.Width>=x_+width_ && desc.Height>=y_+height_,L"capture device/format/crop mismatch");
            const D3D11_BOX box{x_,y_,0,x_+width_,y_+height_,1};
            const bool measured=timing && timing->begin(device_.context(),accepted+1)==w::GpuTimestampBeginResult::recording;
            device_.context()->CopySubresourceRegion(crop_.get(),0,0,0,0,borrowed.get(),0,&box);
            if(measured) (void)timing->end(device_.context());
            selected->Close(); last_=selected_stamp; last_arrival_=GetTickCount64(); ++accepted; ++content;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
            source_lifetime_.accepted();
#endif
            return true;
        }
        return false;
    }
    void stop() {capture_.close();}
#ifdef LG_CAPTURE_CONSTRUCTION_FAULT_TEST
    ~MonitorSource() {capture_fault::source_destructing();}
#else
    ~MonitorSource() {if(native_counted_)lg_runtime::native_counts::add(lg_runtime::native_counts::source_closes);}
#endif
};
} // namespace lg_live
#include "backdrop_domain.hpp"
namespace lg_live {
class Glass {
    w::D3D11Device& device_; UINT width_,height_;
    w::D3D11DualKawaseGraph blur_; w::D3D11CompositePass composite_; w::D3D11SurfaceFieldTexture field_;
    com_ptr<ID3D11Texture2D> input_,output_; com_ptr<ID3D11ShaderResourceView> srv_; com_ptr<ID3D11RenderTargetView> rtv_;
    std::unique_ptr<BackdropDomain> domain_;
public:
    Glass(w::D3D11Device& device,UINT width,UINT height,r::SurfaceGeometry geometry,UINT backdrop_top=0):device_(device),width_(width),height_(height) {
        demand(width>=2 && height>=2 && width<=8192 && height<=2048,L"bounded glass dimensions");
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=width; desc.Height=height; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        winrt::check_hresult(device.device()->CreateTexture2D(&desc,nullptr,input_.put()));
        winrt::check_hresult(device.device()->CreateShaderResourceView(input_.get(),nullptr,srv_.put()));
        desc.BindFlags=D3D11_BIND_RENDER_TARGET; winrt::check_hresult(device.device()->CreateTexture2D(&desc,nullptr,output_.put()));
        winrt::check_hresult(device.device()->CreateRenderTargetView(output_.get(),nullptr,rtv_.put()));
        const auto shaders=w::embedded_shaders();
        demand(blur_.initialize(device,{width,height,4},shaders.blur) && composite_.initialize(device,shaders.composite)
            && field_.initialize(device,width,height),L"production glass graph initialization");
        r::SurfaceField field(width,height); field.rasterize(geometry);
        demand(field_.update(device.context(),field),L"production surface field");
        if(backdrop_top) domain_=std::make_unique<BackdropDomain>(device,width,height,backdrop_top);
    }
    void render(ID3D11Texture2D* source,c::MaterialSettings material={},float seconds=0) {
        D3D11_TEXTURE2D_DESC desc{}; source->GetDesc(&desc); com_ptr<ID3D11Device> owner; source->GetDevice(owner.put());
        demand(owner.get()==device_.device() && desc.Width==width_ && desc.Height==height_
            && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM && desc.SampleDesc.Count==1,L"glass input contract");
        auto context=device_.context(); context->OMSetRenderTargets(0,nullptr,nullptr);
        context->CopyResource(input_.get(),source); context->OMSetBlendState(nullptr,nullptr,0xffffffff);
        auto source_view=domain_ ? domain_->apply(context,srv_.get()) : srv_.get();
        demand(blur_.execute(context,source_view) && composite_.render(context,source_view,blur_.blurred(),field_.srv(),rtv_.get(),
            c::make_constants(material,{},seconds),width_,height_),L"production glass render");
        context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    ID3D11Texture2D* output() const { return output_.get(); }
    void copy_for_present(IDXGISwapChain1* swapchain,UINT top,UINT height) {
        com_ptr<ID3D11Texture2D> buffer; winrt::check_hresult(swapchain->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
        D3D11_TEXTURE2D_DESC desc{}; buffer->GetDesc(&desc); com_ptr<ID3D11Device> owner; buffer->GetDevice(owner.put());
        demand(owner.get()==device_.device() && desc.Width==width_ && desc.Height==height && top<=height_ && height<=height_-top
            && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM && desc.SampleDesc.Count==1,L"native swapchain mapping");
        const D3D11_BOX crop{0,top,0,width_,top+height,1};
        device_.context()->CopySubresourceRegion(buffer.get(),0,0,0,0,output_.get(),0,&crop);
    }
    static bool submit_present(IDXGISwapChain1* swapchain) {
        const auto hr=swapchain->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
        if (hr==DXGI_ERROR_WAS_STILL_DRAWING) return false;
        winrt::check_hresult(hr); return true;
    }
    bool present(IDXGISwapChain1* swapchain,UINT top,UINT height) {
        copy_for_present(swapchain,top,height); return submit_present(swapchain);
    }
};
}
