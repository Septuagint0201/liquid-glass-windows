// M6 S4b: the backdrop helper, user side. It switches the system backdrop of the windows it is given to DWM's Acrylic
// (DWMWA_SYSTEMBACKDROP_TYPE 3, DWMSBT_TRANSIENTWINDOW), so that the adapter's fake glass (mode=fake) draws in place
// of Acrylic's pass, and puts each window's own type back when it stops. Right after a switch it signals the
// adapter's refresh event (Local\LiquidGlassDwm.Refresh), so that the adapter lists the window before DWM's first
// blur for it. The adapter must not call DwmSetWindowAttribute from inside DWM, so this runs as the signed-in user.
//
//   lg_backdrop_helper.exe [--class <name>]... [--title <exact title>] [--title-bars] [--rules <file>] [--seconds <n>] [--log <file>]
//   lg_backdrop_helper.exe stop
//
// --title-bars (2026-12-02, modeled on DWMBlurGlass): also every visible top-level window
// with a caption whose title bar DWM draws (backdrop type 0), not a tool window, not full screen, and not File
// Explorer's (the taskbar runtime has its own path), and Task Manager (it asks for Mica and leaves its title row to
// it). Each such window gets the properties LiquidGlass.TitleBar (the adapter takes it as a target) and
// LiquidGlass.FakeChrome (its mark: title rows the whole window, so no frosted stair, and the apps' theme, kept
// current), removed with its own type at the stop. Run elevated to reach elevated windows (Task Manager).
//
// A window is taken when it is a visible top-level window of one of the classes (and, with --title, has that exact
// title). Windows are found as they are shown or renamed (WinEvents, out of context) and by a scan every second,
// which also switches a window again if its app set its own type back. Windows of a higher integrity level (an
// elevated File Explorer) cannot be switched from here; that is logged.
// One helper per session (Local\LiquidGlassBackdropHelper.Instance); `stop` signals the running one, which puts
// every switched window's own type back and exits. --seconds stops it after that long (tests).
//
// M6 S6 (2026-12-02), rules and rollback, for the title bars and the rules' takes (not for --class, which tests use):
// - --rules <file> (%LOCALAPPDATA%\LiquidGlass\dwm-rules.txt, style.ps1 dwm rules): one rule a line, read again when
//   the file changes. "except exe=<name.exe>", "except class=<window class>", "except package=<family name>": such
//   windows are left out. "take exe=..." (or class=, package=): such an app's windows get the fake glass over their
//   whole backdrop whatever it asks for (Mica, Mica Alt, Acrylic or none), as title bars do. An except wins.
// - Left out: our own processes (session_host.exe, lg_*.exe), Bongo Cat (BongoCat.exe, a see-through overlay), windows
//   with a display affinity (protected content), full screen, on a monitor in HDR (until checked: S7), and everything
//   in a remote session. A window taken before and left out now (it went full screen, moved to an HDR monitor, a new
//   except, or made itself a tool or child window) gets its own type back at the next scan.
// - The adapter blind (its blind event set: DWM made Acrylic's pass before the adapter came in, so the fake glass cannot
//   draw, and a switched window would show Windows' own heavy Acrylic): every window given back, nothing taken, until
//   the event is reset.
// - The adapter gone (its refresh event missing at two scans in a row, after it was there: DWM restarted with the
//   adapter in, and the launcher refuses to attach again): every window gets its own type back and the helper
//   exits, so that no window is left on Windows' own (heavy) Acrylic.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00   // Windows 10's APIs (per-monitor DPI awareness v2)
#endif
#include <windows.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <appmodel.h>
#include <cstdio>
#include <cwchar>
#include <cstdarg>
#include <cstdint>
#include <vector>
#include <string>
#include "pins.hpp"

