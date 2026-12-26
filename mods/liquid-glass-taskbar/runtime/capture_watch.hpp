// Whether another application is capturing the screen. Since 2026-11-21, backdrop auto keeps the still
// backdrop during a detected screen recording so the recording shows the glass. The live backdrop
// excludes the glass from capture.
//
// Windows records every application's use of Windows.Graphics.Capture in the capture consent
// store (HKCU ...\CapabilityAccessManager\ConsentStore\graphicsCaptureProgrammatic and
// \graphicsCaptureWithoutBorder): one key per package family name and, under NonPackaged, one per
// executable path ('\' written as '#'), each with LastUsedTimeStart and LastUsedTimeStop
// (FILETIME). A capture in progress has a start later than its stop. Observed on the development PC: Discord's
// screen share, the Snipping Tool, Edge. A recorder that reads the screen another way (desktop
// duplication, GDI) leaves no record and is not seen.
//
// An entry counts only while its application is running (a capture cut short by a crash would
// otherwise hold the still backdrop for good), and never for this project's own processes or for an
// assistant's screen reader (assistant()).
#pragma once
#include <windows.h>
#include <appmodel.h>
#include <tlhelp32.h>
// A local build may add detectors for hosts that stream the console session itself, which Windows
// reports as neither a remote session nor a screen capture: build.ps1 builds them in when the
// git-ignored streaming_detectors.local.hpp sits beside it (LG_RUNTIME_LOCAL_DETECTORS). Release builds
// never do. The file provides lg_capture_local::StreamingDetectors with bool streaming().
#if defined(LG_RUNTIME_LOCAL_DETECTORS)
#include "streaming_detectors.local.hpp"
#endif
#include <atomic>
#include <string>
#include <vector>
#include <cwctype>

namespace lg_capture {
inline std::wstring lower(std::wstring text) { for(auto& c:text) c=wchar_t(std::towlower(c)); return text; }
struct Entry { std::wstring name; bool packaged; };
// The entries whose start is later than their stop.
inline void open_entries(HKEY parent,wchar_t const* path,bool packaged_level,std::vector<Entry>& out) {
    HKEY key{}; if(RegOpenKeyExW(parent,path,0,KEY_READ,&key)!=ERROR_SUCCESS) return;
    wchar_t name[600];
    for(DWORD i=0;;++i) {
        DWORD length=600; if(RegEnumKeyExW(key,i,name,&length,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS) break;
        if(packaged_level && _wcsicmp(name,L"NonPackaged")==0) { open_entries(key,name,false,out); continue; }
        ULONGLONG start{},stop{}; DWORD size=sizeof(start);
        if(RegGetValueW(key,name,L"LastUsedTimeStart",RRF_RT_REG_QWORD,nullptr,&start,&size)!=ERROR_SUCCESS || !start) continue;
        size=sizeof(stop); if(RegGetValueW(key,name,L"LastUsedTimeStop",RRF_RT_REG_QWORD,nullptr,&stop,&size)!=ERROR_SUCCESS) stop=0;
        if(start>stop) out.push_back({lower(name),packaged_level});
    }
    RegCloseKey(key);
}
inline bool own(std::wstring const& path) {
    for(auto ending:{L"\\explorer.exe",L"\\shell_glass_host.exe",L"\\session_host.exe"}) {
        const std::wstring e(ending); if(path.size()>=e.size() && path.compare(path.size()-e.size(),e.size(),e)==0) return true;
    }
    return false;
}
// Codex's computer-use helpers (codex-computer-use.exe, codex-computer-use-swift.exe): they look at the screen for the
// assistant, nobody watches what they capture, and one can stay open for hours with nothing going on (2026-12-26: idle,
// open for 45 minutes, and the backdrop still all that time). path: lower case.
inline bool assistant(std::wstring const& path) {
    const auto cut=path.rfind(L'\\'); const std::wstring leaf=cut==std::wstring::npos ? path : path.substr(cut+1);
    return leaf==L"codex-computer-use.exe" || (leaf.starts_with(L"codex-computer-use-") && leaf.ends_with(L".exe"));
}
inline bool screen_capture_active() {
    std::vector<Entry> entries;
    for(auto kind:{L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\graphicsCaptureProgrammatic",
                   L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\graphicsCaptureWithoutBorder"})
        open_entries(HKEY_CURRENT_USER,kind,true,entries);
    for(auto& e:entries) if(!e.packaged) for(auto& c:e.name) if(c==L'#') c=L'\\';
    std::erase_if(entries,[](Entry const& e){ return !e.packaged && (own(e.name) || assistant(e.name)); });
    if(entries.empty()) return false;
    // Running: an executable path or a package family name among the processes.
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0); if(snapshot==INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W process{}; process.dwSize=sizeof(process); bool running=false;
    for(BOOL more=Process32FirstW(snapshot,&process);more && !running;more=Process32NextW(snapshot,&process)) {
        const HANDLE handle=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,process.th32ProcessID); if(!handle) continue;
        wchar_t path[MAX_PATH*2]{}; DWORD length=MAX_PATH*2; const bool have_path=QueryFullProcessImageNameW(handle,0,path,&length)!=0;
        wchar_t family[256]{}; UINT32 family_length=256; // a family name is at most 64 + 1 + 13 characters
        const bool have_family=GetPackageFamilyName(handle,&family_length,family)==ERROR_SUCCESS;
        CloseHandle(handle);
        const std::wstring p=have_path ? lower(path) : std::wstring{},f=have_family ? lower(family) : std::wstring{};
        for(auto const& e:entries) if((e.packaged && !f.empty() && e.name==f) || (!e.packaged && !p.empty() && e.name==p)) { running=true; break; }
    }
    CloseHandle(snapshot); return running;
}
// The checks run on the thread pool, never on the taskbar's UI thread (the process walk takes a
// few milliseconds while an entry is open). poll() starts one when none is running and returns the
// last answer, so the answer is up to one poll old. capture: whether to look for a screen capture
// (backdrop_recording). streaming(): whether a remote streaming host is active (local detectors only).
class Watch {
    std::atomic<bool> active_{},running_{},capture_{},streaming_{};
#if defined(LG_RUNTIME_LOCAL_DETECTORS)
    lg_capture_local::StreamingDetectors detectors_; // used by one check at a time (running_)
#endif
    static DWORD WINAPI check(void* context) {
        auto& self=*static_cast<Watch*>(context); bool active=false,streaming=false;
        try { if(self.capture_) active=screen_capture_active(); } catch(...) {}
#if defined(LG_RUNTIME_LOCAL_DETECTORS)
        try { streaming=self.detectors_.streaming(); } catch(...) {}
#endif
        self.active_=active; self.streaming_=streaming; self.running_=false; return 0;
    }
public:
    bool poll(bool capture=true) {
        capture_=capture; if(!capture) active_=false;
        if(!running_.exchange(true) && !QueueUserWorkItem(&Watch::check,this,WT_EXECUTEDEFAULT)) running_=false;
        return active_;
    }
    bool streaming() const { return streaming_; }
};
// One for the process; the runtime's DLL is never unloaded from Explorer, so a check still running
// when a session ends is safe.
inline Watch& watch() { static Watch instance; return instance; }
}
