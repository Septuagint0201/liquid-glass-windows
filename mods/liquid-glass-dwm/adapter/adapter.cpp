// M6 DWM adapter, loaded into dwm.exe by the launcher. It checks that it is in dwm.exe and that udwm.dll and
// dwmcore.dll match a pin, then works by the mode in C:\ProgramData\LiquidGlass\dwm\adapter.ini:
//   mode=none   (or no file) no hooks: the S3 no-op adapter
//   mode=log    a logging hook on CVisual::RenderContent: counts drawn contents per brush vtable, and per window for
//               effect brushes
//   mode=hide   the same, and skips drawing effect-brush contents inside the windows of the listed classes
//   mode=color  the same, and fills their place with a test colour (the visual's size, in its own space)
//   mode=probe  the logging hook, and three more (logging only): while an effect brush of the listed classes is
//               drawn, the batch commands it adds are noted (CDrawListBatchManager::AddBatchCommand); each effect
//               state bound at draw time is counted with its pixel shader and whether a noted command holds it
//               (CD3DBatchExecutionContext::SetRenderingEffectState); each pixel shader DWM makes is written to
//               ps\ps-<n>-<size>.cso (CD3DPixelShader::Create)
//   mode=swap   two hooks: CD3DPixelShader::Create recognises DWM's Mica pass shaders by their bytecode as DWM makes
//               them (so DWM must start after the adapter is ready to see them), and SetRenderingEffectState
//               sets the test shader (swap_test_ps.hlsl) in their place, for every Mica window
//   mode=glass  as mode=swap, with the first liquid glass shader (glass_ps.hlsl) in place of the test one
//               (mode=swap and mode=glass also recognise DWM's Acrylic pass, made once a window is switched to
//               DWMSBT_TRANSIENTWINDOW, and swap it as they do Mica's)
//   link=on     with mode=swap or mode=glass: swap only the effects DWM makes while the target windows' effect
//               brushes draw (CBrushRenderingEffectFactory), unmarked when DWM frees them
//   pass=acrylic    (repeatable: mica, acrylic) with mode=swap or mode=glass: swap only these passes (default all)
//   mica=clear      with mode=swap or mode=glass: the Mica passes of the target windows' effects draw nothing
//                   (clear_ps.hlsl), so that an app's own Mica (Settings' wallpaper brush) lets the window's
//                   system backdrop under it show
//   class=Notepad   (repeatable) window classes for mode=hide, mode=color and mode=probe; their children count too;
//                   class=* takes any class (with title= to narrow it)
//   mode=fake       S4b's fake glass: as mode=glass with link=on, for DWM's Acrylic pass only (unless pass= says
//                   otherwise), with fake_ps (glass_ps.hlsl built with LG_FAKE): DWM's own blurred backdrop with
//                   Acrylic's luminosity and tint left out, a thin bevel and the rim light. Nothing is captured.
//   inactive=keep   two udwm hooks: while CTopLevelWindow::UpdateSystemBackdropVisual runs for a target window, its
//                   CSystemBackdropVisual::SetState(2) (inactive: DWM's solid fallback) is made SetState(1), so an
//                   inactive target window keeps its Acrylic (and the glass drawn in its place)
//   blur=probe      a logging hook on dwmcore's CRenderingTechnique::ExecuteBlur: how often DWM blurs, for which
//                   effect (its vtable and GetBlurParams), and whether a target window's brush draws then
//                   (CGaussianBlurEffect::SetD2DEffectProperties was never called in a first run: DWM blurs itself)
//   frost=15        mode=fake's second stair (the default 15; frost=off: none): below a target window's title rows (a
//                   File Explorer window's tab row and address bar, from the window's LiquidGlass.FakeChrome mark,
//                   else its chrome island) the shader blurs DWM's backdrop on to this deviation in all; the title
//                   rows keep DWM's (lighter) blur. No title rows found: all frosted
//   band=120        (tests) title rows of this height in px for a target window where none are found
//   blur=12         (mode=fake: 4 unless set, the title rows' stair; blur=off keeps DWM's own 30)
//                   a lighter blur for every window whose system backdrop is Acrylic (DWMWA_SYSTEMBACKDROP_TYPE 3):
//                   while ExecuteBlur blurs for such a window (its drawing context's current visual), the Gaussian
//                   deviation that wuceffects' EffectInstance::GetBlurParams returns is lowered to this (DWM's is 30)
// The worker lists target and Acrylic windows every 500 ms, and at once when the backdrop helper signals
// Local\LiquidGlassDwm.Refresh (lg_backdrop_helper.exe, user side, after it switches a window's backdrop).
// Nothing runs in DllMain beyond starting one thread; the thread unloads the module itself, after removing its hook
// and waiting until no DWM thread is inside it.
#include <windows.h>
#include <sddl.h>
#include <cstdio>
#include <cmath>
#include <cwchar>
#include <cstdint>
#include <cstddef>
#include <initializer_list>
#include <d3d11.h>
#include <dwmapi.h>
#include "pins_table.hpp"   // pins.hpp, the entry structs and the generated table of every published build
#include "hook.hpp"
#include "swap_test_ps.hpp"
#include "glass_ps.hpp"
#include "fake_ps.hpp"
#include "clear_ps.hpp"

namespace {

HMODULE g_self{};

void log_line(const wchar_t* fmt, ...) noexcept {
    wchar_t text[512];
    SYSTEMTIME t; GetLocalTime(&t);
    int n = swprintf(text, 512, L"%04u-%02u-%02u %02u:%02u:%02u.%03u pid %lu: ", t.wYear, t.wMonth, t.wDay, t.wHour,
                     t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentProcessId());
    if (n < 0) return;
    va_list args; va_start(args, fmt);
    int m = vswprintf(text + n, 512 - n - 2, fmt, args);
    va_end(args);
    if (m < 0) return;
    n += m; text[n++] = L'\r'; text[n++] = L'\n';
    char utf8[1024];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text, n, utf8, sizeof utf8, nullptr, nullptr);
    if (bytes <= 0) return;
    HANDLE f = CreateFileW(lg_dwm::k_adapter_log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written; WriteFile(f, utf8, static_cast<DWORD>(bytes), &written, nullptr);
    CloseHandle(f);
}

// The log moved to adapter.log.old (one kept) once it is over 4 MB. Called on the worker before a periodic dump only,
// so never while the launcher waits for an attach's verdict (the launcher reads from the start if the log shrank).
void rotate_log() noexcept {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(lg_dwm::k_adapter_log, GetFileExInfoStandard, &a) || (a.nFileSizeHigh == 0 && a.nFileSizeLow < 4u * 1024 * 1024)) return;
    wchar_t old[MAX_PATH]; swprintf(old, MAX_PATH, L"%ls.old", lg_dwm::k_adapter_log);
    const bool moved = MoveFileExW(lg_dwm::k_adapter_log, old, MOVEFILE_REPLACE_EXISTING) != 0;
    const DWORD error = moved ? 0 : GetLastError();
    log_line(moved ? L"log rotated (the last one is adapter.log.old)" : L"log not rotated (error %lu)", error);
}

const IMAGE_NT_HEADERS64* nt_headers(const void* module) noexcept {
    auto base = static_cast<const unsigned char*>(module);
    if (!base) return nullptr;
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return nullptr;
    return nt;
}

// Checks one loaded module's PE identity against the pin table. Returns the pinned build or nullptr.
const wchar_t* pinned_build(const wchar_t* name, DWORD& ts, DWORD& size, DWORD& sum) noexcept {
    ts = size = sum = 0;
    auto nt = nt_headers(GetModuleHandleW(name));
    if (!nt) return nullptr;
    ts = nt->FileHeader.TimeDateStamp; size = nt->OptionalHeader.SizeOfImage; sum = nt->OptionalHeader.CheckSum;
#if LG_PIN_TEST == 2
    // M6 S6's test switch (build.ps1 -PinTest memory): udwm.dll is taken as changed in memory, as after an update the
    // launcher's disk check did not see (the launcher's check passes in such a build).
    if (!_wcsicmp(name, L"udwm.dll")) { log_line(L"pin test: udwm.dll taken as changed"); return nullptr; }
#endif
    for (auto const& pin : lg_dwm::k_pins)
        if (_wcsicmp(pin.module, name) == 0 && pin.time_stamp == ts && pin.image_size == size && (pin.checksum == sum || pin.checksum == 0))
            return pin.build;
    return nullptr;
}

bool in_dwm() noexcept {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const wchar_t* leaf = wcsrchr(path, L'\\');
    return leaf && _wcsicmp(leaf + 1, L"dwm.exe") == 0;
}

HANDLE make_unload_event() noexcept {
    // SYSTEM, administrators and the Window Manager group (DWM's accounts) may signal it.
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;S-1-5-90-0)",
            SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return nullptr;
    HANDLE e = CreateEventW(&sa, TRUE, FALSE, lg_dwm::k_unload_event);
    DWORD error = GetLastError();
    LocalFree(sa.lpSecurityDescriptor);
    if (e && error == ERROR_ALREADY_EXISTS) { CloseHandle(e); SetLastError(ERROR_ALREADY_EXISTS); return nullptr; }
    return e;
}

// The reload event (M6 S6): the look read again. As the unload event: SYSTEM, administrators and DWM's accounts.
HANDLE make_reload_event() noexcept {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;S-1-5-90-0)",
            SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return nullptr;
    HANDLE e = CreateEventW(&sa, FALSE, FALSE, lg_dwm::k_reload_event);
    DWORD error = GetLastError();
    LocalFree(sa.lpSecurityDescriptor);
    if (e && error == ERROR_ALREADY_EXISTS) { CloseHandle(e); SetLastError(ERROR_ALREADY_EXISTS); return nullptr; }
    return e;
}

// The blind event (M6 S6, 2026-12-02), manual reset, set while the adapter cannot draw the fake glass: an attach with no
// DWM restart since DWM made Acrylic's pass (style.ps1 dwm on mid-session, or an app with Acrylic of its own drawn before
// the attach) never sees that pass made, so target windows' Acrylic draws as Windows' own. The backdrop helper gives its
// windows back while it is set. As the refresh event: interactive users may wait on it (SYNCHRONIZE), medium integrity.
HANDLE make_blind_event() noexcept {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;S-1-5-90-0)(A;;0x00100000;;;IU)S:(ML;;NW;;;ME)",
            SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return nullptr;
    HANDLE e = CreateEventW(&sa, TRUE, FALSE, lg_dwm::k_blind_event);
    DWORD error = GetLastError();
    LocalFree(sa.lpSecurityDescriptor);
    if (e && error == ERROR_ALREADY_EXISTS) { CloseHandle(e); SetLastError(ERROR_ALREADY_EXISTS); return nullptr; }
    return e;
}

HANDLE make_refresh_event() noexcept {
    // As the unload event, and interactive users may signal it (SYNCHRONIZE | EVENT_MODIFY_STATE): a signal only makes
    // the worker list the windows again, at most every 20 ms. Medium integrity, explicitly, so the helper can open it.
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;S-1-5-90-0)(A;;0x00100002;;;IU)S:(ML;;NW;;;ME)",
            SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return nullptr;
    HANDLE e = CreateEventW(&sa, FALSE, FALSE, lg_dwm::k_refresh_event);
    DWORD error = GetLastError();
    LocalFree(sa.lpSecurityDescriptor);
    if (e && error == ERROR_ALREADY_EXISTS) { CloseHandle(e); SetLastError(ERROR_ALREADY_EXISTS); return nullptr; }   // not ours
    return e;
}

// ---- configuration --------------------------------------------------------------------------------------------

enum class Mode { none, log, hide, color, probe, swap, glass, fake };
Mode g_mode = Mode::none;
wchar_t g_classes[8][64]; unsigned g_class_count = 0;
bool g_link = false;
bool g_mica_clear = false;
// diag=binds (test only, the 24H2 port, 2026-12-03): what SetRenderingEffectState is given while swapping, counted for the log.
bool g_diag_binds = false;
// diag=shaders (test only, 2026-12-03): the pass shaders DWM makes (3,000 to 4,200 bytes) written to the ps folder in
// any mode, as probe writes every shader; for comparing a build's passes with 22621's.
bool g_diag_shaders = false;
// diag=texture (test only, 2026-12-03): texture0 of a swapped pass drawn on the screen copied to a file, up to 3 times
// a run, once a report (tex0-<n>.raw in the data folder: width, height, DXGI format, row pitch, then the rows).
bool g_diag_texture = false;
#ifndef LG_FRAME_SLOT_INDEX
#define LG_FRAME_SLOT_INDEX 12   // GlassFrame's slot (glass_ps.hlsl's LG_FRAME_SLOT)
#endif
volatile LONG64 g_db_calls = 0, g_db_brush = 0, g_db_marked = 0, g_db_marked_brush = 0, g_db_marked_pass = 0, g_db_brush_pass = 0;
volatile LONG g_db_marked_vt = 0; void* volatile g_db_marked_ps = nullptr; void* volatile g_db_brush_ps = nullptr;
bool g_keep_active = false;   // inactive=keep
bool g_blur_probe = false;    // blur=probe
float g_blur_amount = 0;      // blur=<n>: the lighter deviation for Acrylic windows, 0 = DWM's own
bool g_blur_off = false;      // blur=off: DWM's own blur even with mode=fake
// In fake mode (2026-11-29, after the File Explorer run), the window's title rows are clearer and the
// rest frosted. DWM blurs the whole backdrop at blur= (the clearer stair); below the title rows the shader blurs on
// to frost= in all. A window with no title rows found is all the frosted stair.
// The 2026-11-30 preset follows DWMBlurGlass (blur 4 on title bars and 15 elsewhere). For a File Explorer
// window's toolbar on the frosted stair: its title rows are the tab row and the address bar.
constexpr float k_fake_blur = 4.0f;    // mode=fake's DWM blur, the title rows' stair, unless blur= says otherwise (was 3)
constexpr float k_fake_frost = 15.0f;  // mode=fake's blur in all below the title rows, unless frost= says otherwise (was 6)
// A target window's mark from the user side (lg_wchrome, the taskbar runtime in File Explorer): bits 0-15 its title
// rows' height in px from its visible top, plus 1 (0: not given); bit 16 its dark mode; bit 17 its frosted stair
// untinted; bit 18 its title rows untinted (style key fake_tint, 2026-12-02).
// Read by the worker.
constexpr wchar_t k_chrome_prop[] = L"LiquidGlass.FakeChrome";
// A title-bar window's opt-in: set by the backdrop helper (--title-bars) before it switches the window to Acrylic.
constexpr wchar_t k_title_prop[] = L"LiquidGlass.TitleBar";
volatile LONG g_dark = 0;             // the target window is in dark mode (its tint black)
volatile LONG g_plain = 0;             // its frosted stair untinted
volatile LONG g_plain_title = 0;       // its title rows untinted
volatile LONG g_clear_title = 0;       // its title rows clear (bit 19: the taskbar runtime's glass covers them)
float g_frost = 0;                     // frost=<n>; frost=off: one stair (DWM's blur everywhere)
bool g_frost_off = false;
long g_band_fixed = 0;                 // band=<px>: title rows of this height where none are found (tests)
unsigned g_pass_mask = 0;   // pass=: bit 0 Mica (its pass and transition), bit 1 Acrylic; 0 = all
wchar_t g_title[64] = L"";   // title=: the glass shader takes its rectangle from a target window with this title

