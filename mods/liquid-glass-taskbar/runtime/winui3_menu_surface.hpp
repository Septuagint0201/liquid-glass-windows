// M5b S3 (docs/m5b-s3-menus-2026-11-24.md): glass behind the WinUI 3 menus in Explorer: the right-
// click menus of File Explorer and of the desktop (a CommandBarFlyout: its command row and its list,
// two windowed popups) and File Explorer's toolbar menus (a MenuFlyoutPresenter, one windowed popup).
// They are Windows App SDK (WinUI 3) content, Microsoft.UI.Xaml, beside the taskbar's system XAML.
// How a menu is reached, with no WinUI 3 diagnostics connection (M5b S2 and S3's probe):
//   - WinUI 3's application resources are per UI thread; each File Explorer window has a thread of
//     its own, the desktop another.
//   - This family's in-context window-event hook runs on the thread that makes a window. A WinUI 3
//     island or popup window made there (Microsoft.UI.Content.*SiteBridge) queues, on that thread's
//     DispatcherQueue, implicit styles for CommandBarFlyoutCommandBar and MenuFlyoutPresenter (based
//     on the thread's own) that set an attached property of ours.
//   - Its change callback, inside the making of each menu, hides the menu (its Opacity at 0: it stays
//     hit-testable). When it is loaded, its list popup's content is hidden too (another popup tree).
//   - When its windows are shown (Microsoft.UI.Content.PopupWindowSiteBridge, the card and the
//     popup's shadow room), a surface per window is made on the thread (its own device, the window
//     excluded from capture): a SwapChainPanel of ours over the whole window, right after the card's
//     #...SystemBackdropRoot in its place (the command row and the list) or first in the presenter's
//     scroll grid (a toolbar menu), pixel for pixel (S2). With the first glass frame of every window
//     the menu's acrylic goes and it shows; without glass 400 ms after it was loaded it shows natively.
// A thread's menus made before its styles were placed (its first popup, for the desktop's thread or a
// window opened before the session) are native.
#pragma once
#include "flyout_surface.hpp"
#include "admission.hpp"
#include "surface_families.hpp"
#include <dxgi1_3.h>
#include <psapi.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <optional>

// WinUI 3's SwapChainPanel interop (microsoft.ui.xaml.media.dxinterop.h, not in this compiler's
// headers): the same shape and IID as system XAML's (S2).
struct ILiquidGlassSwapChainPanelNative : IUnknown { virtual HRESULT __stdcall SetSwapChain(IDXGISwapChain* chain)=0; };
__CRT_UUID_DECL(ILiquidGlassSwapChainPanelNative,0x63aad0b8,0x7c24,0x40ff,0x85,0xa8,0x64,0x0d,0x94,0x4c,0xc3,0x25)

