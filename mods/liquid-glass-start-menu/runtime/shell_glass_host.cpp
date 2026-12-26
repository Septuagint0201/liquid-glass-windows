// Shell glass host (M3): the medium-integrity side of the glass for Start or Search. It captures
// the screen (the shell hosts may not, S2), renders the taskbar's optical glass for the frame and
// presents it through a composition surface handle shown by shell_glass_tap.dll (S3, S4, S5).
//   shell_glass_host --target start|search|notifications|quicksettings --tap DLL --state ALWAYS_ON_DIR --log FILE --stop-file FILE [--admission-test] [--fault-test host|tap]
// - Runs only while the taskbar's always-on session runs: style (including saved profiles)
//   and the resolved backdrop come from that session's channel, found through session.json in the
//   always-on state folder and followed across sessions. Without a live session the TAP is told
//   to give everything back and the host waits.
// - Admission (shell_admission.hpp): Windows 22631.6060 and the shell host's pinned modules. A
//   changed module keeps the host out of that process, which stays native.
// - Capture: a column of the monitor as wide as the frame, cut at the frame's position on every
//   frame (the opening slide runs no layout pass). Live: the shell host's window is excluded
//   from capture from its first opening on. Still: excluded at each opening until the third clean
//   frame, then lifted while shown. Affinity changes are made only while the window is shown.
// - A beat on the channel every loop; the TAP gives everything back by itself when it stops.
// - Any fault: the TAP is asked to give everything back and the host ends with code 1; the
//   supervisor (shell_glass.ps1) starts it again after a growing delay.
// - A TAP that lets go by itself (its thread failed, or it took the beat for stopped) has given
//   everything back: the host connects again 2 s later, and after 3 in one shell host process
//   leaves that process native (M4 S5). Each target has its own host and its own TAP, so a fault
//   of one (Quick Settings) leaves the others (Notification Center, Start, Search) running.
// - --fault-test (test only): host, the host fails at its second opening; tap, the TAP's thread
//   fails at the second opening after the first connection.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <d3d11_1.h>
#include <dxgi1_3.h>
#include <dcomp.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <memory>
#include "live_glass_pipeline.hpp"
#include "optical_glass.hpp"
#include "control_channel.hpp"
#include "shell_admission.hpp"
using winrt::com_ptr;

namespace {
std::wofstream out;
void log(std::wstring const& line) { SYSTEMTIME t; GetLocalTime(&t); wchar_t s[32]; swprintf_s(s,L"%02u:%02u:%02u.%03u ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds); out<<s<<line<<L"\n"; out.flush(); }
std::wstring widen(std::string const& text) { return std::wstring(text.begin(),text.end()); }
DWORD find_host(lg_shell::Target const& target) {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0); PROCESSENTRY32W entry{}; entry.dwSize=sizeof(entry); DWORD pid{};
    if(snapshot!=INVALID_HANDLE_VALUE && Process32FirstW(snapshot,&entry)) do {
        if(lg_runtime::lower(entry.szExeFile)==target.process) { pid=entry.th32ProcessID; break; }
    } while(Process32NextW(snapshot,&entry));
    if(snapshot!=INVALID_HANDLE_VALUE) CloseHandle(snapshot); return pid;
}
bool cloaked(HWND window) { DWORD value{}; return FAILED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&value,sizeof(value))) || value!=0; }
// Shown: visible and not cloaked. A closed CoreWindow (23H2's panels) stays visible and is cloaked; 24H2's Quick
// Settings window (ControlCenterWindow) is hidden instead (2026-12-03).
bool showing(HWND window) { return IsWindowVisible(window) && !cloaked(window); }
// A target's name for the log: its window title, or its name where it has none (24H2's Quick Settings).
std::wstring label(lg_shell::Target const& target) { return std::wstring(target.title.empty() ? target.name : target.title); }
// The shell host's window, when it is shown.
bool host_shown(lg_shell::Target const& target,DWORD pid) {
    // A jump list's title goes on with its app's name (title_prefix): one in that process.
    const HWND window=lg_shell::find_window(target,target.title_prefix ? pid : 0); DWORD owner{};
    if(!window || !GetWindowThreadProcessId(window,&owner) || owner!=pid) return false;
    return showing(window);
}
// ShellExperienceHost is suspended while none of its windows shows (all its threads, 2026-11-30), so its
// flyouts connect only when shown. It holds Quick Settings, Notification Center, the banners and jump lists:
// while any one of its windows shows it answers, and a window-mode target whose own window exists (cloaked)
// connects then too, so its glass is ready at first opening. The first Quick Settings and Notification Center
// openings had been slow (2026-11-30).
bool host_awake(DWORD pid) {
    struct Find { DWORD pid; bool shown; } f{pid,false};
    EnumWindows([](HWND w,LPARAM p)->BOOL { auto& f=*reinterpret_cast<Find*>(p); DWORD owner{};
        if(!IsWindowVisible(w) || !GetWindowThreadProcessId(w,&owner) || owner!=f.pid || cloaked(w)) return TRUE;
        f.shown=true; return FALSE; },LPARAM(&f));
    return f.shown;
}
bool own_window_exists(lg_shell::Target const& target,DWORD pid) {
    if(target.title_prefix) return false;
    const HWND window=lg_shell::find_window(target); DWORD owner{};
    return window && GetWindowThreadProcessId(window,&owner) && owner==pid;
}
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
// A short wait that keeps its length: Sleep(1) lasts 15.5 ms in a process that does not raise the
// timer resolution (measured 2026-11-21), four frames at 240 Hz. While Start slid open the host
// saw a new position only every 15 ms, so the cut lagged the panel and the backdrop crept back
// into place once the slide stopped (2026-11-21).
void nap(LONG microseconds) {
    static const HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    LARGE_INTEGER due{}; due.QuadPart=-LONGLONG(microseconds)*10;
    if(!timer || !SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)) { Sleep(1); return; }
    WaitForSingleObject(timer,INFINITE);
}
long long qpc_now() { LARGE_INTEGER t{}; QueryPerformanceCounter(&t); return t.QuadPart; }
long long floor_div(long long a,long long b) { return a>=0 ? a/b : -((-a+b-1)/b); }
// Whether another shell window this target yields to is open (Start, for Search).
bool yielding(lg_shell::Target const& target) {
    if(target.yields_to.empty()) return false;
    const HWND other=FindWindowW(L"Windows.UI.Core.CoreWindow",std::wstring(target.yields_to).c_str());
    return other && !cloaked(other);
}
// The taskbar session the keeper runs now (session.json in the always-on folder), or empty.
std::wstring current_session(std::filesystem::path const& state) {
    std::ifstream file(state/L"session.json"); std::string text((std::istreambuf_iterator<char>(file)),{});
    const auto key=text.find("\"session\""); if(key==std::string::npos) return {};
    const auto open=text.find('"',text.find(':',key)); if(open==std::string::npos) return {};
    const auto close=text.find('"',open+1); if(close==std::string::npos || close-open-1!=36) return {};
    return widen(text.substr(open+1,36));
}
struct Attachment {
    DWORD pid{}; HANDLE process{}; lg_shell::Channel* channel{}; HANDLE section{},event{};
    Attachment()=default; Attachment(Attachment const&)=delete;
    ~Attachment() { if(channel) UnmapViewOfFile(channel); for(HANDLE h:{process,section,event}) if(h) CloseHandle(h); }
    void beat() { if(channel) InterlockedExchange64(&channel->host_beat,LONG64(GetTickCount64())); }
};
std::unique_ptr<Attachment> attach(lg_shell::Target const& target,DWORD pid,std::filesystem::path const& dll,HANDLE surface,std::array<HANDLE,lg_shell::max_menus> const& menus,bool test_mismatch,bool fault_test,bool survey=false) {
    lg_shell::admit_target(target,pid,dll,test_mismatch);
    auto a=std::make_unique<Attachment>(); a->pid=pid;
    a->process=OpenProcess(PROCESS_DUP_HANDLE|SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    a->section=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(lg_shell::Channel),nullptr);
    a->event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!a->process || !a->section || !a->event) throw std::runtime_error("process, section or event");
    a->channel=static_cast<lg_shell::Channel*>(MapViewOfFile(a->section,FILE_MAP_ALL_ACCESS,0,0,sizeof(lg_shell::Channel)));
    if(!a->channel) throw std::runtime_error("channel mapping");
    new(a->channel) lg_shell::Channel{}; a->channel->host=lg_shell::host_marker; a->beat();
    HANDLE rs{},re{},rf{}; std::array<HANDLE,lg_shell::max_menus> rm{};
    // The copies made in the shell host are closed there again if a later one fails (code review S3, 2026-12-03).
    auto close_remote=[&]{ for(HANDLE h:{rs,re,rf,rm[0],rm[1]}) if(h) DuplicateHandle(a->process,h,nullptr,nullptr,0,FALSE,DUPLICATE_CLOSE_SOURCE); };
    if(!DuplicateHandle(GetCurrentProcess(),a->section,a->process,&rs,FILE_MAP_READ|FILE_MAP_WRITE,FALSE,0)
        || !DuplicateHandle(GetCurrentProcess(),a->event,a->process,&re,EVENT_MODIFY_STATE,FALSE,0)
        || !DuplicateHandle(GetCurrentProcess(),surface,a->process,&rf,0,FALSE,DUPLICATE_SAME_ACCESS)) { close_remote(); throw std::runtime_error("duplicate into the shell host"); }
    for(size_t i=0;i<menus.size();++i) if(menus[i] && !DuplicateHandle(GetCurrentProcess(),menus[i],a->process,&rm[i],0,FALSE,DUPLICATE_SAME_ACCESS)) { close_remote(); throw std::runtime_error("duplicate a menu surface into the shell host"); }
    wchar_t data[320]; swprintf_s(data,L"target=%s;section=%llx;event=%llx;surface=%llx;menu0=%llx;menu1=%llx%s%s",std::wstring(target.name).c_str(),
        (unsigned long long)(uintptr_t)rs,(unsigned long long)(uintptr_t)re,(unsigned long long)(uintptr_t)rf,(unsigned long long)(uintptr_t)rm[0],(unsigned long long)(uintptr_t)rm[1],fault_test ? L";fault=1" : L"",survey ? L";survey=1" : L"");
    const HRESULT result=lg_shell::initialize(pid,dll.wstring(),data);
    wchar_t row[160]; swprintf_s(row,L"connect pid=%lu initialize=0x%08X",pid,unsigned(result)); log(row);
    if(FAILED(result)) { close_remote(); return nullptr; }
    for(int i=0;i<100;++i) { a->beat(); if(WaitForSingleObject(a->event,100)==WAIT_OBJECT_0) break; }
    if(a->channel->state!=lg_shell::inserted) {
        swprintf_s(row,L"plane not inserted: state=%ld step=%ld error=0x%08X",a->channel->state,a->channel->step,unsigned(a->channel->error)); log(row); return nullptr; }
    swprintf_s(row,L"plane inserted %ldx%ld layout %ld,%ld scale=%ld%% radius=%.2f",a->channel->width,a->channel->height,
        a->channel->layout_x,a->channel->layout_y,a->channel->scale_percent,a->channel->radius_percent/100.0); log(row);
    return a;
}
// The TAP applies the affinity on the shell host's UI thread; true once it answered with success.
// Up to 600 ms: Search may still be coming back from suspension as it is shown.
bool affinity(Attachment& a,DWORD value) {
    auto& ch=*a.channel; const LONG request=ch.exclude_request+1; ch.exclude_value=LONG(value); InterlockedExchange(&ch.exclude_request,request);
    for(int i=0;i<600 && lg_runtime::read32(ch.exclude_done)!=request;++i) { a.beat(); nap(1000); }
    return lg_runtime::read32(ch.exclude_done)==request && ch.exclude_result==0;
}
// Asks the TAP to give everything back. A suspended Search answers when it is next shown; its
// TAP does the same by itself once the beat stops.
void release(std::unique_ptr<Attachment>& a,bool excluded,wchar_t const* why) {
    if(!a) return;
    // A shell host that has ended took everything with it (Explorer's restart ends Start and Search too).
    if(WaitForSingleObject(a->process,0)==WAIT_OBJECT_0) { wchar_t row[120]; swprintf_s(row,L"%s: the shell host had ended",why); log(row); a.reset(); return; }
    if(excluded) (void)affinity(*a,WDA_NONE);
    InterlockedExchange(&a->channel->stop,1);
    bool removed=false; for(int i=0;i<40 && !removed;++i) { a->beat(); removed=WaitForSingleObject(a->event,100)==WAIT_OBJECT_0; }
    wchar_t row[160]; swprintf_s(row,L"%s: %s",why,removed && a->channel->state==lg_shell::removed ? L"plane removed, native look back" : L"not answered (the TAP gives back by itself)"); log(row);
    a.reset();
}
}

