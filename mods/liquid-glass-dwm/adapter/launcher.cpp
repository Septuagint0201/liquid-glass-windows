// M6 S3: the DWM adapter's launcher. Run it elevated in the session whose DWM it serves. In VMs the test tools
// can run it. It never restarts DWM. After DWM restarts with the adapter in, it refuses to attach
// until `clear-crash`; after two such restarts it refuses for good (the state file must be removed by hand).
//
//   lg_dwm_launcher attach <adapter.dll>   load the adapter into this session's dwm.exe
//   lg_dwm_launcher detach                 ask the adapter to unload itself, and wait for it
//   lg_dwm_launcher status                 DWM, the adapter and the state
//   lg_dwm_launcher clear-crash            allow attaching again after one DWM restart
//   lg_dwm_launcher stop-helper            stop the backdrop helper (title bars); detach does it first too
//   lg_dwm_launcher set blur=4 frost=15    the fake glass's look (M6 S6), read again by the adapter at once
// Refuses to attach in a remote session (M6 S6). Exit codes: 0 done, 1 refused, 2 error.
#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>
#include <tlhelp32.h>
#include <winevt.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include "pins_table.hpp"
#include "dwm_exit.hpp"

namespace {

std::wstring data(const wchar_t* leaf) { return std::wstring(lg_dwm::k_data_dir) + L"\\" + leaf; }

struct State {
    DWORD attached_pid = 0;      // DWM's pid at the last attach that was not detached
    DWORD crashes = 0;           // DWM restarts seen with the adapter in
    bool crash_pending = false;  // refuse until clear-crash
    std::wstring dll;            // the copy loaded at the last attach
    // Where that DWM ran (2026-12-02): a DWM that ended with its session (a sign-out) or with Windows is no crash.
    // Before, sign-outs were counted as DWM restarts with the adapter in. 0: not recorded (older state).
    DWORD attached_session = 0;
    unsigned long long attached_boot = 0;   // Windows' boot time, in seconds since 1601 (UTC)
    // When the adapter went in (0.3.1, 2026-12-20), as a FILETIME (UTC): the DWM exit recorded after it is that DWM's.
    unsigned long long attached_at = 0;
};

unsigned long long boot_time() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    const unsigned long long now = ((static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000000ULL;
    return now - GetTickCount64() / 1000;   // GetTickCount64 counts time asleep, so this holds over sleep
}

// False only when state.txt exists but cannot be read (code review D5, 2026-12-03): an unreadable record is not a fresh
// install, or a recorded DWM crash would be forgotten. A missing file is a fresh install.
bool g_state_readable = true;
State read_state() {
    State s;
    FILE* f = _wfopen(data(L"state.txt").c_str(), L"r, ccs=UTF-8");
    if (!f) { const DWORD e = GetFileAttributesW(data(L"state.txt").c_str()) == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_ACCESS_DENIED;
              g_state_readable = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND; return s; }
    g_state_readable = true;
    wchar_t line[1024];
    while (fgetws(line, 1024, f)) {
        line[wcscspn(line, L"\r\n")] = 0;
        wchar_t* eq = wcschr(line, L'=');
        if (!eq) continue;
        *eq = 0; const wchar_t* v = eq + 1;
        if (!wcscmp(line, L"attached_pid")) s.attached_pid = wcstoul(v, nullptr, 10);
        else if (!wcscmp(line, L"crashes")) s.crashes = wcstoul(v, nullptr, 10);
        else if (!wcscmp(line, L"crash_pending")) s.crash_pending = *v == L'1';
        else if (!wcscmp(line, L"dll")) s.dll = v;
        else if (!wcscmp(line, L"attached_session")) s.attached_session = wcstoul(v, nullptr, 10);
        else if (!wcscmp(line, L"attached_boot")) s.attached_boot = wcstoull(v, nullptr, 10);
        else if (!wcscmp(line, L"attached_at")) s.attached_at = wcstoull(v, nullptr, 10);
    }
    fclose(f);
    return s;
}

// Every write is checked (code review D5): a record that was not written must stop the command that needed it.
bool write_state(const State& s) {
    std::wstring tmp = data(L"state.txt.tmp");
    FILE* f = _wfopen(tmp.c_str(), L"w, ccs=UTF-8");
    if (!f) return false;
    const int n = fwprintf(f, L"attached_pid=%lu\ncrashes=%lu\ncrash_pending=%d\ndll=%ls\nattached_session=%lu\nattached_boot=%llu\nattached_at=%llu\n", s.attached_pid, s.crashes,
                           s.crash_pending ? 1 : 0, s.dll.c_str(), s.attached_session, s.attached_boot, s.attached_at);
    const bool written = n > 0 && fflush(f) == 0;
    if (fclose(f) != 0 || !written) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), data(L"state.txt").c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

// Each line also goes to launcher-log.txt (M6 S6, 2026-12-02): style.ps1 starts the launcher elevated in a hidden window,
// where its output is lost; a detach that failed there could not be explained. Kept under 256 KB (one .old).
std::wstring g_command;
void log_say(const wchar_t* text) {
    static bool started = false;
    const std::wstring path = data(L"launcher-log.txt");
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!started && GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 256 * 1024)
        MoveFileExW(path.c_str(), data(L"launcher-log.txt.old").c_str(), MOVEFILE_REPLACE_EXISTING);
    FILE* f = _wfopen(path.c_str(), L"a, ccs=UTF-8");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    if (!started) { fwprintf(f, L"%04u-%02u-%02u %02u:%02u:%02u.%03u pid %lu: %ls\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentProcessId(), g_command.c_str()); started = true; }
    fwprintf(f, L"  %02u:%02u:%02u.%03u %ls\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, text);
    fclose(f);
}

void say(const wchar_t* fmt, ...) {
    wchar_t text[1024];
    va_list a; va_start(a, fmt); vswprintf(text, 1024, fmt, a); va_end(a);
    fputws(text, stdout); fputwc(L'\n', stdout); fflush(stdout);
    log_say(text);
}

bool make_dir(const std::wstring& path, const wchar_t* sddl) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return false;
    BOOL ok = CreateDirectoryW(path.c_str(), &sa) || GetLastError() == ERROR_ALREADY_EXISTS;
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

// Whether a folder the launcher already found is safe to trust (code review D1, 2026-12-03). A standard user may make
// folders under ProgramData, so C:\ProgramData\LiquidGlass\dwm could exist before the first install with that user's
// rights, and the adapter copy DWM loads could then be swapped after its hash was checked. Trusted only if it is no
// reparse point, its owner is Administrators or SYSTEM, and no other account may write into it, delete in it, change
// its permissions or take it. strict: no other account may add files either (the parent may let Users add, as
// ProgramData does). writer: one more SID allowed `writer_mask` (DWM's Window Manager group writes the log in dwm\).
bool sid_is(PSID sid, const wchar_t* text) {
    PSID want = nullptr; if (!ConvertStringSidToSidW(text, &want)) return false;
    const bool same = EqualSid(sid, want) != 0; LocalFree(want); return same;
}
bool safe_dir(const std::wstring& path, bool strict, const wchar_t* writer, DWORD writer_mask, std::wstring& why) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) { why = L"not a folder"; return false; }
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) { why = L"a reparse point (a link to another place)"; return false; }
    PSID owner = nullptr; PACL dacl = nullptr; PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &dacl, nullptr, &sd) != ERROR_SUCCESS) {
        why = L"its permissions not read"; return false;
    }
    bool ok = owner && (sid_is(owner, L"S-1-5-32-544") || sid_is(owner, L"S-1-5-18"));
    if (!ok) why = L"not owned by Administrators or SYSTEM";
    if (ok && !dacl) { ok = false; why = L"no permissions set (everyone has full access)"; }
    // Rights that change the folder or what it holds; strict adds the right to add files and folders.
    const DWORD changes = DELETE | WRITE_DAC | WRITE_OWNER | FILE_DELETE_CHILD | GENERIC_WRITE | GENERIC_ALL | (strict ? (FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES) : 0);
    for (DWORD i = 0; ok && i < dacl->AceCount; ++i) {
        ACE_HEADER* ace = nullptr;
        if (!GetAce(dacl, i, reinterpret_cast<void**>(&ace))) { ok = false; why = L"its permissions not read"; break; }
        if (ace->AceType != ACCESS_ALLOWED_ACE_TYPE || (ace->AceFlags & INHERIT_ONLY_ACE)) continue;   // denials and inherit-only grants
        auto* allowed = reinterpret_cast<ACCESS_ALLOWED_ACE*>(ace);
        PSID sid = &allowed->SidStart;
        if (sid_is(sid, L"S-1-5-18") || sid_is(sid, L"S-1-5-32-544")) continue;
        DWORD mask = allowed->Mask;
        if (writer && sid_is(sid, writer)) mask &= ~writer_mask;
        if (mask & changes) { ok = false; why = L"another account may change it"; }
    }
    LocalFree(sd);
    return ok;
}

