// M6 S4b: File Explorer's file area as glass, for explorer_windows=fake (winui3_chrome_surface.hpp, Bare). No code
// hooks; the spike is mods/liquid-glass-explorer/spikes/m6-file-area.
// Below the chrome, a File Explorer window is classic windows on the window's own thread: ShellTabWindowClass and
// all below it (the DirectUI host, the navigation tree, the item list, their scroll bars). They paint opaque. Here:
//   - the window's DWM frame is extended over its whole client area (margins -1), so DWM takes the client's alpha
//     and the window's backdrop shows where it is clear (Windows' Acrylic, set by Area; the DWM adapter's fake
//     glass in its place when the adapter runs). File Explorer
//     may set its own margins again, and outside them our pixels would show black: the frame is extended again after
//     the window's size, DPI, theme and composition messages, and at every walk;
//   - each pane is subclassed. Its WM_PAINT is drawn offscreen (WM_PRINTCLIENT into a 32-bit buffer), made clear,
//     and only then put on the window, so DWM never shows File Explorer's own white first. A pane that leaves the
//     buffer unpainted is marked and from then on made clear right after its own WM_PAINT instead;
//   - "clear": premultiplied against the theme's background. Light: alpha = 255 - min(r,g,b), colour c - min, so
//     white goes clear and dark text stays opaque. Dark: alpha = max(r,g,b), colour as it is, so black goes clear and
//     light text stays. A pixel whose alpha is neither 0 (GDI) nor 255 (drawn opaque) is left as it is only when it is
//     a valid premultiplied pixel (no colour above its alpha: ours already, or drawn with alpha over nothing). One
//     whose colour is above its alpha was alpha-blended over GDI's opaque background, which GDI leaves at alpha 0:
//     its colour is the opaque result and its alpha is the blend's own. DWM would add that colour almost whole, so
// it showed white (light mode's selection and hover highlight, drawn by the theme with alpha; observed
// 2026-11-30). It is made clear as an opaque pixel. One that would come out the same is not written, so the work
//     can be done again at any time: after the messages a pane may paint in outside WM_PAINT (its wheel, scroll, keys, mouse and timers),
//     and in a sweep at every tick;
//   - everything is given back at the close: subclasses removed, margins 0 and WM_DWMCOMPOSITIONCHANGED (File
//     Explorer's title rows keep their Mica Alt: checked in the spike), the window repainted.
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <string>
#include <vector>
#include "tick_census.hpp"

