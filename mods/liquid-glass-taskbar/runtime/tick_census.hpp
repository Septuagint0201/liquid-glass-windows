#pragma once
#include <windows.h>
#include <cstdint>
#include <cwchar>
#include <atomic>
#include <unordered_map>
#include <vector>
#include <algorithm>
// The tick census (2026-12-06, a test build only, -TickCensus): each part of the taskbar thread's tick timed in the
// thread's cycles, with the thread's cycles outside the ticks (XAML's frames, the dispatch), logged every 10 s, to see
// where the taskbar thread's CPU goes when nothing changes (2 % of a core on this PC at 240 Hz, idle).
namespace lg_census {
#ifdef LG_RUNTIME_TICK_CENSUS
inline constexpr bool on=true;
#else
inline constexpr bool on=false;
#endif
enum Part : unsigned { whole,head,reveal,session,switcher,menus,tips,osd,snap,wchrome,wmenu,wtip,input,flyouts,tail,tb_validate,tb_poll,tb_backdrop,tb_shapes,tb_draw,parts };
inline constexpr wchar_t const* names[parts]{L"tick",L"head",L"reveal",L"session",L"switcher",L"menus",L"tips",L"osd",L"snap",L"wchrome",L"wmenu",L"wtip",L"input",L"flyouts",L"tail",L"tb_validate",L"tb_poll",L"tb_backdrop",L"tb_shapes",L"tb_draw"};
inline uint64_t cycles[parts]{},calls[parts]{};
inline uint64_t dispatch_rendering{},dispatch_timer{},dispatch_passed{},tb_granted{},tb_drawn{};
// Quiet drawing and dispatch (2026-12-06): pictures checked, their answers, shape reads, draws by reason, XAML's Rendered
// events while quiet, ticks while quiet.
inline uint64_t q_checks{},q_changed{},q_same{},q_reads{},q_draw_backdrop{},q_draw_shapes{},rendered{},quiet_ticks{};
// The audit (census builds): every 500 ms the backdrop in hand compared with the one drawn; stale: they differed with
// no newer picture and no draw since (a change the quiet drawing missed). Kept over the census windows.
inline uint64_t q_audits{},q_stale{};
// Pictures held back for their answer: answered within the tick's short wait, or read at a later tick.
inline uint64_t q_wait_in_time{},q_wait_late{};
// The backdrop's delay: from a picture's composition (its capture time) to the present that shows it, for every
// backdrop draw, and apart for the first draws after a still spell (drawn on their check's answer), in microseconds.
inline uint64_t q_lat_sum{},q_lat_n{},q_lat_max{},q_wlat_sum{},q_wlat_n{},q_wlat_max{};
// File Explorer windows' threads (wchrome, other threads, so atomic): their host ticks and those ticks' cycles (the
// glass, the buttons, the file area), each thread's cycles from one tick to the next (WinUI 3's own frames too), and the
// glass's pictures: fresh frames, checks and their answers, draws.
inline std::atomic<uint64_t> w_sweeps{},w_sweeps_cleared{};   // the file area's sweeps, and those that cleared pixels
inline std::atomic<uint64_t> w_ticks{},w_tick_cycles{},w_glass_cycles{},w_buttons_cycles{},w_area_cycles{},w_thread_cycles{},w_fresh{},w_checks{},w_changed{},w_same{},w_draws{};
// Rendered events while quiet that came right after the capture kick (its sprite's opacity: an XAML frame of its own).
inline uint64_t rendered_kick{};
inline ULONG64 thread_cycles() noexcept { ULONG64 c{}; QueryThreadCycleTime(GetCurrentThread(),&c); return c; }
// The file area (2026-12-06, the pointer over a File Explorer window): its clears and paints by kind and by the pane's
// class: calls, cycles, and calls that changed pixels. Kinds: 0 the clear after a pointer move or timer, 1 after another
// message, 2 a sweep's, 3 an offscreen WM_PAINT. Classes: 0 DirectUIHWND (the item list and its hosts), 1 the folder
// tree (SysTreeView32), 2 any other. Moves and timers held back by the 16 ms pace: fa_skipped; moves left to the sweep
// on a pane whose moves have found nothing to clear: fa_learned.
inline std::atomic<uint64_t> fa_calls[4][3]{},fa_cycles[4][3]{},fa_changed[4][3]{},fa_skipped{},fa_learned{};
inline unsigned fa_class(HWND h) noexcept { wchar_t c[32]{}; GetClassNameW(h,c,32); return !wcscmp(c,L"DirectUIHWND") ? 0u : !wcscmp(c,L"SysTreeView32") ? 1u : 2u; }
inline void fa_count(unsigned kind,HWND h,ULONG64 from,unsigned changed) noexcept {
    if constexpr(on) { const unsigned c=fa_class(h); ++fa_calls[kind][c]; fa_cycles[kind][c]+=thread_cycles()-from; if(changed) ++fa_changed[kind][c]; }
}
#ifdef LG_RUNTIME_TICK_CENSUS
// The taskbar thread's messages (a WH_GETMESSAGE hook on it): what the thread does outside the ticks. Counted by
// message and window, with a window to name its class; the WinEvent callbacks the thread gets (the switcher's hook).
struct MessageCount { uint64_t count{}; HWND sample{}; };
inline std::unordered_map<uint64_t,MessageCount> messages;
inline uint64_t winevents{},messages_total{};
inline HHOOK message_hook{};
inline LRESULT CALLBACK message_proc(int code,WPARAM w,LPARAM l) {
    if(code>=0 && w==PM_REMOVE) { auto const* m=reinterpret_cast<MSG const*>(l);
        const uint64_t key=(uint64_t(m->message)<<32)|uint64_t(m->hwnd ? GetClassLongPtrW(m->hwnd,GCW_ATOM) : 0);
        auto& c=messages[key]; ++c.count; c.sample=m->hwnd; ++messages_total; }
    return CallNextHookEx(nullptr,code,w,l);
}
inline void message_hook_start() noexcept { if(!message_hook) message_hook=SetWindowsHookExW(WH_GETMESSAGE,message_proc,nullptr,GetCurrentThreadId()); }
inline void message_hook_stop() noexcept { if(message_hook) { UnhookWindowsHookEx(message_hook); message_hook=nullptr; } }
#endif
// -LoopProbe: the taskbar draws nothing while this is set (every other census window).
inline bool hold_draws{};
struct Scope {
    Part part; ULONG64 from{}; bool done{};
    explicit Scope(Part p) noexcept:part(p) { if constexpr(on) QueryThreadCycleTime(GetCurrentThread(),&from); }
    void end() noexcept { if constexpr(on) { if(done) return; done=true; ULONG64 to{}; QueryThreadCycleTime(GetCurrentThread(),&to); cycles[part]+=to-from; ++calls[part]; } }
    ~Scope() { end(); }
};
}
