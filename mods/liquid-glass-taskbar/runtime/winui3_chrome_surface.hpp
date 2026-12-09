// M5b S7 (docs/m5b-explorer-todo-plan-2026-11-24.md, S7): glass under File Explorer windows' chrome,
// the WinUI 3 island at a window's top (the tabs, the navigation bar and the command bar: one Grid of
// three rows, the XAML root's content; S2 and S7's survey).
// What shows the window's backdrop (Mica Alt, DWM's) today: the tab row only. The navigation bar's
// row is a 70 % white layer (#NavigationBarControlGrid) and the command bar's row is opaque white
// (#CommandBarControlRootGrid and both command bars); the selected tab joins the navigation bar's
// layer through three paths (#SelectedBackgroundPath and its two feet). Glass covered all three rows
// on 2026-11-25. Since 2026-12-02, it covers rows 0 and 1 and the DWM fake glass covers the toolbar. A
// SwapChainPanel of ours first in the chrome's grid, and
// those fills given way at the first glass frame (walked again every 500 ms: visual states set them
// again), given back at the close. The address and search boxes keep their own 70 % fills; strokes
// and dividers stay. Mica Alt stays under the glass: a fault leaves the window as Windows draws it.
// The backdrop shows the scene behind the window instead of the wallpaper-only first build. It uses
// the session's backdrop setting like the other surfaces: live, the window excluded from capture
// through its capture lease; still, the
// picture kept and the exclusion lifted, taken again after the window moves. The capture covers the
// window's monitor and the glass takes the chrome's part of it each frame, so a move needs no new
// capture while live.
// The caption buttons (minimize, maximize, close) are drawn by Windows under the chrome's island. Until 2026-12-06 the
// glass was cleared to transparent over their bounds (DWMWA_CAPTION_BUTTON_BOUNDS), so it did not cover them; now
// it runs on under them with a tint and our own buttons are drawn over it (CaptionButtons), taking no input.
// A window is reached through S3's implicit CommandBar style (winui3_menu_surface.hpp): when its
// #FileExplorerCommandBar loads, its XAML root's content is the chrome and its AppWindowId the
// window. As S3's and S4's surfaces, handlers only set flags; the tick makes, moves and closes.
#pragma once
#include "winui3_menu_surface.hpp"
#include "explorer_file_area.hpp"
#include <d3d11_1.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <commctrl.h>
#include <dcomp.h>