namespace lg_farea {
inline constexpr UINT_PTR k_pane_id = 0x4C474641;   // 'LGFA'
inline constexpr UINT_PTR k_top_id = 0x4C474654;    // 'LGFT'
// The window's mark for the DWM adapter's fake glass (adapter.cpp k_chrome_prop): bits 0-15 the title rows' height
// in px from the window's visible top, plus 1; bit 16 dark mode; bit 17 the frosted stair untinted; bit 18 the
// title rows untinted; bit 19 the title rows clear (the glass mode: our glass covers them). Set by
// lg_wchrome::mark, removed here.
inline constexpr wchar_t chrome_prop[] = L"LiquidGlass.FakeChrome";
inline std::atomic<unsigned long long> printed{},print_refused{},cleared_after{},swept_pixels{},reextended{};
inline thread_local bool dark=false;                // this thread's windows' theme, read at each walk
inline thread_local std::vector<HWND> no_print;      // panes that do not paint into WM_PRINTCLIENT's buffer
// The last WM_PAINT or message after which a pane may paint (repaints, but its timers), on this thread: the sweep's pace.
inline thread_local ULONGLONG pane_active_at{};
inline void (*report)(wchar_t const*) noexcept=nullptr;   // the family's log (Bare sets it)
inline std::atomic<unsigned> reports{};
inline void tell(wchar_t const* what,HWND h,unsigned long long n) noexcept {
    if(!report || reports>=24) return; ++reports;
    wchar_t cls[64]{}; GetClassNameW(h,cls,64); RECT r{}; GetWindowRect(h,&r);
    wchar_t row[200]{}; swprintf_s(row,L"file area: %s %s %p (%ldx%ld)%s%llu",what,cls,static_cast<void*>(h),r.right-r.left,r.bottom-r.top,n ? L", px " : L"",n); report(row);
}

inline bool apps_dark() {
    DWORD v=1,n=sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&v,&n)==ERROR_SUCCESS && v==0;
}
// The clear version of 32-bit pixels in place; the number changed.
inline unsigned clear_pixels(unsigned char* p,size_t n,bool on_dark) {
    unsigned changed=0;
    for(size_t i=0;i<n;++i,p+=4) {
        unsigned char b=p[0],g=p[1],r=p[2],a;
        if(p[3]!=0 && p[3]!=255 && b<=p[3] && g<=p[3] && r<=p[3]) continue;
        if(on_dark) { a=std::max(b,std::max(g,r)); }
        else { const unsigned char lo=std::min(b,std::min(g,r)); a=static_cast<unsigned char>(255-lo); b-=lo; g-=lo; r-=lo; }
        if(!a) a=1; // never 0 again
        if(p[0]==b && p[1]==g && p[2]==r && p[3]==a) continue;
        p[0]=b; p[1]=g; p[2]=r; p[3]=a; ++changed;
    }
    return changed;
}
struct Buffer {
    HDC mem{}; HBITMAP dib{}; HGDIOBJ old{}; unsigned char* bits{}; int w{},h{};
    Buffer(HDC like,int width,int height):w(width),h(height) {
        BITMAPINFO bi{}; bi.bmiHeader.biSize=sizeof bi.bmiHeader; bi.bmiHeader.biWidth=w; bi.bmiHeader.biHeight=-h;
        bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32; bi.bmiHeader.biCompression=BI_RGB;
        void* p=nullptr; dib=CreateDIBSection(like,&bi,DIB_RGB_COLORS,&p,nullptr,0); bits=static_cast<unsigned char*>(p);
        if(dib) { mem=CreateCompatibleDC(like); if(mem) old=SelectObject(mem,dib); }
    }
    bool ok() const { return mem && bits; }
    ~Buffer() { if(mem) { SelectObject(mem,old); DeleteDC(mem); } if(dib) DeleteObject(dib); }
    Buffer(Buffer const&)=delete;
};
// Makes the part `r` of `h` clear where it is on the window now: in client coordinates, or with `whole` in window
// coordinates through the window's DC (which also reaches its non-client part: the navigation tree's scroll bar).
inline unsigned clear_on_window(HWND h,RECT r,bool whole) {
    RECT bounds{};
    if(whole) { RECT wr{}; GetWindowRect(h,&wr); bounds={0,0,wr.right-wr.left,wr.bottom-wr.top}; } else GetClientRect(h,&bounds);
    if(!IntersectRect(&r,&r,&bounds)) return 0;
    const int w=r.right-r.left,ht=r.bottom-r.top; if(w<=0 || ht<=0) return 0;
    HDC dc=GetDCEx(h,nullptr,DCX_CACHE|DCX_CLIPSIBLINGS|DCX_CLIPCHILDREN|(whole ? DCX_WINDOW : 0)); if(!dc) return 0;
    unsigned changed=0;
    { Buffer b(dc,w,ht);
      if(b.ok() && BitBlt(b.mem,0,0,w,ht,dc,r.left,r.top,SRCCOPY)) { GdiFlush(); changed=clear_pixels(b.bits,size_t(w)*size_t(ht),dark); if(changed) BitBlt(dc,r.left,r.top,w,ht,b.mem,0,0,SRCCOPY); } }
    ReleaseDC(h,dc); return changed;
}
inline unsigned clear_whole(HWND h) { RECT wr{}; GetWindowRect(h,&wr); return clear_on_window(h,RECT{0,0,wr.right-wr.left,wr.bottom-wr.top},true); }
// Only the part of `h` that is its own: its window less its visible children (2026-12-06). A sweep read every pane
// whole, and most panes are hosts their children cover: ShellTabWindowClass, DUIViewWndClassName, the outer
// DirectUIHWND, the CtrlNotifySinks, NamespaceTreeControl, SHELLDLL_DefView. On the 24H2 VM a sweep read 11 panes, about
// four times the file area, in 5.5 ms; the children's own clears read every pixel the hosts covered (one redirection
// surface: a child's window shows what is there, whoever painted it). A mirrored pane (right to left) is read whole.
inline unsigned clear_own(HWND h) {
    RECT wr{}; if(!GetWindowRect(h,&wr)) return 0;
    if(GetWindowLongW(h,GWL_EXSTYLE)&WS_EX_LAYOUTRTL) return clear_whole(h);
    HRGN own=CreateRectRgn(0,0,wr.right-wr.left,wr.bottom-wr.top); if(!own) return clear_whole(h);
    for(HWND c=GetWindow(h,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)) {
        if(!IsWindowVisible(c)) continue;
        RECT cr{}; if(!GetWindowRect(c,&cr)) continue;
        if(HRGN cut=CreateRectRgn(cr.left-wr.left,cr.top-wr.top,cr.right-wr.left,cr.bottom-wr.top)) { CombineRgn(own,own,cut,RGN_DIFF); DeleteObject(cut); }
    }
    unsigned changed=0;
    if(const DWORD size=GetRegionData(own,0,nullptr)) {
        std::vector<BYTE> data(size); auto* rd=reinterpret_cast<RGNDATA*>(data.data());
        if(GetRegionData(own,size,rd)) {
            // Many pieces (a host with many children): their bounds in one read.
            if(rd->rdh.nCount>8) changed=clear_on_window(h,rd->rdh.rcBound,true);
            else { auto const* r=reinterpret_cast<RECT const*>(rd->Buffer); for(DWORD i=0;i<rd->rdh.nCount;++i) changed+=clear_on_window(h,r[i],true); }
        }
    }
    DeleteObject(own); return changed;
}
// Pointer moves after which a pane's clear found nothing, in a row (2026-12-06). The clear after a move reads the
// whole pane back: the item list 0.7 ms, 30 a second with the pointer moving over it (2.2 % of a core on the 24H2 VM),
// and a census found nothing to clear after any move, on the list or the folder tree: their hover is painted in WM_PAINT
// (offscreen, made clear there). After 64 such moves in a row a pane's moves are left to the sweep (every 100 ms while a
// pane had a message in the last second); any clear on the pane that finds pixels again brings its moves back.
struct MoveRecord { HWND h; unsigned empty; };
inline thread_local std::vector<MoveRecord> move_records;
inline constexpr unsigned k_moves_learned=64;
inline unsigned& empty_moves(HWND h) {
    for(auto& r:move_records) if(r.h==h) return r.empty;
    move_records.push_back({h,0}); return move_records.back().empty;
}
inline void forget_moves(HWND h) { move_records.erase(std::remove_if(move_records.begin(),move_records.end(),[h](MoveRecord const& r){ return r.h==h; }),move_records.end()); }
// Panes whose clear after a move or timer was held back by the 16 ms pace (2026-12-06): cleared at the window's next
// tick, so a paint after the last of a burst is not left to the sweep.
inline thread_local std::vector<HWND> held;
inline bool marked_no_print(HWND h) { for(HWND n:no_print) if(n==h) return true; return false; }
// WM_PAINT drawn offscreen; false when the pane did not paint into the buffer (it is marked, and painted again).
inline bool paint_offscreen(HWND h) {
    PAINTSTRUCT ps{}; HDC dc=BeginPaint(h,&ps); if(!dc) return false;
    const RECT r=ps.rcPaint; const int w=r.right-r.left,ht=r.bottom-r.top; bool ok=true;
    if(w>0 && ht>0) {
        Buffer b(dc,w,ht);
        if(!b.ok()) ok=false;
        else {
            // A sentinel the pane's paint has to cover; any left means the pane does not print into the buffer.
            const size_t n=size_t(w)*size_t(ht); auto* px=reinterpret_cast<DWORD*>(b.bits); for(size_t i=0;i<n;++i) px[i]=0x7FFF00FFu;
            SetViewportOrgEx(b.mem,-r.left,-r.top,nullptr);
            DefSubclassProc(h,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(b.mem),PRF_CLIENT|PRF_ERASEBKGND);
            SetViewportOrgEx(b.mem,0,0,nullptr); GdiFlush();
            for(size_t i=0;i<n && ok;++i) if(px[i]==0x7FFF00FFu) ok=false;
            if(ok) { (void)clear_pixels(b.bits,n,dark); ok=BitBlt(dc,r.left,r.top,w,ht,b.mem,0,0,SRCCOPY)!=FALSE; }
        }
    }
    EndPaint(h,&ps);
    if(ok) ++printed;
    else { ++print_refused; no_print.push_back(h); InvalidateRect(h,&r,TRUE); tell(L"would not paint offscreen:",h,0); }
    return ok;
}
// Messages after which a pane may have painted outside WM_PAINT (the item list repaints itself in its wheel message).
inline bool repaints(UINT m) {
    switch(m) {
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: case WM_VSCROLL: case WM_HSCROLL: case WM_KEYDOWN: case WM_KEYUP:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MOUSEMOVE: case WM_MOUSELEAVE:
    case WM_TIMER: case WM_SETFOCUS: case WM_KILLFOCUS: case WM_NCPAINT: return true;
    default: return false;
    }
}
inline LRESULT CALLBACK pane_proc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(m==WM_NCDESTROY) { forget_moves(h); held.erase(std::remove(held.begin(),held.end(),h),held.end()); RemoveWindowSubclass(h,pane_proc,k_pane_id); return DefSubclassProc(h,m,w,l); }
    if(m==WM_PAINT) {
        pane_active_at=GetTickCount64();
        const ULONG64 c0=lg_census::on ? lg_census::thread_cycles() : 0;
        if(!marked_no_print(h) && paint_offscreen(h)) { lg_census::fa_count(3,h,c0,1); return 0; }
        RECT dirty{}; const BOOL has=GetUpdateRect(h,&dirty,FALSE);
        const LRESULT r=DefSubclassProc(h,m,w,l);
        if(has) cleared_after+=clear_on_window(h,dirty,false);
        lg_census::fa_count(3,h,c0,0);
        return r;
    }
    const LRESULT r=DefSubclassProc(h,m,w,l);
    if(repaints(m)) {
        static thread_local ULONGLONG last_move=0; const ULONGLONG now=GetTickCount64();
        if(m!=WM_TIMER) pane_active_at=now;
        const bool often=m==WM_MOUSEMOVE || m==WM_TIMER;
        if(m==WM_MOUSEMOVE && empty_moves(h)>=k_moves_learned) { if constexpr(lg_census::on) ++lg_census::fa_learned; }
        else if(!often || now-last_move>=16) {
            if(often) last_move=now;
            const ULONG64 c0=lg_census::on ? lg_census::thread_cycles() : 0;
            const unsigned n=clear_whole(h); cleared_after+=n; lg_census::fa_count(often ? 0 : 1,h,c0,n);
            if(m==WM_MOUSEMOVE) { auto& e=empty_moves(h); e=n ? 0 : e+1; } else if(n) { empty_moves(h)=0; pane_active_at=now; }
        } else {
            if(std::find(held.begin(),held.end(),h)==held.end()) held.push_back(h);
            if constexpr(lg_census::on) ++lg_census::fa_skipped;
        }
    }
    return r;
}
inline void extend(HWND top) { const MARGINS all{-1,-1,-1,-1}; (void)DwmExtendFrameIntoClientArea(top,&all); }
// The window itself: after the messages File Explorer may set its margins again on, ours again.
inline LRESULT CALLBACK top_proc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(m==WM_NCDESTROY) { RemovePropW(h,chrome_prop); RemoveWindowSubclass(h,top_proc,k_top_id); return DefSubclassProc(h,m,w,l); }
    const LRESULT r=DefSubclassProc(h,m,w,l);
    switch(m) {
    case WM_SIZE: case WM_DPICHANGED: case WM_THEMECHANGED: case WM_SETTINGCHANGE: case WM_DWMCOMPOSITIONCHANGED: case WM_ACTIVATE: case WM_NCACTIVATE:
        extend(h); ++reextended; break;
    default: break;
    }
    return r;
}

