// M5 S2 (docs/m5-s2-winx-osd-2026-11-23.md): glass behind the Win+X menu, and so behind any XAML
// menu the taskbar's thread shows in a windowed popup (its submenus too).
// The Win+X menu is a MenuFlyout of the taskbar's own thread, shown in a windowed popup
// (Xaml_WindowedPopupClass, 283x941 px at 125 %) that is an open popup of the taskbar's XamlRoot:
//   MenuFlyoutPresenter (AcrylicBrush, corners 8) > Border (the card) > ScrollViewer
//     #MenuFlyoutPresenterScrollViewer > Border #Root > Grid (the plane goes here, under the items)
//     > ScrollContentPresenter > ItemsPresenter > StackPanel > MenuFlyoutItem 204x40 > Grid #LayoutRoot
// The card fills the window less 10.4 DIP on every side (the popup's shadow room).
// An implicit style for MenuFlyoutPresenter in the taskbar thread's application resources (never
// over one it has; one under it becomes its base) sets an attached property of ours on each new
// presenter, and its change callback hides the presenter's visual there, before anything of it is
// drawn (as Alt+Tab's panel is caught, M2). When the presenter is loaded and its window shown, a
// surface is made on this thread (its own device, the window excluded from capture), the card's
// acrylic is cleared and the presenter shows again with the first glass frame. Without glass
// 400 ms after it was loaded, the native menu shows. A presenter the style did not reach (one with
// a style of its own) is found among the taskbar root's open popups and gets glass natively first.
#pragma once
#include "flyout_surface.hpp"
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace lg_menu {
namespace UI=winrt::Windows::UI;
using Border=UI::Xaml::Controls::Border; using Grid=UI::Xaml::Controls::Grid; using Control=UI::Xaml::Controls::Control;
inline constexpr wchar_t popup_class[]=L"Xaml_WindowedPopupClass";
inline std::atomic<unsigned> logs{},faults{},summaries{};
inline thread_local bool quiet{};
// What this thread's lines are about: the Win+X menu's, or Snap layouts' on its own thread (M5 S3).
inline thread_local wchar_t const* label=L"menu";
inline void note(std::wstring const& what) noexcept {
    if(logs>=600) return; ++logs;
    try { wchar_t row[360]{}; swprintf_s(row,L"%.24s %.300s t=%.1f\n",label,what.c_str(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
}
inline void detail(std::wstring const& what) noexcept { if(!quiet) note(what); }
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"fault %s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"fault %s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"fault %s: not an hresult",where); }
    note(row);
}
// A property's own value, kept to give back: its local value, or none (the style's shows again).
struct Kept {
    UI::Xaml::DependencyObject owner{nullptr}; UI::Xaml::DependencyProperty property{nullptr}; winrt::Windows::Foundation::IInspectable value{nullptr}; bool local{};
    static Kept of(UI::Xaml::DependencyObject const& owner,UI::Xaml::DependencyProperty const& property) {
        Kept k{owner,property}; auto v=owner.ReadLocalValue(property);
        k.local=v!=UI::Xaml::DependencyProperty::UnsetValue(); if(k.local) k.value=v; return k;
    }
    void give_back() const noexcept { try { if(local) owner.SetValue(property,value); else owner.ClearValue(property); } catch(...) {} }
};
inline bool seen_brush(UI::Xaml::Media::Brush const& b) {
    if(!b || b.Opacity()<=0) return false;
    if(auto sc=b.try_as<UI::Xaml::Media::SolidColorBrush>()) return sc.Color().A>0;
    return true;
}
// A menu item's highlight: the Grid #LayoutRoot of a MenuFlyoutItem, MenuFlyoutSubItem or
// ToggleMenuFlyoutItem (the parent is the item).
inline bool row(UI::Xaml::DependencyObject const& at) {
    auto fe=at.try_as<UI::Xaml::FrameworkElement>(); if(!fe || fe.Name()!=L"LayoutRoot") return false;
    auto up=UI::Xaml::Media::VisualTreeHelper::GetParent(at); if(!up) return false;
    const std::wstring_view type=winrt::get_class_name(up);
    return type.ends_with(L"MenuFlyoutItem") || type.ends_with(L"MenuFlyoutSubItem");
}

// The glass behind one menu, in its windowed popup, on the taskbar's thread.
class Surface final {
    // win_: the popup window; rect_: its part on its monitor, which is captured and drawn (the Win+X
    // menu's window starts left of the screen, its shadow room over the edge); cut_x_, cut_y_: DIPs
    // of the window left and above that part.
    HWND top_{}; RECT win_{},rect_{}; float scale_{1},cut_x_{},cut_y_{}; UINT tw_{},th_{};
    // frame_: the presenter's template Border; card_: what draws the acrylic, the frame itself for
    // a menu, a Border of the content for Snap layouts (#SnapPickerBorder, M5 S3).
    Control presenter_{nullptr}; Border frame_{nullptr},card_{nullptr}; Grid host_{nullptr};
    std::vector<Kept> kept_; // given back on close, the last first
    struct Shadowed { UI::Xaml::UIElement element{nullptr}; UI::Xaml::Media::Shadow shadow{nullptr}; }; std::vector<Shadowed> shadows_;
    bool cleared_{},aligned_{},closed_{}; float plane_x_{},plane_y_{};
    float ox_{},oy_{}; // the card's origin in the window, DIPs
    // measured_: the card's place in the window from the presenter's place in the taskbar's island
    // (its window's origin is the island's) and the popup window's (mx_, my_, window DIPs); the
    // shadow room differs by side. Centering the card clipped its top (2026-11-23).
    bool measured_{}; float mx_{},my_{};
    lg_live::w::D3D11Device& device_; lg_runtime::CaptureItemCache& cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    Border plane_{nullptr}; UI::Composition::SpriteVisual sprite_{nullptr}; UI::Composition::CompositionSurfaceBrush brush_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_; uint64_t applied_style_{}; ULONGLONG started_{}; float light_x_{},light_y_{};
    lg_live::GlassRect glass_rect_{}; // window DIPs
    float gx_{},gy_{}; // the glass's origin from the card's
    // During the opening animation, the native bounds clipped Win+X and its submenus (2026-11-24).
    // A menu's popup opens by sliding its content up into place under a clip
    // of the card's final rectangle (frames every 4-8 ms: the card's left and right edges straight
    // and its bottom flat while the items rise, the clip lifted 290-300 ms after the presenter was
    // loaded). It is not a transition the popup lists (none at loading). The round glass, grown
    // into the shadow room, was cut to the card until then. While the menu unrolls the glass keeps
    // the card's rectangle (with the radius that fits it), then grows to its shape.
    bool unrolling_{},dirty_{}; double opened_at_{}; float full_gx_{},full_gy_{},inner_r_{},full_r_{}; int64_t dirty_at_{};
    static constexpr double unroll_ms=310,grow_ms=140; // the clip's time and the growth after it
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; if(classic()) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    // The card's place in the window: the window is the card and the popup's shadow room, the same
    // on every side.
    void place(float cw,float ch) {
        if(measured_) { ox_=mx_-cut_x_; oy_=my_-cut_y_; return; }
        ox_=std::max(0.0F,(float(win_.right-win_.left)/scale_-cw)/2)-cut_x_; oy_=std::max(0.0F,(float(win_.bottom-win_.top)/scale_-ch)/2)-cut_y_; }
    void measure(HWND island,float cw,float ch) {
        RECT ir{}; if(!island || !GetWindowRect(island,&ir)) { detail(L"placed centred: no island window"); return; }
        const auto p=card_.TransformToVisual(nullptr).TransformPoint({0,0});
        const float x=(float(ir.left)+p.X*scale_-float(win_.left))/scale_,y=(float(ir.top)+p.Y*scale_-float(win_.top))/scale_;
        const float ww=float(win_.right-win_.left)/scale_,wh=float(win_.bottom-win_.top)/scale_;
        float hx=0,hy=0; try { for(auto const& popup:UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(presenter_.XamlRoot())) if(popup.Child()==presenter_) { hx=float(popup.HorizontalOffset()); hy=float(popup.VerticalOffset()); } } catch(...) {}
        measured_=x>=-1 && y>=-1 && x+cw<=ww+1 && y+ch<=wh+1; if(measured_) { mx_=std::max(0.0F,x); my_=std::max(0.0F,y); }
        wchar_t text[280]{}; swprintf_s(text,L"card in the window: measured %.1f,%.1f (%s), centred %.1f,%.1f; card in the island %.1f,%.1f, popup offset %.1f,%.1f, island at %ld,%ld",
            x,y,measured_ ? L"used" : L"not plausible",(ww-cw)/2,(wh-ch)/2,p.X,p.Y,hx,hy,ir.left,ir.top); detail(text);
    }
    // What the card shows, for the shape: each visible leaf (a text by its letters' width) and each
    // item's highlight (a capsule in the round preset), in card DIPs with its corner.
    struct Box { float x0,y0,x1,y1,rho; };
    void content(UI::Xaml::DependencyObject const& at,int depth,std::vector<Box>& out,float cw,float ch) const {
        if(!at || depth<0 || out.size()>=200) return;
        auto fe=at.try_as<UI::Xaml::FrameworkElement>();
        const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
        if(fe) {
            if(fe.Visibility()!=UI::Xaml::Visibility::Visible || (fe!=card_ && fe.Opacity()<=0.01) || fe==plane_) return; // the card itself may be hidden (Opacity 0) until its glass
            const float w=float(fe.ActualWidth()),h=float(fe.ActualHeight());
            float rho=0; bool panel=false,paints=false;
            if(auto b=at.try_as<Border>()) { panel=true; rho=float(b.CornerRadius().TopLeft); paints=seen_brush(b.Background()) || seen_brush(b.BorderBrush()); }
            else if(auto g=at.try_as<UI::Xaml::Controls::Panel>()) { panel=true; paints=seen_brush(g.Background()); if(auto gr=at.try_as<Grid>()) rho=float(gr.CornerRadius().TopLeft); }
            else if(auto c=at.try_as<UI::Xaml::Controls::ContentPresenter>()) { panel=true; rho=float(c.CornerRadius().TopLeft); paints=seen_brush(c.Background()); }
            const bool highlight=row(at) && w>=24 && h>=24;
            if(highlight && !classic()) rho=std::min(w,h)/2;
            const bool round=rho>0,covering=w>=cw*0.9F && h>=ch*0.6F;
            const bool drawn=highlight || (count==0 ? (!panel || paints || round) : round);
            if(w>0 && h>0 && fe!=card_ && !covering && drawn) {
                const auto o=fe.TransformToVisual(card_).TransformPoint({0,0}); float x0=o.X,x1=o.X+w;
                if(auto text=at.try_as<UI::Xaml::Controls::TextBlock>()) {
                    const auto m=text.Margin(); const float used=std::min(w,float(text.DesiredSize().Width-m.Left-m.Right));
                    if(used>0 && used<w) { const auto a=text.TextAlignment(); if(a==UI::Xaml::TextAlignment::Right || a==UI::Xaml::TextAlignment::End) x0=x1-used; else if(a==UI::Xaml::TextAlignment::Center) { x0+=(w-used)/2; x1=x0+used; } else x1=x0+used; }
                }
                out.push_back({x0,o.Y,x1,o.Y+h,round ? std::min(rho,std::min(w,h)/2) : 0.0F});
            }
            if(highlight) return; // what a highlight holds lies inside it
        }
        for(int i=0;i<count;++i) content(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i),depth-1,out,cw,ch);
    }
    static bool fits(float ix,float iy,float rho,float R,float clearance) {
        if(ix>=R || iy>=R) return true;
        rho=std::clamp(rho,0.0F,std::max(0.0F,R-clearance));
        const float cx=ix+rho,cy=iy+rho; if(cx>=R || cy>=R) return true;
        return std::hypot(R-cx,R-cy)<=R-clearance-rho;
    }
    // Round: the card grown into the popup's shadow room (less 1 DIP), the same on both sides of
    // each axis (the Win+X menu's room is 10.4 DIP at the sides, 2.4 above and 18.4 below), with
    // the largest radius within the style's at which every highlight and text at the corners stays
    // inside the arc, 6 DIP clear (as the keyboard-layout switcher, M4 S6). Classic: the card with
    // its corner.
    // grow=false: the card's own rectangle (while the menu unrolls, below).
    lg_live::GlassRect shape(float cx,float cy,float cw,float ch,bool grow=true) {
        const float native=std::max(1.0F,float(card_.CornerRadius().TopLeft));
        if(classic()) return {cx,cy,cw,ch,std::min(native,std::min(cw,ch)/2)};
        const float mx=std::max(0.0F,std::min(cx,float(tw_)/scale_-(cx+cw))),my=std::max(0.0F,std::min(cy,float(th_)/scale_-(cy+ch)));
        const float gx=grow ? std::clamp(mx-1.0F,0.0F,14.0F) : 0.0F,gy=grow ? std::clamp(my-1.0F,0.0F,14.0F) : 0.0F,W=cw+2*gx,H=ch+2*gy;
        std::vector<Box> boxes; content(card_,40,boxes,cw,ch);
        constexpr float clearance=6.0F;
        float R=native;
        for(float r=std::min(lg_flyout::style().radius,std::min(W,H)/2);r>native;r-=0.5F) {
            bool all=true;
            for(auto const& b:boxes) {
                const float l=b.x0+gx,t=b.y0+gy,rr=W-(b.x1+gx),bb=H-(b.y1+gy);
                if(!fits(l,t,b.rho,r,clearance) || !fits(rr,t,b.rho,r,clearance) || !fits(rr,bb,b.rho,r,clearance) || !fits(l,bb,b.rho,r,clearance)) { all=false; break; }
            }
            if(all) { R=r; break; }
        }
        wchar_t text[160]{}; swprintf_s(text,L"shape from %u elements: grown %.1f at the sides and %.1f above and below, radius %.1f",unsigned(boxes.size()),gx,gy,R); detail(text);
        return {cx-gx,cy-gy,W,H,R};
    }
    // The ScrollViewer template's Grid: card > ScrollViewer > Border #Root > Grid.
    static Grid plane_host(Border const& card) {
        namespace M=UI::Xaml::Media;
        auto viewer=card.Child().try_as<UI::Xaml::Controls::ScrollViewer>(); if(!viewer || M::VisualTreeHelper::GetChildrenCount(viewer)<1) return nullptr;
        auto root=M::VisualTreeHelper::GetChild(viewer,0).try_as<Border>(); if(!root) return nullptr;
        return root.Child().try_as<Grid>();
    }
    template<class Set> void keep(UI::Xaml::DependencyObject const& owner,UI::Xaml::DependencyProperty const& property,Set&& set) { kept_.push_back(Kept::of(owner,property)); set(); }
public:
    // Whether the menu unrolls: Windows' animation effects on (the slide and its clip are the
    // windowed menu's own; its popup lists no transition, written down for the first few).
    static inline std::atomic<unsigned> transition_logs{};
    static bool unrolls(Control const& presenter_) {
        bool found=true; std::wstring what;
        // With Windows' animation effects off the transition does not run.
        try { if(!winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled()) { if(transition_logs<6) { ++transition_logs; note(L"popup transitions: animation effects off"); } return false; } } catch(...) {}
        try {
            auto popup=presenter_.Parent().try_as<UI::Xaml::Controls::Primitives::Popup>();
            if(!popup) what=L"no popup as the presenter's parent";
            else if(auto list=popup.ChildTransitions(); !list || list.Size()==0) what=L"the popup has no child transitions";
            else for(auto const& t:list) {
                what+=std::wstring(what.empty() ? L"" : L", ")+std::wstring(winrt::get_class_name(t));
            }
        } catch(...) { what+=L" (read failed)"; }
        if(transition_logs<6) { ++transition_logs; note(L"popup transitions at loading: "+what); }
        return found;
    }
    unsigned presents{};
    HWND top() const { return top_; }
    // opened_at: when the presenter was loaded (qms), for a menu whose popup unrolls (unrolls(),
    // read at its loading); -1 for none.
    Surface(Control presenter,HWND top,HWND island,lg_live::w::D3D11Device& device,lg_runtime::CaptureItemCache& cache,lg_runtime::Policies& policies,Border card=nullptr,double opened_at=-1):top_(top),presenter_(std::move(presenter)),device_(device),cache_(cache) {
        using namespace winrt; using UI::Xaml::Hosting::ElementCompositionPreview; using lg_live::demand;
        try {
        demand(presenter_ && presenter_.IsLoaded(),L"menu presenter");
        demand(UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(presenter_)>0,L"menu template");
        frame_=UI::Xaml::Media::VisualTreeHelper::GetChild(presenter_,0).try_as<Border>(); demand(bool(frame_),L"menu card identity");
        card_=card ? card : frame_;
        demand(card_.Background() && std::wstring_view(get_class_name(card_.Background())).ends_with(L"AcrylicBrush"),L"menu card material");
        host_=plane_host(frame_); demand(bool(host_),L"menu plane host");
        demand(IsWindowVisible(top_) && GetWindowRect(top_,&win_),L"menu window");
        const UINT dpi=GetDpiForWindow(top_); demand(dpi>0,L"menu dpi"); scale_=float(dpi)/96;
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(top_,MONITOR_DEFAULTTONEAREST),&info),L"menu monitor");
        demand(IntersectRect(&rect_,&win_,&info.rcMonitor)!=0,L"menu window off its monitor");
        cut_x_=float(rect_.left-win_.left)/scale_; cut_y_=float(rect_.top-win_.top)/scale_;
        tw_=UINT(rect_.right-rect_.left); th_=UINT(rect_.bottom-rect_.top); demand(tw_>=16 && th_>=16 && tw_<=4096 && th_<=4096,L"menu extent");
        const float cw=float(card_.ActualWidth()),ch=float(card_.ActualHeight()); demand(cw>=16 && ch>=16,L"menu card bounds");
        demand(float(win_.right-win_.left)>=cw*scale_-2 && float(win_.bottom-win_.top)>=ch*scale_-2,L"menu window smaller than its card");
        // The Win+X menu's window is shown below the screen first and moved up 7 ms later: no
        // surface until the card is on the monitor.
        demand(float(tw_)>=cw*scale_-2 && float(th_)>=ch*scale_-2,L"menu card off its monitor");
        measure(island,cw,ch); place(cw,ch);
        glass_rect_=shape(ox_,oy_,cw,ch); gx_=glass_rect_.left-ox_; gy_=glass_rect_.top-oy_;
        // Unrolling: the popup's transition, and still within it; the optical geometry stays the
        // full shape's (the same centre), the drawn shape starts at the card.
        const lg_live::GlassRect full=glass_rect_;
        if(opened_at>=0 && !classic() && (gx_<0 || gy_<0) && lg_flyout::qms()-opened_at<unroll_ms) {
            const auto inner=shape(ox_,oy_,cw,ch,false);
            unrolling_=true; opened_at_=opened_at; full_gx_=gx_; full_gy_=gy_; full_r_=full.radius; inner_r_=inner.radius;
            gx_=0; gy_=0; glass_rect_=inner;
            wchar_t text[160]{}; swprintf_s(text,L"unrolling: the card's rectangle (radius %.1f) until %.0f ms after loading, then grown to radius %.1f",inner_r_,unroll_ms,full_r_); detail(text);
        }
        policy_=policies.acquire(top_);
        source_=std::make_unique<lg_live::MonitorSource>(device_,rect_,false,&cache_,0,top_);
        lg_live::OpticalGeometry optical{full.left*scale_,full.top*scale_,full.width*scale_,full.height*scale_,scale_,
            float(rect_.left-info.rcMonitor.left)/scale_,float(rect_.top-info.rcMonitor.top)/scale_,float(info.rcMonitor.right-info.rcMonitor.left)/scale_,float(info.rcMonitor.bottom-info.rcMonitor.top)/scale_};
        light_x_=optical.light_origin_x+full.left+full.width/2; light_y_=optical.light_origin_y+full.top+full.height/2;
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
        // The texture covers the window; the plane sits in the ScrollViewer's grid, and its sprite
        // is moved back to the window's origin (from the plane's place in the card, in tick).
        sprite_=compositor.CreateSpriteVisual(); sprite_.Size({float(tw_),float(th_)}); sprite_.Scale({1/scale_,1/scale_,1});
        { const auto at=host_.TransformToVisual(card_).TransformPoint({0,0}); sprite_.Offset({-(ox_+at.X),-(oy_+at.Y),0}); }
        sprite_.Brush(brush_);
        plane_=Border(); plane_.Name(L"LiquidGlassMenuOutput"); plane_.IsHitTestVisible(false);
        Grid::SetRowSpan(plane_,64); Grid::SetColumnSpan(plane_,64);
        ElementCompositionPreview::SetElementChildVisual(plane_,sprite_); host_.Children().InsertAt(0,plane_);
        policy_->exclude();
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
        wchar_t text[300]{}; swprintf_s(text,L"surface made: window %ldx%ld px at %ld,%ld, drawn %ux%u px at %ld,%ld, card %.1f,%.1f %.1fx%.1f, glass %.1f,%.1f %.1fx%.1f radius %.1f",win_.right-win_.left,win_.bottom-win_.top,win_.left,win_.top,tw_,th_,rect_.left,rect_.top,
            ox_,oy_,cw,ch,glass_rect_.left,glass_rect_.top,glass_rect_.width,glass_rect_.height,glass_rect_.radius); detail(text);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    // The first glass frame: the card's acrylic goes (the presenter's background, which its card
    // shows), and in the round preset its corner, its stroke's colour (its width stays, so nothing
    // inside moves: M4 S8), its shadow, and the items' highlights become capsules.
    void show_glass() {
        if(cleared_) return; cleared_=true;
        namespace C=UI::Xaml::Controls;
        const UI::Xaml::Media::SolidColorBrush clear{winrt::Windows::UI::Color{0,0,0,0}};
        keep(presenter_,C::Control::BackgroundProperty(),[&]{ presenter_.Background(clear); });
        if(frame_.Background()!=clear) keep(frame_,Border::BackgroundProperty(),[&]{ frame_.Background(clear); });
        if(card_!=frame_) keep(card_,Border::BackgroundProperty(),[&]{ card_.Background(clear); });
        if(classic()) return;
        keep(presenter_,C::Control::CornerRadiusProperty(),[&]{ presenter_.CornerRadius({0,0,0,0}); });
        auto square=[&](Border const& b) {
            if(b.CornerRadius().TopLeft!=0) keep(b,Border::CornerRadiusProperty(),[&]{ b.CornerRadius({0,0,0,0}); });
            if(b.BorderBrush()!=clear) keep(b,Border::BorderBrushProperty(),[&]{ b.BorderBrush(clear); }); };
        square(frame_); if(card_!=frame_) square(card_);
        keep(presenter_,C::Control::BorderBrushProperty(),[&]{ presenter_.BorderBrush(clear); });
        // The shadows from the card up to the presenter and its popup's root (a content card is
        // 7 levels under the presenter).
        try { UI::Xaml::DependencyObject at=card_; const int levels=card_==frame_ ? 6 : 12;
            for(int level=0;level<levels && at;++level,at=UI::Xaml::Media::VisualTreeHelper::GetParent(at)) if(auto e=at.try_as<UI::Xaml::UIElement>()) if(auto shadow=e.Shadow()) { shadows_.push_back({e,shadow}); e.Shadow(nullptr); }
        } catch(...) {}
        // The items' highlights as capsules: the item's corner (its #LayoutRoot takes it), or the
        // #LayoutRoot's own when it does not follow.
        unsigned rounded=0,direct=0;
        try {
            std::vector<UI::Xaml::FrameworkElement> rows; std::vector<UI::Xaml::DependencyObject> stack{card_};
            while(!stack.empty() && rows.size()<64) { auto at=stack.back(); stack.pop_back();
                if(row(at)) { rows.push_back(at.as<UI::Xaml::FrameworkElement>()); continue; }
                const int count=UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(at);
                for(int i=count-1;i>=0;--i) stack.push_back(UI::Xaml::Media::VisualTreeHelper::GetChild(at,i)); }
            for(auto const& r:rows) {
                const double w=r.ActualWidth(),h=r.ActualHeight(); if(w<24 || h<24) continue;
                const double rho=std::min(w,h)/2; auto grid=r.try_as<Grid>(); if(!grid) continue;
                auto item=UI::Xaml::Media::VisualTreeHelper::GetParent(r).try_as<Control>(); if(!item) continue;
                keep(item,C::Control::CornerRadiusProperty(),[&]{ item.CornerRadius({rho,rho,rho,rho}); }); ++rounded;
                if(std::abs(grid.CornerRadius().TopLeft-rho)>0.01) { keep(grid,Grid::CornerRadiusProperty(),[&]{ grid.CornerRadius({rho,rho,rho,rho}); }); ++direct; }
            }
        } catch(...) { fault(L"rows"); }
        wchar_t text[160]{}; swprintf_s(text,L"glass shown: %u highlights rounded (%u directly), %u shadows taken",rounded,direct,unsigned(shadows_.size())); detail(text);
    }
    enum class Tick { ok, gone, moved };
    Tick tick(lg_runtime::Settings const& config) {
        using lg_live::demand;
        if(!IsWindowVisible(top_) || !presenter_.IsLoaded()) return Tick::gone;
        { DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(top_,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return Tick::gone; }
        RECT now{}; if(!GetWindowRect(top_,&now)) return Tick::gone;
        if(std::abs(now.left-win_.left)>2 || std::abs(now.top-win_.top)>2 || std::abs(now.right-win_.right)>2 || std::abs(now.bottom-win_.bottom)>2) {
            wchar_t text[160]{}; swprintf_s(text,L"window moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld",win_.left,win_.top,win_.right-win_.left,win_.bottom-win_.top,now.left,now.top,now.right-now.left,now.bottom-now.top); note(text); return Tick::moved; }
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        demand(source_->frozen() || policy_->active(),L"menu capture policy changed");
        // The card's size can settle after the surface is made: a new place moves the glass.
        { const float cw=float(card_.ActualWidth()),ch=float(card_.ActualHeight()); const float ox=ox_,oy=oy_; place(cw,ch);
          if(std::abs(ox-ox_)>0.05F || std::abs(oy-oy_)>0.05F || std::abs(cw+2*(-gx_)-glass_rect_.width)>0.5F || std::abs(ch+2*(-gy_)-glass_rect_.height)>0.5F) {
              glass_rect_.left=ox_+gx_; glass_rect_.top=oy_+gy_; glass_rect_.width=cw-2*gx_; glass_rect_.height=ch-2*gy_; glass_->set_surfaces({glass_rect_},{}); aligned_=false; } }
        // Unrolled: the glass grows from the card's rectangle to its shape (ease out), drawn at once.
        if(unrolling_) {
            const double t=lg_flyout::qms()-opened_at_;
            double k=t<unroll_ms ? 0.0 : std::min(1.0,(t-unroll_ms)/grow_ms); k=1-(1-k)*(1-k)*(1-k);
            if(k>0) {
                const float cw=float(card_.ActualWidth()),ch=float(card_.ActualHeight());
                gx_=float(full_gx_*k); gy_=float(full_gy_*k);
                glass_rect_={ox_+gx_,oy_+gy_,cw-2*gx_,ch-2*gy_,float(inner_r_+(full_r_-inner_r_)*k)}; glass_->set_surfaces({glass_rect_},{}); dirty_=true;
                if(k>=1) { unrolling_=false; detail(L"unrolled: grown to the glass's shape"); }
            }
        }
        if(plane_.ActualWidth()>0) {
            const auto at=plane_.TransformToVisual(card_).TransformPoint({0,0});
            if(!aligned_ || at.X!=plane_x_ || at.Y!=plane_y_) { plane_x_=at.X; plane_y_=at.Y; sprite_.Offset({-(ox_+at.X),-(oy_+at.Y),0}); aligned_=true; }
        }
        if(!aligned_) return Tick::ok;
        cache_.poll(); (void)source_->poll();
        if(source_->accepted<=2) return Tick::ok;
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); demand(policy_->restore(),L"menu still backdrop could not lift the capture exclusion");
        }
        // A new backdrop frame, or a shape that changed (the growth: a still screen sends no frames),
        // at most at the frame rate.
        const auto clock=lg_live::clock_ticks();
        const bool fresh=pacer_.accept(clock,config.frames_per_second,source_->accepted,source_->timestamp());
        if(!fresh && !(dirty_ && presents>0 && config.frames_per_second && clock-dirty_at_>=int64_t(10000000/config.frames_per_second))) return Tick::ok;
        if(applied_style_!=lg_flyout::style_generation()) { glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation(); }
        glass_->render(source_->texture(),{},float(GetTickCount64()-started_)/1000);
        if(glass_->present(chain_.get(),0,th_)) { ++presents; if(presents==1) show_glass(); dirty_=false; dirty_at_=clock; }
        return Tick::ok;
    }
    bool close() noexcept {
        if(closed_) return true; bool ok=true;
        for(auto it=kept_.rbegin();it!=kept_.rend();++it) it->give_back(); kept_.clear(); cleared_=false;
        for(auto it=shadows_.rbegin();it!=shadows_.rend();++it) { try { if(!it->element.Shadow()) it->element.Shadow(it->shadow); } catch(...) { ok=false; } } shadows_.clear();
        if(policy_ && !policy_->restore()) ok=false;
        try { if(source_) source_->stop(); source_.reset(); } catch(...) { ok=false; }
        try { if(plane_) { unsigned index{}; if(host_ && host_.Children().IndexOf(plane_,index)) host_.Children().RemoveAt(index);
                UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(plane_,nullptr); } } catch(...) { ok=false; }
        try {
            if(sprite_) { sprite_.Brush(nullptr); sprite_.Close(); sprite_=nullptr; }
            if(brush_) { brush_.Surface(nullptr); brush_.Close(); brush_=nullptr; }
            plane_=nullptr; glass_.reset(); chain_=nullptr;
            if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); }
            policy_.reset();
        } catch(...) { ok=false; }
        closed_=true; return ok;
    }
    ~Surface() { close(); }
};

