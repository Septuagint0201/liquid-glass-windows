// Liquid Glass tray panel (0.2.1-preview.1; docs/tray-panel-plan-2026-12-10.md, S3, and the design note
// tray-panel-s1-2026-12-10.md): the icon in the notification area, its state, and its menu. The settings window
// (window.hpp) is S4 and S5.
//
// It reads, and never copies the logic of, what is there:
//   - the keeper's files in %LOCALAPPDATA%\LiquidGlass\always-on (state.json, session.json, consent.json) and the shell
//     glass's (shell-glass\state.json), watched with ReadDirectoryChangesW and read again every 5 s;
//   - the running session's control channel, read-only (P3; control_channel.hpp, whose version check keeps the panel off
//     a channel of another layout);
//   - the DWM adapter's events (Local\LiquidGlassDwm.Refresh and .Blind).
// It changes things only through the existing commands, on a worker thread: session_host.exe --command (the running
// session), session_host.exe --style / --style-profile (the saved style, while paused: P1), always_on.ps1 and
// startup.ps1 (pause, resume, start at sign-in on and off: P4).
//
//   lg_panel.exe [--sign-in]              the tray icon (one per user session). With nothing set up, a first start opens
//                                         the window on its Set up page (D5). --sign-in: started by startup.ps1 launch
//                                         at sign-in, after its hash check (S7); a second one exits without a word.
//   lg_panel.exe --do COMMAND [ARG]       sent to the running panel: open, menu, pause, resume, profile NAME,
//                                         backdrop auto|live|still, signin on|off, refresh, quit; the window's
//                                         commands (S4 to S6): close, surface, style, look KEY=VALUE ..., dwm ...,
//                                         profile-save, profile-rename, profile-delete, retry, logs, dumps, report;
//                                         S7: setup fps=N shell=0|1 flyouts=0|1 banners=0|1 jumplists=0|1 dwm=0|1,
//                                         remove, disclosure, folder
// The panel writes %LOCALAPPDATA%\LiquidGlass\panel-log.txt.
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <knownfolders.h>
#include <unknwn.h>
#include <bcrypt.h>
#undef GetCurrentTime
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include "icon_painter.hpp"
#include "strings.hpp"
#include "control_channel.hpp"
#include "surface_families.hpp"
#include "look_keys.hpp"
#include "pins_table.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cwctype>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace json = winrt::Windows::Data::Json;

// ---- paths and small helpers
static std::wstring g_data, g_state_dir, g_root, g_log_path;
// Started at sign-in (--sign-in): until the keeper is seen, or for 3 minutes, a glass not yet running is starting, not
// off. startup.ps1 launch starts the panel first, then waits for the taskbar and 15 s more before the keeper (S9, the
// 24H2 VM: "off" for 15 s after every sign-in).
static ULONGLONG g_sign_in_until{};
static std::mutex g_log_lock;
static void log_line(std::wstring const& text) {
    std::lock_guard lock(g_log_lock);
    if(g_log_path.empty()) return;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(GetFileAttributesExW(g_log_path.c_str(),GetFileExInfoStandard,&info) && info.nFileSizeLow>262144) MoveFileExW(g_log_path.c_str(),(g_log_path+L".old").c_str(),MOVEFILE_REPLACE_EXISTING);
    SYSTEMTIME t{}; GetLocalTime(&t); wchar_t stamp[40]{};
    swprintf_s(stamp,L"%04u-%02u-%02u %02u:%02u:%02u.%03u ",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    const std::wstring line=std::wstring(stamp)+text+L"\r\n";
    const int n=WideCharToMultiByte(CP_UTF8,0,line.c_str(),int(line.size()),nullptr,0,nullptr,nullptr);
    std::string bytes(size_t(n),'\0'); WideCharToMultiByte(CP_UTF8,0,line.c_str(),int(line.size()),bytes.data(),n,nullptr,nullptr);
    const HANDLE f=CreateFileW(g_log_path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,0,nullptr);
    if(f!=INVALID_HANDLE_VALUE) { DWORD w{}; WriteFile(f,bytes.data(),DWORD(bytes.size()),&w,nullptr); CloseHandle(f); }
}
static std::wstring widen(std::string const& s) {
    const int n=MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0);
    std::wstring out(size_t(n),L'\0'); MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),out.data(),n); return out;
}
static bool exists(std::wstring const& path) { return GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES; }
static std::string read_file(std::wstring const& path,size_t limit=65536) {
    const HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return {};
    std::string data; LARGE_INTEGER size{};
    if(GetFileSizeEx(f,&size) && size.QuadPart>0 && size_t(size.QuadPart)<=limit) {
        data.resize(size_t(size.QuadPart)); DWORD r{};
        if(!ReadFile(f,data.data(),DWORD(data.size()),&r,nullptr)) data.clear(); else data.resize(r);
    }
    CloseHandle(f);
    if(data.size()>=3 && (unsigned char)data[0]==0xEF && (unsigned char)data[1]==0xBB && (unsigned char)data[2]==0xBF) data.erase(0,3);
    return data;
}
static json::JsonObject read_json(std::wstring const& path) {
    const auto text=read_file(path); if(text.empty()) return nullptr;
    json::JsonObject value{nullptr};
    return json::JsonObject::TryParse(widen(text),value) ? value : nullptr;
}
static std::wstring jstr(json::JsonObject const& o,wchar_t const* key) {
    if(!o || !o.HasKey(key)) return {}; auto v=o.GetNamedValue(key);
    return v.ValueType()==json::JsonValueType::String ? std::wstring(v.GetString()) : std::wstring();
}
static double jnum(json::JsonObject const& o,wchar_t const* key) {
    if(!o || !o.HasKey(key)) return 0; auto v=o.GetNamedValue(key); return v.ValueType()==json::JsonValueType::Number ? v.GetNumber() : 0;
}
static bool jbool(json::JsonObject const& o,wchar_t const* key) {
    if(!o || !o.HasKey(key)) return false; auto v=o.GetNamedValue(key); return v.ValueType()==json::JsonValueType::Boolean && v.GetBoolean();
}
// An ISO 8601 UTC time as PowerShell writes it ("o": 2026-12-09T13:36:13.0417670Z) in 100 ns units.
static uint64_t parse_utc(std::wstring const& s) {
    SYSTEMTIME t{}; unsigned frac=0; wchar_t digits[8]{};
    if(swscanf_s(s.c_str(),L"%hu-%hu-%huT%hu:%hu:%hu.%7[0-9]",&t.wYear,&t.wMonth,&t.wDay,&t.wHour,&t.wMinute,&t.wSecond,digits,unsigned(std::size(digits)))<6) return 0;
    std::wstring f(digits); while(f.size()<7) f+=L'0'; frac=unsigned(_wtoi(f.c_str()));
    FILETIME ft{}; if(!SystemTimeToFileTime(&t,&ft)) return 0;
    return ((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)+frac;
}
// The process is alive and is the one that started at that time (a reused ID is another process).
static bool process_is(DWORD pid,std::wstring const& started) {
    if(!pid) return false;
    const HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid); if(!p) return false;
    const bool running=WaitForSingleObject(p,0)==WAIT_TIMEOUT; const uint64_t start=lg_runtime::process_start(p); CloseHandle(p);
    const uint64_t want=parse_utc(started);
    return running && want && (start>want ? start-want : want-start)<=10000; // within 1 ms
}
static bool event_exists(wchar_t const* name,bool* set=nullptr) {
    const HANDLE e=OpenEventW(SYNCHRONIZE,FALSE,name); if(!e) return false;
    if(set) *set=WaitForSingleObject(e,0)==WAIT_OBJECT_0;
    CloseHandle(e); return true;
}
// The DWM part's pins (2026-12-13): Windows' own udwm.dll and dwmcore.dll against this release's pin table, by SHA-256
// as the launcher checks them before each attach. After a Windows update the launcher refuses ("matches no pin"), but
// says so only in the administrators-only DWM log; this lets the panel say why the DWM part stays out. Returns the
// files no pin matches ("udwm.dll 10.0.26100.10248"), or nothing when both match or a file cannot be read. Hashed again
// only when a file's time or size changes.
static std::string file_sha256(std::wstring const& path) {
    const HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg{}; BCRYPT_HASH_HANDLE h{}; std::string out;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0 && BCryptCreateHash(alg,&h,nullptr,0,nullptr,0,0)==0) {
        std::vector<unsigned char> buf(1<<16); DWORD n{}; bool ok=true, read=true;
        while((read=ReadFile(f,buf.data(),DWORD(buf.size()),&n,nullptr)) && n) if(BCryptHashData(h,buf.data(),n,0)!=0) { ok=false; break; }
        unsigned char digest[32];
        if(ok && read && BCryptFinishHash(h,digest,32,0)==0) { char hex[65]; for(int i=0;i<32;++i) snprintf(hex+2*i,3,"%02X",digest[i]); out=hex; }
    }
    if(h) BCryptDestroyHash(h);
    if(alg) BCryptCloseAlgorithmProvider(alg,0);
    CloseHandle(f); return out;
}
static std::wstring dwm_unpinned() {
    static std::wstring seen_key, seen;
    wchar_t sys[MAX_PATH]{}; if(!GetSystemDirectoryW(sys,MAX_PATH)) return {};
    std::wstring key;
    for(auto module:lg_dwm::k_pinned_modules) {
        WIN32_FILE_ATTRIBUTE_DATA a{}; if(!GetFileAttributesExW((std::wstring(sys)+L"\\"+module).c_str(),GetFileExInfoStandard,&a)) return {};
        key+=std::to_wstring(a.ftLastWriteTime.dwHighDateTime)+L"."+std::to_wstring(a.ftLastWriteTime.dwLowDateTime)+L"."+std::to_wstring(a.nFileSizeLow)+L";";
    }
    if(key==seen_key) return seen;
    std::wstring out;
    for(auto module:lg_dwm::k_pinned_modules) {
        const std::wstring path=std::wstring(sys)+L"\\"+module;
        const auto hash=file_sha256(path); if(hash.empty()) return {};
        bool pinned=false;
        for(auto const& pin:lg_dwm::k_pins) if(!_wcsicmp(pin.module,module) && hash==pin.sha256) { pinned=true; break; }
#if defined(LG_PIN_TEST) && LG_PIN_TEST == 1
        if(!_wcsicmp(module,L"udwm.dll")) pinned=false; // build.ps1 -PinTest: as after a Windows update (never shipped)
#endif
        if(pinned) continue;
        std::wstring version;
        DWORD ignored{}; const DWORD size=GetFileVersionInfoSizeW(path.c_str(),&ignored);
        std::vector<unsigned char> info(size);
        VS_FIXEDFILEINFO* v{}; UINT len{};
        if(size && GetFileVersionInfoW(path.c_str(),0,size,info.data()) && VerQueryValueW(info.data(),L"\\",reinterpret_cast<void**>(&v),&len) && v)
            version=L" "+std::to_wstring(HIWORD(v->dwFileVersionMS))+L"."+std::to_wstring(LOWORD(v->dwFileVersionMS))+L"."+std::to_wstring(HIWORD(v->dwFileVersionLS))+L"."+std::to_wstring(LOWORD(v->dwFileVersionLS));
        out+=(out.empty() ? L"" : L", ")+std::wstring(module)+version;
    }
    seen_key=key; seen=out;
    if(!out.empty()) log_line(L"DWM files with no pin in this release: "+out);
    return out;
}
static std::wstring known_folder(KNOWNFOLDERID const& id) {
    PWSTR path=nullptr; std::wstring out;
    if(SUCCEEDED(SHGetKnownFolderPath(id,0,nullptr,&path))) out=path;
    CoTaskMemFree(path); return out;
}

