// Experimental (LG_RUNTIME_FLYOUTS): glass behind the tray overflow flyout and behind the
// taskbar's window preview (the hover flyout). Both are XAML islands on the taskbar's thread.
// The flyout island is reported by XAML diagnostics only after its first open, which is after
// the product TAP released its references. So a short-lived second connection (LocatorTap in
// runtime_diagnostics.cpp) is made when the flyout window is first seen visible; it hands the
// flyout root to this registry and releases. The surface lives only while the window is shown.
// A flyout fault never ends the session: the flyout goes back to native.
#pragma once
#include "taskbar_surface.hpp"
#include "crash_record.hpp"
#include "surface_families.hpp"
#include "wallpaper_image.hpp"
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.Devices.Input.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.System.Threading.h>
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace lg_flyout {
using Grid=winrt::Windows::UI::Xaml::Controls::Grid;
inline constexpr wchar_t overflow_window_class[]=L"TopLevelWindowForOverflowXamlIsland";
// The window preview's host: this class, no title, on the taskbar's thread, the size of the
// screen. (Task View and Alt+Tab use the class too, with titles, on another thread.)
inline constexpr wchar_t preview_window_class[]=L"XamlExplorerHostIslandWindow";
// The newer taskbar (25H2/26H2, lg_layout::newer_taskbar) shows the same preview island (Taskbar.FlyoutFrame >
// Canvas #HoverFlyoutCanvas > Grid #HoverFlyoutGrid, the screen's size) through a windowed popup of the taskbar's
// thread: this class, a rectangle of no size at 0,0, a new window at each opening (2026-12-15 survey on 26H2 M,
// docs/taskbar-26h2-preview-2026-12-15.md). The thread's tooltips use the class too, with their card's size.
inline constexpr wchar_t popup_host_class[]=L"Xaml_WindowedPopupClass";
inline std::atomic<unsigned> clean_logs{}; // "preview backdrop taken" lines written (bounded)
inline bool is_taskbar_window(HWND w) { wchar_t c[32]{}; return w && GetClassNameW(w,c,32) && std::wstring_view(c)==L"Shell_TrayWnd"; }
// The taskbar's own window on this thread (the preview's monitor when its window has no size).
inline HWND taskbar_window() {
    for(HWND w=FindWindowExW(nullptr,nullptr,L"Shell_TrayWnd",nullptr);w;w=FindWindowExW(nullptr,w,L"Shell_TrayWnd",nullptr)) {
        DWORD pid{}; if(GetWindowThreadProcessId(w,&pid)==GetCurrentThreadId() && pid==GetCurrentProcessId()) return w;
    }
    return nullptr;
}
// desktops: the list of virtual desktops shown when the pointer rests on the Task View button.
enum class Kind { overflow, preview, alttab, desktops, snapassist };
// A desktop item's list-view presenter draws its own hover backplate in Border children: a
// rectangle with small corners that would show behind the glass highlight. Adds those to out.
// The item of the current desktop: its #ActiveDesktopPill (a sibling of the highlight) is shown.
inline bool current_desktop(winrt::Windows::UI::Xaml::Controls::Border const& highlight) {
    using namespace winrt::Windows::UI::Xaml;
    try {
        auto parent=Media::VisualTreeHelper::GetParent(highlight); if(!parent) return false;
        const int count=Media::VisualTreeHelper::GetChildrenCount(parent);
        for(int i=0;i<count;++i) if(auto fe=Media::VisualTreeHelper::GetChild(parent,i).try_as<FrameworkElement>(); fe && fe.Name()==L"ActiveDesktopPill")
            return fe.Visibility()==Visibility::Visible && fe.Opacity()>0.05 && fe.ActualWidth()>0;
    } catch(...) {}
    return false;
}
inline void item_backplates(winrt::Windows::UI::Xaml::Controls::Border const& highlight,std::vector<winrt::Windows::UI::Xaml::Controls::Border>& out) {
    using namespace winrt::Windows::UI::Xaml;
    try {
        DependencyObject at=highlight;
        for(int level=0;level<6 && at;++level) {
            at=Media::VisualTreeHelper::GetParent(at); if(!at) return;
            if(!std::wstring_view(winrt::get_class_name(at)).ends_with(L"ListViewItemPresenter")) continue;
            const int count=Media::VisualTreeHelper::GetChildrenCount(at);
            for(int i=0;i<count;++i) if(auto border=Media::VisualTreeHelper::GetChild(at,i).try_as<Controls::Border>(); border && out.size()<64) out.push_back(border);
            return;
        }
    } catch(...) {}
}
// The style as this thread sees it. The taskbar thread reads the live value; Alt+Tab's thread
// points these at its own copy, refreshed from a snapshot the taskbar thread publishes.
inline thread_local const lg_style::GlassStyle* style_override{};
inline thread_local const uint64_t* generation_override{};
inline const lg_style::GlassStyle& style() { return style_override ? *style_override : lg_runtime::TaskbarSurface::style; }
inline uint64_t style_generation() { return generation_override ? *generation_override : lg_runtime::TaskbarSurface::style_generation; }
// A tooltip of the tray overflow flyout is shown over it (lg_tip, taskbar thread only). The flyout's window
// is excluded from capture while its glass is live, so the tooltip's glass, made from the screen's capture,
// showed the scene behind the flyout through it (2026-12-02). While this is set the flyout's
// glass keeps its last backdrop and the window is capture-visible; then it is excluded again and live.
inline bool overflow_lend{};
// The window preview's island (its XamlRoot), once the preview's glass has located it: its tooltips are the tooltip
// manager's (tooltip_surface.hpp). The taskbar's thread only.
inline winrt::weak_ref<winrt::Windows::UI::Xaml::XamlRoot> preview_island;
inline bool overflow_lent{}; // the flyout's glass has done so (its window capture-visible now)
// Milliseconds on the performance counter, for timing lines (diagnostic, 2026-11-18).
inline double qms() { LARGE_INTEGER now{},rate{}; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&rate); return double(now.QuadPart)*1000.0/double(rate.QuadPart); }
// File Explorer windows' chrome glass (winui3_chrome_surface.hpp), live, keeps each window out of every capture.
// Snap layouts (snap_surface.hpp), shown from a window's maximize button, then saw through the window to what lay
// behind it (2026-12-06). Its thread is not the window's, so the menus' and tooltips' hold (lg_wmenu, one thread)
// cannot reach the chrome. This one is process-wide: while Snap layouts is up, every chrome glass goes still and
// lets its window back into captures, and Snap layouts' glass waits for that.
namespace chrome_hold {
inline std::atomic<double> until{};        // qms: every chrome glass holds still until then
inline std::atomic<double> lifted_at{-1};  // qms: a chrome glass last let its window back into captures for this hold
// Each chrome thread's live surfaces (its windows out of captures), told at its every tick; a thread silent for a
// second (gone) is not counted.
struct Live { std::atomic<DWORD> thread{}; std::atomic<unsigned> count{}; std::atomic<double> at{}; };
inline Live live[16];
inline void hold() { until=qms()+250; }
inline bool holding() { return qms()<until.load(); }
inline void tell(unsigned count) {
    const DWORD self=GetCurrentThreadId();
    for(auto& l:live) if(l.thread.load()==self) { l.count=count; l.at=qms(); return; }
    if(!count) return;
    for(auto& l:live) { DWORD none=0; if(l.thread.compare_exchange_strong(none,self)) { l.count=count; l.at=qms(); return; } }
}
// No chrome glass keeps its window out of captures, and the last lift is two frames old.
inline bool clear() {
    const double now=qms(); unsigned n=0;
    for(auto const& l:live) if(l.thread.load() && now-l.at.load()<1000) n+=l.count.load();
    const double lifted=lifted_at.load();
    return n==0 && (lifted<0 || now-lifted>=30);
}
}
inline void log(std::wstring const& line) {
    static std::mutex mutex; std::lock_guard lock(mutex);
    OutputDebugStringW(line.c_str());
    wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
    // Every showing writes a few lines; an always-on session must not grow the file without end. Past 1 MB it is moved
    // to .old (replacing it) and a new one is begun (2026-12-03: it used to stop taking lines, and an always-on
    // install lost its log after some days).
    const std::wstring path=std::wstring(temp)+L"LiquidGlass-flyout.txt";
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a) && (a.nFileSizeHigh || a.nFileSizeLow>(1u<<20)))
        MoveFileExW(path.c_str(),(std::wstring(temp)+L"LiquidGlass-flyout.old.txt").c_str(),MOVEFILE_REPLACE_EXISTING);
    FILE* file{}; if(_wfopen_s(&file,path.c_str(),L"a, ccs=UTF-8") || !file) return;
    SYSTEMTIME t{}; GetLocalTime(&t); wchar_t time[24]{}; swprintf_s(time,L"%02u:%02u:%02u.%03u ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    fputws(time,file); fputws(line.c_str(),file);
    fclose(file);
}
// What a locator request is for. The locator stays advised to every XAML tree in Explorer until
// that is found (hit), or 1.5 s.
enum class Want : int { any, overflow, preview, switcher, bar, osd, layouts };
struct Registry {
    std::mutex mutex; winrt::weak_ref<Grid> overflow; bool found{};
    winrt::weak_ref<Grid> preview; bool preview_found{}; // A HoverFlyoutGrid seen by the locator.
    std::atomic<bool> busy{}; std::atomic<unsigned> requests{}; std::atomic<ULONGLONG> requested_at{};
    std::atomic<int> want{}; std::atomic<bool> hit{};
};
inline Registry registry; // Process-wide: the DLL stays in Explorer across sessions.
// Each request is one more diagnostics connection into Explorer, so requests are bounded.
inline constexpr unsigned max_requests=16;
inline std::wstring locate_event_name(DWORD pid) { return L"Local\\LiquidGlassLocate-"+std::to_wstring(pid); }
// The session host makes the connection (a call from inside Explorer answered ERROR_NOT_FOUND
// for every name); this only signals it. The locator TAP clears busy when it has released.
// Explorer's cover for a Win+Ctrl+arrow switch (a full-screen slide of both desktops).
inline bool desktop_switch_cover() {
    const HWND w=FindWindowW(L"VirtualDesktopHotkeySwitcher",nullptr); if(!w || !IsWindowVisible(w)) return false;
    DWORD cloaked{}; return !(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked);
}
// True when the request was made.
inline bool start_locator(wchar_t const* why,Want want) {
    const auto now=GetTickCount64();
    // Never during a desktop switch. Every Explorer crash of this kind (a stowed exception in
    // Windows.UI.Xaml.dll at the same place, six from 2026-11-16 to 11-18) came in a session that
    // had made locator connections, and the two of 2026-11-18 with connections made around
    // Win+Ctrl+arrow switches, while the switch's own windows were being made and taken down.
    // A seventh (2026-11-20 00:19) came 0.3 s after a request for Alt+Tab; see SwitcherBridge.
    if(desktop_switch_cover()) return false;
    if(registry.busy && now-registry.requested_at<5000) return false;
    if(registry.requests>=max_requests) return false;
    HANDLE event=OpenEventW(EVENT_MODIFY_STATE,FALSE,locate_event_name(GetCurrentProcessId()).c_str());
    if(!event) { log(L"flyout locator: no session host event\n"); registry.requested_at=now; registry.busy=true; return false; }
    registry.busy=true; registry.requested_at=now; ++registry.requests; registry.want=int(want); registry.hit=false;
    SetEvent(event); CloseHandle(event);
    wchar_t row[120]{}; swprintf_s(row,L"flyout locator requested (%u) for %s\n",registry.requests.load(),why); log(row);
    return true;
}
// From the locator's callbacks: what it found; a request for that is then done.
inline void located(Want what) { if(registry.want.load()==int(what)) registry.hit=true; }
#ifdef LG_RUNTIME_INPUT_SURVEY
// M4 S6 survey: the keyboard-layout switcher ("Input Flyout", Shell_InputSwitchTopLevelWindow) is
// made with a new window on a new thread at every opening (S6 window survey, 2026-11-22). The
// first one shown in a session gets one locator connection, which writes that thread's elements
// and its laid-out tree to the tree file (runtime_diagnostics.cpp).
inline std::atomic<DWORD> input_thread{}; inline std::atomic<bool> input_surveyed{};
// M5 S2 survey (2026-11-23): the same for the Win+X menu (a tall Xaml_WindowedPopupClass) and the
// volume OSD (a small XamlExplorerHostIslandWindow), each once per session when it is shown; the
// dump then also walks the thread's open popups (a windowed popup's content is not under its root).
// M5 S3 survey: Snap layouts (an island window of about 430x305 px, with a windowed popup) and
// Snap Assist (an island window half the screen wide and as tall).
inline std::atomic<bool> winx_surveyed{},osd_surveyed{},layouts_surveyed{},assist_surveyed{};
inline HWND shown_explorer_window(wchar_t const* cls,LONG min_w,LONG max_w,LONG min_h,LONG max_h) {
    HWND w{}; while((w=FindWindowExW(nullptr,w,cls,nullptr))!=nullptr) {
        if(!IsWindowVisible(w)) continue; DWORD pid{}; GetWindowThreadProcessId(w,&pid); if(pid!=GetCurrentProcessId()) continue;
        DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
        RECT r{}; GetWindowRect(w,&r); const LONG wd=r.right-r.left,ht=r.bottom-r.top;
        if(wd>=min_w && wd<=max_w && ht>=min_h && ht<=max_h) return w;
    }
    return nullptr;
}
inline void survey_input(bool released) {
    if(!released || registry.busy) return;
    struct Target { wchar_t const* what; std::atomic<bool>* done; HWND w; };
    const Target targets[]{
        {L"the keyboard-layout switcher (survey)",&input_surveyed,[]{ const HWND w=FindWindowW(L"Shell_InputSwitchTopLevelWindow",nullptr); return w && IsWindowVisible(w) ? w : HWND{}; }()},
        {L"the Win+X menu (survey)",&winx_surveyed,shown_explorer_window(L"Xaml_WindowedPopupClass",1,499,400,100000)},
        {L"the volume OSD (survey)",&osd_surveyed,shown_explorer_window(L"XamlExplorerHostIslandWindow",1,399,1,149)},
        {L"Snap layouts (survey)",&layouts_surveyed,shown_explorer_window(L"XamlExplorerHostIslandWindow",300,900,200,700)},
        {L"Snap Assist (survey)",&assist_surveyed,shown_explorer_window(L"XamlExplorerHostIslandWindow",300,100000,701,100000)}};
    for(auto const& t:targets) {
        if(*t.done || !t.w) continue;
        DWORD pid{}; const DWORD tid=GetWindowThreadProcessId(t.w,&pid); if(pid!=GetCurrentProcessId()) continue;
        input_thread=tid;
        if(!start_locator(t.what,Want::any)) return;
        *t.done=true;
        RECT r{}; GetWindowRect(t.w,&r);
        wchar_t row[220]{}; swprintf_s(row,L"survey: %s, window %ldx%ld on thread %lu (taskbar thread %lu)\n",t.what,r.right-r.left,r.bottom-r.top,tid,GetCurrentThreadId()); log(row);
        return;
    }
}
#endif
}
namespace lg_runtime {
// Alt+Tab's background border holds the window list as its child, so its visual cannot be
// hidden. Its brushes are taken away instead and put back on restore.
// Snap Assist's card (M5 S3) holds nothing, and its empty part takes the pointer natively: its
// background becomes a clear brush there, which XAML still hit-tests (null would let a click
// through to the window behind).
class BackgroundBrushLease final {
    UI::Xaml::Controls::Border border_{nullptr}; UI::Xaml::Media::Brush background_{nullptr},stroke_{nullptr},clear_{nullptr}; bool suppressed_{};
    bool ours() const { auto b=border_.Background(); return clear_ ? b==clear_ : !b; }
public:
    explicit BackgroundBrushLease(UI::Xaml::Controls::Border border,bool hit_testable=false):border_(std::move(border)) {
        if(hit_testable) clear_=UI::Xaml::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0}); }
    void suppress() { if(suppressed_) return; background_=border_.Background(); stroke_=border_.BorderBrush(); border_.Background(clear_); border_.BorderBrush(nullptr); suppressed_=true; }
    bool suppressed() const { return suppressed_ && ours(); }
    bool restore() noexcept {
        if(!suppressed_) return true;
        try { if(ours()) border_.Background(background_); if(!border_.BorderBrush()) border_.BorderBrush(stroke_); suppressed_=false; background_=nullptr; stroke_=nullptr; return true; }
        catch(...) { return false; }
    }
};
// A preview or tray flyout that hides keeps its native card hidden until its next opening, so the
// opening does not show the native card's white fallback (its blur is not ready in its first
// frames) before the surface starts and hides it. This was seen during repeated openings on 2026-11-18,
// when the card was kept hidden for only 1.5 s, and on 2026-11-20 after waiting more than 10 s,
// when the card had come back and the slot's device had been let go after 5 s
// idle, so the next start took 31 ms instead of 15. The next surface of the same kind takes the
// card back synchronously before it makes its own lease, so no frame shows it. One slot per kind,
// so a preview does not give back the tray flyout's card. The card comes back anyway when the
// flyout of its kind has been shown for 400 ms without a surface (no glass coming: located late,
// a fault, the flyouts disabled), when the session stops or is not running, and after a fault.
// Taskbar UI thread only.
struct LingeringBackground {
    static inline std::array<std::unique_ptr<BackgroundVisibilityLease>,2> leases;
    static size_t slot(lg_flyout::Kind kind) noexcept { return kind==lg_flyout::Kind::overflow ? 0 : 1; }
    static bool held(lg_flyout::Kind kind) noexcept { return bool(leases[slot(kind)]); }
    static void hold(lg_flyout::Kind kind,std::unique_ptr<BackgroundVisibilityLease> value) noexcept { release(kind); leases[slot(kind)]=std::move(value); }
    static void release(lg_flyout::Kind kind) noexcept { if(auto& lease=leases[slot(kind)]) { (void)lease->restore(); lease.reset(); } }
    static void release() noexcept { release(lg_flyout::Kind::overflow); release(lg_flyout::Kind::preview); }
};
// Bilinear resample of the part (cx, cy, cw, ch) of a BGRA image to w x h, opaque (M5 S3, Snap Assist's backdrop).
inline std::vector<uint8_t> resample_crop(uint8_t const* source,UINT pitch,UINT sw,UINT sh,float cx,float cy,float cw,float ch,UINT w,UINT h) {
    std::vector<uint8_t> out(size_t(w)*h*4);
    for(UINT y=0;y<h;++y) {
        const float fy=std::clamp(cy+(float(y)+0.5F)*ch/float(h)-0.5F,0.0F,float(sh-1)); const UINT y0=UINT(fy),y1=std::min(y0+1,sh-1); const float ty=fy-float(y0);
        auto r0=source+size_t(y0)*pitch,r1=source+size_t(y1)*pitch; auto o=&out[size_t(y)*w*4];
        for(UINT x=0;x<w;++x) {
            const float fx=std::clamp(cx+(float(x)+0.5F)*cw/float(w)-0.5F,0.0F,float(sw-1)); const UINT x0=UINT(fx),x1=std::min(x0+1,sw-1); const float tx=fx-float(x0);
            for(int c=0;c<3;++c) { const float top=r0[x0*4+c]+(float(r0[x1*4+c])-r0[x0*4+c])*tx,bottom=r1[x0*4+c]+(float(r1[x1*4+c])-r1[x0*4+c])*tx; o[x*4+c]=uint8_t(std::clamp(top+(bottom-top)*ty+0.5F,0.0F,255.0F)); }
            o[x*4+3]=255;
        }
    }
    return out;
}
// When the switcher bridge first saw the current Snap Assist showing (0: none, or not seen yet); cleared
// with the showing (SwitcherHost::snap_showing_ended).
inline std::atomic<ULONGLONG> snap_shown_at{};
// The current showing's tries that found Snap Assist's background not laid out yet; the first three are logged.
inline std::atomic<unsigned> snap_size_tries{};
class FlyoutSurface final {
    Grid root_{nullptr}; HWND host_{}; lg_flyout::Kind kind_{};
    // The texture covers a region of the host window: all of it for the overflow flyout, the
    // card and a margin around it for the preview (its window is the whole screen).
    // ox_/oy_: the region's origin in window DIPs; tw_/th_: its size in pixels.
    float ox_{},oy_{}; UINT tw_{},th_{}; unsigned children_{};
    std::function<Settings()> settings_; std::shared_ptr<Counters> counters_;
    lg_live::w::D3D11Device& device_; CaptureItemCache& item_cache_; unsigned slot_{};
    std::shared_ptr<CapturePolicy> policy_;
    Policies* policies_{}; bool lent_{}; unsigned lends_{}; // overflow_lend: the flyout lent to the capture
    std::unique_ptr<BackgroundVisibilityLease> background_; std::unique_ptr<BackgroundBrushLease> brushes_;
    std::unique_ptr<lg_live::MonitorSource> source_;
    std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    // Snap Assist (M5 S3): like Task View it draws its own background in its window (the wallpaper,
    // #BackgroundThumbnailHost, under its list), so a capture of the screen behind the excluded
    // window refracted the windows that had been there in place of the wallpaper. The wallpaper
    // visual is captured once instead
    // and is the glass's still backdrop; the screen is not captured and the window not excluded.
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool_{nullptr}; winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
    winrt::com_ptr<ID3D11Texture2D> backdrop_; UINT item_w_{},item_h_{}; unsigned frames_{}; bool visual_backdrop_{},dirty_{true};
    float crop_x_{},crop_y_{},crop_w_{},crop_h_{}; // the window's part of the captured item, in its pixels
    void start_visual_backdrop(float scale) {
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        UI::Xaml::FrameworkElement host{nullptr},grid{nullptr};
        for(auto at=UI::Xaml::Media::VisualTreeHelper::GetParent(root_);at && !host;at=UI::Xaml::Media::VisualTreeHelper::GetParent(at))
            if(auto g=at.try_as<Grid>(); g && g.Name()==L"SnapAssistGrid") { grid=g; for(auto const& child:g.Children()) if(auto fe=child.try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==L"BackgroundThumbnailHost") host=fe; }
        demand(bool(host),L"snapassist background");
        auto visual=ElementCompositionPreview::GetElementChildVisual(host); const bool child=bool(visual);
        if(!visual) visual=ElementCompositionPreview::GetElementVisual(host);
        auto item=winrt::Windows::Graphics::Capture::GraphicsCaptureItem::CreateFromVisual(visual);
        auto item_size=item.Size();
#ifdef LG_RUNTIME_SNAP_SETTLE_TEST
        // Test build (build.ps1 -SnapSettleTest MS): the item reads as 0x0 for the first MS of each showing
        // (from when the bridge saw it; before that too), as a background still laying out does.
        { const ULONGLONG shown=snap_shown_at; if(!shown || GetTickCount64()-shown<ULONGLONG(LG_RUNTIME_SNAP_SETTLE_TEST)) item_size={0,0}; }
#endif
        if((item_size.Width<16 || item_size.Height<16 || item_size.Width>8192 || item_size.Height>4320) && snap_size_tries++<3) {
            const auto vs=visual.Size(); wchar_t row[200]{};
            swprintf_s(row,L"snapassist capture item %dx%d (%s visual %.1fx%.1f, host %.1fx%.1f)\n",item_size.Width,item_size.Height,child ? L"child" : L"element",vs.x,vs.y,host.ActualWidth(),host.ActualHeight());
            lg_flyout::log(row);
        }
        demand(item_size.Width>=16 && item_size.Height>=16 && item_size.Width<=8192 && item_size.Height<=4320,L"snapassist capture item size");
        item_w_=UINT(item.Size().Width); item_h_=UINT(item.Size().Height);
        // The window's part: the host's box (from the island's origin, the window's) in the visual's
        // own units, through its offset and scale; the item's pixels are those units scaled to its size.
        const auto at=host.TransformToVisual(nullptr).TransformPoint({0,0});
        const auto off=visual.Offset(); const auto sc=visual.Scale(); const auto vs=visual.Size();
        const float ux=vs.x>0 ? float(item_w_)/vs.x : 1.0F,uy=vs.y>0 ? float(item_h_)/vs.y : 1.0F;
        const float sx=sc.x!=0 ? sc.x : 1.0F,sy=sc.y!=0 ? sc.y : 1.0F;
        crop_x_=(0-at.X-off.x)/sx*ux; crop_y_=(0-at.Y-off.y)/sy*uy;
        crop_w_=float(width_)/scale/sx*ux; crop_h_=float(height_)/scale/sy*uy;
        if(crop_w_<8 || crop_h_<8) { crop_x_=0; crop_y_=0; crop_w_=float(item_w_); crop_h_=float(item_h_); }
        { wchar_t row[300]{}; swprintf_s(row,L"snapassist background: %s visual %.1fx%.1f at %.1f,%.1f scale %.3f, item %ux%u, host at %.1f,%.1f; part %.1f,%.1f %.1fx%.1f\n",child ? L"child" : L"element",
            vs.x,vs.y,off.x,off.y,sc.x,item_w_,item_h_,at.X,at.Y,crop_x_,crop_y_,crop_w_,crop_h_); lg_flyout::log(row); }
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice wrapped{nullptr};
        check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),reinterpret_cast<::IInspectable**>(put_abi(wrapped))));
        com_ptr<ID3D10Multithread> threading; check_hresult(device_.context()->QueryInterface(__uuidof(ID3D10Multithread),threading.put_void())); threading->SetMultithreadProtected(TRUE);
        pool_=winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(wrapped,winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
        session_=lg_capture::make_started(pool_,item);   // with the capture service's time limit (capture_guard.hpp)
        visual_backdrop_=true;
    }
    // The second frame (the first can precede the element's first composition) becomes the backdrop.
    void poll_backdrop() {
        if(!pool_) return;
        auto frame=pool_.TryGetNextFrame(); if(!frame) return;
        if(++frames_<2) { frame.Close(); return; }
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(frame.Surface().as<::LiveDxgiAccess>()->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc); lg_live::demand(desc.Width>=item_w_ && desc.Height>=item_h_ && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM,L"snapassist capture size");
        D3D11_TEXTURE2D_DESC staging_desc=desc; staging_desc.BindFlags=0; staging_desc.Usage=D3D11_USAGE_STAGING; staging_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; staging_desc.MiscFlags=0;
        winrt::com_ptr<ID3D11Texture2D> staging; winrt::check_hresult(device_.device()->CreateTexture2D(&staging_desc,nullptr,staging.put()));
        device_.context()->CopyResource(staging.get(),texture.get()); texture=nullptr; frame.Close(); end_capture();
        D3D11_MAPPED_SUBRESOURCE map{}; winrt::check_hresult(device_.context()->Map(staging.get(),0,D3D11_MAP_READ,0,&map));
        std::vector<uint8_t> pixels;
        try { pixels=resample_crop(static_cast<uint8_t const*>(map.pData),map.RowPitch,item_w_,item_h_,crop_x_,crop_y_,crop_w_,crop_h_,tw_,th_); }
        catch(...) { device_.context()->Unmap(staging.get(),0); throw; }
        device_.context()->Unmap(staging.get(),0);
        D3D11_TEXTURE2D_DESC out{}; out.Width=tw_; out.Height=th_; out.MipLevels=1; out.ArraySize=1; out.Format=DXGI_FORMAT_B8G8R8A8_UNORM; out.SampleDesc.Count=1; out.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels.data(),tw_*4,0};
        winrt::check_hresult(device_.device()->CreateTexture2D(&out,&data,backdrop_.put()));
        try { winrt::com_ptr<IDXGIDevice3> dx; if(SUCCEEDED(device_.device()->QueryInterface(__uuidof(IDXGIDevice3),dx.put_void()))) { device_.context()->Flush(); dx->Trim(); } } catch(...) {}
        wchar_t row[160]{}; swprintf_s(row,L"snapassist backdrop %ux%u from %ux%u after %llu ms\n",tw_,th_,item_w_,item_h_,GetTickCount64()-started_); lg_flyout::log(row);
    }
    void end_capture() noexcept { lg_capture::close_quietly(session_); lg_capture::close_quietly(pool_); }   // with the time limit; kept if the service does not answer
    UI::Xaml::Controls::Border plane_{nullptr},border_{nullptr}; lg_live::GlassRect card_{}; float native_radius_{},margin_{},pl_{},pt_{},pr_{},pb_{},hover_r_{},origin_x_{},origin_y_{};
    UI::Composition::SpriteVisual sprite_{nullptr};
    UI::Composition::CompositionSurfaceBrush brush_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_;
    RECT rect_{}; UINT dpi_{},width_{},height_{};
    // presented_: the newer taskbar's preview (shown through a windowed popup with no size, lg_flyout::popup_host_class),
    // given the taskbar's own window as its host by FlyoutManager. rect_ is then the taskbar's monitor (the island's
    // place), dpi_ the island's scale and host_rect_ the taskbar window's rectangle. No capture exclusion is made: the
    // preview is in captures whatever its window's affinity (see content_visual_).
    bool presented_{}; RECT host_rect_{};
    // The newer taskbar's preview is in screen captures whatever its window's display affinity (its window has no size;
    // 2026-12-15 on 25H2 M and 26H2 M), so its glass would refract itself. Its content (the grid's composition
    // visual: the card, its title and thumbnail, our plane) is hidden by opacity while the first frames are
    // captured; the backdrop is then frozen (as with the still backdrop) and the content shown with the glass.
    UI::Composition::Visual content_visual_{nullptr}; float content_opacity_{1}; bool content_hidden_{};
    static constexpr unsigned clean_frames=4; static constexpr ULONGLONG clean_ms=80;
    // Shown with a short fade (the glass is drawn by then); at once when the surface closes.
    void show_content(bool fade) noexcept {
        if(!content_hidden_) return; content_hidden_=false;
        try {
            if(fade) { auto a=content_visual_.Compositor().CreateScalarKeyFrameAnimation(); a.InsertKeyFrame(0,0); a.InsertKeyFrame(1,content_opacity_);
                a.Duration(std::chrono::milliseconds(110)); content_visual_.StartAnimation(L"Opacity",a); }
            else { content_visual_.StopAnimation(L"Opacity"); content_visual_.Opacity(content_opacity_); }
        } catch(...) { try { content_visual_.Opacity(content_opacity_); } catch(...) {} }
    }
    uint64_t applied_style_{}; ULONGLONG started_{},first_present_{}; bool linger_{};
public:
    void linger() noexcept { linger_=true; } // The window hid: the native card may stay hidden a moment.
