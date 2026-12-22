// Exact current-host admission, before Initialize. No symbol/offset fallback.
#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <filesystem>
#include <shellapi.h>
#include "taskbar_environment.hpp"
#include "inventory_watch.hpp"
namespace lg_runtime {
// The admission probe (2026-12-03): a test build for a VM (build.ps1 -AdmissionProbe) that skips the Windows build
// and module-hash pins, to see what works on another Windows (24H2). Every other check stays. Never installed:
// startup.ps1 refuses a build marked admission-probe.txt.
#ifdef LG_ADMISSION_PROBE
inline constexpr bool admission_probe=true;
#else
inline constexpr bool admission_probe=false;
#endif
// The Windows builds the glass is adapted to (2026-12-03): 22631 (23H2) and 26100 (24H2); since 2026-12-04 also 26200
// (25H2) and 26300 (26H2), which run 24H2's code (the build number is all an enablement package changes; checked on
// 26200.10075). Within a build, Windows updates its modules every month; their hashes are recorded by preflight.ps1, not required here (a monthly update
// would otherwise turn the glass off). Each surface family checks the structure it needs as it starts and keeps the
// native look where that is not there.
inline bool adapted_build(std::wstring_view build) noexcept { return build==L"22631" || build==L"26100" || build==L"26200" || build==L"26300"; }
inline std::wstring lower(std::wstring value) { std::transform(value.begin(),value.end(),value.begin(),[](wchar_t c){return std::towlower(c);}); return value; }
// A module snapshot fails with ERROR_BAD_LENGTH while the target is loading or
// unloading modules (a freshly started Explorer); retry briefly, as documented.
inline HANDLE module_snapshot(DWORD target) {
    for(int attempt=0;;++attempt) {
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,target);
        if(snapshot!=INVALID_HANDLE_VALUE || GetLastError()!=ERROR_BAD_LENGTH || attempt>=20) return snapshot;
        Sleep(50);
    }
}
// The known diagnostics consumers in a process's modules (inventory_watch.hpp): foreign when one is found, clear when the
// whole list was read without one, unknown when the list could not be read (a snapshot refused, a walk cut short).
// The test build (build.ps1 -InventoryFaultTest, never installed) answers unknown while the manual-reset event
// Local\LiquidGlass.InventoryFault is set, to exercise the watch on a VM.
inline Inventory consumer_inventory(DWORD target) {
#ifdef LG_RUNTIME_INVENTORY_FAULT
    if(HANDLE fault=OpenEventW(SYNCHRONIZE,FALSE,L"Local\\LiquidGlass.InventoryFault")) {
        const bool set=WaitForSingleObject(fault,0)==WAIT_OBJECT_0; CloseHandle(fault); if(set) return Inventory::unknown; }
#endif
    HANDLE snapshot=module_snapshot(target);
    if(snapshot==INVALID_HANDLE_VALUE) return Inventory::unknown;
    MODULEENTRY32W entry{}; entry.dwSize=sizeof(entry);
    if(!Module32FirstW(snapshot,&entry)) { CloseHandle(snapshot); return Inventory::unknown; }
    Inventory result=Inventory::clear;
    do {
        const auto name=lower(entry.szModule),path=lower(entry.szExePath);
        if(name==L"explorertap.dll" || (path.find(L"windhawk")!=std::wstring::npos && path.find(L"mods")!=std::wstring::npos)) {result=Inventory::foreign;break;}
    } while(Module32NextW(snapshot,&entry));
    if(result==Inventory::clear && GetLastError()!=ERROR_NO_MORE_FILES) result=Inventory::unknown;
    CloseHandle(snapshot); return result;
}
// Admission, before any connection: unknown ownership is unsafe, so only a clear list admits.
inline bool foreign_consumer_present(DWORD target) { return consumer_inventory(target)!=Inventory::clear; }
inline void admit_runtime_image(DWORD target,std::filesystem::path const& candidate,
    std::wstring_view module_name=L"taskbar_runtime.dll") {
    if(!candidate.is_absolute() || lower(candidate.filename().wstring())!=module_name)
        throw std::runtime_error("unexpected runtime image name/path");
    const auto selected=lower(std::filesystem::canonical(candidate).wstring());
    HANDLE snapshot=module_snapshot(target);
    if(snapshot==INVALID_HANDLE_VALUE) throw std::runtime_error("runtime image inventory unavailable");
    try {
        MODULEENTRY32W entry{}; entry.dwSize=sizeof(entry);
        if(!Module32FirstW(snapshot,&entry)) throw std::runtime_error("empty runtime image inventory");
        do {
            if(lower(entry.szModule)==module_name && lower(std::filesystem::canonical(entry.szExePath).wstring())!=selected)
                throw std::runtime_error("another runtime build is resident; restart the host before upgrading");
        } while(Module32NextW(snapshot,&entry));
        if(GetLastError()!=ERROR_NO_MORE_FILES) throw std::runtime_error("incomplete runtime image inventory");
    } catch(...) { CloseHandle(snapshot); throw; }
    CloseHandle(snapshot);
}
inline std::string sha256(wchar_t const* path) {
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    BCRYPT_ALG_HANDLE algorithm{}; BCRYPT_HASH_HANDLE hash{}; std::string result;
    try {
        if(file==INVALID_HANDLE_VALUE || BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0
            || BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)<0) throw std::runtime_error("module hash initialization failed");
        unsigned char bytes[65536],digest[32]; DWORD count{};
        for(;;) { if(!ReadFile(file,bytes,sizeof(bytes),&count,nullptr)) throw std::runtime_error("module read failed"); if(!count) break;
            if(BCryptHashData(hash,bytes,count,0)<0) throw std::runtime_error("module hash failed"); }
        if(BCryptFinishHash(hash,digest,sizeof(digest),0)<0) throw std::runtime_error("module hash completion failed");
        constexpr char hex[]="0123456789abcdef"; for(auto byte:digest) { result+=hex[byte>>4]; result+=hex[byte&15]; }
    } catch(...) { if(hash) BCryptDestroyHash(hash); if(algorithm) BCryptCloseAlgorithmProvider(algorithm,0); if(file!=INVALID_HANDLE_VALUE) CloseHandle(file); throw; }
    BCryptDestroyHash(hash); BCryptCloseAlgorithmProvider(algorithm,0); CloseHandle(file); return result;
}
inline void admit_native(DWORD target) {
    DWORD shell{},own_session{},target_session{}; GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd",nullptr),&shell);
    if(!target || shell!=target || !ProcessIdToSessionId(target,&target_session) || !ProcessIdToSessionId(GetCurrentProcessId(),&own_session)
        || own_session!=target_session) throw std::runtime_error("native host/session identity mismatch");
    wchar_t build[32]{}; DWORD size=sizeof(build),revision{};
    constexpr wchar_t key[]=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    if(RegGetValueW(HKEY_LOCAL_MACHINE,key,L"CurrentBuildNumber",RRF_RT_REG_SZ,nullptr,build,&size)!=ERROR_SUCCESS
        || (!admission_probe && !adapted_build(build))) throw std::runtime_error("Windows build not adapted (22631, 26100, 26200, 26300)");
    (void)revision; // the revision (monthly update) is not pinned (adapted_build)
    unsigned monitors{};
    if(!EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR,HDC,LPRECT,LPARAM value)->BOOL {++*reinterpret_cast<unsigned*>(value); return TRUE;},reinterpret_cast<LPARAM>(&monitors)))
        throw std::runtime_error("display inventory unavailable");