// ---- the state
enum class IconState { off, starting, on, paused, attention };
struct Profile { std::wstring name; bool builtin{},active{},modified{}; };
struct State {
    bool consent{}, dwm_installed{}, shortcut{};
    bool keeper_alive{}; std::wstring phase, reason, runtime_dir, consent_runtime_dir, keeper_updated;
    int sessions{}, early_ends{}, consent_fps{};
    std::wstring session;
    bool live{}; LONG presents{}, refused{}, faulted{}, surfaces_off{}, surfaces_fake{};
    // The session's own record (the channel), for the window's Status page.
    LONG fps_active{}, on_battery{}, backdrop_still{}, display_virtual{}, remote_session{}, screen_capture{}, fullscreen_app{};
    std::wstring quality_active;
    // The style's keys the window shows: live from the channel, or the saved style while paused.
    float radius{70}; std::wstring backdrop=L"auto", theme=L"system", quality=L"custom"; bool battery_saver{}, recording{true};
    lg_style::GlassStyle style; // the whole style, for the Look page (S5)
    std::vector<std::pair<std::wstring,std::wstring>> shell_hosts; // name, phase
    std::vector<std::wstring> shell_last;                           // each host's last reason, in the same order
    bool shell_supervisor{};
    bool dwm_on{true}, dwm_in{}, dwm_blind{}, title_bars{true};
    std::wstring dwm_unpinned; // Windows' DWM files no pin of this release matches (dwm_unpinned()), read while the DWM part is out
    // The DWM page (S6): the fake glass's look and rules as saved (dwm-look.txt, dwm-rules.txt), and its helper.
    std::wstring dwm_blur, dwm_frost; std::vector<std::wstring> dwm_rules; bool dwm_helper{};
    // The About page (S7): what the consent names.
    std::wstring consent_shell_dir, consent_dwm_dir, consent_panel;
    IconState icon{IconState::off}; std::wstring tip, note;
    std::wstring session_host() const {
        const auto& dir=keeper_alive && !runtime_dir.empty() ? runtime_dir : consent_runtime_dir;
        return dir.empty() ? std::wstring() : dir+L"\\session_host.exe";
    }
};
static std::unique_ptr<lg_runtime::Channel> g_channel; static std::wstring g_channel_session;
static std::wstring family_name(unsigned f) { return widen(lg_surfaces::narrow_keys[f]); }
static std::wstring first_family(LONG bits) { for(unsigned f=0;f<lg_surfaces::family_count;++f) if(bits&lg_surfaces::bit(f)) return family_name(f); return {}; }
static float saved_radius() {
    const auto text=read_file(g_data+L"\\style.txt"); const auto at=text.find(" radius=");
    return at==std::string::npos ? 70.0F : float(std::atof(text.c_str()+at+8));
}
// One key's value in the saved style's line ("style ior=1.45 ... backdrop=auto ..."), or the fallback.
static std::wstring style_token(std::string const& text,char const* key,wchar_t const* fallback) {
    const std::string find=std::string(" ")+key+"="; const auto at=text.find(find);
    if(at==std::string::npos) return fallback;
    const auto from=at+find.size(); const auto end=text.find_first_of(" \r\n",from);
    return widen(text.substr(from,end==std::string::npos ? std::string::npos : end-from));
}
// The saved switches ("surfaces winx=on ... explorer_windows=fake"), as the session host reads them: a family missing is on.
static void saved_surfaces(LONG& off,LONG& fake) {
    off=0; fake=0; const auto text=widen(read_file(g_data+L"\\surfaces.txt"));
    size_t start=0;
    while(start<text.size()) {
        auto end=text.find_first_of(L" \r\n",start); if(end==std::wstring::npos) end=text.size();
        const auto token=text.substr(start,end-start); start=end+1;
        const auto eq=token.find(L'='); unsigned family{}; if(eq==std::wstring::npos || !lg_surfaces::family_of(std::wstring_view(token).substr(0,eq),family)) continue;
        const auto value=token.substr(eq+1);
        if(value==L"off") off|=lg_surfaces::bit(family); else if(value==L"fake" && (lg_surfaces::bit(family)&lg_surfaces::fake_capable)) fake|=lg_surfaces::bit(family);
    }
}

static bool process_running(wchar_t const* name) {
    const HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0); if(snap==INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{}; e.dwSize=sizeof(e); bool found=false;
    for(BOOL more=Process32FirstW(snap,&e);more && !found;more=Process32NextW(snap,&e)) found=_wcsicmp(e.szExeFile,name)==0;
    CloseHandle(snap); return found;
}
// The DWM fake glass's saved look and rules, read as dwm_startup.ps1 reads them: blur 1 to 29, frost 1 to 16 or off;
// a rule is "except|take exe=|class=|package=VALUE".
static void read_dwm_files(State& s) {
    const auto look=widen(read_file(g_data+L"\\dwm-look.txt"));
    for(size_t start=0;start<look.size();) {
        auto end=look.find_first_of(L"\r\n",start); if(end==std::wstring::npos) end=look.size();
        const auto line=look.substr(start,end-start); start=end+1;
        wchar_t* stop{}; const double v=line.size()>5 ? std::wcstod(line.c_str()+(line.rfind(L"blur=",0)==0 ? 5 : 6),&stop) : 0;
        const bool number=stop && !*stop;
        if(line.rfind(L"blur=",0)==0 && number && v>=1 && v<30) s.dwm_blur=line.substr(5);
        else if(line==L"frost=off" || (line.rfind(L"frost=",0)==0 && number && v>=1 && v<=16)) s.dwm_frost=line.substr(6);
    }
    const auto rules=widen(read_file(g_data+L"\\dwm-rules.txt"));
    for(size_t start=0;start<rules.size();) {
        auto end=rules.find_first_of(L"\r\n",start); if(end==std::wstring::npos) end=rules.size();
        auto line=rules.substr(start,end-start); start=end+1;
        while(!line.empty() && (line.front()==L' ' || line.front()==L'\t')) line.erase(0,1);
        while(!line.empty() && (line.back()==L' ' || line.back()==L'\t')) line.pop_back();
        if(line.rfind(L"except ",0)==0 || line.rfind(L"take ",0)==0) s.dwm_rules.push_back(line);
    }
    s.dwm_helper=process_running(L"lg_backdrop_helper.exe");
}