private:
    bool suppressed_{},closed_{},aligned_{}; float plane_x_{},plane_y_{},light_x_{},light_y_{};
    // Alt+Tab's panel when the host hid it as its window appeared (SwitcherHost::prehide_alttab):
    // it stays hidden until the glass draws and then fades in with it.
    UI::Composition::Visual root_visual_{nullptr}; bool panel_hidden_{};
    // Snap Assist's panel (M5 S3): hidden by its Opacity property instead, never its composition
    // visual (an island's content hidden that way took no pointer input once shown again: the
    // Win+X menu, 2026-11-23); its value kept and given back, with a XAML fade in.
    winrt::Windows::Foundation::IInspectable panel_opacity_{nullptr}; bool panel_opacity_local_{},panel_xaml_hidden_{};
    void hide_panel_xaml() {
        if(panel_xaml_hidden_) return; const auto p=UI::Xaml::UIElement::OpacityProperty(); auto v=root_.ReadLocalValue(p);
        panel_opacity_local_=v!=UI::Xaml::DependencyProperty::UnsetValue(); panel_opacity_=panel_opacity_local_ ? v : nullptr; root_.Opacity(0); panel_xaml_hidden_=true; panel_hidden_=true; }
    void give_panel_back(bool fade) noexcept {
        if(!panel_xaml_hidden_) return; panel_xaml_hidden_=false;
        try { const auto p=UI::Xaml::UIElement::OpacityProperty(); if(panel_opacity_local_) root_.SetValue(p,panel_opacity_); else root_.ClearValue(p); } catch(...) {}
        panel_opacity_=nullptr;
        if(fade) try { namespace A=UI::Xaml::Media::Animation; A::DoubleAnimation a; a.From(0.0); a.To(root_.Opacity());
            a.Duration(UI::Xaml::DurationHelper::FromTimeSpan(std::chrono::milliseconds(110))); a.FillBehavior(A::FillBehavior::Stop);
            A::Storyboard s; A::Storyboard::SetTarget(a,root_); A::Storyboard::SetTargetProperty(a,L"Opacity"); s.Children().Append(a); s.Begin(); } catch(...) {}
    }
    bool switcher_list() const { return kind_==lg_flyout::Kind::alttab || kind_==lg_flyout::Kind::snapassist; } // items keep their native highlights
    // Panel variant of the taskbar style. The bar's light sits at the monitor's top-left, which
    // lights a panel near the bottom-right corner from one side only. Here the light is over
    // the panel centre, so the rim is the same on all four sides, and the rim width is capped
    // because the bar's value is as wide as a small panel's half height.
    // Two corner presets, chosen by the style's radius (style corners=round|classic): classic
    // keeps the flyout's native corner and a narrow rim, round uses the bar's corner rule.
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    // What positions are measured against: the island's content, whose origin is the window's.
    // The desktops list's content is shorter than its window and sits at the window's lower
    // edge, so there positions are taken against the island root (null) instead.
    Element base() const { return kind_==lg_flyout::Kind::desktops ? Element{nullptr} : root_.XamlRoot().Content(); }
    float corner_radius(float w,float h) const { return classic() ? std::clamp(native_radius_,0.0F,std::min(w,h)/2) : std::min(lg_flyout::style().radius,std::min(w,h)/2); }
    // Classic: the card. Round: the tightest capsule around the hover rectangles (the items'
    // highlight borders, inset pl_..pb_ from the card, corner radius hover_r_). A rounded
    // rectangle of radius R holds an inner one of radius r when it is d = 0.293 (R - r) larger on
    // each side (the inner corner then touches the arc). d is limited by the free space outside
    // the card (margin_, less 1 DIP), and R follows from d, so a tight space gives a smaller
    // radius instead of a capsule that cuts into the items.
    lg_live::GlassRect shaped(float l,float t,float w,float h) const {
        // Alt+Tab's native panel is about 63 DIP larger than its window list on each side; the
        // classic glass there is the list (with its selection outline) plus 8 DIP instead.
        if(classic() && kind_==lg_flyout::Kind::alttab && measured_ && w-pl_-pr_>=8 && h-pt_-pb_>=8) {
            const float gw=w-pl_-pr_+16,gh=h-pt_-pb_+16; return {l+pl_-8,t+pt_-8,gw,gh,corner_radius(gw,gh)};
        }
        if(classic()) return {l,t,w,h,corner_radius(w,h)};
        // Snap Assist, round: its card (the snap region) grown into its margin, at the style's radius.
        if(kind_==lg_flyout::Kind::snapassist) { const float g=std::clamp(margin_-1.0F,0.0F,14.0F); return {l-g,t-g,w+2*g,h+2*g,std::min(lg_flyout::style().radius,(std::min(w,h)+2*g)/2)}; }
        // Desktops list and window preview, round: the native card with a corner concentric with
        // the items' round highlights (their radius plus their inset from the card's edge).
        if(round_items() && measured_) return {l,t,w,h,std::min(item_radius()+std::max(0.0F,std::min(std::min(pl_,pr_),std::min(pt_,pb_))),std::min(w,h)/2)};
        constexpr float k=0.2929F;
        const float hw=std::max(8.0F,w-pl_-pr_),hh=std::max(8.0F,h-pt_-pb_),r=std::min(hover_r_,std::min(hw,hh)/2);
        const float room=std::max(0.0F,std::min(std::min(pl_,pr_),std::min(pt_,pb_))+margin_-1.0F);
        // R = (size + 2 d)/2 with d = k (R - r) gives the largest radius the shorter side allows.
        const float by_side=(std::min(hw,hh)/2-k*r)/(1-k);
        const float radius=std::max(r,std::min({lg_flyout::style().radius,r+room/k,by_side}));
        const float d=k*(radius-r);
        return {l+pl_-d,t+pt_-d,hw+2*d,hh+2*d,radius};
    }
    // Insets of the hover rectangles' bounding box inside the card, and their corner radius.
    void measure_hover() {
        std::vector<UI::Xaml::Controls::Border> found; collect(items_,18,found,highlight_name());
        float l=1e9F,t=1e9F,r=-1e9F,b=-1e9F,radius=0;
        for(auto const& h:found) {
            if(h.ActualWidth()<=0 || h.ActualHeight()<=0) continue;
            const auto at=h.TransformToVisual(border_).TransformPoint({0,0});
            l=std::min(l,at.X); t=std::min(t,at.Y); r=std::max(r,at.X+float(h.ActualWidth())); b=std::max(b,at.Y+float(h.ActualHeight()));
            radius=std::max(radius,float(h.CornerRadius().TopLeft));
        }
        measured_=r>l && b>t;
        if(!measured_) { pl_=pt_=pr_=pb_=0; hover_r_=native_radius_; return; }
        // Alt+Tab draws the selection outline outside the item's highlight border: 8 DIP more,
        // and square inner corners, so the capsule's arc clears the outline's corner.
        if(kind_==lg_flyout::Kind::alttab) { l-=8; t-=8; r+=8; b+=8; radius=0; }
        if(round_items()) radius=item_radius();
        pl_=std::max(0.0F,l); pt_=std::max(0.0F,t); pr_=std::max(0.0F,float(border_.ActualWidth())-r); pb_=std::max(0.0F,float(border_.ActualHeight())-b); hover_r_=radius;
    }
    // The preview's window has a region cut to the native card: about 16 DIP at the sides, none
    // above, down to the taskbar below. A capsule larger than the card is clipped by it, so the
    // region is widened to hold the capsule (never lower: the card slides in from the taskbar's
    // edge). Explorer sets the region again when it moves the preview; the last box that was not
    // ours is put back on close.
    RECT native_region_{},our_region_{}; bool region_known_{},measured_{};
    void widen_region() {
        if(kind_!=lg_flyout::Kind::preview || presented_) return;
        HRGN current=CreateRectRgn(0,0,0,0); if(!current) return;
        const int type=GetWindowRgn(host_,current); RECT box{}; GetRgnBox(current,&box); DeleteObject(current);
        if(type!=SIMPLEREGION) return;
        if(!EqualRect(&box,&our_region_)) { native_region_=box; region_known_=true; }
        // Round: the capsule. Classic: the card and 14 DIP, which the sliding hover block can
        // reach when it leans toward the pointer or stretches with speed.
        const float s=float(dpi_)/96,pad=classic() ? 14.0F : 0.0F;
        RECT want{std::min(box.left,LONG(std::floor((card_.left-pad+ox_)*s))-1),std::min(box.top,LONG(std::floor((card_.top-pad+oy_)*s))-1),
            std::max(box.right,LONG(std::ceil((card_.left+card_.width+pad+ox_)*s))+1),box.bottom};
        want.left=std::max(want.left,0L); want.top=std::max(want.top,0L); want.right=std::min(want.right,LONG(width_));
        if(EqualRect(&want,&box)) return;
        HRGN wider=CreateRectRgn(want.left,want.top,want.right,want.bottom); if(!wider) return;
        if(SetWindowRgn(host_,wider,TRUE)) our_region_=want; else DeleteObject(wider);
    }
    void restore_region() noexcept {
        if(presented_ || !region_known_ || !host_ || !IsWindow(host_)) return;
        HRGN current=CreateRectRgn(0,0,0,0); if(!current) return;
        const int type=GetWindowRgn(host_,current); RECT box{}; GetRgnBox(current,&box); DeleteObject(current);
        if(type==SIMPLEREGION && EqualRect(&box,&our_region_)) {
            HRGN native=CreateRectRgn(native_region_.left,native_region_.top,native_region_.right,native_region_.bottom);
            if(native && !SetWindowRgn(host_,native,TRUE)) DeleteObject(native);
        }
        region_known_=false;
    }
    lg_style::GlassStyle panel_style() const {
        auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_;
        if(classic()) s.shoulder=std::min(s.shoulder,24.0F);
        return s;
    }
    // Hover highlights: each icon's native "BackgroundBorder" (the element the taskbar tray also
    // uses) is hidden with its Composition visual and drawn as a compact glass pill instead.
    struct Hidden { UI::Xaml::Controls::Border border{nullptr}; UI::Composition::Visual visual{nullptr}; bool original{}; };
    Element items_{nullptr}; std::vector<UI::Xaml::Controls::Border> highlights_; std::vector<Hidden> hidden_;
    std::vector<lg_live::GlassRect> pill_rects_; ULONGLONG next_scan_{}; bool button_was_down_{},pressed_{};
    // Hover drop, as on the bar but free in both axes (the icons form a grid).
    struct Drop { float x{},y{},vx{},vy{},scale{},vs{},cx{},cy{},size{},w{},h{},radius{}; bool live{}; } drop_;
    ULONGLONG drop_tick_{};
    // Native shadows of the hidden card (it would keep the card's shape under the glass).
    struct Shadowed { Element element{nullptr}; UI::Xaml::Media::Shadow shadow{nullptr}; }; std::vector<Shadowed> shadows_;
    // The desktops list names each item's highlight "MainBorder" (as Task View's desktop bar does).
    wchar_t const* highlight_name() const { return kind_==lg_flyout::Kind::desktops ? L"MainBorder" : L"BackgroundBorder"; }
    static void collect(Element const& from,int depth,std::vector<UI::Xaml::Controls::Border>& out,wchar_t const* name) {
        if(!from || depth<0 || out.size()>=64) return;
        if(auto fe=from.try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==name)
            if(auto found=fe.try_as<UI::Xaml::Controls::Border>()) { out.push_back(found); return; }
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) collect(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),depth-1,out,name);
    }
    static float highlight_presence(UI::Xaml::Controls::Border const& border) {
        float alpha=0;
        if(auto brush=border.Background()) {
            if(auto solid=brush.try_as<UI::Xaml::Media::SolidColorBrush>()) alpha=solid.Color().A/255.0F*float(solid.Opacity());
            else alpha=float(brush.Opacity());
        }
        // Native highlights are faint (a few percent alpha); full presence from about 6 %.
        return std::clamp(alpha*float(border.Opacity())*16.0F,0.0F,1.0F);
    }
    void update_pills() {
        if(switcher_list()) {
            // The selection there is shown by the items' own highlight, which stays native.
            if(GetTickCount64()>=next_scan_) { next_scan_=GetTickCount64()+500; measure_hover(); }
            const std::array<float,lg_live::max_glass_surfaces> none{}; pill_rects_.clear(); glass_->set_surfaces({card_},{}); glass_->set_hover(0,0,none,none); return;
        }
        if(GetTickCount64()>=next_scan_) scan_highlights();
        const float scale=float(dpi_)/96; POINT cursor{}; GetCursorPos(&cursor);
        const float x=float(cursor.x-rect_.left)/scale-ox_,y=float(cursor.y-rect_.top)/scale-oy_;
        const bool button=(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)&0x8000)!=0;
        const bool inside=x>=card_.left && x<card_.left+card_.width && y>=card_.top && y<card_.top+card_.height;
        const bool was_pressed=pressed_;
        if(button && !button_was_down_) pressed_=inside;
        if(!button) pressed_=false;
        button_was_down_=button;
        // The desktops list (2026-11-16): the current desktop keeps a steady pill, and
        // hover is one block that slides from item to item, as on the taskbar, in both presets.
        const bool desktops=kind_==lg_flyout::Kind::desktops;
        const bool drop_mode=lg_flyout::style().hover_drop!=0 || desktops;
        // The preview's items are large, so their hover is always the sliding block, never a drop.
        const bool slide=lg_flyout::style().hover_drop==2 || kind_==lg_flyout::Kind::preview || desktops;
        // The preview's card slides in from under the pointer (which is on the taskbar button), so
        // its item is "hovered" for a few frames; no hover block until the card has come to rest.
        const bool settling=kind_==lg_flyout::Kind::preview && GetTickCount64()-card_moved_at_<120;
        bool target{}; float tx{},ty{},tsize{},tw{},th{},tr{};
        std::vector<lg_live::GlassRect> pills; std::array<float,lg_live::max_glass_surfaces> hover{},presence{};
        const auto content=base();
        for(auto const& border:highlights_) {
            if(border.ActualWidth()<=0) continue;
            auto at=border.TransformToVisual(content).TransformPoint({0,0}); at.X-=ox_; at.Y-=oy_;
            const float w=float(border.ActualWidth()),h=float(border.ActualHeight());
            const bool over=!settling && x>=at.X && x<at.X+w && y>=at.Y && y<at.Y+h;
            // Drop mode: the native highlights are replaced by the one drop below.
            if(drop_mode) { if(over) { target=true; tx=at.X+w/2; ty=at.Y+h/2; tsize=std::min(w,h); tw=w; th=h;
                    tr=round_items() ? item_radius() : classic() || kind_!=lg_flyout::Kind::preview ? float(border.CornerRadius().TopLeft) : 16.0F; }
                if(!desktops || !lg_flyout::current_desktop(border)) continue; }
            if(pills.size()+1>=lg_live::max_glass_surfaces) break;
            const float p=highlight_presence(border); if(p<=0.002F) continue;
            const float radius=std::clamp(round_items() ? item_radius() : float(border.CornerRadius().TopLeft),0.0F,std::min(w,h)/2);
            presence[pills.size()]=p; hover[pills.size()]=over && !desktops ? (pressed_ ? 1.8F : 1.0F) : 0.0F;
            // The desktops list's pills keep their full size and only fade with the native
            // highlight without merging into a drop (2026-11-16).
            pills.push_back({at.X,at.Y,w,h,radius,desktops ? 1.0F : p});
        }
        finish_pills(drop_mode,slide,desktops,target,was_pressed,button,x,y,tx,ty,tsize,tw,th,tr,pills,hover,presence);
    }
    // The native highlights (and, in the desktops list, the items' outlines) are found and hidden.
    // Also run from the first tick, before the glass is up: the native hover highlight would
    // otherwise show for the first frames of each opening.
    void scan_highlights() {
        using Preview=UI::Xaml::Hosting::ElementCompositionPreview;
        if(switcher_list()) return;
        {
            next_scan_=GetTickCount64()+500; highlights_.clear(); collect(items_,18,highlights_,highlight_name()); measure_hover();
            for(auto const& border:highlights_) {
                bool known{}; for(auto const& h:hidden_) if(h.border==border) known=true;
                if(known) continue;
                auto visual=Preview::GetElementVisual(border); hidden_.push_back({border,visual,visual.IsVisible()}); visual.IsVisible(false);
            }
            if(kind_==lg_flyout::Kind::desktops) {
                // The items' native outline (hover and current desktop) would stay as a square line over the glass.
                std::vector<UI::Xaml::Controls::Border> outlines; collect(items_,18,outlines,L"BorderHighlight");
                for(auto const& border:highlights_) lg_flyout::item_backplates(border,outlines);
                for(auto const& border:outlines) {
                    bool known{}; for(auto const& h:hidden_) if(h.border==border) known=true;
                    if(known) continue;
                    auto visual=Preview::GetElementVisual(border); hidden_.push_back({border,visual,visual.IsVisible()}); visual.IsVisible(false);
                }
            }
            if(clips_allowed_) update_clips();
        }
    }
    bool clips_allowed_{}; ULONGLONG card_moved_at_{};
    void finish_pills(bool drop_mode,bool slide,bool full_size,bool target,bool was_pressed,bool button,float x,float y,float tx,float ty,float tsize,float tw,float th,float tr,
        std::vector<lg_live::GlassRect>& pills,std::array<float,lg_live::max_glass_surfaces>& hover,std::array<float,lg_live::max_glass_surfaces>& presence) {
        if(drop_mode) {
            const ULONGLONG now=GetTickCount64(); const float dt=std::clamp(float(now-drop_tick_)/1000.0F,0.0F,0.05F); drop_tick_=now;
            if(target) {
                if(!drop_.live) { drop_=Drop{}; drop_.x=tx; drop_.y=ty; drop_.live=true; }
                drop_.cx=tx; drop_.cy=ty; drop_.size=tsize; drop_.w=tw; drop_.h=th; drop_.radius=tr;
            }
            if(drop_.live) {
                // Leans toward the cursor, flows between icons, is squeezed while pressed and
                // swells once on release (critically damped springs, as on the bar).
                // Slide (classic): a native-shaped block that leans a little and fades instead.
                // Round preview: the item nearly fills its card, so the block does not lean out of it.
                const float lean=kind_==lg_flyout::Kind::preview && round_items() ? 0.0F : slide ? 0.12F : 0.35F;
                const float goal_x=target ? drop_.cx+(x-drop_.cx)*lean : drop_.x, goal_y=target ? drop_.cy+(y-drop_.cy)*lean : drop_.y;
                const float goal_s=!target ? 0.0F : pressed_ && !slide ? 0.84F : 1.0F;
                if(was_pressed && !button && target && !slide) drop_.vs+=5.0F;
                auto spring=[dt](float& v,float& vel,float goal,float omega){ vel+=(omega*omega*(goal-v)-2*omega*vel)*dt; v+=vel*dt; };
                spring(drop_.x,drop_.vx,goal_x,26); spring(drop_.y,drop_.vy,goal_y,26); spring(drop_.scale,drop_.vs,goal_s,20);
                if(!target && drop_.scale<0.03F) drop_.live=false;
                const float sc=std::clamp(drop_.scale,0.0F,1.15F),d=std::max(2.0F,drop_.size*sc);
                const float w=d+std::min(16.0F,std::abs(drop_.vx)*0.025F),h=d+std::min(16.0F,std::abs(drop_.vy)*0.025F);
                if(slide && drop_.live) {
                    const float bw=drop_.w+std::min(10.0F,std::abs(drop_.vx)*0.02F),bh=drop_.h+std::min(10.0F,std::abs(drop_.vy)*0.02F);
                    presence[pills.size()]=std::clamp(sc,0.0F,1.0F); hover[pills.size()]=pressed_ ? 1.8F : 1.0F;
                    pills.push_back({drop_.x-bw/2,drop_.y-bh/2,bw,bh,std::clamp(drop_.radius,0.0F,std::min(bw,bh)/2),full_size ? 1.0F : std::clamp(sc,0.0F,1.0F)});
                } else if(drop_.live) {
                    presence[pills.size()]=std::clamp(sc*1.5F,0.0F,1.0F); hover[pills.size()]=pressed_ ? 1.8F : 1.0F;
                    pills.push_back({drop_.x-w/2,drop_.y-h/2,w,h,std::min(w,h)/2,1.0F});
                }
            }
        }
        pill_rects_=pills; glass_->set_surfaces({card_},std::move(pills)); glass_->set_hover(x,y,hover,presence);
    }
    // Round preset, desktops list: each item's highlight gets the round corner Task View's
    // window cards have, and the thumbnail inside it is clipped so its lower corners are
    // concentric with the highlight's (as there). The top stays square: the name is above it.
    // The taskbar's window preview is treated the same way (2026-11-16): its card keeps
    // the native rectangle with a corner concentric with the item's, in place of the capsule.
    bool round_items() const { return (kind_==lg_flyout::Kind::desktops || kind_==lg_flyout::Kind::preview) && !classic(); }
    static float item_radius() { return std::min(lg_flyout::style().radius,28.0F); }
    struct Clipped { UI::Xaml::Controls::Border border{nullptr}; UI::Composition::Visual visual{nullptr}; UI::Composition::CompositionClip original{nullptr};
        UI::Composition::CompositionRoundedRectangleGeometry geometry{nullptr}; float opacity{1}; };
    std::vector<Clipped> clipped_;
    // The window picture in a preview card shows a little of the glass through it (2026-11-18).
    // Round preset only, like the clip; the native opacity comes back on close.
    static constexpr float preview_picture_opacity=0.85F;
    void update_clips() {
        if(!round_items()) { restore_clips(); return; }
        for(auto const& border:highlights_) {
            try {
                auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(border); if(!parent) continue;
                UI::Xaml::FrameworkElement thumb{nullptr}; const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(parent);
                if(kind_==lg_flyout::Kind::preview) {
                    // Grid > [Border #BackgroundBorder, ..., Grid #DetailedViewGrid > Border
                    // #ThumbnailVisualHostWrapper > Border #ThumbnailVisualHost (200 x 108, 8 DIP in)].
                    std::vector<UI::Xaml::Controls::Border> hosts; collect(parent.try_as<Element>(),4,hosts,L"ThumbnailVisualHost"); if(!hosts.empty()) thumb=hosts[0];
                } else for(int i=0;i<count && !thumb;++i) if(auto fe=UI::Xaml::Media::VisualTreeHelper::GetChild(parent,i).try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==L"ThumbnailButtonElement") thumb=fe;
                if(!thumb || thumb.ActualWidth()<8 || thumb.ActualHeight()<8 || border.ActualWidth()<8) continue;
                const auto at=thumb.TransformToVisual(border).TransformPoint({0,0});
                const float w=float(thumb.ActualWidth()),h=float(thumb.ActualHeight());
                const float inset=std::max(0.0F,std::min(at.X,float(border.ActualHeight())-(at.Y+h)));
                const float radius=std::clamp(std::min(item_radius(),float(std::min(border.ActualWidth(),border.ActualHeight()))/2)-inset,0.0F,std::min(w,h)/2);
                Clipped* entry{}; for(auto& c:clipped_) if(c.border==border) entry=&c;
                // The preview's host uses the Scale property (0.8 here), and XAML then refuses its
                // element visual ("not allowed ... has the Scale property in use"). Its picture is
                // the host's child visual, in pixels (250 x 135 for 200 x 108 DIP): the clip goes
                // on that, in its units.
                UI::Composition::Visual visual{nullptr}; float unit=1;
                if(kind_==lg_flyout::Kind::preview) {
                    auto picture=UI::Xaml::Hosting::ElementCompositionPreview::GetElementChildVisual(thumb); if(!picture) continue;
                    if(picture.Size().x<8) if(auto holder=picture.try_as<UI::Composition::ContainerVisual>()) for(auto const& child:holder.Children()) if(child.Size().x>=8) { picture=child; break; }
                    if(picture.Size().x<8) continue;
                    visual=picture; unit=picture.Size().x/w;
                } else visual=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(thumb);
                if(entry && entry->visual!=visual) { try { entry->visual.Clip(entry->original); entry->visual.Opacity(entry->opacity); } catch(...) {} auto compositor=visual.Compositor(); *entry=Clipped{border,visual,visual.Clip(),compositor.CreateRoundedRectangleGeometry()}; visual.Clip(compositor.CreateGeometricClip(entry->geometry)); }
                if(!entry) {
                    auto compositor=visual.Compositor();
                    Clipped added{border,visual,visual.Clip(),compositor.CreateRoundedRectangleGeometry(),visual.Opacity()};
                    visual.Clip(compositor.CreateGeometricClip(added.geometry)); clipped_.push_back(added); entry=&clipped_.back();
                }
                if(kind_==lg_flyout::Kind::preview && entry->visual.Opacity()!=entry->opacity*preview_picture_opacity) entry->visual.Opacity(entry->opacity*preview_picture_opacity);
                entry->geometry.Offset({0,(-radius-4)*unit}); entry->geometry.Size({w*unit,(h+radius+4)*unit}); entry->geometry.CornerRadius({radius*unit,radius*unit});
            } catch(...) {}
        }
    }
    void restore_clips() noexcept {
        for(auto it=clipped_.rbegin();it!=clipped_.rend();++it) { try { it->visual.Clip(it->original); it->visual.Opacity(it->opacity); } catch(...) {} }
        clipped_.clear();
    }
    bool restore_pills() noexcept {
        restore_clips();
        bool ok=true;
        for(auto it=hidden_.rbegin();it!=hidden_.rend();++it) {
            try { if(UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(it->border)==it->visual) it->visual.IsVisible(it->original); } catch(...) { ok=false; }
        }
        hidden_.clear(); return ok;
    }
public:
    unsigned presents{}; bool moved{};
    HWND host() const { return host_; }
    FlyoutSurface(Grid root,HWND host,lg_flyout::Kind kind,std::function<Settings()> settings,std::shared_ptr<Counters> counters,
        lg_live::w::D3D11Device& device,CaptureItemCache& item_cache,unsigned slot,Policies& policies)
        :root_(std::move(root)),host_(host),kind_(kind),settings_(std::move(settings)),counters_(std::move(counters)),device_(device),item_cache_(item_cache),slot_(slot),policies_(&policies) {
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        try {
        const bool preview=kind_==lg_flyout::Kind::preview,alttab=kind_==lg_flyout::Kind::alttab,desktops=kind_==lg_flyout::Kind::desktops,snap=kind_==lg_flyout::Kind::snapassist,regional=preview || alttab || desktops || snap;
        demand(root_ && root_.Dispatcher().HasThreadAccess() && root_.IsLoaded(),L"flyout root identity");
        UI::Xaml::Controls::Border border{nullptr}; unsigned border_index{};
        if(preview) {
            // Canvas #HoverFlyoutCanvas > Grid #HoverFlyoutGrid > [Border #HoverFlyoutBackground,
            // Border #HoverFlyoutBackgroundShadowReceiver, ContentPresenter #HoverFlyoutContent].
            demand(root_.Name()==L"HoverFlyoutGrid",L"flyout root identity");
            for(unsigned i=0;i<root_.Children().Size();++i)
                if(auto b=root_.Children().GetAt(i).try_as<UI::Xaml::Controls::Border>(); b && b.Name()==L"HoverFlyoutBackground") { border=b; border_index=i; }
        } else if(desktops) {
            // Switcher.VirtualDesktopBarElement > Grid #GridElement > [Border
            // #VirtualDesktopSwitcherBackground, ScrollViewer #DesktopsListScrollViewer].
            const auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(root_);
            demand(root_.Name()==L"GridElement" && parent && std::wstring_view(get_class_name(parent)).ends_with(L"VirtualDesktopBarElement"),L"flyout root identity");
            for(unsigned i=0;i<root_.Children().Size();++i)
                if(auto b=root_.Children().GetAt(i).try_as<UI::Xaml::Controls::Border>(); b && b.Name()==L"VirtualDesktopSwitcherBackground") { border=b; border_index=i; }
        } else if(snap) {
            // Switcher.SnapAssistList #SnapAssistList > Grid > [Border #ListBackground, SwitchItemList #ItemList] (M5 S3).
            auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(root_).try_as<UI::Xaml::FrameworkElement>();
            demand(parent && parent.Name()==L"SnapAssistList",L"flyout root identity");
            for(unsigned i=0;i<root_.Children().Size();++i)
                if(auto b=root_.Children().GetAt(i).try_as<UI::Xaml::Controls::Border>(); b && b.Name()==L"ListBackground") { border=b; border_index=i; }
        } else if(alttab) {
            // Switcher.AltTab #AltTabRoot > Grid #ModalRootGrid > Border #BackgroundElement > the list.
            auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(root_).try_as<UI::Xaml::FrameworkElement>();
            demand(root_.Name()==L"ModalRootGrid" && parent && parent.Name()==L"AltTabRoot",L"flyout root identity");
            for(unsigned i=0;i<root_.Children().Size();++i)
                if(auto b=root_.Children().GetAt(i).try_as<UI::Xaml::Controls::Border>(); b && b.Name()==L"BackgroundElement") { border=b; border_index=i; }
        } else {
            demand(root_.Name()==L"OverflowRootGrid"
                && get_class_name(UI::Xaml::Media::VisualTreeHelper::GetParent(root_))==L"SystemTray.NotificationAreaOverflow"
                && root_.Children().Size()==2,L"flyout root identity");
            border=root_.Children().GetAt(0).try_as<UI::Xaml::Controls::Border>();
            demand(border && border.Name()==L"OverflowFlyoutBackgroundBorder",L"flyout background identity");
        }
        demand(bool(border),L"flyout background identity");
        DWORD pid{}; GetWindowThreadProcessId(host_,&pid);
        demand(pid==GetCurrentProcessId() && IsWindowVisible(host_) && GetWindowRect(host_,&rect_),L"flyout host");
        host_rect_=rect_; presented_=preview && lg_flyout::is_taskbar_window(host_);
        HMONITOR monitor=MonitorFromWindow(host_,MONITOR_DEFAULTTONULL);
        if(presented_) {
            // The island is the screen's size at its monitor's origin (the taskbar's monitor), at the island's scale.
            const auto island=root_.XamlRoot(); demand(island && island.RasterizationScale()>0,L"flyout XAML root");
            MONITORINFO mi{}; mi.cbSize=sizeof(mi); demand(GetMonitorInfoW(monitor,&mi),L"flyout monitor"); rect_=mi.rcMonitor;
            dpi_=UINT(std::lround(island.RasterizationScale()*96));
        } else dpi_=GetDpiForWindow(host_);
        const float scale=float(dpi_)/96;
        width_=rect_.right-rect_.left; height_=rect_.bottom-rect_.top;
        demand(dpi_ && width_>=16 && height_>=16 && (regional ? width_<=8192 && height_<=8192 : width_<=2048 && height_<=2048),L"flyout extent");
        const auto xaml=root_.XamlRoot(); demand(xaml && xaml.Content(),L"flyout XAML root");
        demand(std::abs(xaml.Size().Width*scale-width_)<1.5 && std::abs(xaml.Size().Height*scale-height_)<1.5,L"flyout viewport");
        const auto origin=root_.TransformToVisual(base()).TransformPoint({0,0});
        const auto corner=border.TransformToVisual(base()).TransformPoint({0,0});
        const float w=float(border.ActualWidth())*scale,h=float(border.ActualHeight())*scale;
        tw_=width_; th_=height_;
        if(regional) {
            // The card and a margin. Preview: 300 DIP to each side, so it can slide to a neighbouring
            // taskbar button inside one texture, and 40 DIP above and below. A full-width band
            // cost about 135 MiB in Explorer at 2560 px; the surface restarts when the card
            // leaves the region instead, and the native card shows until it has (200 DIP was not
            // enough for a neighbour whose button is 190 DIP away).
            // Alt+Tab: 48 DIP all round (its panel does not slide).
            // The desktops list: 48 DIP at the sides, and room above and below for its opening slide.
            // Snap Assist: its whole window (the card and its margin).
            const float side=(preview ? 300 : snap ? 4096 : 48)*scale,above=snap ? 4096*scale : alttab ? 48*scale : h+40*scale,below=snap ? 4096*scale : alttab ? h+48*scale : 2*h+40*scale;
            const float x0=std::clamp(std::floor(corner.X*scale-side),0.0F,float(width_)),x1=std::clamp(std::ceil(corner.X*scale+w+side),0.0F,float(width_));
            // The card slides up by about its own height when the preview opens and back down when it
            // closes, and the surface may start anywhere along that: one card height more each way.
            const float y0=std::clamp(std::floor(corner.Y*scale-above),0.0F,float(height_)),y1=std::clamp(std::ceil(corner.Y*scale+below),0.0F,float(height_));
            demand(x1-x0>=16 && y1-y0>=16,L"flyout background bounds");
            ox_=x0/scale; oy_=y0/scale; tw_=UINT(x1-x0); th_=UINT(y1-y0);
            if(presented_) { wchar_t pr[200]{}; swprintf_s(pr,L"preview of the newer taskbar: monitor %ld,%ld %ldx%ld, scale %.2f\n",rect_.left,rect_.top,rect_.right-rect_.left,rect_.bottom-rect_.top,scale); lg_flyout::log(pr); }
            wchar_t row[200]{}; swprintf_s(row,snap ? L"snapassist card %.1f,%.1f %.1fx%.1f window %ux%u region %.0f,%.0f %ux%u\n" : alttab ? L"alttab card %.1f,%.1f %.1fx%.1f window %ux%u region %.0f,%.0f %ux%u\n" : desktops ? L"desktops card %.1f,%.1f %.1fx%.1f window %ux%u region %.0f,%.0f %ux%u\n" : L"preview card %.1f,%.1f %.1fx%.1f window %ux%u region %.0f,%.0f %ux%u\n",corner.X,corner.Y,w/scale,h/scale,width_,height_,x0,y0,tw_,th_); lg_flyout::log(row);
        }
        // Diagnostic (2026-11-18): whether Alt+Tab's elements are the same objects at each opening.
        if(alttab) { wchar_t ids[160]{}; swprintf_s(ids,L"alttab elements root=%p border=%p window=%p\n",winrt::get_abi(root_),winrt::get_abi(border),static_cast<void*>(host_)); lg_flyout::log(ids); }
        const float left=(corner.X-ox_)*scale,top=(corner.Y-oy_)*scale;
        RECT region{rect_.left+LONG(std::lround(ox_*scale)),rect_.top+LONG(std::lround(oy_*scale)),0,0}; region.right=region.left+LONG(tw_); region.bottom=region.top+LONG(th_);
        // The card slides in from below the window while the flyout opens (and out again when it
        // closes), so it may lie partly or wholly outside the window here; the window clips it.
        demand(w>=8 && h>=8,L"flyout background bounds");
        MONITORINFO info{}; info.cbSize=sizeof(info);
        demand(GetMonitorInfoW(monitor,&info),L"flyout monitor");
        if(alttab || snap) brushes_=std::make_unique<BackgroundBrushLease>(border,snap);
        else { LingeringBackground::release(kind_); background_=std::make_unique<BackgroundVisibilityLease>(std::vector<Element>{border}); }
        // The window preview's window is excluded at its first opening and stays so until the
        // session ends (Policies::keep): changing its display affinity while it is hidden, as the
        // reset at every close did, left Task View's desktop bar dead (2026-11-20).
        if(snap) start_visual_backdrop(scale); // its own background: no screen capture, no exclusion
        else { if(!presented_) policy_=preview ? policies.keep(host_) : policies.acquire(host_);
            source_=std::make_unique<lg_live::MonitorSource>(device_,region,false,&item_cache_,slot_,host_); }
        lg_live::OpticalGeometry optical{left,top,w,h,scale,
            float(region.left-info.rcMonitor.left)/scale,float(region.top-info.rcMonitor.top)/scale,
            float(info.rcMonitor.right-info.rcMonitor.left)/scale,float(info.rcMonitor.bottom-info.rcMonitor.top)/scale};
        // Light directly over the panel centre (monitor DIPs), see panel_style().
        light_x_=optical.light_origin_x+(left+w/2)/scale; light_y_=optical.light_origin_y+(top+h/2)/scale;
        glass_=std::make_unique<lg_live::OpticalGlass>(device_,tw_,th_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,!alttab && !snap);
        applied_style_=lg_flyout::style_generation();
        // One island with the flyout's own corner radius (the constructor default is the bar capsule).
        native_radius_=float(border.CornerRadius().TopLeft); margin_=std::min(left,float(width_)-left-w)/scale;
        // The preview's card has no corner radius of its own (its background control draws the
        // corner). Its free space is the gap between the card and the taskbar below it, which is
        // the part of the grid's height the card does not fill (12 DIP here).
        if(preview) { if(native_radius_<1) native_radius_=8; margin_=std::clamp(float(root_.ActualHeight()-border.ActualHeight()),0.0F,24.0F); }
        if(alttab) margin_=40; // Free space all round its panel.
        if(snap) margin_=std::max(0.0F,std::min({left,top,float(width_)-left-w,float(height_)-top-h})/scale); // 12.8 DIP all round
        // The desktops list: its card sits in the middle of its window's height once it has slid in
        // (it is still sliding here), so half the difference is the free space above and below.
        if(desktops) margin_=std::clamp((float(height_)-h)/scale/2,0.0F,24.0F);
        {
            // Remove the native shadow from the card and the elements around it.
            Element e=border;
            for(int level=0;level<5 && e;++level) {
                auto shadow=e.Shadow();
                if(shadow) { shadows_.push_back({e,shadow}); e.Shadow(nullptr); }
                e=UI::Xaml::Media::VisualTreeHelper::GetParent(e).try_as<Element>();
            }
        }
        items_=root_; border_=border; measure_hover(); origin_x_=optical.light_origin_x; origin_y_=optical.light_origin_y;
        card_=shaped(left/scale,top/scale,w/scale,h/scale); glass_->set_surfaces({card_},{});
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=tw_; desc.Height=th_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
        com_ptr<ID3D11Texture2D> buffer; check_hresult(chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
        com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
        const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero);
        check_hresult(chain_->Present(0,0));
        auto compositor=ElementCompositionPreview::GetElementVisual(root_).Compositor();
        UI::Composition::ICompositionSurface surface{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(chain_.get(),
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        brush_=compositor.CreateSurfaceBrush(surface); brush_.Stretch(UI::Composition::CompositionStretch::None);
        brush_.HorizontalAlignmentRatio(0); brush_.VerticalAlignmentRatio(0);
        // The texture covers the whole flyout window; the plane sits at the root's origin.
        sprite_=compositor.CreateSpriteVisual(); sprite_.Size({float(tw_),float(th_)}); sprite_.Scale({1/scale,1/scale,1});
        sprite_.Offset({ox_-origin.X,oy_-origin.Y,0}); sprite_.Brush(brush_);
        plane_=UI::Xaml::Controls::Border(); plane_.Name(L"LiquidGlassFlyoutOutput"); plane_.IsHitTestVisible(false);
        // No explicit size: an empty stretched Border asks for nothing, so the flyout's own
        // content-sized layout (and with it the window rectangle) stays as it was.
        ElementCompositionPreview::SetElementChildVisual(plane_,sprite_); root_.Children().InsertAt(alttab || snap ? border_index : preview || desktops ? border_index+1 : 1,plane_); children_=root_.Children().Size();
        if(!preview && policy_) policy_->exclude(); // The preview's was excluded by keep().
        // The window preview and the tray flyout: the native card goes at once. Its blur shows a
        // plain light fallback colour until it is ready, which was the white flash at opening
        // (observed 2026-11-18); the glass needs about three captured frames before it can
        // draw, so the card is clear for that moment instead of white.
        if(kind_==lg_flyout::Kind::preview || kind_==lg_flyout::Kind::overflow) { background_->suppress(); suppressed_=true; }
        // Alt+Tab too: its native panel showed for the first 50 ms or so of every opening (2026-11-18).
        // The panel is clear until the glass draws, like the preview's card.
        if(kind_==lg_flyout::Kind::alttab || kind_==lg_flyout::Kind::snapassist) { brushes_->suppress(); suppressed_=true; }
        if(kind_==lg_flyout::Kind::snapassist) hide_panel_xaml(); // the items too, until the glass draws
        // The panel itself is hidden here too when nothing has hidden it yet (2026-11-19: the
        // surface was often made before the queued hiding ran, and the panel's items showed
        // until the glass drew); the glass reveals it, or the tick after 110 ms.
        if(kind_==lg_flyout::Kind::alttab) { try { root_visual_=ElementCompositionPreview::GetElementVisual(root_); if(root_visual_.IsVisible()) root_visual_.IsVisible(false); panel_hidden_=true; } catch(...) {} }
        if(presented_) { content_visual_=ElementCompositionPreview::GetElementVisual(root_); content_opacity_=content_visual_.Opacity(); content_visual_.Opacity(0); content_hidden_=true; }
        check_hresult(DwmFlush()); if(source_) source_->reset_epoch(); started_=GetTickCount64(); // Snap Assist has no source (its still backdrop)
        ++counters_->opens;
        } catch(...) { close(); throw; }
    }
    FlyoutSurface(FlyoutSurface const&)=delete;
    void reveal() noexcept {
        panel_hidden_=false; give_panel_back(true); if(!root_visual_) return;
        try { root_visual_.IsVisible(true); auto fade=root_visual_.Compositor().CreateScalarKeyFrameAnimation(); fade.InsertKeyFrame(0,0); fade.InsertKeyFrame(1,1);
              fade.Duration(std::chrono::milliseconds(110)); root_visual_.StartAnimation(L"Opacity",fade); }
        catch(...) { try { root_visual_.IsVisible(true); } catch(...) {} }
    }
    // Throws SuspendSurface when the flyout is hidden, moved or disabled; anything else is a fault.
    void tick() {
        using lg_live::demand;
        RECT now{};
        if(!IsWindowVisible(host_)) throw lg_session::SuspendSurface{};
        // A shell window can stay "visible" while DWM cloaks it; that is hidden too.
        { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(host_,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) throw lg_session::SuspendSurface{}; }
        if(panel_hidden_ && GetTickCount64()-started_>=110) reveal(); // No glass yet: the panel shows anyway.
        // The newer taskbar's preview: its card collapses as it closes, before its window goes.
        if(presented_ && (border_.ActualWidth()<8 || border_.ActualHeight()<8)) throw lg_session::SuspendSurface{};
        const bool rescaled=presented_ ? UINT(std::lround(root_.XamlRoot().RasterizationScale()*96))!=dpi_ : GetDpiForWindow(host_)!=dpi_;
        if(!GetWindowRect(host_,&now) || !EqualRect(&now,presented_ ? &host_rect_ : &rect_) || rescaled || !root_.IsLoaded()) {
            wchar_t row[200]{}; swprintf_s(row,L"flyout moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld loaded=%d\n",rect_.left,rect_.top,rect_.right-rect_.left,rect_.bottom-rect_.top,
                now.left,now.top,now.right-now.left,now.bottom-now.top,int(root_.IsLoaded())); lg_flyout::log(row);
            moved=true; throw lg_session::SuspendSurface{};
        }
        const auto config=settings_();
        if(!config.enabled || !config.capture_consent || !config.valid()) throw lg_session::SuspendSurface{};
        demand(!source_ || source_->frozen() || presented_ || policy_->active(),L"flyout capture policy changed");
        unsigned index{}; demand(root_.Children().IndexOf(plane_,index) && root_.Children().Size()==children_,L"flyout tree changed");
        // The plane is laid out inside the root's padding, so its own position (known only after
        // layout) decides where the window-sized texture goes, not the root's origin.
        {
            // Every tick: the card slides in when the flyout opens and out when it closes (about
            // 170 ms each), and the glass island has to be where the card is in each frame.
            {
                const auto c=border_.TransformToVisual(base()).TransformPoint({0,0});
                // The preview's card left its band (another row, a larger list): start again there.
                if(kind_!=lg_flyout::Kind::overflow) {
                    const float s=float(dpi_)/96,l=(c.X-ox_)*s,t=(c.Y-oy_)*s,r=l+float(border_.ActualWidth())*s,b=t+float(border_.ActualHeight())*s;
                    // Keep 10 DIP for the grown capsule; the window's own edges do not count.
                    const float pad=10*s; const bool at_left=ox_<=0,at_top=oy_<=0,at_right=ox_*s+float(tw_)>=float(width_)-1,at_bottom=oy_*s+float(th_)>=float(height_)-1;
                    if((l<pad && !at_left) || (t<pad && !at_top) || (r>float(tw_)-pad && !at_right) || (b>float(th_)-pad && !at_bottom)) {
                        wchar_t row[200]{}; swprintf_s(row,L"flyout card left its band: %.0f,%.0f..%.0f,%.0f px in %ux%u after %llu ms\n",l,t,r,b,tw_,th_,GetTickCount64()-started_); lg_flyout::log(row);
                        moved=true; throw lg_session::SuspendSurface{}; }
                }
                const lg_live::GlassRect card=shaped(c.X-ox_,c.Y-oy_,float(border_.ActualWidth()),float(border_.ActualHeight()));
                if(card.radius!=card_.radius || std::abs(card.left-card_.left)>0.05F ||std::abs(card.top-card_.top)>0.05F || std::abs(card.width-card_.width)>0.05F || std::abs(card.height-card_.height)>0.05F) {
                    card_=card; glass_->set_surfaces({card_},pill_rects_); card_moved_at_=GetTickCount64(); dirty_=true;
                    light_x_=origin_x_+card.left+card.width/2; light_y_=origin_y_+card.top+card.height/2;
                    glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style()));
                }
            }
            widen_region();
            if(plane_.ActualWidth()>0) {
                const auto at=plane_.TransformToVisual(base()).TransformPoint({0,0});
                if(!aligned_ || at.X!=plane_x_ || at.Y!=plane_y_) { plane_x_=at.X; plane_y_=at.Y; sprite_.Offset({ox_-at.X,oy_-at.Y,0}); aligned_=true; }
            }
        }
        if(!aligned_) return;
        // The first second: every tick, so a highlight that is built late is not seen either.
        // The preview: always, as its items are built anew when the pointer goes to another button.
        if(GetTickCount64()-started_<1000 || kind_==lg_flyout::Kind::preview) scan_highlights();
        demand(!suppressed_ || (background_ ? background_->suppressed() : brushes_->suppressed()),L"flyout background changed");
        ID3D11Texture2D* texture{};
        if(visual_backdrop_) {
            // Snap Assist: its still backdrop, drawn again only when the card or the style changes.
            if(!backdrop_) { poll_backdrop(); if(!backdrop_) { demand(GetTickCount64()-started_<2000,L"snapassist backdrop timeout"); return; } dirty_=true; }
            if(applied_style_!=lg_flyout::style_generation()) dirty_=true;
            if(!dirty_) return;
            texture=backdrop_.get();
        } else {
            // Lent to a tooltip over the tray flyout (overflow_lend): the last backdrop is kept (the capture
            // ends, so the glass never samples itself) and the window's exclusion lifted, so the tooltip's
            // capture sees the flyout. Given back: excluded again and live; the first two frames, perhaps
            // composed before the exclusion took effect, are dropped (thaw). Not with the still backdrop,
            // which keeps the window capture-visible all along.
            if(kind_==lg_flyout::Kind::overflow && policies_ && !lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
                if(lg_flyout::overflow_lend && !lent_ && !source_->frozen() && source_->accepted>2) {
                    source_->freeze(); demand(policy_->restore(),L"flyout could not lift its capture exclusion for a tooltip");
                    lent_=true; lg_flyout::overflow_lent=true; if(++lends_<=12) lg_flyout::log(L"tray flyout lent to a tooltip: capture-visible, backdrop kept\n");
                } else if(!lg_flyout::overflow_lend && lent_) {
                    lent_=false; lg_flyout::overflow_lent=false;
                    policy_=policies_->acquire(host_); policy_->exclude(); source_->thaw();
                    if(lends_<=12) lg_flyout::log(L"tray flyout given back by its tooltip: excluded and live again\n");
                }
            }
            (void)source_->poll();
            if(source_->accepted<=2) return;
            if(presented_ && content_hidden_) {
                if(source_->accepted<=clean_frames || GetTickCount64()-started_<clean_ms) return;
                source_->freeze(); show_content(true);
                if(++lg_flyout::clean_logs<=12) { wchar_t row[120]{}; swprintf_s(row,L"preview backdrop taken with the preview hidden: %u frames, %llu ms\n",source_->accepted,GetTickCount64()-started_); lg_flyout::log(row); }
            }
            // Still backdrop (see TaskbarSurface): the clean picture is kept and the flyout becomes
            // capture-visible, all while it is shown. A switch back to live applies at its next opening.
            if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
                source_->freeze(); demand(policy_->restore(),L"flyout still backdrop could not lift the capture exclusion");
            }
            if(!pacer_.accept(lg_live::clock_ticks(),config.frames_per_second,source_->accepted,source_->timestamp())) return;
            texture=source_->texture();
        }
        if(applied_style_!=lg_flyout::style_generation()) {
            glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation();
        }
        if(suppressed_) { clips_allowed_=true; update_pills(); }
        glass_->render(texture,{},visual_backdrop_ ? 0.0F : float(GetTickCount64()-started_)/1000);
        if(glass_->present(chain_.get(),0,th_)) {
            ++presents; ++counters_->presents; dirty_=false;
            if(panel_hidden_) reveal();
            // A presented frame reaches the screen a composition or two after XAML's own change
            // (2026-11-18: a white flash as a preview or the tray flyout opens). The
            // native background therefore goes only once glass frames have been on screen for
            // 40 ms; until then both are drawn, glass over the native card.
            if(!first_present_) first_present_=GetTickCount64();
            if(!suppressed_ && presents>=2 && GetTickCount64()-first_present_>=40) { if(background_) background_->suppress(); else brushes_->suppress(); suppressed_=true; }
        }
    }
    bool close() noexcept {
        if(closed_) return true; bool ok=true;
        show_content(false);
        if(!restore_pills()) ok=false;
        if(background_ && linger_ && suppressed_ && (kind_==lg_flyout::Kind::preview || kind_==lg_flyout::Kind::overflow)) LingeringBackground::hold(kind_,std::move(background_));
        else if(background_ && !background_->restore()) ok=false;
        if(root_visual_) { try { root_visual_.StopAnimation(L"Opacity"); root_visual_.Opacity(1); root_visual_.IsVisible(true); } catch(...) {} root_visual_=nullptr; panel_hidden_=false; }
        give_panel_back(false); panel_hidden_=false;
        if(brushes_ && !brushes_->restore()) ok=false;
        restore_region();
        for(auto it=shadows_.rbegin();it!=shadows_.rend();++it) { try { if(!it->element.Shadow()) it->element.Shadow(it->shadow); } catch(...) { ok=false; } }
        if(ok) shadows_.clear();
        // The preview's exclusion is kept (Policies::keep); the session's end restores it.
        if(policy_ && kind_!=lg_flyout::Kind::preview && !policy_->restore()) ok=false;
        if(lent_) { lent_=false; lg_flyout::overflow_lent=false; }
        try { if(source_) source_->stop(); source_.reset(); } catch(...) { ok=false; }
        end_capture(); backdrop_=nullptr;
        try {
            if(plane_) { unsigned index{}; if(root_ && root_.Children().IndexOf(plane_,index)) root_.Children().RemoveAt(index);
                UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(plane_,nullptr); }
        } catch(...) { ok=false; }
        if(!ok) return false;
        try {
            if(sprite_) { sprite_.Brush(nullptr); sprite_.Close(); sprite_=nullptr; }
            if(brush_) { brush_.Surface(nullptr); brush_.Close(); brush_=nullptr; }
            plane_=nullptr; glass_.reset(); chain_=nullptr;
            if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); }
            policy_.reset(); background_.reset(); brushes_.reset(); root_=nullptr; border_=nullptr; items_=nullptr; highlights_.clear(); ++counters_->closes; closed_=true;
        } catch(...) { return false; }
        return true;
    }
    ~FlyoutSurface() { close(); }
};