void read_config() noexcept {
    wchar_t path[MAX_PATH]; swprintf(path, MAX_PATH, L"%ls\\adapter.ini", lg_dwm::k_data_dir);
    FILE* f = _wfopen(path, L"r");
    if (!f) return;
    wchar_t line[256];
    while (fgetws(line, 256, f)) {
        line[wcscspn(line, L"\r\n")] = 0;
        if (!wcscmp(line, L"mode=log")) g_mode = Mode::log;
        else if (!wcscmp(line, L"mode=hide")) g_mode = Mode::hide;
        else if (!wcscmp(line, L"mode=color")) g_mode = Mode::color;
        else if (!wcscmp(line, L"mode=probe")) g_mode = Mode::probe;
        else if (!wcscmp(line, L"mode=swap")) g_mode = Mode::swap;
        else if (!wcscmp(line, L"mode=glass")) g_mode = Mode::glass;
        else if (!wcsncmp(line, L"class=", 6) && g_class_count < 8) wcsncpy(g_classes[g_class_count++], line + 6, 63);
        else if (!wcsncmp(line, L"title=", 6)) wcsncpy(g_title, line + 6, 63);
        else if (!wcscmp(line, L"link=on")) g_link = true;
        else if (!wcscmp(line, L"mica=clear")) g_mica_clear = true;
        else if (!wcscmp(line, L"diag=binds")) g_diag_binds = true;
        else if (!wcscmp(line, L"diag=shaders")) g_diag_shaders = true;
        else if (!wcscmp(line, L"diag=texture")) { g_diag_texture = true; g_diag_binds = true; }
        else if (!wcscmp(line, L"pass=mica")) g_pass_mask |= 1;
        else if (!wcscmp(line, L"pass=acrylic")) g_pass_mask |= 2;
        else if (!wcscmp(line, L"mode=fake")) g_mode = Mode::fake;
        else if (!wcscmp(line, L"inactive=keep")) g_keep_active = true;
        else if (!wcscmp(line, L"blur=probe")) g_blur_probe = true;
        else if (!wcscmp(line, L"blur=off")) g_blur_off = true;
        else if (!wcsncmp(line, L"blur=", 5)) { float v = static_cast<float>(_wtof(line + 5)); if (v >= 1.0f && v < 30.0f) g_blur_amount = v; }
        else if (!wcscmp(line, L"frost=off")) g_frost_off = true;
        else if (!wcsncmp(line, L"frost=", 6)) { float v = static_cast<float>(_wtof(line + 6)); if (v >= 1.0f && v <= 16.0f) g_frost = v; }
        else if (!wcsncmp(line, L"band=", 5)) { long v = _wtol(line + 5); if (v > 0 && v < 4096) g_band_fixed = v; }
    }
    fclose(f);
    if (g_mode == Mode::fake) {
        g_link = true; if (!g_pass_mask) g_pass_mask = 2;   // opted-in windows' Acrylic only
        if (g_blur_amount == 0) g_blur_amount = k_fake_blur;
        if (g_frost == 0) g_frost = k_fake_frost;
    }
    if (g_blur_off) g_blur_amount = 0;
    if (g_frost_off || g_mode != Mode::fake) g_frost = 0;
}

// The look read again (M6 S6, 2026-12-02: style.ps1 dwm blur=/frost=, through `lg_dwm_launcher set`), at the reload
// event: blur= and frost= from adapter.ini. blur= changes only while the lighter blur's hooks are in (a blur at the
// load) and stays at least 1; frost= also to and from off. Read on the worker; the draws read the two floats as they go.
void reload_look() noexcept {
    wchar_t path[MAX_PATH]; swprintf(path, MAX_PATH, L"%ls\\adapter.ini", lg_dwm::k_data_dir);
    FILE* f = _wfopen(path, L"r");
    if (!f) { log_line(L"look not read again: no adapter.ini"); return; }
    float blur = 0, frost = 0; bool frost_off = false;
    wchar_t line[256];
    while (fgetws(line, 256, f)) {
        line[wcscspn(line, L"\r\n")] = 0;
        if (!wcscmp(line, L"frost=off")) frost_off = true;
        else if (!wcsncmp(line, L"frost=", 6)) { float v = static_cast<float>(_wtof(line + 6)); if (v >= 1.0f && v <= 16.0f) frost = v; }
        else if (!wcsncmp(line, L"blur=", 5) && line[5] >= L'0' && line[5] <= L'9') { float v = static_cast<float>(_wtof(line + 5)); if (v >= 1.0f && v < 30.0f) blur = v; }
    }
    fclose(f);
    if (g_blur_amount > 0) g_blur_amount = blur > 0 ? blur : g_mode == Mode::fake ? k_fake_blur : g_blur_amount;
    if (g_mode == Mode::fake) g_frost = frost_off ? 0.0f : frost > 0 ? frost : k_fake_frost;
    log_line(L"look read again: blur=%.1f frost=%.1f", static_cast<double>(g_blur_amount), static_cast<double>(g_frost));
}

// The shader's extra blur below the title rows, in px: frost = sqrt(blur^2 + extra^2) (Gaussians add in variance).
float frost_extra() noexcept {
    const float dwm = g_blur_amount > 0 ? g_blur_amount : 30.0f;
    return g_frost > dwm ? sqrtf(g_frost * g_frost - dwm * dwm) : 0.0f;
}

// ---- the hooks ------------------------------------------------------------------------------------------------

using RenderContent = HRESULT (*)(void* visual, void* ctx, void* r8, void* r9);
using AddBatchCommand = HRESULT (*)(void* self, void** command, void* r8, void* r9);
using SetEffectState = HRESULT (*)(void* self, void* state, void* r8, void* r9);
using PixelShaderCreate = HRESULT (*)(void* device, const void* bytecode, std::size_t size, void** out);
using EffectCreate = HRESULT (*)(void* factory, const void* desc, void** out, void* r9);
using EffectDelete = void* (*)(void* effect, void* flags, void* r8, void* r9);
using VisualGetHwnd = std::uintptr_t (*)(void* visual);
struct RectF { float left, top, right, bottom; };
struct RectSpan { std::size_t count; const RectF* data; };
using FillRectsSolid = HRESULT (*)(void* ctx, const RectSpan* rects, const float* color);
using UpdateBackdrop = HRESULT (*)(void* window, void* rdx, void* r8, void* r9);
using BackdropSetState = HRESULT (*)(void* backdrop, int state, std::uintptr_t dark, void* r9);
using ExecuteBlur = HRESULT (*)(void* technique, void* ctx, void* r8, void* r9, void* a5, void* a6);
using GetCurrentVisual = void* (*)(void* context);
using GetBlurParams = void (*)(void* instance, unsigned subgraph, float* deviation, int* optimization, int* border, void* a6);

const lg_dwm::DwmcorePin* g_pin{};
const lg_dwm::UdwmPin* g_udwm_pin{};
std::uintptr_t g_core{};             // dwmcore.dll base
std::uintptr_t g_core_end{};
std::uintptr_t g_udwm{};             // udwm.dll base
const lg_dwm::WuceffectsPin* g_wuc_pin{};
std::uintptr_t g_wuc{};              // wuceffects.dll base
GetCurrentVisual g_current_visual{};
VisualGetHwnd g_visual_hwnd{};
FillRectsSolid g_fill_rects{};
volatile LONG g_active = 0;          // DWM threads inside any detour
volatile LONG g_hide = 0;            // set by the worker: 1 = test windows' effect brushes are skipped or filled
wchar_t g_ps_dir[MAX_PATH];

struct Hooked { const lg_dwm::DwmcoreEntry* entry; const void* detour; void* volatile original; lg_dwm::InlineHook hook; const char* name; std::uintptr_t base; };
// Removed in reverse order: UpdateSystemBackdropVisual before SetState, so SetState never sees a half-hooked pair.
enum { H_RENDER, H_ADD_BATCH, H_SET_STATE, H_PS_CREATE, H_EFFECT_CREATE, H_EFFECT_DELETE, H_WUC_BLUR_PARAMS,
       H_EXEC_BLUR, H_UDWM_SET_STATE, H_UDWM_UPDATE, H_DIAG_COMMON, H_COUNT };
Hooked g_hooks[H_COUNT];

std::uint32_t rva_of(const void* object) noexcept {
    std::uintptr_t vtable = object ? *static_cast<const std::uintptr_t*>(object) : 0;
    return (vtable >= g_core && vtable < g_core_end) ? static_cast<std::uint32_t>(vtable - g_core) : 0xFFFFFFFFu;
}

// Counts by 64-bit key, lock-free open addressing. Written by DWM's threads, read and cleared by the worker.
struct Slot { volatile LONG64 key; volatile LONG64 count; volatile LONG64 flagged; };
struct Table { static constexpr unsigned n = 1024; Slot slots[n]; volatile LONG64 dropped; };
Table g_contents;   // (content vtable, window) -> drawn, flagged = hidden or marked
Table g_states;     // (effect state vtable, shader index, matched) -> bound, flagged = matched a noted command
volatile LONG64 g_no_window = 0, g_calls = 0;

void count(Table& t, LONG64 key, bool flagged) noexcept {
    if (!key) key = 1;
    unsigned i = static_cast<unsigned>((static_cast<std::uint64_t>(key) * 0x9E3779B97F4A7C15ull) >> 54) & (Table::n - 1);
    for (unsigned probe = 0; probe < 32; ++probe, i = (i + 1) & (Table::n - 1)) {
        LONG64 k = t.slots[i].key;
        if (k == 0) k = InterlockedCompareExchange64(&t.slots[i].key, key, 0);
        if (k == 0 || k == key) {
            InterlockedIncrement64(&t.slots[i].count);
            if (flagged) InterlockedIncrement64(&t.slots[i].flagged);
            return;
        }
    }
    InterlockedIncrement64(&t.dropped);
}

// Windows of the test classes (and their children), as 32-bit handle values. Written by the worker only.
volatile LONG g_targets[128]; volatile LONG g_target_count = 0;

std::uintptr_t window_of(void* v) noexcept {
    for (int depth = 0; v && depth < 96; ++depth) {
        if (std::uintptr_t h = g_visual_hwnd(v)) return h;
        v = *reinterpret_cast<void**>(static_cast<unsigned char*>(v) + g_pin->visual_parent_offset);
    }
    return 0;
}

bool is_target(std::uint32_t hwnd) noexcept {
    LONG n = g_target_count;
    for (LONG i = 0; i < n && i < 128; ++i) if (static_cast<std::uint32_t>(g_targets[i]) == hwnd) return true;
    return false;
}

// Whether a top-level window is opted in: its title-bar mark, or class= (narrowed by title=). The worker lists the
// visible ones as targets; inactive=keep also asks it directly, on DWM's own thread. None of these calls sends a
// message (InternalGetWindowText reads the stored text, even for a window of DWM's own).
bool opted_in(HWND h, const wchar_t* cls) noexcept {
    if (GetPropW(h, k_title_prop)) return true;
    for (unsigned i = 0; i < g_class_count; ++i)
        if (!wcscmp(g_classes[i], L"*") || !wcscmp(cls, g_classes[i])) {
            if (!g_title[0]) return true;
            wchar_t title[64] = L""; InternalGetWindowText(h, title, 64);
            return !wcscmp(title, g_title);   // title= narrows the opt-in too
        }
    return false;
}

bool swapping() noexcept { return g_mode == Mode::swap || g_mode == Mode::glass || g_mode == Mode::fake; }
bool glassy() noexcept { return g_mode == Mode::glass || g_mode == Mode::fake; }   // a shader that needs the window rect

bool is_effect_brush(std::uint32_t vt) noexcept {
    for (auto e : g_pin->effect_brush_vtables) if (e == vt) return true;
    return false;
}

// ---- link state: effects made while a target window's effect brush draws ----
void* volatile g_marked[256];
volatile LONG g_marked_hwnd[256];       // the window each marked effect was made for (2026-12-02: placement per window)
volatile LONG g_mark_hwnd = 0;          // the target window whose effect brush draws right now (with g_mark_thread)
volatile LONG64 g_marks = 0, g_unmarks = 0, g_marked_binds = 0, g_unmarked_binds = 0;
volatile LONG64 g_marks_ever = 0;   // never reset (the blind check, M6 S6)
bool is_marked(void* e) noexcept { for (auto m : g_marked) if (m == e) return true; return false; }
std::uint32_t marked_hwnd(void* e) noexcept {
    for (int i = 0; i < 256; ++i) if (g_marked[i] == e) return static_cast<std::uint32_t>(g_marked_hwnd[i]);
    return 0;
}
void mark(void* e) noexcept {
    for (int i = 0; i < 256; ++i) if (g_marked[i] == e) { g_marked_hwnd[i] = g_mark_hwnd; return; }   // made again for this window
    for (int i = 0; i < 256; ++i)
        if (!g_marked[i] && InterlockedCompareExchangePointer(&g_marked[i], e, nullptr) == nullptr) { g_marked_hwnd[i] = g_mark_hwnd; InterlockedIncrement64(&g_marks); InterlockedIncrement64(&g_marks_ever); return; }
}
void unmark(void* e) noexcept {
    for (auto& m : g_marked) if (m == e && InterlockedCompareExchangePointer(&m, nullptr, e) == e) InterlockedIncrement64(&g_unmarks);
}

// ---- probe state ----
// CBrushRenderingEffect::`vftable' is g_pin->brush_rendering_effect_vt (per build since 2026-12-03; 0x2C12D8 in 6060).
// The target effect brushes drawn lately, each with the pointers it holds in its first 64 words.
struct TargetBrush { void* brush; std::uintptr_t words[64]; };
TargetBrush g_target_brushes[8]; volatile LONG g_target_brush_next = 0;
TargetBrush g_other_brushes[8]; volatile LONG g_other_brush_next = 0;   // effect brushes of other windows
volatile LONG64 g_links[64][65];  // [state word][brush word, or 64 = the brush itself] -> links found only in a target brush
volatile LONG64 g_shared_links = 0;  // links whose pointer an other window's brush holds too

void remember(TargetBrush* ring, volatile LONG& next, void* brush) noexcept {
    for (int i = 0; i < 8; ++i) if (ring[i].brush == brush) return;
    LONG i = InterlockedIncrement(&next) & 7;
    std::memcpy(ring[i].words, brush, sizeof ring[i].words);
    ring[i].brush = brush;
}

bool held_by_other(std::uintptr_t v) noexcept {
    for (auto const& t : g_other_brushes) {
        if (!t.brush) continue;
        if (v == reinterpret_cast<std::uintptr_t>(t.brush)) return true;
        for (auto w : t.words) if (w == v) return true;
    }
    return false;
}
volatile DWORD g_mark_thread = 0;    // the DWM thread drawing a test window's effect brush right now
struct Noted { std::uint32_t vt; std::uintptr_t words[24]; };
Noted g_noted[64]; volatile LONG g_noted_next = 0; volatile LONG64 g_noted_total = 0;
void* volatile g_shaders[512]; volatile LONG g_shader_count = 0;   // ID3D11PixelShader* by creation order
volatile LONG64 g_noted_by_vt[8][2];                                  // command class (vtable) -> count, first 8 seen

// ---- swap state ----
constexpr std::uint64_t k_mica_pass_fnv = 0x8AD6764A0883A5D8ull;        // DWM's Mica pass, 3,408 bytes (6060)
constexpr std::uint64_t k_mica_transition_fnv = 0xE376C3682E02434Aull;  // its transition variant, 3,836 bytes
// The ID3D11PixelShader* DWM made for the passes we swap: Mica's pass, its transition, Acrylic's pass. Several of
// each: DWM makes multiple shaders of a kind. The last one made used to replace the one in use (development PC,
// 2026-12-02: at a File Explorer window's minimize DWM made a 3,072-byte variant recognised as Acrylic's pass; the
// 3,456-byte pass the windows draw with was no longer known, and no window had the fake glass from then on).
enum { P_MICA, P_MICA_TRANSITION, P_ACRYLIC, P_COUNT };
constexpr LONG k_pass_slots = 8;
void* volatile g_pass_ps[P_COUNT][k_pass_slots];
volatile LONG g_pass_made[P_COUNT];          // shaders of each kind seen made (the slots keep the last 8)
bool any_pass() noexcept { for (int k = 0; k < P_COUNT; ++k) if (g_pass_made[k]) return true; return false; }
const wchar_t* const k_pass_name[P_COUNT] = {L"Mica pass", L"Mica transition", L"Acrylic pass"};
volatile LONG64 g_pass_binds[P_COUNT], g_pass_swaps[P_COUNT], g_pass_cleared[P_COUNT];
ID3D11PixelShader* volatile g_clear_ps{};    // ours, for mica=clear
volatile LONG g_clear_ps_state = 0;          // 0 not tried, 1 being made, 2 made, 3 failed
volatile LONG g_pass_viewport[P_COUNT][4];   // the viewport at the last swap of each pass (x, y, width, height)
volatile LONG g_pass_target[P_COUNT][2];     // the bound render target's size then
int pass_of(void* ps) noexcept {
    if (!ps) return -1;
    for (int k = 0; k < P_COUNT; ++k) for (LONG s = 0; s < k_pass_slots; ++s) if (g_pass_ps[k][s] == ps) return k;
    return -1;
}

