// M5 S5 (docs/m5-s5-rules-rollback-2026-11-24.md): the Explorer surfaces of M5 (the Win+X menu,
// the volume OSD, Snap layouts, Snap Assist, the taskbar's tooltips), each a family of its own:
// - its own switch: `--command S surfaces KEY=on|off` (style.ps1 surfaces), saved for the next
//   session; a family switched off gives everything back as at a session's end (its style hook,
//   its surfaces, the cards it hides) and shows natively;
// - its own pinned modules, checked once per Explorer process: a family with a changed module
//   stays native while the others and the taskbar keep their glass;
// - its own fault count: at its limit the family gives back and stays native for this Explorer
//   (switching it off and on again starts its count anew).
// The gate below runs on the taskbar's thread at every runtime tick, before the families.
#pragma once
#include "surface_families.hpp"
#include "admission.hpp"
#include "flyout_surface.hpp"
#include <atomic>
#include <thread>
#include <string>

namespace lg_surfaces {
// The modules each family's route was built on and checked with (read 2026-11-24 on Windows
// 22631.6060, whose revision the taskbar's admission pins, with Taskbar.dll, Taskbar.View.dll and
// Windows.UI.Xaml.dll). Two packages update apart from Windows' revision: the WinUI 2.8 package
// (Microsoft.UI.Xaml.CBS: the styles of the Win+X menu's presenter and of the tooltips) and
// MicrosoftWindows.Client.Core (SnapLayout.dll: the Snap layouts picker). Each module is hashed at
// the place Explorer loads it from (fixed folders; WinUI 3's Microsoft.UI.Xaml.dll, which File
// Explorer's chrome loads, is another file in another folder), on a thread of its own.
// M5b S3 (read 2026-11-24): the WinUI 3 menus' modules, the Windows App Runtime's Microsoft.UI.Xaml.dll
// and Microsoft.UI.Xaml.Controls.dll (MicrosoftWindowsAppRuntime.CBS) and File Explorer's
// FileExplorerExtensions.dll (MicrosoftWindows.Client.FileExp), which makes the menus. M5b S4: File
// Explorer's tooltips on the same three.
enum class Folder { system32, shell_components, client_core, ui_xaml, app_runtime, file_explorer };
struct Pin { wchar_t const* name; Folder folder; char const* sha256; LONG families; };
inline constexpr Pin pins[]{
    {L"Microsoft.UI.Xaml.dll",Folder::app_runtime,"0089082c252c5c5f577f902a26d8798e156acb203c3c2e8ab5528f2c85ea7482",bit(context_menus)|bit(explorer_tips)|bit(explorer_windows)},
    {L"Microsoft.UI.Xaml.Controls.dll",Folder::app_runtime,"c8996e15a8c91d1c5ea0d8cd91df54befa84ddfd61e74fdcd1685e40ddbf4cc2",bit(context_menus)|bit(explorer_tips)|bit(explorer_windows)},
    {L"FileExplorerExtensions.dll",Folder::file_explorer,"9e874d59ff0788c813bb7e0fc1d27979bff27b68a77a98cd12bfcdf0f23da9c9",bit(context_menus)|bit(explorer_tips)|bit(explorer_windows)},
    {L"twinui.pcshell.dll",Folder::system32,"d4698878a8cc85b418dda95ec0ce22f8ba11be0969b0723783c0b858ab2118d1",bit(winx)|bit(layouts)},
    {L"Microsoft.UI.Xaml.dll",Folder::ui_xaml,"502d99ef581362ee0253e0877650ac661c93c0d08ea5bce62d39ac76fd9e0cd5",bit(winx)|bit(tooltips)},
    {L"Windows.Internal.HardwareConfirmator.dll",Folder::system32,"dc7fa8d980a12265bbcd387f387cf8555268c70068cecee1da80d132f7332098",bit(osd)},
    {L"SnapLayout.dll",Folder::client_core,"07996a400ce247dfdbe85ca05bb8b78ff5e86924133962b7cdfdf2708980f8fa",bit(layouts)},
    {L"WindowsInternal.ComposableShell.Experiences.Switcher.dll",Folder::shell_components,"8343bdfa790f3706ccd341695ddcfd6ffbf57559f11209f1f942d5d3add43b37",bit(snapassist)}};
inline std::wstring pin_path(Pin const& pin) {
    wchar_t folder[MAX_PATH]{};
    const UINT n=pin.folder==Folder::system32 ? GetSystemDirectoryW(folder,MAX_PATH) : GetWindowsDirectoryW(folder,MAX_PATH);
    if(!n || n>=MAX_PATH) return {};
    std::wstring path(folder,n);
    switch(pin.folder) {
    case Folder::system32: break;
    case Folder::shell_components: path+=L"\\ShellComponents"; break;
    case Folder::client_core: path+=L"\\SystemApps\\MicrosoftWindows.Client.Core_cw5n1h2txyewy"; break;
    case Folder::ui_xaml: path+=L"\\SystemApps\\Microsoft.UI.Xaml.CBS_8wekyb3d8bbwe"; break;
    case Folder::app_runtime: path+=L"\\SystemApps\\Microsoft.WindowsAppRuntime.CBS_8wekyb3d8bbwe"; break;
    case Folder::file_explorer: path+=L"\\SystemApps\\MicrosoftWindows.Client.FileExp_cw5n1h2txyewy"; break;
    }
    return path+L"\\"+pin.name;
}
enum Admission : int { unchecked, checking, done };
inline std::atomic<int> admission{unchecked};
inline std::atomic<LONG> refused{0};
// A family is refused when one of its modules is missing. Its hash is compared with the validated one (22631.6060's)
// for the log only (2026-12-03, the 24H2 adaptation): a module Windows updated monthly no longer turns the family
// off; the family checks what it needs (a style key, an element) as it starts, and stays native where that is not there.
inline void admit() noexcept {
    const auto began=lg_flyout::qms(); LONG out=0; std::wstring why[family_count]; std::wstring unvalidated;
    for(auto const& pin:pins) {
        std::wstring reason;
        try {
            const auto path=pin_path(pin);
            if(path.empty()) reason=L"no system folder";
            else if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES) reason=std::wstring(pin.name)+L" not found";
            else if(!lg_runtime::admission_probe && lg_runtime::sha256(path.c_str())!=pin.sha256) unvalidated+=std::wstring(unvalidated.empty() ? L"" : L", ")+pin.name;
        } catch(...) { reason=std::wstring(pin.name)+L" unreadable"; }
        if(!reason.empty()) for(unsigned f=0;f<family_count;++f) if((pin.families&bit(f)) && why[f].empty()) { why[f]=reason; out|=bit(f); }
    }
#ifdef LG_RUNTIME_EXPLORER_ADMISSION_TEST
    // Test build (build.ps1 -ExplorerAdmissionTest FAMILY): that family's first module is treated
    // as changed; the others are checked as they are.
    { constexpr unsigned f=LG_RUNTIME_EXPLORER_ADMISSION_TEST; static_assert(f<family_count);
      if(why[f].empty()) for(auto const& pin:pins) if(pin.families&bit(f)) { why[f]=std::wstring(pin.name)+L" changed since validation (test)"; out|=bit(f); break; } }
#endif
    std::wstring row=L"explorer surfaces' modules checked in "+std::to_wstring(int(lg_flyout::qms()-began))+L" ms:";
    for(unsigned f=0;f<family_count;++f) row+=std::wstring(L" ")+keys[f]+(why[f].empty() ? std::wstring(L" admitted") : L" refused ("+why[f]+L", native)");
    if(!unvalidated.empty()) row+=L"; not the validated image (an update since): "+unvalidated;
    try { lg_flyout::log(row+L"\n"); } catch(...) {}
    refused=out; admission=done;
}
// On the taskbar's thread: the switches as set on the channel, the admission, and whether each
// family may run now.
class Gate final {
    LONG off_{},seen_off_{-1}; bool running_{};
    static void log_switches(LONG off,LONG changed) noexcept {
        try { std::wstring row=L"explorer surfaces switched:";
            for(unsigned f=0;f<family_count;++f) if(changed&bit(f)) row+=std::wstring(L" ")+keys[f]+((off&bit(f)) ? L" off" : L" on");
            lg_flyout::log(row+L"\n"); } catch(...) {}
    }
public:
    // Returns the families switched on again at this tick (their fault counts start anew).
    LONG update(bool running,LONG off) {
        off&=all_bits; running_=running;
        if(running) if(int expected=unchecked;admission.compare_exchange_strong(expected,checking)) {
            try { std::thread([]{ admit(); }).detach(); }
            catch(...) { refused=all_bits; admission=done; lg_flyout::log(L"explorer surfaces' modules not checked: all native\n"); }
        }
        LONG back=0;
        if(seen_off_<0) { if(off) log_switches(off,off); }
        else if(off!=seen_off_) { log_switches(off,off^seen_off_); back=seen_off_&~off; }
        seen_off_=off; off_=off; return back;
    }
    bool on(unsigned family) const { return running_ && admission==done && !(refused&bit(family)) && !(off_&bit(family)); }
    LONG refused_bits() const { return admission==done ? refused.load() : 0; }
};
}
