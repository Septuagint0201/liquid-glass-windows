// M5 S2 (docs/m5-s2-winx-osd-2026-11-23.md): glass behind the volume (and brightness) OSD.
// The OSD is an island of its own thread in Explorer (XamlExplorerHostIslandWindow, 234x62 DIP),
// made at its first showing and kept, its window hidden between showings:
//   HWConfirmatorUI.ConfirmatorHostControl > Canvas #ConfirmatorFrameCanvas > Grid
//     > Grid #ConfirmatorMainGrid 193.6x48.8 @20,0 (AcrylicBrush, corners 8: the card)
//       > Grid #VolumeConfirmator > Button (mute, 32x32, corners 4), Slider #volumeSlider, TextBlock
// Its thread has resources of its own and the content stays, so no style reaches it: the first
// showing in an Explorer process is located by one locator connection, made on the taskbar's
// thread once the OSD has been shown 400 ms without a break and no desktop switch was seen for 3 s
// (the desktop name shown at Win+Ctrl+arrow is a window of the same class and size, and locating
// around desktop switches is what crashed Explorer in M2). The locator hands #ConfirmatorMainGrid
// to a host on the OSD's thread, which from then on works there alone: while the OSD is hidden its
// card is kept hidden; at a showing (seen by the in-context window-event hook of the keyboard-layout
// switcher, or the host's timer) a surface is made, the card's acrylic is cleared and the card
// shows with the first glass frame. Without glass 300 ms after the showing, the native card shows.
// The slider and its parts are never changed (M4 S8: a layout cycle in Quick Settings' slider).
// The OSD's window is in a band EnumWindows and EnumThreadWindows do not list (FindWindowEx finds
// it); it is shown at its last showing's size first and takes this showing's 45 ms later.
#pragma once
#include "menu_surface.hpp"
#include <winrt/Windows.UI.Xaml.Media.Animation.h>