static State read_state() {
    State s;
    const auto consent=read_json(g_state_dir+L"\\consent.json");
    s.consent=consent && jnum(consent,L"schema")==1;
    if(s.consent) { s.consent_runtime_dir=jstr(consent,L"runtime_directory"); s.dwm_installed=jbool(consent,L"dwm_fake_glass"); s.consent_fps=int(jnum(consent,L"frames_per_second"));
        s.consent_shell_dir=jbool(consent,L"shell_glass") ? jstr(consent,L"shell_glass_directory") : std::wstring(); s.consent_dwm_dir=jstr(consent,L"dwm_directory"); s.consent_panel=jstr(consent,L"panel_path"); }
    s.shortcut=exists(known_folder(FOLDERID_Startup)+L"\\Liquid Glass Taskbar.lnk");
    const auto keeper=read_json(g_state_dir+L"\\state.json");
    if(keeper) {
        s.phase=jstr(keeper,L"phase"); s.reason=jstr(keeper,L"last_reason"); s.runtime_dir=jstr(keeper,L"runtime_directory");
        s.keeper_updated=jstr(keeper,L"updated"); s.sessions=int(jnum(keeper,L"sessions")); s.early_ends=int(jnum(keeper,L"early_ends"));
        s.keeper_alive=process_is(DWORD(jnum(keeper,L"keeper_pid")),jstr(keeper,L"keeper_start"));
    }
    if(s.keeper_alive) s.session=jstr(read_json(g_state_dir+L"\\session.json"),L"session");
    // The channel (P3): kept open while the session is the same.
    if(s.session!=g_channel_session || (g_channel && !g_channel->owner_alive())) { g_channel.reset(); g_channel_session.clear(); }
    if(!g_channel && !s.session.empty()) {
        try { g_channel=std::make_unique<lg_runtime::Channel>(s.session,false); g_channel_session=s.session; }
        catch(std::exception const& e) { log_line(L"channel not opened: "+widen(e.what())); }
    }
    if(g_channel && g_channel->owner_alive()) {
        auto& d=g_channel->data(); s.live=true;
        s.presents=lg_runtime::read32(d.presents); s.refused=lg_runtime::read32(d.surfaces_refused);
        s.faulted=lg_runtime::read32(d.surfaces_faulted); s.surfaces_off=lg_runtime::read32(d.surfaces_off); s.surfaces_fake=lg_runtime::read32(d.surfaces_fake);
        s.fps_active=lg_runtime::read32(d.fps_active); s.on_battery=lg_runtime::read32(d.on_battery); s.backdrop_still=lg_runtime::read32(d.backdrop_still);
        s.display_virtual=lg_runtime::read32(d.display_virtual); s.remote_session=lg_runtime::read32(d.remote_session);
        s.screen_capture=lg_runtime::read32(d.screen_capture); s.fullscreen_app=lg_runtime::read32(d.fullscreen_app);
        static wchar_t const* const qualities[]{L"custom",L"visual-first",L"power-saver"};
        s.quality_active=qualities[std::min<unsigned>(unsigned(lg_runtime::read32(d.quality_active)),2)];
        const auto style=g_channel->current_style(); s.radius=style.radius; s.style=style;
        static wchar_t const* const backdrops[]{L"auto",L"live",L"still"}; s.backdrop=backdrops[std::min<unsigned>(unsigned(style.backdrop),2)];
        static wchar_t const* const themes[]{L"system",L"dark",L"light"}; s.theme=themes[std::min<unsigned>(unsigned(style.theme),2)];
        s.quality=qualities[std::min<unsigned>(unsigned(style.quality),2)]; s.battery_saver=style.battery_saver!=0; s.recording=style.backdrop_recording!=0;
    } else {
        const auto text=read_file(g_data+L"\\style.txt");
        s.radius=saved_radius(); s.backdrop=style_token(text,"backdrop",L"auto"); s.theme=style_token(text,"theme",L"system");
        s.quality=style_token(text,"quality",L"custom"); s.battery_saver=style_token(text,"battery_saver",L"0")==L"1";
        s.recording=style_token(text,"backdrop_recording",L"on")!=L"off";
        s.style=lg_look::read_text(widen(text));
        saved_surfaces(s.surfaces_off,s.surfaces_fake);
    }
    const auto shell=read_json(g_state_dir+L"\\shell-glass\\state.json");
    if(shell) {
        s.shell_supervisor=process_is(DWORD(jnum(shell,L"supervisor_pid")),jstr(shell,L"supervisor_start"));
        if(shell.HasKey(L"hosts") && shell.GetNamedValue(L"hosts").ValueType()==json::JsonValueType::Object)
            for(auto const& kv:shell.GetNamedObject(L"hosts")) {
                auto h=kv.Value().try_as<json::JsonObject>(); if(!h && kv.Value().ValueType()==json::JsonValueType::Object) h=kv.Value().GetObject();
                s.shell_hosts.emplace_back(std::wstring(kv.Key()),jstr(h,L"phase")); s.shell_last.push_back(jstr(h,L"last_reason"));
            }
    }
    const auto dwm=read_file(g_data+L"\\dwm.txt"); s.dwm_on=dwm.find("off")==std::string::npos;
    s.title_bars=read_file(g_data+L"\\dwm-title-bars.txt").find("off")==std::string::npos;
    s.dwm_in=event_exists(L"Local\\LiquidGlassDwm.Refresh"); event_exists(L"Local\\LiquidGlassDwm.Blind",&s.dwm_blind);
    if(s.dwm_installed && s.dwm_on && !s.dwm_in) s.dwm_unpinned=dwm_unpinned();
    read_dwm_files(s);
    // The icon's state (tray-panel-s1, section 2).
    if(s.keeper_alive) g_sign_in_until=0;
    if(!s.consent) { s.icon=IconState::off; s.tip=lg_text::tip_not_set_up; }
    else if(s.keeper_alive) {
        bool starting=!(s.phase==L"session" && s.live && s.presents>0);
        for(auto const& [name,phase]:s.shell_hosts) if(phase==L"starting" || phase==L"waiting") starting=true;
        std::wstring problem;
        if(s.faulted) problem=first_family(s.faulted)+lg_text::faulted;
        else if(s.refused) problem=first_family(s.refused)+lg_text::refused;
        for(auto const& [name,phase]:s.shell_hosts) if(problem.empty() && phase==L"native") problem=name+lg_text::shell_gave_up;
        if(problem.empty() && s.dwm_installed && s.dwm_on && s.dwm_in && s.dwm_blind) problem=lg_text::dwm_blind;
        // 0.3.1 (S6c): the keeper's last session ended because this Explorer cannot reach the restarted capture
        // service (capture_guard.hpp names it); the keeper keeps trying, in case the service comes back to it.
        if(problem.empty() && s.phase==L"waiting" && s.reason.find(L"capture service was restarted")!=std::wstring::npos) problem=lg_text::capture_restarted;
        if(!problem.empty()) { s.icon=IconState::attention; s.tip=std::wstring(lg_text::tip_attention)+problem; }
        else if(starting) { s.icon=IconState::starting; s.tip=lg_text::tip_starting; }
        else { s.icon=IconState::on; s.tip=lg_text::tip_on; }
        if(s.dwm_installed && s.dwm_on && !s.dwm_in) s.note=s.dwm_unpinned.empty() ? lg_text::dwm_next_sign_in : lg_text::dwm_unpinned;
    } else if(s.phase==L"native") { s.icon=IconState::attention; s.tip=std::wstring(lg_text::tip_attention)+lg_text::gave_up; }
    else if(s.phase==L"failed") { s.icon=IconState::attention; s.tip=std::wstring(lg_text::tip_attention)+lg_text::keeper_failed; }
    else if(s.phase==L"stopped" && s.reason.rfind(L"stop requested",0)==0) { s.icon=IconState::paused; s.tip=lg_text::tip_paused; }
    else if(s.shortcut && GetTickCount64()<g_sign_in_until) { s.icon=IconState::starting; s.tip=lg_text::tip_starting; s.note=lg_text::sign_in_wait; }
    else { s.icon=IconState::off; s.tip=lg_text::tip_off; s.note=lg_text::not_running; }
    return s;
}

// ---- running commands (hidden, output captured, with a time limit)
struct RunResult { DWORD code{}; bool timed_out{}, started{}; std::string out; };
static RunResult run(std::wstring const& exe,std::wstring const& arguments,DWORD timeout_ms) {
    RunResult r; SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE}; HANDLE read{},write{};
    if(!CreatePipe(&read,&write,&sa,0)) return r;
    SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
    STARTUPINFOW si{}; si.cb=sizeof(si); si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE;
    si.hStdOutput=write; si.hStdError=write; si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    std::wstring line=L"\""+exe+L"\" "+arguments; PROCESS_INFORMATION pi{};
    r.started=CreateProcessW(exe.c_str(),line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&si,&pi);
    CloseHandle(write);
    if(!r.started) { CloseHandle(read); r.code=GetLastError(); return r; }
    // The foreground right the window passed on (S6): an administrator prompt the command raises comes up in front
    // rather than as a flashing taskbar button. Refused harmlessly when this process holds no such right.
    AllowSetForegroundWindow(pi.dwProcessId); ResumeThread(pi.hThread);
    const ULONGLONG deadline=GetTickCount64()+timeout_ms; char buffer[4096];
    for(;;) {
        DWORD available=0;
        while(PeekNamedPipe(read,nullptr,0,nullptr,&available,nullptr) && available) {
            DWORD got=0; if(!ReadFile(read,buffer,std::min<DWORD>(available,sizeof(buffer)),&got,nullptr) || !got) break;
            if(r.out.size()<262144) r.out.append(buffer,got);
        }
        if(WaitForSingleObject(pi.hProcess,20)==WAIT_OBJECT_0) {
            while(PeekNamedPipe(read,nullptr,0,nullptr,&available,nullptr) && available) { DWORD got=0; if(!ReadFile(read,buffer,std::min<DWORD>(available,sizeof(buffer)),&got,nullptr) || !got) break; r.out.append(buffer,got); }
            break;
        }
        if(GetTickCount64()>deadline) { r.timed_out=true; TerminateProcess(pi.hProcess,1); break; }
    }
    GetExitCodeProcess(pi.hProcess,&r.code); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(read);
    return r;
}
static std::wstring last_line(std::string const& out) {
    auto text=widen(out); while(!text.empty() && (text.back()==L'\n' || text.back()==L'\r' || text.back()==L' ')) text.pop_back();
    const auto at=text.find_last_of(L'\n'); auto line=at==std::wstring::npos ? text : text.substr(at+1);
    if(!line.empty() && line.back()==L'\r') line.pop_back(); return line;
}
static std::wstring find_pwsh() {
    wchar_t path[MAX_PATH]{};
    if(SearchPathW(nullptr,L"pwsh.exe",nullptr,MAX_PATH,path,nullptr)) return path;
    for(HKEY root:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}) {
        DWORD size=sizeof(path);
        if(RegGetValueW(root,L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\pwsh.exe",nullptr,RRF_RT_REG_SZ,nullptr,path,&size)==ERROR_SUCCESS) return path;
    }
    const auto candidate=known_folder(FOLDERID_ProgramFiles)+L"\\PowerShell\\7\\pwsh.exe";
    return exists(candidate) ? candidate : std::wstring();
}

// ---- the worker: one job at a time, in order
static HWND g_window{};
static constexpr UINT msg_tray=WM_APP+1, msg_changed=WM_APP+2, msg_done=WM_APP+3, msg_profiles=WM_APP+4, msg_do=WM_APP+5, msg_pending=WM_APP+6,
    msg_dwm_details=WM_APP+7;
struct Done { std::wstring what; RunResult result; bool ok{}; };
// A job is counted as a pending change, or not (a read: the profiles, the DWM page's details).
struct Job { std::function<void()> run; bool counted{true}; };
static std::mutex g_jobs_lock; static std::condition_variable g_jobs_cv; static std::deque<Job> g_jobs;
static std::atomic<int> g_pending{0};
static void post_job(std::function<void()> job,bool counted=true) {
    { std::lock_guard lock(g_jobs_lock); g_jobs.push_back(Job{std::move(job),counted}); if(counted) ++g_pending; } g_jobs_cv.notify_one();
}
static void worker() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    for(;;) {
        Job job;
        { std::unique_lock lock(g_jobs_lock); g_jobs_cv.wait(lock,[]{ return !g_jobs.empty(); }); job=std::move(g_jobs.front()); g_jobs.pop_front(); }
        try { job.run(); } catch(...) { log_line(L"a job threw"); }
        if(job.counted) { --g_pending; PostMessageW(g_window,msg_pending,0,0); } // the window is told the queue moved on
    }
}
// A command for the record and the result message, on the worker. ok: exit code 0 and not timed out.
static void run_reported(std::wstring const& what,std::wstring const& exe,std::wstring const& arguments,DWORD timeout_ms) {
    log_line(L"run: "+what);
    auto* done=new Done{what,run(exe,arguments,timeout_ms)};
    done->ok=done->result.started && !done->result.timed_out && done->result.code==0;
    log_line(L"done: "+what+L": exit "+std::to_wstring(done->result.code)+(done->result.timed_out ? L" (timed out)" : L"")+L": "+last_line(done->result.out));
    if(!PostMessageW(g_window,msg_done,0,LPARAM(done))) delete done;
}
static void command_job(std::wstring const& what,std::wstring exe,std::wstring arguments,DWORD timeout_ms) {
    post_job([what,exe,arguments,timeout_ms]{ run_reported(what,exe,arguments,timeout_ms); });
}

