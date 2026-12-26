// M5 S4 (docs/m5-s4-tooltips-2026-11-24.md): glass behind the taskbar's tooltips, and since 2026-12-02 the
// tray overflow flyout's (its own island on the same thread; see Manager::read_overflow), and since 2026-12-24 the
// window preview's (a title that is cut off, the close button; its island too: see Manager::loaded).
// A taskbar tooltip is a ToolTip of the taskbar's own thread, an open popup of the taskbar's
// XamlRoot shown in a small windowed popup (Xaml_WindowedPopupClass, 164x52 px for a card of
// 122.4x32 DIP at 125 %), so the runtime reaches it without a locator. The 2026-11-24 survey found
// the same structure in all twelve tooltips across Start, pinned apps, the tray and the clock:
//   ToolTip (AcrylicBrush, stroke #0F000000, corners 4, padding 9,6,9,8, border 1)
//     > ContentPresenter #LayoutRoot (the same, bound to the ToolTip's; a shadow)
//       > TextBlock, or StackPanel > TextBlock
// Nothing in the template is a panel a plane could go into, so the glass is the card's background:
// a brush of ours (a XamlCompositionBrushBase whose composition brush shows the glass's swap chain,
// placed so the window's texture lines up) set as the ToolTip's Background, which the template
// passes to #LayoutRoot; given back at close.
// XAML keeps one ToolTip per owner and shows it again and again. An implicit style for ToolTip in
// the thread's application resources (in place of the thread's own, based on it) catches each new
// one as it is styled; from then on it is followed by its Loaded and Unloaded and kept hidden by its
// XAML Opacity between showings, so a showing starts hidden; it shows with the first glass frame (a
// XAML fade of 100 ms), and natively 400 ms after it was loaded without one. A ToolTip the style did
// not reach (made before the session) is found among the taskbar root's open popups and gets glass
// over its native card first. Round: capsule corners (the largest radius at which its text stays
// 4 DIP inside the arc), no stroke colour, no shadow; classic: its own corner and stroke.
#pragma once
#include "menu_surface.hpp"
#include <winrt/Windows.UI.Xaml.Media.Animation.h>

