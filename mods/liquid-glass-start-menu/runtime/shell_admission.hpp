// Admission for the shell glass (M3 S0/S6): before any connection, the target must be a shell host of a Windows build
// the glass is adapted to (lg_runtime::adapted_build: 22631, 26100, 26200, 26300), with its UI modules loaded (until then: not yet,
// try again). Until 2026-12-03 the modules were pinned by SHA-256 on 22631.6060; since the 24H2 adaptation their
// hashes are compared with the validated ones for the log only, as a monthly update would otherwise turn the glass off.
// The TAP checks the tree it needs (the frame, the cards) and the host keeps the native look where that is not there.
#pragma once
#include <windows.h>
#include <sddl.h>
#include <xamlom.h>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <stdexcept>
#include "../../liquid-glass-taskbar/runtime/admission.hpp"
#include "shell_glass_shared.hpp"

namespace lg_shell {
struct Handle { HANDLE value{}; Handle()=default; explicit Handle(HANDLE h):value(h){} Handle(Handle const&)=delete; ~Handle(){ if(value) CloseHandle(value); } };
// Read 2026-11-21 from the running hosts on 22631.6060 (StartMenuExperienceHost 10.0.22621.4249,
// MicrosoftWindows.Client.Core 1000.22700.1021.0, MicrosoftWindows.Client.CBS 1000.22700.1106.0).
// Windows.UI.Xaml.dll is the file the taskbar runtime admits too.
inline std::map<std::wstring,std::string> expected_modules(Target const& target) {
    if(&target==&start_target) return {
        {L"startmenuexperiencehost.exe","68e2255ececae067300be751839d84cbbf888872a372c40903b49394870a118d"},
        {L"startdocked.dll","92bd1d09b4f76604aa6dea40d747f291bb1fa94dd57c484ba54934fc4b23d607"},
        {L"startmenu.dll","ea15d7d2714dd2655ef6bee9fb0e65b06f909edec094fb11e23297e8af33f4b2"},
        {L"windows.ui.xaml.dll","f36f27826886d3e1ef66792a28825db88b438494f2689e682eafc8311476f978"}};
    // ShellExperienceHost 10.0.22621.5840 (package Microsoft.Windows.ShellExperienceHost
    // 10.0.22621.4974, serviced by the cumulative update), read 2026-11-21 (M4 S3).
    // Banners (M5b S5) are Notification Center's ActionCenter views: the same three modules.
    if(&target==&notifications_target || &target==&banners_target) return {
        {L"shellexperiencehost.exe","9f8f17bbf934619ca6f087b9ce1a3b7da4eafe5eb97687898d6ac93f8958ab07"},
        {L"windows.ui.actioncenter.dll","0d89ed626b84bec6b3c461d4e565da17a5be6a4d60f57510025f737c23429727"},
        {L"windows.ui.xaml.dll","f36f27826886d3e1ef66792a28825db88b438494f2689e682eafc8311476f978"}};
    // Jump lists (M5b S5): JumpViewUI.dll from C:\Windows\ShellExperiences, 10.0.22621.5983, read
    // 2026-11-25 (loaded once the first jump list shows: refused as not loaded until then).
    if(&target==&jumplists_target) return {
        {L"shellexperiencehost.exe","9f8f17bbf934619ca6f087b9ce1a3b7da4eafe5eb97687898d6ac93f8958ab07"},
        {L"jumpviewui.dll","82bd4eb57ddd8d7668311b134c115a4d78b85debec0db2585f555495e09bed42"},
        {L"windows.ui.xaml.dll","f36f27826886d3e1ef66792a28825db88b438494f2689e682eafc8311476f978"}};
    // Quick Settings on 24H2 (2026-12-03): ShellHost.exe and ControlCenter.dll in System32 (26100.4202 in the 24H2 VM);
    // hashes not taken (the presence of the modules is what is checked).
    if(&target==&quicksettings_shellhost_target) return {
        {L"shellhost.exe",""},{L"controlcenter.dll",""},{L"windows.ui.xaml.dll",""}};
    if(&target==&quicksettings_target) return {
        {L"shellexperiencehost.exe","9f8f17bbf934619ca6f087b9ce1a3b7da4eafe5eb97687898d6ac93f8958ab07"},
        {L"windows.ui.quickactions.dll","03756ca2579b4f13fdb5ac9488d2ceb1bd45b322cc1c5a6fa9dc7ce8cccb24f4"},
        {L"windows.ui.xaml.dll","f36f27826886d3e1ef66792a28825db88b438494f2689e682eafc8311476f978"}};
    return {
        {L"searchhost.exe","2648bad0a14c4ddb29234a8dbbc6da06f063b8dea2a53e0d25d72781304c8034"},
        {L"searchux.ui.dll","39f4aef8fdc082dfb0093fc4b095d402d28dea9b1470bfd3292793d05c104d0a"},
        {L"windows.ui.xaml.dll","f36f27826886d3e1ef66792a28825db88b438494f2689e682eafc8311476f978"}};
}
// Why a target was refused. changed: a pinned module differs (stay out of this process);
// incomplete: a pinned module is not loaded yet (try again later).
struct Refusal : std::runtime_error { bool changed; Refusal(std::string const& what,bool c):std::runtime_error(what),changed(c) {} };
// A module file's SHA-256, kept per path, size and last write time for the host's life (2026-11-30:
// the first Quick Settings and Notification Center opening was slow; every connect hashed each pinned
// module of ShellExperienceHost again, large system DLLs, while the flyout showed its native acrylic).
// A file that changes (a Windows update) is hashed again.
inline std::string module_hash(wchar_t const* path) {
    struct Seen { std::uint64_t size; std::uint64_t written; std::string hash; };
    static std::mutex lock; static std::map<std::wstring,Seen> seen;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if(!GetFileAttributesExW(path,GetFileExInfoStandard,&a)) return lg_runtime::sha256(path);
    const std::uint64_t size=(std::uint64_t(a.nFileSizeHigh)<<32)|a.nFileSizeLow,written=(std::uint64_t(a.ftLastWriteTime.dwHighDateTime)<<32)|a.ftLastWriteTime.dwLowDateTime;
    const auto key=lg_runtime::lower(path);
    { std::lock_guard hold(lock); if(auto it=seen.find(key); it!=seen.end() && it->second.size==size && it->second.written==written) return it->second.hash; }
    auto hash=lg_runtime::sha256(path);
    std::lock_guard hold(lock); seen[key]=Seen{size,written,hash};
    return hash;
}
// Throws Refusal or std::runtime_error. test_mismatch: treat one pinned hash as different (a check
// of the refusal path without a changed Windows).
inline void admit_target(Target const& target,DWORD pid,std::filesystem::path const& dll,bool test_mismatch=false) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    if(!process.value) throw std::runtime_error("target unavailable");
    wchar_t path[MAX_PATH]{}; DWORD size=MAX_PATH;
    if(!QueryFullProcessImageNameW(process.value,0,path,&size)) throw std::runtime_error("target image unavailable");
    const auto image=lg_runtime::lower(path);
    if(!image.ends_with(L"\\"+std::wstring(target.process)) || image.find(target.image_dir)==std::wstring::npos) throw std::runtime_error("target is not the expected shell host");
    DWORD own{},session{};
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&own) || !ProcessIdToSessionId(pid,&session) || own!=session) throw std::runtime_error("target in another session");
    wchar_t build[32]{}; size=sizeof(build); DWORD revision{};
    constexpr wchar_t key[]=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    // The admission probe (lg_runtime::admission_probe, a VM test build) takes any build and no modules.
    if(RegGetValueW(HKEY_LOCAL_MACHINE,key,L"CurrentBuildNumber",RRF_RT_REG_SZ,nullptr,build,&size)!=ERROR_SUCCESS || (!lg_runtime::admission_probe && !lg_runtime::adapted_build(build)))
        throw Refusal("Windows build not adapted (22631, 26100, 26200, 26300)",true);
    (void)revision; // the revision (monthly update) is not pinned
    if(!dll.is_absolute() || !std::filesystem::exists(dll)) throw std::runtime_error("TAP path");
    auto expected=expected_modules(target);
    // The gate's test of the refusal path (shell_glass_host --admission-test): one module taken as changed.
    if(test_mismatch) throw Refusal("module changed since validation (test): "+std::string(expected.begin()->first.begin(),expected.begin()->first.end()),true);
    HANDLE snapshot=lg_runtime::module_snapshot(pid);
    if(snapshot==INVALID_HANDLE_VALUE) throw std::runtime_error("module inventory unavailable");
    try {
        MODULEENTRY32W entry{}; entry.dwSize=sizeof(entry);
        if(!Module32FirstW(snapshot,&entry)) throw std::runtime_error("empty module inventory");
        do {
            const auto name=lg_runtime::lower(entry.szModule),module_path=lg_runtime::lower(entry.szExePath);
            if(name==L"explorertap.dll" || (module_path.find(L"windhawk")!=std::wstring::npos && module_path.find(L"mods")!=std::wstring::npos))
                throw Refusal("known diagnostics consumer present; no override",true);
            if(const auto found=expected.find(name); found!=expected.end()) expected.erase(found);   // loaded: the hash is not required
        } while(Module32NextW(snapshot,&entry));
        if(GetLastError()!=ERROR_NO_MORE_FILES) throw std::runtime_error("incomplete module inventory");
        if(!expected.empty() && !lg_runtime::admission_probe) { const auto& n=expected.begin()->first; throw Refusal("module not loaded yet: "+std::string(n.begin(),n.end()),false); }
    } catch(...) { CloseHandle(snapshot); throw; }
    CloseHandle(snapshot);
    lg_runtime::admit_runtime_image(pid,dll,L"shell_glass_tap.dll");
}
// InitializeXamlDiagnosticsEx with a limit: a suspended host (Search while closed) never answers.
inline HRESULT initialize(DWORD pid,std::wstring const& dll,std::wstring const& data,DWORD limit_ms=15000) {
    auto xaml=LoadLibraryExW(L"Windows.UI.Xaml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto function=xaml ? reinterpret_cast<decltype(&InitializeXamlDiagnosticsEx)>(GetProcAddress(xaml,"InitializeXamlDiagnosticsEx")) : nullptr;
    if(!function) throw std::runtime_error("documented diagnostics export unavailable");
    struct Call { decltype(function) f; DWORD pid; std::wstring dll,data; HRESULT result{E_PENDING}; HANDLE done; };
    auto call=new Call{function,pid,dll,data,E_PENDING,CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    HANDLE thread=CreateThread(nullptr,0,[](void* p)->DWORD { auto c=static_cast<Call*>(p);
        c->result=c->f(L"VisualDiagConnection1",c->pid,L"",c->dll.c_str(),tap_clsid,c->data.c_str()); SetEvent(c->done); return 0; },call,0,nullptr);
    if(!thread || WaitForSingleObject(call->done,limit_ms)!=WAIT_OBJECT_0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT); // the call is left behind
    CloseHandle(thread); const HRESULT result=call->result; CloseHandle(call->done); delete call; return result;
}
}