namespace lg_wchrome {
namespace MX=winrt::Microsoft::UI::Xaml; namespace MD=winrt::Microsoft::UI::Dispatching;
using lg_wmenu::Kept;
inline std::atomic<bool> allowed{},fake{};
inline std::atomic<unsigned> hover_told{},logs{},faults{},windows_seen{},summaries{},holes_told{},holds_told{},repaints_told{},mode_notes{},resizes_told{},pictures_told{},settled_told{};
inline constexpr unsigned fault_limit=5;
inline void note(std::wstring const& what) noexcept {
    if(logs>=800) return; ++logs;
    try { wchar_t row[420]{}; swprintf_s(row,L"wchrome %.350s tid=%lu t=%.1f\n",what.c_str(),GetCurrentThreadId(),lg_flyout::qms()); lg_flyout::log(row); } catch(...) {}
}
inline void fault(wchar_t const* where) noexcept {
    if(lg_live::hdr_refusal()) { wchar_t row[260]{}; lg_live::quiet_text(row,std::size(row),where); note(row); return; }
    ++faults; wchar_t row[260]{};
    try { throw; } catch(winrt::hresult_error const& e) { swprintf_s(row,L"fault %s: 0x%08X %s",where,unsigned(e.code()),e.message().c_str()); }
    catch(std::exception const& e) { swprintf_s(row,L"fault %s: %S",where,e.what()); } catch(...) { swprintf_s(row,L"fault %s: not an hresult",where); }
    note(row);
}

// The chrome's fills over the window's backdrop, given way (and again: a visual state sets a tab's
// paths anew) and given back; both modes.
// On 2026-12-02, the toolbar's white fills flashed once the toolbar was moved to the DWM fake glass. A
// fill set again by XAML (a visual state) is given way again at once, through a property-changed callback on each
// given-way property, instead of at the next walk (500 ms); and the window owns its GiveWay (Window::fills), so a
// rebuild of the glass (on another monitor; until 2026-12-05 every size step) no longer gives the fills back.
class GiveWay final {
    MX::Controls::Grid grid_{nullptr}; MX::Media::SolidColorBrush clear_{nullptr}; std::vector<Kept> kept_;
    struct Watch { MX::DependencyObject owner{nullptr}; MX::DependencyProperty property{nullptr}; int64_t token{}; };
    std::vector<Watch> watches_; bool giving_back_{};
    bool kept(MX::DependencyObject const& o,MX::DependencyProperty const& p) const { for(auto const& k:kept_) if(k.owner==o && k.property==p) return true; return false; }
    // Set clear, kept first (once) and watched (once).
    void give_way(MX::DependencyObject const& o,MX::DependencyProperty const& p) {
        if(!kept(o,p)) {
            kept_.push_back(Kept::of(o,p));
            try { const auto token=o.RegisterPropertyChangedCallback(p,[this](MX::DependencyObject const& owner,MX::DependencyProperty const& property) {
                    if(giving_back_) return;
                    try { if(lg_wmenu::seen_brush(owner.GetValue(property).try_as<MX::Media::Brush>())) { ++again; owner.SetValue(property,clear_); } } catch(...) {} });
                  watches_.push_back({o,p,token}); } catch(...) {}
        }
        o.SetValue(p,clear_);
    }
    void clear_background(MX::DependencyObject const& at) {
        if(auto g=at.try_as<MX::Controls::Panel>()) { if(lg_wmenu::seen_brush(g.Background())) give_way(g,MX::Controls::Panel::BackgroundProperty()); }
        else if(auto c=at.try_as<MX::Controls::Control>()) { if(lg_wmenu::seen_brush(c.Background())) give_way(c,MX::Controls::Control::BackgroundProperty()); }
        else if(auto b=at.try_as<MX::Controls::Border>()) { if(lg_wmenu::seen_brush(b.Background())) give_way(b,MX::Controls::Border::BackgroundProperty()); }
    }
    void clear_fill(MX::DependencyObject const& at) {
        if(auto s=at.try_as<MX::Shapes::Shape>()) { if(lg_wmenu::seen_brush(s.Fill())) give_way(s,MX::Shapes::Shape::FillProperty()); }
    }
public:
    unsigned again{};   // fills given way again by their callback
    explicit GiveWay(MX::Controls::Grid grid):grid_(std::move(grid)),clear_(winrt::Windows::UI::Color{0,0,0,0}) {}
    GiveWay(GiveWay const&)=delete;
    ~GiveWay() { give_back(); }
    // The walk; returns how many fills were given way for the first time. `skip`: our plane.
    unsigned walk(MX::DependencyObject const& skip) {
        const size_t before=kept_.size(); std::vector<MX::DependencyObject> stack{grid_}; unsigned seen=0;
        while(!stack.empty() && seen<8000) { auto at=stack.back(); stack.pop_back(); ++seen;
            if(skip && at==skip) continue;
            if(auto fe=at.try_as<MX::FrameworkElement>()) {
                if(fe.Visibility()!=MX::Visibility::Visible) continue;
                const auto name=fe.Name();
                if(name==L"NavigationBarControlGrid" || name==L"CommandBarControlRootGrid") clear_background(at);
                else if(name==L"FileExplorerCommandBar" || name==L"FileExplorerSecondaryCommandBar") { clear_background(at); if(auto root=lg_wmenu::find_named(at,L"ContentRoot")) clear_background(root); }
                else if(name==L"SelectedBackgroundPath" || name==L"LeftRadiusRenderArc" || name==L"RightRadiusRenderArc") clear_fill(at);
            }
            const int32_t n=MX::Media::VisualTreeHelper::GetChildrenCount(at); for(int32_t i=0;i<n;++i) stack.push_back(MX::Media::VisualTreeHelper::GetChild(at,i));
        }
        return unsigned(kept_.size()-before);
    }
    void give_back() noexcept {
        giving_back_=true;
        for(auto const& w:watches_) { try { w.owner.UnregisterPropertyChangedCallback(w.property,w.token); } catch(...) {} } watches_.clear();
        for(auto it=kept_.rbegin();it!=kept_.rend();++it) it->give_back(); kept_.clear();
        giving_back_=false;
    }
};

// M6 S4b, the fake mode (surfaces explorer_windows=fake): the same fills given way, and no plane,
// capture lease or device of ours. What shows under the chrome is the window's own backdrop as DWM
// draws it: the DWM adapter's fake glass (mode=fake) where the backdrop helper has switched the window
// to Acrylic, else Windows' Mica Alt. The address and search boxes stay as they are.
// The file area under the chrome is made clear in both modes, by the window (Window::area, below).
class Bare final {
    MX::Controls::Grid grid_{nullptr}; HWND top_{},island_{}; GiveWay& fills_; ULONGLONG walked_{}; bool closed_{};
public:
    unsigned walks{};
    // fills: the window's (Window::fills), kept over this object's life and given back with the window.
    Bare(MX::Controls::Grid grid,HWND top,HWND island,GiveWay& fills):grid_(std::move(grid)),top_(top),island_(island),fills_(fills) {
        lg_live::demand(grid_ && grid_.IsLoaded() && IsWindow(top_) && IsWindow(island_),L"wchrome fake window");
        const unsigned n=fills_.walk(nullptr); walked_=GetTickCount64(); walks=1;
        wchar_t row[120]{}; swprintf_s(row,L"fake mode: %u fills given way, no plane of ours",n); note(row);
    }
    Bare(Bare const&)=delete;
    // false: the window is gone or the runtime is off.
    bool tick(lg_runtime::Settings const& config) {
        if(!IsWindow(top_) || !IsWindow(island_) || !grid_.IsLoaded() || !config.enabled) return false;
        if(GetTickCount64()-walked_>=500) { walked_=GetTickCount64(); (void)fills_.walk(nullptr); ++walks; }
        return true;
    }
    void close() noexcept { closed_=true; }   // the fills stay given way: the window gives them back (drop_fills)
    ~Bare() { close(); }
};

// The caption buttons on the glass (2026-12-06). Windows draws its minimize, maximize (or restore) and close buttons
// under the chrome's island, so the glass used to be cleared over their bounds and left a hole there that showed no
// glass. Now the glass runs on under them with a tint, and the buttons are drawn over it here: a band of ours, last
// in the chrome's grid (above its content), with the three symbols as Windows draws them (Segoe Fluent Icons, 10 DIP)
// and their hover and pressed looks, taken from the pointer at each tick. The band takes no input: the pointer still
// reaches Windows' own buttons under it (their clicks, and Snap layouts from the maximize button).
// Windows' own buttons reach a few pixels above the island (the window's top frame, 2 px at 125% on the 24H2 VM),
// where Windows still drew their hover over its frame: the owner saw two layers of hover highlight, the upper one
// Windows'. So while our buttons are shown, the mouse moves over Windows' caption buttons are held back from Windows
// (caption_proc), which draws their hover from them; and each of ours sits where Windows' is (WM_GETTITLEBARINFOEX,
// not three equal parts of DWM's bounds, which have 8 px more on the left). File Explorer's window does not extend
// its content into an AppWindow title bar, so that title bar's button colours do not reach these buttons (tried
// 2026-12-06).
// The moves do not come to the window itself: a child of it on its thread, TITLE_BAR_SCAFFOLDING_WINDOW_CLASS (on
// the 24H2 VM 570,160-1291,203 for a window at 200,160-1300,800), is under the pointer there, answers the hit test
// with HTMINBUTTON/HTMAXBUTTON/HTCLOSE and gets the WM_NCMOUSEMOVEs (counted 2026-12-06; the window got none). Its
// moves over the buttons are held back, and the window's too in case a build sends them there; the window under the
// pointer over a button is held as well if it is another on this thread. Clicks (WM_NCLBUTTONDOWN/UP) and the hit
// test still reach them; Snap layouts from the maximize button is checked with it.
inline constexpr UINT_PTR k_caption_id=0x4C474342;   // "LGCB"
inline std::atomic<unsigned long long> caption_moves_held{};
inline LRESULT CALLBACK caption_proc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(m==WM_NCDESTROY) { RemoveWindowSubclass(h,caption_proc,k_caption_id); return DefSubclassProc(h,m,w,l); }
    if(m==WM_NCMOUSEMOVE && (w==HTMINBUTTON || w==HTMAXBUTTON || w==HTCLOSE)) { ++caption_moves_held; return 0; }
    return DefSubclassProc(h,m,w,l);
}
class CaptionButtons final {
    using Color=winrt::Windows::UI::Color;
    MX::Controls::Grid grid_{nullptr},band_{nullptr};
    std::array<MX::Controls::Border,3> cells_{nullptr,nullptr,nullptr};
    std::array<MX::Controls::TextBlock,3> marks_{nullptr,nullptr,nullptr};
    // What is drawn now; a change of any redraws the brushes.
    std::array<RECT,3> at_{RECT{-1,-1,-1,-1},RECT{-1,-1,-1,-1},RECT{-1,-1,-1,-1}}; float scale_{}; LONG y_shift_{}; bool visible_{},active_{},dark_{},zoomed_{},pressed_{},drawn_{}; int hot_{-1};
    // The window's corner when the chrome starts below the window's top (lifted_: the strip's rows above it): its
    // top-right in the chrome's px (corner_), the band clipped to that circle (corner_clip) as the strip is, so the
    // two draw one curve; a CornerRadius at the band's own top would cut a step into it there.
    bool lifted_{},clipped_{}; POINT corner_{LONG_MIN,LONG_MIN}; winrt::Microsoft::UI::Composition::CompositionRoundedRectangleGeometry corner_shape_{nullptr};
    static MX::Media::SolidColorBrush brush(uint8_t a,uint8_t r,uint8_t g,uint8_t b) { return MX::Media::SolidColorBrush(Color{a,r,g,b}); }
    static MX::Media::SolidColorBrush brush(Color c) { return MX::Media::SolidColorBrush(c); }
public:
    // The tint behind the three: white over light glass, black over dark. Also the strip's (Strip, above the island).
    static Color tint(bool dark) { return dark ? Color{0x40,0,0,0} : Color{0x30,0xFF,0xFF,0xFF}; }
    // A hovered or pressed button's fill: Windows' own fills (light hover measured 3.8% black on the 24H2 VM; WinUI's
    // subtle fills otherwise); the close button Windows' red, #C42B1C, as tinted glass (60 %, pressed 50 %: the glass
    // shows through). Also the strip's.
    static Color fill(bool close,bool pressed,bool dark) {
        if(close) return pressed ? Color{0x80,0xC4,0x2B,0x1C} : Color{0x99,0xC4,0x2B,0x1C};
        return dark ? (pressed ? Color{0x0A,0xFF,0xFF,0xFF} : Color{0x0F,0xFF,0xFF,0xFF}) : (pressed ? Color{0x06,0,0,0} : Color{0x0A,0,0,0});
    }
private:
    void draw() {
        band_.Background(brush(tint(dark_)));
        const float r=zoomed_ || lifted_ ? 0.0F : 8.0F;   // the window's corner (none maximized; lifted: corner_clip)
        band_.CornerRadius(MX::CornerRadius{0,r,0,0}); cells_[2].CornerRadius(MX::CornerRadius{0,r,0,0});
        marks_[1].Text(zoomed_ ? L"\xE923" : L"\xE922");
        for(int i=0;i<3;++i) {
            const bool hot=hot_==i,close=i==2;
            cells_[i].Background(hot ? brush(fill(close,pressed_,dark_)) : brush(0,0,0,0));
            // The symbol: white on the red; else the theme's text colour, dimmed while the window is inactive (not hovered).
            MX::Media::SolidColorBrush ink{nullptr};
            if(hot && close) ink=pressed_ ? brush(0xCC,0xFF,0xFF,0xFF) : brush(0xFF,0xFF,0xFF,0xFF);
            else if(active_ || hot) ink=dark_ ? brush(0xFF,0xFF,0xFF,0xFF) : brush(0xE4,0,0,0);
            else ink=dark_ ? brush(0x5D,0xFF,0xFF,0xFF) : brush(0x5C,0,0,0);
            marks_[i].Foreground(ink);
        }
        drawn_=true;
    }
    // The band in the window's corner circle (8 DIP, from corner_) while lifted_ and not maximized, else unclipped. The
    // clip's other corners lie outside the band.
    void corner_clip() {
        auto visual=MX::Hosting::ElementCompositionPreview::GetElementVisual(band_);
        if(!lifted_ || zoomed_) { if(clipped_) { visual.Clip(nullptr); clipped_=false; } return; }
        if(!corner_shape_) corner_shape_=visual.Compositor().CreateRoundedRectangleGeometry();
        constexpr float beyond=64.0F,R=8.0F;
        const float x=float(corner_.x-at_[0].left)/scale_,y=float(corner_.y-at_[0].top)/scale_,h=float(at_[0].bottom-at_[0].top)/scale_;
        corner_shape_.Offset({-beyond,y}); corner_shape_.Size({x+beyond,h-y+beyond}); corner_shape_.CornerRadius({R,R});
        if(!clipped_) { visual.Clip(visual.Compositor().CreateGeometricClip(corner_shape_)); clipped_=true; }
    }
public:
    static constexpr wchar_t name[]=L"LiquidGlassCaptionButtons";
    explicit CaptionButtons(MX::Controls::Grid grid):grid_(std::move(grid)) {
        band_=MX::Controls::Grid(); band_.Name(name); band_.IsHitTestVisible(false); band_.Visibility(MX::Visibility::Collapsed);
        band_.HorizontalAlignment(MX::HorizontalAlignment::Left); band_.VerticalAlignment(MX::VerticalAlignment::Top);
        MX::Controls::Grid::SetRowSpan(band_,std::clamp<int32_t>(int32_t(grid_.RowDefinitions().Size()),1,2));
        MX::Controls::Grid::SetColumnSpan(band_,std::max<int32_t>(1,int32_t(grid_.ColumnDefinitions().Size())));
        const MX::Media::FontFamily icons(L"Segoe Fluent Icons,Segoe MDL2 Assets");
        static constexpr wchar_t const* glyphs[3]{L"\xE921",L"\xE922",L"\xE8BB"};   // minimize, maximize, close
        for(int i=0;i<3;++i) {
            band_.ColumnDefinitions().Append(MX::Controls::ColumnDefinition());
            MX::Controls::TextBlock mark; mark.Text(glyphs[i]); mark.FontFamily(icons); mark.FontSize(10); mark.IsHitTestVisible(false);
            mark.HorizontalAlignment(MX::HorizontalAlignment::Center); mark.VerticalAlignment(MX::VerticalAlignment::Center);
            MX::Controls::Border cell; cell.IsHitTestVisible(false); cell.Child(mark);
            MX::Controls::Grid::SetColumn(cell,i); band_.Children().Append(cell);
            cells_[i]=cell; marks_[i]=mark;
        }
        grid_.Children().Append(band_);
    }
    CaptionButtons(CaptionButtons const&)=delete;
    // at: the three buttons in the chrome's pixels, left to right (none: hidden); hot: the button under the pointer
    // (-1 none); y_shift: px from the chrome's grid to its pixels' top (0 but in the strip test, k_strip_test_shift);
    // lifted: the chrome starts below the window's top, whose top-right corner is at `corner` in the chrome's px.
    void update(std::array<RECT,3> const* at,float scale,bool visible,int hot,bool pressed,bool active,bool dark,bool zoomed,LONG y_shift=0,bool lifted=false,POINT corner={}) {
        visible=visible && at && (*at)[2].right>(*at)[0].left && (*at)[0].bottom>(*at)[0].top;
        if(visible!=visible_) { visible_=visible; band_.Visibility(visible ? MX::Visibility::Visible : MX::Visibility::Collapsed); }
        if(!visible) return;
        bool shape=lifted!=lifted_ || zoomed!=zoomed_ || (lifted && (corner.x!=corner_.x || corner.y!=corner_.y));
        if(!std::equal(at->begin(),at->end(),at_.begin(),[](RECT const& a,RECT const& b){ return EqualRect(&a,&b)!=FALSE; }) || scale!=scale_ || y_shift!=y_shift_) {
            at_=*at; scale_=scale; y_shift_=y_shift; shape=true;
            const LONG left=at_[0].left,top=at_[0].top+y_shift;
            band_.Margin(MX::Thickness{double(left)/scale,double(top)/scale,0,0});
            band_.Width(double(at_[2].right-left)/scale); band_.Height(double(at_[0].bottom-at_[0].top)/scale);
            // Each column from its button's left to the next one's (the last to its right).
            for(int i=0;i<3;++i) { const LONG w=(i<2 ? at_[i+1].left : at_[i].right)-at_[i].left;
                band_.ColumnDefinitions().GetAt(uint32_t(i)).Width(MX::GridLength{double(std::max<LONG>(0,w))/scale,MX::GridUnitType::Pixel}); }
        }
        if(!drawn_ || hot!=hot_ || pressed!=pressed_ || active!=active_ || dark!=dark_ || zoomed!=zoomed_ || lifted!=lifted_) {
            hot_=hot; pressed_=pressed; active_=active; dark_=dark; zoomed_=zoomed; lifted_=lifted; draw();
        }
        if(shape) { lifted_=lifted; zoomed_=zoomed; corner_=corner; corner_clip(); }
    }
    // false: the band is still in the chrome.
    bool close() noexcept {
        try { uint32_t index{}; if(grid_ && band_ && grid_.Children().IndexOf(band_,index)) grid_.Children().RemoveAt(index); band_=nullptr;
              if(grid_) for(auto const& child:grid_.Children()) if(auto fe=child.try_as<MX::FrameworkElement>(); fe && fe.Name()==name) return false;
              return true; } catch(...) { return false; }
    }
};

