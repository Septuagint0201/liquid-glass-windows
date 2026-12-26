// Shell glass for Start and Search (M3, docs/m3-start-and-search-plan-2026-11-20.md): what the
// host (shell_glass_host.exe, medium integrity) and the TAP inside the shell host
// (shell_glass_tap.dll) share. The channel is an unnamed section the host duplicates into the
// shell host together with an event and the composition surface handle (S2, S3); their values and
// the target go in the diagnostics initialization data.
#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <array>
#include <string>
#include <string_view>
namespace lg_shell {
// Window mode (M4 S3): the cards of a flyout window, drawn as islands of one glass. Physical
// pixels relative to the plane; width 0 for a card that is not shown. Three: Windows shows up to
// three notification banners at once, each a card of its own (2026-12-04: with two or three
// banners up, only one had glass and the others stayed native).
inline constexpr int max_islands=3;
// The menus Start opens over itself, each in a window of its own (start_menus.hpp, 2026-12-26): two, a menu and a
// submenu. TAP to host: the window's rectangle on the screen (physical px), the glass in it (left, top, width,
// height, radius; DIP x100) and ordinal (0: none; a new rectangle has a new one); revision moves on after a change.
// Host to TAP: the ordinal whose first glass frame is presented, or that it has no backdrop for.
inline constexpr int max_menus=2;
struct MenuGlass { volatile LONG ordinal,x,y,width,height,scale_percent,glass[5],revision; volatile LONG presented,refused; };
struct IslandRect { volatile LONG x,y,width,height,radius_percent; };
// The glass's shape (2026-11-21). Classic: the native corner. Round (the style's radius at
// 24 or more): a larger corner, and the panel larger on each side by what its content at the
// corners needs to stay inside the arc (as the round window preview's capsule rule did, M2), within
// the free space around it. The TAP measures that need for these candidate radii.
inline constexpr int radius_steps=24;
inline constexpr float radius_step(int i) { return 8.0F+4.0F*float(i); } // 8, 12, ... 100 DIP
inline constexpr CLSID tap_clsid{0x3ad97582,0x0e5b,0x4a18,{0xa2,0x21,0x67,0x3f,0x92,0x1c,0x44,0x15}};
inline constexpr LONG host_marker=0x48535436,tap_marker=0x54415036;
// The TAP gives everything back by itself when the host's heartbeat is this old (a host that died
// would otherwise leave the native acrylic hidden and the window excluded from capture).
inline constexpr ULONGLONG heartbeat_limit_ms=3000;
enum State : LONG { waiting=0, inserted=1, removed=2, failed=-1 };
struct alignas(8) Channel {
    volatile LONG host,tap,pid;
    // Host to TAP.
    volatile LONG stop;                   // remove everything and finish
    volatile LONG track;                  // report the plane's position on every frame (while shown)
    volatile LONG hide_native;            // 1: the frame's native acrylic hidden (opacity 0)
    volatile LONG exclude_request,exclude_value; // request number, wanted WDA (0 none, 0x11 exclude)
    alignas(8) volatile LONG64 host_beat; // host's GetTickCount64, every loop
    // TAP to host.
    volatile LONG state,error,step;
    volatile LONG window;                 // the shell host's CoreWindow (HWND as LONG)
    volatile LONG width,height,scale_percent,radius_percent; // plane, physical px; corner radius DIP x100
    volatile LONG layout_x,layout_y,layout_revision;           // plane position by layout, window px
    volatile LONG frame_x,frame_y,frame_sequence;              // by the last Rendering tick (track=1)
    volatile LONG exclude_done,exclude_result;                 // last request handled; 0 or Win32 error
    volatile LONG native_hidden;          // what hide_native was applied as
    volatile LONG gave_back;              // 1: the TAP restored everything because the heartbeat stopped
    // Window mode: the cards, written with every layout and every frame while tracked (before
    // frame_sequence moves on).
    IslandRect island[max_islands];
    // The shape. TAP to host, after every walk (need_revision moves on): per panel (frame mode:
    // panel 0, window mode: the cards) the growth, DIP x100, that each candidate radius needs so
    // that the content at the corners stays inside the arc. Host to TAP (shape_revision moves on
    // after the values): per panel the chosen radius (0: the native one) and growth, DIP x100, and
    // in frame mode how far the plane's glass reaches past the plane on each side (physical px; the
    // swap chain holds that margin, the glass is drawn inside it). shape_done: the last revision
    // the TAP has applied (the plane's sprite and clip in frame mode).
    // need: per panel, per corner (top-left, top-right, bottom-right, bottom-left), per candidate
    // radius; growth per side: left, top, right, bottom. need_clearance (host to TAP, DIP x100): how
    // far inside the arc the content has to stay (Quick Settings: 8 DIP, 2026-11-22).
    volatile LONG need_revision; volatile LONG need[max_islands][4][radius_steps]; volatile LONG need_clearance;
    volatile LONG shape_radius[max_islands],shape_grow[max_islands][4],shape_margin_px,shape_revision,shape_done;
    // 1 in the round preset: the TAP rounds the elements inside; 0 in classic: they keep their
    // squarer native corners to match the theme (2026-11-22).
    volatile LONG shape_round;
    // Host to TAP, window mode, DIP x100 (written before need is read): per card and side the growth
    // that side takes whatever the radius, for a target that grows by its own growth as far as the
    // room lets it (Quick Settings); 0 everywhere otherwise. With it the TAP measures each element
    // from where the glass's edges will be, so a radius either fits it (need 0) or cannot (need
    // 99), instead of the growth it would need evenly on both sides of the corner: Quick Settings'
    // music card, its content centred, "needed" 7.1 DIP at the bottom-left corner where only 3 are
    // free below, though the glass grows 23 to the left there (2026-11-22).
    volatile LONG plan_grow[max_islands][4];
    // TAP to host, with need (M4 S5): 1 when the walk that measured need changed nothing (no element
    // taken out, rounded, cleared or put back, nothing waiting for a second look). Right after a
    // Quick Settings page switch the measure is half made, and deciding from it took the glass to
    // the card's own 360 DIP shape for 150 ms and the radius through 56, 40 and 28. The host
    // waits for a settled measure to prevent flashing and keep the width steady.
    volatile LONG need_settled;
    // Host to TAP, DIP x100 (M4 S5): the radius Quick Settings' footer buttons are placed for, the
    // largest candidate within the style's radius in the round preset (0 otherwise). Move the
    // footer buttons toward the center to leave room for a 68 DIP corner, as on the editing page.
    volatile LONG footer_radius;
    // TAP to host, with need (M4 S5, 2026-11-22: opening the WLAN or Bluetooth sub-page caused
    // a flash): the plan_grow the walk measured with (read once at its start), and 1 when
    // the walk was settled and measured what the walk before it did. With the music card shown, the
    // main card grows 3 DIP up (the gap to the music card); a sub-page hides that card, and its first
    // measure, made with the home page's plan, put the header's switch 20 DIP too near the top: the
    // host took radius 16, then 52 a walk later. The host now decides a radius only from a stable
    // measure made with the plan in force.
    volatile LONG need_plan[max_islands][4];
    volatile LONG need_stable;
    // Start's menus. Host to TAP: menu_ready, 1 while Start is shown with its glass and the host has a backdrop;
    // menu_exclude, 1 while that backdrop is live (a menu on the screen would be in it); menu_radius, the style's
    // radius, DIP x100.
    MenuGlass menu[max_menus]; volatile LONG menu_ready,menu_exclude,menu_radius;
};
// The two shell hosts. Start's frame is Border #AcrylicBorder in #RootContent, Search's is
// Border #AppBorder in #BorderGrid (S1). SearchHost is suspended while Search is closed, so it is
// connected only while Search is shown.
// yields_to: Search's window is also uncloaked (and takes the keyboard, for type-to-search) while
// Start is open, with nothing drawn in it (2026-11-21); it counts as shown only while Start is not.
// Window mode (M4 S3), for Notification Center and Quick Settings in ShellExperienceHost: their
// cards are Grids whose own Background is the acrylic (M4 S1), and they slide (#RootContent moves,
// its parent #RootGrid does not; M4 S2). The plane goes into `frame` (#RootGrid, found upwards
// from a card), stretched to the window's edges, so it never moves and its backdrop never needs a
// new cut; the cards are islands of the one glass, sent on every frame, so a card that slides or
// changes size (a new notification, a Quick Settings sub-page) needs no new capture or swap chain.
// The native acrylic is hidden by clearing the cards' Background.
// growth and clearance (round preset; Quick Settings was enlarged with smaller corners on
// 2026-11-22): each side grows by at least `growth` DIP where its free space allows (otherwise only by
// what the corners need), and the content stays `clearance` DIP inside the corner arcs.
// edge_right, edge_bottom (window mode): how far the glass stays from the window's right edge (the
// screen's) and bottom edge (the taskbar's). On 2026-11-22, Quick Settings' right clearance
// was set to match Notification Center (5 DIP) plus 2 DIP, and its bottom was raised by 3 DIP
// (to 4 DIP above the taskbar).
// cards: a card's name, or several separated by '|' (the first shown one is taken). A window-mode
// card is the element whose own fill is the acrylic: a Grid (Notification Center, Quick Settings) or
// a Border (a banner, a jump list: M5b S5).
// cards_change (M5b S5, banners): the window lives on while its cards come and go (one toast view per
// banner), so a card that is gone, collapsed or empty is found again by name under the plane's Grid,
// on every frame and layout pass.
struct Target {
    std::wstring_view name,frame,title,process;
    bool attach_when_shown;
    std::wstring_view yields_to;
    std::array<std::wstring_view,max_islands> cards{};
    float growth{},clearance{},edge_right{5},edge_bottom{4};
    bool cards_change{};
    // clear_cover (M5b S5, banners): fills drawn over the glass by elements that are not the card are
    // set aside with the card's (each element from the plane's Grid down to the card, and the card's
    // later siblings that cover it): a banner's content grid #ToastGrid2 has a fill of its own over
    // its acrylic, and it hid the glass (S5's first check: a flat light card with the native corner).
    bool clear_cover{};
    // plane_in_frame (M5b S5, banners): the plane fills its Grid (the frame spans the window), not
    // stretched by margins to the XAML root's size: the banner window's root (0 px tall between
    // banners) left the plane 95 DIP wide in a 396 DIP window, and the glass, anchored to the plane's
    // right edge, drew 301 DIP right of its card (S5's check).
    bool plane_in_frame{};
    // frame_slides (2026-12-16, Quick Settings on ShellHost): the frame itself slides, by its own RenderTransform (#RootGrid's
    // CompositeTransform; its parent, the ControlCenterPage, stays), where on 23H2 only the content inside it moves. The
    // plane is stretched to the window from the frame's layout place, its slide left out, so the plane rides the slide
    // with the cards and the host follows it by the plane's place per frame, as Start's. Measured with the slide counted in,
    // the plane was put back to the window while the frame was out below it (355 px down, at a close), and the next
    // openings came to rest with the plane 355 px above the window and the cards past its foot: the glass stood above
    // the tiles, cut off straight before the volume row, at every opening but the first after the TAP's insert.
    bool frame_slides{};
    // title_prefix (M5b S5, jump lists): the window's title starts with `title` and goes on with the
    // app's name ("Jump List for Microsoft Store").
    bool title_prefix{};
    // The 24H2 adaptation (2026-12-03): the window's class (Windows.UI.Core.CoreWindow everywhere on 23H2) and the
    // folder the host's image is in. On 24H2 Quick Settings is ShellHost.exe's ControlCenterWindow (System32), not
    // an AppContainer, a XAML island of system XAML; that window is hidden (not cloaked) while closed, and its title
    // is "Quick Settings" while closed and "Quick settings" while open, so it is found by its class (title empty).
    std::wstring_view window_class{L"Windows.UI.Core.CoreWindow"};
    std::wstring_view image_dir{L"\\windows\\systemapps\\"};
    // menus (2026-12-26, Start): the target's menus get glass too, from a capture this much wider on each side (DIP),
    // since a menu can reach past the panel.
    float menus{};
    constexpr bool window_mode() const { return !cards[0].empty(); }
};
// Whether a name is one of a card's names ('|'-separated).
inline bool card_name_matches(std::wstring_view names,std::wstring_view name) {
    while(!names.empty()) { const auto bar=names.find(L'|'); const auto one=names.substr(0,bar); if(one==name) return true; if(bar==std::wstring_view::npos) break; names.remove_prefix(bar+1); }
    return false;
}
inline bool title_matches(Target const& target,std::wstring_view text) { return target.title.empty() || (target.title_prefix ? text.starts_with(target.title) : text==target.title); }
// The target's window (a CoreWindow on 23H2), in process pid (any process with 0). By its exact title: the first
// found (FindWindowW's with no pid); with title_prefix, the first one not cloaked, else the first found; with no
// title, the first of its class. FindWindowEx, not EnumWindows: since Windows 8 EnumWindows lists only desktop
// apps' windows, and from the host it never saw the jump list's CoreWindow (S5's first jump-list check; M5's OSD
// alike).
inline HWND find_window(Target const& target,DWORD pid=0) {
    const std::wstring cls(target.window_class);
    if(!target.title_prefix && !pid) return FindWindowW(cls.c_str(),target.title.empty() ? nullptr : std::wstring(target.title).c_str());
    HWND any{};
    for(HWND window=FindWindowExW(nullptr,nullptr,cls.c_str(),nullptr);window;window=FindWindowExW(nullptr,window,cls.c_str(),nullptr)) {
        if(pid) { DWORD owner{}; GetWindowThreadProcessId(window,&owner); if(owner!=pid) continue; }
        wchar_t text[160]{}; GetWindowTextW(window,text,160); if(!title_matches(target,text)) continue;
        if(!target.title_prefix) return window;
        if(!any) any=window;
        DWORD cloak{}; if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloak,sizeof(cloak))) && !cloak) return window;
    }
    return any;
}
inline constexpr Target start_target{.name=L"start",.frame=L"AcrylicBorder",.title=L"Start",.process=L"startmenuexperiencehost.exe",.attach_when_shown=false,.yields_to=L"",.menus=360.0F};
inline constexpr Target search_target{L"search",L"AppBorder",L"Search",L"searchhost.exe",true,L"Start"};
inline constexpr Target notifications_target{L"notifications",L"RootGrid",L"Notification Center",L"shellexperiencehost.exe",true,L"",
    {L"NotificationCenterGrid",L"CalendarCenterGrid"}};