// DWM writes Mica's current values into its linked shaders, so the bytes (and an exact hash) change between runs.
// A Mica pass is recognised by its structure instead: DWM's sampler cbuffer (SamplerData) and the luminosity
// blend's weights 0.30, 0.59 and 0.11 as constants, in a shader of Mica's size range.
// Acrylic's pass (DWMSBT_TRANSIENTWINDOW, 3,456 bytes in 6060) has the same inputs and blend; it ends with a tint
// opacity mix instead of Mica's second luminosity step, so it holds the weights twice where Mica's pass holds them
// three times.
std::size_t occurrences(const unsigned char* data, std::size_t n, const void* what, std::size_t m) noexcept {
    std::size_t c = 0;
    for (std::size_t i = 0; i + m <= n; ++i) if (std::memcmp(data + i, what, m) == 0) ++c;
    return c;
}
bool contains(const unsigned char* data, std::size_t n, const void* what, std::size_t m) noexcept {
    for (std::size_t i = 0; i + m <= n; ++i) if (std::memcmp(data + i, what, m) == 0) return true;
    return false;
}
int pass_kind(const void* bytecode, std::size_t size) noexcept {   // -1 none, else P_MICA, P_MICA_TRANSITION, P_ACRYLIC
    if (size < 3000 || size > 4200) return -1;
    auto b = static_cast<const unsigned char*>(bytecode);
    static const char name[] = "SamplerData";
    static const float weights[3] = {0.300000012f, 0.589999974f, 0.109999999f};
    static const char weight_name[] = "g3_Weight";
    if (!contains(b, size, name, sizeof name - 1)) return -1;
    for (float w : weights) if (!contains(b, size, &w, sizeof w)) return -1;
    if (contains(b, size, weight_name, sizeof weight_name - 1)) return P_MICA_TRANSITION;
    return occurrences(b, size, &weights[1], sizeof weights[1]) >= 3 ? P_MICA : P_ACRYLIC;
}
ID3D11PixelShader* volatile g_test_ps{};     // ours, made on DWM's device at the first swap
volatile LONG g_test_ps_state = 0;           // 0 not tried, 1 being made, 2 made, 3 failed
// The device ours were made on (M6 S7, 2026-12-02). DWM makes a new device when it changes GPU (a display on another
// GPU, a hybrid laptop's switch, a GPU reset), and a shader or buffer of one device must never be bound on another's
// context. At a swap on another device, ours are made again there; the old ones are kept (never released while DWM may
// still hold them) and counted: a few small objects per device change.
ID3D11Device* volatile g_test_ps_device{};   // not a reference: compared only
ID3D11Device* volatile g_clear_ps_device{};
volatile LONG g_device_changes = 0;
ID3D11Device* device_of(ID3D11DeviceContext* dc) noexcept {
    ID3D11Device* d = nullptr; dc->GetDevice(&d);
    if (d) d->Release();   // the context holds it
    return d;
}
volatile LONG64 g_swaps = 0, g_swap_seen = 0;
ID3D11Buffer* volatile g_glass_frame{};      // ours: the window's rectangle for glass_ps.hlsl (b12)
volatile LONG g_window_rect[4];              // left, top, right, bottom in screen pixels, written by the worker
volatile LONG g_last_viewport[4];            // the viewport seen at the last swap (x, y, width, height)
struct MadeShader { std::size_t size; std::uint64_t fnv; };
Table g_swap_sizes;     // (render target width, height, viewport width, height) of swapped draws
Table g_swap_origins;   // (render target width, height, viewport x + 32768, y + 32768) of swapped draws
MadeShader g_made[64]; volatile LONG g_made_count = 0, g_made_told = 0;   // every pixel shader made while swapping
void* volatile g_made_ps[64];                                               // and its ID3D11PixelShader (diag=binds)
int g_made_kind[64];                                                      // and the pass it was recognised as, or -1

std::uint64_t fnv1a64(const void* data, std::size_t n) noexcept {
    std::uint64_t h = 14695981039346656037ull;
    for (std::size_t i = 0; i < n; ++i) { h ^= static_cast<const unsigned char*>(data)[i]; h *= 1099511628211ull; }
    return h;
}

int shader_index(void* ps) noexcept {
    LONG n = g_shader_count;
    for (LONG i = 0; i < n && i < 512; ++i) if (g_shaders[i] == ps) return i;
    return -1;
}

// Where the window lies in the bound target, for the glass shader's b12 (rectangle, then shape.x = 1 for none):
//   - a target of its monitor's size: the screen (the monitor's swap chain), the rectangle in its pixels;
//   - a smaller target the window fits in with a margin of at most 256 px each way: DWM's own surface for the window
//     while it opens (1584x961 around 1408x793 in the VM), the window centred;
//   - another target larger than 128 px each way: DWM's own surface for the window at another size. While a window
//     is maximized or restored, DWM draws one at its old size and one at its new (2560x1380 and 1116x883 in the VM)
// and crossfades them as it scales. The window fills it to reduce motion blur (2026-12-02: the restored
//     window had been drawn centred in its maximized surface, a smaller copy with its own stairs and rim, and the
//     surface at the restored size, smaller than the maximized rectangle, was drawn with no shape);
//   - else (the 64x64 one), or nothing known yet: no shape, plain glass.
volatile LONG g_monitor_rect[4];             // the largest target window's monitor, written by the worker
volatile LONG g_band = 0;                    // its title rows' height in px from its top (0: none found)
volatile LONG g_band_told = 0;
volatile LONG64 g_placed[4];                 // draws placed on the screen, centred, with no shape, filling the surface
volatile LONG64 g_placed_own = 0, g_placed_largest = 0;   // draws placed from their own window's entry, or the largest's
// Per window (2026-12-02, title bars: many target windows are drawn in one frame, each with its own rectangle, title
// rows and flags; before, every draw was placed from the largest target window's). Written by the worker (its
// listing every 500 ms, and a target window's moves as they happen); read by DWM's render thread, where a torn read
// misplaces one frame. flags: 1 dark, 2 the frosted stair untinted, 4 the title rows untinted, 16 the title rows clear.
// seq (code review D4, 2026-12-03): odd while the worker rewrites the entry. The render thread's copy is taken again
// if a write crossed it, so a window's identity and geometry always come from one update.
struct WinInfo { volatile LONG seq; volatile LONG hwnd; volatile LONG rect[4]; volatile LONG mon[4]; volatile LONG band; volatile LONG flags; volatile LONG inset[4]; };
constexpr LONG k_win_slots = 64;
WinInfo g_wins[k_win_slots]; volatile LONG g_win_count = 0;
// The worker's own lookup (it is the only writer).
WinInfo* win_of(std::uint32_t h) noexcept {
    if (!h) return nullptr;
    LONG n = g_win_count;
    for (LONG i = 0; i < n && i < k_win_slots; ++i) if (static_cast<std::uint32_t>(g_wins[i].hwnd) == h) return &g_wins[i];
    return nullptr;
}
void win_begin(WinInfo& e) noexcept { InterlockedIncrement(&e.seq); }   // odd: being written (a full barrier)
void win_end(WinInfo& e) noexcept { InterlockedIncrement(&e.seq); }     // even: complete
// The render thread's consistent copy of a target window's entry.
struct WinSnap { LONG rect[4], mon[4], band, flags; };
bool win_snapshot(std::uint32_t h, WinSnap& out) noexcept {
    if (!h) return false;
    const LONG n = g_win_count;
    for (LONG i = 0; i < n && i < k_win_slots; ++i) {
        WinInfo& w = g_wins[i];
        for (int attempt = 0; attempt < 8; ++attempt) {
            const LONG s1 = w.seq;
            if (s1 & 1) { YieldProcessor(); continue; }
            MemoryBarrier();
            const LONG hw = w.hwnd;
            for (int k = 0; k < 4; ++k) { out.rect[k] = w.rect[k]; out.mon[k] = w.mon[k]; }
            out.band = w.band; out.flags = w.flags;
            MemoryBarrier();
            if (w.seq != s1) continue;
            if (static_cast<std::uint32_t>(hw) == h) return true;
            break;   // another window's entry
        }
    }
    return false;
}
float g_diag_frame[4][8]; volatile LONG64 g_diag_flag8 = 0;   // diag=binds: the last frame written each way; frames with flag 8
// hwnd: the window whose effect is drawn (the marked effect's), 0 when not known: then the largest target window.
void place_window(float* f, LONG tw, LONG th, std::uint32_t hwnd) noexcept {
    LONG l, t, ww, wh, ml, mt, mw, mh, band, flags;
    if (WinSnap w; win_snapshot(hwnd, w)) {
        l = w.rect[0]; t = w.rect[1]; ww = w.rect[2] - l; wh = w.rect[3] - t;
        ml = w.mon[0]; mt = w.mon[1]; mw = w.mon[2] - ml; mh = w.mon[3] - mt;
        band = w.band; flags = w.flags; InterlockedIncrement64(&g_placed_own);
    } else {
        l = g_window_rect[0]; t = g_window_rect[1]; ww = g_window_rect[2] - l; wh = g_window_rect[3] - t;
        ml = g_monitor_rect[0]; mt = g_monitor_rect[1]; mw = g_monitor_rect[2] - ml; mh = g_monitor_rect[3] - mt;
        band = g_band; flags = (g_dark ? 1 : 0) | (g_plain ? 2 : 0) | (g_plain_title ? 4 : 0) | (g_clear_title ? 16 : 0);
        InterlockedIncrement64(&g_placed_largest);
    }
    int how;
    // The screen: the monitor's size, or (24H2, 2026-12-03) that size rounded up to 64 px, the target DWM renders a
    // GDI screen capture into (2560x1472 for 2560x1440). Taken for a surface, a screenshot showed the soft gradient.
    const auto up64 = [](LONG v) { return (v + 63) & ~63L; };
    const bool screen = (tw == mw || tw == up64(mw)) && (th == mh || th == up64(mh));
    if (tw < 0 || screen) { how = 0; l -= tw < 0 ? 0 : ml; t -= tw < 0 ? 0 : mt; }
    else if (ww > 0 && wh > 0 && tw >= ww && th >= wh && tw - ww <= 512 && th - wh <= 512) { how = 1; l = (tw - ww) / 2; t = (th - wh) / 2; }
    else if (tw > 128 && th > 128) { how = 3; l = 0; t = 0; ww = tw; wh = th; }
    else how = 2;
    f[0] = static_cast<float>(l); f[1] = static_cast<float>(t); f[2] = static_cast<float>(l + ww); f[3] = static_cast<float>(t + wh);
    // shape: x = 1 for no shape; y = the title rows' height from the window's top (px, 0 = none: all frosted);
    // z = the shader's extra blur below them (px, 0 = none).
    // w: flags, 1 dark, 2 the frosted stair untinted, 4 the title rows untinted.
    // The window's own surfaces (centred, or filled: only while it opens, is maximized or restored) are drawn with a
    // flat backdrop (flag 8: the shader's mean colour, tinted as the frosted stair). DWM stretches and crossfades
    // them for about 200 ms with the backdrop they were drawn with, and any detail in it showed that stretch as a
    // smear even with the backdrop fully frosted (2026-12-02). The stairs and the frost
    // come back when the window is drawn on the screen again.
    // With the title rows clear (flag 16, the glass mode), the surfaces keep the title rows too, so that they stay
    // clear while DWM animates the window.
    const bool surface = how == 1 || how == 3;
    f[4] = how == 2 ? 1.0f : 0.0f; f[5] = surface && !(flags & 16) ? 0.0f : static_cast<float>(band); f[6] = frost_extra();
    f[7] = static_cast<float>(flags | (surface ? 8 : 0));
    InterlockedIncrement64(&g_placed[how]);
    if (g_diag_binds) {   // test only: what the frame holds, by the way it was placed
        float* last = g_diag_frame[how];
        for (int k = 0; k < 8; ++k) last[k] = f[k];
        if ((flags | (surface ? 8 : 0)) & 8) InterlockedIncrement64(&g_diag_flag8);
    }
}
static_assert(sizeof g_placed / sizeof g_placed[0] == 4, "place_window's four ways");

bool held_by_noted(const void* state) noexcept {
    auto p = reinterpret_cast<std::uintptr_t>(state);
    for (auto const& n : g_noted) for (auto w : n.words) if (w == p) return true;
    return false;
}

HRESULT render_detour(void* visual, void* ctx, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    InterlockedIncrement64(&g_calls);
    auto original = reinterpret_cast<RenderContent>(g_hooks[H_RENDER].original);
    HRESULT hr = 0;
    void* content = *reinterpret_cast<void**>(static_cast<unsigned char*>(visual) + g_pin->visual_content_offset);
    if (!content) {
        hr = original(visual, ctx, r8, r9);
    } else {
        std::uint32_t vt = rva_of(content);
        bool effect = is_effect_brush(vt);
        std::uintptr_t hwnd = effect ? window_of(visual) : 0;   // the walk only for effect brushes
        if (effect && !hwnd) InterlockedIncrement64(&g_no_window);
        bool target = g_hide && hwnd && is_target(static_cast<std::uint32_t>(hwnd));
        if (g_mode == Mode::probe && effect && !target) remember(g_other_brushes, g_other_brush_next, content);
        count(g_contents, (static_cast<LONG64>(vt) << 32) | static_cast<std::uint32_t>(hwnd), target);
        if (!target) hr = original(visual, ctx, r8, r9);
        else if (swapping()) {
            g_mark_hwnd = static_cast<LONG>(hwnd);
            g_mark_thread = GetCurrentThreadId();   // effects the factory makes now belong to this target window
            hr = original(visual, ctx, r8, r9);
            g_mark_thread = 0;
        }
        else if (g_mode == Mode::probe) {
            remember(g_target_brushes, g_target_brush_next, content);
            g_mark_thread = GetCurrentThreadId();
            hr = original(visual, ctx, r8, r9);
            g_mark_thread = 0;
        } else if (g_mode == Mode::color) {
            const float* size = reinterpret_cast<const float*>(static_cast<unsigned char*>(visual) + g_pin->visual_size_offset);
            if (size[0] > 0 && size[1] > 0 && size[0] < 32768 && size[1] < 32768) {
                static const float test_colour[4] = {1.0f, 0.0f, 0.8f, 0.55f};   // translucent magenta
                RectF r{0, 0, size[0], size[1]};
                RectSpan span{1, &r};
                hr = g_fill_rects(ctx, &span, test_colour);
            }
        }   // Mode::hide: nothing drawn
    }
    InterlockedDecrement(&g_active);
    return hr;
}

HRESULT add_batch_detour(void* self, void** command, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    if (g_mark_thread && g_mark_thread == GetCurrentThreadId() && command && *command) {
        LONG i = InterlockedIncrement(&g_noted_next) & 63;
        Noted& n = g_noted[i];
        n.vt = rva_of(*command);
        std::memcpy(n.words, *command, sizeof n.words);
        InterlockedIncrement64(&g_noted_total);
        for (auto& slot : g_noted_by_vt) {
            LONG64 k = slot[0];
            if (k == 0) k = InterlockedCompareExchange64(&slot[0], n.vt, 0);
            if (k == 0 || k == n.vt) { InterlockedIncrement64(&slot[1]); break; }
        }
    }
    HRESULT hr = reinterpret_cast<AddBatchCommand>(g_hooks[H_ADD_BATCH].original)(self, command, r8, r9);
    InterlockedDecrement(&g_active);
    return hr;
}

