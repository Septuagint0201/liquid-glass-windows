// Single-owner runtime TAP. Only the guarded local launcher admits a native host.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <ocidl.h>
#include <xamlom.h>
#include <crtdbg.h>
#undef GetCurrentTime
#include "runtime.hpp"
#include "crash_record.hpp"
#include "admission.hpp"
#include "ui_activation.hpp"
#include "diagnostics_site.hpp"
#ifdef LG_RUNTIME_CREDIT_LIVE
#include "../experiments/native-canary/owned_diagnostics_protocol.hpp"
#endif
#include "../visual_element_strings.hpp"
#include "../xaml_host_identity.hpp"
#include <winrt/Windows.UI.Core.h>
#include <thread>
#include <mutex>
using namespace winrt;
using namespace lg_runtime;
// Product path: release every diagnostics reference once all taskbars are bound. Holding them
// makes Explorer retain ~2.8 MiB per Task View open (pilot run-20261107-233430: H 0.28 vs
// B2 2.79 MiB/rep). Experiments and the owned harness keep their own lifetimes.
#if !defined(LG_RUNTIME_SUBSCRIBE_ONLY) && !defined(LG_RUNTIME_OWNED_TEST) && !defined(LG_RUNTIME_EARLY_UNADVISE) && !defined(LG_RUNTIME_KEEP_DIAGNOSTICS)
#define LG_RUNTIME_PRODUCT_RELEASE 1
#endif
#if defined(LG_RUNTIME_RELEASE_DIAGNOSTICS) || defined(LG_RUNTIME_PRODUCT_RELEASE)
#define LG_RUNTIME_RELEASES_REFERENCES 1
#endif
#ifdef LG_RUNTIME_PRODUCT_RELEASE
// Shell_TrayWnd / Shell_SecondaryTrayWnd windows of this process; a change after the release
// is a taskbar the released TAP cannot bind.
static unsigned count_taskbars() {
    struct Count { DWORD pid; unsigned value; } count{GetCurrentProcessId(),0};
    EnumWindows([](HWND window,LPARAM context)->BOOL {
        auto& c=*reinterpret_cast<Count*>(context); DWORD pid{}; GetWindowThreadProcessId(window,&pid);
        if(pid!=c.pid) return TRUE;
        wchar_t cls[64]{}; GetClassNameW(window,cls,64);
        if(std::wstring_view(cls)==L"Shell_TrayWnd" || std::wstring_view(cls)==L"Shell_SecondaryTrayWnd") ++c.value;
        return TRUE;
    },reinterpret_cast<LPARAM>(&count));
    return count.value;
}
#endif
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
#ifdef LG_OWN_VECTOR_LEDGER
extern "C" __declspec(dllexport) BOOL __stdcall OwnedRuntimeReadOwnVectorLedger(lg_own_vector::Snapshot* value,DWORD size) {
    if(!value || size!=sizeof(*value))return FALSE;try {*value=lg_own_vector::ledger().read();return TRUE;}catch(...) {return FALSE;}
}
#endif
extern "C" __declspec(dllexport) BOOL __stdcall OwnedRuntimeConfigureItemCache(DWORD version,DWORD policy) {
    try {return item_cache_test::configure(version,policy);} catch(...) {return FALSE;}
}
extern "C" __declspec(dllexport) BOOL __stdcall OwnedRuntimeReadItemCacheStats(OwnedRuntimeItemCacheStats* value,DWORD size) {
    if(!value || size!=sizeof(*value)) return FALSE;
    try {item_cache_test::update([&](auto& stats) {*value=stats;}); return TRUE;} catch(...) {return FALSE;}
}
#endif
#ifdef LG_RUNTIME_OWNED_TEST
#include "owned_lifetime.hpp"
std::atomic<unsigned> live_runtime_taps{};
thread_local bool runtime_worker_apartment{};
std::mutex owned_lifetime_mutex;
OwnedRuntimeLifetime owned_lifetime;
extern "C" __declspec(dllexport) BOOL __stdcall OwnedRuntimeReadLifetimeStats(OwnedRuntimeLifetime* value,DWORD size) {
    if(!value || size!=sizeof(*value)) return FALSE;
    std::lock_guard lock(owned_lifetime_mutex); *value=owned_lifetime; return TRUE;
}
struct OwnedMembersLifetime {
    OwnedMembersLifetime() { std::lock_guard lock(owned_lifetime_mutex); ++owned_lifetime.created; ++owned_lifetime.live; }
    ~OwnedMembersLifetime() {
        APTTYPE type{}; APTTYPEQUALIFIER qualifier{}; const auto hr=CoGetApartmentType(&type,&qualifier);
        std::lock_guard lock(owned_lifetime_mutex);
        --owned_lifetime.live; ++owned_lifetime.members_retired;
        if(FAILED(hr)) ++owned_lifetime.apartment_failures;
    }
};
struct OwnedCallbackLifetime {
    OwnedCallbackLifetime() { std::lock_guard lock(owned_lifetime_mutex); ++owned_lifetime.callbacks_active; ++owned_lifetime.callbacks_total; }
    ~OwnedCallbackLifetime() { std::lock_guard lock(owned_lifetime_mutex); --owned_lifetime.callbacks_active; }
};
#endif

struct WorkerApartment final {
    WorkerApartment() {
        init_apartment(apartment_type::multi_threaded);
#ifdef LG_RUNTIME_OWNED_TEST
        runtime_worker_apartment=true;
#endif
    }
    ~WorkerApartment() {
#ifdef LG_RUNTIME_OWNED_TEST
        runtime_worker_apartment=false;
#endif
        uninit_apartment();
    }
};

DeviceBank& host_devices();
// UI thread. A session that ends is usually followed by another within seconds (a relaunch
// after a rebind), and the kept devices save it their creation. If none has come after
// half a minute the mod was stopped, and the devices go. The timer is never destroyed (see
// host_devices()).
void arm_device_discard() noexcept {
    try {
        struct Holder { UI::Xaml::DispatcherTimer value{nullptr}; }; static auto* holder=new Holder; static auto* timer=&holder->value;
        if(!*timer) { *timer=UI::Xaml::DispatcherTimer(); timer->Interval(std::chrono::seconds(30));
            timer->Tick([](auto const&,auto const&) { try { timer->Stop(); host_devices().discard_idle(); } catch(...) {} }); }
        timer->Stop(); timer->Start();
    } catch(...) {}
}
DeviceBank& host_devices() {
    // This DLL is resident (DllCanUnloadNow returns S_FALSE). Keep at most two
    // private devices across diagnostics sessions. Process exit reclaims them;
    // never run D3D teardown from a CRT static destructor under the loader lock.
    static auto* bank=new DeviceBank;
    return *bank;
}
#ifdef LG_RUNTIME_RECYCLE_EXPERIMENT
#include "owned_recycle_experiment.hpp"
#endif
#ifdef LG_RUNTIME_DEVICE_CENSUS_TEST
#include "owned_runtime_device_census.hpp"
extern "C" __declspec(dllexport) HRESULT __stdcall OwnedRuntimeReportDeviceCensus(DWORD version,DWORD cycle) {
    try {
        // Check lifecycle first: an invalid/inert call must not even construct
        // the otherwise lazy bank. No global Runtime pointer is retained.
        device_census::admit(version,cycle); device_census::run(host_devices(),cycle); return S_OK;
    } catch(...) {
        const auto hr=winrt::to_hresult();
        std::cerr<<"runtime_device_census_failure schema=1 cycle="<<cycle<<" hresult="<<static_cast<unsigned>(hr)<<'\n'; return hr;
    }
}
extern "C" __declspec(dllexport) HRESULT __stdcall OwnedRuntimeReportDeviceCensusWithIdle(DWORD version,DWORD cycle,OwnedRuntimeCensusIdleCallback idle,void* context) {
    if(!idle || !context) return E_INVALIDARG;
    try {
        device_census::admit(version,cycle); device_census::run(host_devices(),cycle,idle,context); return S_OK;
    } catch(...) {
        const auto hr=winrt::to_hresult();
        std::cerr<<"runtime_device_census_failure schema=1 cycle="<<cycle<<" hresult="<<static_cast<unsigned>(hr)<<'\n'; return hr;
    }
}
#endif