// The strip (2026-12-06). On this PC (Windows 11 23H2) File Explorer's island starts 3 px below the window's frame:
// the 1 px border, then 2 px of the top frame where Windows draws its own frame (white) and its caption hover, outside
// our glass (a read of the window: frame top 320, island top 323; on the 24H2 VM the island starts at the frame's top).
// The owner saw two layers there: Windows' red in the strip with ours under it, or ours red under a white line. So
// the glass is rendered from the frame's top (Surface::lift_), the island shows it from the island's top, and this
// child window of ours shows the rows under the border, over everything else in the window, with our caption buttons'
// tint and hover (CaptionButtons::tint, fill): one glass to the top. It takes no input: its hit test answers
// HTTRANSPARENT, so the pointer goes on to the window's own windows under it (all on this thread): the scaffolding's
// caption buttons and the window's top edge for resizing. A system "Static" window, subclassed (strip_proc), with no
// GDI surface (WS_EX_NOREDIRECTIONBITMAP); DirectComposition draws it: the glass rows (a swap chain), the band's
// tint and the hovered button's fill (surfaces), clipped to the window's top-right corner.
inline constexpr UINT_PTR k_strip_id=0x4C475354;   // "LGST"
inline LRESULT CALLBACK strip_proc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    switch(m) {
        case WM_NCDESTROY: RemoveWindowSubclass(h,strip_proc,k_strip_id); break;
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: ValidateRect(h,nullptr); return 0;
        default: break;
    }
    return DefSubclassProc(h,m,w,l);
}
// The strip test (a build switch, -ChromeStripTest): on the 24H2 VM, where the island starts at the frame's top, the
// chrome is taken as starting this many px lower (our plane and buttons moved down by it), so the strip is made and
// shown as on this PC.
#ifdef LG_RUNTIME_CHROME_STRIP_TEST
inline constexpr LONG k_strip_test_shift=3;
#else
inline constexpr LONG k_strip_test_shift=0;
#endif
inline std::atomic<unsigned> strips_told{},strips_made{},strip_retops{};
class Strip final {
    using Color=winrt::Windows::UI::Color;
    struct Fill {
        winrt::com_ptr<IDCompositionVisual> visual; winrt::com_ptr<IDCompositionSurface> surface; winrt::com_ptr<IDCompositionRectangleClip> clip;
        UINT w{},h{}; Color c{}; bool painted{},shown{}; float x{-1}; RECT clipped{-1,-1,-1,-1}; float radius{-1};
    };
    HWND top_{},hwnd_{}; lg_live::w::D3D11Device& device_;
    winrt::com_ptr<IDCompositionDevice> dcomp_; winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> root_,glass_; winrt::com_ptr<IDXGISwapChain1> chain_;
    Fill band_,cell_;
    UINT w_{},h_{}; RECT placed_{}; bool visible_{},commit_{},drawn_{};
    void paint(Fill& f,float x,UINT w,Color c,bool show,RECT const& clip,float radius) {
        using winrt::check_hresult;
        if(!show || !w) { if(f.shown) { check_hresult(f.visual->SetContent(nullptr)); f.shown=false; commit_=true; } return; }
        if(!f.surface || f.w!=w || f.h!=h_) {
            if(f.shown) { check_hresult(f.visual->SetContent(nullptr)); f.shown=false; }
            f.surface=nullptr; check_hresult(dcomp_->CreateSurface(w,h_,DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_ALPHA_MODE_PREMULTIPLIED,f.surface.put()));
            f.w=w; f.h=h_; f.painted=false; }
        if(!f.painted || f.c.A!=c.A || f.c.R!=c.R || f.c.G!=c.G || f.c.B!=c.B) {
            POINT at{}; winrt::com_ptr<ID3D11Texture2D> texture;
            check_hresult(f.surface->BeginDraw(nullptr,__uuidof(ID3D11Texture2D),texture.put_void(),&at));
            try {
                winrt::com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(texture.get(),nullptr,rtv.put()));
                winrt::com_ptr<ID3D11DeviceContext1> context; check_hresult(device_.context()->QueryInterface(__uuidof(ID3D11DeviceContext1),context.put_void()));
                const float a=c.A/255.0F,premultiplied[4]{c.R/255.0F*a,c.G/255.0F*a,c.B/255.0F*a,a};
                const D3D11_RECT rect{at.x,at.y,at.x+LONG(w),at.y+LONG(h_)};
                context->ClearView(rtv.get(),premultiplied,&rect,1);
            } catch(...) { (void)f.surface->EndDraw(); throw; }
            check_hresult(f.surface->EndDraw());
            f.c=c; f.painted=true; commit_=true; }
        if(!f.shown) { check_hresult(f.visual->SetContent(f.surface.get())); f.shown=true; commit_=true; }
        if(f.x!=x) { check_hresult(f.visual->SetOffsetX(x)); f.x=x; commit_=true; }
        if(!EqualRect(&f.clipped,&clip) || f.radius!=radius) {
            if(!f.clip) { check_hresult(dcomp_->CreateRectangleClip(f.clip.put())); check_hresult(f.visual->SetClip(f.clip.get())); }
            check_hresult(f.clip->SetLeft(float(clip.left))); check_hresult(f.clip->SetTop(float(clip.top)));
            check_hresult(f.clip->SetRight(float(clip.right))); check_hresult(f.clip->SetBottom(float(clip.bottom)));
            check_hresult(f.clip->SetTopRightRadiusX(radius)); check_hresult(f.clip->SetTopRightRadiusY(radius));
            f.clipped=clip; f.radius=radius; commit_=true; }
    }
public:
    unsigned presents{},retops{};
    Strip(HWND top,lg_live::w::D3D11Device& device):top_(top),device_(device) {
        using winrt::check_hresult;
        hwnd_=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_NOPARENTNOTIFY,L"Static",nullptr,WS_CHILD|WS_CLIPSIBLINGS,0,0,1,1,top_,nullptr,nullptr,nullptr);
        lg_live::demand(hwnd_!=nullptr,L"wchrome strip window");
        if(!SetWindowSubclass(hwnd_,strip_proc,k_strip_id,0)) { DestroyWindow(hwnd_); hwnd_=nullptr; lg_live::demand(false,L"wchrome strip subclass"); }
        try {
            winrt::com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
            check_hresult(DCompositionCreateDevice(dxgi.get(),__uuidof(IDCompositionDevice),dcomp_.put_void()));
            check_hresult(dcomp_->CreateTargetForHwnd(hwnd_,TRUE,target_.put()));
            check_hresult(dcomp_->CreateVisual(root_.put())); check_hresult(dcomp_->CreateVisual(glass_.put()));
            check_hresult(dcomp_->CreateVisual(band_.visual.put())); check_hresult(dcomp_->CreateVisual(cell_.visual.put()));
            check_hresult(root_->AddVisual(glass_.get(),TRUE,nullptr));
            check_hresult(root_->AddVisual(band_.visual.get(),TRUE,glass_.get()));
            check_hresult(root_->AddVisual(cell_.visual.get(),TRUE,band_.visual.get()));
            check_hresult(target_->SetRoot(root_.get())); check_hresult(dcomp_->Commit());
        } catch(...) { close(); throw; }
        ++strips_made;
    }
    Strip(Strip const&)=delete;
    // The strip at `at` (screen px; its width the glass's, `rows` tall); its swap chain made again for a new size
    // (true: then not drawn until the next present).
    bool place(RECT const& at) {
        using winrt::check_hresult;
        const UINT w=UINT(at.right-at.left),h=UINT(at.bottom-at.top); bool made=false;
        if(!chain_ || w!=w_ || h!=h_) {
            w_=w; h_=h; drawn_=false;
            if(chain_) { check_hresult(glass_->SetContent(nullptr)); chain_=nullptr; }
            winrt::com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
            winrt::com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
            winrt::com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
            DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=w; desc.Height=h; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1; desc.BufferCount=2;
            desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED; desc.Scaling=DXGI_SCALING_STRETCH;
            check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
            check_hresult(glass_->SetContent(chain_.get())); commit_=true; made=true;
        }
        if(!EqualRect(&at,&placed_)) {
            RECT client=at; MapWindowPoints(HWND_DESKTOP,top_,reinterpret_cast<POINT*>(&client),2);
            SetWindowPos(hwnd_,HWND_TOP,client.left,client.top,int(w),int(h),SWP_NOACTIVATE|(visible_ ? SWP_SHOWWINDOW : 0));
            placed_=at;
        }
        return made;
    }
    // The glass's rows from `row` (the glass's own rows: the frame's top is row 0) into the strip.
    void present(lg_live::OpticalGlass& glass,UINT row) {
        if(!chain_) return;
        glass.copy_for_present(chain_.get(),row,h_);
        if(lg_live::Glass::submit_present(chain_.get())) { ++presents; drawn_=true; }
    }
    bool drawn() const { return drawn_; }
    // The band's tint and the hovered button's fill, in the strip's px: band from x0 to x1 (none: x1<=x0); cell from
    // cx0 to cx1 (none: hot<0). The window's corner: its top-right at (corner_x, corner_y), radius px.
    void buttons(LONG x0,LONG x1,int hot,LONG cx0,LONG cx1,Color tint,Color fill,LONG corner_x,LONG corner_y,float radius) {
        const bool band=x1>x0,cell=band && hot>=0 && cx1>cx0;
        paint(band_,float(x0),band ? UINT(x1-x0) : 0,tint,band,RECT{-1,corner_y,corner_x-x0,LONG(h_)+1},radius);
        paint(cell_,float(cx0),cell ? UINT(cx1-cx0) : 0,fill,cell,RECT{-1,corner_y,corner_x-cx0,LONG(h_)+1},radius);
    }
    // Shown or hidden; kept first among the window's children (its own may be put over it again).
    void show(bool on) {
        if(on!=visible_) { visible_=on; ShowWindow(hwnd_,on ? SW_SHOWNA : SW_HIDE); }
        if(on && GetWindow(top_,GW_CHILD)!=hwnd_) { SetWindowPos(hwnd_,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE); ++retops; ++strip_retops; }
    }
    void commit() { if(commit_) { winrt::check_hresult(dcomp_->Commit()); commit_=false; } }
    void close() noexcept {
        try { if(target_) (void)target_->SetRoot(nullptr); if(dcomp_) (void)dcomp_->Commit(); } catch(...) {}
        band_={}; cell_={}; glass_=nullptr; root_=nullptr; chain_=nullptr; target_=nullptr; dcomp_=nullptr;
        if(hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_); hwnd_=nullptr;
    }
    ~Strip() { close(); }
};