// Owned by Runtime; UI thread only. One manager per kind of flyout on the taskbar's thread (the
// tray overflow, the window preview), so both can have glass at the same time; they share the
// slot's device, which the runtime lets go when both have been idle.
class FlyoutManager final {
    lg_flyout::Kind only_; std::unique_ptr<FlyoutSurface> surface_;
    // locate_after_: no new locator request before this; the registry is still read every tick.
    ULONGLONG next_check_{},retry_after_{},locate_after_{},seen_{},idle_since_{},bare_since_{}; bool holding_{}; unsigned faults_{},opens_{},restarts_{};
    winrt::weak_ref<UI::Xaml::XamlRoot> preview_top_; // The preview island; its content is rebuilt per showing.
    // The newer taskbar: once its preview island is located, the grid itself says when a preview opens (its size from
    // collapsed to the card's; its window comes late, if at all, and capture exclusions do not reach it). A surface
    // starts then, with the taskbar's window as host, and not again until the grid has been seen collapsed (a preview
    // sliding out has the card's size too).
    bool armed_{true};
    static bool newer() {
#ifndef LG_RUNTIME_CLASSIC_GLASS
        return lg_layout::newer_taskbar;
#else
        return false;
#endif
    }
    static bool collapsed(Grid const& g) { try { return !g || g.ActualWidth()<8 || g.ActualHeight()<8; } catch(...) { return true; } }
    static HWND preview_window() {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{};
            if(GetWindowThreadProcessId(w,&pid)==GetCurrentThreadId() && pid==GetCurrentProcessId() && IsWindowVisible(w) && GetWindowTextLengthW(w)==0) return w;
        }
#ifndef LG_RUNTIME_CLASSIC_GLASS
        // The newer taskbar: the windowed popup of this thread with no size (lg_flyout::popup_host_class).
        if(lg_layout::newer_taskbar) for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::popup_host_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::popup_host_class,nullptr)) {
            DWORD pid{}; RECT r{};
            if(GetWindowThreadProcessId(w,&pid)==GetCurrentThreadId() && pid==GetCurrentProcessId() && IsWindowVisible(w) && GetWindowRect(w,&r) && IsRectEmpty(&r)) return w;
        }
#endif
        return nullptr;
    }
    static Grid find_preview_grid(Element const& from,int depth) {
        if(!from || depth<0) return nullptr;
        if(auto grid=from.try_as<Grid>(); grid && grid.Name()==L"HoverFlyoutGrid") return grid.IsLoaded() ? grid : nullptr;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) if(auto found=find_preview_grid(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),depth-1)) return found;
        return nullptr;
    }
    Grid preview_root() {
        auto top=preview_top_.get();
        if(!top) {
            Grid seen{nullptr};
            { std::lock_guard lock(lg_flyout::registry.mutex); if(lg_flyout::registry.preview_found) seen=lg_flyout::registry.preview.get(); }
            if(!seen) return nullptr;
            top=seen.XamlRoot(); if(!top) return nullptr;
            preview_top_=winrt::make_weak(top); lg_flyout::preview_island=preview_top_;
        }
        return find_preview_grid(top.Content(),14);
    }
    static HWND overflow_window() {
        HWND window=FindWindowW(lg_flyout::overflow_window_class,nullptr); DWORD pid{};
        if(!window || GetWindowThreadProcessId(window,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId()) return nullptr;
        return window;
    }
    void retire(wchar_t const* why) {
        if(!surface_) return;
        const auto presents=surface_->presents;
        if(std::wstring_view(why)==L"hidden" || std::wstring_view(why)==L"moved") surface_->linger();
        if(surface_->close()) surface_.reset();
        if(std::wstring_view(why)==L"moved") armed_=true; // started again where the card went
        wchar_t row[160]{}; swprintf_s(row,L"flyout surface closed (%s) presents=%u retained=%d\n",why,presents,int(bool(surface_))); lg_flyout::log(row);
        if(!surface_) idle_since_=GetTickCount64();
    }
public:
    explicit FlyoutManager(lg_flyout::Kind only):only_(only) {}
    // Five seconds after the last surface of every manager closed the runtime lets the slot's
    // device go. The device and what the driver keeps for it are most of a flyout surface's
    // memory in Explorer; a new one is made at the next showing.
    bool idle() const { return !surface_ && GetTickCount64()-idle_since_>=5000; }
    bool holding() const { return holding_; }
    void released() { holding_=false; }
    bool closed() const { return !surface_; }
    void stop() { retire(L"session stop"); LingeringBackground::release(); }
    // diagnostics_released: the session's own TAP has let go, so a locator connection may be made.
    template<class Start> void tick(bool running,bool diagnostics_released,Start&& start) {
        if(!running) LingeringBackground::release();
#ifdef LG_RUNTIME_INPUT_SURVEY
        if(running && only_==lg_flyout::Kind::overflow) lg_flyout::survey_input(diagnostics_released);
#endif
        if(surface_) {
            if(!running) { retire(L"session not running"); return; }
            try { surface_->tick(); }
            catch(lg_session::SuspendSurface const&) {
                // The flyout settles its size while opening; give a moved window time, and stop
                // after repeated restarts that never presented (a start/stop loop).
                const bool moved=surface_->moved,blank=surface_->presents==0;
                retire(moved ? L"moved" : L"hidden");
                // A surface that was showing starts again at once: the native card is seen until it does.
                if(moved) { retry_after_=GetTickCount64()+(blank ? 150 : 0); if(blank && ++restarts_>=20) { faults_=3; lg_flyout::log(L"flyout disabled: restart loop\n"); } }
                else restarts_=0;
            }
            catch(...) {
                const bool quiet=lg_live::hdr_refusal();   // HDR, or the capture service not answering: not a fault
                if(!quiet) ++faults_;
                wchar_t row[240]{};
                if(quiet) { lg_live::quiet_text(row,std::size(row)-1,L"flyout tick"); wcscat_s(row,L"\n"); }
                else try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"flyout fault tick hr=0x%08X reason=%s\n",unsigned(e.code()),e.message().c_str()); }
                catch(...) { swprintf_s(row,L"flyout fault tick non-hresult\n"); }
                lg_flyout::log(row); retire(L"fault"); retry_after_=GetTickCount64()+2000;
            }
            return;
        }
        const auto now=GetTickCount64();
        // This kind's card is held hidden from its last showing. If the flyout is up without a
        // surface for 400 ms (or the flyouts are disabled), no glass is coming: give the card back.
        if(LingeringBackground::held(only_)) {
            bool up{};
            if(only_==lg_flyout::Kind::overflow) { const HWND w=overflow_window(); up=w && IsWindowVisible(w); }
            else if(only_==lg_flyout::Kind::preview) up=preview_window()!=nullptr;
            if(!up) bare_since_=0;
            else {
                if(!bare_since_) bare_since_=now;
                if(now-bare_since_>=400 || faults_>=3) {
                    LingeringBackground::release(only_); bare_since_=0;
                    lg_flyout::log(only_==lg_flyout::Kind::overflow ? L"tray flyout card given back: no glass after 400 ms\n" : L"preview card given back: no glass after 400 ms\n");
                }
            }
        } else bare_since_=0;
        if(!running || faults_>=3 || now<next_check_ || now<retry_after_) return;
        next_check_=now+10; // The opening slide is short; look for the window nearly every frame.
        HWND window{}; const auto kind=only_; Grid root{nullptr};
        if(kind==lg_flyout::Kind::overflow) { window=overflow_window(); if(!window || !IsWindowVisible(window)) { seen_=0; return; } }
        else if(newer() && preview_top_.get()) {
            // The newer taskbar, its preview island located: the grid decides (see armed_).
            try { root=preview_root(); } catch(...) { root=nullptr; preview_top_=nullptr; }
            if(collapsed(root)) { armed_=true; seen_=0; return; }
            if(!armed_) return;
            window=lg_flyout::taskbar_window(); if(!window) return;
        }
        else {
            window=preview_window();
            if(!window) { seen_=0; return; }
            if(!seen_) seen_=now;
            try { root=preview_root(); } catch(...) { root=nullptr; preview_top_=nullptr; }
            // The newer taskbar's first showing (just located): the taskbar's window as host, as above.
            if(root && newer()) { if(collapsed(root)) { armed_=true; return; } if(!armed_) return; window=lg_flyout::taskbar_window(); if(!window) return; }
            if(!root) {
                // The island root is known but the grid is not built yet: look again next time.
                // Known for a while and still no grid under it: the island was replaced, locate again.
                if(preview_top_.get() && now-seen_>1500) { preview_top_=nullptr; std::lock_guard lock(lg_flyout::registry.mutex); lg_flyout::registry.preview_found=false; lg_flyout::registry.preview=nullptr; seen_=now; }
                if(!preview_top_.get() && diagnostics_released && !lg_flyout::registry.busy && now>=locate_after_) {
                    { std::lock_guard lock(lg_flyout::registry.mutex); lg_flyout::registry.preview_found=false; lg_flyout::registry.preview=nullptr; }
                    (void)lg_flyout::start_locator(L"the window preview",lg_flyout::Want::preview); locate_after_=now+500;
                }
                return;
            }
        }
        if(!seen_) seen_=now;
        // The newer taskbar's preview collapses its grid (to about 2x14 DIP) as it closes, about 200 ms before its window
        // goes: not an opening, and no try that could count as a fault.
        if(kind==lg_flyout::Kind::preview) { bool collapsed{}; try { collapsed=root && (root.ActualWidth()<8 || root.ActualHeight()<8); } catch(...) {} if(collapsed) return; }
        if(kind==lg_flyout::Kind::overflow) { std::lock_guard lock(lg_flyout::registry.mutex); if(lg_flyout::registry.found) root=lg_flyout::registry.overflow.get(); }
        bool usable{}; try { usable=root && root.IsLoaded(); } catch(...) {}
        if(!usable) {
            // Not located yet, or the island was rebuilt: look again (bounded).
            if(diagnostics_released && !lg_flyout::registry.busy && now>=locate_after_) {
                { std::lock_guard lock(lg_flyout::registry.mutex); lg_flyout::registry.found=false; lg_flyout::registry.overflow=nullptr; }
                (void)lg_flyout::start_locator(L"the tray overflow",lg_flyout::Want::overflow); locate_after_=now+500;
            }
            return;
        }
        try { surface_=start(root,window,kind); ++opens_; holding_=true; restarts_=0; if(kind==lg_flyout::Kind::preview) armed_=false;
            wchar_t row[120]{}; swprintf_s(row,kind==lg_flyout::Kind::preview ? L"preview surface started open=%u seen_to_start=%llu ms start_cost=%llu ms\n" : L"flyout surface started open=%u seen_to_start=%llu ms start_cost=%llu ms\n",opens_,now-seen_,GetTickCount64()-now); lg_flyout::log(row); }
        catch(...) {
            // While the flyout is still opening its layout is not final: wait, do not count a fault.
            bool settling{};
            try { throw; } catch(winrt::hresult_error const& e) { const std::wstring_view m(e.message()); settling=m==L"flyout background bounds" || m==L"flyout viewport"; } catch(...) {}
            if(settling && ++restarts_<20) { retry_after_=now+100; return; }
            const bool quiet=lg_live::hdr_refusal();   // HDR, or the capture service not answering: not a fault
            if(!quiet) ++faults_;
            LingeringBackground::release(only_); wchar_t row[240]{};
            if(quiet) { lg_live::quiet_text(row,std::size(row)-1,L"flyout start"); wcscat_s(row,L"\n"); }
            else try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"flyout fault start hr=0x%08X reason=%s\n",unsigned(e.code()),e.message().c_str()); }
            catch(...) { swprintf_s(row,L"flyout fault start non-hresult\n"); }
            lg_flyout::log(row); retry_after_=now+2000;
        }
    }
};