bool setup_dirs() {
    const std::wstring parent = L"C:\\ProgramData\\LiquidGlass";
    make_dir(parent, L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FRFX;;;BU)");
    // DWM's accounts (the Window Manager group) may write the log here, and only read the adapter copies.
    if (!make_dir(lg_dwm::k_data_dir, L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;S-1-5-90-0)") ||
        !make_dir(data(L"bin"), L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FRFX;;;S-1-5-90-0)")) return false;
    std::wstring why;
    struct { std::wstring path; bool strict; const wchar_t* writer; DWORD mask; } const dirs[] = {
        {parent, false, nullptr, 0}, {lg_dwm::k_data_dir, true, L"S-1-5-90-0", 0x1301bf}, {data(L"bin"), true, nullptr, 0}};
    for (auto const& d : dirs)
        if (!safe_dir(d.path, d.strict, d.writer, d.mask, why)) {
            fwprintf(stdout, L"error: %ls is not safe to use (%ls); delete it as an administrator and run again\n", d.path.c_str(), why.c_str());
            SetLastError(ERROR_ACCESS_DENIED); return false;
        }
    return true;
}

std::string sha256_file(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    BCRYPT_ALG_HANDLE alg{}; BCRYPT_HASH_HANDLE h{};
    std::string out;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<unsigned char> buf(1 << 16); DWORD n = 0; bool ok = true;
        while (ReadFile(f, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr) && n)
            if (BCryptHashData(h, buf.data(), n, 0) != 0) { ok = false; break; }
        unsigned char digest[32];
        if (ok && BCryptFinishHash(h, digest, 32, 0) == 0) {
            char hex[65];
            for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02X", digest[i]);
            out = hex;
        }
    }
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return out;
}

