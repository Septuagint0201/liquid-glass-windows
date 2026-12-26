// Shell glass TAP, loaded into Start (StartMenuExperienceHost), Search (SearchHost) or
// ShellExperienceHost (Notification Center, Quick Settings) by shell_glass_host.exe through
// InitializeXamlDiagnosticsEx. These hosts are AppContainers and may not capture the screen (M3 S2,
// M4 S1), so capture and rendering are in the host; this TAP only:
//   - finds its target's elements (target from the initialization data) and releases the
//     diagnostics (M3 S1, S3);
//   - frame mode (Start, Search): puts a plane above the frame's acrylic border carrying the host's
//     composition surface, pixel for pixel, clipped to the border's corner radius (M3 S3);
//   - window mode (Notification Center, Quick Settings, M4 S3): puts one plane into the Grid the
//     cards slide inside (#RootGrid), stretched to the window's edges so that it never moves, and
//     reports the cards as islands (the host draws them as rounded shapes of one glass);
//   - on request hides the native acrylic (frame: opacity 0; window: the cards' Background cleared)
//     and sets the CoreWindow's display affinity (only the window's own process can), on the
//     shell host's UI thread;
//   - under the glass, takes the native outline away and rounds the elements inside (reshape_one);
//   - while tracked, reports the plane's position and the islands on every frame
//     (CompositionTarget::Rendering): the opening slides run no layout pass (M3 S3, M4 S2);
//   - gives everything back (plane, acrylic, affinity) when asked, or by itself when the host's
//     heartbeat stops, so a host that died never leaves a shell window without its background.
// Notes go to %TEMP%\LiquidGlass-shell-glass.txt, which in an AppContainer is the package's AC\Temp.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <ocidl.h>
#include <xamlom.h>
#include <windows.ui.composition.interop.h>
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <cwctype>
#include <unordered_map>
#include <utility>
#include <vector>
#include "../../liquid-glass-taskbar/visual_element_strings.hpp"
#include "shell_glass_shared.hpp"
using namespace winrt;
namespace X=winrt::Windows::UI::Xaml;
namespace C=winrt::Windows::UI::Composition;

namespace {
// Kept under 1 MB (code review S5, 2026-12-03): moved to .old (replacing it) when it passes that, as the hosts' logs are.
void note(std::wstring const& text) {
    wchar_t temp[MAX_PATH]{}; GetTempPathW(MAX_PATH,temp);
    const std::wstring path=std::wstring(temp)+L"LiquidGlass-shell-glass.txt";
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a) && (a.nFileSizeHigh || a.nFileSizeLow>(1u<<20)))
        MoveFileExW(path.c_str(),(path+L".old").c_str(),MOVEFILE_REPLACE_EXISTING);
    FILE* file{}; if(_wfopen_s(&file,path.c_str(),L"a, ccs=UTF-8") || !file) return;
    SYSTEMTIME t; GetLocalTime(&t); fwprintf(file,L"%02u:%02u:%02u.%03u %ls\n",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,text.c_str()); fclose(file);
}
unsigned long long field(std::wstring const& data,wchar_t const* key) {
    const auto at=data.find(key); return at==std::wstring::npos ? 0 : std::wcstoull(data.c_str()+at+wcslen(key),nullptr,16);
}
std::wstring text_field(std::wstring const& data,wchar_t const* key) {
    const auto at=data.find(key); if(at==std::wstring::npos) return {};
    const auto from=at+wcslen(key),to=data.find(L';',from); return data.substr(from,to==std::wstring::npos ? std::wstring::npos : to-from);
}
// The target's CoreWindow in this process (a jump list's: the one shown, its title going on with
// its app's name).
HWND own_window(lg_shell::Target const& target) { return lg_shell::find_window(target,GetCurrentProcessId()); }
// Under the glass (M4 S4 review, 2026-11-21): no native outline, and the elements inside
// a panel round.
//   - Outline: an element that covers most of the panel and whose stroke runs along the panel's
//     edge loses it (transparent brush); dividers keep theirs.
//     Window mode also takes the card's own stroke thickness to 0, so what was inside it reaches
//     the edge. In frame mode the hidden frame's 1 px stroke left the tint above it (Start's
//     #AcrylicOverlay, Search's #LayerBorder) 1 px short of the edge, an untinted ring round the
//     glass: a filled element that close to an edge is taken out to it (margin).
//   - Corners: an element clear of the panel's edges that already has round corners gets rounder:
//     its round corners become capsule ends when they are alike and its shorter side is at most
//     capsule_side, otherwise at least the panel's radius. Only panels, Borders and
//     ContentPresenters (what draws a template's background), not Controls, so a template part's
//     binding to its control's radius is never in the way.
//   - The glass's shape (lg_shell::radius_step, 2026-11-21: in the round preset a larger
//     corner and a panel larger by what its corners need, and the native parts at the corners
//     cleaned up). For each candidate radius the walk measures how much larger the panel must be
//     for every drawn element clear of the edges to stay inside the arc, and the host chooses.
//     A filled element along an edge (a tint) is taken out to the glass's edge, that growth
//     included, and its corners on two edges get the glass's radius. The native shadow goes (as
//     for the taskbar's flyouts, M2): the panel's and its ancestors' ThemeShadow, and a
//     #DropShadow border the size of the panel.
// Walked on the UI thread in slices of at most 1.5 ms (the plane's position is read on that thread
// every frame), again after layout passes and shape changes, and given back with the native acrylic.
constexpr double edge_slack=1.6,capsule_side=56;
struct Shaped {
    // The element, held (2026-12-05): with a weak reference only, XAML let an unnamed element's wrapper go
    // between walks (Quick Settings' main page's upper area, a Border with no name), the reference failed
    // and the record was dropped; the next walk got a new wrapper at another address, found the element
    // outside its card by the margin set here and left it there, placed for a glass long gone. Held, its
    // wrapper and its address stay, and what was set is given back. Let go once it has been out of the
    // live tree for a while (let_go, below).
    winrt::weak_ref<X::FrameworkElement> element; X::FrameworkElement held{nullptr}; ULONGLONG unloaded_at{};
    X::CornerRadius original{},applied{}; X::Media::Brush stroke{nullptr}; X::Thickness margin{},margin_applied{},thickness{};
    bool rounded{},cleared{},snapped{},thinned{}; double width{},height{};
    double base[4]{}; // a taken-out element's insets as its own margin put it (left, top, right, bottom)
    X::Thickness padding{},padding_applied{}; bool padded{}; // a taken-out container's padding (its content stays)
    double reach[4]{}; bool flush[4]{}; unsigned out_walk{}; bool rigid{}; // its growth per side, its sides on the edge, the walk; rigid: it moved instead
    double check_inset[4]{}; unsigned checks{}; ULONGLONG check_at{}; // where walks found it off its place, how often, since when (moved only once it stays there)
    double width_own{NAN},height_own{NAN},grown_w{},grown_h{}; bool sized{},logged{}; // its own Width/Height (NaN: by layout), and what was added
    bool footer{}; // Quick Settings' footer, out to the glass's sides: its content is placed by the glass
    int card{-1}; // a taken-out element's card (its glass's growth is what it must reach)
    double seen_radius{-1},seen_grow[4]{}; // the card's glass when a walk last placed it (M4 S8)
    // Moved within the layout (Quick Settings' centred groups, its footer buttons): its own margin and
    // the one set. Kept apart from the taking out above, which would read a moved element as taken out.
    bool moved{}; X::Thickness moved_margin{},moved_applied{};
    double moved_top{},moved_bottom{}; // a footer button's place before it was moved (from the divider, from the card's bottom)
    X::Media::Brush acrylic{nullptr}; bool unfilled{}; // native acrylic inside a card, cleared while the glass is up
    X::DependencyProperty bg_property{nullptr}; int64_t bg_token{}; // told when the shell sets that acrylic again
    bool unclipped{}; // its corners square while a tint inside it goes out past it (rounded, it clips what it holds)
    // A corner on two of the glass's edges that needs more than XAML gives (a CornerRadius is at most half the
    // element's height): its composition visual clipped to a rounded rectangle with the glass's radius instead.
    bool arc{}; winrt::Windows::UI::Composition::CompositionClip arc_native{nullptr}; float arc_box[5]{};
    X::Media::Shadow shadow{nullptr}; double opacity{1}; bool unshadowed{},faded{};
};
Shaped shaped_for(X::FrameworkElement const& fe) { Shaped s; s.element=winrt::make_weak(fe); s.held=fe; return s; }
// How far the centre of the glass's corner arc (radius R) may lie from the panel's corner, along
// both axes, for an element's corner at insets ix, iy with its own radius rho to stay inside the
// arc, at least `clearance` inside it. The element's arc centre is (ix + rho, iy + rho); it has to
// lie within R - clearance - rho of the glass's arc centre wherever it is nearer the corner than
// that centre.
// The element is in the corner only while the glass's arc centre lies past its arc centre on both
// axes; with the centre at or before it on either axis, the straight edge holds it. (Until
// 2026-11-22 an element near one edge far along the other counted: Quick Settings' battery button,
// 4.8 DIP from the left edge and 289 below the top, set the top-left corner's need.)
double arc_room(double ix,double iy,double rho,double R,double clearance) {
    const double inner=std::max(0.0,R-clearance);
    rho=std::clamp(rho,0.0,inner); const double m=inner-rho,lo=std::min(ix,iy)+rho,hi=std::max(ix,iy)+rho;
    if(hi-lo>=m) return hi;
    const double s=lo+hi; return std::max(hi,(s+std::sqrt(std::max(0.0,s*s-2*(lo*lo+hi*hi-m*m))))/2);
}
// How far from the glass's side an outer rounded button of radius rho, its bottom from_bottom DIP
// above the glass's bottom, must sit for a corner of radius R with the clearance inside its arc.
// With 1 DIP to spare: layout rounds to device pixels (0.8 DIP at 125 %), and placed exactly, the
// footer buttons sat 0.3 DIP lower than planned and the radius came out at 64 (M4 S5).
double corner_side(double R,double rho,double from_bottom,double clearance) {
    if(R<=0) return 0.0;
    from_bottom=std::max(0.0,from_bottom-1.0);
    for(double x=0;x<=R;x+=0.25) if(R-arc_room(x,from_bottom,rho,R,clearance)<=0.0) return x+1.0;
    return R;
}
struct Shape {
    X::Controls::Grid grid{nullptr}; X::Controls::Border border{nullptr}; X::Controls::ContentPresenter presenter{nullptr};
    X::Controls::StackPanel stack{nullptr}; X::Controls::RelativePanel relative{nullptr};
    explicit Shape(X::DependencyObject const& o) {
        if((grid=o.try_as<X::Controls::Grid>())) return;
        if((border=o.try_as<X::Controls::Border>())) return;
        if((presenter=o.try_as<X::Controls::ContentPresenter>())) return;
        if((stack=o.try_as<X::Controls::StackPanel>())) return;
        relative=o.try_as<X::Controls::RelativePanel>();
    }
    explicit operator bool() const { return grid || border || presenter || stack || relative; }
    template<class F> decltype(auto) visit(F&& f) const {
        if(grid) return f(grid); if(border) return f(border); if(presenter) return f(presenter); if(stack) return f(stack); return f(relative);
    }
};
bool same(X::CornerRadius const& a,X::CornerRadius const& b) {
    return std::abs(a.TopLeft-b.TopLeft)<0.01 && std::abs(a.TopRight-b.TopRight)<0.01 && std::abs(a.BottomRight-b.BottomRight)<0.01 && std::abs(a.BottomLeft-b.BottomLeft)<0.01;
}
bool same(X::Thickness const& a,X::Thickness const& b) {
    return std::abs(a.Left-b.Left)<0.01 && std::abs(a.Top-b.Top)<0.01 && std::abs(a.Right-b.Right)<0.01 && std::abs(a.Bottom-b.Bottom)<0.01;
}
X::CornerRadius rounder(X::CornerRadius const& c,double w,double h,double panel_radius) {
    const double side=std::min(w,h),cap=side/2;
    // Even: the round corners are all alike (Quick Settings' split tiles are two halves, each
    // round on its outer side only; as capsule ends they make one capsule).
    const double corners[4]{c.TopLeft,c.TopRight,c.BottomRight,c.BottomLeft}; double first{}; bool even{true};
    for(double r:corners) if(r>0) { if(first==0) first=r; else even=even && std::abs(r-first)<0.01; }
    auto up=[&](double r){ return r<=0 ? 0.0 : (even && side<=capsule_side) ? cap : std::min(cap,std::max(r,panel_radius)); };
    return {up(c.TopLeft),up(c.TopRight),up(c.BottomRight),up(c.BottomLeft)};
}
// A notification's plate in Notification Center (#ItemOpaquePlating, 4 DIP natively): 20 DIP, at most 0.4 of its shorter
// side, so a one-line notification (28 DIP tall) stays a card and never becomes a pill (2026-12-10). Was 8 DIP (the
// card's own radius, rounder() without capsule ends) until 2026-12-22, when the owner found it too small beside the
// glass's round shapes. Never less than the plate's own. Not laid out yet (w or h under 1): 20 DIP.
constexpr double plate_radius=20,plate_share=0.4;
X::CornerRadius plate_corners(X::CornerRadius const& c,double w,double h) {
    const double most=w>=1 && h>=1 ? std::min(plate_radius,std::min(w,h)*plate_share) : plate_radius;
    auto up=[&](double r){ return r<=0 ? 0.0 : std::max(r,most); };
    return {up(c.TopLeft),up(c.TopRight),up(c.BottomRight),up(c.BottomLeft)};
}
// A window-mode card's own fill and corner: a Grid (Notification Center, Quick Settings), a Border
// (a banner, a jump list: M5b S5), another Panel or a Control.
X::Media::Brush card_fill(X::FrameworkElement const& fe) {
    if(auto b=fe.try_as<X::Controls::Border>()) return b.Background();
    if(auto p=fe.try_as<X::Controls::Panel>()) return p.Background();
    if(auto c=fe.try_as<X::Controls::Control>()) return c.Background();
    return nullptr;
}
void set_card_fill(X::FrameworkElement const& fe,X::Media::Brush const& brush) {
    if(auto b=fe.try_as<X::Controls::Border>()) b.Background(brush);
    else if(auto p=fe.try_as<X::Controls::Panel>()) p.Background(brush);
    else if(auto c=fe.try_as<X::Controls::Control>()) c.Background(brush);
}
double card_corner(X::FrameworkElement const& fe) {
    if(auto b=fe.try_as<X::Controls::Border>()) return b.CornerRadius().TopLeft;
    if(auto g=fe.try_as<X::Controls::Grid>()) return g.CornerRadius().TopLeft;
    if(auto c=fe.try_as<X::Controls::Control>()) return c.CornerRadius().TopLeft;
    return 0;
}
struct StartMenus;
// Everything below lives on the shell host's UI thread once made.
struct Plane {
    std::shared_ptr<StartMenus> menus;   // Start: the glass behind its menus (start_menus.hpp)
    // Frame mode: the acrylic border and its parent. Window mode: the cards, their saved
    // backgrounds, and the Grid the plane goes into.
    X::Controls::Border acrylic{nullptr}; X::Controls::Panel parent{nullptr};
    std::array<X::FrameworkElement,lg_shell::max_islands> cards{nullptr,nullptr,nullptr};
    std::array<X::Media::Brush,lg_shell::max_islands> backgrounds{nullptr,nullptr,nullptr};
    // M5b S5 (banners): the cards' names, found again under the plane's Grid when a card is gone.
    std::array<std::wstring,lg_shell::max_islands> card_names{}; bool cards_change{}; unsigned card_swaps{};
    // M5b S5 (banners, Target::clear_cover): the fills over the glass set aside with the card's, and
    // how many were written down.
    bool clear_cover{}; std::vector<std::pair<X::FrameworkElement,X::Media::Brush>> covers; unsigned covers_told{};
    // A card with no children (a banner's #ToastBackgroundBorder2) is hidden by its Opacity, kept here
    // (-1: hidden by its fill): the banner control sets its acrylic Background again for each banner,
    // over the transparent one (S5's check: the native acrylic, its corners ours, covered the glass).
    std::array<double,lg_shell::max_islands> opacities{-1,-1,-1};
    // Fills the shell set again while the glass was up (keep_cleared), written down; one check queued.
    unsigned refills_told{}; std::atomic<bool> refilling{};
    bool plane_in_frame{},frame_slides{}; unsigned layouts_told{}; // M5b S5: Target::plane_in_frame, and layout lines written; Target::frame_slides
    X::Controls::Grid plane{nullptr}; C::SpriteVisual sprite{nullptr}; C::CompositionRoundedRectangleGeometry geometry{nullptr};
    winrt::event_token sized{},laid{},rendering{}; bool tracking{}; double radius{8},opacity{1}; bool hidden{},window_mode{};
    // Layout passes since the last frame while shown, and what our reactions changed in them; past 24
    // our reactions wait for the next frame (M4 S8, 2026-11-23: dragging a volume mixer slider
    // to 100 ended ShellExperienceHost four times with XAML's layout cycle error 0x88000FA8).
    unsigned passes{},margin_moves{},walk_changes{},bursts{}; bool held{};
    unsigned corner_told{}; // Quick Settings' corner changes after the first walk, written down (M4 S8 diagnostics)
    // The reshaping (above): what was changed, keyed by the element's identity; the walk in
    // progress (element, panel: -1 the frame, else the card); dirty after a layout pass.
    std::unordered_map<void*,Shaped> shaped; X::Media::SolidColorBrush clear{nullptr};
    // settling: a container above moved its content in this walk, so this element is read where it
    // was before that (not taken out this walk; the next walk sees it in its new place).
    struct Pending { X::DependencyObject at{nullptr}; int index{}; std::array<double,4> clip{-1e9,-1e9,1e9,1e9}; bool anchored{},settling{}; };
    unsigned moved_content{}; // changes this walk that move an element's content (counted to mark its children settling)
    unsigned walk_moved{}; // moved_content when the walk began
    std::weak_ptr<Plane> self; // for callbacks the shell makes later
    // Notification Center's notification plates (#ItemOpaquePlating), as the shell adds them (keep_plates, 2026-12-21).
    struct PlateInbox { std::mutex lock; std::vector<com_ptr<::IInspectable>> added; };
    std::shared_ptr<PlateInbox> plate_inbox{std::make_shared<PlateInbox>()};
    std::vector<winrt::weak_ref<X::Controls::Border>> plates; unsigned plates_kept{},plates_told{};
    // Notification Center's list (its ScrollViewer, found by the walk) and the clip that trims it to the glass (keep_list).
    bool nc{}; int list_card{-1}; winrt::weak_ref<X::Controls::ScrollViewer> list; bool list_clipped{},list_told{};
    winrt::Windows::UI::Composition::CompositionClip list_native{nullptr}; winrt::Windows::UI::Composition::CompositionRoundedRectangleGeometry list_shape{nullptr}; float list_box[5]{};
    // Quick Settings' page switches (M4 S5): the card's height as last walked; a new height is walked
    // at once, inside the layout pass, before the frame is drawn. On 2026-11-22, each switch between the
    // home page and a sub-page exposed native acrylic for 28 to 75 ms, with tints and centring updated
    // 30 to 400 ms later at the next walk.
    double page_h{-1}; unsigned page_switches{}; ULONGLONG switch_until{}; bool at_once{}; // at_once: in such a walk
    // The window's region (window mode), fitted on the UI thread: when the shell sets its own at a
    // resize, within the frame (it was checked every 50 ms, and the glass's growth was cut meanwhile).
    HWND window{}; RECT native_box{},our_box{}; bool region_ours{},region_queued{};
    std::vector<Pending> pending;
    struct { unsigned seen,outlines,snaps,corners,capsules,shadows,acrylics,deferred,details,slices; double ms; } counts{};
    unsigned walks{}; std::atomic<bool> dirty{},walking{}; std::atomic<ULONGLONG> walked_at{};
    // The shape: the channel (host's choice, the walk's measure), the measure being taken, and
    // in frame mode what the sprite and its clip were last set to.
    lg_shell::Channel* channel{};
    bool dump_layout{}; // Quick Settings: its first card's layout written to the notes once (no text, no media card)
    bool qs_layout{}; // Quick Settings: its layout centred in the glass and its footer placed by it
#ifdef LG_SHELL_NC_DIAG
    // Diagnostics build only (2026-12-21): Notification Center's notification plates, walk by walk and frame by frame.
    bool nc_diag{}; unsigned nc_dumps{},nc_rows{}; std::wstring nc_last;
#endif
    // Quick Settings' sub-pages (M4 S5): the page shown (#FullScreenPageRoot), since when, and its layout written once.
    void* page_key{}; ULONGLONG page_seen_at{}; bool page_dumped{}; int page_dumps{};
    // M4 S8: the music card's layout once per connection; the growth last published per card (a change
    // walks at once); walks asked for by taken-out elements left behind the glass's growth, and lines told.
    bool media_dumped{}; std::array<std::array<LONG,4>,lg_shell::max_islands> grow_seen{}; std::array<LONG,lg_shell::max_islands> radius_seen{}; unsigned lag_walks{},lag_told{};
    // 2026-12-05: lines told about taken-out elements whose record was lost (a margin not ours, a record
    // dropped for a dead element) and about stray tints taken as ours again.
    unsigned margin_told{},drop_told{},stray_told{};
    // Stray tints taken as ours again since the last shape (at most 8: a record that kept getting lost made
    // every walk take one again, ~6 walks a second on the 24H2 VM), and the elements let go (let_go).
    unsigned strays{}; ULONGLONG let_go_at{}; unsigned let_go_told{};
    // Quick Settings' card holds a Grid #RootGrid whose composition visual has an InsetClip (insets 0):
    // it cut everything taken out past the card's old box on the sub-pages (M4 S5). Its insets go out
    // by the glass's growth while the glass is up, and back after; native: the insets it had.
    C::InsetClip inner_clip{nullptr}; std::array<float,4> inner_native{}; bool inner_told{};
    // need[panel][corner][radius step]: corners top-left, top-right, bottom-right, bottom-left.
    std::array<std::array<std::array<double,lg_shell::radius_steps>,4>,lg_shell::max_islands> need{};
    std::array<std::array<std::wstring,4>,lg_shell::max_islands> culprit{}; // the element setting each corner's need at culprit_step
    int culprit_step{5}; // 28 DIP; Quick Settings: the radius its footer is placed for
    // The host's plan as this walk read it at its start (DIP x100), so a whole walk measures with one
    // plan and the host learns which (lg_shell::Channel::need_plan); walks that changed needs only, a
    // look again to confirm them (a few at most, then the host's own limit decides).
    std::array<std::array<LONG,4>,lg_shell::max_islands> walk_plan{}; unsigned confirms{};
    LONG margin_px{-1}; double clip_radius{-1}; std::array<double,4> clip_grow{-1,-1,-1,-1}; float sprite_w{},sprite_h{};
    // The glass's radius and growth per side (left, top, right, bottom) for a panel (frame mode:
    // 0); the native radius until chosen.
    struct GlassShape {
        double radius; std::array<double,4> grow; double native;
        bool round() const { return radius-native>0.5 || std::max({grow[0],grow[1],grow[2],grow[3]})>0.01; }
    };
    // A card's own corner radius as the shell set it, read once: it goes to 0 while the glass is up
    // (reshape_one) and the host goes on being told the native one.
    mutable std::array<double,lg_shell::max_islands> card_radius{-1,-1,-1};
    double card_native(int i) const {
        if(card_radius[i]<0 && cards[i]) card_radius[i]=card_corner(cards[i]);
        return std::max(0.0,card_radius[i]);
    }
    GlassShape shape(int index) const {
        const int i=std::max(0,index); const LONG r=channel ? channel->shape_radius[i] : 0;
        const double native=window_mode && cards[i] ? card_native(i) : radius;
        if(r<=0) return {native,{0,0,0,0},native};
        GlassShape g{r/100.0,{},native}; for(int s=0;s<4;++s) g.grow[s]=std::max(0.0,channel->shape_grow[i][s]/100.0);
        return g;
    }
};