// Task View. Unlike the other surfaces, what is seen behind its panels is its own background
// (the wallpaper under an acrylic layer), part of the same window, so capturing the screen with
// the window excluded would show the wrong thing. The wallpaper element is captured once as a
// composition visual, blurred and tinted on the CPU as the acrylic layer does, and that still
// image is the glass's backdrop. Islands: the virtual desktop bar and one card per window.
// The wallpaper is held by a child visual at device resolution (2560 x 1440 scaled by 0.8 at
// 125 %); that visual is what is captured, so the backdrop is as sharp as the wallpaper itself.
class TaskViewSurface final {
    using Border=UI::Xaml::Controls::Border;
    using Pool=winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool;
    Grid root_{nullptr}; HWND host_{}; lg_live::w::D3D11Device& device_; std::function<Settings()> settings_;
    UI::Xaml::FrameworkElement list_{nullptr}; Border dimming_{nullptr},bar_{nullptr},plane_{nullptr};
    // The dragged window's glass goes on a layer of its own above every card and the bar (2026-11-18):
    // an empty element at the top of the root from the start, which the
    // drag's own element (added later) stays above. Its glass is made at the first drag.
    Border top_plane_{nullptr}; UI::Composition::SpriteVisual drag_sprite_{nullptr}; UI::Composition::CompositionSurfaceBrush drag_brush_{nullptr};
    // A drop into the card's place lands under the cards, right above the main glass: the card's
    // picture and title strip come back above the landing glass at once. On the top layer the
    // landing glass covered the picture until the handover, causing a flash (2026-11-18).
    Border low_plane_{nullptr}; bool drag_low_{};
    // The drag's element leaving the tree is the drop, seen in the frame where the card comes
    // back: the glass goes under the cards in that same frame. The tick alone (up to 4 ms later)
    // was sometimes a frame late, and the glass briefly covered the picture (2026-11-18).
    UI::Xaml::FrameworkElement::Unloaded_revoker drag_unloaded_{};
    // Diagnostic (2026-11-18: after a while Task View acted as if a window were still
    // being dragged): a drag element that stays after the button is up is logged once.
    ULONGLONG drag_began_at_{},drag_up_since_{}; bool drag_stuck_logged_{};
    // Diagnostic (2026-11-17 and 11-19: a click on the current desktop in the bar
    // did nothing, for a whole Explorer run, while a click on another desktop worked; reproduced
    // here in three Explorer runs on 11-19 between 00:45 and 01:30, and not in five later runs of
    // the same code, CPU or GPU fully loaded in two). A click in the bar is logged with the item, what is under the pointer and
    // the root's children (a drag element left behind would be one), and how long new work at
    // low, normal and idle priority and a new timer take to run on this thread (Task View's own
    // hover delay and closing run there too); then whether Task View closed or was still open
    // 800 ms later. A dozen clicks per showing at most.
    struct ClickProbe { bool down{},inside{},pending{}; ULONGLONG at{}; int item{-1}; bool current{}; float x{},y{}; };
    ClickProbe click_{}; unsigned click_logs_{}; UI::Xaml::DispatcherTimer click_timer_{nullptr};
    // Task View's own view of the pointer (2026-11-19 05:48: in the failing state desktop 1's
    // item stayed "not over" and Normal under the pointer while desktop 2's kept PointerOver). The
    // root's PointerPressed/Released, handled ones included, observed only: where XAML put the
    // press, which element it went to, and the pointer's captures and type.
    UI::Xaml::Input::PointerEventHandler press_observer_{nullptr},release_observer_{nullptr},lost_observer_{nullptr},cancel_observer_{nullptr},move_observer_{nullptr};
    std::wstring xaml_press_,xaml_release_;
    // Since the showing began: capture losses, cancels, and any pointer that is not the mouse
    // (06:16, failing clicks: the press reached desktop 1's item and the release never came,
    // while hovers kept switching to desktop 2; this machine has a virtual touch digitizer).
    std::wstring pointer_events_; unsigned other_moves_{};
    void note_pointer(wchar_t const* what,UI::Xaml::Input::PointerRoutedEventArgs const& e) {
        if(pointer_events_.size()>900) return;
        wchar_t stamp[24]{}; swprintf_s(stamp,L" [+%llu ms] ",GetTickCount64()-started_);
        pointer_events_+=stamp+std::wstring(what)+L" "+describe_pointer(e)+L";";
    }
public:
    // The input state of a thread: menu or move-size loop, and which windows have capture,
    // activation and focus (06:16-06:17 notes).
    static std::wstring thread_input(DWORD thread) {
        GUITHREADINFO info{}; info.cbSize=sizeof(info);
        if(!thread || !GetGUIThreadInfo(thread,&info)) return L"(no info)";
        auto name=[](HWND w)->std::wstring { if(!w) return L"-"; wchar_t cls[64]{}; GetClassNameW(w,cls,64); return cls; };
        wchar_t row[120]{}; swprintf_s(row,L"flags=0x%lX ",info.flags);
        return std::wstring(row)+L"capture="+name(info.hwndCapture)+L" active="+name(info.hwndActive)+L" focus="+name(info.hwndFocus)+L" movesize="+name(info.hwndMoveSize)+L" menu="+name(info.hwndMenuOwner);
    }
private:
    std::wstring describe_pointer(UI::Xaml::Input::PointerRoutedEventArgs const& e) const {
        std::wstring out; try {
            const auto point=e.GetCurrentPoint(root_.XamlRoot().Content()); const auto p=point.Position();
            wchar_t head[160]{}; swprintf_s(head,L"at %.0f,%.0f id=%u type=%d contact=%d handled=%d source=",p.X,p.Y,point.PointerId(),int(e.Pointer().PointerDeviceType()),int(point.IsInContact()),int(e.Handled()));
            out=head; if(auto source=e.OriginalSource()) out+=short_name(source); else out+=L"none";
        } catch(...) { out+=L"?"; }
        return out;
    }
    void observe_pointer() {
        try {
            using Device=winrt::Windows::Devices::Input::PointerDeviceType;
            press_observer_=UI::Xaml::Input::PointerEventHandler([this](auto const&,UI::Xaml::Input::PointerRoutedEventArgs const& e){ xaml_press_=describe_pointer(e);
                try { if(e.Pointer().PointerDeviceType()!=Device::Mouse) note_pointer(L"non-mouse press",e); } catch(...) {} });
            release_observer_=UI::Xaml::Input::PointerEventHandler([this](auto const&,UI::Xaml::Input::PointerRoutedEventArgs const& e){ xaml_release_=describe_pointer(e); });
            lost_observer_=UI::Xaml::Input::PointerEventHandler([this](auto const&,UI::Xaml::Input::PointerRoutedEventArgs const& e){ note_pointer(L"capture lost",e); });
            cancel_observer_=UI::Xaml::Input::PointerEventHandler([this](auto const&,UI::Xaml::Input::PointerRoutedEventArgs const& e){ note_pointer(L"canceled",e); });
            move_observer_=UI::Xaml::Input::PointerEventHandler([this](auto const&,UI::Xaml::Input::PointerRoutedEventArgs const& e){
                try { if(e.Pointer().PointerDeviceType()!=Device::Mouse && other_moves_<6) { ++other_moves_; note_pointer(L"non-mouse move",e); } } catch(...) {} });
            root_.AddHandler(UI::Xaml::UIElement::PointerPressedEvent(),winrt::box_value(press_observer_),true);
            root_.AddHandler(UI::Xaml::UIElement::PointerReleasedEvent(),winrt::box_value(release_observer_),true);
            root_.AddHandler(UI::Xaml::UIElement::PointerCaptureLostEvent(),winrt::box_value(lost_observer_),true);
            root_.AddHandler(UI::Xaml::UIElement::PointerCanceledEvent(),winrt::box_value(cancel_observer_),true);
            root_.AddHandler(UI::Xaml::UIElement::PointerMovedEvent(),winrt::box_value(move_observer_),true);
        } catch(...) {}
    }
    void unobserve_pointer() noexcept {
        try { if(root_ && press_observer_) root_.RemoveHandler(UI::Xaml::UIElement::PointerPressedEvent(),winrt::box_value(press_observer_)); } catch(...) {}
        try { if(root_ && release_observer_) root_.RemoveHandler(UI::Xaml::UIElement::PointerReleasedEvent(),winrt::box_value(release_observer_)); } catch(...) {}
        try { if(root_ && lost_observer_) root_.RemoveHandler(UI::Xaml::UIElement::PointerCaptureLostEvent(),winrt::box_value(lost_observer_)); } catch(...) {}
        try { if(root_ && cancel_observer_) root_.RemoveHandler(UI::Xaml::UIElement::PointerCanceledEvent(),winrt::box_value(cancel_observer_)); } catch(...) {}
        try { if(root_ && move_observer_) root_.RemoveHandler(UI::Xaml::UIElement::PointerMovedEvent(),winrt::box_value(move_observer_)); } catch(...) {}
        press_observer_=nullptr; release_observer_=nullptr; lost_observer_=nullptr; cancel_observer_=nullptr; move_observer_=nullptr;
    }
    // Open popups of Task View's island (a light-dismiss or stale popup would take the input
    // above everything) and the hit chain over the whole tree at a point.
    std::wstring popups_and_hits(float x,float y) const {
        std::wstring out=L"popups:";
        try { for(auto const& popup:UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root_.XamlRoot())) {
            out+=L" "+short_name(popup); if(auto child=popup.Child()) out+=L"("+short_name(child)+L")"; if(popup.IsLightDismissEnabled()) out+=L"[light-dismiss]"; } } catch(...) { out+=L" ?"; }
        out+=L"; whole-tree hit:";
        try { unsigned n{}; for(auto const& e:UI::Xaml::Media::VisualTreeHelper::FindElementsInHostCoordinates(winrt::Windows::Foundation::Point{x,y},root_.XamlRoot().Content(),false)) {
            if(n++>=8) break; out+=L" "+short_name(e); } } catch(...) { out+=L" (refused)"; }
        return out;
    }
    static inline std::atomic<unsigned> click_seq{};
    static std::wstring short_name(winrt::Windows::Foundation::IInspectable const& object) {
        std::wstring name; if(auto fe=object.try_as<UI::Xaml::FrameworkElement>()) name=fe.Name();
        if(name.empty()) { std::wstring cls(winrt::get_class_name(object)); const auto dot=cls.find_last_of(L'.'); name=dot==std::wstring::npos ? cls : cls.substr(dot+1); }
        return name;
    }
    std::wstring root_children() const {
        std::wstring out; try { for(auto const& child:root_.Children()) { if(!out.empty()) out+=L", "; out+=short_name(child); } } catch(...) { out+=L"?"; }
        return out;
    }
    // Each bar item's controls from its highlight up to the list item, with the visual states
    // their templates are in (2026-11-19: in an Explorer run where Task View would not switch to
    // desktop 1 by hover or click, even with the glass session stopped, while desktop 2 and the
    // keyboard worked).
    std::wstring item_states() const {
        std::wstring out;
        try { for(size_t i=0;i<bar_items_.size();++i) {
            out+=L" ["+std::to_wstring(i)+L"]"; Element e=bar_items_[i];
            for(int level=0;level<8 && e;++level) {
                e=UI::Xaml::Media::VisualTreeHelper::GetParent(e).try_as<Element>(); auto control=e ? e.try_as<UI::Xaml::Controls::Control>() : nullptr;
                if(!control) continue;
                std::wstring cls(winrt::get_class_name(control)); const auto dot=cls.find_last_of(L'.'); out+=L" "+(dot==std::wstring::npos ? cls : cls.substr(dot+1));
                out+=control.IsEnabled() ? L"" : L"(disabled)";
                if(auto dc=control.DataContext()) { std::wstring d(winrt::get_class_name(dc)); const auto p=d.find_last_of(L'.'); out+=L"<"+(p==std::wstring::npos ? d : d.substr(p+1))+L">"; }
                if(UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(control)>0) if(auto root=UI::Xaml::Media::VisualTreeHelper::GetChild(control,0).try_as<UI::Xaml::FrameworkElement>()) {
                    std::wstring states; for(auto const& group:UI::Xaml::VisualStateManager::GetVisualStateGroups(root)) { auto state=group.CurrentState();
                        if(!states.empty()) states+=L","; states+=std::wstring(group.Name())+L"="+(state ? std::wstring(state.Name()) : L"-"); }
                    if(!states.empty()) out+=L"{"+states+L"}"; }
                if(cls.ends_with(L"ListViewItem")) break;
            } } } catch(...) { out+=L" ?"; }
        return out;
    }
    void click_outcome(wchar_t const* what) {
        wchar_t head[160]{}; swprintf_s(head,L"taskview click #%u (item %d, current=%d): %s %llu ms after; root: ",click_seq.load(),click_.item,int(click_.current),what,GetTickCount64()-click_.at);
        std::wstring input; if(std::wstring_view(what).starts_with(L"Task View still")) {
            DWORD pid{}; const HWND front=GetForegroundWindow(); const DWORD front_thread=front ? GetWindowThreadProcessId(front,&pid) : 0;
            input=L"; this thread: "+thread_input(GetCurrentThreadId())+L"; foreground thread: "+thread_input(front_thread)+L"; pointer events:"+(pointer_events_.empty() ? std::wstring(L" none") : pointer_events_); }
        lg_flyout::log(std::wstring(head)+root_children()+L"; items:"+item_states()+input+L"\n");
    }
    void probe_click(ULONGLONG now) {
        if(!bar_host_ || click_logs_>=12) return;
        if(click_.pending && now-click_.at>=800) { click_.pending=false; click_outcome(L"Task View still open"); }
        const bool pressed=(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)&0x8000)!=0;
        if(pressed==click_.down) return;
        click_.down=pressed;
        const auto content=root_.XamlRoot().Content(); const float scale=float(dpi_)/96;
        POINT cursor{}; GetCursorPos(&cursor); const float px=float(cursor.x-rect_.left)/scale,py=float(cursor.y-rect_.top)/scale;
        if(pressed) {
            const auto at=bar_host_.TransformToVisual(content).TransformPoint({0,0});
            click_.inside=px>=at.X && px<at.X+float(bar_host_.ActualWidth()) && py>=at.Y && py<at.Y+float(bar_host_.ActualHeight());
            click_.x=px; click_.y=py; return;
        }
        if(!click_.inside) { xaml_press_.clear(); xaml_release_.clear(); return; }
        click_.inside=false; ++click_logs_;
        click_.pending=true; click_.at=now; click_.item=-1; click_.current=false;
        for(int i=0;i<int(bar_items_.size());++i) { auto const& item=bar_items_[size_t(i)]; if(item.ActualWidth()<=0) continue;
            const auto ia=item.TransformToVisual(content).TransformPoint({0,0});
            if(click_.x>=ia.X && click_.x<ia.X+float(item.ActualWidth()) && click_.y>=ia.Y && click_.y<ia.Y+float(item.ActualHeight())) { click_.item=i; click_.current=lg_flyout::current_desktop(item); break; } }
        std::wstring hits; try { unsigned n{};
            for(auto const& e:UI::Xaml::Media::VisualTreeHelper::FindElementsInHostCoordinates(winrt::Windows::Foundation::Point{click_.x,click_.y},bar_host_.as<UI::Xaml::UIElement>(),false)) {
                if(n++>=6) break; if(!hits.empty()) hits+=L" < "; hits+=short_name(e); } } catch(...) { hits=L"(hit test refused)"; }
        std::wstring list=L"not found"; try { if(auto l=find(bar_host_,L"DesktopsList",10).try_as<UI::Xaml::Controls::ListViewBase>()) {
            wchar_t row[120]{}; swprintf_s(row,L"item_click=%d selection=%d enabled=%d hit_test=%d",int(l.IsItemClickEnabled()),int(l.SelectionMode()),int(l.IsEnabled()),int(l.IsHitTestVisible())); list=row; } } catch(...) {}
        const unsigned seq=++click_seq;
        { wchar_t head[200]{}; swprintf_s(head,L"taskview click #%u in the bar at %.0f,%.0f: item %d of %zu (current=%d), list %s; hit: ",seq,click_.x,click_.y,click_.item,bar_items_.size(),int(click_.current),list.c_str());
          lg_flyout::log(std::wstring(head)+hits+L"; root: "+root_children()+L"; items:"+item_states()+L"\n");
          lg_flyout::log(L"taskview click #"+std::to_wstring(seq)+L": XAML press "+(xaml_press_.empty() ? std::wstring(L"not seen") : xaml_press_)
              +L"; release "+(xaml_release_.empty() ? std::wstring(L"not seen") : xaml_release_)+L"; "+popups_and_hits(click_.x,click_.y)+L"\n"); }
        xaml_press_.clear(); xaml_release_.clear();
        const double t0=lg_flyout::qms();
        auto report=[seq,t0](wchar_t const* what){ wchar_t row[120]{}; swprintf_s(row,L"taskview click #%u: %s ran after %.1f ms\n",seq,what,lg_flyout::qms()-t0); lg_flyout::log(row); };
        auto dispatcher=root_.Dispatcher();
        try { dispatcher.RunAsync(UI::Core::CoreDispatcherPriority::Low,[report]{ report(L"low-priority work"); }); } catch(...) {}
        try { dispatcher.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[report]{ report(L"normal-priority work"); }); } catch(...) {}
        try { dispatcher.RunIdleAsync([report](UI::Core::IdleDispatchedHandlerArgs const&){ report(L"idle work"); }); } catch(...) {}
        try { if(click_timer_) click_timer_.Stop(); click_timer_=UI::Xaml::DispatcherTimer(); click_timer_.Interval(std::chrono::milliseconds(30));
              click_timer_.Tick([report](winrt::Windows::Foundation::IInspectable const& sender,winrt::Windows::Foundation::IInspectable const&){
                  report(L"a new 30 ms timer"); try { sender.as<UI::Xaml::DispatcherTimer>().Stop(); } catch(...) {} });
              click_timer_.Start(); } catch(...) {}
    }
    std::unique_ptr<lg_live::OpticalGlass> drag_glass_; winrt::com_ptr<IDXGISwapChain1> drag_chain_;
    lg_live::GlassRect drag_glass_rect_{}; bool drag_glass_live_{},drag_glass_shown_{};
    // The drag layer is a window-sized texture that travels with the window: each tick its
    // backdrop is cut from the still backdrop at the new place and drawn so it follows the drag smoothly
    // (2026-11-18). drag_w_/drag_h_ are its pixels; drag_pad is the room round the glass.
    winrt::com_ptr<ID3D11Texture2D> drag_backdrop_; winrt::com_ptr<ID3D11RenderTargetView> drag_backdrop_rtv_; UINT drag_w_{},drag_h_{};
    static constexpr float drag_pad=8;
    UI::Xaml::FrameworkElement drag_card_{nullptr}; // The card the window was dragged out of.
    Pool pool_{nullptr}; winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr}; unsigned frames_{};
    winrt::com_ptr<ID3D11Texture2D> backdrop_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_; UI::Composition::SpriteVisual sprite_{nullptr}; UI::Composition::CompositionSurfaceBrush brush_{nullptr};
    struct Hidden { Border border{nullptr}; UI::Composition::Visual visual{nullptr}; bool original{}; };
    std::vector<Hidden> hidden_; std::vector<Border> cards_; std::vector<lg_live::GlassRect> islands_,pending_;
    // The desktop bar has its own small glass with a pill layer (its items' highlights); a pill
    // layer over the whole window would cost a second set of full-screen maps.
    UI::Xaml::FrameworkElement bar_host_{nullptr}; UI::Composition::ContainerVisual container_{nullptr};
    std::unique_ptr<lg_live::OpticalGlass> bar_glass_; winrt::com_ptr<IDXGISwapChain1> bar_chain_; winrt::com_ptr<ID3D11Texture2D> bar_backdrop_;
    UI::Composition::SpriteVisual bar_sprite_{nullptr}; UI::Composition::CompositionSurfaceBrush bar_brush_{nullptr};
    lg_live::GlassRect bar_rect_{},bar_seen_{}; float bar_x_{},bar_y_{}; UINT bar_w_{},bar_h_{}; ULONGLONG bar_changed_at_{},bar_scan_{};
    std::vector<Border> bar_items_,bar_outlines_;std::vector<lg_live::GlassRect> bar_pills_; std::array<float,lg_live::max_glass_surfaces> bar_hover_{},bar_presence_{};
    float bar_pointer_x_{-1e6F},bar_pointer_y_{-1e6F}; bool bar_dirty_{},bar_shown_{}; unsigned bar_presents_{};
    struct Shadowed { Element element{nullptr}; UI::Xaml::Media::Shadow shadow{nullptr}; }; std::vector<Shadowed> shadows_;
    RECT rect_{}; UINT dpi_{},width_{},height_{},item_w_{},item_h_{}; unsigned children_{}; float vw_{},vh_{}; // Pixels; vw_/vh_ in DIPs.
    ULONGLONG started_{},next_scan_{},next_work_{},changed_at_{}; uint64_t applied_style_{}; bool closed_{},dirty_{true},shown_{};
    float origin_x_{},origin_y_{},view_w_{1},view_h_{1};
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    // The bar's islands merge into one shape where they come close; cards here must stay apart.
    static lg_style::GlassStyle panel_style() { auto s=lg_flyout::style(); s.island_merge=0; if(classic()) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    static UI::Xaml::FrameworkElement find(Element const& from,std::wstring_view name,int depth) {
        if(!from || depth<0) return nullptr;
        if(auto fe=from.try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==name) return fe;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) if(auto found=find(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),name,depth-1)) return found;
        return nullptr;
    }
    // A window's card: ListViewItem > Grid #Root > Border #BackgroundBorder (the first child).
    // The title strip seen above each thumbnail is this card showing; its own border is clear.
    static void collect_cards(Element const& from,int depth,std::vector<Border>& out) {
        if(!from || depth<0 || out.size()>=64) return;
        if(auto border=from.try_as<Border>(); border && border.Name()==L"BackgroundBorder") {
            auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(border).try_as<UI::Xaml::FrameworkElement>();
            if(parent && parent.Name()==L"Root") out.push_back(border);
            return;
        }
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) collect_cards(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),depth-1,out);
    }
    void hide(Border const& border) {
        for(auto const& h:hidden_) if(h.border==border) return;
        auto visual=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(border);
        hidden_.push_back({border,visual,visual.IsVisible()}); visual.IsVisible(false);
    }
    // The acrylic layer over the wallpaper blurs Task View's background. Since 2026-11-15, the
    // layer stays hidden while the glass is up, leaving a sharp background.
    // What the glass refracts is a style setting (backdrop_blur): the wallpaper as captured, or
    // with an approximation of the acrylic layer's blur and tint. Read when the backdrop is
    // built, so a change applies from the next showing.
    // Bilinear resample of a BGRA image to w x h (exact when the sizes are equal).
    static std::vector<uint8_t> resampled(uint8_t const* source,UINT pitch,UINT sw,UINT sh,UINT w,UINT h) {
        std::vector<uint8_t> out(size_t(w)*h*4);
        if(sw==w && sh==h) { for(UINT y=0;y<h;++y) std::memcpy(&out[size_t(y)*w*4],source+size_t(y)*pitch,size_t(w)*4); }
        else for(UINT y=0;y<h;++y) {
            const float fy=std::clamp((float(y)+0.5F)*float(sh)/float(h)-0.5F,0.0F,float(sh-1)); const UINT y0=UINT(fy),y1=std::min(y0+1,sh-1); const float ty=fy-float(y0);
            auto r0=source+size_t(y0)*pitch,r1=source+size_t(y1)*pitch; auto o=&out[size_t(y)*w*4];
            for(UINT x=0;x<w;++x) {
                const float fx=std::clamp((float(x)+0.5F)*float(sw)/float(w)-0.5F,0.0F,float(sw-1)); const UINT x0=UINT(fx),x1=std::min(x0+1,sw-1); const float tx=fx-float(x0);
                for(int c=0;c<3;++c) { const float top=r0[x0*4+c]+(float(r0[x1*4+c])-r0[x0*4+c])*tx,bottom=r1[x0*4+c]+(float(r1[x1*4+c])-r1[x0*4+c])*tx; o[x*4+c]=uint8_t(std::clamp(top+(bottom-top)*ty+0.5F,0.0F,255.0F)); }
            }
        }
        for(size_t i=3;i<out.size();i+=4) out[i]=255;
        return out;
    }
    // In place: a wide blur (8x box downsample, three box passes, bilinear upsample) and a tint.
    static void blur(std::vector<uint8_t>& image,UINT w,UINT h,float const tint[4]) {
        constexpr UINT f=8; const UINT sw=(w+f-1)/f,sh=(h+f-1)/f; std::vector<float> a(size_t(sw)*sh*3),b(a.size());
        for(UINT sy=0;sy<sh;++sy) for(UINT sx=0;sx<sw;++sx) {
            float sum[3]{}; unsigned n{};
            for(UINT y=sy*f;y<std::min(h,(sy+1)*f);++y) { auto row=&image[size_t(y)*w*4]; for(UINT x=sx*f;x<std::min(w,(sx+1)*f);++x) { sum[0]+=row[x*4]; sum[1]+=row[x*4+1]; sum[2]+=row[x*4+2]; ++n; } }
            for(int c=0;c<3;++c) a[(size_t(sy)*sw+sx)*3+c]=n ? sum[c]/n : 0;
        }
        auto pass=[&](std::vector<float> const& in,std::vector<float>& out,bool horizontal) {
            constexpr int r=2;
            for(int y=0;y<int(sh);++y) for(int x=0;x<int(sw);++x) { float sum[3]{};
                for(int k=-r;k<=r;++k) { const int xx=horizontal ? std::clamp(x+k,0,int(sw)-1) : x,yy=horizontal ? y : std::clamp(y+k,0,int(sh)-1);
                    auto p=&in[(size_t(yy)*sw+xx)*3]; sum[0]+=p[0]; sum[1]+=p[1]; sum[2]+=p[2]; }
                for(int c=0;c<3;++c) out[(size_t(y)*sw+x)*3+c]=sum[c]/(2*r+1); }
        };
        for(int i=0;i<3;++i) { pass(a,b,true); pass(b,a,false); }
        for(size_t i=0;i<a.size();i+=3) for(int c=0;c<3;++c) a[i+c]+=(tint[c]-a[i+c])*tint[3];
        for(UINT y=0;y<h;++y) {
            const float fy=std::clamp((float(y)+0.5F)/f-0.5F,0.0F,float(sh-1)); const UINT y0=UINT(fy),y1=std::min(y0+1,sh-1); const float ty=fy-float(y0);
            for(UINT x=0;x<w;++x) {
                const float fx=std::clamp((float(x)+0.5F)/f-0.5F,0.0F,float(sw-1)); const UINT x0=UINT(fx),x1=std::min(x0+1,sw-1); const float tx=fx-float(x0);
                auto p00=&a[(size_t(y0)*sw+x0)*3],p10=&a[(size_t(y0)*sw+x1)*3],p01=&a[(size_t(y1)*sw+x0)*3],p11=&a[(size_t(y1)*sw+x1)*3]; auto o=&image[(size_t(y)*w+x)*4];
                for(int c=0;c<3;++c) { const float top=p00[c]+(p10[c]-p00[c])*tx,bottom=p01[c]+(p11[c]-p01[c])*tx; o[c]=uint8_t(std::clamp(top+(bottom-top)*ty+0.5F,0.0F,255.0F)); }
            }
        }
    }
    void build_backdrop(ID3D11Texture2D* frame) {
        D3D11_TEXTURE2D_DESC desc{}; frame->GetDesc(&desc); lg_live::demand(desc.Width>=item_w_ && desc.Height>=item_h_ && desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM,L"taskview capture size");
        D3D11_TEXTURE2D_DESC staging_desc=desc; staging_desc.BindFlags=0; staging_desc.Usage=D3D11_USAGE_STAGING; staging_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; staging_desc.MiscFlags=0;
        winrt::com_ptr<ID3D11Texture2D> staging; winrt::check_hresult(device_.device()->CreateTexture2D(&staging_desc,nullptr,staging.put()));
        device_.context()->CopyResource(staging.get(),frame);
        D3D11_MAPPED_SUBRESOURCE map{}; winrt::check_hresult(device_.context()->Map(staging.get(),0,D3D11_MAP_READ,0,&map));
        try { build_backdrop_from(static_cast<uint8_t const*>(map.pData),map.RowPitch,item_w_,item_h_,L"capture"); }
        catch(...) { device_.context()->Unmap(staging.get(),0); throw; }
        device_.context()->Unmap(staging.get(),0);
    }
    // The backdrop from a picture of the wallpaper (src_w x src_h, BGRA): resampled to the window, blurred and tinted as
    // Task View's acrylic layer is.
    void build_backdrop_from(uint8_t const* source,UINT pitch,UINT src_w,UINT src_h,wchar_t const* from) {
        float tint[4]{};
        const bool blurred=lg_flyout::style().backdrop_blur!=0;
        if(blurred && dimming_) if(auto brush=dimming_.Background()) {
            const float opacity=float(brush.Opacity()*dimming_.Opacity());
            if(auto acrylic=brush.try_as<UI::Xaml::Media::AcrylicBrush>()) { const auto c=acrylic.TintColor(); tint[0]=c.B; tint[1]=c.G; tint[2]=c.R; tint[3]=std::clamp(float(acrylic.TintOpacity())*c.A/255.0F*opacity,0.0F,1.0F); }
            else if(auto solid=brush.try_as<UI::Xaml::Media::SolidColorBrush>()) { const auto c=solid.Color(); tint[0]=c.B; tint[1]=c.G; tint[2]=c.R; tint[3]=std::clamp(c.A/255.0F*opacity,0.0F,1.0F); }
        }
        std::vector<uint8_t> pixels=resampled(source,pitch,src_w,src_h,width_,height_); if(blurred) blur(pixels,width_,height_,tint);
        D3D11_TEXTURE2D_DESC out{}; out.Width=width_; out.Height=height_; out.MipLevels=1; out.ArraySize=1; out.Format=DXGI_FORMAT_B8G8R8A8_UNORM; out.SampleDesc.Count=1; out.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels.data(),width_*4,0};
        winrt::check_hresult(device_.device()->CreateTexture2D(&out,&data,backdrop_.put()));
        wchar_t row[200]{}; swprintf_s(row,L"taskview backdrop %ux%u from %ux%u (%ls) blur=%d after %llu ms\n",width_,height_,src_w,src_h,from,int(blurred),GetTickCount64()-started_); lg_flyout::log(row);
    }
    // 24H2 (2026-12-03): the wallpaper element's visual is shared from another process there, and its capture does not
    // give the second frame the backdrop is taken from. When it has not come in visual_wait_ms the backdrop is made from
    // the wallpaper itself (lg_wallpaper), and every later opening in this process goes that way at once.
    static constexpr ULONGLONG visual_wait_ms=300;
    inline static bool visual_silent_=false;
    bool backdrop_from_wallpaper() {
        std::wstring why; const auto image=lg_wallpaper::monitor_wallpaper(MonitorFromWindow(host_,MONITOR_DEFAULTTONEAREST),why);
        if(image.pixels.empty()) { static unsigned told=0; if(told++<5) lg_flyout::log(L"taskview wallpaper unavailable: "+why+L"\n"); return false; }
        static unsigned described=0;
        if(described++<3) { wchar_t row[120]{}; swprintf_s(row,L"taskview backdrop from the wallpaper (%ls, %ux%u): ",lg_wallpaper::position_name(image.position),image.width,image.height); lg_flyout::log(row+image.source+L"\n"); }
        build_backdrop_from(image.pixels.data(),image.width*4,image.width,image.height,L"the wallpaper");
        return true;
    }
    void end_capture() noexcept { lg_capture::close_quietly(session_); lg_capture::close_quietly(pool_); }   // with the time limit; kept if the service does not answer
    // Islands in texture DIPs: the bar first, then the cards that are at least partly on screen.
    std::vector<lg_live::GlassRect> measure() {
        std::vector<lg_live::GlassRect> out; const auto content=root_.XamlRoot().Content();
        auto add=[&](Border const& border,float radius) {
            if(!border || border.ActualWidth()<8 || border.ActualHeight()<8 || out.size()>=lg_live::max_islands) return;
            const auto at=border.TransformToVisual(content).TransformPoint({0,0}); const float w=float(border.ActualWidth()),h=float(border.ActualHeight());
            if(at.X+w<=0 || at.Y+h<=0 || at.X>=vw_ || at.Y>=vh_) return;
            out.push_back({at.X,at.Y,w,h,std::min(radius,std::min(w,h)/2)});
        };
        for(auto const& card:cards_) {
            if(drag_card_ && card==drag_card_) continue;
            if(shown_ && !shown_card(card)) continue; // After the opening, which fades the cards in itself.
            if(out.size()>=lg_live::max_islands) break;
            bool live{};
            if(auto r=card_shape(card,content,live)) { if(!(r->left+r->width<=0 || r->top+r->height<=0 || r->left>=vw_ || r->top>=vh_)) out.push_back(*r); continue; }
            if(!live) add(card,card_radius(card));
        }
        // The card the window is dragged out of keeps no glass while the drag lasts (by element
        // from its next measure on, see the loop above; by shape here, for the first one).
        if(drag_ && drag_known_) std::erase_if(out,[&](lg_live::GlassRect const& r){ return std::abs(r.left-drag_rect_.left)<4 && std::abs(r.top-drag_rect_.top)<4
            && std::abs(r.width-drag_rect_.width)<4 && std::abs(r.height-drag_rect_.height)<4; });
        // Wider glass margin around each preview, tested on 2026-11-14.
        for(auto& r:out) { r.left-=card_margin; r.top-=card_margin; r.width+=2*card_margin; r.height+=2*card_margin; }
        return out;
    }
    static constexpr float card_margin=6;
    // A card's glass shape without the margin: where its thumbnail is now (Task View moves it by
    // a transform that this sees) and the title strip above it at the same scale. Empty when the
    // style does not follow or the thumbnail cannot be read (the caller then uses the card's box).
    std::optional<lg_live::GlassRect> card_shape(Border const& card,UI::Xaml::UIElement const& content,bool& live) const {
        live=false;
        if(lg_flyout::style().follow==0) return std::nullopt;
        try {
            auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(card).try_as<Element>(); auto thumb=find(parent,L"ThumbnailHost",8);
            if(!thumb || thumb.ActualWidth()<8 || thumb.ActualHeight()<8 || card.ActualWidth()<8) return std::nullopt;
            const float w=float(thumb.ActualWidth()),h=float(thumb.ActualHeight()),title=std::max(0.0F,float(card.ActualHeight())-h);
            const auto map=thumb.TransformToVisual(content); const auto p0=map.TransformPoint({0,0}),p1=map.TransformPoint({w,h});
            const float sx=(p1.X-p0.X)/w,sy=(p1.Y-p0.Y)/h;
            if(sx<=0.02F || sy<=0.02F) return std::nullopt;
            live=true;
            const float x=p0.X,y=p0.Y-title*sy,rw=w*sx,rh=(h+title)*sy;
            return lg_live::GlassRect{x,y,rw,rh,std::min(card_radius(card),std::min(rw,rh)/2)};
        } catch(...) { return std::nullopt; }
    }
    // A card that Task View has let go of (unloaded, collapsed, or faded out by an ancestor up to
    // the list) keeps no glass: after a window was dragged to another desktop its card stayed
    // measured otherwise (2026-11-18). The card's own visual is not read: the
    // runtime hides it itself.
    bool shown_card(UI::Xaml::FrameworkElement const& card) const {
        try {
            if(!card.IsLoaded() || card.Visibility()!=UI::Xaml::Visibility::Visible || card.Opacity()<0.05) return false;
            auto e=UI::Xaml::Media::VisualTreeHelper::GetParent(card).try_as<UI::Xaml::FrameworkElement>();
            for(int level=0;e && level<12;++level) {
                if(e.Visibility()!=UI::Xaml::Visibility::Visible || e.Opacity()<0.05) return false;
                try { auto v=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(e); if(!v.IsVisible() || v.Opacity()<0.05F) return false; } catch(...) {}
                if(e==list_) break;
                e=UI::Xaml::Media::VisualTreeHelper::GetParent(e).try_as<UI::Xaml::FrameworkElement>();
            }
            return true;
        } catch(...) { return false; }
    }
    // Root children that were there at the start. Anything added later (a window being dragged,
    // 2026-11-18) gets glass under it while it is on screen.
    std::vector<UI::Xaml::UIElement> start_children_; std::vector<UI::Xaml::UIElement> logged_extra_;
    UI::Xaml::FrameworkElement drag_{nullptr}; POINT drag_cursor_{}; lg_live::GlassRect drag_rect_{}; bool drag_known_{};
    UI::Composition::Visual drag_picture_{nullptr}; UI::Composition::CompositionClip drag_original_{nullptr}; bool drag_logged_{};
    // The dragged picture's corner (DIP, before the drag's own scaling): the one it has in its
    // card, on all four corners, with the glass concentric round it. The dragged window's corner
    // had differed from the one in the grid (2026-11-18). Classic: the native
    // picture corner; round: the corner update_clips gave the card's picture.
    float drag_corner_{8},round_corner_{};
    float picture_corner(UI::Composition::Visual const& picture,UI::Composition::CompositionClip const& native) const {
        if(!classic()) {
            for(auto const& c:clipped_) if(c.card==drag_card_ && c.shown>0) return c.shown;
            if(round_corner_>0) return round_corner_;
            return cards_.empty() ? 8.0F : card_radius(cards_.front())-card_margin;
        }
        try { if(auto clip=native.try_as<UI::Composition::RectangleClip>()) { const float r=clip.BottomLeftRadius().x*picture.Scale().x; if(r>=1) return r; } } catch(...) {}
        return cards_.empty() ? 8.0F : std::max(1.0F,float(cards_.front().CornerRadius().TopLeft));
    }
    // Measured 2026-11-18: the DragVisual's layout position is the picture's top-left (it moves,
    // the composition values do not), the picture is its visual's size times its 0.8 scale, and
    // over the desktops list the shell shrinks it about its top-left to about 34 %, keeping the
    // grabbed point under the pointer. That shrink is not readable; it is taken from where the
    // pointer sits in the picture while the pointer is still (read_scale_), is its usual value
    // otherwise (bar_scale_ over the list, 1 elsewhere), and the glass's size springs toward it.
    float grab_x_{},grab_y_{},drag_scale_{1},drag_scale_v_{},bar_scale_{0.34F},last_px_{},last_py_{},drag_full_w_{},drag_full_h_{},read_scale_{1}; ULONGLONG drag_tick_{},still_since_{}; bool read_valid_{};
    // The card's title strip goes with the drag and comes back with the drop (2026-11-18).
    // The glass morphs from the card's shape to the picture's over morph_ms as the
    // drag begins (lift), and back to the card's live shape on a drop into its place (land),
    // after which the card's own glass takes over once it has been drawn (handover_).
    enum class Morph { none, lift, land } morph_{Morph::none}; lg_live::GlassRect morph_from_{}; ULONGLONG morph_at_{};
    Border landing_{nullptr}; bool handover_{};
    static constexpr float morph_ms=160;
    static lg_live::GlassRect mix(lg_live::GlassRect const& a,lg_live::GlassRect const& b,float t) {
        return {a.left+(b.left-a.left)*t,a.top+(b.top-a.top)*t,a.width+(b.width-a.width)*t,a.height+(b.height-a.height)*t,a.radius+(b.radius-a.radius)*t};
    }
    static float ease(float t) { t=std::clamp(t,0.0F,1.0F); return 1-(1-t)*(1-t)*(1-t); }
    static lg_live::GlassRect widen(lg_live::GlassRect r) { r.left-=card_margin; r.top-=card_margin; r.width+=2*card_margin; r.height+=2*card_margin; r.radius+=card_margin; return r; }
    static void dump_visuals(UI::Composition::Visual const& v,int depth,unsigned& lines) {
        if(!v || depth>7 || lines>=50) return;
        wchar_t row[240]{};
        swprintf_s(row,L"  %*s%s size=%.0fx%.0f offset=%.0f,%.0f scale=%.2f opacity=%.2f clip=%d\n",depth*2,L"",winrt::get_class_name(v).c_str(),
            v.Size().x,v.Size().y,v.Offset().x,v.Offset().y,v.Scale().x,v.Opacity(),int(bool(v.Clip())));
        lg_flyout::log(row); ++lines;
        if(auto c=v.try_as<UI::Composition::ContainerVisual>()) for(auto const& child:c.Children()) dump_visuals(child,depth+1,lines);
    }
    // The largest visual of window size in the drag's composition tree.
    void find_picture(UI::Composition::Visual const& v,int depth,UI::Composition::Visual& best,float& area) {
        if(!v || depth>7) return;
        const auto size=v.Size();
        if(size.x>=64 && size.y>=64 && size.x<vw_*0.8F && size.y<vh_*0.8F && size.x*size.y>area) { area=size.x*size.y; best=v; }
        if(auto c=v.try_as<UI::Composition::ContainerVisual>()) for(auto const& child:c.Children()) find_picture(child,depth+1,best,area);
    }
    void end_drag() noexcept {
        try { drag_unloaded_.revoke(); } catch(...) {}
        try { if(drag_picture_) drag_picture_.Clip(drag_original_); } catch(...) {}
        drag_=nullptr; drag_picture_=nullptr; drag_original_=nullptr; drag_known_=false; drag_tick_=0; drag_card_=nullptr;
        morph_=Morph::none; landing_=nullptr; handover_=false;
    }
    // The drop: when the card is still shown (the window stayed on this desktop), the glass lands
    // on it from under the cards; otherwise it fades out where it is, on the top layer.
    void drop_drag() noexcept {
        auto card=drag_card_; const bool shown=drag_glass_shown_;
        { bool lands{}; try { lands=card && shown && shown_card(card); } catch(...) {}
          wchar_t row[120]{}; swprintf_s(row,L"taskview drag ended after %llu ms (%s)\n",GetTickCount64()-drag_began_at_,lands ? L"lands" : L"fades"); lg_flyout::log(row); }
        const auto from=drag_glass_rect_;
        end_drag();
        try { if(card && shown && shown_card(card)) { morph_=Morph::land; morph_from_=from; morph_at_=GetTickCount64(); landing_=card.try_as<Border>(); drag_card_=card; drag_layer(true); } } catch(...) {}
    }
    // Every tick (4 ms while Task View is open), not at the layout's 15 ms pace.
    void track_drag() {
        const auto content=root_.XamlRoot().Content();
        UI::Xaml::FrameworkElement drag{nullptr};
        for(auto const& child:root_.Children()) {
            if(child==plane_ || child==top_plane_ || child==low_plane_ || std::find(start_children_.begin(),start_children_.end(),child)!=start_children_.end()) continue;
            if(auto fe=child.try_as<UI::Xaml::FrameworkElement>(); fe && std::wstring_view(winrt::get_class_name(fe)).ends_with(L"DragVisual")) { drag=fe; break; }
        }
        if(!drag) {
            if(drag_) drop_drag();
            if(morph_==Morph::land) {
                // Land on the card's live shape; the card's own glass comes back once this ends.
                bool live{}; auto target=landing_ ? card_shape(landing_,content,live) : std::nullopt;
                if(!target) { end_drag(); return; }
                const float t=float(GetTickCount64()-morph_at_)/morph_ms;
                drag_glass_rect_=mix(morph_from_,widen(*target),ease(t)); drag_glass_live_=true;
                if(t>=1) { morph_=Morph::none; drag_card_=nullptr; handover_=true; } // The main glass draws the card next.
            } else if(handover_) { bool live{}; if(auto target=landing_ ? card_shape(landing_,content,live) : std::nullopt) { drag_glass_rect_=widen(*target); drag_glass_live_=true; } else handover_=false; }
            return;
        }
        const float scale=float(dpi_)/96;
        POINT cursor{}; GetCursorPos(&cursor);
        if(drag!=drag_) {
            end_drag(); drag_=drag; drag_cursor_=cursor; still_since_=GetTickCount64(); drag_layer(false);
            drag_began_at_=GetTickCount64(); drag_up_since_=0; drag_stuck_logged_=false;
            try { drag_unloaded_=drag.Unloaded(winrt::auto_revoke,[this](auto const&,auto const&){ drag_layer(true); }); } catch(...) {}
            // The card under the pointer, from the glass shapes in use (they carry the margin).
            const float px=float(cursor.x-rect_.left)/scale,py=float(cursor.y-rect_.top)/scale;
            for(auto const& r:islands_) if(px>=r.left && px<r.left+r.width && py>=r.top && py<r.top+r.height) {
                drag_rect_={r.left+card_margin,r.top+card_margin,r.width-2*card_margin,r.height-2*card_margin,r.radius}; drag_known_=true;
                morph_=Morph::lift; morph_from_=r; morph_at_=GetTickCount64(); break; }
            for(auto const& card:cards_) try {
                const auto a=card.TransformToVisual(content).TransformPoint({0,0});
                if(px>=a.X && px<a.X+float(card.ActualWidth()) && py>=a.Y-40 && py<a.Y+float(card.ActualHeight())) { drag_card_=card; break; }
            } catch(...) {}
            try {
                auto root=UI::Xaml::Hosting::ElementCompositionPreview::GetElementChildVisual(drag);
                if(!drag_logged_) { drag_logged_=true; unsigned lines{}; lg_flyout::log(L"taskview drag composition tree:\n"); dump_visuals(root,1,lines); }
                UI::Composition::Visual best{nullptr}; float area{}; find_picture(root,0,best,area);
                if(best) {
                    drag_picture_=best; drag_original_=best.Clip(); drag_corner_=picture_corner(best,drag_original_);
                    auto compositor=best.Compositor(); auto geometry=compositor.CreateRoundedRectangleGeometry();
                    const float radius=drag_corner_;
                    // The picture's own units: its visual is drawn at its Scale (0.8), so a DIP is 1/scale units.
                    const float unit=best.Scale().x>0.05F ? 1.0F/best.Scale().x : 1.0F;
                    geometry.Size(best.Size()); geometry.CornerRadius({radius*unit,radius*unit});
                    best.Clip(compositor.CreateGeometricClip(geometry));
                }
                wchar_t row[220]{}; swprintf_s(row,L"taskview drag began card_known=%d picture=%.0fx%.0f clip=%s corner=%.1f (%s)\n",int(drag_known_),best ? best.Size().x : 0.0F,best ? best.Size().y : 0.0F,drag_original_ ? winrt::get_class_name(drag_original_).c_str() : L"none",drag_corner_,classic() ? L"classic" : L"round"); lg_flyout::log(row);
            } catch(...) {}
        }
        {
            const ULONGLONG now=GetTickCount64();
            if((GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)&0x8000)!=0) drag_up_since_=0;
            else if(!drag_up_since_) drag_up_since_=now;
            else if(now-drag_up_since_>=500 && !drag_stuck_logged_) { drag_stuck_logged_=true;
                wchar_t row[160]{}; swprintf_s(row,L"taskview drag element still there %llu ms after the button went up (drag %llu ms old)\n",now-drag_up_since_,now-drag_began_at_); lg_flyout::log(row); }
        }
        if(!drag_picture_) return;
        const auto at=drag.TransformToVisual(content).TransformPoint({0,0});
        const float px=float(cursor.x-rect_.left)/scale,py=float(cursor.y-rect_.top)/scale;
        const ULONGLONG now=GetTickCount64();
        if(!drag_tick_) { grab_x_=px-at.X; grab_y_=py-at.Y; drag_scale_=1; drag_scale_v_=0; read_valid_=false; last_px_=px; last_py_=py; drag_tick_=now; }
        bool over_bar{};
        if(bar_ && bar_.ActualWidth()>0) { const auto b=bar_.TransformToVisual(content).TransformPoint({0,0});
            over_bar=px>=b.X && px<b.X+float(bar_.ActualWidth()) && py>=b.Y && py<b.Y+float(bar_.ActualHeight()); }
        // The pointer counts as still only after 90 ms without a move: these ticks (4 ms) come
        // faster than the mouse reports, and a reading taken between two reports of a moving
        // pointer is off by the drag's lag (the edge shook over the desktops list on 2026-11-18).
        // Readings are smoothed over about 80 ms and only set where the size goes:
        // the size always follows on a spring, so the edge settles a moment after the pointer
        // stops, giving the edge a short settling delay and avoiding a visible step (2026-11-18).
        if(std::abs(px-last_px_)>=1.0F || std::abs(py-last_py_)>=1.0F) still_since_=now;
        last_px_=px; last_py_=py;
        const bool still=now-still_since_>=90;
        const float dt=std::clamp(float(now-drag_tick_)/1000.0F,0.0F,0.05F); drag_tick_=now;
        const float k=1-std::exp(-dt/0.08F);
        if(!still) read_valid_=false;
        else if(grab_x_>12 && grab_y_>12) {
            const float sx=(px-at.X)/grab_x_,sy=(py-at.Y)/grab_y_;
            if(sx>0.1F && sy>0.1F && std::abs(sx-sy)<0.08F) {
                const float m=std::clamp((sx+sy)/2,0.15F,1.1F);
                read_scale_=read_valid_ ? read_scale_+(m-read_scale_)*k : m; read_valid_=true;
                if(over_bar && m<0.8F) bar_scale_+=(m-bar_scale_)*k;
            }
        }
        { constexpr float omega=16; const float goal=read_valid_ ? read_scale_ : over_bar ? bar_scale_ : 1.0F;
            drag_scale_v_+=(omega*omega*(goal-drag_scale_)-2*omega*drag_scale_v_)*dt; drag_scale_+=drag_scale_v_*dt; drag_scale_=std::clamp(drag_scale_,0.15F,1.1F); }
        const auto size=drag_picture_.Size(); const auto pic_scale=drag_picture_.Scale();
        drag_full_w_=size.x*pic_scale.x*1.1F+2*card_margin; drag_full_h_=size.y*pic_scale.y*1.1F+2*card_margin;
        const float w=size.x*pic_scale.x*drag_scale_,h=size.y*pic_scale.y*drag_scale_;
        if(w<8 || h<8 || at.X+w<=0 || at.Y+h<=0 || at.X>=vw_ || at.Y>=vh_) return;
        const float radius=drag_corner_*drag_scale_;
        // On the top layer, with the cards' margin; while the drag begins, from the card's shape.
        lg_live::GlassRect target{at.X-card_margin,at.Y-card_margin,w+2*card_margin,h+2*card_margin,std::min(radius+card_margin,std::min(w,h)/2+card_margin)};
        if(morph_==Morph::lift) { const float t=float(now-morph_at_)/morph_ms; target=mix(morph_from_,target,ease(t)); if(t>=1) morph_=Morph::none; }
        drag_glass_rect_=target; drag_glass_live_=true;
    }
    // The top layer's glass: a window-sized texture made at the first drag (again if a larger
    // window is dragged), moved and redrawn every tick; it fades out over 150 ms on the drop.
    void update_drag() {
        using namespace winrt;
        if(!drag_glass_live_) {
            if(drag_glass_shown_ && drag_sprite_) {
                drag_glass_shown_=false;
                try { auto fade=drag_sprite_.Compositor().CreateScalarKeyFrameAnimation(); fade.InsertKeyFrame(0,1); fade.InsertKeyFrame(1,0);
                      fade.Duration(std::chrono::milliseconds(150)); drag_sprite_.StartAnimation(L"Opacity",fade); } catch(...) { drag_sprite_.Opacity(0); }
            }
            return;
        }
        drag_glass_live_=false;
        const float scale=float(dpi_)/96; const auto r=drag_glass_rect_;
        // Room for the full-size picture (the drag shrinks it, never grows it past 1.1).
        const UINT need_w=UINT(std::ceil((std::max(r.width,drag_full_w_)+2*drag_pad)*scale)),need_h=UINT(std::ceil((std::max(r.height,drag_full_h_)+2*drag_pad)*scale));
        if(!drag_glass_ || need_w>drag_w_ || need_h>drag_h_) {
            drag_glass_.reset(); drag_chain_=nullptr; drag_backdrop_=nullptr; drag_backdrop_rtv_=nullptr;
            drag_w_=std::clamp(need_w,16U,width_); drag_h_=std::clamp(need_h,16U,height_);
            D3D11_TEXTURE2D_DESC tex{}; tex.Width=drag_w_; tex.Height=drag_h_; tex.MipLevels=1; tex.ArraySize=1; tex.Format=DXGI_FORMAT_B8G8R8A8_UNORM; tex.SampleDesc.Count=1;
            tex.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
            check_hresult(device_.device()->CreateTexture2D(&tex,nullptr,drag_backdrop_.put()));
            check_hresult(device_.device()->CreateRenderTargetView(drag_backdrop_.get(),nullptr,drag_backdrop_rtv_.put()));
            com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
            com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
            com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
            DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=drag_w_; desc.Height=drag_h_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
            check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,drag_chain_.put()));
            com_ptr<ID3D11Texture2D> buffer; check_hresult(drag_chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
            com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
            const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero); check_hresult(drag_chain_->Present(0,0));
            auto compositor=container_.Compositor(); UI::Composition::ICompositionSurface surface{nullptr};
            check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(drag_chain_.get(),
                reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
            if(drag_brush_) { try { drag_brush_.Surface(nullptr); drag_brush_.Close(); } catch(...) {} }
            drag_brush_=compositor.CreateSurfaceBrush(surface); drag_brush_.Stretch(UI::Composition::CompositionStretch::None);
            drag_brush_.HorizontalAlignmentRatio(0); drag_brush_.VerticalAlignmentRatio(0);
            if(!drag_sprite_) { drag_sprite_=compositor.CreateSpriteVisual(); drag_sprite_.Opacity(0); UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(drag_low_ ? low_plane_ : top_plane_,drag_sprite_); }
            drag_sprite_.Size({float(drag_w_),float(drag_h_)}); drag_sprite_.Scale({1/scale,1/scale,1}); drag_sprite_.Brush(drag_brush_);
            lg_live::OpticalGeometry optical{drag_pad*scale,drag_pad*scale,r.width*scale,r.height*scale,scale,origin_x_,origin_y_,view_w_,view_h_};
            drag_glass_=std::make_unique<lg_live::OpticalGlass>(device_,drag_w_,drag_h_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,false);
        }
        // The texture's place in whole pixels; the glass shape keeps its sub-pixel position in it.
        const int ox=int(std::floor((r.left-drag_pad)*scale)),oy=int(std::floor((r.top-drag_pad)*scale));
        const float oxd=float(ox)/scale,oyd=float(oy)/scale;
        const int x0=std::max(ox,0),y0=std::max(oy,0),x1=std::min(ox+int(drag_w_),int(width_)),y1=std::min(oy+int(drag_h_),int(height_));
        if(x1<=x0 || y1<=y0) return;
        if(x0!=ox || y0!=oy || x1-ox<int(drag_w_) || y1-oy<int(drag_h_)) { const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(drag_backdrop_rtv_.get(),zero); }
        const D3D11_BOX box{UINT(x0),UINT(y0),0,UINT(x1),UINT(y1),1};
        device_.context()->CopySubresourceRegion(drag_backdrop_.get(),0,UINT(x0-ox),UINT(y0-oy),0,backdrop_.get(),0,&box);
        drag_glass_->set_surfaces({{r.left-oxd,r.top-oyd,r.width,r.height,r.radius}},{});
        drag_glass_->set_light_origin(origin_x_+oxd,origin_y_+oyd);
        drag_glass_->render(drag_backdrop_.get(),{},0);
        const bool presented=drag_glass_->present(drag_chain_.get(),0,drag_h_);
        drag_sprite_.Offset({oxd,oyd,0});
        if(presented && !drag_glass_shown_) { try { drag_sprite_.StopAnimation(L"Opacity"); } catch(...) {} drag_sprite_.Opacity(1); drag_glass_shown_=true; }
    }
    // The drag glass goes to the landing layer (under the cards) or back to the top layer.
    void drag_layer(bool low) noexcept {
        if(low==drag_low_) return;
        drag_low_=low; if(!drag_sprite_) return;
        try { UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(low ? top_plane_ : low_plane_,nullptr);
              UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(low ? low_plane_ : top_plane_,drag_sprite_); } catch(...) {}
    }
    void release_drag() noexcept {
        try { drag_unloaded_.revoke(); } catch(...) {}
        try { if(top_plane_) { UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(top_plane_,nullptr);
            unsigned index{}; if(root_ && root_.Children().IndexOf(top_plane_,index)) root_.Children().RemoveAt(index); } } catch(...) {}
        try { if(low_plane_) { UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(low_plane_,nullptr);
            unsigned index{}; if(root_ && root_.Children().IndexOf(low_plane_,index)) root_.Children().RemoveAt(index); } } catch(...) {}
        try { if(drag_sprite_) { drag_sprite_.Brush(nullptr); drag_sprite_.Close(); } } catch(...) {}
        try { if(drag_brush_) { drag_brush_.Surface(nullptr); drag_brush_.Close(); } } catch(...) {}
        drag_sprite_=nullptr; drag_brush_=nullptr; drag_glass_.reset(); drag_chain_=nullptr; top_plane_=nullptr; low_plane_=nullptr; drag_low_=false; drag_glass_shown_=false;
        drag_backdrop_=nullptr; drag_backdrop_rtv_=nullptr; drag_w_=drag_h_=0;
    }
    // The opening: Task View flies the windows' thumbnails in for about 230 ms and fades the
    // cards and the bar in at the end. The acrylic layer is hidden from the first tick (no jump
    // from a blurred to a sharp background later), and the glass fades in once, as soon as the
    // layout has held still for a moment, in place of appearing at once after the animation.
    bool bar_faded_{}; lg_live::GlassRect bar_near_{}; ULONGLONG bar_near_at_{};
    unsigned rebakes_{}; ULONGLONG slowest_{};
    struct Slide { float x{},y{},vx{},vy{},s{},vs{},cx{},cy{},w{},h{},r{}; bool live{}; } slide_; ULONGLONG slide_tick_{};
    static void fade_in(UI::Composition::SpriteVisual const& sprite) {
        try {
            auto compositor=sprite.Compositor(); auto fade=compositor.CreateScalarKeyFrameAnimation();
            fade.InsertKeyFrame(0,0); fade.InsertKeyFrame(1,1); fade.Duration(std::chrono::milliseconds(160));
            sprite.StartAnimation(L"Opacity",fade);
        } catch(...) { try { sprite.Opacity(1); } catch(...) {} }
    }
    // Of the grown card: the native corner moved out by the margin, or the round preset's radius.
    static float card_radius(Border const& card) { const float native=float(card.CornerRadius().TopLeft)+card_margin; return classic() ? native : std::max(native,std::min(lg_flyout::style().radius,28.0F)+card_margin); }
    // A thumbnail's square lower corners would stick out of the card's arc. Each thumbnail gets a
    // clip whose lower corners are concentric with the card's (radius less the thumbnail's
    // inset), so the margin to the border is the same width round the corner. Round preset only.
    // The clip is a rounded rectangle that starts above the thumbnail, so its top stays square.
    struct Clipped { Border card{nullptr}; UI::Composition::Visual visual{nullptr}; UI::Composition::CompositionClip original{nullptr};
        UI::Composition::CompositionRoundedRectangleGeometry geometry{nullptr}; float shown{}; };
    std::vector<Clipped> clipped_;
    // The picture inside a thumbnail: the first sized visual under #ThumbnailCanvas's child
    // visual. It is in pixels under a scale (733 x 394 at 0.8 here), 1 DIP in from the host's
    // left edge and about 1.6 DIP short of its lower edge, with a native clip of its own.
    static bool picture_rect(UI::Xaml::FrameworkElement const& thumb,float& left,float& top,float& width,float& height) {
        try {
            auto canvas=find(thumb,L"ThumbnailCanvas",6); if(!canvas) return false;
            auto holder=UI::Xaml::Hosting::ElementCompositionPreview::GetElementChildVisual(canvas).try_as<UI::Composition::ContainerVisual>(); if(!holder) return false;
            for(auto const& child:holder.Children()) {
                const float w=child.Size().x*child.Scale().x,h=child.Size().y*child.Scale().y; if(w<8 || h<8) continue;
                const auto at=canvas.TransformToVisual(thumb).TransformPoint({0,0});
                left=at.X+child.Offset().x; top=at.Y+child.Offset().y; width=w; height=h; return true;
            }
        } catch(...) {}
        return false;
    }
    void update_clips() {
        // Classic: the native lower corners (8 DIP) already follow the card's.
        if(classic()) { restore_clips(); return; }
        for(auto const& card:cards_) {
            try {
                auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(card).try_as<Element>(); auto thumb=find(parent,L"ThumbnailHost",8);
                if(!thumb || thumb.ActualWidth()<8 || thumb.ActualHeight()<8) continue;
                const float w=float(thumb.ActualWidth()),h=float(thumb.ActualHeight());
                const auto map=thumb.TransformToVisual(card); const auto at=map.TransformPoint({0,0}),end=map.TransformPoint({w,h});
                const float sx=(end.X-at.X)/w,sy=(end.Y-at.Y)/h; if(sx<0.02F || sy<0.02F) continue;
                // What is seen is the picture, which is a little smaller than its host. The clip
                // is laid on the picture's own edges, and each radius is the card's less that
                // edge's distance from the glass border, so the margin keeps its width round the
                // corner. (Measured from the host, the arc lay outside the picture: the corner
                // looked tighter and the margin thinner there.)
                float pl=0,pt=0,pw=w,ph=h; (void)picture_rect(thumb,pl,pt,pw,ph);
                const float side=std::max(0.0F,at.X+std::max(pl,w-(pl+pw))*sx),below=std::max(0.0F,float(card.ActualHeight())-(at.Y+(pt+ph)*sy));
                const float limit=std::min(pw*sx,ph*sy)/2,outer=card_radius(card)-card_margin;
                const float radius_x=std::clamp(outer-side,0.0F,limit)/sx,radius=std::clamp(outer-below,0.0F,limit)/sy;
                Clipped* entry{}; for(auto& c:clipped_) if(c.card==card) entry=&c;
                if(!entry) {
                    auto visual=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(thumb); auto compositor=visual.Compositor();
                    Clipped added{card,visual,visual.Clip(),compositor.CreateRoundedRectangleGeometry()};
                    visual.Clip(compositor.CreateGeometricClip(added.geometry)); clipped_.push_back(added); entry=&clipped_.back();
                }
                entry->geometry.Offset({pl,-radius-4}); entry->geometry.Size({pw,pt+ph+radius+4}); entry->geometry.CornerRadius({radius_x,radius});
                entry->shown=std::clamp(outer-below,0.0F,limit); round_corner_=entry->shown;
            } catch(...) {}
        }
    }
    void restore_clips() noexcept {
        for(auto it=clipped_.rbegin();it!=clipped_.rend();++it) { try { it->visual.Clip(it->original); } catch(...) {} }
        clipped_.clear();
        for(auto it=bar_clipped_.rbegin();it!=bar_clipped_.rend();++it) { try { it->visual.Clip(it->original); } catch(...) {} }
        bar_clipped_.clear();
    }
    // The desktop bar's items as in the desktops list (the Task View button's hover): in the
    // round preset the highlight is round and the thumbnail's lower corners are concentric with it.
    std::vector<Clipped> bar_clipped_;
    static float bar_item_radius() { return std::min(lg_flyout::style().radius,28.0F); }
    void update_bar_clips() {
        if(classic()) return;
        for(auto const& border:bar_items_) {
            try {
                auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(border); if(!parent) continue;
                UI::Xaml::FrameworkElement thumb{nullptr}; const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(parent);
                for(int i=0;i<count && !thumb;++i) if(auto fe=UI::Xaml::Media::VisualTreeHelper::GetChild(parent,i).try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==L"ThumbnailButtonElement") thumb=fe;
                if(!thumb || thumb.ActualWidth()<8 || thumb.ActualHeight()<8 || border.ActualWidth()<8) continue;
                const auto at=thumb.TransformToVisual(border).TransformPoint({0,0});
                const float w=float(thumb.ActualWidth()),h=float(thumb.ActualHeight());
                const float inset=std::max(0.0F,std::min(at.X,float(border.ActualHeight())-(at.Y+h)));
                const float radius=std::clamp(std::min(bar_item_radius(),float(std::min(border.ActualWidth(),border.ActualHeight()))/2)-inset,0.0F,std::min(w,h)/2);
                Clipped* entry{}; for(auto& c:bar_clipped_) if(c.card==border) entry=&c;
                if(!entry) {
                    auto visual=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(thumb); auto compositor=visual.Compositor();
                    Clipped added{border,visual,visual.Clip(),compositor.CreateRoundedRectangleGeometry()};
                    visual.Clip(compositor.CreateGeometricClip(added.geometry)); bar_clipped_.push_back(added); entry=&bar_clipped_.back();
                }
                entry->geometry.Offset({0,-radius-4}); entry->geometry.Size({w,h+radius+4}); entry->geometry.CornerRadius({radius,radius});
            } catch(...) {}
        }
    }
    static float presence_of(Border const& border) {
        float alpha=0;
        if(auto brush=border.Background()) {
            if(auto solid=brush.try_as<UI::Xaml::Media::SolidColorBrush>()) alpha=solid.Color().A/255.0F*float(solid.Opacity());
            else alpha=float(brush.Opacity());
        }
        return std::clamp(alpha*float(border.Opacity())*16.0F,0.0F,1.0F);
    }
    static void collect_named(Element const& from,std::wstring_view name,int depth,std::vector<Border>& out) {
        if(!from || depth<0 || out.size()>=16) return;
        if(auto border=from.try_as<Border>(); border && border.Name()==name) { out.push_back(border); return; }
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) collect_named(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),name,depth-1,out);
    }
    void release_bar() noexcept {
        try { if(bar_sprite_) { if(container_) container_.Children().Remove(bar_sprite_); bar_sprite_.Brush(nullptr); bar_sprite_.Close(); } } catch(...) {}
        try { if(bar_brush_) { bar_brush_.Surface(nullptr); bar_brush_.Close(); } } catch(...) {}
        bar_sprite_=nullptr; bar_brush_=nullptr; bar_glass_.reset(); bar_chain_=nullptr; bar_backdrop_=nullptr; bar_pills_.clear(); bar_shown_=false;
    }
    // The bar's glass: its rectangle and 8 DIP around it, cut from the same still backdrop.
    void build_bar(lg_live::GlassRect const& rect) {
        using namespace winrt;
        release_bar();
        const float x0=std::floor(std::max(0.0F,rect.left-8)),y0=std::floor(std::max(0.0F,rect.top-8));
        const float x1=std::ceil(std::min(vw_,rect.left+rect.width+8)),y1=std::ceil(std::min(vh_,rect.top+rect.height+8)),scale=float(dpi_)/96;
        if(x1-x0<16 || y1-y0<16) return;
        const UINT left=UINT(std::lround(x0*scale)),top=UINT(std::lround(y0*scale));
        bar_x_=x0; bar_y_=y0; bar_w_=std::min(UINT(std::lround((x1-x0)*scale)),width_-left); bar_h_=std::min(UINT(std::lround((y1-y0)*scale)),height_-top); bar_rect_=rect;
        D3D11_TEXTURE2D_DESC out{}; out.Width=bar_w_; out.Height=bar_h_; out.MipLevels=1; out.ArraySize=1; out.Format=DXGI_FORMAT_B8G8R8A8_UNORM; out.SampleDesc.Count=1; out.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        check_hresult(device_.device()->CreateTexture2D(&out,nullptr,bar_backdrop_.put()));
        const D3D11_BOX box{left,top,0,left+bar_w_,top+bar_h_,1};
        device_.context()->CopySubresourceRegion(bar_backdrop_.get(),0,0,0,0,backdrop_.get(),0,&box);
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=bar_w_; desc.Height=bar_h_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,bar_chain_.put()));
        com_ptr<ID3D11Texture2D> buffer; check_hresult(bar_chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
        com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
        const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero); check_hresult(bar_chain_->Present(0,0));
        auto compositor=container_.Compositor(); UI::Composition::ICompositionSurface surface{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(bar_chain_.get(),
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        bar_brush_=compositor.CreateSurfaceBrush(surface); bar_brush_.Stretch(UI::Composition::CompositionStretch::None);
        bar_brush_.HorizontalAlignmentRatio(0); bar_brush_.VerticalAlignmentRatio(0);
        bar_sprite_=compositor.CreateSpriteVisual(); bar_sprite_.Size({float(bar_w_),float(bar_h_)}); bar_sprite_.Scale({1/scale,1/scale,1}); bar_sprite_.Offset({x0,y0,0}); bar_sprite_.Brush(bar_brush_);
        if(!bar_faded_) bar_sprite_.Opacity(0);
        container_.Children().InsertAtTop(bar_sprite_);
        lg_live::OpticalGeometry optical{(rect.left-x0)*scale,(rect.top-y0)*scale,rect.width*scale,rect.height*scale,scale,origin_x_+x0,origin_y_+y0,view_w_,view_h_};
        bar_glass_=std::make_unique<lg_live::OpticalGlass>(device_,bar_w_,bar_h_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,true);
        bar_dirty_=true;
    }
    // The items' native highlights and outlines are hidden as soon as the surface exists (they
    // would show on the bare wallpaper while the bar slides in, before its glass is there):
    // from the constructor and on every tick until the items are found, then every 150 ms.
    void scan_bar(ULONGLONG now) {
        if(!bar_host_ || now<bar_scan_) return;
        try {
            bar_items_.clear(); collect_named(bar_host_,L"MainBorder",22,bar_items_);
            bar_scan_=bar_items_.empty() ? now : now+150;
            bar_outlines_.clear(); collect_named(bar_host_,L"BorderHighlight",22,bar_outlines_);
            for(auto const& item:bar_items_) lg_flyout::item_backplates(item,bar_outlines_);
            for(auto const& item:bar_items_) hide(item); for(auto const& outline:bar_outlines_) hide(outline);
            if(bar_shown_) update_bar_clips();
        } catch(...) {}
    }
    void update_bar(ULONGLONG now) {
        if(!bar_ || !bar_host_) return;
        scan_bar(now);
        const auto content=root_.XamlRoot().Content(); const auto at=bar_.TransformToVisual(content).TransformPoint({0,0});
        const float w=float(bar_.ActualWidth()),h=float(bar_.ActualHeight()); if(w<8 || h<8) return;
        const float radius=std::min(classic() ? float(bar_.CornerRadius().TopLeft) : lg_flyout::style().radius,std::min(w,h)/2);
        const lg_live::GlassRect rect{at.X,at.Y,w,h,radius};
        if(rect!=bar_seen_) { bar_seen_=rect; bar_changed_at_=now; }
        // The bar slides in with a long, slow tail (it is within a DIP or two of rest from about
        // 120 ms, and stops after 230 to 340 ms). The first glass is built once the bar has kept
        // within 2 DIP for a moment, and built again where the bar has stopped.
        if(std::abs(rect.left-bar_near_.left)>2 || std::abs(rect.top-bar_near_.top)>2 || std::abs(rect.width-bar_near_.width)>2 || std::abs(rect.height-bar_near_.height)>2) { bar_near_=rect; bar_near_at_=now; }
        if(bar_glass_ ? now-bar_changed_at_<80U : now-bar_near_at_<60U) return; // Sliding in, or resized.
        if(!bar_glass_ || rect!=bar_rect_) { build_bar(rect); if(!bar_glass_) return; }
        // The current desktop keeps a steady pill, present as far as its native highlight is;
        // hover is one block that slides from item to item, as on the taskbar.
        const float scale=float(dpi_)/96; POINT cursor{}; GetCursorPos(&cursor);
        const float px=float(cursor.x-rect_.left)/scale-bar_x_,py=float(cursor.y-rect_.top)/scale-bar_y_;
        std::vector<lg_live::GlassRect> pills; std::array<float,lg_live::max_glass_surfaces> hover{},presence{};
        bool target{}; float tx{},ty{},tw{},th{},tr{};
        for(auto const& item:bar_items_) {
            if(item.ActualWidth()<=0) continue;
            const auto ia=item.TransformToVisual(content).TransformPoint({0,0}); const float iw=float(item.ActualWidth()),ih=float(item.ActualHeight()),ix=ia.X-bar_x_,iy=ia.Y-bar_y_;
            const float pill_radius=std::min(classic() ? float(item.CornerRadius().TopLeft) : bar_item_radius(),std::min(iw,ih)/2);
            if(px>=ix && px<ix+iw && py>=iy && py<iy+ih) { target=true; tx=ix+iw/2; ty=iy+ih/2; tw=iw; th=ih; tr=pill_radius; }
            if(pills.size()+1>=lg_live::max_glass_surfaces || !lg_flyout::current_desktop(item)) continue;
            const float p=presence_of(item); if(p<=0.002F) continue;
            presence[pills.size()]=p; pills.push_back({ix,iy,iw,ih,pill_radius,1.0F}); // Full size, fading only.
        }
        {
            const float dt=std::clamp(float(now-slide_tick_)/1000.0F,0.0F,0.05F); slide_tick_=now; auto& b=slide_;
            if(target) { if(!b.live) { b=Slide{}; b.x=tx; b.y=ty; b.live=true; } b.cx=tx; b.cy=ty; b.w=tw; b.h=th; b.r=tr; }
            if(b.live) {
                auto spring=[dt](float& v,float& vel,float goal,float omega){ vel+=(omega*omega*(goal-v)-2*omega*vel)*dt; v+=vel*dt; };
                spring(b.x,b.vx,target ? b.cx+(px-b.cx)*0.12F : b.x,26); spring(b.y,b.vy,target ? b.cy+(py-b.cy)*0.12F : b.y,26); spring(b.s,b.vs,target ? 1.0F : 0.0F,20);
                if(!target && b.s<0.03F) b.live=false;
                else { const float bw=b.w+std::min(10.0F,std::abs(b.vx)*0.02F),bh=b.h+std::min(10.0F,std::abs(b.vy)*0.02F);
                    presence[pills.size()]=std::clamp(b.s,0.0F,1.0F); hover[pills.size()]=1.0F;
                    pills.push_back({b.x-bw/2,b.y-bh/2,bw,bh,std::min(b.r,std::min(bw,bh)/2),1.0F}); }
            }
        }
        const lg_live::GlassRect island{rect.left-bar_x_,rect.top-bar_y_,w,h,radius};
        if(bar_glass_->set_surfaces({island},pills)) bar_dirty_=true;
        if(pills!=bar_pills_ || hover!=bar_hover_ || presence!=bar_presence_ || ((px!=bar_pointer_x_ || py!=bar_pointer_y_) && std::any_of(hover.begin(),hover.end(),[](float v){ return v>0; }))) {
            bar_pills_=pills; bar_hover_=hover; bar_presence_=presence; bar_pointer_x_=px; bar_pointer_y_=py; bar_glass_->set_hover(px,py,hover,presence); bar_dirty_=true;
        }
        if(!bar_dirty_) return;
        bar_glass_->render(bar_backdrop_.get(),{},0);
        if(bar_glass_->present(bar_chain_.get(),0,bar_h_)) {
            bar_dirty_=false; bar_shown_=true; ++bar_presents_; ++presents;
            if(!bar_faded_) { bar_faded_=true; fade_in(bar_sprite_); wchar_t row[120]{}; swprintf_s(row,L"taskview bar glass %llu ms after start\n",now-started_); lg_flyout::log(row); }
            hide(bar_); for(auto const& item:bar_items_) hide(item);
            // The items' native outline (hover and current desktop) would stay as a square line over the glass.
            for(auto const& outline:bar_outlines_) hide(outline);
            update_bar_clips();
            if(dimming_) hide(dimming_);
        }
    }
public:
    unsigned presents{};
    TaskViewSurface(UI::Xaml::FrameworkElement const& timeline,HWND host,lg_live::w::D3D11Device& device,std::function<Settings()> settings)
        :host_(host),device_(device),settings_(std::move(settings)) {
        using namespace winrt; using namespace Windows; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        try {
        demand(timeline && timeline.Dispatcher().HasThreadAccess() && timeline.IsLoaded() && timeline.Name()==L"TaskViewTimelineRoot"
            && UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(timeline)>=1,L"taskview root identity");
        root_=UI::Xaml::Media::VisualTreeHelper::GetChild(timeline,0).try_as<Grid>();
        demand(root_ && root_.Name()==L"RootGridElement",L"taskview root identity");
        UI::Xaml::FrameworkElement background{nullptr}; unsigned dimming_index{};
        for(unsigned i=0;i<root_.Children().Size();++i) { auto child=root_.Children().GetAt(i).try_as<UI::Xaml::FrameworkElement>(); if(!child) continue;
            if(child.Name()==L"BackgroundThumbnailHost") background=child;
            else if(child.Name()==L"BackgroundDimmingLayer") { dimming_=child.try_as<Border>(); dimming_index=i; }
            else if(child.Name()==L"SwitchItemListControl") list_=child;
            else if(child.Name()==L"VirtualDesktopBar") { bar_host_=child; bar_=find(child,L"VirtualDesktopBarBackground",3).try_as<Border>(); } }
        demand(background && dimming_ && list_,L"taskview parts");
        DWORD pid{}; GetWindowThreadProcessId(host_,&pid);
        demand(pid==GetCurrentProcessId() && IsWindowVisible(host_) && GetWindowRect(host_,&rect_),L"taskview host");
        dpi_=GetDpiForWindow(host_); demand(dpi_!=0,L"taskview DPI"); const float scale=float(dpi_)/96;
        const auto xaml=root_.XamlRoot(); demand(xaml && xaml.Content(),L"taskview XAML root");
        demand(std::abs(xaml.Size().Width*scale-float(rect_.right-rect_.left))<1.5 && std::abs(xaml.Size().Height*scale-float(rect_.bottom-rect_.top))<1.5,L"taskview viewport");
        vw_=float(xaml.Size().Width); vh_=float(xaml.Size().Height); width_=UINT(rect_.right-rect_.left); height_=UINT(rect_.bottom-rect_.top);
        demand(width_>=64 && height_>=64 && width_<=8192 && height_<=4320,L"taskview extent");
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(host_,MONITOR_DEFAULTTONULL),&info),L"taskview monitor");
        origin_x_=float(rect_.left-info.rcMonitor.left)/scale; origin_y_=float(rect_.top-info.rcMonitor.top)/scale;
        view_w_=float(info.rcMonitor.right-info.rcMonitor.left)/scale; view_h_=float(info.rcMonitor.bottom-info.rcMonitor.top)/scale;
        // The wallpaper element as a capture item; frames arrive in tick().
        auto wallpaper=ElementCompositionPreview::GetElementChildVisual(background);
        const bool child_visual=bool(wallpaper);
        if(!wallpaper) wallpaper=ElementCompositionPreview::GetElementVisual(background); // DIP-sized; resampled.
        // What the wallpaper visual is, once per process (24H2 adaptation, 2026-12-03: on 26100 its capture gave no frame).
        static bool described=false;
        if(!described) { described=true; try {
            std::wstring text=L"taskview wallpaper visual: "+std::wstring(child_visual ? L"the element's child visual " : L"the element's own visual ")+std::wstring(winrt::get_class_name(wallpaper));
            wchar_t part[200]{}; swprintf_s(part,L" %.1fx%.1f at %.1f,%.1f opacity %.2f visible %d",wallpaper.Size().x,wallpaper.Size().y,wallpaper.Offset().x,wallpaper.Offset().y,wallpaper.Opacity(),int(wallpaper.IsVisible())); text+=part;
            if(auto sprite=wallpaper.try_as<UI::Composition::SpriteVisual>()) text+=L"; brush "+(sprite.Brush() ? std::wstring(winrt::get_class_name(sprite.Brush())) : std::wstring(L"none"));
            if(auto container=wallpaper.try_as<UI::Composition::ContainerVisual>()) {
                swprintf_s(part,L"; %d children",int(container.Children().Count())); text+=part; int shown=0;
                for(auto const& c:container.Children()) { if(++shown>4) break; text+=L" ["+std::wstring(winrt::get_class_name(c));
                    swprintf_s(part,L" %.1fx%.1f",c.Size().x,c.Size().y); text+=part;
                    if(auto s=c.try_as<UI::Composition::SpriteVisual>(); s && s.Brush()) text+=L" "+std::wstring(winrt::get_class_name(s.Brush()));
                    text+=L"]"; } }
            swprintf_s(part,L"; element %ls %.1fx%.1f\n",std::wstring(winrt::get_class_name(background)).c_str(),background.ActualWidth(),background.ActualHeight()); text+=part;
            lg_flyout::log(text); } catch(...) { lg_flyout::log(L"taskview wallpaper visual: not described (an error)\n"); } }
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<ID3D10Multithread> threading; check_hresult(device_.context()->QueryInterface(__uuidof(ID3D10Multithread),threading.put_void())); threading->SetMultithreadProtected(TRUE);
        // Not captured where its capture gave no frame before (24H2): the backdrop comes from the wallpaper at the first tick.
        if(!visual_silent_) {
            auto item=Graphics::Capture::GraphicsCaptureItem::CreateFromVisual(wallpaper);
            demand(item.Size().Width>=16 && item.Size().Height>=16 && item.Size().Width<=8192 && item.Size().Height<=4320,L"taskview capture item size");
            item_w_=UINT(item.Size().Width); item_h_=UINT(item.Size().Height);
            Graphics::DirectX::Direct3D11::IDirect3DDevice wrapped{nullptr};
            check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(),reinterpret_cast<::IInspectable**>(put_abi(wrapped))));
            pool_=Pool::CreateFreeThreaded(wrapped,Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,2,item.Size());
            session_=lg_capture::make_started(pool_,item);   // with the capture service's time limit (capture_guard.hpp)
        }
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=width_; desc.Height=height_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
        com_ptr<ID3D11Texture2D> buffer; check_hresult(chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
        com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
        const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero); check_hresult(chain_->Present(0,0));
        auto compositor=ElementCompositionPreview::GetElementVisual(root_).Compositor();
        UI::Composition::ICompositionSurface surface{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(chain_.get(),
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        brush_=compositor.CreateSurfaceBrush(surface); brush_.Stretch(UI::Composition::CompositionStretch::None);
        brush_.HorizontalAlignmentRatio(0); brush_.VerticalAlignmentRatio(0);
        // Texture in device pixels at the root's origin, under XAML's own scale.
        sprite_=compositor.CreateSpriteVisual(); sprite_.Size({float(width_),float(height_)}); sprite_.Scale({1/scale,1/scale,1}); sprite_.Brush(brush_); sprite_.Opacity(0);
        plane_=Border(); plane_.Name(L"LiquidGlassTaskViewOutput"); plane_.IsHitTestVisible(false);
        container_=compositor.CreateContainerVisual(); container_.Children().InsertAtTop(sprite_);
        ElementCompositionPreview::SetElementChildVisual(plane_,container_);
        // The bar's native shadow would keep the native shape under the glass.
        { Element e=bar_ ? Element(bar_) : Element(nullptr);
          for(int level=0;level<6 && e;++level) { if(auto shadow=e.Shadow()) { shadows_.push_back({e,shadow}); e.Shadow(nullptr); } e=UI::Xaml::Media::VisualTreeHelper::GetParent(e).try_as<Element>(); if(e==Element(root_)) break; } }
        // Above the wallpaper and its acrylic layer, below the windows and the desktop bar.
        for(auto const& child:root_.Children()) start_children_.push_back(child);
        root_.Children().InsertAt(dimming_index+1,plane_);
        low_plane_=Border(); low_plane_.Name(L"LiquidGlassTaskViewLanding"); low_plane_.IsHitTestVisible(false); root_.Children().InsertAt(dimming_index+2,low_plane_);
        top_plane_=Border(); top_plane_.Name(L"LiquidGlassTaskViewTop"); top_plane_.IsHitTestVisible(false); root_.Children().Append(top_plane_);
        children_=root_.Children().Size();
        observe_pointer();
        started_=GetTickCount64();
        hide(dimming_); // Task View's own blur, from the first frame.
        // The bar's native background too: the bar slides in for longer than the windows fly, and
        // its glass is built when it has come to rest; until then its items slide in on their own.
        if(bar_) hide(bar_);
        scan_bar(started_);
        } catch(...) { close(); throw; }
    }
    TaskViewSurface(TaskViewSurface const&)=delete;
    void tick() {
        using lg_live::demand;
        if(!IsWindow(host_) || !IsWindowVisible(host_)) throw lg_session::SuspendSurface{};
        { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(host_,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) throw lg_session::SuspendSurface{}; }
        RECT now_rect{}; if(!GetWindowRect(host_,&now_rect) || !EqualRect(&now_rect,&rect_) || GetDpiForWindow(host_)!=dpi_ || !root_.IsLoaded()) throw lg_session::SuspendSurface{};
        const auto config=settings_(); if(!config.enabled || !config.capture_consent || !config.valid()) throw lg_session::SuspendSurface{};
        const auto now=GetTickCount64();
        if(!backdrop_) scan_bar(now);
        if(!backdrop_) {
            auto finish=[&]{
                end_capture();
                // The capture's buffers and the staging copy are done with; the driver keeps them otherwise.
                try { winrt::com_ptr<IDXGIDevice3> dxgi; if(SUCCEEDED(device_.device()->QueryInterface(__uuidof(IDXGIDevice3),dxgi.put_void()))) { device_.context()->Flush(); dxgi->Trim(); } } catch(...) {}
                lg_live::OpticalGeometry optical{0,0,float(width_),float(height_),float(dpi_)/96,origin_x_,origin_y_,view_w_,view_h_};
                // Banded: this glass covers the monitor and is drawn only when a card moves.
                glass_=std::make_unique<lg_live::OpticalGlass>(device_,width_,height_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,false,256);
                glass_->set_surfaces({},{}); applied_style_=lg_flyout::style_generation();
            };
            // The second frame: the first can precede the element's first composition.
            winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame frame{nullptr};
            if(pool_) frame=pool_.TryGetNextFrame();
            if(frame) {
                if(++frames_>=2) { winrt::com_ptr<ID3D11Texture2D> texture;
                    winrt::check_hresult(frame.Surface().as<::LiveDxgiAccess>()->GetInterface(__uuidof(ID3D11Texture2D),texture.put_void()));
                    build_backdrop(texture.get()); texture=nullptr; frame.Close(); finish();
                } else frame.Close();
            }
            // No second frame from the wallpaper's visual (24H2: one frame, then none, as nothing in it changes): the
            // wallpaper itself.
            else if(frames_<2 && (visual_silent_ || now-started_>=visual_wait_ms) && backdrop_from_wallpaper()) {
                if(!visual_silent_) { visual_silent_=true; wchar_t row[160]{}; swprintf_s(row,L"taskview: %u frame(s) from the wallpaper's visual in %llu ms; the wallpaper is used from now on\n",frames_,now-started_); lg_flyout::log(row); }
                finish();
            }
            demand(backdrop_ || now-started_<2000,L"taskview backdrop timeout");
            return;
        }
        try { probe_click(now); } catch(...) {}
        try { track_drag(); } catch(...) {}
        update_drag();
        if(now<next_work_) return;
        next_work_=now+15;
        // Dragging a window adds an element to the root for the drag (2026-11-18:
        // three drags put Task View back to native for the session). Only our plane's place
        // matters: still in the root, directly above the dimming layer.
        { unsigned index{},dim{}; auto children=root_.Children();
          demand(children.IndexOf(plane_,index) && (!dimming_ || (children.IndexOf(dimming_,dim) && index==dim+1)),L"taskview tree changed");
          children_=children.Size(); }
        if(now>=next_scan_) { next_scan_=now+150; cards_.clear(); collect_cards(list_,18,cards_); if(shown_) update_clips(); }
        // Bake only when the layout has been still for a moment: the opening animation, a scroll
        // or a drag would otherwise rebake a full-screen map on every frame.
        auto measured=measure();
        if(measured!=pending_) { pending_=std::move(measured); changed_at_=now; }
        if(pending_!=islands_ && (lg_flyout::style().follow!=0 || now-changed_at_>=(shown_ ? 80U : 60U))) { islands_=pending_; glass_->set_surfaces(islands_,{}); dirty_=true; ++rebakes_; }
        if(applied_style_!=lg_flyout::style_generation()) {
            glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation(); pending_.clear(); dirty_=true;
            if(bar_glass_) { bar_glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); bar_dirty_=true; }
        }
        update_bar(now);
        if(!dirty_ || islands_.empty()) return;
        glass_->render(backdrop_.get(),{},0);
        const bool presented=glass_->present(chain_.get(),0,height_);
        slowest_=std::max(slowest_,GetTickCount64()-now);
        if(presented && handover_ && !drag_card_) { handover_=false; landing_=nullptr; if(drag_sprite_) { try { drag_sprite_.StopAnimation(L"Opacity"); } catch(...) {} drag_sprite_.Opacity(0); drag_glass_shown_=false; } }
        if(presented) {
            if(!shown_) { fade_in(sprite_); wchar_t row[96]{}; swprintf_s(row,L"taskview first glass %llu ms after start\n",GetTickCount64()-started_); lg_flyout::log(row); }
            ++presents; dirty_=false; shown_=true;
            // The native backgrounds go once the glass is on screen, and new cards as they appear.
            for(auto const& card:cards_) hide(card);
            if(dimming_) hide(dimming_); // Task View's own blur.
            update_clips();
        }
    }
    bool close() noexcept {
        if(closed_) return true; bool ok=true; end_drag();
        try { if(click_timer_) click_timer_.Stop(); } catch(...) {} click_timer_=nullptr;
        unobserve_pointer();
        if(click_.pending) { click_.pending=false; try { click_outcome(L"Task View closed"); } catch(...) {} }
        try { wchar_t row[120]{}; swprintf_s(row,L"taskview drawn %u times, slowest tick %llu ms, follow=%d\n",rebakes_,slowest_,int(lg_flyout::style().follow)); lg_flyout::log(row); } catch(...) {}
        end_capture();
        // Task View tears its elements down as it closes; a visual that is already gone is fine.
        for(auto it=hidden_.rbegin();it!=hidden_.rend();++it) { try { it->visual.IsVisible(it->original); } catch(...) {} }
        hidden_.clear(); restore_clips();
        for(auto it=shadows_.rbegin();it!=shadows_.rend();++it) { try { if(!it->element.Shadow()) it->element.Shadow(it->shadow); } catch(...) {} }
        shadows_.clear();
        release_bar(); release_drag();
        try {
            if(plane_) { unsigned index{}; if(root_ && root_.Children().IndexOf(plane_,index)) root_.Children().RemoveAt(index);
                UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(plane_,nullptr); }
        } catch(...) {}
        try {
            if(sprite_) { sprite_.Brush(nullptr); sprite_.Close(); sprite_=nullptr; }
            if(brush_) { brush_.Surface(nullptr); brush_.Close(); brush_=nullptr; }
            if(container_) { container_.Children().RemoveAll(); container_.Close(); container_=nullptr; }
            plane_=nullptr; glass_.reset(); chain_=nullptr; backdrop_=nullptr;
            if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); }
            root_=nullptr; list_=nullptr; dimming_=nullptr; bar_=nullptr; bar_host_=nullptr; bar_items_.clear(); cards_.clear(); closed_=true;
        } catch(...) { ok=false; }
        return ok;
    }
    ~TaskViewSurface() { close(); }
};