// ---- the panel
static State g_state; static IconState g_shown{IconState::off}; static lg_icon::Design g_shown_design{lg_icon::Design::bead};
static bool g_shown_dark{}; static int g_shown_size{}; static std::wstring g_shown_tip;
static std::vector<Profile> g_profiles; static UINT g_taskbar_created{}; static bool g_icon_added{};
static std::wstring g_pwsh;
static std::wstring quote(std::wstring const& s) { return L"\""+s+L"\""; }
static std::wstring script(wchar_t const* relative) { return g_root+L"\\"+relative; }

static bool taskbar_dark() {
    DWORD value=0, size=sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"SystemUsesLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size);
    return value==0;
}
static int icon_size() {
    const HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    const UINT dpi=taskbar ? GetDpiForWindow(taskbar) : GetDpiForSystem();
    return GetSystemMetricsForDpi(SM_CXSMICON,dpi ? dpi : 96);
}
static HICON make_icon(lg_icon::Design design,IconState state,bool dark,int size) {
    using lg_icon::State; State s=State::on;
    switch(state) { case IconState::starting: s=State::starting; break; case IconState::paused: case IconState::off: s=State::paused; break;
        case IconState::attention: s=State::attention; break; default: break; }
    const auto px=lg_icon::paint(design,s,dark,size);
    BITMAPV5HEADER bi{}; bi.bV5Size=sizeof(bi); bi.bV5Width=size; bi.bV5Height=-size; bi.bV5Planes=1; bi.bV5BitCount=32;
    bi.bV5Compression=BI_BITFIELDS; bi.bV5RedMask=0x00FF0000; bi.bV5GreenMask=0x0000FF00; bi.bV5BlueMask=0x000000FF; bi.bV5AlphaMask=0xFF000000;
    void* bits=nullptr; const HDC dc=GetDC(nullptr);
    const HBITMAP color=CreateDIBSection(dc,reinterpret_cast<BITMAPINFO*>(&bi),DIB_RGB_COLORS,&bits,nullptr,0); ReleaseDC(nullptr,dc);
    if(!color) return nullptr;
    memcpy(bits,px.data(),px.size()*4);
    const HBITMAP mask=CreateBitmap(size,size,1,1,nullptr);
    ICONINFO ii{TRUE,0,0,mask,color}; const HICON icon=CreateIconIndirect(&ii);
    DeleteObject(mask); DeleteObject(color); return icon;
}
static std::wstring full_tip() { return g_state.note.empty() ? g_state.tip : g_state.tip+L"\n"+g_state.note; }
static bool g_no_icon{}; // the window's process has no icon of its own
static void show_icon(bool force_add) {
    if(g_no_icon) return;
    const bool dark=taskbar_dark(); const int size=icon_size(); const auto design=lg_icon::design_for_radius(g_state.radius);
    const auto tip=full_tip();
    if(!force_add && g_icon_added && g_shown==g_state.icon && g_shown_design==design && g_shown_dark==dark && g_shown_size==size && g_shown_tip==tip) return;
    NOTIFYICONDATAW nid{}; nid.cbSize=sizeof(nid); nid.hWnd=g_window; nid.uID=1;
    nid.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP; nid.uCallbackMessage=msg_tray;
    nid.hIcon=make_icon(design,g_state.icon,dark,size); wcsncpy_s(nid.szTip,tip.c_str(),_TRUNCATE);
    BOOL ok=FALSE;
    if(force_add || !g_icon_added) {
        Shell_NotifyIconW(NIM_DELETE,&nid);
        ok=Shell_NotifyIconW(NIM_ADD,&nid);
        if(ok) { nid.uVersion=NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION,&nid); }
        log_line(std::wstring(L"icon added: ")+(ok ? L"yes" : L"no")+L", "+std::to_wstring(size)+L" px, "+(dark ? L"dark" : L"light")+L" taskbar");
        g_icon_added=ok;
    } else ok=Shell_NotifyIconW(NIM_MODIFY,&nid);
    if(nid.hIcon) DestroyIcon(nid.hIcon);
    if(ok) {
        if(g_shown!=g_state.icon || g_shown_tip!=tip) {
            std::wstring flat=tip; for(auto& c:flat) if(c==L'\n') c=L';';
            log_line(L"state: "+flat+L" (keeper "+(g_state.keeper_alive ? L"running" : L"not running")+L", phase "+g_state.phase+L", "+(design==lg_icon::Design::tile ? L"tile" : L"bead")+L")");
        }
        g_shown=g_state.icon; g_shown_design=design; g_shown_dark=dark; g_shown_size=size; g_shown_tip=tip;
    }
}
static void balloon(std::wstring const& title,std::wstring const& text) {
    NOTIFYICONDATAW nid{}; nid.cbSize=sizeof(nid); nid.hWnd=g_window; nid.uID=1; nid.uFlags=NIF_INFO;
    wcsncpy_s(nid.szInfoTitle,title.c_str(),_TRUNCATE); wcsncpy_s(nid.szInfo,text.c_str(),_TRUNCATE); nid.dwInfoFlags=NIIF_WARNING;
    Shell_NotifyIconW(NIM_MODIFY,&nid);
}
static void publish_view();
static void refresh() { g_state=read_state(); show_icon(false); publish_view(); }

// The profiles, read with the session host (live, or the saved style while paused).
static void read_profiles() {
    const auto host=g_state.session_host(); if(host.empty()) return;
    const auto args=g_state.live ? L"--command "+g_state.session+L" style-profile list" : std::wstring(L"--style-profile list");
    post_job([host,args]{
        const auto r=run(host,args,15000);
        auto* list=new std::vector<Profile>();
        size_t start=0; const auto text=widen(r.out);
        while(start<text.size()) {
            auto end=text.find(L'\n',start); if(end==std::wstring::npos) end=text.size();
            std::wstring line=text.substr(start,end-start); start=end+1; if(!line.empty() && line.back()==L'\r') line.pop_back();
            if(line.rfind(L"profile ",0)!=0 || line.rfind(L"profile_",0)==0) continue;
            Profile p; const auto rest=line.substr(8); const auto sp=rest.find(L' ');
            p.name=rest.substr(0,sp); p.builtin=rest.find(L" builtin")!=std::wstring::npos;
            p.active=rest.find(L" active")!=std::wstring::npos; p.modified=rest.find(L"active-modified")!=std::wstring::npos;
            list->push_back(p);
        }
        if(!PostMessageW(g_window,msg_profiles,0,LPARAM(list))) delete list;
    },false); // a read, not a change: nothing shows as pending
}