// One window's chrome glass, on the window's thread.
class Surface final {
    MX::Controls::Grid grid_{nullptr}; HWND top_{},island_{}; RECT at_{},mon_{}; float scale_{1}; UINT tw_{},th_{}; bool zoomed_{};
    // The rows from the window's frame top to the chrome's (at_.top) that the glass covers too (0, or 2 to 8: on this
    // PC 3, the border and the 2 px the strip shows); the glass's height (th_+lift_); the frame (DWM's bounds).
    LONG lift_{}; UINT gh_{}; RECT frame_{}; std::unique_ptr<Strip> strip_; bool strip_failed_{};
    lg_live::w::D3D11Device& device_; lg_runtime::CaptureItemCache& cache_;
    std::shared_ptr<lg_runtime::CapturePolicy> policy_;
    std::unique_ptr<lg_live::MonitorSource> source_; std::unique_ptr<lg_live::OpticalGlass> glass_; winrt::com_ptr<IDXGISwapChain1> chain_;
    winrt::com_ptr<ID3D11Texture2D> scene_;
    MX::Controls::SwapChainPanel plane_{nullptr};
    std::unique_ptr<CaptionButtons> buttons_; std::array<RECT,3> caption_{},caption_screen_{}; bool caption_known_{}; double caption_read_{-1};
    // The mouse moves over Windows' caption buttons held back from it while ours are shown (hold_native_hover), on these.
    bool hover_held_{},hover_refused_{}; std::vector<HWND> hover_on_; double scaffold_look_{-1};
    liquid_glass::taskbar::CreditPacer pacer_;
    GiveWay& fills_; bool shown_{},closed_{},dirty_{true},held_{}; uint64_t applied_style_{}; ULONGLONG started_{},walked_{};
#ifdef LG_RUNTIME_QUIET
    // Quiet drawing (2026-12-06, as the taskbar's: content_check.hpp). The window's own presents brought the next capture
    // frame, so its glass drew on every timer tick with nothing moving. A new frame's scene is compared with the one
    // last drawn; while the last answer said the backdrop moves it is drawn at once, otherwise when its answer says so.
    std::unique_ptr<lg_quiet::ContentCheck> check_; uint64_t check_sequence_{},awaited_{}; bool trust_live_{true}; ULONGLONG last_draw_{};
#endif
    unsigned clean_from_{}; // accepted frames before this many are not clean (a capture started or thawed)
    double settle_from_{}; unsigned settle_seen_{},black_frames_{}; bool settling_{};   // begin_settle, black_frame
    // Diagnostic (2026-11-27: Sort, View and More options took no pointer input, including hover,
    // in some windows with this glass; fine with it off): what lies under the pointer, topmost first,
    // at most twice a second and 40 times a window.
    winrt::Windows::Foundation::IInspectable pointer_box_{nullptr}; double pointer_logged_{}; unsigned pointer_lines_{};
    void pointer_seen(MX::Input::PointerRoutedEventArgs const& args) {
        if(closed_ || pointer_lines_>=40) return; const double now=lg_flyout::qms(); if(now-pointer_logged_<500) return; pointer_logged_=now; ++pointer_lines_;
        const auto p=args.GetCurrentPoint(nullptr).Position();
        auto name=[](winrt::Windows::Foundation::IInspectable const& o){ if(!o) return std::wstring(L"none"); std::wstring s(winrt::get_class_name(o)); if(auto d=s.rfind(L'.'); d!=std::wstring::npos) s=s.substr(d+1);
            if(auto fe=o.try_as<MX::FrameworkElement>(); fe && !fe.Name().empty()) s+=L"#"+std::wstring(fe.Name()); return s; };
        wchar_t head[96]{}; swprintf_s(head,L"pointer at %.0f,%.0f DIP, source %s; under it:",p.X,p.Y,name(args.OriginalSource()).c_str()); std::wstring row=head;
        unsigned n=0; for(auto const& e:MX::Media::VisualTreeHelper::FindElementsInHostCoordinates(p,grid_)) { if(n++>=7) break; row+=L" "+name(e)+L";"; }
        note(row);
    }
    float light_x_{},light_y_{};
    // The chrome's part the glass is under (the island's rows 0 and 1), on the screen; in the strip test from
    // k_strip_test_shift px lower (not maximized). False when the island has no rect.
    bool chrome_rect(RECT& r) const {
        if(!GetWindowRect(island_,&r)) return false;
        r.bottom=r.top+LONG(title_rows_px());
        if(k_strip_test_shift && !IsZoomed(top_)) r.top+=k_strip_test_shift;
        return true;
    }
    LONG xaml_shift() const { return k_strip_test_shift && !zoomed_ ? k_strip_test_shift : 0; }
    // The rows between the window's frame top and the chrome's top (2 to 8), else 0 (maximized, or the chrome at the
    // frame's top as on 24H2). frame: DWM's bounds of the window, read here.
    LONG measure_lift(RECT const& chrome,RECT& frame) const {
        frame={};
        if(IsZoomed(top_) || FAILED(DwmGetWindowAttribute(top_,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof(frame)))) return 0;
        const LONG lift=chrome.top-frame.top;
        return lift>=2 && lift<=8 ? lift : 0;
    }
    RECT glass_rect() const { return RECT{at_.left,at_.top-lift_,at_.right,at_.bottom}; }
    // The glass covers the tab row and navigation bar (the first two rows, 2026-12-02). The toolbar (row 2) shares
    // the DWM fake glass with the file area; its fills still give way. Use the first two rows' height in px; the
    // chrome's whole height when it has fewer than three rows.
    UINT title_rows_px() const {
        const auto rows=grid_.RowDefinitions(); if(rows.Size()<3) return UINT(std::lround(grid_.ActualHeight()*scale_));
        return UINT(std::lround((rows.GetAt(0).ActualHeight()+rows.GetAt(1).ActualHeight())*scale_));
    }
    static float corner(bool zoomed) { return zoomed ? 0.0F : 8.0F; } // DWM's window corner, 8 DIP; none maximized
    lg_style::GlassStyle panel_style() const { auto s=lg_flyout::style(); s.light_x=light_x_; s.light_y=light_y_; if(s.radius<24.0F) s.shoulder=std::min(s.shoulder,24.0F); return s; }
    void place_light() {
        const RECT g=glass_rect();
        const float ox=float(g.left-mon_.left)/scale_,oy=float(g.top-mon_.top)/scale_;
        light_x_=ox+float(tw_)/scale_/2; light_y_=oy+float(gh_)/scale_/2;
        if(glass_) glass_->set_light_origin(ox,oy);
    }
    // The fills over the glass given way (again: a visual state sets a tab's paths anew).
    unsigned clear_fills() { return fills_.walk(plane_); }
    // The glass and its scene at the chrome's width and the height from the frame's top (tw_ x gh_), place
    // (glass_rect) and corners (zoomed_): its corners are the window's.
    void make_glass() {
        const float R=corner(zoomed_); const RECT g=glass_rect(); gh_=th_+UINT(lift_);
        lg_live::OpticalGeometry optical{0,0,float(tw_),float(gh_),scale_,float(g.left-mon_.left)/scale_,float(g.top-mon_.top)/scale_,
            float(mon_.right-mon_.left)/scale_,float(mon_.bottom-mon_.top)/scale_,{R,R,0,0}};
        light_x_=optical.light_origin_x+float(tw_)/scale_/2; light_y_=optical.light_origin_y+float(gh_)/scale_/2;
        glass_.reset(); scene_=nullptr;
        glass_=std::make_unique<lg_live::OpticalGlass>(device_,tw_,gh_,optical,panel_style(),lg_live::style_dark(lg_flyout::style()),0,true);
        applied_style_=lg_flyout::style_generation();
        glass_->set_surfaces({lg_live::GlassRect{0,0,float(tw_)/scale_,float(gh_)/scale_,R}},{});
        D3D11_TEXTURE2D_DESC td{}; td.Width=tw_; td.Height=gh_; td.MipLevels=1; td.ArraySize=1; td.Format=DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count=1; td.BindFlags=D3D11_BIND_RENDER_TARGET;
#ifdef LG_RUNTIME_QUIET
        td.BindFlags|=D3D11_BIND_SHADER_RESOURCE;
        check_.reset(); awaited_=0; trust_live_=true;
        check_=std::make_unique<lg_quiet::ContentCheck>(device_.device(),device_.context(),tw_,gh_);
#endif
        winrt::check_hresult(device_.device()->CreateTexture2D(&td,nullptr,scene_.put()));
    }
    // A new size on the same monitor (a drag of the window's edge, a snap, a maximize or restore): the glass, its
    // scene and the swap chain's buffers made at the new size and drawn at once; the capture, the window's exclusion
    // from it and the plane kept. Until 2026-12-05 every size step made the whole surface again (a new capture, the
    // window excluded again, two clean frames to wait for): about 330 ms a step, so through a drag of the window's
    // edge the title rows had no glass, only the backdrop's blur, until the size held.
    void resize(RECT const& now,bool zoomed,LONG lift) {
        at_=now; tw_=UINT(now.right-now.left); th_=UINT(now.bottom-now.top); zoomed_=zoomed; lift_=lift; caption_read_=-1;
        if(plane_) plane_.Margin(MX::Thickness{0,double(xaml_shift())/scale_,0,0});
        make_glass();
        // No view of the old buffers left bound or pending before they are resized.
        device_.context()->ClearState(); device_.context()->Flush();
        winrt::check_hresult(chain_->ResizeBuffers(0,tw_,th_,DXGI_FORMAT_UNKNOWN,0));
        if(auto two=chain_.try_as<IDXGISwapChain2>()) { DXGI_MATRIX_3X2_F m{1/scale_,0,0,1/scale_,0,0}; winrt::check_hresult(two->SetMatrixTransform(&m)); }
        ++resizes; dirty_=true;
        // Shown: drawn now from the picture there is, so the plane never shows buffers of the new size not drawn.
        if(shown_) { make_scene(); glass_->render(scene_.get(),{},float(GetTickCount64()-started_)/1000); if(present()) { ++presents; dirty_=false; } }
    }
    // The glass's part of the monitor's picture (black where it leaves its monitor).
    void make_scene() {
        const float black[]{0,0,0,1};
        winrt::com_ptr<ID3D11RenderTargetView> rtv; winrt::check_hresult(device_.device()->CreateRenderTargetView(scene_.get(),nullptr,rtv.put()));
        device_.context()->ClearRenderTargetView(rtv.get(),black);
        const RECT g=glass_rect(); RECT vis{}; if(!IntersectRect(&vis,&g,&mon_)) return;
        const D3D11_BOX box{UINT(vis.left-mon_.left),UINT(vis.top-mon_.top),0,UINT(vis.right-mon_.left),UINT(vis.bottom-mon_.top),1};
        device_.context()->CopySubresourceRegion(scene_.get(),0,UINT(vis.left-g.left),UINT(vis.top-g.top),0,source_->texture(),0,&box);
    }
    // Windows' caption buttons (minimize, maximize, close), read again every 250 ms and after a resize: across, from
    // WM_GETTITLEBARINFOEX (where Windows draws each; DWM's bounds have 8 px more on the left at 125%); down, from
    // DWMWA_CAPTION_BUTTON_BOUNDS. Kept on the screen (for the pointer) and in the chrome's pixels (for our buttons,
    // drawn there over the glass). Without the title bar's rects, DWM's bounds in three equal parts.
    bool caption_rects(std::array<RECT,3>& out) {
        const double now=lg_flyout::qms();
        if(caption_read_<0 || now-caption_read_>=250) {
            caption_read_=now; caption_known_=false;
            RECT b{},w{};
            if(SUCCEEDED(DwmGetWindowAttribute(top_,DWMWA_CAPTION_BUTTON_BOUNDS,&b,sizeof(b))) && GetWindowRect(top_,&w) && b.right>b.left && b.bottom>b.top) {
                const LONG y0=w.top+b.top,y1=w.top+b.bottom;
                TITLEBARINFOEX info{}; info.cbSize=sizeof(info); DWORD_PTR answered{};
                const bool told=SendMessageTimeoutW(top_,WM_GETTITLEBARINFOEX,0,LPARAM(&info),SMTO_ABORTIFHUNG|SMTO_BLOCK,50,&answered)!=0;
                static constexpr int index[3]{2,3,5};   // the title bar's minimize, maximize and close
                bool rects=told;
                for(int i=0;i<3 && rects;++i) { RECT const& r=info.rgrect[index[i]];
                    rects=!(info.rgstate[index[i]]&STATE_SYSTEM_INVISIBLE) && r.right>r.left && (i==0 || r.left>=info.rgrect[index[i-1]].left); }
                for(int i=0;i<3;++i) {
                    caption_screen_[i]=rects ? RECT{info.rgrect[index[i]].left,y0,info.rgrect[index[i]].right,y1}
                        : RECT{w.left+b.left+(b.right-b.left)*i/3,y0,w.left+b.left+(b.right-b.left)*(i+1)/3,y1};
                    RECT const& r=caption_screen_[i];
                    caption_[i]={std::clamp<LONG>(r.left-at_.left,0,LONG(tw_)),std::clamp<LONG>(r.top-at_.top,0,LONG(th_)),std::clamp<LONG>(r.right-at_.left,0,LONG(tw_)),std::clamp<LONG>(r.bottom-at_.top,0,LONG(th_))};
                }
                caption_known_=caption_[2].right>caption_[0].left && caption_[0].bottom>caption_[0].top;
                if(holes_told<4) { ++holes_told; wchar_t row[300]{};
                    swprintf_s(row,L"caption buttons %ld,%ld %ldx%ld in the window (DWM), %s: ours at %ld-%ld, %ld-%ld, %ld-%ld across, %ld-%ld down, of the chrome; Windows' hover %s (moves held back so far %llu)",
                        b.left,b.top,b.right-b.left,b.bottom-b.top,rects ? L"each from the title bar" : L"the title bar's rects not read: DWM's in three",
                        caption_[0].left,caption_[0].right,caption_[1].left,caption_[1].right,caption_[2].left,caption_[2].right,caption_[0].top,caption_[0].bottom,
                        hover_held_ ? L"held back" : L"not held",caption_moves_held.load()); note(row); }
            }
        }
        out=caption_; return caption_known_;
    }
    // Windows' own caption buttons without their hover while ours are shown (caption_proc), on the window's thread:
    // the window, its title bar scaffolding (looked for again every 250 ms, as Windows may make it anew) and the
    // window under the pointer over a button (`under`, when another of the window's on this thread).
    bool hold_on(HWND h,wchar_t const* what) {
        if(!h || std::find(hover_on_.begin(),hover_on_.end(),h)!=hover_on_.end()) return true;
        if(GetWindowThreadProcessId(h,nullptr)!=GetCurrentThreadId() || !SetWindowSubclass(h,caption_proc,k_caption_id,0)) return false;
        hover_on_.push_back(h);
        if(hover_told<16) { ++hover_told; wchar_t cls[96]{}; GetClassNameW(h,cls,96); wchar_t row[200]{};
            swprintf_s(row,L"caption buttons: Windows' hover held back on %s (%s)",what,cls); note(row); }
        return true;
    }
    void hold_native_hover(HWND under) {
        if(hover_refused_) return;
        if(!hover_held_) {
            if(!hold_on(top_,L"the window")) { hover_refused_=true;
                if(hover_told<16) { ++hover_told; note(L"caption buttons: the window not subclassed; Windows' hover stays above ours"); } return; }
            hover_held_=true; }
        std::erase_if(hover_on_,[](HWND h){ return !IsWindow(h); });
        if(const double now=lg_flyout::qms(); scaffold_look_<0 || now-scaffold_look_>=250) { scaffold_look_=now;
            for(HWND c=FindWindowExW(top_,nullptr,L"TITLE_BAR_SCAFFOLDING_WINDOW_CLASS",nullptr);c;c=FindWindowExW(top_,c,L"TITLE_BAR_SCAFFOLDING_WINDOW_CLASS",nullptr))
                hold_on(c,L"its title bar scaffolding"); }
        if(under && under!=top_) hold_on(under,L"the window under the pointer");
    }
    void release_native_hover() noexcept {
        for(HWND h:hover_on_) if(IsWindow(h)) RemoveWindowSubclass(h,caption_proc,k_caption_id);
        hover_on_.clear(); hover_held_=false; }
    // Our caption buttons over the glass, from the pointer: the button under it (Windows' own, under ours, gets the
    // input; its part above the island too), pressed while the primary button is down there. Shown with the glass only.
    void update_buttons() {
        if(!buttons_) return;
        std::array<RECT,3> cells{}; const bool have=shown_ && !IsIconic(top_) && caption_rects(cells);
        int hot=-1; bool pressed=false; POINT p{}; HWND over{};
        if(have && GetCursorPos(&p))
            for(int i=0;i<3;++i) if(PtInRect(&caption_screen_[i],p)) {
                if(HWND under=WindowFromPoint(p); under && GetAncestor(under,GA_ROOT)==top_) {
                    hot=i; over=under; pressed=(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)&0x8000)!=0; }
                break;
            }
        const bool dark=grid_.ActualTheme()==MX::ElementTheme::Dark;
        buttons_->update(have ? &cells : nullptr,scale_,have,hot,pressed,GetForegroundWindow()==top_,dark,zoomed_,xaml_shift(),lift_>0,POINT{frame_.right-at_.left,frame_.top-at_.top});
        if(have) hold_native_hover(over);
        update_strip(have,hot,pressed,dark);
    }
    // The island's rows into the plane, and the rows above them into the strip.
    bool present() {
        glass_->copy_for_present(chain_.get(),UINT(lift_),th_);
        const bool presented=lg_live::Glass::submit_present(chain_.get());
        if(strip_ && lift_>1) try { strip_->present(*glass_,1); } catch(...) { fault(L"wchrome strip present"); strip_.reset(); strip_failed_=true; }
        return presented;
    }
    // The strip over the rows above the island (lift_ > 1, the glass shown): placed, drawn and kept first among the
    // window's children, with our buttons' tint and hover; hidden otherwise. A fault leaves the strip off for this
    // surface (the glass goes on: Windows' frame shows in those rows as before).
    void update_strip(bool have,int hot,bool pressed,bool dark) {
        if(!shown_ || lift_<2 || strip_failed_ || IsIconic(top_)) { if(strip_) strip_->show(false); return; }
        try {
            if(!strip_) {
                strip_=std::make_unique<Strip>(top_,device_);
                if(strips_told<8) { ++strips_told; wchar_t row[220]{};
                    swprintf_s(row,L"strip made: the glass from the frame's top %ld, the island's from %ld; %ld rows over Windows' frame shown by ours",frame_.top,at_.top,lift_-1); note(row); }
            }
            const RECT at{at_.left,at_.top-lift_+1,at_.right,at_.top};
            if(strip_->place(at) || !strip_->drawn()) strip_->present(*glass_,1);
            const auto tint=CaptionButtons::tint(dark);
            const LONG x0=have ? caption_[0].left : 0,x1=have ? caption_[2].right : 0;
            const LONG cx0=hot>=0 ? caption_[hot].left : 0,cx1=hot>=0 ? (hot<2 ? caption_[hot+1].left : caption_[2].right) : 0;
            strip_->buttons(x0,x1,hot,cx0,cx1,tint,CaptionButtons::fill(hot==2,pressed,dark),frame_.right-at_.left,frame_.top-at.top,corner(zoomed_)*scale_);
            strip_->commit();
            strip_->show(true);
        } catch(...) { fault(L"wchrome strip"); strip_.reset(); strip_failed_=true; }
    }
