// The session's module inventory watch (0.3.1, 2026-12-20; docs/release-0.3.1-plan-2026-12-20.md, S2).
// Every 500 ms the runtime lists Explorer's modules to see whether another XAML diagnostics tool has loaded
// (TranslucentTB's ExplorerTAP.dll, a Windhawk mod). The list gives one of three answers: clear, foreign, or unknown
// when it could not be read (Windows short of commit memory refuses the snapshot). Before 0.3.1 unknown counted as
// foreign. On 2026-12-20, a moment of memory exhaustion ended a six-hour session as if a tool had loaded, and the glass
// stayed off until Explorer restarted (docs/resume-after-dwm-restart-2026-12-20.md). Now:
//   - foreign ends the session at once;
//   - unknown ends it only after 30 s without a readable inventory;
//   - at the end, a session that has already released its diagnostics (the product build does it 2 s after binding)
//     has nothing left to unsubscribe and ends clean, whatever the inventory says: a tool that is really there refuses
//     the next admission anyway. A session still subscribed retries an unknown inventory for up to 5 s, then abandons
//     (no Unadvise against a possible new owner, the pending marker kept) on foreign or a still unknown inventory.
// No Windows dependency, so the CMake test (tests/runtime_inventory_watch_tests.cpp) runs the same code.
#pragma once
#include <cstdint>
namespace lg_runtime {
enum class Inventory { clear, foreign, unknown };
// Why a session ended for a foreign tool, as the channel's foreign_reason shows it.
enum class ForeignReason : long { none = 0, module = 1, unreadable = 2, detached = 3 };
struct InventoryWatch {
    static constexpr std::uint64_t unreadable_limit_ms = 30000;
    bool in_unknown = false;
    std::uint64_t unknown_since = 0, longest_unknown_ms = 0;
    long unknown_reads = 0;
    // One reading at `now` (milliseconds, any monotonic clock): why the session must end, or none.
    ForeignReason read(Inventory reading, std::uint64_t now) noexcept {
        if (reading == Inventory::foreign) return ForeignReason::module;
        if (reading == Inventory::clear) { in_unknown = false; return ForeignReason::none; }
        ++unknown_reads;
        if (!in_unknown) { in_unknown = true; unknown_since = now; }
        const std::uint64_t run = now - unknown_since;
        if (run > longest_unknown_ms) longest_unknown_ms = run;
        return run >= unreadable_limit_ms ? ForeignReason::unreadable : ForeignReason::none;
    }
};
// The end of a session. subscribed: an Unadvise is still owed (diagnostics not released). foreign_seen: the watch or
// a foreign site detach ended the session. last: the inventory after the retries (read only while subscribed).
enum class Teardown { unsubscribed, unadvise, abandon };
constexpr Teardown teardown(bool subscribed, bool foreign_seen, Inventory last) noexcept {
    if (!subscribed) return Teardown::unsubscribed;
    if (foreign_seen || last != Inventory::clear) return Teardown::abandon;
    return Teardown::unadvise;
}
// How long the last check before an Unadvise retries an unknown inventory, and how often.
inline constexpr unsigned teardown_retry_ms = 5000, teardown_retry_step_ms = 250;
}