// The actions (the menu's items and --do).
static void act_pause() {
    if(g_pwsh.empty()) { balloon(lg_text::failed_title,lg_text::pwsh_missing); return; }
    command_job(L"pause",g_pwsh,L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+quote(script(L"mods\\liquid-glass-taskbar\\runtime\\always_on.ps1"))+L" -Action stop -StateDirectory "+quote(g_state_dir),180000);
}
static void act_resume() {
    if(g_pwsh.empty()) { balloon(lg_text::failed_title,lg_text::pwsh_missing); return; }
    command_job(L"resume",g_pwsh,L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+quote(script(L"mods\\liquid-glass-taskbar\\runtime\\startup.ps1"))+L" -Action launch -SettleSeconds 0 -StateDirectory "+quote(g_state_dir),240000);
}
static void act_sign_in(bool on) {
    if(g_pwsh.empty()) { balloon(lg_text::failed_title,lg_text::pwsh_missing); return; }
    command_job(on ? L"start at sign-in on" : L"start at sign-in off",g_pwsh,L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+quote(script(L"mods\\liquid-glass-taskbar\\runtime\\startup.ps1"))+L" -Action "+(on ? L"enable" : L"disable")+L" -StateDirectory "+quote(g_state_dir),60000);
}
static void act_profile(std::wstring const& name) {
    const auto host=g_state.session_host(); if(host.empty()) return;
    command_job(L"profile "+name,host,g_state.live ? L"--command "+g_state.session+L" style-profile use "+name : L"--style-profile use "+name,15000);
}
static void act_backdrop(std::wstring const& mode) {
    const auto host=g_state.session_host(); if(host.empty()) return;
    command_job(L"backdrop "+mode,host,g_state.live ? L"--command "+g_state.session+L" backdrop "+mode : L"--style backdrop="+mode,15000);
}
static void act_logs() { ShellExecuteW(nullptr,L"open",g_data.c_str(),nullptr,nullptr,SW_SHOWNORMAL); }
static void act_dumps() {
    const auto dumps=g_data+L"\\dumps";
    ShellExecuteW(nullptr,L"open",(exists(dumps) ? dumps : g_data).c_str(),nullptr,nullptr,SW_SHOWNORMAL);
}
// The window's actions (S4): each value is checked here before it goes on a command line.
static bool valid_name(std::wstring const& n) {
    if(n.empty() || n.size()>32) return false;
    for(auto c:n) if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'-'||c==L'_')) return false;
    return true;
}
static void act_surface(std::wstring const& key,std::wstring const& value) {
    unsigned family{}; if(!lg_surfaces::family_of(key,family)) return;
    if(value!=L"on" && value!=L"off" && !(value==L"fake" && (lg_surfaces::bit(family)&lg_surfaces::fake_capable))) return;
    const auto host=g_state.session_host(); if(host.empty()) return;
    command_job(L"surface "+key+L" "+value,host,g_state.live ? L"--command "+g_state.session+L" surfaces "+key+L"="+value : L"--surfaces "+key+L"="+value,15000);
}
static void act_style(std::wstring const& key,std::wstring const& value) {
    const bool ok=(key==L"theme" && (value==L"system" || value==L"dark" || value==L"light"))
        || (key==L"quality" && (value==L"visual-first" || value==L"power-saver" || value==L"custom"))
        || ((key==L"battery_saver" || key==L"backdrop_recording") && (value==L"on" || value==L"off"))
        || (key==L"backdrop" && (value==L"auto" || value==L"live" || value==L"still"));
    if(!ok) return;
    const auto host=g_state.session_host(); if(host.empty()) return;
    command_job(L"style "+key+L"="+value,host,g_state.live ? L"--command "+g_state.session+L" style "+key+L"="+value : L"--style "+key+L"="+value,15000);
}
// The Look page's changes (S5): each KEY=VALUE checked against lg_look::keys and written again from the number or the
// choice, so nothing else reaches a command line. A change that comes while one is waiting in the queue joins it, the
// newest value of a key winning, and they go as one command: a slider sending 10 a second never builds a queue.
static std::mutex g_look_lock; static std::map<std::wstring,std::wstring> g_look_wanted; static bool g_look_queued{};
static bool look_queued() { std::lock_guard lock(g_look_lock); return g_look_queued; }
static void act_look(std::wstring const& arguments) {
    std::vector<std::pair<std::wstring,std::wstring>> checked;
    for(size_t start=0;start<arguments.size();) {
        auto end=arguments.find(L' ',start); if(end==std::wstring::npos) end=arguments.size();
        const std::wstring_view token=std::wstring_view(arguments).substr(start,end-start); start=end+1;
        if(token.empty()) continue;
        const auto eq=token.find(L'='); auto const* key=eq==std::wstring_view::npos ? nullptr : lg_look::find(token.substr(0,eq)); float value{};
        if(!key || !lg_look::parse(*key,token.substr(eq+1),value)) { log_line(L"look: refused: "+std::wstring(token)); return; }
        checked.emplace_back(key->key,lg_look::value_text(*key,value));
    }
    const auto host=g_state.session_host(); if(checked.empty() || host.empty()) return;
    bool post=false;
    { std::lock_guard lock(g_look_lock); for(auto const& [k,v]:checked) g_look_wanted[k]=v; if(!g_look_queued) post=g_look_queued=true; }
    if(!post) return;
    post_job([host,live=g_state.live,session=g_state.session]{
        std::wstring values;
        { std::lock_guard lock(g_look_lock); for(auto const& [k,v]:g_look_wanted) values+=L" "+k+L"="+v; g_look_wanted.clear(); g_look_queued=false; }
        run_reported(L"look"+values,host,live ? L"--command "+session+L" style"+values : L"--style"+values,15000);
    });
}
// The DWM page's changes (S6), through style.ps1 dwm as a user would type them, each argument checked here:
//   on|off, title_bars=on|off, blur=N frost=N|off, look default, except|take RULE, remove except|take RULE, clear-crash.
// The steps that change what is in DWM (off, title bars off, the look, clear-crash) raise style.ps1's own UAC prompt;
// declined, it keeps what it saved and says "not approved". The job may wait on that prompt, so its limit is long.
static bool rule_value_ok(std::wstring_view v) {
    if(v.empty() || v.size()>200) return false;
    for(auto c:v) if(!((c<128 && std::iswalnum(c)) || std::wstring_view(L"._-+#@!~{}()[]:").find(c)!=std::wstring_view::npos)) return false;
    return true;
}
static std::wstring dwm_number(std::wstring const& text,double low,double high,bool high_open) {
    if(text.empty() || text.size()>12) return {};
    wchar_t* end{}; const double v=std::wcstod(text.c_str(),&end);
    if(!end || *end || !std::isfinite(v) || v<low || (high_open ? v>=high : v>high)) return {};
    wchar_t out[24]{}; swprintf(out,std::size(out),L"%g",v); return out;
}
static void act_dwm(std::wstring const& arguments) {
    std::vector<std::wstring> a;
    for(size_t start=0;start<arguments.size();) { auto end=arguments.find(L' ',start); if(end==std::wstring::npos) end=arguments.size(); if(end>start) a.push_back(arguments.substr(start,end-start)); start=end+1; }
    std::wstring args; bool ok=false;
    if(a.size()==1 && (a[0]==L"on" || a[0]==L"off" || a[0]==L"title_bars=on" || a[0]==L"title_bars=off" || a[0]==L"clear-crash")) { ok=true; args=a[0]; }
    else if(a.size()==2 && a[0]==L"look" && a[1]==L"default") { ok=true; args=L"look default"; }
    else if(!a.empty() && a.size()<=2 && std::all_of(a.begin(),a.end(),[](auto const& x){ return x.rfind(L"blur=",0)==0 || x.rfind(L"frost=",0)==0; })) {
        ok=true;
        for(auto const& x:a) {
            const bool blur=x.rfind(L"blur=",0)==0; const auto value=x.substr(blur ? 5 : 6);
            const auto n=blur ? dwm_number(value,1,30,true) : value==L"off" ? std::wstring(L"off") : dwm_number(value,1,16,false);
            if(n.empty()) ok=false; else args+=(args.empty() ? L"" : L" ")+std::wstring(blur ? L"blur=" : L"frost=")+n;
        }
    } else {
        const bool remove=!a.empty() && a[0]==L"remove"; const size_t first=remove ? 1 : 0;
        if(a.size()==first+2 && (a[first]==L"except" || a[first]==L"take")) {
            const auto eq=a[first+1].find(L'='); const auto kind=a[first+1].substr(0,eq==std::wstring::npos ? 0 : eq);
            if(eq!=std::wstring::npos && (kind==L"exe" || kind==L"class" || kind==L"package") && rule_value_ok(std::wstring_view(a[first+1]).substr(eq+1))) {
                ok=true; args=(remove ? L"remove " : L"")+a[first]+L" "+a[first+1];
            }
        }
    }
    if(!ok) { log_line(L"dwm: refused: "+arguments); return; }
    if(g_pwsh.empty()) { balloon(lg_text::failed_title,lg_text::pwsh_missing); return; }
    command_job(L"dwm "+args,g_pwsh,L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+quote(script(L"mods\\liquid-glass-taskbar\\runtime\\style.ps1"))+L" dwm "+args,600000);
}
// The DWM page's details: style.ps1 dwm's own report (the task, the copy, the switch, title bars, look, rules), read
// by the window's process when the page opens and after a change.
static void read_dwm_details() {
    if(g_pwsh.empty()) return;
    const auto exe=g_pwsh; const auto args=L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+quote(script(L"mods\\liquid-glass-taskbar\\runtime\\style.ps1"))+L" dwm";
    post_job([exe,args]{
        const auto r=run(exe,args,60000);
        auto* text=new std::wstring(r.timed_out ? std::wstring(L"(no answer in time)") : widen(r.out));
        if(!PostMessageW(g_window,msg_dwm_details,0,LPARAM(text))) delete text;
    },false);
}
// What a DWM change said, for the page: style.ps1's lines but its summary ("dwm=on title_bars=on (installed)").
static std::wstring dwm_said(Done const& done) {
    if(done.result.timed_out) return done.what+L": no answer in time";
    std::wstring out; const auto text=widen(done.result.out);
    for(size_t start=0;start<text.size();) {
        auto end=text.find(L'\n',start); if(end==std::wstring::npos) end=text.size();
        auto line=text.substr(start,end-start); start=end+1; if(!line.empty() && line.back()==L'\r') line.pop_back();
        if(line.empty() || (line.rfind(L"dwm=",0)==0 && line.find(L" title_bars=")!=std::wstring::npos)) continue;
        out+=(out.empty() ? L"" : L" ")+line;
    }
    if(out.size()>600) out=out.substr(0,600)+L"…";
    return out.empty() ? done.what+L": exit "+std::to_wstring(done.result.code) : out;
}
static void act_profile_verb(std::wstring const& verb,std::wstring const& a,std::wstring const& b=L"") {
    if(!valid_name(a) || (verb==L"rename" && !valid_name(b))) return;
    const auto host=g_state.session_host(); if(host.empty()) return;
    const auto rest=verb+L" "+a+(b.empty() ? L"" : L" "+b);
    command_job(L"profile-"+rest,host,g_state.live ? L"--command "+g_state.session+L" style-profile "+rest : L"--style-profile "+rest,15000);
}
// ---- Setup from the panel (S7, D5) and removal
// The release folder: manifest.json beside mods\ (tools/release/build.ps1) names the build folders, relative to it.
struct Package { std::wstring version, taskbar, shell, dwm; bool found{}; };
static Package g_package; static unsigned g_windows_build{};
static bool g_removing{}, g_removed{}; // removed: its message is up, and nothing but quit is taken
static std::wstring package_dir(json::JsonObject const& builds,wchar_t const* key,wchar_t const* file) {
    const auto rel=jstr(builds,key);
    if(rel.empty() || rel.find(L"..")!=std::wstring::npos || rel.find(L':')!=std::wstring::npos || rel.find(L'"')!=std::wstring::npos) return {};
    auto dir=g_root+L"\\"+rel; for(auto& c:dir) if(c==L'/') c=L'\\';
    return exists(dir+L"\\"+file) ? dir : std::wstring();
}
static void read_package() {
    if(g_root.empty()) return;
    const auto manifest=read_json(g_root+L"\\manifest.json");
    if(manifest) {
        g_package.version=jstr(manifest,L"version");
        if(manifest.HasKey(L"builds") && manifest.GetNamedValue(L"builds").ValueType()==json::JsonValueType::Object) {
            const auto builds=manifest.GetNamedObject(L"builds");
            g_package.taskbar=package_dir(builds,L"taskbar",L"taskbar_runtime.dll");
            g_package.shell=package_dir(builds,L"shell",L"shell_glass_tap.dll");
            g_package.dwm=package_dir(builds,L"dwm",L"lg_dwm_adapter.dll");
        }
    }
    g_package.found=!g_package.taskbar.empty();
    if(g_package.version.empty()) { auto v=widen(read_file(g_root+L"\\VERSION")); while(!v.empty() && (v.back()==L'\n' || v.back()==L'\r' || v.back()==L' ')) v.pop_back(); g_package.version=v; }
    wchar_t build[16]{}; DWORD size=sizeof(build);
    if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",L"CurrentBuildNumber",RRF_RT_REG_SZ,nullptr,build,&size)==ERROR_SUCCESS) g_windows_build=unsigned(_wtoi(build));
    log_line(L"package: "+(g_package.found ? L"version "+g_package.version+L", taskbar "+g_package.taskbar+(g_package.shell.empty() ? L"" : L", shell "+g_package.shell)+(g_package.dwm.empty() ? L"" : L", DWM "+g_package.dwm) : std::wstring(L"none (no manifest.json with builds)"))+L"; Windows build "+std::to_wstring(g_windows_build));
}
static bool windows_supported() { for(unsigned b:{22631U,26100U,26200U,26300U}) if(g_windows_build==b) return true; return false; }
static std::wstring own_exe() { wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr,exe,MAX_PATH); return exe; }
// One step of a longer job, reported as a command is; true when it exited 0.
static bool run_step(std::wstring const& what,std::wstring const& exe,std::wstring const& arguments,DWORD timeout_ms) {
    log_line(L"run: "+what);
    auto* done=new Done{what,run(exe,arguments,timeout_ms)};
    done->ok=done->result.started && !done->result.timed_out && done->result.code==0;
    const bool ok=done->ok;
    log_line(L"done: "+what+L": exit "+std::to_wstring(done->result.code)+(done->result.timed_out ? L" (timed out)" : L"")+L": "+last_line(done->result.out));
    if(!PostMessageW(g_window,msg_done,0,LPARAM(done))) delete done;
    return ok;
}
static std::wstring pwsh_file(wchar_t const* relative) { return L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "+quote(script(relative)); }
// setup fps=N shell=0|1 flyouts=0|1 banners=0|1 jumplists=0|1 dwm=0|1, sent by the Set up page once the three
// consents the taskbar glass needs are ticked. The builds come from the release folder's manifest, never from the
// command. As INSTALL.md's lines, in order, stopping at the first that fails: the folder unblocked, the shell glass
// build made readable by the shell hosts, startup.ps1 -Action install with the choices and this panel (a UAC prompt for
// the DWM part), then started.
static void act_setup(std::wstring const& arguments) {
    std::map<std::wstring,std::wstring> v;
    for(size_t start=0;start<arguments.size();) { auto end=arguments.find(L' ',start); if(end==std::wstring::npos) end=arguments.size(); const auto t=arguments.substr(start,end-start); start=end+1; const auto eq=t.find(L'='); if(eq!=std::wstring::npos) v[t.substr(0,eq)]=t.substr(eq+1); }
    auto flag=[&](wchar_t const* k){ return v[k]==L"1"; };
    const auto fps=v[L"fps"];
    if(fps!=L"30" && fps!=L"60" && fps!=L"120" && fps!=L"144" && fps!=L"240") { log_line(L"setup: refused: "+arguments); return; }
    if(g_pwsh.empty() || !g_package.found || g_state.consent) { log_line(L"setup: refused (no pwsh, no release folder, or set up already)"); return; }
    const bool shell=flag(L"shell") && !g_package.shell.empty(), dwm=flag(L"dwm") && !g_package.dwm.empty();
    std::wstring install=pwsh_file(L"mods\\liquid-glass-taskbar\\runtime\\startup.ps1")+L" -Action install -RuntimeDirectory "+quote(g_package.taskbar)
        +L" -FramesPerSecond "+fps+L" -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement";
    if(shell) install+=L" -ShellGlassDirectory "+quote(g_package.shell)+L" -AllowShellGlass"+(flag(L"flyouts") ? L" -AllowShellFlyouts" : L"")+(flag(L"banners") ? L" -AllowShellBanners" : L"")+(flag(L"jumplists") ? L" -AllowJumpLists" : L"");
    if(dwm) install+=L" -DwmDirectory "+quote(g_package.dwm)+L" -AllowDwmFakeGlass";
    install+=L" -PanelPath "+quote(own_exe())+L" -StateDirectory "+quote(g_state_dir);
    std::wstring root=g_root; std::wstring escaped; for(auto c:root) { escaped+=c; if(c==L'\'') escaped+=L'\''; }
    const auto unblock=L"-NoProfile -NonInteractive -Command \"Get-ChildItem -LiteralPath '"+escaped+L"' -Recurse -File | Unblock-File\"";
    const auto grant=pwsh_file(L"mods\\liquid-glass-start-menu\\runtime\\grant_access.ps1")+L" -Directory "+quote(g_package.shell);
    const auto start=pwsh_file(L"mods\\liquid-glass-taskbar\\runtime\\startup.ps1")+L" -Action launch -SettleSeconds 0 -StateDirectory "+quote(g_state_dir);
    log_line(L"setup: "+arguments);
    post_job([exe=g_pwsh,unblock,grant,install,start,shell]{
        if(!run_step(L"setup: unblock the folder",exe,unblock,120000)) return;
        if(shell && !run_step(L"setup: the shell glass build readable by the shell hosts",exe,grant,120000)) return;
        if(!run_step(L"setup: install",exe,install,600000)) return;
        run_step(L"setup: start",exe,start,240000);
    });
}
// remove: startup.ps1 -Action remove (the sign-in start, the Start menu entry, the DWM part with a UAC prompt), then
// always_on.ps1 -Action stop. If the removal fails (a declined prompt), nothing is stopped. Done, the panel says to sign
// out before deleting the folder, and quits.
static constexpr UINT msg_removed=WM_APP+8;
static void act_remove() {
    if(g_pwsh.empty() || g_removing) return;
    g_removing=true;
    const auto remove=pwsh_file(L"mods\\liquid-glass-taskbar\\runtime\\startup.ps1")+L" -Action remove -StateDirectory "+quote(g_state_dir);
    const auto stop=pwsh_file(L"mods\\liquid-glass-taskbar\\runtime\\always_on.ps1")+L" -Action stop -StateDirectory "+quote(g_state_dir);
    post_job([exe=g_pwsh,remove,stop]{
        if(!run_step(L"remove",exe,remove,600000)) { PostMessageW(g_window,msg_removed,0,0); return; }
        run_step(L"remove: stop the glass",exe,stop,600000);
        PostMessageW(g_window,msg_removed,1,0);
    });
}
static void act_open_file(std::wstring const& path) { if(exists(path)) ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL); }
static void act_retry() {
    if(!g_state.live) return;
    command_job(L"retry",g_state.session_host(),L"--command "+g_state.session+L" retry",15000);
}

