// Why a DWM that held the adapter ended (0.3.1, mods/liquid-glass-dwm/adapter/dwm_exit.hpp): exits for want of memory
// or for a lost graphics device are not counted as the adapter's crash; everything else is, as before.
#include "../mods/liquid-glass-dwm/adapter/dwm_exit.hpp"
#include <cstdio>
using namespace lg_dwm;
static int failures = 0;
static void check(bool ok, char const* what) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++failures; }
int main() {
    // The shape of a Dwminit event as EvtRender gives it (2026-12-20; the display name is a placeholder).
    const std::wstring dwminit =
        L"<Event xmlns='http://schemas.microsoft.com/win/2004/08/events/event'><System><Provider Name='Dwminit'/>"
        L"<EventID Qualifiers='16384'>0</EventID><TimeCreated SystemTime='2026-12-19T20:19:15.0000000Z'/></System>"
        L"<EventData><Data>0xc00001ad</Data><Data>1</Data><Data>Example Display Adapter</Data></EventData></Event>";
    std::uint32_t code = 0;
    check(first_data(dwminit) == L"0xc00001ad", "the first data value of a Dwminit event is its exit code");
    check(parse_code(first_data(dwminit), code) && code == 0xC00001ADu, "the exit code is read");
    check(exit_cause(code) == ExitCause::memory, "0xc00001ad is out of memory");
    check(exit_cause(0xC0000017u) == ExitCause::memory && exit_cause(0xC000012Du) == ExitCause::memory, "no memory and the commit limit are out of memory");
    check(exit_cause(0x887A0005u) == ExitCause::device && exit_cause(0x887A0007u) == ExitCause::device, "device removed and reset are a lost device");
    check(exit_cause(0xFFFFFFFFu) == ExitCause::other, "0xffffffff (ended by another process) is another cause");
    check(exit_cause(0xC0000005u) == ExitCause::other, "an access violation is another cause");
    check(!parse_code(L"", code) && !parse_code(L"c00001ad", code) && !parse_code(L"0x12345678ab", code) && !parse_code(L"0xzz", code), "anything but 0x and 1-8 hex digits is refused");
    check(first_data(L"<Event><EventData><Data/></EventData></Event>").empty() && first_data(L"<Event><System/></Event>").empty(), "no data value gives nothing");
    const std::wstring fault =
        L"<Event><System><Provider Name='Application Error'/><EventID>1000</EventID></System><EventData>"
        L"<Data Name='AppName'>dwm.exe</Data><Data Name='AppVersion'>10.0.22621.1</Data><Data Name='ModuleName'>lg_dwm_adapter.dll</Data></EventData></Event>";
    check(adapter_fault(fault), "a fault of dwm.exe in lg_dwm_adapter.dll names the adapter");
    check(!adapter_fault(L"<Event><EventData><Data>dwm.exe</Data><Data>dwmcore.dll</Data></EventData></Event>"), "a fault of dwm.exe elsewhere does not");
    check(!adapter_fault(L"<Event><EventData><Data>explorer.exe</Data><Data>lg_dwm_adapter.dll</Data></EventData></Event>"), "another program's fault does not");
    check(!counted(true, ExitCause::memory, false), "out of memory, no adapter fault: not counted");
    check(!counted(true, ExitCause::device, false), "a lost device, no adapter fault: not counted");
    check(counted(true, ExitCause::memory, true), "out of memory with a fault in the adapter: counted");
    check(counted(true, ExitCause::other, false), "another cause: counted");
    check(counted(false, ExitCause::unknown, false), "no record of the exit: counted");
    std::printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