// M5b S5 (banners, Target::clear_cover): fills drawn over the glass by elements other than the card,
// set aside with the card's and given back with it. Each element from the plane's Grid down to the
// card, and the card's later siblings covering at least 90 % of it.
std::wstring fill_text(X::Media::Brush const& b) {
    if(!b) return L"none";
    std::wstring t(winrt::get_class_name(b)); t=t.substr(t.rfind(L'.')+1);
    if(auto s=b.try_as<X::Media::SolidColorBrush>()) { const auto c=s.Color(); wchar_t m[24]; swprintf_s(m,L" #%02X%02X%02X%02X",c.A,c.R,c.G,c.B); t+=m; }
    return t;
}
bool fill_draws(X::Media::Brush const& b) {
    if(!b || b.Opacity()<=0) return false;
    if(auto s=b.try_as<X::Media::SolidColorBrush>()) return s.Color().A>0;
    return true;
}
void cover_one(Plane& p,X::FrameworkElement const& fe) {
    const auto b=card_fill(fe); if(!fill_draws(b)) return;
    for(auto const& c:p.covers) if(c.first==fe) return;
    p.covers.push_back({fe,b}); set_card_fill(fe,X::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0}));
    if(p.covers_told<16) { ++p.covers_told; wchar_t row[200]; swprintf_s(row,L"fill over the glass set aside: %ls #%ls %.1fx%.1f, %ls",std::wstring(winrt::get_class_name(fe)).c_str(),std::wstring(fe.Name()).c_str(),fe.ActualWidth(),fe.ActualHeight(),fill_text(b).c_str()); note(row); }
}
void set_covers(Plane& p,bool hide) {
    if(!p.clear_cover) return;
    if(!hide) { for(auto it=p.covers.rbegin();it!=p.covers.rend();++it) { try { if(it->first) set_card_fill(it->first,it->second); } catch(...) {} } p.covers.clear(); return; }
    for(int i=0;i<lg_shell::max_islands;++i) {
        auto const& card=p.cards[i]; if(!card) continue;
        for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(card);a && a!=p.parent;a=X::Media::VisualTreeHelper::GetParent(a)) if(auto fe=a.try_as<X::FrameworkElement>()) cover_one(p,fe);
        auto parent=X::Media::VisualTreeHelper::GetParent(card); if(!parent) continue;
        const int n=X::Media::VisualTreeHelper::GetChildrenCount(parent); bool after=false;
        const double cw=card.ActualWidth(),ch=card.ActualHeight();
        for(int j=0;j<n;++j) {
            auto child=X::Media::VisualTreeHelper::GetChild(parent,j);
            if(child==card) { after=true; continue; }
            auto fe=after ? child.try_as<X::FrameworkElement>() : nullptr; if(!fe || fe.Visibility()!=X::Visibility::Visible) continue;
            try { const auto o=fe.TransformToVisual(card).TransformPoint({0,0});
                const double ix=std::max(0.0,std::min(cw,o.X+fe.ActualWidth())-std::max(0.0,double(o.X))),iy=std::max(0.0,std::min(ch,o.Y+fe.ActualHeight())-std::max(0.0,double(o.Y)));
                if(cw>0 && ch>0 && ix*iy>=0.9*cw*ch) cover_one(p,fe); } catch(...) {}
        }
    }
}
// A card's acrylic hidden while the glass is up, and given back: a leaf card by its Opacity, a card
// with content by its fill (transparent, so it stays hit-testable). The leaf rule is for the targets
// whose acrylic is a leaf Border with the content in its later siblings (banners, jump lists:
// clear_cover). Elsewhere a card can be empty for a moment and filled later: Quick Settings' music
// card (#MediaTransportControlsRegion) taken at Opacity 0 so stayed blank, its content inside it
// (seen in the 2026-11-26 screenshot).
void hide_card(Plane& p,int i,X::FrameworkElement const& card) {
    const bool leaf=X::Media::VisualTreeHelper::GetChildrenCount(card)==0;
    if(leaf && !p.clear_cover) { static unsigned told=0; if(told<8) { ++told; note(L"card "+std::to_wstring(i)+L" #"+std::wstring(card.Name())+L" empty when hidden: its fill cleared, not its opacity"); } }
    if(leaf && p.clear_cover) { p.opacities[i]=card.Opacity(); card.Opacity(0); p.backgrounds[i]=nullptr; }
    else { p.opacities[i]=-1; p.backgrounds[i]=card_fill(card); set_card_fill(card,X::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0})); }
}
// While the glass is up, a fill the shell set again over ours (2026-11-26: after a Windows
// theme switch the native fill came back in Quick Settings, Notification Center and the banners, the
// cards' fills set anew from the new theme): taken anew, so the new theme's is the one given back,
// and cleared again. A leaf card hidden by its Opacity alike. On the UI thread, every 250 ms.
void keep_cleared(Plane& p) {
    if(!p.window_mode || !p.hidden) return;
    unsigned again=0; const X::Media::SolidColorBrush clear{winrt::Windows::UI::Color{0,0,0,0}};
    for(int i=0;i<lg_shell::max_islands;++i) if(auto card=p.cards[i]) {
        if(p.opacities[i]>=0) { if(card.Opacity()>0) { p.opacities[i]=card.Opacity(); card.Opacity(0); ++again; } }
        else if(auto b=card_fill(card); fill_draws(b)) { p.backgrounds[i]=b; set_card_fill(card,clear); ++again; }
    }
    for(auto& c:p.covers) if(c.first) if(auto b=card_fill(c.first); fill_draws(b)) { c.second=b; set_card_fill(c.first,clear); ++again; }
    if(again && p.refills_told<16) { ++p.refills_told; note(L"fills set again by the shell (a theme switch?): "+std::to_wstring(again)+L" cleared again"); }
}
void show_card(Plane& p,int i,X::FrameworkElement const& card) {
    if(p.opacities[i]>=0) { card.Opacity(p.opacities[i]); p.opacities[i]=-1; }
    else if(p.backgrounds[i]) set_card_fill(card,p.backgrounds[i]);
    p.backgrounds[i]=nullptr;
}
// M5b S5 (banners): a card is usable while it is loaded, shown and has a size. Otherwise the first
// shown element with one of its names under the plane's Grid takes its place: the old card gets its
// fill back, the new one loses its acrylic at once if the glass is up. On the UI thread.
bool card_usable(X::FrameworkElement const& c) {
    return c && c.IsLoaded() && c.Visibility()==X::Visibility::Visible && c.ActualWidth()>=1 && c.ActualHeight()>=1;
}
// Banners: the card's ancestors up to the plane's Grid are shown. A banner that has closed can leave
// its card loaded and Visible, at its last place, under a collapsed or transparent ancestor (2026-12-04:
// one banner after a stack of two had a second island under it, at the same place).
bool card_in_view(X::FrameworkElement const& c,X::Controls::Panel const& top) {
    if(!c || !top) return false;
    void* const goal=winrt::get_abi(top.as<winrt::Windows::Foundation::IUnknown>());
    auto at=X::Media::VisualTreeHelper::GetParent(c);
    for(int depth=0;at && depth<64;++depth) {
        if(winrt::get_abi(at.as<winrt::Windows::Foundation::IUnknown>())==goal) return true;
        if(auto e=at.try_as<X::UIElement>()) if(e.Visibility()!=X::Visibility::Visible || e.Opacity()<0.01) return false;
        at=X::Media::VisualTreeHelper::GetParent(at);
    }
    return false;
}
bool card_live(Plane const& p,X::FrameworkElement const& c) { return card_usable(c) && card_in_view(c,p.parent); }
// taken: the cards the other slots hold (stacked banners share one name: each slot takes another one).
X::FrameworkElement find_shown_card(X::DependencyObject const& at,std::wstring_view names,int depth,
    std::array<X::FrameworkElement,lg_shell::max_islands> const& taken) {
    if(!at || depth<0) return nullptr;
    if(auto fe=at.try_as<X::FrameworkElement>()) {
        if(fe.Visibility()!=X::Visibility::Visible) return nullptr;
        if(lg_shell::card_name_matches(names,fe.Name()) && fe.ActualWidth()>=1 && fe.ActualHeight()>=1 &&
           std::find(taken.begin(),taken.end(),fe)==taken.end()) return fe;
    }
    const int n=X::Media::VisualTreeHelper::GetChildrenCount(at);
    for(int i=0;i<n;++i) if(auto f=find_shown_card(X::Media::VisualTreeHelper::GetChild(at,i),names,depth-1,taken)) return f;
    return nullptr;
}
void refind_cards(Plane& p) {
    if(!p.cards_change || !p.parent) return;
    for(int i=0;i<lg_shell::max_islands;++i) {
        if(p.card_names[i].empty() || card_live(p,p.cards[i])) continue;
        std::array<X::FrameworkElement,lg_shell::max_islands> taken{nullptr,nullptr,nullptr};
        for(int j=0;j<lg_shell::max_islands;++j) if(j!=i && card_live(p,p.cards[j])) taken[j]=p.cards[j];
        auto found=find_shown_card(p.parent,p.card_names[i],40,taken);
        if(!found || found==p.cards[i]) continue;
        if(p.cards[i] && p.hidden) { try { show_card(p,i,p.cards[i]); } catch(...) {} }
        p.backgrounds[i]=nullptr; p.opacities[i]=-1; p.card_radius[i]=-1; p.cards[i]=found;
        if(p.hidden) { hide_card(p,i,found); set_covers(p,false); set_covers(p,true); }
        p.dirty=true;
        if(++p.card_swaps<=12) { wchar_t row[160]; swprintf_s(row,L"card %d found again (#%ls, %.1fx%.1f)%ls",i,std::wstring(found.Name()).c_str(),found.ActualWidth(),found.ActualHeight(),p.hidden ? L", its acrylic hidden" : L""); note(row); }
    }
}
// M5b S5 (banners): a leaf card's content is laid over it by its later siblings (#ToastGrid2 over
// #ToastBackgroundBorder2). They are walked with the card as their panel, cut to its box, so what
// lies in its corners is measured as a card's own content is (and shaped as a Notification Center
// toast's is). The first banner check measured nothing and took radius 52 on a 110 DIP card.
// They are walked as settling: measured and rounded inside, never taken out to the glass's edge.
// #ToastGrid2 (transparent, over the whole card) taken out by the growth moved instead (its parent
// places it at the top) and took the card with it: the glass 9 DIP taller for 155 ms at each banner
// until the walk put it back (S5's second check, 2026-11-25).
void push_overlays(Plane& p,X::FrameworkElement const& card,int index) {
    if(X::Media::VisualTreeHelper::GetChildrenCount(card)!=0) return;
    auto parent=X::Media::VisualTreeHelper::GetParent(card); if(!parent) return;
    const std::array<double,4> box{0.0,0.0,card.ActualWidth(),card.ActualHeight()};
    const int n=X::Media::VisualTreeHelper::GetChildrenCount(parent); bool after=false;
    for(int j=0;j<n;++j) {
        auto child=X::Media::VisualTreeHelper::GetChild(parent,j);
        if(child==card) { after=true; continue; }
        if(after) p.pending.push_back({child,index,box,false,true});
    }
}
// The native shadow on an element (its ThemeShadow), taken away and remembered.
void unshadow(Plane& p,X::UIElement const& ui) {
    auto shadow=ui.Shadow(); if(!shadow) return;
    void* const key=get_abi(ui.as<winrt::Windows::Foundation::IUnknown>());
    auto fe=ui.try_as<X::FrameworkElement>(); if(!fe) return;
    auto [it,added]=p.shaped.try_emplace(key,shaped_for(fe));
    if(!added && !it->second.element.get()) it->second=shaped_for(fe);
    it->second.shadow=shadow; it->second.unshadowed=true; ui.Shadow(nullptr); ++p.counts.shadows;
}

// Diagnostics (2026-11-22, Quick Settings' tinted areas drawn at the card's old edge): a class's
// short name and a brush, as text. (Asking for the cards' composition clips made hand-out visuals in
// the shell's tree; they had none, and the cause was the card's CornerRadius, so that is not asked.)
std::wstring short_class(winrt::Windows::Foundation::IInspectable const& o) {
    if(!o) return L"none"; std::wstring t(get_class_name(o)); if(const auto dot=t.rfind(L'.');dot!=std::wstring::npos) t=t.substr(dot+1); return t;
}
std::wstring brush_text(X::Media::Brush const& b) {
    if(!b) return L"none"; wchar_t text[120];
    if(auto solid=b.try_as<X::Media::SolidColorBrush>()) { const auto c=solid.Color(); swprintf_s(text,L"solid #%02X%02X%02X%02X x%.2f",c.A,c.R,c.G,c.B,b.Opacity()); }
    else swprintf_s(text,L"%ls x%.2f",short_class(b).c_str(),b.Opacity());
    return text;
}