// Alt+Tab (and Task View) live on another UI thread than the taskbar, and XAML elements can only
// be touched from their own thread. SwitcherHost is the part that lives there: it owns that
// thread's surface, D3D device and capture cache and ticks on that thread's dispatcher.
// SwitcherBridge is the taskbar-thread side: it publishes the style and settings, watches the
// Alt+Tab window and asks the host to open through the dispatcher.
// The Alt+Tab element tree exists only while it is shown, and its window only after the first
// showing, so the first showing in an Explorer run is used to locate it and stays native.
// policies is the session's and is used by the host only inside open(), under policies_mutex,
// so the bridge can take it away (session end, bridge destruction) without a race.
struct SwitcherShared { std::mutex mutex; lg_style::GlassStyle style{}; uint64_t generation{}; Settings settings{}; std::mutex policies_mutex; Policies* policies{};
    // Cost of the timer ticks on Task View's own UI thread (thread cycles), read by the runtime.
    std::atomic<uint64_t> tick_cycles{},tick_count{}; };
class SwitcherHost final {
    // Touched on the switcher thread only.
    // The desktops list is built anew for every showing and takes no focus, so neither a kept
    // reference nor the focus event finds it. An implicit style for its control type in this
    // thread's application resources sets an attached property of ours on every new instance,
    // and the property's change callback hands us the element. Without it every showing would
    // need a diagnostics connection, and those leave memory behind in Explorer.
    // The type is the list view inside the bar, not the bar: with any implicit style for
    // VirtualDesktopBarElement in the application's resources, Task View no longer got its own
    // desktop bar (its new instance was left without its style and outside the tree), and that
    // lasted after the style was removed, until Explorer restarted (2026-11-16).
    std::vector<winrt::weak_ref<UI::Xaml::FrameworkElement>> bars_; bool hook_failed_{};
    static UI::Xaml::Interop::TypeName bar_type() { return {L"WindowsInternal.ComposableShell.Experiences.Switcher.VirtualDesktopListView",UI::Xaml::Interop::TypeKind::Custom}; }
    void styled(UI::Xaml::DependencyObject const& object) {
        auto element=object.try_as<UI::Xaml::FrameworkElement>(); if(!element) return;
        bars_.erase(std::remove_if(bars_.begin(),bars_.end(),[](auto const& weak){ return !weak.get(); }),bars_.end());
        if(bars_.size()>=4) bars_.erase(bars_.begin());
        bars_.push_back(winrt::make_weak(element)); bar_known=true;
        // Which lists the hook reaches (the desktops list's island or Task View's) and their
        // click settings, once laid out; the first few only.
        if(styled_logs_<8) { ++styled_logs_; auto weak=winrt::make_weak(element);
            element.Dispatcher().RunAsync(UI::Core::CoreDispatcherPriority::Low,[weak]{ try { if(auto e=weak.get()) {
                auto list=e.try_as<UI::Xaml::Controls::ListViewBase>(); auto root=e.XamlRoot(); auto own=e.Style();
                wchar_t row[220]{}; swprintf_s(row,L"desktops hook reached a list %.0fx%.0f in an island %.0fx%.0f item_click=%d selection=%d based=%d\n",e.ActualWidth(),e.ActualHeight(),root ? root.Size().Width : 0.0F,root ? root.Size().Height : 0.0F,
                    list ? int(list.IsItemClickEnabled()) : -1,list ? int(list.SelectionMode()) : -1,own && own.BasedOn() ? 1 : 0); lg_flyout::log(row); } } catch(...) {} });
        }
    }
    unsigned styled_logs_{};
    void unhook() noexcept {
        release_built(L"session end");
        if(alttab_hooked) { try { UI::Xaml::Application::Current().Resources().Remove(winrt::box_value(alttab_type_)); } catch(...) {} alttab_hooked=false; }
        release_snap(L"session end");
        if(snap_hooked) { try { auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(snap_type());
            if(resources.HasKey(key) && resources.Lookup(key)==snap_style_) resources.Remove(key); } catch(...) {} snap_hooked=false; snap_style_=nullptr; }
        if(!hooked) return;
        try { UI::Xaml::Application::Current().Resources().Remove(winrt::box_value(bar_type())); } catch(...) {}
        hooked=false;
    }
    winrt::weak_ref<UI::Xaml::XamlRoot> top_; winrt::weak_ref<Grid> bar_grid_,prehidden_; double prehidden_at_{}; lg_flyout::Kind surface_kind_{lg_flyout::Kind::alttab};
    wchar_t const* label() const { return surface_kind_==lg_flyout::Kind::desktops ? L"desktops" : surface_kind_==lg_flyout::Kind::snapassist ? L"snapassist" : L"alttab"; }
    lg_live::w::D3D11Device device_; std::unique_ptr<CaptureItemCache> cache_;
    std::shared_ptr<Counters> counters_{std::make_shared<Counters>()};
    std::unique_ptr<FlyoutSurface> surface_; std::unique_ptr<TaskViewSurface> taskview_; UI::Xaml::DispatcherTimer timer_{nullptr};
    unsigned taskview_faults_{},taskview_opens_{},stalls_{},streak_{},focus_logs_{},cloak_logs_{},prehide_logs_{}; bool focus_subscribed_{}; HWINEVENTHOOK cloak_hook_{};
    lg_style::GlassStyle style_{}; uint64_t generation_{}; Settings settings_{}; unsigned faults_{},opens_{};
    ULONGLONG idle_since_{},opened_at_{},blank_until_{}; bool first_logged_{};
    static constexpr ULONGLONG idle_release_ms=5000;
    void refresh() { std::lock_guard lock(shared.mutex); style_=shared.style; generation_=shared.generation; settings_=shared.settings; }
    // loaded=false: also a panel not yet loaded (to hide it as its window appears).
    static Grid find_root(Element const& from,int depth,bool loaded=true) {
        if(!from || depth<0) return nullptr;
        if(auto fe=from.try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==L"AltTabRoot") {
            if(UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(fe)<1) return nullptr;
            auto grid=UI::Xaml::Media::VisualTreeHelper::GetChild(fe,0).try_as<Grid>();
            return grid && grid.Name()==L"ModalRootGrid" && (!loaded || grid.IsLoaded()) ? grid : nullptr;
        }
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) if(auto found=find_root(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),depth-1,loaded)) return found;
        return nullptr;
    }
    // From the marked list view up to the bar's grid. Task View's own bar is named; the hover's is not.
    static Grid bar_from(Element from) {
        for(int level=0;level<10 && from;++level) {
            if(auto grid=from.try_as<Grid>(); grid && grid.Name()==L"GridElement") {
                auto parent=UI::Xaml::Media::VisualTreeHelper::GetParent(grid).try_as<UI::Xaml::FrameworkElement>();
                return parent && parent.Name().empty() && grid.IsLoaded() ? grid : nullptr;
            }
            from=UI::Xaml::Media::VisualTreeHelper::GetParent(from).try_as<Element>();
        }
        return nullptr;
    }
    // The desktops list: the bar's grid under the island's content.
    static Grid find_bar(Element const& from,int depth) {
        if(!from || depth<0) return nullptr;
        if(auto grid=from.try_as<Grid>(); grid && grid.Name()==L"GridElement") return grid.IsLoaded() ? grid : nullptr;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) if(auto found=find_bar(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),depth-1)) return found;
        return nullptr;
    }
    void retire(wchar_t const* why) {
        if(!surface_) return;
        const auto presents=surface_->presents;
        if(surface_->close()) surface_.reset();
        if(!surface_) trim();
        wchar_t row[160]{}; swprintf_s(row,L"%s surface closed (%s) presents=%u retained=%d\n",label(),why,presents,int(bool(surface_))); lg_flyout::log(row);
        // Idle: the timer slows down and, after a while, lets go of the device (see tick()).
        if(!surface_ && !taskview_) { active=false; arm_idle(); }
    }
    // The driver keeps what a closed surface's textures used until told otherwise (measured:
    // after Task View, Explorer stayed about 300 MiB up until the device went five seconds later).
    void trim() noexcept {
        try { if(!device_.ready()) return; winrt::com_ptr<IDXGIDevice3> dxgi;
            if(SUCCEEDED(device_.device()->QueryInterface(__uuidof(IDXGIDevice3),dxgi.put_void()))) { device_.context()->ClearState(); device_.context()->Flush(); dxgi->Trim(); } } catch(...) {}
    }
    void retire_taskview(wchar_t const* why) {
        if(!taskview_) return;
        const auto presents=taskview_->presents;
        if(taskview_->close()) taskview_.reset();
        if(!taskview_) trim();
        wchar_t row[160]{}; swprintf_s(row,L"taskview surface closed (%s) presents=%u retained=%d\n",why,presents,int(bool(taskview_))); lg_flyout::log(row);
        if(!surface_ && !taskview_) { active=false; arm_idle(); }
    }
    void ensure_device() {
        if(lg_live::device_stale(device_,bool(surface_) || bool(taskview_))) {
            cache_.reset(); device_.shutdown(); lg_live::demand(device_.initialize(true),L"switcher private D3D device");
        }
        if(!cache_) cache_=std::make_unique<CaptureItemCache>();
        resources=true;
        bool running{}; try { running=timer_ && timer_.IsEnabled(); } catch(...) {}
        if(running) idle_since_=GetTickCount64(); else arm_idle();
    }
    // Task View's window: this thread's, shown, and exactly its monitor.
    static HWND taskview_window() {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(w,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            RECT rect{}; MONITORINFO info{}; info.cbSize=sizeof(info);
            if(GetWindowRect(w,&rect) && GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONULL),&info) && EqualRect(&rect,&info.rcMonitor)) return w;
        }
        return nullptr;
    }
    // Alt+Tab's window on this thread: shown, not cloaked, and exactly its monitor's work area.
    static HWND alttab_window(bool any_state=false) {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(w,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || (!any_state && !IsWindowVisible(w))) continue;
            DWORD cloaked{}; if(!any_state && SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            RECT rect{}; MONITORINFO info{}; info.cbSize=sizeof(info);
            if(GetWindowRect(w,&rect) && GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONULL),&info) && EqualRect(&rect,&info.rcWork) && !EqualRect(&rect,&info.rcMonitor)) return w;
        }
        return nullptr;
    }
    // Alt+Tab's panel is built anew at every opening and its native background showed for the
    // first 25 ms or so before the surface had cleared it (2026-11-18). As its window
    // is uncloaked (a window event, under a millisecond later, before the focus event), the panel
    // is hidden, and the surface is made right after XAML has drawn that; the surface reveals
    // the panel with its glass (FlyoutSurface::reveal), or after 110 ms without glass.
    void prehide_alttab() {
        // Whatever happens here, a panel hidden as it was made is shown again: hidden by its grid
        // now (handed over), or not hidden by us at all.
        struct Hand { SwitcherHost& host; ~Hand() { host.release_built(L"the queued hiding ran"); } } hand{*this};
        auto note=[this](wchar_t const* what){ if(prehide_logs_>=60) return; ++prehide_logs_;
            wchar_t row[160]{}; swprintf_s(row,L"alttab prehide: %s t=%.1f\n",what,lg_flyout::qms()); lg_flyout::log(row); };
        // Hidden with the visual's visibility: its opacity is the panel's own fade-in, which
        // overrode a hiding opacity (measured 2026-11-18: the native panel stayed visible).
        if(!allowed || !known || surface_ || active || faults_>=3 || GetTickCount64()<blank_until_) {
            note(!allowed ? L"not allowed" : !known ? L"island not known yet" : surface_ ? L"surface exists" : active ? L"active" : L"held back"); return; }
        auto top=top_.get(); if(!top) { note(L"island gone"); return; }
        auto root=find_root(top.Content(),12,false); if(!root) { note(L"no panel in the island"); return; }
        if(prehidden_.get()==root) return; // Shown and uncloaked: one hiding.
        try { UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(root).IsVisible(false); prehidden_=winrt::make_weak(root); prehidden_at_=lg_flyout::qms(); } catch(...) { note(L"hide failed"); return; }
        { wchar_t what[96]{}; swprintf_s(what,L"hidden root=%p%s%s",winrt::get_abi(root),root.IsLoaded() ? L"" : L" (not loaded yet)",pending ? L", open already queued" : L""); note(what); }
        if(pending) return; // The bridge's open is queued; the surface takes the hidden panel over.
        UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
        pending=true;
        try { target.RunAsync(UI::Core::CoreDispatcherPriority::Low,[]{
            try { auto& host=instance(); if(const HWND w=alttab_window()) { seen_at=GetTickCount64(); host.open(w); } else { pending=false; host.reveal_prehidden(); } }
            catch(...) { pending=false; lg_crash::note(L"alttab prehide open",winrt::to_hresult()); } }); }
        catch(...) { pending=false; reveal_prehidden(); }
    }
    void defer_open(HWND window) {
        UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
        pending=true;
        try {
            winrt::Windows::System::Threading::ThreadPoolTimer::CreateTimer([target,window](auto const&) {
                try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[window]{ try { prehidden_due(); instance().open(window); } catch(...) { pending=false; lg_crash::note(L"alttab deferred open",winrt::to_hresult()); } }); }
                catch(...) { pending=false; }
            },std::chrono::milliseconds(10));
        } catch(...) { pending=false; reveal_prehidden(); }
    }
    // The deferred open counts the panel as hidden long enough.
    static void prehidden_due() { instance().prehidden_at_-=1000; }
    void reveal_prehidden() noexcept {
        if(auto root=prehidden_.get()) { try { UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(root).IsVisible(true); } catch(...) {} }
        prehidden_={};
        release_built(L"shown without glass");
    }
    // Alt+Tab's panel, hidden while XAML makes it. The hiding queued from the window event runs
    // within a millisecond of that event, yet the panel's items still showed for a frame in most
    // openings (2026-11-19 23:20; screen grabs about 50 ms after the press showed the
    // window thumbnails): Explorer has drawn the panel and uncloaked its window before this
    // thread gets to the event. So, as for the desktops list, an implicit style for the panel
    // root's type (Switcher.AltTab, made anew at each opening) sets an attached property of
    // ours, and the property's change callback hides the new root's visual there, before
    // anything of it is drawn. That callback sets the visual's visibility and nothing else. The
    // hiding is handed to the grid under the root (prehide_alttab or the surface hide that) or
    // ends after 400 ms, so a panel is never left hidden without glass.
    winrt::weak_ref<UI::Xaml::FrameworkElement> built_; bool built_hidden_{},alttab_hook_failed_{}; double built_at_{}; unsigned built_seq_{},built_logs_{};
    UI::Xaml::Interop::TypeName alttab_type_{};
    static UI::Xaml::DependencyProperty const& alttab_property() {
        static const UI::Xaml::DependencyProperty property=UI::Xaml::DependencyProperty::RegisterAttached(L"LiquidGlassAltTab",UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
            UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { instance().built(object); } catch(...) {} })));
        return property;
    }
    void built_note(wchar_t const* what) noexcept {
        if(built_logs_>=80) return; ++built_logs_;
        try { wchar_t row[200]{}; swprintf_s(row,L"alttab built: %s t=%.1f\n",what,lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
    }
    // From seen(), on the dispatcher, with a shown panel's root: its type is the style's key.
    void ensure_alttab_hook(UI::Xaml::FrameworkElement const& root) {
        if(alttab_hooked || alttab_hook_failed_ || !allowed) return;
        try {
            const winrt::hstring name=winrt::get_class_name(root);
            alttab_type_=UI::Xaml::Interop::TypeName{name,UI::Xaml::Interop::TypeKind::Custom};
            UI::Xaml::Style style(alttab_type_); style.Setters().Append(UI::Xaml::Setter(alttab_property(),winrt::box_value(true)));
            // Never over a style the application has for the type; one under it becomes the base.
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(alttab_type_);
            if(resources.HasKey(key)) { alttab_hook_failed_=true; lg_flyout::log(L"alttab style hook not placed (type has a style)\n"); return; }
            UI::Xaml::Style base{nullptr}; try { base=resources.Lookup(key).try_as<UI::Xaml::Style>(); } catch(...) {}
            if(base) style.BasedOn(base);
            resources.Insert(key,style); alttab_hooked=true;
            // A root with a style set on it takes no implicit one; then the hook never fires.
            const bool own=root.ReadLocalValue(UI::Xaml::FrameworkElement::StyleProperty())!=UI::Xaml::DependencyProperty::UnsetValue();
            lg_flyout::log(L"alttab style hook in place for "+std::wstring(name)+(base ? L", based on the type's own style" : L"")+(own ? L" (this root has a style set on it)" : L"")+L"\n");
        } catch(winrt::hresult_error const& e) { alttab_hook_failed_=true; lg_flyout::log(L"alttab style hook failed: "+std::wstring(e.message())+L"\n"); }
        catch(...) { alttab_hook_failed_=true; lg_flyout::log(L"alttab style hook failed\n"); }
    }
    // The style's property callback, inside XAML's making of a new Alt+Tab root.
    void built(UI::Xaml::DependencyObject const& object) {
        auto element=object.try_as<UI::Xaml::FrameworkElement>(); if(!element) return;
        // A shown root restyled (a theme change) is left as it is.
        if(element.IsLoaded()) { built_note(L"a loaded root restyled, left as it is"); return; }
        if(!allowed || faults_>=3 || GetTickCount64()<blank_until_) { built_note(L"not hidden (no glass now)"); return; }
        release_built(L"a newer panel");
        try { UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(element).IsVisible(false); } catch(...) { built_note(L"hiding failed"); return; }
        built_=winrt::make_weak(element); built_hidden_=true; built_at_=lg_flyout::qms(); const unsigned seq=++built_seq_;
        { wchar_t what[96]{}; swprintf_s(what,L"root=%p hidden as it is made",winrt::get_abi(element)); built_note(what); }
        try { auto target=element.Dispatcher();
            winrt::Windows::System::Threading::ThreadPoolTimer::CreateTimer([target,seq](auto const&) {
                try { target.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[seq]{ auto& host=instance(); if(host.built_seq_==seq) host.release_built(L"not taken over in 400 ms"); }); } catch(...) {}
            },std::chrono::milliseconds(400)); }
        catch(...) { release_built(L"no timer"); }
    }
    void release_built(wchar_t const* why) noexcept {
        if(!built_hidden_) return; built_hidden_=false;
        if(auto element=built_.get()) { try { UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(element).IsVisible(true); } catch(...) {} }
        built_={};
        wchar_t what[160]{}; swprintf_s(what,L"shown again (%s) %.1f ms after it was hidden",why,lg_flyout::qms()-built_at_); built_note(what);
    }
    // Snap Assist (M5 S3): on this thread, built anew at each opening in a window of its own (half
    // the work area, or what is left of it). An implicit style for its root's type (as Alt+Tab's,
    // never over one the thread has; one under it becomes its base) hands each new root over as it
    // is made: hidden by its Opacity property (never its composition visual: the pointer), given
    // back once the surface has hidden the panel under the glass, or after 400 ms without one.
    winrt::weak_ref<UI::Xaml::FrameworkElement> snap_root_,snap_built_; winrt::Windows::Foundation::IInspectable snap_opacity_{nullptr};
    bool snap_opacity_local_{},snap_hidden_{},snap_hook_failed_{}; UI::Xaml::Style snap_style_{nullptr}; unsigned snap_seq_{},snap_logs_{};
    // While a showing's background is not laid out (snap_settling_since set), its start is tried again
    // from this thread every 60 ms, whatever held the last try back, until it starts, the showing ends,
    // or snap_settle_ms and a second more have passed (the 24H2 VM, 2026-12-05: neither the bridge's
    // asking again nor a single retry came in most such showings, and they stayed native).
    // The retry runs on the panel's own thread (its root's dispatcher, as the 400 ms timer of
    // snap_built does); one is armed at a time, and an armed one older than 500 ms is taken as lost.
    std::atomic<ULONGLONG> snap_retry_armed_{}; ULONGLONG snap_wait_for_{},snap_ran_for_{}; unsigned snap_wait_bits_{};
    void retry_snap_soon() {
        const ULONGLONG now=GetTickCount64(),armed=snap_retry_armed_;
        if(armed && now-armed<500) return;
        UI::Core::CoreDispatcher target{nullptr};
        if(auto root=snap_root_.get()) try { target=root.Dispatcher(); } catch(...) {}
        if(!target) { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
        if(!target) { snap_note(L"retry not armed: no dispatcher"); return; }
        snap_retry_armed_=now;
        try { winrt::Windows::System::Threading::ThreadPoolTimer::CreateTimer([target](auto const&) {
                try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[]{ auto& host=instance(); host.snap_retry_armed_=0;
                    try { const ULONGLONG since=snap_settling_since;
                          if(!since || GetTickCount64()-since>snap_settle_ms+1000) return;
                          HWND window{}; if(auto root=host.snap_root_.get()) window=snap_window(root);
                          if(host.snap_ran_for_!=since) { host.snap_ran_for_=since; wchar_t row[200]{};
                              swprintf_s(row,L"retry: allowed=%d switched=%d failed=%d surface=%d pending=%d window=%d tid=%lu",int(bool(allowed)),int(bool(snap_allowed)),int(bool(snap_showing_failed)),int(bool(host.surface_)),int(bool(pending)),int(window!=nullptr),GetCurrentThreadId());
                              host.snap_note(row); }
                          if(!allowed || !snap_allowed || snap_showing_failed || host.surface_) return;
                          if(!window) { host.snap_wait(1,L"no window for the panel's root"); return; }
                          if(pending) { host.retry_snap_soon(); return; }
                          host.open(window,lg_flyout::Kind::snapassist); }
                    catch(...) { lg_crash::note(L"snapassist retry",winrt::to_hresult()); } }); }
                catch(...) { instance().snap_retry_armed_=0; }
            },std::chrono::milliseconds(60)); }
        catch(...) { snap_retry_armed_=0; }
    }
    // A try held back while settling: noted once a reason a showing, and tried again.
    void snap_wait(unsigned bit,wchar_t const* why) {
        const ULONGLONG since=snap_settling_since; if(!since) return;
        if(snap_wait_for_!=since) { snap_wait_for_=since; snap_wait_bits_=0; }
        if(!(snap_wait_bits_&bit)) { snap_wait_bits_|=bit; snap_note(std::wstring(L"next try waits: ")+why); }
        retry_snap_soon();
    }
    static UI::Xaml::Interop::TypeName snap_type() { return {L"WindowsInternal.ComposableShell.Experiences.Switcher.SnapAssist",UI::Xaml::Interop::TypeKind::Custom}; }
    void snap_note(std::wstring const& what) noexcept { if(snap_logs_>=120) return; ++snap_logs_; try { wchar_t row[260]{}; swprintf_s(row,L"snapassist %.200s t=%.1f\n",what.c_str(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {} }
    static UI::Xaml::DependencyProperty const& snap_property() {
        static const UI::Xaml::DependencyProperty property=UI::Xaml::DependencyProperty::RegisterAttached(L"LiquidGlassSnapAssist",UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
            UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { instance().snap_built(object); } catch(...) {} })));
        return property;
    }
    void ensure_snap_hook() {
        if(snap_hooked || snap_hook_failed_ || !allowed || !snap_allowed) return;
        try {
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(snap_type());
            const bool own=resources.HasKey(key);
            UI::Xaml::Style base{nullptr}; try { base=resources.Lookup(key).try_as<UI::Xaml::Style>(); } catch(...) {}
            if(own) { snap_hook_failed_=true; snap_note(L"style hook not placed (the type has a style here)"); return; }
            UI::Xaml::Style style(snap_type()); if(base) style.BasedOn(base);
            style.Setters().Append(UI::Xaml::Setter(snap_property(),winrt::box_value(true)));
            resources.Insert(key,style); snap_style_=style; snap_hooked=true;
            snap_note(base ? L"style hook in place, based on the type's own style" : L"style hook in place");
        } catch(...) { snap_hook_failed_=true; snap_note(L"style hook failed"); }
    }
    // The style's property callback, inside XAML's making of a root: hidden, its Loaded followed.
    void snap_built(UI::Xaml::DependencyObject const& object) {
        auto root=object.try_as<UI::Xaml::FrameworkElement>(); if(!root) return;
        if(root.IsLoaded()) { snap_note(L"a loaded root restyled, left as it is"); return; }
        snap_root_=winrt::make_weak(root);
        if(!allowed || !snap_allowed || GetTickCount64()<blank_until_) return;
        release_snap(L"a newer panel");
        try { const auto p=UI::Xaml::UIElement::OpacityProperty(); auto v=root.ReadLocalValue(p); snap_opacity_local_=v!=UI::Xaml::DependencyProperty::UnsetValue(); snap_opacity_=snap_opacity_local_ ? v : nullptr;
            root.Opacity(0); snap_built_=winrt::make_weak(root); snap_hidden_=true; } catch(...) { snap_note(L"hiding failed"); return; }
        const unsigned seq=++snap_seq_; auto weak=winrt::make_weak(root);
        root.Loaded([weak](auto const&,auto const&) { try { if(auto r=weak.get()) instance().snap_loaded(r); } catch(...) {} });
        try { auto target=root.Dispatcher();
            winrt::Windows::System::Threading::ThreadPoolTimer::CreateTimer([target,seq](auto const&) {
                try { target.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[seq]{ auto& host=instance(); if(host.snap_seq_==seq && !(host.surface_ && host.surface_kind_==lg_flyout::Kind::snapassist)) host.release_snap(L"no glass in 400 ms"); }); } catch(...) {}
            },std::chrono::milliseconds(400)); }
        catch(...) { release_snap(L"no timer"); }
    }
    void snap_loaded(UI::Xaml::FrameworkElement const& root) {
        snap_root_=winrt::make_weak(root);
        if(!allowed || !snap_allowed || surface_ || pending) return;
        if(const HWND window=snap_window(root)) { seen_at=GetTickCount64(); open(window,lg_flyout::Kind::snapassist); }
    }
    // Snap Assist switched off, or at its fault limit (M5 S5): its surface goes, a panel hidden for
    // it shows, and its style hook is taken out; Alt+Tab, Task View and the desktops list stay.
    void snap_off() noexcept {
        if(surface_ && surface_kind_==lg_flyout::Kind::snapassist) retire(L"switched off");
        release_snap(L"switched off");
        if(snap_hooked) { try { auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(snap_type());
            if(resources.HasKey(key) && resources.Lookup(key)==snap_style_) resources.Remove(key); } catch(...) {}
            snap_hooked=false; snap_style_=nullptr; snap_note(L"style hook removed (switched off)"); }
    }
    void release_snap(wchar_t const* why) noexcept {
        if(!snap_hidden_) return; snap_hidden_=false;
        if(auto root=snap_built_.get()) { try { const auto p=UI::Xaml::UIElement::OpacityProperty(); if(snap_opacity_local_) root.SetValue(p,snap_opacity_); else root.ClearValue(p); } catch(...) {} }
        snap_built_={}; snap_opacity_=nullptr;
        if(snap_logs_<40) snap_note(std::wstring(L"panel shown again (")+why+L")");
    }
    // Its window: this thread's island window at the root's size (the root fills its island), shown and
    // not cloaked. Only a loaded root, and never through its XamlRoot: the panel's island is made anew at
    // each opening, and XamlRoot().Size() on a root kept from a showing whose island has gone is a fail-fast
    // in Windows.UI.Xaml (VisualTree::GetSize, from XamlRoot::get_Size), not an exception. The settle retry
    // ended Explorer so twice on the 24H2 VM (2026-12-05 19:41:48 and 19:50:39, the second dumped).
    static HWND snap_window(UI::Xaml::FrameworkElement const& root) {
        if(!root || !root.IsLoaded()) return nullptr;
        const winrt::Windows::Foundation::Size size{float(root.ActualWidth()),float(root.ActualHeight())};
        if(size.Width<1 || size.Height<1) return nullptr;
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(w,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            RECT r{}; if(!GetWindowRect(w,&r)) continue; const float s=float(GetDpiForWindow(w))/96;
            if(std::abs(size.Width*s-float(r.right-r.left))<=1.5F && std::abs(size.Height*s-float(r.bottom-r.top))<=1.5F) return w;
        }
        return nullptr;
    }
    // The shown region's list: a SnapAssistList whose card is drawn (the other regions' lists sit
    // outside the island with their card at opacity 0), its Grid.
    static Grid find_snap_grid(Element const& from,int depth) {
        if(!from || depth<0) return nullptr;
        if(auto fe=from.try_as<UI::Xaml::FrameworkElement>(); fe && fe.Name()==L"SnapAssistList" && fe.IsLoaded() && UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(fe)>0) {
            auto grid=UI::Xaml::Media::VisualTreeHelper::GetChild(fe,0).try_as<Grid>(); if(!grid) return nullptr;
            for(unsigned i=0;i<grid.Children().Size();++i) if(auto b=grid.Children().GetAt(i).try_as<UI::Xaml::Controls::Border>(); b && b.Name()==L"ListBackground" && b.Opacity()>0.01) {
                const auto at=fe.TransformToVisual(nullptr).TransformPoint({0,0}); if(at.X>-1 && at.Y>-1) return grid; }
            return nullptr;
        }
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) if(auto found=find_snap_grid(UI::Xaml::Media::VisualTreeHelper::GetChild(from,i).try_as<Element>(),depth-1)) return found;
        return nullptr;
    }
    void release_devices() noexcept {
        if(surface_ || taskview_) return;
        try { if(cache_) cache_->release(); } catch(...) {}
        cache_.reset(); try { device_.shutdown(); } catch(...) {} resources=false;
        if(timer_) timer_.Stop();
    }
    // The timer runs slowly while only the device is held, so tick() can let it go; it also
    // covers an open that made the device and then failed to start a surface.
    void arm_idle() {
        idle_since_=GetTickCount64();
        run_timer(500);
    }
    void make_timer() {
        timer_=UI::Xaml::DispatcherTimer(); timer_.Tick([](auto const&,auto const&){
            tick_at=GetTickCount64(); instance().streak_=0;
            ULONG64 before{},after{}; QueryThreadCycleTime(GetCurrentThread(),&before);
            try { instance().tick(); } catch(...) { lg_crash::note(L"switcher timer",winrt::to_hresult()); }
            QueryThreadCycleTime(GetCurrentThread(),&after);
            shared.tick_cycles+=after-before; ++shared.tick_count; });
    }
    // The bridge watches tick_at against timer_interval (SwitcherBridge::watch).
    void run_timer(unsigned ms) {
        if(!timer_) make_timer();
        tick_at=GetTickCount64();
        bool running{}; try { running=timer_.IsEnabled(); } catch(...) {}
        if(running && timer_interval.load()==ms) return;
        // Stopped before its interval changes. Each opening used to set 500 ms and then 4 ms on a
        // running timer within a few milliseconds, and now and then it never ticked again
        // (2026-11-18: "stalled" while enabled, right after Alt+Tab opened).
        timer_interval=ms; timer_.Stop(); timer_.Interval(std::chrono::milliseconds(ms)); timer_.Start();
    }
    struct Busy { Busy() { busy=true; } ~Busy() { busy=false; } };