// The menus on the taskbar's thread: the style hook, the caught presenters, their surfaces, and
// one device and capture cache for them all, let go five seconds after the last menu closed.
class Manager final {
    struct Entry {
        winrt::weak_ref<Control> presenter; bool hidden{}; Kept opacity; // hidden: its Opacity property at 0, the value it had kept
        bool loaded{},gave_up{},caught{},unrolls{}; double hidden_at{},loaded_at{},left_at{};
        std::unique_ptr<Surface> surface; unsigned restarts{},presents{},ordinal{}; double glass_ms{-1}; wchar_t const* native_why{}; bool summarized{};
    };
    std::vector<std::unique_ptr<Entry>> entries_;
    lg_live::w::D3D11Device device_; std::unique_ptr<lg_runtime::CaptureItemCache> cache_; ULONGLONG idle_since_{}; bool resources_{};
    bool hooked_{},hook_failed_{}; ULONGLONG scan_at_{}; HWND scanned_{};
    unsigned openings_{};
    static inline Manager* self_{}; static inline std::atomic<bool> allowed_{};
    static UI::Xaml::Interop::TypeName type() { return {L"Windows.UI.Xaml.Controls.MenuFlyoutPresenter",UI::Xaml::Interop::TypeKind::Metadata}; }
    static UI::Xaml::DependencyProperty const& property() {
        static const UI::Xaml::DependencyProperty p=UI::Xaml::DependencyProperty::RegisterAttached(L"LiquidGlassMenu",UI::Xaml::Interop::TypeName{L"Boolean",UI::Xaml::Interop::TypeKind::Primitive},
            UI::Xaml::Interop::TypeName{L"Windows.UI.Xaml.Controls.Grid",UI::Xaml::Interop::TypeKind::Metadata},
            UI::Xaml::PropertyMetadata(nullptr,UI::Xaml::PropertyChangedCallback([](UI::Xaml::DependencyObject const& object,UI::Xaml::DependencyPropertyChangedEventArgs const&) { try { if(self_) self_->caught(object); } catch(...) {} })));
        return p;
    }
    Entry* find(Control const& presenter) { for(auto& e:entries_) if(e->presenter.get()==presenter) return e.get(); return nullptr; }
    // Hidden by its Opacity property. The presenter is its popup's child, and any use of its
    // composition visual (hidden by visibility or by opacity) left the menu without pointer input
    // for that opening, even once shown again. On 2026-11-23, Win+X ignored clicks and did not highlight
    // on hover. UI Automation hit the popup root's light-dismiss layer beneath the items instead.
    // An element at Opacity 0 stays hit-testable.
    static void hide(Entry& e,Control const& presenter) {
        if(e.hidden) return;
        try { e.opacity=Kept::of(presenter,UI::Xaml::UIElement::OpacityProperty()); presenter.Opacity(0); e.hidden=true; e.hidden_at=lg_flyout::qms(); } catch(...) {}
    }
    static void reveal(Entry& e) noexcept { if(!e.hidden) return; e.opacity.give_back(); e.opacity={}; e.hidden=false; }
    void begin(Entry& e) {
        e.loaded=true; e.loaded_at=lg_flyout::qms(); e.gave_up=false; e.unrolls=false; e.restarts=0; e.presents=0; e.glass_ms=-1; e.native_why=nullptr; e.summarized=false;
        e.ordinal=++openings_; quiet=e.ordinal>12;
    }
    // Room for one more entry: closed menus' presenters stay alive after they close (Win+X's do, a
    // new one at each opening), so when 8 are held the one closed longest (at least 1 s, with no
    // surface) is let go, its visual given back first. Its handlers then find nothing.
    unsigned refusals_{};
    bool make_room() {
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[](auto const& e){ return !e->presenter.get() && !e->surface; }),entries_.end());
        if(entries_.size()<8) return true;
        const double now=lg_flyout::qms(); auto oldest=entries_.end();
        for(auto it=entries_.begin();it!=entries_.end();++it) { auto const& e=**it;
            if(e.loaded || e.surface || now-e.left_at<1000) continue;
            if(auto p=e.presenter.get(); p && p.IsLoaded()) continue;
            if(oldest==entries_.end() || e.left_at<(*oldest)->left_at) oldest=it; }
        if(oldest==entries_.end()) { if(refusals_<12) { ++refusals_; note(L"menu not caught: 8 menus held, none closed"); } return false; }
        reveal(**oldest); entries_.erase(oldest); return true;
    }
    // The style's property callback, inside XAML's making of a presenter: hidden, nothing more.
    void caught(UI::Xaml::DependencyObject const& object) {
        auto presenter=object.try_as<Control>(); if(!presenter) return;
        if(presenter.IsLoaded() || find(presenter)) return; // a shown presenter restyled: left as it is
        if(!make_room()) return;
        auto e=std::make_unique<Entry>(); e->presenter=winrt::make_weak(presenter); e->caught=true; e->left_at=lg_flyout::qms();
        if(allowed_) hide(*e,presenter);
        auto weak=winrt::make_weak(presenter);
        presenter.Loaded([weak](auto const&,auto const&) { try { if(!self_) return; auto p=weak.get(); if(!p) return; if(auto* x=self_->find(p)) { if(allowed_) hide(*x,p); self_->begin(*x); x->unrolls=Surface::unrolls(p); } } catch(...) {} });
        presenter.Unloaded([weak](auto const&,auto const&) { try { if(!self_) return; auto p=weak.get(); if(!p) return; if(auto* x=self_->find(p)) { self_->finish(*x,L"unloaded"); x->loaded=false; x->left_at=lg_flyout::qms(); self_->summarize(*x); } } catch(...) {} });
        entries_.push_back(std::move(e));
    }
    // The taskbar thread's application resources have their own implicit style for the type
    // (22631, WinUI 2.8): ours takes its place, based on it (every setter of it stays), and it is put
    // back at the session's end. Nothing is placed over a value that is not a style.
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
            note(own ? L"style hook in place of the thread's own style, based on it" : base ? L"style hook in place, based on the type's own style" : L"style hook in place");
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
        reveal(e);
        if(!any_surface()) idle_since_=GetTickCount64();
    }
    void summarize(Entry& e) noexcept {
        if(e.summarized || !e.ordinal) return; e.summarized=true;
        if(summaries>=3000) return; ++summaries;
        try { wchar_t text[200]{};
            if(e.glass_ms>=0) swprintf_s(text,L"menu opening %u: glass %.1f ms after it was loaded, presents %u, rebuilds %u\n",e.ordinal,e.glass_ms,e.presents,e.restarts);
            else swprintf_s(text,L"menu opening %u: native (%s), presents %u\n",e.ordinal,e.native_why ? e.native_why : L"no glass",e.presents);
            lg_flyout::log(text); } catch(...) {}
    }
    bool any_surface() const { for(auto const& e:entries_) if(e->surface) return true; return false; }
    void trim() noexcept {
        try { if(!device_.ready()) return; winrt::com_ptr<IDXGIDevice3> dxgi;
            if(SUCCEEDED(device_.device()->QueryInterface(__uuidof(IDXGIDevice3),dxgi.put_void()))) { device_.context()->ClearState(); device_.context()->Flush(); dxgi->Trim(); } } catch(...) {}
    }
    void ensure_device() {
        if(lg_live::device_stale(device_,any_surface())) { cache_.reset(); device_.shutdown(); lg_live::demand(device_.initialize(true),L"menu D3D device"); }
        if(!cache_) cache_=std::make_unique<lg_runtime::CaptureItemCache>();
        resources_=true;
    }
    void release_devices() noexcept {
        if(!resources_ || any_surface()) return;
        try { if(cache_) cache_->release(); } catch(...) {}
        cache_.reset(); try { device_.shutdown(); } catch(...) {} resources_=false;
    }
    // The presenter's window: a windowed popup of this thread, shown and not cloaked, the card's
    // size and at most 60 px more each way (the shadow room), and not another menu's (a submenu).
    HWND window_for(Control const& presenter) const {
        const double w=presenter.ActualWidth(),h=presenter.ActualHeight(); if(w<16 || h<16) return nullptr;
        for(HWND x=FindWindowExW(nullptr,nullptr,popup_class,nullptr);x;x=FindWindowExW(nullptr,x,popup_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(x,&pid)!=GetCurrentThreadId() || pid!=GetCurrentProcessId() || !IsWindowVisible(x)) continue;
            DWORD cloaked{}; if(SUCCEEDED(DwmGetWindowAttribute(x,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) continue;
            bool taken=false; for(auto const& e:entries_) taken=taken || (e->surface && e->surface->top()==x); if(taken) continue;
            RECT r{}; if(!GetWindowRect(x,&r)) continue; const double s=double(GetDpiForWindow(x))/96; if(s<=0) continue;
            const double dw=double(r.right-r.left)-w*s,dh=double(r.bottom-r.top)-h*s;
            if(dw>=-2 && dw<=60 && dh>=-2 && dh<=60 && std::abs(dw-dh)<=4) return x;
        }
        return nullptr;
    }
    static bool popup_shown() {
        for(HWND x=FindWindowExW(nullptr,nullptr,popup_class,nullptr);x;x=FindWindowExW(nullptr,x,popup_class,nullptr)) {
            DWORD pid{}; if(GetWindowThreadProcessId(x,&pid)==GetCurrentThreadId() && pid==GetCurrentProcessId() && IsWindowVisible(x)) { RECT r{}; GetWindowRect(x,&r); if(r.bottom-r.top>=100) return true; }
        }
        return false;
    }
    // A presenter the style did not reach: among the taskbar root's open popups, once per showing.
    void scan(Grid const& taskbar_root) {
        const auto now=GetTickCount64(); if(now<scan_at_) return; scan_at_=now+10;
        if(!popup_shown()) { scanned_=nullptr; return; }
        for(auto const& e:entries_) if(e->loaded) return;
        try {
            auto root=taskbar_root ? taskbar_root.XamlRoot() : nullptr; if(!root) return;
            for(auto const& popup:UI::Xaml::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
                auto presenter=popup.Child().try_as<Control>(); if(!presenter || !std::wstring_view(winrt::get_class_name(presenter)).ends_with(L"MenuFlyoutPresenter") || !presenter.IsLoaded()) continue;
                if(Entry* known=find(presenter)) { if(!known->loaded) begin(*known); continue; }
                if(!make_room()) return;
                auto e=std::make_unique<Entry>(); e->presenter=winrt::make_weak(presenter); begin(*e);
                const bool own=presenter.ReadLocalValue(UI::Xaml::FrameworkElement::StyleProperty())!=UI::Xaml::DependencyProperty::UnsetValue();
                note(own ? L"a menu with a style of its own found among the open popups" : L"a menu found among the open popups");
                auto weak=winrt::make_weak(presenter);
                presenter.Unloaded([weak](auto const&,auto const&) { try { if(!self_) return; auto p=weak.get(); if(!p) return; if(auto* x=self_->find(p)) { self_->finish(*x,L"unloaded"); x->loaded=false; x->left_at=lg_flyout::qms(); self_->summarize(*x); } } catch(...) {} });
                presenter.Loaded([weak](auto const&,auto const&) { try { if(!self_) return; auto p=weak.get(); if(!p) return; if(auto* x=self_->find(p)) { if(allowed_) hide(*x,p); self_->begin(*x); x->unrolls=Surface::unrolls(p); } } catch(...) {} });
                entries_.push_back(std::move(e));
            }
        } catch(...) { fault(L"scan"); scan_at_=now+2000; }
    }
    void open(Entry& e,Control const& presenter,HWND island,lg_runtime::Settings const& settings,lg_runtime::Policies& policies) {
        if(!settings.enabled || !settings.capture_consent || !settings.valid()) { e.native_why=L"glass off"; e.gave_up=true; reveal(e); return; }
        const HWND window=window_for(presenter); if(!window) return;
        try {
            ensure_device();
            const auto began=lg_flyout::qms();
            e.surface=std::make_unique<Surface>(presenter,window,island,device_,*cache_,policies,Border{nullptr},e.unrolls ? e.loaded_at : -1.0);
            wchar_t text[160]{}; swprintf_s(text,L"surface started in %.1f ms, %.1f ms after it was loaded",lg_flyout::qms()-began,lg_flyout::qms()-e.loaded_at); detail(text);
        } catch(...) {
            bool settling{}; try { throw; } catch(winrt::hresult_error const& x) { const std::wstring_view m(x.message()); settling=m==L"menu card bounds" || m==L"menu window smaller than its card" || m==L"menu card off its monitor"; } catch(...) {}
            if(settling) return;
            fault(L"surface start"); e.native_why=L"surface start fault"; e.gave_up=true; reveal(e);
        }
    }
public:
    Manager() { self_=this; }
    ~Manager() { self_=nullptr; allowed_=false; for(auto& e:entries_) { if(e->surface) { (void)e->surface->close(); e->surface.reset(); } reveal(*e); } unhook(); }
    Manager(Manager const&)=delete;
    bool closed() const { return !any_surface(); }
    void stop() noexcept {
        allowed_=false;
        for(auto& e:entries_) { finish(*e,L"session"); if(e->loaded && !e->summarized && e->glass_ms<0) e->native_why=L"session ended"; }
        unhook(); release_devices();
    }
    // On the taskbar's thread, at every runtime tick.
    // island: the taskbar's island window (its origin is the XamlRoot's).
    void tick(bool running,Grid const& taskbar_root,HWND island,lg_runtime::Settings const& settings,lg_runtime::Policies& policies) {
        allowed_=running && faults<5 && settings.enabled && settings.capture_consent && settings.valid();
        if(!running || faults>=5) { if(hooked_ || resources_ || any_surface()) stop(); return; }
        place_hook();
        if(allowed_) scan(taskbar_root);
        for(auto& ep:entries_) {
            Entry& e=*ep; auto presenter=e.presenter.get();
            if(!presenter) { if(e.surface) finish(e,L"presenter gone"); continue; }
            if(!e.loaded) continue;
            quiet=e.ordinal>12;
            if(e.surface) {
                try {
                    if(lg_surfaces::fault_test(lg_surfaces::winx)) throw winrt::hresult_error(E_FAIL,L"fault test");
                    const auto result=e.surface->tick(settings);
                    if(result==Surface::Tick::gone) { finish(e,L"hidden"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"hidden before its glass"; continue; }
                    if(result==Surface::Tick::moved) {
                        e.presents+=e.surface->presents; (void)e.surface->close(); e.surface.reset();
                        if(!e.hidden) hide(e,presenter);
                        if(++e.restarts>5) { note(L"moved too often: native"); if(e.glass_ms<0) e.native_why=L"moved too often"; e.gave_up=true; reveal(e); }
                        continue; }
                    if(e.surface->presents>0 && e.hidden) { reveal(e); if(e.glass_ms<0) e.glass_ms=lg_flyout::qms()-e.loaded_at;
                        wchar_t text[120]{}; swprintf_s(text,L"glass shown %.1f ms after it was loaded",lg_flyout::qms()-e.loaded_at); detail(text); }
                } catch(...) { fault(L"surface tick"); finish(e,L"fault"); if(e.glass_ms<0) e.native_why=L"fault"; e.gave_up=true; }
                continue;
            }
            if(e.gave_up) continue;
            if(!allowed_) { e.native_why=L"glass off"; e.gave_up=true; reveal(e); continue; }
            // No glass 400 ms after it was loaded: the native menu shows.
            if(lg_flyout::qms()-e.loaded_at>=400) { note(L"no glass in 400 ms: native"); e.native_why=L"no glass in 400 ms"; e.gave_up=true; reveal(e); continue; }
            open(e,presenter,island,settings,policies);
        }
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),[](auto const& e){ return !e->presenter.get() && !e->surface; }),entries_.end());
        if(!any_surface() && resources_ && GetTickCount64()-idle_since_>=5000) release_devices();
    }
};
}