namespace lg_tip {
namespace UI=winrt::Windows::UI;
using ToolTip=UI::Xaml::Controls::ToolTip; using lg_menu::Kept;
inline std::atomic<unsigned> logs{},faults{},summaries{};
inline bool quiet{}; // the taskbar's thread only
inline void note(std::wstring const& what) noexcept {
    if(logs>=600) return; ++logs;
    try { wchar_t row[360]{}; swprintf_s(row,L"tip %.300s t=%.1f\n",what.c_str(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
}
inline void detail(std::wstring const& what) noexcept { if(!quiet) note(what); }
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"fault %s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"fault %s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"fault %s: not an hresult",where); }
    note(row);
}
// The card's background: the glass's composition brush, while an element uses it.
struct GlassBrush : UI::Xaml::Media::XamlCompositionBrushBaseT<GlassBrush> {
    UI::Composition::CompositionBrush inner{nullptr};
    explicit GlassBrush(UI::Composition::CompositionBrush brush):inner(std::move(brush)) {}
    void OnConnected() { if(inner) this->CompositionBrush(inner); }
    void OnDisconnected() { this->CompositionBrush(nullptr); }
};

// The glass behind one tooltip, on the taskbar's thread.
class Surface final {
    // win_: the popup window; rect_: its part on its monitor, captured and drawn; cut_x_, cut_y_:
    // DIPs of the window left and above that part. ox_, oy_: the card's origin in that part (DIPs).
    HWND top_{}; RECT win_{},rect_{}; float scale_{1},cut_x_{},cut_y_{}; UINT tw_{},th_{};
    ToolTip tip_{nullptr}; UI::Xaml::Controls::ContentPresenter layout_{nullptr};
    std::vector<Kept> kept_; UI::Xaml::UIElement shadowed_{nullptr}; UI::Xaml::Media::Shadow shadow_{nullptr};
    bool cleared_{},closed_{},measured_{}; float mx_{},my_{},ox_{},oy_{},cw_{},ch_{};
    lg_live::w::D3D11Device& device_; lg_runtime::CaptureItemCache& cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    UI::Composition::CompositionSurfaceBrush surface_brush_{nullptr}; UI::Xaml::Media::Brush brush_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_; uint64_t applied_style_{}; ULONGLONG started_{}; float light_x_{},light_y_{};
    lg_live::GlassRect glass_rect_{}; // drawn part's DIPs
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    // The shoulder (the refracting band at the edge) at most half the card's height: a tooltip is 32 DIP tall.
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; s.shoulder=std::min(s.shoulder,std::min(classic() ? 24.0F : 1000.0F,glass_rect_.height/2)); return s; }
    void place() {
        if(measured_) { ox_=mx_-cut_x_; oy_=my_-cut_y_; return; }
        ox_=std::max(0.0F,(float(win_.right-win_.left)/scale_-cw_)/2)-cut_x_; oy_=std::max(0.0F,(float(win_.bottom-win_.top)/scale_-ch_)/2)-cut_y_; }
    // The card's place in its window, from its place in the taskbar's island (the window's origin
    // is the island's) and the popup window's; centred when that is not plausible.
    // screen: an island that covers its monitor (the window preview's), whose window may have no size.
    void measure(HWND island,RECT const* screen) {
        RECT ir{}; if(screen) ir=*screen; else if(!island || !GetWindowRect(island,&ir)) { detail(L"placed centred: no island window"); return; }
        const auto p=tip_.TransformToVisual(nullptr).TransformPoint({0,0});
        const float x=(float(ir.left)+p.X*scale_-float(win_.left))/scale_,y=(float(ir.top)+p.Y*scale_-float(win_.top))/scale_;
        const float ww=float(win_.right-win_.left)/scale_,wh=float(win_.bottom-win_.top)/scale_;
        measured_=x>=-1 && y>=-1 && x+cw_<=ww+1 && y+ch_<=wh+1; if(measured_) { mx_=std::max(0.0F,x); my_=std::max(0.0F,y); }
        swprintf_s(measured_text_,L"card in the window: measured %.1f,%.1f (%s), centred %.1f,%.1f, window %.1fx%.1f DIP",x,y,measured_ ? L"used" : L"not plausible",(ww-cw_)/2,(wh-ch_)/2,ww,wh);
    }
    wchar_t measured_text_[220]{}; // logged once the surface is made (a window not yet placed is tried again every tick)
    // What the card shows, for the radius: each visible leaf's box (a text by its letters' width).
    void leaves(UI::Xaml::DependencyObject const& at,int depth,std::vector<lg_live::GlassRect>& out) const {
        if(!at || depth<0 || out.size()>=32) return;
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        if(auto fe=at.try_as<UI::Xaml::FrameworkElement>(); fe && fe!=tip_ && fe!=layout_) {
            if(fe.Visibility()!=UI::Xaml::Visibility::Visible || fe.Opacity()<=0.01) return;
            if(count==0 && fe.ActualWidth()>0 && fe.ActualHeight()>0) {
                const auto o=fe.TransformToVisual(tip_).TransformPoint({0,0}); float x0=o.X,x1=o.X+float(fe.ActualWidth());
                if(auto text=at.try_as<UI::Xaml::Controls::TextBlock>()) {
                    const auto m=text.Margin(); const float used=std::min(x1-x0,float(text.DesiredSize().Width-m.Left-m.Right));
                    if(used>0) { const auto a=text.TextAlignment(); if(a==UI::Xaml::TextAlignment::Right || a==UI::Xaml::TextAlignment::End) x0=x1-used; else if(a==UI::Xaml::TextAlignment::Center) { x0+=(x1-x0-used)/2; x1=x0+used; } else x1=x0+used; }
                }
                out.push_back({x0,o.Y,x1-x0,float(fe.ActualHeight()),0});
            }
        }
        for(int i=0;i<count;++i) leaves(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth-1,out);
    }
    static bool fits(float ix,float iy,float R,float clearance) {
        if(ix>=R || iy>=R) return true;
        return std::hypot(R-ix,R-iy)<=R-clearance;
    }
    // Round: the largest radius within the style's and half the card's shorter side at which every
    // leaf stays 4 DIP inside the arc (a one-line tooltip becomes a capsule). Classic: its corner.
    float radius() const {
        const float native=std::max(0.0F,float(tip_.CornerRadius().TopLeft));
        if(classic()) return std::min(native,std::min(cw_,ch_)/2);
        std::vector<lg_live::GlassRect> boxes; leaves(tip_,20,boxes);
        constexpr float clearance=4.0F;
        for(float r=std::min(lg_flyout::style().radius,std::min(cw_,ch_)/2);r>native;r-=0.5F) {
            bool all=true;
            for(auto const& b:boxes) { const float l=b.left,t=b.top,rr=cw_-(b.left+b.width),bb=ch_-(b.top+b.height);
                if(!fits(l,t,r,clearance) || !fits(rr,t,r,clearance) || !fits(rr,bb,r,clearance) || !fits(l,bb,r,clearance)) { all=false; break; } }
            if(all) return r;
        }
        return native;
    }
    // The brush shows the drawn part's texture: its pixels at the window's scale, the card's
    // background area at the brush's origin (inside the border unless the background reaches under it).
    void place_brush() {
        float ix=0,iy=0;
        if(layout_.BackgroundSizing()==UI::Xaml::Controls::BackgroundSizing::InnerBorderEdge) { const auto b=layout_.BorderThickness(); ix=float(b.Left); iy=float(b.Top); }
        surface_brush_.Offset({-(ox_+ix),-(oy_+iy)});
    }
    template<class Set> void keep(UI::Xaml::DependencyObject const& owner,UI::Xaml::DependencyProperty const& property,Set&& set) { kept_.push_back(Kept::of(owner,property)); set(); }
    bool over_flyout_{},lend_seen_{}; unsigned lend_base_{};
public:
    unsigned presents{};
    HWND top() const { return top_; }
    void over_flyout() { over_flyout_=true; } // a tooltip of the tray flyout's island
    // placed: the card must be where its island says (a tooltip's window is shown at -5,1378 first
    // and moved to its place about 3 ms later: a surface made there was made again).
    Surface(ToolTip tip,HWND top,HWND island,lg_live::w::D3D11Device& device,lg_runtime::CaptureItemCache& cache,lg_runtime::Policies& policies,bool placed,bool screen_island):top_(top),tip_(std::move(tip)),device_(device),cache_(cache) {
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        try {
        demand(tip_ && tip_.IsLoaded(),L"tip loaded");
        demand(UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(tip_)>0,L"tip template");
        layout_=UI::Xaml::Media::VisualTreeHelper::GetChild(tip_,0).try_as<UI::Xaml::Controls::ContentPresenter>(); demand(bool(layout_),L"tip card identity");
        demand(tip_.Background() && std::wstring_view(get_class_name(tip_.Background())).ends_with(L"AcrylicBrush") && layout_.Background()==tip_.Background(),L"tip card material");
        demand(IsWindowVisible(top_) && GetWindowRect(top_,&win_),L"tip window");
        const UINT dpi=GetDpiForWindow(top_); demand(dpi>0,L"tip dpi"); scale_=float(dpi)/96;
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(top_,MONITOR_DEFAULTTONEAREST),&info),L"tip monitor");
        demand(IntersectRect(&rect_,&win_,&info.rcMonitor)!=0,L"tip window off its monitor");
        cut_x_=float(rect_.left-win_.left)/scale_; cut_y_=float(rect_.top-win_.top)/scale_;
        tw_=UINT(rect_.right-rect_.left); th_=UINT(rect_.bottom-rect_.top); demand(tw_>=16 && th_>=16 && tw_<=4096 && th_<=4096,L"tip extent");
        cw_=float(tip_.ActualWidth()); ch_=float(tip_.ActualHeight()); demand(cw_>=12 && ch_>=12,L"tip card bounds");
        demand(float(tw_)>=cw_*scale_-2 && float(th_)>=ch_*scale_-2,L"tip window smaller than its card");
        measure(island,screen_island ? &info.rcMonitor : nullptr); demand(measured_ || !placed,L"tip window not placed yet"); place(); if(measured_text_[0]) detail(measured_text_);
        glass_rect_={ox_,oy_,cw_,ch_,radius()};
        policy_=policies.acquire(top_);
        source_=std::make_unique<lg_live::MonitorSource>(device_,rect_,false,&cache_,0,top_);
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
        auto compositor=ElementCompositionPreview::GetElementVisual(tip_).Compositor();
        UI::Composition::ICompositionSurface surface{nullptr};
        check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForSwapChain(chain_.get(),
            reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(surface))));
        surface_brush_=compositor.CreateSurfaceBrush(surface); surface_brush_.Stretch(UI::Composition::CompositionStretch::None);
        surface_brush_.HorizontalAlignmentRatio(0); surface_brush_.VerticalAlignmentRatio(0); surface_brush_.Scale({1/scale_,1/scale_});
        place_brush();
        brush_=winrt::make<GlassBrush>(surface_brush_);
        policy_->exclude();
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
        wchar_t text[300]{}; swprintf_s(text,L"surface made: window %ldx%ld px at %ld,%ld, drawn %ux%u px, card %.1f,%.1f %.1fx%.1f radius %.1f",win_.right-win_.left,win_.bottom-win_.top,win_.left,win_.top,tw_,th_,
            ox_,oy_,cw_,ch_,glass_rect_.radius); detail(text);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    // The first glass frame: the card's background becomes the glass; round, its corners the
    // glass's, its stroke's colour and its shadow gone (the stroke's width stays, so nothing moves).
    void show_glass() {
        if(cleared_) return; cleared_=true;
        namespace C=UI::Xaml::Controls;
        keep(tip_,C::Control::BackgroundProperty(),[&]{ tip_.Background(brush_); });
        if(layout_.Background()!=brush_) { note(L"the card's background does not follow the ToolTip's: native"); throw winrt::hresult_error(E_FAIL,L"tip background not bound"); }
        if(classic()) return;
        const double r=glass_rect_.radius;
        keep(tip_,C::Control::CornerRadiusProperty(),[&]{ tip_.CornerRadius({r,r,r,r}); });
        keep(tip_,C::Control::BorderBrushProperty(),[&]{ tip_.BorderBrush(UI::Xaml::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0})); });
        try { if(auto s=layout_.Shadow()) { shadowed_=layout_; shadow_=s; layout_.Shadow(nullptr); } } catch(...) {}
    }
    enum class Tick { ok, gone, moved };
    Tick tick(lg_runtime::Settings const& config) {
        using lg_live::demand;
        if(!IsWindowVisible(top_) || !tip_.IsLoaded()) return Tick::gone;
        { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(top_,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return Tick::gone; }
        RECT now{}; if(!GetWindowRect(top_,&now)) return Tick::gone;
        if(std::abs(now.left-win_.left)>2 || std::abs(now.top-win_.top)>2 || std::abs(now.right-win_.right)>2 || std::abs(now.bottom-win_.bottom)>2) {
            wchar_t text[160]{}; swprintf_s(text,L"window moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld",win_.left,win_.top,win_.right-win_.left,win_.bottom-win_.top,now.left,now.top,now.right-now.left,now.bottom-now.top); note(text); return Tick::moved; }
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        demand(source_->frozen() || policy_->active(),L"tip capture policy changed");
        // A card whose size settles after the surface is made: the glass and the brush follow.
        if(std::abs(float(tip_.ActualWidth())-cw_)>0.05F || std::abs(float(tip_.ActualHeight())-ch_)>0.05F) {
            cw_=float(tip_.ActualWidth()); ch_=float(tip_.ActualHeight()); place();
            demand(cw_*scale_<=float(tw_)+2 && ch_*scale_<=float(th_)+2,L"tip card outgrew its window");
            glass_rect_={ox_,oy_,cw_,ch_,radius()}; glass_->set_surfaces({glass_rect_},{}); place_brush();
            if(cleared_ && !classic()) { const double r=glass_rect_.radius; tip_.CornerRadius({r,r,r,r}); }
        }
        cache_.poll(); (void)source_->poll();
        // Over the tray flyout: frames only from after the flyout became capture-visible (lg_flyout::overflow_lend),
        // so the glass shows the flyout and not what is behind it. At most 150 ms of waiting; the still
        // backdrop keeps the flyout capture-visible all along.
        if(over_flyout_ && !lend_seen_) {
            if(lg_flyout::overflow_lent || lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style()) || GetTickCount64()-started_>=150) {
                lend_seen_=true; lend_base_=source_->accepted;
                if(!lg_flyout::overflow_lent) detail(L"over the tray flyout, which was not lent to the capture: drawn from the screen as it is");
            } else return Tick::ok;
        }
        if(source_->accepted<=lend_base_+2) return Tick::ok;
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); demand(policy_->restore(),L"tip still backdrop could not lift the capture exclusion");
        }
        if(!pacer_.accept(lg_live::clock_ticks(),config.frames_per_second,source_->accepted,source_->timestamp())) return Tick::ok;
        if(applied_style_!=lg_flyout::style_generation()) { glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation(); }
        glass_->render(source_->texture(),{},float(GetTickCount64()-started_)/1000);
        if(glass_->present(chain_.get(),0,th_)) { ++presents; if(presents==1) show_glass(); }
        return Tick::ok;
    }
    bool close() noexcept {
        if(closed_) return true; bool ok=true;
        for(auto it=kept_.rbegin();it!=kept_.rend();++it) it->give_back(); kept_.clear(); cleared_=false;
        try { if(shadowed_ && !shadowed_.Shadow()) shadowed_.Shadow(shadow_); } catch(...) { ok=false; } shadowed_=nullptr; shadow_=nullptr;
        if(policy_ && !policy_->restore()) ok=false;
        try { if(source_) source_->stop(); source_.reset(); } catch(...) { ok=false; }
        try {
            if(surface_brush_) { surface_brush_.Surface(nullptr); surface_brush_.Close(); surface_brush_=nullptr; }
            brush_=nullptr; glass_.reset(); chain_=nullptr;
            if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); }
            policy_.reset();
        } catch(...) { ok=false; }
        closed_=true; return ok;
    }
    ~Surface() { close(); }
};