const wchar_t* disk_pin(const wchar_t* module) {
#if LG_PIN_TEST == 1
    // M6 S6's test switch (build.ps1 -PinTest disk): udwm.dll on disk is taken as changed, as after a Windows update.
    if (!_wcsicmp(module, L"udwm.dll")) return nullptr;
#endif
    wchar_t path[MAX_PATH]; GetSystemDirectoryW(path, MAX_PATH);
    std::string hash = sha256_file(std::wstring(path) + L"\\" + module);
    for (auto const& pin : lg_dwm::k_pins)
        if (!_wcsicmp(pin.module, module) && hash == pin.sha256) return pin.build;
    return nullptr;
}

DWORD find_dwm(DWORD session) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) { say(L"(no process snapshot: error %lu)", GetLastError()); return 0; }
    PROCESSENTRY32W e{}; e.dwSize = sizeof e; DWORD found = 0;
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (_wcsicmp(e.szExeFile, L"dwm.exe")) continue;
        DWORD s = 0;
        if (!ProcessIdToSessionId(e.th32ProcessID, &s)) { say(L"(dwm %lu: its session not read, error %lu)", e.th32ProcessID, GetLastError()); continue; }
        if (s == session) { found = e.th32ProcessID; break; }
    }
    CloseHandle(snap);
    return found;
}

// What a recorded pid is now (M6 S6, 2026-12-02: a pid that could not be opened was taken as a DWM that had ended, and a
// detach started from style.ps1 counted a restart that never happened, while the adapter stayed in DWM).
enum class Proc { gone, dwm, other, unknown };
Proc process_state(DWORD pid) {
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) { const DWORD e = GetLastError(); if (e == ERROR_INVALID_PARAMETER) return Proc::gone; say(L"(process %lu not opened: error %lu)", pid, e); return Proc::unknown; }
    DWORD code = 0; const bool alive = GetExitCodeProcess(p, &code) && code == STILL_ACTIVE;
    wchar_t path[MAX_PATH]; DWORD n = MAX_PATH; const bool named = QueryFullProcessImageNameW(p, 0, path, &n) != 0;
    CloseHandle(p);
    if (!alive) return Proc::gone;
    if (!named) return Proc::unknown;
    const wchar_t* leaf = wcsrchr(path, L'\\');
    return leaf && !_wcsicmp(leaf + 1, L"dwm.exe") ? Proc::dwm : Proc::other;
}

// The adapter's module in the process: 1 loaded (any copy named lg_dwm_adapter*.dll), 0 not, -1 not known (the module
// snapshot failed: it can fail while the process loads or unloads modules, so it is tried again for up to 1 s).
int adapter_loaded(DWORD pid, std::wstring* path = nullptr) {
    HANDLE snap = INVALID_HANDLE_VALUE; DWORD error = 0;
    for (int i = 0; i < 50 && snap == INVALID_HANDLE_VALUE; ++i) {
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snap == INVALID_HANDLE_VALUE) { error = GetLastError(); Sleep(20); }
    }
    if (snap == INVALID_HANDLE_VALUE) { say(L"(dwm %lu: its modules not read, error %lu)", pid, error); return -1; }
    MODULEENTRY32W m{}; m.dwSize = sizeof m; int found = 0;
    for (BOOL ok = Module32FirstW(snap, &m); ok; ok = Module32NextW(snap, &m))
        if (!_wcsnicmp(m.szModule, L"lg_dwm_adapter", 14)) { found = 1; if (path) *path = m.szExePath; break; }
    CloseHandle(snap);
    return found;
}