// diag=binds (test only, 2026-12-03): what a swapped pass samples. texture0's size by the target's, counted; and, once
// a report, DWM's UV clamp rectangle (SamplerData's first float4, b0) read back through a 16-byte staging copy, with
// that draw's texture0 and target sizes. The clamp rectangle times texture0's size is how many backdrop texels the
// window's backdrop has.
Table g_diag_tex;   // (target width, height, texture0 width, height) of swapped draws
ID3D11Buffer* g_diag_staging{};
volatile LONG g_diag_clamp_want = 1;        // set by the worker each report; the next swapped draw reads the rectangle
float g_diag_clamp[4]; volatile LONG g_diag_clamp_info[5];   // rectangle; texture0 w, h, target w, h, pass
volatile LONG g_diag_dumps = 0, g_diag_dump_want = 1;
void diag_dump(ID3D11DeviceContext* dc, ID3D11Texture2D* tex, const D3D11_TEXTURE2D_DESC& td) noexcept {
    ID3D11Device* device = nullptr; dc->GetDevice(&device);
    if (!device) return;
    D3D11_TEXTURE2D_DESC sd = td; sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0; sd.MipLevels = 1; sd.ArraySize = 1; sd.SampleDesc.Count = 1; sd.SampleDesc.Quality = 0;
    ID3D11Texture2D* staging = nullptr;
    if (td.SampleDesc.Count == 1 && SUCCEEDED(device->CreateTexture2D(&sd, nullptr, &staging))) {
        dc->CopySubresourceRegion(staging, 0, 0, 0, 0, tex, 0, nullptr);
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(dc->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
            wchar_t path[MAX_PATH]; swprintf(path, MAX_PATH, L"%ls\\tex0-%ld.raw", lg_dwm::k_data_dir, g_diag_dumps);
            HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                const std::uint32_t head[4] = {td.Width, td.Height, static_cast<std::uint32_t>(td.Format), m.RowPitch};
                DWORD w; WriteFile(f, head, sizeof head, &w, nullptr);
                WriteFile(f, m.pData, m.RowPitch * td.Height, &w, nullptr);
                CloseHandle(f);
            }
            dc->Unmap(staging, 0);
            InterlockedIncrement(&g_diag_dumps);
        }
        staging->Release();
    }
    device->Release();
}
void diag_backdrop(ID3D11DeviceContext* dc, LONG tw, LONG th, int pass) noexcept {
    ID3D11ShaderResourceView* srv = nullptr; dc->PSGetShaderResources(0, 1, &srv);
    LONG xw = -1, xh = -1;
    if (srv) {
        ID3D11Resource* res = nullptr; srv->GetResource(&res);
        ID3D11Texture2D* tex = nullptr;
        if (res && SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex)))) {
            D3D11_TEXTURE2D_DESC td{}; tex->GetDesc(&td); xw = static_cast<LONG>(td.Width); xh = static_cast<LONG>(td.Height);
            if (g_diag_texture && tw > 64 && td.Width >= 256 && g_diag_dumps < 3 && g_diag_dump_want && InterlockedExchange(&g_diag_dump_want, 0))
                diag_dump(dc, tex, td);
            tex->Release();
        }
        if (res) res->Release();
        srv->Release();
    }
    ::count(g_diag_tex, (static_cast<LONG64>(tw & 0xFFFF) << 48) | (static_cast<LONG64>(th & 0xFFFF) << 32) | ((static_cast<LONG64>(xw) & 0xFFFF) << 16) | (static_cast<LONG64>(xh) & 0xFFFF), false);
    if (tw <= 64 || !g_diag_clamp_want || InterlockedExchange(&g_diag_clamp_want, 0) == 0) return;   // a draw on the screen
    ID3D11Buffer* cb = nullptr; dc->PSGetConstantBuffers(0, 1, &cb);
    if (!cb) return;
    if (!g_diag_staging) {
        ID3D11Device* device = nullptr; dc->GetDevice(&device);
        D3D11_BUFFER_DESC bd{}; bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_STAGING; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (device) { device->CreateBuffer(&bd, nullptr, &g_diag_staging); device->Release(); }
    }
    if (g_diag_staging) {
        D3D11_BOX box{0, 0, 0, 16, 1, 1};
        dc->CopySubresourceRegion(g_diag_staging, 0, 0, 0, 0, cb, 0, &box);
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(dc->Map(g_diag_staging, 0, D3D11_MAP_READ, 0, &m))) {
            std::memcpy(g_diag_clamp, m.pData, 16); dc->Unmap(g_diag_staging, 0);
            g_diag_clamp_info[0] = xw; g_diag_clamp_info[1] = xh; g_diag_clamp_info[2] = tw; g_diag_clamp_info[3] = th; g_diag_clamp_info[4] = pass;
        }
    }
    cb->Release();
}

// After an effect state is bound on a batch context (self): its pixel shader is on the device context now.
void after_state_bound(void* self, void* state) noexcept {
    if (state && swapping()) {
        auto dc = *reinterpret_cast<ID3D11DeviceContext**>(static_cast<unsigned char*>(self) + g_pin->batch_context_device_context_offset);
        if (g_diag_binds && dc) {
            InterlockedIncrement64(&g_db_calls);
            const std::uint32_t vt = rva_of(state); const bool brush = vt == g_pin->brush_rendering_effect_vt, marked = is_marked(state);
            ID3D11PixelShader* ps = nullptr; dc->PSGetShader(&ps, nullptr, nullptr); const int pass = pass_of(ps);
            if (brush) { InterlockedIncrement64(&g_db_brush); if (pass >= 0) InterlockedIncrement64(&g_db_brush_pass); else g_db_brush_ps = ps; }
            if (marked) { InterlockedIncrement64(&g_db_marked); g_db_marked_vt = static_cast<LONG>(vt); if (brush) InterlockedIncrement64(&g_db_marked_brush);
                          if (pass >= 0) InterlockedIncrement64(&g_db_marked_pass); else g_db_marked_ps = ps; }
            if (ps) ps->Release();
        }
        if (dc && any_pass() && rva_of(state) == g_pin->brush_rendering_effect_vt) {
            ID3D11PixelShader* ps = nullptr;
            dc->PSGetShader(&ps, nullptr, nullptr);
            bool linked = !g_link || is_marked(state);
            int pass = pass_of(ps);
            if (pass >= 0) { InterlockedIncrement64(linked ? &g_marked_binds : &g_unmarked_binds); InterlockedIncrement64(&g_pass_binds[pass]); }
            bool chosen = !g_pass_mask || (g_pass_mask & (pass == P_ACRYLIC ? 2u : 1u));
            if (g_mica_clear && pass >= 0 && pass != P_ACRYLIC && linked) {
                // Made again on another device (above, g_test_ps_device).
                const LONG cs = g_clear_ps_state;
                if ((cs == 2 || cs == 3) && device_of(dc) != g_clear_ps_device && InterlockedCompareExchange(&g_clear_ps_state, 0, cs) == cs)
                    InterlockedIncrement(&g_device_changes);
                if (g_clear_ps_state == 0 && InterlockedCompareExchange(&g_clear_ps_state, 1, 0) == 0) {
                    ID3D11Device* device = nullptr;
                    dc->GetDevice(&device);
                    ID3D11PixelShader* mine = nullptr;
                    HRESULT made = device ? device->CreatePixelShader(lg_clear_ps, sizeof lg_clear_ps, nullptr, &mine) : E_FAIL;
                    g_clear_ps_device = device;
                    if (device) device->Release();
                    if (SUCCEEDED(made)) { g_clear_ps = mine; g_clear_ps_state = 2; } else g_clear_ps_state = 3;
                }
                if (g_clear_ps_state == 2 && g_hide) { dc->PSSetShader(g_clear_ps, nullptr, 0); InterlockedIncrement64(&g_pass_cleared[pass]); }
            } else if (pass >= 0 && linked && chosen) {
                InterlockedIncrement64(&g_swap_seen);
                // DWM on another device than ours were made on: ours made again there (g_test_ps_device).
                const LONG ts = g_test_ps_state;
                if ((ts == 2 || ts == 3) && device_of(dc) != g_test_ps_device && InterlockedCompareExchange(&g_test_ps_state, 0, ts) == ts)
                    InterlockedIncrement(&g_device_changes);
                if (g_test_ps_state == 0 && InterlockedCompareExchange(&g_test_ps_state, 1, 0) == 0) {
                    ID3D11Device* device = nullptr;
                    dc->GetDevice(&device);
                    g_test_ps_device = device;
                    ID3D11PixelShader* mine = nullptr;
                    HRESULT made = !device ? E_FAIL : g_mode == Mode::glass ? device->CreatePixelShader(lg_glass_ps, sizeof lg_glass_ps, nullptr, &mine)
                                                    : g_mode == Mode::fake ? device->CreatePixelShader(lg_fake_ps, sizeof lg_fake_ps, nullptr, &mine)
                                                                       : device->CreatePixelShader(lg_swap_test_ps, sizeof lg_swap_test_ps, nullptr, &mine);
                    if (device) device->Release();
                    if (SUCCEEDED(made) && glassy() && device) {
                        D3D11_BUFFER_DESC desc{32, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
                        ID3D11Buffer* cb = nullptr;
                        if (SUCCEEDED(device->CreateBuffer(&desc, nullptr, &cb))) g_glass_frame = cb; else { mine->Release(); mine = nullptr; made = E_FAIL; }
                    }
                    if (SUCCEEDED(made)) { g_test_ps = mine; g_test_ps_state = 2; } else g_test_ps_state = 3;
                }
                if (g_test_ps_state == 2 && g_hide) {
                    if (g_glass_frame) {
                        D3D11_MAPPED_SUBRESOURCE m{};
                        if (SUCCEEDED(dc->Map(g_glass_frame, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                            float* f = static_cast<float*>(m.pData);
                            D3D11_VIEWPORT vp{}; UINT count = 1;
                            dc->RSGetViewports(&count, &vp);

                            g_last_viewport[0] = static_cast<LONG>(vp.TopLeftX); g_last_viewport[1] = static_cast<LONG>(vp.TopLeftY);
                            g_last_viewport[2] = static_cast<LONG>(vp.Width); g_last_viewport[3] = static_cast<LONG>(vp.Height);
                            for (int k = 0; k < 4; ++k) g_pass_viewport[pass][k] = g_last_viewport[k];
                            ID3D11RenderTargetView* rtv = nullptr;
                            dc->OMGetRenderTargets(1, &rtv, nullptr);
                            LONG tw = -1, th = -1;   // the bound target's size, if known
                            if (rtv) {
                                ID3D11Resource* res = nullptr; rtv->GetResource(&res);
                                ID3D11Texture2D* tex = nullptr;
                                if (res && SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex)))) {
                                    D3D11_TEXTURE2D_DESC td{}; tex->GetDesc(&td);
                                    tw = static_cast<LONG>(td.Width); th = static_cast<LONG>(td.Height);
                                    g_pass_target[pass][0] = static_cast<LONG>(td.Width); g_pass_target[pass][1] = static_cast<LONG>(td.Height);
                                    // Which targets and viewports the swapped draws go to (sizes, then origins).
                                    ::count(g_swap_sizes, (static_cast<LONG64>(td.Width & 0xFFFF) << 48) | (static_cast<LONG64>(td.Height & 0xFFFF) << 32)
                                                        | ((static_cast<LONG64>(vp.Width) & 0xFFFF) << 16) | (static_cast<LONG64>(vp.Height) & 0xFFFF), false);
                                    ::count(g_swap_origins, (static_cast<LONG64>(td.Width & 0xFFFF) << 48) | (static_cast<LONG64>(td.Height & 0xFFFF) << 32)
                                                          | ((static_cast<LONG64>(vp.TopLeftX + 32768) & 0xFFFF) << 16) | (static_cast<LONG64>(vp.TopLeftY + 32768) & 0xFFFF), false);
                                    tex->Release();
                                }
                                if (res) res->Release();
                                rtv->Release();
                            }
                            if (g_diag_binds) diag_backdrop(dc, tw, th, pass);
                            place_window(f, tw, th, linked ? marked_hwnd(state) : 0);
                            dc->Unmap(g_glass_frame, 0);
                        }
                        ID3D11Buffer* cbs[1] = {g_glass_frame};
                        dc->PSSetConstantBuffers(LG_FRAME_SLOT_INDEX, 1, cbs);   // a slot DWM's batch does not set
                    }
                    dc->PSSetShader(g_test_ps, nullptr, 0);
                    InterlockedIncrement64(&g_swaps); InterlockedIncrement64(&g_pass_swaps[pass]);
                }
            }
            if (ps) ps->Release();
        }
    } else if (state) {
        auto dc = *reinterpret_cast<ID3D11DeviceContext**>(static_cast<unsigned char*>(self) + g_pin->batch_context_device_context_offset);
        int index = -2;
        if (dc) {
            ID3D11PixelShader* ps = nullptr;
            dc->PSGetShader(&ps, nullptr, nullptr);
            index = ps ? shader_index(ps) : -2;
            if (ps) ps->Release();
        }
        bool matched = held_by_noted(state);
        if (rva_of(state) == g_pin->brush_rendering_effect_vt) {
            // Does this effect state hold a target brush, or a pointer that a target brush holds?
            auto words = static_cast<const std::uintptr_t*>(state);
            for (int w = 0; w < 64; ++w) {
                std::uintptr_t v = words[w];
                if (v < 0x10000 || (v & 7)) continue;
                for (auto const& t : g_target_brushes) {
                    if (!t.brush) continue;
                    int at = -1;
                    if (v == reinterpret_cast<std::uintptr_t>(t.brush)) at = 64;
                    else for (int bw = 0; bw < 64; ++bw) if (t.words[bw] == v) { at = bw; break; }
                    if (at < 0) continue;
                    if (held_by_other(v)) InterlockedIncrement64(&g_shared_links);
                    else { InterlockedIncrement64(&g_links[w][at]); matched = true; }
                    break;
                }
            }
        }
        LONG64 key = (static_cast<LONG64>(rva_of(state)) << 32) | (static_cast<std::uint32_t>(index & 0xFFFF) << 1) | (matched ? 1 : 0);
        count(g_states, key, matched);
    }
}
// 22621: CD3DBatchExecutionContext::SetRenderingEffectState(this = the batch context, the effect state).
HRESULT set_state_detour(void* self, void* state, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    HRESULT hr = reinterpret_cast<SetEffectState>(g_hooks[H_SET_STATE].original)(self, state, r8, r9);
    after_state_bound(self, state);
    InterlockedDecrement(&g_active);
    return hr;
}
// 26100 (2026-12-03): CBrushRenderingEffect::SetStateOnDevice(this = the effect, the batch context, unsigned*). There
// CDrawListEntryBatch::Render binds effects itself (SetRenderingEffectState inlined), and SetRenderingEffectState is
// left only on RenderLoop<0>'s path; both call this, which binds the pixel shader (the context's PSSetShader).
HRESULT effect_state_detour(void* effect, void* self, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    HRESULT hr = reinterpret_cast<SetEffectState>(g_hooks[H_SET_STATE].original)(effect, self, r8, r9);
    after_state_bound(self, effect);
    InterlockedDecrement(&g_active);
    return hr;
}

