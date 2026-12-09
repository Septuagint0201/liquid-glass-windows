// M5b S4 (docs/m5b-s4-tooltips-2026-11-24.md): glass behind File Explorer's tooltips, which are
// WinUI 3 (Microsoft.UI.Xaml) ToolTips in windowed popups (Microsoft.UI.Content.PopupWindowSiteBridge,
// 159-262 x 52-53 px at 125 %, shown about 600 ms after the hover: S1).
// A ToolTip's template is ToolTip > ContentPresenter #LayoutRoot > TextBlock (S2): no panel a
// SwapChainPanel could go into. As the taskbar's tooltips (M5 S4), the glass is the card's background:
// a XAML brush of ours whose composition brush shows our swap chain, set as the ToolTip's Background,
// which the template passes to #LayoutRoot; given back at the close. The swap chain reaches WinUI 3's
// compositor through WinUI 3's own composition interop (the system one is refused: S2).
// How a tooltip is reached, as S3's menus (winui3_menu_surface.hpp), with a hook and a family of its
// own: an in-context window-event hook queues, on each WinUI 3 thread, an implicit ToolTip style (based
// on the thread's own) setting an attached property; its callback catches each new ToolTip, which is
// then followed by its Loaded and Unloaded and kept hidden (its Opacity at 0) until its glass. It shows
// with the first glass frame (a XAML fade of 100 ms), and natively 400 ms after it was loaded without.
// XAML keeps one ToolTip per owner and shows it again and again. Its popup's own system backdrop, if
// any, is set aside while it is followed (S3: a menu popup's acrylic drew a card of its own).
// No capture call is made in an event handler (S3: a File Explorer window hung so): the handlers set
// flags, the tick makes and closes surfaces, one tick at a time on a thread.
#pragma once
#include "winui3_menu_surface.hpp"
#include <winrt/Microsoft.UI.Xaml.Media.Animation.h>

// WinUI 3's composition interop (the Windows App SDK's microsoft.ui.composition.interop.h, not in this
// compiler's headers; its documentation pages are gone). Read in a process of its own (spike
// mods/liquid-glass-explorer/spikes/s4-interop, 2026-11-24): of the GUIDs found in both the Windows App
// Runtime's dcompi.dll and Microsoft.UI.Xaml.dll, WinUI 3's compositor answers six; on 0EA761A2-...
// slot 3 refuses an empty handle (E_INVALIDARG) and slot 4, given a composition swap chain, returns
// an ICompositionSurface a surface brush is made from (three runs). Its slot 5 crashed given a D3D
// device: only slots 3 and 4 are declared, and only slot 4 is called. (FAB19398-..., taken first,
// is another interface whose slot 4 is a QueryInterface-like lookup: Explorer crashed in dcompi.dll
// when the runtime called it so, once, S4.)
struct ILiquidGlassLiftedCompositorInterop : IUnknown {
    virtual HRESULT __stdcall CreateCompositionSurfaceForHandle(HANDLE swap_chain,void** result)=0;
    virtual HRESULT __stdcall CreateCompositionSurfaceForSwapChain(IUnknown* swap_chain,void** result)=0;
};
__CRT_UUID_DECL(ILiquidGlassLiftedCompositorInterop,0x0ea761a2,0x2eed,0x4a7a,0x80,0xf7,0xff,0x5e,0x6b,0x5a,0x01,0x6d)