public:
    unsigned presents{},resizes{};
    HWND top() const { return top_; }
    Surface(MX::Controls::Grid grid,HWND top,HWND island,lg_live::w::D3D11Device& device,lg_runtime::CaptureItemCache& cache,std::shared_ptr<lg_runtime::CapturePolicy> policy,GiveWay& fills)
        :grid_(std::move(grid)),top_(top),island_(island),device_(device),cache_(cache),policy_(std::move(policy)),fills_(fills) {
        using namespace winrt; using lg_live::demand;
        try {
            demand(grid_ && grid_.IsLoaded(),L"wchrome grid");
            RECT island{}; demand(IsWindow(top_) && IsWindow(island_) && GetWindowRect(island_,&island),L"wchrome window");
            const UINT dpi=GetDpiForWindow(top_); demand(dpi>0,L"wchrome dpi"); scale_=float(dpi)/96;
            { const UINT band=title_rows_px(); demand(band>=16 && band<=UINT(island.bottom-island.top),L"wchrome title rows"); demand(chrome_rect(at_),L"wchrome window"); }
            tw_=UINT(at_.right-at_.left); th_=UINT(at_.bottom-at_.top); demand(tw_>=16 && th_>=16 && tw_<=8192 && th_<=1024,L"wchrome chrome extent");
            MONITORINFO info{}; info.cbSize=sizeof(info); demand(GetMonitorInfoW(MonitorFromWindow(top_,MONITOR_DEFAULTTONEAREST),&info),L"wchrome monitor"); mon_=info.rcMonitor;
            zoomed_=IsZoomed(top_)!=FALSE; lift_=measure_lift(at_,frame_); gh_=th_+UINT(lift_);
            demand(bool(policy_),L"wchrome capture lease");
            source_=std::make_unique<lg_live::MonitorSource>(device_,mon_,false,&cache_,0,top_);
            const float R=corner(zoomed_);
            make_glass();
            com_ptr<IDXGIDevice> dxgi; check_hresult(device_.device()->QueryInterface(__uuidof(IDXGIDevice),dxgi.put_void()));
            com_ptr<IDXGIAdapter> adapter; check_hresult(dxgi->GetAdapter(adapter.put()));
            com_ptr<IDXGIFactory2> factory; check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2),factory.put_void()));
            DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=tw_; desc.Height=th_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count=1; desc.BufferCount=2;
            desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; desc.AlphaMode=DXGI_ALPHA_MODE_PREMULTIPLIED; desc.Scaling=DXGI_SCALING_STRETCH;
            check_hresult(factory->CreateSwapChainForComposition(device_.device(),&desc,nullptr,chain_.put()));
            { com_ptr<ID3D11Texture2D> buffer; check_hresult(chain_->GetBuffer(0,__uuidof(ID3D11Texture2D),buffer.put_void()));
              com_ptr<ID3D11RenderTargetView> rtv; check_hresult(device_.device()->CreateRenderTargetView(buffer.get(),nullptr,rtv.put()));
              const float zero[]{0,0,0,0}; device_.context()->ClearRenderTargetView(rtv.get(),zero); check_hresult(chain_->Present(0,0)); }
            if(auto two=chain_.try_as<IDXGISwapChain2>()) { DXGI_MATRIX_3X2_F m{1/scale_,0,0,1/scale_,0,0}; check_hresult(two->SetMatrixTransform(&m)); }
            plane_=MX::Controls::SwapChainPanel(); plane_.Name(L"LiquidGlassChromeOutput"); plane_.IsHitTestVisible(false);
            plane_.HorizontalAlignment(MX::HorizontalAlignment::Stretch); plane_.VerticalAlignment(MX::VerticalAlignment::Stretch);
            plane_.Margin(MX::Thickness{0,double(xaml_shift())/scale_,0,0});   // 0 but in the strip test
            // Rows 0 and 1 only (title_rows_px); the toolbar's row is left to the DWM fake glass.
            MX::Controls::Grid::SetRowSpan(plane_,std::clamp<int32_t>(int32_t(grid_.RowDefinitions().Size()),1,2)); MX::Controls::Grid::SetColumnSpan(plane_,std::max<int32_t>(1,int32_t(grid_.ColumnDefinitions().Size())));
            check_hresult(plane_.as<ILiquidGlassSwapChainPanelNative>()->SetSwapChain(chain_.get()));
            grid_.Children().InsertAt(0,plane_);
            buttons_=std::make_unique<CaptionButtons>(grid_);   // hidden until the glass is shown
            pointer_box_=winrt::box_value(MX::Input::PointerEventHandler([this](winrt::Windows::Foundation::IInspectable const&,MX::Input::PointerRoutedEventArgs const& a){ try { pointer_seen(a); } catch(...) {} }));
            grid_.AddHandler(MX::UIElement::PointerMovedEvent(),pointer_box_,true);
            policy_->exclude(); check_hresult(DwmFlush()); source_->reset_epoch(); started_=GetTickCount64(); clean_from_=2; begin_settle();
            wchar_t row[300]{}; swprintf_s(row,L"surface made: chrome %ux%u px at %ld,%ld (%.1fx%.1f DIP, %u rows), corners %.0f,%.0f,0,0%s; glass from %ld rows above it (frame top %ld)%s",tw_,th_,at_.left,at_.top,float(tw_)/scale_,float(th_)/scale_,
                unsigned(grid_.RowDefinitions().Size()),R,R,zoomed_ ? L" (maximized)" : L"",lift_,frame_.top,k_strip_test_shift ? L" [strip test]" : L""); note(row);
        } catch(...) { close(); throw; }
    }
    Surface(Surface const&)=delete;
    enum class Tick { ok, gone, rebuild };
    // The window out of captures again. A lease lifted once (restore) is done and refuses to exclude
    // again ("capture policy activation failed": the chrome went native at the end of a menu's hold,
    // and once before after a still backdrop and a move, 2026-11-27): a new lease is taken for it.
    void exclude_again() {
        if(policy_ && !policy_->restored()) { policy_->exclude(); return; }
        std::shared_ptr<lg_runtime::CapturePolicy> lease;
        { std::lock_guard hold(lg_runtime::SwitcherHost::shared.policies_mutex);
          if(auto* policies=lg_runtime::SwitcherHost::shared.policies) lease=policies->acquire(top_); }
        lg_live::demand(bool(lease),L"wchrome capture lease again");
        policy_=std::move(lease); policy_->exclude();
    }
    // Whether this surface keeps its window out of captures now (live), for the menus' wait.
    bool excluding() const { return source_ && !source_->frozen(); }
    // Quiet drawing: whether the thread's timer should run at the frame interval (a draw due or soon likely, the pointer
    // on the glass's rows, where our caption buttons follow it, a capture settling) rather than every 16 ms. Until
    // 2026-12-06 the pointer anywhere on the window: the file area's pointer then ran the window's tick at every frame.
    bool busy() const {
#ifdef LG_RUNTIME_QUIET
        if(dirty_ || awaited_ || (check_ && check_->pending()) || settling_ || !shown_ || GetTickCount64()-last_draw_<500) return true;
        POINT p{}; return GetCursorPos(&p) && PtInRect(&at_,p);
#else
        return true;
#endif
    }
    // The picture under the chrome (the source's crop, every second pixel): its mean colour (r,g,b) and its share of
    // near-black pixels. False when it cannot be read.
    bool picture_stats(double (&mean)[3],double& black) {
        RECT vis{}; if(!IntersectRect(&vis,&at_,&mon_)) return false;
        const UINT w=UINT(vis.right-vis.left),h=UINT(vis.bottom-vis.top); if(!w || !h) return false;
        D3D11_TEXTURE2D_DESC td{}; td.Width=w; td.Height=h; td.MipLevels=1; td.ArraySize=1; td.Format=DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count=1;
        td.Usage=D3D11_USAGE_STAGING; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        winrt::com_ptr<ID3D11Texture2D> staging; if(FAILED(device_.device()->CreateTexture2D(&td,nullptr,staging.put()))) return false;
        const D3D11_BOX box{UINT(vis.left-mon_.left),UINT(vis.top-mon_.top),0,UINT(vis.right-mon_.left),UINT(vis.bottom-mon_.top),1};
        device_.context()->CopySubresourceRegion(staging.get(),0,0,0,0,source_->texture(),0,&box);
        D3D11_MAPPED_SUBRESOURCE m{}; if(FAILED(device_.context()->Map(staging.get(),0,D3D11_MAP_READ,0,&m))) return false;
        double sum[3]{}; double dark=0,n=0;
        for(UINT y=0;y<h;y+=2) { auto const* line=static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch;
            for(UINT x=0;x<w;x+=2) { const uint8_t* px=line+size_t(x)*4; sum[0]+=px[2]; sum[1]+=px[1]; sum[2]+=px[0]; if(px[0]<12 && px[1]<12 && px[2]<12) ++dark; ++n; } }
        device_.context()->Unmap(staging.get(),0);
        if(n<1) return false;
        for(int i=0;i<3;++i) mean[i]=sum[i]/n;
        black=dark/n; return true;
    }
    // The still picture under the chrome, in the log (at most 16 notes).
    void picture_note(wchar_t const* when) {
        if(pictures_told>=16) return; ++pictures_told;
        double mean[3]{},black{}; if(!picture_stats(mean,black)) return;
        wchar_t row[260]{}; swprintf_s(row,L"still picture %s: under the chrome mean %.0f,%.0f,%.0f, near-black %.0f%% (accepted %u, clean from %u, %.0f ms after the capture began)",
            when,mean[0],mean[1],mean[2],100.0*black,source_->accepted,clean_from_,lg_flyout::qms()-settle_from_); note(row);
    }
    // A capture begins (the surface is made, or a still picture thaws): its frames are checked until one is not black
    // under the chrome (black_frame).
    void begin_settle() { settle_from_=lg_flyout::qms(); settle_seen_=source_ ? source_->accepted : 0; black_frames_=0; settling_=true; }
    // While a capture that began settles: true when its last frame is black under the chrome (90% near-black) and
    // settle_ms have not passed since it began. Such a frame is not drawn, not kept as a still picture and not held
    // for a menu; the plane keeps what it showed (nothing, for a new window: Windows' own chrome stays).
    // 2026-12-06: with the still backdrop the title glass of a new window drew dark grey. The first clean frame of
    // a window's capture (after the two dropped) was black under the chrome (97-100% near-black, 4 of 4 openings on
    // the 24H2 VM), and the still picture was taken from it. Live, the frames after it were right.
    static constexpr double settle_ms=1500;
    bool black_frame() {
        if(!settling_ || source_->frozen()) return false;
        const double waited=lg_flyout::qms()-settle_from_;
        double mean[3]{-1,-1,-1},black{-1};
        if(source_->accepted!=settle_seen_) {
            settle_seen_=source_->accepted;
            if(picture_stats(mean,black) && black>=0.9 && waited<settle_ms) { ++black_frames_; return true; }
        } else if(waited<settle_ms) return true;   // the frame checked last was black; no newer one yet
        settling_=false; dirty_=true;
        if(black_frames_ && settled_told<8) { ++settled_told; wchar_t row[220]{};
            if(black>=0) swprintf_s(row,L"picture under the chrome after %u black frames, %.0f ms after the capture began (mean %.0f,%.0f,%.0f, near-black %.0f%%)",black_frames_,waited,mean[0],mean[1],mean[2],100.0*black);
            else swprintf_s(row,L"no frame under the chrome but black frames (%u) in %.0f ms after the capture began: the last drawn",black_frames_,waited);
            note(row); }
        return false;
    }
    // The glass's tick, then our caption buttons'.
    Tick tick(lg_runtime::Settings const& config,bool& moved,bool hold) {
        const ULONG64 c0=lg_census::on ? lg_census::thread_cycles() : 0;
        const Tick result=tick_glass(config,moved,hold);
        const ULONG64 c1=lg_census::on ? lg_census::thread_cycles() : 0;
        if(result==Tick::ok) update_buttons();
        if constexpr(lg_census::on) { lg_census::w_glass_cycles+=c1-c0; lg_census::w_buttons_cycles+=lg_census::thread_cycles()-c1; }
        return result;
    }
    // hold: a menu, tooltip or Snap layouts is up (lg_wmenu::hold_chrome, lg_flyout::chrome_hold): still, the window back
    // in captures, until it is gone; then live again with the window out of them.
    Tick tick_glass(lg_runtime::Settings const& config,bool& moved,bool hold) {
        using lg_live::demand;
        if(!IsWindow(top_) || !IsWindow(island_) || !grid_.IsLoaded()) return Tick::gone;
        if(!config.enabled || !config.capture_consent || !config.valid()) return Tick::gone;
        if(IsIconic(top_) || !lg_wmenu::shown(top_)) return Tick::ok;
        RECT now{}; if(!chrome_rect(now)) return Tick::gone;   // the glass's part of the island (rows 0 and 1)
        const bool zoomed=IsZoomed(top_)!=FALSE;
        RECT frame{}; const LONG lift=measure_lift(now,frame); frame_=frame;
        const bool sized=UINT(now.right-now.left)!=tw_ || UINT(now.bottom-now.top)!=th_ || zoomed!=zoomed_ || lift!=lift_;
        if(sized || !EqualRect(&now,&at_)) {
            // Another monitor or scale: made again (the capture is the monitor's).
            if(MonitorFromRect(&now,MONITOR_DEFAULTTONEAREST)!=MonitorFromRect(&at_,MONITOR_DEFAULTTONEAREST) || float(GetDpiForWindow(top_))/96!=scale_) return Tick::rebuild;
            if(sized) {
                const UINT w=UINT(now.right-now.left),h=UINT(now.bottom-now.top);
                if(w<16 || h<16 || w>8192 || h>1024) return Tick::rebuild;   // a size the glass cannot take: the old way (a new surface refuses it)
                resize(now,zoomed,lift);
            } else { at_=now; place_light(); applied_style_=0; dirty_=true; }
            moved=true;
            // Still: the picture was taken where the window was; a new one with the window out of it.
            if(source_->frozen() && !held_) { exclude_again(); source_->thaw(); clean_from_=source_->accepted+2; begin_settle(); }
        }
        // A menu or tooltip over the window: still at once (its last picture), the window back in
        // captures; the glass of the menu then sees the window under it. Not while a capture that began
        // settles (black_frame): its picture may be black.
        if(hold && !source_->frozen() && source_->accepted>clean_from_ && !settling_) {
            source_->freeze(); demand(policy_->restore(),L"wchrome hold could not lift the capture exclusion"); held_=true; dirty_=true; lg_wmenu::chrome_lifted_at=lg_flyout::qms(); lg_flyout::chrome_hold::lifted_at=lg_flyout::qms();
            if(holds_told<6) { ++holds_told; note(L"still while a menu, tooltip or Snap layouts is up: the window back in captures"); }
        }
        const bool still_style=lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style());
        if(!hold && held_) held_=false;
        // Live again (the hold is over, or a still backdrop went live): the window out of captures, a
        // new picture. Before, a still backdrop going live stayed still until the window moved.
        if(!hold && !held_ && source_->frozen() && !still_style) { exclude_again(); source_->thaw(); clean_from_=source_->accepted+2; begin_settle(); dirty_=true; }
        if(held_) { // the still picture stays; only a style change is drawn
            if(applied_style_!=lg_flyout::style_generation()) { glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation(); dirty_=true; }
            if(dirty_) { make_scene(); glass_->render(scene_.get(),{},float(GetTickCount64()-started_)/1000); if(present()) { ++presents; dirty_=false; } }
            return Tick::ok;
        }
        demand(source_->frozen() || policy_->active(),L"wchrome capture policy changed");
        cache_.poll(); (void)source_->poll();
        if(source_->accepted<=clean_from_) { lg_live::want_frames(); return Tick::ok; }
        if(black_frame()) { lg_live::want_frames(); return Tick::ok; }   // not drawn, not kept: the last picture stays on the plane
        if(!source_->frozen() && lg_runtime::TaskbarSurface::still_backdrop_for(lg_flyout::style())) {
            source_->freeze(); picture_note(L"taken"); demand(policy_->restore(),L"wchrome still backdrop could not lift the capture exclusion"); dirty_=true;
        }
        if(applied_style_!=lg_flyout::style_generation()) { glass_->set_style(panel_style(),lg_live::style_dark(lg_flyout::style())); applied_style_=lg_flyout::style_generation(); dirty_=true; }
        if(shown_ && GetTickCount64()-walked_>=500) { walked_=GetTickCount64(); (void)clear_fills(); }
        const auto clock=lg_live::clock_ticks();
        const bool fresh=!source_->frozen() && pacer_.accept(clock,config.frames_per_second,source_->accepted,source_->timestamp());
        if constexpr(lg_census::on) if(fresh) ++lg_census::w_fresh;