namespace {

constexpr int k_backdrop_type = 38;   // DWMWA_SYSTEMBACKDROP_TYPE
constexpr int k_acrylic = 3;          // DWMSBT_TRANSIENTWINDOW
const wchar_t* const k_instance = L"Local\\LiquidGlassBackdropHelper.Instance";
const wchar_t* const k_stop = L"Local\\LiquidGlassBackdropHelper.Stop";

std::vector<std::wstring> g_classes;
std::wstring g_title;
std::wstring g_log;
bool g_title_bars = false;
const wchar_t* const k_title_prop = L"LiquidGlass.TitleBar";
const wchar_t* const k_chrome_prop = L"LiquidGlass.FakeChrome";
struct Switched { HWND hwnd; int own; bool title_bar; };
std::vector<Switched> g_switched;
std::vector<HWND> g_refused;   // windows a switch failed for (not tried again)

void log_line(const wchar_t* fmt, ...) {
    if (g_log.empty()) return;
    wchar_t text[512];
    SYSTEMTIME t; GetLocalTime(&t);
    int n = swprintf(text, 512, L"%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt);
    int m = vswprintf(text + n, 512 - n - 2, fmt, a);
    va_end(a);
    if (m < 0) return;
    n += m; text[n++] = L'\r'; text[n++] = L'\n';
    char utf8[1024];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text, n, utf8, sizeof utf8, nullptr, nullptr);
    HANDLE f = CreateFileW(g_log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE || bytes <= 0) { if (f != INVALID_HANDLE_VALUE) CloseHandle(f); return; }
    DWORD w; WriteFile(f, utf8, static_cast<DWORD>(bytes), &w, nullptr);
    CloseHandle(f);
}

void signal_adapter() {
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, lg_dwm::k_refresh_event);
    if (!e) return;   // no adapter in, or one without the event
    SetEvent(e);
    CloseHandle(e);
}

bool apps_dark() {
    DWORD v = 1, n = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                        RRF_RT_REG_DWORD, nullptr, &v, &n) == ERROR_SUCCESS && v == 0;
}
// The mark of a title-bar window: title rows of 0xFFFE px (the whole window: no frosted stair), plus the theme.
HANDLE title_mark() { return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(0xFFFFu | (apps_dark() ? 0x10000u : 0u))); }

// ---- rules and what is left out (M6 S6) ------------------------------------------------------------------------

struct Rule { bool take; int kind; std::wstring value; };   // kind: 0 exe, 1 class, 2 package
std::vector<Rule> g_rules;
std::wstring g_rules_path;
unsigned long long g_rules_stamp = ~0ull;

// Read into a new list, which replaces the rules only once the whole file was read (code review D7, 2026-12-03): a
// file being saved, or not readable for a moment, kept nothing before. A missing file is no rules (removed on
// purpose); a file not read now keeps the rules in force and is tried again at the next scan. At most 256 rules.
constexpr std::size_t k_max_rules = 256;
void read_rules() {
    if (g_rules_path.empty()) return;
    WIN32_FILE_ATTRIBUTE_DATA a{}; unsigned long long stamp = 0;
    const bool exists = GetFileAttributesExW(g_rules_path.c_str(), GetFileExInfoStandard, &a) != 0;
    if (exists) stamp = ((static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime) ^ a.nFileSizeLow;
    else if (const DWORD e = GetLastError(); e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) return;
    if (stamp == g_rules_stamp) return;
    std::vector<Rule> rules;
    if (exists) {
        FILE* f = _wfopen(g_rules_path.c_str(), L"r, ccs=UTF-8");
        if (!f) return;
        wchar_t line[512];
        while (fgetws(line, 512, f)) {
            if (rules.size() >= k_max_rules) { log_line(L"rules: more than %zu; the rest left out", k_max_rules); break; }
            line[wcscspn(line, L"\r\n")] = 0;
            const wchar_t* s = line; while (*s == L' ' || *s == L'\t') ++s;
            if (!*s || *s == L'#') continue;
            Rule r{};
            if (!wcsncmp(s, L"except ", 7)) { r.take = false; s += 7; } else if (!wcsncmp(s, L"take ", 5)) { r.take = true; s += 5; }
            else { log_line(L"rules: line not understood: %ls", line); continue; }
            while (*s == L' ') ++s;
            if (!wcsncmp(s, L"exe=", 4)) { r.kind = 0; s += 4; } else if (!wcsncmp(s, L"class=", 6)) { r.kind = 1; s += 6; }
            else if (!wcsncmp(s, L"package=", 8)) { r.kind = 2; s += 8; } else { log_line(L"rules: line not understood: %ls", line); continue; }
            r.value = s; while (!r.value.empty() && (r.value.back() == L' ' || r.value.back() == L'\t')) r.value.pop_back();
            if (!r.value.empty()) rules.push_back(r);
        }
        const bool read_ok = !ferror(f);
        fclose(f);
        if (!read_ok) return;
    }
    g_rules.swap(rules); g_rules_stamp = stamp;
    std::size_t takes = 0; for (auto const& r : g_rules) takes += r.take;
    log_line(L"rules: %zu except, %zu take (%ls)", g_rules.size() - takes, takes, g_rules_path.c_str());
}

std::wstring exe_of(HWND h) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t path[MAX_PATH]; DWORD n = MAX_PATH; std::wstring leaf;
    if (QueryFullProcessImageNameW(p, 0, path, &n)) { const wchar_t* s = wcsrchr(path, L'\\'); leaf = s ? s + 1 : path; }
    CloseHandle(p);
    return leaf;
}