// diag=binds on 26100 (test only, 2026-12-03): CCommonRenderingEffect::SetStateOnDevice, the other effect bind that
// CDrawListEntryBatch::Render calls. What it leaves bound, on the device of the Acrylic pass: the pixel shader (a pass,
// one made since the attach, or another), texture0's size and the render target's, counted.
constexpr lg_dwm::DwmcoreEntry k_diag_common_26100{0x00036210u, {0x40,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x48,0x8D,0xAC,0x24,0x38,0xFF,0xFF,0xFF}, 17};
Table g_diag_common;   // (kind + 2, render target w, h, texture0 w, h) -> binds; kind: pass, 8 + made index, or -1
volatile LONG64 g_diag_common_calls = 0;
void* volatile g_diag_common_other{};   // the last pixel shader bound there that is not one made since the attach
std::uint32_t texture_size(ID3D11Resource* res) noexcept {
    ID3D11Texture2D* tex = nullptr; std::uint32_t r = 0;
    if (res && SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex)))) {
        D3D11_TEXTURE2D_DESC td{}; tex->GetDesc(&td); r = ((td.Width & 0xFFFF) << 16) | (td.Height & 0xFFFF); tex->Release();
    }
    return r;
}
HRESULT common_state_detour(void* effect, void* rdx, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    HRESULT hr = reinterpret_cast<SetEffectState>(g_hooks[H_DIAG_COMMON].original)(effect, rdx, r8, r9);
    InterlockedIncrement64(&g_diag_common_calls);
    auto pass_ps = static_cast<ID3D11PixelShader*>(g_pass_ps[P_ACRYLIC][0]);
    ID3D11Device* device = nullptr; ID3D11DeviceContext* dc = nullptr;
    if (pass_ps) { pass_ps->GetDevice(&device); if (device) { device->GetImmediateContext(&dc); device->Release(); } }
    if (dc) {
        ID3D11PixelShader* ps = nullptr; dc->PSGetShader(&ps, nullptr, nullptr);
        int kind = pass_of(ps);
        if (kind < 0 && ps) {
            const LONG n = g_made_count < 64 ? g_made_count : 64;
            for (LONG i = 0; i < n; ++i) if (g_made_ps[i] == ps) { kind = 8 + i; break; }
            if (kind < 0) g_diag_common_other = ps;
        }
        ID3D11ShaderResourceView* srv = nullptr; dc->PSGetShaderResources(0, 1, &srv);
        std::uint32_t x = 0;
        if (srv) { ID3D11Resource* res = nullptr; srv->GetResource(&res); x = texture_size(res); if (res) res->Release(); srv->Release(); }
        ID3D11RenderTargetView* rtv = nullptr; dc->OMGetRenderTargets(1, &rtv, nullptr);
        std::uint32_t t = 0;
        if (rtv) { ID3D11Resource* res = nullptr; rtv->GetResource(&res); t = texture_size(res); if (res) res->Release(); rtv->Release(); }
        ::count(g_diag_common, (static_cast<LONG64>((kind + 2) & 0xFF) << 56) | (static_cast<LONG64>((t >> 16) & 0xFFF) << 44) |
                               (static_cast<LONG64>(t & 0xFFF) << 32) | static_cast<LONG64>(x), false);
        if (ps) ps->Release();
        dc->Release();
    }
    InterlockedDecrement(&g_active);
    return hr;
}

HRESULT effect_create_detour(void* factory, const void* desc, void** out, void* r9) {
    InterlockedIncrement(&g_active);
    HRESULT hr = reinterpret_cast<EffectCreate>(g_hooks[H_EFFECT_CREATE].original)(factory, desc, out, r9);
    if (SUCCEEDED(hr) && out && *out && g_mark_thread && g_mark_thread == GetCurrentThreadId()) mark(*out);
    InterlockedDecrement(&g_active);
    return hr;
}

void* effect_delete_detour(void* effect, void* flags, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    unmark(effect);   // before DWM frees it: a recycled address must never carry the mark to another window
    void* r = reinterpret_cast<EffectDelete>(g_hooks[H_EFFECT_DELETE].original)(effect, flags, r8, r9);
    InterlockedDecrement(&g_active);
    return r;
}

HRESULT ps_create_detour(void* device, const void* bytecode, std::size_t size, void** out) {
    InterlockedIncrement(&g_active);
    HRESULT hr = reinterpret_cast<PixelShaderCreate>(g_hooks[H_PS_CREATE].original)(device, bytecode, size, out);
    if (SUCCEEDED(hr) && out && *out && swapping()) {
        std::uint64_t h = fnv1a64(bytecode, size);
        LONG n = InterlockedIncrement(&g_made_count) - 1;
        if (n < 64) { g_made[n] = {size, h}; g_made_ps[n] = *reinterpret_cast<void**>(static_cast<unsigned char*>(*out) + g_pin->pixel_shader_object_offset); }
        void* ps = *reinterpret_cast<void**>(static_cast<unsigned char*>(*out) + g_pin->pixel_shader_object_offset);
        int kind = (h == k_mica_pass_fnv) ? P_MICA : (h == k_mica_transition_fnv) ? P_MICA_TRANSITION : pass_kind(bytecode, size);
        if (kind >= 0) { const LONG slot = InterlockedIncrement(&g_pass_made[kind]) - 1; g_pass_ps[kind][slot % k_pass_slots] = ps; }
        if (n < 64) g_made_kind[n] = kind;
    }
    if (SUCCEEDED(hr) && out && *out && g_shader_count < 512 &&
        (g_mode == Mode::probe || (g_diag_shaders && size >= 3000 && size <= 4200))) {
        void* ps = *reinterpret_cast<void**>(static_cast<unsigned char*>(*out) + g_pin->pixel_shader_object_offset);
        LONG i = InterlockedIncrement(&g_shader_count) - 1;
        g_shaders[i] = ps;
        // Shader creation is rare; writing the bytecode here costs one small file per shader.
        wchar_t path[MAX_PATH]; swprintf(path, MAX_PATH, L"%ls\\ps-%03ld-%zu.cso", g_ps_dir, i, size);
        HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, bytecode, static_cast<DWORD>(size), &w, nullptr); CloseHandle(f); }
    }
    InterlockedDecrement(&g_active);
    return hr;
}

// ---- inactive=keep: udwm's choice of the inactive fallback ----
void* volatile g_backdrop_window{};      // the CTopLevelWindow whose UpdateSystemBackdropVisual runs now
volatile DWORD g_backdrop_thread = 0;    // on this thread
volatile LONG64 g_backdrop_updates = 0, g_backdrop_states[4], g_kept = 0, g_kept_unlisted = 0;
volatile LONG g_kept_hwnd = 0, g_seen_hwnd = 0;

std::uint32_t udwm_hwnd(void* window) noexcept {
    auto data = *reinterpret_cast<unsigned char**>(static_cast<unsigned char*>(window) + g_udwm_pin->window_data_offset);
    return data ? static_cast<std::uint32_t>(*reinterpret_cast<std::uintptr_t*>(data + g_udwm_pin->window_data_hwnd_offset)) : 0;
}

HRESULT update_backdrop_detour(void* window, void* rdx, void* r8, void* r9) {
    InterlockedIncrement(&g_active);
    InterlockedIncrement64(&g_backdrop_updates);
    void* prev_window = g_backdrop_window; DWORD prev_thread = g_backdrop_thread;
    g_backdrop_window = window; g_backdrop_thread = GetCurrentThreadId();
    HRESULT hr = reinterpret_cast<UpdateBackdrop>(g_hooks[H_UDWM_UPDATE].original)(window, rdx, r8, r9);
    g_backdrop_window = prev_window; g_backdrop_thread = prev_thread;
    InterlockedDecrement(&g_active);
    return hr;
}

HRESULT backdrop_set_state_detour(void* backdrop, int state, std::uintptr_t dark, void* r9) {
    InterlockedIncrement(&g_active);
    if (state >= 0 && state < 4) InterlockedIncrement64(&g_backdrop_states[state]);
    if (state == 2 && g_hide && g_backdrop_window && g_backdrop_thread == GetCurrentThreadId()) {
        std::uint32_t hwnd = udwm_hwnd(g_backdrop_window);
        g_seen_hwnd = static_cast<LONG>(hwnd);
        // Not yet listed, but opted in: the helper marks a window and switches it to Acrylic, and DWM's first SetState
        // for it can come before the worker's refresh. Its inactive colour then stays until the window's next
        // activation change (seen on 24H2, 2026-12-03: a flat grey title bar).
        bool keep = hwnd && is_target(hwnd);
        if (hwnd && !keep) {
            HWND h = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(hwnd));
            wchar_t cls[64] = L"";
            if (IsWindow(h) && GetClassNameW(h, cls, 64) && opted_in(h, cls)) { keep = true; InterlockedIncrement64(&g_kept_unlisted); }
        }
        if (keep) { state = 1; InterlockedIncrement64(&g_kept); g_kept_hwnd = static_cast<LONG>(hwnd); }
    }
    HRESULT hr = reinterpret_cast<BackdropSetState>(g_hooks[H_UDWM_SET_STATE].original)(backdrop, state, dark, r9);
    InterlockedDecrement(&g_active);
    return hr;
}

// ---- blur=probe: DWM's own blurs, and which effect gives each its amount ----
volatile LONG64 g_blur_calls = 0, g_blur_marked_calls = 0;
// key: (effect vtable RVA << 32) | GetBlurParams RVA; flagged: on the thread drawing a target window's brush
Table g_blurs;
volatile std::uintptr_t g_blur_vt_raw = 0, g_blur_fn_raw = 0;

void name_address(std::uintptr_t a, wchar_t* out, int n) noexcept {
    HMODULE m = nullptr; wchar_t path[MAX_PATH] = L"?";
    if (a && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCWSTR>(a), &m) && m) GetModuleFileNameW(m, path, MAX_PATH);
    const wchar_t* leaf = wcsrchr(path, L'\\');
    swprintf(out, n, L"%ls+0x%llX", leaf ? leaf + 1 : path, static_cast<unsigned long long>(a - reinterpret_cast<std::uintptr_t>(m)));
}

// blur=<n>: top-level windows whose system backdrop is Acrylic, as 32-bit handle values. Written by the worker only.
volatile LONG g_acrylic[64]; volatile LONG g_acrylic_count = 0;
volatile DWORD g_light_thread = 0;   // the DWM thread inside ExecuteBlur for an Acrylic window right now
volatile LONG64 g_light_blurs = 0, g_light_params = 0, g_other_blurs = 0, g_no_visual_blurs = 0;
volatile LONG g_light_hwnd = 0;
volatile LONG g_other_hwnd = 0;   // the window of the last blur that kept DWM's amount (diagnostic, 2026-12-02)
volatile LONG64 g_unlisted_target_blurs = 0, g_refresh_signals = 0;

bool is_acrylic(std::uint32_t hwnd) noexcept {
    LONG n = g_acrylic_count;
    for (LONG i = 0; i < n && i < 64; ++i) if (static_cast<std::uint32_t>(g_acrylic[i]) == hwnd) return true;
    return false;
}

// The window ExecuteBlur blurs for: its drawing context's current visual, found as DWM finds it. On 22621 that is the
// object at ctx+0x18, vtable slot +0x20, called only when that slot is CDrawingContext::GetCurrentVisual (a leaf that
// only reads); on 26100 ExecuteBlur calls GetCurrentVisual(ctx) itself (g_pin->current_visual_direct).
std::uint32_t blur_window(void* ctx) noexcept {
    if (!ctx || !g_current_visual) return 0;
    if (g_pin->current_visual_direct) {
        void* visual = g_current_visual(ctx);
        return visual ? static_cast<std::uint32_t>(window_of(visual)) : 0;
    }
    void* object = static_cast<unsigned char*>(ctx) + 0x18;
    auto vt = *static_cast<const std::uintptr_t*>(object);
    if (!vt || *reinterpret_cast<const std::uintptr_t*>(vt + 0x20) != reinterpret_cast<std::uintptr_t>(g_current_visual)) return 0;
    void* visual = g_current_visual(object);
    return visual ? static_cast<std::uint32_t>(window_of(visual)) : 0;
}

void get_blur_params_detour(void* instance, unsigned subgraph, float* deviation, int* optimization, int* border, void* a6) {
    InterlockedIncrement(&g_active);
    reinterpret_cast<GetBlurParams>(g_hooks[H_WUC_BLUR_PARAMS].original)(instance, subgraph, deviation, optimization, border, a6);
    if (g_light_thread && g_light_thread == GetCurrentThreadId() && deviation && *deviation > g_blur_amount) {
        *deviation = g_blur_amount;
        InterlockedIncrement64(&g_light_params);
    }
    InterlockedDecrement(&g_active);
}

HRESULT execute_blur_detour(void* technique, void* ctx, void* r8, void* r9, void* a5, void* a6) {
    InterlockedIncrement(&g_active);
    InterlockedIncrement64(&g_blur_calls);
    bool marked = g_mark_thread && g_mark_thread == GetCurrentThreadId();
    if (marked) InterlockedIncrement64(&g_blur_marked_calls);
    bool light = false;
    if (g_blur_amount > 0 && g_hide) {
        std::uint32_t hwnd = blur_window(ctx);
        if (!hwnd) InterlockedIncrement64(&g_no_visual_blurs);
        else if (is_acrylic(hwnd)) { light = true; g_light_hwnd = static_cast<LONG>(hwnd); InterlockedIncrement64(&g_light_blurs); }
        else {
            InterlockedIncrement64(&g_other_blurs); g_other_hwnd = static_cast<LONG>(hwnd);   // named by the worker
            if (is_target(hwnd)) InterlockedIncrement64(&g_unlisted_target_blurs);   // a target not (yet) listed as Acrylic
        }
    }
    auto fragment = *reinterpret_cast<unsigned char**>(static_cast<unsigned char*>(technique) + 8);
    void* effect = fragment ? *reinterpret_cast<void**>(fragment) : nullptr;
    if (effect) {
        auto vt = *static_cast<const std::uintptr_t*>(effect);
        auto fn = *reinterpret_cast<const std::uintptr_t*>(vt + 0x30);
        std::uint32_t vt_rva = (vt >= g_core && vt < g_core_end) ? static_cast<std::uint32_t>(vt - g_core) : 0xFFFFFFFFu;
        std::uint32_t fn_rva = (fn >= g_core && fn < g_core_end) ? static_cast<std::uint32_t>(fn - g_core) : 0xFFFFFFFFu;
        count(g_blurs, (static_cast<LONG64>(vt_rva) << 32) | fn_rva, marked);
        if (vt_rva == 0xFFFFFFFFu) { g_blur_vt_raw = vt; g_blur_fn_raw = fn; }   // outside dwmcore: named by the worker
    }
    if (light) g_light_thread = GetCurrentThreadId();
    HRESULT hr = reinterpret_cast<ExecuteBlur>(g_hooks[H_EXEC_BLUR].original)(technique, ctx, r8, r9, a5, a6);
    if (light) g_light_thread = 0;
    InterlockedDecrement(&g_active);
    return hr;
}

// ---- the worker -----------------------------------------------------------------------------------------------

BOOL CALLBACK collect_child(HWND h, LPARAM) {
    LONG n = g_target_count;
    if (n >= 128) return FALSE;
    g_targets[n] = static_cast<LONG>(reinterpret_cast<std::uintptr_t>(h));
    g_target_count = n + 1;
    return TRUE;
}

RECT g_largest_rect{}; long long g_largest_area = 0;   // the largest visible target window this refresh
HWND g_largest_hwnd{};

// Two stairs: a window's title rows are File Explorer's chrome, a WinUI 3 island
// (Microsoft.UI.Content.DesktopChildSiteBridge) at the window's top, nearly as wide as the window and shorter than
// half of it. Its bottom, from the window's visible top, is where the frosted stair starts.
struct BandFind { RECT window; LONG band; };
BOOL CALLBACK find_band(HWND c, LPARAM p) {
    auto& f = *reinterpret_cast<BandFind*>(p);
    wchar_t cls[64];
    if (!IsWindowVisible(c) || !GetClassNameW(c, cls, 64) || wcscmp(cls, L"Microsoft.UI.Content.DesktopChildSiteBridge")) return TRUE;
    RECT r{}; if (!GetWindowRect(c, &r)) return TRUE;
    const LONG ww = f.window.right - f.window.left, wh = f.window.bottom - f.window.top;
    if (r.top > f.window.top + 16 || r.bottom <= f.window.top || (r.right - r.left) * 10 < ww * 8 || (r.bottom - r.top) * 2 > wh) return TRUE;
    f.band = r.bottom - f.window.top;
    return FALSE;
}