#ifdef LG_RUNTIME_QUIET
        for(uint64_t answered{};;) {
            const int answer=check_->collect(answered); if(answer<0) break;
            if constexpr(lg_census::on) ++(answer ? lg_census::w_changed : lg_census::w_same);
            trust_live_=answer==1;
            if(awaited_ && (answer==1 || answered==awaited_)) { if(answer==1) dirty_=true; awaited_=0; }
        }
        bool scene_made=false;
        if(fresh && !dirty_) {
            make_scene(); scene_made=true;
            const bool asked=shown_ && check_->issue(scene_.get(),glass_->input(),++check_sequence_);
            if constexpr(lg_census::on) if(asked) ++lg_census::w_checks;
            if(!asked || trust_live_) dirty_=true;
            else { awaited_=check_sequence_; device_.context()->Flush(); }
        }
        if(!dirty_) return Tick::ok;
        if(!scene_made) make_scene();
#else
        if(!fresh && !dirty_) return Tick::ok;
        make_scene();
#endif
        glass_->render(scene_.get(),{},float(GetTickCount64()-started_)/1000);
        if constexpr(lg_census::on) ++lg_census::w_draws;
        if(present()) {
#ifdef LG_RUNTIME_QUIET
            last_draw_=GetTickCount64();
#endif
            ++presents; dirty_=false;
            if(!shown_) { shown_=true; walked_=GetTickCount64(); const unsigned n=clear_fills(); wchar_t row[120]{}; swprintf_s(row,L"glass shown: %u fills given way",n); note(row); }
        }
        return Tick::ok;
    }
    bool close() noexcept {
        if(closed_) return true; closed_=true; bool ok=true;
        if(pointer_box_) { try { grid_.RemoveHandler(MX::UIElement::PointerMovedEvent(),pointer_box_); } catch(...) {} pointer_box_=nullptr; }
        release_native_hover();   // Windows' own hover back
        strip_.reset();   // our strip window gone: Windows' frame shows above the island again
        if(buttons_) { if(!buttons_->close()) ok=false; buttons_.reset(); }   // Windows' own buttons show again
        shown_=false;   // the fills stay given way over a rebuild: the window gives them back (drop_fills)
        if(policy_ && !policy_->restore()) ok=false;
        try { if(source_) source_->stop(); source_.reset(); } catch(...) { ok=false; }
        try { if(plane_) { (void)plane_.as<ILiquidGlassSwapChainPanelNative>()->SetSwapChain(nullptr);
                uint32_t index{}; if(grid_ && grid_.Children().IndexOf(plane_,index)) grid_.Children().RemoveAt(index); }
              // S8: no plane of ours left in the chrome.
              if(grid_) for(auto const& child:grid_.Children()) if(auto fe=child.try_as<MX::FrameworkElement>(); fe && fe.Name()==L"LiquidGlassChromeOutput") ok=false; } catch(...) { ok=false; }
        try { plane_=nullptr; glass_.reset(); chain_=nullptr; scene_=nullptr;
              if(device_.device()) { device_.context()->ClearState(); device_.context()->Flush(); } policy_.reset(); } catch(...) { ok=false; }
        return ok;
    }
    ~Surface() { close(); }
};