// Quick Settings' window ends 12 DIP from the screen's right edge and from the taskbar, so there it
// grows by at most 5 and 8 DIP (edge_right, edge_bottom); up and to the left by its growth.
inline constexpr Target quicksettings_target{L"quicksettings",L"RootGrid",L"Quick settings",L"shellexperiencehost.exe",true,L"",
    {L"ControlCenterRegion",L"MediaTransportControlsRegion"},24.0F,8.0F,7.0F,4.0F};
// Notification banners (M5b S5): ShellExperienceHost's "New notification" window, at the screen's
// lower right, cloaked at 0 px tall between banners and as tall as its banner while one shows. Its
// #ToastCenterMainGrid spans the window and does not move; each banner is an
// ActionCenter.FlexibleToastView whose shown layout's acrylic is Border #ToastBackgroundBorder2 (the
// template's other layout, #ToastBackgroundBorder, is collapsed: S5's survey, 2026-11-25).
// Each banner on screen (up to three, stacked) is a card of its own: each card slot takes a shown card
// that no other slot holds (2026-12-04).
inline constexpr std::wstring_view banner_card=L"ToastBackgroundBorder2|ToastBackgroundBorder";
inline constexpr Target banners_target{L"banners",L"ToastCenterMainGrid",L"New notification",L"shellexperiencehost.exe",true,L"",
    {banner_card,banner_card,banner_card},0.0F,0.0F,5.0F,4.0F,true,true,true};
