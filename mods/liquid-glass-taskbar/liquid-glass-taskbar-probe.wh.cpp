// ==WindhawkMod==
// @id              liquid-glass-taskbar-probe
// @name            Liquid Glass Taskbar Probe
// @description     Probe-only exact-build compatibility check for Liquid Glass Taskbar
// @version         0.1.0
// @author          Septuagint0201
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lbcrypt
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Liquid Glass Taskbar Probe

This private development probe validates the exact Windows build, loaded module
hashes, and Microsoft symbols used by the M2 adapters. It installs no hooks and
does not render. The Renderer gate is intentionally hard-disabled until M1 has
live conformance evidence.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- pendingValidationOverride: false
  $name: Request pending-validation build override
  $description: Bypasses build certification only; exact module identity and symbols remain mandatory.
- confirmPendingValidationOverride: false
  $name: Confirm pending-validation risk
  $description: Must be enabled together with the override request.
*/
// ==/WindhawkModSettings==

#include <bcrypt.h>
#include <windows.h>
#include <winternl.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr DWORD kTierABuild = 22631U;
constexpr DWORD kTierARevision = 6060U;
constexpr bool kRendererGatePassed = false;

struct ModuleExpectation final {
    const wchar_t* name;
    std::uint64_t file_size;
    const wchar_t* sha256;
};

struct SymbolExpectation final {
    const wchar_t* adapter;
    const wchar_t* module;
    const wchar_t* exact_name;
    bool optional;
};

constexpr std::array<ModuleExpectation, 4> kModules{{
    {
        L"Taskbar.dll",
        3'891'912U,
        L"7CA03793BBBDB0DC51C698E0DCA1496604AF2D795E50302BF1E015BF453244DB",
    },
    {
        L"Taskbar.View.dll",
        10'554'368U,
        L"92669A3D83BB8B76A67DC2BE22304A33BF42DF1A77C6AE8D66E318B52B6574F1",
    },
    {
        L"twinui.pcshell.dll",
        10'616'832U,
        L"D4698878A8CC85B418DDA95EC0CE22F8BA11BE0969B0723783C0B858AB2118D1",
    },
    {
        L"Windows.UI.Xaml.dll",
        19'194'656U,
        L"F36F27826886D3E1EF66792A28825DB88B438494F2689E682EAFC8311476F978",
    },
}};

constexpr std::array<SymbolExpectation, 7> kSymbols{{
    {
        L"Taskbar",
        L"Taskbar.View.dll",
        L"private: void __cdecl winrt::Taskbar::implementation::TaskListButton::UpdateVisualStates(void)",
        false,
    },
    {
        L"Tray overflow",
        L"Taskbar.View.dll",
        L"public: void __cdecl winrt::Taskbar::implementation::TaskbarResources::OnExperienceToggleButtonVisualStateChanged(struct winrt::Taskbar::ITaskbarButton const &,struct winrt::Taskbar::TaskbarButtonVisualStateChangedEventArgs const &)",
        true,
    },
    {
        L"Window preview",
        L"Taskbar.dll",
        L"protected: long __cdecl CTaskListWnd::_DisplayExtendedUI(struct ITaskBtnGroup *,int,unsigned long,int)",
        false,
    },
    {
        L"Window preview",
        L"Taskbar.dll",
        L"private: int __cdecl CTaskListThumbnailWnd::_CanShowThumbnails(class CDPA<struct ITaskThumbnail,class CTContainer_PolicyUnOwned<struct ITaskThumbnail> > const *,int,int)",
        false,
    },
    {
        L"Task View",
        L"twinui.pcshell.dll",
        L"public: virtual long __cdecl CMultitaskingViewFrame::CreateFrame(struct Geometry::CRect const &,enum MultitaskingViewZOrder)",
        true,
    },
    {
        L"Alt+Tab",
        L"twinui.pcshell.dll",
        L"public: virtual long __cdecl XamlAltTabViewHost::Show(struct IImmersiveMonitor *,enum ALT_TAB_VIEW_FLAGS,struct IApplicationView *)",
        false,
    },
    {
        L"Alt+Tab",
        L"twinui.pcshell.dll",
        L"long __cdecl XamlAltTabViewHost_CreateInstance(struct XamlViewHostInitializeArgs const &,struct _GUID const &,void * *)",
        false,
    },
}};