// Title bars (2026-12-02): for every window with a DWM-drawn title bar, plus Task Manager, the backdrop helper
// switches such a window to Acrylic and sets this property on it (with the window's mark: its title rows the whole
// window, so no frosted stair, and its theme). A window carrying it is a target as the opted-in classes are.
WinInfo g_wins_next[k_win_slots]; LONG g_wins_next_count = 0;
// A target window's entry: its visible frame, its monitor, its title rows and flags from its mark (else, for the
// title rows, its chrome island's bottom).
void describe(HWND h, const RECT& r, WinInfo& e) noexcept {
    e.hwnd = static_cast<LONG>(reinterpret_cast<std::uintptr_t>(h));
    e.rect[0] = r.left; e.rect[1] = r.top; e.rect[2] = r.right; e.rect[3] = r.bottom;
    RECT w{};
    if (GetWindowRect(h, &w)) { e.inset[0] = r.left - w.left; e.inset[1] = r.top - w.top; e.inset[2] = r.right - w.right; e.inset[3] = r.bottom - w.bottom; }
    MONITORINFO mi{}; mi.cbSize = sizeof mi;
    if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) {
        e.mon[0] = mi.rcMonitor.left; e.mon[1] = mi.rcMonitor.top; e.mon[2] = mi.rcMonitor.right; e.mon[3] = mi.rcMonitor.bottom;
    }
    const auto mark = reinterpret_cast<std::uintptr_t>(GetPropW(h, k_chrome_prop));
    LONG band = 0;
    if (g_frost > 0 && (mark & 0xFFFF)) band = static_cast<LONG>(mark & 0xFFFF) - 1;
    else if (g_frost > 0) { BandFind b{r, 0}; EnumChildWindows(h, find_band, reinterpret_cast<LPARAM>(&b)); band = b.band; }
    if (g_frost > 0 && !band) band = g_band_fixed;
    e.band = band;
    e.flags = ((mark & 0x10000) ? 1 : 0) | ((mark & 0x20000) ? 2 : 0) | ((mark & 0x40000) ? 4 : 0) | ((mark & 0x80000) ? 16 : 0);
}

BOOL CALLBACK collect_top(HWND h, LPARAM) {
    wchar_t cls[64];
    if (!IsWindowVisible(h) || !GetClassNameW(h, cls, 64)) return TRUE;
    if (!opted_in(h, cls)) return g_target_count < 128;
    collect_child(h, 0); EnumChildWindows(h, collect_child, 0);
    RECT r{}; BOOL cloaked = FALSE;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (!cloaked && (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || GetWindowRect(h, &r))) {
        long long area = static_cast<long long>(r.right - r.left) * (r.bottom - r.top);
        if (area > g_largest_area) { g_largest_area = area; g_largest_rect = r; g_largest_hwnd = h; }
        if (g_wins_next_count < k_win_slots) describe(h, r, g_wins_next[g_wins_next_count++]);
    }
    return g_target_count < 128;
}

LONG g_acrylic_next[64]; LONG g_acrylic_next_count = 0;
BOOL CALLBACK collect_acrylic(HWND h, LPARAM) {
    if (g_acrylic_next_count >= 64) return FALSE;
    int type = 0;
    if (IsWindowVisible(h) && SUCCEEDED(DwmGetWindowAttribute(h, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &type, sizeof type)) && type == 3)
        g_acrylic_next[g_acrylic_next_count++] = static_cast<LONG>(reinterpret_cast<std::uintptr_t>(h));
    return TRUE;
}

void refresh_acrylic() noexcept {
    g_acrylic_next_count = 0;
    EnumWindows(collect_acrylic, 0);
    // Rebuilt in place, as the targets are; a blur that reads a half-built list keeps DWM's amount once.
    for (LONG i = 0; i < g_acrylic_next_count; ++i) g_acrylic[i] = g_acrylic_next[i];
    g_acrylic_count = g_acrylic_next_count;
}

// Moves as they happen (2026-12-02: while a File Explorer window was dragged, its tint and stairs stayed
// behind, at the place of the last 500 ms listing). The worker hooks EVENT_OBJECT_LOCATIONCHANGE for the target
// window's process, out of context (delivered on the worker's thread, which waits for messages too), and on each
// move of the target window sets its rectangle at once: GetWindowRect (client side, cheap) plus the inset between it
// and the window's visible frame, measured at the last listing.
// Since the title bars: every target window's moves, through one hook per target process (at most 16 processes).
LONG g_frame_inset[4];                  // the largest target's visible frame minus GetWindowRect, from the last listing
constexpr int k_move_hooks = 16;
HWINEVENTHOOK g_move_hooks[k_move_hooks]{}; DWORD g_move_pids[k_move_hooks]{};
volatile LONG64 g_moves = 0;            // moves followed
void CALLBACK on_move(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG child, DWORD, DWORD) {
    if (!h || object != OBJID_WINDOW || child != CHILDID_SELF) return;
    WinInfo* e = win_of(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(h)));
    if (!e) return;
    RECT w{}; if (!GetWindowRect(h, &w)) return;
    win_begin(*e);
    e->rect[0] = w.left + e->inset[0]; e->rect[1] = w.top + e->inset[1]; e->rect[2] = w.right + e->inset[2]; e->rect[3] = w.bottom + e->inset[3];
    win_end(*e);
    if (h == g_largest_hwnd) for (int k = 0; k < 4; ++k) g_window_rect[k] = e->rect[k];
    InterlockedIncrement64(&g_moves);
}
void follow_moves() noexcept {
    DWORD want[k_move_hooks]{}; int wanted = 0;
    for (LONG i = 0; i < g_win_count && i < k_win_slots; ++i) {
        DWORD pid = 0; GetWindowThreadProcessId(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(static_cast<std::uint32_t>(g_wins[i].hwnd))), &pid);
        bool seen = !pid; for (int k = 0; k < wanted && !seen; ++k) seen = want[k] == pid;
        if (!seen && wanted < k_move_hooks) want[wanted++] = pid;
    }
    for (int s = 0; s < k_move_hooks; ++s) if (g_move_hooks[s]) {   // processes no longer with a target window
        bool keep = false; for (int k = 0; k < wanted && !keep; ++k) keep = want[k] == g_move_pids[s];
        if (!keep) { UnhookWinEvent(g_move_hooks[s]); g_move_hooks[s] = nullptr; g_move_pids[s] = 0; }
    }
    for (int k = 0; k < wanted; ++k) {
        bool have = false; for (int s = 0; s < k_move_hooks && !have; ++s) have = g_move_hooks[s] && g_move_pids[s] == want[k];
        if (have) continue;
        for (int s = 0; s < k_move_hooks; ++s) if (!g_move_hooks[s]) {
            g_move_hooks[s] = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, on_move, want[k], 0, WINEVENT_OUTOFCONTEXT);
            g_move_pids[s] = g_move_hooks[s] ? want[k] : 0;
            static LONG told = 0;
            if (InterlockedIncrement(&told) <= 12) log_line(g_move_hooks[s] ? L"following target windows' moves in process %lu" : L"moves not followed: no WinEvent hook for process %lu (error %lu)", want[k], GetLastError());
            break;
        }
    }
}
LONG title_bar_count() noexcept {
    LONG n = 0;
    for (LONG i = 0; i < g_win_count && i < k_win_slots; ++i)
        if (GetPropW(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(static_cast<std::uint32_t>(g_wins[i].hwnd))), k_title_prop)) ++n;
    return n;
}
void unfollow_moves() noexcept { for (int s = 0; s < k_move_hooks; ++s) if (g_move_hooks[s]) { UnhookWinEvent(g_move_hooks[s]); g_move_hooks[s] = nullptr; g_move_pids[s] = 0; } }

void refresh_targets() noexcept {
    // Rebuilt in place; a draw that reads a half-built list only misses the target for one frame.
    g_target_count = 0; g_largest_area = 0; g_largest_hwnd = nullptr; g_wins_next_count = 0;
    EnumWindows(collect_top, 0);
    for (LONG i = 0; i < g_wins_next_count; ++i) {
        WinInfo& d = g_wins[i]; const WinInfo& s = g_wins_next[i];
        win_begin(d);
        d.hwnd = s.hwnd; d.band = s.band; d.flags = s.flags;
        for (int k = 0; k < 4; ++k) { d.rect[k] = s.rect[k]; d.mon[k] = s.mon[k]; d.inset[k] = s.inset[k]; }
        win_end(d);
    }
    g_win_count = g_wins_next_count;
    follow_moves();
    // The largest visible target window's bounds, for the glass shader (one Mica window in the tests).
    if (g_largest_area > 0) {
        const RECT& r = g_largest_rect;
        g_window_rect[0] = r.left; g_window_rect[1] = r.top; g_window_rect[2] = r.right; g_window_rect[3] = r.bottom;
        RECT w{};
        if (GetWindowRect(g_largest_hwnd, &w)) { g_frame_inset[0] = r.left - w.left; g_frame_inset[1] = r.top - w.top; g_frame_inset[2] = r.right - w.right; g_frame_inset[3] = r.bottom - w.bottom; }
        BandFind band{r, 0};
        // The window's mark first (the toolbar's top, and the theme), else its chrome island's bottom.
        const auto mark = g_largest_hwnd ? reinterpret_cast<std::uintptr_t>(GetPropW(g_largest_hwnd, k_chrome_prop)) : 0;
        const LONG dark = (mark & 0x10000) ? 1 : 0;
        if (dark != g_dark) { g_dark = dark; static LONG told = 0; if (InterlockedIncrement(&told) <= 6) log_line(L"theme of the target window: %ls", dark ? L"dark (black tint)" : L"light (white tint)"); }
        const LONG plain = (mark & 0x20000) ? 1 : 0;
        if (plain != g_plain) { g_plain = plain; static LONG told = 0; if (InterlockedIncrement(&told) <= 6) log_line(L"frosted stair of the target window: %ls", plain ? L"untinted" : L"tinted"); }
        const LONG plain_title = (mark & 0x40000) ? 1 : 0;
        if (plain_title != g_plain_title) { g_plain_title = plain_title; static LONG told = 0; if (InterlockedIncrement(&told) <= 6) log_line(L"title rows of the target window: %ls", plain_title ? L"untinted" : L"tinted"); }
        const LONG clear_title = (mark & 0x80000) ? 1 : 0;
        if (clear_title != g_clear_title) { g_clear_title = clear_title; static LONG told = 0; if (InterlockedIncrement(&told) <= 6) log_line(L"title rows of the target window: %ls", clear_title ? L"clear (under the taskbar runtime's glass)" : L"fake glass"); }
        if (g_frost > 0 && (mark & 0xFFFF)) band.band = static_cast<LONG>(mark & 0xFFFF) - 1;
        else if (g_frost > 0 && g_largest_hwnd) EnumChildWindows(g_largest_hwnd, find_band, reinterpret_cast<LPARAM>(&band));
        if (g_frost > 0 && !band.band) band.band = g_band_fixed;
        if (band.band != g_band) {
            g_band = band.band;
            if (InterlockedIncrement(&g_band_told) <= 6) log_line(L"title rows: %ld px from the window's top%ls", band.band, !band.band ? L" (none: all frosted)" : (mark & 0xFFFF) ? L" (from the window's mark)" : L" (its chrome island)");
        }
        MONITORINFO mi{}; mi.cbSize = sizeof mi;
        if (GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi)) {
            g_monitor_rect[0] = mi.rcMonitor.left; g_monitor_rect[1] = mi.rcMonitor.top;
            g_monitor_rect[2] = mi.rcMonitor.right; g_monitor_rect[3] = mi.rcMonitor.bottom;
        }
    }
}