// Jump lists (M5b S5): ShellExperienceHost's "Jump List for <app>" window (JumpViewUI.dll), above the
// taskbar button. #JumpListGrid sits 12 DIP inside the window; its acrylic is the leaf Border
// #JumpListRestyledAcrylic, 0.8 DIP larger than the grid on each side, with the list and the
// system items laid over it by later siblings (S5's survey, 2026-11-25). The plane goes into the
// grid stretched by margins to the window, so the glass has the window's 12 DIP margin to grow
// into, on every side alike (the window floats above the taskbar, away from the screen's edge).
inline constexpr Target jumplists_target{L"jumplists",L"JumpListGrid",L"Jump List for ",L"shellexperiencehost.exe",true,L"",
    {L"JumpListRestyledAcrylic"},0.0F,0.0F,0.0F,0.0F,true,true,false,true};
// Quick Settings on 24H2 (26100, 2026-12-03): ShellHost.exe's ControlCenterWindow (ControlCenter.dll), a XAML
// island of system XAML. Its tree, surveyed in the 24H2 VM (shell_glass_host --survey, with and without media), is
// 23H2's: #RootGrid > #RootContent > the acrylic Grids #ControlCenterRegion and #MediaTransportControlsRegion (in a
// MediaTransportControls), radius 8; the window root is a ScrollViewer as tall as the work area. Growth and edges as
// on 23H2.
inline constexpr Target quicksettings_shellhost_target{.name=L"quicksettings",.frame=L"RootGrid",.title=L"",.process=L"shellhost.exe",
    .attach_when_shown=true,.yields_to=L"",.cards={L"ControlCenterRegion",L"MediaTransportControlsRegion"},.growth=24.0F,.clearance=8.0F,
    .edge_right=7.0F,.edge_bottom=4.0F,.frame_slides=true,.window_class=L"ControlCenterWindow",.image_dir=L"\\windows\\system32\\"};
// The Windows build (RtlGetVersion: the true one, whatever the process's manifest), 0 if it cannot be read.
inline DWORD windows_build() {
    using Get=LONG(WINAPI*)(OSVERSIONINFOW*);
    static const DWORD build=[]{
        const HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
        const auto get=ntdll ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(ntdll,"RtlGetVersion"))) : nullptr;
        OSVERSIONINFOW v{}; v.dwOSVersionInfoSize=sizeof(v);
        return get && get(&v)==0 ? v.dwBuildNumber : DWORD(0); }();
    return build;
}
// A target by name, for this Windows: Quick Settings moved to ShellHost.exe with 24H2.
inline Target const* find_target(std::wstring_view name) {
    if(name==L"quicksettings" && windows_build()>=26100) return &quicksettings_shellhost_target;
    for(auto const* target:{&start_target,&search_target,&notifications_target,&quicksettings_target,&banners_target,&jumplists_target}) if(name==target->name) return target;
    return nullptr;
}
}