// The tooltips on the taskbar's thread: the style hook, the followed ToolTips, their surfaces, and
// one device and capture cache for them all, let go five seconds after the last tooltip closed.
class Manager final {
    struct Entry {
        winrt::weak_ref<ToolTip> tip; winrt::event_token loaded_token{},unloaded_token{};
        bool hidden{}; Kept opacity; // hidden: its Opacity property at 0, the value it had kept
        bool loaded{},gave_up{}; double loaded_at{},left_at{};
        std::unique_ptr<Surface> surface; unsigned restarts{},presents{},ordinal{}; double glass_ms{-1}; wchar_t const* native_why{}; bool summarized{};
        wchar_t miss[300]{}; // why the last try to make its surface did not (the reason given when it goes native)
        // Its popup open with a card at least once while loaded. Windows loads some tooltips it never
        // shows (a running app's button tooltip under the app's window preview: popup not open, card
        // 0x0); those are counted as not shown, not as native.
        bool seen_open{};
        // Open with its card, but its window has no size: a running app's button tooltip while the app's window preview is
        // up (2026-12-24, 24H2 and 26H2: nothing of it on the screen). Counted as not shown too.
        bool unplaced{};
        bool preview{}; // on the window preview's island, which covers its monitor
        HWND island{}; // its island's window when it is not the taskbar's (the tray overflow's); null: the taskbar's
    };
    std::vector<std::unique_ptr<Entry>> entries_;
    lg_live::w::D3D11Device device_; std::unique_ptr<lg_runtime::CaptureItemCache> cache_; ULONGLONG idle_since_{}; bool resources_{};
    bool hooked_{},hook_failed_{}; ULONGLONG scan_at_{}; UI::Xaml::XamlRoot taskbar_root_{nullptr};
    // The tray overflow flyout's island (2026-12-02: its icons showed native tooltips). Its XamlRoot,
    // from the flyout glass's locator once it has found the flyout, and its window, whose origin is that
    // XamlRoot's (the island fills the window: FlyoutSurface checks the same).
    UI::Xaml::XamlRoot overflow_root_{nullptr}; HWND overflow_window_{};
    void read_overflow() noexcept {
        overflow_root_=nullptr; overflow_window_=nullptr;
        try {
            UI::Xaml::Controls::Grid grid{nullptr}; { std::lock_guard lock(lg_flyout::registry.mutex); if(lg_flyout::registry.found) grid=lg_flyout::registry.overflow.get(); }
            if(!grid) return;
            const HWND w=FindWindowW(lg_flyout::overflow_window_class,nullptr); DWORD pid{};
            if(!w || GetWindowThreadProcessId(w,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId()) return;
            overflow_root_=grid.XamlRoot(); overflow_window_=overflow_root_ ? w : nullptr;
        } catch(...) { overflow_root_=nullptr; overflow_window_=nullptr; }
    }
    unsigned openings_{},refusals_{};
    static inline Manager* self_{}; static inline bool allowed_{};
    static UI::Xaml::Interop::TypeName type() { return {L"Windows.UI.Xaml.Controls.ToolTip",UI::Xaml::Interop::TypeKind::Metadata}; }
    static UI::Xaml::DependencyProperty const& property() {
        static const UI::Xaml::DependencyProperty p=UI::Xaml::DependencyProperty::RegisterAttached(L"LiquidGlassTip",UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},
            UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
            UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { if(self_) self_->caught(object); } catch(...) {} })));
        return p;
    }
    Entry* find(ToolTip const& tip) { for(auto& e:entries_) if(e->tip.get()==tip) return e.get(); return nullptr; }
    // Hidden by its XAML Opacity, never its composition visual (M5 S3: that took a popup's pointer
    // input away; a tooltip takes none, but the rule stays one).
    static void hide(Entry& e,ToolTip const& tip) {
        if(e.hidden) return;
        try { e.opacity=Kept::of(tip,UI::Xaml::UIElement::OpacityProperty()); tip.Opacity(0); e.hidden=true; } catch(...) {}
    }
    static void reveal(Entry& e,bool fade=false) noexcept {
        if(!e.hidden) return; e.opacity.give_back(); e.opacity={}; e.hidden=false;
        if(fade) try { if(auto tip=e.tip.get()) {
            namespace A=UI::Xaml::Media::Animation;
            A::DoubleAnimation a; a.From(0.0); a.To(tip.Opacity()); a.Duration(UI::Xaml::DurationHelper::FromTimeSpan(std::chrono::milliseconds(100))); a.FillBehavior(A::FillBehavior::Stop);
            A::Storyboard s; A::Storyboard::SetTarget(a,tip); A::Storyboard::SetTargetProperty(a,L"Opacity"); s.Children().Append(a); s.Begin(); } } catch(...) {}
    }
    // Let go of an entry: its handlers out, its Opacity given back.
    static void release(Entry& e) noexcept {
        reveal(e);
        try { if(auto tip=e.tip.get()) { tip.Loaded(e.loaded_token); tip.Unloaded(e.unloaded_token); } } catch(...) {}
    }
    void begin(Entry& e) {
        e.loaded=true; e.loaded_at=lg_flyout::qms(); e.gave_up=false; e.restarts=0; e.presents=0; e.glass_ms=-1; e.native_why=nullptr; e.summarized=false; e.miss[0]=0; e.seen_open=false; e.unplaced=false;
        e.ordinal=++openings_; quiet=e.ordinal>12;
    }
    void loaded(ToolTip const& tip) {
        Entry* e=find(tip); if(!e) return;
        if(allowed_) hide(*e,tip);
        begin(*e);
        // The taskbar's own island's tooltips, the tray overflow flyout's and the window preview's (each window is placed from its
        // island's): the others native. The last two are known only once their glass has found them,
        // so a tooltip of the first showing in an Explorer run stays native.
        bool ours=false; e->island=nullptr; e->preview=false;
        try { const auto root=tip.XamlRoot();
            if(taskbar_root_ && root==taskbar_root_) ours=true;
            else if(const auto shown=lg_flyout::preview_island.get(); shown && root==shown) { ours=true; e->preview=true; }
            else { read_overflow(); if(overflow_root_ && root==overflow_root_) { ours=true; e->island=overflow_window_; } } } catch(...) {}
        if(!ours) { e->gave_up=true; e->native_why=L"not on the taskbar's, the tray flyout's or the preview's island"; reveal(*e); }
        else if(e->island) lg_flyout::overflow_lend=true; // the flyout lends itself to the capture this tick (lend())
    }
    void unloaded(ToolTip const& tip) {
        Entry* e=find(tip); if(!e) return;
        finish(*e,L"closed"); e->loaded=false; e->left_at=lg_flyout::qms(); summarize(*e);
        if(allowed_) hide(*e,tip); else reveal(*e); // the next showing starts hidden
    }
    void follow(Entry& e,ToolTip const& tip) {
        auto weak=winrt::make_weak(tip);
        e.loaded_token=tip.Loaded([weak](auto const&,auto const&) { try { if(!self_) return; if(auto t=weak.get()) self_->loaded(t); } catch(...) {} });
        e.unloaded_token=tip.Unloaded([weak](auto const&,auto const&) { try { if(!self_) return; if(auto t=weak.get()) self_->unloaded(t); } catch(...) {} });
    }
    // Room for one more: when 64 are followed, the one closed longest (at least 1 s) is let go.
    bool make_room() {
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[](auto const& e){ return !e->tip.get() && !e->surface; }),entries_.end());
        if(entries_.size()<64) return true;
        const double now=lg_flyout::qms(); auto oldest=entries_.end();
        for(auto it=entries_.begin();it!=entries_.end();++it) { auto const& e=**it;
            if(e.loaded || e.surface || now-e.left_at<1000) continue;
            if(oldest==entries_.end() || e.left_at<(*oldest)->left_at) oldest=it; }
        if(oldest==entries_.end()) { if(refusals_<12) { ++refusals_; note(L"not followed: 64 tooltips followed, none closed"); } return false; }
        release(**oldest); entries_.erase(oldest); return true;
    }
    // The style's property callback, inside XAML's styling of a ToolTip: hidden and followed.
    void caught(UI::Xaml::DependencyObject const& object) {
        auto tip=object.try_as<ToolTip>(); if(!tip) return;
        if(tip.IsLoaded() || find(tip)) return; // a shown tooltip restyled: left as it is
        if(!make_room()) return;
        auto e=std::make_unique<Entry>(); e->tip=winrt::make_weak(tip); e->left_at=lg_flyout::qms();
        if(allowed_) hide(*e,tip);
        follow(*e,tip); entries_.push_back(std::move(e));
    }
    // The thread's application resources have their own implicit ToolTip style (22631, WinUI 2.8;
    // no setters, based on its default): ours takes its place, based on it, until the session's end.
    UI::Xaml::Style ours_{nullptr},replaced_{nullptr};
    void place_hook() {
        if(hooked_ || hook_failed_) return;
        try {
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(type());
            const bool own=resources.HasKey(key);
            UI::Xaml::Style base{nullptr}; try { base=resources.Lookup(key).try_as<UI::Xaml::Style>(); } catch(...) {}
            if(own && !base) { hook_failed_=true; note(L"style not placed: the type's resource here is not a style"); return; }
            UI::Xaml::Style style(type());
            if(base) style.BasedOn(base);
            style.Setters().Append(UI::Xaml::Setter(property(),winrt::box_value(true)));
            resources.Insert(key,style); ours_=style; replaced_=own ? base : nullptr; hooked_=true;
            note(own ? L"style hook in place of the thread's own style, based on it" : L"style hook in place");
        } catch(...) { hook_failed_=true; fault(L"style hook"); }
    }
    void unhook() noexcept {
        if(!hooked_) return; hooked_=false;
        try {
            auto resources=UI::Xaml::Application::Current().Resources(); const auto key=winrt::box_value(type());
            if(resources.HasKey(key) && resources.Lookup(key)==ours_) { if(replaced_) resources.Insert(key,replaced_); else resources.Remove(key); note(replaced_ ? L"style hook removed, the thread's own style back" : L"style hook removed"); }
            else note(L"style hook not removed: the resource was changed by someone else");
        } catch(...) { fault(L"unhook"); }
        ours_=nullptr; replaced_=nullptr;
    }
    void finish(Entry& e,wchar_t const* why) noexcept {
        if(e.surface) { const unsigned p=e.surface->presents; e.presents+=p; (void)e.surface->close(); e.surface.reset();
            wchar_t text[120]{}; swprintf_s(text,L"surface closed (%s) presents=%u",why,p); detail(text); trim(); }
        if(!any_surface()) idle_since_=GetTickCount64();
    }
    void summarize(Entry& e) noexcept {
        if(e.summarized || !e.ordinal) return; e.summarized=true;
        if(summaries>=3000) return; ++summaries;
        try { wchar_t text[460]{};
            if(e.glass_ms>=0) swprintf_s(text,L"tip opening %u: glass %.1f ms after it was loaded, presents %u, rebuilds %u\n",e.ordinal,e.glass_ms,e.presents,e.restarts);
            else if(!e.seen_open) swprintf_s(text,L"tip opening %u: not shown by Windows (its popup never opened with a card), %.0f ms loaded\n",e.ordinal,e.left_at>e.loaded_at ? e.left_at-e.loaded_at : lg_flyout::qms()-e.loaded_at);
            else if(e.unplaced) swprintf_s(text,L"tip opening %u: not shown by Windows (its window has no size: a window preview is up)\n",e.ordinal);
            else swprintf_s(text,L"tip opening %u: native (%.70s%s%.300s), presents %u\n",e.ordinal,e.native_why ? e.native_why : L"no glass",e.miss[0] ? L": " : L"",e.miss,e.presents);
            lg_flyout::log(text); } catch(...) {}
    }
    bool any_surface() const { for(auto const& e:entries_) if(e->surface) return true; return false; }
    void trim() noexcept {
        try { if(!device_.ready()) return; winrt::com_ptr<IDXGIDevice3> dxgi;
            if(SUCCEEDED(device_.device()->QueryInterface(__uuidof(IDXGIDevice3),dxgi.put_void()))) { device_.context()->ClearState(); device_.context()->Flush(); dxgi->Trim(); } } catch(...) {}
    }
    void ensure_device() {
        if(lg_live::device_stale(device_,any_surface())) { cache_.reset(); device_.shutdown(); lg_live::demand(device_.initialize(true),L"tip D3D device"); }
        if(!cache_) cache_=std::make_unique<lg_runtime::CaptureItemCache>();
        resources_=true;
    }
    void release_devices() noexcept {
        if(!resources_ || any_surface()) return;
        try { if(cache_) cache_->release(); } catch(...) {}
        cache_.reset(); try { device_.shutdown(); } catch(...) {} resources_=false;
    }
    static bool small_popup(HWND x) {
        DWORD pid{}; if(GetWindowThreadProcessId(x,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(x)) return false;
        DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(x,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return false;
        RECT r{}; return GetWindowRect(x,&r) && r.bottom-r.top<900 && r.right-r.left<1600; // a tray icon's tooltip of several lines: 252 px tall (S6)
    }
    // A tooltip of the taskbar's own island at its root's origin while a shown popup window of this thread has no size.
    bool unplaced(Entry const& e,ToolTip const& tip) const noexcept {
        if(e.island || e.preview) return false;
        try { const auto p=tip.TransformToVisual(nullptr).TransformPoint({0,0}); if(p.X!=0 || p.Y!=0) return false; } catch(...) { return false; }
        for(HWND x=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);x;x=FindWindowExW(nullptr,x,lg_menu::popup_class,nullptr)) { RECT r{}; if(small_popup(x) && GetWindowRect(x,&r) && IsRectEmpty(&r)) return true; }
        return false;
    }
    // The tooltip's window: a small windowed popup of this thread, shown and not cloaked, the card's
    // size and at most 40 px more each way (the shadow room), not another tooltip's.
    HWND window_for(ToolTip const& tip) const {
        const double w=tip.ActualWidth(),h=tip.ActualHeight(); if(w<12 || h<12) return nullptr;
        for(HWND x=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);x;x=FindWindowExW(nullptr,x,lg_menu::popup_class,nullptr)) {
            if(!small_popup(x)) continue;
            bool taken=false; for(auto const& e:entries_) taken=taken || (e->surface && e->surface->top()==x); if(taken) continue;
            RECT r{}; if(!GetWindowRect(x,&r)) continue; const double s=double(GetDpiForWindow(x))/96; if(s<=0) continue;
            const double dw=double(r.right-r.left)-w*s,dh=double(r.bottom-r.top)-h*s;
            if(dw>=-2 && dw<=40 && dh>=-2 && dh<=40 && std::abs(dw-dh)<=6) return x;
        }
        return nullptr;
    }
    // Why no surface was made for a shown tooltip, kept in its entry for the line that says it went
    // native: what failed, the card's size and place in its root, whether its popup is open, and the
    // thread's windowed popups (place, size; hidden, cloaked, another tooltip's).
    void describe_miss(Entry& e,ToolTip const& tip,wchar_t const* what) const noexcept {
        try {
            auto c=[](double v){ return std::isfinite(v) ? std::clamp(v,-99999.0,99999.0) : -1.0; };
            double w=-1,h=-1,x=0,y=0; bool open=false;
            try { w=tip.ActualWidth(); h=tip.ActualHeight(); open=tip.IsOpen(); const auto p=tip.TransformToVisual(nullptr).TransformPoint({0,0}); x=p.X; y=p.Y; } catch(...) {}
            wchar_t piece[160]{};
            swprintf_s(piece,L"%.40s; card %.1fx%.1f DIP at %.1f,%.1f%s; popups:",what,c(w),c(h),c(x),c(y),open ? L"" : L", not open");
            e.miss[0]=0; wcsncat_s(e.miss,piece,_TRUNCATE);
            unsigned listed=0,more=0;
            for(HWND p=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);p;p=FindWindowExW(nullptr,p,lg_menu::popup_class,nullptr)) {
                DWORD pid{}; if(GetWindowThreadProcessId(p,&pid)!=GetCurrentThreadId()) continue;
                if(listed>=4) { ++more; continue; } ++listed;
                RECT r{}; (void)GetWindowRect(p,&r); DWORD cloaked{}; (void)DwmGetWindowAttribute(p,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
                bool taken=false; for(auto const& o:entries_) taken=taken || (o->surface && o->surface->top()==p);
                swprintf_s(piece,L" %ld,%ld %ldx%ld%s%s%s",std::clamp<long>(r.left,-99999,99999),std::clamp<long>(r.top,-99999,99999),std::clamp<long>(r.right-r.left,-99999,99999),std::clamp<long>(r.bottom-r.top,-99999,99999),
                    IsWindowVisible(p) ? L"" : L" hidden",cloaked ? L" cloaked" : L"",taken ? L" taken" : L"");
                wcsncat_s(e.miss,piece,_TRUNCATE);
            }
            if(!listed) wcsncat_s(e.miss,L" none",_TRUNCATE);
            if(more) { swprintf_s(piece,L" +%u",more); wcsncat_s(e.miss,piece,_TRUNCATE); }
        } catch(...) {}
    }