public:
    using Shared=SwitcherShared;
    static inline Shared shared;
    // allowed: the session is running. known: the island was located. active: a surface exists.
    // busy: the host is inside a call. pending: an open is queued. resources: device or cache held.
    // reached: this thread's dispatcher is known and focus events are subscribed.
    // bar_known: the desktops list's island was located.
    // hooked: the style hook for the desktops list is in place; alttab_hooked: Alt+Tab's.
    static inline std::atomic<bool> allowed{},known{},active{},busy{},pending{},resources{},reached{},bar_known{},hooked{},alttab_hooked{},snap_hooked{};
    // Snap Assist (M5 S5): a family of its own beside Alt+Tab's: its switch (the bridge sets it with
    // its fault limit) and its own fault count, so a fault in one leaves the other.
    static inline std::atomic<bool> snap_allowed{}; static inline std::atomic<unsigned> snap_faults{};
    static constexpr unsigned snap_fault_limit=3;
    // One showing of Snap Assist's window, as the bridge sees it (cleared when it sees none). The S8 gate
    // (2026-12-05) lost the family at its first Snap Assist: a newer panel's background visual gave a
    // capture item under 16 px while it laid out, and four starts in 4 ms (focus events, Loaded, the
    // bridge) each counted a fault. Now a background not laid out yet is asked again without a fault for
    // up to snap_settle_ms of the showing, and a showing counts one fault at most, then is left native.
    static inline std::atomic<ULONGLONG> snap_settling_since{}; static inline std::atomic<bool> snap_showing_failed{};
    static constexpr ULONGLONG snap_settle_ms=1500;
    static void snap_showing_ended() noexcept { snap_shown_at=0; snap_settling_since=0; snap_showing_failed=false; snap_size_tries=0; }
    // From the bridge, through the dispatcher: Snap Assist switched on (its hook back) or off.
    void snap_switch(bool on) { Busy guard; if(on) ensure_snap_hook(); else snap_off(); }
    static inline std::atomic<ULONGLONG> seen_at{}; // When the bridge first saw the window shown.
    // The host timer's last tick and its interval, for the bridge's watch.
    static inline std::atomic<ULONGLONG> tick_at{}; static inline std::atomic<unsigned> timer_interval{500};
    static inline std::mutex dispatcher_mutex; static inline UI::Core::CoreDispatcher dispatcher{nullptr};
    static SwitcherHost& instance() { static SwitcherHost host; return host; }
    // From the locator callback, on the switcher thread, while Alt+Tab or Task View is shown.
    // After this first contact no more diagnostics connections are needed for this thread: the
    // static focus event names an element of whichever island is shown next, and its XamlRoot
    // leads to that island's root.
    void learn(UI::Xaml::FrameworkElement const& root) { reach(root); seen_later(root); }
    // On this thread, from the dispatcher (never inside a diagnostics callback).
    void ensure_hook() {
        ensure_snap_hook();
        if(hooked || hook_failed_ || !allowed) return;
        try {
            static const UI::Xaml::DependencyProperty property=UI::Xaml::DependencyProperty::RegisterAttached(L"LiquidGlassSeen",UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
                UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { instance().styled(object); } catch(...) {} })));
            UI::Xaml::Style style(bar_type()); style.Setters().Append(UI::Xaml::Setter(property,winrt::box_value(true)));
            // Never over a style the application has for the type: ours would stand in its place.
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(bar_type());
            if(resources.HasKey(key)) { hook_failed_=true; lg_flyout::log(L"desktops style hook not placed (type has a style)\n"); return; }
            // HasKey sees only the dictionary's own entries, Lookup also the merged and theme
            // dictionaries under it: a style the type has there becomes the base of ours, so its
            // setters stay. On 22631 the type has none (logged).
            UI::Xaml::Style base{nullptr}; try { base=resources.Lookup(key).try_as<UI::Xaml::Style>(); } catch(...) {}
            if(base) style.BasedOn(base);
            resources.Insert(key,style);
            hooked=true; lg_flyout::log(base ? L"desktops style hook in place, based on the type's own style\n" : L"desktops style hook in place (the type has no style of its own here)\n");
        } catch(winrt::hresult_error const& e) { hook_failed_=true; lg_flyout::log(L"desktops style hook failed: "+std::wstring(e.message())+L"\n"); }
        catch(...) { hook_failed_=true; lg_flyout::log(L"desktops style hook failed\n"); }
    }
    // The desktops list (the Task View button's hover) takes no focus, so it is only ever found
    // by the locator. Its island is remembered by its XamlRoot; nothing is started here.
    void learn_bar(UI::Xaml::FrameworkElement const& grid) {
        reach(grid);
        if(auto found=grid.try_as<Grid>()) { bar_grid_=winrt::make_weak(found); bar_known=true; lg_flyout::log(L"desktops island located\n"); }
    }
    void reach(UI::Xaml::FrameworkElement const& root) {
        { std::lock_guard lock(dispatcher_mutex); dispatcher=root.Dispatcher(); }
        lg_flyout::style_override=&style_; lg_flyout::generation_override=&generation_;
        if(!focus_subscribed_) {
            focus_subscribed_=true;
            try {
                UI::Xaml::Input::FocusManager::GotFocus([](auto const&,UI::Xaml::Input::FocusManagerGotFocusEventArgs const& args) {
                    try {
                        auto element=args.NewFocusedElement().try_as<UI::Xaml::FrameworkElement>(); if(!element) return;
                        auto top=element.XamlRoot(); if(!top) return;
                        if(auto content=top.Content().try_as<UI::Xaml::FrameworkElement>()) instance().seen_later(content);
                    } catch(...) {} // Some events name an element that is already gone.
                });
            } catch(...) { focus_subscribed_=false; lg_flyout::log(L"switcher focus events unavailable\n"); }
        }
        // When Alt+Tab's window is shown or uncloaked, its panel is hidden at once (prehide_alttab);
        // the events are also logged (shown, hidden, cloaked, uncloaked) on the surface lines' clock.
        if(!cloak_hook_) cloak_hook_=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_UNCLOAKED,nullptr,[](HWINEVENTHOOK,DWORD event,HWND w,LONG object,LONG child,DWORD,DWORD) {
#ifdef LG_RUNTIME_TICK_CENSUS
            ++lg_census::winevents;
#endif
            if(object!=OBJID_WINDOW || child!=CHILDID_SELF || !w || (event!=EVENT_OBJECT_SHOW && event!=EVENT_OBJECT_HIDE && event!=EVENT_OBJECT_CLOAKED && event!=EVENT_OBJECT_UNCLOAKED)) return;
            wchar_t name[64]{}; GetClassNameW(w,name,64); if(std::wstring_view(name)!=lg_flyout::preview_window_class) return;
            auto& host=instance();
            RECT rect{}; GetWindowRect(w,&rect);
            if(event==EVENT_OBJECT_SHOW || event==EVENT_OBJECT_UNCLOAKED) {
                MONITORINFO info{}; info.cbSize=sizeof(info);
                // Never touch XAML here. This callback comes whenever the thread next looks at its
                // queue, which can be inside Explorer's own work on Alt+Tab, Task View or a desktop
                // switch. Walking Alt+Tab's tree and hiding its visual from there (as until
                // 2026-11-19) left Task View, for the rest of the Explorer run, with no pointer
                // input on its desktop bar and a desktop switch that never finished. Clicking the current
                // desktop did nothing. Reproduced twice on the first round of the Alt+Tab test pattern,
                // with no recurrence in 12 rounds without the hiding or without the
                // glass. The hiding now runs from the dispatcher, at high priority.
                if(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONULL),&info) && EqualRect(&rect,&info.rcWork) && !EqualRect(&rect,&info.rcMonitor)) {
                    UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
                    try { if(target) target.RunAsync(UI::Core::CoreDispatcherPriority::High,[]{ try { instance().prehide_alttab(); } catch(...) {} }); } catch(...) {}
                }
            }
            if(host.cloak_logs_>=200) return; ++host.cloak_logs_;
            wchar_t row[160]{}; swprintf_s(row,L"switcher window %s %ldx%ld t=%.1f\n",event==EVENT_OBJECT_SHOW ? L"shown" : event==EVENT_OBJECT_HIDE ? L"hidden" : event==EVENT_OBJECT_CLOAKED ? L"cloaked" : L"uncloaked",
                rect.right-rect.left,rect.bottom-rect.top,lg_flyout::qms()); lg_flyout::log(row);
        },GetCurrentProcessId(),GetCurrentThreadId(),WINEVENT_OUTOFCONTEXT);
        reached=true;
    }
    // Never act inside the caller: learn() runs in a diagnostics callback and the focus handler
    // in a focus change. Starting a surface there inserts an element, which re-enters the
    // diagnostics callback (it deadlocked this thread once) or disturbs the focus change. The
    // work is queued on this thread's dispatcher instead.
    void seen_later(UI::Xaml::FrameworkElement const& root) {
        if(root.Name()!=L"AltTabRoot" && root.Name()!=L"TaskViewTimelineRoot" && root.Name()!=L"SnapAssistRoot") return;
        UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
        if(!target) return;
        try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[root]{ try { instance().seen(root); } catch(...) {} }); } catch(...) {}
    }
    // An island root seen on this thread, from the locator or from a focus event.
    void seen(UI::Xaml::FrameworkElement const& root) {
        if(root.Name()==L"AltTabRoot") {
            if(auto top=root.XamlRoot()) { top_=winrt::make_weak(top); known=true; }
            ensure_alttab_hook(root);
            if(focus_logs_<80) { ++focus_logs_; HWND w=alttab_window(true); DWORD cloaked{}; if(w) (void)DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
                wchar_t row[160]{}; swprintf_s(row,L"alttab focus: visible=%d cloaked=%lu surface=%d t=%.1f\n",w ? int(IsWindowVisible(w)) : -1,cloaked,int(bool(surface_)),lg_flyout::qms()); lg_flyout::log(row); }
            // The panel takes focus as it is shown: when its window is already up, it opens from
            // here, up to a taskbar tick (17 ms) before the bridge would see it.
            if(known && allowed && !surface_ && !active && !pending) if(const HWND window=alttab_window()) { seen_at=GetTickCount64(); open(window); }
        }
        else if(root.Name()==L"TaskViewTimelineRoot") open_taskview(root);
        else if(root.Name()==L"SnapAssistRoot") {
            snap_root_=winrt::make_weak(root); ensure_snap_hook();
            if(allowed && snap_allowed && !surface_ && !active && !pending) if(const HWND window=snap_window(root)) { seen_at=GetTickCount64(); open(window,lg_flyout::Kind::snapassist); }
        }
    }
    void open_taskview(UI::Xaml::FrameworkElement const& root) {
        Busy guard;
        if(!allowed || taskview_ || taskview_faults_>=3 || GetTickCount64()<blank_until_) return;
        try {
            const HWND window=taskview_window(); if(!window) return;
            refresh(); ensure_device();
            const auto began=GetTickCount64();
            taskview_=std::make_unique<TaskViewSurface>(root,window,device_,[this]{return settings_;});
            active=true; ++taskview_opens_;
            wchar_t row[120]{}; swprintf_s(row,L"taskview surface started open=%u start_cost=%llu ms\n",taskview_opens_,GetTickCount64()-began); lg_flyout::log(row);
            run_timer(dispatch_interval_ms);
        } catch(...) {
            // Focus also moves while Task View is closing; a root that is no longer usable is not a fault.
            bool identity{}; wchar_t row[240]{};
            try { throw; } catch(winrt::hresult_error const& e) { const std::wstring_view m(e.message()); identity=m==L"taskview root identity" || m==L"taskview host" || m==L"taskview viewport" || m==L"taskview parts";
                swprintf_s(row,L"taskview fault start hr=0x%08X reason=%s\n",unsigned(e.code()),e.message().c_str()); }
            catch(...) { swprintf_s(row,L"taskview fault start non-hresult\n"); }
            if(!identity) { if(!lg_live::hdr_refusal()) ++taskview_faults_; lg_flyout::log(row); }
        }
    }
    void open(HWND window,lg_flyout::Kind kind=lg_flyout::Kind::alttab) {
        Busy guard; bool deferred{}; struct Done { bool const& keep; ~Done() { if(!keep) pending=false; } } done{deferred};
        // A panel hidden by prehide_alttab() is the surface's to reveal; without a surface it shows now.
        struct AfterOpen { SwitcherHost& host; bool const& keep; ~AfterOpen() { if(keep) return; if(!host.surface_) host.reveal_prehidden(); else host.prehidden_={}; } } after{*this,deferred};
        const bool bar=kind==lg_flyout::Kind::desktops,snap=kind==lg_flyout::Kind::snapassist;
        try {
            if(snap && allowed && !surface_ && snap_allowed && !snap_showing_failed) {
                if(!IsWindowVisible(window)) { snap_wait(2,L"window not visible"); return; }
                if(GetTickCount64()<blank_until_) { snap_wait(4,L"after a blank surface"); return; }
            }
            // Snap Assist by its own switch and fault count (M5 S5), the others by theirs.
            if(!allowed || surface_ || (snap ? !snap_allowed || snap_showing_failed : faults_>=3) || !IsWindowVisible(window) || GetTickCount64()<blank_until_) return;
            // Never on a panel that is being dismissed (cloaked while still "visible").
            { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) { if(snap) snap_wait(8,L"window cloaked"); return; } }
            // A panel hidden less than 10 ms ago: the surface waits, or its making (about 20 ms
            // on this thread) kept the hiding off the screen that long and the native panel
            // showed (measured 2026-11-18 in two openings of five).
            if(!bar && !snap && prehidden_.get() && lg_flyout::qms()-prehidden_at_<10) { deferred=true; defer_open(window); return; }
            Grid root{nullptr};
            if(bar) {
                // Newest first: the elements the style hook saw, then the grid the locator saw.
                bool alive{};
                for(auto it=bars_.rbegin();it!=bars_.rend() && !root;++it) if(auto element=it->get()) { alive=true; if(element.IsLoaded() && element.XamlRoot()) root=bar_from(element); }
                if(!root) if(auto grid=bar_grid_.get()) { alive=true; if(grid.IsLoaded() && grid.XamlRoot()) root=grid; }
                if(!root) { if(!alive) bar_known=false; return; } // Not built yet, or all gone: the bridge asks again or locates.
            } else if(snap) {
                auto sr=snap_root_.get(); if(!sr) { snap_wait(16,L"no panel root"); return; }
                if(!sr.IsLoaded()) { snap_wait(32,L"panel root not loaded"); return; }
                root=find_snap_grid(sr,16); if(!root) { snap_wait(64,L"panel grid not found"); return; } // laid out a moment later: the bridge asks again
            } else {
                auto top=top_.get(); if(!top) { known=false; return; }
                root=find_root(top.Content(),12); if(!root) return;
            }
            surface_kind_=kind;
            refresh(); std::unique_lock hold(shared.policies_mutex); Policies* policies=shared.policies;
            if(!policies) return;
            ensure_device();
            const auto began=GetTickCount64();
            surface_=std::make_unique<FlyoutSurface>(root,window,kind,[this]{return settings_;},counters_,device_,*cache_,0,*policies);
            hold.unlock(); active=true; ++opens_; first_logged_=false; opened_at_=GetTickCount64();
            if(!bar && !snap) release_built(L"surface made"); // The surface hid the grid under it.
            if(snap) { release_snap(L"under the glass"); // The surface hid the panel's list itself.
                if(const auto since=snap_settling_since.exchange(0)) { wchar_t waited[120]{}; swprintf_s(waited,L"background laid out %llu ms after the first try (%u tries)",GetTickCount64()-since,snap_size_tries.load()); snap_note(waited); } }
            wchar_t row[160]{}; swprintf_s(row,L"%s surface started open=%u start_cost=%llu ms t=%.1f\n",label(),opens_,GetTickCount64()-began,lg_flyout::qms()); lg_flyout::log(row);
            run_timer(dispatch_interval_ms);
        } catch(...) {
            // While the panel is still laying out its bounds are not final: the bridge asks again.
            bool settling{}; wchar_t row[240]{};
            try { throw; } catch(winrt::hresult_error const& e) { const std::wstring_view m(e.message()); settling=m==L"flyout background bounds" || m==L"flyout viewport";
                // Snap Assist's background visual not laid out yet: asked again, for up to snap_settle_ms.
                if(snap && m==L"snapassist capture item size") {
                    const auto now=GetTickCount64(); ULONGLONG since=0;
                    if(snap_settling_since.compare_exchange_strong(since,now)) { since=now; bool stored=false;
                        { std::lock_guard lock(dispatcher_mutex); try { stored=dispatcher && dispatcher.HasThreadAccess(); } catch(...) {} }
                        wchar_t row[120]{}; swprintf_s(row,L"background not laid out yet: asked again (tid=%lu, the host's dispatcher here=%d)",GetCurrentThreadId(),int(stored)); snap_note(row); }
                    settling=now-since<snap_settle_ms;
                    if(settling) retry_snap_soon();
                }
                swprintf_s(row,L"%s fault start hr=0x%08X reason=%s\n",bar ? L"desktops" : snap ? L"snapassist" : L"alttab",unsigned(e.code()),e.message().c_str()); }
            catch(...) { swprintf_s(row,L"switcher fault start non-hresult\n"); }
            if(!settling) {
                // A Snap Assist showing counts one fault, then is left native until its window hides.
                if(!lg_live::hdr_refusal()) { if(snap) { if(!snap_showing_failed.exchange(true)) ++snap_faults; } else ++faults_; }
                else if(snap) snap_showing_failed=true;
                lg_flyout::log(row);
            }
        }
    }
    void tick() {
        Busy guard;
        if(!surface_ && !taskview_) {
            // The device and what the driver keeps for it are most of this surface's memory in
            // Explorer; they go after a few idle seconds and come back at the next showing.
            if(!allowed || GetTickCount64()-idle_since_>=idle_release_ms) release_devices();
            return;
        }
        if(!allowed) { retire(L"session"); retire_taskview(L"session"); release_devices(); return; }
        if(surface_ && surface_kind_==lg_flyout::Kind::snapassist && !snap_allowed) { retire(L"switched off"); release_snap(L"switched off"); }
        refresh();
        if(taskview_) {
            try { taskview_->tick(); }
            catch(lg_session::SuspendSurface const&) { retire_taskview(L"hidden"); }
            catch(...) {
                if(!lg_live::hdr_refusal()) ++taskview_faults_;
                wchar_t row[240]{};
                try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"taskview fault tick hr=0x%08X reason=%s\n",unsigned(e.code()),e.message().c_str()); }
                catch(...) { swprintf_s(row,L"taskview fault tick non-hresult\n"); }
                lg_flyout::log(row); retire_taskview(L"fault");
            }
        }
        if(!surface_) return;
        // A surface that has drawn nothing for 0.8 s is attached to a panel that is not really
        // shown (seen once: started, never laid out, never hidden). It goes, and opening waits.
        if(surface_->presents==0 && GetTickCount64()-opened_at_>800) { retire(L"blank"); blank_until_=GetTickCount64()+3000; return; }
        try { if(surface_kind_==lg_flyout::Kind::snapassist && lg_surfaces::fault_test(lg_surfaces::snapassist)) throw winrt::hresult_error(E_FAIL,L"fault test");
            cache_->poll(); surface_->tick();
            if(!first_logged_ && surface_->presents>0) { first_logged_=true;
                wchar_t row[160]{}; swprintf_s(row,L"%s first present %llu ms after the window was seen t=%.1f\n",label(),GetTickCount64()-seen_at.load(),lg_flyout::qms()); lg_flyout::log(row); } }
        catch(lg_session::SuspendSurface const&) { retire(surface_->moved ? L"moved" : L"hidden"); }
        catch(...) {
            const bool snap=surface_kind_==lg_flyout::Kind::snapassist;
            // As at a start: one fault a showing for Snap Assist, the rest of it native.
            if(!lg_live::hdr_refusal()) { if(snap) { if(!snap_showing_failed.exchange(true)) ++snap_faults; } else ++faults_; }
            else if(snap) snap_showing_failed=true;
            wchar_t row[240]{};
            try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"%s fault tick hr=0x%08X reason=%s\n",label(),unsigned(e.code()),e.message().c_str()); }
            catch(...) { swprintf_s(row,L"alttab fault tick non-hresult\n"); }
            lg_flyout::log(row); retire(L"fault");
            if(snap) release_snap(L"fault"); // its panel shows natively at once
        }
    }
    // Session end: the surface goes, and with it this thread's device and capture cache.
    void end_session() { Busy guard; retire(L"session"); retire_taskview(L"session"); release_devices(); unhook(); faults_=0; taskview_faults_=0;
        if(cloak_hook_) { UnhookWinEvent(cloak_hook_); cloak_hook_=nullptr; } }
    // From the bridge's watch, through the dispatcher: no tick came for limit ms although a surface
    // or the device is held. The timer is replaced and the host ticks once now; when ticks come
    // meanwhile, nothing is done.
    // Seen twice on 2026-11-18 (Alt+Tab opened, then no tick ever came): while the timer was
    // stalled, work sent at normal priority did not run either and Task View would not open, but
    // high-priority work did, and closing the surface from it made the switcher respond again.
    // A third stall in a row therefore closes the surfaces, and none opens for 3 s.
    void revive(ULONGLONG limit) {
        const ULONGLONG now=GetTickCount64(),last=tick_at.load();
        if(!timer_ || !(active || resources) || now-last<limit) return;
        bool enabled{}; try { enabled=timer_.IsEnabled(); } catch(...) {}
        ++streak_;
        if(++stalls_<=40) {
            const HWND window=surface_ ? surface_->host() : nullptr; DWORD cloaked{};
            if(window) (void)DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
            wchar_t row[320]{}; swprintf_s(row,L"switcher timer stalled %llu ms (enabled=%d interval=%u ms, surface=%d presents=%u since open %llu ms, window visible=%d cloaked=%lu, taskview=%d, stall %u, in a row %u)\n",
                now-last,int(enabled),timer_interval.load(),int(bool(surface_)),surface_ ? surface_->presents : 0U,now-opened_at_,window ? int(IsWindowVisible(window)) : -1,cloaked,int(bool(taskview_)),stalls_,streak_); lg_flyout::log(row);
            // Diagnostic: does work at normal priority run meanwhile?
            UI::Core::CoreDispatcher target{nullptr}; { std::lock_guard lock(dispatcher_mutex); target=dispatcher; }
            try { if(target) target.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[seen=now]{ wchar_t probe[120]{}; swprintf_s(probe,L"switcher normal-priority probe ran %llu ms after the stall was seen\n",GetTickCount64()-seen); lg_flyout::log(probe); }); } catch(...) {}
        }
        try { timer_.Stop(); } catch(...) {}
        timer_=nullptr; run_timer(timer_interval.load());
        ULONG64 before{},after{}; QueryThreadCycleTime(GetCurrentThread(),&before);
        if(streak_>=3) { blank_until_=now+3000; retire(L"stalled"); retire_taskview(L"stalled"); }
        else { try { tick(); } catch(...) { lg_crash::note(L"switcher revive",winrt::to_hresult()); } }
        QueryThreadCycleTime(GetCurrentThread(),&after); shared.tick_cycles+=after-before; ++shared.tick_count;
    }
};
class SwitcherBridge final {
    ULONGLONG retry_{},next_{},end_sent_{};
    // Alt+Tab's window: this class, in this process, on another thread than the taskbar's, shown,
    // and exactly its monitor's work area. Task View has the class and thread too but covers the
    // whole monitor. The title ("Task Switching") is not used: it is localized.
    static HWND window() {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; const DWORD thread=GetWindowThreadProcessId(w,&pid);
            if(!thread || thread==GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            RECT rect{}; MONITORINFO info{}; info.cbSize=sizeof(info);
            if(!GetWindowRect(w,&rect) || !GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONULL),&info)) continue;
            if(EqualRect(&rect,&info.rcWork) && !EqualRect(&rect,&info.rcMonitor)) return w;
        }
        return nullptr;
    }
    // Which of Explorer's island windows this is, by its rectangle: Alt+Tab covers its monitor's
    // work area, Task View the monitor, the desktops list the monitor's width in a band. Other
    // windows of the class are not the switcher's: the desktop name shown at every Win+Ctrl+arrow
    // switch is one (211x76 px), and locating for it is what made the crashing connections.
    enum class Shape { other, alttab, taskview, bar, snapassist };
    static Shape shape(HWND w) {
        RECT rect{}; MONITORINFO info{}; info.cbSize=sizeof(info);
        if(!GetWindowRect(w,&rect) || !GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONULL),&info)) return Shape::other;
        if(EqualRect(&rect,&info.rcMonitor)) return Shape::taskview;
        if(EqualRect(&rect,&info.rcWork)) return Shape::alttab;
        if(rect.left==info.rcMonitor.left && rect.right==info.rcMonitor.right && rect.bottom-rect.top<(info.rcWork.bottom-info.rcWork.top)/2) return Shape::bar;
        // Snap Assist (M5 S3): inside the work area, as tall as it, and narrower (the part a snap left).
        if(rect.top==info.rcWork.top && rect.bottom==info.rcWork.bottom && rect.left>=info.rcWork.left && rect.right<=info.rcWork.right && rect.right-rect.left<info.rcWork.right-info.rcWork.left && rect.right-rect.left>=300) return Shape::snapassist;
        return Shape::other;
    }
    // Alt+Tab or Task View shown (and not cloaked) on another thread than the taskbar's. Not the
    // desktops list's band: before first contact a window of another kind could match it.
    static bool switcher_shown() {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; const DWORD thread=GetWindowThreadProcessId(w,&pid);
            if(!thread || thread==GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            if(const Shape s=shape(w); s==Shape::alttab || s==Shape::taskview || s==Shape::snapassist) return true;
        }
        return false;
    }
    // How long a window must have been shown, without a break, before a locator request is made
    // for it; and a session's limits on requests that may find nothing (see tick()).
    static constexpr ULONGLONG locate_shown_ms=400; static constexpr unsigned max_switcher_asks=3,max_bar_locates=2;
    ULONGLONG switcher_since_{}; unsigned switcher_asks_{};
    // The desktops list's window (the Task View button's hover): the class, on the switcher's
    // thread, shown, and neither Alt+Tab's rectangle (the work area) nor Task View's (the monitor).
    static HWND bar_window() {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; const DWORD thread=GetWindowThreadProcessId(w,&pid);
            if(!thread || thread==GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            if(shape(w)==Shape::bar) return w;
        }
        return nullptr;
    }
    ULONGLONG shown_since_{},bar_since_{},hook_retry_{},kick_at_{}; unsigned misses_{},bar_misses_{},bar_locates_{};
    ULONGLONG snap_since_{}; unsigned snap_misses_{},snap_seen_logs_{};
    static HWND snap_window() {
        for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; const DWORD thread=GetWindowThreadProcessId(w,&pid);
            if(!thread || thread==GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            if(shape(w)==Shape::snapassist) return w;
        }
        return nullptr;
    }
    // Diagnostic (2026-11-19): every desktop switch, from Explorer's registry record, with whether
    // Task View was up, to find the switch after which Task View no longer goes to desktop 1.
    std::unique_ptr<lg_layout::DesktopWatch> desk_watch_; int desk_number_{}; unsigned desk_logs_{};
    void watch_desktops() {
        if(!desk_watch_) { try { desk_watch_=std::make_unique<lg_layout::DesktopWatch>(); desk_number_=desk_watch_->current_number(); } catch(...) {} return; }
        if(!desk_watch_->poll() || desk_logs_>=200) return;
        const int now=desk_watch_->current_number(); if(now==desk_number_) return;
        bool taskview{}; for(HWND w=FindWindowExW(nullptr,nullptr,lg_flyout::preview_window_class,nullptr);w;w=FindWindowExW(nullptr,w,lg_flyout::preview_window_class,nullptr)) {
            DWORD pid{}; GetWindowThreadProcessId(w,&pid); DWORD cloaked{};
            if(pid==GetCurrentProcessId() && IsWindowVisible(w) && !(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) && shape(w)==Shape::taskview) taskview=true; }
        ++desk_logs_; wchar_t row[120]{}; swprintf_s(row,L"desktop switch %d -> %d (Task View up=%d)\n",desk_number_,now,int(taskview)); lg_flyout::log(row);
        desk_number_=now;
    }
    static UI::Core::CoreDispatcher dispatcher() { std::lock_guard lock(SwitcherHost::dispatcher_mutex); return SwitcherHost::dispatcher; }
    // The host's timer was seen to stop firing on an idle, responsive switcher thread (2026-11-18
    // 04:05: Alt+Tab's surface was made and never ticked again, so it was neither drawn nor
    // closed, and Alt+Tab stayed wrong until the session ended, while work sent through the
    // dispatcher still ran). While the host holds a surface or the device its ticks are watched
    // here, and when they stop the host is asked through the dispatcher, at high priority (work at
    // normal priority did not run while the timer was stalled), to replace its timer.
    void watch(ULONGLONG now) {
        if(!(SwitcherHost::active || SwitcherHost::resources) || SwitcherHost::busy || now<kick_at_) return;
        const unsigned interval=SwitcherHost::timer_interval.load();
        const ULONGLONG limit=interval<=50 ? 100 : 4ULL*interval,last=SwitcherHost::tick_at.load();
        if(!last || now<last+limit) return;
        auto target=dispatcher(); if(!target) return;
        kick_at_=now+limit;
        try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[limit]{ try { SwitcherHost::instance().revive(limit); } catch(...) { lg_crash::note(L"switcher revive",winrt::to_hresult()); } }); } catch(...) {}
    }
    ULONGLONG snap_switch_at_{};
