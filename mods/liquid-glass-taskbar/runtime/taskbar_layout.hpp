// Content-sized glass islands and compact highlight pills for the native taskbar.
// Reads the XAML tree (Windows 11 23H2 22631 layout, see the tree dump in
// docs/optical-glass-2026-11-08.md): TaskbarFrame > RootGrid > TaskbarFrameRepeater holds
// the buttons, each with a "BackgroundElement" Border that native hover/active states
// colour; SystemTrayFrame > SystemTrayFrameGrid holds the tray. Native highlight borders
// are hidden with their Composition visual (as the background lease does) and replaced by
// glass pills at the same place; every change is reversible and restored on stop.
#pragma once
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#ifdef LG_RUNTIME_LIT_LOG
#include <winrt/Windows.UI.Xaml.Automation.h>
#endif
#include <winrt/Windows.UI.Composition.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>
#include <windows.h>

namespace lg_layout {
namespace X=winrt::Windows::UI::Xaml;
using Preview=X::Hosting::ElementCompositionPreview;
#ifndef REG_NOTIFY_THREAD_AGNOSTIC
#define REG_NOTIFY_THREAD_AGNOSTIC 0x10000000L
#endif
// The newer taskbar (Taskbar.View 2610, 25H2 and 26H2): its tray is an item of the button row. Set by the layout of the
// taskbar's first binding; the window preview is presented differently there (lg_flyout::FlyoutManager::preview_window).
inline std::atomic<bool> newer_taskbar{};
inline double clock_ms() { LARGE_INTEGER now{},rate{}; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&rate); return double(now.QuadPart)*1000.0/double(rate.QuadPart); }
// Virtual desktop switches, from Explorer's own record of the current desktop (the registry
// key it writes as it switches); poll() is cheap until the key changes.
class DesktopWatch final {
    HKEY key_{}; HANDLE event_{}; std::vector<GUID> ids_; GUID current_{}; bool known_{};
    bool arm() { return key_ && event_ && RegNotifyChangeKeyValue(key_,FALSE,REG_NOTIFY_CHANGE_LAST_SET|REG_NOTIFY_THREAD_AGNOSTIC,event_,TRUE)==ERROR_SUCCESS; }
    bool read(GUID& current,std::vector<GUID>& ids) const {
        DWORD type{},size=sizeof(GUID);
        if(RegQueryValueExW(key_,L"CurrentVirtualDesktop",nullptr,&type,reinterpret_cast<BYTE*>(&current),&size)!=ERROR_SUCCESS || type!=REG_BINARY || size!=sizeof(GUID)) return false;
        DWORD bytes{}; if(RegQueryValueExW(key_,L"VirtualDesktopIDs",nullptr,&type,nullptr,&bytes)!=ERROR_SUCCESS || type!=REG_BINARY || bytes%sizeof(GUID)) return false;
        ids.resize(bytes/sizeof(GUID));
        return !bytes || RegQueryValueExW(key_,L"VirtualDesktopIDs",nullptr,&type,reinterpret_cast<BYTE*>(ids.data()),&bytes)==ERROR_SUCCESS;
    }
public:
    DesktopWatch() {
        if(RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops",0,KEY_QUERY_VALUE|KEY_NOTIFY,&key_)!=ERROR_SUCCESS) { key_={}; return; }
        event_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        known_=read(current_,ids_); (void)arm();
    }
    DesktopWatch(DesktopWatch const&)=delete;
    ~DesktopWatch() { if(key_) RegCloseKey(key_); if(event_) CloseHandle(event_); }
    // The current desktop's number (1 = leftmost), 0 when unknown.
    int current_number() const { if(!known_) return 0; for(size_t i=0;i<ids_.size();++i) if(IsEqualGUID(ids_[i],current_)) return int(i)+1; return 0; }
    // +1: to a desktop further right; -1: further left; 0: no switch.
    int poll() {
        if(!event_ || WaitForSingleObject(event_,0)!=WAIT_OBJECT_0) return 0;
        (void)arm();
        GUID current{}; std::vector<GUID> ids; if(!read(current,ids)) return 0;
        const bool was=known_; const GUID before=current_; current_=current; ids_=ids; known_=true;
        if(!was || IsEqualGUID(before,current)) return 0;
        int a=-1,b=-1; for(size_t i=0;i<ids.size();++i) { if(IsEqualGUID(ids[i],before)) a=int(i); if(IsEqualGUID(ids[i],current)) b=int(i); }
        return a<0 || b<0 || b>a ? 1 : -1;
    }
};
struct Rect { float left{},top{},right{},bottom{}; float width() const { return right-left; } float height() const { return bottom-top; } };

struct Snapshot {
    // Bar DIPs (origin: taskbar top-left).
    std::vector<Rect> islands;               // Buttons and tray (shader flows them together when close)
    Rect taskbar_clip{},tray_clip{};         // Clip rectangle for each frame, bar DIPs.
    std::vector<Rect> pills; std::vector<float> pill_radius,presence; // Visible native highlights.
    // Per pill: 1 when its button asks for attention (a flashed window that has not been
    // activated since), 0 otherwise; such pills are tinted with attention_rgb.
    std::vector<float> attention; std::array<float,3> attention_rgb{0.97F,0.39F,0.05F};
    std::vector<Rect> targets; std::vector<float> target_radius;      // Every highlight slot (hover targets).
    std::vector<int> target_pill;            // Index into pills, or -1.
    float gap{-1};                           // Island gap, DIPs (-1 when one island).
};

class TaskbarLayout final {
    struct Highlight { X::Controls::Border border{nullptr}; winrt::Windows::UI::Composition::Visual visual{nullptr}; bool original{}; };
    X::UIElement content_{nullptr},taskbar_frame_{nullptr},tray_frame_{nullptr};
    X::UIElement repeater_{nullptr},tray_grid_{nullptr};
    bool tray_in_row_{}; // the tray is an item of the button row (newer taskbars), not its sibling
    std::vector<X::Controls::Border> borders_;   // Current button highlight borders.
    // Parallel to borders_: an application button's visual state groups (where its
    // RequestingAttention states live) and its running indicator (whose brush in that state is
    // Windows' attention colour). Empty for the search box and the tray.
    struct Watch { std::vector<X::VisualStateGroup> groups; X::FrameworkElement indicator{nullptr}; };
    std::vector<Watch> watches_; bool attention_logged_{};
    // Parallel to borders_: the row item each border belongs to (its class name), for the off-bar note.
    std::vector<std::wstring> owners_; size_t off_logged_{}; int off_notes_{};
    std::vector<Highlight> hidden_;              // Every border we hid, for restore.
    int child_count_{-1}; ULONGLONG next_scan_{}; bool hiding_{};
    // Desktop switch (2026-11-18): the application buttons slide in from the side
    // of the new desktop and fade in, in a short wave across the row; the glass highlights take
    // the same curve (switch_pose()). Buttons that the taskbar adds within 250 ms join in.
    static constexpr float switch_ms=320,switch_fade_ms=220,switch_wave_ms=80,switch_distance=28;
    // switched_: every button touched (for restore); animated_: the ones sliding in this switch.
    // holding_: Explorer's switch cover is up; the buttons wait in the slide's first pose.
    std::vector<X::UIElement> switched_,animated_; double switch_at_{}; int switch_dir_{}; float row_left_{},row_right_{}; bool holding_{};
    template<class F> void each_app_button(F&& f) {
        const int count=X::Media::VisualTreeHelper::GetChildrenCount(repeater_);
        for(int i=0;i<count;++i) {
            auto button=X::Media::VisualTreeHelper::GetChild(repeater_,i).try_as<X::FrameworkElement>();
            if(!button || button.Visibility()!=X::Visibility::Visible || button.ActualWidth()<=0 || winrt::get_class_name(button)!=L"Taskbar.TaskListButton") continue;
            f(button);
        }
    }
    void hold_new_buttons() {
        each_app_button([&](X::FrameworkElement const& button) {
            if(std::find(switched_.begin(),switched_.end(),button)!=switched_.end()) return;
            switched_.push_back(button);
            try { Preview::SetIsTranslationEnabled(button,true); auto visual=Preview::GetElementVisual(button);
                  visual.Opacity(0); visual.Properties().InsertVector3(L"Translation",{float(switch_dir_)*switch_distance,0,0}); } catch(...) {}
        });
    }
    float wave_delay(float cx) const {
        const float w=std::max(row_right_-row_left_,1.0F),f=switch_dir_>0 ? (row_right_-cx)/w : (cx-row_left_)/w;
        return switch_wave_ms*std::clamp(f,0.0F,1.0F);
    }
    // The row keeps the items it takes out (a closed window's button, the widgets button once widgets are turned
    // off) as its children, still Visible and at their size, arranged far outside the bar at about -10000,-10000
    // until it uses them again: ItemsRepeater's recycling (seen 2026-12-14 on 26H2, Taskbar.View 2610, and on
    // 2026-12-15 on 24H2). Counted as buttons, they took a centred taskbar's island to the screen's left edge until
    // Explorer restarted.
    static bool off_bar(Rect const& r,float width,float height) { return r.right<=0 || r.bottom<=0 || r.left>=width || r.top>=height; }
    bool off_bar(Rect const& r) const {
        auto fe=content_.try_as<X::FrameworkElement>();
        return fe ? off_bar(r,float(fe.ActualWidth()),float(fe.ActualHeight())) : off_bar(r,1e9F,1e9F);
    }
    void animate_new_buttons() {
        const float elapsed=float(clock_ms()-switch_at_); if(elapsed>250) return;
        std::vector<std::pair<X::UIElement,float>> fresh;
        each_app_button([&](X::FrameworkElement const& button) {
            const auto r=bounds(button); if(off_bar(r)) return;
            row_left_=std::min(row_left_,r.left); row_right_=std::max(row_right_,r.right);
            if(std::find(animated_.begin(),animated_.end(),button)==animated_.end()) fresh.push_back({button,(r.left+r.right)/2});
        });
        for(auto const& [button,cx]:fresh) {
            animated_.push_back(button);
            if(std::find(switched_.begin(),switched_.end(),button)==switched_.end()) switched_.push_back(button);
            try {
                Preview::SetIsTranslationEnabled(button,true);
                auto visual=Preview::GetElementVisual(button); auto compositor=visual.Compositor();
                auto ease=compositor.CreateCubicBezierEasingFunction({0.33F,1.0F},{0.68F,1.0F}); // Ease-out cubic.
                const auto delay=std::chrono::microseconds(static_cast<long long>(std::max(0.0F,wave_delay(cx)-elapsed)*1000));
                auto slide=compositor.CreateScalarKeyFrameAnimation(); slide.InsertKeyFrame(0,float(switch_dir_)*switch_distance); slide.InsertKeyFrame(1,0,ease);
                slide.Duration(std::chrono::milliseconds(static_cast<long long>(switch_ms))); slide.DelayTime(delay); slide.DelayBehavior(winrt::Windows::UI::Composition::AnimationDelayBehavior::SetInitialValueBeforeDelay);
                auto fade=compositor.CreateScalarKeyFrameAnimation(); fade.InsertKeyFrame(0,0); fade.InsertKeyFrame(1,1,ease);
                fade.Duration(std::chrono::milliseconds(static_cast<long long>(switch_fade_ms))); fade.DelayTime(delay); fade.DelayBehavior(winrt::Windows::UI::Composition::AnimationDelayBehavior::SetInitialValueBeforeDelay);
                visual.StartAnimation(L"Translation.X",slide); visual.StartAnimation(L"Opacity",fade);
            } catch(...) {}
        }
    }
    void settle_switched() noexcept {
        for(auto const& button:switched_) try { auto visual=Preview::GetElementVisual(button);
            visual.StopAnimation(L"Translation.X"); visual.StopAnimation(L"Opacity"); visual.Opacity(1); visual.Properties().InsertVector3(L"Translation",{0,0,0}); } catch(...) {}
        switched_.clear(); animated_.clear(); holding_=false;
    }
    static void collect(X::UIElement const& from,std::wstring_view name,int depth,std::vector<X::Controls::Border>& out) {
        if(!from || depth<0 || from.Visibility()!=X::Visibility::Visible) return;
        if(auto fe=from.try_as<X::FrameworkElement>(); fe && fe.Name()==name) {
            if(auto border=fe.try_as<X::Controls::Border>()) { out.push_back(border); return; }
        }
        const int count=X::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) collect(X::Media::VisualTreeHelper::GetChild(from,i).try_as<X::UIElement>(),name,depth-1,out);
    }
    static X::FrameworkElement named(X::UIElement const& from,std::wstring_view name,int depth) {
        if(!from || depth<0) return nullptr;
        if(auto fe=from.try_as<X::FrameworkElement>(); fe && fe.Name()==name && fe.ActualWidth()>0) return fe;
        const int count=X::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i)
            if(auto found=named(X::Media::VisualTreeHelper::GetChild(from,i).try_as<X::UIElement>(),name,depth-1)) return found;
        return nullptr;
    }
    static X::UIElement typed(X::UIElement const& from,std::wstring_view type,int depth) {
        if(!from || depth<0) return nullptr;
        if(winrt::get_class_name(from)==type) return from;
        const int count=X::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i)
            if(auto found=typed(X::Media::VisualTreeHelper::GetChild(from,i).try_as<X::UIElement>(),type,depth-1)) return found;
        return nullptr;
    }
    Rect bounds(X::FrameworkElement const& fe) const {
        const auto p=fe.TransformToVisual(content_).TransformPoint({0,0});
        return {p.X,p.Y,p.X+float(fe.ActualWidth()),p.Y+float(fe.ActualHeight())};
    }
    void hide(X::Controls::Border const& border) {
        for(auto const& h:hidden_) if(h.border==border) return;
        auto visual=Preview::GetElementVisual(border);
        hidden_.push_back({border,visual,visual.IsVisible()});
        visual.IsVisible(false);
    }
    static void state_groups(X::UIElement const& from,int depth,std::vector<X::VisualStateGroup>& out) {
        if(!from || depth<0) return;
        if(auto fe=from.try_as<X::FrameworkElement>())
            if(auto groups=X::VisualStateManager::GetVisualStateGroups(fe)) for(auto const& g:groups) out.push_back(g);
        const int count=X::Media::VisualTreeHelper::GetChildrenCount(from);
        for(int i=0;i<count;++i) state_groups(X::Media::VisualTreeHelper::GetChild(from,i).try_as<X::UIElement>(),depth-1,out);
    }
    // The button is in one of Windows' RequestingAttention states (RequestingAttention,
    // RequestingAttentionMulti, WindowSharingRequestingAttention and their pointer-over and
    // pressed forms).
    static bool attention(Watch const& w) {
        for(auto const& g:w.groups) if(auto state=g.CurrentState()) if(std::wstring_view(state.Name()).find(L"RequestingAttention")!=std::wstring_view::npos) return true;
        return false;
    }
    static bool brush_rgb(X::Media::Brush const& brush,std::array<float,3>& rgb) {
        auto solid=brush ? brush.try_as<X::Media::SolidColorBrush>() : nullptr; if(!solid) return false;
        const auto c=solid.Color(); if(c.A<0x40) return false;
        rgb={c.R/255.0F,c.G/255.0F,c.B/255.0F}; return true;
    }
    static bool indicator_rgb(X::FrameworkElement const& indicator,std::array<float,3>& rgb) {
        if(!indicator) return false;
        if(auto shape=indicator.try_as<X::Shapes::Shape>()) return brush_rgb(shape.Fill(),rgb);
        if(auto border=indicator.try_as<X::Controls::Border>()) return brush_rgb(border.Background(),rgb);
        if(auto control=indicator.try_as<X::Controls::Control>()) return brush_rgb(control.Background(),rgb);
        return false;
    }
    static void note(std::wstring const& line) {
        OutputDebugStringW(line.c_str());
        wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
        FILE* file{}; if(_wfopen_s(&file,(std::wstring(temp)+L"LiquidGlass-flyout.txt").c_str(),L"a, ccs=UTF-8") || !file) return;
        SYSTEMTIME t{}; GetLocalTime(&t); wchar_t time[24]{}; swprintf_s(time,L"%02u:%02u:%02u.%03u ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
        if(fseek(file,0,SEEK_END)==0 && ftell(file)<(1L<<20)) { fputws(time,file); fputws(line.c_str(),file); }
        fclose(file);
    }
#ifdef LG_RUNTIME_LIT_LOG
    // build.ps1 -LitLog (2026-12-23, never in a release): two highlights stayed on the owner's taskbar, one on a window
    // that was no longer active. Written down once per spell when two or more application buttons stay lit for 2 s with
    // the pointer off them and no attention asked for: each one's visual states, brush, the window's process and whether
    // it is in front; and once more when the spell ends. No window titles.
    ULONGLONG lit_since_{}; bool lit_told_{}; int lit_notes_{};
    std::wstring lit_trace_; int lit_traces_{}; // -LitLog 2: every change of the application buttons' highlights.
    static std::wstring process_of(HWND window) {
        DWORD pid{}; if(!window || !GetWindowThreadProcessId(window,&pid)) return L"?";
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid); if(!process) return L"?";
        wchar_t path[MAX_PATH]{}; DWORD size=MAX_PATH; const bool ok=QueryFullProcessImageNameW(process,0,path,&size)!=FALSE; CloseHandle(process);
        const std::wstring full=ok ? path : L"?"; const auto cut=full.rfind(L'\\'); return cut==std::wstring::npos ? full : full.substr(cut+1);
    }
    static bool lit_preview_up() {
        for(HWND w=FindWindowExW(nullptr,nullptr,L"XamlExplorerHostIslandWindow",nullptr);w;w=FindWindowExW(nullptr,w,L"XamlExplorerHostIslandWindow",nullptr))
            if(GetWindowThreadProcessId(w,nullptr)==GetCurrentThreadId() && IsWindowVisible(w) && GetWindowTextLengthW(w)==0) return true;
        return false;
    }
    void lit_note(std::vector<size_t> const& lit,ULONGLONG lasted) {
        const HWND front=GetForegroundWindow(); wchar_t cls[64]{}; if(front) GetClassNameW(front,cls,64);
        wchar_t head[200]; swprintf_s(head,L"LiquidGlass lit buttons: %zu for %llu ms; in front %.40s %.40s (0x%llx), remote session %d",lit.size(),lasted,process_of(front).c_str(),cls,
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(front)),GetSystemMetrics(SM_REMOTESESSION));
        std::wstring line(head);
        for(size_t b:lit) {
            auto const& border=borders_[b]; std::wstring id=L"?";
            for(X::DependencyObject up=border;up;up=X::Media::VisualTreeHelper::GetParent(up))
                if(winrt::get_class_name(up)==L"Taskbar.TaskListButton") { id=X::Automation::AutomationProperties::GetAutomationId(up); break; }
            HWND window{}; if(const auto at=id.find(L"0x");at!=std::wstring::npos) window=reinterpret_cast<HWND>(static_cast<uintptr_t>(wcstoull(id.c_str()+at,nullptr,16)));
            const auto r=bounds(border); unsigned argb{}; if(auto solid=border.Background().try_as<X::Media::SolidColorBrush>()) { const auto c=solid.Color(); argb=(unsigned(c.A)<<24)|(unsigned(c.R)<<16)|(unsigned(c.G)<<8)|c.B; }
            wchar_t row[260]; swprintf_s(row,L"; [%.60s %.40s%s at %.0f..%.0f brush %08X opacity %.2f states",id.c_str(),window ? process_of(window).c_str() : L"-",window && window==front ? L" (front)" : L"",r.left,r.right,argb,border.Opacity());
            line+=row;
            if(b<watches_.size()) for(auto const& g:watches_[b].groups) if(auto state=g.CurrentState()) { line+=L" "; line+=std::wstring(g.Name())+L"="+std::wstring(state.Name()); }
            line+=L"]";
        }
        if(line.size()>1800) line.resize(1800); note(line+L"\n");
    }
    void watch_lit(std::vector<size_t> const& lit) {
        const ULONGLONG now=GetTickCount64();
        if(lit.size()<2) {
            if(lit_told_) { wchar_t row[120]; swprintf_s(row,L"LiquidGlass lit buttons: over after %llu ms\n",now-lit_since_); note(row); }
            lit_since_=0; lit_told_=false; return;
        }
        if(!lit_since_) lit_since_=now;
        if(lit_told_ || now-lit_since_<2000 || lit_notes_>=100) return;
        lit_told_=true; ++lit_notes_; lit_note(lit,now-lit_since_);
    }