namespace lg_wtip {
namespace MX=winrt::Microsoft::UI::Xaml; namespace MD=winrt::Microsoft::UI::Dispatching; namespace MC=winrt::Microsoft::UI::Composition;
using lg_wmenu::Kept; using lg_wmenu::TypeName; using lg_wmenu::TypeKind; using ToolTip=MX::Controls::ToolTip;
inline constexpr wchar_t tip_type[]=L"Microsoft.UI.Xaml.Controls.ToolTip";
inline std::atomic<bool> allowed{};
inline std::atomic<unsigned> logs{},faults{},summaries{},openings{},probes{};
inline constexpr unsigned fault_limit=5;
inline void note(std::wstring const& what) noexcept {
    if(logs>=800) return; ++logs;
    try { wchar_t row[400]{}; swprintf_s(row,L"wtip %.330s tid=%lu t=%.1f\n",what.c_str(),GetCurrentThreadId(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
}
inline thread_local bool quiet{};
inline void detail(std::wstring const& what) noexcept { if(!quiet) note(what); }
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"fault %s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"fault %s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"fault %s: not an hresult",where); }
    note(row);
}
// The card's background: the glass's composition brush, while an element uses it.
inline std::atomic<unsigned> connections{};
struct GlassBrush : MX::Media::XamlCompositionBrushBaseT<GlassBrush> {
    MC::CompositionBrush inner{nullptr};
    explicit GlassBrush(MC::CompositionBrush brush):inner(std::move(brush)) {}
    void OnConnected() { if(inner) this->CompositionBrush(inner); if(connections++<6) note(inner ? L"glass brush connected" : L"glass brush connected without its composition brush"); }
    void OnDisconnected() { this->CompositionBrush(nullptr); }
};
inline std::wstring brush_name(MX::Media::Brush const& b) {
    if(!b) return L"none";
    std::wstring out(winrt::get_class_name(b));
    if(auto s=b.try_as<MX::Media::SolidColorBrush>()) { const auto c=s.Color(); wchar_t m[40]{}; swprintf_s(m,L" #%02X%02X%02X%02X",c.A,c.R,c.G,c.B); out+=m; }
    return out;
}

// The glass behind one tooltip, on its File Explorer window's thread.
class Surface final {
    // win_: the popup window; rect_: the card's background area on the screen, captured and drawn;
    // card_x_, card_y_: the card's place in its window (DIPs).
    HWND top_{}; RECT win_{},rect_{}; float scale_{1},card_x_{},card_y_{}; UINT tw_{},th_{};
    ToolTip tip_{nullptr}; MX::Controls::ContentPresenter layout_{nullptr};
    std::vector<Kept> kept_; MX::UIElement shadowed_{nullptr}; MX::Media::Shadow shadow_{nullptr};
    bool cleared_{},closed_{}; float cw_{},ch_{};
    lg_live::w::D3D11Device& device_; lg_runtime::CaptureItemCache& cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    MC::CompositionSurfaceBrush surface_brush_{nullptr}; MX::Media::Brush brush_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_; uint64_t applied_style_{}; ULONGLONG started_{}; float light_x_{},light_y_{};
    lg_live::GlassRect glass_rect_{};
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    // The shoulder (the refracting band at the edge) at most half the card's height.
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; s.shoulder=std::min(s.shoulder,std::min(classic() ? 24.0F : 1000.0F,glass_rect_.height/2)); return s; }
    template<class Set> void keep(MX::DependencyObject const& owner,MX::DependencyProperty const& property,Set&& set) { kept_.push_back(Kept::of(owner,property)); set(); }
    // What the card shows, for the radius: each visible leaf's box (a text by its letters' width).
    void leaves(MX::DependencyObject const& at,int depth,std::vector<lg_live::GlassRect>& out) const {
        if(!at || depth<0 || out.size()>=32) return;
        const int count=MX::Media::VisualTreeHelper::GetChildrenCount(at);
        if(auto fe=at.try_as<MX::FrameworkElement>(); fe && fe!=tip_ && fe!=layout_) {
            if(fe.Visibility()!=MX::Visibility::Visible || fe.Opacity()<=0.01) return;
            if(count==0 && fe.ActualWidth()>0 && fe.ActualHeight()>0) {
                const auto o=fe.TransformToVisual(tip_).TransformPoint({0,0}); float x0=o.X,x1=o.X+float(fe.ActualWidth());
                if(auto text=at.try_as<MX::Controls::TextBlock>()) {
                    const auto m=text.Margin(); const float used=std::min(x1-x0,float(text.DesiredSize().Width-m.Left-m.Right));
                    if(used>0) { const auto a=text.TextAlignment(); if(a==MX::TextAlignment::Right || a==MX::TextAlignment::End) x0=x1-used; else if(a==MX::TextAlignment::Center) { x0+=(x1-x0-used)/2; x1=x0+used; } else x1=x0+used; }
                }
                out.push_back({x0,o.Y,x1-x0,float(fe.ActualHeight()),0});
            }
        }
        for(int i=0;i<count;++i) leaves(MX::Media::VisualTreeHelper::GetChild(at,i),depth-1,out);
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
public:
    unsigned presents{};
    HWND top() const { return top_; }
    // card_x, card_y: the card's top-left in the window, DIPs (window_for).
    Surface(ToolTip tip,HWND top,float card_x,float card_y,lg_live::w::D3D11Device& device,lg_runtime::CaptureItemCache& cache,std::shared_ptr<lg_runtime::CapturePolicy> policy)
        :top_(top),card_x_(card_x),card_y_(card_y),tip_(std::move(tip)),device_(device),cache_(cache),policy_(std::move(policy)) {
        using namespace winrt; using lg_live::demand;
        try {
        demand(tip_ && tip_.IsLoaded(),L"wtip loaded");
        demand(MX::Media::VisualTreeHelper::GetChildrenCount(tip_)>0,L"wtip template");
        layout_=MX::Media::VisualTreeHelper::GetChild(tip_,0).try_as<MX::Controls::ContentPresenter>(); demand(bool(layout_),L"wtip card identity");
        demand(lg_wmenu::shown(top_) && GetWindowRect(top_,&win_),L"wtip window");
        const UINT dpi=GetDpiForWindow(top_); demand(dpi>0,L"wtip dpi"); scale_=float(dpi)/96;
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(top_,MONITOR_DEFAULTTONEAREST),&info),L"wtip monitor");
        cw_=float(tip_.ActualWidth()); ch_=float(tip_.ActualHeight()); demand(cw_>=12 && ch_>=12,L"wtip card bounds");
        demand(float(win_.right-win_.left)>=cw_*scale_-2 && float(win_.bottom-win_.top)>=ch_*scale_-2,L"wtip window smaller than its card");
        // The drawn part is the card's background area on the screen (inside its border unless the
        // background reaches under it): captured there, the glass over all of it, and the brush
        // stretched over the area. On 2026-11-24 the tooltip glass was misaligned when a full-window
        // texture was positioned using the brush's offset and scale.
        { const auto b=layout_.BorderThickness(); const bool inner=layout_.BackgroundSizing()==MX::Controls::BackgroundSizing::InnerBorderEdge;
          const float bx=inner ? float(b.Left) : 0.0F,by=inner ? float(b.Top) : 0.0F,bw=cw_-(inner ? float(b.Left+b.Right) : 0.0F),bh=ch_-(inner ? float(b.Top+b.Bottom) : 0.0F);
          RECT area{win_.left+LONG(std::lround((card_x_+bx)*scale_)),win_.top+LONG(std::lround((card_y_+by)*scale_)),0,0};
          area.right=area.left+LONG(std::lround(bw*scale_)); area.bottom=area.top+LONG(std::lround(bh*scale_));
          demand(IntersectRect(&rect_,&area,&info.rcMonitor)!=0 && EqualRect(&rect_,&area),L"wtip card off its monitor"); }
        tw_=UINT(rect_.right-rect_.left); th_=UINT(rect_.bottom-rect_.top); demand(tw_>=8 && th_>=8 && tw_<=4096 && th_<=4096,L"wtip extent");
        { const float w=float(tw_)/scale_,h=float(th_)/scale_; glass_rect_={0,0,w,h,std::min(radius(),std::min(w,h)/2)}; }
        demand(bool(policy_),L"wtip capture lease");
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
        auto compositor=MX::Hosting::ElementCompositionPreview::GetElementVisual(tip_).Compositor();
        auto interop=compositor.try_as<ILiquidGlassLiftedCompositorInterop>(); demand(bool(interop),L"wtip composition interop");
        MC::ICompositionSurface surface{nullptr};
        check_hresult(interop->CreateCompositionSurfaceForSwapChain(chain_.get(),put_abi(surface))); demand(bool(surface),L"wtip composition surface");
        surface_brush_=compositor.CreateSurfaceBrush(surface); surface_brush_.Stretch(MC::CompositionStretch::Fill);
        brush_=winrt::make<GlassBrush>(surface_brush_);
        policy_->exclude();
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
        wchar_t text[300]{}; swprintf_s(text,L"surface made: window %ldx%ld px at %ld,%ld, card %.1f,%.1f %.1fx%.1f; drawn: its background area, %ux%u px at %ld,%ld, radius %.1f",win_.right-win_.left,win_.bottom-win_.top,win_.left,win_.top,
            card_x_,card_y_,cw_,ch_,tw_,th_,rect_.left,rect_.top,glass_rect_.radius); detail(text);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    // The first glass frame: the card's background becomes the glass; round, its corners the
    // glass's, its stroke's colour and its shadow gone (the stroke's width stays, so nothing moves).
    void show_glass() {
        if(cleared_) return; cleared_=true;
        namespace C=MX::Controls;
        // Square: WinUI 3 paints a rounded background as a composition shape, which a swap chain's
        // surface does not fill. In the S4 test, a solid colour through the same brush and the glass on
        // its own visual both appeared. The surface used as a rounded background was transparent.
        // The glass draws its own rounded shape, clear outside it.
        keep(tip_,C::Control::BackgroundProperty(),[&]{ tip_.Background(brush_); });
        keep(tip_,C::Control::CornerRadiusProperty(),[&]{ tip_.CornerRadius({0,0,0,0}); });
        if(layout_.Background()!=brush_) { note(L"the card's background does not follow the ToolTip's: native"); throw winrt::hresult_error(E_FAIL,L"wtip background not bound"); }
        // The stroke goes in both presets: around a square background it would not follow the glass's
        // corners; the shadow goes in round.
        keep(tip_,C::Control::BorderBrushProperty(),[&]{ tip_.BorderBrush(MX::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0})); });
        if(classic()) return;
        try { if(auto s=layout_.Shadow()) { shadowed_=layout_; shadow_=s; layout_.Shadow(nullptr); } else if(auto t=tip_.Shadow()) { shadowed_=tip_; shadow_=t; tip_.Shadow(nullptr); } } catch(...) {}
    }
    enum class Tick { ok, gone, moved };
    Tick tick(lg_runtime::Settings const& config) {
        using lg_live::demand;
        if(!lg_wmenu::shown(top_) || !tip_.IsLoaded()) return Tick::gone;
        RECT now{}; if(!GetWindowRect(top_,&now)) return Tick::gone;
        if(std::abs(now.left-win_.left)>2 || std::abs(now.top-win_.top)>2 || std::abs(now.right-win_.right)>2 || std::abs(now.bottom-win_.bottom)>2) {
            wchar_t text[160]{}; swprintf_s(text,L"window moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld",win_.left,win_.top,win_.right-win_.left,win_.bottom-win_.top,now.left,now.top,now.right-now.left,now.bottom-now.top); detail(text); return Tick::moved; }
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        demand(source_->frozen() || policy_->active(),L"wtip capture policy changed");
        // A card whose size settles after the surface is made: a new surface (its window follows it).
        if(std::abs(float(tip_.ActualWidth())-cw_)>0.05F || std::abs(float(tip_.ActualHeight())-ch_)>0.05F) { detail(L"card resized"); return Tick::moved; }
        cache_.poll(); (void)source_->poll();
        if(source_->accepted<=2) return Tick::ok;
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); demand(policy_->restore(),L"wtip still backdrop could not lift the capture exclusion");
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