#ifndef LG_RUNTIME_AUTO_HIDE
    if(!fixed_taskbar_mode()) throw std::runtime_error("auto-hide is not validated");
#endif
#ifdef LG_RUNTIME_DUAL_DISPLAY
    if(monitors!=2) throw std::runtime_error("dual-display experiment requires exactly two monitors");
    struct Taskbars { DWORD pid; std::vector<HWND> primary,secondary; } bars{target,{},{}};
    if(!EnumWindows([](HWND window,LPARAM context)->BOOL {
        auto& result=*reinterpret_cast<Taskbars*>(context); DWORD pid{}; GetWindowThreadProcessId(window,&pid);
        if(pid!=result.pid) return TRUE;
        wchar_t cls[64]{}; GetClassNameW(window,cls,64);
        if(std::wstring_view(cls)==L"Shell_TrayWnd") result.primary.push_back(window);
        if(std::wstring_view(cls)==L"Shell_SecondaryTrayWnd") result.secondary.push_back(window);
        return TRUE;
    },reinterpret_cast<LPARAM>(&bars)) || bars.primary.size()!=1 || bars.secondary.size()!=1)
        throw std::runtime_error("expected one primary and one secondary taskbar");
    DWORD thread{}; HMONITOR previous{};
    for(auto window:{bars.primary[0],bars.secondary[0]}) {
        RECT rect{}; MONITORINFO info{}; info.cbSize=sizeof(info);
        const auto monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONULL);
        const auto current_thread=GetWindowThreadProcessId(window,nullptr);
        if(!IsWindowVisible(window) || !GetWindowRect(window,&rect) || !monitor || monitor==previous
            || !GetMonitorInfoW(monitor,&info) || rect.bottom!=info.rcMonitor.bottom
            || rect.left!=info.rcMonitor.left || rect.right!=info.rcMonitor.right
            || rect.bottom<=rect.top || rect.bottom-rect.top>128 || (thread && thread!=current_thread))
            throw std::runtime_error("dual taskbar topology is not validated");
        thread=current_thread; previous=monitor;
    }
#else
    if(monitors!=1) throw std::runtime_error("multi-display runtime admission is not yet validated");
#endif
    // The taskbar's modules, which must be loaded (their hashes: preflight.ps1's record; 22631.6060's were
    // 7ca03793..., 92669a3d... and f36f2782...).
    std::map<std::wstring,std::string> expected{{L"taskbar.dll",{}},{L"taskbar.view.dll",{}},{L"windows.ui.xaml.dll",{}}};
    HANDLE snapshot=module_snapshot(target);
    if(snapshot==INVALID_HANDLE_VALUE) throw std::runtime_error("module inventory unavailable");
    try {
        MODULEENTRY32W entry{}; entry.dwSize=sizeof(entry);
        if(!Module32FirstW(snapshot,&entry)) throw std::runtime_error("empty module inventory");
        do {
            const auto name=lower(entry.szModule),path=lower(entry.szExePath);
            if(name==L"explorertap.dll" || (path.find(L"windhawk")!=std::wstring::npos && path.find(L"mods")!=std::wstring::npos))
                throw std::runtime_error("known diagnostics consumer blocks runtime; no override");
            const auto found=expected.find(name);
            if(found!=expected.end()) expected.erase(found);
        } while(Module32NextW(snapshot,&entry));
        if(GetLastError()!=ERROR_NO_MORE_FILES || (!admission_probe && !expected.empty())) throw std::runtime_error("native module inventory incomplete");
    } catch(...) { CloseHandle(snapshot); throw; }
    CloseHandle(snapshot);
}
}