public:
    // snap_on: Snap Assist's family may run (M5 S5: its switch and its modules); its fault limit is
    // applied here, so a family at its limit gives back as one switched off.
    void tick(bool running,bool diagnostics_released,Settings const& settings,Policies& policies,bool snap_on) {
        { std::lock_guard lock(SwitcherHost::shared.mutex); auto& shared=SwitcherHost::shared;
          shared.style=TaskbarSurface::style; shared.generation=TaskbarSurface::style_generation; shared.settings=settings; }
        if(SwitcherHost::shared.policies!=&policies) { std::lock_guard lock(SwitcherHost::shared.policies_mutex); SwitcherHost::shared.policies=&policies; }
        SwitcherHost::allowed=running;
        SwitcherHost::snap_allowed=running && snap_on && SwitcherHost::snap_faults<SwitcherHost::snap_fault_limit;
        const auto now=GetTickCount64();
        if(running) { watch(now); try { watch_desktops(); } catch(...) {} }
        // Snap Assist's hook follows its switch on the host's thread (the session's end takes it
        // out with the rest): out at once when switched off, back within 2 s when on.
        if(running && SwitcherHost::reached && now>=snap_switch_at_) {
            const bool want=SwitcherHost::snap_allowed;
            if(want!=bool(SwitcherHost::snap_hooked)) { snap_switch_at_=now+(want ? 2000 : 250);
                try { if(auto target=dispatcher()) target.RunAsync(UI::Core::CoreDispatcherPriority::High,[want]{ try { SwitcherHost::instance().snap_switch(want); } catch(...) { lg_crash::note(L"snapassist switch",winrt::to_hresult()); } }); } catch(...) {} }
        }
        if(!running || now<next_) return;
        // First contact with the switcher thread needs one diagnostics connection, made while
        // either panel is shown. After it the host follows focus events on that thread.
        if(!SwitcherHost::reached) {
            // A locator connection is advised to every XAML tree in Explorer until it finds what
            // it was asked for, or 1.5 s. Explorer crashed on 2026-11-20 at 00:19 (the stowed
            // exception in Windows.UI.Xaml.dll at +0x994954, as six times from 11-16 to 11-18)
            // 0.3 s after the third request of a session in which none had reached the switcher:
            // each was made for an Alt+Tab shown only for a tap, whose panel was taken down while
            // the connection was advised. So a request is made only for Alt+Tab or Task View shown
            // without a break for 400 ms; each one that reached nothing makes the next wait longer
            // (30 s, then 2 min), and after three the session makes no more.
            if(!switcher_shown()) { switcher_since_=0; return; }
            if(!switcher_since_) switcher_since_=now;
            if(switcher_asks_>=max_switcher_asks || now-switcher_since_<locate_shown_ms || !diagnostics_released || lg_flyout::registry.busy || now<retry_) return;
            if(lg_flyout::start_locator(L"Alt+Tab or Task View",lg_flyout::Want::switcher)) { ++switcher_asks_; retry_=now+(switcher_asks_==1 ? 30000 : 120000); }
            return;
        }
        if(!SwitcherHost::hooked && now>=hook_retry_) {
            hook_retry_=now+2000;
            try { if(auto target=dispatcher()) target.RunAsync(UI::Core::CoreDispatcherPriority::Normal,[]{ try { SwitcherHost::instance().ensure_hook(); } catch(...) { lg_crash::note(L"switcher hook",winrt::to_hresult()); } }); } catch(...) {}
        }
        if(const HWND bar=bar_window()) {
            if(!bar_since_) { bar_since_=now; SwitcherHost::seen_at=now; }
            if(SwitcherHost::active || SwitcherHost::pending) return;
            if(!SwitcherHost::bar_known) {
                // Its island is located once, while it is shown; a few tries per session at most.
                // As for first contact: shown 400 ms without a break, twice a session at most, the
                // second 30 s after the first (all four of 2026-11-20 02:02, 1.6 s apart, found nothing).
                if(diagnostics_released && !lg_flyout::registry.busy && now>=retry_ && bar_locates_<max_bar_locates && now-bar_since_>=locate_shown_ms
                    && lg_flyout::start_locator(L"the desktops list",lg_flyout::Want::bar)) { ++bar_locates_; retry_=now+30000; }
                return;
            }
            auto target=dispatcher(); if(!target) return;
            SwitcherHost::pending=true; next_=now+std::min<ULONGLONG>(480,15ULL<<std::min(bar_misses_,5U)); ++bar_misses_;
            try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[bar]{ try { SwitcherHost::instance().open(bar,lg_flyout::Kind::desktops); } catch(...) { lg_crash::note(L"desktops open",winrt::to_hresult()); } }); } catch(...) { SwitcherHost::pending=false; }
            return;
        }
        bar_since_=0; bar_misses_=0;
        // Snap Assist (M5 S3): opened as the desktops list is, its root known from the style hook
        // (or the focus event); an open that finds it not laid out yet is asked again, less often.
        if(const HWND snap=snap_window()) {
            if(!snap_since_) { snap_since_=now; SwitcherHost::seen_at=now; snap_shown_at=now;
                if(snap_seen_logs_<40) { ++snap_seen_logs_; wchar_t row[160]{};
                    swprintf_s(row,L"snapassist window seen by the bridge: allowed=%d failed=%d active=%d pending=%d t=%.1f\n",int(bool(SwitcherHost::snap_allowed)),int(bool(SwitcherHost::snap_showing_failed)),int(bool(SwitcherHost::active)),int(bool(SwitcherHost::pending)),lg_flyout::qms());
                    lg_flyout::log(row); } }
            if(!SwitcherHost::snap_allowed || SwitcherHost::snap_showing_failed || SwitcherHost::active || SwitcherHost::pending) return;
            auto target=dispatcher(); if(!target) return;
            SwitcherHost::pending=true; next_=now+std::min<ULONGLONG>(480,15ULL<<std::min(snap_misses_,5U)); ++snap_misses_;
            try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[snap]{ try { SwitcherHost::instance().open(snap,lg_flyout::Kind::snapassist); } catch(...) { lg_crash::note(L"snapassist open",winrt::to_hresult()); } }); } catch(...) { SwitcherHost::pending=false; }
            return;
        }
        if(snap_since_) SwitcherHost::snap_showing_ended(); // its settling time and its one fault are this showing's
        snap_since_=0; snap_misses_=0;
        const HWND shown=window(); if(!shown) { shown_since_=0; misses_=0; return; }
        if(!shown_since_) { shown_since_=now; SwitcherHost::seen_at=now; }
        if(!SwitcherHost::known) return; // The focus event for this showing has not arrived yet.
        if(SwitcherHost::active || SwitcherHost::pending) return;
        auto target=dispatcher(); if(!target) return;
        // An open that does not lead to a surface (the panel is not built yet) is asked again,
        // less often each time.
        SwitcherHost::pending=true; next_=now+std::min<ULONGLONG>(480,15ULL<<std::min(misses_,5U)); ++misses_;
        try { target.RunAsync(UI::Core::CoreDispatcherPriority::High,[shown]{ try { SwitcherHost::instance().open(shown); } catch(...) { lg_crash::note(L"alttab open",winrt::to_hresult()); } }); } catch(...) { SwitcherHost::pending=false; }
    }
    bool idle() const { return !SwitcherHost::active && !SwitcherHost::busy && !SwitcherHost::resources && !SwitcherHost::hooked && !SwitcherHost::alttab_hooked && !SwitcherHost::snap_hooked; }
    // The runtime can go away without a clean stop; the host must not keep its Policies.
    ~SwitcherBridge() { SwitcherHost::allowed=false; SwitcherHost::snap_allowed=false; std::lock_guard lock(SwitcherHost::shared.policies_mutex); SwitcherHost::shared.policies=nullptr; }
    void stop() {
        SwitcherHost::allowed=false; SwitcherHost::snap_allowed=false;
        if(idle()) { std::lock_guard lock(SwitcherHost::shared.policies_mutex); SwitcherHost::shared.policies=nullptr; return; }
        const auto now=GetTickCount64(); if(now<end_sent_) return;
        end_sent_=now+250;
        try { if(auto target=dispatcher()) target.RunAsync(UI::Core::CoreDispatcherPriority::High,[]{ try { SwitcherHost::instance().end_session(); } catch(...) { lg_crash::note(L"switcher end",winrt::to_hresult()); } }); } catch(...) {}
    }
};

}