[[nodiscard]] bool current_build(DWORD& build, DWORD& revision) {
    using RtlGetVersionFunction = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto rtl_get_version = reinterpret_cast<RtlGetVersionFunction>(
        GetProcAddress(ntdll, "RtlGetVersion"));
    if (!rtl_get_version) {
        return false;
    }
    RTL_OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (rtl_get_version(&version) != 0) {
        return false;
    }
    build = version.dwBuildNumber;

    HKEY key{};
    if (RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
            0,
            KEY_QUERY_VALUE,
            &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type{};
    DWORD size = sizeof(revision);
    const LSTATUS result = RegQueryValueExW(
        key,
        L"UBR",
        nullptr,
        &type,
        reinterpret_cast<BYTE*>(&revision),
        &size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(revision);
}

[[nodiscard]] std::wstring hex_digest(const std::vector<unsigned char>& digest) {
    constexpr wchar_t digits[] = L"0123456789ABCDEF";
    std::wstring result;
    result.reserve(digest.size() * 2U);
    for (const unsigned char value : digest) {
        result.push_back(digits[value >> 4U]);
        result.push_back(digits[value & 0x0FU]);
    }
    return result;
}

[[nodiscard]] bool hash_file(
    const wchar_t* path,
    std::uint64_t& file_size,
    std::wstring& sha256) {
    HANDLE file = CreateFileW(
        path,
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0) {
        CloseHandle(file);
        return false;
    }
    file_size = static_cast<std::uint64_t>(size.QuadPart);

    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    DWORD object_size{};
    DWORD digest_size{};
    DWORD bytes_written{};
    bool success = BCryptOpenAlgorithmProvider(
        &algorithm,
        BCRYPT_SHA256_ALGORITHM,
        nullptr,
        0) == 0;
    success = success && BCryptGetProperty(
        algorithm,
        BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&object_size),
        sizeof(object_size),
        &bytes_written,
        0) == 0;
    success = success && BCryptGetProperty(
        algorithm,
        BCRYPT_HASH_LENGTH,
        reinterpret_cast<PUCHAR>(&digest_size),
        sizeof(digest_size),
        &bytes_written,
        0) == 0;

    std::vector<unsigned char> object(object_size);
    std::vector<unsigned char> digest(digest_size);
    success = success && BCryptCreateHash(
        algorithm,
        &hash,
        object.data(),
        static_cast<ULONG>(object.size()),
        nullptr,
        0,
        0) == 0;

    std::array<unsigned char, 64U * 1024U> buffer{};
    while (success) {
        DWORD read{};
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) {
            success = false;
            break;
        }
        if (read == 0U) {
            break;
        }
        success = BCryptHashData(hash, buffer.data(), read, 0) == 0;
    }
    success = success && BCryptFinishHash(
        hash,
        digest.data(),
        static_cast<ULONG>(digest.size()),
        0) == 0;

    if (hash) {
        BCryptDestroyHash(hash);
    }
    if (algorithm) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    CloseHandle(file);
    if (success) {
        sha256 = hex_digest(digest);
    }
    return success;
}

[[nodiscard]] bool validate_modules() {
    for (const auto& expected : kModules) {
        const HMODULE module = GetModuleHandleW(expected.name);
        if (!module) {
            Wh_Log(L"M2 probe: module unavailable: %s", expected.name);
            return false;
        }
        std::array<wchar_t, 32768> path{};
        const DWORD length = GetModuleFileNameW(
            module,
            path.data(),
            static_cast<DWORD>(path.size()));
        if (length == 0U || length >= path.size()) {
            Wh_Log(L"M2 probe: module path unavailable: %s", expected.name);
            return false;
        }
        std::uint64_t file_size{};
        std::wstring sha256;
        if (!hash_file(path.data(), file_size, sha256) ||
            file_size != expected.file_size || sha256 != expected.sha256) {
            Wh_Log(L"M2 probe: exact module identity mismatch: %s", expected.name);
            return false;
        }
        Wh_Log(L"M2 probe: exact module identity PASS: %s", expected.name);
    }
    return true;
}

[[nodiscard]] bool validate_symbols() {
    bool required_symbols_found = true;
    for (const auto& module : kModules) {
        bool has_expectations = false;
        for (const auto& expected : kSymbols) {
            has_expectations = has_expectations ||
                _wcsicmp(expected.module, module.name) == 0;
        }
        if (!has_expectations) {
            continue;
        }
        std::array<bool, kSymbols.size()> found{};
        const HMODULE handle = GetModuleHandleW(module.name);
        WH_FIND_SYMBOL_OPTIONS options{
            sizeof(WH_FIND_SYMBOL_OPTIONS),
            nullptr,
            FALSE,
        };
        WH_FIND_SYMBOL symbol{};
        HANDLE search = Wh_FindFirstSymbol(handle, &options, &symbol);
        if (search) {
            do {
                if (!symbol.symbol) {
                    continue;
                }
                for (std::size_t index = 0; index < kSymbols.size(); ++index) {
                    if (_wcsicmp(kSymbols[index].module, module.name) == 0 &&
                        std::wstring_view(symbol.symbol) == kSymbols[index].exact_name) {
                        found[index] = true;
                    }
                }
            } while (Wh_FindNextSymbol(search, &symbol));
            Wh_FindCloseSymbol(search);
        }

        for (std::size_t index = 0; index < kSymbols.size(); ++index) {
            const auto& expected = kSymbols[index];
            if (_wcsicmp(expected.module, module.name) != 0) {
                continue;
            }
            if (found[index]) {
                Wh_Log(L"M2 probe: symbol PASS [%s]: %s", expected.adapter, expected.exact_name);
            } else if (expected.optional) {
                Wh_Log(L"M2 probe: optional candidate unresolved [%s]: %s", expected.adapter, expected.exact_name);
            } else {
                Wh_Log(L"M2 probe: required symbol FAIL [%s]: %s", expected.adapter, expected.exact_name);
                required_symbols_found = false;
            }
        }
    }
    return required_symbols_found;
}

}  // namespace

BOOL Wh_ModInit() {
    DWORD build{};
    DWORD revision{};
    if (!current_build(build, revision)) {
        Wh_Log(L"M2 probe: Windows build query failed");
        return FALSE;
    }
    const bool exact_build = build == kTierABuild && revision == kTierARevision;
    const bool override_requested = Wh_GetIntSetting(L"pendingValidationOverride") != 0;
    const bool override_confirmed =
        Wh_GetIntSetting(L"confirmPendingValidationOverride") != 0;
    if (!exact_build && !(override_requested && override_confirmed)) {
        Wh_Log(L"M2 probe: unsupported build %lu.%lu; override not confirmed", build, revision);
        return FALSE;
    }
    if (!validate_modules() || !validate_symbols()) {
        return FALSE;
    }
    if (!kRendererGatePassed) {
        Wh_Log(L"M2 probe: BLOCKED by M1 Renderer gate; no hook installation attempted");
        return TRUE;
    }

    Wh_Log(L"M2 probe: activation is deliberately absent from the probe-only source");
    return TRUE;
}

void Wh_ModUninit() {
    // Probe-only: no hook, renderer, worker, or host resource exists to release.
}