// One window's file area, on its thread.
// The window's backdrop uses Windows Acrylic (2026-11-30), so the clear file area shows the blurred windows
// behind it in place of Mica Alt's wallpaper. Set
// from here, in the window's own process, and again at every walk if File Explorer sets its own back; its own
// type (Mica Alt, 4) is put back at the close. Acrylic goes solid while the window is inactive (Windows'
// own fallback; the DWM adapter's inactive=keep keeps it).
inline constexpr DWORD k_backdrop_type=38;   // DWMWA_SYSTEMBACKDROP_TYPE
inline constexpr int k_acrylic=3;            // DWMSBT_TRANSIENTWINDOW
inline std::atomic<unsigned long long> backdrop_set{};
inline std::atomic<unsigned long long> adopted{};   // panes taken at their creation (below), not at a walk
class Area;
inline thread_local std::vector<Area*> live;         // this thread's areas, for the creation hook
inline thread_local HWINEVENTHOOK created_hook{};
class Area final {
    HWND top_{}; std::vector<HWND> panes_; bool closed_{}; int own_backdrop_{-1}; ULONGLONG sweep_every_{100};
    // A folder opened in a window gets a new view (SHELLDLL_DefView, DirectUIHWND and below). Found only at the next
    // walk (500 ms), it painted File Explorer's white over the whole file area while the folder loaded (observed
    // 2026-11-30; in dark mode its dark fill was close to the glass and did not show). A WinEvent hook on this
    // thread, out of context, takes a new window of this process as it is made or shown: delivered on this
    // thread's next message, before the new pane's first WM_PAINT, which is the last message a thread gets.
    static void CALLBACK on_created(HWINEVENTHOOK,DWORD event,HWND h,LONG object,LONG child,DWORD,DWORD) {
        if((event!=EVENT_OBJECT_CREATE && event!=EVENT_OBJECT_SHOW) || object!=OBJID_WINDOW || child!=CHILDID_SELF || !h) return;
        try { for(Area* a:live) if(!a->closed_ && IsChild(a->top_,h)) { const auto n=a->panes_.size(); a->adopt(); adopted+=a->panes_.size()-n; } }
        catch(...) {}   // the next walk takes it
    }
    void join_hook() {
        live.push_back(this);
        if(!created_hook) created_hook=SetWinEventHook(EVENT_OBJECT_CREATE,EVENT_OBJECT_SHOW,nullptr,on_created,GetCurrentProcessId(),GetCurrentThreadId(),WINEVENT_OUTOFCONTEXT);
    }
    void leave_hook() noexcept {
        live.erase(std::remove(live.begin(),live.end(),this),live.end());
        if(live.empty() && created_hook) { UnhookWinEvent(created_hook); created_hook=nullptr; }
    }
    // New panes subclassed and painted again (clear).
    void adopt() {
        std::vector<HWND> now; EnumChildWindows(top_,collect,reinterpret_cast<LPARAM>(&now));
        for(HWND p:now) if(!known(p) && GetWindowThreadProcessId(p,nullptr)==GetCurrentThreadId() && SetWindowSubclass(p,pane_proc,k_pane_id,0)) { panes_.push_back(p); InvalidateRect(p,nullptr,TRUE); }
    }
    // After each switch the DWM adapter's refresh event (Local\LiquidGlassDwm.Refresh, as the backdrop helper
    // does): the adapter then lists the window at once, before DWM makes its Acrylic. Without it a window
    // opened and left alone kept Windows' own Acrylic: the switch came about 0.1 s after the window showed,
    // and the adapter lists windows every 500 ms (observed 2026-11-30); a resize, which makes the Acrylic again,
    // brought the fake glass. No adapter in: no such event, nothing to do.
    static void signal_adapter() noexcept {
        if(HANDLE e=OpenEventW(EVENT_MODIFY_STATE,FALSE,L"Local\\LiquidGlassDwm.Refresh")) { SetEvent(e); CloseHandle(e); }
    }
    void acrylic() {
        int now=0;
        if(FAILED(DwmGetWindowAttribute(top_,k_backdrop_type,&now,sizeof now)) || now==k_acrylic) return;
        // Before (the window listed as a target before DWM makes its Acrylic) and after (listed as Acrylic,
        // for the adapter's lighter blur).
        signal_adapter(); Sleep(30);
        int v=k_acrylic; if(SUCCEEDED(DwmSetWindowAttribute(top_,k_backdrop_type,&v,sizeof v))) { ++backdrop_set; signal_adapter(); }
    }
    static BOOL CALLBACK collect(HWND c,LPARAM p) {
        auto& v=*reinterpret_cast<std::vector<HWND>*>(p); wchar_t cls[64]{};
        if(GetClassNameW(c,cls,64) && !wcscmp(cls,L"ShellTabWindowClass")) {
            v.push_back(c);
            EnumChildWindows(c,[](HWND d,LPARAM q)->BOOL { reinterpret_cast<std::vector<HWND>*>(q)->push_back(d); return TRUE; },p);
        }
        return TRUE;
    }
    bool known(HWND h) const { for(HWND k:panes_) if(k==h) return true; return false; }
public:
    unsigned sweeps{};
    explicit Area(HWND top):top_(top) {
        dark=apps_dark();
        if(GetWindowThreadProcessId(top_,nullptr)!=GetCurrentThreadId()) throw std::runtime_error("file area: the window is on another thread");
        if(!SetWindowSubclass(top_,top_proc,k_top_id,0)) throw std::runtime_error("file area: the window not subclassed");
        { int own=0; if(SUCCEEDED(DwmGetWindowAttribute(top_,k_backdrop_type,&own,sizeof own))) own_backdrop_=own; }
        extend(top_); walk(); join_hook();
        RedrawWindow(top_,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME);
    }
    Area(Area const&)=delete;
    unsigned pane_count() const { return unsigned(panes_.size()); }
    // New panes (another tab's view) join; gone ones leave; the frame extended again; the theme read again.
    void walk() {
        panes_.erase(std::remove_if(panes_.begin(),panes_.end(),[](HWND h){ return !IsWindow(h); }),panes_.end());
        adopt();
        extend(top_); acrylic();
        const bool d=apps_dark(); if(d!=dark) { dark=d; RedrawWindow(top_,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME); }
    }
    // What was painted outside the paths above; the pixels made clear.
    unsigned sweep() {
        ++sweeps; unsigned total=0;
        // Deepest first (panes_ holds parents before children): a parent then reads its children's part already done,
        // instead of clearing pixels it cannot write (its DC leaves its children out).
        for(auto it=panes_.rbegin();it!=panes_.rend();++it) { HWND p=*it; if(!IsWindow(p) || !IsWindowVisible(p)) continue;
            const ULONG64 c0=lg_census::on ? lg_census::thread_cycles() : 0;
            const unsigned n=clear_own(p); total+=n; swept_pixels+=n; if(n>1000 && sweeps>20) tell(L"a sweep still clears",p,n);
            if(n) empty_moves(p)=0;
            lg_census::fa_count(2,p,c0,n); }
        if constexpr(lg_census::on) if(sweeps==30 && report) {   // the panes once, by class and size
            std::wstring row=L"file area: census panes (deepest last):";
            for(HWND p:panes_) if(IsWindow(p) && IsWindowVisible(p)) { wchar_t cls[48]{},one[100]{}; GetClassNameW(p,cls,48); RECT pr{}; GetWindowRect(p,&pr); swprintf_s(one,L" %s %ldx%ld,",cls,pr.right-pr.left,pr.bottom-pr.top); row+=one; }
            report(row.c_str());
        }
        // The pace (2026-12-06). A sweep read every pane back through GDI: about 5 ms a window on the 24H2 VM, 6 % of a
        // core at one every 100 ms with nothing on the window changing. Every 100 ms while the window's panes are busy
        // (a paint, a message that may paint, a clear that found pixels, under a second ago) or the last sweep cleared
        // something; otherwise each quiet sweep doubles the wait, to 1 s. The pointer resting on the window no longer
        // holds it at 100 ms (its moves make the panes busy): 6.5 % of a core on the VM with the pointer still on the list.
        if(total || GetTickCount64()-pane_active_at<1000) sweep_every_=100; else sweep_every_=std::min<ULONGLONG>(sweep_every_*2,1000);
        return total;
    }
    ULONGLONG sweep_every() const { return sweep_every_; }
    // The panes of this window whose clear the 16 ms pace held back, cleared now (each tick).
    void clear_held() {
        if(held.empty()) return;
        const ULONGLONG now=GetTickCount64();
        for(size_t i=0;i<held.size();) {
            HWND p=held[i];
            if(!known(p)) { ++i; continue; }   // another window's
            held.erase(held.begin()+ptrdiff_t(i));
            if(!IsWindow(p) || !IsWindowVisible(p)) continue;
            const ULONG64 c0=lg_census::on ? lg_census::thread_cycles() : 0;
            const unsigned n=clear_whole(p); cleared_after+=n; lg_census::fa_count(0,p,c0,n);
            if(n) { empty_moves(p)=0; pane_active_at=now; }
        }
    }
    void close() noexcept {
        if(closed_) return; closed_=true;
        leave_hook();
        for(HWND p:panes_) { forget_moves(p); held.erase(std::remove(held.begin(),held.end(),p),held.end()); if(IsWindow(p)) RemoveWindowSubclass(p,pane_proc,k_pane_id); }
        panes_.clear();
        if(IsWindow(top_)) {
            RemovePropW(top_,chrome_prop);
            RemoveWindowSubclass(top_,top_proc,k_top_id);
            const MARGINS none{0,0,0,0}; (void)DwmExtendFrameIntoClientArea(top_,&none);
            if(own_backdrop_>=0 && own_backdrop_!=k_acrylic) { int v=own_backdrop_; (void)DwmSetWindowAttribute(top_,k_backdrop_type,&v,sizeof v); }
            SendMessageW(top_,WM_DWMCOMPOSITIONCHANGED,0,0);
            RedrawWindow(top_,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME);
        }
    }
    ~Area() { close(); }
};
}