struct RuntimeTap:implements<RuntimeTap,IObjectWithSite,IVisualTreeServiceCallback2> {
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
    // Destroyed after every existing member/lifetime witness.
    item_cache_test::TapOwner item_cache_tap_owner;
#endif
#ifdef LG_RUNTIME_OWNED_TEST
    // First member is destroyed last, after every COM-owning member. The
    // fixture also waits for the actual worker thread handle to signal.
    OwnedMembersLifetime owned_members_lifetime;
    RuntimeTap() { std::printf("runtime_tap_created live=%u\n",++live_runtime_taps); }
    ~RuntimeTap() {
        APTTYPE type{}; APTTYPEQUALIFIER qualifier{};
        const auto result=CoGetApartmentType(&type,&qualifier);
        std::printf("runtime_tap_destroyed live=%u apartment_initialized=%u apartment_type=%d apartment_qualifier=%d worker_apartment=%u apartment_hresult=0x%08lX\n",
            --live_runtime_taps,unsigned(SUCCEEDED(result)),int(type),int(qualifier),unsigned(runtime_worker_apartment),static_cast<unsigned long>(result));
    }
#endif
    com_ptr<IXamlDiagnostics> diagnostics;
    com_ptr<IVisualTreeService3> service;
    std::unique_ptr<lg_crash::Recorder> crash_recorder; // While UI callbacks exist (crash_record.hpp).
#ifdef LG_RUNTIME_RELEASES_REFERENCES
    std::mutex diagnostics_mutex; bool diagnostics_released{}; // Callback vs release.
#endif
#ifdef LG_RUNTIME_PRODUCT_RELEASE
    // After the release no Remove callback arrives: the UI tick checks each bound root itself.
    std::atomic<bool> released{},rebind_needed{};
    std::array<weak_ref<Grid>,2> bound_root{};
    std::array<HWND,2> bound_host{};
    ULONGLONG next_root_check{};
#endif
    DiagnosticsSite public_site;
    std::unique_ptr<Channel> channel;
    Policies policies;
    std::unique_ptr<Runtime> runtime; // UI thread only.
    UI::Xaml::DispatcherTimer timer{nullptr};
    event_token timer_token{};
    // Production dispatch: per-frame Rendering plus the 4 ms timer fallback.
    event_token rendering_token{};
    bool rendering_registered{},ticking{};
    // Watch of that dispatch. On 2026-11-19 at 05:00 the taskbar glass stopped updating: neither the
    // Rendering event nor the 4 ms timer called again, for minutes, on an idle and responsive
    // taskbar thread (message loop idle, 2-4 wakes a second, UI Automation answering); the glass
    // stayed frozen over the hidden native taskbar until Explorer restarted. The Alt+Tab thread's
    // timer was seen to stop the same way on 11-18. The worker sees a gap of a second and asks the
    // UI thread, at high priority, to make the timer anew and subscribe Rendering again; both the
    // ask and the first call after it are logged.
    std::function<void(bool)> tick_fn; // UI thread; a copy is in each callback (cleared with them).
    std::atomic<ULONGLONG> last_dispatch{},stalled_at{}; unsigned revives{};
    static void dispatch_note(wchar_t const* row) {
#ifdef LG_RUNTIME_FLYOUTS
        lg_flyout::log(row);
#else
        OutputDebugStringW(row);
#endif
    }
    void attach_ui_callbacks() {
        auto tick=tick_fn;
        if(rendering_registered) { UI::Xaml::Media::CompositionTarget::Rendering(rendering_token); rendering_registered=false; }
        if(timer) { timer.Stop(); timer.Tick(timer_token); timer=nullptr; }
        timer=UI::Xaml::DispatcherTimer(); timer.Interval(std::chrono::milliseconds(dispatch_interval_ms));
        timer_token=timer.Tick([tick](auto const&,auto const&){tick(false);}); timer.Start();
        rendering_token=UI::Xaml::Media::CompositionTarget::Rendering([tick](auto const&,auto const&){tick(true);});
        rendering_registered=true;
        last_dispatch=GetTickCount64();
#ifdef LG_RUNTIME_TICK_CENSUS
        lg_census::message_hook_start();
#endif
#ifdef LG_RUNTIME_QUIET
        drop_rendered(); quiet_dispatch=false; wanted_at=GetTickCount64(); quiet_timer_set(false);
#endif
    }
#ifdef LG_RUNTIME_QUIET
    // Quiet dispatch (2026-12-06). Subscribed, Rendering has XAML draw a frame on every display refresh even with
    // nothing to draw: 1.3 % of a core on the 24H2 VM, 50 frames a second, whatever the glass did. Once the runtime has
    // not wanted frames for half a second (Runtime::wants_frames) Rendering is unsubscribed and the timer ticks every
    // 16 ms; the first tick that wants frames subscribes it again. XAML's own frames (Rendered) wake nothing: on the
    // 24H2 VM about 1.7 a second came while quiet, not all from the capture kick, and each woke the dispatch for half
    // a second, so it was quiet a few ticks a second. What they might bring (a menu, a tooltip, a hover, a new
    // button) the next timer tick sees.
    bool quiet_dispatch{},rendered_registered{}; ULONGLONG wanted_at{},quiet_since{}; event_token rendered_token{};
    void drop_rendered() {
        if(rendered_registered) { UI::Xaml::Media::CompositionTarget::Rendered(rendered_token); rendered_registered=false; }
    }
    // The quiet ticks. XAML's DispatcherTimer cost a XAML pass of its own on each tick (the 24H2 VM: with Rendering
    // unsubscribed and the timer at 16 ms, 22 ticks a second and about 46 dispatcher messages, 1.2 % of a core outside
    // the ticks, as much as with Rendering). Here a USER timer on this thread, whose callback only queues the tick on
    // XAML's dispatcher (RunAsync: the tick runs where XAML's own work items do, never inside Explorer's work), one
    // at a time. Made and killed on this thread (the UI thread: the timer, its owner and its id are read and written
    // there only; plain values, nothing in thread-local storage with a destructor). The timer holds a reference to its
    // owner until it is killed, and kills itself once the owner has no tick. The queued tick calls its own copy of
    // the tick: a tick that stops the runtime clears tick_fn (stop_ui_callbacks), and the function it runs in must
    // not go with it (as the Rendering and timer callbacks hold their copies). The first quiet build (001425-339)
    // called tick_fn itself: the stopping tick freed its own closure and Explorer crashed (the 24H2 VM, 2026-12-06).
    static inline RuntimeTap* quiet_owner{};
    static inline UINT_PTR quiet_timer_id{};
    std::atomic<bool> quiet_posted{};
    static void quiet_timer_kill() {
        if(quiet_timer_id) { KillTimer(nullptr,quiet_timer_id); quiet_timer_id=0; }
        if(auto* owner=std::exchange(quiet_owner,nullptr)) { com_ptr<RuntimeTap> release; release.attach(owner); }
    }
    static void CALLBACK quiet_timer_fired(HWND,UINT,UINT_PTR id,DWORD) {
        if(!quiet_owner || id!=quiet_timer_id) { KillTimer(nullptr,id); return; }
        auto* self=quiet_owner;
        if(!self->tick_fn) { quiet_timer_kill(); return; }
        if(self->quiet_posted.exchange(true)) return;
        UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(self->dispatcher_mutex); target=self->dispatcher; }
        if(!target) { self->quiet_posted=false; return; }
        try {
            target.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[strong=self->get_strong()] {
                strong->quiet_posted=false;
                if(!strong->quiet_dispatch) return;
                auto tick=strong->tick_fn; if(tick) tick(false);
            });
        } catch(...) { self->quiet_posted=false; }
    }
    bool quiet_timer_set(bool on) {
        if(on && !quiet_timer_id) {
            if(quiet_owner) quiet_timer_kill();
            quiet_timer_id=SetCoalescableTimer(nullptr,0,quiet_interval_ms,quiet_timer_fired,TIMERV_NO_COALESCING);
            if(quiet_timer_id) quiet_owner=get_strong().detach();
        } else if(!on && quiet_owner==this) quiet_timer_kill();
        return !on || quiet_timer_id;
    }
    void go_quiet() {
        if(quiet_dispatch || !tick_fn) return;
        { std::lock_guard lock(dispatcher_mutex); if(!dispatcher) return; }
        if(!quiet_timer_set(true)) return;
        if(rendering_registered) { UI::Xaml::Media::CompositionTarget::Rendering(rendering_token); rendering_registered=false; }
        if(timer) timer.Stop();
        quiet_dispatch=true; quiet_since=GetTickCount64();
    }
    void go_fast() {
        if(!quiet_dispatch) return;
        drop_rendered(); quiet_dispatch=false; wanted_at=GetTickCount64();
        quiet_timer_set(false);
        if(!tick_fn) return;
        if(timer) timer.Start();
        auto tick=tick_fn;
        rendering_token=UI::Xaml::Media::CompositionTarget::Rendering([tick](auto const&,auto const&){tick(true);});
        rendering_registered=true;
    }
    void pace_dispatch(bool wants) {
        const auto now=GetTickCount64();
        if(wants) { wanted_at=now; go_fast(); }
        else if(!quiet_dispatch && now-wanted_at>=500) go_quiet();
    }
    static constexpr unsigned quiet_interval_ms=16;