void dump_counts(const wchar_t* label) noexcept {
    LONG64 calls = InterlockedExchange64(&g_calls, 0), none = InterlockedExchange64(&g_no_window, 0);
    LONG64 dropped = InterlockedExchange64(&g_contents.dropped, 0) + InterlockedExchange64(&g_states.dropped, 0);
    log_line(L"%ls: %lld contents drawn, %lld effect brushes with no window, %lld not counted, %ld target windows", label, calls, none, dropped, g_target_count);
    if (g_keep_active) {
        LONG64 s[4]; for (int k = 0; k < 4; ++k) s[k] = InterlockedExchange64(&g_backdrop_states[k], 0);
        wchar_t cls[64] = L"-";
        HWND kh = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(static_cast<std::uint32_t>(g_kept_hwnd)));
        if (g_kept_hwnd && IsWindow(kh)) GetClassNameW(kh, cls, 64);
        log_line(L"  backdrop updates %lld; SetState 1: %lld, 2: %lld, 3: %lld; kept active %lld, %lld of them not yet listed (last 0x%08lX %ls; last seen at state 2 0x%08lX)",
                 static_cast<LONG64>(InterlockedExchange64(&g_backdrop_updates, 0)), s[1], s[2], s[3],
                 static_cast<LONG64>(InterlockedExchange64(&g_kept, 0)), static_cast<LONG64>(InterlockedExchange64(&g_kept_unlisted, 0)),
                 g_kept_hwnd, cls, g_seen_hwnd);
    }
    if (g_blur_probe || g_blur_amount > 0) {
        log_line(L"  blurs executed: %lld, %lld of them while a target window's brush draws",
                 static_cast<LONG64>(InterlockedExchange64(&g_blur_calls, 0)), static_cast<LONG64>(InterlockedExchange64(&g_blur_marked_calls, 0)));
        for (auto& s : g_blurs.slots) {
            LONG64 c = InterlockedExchange64(&s.count, 0), m = InterlockedExchange64(&s.flagged, 0);
            if (c) log_line(L"    effect vt +0x%06llX, GetBlurParams +0x%06llX: %lld blurs, %lld for a target window",
                            static_cast<unsigned long long>(static_cast<std::uint64_t>(s.key) >> 32), static_cast<unsigned long long>(s.key & 0xFFFFFFFF), c, m);
        }
        if (g_blur_amount > 0) {
            wchar_t cls[64] = L"-";
            HWND lh = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(static_cast<std::uint32_t>(g_light_hwnd)));
            if (g_light_hwnd && IsWindow(lh)) GetClassNameW(lh, cls, 64);
            log_line(L"    blur=%.1f: %ld Acrylic windows; blurs for them %lld (deviations lowered %lld, last 0x%08lX %ls), for other windows %lld, with no visual %lld",
                     static_cast<double>(g_blur_amount), g_acrylic_count, static_cast<LONG64>(InterlockedExchange64(&g_light_blurs, 0)),
                     static_cast<LONG64>(InterlockedExchange64(&g_light_params, 0)), g_light_hwnd, cls,
                     static_cast<LONG64>(InterlockedExchange64(&g_other_blurs, 0)), static_cast<LONG64>(InterlockedExchange64(&g_no_visual_blurs, 0)));
            if (g_other_hwnd) {
                HWND oh = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(static_cast<std::uint32_t>(g_other_hwnd)));
                wchar_t ocls[64] = L"-", otitle[64] = L""; DWORD opid = 0; int otype = -1; RECT orc{};
                if (IsWindow(oh)) { GetClassNameW(oh, ocls, 64); GetWindowTextW(oh, otitle, 64); GetWindowThreadProcessId(oh, &opid);
                    DwmGetWindowAttribute(oh, 38, &otype, sizeof otype); GetWindowRect(oh, &orc); }
                log_line(L"    last blur that kept DWM's amount: window 0x%08lX %ls \"%ls\" pid %lu, backdrop type %d, %ld,%ld %ldx%ld, parent 0x%08lX, target's 0x%08lX",
                         g_other_hwnd, ocls, otitle, opid, otype, orc.left, orc.top, orc.right - orc.left, orc.bottom - orc.top,
                         static_cast<LONG>(reinterpret_cast<std::uintptr_t>(GetAncestor(oh, GA_ROOTOWNER))), static_cast<LONG>(reinterpret_cast<std::uintptr_t>(g_largest_hwnd)));
                g_other_hwnd = 0;
            }
            log_line(L"    blurs for target windows not listed as Acrylic then: %lld; refresh signals: %lld",
                     static_cast<LONG64>(InterlockedExchange64(&g_unlisted_target_blurs, 0)), static_cast<LONG64>(InterlockedExchange64(&g_refresh_signals, 0)));
        }
        if (g_blur_vt_raw) {
            wchar_t vt[160], fn[160]; name_address(g_blur_vt_raw, vt, 160); name_address(g_blur_fn_raw, fn, 160);
            log_line(L"    (outside dwmcore: effect vtable %ls, GetBlurParams %ls)", vt, fn);
        }
    }
    unsigned shown = 0;
    for (auto& s : g_contents.slots) {
        LONG64 c = InterlockedExchange64(&s.count, 0), p = InterlockedExchange64(&s.flagged, 0);
        if (!c) continue;
        std::uint32_t vt = static_cast<std::uint32_t>(static_cast<std::uint64_t>(s.key) >> 32);
        std::uint32_t hv = static_cast<std::uint32_t>(s.key);
        if (!is_effect_brush(vt) && g_mode == Mode::probe) continue;   // probe: effect brushes only
        HWND h = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(hv));
        wchar_t cls[64] = L"-", root[64] = L"-";
        if (hv && IsWindow(h)) { GetClassNameW(h, cls, 64); GetClassNameW(GetAncestor(h, GA_ROOT), root, 64); }
        if (shown++ < 60)
            log_line(L"  content vt +0x%06lX%ls hwnd 0x%08lX %ls (root %ls): %lld%ls", vt, is_effect_brush(vt) ? L" (CEffectBrush)" : L"",
                     hv, cls, root, c, p ? (g_mode == Mode::probe ? L", target" : L", hidden") : L"");
    }
    if (swapping()) {
        for (LONG n = g_made_told; n < g_made_count && n < 64; ++n)
            log_line(L"  pixel shader made: %zu bytes, fnv 0x%016llX%ls%ls", g_made[n].size, static_cast<unsigned long long>(g_made[n].fnv),
                     g_made_kind[n] >= 0 ? L", recognised as " : L"", g_made_kind[n] >= 0 ? k_pass_name[g_made_kind[n]] : L"");
        g_made_told = g_made_count < 64 ? g_made_count : 64;
        log_line(L"  target windows %ld, window rect %ld,%ld %ldx%ld, last viewport %ld,%ld %ldx%ld", g_target_count, g_window_rect[0], g_window_rect[1],
                 g_window_rect[2] - g_window_rect[0], g_window_rect[3] - g_window_rect[1],
                 g_last_viewport[0], g_last_viewport[1], g_last_viewport[2], g_last_viewport[3]);
        if (g_link) log_line(L"  link: %lld marked, %lld unmarked; pass binds of marked effects %lld, of others %lld (left as DWM's)",
                             static_cast<LONG64>(InterlockedExchange64(&g_marks, 0)), static_cast<LONG64>(InterlockedExchange64(&g_unmarks, 0)),
                             static_cast<LONG64>(InterlockedExchange64(&g_marked_binds, 0)), static_cast<LONG64>(InterlockedExchange64(&g_unmarked_binds, 0)));
        if (g_diag_binds) {
            log_line(L"  diag binds: %lld calls; CBrushRenderingEffect %lld (with a pass shader %lld, last other shader %p); marked %lld (vt +0x%06lX, of them CBrushRenderingEffect %lld, with a pass shader %lld, last other shader %p)",
                     static_cast<LONG64>(InterlockedExchange64(&g_db_calls, 0)), static_cast<LONG64>(InterlockedExchange64(&g_db_brush, 0)),
                     static_cast<LONG64>(InterlockedExchange64(&g_db_brush_pass, 0)), g_db_brush_ps, static_cast<LONG64>(InterlockedExchange64(&g_db_marked, 0)),
                     g_db_marked_vt, static_cast<LONG64>(InterlockedExchange64(&g_db_marked_brush, 0)), static_cast<LONG64>(InterlockedExchange64(&g_db_marked_pass, 0)), g_db_marked_ps);
            for (int k = 0; k < P_COUNT; ++k) if (g_pass_made[k]) log_line(L"  diag %ls shaders: %p %p %p %p", k_pass_name[k], g_pass_ps[k][0], g_pass_ps[k][1], g_pass_ps[k][2], g_pass_ps[k][3]);
            for (auto& s : g_diag_tex.slots) {
                LONG64 c = InterlockedExchange64(&s.count, 0); InterlockedExchange64(&s.flagged, 0);
                auto k = static_cast<std::uint64_t>(s.key);
                if (c) log_line(L"  diag swapped into %llux%llu with texture0 %llux%llu: %lld", (k >> 48) & 0xFFFF, (k >> 32) & 0xFFFF, (k >> 16) & 0xFFFF, k & 0xFFFF, c);
            }
            if (g_diag_clamp_info[4] || g_diag_clamp_info[0]) {
                const float w = static_cast<float>(g_diag_clamp_info[0]), h = static_cast<float>(g_diag_clamp_info[1]);
                log_line(L"  diag clamp rect %.4f,%.4f to %.4f,%.4f of texture0 %ldx%ld (%.0fx%.0f texels), target %ldx%ld, %ls",
                         g_diag_clamp[0], g_diag_clamp[1], g_diag_clamp[2], g_diag_clamp[3], g_diag_clamp_info[0], g_diag_clamp_info[1],
                         (g_diag_clamp[2] - g_diag_clamp[0]) * w, (g_diag_clamp[3] - g_diag_clamp[1]) * h, g_diag_clamp_info[2], g_diag_clamp_info[3],
                         g_diag_clamp_info[4] >= 0 && g_diag_clamp_info[4] < P_COUNT ? k_pass_name[g_diag_clamp_info[4]] : L"?");
                g_diag_clamp_info[0] = 0; g_diag_clamp_info[4] = 0;
            }
            g_diag_clamp_want = 1;
            if (g_diag_texture) { log_line(L"  diag texture0 dumps: %ld", g_diag_dumps); g_diag_dump_want = 1; }
            log_line(L"  diag frames with flag 8: %lld", static_cast<LONG64>(InterlockedExchange64(&g_diag_flag8, 0)));
            for (int k = 0; k < 4; ++k) {
                const float* d = g_diag_frame[k];
                if (d[2] != 0 || d[3] != 0 || d[4] != 0 || d[7] != 0)
                    log_line(L"  diag last frame placed %d: rect %.0f,%.0f to %.0f,%.0f; shape %.1f, %.1f, %.1f, %.1f", k, d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
            }
            if (g_hooks[H_DIAG_COMMON].entry) {
                log_line(L"  diag CCommonRenderingEffect::SetStateOnDevice: %lld calls; last other pixel shader %p", static_cast<LONG64>(InterlockedExchange64(&g_diag_common_calls, 0)), g_diag_common_other);
                for (auto& s : g_diag_common.slots) {
                    LONG64 c = InterlockedExchange64(&s.count, 0); InterlockedExchange64(&s.flagged, 0);
                    if (!c) continue;
                    auto k = static_cast<std::uint64_t>(s.key); const int kind = static_cast<int>((k >> 56) & 0xFF) - 2;
                    wchar_t what[64];
                    if (kind >= 0 && kind < P_COUNT) swprintf(what, 64, L"%ls", k_pass_name[kind]);
                    else if (kind >= 8) swprintf(what, 64, L"made #%d (%zu bytes)", kind - 8, kind - 8 < 64 ? g_made[kind - 8].size : 0);
                    else swprintf(what, 64, L"another shader");
                    log_line(L"    common bind: %ls into %llux%llu, texture0 %llux%llu: %lld", what, (k >> 44) & 0xFFF, (k >> 32) & 0xFFF, (k >> 16) & 0xFFFF, k & 0xFFFF, c);
                }
            }
        }
        for (int k = 0; k < P_COUNT; ++k) {
            LONG64 b = InterlockedExchange64(&g_pass_binds[k], 0), w = InterlockedExchange64(&g_pass_swaps[k], 0), c = InterlockedExchange64(&g_pass_cleared[k], 0);
            if (b || w || c) log_line(L"  %ls: %lld binds, %lld swapped, %lld cleared; last viewport %ld,%ld %ldx%ld, render target %ldx%ld", k_pass_name[k], b, w, c,
                                 g_pass_viewport[k][0], g_pass_viewport[k][1], g_pass_viewport[k][2], g_pass_viewport[k][3], g_pass_target[k][0], g_pass_target[k][1]);
        }
        for (auto& s : g_swap_sizes.slots) {
            LONG64 c = InterlockedExchange64(&s.count, 0); InterlockedExchange64(&s.flagged, 0);
            auto k = static_cast<std::uint64_t>(s.key);
            if (c) log_line(L"    swapped into a %llux%llu target, viewport %llux%llu: %lld", (k >> 48) & 0xFFFF, (k >> 32) & 0xFFFF, (k >> 16) & 0xFFFF, k & 0xFFFF, c);
        }
        for (auto& s : g_swap_origins.slots) {
            LONG64 c = InterlockedExchange64(&s.count, 0); InterlockedExchange64(&s.flagged, 0);
            auto k = static_cast<std::uint64_t>(s.key);
            if (c) log_line(L"    swapped into a %llux%llu target, viewport at %lld,%lld: %lld", (k >> 48) & 0xFFFF, (k >> 32) & 0xFFFF,
                            static_cast<long long>((k >> 16) & 0xFFFF) - 32768, static_cast<long long>(k & 0xFFFF) - 32768, c);
        }
        log_line(L"  glass placed: on the screen %lld, centred in the window's surface %lld, with no shape %lld, filling a surface of another size %lld",
                 static_cast<LONG64>(InterlockedExchange64(&g_placed[0], 0)), static_cast<LONG64>(InterlockedExchange64(&g_placed[1], 0)),
                 static_cast<LONG64>(InterlockedExchange64(&g_placed[2], 0)), static_cast<LONG64>(InterlockedExchange64(&g_placed[3], 0)));
        log_line(L"    from their own window's entry %lld, the largest target's %lld; %ld target windows listed (%ld title bars)",
                 static_cast<LONG64>(InterlockedExchange64(&g_placed_own, 0)), static_cast<LONG64>(InterlockedExchange64(&g_placed_largest, 0)), g_win_count, title_bar_count());
        log_line(L"  pass shaders seen made: %ls, %ls, %ls; test shader %ls; pass binds %lld, swapped %lld; device changes %ld",
                 g_pass_made[P_MICA] ? L"Mica pass" : L"-", g_pass_made[P_MICA_TRANSITION] ? L"Mica transition" : L"-", g_pass_made[P_ACRYLIC] ? L"Acrylic pass" : L"-",
                 g_test_ps_state == 2 ? L"made" : g_test_ps_state == 3 ? L"FAILED" : L"not yet made",
                 static_cast<LONG64>(InterlockedExchange64(&g_swap_seen, 0)), static_cast<LONG64>(InterlockedExchange64(&g_swaps, 0)), g_device_changes);
        return;
    }
    if (g_mode != Mode::probe) return;
    log_line(L"  noted commands: %lld in all; pixel shaders made since attach: %ld", static_cast<LONG64>(g_noted_total), g_shader_count);
    for (auto& slot : g_noted_by_vt) if (slot[0]) log_line(L"    noted command vt +0x%06llX: %lld", static_cast<unsigned long long>(slot[0]), static_cast<LONG64>(slot[1]));
    log_line(L"    links also held by other windows' brushes (not counted): %lld", static_cast<LONG64>(InterlockedExchange64(&g_shared_links, 0)));
    for (int w = 0; w < 64; ++w) for (int at = 0; at < 65; ++at) {
        LONG64 c = InterlockedExchange64(&g_links[w][at], 0);
        if (!c) continue;
        if (at == 64) log_line(L"    CBrushRenderingEffect word +0x%03X holds the target brush itself: %lld", w * 8, c);
        else log_line(L"    CBrushRenderingEffect word +0x%03X holds the target brush's word +0x%03X: %lld", w * 8, at * 8, c);
    }
    shown = 0;
    for (auto& s : g_states.slots) {
        LONG64 c = InterlockedExchange64(&s.count, 0), m = InterlockedExchange64(&s.flagged, 0);
        if (!c) continue;
        std::uint32_t vt = static_cast<std::uint32_t>(static_cast<std::uint64_t>(s.key) >> 32);
        int index = static_cast<std::int16_t>((static_cast<std::uint32_t>(s.key) >> 1) & 0xFFFF);
        if (shown++ < 60)
            log_line(L"  effect state vt +0x%06lX, pixel shader %ls%d: %lld bound%ls", vt, index >= 0 ? L"#" : L"",
                     index, c, m ? L", linked to a target" : L"");
    }
}

bool check_entry(const lg_dwm::DwmcoreEntry& e) noexcept {
    if (memcmp(reinterpret_cast<void*>(g_core + e.rva), e.bytes, e.check) == 0) return true;
    log_line(L"refused: dwmcore bytes differ at +0x%06lX", e.rva);
    return false;
}

// The adapter's own image, [lo, hi): no DWM thread may stand in it when a hook is removed or the module unloads.
void own_image(std::uintptr_t& lo, std::uintptr_t& hi) noexcept {
    lo = reinterpret_cast<std::uintptr_t>(g_self); hi = lo;
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_self);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const unsigned char*>(g_self) + dos->e_lfanew);
    if (nt->Signature == IMAGE_NT_SIGNATURE) hi = lo + nt->OptionalHeader.SizeOfImage;
}

void remove_all(bool& stay) noexcept {
    std::uintptr_t lo = 0, hi = 0; own_image(lo, hi);
    if (hi <= lo) { log_line(L"the adapter's own image not read: hooks left in, module kept"); stay = true; return; }
    for (int h = H_COUNT - 1; h >= 0; --h) {
        if (!g_hooks[h].hook.installed) continue;
        const char* why = nullptr;
        for (int i = 0; i < 5 && (why = lg_dwm::remove(g_hooks[h].hook, lo, hi)); ++i) Sleep(20);
        if (why) { log_line(L"hook %hs not removed (%hs)", g_hooks[h].name, why); stay = true; }
    }
    if (stay) return;
    for (int i = 0; i < 200 && g_active; ++i) Sleep(10);
    if (g_active) { log_line(L"%ld thread(s) still in a detour after 2 s", g_active); stay = true; return; }
    // A thread counted out of a detour may still be in its last instructions (code review D3, 2026-12-03): unload only
    // once no thread stands in the adapter's image.
    if (!lg_dwm::quiet(lo, hi)) { log_line(L"a DWM thread still stood in the adapter's code: module kept"); stay = true; }
}

// Blind (above, make_blind_event): target windows' Acrylic brushes draw (their effects marked) for 3 s with Acrylic's pass
// never seen made. At a fresh DWM the pass is made with the first target window's first Acrylic draw, so a fresh DWM is
// never blind. Lifted if DWM makes the pass again later. On the worker, at each listing.
// Only marks of a window whose system backdrop is Acrylic now count (0.3.1, 2026-12-21). Every visible File Explorer
// window is a target whatever its backdrop, and the taskbar runtime switches one to Acrylic only once its glass is on
// the window (in its own Explorer process; with explorer_windows=fake, or after the chrome glass's first present). A
// window left on Mica Alt (a separate Explorer process, or 24H2 and later where the chrome glass did not start) had its
// effects marked and its Acrylic pass never came: the adapter went blind 3 s after File Explorer opened, and the helper
// gave every window's title bar back, with nothing wrong (26H2 M, 2026-12-21: the window in the taskbar's Explorer at
// backdrop 4, blind 5 s after it opened). This was the "blind after every sign-in on 24H2 and later" of 2026-12-20.
bool acrylic_marked() noexcept {
    for (int i = 0; i < 256; ++i) if (g_marked[i] && is_acrylic(static_cast<std::uint32_t>(g_marked_hwnd[i]))) return true;
    return false;
}
HANDLE g_blind_event = nullptr;
bool g_blind = false;
ULONGLONG g_blind_since = 0;
void check_blind() noexcept {
    if (!g_blind_event) return;
    if (g_pass_made[P_ACRYLIC]) {
        if (g_blind) { g_blind = false; ResetEvent(g_blind_event); log_line(L"Acrylic's pass seen made: no longer blind"); }
        g_blind_since = 0;
        return;
    }
    if (!acrylic_marked()) { if (!g_blind) g_blind_since = 0; return; }   // no target window's Acrylic drawn now
    if (!g_blind_since) { g_blind_since = GetTickCount64(); return; }
    if (!g_blind && GetTickCount64() - g_blind_since >= 3000) {
        g_blind = true; SetEvent(g_blind_event);
        log_line(L"blind: target windows' Acrylic draws, but DWM made Acrylic's pass before the adapter came in (no DWM restart "
                 L"since): the fake glass cannot draw until DWM restarts (the next sign-in); the helper gives its windows back");
    }
}