#ifdef LG_RUNTIME_INPUT_SURVEY
    // The survey (2026-12-24): a shown tooltip with no window matched: its island, its popup, what it is on, and every
    // visible window of the thread. No text is read.
    void survey_miss(Entry const& e,ToolTip const& tip) const noexcept {
        static unsigned done{}; if(done>=40) return; ++done;
        auto name=[](UI::Xaml::DependencyObject const& o){ std::wstring t=o ? std::wstring(winrt::get_class_name(o)) : L"none"; if(auto f=o.try_as<UI::Xaml::FrameworkElement>()) if(!f.Name().empty()) t+=L"#"+std::wstring(f.Name()); return t; };
        auto box=[](UI::Xaml::UIElement const& u){ const auto p=u.TransformToVisual(nullptr).TransformPoint({0,0}); const auto z=u.ActualSize(); wchar_t t[90]{}; swprintf_s(t,L" @%.1f,%.1f %.1fx%.1f",p.X,p.Y,z.x,z.y); return std::wstring(t); };
        try {
            const auto root=tip.XamlRoot(); wchar_t row[420]{};
            swprintf_s(row,L"tip miss %u: root %s %.0fx%.0f scale %.2f content %.80s\n",e.ordinal,root==taskbar_root_ ? L"taskbar" : overflow_root_ && root==overflow_root_ ? L"overflow" : L"other",root.Size().Width,root.Size().Height,root.RasterizationScale(),name(root.Content()).c_str()); lg_flyout::log(row);
            for(auto const& popup:UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
                auto own=popup.Child().try_as<ToolTip>(); const auto o=popup.TransformToVisual(nullptr).TransformPoint({0,0});
                swprintf_s(row,L"tip miss %u:  popup%s child %.80s offset %.1f,%.1f at %.1f,%.1f constrained %d (asked %d)\n",e.ordinal,own && own==tip ? L" (this)" : L"",name(popup.Child()).c_str(),popup.HorizontalOffset(),popup.VerticalOffset(),o.X,o.Y,popup.IsConstrainedToRootBounds(),popup.ShouldConstrainToRootBounds()); lg_flyout::log(row);
            }
            std::wstring line=L"tip miss "+std::to_wstring(e.ordinal)+L":  target "; auto target=tip.PlacementTarget(); line+=name(target); if(target) line+=box(target);
            unsigned up=0; for(auto at=target ? UI::Xaml::Media::VisualTreeHelper::GetParent(target) : nullptr;at && up<14;at=UI::Xaml::Media::VisualTreeHelper::GetParent(at),++up) line+=L" < "+name(at);
            lg_flyout::log(line+L"\n"); line=L"tip miss "+std::to_wstring(e.ordinal)+L":  tip parents"; up=0;
            for(auto at=UI::Xaml::Media::VisualTreeHelper::GetParent(tip);at && up<10;at=UI::Xaml::Media::VisualTreeHelper::GetParent(at),++up) line+=L" < "+name(at);
            lg_flyout::log(line+L"\n");
        } catch(winrt::hresult_error const& x) { wchar_t row[120]{}; swprintf_s(row,L"tip miss %u: stopped 0x%08X\n",e.ordinal,unsigned(x.code())); lg_flyout::log(row); } catch(...) {}
        for(HWND w=FindWindowExW(nullptr,nullptr,nullptr,nullptr);w;w=FindWindowExW(nullptr,w,nullptr,nullptr)) {
            DWORD pid{}; const DWORD tid=GetWindowThreadProcessId(w,&pid); if(pid!=GetCurrentProcessId() || !IsWindowVisible(w)) continue;
            RECT b{}; (void)GetWindowRect(w,&b); wchar_t cls[80]{}; GetClassNameW(w,cls,80); DWORD cloaked{}; (void)DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)); if(cloaked) continue;
            wchar_t row[200]{}; swprintf_s(row,L"tip miss %u:  window %.70s %ld,%ld %ldx%ld%s\n",e.ordinal,cls,b.left,b.top,b.right-b.left,b.bottom-b.top,tid==GetCurrentThreadId() ? L"" : L" (another thread)"); lg_flyout::log(row);
        }
    }
