// Shared runtime output path. Native discovery must first validate RootBinding;
// owned integration tests supply their own explicit HWND/root/background tuple.
#pragma once
#include "tick_census.hpp"
#if defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_CREDIT_NATIVE)
#include "credit_live.hpp"
#endif
// Quiet drawing (2026-12-06): the production taskbar draws only when its picture would change (content_check.hpp), and
// its ticks need not come on every display frame while nothing changes (Runtime::wants_frames). Test and comparison
// builds keep drawing every new capture frame.
#if !defined(LG_RUNTIME_CLASSIC_GLASS) && !defined(LG_RUNTIME_OWNED_TEST) && !defined(LG_RUNTIME_PROFILE) && !defined(LG_RUNTIME_HIGH_REFRESH)     && !defined(LG_RUNTIME_CREDIT_LIVE) && !defined(LG_RUNTIME_CREDIT_NATIVE) && !defined(LG_RUNTIME_PENDING_FRAME)     && !defined(LG_RUNTIME_DRAWING_ABLATION) && !defined(LG_RUNTIME_STATIC_SOURCE_ABLATION) && !defined(LG_RUNTIME_NO_QUIET)
#define LG_RUNTIME_QUIET 1
#include "content_check.hpp"
#endif
#include "session_policy.hpp"
#include "capture_policy.hpp"
#include "live_glass_pipeline.hpp"
#ifndef LG_RUNTIME_CLASSIC_GLASS
#include "optical_glass.hpp"
#endif
#ifdef LG_RUNTIME_TREE_DUMP
#include "tree_dump.hpp"
#endif
#ifndef LG_RUNTIME_CLASSIC_GLASS
#include "taskbar_layout.hpp"
#endif
#if !defined(LG_RUNTIME_DUAL_DISPLAY) && !defined(LG_RUNTIME_OWNED_TEST)
#include "source_descriptor.hpp"
#ifdef LG_RUNTIME_DRAWING_ABLATION
#include "drawing_ablation_counters.hpp"
#endif
#endif
#ifdef LG_RUNTIME_STATIC_SOURCE_ABLATION
#include "static_source_ablation.hpp"
#endif
#include "background_visibility_lease.hpp"
#include "foreground_clip_lease.hpp"
#if defined(LG_RUNTIME_CAPTURE_VISIBLE) && !defined(LG_RUNTIME_STATIC_SOURCE_ABLATION)
#error Capture-visible review requires the synthetic static source
#endif
#include "taskbar_environment.hpp"
#include "liquid_glass/taskbar/surface_model.hpp"
#include "liquid_glass/taskbar/frame_pacer.hpp"
#include <windows.ui.composition.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <d3d11sdklayers.h>
#include <dwmapi.h>
#include <chrono>
#include <atomic>
#include <memory>
#ifdef LG_RUNTIME_PROFILE
#include "runtime_timing.hpp"
#endif
#ifdef LG_RUNTIME_OWNED_TEST
#include <cstdio>
#ifdef LG_RUNTIME_PROFILE
#include "pacing_replay.hpp"
#endif
#endif

namespace lg_runtime {
namespace UI=winrt::Windows::UI;
using Grid=UI::Xaml::Controls::Grid;
using Element=UI::Xaml::UIElement;
struct RootBinding {
    Grid root{nullptr}; HWND host{}; std::vector<Element> backgrounds;
    unsigned insertion{1}; HWND source_child{};
    std::function<bool()> environment_allowed{};
    std::function<Visibility()> visibility{};
    // Native only: clip the XAML root content to the glass capsule.
    bool clip_foreground{};
};
#ifdef LG_RUNTIME_AUTO_HIDE
inline std::function<Visibility()> native_reveal(Grid root,HWND host,HWND child,RECT expanded,HMONITOR monitor,UINT dpi) {
    return [=]() -> Visibility {
        RECT bar{}; MONITORINFO info{}; info.cbSize=sizeof(info);
        if(!IsWindow(host) || !GetWindowRect(host,&bar) || GetDpiForWindow(host)!=dpi
            || MonitorFromWindow(host,MONITOR_DEFAULTTONEAREST)!=monitor || !GetMonitorInfoW(monitor,&info)
            || expanded.left!=info.rcMonitor.left || expanded.right!=info.rcMonitor.right || expanded.bottom!=info.rcMonitor.bottom
            || bar.left!=expanded.left || bar.right!=expanded.right || bar.bottom-bar.top!=expanded.bottom-expanded.top)
            return Visibility::invalid;
        const bool automatic=!fixed_taskbar_mode();
        if(!EqualRect(&bar,&expanded) || !IsWindowVisible(host) || !root.IsLoaded()) {
            return automatic && bar.top>=expanded.top && bar.top<=expanded.bottom
                ? Visibility::suspended : Visibility::invalid;
        }
        RECT viewport{}; const auto xaml=root.XamlRoot(); const float scale=float(dpi)/96;
        if(!xaml || !xaml.Content() || GetAncestor(child,GA_ROOT)!=host || !GetWindowRect(child,&viewport)
            || !EqualRect(&viewport,&bar) || std::abs(xaml.RasterizationScale()-scale)>0.001
            || std::abs(xaml.Size().Width*scale-(bar.right-bar.left))>=0.1
            || std::abs(xaml.Size().Height*scale-(bar.bottom-bar.top))>=0.1)
            return Visibility::invalid;
        const auto origin=root.TransformToVisual(xaml.Content()).TransformPoint({0,0});
        if(std::abs(origin.X*scale)>=0.1 || std::abs(origin.Y*scale)>=0.1)
            return automatic && std::abs(origin.X*scale)<0.1 && origin.Y>=0 && origin.Y*scale<=bar.bottom-bar.top
                ? Visibility::suspended : Visibility::invalid;
        return Visibility::ready;
    };
}
#endif
struct Counters {
    unsigned presents{},opens{},closes{},debug_issues{};
    unsigned idle_skips{}; // Granted frames not drawn because nothing had changed (quality profiles only).
#ifdef LG_RUNTIME_PROFILE
    std::shared_ptr<RuntimeTiming> timing;
#endif
};
inline unsigned native_slot(HWND host) {
    wchar_t cls[64]{}; GetClassNameW(host,cls,64);
    if(std::wstring_view(cls)==L"Shell_TrayWnd") return 0;
#ifdef LG_RUNTIME_DUAL_DISPLAY
    if(std::wstring_view(cls)==L"Shell_SecondaryTrayWnd") return 1;
#endif
    throw winrt::hresult_error(E_INVALIDARG,L"unvalidated native taskbar class");
}
inline RootBinding native_binding(Grid const& root,HWND host,HWND child) {
    (void)native_slot(host); DWORD pid{}; GetWindowThreadProcessId(host,&pid);
    lg_live::demand(pid==GetCurrentProcessId() && root && root.Name()==L"RootGrid"
        && winrt::get_class_name(UI::Xaml::Media::VisualTreeHelper::GetParent(root))==L"Taskbar.TaskbarFrame"
        && root.Children().Size()==4,L"native root identity");
    const wchar_t* classes[]={L"Taskbar.TaskbarBackground",L"Microsoft.UI.Xaml.Controls.ItemsRepeater",L"Taskbar.Gripper",L"Windows.UI.Xaml.Shapes.Rectangle"};
    for (unsigned i=0;i<4;++i) lg_live::demand(winrt::get_class_name(root.Children().GetAt(i))==classes[i],L"native tree identity");
    auto background=root.Children().GetAt(0),edge=root.Children().GetAt(3);
    lg_live::demand(background.as<UI::Xaml::FrameworkElement>().Name()==L"BackgroundControl"
        && edge.as<UI::Xaml::FrameworkElement>().Name()==L"ScreenEdgeStroke",L"native background identity");
    RECT bar{}; MONITORINFO monitor{}; monitor.cbSize=sizeof(monitor);
    const auto output=MonitorFromWindow(host,MONITOR_DEFAULTTONEAREST);
    lg_live::demand(GetWindowRect(host,&bar) && GetMonitorInfoW(output,&monitor)
        && bar.left==monitor.rcMonitor.left && bar.right==monitor.rcMonitor.right
        && bar.bottom>bar.top && bar.bottom-bar.top<=128,L"full-width bottom taskbar only");
#ifdef LG_RUNTIME_AUTO_HIDE
    const auto height=bar.bottom-bar.top;
    RECT expanded{bar.left,monitor.rcMonitor.bottom-height,bar.right,monitor.rcMonitor.bottom};
    lg_live::demand(EqualRect(&bar,&expanded) || (!fixed_taskbar_mode() && bar.top>=expanded.top && bar.top<=expanded.bottom),L"validated auto-hide corridor only");
    return {root,host,{background,edge},1,child,{},native_reveal(root,host,child,expanded,output,GetDpiForWindow(host)),true};
#else
    lg_live::demand(bar.bottom==monitor.rcMonitor.bottom,L"fixed bottom taskbar only");
    return {root,host,{background,edge},1,child,fixed_taskbar_mode,{},true};
#endif
}
// Explorer's cover for a Win+Ctrl+arrow switch (window class VirtualDesktopHotkeySwitcher, on
// Explorer's shell thread, in a band above the taskbar's) slides pictures of both desktops over
// the whole monitor for about 450 ms, and the incoming desktop's picture has a plain light band
// where the taskbar is (seen twice on 2026-11-18). The
// cover gets a window region without the taskbar's rectangle, so the real taskbar shows through
// the whole slide (captured frame by frame: the band is gone). SetWindowRgn waits for the
// cover's thread, busy then for up to ~60 ms, so it runs on the thread pool, which keeps this
// module loaded while it runs; this thread never waits for it.
class CoverCut {
    struct Job { HWND cover{}; RECT hole{}; unsigned generation{}; std::shared_ptr<std::atomic<unsigned>> done; };
    std::shared_ptr<std::atomic<unsigned>> done_=std::make_shared<std::atomic<unsigned>>(0);
    HWND requested_{}; unsigned generation_{};
    static void CALLBACK run(PTP_CALLBACK_INSTANCE,void* context) {
        std::unique_ptr<Job> job{static_cast<Job*>(context)};
        RECT window{}; if(!GetWindowRect(job->cover,&window)) return;
        HRGN keep=CreateRectRgn(0,0,window.right-window.left,window.bottom-window.top);
        HRGN hole=CreateRectRgn(job->hole.left-window.left,job->hole.top-window.top,job->hole.right-window.left,job->hole.bottom-window.top);
        // On success the system owns the region.
        if(keep && hole && CombineRgn(keep,keep,hole,RGN_DIFF)!=ERROR && SetWindowRgn(job->cover,keep,TRUE)) { keep=nullptr; job->done->store(job->generation); }
        if(keep) DeleteObject(keep);
        if(hole) DeleteObject(hole);
    }
    void request(HWND cover,RECT const& taskbar) {
        const unsigned generation=++generation_;
        RECT window{},hole{}; if(!GetWindowRect(cover,&window)) return;
        if(!IntersectRect(&hole,&window,&taskbar)) { done_->store(generation); return; } // Not over the taskbar.
        HMODULE module{};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&run),&module)) return;
        TP_CALLBACK_ENVIRON environment; InitializeThreadpoolEnvironment(&environment); SetThreadpoolCallbackLibrary(&environment,module);
        auto job=std::make_unique<Job>(Job{cover,hole,generation,done_});
        if(TrySubmitThreadpoolCallback(run,job.get(),&environment)) job.release();
        DestroyThreadpoolEnvironment(&environment);
    }