// One File Explorer window followed; the windows of one WinUI 3 thread.
struct Window {
    winrt::weak_ref<MX::Controls::Grid> grid; HWND top{},island{};
    std::unique_ptr<Surface> surface; std::unique_ptr<Bare> bare;
    std::unique_ptr<lg_farea::Area> area; ULONGLONG area_walked{},area_swept{}; bool area_failed{};
    std::unique_ptr<GiveWay> fills;   // the chrome's fills given way, over the glass's rebuilds and mode switches
    bool gave_up{},summarized{}; double repaint_at{}; unsigned restarts{},resizes{},ordinal{},presents{}; double seen_at{},glass_ms{-1}; wchar_t const* native_why{};
};
struct Host {
    std::vector<std::unique_ptr<Window>> windows;
    lg_live::w::D3D11Device device; std::unique_ptr<lg_runtime::CaptureItemCache> cache; bool resources{};
    MD::DispatcherQueueTimer timer{nullptr}; unsigned interval{};
    lg_style::GlassStyle style{}; uint64_t generation{}; lg_runtime::Settings settings{}; ULONGLONG moved_at{};
    void refresh() { std::lock_guard lock(lg_runtime::SwitcherHost::shared.mutex); auto const& s=lg_runtime::SwitcherHost::shared; style=s.style; generation=s.generation; settings=s.settings; }
};
inline thread_local Host* here{};
inline thread_local bool ticking{};
inline void set_interval(unsigned ms) {
    if(!here || !here->timer || here->interval==ms) return;
    try { here->timer.Stop(); here->timer.Interval(std::chrono::milliseconds(ms)); here->timer.Start(); here->interval=ms; } catch(...) {}
}
inline bool any_surface() { if(!here) return false; for(auto const& w:here->windows) if(w->surface) return true; return false; }
inline void ensure_device() {
    if(lg_live::device_stale(here->device,any_surface())) { const bool kept=here->device.ready(); here->cache.reset(); here->device.shutdown(); lg_live::demand(here->device.initialize(true),L"wchrome D3D device"); if(kept) note(L"D3D device made again: the kept one was removed or its adapters stale (a display change)"); }
    if(!here->cache) here->cache=std::make_unique<lg_runtime::CaptureItemCache>();
    here->resources=true;
}
inline void release_devices() noexcept {
    if(!here || !here->resources || any_surface()) return;
    try { if(here->cache) here->cache->release(); } catch(...) {}
    here->cache.reset(); try { here->device.shutdown(); } catch(...) {} here->resources=false;
}
inline void summarize(Window& w) noexcept {
    if(w.summarized || !w.ordinal) return; w.summarized=true; if(summaries>=2000) return; ++summaries;
    try { wchar_t text[360]{};
        if(w.glass_ms>=0) swprintf_s(text,L"wchrome window %u closed: glass %.1f ms after it was seen, presents %u, rebuilds %u, resizes %u (caption moves held back on this runtime %llu; strips made %u, put first again %u)\n",w.ordinal,w.glass_ms,w.presents,w.restarts,w.resizes,caption_moves_held.load(),strips_made.load(),strip_retops.load());
        else swprintf_s(text,L"wchrome window %u closed: native (%s), presents %u\n",w.ordinal,w.native_why ? w.native_why : L"no glass",w.presents);
        lg_flyout::log(text); } catch(...) {}
}
inline GiveWay& fills_of(Window& w,MX::Controls::Grid const& grid) { if(!w.fills) w.fills=std::make_unique<GiveWay>(grid); return *w.fills; }
// The fills back, when the window is let go (switched off, a fault, gone); not at a rebuild or a mode switch.
inline void drop_fills(Window& w) noexcept {
    if(!w.fills) return; const unsigned again=w.fills->again; w.fills->give_back(); w.fills.reset();
    if(again) { wchar_t row[120]{}; swprintf_s(row,L"window %u: fills given back; %u were set again by XAML and given way again at once",w.ordinal,again); note(row); }
}
// false: its plane or a fill was not given back.
inline bool finish(Window& w) noexcept { bool ok=true; if(w.surface) { w.presents+=w.surface->presents; ok=w.surface->close(); w.surface.reset(); } if(w.bare) { w.bare->close(); w.bare.reset(); } return ok; }
// The file area as glass (explorer_file_area.hpp: the frame extended over the client and the classic panes
// painted with alpha), in both modes: in fake mode the whole window is glass (2026-11-29). In glass
// mode the area under the chrome shows the window's own backdrop (2026-11-30): Mica Alt, or the
// DWM adapter's fake glass where the
// backdrop helper has switched the window to Acrylic. The window's, not the glass's: the glass mode made its glass
// again at every size step of a resize until 2026-12-05 (on another monitor still), and the area is kept over that. Given back when the window is
// let go (off, a fault, closed); a window whose area cannot be set up keeps its chrome's glass alone.
inline void drop_area(Window& w) noexcept {
    if(!w.area) return;
    w.area->close();
    wchar_t row[320]{}; swprintf_s(row,L"window %u: file area given back after %u sweeps; on this runtime: paints offscreen %llu, panes that would not %llu, panes taken as made %llu, cleared after a message %llu px, by sweeps %llu px, frame extended again %llu",
        w.ordinal,w.area->sweeps,lg_farea::printed.load(),lg_farea::print_refused.load(),lg_farea::adopted.load(),lg_farea::cleared_after.load(),lg_farea::swept_pixels.load(),lg_farea::reextended.load()); note(row);
    w.area.reset();
}
// The window's mark for the DWM adapter's fake glass (lg_farea::chrome_prop), with its file area, in both modes:
// - its title rows, the tab row and the navigation bar (chrome rows 0 and 1). Since 2026-11-30 the
//   toolbar (the command bar, row 2) is on the frosted stair with the file area. Without the mark the adapter takes
//   the chrome island's bottom, all three rows;
// - its theme (the chrome's ActualTheme), for the fake glass's tint: white in light mode, black in dark;
// - which stairs take that tint (style key fake_tint; the frosted stair only by default since 2026-12-02).
// Set again at each walk (500 ms), when it changed; removed with the area (lg_farea).
inline std::atomic<unsigned> marks_told{};
inline void mark(Window& w) noexcept {
    try {
        auto grid=w.grid.get(); if(!grid || !grid.IsLoaded() || grid.RowDefinitions().Size()<3 || !IsWindow(w.island)) return;
        RECT frame{}; if(FAILED(DwmGetWindowAttribute(w.top,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof frame))) return;
        RECT ir{}; if(!GetWindowRect(w.island,&ir)) return;
        const auto xr=grid.XamlRoot(); const double scale=xr ? xr.RasterizationScale() : double(GetDpiForWindow(w.top))/96;
        const double rows=grid.RowDefinitions().GetAt(0).ActualHeight()+grid.RowDefinitions().GetAt(1).ActualHeight();
        const long band=long(std::lround(double(ir.top)+rows*scale))-frame.top;
        if(band<=0 || band>=0xFFFF) return;
        const bool dark=grid.ActualTheme()==MX::ElementTheme::Dark;
        // bit 17: the frosted stair (toolbar and file area) untinted; bit 18: the title rows untinted. Style key
        // fake_tint, bit 1 for tinted title rows and bit 2 for a tinted frosted stair (default 2 since 2026-12-02).
        const unsigned tint=here ? unsigned(here->style.fake_tint+0.5F) : 3u;
        const bool plain=!(tint&2u),plain_title=!(tint&1u);
        // bit 19: the title rows clear, in the glass mode: our glass covers them, and where it is not up yet (while
        // DWM animates a maximize or restore, and while our glass is made again on another monitor) what is behind the
        // window shows through in place of the fake glass, keeping the title area clear during maximize (2026-12-02).
        const bool clear_title=!fake;
        const auto value=std::uintptr_t(band+1)|(dark ? 0x10000u : 0u)|(plain ? 0x20000u : 0u)|(plain_title ? 0x40000u : 0u)|(clear_title ? 0x80000u : 0u);
        if(reinterpret_cast<std::uintptr_t>(GetPropW(w.top,lg_farea::chrome_prop))==value) return;
        if(SetPropW(w.top,lg_farea::chrome_prop,reinterpret_cast<HANDLE>(value)) && marks_told<12) {
            ++marks_told; wchar_t row[180]{}; swprintf_s(row,L"window %u: marked for the DWM fake glass: title rows %ld px %s, %s, frosted stair %s",w.ordinal,band,clear_title ? L"clear (our glass)" : plain_title ? L"untinted" : L"tinted",dark ? L"dark" : L"light",plain ? L"untinted" : L"tinted"); note(row); }
    } catch(...) {}
}
inline void area_tick(Window& w) {
    if(w.area_failed || IsIconic(w.top)) return;
    const ULONGLONG now=GetTickCount64();
    if(!w.area) {
        lg_farea::report=[](wchar_t const* what) noexcept { try { note(what); } catch(...) {} };
        try { w.area=std::make_unique<lg_farea::Area>(w.top); } catch(...) { fault(L"file area"); w.area_failed=true; return; }
        w.area_walked=w.area_swept=now; mark(w);
        wchar_t row[120]{}; swprintf_s(row,L"window %u: file area clear (%u panes)",w.ordinal,w.area->pane_count()); note(row);
        return;
    }
    if(now-w.area_walked>=500) { w.area_walked=now; w.area->walk(); mark(w); }
    w.area->clear_held();
    if(now-w.area_swept>=w.area->sweep_every()) { w.area_swept=now; const unsigned n=w.area->sweep(); if constexpr(lg_census::on) { ++lg_census::w_sweeps; if(n) ++lg_census::w_sweeps_cleared; } }
}
// A window let go (switched off, faulted) while its repaint after a resize is still due gets it at
// once: the S9 gate's window, put back to its size 100 ms before the family was switched off, kept
// its navigation pane blank (2026-11-28, paint check 2).
inline void repaint_due(Window& w) noexcept {
    if(w.repaint_at<=0) return; w.repaint_at=0;
    if(IsWindow(w.top)) { const BOOL done=RedrawWindow(w.top,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME);
        if(repaints_told<12) { ++repaints_told; note(done ? L"window repainted as its glass was let go after a resize" : L"window repaint as its glass was let go failed"); } }
}
inline void tick();
inline void ensure_timer() {
    if(!here || here->timer) return;
    try { here->timer=MD::DispatcherQueue::GetForCurrentThread().CreateTimer(); here->interval=0; set_interval(250);
        here->timer.Tick([](auto const&,auto const&) { try { tick(); } catch(...) { fault(L"timer"); } }); here->timer.Start(); } catch(...) { fault(L"timer start"); }
}
inline thread_local ULONG64 census_last_cycles{};
inline void tick() {
    if(!here || ticking) return;
    ticking=true; struct Done { ~Done() { ticking=false; } } done;
    struct Census {
        ULONG64 from=lg_census::on ? lg_census::thread_cycles() : 0;
        Census() { if constexpr(lg_census::on) { if(census_last_cycles) lg_census::w_thread_cycles+=from-census_last_cycles; census_last_cycles=from; ++lg_census::w_ticks; } }
        ~Census() { if constexpr(lg_census::on) { const auto to=lg_census::thread_cycles(); lg_census::w_tick_cycles+=to-from; lg_census::w_thread_cycles+=to-census_last_cycles; census_last_cycles=to; } }
    } census;
    here->refresh(); lg_flyout::style_override=&here->style; lg_flyout::generation_override=&here->generation;
    if(!allowed || faults>=fault_limit) {
        // Switched off: the windows stay followed, native, and get their glass again when it is
        // switched on. Faulted: they are let go.
        const bool faulted=faults>=fault_limit;
        unsigned glass=0,left=0; for(auto& w:here->windows) { if(w->surface || w->bare) { ++glass; if(!finish(*w)) ++left; } drop_area(*w); drop_fills(*w); w->area_failed=false; repaint_due(*w); if(faulted) summarize(*w); }
        if(glass) { wchar_t row[160]{}; swprintf_s(row,L"family %s: %u windows native again, %u with a plane or fill not given back",faulted ? L"faulted" : L"off",glass,left); note(row); }
        if(faulted) here->windows.clear();
        else here->windows.erase(std::remove_if(here->windows.begin(),here->windows.end(),[](auto const& w){ return !w->grid.get() || !IsWindow(w->top); }),here->windows.end());
        lg_wmenu::chrome_live=0; lg_flyout::chrome_hold::tell(0); release_devices(); set_interval(500); return;
    }
    bool moved=false;
    // M6 S4b: the mode switched (explorer_windows=on|fake): each window's glass or fake mode let go,
    // then made again in the other.
    const bool want_fake=fake;
    for(auto& w:here->windows) if((w->surface && want_fake) || (w->bare && !want_fake)) {
        if(!finish(*w)) note(L"mode switched: a plane or fill not given back"); repaint_due(*w); w->glass_ms=-1; w->seen_at=lg_flyout::qms();
        if(mode_notes<6) { ++mode_notes; note(want_fake ? L"mode switched to fake: the window's glass let go" : L"mode switched to glass: the fake mode let go"); }
    }
    std::vector<Window*> walk; for(auto& owned:here->windows) walk.push_back(owned.get());
    for(Window* owned:walk) {
        auto& w=*owned; auto grid=w.grid.get();
        if(!grid || !IsWindow(w.top)) { finish(w); drop_area(w); drop_fills(w); summarize(w); continue; }
        if(w.gave_up) continue;
        try {
            // Test build: the fault comes once the glass is up, so its plane has to be given back (S8).
            if(lg_surfaces::fault_test(lg_surfaces::explorer_windows) && w.surface && w.surface->presents>0) throw winrt::hresult_error(E_FAIL,L"fault test");
            if(want_fake) {
                if(!w.bare) {
                    if(!grid.IsLoaded() || IsIconic(w.top) || !lg_wmenu::shown(w.top) || !here->settings.enabled) continue;
                    w.bare=std::make_unique<Bare>(grid,w.top,w.island,fills_of(w,grid));
                }
                if(!w.bare->tick(here->settings)) { finish(w); drop_area(w); drop_fills(w); if(!IsWindow(w.top)) { summarize(w); w.gave_up=true; } continue; }
                if(w.glass_ms<0) { w.glass_ms=lg_flyout::qms()-w.seen_at; wchar_t row[100]{}; swprintf_s(row,L"window %u: fills given way %.1f ms after it was seen (fake mode)",w.ordinal,w.glass_ms); note(row); }
                area_tick(w);
                continue;
            }
            if(!w.surface) {
                if(!grid.IsLoaded() || IsIconic(w.top) || !lg_wmenu::shown(w.top)) continue;
                if(!here->settings.enabled || !here->settings.capture_consent || !here->settings.valid()) continue;
                std::shared_ptr<lg_runtime::CapturePolicy> lease;
                { std::lock_guard hold(lg_runtime::SwitcherHost::shared.policies_mutex);
                  if(auto* policies=lg_runtime::SwitcherHost::shared.policies) lease=policies->acquire(w.top); }
                if(!lease) continue; // no session yet
                ensure_device();
                w.surface=std::make_unique<Surface>(grid,w.top,w.island,here->device,*here->cache,std::move(lease),fills_of(w,grid));
            }
            const unsigned resized=w.surface->resizes;
            // Held by a menu or tooltip of this thread, or by Snap layouts (any thread, lg_flyout::chrome_hold).
            const auto result=w.surface->tick(here->settings,moved,lg_flyout::qms()<lg_wmenu::chrome_hold_until || lg_flyout::chrome_hold::holding());
            if(result==Surface::Tick::gone) { finish(w); drop_area(w); drop_fills(w); if(!IsWindow(w.top)) { summarize(w); w.gave_up=true; } continue; }
            if(result==Surface::Tick::rebuild) { finish(w); w.repaint_at=lg_flyout::qms()+250; if(++w.restarts%50==0) note(L"chrome rebuilt 50 more times (another monitor or scale)"); moved=true; continue; }
            if(w.surface->resizes!=resized) {
                w.repaint_at=lg_flyout::qms()+250; ++w.resizes;
                if(resizes_told<4 || w.resizes%200==0) { ++resizes_told; wchar_t row[120]{}; swprintf_s(row,L"window %u: glass resized in place (%u times)",w.ordinal,w.resizes); note(row); }
            }
            // After a resize (a snap made the chrome's glass again on every size step, until 2026-12-05), the
            // window's classic panes were left blank: the navigation pane and the file list drew again only on a
            // forced repaint (2026-11-28: 6 of 6 snaps with the chrome glass on, 0 of 6 with it off). Once the size
            // has held for 250 ms and the glass is up, the window is invalidated to paint again.
            if(w.repaint_at>0 && w.surface->presents>0 && lg_flyout::qms()>=w.repaint_at) {
                w.repaint_at=0; const BOOL done=RedrawWindow(w.top,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME);
                if(repaints_told<6) { ++repaints_told; note(done ? L"window repainted after a resize" : L"window repaint after a resize failed"); }
            }
            if(w.glass_ms<0 && w.surface->presents>0) { w.glass_ms=lg_flyout::qms()-w.seen_at; wchar_t row[100]{}; swprintf_s(row,L"window %u: glass %.1f ms after it was seen",w.ordinal,w.glass_ms); note(row); }
            if(w.surface->presents>0) { const ULONG64 a0=lg_census::on ? lg_census::thread_cycles() : 0; area_tick(w); if constexpr(lg_census::on) lg_census::w_area_cycles+=lg_census::thread_cycles()-a0; }
        } catch(...) { fault(L"tick"); const bool had=w.surface!=nullptr; if(!finish(w)) note(L"after the fault: a plane or fill not given back"); else if(had) note(L"after the fault: native again, plane removed"); drop_area(w); drop_fills(w); repaint_due(w); w.gave_up=true; if(w.glass_ms<0) w.native_why=L"fault"; }
    }
    here->windows.erase(std::remove_if(here->windows.begin(),here->windows.end(),[](auto const& w){ return !w->surface && !w->bare && !w->area && !w->fills && (!w->grid.get() || !IsWindow(w->top)); }),here->windows.end());
    // A minimized or hidden window does not hold a menu back (its surface skips its tick then).
    { unsigned live=0; for(auto const& w:here->windows) if(w->surface && w->surface->excluding() && !IsIconic(w->top) && lg_wmenu::shown(w->top)) ++live; lg_wmenu::chrome_live=live; lg_flyout::chrome_hold::tell(live); }
    if(moved) here->moved_at=GetTickCount64();
    // Every frame while a window is shown (the live backdrop changes, a window moves); slow without one.
    // With a fake mode window: 100 ms, its file area's sweep.
    bool any_bare=false; for(auto const& w:here->windows) any_bare=any_bare || w->bare;
#ifdef LG_RUNTIME_QUIET
    // Quiet drawing: every frame only while a window's glass is busy (a draw due, the pointer on it, a move); 16 ms
    // between, for a backdrop that starts to move.
    bool busy=moved || GetTickCount64()-here->moved_at<500; for(auto const& w:here->windows) busy=busy || (w->surface && w->surface->busy());
    set_interval(any_surface() ? (busy ? lg_runtime::dispatch_interval_ms : 16u) : any_bare ? 100 : 250);
#else
    set_interval(any_surface() ? lg_runtime::dispatch_interval_ms : any_bare ? 100 : 250);
#endif
    if(!any_surface() && here->windows.empty()) release_devices();
}
// From S3's CommandBar catch (lg_wmenu::chrome_seen), on the window's thread: a File Explorer window's
// main command bar loaded, so its chrome is followed.
inline void seen(MX::Controls::CommandBar const& bar) noexcept {
    try {
        if(!allowed || faults>=fault_limit || bar.Name()!=L"FileExplorerCommandBar") return;
        auto xr=bar.XamlRoot(); if(!xr) return;
        auto grid=xr.Content().try_as<MX::Controls::Grid>(); if(!grid || grid.RowDefinitions().Size()<3) { if(windows_seen<4) note(L"a command bar's root is not the chrome's three-row grid"); return; }
        const HWND top=reinterpret_cast<HWND>(static_cast<intptr_t>(xr.ContentIslandEnvironment().AppWindowId().Value));
        wchar_t cls[64]{}; if(!IsWindow(top) || !GetClassNameW(top,cls,64) || wcscmp(cls,L"CabinetWClass")!=0) { if(windows_seen<4) note(L"a command bar's window is not a File Explorer window"); return; }
        // The chrome's island: the window's child of that class as large as the XAML root.
        const float s=float(GetDpiForWindow(top))/96; const auto size=xr.Size();
        struct Find { float w,h; HWND found; } find{float(size.Width)*s,float(size.Height)*s,nullptr};
        EnumChildWindows(top,[](HWND c,LPARAM p)->BOOL { auto& f=*reinterpret_cast<Find*>(p); wchar_t n[96]{};
            if(!GetClassNameW(c,n,96) || wcscmp(n,lg_wmenu::island_class)!=0) return TRUE;
            RECT r{}; if(GetWindowRect(c,&r) && std::abs(float(r.right-r.left)-f.w)<=3 && std::abs(float(r.bottom-r.top)-f.h)<=3) { f.found=c; return FALSE; } return TRUE; },LPARAM(&find));
        if(!find.found) { if(windows_seen<4) note(L"a File Explorer window's chrome island not found"); return; }
        if(!here) here=new Host{};
        for(auto const& w:here->windows) if(w->grid.get()==grid) return;
        auto w=std::make_unique<Window>(); w->grid=winrt::make_weak(grid); w->top=top; w->island=find.found; w->seen_at=lg_flyout::qms(); w->ordinal=++windows_seen;
        if(w->ordinal<=12) { wchar_t row[160]{}; swprintf_s(row,L"window %u followed: chrome %.1fx%.1f DIP, %u rows",w->ordinal,size.Width,size.Height,unsigned(grid.RowDefinitions().Size())); note(row); }
        here->windows.push_back(std::move(w));
        ensure_timer(); set_interval(lg_runtime::dispatch_interval_ms);
    } catch(...) { fault(L"seen"); }
}
// On the taskbar's thread at every runtime tick, before lg_wmenu::tick: whether the family runs. Its
// windows are reached through S3's CommandBar style (lg_wmenu), which is placed while this family
// runs, with context_menus on or off (S8); a fault in either family leaves the other.
// fake_mode: surfaces explorer_windows=fake (M6 S4b).
inline void tick(bool on,bool fake_mode) {
    allowed=on && faults<fault_limit; fake=fake_mode;
    lg_wmenu::chrome_seen=allowed ? &seen : nullptr;
}
inline void stop() noexcept { allowed=false; lg_wmenu::chrome_seen=nullptr; }
}