// The state as text: the Status page's cards, and the report copied for an issue.
static std::wstring host_name(std::wstring const& key) {
    for(auto const& [k,v]:lg_text::host_names) if(key==k) return v;
    return key;
}
static std::vector<std::pair<std::wstring,std::wstring>> status_sections(State const& s) {
    namespace t=lg_text;
    std::vector<std::pair<std::wstring,std::wstring>> out;
    std::wstring glass=t::st_keeper+std::wstring(s.keeper_alive ? t::st_running : t::st_not_running)+t::st_phase+(s.phase.empty() ? std::wstring(t::st_none) : s.phase)
        +L", "+std::to_wstring(s.sessions)+t::st_sessions+std::to_wstring(s.early_ends)+t::st_early;
    if(!s.reason.empty()) glass+=L"\n"+std::wstring(t::st_last)+s.reason;
    if(!s.keeper_updated.empty()) glass+=L"\n"+std::wstring(t::st_since)+s.keeper_updated;
    glass+=L"\n"+std::wstring(t::st_build)+(s.runtime_dir.empty() ? s.consent_runtime_dir : s.runtime_dir);
    out.emplace_back(t::card_glass,glass);
    std::wstring session;
    if(s.live) {
        session=t::st_drawing+std::to_wstring(s.presents)+t::st_frames+std::to_wstring(s.fps_active)+t::st_fps_most+s.quality_active+(s.on_battery ? t::st_on_battery : L"")+L")";
        session+=L"\n"+std::wstring(t::st_backdrop)+(s.backdrop_still ? t::st_still : t::st_live)+t::st_asked+s.backdrop+L")";
        std::wstring why;
        if(s.display_virtual) why+=t::st_why_virtual; if(s.remote_session) why+=t::st_why_remote;
        if(s.screen_capture) why+=t::st_why_recording; if(s.fullscreen_app) why+=t::st_why_fullscreen;
        if(!why.empty()) { why.pop_back(); session+=L"\n"+std::wstring(t::st_still_because)+why; }
    } else session=t::st_no_session;
    out.emplace_back(t::card_session,session);
    std::wstring surfaces;
    for(unsigned f=0;f<lg_surfaces::family_count;++f) {
        const auto b=lg_surfaces::bit(f);
        surfaces+=std::wstring(f ? L"\n" : L"")+t::surface_names[f]+L": "+((s.surfaces_off&b) ? t::off_word : (s.surfaces_fake&b) ? t::mark_fake : t::on_word);
        if(s.faulted&b) surfaces+=std::wstring(L"; ")+t::mark_faulted; else if(s.refused&b) surfaces+=std::wstring(L"; ")+t::mark_refused;
    }
    out.emplace_back(t::card_surfaces,surfaces);
    std::wstring shell;
    for(size_t i=0;i<s.shell_hosts.size();++i) {
        shell+=(i ? L"\n" : L"")+host_name(s.shell_hosts[i].first)+L": "+s.shell_hosts[i].second;
        if(i<s.shell_last.size() && !s.shell_last[i].empty()) shell+=L" ("+s.shell_last[i]+L")";
    }
    out.emplace_back(t::card_shell,shell.empty() ? std::wstring(t::st_not_started) : shell);
    std::wstring dwm;
    if(!s.dwm_installed) dwm=t::st_not_installed;
    else dwm=std::wstring(t::st_dwm_switch)+(s.dwm_on ? t::on_word : t::off_word)+t::st_dwm_titles+(s.title_bars ? t::on_word : t::off_word)
        +L"\n"+t::st_dwm_in+(s.dwm_in ? t::yes_word : t::no_word)+(s.dwm_blind ? t::st_dwm_blind : L"")
        +(s.dwm_unpinned.empty() ? std::wstring() : t::st_dwm_unpinned+s.dwm_unpinned);
    out.emplace_back(t::card_dwm,dwm);
    out.emplace_back(t::card_sign_in,std::wstring(s.shortcut ? t::on_cap : t::off_cap)+(s.consent ? t::st_consent_saved+std::to_wstring(s.consent_fps)+t::st_fps : std::wstring(t::st_not_set_up)));
    return out;
}
static std::wstring status_report() {
    std::wstring text=std::wstring(lg_text::app)+lg_text::st_report+full_tip()+L"\n";
    for(auto const& [title,body]:status_sections(g_state)) text+=L"\n["+title+L"]\n"+body+L"\n";
    return text;
}
static void act_report() {
    const auto text=status_report();
    if(!OpenClipboard(g_window)) return;
    EmptyClipboard();
    const HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));
    if(memory) { memcpy(GlobalLock(memory),text.c_str(),(text.size()+1)*sizeof(wchar_t)); GlobalUnlock(memory); if(!SetClipboardData(CF_UNICODETEXT,memory)) GlobalFree(memory); }
    CloseClipboard(); log_line(L"status report copied ("+std::to_wstring(text.size())+L" characters)");
}