public:
    // The cover while it is on screen (shown, not cloaked), or null. Its cut is asked for as
    // soon as the window exists.
    HWND poll(RECT const& taskbar) {
        const HWND w=FindWindowW(L"VirtualDesktopHotkeySwitcher",nullptr);
        if(!w) { requested_=nullptr; return nullptr; }
        if(w!=requested_) { requested_=w; request(w,taskbar); }
        if(!IsWindowVisible(w)) return nullptr;
        DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return nullptr;
        return w;
    }
    // The taskbar shows through this cover.
    bool cut(HWND w) const { return w && w==requested_ && done_->load()==generation_; }
};
class TaskbarSurface final:public lg_session::Surface {
    RootBinding binding_;
    std::function<Settings()> settings_;
    std::shared_ptr<Counters> counters_;
    std::shared_ptr<CapturePolicy> policy_;
    Policies* policies_{}; // The runtime's; it outlives its surfaces. A live backdrop takes a new lease from it.
    std::unique_ptr<BackgroundVisibilityLease> backgrounds_;
    std::unique_ptr<ForegroundClipLease> clip_;
    // Capture frames come only when the desktop is composed, and the glass draws only for a new
    // frame (from the third on), so on a still screen the two wait for each other: at a session's
    // start, and after any pause that broke the chain. 2026-11-19 22:28: after the PC had sat
    // idle, one such gap ended a 14.8 h session and every new session then ended after 3 s ("no
    // frame 1515 ms"); the keeper backed off to 300 s with the taskbar native. When no frame has
    // come for 200 ms, the output's opacity steps between 1 and 0.9999 (no visible change), which
    // has the desktop composed and a frame sent.
    ULONGLONG kicked_at_{}; bool kicked_{}; unsigned kicks_{};
    // Still picture taken again (refresh_request): the request this surface last served, whether a
    // retake is running, the backdrop content count when it began, and when.
    LONG refresh_seen_{refresh_request}; bool refreshing_{}; unsigned refresh_content_{}; ULONGLONG refresh_started_{};
#ifndef LG_RUNTIME_CLASSIC_GLASS
    // Native islands: the taskbar frame and the tray frame are clipped separately.
    std::unique_ptr<lg_layout::TaskbarLayout> layout_; std::unique_ptr<lg_layout::DesktopWatch> desktops_;
    // A switch by Win+Ctrl+arrow is covered by Explorer's slide (CoverCut above). With the
    // taskbar cut out of the cover the buttons slide in at once; while the cover still hides the
    // taskbar they wait hidden in the slide's first pose, so the slide is never played unseen.
    int switch_pending_{}; ULONGLONG switch_seen_{}; CoverCut cover_cut_; bool cover_logged_{};
    std::unique_ptr<ForegroundClipLease> tray_clip_;
    float tray_offset_x_{}; lg_layout::Rect last_taskbar_clip_{},last_tray_clip_{};
    // Hover drop: springs for centre x, width and scale; target slot it settles on.
    struct Drop { float x{},vx{},width{},vw{},scale{},vs{}; lg_layout::Rect slot{}; float radius{}; bool live{}; } drop_;
    ULONGLONG drop_tick_{}; float logged_gap_{-2}; int last_target_{-1};
    // Island edges follow the native layout on springs, so layout jumps flow (left, right, velocities).
    struct Edge { float left{},right{},vl{},vr{}; }; std::vector<Edge> island_edges_; ULONGLONG island_tick_{};
    // Merging in (2026-11-22: the split animated, but the merge jumped). When the islands
    // join, their near ends do not jump to the full overlap: they first close the gap, where the
    // neck forms, then overlap, on a timed ease the springs follow. The split stays as it was: the
    // ends spring back and the neck thins on the spring's slow tail.
    bool merged_{}; ULONGLONG merge_from_{}; static constexpr float merge_close_ms=420,merge_overlap_ms=160;
    std::vector<std::pair<float,ULONGLONG>> recent_hover_; // Target centre x, last hover tick.
    // Centres of highlights that were present without hover (the focused application). They
    // stay drawn while the hover shape passes over them, so they do not blink off and on.
    std::vector<float> steady_;
    // A focused application's highlight (2026-11-18) grows from 60 % and fades in over 240 ms
    // instead of appearing at once.
    std::vector<std::pair<float,ULONGLONG>> entrance_;
    bool button_was_down_{},pressed_{}; static constexpr float press_light=1.8F; // Hotspot gain while pressed.
#endif
    lg_live::w::D3D11Device& device_; // Private bank slot; outlives its surfaces.
    [[maybe_unused]] CaptureItemCache& item_cache_;
    [[maybe_unused]] unsigned item_cache_slot_{};
#ifdef LG_RUNTIME_STATIC_SOURCE_ABLATION
    std::unique_ptr<lg_live::StaticSource> source_;
#else
    std::unique_ptr<lg_live::MonitorSource> source_;
#endif
#if !defined(LG_RUNTIME_DUAL_DISPLAY) && !defined(LG_RUNTIME_OWNED_TEST)
    source_descriptor::Writer source_descriptor_;
#endif
#ifdef LG_RUNTIME_CLASSIC_GLASS
    std::unique_ptr<lg_live::Glass> glass_;
#else
    std::unique_ptr<lg_live::OpticalGlass> glass_;
#endif
    winrt::com_ptr<IDXGISwapChain1> chain_;
    UI::Xaml::Controls::Border plane_{nullptr};
    UI::Composition::SpriteVisual sprite_{nullptr};
    UI::Composition::CompositionSurfaceBrush brush_{nullptr};
    lg_own_vector::Vector<Element,lg_own_vector::Tag::surface_children> children_;
    RECT rect_{}; UINT dpi_{},padding_{},width_{},height_{};
    double root_width_{},root_height_{};
    bool suppressed_{},closed_{},ready_{};
    // A start refused quietly (a monitor in HDR, the capture service not answering): the first tick gives the
    // refusal to the controller, which keeps the native look and tries again (not "activation incomplete").
    HRESULT quiet_code_{}; std::wstring quiet_text_;
    HRESULT start_code_{}; std::wstring start_text_;   // any other start failure, for the tick's fault (0.3.1)
    std::uint64_t drawn_changes_{}; unsigned drawn_content_{},idle_streak_{}; ULONGLONG redraw_by_{}; long long last_shapes_{};
    ULONGLONG started_{};
#ifdef LG_RUNTIME_QUIET
    // Quiet drawing. A new backdrop picture (source content) is compared with the one last drawn; while the last answer
    // said the backdrop moves (trust_live_) a new picture is drawn at once, otherwise it waits for its own answer
    // (awaited_). The shapes are read on every tick while the pointer is on the taskbar, a Win key is down, the XAML
    // laid out again or a shape changed (watch_until_), and every 250 ms otherwise.
    std::unique_ptr<lg_quiet::ContentCheck> check_;
    unsigned seen_content_{}; uint64_t check_sequence_{},awaited_{},draw_sequence_{};
    bool trust_live_{true},want_backdrop_{};
    ULONGLONG watch_until_{},next_shapes_{},next_full_check_{},last_draw_{};
    static constexpr ULONGLONG watch_ms=1000,shapes_every_ms=250,full_check_every_ms=50;
    std::shared_ptr<bool> laid_out_=std::make_shared<bool>(false); winrt::event_token layout_token_{}; bool layout_watched_{};
#ifdef LG_RUNTIME_TICK_CENSUS
    static constexpr uint64_t audit_bit=1ULL<<63; ULONGLONG next_audit_{}; unsigned audit_content_{},audit_presents_{};
#endif
    bool census_waited_{};
#endif
    ULONGLONG next_environment_check_{};
#ifndef LG_RUNTIME_CLASSIC_GLASS
    uint64_t applied_style_{}; ULONGLONG next_theme_check_{};
#endif
#if defined(LG_RUNTIME_HIGH_REFRESH)
    liquid_glass::taskbar::FramePacer pacer_; // Original channel-6 comparison policy.
#else
    liquid_glass::taskbar::CreditPacer pacer_;
#endif
#if defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_CREDIT_NATIVE)
    LiveCreditPacer credit_pacer_;
#endif
#ifdef LG_RUNTIME_PENDING_FRAME
    liquid_glass::taskbar::PendingFramePacer pending_pacer_;
#endif
#if defined(LG_RUNTIME_OWNED_TEST) && defined(LG_RUNTIME_PROFILE) && !defined(LG_RUNTIME_CREDIT_NATIVE)
    PacingReplay replay_;
#endif
#ifdef LG_RUNTIME_OWNED_TEST
    unsigned trace_rate_{},trace_ticks_{},trace_fresh_{},trace_due_{},trace_busy_{};
    long long trace_start_{};
    void trace_phase(unsigned rate) {
        const auto now=lg_live::clock_ticks();
        if(trace_rate_) std::printf("owned_cadence_phase rate=%u seconds=%.6f ticks=%u fresh=%u due=%u busy=%u\n",
            trace_rate_,double(now-trace_start_)/10000000,trace_ticks_,trace_fresh_,trace_due_,trace_busy_);
        trace_rate_=rate; trace_start_=now; trace_ticks_=trace_fresh_=trace_due_=trace_busy_=0;
    }
#endif
#ifdef LG_RUNTIME_DRAWING_ABLATION
    bool drawing_frozen_{};
#endif
    void initialize(Policies& policies) {
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().initialize(
#ifdef LG_RUNTIME_FREEZE_DRAWING
            true
#else
            false
#endif
        );
#endif
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview;
        lg_live::demand(!binding_.visibility || binding_.visibility()==Visibility::ready,L"runtime reveal no longer ready");
        // Recheck after admission and before any visual/capture-policy mutation.
        lg_live::demand(!binding_.environment_allowed || binding_.environment_allowed(),L"runtime taskbar mode unsupported");
        next_environment_check_=GetTickCount64()+100;
        auto root=binding_.root;
        lg_live::demand(root && root.Dispatcher().HasThreadAccess() && root.IsLoaded()
            && binding_.insertion<=root.Children().Size(),L"runtime root layout");
        lg_live::demand(GetWindowRect(binding_.host,&rect_) && IsWindowVisible(binding_.host),L"runtime host rectangle");
        dpi_=GetDpiForWindow(binding_.host); const auto scale=float(dpi_)/96;
        width_=rect_.right-rect_.left; height_=rect_.bottom-rect_.top;
        lg_live::demand(dpi_ && width_>=2 && height_>=2 && width_<=8192 && height_<=1024,L"runtime physical extent");
        root_width_=root.ActualWidth(); root_height_=root.ActualHeight();
        if(binding_.source_child) {
            RECT child{}; const auto xaml_root=root.XamlRoot();
            lg_live::demand(xaml_root && xaml_root.Content() && GetAncestor(binding_.source_child,GA_ROOT)==binding_.host
                && GetWindowRect(binding_.source_child,&child) && EqualRect(&child,&rect_)
                && std::abs(xaml_root.RasterizationScale()-scale)<0.001
                && std::abs(xaml_root.Size().Width*scale-width_)<0.1
                && std::abs(xaml_root.Size().Height*scale-height_)<0.1,L"runtime authoritative viewport");
            const auto origin=root.TransformToVisual(xaml_root.Content()).TransformPoint({0,0});
            // Native 150% layout rounds the inner root up by one physical pixel.
            // Render only the verified source HWND viewport; do not sample or
            // stretch to the overshooting inner root, or resize native content.
            lg_live::demand(std::abs(origin.X*scale)<0.1 && std::abs(origin.Y*scale)<0.1
                && root_width_*scale>=width_-0.1 && root_width_*scale<=width_+1.01
                && std::abs(root_height_*scale-height_)<0.1,L"runtime viewport/root alignment");
        } else lg_live::demand(std::abs(root_width_*scale-width_)<1
            && std::abs(root_height_*scale-height_)<1,L"runtime physical layout");
        children_={root.Children().begin(),root.Children().end()};
        backgrounds_=std::make_unique<BackgroundVisibilityLease>(binding_.backgrounds);
        policy_=policies.acquire(binding_.host); policies_=&policies;
        MONITORINFO info{}; info.cbSize=sizeof(info);
        lg_live::demand(GetMonitorInfoW(MonitorFromWindow(binding_.host,MONITOR_DEFAULTTONULL),&info),L"runtime monitor");
        RECT roi=rect_; roi.top=std::max(info.rcMonitor.top,roi.top-64); padding_=rect_.top-roi.top;
        lg_live::demand(device_.ready(),L"runtime session D3D device");
#ifdef LG_RUNTIME_PROFILE
        counters_->timing=std::make_shared<RuntimeTiming>();
#ifdef LG_RUNTIME_CREDIT_NATIVE
        counters_->timing->generation=counters_->opens;
#endif
        counters_->timing->initialize(device_);
#endif
#if defined(LG_RUNTIME_STATIC_SOURCE_ABLATION)
        source_=std::make_unique<lg_live::StaticSource>(device_,roi);
#elif defined(LG_RUNTIME_ITEM_CACHE_TEST)
        source_=std::make_unique<lg_live::MonitorSource>(device_,roi,item_cache_,item_cache_slot_,false,binding_.host);
#else
        // Only the taskbar keeps its glass on a monitor in HDR (2026-12-02).
        source_=std::make_unique<lg_live::MonitorSource>(device_,roi,false,&item_cache_,item_cache_slot_,binding_.host,true);
#endif
#if !defined(LG_RUNTIME_DUAL_DISPLAY) && !defined(LG_RUNTIME_OWNED_TEST)
        source_descriptor_.publish(source_->texture(),
#ifdef LG_RUNTIME_STATIC_SOURCE_ABLATION
            true
#else
            false
#endif
        );
#endif
        const auto layout=liquid_glass::taskbar::compute_fixed_capsule({float(width_),float(height_),scale,0,float(width_)});
        lg_live::r::SurfaceGeometry field; field.width=layout.glass.width()/width_; field.height=layout.glass.height()/(height_+padding_);
        field.center_y=(padding_+(layout.glass.top+layout.glass.bottom)/2)/(height_+padding_);
#ifdef LG_RUNTIME_CLASSIC_GLASS
        glass_=std::make_unique<lg_live::Glass>(device_,width_,height_+padding_,field,padding_);
#else
        (void)field;
        lg_live::OpticalGeometry optical{layout.glass.left,float(padding_)+layout.glass.top,layout.glass.width(),layout.glass.height(),scale,
            float(rect_.left-info.rcMonitor.left)/scale,float(roi.top-info.rcMonitor.top)/scale,
            float(info.rcMonitor.right-info.rcMonitor.left)/scale,float(info.rcMonitor.bottom-info.rcMonitor.top)/scale};
        glass_=std::make_unique<lg_live::OpticalGlass>(device_,width_,height_+padding_,optical,effective_style(),lg_live::style_dark(style),padding_); applied_style_=style_generation;
#endif
#ifdef LG_RUNTIME_QUIET
        lg_live::demand(glass_->input()!=nullptr,L"quiet drawing needs the glass's input copy");
        check_=std::make_unique<lg_quiet::ContentCheck>(device_.device(),device_.context(),width_,height_+padding_);
        // Any layout pass of the taskbar's XAML (a button added, removed or resized) has the shapes read at once.
        { auto laid_out=laid_out_; layout_token_=root.LayoutUpdated([laid_out](auto const&,auto const&){ *laid_out=true; }); layout_watched_=true; }
#endif
#ifdef LG_RUNTIME_TREE_DUMP
        if(auto content=root.XamlRoot().Content()) lg_tree::dump_root(content);
#endif
#ifndef LG_RUNTIME_CLASSIC_GLASS
        if(binding_.clip_foreground) {
            // Content-sized islands with one clip per frame (frame-local DIPs).
            layout_=std::make_unique<lg_layout::TaskbarLayout>(root);
            try { desktops_=std::make_unique<lg_layout::DesktopWatch>(); } catch(...) {}
            const auto first=layout_->poll(float(width_)/scale,float(height_)/scale);
            const auto r0=first.taskbar_clip;
            clip_=std::make_unique<ForegroundClipLease>(layout_->button_row(),r0.left,r0.top,r0.width(),r0.height(),std::min(style.radius,r0.height()/2));
            last_taskbar_clip_=r0;
            if(auto tray=layout_->tray_frame()) {
                tray_offset_x_=tray.TransformToVisual(root.XamlRoot().Content()).TransformPoint({0,0}).X;
                const auto r=first.tray_clip;
                tray_clip_=std::make_unique<ForegroundClipLease>(tray,r.left-tray_offset_x_,r.top,r.width(),r.height(),std::min(style.radius,r.height()/2));
                last_tray_clip_=r;
            }
        }
        if(false) {
#else
        if(binding_.clip_foreground) {
#endif
            // Viewport/root alignment above makes content DIPs equal bar DIPs.
            const auto content=root.XamlRoot().Content();
            lg_live::demand(content!=nullptr,L"runtime foreground content");
            clip_=std::make_unique<ForegroundClipLease>(content,layout.glass.left/scale,layout.glass.top/scale,
                layout.glass.width()/scale,layout.glass.height()/scale,layout.corner_radius/scale);
        }
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=width_; desc.Height=height_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED;
        check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
        com_ptr<ID3D11Texture2D> buffer; check_hresult(chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
        com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
        const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero);
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().add(drawing_ablation::bootstrap_attempts);
#endif
        check_hresult(chain_->Present(0,0));
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().add(drawing_ablation::bootstrap_successes);
#endif
        auto compositor=ElementCompositionPreview::GetElementVisual(root).Compositor();
        UI::Composition::ICompositionSurface surface{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(chain_.get(),
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        brush_=compositor.CreateSurfaceBrush(surface); brush_.Stretch(UI::Composition::CompositionStretch::None);
        brush_.HorizontalAlignmentRatio(0); brush_.VerticalAlignmentRatio(0);
        sprite_=compositor.CreateSpriteVisual(); sprite_.Size({float(width_),float(height_)}); sprite_.Scale({1/scale,1/scale,1}); sprite_.Brush(brush_);
        plane_=UI::Xaml::Controls::Border(); plane_.Name(L"LiquidGlassRuntimeOutput"); plane_.IsHitTestVisible(false);
        plane_.Width(width_/scale); plane_.Height(height_/scale);
        plane_.HorizontalAlignment(UI::Xaml::HorizontalAlignment::Left); plane_.VerticalAlignment(UI::Xaml::VerticalAlignment::Top);
        ElementCompositionPreview::SetElementChildVisual(plane_,sprite_); root.Children().InsertAt(binding_.insertion,plane_);
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().set(drawing_ablation::attached,1);
#endif
#ifndef LG_RUNTIME_CAPTURE_VISIBLE
        policy_->exclude();
#endif
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
    }
public:
    unsigned presents{},debug_issues{};
    static inline unsigned relayouts{}; // process-wide count of layout/DPI rebuilds
#ifndef LG_RUNTIME_CLASSIC_GLASS
    // Process-wide glass style, published by Runtime::tick (UI thread only).
    static inline lg_style::GlassStyle style{};
    static inline uint64_t style_generation{};
    // Classic preset (small corner radius): the same narrow rim as the classic flyout.
    static lg_style::GlassStyle effective_style() { auto s=style; if(s.radius<24.0F) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    static inline LONG snapshot_request{},snapshot_done{}; // Snapshot on request, UI thread only.
#endif
    static inline unsigned backdrop_swaps{}; // Process-wide count of in-place backdrop switches.
    // Still picture taken again: raised by the runtime after an unlock or on request (UI thread
    // only), and the retakes done this session.
    static inline LONG refresh_request{}; static inline unsigned still_retakes{};
    // The backdrop the runtime resolved for the surfaces (Runtime::resolve_quality): still or live.
    // The remote-review build is always still; builds that never exclude or never capture, live.
    // Flyouts pass the style as their thread sees it (lg_flyout::style()).
    static bool still_backdrop_for([[maybe_unused]] lg_style::GlassStyle const& resolved) {
#if defined(LG_RUNTIME_REMOTE_REVIEW)
        return true;
#elif defined(LG_RUNTIME_CLASSIC_GLASS) || defined(LG_RUNTIME_CAPTURE_VISIBLE) || defined(LG_RUNTIME_STATIC_SOURCE_ABLATION) \
    || defined(LG_RUNTIME_ITEM_CACHE_TEST) || (defined(LG_CAPTURE_ITEM_CONTROL_TEST) && defined(LG_RUNTIME_OWNED_TEST))
        return false;
#else
        return resolved.backdrop==lg_style::Backdrop::still;
#endif
    }
#ifndef LG_RUNTIME_CLASSIC_GLASS
    static bool still_backdrop() { return still_backdrop_for(style); }
#else
    static bool still_backdrop() { return still_backdrop_for(lg_style::GlassStyle{}); }
#endif
    // Returned before initialization so a failed activation still retains the
    // transaction for retryable cleanup in Controller::retire.
    TaskbarSurface(RootBinding binding,std::function<Settings()> settings,std::shared_ptr<Counters> counters,lg_live::w::D3D11Device& device,CaptureItemCache& item_cache,unsigned slot)
        :binding_(std::move(binding)),settings_(std::move(settings)),counters_(std::move(counters)),device_(device),item_cache_(item_cache),item_cache_slot_(slot) {
        ++counters_->opens;
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
        item_cache_test::surface_open(slot);
#endif
    }
    bool start(Policies& policies) noexcept {
        try { initialize(policies); ready_=true; return true; }
        catch (...) {
            // The cause, in the debug log and (0.3.1) in the tick's fault: until 2026-12-21 the tick reported only
            // "runtime activation incomplete", and an Explorer that could no longer reach the restarted capture service
            // (0x800706BA) was seen only through a debug-output listener.
            wchar_t text[256]{};
            const bool quiet=lg_live::hdr_refusal();
            try { throw; } catch (winrt::hresult_error const& e) {
                (quiet ? quiet_code_ : start_code_)=e.code(); try { (quiet ? quiet_text_ : start_text_)=std::wstring(e.message()); } catch (...) {}
                // A start that failed outside the capture guard's calls with the service's process gone is named as
                // they name it (capture_guard.hpp; the keeper's log and the panel read it).
                if(!quiet && lg_capture::restarted_code(e.code()) && start_text_.find(L"capture service was restarted")==std::wstring::npos)
                    try { start_text_=L"the capture service was restarted and this process cannot reach the new one ("+start_text_+L")"; } catch (...) {}
            } catch (...) { if(!quiet) { start_code_=E_FAIL; try { start_text_=L"an error that is not an HRESULT"; } catch (...) {} } }
            try { throw; }
            catch (winrt::hresult_error const& e) { swprintf_s(text,L"LiquidGlass surface start failed hr=0x%08X reason=%s\n",unsigned(e.code()),e.message().c_str()); }
            catch (...) { swprintf_s(text,L"LiquidGlass surface start failed reason=non-hresult\n"); }
            OutputDebugStringW(text); return false;
        }
    }
    void check_reveal() const {
        if(!binding_.visibility) return;
        const auto state=binding_.visibility();
        if(state==Visibility::suspended) throw lg_session::SuspendSurface{};
        lg_live::demand(state==Visibility::ready,L"runtime reveal geometry invalid");
    }
    // Only layout validation may be reclassified as a hide transition, or,
    // without a visibility binding, as a relayout (size/DPI change) that
    // retires the glass and rebuilds it at the new geometry.
    // D3D/capture/consent failures below always remain genuine faults.
    // xaml false: the host window's place, DPI and visibility only.
    void check_layout(bool xaml) {
        RECT now{};
        try {
        lg_live::demand(GetWindowRect(binding_.host,&now) && EqualRect(&now,&rect_) && GetDpiForWindow(binding_.host)==dpi_
            && IsWindowVisible(binding_.host),L"runtime host changed");
        if(!xaml) return;
        if(binding_.source_child) lg_live::demand(GetAncestor(binding_.source_child,GA_ROOT)==binding_.host
            && GetWindowRect(binding_.source_child,&now) && EqualRect(&now,&rect_)
            && std::abs(binding_.root.ActualWidth()-root_width_)<0.01
            && std::abs(binding_.root.ActualHeight()-root_height_)<0.01,L"runtime source viewport changed");
        if(binding_.source_child) {
            const auto viewport=binding_.root.XamlRoot(); const float scale=float(dpi_)/96;
            lg_live::demand(viewport && viewport.Content()
                && std::abs(viewport.Size().Width*scale-width_)<0.1
                && std::abs(viewport.Size().Height*scale-height_)<0.1,L"runtime XAML viewport changed");
            const auto origin=binding_.root.TransformToVisual(viewport.Content()).TransformPoint({0,0});
            lg_live::demand(std::abs(origin.X*scale)<0.1 && std::abs(origin.Y*scale)<0.1,L"runtime root origin changed");
        }
        } catch(...) {
            check_reveal();
            if(!binding_.visibility) {
                OutputDebugStringW(L"LiquidGlass relayout: host geometry or DPI changed; rebuilding\n");
                ++relayouts;
                throw lg_session::SuspendSurface{};
            }
            throw;
        }
    }
    void check_tree() {
        unsigned index{}; for (auto const& child:binding_.root.Children()) if(child!=plane_) {
            lg_live::demand(index<children_.size() && child==children_[index++],L"runtime foreground changed");
        }
        lg_live::demand(index==children_.size() && (!suppressed_ || backgrounds_->suppressed()),L"runtime tree/background changed");
        lg_live::demand(!clip_ || clip_->intact(),L"runtime foreground clip changed");
#ifndef LG_RUNTIME_CLASSIC_GLASS
        lg_live::demand(!tray_clip_ || tray_clip_->intact(),L"runtime tray clip changed");
#endif
    }
#ifdef LG_RUNTIME_QUIET
    // The XAML side of the validation: every 50 ms, and before each draw.
    void full_check() {
        next_full_check_=GetTickCount64()+full_check_every_ms;
        lg_live::demand(binding_.root.IsLoaded(),L"runtime activation incomplete");
        check_layout(true); check_tree();
    }
#endif
    void tick() override {
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().add(drawing_ablation::ticks);
#endif
        lg_census::Scope validate_part(lg_census::tb_validate);
        check_reveal();
        if(!ready_ && quiet_code_) throw winrt::hresult_error(quiet_code_,quiet_text_);
        if(!ready_ && start_code_) throw winrt::hresult_error(start_code_,L"the surface did not start: "+start_text_);
#ifdef LG_RUNTIME_QUIET
        lg_live::demand(ready_ && source_ && glass_ && policy_ && !closed_,L"runtime activation incomplete");
#else
        lg_live::demand(ready_ && source_ && glass_ && policy_ && !closed_ && binding_.root.IsLoaded(),L"runtime activation incomplete");
#endif
        const auto environment_now=GetTickCount64();
        if(environment_now>=next_environment_check_) {
            next_environment_check_=environment_now+100;
            lg_live::demand(!binding_.environment_allowed || binding_.environment_allowed(),L"runtime taskbar mode changed");
        }
#ifndef LG_RUNTIME_CAPTURE_VISIBLE
        lg_live::demand(source_->frozen() || policy_->active(),L"runtime capture policy changed");
#endif
#ifdef LG_RUNTIME_QUIET
        // Every tick the host window only (cheap); the XAML checks every 50 ms and before each draw (full_check): on the
        // 24H2 VM they were 65 us of every tick.
        check_layout(false);
        if(GetTickCount64()>=next_full_check_) full_check();
#else
        check_layout(true);
        check_tree();
#endif
        const auto config=settings_(); lg_live::demand(config.enabled && config.capture_consent && config.valid(),L"runtime consent revoked");
        validate_part.end();
#ifdef LG_RUNTIME_OWNED_TEST
        if(trace_rate_!=config.frames_per_second) trace_phase(config.frames_per_second);
        ++trace_ticks_;
#endif
#ifdef LG_RUNTIME_PROFILE
        auto& timing=*counters_->timing; timing.poll(device_.context());
        const auto poll_start=lg_live::clock_ticks();
#ifdef LG_RUNTIME_HIGH_REFRESH
        timing.schedule.begin_poll(poll_start);
        bool fresh{};
        try { fresh=source_->poll(&timing.crop,&timing.schedule.source); }
        catch(...) { ++timing.schedule.poll_errors; throw; }
#else
        [[maybe_unused]] const bool fresh=source_->poll(&timing.crop);
#endif
        const auto poll_end=lg_live::clock_ticks();
#else
        lg_census::Scope poll_part(lg_census::tb_poll);
        [[maybe_unused]] const bool fresh=source_->poll();
        poll_part.end();
#endif
        lg_census::Scope backdrop_part(lg_census::tb_backdrop);
        const auto time=GetTickCount64();
#ifdef LG_RUNTIME_OWNED_TEST
        if(fresh) ++trace_fresh_;
#endif
#ifndef LG_RUNTIME_STATIC_SOURCE_ABLATION
#ifdef LG_RUNTIME_QUIET
        // Quiet drawing: a still screen now sends no frames at all, and the kick is the capture's heartbeat: after 500 ms
        // without a frame, every 150 ms (the source faults after 1.5 s without one). At a start and during a still
        // retake, as before (the first frames are not drawn, so they come only from kicks). While another capture of
        // this process waits for frames (a menu, a tooltip, a window's chrome starting: lg_live::want_frames), on every
        // tick without a frame.
        const bool starting=source_->accepted<=3 || refreshing_,others=lg_live::frames_wanted();
        const ULONGLONG kick_after=others ? 0 : starting ? 200 : 500,kick_every=others ? 0 : starting ? 100 : 150;
#else
        constexpr ULONGLONG kick_after=200,kick_every=100;
#endif
        if(!fresh && sprite_ && time-source_->last_arrival()>=kick_after && time-kicked_at_>=kick_every) {
            kicked_at_=time; kicked_=!kicked_; sprite_.Opacity(kicked_ ? 0.9999F : 1.0F);
#ifdef LG_RUNTIME_QUIET
            last_kick=time;
#endif
            if(++kicks_<=3 || kicks_%1000==0) { wchar_t row[120]{}; swprintf_s(row,L"LiquidGlass capture kick %u: no frame for %llu ms\n",kicks_,time-source_->last_arrival()); OutputDebugStringW(row); }
        }
#endif
        if(source_->accepted<=2) {
#if defined(LG_RUNTIME_HIGH_REFRESH) && defined(LG_RUNTIME_PROFILE)
            timing.schedule.decision(fresh,true,false);
#endif
            return;
        }
#ifndef LG_RUNTIME_STATIC_SOURCE_ABLATION
        // Backdrop hot-swap (2026-11-20), in this surface without a new session.
        // Still: the picture in hand was taken with the taskbar excluded (from the third frame
        // on), so it is the clean backdrop; it is kept, the capture ends, and the exclusion is
        // lifted for screen capture and remote viewers. Live: the taskbar is excluded again and
        // the capture starts again; the still picture stays until a clean frame has come.
        if(const bool still=still_backdrop(); still!=source_->frozen() && !refreshing_) {
            if(still) {
                source_->freeze();
                lg_live::demand(policy_->restore(),L"still backdrop could not lift the capture exclusion");
            } else {
                lg_live::demand(policies_!=nullptr,L"live backdrop without capture policies");
                policy_=policies_->acquire(binding_.host); policy_->exclude();
                winrt::check_hresult(DwmFlush()); source_->thaw();
            }
            if(presents || !still) ++backdrop_swaps; // Not the first freeze of a surface that starts still.
            OutputDebugStringW(still ? L"LiquidGlass backdrop: still, taskbar capture-visible\n" : L"LiquidGlass backdrop: live, taskbar excluded from capture\n");
        }
        // Refresh the still picture after an unlock or on request (2026-11-21): the
        // taskbar is excluded and the capture runs, as for a switch to live, until a clean frame
        // has come (the first two after the thaw are dropped; the kick above has the desktop
        // composed), then that frame is kept and the exclusion lifted. At most 2 s: without a
        // clean frame by then the picture in hand stays. Remote viewers miss the taskbar meanwhile.
        if(const bool still=still_backdrop(); still && !refreshing_ && source_->frozen() && refresh_seen_!=refresh_request) {
            refresh_seen_=refresh_request;
            lg_live::demand(policies_!=nullptr,L"still retake without capture policies");
            policy_=policies_->acquire(binding_.host); policy_->exclude();
            winrt::check_hresult(DwmFlush()); source_->thaw();
            refreshing_=true; refresh_content_=source_->content; refresh_started_=GetTickCount64();
            OutputDebugStringW(L"LiquidGlass backdrop: still picture being taken again\n");
        } else if(refreshing_ && (!still || source_->content!=refresh_content_ || GetTickCount64()-refresh_started_>2000)) {
            if(still) { source_->freeze(); lg_live::demand(policy_->restore(),L"still retake could not lift the capture exclusion"); }
            refreshing_=false; ++still_retakes;
            OutputDebugStringW(source_->content!=refresh_content_ ? L"LiquidGlass backdrop: still picture taken again\n" : L"LiquidGlass backdrop: still retake ended without a clean frame\n");
        }
#endif
#ifdef LG_RUNTIME_QUIET
        backdrop_part.end();
        quiet_draw(config,time);
        return;
#endif
        const auto pacing_time=lg_live::clock_ticks();
#if defined(LG_RUNTIME_CREDIT_LIVE) || defined(LG_RUNTIME_CREDIT_NATIVE)
        const bool granted=credit_pacer_.accept(pacing_time,config.frames_per_second,source_->accepted,source_->timestamp());
#elif defined(LG_RUNTIME_PENDING_FRAME)
        const bool granted=pending_pacer_.accept(pacing_time,config.frames_per_second,source_->accepted,source_->timestamp());
#elif defined(LG_RUNTIME_HIGH_REFRESH)
        const bool granted=fresh && pacer_.accept(pacing_time,config.frames_per_second);
#else
        // Sequence identity replaces the fresh flag: a frame missed by one
        // slot stays eligible (bounded by source age) instead of being dropped.
        const bool granted=pacer_.accept(pacing_time,config.frames_per_second,source_->accepted,source_->timestamp());
#endif
#if defined(LG_RUNTIME_HIGH_REFRESH) && defined(LG_RUNTIME_PROFILE)
        timing.schedule.decision(fresh,false,granted);
        if(granted) timing.schedule.attempt(source_->accepted);
#endif
#if defined(LG_RUNTIME_OWNED_TEST) && defined(LG_RUNTIME_PROFILE) && !defined(LG_RUNTIME_CREDIT_NATIVE)
        replay_.add({pacing_time,source_->timestamp(),source_->accepted,config.frames_per_second,fresh,granted});
#elif defined(LG_RUNTIME_CREDIT_NATIVE)
        timing.credit.add({pacing_time,source_->timestamp(),source_->accepted,config.frames_per_second,fresh,granted});
#endif
        if(!granted) return;
        backdrop_part.end(); if constexpr(lg_census::on) ++lg_census::tb_granted;
#ifdef LG_RUNTIME_LOOP_PROBE
        if(lg_census::hold_draws) return;
#endif
        lg_census::Scope shapes_part(lg_census::tb_shapes);
#ifndef LG_RUNTIME_CLASSIC_GLASS
        if(applied_style_!=style_generation) { glass_->set_style(effective_style(),lg_live::style_dark(style)); applied_style_=style_generation; }
        else if(GetTickCount64()>=next_theme_check_) { next_theme_check_=GetTickCount64()+1000; glass_->set_theme(lg_live::style_dark(style)); }
        // While idle (30 unchanged frames in a row) the shapes and the pointer are read at most
        // 60 times a second, whatever the cap: reading them walks the taskbar's buttons. Any
        // change ends the idle state, so a hover starts at most one such step late.
        const bool economy=style.quality!=lg_style::Quality::custom && suppressed_ && snapshot_request==snapshot_done;
        if(economy && idle_streak_>=30 && source_->content==drawn_content_ && glass_->changes()==drawn_changes_
            && pacing_time-last_shapes_<150000) { ++counters_->idle_skips; return; }
        last_shapes_=pacing_time;
        if(layout_) update_islands();
        // Idle economy (quality profiles; custom sessions draw every granted frame, as the
        // qualification scripts expect). The picture depends only on the backdrop, the style,
        // the theme, the shapes and the pointer; when none of them changed since the last
        // present, the frame on screen is already right. Drawn once a second regardless, so a
        // missed input cannot leave a stale picture for long.
        const auto changes_now=glass_->changes(); const auto content_now=source_->content;
        const bool unchanged=changes_now==drawn_changes_ && content_now==drawn_content_;
        if(unchanged) { if(idle_streak_<1000) ++idle_streak_; } else idle_streak_=0;
        if(economy && unchanged && time<redraw_by_) { ++counters_->idle_skips; return; }
#endif
        shapes_part.end(); if constexpr(lg_census::on) ++lg_census::tb_drawn;
        lg_census::Scope draw_part(lg_census::tb_draw);
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().grant(drawing_frozen_);
        if(drawing_frozen_) return;
        drawing_ablation::writer().add(drawing_ablation::renders);
#endif
#ifdef LG_RUNTIME_OWNED_TEST
        ++trace_due_;
#endif
#ifdef LG_RUNTIME_PROFILE
        const bool measured=++timing.attempts>60;
        const bool gpu=timing.render.begin(device_.context(),timing.attempts)==lg_live::w::GpuTimestampBeginResult::recording;
        const auto render_start=lg_live::clock_ticks();
        glass_->render(source_->texture(),{},float(time-started_)/1000);
        glass_->copy_for_present(chain_.get(),padding_,height_);
        const auto render_end=lg_live::clock_ticks();
        if(gpu) (void)timing.render.end(device_.context());
        const auto present_start=lg_live::clock_ticks();
        const bool presented=lg_live::Glass::submit_present(chain_.get());
        const auto present_end=lg_live::clock_ticks();
        if(measured) {
            timing.metrics[0].add_ticks(poll_end-poll_start);
            timing.metrics[1].add_ticks(render_end-render_start);
            timing.metrics[2].add_ticks(present_end-present_start);
            timing.metrics[3].add_ticks(poll_end-source_->timestamp());
            if(presented) {
                timing.metrics[8].add_ticks(present_end-poll_start);
                timing.metrics[4].add_ticks(present_end-source_->timestamp());
                if(timing.previous_present) timing.metrics[5].add_ticks(present_end-timing.previous_present);
            }
        }
        if(presented) { ++timing.presented; timing.previous_present=present_end; } else ++timing.busy;
#else
        glass_->render(source_->texture(),{},float(time-started_)/1000);
#ifdef LG_RUNTIME_DRAWING_ABLATION
        drawing_ablation::writer().add(drawing_ablation::copies);
        drawing_ablation::writer().add(drawing_ablation::present_attempts);
#endif
        const bool presented=glass_->present(chain_.get(),padding_,height_);
#ifndef LG_RUNTIME_CLASSIC_GLASS
        if(snapshot_request!=snapshot_done) {
            wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
            const auto path=std::wstring(temp)+L"LiquidGlass-snapshot-"+std::to_wstring(snapshot_request)+L".bmp";
            if(glass_->snapshot(path,padding_,height_)) snapshot_done=snapshot_request;
        }
#endif
#ifdef LG_RUNTIME_DRAWING_ABLATION
        if(presented) drawing_ablation::writer().add(drawing_ablation::present_successes);
#endif
#ifdef LG_RUNTIME_FREEZE_DRAWING
        lg_live::demand(presented,L"drawing first present failed; no retry");
        drawing_frozen_=true;
#endif
#endif
        if(presented) {
#ifndef LG_RUNTIME_CLASSIC_GLASS
            drawn_changes_=changes_now; drawn_content_=content_now; redraw_by_=time+1000;
#endif
            ++presents; ++counters_->presents; if(!suppressed_) { backgrounds_->suppress(); suppressed_=true;
                if(clip_) (void)clip_->apply();
#ifndef LG_RUNTIME_CLASSIC_GLASS
                if(tray_clip_) (void)tray_clip_->apply();
                if(layout_) layout_->start_hiding();
#endif
#ifdef LG_RUNTIME_DRAWING_ABLATION
                drawing_ablation::writer().set(drawing_ablation::suppressed,1);
#endif
            }
        }
#ifdef LG_RUNTIME_OWNED_TEST
        else ++trace_busy_;
#endif
    }
#ifdef LG_RUNTIME_QUIET
    // Whether this taskbar needs its ticks on every display frame (Runtime::wants_frames): the UI thread's last busy
    // tick, process-wide.
    static inline ULONGLONG last_busy{};
    static constexpr long long answer_wait_us=400;
    // The last capture kick (the sprite's opacity changed): XAML draws a frame for it, which the quiet dispatch ignores.
    static inline ULONGLONG last_kick{};
    // The monitor a full-screen window in front covers (Runtime::read_fullscreen), or empty. A taskbar on it that has
    // drawn once draws nothing more until it is uncovered (2026-12-12), and then reads its shapes and draws at once.
    static inline RECT covering{};
    bool was_covered_{};
    // Answers. The last one says whether the backdrop moves; a picture held back is drawn when its answer (or a later
    // picture's) says it differs from the drawn one, and dropped when it is the same.
    void collect_answers() {
        for(uint64_t answered{};;) {
            const int answer=check_->collect(answered); if(answer<0) break;
#ifdef LG_RUNTIME_TICK_CENSUS
            if(answered&audit_bit) { if(answer==1 && source_->content==audit_content_ && presents==audit_presents_) ++lg_census::q_stale; continue; }
#endif
            trust_live_=answer==1;
            if constexpr(lg_census::on) ++(answer ? lg_census::q_changed : lg_census::q_same);
            if(awaited_ && (answer==1 || answered==awaited_)) {
                if(answer==1) { want_backdrop_=true; if constexpr(lg_census::on) census_waited_=true; } else ++counters_->idle_skips;
                awaited_=0;
            }
        }
    }
    void quiet_draw(Settings const& config,ULONGLONG time) {
        lg_census::Scope shapes_part(lg_census::tb_shapes);
        collect_answers();
        // Under a full-screen window (a game): nothing to draw, nothing read; a snapshot asked for is still taken.
        { RECT inside{}; const bool under=presents && IntersectRect(&inside,&covering,&rect_) && EqualRect(&inside,&rect_);
          if(under && snapshot_request==snapshot_done) { was_covered_=true; return; }
          if(was_covered_) { was_covered_=false; watch_until_=std::max(watch_until_,time+watch_ms); } }
        // A new picture in the source. Before the first present the drawn copy is empty: drawn at once.
        if(source_->content!=seen_content_) {
            seen_content_=source_->content;
            const bool asked=check_->issue(source_->texture(),glass_->input(),++check_sequence_);
            if constexpr(lg_census::on) if(asked) ++lg_census::q_checks;
            if(!asked || trust_live_ || !presents) { want_backdrop_=true; awaited_=0; }
            else {
                // Held back for its answer, which the GPU gives within a fraction of a millisecond when it is not busy:
                // waited for up to answer_wait_us here, so the first change after a still spell is drawn in this tick
                // rather than the next (a quiet tick can be 16 ms or more away); otherwise read at a later tick.
                awaited_=check_sequence_; device_.context()->Flush();
                LARGE_INTEGER frequency{},from{},now{}; QueryPerformanceFrequency(&frequency); QueryPerformanceCounter(&from);
                for(;;) {
                    collect_answers(); if(!awaited_) break;
                    QueryPerformanceCounter(&now); if((now.QuadPart-from.QuadPart)*1000000/frequency.QuadPart>=answer_wait_us) break;
                    for(int i=0;i<64;++i) YieldProcessor();
                }
                if constexpr(lg_census::on) ++(awaited_ ? lg_census::q_wait_late : lg_census::q_wait_in_time);
            }
        }
#ifdef LG_RUNTIME_TICK_CENSUS
        if(time>=next_audit_ && !want_backdrop_ && !awaited_ && presents) {
            next_audit_=time+500; audit_content_=source_->content; audit_presents_=presents;
            if(check_->issue(source_->texture(),glass_->input(),++check_sequence_|audit_bit)) ++lg_census::q_audits;
        }
#endif
        // The shapes: read on every tick while something may move, every 250 ms otherwise.
        POINT cursor{}; GetCursorPos(&cursor);
        RECT nearby=rect_; InflateRect(&nearby,16,16);
        const bool over=PtInRect(&nearby,cursor)!=FALSE;
        const bool keys=((GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000)!=0;
        if(over || keys || *laid_out_) { watch_until_=std::max(watch_until_,time+watch_ms); *laid_out_=false; }
        if(applied_style_!=style_generation) { glass_->set_style(effective_style(),lg_live::style_dark(style)); applied_style_=style_generation; }
        else if(time>=next_theme_check_) { next_theme_check_=time+1000; glass_->set_theme(lg_live::style_dark(style)); }
        if(want_backdrop_ || time<watch_until_ || time>=next_shapes_) {
            next_shapes_=time+shapes_every_ms; if constexpr(lg_census::on) ++lg_census::q_reads;
            if(layout_) update_islands();
        }
        const bool reshaped=glass_->changes()!=drawn_changes_;
        if(reshaped) watch_until_=std::max(watch_until_,time+watch_ms);
        // Busy: a draw due or likely soon. A check waiting for its answer is not: the heartbeat's frames (one every
        // 550 ms on a still screen) would keep the dispatch fast for good; the answer is read at the next timer tick.
        if(want_backdrop_ || refreshing_ || source_->accepted<=3 || time<watch_until_ || time-last_draw_<500) last_busy=time;
        const bool snapshot=snapshot_request!=snapshot_done;
        if(!want_backdrop_ && !reshaped && !snapshot) return; // The picture on screen is already right.
        const auto pacing_time=lg_live::clock_ticks();
        if(!pacer_.accept(pacing_time,config.frames_per_second,++draw_sequence_,pacing_time)) return; // At the cap: a later tick.
        full_check();
        shapes_part.end();
        if constexpr(lg_census::on) { ++lg_census::tb_drawn; ++(want_backdrop_ ? lg_census::q_draw_backdrop : lg_census::q_draw_shapes); }
        lg_census::Scope draw_part(lg_census::tb_draw);
        glass_->render(source_->texture(),{},float(time-started_)/1000);
        const bool presented=glass_->present(chain_.get(),padding_,height_);
        if(snapshot) {
            wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
            const auto path=std::wstring(temp)+L"LiquidGlass-snapshot-"+std::to_wstring(snapshot_request)+L".bmp";
            if(glass_->snapshot(path,padding_,height_)) snapshot_done=snapshot_request;
        }
        // Not presented (the chain busy): the input already holds the new picture, so the next tick draws again
        // whatever the check says.
        if(!presented) { want_backdrop_=true; return; }
        if constexpr(lg_census::on) if(want_backdrop_) {
            LARGE_INTEGER frequency{}; QueryPerformanceFrequency(&frequency);
            const long long spent=lg_live::clock_ticks()-source_->timestamp();
            const uint64_t us=spent>0 ? uint64_t(spent*1000000/frequency.QuadPart) : 0;
            lg_census::q_lat_sum+=us; ++lg_census::q_lat_n; lg_census::q_lat_max=std::max(lg_census::q_lat_max,us);
            if(census_waited_) { lg_census::q_wlat_sum+=us; ++lg_census::q_wlat_n; lg_census::q_wlat_max=std::max(lg_census::q_wlat_max,us); }
        }
        census_waited_=false;
        want_backdrop_=false; drawn_changes_=glass_->changes(); drawn_content_=source_->content; last_draw_=time;
        ++presents; ++counters_->presents;
        if(!suppressed_) { backgrounds_->suppress(); suppressed_=true;
            if(clip_) (void)clip_->apply();
            if(tray_clip_) (void)tray_clip_->apply();
            if(layout_) layout_->start_hiding();
        }
    }
#endif
#ifndef LG_RUNTIME_CLASSIC_GLASS
    // Islands, highlight pills, pointer hotspot and the per-frame clips (UI thread).
    void update_islands() {
        const float k=float(dpi_)/96, pad=float(padding_)/k;
        const float bar_h=float(height_)/k;
        const HWND cover=cover_cut_.poll(rect_); const bool covered=cover && !cover_cut_.cut(cover);
        if(cover && !covered && !cover_logged_) { cover_logged_=true; OutputDebugStringW(L"LiquidGlass desktop switch: taskbar cut out of the cover\n"); }
        if(!cover) cover_logged_=false;
        if(desktops_) if(const int dir=desktops_->poll()) {
            if(covered) { switch_pending_=dir; switch_seen_=GetTickCount64(); layout_->hold_switch(dir); }
            else { switch_pending_=0; layout_->begin_switch(dir); }
        }
        if(switch_pending_ && (!covered || GetTickCount64()-switch_seen_>=1500)) { layout_->begin_switch(switch_pending_); switch_pending_=0; }
        const auto s=layout_->poll(float(width_)/k,bar_h,style.island_padding,style.island_merge);
        if(std::abs(s.gap-logged_gap_)>=2) { logged_gap_=s.gap; wchar_t text[96]; swprintf_s(text,L"LiquidGlass islands gap=%.1f\n",s.gap); OutputDebugStringW(text); }
        POINT cursor{}; GetCursorPos(&cursor);
        const float x=float(cursor.x-rect_.left)/k,y=float(cursor.y-rect_.top)/k;
        int target=-1;
        if(y>=0 && y<bar_h) {
            // Nearest slot within 6 DIP, so the small gaps between buttons never drop the hover.
            float best=6;
            for(size_t i=0;i<s.targets.size();++i) {
                const float d=std::max({s.targets[i].left-x,x-s.targets[i].right,0.0F});
                if(d<best || (d==0 && best>0)) { best=d; target=int(i); }
            }
        }
        last_target_=target;
        // Press and open response. The primary button state is read, never hooked. A press
        // counts only when the button went down over a slot; releasing it there is the open.
        const bool button=(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)&0x8000)!=0;
        if(button && !button_was_down_) pressed_=target>=0;
        const bool opened=!button && pressed_ && target>=0;
        if(!button) pressed_=false;
        button_was_down_=button;
        const bool pressing=pressed_ && target>=0;
        const ULONGLONG hover_now=GetTickCount64();
        if(target>=0) {
            const float c=(s.targets[size_t(target)].left+s.targets[size_t(target)].right)/2; bool found{};
            for(auto& h:recent_hover_) if(std::abs(h.first-c)<1) { h.second=hover_now; found=true; }
            if(!found) recent_hover_.push_back({c,hover_now});
        }
        std::erase_if(recent_hover_,[&](auto const& h){ return hover_now-h.second>900; });
        std::vector<lg_live::GlassRect> islands,pills; int moving=-1;
        std::array<float,lg_live::max_glass_surfaces> hover{},presence{},attention{};
        {
            const ULONGLONG now=GetTickCount64(); const float dt=std::clamp(float(now-island_tick_)/1000.0F,0.0F,0.05F); island_tick_=now;
            auto goal=s.islands;
            const bool merged=goal.size()==2 && s.gap<style.island_merge/2;
            if(merged && !merged_) merge_from_=now;
            merged_=merged;
            if(merged) {
                // The layout gives each island reaching past the other's near end by the bar's
                // height; from where they would end (natural), the near ends close the gap, then overlap.
                const float reach=goal[0].height(),a_end=goal[1].left+reach,b_end=goal[0].right-reach,gap=std::max(0.0F,b_end-a_end);
                auto ease=[](float x){ x=std::clamp(x,0.0F,1.0F); return x*x*(3-2*x); };
                const float t=float(now-merge_from_);
                const float travel=gap/2*ease(t/merge_close_ms)+(gap/2+reach)*ease((t-merge_close_ms)/merge_overlap_ms);
                goal[0].right=std::min(goal[0].right,a_end+travel); goal[1].left=std::max(goal[1].left,b_end-travel);
            }
            if(island_edges_.size()!=goal.size()) {
                island_edges_.clear(); for(auto const& r:goal) island_edges_.push_back({r.left,r.right,0,0});
            }
            for(size_t i=0;i<goal.size();++i) {
                auto& e=island_edges_[i]; auto const& r=goal[i]; constexpr float omega=14;
                e.vl+=(omega*omega*(r.left-e.left)-2*omega*e.vl)*dt; e.left+=e.vl*dt;
                e.vr+=(omega*omega*(r.right-e.right)-2*omega*e.vr)*dt; e.right+=e.vr*dt;
                if(std::abs(r.left-e.left)<0.05F && std::abs(e.vl)<0.5F) { e.left=r.left; e.vl=0; }
                if(std::abs(r.right-e.right)<0.05F && std::abs(e.vr)<0.5F) { e.right=r.right; e.vr=0; }
                const float w=std::max(e.right-e.left,r.height());
                islands.push_back({e.left,r.top+pad,w,r.height(),std::min(style.radius,r.height()/2)});
            }
        }
        for(size_t i=0;i<s.pills.size();++i) {
            // Drop and slide modes: native hover highlights (current or fading out) belong to
            // the moving shape, except steady ones (see steady_).
            if(style.hover_drop) {
                const float c=(s.pills[i].left+s.pills[i].right)/2; bool hovered{},steady{};
                for(auto const& h:recent_hover_) if(std::abs(h.first-c)<1) hovered=true;
                for(float k:steady_) if(std::abs(k-c)<1) steady=true;
                if(!hovered && !steady && s.presence[i]>0.3F) { steady_.push_back(c); steady=true; }
                if(hovered && !steady) continue;
            }
            auto const& r=s.pills[i];
            float grow=1;
            {
                const float c0=(r.left+r.right)/2; const ULONGLONG at=GetTickCount64();
                auto it=std::find_if(entrance_.begin(),entrance_.end(),[&](auto const& e){ return std::abs(e.first-c0)<1; });
                if(it==entrance_.end()) { entrance_.push_back({c0,at}); it=entrance_.end()-1; }
                const float t=std::clamp(float(at-it->second)/240.0F,0.0F,1.0F); grow=1-(1-t)*(1-t)*(1-t);
            }
            const auto pose=layout_->switch_pose((r.left+r.right)/2); // Desktop switch: slides with its button.
            const float pill_presence=s.presence[i]*grow*pose.second,pill_scale=0.6F+0.4F*grow;
            presence[pills.size()]=pill_presence; attention[pills.size()]=i<s.attention.size() ? s.attention[i] : 0.0F;
            hover[pills.size()]=!style.hover_drop && x>=r.left && x<r.right && y>=r.top && y<r.bottom ? (pressing ? press_light : 1.0F) : 0.0F;
            if(style.hover_drop==1) {
                // Round preset: the remaining highlights (the active application) take the
                // drop's resting shape, from the slot under them, instead of the native shape.
                const float c=(r.left+r.right)/2; lg_layout::Rect t=r;
                for(auto const& slot:s.targets) if(c>=slot.left && c<slot.right) t=slot;
                const float round=t.width()<t.height()*1.6F ? std::min(t.height(),t.width()+6) : 0;
                const float w=(round>0 ? round : t.width())*pill_scale, h=(round>0 ? round : t.height())*pill_scale, cy=(t.top+t.bottom)/2;
                pills.push_back({(t.left+t.right)/2-w/2+pose.first,cy-h/2+pad,w,h,std::min(h,w)/2,pill_presence});
                continue;
            }
            { const float w=r.width()*pill_scale,h=r.height()*pill_scale,cx=(r.left+r.right)/2,cy=(r.top+r.bottom)/2;
              pills.push_back({cx-w/2+pose.first,cy-h/2+pad,w,h,s.pill_radius[i]*pill_scale,pill_presence}); }
        }
        std::erase_if(entrance_,[&](auto const& e){ for(size_t i=0;i<s.pills.size();++i) if(std::abs((s.pills[i].left+s.pills[i].right)/2-e.first)<1 && s.presence[i]>0.002F) return false; return true; });
        std::erase_if(steady_,[&](float k){ for(size_t i=0;i<s.pills.size();++i) if(std::abs((s.pills[i].left+s.pills[i].right)/2-k)<1 && s.presence[i]>0.002F) return false; return true; });
        if(style.hover_drop) {
            const bool slide=style.hover_drop==2;
            // A glass drop that emerges from the hovered icon, leans toward the cursor and
            // flows between icons (critically damped springs; stretches with speed).
            const ULONGLONG now=GetTickCount64(); const float dt=std::clamp(float(now-drop_tick_)/1000.0F,0.0F,0.05F); drop_tick_=now;
            if(target>=0) {
                auto const& t=s.targets[size_t(target)];
                if(!drop_.live) { drop_.x=(t.left+t.right)/2; drop_.vx=0; drop_.width=t.width(); drop_.vw=0; drop_.scale=0; drop_.vs=0; drop_.live=true; }
                drop_.slot=t; drop_.radius=size_t(target)<s.target_radius.size() ? s.target_radius[size_t(target)] : 4.0F;
            }
            if(drop_.live) {
                auto const& t=drop_.slot; const float centre=(t.left+t.right)/2;
                // Pressed: the drop is squeezed. Opened: a velocity kick makes it swell past
                // full size once and settle (the spring is critically damped, so no ringing).
                // Slide: a native-shaped block that leans a little, fades instead of scaling.
                const float goal_x=target>=0 ? centre+(x-centre)*(slide ? 0.12F : 0.35F) : drop_.x, goal_w=t.width(), goal_s=target<0 ? 0.0F : pressing && !slide ? 0.84F : 1.0F;
                if(opened && !slide) drop_.vs+=5.0F;
                auto spring=[dt](float& v,float& vel,float goal,float omega){ vel+=(omega*omega*(goal-v)-2*omega*vel)*dt; v+=vel*dt; };
                spring(drop_.x,drop_.vx,goal_x,26); spring(drop_.width,drop_.vw,goal_w,22); spring(drop_.scale,drop_.vs,goal_s,20);
                if(target<0 && drop_.scale<0.03F) drop_.live=false;
                const float sc=std::clamp(drop_.scale,0.0F,1.15F);
                // Near-square slots get a round drop (diameter from the slot height, at most 6 DIP
                // wider than the slot); labelled buttons keep a capsule. Speed stretches it.
                const float slot_w=drop_.width,slot_h=t.height();
                const float round=slot_w<slot_h*1.6F ? std::min(slot_h,slot_w+6) : 0;
                const float base_w=round>0 ? round : slot_w, base_h=round>0 ? round : slot_h;
                const float w=std::max(2.0F,base_w*sc+std::min(16.0F,std::abs(drop_.vx)*0.025F)), h=std::max(2.0F,base_h*sc);
                const float cy=(t.top+t.bottom)/2;
                if(drop_.live && pills.size()<lg_live::max_glass_surfaces) moving=int(pills.size());
                if(slide && drop_.live && pills.size()<lg_live::max_glass_surfaces) {
                    const float bw=slot_w+std::min(10.0F,std::abs(drop_.vx)*0.02F);
                    presence[pills.size()]=std::clamp(sc,0.0F,1.0F); hover[pills.size()]=pressing ? press_light : 1.0F;
                    pills.push_back({drop_.x-bw/2,t.top+pad,bw,slot_h,std::min(drop_.radius,slot_h/2),std::clamp(sc,0.0F,1.0F)});
                } else if(drop_.live && pills.size()<lg_live::max_glass_surfaces) {
                    presence[pills.size()]=std::clamp(sc*1.5F,0.0F,1.0F); hover[pills.size()]=pressing ? press_light : 1.0F;
                    pills.push_back({drop_.x-w/2,cy-h/2+pad,w,h,std::min(h,w)/2,1.0F});
                }
            }
        }
        // Two pills lying on each other show a seam where their rims meet. A steady highlight
        // (the focused application) therefore gives way to the moving hover shape by as much as
        // that shape covers it, and comes back as the shape leaves or fades.
        if(moving>=0 && size_t(moving)<pills.size()) {
            auto const& m=pills[size_t(moving)]; const float amount=std::clamp(presence[size_t(moving)],0.0F,1.0F);
            for(size_t i=0;i<size_t(moving);++i) {
                auto& p=pills[i]; if(p.width<=0) continue;
                const float covered=std::clamp((std::min(p.left+p.width,m.left+m.width)-std::max(p.left,m.left))/p.width,0.0F,1.0F)*amount;
                presence[i]*=1-covered; p.presence*=1-covered;
            }
        }
        glass_->set_surfaces(std::move(islands),std::move(pills));
        glass_->set_hover(x,y+pad,hover,presence);
        glass_->set_attention(attention,s.attention_rgb);
        auto same=[](lg_layout::Rect a,lg_layout::Rect b){ return a.left==b.left && a.right==b.right && a.top==b.top && a.bottom==b.bottom; };
        if(clip_ && !same(s.taskbar_clip,last_taskbar_clip_)) { auto r=s.taskbar_clip; clip_->update(r.left,r.top,r.width(),r.height(),std::min(style.radius,r.height()/2)); last_taskbar_clip_=r; }
        // The tray frame moves when its width changes (icons moved to the overflow): the clip is in
        // frame-local DIPs, so follow the frame's current offset.
        float tray_offset=tray_offset_x_;
        if(tray_clip_) if(auto tray=layout_->tray_frame()) tray_offset=tray.TransformToVisual(binding_.root.XamlRoot().Content()).TransformPoint({0,0}).X;
        if(tray_clip_ && (!same(s.tray_clip,last_tray_clip_) || tray_offset!=tray_offset_x_)) {
            tray_offset_x_=tray_offset; auto r=s.tray_clip; tray_clip_->update(r.left-tray_offset_x_,r.top,r.width(),r.height(),std::min(style.radius,r.height()/2)); last_tray_clip_=r; }
    }
#endif
    void stop_source_for_test() { if(source_) source_->stop(); }
    ID3D11Texture2D* output_for_test() const { return glass_ ? glass_->output() : nullptr; }
    lg_live::w::D3D11Device& device_for_test() { return device_; }
    bool close() noexcept override {
        if(closed_) return true; bool ok=true;
#ifdef LG_RUNTIME_QUIET
        if(layout_watched_) { try { binding_.root.LayoutUpdated(layout_token_); } catch(...) {} layout_watched_=false; }
#endif
#ifdef LG_RUNTIME_OWNED_TEST
        if(trace_rate_) { try { trace_phase(0); } catch(...) {} }
#ifdef LG_RUNTIME_PROFILE
#ifdef LG_RUNTIME_CREDIT_NATIVE
        if(counters_->timing) counters_->timing->credit.report();
#else
        replay_.report();
#endif
#endif
#endif
#ifndef LG_RUNTIME_CLASSIC_GLASS
        if(layout_ && !layout_->restore()) ok=false;
        if(tray_clip_ && !tray_clip_->restore()) ok=false;
#endif
        if(clip_ && !clip_->restore()) ok=false;
        if(backgrounds_ && !backgrounds_->restore()) ok=false;
        if(policy_ && !policy_->restore()) ok=false;
        try { if(source_) source_->stop(); source_.reset(); } catch(...) { ok=false; }
        try {
            if(plane_) { unsigned index{}; if(binding_.root.Children().IndexOf(plane_,index)) binding_.root.Children().RemoveAt(index);
                UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(plane_,nullptr); }
        } catch(...) { ok=false; }
        if(!ok) return false;
        try {
#ifdef LG_RUNTIME_PROFILE
            if(counters_->timing && device_.context()) counters_->timing->finish(device_.context());
#endif
            if(sprite_) { sprite_.Brush(nullptr); sprite_.Close(); sprite_=nullptr; }
            if(brush_) { brush_.Surface(nullptr); brush_.Close(); brush_=nullptr; }
            plane_=nullptr; glass_.reset(); chain_=nullptr;
            if(device_.device()) {
                // The device survives disable/re-enable. Drop all old graph
                // bindings and submit deferred destruction once, only at close.
                device_.context()->ClearState(); device_.context()->Flush();
                // Debug diagnostics are optional and must not veto retirement.
                try {
                    auto queue=winrt::com_ptr<ID3D11InfoQueue>{};
                    if(SUCCEEDED(device_.device()->QueryInterface(__uuidof(ID3D11InfoQueue),queue.put_void())) && queue) {
                        for(UINT64 i=0;i<queue->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
                            SIZE_T size{};
                            if(FAILED(queue->GetMessage(i,nullptr,&size))) continue;
                            std::vector<unsigned char> bytes(size);
                            auto message=reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
                            if(SUCCEEDED(queue->GetMessage(i,message,&size)) && message->Severity<=D3D11_MESSAGE_SEVERITY_WARNING) ++debug_issues;
                        }
                        queue->ClearStoredMessages();
                    }
                } catch(...) { /* Diagnostic allocation failure cannot retain the surface. */ }
            }
#ifndef LG_RUNTIME_CLASSIC_GLASS
            layout_.reset(); desktops_.reset(); tray_clip_.reset();
#endif
            policy_.reset(); clip_.reset(); backgrounds_.reset(); children_.clear(); binding_.root=nullptr; binding_.backgrounds.clear();
            counters_->debug_issues+=debug_issues; ++counters_->closes; closed_=true;
#ifdef LG_RUNTIME_DRAWING_ABLATION
            drawing_ablation::writer().set(drawing_ablation::attached,0);
            drawing_ablation::writer().set(drawing_ablation::suppressed,0);
            drawing_ablation::writer().set(drawing_ablation::closed,1);
#endif
#ifdef LG_RUNTIME_ITEM_CACHE_TEST
            item_cache_test::surface_close(item_cache_slot_);
#endif
            return true;
        } catch(...) { return false; }
    }
    ~TaskbarSurface() { close(); }
};
}
