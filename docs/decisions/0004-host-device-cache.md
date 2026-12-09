# ADR-0004: bounded host device cache

Status: selected for the local runtime candidate; native acceptance pending.

## Evidence

WGC controls and the complete Runtime control retain roughly four handles per
two-surface session when creating new D3D devices each time. Session-local reuse
removes enable/disable churn but whole-session teardown still reproduces it.
Thirty-second settling and close-time ClearState/Flush do not remove that trend.
This does not identify the underlying retained Windows/driver object.

## Decision

Keep one bank of at most two private D3D devices in the resident runtime DLL.
Only one Runtime may lease it at a time, on the original UI thread. An initially
disabled session creates no devices. Normal stop closes capture pools/sessions,
graphs, textures, swapchains, output visuals, bindings and capture leases, and
releases exclusive ownership of the bank. Healthy devices stay cached for the
next session. A removed device is discarded before later explicit activation.
Failed activation and incomplete cleanup do not permit overlapping owners.

The bank contains no consent, settings, root, HWND, capture object or channel.
The DLL already refuses unload; the bank is explicitly process-resident and is
reclaimed on host exit. Do not run its D3D destructor from loader-lock shutdown.
An owned direct Runtime can instead use a scope-owned bank for final destruction
measurement, or omit a bank to retain the old per-session control.

Loading another runtime build into the same host is rejected by both launcher
and native helper. Upgrading requires a fresh host, preventing an accumulation
of one resident cache per build. Unknown module inventories fail closed.

## Tradeoffs and limits

Stopped rendering retains the devices and their driver allocations. Cleanup
acknowledges restored UI and closed active resources, not an empty process or
zero cached GPU memory. Devices from different session slots are not shared.
Thread migration, actual device reset and repeated reset resource behavior need
separate coverage. This is controlled reuse, not proof that the OS retention
root cause has been fixed.

Owned fifty-session and five-hundred-subscription runs remove linear handle
growth. Private memory still rises with diminishing increments during repeated
connections. The same-binary 500-cycle RTSS-absent comparison reproduces that
growth (about 14.32 MiB from cycle 5 to 500), so RTSS is not required for it;
memory acceptance remains open. A later RTSS-absent 2,000-cycle run also fails
to establish a plateau: cycle 1,000 to 2,000 adds 7,929,856 private bytes.
An owned-only HeapOptimizeResources control decommits 6,340,608 bytes after
500 cycles, confirming some reclaimable heap cache without explaining all
growth. Do not use process-wide heap trimming as an Explorer runtime fix.
Subsequent heap tracing and Microsoft source review identified an independent
callback BSTR ownership leak, now fixed across all three TAP implementations.
The fixed 2,000-cycle run reduces second-thousand private growth to 2,629,632
bytes (about 67% less); remaining growth is not yet qualified as bounded.
The latest evidence is in the runtime validation report. Automatic native
reconnect remains disabled until the remaining resource and recovery checks.