#endif
    // A tooltip the style did not reach: among the taskbar root's open popups while a small popup
    // window of this thread is shown and no followed tooltip is.
    void scan() {
        const auto now=GetTickCount64(); if(now<scan_at_ || !taskbar_root_) return; scan_at_=now+20;
        for(auto const& e:entries_) if(e->loaded) return;
        bool shown=false; for(HWND x=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);x && !shown;x=FindWindowExW(nullptr,x,lg_menu::popup_class,nullptr)) shown=small_popup(x);
        if(!shown) return;
        try {
            read_overflow();
            for(int which=0;which<2;++which) {
                const auto root=which ? overflow_root_ : taskbar_root_; if(!root) continue;
                const HWND island=which ? overflow_window_ : nullptr;
                for(auto const& popup:UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
                    auto tip=popup.Child().try_as<ToolTip>(); if(!tip || !tip.IsLoaded()) continue;
                    if(Entry* known=find(tip)) { if(!known->loaded) { begin(*known); known->island=island; known->preview=false; } continue; }
                    if(!make_room()) return;
                    auto e=std::make_unique<Entry>(); e->tip=winrt::make_weak(tip); begin(*e); e->island=island;
                    note(which ? L"a tray flyout tooltip the style did not reach found among the open popups" : L"a tooltip the style did not reach found among the open popups");
                    follow(*e,tip); entries_.push_back(std::move(e));
                }
            }
        } catch(...) { fault(L"scan"); scan_at_=now+2000; }
    }
    void open(Entry& e,ToolTip const& tip,HWND island,lg_runtime::Settings const& settings,lg_runtime::Policies& policies) {
        const HWND window=window_for(tip); if(!window) { describe_miss(e,tip,L"no window matched"); return; }
        try {
            ensure_device();
            const auto began=lg_flyout::qms();
            // Waits up to 150 ms after the tooltip was loaded for its window's place; then centred.
            e.surface=std::make_unique<Surface>(tip,window,island,device_,*cache_,policies,lg_flyout::qms()-e.loaded_at<150,e.preview);
            if(e.island) e.surface->over_flyout();
            e.miss[0]=0; // made: an earlier try's reason no longer says why it is native, if it goes so
            wchar_t text[160]{}; swprintf_s(text,L"surface started in %.1f ms, %.1f ms after it was loaded",lg_flyout::qms()-began,lg_flyout::qms()-e.loaded_at); detail(text);
        } catch(...) {
            wchar_t const* settling{}; try { throw; } catch(winrt::hresult_error const& x) { const std::wstring_view m(x.message());
                settling=m==L"tip card bounds" ? L"card bounds" : m==L"tip window smaller than its card" ? L"window smaller than its card" : m==L"tip window not placed yet" ? L"window not placed yet" : nullptr; } catch(...) {}
            if(settling) { describe_miss(e,tip,settling); return; }
            fault(L"surface start"); e.native_why=L"surface start fault"; e.gave_up=true; reveal(e);
        }
        (void)settings;
    }