#endif
    ULONGLONG stall_hold_until{}; // Test hook only (stall-test N).
    void revive_ui(ULONGLONG gap) {
        if(!runtime || stop_requested || !tick_fn) return;
        if(GetTickCount64()<stall_hold_until) { dispatch_note(L"LiquidGlass taskbar dispatch: revive held back by the stall test\n"); return; }
        // The gap is still counted from the last real call, so a revive that does not help is seen.
        ++revives; const auto last=last_dispatch.load(); attach_ui_callbacks(); last_dispatch=last;
        InterlockedExchange(&channel->data().dispatch_revives,LONG(revives));
        wchar_t row[160]{}; swprintf_s(row,L"LiquidGlass taskbar dispatch: timer made anew and Rendering subscribed again after %llu ms without a call (revive %u)\n",gap,revives); dispatch_note(row);
    }
#ifdef LG_RUNTIME_HIGH_REFRESH
    uint64_t rendering_events{},timer_events{};
#endif
    std::atomic<bool> started{},stop_requested{};
    UiActivation activation;
    std::array<std::atomic<uint64_t>,2> root_handle{};
    struct Candidate { uint64_t handle{}; DWORD thread{}; weak_ref<Grid> root; };
    std::vector<Candidate> candidates;
    std::mutex candidates_mutex;
    lg_xaml_identity::Sources sources;
    ULONGLONG next_discovery{};
    std::mutex dispatcher_mutex;
    UI::Core::CoreDispatcher dispatcher{nullptr};
    RootBinding binding(Grid const& root,unsigned slot) {
        const auto identity=sources.find(root);
        lg_live::demand(bool(identity),L"public XAML source identity unavailable");
#ifdef LG_RUNTIME_OWNED_TEST
        const auto host=identity.top; DWORD pid{};
        wchar_t cls[64]{}; GetClassNameW(host,cls,64);
        GetWindowThreadProcessId(host,&pid);
        lg_live::demand(pid==GetCurrentProcessId() && root.Name()==L"LGSessionRoot"+std::to_wstring(slot)
            && std::wstring_view(cls)==(slot ? L"LGSessionSecondHost" : L"LGOwnedDiagnosticsHost")
            && root.IsLoaded() && root.Children().Size()==3,L"owned TAP root gate");
        return {root,host,{root.Children().GetAt(0)},1,identity.child};
#else
        (void)slot; return native_binding(root,identity.top,identity.child);
#endif
    }
    void stop_ui_callbacks() {
#ifdef LG_RUNTIME_TICK_CENSUS
        lg_census::message_hook_stop();
#endif
        if(rendering_registered) {
            UI::Xaml::Media::CompositionTarget::Rendering(rendering_token); rendering_registered=false;
#if defined(LG_RUNTIME_OWNED_TEST) && defined(LG_RUNTIME_HIGH_REFRESH)
            std::printf("high_refresh_callbacks detached=1 rendering_events=%llu timer_events=%llu\n",
                static_cast<unsigned long long>(rendering_events),static_cast<unsigned long long>(timer_events));
#endif
        }
        if(timer) { timer.Stop(); timer.Tick(timer_token); timer=nullptr; }
#ifdef LG_RUNTIME_QUIET
        drop_rendered(); quiet_dispatch=false; quiet_timer_set(false);
#endif
        tick_fn=nullptr; last_dispatch=0; stalled_at=0;
#ifdef LG_RUNTIME_HIGH_REFRESH
        if(runtime) runtime->callbacks_detached();
#endif
        crash_recorder.reset();
    }
    void begin_ui() {
        if(runtime) return;
        if(!crash_recorder) crash_recorder=std::make_unique<lg_crash::Recorder>();
        runtime=std::make_unique<Runtime>(*channel,policies,&host_devices());
        auto tick=[self=get_strong()](bool from_rendering) {
            if(!self->runtime) return; // A queued callback may follow revocation.
            self->last_dispatch=GetTickCount64();
            if(const auto since=self->stalled_at.exchange(0)) {
                wchar_t row[160]{}; swprintf_s(row,L"LiquidGlass taskbar dispatch resumed (%s) %llu ms after the last call before the gap\n",from_rendering ? L"Rendering" : L"timer",GetTickCount64()-since);
                dispatch_note(row);
            }
            if(const LONG test=InterlockedExchange(&self->channel->data().stall_test,0)) {
                // Test hook: the stall as seen (no Rendering call, the timer silent), the runtime left as it is.
                // A value above 1 holds the revive back for that many seconds (the 5-7.7 s pauses of 2026-11-19).
                self->stall_hold_until=test>1 ? GetTickCount64()+ULONGLONG(test)*1000 : 0;
                if(self->rendering_registered) { UI::Xaml::Media::CompositionTarget::Rendering(self->rendering_token); self->rendering_registered=false; }
                if(self->timer) self->timer.Stop();
#ifdef LG_RUNTIME_QUIET
                self->quiet_timer_set(false);
#endif
                dispatch_note(L"LiquidGlass taskbar dispatch stall test: timer stopped, Rendering unsubscribed\n"); return;
            }
#ifdef LG_RUNTIME_HIGH_REFRESH
            if(from_rendering) ++self->rendering_events; else ++self->timer_events;
            ++self->runtime->dispatch[from_rendering ? 0 : 1];
            if(self->ticking) { ++self->runtime->dispatch[2]; return; }
#else
            if constexpr(lg_census::on) { if(from_rendering) ++lg_census::dispatch_rendering; else ++lg_census::dispatch_timer; }
            if(self->ticking) return;
            if(!self->stop_requested && !self->runtime->due(from_rendering)) return;
            if constexpr(lg_census::on) ++lg_census::dispatch_passed;
#endif
#ifdef LG_RUNTIME_QUIET
            if constexpr(lg_census::on) if(self->quiet_dispatch) ++lg_census::quiet_ticks;
#endif
            self->ticking=true;
            struct TickGuard { bool& flag; ~TickGuard(){flag=false;} } guard{self->ticking};
            try {
                if(self->stop_requested) self->runtime->stop();
                if(!self->stop_requested && GetTickCount64()>=self->next_discovery) {
                    self->next_discovery=GetTickCount64()+100;
                    lg_own_vector::Vector<Candidate,lg_own_vector::Tag::discovery_copy> observed;
                    { std::lock_guard lock(self->candidates_mutex);
#ifdef LG_OWN_VECTOR_LEDGER
                        observed.assign(self->candidates.begin(),self->candidates.end());
#else
                        observed=self->candidates;
#endif
                    }
                    for(auto const& candidate:observed) {
                        try {
                            if(candidate.thread!=GetCurrentThreadId()) continue;
                            if(self->root_handle[0]==candidate.handle || self->root_handle[1]==candidate.handle) continue;
                            auto root=candidate.root.get(); if(!root) continue;
#ifdef LG_RUNTIME_OWNED_TEST
                            const unsigned slot=root.Name()==L"LGSessionRoot1" ? 1 : 0;
                            auto binding=self->binding(root,slot);
#else
                            auto binding=self->binding(root,0);
                            const unsigned slot=native_slot(binding.host);
#endif
                            if(self->root_handle[slot]==candidate.handle || self->root_handle[slot]!=0) continue;
                            self->runtime->bind(slot,candidate.handle,binding); self->root_handle[slot]=candidate.handle;
#ifdef LG_RUNTIME_PRODUCT_RELEASE
                            self->bound_root[slot]=candidate.root; self->bound_host[slot]=binding.host;
#endif
                        } catch(...) {} // Incomplete/unknown layout remains inactive.
                    }
                }
#ifdef LG_RUNTIME_PRODUCT_RELEASE
                if(self->released && !self->stop_requested && GetTickCount64()>=self->next_root_check) {
                    self->next_root_check=GetTickCount64()+250;
                    for(unsigned slot=0;slot<2;++slot) {
                        const auto handle=self->root_handle[slot].load(); if(!handle) continue;
                        bool live{};
                        try {
                            auto root=self->bound_root[slot].get();
                            live=root && root.IsLoaded() && root.XamlRoot() && IsWindow(self->bound_host[slot])
                                && get_class_name(UI::Xaml::Media::VisualTreeHelper::GetParent(root))==L"Taskbar.TaskbarFrame";
                        } catch(...) {}
                        if(live) continue;
                        // Same retirement as the Remove callback; the worker then ends the
                        // session so the host can start a new one that binds the new root.
                        self->root_handle[slot]=0; self->runtime->remove(handle); self->rebind_needed=true;
                        OutputDebugStringW(L"LiquidGlass bound root gone after release\n");
                    }
                }
#endif
                self->runtime->tick();
#ifdef LG_RUNTIME_QUIET
                self->pace_dispatch(self->runtime->wants_frames());
#endif
                if(self->runtime->state()==State::stopped) {
                    self->stop_ui_callbacks();
                    { std::lock_guard lock(self->candidates_mutex); self->candidates.clear(); }
                    self->runtime.reset(); arm_device_discard(); self->activation.retire_ui();
                }
            } catch(...) {
                const HRESULT error=to_hresult(); lg_crash::note(L"runtime tick",error);
                InterlockedExchange(&self->channel->data().error,error); self->stop_requested=true; self->policies.revoke(); }
        };
        tick_fn=tick; attach_ui_callbacks();
    }
    HRESULT __stdcall SetSite(IUnknown* site) noexcept override {
        try {
            if(!site) {
                public_site.detach();
                { std::lock_guard lock(dispatcher_mutex); stop_requested=true; }
                policies.revoke(); return S_OK;
            }
#ifdef LG_RUNTIME_CREDIT_LIVE
            DWORD owned_pid{};
            GetWindowThreadProcessId(FindWindowW(owned_diagnostics_class,nullptr),&owned_pid);
            if(owned_pid!=GetCurrentProcessId()) return E_ACCESSDENIED;
#endif
            if(started.exchange(true)) return E_UNEXPECTED;
            check_hresult(site->QueryInterface(__uuidof(IXamlDiagnostics),diagnostics.put_void()));
            check_hresult(site->QueryInterface(__uuidof(IVisualTreeService3),service.put_void()));
            BSTR text{}; check_hresult(diagnostics->GetInitializationData(&text));
            std::wstring id(text ? text : L""); SysFreeString(text);
            channel=std::make_unique<Channel>(id,false);
            if(!channel->target_matches() || !channel->owner_alive()) check_hresult(E_ACCESSDENIED);
            if(!public_site.attach(site)) check_hresult(E_ABORT);
            std::thread([keep_alive=get_strong()]() mutable {
                try {
                    WorkerApartment apartment;
                    // This local outlives the work but dies before apartment.
                    // The thread closure must not retain the final COM owner
                    // until after CoUninitialize has already run.
                    auto self=std::move(keep_alive);
#ifdef LG_RUNTIME_OWNED_TEST
                    { std::lock_guard lock(owned_lifetime_mutex); owned_lifetime.worker_thread_id=GetCurrentThreadId(); }
#endif
                    try {
                    auto& data=self->channel->data();
                    // Detach/owner loss may precede this worker's first run.
                    // No Advise has occurred, so there is no UI work to retire;
                    // the broader Initialize connection remains unacknowledged.
                    if(!self->public_site.attached() || self->stop_requested || !self->channel->owner_alive()) {
                        self->stop_requested=true;
                        const auto cleanup=self->policies.revoke();
                        InterlockedExchange(&data.cleanup,cleanup ? 1 : 0);
                        InterlockedExchange(&data.error,E_ABORT);
                        InterlockedExchange(&data.abandoned,1); return;
                    }
                    InterlockedIncrement(&data.advises);
                    const auto hr=self->service->AdviseVisualTreeChange(self.get());
                    if(FAILED(hr)) {
                        // Replay may already have queued UI work. An error is not
                        // proof of an untouched subscription; retain uncertainty.
                        InterlockedExchange(&data.error,hr); self->stop_requested=true;
                        self->policies.revoke(); return;
                    }
                    InterlockedExchange(&data.ready,1); const auto start=GetTickCount64(); ULONGLONG incomplete{},next_inventory{},next_revive{}; unsigned revive_asks{};
                    InventoryWatch inventory; // 0.3.1: an unreadable inventory is not a foreign tool (inventory_watch.hpp)
#ifdef LG_RUNTIME_SUBSCRIBE_ONLY
                    (void)start;
#endif
#ifdef LG_RUNTIME_EARLY_UNADVISE
                    // Memory pilot: end the visual-tree subscription early and keep the
                    // diagnostics connection. Subscribe-only: 10 s after Advise (initial
                    // replay done). Full: 2 s after slot 0 binds. Root removal is then
                    // not observed; pilot only.
                    bool early_unadvised{};
#ifdef LG_RUNTIME_RELEASE_DIAGNOSTICS
                    bool released_diagnostics{};
#endif
#ifndef LG_RUNTIME_SUBSCRIBE_ONLY
                    ULONGLONG bound_at{};
#endif
#endif
#ifdef LG_RUNTIME_PRODUCT_RELEASE
                    bool released_diagnostics{}; ULONGLONG all_bound_at{},next_topology{}; unsigned taskbars_at_release{}; LONG faults_at_release{};
#ifdef LG_RUNTIME_DUAL_DISPLAY
                    constexpr bool both_slots=true;
#else
                    constexpr bool both_slots=false;
#endif
#endif
                    for(;;) {
                        Command command;
                        const auto committed=self->channel->read(command);
                        if(committed) incomplete=0; else if(!incomplete) incomplete=GetTickCount64();
                        const bool torn=incomplete && GetTickCount64()-incomplete>1000;
                        if(torn) InterlockedExchange(&data.error,E_INVALIDARG);
                        if(GetTickCount64()>=next_inventory) {
                            next_inventory=GetTickCount64()+500;
                            const auto reason=inventory.read(consumer_inventory(GetCurrentProcessId()),GetTickCount64());
                            InterlockedExchange(&data.inventory_unknown_reads,inventory.unknown_reads);
                            InterlockedExchange(&data.inventory_unknown_longest_ms,static_cast<LONG>(inventory.longest_unknown_ms<0x7fffffffULL ? inventory.longest_unknown_ms : 0x7fffffffULL));
                            if(reason!=ForeignReason::none && !read32(data.foreign_consumer)) {
                                InterlockedExchange(&data.foreign_reason,static_cast<LONG>(reason)); InterlockedExchange(&data.foreign_consumer,1); }
                        }
                        if(!self->channel->owner_alive() || self->activation.finished() || torn || read32(data.foreign_consumer) || (committed && command.stop)
#ifndef LG_RUNTIME_SUBSCRIBE_ONLY
                            || (!self->activation.requested() && GetTickCount64()-start>10000)
#endif
                            ) {
                            std::lock_guard lock(self->dispatcher_mutex); self->stop_requested=true;
                        }
                        if(self->stop_requested) {
                            self->policies.revoke();
                            // If dispatch is pending, wait for its acknowledgement.
                            // Never unsubscribe underneath a pending UI activation.
                            if(self->activation.finished() || !self->activation.requested()) break;
                        }
#ifdef LG_RUNTIME_EARLY_UNADVISE
                        if(!early_unadvised && !self->stop_requested) {
#ifdef LG_RUNTIME_SUBSCRIBE_ONLY
                            const bool due=GetTickCount64()-start>10000;
#else
                            if(!bound_at && self->root_handle[0].load()) bound_at=GetTickCount64();
                            const bool due=bound_at && GetTickCount64()-bound_at>2000;
#endif
                            if(due) {
                                early_unadvised=true;
                                const auto early=self->service->UnadviseVisualTreeChange(self.get());
                                OutputDebugStringW(SUCCEEDED(early) ? L"LiquidGlass early unadvise done\n" : L"LiquidGlass early unadvise failed\n");
                                if(FAILED(early)) { InterlockedExchange(&data.error,early); std::lock_guard lock(self->dispatcher_mutex); self->stop_requested=true; }
#ifdef LG_RUNTIME_RELEASE_DIAGNOSTICS
                                // Memory pilot: also drop every diagnostics reference this TAP
                                // holds (IVisualTreeService3, IXamlDiagnostics, the site). Only
                                // Windows' own hold on the TAP and the connection remain.
                                if(SUCCEEDED(early)) {
                                    // A callback already in flight finishes before the release;
                                    // later callbacks see diagnostics_released and do nothing.
                                    { std::lock_guard lock(self->diagnostics_mutex); self->diagnostics_released=true;
                                      self->service=nullptr; self->diagnostics=nullptr; }
                                    self->public_site.detach();
                                    released_diagnostics=true;
                                    OutputDebugStringW(L"LiquidGlass diagnostics references released\n");
                                }
#endif
                            }
                        }
#endif
#ifdef LG_RUNTIME_PRODUCT_RELEASE
                        if(!released_diagnostics && !self->stop_requested) {
                            // A fault before the release (e.g. a display still settling after a
                            // relaunch) would leave the released TAP with a retired slot: end now
                            // so the host relaunches. Release only once every slot has presented.
                            if(read32(data.faults)) {
                                InterlockedExchange(&data.rebind_required,1);
                                OutputDebugStringW(L"LiquidGlass fault before release; ending session\n");
                                std::lock_guard lock(self->dispatcher_mutex); self->stop_requested=true;
                            } else {
                            const bool all=self->root_handle[0].load() && (!both_slots || self->root_handle[1].load())
                                && read32(data.slot_presents[0]) && (!both_slots || read32(data.slot_presents[1]));
                            if(!all) all_bound_at=0; else if(!all_bound_at) all_bound_at=GetTickCount64();
                            // 2 s after the last bind: initial replay and layout have settled.
                            if(all_bound_at && GetTickCount64()-all_bound_at>2000) {
                                const auto hr=self->service->UnadviseVisualTreeChange(self.get());
                                if(FAILED(hr)) { InterlockedExchange(&data.error,hr); std::lock_guard lock(self->dispatcher_mutex); self->stop_requested=true; }
                                else {
                                    // A callback already in flight finishes first; later ones do nothing.
                                    { std::lock_guard lock(self->diagnostics_mutex); self->diagnostics_released=true;
                                      self->service=nullptr; self->diagnostics=nullptr; }
                                    self->public_site.detach();
                                    released_diagnostics=true; taskbars_at_release=count_taskbars(); faults_at_release=read32(data.faults); self->released=true;
                                    InterlockedExchange(&data.diagnostics_released,1);
                                    OutputDebugStringW(L"LiquidGlass diagnostics released after bind\n");
                                }
                            }
                            }
                        }
                        if(released_diagnostics && !self->stop_requested && GetTickCount64()>=next_topology) {
                            next_topology=GetTickCount64()+500;
                            // A surface fault retires its slot to the native taskbar, and the
                            // released TAP cannot rebind it (seen after a VDD reload: capture
                            // freshness timeout). A new session recreates the surface.
                            if(self->rebind_needed || count_taskbars()!=taskbars_at_release || read32(data.rebind_test)
                               || read32(data.faults)>faults_at_release) {
                                InterlockedExchange(&data.rebind_required,1);
                                OutputDebugStringW(L"LiquidGlass rebind required; ending session\n");
                                std::lock_guard lock(self->dispatcher_mutex); self->stop_requested=true;
                            }
                        }
#endif
                        // The taskbar thread's dispatch (see last_dispatch): a second without a call
                        // is a stall; the UI thread is asked to revive it every 2 s while it lasts.
                        // Its length goes to the host too, which saves a minidump of Explorer at 5 s:
                        // on 2026-12-04 the thread hung as the Win+Space switcher opened, and Windows
                        // closed Explorer 15 s later with no dump (session_host.cpp).
                        if(!self->stop_requested) {
                            const auto last=self->last_dispatch.load(),now=GetTickCount64();
                            auto& stall=self->channel->data().dispatch_stall_ms;
                            const LONG stalled=last && now>last && now-last>=1000 ? LONG(std::min<ULONGLONG>(now-last,0x7FFFFFFF)) : 0;
                            if(stalled || read32(stall)) InterlockedExchange(&stall,stalled);
                            if(stalled) {
                                if(now>=next_revive) {
                                    next_revive=now+2000; if(++revive_asks==1) self->stalled_at=last;
                                    if(revive_asks<=10 || revive_asks%30==0) { wchar_t row[160]{};
                                        swprintf_s(row,L"LiquidGlass taskbar dispatch stalled: no call for %llu ms; asking the UI thread (ask %u)",now-last,revive_asks);
                                        // The taskbar thread's and the foreground thread's input state (menu or
                                        // move-size loop, capture), on the first ask of a stall.
                                        std::wstring line(row);
                                        if(revive_asks==1) { auto input=[](DWORD thread)->std::wstring { GUITHREADINFO info{}; info.cbSize=sizeof(info);
                                                if(!thread || !GetGUIThreadInfo(thread,&info)) return L"(no info)";
                                                auto name=[](HWND w)->std::wstring { if(!w) return L"-"; wchar_t cls[64]{}; GetClassNameW(w,cls,64); return cls; };
                                                wchar_t f[32]{}; swprintf_s(f,L"flags=0x%lX ",info.flags);
                                                return std::wstring(f)+L"capture="+name(info.hwndCapture)+L" active="+name(info.hwndActive)+L" movesize="+name(info.hwndMoveSize)+L" menu="+name(info.hwndMenuOwner); };
                                            DWORD pid{}; const HWND tray=FindWindowW(L"Shell_TrayWnd",nullptr),front=GetForegroundWindow();
                                            wchar_t front_class[64]{}; if(front) GetClassNameW(front,front_class,64);
                                            line+=L"; taskbar thread: "+input(tray ? GetWindowThreadProcessId(tray,&pid) : 0)+L"; foreground "+front_class+L": "+input(front ? GetWindowThreadProcessId(front,&pid) : 0); }
                                        dispatch_note((line+L"\n").c_str()); }
                                    UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(self->dispatcher_mutex); target=self->dispatcher; }
                                    try { if(target) target.RunAsync(UI::Core::CoreDispatcherPriority::High,[keep=self,gap=now-last]{ try { keep->revive_ui(gap); } catch(...) {} }); } catch(...) {}
                                }
                            } else { revive_asks=0; next_revive=0; }
                        }
                        Sleep(100);
                    }
                    const auto cleanup=self->policies.revoke();
                    if(!cleanup) { InterlockedExchange(&data.error,E_FAIL); return; }
                    InterlockedExchange(&data.cleanup,1);
#ifdef LG_RUNTIME_RELEASES_REFERENCES
                    // The TAP detached the site itself; only a foreign detach counts.
                    const bool foreign_detach=self->public_site.detached() && !released_diagnostics;
#else
                    const bool foreign_detach=self->public_site.detached();
#endif
                    if(foreign_detach && !read32(data.foreign_consumer)) InterlockedExchange(&data.foreign_reason,static_cast<LONG>(ForeignReason::detached));
                    // 0.3.1: a session with no subscription left (its diagnostics released, or the early-Unadvise pilot)
                    // owes no Unadvise, so it ends clean whatever the inventory says; only a session still subscribed
                    // retries an unknown inventory (up to 5 s) and abandons on a foreign or still unknown one.
                    bool subscribed=true;
#ifdef LG_RUNTIME_EARLY_UNADVISE
                    if(early_unadvised) subscribed=false;
#endif
#ifdef LG_RUNTIME_PRODUCT_RELEASE
                    if(released_diagnostics) subscribed=false;
#endif
                    auto last=Inventory::clear;
                    if(subscribed && !foreign_detach && !read32(data.foreign_consumer)) {
                        last=consumer_inventory(GetCurrentProcessId());
                        for(unsigned waited=0;last==Inventory::unknown && waited<teardown_retry_ms;waited+=teardown_retry_step_ms) {
                            Sleep(teardown_retry_step_ms); last=consumer_inventory(GetCurrentProcessId()); }
                    }
                    switch(teardown(subscribed,foreign_detach || read32(data.foreign_consumer),last)) {
                    case Teardown::abandon:
                        // Never invoke stale Unadvise against a possible new owner.
                        if(!read32(data.foreign_reason)) InterlockedExchange(&data.foreign_reason,static_cast<LONG>(last==Inventory::foreign ? ForeignReason::module : ForeignReason::unreadable));
                        InterlockedExchange(&data.error,HRESULT_FROM_WIN32(ERROR_BUSY));
                        InterlockedExchange(&data.abandoned,1); return;
                    case Teardown::unsubscribed:
                        if(!read32(data.error)) InterlockedExchange(&data.unsubscribed,1); return;
                    case Teardown::unadvise: break;
                    }
                    const auto result=self->service->UnadviseVisualTreeChange(self.get());
                    if(SUCCEEDED(result)) InterlockedExchange(&data.unsubscribed,1); else InterlockedExchange(&data.error,result);
                    } catch(...) { InterlockedExchange(&self->channel->data().error,to_hresult()); self->stop_requested=true; self->policies.revoke(); }
                } catch(...) {
                    // Apartment initialization failed before ownership moved.
                    if(keep_alive) { InterlockedExchange(&keep_alive->channel->data().error,to_hresult()); keep_alive->stop_requested=true; keep_alive->policies.revoke(); }
                }
            }).detach(); return S_OK;
        } catch(...) {
            const auto error=to_hresult(); public_site.detach();
            { std::lock_guard lock(dispatcher_mutex); stop_requested=true; }
            policies.revoke(); return error;
        }
    }
    HRESULT __stdcall GetSite(REFIID iid,void** value) noexcept override {
        try { return public_site.query(iid,value); } catch(...) { if(value) *value=nullptr; return to_hresult(); }
    }
    HRESULT __stdcall OnVisualTreeChange(ParentChildRelation relation,VisualElement element,VisualMutationType mutation) noexcept override {
#ifdef LG_RUNTIME_TREE_DUMP
        // Diagnostic: every added element of every island on this process, with its parent handle.
        if(mutation==Add) { wchar_t row[400]{}; swprintf_s(row,L"LiquidGlass element %llu parent=%llu %.150s #%.100s\n",static_cast<unsigned long long>(element.Handle),static_cast<unsigned long long>(relation.Parent),element.Type ? element.Type : L"",element.Name ? element.Name : L""); lg_tree::log_line(row); }
#else
        (void)relation;
#endif
#ifdef LG_RUNTIME_OWNED_TEST
        OwnedCallbackLifetime callback;
#endif
        lg_diagnostics::VisualElementStrings strings(element);
#ifdef LG_RUNTIME_RELEASES_REFERENCES
        std::lock_guard diagnostics_lock(diagnostics_mutex);
        if(diagnostics_released) return S_OK;
#endif
#ifdef LG_RUNTIME_SUBSCRIBE_ONLY
        // Memory pilot: stay subscribed, never activate. The lookup variant
        // repeats only the production DesktopWindowXamlSource handle lookup.
        (void)mutation;
#ifdef LG_RUNTIME_SUBSCRIBE_LOOKUP
        try {
            if(stop_requested) return S_OK;
            if(mutation==Remove) { sources.remove(element.Handle); return S_OK; }
            if(mutation==Add && element.Type && std::wstring_view(element.Type)==L"Windows.UI.Xaml.Hosting.DesktopWindowXamlSource") {
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                sources.observe(element.Handle,value.try_as<lg_xaml_identity::Source>());
            }
        } catch(...) {}
#endif
        return S_OK;
#endif
        try {
            if(stop_requested) return S_OK;
            if(mutation==Remove) {
                sources.remove(element.Handle);
                { std::lock_guard lock(candidates_mutex); std::erase_if(candidates,[&](auto const& c){return c.handle==element.Handle;}); }
                if(element.Handle!=root_handle[0].load() && element.Handle!=root_handle[1].load()) return S_OK;
                UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
                if(target) target.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[self=get_strong(),handle=element.Handle] {
                    try {
                        for(unsigned i=0;i<2;++i) if(self->root_handle[i]==handle) self->root_handle[i]=0;
                        if(self->runtime) self->runtime->remove(handle);
                    } catch(...) { const HRESULT error=to_hresult(); lg_crash::note(L"root removal",error); InterlockedExchange(&self->channel->data().error,error); self->stop_requested=true; }
                });
                return S_OK;
            }
            if(mutation==Add && element.Type && std::wstring_view(element.Type)==L"Windows.UI.Xaml.Hosting.DesktopWindowXamlSource") {
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                sources.observe(element.Handle,value.try_as<lg_xaml_identity::Source>()); return S_OK;
            }
            if(mutation!=Add || !element.Name) return S_OK;
#ifdef LG_RUNTIME_OWNED_TEST
            const std::wstring_view name(element.Name);
            if(name!=L"LGSessionRoot0" && name!=L"LGSessionRoot1") return S_OK;
#else
            if(std::wstring_view(element.Name)!=L"RootGrid") return S_OK;
#endif
            com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
            auto root=value.try_as<Grid>(); if(!root || !root.Dispatcher().HasThreadAccess()) return S_OK;
#ifndef LG_RUNTIME_OWNED_TEST
            auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(root);
            if(!parent || get_class_name(parent)!=L"Taskbar.TaskbarFrame") return S_OK;
#endif
            { std::lock_guard lock(dispatcher_mutex); if(stop_requested) return S_OK;
                if(dispatcher && !dispatcher.HasThreadAccess()) return S_OK; // Unsupported separate UI thread stays inactive.
                dispatcher=root.Dispatcher(); }
            { std::lock_guard lock(candidates_mutex);
                std::erase_if(candidates,[&](auto const& c){return c.handle==element.Handle;});
                if(candidates.size()>=8) return S_OK;
                candidates.push_back({element.Handle,GetCurrentThreadId(),make_weak(root)}); }
            // Duplicate roots update discovery but must not enqueue another
            // activation that could run after the first UI cleanup completed.
            { std::lock_guard lock(dispatcher_mutex);
                if(stop_requested || !activation.queue()) return S_OK; }
            auto dispatch_failed=[self=get_strong()](HRESULT error) {
                InterlockedExchange(&self->channel->data().error,error);
                self->stop_requested=true; self->policies.revoke();
                // Never acknowledge executing/active UI work here. A delegate
                // delivered after rejection cannot pass enter() below.
                self->activation.reject_pending();
            };
            try {
                auto operation=root.Dispatcher().TryRunAsync(UI::Core::CoreDispatcherPriority::Normal,[self=get_strong()] {
                    if(!self->activation.enter()) return;
                    if(self->stop_requested) { self->activation.retire_ui(); return; }
                    try {
                        self->begin_ui(); self->activation.started();
                        if(self->stop_requested && self->runtime) self->runtime->stop();
                    } catch(...) { InterlockedExchange(&self->channel->data().error,to_hresult()); self->stop_requested=true;
                        self->policies.revoke();
                        try {
                            if(self->runtime) { self->runtime->stop(); self->runtime->tick();
                                if(self->runtime->state()==State::stopped) { self->stop_ui_callbacks(); self->runtime.reset(); arm_device_discard(); } }
                        } catch(...) { InterlockedExchange(&self->channel->data().error,to_hresult()); }
                        // If partial initialization still owns resources, keep
                        // UI ownership outstanding; never fabricate cleanup.
                        if(self->runtime) self->activation.started(); else self->activation.retire_ui();
                    }
                });
                operation.Completed([dispatch_failed](auto const& completed,Windows::Foundation::AsyncStatus status) {
                    try {
                        if(status!=Windows::Foundation::AsyncStatus::Completed || !completed.GetResults()) {
                            const HRESULT error=status==Windows::Foundation::AsyncStatus::Error ? static_cast<HRESULT>(completed.ErrorCode()) : E_ABORT;
                            dispatch_failed(FAILED(error) ? error : E_ABORT);
                        }
                    } catch(...) { dispatch_failed(to_hresult()); }
                });
            } catch(...) { dispatch_failed(to_hresult()); }
            return S_OK;
        } catch(...) { return S_OK; } // Unknown tree is not an admitted root.
    }
    HRESULT __stdcall OnElementStateChanged(InstanceHandle,VisualElementState,LPCWSTR) noexcept override {
#ifdef LG_RUNTIME_OWNED_TEST
        OwnedCallbackLifetime callback;
#endif
        return S_OK;
    }
};
struct Factory:implements<Factory,IClassFactory> {
    HRESULT __stdcall CreateInstance(IUnknown* outer,REFIID iid,void** value) noexcept override {
        if(!value) return E_POINTER; *value=nullptr; if(outer) return CLASS_E_NOAGGREGATION;
        try { return make_self<RuntimeTap>()->QueryInterface(iid,value); } catch(...) { return to_hresult(); }
    }
    HRESULT __stdcall LockServer(BOOL) noexcept override { return S_OK; }
};
#ifdef LG_RUNTIME_LOCATOR
// Experiment: a second, short-lived diagnostics connection made after the main TAP released its
// references. It subscribes, notes the islands it is shown, then unadvises and releases every
// reference. Results go to %TEMP%\LiquidGlass-tree.txt.
#include "tree_dump.hpp"
#ifdef LG_RUNTIME_INPUT_SURVEY
#include <winrt/Windows.UI.Xaml.Shapes.h>
#endif
struct LocatorTap:implements<LocatorTap,IObjectWithSite,IVisualTreeServiceCallback2> {
    com_ptr<IXamlDiagnostics> diagnostics; com_ptr<IVisualTreeService3> service; com_ptr<IUnknown> site_;
    std::mutex mutex; bool released{}; unsigned islands{},elements{},overflow{},taskview{},usable{};
#ifdef LG_RUNTIME_INPUT_SURVEY
    unsigned input_elements{}; bool input_dump_queued{};
    // The switcher's laid-out tree: type, name, box, background and corners (no text is read).
    static void input_dump(UI::Xaml::DependencyObject const& at,UI::Xaml::UIElement const& origin,int depth,unsigned& budget) {
        if(!at || !budget || depth>40) return; --budget;
        std::wstring line=L"LiquidGlass input tree "+std::to_wstring(depth)+L" "+std::wstring(get_class_name(at));
        if(auto fe=at.try_as<UI::Xaml::FrameworkElement>()) {
            if(!fe.Name().empty()) line+=L" #"+std::wstring(fe.Name());
            try { const auto p=fe.TransformToVisual(origin).TransformPoint({0,0}); wchar_t box[96]; swprintf_s(box,L" @%.1f,%.1f %.1fx%.1f",p.X,p.Y,fe.ActualWidth(),fe.ActualHeight()); line+=box; } catch(...) { line+=L" @?"; }
            if(fe.Visibility()!=UI::Xaml::Visibility::Visible) line+=L" hidden";
            if(fe.Opacity()<1) { wchar_t o[32]; swprintf_s(o,L" opacity=%.2f",fe.Opacity()); line+=o; }
        }
        auto brush=[](UI::Xaml::Media::Brush const& b) -> std::wstring { if(!b) return L"none"; std::wstring t(get_class_name(b));
            if(auto solid=b.try_as<UI::Xaml::Media::SolidColorBrush>()) { const auto c=solid.Color(); wchar_t h[16]; swprintf_s(h,L" #%02X%02X%02X%02X",c.A,c.R,c.G,c.B); t+=h; } return t; };
        auto corners=[](UI::Xaml::CornerRadius const& r){ wchar_t c[64]; swprintf_s(c,L" corners %.1f,%.1f,%.1f,%.1f",r.TopLeft,r.TopRight,r.BottomRight,r.BottomLeft); return std::wstring(c); };
        if(auto b=at.try_as<UI::Xaml::Controls::Border>()) line+=L" bg="+brush(b.Background())+corners(b.CornerRadius());
        else if(auto g=at.try_as<UI::Xaml::Controls::Grid>()) line+=L" bg="+brush(g.Background())+corners(g.CornerRadius());
        else if(auto c=at.try_as<UI::Xaml::Controls::ContentPresenter>()) line+=L" bg="+brush(c.Background())+corners(c.CornerRadius());
        else if(auto ct=at.try_as<UI::Xaml::Controls::Control>()) line+=L" bg="+brush(ct.Background())+corners(ct.CornerRadius());
        else if(auto sh=at.try_as<UI::Xaml::Shapes::Shape>()) line+=L" fill="+brush(sh.Fill());
        line+=L"\n"; lg_tree::log_line(line);
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        for(int i=0;i<count && budget;++i) input_dump(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),origin,depth+1,budget);
    }