std::wstring package_of(HWND h) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t name[256]; UINT32 n = 256; std::wstring family;
    if (GetPackageFamilyName(p, &n, name) == ERROR_SUCCESS) family = name;
    CloseHandle(p);
    return family;
}

// The first rule of this kind (except or take) the window matches.
bool rule_matches(bool take, HWND h, const wchar_t* cls, const std::wstring& exe) {
    std::wstring package; bool package_read = false;
    for (auto const& r : g_rules) {
        if (r.take != take) continue;
        if (r.kind == 0 && !_wcsicmp(r.value.c_str(), exe.c_str())) return true;
        if (r.kind == 1 && !_wcsicmp(r.value.c_str(), cls)) return true;
        if (r.kind == 2) { if (!package_read) { package = package_of(h); package_read = true; } if (!package.empty() && !_wcsicmp(r.value.c_str(), package.c_str())) return true; }
    }
    return false;
}

// Monitors in HDR (advanced colour), read every 5 s: the fake glass is not checked there yet (S7).
std::vector<HMONITOR> g_hdr;
void read_hdr() {
    std::vector<HMONITOR> now;
    IDXGIFactory1* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f)))) {
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; SUCCEEDED(f->EnumAdapters1(i, &a)); ++i) {
            IDXGIOutput* o = nullptr;
            for (UINT j = 0; SUCCEEDED(a->EnumOutputs(j, &o)); ++j) {
                IDXGIOutput6* o6 = nullptr;
                if (SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&o6)))) {
                    DXGI_OUTPUT_DESC1 d{};
                    if (SUCCEEDED(o6->GetDesc1(&d)) && d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) now.push_back(d.Monitor);
                    o6->Release();
                }
                o->Release();
            }
            a->Release();
        }
        f->Release();
    }
    if (now != g_hdr) log_line(L"monitors in HDR: %zu (windows on them are left out)", now.size());
    g_hdr = now;
}

bool g_remote = false;   // a remote session: nothing is taken
bool g_blind = false;    // the adapter cannot draw the fake glass (its blind event): nothing is taken
bool g_adapter_seen = false; int g_adapter_missing = 0;
// No blind event while the adapter is in counts as blind (code review D8, 2026-12-03): the adapter makes it before it
// reports ready, so without it the helper cannot tell that the fake glass draws.
bool adapter_blind() {
    HANDLE e = OpenEventW(SYNCHRONIZE, FALSE, lg_dwm::k_blind_event);
    if (!e) return true;
    const bool set = WaitForSingleObject(e, 0) == WAIT_OBJECT_0;
    CloseHandle(e);
    return set;
}

// Why a window is left out of the title bars and the rules' takes, or nullptr.
const wchar_t* left_out(HWND h, const wchar_t* cls, const std::wstring& exe) {
    if (!g_adapter_seen) return L"the adapter not seen in DWM yet";
    if (g_remote) return L"a remote session";
    if (g_blind) return L"the adapter cannot draw (DWM made Acrylic's pass before it came in)";
    if (!_wcsicmp(exe.c_str(), L"session_host.exe") || !_wcsnicmp(exe.c_str(), L"lg_", 3)) return L"our own";
    if (!wcscmp(cls, L"CabinetWClass")) return L"File Explorer (the taskbar runtime's own path)";
    // Bongo Cat (Steam): a see-through overlay over the whole screen, never glass (2026-12-18, the owner's ask).
    if (!_wcsicmp(exe.c_str(), L"BongoCat.exe")) return L"Bongo Cat (a see-through overlay)";
    BOOL cloaked = FALSE; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked); if (cloaked) return L"cloaked";
    DWORD affinity = 0; if (GetWindowDisplayAffinity(h, &affinity) && affinity != WDA_NONE) return L"a display affinity (protected content)";
    // Full screen: not maximized (a maximized window covers the monitor too while the taskbar hides itself) and covering
    // its monitor (rectangles in physical pixels: the helper is per-monitor aware).
    const HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    RECT r{}; MONITORINFO mi{}; mi.cbSize = sizeof mi;
    if (!IsZoomed(h) && GetWindowRect(h, &r) && GetMonitorInfoW(mon, &mi) && r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top &&
        r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom) return L"full screen";
    for (HMONITOR m : g_hdr) if (m == mon) return L"on a monitor in HDR";
    if (rule_matches(false, h, cls, exe)) return L"an except rule";
    return nullptr;
}