#endif
    void scan() {
        borders_.clear(); watches_.clear(); owners_.clear();
        const int count=X::Media::VisualTreeHelper::GetChildrenCount(repeater_);
        child_count_=count;
        for(int i=0;i<count;++i) {
            auto button=X::Media::VisualTreeHelper::GetChild(repeater_,i).try_as<X::UIElement>();
            if(!button || button.Visibility()!=X::Visibility::Visible) continue;
            const auto type=winrt::get_class_name(button); const bool app=type==L"Taskbar.TaskListButton";
            for(auto name:{L"BackgroundElement",L"SearchPillBackgroundElement"})
                if(auto fe=named(button,name,4)) if(auto border=fe.try_as<X::Controls::Border>()) {
                    borders_.push_back(border); owners_.push_back(std::wstring(type)); if(hiding_) hide(border);
                    Watch w; if(app) { try { state_groups(button,3,w.groups); w.indicator=named(button,L"RunningIndicator",8); } catch(...) {} }
                    watches_.push_back(std::move(w));
                }
        }
        // Tray: notification icons, chevron, clock and quick-settings buttons.
        if(tray_grid_) {
            std::vector<X::Controls::Border> tray; collect(tray_grid_,L"BackgroundBorder",12,tray);
            for(auto const& border:tray) { borders_.push_back(border); owners_.push_back(L"tray"); watches_.push_back({}); if(hiding_) hide(border); }
        }
    }
    static float presence(X::Controls::Border const& border,bool search) {
        if(search) return 1.0F; // The search box pill is always drawn.
        float alpha=0;
        if(auto brush=border.Background()) {
            if(auto solid=brush.try_as<X::Media::SolidColorBrush>()) alpha=solid.Color().A/255.0F*float(solid.Opacity());
            else alpha=float(brush.Opacity());
        }
        alpha*=float(border.Opacity());
        // Native highlights are faint (a few percent alpha); full presence from ~6 %.
        return std::clamp(alpha*16.0F,0.0F,1.0F);
    }
