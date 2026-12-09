// At most two capture items, owned and released by one Runtime UI thread.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <windows.graphics.capture.interop.h>
#include "capture_guard.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>
#include <algorithm>
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
#include "owned_item_cache.hpp"
namespace lg_runtime::item_cache_test {
struct Shared {
    std::mutex mutex;
    OwnedRuntimeItemCacheStats stats;
    Shared() {stats.size=sizeof(stats);}
};
inline Shared& shared() {static auto* state=new Shared; return *state;}
template<class Function> inline auto update(Function function) {
    auto& state=shared(); std::lock_guard lock(state.mutex); return function(state.stats);
}
inline void validate(bool condition,unsigned slot,wchar_t const* reason) {
    if(condition) return;
    update([&](auto& stats) {++stats.validation_failures; if(slot<2) ++stats.slots[slot].validation_failures;});
    throw winrt::hresult_error(E_FAIL,reason);
}
inline bool configure(DWORD version,DWORD policy) {
    return update([&](auto& stats) {
        if(version!=1 || (policy!=1 && policy!=2) || stats.selected_policy || stats.taps_created || stats.taps_live || stats.runtimes_live) return false;
        stats.selected_policy=policy; return true;
    });
}
struct TapOwner {
    TapOwner() {
        const bool admitted=update([](auto& stats) {if(!stats.selected_policy) return false; ++stats.taps_created; ++stats.taps_live; return true;});
        validate(admitted,2,L"owned item policy must precede first TAP");
    }
    ~TapOwner() {update([](auto& stats) {--stats.taps_live; ++stats.taps_retired;});}
};
struct RuntimeOwner {
    DWORD policy{}; bool stopped{};
    RuntimeOwner() {
        policy=update([](auto& stats) -> DWORD {
            if(!stats.selected_policy || !stats.taps_live || stats.runtimes_live || (stats.ui_thread && stats.ui_thread!=GetCurrentThreadId())) return 0;
            stats.ui_thread=GetCurrentThreadId(); ++stats.runtimes_created; ++stats.runtimes_live; return stats.selected_policy;
        });
        validate(policy!=0,2,L"owned item Runtime/thread admission");
    }
    void stop_complete() {if(!stopped) {update([](auto& stats) {++stats.runtimes_stopped;}); stopped=true;}}
    ~RuntimeOwner() {update([](auto& stats) {--stats.runtimes_live; ++stats.runtimes_retired;});}
};
struct SourceLifetime {
    unsigned slot; bool opened{};
    explicit SourceLifetime(unsigned index):slot(index) {
        validate(slot<2,slot,L"owned item source slot");
        const bool correct=update([](auto& stats) {return stats.ui_thread==GetCurrentThreadId() && stats.runtimes_live==1;});
        validate(correct,slot,L"owned item source UI thread");
        update([&](auto& stats) {auto& s=stats.slots[slot]; ++s.source_attempts; ++s.sources_live;});
    }
    void constructed() {update([&](auto& stats) {++stats.slots[slot].source_opens;}); opened=true;}
    void accepted() {update([&](auto& stats) {++stats.slots[slot].source_accepted;});}
    ~SourceLifetime() {
        update([&](auto& stats) {auto& s=stats.slots[slot]; --s.sources_live; if(opened) ++s.source_closes; else ++s.constructor_failures;});
    }
};
enum class Resource {pool,session};
template<class T,Resource Kind> class TrackedResource {
    T value_{nullptr}; unsigned slot_{2};
    void release() {
        if(!value_) return;
        value_=nullptr;
        update([&](auto& stats) {auto& s=stats.slots[slot_]; if constexpr(Kind==Resource::pool) --s.pools_live; else --s.sessions_live;});
    }
public:
    TrackedResource(std::nullptr_t=nullptr) {}
    TrackedResource(TrackedResource const&)=delete;
    TrackedResource& operator=(TrackedResource const&)=delete;
    void bind(unsigned slot) {validate(slot<2 && !value_,slot,L"owned capture resource binding"); slot_=slot;}
    explicit operator bool() const {return bool(value_);}
    TrackedResource& operator=(T value) {
        validate(slot_<2 && !value_ && bool(value),slot_,L"owned capture resource creation"); value_=std::move(value);
        update([&](auto& stats) {auto& s=stats.slots[slot_]; if constexpr(Kind==Resource::pool) {++s.pools_created; ++s.pools_live;} else {++s.sessions_created; ++s.sessions_live;}});
        return *this;
    }
    TrackedResource& operator=(std::nullptr_t) {release(); return *this;}
    void Close() {
        try {value_.Close();}
        catch(...) {update([&](auto& stats) {++stats.slots[slot_].close_failures;}); throw;}
        update([&](auto& stats) {auto& s=stats.slots[slot_]; if constexpr(Kind==Resource::pool) ++s.pools_closed; else ++s.sessions_closed;});
    }
    auto CreateCaptureSession(winrt::Windows::Graphics::Capture::GraphicsCaptureItem const& item) {return value_.CreateCaptureSession(item);}
    auto TryGetNextFrame() {return value_.TryGetNextFrame();}
    void IsCursorCaptureEnabled(bool enabled) {value_.IsCursorCaptureEnabled(enabled);}
    void StartCapture() {value_.StartCapture();}
    ~TrackedResource() {release();}
};
inline void surface_open(unsigned slot) {update([&](auto& stats) {++stats.slots[slot].surface_opens;});}
inline void surface_close(unsigned slot) {update([&](auto& stats) {++stats.slots[slot].surface_closes;});}
}