// What the window shows, copied under a lock for its own thread.
struct View { State state; std::vector<Profile> profiles; int pending{}; std::wstring last_failure, dwm_result, dwm_details; };
static std::mutex g_view_lock; static View g_view; static std::wstring g_last_failure;
static std::wstring g_dwm_result, g_dwm_details; // the last DWM change's words; style.ps1 dwm's report
// The window runs as a process of its own (lg_panel.exe --window), so the tray never loads XAML (P5). There its
// changes go to the tray's queue, and the tray sends back how many are pending and the last failure.
static bool g_window_process{}; static int g_remote_pending{}; static std::wstring g_remote_failure, g_remote_dwm;
static void notify_window();
static void open_window();
static void close_window();
static void publish_view() {
    { std::lock_guard lock(g_view_lock); g_view.state=g_state; g_view.profiles=g_profiles; g_view.pending=g_pending+g_remote_pending;
      g_view.last_failure=g_remote_failure.empty() ? g_last_failure : g_remote_failure;
      g_view.dwm_result=g_remote_dwm.empty() ? g_dwm_result : g_remote_dwm; g_view.dwm_details=g_dwm_details; }
    notify_window();
}
static void act_open() { open_window(); }

enum : UINT { id_open=1, id_pause, id_resume, id_sign_in, id_logs, id_quit, id_backdrop=20, id_profile=100 };
static void show_menu(POINT at) {
    const HMENU menu=CreatePopupMenu(), profiles=CreatePopupMenu(), backdrop=CreatePopupMenu();
    AppendMenuW(menu,MF_STRING,id_open,lg_text::menu_open); SetMenuDefaultItem(menu,id_open,FALSE);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    const bool running=g_state.keeper_alive;
    AppendMenuW(menu,MF_STRING|(g_state.consent ? 0 : MF_GRAYED),running ? id_pause : id_resume,running ? lg_text::menu_pause : lg_text::menu_resume);
    if(g_profiles.empty()) AppendMenuW(profiles,MF_STRING|MF_GRAYED,0,lg_text::menu_profiles_none);
    for(size_t i=0;i<g_profiles.size();++i) {
        const auto& p=g_profiles[i];
        AppendMenuW(profiles,MF_STRING|(p.active ? MF_CHECKED : 0),id_profile+UINT(i),(p.name+(p.modified ? lg_text::modified : L"")).c_str());
        if(p.builtin && i+1<g_profiles.size() && !g_profiles[i+1].builtin) AppendMenuW(profiles,MF_SEPARATOR,0,nullptr);
    }
    const bool can_style=g_state.consent && !g_state.session_host().empty();
    AppendMenuW(menu,MF_POPUP|(can_style ? 0 : MF_GRAYED),UINT_PTR(profiles),lg_text::menu_profiles);
    wchar_t const* modes[]{L"auto",L"live",L"still"}; wchar_t const* labels[]{lg_text::menu_backdrop_auto,lg_text::menu_backdrop_live,lg_text::menu_backdrop_still};
    for(UINT i=0;i<3;++i) AppendMenuW(backdrop,MF_STRING,id_backdrop+i,labels[i]);
    for(UINT i=0;i<3;++i) if(g_state.backdrop==modes[i]) CheckMenuRadioItem(backdrop,id_backdrop,id_backdrop+2,id_backdrop+i,MF_BYCOMMAND);
    AppendMenuW(menu,MF_POPUP|(can_style ? 0 : MF_GRAYED),UINT_PTR(backdrop),lg_text::menu_backdrop);
    AppendMenuW(menu,MF_STRING|(g_state.consent ? 0 : MF_GRAYED)|(g_state.shortcut ? MF_CHECKED : 0),id_sign_in,lg_text::menu_sign_in);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,id_logs,lg_text::menu_logs);
    AppendMenuW(menu,MF_STRING,id_quit,lg_text::menu_quit);
    SetForegroundWindow(g_window);
    const UINT id=UINT(TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY|(GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN),at.x,at.y,g_window,nullptr));
    const DWORD menu_error=id ? 0 : GetLastError();
    PostMessageW(g_window,WM_NULL,0,0);
    log_line(L"menu closed: item "+std::to_wstring(id)+(menu_error ? L", error "+std::to_wstring(menu_error) : std::wstring())+L"; foreground "+(GetForegroundWindow()==g_window ? L"ours" : L"another window"));
    std::vector<Profile> chosen_list=g_profiles;
    DestroyMenu(menu); // destroys the submenus too
    if(!id) return;

    if(g_pending>0 && id!=id_open && id!=id_logs && id!=id_quit) { balloon(lg_text::app,lg_text::busy); return; }
    switch(id) {
    case id_open: act_open(); break;
    case id_pause: act_pause(); break;
    case id_resume: act_resume(); break;
    case id_sign_in: act_sign_in(!g_state.shortcut); break;
    case id_logs: act_logs(); break;
    case id_quit: PostMessageW(g_window,WM_CLOSE,0,0); break;
    default:
        if(id>=id_backdrop && id<id_backdrop+3) act_backdrop(modes[id-id_backdrop]);
        else if(id>=id_profile && id-id_profile<chosen_list.size()) act_profile(chosen_list[id-id_profile].name);
    }
}
static POINT menu_point() {
    POINT p{}; GetCursorPos(&p); return p;
}

// ---- --do commands from a second start (and the gate)
static void do_command(std::wstring const& line) {
    log_line(L"do: "+line);
    const auto sp=line.find(L' '); const auto verb=line.substr(0,sp); const auto arg=sp==std::wstring::npos ? std::wstring() : line.substr(sp+1);
    // Removed (S7): its message's own loop still hands commands here; only quit is taken.
    if(g_removed && verb!=L"quit") { log_line(L"do: not taken: Liquid Glass is removed"); return; }
    if(verb==L"open") act_open();
    else if(verb==L"menu") show_menu(menu_point());
    else if(verb==L"pause") act_pause();
    else if(verb==L"resume") act_resume();
    else if(verb==L"profile" && !arg.empty()) act_profile(arg);
    else if(verb==L"backdrop" && (arg==L"auto" || arg==L"live" || arg==L"still")) act_backdrop(arg);
    else if(verb==L"signin" && (arg==L"on" || arg==L"off")) act_sign_in(arg==L"on");
    else if(verb==L"refresh") { refresh(); read_profiles(); }
    else if(verb==L"quit") PostMessageW(g_window,WM_CLOSE,0,0);
    // The window's (S4).
    else if(verb==L"close") close_window();
    else if(verb==L"surface") { const auto sp2=arg.find(L' '); if(sp2!=std::wstring::npos) act_surface(arg.substr(0,sp2),arg.substr(sp2+1)); }
    else if(verb==L"style") { const auto eq=arg.find(L'='); if(eq!=std::wstring::npos) act_style(arg.substr(0,eq),arg.substr(eq+1)); }
    else if(verb==L"look") act_look(arg);
    else if(verb==L"dwm") act_dwm(arg);
    else if(verb==L"setup") act_setup(arg);
    else if(verb==L"remove") act_remove();
    else if(verb==L"disclosure") act_open_file(g_root+L"\\DISCLOSURE.md");
    else if(verb==L"folder") act_open_file(g_root);
    else if(verb==L"profile-save" || verb==L"profile-delete") act_profile_verb(verb.substr(8),arg);
    else if(verb==L"profile-rename") { const auto sp2=arg.find(L' '); if(sp2!=std::wstring::npos) act_profile_verb(L"rename",arg.substr(0,sp2),arg.substr(sp2+1)); }
    else if(verb==L"retry") act_retry();
    else if(verb==L"logs") act_logs();
    else if(verb==L"dumps") act_dumps();
    else if(verb==L"report") act_report();
    else log_line(L"do: unknown command");
    publish_view();
}