public:
    explicit TaskbarLayout(X::Controls::Grid const& root) {
        content_=root.XamlRoot().Content();
        taskbar_frame_=X::Media::VisualTreeHelper::GetParent(root).try_as<X::UIElement>();
        repeater_=root.Children().GetAt(1);
        // SystemTray.SystemTrayFrame is a sibling of TaskbarFrame under the content root (23H2).
        if(auto parent=X::Media::VisualTreeHelper::GetParent(taskbar_frame_).try_as<X::UIElement>()) {
            const int count=X::Media::VisualTreeHelper::GetChildrenCount(parent);
            for(int i=0;i<count;++i) {
                auto child=X::Media::VisualTreeHelper::GetChild(parent,i).try_as<X::UIElement>();
                if(child && winrt::get_class_name(child)==L"SystemTray.SystemTrayFrame") tray_frame_=child;
            }
        }
        // The newer taskbar (seen 2026-12-04 on 26H2 26300.10075, Taskbar.View 2610.27000) hosts it in the button row
        // itself, as the row's last item: TaskbarFrameRepeater > TaskbarExtensionElement > ContentPresenter >
        // SystemTray.SystemTrayFrame. Not found there, the tray had no island and the row's clip (the buttons'
        // island) hid it. When the tray is in the row, the row's clip reaches over it too (poll).
        if(!tray_frame_ && repeater_) { tray_frame_=typed(repeater_,L"SystemTray.SystemTrayFrame",3); tray_in_row_=bool(tray_frame_); }
        if(tray_frame_) tray_grid_=named(tray_frame_,L"SystemTrayFrameGrid",2);
        newer_taskbar=tray_in_row_;
        { wchar_t line[160]{}; swprintf_s(line,L"LiquidGlass taskbar layout: tray %s%s\n",!tray_frame_ ? L"not found" : tray_in_row_ ? L"in the button row" : L"beside the button row",
              tray_frame_ && !tray_grid_ ? L", its grid not found" : L""); note(line); }
        if(!content_ || !taskbar_frame_ || !repeater_) throw winrt::hresult_error(E_FAIL,L"taskbar layout identity");
    }
    TaskbarLayout(TaskbarLayout const&)=delete;
    // Explorer covers the screen for this switch: the buttons wait, hidden, in the first pose.
    void hold_switch(int dir) {
        settle_switched(); switch_at_=0; switch_dir_=dir; holding_=true;
        try { hold_new_buttons(); } catch(...) {}
    }
    void begin_switch(int dir) {
        if(!holding_) settle_switched();
        holding_=false; animated_.clear(); switch_at_=clock_ms(); switch_dir_=dir; row_left_=1e9F; row_right_=-1e9F;
        try { animate_new_buttons(); } catch(...) {}
    }
    // The glass highlight's x offset (DIPs) and opacity for a highlight centred at cx.
    std::pair<float,float> switch_pose(float cx) const {
        if(holding_) return {float(switch_dir_)*switch_distance,0.0F};
        if(!switch_at_) return {0.0F,1.0F};
        const float e=float(clock_ms()-switch_at_)-wave_delay(cx);
        const float t=std::clamp(e/switch_ms,0.0F,1.0F),f=std::clamp(e/switch_fade_ms,0.0F,1.0F);
        auto ease=[](float x){ return 1-(1-x)*(1-x)*(1-x); };
        return {float(switch_dir_)*switch_distance*(1-ease(t)),ease(f)};
    }
    // Hide native highlights only once the glass is presenting.
    void start_hiding() { if(hiding_) return; hiding_=true; for(auto const& border:borders_) hide(border); }
    X::UIElement taskbar_frame() const { return taskbar_frame_; }
    // The button row: clipping it leaves the glass plane (a RootGrid child) unclipped.
    X::UIElement button_row() const { return repeater_; }
    X::UIElement tray_frame() const { return tray_frame_; }
    // Bar DIPs; width is the bar width in DIPs. pad: island end padding; merge: islands
    // whose gap is under half the smooth-union radius are one capsule (clips merge too).
    Snapshot poll(float bar_width,float bar_height,float pad=10,float merge=96) {
        if(X::Media::VisualTreeHelper::GetChildrenCount(repeater_)!=child_count_ || GetTickCount64()>=next_scan_) {
            scan(); next_scan_=GetTickCount64()+500;
        }
        if(holding_) { try { hold_new_buttons(); } catch(...) {} }
        else if(switch_at_) {
            if(clock_ms()-switch_at_>switch_ms+switch_wave_ms+100) { switch_at_=0; switched_.clear(); animated_.clear(); }
            else { try { animate_new_buttons(); } catch(...) {} }
        }
        Snapshot s;
        constexpr float inset=3,edge=2;
        Rect buttons{1e9F,0,-1e9F,0};
#ifdef LG_RUNTIME_LIT_LOG
        std::vector<size_t> lit; POINT lit_at{}; GetCursorPos(&lit_at); std::wstring lit_trace;
        // The pointer counts only on the bar itself: above it, a lit button is not lit by it (seen on the VM).
        RECT lit_bar{}; const bool lit_over=GetWindowRect(FindWindowW(L"Shell_TrayWnd",nullptr),&lit_bar) && PtInRect(&lit_bar,lit_at);
        const float lit_x=float(lit_at.x-lit_bar.left);
#endif
        bool any_attention{}; size_t off{},off_first=SIZE_MAX; Rect off_r{};
        for(size_t b=0;b<borders_.size();++b) {
            auto const& border=borders_[b];
            if(border.ActualWidth()<=0 || border.ActualHeight()<=0) continue;
            const auto r=bounds(border);
            if(off_bar(r,bar_width,bar_height)) { if(!off++) { off_first=b; off_r=r; } continue; } // Recycled (off_bar()).
            const bool search=border.Name()==L"SearchPillBackgroundElement";
            const bool tray_border=border.Name()==L"BackgroundBorder";
            if(!tray_border) { buttons.left=std::min(buttons.left,r.left); buttons.right=std::max(buttons.right,r.right); }
            const Rect pill{r.left+1,r.top+1,r.right-1,r.bottom-1};
            const float radius=std::min(search ? 16.0F : 10.0F,pill.height()/2);
            const float p=presence(border,search);
            int index=-1;
            if(p>0.002F && s.pills.size()<7) {
                index=int(s.pills.size()); s.pills.push_back(pill); s.pill_radius.push_back(radius); s.presence.push_back(p);
                bool asks{}; if(b<watches_.size() && !watches_[b].groups.empty()) { try { asks=attention(watches_[b]); if(asks) indicator_rgb(watches_[b].indicator,s.attention_rgb); } catch(...) {} }
                s.attention.push_back(asks ? 1.0F : 0.0F); any_attention|=asks;
#ifdef LG_RUNTIME_LIT_LOG
                if(LG_RUNTIME_LIT_LOG>1 && b<owners_.size() && owners_[b]==L"Taskbar.TaskListButton") { wchar_t t[64]; swprintf_s(t,L" %.0f=%.1f%s",r.left,p,asks ? L"!" : L""); lit_trace+=t; }
                // Not the button under the pointer, nor, while a window preview is up, the hovered one it belongs to (Windows
                // keeps it in a PointerOver state while the pointer is on the preview).
                if(p>0.3F && b<owners_.size() && owners_[b]==L"Taskbar.TaskListButton" && (!asks || LG_RUNTIME_LIT_LOG>1)) {
                    const auto view=content_.XamlRoot(); const float k=view ? float(view.RasterizationScale()) : 1.0F;
                    if(!lit_over || lit_x<r.left*k || lit_x>r.right*k) {
                        bool hovered{}; if(b<watches_.size()) try { for(auto const& g:watches_[b].groups) if(auto state=g.CurrentState()) hovered|=std::wstring_view(state.Name()).find(L"PointerOver")!=std::wstring_view::npos; } catch(...) {}
                        if(!hovered || !lit_preview_up()) lit.push_back(b);
                    }
                }
#endif
            }
            if(!search) { s.targets.push_back(pill); s.target_radius.push_back(radius); s.target_pill.push_back(index); }
        }
#ifdef LG_RUNTIME_LIT_LOG
        try { watch_lit(lit); } catch(...) {}
        if(LG_RUNTIME_LIT_LOG>1 && lit_trace!=lit_trace_ && lit_traces_<300) { ++lit_traces_; lit_trace_=lit_trace; if(lit_trace.size()>400) lit_trace.resize(400); note(L"LiquidGlass lit trace:"+lit_trace+L"\n"); }
#endif
        if(off!=off_logged_ && off_notes_<12) {
            ++off_notes_; off_logged_=off; wchar_t line[320];
            if(off) swprintf_s(line,L"LiquidGlass taskbar row: %zu recycled item(s) off the bar left out, first %s @%.1f,%.1f %.1fx%.1f; buttons %.1f..%.1f of %.1f\n",
                off,off_first<owners_.size() ? owners_[off_first].c_str() : L"?",off_r.left,off_r.top,off_r.width(),off_r.height(),buttons.left,buttons.right,bar_width);
            else swprintf_s(line,L"LiquidGlass taskbar row: no recycled item off the bar; buttons %.1f..%.1f of %.1f\n",buttons.left,buttons.right,bar_width);
            note(line);
        }
        if(any_attention!=attention_logged_) {
            attention_logged_=any_attention; wchar_t line[128];
            if(any_attention) swprintf_s(line,L"LiquidGlass taskbar attention: tinted, colour %.0f,%.0f,%.0f\n",s.attention_rgb[0]*255,s.attention_rgb[1]*255,s.attention_rgb[2]*255);
            else swprintf_s(line,L"LiquidGlass taskbar attention: none\n");
            note(line);
        }
        Rect tray{1e9F,0,-1e9F,0};
        if(tray_grid_) {
            const int count=X::Media::VisualTreeHelper::GetChildrenCount(tray_grid_);
            for(int i=0;i<count;++i) {
                auto fe=X::Media::VisualTreeHelper::GetChild(tray_grid_,i).try_as<X::FrameworkElement>();
                if(!fe || fe.ActualWidth()<=0 || fe.Visibility()!=X::Visibility::Visible || fe.Name()==L"ShowDesktopStack") continue;
                const auto r=bounds(fe); tray.left=std::min(tray.left,r.left); tray.right=std::max(tray.right,r.right);
            }
        }
        const float top=inset,bottom=bar_height-inset;
        auto clampx=[&](Rect r){ r.left=std::max(edge,r.left-pad); r.right=std::min(bar_width-edge,r.right+pad); r.top=top; r.bottom=bottom; return r; };
        const bool has_buttons=buttons.right>buttons.left, has_tray=tray.right>tray.left;
        Rect a=has_buttons ? clampx(buttons) : Rect{}, b=has_tray ? clampx(tray) : Rect{};
        if(has_buttons && has_tray) s.gap=b.left-a.right;
        if(has_buttons && has_tray) {
            // Two islands always; the shader's smooth union flows them together. Once fused
            // (gap under half the union radius) both frames share one clip.
            s.islands={a,b}; s.taskbar_clip=a; s.tray_clip=b;
            // The tray inside the row is clipped by the row's clip too: it reaches over both islands (the tray's own
            // clip still holds the tray to its island; the gap between them is empty).
            if(tray_in_row_) s.taskbar_clip=Rect{std::min(a.left,b.left),top,std::max(a.right,b.right),bottom};
            if(s.gap<merge/2) {
                // Full bar: one capsule. Each island reaches past the other's near end by two
                // cap radii, so the overlap is full height and the union has straight sides;
                // the island springs make the neck grow and fill rather than jump.
                Rect m{std::min(a.left,b.left),top,std::max(a.right,b.right),bottom}; s.taskbar_clip=m; s.tray_clip=m;
                const float reach=(bottom-top);
                s.islands[0].right=b.left+reach; s.islands[1].left=a.right-reach;
            }
        }
        else {
            Rect m=has_buttons ? a : b; if(has_buttons && has_tray) { m.left=std::min(a.left,b.left); m.right=std::max(a.right,b.right); }
            if(!has_buttons && !has_tray) m={edge,top,bar_width-edge,bottom};
            s.islands={m}; s.taskbar_clip=m; s.tray_clip=m;
        }
        return s;
    }
    bool restore() noexcept {
        settle_switched(); switch_at_=0;
        bool ok=true;
        for(auto it=hidden_.rbegin();it!=hidden_.rend();++it) {
            try { if(Preview::GetElementVisual(it->border)==it->visual) it->visual.IsVisible(it->original); } catch(...) { ok=false; }
        }
        hidden_.clear(); borders_.clear(); return ok;
    }
    ~TaskbarLayout() { restore(); }
};
}
