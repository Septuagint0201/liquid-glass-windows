// Why a DWM that held the adapter ended (0.3.1, 2026-12-20; docs/release-0.3.1-plan-2026-12-20.md, S5).
// Windows records each DWM exit in the Application log: provider Dwminit, event 0, "The Desktop Window Manager process
// has exited. (Process exit code: 0x..., Restart count: n, Primary display device ID: ...)", with the code as the
// event's first data value. On 2026-12-20 the owner's DWM ended with 0xc00001ad when test VMs used up the PC's commit
// memory; the launcher counted that as a crash of the adapter, and the DWM part needed "Allow it again".
// Now an exit for want of memory or for a lost graphics device, with no application error naming the adapter, is not
// counted. Every other exit, and an exit with no record, counts as before. Pure functions, so the CMake test
// (tests/dwm_exit_tests.cpp) runs them; launcher.cpp reads the events.
#pragma once
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <string>
#include <string_view>
namespace lg_dwm {
enum class ExitCause { unknown, memory, device, other };
inline ExitCause exit_cause(std::uint32_t code) noexcept {
    switch (code) {
    case 0xC00001ADu:   // STATUS_FATAL_MEMORY_EXHAUSTION ("could not allocate additional memory")
    case 0xC0000017u:   // STATUS_NO_MEMORY
    case 0xC000012Du:   // STATUS_COMMITMENT_LIMIT
        return ExitCause::memory;
    case 0x887A0005u:   // DXGI_ERROR_DEVICE_REMOVED
    case 0x887A0006u:   // DXGI_ERROR_DEVICE_HUNG
    case 0x887A0007u:   // DXGI_ERROR_DEVICE_RESET
    case 0x887A0020u:   // DXGI_ERROR_DRIVER_INTERNAL_ERROR
        return ExitCause::device;
    default:
        return ExitCause::other;
    }
}
inline const wchar_t* cause_text(ExitCause c) noexcept {
    switch (c) {
    case ExitCause::memory: return L"Windows ran out of memory";
    case ExitCause::device: return L"the graphics device was lost or reset";
    case ExitCause::other: return L"another cause";
    default: return L"no record of why";
    }
}
// The text of the first <Data> element of an event's XML (as EvtRender gives it), or empty.
inline std::wstring first_data(std::wstring_view xml) {
    const auto data = xml.find(L"<EventData>");
    if (data == std::wstring_view::npos) return {};
    auto open = xml.find(L"<Data", data);
    if (open == std::wstring_view::npos) return {};
    open = xml.find(L'>', open);
    if (open == std::wstring_view::npos || xml[open - 1] == L'/') return {};
    const auto close = xml.find(L"</Data>", open);
    if (close == std::wstring_view::npos) return {};
    return std::wstring(xml.substr(open + 1, close - open - 1));
}
// "0xc00001ad" -> code; false for anything else.
inline bool parse_code(std::wstring_view text, std::uint32_t& code) {
    if (text.size() < 3 || text.size() > 10 || text[0] != L'0' || (text[1] != L'x' && text[1] != L'X')) return false;
    std::uint32_t v = 0;
    for (auto c : text.substr(2)) {
        const int d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
        if (d < 0) return false;
        v = v * 16 + static_cast<std::uint32_t>(d);
    }
    code = v;
    return true;
}
// Whether an Application Error event's XML is a fault of dwm.exe in the adapter (lg_dwm_adapter*.dll).
inline bool adapter_fault(std::wstring_view xml) {
    std::wstring lower(xml);
    for (auto& c : lower) c = static_cast<wchar_t>(std::towlower(c));
    return lower.find(L">dwm.exe<") != std::wstring::npos && lower.find(L">lg_dwm_adapter") != std::wstring::npos;
}
// The decision: counted as the adapter's crash, or not.
inline bool counted(bool exit_recorded, ExitCause cause, bool fault_in_adapter) noexcept {
    if (fault_in_adapter || !exit_recorded) return true;
    return cause != ExitCause::memory && cause != ExitCause::device;
}
}