// A window for the fake glass over its whole backdrop: one whose title bar DWM draws (--title-bars), or one a take rule
// names. `type`: its own backdrop type (noted at its switch, else its type now). `why`: set when it would be one but is
// left out, or was one and is no more.
bool title_bar_window(HWND h, const wchar_t* cls, int type, const wchar_t** why) {
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE), ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    const bool marked = GetPropW(h, k_title_prop) != nullptr;   // ours already
    // A window taken while it had a caption that has since made itself a tool or child window is given back
    // (2026-12-18: Bongo Cat's Unity window is made with a caption, taken, then turned into a see-through tool popup
    // over the whole screen; this return set no reason, so it kept the fake glass behind it for good).
    if ((style & WS_CHILD) || (ex & WS_EX_TOOLWINDOW)) { if (marked) *why = L"a tool or child window now"; return false; }
    const std::wstring exe = exe_of(h);
    // A take is for an app's framed windows (caption or sizing border), not its popups.
    const bool take = !g_rules.empty() && ((style & WS_CAPTION) == WS_CAPTION || (style & WS_THICKFRAME)) && rule_matches(true, h, cls, exe);
    bool title_bar = false;
    if (g_title_bars && (style & WS_CAPTION) == WS_CAPTION) {
        if (type == 0) title_bar = true;                   // DWMSBT_AUTO: the title bar is DWM's, with no backdrop asked for
        else title_bar = type == 2 && !wcscmp(cls, L"TaskManagerWindow");   // Task Manager's Mica, under its own title row
    }
    if (!take && !title_bar) { if (marked) *why = L"no title bar of DWM's and no take rule"; return false; }
    if (const wchar_t* reason = left_out(h, cls, exe)) { *why = reason; return false; }
    return true;
}

bool wanted(HWND h, int type, bool& title_bar, const wchar_t** why = nullptr) {
    title_bar = false;
    const wchar_t* unused = nullptr; if (!why) why = &unused;
    if (!IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != h) return false;
    wchar_t cls[128];
    if (!GetClassNameW(h, cls, 128)) return false;
    bool match = false;
    for (auto const& c : g_classes) if (c == L"*" || c == cls) { match = true; break; }
    if (match && !g_title.empty()) { wchar_t title[256] = L""; GetWindowTextW(h, title, 256); match = g_title == title; }
    if (match) return true;
    int own = type;   // a switched window's own type, noted at its switch (its type now is Acrylic)
    for (auto const& s : g_switched) if (s.hwnd == h) { own = s.own; break; }
    title_bar = title_bar_window(h, cls, own, why);
    return title_bar;
}

Switched* find(HWND h) {
    for (auto& s : g_switched) if (s.hwnd == h) return &s;
    return nullptr;
}
bool refused(HWND h) {
    for (HWND r : g_refused) if (r == h) return true;
    return false;
}