#endif
#include <span>
#include "native_counters.hpp"
namespace lg_runtime {
#if defined(LG_CAPTURE_ITEM_INVALIDATION_TEST) && !defined(LG_RUNTIME_OWNED_TEST)
#error Capture invalidation injection is owned-test only.
#endif
inline bool capture_item_reuse_policy() {
    wchar_t value[3]{};
    const auto count=GetEnvironmentVariableW(L"LIQUID_GLASS_ITEM_REUSE",value,3);
    if(!count) return true;
    if(count==1 && (value[0]==L'0' || value[0]==L'1')) return value[0]==L'1';
    throw winrt::hresult_invalid_argument(L"LIQUID_GLASS_ITEM_REUSE must be 0 or 1");
}
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
#define LG_ITEM_STAT(expression) item_cache_test::update([&](auto& stats) {expression;})
#else
#define LG_ITEM_STAT(expression) ((void)0)
#endif
class CaptureItemCache final {
    using Item=winrt::Windows::Graphics::Capture::GraphicsCaptureItem;
    struct ClosedFlag {std::atomic<bool> value{};};
    static void signal_closed(std::shared_ptr<ClosedFlag> const& flag) {
        if(!flag->value.exchange(true)){LG_ITEM_STAT(++stats.closed_events);}
    }
    struct Entry {
        HMONITOR monitor{}; RECT monitor_rect{},roi{},host_rect{}; HWND host{}; UINT dpi{}; LUID luid{};
        winrt::com_ptr<ID3D11Device> device;
        Item item{nullptr}; winrt::event_token closed_token{}; bool registered{};
        std::shared_ptr<ClosedFlag> closed;
#ifdef LG_CAPTURE_ITEM_INVALIDATION_TEST
        HRESULT injected_device_status{S_OK};
#endif
    };
    struct Monitor {HMONITOR handle; MONITORINFOEXW info; DEVMODEW mode;};
    std::array<Entry,2> entries_;
    DWORD thread_{GetCurrentThreadId()}; bool enabled_,released_{};
    uint64_t topology_{}; ULONGLONG topology_checked_{};
    static BOOL CALLBACK enumerate(HMONITOR handle,HDC,LPRECT,LPARAM context) noexcept {
        auto& state=*reinterpret_cast<std::pair<std::vector<Monitor>,bool>*>(context);
        try {Monitor m{};m.handle=handle;m.info.cbSize=sizeof(m.info);
            if(!GetMonitorInfoW(handle,reinterpret_cast<MONITORINFO*>(&m.info))){state.second=false;return FALSE;}
            m.mode.dmSize=sizeof(m.mode);
            if(!EnumDisplaySettingsExW(m.info.szDevice,ENUM_CURRENT_SETTINGS,&m.mode,0)){state.second=false;return FALSE;}
            state.first.push_back(m);return TRUE;
        }catch(...){state.second=false;return FALSE;}
    }
    static uint64_t topology() {
        std::pair<std::vector<Monitor>,bool> state{{},true};
        if(!EnumDisplayMonitors(nullptr,nullptr,enumerate,reinterpret_cast<LPARAM>(&state)) || !state.second)
            throw winrt::hresult_error(E_FAIL,L"capture topology enumeration");
        std::sort(state.first.begin(),state.first.end(),[](auto const& a,auto const& b){return uintptr_t(a.handle)<uintptr_t(b.handle);});
        uint64_t hash=1469598103934665603ULL;
        auto mix=[&](auto const& value){for(auto byte:std::as_bytes(std::span(&value,1))){hash^=std::to_integer<unsigned char>(byte);hash*=1099511628211ULL;}};
        for(auto const& m:state.first){
            mix(m.handle);mix(m.info.rcMonitor);mix(m.info.rcWork);mix(m.info.dwFlags);for(auto c:m.info.szDevice)mix(c);
            mix(m.mode.dmPosition);mix(m.mode.dmDisplayOrientation);mix(m.mode.dmPelsWidth);mix(m.mode.dmPelsHeight);
            mix(m.mode.dmBitsPerPel);mix(m.mode.dmDisplayFrequency);mix(m.mode.dmDisplayFlags);mix(m.mode.dmDisplayFixedOutput);
        }
        return hash;
    }
    static void demand(bool value,wchar_t const* message) {if(!value)throw winrt::hresult_error(E_FAIL,message);}
    void ui() const {demand(GetCurrentThreadId()==thread_,L"capture item cache UI ownership");}
    static HRESULT device_status(Entry const& entry) {
#ifdef LG_CAPTURE_ITEM_INVALIDATION_TEST
        if(FAILED(entry.injected_device_status)) return entry.injected_device_status;
#endif
        return entry.device->GetDeviceRemovedReason();
    }
    void clear(unsigned slot) {
        auto& e=entries_[slot];
        if(e.item) {
            // Its Closed handler is removed and the item let go on the release thread: this may be the item's last
            // reference, whose release waits on the capture service (capture_guard.hpp, 2026-12-03).
            Item item{nullptr}; std::swap(item,e.item);
            const bool registered=e.registered; const auto token=e.closed_token; e.registered=false;
            lg_capture::schedule([item=std::move(item),registered,token]() mutable { if(registered) try {item.Closed(token);} catch(...) {} item=nullptr; });
            LG_ITEM_STAT(--stats.slots[slot].retained_refs; ++stats.slots[slot].reference_releases; --stats.retained_total);
        }
        e.closed.reset();e.device=nullptr;e.host=nullptr;
#ifdef LG_CAPTURE_ITEM_INVALIDATION_TEST
        e.injected_device_status=S_OK;
#endif
    }
    void check_topology() {
        const auto current=topology();
        if(topology_ && current!=topology_)for(unsigned i=0;i<2;++i)clear(i);
        topology_=current;topology_checked_=GetTickCount64();
    }
public:
#ifdef LG_CAPTURE_ITEM_INVALIDATION_TEST
    void inject_closed(unsigned slot) {ui();demand(slot<2 && bool(entries_[slot].item),L"injected Closed needs cached item");signal_closed(entries_[slot].closed);}
    void inject_device_loss(unsigned slot) {ui();demand(slot<2 && bool(entries_[slot].item),L"injected loss needs cached item");entries_[slot].injected_device_status=DXGI_ERROR_DEVICE_REMOVED;}
#endif
    explicit CaptureItemCache(bool enabled=capture_item_reuse_policy()):enabled_(enabled) {}
    CaptureItemCache(CaptureItemCache const&)=delete;
    CaptureItemCache& operator=(CaptureItemCache const&)=delete;
    void invalidate(unsigned slot) {ui();demand(slot<2,L"capture cache slot");clear(slot);}
    void poll() {
        ui();if(released_)return;
        if(enabled_ && GetTickCount64()-topology_checked_>=250)check_topology();
        for(unsigned i=0;i<2;++i){auto& e=entries_[i];if(!e.item)continue;RECT now{};
            if(e.closed->value.load() || FAILED(device_status(e)) ||
                (e.host && (!GetWindowRect(e.host,&now) || !EqualRect(&now,&e.host_rect) || GetDpiForWindow(e.host)!=e.dpi)))clear(i);
        }
    }
    Item get(unsigned slot,HMONITOR monitor,RECT const& monitor_rect,RECT const& roi,
             IGraphicsCaptureItemInterop* factory,ID3D11Device* device,HWND host) {
        ui();demand(!released_ && slot<2 && factory && device,L"capture cache access");
        LG_ITEM_STAT(++stats.slots[slot].factory_requests);
        check_topology();poll();
        winrt::com_ptr<IDXGIDevice> dxgi;winrt::check_hresult(device->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        winrt::com_ptr<IDXGIAdapter> adapter;winrt::check_hresult(dxgi->GetAdapter(adapter.put()));DXGI_ADAPTER_DESC desc{};winrt::check_hresult(adapter->GetDesc(&desc));
        RECT host_rect{};UINT dpi{};if(host){demand(GetWindowRect(host,&host_rect),L"capture cache host");dpi=GetDpiForWindow(host);demand(dpi!=0,L"capture cache DPI");}
        auto& e=entries_[slot];
        if(e.item && (e.monitor!=monitor || !EqualRect(&e.monitor_rect,&monitor_rect) || !EqualRect(&e.roi,&roi) ||
            e.device.get()!=device || e.luid.LowPart!=desc.AdapterLuid.LowPart || e.luid.HighPart!=desc.AdapterLuid.HighPart ||
            e.host!=host || e.dpi!=dpi || !EqualRect(&e.host_rect,&host_rect)))clear(slot);
        if(enabled_ && e.item){
            const auto size=e.item.Size();
            if(size.Width==monitor_rect.right-monitor_rect.left && size.Height==monitor_rect.bottom-monitor_rect.top){
                LG_ITEM_STAT(++stats.slots[slot].cache_hits; ++stats.slots[slot].item_uses);return e.item;
            }
            clear(slot);
        }
        LG_ITEM_STAT(++stats.slots[slot].item_requests);
        // Made in the capture service, with its time limit (capture_guard.hpp); factory is not used for it.
        (void)factory;
        Item item=lg_capture::make_monitor_item(monitor);
        // This local reference is let go on the release thread however get ends; the caller is given its own.
        struct LetGo { Item& item; ~LetGo() { lg_capture::retire(item); } } let_go{item};
        native_counts::add(native_counts::item_creations);
        demand(bool(item),L"capture item null");const auto size=item.Size();
        demand(size.Width==monitor_rect.right-monitor_rect.left && size.Height==monitor_rect.bottom-monitor_rect.top,L"capture item size");
        if(enabled_){
            e.closed=std::make_shared<ClosedFlag>();auto flag=e.closed;
            e.closed_token=item.Closed([flag](auto const&,auto const&){
                signal_closed(flag);
            });
            e.registered=true;e.item=item;e.monitor=monitor;e.monitor_rect=monitor_rect;e.roi=roi;
            e.host=host;e.host_rect=host_rect;e.dpi=dpi;e.luid=desc.AdapterLuid;e.device.copy_from(device);
            LG_ITEM_STAT(++stats.slots[slot].retained_refs; ++stats.retained_total; if(stats.retained_total>stats.retained_peak)stats.retained_peak=stats.retained_total);
            demand(!flag->value.load(),L"capture item closed during creation");
        }
        LG_ITEM_STAT(++stats.slots[slot].item_uses);Item given=item;return given;
    }
    void release() {ui();for(unsigned i=0;i<2;++i)clear(i);released_=true;}
    ~CaptureItemCache(){try{release();}catch(...){LG_ITEM_STAT(++stats.validation_failures);}}
};
#undef LG_ITEM_STAT
}