public:
    Manager() { self_=this; }
    ~Manager() { self_=nullptr; allowed_=false; for(auto& e:entries_) { if(e->surface) { (void)e->surface->close(); e->surface.reset(); } release(*e); } unhook(); }
    Manager(Manager const&)=delete;
    bool closed() const { return !any_surface(); }
    void stop() noexcept {
        allowed_=false;
        for(auto& e:entries_) { finish(*e,L"session"); if(e->loaded && !e->summarized && e->glass_ms<0) e->native_why=L"session ended"; release(*e); }
        entries_.clear(); unhook(); release_devices(); lg_flyout::overflow_lend=false;
    }
    // On the taskbar's thread, at every runtime tick. island: the taskbar's island window (its
    // origin is the XamlRoot's).
    void tick(bool running,UI::Xaml::Controls::Grid const& taskbar_root,HWND island,lg_runtime::Settings const& settings,lg_runtime::Policies& policies) {
        const bool allowed=running && faults<5 && settings.enabled && settings.capture_consent && settings.valid();
        if(!allowed) { if(allowed_ || hooked_ || resources_ || !entries_.empty()) stop(); return; }
        allowed_=true;
        try { taskbar_root_=taskbar_root ? taskbar_root.XamlRoot() : nullptr; } catch(...) { taskbar_root_=nullptr; }
        place_hook(); scan();
        for(auto& ep:entries_) {
            Entry& e=*ep; auto tip=e.tip.get();
            if(!tip) { if(e.surface) finish(e,L"tooltip gone"); continue; }
            if(!e.loaded) continue;
            if(!e.seen_open) { try { e.seen_open=tip.IsOpen() && tip.ActualWidth()>=12 && tip.ActualHeight()>=12; } catch(...) {} }
            quiet=e.ordinal>12;
            if(e.surface) {
                try {
                    if(lg_surfaces::fault_test(lg_surfaces::tooltips)) throw winrt::hresult_error(E_FAIL,L"fault test");
                    const auto result=e.surface->tick(settings);
                    if(result==Surface::Tick::gone) { finish(e,L"hidden"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"hidden before its glass"; continue; }
                    if(result==Surface::Tick::moved) {
                        e.presents+=e.surface->presents; (void)e.surface->close(); e.surface.reset();
                        if(!e.hidden) hide(e,tip);
                        if(++e.restarts>5) { note(L"moved too often: native"); if(e.glass_ms<0) e.native_why=L"moved too often"; e.gave_up=true; reveal(e); }
                        continue; }
                    // The first frame shows the card (a tooltip found among the open popups was never
                    // hidden: its glass is counted all the same); after a rebuild, at once.
                    if(e.surface->presents>0 && (e.hidden || e.glass_ms<0)) { const bool first=e.glass_ms<0; reveal(e,first);
                        if(first) { e.glass_ms=lg_flyout::qms()-e.loaded_at; e.miss[0]=0;
                            wchar_t text[120]{}; swprintf_s(text,L"glass shown %.1f ms after it was loaded",e.glass_ms); detail(text); } }
                } catch(...) { fault(L"surface tick"); finish(e,L"fault"); if(e.glass_ms<0) e.native_why=L"fault"; e.gave_up=true; reveal(e); }
                continue;
            }
            if(e.gave_up) continue;
            // No glass 400 ms after it was loaded: the native tooltip shows.
            if(lg_flyout::qms()-e.loaded_at>=400) { e.unplaced=unplaced(e,tip); if(!e.unplaced) detail(L"no glass in 400 ms: native"); e.native_why=L"no glass in 400 ms"; e.gave_up=true; reveal(e);
#ifdef LG_RUNTIME_INPUT_SURVEY
                survey_miss(e,tip);
#endif
                continue; }
            // A tray flyout tooltip's window is placed from the flyout's window; gone with it: native.
            if(e.island && !IsWindowVisible(e.island)) { e.native_why=L"its tray flyout closed"; e.gave_up=true; reveal(e); continue; }
            open(e,tip,e.island ? e.island : island,settings,policies);
        }
        lend();
        if(!any_surface() && resources_ && GetTickCount64()-idle_since_>=5000) release_devices();
    }
    // While a tray flyout tooltip is up (loaded, its glass made or still to come) the flyout's glass keeps its
    // backdrop and its window is capture-visible (lg_flyout::overflow_lend), so this tooltip's glass shows it.
    void lend() noexcept {
        bool want=false; for(auto const& e:entries_) want=want || (e->loaded && e->island && (e->surface || !e->gave_up));
        lg_flyout::overflow_lend=want;
    }
};

