#pragma once
#include <intrin.h>
#include <wtsapi32.h>
#include <dwmapi.h>
#include "capture_watch.hpp"
#include "control_channel.hpp"
#include "tick_census.hpp"
#include "taskbar_surface.hpp"
#ifdef LG_RUNTIME_FLYOUTS
#include "flyout_surface.hpp"
#include "menu_surface.hpp"
#include "osd_surface.hpp"
#include "snap_surface.hpp"
#include "tooltip_surface.hpp"
#include "explorer_surfaces.hpp"
#include "winui3_menu_surface.hpp"
#include "winui3_tip_surface.hpp"
#include "winui3_chrome_surface.hpp"
#endif
#include "device_bank.hpp"
#include "native_counters.hpp"
#include <atomic>

namespace lg_runtime {
class Runtime {
    Channel& channel_;
    Policies& policies_;
    std::array<RootBinding,2> bindings_;
    std::array<RevealGate,2> reveal_;
    // Without a visibility binding, a layout/DPI suspension rebuilds the glass
    // after this settle time, so the new surface sees the final geometry.
    std::array<ULONGLONG,2> relayout_until_{};
    static constexpr ULONGLONG relayout_settle_ms=500;
    // Declared before Session so surfaces retire before bank ownership releases.
    // Each slot is isolated; capture pools and graphs still close on disable.
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
    item_cache_test::RuntimeOwner item_cache_owner_;
#endif
    DeviceLease devices_;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
#ifndef LG_RUNTIME_PRODUCTION_ITEM_PROBE
    CaptureItemCache item_cache_{item_cache_owner_.policy==2};
#else
    CaptureItemCache item_cache_;
#endif
#else
    CaptureItemCache item_cache_;
#endif
    bool items_released_{};
    Session session_;
#ifdef LG_RUNTIME_FLYOUTS
    // Both use device and item-cache slot 1 (unused without a second display).
    FlyoutManager flyouts_{lg_flyout::Kind::overflow},previews_{lg_flyout::Kind::preview};
    SwitcherBridge switcher_; // Alt+Tab, on its own thread with its own device.
    lg_menu::Manager menus_; // The Win+X menu (M5 S2), on this thread with its own device.
    lg_osd::Bridge osd_; // The volume OSD (M5 S2): allowed, and its first locator request.
    lg_snap::Bridge snap_; // Snap layouts (M5 S3): allowed, and its first locator request.
    lg_tip::Manager tips_; // The taskbar's tooltips (M5 S4), on this thread with its own device.
    // M5 S5: each of the five above a family with its own switch, module pins and fault count.
    lg_surfaces::Gate surfaces_;
    static LONG faulted_families() {
        using namespace lg_surfaces; LONG bits=0;
        if(lg_menu::faults>=5) bits|=bit(winx); if(lg_osd::faults>=5) bits|=bit(osd); if(lg_snap::faults>=5) bits|=bit(layouts);
        if(SwitcherHost::snap_faults>=SwitcherHost::snap_fault_limit) bits|=bit(snapassist); if(lg_tip::faults>=5) bits|=bit(tooltips);
        if(lg_wmenu::faults>=lg_wmenu::fault_limit) bits|=bit(context_menus);
        if(lg_wtip::faults>=lg_wtip::fault_limit) bits|=bit(explorer_tips);
        if(lg_wchrome::faults>=lg_wchrome::fault_limit) bits|=bit(explorer_windows);
        return bits;
    }
    // A family switched on again starts its fault count anew.
    static void forgive(LONG back) {
        using namespace lg_surfaces;
        if(back&bit(winx)) lg_menu::faults=0; if(back&bit(osd)) lg_osd::faults=0; if(back&bit(layouts)) lg_snap::faults=0;
        if(back&bit(snapassist)) SwitcherHost::snap_faults=0; if(back&bit(tooltips)) lg_tip::faults=0;
        if(back&bit(context_menus)) lg_wmenu::faults=0;
        if(back&bit(explorer_tips)) lg_wtip::faults=0;
        if(back&bit(explorer_windows)) lg_wchrome::faults=0;
    }
#ifdef LG_RUNTIME_INPUT_SURVEY
    lg_tip::Survey tip_survey_; // The taskbar's tooltips (M5 S4 survey).
#endif
#endif
    uint64_t revision_{},style_revision_{};
    // Quality profile: the style as requested, the cap in force (0: the session's own), and the
    // inputs that are read every two seconds (battery, display refresh).
    lg_style::GlassStyle requested_style_{}; unsigned profile_fps_{}; lg_style::Quality active_quality_{lg_style::Quality::custom};
    bool on_battery_{}; unsigned display_refresh_{60}; ULONGLONG environment_read_{}; bool style_known_{};
    // Whether the taskbar's display is on a virtual adapter (backdrop automatic), and the display
    // device it was read for: the adapters are enumerated again only when that device changes.
    bool display_virtual_{}; wchar_t display_device_[32]{};
    // The other reasons for the still backdrop (2026-11-21), read with the rest every 2 s: a
    // remote desktop session or remote control, and another application capturing the screen.
    bool remote_session_{},screen_capture_{};
    // A full-screen window in front on the taskbar's monitor (a game, a video), read every 250 ms
    // (2026-11-22: preserve the game's G-Sync). The live backdrop captures the
    // whole monitor continuously, which makes Windows compose every frame and so takes away the
    // game's own flip path that windowed G-Sync works through. While such a window is in front the
    // surfaces use the still backdrop: the capture ends and nothing is presented while nothing
    // changes. The taskbar is covered then anyway. Shell windows do not count: the desktop, the
    // taskbars, Start's and Search's full-screen windows, Task View.
    // 2026-12-12: the taskbar on that monitor draws nothing while covered (TaskbarSurface::covering): a taskbar
    // button flashing under CS2 had it draw 4 frames a second, each one composed by DWM as well. The check runs again
    // at once when another window comes to the front, so the taskbar is drawn the tick it is uncovered and the
    // capture ends the tick a game takes the front (it took up to 250 ms, composed frames for the game).
    bool fullscreen_{}; ULONGLONG fullscreen_read_{}; HWND front_seen_{};
    // The monitor of the full-screen window in front, or an empty rectangle.
    static RECT fullscreen_in_front() {
        const HWND front=GetForegroundWindow(); if(!front || !IsWindowVisible(front) || IsIconic(front)) return {};
        wchar_t cls[96]{}; GetClassNameW(front,cls,96);
        for(auto shell:{L"Progman",L"WorkerW",L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd",L"XamlExplorerHostIslandWindow",
                        L"Windows.UI.Core.CoreWindow",L"MultitaskingViewFrame",L"ForegroundStaging",L"TaskListThumbnailWnd"})
            if(wcscmp(cls,shell)==0) return {};
        BOOL cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(front,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return {};
        const HMONITOR monitor=MonitorFromWindow(FindWindowW(L"Shell_TrayWnd",nullptr),MONITOR_DEFAULTTOPRIMARY);
        if(MonitorFromWindow(front,MONITOR_DEFAULTTONULL)!=monitor) return {};
        MONITORINFO info{}; info.cbSize=sizeof(info); RECT r{};
        if(!GetMonitorInfoW(monitor,&info) || !GetWindowRect(front,&r)) return {};
        const bool covers=r.left<=info.rcMonitor.left && r.top<=info.rcMonitor.top && r.right>=info.rcMonitor.right && r.bottom>=info.rcMonitor.bottom;
        return covers ? info.rcMonitor : RECT{};
    }
    void read_fullscreen() {
        const auto now=GetTickCount64(); const HWND front=GetForegroundWindow();
        if(front==front_seen_ && fullscreen_read_ && now-fullscreen_read_<250) return;
        front_seen_=front; fullscreen_read_=now;
        const RECT covering=fullscreen_in_front(); const bool in_front=!IsRectEmpty(&covering);
        if(in_front!=fullscreen_) OutputDebugStringW(in_front ? L"LiquidGlass full-screen window in front: still backdrop\n" : L"LiquidGlass full-screen window gone: backdrop as requested\n");
        fullscreen_=in_front;
#ifdef LG_RUNTIME_QUIET
        TaskbarSurface::covering=covering;
#endif
    }
    uint64_t tick_count_{},tick_cycles_{},cycle_rate_{},rate_tsc_{}; LARGE_INTEGER rate_clock_{};
    Settings effective_settings() const { auto value=session_.settings(); if(profile_fps_ && frame_rate_allowed(profile_fps_)) value.frames_per_second=profile_fps_; return value; }
    void read_environment() {
        // Not under a full-screen window (2026-12-12): nothing is drawn then and the backdrop is still whatever these say,
        // while the screen capture check walks the processes and a local streaming detector may read the GPU's
        // performance counters, a query known to hold up a game's frames. Read again as soon as the window goes.
        if(fullscreen_) { environment_read_=0; return; }
        const auto now=GetTickCount64(); if(environment_read_ && now-environment_read_<2000) return; environment_read_=now;
        SYSTEM_POWER_STATUS power{}; on_battery_=GetSystemPowerStatus(&power) && power.ACLineStatus==0;
        DEVMODEW mode{}; mode.dmSize=sizeof(mode);
        if(EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&mode) && mode.dmDisplayFrequency>=24 && mode.dmDisplayFrequency<=1000) display_refresh_=mode.dmDisplayFrequency;
        const auto monitor=MonitorFromWindow(FindWindowW(L"Shell_TrayWnd",nullptr),MONITOR_DEFAULTTOPRIMARY);
        MONITORINFOEXW info{}; info.cbSize=sizeof(info);
        if(GetMonitorInfoW(monitor,&info) && wcscmp(info.szDevice,display_device_)!=0) {
            display_virtual_=lg_live::virtual_display(monitor); wcsncpy_s(display_device_,info.szDevice,_TRUNCATE);
        }
        remote_session_=GetSystemMetrics(SM_REMOTESESSION)!=0 || GetSystemMetrics(SM_REMOTECONTROL)!=0;
        screen_capture_=false;
        if(requested_style_.backdrop==lg_style::Backdrop::automatic) {
            screen_capture_=lg_capture::watch().poll(requested_style_.backdrop_recording);
#if defined(LG_RUNTIME_LOCAL_DETECTORS)
            // A remote streaming host found by the local detectors counts as a remote session
            // (capture_watch.hpp).
            remote_session_=remote_session_ || lg_capture::watch().streaming();
#endif
        }
    }
    // Resolves the requested style to the one the surfaces see, and the frame cap.
    void resolve_quality() {
        read_fullscreen(); // first: the environment is not read under a full-screen window
        read_environment();
        const auto quality=lg_style::active_quality(requested_style_,on_battery_);
        const unsigned cap=lg_style::quality_frame_cap(quality,display_refresh_);
        auto resolved=lg_style::with_quality(requested_style_,quality);
        if(resolved.backdrop==lg_style::Backdrop::automatic)
            resolved.backdrop=display_virtual_ || remote_session_ || screen_capture_ ? lg_style::Backdrop::still : lg_style::Backdrop::live;
        // Whatever is requested: no live capture under a full-screen window (a game's G-Sync).
        if(fullscreen_) resolved.backdrop=lg_style::Backdrop::still;
        if(!style_known_ || memcmp(&resolved,&TaskbarSurface::style,sizeof(resolved))!=0) { TaskbarSurface::style=resolved; ++TaskbarSurface::style_generation; style_known_=true; }
        profile_fps_=cap; active_quality_=quality;
    }
    // The session's lock state, read once a second. On each unlock the still picture is taken
    // again (2026-11-21): a picture taken before
    // or during the lock (the lock screen, a remote connection that switched the display) would
    // otherwise stay behind the taskbar until the next session.
    bool locked_{}; ULONGLONG lock_read_{}; LONG unlocks_{};
    void read_lock() {
        const auto now=GetTickCount64(); if(lock_read_ && now-lock_read_<1000) return; lock_read_=now;
        WTSINFOEXW* info{}; DWORD bytes{};
        if(!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfoEx,reinterpret_cast<LPWSTR*>(&info),&bytes) || !info) return;
        const LONG flags=info->Level==1 ? info->Data.WTSInfoExLevel1.SessionFlags : -1; WTSFreeMemory(info);
        // Windows 10 and 11: WTS_SESSIONSTATE_LOCK 0, WTS_SESSIONSTATE_UNLOCK 1 (reversed only on Windows 7).
        if(flags==WTS_SESSIONSTATE_LOCK) { if(!locked_) OutputDebugStringW(L"LiquidGlass session locked\n"); locked_=true; }
        else if(flags==WTS_SESSIONSTATE_UNLOCK && locked_) { locked_=false; ++unlocks_; OutputDebugStringW(L"LiquidGlass session unlocked: still picture to be taken again\n"); }
    }
    ULONGLONG incomplete_since_{};
    bool stopped_{};
    bool devices_released_{};
#ifdef LG_RUNTIME_PROFILE
    ULONGLONG profile_published_{};
    void publish_profile() {
        const auto now=GetTickCount64();
        if(now-profile_published_<1000 && state()!=State::stopped) return;
        profile_published_=now;
        std::array<LONG64,profile_words> words{}; words[0]=1;
        for(unsigned slot=0;slot<2;++slot) if(counters[slot]->timing) {
            auto& timing=*counters[slot]->timing; unsigned index=1+slot*profile_stride;
            for(const auto& metric:timing.metrics) {
                const auto s=metric.summary();
                for(auto v:{s.count,s.p50_us,s.p95_us,s.p99_us,s.max_us,s.overflow,s.invalid,s.negative_max_us}) words[index++]=LONG64(v);
            }
            for(auto v:{timing.attempts,timing.presented,timing.busy,timing.query_init_failed}) words[index++]=LONG64(v);
            for(const auto& s:timing.query_stats)
                for(auto v:{s.submitted,s.pending,s.resolved_valid,s.disjoint,s.failed,s.dropped}) words[index++]=LONG64(v);
        }
#ifdef LG_RUNTIME_HIGH_REFRESH
        unsigned index=timing_words;
        for(auto v:dispatch) words[index++]=LONG64(v);
        for(unsigned slot=0;slot<2;++slot) {
            const auto schedule=counters[slot]->timing ? counters[slot]->timing->schedule.words()
                : std::array<uint64_t,schedule_names.size()>{};
            for(auto v:schedule) words[index++]=LONG64(v);
        }
#ifdef LG_RUNTIME_CREDIT_NATIVE
        for(unsigned slot=0;slot<2;++slot) {
            const auto& t=counters[slot]->timing;
            const auto credit=t ? credit_profile_words(t->generation,t->finished,t->credit) : CreditProfileWords{};
            for(auto v:credit) words[index++]=LONG64(v);
        }
#endif
#endif
        auto& data=channel_.data(); InterlockedIncrement64(&data.profile_revision);
        for(unsigned i=0;i<profile_words;++i) InterlockedExchange64(&data.profile[i],words[i]);
        InterlockedIncrement64(&data.profile_revision);
    }
#endif
public:
#if defined(LG_RUNTIME_HIGH_REFRESH) && defined(LG_RUNTIME_PROFILE)
    // Session totals, unlike the per-generation surface counters.
    std::array<uint64_t,dispatch_names.size()> dispatch{};
    void callbacks_detached() { dispatch[3]=1; profile_published_=0; publish_profile(); }
#endif
    std::array<unsigned,2> device_creations{};
    std::array<std::shared_ptr<Counters>,2> counters{std::make_shared<Counters>(),std::make_shared<Counters>()};
    // Test access is valid only while its slot remains active.
    std::array<TaskbarSurface*,2> surfaces{};
    Runtime(Channel& channel,Policies& policies,DeviceBank* bank=nullptr):channel_(channel),policies_(policies),devices_(bank),session_([this](unsigned slot,Grid const& root) {
        if(bindings_[slot].root!=root) throw winrt::hresult_error(E_FAIL,L"runtime binding generation");
        bool created{}; auto& device=devices_.device(slot,created);
        if(created) {item_cache_.invalidate(slot); ++device_creations[slot];}
        auto surface=std::make_unique<TaskbarSurface>(bindings_[slot],[this]{return effective_settings();},counters[slot],device,item_cache_,slot);
        surface->start(policies_); surfaces[slot]=surface.get(); return surface;
    }) {
        // The DLL stays loaded in Explorer across sessions (relaunch): per-session evidence starts clean.
        lg_session::first_fault_text[0]=0; TaskbarSurface::relayouts=0; TaskbarSurface::backdrop_swaps=0; TaskbarSurface::still_retakes=0;
        native_counts::start_runtime(); if(capture_item_reuse_policy())native_counts::add(native_counts::reuse_runtimes);
        // Windows' answer about the capture frame, asked before the first capture (once per Explorer).
        lg_live::request_borderless(); }
    void bind(unsigned slot,uint64_t handle,RootBinding binding) {
        if(slot>=2 || stopped_) return;
        reveal_[slot].reset();
        bindings_[slot]=std::move(binding); session_.controller().bind(slot,handle,bindings_[slot].root);
    }
    void remove(uint64_t handle) { session_.controller().remove(handle); }
    State state(unsigned slot=0) const {
        if(session_.state(slot)==State::stopped && (!items_released_ || !devices_released_)) return State::stopping;
        return session_.state(slot);
    }
    Session& session() { return session_; }
    void stop() { if(!stopped_) { stopped_=true; policies_.revoke(); } session_.stop(); }
#ifdef LG_RUNTIME_INPUT_HOOK
    // A session that ends without its stopped tick (a fault in the tick) still takes the switcher's
    // hook out; switchers still shown give everything back at their next tick.
    ~Runtime() { lg_input::stop(); lg_osd::allowed=false; lg_snap::allowed=false; }
#endif
    // Tick gate (quality profiles only). The dispatch calls arrive on every Rendering event
    // (display refresh) and every 4 ms from the fallback timer, about 358 a second at 240 Hz,
    // and each tick validates the taskbar tree. A cap of N needs no more than 2N ticks a
    // second. Timer calls are held while Rendering events arrive at least that often, so the
    // ticks stay on display frames.
    long long gate_last_{},gate_rendering_{},gate_period_{}; unsigned ticks_held_{};
    // Quiet dispatch (2026-12-06): whether the coming ticks are needed on every display frame. Yes while a taskbar draws
    // or soon may (TaskbarSurface::last_busy, its last busy tick under half a second ago), a capture of the process
    // waits for frames (lg_live::want_frames: the taskbar's kicks bring them), or a flyout, a preview, a menu, a tooltip
    // or the switcher is up; otherwise the dispatch may drop the per-frame Rendering event.
    bool wants_frames() const {
#ifdef LG_RUNTIME_QUIET
        if(stopped_) return true;
        if(GetTickCount64()-TaskbarSurface::last_busy<500 || lg_live::frames_wanted()) return true;
#ifdef LG_RUNTIME_FLYOUTS
        if(!flyouts_.closed() || !previews_.closed() || !menus_.closed() || !tips_.closed() || SwitcherHost::active || SwitcherHost::busy) return true;
#endif
        return false;
#else
        return true;
#endif
    }
    bool due(bool from_rendering) {
        if(requested_style_.quality==lg_style::Quality::custom || !profile_fps_ || stopped_) return true;
        LARGE_INTEGER clock{},frequency{}; QueryPerformanceCounter(&clock); QueryPerformanceFrequency(&frequency);
        const long long now=clock.QuadPart,second=frequency.QuadPart,spacing=second/(2LL*profile_fps_);
        if(from_rendering) { if(gate_rendering_) gate_period_=now-gate_rendering_; gate_rendering_=now; }
        const bool rendering_alive=gate_rendering_ && now-gate_rendering_<second/20;
        bool pass=now-gate_last_>=spacing-second/1000;
        if(pass && !from_rendering && rendering_alive && gate_period_ && gate_period_<=spacing+second/1000) pass=false;
        if(pass) gate_last_=now; else { ++ticks_held_; InterlockedExchange(&channel_.data().ticks_held,LONG(ticks_held_)); }
        return pass;
    }
    void tick() {
        ULONG64 cycles_before{}; QueryThreadCycleTime(GetCurrentThread(),&cycles_before);
        { lg_census::Scope part(lg_census::whole); tick_body(); }
        ULONG64 cycles_after{}; QueryThreadCycleTime(GetCurrentThread(),&cycles_after);
#ifdef LG_RUNTIME_TICK_CENSUS
        census_log(cycles_after);
#endif
        ++tick_count_; tick_cycles_+=cycles_after-cycles_before;
        // The cycle counter's rate, measured against the performance counter over at least a second.
        LARGE_INTEGER clock{},frequency{}; QueryPerformanceCounter(&clock); QueryPerformanceFrequency(&frequency);
        if(!rate_clock_.QuadPart) { rate_clock_=clock; rate_tsc_=__rdtsc(); }
        else if(clock.QuadPart-rate_clock_.QuadPart>=frequency.QuadPart) {
            const auto tsc=__rdtsc(); cycle_rate_=uint64_t(double(tsc-rate_tsc_)*double(frequency.QuadPart)/double(clock.QuadPart-rate_clock_.QuadPart));
            rate_clock_=clock; rate_tsc_=tsc;
        }
        auto& cost=channel_.data();
        InterlockedExchange64(&cost.tick_count,LONG64(tick_count_)); InterlockedExchange64(&cost.tick_cycles,LONG64(tick_cycles_)); InterlockedExchange64(&cost.cycles_per_second,LONG64(cycle_rate_));
        InterlockedExchange(&cost.quality_requested,LONG(requested_style_.quality)); InterlockedExchange(&cost.quality_active,LONG(active_quality_));
        InterlockedExchange(&cost.fps_active,LONG(effective_settings().frames_per_second)); InterlockedExchange(&cost.on_battery,LONG(on_battery_));
        InterlockedExchange(&cost.backdrop_requested,LONG(requested_style_.backdrop)); InterlockedExchange(&cost.backdrop_still,LONG(TaskbarSurface::still_backdrop()));
        InterlockedExchange(&cost.display_virtual,LONG(display_virtual_)); InterlockedExchange(&cost.backdrop_swaps,LONG(TaskbarSurface::backdrop_swaps));
        InterlockedExchange(&cost.remote_session,LONG(remote_session_)); InterlockedExchange(&cost.screen_capture,LONG(screen_capture_));
        InterlockedExchange(&cost.fullscreen_app,LONG(fullscreen_));
    }
private:
#ifdef LG_RUNTIME_TICK_CENSUS
    ULONGLONG census_at_{}; ULONG64 census_thread_{}; uint64_t census_ticks_{};
    void census_log(ULONG64 thread_now) {
        using namespace lg_census;
        const ULONGLONG now=GetTickCount64();
        if(!census_at_) { census_at_=now; census_thread_=thread_now; census_ticks_=tick_count_; for(auto& c:cycles) c=0; for(auto& c:calls) c=0; dispatch_rendering=dispatch_timer=dispatch_passed=tb_granted=tb_drawn=0; q_checks=q_changed=q_same=q_reads=q_draw_backdrop=q_draw_shapes=rendered=quiet_ticks=0; q_lat_sum=q_lat_n=q_lat_max=q_wlat_sum=q_wlat_n=q_wlat_max=0; return; }
        if(now-census_at_<10000 || !cycle_rate_) return;
        const double secs=double(now-census_at_)/1000,per_us=double(cycle_rate_)/1e6;
        const double thread_us=double(thread_now-census_thread_)/per_us,tick_us=double(cycles[whole])/per_us;
        wchar_t row[4800]{}; int n=swprintf_s(row,L"census %.1f s: thread %.2f %% of a core (ticks %.2f %%, outside %.2f %%); dispatch rendering %.0f/s timer %.0f/s passed %.0f/s; taskbar granted %.0f/s drawn %.0f/s; per tick us:",
            secs,thread_us/secs/1e4,tick_us/secs/1e4,(thread_us-tick_us)/secs/1e4,double(dispatch_rendering)/secs,double(dispatch_timer)/secs,double(dispatch_passed)/secs,double(tb_granted)/secs,double(tb_drawn)/secs);
        const double ticks=double(calls[whole] ? calls[whole] : 1);
        for(unsigned i=0;i<parts && n>0 && n<int(std::size(row))-40;++i) n+=swprintf_s(row+n,std::size(row)-n,L" %s %.1f",names[i],double(cycles[i])/per_us/ticks);
        if(n>0 && n<int(std::size(row))-200) n+=swprintf_s(row+n,std::size(row)-n,L"; quiet: checks %.1f/s changed %.1f/s same %.1f/s, shape reads %.1f/s, draws backdrop %.1f/s shapes %.1f/s, rendered %.1f/s, quiet ticks %.1f/s; audits %llu stale %llu; answers waited for: in time %llu late %llu; backdrop delay ms: %llu draws mean %.1f max %.1f, after a still %llu mean %.1f max %.1f",
            double(q_checks)/secs,double(q_changed)/secs,double(q_same)/secs,double(q_reads)/secs,double(q_draw_backdrop)/secs,double(q_draw_shapes)/secs,double(rendered)/secs,double(quiet_ticks)/secs,(unsigned long long)q_audits,(unsigned long long)q_stale,(unsigned long long)q_wait_in_time,(unsigned long long)q_wait_late,
            (unsigned long long)q_lat_n,q_lat_n ? double(q_lat_sum)/q_lat_n/1000 : 0.0,double(q_lat_max)/1000,(unsigned long long)q_wlat_n,q_wlat_n ? double(q_wlat_sum)/q_wlat_n/1000 : 0.0,double(q_wlat_max)/1000);
        {   // File Explorer windows' threads.
            const double wt=double(w_ticks.exchange(0)),wtick=double(w_tick_cycles.exchange(0))/per_us,wthread=double(w_thread_cycles.exchange(0))/per_us;
            const double wg=double(w_glass_cycles.exchange(0))/per_us,wb=double(w_buttons_cycles.exchange(0))/per_us,wa=double(w_area_cycles.exchange(0))/per_us;
            const double wd=wt ? wt : 1;
            if(n>0 && n<int(std::size(row))-260) n+=swprintf_s(row+n,std::size(row)-n,L"; FE threads: ticks %.0f/s, thread %.2f %% (ticks %.2f %%), per tick us: glass %.1f buttons %.1f area %.1f; fresh %.1f/s checks %.1f/s changed %.1f/s same %.1f/s draws %.1f/s; sweeps %.1f/s (clearing %.1f/s); rendered after a kick %.1f/s",
                wt/secs,wthread/secs/1e4,wtick/secs/1e4,wg/wd,wb/wd,wa/wd,double(w_fresh.exchange(0))/secs,double(w_checks.exchange(0))/secs,double(w_changed.exchange(0))/secs,double(w_same.exchange(0))/secs,double(w_draws.exchange(0))/secs,double(w_sweeps.exchange(0))/secs,double(w_sweeps_cleared.exchange(0))/secs,double(rendered_kick)/secs);
            rendered_kick=0;
        }
        {   // The file area's clears and paints (list/tree/other: calls a second, us a call, calls that changed pixels a second).
            static constexpr wchar_t const* kinds[4]{L"moves",L"other msgs",L"sweeps",L"paints"};
            if(n>0 && n<int(std::size(row))-80) n+=swprintf_s(row+n,std::size(row)-n,L"; file area (list/tree/other calls/s,us,changing/s):");
            for(unsigned k=0;k<4;++k) {
                if(n<=0 || n>=int(std::size(row))-160) break;
                n+=swprintf_s(row+n,std::size(row)-n,L" %s",kinds[k]);
                for(unsigned c=0;c<3;++c) { const double calls_n=double(fa_calls[k][c].exchange(0)),cyc=double(fa_cycles[k][c].exchange(0))/per_us,ch=double(fa_changed[k][c].exchange(0));
                    n+=swprintf_s(row+n,std::size(row)-n,L" %.1f,%.0f,%.1f",calls_n/secs,calls_n ? cyc/calls_n : 0.0,ch/secs); }
                n+=swprintf_s(row+n,std::size(row)-n,L";");
            }
            if(n>0 && n<int(std::size(row))-60) n+=swprintf_s(row+n,std::size(row)-n,L" paced off %.1f/s, learned %.1f/s",double(fa_skipped.exchange(0))/secs,double(fa_learned.exchange(0))/secs);
        }
        {   // The thread's messages, the most frequent first.
            std::vector<std::pair<uint64_t,MessageCount>> top(messages.begin(),messages.end());
            std::sort(top.begin(),top.end(),[](auto const& a,auto const& b){ return a.second.count>b.second.count; });
            if(n>0 && n<int(std::size(row))-120) n+=swprintf_s(row+n,std::size(row)-n,L"; messages %.1f/s, winevents %.1f/s:",double(messages_total)/secs,double(winevents)/secs);
            for(size_t i=0;i<top.size() && i<6 && n>0 && n<int(std::size(row))-120;++i) {
                wchar_t cls[48]{}; if(!top[i].second.sample || !GetClassNameW(top[i].second.sample,cls,48)) wcscpy_s(cls,top[i].second.sample ? L"(gone)" : L"(thread)");
                n+=swprintf_s(row+n,std::size(row)-n,L" 0x%04x %s %.1f/s,",unsigned(top[i].first>>32),cls,double(top[i].second.count)/secs);
            }
            messages.clear(); messages_total=0; winevents=0;
        }
        lg_flyout::log(std::wstring(row)+L"\n");
        census_at_=now; census_thread_=thread_now; for(auto& c:cycles) c=0; for(auto& c:calls) c=0; dispatch_rendering=dispatch_timer=dispatch_passed=tb_granted=tb_drawn=0; q_checks=q_changed=q_same=q_reads=q_draw_backdrop=q_draw_shapes=rendered=quiet_ticks=0; q_lat_sum=q_lat_n=q_lat_max=q_wlat_sum=q_wlat_n=q_wlat_max=0;
#ifdef LG_RUNTIME_LOOP_PROBE
        hold_draws=!hold_draws; lg_flyout::log(hold_draws ? L"census probe: draws held for the next window\n" : L"census probe: draws back for the next window\n");
#endif
    }
#endif
#ifdef LG_RUNTIME_FLYOUTS
    bool border_logged_{}; unsigned colour_restarts_seen_{},hung_seen_{},back_seen_{};
#endif
    void tick_body() {
#ifdef LG_RUNTIME_FLYOUTS
        if(!border_logged_) { wchar_t row[120]{}; if(lg_live::border_answer(row,std::size(row))) { border_logged_=true; lg_flyout::log(std::wstring(row)+L"\n"); } }
        { wchar_t row[160]{}; if(lg_live::colour_restart_line(colour_restarts_seen_,row,std::size(row))) lg_flyout::log(std::wstring(row)+L"\n"); }
        { wchar_t row[200]{}; if(lg_capture::hung_line(hung_seen_,back_seen_,row,std::size(row))) lg_flyout::log(std::wstring(row)+L"\n"); }
#endif
        try {
          { lg_census::Scope part(lg_census::head);
            if(!channel_.owner_alive()) stop();
            if(!stopped_) item_cache_.poll();
            Command command;
            const auto committed=channel_.read(command);
            if(!committed) {
                if(!incomplete_since_) incomplete_since_=GetTickCount64();
                if(GetTickCount64()-incomplete_since_>1000) { InterlockedExchange(&channel_.data().error,E_INVALIDARG); stop(); }
            } else incomplete_since_=0;
#ifndef LG_RUNTIME_CLASSIC_GLASS
            { lg_style::GlassStyle style; uint64_t style_revision{};
              if(channel_.read_style(style,style_revision) && style_revision!=style_revision_) {
                  style_revision_=style_revision; requested_style_=style; style_known_=false; } }
            resolve_quality();
            TaskbarSurface::snapshot_request=read32(channel_.data().snapshot_request);
            InterlockedExchange(&channel_.data().snapshot_done,TaskbarSurface::snapshot_done);
#endif
            read_lock();
            TaskbarSurface::refresh_request=read32(channel_.data().still_refresh_request)+unlocks_;
            InterlockedExchange(&channel_.data().still_retakes,LONG(TaskbarSurface::still_retakes));
            InterlockedExchange(&channel_.data().unlocks_seen,unlocks_);
            if(committed && command.revision>revision_) {
                revision_=command.revision;
                if(command.stop) stop();
                else if(!stopped_ && !session_.configure({command.revision,command.retry,command.enabled,command.consent,command.fps})) {
                    InterlockedExchange(&channel_.data().error,E_INVALIDARG); stop();
                }
            }
          }
          { lg_census::Scope part(lg_census::reveal);
            for(unsigned slot=0;slot<2;++slot) {
                auto visibility=Visibility::ready;
                if(!bindings_[slot].visibility && GetTickCount64()<relayout_until_[slot]) visibility=Visibility::suspended;
                if(bindings_[slot].visibility) {
                    try { visibility=reveal_[slot].update(bindings_[slot].visibility(),GetTickCount64()); }
                    catch(...) { visibility=Visibility::invalid; }
                }
                session_.visibility(slot,visibility);
            }
          }
            { lg_census::Scope part(lg_census::session); session_.tick(); }
#ifdef LG_RUNTIME_FLYOUTS
            if(stopped_) { flyouts_.stop(); previews_.stop(); switcher_.stop(); menus_.stop(); tips_.stop(); osd_.stop(); snap_.stop(); lg_wmenu::stop(); lg_wtip::stop(); lg_wchrome::stop(); }
            else { using lg_surfaces::Family;
                   const bool running0=session_.state(0)==State::running;
                   { lg_census::Scope part(lg_census::switcher);
                   forgive(surfaces_.update(running0,read32(channel_.data().surfaces_off)));
                   switcher_.tick(running0,read32(channel_.data().diagnostics_released)!=0,effective_settings(),policies_,surfaces_.on(Family::snapassist)); }
                   { lg_census::Scope part(lg_census::menus); menus_.tick(surfaces_.on(Family::winx),bindings_[0].root,bindings_[0].source_child ? bindings_[0].source_child : bindings_[0].host,effective_settings(),policies_); }
                   { lg_census::Scope part(lg_census::tips); tips_.tick(surfaces_.on(Family::tooltips),bindings_[0].root,bindings_[0].source_child ? bindings_[0].source_child : bindings_[0].host,effective_settings(),policies_); }
                   { lg_census::Scope part(lg_census::osd); osd_.tick(surfaces_.on(Family::osd),read32(channel_.data().diagnostics_released)!=0,effective_settings()); }
                   { lg_census::Scope part(lg_census::snap); snap_.tick(surfaces_.on(Family::layouts),read32(channel_.data().diagnostics_released)!=0,effective_settings()); }
                   // M5b S7: File Explorer windows' chrome, first: the menus' style placement also
                   // runs for it (S8), so that placement reads this tick's choice.
                   { lg_census::Scope part(lg_census::wchrome); lg_wchrome::tick(surfaces_.on(Family::explorer_windows),(read32(channel_.data().surfaces_fake)&lg_surfaces::bit(Family::explorer_windows))!=0); }
                   { lg_census::Scope part(lg_census::wmenu); lg_wmenu::tick(surfaces_.on(Family::context_menus)); } // M5b S3: the WinUI 3 menus, on their own threads
                   { lg_census::Scope part(lg_census::wtip); lg_wtip::tick(surfaces_.on(Family::explorer_tips)); } // M5b S4: File Explorer's tooltips, the same way
#ifdef LG_RUNTIME_INPUT_SURVEY
                   if(session_.state(0)==State::running) tip_survey_.tick(bindings_[0].root);
#endif
                   }
#ifdef LG_RUNTIME_INPUT_HOOK
            { lg_census::Scope part(lg_census::input); if(stopped_) lg_input::stop(); else lg_input::tick(session_.state(0)==State::running); }
#endif
            if(stopped_) {}
            else {
                auto start=[this](Grid const& root,HWND host,lg_flyout::Kind kind) {
                    bool created{}; auto& device=devices_.device(1,created);
                    if(created) {item_cache_.invalidate(1); ++device_creations[1];}
                    return std::make_unique<FlyoutSurface>(root,host,kind,[this]{return effective_settings();},counters[1],device,item_cache_,1,policies_);
                };
                const bool running=session_.state(0)==State::running,released=read32(channel_.data().diagnostics_released)!=0;
                lg_census::Scope part(lg_census::flyouts); flyouts_.tick(running,released,start); previews_.tick(running,released,start);
            }
#endif
#ifdef LG_RUNTIME_FLYOUTS
            // Slot 1 is the flyouts' only while no second taskbar is bound to it.
            if(!stopped_ && !bindings_[1].root && flyouts_.idle() && previews_.idle() && (flyouts_.holding() || previews_.holding())) {
                flyouts_.released(); previews_.released(); item_cache_.invalidate(1); devices_.drop(1);
            }
#endif
            for(unsigned slot=0;slot<2;++slot) if(session_.consume_suspension(slot)) {
                reveal_[slot].reset();
                if(!bindings_[slot].visibility) relayout_until_[slot]=GetTickCount64()+relayout_settle_ms;
            }
            // Session::stopped witnesses controller.ready_to_unsubscribe().
            // A revoke/release exception remains stopping and cannot ACK cleanup.
#ifdef LG_RUNTIME_FLYOUTS
            if(session_.state()==State::stopped && !devices_released_ && flyouts_.closed() && previews_.closed() && switcher_.idle() && menus_.closed() && tips_.closed()) {
#else
            if(session_.state()==State::stopped && !devices_released_) {
#endif
                item_cache_.release(); items_released_=true;
                devices_.release(); devices_released_=true;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
                item_cache_owner_.stop_complete();
#endif
#ifdef LG_RUNTIME_OWNED_TEST
                std::printf("runtime_devices created0=%u created1=%u lease_released=1 cached=%u\n",device_creations[0],device_creations[1],unsigned(devices_.shared()));
#endif
            }
        } catch(...) { InterlockedExchange(&channel_.data().error,winrt::to_hresult()); stop(); }
        lg_census::Scope tail_part(lg_census::tail);
        auto& status=channel_.data();
        InterlockedExchange(&status.state,LONG(state()));
        for(unsigned slot=0;slot<2;++slot) {
            InterlockedExchange(&status.slot_state[slot],LONG(state(slot)));
            InterlockedExchange(&status.slot_presents[slot],LONG(counters[slot]->presents));
        }
        InterlockedExchange(&status.presents,LONG(counters[0]->presents+counters[1]->presents));
        InterlockedExchange(&status.idle_skips,LONG(counters[0]->idle_skips+counters[1]->idle_skips));
#ifdef LG_RUNTIME_FLYOUTS
        InterlockedExchange64(&status.taskview_ticks,LONG64(SwitcherHost::shared.tick_count.load())); InterlockedExchange64(&status.taskview_cycles,LONG64(SwitcherHost::shared.tick_cycles.load()));
        InterlockedExchange(&status.surfaces_refused,surfaces_.refused_bits()); InterlockedExchange(&status.surfaces_faulted,faulted_families());
#endif
        InterlockedExchange(&status.debug_issues,LONG(counters[0]->debug_issues+counters[1]->debug_issues));
        InterlockedExchange(&status.faults,LONG(session_.controller().faults));
        InterlockedExchange(&status.relayouts,LONG(TaskbarSurface::relayouts));
        if(!status.first_fault[0] && lg_session::first_fault_text[0]) wcsncpy_s(status.first_fault,lg_session::first_fault_text,_TRUNCATE);
#ifdef LG_RUNTIME_PROFILE
        publish_profile();
#endif
        if(state()==State::stopped) {
            if(!devices_released_) {
                devices_.release();
                devices_released_=true;
#ifdef LG_RUNTIME_OWNED_TEST
                std::printf("runtime_devices created0=%u created1=%u lease_released=1 cached=%u\n",device_creations[0],device_creations[1],unsigned(devices_.shared()));
#endif
            }
            InterlockedExchange(&status.cleanup,1);
        }
    }
};
}