namespace lg_osd {
namespace UI=winrt::Windows::UI;
using Grid=winrt::Windows::UI::Xaml::Controls::Grid; using Border=winrt::Windows::UI::Xaml::Controls::Border; using Control=winrt::Windows::UI::Xaml::Controls::Control;
inline constexpr wchar_t window_class[]=L"XamlExplorerHostIslandWindow";
inline std::atomic<bool> allowed{}; inline std::atomic<DWORD> thread{}; inline std::atomic<unsigned> logs{},faults{},summaries{},openings{};
inline thread_local bool quiet{};
inline void note(std::wstring const& what) noexcept {
    if(logs>=400) return; ++logs;
    try { wchar_t row[360]{}; swprintf_s(row,L"osd %s tid=%lu t=%.1f\n",what.c_str(),GetCurrentThreadId(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
}
inline void detail(std::wstring const& what) noexcept { if(!quiet) note(what); }
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"fault %s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"fault %s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"fault %s: not an hresult",where); }
    note(row);
}

// The glass behind the OSD's card, on its thread (as the keyboard-layout switcher's, M4 S6).
class Surface final {
    HWND top_{}; RECT rect_{}; float scale_{1}; UINT tw_{},th_{};
    Grid card_{nullptr}; UI::Xaml::FrameworkElement content_{nullptr};
    std::vector<lg_menu::Kept> kept_;
    struct Shadowed { UI::Xaml::UIElement element{nullptr}; UI::Xaml::Media::Shadow shadow{nullptr}; }; std::vector<Shadowed> shadows_;
    bool cleared_{},aligned_{},closed_{}; float plane_x_{},plane_y_{};
    lg_live::w::D3D11Device device_; std::unique_ptr<lg_runtime::CaptureItemCache> cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    Border plane_{nullptr}; UI::Composition::SpriteVisual sprite_{nullptr}; UI::Composition::CompositionSurfaceBrush brush_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_; uint64_t applied_style_{}; ULONGLONG started_{}; float light_x_{},light_y_{};
    lg_live::GlassRect glass_rect_{}; float gx_{},gy_{},card_x_{},card_y_{};
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; if(classic()) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    // The card's buttons (the mute button): a circle in the round preset.
    static bool button(UI::Xaml::DependencyObject const& at) { return std::wstring_view(winrt::get_class_name(at))==L"Windows.UI.Xaml.Controls.Button"; }
    struct Box { float x0,y0,x1,y1,rho; };
    void content(UI::Xaml::DependencyObject const& at,int depth,std::vector<Box>& out,float cw,float ch) const {
        if(!at || depth<0 || out.size()>=200) return;
        auto fe=at.try_as<UI::Xaml::FrameworkElement>();
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        if(fe) {
            if(fe.Visibility()!=UI::Xaml::Visibility::Visible || (fe!=card_ && fe.Opacity()<=0.01) || fe==plane_) return; // the card itself may be hidden (Opacity 0) until its glass
            const float w=float(fe.ActualWidth()),h=float(fe.ActualHeight());
            float rho=0; bool panel=false,paints=false;
            if(auto b=at.try_as<Border>()) { panel=true; rho=float(b.CornerRadius().TopLeft); paints=lg_menu::seen_brush(b.Background()) || lg_menu::seen_brush(b.BorderBrush()); }
            else if(auto g=at.try_as<UI::Xaml::Controls::Panel>()) { panel=true; paints=lg_menu::seen_brush(g.Background()); if(auto gr=at.try_as<Grid>()) rho=float(gr.CornerRadius().TopLeft); }
            else if(auto c=at.try_as<UI::Xaml::Controls::ContentPresenter>()) { panel=true; rho=float(c.CornerRadius().TopLeft); paints=lg_menu::seen_brush(c.Background()); }
            const bool round_button=button(at) && w>=24 && h>=24;
            if(round_button) rho=classic() ? float(at.as<Control>().CornerRadius().TopLeft) : std::min(w,h)/2;
            const bool round=rho>0,covering=w>=cw*0.9F && h>=ch*0.6F;
            const bool drawn=round_button || (count==0 ? (!panel || paints || round) : round);
            if(w>0 && h>0 && fe!=card_ && !covering && drawn) {
                const auto o=fe.TransformToVisual(card_).TransformPoint({0,0}); float x0=o.X,x1=o.X+w;
                if(auto text=at.try_as<UI::Xaml::Controls::TextBlock>()) {
                    const auto m=text.Margin(); const float used=std::min(w,float(text.DesiredSize().Width-m.Left-m.Right));
                    if(used>0 && used<w) { const auto a=text.TextAlignment(); if(a==UI::Xaml::TextAlignment::Right || a==UI::Xaml::TextAlignment::End) x0=x1-used; else if(a==UI::Xaml::TextAlignment::Center) { x0+=(w-used)/2; x1=x0+used; } else x1=x0+used; }
                }
                out.push_back({x0,o.Y,x1,o.Y+h,round ? std::min(rho,std::min(w,h)/2) : 0.0F});
            }
            if(round_button) return;
        }
        for(int i=0;i<count;++i) content(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth-1,out,cw,ch);
    }
    static bool fits(float ix,float iy,float rho,float R,float clearance) {
        if(ix>=R || iy>=R) return true;
        rho=std::clamp(rho,0.0F,std::max(0.0F,R-clearance));
        const float cx=ix+rho,cy=iy+rho; if(cx>=R || cy>=R) return true;
        return std::hypot(R-cx,R-cy)<=R-clearance-rho;
    }
    // Round: the card grown evenly into the island's free space (none: the card is at the island's
    // top), with the largest radius within the style's at which what the card shows at its corners
    // (the mute button as a circle, the level's text) stays inside the arc, 6 DIP clear.
    // Classic: the card with its corner.
    lg_live::GlassRect shape(float cx,float cy,float cw,float ch,std::vector<Box> const& boxes) {
        const float native=std::max(1.0F,float(card_.CornerRadius().TopLeft));
        if(classic()) return {cx,cy,cw,ch,std::min(native,std::min(cw,ch)/2)};
        const auto island=card_.XamlRoot().Size();
        const float margin=std::max(0.0F,std::min({cx,cy,float(island.Width)-(cx+cw),float(island.Height)-(cy+ch)}));
        const float g=std::clamp(margin-1.0F,0.0F,14.0F),W=cw+2*g,H=ch+2*g;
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
        wchar_t text[160]{}; swprintf_s(text,L"shape from %u elements: grown %.1f, radius %.1f",unsigned(boxes.size()),g,R); detail(text);
        return {cx-g,cy-g,W,H,R};
    }
    template<class Set> void keep(UI::Xaml::DependencyObject const& owner,UI::Xaml::DependencyProperty const& property,Set&& set) { kept_.push_back(lg_menu::Kept::of(owner,property)); set(); }
public:
    unsigned presents{};
    Surface(Grid card,HWND top,lg_runtime::Policies& policies):top_(top),card_(std::move(card)) {
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        try {
        demand(card_ && card_.IsLoaded() && card_.XamlRoot(),L"osd card");
        content_=card_.XamlRoot().Content().try_as<UI::Xaml::FrameworkElement>(); demand(bool(content_),L"osd island content");
        demand(card_.Background() && std::wstring_view(get_class_name(card_.Background())).ends_with(L"AcrylicBrush"),L"osd card material");
        demand(IsWindowVisible(top_) && GetWindowRect(top_,&rect_),L"osd window");
        const UINT dpi=GetDpiForWindow(top_); demand(dpi>0,L"osd dpi"); scale_=float(dpi)/96;
        tw_=UINT(rect_.right-rect_.left); th_=UINT(rect_.bottom-rect_.top); demand(tw_>=16 && th_>=16 && tw_<=4096 && th_<=4096,L"osd extent");
        const auto at=card_.TransformToVisual(content_).TransformPoint({0,0}); const float cw=float(card_.ActualWidth()),ch=float(card_.ActualHeight());
        demand(cw>=16 && ch>=16,L"osd card bounds");
        // The window shows first at its last showing's size with nothing laid out in the card, and
        // takes this showing's size about 45 ms later: settling until the card shows something.
        std::vector<Box> boxes; content(card_,40,boxes,cw,ch); demand(!boxes.empty(),L"osd content not shown yet");
        glass_rect_=shape(at.X,at.Y,cw,ch,boxes); gx_=glass_rect_.left-at.X; gy_=glass_rect_.top-at.Y; card_x_=at.X; card_y_=at.Y;
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(top_,MONITOR_DEFAULTTONULL),&info),L"osd monitor");
        demand(rect_.left>=info.rcMonitor.left && rect_.top>=info.rcMonitor.top && rect_.right<=info.rcMonitor.right && rect_.bottom<=info.rcMonitor.bottom,L"osd window off its monitor");
        demand(device_.initialize(true),L"osd D3D device");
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
        sprite_=compositor.CreateSpriteVisual(); sprite_.Size({float(tw_),float(th_)}); sprite_.Scale({1/scale_,1/scale_,1});
        sprite_.Offset({-at.X,-at.Y,0}); sprite_.Brush(brush_);
        plane_=Border(); plane_.Name(L"LiquidGlassOsdOutput"); plane_.IsHitTestVisible(false);
        Grid::SetRowSpan(plane_,64); Grid::SetColumnSpan(plane_,64);
        ElementCompositionPreview::SetElementChildVisual(plane_,sprite_); card_.Children().InsertAt(0,plane_);
        policy_->exclude();
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
        const auto island=card_.XamlRoot().Size();
        wchar_t text[300]{}; swprintf_s(text,L"surface made: window %ux%u px at %ld,%ld, island %.1fx%.1f, card %.1f,%.1f %.1fx%.1f, glass %.1f,%.1f %.1fx%.1f radius %.1f",tw_,th_,rect_.left,rect_.top,
            island.Width,island.Height,at.X,at.Y,cw,ch,glass_rect_.left,glass_rect_.top,glass_rect_.width,glass_rect_.height,glass_rect_.radius); detail(text);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    // The first glass frame: the card's acrylic goes; in the round preset also its corner (a Grid
    // with a corner clips the glass), its stroke's colour (its width stays: nothing inside moves),
    // its shadows, and its buttons become circles.
    void show_glass() {
        if(cleared_) return; cleared_=true;
        namespace C=UI::Xaml::Controls;
        const UI::Xaml::Media::SolidColorBrush clear{winrt::Windows::UI::Color{0,0,0,0}};
        keep(card_,C::Panel::BackgroundProperty(),[&]{ card_.Background(clear); });
        if(classic()) return;
        keep(card_,Grid::CornerRadiusProperty(),[&]{ card_.CornerRadius({0,0,0,0}); });
        keep(card_,Grid::BorderBrushProperty(),[&]{ card_.BorderBrush(clear); });
        try { UI::Xaml::DependencyObject at=card_;
            for(int level=0;level<6 && at;++level,at=UI::Xaml::Media::VisualTreeHelper::GetParent(at)) if(auto e=at.try_as<UI::Xaml::UIElement>()) if(auto shadow=e.Shadow()) { shadows_.push_back({e,shadow}); e.Shadow(nullptr); } }
        catch(...) {}
        unsigned rounded=0;
        try {
            std::vector<UI::Xaml::DependencyObject> stack{card_};
            while(!stack.empty() && rounded<8) { auto at=stack.back(); stack.pop_back();
                if(std::wstring_view(winrt::get_class_name(at)).ends_with(L"Slider")) continue; // its parts stay as they are
                if(button(at)) { auto b=at.as<Control>(); const double w=b.ActualWidth(),h=b.ActualHeight();
                    if(w>=24 && h>=24) { const double r=std::min(w,h)/2; keep(b,C::Control::CornerRadiusProperty(),[&]{ b.CornerRadius({r,r,r,r}); }); ++rounded; }
                    continue; }
                const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
                for(int i=count-1;i>=0;--i) stack.push_back(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i)); }
        } catch(...) { fault(L"buttons"); }
        wchar_t text[120]{}; swprintf_s(text,L"glass shown: %u buttons rounded, %u shadows taken",rounded,unsigned(shadows_.size())); detail(text);
    }
    enum class Tick { ok, gone, moved };
    Tick tick(lg_runtime::Settings const& config) {
        using lg_live::demand;
        if(!IsWindowVisible(top_) || !card_.IsLoaded()) return Tick::gone;
        { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(top_,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return Tick::gone; }
        RECT now{}; if(!GetWindowRect(top_,&now)) return Tick::gone;
        if(std::abs(now.left-rect_.left)>2 || std::abs(now.top-rect_.top)>2 || std::abs(now.right-rect_.right)>2 || std::abs(now.bottom-rect_.bottom)>2) {
            wchar_t text[160]{}; swprintf_s(text,L"window moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld",rect_.left,rect_.top,rect_.right-rect_.left,rect_.bottom-rect_.top,now.left,now.top,now.right-now.left,now.bottom-now.top); note(text); return Tick::moved; }
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        demand(source_->frozen() || policy_->active(),L"osd capture policy changed");
        if(plane_.ActualWidth()>0) {
            const auto at=plane_.TransformToVisual(content_).TransformPoint({0,0});
            if(!aligned_ || at.X!=plane_x_ || at.Y!=plane_y_) { plane_x_=at.X; plane_y_=at.Y; sprite_.Offset({-at.X,-at.Y,0}); aligned_=true; }
        }
        if(!aligned_) return Tick::ok;
        { const auto at=card_.TransformToVisual(content_).TransformPoint({0,0});
          if(std::abs(at.X-card_x_)>0.05F || std::abs(at.Y-card_y_)>0.05F) { card_x_=at.X; card_y_=at.Y; glass_rect_.left=at.X+gx_; glass_rect_.top=at.Y+gy_; glass_->set_surfaces({glass_rect_},{}); } }
        cache_->poll(); (void)source_->poll();
        if(source_->accepted<=2) return Tick::ok;
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); demand(policy_->restore(),L"osd still backdrop could not lift the capture exclusion");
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
        for(auto it=shadows_.rbegin();it!=shadows_.rend();++it) { try { if(!it->element.Shadow()) it->element.Shadow(it->shadow); } catch(...) { ok=false; } } shadows_.clear();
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

// The OSD thread's host: made when the locator hands the card over, kept for the thread's life
// (the DLL stays in Explorer; a new session uses it again).
struct Here {
    winrt::weak_ref<Grid> card; bool hidden{}; lg_menu::Kept opacity; // hidden: the card's Opacity property at 0, the value it had kept
    std::unique_ptr<Surface> surface; UI::Xaml::DispatcherTimer timer{nullptr}; unsigned interval{};
    lg_style::GlassStyle style{}; uint64_t generation{}; lg_runtime::Settings settings{};
    bool shown{},gave_up{},summarized{true},told{}; double shown_at{}; unsigned ordinal{},presents{},restarts{}; double glass_ms{-1}; wchar_t const* native_why{};
    void refresh() { std::lock_guard lock(lg_runtime::SwitcherHost::shared.mutex); auto const& s=lg_runtime::SwitcherHost::shared; style=s.style; generation=s.generation; settings=s.settings; }
};
inline thread_local Here* here{};
inline void hide() noexcept {
    // By the card's Opacity property: an island works out where it takes the pointer from what it
    // draws, and a card hidden by its composition visual stayed out of that once shown again (the
    // pointer went through the OSD to the window behind, 2026-11-23).
    if(!here || here->hidden) return; auto card=here->card.get(); if(!card) return;
    try { here->opacity=lg_menu::Kept::of(card,UI::Xaml::UIElement::OpacityProperty()); card.Opacity(0); here->hidden=true; } catch(...) {}
}
inline void reveal(bool fade) noexcept {
    if(!here || !here->hidden) return;
    here->opacity.give_back(); here->opacity={}; here->hidden=false;
    // The fade in, as a XAML animation of the same property (it stops at its end, where the value
    // given back shows).
    if(fade) try { if(auto card=here->card.get()) {
        namespace A=UI::Xaml::Media::Animation;
        A::DoubleAnimation a; a.From(0.0); a.To(card.Opacity()); a.Duration(UI::Xaml::DurationHelper::FromTimeSpan(std::chrono::milliseconds(110))); a.FillBehavior(A::FillBehavior::Stop);
        A::Storyboard s; A::Storyboard::SetTarget(a,card); A::Storyboard::SetTargetProperty(a,L"Opacity"); s.Children().Append(a); s.Begin(); } } catch(...) {}
}
inline void summarize() noexcept {
    if(!here || here->summarized) return; here->summarized=true;
    if(summaries>=3000) return; ++summaries;
    try { wchar_t row[200]{};
        if(here->glass_ms>=0) swprintf_s(row,L"osd opening %u: glass %.1f ms after it was shown, presents %u, rebuilds %u\n",here->ordinal,here->glass_ms,here->presents,here->restarts);
        else swprintf_s(row,L"osd opening %u: native (%s), presents %u\n",here->ordinal,here->native_why ? here->native_why : L"no glass",here->presents);
        lg_flyout::log(row); } catch(...) {}
}
inline void finish(wchar_t const* why) noexcept {
    if(!here) return;
    if(here->surface) { const unsigned p=here->surface->presents; here->presents+=p; (void)here->surface->close(); here->surface.reset(); wchar_t row[120]{}; swprintf_s(row,L"surface closed (%s) presents=%u",why,p); detail(row); }
}
// This thread's island windows that are shown and not cloaked: any of them is a showing (the card
// is never hidden while one is up); the one the size of the card's island is the OSD's.
inline bool up(HWND w) { if(!IsWindowVisible(w)) return false; DWORD cloaked{}; return !(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked); }
inline HWND window(Grid const& card,bool& any) {
    any=false; HWND found{}; const auto size=card.XamlRoot().Size();
    for(HWND w=FindWindowExW(nullptr,nullptr,window_class,nullptr);w;w=FindWindowExW(nullptr,w,window_class,nullptr)) {
        DWORD pid{}; if(GetWindowThreadProcessId(w,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !up(w)) continue;
        any=true; RECT r{}; if(!GetWindowRect(w,&r)) continue; const float s=float(GetDpiForWindow(w))/96;
        if(std::abs(size.Width*s-float(r.right-r.left))<=1.5F && std::abs(size.Height*s-float(r.bottom-r.top))<=1.5F) found=w;
    }
    return found;
}
inline void set_interval(unsigned ms) {
    if(!here || !here->timer || here->interval==ms) return;
    try { here->timer.Stop(); here->timer.Interval(std::chrono::milliseconds(ms)); here->timer.Start(); here->interval=ms; } catch(...) {}
}
inline unsigned idle_ms() {
#ifdef LG_RUNTIME_INPUT_HOOK
    return lg_input::hook ? 250U : 50U;
#else
    return 50U;
#endif
}
inline unsigned shown_logs{};
inline void tick() {
    if(!here) return;
    auto card=here->card.get();
    if(!card) { finish(L"card gone"); here->hidden=false; here->opacity={}; thread=0; set_interval(1000); return; }
    here->refresh(); lg_flyout::style_override=&here->style; lg_flyout::generation_override=&here->generation;
    if(!allowed || faults>=5) { finish(L"session"); reveal(false); if(here->shown && !here->summarized && here->glass_ms<0) here->native_why=L"glass off"; set_interval(idle_ms()); return; }
    HWND top{}; bool shown=false;
    try { top=window(card,shown); } catch(...) { shown=true; top=nullptr; } // unsure: as shown, never hidden
    if(!shown) {
        if(here->shown) { finish(L"hidden"); here->shown=false; summarize(); }
        hide(); set_interval(idle_ms()); return; // kept hidden until the next showing
    }
    if(!here->shown) {
        here->shown=true; here->shown_at=lg_flyout::qms(); here->ordinal=++openings; quiet=here->ordinal>12;
        here->gave_up=false; here->summarized=false; here->told=false; here->presents=0; here->restarts=0; here->glass_ms=-1; here->native_why=nullptr;
        // Shown while the card was not hidden (its first showing after the hand-over, or the card
        // was given back): native this time, glass from the next showing.
        if(!here->hidden) { here->gave_up=true; here->native_why=L"shown before it was hidden"; }
        set_interval(lg_runtime::dispatch_interval_ms);
    }
    if(here->surface) {
        try { if(lg_surfaces::fault_test(lg_surfaces::osd)) throw winrt::hresult_error(E_FAIL,L"fault test");
            const auto result=here->surface->tick(here->settings);
            if(result==Surface::Tick::gone) { finish(L"gone"); here->gave_up=true; if(here->glass_ms<0) here->native_why=L"gone before its glass"; reveal(false); return; }
            if(result==Surface::Tick::moved) { here->presents+=here->surface->presents; (void)here->surface->close(); here->surface.reset(); hide();
                if(++here->restarts>5) { note(L"moved too often: native"); if(here->glass_ms<0) here->native_why=L"moved too often"; here->gave_up=true; reveal(false); }
                return; }
            if(here->surface->presents>0 && here->hidden) { reveal(true); if(here->glass_ms<0) here->glass_ms=lg_flyout::qms()-here->shown_at;
                wchar_t row[120]{}; swprintf_s(row,L"glass shown %.1f ms after the window was shown",lg_flyout::qms()-here->shown_at); detail(row); } }
        catch(...) { fault(L"surface tick"); finish(L"fault"); if(here->glass_ms<0) here->native_why=L"fault"; here->gave_up=true; reveal(false); }
        return;
    }
    if(here->gave_up) { reveal(false); return; }
    if(lg_flyout::qms()-here->shown_at>=300) { note(L"no glass in 300 ms: native"); here->native_why=L"no glass in 300 ms"; here->gave_up=true; reveal(false); return; }
    if(!here->settings.enabled || !here->settings.capture_consent || !here->settings.valid()) { here->native_why=L"glass off"; here->gave_up=true; reveal(false); return; }
    if(!top || !card.IsLoaded()) return; // shown, not at its island's size yet (or not the OSD): waits, or native at 300 ms
    try {
        if(!here->told && shown_logs<12) { here->told=true; ++shown_logs; RECT r{}; GetWindowRect(top,&r); const auto size=card.XamlRoot().Size();
            wchar_t row[200]{}; swprintf_s(row,L"shown: window %ldx%ld at %ld,%ld, island %.1fx%.1f",r.right-r.left,r.bottom-r.top,r.left,r.top,size.Width,size.Height); detail(row); }
        std::unique_lock hold(lg_runtime::SwitcherHost::shared.policies_mutex); auto* policies=lg_runtime::SwitcherHost::shared.policies;
        if(!policies) { here->native_why=L"no session"; here->gave_up=true; reveal(false); return; }
        const auto began=lg_flyout::qms();
        here->surface=std::make_unique<Surface>(card,top,*policies);
        hold.unlock();
        wchar_t row[160]{}; swprintf_s(row,L"surface started in %.1f ms, %.1f ms after the window was shown",lg_flyout::qms()-began,lg_flyout::qms()-here->shown_at); detail(row);
    } catch(...) {
        bool settling{}; try { throw; } catch(winrt::hresult_error const& e) { const std::wstring_view m(e.message()); settling=m==L"osd window off its monitor" || m==L"osd content not shown yet"; } catch(...) {}
        if(settling) return;
        fault(L"surface start"); here->native_why=L"surface start fault"; here->gave_up=true; reveal(false);
    }
}
// From the in-context window-event hook, on the OSD's thread as its window is shown.
inline void kick() {
    try { if(auto core=UI::Core::CoreWindow::GetForCurrentThread()) core.Dispatcher().RunAsync(UI::Core::CoreDispatcherPriority::High,[]{ try { tick(); } catch(...) {} }); } catch(...) {}
}
// On the OSD's thread, from its dispatcher (queued by learn): the host and its timer.
inline void adopt(Grid const& card) {
    if(!here) here=new Here{};
    if(here->card.get()==card) return;
    here->card=winrt::make_weak(card); here->hidden=false; here->opacity={}; here->shown=false; here->summarized=true;
    thread=GetCurrentThreadId();
#ifdef LG_RUNTIME_INPUT_HOOK
    lg_input::osd_thread=GetCurrentThreadId(); lg_input::osd_shown=&kick;
#endif
    if(!here->timer) { here->timer=UI::Xaml::DispatcherTimer(); here->timer.Tick([](auto const&,auto const&) { try { tick(); } catch(...) {} }); }
    here->interval=0; set_interval(idle_ms());
    note(L"card handed over: glass from its next showing");
}
// In the locator's callback, on the OSD's thread: nothing but a queued adopt.
inline void learn(Grid const& card) {
    try { auto weak=winrt::make_weak(card); card.Dispatcher().RunAsync(UI::Core::CoreDispatcherPriority::Normal,[weak]{ try { if(auto c=weak.get()) adopt(c); } catch(...) { fault(L"adopt"); } }); } catch(...) {}
}

// On the taskbar's thread, at every runtime tick: allowed, and the locator request for the first
// showing in an Explorer process.
class Bridge final {
    ULONGLONG shown_since_{},switch_seen_{},retry_{}; unsigned asks_{};
    static bool candidate(HWND w) {
        DWORD pid{}; const DWORD tid=GetWindowThreadProcessId(w,&pid);
        if(!tid || tid==GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(w)) return false;
        DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return false;
        RECT r{}; MONITORINFO info{}; info.cbSize=sizeof(info);
        if(!GetWindowRect(w,&r) || !GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONULL),&info)) return false;
        const LONG wd=r.right-r.left,ht=r.bottom-r.top;
        // Small, and in the monitor's lower half (the OSD stands above the taskbar).
        return wd>0 && wd<600 && ht>0 && ht<200 && r.top>(info.rcMonitor.top+info.rcMonitor.bottom)/2;
    }
public:
    void tick(bool running,bool diagnostics_released,lg_runtime::Settings const& settings) {
        allowed=running && settings.enabled && settings.capture_consent && settings.valid();
        if(!running) { shown_since_=0; return; }
        const auto now=GetTickCount64();
        if(lg_flyout::desktop_switch_cover()) switch_seen_=now;
        if(thread.load()) { shown_since_=0; return; } // handed over; the host works on its own thread
        bool shown=false; for(HWND w=FindWindowExW(nullptr,nullptr,window_class,nullptr);w && !shown;w=FindWindowExW(nullptr,w,window_class,nullptr)) shown=candidate(w);
        if(!shown) { shown_since_=0; return; }
        if(!shown_since_) shown_since_=now;
        if(asks_>=2 || now-shown_since_<400 || (switch_seen_ && now-switch_seen_<3000) || !diagnostics_released || lg_flyout::registry.busy || now<retry_) return;
        if(lg_flyout::start_locator(L"the volume OSD",lg_flyout::Want::osd)) { ++asks_; retry_=now+30000; }
    }
    void stop() { allowed=false; }
};
}