#ifdef LG_RUNTIME_INPUT_SURVEY
// The survey (build.ps1 -InputSurvey): the first 12 tooltips shown in a session, 150 ms after each
// window is shown: the window, the taskbar root's open popups, each ToolTip's properties and its
// laid-out tree (types, names, boxes, backgrounds, corners; no text is read), and once the thread's
// own ToolTip style. Lines go to the flyout log.
inline void survey_tree(UI::Xaml::DependencyObject const& at,UI::Xaml::UIElement const& origin,int depth,unsigned& budget) {
    if(!at || !budget || depth>30) return; --budget;
    std::wstring line=L"tip tree "+std::to_wstring(depth)+L" "+std::wstring(winrt::get_class_name(at));
    if(auto fe=at.try_as<UI::Xaml::FrameworkElement>()) {
        if(!fe.Name().empty()) line+=L" #"+std::wstring(fe.Name());
        try { const auto p=fe.TransformToVisual(origin).TransformPoint({0,0}); wchar_t box[96]; swprintf_s(box,L" @%.1f,%.1f %.1fx%.1f",p.X,p.Y,fe.ActualWidth(),fe.ActualHeight()); line+=box; } catch(...) { line+=L" @?"; }
        if(fe.Visibility()!=UI::Xaml::Visibility::Visible) line+=L" hidden";
        if(fe.Opacity()<1) { wchar_t o[32]; swprintf_s(o,L" opacity=%.2f",fe.Opacity()); line+=o; }
        const auto m=fe.Margin(); if(m.Left!=0 || m.Top!=0 || m.Right!=0 || m.Bottom!=0) { wchar_t t[80]; swprintf_s(t,L" margin %.1f,%.1f,%.1f,%.1f",m.Left,m.Top,m.Right,m.Bottom); line+=t; }
    }
    auto brush=[](UI::Xaml::Media::Brush const& b) -> std::wstring { if(!b) return L"none"; std::wstring t(winrt::get_class_name(b));
        if(auto solid=b.try_as<UI::Xaml::Media::SolidColorBrush>()) { const auto c=solid.Color(); wchar_t h[16]; swprintf_s(h,L" #%02X%02X%02X%02X",c.A,c.R,c.G,c.B); t+=h; } return t; };
    auto corners=[](UI::Xaml::CornerRadius const& r){ wchar_t c[64]; swprintf_s(c,L" corners %.1f,%.1f,%.1f,%.1f",r.TopLeft,r.TopRight,r.BottomRight,r.BottomLeft); return std::wstring(c); };
    auto thick=[](wchar_t const* what,UI::Xaml::Thickness const& t){ if(t.Left==0 && t.Top==0 && t.Right==0 && t.Bottom==0) return std::wstring(); wchar_t c[80]; swprintf_s(c,L" %s %.1f,%.1f,%.1f,%.1f",what,t.Left,t.Top,t.Right,t.Bottom); return std::wstring(c); };
    if(auto b=at.try_as<UI::Xaml::Controls::Border>()) line+=L" bg="+brush(b.Background())+L" stroke="+brush(b.BorderBrush())+corners(b.CornerRadius())+thick(L"padding",b.Padding())+thick(L"border",b.BorderThickness());
    else if(auto g=at.try_as<UI::Xaml::Controls::Grid>()) line+=L" bg="+brush(g.Background())+corners(g.CornerRadius());
    else if(auto c=at.try_as<UI::Xaml::Controls::ContentPresenter>()) line+=L" bg="+brush(c.Background())+L" stroke="+brush(c.BorderBrush())+corners(c.CornerRadius())+thick(L"padding",c.Padding())+thick(L"border",c.BorderThickness());
    else if(auto ct=at.try_as<UI::Xaml::Controls::Control>()) line+=L" bg="+brush(ct.Background())+L" stroke="+brush(ct.BorderBrush())+corners(ct.CornerRadius())+thick(L"padding",ct.Padding())+thick(L"border",ct.BorderThickness());
    if(auto e=at.try_as<UI::Xaml::UIElement>()) if(e.Shadow()) line+=L" shadow";
    line+=L"\n"; lg_flyout::log(line);
    const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
    for(int i=0;i<count && budget;++i) survey_tree(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),origin,depth+1,budget);
}
class Survey final {
    std::vector<HWND> done_; unsigned dumps_{}; HWND pending_{}; ULONGLONG seen_{}; bool style_logged_{};
    static bool small_popup(HWND x) {
        DWORD pid{}; if(GetWindowThreadProcessId(x,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(x)) return false;
        DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(x,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return false;
        RECT r{}; return GetWindowRect(x,&r) && r.bottom-r.top<900 && r.right-r.left<1600; // a tray icon's tooltip of several lines: 252 px tall (S6)
    }
    void log_style() {
        if(style_logged_) return; style_logged_=true;
        try {
            auto resources=UI::Xaml::Application::Current().Resources();
            const auto key=winrt::box_value(UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.ToolTip",UI::Xaml::Interop::TypeKind::Metadata});
            if(!resources.HasKey(key)) { lg_flyout::log(L"tip survey: the thread's resources have no ToolTip style\n"); return; }
            auto value=resources.Lookup(key); auto style=value.try_as<UI::Xaml::Style>();
            wchar_t row[200]{}; swprintf_s(row,L"tip survey: the thread's ToolTip resource is %s, %u setters, based on %s\n",std::wstring(winrt::get_class_name(value)).c_str(),
                style ? style.Setters().Size() : 0u,style && style.BasedOn() ? L"a style" : L"nothing"); lg_flyout::log(row);
        } catch(...) { lg_flyout::log(L"tip survey: resources not read\n"); }
    }
    void dump(HWND w,UI::Xaml::Controls::Grid const& taskbar_root) {
        RECT r{}; GetWindowRect(w,&r); const UINT dpi=GetDpiForWindow(w);
        wchar_t row[260]{}; swprintf_s(row,L"tip survey %u: window %p %ldx%ld px at %ld,%ld dpi %u\n",dumps_,static_cast<void*>(w),r.right-r.left,r.bottom-r.top,r.left,r.top,dpi); lg_flyout::log(row);
        log_style();
        auto root=taskbar_root ? taskbar_root.XamlRoot() : nullptr; if(!root) { lg_flyout::log(L"tip survey: no taskbar XamlRoot\n"); return; }
        auto popups=UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root);
        swprintf_s(row,L"tip survey: %u open popups of the taskbar's root\n",popups.Size()); lg_flyout::log(row);
        for(auto const& popup:popups) {
            auto child=popup.Child(); if(!child) continue;
            auto fe=child.try_as<UI::Xaml::FrameworkElement>();
            swprintf_s(row,L"tip popup: offset %.1f,%.1f child %s %.1fx%.1f windowed=%d\n",popup.HorizontalOffset(),popup.VerticalOffset(),std::wstring(winrt::get_class_name(child)).c_str(),
                fe ? fe.ActualWidth() : 0.0,fe ? fe.ActualHeight() : 0.0,int(popup.ShouldConstrainToRootBounds()==false)); lg_flyout::log(row);
            if(auto tip=child.try_as<UI::Xaml::Controls::ToolTip>()) {
                const bool own_style=tip.ReadLocalValue(UI::Xaml::FrameworkElement::StyleProperty())!=UI::Xaml::DependencyProperty::UnsetValue();
                const bool own_template=tip.ReadLocalValue(UI::Xaml::Controls::Control::TemplateProperty())!=UI::Xaml::DependencyProperty::UnsetValue();
                std::wstring target=L"none"; try { if(auto t=tip.PlacementTarget()) { target=std::wstring(winrt::get_class_name(t)); if(auto f=t.try_as<UI::Xaml::FrameworkElement>(); f && !f.Name().empty()) target+=L" #"+std::wstring(f.Name()); } } catch(...) {}
                const auto content=tip.Content(); std::wstring kind=content ? std::wstring(winrt::get_class_name(content)) : L"none";
                swprintf_s(row,L"tip: placement %d, max width %.1f, own style %d, own template %d, target %.120s, content %.80s\n",int(tip.Placement()),tip.MaxWidth(),int(own_style),int(own_template),target.c_str(),kind.c_str()); lg_flyout::log(row);
            }
            unsigned budget=80; survey_tree(child,child,0,budget);
        }
    }
public:
    void tick(UI::Xaml::Controls::Grid const& taskbar_root) {
        if(dumps_>=12) return;
        try {
            if(pending_) {
                if(!small_popup(pending_)) { pending_=nullptr; return; }
                if(GetTickCount64()-seen_<150) return;
                ++dumps_; done_.push_back(pending_); const HWND w=pending_; pending_=nullptr; dump(w,taskbar_root); return;
            }
            for(HWND x=FindWindowExW(nullptr,nullptr,lg_menu::popup_class,nullptr);x;x=FindWindowExW(nullptr,x,lg_menu::popup_class,nullptr)) {
                if(!small_popup(x) || std::find(done_.begin(),done_.end(),x)!=done_.end()) continue;
                pending_=x; seen_=GetTickCount64(); return;
            }
        } catch(...) { lg_flyout::log(L"tip survey failed\n"); dumps_=12; }
    }
};
#endif
}