// ---- watching the state folders
static void watch() {
    const HANDLE dir=CreateFileW(g_data.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(dir==INVALID_HANDLE_VALUE) { log_line(L"watch: the data folder could not be opened"); return; }
    alignas(DWORD) char buffer[16384];
    for(;;) {
        DWORD got=0;
        if(!ReadDirectoryChangesW(dir,buffer,sizeof(buffer),TRUE,FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_DIR_NAME,&got,nullptr,nullptr)) { Sleep(1000); continue; }
        bool relevant=got==0; // an overflow: read everything again
        for(auto* p=reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer);got;) {
            const std::wstring name(p->FileName,p->FileNameLength/sizeof(wchar_t));
            const bool json_file=name.size()>5 && name.ends_with(L".json");
            if(json_file || name==L"style.txt" || name==L"surfaces.txt" || name==L"profile.txt" || name==L"dwm.txt" || name.rfind(L"profiles\\",0)==0) relevant=true;
            if(!p->NextEntryOffset) break; p=reinterpret_cast<FILE_NOTIFY_INFORMATION*>(reinterpret_cast<char*>(p)+p->NextEntryOffset);
        }
        if(relevant) PostMessageW(g_window,msg_changed,0,0);
    }
}

static bool common_start(HINSTANCE instance,wchar_t const* class_name,std::wstring const& what);
static LRESULT CALLBACK window_proc(HWND window,UINT message,WPARAM w,LPARAM l);
#include "window.hpp"

static constexpr UINT_PTR timer_poll=1, timer_debounce=2, timer_startup_folder=3;
static LRESULT CALLBACK window_proc(HWND window,UINT message,WPARAM w,LPARAM l) {
    if(message==g_taskbar_created && g_taskbar_created) { log_line(L"the taskbar was made again (Explorer restarted)"); show_icon(true); return 0; }
    switch(message) {
    case msg_tray:
        switch(LOWORD(l)) {
        case NIN_SELECT: case NIN_KEYSELECT: act_open(); return 0;
        case WM_CONTEXTMENU: show_menu(POINT{GET_X_LPARAM(w),GET_Y_LPARAM(w)}); return 0;
        }
        return 0;
    case msg_changed: SetTimer(window,timer_debounce,300,nullptr); return 0;
    case msg_done: {
        std::unique_ptr<Done> done(reinterpret_cast<Done*>(l));
        const auto said=done->what+L": "+(done->result.timed_out ? L"no answer in time" : last_line(done->result.out));
        if(!done->ok) balloon(lg_text::failed_title,said);
        g_last_failure=done->ok ? std::wstring() : said;
        if(done->what.rfind(L"dwm ",0)==0) g_dwm_result=dwm_said(*done);
        refresh();
        // The profiles again: after a look change too (the active one is marked changed), once no other is waiting.
        if(done->what.rfind(L"profile",0)==0 || done->what==L"resume" || (done->what.rfind(L"look",0)==0 && !look_queued())) read_profiles();
        return 0;
    }
    case msg_profiles: { std::unique_ptr<std::vector<Profile>> list(reinterpret_cast<std::vector<Profile>*>(l)); if(!list->empty()) g_profiles=*list; publish_view(); return 0; }
    case WM_COPYDATA: {
        auto const* data=reinterpret_cast<COPYDATASTRUCT const*>(l);
        // Run after the sender has its answer: a menu or a dialog inside another process's sent message misbehaves.
        if(data && data->dwData==0x4C47 && data->cbData<=8192) { // a Look page's Revert holds every key
            auto* text=new std::wstring(static_cast<wchar_t const*>(data->lpData),data->cbData/sizeof(wchar_t));
            if(!PostMessageW(window,msg_do,0,LPARAM(text))) delete text;
        }
        return TRUE;
    }
    case msg_do: { std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(l)); do_command(*text); return 0; }
    case msg_pending: publish_view(); return 0;
    case msg_removed: {
        g_removing=false;
        if(!w) { refresh(); return 0; } // not removed: the failure is shown as any other
        g_removed=true; log_line(L"removed: the panel quits");
        close_window();
        NOTIFYICONDATAW nid{}; nid.cbSize=sizeof(nid); nid.hWnd=window; nid.uID=1; Shell_NotifyIconW(NIM_DELETE,&nid);
        MessageBoxW(nullptr,lg_text::removed_text,lg_text::removed_title,MB_OK|MB_ICONINFORMATION|MB_SETFOREGROUND|MB_TOPMOST);
        PostMessageW(window,WM_CLOSE,0,0); return 0;
    }
    case msg_dwm_details: {
        std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(l));
        while(!text->empty() && (text->back()==L'\n' || text->back()==L'\r' || text->back()==L' ')) text->pop_back();
        std::wstring clean; for(auto c:*text) if(c!=L'\r') clean+=c;
        g_dwm_details=clean; publish_view(); return 0;
    }
    case WM_TIMER:
        if(w==timer_debounce) { KillTimer(window,timer_debounce); const bool profiles_before=!g_profiles.empty(); refresh(); if(profiles_before) read_profiles(); }
        else if(w==timer_poll) refresh();
        else if(w==timer_startup_folder) { KillTimer(window,timer_startup_folder); refresh(); }
        return 0;
    case WM_SETTINGCHANGE:
        if(l && std::wstring_view(reinterpret_cast<wchar_t const*>(l))==L"ImmersiveColorSet") show_icon(false);
        return 0;
    case WM_DISPLAYCHANGE: case WM_DPICHANGED: show_icon(false); return 0;
    case WM_ENDSESSION: if(w) { NOTIFYICONDATAW nid{}; nid.cbSize=sizeof(nid); nid.hWnd=window; nid.uID=1; Shell_NotifyIconW(NIM_DELETE,&nid); } return 0;
    case WM_CLOSE: {
        NOTIFYICONDATAW nid{}; nid.cbSize=sizeof(nid); nid.hWnd=window; nid.uID=1; Shell_NotifyIconW(NIM_DELETE,&nid);
        log_line(L"quit (the glass runs on)"); DestroyWindow(window); return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window,message,w,l);
}

// The package root: the folder holding mods\liquid-glass-taskbar\runtime\startup.ps1, above the panel's own folder.
static std::wstring find_root() {
    wchar_t path[MAX_PATH]{}; GetModuleFileNameW(nullptr,path,MAX_PATH);
    std::wstring dir(path);
    for(int up=0;up<6;++up) {
        const auto at=dir.find_last_of(L'\\'); if(at==std::wstring::npos) break; dir.resize(at);
        if(exists(dir+L"\\mods\\liquid-glass-taskbar\\runtime\\startup.ps1")) return dir;
    }
    return {};
}

// What the tray and the window's process share: the paths, the log, the hidden window that the worker's results and
// commands come to (class: LiquidGlassPanel for the tray, LiquidGlassPanelWorker in the window's process), the worker
// and the watcher.
static bool common_start(HINSTANCE instance,wchar_t const* class_name,std::wstring const& what) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    wchar_t local[MAX_PATH]{}; GetEnvironmentVariableW(L"LOCALAPPDATA",local,MAX_PATH);
    g_data=std::wstring(local)+L"\\LiquidGlass"; g_state_dir=g_data+L"\\always-on"; CreateDirectoryW(g_data.c_str(),nullptr);
    g_log_path=g_data+L"\\panel-log.txt"; g_root=find_root(); g_pwsh=find_pwsh();
    log_line(L"===== "+what+L" (pid "+std::to_wstring(GetCurrentProcessId())+L"); root "+(g_root.empty() ? L"NOT FOUND" : g_root)+L"; pwsh "+(g_pwsh.empty() ? L"not found" : g_pwsh));
    read_package();
    g_taskbar_created=RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSEXW wc{}; wc.cbSize=sizeof(wc); wc.lpfnWndProc=window_proc; wc.hInstance=instance; wc.lpszClassName=class_name;
    RegisterClassExW(&wc);
    g_window=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,lg_text::app,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
    if(!g_window) { log_line(L"no window"); return false; }
    ChangeWindowMessageFilterEx(g_window,WM_COPYDATA,MSGFLT_ALLOW,nullptr);
    std::thread(worker).detach();
    std::thread(watch).detach();
    return true;
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    int argc=0; wchar_t** argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    std::wstring command, window_theme; bool sign_in=false, window_mode=false;
    for(int i=1;i<argc;++i) {
        const std::wstring_view a=argv[i];
        if(a==L"--do") { for(int j=i+1;j<argc;++j) { if(!command.empty()) command+=L' '; command+=argv[j]; } break; }
        if(a==L"--sign-in") sign_in=true;
        if(a==L"--window-theme" && i+1<argc) window_theme=argv[++i];
        if(a==L"--window") window_mode=true;
    }
    LocalFree(argv);
    if(window_theme==L"dark" || window_theme==L"light") lg_window::g_theme_option=window_theme;
    if(window_mode) return lg_window::process_main(instance);
    // One panel per user session: a second start passes its command (or "open") to the first.
    const HANDLE single=CreateMutexW(nullptr,TRUE,L"Local\\LiquidGlassPanel");
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        if(sign_in && command.empty()) return 0; // started again at sign-in or by Resume: the running one stays as it is
        const HWND first=FindWindowW(L"LiquidGlassPanel",nullptr);
        if(!first) return 3;
        const std::wstring text=command.empty() ? std::wstring(L"open") : command;
        COPYDATASTRUCT data{0x4C47,DWORD(text.size()*sizeof(wchar_t)),const_cast<wchar_t*>(text.c_str())};
        DWORD_PTR result=0; SendMessageTimeoutW(first,WM_COPYDATA,0,LPARAM(&data),SMTO_ABORTIFHUNG,5000,&result);
        return 0;
    }
    if(!command.empty()) return 2; // --do with no panel running
    if(!common_start(instance,L"LiquidGlassPanel",sign_in ? L"panel start at sign-in" : L"panel start")) return 1;
    if(sign_in) g_sign_in_until=GetTickCount64()+180000;
    g_state=read_state(); show_icon(true); read_profiles();
    SetTimer(g_window,timer_poll,5000,nullptr);
    if(!g_state.consent && !sign_in) { log_line(L"not set up: the window opens on its Set up page"); open_window(); } // D5
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    close_window();
    g_channel.reset();
    if(single) { ReleaseMutex(single); CloseHandle(single); }
    log_line(L"===== panel end");
    ExitProcess(0); // the worker and the watcher are blocked threads; nothing of theirs needs finishing
}