bool is_acrylic(X::Media::Brush const& b) {
    if(!b) return false; const std::wstring type(get_class_name(b));
    return type.size()>=12 && type.compare(type.size()-12,12,L"AcrylicBrush")==0;
}
// The Background property of what a Shape holds (Grid, StackPanel and RelativePanel are Panels).
X::DependencyProperty background_property(Shape const& s) {
    if(s.border) return X::Controls::Border::BackgroundProperty();
    if(s.presenter) return X::Controls::ContentPresenter::BackgroundProperty();
    return X::Controls::Panel::BackgroundProperty();
}
// Whether a brush draws anything (a transparent fill only keeps an area hit-testable).
bool visible(X::Media::Brush const& b) {
    if(!b || b.Opacity()<=0) return false;
    if(auto solid=b.try_as<X::Media::SolidColorBrush>()) return solid.Color().A>0;
    return true;
}
// Quick Settings' layout in its glass (2026-11-22): center the buttons and footer row, as well as
// sub-page layouts such as Wi-Fi. The glass grows
// more to the left (23 DIP) than to the right (5), so #TogglesGroup and #SlidersGroup (each a
// fixed 360 DIP wide, centred in the card) move by half the difference to sit in the glass's middle.
// A margin moves them (-9 left, +9 right): their size, and so the card's measure, stays.
void centre_in_glass(Plane& p,X::FrameworkElement const& fe,Plane::GlassShape const& glass,std::array<double,4> const& grow) {
    const auto name=fe.Name(); if(name!=L"TogglesGroup" && name!=L"SlidersGroup") return;
    void* const key=get_abi(fe.as<winrt::Windows::Foundation::IUnknown>());
    auto it=p.shaped.find(key);
    if(it!=p.shaped.end() && !it->second.element.get()) { p.shaped.erase(it); it=p.shaped.end(); }
    bool known=it!=p.shaped.end() && it->second.moved;
    if(known && !same(fe.Margin(),it->second.moved_applied)) { it->second.moved=false; known=false; } // the shell set one of its own
    const double shift=glass.round() ? (grow[2]-grow[0])/2 : 0.0;
    const auto own=known ? it->second.moved_margin : fe.Margin();
    X::Thickness m=own; m.Left+=shift; m.Right-=shift;
    if(same(m,fe.Margin())) return;
    if(it==p.shaped.end()) it=p.shaped.emplace(key,shaped_for(fe)).first;
    auto& e=it->second; if(!e.moved) { e.moved_margin=own; e.moved=true; }
    e.moved_applied=m; fe.Margin(m); ++p.counts.snaps; ++p.moved_content;
    if(!e.logged) { e.logged=true; wchar_t row[160]; swprintf_s(row,L"  centred #%ls in the glass: moved %.1f DIP",std::wstring(name).c_str(),shift); note(row); }
}
// The footer's buttons (the footer row is taken out to the glass's sides with its divider): the
// outermost rounded elements inside it, each with its distance from the footer's content box (left,
// right: that stays whatever padding the footer is given), from the divider (top) and from the
// panel's bottom edge.
struct FooterButton { X::FrameworkElement element{nullptr}; double left{},right{},top{},bottom{}; };
std::vector<FooterButton> footer_buttons(X::FrameworkElement const& footer,X::FrameworkElement const& panel) {
    std::vector<FooterButton> found;
    Shape fs(footer); if(!fs) return found; // the main footer is a Grid, a sub-page's footer row a Border
    const auto pad=fs.visit([](auto const& e){ return e.Padding(); }); const double stroke=fs.visit([](auto const& e){ return e.BorderThickness(); }).Top;
    const double fw=footer.ActualWidth(),ph=panel.ActualHeight();
    std::vector<std::pair<X::DependencyObject,int>> stack{{footer,0}};
    while(!stack.empty()) {
        auto [at,depth]=stack.back(); stack.pop_back();
        if(depth>14) continue;
        if(auto ui=at.try_as<X::UIElement>(); ui && ui.Visibility()!=X::Visibility::Visible) continue;
        if(at!=footer) {
            Shape s(at); auto fe=at.try_as<X::FrameworkElement>();
            if(s && fe && fe.ActualWidth()>=16 && fe.ActualHeight()>=16) {
                const auto r=s.visit([](auto const& e){ return e.CornerRadius(); });
                if(r.TopLeft>0 || r.TopRight>0 || r.BottomRight>0 || r.BottomLeft>0) {
                    const auto in=fe.TransformToVisual(footer).TransformPoint({0,0}); const auto at_panel=fe.TransformToVisual(panel).TransformPoint({0,0});
                    found.push_back({fe,in.X-pad.Left,fw-pad.Right-(in.X+fe.ActualWidth()),in.Y-stroke,ph-(at_panel.Y+fe.ActualHeight())});
                    continue; // the outermost only: what it holds moves with it
                }
            }
        }
        const int32_t count=X::Media::VisualTreeHelper::GetChildrenCount(at);
        for(int32_t i=0;i<count;++i) stack.push_back({X::Media::VisualTreeHelper::GetChild(at,i),depth+1});
    }
    return found;
}
// An element's own transforms, as text (identity left out): its RenderTransform and Translation.
std::wstring transform_text(X::UIElement const& ui) {
    std::wstring t; wchar_t b[96];
    if(auto rt=ui.RenderTransform()) {
        if(auto tt=rt.try_as<X::Media::TranslateTransform>()) { if(tt.X()!=0 || tt.Y()!=0) { swprintf_s(b,L" RT(%.1f,%.1f)",tt.X(),tt.Y()); t+=b; } }
        else if(auto ct=rt.try_as<X::Media::CompositeTransform>()) { swprintf_s(b,L" RT(%.1f,%.1f s%.3f,%.3f)",ct.TranslateX(),ct.TranslateY(),ct.ScaleX(),ct.ScaleY()); t+=b; }
        else if(auto mt=rt.try_as<X::Media::MatrixTransform>()) { const auto m=mt.Matrix();
            if(m.M11!=1 || m.M12!=0 || m.M21!=0 || m.M22!=1 || m.OffsetX!=0 || m.OffsetY!=0) { swprintf_s(b,L" RT(m %.3f,%.3f,%.1f,%.1f)",m.M11,m.M22,m.OffsetX,m.OffsetY); t+=b; } }
        else t+=L" RT("+short_class(rt)+L")";
    }
    const auto tr=ui.Translation(); if(std::abs(tr.x)>0.01F || std::abs(tr.y)>0.01F) { swprintf_s(b,L" tr(%.1f,%.1f)",tr.x,tr.y); t+=b; }
    return t;
}
// clip: what a scrolling list lets show of this element (its viewports' intersection, left, top,
// right, bottom in the panel's coordinates). anchored: inside a footer placed by the glass's edges
// (above), so its insets count from the glass's edges, and more growth does not help it fit a corner.
void remember_plate(Plane& p,X::Controls::Border const& b);
void reshape_one(Plane& p,X::DependencyObject const& at,X::FrameworkElement const& panel,int index,bool is_panel,bool leaf,std::array<double,4> const& clip,bool anchored,bool settling) {
    auto fe=at.try_as<X::FrameworkElement>(); if(!fe) return;
    if(p.nc && !is_panel && !p.list.get()) if(auto scroller=at.try_as<X::Controls::ScrollViewer>(); scroller && scroller.Name()==L"ScrollViewer") { p.list=winrt::make_weak(scroller); p.list_card=index; }
    const auto glass=p.shape(index);
    // The growth Quick Settings' layout is placed for and measured with: the host's plan where it has
    // one (each side's growth whatever the radius, decided with the cards at rest), else the glass as
    // drawn. Placed for a passing shape, the footer was measured against another and the radius
    // fell to 12 (2026-11-22).
    std::array<double,4> placing=glass.grow; bool planned=false;
    if(p.channel && index>=0) {
        std::array<double,4> plan{}; for(int i=0;i<4;++i) plan[i]=std::max(0.0,p.walk_plan[index][i]/100.0);
        if(plan[0]+plan[1]+plan[2]+plan[3]>0) { placing=plan; planned=true; }
    }
    if(p.qs_layout && p.window_mode && !is_panel) centre_in_glass(p,fe,glass,placing);
    Shape s(at);
    // A notification plate is known from its first walk, wherever it lies, and in the round preset it is keep_plates'
    // alone: the rules below pass over what lies outside the panel and give what lies on its edge the edge's corners, so
    // the plate at the bottom edge of a list longer than the panel had the native 4 DIP corner until it was scrolled away
    // from the edge (2026-12-23, seen after closing the notification below it). The measure loses nothing: the list
    // item's own backplate has the plate's box.
    if(!is_panel && s.border && s.border.Name()==L"ItemOpaquePlating") {
        remember_plate(p,s.border);
        if(p.channel && p.channel->shape_round) return;
    }
    auto radius=s ? s.visit([](auto const& e){ return e.CornerRadius(); }) : X::CornerRadius{};
    const auto thick=s ? s.visit([](auto const& e){ return e.BorderThickness(); }) : X::Thickness{};
    const bool fill=s && bool(s.visit([](auto const& e){ return e.Background(); }));
    bool round=radius.TopLeft>0 || radius.TopRight>0 || radius.BottomRight>0 || radius.BottomLeft>0;
    const bool stroke=thick.Left>0 || thick.Top>0 || thick.Right>0 || thick.Bottom>0;
    const bool drawn=leaf || fill || stroke;
    if(!round && !stroke && !drawn && !fe.Shadow()) return;
    const double w=fe.ActualWidth(),h=fe.ActualHeight(),pw=panel.ActualWidth(),ph=panel.ActualHeight();
    if(w<1 || h<1 || pw<1 || ph<1) return;
    const auto o=is_panel ? winrt::Windows::Foundation::Point{0,0} : fe.TransformToVisual(panel).TransformPoint({0,0});
    if(o.X>=pw || o.Y>=ph || o.X+w<=0 || o.Y+h<=0) return;
    double inset[4]{o.X,o.Y,pw-(o.X+w),ph-(o.Y+h)}; // left, top, right, bottom
    if(anchored) for(int i=0;i<4;++i) inset[i]+=placing[i];
    bool edge[4]; for(int i=0;i<4;++i) edge[i]=inset[i]<=edge_slack;
    const bool on_edge=edge[0] || edge[1] || edge[2] || edge[3];
    const bool covers=is_panel || (w>=pw*0.5 && h>=ph*0.5);
    // The native shadow: on the panel or on something that covers most of it.
    if(covers && fe.Shadow()) unshadow(p,fe);
    void* const key=get_abi(fe.as<winrt::Windows::Foundation::IUnknown>());
    auto it=p.shaped.find(key);
    if(it!=p.shaped.end() && !it->second.element.get()) { // a new element at a freed address
        // Told when the record was of an element taken out (2026-12-05): if this element still carries the
        // margin set, it is that element and its weak reference failed, not a new one.
        if(it->second.snapped && p.drop_told<12) { ++p.drop_told;
            const auto now=fe.Margin(),set=it->second.margin_applied; wchar_t row[300];
            swprintf_s(row,L"  record of an element taken out at walk %u dropped (its element gone); now at its address %ls #%ls with margin %.1f,%.1f,%.1f,%.1f%ls",
                it->second.out_walk,short_class(fe).c_str(),fe.Name().c_str(),now.Left,now.Top,now.Right,now.Bottom,same(now,set) ? L", the margin set: the same element" : L""); note(row); }
        p.shaped.erase(it); it=p.shaped.end();
    }
    auto entry=[&]()->Shaped& { if(it==p.shaped.end()) it=p.shaped.emplace(key,shaped_for(fe)).first; return it->second; };
    // An ancestor squared for a tint inside it (below) gets its corners back when the glass is not round.
    if(it!=p.shaped.end() && it->second.unclipped && !glass.round() && s) {
        auto& e=it->second; if(e.rounded && same(radius,e.applied)) { const auto native=e.original; s.visit([&](auto const& x){ x.CornerRadius(native); }); ++p.counts.corners; }
        e.rounded=false; e.unclipped=false;
    }
    auto detail=[&](wchar_t const* what,wchar_t const* change) {
        if(p.walks!=1 || p.counts.details>=150) return; ++p.counts.details;
        std::wstring type(get_class_name(fe)); if(const auto dot=type.rfind(L'.');dot!=std::wstring::npos) type=type.substr(dot+1);
        wchar_t row[320]; swprintf_s(row,L"  %ls %ls #%ls %.1fx%.1f at %.1f,%.1f: %ls",what,type.c_str(),fe.Name().c_str(),w,h,o.X,o.Y,change); note(row);
    };
    // Native acrylic inside Quick Settings' card goes like the card's own while the glass is up
    // (transparent, so the area stays hit-testable): each sub-page's root (#FullScreenPageRoot) is
    // filled with an AcrylicBrush of its own, drawn over the glass within the card's old box, a
    // lighter area with a visible edge 23 DIP inside the glass (2026-11-22, M4 S5).
    if(p.qs_layout && p.window_mode && !is_panel && fill && s) {
        const auto brush=s.visit([](auto const& e){ return e.Background(); });
        if(brush && brush!=p.clear && is_acrylic(brush)) {
            {
                auto& e=entry(); e.acrylic=brush; e.unfilled=true; s.visit([&](auto const& x){ x.Background(p.clear); }); ++p.counts.acrylics;
                // The shell sets it again at each page switch (the page root is reused): cleared the
                // moment it does, inside the shell's own call, so no frame shows it (M4 S5: 28 to
                // 75 ms of native acrylic at each switch, until the next walk).
                if(!e.bg_property) {
                    e.bg_property=background_property(s);
                    e.bg_token=fe.RegisterPropertyChangedCallback(e.bg_property,[wp=p.self](X::DependencyObject const& sender,X::DependencyProperty const&) {
                        try {
                            auto pl=wp.lock(); if(!pl || !pl->hidden) return;
                            Shape t(sender); if(!t) return;
                            const auto now=t.visit([](auto const& x){ return x.Background(); }); if(!now || now==pl->clear || !is_acrylic(now)) return;
                            auto f=pl->shaped.find(get_abi(sender.as<winrt::Windows::Foundation::IUnknown>())); if(f==pl->shaped.end()) return;
                            f->second.acrylic=now; f->second.unfilled=true; t.visit([&](auto const& x){ x.Background(pl->clear); });
                        } catch(...) {}
                    });
                }
                if(!e.logged) { wchar_t row[200]; swprintf_s(row,L"  acrylic %ls #%ls %.1fx%.1f at %.1f,%.1f cleared while the glass is up",short_class(fe).c_str(),fe.Name().c_str(),w,h,o.X,o.Y); note(row); }
            }
        }
    }
    if(s && stroke) {
        const auto brush=s.visit([](auto const& e){ return e.BorderBrush(); });
        // The outline: a stroke along the edge of something that covers most of the panel (a
        // divider also runs from edge to edge, but is thin).
        const bool along=(edge[0] && thick.Left>0) || (edge[1] && thick.Top>0) || (edge[2] && thick.Right>0) || (edge[3] && thick.Bottom>0);
        if(along && covers && brush && brush!=p.clear) {
            auto& e=entry(); e.stroke=brush; e.cleared=true; s.visit([&](auto const& x){ x.BorderBrush(p.clear); }); ++p.counts.outlines;
            wchar_t change[96]; swprintf_s(change,L"outline %.1f,%.1f,%.1f,%.1f cleared",thick.Left,thick.Top,thick.Right,thick.Bottom); detail(L"outline",change);
        }
        // Not Quick Settings' card (M4 S8, 2026-11-23: a volume mixer slider dragged to 100
        // ended ShellExperienceHost with XAML's layout cycle error; natively it does not). Its stroke
        // at 0 made everything inside 1.6 DIP wider than Windows lays it out (360 against 358.4).
        // There it keeps its width, cleared above, and its tints go out past it (below).
        if(is_panel && p.window_mode && !p.qs_layout && !(it!=p.shaped.end() && it->second.thinned)) {
            auto& e=entry(); e.thickness=thick; e.thinned=true; s.visit([](auto const& x){ x.BorderThickness({0,0,0,0}); }); detail(L"outline",L"stroke thickness 0");
        }
    }
    // Start's and Search's shadow: a border of the panel's size named DropShadow.
    if(!is_panel && covers && on_edge && !(it!=p.shaped.end() && it->second.faded) && fe.Opacity()>0) {
        std::wstring name(fe.Name()); for(auto& c:name) c=wchar_t(std::towlower(c));
        if(name==L"dropshadow") { auto& e=entry(); e.opacity=fe.Opacity(); e.faded=true; fe.Opacity(0); ++p.counts.shadows; detail(L"shadow",L"hidden"); }
    }
    // Window mode: the card's own corners go square while its glass is round. A Grid with a
    // CornerRadius clips what it holds to its rounded box, so the tinted areas taken out past the
    // card (below) were drawn at its old edge (a 2026-11-22 screenshot
    // showed Quick Settings' upper area tinted from the card's old left edge, 23 DIP inside the
    // glass, while layout had it out at -23 DIP and no element between had a Clip). The card's
    // Background is transparent and its stroke 0 by then, so its corners draw nothing; a tint in
    // them takes the glass's corner (below), and the rest stays inside the glass's arc by the measure.
    if(is_panel && p.window_mode && s) {
        const bool square=it!=p.shaped.end() && it->second.rounded && same(radius,it->second.applied);
        if(glass.round() && !square && round) {
            auto& e=entry(); e.original=radius; e.applied=X::CornerRadius{0,0,0,0}; e.rounded=true; e.width=w; e.height=h;
            s.visit([](auto const& x){ x.CornerRadius(X::CornerRadius{0,0,0,0}); }); ++p.counts.corners; detail(L"round",L"card corners square while its glass is round");
        }
        else if(!glass.round() && square) {
            const auto native=it->second.original; s.visit([&](auto const& x){ x.CornerRadius(native); }); it->second.rounded=false; ++p.counts.corners;
        }
    }
    // Quick Settings: a container on the card's edges that covers most of it and draws nothing of its
    // own (#L1Grid, a sub-page's root once its acrylic is cleared, a list's frame) gets square corners
    // while the glass is round, as the card does: a rounded Grid or Border clips what it holds, and
    // cut the tints taken out past it at the card's old edge (M4 S5: after a sub-page #L1Grid lay at
    // 0,0 whatever its margin, was put back, and its 24 DIP corners clipped the main page's upper area;
    // the sub-pages' list frame clipped their body). It is not taken out itself (below): only what
    // draws a tint goes out to the glass.
    const bool frame_like=p.qs_layout && p.window_mode && !is_panel && s && covers && on_edge && !visible(s.visit([](auto const& x){ return x.Background(); }));
    if(frame_like) {
        const bool square=it!=p.shaped.end() && it->second.rounded && same(radius,it->second.applied);
        if(glass.round() && !square && round) {
            auto& e=entry(); e.original=radius; e.applied=X::CornerRadius{0,0,0,0}; e.rounded=true; e.width=w; e.height=h;
            s.visit([](auto const& x){ x.CornerRadius(X::CornerRadius{0,0,0,0}); }); ++p.counts.corners; detail(L"round",L"frame corners square while the glass is round");
        }
        else if(!glass.round() && square) { const auto native=it->second.original; s.visit([&](auto const& x){ x.CornerRadius(native); }); it->second.rounded=false; ++p.counts.corners; }
    }
    // Quick Settings' footer: the row along the bottom edge whose top stroke is the divider between
    // the upper area and the buttons (2026-11-22: the divider must extend to both sides).
    // It goes out to the glass's sides like a tint, so the divider spans the glass, but not down:
    // its height is fixed and a taller one would make its row, and the card, taller. Its padding
    // then puts the outer buttons as far from the glass's sides as from its bottom (below).
    const bool footer=p.qs_layout && p.window_mode && !is_panel && !fill && bool(fe.try_as<X::Controls::Grid>())
        && thick.Top>0 && thick.Left<=0 && thick.Right<=0 && thick.Bottom<=0 && h<80;
    // A sub-page's footer row (M4 S5): a Border whose top stroke is the divider above the "More ...
    // settings" link. Out to the glass's sides the same way, its content in the glass's middle (below).
    const bool divider=p.qs_layout && p.window_mode && !is_panel && !fill && bool(fe.try_as<X::Controls::Border>())
        && thick.Top>0 && thick.Left<=0 && thick.Right<=0 && thick.Bottom<=0 && h<80;
    // A filled element along the edges (a tint): out to the glass's edge (the hidden frame's
    // stroke and the glass's growth), with the glass's corner where it lies on two edges.
    // Quick Settings: never what scrolls or a control's own parts (M4 S8, 2026-11-23: a
    // volume mixer slider dragged to 100 ended ShellExperienceHost with XAML's layout cycle error,
    // five times). With the list scrolled so a slider's row lay on the card's bottom edge, its
    // thumb (a filled 22.4 DIP Border) was taken out 8 DIP to the glass's edge; the slider's own
    // layout then never settled. Only a section's fixed background is a tint.
    auto moving_part=[&]{
        for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(fe);a && a!=panel;a=X::Media::VisualTreeHelper::GetParent(a))
            if(a.try_as<X::Controls::ScrollContentPresenter>() || a.try_as<X::Controls::Primitives::Thumb>() || a.try_as<X::Controls::Slider>() || a.try_as<X::Controls::Primitives::ScrollBar>()) return true;
        return false; };
    const bool moving=p.qs_layout && !is_panel && (fill || footer || divider) && moving_part();
    if(moving && it!=p.shaped.end() && it->second.snapped) {
        // Taken out before this rule: given back as found, and never taken out again.
        auto& e=it->second; fe.Margin(e.margin); if(e.padded && s) { const auto pad=e.padding; s.visit([&](auto const& x){ x.Padding(pad); }); }
        if(e.sized) { fe.Width(e.width_own); fe.Height(e.height_own); e.sized=false; }
        e.snapped=false; e.padded=false; e.rigid=true; ++p.moved_content;
    }
    // Notification Center's list: the Grid inside its ScrollViewer draws nothing (its fill is transparent) and is as high
    // as the list, up to the panel. Taken for a tint while its bottom lay on the panel's edge it got the glass's corners,
    // which then cut a shorter list, or were missing on a longer one (2026-12-23): keep_list trims the list instead.
    const bool list_frame=p.nc && fill && s.grid && [&]{ auto root=X::Media::VisualTreeHelper::GetParent(fe); auto of=root ? X::Media::VisualTreeHelper::GetParent(root) : nullptr;
        auto scroller=of ? of.try_as<X::Controls::ScrollViewer>() : nullptr; return scroller && scroller.Name()==L"ScrollViewer"; }();
    const bool tint=p.qs_layout ? (!frame_like && fill && !moving && visible(s.visit([](auto const& x){ return x.Background(); }))) : fill && !list_frame;
    if(!is_panel && !settling && !moving && (tint || footer || divider) && !(it!=p.shaped.end() && it->second.rigid)) {
        bool known=it!=p.shaped.end() && it->second.snapped;
        if(known && !same(fe.Margin(),it->second.margin_applied)) { // the shell set a margin of its own
            if(p.margin_told<12) { ++p.margin_told; const auto now=fe.Margin(),set=it->second.margin_applied; wchar_t row[300];
                swprintf_s(row,L"  %ls #%ls %.1fx%.1f has a margin not set here: %.1f,%.1f,%.1f,%.1f (set %.1f,%.1f,%.1f,%.1f at walk %u); read as its own",short_class(fe).c_str(),fe.Name().c_str(),w,h,
                    now.Left,now.Top,now.Right,now.Bottom,set.Left,set.Top,set.Right,set.Bottom,it->second.out_walk); note(row); }
            it->second.snapped=false; known=false;
        }
        // A Quick Settings tint taken out by an earlier walk whose record was lost (2026-12-05: the main
        // page's upper area stayed 20 DIP below the glass's top, with 44 DIP corners, from 07:00 to the
        // evening. It was taken out at 04:54 under the music card, where the main card's glass grows 3 DIP
        // at the top; the music card went at 07:00 and the glass grew 23 there, but the area was no longer
        // known. Read as found, it lay outside its card, so it was never on the card's edges again, and
        // no walk placed it.) The shell's tints carry no negative margin: one lying outside its card by a
        // negative margin of its own is ours. Its own margin is taken as 0 on those sides, it is known
        // again, and this walk places it for the glass as it is. Only one placed by its margin alone (it
        // stretches, no Width or Height), and only a leaf or one without padding (a container's padding
        // was grown with it, by an amount not recorded).
        // At most 8 per shape (p.strays): with the record kept (Shaped::held) one is taken again once only.
        if(!known && p.qs_layout && p.window_mode && tint && glass.round() && p.strays<8) {
            const auto mg=fe.Margin(); const double ms[4]{mg.Left,mg.Top,mg.Right,mg.Bottom};
            bool stray=false,ours=true;
            for(int i=0;i<4;++i) {
                if(inset[i]<-0.5) { stray=true; if(ms[i]>-0.01) ours=false; }
                if(ms[i]<-0.01 && inset[i]-ms[i]<-0.5) ours=false; // with that side's margin at 0 it would still lie outside
            }
            const bool by_margin=std::isnan(fe.Width()) && std::isnan(fe.Height()) && fe.HorizontalAlignment()==X::HorizontalAlignment::Stretch
                && fe.VerticalAlignment()==X::VerticalAlignment::Stretch;
            bool unpadded=leaf || !s;
            if(!unpadded) { const auto pd=s.visit([](auto const& x){ return x.Padding(); }); unpadded=pd.Left==0 && pd.Top==0 && pd.Right==0 && pd.Bottom==0; }
            if(stray && ours && by_margin && unpadded) {
                auto& e=entry(); X::Thickness own=mg; double* const os[4]{&own.Left,&own.Top,&own.Right,&own.Bottom};
                for(int i=0;i<4;++i) {
                    e.base[i]=ms[i]<-0.01 ? inset[i]-ms[i] : inset[i];
                    if(ms[i]<-0.01) *os[i]=0;
                    e.flush[i]=e.base[i]<=edge_slack; e.reach[i]=e.flush[i] ? -inset[i] : 0.0;
                }
                e.margin=own; e.margin_applied=mg; e.snapped=true; e.rigid=false; e.out_walk=p.walks; e.card=index; e.seen_radius=-1;
                // Its corners were given the glass's radius with it: the shell's are square (the upper area,
                // the sub-pages' header and list), which is what the native look gets back.
                if(s && !e.rounded && (radius.TopLeft>0 || radius.TopRight>0 || radius.BottomRight>0 || radius.BottomLeft>0)) {
                    e.original=X::CornerRadius{0,0,0,0}; e.applied=radius; e.rounded=true; e.width=w; e.height=h; }
                known=true; ++p.strays;
                if(p.stray_told<12) { ++p.stray_told; wchar_t row[320];
                    swprintf_s(row,L"  %ls #%ls %.1fx%.1f lay outside its card by a margin set here before (insets %.1f,%.1f,%.1f,%.1f, margin %.1f,%.1f,%.1f,%.1f): ours again, placed for the glass as it is",
                        short_class(fe).c_str(),fe.Name().c_str(),w,h,inset[0],inset[1],inset[2],inset[3],mg.Left,mg.Top,mg.Right,mg.Bottom); note(row); }
            }
        }
        // Taken out in an earlier walk: it must now reach as far as it was taken out. One that moved
        // instead (a maximum size, an alignment) goes back and is never taken out again; otherwise
        // its content moves and the measure swings with it (Notification Center, 2026-11-22).
        // A side on the edge should lie as far past it as its growth (the hidden stroke is gone by
        // then: in frame mode taken out with it, in window mode by the card's own stroke going to 0).
        if(known && it->second.out_walk<p.walks) {
            auto& e=it->second; bool moved=false;
            // 1.2 DIP: layout rounds to device pixels (0.8 DIP at 125 %); one that moved is off by
            // its growth, several DIPs (first set at 0.5, which put back Quick Settings' #L1Grid at
            // 0.6 off and with it the upper area's fill).
            for(int i=0;i<4;++i) if(e.flush[i] && std::abs(inset[i]+e.reach[i])>1.2) moved=true;
            // Only where it stays: an element still carried by an animation is not judged (M4 S5:
            // Quick Settings' sub-pages slide in, and everything taken out as one opened read 2.7 DIP
            // left of its place a walk later, was put back and stayed rigid for the connection, so
            // the sub-pages' tints never reached the glass). Off by the same amount for 500 ms, it
            // moved; until then, or for 12 walks at most, it is walked again. Quick Settings only:
            // Notification Center, Start and Search keep the judgement after one walk (S4).
            // A walk at once (a page switch) never judges: the page is still sliding in.
            if(moved && p.qs_layout && p.at_once) { moved=false; p.dirty=true; ++p.counts.deferred; }
            else if(moved && p.qs_layout) {
                bool same_place=e.checks>0; for(int i=0;i<4;++i) same_place=same_place && std::abs(inset[i]-e.check_inset[i])<0.3;
                if(!same_place) { for(int i=0;i<4;++i) e.check_inset[i]=inset[i]; e.check_at=GetTickCount64(); }
                // 500 ms in the same wrong place (a slide or a reposition transition is over by then).
                if((!same_place || GetTickCount64()-e.check_at<500) && e.checks<12) { ++e.checks; moved=false; p.dirty=true; ++p.counts.deferred; }
            } else if(!moved) e.checks=0;
            if(moved) {
                fe.Margin(e.margin); if(e.padded && s) { const auto pad=e.padding; s.visit([&](auto const& x){ x.Padding(pad); }); }
                if(e.sized) { fe.Width(e.width_own); fe.Height(e.height_own); e.sized=false; }
                // Its corners and its clip too (2026-12-23): they were the glass's, for the edge it lay on, and a Grid
                // clips what it holds to them.
                if(e.arc) { try { X::Hosting::ElementCompositionPreview::GetElementVisual(fe).Clip(e.arc_native); } catch(...) {} e.arc=false; e.arc_native=nullptr; }
                if(e.rounded && s && same(radius,e.applied)) {
                    const auto native=e.original; s.visit([&](auto const& x){ x.CornerRadius(native); }); e.rounded=false; ++p.counts.corners;
                    radius=native; round=radius.TopLeft>0 || radius.TopRight>0 || radius.BottomRight>0 || radius.BottomLeft>0;
                }
                e.snapped=false; e.padded=false; e.rigid=true; known=false; ++p.moved_content;
                wchar_t row[1200]; std::wstring type(get_class_name(fe)); if(const auto dot=type.rfind(L'.');dot!=std::wstring::npos) type=type.substr(dot+1);
                // Its transforms and its parent's, and where it lies in its parent (2026-11-22: after a
                // sub-page, Quick Settings' #L1Grid read 23 DIP right and down of its place).
                std::wstring how=transform_text(fe); auto parent=X::Media::VisualTreeHelper::GetParent(fe).try_as<X::FrameworkElement>();
                if(parent) { const auto in=fe.TransformToVisual(parent).TransformPoint({0,0}); wchar_t t[160];
                    swprintf_s(t,L"; in its parent %ls #%ls at %.1f,%.1f%ls",short_class(parent).c_str(),parent.Name().c_str(),in.X,in.Y,transform_text(parent).c_str()); how+=t;
                    // Why there: its slot from the parent, its margin, alignment and corners, and the parent's rows and columns.
                    try {
                        const auto slot=X::Controls::Primitives::LayoutInformation::GetLayoutSlot(fe); const auto mg=fe.Margin();
                        const auto cr=s ? s.visit([](auto const& x){ return x.CornerRadius(); }) : X::CornerRadius{};
                        wchar_t u[260]; swprintf_s(u,L"; slot %.1f,%.1f %.1fx%.1f margin %.1f,%.1f,%.1f,%.1f align %d,%d corners %.1f,%.1f,%.1f,%.1f",slot.X,slot.Y,slot.Width,slot.Height,
                            mg.Left,mg.Top,mg.Right,mg.Bottom,int(fe.HorizontalAlignment()),int(fe.VerticalAlignment()),cr.TopLeft,cr.TopRight,cr.BottomRight,cr.BottomLeft); how+=u;
                        if(auto g=parent.try_as<X::Controls::Grid>()) {
                            swprintf_s(u,L"; parent rows %u cols %u, cell %d,%d span %d,%d",g.RowDefinitions().Size(),g.ColumnDefinitions().Size(),X::Controls::Grid::GetRow(fe),X::Controls::Grid::GetColumn(fe),
                                X::Controls::Grid::GetRowSpan(fe),X::Controls::Grid::GetColumnSpan(fe)); how+=u;
                            for(auto const& c:g.ColumnDefinitions()) { swprintf_s(u,L" col %.1f",c.ActualWidth()); how+=u; }
                            for(auto const& r:g.RowDefinitions()) { swprintf_s(u,L" row %.1f",r.ActualHeight()); how+=u; }
                        }
                    } catch(...) {}
                }
                if(how.size()>700) how.resize(700); // the row holds it (swprintf_s fails on a short buffer)
                swprintf_s(row,L"  %ls #%ls moved instead of growing (insets %.1f,%.1f,%.1f,%.1f, wanted %.1f,%.1f,%.1f,%.1f; %u walks, %llu ms)%ls: put back, not taken out again",
                    type.c_str(),fe.Name().c_str(),inset[0],inset[1],inset[2],inset[3],e.flush[0] ? -e.reach[0] : inset[0],e.flush[1] ? -e.reach[1] : inset[1],
                    e.flush[2] ? -e.reach[2] : inset[2],e.flush[3] ? -e.reach[3] : inset[3],e.checks,e.check_at ? GetTickCount64()-e.check_at : 0ULL,how.c_str()); note(row);
            }
        }
        double base[4]; bool inside=true,along_edge=false,flush[4];
        for(int i=0;i<4;++i) { base[i]=known ? it->second.base[i] : inset[i]; inside=inside && base[i]>=-0.5; flush[i]=base[i]<=edge_slack; along_edge=along_edge || flush[i]; }
        if(footer || divider) { flush[1]=flush[3]=false; along_edge=flush[0] || flush[2]; } // sideways only
        if(inside && along_edge && !(it!=p.shaped.end() && it->second.rigid)) {
            // Out by the growth too, so the tint fills the glass to its edge as Start's does (Quick Settings'
            // upper area, 2026-11-22). A container gets the same amount as padding
            // inside, so its content stays where the shell put it: taken out without it, its content
            // went out too and the measure asked for more growth each walk (Quick Settings' #L1Grid,
            // 3 to 9 DIP over five walks). Window mode takes no hidden stroke away here: the card's
            // own stroke thickness went to 0 (above), which brings its content to the edge.
            // Only on a side where it stretches: with a fixed size or another alignment a negative
            // margin moves it instead (Notification Center's 48 DIP wide grids by the close buttons
            // moved right and their padding squeezed the button, and the measure swung each walk).
            // One that stretches grows by its margin alone. One with a fixed size or another
            // alignment (Quick Settings' tinted areas, 2026-11-22: "not fully covered") grows by its
            // Width or Height, and its margin moves it by its alignment so that each side reaches as
            // far as it should.
            auto reach=[&](int i){ return glass.grow[i]; };
            auto out=[&](int i){ return flush[i] ? (base[i]>0.3 && (!p.window_mode || p.qs_layout) ? base[i] : 0.0)+reach(i) : 0.0; };
            const auto own=known ? it->second.margin : fe.Margin();
            const double own_w=known && it->second.sized ? it->second.width_own : fe.Width(),own_h=known && it->second.sized ? it->second.height_own : fe.Height();
            const auto ha=fe.HorizontalAlignment(); const auto va=fe.VerticalAlignment();
            const bool stretch_x=std::isnan(own_w) && ha==X::HorizontalAlignment::Stretch,stretch_y=std::isnan(own_h) && va==X::VerticalAlignment::Stretch;
            X::Thickness m=own; double want_w=own_w,want_h=own_h;
            auto place=[](double& start,double& end,double a,double b,int align){ // align: 0 start, 1 centre or stretch, 2 end
                if(align==0) start-=a; else if(align==2) end-=b; else { start+=(b-a)/2; end-=(b-a)/2; } };
            if(stretch_x) { m.Left-=out(0); m.Right-=out(2); }
            else if(out(0)>0 || out(2)>0) {
                want_w=(std::isnan(own_w) ? w-(known ? it->second.grown_w : 0.0) : own_w)+out(0)+out(2);
                place(m.Left,m.Right,out(0),out(2),ha==X::HorizontalAlignment::Left ? 0 : ha==X::HorizontalAlignment::Right ? 2 : 1);
            }
            if(stretch_y) { m.Top-=out(1); m.Bottom-=out(3); }
            else if(out(1)>0 || out(3)>0) {
                want_h=(std::isnan(own_h) ? h-(known ? it->second.grown_h : 0.0) : own_h)+out(1)+out(3);
                place(m.Top,m.Bottom,out(1),out(3),va==X::VerticalAlignment::Top ? 0 : va==X::VerticalAlignment::Bottom ? 2 : 1);
            }
            if(!leaf && s) {
                const bool padded=it!=p.shaped.end() && it->second.padded && same(s.visit([](auto const& x){ return x.Padding(); }),it->second.padding_applied);
                const auto own_padding=padded ? it->second.padding : s.visit([](auto const& x){ return x.Padding(); });
                X::Thickness pad{own_padding.Left+out(0),own_padding.Top+out(1),own_padding.Right+out(2),own_padding.Bottom+out(3)};
                // The footer (2026-11-22): center the buttons vertically between the divider and the glass's bottom.
                // Each margin becomes 8 DIP, up from 3.2 on one side and down from 12.8 on the other. That keeps
                // each button's size; and its outer
                // buttons as far from the glass's sides as they lay from its bottom before that
                // ("Footer row centred. Both is better": 12.8 DIP with the bottom grown by 8),
                // wherever they sat in the card (battery 4.0 DIP from the left, settings 7.2 from
                // the right). With the glass not round the buttons go back.
                if(footer) {
                    const bool placed=out(0)>0 || out(2)>0;
                    double button_left=1e9,button_right=1e9,button_bottom=1e9;
                    // The outer buttons, for the corner (below): their radius as rounded (a capsule) and
                    // their distance from the glass's bottom once centred in their row.
                    double left_rho{},left_bottom{},right_rho{},right_bottom{};
                    for(auto const& b:footer_buttons(fe,panel)) {
                        void* const bkey=get_abi(b.element.as<winrt::Windows::Foundation::IUnknown>());
                        auto bi=p.shaped.find(bkey); if(bi!=p.shaped.end() && !bi->second.element.get()) { p.shaped.erase(bi); bi=p.shaped.end(); }
                        const auto now=b.element.Margin();
                        const bool known=bi!=p.shaped.end() && bi->second.moved && same(now,bi->second.moved_applied);
                        const auto own=known ? bi->second.moved_margin : now;
                        // Where the shell put it: read once, before the first move. Read back after
                        // a move it carries layout's rounding (0.3 DIP), and a later change of the
                        // growth (8 to 7.2 and back while the card settled) then left the buttons
                        // 1 DIP off the middle.
                        const double shifted=now.Top-own.Top;
                        const double top=known ? bi->second.moved_top : b.top-shifted,bottom=known ? bi->second.moved_bottom : b.bottom+shifted;
                        const double dy=placed ? ((bottom+placing[3])-top)/2 : 0.0;
                        X::Thickness m=own; m.Top+=dy; m.Bottom-=dy;
                        // Layout rounds the move to device pixels (0.8 DIP at 125 %), so what is read
                        // back differs a little each walk: only a change of more than half a DIP is
                        // made (each walk re-made all three and the walks never stopped).
                        if(!same(m,now) && (!known || std::abs(dy-shifted)>0.5 || dy==0.0)) {
                            if(bi==p.shaped.end()) bi=p.shaped.emplace(bkey,shaped_for(b.element)).first;
                            auto& be=bi->second; if(!known) { be.moved_margin=own; be.moved=true; be.moved_top=top; be.moved_bottom=bottom; }
                            be.moved_applied=m; b.element.Margin(m); ++p.counts.snaps;
                            static int told=0;
                            if(told<30) { ++told; wchar_t row[160]; swprintf_s(row,L"  footer button %.1fx%.1f down %.2f DIP (was %.2f; %.1f above, %.1f below)",b.element.ActualWidth(),b.element.ActualHeight(),dy,shifted,top,bottom+glass.grow[3]); note(row); }
                        }
                        const double rho=std::min(b.element.ActualWidth(),b.element.ActualHeight())/2,centred=(bottom+placing[3]+top)/2;
                        if(b.left<button_left) { left_rho=rho; left_bottom=centred; }
                        if(b.right<button_right) { right_rho=rho; right_bottom=centred; }
                        button_left=std::min(button_left,b.left); button_right=std::min(button_right,b.right); button_bottom=std::min(button_bottom,bottom);
                    }
                    it=p.shaped.find(key); // an entry made above may have moved the others
                    if(placed && button_left<1e8) {
                        const double margin=button_bottom+placing[3];
                        // Far enough from the glass's sides for the radius the host places them for
                        // (footer_radius: the largest the style allows), at least the clearance inside
                        // the corner's arc (2026-11-22). Move the footer buttons inward to accommodate the editing
                        // page's 68 DIP corner. At 28 DIP before: 12.8 DIP from the sides.
                        const double R=p.channel ? p.channel->footer_radius/100.0 : 0.0,clearance=p.channel ? std::max(0.0,p.channel->need_clearance/100.0) : 0.0;
                        const double margin_left=std::max(margin,corner_side(R,left_rho,left_bottom,clearance)),margin_right=std::max(margin,corner_side(R,right_rho,right_bottom,clearance));
                        pad.Left=std::max(0.0,margin_left-button_left); pad.Right=std::max(0.0,margin_right-button_right);
                        // As above: within half a DIP of what it has, it keeps it.
                        const auto has=s.visit([](auto const& x){ return x.Padding(); });
                        if(std::abs(pad.Left-has.Left)<0.5 && std::abs(pad.Right-has.Right)<0.5) { pad.Left=has.Left; pad.Right=has.Right; }
                    }
                }
                // Quick Settings' music card: its content in the glass's middle like the main card's
                // with its padding splitting the sideways growth evenly (14 and 14 DIP
                // for 23 and 5). Nothing inside it is taken out to the edges, so nothing else moves.
                bool centred=false;
                if(p.qs_layout && fe.Name()==L"MediaTransportControlsRoot") {
                    const double half=(out(0)+out(2))/2; pad.Left=own_padding.Left+half; pad.Right=own_padding.Right+half; centred=true;
                }
                // Quick Settings' sub-pages (M4 S5): a tinted area or a divider row taken out sideways
                // keeps its content in the glass's middle, as the main page's is, and not where the
                // card had it (23 DIP from the glass's left side, 5 from its right): its side padding
                // splits the sideways growth evenly (#PageHeader, the list's background, the footer).
                // A transparent container keeps its content in place, so what it holds still lies on
                // the edge and is taken out in turn.
                else if(p.qs_layout && !footer && (divider || visible(s.visit([](auto const& x){ return x.Background(); }))) && (out(0)>0 || out(2)>0)) {
                    const double half=(out(0)+out(2))/2; pad.Left=own_padding.Left+half; pad.Right=own_padding.Right+half; centred=true;
                    // A sub-page's footer row: its outer rounded buttons ("More Bluetooth settings")
                    // as far from the glass's sides as the corner the main footer is placed for needs
                    // (the editing page's 68 DIP corner). Centred, the WLAN and Bluetooth
                    // pages' link sat 27 DIP from the glass's left side, 3 short of what 68 needs.
                    const double R=glass.round() && p.channel ? p.channel->footer_radius/100.0 : 0.0,clearance=p.channel ? std::max(0.0,p.channel->need_clearance/100.0) : 0.0;
                    if(divider && R>0) {
                        // b.left, b.right: from the row's content box, which its padding places; the
                        // row's sides lie on the glass's sides once taken out.
                        for(auto const& b:footer_buttons(fe,panel)) {
                            const double rho=std::min(b.element.ActualWidth(),b.element.ActualHeight())/2,side=corner_side(R,rho,b.bottom+placing[3],clearance);
                            if(b.left+pad.Left<side) pad.Left=side-b.left;
                            if(b.right+pad.Right<side) pad.Right=side-b.right;
                        }
                        // Layout rounds to device pixels, so what is read back differs a little each
                        // walk: within half a DIP of what it has, it keeps it (as the main footer).
                        const auto has=s.visit([](auto const& x){ return x.Padding(); });
                        if(std::abs(pad.Left-has.Left)<0.5 && std::abs(pad.Right-has.Right)<0.5) { pad.Left=has.Left; pad.Right=has.Right; }
                    }
                }
                if(!same(pad,s.visit([](auto const& x){ return x.Padding(); }))) {
                    auto& e=entry(); e.padding=own_padding; e.padding_applied=pad; e.padded=true; s.visit([&](auto const& x){ x.Padding(pad); });
                    if(centred || footer) ++p.moved_content;
                }
            }
            if(footer) entry().footer=out(0)>0 || out(2)>0; // what it holds is then placed by the glass
            // What holds it, up to the card: a rounded Grid, Border or ContentPresenter clips what it
            // holds to its rounded box, at the card's old edge, as the card itself did (S4). M4 S5:
            // Quick Settings' sub-pages, their list frame (the ScrollViewer's Border #Root) cut the
            // list's background and rows there though both were out to the glass. Square while the
            // glass is round; given back with the native look or when the glass is not round.
            if(p.qs_layout && glass.round() && (out(0)>0 || out(1)>0 || out(2)>0 || out(3)>0)) {
                for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(fe);a && a!=panel;a=X::Media::VisualTreeHelper::GetParent(a)) {
                    Shape sa(a); auto fa=a.try_as<X::FrameworkElement>(); if(!sa || !fa) continue;
                    const auto cr=sa.visit([](auto const& x){ return x.CornerRadius(); });
                    if(cr.TopLeft<=0 && cr.TopRight<=0 && cr.BottomRight<=0 && cr.BottomLeft<=0) continue;
                    void* const akey=get_abi(fa.as<winrt::Windows::Foundation::IUnknown>());
                    auto ai=p.shaped.find(akey); if(ai!=p.shaped.end() && !ai->second.element.get()) { p.shaped.erase(ai); ai=p.shaped.end(); }
                    if(ai!=p.shaped.end() && ai->second.snapped) continue; // a tint taken out itself: its corners follow the glass
                    if(ai==p.shaped.end()) ai=p.shaped.emplace(akey,shaped_for(fa)).first;
                    auto& ae=ai->second; ae.original=cr; ae.applied=X::CornerRadius{0,0,0,0}; ae.rounded=true; ae.unclipped=true; ae.width=fa.ActualWidth(); ae.height=fa.ActualHeight();
                    sa.visit([](auto const& x){ x.CornerRadius(X::CornerRadius{0,0,0,0}); }); ++p.counts.corners;
                    wchar_t row[200]; swprintf_s(row,L"  unclipped %ls #%ls %.1fx%.1f: corners %.1f,%.1f,%.1f,%.1f square while the glass is round",short_class(fa).c_str(),fa.Name().c_str(),
                        fa.ActualWidth(),fa.ActualHeight(),cr.TopLeft,cr.TopRight,cr.BottomRight,cr.BottomLeft); note(row);
                }
                it=p.shaped.find(key); // entries made above may have moved the others
            }
            const bool had=it!=p.shaped.end() && it->second.rounded && same(radius,it->second.applied);
            const auto own_radius=had ? it->second.original : radius;
            const double cap=std::min(w+out(0)+out(2),h+out(1)+out(3))/2;
            // A corner on two edges: the glass's radius less how far the glass lies beyond it there.
            auto corner=[&](double r,int a,int b){
                return glass.round() && flush[a] && flush[b] ? std::clamp(glass.radius-std::max(glass.grow[a]-reach(a),glass.grow[b]-reach(b)),0.0,cap) : r; };
            const X::CornerRadius want{corner(own_radius.TopLeft,0,1),corner(own_radius.TopRight,2,1),corner(own_radius.BottomRight,2,3),corner(own_radius.BottomLeft,0,3)};
            auto differs=[](double a,double b){ return std::isnan(a)!=std::isnan(b) || (!std::isnan(a) && std::abs(a-b)>0.01); };
            // Quick Settings' overlay radius for the WLAN and Bluetooth pages (2026-11-29). Their
            // header (#PageHeader, a tint along the glass's top and both sides, 72 DIP tall once out) needs the
            // glass's 68 DIP at its top corners, and a CornerRadius stops at half its height (35.9): its tint
            // stood out past the glass's corner arcs. Such an element's visual is clipped to a rounded
            // rectangle with the glass's radius, flush with it on the glass's edges and past it on the others,
            // so only the corners on two edges are cut. Set once it is at its place (not in the walk that
            // moves it: its size is the old one until layout), and kept to its size and the glass's radius.
            {
                double full=0;
                auto need=[&](int a,int b){ if(glass.round() && flush[a] && flush[b]) full=std::max(full,glass.radius-std::max(glass.grow[a]-reach(a),glass.grow[b]-reach(b))); };
                need(0,1); need(2,1); need(2,3); need(0,3);
                const bool placing=!same(m,fe.Margin()) || differs(want_w,fe.Width()) || differs(want_h,fe.Height());
                const float W=float(fe.ActualWidth()),H=float(fe.ActualHeight());
                const bool arc=full>std::min(W,H)/2+0.5 && W>1 && H>1;
                auto ai=p.shaped.find(key); const bool had_arc=ai!=p.shaped.end() && ai->second.arc;
                if(!placing && (arc || had_arc)) try {
                    auto v=X::Hosting::ElementCompositionPreview::GetElementVisual(fe);
                    auto& e=entry();
                    if(!arc) { v.Clip(e.arc_native); e.arc=false; e.arc_native=nullptr; detail(L"arc",L"rounded clip taken off"); }
                    else {
                        const float E=float(full)*2+8,R=float(full);
                        const float box[5]{flush[0] ? 0.0F : -E,flush[1] ? 0.0F : -E,W+(flush[2] ? 0.0F : E),H+(flush[3] ? 0.0F : E),R};
                        bool same_box=e.arc; for(int i=0;i<5 && same_box;++i) same_box=std::abs(box[i]-e.arc_box[i])<0.3F;
                        if(!same_box) {
                            if(!e.arc) e.arc_native=v.Clip();
                            auto c=v.Compositor(); auto g=c.CreateRoundedRectangleGeometry();
                            g.Offset({box[0],box[1]}); g.Size({box[2]-box[0],box[3]-box[1]}); g.CornerRadius({R,R});
                            v.Clip(c.CreateGeometricClip(g)); e.arc=true; for(int i=0;i<5;++i) e.arc_box[i]=box[i];
                            wchar_t row[240]; swprintf_s(row,L"  arc %ls #%ls %.1fx%.1f: corners need %.1f, a CornerRadius gives %.1f: clipped to radius %.1f (box %.1f,%.1f to %.1f,%.1f)",
                                short_class(fe).c_str(),fe.Name().c_str(),W,H,full,std::min(W,H)/2,R,box[0],box[1],box[2],box[3]); note(row);
                        }
                    }
                } catch(...) {}
            }
            if(!same(m,fe.Margin()) || differs(want_w,fe.Width()) || differs(want_h,fe.Height())) {
                auto& e=entry(); if(!e.snapped) { e.margin=own; for(int i=0;i<4;++i) e.base[i]=base[i]; e.snapped=true; }
                if(!e.sized) { e.width_own=own_w; e.height_own=own_h; e.sized=true; }
                e.margin_applied=m; fe.Margin(m); ++p.counts.snaps;
                if(differs(want_w,fe.Width())) fe.Width(want_w);
                if(differs(want_h,fe.Height())) fe.Height(want_h);
                e.grown_w=!stretch_x && std::isnan(own_w) && !std::isnan(want_w) ? out(0)+out(2) : 0.0;
                e.grown_h=!stretch_y && std::isnan(own_h) && !std::isnan(want_h) ? out(1)+out(3) : 0.0;
                for(int i=0;i<4;++i) { e.reach[i]=flush[i] ? reach(i) : 0.0; e.flush[i]=flush[i]; } e.out_walk=p.walks; e.card=index;
                wchar_t change[96]; swprintf_s(change,L"out to the glass's edge by %.1f,%.1f,%.1f,%.1f",out(0),out(1),out(2),out(3)); detail(L"snap",change);
                // Each tinted area once, whatever the walk (2026-11-22: Quick Settings' areas did not reach the glass).
                if(!e.logged && (out(0)+out(1)+out(2)+out(3))>0.5) {
                    e.logged=true; std::wstring type(get_class_name(fe)); if(const auto dot=type.rfind(L'.');dot!=std::wstring::npos) type=type.substr(dot+1);
                    // What could cut it, up to the window's root (past the panel after "|"): an
                    // element with a Clip, a scroller, or one whose box the grown area leaves (by how
                    // much on each side). Quick Settings' areas were taken out yet drawn at the card's
                    // old edge (screenshot, 2026-11-22) with nothing cutting them up to the card.
                    std::wstring cutters;
                    const auto self=fe.TransformToVisual(nullptr).TransformBounds({0,0,float(fe.ActualWidth()),float(fe.ActualHeight())});
                    bool past=false;
                    for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(fe);a;a=X::Media::VisualTreeHelper::GetParent(a)) {
                        auto ui=a.try_as<X::UIElement>(); if(!ui) continue;
                        auto n=a.try_as<X::FrameworkElement>();
                        const bool scroller=bool(a.try_as<X::Controls::ScrollViewer>()) || bool(a.try_as<X::Controls::ScrollContentPresenter>());
                        double leave[4]{};
                        if(n) { const auto box=ui.TransformToVisual(nullptr).TransformBounds({0,0,float(n.ActualWidth()),float(n.ActualHeight())});
                            leave[0]=box.X-self.X; leave[1]=box.Y-self.Y; leave[2]=(self.X+self.Width)-(box.X+box.Width); leave[3]=(self.Y+self.Height)-(box.Y+box.Height); }
                        const bool left_box=leave[0]>0.5 || leave[1]>0.5 || leave[2]>0.5 || leave[3]>0.5;
                        if(ui.Clip() || scroller || left_box) { std::wstring t(get_class_name(a)); if(const auto dot=t.rfind(L'.');dot!=std::wstring::npos) t=t.substr(dot+1);
                            cutters+=L" "+t+L"#"+(n ? std::wstring(n.Name()) : L"")+(ui.Clip() ? L"(clip)" : L"");
                            if(left_box) { wchar_t by[64]; swprintf_s(by,L"[out %.1f,%.1f,%.1f,%.1f]",leave[0],leave[1],leave[2],leave[3]); cutters+=by; } }
                        if(a==panel && !past) { past=true; cutters+=L" |"; }
                    }
                    cutters+=L"; fill "+(s ? brush_text(s.visit([](auto const& x){ return x.Background(); })) : std::wstring(L"none"));
                    if(cutters.size()>1200) cutters.resize(1200);
                    wchar_t row[1600]; swprintf_s(row,L"  tint %ls #%ls %.1fx%.1f at %.1f,%.1f%ls: out %.1f,%.1f,%.1f,%.1f by %ls%ls; cut by:%ls",type.c_str(),fe.Name().c_str(),w,h,o.X,o.Y,leaf ? L" (leaf)" : L"",
                        out(0),out(1),out(2),out(3),stretch_x ? L"margin" : L"width",stretch_y ? L"/margin" : L"/height",cutters.empty() ? L" nothing" : cutters.c_str()); note(row);
                }
            }
            if(!same(want,radius)) {
                auto& e=entry(); if(!had) e.original=own_radius; e.applied=want; e.rounded=true; e.width=w; e.height=h;
                s.visit([&](auto const& x){ x.CornerRadius(want); }); ++p.counts.corners;
                wchar_t change[128]; swprintf_s(change,L"edge corners %.1f,%.1f,%.1f,%.1f -> %.1f,%.1f,%.1f,%.1f",radius.TopLeft,radius.TopRight,radius.BottomRight,radius.BottomLeft,
                    want.TopLeft,want.TopRight,want.BottomRight,want.BottomLeft); detail(L"round",change);
            }
            // Placed for the glass as it is now (the check after the walk, M4 S8).
            if(auto f=p.shaped.find(key); f!=p.shaped.end() && f->second.snapped) { f->second.seen_radius=glass.radius; for(int i=0;i<4;++i) f->second.seen_grow[i]=glass.grow[i]; }
        }
    }
    // Inside: rounder corners in the round preset; in classic the native ones (given back if the
    // preset changed while shown).
    if(s && round && !on_edge && !is_panel && !(p.channel && p.channel->shape_round)) {
        if(it!=p.shaped.end() && it->second.rounded && same(radius,it->second.applied)) {
            const auto native=it->second.original; s.visit([&](auto const& x){ x.CornerRadius(native); }); it->second.rounded=false; ++p.counts.corners;
        }
    }
    // Quick Settings: a slider's, thumb's or scroll bar's own parts keep their corners (M4 S8: the
    // volume mixer's crash; the slider re-lays itself out at every value, and its parts were rounded
    // again at every walk while it was dragged).
    else if(s && round && !on_edge && !is_panel && !(it!=p.shaped.end() && it->second.unclipped) && !(p.qs_layout && [&]{
        for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(fe);a && a!=panel;a=X::Media::VisualTreeHelper::GetParent(a))
            if(a.try_as<X::Controls::Primitives::Thumb>() || a.try_as<X::Controls::Slider>() || a.try_as<X::Controls::Primitives::ScrollBar>()) return true;
        return false; }())) {
        const bool known=it!=p.shaped.end() && it->second.rounded && same(radius,it->second.applied);
        if(!(known && std::abs(w-it->second.width)<0.5 && std::abs(h-it->second.height)<0.5)) {
            const auto original=known ? it->second.original : radius;
            auto want=rounder(original,w,h,p.radius);
            // The music card's album cover (#ThumbnailImage's frame) uses a smaller corner radius than the
            // rest of the card (2026-11-23).
            // The rule above made a square cover 8 DIP and a wide one (58.4x32.8) a capsule; 6 DIP,
            // never less than its own.
            if(p.qs_layout && [&]{ X::DependencyObject a=fe; for(int up=0;up<3 && a;++up,a=X::Media::VisualTreeHelper::GetParent(a)) if(auto n=a.try_as<X::FrameworkElement>(); n && n.Name()==L"ThumbnailImage") return true; return false; }()) {
                constexpr double cover=6.0; auto c=[&](double r){ return r<=0 && original.TopLeft<=0 && original.TopRight<=0 && original.BottomRight<=0 && original.BottomLeft<=0 ? 0.0 : std::min(std::min(w,h)/2,std::max(r,cover)); };
                want={c(original.TopLeft),c(original.TopRight),c(original.BottomRight),c(original.BottomLeft)};
            }
            if(same(want,radius)) { if(known) { it->second.width=w; it->second.height=h; } }
            else {
                auto& e=entry(); e.original=original; e.applied=want; e.rounded=true; e.width=w; e.height=h;
                s.visit([&](auto const& x){ x.CornerRadius(want); }); ++p.counts.corners;
                const bool capsule=want.TopLeft*2>=std::min(w,h)-0.01; if(capsule) ++p.counts.capsules;
                wchar_t change[128]; swprintf_s(change,L"radius %.1f,%.1f,%.1f,%.1f -> %.1f,%.1f,%.1f,%.1f%ls",original.TopLeft,original.TopRight,original.BottomRight,original.BottomLeft,
                    want.TopLeft,want.TopRight,want.BottomRight,want.BottomLeft,capsule ? L" (capsule)" : L""); detail(L"round",change);
                // Diagnostics (M4 S8): which elements Quick Settings' later walks round, with their parents.
                if(p.qs_layout && p.walks>1 && p.corner_told<60) { ++p.corner_told;
                    std::wstring up; int levels=0; for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(fe);a && a!=panel && levels<5;a=X::Media::VisualTreeHelper::GetParent(a),++levels) {
                        auto n=a.try_as<X::FrameworkElement>(); up+=L" < "+(n ? short_class(n)+L"#"+std::wstring(n.Name()) : std::wstring(L"?")); }
                    wchar_t row[600]; swprintf_s(row,L"  rounded later (walk %u): %ls #%ls %.1fx%.1f at %.1f,%.1f %ls%ls",p.walks,short_class(fe).c_str(),fe.Name().c_str(),w,h,o.X,o.Y,change,up.c_str()); note(row); }
            }
        }
    }
    // The measure: how much larger the panel must be, for each candidate radius, for this element
    // to stay inside the glass's corner arcs. Elements along an edge go with the glass (above).
    // Quick Settings: a shape that draws nothing is left out. The header switch of the WLAN and
    // Bluetooth pages is a ToggleSwitch whose thumb is a transparent Rectangle over its whole box
    // (52x40.8 DIP, square): it alone kept those pages from radius 68 (52; M4 S5, 2026-11-22).
    bool paints=true;
    if(p.qs_layout && leaf) if(auto shape=at.try_as<X::Shapes::Shape>()) paints=visible(shape.Fill()) || (shape.StrokeThickness()>0 && visible(shape.Stroke()));
    if(!is_panel && drawn && paints && !on_edge && fe.Opacity()>0) {
        double x0=o.X,y0=o.Y,x1=o.X+w,y1=o.Y+h;
        // A text's box can be much wider than its letters: its measured width, placed by its alignment.
        if(auto text=at.try_as<X::Controls::TextBlock>()) {
            const auto margin=text.Margin(); const double used=std::min(w,double(text.DesiredSize().Width)-margin.Left-margin.Right);
            if(used>0 && used<w) {
                const auto align=text.TextAlignment();
                if(align==X::TextAlignment::Right || align==X::TextAlignment::End) x0=x1-used;
                else if(align==X::TextAlignment::Center) { x0+=(w-used)/2; x1=x0+used; } else x1=x0+used;
            }
        }
        // Only what the lists let show; a side cut by a list is square.
        const bool cut[4]{clip[0]>x0,clip[1]>y0,clip[2]<x1,clip[3]<y1};
        x0=std::max(x0,clip[0]); y0=std::max(y0,clip[1]); x1=std::min(x1,clip[2]); y1=std::min(y1,clip[3]);
        if(x1<=x0 || y1<=y0) return;
        double l=x0,t=y0,r=pw-x1,b=ph-y1;
        // From the glass's edges, and then a radius either fits it or cannot: where the host plans
        // each side's growth whatever the radius (Quick Settings, plan_grow), and for an element
        // placed by the glass (its footer buttons: more growth would take them out with the glass).
        const auto& grown=placing;
        const bool exact=planned || anchored;
        if(exact) { l+=grown[0]; t+=grown[1]; r+=grown[2]; b+=grown[3]; }
        auto rr=s ? s.visit([](auto const& e){ return e.CornerRadius(); }) : X::CornerRadius{};
        if(cut[0]) rr.TopLeft=rr.BottomLeft=0; if(cut[1]) rr.TopLeft=rr.TopRight=0; if(cut[2]) rr.TopRight=rr.BottomRight=0; if(cut[3]) rr.BottomLeft=rr.BottomRight=0;
        const double corners[4][3]{{l,t,rr.TopLeft},{r,t,rr.TopRight},{r,b,rr.BottomRight},{l,b,rr.BottomLeft}};
        const double clearance=p.channel ? std::max(0.0,p.channel->need_clearance/100.0) : 0.0;
        auto& need=p.need[std::max(0,index)];
        for(int i=0;i<lg_shell::radius_steps;++i) {
            const double R=lg_shell::radius_step(i);
            for(int k=0;k<4;++k) { auto const& c=corners[k]; if(std::min(c[0],c[1])<R) {
                double n=R-arc_room(c[0],c[1],c[2],R,clearance);
                if(exact) n=n>0.05 ? 99.0 : 0.0;
                if(n>need[k][i]) {
                    need[k][i]=n;
                    // Which element sets the corner's need at 28 DIP (diagnostics, 2026-11-22).
                    if(i==p.culprit_step && n>0) {
                        std::wstring type(get_class_name(fe)); if(const auto dot=type.rfind(L'.');dot!=std::wstring::npos) type=type.substr(dot+1);
                        wchar_t text[200]; swprintf_s(text,L"%ls #%ls %.1fx%.1f at %.1f,%.1f insets %.1f,%.1f radius %.1f%ls",type.c_str(),fe.Name().c_str(),x1-x0,y1-y0,x0,y0,c[0],c[1],c[2],leaf ? L" leaf" : L"");
                        p.culprit[std::max(0,index)][k]=text;
                    }
                }
            } }
        }
    }
}
// Quick Settings' main card as laid out after the 2026-11-22 footer, divider and centring
// changes: each element's type, name, box in the card, margin, padding, alignment, fill and
// stroke, written once. Structure only: no text is read.
// The first visible element with this name, within depth levels below at.
X::FrameworkElement find_named(X::DependencyObject const& at,std::wstring_view name,int depth) {
    if(auto ui=at.try_as<X::UIElement>(); ui && ui.Visibility()!=X::Visibility::Visible) return nullptr;
    if(auto fe=at.try_as<X::FrameworkElement>(); fe && fe.Name()==name) return fe;
    if(depth<=0) return nullptr;
    const int32_t count=X::Media::VisualTreeHelper::GetChildrenCount(at);
    for(int32_t i=0;i<count;++i) if(auto found=find_named(X::Media::VisualTreeHelper::GetChild(at,i),name,depth-1)) return found;
    return nullptr;
}
void dump_layout(X::DependencyObject const& at,X::FrameworkElement const& card,int depth,int& lines,int limit=420,int max_depth=16) {
    if(lines>=limit || depth>max_depth) return;
    auto fe=at.try_as<X::FrameworkElement>(); if(!fe) return;
    if(auto ui=at.try_as<X::UIElement>(); ui && ui.Visibility()!=X::Visibility::Visible) return;
    const int32_t count=X::Media::VisualTreeHelper::GetChildrenCount(at);
    Shape s(at);
    const auto fill=s ? s.visit([](auto const& e){ return e.Background(); }) : X::Media::Brush{nullptr};
    const auto thick=s ? s.visit([](auto const& e){ return e.BorderThickness(); }) : X::Thickness{};
    const auto stroke=s ? s.visit([](auto const& e){ return e.BorderBrush(); }) : X::Media::Brush{nullptr};
    const bool stroked=stroke && (thick.Left>0 || thick.Top>0 || thick.Right>0 || thick.Bottom>0);
    // Containers, and leaves that draw (a fill or a stroke) or are wide; small glyphs and text left out.
    const double w=fe.ActualWidth(),h=fe.ActualHeight();
    if(count>0 || fill || stroked || w>=100) {
        const auto o=fe.TransformToVisual(card).TransformPoint({0,0}); const auto m=fe.Margin();
        X::Thickness pad{}; if(s) pad=s.visit([](auto const& e){ return e.Padding(); });
        static constexpr wchar_t const* ha_names[]{L"L",L"C",L"R",L"S"}; static constexpr wchar_t const* va_names[]{L"T",L"C",L"B",L"S"};
        std::wstring row(size_t(depth)*2,L' ');
        const double corner=s ? s.visit([](auto const& e){ return e.CornerRadius(); }).TopLeft : -1.0;
        wchar_t text[700]; swprintf_s(text,L"%ls #%ls %.1fx%.1f at %.1f,%.1f m %.1f,%.1f,%.1f,%.1f pad %.1f,%.1f,%.1f,%.1f %ls%ls%ls%ls%ls fill %ls stroke %.1f,%.1f,%.1f,%.1f %ls r %.1f kids %d",
            short_class(fe).c_str(),fe.Name().c_str(),w,h,o.X,o.Y,m.Left,m.Top,m.Right,m.Bottom,pad.Left,pad.Top,pad.Right,pad.Bottom,
            ha_names[std::clamp(int(fe.HorizontalAlignment()),0,3)],va_names[std::clamp(int(fe.VerticalAlignment()),0,3)],
            std::isnan(fe.Width()) ? L"" : L" W",std::isnan(fe.Height()) ? L"" : L" H",transform_text(fe).c_str(),
            brush_text(fill).c_str(),thick.Left,thick.Top,thick.Right,thick.Bottom,stroked ? brush_text(stroke).c_str() : L"-",corner,count);
        row+=text; note(row.c_str()); ++lines;
    }
    for(int32_t i=0;i<count;++i) dump_layout(X::Media::VisualTreeHelper::GetChild(at,i),card,depth+1,lines,limit,max_depth);
}
#ifdef LG_SHELL_NC_DIAG
// Diagnostics build only (2026-12-21, the owner's report: a notification's plate in Notification Center is not round
// smoothly, and shows its native corner while Clear all slides it out). Each #ItemOpaquePlating with its ancestors up
// to the list item, its corners, box, opacity and transforms; the first walks also write the item's subtree.
void nc_plates(X::DependencyObject const& at,std::vector<X::FrameworkElement>& out,int depth) {
    if(depth>48 || out.size()>=6) return;
    if(auto fe=at.try_as<X::FrameworkElement>(); fe && fe.Name()==L"ItemOpaquePlating") { out.push_back(fe); return; }
    const int32_t n=X::Media::VisualTreeHelper::GetChildrenCount(at);
    for(int32_t i=0;i<n;++i) nc_plates(X::Media::VisualTreeHelper::GetChild(at,i),out,depth+1);
}
std::wstring nc_plate_text(X::FrameworkElement const& card,X::FrameworkElement const& fe) {
    Shape s(fe); const auto r=s ? s.visit([](auto const& e){ return e.CornerRadius(); }) : X::CornerRadius{};
    const auto o=fe.TransformToVisual(card).TransformPoint({0,0});
    wchar_t t[400]; swprintf_s(t,L"%ls %.1fx%.1f at %.1f,%.1f r %.1f,%.1f,%.1f,%.1f op %.2f fill %ls",short_class(fe).c_str(),fe.ActualWidth(),fe.ActualHeight(),o.X,o.Y,
        r.TopLeft,r.TopRight,r.BottomRight,r.BottomLeft,fe.Opacity(),s ? brush_text(s.visit([](auto const& e){ return e.Background(); })).c_str() : L"-");
    std::wstring text=t;
    int up=0; for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(fe);a && up<8;a=X::Media::VisualTreeHelper::GetParent(a),++up) {
        auto n=a.try_as<X::FrameworkElement>(); if(!n) continue;
        Shape sa(n); const auto ra=sa ? sa.visit([](auto const& e){ return e.CornerRadius(); }).TopLeft : -1.0;
        wchar_t row[200]; swprintf_s(row,L" < %ls#%ls r %.1f op %.2f%ls%ls",short_class(n).c_str(),n.Name().c_str(),ra,n.Opacity(),transform_text(n).c_str(),n.Clip() ? L" clip" : L"");
        text+=row;
        // The list item presenter's own children that draw (its backplate Border beside the item's view).
        if(auto lvip=n.try_as<X::Controls::Primitives::ListViewItemPresenter>()) {
            const auto pr=lvip.CornerRadius(); wchar_t pre[200]; swprintf_s(pre,L" [presenter r %.1f,%.1f,%.1f,%.1f bg %ls pointer-over %ls]",pr.TopLeft,pr.TopRight,pr.BottomRight,pr.BottomLeft,
                brush_text(lvip.Background()).c_str(),brush_text(lvip.PointerOverBackground()).c_str()); text+=pre;
            const int32_t kids=X::Media::VisualTreeHelper::GetChildrenCount(n);
            for(int32_t k=0;k<kids;++k) if(auto b=X::Media::VisualTreeHelper::GetChild(n,k).try_as<X::Controls::Border>()) {
                const auto br=b.CornerRadius(); wchar_t bp[220]; swprintf_s(bp,L" [backplate %.1fx%.1f r %.1f,%.1f,%.1f,%.1f op %.2f fill %ls stroke %ls]",b.ActualWidth(),b.ActualHeight(),br.TopLeft,br.TopRight,br.BottomRight,br.BottomLeft,b.Opacity(),
                    brush_text(b.Background()).c_str(),brush_text(b.BorderBrush()).c_str()); text+=bp; }
        }
        if(short_class(n).find(L"ListViewItem")!=std::wstring::npos && short_class(n).find(L"Presenter")==std::wstring::npos) break;
    }
    return text;
}
void nc_diag_note(Plane& p,wchar_t const* when) {
    if(!p.cards[0] || p.nc_rows>=600) return;
    std::vector<X::FrameworkElement> plates; nc_plates(p.cards[0],plates,0);
    std::wstring all; for(auto const& fe:plates) all+=L" | "+nc_plate_text(p.cards[0],fe);
    if(all==p.nc_last) return;
    p.nc_last=all; ++p.nc_rows;
    wchar_t head[80]; swprintf_s(head,L"nc %ls %llu: %zu plate(s)",when,GetTickCount64()%100000,plates.size()); note((std::wstring(head)+all).c_str());
    if(!plates.empty() && p.nc_dumps<3 && std::wstring_view(when)==L"walk") {
        ++p.nc_dumps; X::DependencyObject item=plates[0];
        for(int up=0;up<8 && item;++up) { auto n=item.try_as<X::FrameworkElement>(); if(n && short_class(n).find(L"ListViewItem")!=std::wstring::npos && short_class(n).find(L"Presenter")==std::wstring::npos) break; item=X::Media::VisualTreeHelper::GetParent(item); }
        if(item) { int lines=0; note(L"nc the first notification's item:"); try { dump_layout(item,p.cards[0],0,lines,160,20); } catch(...) { note(L"  (stopped by an error)"); } }
    }
}
#endif
// A notification plate for keep_plates (below): found by the walk, or reported when the TAP connected.
void remember_plate(Plane& p,X::Controls::Border const& b) {
    void* const key=get_abi(b.as<winrt::Windows::Foundation::IUnknown>());
    for(auto const& w:p.plates) if(auto x=w.get(); x && get_abi(x.as<winrt::Windows::Foundation::IUnknown>())==key) return;
    if(p.plates.size()<256) p.plates.push_back(winrt::make_weak(b));
}
// Quick Settings' inner clip (above): out by the glass's growth while the glass is up and round, its
// own insets otherwise. A new clip object (the shell made another) is taken as native as found.
void open_inner_clip(Plane& p) {
    if(!p.qs_layout || !p.cards[0]) return;
    auto root=find_named(p.cards[0],L"RootGrid",3); if(!root) return;
    auto clip=X::Hosting::ElementCompositionPreview::GetElementVisual(root).Clip();
    auto inset=clip ? clip.try_as<C::InsetClip>() : C::InsetClip{nullptr}; if(!inset) return;
    if(inset!=p.inner_clip) { p.inner_clip=inset; p.inner_native={inset.LeftInset(),inset.TopInset(),inset.RightInset(),inset.BottomInset()}; }
    const auto glass=p.shape(0); std::array<float,4> want=p.inner_native;
    if(p.hidden && glass.round()) for(int i=0;i<4;++i) want[i]-=float(glass.grow[i]);
    const std::array<float,4> now{inset.LeftInset(),inset.TopInset(),inset.RightInset(),inset.BottomInset()};
    if(now==want) return;
    inset.LeftInset(want[0]); inset.TopInset(want[1]); inset.RightInset(want[2]); inset.BottomInset(want[3]);
    if(!p.inner_told) { p.inner_told=true; wchar_t row[200]; swprintf_s(row,L"  inner clip of #RootGrid: insets %.1f,%.1f,%.1f,%.1f (native %.1f,%.1f,%.1f,%.1f)",want[0],want[1],want[2],want[3],
        p.inner_native[0],p.inner_native[1],p.inner_native[2],p.inner_native[3]); note(row); }
}
// One slice of the walk; the next slice is queued behind everything else on the UI thread. at_once:
// the whole walk now (a Quick Settings page switch, inside the layout pass).
void let_go(Plane& p);
void reshape_slice(std::shared_ptr<Plane> const& plane,bool at_once=false) {
    auto& p=*plane;
    try {
        if(!p.plane || !p.hidden) { p.pending.clear(); p.walking=false; return; }
        if(p.pending.empty()) {
            p.counts={}; ++p.walks; p.walk_moved=p.moved_content; for(auto& panel:p.need) for(auto& n:panel) n.fill(0);
            if(p.channel) { MemoryBarrier(); for(int i=0;i<lg_shell::max_islands;++i) for(int s=0;s<4;++s) p.walk_plan[i][s]=p.channel->plan_grow[i][s]; }
            p.culprit_step=5;
            if(p.qs_layout && p.channel && p.channel->footer_radius>0) p.culprit_step=std::clamp(int(std::lround((p.channel->footer_radius/100.0-8.0)/4.0)),0,lg_shell::radius_steps-1);
            if(p.dump_layout && p.walks==1 && p.cards[0]) {
                p.dump_layout=false; int lines=0; note(L"layout of card 1 as the shell laid it out:");
                try { dump_layout(p.cards[0],p.cards[0],0,lines); } catch(...) { note(L"  (layout dump stopped by an error)"); }
            }
            // Each Quick Settings sub-page's layout once, 600 ms after it appeared (its entrance over;
            // M4 S5): structure only, as above.
            if(p.qs_layout && p.cards[0] && p.page_dumps<8) {
                if(auto page=find_named(p.cards[0],L"FullScreenPageRoot",12)) {
                    void* const key=get_abi(page.as<winrt::Windows::Foundation::IUnknown>());
                    if(key!=p.page_key) { p.page_key=key; p.page_seen_at=GetTickCount64(); p.page_dumped=false; }
                    else if(!p.page_dumped && GetTickCount64()-p.page_seen_at>=600) {
                        p.page_dumped=true; ++p.page_dumps; int lines=0; note(L"layout of card 1 with a sub-page open:");
                        try { dump_layout(p.cards[0],p.cards[0],0,lines,700); } catch(...) { note(L"  (layout dump stopped by an error)"); }
                    }
                }
            }
            // The music card's layout, including the album cover, once per connection (M4 S8): structure only.
            if(p.qs_layout && p.cards[1] && !p.media_dumped && p.walks>=2) {
                p.media_dumped=true; int lines=0; note(L"layout of card 2 (music) as the shell laid it out:");
                try { dump_layout(p.cards[1],p.cards[1],0,lines,160); } catch(...) { note(L"  (layout dump stopped by an error)"); }
            }
            try { open_inner_clip(p); } catch(...) {}
#ifdef LG_SHELL_NC_DIAG
            if(p.nc_diag) try { nc_diag_note(p,L"walk"); } catch(...) {}
#endif
            for(auto& panel:p.culprit) for(auto& c:panel) c.clear();
            if(!p.clear) p.clear=X::Media::SolidColorBrush(winrt::Windows::UI::Color{0,0,0,0});
            // The native shadow on the panels and on the elements around them (as for the flyouts, M2).
            auto around=[&](X::DependencyObject at) {
                for(int level=0;at && level<6;++level,at=X::Media::VisualTreeHelper::GetParent(at))
                    if(auto ui=at.try_as<X::UIElement>()) try { unshadow(p,ui); } catch(...) {}
            };
            if(p.window_mode) { for(int i=0;i<lg_shell::max_islands;++i) if(p.cards[i]) { around(p.cards[i]); p.pending.push_back({p.cards[i],i}); if(p.clear_cover) push_overlays(p,p.cards[i],i); } }
            else { around(p.acrylic); if(auto root=p.plane.XamlRoot(); root && root.Content()) p.pending.push_back({root.Content(),-1}); }
        }
        const auto began=std::chrono::steady_clock::now(),until=at_once ? std::chrono::steady_clock::time_point::max() : began+std::chrono::microseconds(1500);
        while(!p.pending.empty() && std::chrono::steady_clock::now()<until) {
            auto item=std::move(p.pending.back()); p.pending.pop_back();
            auto const& at=item.at; const int index=item.index;
            if(at==p.plane) continue;
            if(auto ui=at.try_as<X::UIElement>(); ui && ui.Visibility()!=X::Visibility::Visible) continue;
            X::FrameworkElement panel=index<0 ? X::FrameworkElement(p.acrylic) : X::FrameworkElement(p.cards[index]);
            // A scrolling list shows its content only inside its viewport.
            auto clip=item.clip;
            if(auto scroller=at.try_as<X::Controls::ScrollViewer>()) try {
                const auto o=scroller.TransformToVisual(panel).TransformPoint({0,0});
                clip={std::max(clip[0],double(o.X)),std::max(clip[1],double(o.Y)),std::min(clip[2],o.X+scroller.ActualWidth()),std::min(clip[3],o.Y+scroller.ActualHeight())};
            } catch(...) {}
            const int32_t count=X::Media::VisualTreeHelper::GetChildrenCount(at);
            ++p.counts.seen;
            const unsigned moved_before=p.moved_content;
            try { reshape_one(p,at,panel,index,at==panel,count==0,item.clip,item.anchored,item.settling); } catch(...) {}
            const bool settling=item.settling || p.moved_content!=moved_before;
            // What a footer placed by the glass holds is placed by it too (decided just above).
            bool anchored=item.anchored;
            if(!anchored && p.qs_layout) if(auto f=p.shaped.find(get_abi(at.as<winrt::Windows::Foundation::IUnknown>())); f!=p.shaped.end()) anchored=f->second.footer;
            for(int32_t i=count-1;i>=0;--i) p.pending.push_back({X::Media::VisualTreeHelper::GetChild(at,i),index,clip,anchored,settling});
        }
        p.counts.ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count(); ++p.counts.slices;
        if(!p.pending.empty()) { p.plane.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Low,[plane](){ reshape_slice(plane); }); return; }
        // The measure for the host, and a line when it or anything else changed.
        bool need_changed=false;
        // Settled: this walk changed nothing and nothing waits for another look (lg_shell::Channel::need_settled).
        const bool settled=!(p.counts.outlines || p.counts.snaps || p.counts.corners || p.counts.acrylics || p.counts.deferred || p.moved_content!=p.walk_moved);
        bool stable=false;
        if(p.channel) {
            for(int panel=0;panel<lg_shell::max_islands;++panel) for(int k=0;k<4;++k) for(int i=0;i<lg_shell::radius_steps;++i) {
                const LONG value=LONG(std::lround(p.need[panel][k][i]*100));
                if(p.channel->need[panel][k][i]!=value) { p.channel->need[panel][k][i]=value; need_changed=true; }
            }
            bool plan_changed=false;
            for(int i=0;i<lg_shell::max_islands;++i) for(int s=0;s<4;++s) if(p.channel->need_plan[i][s]!=p.walk_plan[i][s]) { p.channel->need_plan[i][s]=p.walk_plan[i][s]; plan_changed=true; }
            // Stable: settled, and the same measure with the same plan as the walk before (an element
            // still sliding in changes it), and not a walk at once (a page switch, still sliding in).
            stable=settled && !need_changed && !plan_changed && !at_once;
            const bool settled_changed=p.channel->need_settled!=LONG(settled); p.channel->need_settled=LONG(settled);
            const bool stable_changed=p.channel->need_stable!=LONG(stable); p.channel->need_stable=LONG(stable);
            if(need_changed || settled_changed || stable_changed || plan_changed || p.channel->need_revision==0) { MemoryBarrier(); InterlockedIncrement(&p.channel->need_revision); }
            // A measure that is not stable yet is looked at again (a walk needs a layout pass or a shape
            // otherwise, and none may come once the page has stopped moving); a few times, then the host
            // decides on what it has.
            if(stable) p.confirms=0; else if(p.qs_layout && p.confirms<12) { ++p.confirms; p.dirty=true; }
        }
        // Each element taken out must reach as far as its card's glass grows now, and its corners on two
        // of the glass's edges must have the glass's radius (M4 S8, 2026-11-23: Quick Settings' upper area
        // stood 20 DIP above the glass, taken out by the 23 DIP the main card grows without the music card
        // while it grows 3 under it. The first opening after a connect took it out at radius 28, then the
        // radius went to 40 a third of a second later and the next walk missed the area, leaving its corners
        // at the earlier radius). One left behind asks for another
        // walk, 24 at most per shape.
        if(p.window_mode && p.lag_walks<24) {
            bool behind=false;
            for(auto& [key,e]:p.shaped) {
                if(!e.snapped || e.rigid || e.card<0 || e.card>=lg_shell::max_islands || !p.cards[e.card]) continue;
                // Only what a walk reaches: loaded, shown, with a size (not a closed sub-page's).
                { auto el=e.element.get(); if(!el || !el.IsLoaded() || el.Visibility()!=X::Visibility::Visible || el.ActualWidth()<1 || el.ActualHeight()<1) continue;
                  // Nor what a parent hides: Quick Settings' main page under an open sub-page (it was
                  // flagged at every walk and asked for 24 more per shape).
                  bool hidden_above=false;
                  for(X::DependencyObject a=X::Media::VisualTreeHelper::GetParent(el);a && a!=p.cards[e.card] && !hidden_above;a=X::Media::VisualTreeHelper::GetParent(a))
                      if(auto u=a.try_as<X::UIElement>()) hidden_above=u.Visibility()!=X::Visibility::Visible || u.Opacity()<=0.01;
                  if(hidden_above) continue; }
                const auto g=p.shape(e.card); if(!g.round()) continue;
                // Placed by a walk for another glass than the card's now (its radius or growth).
                bool off=std::abs(e.seen_radius-g.radius)>0.5; for(int i=0;i<4;++i) off=off || std::abs(e.seen_grow[i]-g.grow[i])>0.5;
                if(!off) continue;
                behind=true;
                if(p.lag_told<20) { ++p.lag_told; auto fe=e.element.get();
                    double c=-1.0; if(fe) if(Shape t(fe); t) c=t.visit([](auto const& x){ return x.CornerRadius(); }).TopLeft;
                    wchar_t row[340]; swprintf_s(row,L"  %ls #%ls of card %d placed for radius %.1f growth %.1f,%.1f,%.1f,%.1f (corner %.1f) while its glass is radius %.1f growth %.1f,%.1f,%.1f,%.1f: walked again",
                        fe ? short_class(fe).c_str() : L"?",fe ? fe.Name().c_str() : L"",e.card+1,e.seen_radius,e.seen_grow[0],e.seen_grow[1],e.seen_grow[2],e.seen_grow[3],c,g.radius,g.grow[0],g.grow[1],g.grow[2],g.grow[3]); note(row); }
            }
            if(behind) { ++p.lag_walks; p.dirty=true; }
        }
        if(p.window_mode) try { let_go(p); } catch(...) {}
        if(p.counts.outlines || p.counts.snaps || p.counts.corners || p.counts.shadows || p.counts.acrylics || need_changed) {
            // The growth the round shape would need at 28, 48 and 68 DIP, per panel (its most demanding corner).
            auto most=[&](int panel,int i){ double m=0; for(int k=0;k<4;++k) m=std::max(m,p.need[panel][k][i]); return m; };
            wchar_t needs[96]{}; for(int panel=0;panel<(p.window_mode ? lg_shell::max_islands : 1);++panel) {
                wchar_t one[48]; swprintf_s(one,L"%ls%.1f/%.1f/%.1f",panel ? L" | " : L"",most(panel,5),most(panel,10),most(panel,15)); wcscat_s(needs,one); }
            wchar_t row[400]; swprintf_s(row,L"reshaped (walk %u%ls): %u elements, %u outlines cleared, %u taken to the edge, %u corners, %u capsules, %u shadows, %u acrylics; growth needed at 28/48/68 DIP %ls; %.1f ms in %u slices%ls",
                p.walks,at_once ? L", at once" : L"",p.counts.seen,p.counts.outlines,p.counts.snaps,p.counts.corners,p.counts.capsules,p.counts.shadows,p.counts.acrylics,needs,p.counts.ms,p.counts.slices,stable ? L", stable" : settled ? L", settled" : L""); note(row);
            static constexpr wchar_t const* corner_names[4]{L"top-left",L"top-right",L"bottom-right",L"bottom-left"};
            if(need_changed) for(int panel=0;panel<(p.window_mode ? lg_shell::max_islands : 1);++panel) for(int k=0;k<4;++k) if(!p.culprit[panel][k].empty()) {
                wchar_t line[320]; swprintf_s(line,L"  panel %d %ls needs %.1f at %.0f DIP for %ls",panel+1,corner_names[k],p.need[panel][k][p.culprit_step],lg_shell::radius_step(p.culprit_step),p.culprit[panel][k].c_str()); note(line);
            }
        }
    } catch(...) { p.pending.clear(); }
    p.walked_at=GetTickCount64(); p.walking=false;
}
// Quick Settings' page switch (above): the card's height changed since the last look. Called after
// every layout pass, before the frame is drawn; the walk's own changes are laid out in the same pass.
void page_switch(std::shared_ptr<Plane> const& plane) {
    auto& p=*plane;
    if(!p.qs_layout || !p.hidden || !p.plane || !p.cards[0]) return;
    const double h=p.cards[0].ActualHeight();
    if(p.page_h<0) { p.page_h=h; return; }
    // For 400 ms after a switch every layout pass is walked at once: the new page is built over
    // several passes (60 of its 117 elements at the first), and its acrylic came a walk later.
    const auto now=GetTickCount64();
    if(std::abs(h-p.page_h)<0.5 && now>=p.switch_until) return;
    if(std::abs(h-p.page_h)>=0.5) { p.page_h=h; ++p.page_switches; p.switch_until=now+400; p.confirms=0; }
    p.pending.clear(); p.walking=true; p.at_once=true; reshape_slice(plane,true); p.at_once=false;
}
// The window's region (above): the shell's own box, as found, while the glass is down; widened by the
// glass's growth while it is up. Not cut to the window's size: Quick Settings' window is narrower while
// closed (450 px, 565 shown), and a region cut to that clipped the glass's right side at the next opening.
// Its top reaches the highest card shown, glass up or down (2026-12-10). At most openings Notification
// Center's shell first has a box round its closed layout (from 1057 px of 1380 on the owner's PC: the
// calendar's lower part only) and sets its open one 5 to 15 ms after the glass is up; once the second never
// reached the window (or came between this TAP's read and its write, which put the old one back), and that
// opening showed the calendar cut through its second row of dates, glass and content, for 21 s. The box
// put back after an opening kept it for the next. Only the top: the shell's sides and bottom were never
// short, and a slide (sideways, or up from below the screen) would move them on every frame.
LONG cards_top(Plane const& p) {
    LONG top=LONG_MAX; if(!p.channel) return top;
    for(int i=0;i<lg_shell::max_islands;++i) {
        auto const& r=p.channel->island[i];
        if(r.width>0 && r.height>0) top=std::min<LONG>(top,LONG(p.channel->layout_y)+r.y);
    }
    return top;
}
RECT region_wanted(Plane const& p,RECT const& native) {
    RECT box=native; if(!p.channel) return box;
    box.top=std::max(0L,std::min(box.top,cards_top(p))); if(!p.hidden) return box;
    const float scale=std::max(1,int(p.channel->scale_percent))/100.0F; float grow[4]{};
    for(int i=0;i<lg_shell::max_islands;++i) if(p.channel->shape_radius[i]>0) for(int s=0;s<4;++s) grow[s]=std::max(grow[s],p.channel->shape_grow[i][s]/100.0F);
    auto px=[&](float dip){ return LONG(std::ceil(dip*scale))+2; };
    if(grow[0]>0) box.left-=px(grow[0]); if(grow[1]>0) box.top-=px(grow[1]); if(grow[2]>0) box.right+=px(grow[2]); if(grow[3]>0) box.bottom+=px(grow[3]);
    box.left=std::max(0L,box.left); box.top=std::max(0L,box.top);
    return box;
}
// Whether the region is not what it should be (cheap: no window messages).
bool region_off(Plane const& p) {
    if(!p.window_mode || !p.window) return false;
    RECT box{}; const int type=GetWindowRgnBox(p.window,&box); if(type!=SIMPLEREGION && type!=COMPLEXREGION) return false;
    const RECT native=p.region_ours && EqualRect(&box,&p.our_box) ? p.native_box : box;
    const RECT wanted=region_wanted(p,native); return !EqualRect(&wanted,&box);
}
void fit_region(Plane& p) {
    if(!p.window_mode || !p.window) return;
    RECT box{}; const int type=GetWindowRgnBox(p.window,&box); if(type!=SIMPLEREGION && type!=COMPLEXREGION) return;
    if(!p.region_ours || !EqualRect(&box,&p.our_box)) { p.native_box=box; p.region_ours=false; }
    const RECT wanted=region_wanted(p,p.native_box); if(EqualRect(&wanted,&box)) return;
    HRGN r=CreateRectRgn(wanted.left,wanted.top,wanted.right,wanted.bottom); if(!r) return;
    if(!SetWindowRgn(p.window,r,TRUE)) { DeleteObject(r); return; }
    p.region_ours=!EqualRect(&wanted,&p.native_box); p.our_box=wanted;
    const LONG top=cards_top(p);
    wchar_t row[200]; swprintf_s(row,L"window region %ld,%ld-%ld,%ld (native %ld,%ld-%ld,%ld%ls)",wanted.left,wanted.top,wanted.right,wanted.bottom,
        p.native_box.left,p.native_box.top,p.native_box.right,p.native_box.bottom,top<p.native_box.top ? (L"; the cards from "+std::to_wstring(top)).c_str() : L""); note(row);
}
// From a frame or a layout pass: a region the shell set is fitted right after (queued, so no window
// message is sent from inside the shell's frame).
void fit_region_soon(std::shared_ptr<Plane> const& plane) {
    auto& p=*plane; if(p.region_queued || !region_off(p)) return;
    p.region_queued=true;
    try { p.plane.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::High,[plane](){ plane->region_queued=false; try { fit_region(*plane); } catch(...) {} }); }
    catch(...) { p.region_queued=false; }
}
// The plane's sprite and, in frame mode, its clip: the host's swap chain is the plane plus a margin
// on each side (shape_margin_px), and the glass inside it has the chosen radius and reaches past
// the plane by the chosen growth. Set again whenever the size or the host's choice changes.
void frame_shape(Plane& p,float scale,float w,float h) {
    const LONG margin=p.window_mode || !p.channel ? 0 : std::max<LONG>(0,LONG(p.channel->shape_margin_px));
    const auto glass=p.shape(-1);
    const double radius=p.window_mode ? p.radius : glass.radius;
    std::array<double,4> grow{}; if(!p.window_mode) for(int s=0;s<4;++s) grow[s]=std::min(glass.grow[s],margin/double(scale));
    if(margin==p.margin_px && radius==p.clip_radius && grow==p.clip_grow && w==p.sprite_w && h==p.sprite_h) return;
    p.margin_px=margin; p.clip_radius=radius; p.clip_grow=grow; p.sprite_w=w; p.sprite_h=h;
    const float m=float(margin),gl=float(grow[0])*scale,gt=float(grow[1])*scale,gr=float(grow[2])*scale,gb=float(grow[3])*scale;
    p.sprite.Size({w+2*m,h+2*m}); p.sprite.Scale({1/scale,1/scale,1}); p.sprite.Offset({-m/scale,-m/scale,0});
    if(p.geometry) { p.geometry.Offset({m-gl,m-gt}); p.geometry.Size({w+gl+gr,h+gt+gb}); p.geometry.CornerRadius({float(radius)*scale,float(radius)*scale}); }
}
// What was changed on one element, given back where it still holds what was set.
void give_back(Plane& p,X::FrameworkElement const& fe,Shaped& e) {
    if(e.bg_property) { fe.UnregisterPropertyChangedCallback(e.bg_property,e.bg_token); e.bg_property=nullptr; }
    if(e.unshadowed && !fe.Shadow()) fe.Shadow(e.shadow);
    if(e.faded && fe.Opacity()==0) fe.Opacity(e.opacity);
    if(e.snapped && same(fe.Margin(),e.margin_applied)) fe.Margin(e.margin);
    if(e.moved && same(fe.Margin(),e.moved_applied)) fe.Margin(e.moved_margin);
    if(e.sized) { fe.Width(e.width_own); fe.Height(e.height_own); }
    if(e.arc) { try { X::Hosting::ElementCompositionPreview::GetElementVisual(fe).Clip(e.arc_native); } catch(...) {} e.arc=false; }
    Shape s(fe); if(!s) return;
    if(e.padded && same(s.visit([](auto const& x){ return x.Padding(); }),e.padding_applied)) s.visit([&](auto const& x){ x.Padding(e.padding); });
    if(e.rounded && same(s.visit([](auto const& x){ return x.CornerRadius(); }),e.applied)) s.visit([&](auto const& x){ x.CornerRadius(e.original); });
    if(e.cleared && s.visit([](auto const& x){ return x.BorderBrush(); })==p.clear) s.visit([&](auto const& x){ x.BorderBrush(e.stroke); });
    if(e.thinned && same(s.visit([](auto const& x){ return x.BorderThickness(); }),X::Thickness{})) s.visit([&](auto const& x){ x.BorderThickness(e.thickness); });
    if(e.unfilled && s.visit([](auto const& x){ return x.Background(); })==p.clear) s.visit([&](auto const& x){ x.Background(e.acrylic); });
}
// Elements out of the live tree for 30 s while the flyout is shown (a closed sub-page's) given back and
// let go, so the records (which hold them, Shaped::held) do not keep every sub-page ever opened over a
// connection that lasts days. Looked at after a walk, at most every 5 s. Not while the flyout is hidden:
// what it shows again keeps its record. One that comes back later is taken out again as found.
void let_go(Plane& p) {
    if(!p.tracking) return;
    const ULONGLONG now=GetTickCount64(); if(now-p.let_go_at<5000) return; p.let_go_at=now;
    unsigned gone=0;
    for(auto it=p.shaped.begin();it!=p.shaped.end();) {
        auto& e=it->second; auto fe=e.held ? e.held : e.element.get();
        bool loaded=false; try { loaded=fe && fe.IsLoaded(); } catch(...) {}
        if(loaded) { e.unloaded_at=0; ++it; continue; }
        if(!e.unloaded_at) { e.unloaded_at=now; ++it; continue; }
        if(now-e.unloaded_at<30000) { ++it; continue; }
        if(fe) try { give_back(p,fe,e); } catch(...) {}
        it=p.shaped.erase(it); ++gone;
    }
    if(gone && p.let_go_told<20) { ++p.let_go_told; wchar_t row[160]; swprintf_s(row,L"  %u changed elements out of the tree for 30 s given back and let go (%zu kept)",gone,p.shaped.size()); note(row); }
}
// Notification Center's notification plates (#ItemOpaquePlating, 4 DIP natively) get the round preset's corner
// (plate_corners) as soon as the glass is up and again every frame while it stays up, not only at the walks (2026-12-21,
// the owner's report: the native corner during Clear all). The list's recycled containers (Clear all, a dismissed
// notification) came back with the native corner until the next walk. The shell adds each plate to its tree
// once (OnVisualTreeChange: plate_inbox); a recycled container keeps its plate and has its corner set again, which the
// next frame puts back. The records are the walk's (Shaped), so the glass's end gives the native corner back as it does
// for every other rounded element. On the UI thread.
void keep_plates(Plane& p) {
    {
        std::vector<com_ptr<::IInspectable>> added;
        { std::lock_guard hold(p.plate_inbox->lock); added.swap(p.plate_inbox->added); }
        for(auto& a:added) if(auto b=a.try_as<X::Controls::Border>()) remember_plate(p,b);
    }
    if(!p.hidden || !p.channel || !p.channel->shape_round || p.plates.empty()) return;
    unsigned kept=0;
    for(auto it=p.plates.begin();it!=p.plates.end();) {
        auto b=it->get(); if(!b) { it=p.plates.erase(it); continue; } ++it;
        const auto now=b.CornerRadius();
        void* const key=get_abi(b.as<winrt::Windows::Foundation::IUnknown>());
        auto rec=p.shaped.find(key);
        if(rec!=p.shaped.end() && !rec->second.element.get()) { p.shaped.erase(rec); rec=p.shaped.end(); }
        const double w=b.ActualWidth(),h=b.ActualHeight();
        const bool as_set=rec!=p.shaped.end() && rec->second.rounded && same(now,rec->second.applied);
        // The native corner: the record's while the plate has what was set here, else as found, or as the shell set it
        // again since; given back at the glass's end. The corner is worked out every time, as it depends on the plate's
        // size, which changes without the shell setting the corner again (2026-12-23).
        const auto native=as_set ? rec->second.original : now;
        const auto want=plate_corners(native,w,h);
        if(same(want,now)) continue;
        if(rec==p.shaped.end()) rec=p.shaped.emplace(key,shaped_for(b)).first;
        auto& e=rec->second; e.original=native; e.applied=want; e.rounded=true; e.width=w; e.height=h;
        b.CornerRadius(want); ++kept;
    }
    if(kept) {
        p.plates_kept+=kept;
        if(p.plates_told<20) { ++p.plates_told; wchar_t row[160]; swprintf_s(row,L"notification plates kept round: %u now, %u in all (%zu known)",kept,p.plates_kept,p.plates.size()); note(row); }
    }
}
// Notification Center's list trimmed to the glass (2026-12-23). The card's own corners are square while its glass is round
// (reshape_one), so a list as long as the panel ran past the glass's bottom corners. Its ScrollViewer is clipped to the
// glass's outline, in its own coordinates: the bottom corners lie where the glass has them, whatever the list's length,
// so a short list never meets them. The top is left open (the list's own viewport ends there). Looked at every frame, as
// the panel changes its height with the list; set only when the outline moved. On the UI thread.
void drop_list_clip(Plane& p) {
    if(!p.list_clipped) return;
    if(auto list=p.list.get()) try { X::Hosting::ElementCompositionPreview::GetElementVisual(list).Clip(p.list_native); } catch(...) {}
    p.list_clipped=false; p.list_native=nullptr; p.list_shape=nullptr;
}
void keep_list(Plane& p) {
    auto list=p.list.get();
    if(!list) { p.list_clipped=false; p.list_native=nullptr; p.list_shape=nullptr; return; }
    const auto glass=p.shape(p.list_card);
    auto card=p.list_card>=0 && p.list_card<lg_shell::max_islands ? p.cards[p.list_card] : nullptr;
    if(!p.hidden || !glass.round() || !card || !list.IsLoaded()) { drop_list_clip(p); return; }
    const double w=card.ActualWidth(),h=card.ActualHeight(); if(w<1 || h<1) return;
    const auto o=list.TransformToVisual(card).TransformPoint({0,0});
    const float R=float(glass.radius),open=2*R+float(h);
    const float box[5]{float(-o.X-glass.grow[0]),-o.Y-open,float(w-o.X+glass.grow[2]),float(h-o.Y+glass.grow[3]),R};
    bool moved=!p.list_clipped; for(int i=0;i<5 && !moved;++i) moved=std::abs(box[i]-p.list_box[i])>0.05F;
    if(!moved) return;
    if(!p.list_clipped) {
        auto v=X::Hosting::ElementCompositionPreview::GetElementVisual(list); auto c=v.Compositor();
        p.list_native=v.Clip(); p.list_shape=c.CreateRoundedRectangleGeometry(); v.Clip(c.CreateGeometricClip(p.list_shape)); p.list_clipped=true;
        if(!p.list_told) { p.list_told=true; wchar_t row[160]; swprintf_s(row,L"notification list trimmed to the glass: radius %.1f, %.1f,%.1f to %.1f,%.1f",box[4],box[0],box[1],box[2],box[3]); note(row); }
    }
    p.list_shape.Offset({box[0],box[1]}); p.list_shape.Size({box[2]-box[0],box[3]-box[1]}); p.list_shape.CornerRadius({R,R});
    for(int i=0;i<5;++i) p.list_box[i]=box[i];
}
// Everything changed is given back where it still holds what was set.
void unshape(Plane& p) {
    drop_list_clip(p);
    for(auto& [key,e]:p.shaped) if(auto fe=e.held ? e.held : e.element.get()) try { give_back(p,fe,e); } catch(...) {}
    if(p.inner_clip) try { p.inner_clip.LeftInset(p.inner_native[0]); p.inner_clip.TopInset(p.inner_native[1]); p.inner_clip.RightInset(p.inner_native[2]); p.inner_clip.BottomInset(p.inner_native[3]); } catch(...) {}
    p.inner_clip=nullptr; p.inner_told=false;
    p.shaped.clear(); p.pending.clear();
}