namespace lg_wmenu {
namespace MX=winrt::Microsoft::UI::Xaml; namespace MD=winrt::Microsoft::UI::Dispatching;
using TypeName=winrt::Windows::UI::Xaml::Interop::TypeName; using TypeKind=winrt::Windows::UI::Xaml::Interop::TypeKind;
inline constexpr wchar_t popup_class[]=L"Microsoft.UI.Content.PopupWindowSiteBridge";
inline constexpr wchar_t island_class[]=L"Microsoft.UI.Content.DesktopChildSiteBridge";
inline constexpr wchar_t command_bar_type[]=L"Microsoft.UI.Xaml.Controls.Primitives.CommandBarFlyoutCommandBar";
inline constexpr wchar_t menu_presenter_type[]=L"Microsoft.UI.Xaml.Controls.MenuFlyoutPresenter";
// File Explorer's "More options" (its command bar's overflow): PopupRoot > #OverflowContentRoot >
// #SecondaryItemsControlShadowWrapper > CommandBarOverflowPresenter #SecondaryItemsControl.
inline constexpr wchar_t overflow_presenter_type[]=L"Microsoft.UI.Xaml.Controls.CommandBarOverflowPresenter";
// Its style is the command bar's CommandBarOverflowPresenterStyle (File Explorer sets it on each of
// its three command bars, which have no style of their own: S3's probe), a local value an implicit
// style does not reach. An implicit style for CommandBar catches each bar; its overflow presenter's
// style is then wrapped in one based on it with our property, and given back at the end.
inline constexpr wchar_t command_bar_plain_type[]=L"Microsoft.UI.Xaml.Controls.CommandBar";
// M5b S7: File Explorer windows' chrome (winui3_chrome_surface.hpp) is reached through the bars this
// style catches: each loaded command bar is passed on while that family runs (null otherwise).
inline std::atomic<void(*)(MX::Controls::CommandBar const&) noexcept> chrome_seen{};
// A File Explorer window's chrome glass, live, keeps its window out of every capture (S7), so a menu's
// or tooltip's glass over that window saw through it to what lay behind (View menu screenshot,
// 2026-11-27). While a menu or tooltip of a thread is up, the chrome glass on that thread
// goes still and lets its window back into captures; a new menu or tooltip surface waits for that.
// All on the window's thread: the menus and tooltips hold, the chrome's tick (winui3_chrome_surface.hpp)
// counts its live surfaces and notes when it lifted an exclusion.
inline thread_local double chrome_hold_until{},chrome_lifted_at{-1}; inline thread_local unsigned chrome_live{};
inline void hold_chrome() { chrome_hold_until=lg_flyout::qms()+250; }
// No chrome on this thread keeps its window out of captures, and the last lift is two frames old.
inline bool chrome_clear() { return chrome_live==0 && (chrome_lifted_at<0 || lg_flyout::qms()-chrome_lifted_at>=30); }
// allowed: the menus run (context_menus on, under its fault limit). The styles, the hook and the
// command bars' catch run while either family runs (S8): the menus' work only while they do.
inline std::atomic<bool> allowed{};
inline bool placing() { return allowed.load() || chrome_seen.load()!=nullptr; }
inline std::atomic<unsigned> logs{},faults{},summaries{},openings{};
inline constexpr unsigned fault_limit=5;
inline void note(std::wstring const& what) noexcept {
    if(logs>=800) return; ++logs;
    try { wchar_t row[400]{}; swprintf_s(row,L"wmenu %.330s tid=%lu t=%.1f\n",what.c_str(),GetCurrentThreadId(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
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
// A property's own value, kept to give back.
struct Kept {
    MX::DependencyObject owner{nullptr}; MX::DependencyProperty property{nullptr}; winrt::Windows::Foundation::IInspectable value{nullptr}; bool local{};
    static Kept of(MX::DependencyObject const& owner,MX::DependencyProperty const& property) {
        Kept k{owner,property}; auto v=owner.ReadLocalValue(property);
        k.local=v!=MX::DependencyProperty::UnsetValue(); if(k.local) k.value=v; return k;
    }
    void give_back() const noexcept { try { if(!owner) return; if(local) owner.SetValue(property,value); else owner.ClearValue(property); } catch(...) {} }
};
inline bool seen_brush(MX::Media::Brush const& b) {
    if(!b || b.Opacity()<=0) return false;
    if(auto sc=b.try_as<MX::Media::SolidColorBrush>()) return sc.Color().A>0;
    return true;
}
inline MX::FrameworkElement find_named(MX::DependencyObject const& root,std::wstring_view name,int depth=0) {
    if(!root || depth>40) return nullptr;
    if(auto fe=root.try_as<MX::FrameworkElement>(); fe && fe.Name()==name) return fe;
    const int32_t n=MX::Media::VisualTreeHelper::GetChildrenCount(root);
    for(int32_t i=0;i<n;++i) if(auto f=find_named(MX::Media::VisualTreeHelper::GetChild(root,i),name,depth+1)) return f;
    return nullptr;
}
inline bool shown(HWND w) {
    if(!IsWindowVisible(w)) return false;
    DWORD cloaked{}; return !(SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked);
}
// This thread's top-level windows of a class.
inline std::vector<HWND> thread_windows(wchar_t const* cls) {
    struct Find { wchar_t const* cls; std::vector<HWND> out; } find{cls,{}};
    EnumThreadWindows(GetCurrentThreadId(),[](HWND w,LPARAM p)->BOOL { auto& f=*reinterpret_cast<Find*>(p); wchar_t c[96]{}; if(GetClassNameW(w,c,96) && wcscmp(c,f.cls)==0) f.out.push_back(w); return TRUE; },LPARAM(&find));
    return find.out;
}
// This thread's WinUI 3 islands: child windows (a File Explorer window's chrome) of its windows.
inline std::vector<HWND> thread_islands() {
    struct Find { std::vector<HWND> out; } find;
    EnumThreadWindows(GetCurrentThreadId(),[](HWND w,LPARAM p)->BOOL {
        EnumChildWindows(w,[](HWND c,LPARAM q)->BOOL { wchar_t n[96]{}; if(GetClassNameW(c,n,96) && wcscmp(n,island_class)==0) reinterpret_cast<Find*>(q)->out.push_back(c); return TRUE; },p);
        return TRUE; },LPARAM(&find));
    return find.out;
}

// The glass behind one window of a menu: its card (the command row's or the list's backdrop root,
// or a toolbar menu's Border) and the popup window around it.
class Surface final {
    HWND top_{}; RECT win_{},rect_{}; float scale_{1},ox_{},oy_{}; UINT tw_{},th_{};
    bool bar_{}; // a CommandBarFlyout's card (its backdrop root), else a toolbar menu's Border
    MX::FrameworkElement root_{nullptr},card_{nullptr}; MX::Controls::Panel host_{nullptr}; MX::Controls::Control presenter_{nullptr};
    std::vector<Kept> kept_;
    struct Shadowed { MX::UIElement element{nullptr}; MX::Media::Shadow shadow{nullptr}; }; std::vector<Shadowed> shadows_;
    bool cleared_{},closed_{};
    lg_live::w::D3D11Device& device_; lg_runtime::CaptureItemCache& cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_;
    winrt::com_ptr<IDXGISwapChain1> chain_;
    MX::Controls::SwapChainPanel plane_{nullptr};
    liquid_glass::taskbar::CreditPacer pacer_; uint64_t applied_style_{}; ULONGLONG started_{}; float light_x_{},light_y_{};
    // Unrolling (More options): its items unroll under #SecondaryItemsControlShadowWrapper's animated
    // clip. As the Win+X menu's: the glass keeps the card's rectangle until 310 ms after loading, then
    // grows to its shape over 140 ms (ease out), drawn without waiting for a new backdrop frame.
    // outside_: the plane is in #OverflowContentRoot, outside the wrapper (below, the constructor).
    bool unrolling_{},dirty_{},outside_{}; double opened_at_{}; int64_t dirty_at_{}; lg_live::GlassRect inner_{},full_{};
    static constexpr double unroll_ms=310,grow_ms=140; static inline std::atomic<unsigned> unroll_logs{};
    lg_live::GlassRect glass_rect_{};
    static bool classic() { return lg_flyout::style().radius<24.0F; }
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; if(classic()) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    template<class Set> void keep(MX::DependencyObject const& owner,MX::DependencyProperty const& property,Set&& set) { kept_.push_back(Kept::of(owner,property)); set(); }
    // The card's corner: its own, or the nearest drawn one above it, or WinUI 3's overlay corner (8).
    float native_radius() const {
        MX::DependencyObject at=card_;
        for(int level=0;level<4 && at;++level,at=MX::Media::VisualTreeHelper::GetParent(at)) {
            float r=0;
            if(auto b=at.try_as<MX::Controls::Border>()) r=float(b.CornerRadius().TopLeft);
            else if(auto g=at.try_as<MX::Controls::Grid>()) r=float(g.CornerRadius().TopLeft);
            else if(auto c=at.try_as<MX::Controls::Control>()) r=float(c.CornerRadius().TopLeft);
            if(r>0) return r;
        }
        return 8.0F;
    }
    // What the card shows, for the round shape's radius: each visible leaf (a text by its letters).
    struct Box { float x0,y0,x1,y1,rho; };
    // top: the scope itself, whose Opacity may be ours (hidden until the glass).
    // visible_only: leaves that draw (text, icons, filled panels), not rounded panels that draw
    // nothing until the pointer is over them (an item's background).
    void content(MX::DependencyObject const& at,int depth,std::vector<Box>& out,MX::FrameworkElement const& in,float cw,float ch,bool top=false,bool visible_only=false) const {
        if(!at || depth<0 || out.size()>=200) return;
        auto fe=at.try_as<MX::FrameworkElement>();
        const int count=MX::Media::VisualTreeHelper::GetChildrenCount(at);
        if(fe) {
            if(fe.Visibility()!=MX::Visibility::Visible || fe==plane_ || fe==card_ || (!top && fe!=root_ && fe.Opacity()<=0.01)) return;
            const float w=float(fe.ActualWidth()),h=float(fe.ActualHeight());
            float rho=0; bool panel=false,paints=false;
            if(auto b=at.try_as<MX::Controls::Border>()) { panel=true; rho=float(b.CornerRadius().TopLeft); paints=seen_brush(b.Background()) || seen_brush(b.BorderBrush()); }
            else if(auto g=at.try_as<MX::Controls::Panel>()) { panel=true; paints=seen_brush(g.Background()); if(auto gr=at.try_as<MX::Controls::Grid>()) rho=float(gr.CornerRadius().TopLeft); }
            else if(auto c=at.try_as<MX::Controls::ContentPresenter>()) { panel=true; rho=float(c.CornerRadius().TopLeft); paints=seen_brush(c.Background()); }
            const bool round=rho>0,covering=w>=cw*0.9F && h>=ch*0.6F;
            const bool drawn=visible_only ? count==0 && (!panel || paints) : count==0 ? (!panel || paints || round) : round;
            if(w>0 && h>0 && !covering && drawn) {
                const auto o=fe.TransformToVisual(in).TransformPoint({0,0}); float x0=o.X,x1=o.X+w;
                if(auto text=at.try_as<MX::Controls::TextBlock>()) {
                    const auto m=text.Margin(); const float used=std::min(w,float(text.DesiredSize().Width-m.Left-m.Right));
                    if(used>0 && used<w) { const auto a=text.TextAlignment(); if(a==MX::TextAlignment::Right || a==MX::TextAlignment::End) x0=x1-used; else if(a==MX::TextAlignment::Center) { x0+=(w-used)/2; x1=x0+used; } else x1=x0+used; }
                }
                if(o.X+w>0 && o.Y+h>0 && o.X<cw && o.Y<ch) out.push_back({x0,o.Y,x1,o.Y+h,round ? std::min(rho,std::min(w,h)/2) : 0.0F});
            }
        }
        for(int i=0;i<count;++i) content(MX::Media::VisualTreeHelper::GetChild(at,i),depth-1,out,in,cw,ch,false,visible_only);
    }
    static bool fits(float ix,float iy,float rho,float R,float clearance) {
        if(ix>=R || iy>=R) return true;
        rho=std::clamp(rho,0.0F,std::max(0.0F,R-clearance));
        const float cx=ix+rho,cy=iy+rho; if(cx>=R || cy>=R) return true;
        return std::hypot(R-cx,R-cy)<=R-clearance-rho;
    }
    // Round: the card grown into the popup's shadow room (less 1 DIP), the same on both sides of each
    // axis, with the largest radius within the style's at which what the card shows at its corners
    // stays inside the arc, 6 DIP clear. Classic: the card with its corner.
    // grow=false: the card's own rectangle (while the menu unrolls).
    lg_live::GlassRect shape(float cx,float cy,float cw,float ch,bool grow=true) {
        const float native=native_radius();
        if(classic()) return {cx,cy,cw,ch,std::min(native,std::min(cw,ch)/2)};
        const float mx=std::max(0.0F,std::min(cx,float(tw_)/scale_-(cx+cw))),my=std::max(0.0F,std::min(cy,float(th_)/scale_-(cy+ch)));
        const float gx=grow ? std::clamp(mx-1.0F,0.0F,14.0F) : 0.0F,gy=grow ? std::clamp(my-1.0F,0.0F,14.0F) : 0.0F,W=cw+2*gx,H=ch+2*gy;
        // What the card's window shows: the command row or list (the card's siblings), or the menu.
        std::vector<Box> boxes; auto in=card_; MX::DependencyObject scope=bar_ ? MX::Media::VisualTreeHelper::GetParent(card_) : MX::DependencyObject(card_);
        if(bar_) content(scope,40,boxes,in,cw,ch,true);
        else { const int32_t n=MX::Media::VisualTreeHelper::GetChildrenCount(card_); for(int32_t i=0;i<n;++i) content(MX::Media::VisualTreeHelper::GetChild(card_,i),40,boxes,in,cw,ch); }
        constexpr float clearance=6.0F; float R=native;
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
    // An item's right-click menu: its command row and its list are cards in windows of their own,
    // and each glass was confined to its own card. The 2026-11-24 design joins the command row and list
    // with a larger corner radius. Each window draws the same shape, one card over the row and the list (the
    // row above or below, the cards meeting edge to edge, as the windows place them), its own part
    // showing; with the largest radius at which what both show (text and icons, not the items'
    // backgrounds, which show only under the pointer) stays inside the arc, 6 DIP clear.
    MX::FrameworkElement partner_{nullptr}; bool partner_below_{}; float partner_w_{},partner_h_{};
    lg_live::GlassRect merged(float cx,float cy,float cw,float ch) {
        const float native=native_radius(),pw=partner_w_,ph=partner_h_;
        const float T=partner_below_ ? cy : cy-ph,W=std::max(cw,pw),H=ch+ph;
        if(classic()) return {cx,T,W,H,std::min(native,std::min(W,H)/2)};
        std::vector<Box> boxes,theirs;
        content(MX::Media::VisualTreeHelper::GetParent(card_),40,boxes,card_,cw,ch,true,true);
        content(MX::Media::VisualTreeHelper::GetParent(partner_),40,theirs,partner_,pw,ph,true,true);
        const float mine_y=partner_below_ ? 0.0F : ph,their_y=partner_below_ ? ch : 0.0F;
        for(auto& b:boxes) { b.y0+=mine_y; b.y1+=mine_y; }
        for(auto b:theirs) { b.y0+=their_y; b.y1+=their_y; boxes.push_back(b); }
        constexpr float clearance=6.0F; float R=native;
        for(float r=std::min(lg_flyout::style().radius,std::min(W,H)/2);r>native;r-=0.5F) {
            bool all=true;
            for(auto const& b:boxes) {
                const float l=b.x0,t=b.y0,rr=W-b.x1,bb=H-b.y1;
                if(!fits(l,t,b.rho,r,clearance) || !fits(rr,t,b.rho,r,clearance) || !fits(rr,bb,b.rho,r,clearance) || !fits(l,bb,b.rho,r,clearance)) { all=false; break; }
            }
            if(all) { R=r; break; }
        }
        wchar_t text[180]{}; swprintf_s(text,L"one shape with the %s (%.1fx%.1f DIP %s): %.1fx%.1f from %u elements, radius %.1f",bar_ && card_.Name()==L"PrimaryItemsSystemBackdropRoot" ? L"list" : L"command row",pw,ph,partner_below_ ? L"below" : L"above",W,H,unsigned(boxes.size()),R); detail(text);
        return {cx,T,W,H,R};
    }
public:
    unsigned presents{};
    HWND top() const { return top_; }
    MX::FrameworkElement const& card() const { return card_; }
    // An item's menu: its two windows' glass takes one radius, the smaller each measured (a window
    // made while the other card's items still slide in sees fewer of them).
    bool merged_shape() const { return bool(partner_); }
    float radius() const { return glass_rect_.radius; }
    void set_radius(float r) { if(std::abs(glass_rect_.radius-r)<0.05F) return; glass_rect_.radius=r; glass_->set_surfaces({glass_rect_},{}); dirty_=true; }
    // card_x, card_y: the card's top-left in the window, DIPs (window_for).
    // policy: the window's capture lease, taken under the session's policies lock, which is not held
    // while the surface is made (a capture's start can wait on another process).
    // opened_at: when the menu was loaded (qms), for a menu that unrolls (More options); -1 for none.
    // grow: the glass grown into the window's shadow room (round). An item's right-click menu (its
    // command row above its list, each a card of its own) keeps each glass inside its card: there the
    // glass stayed cut to the card's box wherever the plane went in the card's tree, with no XAML or
    // composition clip found on it (2026-11-24: the native bounds clipped the left and right edges).
    // partner: an item's menu's other card (its list, or its command row): one shape over both (merged).
    Surface(MX::FrameworkElement root,MX::FrameworkElement card,bool bar,HWND top,float card_x,float card_y,lg_live::w::D3D11Device& device,lg_runtime::CaptureItemCache& cache,std::shared_ptr<lg_runtime::CapturePolicy> policy,double opened_at=-1,bool grow=true,MX::FrameworkElement partner=nullptr)
        :top_(top),bar_(bar),root_(std::move(root)),card_(std::move(card)),device_(device),cache_(cache),policy_(std::move(policy)) {
        using namespace winrt; using lg_live::demand;
        try {
        demand(card_ && card_.IsLoaded(),L"wmenu card");
        demand(shown(top_) && GetWindowRect(top_,&win_),L"wmenu window");
        const UINT dpi=GetDpiForWindow(top_); demand(dpi>0,L"wmenu dpi"); scale_=float(dpi)/96;
        MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(top_,MONITOR_DEFAULTTONEAREST),&info),L"wmenu monitor");
        demand(IntersectRect(&rect_,&win_,&info.rcMonitor)!=0,L"wmenu window off its monitor");
        const float cut_x=float(rect_.left-win_.left)/scale_,cut_y=float(rect_.top-win_.top)/scale_;
        tw_=UINT(rect_.right-rect_.left); th_=UINT(rect_.bottom-rect_.top); demand(tw_>=16 && th_>=16 && tw_<=4096 && th_<=4096,L"wmenu extent");
        const float cw=float(card_.ActualWidth()),ch=float(card_.ActualHeight()); demand(cw>=16 && ch>=16,L"wmenu card bounds");
        demand(float(tw_)>=cw*scale_-2 && float(th_)>=ch*scale_-2,L"wmenu card off its monitor");
        ox_=card_x-cut_x; oy_=card_y-cut_y;
        // The plane: right after a backdrop root, in its place; or first in the toolbar menu's
        // scroll grid. Its margins are set below so that it covers the window's part on its monitor.
        float slot_x=0,slot_y=0,slot_w=cw,slot_h=ch; MX::Thickness base{};
        uint32_t index=0;
        if(bar_) {
            // A right-click menu's card: the plane in the highest panel of the card's own tree (its
            // popup's child for the list, else below the command bar), right before the branch that
            // holds the card. Right after the card, in its parent, the glass was cut to the card's box
            // (2026-11-24: the native bounds clipped the item's menu on the left and right, as seen with More
            // options in S3). Not found within the card's own tree: right after the card.
            MX::DependencyObject stop=root_;
            if(auto popup=find_named(root_,L"OverflowPopup").try_as<MX::Controls::Primitives::Popup>()) if(auto child=popup.Child()) {
                MX::DependencyObject at=card_; for(int level=0;level<16 && at;++level,at=MX::Media::VisualTreeHelper::GetParent(at)) if(at==child) { stop=child; break; } }
            MX::DependencyObject branch=card_,at=MX::Media::VisualTreeHelper::GetParent(card_),best_branch{nullptr}; MX::Controls::Panel best{nullptr}; bool reached=false;
            for(int level=0;level<16 && at;++level) {
                if(auto p=at.try_as<MX::Controls::Panel>()) { best=p; best_branch=branch; }
                if(at==stop) { reached=true; break; }
                branch=at; at=MX::Media::VisualTreeHelper::GetParent(at);
            }
            if(reached && best && best_branch) { host_=best; auto child=best_branch.try_as<MX::UIElement>(); demand(child && host_.Children().IndexOf(child,index),L"wmenu card's branch place"); outside_=true; }
            else {
                host_=MX::Media::VisualTreeHelper::GetParent(card_).try_as<MX::Controls::Panel>(); demand(bool(host_),L"wmenu backdrop root's panel");
                demand(host_.Children().IndexOf(card_,index),L"wmenu backdrop root's place"); ++index; base=card_.Margin();
            }
        } else {
            presenter_=root_.try_as<MX::Controls::Control>();
            // More options: the plane in #OverflowContentRoot, the popup's child, right before the
            // shadow wrapper. Inside the wrapper the native bounds clipped the glass to the card's box,
            // even with the wrapper's XAML clip and its visual's InsetClip
            // lifted: the wrapper, the presenter and its LayoutRoot share that box (S3).
            MX::DependencyObject branch=card_,up=MX::Media::VisualTreeHelper::GetParent(card_);
            for(int level=0;level<6 && up && !host_;++level) {
                if(auto fe=up.try_as<MX::FrameworkElement>(); fe && fe.Name()==L"OverflowContentRoot") host_=up.try_as<MX::Controls::Panel>();
                else { branch=up; up=MX::Media::VisualTreeHelper::GetParent(up); }
            }
            if(host_) { auto child=branch.try_as<MX::UIElement>(); demand(child && host_.Children().IndexOf(child,index),L"wmenu overflow root's place"); outside_=true; }
        }
        if(!bar_ && !outside_) {
            MX::DependencyObject viewer=find_named(root_,L"MenuFlyoutPresenterScrollViewer");
            if(!viewer) { // the overflow presenter's is unnamed: the first ScrollViewer in its template
                std::vector<MX::DependencyObject> stack{card_};
                while(!stack.empty() && !viewer) { auto at=stack.back(); stack.pop_back(); if(at.try_as<MX::Controls::ScrollViewer>()) { viewer=at; break; }
                    const int32_t n=MX::Media::VisualTreeHelper::GetChildrenCount(at); for(int32_t i=n-1;i>=0;--i) stack.push_back(MX::Media::VisualTreeHelper::GetChild(at,i)); }
            }
            demand(bool(viewer),L"wmenu scroll viewer");
            MX::DependencyObject d=viewer;
            for(int depth=0;depth<4 && d && MX::Media::VisualTreeHelper::GetChildrenCount(d)>0 && !host_;++depth) { d=MX::Media::VisualTreeHelper::GetChild(d,0); host_=d.try_as<MX::Controls::Grid>(); }
            demand(bool(host_),L"wmenu scroll grid");
        }
        if(!bar_ || outside_) { const auto at=host_.TransformToVisual(card_).TransformPoint({0,0}); slot_x=at.X; slot_y=at.Y; slot_w=float(host_.ActualWidth()); slot_h=float(host_.ActualHeight()); }
        double mark[8]{lg_flyout::qms()};
        if(partner) { partner_=partner;
            const auto me=card_.TransformToVisual(nullptr).TransformPoint({0,0}),other=partner_.TransformToVisual(nullptr).TransformPoint({0,0});
            partner_below_=other.Y>me.Y; partner_w_=float(partner_.ActualWidth()); partner_h_=float(partner_.ActualHeight()); demand(partner_w_>=16 && partner_h_>=16,L"wmenu other card bounds"); }
        glass_rect_=partner_ ? merged(ox_,oy_,cw,ch) : shape(ox_,oy_,cw,ch,grow); mark[1]=lg_flyout::qms();
        demand(bool(policy_),L"wmenu capture lease"); mark[2]=lg_flyout::qms();
        source_=std::make_unique<lg_live::MonitorSource>(device_,rect_,false,&cache_,0,top_); mark[3]=lg_flyout::qms();
        lg_live::OpticalGeometry optical{glass_rect_.left*scale_,glass_rect_.top*scale_,glass_rect_.width*scale_,glass_rect_.height*scale_,scale_,
            float(rect_.left-info.rcMonitor.left)/scale_,float(rect_.top-info.rcMonitor.top)/scale_,float(info.rcMonitor.right-info.rcMonitor.left)/scale_,float(info.rcMonitor.bottom-info.rcMonitor.top)/scale_};
        light_x_=optical.light_origin_x+glass_rect_.left+glass_rect_.width/2; light_y_=optical.light_origin_y+glass_rect_.top+glass_rect_.height/2;
        // Unrolling: the optical geometry stays the full shape's (the same centre); drawn at the card.
        if(opened_at>=0 && !classic() && (glass_rect_.left<ox_-0.05F || glass_rect_.top<oy_-0.05F) && lg_flyout::qms()-opened_at<unroll_ms) {
            full_=glass_rect_; inner_=shape(ox_,oy_,cw,ch,false); glass_rect_=inner_; unrolling_=true; opened_at_=opened_at;
            wchar_t text[160]{}; swprintf_s(text,L"unrolling: the card's rectangle (radius %.1f) until %.0f ms after loading, then grown to radius %.1f",inner_.radius,unroll_ms,full_.radius); if(unroll_logs<12) { ++unroll_logs; note(text); }
        }
        glass_=std::make_unique<lg_live::OpticalGlass>(device_,tw_,th_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,true);
        applied_style_=lg_flyout::style_generation();
        glass_->set_surfaces({glass_rect_},{}); mark[4]=lg_flyout::qms();
        com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
        com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=tw_; desc.Height=th_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1; desc.BufferCount=2; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED; desc.Scaling=DXGI_SCALING_STRETCH;
        check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
        { com_ptr<ID3D11Texture2D> buffer; check_hresult(chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
          com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
          const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero); check_hresult(chain_->Present(0,0)); }
        if(auto two=chain_.try_as<IDXGISwapChain2>()) { DXGI_MATRIX_3X2_F m{1/scale_,0,0,1/scale_,0,0}; check_hresult(two->SetMatrixTransform(&m)); }
        mark[5]=lg_flyout::qms();
        plane_=MX::Controls::SwapChainPanel(); plane_.Name(L"LiquidGlassMenuOutput"); plane_.IsHitTestVisible(false);
        plane_.HorizontalAlignment(MX::HorizontalAlignment::Stretch); plane_.VerticalAlignment(MX::VerticalAlignment::Stretch);
        if(bar_ && !outside_) {
            MX::Controls::Grid::SetRow(plane_,MX::Controls::Grid::GetRow(card_)); MX::Controls::Grid::SetColumn(plane_,MX::Controls::Grid::GetColumn(card_));
            MX::Controls::Grid::SetRowSpan(plane_,MX::Controls::Grid::GetRowSpan(card_)); MX::Controls::Grid::SetColumnSpan(plane_,MX::Controls::Grid::GetColumnSpan(card_));
        } else { MX::Controls::Grid::SetRowSpan(plane_,64); MX::Controls::Grid::SetColumnSpan(plane_,64); }
        // Its slot (the card's, or the scroll grid's) widened to the window's part on its monitor.
        const float left=-ox_,top=-oy_,right=float(tw_)/scale_-ox_,bottom=float(th_)/scale_-oy_; // that part, in card DIPs
        plane_.Margin({base.Left+(left-slot_x),base.Top+(top-slot_y),base.Right+((slot_x+slot_w)-right),base.Bottom+((slot_y+slot_h)-bottom)});
        check_hresult(plane_.as<ILiquidGlassSwapChainPanelNative>()->SetSwapChain(chain_.get()));
        host_.Children().InsertAt(index,plane_); mark[6]=lg_flyout::qms();
        policy_->exclude(); mark[7]=lg_flyout::qms();
        check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64();
        { wchar_t t[200]{}; swprintf_s(t,L"made in steps (ms): shape %.1f, policy %.1f, capture %.1f, glass %.1f, swap chain %.1f, plane %.1f, exclusion %.1f, flush %.1f",mark[1]-mark[0],mark[2]-mark[1],mark[3]-mark[2],mark[4]-mark[3],mark[5]-mark[4],mark[6]-mark[5],mark[7]-mark[6],lg_flyout::qms()-mark[7]); detail(t); }
        wchar_t text[320]{}; swprintf_s(text,L"surface made (%s%s): window %ldx%ld px at %ld,%ld, drawn %ux%u px at %ld,%ld, card %.1f,%.1f %.1fx%.1f, glass %.1f,%.1f %.1fx%.1f radius %.1f",bar_ ? L"menu card" : L"toolbar menu",outside_ ? (bar_ ? L", the plane in its tree's top panel" : L", the plane in the overflow root") : L"",
            win_.right-win_.left,win_.bottom-win_.top,win_.left,win_.top,tw_,th_,rect_.left,rect_.top,ox_,oy_,cw,ch,glass_rect_.left,glass_rect_.top,glass_rect_.width,glass_rect_.height,glass_rect_.radius); detail(text);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    // The first glass frame: the card's acrylic goes, and in the round preset its corner, its
    // stroke's colour and its shadows.
    void show_glass() {
        if(cleared_) return; cleared_=true;
        const MX::Media::SolidColorBrush clear{winrt::Windows::UI::Color{0,0,0,0}};
        auto keep_clear_background=[&](MX::DependencyObject const& at) {
            if(auto b=at.try_as<MX::Controls::Border>()) { if(seen_brush(b.Background())) keep(b,MX::Controls::Border::BackgroundProperty(),[&]{ b.Background(clear); }); }
            else if(auto p=at.try_as<MX::Controls::Panel>()) { if(seen_brush(p.Background())) keep(p,MX::Controls::Panel::BackgroundProperty(),[&]{ p.Background(clear); }); }
            else if(auto c=at.try_as<MX::Controls::Control>()) { if(seen_brush(c.Background())) keep(c,MX::Controls::Control::BackgroundProperty(),[&]{ c.Background(clear); }); }
        };
        auto keep_square=[&](MX::DependencyObject const& at) {
            if(auto b=at.try_as<MX::Controls::Border>()) {
                if(b.CornerRadius().TopLeft!=0) keep(b,MX::Controls::Border::CornerRadiusProperty(),[&]{ b.CornerRadius({0,0,0,0}); });
                if(seen_brush(b.BorderBrush())) keep(b,MX::Controls::Border::BorderBrushProperty(),[&]{ b.BorderBrush(clear); }); }
            else if(auto g=at.try_as<MX::Controls::Grid>()) {
                if(g.CornerRadius().TopLeft!=0) keep(g,MX::Controls::Grid::CornerRadiusProperty(),[&]{ g.CornerRadius({0,0,0,0}); });
                if(seen_brush(g.BorderBrush())) keep(g,MX::Controls::Grid::BorderBrushProperty(),[&]{ g.BorderBrush(clear); }); }
            else if(auto c=at.try_as<MX::Controls::Control>()) {
                if(c.CornerRadius().TopLeft!=0) keep(c,MX::Controls::Control::CornerRadiusProperty(),[&]{ c.CornerRadius({0,0,0,0}); });
                if(seen_brush(c.BorderBrush())) keep(c,MX::Controls::Control::BorderBrushProperty(),[&]{ c.BorderBrush(clear); }); }
        };
        unsigned levels=0;
        if(bar_) {
            // The backdrop root (the system backdrop hangs on it) out of sight; the content roots
            // above it, up to the command bar, without their own fill (and square in the round preset).
            keep(card_,MX::UIElement::OpacityProperty(),[&]{ card_.Opacity(0); });
            MX::DependencyObject at=MX::Media::VisualTreeHelper::GetParent(card_);
            for(;at && levels<6;++levels,at=MX::Media::VisualTreeHelper::GetParent(at)) {
                keep_clear_background(at); if(!classic()) keep_square(at);
                if(at==root_) break;
            }
        } else {
            if(presenter_) keep_clear_background(presenter_);
            keep_clear_background(card_);
            if(!classic()) { if(presenter_) keep_square(presenter_); keep_square(card_); }
        }
        if(!classic()) {
            try { MX::DependencyObject at=card_;
                for(int level=0;level<12 && at;++level,at=MX::Media::VisualTreeHelper::GetParent(at)) if(auto e=at.try_as<MX::UIElement>()) if(auto shadow=e.Shadow()) { shadows_.push_back({e,shadow}); e.Shadow(nullptr); }
            } catch(...) {}
        }
        wchar_t text[160]{}; swprintf_s(text,L"glass shown: %u values kept, %u levels above the card, %u shadows taken",unsigned(kept_.size()),levels,unsigned(shadows_.size())); detail(text);
    }
    enum class Tick { ok, gone, moved };
    Tick tick(lg_runtime::Settings const& config) {
        using lg_live::demand;
        if(!shown(top_) || !card_.IsLoaded()) return Tick::gone;
        RECT now{}; if(!GetWindowRect(top_,&now)) return Tick::gone;
        if(std::abs(now.left-win_.left)>2 || std::abs(now.top-win_.top)>2 || std::abs(now.right-win_.right)>2 || std::abs(now.bottom-win_.bottom)>2) {
            wchar_t text[160]{}; swprintf_s(text,L"window moved: %ld,%ld %ldx%ld -> %ld,%ld %ldx%ld",win_.left,win_.top,win_.right-win_.left,win_.bottom-win_.top,now.left,now.top,now.right-now.left,now.bottom-now.top); detail(text); return Tick::moved; }
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        if(partner_) { try { if(std::abs(float(partner_.ActualWidth())-partner_w_)>0.5F || std::abs(float(partner_.ActualHeight())-partner_h_)>0.5F) { detail(L"the other card resized"); return Tick::moved; } } catch(...) { return Tick::gone; } }
        demand(source_->frozen() || policy_->active(),L"wmenu capture policy changed");
        cache_.poll(); (void)source_->poll();
        if(source_->accepted<=2) return Tick::ok;
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); demand(policy_->restore(),L"wmenu still backdrop could not lift the capture exclusion");
        }
        // Unrolled: the glass grows from the card's rectangle (ease out).
        if(unrolling_) {
            const double t=lg_flyout::qms()-opened_at_;
            double k=t<unroll_ms ? 0.0 : std::min(1.0,(t-unroll_ms)/grow_ms); k=1-(1-k)*(1-k)*(1-k);
            if(k>0) {
                const auto lerp=[k](float a,float b){ return float(a+(b-a)*k); };
                glass_rect_={lerp(inner_.left,full_.left),lerp(inner_.top,full_.top),lerp(inner_.width,full_.width),lerp(inner_.height,full_.height),lerp(inner_.radius,full_.radius)};
                glass_->set_surfaces({glass_rect_},{}); dirty_=true;
                if(k>=1) { unrolling_=false; detail(L"unrolled: grown to the glass's shape"); }
            }
        }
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
        try { if(plane_) { (void)plane_.as<ILiquidGlassSwapChainPanelNative>()->SetSwapChain(nullptr);
                uint32_t index{}; if(host_ && host_.Children().IndexOf(plane_,index)) host_.Children().RemoveAt(index); } } catch(...) { ok=false; }
        try {
            plane_=nullptr; glass_.reset(); chain_=nullptr;
            if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); }
            policy_.reset();
        } catch(...) { ok=false; }
        closed_=true; return ok;
    }
    ~Surface() { close(); }
};

// One menu: a right-click menu (a command bar: its command row and its list, two windows) or a
// toolbar menu (one). The right-click menu's list card runs on under its command row (the row's
// window lies over the list's, the list's card reaching under it: S3, native grabs), so the list's
// window has the glass and the row only loses its acrylic, stroke and shadow, its icons on the
// list's glass as on its acrylic; a command bar with no list has the glass in its row's window.
struct Entry {
    winrt::weak_ref<MX::FrameworkElement> root; bool bar{},tall{};
    std::vector<Kept> hidden; // Opacity 0 until the glass: the menu and its list popup's content
    std::vector<Kept> aside;  // the popup's system backdrop: away while the glass is on, back when it fails or at the end
    std::vector<Kept> row; std::vector<std::pair<MX::UIElement,MX::Media::Shadow>> row_shadows; // the row's, given back at the close
    bool loaded{},gave_up{},revealed{},summarized{},unload_pending{},looked{},waited_chrome{}; double loaded_at{},left_at{},logged_at{};
    // A window is placed, then moved or resized 12-20 ms later (S3): a surface waits for it to hold
    // its place for 15 ms.
    HWND seen_window{}; RECT seen_rect{}; double seen_at{};
    std::vector<std::unique_ptr<Surface>> surfaces; unsigned expected{},restarts{},presents{},ordinal{},waits{}; double glass_ms{-1}; wchar_t const* native_why{};
};
// The menus on one WinUI 3 thread: its styles, its caught menus, their surfaces, one device for them.
struct Host {
    std::vector<std::unique_ptr<Entry>> entries;
    lg_live::w::D3D11Device device; std::unique_ptr<lg_runtime::CaptureItemCache> cache; bool resources{}; ULONGLONG idle_since{};
    MD::DispatcherQueueTimer timer{nullptr}; unsigned interval{};
    lg_style::GlassStyle style{}; uint64_t generation{}; lg_runtime::Settings settings{};
    struct Placed { winrt::Windows::Foundation::IInspectable key; MX::Style ours{nullptr},base{nullptr}; bool own{}; };
    std::vector<Placed> styles; bool styled{};
    struct Wrapped { winrt::weak_ref<MX::Controls::CommandBar> bar; MX::Style ours{nullptr},base{nullptr}; };
    std::vector<Wrapped> wrapped; // command bars whose overflow presenter's style is ours
    std::vector<std::unique_ptr<Surface>> closing; // set aside in an event handler, closed by the tick
    void refresh() { std::lock_guard lock(lg_runtime::SwitcherHost::shared.mutex); auto const& s=lg_runtime::SwitcherHost::shared; style=s.style; generation=s.generation; settings=s.settings; }
};
inline thread_local Host* here{};
inline thread_local bool queued{};
inline std::atomic<unsigned> styled_threads{};
inline void caught(MX::DependencyObject const& object);
inline void ensure_timer();
inline bool modules_as_admitted();

inline MX::DependencyProperty const& property() {
    thread_local MX::DependencyProperty p{nullptr};
    if(!p) p=MX::DependencyProperty::RegisterAttached(winrt::hstring(L"LiquidGlassMenu3"+std::to_wstring(GetCurrentThreadId())),TypeName{L"Boolean",TypeKind::Primitive},
        TypeName{L"Microsoft.UI.Xaml.Controls.Grid",TypeKind::Metadata},
        MX::PropertyMetadata(nullptr,MX::PropertyChangedCallback([](MX::DependencyObject const& object,MX::DependencyPropertyChangedEventArgs const&) { try { caught(object); } catch(...) {} })));
    return p;
}
// A new interval restarts the timer: a tick already due at the idle interval would wait it out.
inline void set_interval(unsigned ms) {
    if(!here || !here->timer || here->interval==ms) return;
    try { here->timer.Stop(); here->timer.Interval(std::chrono::milliseconds(ms)); here->timer.Start(); here->interval=ms; } catch(...) {}
}
inline void tick();
inline bool any_surface() { if(!here) return false; for(auto const& e:here->entries) if(!e->surfaces.empty()) return true; return false; }
inline void hide(Entry& e,MX::UIElement const& element) {
    try { e.hidden.push_back(Kept::of(element,MX::UIElement::OpacityProperty())); element.Opacity(0); } catch(...) {}
}
// Shown: its opacity back (the backdrop stays aside under the glass).
inline void reveal(Entry& e) noexcept { for(auto it=e.hidden.rbegin();it!=e.hidden.rend();++it) it->give_back(); e.hidden.clear(); e.revealed=true; }
// Native again: its opacity and its popup's backdrop back.
inline void restore(Entry& e) noexcept { reveal(e); for(auto it=e.aside.rbegin();it!=e.aside.rend();++it) it->give_back(); e.aside.clear(); }
// The popup a menu is shown in: its logical parents, a few levels up.
inline MX::Controls::Primitives::Popup popup_of(MX::FrameworkElement const& at) {
    MX::FrameworkElement e=at;
    for(int level=0;level<6 && e;++level) { auto p=e.Parent(); if(!p) break; if(auto popup=p.try_as<MX::Controls::Primitives::Popup>()) return popup; e=p.try_as<MX::FrameworkElement>(); }
    return nullptr;
}
inline std::atomic<unsigned> backdrop_logs{};
// A menu's popup may draw the menu's acrylic as its own system backdrop, behind the menu and apart
// from it. On 2026-11-24 this left a bare white submenu card visible at Opacity 0 until the glass
// appeared. Set the system backdrop aside with the menu's hidden values.
inline void hide_backdrop(Entry& e,MX::FrameworkElement const& root) {
    try {
        auto popup=popup_of(root); if(!popup) { if(backdrop_logs<6) { ++backdrop_logs; note(L"menu's popup not found"); } return; }
        auto backdrop=popup.SystemBackdrop();
        if(backdrop_logs<10) { ++backdrop_logs; note(std::wstring(L"menu's popup: system backdrop ")+(backdrop ? std::wstring(winrt::get_class_name(backdrop))+L", set aside" : std::wstring(L"none"))); }
        if(!backdrop) return;
        // Set again by the flyout at an opening: the value first kept stays the one given back.
        bool kept=false; for(auto const& k:e.aside) kept=kept || k.owner==popup;
        if(!kept) e.aside.push_back(Kept::of(popup,MX::Controls::Primitives::Popup::SystemBackdropProperty()));
        popup.SystemBackdrop(nullptr);
    } catch(...) { fault(L"popup backdrop"); }
}
// The command row over the list's glass: its acrylic (the backdrop root) out of sight, and the
// content roots above it, up to the command bar, without fill, stroke or shadow.
inline void clear_row(Entry& e,MX::FrameworkElement const& row,MX::FrameworkElement const& root) {
    if(!e.row.empty()) return;
    const MX::Media::SolidColorBrush clear{winrt::Windows::UI::Color{0,0,0,0}};
    auto keep=[&](MX::DependencyObject const& owner,MX::DependencyProperty const& p,auto&& set) { e.row.push_back(Kept::of(owner,p)); set(); };
    keep(row,MX::UIElement::OpacityProperty(),[&]{ row.Opacity(0); });
    MX::DependencyObject at=MX::Media::VisualTreeHelper::GetParent(row);
    for(int level=0;at && level<6;++level,at=MX::Media::VisualTreeHelper::GetParent(at)) {
        if(auto b=at.try_as<MX::Controls::Border>()) { if(seen_brush(b.Background())) keep(b,MX::Controls::Border::BackgroundProperty(),[&]{ b.Background(clear); }); if(seen_brush(b.BorderBrush())) keep(b,MX::Controls::Border::BorderBrushProperty(),[&]{ b.BorderBrush(clear); }); }
        else if(auto g=at.try_as<MX::Controls::Grid>()) { if(seen_brush(g.Background())) keep(g,MX::Controls::Panel::BackgroundProperty(),[&]{ g.Background(clear); }); if(seen_brush(g.BorderBrush())) keep(g,MX::Controls::Grid::BorderBrushProperty(),[&]{ g.BorderBrush(clear); }); }
        else if(auto c=at.try_as<MX::Controls::Control>()) { if(seen_brush(c.Background())) keep(c,MX::Controls::Control::BackgroundProperty(),[&]{ c.Background(clear); }); if(seen_brush(c.BorderBrush())) keep(c,MX::Controls::Control::BorderBrushProperty(),[&]{ c.BorderBrush(clear); }); }
        if(at==root) break;
    }
    try { MX::DependencyObject s=row; for(int level=0;level<12 && s;++level,s=MX::Media::VisualTreeHelper::GetParent(s)) if(auto u=s.try_as<MX::UIElement>()) if(auto shadow=u.Shadow()) { e.row_shadows.push_back({u,shadow}); u.Shadow(nullptr); } } catch(...) {}
}
inline void give_back_row(Entry& e) noexcept {
    for(auto it=e.row.rbegin();it!=e.row.rend();++it) it->give_back(); e.row.clear();
    for(auto it=e.row_shadows.rbegin();it!=e.row_shadows.rend();++it) { try { if(!it->first.Shadow()) it->first.Shadow(it->second); } catch(...) {} } e.row_shadows.clear();
}
inline void trim() noexcept {
    try { if(!here || !here->device.ready()) return; winrt::com_ptr<IDXGIDevice3> dxgi;
        if(SUCCEEDED(here->device.device()->QueryInterface(__uuidof(IDXGIDevice3),dxgi.put_void()))) { here->device.context()->ClearState(); here->device.context()->Flush(); dxgi->Trim(); } } catch(...) {}
}
// keep_hidden: a closed menu stays hidden while closed. A submenu's presenter shown again draws its
// popup's first frame before its Loaded event, which caused a white flash on opening (2026-11-24).
// It must already be hidden then; it shows with its next glass, natively when
// that glass fails, and as it was at the session's end.
inline void finish(Entry& e,wchar_t const* why,bool keep_hidden=false) noexcept {
    for(auto& s:e.surfaces) if(s) { e.presents+=s->presents; (void)s->close(); }
    if(!e.surfaces.empty()) { wchar_t text[120]{}; swprintf_s(text,L"surfaces closed (%s), %u",why,unsigned(e.surfaces.size())); detail(text); e.surfaces.clear(); trim(); }
    give_back_row(e); if(!keep_hidden) restore(e); else e.revealed=false;
    if(here && !any_surface()) here->idle_since=GetTickCount64();
}
inline void summarize(Entry& e) noexcept {
    if(e.summarized || !e.ordinal) return; e.summarized=true;
    if(summaries>=3000) return; ++summaries;
    try { wchar_t text[220]{};
        if(e.glass_ms>=0) swprintf_s(text,L"wmenu opening %u (%s): glass %.1f ms after it was loaded, presents %u, rebuilds %u\n",e.ordinal,e.bar ? L"right-click" : L"toolbar",e.glass_ms,e.presents,e.restarts);
        else swprintf_s(text,L"wmenu opening %u (%s): native (%s), presents %u\n",e.ordinal,e.bar ? L"right-click" : L"toolbar",e.native_why ? e.native_why : L"no glass",e.presents);
        lg_flyout::log(text); } catch(...) {}
}
inline Entry* find(MX::FrameworkElement const& root) { if(!here) return nullptr; for(auto& e:here->entries) if(e->root.get()==root) return e.get(); return nullptr; }
inline void ensure_device() {
    if(lg_live::device_stale(here->device,any_surface())) { const bool kept=here->device.ready(); here->cache.reset(); here->device.shutdown(); lg_live::demand(here->device.initialize(true),L"wmenu D3D device"); if(kept) note(L"D3D device made again: the kept one was removed or its adapters stale (a display change)"); }
    if(!here->cache) here->cache=std::make_unique<lg_runtime::CaptureItemCache>();
    here->resources=true;
}
inline void release_devices() noexcept {
    if(!here || !here->resources || any_surface()) return;
    try { if(here->cache) here->cache->release(); } catch(...) {}
    here->cache.reset(); try { here->device.shutdown(); } catch(...) {} here->resources=false;
}
// A loaded menu's glass card: the list's backdrop root (with the command row's, which loses its
// acrylic), the row's when the list does not open (150 ms), or a toolbar menu's template root (a
// Border, or the overflow presenter's Grid). waiting: a command bar whose list has not opened yet.
struct Cards { MX::FrameworkElement glass{nullptr},row{nullptr}; bool waiting{}; };
inline Cards cards(Entry const& e,MX::FrameworkElement const& root,double now) {
    Cards c;
    if(!e.bar) { if(MX::Media::VisualTreeHelper::GetChildrenCount(root)>0) c.glass=MX::Media::VisualTreeHelper::GetChild(root,0).try_as<MX::FrameworkElement>(); return c; }
    auto primary=find_named(root,L"PrimaryItemsSystemBackdropRoot");
    auto popup=find_named(root,L"OverflowPopup").try_as<MX::Controls::Primitives::Popup>();
    if(popup && popup.IsOpen()) if(auto child=popup.Child()) if(auto overflow=find_named(child,L"OverflowPopupSystemBackdropRoot")) { c.glass=overflow; c.row=primary; return c; }
    if(popup && now-e.loaded_at<150) { c.waiting=true; return c; }
    c.glass=primary; return c;
}
// Why a card's window is not found yet, for the first openings' notes.
inline std::wstring windows_seen(MX::FrameworkElement const& card) {
    wchar_t row[120]{}; swprintf_s(row,L"card %.1fx%.1f%s; windows:",card.ActualWidth(),card.ActualHeight(),card.IsLoaded() ? L"" : L" (not loaded)"); std::wstring out=row;
    for(HWND x:thread_windows(popup_class)) { RECT r{}; GetWindowRect(x,&r); DWORD cloaked{}; DwmGetWindowAttribute(x,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
        swprintf_s(row,L" %ldx%ld%s%s",r.right-r.left,r.bottom-r.top,IsWindowVisible(x) ? L"" : L" hidden",cloaked ? L" cloaked" : L""); out+=row; }
    return out;
}
// A card's window: a popup window of this thread, shown, not taken, the card's size and at most 60 px
// more each way (the shadow room, the same in both). The card's place in it: centred across; down,
// from the root's origin on the screen (a menu's own island at the screen's origin, or a File
// Explorer window's island, found by its left edge), else as the shadow room's share above (3 of 26).
struct Found { HWND window; float x,y; bool measured; };
// tall: "More options" (the overflow presenter), whose window keeps a padding strip below the card
// (#WindowedPopupPadding: 239x360 px around a card of 213x274 px, S3): more room below than across.
inline std::optional<Found> window_for(MX::FrameworkElement const& card,bool tall=false) {
    const double w=card.ActualWidth(),h=card.ActualHeight(); if(w<16 || h<16) return std::nullopt;
    const auto p=card.TransformToVisual(nullptr).TransformPoint({0,0});
    for(HWND x:thread_windows(popup_class)) {
        if(!shown(x)) continue;
        bool taken=false; if(here) for(auto const& e:here->entries) for(auto const& s:e->surfaces) taken=taken || (s && s->top()==x); if(taken) continue;
        RECT r{}; if(!GetWindowRect(x,&r)) continue; const double s=double(GetDpiForWindow(x))/96; if(s<=0) continue;
        const double dw=double(r.right-r.left)-w*s,dh=double(r.bottom-r.top)-h*s;
        if(dw<-2 || dw>60 || dh<-2 || dh>(tall ? 160 : 60) || (!tall && std::abs(dw-dh)>4)) continue;
        const double room_x=std::max(0.0,dw/2),origin_x=double(r.left)+room_x-p.X*s;
        std::optional<double> origin_y; if(std::abs(origin_x)<=2) origin_y=0.0;
        else for(HWND i:thread_islands()) { RECT ir{}; if(GetWindowRect(i,&ir) && std::abs(double(ir.left)-origin_x)<=2) { origin_y=double(ir.top); break; } }
        double y=dh*3/26; bool measured=false;
        if(origin_y) { const double m=*origin_y+p.Y*s-double(r.top); if(m>=-1 && m<=dh+1) { y=std::max(0.0,m); measured=true; } }
        return Found{x,float(room_x/s),float(y/s),measured};
    }
    return std::nullopt;
}
// Diagnostic (2026-11-26: after a Windows theme switch File Explorer's right-click menus
// showed a native fill with their glass): the theme is read once a second on the taskbar's thread;
// after a switch, the next six menus with glass write down, 300 ms after their glass, every fill still
// drawn in their trees and their popups' system backdrops.
inline std::atomic<unsigned> look_budget{};
inline std::wstring brush_text(MX::Media::Brush const& b) {
    if(auto sc=b.try_as<MX::Media::SolidColorBrush>()) { const auto c=sc.Color(); wchar_t t[48]{}; swprintf_s(t,L"#%02X%02X%02X%02X x%.2f",c.A,c.R,c.G,c.B,b.Opacity()); return t; }
    return std::wstring(winrt::get_class_name(b));
}
inline void look(Entry const& e,MX::FrameworkElement const& root) noexcept {
    try {
        wchar_t head[120]{}; swprintf_s(head,L"look of opening %u (%s), after a theme switch:",e.ordinal,e.bar ? L"right-click" : L"toolbar"); note(head);
        if(auto popup=popup_of(root)) note(std::wstring(L"  its popup: backdrop ")+(popup.SystemBackdrop() ? std::wstring(winrt::get_class_name(popup.SystemBackdrop())) : L"none"));
        std::vector<MX::DependencyObject> stack{root}; unsigned seen=0,told=0;
        while(!stack.empty() && seen<800 && told<28) {
            auto at=stack.back(); stack.pop_back(); ++seen;
            auto u=at.try_as<MX::UIElement>(); if(u && (u.Visibility()!=MX::Visibility::Visible || u.Opacity()<=0.01)) continue;
            MX::Media::Brush b{nullptr};
            if(auto x=at.try_as<MX::Controls::Border>()) b=x.Background(); else if(auto x=at.try_as<MX::Controls::Panel>()) b=x.Background();
            else if(auto x=at.try_as<MX::Controls::Control>()) b=x.Background();
            if(seen_brush(b)) { ++told; auto fe=at.try_as<MX::FrameworkElement>();
                wchar_t box[64]{}; if(fe) swprintf_s(box,L" %.1fx%.1f",fe.ActualWidth(),fe.ActualHeight());
                note(L"  fill "+std::wstring(winrt::get_class_name(at))+(fe && !fe.Name().empty() ? L" #"+std::wstring(fe.Name()) : L"")+box+L": "+brush_text(b)); }
            if(auto popup=at.try_as<MX::Controls::Primitives::Popup>()) {
                if(auto sb=popup.SystemBackdrop()) { ++told; note(L"  popup #"+std::wstring(popup.Name())+L": backdrop "+std::wstring(winrt::get_class_name(sb))); }
                if(popup.IsOpen()) if(auto c=popup.Child()) stack.push_back(c);
            }
            const int32_t n=MX::Media::VisualTreeHelper::GetChildrenCount(at); for(int32_t i=n-1;i>=0;--i) stack.push_back(MX::Media::VisualTreeHelper::GetChild(at,i));
        }
    } catch(...) { note(L"  look failed"); }
}
inline void begin(Entry& e) {
    e.loaded=true; e.loaded_at=lg_flyout::qms(); e.gave_up=false; e.revealed=false; e.restarts=0; e.presents=0; e.glass_ms=-1; e.native_why=nullptr; e.summarized=false; e.looked=false; e.waited_chrome=false; hold_chrome();
    e.ordinal=++openings; quiet=e.ordinal>12;
}
inline bool has_surface(Entry const& e,MX::FrameworkElement const& card) { for(auto const& s:e.surfaces) if(s && s->card()==card) return true; return false; }
inline std::atomic<unsigned> row_logs{};
// Whether the command row's card lies over the list's (at least half its height): a folder's
// background menu, whose list card runs on under the row (S3); not an item's menu, whose row sits
// above the list, the two windows meeting in the row's shadow room. On 2026-11-24 its tool
// buttons appeared transparent when the row's acrylic was removed.
inline bool row_over(Entry const& e,MX::FrameworkElement const& row,MX::FrameworkElement const& list) {
    const auto r=row.TransformToVisual(nullptr).TransformPoint({0,0}),l=list.TransformToVisual(nullptr).TransformPoint({0,0});
    const double rh=row.ActualHeight(),top=std::max<double>(r.Y,l.Y),bottom=std::min<double>(r.Y+rh,l.Y+list.ActualHeight()),overlap=std::max(0.0,bottom-top);
    const bool over=rh>0 && overlap>=rh/2;
    if(e.ordinal<=12 && !e.revealed && e.surfaces.empty() && row_logs<24) { ++row_logs; wchar_t text[160]{}; swprintf_s(text,L"command row over the list: %s (%.1f of its %.1f DIP; row at %.1f, list at %.1f)",over ? L"yes" : L"no",overlap,rh,r.Y,l.Y); note(text); }
    return over;
}
// On 2026-11-28, WinUI 3 apps (Paint, Photos, File Explorer's command bar) took no pointer input,
// not even a hover, in a box of the screen where File Explorer's menus had been. Two of the menus'
// windows were left there hidden (388x193 and 208x194 px), where closed ones are otherwise parked off
// the screen, and switching this family off (their windows destroyed) freed the box. A menu window
// of this thread hidden on the screen for 500 ms while none of its menus is open is parked off the
// screen (32000 px up and left); one shown again while still parked is put back.
struct Parked { HWND window; LONG x,y; };
inline thread_local std::vector<std::pair<HWND,double>> hidden_since;
inline thread_local std::vector<Parked> parked;
inline std::atomic<unsigned> parks_told{};
inline void park_hidden(double now,bool any_open) noexcept {
    try {
        for(auto it=parked.begin();it!=parked.end();) {
            RECT r{}; if(!IsWindow(it->window) || !GetWindowRect(it->window,&r) || r.left>-16000) { it=parked.erase(it); continue; }
            if(IsWindowVisible(it->window)) { const BOOL ok=SetWindowPos(it->window,nullptr,it->x,it->y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
                if(parks_told<40) { ++parks_told; note(ok ? L"a parked menu window was shown again off the screen: put back" : L"a parked menu window shown again could not be put back"); }
                // Kept when it could not be put back, to try again (code review T2, 2026-12-03).
                if(ok) { it=parked.erase(it); continue; } }
            ++it;
        }
        std::vector<std::pair<HWND,double>> next;
        for(HWND x:thread_windows(popup_class)) {
            if(IsWindowVisible(x)) continue;
            RECT r{}; if(!GetWindowRect(x,&r) || r.right<=r.left || !MonitorFromRect(&r,MONITOR_DEFAULTTONULL)) continue;
            double since=now; for(auto const& h:hidden_since) if(h.first==x) since=h.second;
            if(!any_open && now-since>=500) {
                const BOOL ok=SetWindowPos(x,nullptr,r.left-32000,r.top-32000,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
                if(ok) parked.push_back({x,r.left,r.top});
                if(parks_told<40) { ++parks_told; wchar_t text[160]{}; swprintf_s(text,L"a closed menu window was left hidden on the screen at %ld,%ld %ldx%ld: %s",r.left,r.top,r.right-r.left,r.bottom-r.top,ok ? L"parked off the screen" : L"parking failed"); note(text); }
                continue;
            }
            next.push_back({x,since});
        }
        hidden_since.swap(next);
    } catch(...) {}
}
// This thread's parked windows put back where they were (code review T2, 2026-12-03): once the family stops (its
// menus given back), park_hidden no longer runs, and a window left off the screen could open there natively.
inline void unpark_all() noexcept {
    try {
        for(auto const& p:parked) { RECT r{}; if(IsWindow(p.window) && GetWindowRect(p.window,&r) && r.left<=-16000)
            SetWindowPos(p.window,nullptr,p.x,p.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER); }
        parked.clear(); hidden_since.clear();
    } catch(...) {}
}
inline thread_local bool ticking{};
inline void make_room() {
    if(!here || ticking) return; // a tick walks the entries (a capture call inside it can pump messages)
    here->entries.erase(std::remove_if(here->entries.begin(),here->entries.end(),[](auto const& e){ return !e->root.get() && e->surfaces.empty(); }),here->entries.end());
    while(here->entries.size()>=8) {
        auto oldest=here->entries.end();
        for(auto it=here->entries.begin();it!=here->entries.end();++it) { auto const& e=**it; if(e.loaded || !e.surfaces.empty()) continue; if(oldest==here->entries.end() || e.left_at<(*oldest)->left_at) oldest=it; }
        if(oldest==here->entries.end()) return;
        restore(**oldest); here->entries.erase(oldest);
    }
}
// A command bar's overflow presenter style wrapped (once): based on its own, with our property.
inline void wrap(MX::Controls::CommandBar const& bar) noexcept {
    try {
        if(!here) return;
        for(auto const& w:here->wrapped) if(w.bar.get()==bar) return;
        auto base=bar.CommandBarOverflowPresenterStyle(); if(!base) return; // none: the implicit style reaches its presenter
        MX::Style ours(TypeName{overflow_presenter_type,TypeKind::Metadata}); ours.BasedOn(base); ours.Setters().Append(MX::Setter(property(),winrt::box_value(true)));
        bar.CommandBarOverflowPresenterStyle(ours); here->wrapped.push_back({winrt::make_weak(bar),ours,base});
        if(here->wrapped.size()<=6) note(L"command bar "+std::wstring(bar.Name())+L": its overflow presenter's style wrapped");
    } catch(...) { fault(L"wrap"); }
}
// The command bars of a XAML root (a File Explorer window's chrome), for windows whose bars were made
// before this thread's styles.
inline void wrap_all(MX::XamlRoot const& xr) noexcept {
    try {
        if(!xr) return; auto content=xr.Content(); if(!content) return;
        std::vector<MX::DependencyObject> stack{content}; unsigned seen=0;
        while(!stack.empty() && seen<4000) { auto at=stack.back(); stack.pop_back(); ++seen;
            if(auto bar=at.try_as<MX::Controls::CommandBar>(); bar && winrt::get_class_name(bar)==command_bar_plain_type) { wrap(bar); if(auto seen=chrome_seen.load()) seen(bar); continue; }
            const int32_t n=MX::Media::VisualTreeHelper::GetChildrenCount(at); for(int32_t i=0;i<n;++i) stack.push_back(MX::Media::VisualTreeHelper::GetChild(at,i)); }
    } catch(...) {}
}
// The style's callback, inside the making of a menu on this thread: hidden, nothing more. A command
// bar has its overflow presenter's style wrapped once it is loaded.
inline void caught(MX::DependencyObject const& object) {
    if(!here || !placing()) return;
    auto root=object.try_as<MX::FrameworkElement>(); if(!root || root.IsLoaded() || find(root)) return;
    const std::wstring_view type=winrt::get_class_name(root);
    if(type==command_bar_plain_type) {
        auto bar=root.as<MX::Controls::CommandBar>(); auto weak=winrt::make_weak(bar); auto token=std::make_shared<winrt::event_token>();
        *token=bar.Loaded([weak,token](auto const&,auto const&) { if(auto b=weak.get()) { try { b.Loaded(*token); } catch(...) {} if(allowed && faults<fault_limit) wrap(b); if(auto seen=chrome_seen.load()) seen(b); } });
        return;
    }
    if(!allowed || faults>=fault_limit) return;
    const bool bar=type==command_bar_type;
    make_room(); if(here->entries.size()>=8) { note(L"menu not caught: 8 menus held"); return; }
    auto e=std::make_unique<Entry>(); e->root=winrt::make_weak(root); e->bar=bar; e->tall=type==overflow_presenter_type; e->left_at=lg_flyout::qms();
    hide(*e,root);
    auto weak=winrt::make_weak(root);
    root.Loaded([weak](auto const&,auto const&) { try { if(!here) return; auto r=weak.get(); if(!r) return; auto* x=find(r); if(!x) return;
        // A submenu's presenter is shown again and again. The native background flashed when it opened
        // on 2026-11-24. Hide it again at each loading, as with Win+X.
        const bool again=x->ordinal!=0;
        // Loaded again before the tick closed its last opening: that opening's surfaces are set aside
        // for the tick (no capture call here), and the menu stays hidden.
        if(x->unload_pending && !ticking) { x->unload_pending=false; for(auto& s:x->surfaces) if(s) { x->presents+=s->presents; here->closing.push_back(std::move(s)); } x->surfaces.clear(); give_back_row(*x); summarize(*x); }
        if(allowed && x->hidden.empty()) hide(*x,r);
        if(allowed && !x->bar) hide_backdrop(*x,r);
        begin(*x);
        if(!x->bar && !again) wrap_all(r.XamlRoot()); // a toolbar menu: its window's command bars
        if(again && x->ordinal<=16) note(L"menu loaded again: hidden until its glass");
        // The list is another popup's tree: hidden too, before it opens.
        if(x->bar) if(auto popup=find_named(r,L"OverflowPopup").try_as<MX::Controls::Primitives::Popup>()) if(auto child=popup.Child().try_as<MX::UIElement>(); child && child.Opacity()!=0) hide(*x,child);
        set_interval(lg_runtime::dispatch_interval_ms);
        MD::DispatcherQueue::GetForCurrentThread().TryEnqueue(MD::DispatcherQueuePriority::High,[]{ try { tick(); } catch(...) { fault(L"first tick"); } }); } catch(...) { fault(L"loaded"); } });
    // Nothing here calls into a capture: a capture's close waits on another process with this
    // thread's messages pumped, and a capture call made from a message handled inside that wait
    // waits for the lock the outer call holds (S3: a File Explorer window hung so, twice, while its
    // submenus opened and closed fast). The tick closes the surfaces, one tick at a time.
    // A closed menu is hidden again at once (its presenter, shown again, draws a frame before its
    // Loaded event), its popup's backdrop still aside.
    root.Unloaded([weak](auto const&,auto const&) { try { if(!here) return; auto r=weak.get(); if(!r) return;
        if(auto* x=find(r)) { x->unload_pending=true; x->loaded=false; x->left_at=lg_flyout::qms();
            if(allowed && !x->gave_up && x->hidden.empty()) hide(*x,r);
            set_interval(lg_runtime::dispatch_interval_ms); } } catch(...) {} });
    here->entries.push_back(std::move(e));
    ensure_timer();
}
// This thread's menus given back, and its command bars' overflow presenters' styles; the styles stay.
inline void drop_menus() noexcept {
    if(!here) return;
    if(!here->entries.empty() || !here->wrapped.empty()) note(L"menus given back; the styles stay for File Explorer's windows");
    for(auto& e:here->entries) { finish(*e,L"session"); summarize(*e); }
    here->entries.clear();
    unpark_all();
    for(auto& w:here->wrapped) { try { if(auto bar=w.bar.get(); bar && bar.CommandBarOverflowPresenterStyle()==w.ours) bar.CommandBarOverflowPresenterStyle(w.base); } catch(...) {} }
    here->wrapped.clear();
    release_devices();
}
// This thread's styles out of its resources (the thread's own back), and its menus given back.
inline void unstyle() noexcept {
    if(!here) return;
    drop_menus();
    if(here->styled) {
        try { auto resources=MX::Application::Current().Resources();
            for(auto& p:here->styles) if(resources.HasKey(p.key) && resources.Lookup(p.key)==p.ours) { if(p.own && p.base) resources.Insert(p.key,p.base); else resources.Remove(p.key); }
            note(L"styles removed"); } catch(...) { fault(L"unstyle"); }
        here->styles.clear(); here->styled=false; --styled_threads;
    }
    release_devices(); queued=false;
}
inline void tick() {
    // Making a surface starts a capture, which can pump this thread's messages and run the timer
    // again inside it; that inner tick would wait for the policies' lock the outer one holds (S3:
    // a File Explorer window hung so). One tick at a time on a thread.
    if(!here || ticking) return;
    ticking=true; struct Done { ~Done() { ticking=false; } } done;
    here->refresh(); lg_flyout::style_override=&here->style; lg_flyout::generation_override=&here->generation;
    if(!here->closing.empty()) { for(auto& s:here->closing) if(s) (void)s->close(); here->closing.clear(); trim(); }
    if(!allowed || faults>=fault_limit) { if(placing()) drop_menus(); else unstyle(); set_interval(500); return; }
    const double now=lg_flyout::qms(); bool active=false;
    // A snapshot: a menu caught inside a capture call of this tick is added, never removed, meanwhile.
    std::vector<Entry*> walk; walk.reserve(here->entries.size()); for(auto& owned:here->entries) walk.push_back(owned.get());
    for(Entry* owned:walk) {
        auto& e=*owned; auto root=e.root.get();
        if(e.unload_pending) { e.unload_pending=false; finish(e,L"unloaded",allowed && !e.hidden.empty()); summarize(e); active=true; if(!e.loaded) continue; }
        if(!root) { finish(e,L"gone"); continue; }
        if(!e.loaded || e.gave_up) continue;
        active=true; hold_chrome();
        try {
            if(lg_surfaces::fault_test(lg_surfaces::context_menus)) throw winrt::hresult_error(E_FAIL,L"fault test");
            // The glass card and its window: one surface (a command bar waits up to 150 ms for its list),
            // and one more for the command row when its card does not lie over the list's.
            const auto c=cards(e,root,now);
            const bool row_alone=c.row && c.glass && !row_over(e,c.row,c.glass);
            e.expected=row_alone ? 2 : 1;
            MX::FrameworkElement next{nullptr};
            if(!c.waiting && c.glass) { if(!has_surface(e,c.glass)) next=c.glass; else if(row_alone && !has_surface(e,c.row)) next=c.row; }
            if(next) {
                const bool tall=e.tall && next==c.glass;
                std::optional<Found> found; if(next.IsLoaded()) found=window_for(next,tall);
                if(found) { RECT r{}; GetWindowRect(found->window,&r);
                    if(found->window!=e.seen_window || !EqualRect(&r,&e.seen_rect)) { e.seen_window=found->window; e.seen_rect=r; e.seen_at=now; }
                    if(now-e.seen_at<15) continue; }
                if(!found) {
                    if(e.ordinal<=8 && now-e.logged_at>=25 && e.waits<12) { ++e.waits; e.logged_at=now; wchar_t row[60]{}; swprintf_s(row,L"waiting %.0f ms after loading: ",now-e.loaded_at); detail(row+windows_seen(next)); }
                } else if(!here->settings.enabled || !here->settings.capture_consent || !here->settings.valid()) { e.native_why=L"glass off"; e.gave_up=true; finish(e,L"off"); }
                else if(!chrome_clear()) { if(!e.waited_chrome) { e.waited_chrome=true; detail(L"waiting for the window's chrome glass to go still"); } }
                else {
                    std::shared_ptr<lg_runtime::CapturePolicy> lease;
                    { std::lock_guard hold(lg_runtime::SwitcherHost::shared.policies_mutex);
                      if(auto* policies=lg_runtime::SwitcherHost::shared.policies) lease=policies->acquire(found->window); }
                    if(!lease) { e.native_why=L"no session"; e.gave_up=true; finish(e,L"no session"); }
                    else {
                        ensure_device();
                        const auto began=lg_flyout::qms();
                        e.surfaces.push_back(std::make_unique<Surface>(root,next,e.bar,found->window,found->x,found->y,here->device,*here->cache,std::move(lease),tall ? e.loaded_at : -1.0,!row_alone,row_alone ? (next==c.glass ? c.row : c.glass) : MX::FrameworkElement{nullptr}));
                        wchar_t row[220]{}; swprintf_s(row,L"surface started in %.1f ms, %.1f ms after loading; card %.1f,%.1f in its window (%s)%s",lg_flyout::qms()-began,lg_flyout::qms()-e.loaded_at,found->x,found->y,found->measured ? L"measured" : L"assumed",
                            next==c.row ? L"; the command row's own glass" : row_alone ? L"; the command row gets its own" : c.row ? L"; the command row on the list's glass" : L"");
                        detail(row);
                    }
                }
            }
            if(e.gave_up) continue;
            for(size_t i=0;i<e.surfaces.size();++i) {
                auto& s=e.surfaces[i]; if(!s) continue;
                const auto result=s->tick(here->settings);
                if(result==Surface::Tick::gone) { finish(e,L"gone"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"gone before its glass"; break; }
                if(result==Surface::Tick::moved) { e.presents+=s->presents; (void)s->close(); e.surfaces.erase(e.surfaces.begin()+ptrdiff_t(i)); --i;
                    if(++e.restarts>5) { note(L"moved too often: native"); finish(e,L"moved"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"moved too often"; break; } }
            }
            if(e.gave_up) continue;
            // An item's menu: one radius for both windows' glass.
            if(row_alone) { float r=-1; for(auto const& s:e.surfaces) if(s && s->merged_shape()) r=r<0 ? s->radius() : std::min(r,s->radius());
                if(r>=0) for(auto& s:e.surfaces) if(s && s->merged_shape()) s->set_radius(r); }
            // Shown with the first glass frame (the command row, if any, loses its acrylic then).
            bool all=!e.surfaces.empty() && e.surfaces.size()>=e.expected; for(auto const& s:e.surfaces) all=all && s && s->presents>0;
            if(!e.revealed && all) { if(c.row && !row_alone) clear_row(e,c.row,root); reveal(e); e.glass_ms=now-e.loaded_at;
                wchar_t row[120]{}; swprintf_s(row,L"glass shown %.1f ms after loading%s",e.glass_ms,row_alone ? L", the command row on its own glass" : c.row ? L", with the command row" : L""); detail(row); }
            if(e.revealed && !e.looked && e.glass_ms>=0 && now-e.loaded_at-e.glass_ms>=300 && look_budget.load()>0) { e.looked=true; --look_budget; look(e,root); }
            if(!e.revealed && now-e.loaded_at>=400) { note(L"no glass in 400 ms: native"); e.native_why=L"no glass in 400 ms"; finish(e,L"late"); e.gave_up=true; }
        } catch(...) { fault(L"tick"); finish(e,L"fault"); e.gave_up=true; if(e.glass_ms<0) e.native_why=L"fault"; }
    }
    { bool open=false; for(auto const& e:here->entries) open=open || e->loaded; park_hidden(now,open); }
    if(!active) { set_interval(250); if(here->resources && !any_surface() && GetTickCount64()-here->idle_since>=5000) release_devices(); }
}
inline void ensure_timer() {
    if(!here || here->timer) return;
    // (defined after tick, which it starts)
    try { here->timer=MD::DispatcherQueue::GetForCurrentThread().CreateTimer(); here->interval=0; set_interval(250);
        here->timer.Tick([](auto const&,auto const&) { try { tick(); } catch(...) { fault(L"timer"); } }); here->timer.Start(); } catch(...) { fault(L"timer start"); }
}
// On a WinUI 3 thread, from its DispatcherQueue: the two styles in this thread's application
// resources (based on the thread's own; nothing placed over a value that is not a style).
inline void prepare() noexcept {
    if(!placing()) { queued=false; return; }
    try {
        if(!here) here=new Host{};
        if(here->styled) return;
        if(!modules_as_admitted()) { note(L"styles not placed: a pinned module loaded from another place"); return; }
        auto app=MX::Application::Current(); if(!app) { note(L"styles not placed: no WinUI 3 application on this thread"); return; }
        auto resources=app.Resources();
        for(auto type:{command_bar_type,menu_presenter_type,overflow_presenter_type,command_bar_plain_type}) {
            const TypeName name{type,TypeKind::Metadata}; auto key=winrt::box_value(name);
            const bool own=resources.HasKey(key); MX::Style base{nullptr}; try { if(own) base=resources.Lookup(key).try_as<MX::Style>(); } catch(...) {}
            if(own && !base) { note(std::wstring(L"style not placed for ")+type+L": its resource here is not a style"); continue; }
            MX::Style ours(name); if(base) ours.BasedOn(base); ours.Setters().Append(MX::Setter(property(),winrt::box_value(true)));
            resources.Insert(key,ours); here->styles.push_back({key,ours,base,own});
        }
        here->styled=!here->styles.empty(); if(here->styled) ++styled_threads;
        wchar_t row[160]{}; swprintf_s(row,L"styles placed on this thread (%u), %u WinUI 3 threads styled",unsigned(here->styles.size()),styled_threads.load()); note(row);
        ensure_timer();
    } catch(...) { fault(L"styles"); }
}
// In context, on the thread that makes a window in Explorer: a class check and, on a WinUI 3
// thread not yet styled, one queued call.
inline void CALLBACK on_event(HWINEVENTHOOK,DWORD,HWND w,LONG object,LONG child,DWORD,DWORD) noexcept {
    try {
        if(queued || object!=OBJID_WINDOW || child!=CHILDID_SELF || !w || !placing()) return;
        wchar_t cls[64]{}; if(!GetClassNameW(w,cls,64)) return;
        if(wcscmp(cls,island_class)!=0 && wcscmp(cls,popup_class)!=0 && wcscmp(cls,L"XamlExplorerHostIslandWindow_WASDK")!=0) return;
        auto queue=MD::DispatcherQueue::GetForCurrentThread(); if(!queue) return;
        queued=true;
        queue.TryEnqueue(MD::DispatcherQueuePriority::High,[]{ prepare(); });
    } catch(...) {}
}
// WinUI 3's modules this family was built on (read 2026-11-24): the Windows App Runtime's
// Microsoft.UI.Xaml.dll and Microsoft.UI.Xaml.Controls.dll, and File Explorer's
// FileExplorerExtensions.dll (it makes the menus). Pinned in explorer_surfaces.hpp; here the place
// Explorer loaded WinUI 3's Microsoft.UI.Xaml.dll from is checked on the thread before its styles.
inline bool modules_as_admitted() {
    wchar_t want[MAX_PATH]{}; const UINT n=GetWindowsDirectoryW(want,MAX_PATH); if(!n || n>=MAX_PATH) return false;
    const std::wstring folder=lg_runtime::lower(std::wstring(want,n)+L"\\SystemApps\\Microsoft.WindowsAppRuntime.CBS_8wekyb3d8bbwe\\");
    // WinUI 3's own Microsoft.UI.Xaml.dll is loaded beside WinUI 2.8's of the same name: each module
    // of that name not in WinUI 2.8's folder, and Microsoft.UI.Xaml.Controls.dll, must be in the
    // Windows App Runtime's folder.
    HMODULE modules[1024]; DWORD needed{};
    if(!K32EnumProcessModules(GetCurrentProcess(),modules,sizeof(modules),&needed)) return false;
    bool seen=false;
    for(DWORD i=0;i<needed/sizeof(HMODULE) && i<1024;++i) {
        wchar_t path[MAX_PATH]{}; const DWORD len=GetModuleFileNameW(modules[i],path,MAX_PATH); if(!len || len>=MAX_PATH) continue;
        const auto lowered=lg_runtime::lower(std::wstring(path,len));
        if(lowered.ends_with(L"\\microsoft.ui.xaml.controls.dll") || (lowered.ends_with(L"\\microsoft.ui.xaml.dll") && lowered.find(L"\\microsoft.ui.xaml.cbs_")==std::wstring::npos)) {
            if(!lowered.starts_with(folder)) return false; seen=true; }
    }
    return seen;
}
inline HWINEVENTHOOK hook{};
// On the taskbar's thread at every runtime tick: whether the family runs, and the hook (while it or
// File Explorer's windows run; lg_wchrome::tick runs first).
inline void tick(bool on) {
    allowed=on && faults<fault_limit;
    { static ULONGLONG checked{}; static DWORD last=2;
      if(GetTickCount64()-checked>=1000) { checked=GetTickCount64(); DWORD light=2,size=sizeof(light);
        if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size)==ERROR_SUCCESS && light!=last) {
          if(last!=2) { look_budget=6; lg_flyout::log(light ? L"wmenu theme switched: light; the next 6 menus write down their fills\n" : L"wmenu theme switched: dark; the next 6 menus write down their fills\n"); }
          last=light; } } }
    if(!placing()) { if(hook) { UnhookWinEvent(hook); hook=nullptr; lg_flyout::log(L"wmenu hook removed\n"); } return; }
    if(hook) return;
    HMODULE self{}; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&on_event),&self);
    hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,self,on_event,GetCurrentProcessId(),0,WINEVENT_INCONTEXT|WINEVENT_SKIPOWNTHREAD);
    wchar_t row[120]{}; swprintf_s(row,hook ? L"wmenu hook in place\n" : L"wmenu hook refused: %lu\n",GetLastError()); lg_flyout::log(row);
}
inline void stop() noexcept { allowed=false; if(hook) { UnhookWinEvent(hook); hook=nullptr; lg_flyout::log(L"wmenu hook removed\n"); } }
inline bool idle() { return styled_threads.load()==0; }
}
