// The session's module inventory watch (0.3.1, mods/liquid-glass-taskbar/runtime/inventory_watch.hpp): an unreadable
// inventory is not a foreign tool until it stays unreadable for 30 s, and a session with nothing left to unsubscribe
// ends clean.
#include "../mods/liquid-glass-taskbar/runtime/inventory_watch.hpp"
#include <cstdio>
using namespace lg_runtime;
static int failures = 0;
static void check(bool ok, char const* what) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++failures; }
int main() {
    {   InventoryWatch w; bool none = true;
        for (std::uint64_t t = 0; t < 600000; t += 500) none = none && w.read(Inventory::clear, t) == ForeignReason::none;
        check(none && w.unknown_reads == 0, "ten minutes of clear readings never end the session"); }
    {   InventoryWatch w;
        check(w.read(Inventory::foreign, 1000) == ForeignReason::module, "a foreign module ends the session at once"); }
    {   InventoryWatch w; bool none = true;
        for (std::uint64_t t = 0; t <= 29500; t += 500) none = none && w.read(Inventory::unknown, 100000 + t) == ForeignReason::none;
        check(none, "29.5 s of unreadable inventory does not end the session");
        check(w.read(Inventory::unknown, 130000) == ForeignReason::unreadable, "30 s of unreadable inventory ends it");
        check(w.unknown_reads == 61 && w.longest_unknown_ms == 30000, "the unknown readings and their longest run are counted"); }
    {   InventoryWatch w; bool none = true;
        for (int round = 0; round < 20; ++round) {
            const std::uint64_t base = 1000000ull * round;
            for (std::uint64_t t = 0; t < 20000; t += 500) none = none && w.read(Inventory::unknown, base + t) == ForeignReason::none;
            none = none && w.read(Inventory::clear, base + 20000) == ForeignReason::none;
        }
        check(none && w.longest_unknown_ms == 19500, "unreadable runs of 20 s broken by a clear reading never add up"); }
    {   InventoryWatch w;
        w.read(Inventory::unknown, 0); w.read(Inventory::unknown, 10000);
        check(w.read(Inventory::foreign, 10500) == ForeignReason::module, "a foreign module during an unreadable run ends it at once"); }
    check(teardown(false, true, Inventory::foreign) == Teardown::unsubscribed, "released diagnostics: ends clean even with a foreign tool");
    check(teardown(false, false, Inventory::unknown) == Teardown::unsubscribed, "released diagnostics: ends clean with an unreadable inventory");
    check(teardown(true, false, Inventory::clear) == Teardown::unadvise, "still subscribed, clear: Unadvise");
    check(teardown(true, false, Inventory::unknown) == Teardown::abandon, "still subscribed, still unreadable after the retries: abandoned");
    check(teardown(true, false, Inventory::foreign) == Teardown::abandon, "still subscribed, foreign: abandoned");
    check(teardown(true, true, Inventory::clear) == Teardown::abandon, "still subscribed, ended for a foreign tool: abandoned");
    check(teardown_retry_ms == 5000 && teardown_retry_step_ms == 250, "the last check retries for 5 s, every 250 ms");
    std::printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
