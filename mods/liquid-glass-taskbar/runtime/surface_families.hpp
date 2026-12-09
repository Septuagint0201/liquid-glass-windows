// M5 S5 (docs/m5-s5-rules-rollback-2026-11-24.md): the Explorer surfaces of M5, as families that
// are switched, admitted and faulted one by one. Names and bits only, shared by the runtime and the
// session host (the switches' command and their saved file).
#pragma once
#include <windows.h>
#include <string_view>

namespace lg_surfaces {
// context_menus (M5b S3): the WinUI 3 menus in Explorer, File Explorer's and the desktop's right-
// click menus and File Explorer's toolbar menus. explorer_tips (M5b S4, key explorer_tooltips): File
// Explorer's WinUI 3 tooltips (tooltips is the taskbar's, M5). explorer_windows (M5b S7): File
// Explorer windows' chrome.
enum Family : unsigned { winx, osd, layouts, snapassist, tooltips, context_menus, explorer_tips, explorer_windows, family_count };
// The keys of `--command S surfaces` and of the saved file, in the families' order.
inline constexpr wchar_t const* keys[family_count]{L"winx",L"osd",L"snap_layouts",L"snap_assist",L"tooltips",L"context_menus",L"explorer_tooltips",L"explorer_windows"};
inline constexpr char const* narrow_keys[family_count]{"winx","osd","snap_layouts","snap_assist","tooltips","context_menus","explorer_tooltips","explorer_windows"};
inline constexpr LONG bit(unsigned family) { return LONG(1U<<family); }
inline constexpr LONG all_bits=(1<<family_count)-1;
// M6 S4b: the families that have a fake mode (KEY=fake): explorer_windows only, whose fake mode gives
// the chrome's fills way and draws no plane of its own, for DWM's fake glass under it.
inline constexpr LONG fake_capable=bit(explorer_windows);
inline bool family_of(std::wstring_view key,unsigned& family) {
    for(unsigned f=0;f<family_count;++f) if(key==keys[f]) { family=f; return true; }
    return false;
}
// Test build (build.ps1 -ExplorerFaultTest FAMILY,...; the define is their bits): every surface
// of those families faults at its first tick, so a family's fault limit, its giving back and the
// others' glass can be checked.
inline constexpr bool fault_test(unsigned family) {
#ifdef LG_RUNTIME_EXPLORER_FAULT_TEST
    return ((LG_RUNTIME_EXPLORER_FAULT_TEST)>>family)&1;
#else
    (void)family; return false;
#endif
}
}