#include "start_menus.hpp"
struct ShellGlassTap:implements<ShellGlassTap,IObjectWithSite,IVisualTreeServiceCallback2> {
    com_ptr<IXamlDiagnostics> diagnostics; com_ptr<IVisualTreeService3> service;
    std::mutex mutex; bool released{}; com_ptr<::IInspectable> border; std::array<com_ptr<::IInspectable>,lg_shell::max_islands> cards; ULONGLONG last{},found_at{};
    lg_shell::Target const* target{};
    // Survey (test only, shell_glass_host --survey; 24H2 adaptation, 2026-12-03): the frame element by name, any type,
    // and its tree written to the notes; no plane is inserted.
    bool survey{}; com_ptr<::IInspectable> surveyed; std::wstring surveyed_type;
    // Notification Center's notification plates as the shell adds them, for the plane (keep_plates).
    std::shared_ptr<Plane::PlateInbox> plate_inbox{std::make_shared<Plane::PlateInbox>()};

    HRESULT __stdcall SetSite(IUnknown* site) noexcept override {
        if(!site) return S_OK;
        try {
            check_hresult(site->QueryInterface(__uuidof(IXamlDiagnostics),diagnostics.put_void()));
            BSTR text{}; check_hresult(diagnostics->GetInitializationData(&text));
            std::wstring data(text ? text : L""); SysFreeString(text);
            target=lg_shell::find_target(text_field(data,L"target=")); survey=text_field(data,L"survey=")==L"1";
            if(!target) { note(L"no target in the initialization data"); diagnostics=nullptr; return E_INVALIDARG; }
            check_hresult(site->QueryInterface(__uuidof(IVisualTreeService3),service.put_void()));
            std::thread([keep=get_strong(),data]() mutable { run(std::move(keep),data); }).detach();
            return S_OK;
        } catch(...) { return to_hresult(); }
    }
    HRESULT __stdcall GetSite(REFIID,void** value) noexcept override { if(value) *value=nullptr; return E_FAIL; }
    HRESULT __stdcall OnVisualTreeChange(ParentChildRelation,VisualElement element,VisualMutationType mutation) noexcept override {
        lg_diagnostics::VisualElementStrings strings(element);
        try {
            std::lock_guard lock(mutex); if(released) return S_OK;
            last=GetTickCount64();
            if(mutation!=Add || !element.Name || !element.Type) return S_OK;
            const std::wstring_view name(element.Name),type(element.Type);
            if(survey) {
                if(!surveyed && name==target->frame) { check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,surveyed.put())); surveyed_type=type; found_at=last; }
                return S_OK;
            }
            if(name==L"ItemOpaquePlating" && type==L"Windows.UI.Xaml.Controls.Border" && std::wstring_view(target->name)==L"notifications") {
                com_ptr<::IInspectable> plate;
                if(SUCCEEDED(diagnostics->GetIInspectableFromHandle(element.Handle,plate.put())) && plate) {
                    std::lock_guard hold(plate_inbox->lock); if(plate_inbox->added.size()<256) plate_inbox->added.push_back(std::move(plate)); }
                return S_OK;
            }
            if(target->window_mode()) {
                if(type!=L"Windows.UI.Xaml.Controls.Grid" && type!=L"Windows.UI.Xaml.Controls.Border") return S_OK;
                // One slot per element: stacked banners share a name (2026-12-04).
                for(int i=0;i<lg_shell::max_islands;++i) if(!cards[i] && !target->cards[i].empty() && lg_shell::card_name_matches(target->cards[i],name)) {
                    check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,cards[i].put())); found_at=last; break; }
            } else if(!border && name==target->frame && type==L"Windows.UI.Xaml.Controls.Border") {
                check_hresult(diagnostics->GetIInspectableFromHandle(element.Handle,border.put())); found_at=last;
            }
        } catch(...) {}
        return S_OK;
    }
    HRESULT __stdcall OnElementStateChanged(InstanceHandle,VisualElementState,LPCWSTR) noexcept override { return S_OK; }

    // Survey (test only, 2026-12-26): what Start opens over itself (the power button's menu) in the next 60 s: each open
    // popup of its XAML root once, 400 ms after it came, with its place in the window and any popup window of its own.
    static void survey_popups(X::FrameworkElement const& frame,HWND window) {
        struct Seen { std::vector<std::pair<X::UIElement,ULONGLONG>> popups; std::vector<X::UIElement> told; };
        auto seen=std::make_shared<Seen>(); note(L"survey: watching Start's popups for 60 s");
        for(const ULONGLONG end=GetTickCount64()+60000;GetTickCount64()<end;) {
            auto action=frame.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,[frame,seen,window]() {
                try {
                    auto root=frame.XamlRoot(); if(!root) return;
                    for(auto const& popup:X::Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
                        auto child=popup.Child(); if(!child || std::find(seen->told.begin(),seen->told.end(),child)!=seen->told.end()) continue;
                        auto it=std::find_if(seen->popups.begin(),seen->popups.end(),[&](auto const& e){ return e.first==child; });
                        if(it==seen->popups.end()) { seen->popups.push_back({child,GetTickCount64()}); continue; }
                        if(GetTickCount64()-it->second<400) continue;
                        seen->told.push_back(child);
                        auto fe=child.try_as<X::FrameworkElement>(); const auto at=child.TransformToVisual(nullptr).TransformPoint({0,0});
                        wchar_t a[400]; swprintf_s(a,L"survey popup: child %ls #%ls %.1fx%.1f at %.1f,%.1f in the window, offset %.1f,%.1f, constrained %d, light dismiss %d, theme %d",fe ? short_class(fe).c_str() : L"?",fe ? fe.Name().c_str() : L"",
                            fe ? fe.ActualWidth() : 0.0,fe ? fe.ActualHeight() : 0.0,at.X,at.Y,popup.HorizontalOffset(),popup.VerticalOffset(),int(popup.ShouldConstrainToRootBounds()),int(popup.IsLightDismissEnabled()),fe ? int(fe.ActualTheme()) : -1); note(a);
                        RECT w{}; GetWindowRect(window,&w); swprintf_s(a,L"survey popup: the window %ld,%ld..%ld,%ld",w.left,w.top,w.right,w.bottom); note(a);
                        for(HWND x=FindWindowExW(nullptr,nullptr,L"Xaml_WindowedPopupClass",nullptr);x;x=FindWindowExW(nullptr,x,L"Xaml_WindowedPopupClass",nullptr)) {
                            DWORD pid{}; GetWindowThreadProcessId(x,&pid); if(pid!=GetCurrentProcessId()) continue;
                            RECT r{}; GetWindowRect(x,&r); swprintf_s(a,L"survey popup: a window of its own %ld,%ld..%ld,%ld visible %d",r.left,r.top,r.right,r.bottom,int(IsWindowVisible(x))); note(a); }
                        int lines=0; if(fe) dump_layout(fe,fe,0,lines,160,40);
                    }
                } catch(...) { note(L"survey popups: an error"); }
            });
            action.wait_for(std::chrono::seconds(2)); Sleep(60);
        }
        note(L"survey: done with the popups");
    }
    // Survey (test only): the frame's ancestors and its tree written to the notes on the UI thread, then the
    // connection ends (step 9) with nothing inserted.
    template<class Fail> static void survey_tree(com_ptr<ShellGlassTap> const& self,HWND window,Fail& fail_early) {
        com_ptr<::IInspectable> found; std::wstring type;
        { std::lock_guard lock(self->mutex); self->released=true; found=std::move(self->surveyed); type=self->surveyed_type; self->service=nullptr; self->diagnostics=nullptr; }
        wchar_t row[400]; swprintf_s(row,L"survey of %ls: window 0x%llX, frame #%ls %ls",std::wstring(self->target->name).c_str(),
            (unsigned long long)(uintptr_t)window,std::wstring(self->target->frame).c_str(),found ? type.c_str() : L"not found"); note(row);
        if(!found) { fail_early(9,HRESULT_FROM_WIN32(ERROR_NOT_FOUND)); return; }
        Sleep(1500);   // the opening's tree settles
        auto frame=found.as<X::FrameworkElement>(); found=nullptr;
        auto done=std::make_shared<std::atomic<bool>>(false);
        frame.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,[frame,done]() {
            try {
                note(L"survey: the frame's ancestors, nearest first");
                for(X::DependencyObject at=X::Media::VisualTreeHelper::GetParent(frame);at;at=X::Media::VisualTreeHelper::GetParent(at)) {
                    auto fe=at.try_as<X::FrameworkElement>(); wchar_t a[300];
                    swprintf_s(a,L"  %ls #%ls %.1fx%.1f",fe ? short_class(fe).c_str() : L"?",fe ? fe.Name().c_str() : L"",fe ? fe.ActualWidth() : 0.0,fe ? fe.ActualHeight() : 0.0); note(a);
                }
                if(auto root=frame.XamlRoot()) { wchar_t a[200]; swprintf_s(a,L"survey: XAML root %.1fx%.1f scale %.2f",root.Size().Width,root.Size().Height,root.RasterizationScale()); note(a); }
                int lines=0; note(L"survey: the frame's tree (containers, and leaves that draw or are 100 DIP wide)");
                dump_layout(frame,frame,0,lines,1500,48);
                wchar_t a[80]; swprintf_s(a,L"survey: %d lines",lines); note(a);
            } catch(...) { note(L"survey stopped by an error"); }
            *done=true; });
        for(int i=0;i<200 && !*done;++i) Sleep(50);
        if(std::wstring_view(self->target->name)==L"start") survey_popups(frame,window);
        fail_early(9,E_ABORT);
    }
    // What the host is told if this thread fails before the plane is in (it waits for the event).
    struct Started { lg_shell::Channel* channel{}; HANDLE event{}; bool inserted{}; LONG step{}; };
    // The TAP's thread. Nothing may leave it: an exception that reached std::terminate here would end
    // the whole shell host, and in ShellExperienceHost a fault of Quick Settings' TAP would take
    // Notification Center with it (M4 S5: a Quick Settings fault leaves Notification Center, Start
    // and Search running).
    static void run(com_ptr<ShellGlassTap> self,std::wstring data) {
        Started started; bool apartment=false; HRESULT code=S_OK; std::wstring what;
        try { init_apartment(apartment_type::multi_threaded); apartment=true; serve(std::move(self),std::move(data),started); }
        catch(hresult_error const& e) { code=e.code(); what=e.message().c_str(); }
        catch(std::exception const& e) { code=E_UNEXPECTED; const std::string t(e.what()); what.assign(t.begin(),t.end()); }
        catch(...) { code=E_UNEXPECTED; what=L"unknown exception"; }
        if(FAILED(code)) {
            wchar_t row[300]; swprintf_s(row,L"FAIL the TAP's thread ended on an error 0x%08X (%ls) at step %ld%ls",unsigned(code),what.c_str(),started.step,
                started.inserted ? L" with the plane in" : L" before the plane was in"); note(row);
            // The channel stays mapped: a UI call still queued may write to it.
            if(started.channel && !started.inserted) { started.channel->step=started.step; started.channel->error=code; InterlockedExchange(&started.channel->state,lg_shell::failed); SetEvent(started.event); }
        }
        if(apartment) uninit_apartment();
    }
    static void serve(com_ptr<ShellGlassTap> self,std::wstring data,Started& started) {
        const HANDLE section=HANDLE(field(data,L"section=")),event=HANDLE(field(data,L"event=")),surface=HANDLE(field(data,L"surface="));
        const std::array<HANDLE,lg_shell::max_menus> menu_surfaces{HANDLE(field(data,L"menu0=")),HANDLE(field(data,L"menu1="))};
        // Test only (shell_glass_host --fault-test tap): this thread fails at the second opening.
        const bool fault_test=text_field(data,L"fault=")==L"1";
        auto channel=section ? static_cast<lg_shell::Channel*>(MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(lg_shell::Channel))) : nullptr;
        if(!channel) { note(L"no channel"); for(HANDLE h:{section,event}) if(h) CloseHandle(h); return; }
        started.channel=channel; started.event=event; started.step=1;
        auto& ch=*channel; auto fail=[&](LONG step,HRESULT error){ ch.step=step; ch.error=error; InterlockedExchange(&ch.state,lg_shell::failed); SetEvent(event); };
        // A failure before the plane exists: nothing on the UI thread holds the channel yet, so it is let go here
        // (code review S3, 2026-12-03: each failed connection kept a section and an event in the shell host).
        auto fail_early=[&](LONG step,HRESULT error){ fail(step,error); UnmapViewOfFile(channel); CloseHandle(section); CloseHandle(event); started.channel=nullptr; };
        InterlockedExchange(&ch.tap,ch.host==lg_shell::host_marker ? lg_shell::tap_marker : -1); InterlockedExchange(&ch.pid,LONG(GetCurrentProcessId()));
        const auto& target=*self->target; const bool window_mode=target.window_mode();
        const HWND window=own_window(target); ch.window=LONG(reinterpret_cast<intptr_t>(window));
        // Find the frame (or the cards), then let the diagnostics go.
        const auto start=GetTickCount64(); { std::lock_guard lock(self->mutex); self->last=start; }
        const HRESULT advise=self->service->AdviseVisualTreeChange(self.get());
        for(ULONGLONG now=GetTickCount64();;now=GetTickCount64()) {
            ULONGLONG last,found; bool all{true};
            { std::lock_guard lock(self->mutex); last=self->last; found=self->found_at; if(self->survey) all=bool(self->surveyed);
              if(window_mode) for(int i=0;i<lg_shell::max_islands;++i) all=all && (target.cards[i].empty() || self->cards[i] || (target.cards_change && i>0)); }
            // Cards that come and go (banners) wait for the first only: the others are found when shown.
            // Window mode waits for all cards unless the tree has been quiet for 400 ms (Quick
            // Settings' media card exists only while media plays). 40 ms after the last card found and
            // polled every 5 ms (were 100 and 20; 2026-11-30: the first opening was slow, and
            // until the plane is in, the flyout shows its native acrylic).
            if((found && all && now-found>=40) || (now-start>=400 && now-last>=400) || now-start>=4000) break;
            Sleep(5);
        }
        if(SUCCEEDED(advise)) self->service->UnadviseVisualTreeChange(self.get());
        if(self->survey) { survey_tree(self,window,fail_early); return; }
        com_ptr<::IInspectable> found; std::array<com_ptr<::IInspectable>,lg_shell::max_islands> found_cards;
        { std::lock_guard lock(self->mutex); self->released=true; found=std::move(self->border); found_cards=std::move(self->cards); self->service=nullptr; self->diagnostics=nullptr; }
        if(FAILED(advise)) { fail_early(1,advise); return; }
        if(window_mode ? !found_cards[0] : !found) { fail_early(2,HRESULT_FROM_WIN32(ERROR_NOT_FOUND)); return; }
        if(!window) { fail_early(3,HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE)); return; }
        auto plane=std::make_shared<Plane>(); plane->window_mode=window_mode; plane->channel=channel; plane->self=plane; plane->window=window;
        plane->plate_inbox=self->plate_inbox;   // the plates the shell reported while the TAP connected
        if(target.menus>0 && menu_surfaces[0] && menu_surfaces[1]) { plane->menus=std::make_shared<StartMenus>(); plane->menus->channel=channel; plane->menus->handles=menu_surfaces; }
        plane->dump_layout=plane->qs_layout=std::wstring(target.name)==L"quicksettings";
        plane->nc=std::wstring_view(target.name)==L"notifications";