// One followed ToolTip (XAML shows the same one again and again).
struct Entry {
    winrt::weak_ref<ToolTip> tip;
    std::vector<Kept> hidden; // Opacity 0 until the glass
    std::vector<Kept> aside;  // its popup's system backdrop, away while it is followed
    bool loaded{},gave_up{},revealed{},summarized{},unload_pending{},seen_open{}; double loaded_at{},left_at{};
    HWND seen_window{}; RECT seen_rect{}; double seen_at{};
    std::unique_ptr<Surface> surface; unsigned restarts{},presents{},ordinal{}; double glass_ms{-1}; wchar_t const* native_why{};
};
// The tooltips of one WinUI 3 thread: its style, its followed ToolTips, their surfaces, one device.
struct Host {
    std::vector<std::unique_ptr<Entry>> entries;
    lg_live::w::D3D11Device device; std::unique_ptr<lg_runtime::CaptureItemCache> cache; bool resources{}; ULONGLONG idle_since{};
    MD::DispatcherQueueTimer timer{nullptr}; unsigned interval{};
    lg_style::GlassStyle style{}; uint64_t generation{}; lg_runtime::Settings settings{};
    winrt::Windows::Foundation::IInspectable key{nullptr}; MX::Style ours{nullptr},base{nullptr}; bool own{},styled{};
    std::vector<std::unique_ptr<Surface>> closing; // set aside in an event handler, closed by the tick
    void refresh() { std::lock_guard lock(lg_runtime::SwitcherHost::shared.mutex); auto const& s=lg_runtime::SwitcherHost::shared; style=s.style; generation=s.generation; settings=s.settings; }
};
inline thread_local Host* here{};
inline thread_local bool queued{},ticking{};
inline std::atomic<unsigned> styled_threads{};
inline void caught(MX::DependencyObject const& object);
inline void tick();
inline void ensure_timer();
inline MX::DependencyProperty const& property() {
    thread_local MX::DependencyProperty p{nullptr};
    if(!p) p=MX::DependencyProperty::RegisterAttached(winrt::hstring(L"LiquidGlassTip3"+std::to_wstring(GetCurrentThreadId())),TypeName{L"Boolean",TypeKind::Primitive},
        TypeName{L"Microsoft.UI.Xaml.Controls.Grid",TypeKind::Metadata},
        MX::PropertyMetadata(nullptr,MX::PropertyChangedCallback([](MX::DependencyObject const& object,MX::DependencyPropertyChangedEventArgs const&) { try { caught(object); } catch(...) {} })));
    return p;
}
inline void set_interval(unsigned ms) {
    if(!here || !here->timer || here->interval==ms) return;
    try { here->timer.Stop(); here->timer.Interval(std::chrono::milliseconds(ms)); here->timer.Start(); here->interval=ms; } catch(...) {}
}
inline bool any_surface() { if(!here) return false; for(auto const& e:here->entries) if(e->surface) return true; return false; }
inline void hide(Entry& e,ToolTip const& tip) {
    try { e.hidden.push_back(Kept::of(tip,MX::UIElement::OpacityProperty())); tip.Opacity(0); } catch(...) {}
}
// Shown: its opacity back, faded in over 100 ms (the backdrop stays aside under the glass).
inline void reveal(Entry& e,bool fade=false) noexcept {
    const bool was=!e.hidden.empty();
    for(auto it=e.hidden.rbegin();it!=e.hidden.rend();++it) it->give_back(); e.hidden.clear(); e.revealed=true;
    if(fade && was) try { if(auto tip=e.tip.get()) {
        namespace A=MX::Media::Animation;
        A::DoubleAnimation a; a.From(0.0); a.To(tip.Opacity()); a.Duration(MX::DurationHelper::FromTimeSpan(std::chrono::milliseconds(100))); a.FillBehavior(A::FillBehavior::Stop);
        A::Storyboard s; A::Storyboard::SetTarget(a,tip); A::Storyboard::SetTargetProperty(a,L"Opacity"); s.Children().Append(a); s.Begin(); } } catch(...) {}
}
// Native again: its opacity and its popup's backdrop back.
inline void restore(Entry& e) noexcept { reveal(e); for(auto it=e.aside.rbegin();it!=e.aside.rend();++it) it->give_back(); e.aside.clear(); }
inline void hide_backdrop(Entry& e,ToolTip const& tip) {
    try {
        auto popup=lg_wmenu::popup_of(tip); if(!popup) return;
        auto backdrop=popup.SystemBackdrop(); if(!backdrop) return;
        bool kept=false; for(auto const& k:e.aside) kept=kept || k.owner==popup;
        if(!kept) e.aside.push_back(Kept::of(popup,MX::Controls::Primitives::Popup::SystemBackdropProperty()));
        popup.SystemBackdrop(nullptr);
    } catch(...) { fault(L"popup backdrop"); }
}
// What a tooltip is made of, for the first ones (the template, its fill and its popup's backdrop).
inline void probe(ToolTip const& tip) noexcept {
    if(probes>=6) return; ++probes;
    try {
        std::wstring row=L"tooltip: background "+brush_name(tip.Background());
        auto layout=MX::Media::VisualTreeHelper::GetChildrenCount(tip)>0 ? MX::Media::VisualTreeHelper::GetChild(tip,0) : nullptr;
        row+=L"; template root "+(layout ? std::wstring(winrt::get_class_name(layout)) : std::wstring(L"none"));
        if(auto cp=layout ? layout.try_as<MX::Controls::ContentPresenter>() : nullptr) { row+=std::wstring(L" #")+std::wstring(cp.Name())+(cp.Background()==tip.Background() ? L" (background bound)" : L" (background its own: "+brush_name(cp.Background())+L")"); if(cp.Shadow()) row+=L", a shadow"; }
        const auto c=tip.CornerRadius(); const auto b=tip.BorderThickness(); const auto p=tip.Padding();
        wchar_t m[200]{}; swprintf_s(m,L"; corners %.1f, border %.1f, padding %.1f,%.1f,%.1f,%.1f, stroke %s; card %.1fx%.1f",c.TopLeft,b.Left,p.Left,p.Top,p.Right,p.Bottom,brush_name(tip.BorderBrush()).c_str(),tip.ActualWidth(),tip.ActualHeight()); row+=m;
        auto popup=lg_wmenu::popup_of(tip); row+=L"; popup "+(popup ? std::wstring(L"backdrop ")+(popup.SystemBackdrop() ? std::wstring(winrt::get_class_name(popup.SystemBackdrop())) : std::wstring(L"none")) : std::wstring(L"not found"));
        note(row);
    } catch(...) { note(L"tooltip probe failed"); }
}
inline void trim() noexcept {
    try { if(!here || !here->device.ready()) return; winrt::com_ptr<IDXGIDevice3> dxgi;
        if(SUCCEEDED(here->device.device()->QueryInterface(__uuidof(IDXGIDevice3),dxgi.put_void()))) { here->device.context()->ClearState(); here->device.context()->Flush(); dxgi->Trim(); } } catch(...) {}
}
// keep_hidden: a closed tooltip stays hidden while closed, so its next showing starts hidden.
inline void finish(Entry& e,wchar_t const* why,bool keep_hidden=false) noexcept {
    if(e.surface) { const unsigned p=e.surface->presents; e.presents+=p; (void)e.surface->close(); e.surface.reset();
        wchar_t text[120]{}; swprintf_s(text,L"surface closed (%s) presents=%u",why,p); detail(text); trim(); }
    if(!keep_hidden) restore(e); else e.revealed=false;
    if(here && !any_surface()) here->idle_since=GetTickCount64();
}
inline void summarize(Entry& e) noexcept {
    if(e.summarized || !e.ordinal) return; e.summarized=true;
    if(summaries>=3000) return; ++summaries;
    try { wchar_t text[220]{};
        if(e.glass_ms>=0) swprintf_s(text,L"wtip opening %u: glass %.1f ms after it was loaded, presents %u, rebuilds %u\n",e.ordinal,e.glass_ms,e.presents,e.restarts);
        else if(!e.seen_open) swprintf_s(text,L"wtip opening %u: not shown (its popup never opened with a card)\n",e.ordinal);
        else swprintf_s(text,L"wtip opening %u: native (%s), presents %u\n",e.ordinal,e.native_why ? e.native_why : L"no glass",e.presents);
        lg_flyout::log(text); } catch(...) {}
}
inline Entry* find(ToolTip const& tip) { if(!here) return nullptr; for(auto& e:here->entries) if(e->tip.get()==tip) return e.get(); return nullptr; }
inline void ensure_device() {
    if(lg_live::device_stale(here->device,any_surface())) { const bool kept=here->device.ready(); here->cache.reset(); here->device.shutdown(); lg_live::demand(here->device.initialize(true),L"wtip D3D device"); if(kept) note(L"D3D device made again: the kept one was removed or its adapters stale (a display change)"); }
    if(!here->cache) here->cache=std::make_unique<lg_runtime::CaptureItemCache>();
    here->resources=true;
}
inline void release_devices() noexcept {
    if(!here || !here->resources || any_surface()) return;
    try { if(here->cache) here->cache->release(); } catch(...) {}
    here->cache.reset(); try { here->device.shutdown(); } catch(...) {} here->resources=false;
}
// A tooltip's window: a popup window of this thread, shown, not taken, the card's size and at most
// 40 px more each way (the shadow room, nearly the same in both). The card's place in it: from its
// place in its root and that root's island on the screen (a File Explorer window's), else centred.
struct Found { HWND window; float x,y; bool measured; };
inline std::optional<Found> window_for(ToolTip const& tip) {
    const double w=tip.ActualWidth(),h=tip.ActualHeight(); if(w<12 || h<12) return std::nullopt;
    const auto p=tip.TransformToVisual(nullptr).TransformPoint({0,0});
    for(HWND x:lg_wmenu::thread_windows(lg_wmenu::popup_class)) {
        if(!lg_wmenu::shown(x)) continue;
        bool taken=false; if(here) for(auto const& e:here->entries) taken=taken || (e->surface && e->surface->top()==x); if(taken) continue;
        RECT r{}; if(!GetWindowRect(x,&r)) continue; const double s=double(GetDpiForWindow(x))/96; if(s<=0) continue;
        const double dw=double(r.right-r.left)-w*s,dh=double(r.bottom-r.top)-h*s;
        if(dw<-2 || dw>40 || dh<-2 || dh>40 || std::abs(dw-dh)>6) continue;
        for(HWND i:lg_wmenu::thread_islands()) { RECT ir{}; if(!GetWindowRect(i,&ir)) continue;
            const double mx=double(ir.left)+p.X*s-double(r.left),my=double(ir.top)+p.Y*s-double(r.top);
            if(mx>=-1 && mx<=dw+1 && my>=-1 && my<=dh+1) return Found{x,float(std::max(0.0,mx)/s),float(std::max(0.0,my)/s),true}; }
        return Found{x,float(std::max(0.0,dw/2)/s),float(std::max(0.0,dh/2)/s),false};
    }
    return std::nullopt;
}
inline void begin(Entry& e) {
    e.loaded=true; e.loaded_at=lg_flyout::qms(); e.gave_up=false; e.revealed=false; e.restarts=0; e.presents=0; e.glass_ms=-1; e.native_why=nullptr; e.summarized=false; e.seen_open=false;
    e.ordinal=++openings; quiet=e.ordinal>12;
}
// Room for one more: when 64 are followed, the one closed longest (at least 1 s) is let go.
inline bool make_room() {
    if(!here || ticking) return here && here->entries.size()<64;
    here->entries.erase(std::remove_if(here->entries.begin(),here->entries.end(),[](auto const& e){ return !e->tip.get() && !e->surface; }),here->entries.end());
    if(here->entries.size()<64) return true;
    const double now=lg_flyout::qms(); auto oldest=here->entries.end();
    for(auto it=here->entries.begin();it!=here->entries.end();++it) { auto const& e=**it; if(e.loaded || e.surface || now-e.left_at<1000) continue; if(oldest==here->entries.end() || e.left_at<(*oldest)->left_at) oldest=it; }
    if(oldest==here->entries.end()) return false;
    restore(**oldest); here->entries.erase(oldest); return true;
}
// The style's callback, inside XAML's styling of a ToolTip on this thread: hidden and followed.
inline void caught(MX::DependencyObject const& object) {
    if(!here || !allowed || faults>=fault_limit) return;
    auto tip=object.try_as<ToolTip>(); if(!tip || tip.IsLoaded() || find(tip)) return;
    if(!make_room()) { note(L"tooltip not followed: 64 followed, none closed"); return; }
    auto e=std::make_unique<Entry>(); e->tip=winrt::make_weak(tip); e->left_at=lg_flyout::qms();
    hide(*e,tip);
    auto weak=winrt::make_weak(tip);
    tip.Loaded([weak](auto const&,auto const&) { try { if(!here) return; auto t=weak.get(); if(!t) return; auto* x=find(t); if(!x) return;
        // Loaded again before the tick closed its last showing: that surface is set aside for the
        // tick (no capture call here), and the tooltip stays hidden.
        if(x->unload_pending && !ticking) { x->unload_pending=false; if(x->surface) { x->presents+=x->surface->presents; here->closing.push_back(std::move(x->surface)); } summarize(*x); }
        if(allowed && x->hidden.empty()) hide(*x,t);
        if(allowed) hide_backdrop(*x,t);
        begin(*x);
        set_interval(lg_runtime::dispatch_interval_ms);
        MD::DispatcherQueue::GetForCurrentThread().TryEnqueue(MD::DispatcherQueuePriority::High,[]{ try { tick(); } catch(...) { fault(L"first tick"); } }); } catch(...) { fault(L"loaded"); } });
    tip.Unloaded([weak](auto const&,auto const&) { try { if(!here) return; auto t=weak.get(); if(!t) return;
        if(auto* x=find(t)) { x->unload_pending=true; x->loaded=false; x->left_at=lg_flyout::qms();
            if(allowed && !x->gave_up && x->hidden.empty()) hide(*x,t);
            set_interval(lg_runtime::dispatch_interval_ms); } } catch(...) {} });
    here->entries.push_back(std::move(e));
    ensure_timer();
}
// This thread's style out of its resources (the thread's own back), and its tooltips given back.
inline void unstyle() noexcept {
    if(!here) return;
    for(auto& e:here->entries) { finish(*e,L"session"); summarize(*e); }
    here->entries.clear();
    if(here->styled) {
        try { auto resources=MX::Application::Current().Resources();
            if(resources.HasKey(here->key) && resources.Lookup(here->key)==here->ours) { if(here->own && here->base) resources.Insert(here->key,here->base); else resources.Remove(here->key); }
            note(L"style removed"); } catch(...) { fault(L"unstyle"); }
        here->ours=nullptr; here->base=nullptr; here->styled=false; --styled_threads;
    }
    release_devices(); queued=false;
}
inline void tick() {
    if(!here || ticking) return;
    ticking=true; struct Done { ~Done() { ticking=false; } } done;
    here->refresh(); lg_flyout::style_override=&here->style; lg_flyout::generation_override=&here->generation;
    if(!here->closing.empty()) { for(auto& s:here->closing) if(s) (void)s->close(); here->closing.clear(); trim(); }
    if(!allowed || faults>=fault_limit) { unstyle(); set_interval(500); return; }
    const double now=lg_flyout::qms(); bool active=false;
    std::vector<Entry*> walk; walk.reserve(here->entries.size()); for(auto& owned:here->entries) walk.push_back(owned.get());
    for(Entry* owned:walk) {
        auto& e=*owned; auto tip=e.tip.get();
        if(e.unload_pending) { e.unload_pending=false; finish(e,L"closed",allowed && !e.hidden.empty()); summarize(e); active=true; if(!e.loaded) continue; }
        if(!tip) { finish(e,L"gone"); continue; }
        if(!e.loaded || e.gave_up) continue;
        active=true; lg_wmenu::hold_chrome(); // the window's chrome glass goes still meanwhile (lg_wmenu)
        try {
            if(lg_surfaces::fault_test(lg_surfaces::explorer_tips)) throw winrt::hresult_error(E_FAIL,L"fault test");
            if(!e.seen_open && tip.IsOpen() && tip.ActualWidth()>0 && tip.ActualHeight()>0) { e.seen_open=true; probe(tip); }
            if(!e.surface && e.seen_open) {
                auto found=window_for(tip);
                if(found) { RECT r{}; GetWindowRect(found->window,&r);
                    if(found->window!=e.seen_window || !EqualRect(&r,&e.seen_rect)) { e.seen_window=found->window; e.seen_rect=r; e.seen_at=now; }
                    if(now-e.seen_at<15) continue; }
                if(found) {
                    if(!here->settings.enabled || !here->settings.capture_consent || !here->settings.valid()) { e.native_why=L"glass off"; e.gave_up=true; finish(e,L"off"); continue; }
                    if(!lg_wmenu::chrome_clear()) continue; // the window's chrome glass still keeps it out of captures
                    std::shared_ptr<lg_runtime::CapturePolicy> lease;
                    { std::lock_guard hold(lg_runtime::SwitcherHost::shared.policies_mutex);
                      if(auto* policies=lg_runtime::SwitcherHost::shared.policies) lease=policies->acquire(found->window); }
                    if(!lease) { e.native_why=L"no session"; e.gave_up=true; finish(e,L"no session"); continue; }
                    ensure_device();
                    const auto began=lg_flyout::qms();
                    e.surface=std::make_unique<Surface>(tip,found->window,found->x,found->y,here->device,*here->cache,std::move(lease));
                    wchar_t row[200]{}; swprintf_s(row,L"surface started in %.1f ms, %.1f ms after loading; card %.1f,%.1f in its window (%s)",lg_flyout::qms()-began,lg_flyout::qms()-e.loaded_at,found->x,found->y,found->measured ? L"measured" : L"centred");
                    detail(row);
                }
            }
            if(e.surface) {
                const auto result=e.surface->tick(here->settings);
                if(result==Surface::Tick::gone) { finish(e,L"gone"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"gone before its glass"; continue; }
                if(result==Surface::Tick::moved) { e.presents+=e.surface->presents; (void)e.surface->close(); e.surface.reset();
                    if(++e.restarts>5) { note(L"moved too often: native"); finish(e,L"moved"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"moved too often"; continue; } }
            }
            if(!e.revealed && e.surface && e.surface->presents>0) { reveal(e,true); e.glass_ms=now-e.loaded_at;
                wchar_t row[80]{}; swprintf_s(row,L"glass shown %.1f ms after loading",e.glass_ms); detail(row); }
            if(!e.revealed && now-e.loaded_at>=400 && e.seen_open) { note(L"no glass in 400 ms: native"); e.native_why=L"no glass in 400 ms"; finish(e,L"late"); e.gave_up=true; }
        } catch(...) { fault(L"tick"); finish(e,L"fault"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"fault"; }
    }
    if(!active) { set_interval(250); if(here->resources && !any_surface() && GetTickCount64()-here->idle_since>=5000) release_devices(); }
}
inline void ensure_timer() {
    if(!here || here->timer) return;
    try { here->timer=MD::DispatcherQueue::GetForCurrentThread().CreateTimer(); here->interval=0; set_interval(250);
        here->timer.Tick([](auto const&,auto const&) { try { tick(); } catch(...) { fault(L"timer"); } }); here->timer.Start(); } catch(...) { fault(L"timer start"); }
}
// On a WinUI 3 thread, from its DispatcherQueue: the ToolTip style in this thread's application
// resources (based on the thread's own; nothing placed over a value that is not a style).
inline void prepare() noexcept {
    if(!allowed || faults>=fault_limit) { queued=false; return; }
    try {
        if(!here) here=new Host{};
        if(here->styled) return;
        if(!lg_wmenu::modules_as_admitted()) { note(L"style not placed: a pinned module loaded from another place"); return; }
        auto app=MX::Application::Current(); if(!app) { note(L"style not placed: no WinUI 3 application on this thread"); return; }
        auto resources=app.Resources();
        const TypeName name{tip_type,TypeKind::Metadata}; auto key=winrt::box_value(name);
        const bool own=resources.HasKey(key); MX::Style base{nullptr}; try { if(own) base=resources.Lookup(key).try_as<MX::Style>(); } catch(...) {}
        if(own && !base) { note(L"style not placed: the ToolTip resource here is not a style"); return; }
        MX::Style ours(name); if(base) ours.BasedOn(base); ours.Setters().Append(MX::Setter(property(),winrt::box_value(true)));
        resources.Insert(key,ours); here->key=key; here->ours=ours; here->base=base; here->own=own; here->styled=true; ++styled_threads;
        wchar_t row[120]{}; swprintf_s(row,L"style placed on this thread%s, %u WinUI 3 threads styled",own ? L" (based on its own)" : L"",styled_threads.load()); note(row);
        ensure_timer();
    } catch(...) { fault(L"style"); }
}
inline void CALLBACK on_event(HWINEVENTHOOK,DWORD,HWND w,LONG object,LONG child,DWORD,DWORD) noexcept {
    try {
        if(queued || object!=OBJID_WINDOW || child!=CHILDID_SELF || !w || !allowed) return;
        wchar_t cls[64]{}; if(!GetClassNameW(w,cls,64)) return;
        if(wcscmp(cls,lg_wmenu::island_class)!=0 && wcscmp(cls,lg_wmenu::popup_class)!=0 && wcscmp(cls,L"XamlExplorerHostIslandWindow_WASDK")!=0) return;
        auto queue=MD::DispatcherQueue::GetForCurrentThread(); if(!queue) return;
        queued=true;
        queue.TryEnqueue(MD::DispatcherQueuePriority::High,[]{ prepare(); });
    } catch(...) {}
}
inline HWINEVENTHOOK hook{};
// On the taskbar's thread at every runtime tick: whether the family runs, and its hook.
inline void tick(bool on) {
    allowed=on && faults<fault_limit;
    if(!allowed) { if(hook) { UnhookWinEvent(hook); hook=nullptr; lg_flyout::log(L"wtip hook removed\n"); } return; }
    if(hook) return;
    HMODULE self{}; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&on_event),&self);
    hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,self,on_event,GetCurrentProcessId(),0,WINEVENT_INCONTEXT|WINEVENT_SKIPOWNTHREAD);
    wchar_t row[120]{}; swprintf_s(row,hook ? L"wtip hook in place\n" : L"wtip hook refused: %lu\n",GetLastError()); lg_flyout::log(row);
}
inline void stop() noexcept { allowed=false; if(hook) { UnhookWinEvent(hook); hook=nullptr; lg_flyout::log(L"wtip hook removed\n"); } }
}