// Switches h to Acrylic if it is wanted and not Acrylic already; notes its own type the first time.
void take(HWND h) {
    if (refused(h)) return;
    int type = 0;
    if (FAILED(DwmGetWindowAttribute(h, k_backdrop_type, &type, sizeof type))) return;
    bool title_bar = false;
    if (!wanted(h, type, title_bar)) return;
    if (title_bar) {   // marked first, so the adapter lists it as a target before DWM's first Acrylic pass for it
        SetPropW(h, k_title_prop, reinterpret_cast<HANDLE>(1));
        SetPropW(h, k_chrome_prop, title_mark());
    }
    if (type == k_acrylic) {
        // An app on Acrylic already (asked for itself): noted, so that its marks go at the stop.
        if (title_bar && !find(h)) { g_switched.push_back({h, k_acrylic, true}); signal_adapter(); log_line(L"0x%08llX: Acrylic already; marked", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(h))); }
        return;
    }
    Switched* s = find(h);
    int v = k_acrylic;
    HRESULT hr = DwmSetWindowAttribute(h, k_backdrop_type, &v, sizeof v);
    if (FAILED(hr)) {
        log_line(L"0x%08llX: switch refused (0x%08lX); not tried again", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(h)), hr);
        if (title_bar) { RemovePropW(h, k_title_prop); RemovePropW(h, k_chrome_prop); }
        g_refused.push_back(h);
        return;
    }
    signal_adapter();
    if (s) log_line(L"0x%08llX: its type had become %d; Acrylic again", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(h)), type);
    else {
        g_switched.push_back({h, type, title_bar});
        wchar_t cls[128] = L""; GetClassNameW(h, cls, 128);
        log_line(L"0x%08llX %ls: type %d -> Acrylic%ls", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(h)), cls, type, title_bar ? L" (title bar)" : L"");
    }
}
// The theme of the title-bar windows' marks, kept current (read at each scan).
void remark() {
    HANDLE m = title_mark();
    for (auto const& s : g_switched) if (s.title_bar && IsWindow(s.hwnd) && GetPropW(s.hwnd, k_chrome_prop) != m) SetPropW(s.hwnd, k_chrome_prop, m);
}

BOOL CALLBACK scan_one(HWND h, LPARAM) { take(h); return TRUE; }

// A switched window's own type back, and its marks removed. False when Windows refused the type.
bool give_back(Switched const& s, const wchar_t* why) {
    if (s.title_bar) { RemovePropW(s.hwnd, k_title_prop); RemovePropW(s.hwnd, k_chrome_prop); }
    int v = s.own;
    HRESULT hr = DwmSetWindowAttribute(s.hwnd, k_backdrop_type, &v, sizeof v);
    log_line(L"0x%08llX: own type %d back (0x%08lX)%ls%ls", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(s.hwnd)), s.own, hr,
             why ? L": " : L"", why ? why : L"");
    return SUCCEEDED(hr);
}

// The adapter's refresh event, seen at a scan: false twice in a row after it was seen means the adapter left DWM.
// Until it is first seen no window is taken (left_out), and a helper that has not seen it within 30 s stops (code
// review D8, 2026-12-03: before, an adapter never seen counted as there, and windows went to Windows' own Acrylic).
ULONGLONG g_started_at = 0;
bool adapter_there() {
    HANDLE e = OpenEventW(SYNCHRONIZE, FALSE, lg_dwm::k_refresh_event);
    if (e) {
        CloseHandle(e);
        if (!g_adapter_seen) log_line(L"the adapter is in DWM (its refresh event seen)");
        g_adapter_seen = true; g_adapter_missing = 0; return true;
    }
    if (!g_adapter_seen) return GetTickCount64() - g_started_at < 30000;
    ++g_adapter_missing;
    return g_adapter_missing < 2;
}

// One scan: false when the adapter has left DWM (the caller gives everything back and stops).
bool scan(bool hdr_due) {
    if (!adapter_there()) return false;
    const bool remote = GetSystemMetrics(SM_REMOTESESSION) != 0;
    if (remote != g_remote) { g_remote = remote; log_line(remote ? L"a remote session: windows given back, nothing taken" : L"the console again: windows taken again"); }
    // Both events go with DWM. While the refresh event is missing (one scan of grace before "left DWM"), the blind
    // event's absence says nothing: the state stays as it was (seen in the VM, 2026-12-03: DWM killed, and the
    // helper first logged the adapter as blind, a scan before it logged that the adapter had left).
    const bool blind = g_adapter_missing ? g_blind : adapter_blind();
    if (blind != g_blind) { g_blind = blind; log_line(blind ? L"the adapter is blind (DWM made Acrylic's pass before it came in): windows given back until DWM restarts" : L"the adapter draws again: windows taken again"); }
    read_rules();
    if (hdr_due) read_hdr();
    // Forget windows that are gone (a handle may be reused); give back those now left out.
    for (std::size_t i = 0; i < g_switched.size();) {
        Switched const& s = g_switched[i];
        if (!IsWindow(s.hwnd)) { g_switched.erase(g_switched.begin() + i); continue; }
        int type = 0; bool title_bar = false; const wchar_t* why = nullptr;
        if (s.title_bar && SUCCEEDED(DwmGetWindowAttribute(s.hwnd, k_backdrop_type, &type, sizeof type)) && !wanted(s.hwnd, type, title_bar, &why) && why) {
            give_back(s, why); g_switched.erase(g_switched.begin() + i); continue;
        }
        ++i;
    }
    for (std::size_t i = 0; i < g_refused.size();) if (!IsWindow(g_refused[i])) g_refused.erase(g_refused.begin() + i); else ++i;
    EnumWindows(scan_one, 0);
    remark();
    return true;
}