int wmain(int argc,wchar_t** argv) {
    // No DLLs through global window hooks (nor AppInit DLLs or IMEs; the host has no UI), before
    // anything else, to suppress the RTSS overlay on the glass (M5b S5, 2026-11-25). RivaTuner Statistics Server's
    // loader hooks every process with a message loop and draws
    // its on-screen display into the frames each one presents: here, the glass's swap chain, so the
    // overlay showed inside banners, jump lists and the other shell panels. Only this process.
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY points{}; points.DisableExtensionPoints=1;
    const DWORD points_error=SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy,&points,sizeof(points)) ? 0 : GetLastError();
    std::wstring target_name,dll_arg,state_arg,log_arg,stop_arg,fault_arg; bool test_mismatch=false,survey=false;
    for(int i=1;i<argc;++i) {
        const std::wstring_view a(argv[i]); auto next=[&]{ return i+1<argc ? std::wstring(argv[++i]) : std::wstring(); };
        if(a==L"--target") target_name=next(); else if(a==L"--tap") dll_arg=next(); else if(a==L"--state") state_arg=next();
        else if(a==L"--log") log_arg=next(); else if(a==L"--stop-file") stop_arg=next(); else if(a==L"--admission-test") test_mismatch=true;
        else if(a==L"--fault-test") fault_arg=next();
        else if(a==L"--survey") survey=true;   // test only: the TAP writes the target's tree to its notes and inserts nothing
        else { std::wcerr<<L"unknown argument "<<a<<L"\n"; return 2; }
    }
    auto const* target=lg_shell::find_target(target_name);
    if(!target || dll_arg.empty() || state_arg.empty() || log_arg.empty() || stop_arg.empty() || !(fault_arg.empty() || fault_arg==L"host" || fault_arg==L"tap")) {
        std::wcerr<<L"usage: --target start|search|notifications|quicksettings --tap DLL --state ALWAYS_ON_DIR --log FILE --stop-file FILE [--admission-test] [--fault-test host|tap]\n"; return 2; }
    { std::error_code e; if(std::filesystem::exists(log_arg,e) && std::filesystem::file_size(log_arg,e)>262144) std::filesystem::rename(log_arg,log_arg+L".old",e); }
    out.open(log_arg,std::ios::app);
    std::set_terminate([]{ log(L"FAIL terminate"); _exit(9); });
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* e)->LONG { wchar_t row[96]; swprintf_s(row,L"FAIL unhandled exception 0x%08lX at %p",
        e->ExceptionRecord->ExceptionCode,e->ExceptionRecord->ExceptionAddress); log(row); return EXCEPTION_EXECUTE_HANDLER; });
    // Physical pixels, as inside Explorer: MonitorSource compares the capture item (physical) with
    // GetMonitorInfo (scaled in a DPI-unaware process; S4).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const std::filesystem::path dll(dll_arg),state(state_arg),stop_file(stop_arg);
    std::unique_ptr<Attachment> current; bool excluded{};
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        wchar_t row[300];
        swprintf_s(row,L"start target=%s tap=%s%s%s",std::wstring(target->name).c_str(),dll.c_str(),test_mismatch ? L" (admission test: one pinned hash treated as changed)" : L"",
            fault_arg==L"host" ? L" (fault test: the host fails at its second opening)" : fault_arg==L"tap" ? L" (fault test: the TAP fails at the second opening of the first connection)" : L""); log(row);
        if(points_error) { swprintf_s(row,L"extension points not disabled (error %lu): hook DLLs such as an overlay's may load",points_error); log(row); }
        else log(L"extension points disabled: no hook DLLs (an overlay's on-screen display stays out of the glass)");
        lg_live::w::D3D11Device device; lg_live::demand(device.initialize(false),L"shell glass D3D device");
        HANDLE surface{}; winrt::check_hresult(DCompositionCreateSurfaceHandle(COMPOSITIONOBJECT_ALL_ACCESS,nullptr,&surface));
        // Start's menus (start_menus.hpp): a surface each, their glass drawn from the panel's own capture, which is
        // `wide` instead of `strip` for such a target.
        std::array<HANDLE,lg_shell::max_menus> menu_surfaces{};
        if(target->menus>0) for(auto& h:menu_surfaces) winrt::check_hresult(DCompositionCreateSurfaceHandle(COMPOSITIONOBJECT_ALL_ACCESS,nullptr,&h));
        struct Menu { com_ptr<IDXGISwapChain1> chain; com_ptr<ID3D11Texture2D> input; std::unique_ptr<lg_live::OpticalGlass> glass; LONG ordinal{},revision{-1}; RECT rect{}; uint64_t style{}; bool dark{}; float light_x{},light_y{}; unsigned presents{}; };
        std::array<Menu,lg_shell::max_menus> menus{}; unsigned menus_drawn{}; RECT wide{};
        com_ptr<IDXGIDevice> dxgi; winrt::check_hresult(device.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; winrt::check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactoryMedia> media; winrt::check_hresult(adapter->GetParent(__uuidof(IDXGIFactoryMedia),media.put_void()));
        com_ptr<IDXGISwapChain1> chain; UINT width{},height{}; float scale{1},radius{8};
        std::unique_ptr<lg_live::MonitorSource> source; std::unique_ptr<lg_live::OpticalGlass> glass;
        com_ptr<ID3D11Texture2D> input; RECT strip{}; MONITORINFO monitor{}; monitor.cbSize=sizeof(monitor);
        std::unique_ptr<lg_runtime::Channel> taskbar; std::wstring session; ULONGLONG session_read{};
        lg_style::GlassStyle style{}; uint64_t style_revision{}; ULONGLONG style_read{}; bool dark_seen=lg_live::style_dark(style);
        unsigned connects{},presents{},openings{},stills{}; DWORD refused_pid{},preadmitted{}; ULONGLONG retry_at{};
        unsigned tap_faults{}; DWORD fault_pid{}; // the TAP letting go by itself, in which process
        // The shell host process, kept between the waits for its window (15 ms each for a target connected when
        // shown): a snapshot of every process at each wait cost a waiting host 8 to 12 % of a core (2026-12-04,
        // the development PC's jump-list host before any opened, and every such host on the 26H2 VM). Looked up
        // again when that process ends, and every 2 s in case another one took its place.
        DWORD host_pid{}; HANDLE host_process{}; ULONGLONG host_found_at{};
        auto find_host_cached=[&]()->DWORD {
            if(host_process && WaitForSingleObject(host_process,0)!=WAIT_TIMEOUT) { CloseHandle(host_process); host_process=nullptr; host_pid=0; }
            const ULONGLONG now=GetTickCount64();
            if(host_pid && now<host_found_at+2000) return host_pid;
            const DWORD pid=find_host(*target); host_found_at=now;
            if(pid!=host_pid) { if(host_process) CloseHandle(host_process); host_process=pid ? OpenProcess(SYNCHRONIZE,FALSE,pid) : nullptr; host_pid=host_process ? pid : 0; }
            return pid;
        };
        bool shown{},still{},hidden_native{},opening_glass{}; unsigned fresh{},discard{}; LONG last_y{-100000},settled_y{-100000},rest_y{-100000}; unsigned steady{};
        ULONGLONG first_present{},opened_at{}; unsigned presents_at_open{}; LONG seen_sequence{-1}; HWND window{};
        // During the slide, the backdrop stays still while the panel moves (2026-11-21). The
        // TAP reports the panel's position once per UI frame; XAML shows that position at the
        // next composition. A present that lands one composition later shows a panel that has
        // moved on, so the cut is taken where the panel will be by then: the position moves by
        // the last frame's step for every vertical blank between seeing the sample and presenting.
        LARGE_INTEGER qpc_rate{}; QueryPerformanceFrequency(&qpc_rate);
        // Window mode: the islands last drawn, and per opening how often they changed; glass
        // rebuilds and capture restarts over the host's life (evidence for M4 S3).
        std::vector<lg_live::GlassRect> applied_islands; unsigned island_updates{},island_resizes{},rebuilds{},captures{};
        LONG step_y{}; long long sample_qpc{},render_cost{qpc_rate.QuadPart/1000}; unsigned predicted{}; LONG lead_max{};
        // The shape (lg_shell::radius_step, 2026-11-21). Frame mode: the swap chain is the
        // plane plus margin_px on each side (the free space round the panel, in the round preset),
        // and the glass inside it has radius frame_r and reaches frame_g past the plane. Window mode:
        // each card is drawn larger by its growth, with its radius (0: the card's own).
        // Growth per side: left, top, right, bottom. Quick Settings grows farther up and left, where its
        // window has room (2026-11-22).
        using Sides=std::array<float,4>;
        LONG margin_px{}; float frame_room{},frame_r{}; Sides frame_g{}; LONG need_seen{-1},shape_wait{}; ULONGLONG shape_wait_at{};
        std::array<float,lg_shell::max_islands> card_r{}; std::array<Sides,lg_shell::max_islands> card_g{}; unsigned islands_still{}; bool shapes_due{true},force_present{};
        std::array<lg_live::GlassRect,lg_shell::max_islands> still_raw{},decided_raw{}; LONG still_sequence{-1}; ULONGLONG still_at{};
        std::array<std::array<float,2>,lg_shell::max_islands> decided_size{}; // each card's size at the last decision
        // The radius each card's opening began with, and its size then (M4 S5). A card that changes
        // size within an opening (a Quick Settings sub-page, a new notification) keeps that radius, or
        // takes a smaller one where its new content needs it, never a larger one: Quick Settings'
        // sub-pages chose 32 to 68 against the main page's 28, and changed three times while one opened.
        std::array<float,lg_shell::max_islands> opening_r{}; std::array<std::array<float,2>,lg_shell::max_islands> opening_size{}; std::array<bool,lg_shell::max_islands> kept_told{};
        // Within an opening (M4 S5): whether each card has been round, its last round shape, and the
        // most sideways growth it had (below); since when a decision waits for a settled measure.
        std::array<bool,lg_shell::max_islands> opening_round{}; std::array<float,lg_shell::max_islands> last_round_r{};
        std::array<Sides,lg_shell::max_islands> last_round_g{},opening_side{}; ULONGLONG hold_since{};
        // Quick Settings, round preset (a target that grows by its own growth; M4 S5, 2026-11-22: opening
        // the WLAN or Bluetooth sub-page caused a flash): the cards' sizes the
        // plan was made for and when; the opening's radius (its first stable decision: later pages take
        // it or a smaller one, never a larger one); whether the decision after the plan was made.
        std::array<lg_live::GlassRect,lg_shell::max_islands> planned_raw{}; ULONGLONG plan_at{}; float opening_radius{}; unsigned plans_told{}; bool plan_decided{true};
        auto round_preset=[&]{ return style.radius>=24.0F; };
        auto origin_y=[&](LONG y) { RECT w{}; GetWindowRect(window,&w); return float(w.top+y-margin_px-monitor.rcMonitor.top)/scale; };
        // The style the glass draws with. Separate cards never flow together: the taskbar's island
        // merge (96 DIP) joined Notification Center's two cards, 12 DIP apart, with a liquid
        // bridge that has since been removed (2026-11-21).
        auto panel=[&](LONG y) {
            auto s=style; const float ox=float(strip.left-monitor.rcMonitor.left)/scale,oy=origin_y(y);
            s.light_x=ox+width/scale/2; s.light_y=oy+height/scale/2; s.island_merge=0;
            // Classic: a narrow rim, as the taskbar's classic flyouts have (TaskbarSurface::effective_style).
            if(s.radius<24.0F) s.shoulder=std::min(s.shoulder,24.0F);
            // Dark mode's dark tint (at least 0.4) comes from lg_style::tint_amount. On 2026-11-30, at the
            // style's inverted 0.15, Quick Settings' white text stood on light glass
            // (its WLAN list read 134,127,111 over a bright wallpaper).
            return s; };
        // Another shell panel on screen (not one that yields to this one: Search's empty window
        // is shown with Start). With the still backdrop such a panel is in the capture (its
        // exclusion is lifted while shown), so a picture taken while one is closing keeps it
        // a duplicate of that panel in the frozen backdrop (2026-11-21).
        auto other_panel=[&]() -> std::wstring_view {
            for(auto const* t:{&lg_shell::start_target,&lg_shell::search_target,&lg_shell::notifications_target,lg_shell::find_target(L"quicksettings")}) {
                if(t==target || (!t->yields_to.empty() && t->yields_to==target->title)) continue;
                const HWND w=lg_shell::find_window(*t);
                if(w && showing(w)) return t->name;
            }
            return {};
        };
        ULONGLONG others_gone_at{}; unsigned frames_since_gone{}; ULONGLONG waited_from{};
        auto reset_target=[&]{ shown=false; excluded=false; hidden_native=false; source.reset(); seen_sequence=-1;
            need_seen=-1; shapes_due=true; card_r={}; card_g={}; frame_r=0; frame_g={}; shape_wait=0; islands_still=0; planned_raw={}; opening_radius=0; plans_told=0; };
        // Shapes decided before (M4 S8, 2026-11-23): the media card and Notification Center could change
        // corner radius on first opening. Per set of card sizes and
        // style radius, the radius and growth decided at rest, kept for the host's life (a new
        // ShellExperienceHost resets the rest) and in <log>.shapes for the next host (sign-in, a
        // restart). An opening, or a Quick Settings page planned anew, whose cards have a remembered
        // size set starts from that shape. Before, the first opening after a connect started from the
        // card's own shape (Quick Settings: "radius 0 until measured") or another set's radius (68
        // with the music card, which fits 40), then changed once measured, 270 ms in.
        struct Remembered { std::array<std::array<float,2>,lg_shell::max_islands> size{}; std::array<float,lg_shell::max_islands> r{}; std::array<Sides,lg_shell::max_islands> g{}; float style_radius{}; };
        std::vector<Remembered> remembered; const std::wstring shapes_path=log_arg+L".shapes";
        // One line per set. A line with another number of values (written when the host had two
        // card slots, before 2026-12-04) is skipped, not misread.
        { std::ifstream in{std::filesystem::path(shapes_path)}; std::string line;
          while(remembered.size()<24 && std::getline(in,line)) {
              std::istringstream values(line); std::vector<float> v; for(float x;values>>x;) v.push_back(x);
              if(v.size()!=size_t(lg_shell::max_islands)*7+1) continue;
              Remembered m; size_t k=0;
              for(int i=0;i<lg_shell::max_islands;++i) { m.size[i][0]=v[k++]; m.size[i][1]=v[k++]; }
              for(int i=0;i<lg_shell::max_islands;++i) { m.r[i]=v[k++]; for(auto& g:m.g[i]) g=v[k++]; }
              m.style_radius=v[k]; remembered.push_back(m); } }
        auto same_cards=[](Remembered const& m,std::array<lg_live::GlassRect,lg_shell::max_islands> const& raw,float style_radius) {
            if(std::abs(m.style_radius-style_radius)>0.01F) return false;
            for(int i=0;i<lg_shell::max_islands;++i) { const bool here=raw[i].width>0,there=m.size[i][0]>0; if(here!=there) return false;
                // Within 2 DIP: a card reports its size before and after its stroke goes (Quick Settings
                // 360x334, then 332.8); pages and notifications differ by tens of DIPs.
                if(here && (std::abs(raw[i].width-m.size[i][0])>=2.0F || std::abs(raw[i].height-m.size[i][1])>=2.0F)) return false; }
            return true; };
        auto recall=[&](std::array<lg_live::GlassRect,lg_shell::max_islands> const& raw) -> Remembered const* {
            for(auto const& m:remembered) if(same_cards(m,raw,style.radius)) return &m;
            return nullptr; };
        auto remember=[&](std::array<lg_live::GlassRect,lg_shell::max_islands> const& raw) {
            Remembered m; m.style_radius=style.radius;
            for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0) { m.size[i]={raw[i].width,raw[i].height}; m.r[i]=card_r[i]; m.g[i]=card_g[i]; }
            auto found=std::find_if(remembered.begin(),remembered.end(),[&](Remembered const& e){ return same_cards(e,raw,m.style_radius); });
            if(found!=remembered.end()) {
                bool same=true; for(int i=0;i<lg_shell::max_islands;++i) { same=same && std::abs(found->r[i]-m.r[i])<0.01F; for(int s=0;s<4;++s) same=same && std::abs(found->g[i][s]-m.g[i][s])<0.05F; }
                if(same && found==remembered.begin()) return;
                remembered.erase(found);
            }
            remembered.insert(remembered.begin(),m); if(remembered.size()>24) remembered.resize(24);
            std::ofstream file(std::filesystem::path(shapes_path),std::ios::trunc);
            for(auto const& e:remembered) {
                for(int i=0;i<lg_shell::max_islands;++i) file<<e.size[i][0]<<' '<<e.size[i][1]<<' ';
                for(int i=0;i<lg_shell::max_islands;++i) { file<<e.r[i]; for(float v:e.g[i]) file<<' '<<v; file<<' '; }
                file<<e.style_radius<<'\n';
            }
        };
        LONG room_seen{-1};
        // The display the window shows on (M4 S5, 2026-11-22): a remote session moved the development
        // desktop to a virtual display (another adapter, 2048x1152), and Quick Settings' host, its
        // device made on the physical GPU at start, ended at its next opening (the capture takes only a
        // monitor of the device's adapter). At each showing: a monitor that is not an output of the
        // device's adapter gets a new device (made on the adapter of the primary display), and one that
        // changed size or place a new glass and capture; both rebuilt below.
        unsigned renewals{}; bool display_checked{};
        auto on_device_adapter=[&](HMONITOR m) {
            com_ptr<IDXGIDevice> d; com_ptr<IDXGIAdapter> a;
            if(FAILED(device.device()->QueryInterface(__uuidof(IDXGIDevice),d.put_void())) || FAILED(d->GetAdapter(a.put()))) return false;
            for(UINT i=0;;++i) { com_ptr<IDXGIOutput> o; if(FAILED(a->EnumOutputs(i,o.put()))) break; DXGI_OUTPUT_DESC desc{}; if(SUCCEEDED(o->GetDesc(&desc)) && desc.Monitor==m) return true; }
            return false;
        };
        auto renew=[&](bool new_device,wchar_t const* why) {
            source.reset(); input=nullptr; glass.reset(); width=0; height=0;
            for(auto& m:menus) { m.glass.reset(); m.input=nullptr; m.ordinal=0; if(new_device) m.chain=nullptr; }
            if(new_device) {
                chain=nullptr; lg_live::demand(device.initialize(false),L"shell glass D3D device");
                com_ptr<IDXGIDevice> d; winrt::check_hresult(device.device()->QueryInterface(__uuidof(IDXGIDevice),d.put_void()));
                com_ptr<IDXGIAdapter> a; winrt::check_hresult(d->GetAdapter(a.put())); media=nullptr; winrt::check_hresult(a->GetParent(__uuidof(IDXGIFactoryMedia),media.put_void()));
            }
            ++renewals; swprintf_s(row,L"display changed (%s): %s",why,new_device ? L"new device, glass and capture" : L"new glass and capture"); log(row);
        };
        // Windows' answer about the capture frame, asked as the host starts (live_glass_pipeline.hpp),
        // logged once it is in.
        lg_live::request_borderless(); bool border_logged=false; unsigned colour_restarts_seen=0;
        // A monitor in HDR (2026-12-02): glass stays active only for the taskbar. This panel keeps its native
        // look, with no plane, until the monitor is out of HDR, and the host stays up. Before, the capture refused
        // the monitor at the opening, and the host ended (exit 1); the supervisor gave up after five early ends, so
        // the panel stayed native after HDR went off. Read once a second, on the panel's monitor (the primary one
        // until the window is known).
        bool hdr{},hdr_told{}; ULONGLONG hdr_read{};
        // Windows' capture service not answering (capture_guard.hpp, 2026-12-03): as HDR, the native look and no plane
        // until it answers again; a capture that could not be made gives the native look for that opening.
        unsigned hung_seen{},back_seen{}; bool capture_told{};
        auto make_source=[&]() -> bool {
            wide=strip;
            if(target->menus>0) { const LONG more=LONG(target->menus*scale); wide.left=std::max(monitor.rcMonitor.left,strip.left-more); wide.right=std::min(monitor.rcMonitor.right,strip.right+more); }
            try { source=std::make_unique<lg_live::MonitorSource>(device,wide); return true; }
            catch(winrt::hresult_error const& e) { if(e.code()!=lg_capture::k_hung) throw; source.reset(); opening_glass=false; log(L"no capture: the capture service does not answer (the native look for this opening)"); return false; }
        };
        // Start's menus: each one's glass cut from the panel's picture, drawn when that changes or the menu does.
        auto serve_menus=[&](bool backdrop_changed) {
            auto& c=*current->channel; c.menu_radius=LONG(std::lround(style.radius*100));
            c.menu_exclude=source->frozen() ? 0 : 1; MemoryBarrier(); c.menu_ready=fresh>0 ? 1 : 0;
            for(int i=0;i<lg_shell::max_menus;++i) {
                auto& at=c.menu[i]; auto& m=menus[i]; const LONG revision=lg_runtime::read32(at.revision),ordinal=lg_runtime::read32(at.ordinal);
                if(!ordinal || fresh==0) { if(!ordinal) m.ordinal=0; continue; }
                const bool dark=lg_live::style_dark(style); bool draw=backdrop_changed;
                if(revision!=m.revision || ordinal!=m.ordinal) {
                    const RECT r{at.x,at.y,at.x+at.width,at.y+at.height}; const float k=at.scale_percent/100.0F; LONG g[5]; for(int n=0;n<5;++n) g[n]=at.glass[n];
                    MemoryBarrier(); if(lg_runtime::read32(at.revision)!=revision) continue;   // being written: the next loop
                    if(at.refused==ordinal) continue;
                    if(k<=0 || r.right-r.left<16 || r.bottom-r.top<16 || r.left<wide.left || r.right>wide.right || r.top<wide.top || r.bottom>wide.bottom) {
                        InterlockedExchange(&at.refused,ordinal); swprintf_s(row,L"menu %ld at %ld,%ld..%ld,%ld is outside the capture %ld..%ld: native",ordinal,r.left,r.top,r.right,r.bottom,wide.left,wide.right); log(row); continue; }
                    const lg_live::GlassRect shape{g[0]/100.0F,g[1]/100.0F,g[2]/100.0F,g[3]/100.0F,g[4]/100.0F};
                    if(ordinal!=m.ordinal || !m.glass) {
                        const UINT w=UINT(r.right-r.left),h=UINT(r.bottom-r.top);
                        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=w; desc.Height=h; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1;
                        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount=2; desc.Scaling=DXGI_SCALING_STRETCH; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
                        if(!m.chain) winrt::check_hresult(media->CreateSwapChainForCompositionSurfaceHandle(device.device(),menu_surfaces[i],&desc,nullptr,m.chain.put()));
                        else winrt::check_hresult(m.chain->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0));
                        D3D11_TEXTURE2D_DESC td{}; td.Width=w; td.Height=h; td.MipLevels=1; td.ArraySize=1; td.Format=DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count=1; td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                        m.input=nullptr; winrt::check_hresult(device.device()->CreateTexture2D(&td,nullptr,m.input.put()));
                        const lg_live::OpticalGeometry geometry{shape.left*k,shape.top*k,shape.width*k,shape.height*k,k,float(r.left-monitor.rcMonitor.left)/k,float(r.top-monitor.rcMonitor.top)/k,
                            float(monitor.rcMonitor.right-monitor.rcMonitor.left)/k,float(monitor.rcMonitor.bottom-monitor.rcMonitor.top)/k};
                        m.light_x=geometry.light_origin_x+shape.left+shape.width/2; m.light_y=geometry.light_origin_y+shape.top+shape.height/2;
                        auto s=panel(rest_y); s.light_x=m.light_x; s.light_y=m.light_y;
                        m.glass=std::make_unique<lg_live::OpticalGlass>(device,w,h,geometry,s,dark,0,false); m.rect=r; m.style=style_revision; m.dark=dark; m.presents=0;
                        if(++menus_drawn<=20 || menus_drawn%50==0) { swprintf_s(row,L"menu %u: glass %ux%u px at %ld,%ld",menus_drawn,w,h,r.left,r.top); log(row); }
                    }
                    m.glass->set_surfaces({shape},{}); m.ordinal=ordinal; m.revision=revision; draw=true;
                }
                if(m.style!=style_revision || m.dark!=dark) { auto s=panel(rest_y); s.light_x=m.light_x; s.light_y=m.light_y; m.glass->set_style(s,dark); m.style=style_revision; m.dark=dark; draw=true; }
                if(!draw && m.presents) continue;
                const D3D11_BOX box{UINT(m.rect.left-wide.left),UINT(m.rect.top-wide.top),0,UINT(m.rect.right-wide.left),UINT(m.rect.bottom-wide.top),1};
                device.context()->CopySubresourceRegion(m.input.get(),0,0,0,0,source->texture(),0,&box);
                m.glass->render(m.input.get());
                if(m.glass->present(m.chain.get(),0,UINT(m.rect.bottom-m.rect.top))) { ++m.presents; InterlockedExchange(&at.presented,ordinal); }
            }
        };
        // Not while the taskbar's runtime sees a full-screen window in front (2026-12-12): the read asks Windows for the
        // display configuration (QueryDisplayConfig and two DisplayConfigGetDeviceInfo), and six hosts doing so every
        // second under a game is a cost the game's frames share. The last answer holds, and the next read comes as soon
        // as the window goes.
        auto hdr_now=[&]{
            if(taskbar && lg_runtime::read32(taskbar->data().fullscreen_app)) hdr_read=0;
            else if(GetTickCount64()-hdr_read>=1000) { hdr_read=GetTickCount64();
                hdr=lg_live::in_hdr(window ? MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST) : MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY)); }
            return hdr; };
        for(;;) {
            if(current) current->beat();
            if(!border_logged && lg_live::border_answer(row,std::size(row))) { border_logged=true; log(row); }
            if(lg_live::colour_restart_line(colour_restarts_seen,row,std::size(row))) log(row);
            if(lg_capture::hung_line(hung_seen,back_seen,row,std::size(row))) log(row);
            if(std::filesystem::exists(stop_file)) { release(current,excluded,L"stop requested"); break; }
            // The taskbar session: found again whenever session.json names another one or its owner died.
            if(GetTickCount64()-session_read>=1000) {
                session_read=GetTickCount64();
                const auto named=current_session(state);
                const bool alive=taskbar && taskbar->owner_alive();
                if(!alive || named!=session) {
                    taskbar.reset(); session.clear();
                    if(!named.empty()) { try { taskbar=std::make_unique<lg_runtime::Channel>(named,false); session=named; style_revision=0; style_read=0;
                        swprintf_s(row,L"taskbar session %s",session.c_str()); log(row); } catch(...) { taskbar.reset(); } }
                    if((!taskbar || !taskbar->owner_alive()) && current) { release(current,excluded,L"no taskbar session"); reset_target(); }
                }
            }
            if(!taskbar || !taskbar->owner_alive()) { Sleep(200); continue; }
            // Style and the resolved backdrop from the taskbar session, twice a second.
            if(GetTickCount64()-style_read>=500) {
                style_read=GetTickCount64();
                lg_style::GlassStyle s; uint64_t revision{};
                if(taskbar->read_style(s,revision) && revision!=style_revision) {
                    style_revision=revision; style=s; shapes_due=true;
                    if(glass && current) glass->set_style(panel(rest_y>-100000 ? rest_y : current->channel->layout_y),lg_live::style_dark(style));
                }
                // The theme switched with no style change: the tint follows it at once (the panel's own
                // text has switched already).
                if(const bool dark_now=lg_live::style_dark(style);dark_now!=dark_seen) {
                    dark_seen=dark_now; log(dark_now ? L"theme dark: dark tint" : L"theme light: the style's tint");
                    if(glass && current) glass->set_style(panel(rest_y>-100000 ? rest_y : current->channel->layout_y),dark_now);
                }
                const bool want_still=lg_runtime::read32(taskbar->data().backdrop_still)!=0;
                if(want_still!=still) { still=want_still; log(still ? L"backdrop still" : L"backdrop live"); }
            }
            // In HDR: no plane while the panel is closed (one shown keeps its glass; its capture is made again).
            if(!shown && hdr_now()) {
                if(!hdr_told) { hdr_told=true; log(L"the monitor is in HDR: the native look, no glass, until it is out of HDR"); }
                if(current) { release(current,excluded,L"the monitor is in HDR"); reset_target(); }
                Sleep(200); continue;
            }
            if(hdr_told) { hdr_told=false; log(L"the monitor is out of HDR: the glass again");
                // A device made in HDR still sees its outputs as they were (its factory is no longer current).
                if(lg_live::device_stale(device)) renew(true,L"out of HDR, the device's adapters stale"); }
            if(!shown && lg_capture::hung()) {
                if(!capture_told) { capture_told=true; log(L"the capture service does not answer: the native look, no glass, until it answers"); }
                if(current) { release(current,excluded,L"the capture service does not answer"); reset_target(); }
                Sleep(200); continue;
            }
            if(capture_told) { capture_told=false; log(L"the capture service answers again: the glass again"); }
            // The shell host process: connect (admitted) or wait for one.
            if(!current || WaitForSingleObject(current->process,0)==WAIT_OBJECT_0) {
                if(current) { swprintf_s(row,L"%s pid=%lu ended",label(*target).c_str(),current->pid); log(row); current.reset(); reset_target(); }
                const DWORD pid=find_host_cached();
                if(!pid || pid==refused_pid || GetTickCount64()<retry_at) { Sleep(200); continue; }
                // Start: let a new process build its tree. Search: only while it is shown (a closed
                // Search is suspended and would not answer).
                // The admission's module hashes taken ahead (a suspended process's modules can be read), so
                // that the connect at the showing finds them kept (lg_shell::module_hash).
                if(pid!=preadmitted) { preadmitted=pid; try { lg_shell::admit_target(*target,pid,dll,test_mismatch); log(L"admission checked ahead of the showing"); } catch(...) {} }
                if(target->attach_when_shown) {
                    const bool awake_window_mode=target->window_mode() && !target->title_prefix && own_window_exists(*target,pid) && host_awake(pid);
                    if(!host_shown(*target,pid) && !awake_window_mode) { Sleep(15); continue; }
                    if(!host_shown(*target,pid)) log(L"connecting while another of the host's windows shows (it answers now)");
                }
                else Sleep(1500);
                try { current=attach(*target,pid,dll,surface,menu_surfaces,test_mismatch,fault_arg==L"tap" && connects==0,survey); }
                catch(lg_shell::Refusal const& e) {
                    swprintf_s(row,L"refused %s pid=%lu: %s",label(*target).c_str(),pid,widen(e.what()).c_str()); log(row);
                    if(e.changed) refused_pid=pid; else retry_at=GetTickCount64()+5000;
                }
                if(current) { ++connects; window=reinterpret_cast<HWND>(intptr_t(current->channel->window)); }
                else if(!refused_pid || refused_pid!=pid) retry_at=std::max(retry_at,GetTickCount64()+5000);
                continue;
            }
            auto& ch=*current->channel;
            // The TAP let go by itself: its thread failed (it gives everything back first), or it took
            // the beat for stopped. Connect again in 2 s; after 3 in one process that one stays native.
            if(const LONG tap_state=lg_runtime::read32(ch.state); tap_state!=lg_shell::inserted || lg_runtime::read32(ch.gave_back)) {
                const DWORD pid=current->pid; if(pid!=fault_pid) { fault_pid=pid; tap_faults=0; } ++tap_faults;
                swprintf_s(row,L"the TAP let go by itself: state=%ld step=%ld error=0x%08X gave_back=%ld (%u in pid=%lu)",tap_state,ch.step,unsigned(ch.error),ch.gave_back,tap_faults,pid); log(row);
                current.reset(); reset_target();
                if(tap_faults>=3) { refused_pid=pid; swprintf_s(row,L"%s pid=%lu stays native: its TAP let go 3 times",label(*target).c_str(),pid); log(row); }
                else retry_at=GetTickCount64()+2000;
                continue;
            }
            ch.need_clearance=LONG(std::lround(target->clearance*100)); // read by the TAP's walks
            // The radius Quick Settings' footer buttons are placed for: the largest candidate within
            // the style's radius in the round preset (lg_shell::Channel::footer_radius).
            { LONG radius_for=0; if(round_preset()) for(int i=0;i<lg_shell::radius_steps;++i) if(lg_shell::radius_step(i)<=style.radius+0.01F) radius_for=LONG(std::lround(lg_shell::radius_step(i)*100));
              ch.footer_radius=radius_for; }
            // Window mode (M4 S3): the glass is anchored to the plane's right edge (the TAP draws it
            // right-aligned) and keeps the widest size seen, so a narrower plane is the glass's
            // right-hand part: the cards, relative to the plane, move right by the difference.
            // Islands in DIPs.
            // The cards as reported (raw), and as drawn: larger by their growth, with their radius.
            auto raw_islands=[&]{
                std::array<lg_live::GlassRect,lg_shell::max_islands> rects{}; const float shift=float(LONG(width)-ch.width);
                for(int i=0;i<lg_shell::max_islands;++i) { auto const& r=ch.island[i]; if(r.width>0 && r.height>0)
                    rects[i]={(float(r.x)+shift)/scale,float(r.y)/scale,float(r.width)/scale,float(r.height)/scale,float(r.radius_percent)/100.0F}; }
                return rects;
            };
            auto islands_now=[&]{
                std::vector<lg_live::GlassRect> rects;
                for(int i=0;auto const& r:raw_islands()) { if(r.width>0) { const Sides g=card_r[i]>0 ? card_g[i] : Sides{};
                    rects.push_back({r.left-g[0],r.top-g[1],r.width+g[0]+g[2],r.height+g[1]+g[3],card_r[i]>0 ? card_r[i] : r.radius}); } ++i; }
                return rects;
            };
            // The largest candidate radius (up to the style's) for which every corner's content fits
            // within the free space on its two sides (rooms per side); the native radius in the classic
            // preset and until the TAP has measured. Each side grows by what its corners need, or by
            // the target's growth where the room allows (Quick Settings). only: that radius alone.
            auto choose=[&](int panel,float w,float h,float native,Sides room,float only=0) -> std::pair<float,Sides> {
                static constexpr int corner_sides[4][2]{{0,1},{2,1},{2,3},{0,3}}; // top-left, top-right, bottom-right, bottom-left
                std::pair<float,Sides> best{native,Sides{}};
                if(!round_preset() || lg_runtime::read32(ch.need_revision)==0) return best;
                for(int i=0;i<lg_shell::radius_steps;++i) {
                    const float R=lg_shell::radius_step(i);
                    if(R>style.radius+0.01F) break;
                    if(R<=native || (only>0 && std::abs(R-only)>0.01F)) continue;
                    // Evenly by the most demanding corner (a side short of room less), or by the
                    // target's growth where that is more; then at least what each corner needs.
                    float most=target->growth; for(int c=0;c<4;++c) most=std::max(most,float(ch.need[panel][c][i])/100.0F);
                    Sides g; for(int s=0;s<4;++s) g[s]=std::min(room[s],most);
                    bool fits=true;
                    for(int c=0;c<4 && fits;++c) {
                        const float n=float(ch.need[panel][c][i])/100.0F; const int a=corner_sides[c][0],b=corner_sides[c][1];
                        if(n>room[a] || n>room[b]) fits=false; else { g[a]=std::max(g[a],n); g[b]=std::max(g[b],n); }
                    }
                    if(!fits || R>std::min(w+g[0]+g[2],h+g[1]+g[3])/2) continue;
                    best={R,g};
                }
                return best;
            };
            // Tell the TAP (its tints follow, and in frame mode its sprite and clip).
            auto publish_shape=[&]{
                ch.shape_round=round_preset() ? 1 : 0;
                if(target->window_mode()) for(int i=0;i<lg_shell::max_islands;++i) { ch.shape_radius[i]=LONG(std::lround(card_r[i]*100)); for(int s=0;s<4;++s) ch.shape_grow[i][s]=LONG(std::lround(card_g[i][s]*100)); }
                else { ch.shape_radius[0]=LONG(std::lround(frame_r*100)); for(int s=0;s<4;++s) ch.shape_grow[0][s]=LONG(std::lround(frame_g[s]*100)); ch.shape_margin_px=margin_px; }
                MemoryBarrier(); shape_wait=InterlockedIncrement(&ch.shape_revision); shape_wait_at=GetTickCount64();
            };
            // Frame mode: the free space round the panel, inside its window and the monitor's work
            // area (Start: 12 DIP to the screen's left edge and to the taskbar), less 1 DIP. Measured
            // with the panel at rest only: closed, or settled after its slide (a layout pass during
            // the slide sees the panel still moved, and the margin went 0 and 13 px in turn,
            // rebuilding the glass twice per opening; 2026-11-22). Changes of less than 0.5 DIP are kept out.
            // The layout pass at the start of an opening comes before the window counts as shown,
            // with the panel still moved, so a layout pass may only widen the room; the panel at rest
            // after its slide sets it.
            auto measure_room=[&](LONG x,LONG y,bool at_rest) {
                RECT w{}; GetWindowRect(window,&w); MONITORINFO mi{}; mi.cbSize=sizeof(mi);
                if(!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi)) return;
                const LONG fx=w.left+x,fy=w.top+y;
                const LONG free=std::min({fx-std::max(w.left,mi.rcWork.left),fy-std::max(w.top,mi.rcWork.top),
                    std::min(w.right,mi.rcWork.right)-(fx+ch.width),std::min(w.bottom,mi.rcWork.bottom)-(fy+ch.height)});
                const float room=std::clamp(float(free)/(ch.scale_percent/100.0F)-1.0F,0.0F,24.0F);
                if(at_rest ? std::abs(room-frame_room)>=0.5F : room>=frame_room+0.5F) { frame_room=room; shapes_due=true; }
            };
            if(!target->window_mode() && window && !shown && ch.layout_revision!=room_seen && ch.width>0) { room_seen=ch.layout_revision; measure_room(ch.layout_x,ch.layout_y,false); }
            // Once per showing (Search's window stays uncloaked, not shown, while Start is open).
            if(window && !showing(window)) display_checked=false;
            else if(glass && window && !shown && !display_checked) {
                display_checked=true;
                const HMONITOR m=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST); MONITORINFO mi{}; mi.cbSize=sizeof(mi);
                if(m && GetMonitorInfoW(m,&mi)) {
                    if(!on_device_adapter(m)) {
                        renew(true,L"the monitor is not on the device's adapter");
                        if(!on_device_adapter(m)) throw std::runtime_error("the panel's monitor is not on the primary display's adapter");
                    }
                    else if(lg_live::device_stale(device)) renew(true,L"the device's adapters stale (a display change)");
                    else if(!EqualRect(&mi.rcMonitor,&monitor.rcMonitor)) renew(false,L"the monitor's size or place");
                }
            }
            const LONG want_margin=!target->window_mode() && round_preset() ? LONG(std::floor(frame_room*ch.scale_percent/100.0F)) : 0;
            // Plane size: swap chain, glass and capture column. A flyout window is resized while
            // hidden (Quick Settings is 360 DIP wide then, 452 shown) and uncloaked a moment before
            // it is widened again, for 50 ms or, on a busy PC, longer (2026-11-21): in window mode
            // the glass only grows, and only to a size seen while shown.
            // In height, window mode takes the monitor's at once: Quick Settings' plane grows taller
            // than its window with a sub-page open (1464 px on a 1440 px monitor, 2026-11-21), and
            // rows below the screen's edge are never seen. Nor wider than the monitor.
            LONG want_w=ch.width,want_h=ch.height;
            if(target->window_mode() && window && (!glass || want_w>LONG(width) || want_h>LONG(height))) {
                MONITORINFO mi{}; mi.cbSize=sizeof(mi);
                if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi)) {
                    want_w=std::min<LONG>(want_w,mi.rcMonitor.right-mi.rcMonitor.left); want_h=mi.rcMonitor.bottom-mi.rcMonitor.top; }
            }
            // The TAP writes the size before the scale: a size read without its scale waits for the
            // next frame. Built with scale 0 the glass refused its dimensions and the host ended,
            // leaving the first banners after a connect native for 6 s (2026-12-04).
            const bool resize=ch.width>=2 && ch.height>=2 && ch.scale_percent>0 && (target->window_mode()
                ? (!glass || want_w>LONG(width) || want_h>LONG(height)) && window && showing(window)
                : (UINT(ch.width+2*want_margin)!=width || UINT(ch.height+2*want_margin)!=height || !glass));
            // Frame mode: the plane's glass, inside the margin.
            auto frame_surface=[&]{ const float m=float(margin_px)/scale; Sides g; for(int s=0;s<4;++s) g[s]=std::min(frame_g[s],m);
                return lg_live::GlassRect{m-g[0],m-g[1],float(ch.width)/scale+g[0]+g[2],float(ch.height)/scale+g[1]+g[3],frame_r>0 ? frame_r : radius}; };
            if(resize) {
                if(target->window_mode()) { width=std::max<UINT>(width,UINT(want_w)); height=std::max<UINT>(height,UINT(want_h)); }
                else { margin_px=want_margin; width=UINT(ch.width+2*margin_px); height=UINT(ch.height+2*margin_px); }
                scale=ch.scale_percent/100.0F; radius=ch.radius_percent/100.0F;
                DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=width; desc.Height=height; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1;
                desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount=2; desc.Scaling=DXGI_SCALING_STRETCH;
                desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
                if(!chain) winrt::check_hresult(media->CreateSwapChainForCompositionSurfaceHandle(device.device(),surface,&desc,nullptr,chain.put()));
                else winrt::check_hresult(chain->ResizeBuffers(0,width,height,DXGI_FORMAT_UNKNOWN,0));
                RECT frame{}; GetWindowRect(window,&frame);
                lg_live::demand(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor),L"shell host monitor");
                if(target->window_mode()) { const LONG right=frame.left+ch.layout_x+ch.width; strip={right-LONG(width),monitor.rcMonitor.top,right,monitor.rcMonitor.bottom}; }
                else strip={frame.left+ch.layout_x-margin_px,monitor.rcMonitor.top,frame.left+ch.layout_x-margin_px+LONG(width),monitor.rcMonitor.bottom};
                if(strip.left<monitor.rcMonitor.left || strip.right>monitor.rcMonitor.right) { strip.left=monitor.rcMonitor.left; strip.right=strip.left+LONG(width); }
                source.reset(); input=nullptr;
                D3D11_TEXTURE2D_DESC td{}; td.Width=width; td.Height=height; td.MipLevels=1; td.ArraySize=1; td.Format=DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count=1; td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                winrt::check_hresult(device.device()->CreateTexture2D(&td,nullptr,input.put()));
                const LONG y=ch.layout_y; const float view_w=float(monitor.rcMonitor.right-monitor.rcMonitor.left)/scale,view_h=float(monitor.rcMonitor.bottom-monitor.rcMonitor.top)/scale;
                lg_live::OpticalGeometry geometry{0,0,float(width),float(height),scale,float(strip.left-monitor.rcMonitor.left)/scale,origin_y(y),view_w,view_h};
                glass=std::make_unique<lg_live::OpticalGlass>(device,width,height,geometry,panel(y),lg_live::style_dark(style),0,false);
                if(target->window_mode()) { applied_islands=islands_now(); glass->set_surfaces(applied_islands,{}); }
                else { glass->set_surfaces({frame_surface()},{}); publish_shape(); }
                ++rebuilds;
                swprintf_s(row,L"glass %ux%u scale=%.2f radius=%.1f column %ld..%ld%ls margin %ld px",width,height,scale,radius,strip.left,strip.right,
                    target->window_mode() ? L" (window mode)" : L"",margin_px); log(row);
                // Rebuilt while shown: the capture starts again at once (with the still backdrop the
                // window is excluded first). Until 2026-11-21 it started only at the next showing,
                // and the next frame used the capture that had just been let go (access violation).
                if(shown) {
                    if(still && !excluded) { excluded=affinity(*current,WDA_EXCLUDEFROMCAPTURE); if(excluded) DwmFlush(); }
                    // No capture of a panel that is not excluded from it (code review S2, 2026-12-03).
                    if(excluded) { if(make_source()) { discard=2; fresh=0; ++captures; } }
                    else { source.reset(); opening_glass=false; log(L"exclusion refused at a rebuild: no glass for the rest of this opening"); }
                }
            }
            // Not before the glass exists: Search is connected while shown, and the plane's size
            // comes a layout pass after that (S5).
            const bool now_shown=window && glass && showing(window) && !yielding(*target);
            if(now_shown && !shown) {
                shown=true; ++openings; InterlockedExchange(&ch.track,1); fresh=0; steady=0; first_present=0; opened_at=GetTickCount64(); presents_at_open=presents;
                // The shape in force where the cards are as last decided (an opening that decides
                // nothing before a sub-page opens kept no radius, and the sub-page took 56, 68, 48).
                opening_r={}; kept_told={}; opening_round={}; last_round_r={}; last_round_g={}; opening_side={}; hold_since=0;
                opening_radius=0; plan_at=opened_at; plan_decided=false;
                // These cards' remembered shape, from the first frame (above).
                if(target->window_mode() && round_preset()) if(auto m=recall(raw_islands())) {
                    bool differs=false; for(int i=0;i<lg_shell::max_islands;++i) { differs=differs || std::abs(card_r[i]-m->r[i])>0.01F; for(int s=0;s<4;++s) differs=differs || std::abs(card_g[i][s]-m->g[i][s])>0.05F; }
                    if(differs) {
                        card_r=m->r; card_g=m->g; for(int i=0;i<lg_shell::max_islands;++i) decided_size[i]=m->size[i];
                        publish_shape(); swprintf_s(row,L"opening with the shape remembered for these cards: radius %.0f, %.0f and %.0f",card_r[0],card_r[1],card_r[2]); log(row);
                    }
                }
                { const auto now_raw=raw_islands();
                  for(int i=0;i<lg_shell::max_islands;++i) if(now_raw[i].width>0 && card_r[i]>0 && std::abs(now_raw[i].width-decided_size[i][0])<0.5F && std::abs(now_raw[i].height-decided_size[i][1])<0.5F) {
                      opening_r[i]=card_r[i]; opening_size[i]=decided_size[i]; } }
                last_y=-100000; step_y=0; predicted=0; lead_max=0; island_updates=0; island_resizes=0;
                others_gone_at=0; frames_since_gone=0; waited_from=0;
                if(!excluded) { excluded=affinity(*current,WDA_EXCLUDEFROMCAPTURE); if(excluded) DwmFlush(); }
                // A panel that is not excluded from capture would be in its own backdrop (code review S2, 2026-12-03):
                // no capture is made or started again, and the panel keeps its native look for this opening.
                opening_glass=excluded;
                if(!opening_glass) log(L"exclusion refused: no glass at this opening");
                else if(!source) { if(make_source()) { discard=2; ++captures; } }
                else if(source->frozen()) { source->thaw(); discard=0; }
                if(openings<=2 || openings%50==0) { swprintf_s(row,L"opening %u (%s, excluded=%d)",openings,still ? L"still" : L"live",int(excluded)); log(row); }
                if(fault_arg==L"host" && openings==2) throw std::runtime_error("fault test: the host fails at its second opening");
            } else if(!now_shown && shown) {
                shown=false; ch.menu_ready=0; InterlockedExchange(&ch.track,0);
                if(source && !source->frozen()) source->freeze();
                // One line per opening: the evidence for the gate (M3 S7) and for daily use.
                wchar_t extra[260]{};
                // M5b S5: where the first island was last drawn in the glass (DIPs), and the glass's size.
                if(target->window_mode()) swprintf_s(extra,L", islands moved %u resized %u, glass builds %u, captures %u; island 1 drawn at %.1f,%.1f %.1fx%.1f r%.1f in a glass of %ux%u px (plane %ldx%ld px)",island_updates,island_resizes,rebuilds,captures,
                    applied_islands.empty() ? -1.0F : applied_islands[0].left,applied_islands.empty() ? -1.0F : applied_islands[0].top,applied_islands.empty() ? 0.0F : applied_islands[0].width,applied_islands.empty() ? 0.0F : applied_islands[0].height,applied_islands.empty() ? 0.0F : applied_islands[0].radius,width,height,ch.width,ch.height);
                swprintf_s(row,L"opening %u closed: shown %llu ms, presents %u, first present %lld ms, ahead %u (max %ld px)%ls",openings,GetTickCount64()-opened_at,
                    presents-presents_at_open,first_present ? (long long)(first_present-opened_at) : -1LL,predicted,lead_max,extra); log(row);
            }
            if(!shown || !glass || !source || !opening_glass) { ch.menu_ready=0; Sleep(8); continue; }
            bool changed=false;
            // A still screen sends no frames; that is not a broken capture (S4).
            if(!source->frozen() && GetTickCount64()-source->last_arrival()>1000) source->reset_epoch();
            if(!source->frozen() && source->poll()) {
                if(discard) --discard;
                else {
                    changed=true; ++fresh;
                    if(others_gone_at) ++frames_since_gone;
                }
            }
            // Still: the picture is kept from the third clean frame, but only once no other shell
            // panel is on screen: two frames composed after the last one went, or 150 ms after it
            // when the screen sends no more. Checked on every loop, not only on a frame.
            if(still && !source->frozen() && fresh>=3) {
                const auto now=GetTickCount64();
                if(!other_panel().empty()) { if(!waited_from) waited_from=now; others_gone_at=0; frames_since_gone=0; }
                else {
                    if(!others_gone_at) others_gone_at=now;
                    if(!waited_from || frames_since_gone>=2 || now-others_gone_at>=150) {
                        if(waited_from) { swprintf_s(row,L"still picture waited %llu ms for another panel to close",now-waited_from); log(row); }
                        source->freeze(); ++stills; waited_from=0;
                        if(excluded) { if(affinity(*current,WDA_NONE)) excluded=false; else log(L"exclusion lift refused"); }
                    }
                }
            }
            if(target->menus>0) serve_menus(changed);
            const LONG sequence=lg_runtime::read32(ch.frame_sequence);
            const LONG y=sequence>0 ? ch.frame_y : ch.layout_y;
            if(sequence>0) {
                RECT w{}; GetWindowRect(window,&w);
                // Window mode: the glass's column is anchored to the plane's right edge.
                const LONG left=target->window_mode() ? w.left+ch.frame_x+ch.width-LONG(width) : w.left+ch.frame_x-margin_px;
                if(left!=strip.left && left>=monitor.rcMonitor.left && left+LONG(width)<=monitor.rcMonitor.right) {
                    // Excluded first, then the new capture (code review S2, 2026-12-03: the capture was made before).
                    if(still && !excluded) { excluded=affinity(*current,WDA_EXCLUDEFROMCAPTURE); if(excluded) DwmFlush(); }
                    strip.left=left; strip.right=left+LONG(width);
                    if(excluded) { if(make_source()) { discard=2; fresh=0; ++captures; } }
                    else { source.reset(); opening_glass=false; log(L"exclusion refused at a column move: no glass for the rest of this opening"); }
                    glass->set_light_origin(float(strip.left-monitor.rcMonitor.left)/scale,origin_y(y));
                    swprintf_s(row,L"column moved to %ld..%ld",strip.left,strip.right); log(row);
                    if(!source) continue;
                }
            }
            if(sequence!=seen_sequence) {
              // The step per UI frame, also when a sample was missed between two loops.
              const LONG frames=seen_sequence>=0 ? std::max<LONG>(1,sequence-seen_sequence) : 1;
              seen_sequence=sequence; sample_qpc=qpc_now();
              if(y!=last_y) { step_y=last_y>-100000 ? (y-last_y)/frames : 0; last_y=y; changed=true; steady=0; }
              else { step_y=0; if(++steady==6 && !target->window_mode()) measure_room(ch.frame_x,y,true);
                if(steady==6 && y!=settled_y) {
                settled_y=y; rest_y=y; glass->set_light_origin(float(strip.left-monitor.rcMonitor.left)/scale,origin_y(y));
                glass->set_style(panel(y),lg_live::style_dark(style)); changed=true;
            } } }
            // The shape, chosen again when the TAP's measure, the style or the cards change; in window
            // mode only while the cards are at rest (a slide would change the free space round them).
            if(target->window_mode()) {
                const auto raw=raw_islands();
                if(raw!=still_raw) { still_raw=raw; islands_still=0; still_at=GetTickCount64(); } else if(sequence!=still_sequence) { still_sequence=sequence; ++islands_still; }
                // At rest: unmoved for 100 ms, not for 3 frames. The end of Notification Center's slide
                // held a place 3 px short of its rest for 3 frames (240 Hz), the host decided there
                // with 2.4 DIP less room on the right, and no frame came after the last move to decide
                // again at the rest (the 50 openings of 2026-11-22: right growth 6.9, then 5.4, 4.6).
                // And over 6 frames of the shell's own (M4 S8): during the TAP's first walk after a
                // connect the shell's UI thread reports nothing for a while, so 100 ms passed with
                // Notification Center's cards still sliding, the host decided radius 32, and 28 at the
                // real rest 160 ms later, so the corner radius could change during the first opening.
                // Or unmoved for 500 ms regardless of frame count (M5b S5, 2026-11-25: reproduced with
                // the backdrop frozen): once a banner has slid in
                // XAML draws nothing more, so few UI frames came (44 presents in 7.7 s), the cards never
                // counted as at rest, and the banner kept a shape remembered from before the corner
                // measure (radius 68 with no growth) for its whole showing.
                const bool at_rest=(GetTickCount64()-still_at>=100 && islands_still>=6) || GetTickCount64()-still_at>=500;
                const LONG measured=lg_runtime::read32(ch.need_revision);
                // Only with every card inside its window. At an opening a card waits, still, where its
                // slide begins (Quick Settings below the screen, Notification Center past the window's
                // right edge), with no room on that side: deciding there took Quick Settings' bottom
                // growth to 0 and its radius down to 12, and quick openings kept it there (seen after the
                // recording test on 2026-11-22).
                bool inside=true;
                { const float left=float(LONG(width)-ch.width)/scale,right=float(width)/scale,bottom=float(ch.height)/scale;
                  for(auto const& r:raw) if(r.width>0 && (r.left<left-0.5F || r.top<-0.5F || r.left+r.width>right+0.5F || r.top+r.height>bottom+0.5F)) inside=false; }
                const float shift=float(LONG(width)-ch.width)/scale,pw=float(width)/scale,ph=float(ch.height)/scale;
                // The free space on each side of a card, inside the window (24 DIP at most).
                auto room_of=[&](int i) {
                    auto const& r=raw[i];
                    Sides room{r.left-shift,r.top,pw-(r.left+r.width),ph-(r.top+r.height)}; for(auto& v:room) v=std::min(v,24.0F);
                    // Keep facing sides of separate cards at least 6 DIP apart to avoid a liquid bridge
                    // (2026-11-21).
                    for(int j=0;j<lg_shell::max_islands;++j) if(j!=i && raw[j].width>0) {
                        auto const& o=raw[j]; auto half=[](float gap){ return (gap-6.0F)/2+1.0F; };
                        if(o.top>=r.top+r.height) room[3]=std::min(room[3],half(o.top-(r.top+r.height)));
                        else if(o.top+o.height<=r.top) room[1]=std::min(room[1],half(r.top-(o.top+o.height)));
                        else if(o.left>=r.left+r.width) room[2]=std::min(room[2],half(o.left-(r.left+r.width)));
                        else if(o.left+o.width<=r.left) room[0]=std::min(room[0],half(r.left-(o.left+o.width)));
                    }
                    for(auto& v:room) v=std::max(0.0F,v-1.0F);
                    // The screen's edge and the taskbar's (the window's right and bottom edges for
                    // both flyouts): the glass stays edge_right and edge_bottom clear of them
                    // (Notification Center's right side: 12 DIP free, 6.9 grown by what its
                    // corners need, 5.1 clear). On 2026-11-22, Quick Settings' right clearance was set to
                    // match Notification Center plus 2 DIP, and its bottom was moved up 3 DIP. Its 24 DIP
                    // growth had taken it to 1 DIP from both edges. Kept out of
                    // the corners' needs too (without the media card R 52 alone wanted 9.6 DIP
                    // on the right), so a smaller radius is taken instead.
                    room[2]=std::clamp(pw-(r.left+r.width)-target->edge_right,0.0F,room[2]);
                    room[3]=std::clamp(ph-(r.top+r.height)-target->edge_bottom,0.0F,room[3]);
                    return room;
                };
                if(target->growth>0 && round_preset()) {
                    // Quick Settings (M4 S5, Bluetooth page observed at radius 16):
                    // each side grows by its growth as far as the room lets it, whatever the radius
                    // (the plan), and the TAP measures from there. With the music card shown the main
                    // card grows 3 DIP up (the gap to it); a sub-page hides the music card, and the
                    // host decided at once from a measure made with the home page's plan, which put the
                    // header's switch 20 DIP too near the top: radius 16, then 52 a walk later, and on
                    // the way home 28, then 40.
                    // A new page (a card's size changed, or a card came or went) is planned at once,
                    // not at rest: the glass grows by the plan with the radius it has, with the
                    // window's height, which snaps in one frame. The radius is decided once the TAP
                    // has measured the page with that plan and found it stable (the same twice, and
                    // nothing left to change), at rest; or one second after the plan.
                    std::array<Sides,lg_shell::max_islands> rooms{}; std::array<std::array<LONG,4>,lg_shell::max_islands> plan{};
                    for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0) { rooms[i]=room_of(i); for(int k=0;k<4;++k) plan[i][k]=LONG(std::lround(std::min(rooms[i][k],target->growth)*100)); }
                    bool plan_new=false,sizes_new=false;
                    for(int i=0;i<lg_shell::max_islands;++i) {
                        for(int k=0;k<4;++k) plan_new=plan_new || ch.plan_grow[i][k]!=plan[i][k];
                        auto const& a=raw[i]; auto const& b=planned_raw[i];
                        sizes_new=sizes_new || (a.width>0)!=(b.width>0) || (a.width>0 && (std::abs(a.width-b.width)>=0.5F || std::abs(a.height-b.height)>=0.5F));
                    }
                    if(inside && (sizes_new || (at_rest && plan_new))) {
                        planned_raw=raw; plan_at=GetTickCount64(); plan_decided=false;
                        for(int i=0;i<lg_shell::max_islands;++i) for(int k=0;k<4;++k) ch.plan_grow[i][k]=plan[i][k];
                        float now_r=0; for(float r:card_r) now_r=std::max(now_r,r);
                        // The radius remembered for these cards, within the opening's (above).
                        if(auto m=recall(raw)) { float was=0; for(float r:m->r) was=std::max(was,r); if(was>0) now_r=opening_radius>0 ? std::min(was,opening_radius) : was; }
                        for(int i=0;i<lg_shell::max_islands;++i) {
                            if(raw[i].width<=0) { card_r[i]=0; card_g[i]={}; }
                            else if(now_r>0) { card_r[i]=now_r; for(int k=0;k<4;++k) card_g[i][k]=plan[i][k]/100.0F; }
                        }
                        publish_shape();
                        if(plans_told<200) { ++plans_told;
                            swprintf_s(row,L"plan: card 1 %.0fx%.0f grow %.1f,%.1f,%.1f,%.1f; card 2 %.0fx%.0f grow %.1f,%.1f,%.1f,%.1f; card 3 %.0fx%.0f grow %.1f,%.1f,%.1f,%.1f; radius %.0f until measured",
                                raw[0].width,raw[0].height,plan[0][0]/100.0,plan[0][1]/100.0,plan[0][2]/100.0,plan[0][3]/100.0,raw[1].width,raw[1].height,
                                plan[1][0]/100.0,plan[1][1]/100.0,plan[1][2]/100.0,plan[1][3]/100.0,raw[2].width,raw[2].height,
                                plan[2][0]/100.0,plan[2][1]/100.0,plan[2][2]/100.0,plan[2][3]/100.0,now_r); log(row); }
                    }
                    bool plan_measured=true;
                    for(int i=0;i<lg_shell::max_islands;++i) for(int k=0;k<4;++k) plan_measured=plan_measured && lg_runtime::read32(ch.need_plan[i][k])==ch.plan_grow[i][k];
                    const bool stable=plan_measured && lg_runtime::read32(ch.need_stable)!=0;
                    const bool late=GetTickCount64()-plan_at>=1000;
                    const bool due=at_rest && inside && !sizes_new && (shapes_due || measured!=need_seen || raw!=decided_raw || !plan_decided);
                    if(due && lg_runtime::read32(ch.need_revision)>0 && (stable || (late && plan_measured))) {
                        shapes_due=false; need_seen=measured; decided_raw=raw; MemoryBarrier();
                        auto before_r=card_r; auto before_g=card_g;
                        // The largest radius within the style's and the opening's at which every card
                        // that can be round fits; a card that fits none keeps its own corner (the
                        // music card does not take the main card with it), or within the opening the
                        // shape it had.
                        const float cap=opening_radius>0 ? std::min(style.radius,opening_radius) : style.radius;
                        auto fits=[&](int i,float R,Sides& g) { const auto [r,gg]=choose(i,raw[i].width,raw[i].height,raw[i].radius,rooms[i],R); g=gg; return std::abs(r-R)<0.01F; };
                        std::array<bool,lg_shell::max_islands> can{};
                        for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0) for(int k=lg_shell::radius_steps-1;k>=0 && !can[i];--k) {
                            const float R=lg_shell::radius_step(k); Sides g; if(R<=cap+0.01F && fits(i,R,g)) can[i]=true; }
                        float R=0; std::array<Sides,lg_shell::max_islands> gs{};
                        for(int k=lg_shell::radius_steps-1;k>=0 && R<=0;--k) {
                            const float r=lg_shell::radius_step(k); if(r>cap+0.01F) continue;
                            bool all=true,any=false; for(int i=0;i<lg_shell::max_islands && all;++i) if(raw[i].width>0 && can[i]) { any=true; all=fits(i,r,gs[i]); }
                            if(all && any) R=r;
                        }
                        for(int i=0;i<lg_shell::max_islands;++i) {
                            if(raw[i].width<=0) { card_r[i]=0; card_g[i]={}; }
                            else if(can[i] && R>0) { card_r[i]=R; card_g[i]=gs[i]; }
                            else if(!(opening_radius>0 && card_r[i]>0)) { card_r[i]=0; card_g[i]={}; }
                            // The plan's growth (rounded to 0.01 DIP) and the decision's differ by less than
                            // that: kept, so nothing is published again for it.
                            if(card_r[i]>0 && std::abs(card_r[i]-before_r[i])<0.01F) for(int k=0;k<4;++k) if(std::abs(card_g[i][k]-before_g[i][k])<0.05F) card_g[i][k]=before_g[i][k];
                        }
                        // The opening's radius: once a stable measure confirms the radius in force. Not from
                        // the decision that makes the cards round: their tints and footer go out only
                        // then, and the first opening after a connect took 28, which then held the whole
                        // opening though 40 fitted a walk later.
                        bool confirmed=R>0; for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && can[i]) confirmed=confirmed && std::abs(before_r[i]-R)<0.01F;
                        if(confirmed && stable && opening_radius<=0) { opening_radius=R; if(plans_told<200) { swprintf_s(row,L"opening radius %.0f",R); log(row); } }
                        for(int i=0;i<lg_shell::max_islands;++i) decided_size[i]={raw[i].width,raw[i].height};
                        if(!plan_decided && plans_told<200) { swprintf_s(row,L"measured %llu ms after the plan%ls: radius %.0f%ls",GetTickCount64()-plan_at,stable ? L"" : L" (not stable)",R,
                            opening_radius>0 && R<opening_radius ? L" (smaller than the opening's)" : L""); log(row); }
                        plan_decided=true;
                        if(stable) remember(raw);
                        if(lg_runtime::read32(ch.need_revision)>0) for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]<=0) {
                            swprintf_s(row,L"card %d stays native: room %.1f,%.1f,%.1f,%.1f; need at 28 DIP %.1f,%.1f,%.1f,%.1f",i+1,rooms[i][0],rooms[i][1],rooms[i][2],rooms[i][3],
                                ch.need[i][0][5]/100.0,ch.need[i][1][5]/100.0,ch.need[i][2][5]/100.0,ch.need[i][3][5]/100.0); log(row);
                        }
                        if(card_r!=before_r || card_g!=before_g || ch.shape_round!=1) {
                            publish_shape();
                            swprintf_s(row,L"shape round: card 1 radius %.0f grow %.1f,%.1f,%.1f,%.1f; card 2 radius %.0f grow %.1f,%.1f,%.1f,%.1f; card 3 radius %.0f grow %.1f,%.1f,%.1f,%.1f",
                                card_r[0],card_g[0][0],card_g[0][1],card_g[0][2],card_g[0][3],card_r[1],card_g[1][0],card_g[1][1],card_g[1][2],card_g[1][3],
                                card_r[2],card_g[2][0],card_g[2][1],card_g[2][2],card_g[2][3]); log(row);
                        }
                    }
                } else {
                // A measure taken while the TAP was still changing the layout (a page switch) is not
                // decided on while the cards are round: it waits for a settled one, 600 ms at most
                // (lg_shell::Channel::need_settled).
                // Not before the TAP's first measure in this connection: without one the choice is the
                // card's own shape, which took a remembered radius 44 to native for a frame (M4 S8).
                const bool due=at_rest && inside && measured>0 && (shapes_due || measured!=need_seen || raw!=decided_raw);
                bool round_now=false; for(int i=0;i<lg_shell::max_islands;++i) round_now=round_now || card_r[i]>0;
                const bool unsettled=due && !shapes_due && round_now && lg_runtime::read32(ch.need_settled)==0;
                if(!unsettled) hold_since=0; else if(!hold_since) hold_since=GetTickCount64();
                if(due && !(unsettled && GetTickCount64()-hold_since<600)) {
                    hold_since=0;
                    shapes_due=false; need_seen=measured; decided_raw=raw; MemoryBarrier();
                    auto before_r=card_r; auto before_g=card_g; std::array<Sides,lg_shell::max_islands> rooms{}; bool plan_changed=false;
                    for(int i=0;i<lg_shell::max_islands;++i) {
                        auto const& r=raw[i];
                        if(r.width<=0) { card_r[i]=0; card_g[i]={}; for(auto& v:ch.plan_grow[i]) if(v) { v=0; plan_changed=true; } continue; }
                        const Sides room=room_of(i); rooms[i]=room;
                        // A target that grows by its own growth as far as the room lets it (Quick
                        // Settings) grows by that whatever the radius: the TAP measures from there.
                        for(int s=0;s<4;++s) {
                            const LONG plan=round_preset() && target->growth>0 ? LONG(std::lround(std::min(room[s],target->growth)*100)) : 0;
                            if(ch.plan_grow[i][s]!=plan) { ch.plan_grow[i][s]=plan; plan_changed=true; }
                        }
                        const auto [R,g]=choose(i,r.width,r.height,r.radius,room);
                        const bool own=std::abs(R-r.radius)<0.01F && std::max({g[0],g[1],g[2],g[3]})<0.01F; card_r[i]=own ? 0 : R; card_g[i]=own ? Sides{} : g;
                    }
                    // Within an opening, a card of another size keeps the opening's radius or goes smaller (above).
                    for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]>0) {
                        const bool same_size=std::abs(raw[i].width-opening_size[i][0])<0.5F && std::abs(raw[i].height-opening_size[i][1])<0.5F;
                        // The radius in force, not a smaller one just measured: at the same size it does not drop (below).
                        // Notification Center with a notification in its bottom corner measured 20 while 44 stayed; the
                        // 20, noted here, was then kept for the shorter panel after Clear all (2026-12-23).
                        if(opening_r[i]<=0 || same_size) { opening_r[i]=same_size ? std::max(card_r[i],before_r[i]) : card_r[i]; opening_size[i]={raw[i].width,raw[i].height}; continue; }
                        if(card_r[i]<=opening_r[i]+0.01F) continue;
                        const float wanted=card_r[i]; card_r[i]=0; card_g[i]={};
                        for(int k=lg_shell::radius_steps-1;k>=0;--k) {
                            const float R=lg_shell::radius_step(k); if(R>opening_r[i]+0.01F) continue;
                            const auto [r,g]=choose(i,raw[i].width,raw[i].height,raw[i].radius,rooms[i],R);
                            if(std::abs(r-R)<0.01F) { card_r[i]=R; card_g[i]=g; break; }
                        }
                        if(!kept_told[i]) { kept_told[i]=true; swprintf_s(row,L"card %d of another size within the opening (%.0fx%.0f): radius %.0f kept (%.0f would fit)",i+1,raw[i].width,raw[i].height,card_r[i],wanted); log(row); }
                    }
                    // One radius for the window's cards that can be round: the smallest chosen, each
                    // grown by what that radius needs for it (Notification Center's two cards chose 24
                    // and 44). A card that fits no round radius keeps its own corner alone; it no
                    // longer takes the others with it (Quick Settings with its media card, 2026-11-22).
                    float common=1e9F; for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]>0) common=std::min(common,card_r[i]);
                    for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]>0) {
                        const auto [R,g]=choose(i,raw[i].width,raw[i].height,raw[i].radius,rooms[i],common);
                        if(std::abs(R-common)<0.01F) { card_r[i]=common; card_g[i]=g; } else { card_r[i]=0; card_g[i]={}; }
                    }
                    // While a card keeps its size and radius its growth only goes up (2026-11-22:
                    // Notification Center's top card grown by 6.9 DIP measured as needing none, and
                    // not grown as needing 6.9, and swung between the two about three times a second).
                    // A card whose content changes changes size, and is decided afresh.
                    for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]>0 && std::abs(card_r[i]-before_r[i])<0.01F
                        && std::abs(raw[i].width-decided_size[i][0])<0.5F && std::abs(raw[i].height-decided_size[i][1])<0.5F)
                        for(int s=0;s<4;++s) card_g[i][s]=std::max(card_g[i][s],std::min(before_g[i][s],rooms[i][s]));
                    // Within an opening (M4 S5, 2026-11-22): switching between the home page and sub-pages
                    // caused flashing and width changes. A card that has been
                    // round stays round (a measure that fitted no radius for a moment took it to its own
                    // 360 DIP shape for 150 ms); while it keeps the size of the last decision its radius
                    // does not drop (it went 56, 40, 28 in half a second after a switch); and its
                    // sideways growth does not shrink.
                    if(round_preset()) for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0) {
                        const bool same_size=std::abs(raw[i].width-decided_size[i][0])<0.5F && std::abs(raw[i].height-decided_size[i][1])<0.5F;
                        if(card_r[i]<=0 && opening_round[i]) { card_r[i]=last_round_r[i]; card_g[i]=last_round_g[i]; }
                        else if(card_r[i]>0 && same_size && before_r[i]>card_r[i]+0.01F) {
                            const auto [R,g]=choose(i,raw[i].width,raw[i].height,raw[i].radius,rooms[i],before_r[i]);
                            // Kept only while its growth still has room: a banner arriving above or
                            // below takes the room away, and the kept 52 DIP shape (10 DIP grown)
                            // touched the new banner's glass (2026-12-04, stacked banners).
                            bool room_left=true; for(int s=0;s<4;++s) room_left=room_left && before_g[i][s]<=rooms[i][s]+0.05F;
                            if(std::abs(R-before_r[i])<0.01F) { card_r[i]=R; card_g[i]=g; }
                            else if(room_left) { card_r[i]=before_r[i]; card_g[i]=before_g[i]; }
                        }
                        if(card_r[i]>0) {
                            if(opening_round[i]) for(int s:{0,2}) card_g[i][s]=std::max(card_g[i][s],std::min(opening_side[i][s],rooms[i][s]));
                            opening_round[i]=true; last_round_r[i]=card_r[i]; last_round_g[i]=card_g[i];
                            for(int s:{0,2}) opening_side[i][s]=std::max(opening_side[i][s],card_g[i][s]);
                        }
                    }
                    // Stacked banners: one width for all. A banner that came first keeps its sideways
                    // growth (above) and a later one, decided with less room above and below, took a
                    // smaller radius with 2 DIP growth: 384 and 368 DIP wide in one stack (2026-12-04).
                    if(round_preset() && target->cards_change) {
                        Sides most{}; for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]>0) for(int s:{0,2}) most[s]=std::max(most[s],card_g[i][s]);
                        for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]>0) for(int s:{0,2}) card_g[i][s]=std::max(card_g[i][s],std::min(most[s],rooms[i][s]));
                    }
                    for(int i=0;i<lg_shell::max_islands;++i) decided_size[i]={raw[i].width,raw[i].height};
                    if(round_preset() && lg_runtime::read32(ch.need_revision)>0 && !unsettled) remember(raw);
                    // Why a card stays native in the round preset: its free space per side and its
                    // corners' needs at 28 DIP.
                    if(round_preset() && lg_runtime::read32(ch.need_revision)>0) for(int i=0;i<lg_shell::max_islands;++i) if(raw[i].width>0 && card_r[i]<=0) {
                        swprintf_s(row,L"card %d stays native: room %.1f,%.1f,%.1f,%.1f; need at 28 DIP %.1f,%.1f,%.1f,%.1f",i+1,rooms[i][0],rooms[i][1],rooms[i][2],rooms[i][3],
                            ch.need[i][0][5]/100.0,ch.need[i][1][5]/100.0,ch.need[i][2][5]/100.0,ch.need[i][3][5]/100.0); log(row);
                    }
                    if(card_r!=before_r || card_g!=before_g || ch.shape_round!=LONG(round_preset())) {
                        publish_shape();
                        swprintf_s(row,L"shape %ls: card 1 radius %.0f grow %.1f,%.1f,%.1f,%.1f; card 2 radius %.0f grow %.1f,%.1f,%.1f,%.1f; card 3 radius %.0f grow %.1f,%.1f,%.1f,%.1f",round_preset() ? L"round" : L"classic",
                            card_r[0],card_g[0][0],card_g[0][1],card_g[0][2],card_g[0][3],card_r[1],card_g[1][0],card_g[1][1],card_g[1][2],card_g[1][3],
                                card_r[2],card_g[2][0],card_g[2][1],card_g[2][2],card_g[2][3]); log(row);
                    }
                    else if(plan_changed) publish_shape(); // the TAP walks again on a new revision and measures from the plan
                }
                }
            } else if(glass) {
                const LONG measured=lg_runtime::read32(ch.need_revision);
                if(shapes_due || measured!=need_seen) {
                    shapes_due=false; need_seen=measured; MemoryBarrier();
                    const float room=std::min(frame_room,float(margin_px)/scale);
                    const auto [R,g]=choose(0,float(ch.width)/scale,float(ch.height)/scale,radius,Sides{room,room,room,room});
                    if(R!=frame_r || g!=frame_g || ch.shape_round!=LONG(round_preset())) {
                        frame_r=R; frame_g=g; glass->set_surfaces({frame_surface()},{}); publish_shape(); changed=true;
                        swprintf_s(row,L"shape %ls: radius %.0f grow %.1f,%.1f,%.1f,%.1f (free %.1f DIP, margin %ld px)",round_preset() ? L"round" : L"classic",
                            frame_r,frame_g[0],frame_g[1],frame_g[2],frame_g[3],frame_room,margin_px); log(row);
                    }
                }
            }
            // Window mode: the cards as they are now (a slide moves them, a new notification or a
            // sub-page resizes them): new shapes for the same glass, no new capture or swap chain.
            if(target->window_mode()) {
                if(auto rects=islands_now(); rects!=applied_islands) {
                    bool resized=rects.size()!=applied_islands.size();
                    for(size_t i=0;!resized && i<rects.size();++i) resized=rects[i].width!=applied_islands[i].width || rects[i].height!=applied_islands[i].height;
                    if(resized) { ++island_resizes; if(island_resizes<=20) { swprintf_s(row,L"islands now %zu:%ls",rects.size(),[&]{ std::wstring s; for(auto const& r:rects) { wchar_t t[64]; swprintf_s(t,L" %.0fx%.0f at %.0f,%.0f",r.width,r.height,r.left,r.top); s+=t; } return s; }().c_str()); log(row); } }
                    applied_islands=std::move(rects); glass->set_surfaces(applied_islands,{}); ++island_updates; changed=true;
                }
            }
            // The native acrylic goes once glass frames have been on screen 40 ms (as with flyouts).
            // Checked on every loop, not only after a present: with the still backdrop the picture
            // is kept after three frames and a window that does not move sends no more, so at the
            // first opening after connecting the 40 ms were never reached (M4 S3) and that opening
            // stayed native.
            if(!hidden_native && presents>=2 && GetTickCount64()-first_present>=40) { InterlockedExchange(&ch.hide_native,1); hidden_native=true; log(L"native acrylic hidden"); }
            // Frame mode: a new shape is drawn once the TAP has set the sprite and clip for it (300 ms at most).
            if(!target->window_mode() && shape_wait && lg_runtime::read32(ch.shape_done)<shape_wait && GetTickCount64()-shape_wait_at<300) { force_present=changed || force_present; nap(1000); continue; }
            if(force_present) { changed=true; force_present=false; }
            if(!changed || fresh==0) { nap(1000); continue; }
            // Where the panel will be when this present is shown: one step further for every
            // vertical blank between the sample and the present (the render's own time included).
            LONG cut_y=y;
            if(step_y) {
                DWM_TIMING_INFO timing{}; timing.cbSize=sizeof(timing);
                if(SUCCEEDED(DwmGetCompositionTimingInfo(nullptr,&timing)) && timing.qpcRefreshPeriod>0) {
                    const long long period=(long long)timing.qpcRefreshPeriod,base=(long long)timing.qpcVBlank;
                    const long long blanks=floor_div(qpc_now()+render_cost-base,period)-floor_div(sample_qpc-base,period);
                    if(blanks>0 && blanks<=3) {
                        cut_y=y+step_y*LONG(blanks);
                        // Never past the panel's resting place when moving towards it (known from the last opening).
                        if(rest_y>-100000 && (y-rest_y)*step_y<0 && (cut_y-rest_y)*step_y>0) cut_y=rest_y;
                        ++predicted; lead_max=std::max<LONG>(lead_max,std::abs(cut_y-y));
                    }
                }
            }
            const long long render_start=qpc_now();
            RECT frame{}; GetWindowRect(window,&frame);
            // The cut follows the panel also while part of it is still below the screen's edge: only
            // the rows on the monitor are copied (until 2026-11-21 the cut was held at the lowest
            // full-height position, so the backdrop rode up with the panel at the start of the slide).
            const LONG monitor_h=monitor.rcMonitor.bottom-monitor.rcMonitor.top,top=frame.top+cut_y-margin_px-monitor.rcMonitor.top;
            const LONG from=std::max<LONG>(top,0),to=std::min<LONG>(top+LONG(height),monitor_h);
            if(to<=from) { nap(1000); continue; } // nothing of the panel on the monitor yet
            const D3D11_BOX box{UINT(strip.left-wide.left),UINT(from),0,UINT(strip.left-wide.left)+width,UINT(to),1};
            device.context()->CopySubresourceRegion(input.get(),0,0,UINT(from-top),0,source->texture(),0,&box);
            glass->render(input.get());
            const bool shown_now=glass->present(chain.get(),0,height);
            render_cost=(render_cost*7+(qpc_now()-render_start))/8;
            if(shown_now) {
                ++presents; if(!first_present) first_present=GetTickCount64();
            }
        }
        swprintf_s(row,L"done connects=%u openings=%u presents=%u still_pictures=%u",connects,openings,presents,stills); log(row);
        CloseHandle(surface); for(HANDLE h:menu_surfaces) if(h) CloseHandle(h);
        return 0;
    } catch(winrt::hresult_error const& e) {
        // The monitor went into HDR while a capture was being made (the check above is once a second): the native
        // look back, and exit 3, which the supervisor does not count as an early end.
        // Or Windows' capture service stopped answering (capture_guard.hpp): the same, exit 3.
        if(int32_t(e.code())==int32_t(lg_live::hdr_monitor) || int32_t(e.code())==int32_t(lg_capture::k_hung)) {
            wchar_t why[300]; swprintf_s(why,L"%s: the native look (exit 3, not a fault)",e.message().c_str()); log(why);
            try { release(current,excluded,int32_t(e.code())==int32_t(lg_capture::k_hung) ? L"the capture service does not answer" : L"the monitor is in HDR"); } catch(...) {}
            return 3;
        }
        wchar_t row[300]; swprintf_s(row,L"FAIL 0x%08X %s",unsigned(e.code()),e.message().c_str()); log(row); }
    catch(std::exception const& e) { log(L"FAIL "+widen(e.what())); }
    catch(...) { log(L"FAIL unknown exception"); }
    try { release(current,excluded,L"after the fault"); } catch(...) {}
    return 1;
}