#endif
    HRESULT __stdcall SetSite(IUnknown* site) noexcept override {
        try {
            if(!site) { std::lock_guard lock(mutex); released=true; service=nullptr; diagnostics=nullptr; site_=nullptr; return S_OK; }
            site_.copy_from(site);
            check_hresult(site->QueryInterface(__uuidof(IXamlDiagnostics),diagnostics.put_void()));
            check_hresult(site->QueryInterface(__uuidof(IVisualTreeService3),service.put_void()));
            // No exception leaves this thread: one that did would end Explorer through std::terminate
            // (2026-11-25 00:32 and 11-16 03:11, abort in ucrtbase.dll, each as a flyout's locator
            // ran; the cause is not proven). A failure lets the connection go and frees the locator.
            std::thread([keep=get_strong()]() mutable {
              try {
                WorkerApartment apartment; auto self=std::move(keep);
                try {
                const auto advise=self->service->AdviseVisualTreeChange(self.get());
                // Advised, every island made or taken down anywhere in Explorer passes through
                // XAML's diagnostics; Explorer's crashes in Windows.UI.Xaml.dll (seven, 2026-11-16
                // to 11-20) all came in sessions with these connections. So the connection ends as
                // soon as what it was asked for is found (at least 100 ms), and at 1.5 s otherwise.
                int waited{};
#ifdef LG_RUNTIME_FLYOUTS
                for(;waited<1500;waited+=25) { if(waited>=100 && lg_flyout::registry.hit) break; Sleep(25); }
#else
                Sleep(1500); waited=1500;
#endif
                HRESULT unadvise=E_FAIL;
                if(SUCCEEDED(advise)) unadvise=self->service->UnadviseVisualTreeChange(self.get());
                { std::lock_guard lock(self->mutex); self->released=true; self->service=nullptr; self->diagnostics=nullptr; self->site_=nullptr; }
                wchar_t row[260]{}; swprintf_s(row,L"LiquidGlass locator done advise=0x%08X unadvise=0x%08X after %d ms islands=%u elements=%u overflow=%u taskview=%u usable=%u\n",
                    unsigned(advise),unsigned(unadvise),waited,self->islands,self->elements,self->overflow,self->taskview,self->usable);
#ifdef LG_RUNTIME_INPUT_SURVEY
                { wchar_t more[80]{}; swprintf_s(more,L"LiquidGlass locator input elements=%u\n",self->input_elements); lg_tree::log_line(more); }
#endif
                lg_tree::log_line(row);
#ifdef LG_RUNTIME_FLYOUTS
                lg_flyout::registry.busy=false;
#endif
                } catch(...) {
                    // Failed with the apartment up: the connection let go here, before it goes.
                    try { std::lock_guard lock(self->mutex); self->released=true; self->service=nullptr; self->diagnostics=nullptr; self->site_=nullptr; } catch(...) {}
                    throw;
                }
              } catch(...) {
                  try { lg_tree::log_line(L"LiquidGlass locator thread failed: the connection let go\n"); } catch(...) {}
#ifdef LG_RUNTIME_FLYOUTS
                  lg_flyout::registry.busy=false;
#endif
              }
            }).detach();
            return S_OK;
        } catch(...) { return to_hresult(); }
    }
    HRESULT __stdcall GetSite(REFIID iid,void** value) noexcept override {
        if(!value) return E_POINTER; *value=nullptr; std::lock_guard lock(mutex);
        return site_ ? site_->QueryInterface(iid,value) : E_FAIL;
    }
    HRESULT __stdcall OnVisualTreeChange(ParentChildRelation relation,VisualElement element,VisualMutationType mutation) noexcept override {
        lg_diagnostics::VisualElementStrings strings(element);
        try {
            std::lock_guard lock(mutex); if(released || mutation!=Add) return S_OK;
            ++elements; (void)relation;
#ifdef LG_RUNTIME_INPUT_SURVEY
            // The switcher's thread: each element as it is reported, and once, 400 ms later, its
            // laid-out tree (from the island's root), with the thread's application and resources.
            if(const DWORD input=lg_flyout::input_thread.load(); input && GetCurrentThreadId()==input) {
                ++input_elements;
                if(input_elements<=600) { wchar_t row[420]{}; swprintf_s(row,L"LiquidGlass input element %llu parent=%llu %.150s #%.100s\n",static_cast<unsigned long long>(element.Handle),
                    static_cast<unsigned long long>(relation.Parent),element.Type ? element.Type : L"",element.Name ? element.Name : L""); lg_tree::log_line(row); }
                if(input_elements==1) {
                    try { auto app=UI::Xaml::Application::Current(); auto res=app ? app.Resources() : nullptr;
                        wchar_t row[200]{}; swprintf_s(row,L"LiquidGlass input thread %lu application=%p resources=%p\n",GetCurrentThreadId(),get_abi(app),get_abi(res)); lg_tree::log_line(row); }
                    catch(...) { lg_tree::log_line(L"LiquidGlass input thread: no application\n"); }
                }
                if(!input_dump_queued) {
                    com_ptr<::IInspectable> value;
                    if(SUCCEEDED(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()))) if(auto fe=value.try_as<UI::Xaml::FrameworkElement>()) {
                        input_dump_queued=true; auto weak=make_weak(fe); auto target=fe.Dispatcher();
                        winrt::Windows::System::Threading::ThreadPoolTimer::CreateTimer([weak,target](auto const&) {
                            try { target.RunAsync(UI::Core::CoreDispatcherPriority::Low,[weak]{ try { if(auto e=weak.get()) if(auto root=e.XamlRoot()) if(auto content=root.Content()) {
                                wchar_t row[160]{}; swprintf_s(row,L"LiquidGlass input island %.0fx%.0f scale %.2f, its tree:\n",root.Size().Width,root.Size().Height,root.RasterizationScale()); lg_tree::log_line(row);
                                unsigned budget=900; input_dump(content,content,0,budget); // Snap Assist's thumbnails (M5 S3)
                                // A windowed popup's content (the Win+X menu, M5 S2) is not under the root.
                                auto popups=UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root);
                                wchar_t head[80]{}; swprintf_s(head,L"LiquidGlass input open popups: %u\n",popups.Size()); lg_tree::log_line(head);
                                for(auto const& popup:popups) if(auto child=popup.Child()) { unsigned more=400; input_dump(child,child,0,more); } } } catch(...) { lg_tree::log_line(L"LiquidGlass input tree failed\n"); } }); } catch(...) {}
                        },std::chrono::milliseconds(400));
                    }
                }
            }