DWORD WINAPI worker(void*) {
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    log_line(L"adapter loaded at %p, session %lu, thread %lu", static_cast<void*>(g_self), session, GetCurrentThreadId());
    bool ok = in_dwm();
    if (!ok) log_line(L"refused: not dwm.exe");
    for (auto name : lg_dwm::k_pinned_modules) {
        if (!ok) break;
        DWORD ts, size, sum;
        const wchar_t* build = pinned_build(name, ts, size, sum);
        if (build) log_line(L"pin ok: %ls %ls", name, build);
        else { log_line(L"refused: %ls not pinned (time stamp 0x%08lX, size 0x%08lX, checksum 0x%08lX)", name, ts, size, sum); ok = false; }
    }
    if (ok) read_config();
    if (ok && g_mode != Mode::none) {
        HMODULE core = GetModuleHandleW(L"dwmcore.dll");
        auto nt = nt_headers(core);
        for (auto const& p : lg_dwm::k_dwmcore_pins) if (nt && p.time_stamp == nt->FileHeader.TimeDateStamp) g_pin = &p;
        if (!g_pin) { log_line(L"refused: no dwmcore entry pin for this build"); ok = false; }
        else {
            g_core = reinterpret_cast<std::uintptr_t>(core); g_core_end = g_core + nt->OptionalHeader.SizeOfImage;
            ok = check_entry(g_pin->visual_get_hwnd) && check_entry(g_pin->fill_rects_solid);
        }
        if (ok && g_blur_amount > 0) {
            HMODULE wuc = GetModuleHandleW(L"wuceffects.dll");
            auto wnt = nt_headers(wuc);
            for (auto const& p : lg_dwm::k_wuceffects_pins)
                if (wnt && p.time_stamp == wnt->FileHeader.TimeDateStamp && p.image_size == wnt->OptionalHeader.SizeOfImage && (p.checksum == wnt->OptionalHeader.CheckSum || p.checksum == 0)) g_wuc_pin = &p;
            if (!g_wuc_pin) { log_line(L"refused: wuceffects.dll not loaded or not pinned"); ok = false; }
            else {
                g_wuc = reinterpret_cast<std::uintptr_t>(wuc);
                ok = check_entry(g_pin->current_visual);
                if (ok) g_current_visual = reinterpret_cast<GetCurrentVisual>(g_core + g_pin->current_visual.rva);
            }
        }
        if (ok && g_keep_active) {
            HMODULE udwm = GetModuleHandleW(L"udwm.dll");
            auto unt = nt_headers(udwm);
            for (auto const& p : lg_dwm::k_udwm_pins) if (unt && p.time_stamp == unt->FileHeader.TimeDateStamp) g_udwm_pin = &p;
            if (!g_udwm_pin) { log_line(L"refused: no udwm entry pin for this build"); ok = false; }
            else g_udwm = reinterpret_cast<std::uintptr_t>(udwm);
        }
        if (ok) {
            g_fill_rects = reinterpret_cast<FillRectsSolid>(g_core + g_pin->fill_rects_solid.rva);
            g_visual_hwnd = reinterpret_cast<VisualGetHwnd>(g_core + g_pin->visual_get_hwnd.rva);
            g_hooks[H_RENDER] = {&g_pin->render_content, reinterpret_cast<const void*>(&render_detour), nullptr, {}, "RenderContent", g_core};
            g_hooks[H_ADD_BATCH] = {&g_pin->add_batch_command, reinterpret_cast<const void*>(&add_batch_detour), nullptr, {}, "AddBatchCommand", g_core};
            g_hooks[H_SET_STATE] = g_pin->set_state_on_effect
                ? Hooked{&g_pin->set_effect_state, reinterpret_cast<const void*>(&effect_state_detour), nullptr, {}, "CBrushRenderingEffect::SetStateOnDevice", g_core}
                : Hooked{&g_pin->set_effect_state, reinterpret_cast<const void*>(&set_state_detour), nullptr, {}, "SetRenderingEffectState", g_core};
            g_hooks[H_PS_CREATE] = {&g_pin->pixel_shader_create, reinterpret_cast<const void*>(&ps_create_detour), nullptr, {}, "CD3DPixelShader::Create", g_core};
            g_hooks[H_EFFECT_CREATE] = {&g_pin->effect_factory_create, reinterpret_cast<const void*>(&effect_create_detour), nullptr, {}, "CBrushRenderingEffectFactory::CreateRenderingEffect", g_core};
            g_hooks[H_EFFECT_DELETE] = {&g_pin->effect_delete, reinterpret_cast<const void*>(&effect_delete_detour), nullptr, {}, "CBrushRenderingEffect deleting destructor", g_core};
            g_hooks[H_EXEC_BLUR] = {&g_pin->execute_blur, reinterpret_cast<const void*>(&execute_blur_detour), nullptr, {}, "CRenderingTechnique::ExecuteBlur", g_core};
            if (g_diag_binds && g_pin->time_stamp == 0xD0B154FBu)   // test only: the other effect bind, 26100
                g_hooks[H_DIAG_COMMON] = {&k_diag_common_26100, reinterpret_cast<const void*>(&common_state_detour), nullptr, {}, "CCommonRenderingEffect::SetStateOnDevice (diag)", g_core};
            if (g_wuc_pin)
                g_hooks[H_WUC_BLUR_PARAMS] = {&g_wuc_pin->get_blur_params, reinterpret_cast<const void*>(&get_blur_params_detour), nullptr, {}, "wuceffects EffectInstance::GetBlurParams", g_wuc};
            if (g_udwm_pin) {
                g_hooks[H_UDWM_SET_STATE] = {&g_udwm_pin->backdrop_set_state, reinterpret_cast<const void*>(&backdrop_set_state_detour), nullptr, {}, "udwm CSystemBackdropVisual::SetState", g_udwm};
                g_hooks[H_UDWM_UPDATE] = {&g_udwm_pin->update_system_backdrop, reinterpret_cast<const void*>(&update_backdrop_detour), nullptr, {}, "udwm CTopLevelWindow::UpdateSystemBackdropVisual", g_udwm};
            }
            if (g_mode == Mode::probe || g_diag_shaders) {
                swprintf(g_ps_dir, MAX_PATH, L"%ls\\ps", lg_dwm::k_data_dir);
                CreateDirectoryW(g_ps_dir, nullptr);
            }
            if (g_mode != Mode::log) refresh_targets();
            if (g_blur_amount > 0 || g_mode == Mode::fake) refresh_acrylic();   // fake: the blind check reads it too
            // The render hook goes in last, so that marking starts with the others in place.
            const int order_probe[] = {H_PS_CREATE, H_SET_STATE, H_ADD_BATCH, H_RENDER};
            const int order_render[] = {H_RENDER};
            const int order_swap[] = {H_PS_CREATE, H_SET_STATE};
            // With the link: the destructor first (unmarking is always safe), the render hook last (it starts marking).
            const int order_link[] = {H_PS_CREATE, H_SET_STATE, H_EFFECT_DELETE, H_EFFECT_CREATE, H_RENDER};
            const int* base_order = g_mode == Mode::probe ? order_probe : swapping() ? (g_link ? order_link : order_swap) : order_render;
            int base_count = g_mode == Mode::probe ? 4 : swapping() ? (g_link ? 5 : 2) : 1;
            // The optional hooks go in first: logging and the udwm pair (SetState before the call that arms it).
            int order[12]; int count_hooks = 0;
            // blur=<n>: GetBlurParams first (it lowers nothing until ExecuteBlur arms it).
            if (g_blur_amount > 0) order[count_hooks++] = H_WUC_BLUR_PARAMS;
            if (g_blur_probe || g_blur_amount > 0) order[count_hooks++] = H_EXEC_BLUR;
            if (g_keep_active) { order[count_hooks++] = H_UDWM_SET_STATE; order[count_hooks++] = H_UDWM_UPDATE; }
            if (g_hooks[H_DIAG_COMMON].entry) order[count_hooks++] = H_DIAG_COMMON;
            for (int k = 0; k < base_count; ++k) order[count_hooks++] = base_order[k];
            for (int k = 0; k < count_hooks && ok; ++k) {
                Hooked& h = g_hooks[order[k]];
                const char* why = lg_dwm::install(h.hook, reinterpret_cast<void*>(h.base + h.entry->rva), h.entry->bytes, h.entry->check,
                                                  h.detour, &h.original);
                if (why) { log_line(L"refused: hook %hs not installed (%hs)", h.name, why); ok = false; }
                else log_line(L"hook %hs in", h.name);
            }
        }
    }
    HANDLE unload = ok ? make_unload_event() : nullptr;
    if (ok && !unload) { log_line(L"refused: unload event not made (error %lu)", GetLastError()); ok = false; }
    // The backdrop helper's events, made before ready is reported (code review D8, 2026-12-03): the helper takes windows
    // only while the refresh event is there and the blind event is not set; with the fake glass, both are required.
    const bool lists = g_mode != Mode::none && g_mode != Mode::log;
    HANDLE refresh = ok && lists ? make_refresh_event() : nullptr;
    const DWORD refresh_error = refresh ? 0 : GetLastError();
    HANDLE reload = ok && g_mode == Mode::fake ? make_reload_event() : nullptr;
    const DWORD reload_error = reload ? 0 : GetLastError();
    if (ok && g_mode == Mode::fake) g_blind_event = make_blind_event();
    if (ok && g_mode == Mode::fake && (!refresh || !g_blind_event)) {
        log_line(L"refused: the backdrop helper's events not made (refresh %ls, blind %ls; error %lu)", refresh ? L"made" : L"not made",
                 g_blind_event ? L"made" : L"not made", refresh ? GetLastError() : refresh_error);
        ok = false;
    }
    bool stay = false;   // true if a hook could not be removed: the module must then never unload
    if (!ok) {
        // Closed, so that the next attach can make them again (they refuse names that exist).
        for (HANDLE* h : {&unload, &refresh, &reload, &g_blind_event}) if (*h) { CloseHandle(*h); *h = nullptr; }
        remove_all(stay);
    }
    if (ok) {
        log_line(g_mode == Mode::none ? L"ready (no hooks: S3 no-op adapter)"
                 : g_mode == Mode::log ? L"ready (logging hook on CVisual::RenderContent)"
                 : g_mode == Mode::hide ? L"ready (hiding effect brushes for %u window class(es))"
                 : g_mode == Mode::color ? L"ready (test colour for effect brushes of %u window class(es))"
                 : g_mode == Mode::probe ? L"ready (probe for %u window class(es))"
                 : g_mode == Mode::swap ? L"ready (test shader in place of DWM's Mica and Acrylic passes)"
                 : g_mode == Mode::fake ? L"ready (fake glass in place of the target windows' Acrylic pass)"
                 : L"ready (glass shader in place of DWM's Mica and Acrylic passes)", g_class_count);
        if (ok && (g_keep_active || g_blur_probe || g_blur_amount > 0))
            log_line(L"  with%ls%ls; blur=%.1f; frost=%.1f (the shader's extra %.1f px below the title rows)", g_keep_active ? L" inactive=keep" : L"", g_blur_probe ? L" blur=probe" : L"",
                     static_cast<double>(g_blur_amount), static_cast<double>(g_frost), static_cast<double>(frost_extra()));
        if (lists) g_hide = 1;
        // The refresh event (for the backdrop helper, where the worker lists windows), the reload event (M6 S6: only
        // where there is a look to read again) and the blind event: made above, before ready.
        if (lists) log_line(refresh ? L"refresh event ready" : L"no refresh event (error %lu); listing every 500 ms only", refresh_error);
        if (g_mode == Mode::fake && !reload) log_line(L"no reload event (error %lu): the look changes at the next attach only", reload_error);
        HANDLE waits[3] = {unload, nullptr, nullptr};
        DWORD n_waits = 1;
        const DWORD at_refresh = refresh ? n_waits++ : ~0u; if (refresh) waits[at_refresh] = refresh;
        const DWORD at_reload = reload ? n_waits++ : ~0u; if (reload) waits[at_reload] = reload;
        ULONGLONG last_dump = GetTickCount64();
        const ULONGLONG ready_at = last_dump;
        ULONGLONG last_list = 0;
        for (;;) {
            // Messages too: the move hook's events (follow_moves) are delivered while this thread takes them.
            DWORD w = MsgWaitForMultipleObjects(n_waits, waits, FALSE, 500, QS_ALLINPUT);
            if (w == WAIT_OBJECT_0 + n_waits) {
                MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
                if (GetTickCount64() - last_list < 500) continue;   // moves only: the listing keeps its pace
                w = WAIT_TIMEOUT;
            }
            if (reload && w == WAIT_OBJECT_0 + at_reload) { reload_look(); w = WAIT_TIMEOUT; }
            const bool signalled = refresh && w == WAIT_OBJECT_0 + at_refresh;
            if (w != WAIT_TIMEOUT && !signalled) break;   // unload asked, or a wait failure
            last_list = GetTickCount64();
            if (signalled) InterlockedIncrement64(&g_refresh_signals);
            if (g_mode != Mode::none && g_mode != Mode::log) refresh_targets();
            if (g_blur_amount > 0 || g_mode == Mode::fake) refresh_acrylic();   // fake: the blind check reads it too
            check_blind();
            // The counts every 2 s for the first minute after the load (the tests read them), then every 5 minutes, and
            // the log kept under about 4 MB (M6 S6, 2026-12-02: every 2 s it grew by about 19 MB a day, kept for good).
            const ULONGLONG since_ready = GetTickCount64() - ready_at;
            const ULONGLONG dump_every = since_ready < 60000 ? 2000 : 300000;
            if (g_mode != Mode::none && GetTickCount64() - last_dump >= dump_every) {
                rotate_log();
                dump_counts(dump_every == 2000 ? L"in 2 s" : L"in 5 min"); last_dump = GetTickCount64();
            }
            if (signalled) Sleep(20);   // signals listed at most every 20 ms
        }
        if (refresh) CloseHandle(refresh);
        if (reload) CloseHandle(reload);
        if (g_blind_event) { ResetEvent(g_blind_event); CloseHandle(g_blind_event); g_blind_event = nullptr; }
        // On this thread, which takes no more messages: no move callback can run after this.
        unfollow_moves();
        log_line(L"unload asked (target window moves followed: %lld)", g_moves);
        g_hide = 0;
        CloseHandle(unload);
        remove_all(stay);
        if (!stay && g_mode != Mode::none) { dump_counts(L"last"); log_line(L"hooks removed"); }
        // DWM binds its own shader again at every draw; the context keeps a reference while ours is bound.
        if (!stay && g_test_ps) { g_test_ps->Release(); g_test_ps = nullptr; }
        if (!stay && g_glass_frame) { g_glass_frame->Release(); g_glass_frame = nullptr; }
        if (!stay && g_clear_ps) { g_clear_ps->Release(); g_clear_ps = nullptr; }
    }
    if (stay) { log_line(L"not unloading"); return 0; }
    log_line(L"unloading");
    FreeLibraryAndExitThread(g_self, ok ? 0 : 1);
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = instance;
        DisableThreadLibraryCalls(instance);
        // The worker owns the launcher's LoadLibrary reference and gives it back with FreeLibraryAndExitThread.
        HANDLE t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
        if (!t) return FALSE;
        CloseHandle(t);
    }
    return TRUE;
}