// Another DWM mod loaded in DWM (observed 2026-11-30): DWMBlurGlass's DWMBlurGlassExt.dll hooks
// udwm.dll and dwmcore.dll as the adapter does). The two must never be in DWM together: the launcher refuses.
const wchar_t* foreign_mod(DWORD pid) {
    static const wchar_t* const k_known[] = { L"DWMBlurGlassExt.dll" };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    if (snap == INVALID_HANDLE_VALUE) return nullptr;
    MODULEENTRY32W m{}; m.dwSize = sizeof m; const wchar_t* found = nullptr;
    for (BOOL ok = Module32FirstW(snap, &m); ok && !found; ok = Module32NextW(snap, &m))
        for (auto k : k_known) if (!_wcsicmp(m.szModule, k)) { found = k; break; }
    CloseHandle(snap);
    return found;
}

bool enable_debug_privilege() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    TOKEN_PRIVILEGES tp{1, {{{0, 0}, SE_PRIVILEGE_ENABLED}}};
    bool ok = LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &tp.Privileges[0].Luid) &&
              AdjustTokenPrivileges(token, FALSE, &tp, sizeof tp, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(token);
    return ok;
}

bool elevated() {
    HANDLE token; TOKEN_ELEVATION e{}; DWORD n = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

long long log_size() {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(lg_dwm::k_adapter_log, GetFileExInfoStandard, &a)) return 0;
    return (static_cast<long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

std::string log_since(long long offset) {
    HANDLE f = CreateFileW(lg_dwm::k_adapter_log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{}; GetFileSizeEx(f, &size);
    LARGE_INTEGER at; at.QuadPart = size.QuadPart < offset ? 0 : offset;   // rotated since (the adapter's rotate_log)
    SetFilePointerEx(f, at, nullptr, FILE_BEGIN);
    std::string s; char buf[4096]; DWORD n;
    while (ReadFile(f, buf, sizeof buf, &n, nullptr) && n) s.append(buf, n);
    CloseHandle(f);
    return s;
}

unsigned long long now_filetime() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    return (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

// The Application log's events of one provider (and event id, if not 0) since a FILETIME, each as its XML; at most
// `limit`, oldest first. Empty when the log cannot be read.
std::vector<std::wstring> events_since(const wchar_t* provider, unsigned id, unsigned long long since, unsigned limit) {
    std::vector<std::wstring> out;
    FILETIME ft{static_cast<DWORD>(since), static_cast<DWORD>(since >> 32)}; SYSTEMTIME st{};
    if (!FileTimeToSystemTime(&ft, &st)) return out;
    wchar_t query[320];
    swprintf(query, 320, L"*[System[Provider[@Name='%ls']%ls%ls and TimeCreated[@SystemTime>='%04u-%02u-%02uT%02u:%02u:%02u.%03uZ']]]",
             provider, id ? L" and EventID=" : L"", id ? std::to_wstring(id).c_str() : L"",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    EVT_HANDLE q = EvtQuery(nullptr, L"Application", query, EvtQueryChannelPath | EvtQueryForwardDirection);
    if (!q) return out;
    while (out.size() < limit) {
        EVT_HANDLE ev = nullptr; DWORD got = 0;
        if (!EvtNext(q, 1, &ev, 2000, 0, &got) || !got) break;
        DWORD used = 0, count = 0;
        EvtRender(nullptr, ev, EvtRenderEventXml, 0, nullptr, &used, &count);
        std::wstring xml(used / sizeof(wchar_t) + 1, L'\0');
        if (EvtRender(nullptr, ev, EvtRenderEventXml, static_cast<DWORD>(xml.size() * sizeof(wchar_t)), xml.data(), &used, &count))
            out.push_back(xml.c_str());
        EvtClose(ev);
    }
    EvtClose(q);
    return out;
}

// Why the DWM the adapter was in ended (0.3.1, dwm_exit.hpp): the first Dwminit exit recorded after the attach, and
// whether an application error since then names the adapter in dwm.exe.
struct DwmExit { bool recorded = false; std::uint32_t code = 0; lg_dwm::ExitCause cause = lg_dwm::ExitCause::unknown; bool adapter_fault = false; };
DwmExit dwm_exit_since(unsigned long long attached_at) {
    DwmExit r;
    if (!attached_at) return r;
    for (const auto& xml : events_since(L"Dwminit", 0, attached_at, 1))
        if (lg_dwm::parse_code(lg_dwm::first_data(xml), r.code)) { r.recorded = true; r.cause = lg_dwm::exit_cause(r.code); }
    for (const auto& xml : events_since(L"Application Error", 1000, attached_at, 50))
        if (lg_dwm::adapter_fault(xml)) r.adapter_fault = true;
    return r;
}

// A restart of DWM while the adapter was in (the recorded pid is gone without a detach) is a crash, unless Windows
// recorded that DWM ended for want of memory or a lost graphics device and no fault names the adapter (0.3.1).
// Only a DWM that is gone (or whose pid is now another program's) counts; one that cannot be told is an error, with
// nothing recorded.
int check_crash(State& s, DWORD dwm) {
    if (s.crashes >= 2) { say(L"refused: DWM restarted twice with the adapter in; remove %ls by hand to try again", data(L"state.txt").c_str()); return 1; }
    Proc was = Proc::dwm;
    if (s.attached_pid && dwm && s.attached_pid != dwm) {
        was = process_state(s.attached_pid);
        if (was == Proc::unknown) { say(L"error: cannot tell whether dwm %lu (the adapter's) is still running; nothing recorded", s.attached_pid); return 2; }
    }
    if (s.attached_pid && dwm && s.attached_pid != dwm && was != Proc::dwm) {
        DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
        const unsigned long long boot = boot_time();
        const bool other_session = s.attached_session && s.attached_session != session;
        const bool other_boot = s.attached_boot && (boot > s.attached_boot + 60 || s.attached_boot > boot + 60);
        if (other_session || other_boot) {
            say(L"the DWM the adapter was in ended with its %ls: not a crash", other_boot ? L"Windows (a restart)" : L"session (a sign-out)");
            s.attached_pid = 0; s.attached_session = 0; s.attached_boot = 0;
            if (!write_state(s)) { say(L"error: the record could not be written (%lu); nothing changed", GetLastError()); return 2; }
        } else {
            const DwmExit why = dwm_exit_since(s.attached_at);
            wchar_t code[64] = L"no exit recorded";
            if (why.recorded) swprintf(code, 64, L"exit code 0x%08lX", static_cast<unsigned long>(why.code));
            if (!lg_dwm::counted(why.recorded, why.cause, why.adapter_fault)) {
                say(L"the DWM the adapter was in ended (%ls: %ls), not by the adapter: not counted", code, lg_dwm::cause_text(why.cause));
                s.attached_pid = 0; s.attached_session = 0; s.attached_boot = 0; s.attached_at = 0;
                if (!write_state(s)) { say(L"error: the record could not be written (%lu); nothing changed", GetLastError()); return 2; }
            } else {
                ++s.crashes; s.crash_pending = true; s.attached_pid = 0;
                if (!write_state(s)) { say(L"error: a DWM restart was seen but could not be recorded (%lu); refused", GetLastError()); return 2; }
                say(L"DWM restarted while the adapter was in (%ls%ls; restart %lu of 2 allowed)", code,
                    why.adapter_fault ? L", a fault in the adapter" : L"", s.crashes);
            }
        }
    }
    if (s.crash_pending) { say(L"refused: a DWM restart with the adapter in was seen; run clear-crash to allow attaching again"); return 1; }
    return 0;
}

int attach(const wchar_t* dll_arg) {
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    DWORD dwm = find_dwm(session);
    if (!dwm) { say(L"error: no dwm.exe in session %lu", session); return 2; }
    State s = read_state();
    if (!g_state_readable) { say(L"error: %ls exists but cannot be read; nothing changed", data(L"state.txt").c_str()); return 2; }
    if (int r = check_crash(s, dwm)) return r;
    const int in = adapter_loaded(dwm);
    if (in < 0) { say(L"error: cannot tell whether the adapter is in dwm %lu", dwm); return 2; }
    if (in > 0) { say(L"already attached to dwm %lu", dwm); return 0; }
    if (const wchar_t* other = foreign_mod(dwm)) { say(L"refused: %ls (another DWM mod) is loaded in dwm %lu; the two must never be in DWM together", other, dwm); return 1; }
    // M6 S6: never in a remote session's DWM (a remote desktop composes differently; S7's limits).
    if (GetSystemMetrics(SM_REMOTESESSION)) { say(L"refused: session %lu is a remote session", session); return 1; }
    for (auto module : lg_dwm::k_pinned_modules) {
        const wchar_t* build = disk_pin(module);
        if (!build) { say(L"refused: System32\\%ls matches no pin", module); return 1; }
        say(L"disk pin ok: %ls %ls", module, build);
    }
    // Load a copy named by its hash from the protected bin folder, so the DLL DWM maps never changes under it.
    std::string hash = sha256_file(dll_arg);
    if (hash.empty()) { say(L"error: cannot read %ls", dll_arg); return 2; }
    wchar_t leaf[64]; swprintf(leaf, 64, L"bin\\lg_dwm_adapter-%.12hs.dll", hash.c_str());
    std::wstring copy = data(leaf);
    if (GetFileAttributesW(copy.c_str()) == INVALID_FILE_ATTRIBUTES && !CopyFileW(dll_arg, copy.c_str(), TRUE)) {
        say(L"error: copy to %ls failed (%lu)", copy.c_str(), GetLastError()); return 2;
    }
    if (sha256_file(copy) != hash) { say(L"error: the copy's hash differs"); return 2; }

    enable_debug_privilege();
    HANDLE p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_QUERY_INFORMATION | SYNCHRONIZE, FALSE, dwm);
    if (!p) { say(L"error: OpenProcess(dwm %lu) failed (%lu)", dwm, GetLastError()); return 2; }
    size_t bytes = (copy.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(p, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    long long offset = log_size();
    int result = 2;
    bool keep_remote = false;   // the load may still read the path (code review D2): never freed under it
    s.attached_pid = dwm; s.dll = copy; s.attached_session = session; s.attached_boot = boot_time(); s.attached_at = now_filetime();
    if (!write_state(s)) { say(L"error: the attach could not be recorded in %ls (%lu); nothing loaded", data(L"state.txt").c_str(), GetLastError()); }
    else if (remote && WriteProcessMemory(p, remote, copy.c_str(), bytes, nullptr)) {
        auto load = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
        // Recorded above, before the load, so a crash during it counts.
        ULONGLONG t0 = GetTickCount64();
        HANDLE t = CreateRemoteThread(p, nullptr, 0, load, remote, 0, nullptr);
        if (!t) { say(L"error: CreateRemoteThread failed (%lu)", GetLastError()); s.attached_pid = 0; write_state(s); }
        else {
            DWORD wait = WaitForSingleObject(t, 15000), code = 0;
            GetExitCodeThread(t, &code); CloseHandle(t);
            // Not known whether the load ended: the record stays (a crash still counts), the path stays in DWM, and the
            // next command sees the adapter loaded or not.
            if (wait != WAIT_OBJECT_0) { keep_remote = true; say(L"error: LoadLibrary did not return within 15 s; the result is not known (run status)"); }
            else if (!code) { say(L"error: LoadLibrary failed in dwm"); s.attached_pid = 0; write_state(s); }
            else {
                // Wait for the adapter's verdict in its log.
                std::string text;
                for (int i = 0; i < 100; ++i) {
                    text = log_since(offset);
                    if (text.find("ready") != std::string::npos || text.find("unloading") != std::string::npos) break;
                    Sleep(50);
                }
                fwrite(text.data(), 1, text.size(), stdout);
                if (text.find("ready") != std::string::npos) {
                    say(L"attached to dwm %lu in %llu ms", dwm, GetTickCount64() - t0); result = 0;
                } else {
                    for (int i = 0; i < 100 && adapter_loaded(dwm) != 0; ++i) Sleep(50);
                    const bool gone = adapter_loaded(dwm) == 0;
                    say(gone ? L"refused by the adapter; it unloaded itself" : L"error: the adapter gave no verdict and is still loaded");
                    if (gone) { s.attached_pid = 0; write_state(s); result = 1; }
                }
            }
        }
    } else { say(L"error: writing the path into dwm failed (%lu)", GetLastError()); s.attached_pid = 0; write_state(s); }
    if (remote && !keep_remote) VirtualFreeEx(p, remote, 0, MEM_RELEASE);
    CloseHandle(p);
    return result;
}

// The backdrop helper (title bars, 2026-12-02) stopped: it gives every window it switched its own backdrop type back
// and exits. Done before a detach, so that no window is left on Windows' own (heavy) Acrylic. Its stop event is
// opened only elevated, as the helper runs elevated (Task Manager).
// none: no helper ran; stopped: it gave windows back and exited (its log line says how many it could not); timeout: it
// was asked and had not exited after 10 s (code review D6, 2026-12-03: this was reported as stopped). A helper that is
// still running gives every window back by itself once the adapter has left DWM.
enum class Helper { none, stopped, timeout };
Helper stop_helper() {
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\LiquidGlassBackdropHelper.Stop");
    if (!e) return Helper::none;
    const BOOL signalled = SetEvent(e); CloseHandle(e);
    if (!signalled) return Helper::timeout;
    for (int i = 0; i < 200; ++i) {   // up to 10 s for it to exit (its instance mutex gone)
        HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\LiquidGlassBackdropHelper.Instance");
        if (!m) return Helper::stopped;
        CloseHandle(m); Sleep(50);
    }
    return Helper::timeout;
}
const wchar_t* helper_text(Helper h) {
    return h == Helper::none ? L"no backdrop helper running"
         : h == Helper::stopped ? L"backdrop helper stopped: windows' own backdrops back (see helper-log.txt for any it could not give back)"
         : L"error: the backdrop helper was asked to stop and still runs after 10 s";
}

int detach() {
    const Helper helper = stop_helper();
    if (helper != Helper::none) say(helper_text(helper));
    if (helper == Helper::timeout) say(L"(detaching anyway: the helper gives every window back once the adapter has left DWM)");
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    DWORD dwm = find_dwm(session);
    if (!dwm) { say(L"error: no dwm.exe found in session %lu; nothing changed", session); return 2; }
    State s = read_state();
    if (!g_state_readable) { say(L"error: %ls exists but cannot be read; nothing changed", data(L"state.txt").c_str()); return 2; }
    const int in = adapter_loaded(dwm);
    if (in < 0) { say(L"error: cannot tell whether the adapter is in dwm %lu; nothing changed", dwm); return 2; }
    if (in == 0) {
        if (s.attached_pid && s.attached_pid != dwm) return check_crash(s, dwm);
        s.attached_pid = 0;
        if (!write_state(s)) { say(L"error: not attached, but the record could not be written (%lu)", GetLastError()); return 2; }
        say(L"not attached"); return 0;
    }
    long long offset = log_size();
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, lg_dwm::k_unload_event);
    if (!e) { say(L"error: the adapter is loaded but its unload event is missing (%lu); left as it is", GetLastError()); return 2; }
    ULONGLONG t0 = GetTickCount64();
    SetEvent(e); CloseHandle(e);
    for (int i = 0; i < 200 && adapter_loaded(dwm) != 0; ++i) Sleep(50);
    std::string text = log_since(offset); fwrite(text.data(), 1, text.size(), stdout);
    if (adapter_loaded(dwm) != 0) { say(L"error: the adapter is still loaded (or cannot be told) 10 s after the unload event"); return 2; }
    s.attached_pid = 0;
    if (!write_state(s)) { say(L"error: detached from dwm %lu, but the record could not be written (%lu)", dwm, GetLastError()); return 2; }
    say(L"detached from dwm %lu in %llu ms", dwm, GetTickCount64() - t0);
    return 0;
}

// M6 S6: the fake glass's look (blur= and frost=) in adapter.ini, read again by the adapter at once if it is in
// (its reload event), else at the next attach. blur: 1 to 29 (DWM's own is 30); frost: 1 to 16, or off.
int set_look(int argc, wchar_t** argv) {
    std::wstring blur, frost;
    for (int i = 2; i < argc; ++i) {
        const wchar_t* a = argv[i];
        if (!wcsncmp(a, L"blur=", 5)) { double v = _wtof(a + 5); if (v < 1 || v >= 30) { say(L"error: blur is 1 to 29"); return 2; } blur = a; }
        else if (!wcscmp(a, L"frost=off")) frost = a;
        else if (!wcsncmp(a, L"frost=", 6)) { double v = _wtof(a + 6); if (v < 1 || v > 16) { say(L"error: frost is 1 to 16, or off"); return 2; } frost = a; }
        else { say(L"error: set takes blur=<n> frost=<n|off>"); return 2; }
    }
    if (blur.empty() && frost.empty()) { say(L"error: set takes blur=<n> frost=<n|off>"); return 2; }
    const std::wstring ini = data(L"adapter.ini");
    std::vector<std::wstring> lines;
    if (FILE* f = _wfopen(ini.c_str(), L"r")) {
        wchar_t line[256];
        while (fgetws(line, 256, f)) {
            line[wcscspn(line, L"\r\n")] = 0;
            const bool is_blur = !wcsncmp(line, L"blur=", 5) && line[5] >= L'0' && line[5] <= L'9';
            if ((is_blur && !blur.empty()) || (!wcsncmp(line, L"frost=", 6) && !frost.empty())) continue;
            lines.emplace_back(line);
        }
        fclose(f);
    } else { say(L"no adapter.ini (the adapter is not in): nothing to change; the sign-in task writes it from the saved look"); return 0; }
    if (!blur.empty()) lines.push_back(blur);
    if (!frost.empty()) lines.push_back(frost);
    const std::wstring tmp = data(L"adapter.ini.tmp");
    FILE* f = _wfopen(tmp.c_str(), L"w");
    if (!f) { say(L"error: cannot write %ls", tmp.c_str()); return 2; }
    for (auto const& l : lines) fwprintf(f, L"%ls\n", l.c_str());
    fclose(f);
    if (!MoveFileExW(tmp.c_str(), ini.c_str(), MOVEFILE_REPLACE_EXISTING)) { say(L"error: cannot replace adapter.ini (%lu)", GetLastError()); return 2; }
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, lg_dwm::k_reload_event);
    if (!e) { say(L"adapter.ini changed; no adapter in to read it now (next attach)"); return 0; }
    const long long offset = log_size();
    SetEvent(e); CloseHandle(e);
    std::string text;
    for (int i = 0; i < 40; ++i) { text = log_since(offset); if (text.find("look read again") != std::string::npos) break; Sleep(50); }
    fwrite(text.data(), 1, text.size(), stdout);
    say(text.find("look read again") != std::string::npos ? L"the adapter has the new look" : L"error: the adapter did not answer within 2 s");
    return text.find("look read again") != std::string::npos ? 0 : 2;
}

int status() {
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    DWORD dwm = find_dwm(session);
    State s = read_state();
    std::wstring path;
    const int in = dwm ? adapter_loaded(dwm, &path) : 0;
    say(L"session %lu, dwm %lu, adapter %ls%ls", session, dwm, in > 0 ? L"loaded: " : in < 0 ? L"not known (its modules not read)" : L"not loaded", in > 0 ? path.c_str() : L"");
    say(L"state: attached_pid=%lu crashes=%lu crash_pending=%d", s.attached_pid, s.crashes, s.crash_pending ? 1 : 0);
    if (const wchar_t* other = dwm ? foreign_mod(dwm) : nullptr) say(L"another DWM mod is loaded: %ls (attach refused while it is)", other);
    for (auto module : lg_dwm::k_pinned_modules) { const wchar_t* b = disk_pin(module); say(L"disk pin %ls: %ls", module, b ? b : L"none"); }
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) { say(L"usage: lg_dwm_launcher attach <adapter.dll> | detach | status | clear-crash | stop-helper | set blur=<n> frost=<n|off>"); return 2; }
    if (!elevated()) { say(L"error: run elevated"); return 2; }
    if (!setup_dirs()) { say(L"error: cannot make %ls (%lu)", lg_dwm::k_data_dir, GetLastError()); return 2; }
    for (int i = 1; i < argc; ++i) { if (i > 1) g_command += L' '; g_command += argv[i]; }
    // One launcher command at a time (code review D5, 2026-12-03): the sign-in task, style.ps1 and manual commands
    // share the record, and one's write could undo another's.
    HANDLE serial = CreateMutexW(nullptr, FALSE, L"Local\\LiquidGlassDwm.Launcher");
    if (!serial || WaitForSingleObject(serial, 60000) == WAIT_TIMEOUT) { say(L"error: another launcher command is still running (or the lock was not made); nothing changed"); return 2; }
    // DWM's process opened and its modules read for every command, not only attach (M6 S6).
    if (!enable_debug_privilege()) say(L"(the debug privilege not enabled: error %lu)", GetLastError());
    std::wstring cmd = argv[1];
    if (cmd == L"attach" && argc == 3) return attach(argv[2]);
    if (cmd == L"detach") return detach();
    if (cmd == L"stop-helper") { const Helper h = stop_helper(); say(helper_text(h)); return h == Helper::timeout ? 2 : 0; }
    if (cmd == L"status") return status();
    if (cmd == L"set") return set_look(argc, argv);
    if (cmd == L"clear-crash") {
        State s = read_state();
        if (!g_state_readable) { say(L"error: %ls exists but cannot be read; nothing changed", data(L"state.txt").c_str()); return 2; }
        if (s.crashes >= 2) { say(L"refused: two restarts; remove the state file by hand"); return 1; }
        s.crash_pending = false;
        if (!write_state(s)) { say(L"error: the record could not be written (%lu); nothing changed", GetLastError()); return 2; }
        say(L"crash cleared (%lu restart(s) on record)", s.crashes); return 0;
    }
    say(L"error: unknown command"); return 2;
}