#endif
            const std::wstring_view type(element.Type ? element.Type : L""),name(element.Name ? element.Name : L"");
            if(type==L"Windows.UI.Xaml.Hosting.DesktopWindowXamlSource") ++islands;
            if(name==L"TaskViewTimelineRoot") ++taskview;
            if(name==L"AltTabRoot" || name==L"TaskViewTimelineRoot" || name==L"SnapAssistRoot") {
                // Alt+Tab, Task View and Snap Assist (M5 S3) live on another UI thread than the taskbar.
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                auto fe=value.try_as<UI::Xaml::FrameworkElement>(); const bool here=fe && fe.Dispatcher().HasThreadAccess();
                wchar_t row[200]{}; swprintf_s(row,L"LiquidGlass locator switcher root %s tid=%lu thread_access=%d loaded=%d size=%.0fx%.0f\n",element.Name,GetCurrentThreadId(),int(here),
                    here ? int(fe.IsLoaded()) : -1,here ? fe.ActualWidth() : -1.0,here ? fe.ActualHeight() : -1.0);
                lg_tree::log_line(row);
#ifdef LG_RUNTIME_FLYOUTS
                if(here) { lg_runtime::SwitcherHost::instance().learn(fe); lg_flyout::located(lg_flyout::Want::switcher); }
#endif
            }
            if(name==L"GridElement") {
                // The desktops list shown by the Task View button's hover: the grid of a
                // VirtualDesktopBarElement that is not inside Task View (whose bar has the same parts).
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                if(auto grid=value.try_as<Grid>(); grid && grid.Dispatcher().HasThreadAccess()) {
                    auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(grid); bool bar=parent && std::wstring_view(get_class_name(parent)).ends_with(L"VirtualDesktopBarElement");
                    for(int level=0;bar && parent && level<24;++level) {
                        if(auto fe=parent.try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==L"TaskViewTimelineRoot") bar=false;
                        parent=UI::Xaml::Media::VisualTreeHelper::GetParent(parent);
                    }
#ifdef LG_RUNTIME_FLYOUTS
                    if(bar) { lg_runtime::SwitcherHost::instance().learn_bar(grid); lg_flyout::located(lg_flyout::Want::bar); }
#endif
                }
            }
            if(name==L"HoverFlyoutGrid") {
                // The taskbar's window preview. Its content is rebuilt per showing; the manager
                // walks up from this grid to the island root, which stays.
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                if(auto grid=value.try_as<Grid>()) {
                    const bool here=grid.Dispatcher().HasThreadAccess();
                    wchar_t row[120]{}; swprintf_s(row,L"LiquidGlass locator preview grid thread_access=%d\n",int(here)); lg_tree::log_line(row);
#ifdef LG_RUNTIME_FLYOUTS
                    if(here) { { std::lock_guard found(lg_flyout::registry.mutex); lg_flyout::registry.preview=make_weak(grid); lg_flyout::registry.preview_found=true; } lg_flyout::located(lg_flyout::Want::preview); }
#endif
                }
            }
            if(name==L"ConfirmatorMainGrid") {
                // The volume OSD's card (M5 S2), on the OSD's own thread.
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                if(auto grid=value.try_as<Grid>()) {
                    const bool here=grid.Dispatcher().HasThreadAccess();
                    wchar_t row[120]{}; swprintf_s(row,L"LiquidGlass locator osd card tid=%lu thread_access=%d\n",GetCurrentThreadId(),int(here)); lg_tree::log_line(row);
#ifdef LG_RUNTIME_FLYOUTS
                    if(here) { lg_osd::learn(grid); lg_flyout::located(lg_flyout::Want::osd); }
#endif
                }
            }
            if(name==L"SnapPickerBorder") {
                // Snap layouts' card (M5 S3), on Snap layouts' own thread.
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                if(auto border=value.try_as<UI::Xaml::Controls::Border>()) {
                    const bool here=border.Dispatcher().HasThreadAccess();
                    wchar_t row[120]{}; swprintf_s(row,L"LiquidGlass locator snap layouts card tid=%lu thread_access=%d\n",GetCurrentThreadId(),int(here)); lg_tree::log_line(row);
#ifdef LG_RUNTIME_FLYOUTS
                    if(here) { lg_snap::learn(border); lg_flyout::located(lg_flyout::Want::layouts); }
#endif
                }
            }
            if(name==L"OverflowRootGrid") {
                ++overflow;
                com_ptr<::IInspectable> value; check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,value.put()));
                if(auto grid=value.try_as<Grid>()) {
                    const bool here=grid.Dispatcher().HasThreadAccess(); ++usable;
                    wchar_t row[200]{}; swprintf_s(row,L"LiquidGlass locator overflow root thread_access=%d size=%.0fx%.0f children=%u\n",
                        int(here),here ? grid.ActualWidth() : -1.0,here ? grid.ActualHeight() : -1.0,here ? grid.Children().Size() : 0U);
                    lg_tree::log_line(row);
#ifdef LG_RUNTIME_FLYOUTS
                    if(here) { { std::lock_guard found(lg_flyout::registry.mutex); lg_flyout::registry.overflow=make_weak(grid); lg_flyout::registry.found=true; } lg_flyout::located(lg_flyout::Want::overflow); }
#endif
                }
            }
        } catch(...) {}
        return S_OK;
    }
    HRESULT __stdcall OnElementStateChanged(InstanceHandle,VisualElementState,LPCWSTR) noexcept override { return S_OK; }
};
struct LocatorFactory:implements<LocatorFactory,IClassFactory> {
    HRESULT __stdcall CreateInstance(IUnknown* outer,REFIID iid,void** value) noexcept override {
        if(!value) return E_POINTER; *value=nullptr; if(outer) return CLASS_E_NOAGGREGATION;
        try { return make_self<LocatorTap>()->QueryInterface(iid,value); } catch(...) { return to_hresult(); }
    }
    HRESULT __stdcall LockServer(BOOL) noexcept override { return S_OK; }
};
#endif
extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID id,REFIID iid,void** value) {
    if(!value) return E_POINTER; *value=nullptr;
#ifdef LG_RUNTIME_LOCATOR
    if(id==locator_clsid) { try { return make_self<LocatorFactory>()->QueryInterface(iid,value); } catch(...) { return to_hresult(); } }
#endif
    if(id!=runtime_clsid) return CLASS_E_CLASSNOTAVAILABLE;
    try { return make_self<Factory>()->QueryInterface(iid,value); } catch(...) { return to_hresult(); }
}
extern "C" HRESULT __stdcall DllCanUnloadNow() { return S_FALSE; }