void CALLBACK on_event(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG child, DWORD, DWORD) {
    if (h && object == OBJID_WINDOW && child == CHILDID_SELF) take(h);
}

// The stop line says how many windows Windows refused (code review D6, 2026-12-03); the launcher points there.
std::size_t g_given = 0, g_not_given = 0;
void restore_all() {
    for (auto const& s : g_switched) if (IsWindow(s.hwnd)) { if (give_back(s, nullptr)) ++g_given; else ++g_not_given; }
    g_switched.clear();
    signal_adapter();
}

int run(DWORD seconds) {
    HANDLE instance = CreateMutexW(nullptr, TRUE, k_instance);
    if (!instance || GetLastError() == ERROR_ALREADY_EXISTS) { log_line(L"a helper runs already"); return 3; }
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, k_stop);
    if (!stop) return 2;
    g_started_at = GetTickCount64();
    log_line(L"helper started: %zu class(es)%ls%ls%ls%ls", g_classes.size(), g_title.empty() ? L"" : L", title ", g_title.c_str(),
             g_title_bars ? L", title bars" : L"", g_rules_path.empty() ? L"" : L", rules");
    HWINEVENTHOOK shown = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, on_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    HWINEVENTHOOK named = g_title.empty() ? nullptr
        : SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, on_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    bool gone = !scan(true);
    ULONGLONG start = GetTickCount64(), last_scan = start, last_hdr = start;
    while (!gone) {
        DWORD w = MsgWaitForMultipleObjects(1, &stop, FALSE, 250, QS_ALLINPUT);
        if (w == WAIT_OBJECT_0) break;
        MSG m;
        bool quit = false;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) quit = true; DispatchMessageW(&m); }
        if (quit) break;
        ULONGLONG now = GetTickCount64();
        if (now - last_scan >= 1000) {
            const bool hdr_due = now - last_hdr >= 5000; if (hdr_due) last_hdr = now;
            gone = !scan(hdr_due); last_scan = now;
        }
        if (seconds && now - start >= seconds * 1000ull) break;
    }
    if (shown) UnhookWinEvent(shown);
    if (named) UnhookWinEvent(named);
    if (gone) log_line(g_adapter_seen ? L"the adapter left DWM (its refresh event gone): every window's own type back"
                                      : L"the adapter was not seen in DWM within 30 s: nothing taken");
    restore_all();
    log_line(L"helper stopped: %zu window(s) given back their own type, %zu refused by Windows", g_given, g_not_given);
    CloseHandle(stop);
    ReleaseMutex(instance); CloseHandle(instance);
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 2;
    // Windows' and monitors' rectangles in physical pixels (the full-screen test, M6 S6).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc == 2 && !wcscmp(argv[1], L"stop")) {
        HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, k_stop);
        if (!e) return 1;   // none running
        SetEvent(e); CloseHandle(e);
        return 0;
    }
    DWORD seconds = 0;
    for (int i = 1; i < argc; i += 2) {
        if (!wcscmp(argv[i], L"--title-bars")) { g_title_bars = true; --i; continue; }   // a switch, no value
        if (i + 1 >= argc) return 2;
        if (!wcscmp(argv[i], L"--class")) g_classes.emplace_back(argv[i + 1]);
        else if (!wcscmp(argv[i], L"--title")) g_title = argv[i + 1];
        else if (!wcscmp(argv[i], L"--seconds")) seconds = static_cast<DWORD>(_wtoi(argv[i + 1]));
        else if (!wcscmp(argv[i], L"--log")) g_log = argv[i + 1];
        else if (!wcscmp(argv[i], L"--rules")) g_rules_path = argv[i + 1];
        else return 2;
    }
    LocalFree(argv);
    if (g_classes.empty() && !g_title_bars && g_rules_path.empty()) return 2;
    return run(seconds);
}