#ifdef LG_SHELL_NC_DIAG
        plane->nc_diag=std::wstring(target.name)==L"notifications";
#endif
        winrt::Windows::UI::Core::CoreDispatcher dispatcher{nullptr};
        if(window_mode) {
            for(int i=0;i<lg_shell::max_islands;++i) { if(found_cards[i]) plane->cards[i]=found_cards[i].as<X::FrameworkElement>(); plane->card_names[i]=std::wstring(target.cards[i]); }
            plane->cards_change=target.cards_change; plane->clear_cover=target.clear_cover; plane->plane_in_frame=target.plane_in_frame; plane->frame_slides=target.frame_slides;
            dispatcher=plane->cards[0].Dispatcher();
        } else { plane->acrylic=found.as<X::Controls::Border>(); dispatcher=plane->acrylic.Dispatcher(); }
        found=nullptr; for(auto& c:found_cards) c=nullptr;
        // The cards relative to the plane (window mode); a card not shown has width 0.
        auto islands=[channel,plane]() {
            auto& ch=*channel;
            refind_cards(*plane);
            const float scale=plane->plane.XamlRoot() ? float(plane->plane.XamlRoot().RasterizationScale()) : 1.f;
            for(int i=0;i<lg_shell::max_islands;++i) {
                auto& r=ch.island[i]; auto const& card=plane->cards[i];
                // Banners: a card whose banner has gone may keep its size, and with others still up
                // the window stays, so it must not leave its island behind (card_in_view).
                if(!card || card.Visibility()!=X::Visibility::Visible || card.ActualWidth()<1 || card.ActualHeight()<1 ||
                   (plane->cards_change && !card_live(*plane,card))) { r.width=0; r.height=0; continue; }
                // The card's layout place (a transform on the card itself left out; the slide, on an
                // ancestor, included).
                const auto offset=card.ActualOffset(); const auto parent=X::Media::VisualTreeHelper::GetParent(card).try_as<X::UIElement>();
                const auto at=parent ? parent.TransformToVisual(plane->plane).TransformPoint({offset.x,offset.y}) : card.TransformToVisual(plane->plane).TransformPoint({0,0});
                r.x=LONG(std::lround(at.X*scale)); r.y=LONG(std::lround(at.Y*scale));
                r.width=LONG(std::lround(card.ActualWidth()*scale)); r.height=LONG(std::lround(card.ActualHeight()*scale));
                r.radius_percent=LONG(std::lround(plane->card_native(i)*100));
            }
        };
        // The channel stays mapped for the life of the process if the UI thread stops answering,
        // so a late call never writes to freed memory.
        auto layout=[channel,plane,islands]() {
            auto& ch=*channel;
            const float scale=plane->plane.XamlRoot() ? float(plane->plane.XamlRoot().RasterizationScale()) : 1.f;
            auto at=plane->plane.TransformToVisual(nullptr).TransformPoint({0,0});
            // A frame that slides (Target::frame_slides): its layout place, its own transform left out.
            if(plane->window_mode && plane->frame_slides && plane->parent)
                if(auto above=X::Media::VisualTreeHelper::GetParent(plane->parent).try_as<X::UIElement>()) {
                    const auto frame=plane->parent.ActualOffset(),own=plane->plane.ActualOffset();
                    at=above.TransformToVisual(nullptr).TransformPoint({frame.x+own.x,frame.y+own.y}); }
            if(plane->window_mode && plane->plane.XamlRoot()) {
                // Stretched to the window: the margins take the plane out to the root's edges.
                const auto size=plane->plane.XamlRoot().Size(); const double w=plane->plane.ActualWidth(),h=plane->plane.ActualHeight();
                const double left=at.X,top=at.Y,right=size.Width-(at.X+w),bottom=size.Height-(at.Y+h);
                if(plane->plane_in_frame && plane->layouts_told<8 && w>0) { ++plane->layouts_told; wchar_t row[200]; swprintf_s(row,L"plane %.1fx%.1f at %.1f,%.1f; root %.1fx%.1f; its Grid %.1fx%.1f",w,h,at.X,at.Y,size.Width,size.Height,
                    plane->parent ? plane->parent.ActualWidth() : -1.0,plane->parent ? plane->parent.ActualHeight() : -1.0); note(row); }
                if(!plane->plane_in_frame && (std::abs(left)>0.5 || std::abs(top)>0.5 || std::abs(right)>0.5 || std::abs(bottom)>0.5)) {
                    auto m=plane->plane.Margin(); m.Left-=left; m.Top-=top; m.Right-=right; m.Bottom-=bottom; plane->plane.Margin(m); ++plane->margin_moves; }
                islands();
            }
            const float w=float(plane->plane.ActualWidth())*scale,h=float(plane->plane.ActualHeight())*scale;
            const LONG x=LONG(at.X*scale+0.5f),y=LONG(at.Y*scale+0.5f),width=LONG(w+0.5f),height=LONG(h+0.5f);
            frame_shape(*plane,scale,w,h);
            if(x==ch.layout_x && y==ch.layout_y && width==ch.width && height==ch.height) return;
            // Scale and radius first: the host builds its glass once it sees a size (2026-12-04).
            ch.scale_percent=LONG(scale*100+0.5f); ch.radius_percent=LONG(plane->radius*100+0.5);
            ch.layout_x=x; ch.layout_y=y; ch.width=width; ch.height=height; InterlockedIncrement(&ch.layout_revision);
        };
        // Every frame while tracked: where the plane is now (its transform includes render
        // transforms) and, in window mode, where the cards are.
        auto tick=[channel,plane,islands]() {
            auto& ch=*channel;
            const float scale=plane->plane.XamlRoot() ? float(plane->plane.XamlRoot().RasterizationScale()) : 1.f;
            const auto at=plane->plane.TransformToVisual(nullptr).TransformPoint({0,0});
            if(plane->window_mode) islands();
            ch.frame_x=LONG(at.X*scale+0.5f); ch.frame_y=LONG(at.Y*scale+0.5f); InterlockedIncrement(&ch.frame_sequence);
            if(plane->menus && plane->hidden) try { plane->menus->tick(plane->plane.XamlRoot(),plane->window); } catch(...) {}
            if(plane->window_mode) fit_region_soon(plane);
            if(plane->window_mode && !plane->plates.empty()) try { keep_plates(*plane); } catch(...) {}
            if(plane->nc) try { keep_list(*plane); } catch(...) {}
#ifdef LG_SHELL_NC_DIAG
            if(plane->nc_diag) try { nc_diag_note(*plane,L"frame"); } catch(...) {}
#endif
            plane->passes=0; plane->held=false; plane->margin_moves=0; plane->walk_changes=0; // a frame: layout came to rest
        };
        struct Result { std::atomic<HRESULT> hr{E_PENDING}; std::atomic<LONG> step{4}; };
        auto result=std::make_shared<Result>(); const auto frame_name=std::wstring(target.frame);
        // High: ahead of the opening's own layout and animation work on the UI thread (was Normal).
        auto insert=dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::High,[result,layout,plane,surface,frame_name]() {
            auto& step=result->step;
            try {
                plane->plane=X::Controls::Grid(); plane->plane.Name(L"LiquidGlassShellPlane"); plane->plane.IsHitTestVisible(false);
                uint32_t index{};
                if(plane->window_mode) {
                    // The Grid the cards slide inside: the nearest ancestor of a card named frame_name.
                    X::DependencyObject at=plane->cards[0];
                    for(at=X::Media::VisualTreeHelper::GetParent(at);at;at=X::Media::VisualTreeHelper::GetParent(at))
                        if(auto fe=at.try_as<X::FrameworkElement>(); fe && fe.Name()==frame_name) break;
                    if(!at) throw hresult_error(HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
                    auto host=at.as<X::Controls::Grid>(); plane->parent=host; step=5;
                    X::Controls::Grid::SetRowSpan(plane->plane,std::max<int32_t>(1,int32_t(host.RowDefinitions().Size())));
                    X::Controls::Grid::SetColumnSpan(plane->plane,std::max<int32_t>(1,int32_t(host.ColumnDefinitions().Size())));
                    plane->radius=plane->card_native(0);
                    host.Children().InsertAt(0,plane->plane); step=6; // first child: under the sliding content
                } else {
                    auto acrylic=plane->acrylic;
                    plane->parent=X::Media::VisualTreeHelper::GetParent(acrylic).as<X::Controls::Panel>(); step=5;
                    plane->radius=acrylic.CornerRadius().TopLeft; plane->opacity=acrylic.Opacity();
                    X::Controls::Grid::SetRow(plane->plane,X::Controls::Grid::GetRow(acrylic)); X::Controls::Grid::SetRowSpan(plane->plane,X::Controls::Grid::GetRowSpan(acrylic));
                    X::Controls::Grid::SetColumn(plane->plane,X::Controls::Grid::GetColumn(acrylic)); X::Controls::Grid::SetColumnSpan(plane->plane,X::Controls::Grid::GetColumnSpan(acrylic));
                    plane->plane.Margin(acrylic.Margin());
                    if(!plane->parent.Children().IndexOf(acrylic,index)) throw hresult_error(HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
                    plane->parent.Children().InsertAt(index+1,plane->plane); step=6;
                }
                auto compositor=X::Hosting::ElementCompositionPreview::GetElementVisual(plane->plane).Compositor();
                C::ICompositionSurface wrapped{nullptr};
                check_hresult(compositor.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateCompositionSurfaceForHandle(surface,
                    reinterpret_cast<ABI::Windows::UI::Composition::ICompositionSurface**>(put_abi(wrapped)))); step=7;
                auto brush=compositor.CreateSurfaceBrush(wrapped); brush.Stretch(C::CompositionStretch::None);
                // Window mode: the host's glass keeps the widest size the window had (Quick Settings
                // is narrower for a moment as it opens) and is anchored to the window's right edge,
                // so a narrower plane shows the right-hand part of it.
                brush.HorizontalAlignmentRatio(plane->window_mode ? 1.0F : 0.0F); brush.VerticalAlignmentRatio(0);
                plane->sprite=compositor.CreateSpriteVisual(); plane->sprite.Brush(brush);
                // Frame mode clips to the frame's corners; in window mode the glass draws the cards' shapes itself.
                if(!plane->window_mode) { plane->geometry=compositor.CreateRoundedRectangleGeometry(); plane->sprite.Clip(compositor.CreateGeometricClip(plane->geometry)); }
                X::Hosting::ElementCompositionPreview::SetElementChildVisual(plane->plane,plane->sprite); step=8;
                // As below: a size change of the plane moves its margin too, inside layout's own loop.
                plane->sized=plane->plane.SizeChanged([layout,plane](auto&&,auto&&){
                    if(plane->tracking && ++plane->passes>24) {
                        if(!plane->held) { plane->held=true; ++plane->bursts;
                            if(plane->bursts<=20) { wchar_t row[200]; swprintf_s(row,L"layout pass burst %u (size changes): 24 in one frame (plane margin moved in %u); our reactions wait for the next frame",plane->bursts,plane->margin_moves); note(row); } }
                        return;
                    }
                    try { layout(); } catch(...) {} });
                plane->laid=plane->plane.LayoutUpdated([layout,plane](auto&&,auto&&){
                    if(plane->menus && plane->tracking && plane->hidden) try { plane->menus->laid_out(plane->plane.XamlRoot()); } catch(...) {}
                    // XAML repeats layout while a pass changes it and gives up with a layout cycle
                    // (0x88000FA8, ShellExperienceHost ends) after a few hundred; our reactions to a pass
                    // must never feed that. Past 24 passes in one frame they wait for the next frame,
                    // and the burst is written down with what they changed.
                    if(plane->tracking && ++plane->passes>24) {
                        if(!plane->held) { plane->held=true; ++plane->bursts;
                            if(plane->bursts<=20) { wchar_t row[220]; swprintf_s(row,L"layout pass burst %u: 24 passes in one frame (plane margin moved in %u, page walks changed something in %u); our reactions wait for the next frame",
                                plane->bursts,plane->margin_moves,plane->walk_changes); note(row); } }
                        plane->dirty=true; return;
                    }
                    try { layout(); } catch(...) {} plane->dirty=true;
                    const unsigned moved=plane->moved_content,walks=plane->walks;
                    try { page_switch(plane); } catch(...) {}
                    // A walk's counts start at 0, so any above is a change it made.
                    if(plane->walks!=walks && (plane->counts.snaps+plane->counts.corners+plane->counts.acrylics+plane->counts.outlines>0 || plane->moved_content!=moved)) ++plane->walk_changes;
                    try { fit_region_soon(plane); } catch(...) {}
                });
                layout(); result->hr=S_OK;
            } catch(hresult_error const& e) { result->hr=e.code(); } catch(...) { result->hr=E_UNEXPECTED; }
        });
        if(insert.wait_for(std::chrono::seconds(5))!=winrt::Windows::Foundation::AsyncStatus::Completed || FAILED(result->hr.load())) {
            // What the insert did is taken back on the UI thread (code review S4, 2026-12-03): queued behind the insert
            // at the same priority, so it also runs after an insert that was late. The channel stays mapped (a
            // handler registered by a late insert still holds it until the rollback has run).
            try {
                dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::High,[plane]() {
                    try {
                        if(!plane->plane) return;
                        if(plane->sized) plane->plane.SizeChanged(plane->sized);
                        if(plane->laid) plane->plane.LayoutUpdated(plane->laid);
                        X::Hosting::ElementCompositionPreview::SetElementChildVisual(plane->plane,nullptr);
                        uint32_t index{}; if(plane->parent && plane->parent.Children().IndexOf(plane->plane,index)) plane->parent.Children().RemoveAt(index);
                        plane->sprite=nullptr; plane->geometry=nullptr; plane->plane=nullptr; plane->parent=nullptr;
                        note(L"a failed plane insert taken back");
                    } catch(...) { note(L"taking back a failed plane insert failed"); }
                });
            } catch(...) {}
            const HRESULT hr=result->hr.load(); fail(result->step.load(),hr==E_PENDING ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : hr); return; }
        ch.step=result->step.load(); InterlockedExchange(&ch.state,lg_shell::inserted); SetEvent(event); started.inserted=true; started.step=9;
        wchar_t row[200]; swprintf_s(row,L"%ls plane inserted %ldx%ld layout %ld,%ld scale=%ld%% radius=%.1f%ls",std::wstring(target.name).c_str(),
            ch.width,ch.height,ch.layout_x,ch.layout_y,ch.scale_percent,plane->radius,window_mode ? (plane->cards[2] ? L" (window mode, 3 cards)" : plane->cards[1] ? L" (window mode, 2 cards)" : L" (window mode, 1 card)") : L""); note(row);
        // Host requests, applied on the UI thread. excluded: what this TAP last set, so that the
        // end gives back only an exclusion it made.
        LONG exclude_seen{},track_seen{},hide_seen{},shape_seen{}; DWORD excluded{};
        // Never throws: a dispatcher that has shut down (the window going away) refuses the call. True only when the
        // work ran to its end (code review S1, 2026-12-03: work that threw counted as done).
        auto on_ui=[&](auto&& work) {
            try {
                auto done=std::make_shared<std::atomic<bool>>(false);
                auto action=dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::High,[plane,work,done]() { try { work(*plane); done->store(true); } catch(...) {} });
                return action.wait_for(std::chrono::seconds(2))==winrt::Windows::Foundation::AsyncStatus::Completed && done->load();
            } catch(...) { return false; }
        };
        // The native acrylic: the frame's opacity, or the cards' Background (kept to give back).
        auto set_native=[](Plane& p,bool hide) {
            if(p.window_mode) {
                for(int i=0;i<lg_shell::max_islands;++i) if(auto card=p.cards[i]) {
                    // Transparent, not null: an empty part of the card stays hit-testable (a click
                    // there must not fall through to the light-dismiss overlay and close the flyout).
                    if(hide && !p.hidden) hide_card(p,i,card);
                    else if(!hide && p.hidden) show_card(p,i,card);
                }
                if(hide && !p.hidden) set_covers(p,true); else if(!hide && p.hidden) set_covers(p,false);
            } else p.acrylic.Opacity(hide ? 0 : p.opacity);
            if(!hide && p.menus) p.menus->end();
            if(!hide && p.hidden) unshape(p);
            p.hidden=hide;
            if(hide) p.dirty=true; // the loop below starts the first walk
            if(hide && p.window_mode) try { keep_plates(p); } catch(...) {}   // the plates round before the first walk
            if(hide && p.nc) try { keep_list(p); } catch(...) {}
        };
        // Window mode: the window's region (2026-11-22: Quick Settings' and Notification
        // Center's glass was cut off at the old edge). Both windows have a region, a rectangle round
        // the cards with a small margin (Quick Settings: 15 px to the left of its card); the glass
        // grown past the cards (23 DIP there) was cut by it. While the glass is up the region is
        // widened by the glass's growth on each side, again whenever the shell sets its own, and the
        // native one is put back after (as the taskbar's window preview does, M2).
        // Fitted on the UI thread (fit_region): after every layout pass and frame, and here every 50 ms.
        ULONGLONG region_checked{},refill_checked{};
        bool orphaned=false,faulted=false; unsigned openings_seen{};
        try {
        while(!ch.stop) {
            // The host beats every loop. Its absence for 3 s means it is gone; a suspended shell
            // host does not run this loop, and on resume a living host's beat is fresh.
            const auto beat=ULONGLONG(InterlockedCompareExchange64(&ch.host_beat,0,0));
            if(beat && GetTickCount64()>beat && GetTickCount64()-beat>lg_shell::heartbeat_limit_ms) { orphaned=true; break; }
            if(const LONG request=ch.exclude_request; request!=exclude_seen) {
                exclude_seen=request; const DWORD value=DWORD(ch.exclude_value);
                auto outcome=std::make_shared<LONG>(-1);
                on_ui([window,value,outcome](Plane&){ *outcome=SetWindowDisplayAffinity(window,value) ? 0 : LONG(GetLastError()); });
                if(*outcome==0) excluded=value;
                ch.exclude_result=*outcome; InterlockedExchange(&ch.exclude_done,request);
            }
            if(const LONG track=ch.track; track!=track_seen) {
                track_seen=track;
                if(track && ++openings_seen==2 && fault_test) throw hresult_error(E_FAIL,L"fault test: the TAP's thread fails at the second opening");
                on_ui([track,tick](Plane& p){
                    if(track && !p.tracking) { p.tracking=true; p.rendering=X::Media::CompositionTarget::Rendering([tick](auto&&,auto&&){ try { tick(); } catch(...) {} }); }
                    else if(!track && p.tracking) { X::Media::CompositionTarget::Rendering(p.rendering); p.tracking=false; if(p.menus) p.menus->end(); }
                });
            }
            if(const LONG hide=ch.hide_native; hide!=hide_seen) {
                hide_seen=hide; auto ch_ptr=channel;
                on_ui([hide,ch_ptr,set_native](Plane& p){ set_native(p,hide!=0); ch_ptr->native_hidden=hide; });
            }
            // The host's choice of shape: the sprite and clip (frame mode) now, the tints with the next walk.
            if(const LONG revision=ch.shape_revision; revision!=shape_seen) {
                shape_seen=revision; MemoryBarrier();
                on_ui([ch_ptr=channel](Plane& p){
                    const float scale=p.plane.XamlRoot() ? float(p.plane.XamlRoot().RasterizationScale()) : 1.f;
                    frame_shape(p,scale,float(p.plane.ActualWidth())*scale,float(p.plane.ActualHeight())*scale); p.dirty=true; p.confirms=0; p.lag_walks=0; p.strays=0;
                    // A card's growth or radius changed (a card came or went, a page was planned anew, the
                    // radius was decided): what is taken out follows in this frame, by a walk at once, not
                    // 150 ms or more later at low priority.
                    bool grew=false; for(int i=0;i<lg_shell::max_islands;++i) { for(int s=0;s<4;++s) if(p.grow_seen[i][s]!=ch_ptr->shape_grow[i][s]) { p.grow_seen[i][s]=ch_ptr->shape_grow[i][s]; grew=true; }
                        if(p.radius_seen[i]!=ch_ptr->shape_radius[i]) { p.radius_seen[i]=ch_ptr->shape_radius[i]; grew=true; } }
                    if(grew && p.window_mode && p.hidden && p.plane) if(auto self=p.self.lock()) { p.pending.clear(); p.walking=true; p.at_once=true; reshape_slice(self,true); p.at_once=false; }
                });
                InterlockedExchange(&ch.shape_done,revision);
            }
            // Reshaping under the glass: after the native acrylic went and after layout passes,
            // at most every 150 ms, at low priority on the UI thread.
            if(hide_seen && plane->dirty.load() && !plane->walking.load() && GetTickCount64()-plane->walked_at.load()>=150) {
                plane->dirty=false; plane->walking=true;
                try { dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Low,[plane](){ reshape_slice(plane); }); } catch(...) { plane->walking=false; }
            }
            // Fills the shell set again over ours while the glass is up (a theme switch), every 250 ms.
            if(window_mode && hide_seen && GetTickCount64()-refill_checked>=250 && !plane->refilling.exchange(true)) {
                refill_checked=GetTickCount64();
                try { dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Low,[plane](){ try { keep_cleared(*plane); } catch(...) {} plane->refilling=false; }); } catch(...) { plane->refilling=false; }
            }
            // The region, checked every 50 ms as well (the frames run only while shown).
            if(window_mode && GetTickCount64()-region_checked>=50) {
                region_checked=GetTickCount64();
                if(region_off(*plane)) on_ui([](Plane& p){ fit_region(p); });
            }
            Sleep(4);
        }
        } catch(...) {
            // Everything is given back below, and the host, seeing the state, connects again.
            HRESULT code=E_UNEXPECTED; std::wstring what=L"unknown exception";
            try { throw; } catch(hresult_error const& e) { code=e.code(); what=e.message().c_str(); } catch(std::exception const& e) { const std::string t(e.what()); what.assign(t.begin(),t.end()); } catch(...) {}
            faulted=true; ch.error=code;
            wchar_t row[300]; swprintf_s(row,L"FAIL in the TAP's loop 0x%08X (%ls): giving everything back",unsigned(code),what.c_str()); note(row);
        }
        if(orphaned) { InterlockedExchange(&ch.gave_back,1); note(L"host heartbeat stopped: giving everything back"); }
        const bool removed=on_ui([window,excluded,set_native](Plane& p){
            // The shell's own region back, if the window still has ours.
            if(p.region_ours) { RECT box{};
                if(GetWindowRgnBox(window,&box)!=ERROR && EqualRect(&box,&p.our_box)) if(HRGN r=CreateRectRgn(p.native_box.left,p.native_box.top,p.native_box.right,p.native_box.bottom)) { if(!SetWindowRgn(window,r,TRUE)) DeleteObject(r); }
                p.region_ours=false; }
            if(p.menus) p.menus->end();
            if(excluded) SetWindowDisplayAffinity(window,WDA_NONE);
            if(p.tracking) { X::Media::CompositionTarget::Rendering(p.rendering); p.tracking=false; }
            if(p.hidden) set_native(p,false);
            p.plane.SizeChanged(p.sized); p.plane.LayoutUpdated(p.laid);
            X::Hosting::ElementCompositionPreview::SetElementChildVisual(p.plane,nullptr);
            uint32_t index{}; if(p.parent.Children().IndexOf(p.plane,index)) p.parent.Children().RemoveAt(index);
            p.sprite=nullptr; p.geometry=nullptr; p.plane=nullptr; p.parent=nullptr; p.acrylic=nullptr; for(auto& c:p.cards) c=nullptr;
        });
        if(faulted) ch.step=10;
        InterlockedExchange(&ch.state,removed && !faulted ? lg_shell::removed : lg_shell::failed); SetEvent(event);
        note(removed ? L"plane removed, native look restored" : L"plane removal timed out");
        // The surface handle stays open for the life of the process (one per connection): the
        // composition surface made from it may be let go only at a later commit, and closed under it
        // the handle's value can name another object by then. M4 S5: after a Quick Settings TAP
        // gave back and its host connected again, Notification Center's first connection ended
        // ShellExperienceHost with an access violation in dcomp.dll.
        // The channel is unmapped only when everything was taken back (code review S1, 2026-12-03): after a removal that
        // timed out, queued UI work and the plane's handlers still hold it, and would write to freed memory. It then
        // stays mapped for the life of the process, as the comment at `layout` says.
        if(removed) UnmapViewOfFile(channel);
        CloseHandle(section); CloseHandle(event);
    }
};
struct Factory:implements<Factory,IClassFactory> {
    HRESULT __stdcall CreateInstance(IUnknown* outer,REFIID iid,void** value) noexcept override {
        if(!value) return E_POINTER; *value=nullptr; if(outer) return CLASS_E_NOAGGREGATION;
        try { return make_self<ShellGlassTap>()->QueryInterface(iid,value); } catch(...) { return to_hresult(); }
    }
    HRESULT __stdcall LockServer(BOOL) noexcept override { return S_OK; }
};
}
extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID id,REFIID iid,void** value) {
    if(!value) return E_POINTER; *value=nullptr;
    if(id!=lg_shell::tap_clsid) return CLASS_E_CLASSNOTAVAILABLE;
    try { return make_self<Factory>()->QueryInterface(iid,value); } catch(...) { return to_hresult(); }
}
extern "C" HRESULT __stdcall DllCanUnloadNow() { return S_FALSE; }