#ifdef LG_RUNTIME_INPUT_HOOK
#include "admission.hpp" // sha256 and lower, for the switcher's pinned modules
// M4 S6 (docs/m4-s6-switcher-2026-11-22.md): glass behind the keyboard-layout switcher (Win+Space).
// Explorer makes the switcher with a new window ("Input Flyout") on a new thread at every opening,
// and each thread has its own application resources, so neither a locator connection nor a style
// placed from another thread reaches it. An in-context window-event hook, inside Explorer only, runs
// on the thread that makes the switcher's window. It does no XAML work there (Alt+Tab's lesson,
// 2026-11-19): once the thread has its XAML core window it queues the work on that thread's
// dispatcher. That work places an implicit style for ContentControl whose attached property hands
// over the switcher's #FlatContent as its template is applied, before anything of it is drawn:
//   InputSwitcher > ContentControl #FlatContent > ContentPresenter > Grid (the card: AcrylicBrush,
//   radius 8, 12 DIP inside the island) > Grid #OverlayPanel (#40FFFFFF) > the list.
// (The thread holds the switcher's island alone, so the style reaches nothing else.) #FlatContent is
// hidden at once; when the card is loaded a surface is made on that thread (its own device and
// capture, the switcher's window excluded), the card's acrylic is cleared and the content fades in
// with the first glass frame. Without glass 250 ms after the hiding, the native card shows.
namespace lg_input {
namespace UI=winrt::Windows::UI;
using Grid=winrt::Windows::UI::Xaml::Controls::Grid;
inline constexpr wchar_t window_class[]=L"Shell_InputSwitchTopLevelWindow";
inline constexpr wchar_t bridge_class[]=L"Windows.UI.Composition.DesktopWindowContentBridge";
inline std::atomic<bool> allowed{}; inline HWINEVENTHOOK hook{}; inline std::atomic<unsigned> logs{},faults{},opens{},openings{},summaries{};
// The volume OSD's thread (M5 S2, osd_surface.hpp) and what its window's showing calls there.
inline std::atomic<DWORD> osd_thread{}; inline std::atomic<void(*)()> osd_shown{};
inline void note(std::wstring const& what) noexcept {
    if(logs>=400) return; ++logs;
    try { wchar_t row[320]{}; swprintf_s(row,L"input %s tid=%lu t=%.1f\n",what.c_str(),GetCurrentThreadId(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
}
// The step-by-step lines of an opening, only for the first 12 in an Explorer process; after that
// each opening leaves its one summary line (M4 S8: 100 gate openings would pass the 400-line limit).
inline thread_local bool quiet{};
inline void detail(std::wstring const& what) noexcept { if(!quiet) note(what); }
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"%s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"%s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"%s: not an hresult",where); }
    note(row);
}
// The glass behind one switcher, on its thread.
class Surface final {
    HWND top_{},bridge_{}; RECT rect_{}; float scale_{1}; UINT tw_{},th_{};
    Grid card_{nullptr},tint_{nullptr}; UI::Xaml::FrameworkElement content_{nullptr};
    // The tray-opened switcher's footer (HyperlinkButton #Footer, 358.4x48 DIP at the card's bottom):
    // its hover background (its ContentPresenter's) is made a capsule in show_glass, given back on close.
    UI::Xaml::Controls::Control footer_{nullptr}; UI::Xaml::Controls::ContentPresenter footer_back_{nullptr};
    UI::Xaml::Thickness footer_margin_{},footer_padding_{}; UI::Xaml::CornerRadius footer_radius_{}; bool footer_rounded_{};
    UI::Xaml::Media::Brush acrylic_{nullptr}; UI::Xaml::CornerRadius card_radius_{},tint_radius_{}; UI::Xaml::Thickness tint_margin_{},tint_padding_{};
    bool cleared_{},shaped_{},aligned_{},closed_{}; float plane_x_{},plane_y_{};
    lg_live::w::D3D11Device device_; std::unique_ptr<lg_runtime::CaptureItemCache> cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    UI::Xaml::Controls::Border plane_{nullptr}; UI::Composition::SpriteVisual sprite_{nullptr}; UI::Composition::CompositionSurfaceBrush brush_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_; uint64_t applied_style_{}; ULONGLONG started_{}; float light_x_{},light_y_{};
    lg_live::GlassRect glass_rect_{}; // island DIPs
    float gx_{},gy_{},card_x_{},card_y_{}; // the glass's origin from the card's; where the card was last
    // Round preset, while the glass is up: the card's stroke (drawn square once its corners are),
    // its native shadows, and the rows' highlights as capsules; all given back on close.
    UI::Xaml::Thickness card_stroke_{}; bool stroked_{};
    struct Shadowed { UI::Xaml::UIElement element{nullptr}; UI::Xaml::Media::Shadow shadow{nullptr}; }; std::vector<Shadowed> shadows_;
    struct Rounded { UI::Xaml::Controls::Border border{nullptr}; UI::Xaml::Controls::ContentPresenter presenter{nullptr}; UI::Xaml::CornerRadius radius{}; }; std::vector<Rounded> rounded_;
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; if(classic()) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    // The items' backplates (each ListViewItemPresenter's Border children), as the tray flyout's
    // hover rectangles: their box inside the card and their corner radius.
    static void backplates(UI::Xaml::DependencyObject const& at,int depth,std::vector<UI::Xaml::Controls::Border>& out) {
        if(!at || depth<0 || out.size()>=32) return;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        const bool presenter=std::wstring_view(winrt::get_class_name(at)).ends_with(L"ListViewItemPresenter");
        for(int i=0;i<count;++i) { auto child=UI::Xaml::Media::VisualTreeHelper::GetChild(at,i);
            if(presenter) { if(auto b=child.try_as<UI::Xaml::Controls::Border>()) out.push_back(b); continue; }
            backplates(child,depth-1,out); }
    }
    // What the card shows, for the shape: each visible leaf (a text by its letters' width), and each
    // rounded element that does not cover the card (the rows' highlights), in card DIPs with its corner.
    struct Box { float x0,y0,x1,y1,rho; };
    void content(UI::Xaml::DependencyObject const& at,int depth,std::vector<Box>& out,float cw,float ch) const {
        if(!at || depth<0 || out.size()>=200) return;
        auto fe=at.try_as<UI::Xaml::FrameworkElement>();
        if(fe) {
            if(fe.Visibility()!=UI::Xaml::Visibility::Visible || fe.Opacity()<=0.01 || fe==plane_) return;
            const float w=float(fe.ActualWidth()),h=float(fe.ActualHeight());
            const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
            // A panel draws something only with a visible fill or stroke (an empty Grid the size of
            // the list held the Win+Space switcher to radius 25.7).
            auto seen=[](UI::Xaml::Media::Brush const& b){ if(!b || b.Opacity()<=0) return false; if(auto sc=b.try_as<UI::Xaml::Media::SolidColorBrush>()) return sc.Color().A>0; return true; };
            float rho=0; bool panel=false,paints=false;
            if(auto b=at.try_as<UI::Xaml::Controls::Border>()) { panel=true; rho=float(b.CornerRadius().TopLeft); paints=seen(b.Background()) || seen(b.BorderBrush()); }
            else if(auto g=at.try_as<UI::Xaml::Controls::Panel>()) { panel=true; paints=seen(g.Background()); if(auto gr=at.try_as<UI::Xaml::Controls::Grid>()) rho=float(gr.CornerRadius().TopLeft); }
            else if(auto c=at.try_as<UI::Xaml::Controls::ContentPresenter>()) { panel=true; rho=float(c.CornerRadius().TopLeft); paints=seen(c.Background()); }
            // The rows' highlights and their presenters are made capsules with the glass (show_glass).
            const bool row=w>=24 && h>=24 && (std::wstring_view(winrt::get_class_name(at)).ends_with(L"ListViewItemPresenter")
                || [&]{ auto up=UI::Xaml::Media::VisualTreeHelper::GetParent(at); return up && std::wstring_view(winrt::get_class_name(up)).ends_with(L"ListViewItemPresenter"); }());
            if(row) rho=std::min(w,h)/2;
            const bool round=rho>0,covering=w>=cw*0.9F && h>=ch*0.6F;
            const bool drawn=count==0 ? (!panel || paints || round) : round;
            if(w>0 && h>0 && fe!=card_ && fe!=tint_ && !(footer_ && fe==footer_) && !covering && drawn) {
                const auto o=fe.TransformToVisual(card_).TransformPoint({0,0}); float x0=o.X,x1=o.X+w;
                if(auto text=at.try_as<UI::Xaml::Controls::TextBlock>()) {
                    const auto m=text.Margin(); const float used=std::min(w,float(text.DesiredSize().Width-m.Left-m.Right));
                    if(used>0 && used<w) { const auto a=text.TextAlignment(); if(a==UI::Xaml::TextAlignment::Right || a==UI::Xaml::TextAlignment::End) x0=x1-used; else if(a==UI::Xaml::TextAlignment::Center) { x0+=(w-used)/2; x1=x0+used; } else x1=x0+used; }
                }
                out.push_back({x0,o.Y,x1,o.Y+h,round ? std::min(rho,std::min(w,h)/2) : 0.0F});
            }
            for(int i=0;i<count;++i) content(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth-1,out,cw,ch);
            return;
        }
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        for(int i=0;i<count;++i) content(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth-1,out,cw,ch);
    }
    // Whether an element's corner (its own radius rho, ix and iy inside the glass's edges) lies inside
    // the arc of radius R with the clearance; one beyond the corner square on either axis is held
    // by the straight edge.
    static bool fits(float ix,float iy,float rho,float R,float clearance) {
        if(ix>=R || iy>=R) return true;
        rho=std::clamp(rho,0.0F,std::max(0.0F,R-clearance));
        const float cx=ix+rho,cy=iy+rho; if(cx>=R || cy>=R) return true;
        return std::hypot(R-cx,R-cy)<=R-clearance-rho;
    }
    // Round: the card grown evenly into the island's free space (12 DIP round the card, less 1),
    // with the largest radius within the style's at which everything the card shows at its corners
    // stays inside the arc, 6 DIP clear: the rows' highlights, and the title and the footer's link when
    // the switcher is opened from the tray. On 2026-11-22, a capsule around the rows alone left the
    // footer and title outside the glass warp. Classic: the card with its own corner.
    lg_live::GlassRect shape(float cx,float cy,float cw,float ch) {
        const float native=std::max(1.0F,float(card_radius_.TopLeft));
        if(classic()) return {cx,cy,cw,ch,std::min(native,std::min(cw,ch)/2)};
        const auto island=card_.XamlRoot().Size();
        const float margin=std::max(0.0F,std::min({cx,cy,float(island.Width)-(cx+cw),float(island.Height)-(cy+ch)}));
        const float g=std::clamp(margin-1.0F,0.0F,14.0F),W=cw+2*g,H=ch+2*g;
        std::vector<Box> boxes; content(card_,40,boxes,cw,ch);
        constexpr float clearance=6.0F;
        float R=native;
        for(float r=std::min(lg_flyout::style().radius,std::min(W,H)/2);r>native;r-=0.5F) {
            bool all=true;
            for(auto const& b:boxes) {
                const float l=b.x0+g,t=b.y0+g,rr=W-(b.x1+g),bb=H-(b.y1+g);
                if(!fits(l,t,b.rho,r,clearance) || !fits(rr,t,b.rho,r,clearance) || !fits(rr,bb,b.rho,r,clearance) || !fits(l,bb,b.rho,r,clearance)) { all=false; break; }
            }
            if(all) { R=r; break; }
        }
        wchar_t row[160]{}; swprintf_s(row,L"shape from %u elements: grown %.1f, radius %.1f",unsigned(boxes.size()),g,R); detail(row);
        return {cx-g,cy-g,W,H,R};
    }
    // The card's layout, once per card size in a session (structure only, no text).
    static inline std::vector<float> dumped_heights_;
    void dump_at(UI::Xaml::DependencyObject const& at,int depth,unsigned& lines) const {
        if(!at || lines>=90 || depth>16) return;
        auto fe=at.try_as<UI::Xaml::FrameworkElement>(); if(!fe || fe.Visibility()!=UI::Xaml::Visibility::Visible) return;
        const auto o=fe.TransformToVisual(card_).TransformPoint({0,0});
        std::wstring type(winrt::get_class_name(at)); if(const auto dot=type.rfind(L'.');dot!=std::wstring::npos) type=type.substr(dot+1);
        auto brush=[](UI::Xaml::Media::Brush const& b) -> std::wstring { if(!b) return L""; std::wstring t(winrt::get_class_name(b)); if(const auto dot=t.rfind(L'.');dot!=std::wstring::npos) t=t.substr(dot+1);
            if(auto sc=b.try_as<UI::Xaml::Media::SolidColorBrush>()) { const auto c=sc.Color(); wchar_t x[16]; swprintf_s(x,L" #%02X%02X%02X%02X",c.A,c.R,c.G,c.B); t+=x; } return L" bg "+t; };
        float rho=-1; std::wstring bg;
        if(auto b=at.try_as<UI::Xaml::Controls::Border>()) { rho=float(b.CornerRadius().TopLeft); bg=brush(b.Background()); }
        else if(auto g=at.try_as<UI::Xaml::Controls::Grid>()) { rho=float(g.CornerRadius().TopLeft); bg=brush(g.Background()); }
        else if(auto c=at.try_as<UI::Xaml::Controls::ContentPresenter>()) { rho=float(c.CornerRadius().TopLeft); bg=brush(c.Background()); }
        else if(auto ct=at.try_as<UI::Xaml::Controls::Control>()) { rho=float(ct.CornerRadius().TopLeft); bg=brush(ct.Background()); }
        wchar_t row[300]{}; swprintf_s(row,L"  card %.*s%s #%s %.1f,%.1f %.1fx%.1f r%.1f%s",std::min(depth,16)*2,L"                                ",type.c_str(),fe.Name().c_str(),o.X,o.Y,fe.ActualWidth(),fe.ActualHeight(),rho,bg.c_str());
        note(row); ++lines;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        for(int i=0;i<count;++i) dump_at(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth+1,lines);
    }
    void dump() const {
        const float h=float(card_.ActualHeight());
        for(float d:dumped_heights_) if(std::abs(d-h)<0.5F) return;
        if(dumped_heights_.size()>=4) return; dumped_heights_.push_back(h);
        wchar_t head[80]{}; swprintf_s(head,L"card layout at height %.1f:",h); note(head); unsigned lines=0; dump_at(card_,0,lines);
    }
public:
    unsigned presents{};
    HWND top() const { return top_; }
    Surface(Grid card,Grid tint,HWND top,HWND bridge,lg_runtime::Policies& policies):top_(top),bridge_(bridge),card_(std::move(card)),tint_(std::move(tint)) {
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        try {
        demand(card_ && card_.IsLoaded() && card_.XamlRoot(),L"input card");
        content_=card_.XamlRoot().Content().try_as<UI::Xaml::FrameworkElement>(); demand(bool(content_),L"input island content");
        acrylic_=card_.Background(); demand(acrylic_ && std::wstring_view(get_class_name(acrylic_)).ends_with(L"AcrylicBrush"),L"input card material");
        demand(IsWindowVisible(top_) && GetWindowRect(bridge_,&rect_),L"input window");
        const UINT dpi=GetDpiForWindow(bridge_); demand(dpi>0,L"input dpi"); scale_=float(dpi)/96;
        tw_=UINT(rect_.right-rect_.left); th_=UINT(rect_.bottom-rect_.top); demand(tw_>=16 && th_>=16 && tw_<=4096 && th_<=4096,L"input extent");
        const auto at=card_.TransformToVisual(content_).TransformPoint({0,0}); const float cw=float(card_.ActualWidth()),ch=float(card_.ActualHeight());
        demand(cw>=16 && ch>=16,L"input card bounds");
        card_radius_=card_.CornerRadius();
        for(auto const& child:card_.Children()) if(auto c=child.try_as<UI::Xaml::Controls::Control>(); c && c.Name()==L"Footer" && c.Visibility()==UI::Xaml::Visibility::Visible && c.ActualHeight()>0) footer_=c;
        try { dump(); } catch(...) {}
        glass_rect_=shape(at.X,at.Y,cw,ch); gx_=glass_rect_.left-at.X; gy_=glass_rect_.top-at.Y; card_x_=at.X; card_y_=at.Y;
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(bridge_,MONITOR_DEFAULTTONULL),&info),L"input monitor");
        demand(device_.initialize(true),L"input switcher D3D device");
        cache_=std::make_unique<lg_runtime::CaptureItemCache>();
        policy_=policies.acquire(top_);
        source_=std::make_unique<lg_live::MonitorSource>(device_,rect_,false,cache_.get(),0,top_);
        lg_live::OpticalGeometry optical{glass_rect_.left*scale_,glass_rect_.top*scale_,glass_rect_.width*scale_,glass_rect_.height*scale_,scale_,
            float(rect_.left-info.rcMonitor.left)/scale_,float(rect_.top-info.rcMonitor.top)/scale_,float(info.rcMonitor.right-info.rcMonitor.left)/scale_,float(info.rcMonitor.bottom-info.rcMonitor.top)/scale_};
        light_x_=optical.light_origin_x+glass_rect_.left+glass_rect_.width/2; light_y_=optical.light_origin_y+glass_rect_.top+glass_rect_.height/2;
        glass_=std::make_unique<lg_live::OpticalGlass>(device_,tw_,th_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,true);
        applied_style_=lg_flyout::style_generation();
        glass_->set_surfaces({glass_rect_},{});
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=tw_; desc.Height=th_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
        { com_ptr<ID3D11Texture2D> buffer; check_hresult(chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
          com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
          const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero); check_hresult(chain_->Present(0,0)); }
        auto compositor=ElementCompositionPreview::GetElementVisual(card_).Compositor();
        UI::Composition::ICompositionSurface surface{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(chain_.get(),
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        brush_=compositor.CreateSurfaceBrush(surface); brush_.Stretch(UI::Composition::CompositionStretch::None);
        brush_.HorizontalAlignmentRatio(0); brush_.VerticalAlignmentRatio(0);
        // The texture covers the island; the plane sits at the card's origin.
        sprite_=compositor.CreateSpriteVisual(); sprite_.Size({float(tw_),float(th_)}); sprite_.Scale({1/scale_,1/scale_,1});
        sprite_.Offset({-at.X,-at.Y,0}); sprite_.Brush(brush_);
        plane_=UI::Xaml::Controls::Border(); plane_.Name(L"LiquidGlassInputOutput"); plane_.IsHitTestVisible(false);
        Grid::SetRowSpan(plane_,64); Grid::SetColumnSpan(plane_,64);
        ElementCompositionPreview::SetElementChildVisual(plane_,sprite_); card_.Children().InsertAt(0,plane_);
        policy_->exclude();
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
        wchar_t row[220]{}; swprintf_s(row,L"surface made: island %ux%u px at %ld,%ld, card %.1f,%.1f %.1fx%.1f, glass %.1f,%.1f %.1fx%.1f radius %.1f",tw_,th_,rect_.left,rect_.top,
            at.X,at.Y,cw,ch,glass_rect_.left,glass_rect_.top,glass_rect_.width,glass_rect_.height,glass_rect_.radius); detail(row);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    // The first glass frame: the card's acrylic goes, and in the round preset its corner (a Grid
    // with a CornerRadius clips what it holds, the glass too) and its tint goes out to the glass.
    void show_glass() {
        if(cleared_) return;
        card_.Background(UI::Xaml::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0})); cleared_=true;
        if(classic()) return;
        card_.CornerRadius(UI::Xaml::CornerRadius{0,0,0,0});
        try { card_stroke_=card_.BorderThickness(); card_.BorderThickness({0,0,0,0}); stroked_=true; } catch(...) {}
        try { UI::Xaml::DependencyObject at=card_;
            for(int level=0;level<5 && at;++level,at=UI::Xaml::Media::VisualTreeHelper::GetParent(at)) if(auto e=at.try_as<UI::Xaml::UIElement>()) if(auto shadow=e.Shadow()) { shadows_.push_back({e,shadow}); e.Shadow(nullptr); } }
        catch(...) {}
        // Each row's highlight (its presenter's Border children) and the presenter as capsules,
        // as Quick Settings' inner controls are rounded in the round preset.
        try { std::vector<UI::Xaml::Controls::Border> found; backplates(card_,20,found);
            for(auto const& b:found) {
                const double w=b.ActualWidth(),h=b.ActualHeight(); if(w<24 || h<24) continue; // not the selection's accent mark
                const double r=std::min(w,h)/2; rounded_.push_back({b,nullptr,b.CornerRadius()}); b.CornerRadius({r,r,r,r});
                if(auto p=UI::Xaml::Media::VisualTreeHelper::GetParent(b).try_as<UI::Xaml::Controls::ContentPresenter>()) {
                    bool known=false; for(auto const& x:rounded_) known=known || x.presenter==p;
                    if(!known) { const double pr=std::min(p.ActualWidth(),p.ActualHeight())/2; rounded_.push_back({nullptr,p,p.CornerRadius()}); p.CornerRadius({pr,pr,pr,pr}); } }
            } } catch(...) { fault(L"rows"); }
        // The footer's hover background as a capsule, like the rows' highlights: 4 DIP inside the
        // footer's sides and 2.4 inside its top and bottom (as far as its padding goes, so its layout
        // keeps its size), its sides moved in until both ends lie inside the glass's arc 6 DIP clear,
        // and the link kept 12 DIP inside it, as the rows' icons are. The footer hover shape
        // needed adjustment (2026-11-22): bottom corners concentric with the glass (58.2)
        // on a 48 DIP high footer were cut down to its height, and its top corners were square.
        if(footer_) try {
            namespace M=UI::Xaml::Media;
            auto p=M::VisualTreeHelper::GetChildrenCount(footer_)>0 ? M::VisualTreeHelper::GetChild(footer_,0).try_as<UI::Xaml::Controls::ContentPresenter>() : nullptr;
            if(p && std::abs(p.ActualWidth()-footer_.ActualWidth())<0.5 && std::abs(p.ActualHeight()-footer_.ActualHeight())<0.5 && p.ActualHeight()>=24) {
                const auto o=p.TransformToVisual(card_).TransformPoint({0,0});
                const float W=glass_rect_.width,H=glass_rect_.height,R=glass_rect_.radius,fw=float(p.ActualWidth()),fh=float(p.ActualHeight());
                const float l=o.X-gx_,t=o.Y-gy_,r=W-(l+fw),b=H-(t+fh);
                const auto m0=p.Margin(),p0=p.Padding();
                const float v=std::clamp(std::min(float(p0.Top),float(p0.Bottom)),0.0F,2.4F),rho=(fh-2*v)/2;
                constexpr float clearance=6.0F,inner=12.0F;
                auto side=[&](float edge){ float s=edge+4.0F; while(s<edge+fw/4 && !(fits(s,t+v,rho,R,clearance) && fits(s,b+v,rho,R,clearance))) s+=0.5F; return s-edge; };
                const float ml=side(l),mr=side(r);
                footer_back_=p; footer_margin_=m0; footer_padding_=p0; footer_radius_=p.CornerRadius();
                p.Margin({m0.Left+ml,m0.Top+v,m0.Right+mr,m0.Bottom+v});
                p.Padding({std::max(double(inner),p0.Left-ml),p0.Top-v,std::max(0.0,p0.Right-mr),p0.Bottom-v});
                p.CornerRadius({rho,rho,rho,rho}); footer_rounded_=true;
                wchar_t row[200]{}; swprintf_s(row,L"footer hover: capsule %.1fx%.1f radius %.1f, %.1f and %.1f in from its sides (padding was %.1f,%.1f,%.1f,%.1f)",
                    fw-ml-mr,fh-2*v,rho,ml,mr,p0.Left,p0.Top,p0.Right,p0.Bottom); detail(row);
            }
        } catch(...) { fault(L"footer"); }
        if(!tint_) return;
        try {
            // From the card: the glass keeps its place on the card while the switcher animates in.
            const auto at=tint_.TransformToVisual(card_).TransformPoint({0,0});
            const float dl=at.X-gx_,dt=at.Y-gy_,dr=gx_+glass_rect_.width-(at.X+float(tint_.ActualWidth())),db=gy_+glass_rect_.height-(at.Y+float(tint_.ActualHeight()));
            if(dl<0 || dt<0 || dr<0 || db<0) { wchar_t row[160]{}; swprintf_s(row,L"tint outside the glass (%.1f,%.1f,%.1f,%.1f): left as it is",dl,dt,dr,db); note(row); return; }
            tint_margin_=tint_.Margin(); tint_padding_=tint_.Padding(); tint_radius_=tint_.CornerRadius();
            tint_.Margin({tint_margin_.Left-dl,tint_margin_.Top-dt,tint_margin_.Right-dr,tint_margin_.Bottom-db});
            tint_.Padding({tint_padding_.Left+dl,tint_padding_.Top+dt,tint_padding_.Right+dr,tint_padding_.Bottom+db});
            const double R=glass_rect_.radius; tint_.CornerRadius(UI::Xaml::CornerRadius{R,R,R,R}); shaped_=true;
        } catch(...) { fault(L"tint"); }
    }
    // gone: the switcher went (the caller closes); moved: its island has another size or place (the
    // caller makes the surface again).
    enum class Tick { ok, gone, moved };
    Tick tick(lg_runtime::Settings const& config) {
        using lg_live::demand;
        if(!IsWindowVisible(top_) || !card_.IsLoaded()) return Tick::gone;
        { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(top_,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return Tick::gone; }
        RECT now{}; if(!GetWindowRect(bridge_,&now)) return Tick::gone;
        // The island jitters by a pixel while the switcher animates in: only a real change counts
        // (the backdrop is then a pixel off for that moment).
        if(std::abs(now.left-rect_.left)>2 || std::abs(now.top-rect_.top)>2 || std::abs(now.right-rect_.right)>2 || std::abs(now.bottom-rect_.bottom)>2) { wchar_t row[160]{}; swprintf_s(row,L"island moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld",rect_.left,rect_.top,rect_.right-rect_.left,rect_.bottom-rect_.top,now.left,now.top,now.right-now.left,now.bottom-now.top); note(row); return Tick::moved; }
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        demand(source_->frozen() || policy_->active(),L"input capture policy changed");
        if(plane_.ActualWidth()>0) {
            const auto at=plane_.TransformToVisual(content_).TransformPoint({0,0});
            if(!aligned_ || at.X!=plane_x_ || at.Y!=plane_y_) { plane_x_=at.X; plane_y_=at.Y; sprite_.Offset({-at.X,-at.Y,0}); aligned_=true; }
        }
        if(!aligned_) return Tick::ok;
        // The glass follows the card (the switcher's entrance moves it by a DIP or so).
        { const auto at=card_.TransformToVisual(content_).TransformPoint({0,0});
          if(std::abs(at.X-card_x_)>0.05F || std::abs(at.Y-card_y_)>0.05F) { card_x_=at.X; card_y_=at.Y; glass_rect_.left=at.X+gx_; glass_rect_.top=at.Y+gy_; glass_->set_surfaces({glass_rect_},{}); } }
        cache_->poll(); (void)source_->poll();
        if(source_->accepted<=2) return Tick::ok;
        // Still backdrop (see TaskbarSurface): the clean picture is kept and the switcher becomes
        // capture-visible (a remote viewer sees it).
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); demand(policy_->restore(),L"input still backdrop could not lift the capture exclusion");
        }
        if(!pacer_.accept(lg_live::clock_ticks(),config.frames_per_second,source_->accepted,source_->timestamp())) return Tick::ok;
        if(applied_style_!=lg_flyout::style_generation()) { glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation(); }
        glass_->render(source_->texture(),{},float(GetTickCount64()-started_)/1000);
        if(glass_->present(chain_.get(),0,th_)) { ++presents; if(presents==1) show_glass(); }
        return Tick::ok;
    }
    bool close() noexcept {
        if(closed_) return true; bool ok=true;
        try { if(shaped_ && tint_) { tint_.Margin(tint_margin_); tint_.Padding(tint_padding_); tint_.CornerRadius(tint_radius_); } shaped_=false; } catch(...) { ok=false; }
        try { if(cleared_ && card_) { card_.Background(acrylic_); card_.CornerRadius(card_radius_); } cleared_=false; } catch(...) { ok=false; }
        try { if(stroked_ && card_) card_.BorderThickness(card_stroke_); stroked_=false; } catch(...) { ok=false; }
        for(auto it=shadows_.rbegin();it!=shadows_.rend();++it) { try { if(!it->element.Shadow()) it->element.Shadow(it->shadow); } catch(...) { ok=false; } } shadows_.clear();
        for(auto const& x:rounded_) { try { if(x.border) x.border.CornerRadius(x.radius); else if(x.presenter) x.presenter.CornerRadius(x.radius); } catch(...) {} } rounded_.clear();
        try { if(footer_rounded_ && footer_back_) { footer_back_.Margin(footer_margin_); footer_back_.Padding(footer_padding_); footer_back_.CornerRadius(footer_radius_); } footer_rounded_=false; } catch(...) { ok=false; }
        if(policy_ && !policy_->restore()) ok=false;
        try { if(source_) source_->stop(); source_.reset(); } catch(...) { ok=false; }
        try { if(plane_) { unsigned index{}; if(card_ && card_.Children().IndexOf(plane_,index)) card_.Children().RemoveAt(index);
                UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(plane_,nullptr); } } catch(...) { ok=false; }
        try {
            if(sprite_) { sprite_.Brush(nullptr); sprite_.Close(); sprite_=nullptr; }
            if(brush_) { brush_.Surface(nullptr); brush_.Close(); brush_=nullptr; }
            plane_=nullptr; glass_.reset(); chain_=nullptr;
            if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); }
            cache_.reset(); device_.shutdown(); policy_.reset();
        } catch(...) { ok=false; }
        closed_=true; return ok;
    }
    ~Surface() { close(); }
};
// One switcher thread's state: made by the hook, freed when its switcher closes (never by the
// thread's end, which comes after XAML has gone).
struct Here {
    HWND top{}; bool queued{},prepared{},gave_up{}; unsigned handovers{},restarts{};
    lg_style::GlassStyle style{}; uint64_t generation{}; lg_runtime::Settings settings{};
    winrt::weak_ref<UI::Xaml::FrameworkElement> flat; UI::Composition::Visual hidden{nullptr}; ULONGLONG hidden_at{},made_at{};
    std::unique_ptr<Surface> surface; UI::Xaml::DispatcherTimer timer{nullptr};
    // For the opening's summary line: its number in this Explorer, when its glass showed, presents
    // over its surfaces, and why it went native.
    unsigned ordinal{},presents{}; double glass_ms{-1}; wchar_t const* native_why{}; bool summarized{};
    void refresh() { std::lock_guard lock(lg_runtime::SwitcherHost::shared.mutex); auto const& s=lg_runtime::SwitcherHost::shared; style=s.style; generation=s.generation; settings=s.settings; }
};
inline thread_local Here* here{};
inline UI::Xaml::DependencyProperty const& property();
inline bool modules_as_admitted();
inline void reveal(bool fade) noexcept {
    if(!here || !here->hidden) return;
    try { here->hidden.IsVisible(true);
        if(fade) { auto a=here->hidden.Compositor().CreateScalarKeyFrameAnimation(); a.InsertKeyFrame(0,0); a.InsertKeyFrame(1,1); a.Duration(std::chrono::milliseconds(110)); here->hidden.StartAnimation(L"Opacity",a); } }
    catch(...) { try { here->hidden.IsVisible(true); } catch(...) {} }
    here->hidden=nullptr;
}
inline void finish(wchar_t const* why) noexcept {
    if(!here) return;
    if(here->surface) { const unsigned presents=here->surface->presents; here->presents+=presents; (void)here->surface->close(); here->surface.reset(); wchar_t row[120]{}; swprintf_s(row,L"surface closed (%s) presents=%u",why,presents); detail(row); }
    reveal(false);
    try { if(here->timer) here->timer.Stop(); } catch(...) {}
}
// One line per opening, when its content unloads: glass (and when) or native (and why).
inline void summarize() noexcept {
    if(!here || here->summarized) return; here->summarized=true;
    if(summaries>=3000) return; ++summaries;
    try { wchar_t row[200]{};
        if(here->glass_ms>=0) swprintf_s(row,L"input opening %u: glass %.1f ms after the window was made, presents %u, rebuilds %u\n",here->ordinal,here->glass_ms,here->presents,here->restarts);
        else swprintf_s(row,L"input opening %u: native (%s), presents %u\n",here->ordinal,here->native_why ? here->native_why : L"no glass",here->presents);
        lg_flyout::log(row); } catch(...) {}
}
inline void open() {
    if(!here || here->surface || here->gave_up || !allowed || faults>=5) return;
    auto flat=here->flat.get(); if(!flat || !flat.IsLoaded()) return;
    try {
        // #FlatContent > ContentPresenter > Grid (the card) > Grid #OverlayPanel.
        Grid card{nullptr},tint{nullptr};
        if(UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(flat)>0) if(auto presenter=UI::Xaml::Media::VisualTreeHelper::GetChild(flat,0)) {
            if(UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(presenter)>0) card=UI::Xaml::Media::VisualTreeHelper::GetChild(presenter,0).try_as<Grid>(); }
        lg_live::demand(bool(card),L"input card identity");
        for(auto const& child:card.Children()) if(auto g=child.try_as<Grid>(); g && g.Name()==L"OverlayPanel") tint=g;
        const HWND top=here->top; DWORD pid{}; lg_live::demand(top && IsWindow(top) && GetWindowThreadProcessId(top,&pid)==GetCurrentThreadId(),L"input window identity");
        HWND bridge=FindWindowExW(top,nullptr,bridge_class,nullptr); lg_live::demand(bridge!=nullptr,L"input island window");
        // Only once the island's window has the island's size: the switcher grows its island after
        // it is loaded (384x138 to 384x145 DIP) and Explorer then sizes the window to it.
        { RECT r{}; GetWindowRect(bridge,&r); const auto size=flat.XamlRoot().Size(); const float sc=float(GetDpiForWindow(bridge))/96;
          if(std::abs(size.Width*sc-float(r.right-r.left))>1.5F || std::abs(size.Height*sc-float(r.bottom-r.top))>1.5F) return; }
        here->refresh(); lg_flyout::style_override=&here->style; lg_flyout::generation_override=&here->generation;
        if(!here->settings.enabled || !here->settings.capture_consent || !here->settings.valid()) { here->native_why=L"glass off"; here->gave_up=true; reveal(false); return; }
        std::unique_lock hold(lg_runtime::SwitcherHost::shared.policies_mutex); auto* policies=lg_runtime::SwitcherHost::shared.policies; if(!policies) { here->native_why=L"no session"; here->gave_up=true; reveal(false); return; }
        const auto began=lg_flyout::qms();
        here->surface=std::make_unique<Surface>(card,tint,top,bridge,*policies);
        hold.unlock(); ++opens;
        wchar_t row[160]{}; swprintf_s(row,L"surface %u started in %.1f ms, %.1f ms after the window was made",opens.load(),lg_flyout::qms()-began,lg_flyout::qms()-double(here->made_at)); detail(row);
    } catch(...) { fault(L"surface start"); here->native_why=L"surface start fault"; here->gave_up=true; reveal(false); }
}
inline void tick() {
    if(!here) return;
    if(!allowed) { finish(L"session"); return; }
    if(here->surface) {
        try { here->refresh(); const auto result=here->surface->tick(here->settings);
              if(result==Surface::Tick::gone) { finish(L"hidden"); return; }
              if(result==Surface::Tick::moved) {
                  // Made again, with the content hidden meanwhile (it shows with the glass, or
                  // natively after the limit below): closing gives the card its acrylic back.
                  if(!here->hidden) if(auto flat=here->flat.get()) { try { auto v=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(flat); v.StopAnimation(L"Opacity"); v.IsVisible(false); here->hidden=v; here->hidden_at=GetTickCount64(); } catch(...) {} }
                  here->presents+=here->surface->presents; (void)here->surface->close(); here->surface.reset();
                  if(++here->restarts>5) { note(L"moved too often: native"); if(here->glass_ms<0) here->native_why=L"moved too often"; here->gave_up=true; reveal(false); }
                  return; }
              if(here->surface->presents>0 && here->hidden) { reveal(true); if(here->glass_ms<0) here->glass_ms=lg_flyout::qms()-double(here->made_at);
                  wchar_t row[120]{}; swprintf_s(row,L"glass shown %.1f ms after the window was made",lg_flyout::qms()-double(here->made_at)); detail(row); } }
        catch(...) { fault(L"surface tick"); finish(L"fault"); if(here->glass_ms<0) here->native_why=L"fault"; here->gave_up=true; }
        return;
    }
    // No glass 300 ms after the hiding: the native card shows.
    if(here->hidden && GetTickCount64()-here->hidden_at>=300) { note(L"no glass in 300 ms: native"); here->native_why=L"no glass in 300 ms"; here->gave_up=true; reveal(false); return; }
    try { open(); } catch(...) {}
}
inline void ensure_timer() {
    if(!here || here->timer) { if(here && here->timer) try { if(!here->timer.IsEnabled()) here->timer.Start(); } catch(...) {} return; }
    here->timer=UI::Xaml::DispatcherTimer(); here->timer.Interval(std::chrono::milliseconds(lg_runtime::dispatch_interval_ms));
    here->timer.Tick([](auto const&,auto const&) { try { tick(); } catch(...) {} }); here->timer.Start();
}
// The style's property callback, inside XAML's making of a ContentControl on a switcher thread.
// Only the switcher's #FlatContent, not yet loaded, is taken: hidden (nothing else is done here),
// and opened when it is loaded.
inline void caught(UI::Xaml::DependencyObject const& object) {
    if(!here || !allowed) return;
    auto fe=object.try_as<UI::Xaml::FrameworkElement>(); if(!fe || fe.Name()!=L"FlatContent" || fe.IsLoaded() || here->flat.get()) return;
    ++here->handovers; here->flat=winrt::make_weak(fe);
    try { auto visual=UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(fe); visual.IsVisible(false); here->hidden=visual; here->hidden_at=GetTickCount64(); } catch(...) { note(L"hiding failed"); return; }
    wchar_t row[120]{}; swprintf_s(row,L"switcher handed over and hidden %.1f ms after the window was made",lg_flyout::qms()-double(here->made_at)); detail(row);
    fe.Loaded([](auto const&,auto const&) { try { auto target=UI::Core::CoreWindow::GetForCurrentThread().Dispatcher();
        target.RunAsync(UI::Core::CoreDispatcherPriority::High,[]{ try { open(); } catch(...) {} }); } catch(...) { try { open(); } catch(...) {} } });
    fe.Unloaded([](auto const&,auto const&) { try { finish(L"unloaded"); } catch(...) {} summarize(); });
    try { ensure_timer(); } catch(...) {}
}
inline UI::Xaml::DependencyProperty const& property() {
    thread_local UI::Xaml::DependencyProperty p{nullptr};
    if(!p) p=UI::Xaml::DependencyProperty::RegisterAttached(winrt::hstring(L"LiquidGlassInput"+std::to_wstring(GetCurrentThreadId())),UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},
        UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
        UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { caught(object); } catch(...) {} })));
    return p;
}
// On the switcher thread, from its dispatcher: the style for ContentControl in this thread's
// application resources (never over one it has; one under it becomes the base).
inline void prepare() noexcept {
    if(!here || here->prepared || !allowed) return;
    here->prepared=true;
    try {
        if(!modules_as_admitted()) { note(L"style not placed: a pinned module loaded from another place"); return; }
        auto resources=UI::Xaml::Application::Current().Resources();
        const UI::Xaml::Interop::TypeName type{L"Windows.UI.Xaml.Controls.ContentControl",UI::Xaml::Interop::TypeKind::Metadata}; const auto key=winrt::box_value(type);
        if(resources.HasKey(key)) { note(L"style not placed: ContentControl has one here"); return; }
        UI::Xaml::Style style(type); UI::Xaml::Style base{nullptr}; try { base=resources.Lookup(key).try_as<UI::Xaml::Style>(); } catch(...) {}
        if(base) style.BasedOn(base);
        style.Setters().Append(UI::Xaml::Setter(property(),winrt::box_value(true)));
        resources.Insert(key,style);
        wchar_t row[120]{}; swprintf_s(row,L"style placed %.1f ms after the window was made%s",lg_flyout::qms()-double(here->made_at),base ? L" (based)" : L""); detail(row);
    } catch(...) { fault(L"style"); }
}
// In context, on the thread that makes or shows a window in Explorer: nothing but a class check
// and, on a switcher's thread, a queued call once its XAML core window exists.
inline void CALLBACK on_event(HWINEVENTHOOK,DWORD event,HWND w,LONG object,LONG child,DWORD,DWORD) noexcept {
    try {
        if(object!=OBJID_WINDOW || child!=CHILDID_SELF || !w || !allowed) return;
        // The volume OSD's window shown on its thread: its host works now, from its dispatcher.
        if(event==EVENT_OBJECT_SHOW && osd_thread.load()==GetCurrentThreadId()) { if(auto f=osd_shown.load()) f(); return; }
        if(event==EVENT_OBJECT_CREATE) {
            wchar_t cls[48]{}; if(!GetClassNameW(w,cls,48)) return;
            if(wcscmp(cls,window_class)==0) { if(!here) here=new Here{}; here->top=w; here->made_at=ULONGLONG(lg_flyout::qms());
                here->ordinal=++openings; quiet=here->ordinal>12; here->presents=0; here->glass_ms=-1; here->native_why=nullptr; here->summarized=false; return; }
        }
        if(!here || here->queued) return;
        auto core=UI::Core::CoreWindow::GetForCurrentThread(); if(!core) return;
        here->queued=true;
        core.Dispatcher().RunAsync(UI::Core::CoreDispatcherPriority::High,[]{ prepare(); });
    } catch(...) {}
}
// The switcher's own modules, pinned as the shell glass pins Start's (M4 S7). Read 2026-11-22 on
// Windows 22631.6060, whose revision the taskbar's admission already pins:
// - InputSwitch.dll (System32, 10.0.22621.4741) makes the switcher's window;
// - TextInputCommon.dll and TextInput.dll (MicrosoftWindows.Client.CBS 2125.9800, which updates
//   apart from Windows' revision) hold the InputSwitcher control and its template (#FlatContent).
// Each is hashed where Explorer has it loaded, or where it would load it from, on a thread of its
// own once per Explorer process (TextInput.dll is 11 MB). The hook goes in only when all three
// match; otherwise the switcher stays native for this Explorer.
struct Pin { wchar_t const* name; bool system; char const* sha256; };
inline constexpr Pin pins[]{
    {L"InputSwitch.dll",true,"1a1d3258da9548ec667fbb64e2d9b5d7403f1de4a61746f69d2d35417f5b4c25"},
    {L"TextInputCommon.dll",false,"61bf45f62dd5c7aa636550054c866846e879d8779bcaec1e605a8efccef0a870"},
    {L"TextInput.dll",false,"1661d2d988ecce7a1e0cf44a45a3eecddf9be0ba0ac018bf8a5dfd28ed883508"}};
enum Admission : int { unchecked, checking, admitted, refused };
inline std::atomic<int> admission{unchecked};
inline std::wstring admitted_paths[std::size(pins)];
inline std::wstring module_path(wchar_t const* name) {
    wchar_t path[MAX_PATH]{};
    if(HMODULE m=GetModuleHandleW(name)) { const DWORD n=GetModuleFileNameW(m,path,MAX_PATH); return n>0 && n<MAX_PATH ? std::wstring(path,n) : std::wstring{}; }
    return {};
}
// A missing module refuses the switcher; a hash other than the validated one (22631.6060's) is written down only
// (2026-12-03, the 24H2 adaptation: a monthly update no longer turns it off; the switcher checks its template as it
// starts and stays native where that is not there).
inline void admit_modules() noexcept {
    const auto began=lg_flyout::qms(); std::wstring why,unvalidated;
    try {
        for(size_t i=0;i<std::size(pins) && why.empty();++i) {
            auto path=module_path(pins[i].name);
            if(path.empty()) { wchar_t folder[MAX_PATH]{}; const UINT n=pins[i].system ? GetSystemDirectoryW(folder,MAX_PATH) : GetWindowsDirectoryW(folder,MAX_PATH);
                if(!n || n>=MAX_PATH) { why=L"no system folder"; break; }
                path=std::wstring(folder,n)+(pins[i].system ? L"\\" : L"\\SystemApps\\MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\")+pins[i].name; }
            if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES) { why=std::wstring(pins[i].name)+L" not found"; break; }
#ifdef LG_RUNTIME_INPUT_ADMISSION_TEST
            if(i==0) { why=std::wstring(pins[i].name)+L" changed since validation (test)"; break; }
#endif
            if(!lg_runtime::admission_probe && lg_runtime::sha256(path.c_str())!=pins[i].sha256) unvalidated+=std::wstring(unvalidated.empty() ? L"" : L", ")+pins[i].name;
            admitted_paths[i]=lg_runtime::lower(path);
        }
    } catch(std::exception const& e) { why=L"unreadable: "+std::wstring(e.what(),e.what()+std::strlen(e.what())); } catch(...) { why=L"unreadable"; }
    wchar_t row[400]{};
    if(why.empty()) swprintf_s(row,L"input modules admitted in %.0f ms%s%s\n",lg_flyout::qms()-began,unvalidated.empty() ? L"" : L"; not the validated image (an update since): ",unvalidated.c_str());
    else swprintf_s(row,L"input modules refused (%s): the switcher stays native\n",why.c_str());
    lg_flyout::log(row); admission=why.empty() ? admitted : refused;
}
// On a switcher's thread: a pinned module that Explorer loaded from another place than the one
// admitted is refused (one not loaded yet loads from there).
inline bool modules_as_admitted() {
    for(size_t i=0;i<std::size(pins);++i) { const auto path=module_path(pins[i].name); if(!path.empty() && lg_runtime::lower(path)!=admitted_paths[i]) return false; }
    return true;
}
// The taskbar thread: the hook while the session runs.
inline void tick(bool running) {
    allowed=running;
    if(!running || hook) return;
    if(int expected=unchecked;admission.compare_exchange_strong(expected,checking)) {
        try { std::thread([]{ admit_modules(); }).detach(); } catch(...) { admission=refused; lg_flyout::log(L"input modules not checked: the switcher stays native\n"); }
    }
    if(admission!=admitted) return;
    HMODULE self{}; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&on_event),&self);
    hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,self,on_event,GetCurrentProcessId(),0,WINEVENT_INCONTEXT|WINEVENT_SKIPOWNTHREAD);
    wchar_t row[120]{}; swprintf_s(row,hook ? L"input hook in place\n" : L"input hook refused: %lu\n",GetLastError()); lg_flyout::log(row);
}
inline void stop() noexcept { allowed=false; if(hook) { UnhookWinEvent(hook); hook=nullptr; lg_flyout::log(L"input hook removed\n"); } }
}
#endif
