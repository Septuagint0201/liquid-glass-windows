// Owned-window test of real capture items. Does not change display settings.
#define _WIN32_WINNT 0x0A00
#define LG_RUNTIME_ITEM_CACHE_TEST
#define LG_RUNTIME_OWNED_TEST
#define LG_CAPTURE_ITEM_INVALIDATION_TEST
#include "../mods/liquid-glass-taskbar/runtime/capture_item_cache.hpp"
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*,::IInspectable**);
#include <iostream>
#include <thread>

static void require(bool value,char const* name) {if(!value)throw std::runtime_error(name);}
static auto stats(){return lg_runtime::item_cache_test::update([](auto const& s){return s;});}
int main() {
    try {
        require(SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2),"test DPI awareness");
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        {
            SetEnvironmentVariableW(L"LIQUID_GLASS_ITEM_REUSE",nullptr);
            require(lg_runtime::capture_item_reuse_policy(),"default on");
            SetEnvironmentVariableW(L"LIQUID_GLASS_ITEM_REUSE",L"0");
            require(!lg_runtime::capture_item_reuse_policy(),"policy off");
            SetEnvironmentVariableW(L"LIQUID_GLASS_ITEM_REUSE",L"bad");
            bool rejected{};try{(void)lg_runtime::capture_item_reuse_policy();}catch(winrt::hresult_invalid_argument const&){rejected=true;}
            require(rejected,"invalid policy rejected");SetEnvironmentVariableW(L"LIQUID_GLASS_ITEM_REUSE",nullptr);
            auto host=CreateWindowExW(0,L"STATIC",L"Owned cache validation",WS_POPUP,80,80,100,100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            require(host!=nullptr,"owned host");
            struct Window {HWND h;~Window(){DestroyWindow(h);}} window{host};
            const auto monitor=MonitorFromWindow(host,MONITOR_DEFAULTTONEAREST);
            MONITORINFO info{sizeof(info),{},{},0};require(GetMonitorInfoW(monitor,&info),"monitor");
            RECT roi=info.rcMonitor;
            auto factory=winrt::get_activation_factory<winrt::Windows::Graphics::Capture::GraphicsCaptureItem,IGraphicsCaptureItemInterop>();
            auto device=[] {winrt::com_ptr<ID3D11Device> d;winrt::check_hresult(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,d.put(),nullptr,nullptr));return d;};
            auto first=device();auto second=device();
            lg_runtime::CaptureItemCache cache;
            auto get=[&](ID3D11Device* d){return cache.get(0,monitor,info.rcMonitor,roi,factory.get(),d,host);};
            get(first.get());get(first.get());
            require(stats().slots[0].item_requests==1 && stats().slots[0].cache_hits==1,"stable reuse");
            require(SetWindowPos(host,nullptr,90,80,100,100,SWP_NOACTIVATE|SWP_NOZORDER),"move owned host");
            cache.poll();require(stats().retained_total==0,"host rect invalidation before next request");
            get(first.get());require(stats().slots[0].item_requests==2,"moved host fresh item");
            ++roi.left;get(first.get());require(stats().slots[0].item_requests==3,"roi invalidation");
            get(second.get());require(stats().slots[0].item_requests==4,"device generation invalidation");
            cache.invalidate(0);require(stats().retained_total==0,"explicit bank invalidation");
            get(second.get());require(stats().slots[0].item_requests==5,"after bank invalidation");
            auto capture_once=[&] {
                auto item=get(second.get());
                winrt::com_ptr<IDXGIDevice> dxgi=second.as<IDXGIDevice>();
                winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice wrapped{nullptr};
                winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),reinterpret_cast<IInspectable**>(winrt::put_abi(wrapped))));
                auto pool=winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(wrapped,winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
                auto session=pool.CreateCaptureSession(item);session.StartCapture();
                bool received{};const auto deadline=GetTickCount64()+5000;
                while(GetTickCount64()<deadline){if(auto frame=pool.TryGetNextFrame()){received=true;frame.Close();break;}Sleep(5);}
                session.Close();pool.Close();require(received,"new session after invalidation receives real frame");
            };
            cache.inject_closed(0);cache.poll();
            require(stats().retained_total==0 && stats().closed_events==1,"Closed shared callback path releases reference");
            capture_once();require(stats().slots[0].item_requests==6 && stats().retained_total==1,"Closed replacement session");
            cache.inject_device_loss(0);cache.poll();
            require(stats().retained_total==0,"simulated device status releases reference");
            capture_once();require(stats().slots[0].item_requests==7 && stats().retained_total==1,"device status replacement session");
            std::atomic<bool> wrong_thread_rejected{};
            std::thread other([&]{try{cache.invalidate(0);}catch(winrt::hresult_error const&){wrong_thread_rejected=true;}});other.join();
            require(wrong_thread_rejected && stats().retained_total==1,"wrong thread cannot release");
            cache.release();require(stats().retained_total==0 && stats().slots[0].reference_releases==7,"UI release all refs");
            lg_runtime::CaptureItemCache fresh(false);
            fresh.get(0,monitor,info.rcMonitor,roi,factory.get(),first.get(),host);
            fresh.get(0,monitor,info.rcMonitor,roi,factory.get(),first.get(),host);
            require(stats().slots[0].item_requests==9 && stats().retained_total==0,"off policy fresh each time");
            fresh.release();
        }
        winrt::uninit_apartment();
        std::cout<<"PASS capture_item_cache stable_reuse=1 host_rect=1 roi=1 device_identity=1 explicit_invalidation=1 injected_closed=1 injected_device_loss=1 replacement_sessions_received_frame=2 ui_release=1 wrong_thread_rejected=1 off_policy=1 actual_topology_change=NOT_TESTED actual_dpi_change=NOT_TESTED actual_closed=NOT_TESTED actual_device_loss=NOT_TESTED\n";
        return 0;
    } catch(std::exception const& e){std::cerr<<e.what()<<'\n';return 1;}
      catch(winrt::hresult_error const& e){std::cerr<<winrt::to_string(e.message())<<'\n';return 1;}
}
