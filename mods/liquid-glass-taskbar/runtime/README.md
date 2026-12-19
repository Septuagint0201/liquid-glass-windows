# Local Taskbar runtime candidate

This is the next adapter implementation, not an installed or release-ready mod.
The 2026-10-02 bounded native controls and owner-loss runs pass. Visual checks cover
glass, icons, Start menu, tray, notification/control center, tooltips and restoration.
Broader lifecycle/performance coverage remains open. The independent CLI watcher
also passes owned/native tests.
The default is disabled. The native launcher supports only the exact validated
22631.6060 images, one display and a primary bottom Taskbar. Unknown identity,
existing diagnostic consumers and unconfirmed previous cleanup block admission.
There is no existing-consumer override. Module absence alone does not prove
exclusive ownership; that remains an explicit operator attestation.

Both default and dual admission reject auto-hide before any diagnostics connection.
Native bindings recheck the same read-only shell mode before visual/capture-policy
mutation and every 100 ms of UI-thread rendering. Enabling auto-hide during an
activation faults that surface and restores its original output/capture state.
For the same root generation, disabling auto-hide alone does not retry; a new
explicit retry is needed and cannot bypass a still-unsupported mode. This is
safe rollback, not support for rendering through auto-hide animations.
Owned controller tests supply a local environment predicate to verify initial
refusal, unchanged-geometry mode changes, restored pixels and peer isolation
without modifying the actual shell setting.

The separate `build.ps1 -OwnedTest -AutoHide` pilot adds hide/reveal suspension
for one primary bottom taskbar. It is not enabled in the default or dual build.
The native adapter accepts only a validated vertical hide corridor on the same
monitor/DPI and fully aligned expanded viewport. Hidden or moving output closes
its capture/graph/visuals and restores the original background/capture policy.
An expanded layout must remain valid for 250 ms before automatic fresh-source
activation; brief reveals restart the interval. A hide observed inside surface
tick also suspends and resets that interval. Genuine faults remain latched and
revoked consent prevents reactivation. Unknown geometry fails closed.

Use `control.ps1 -Action start -AutoHideExperiment` with this separate build,
the existing explicit consent switches, and at most 120 seconds. Scope is never
saved. The runner rejects combined dual/profile, normal toggle/steady modes and
the long validation suite; native acceptance needs a separate visibility/frame/
capture-restoration witness. Owned `--runtime-reveal-control $ownedTap $hostExe`
passes 20 hide/reveal cycles, incomplete-reveal bounces, an intra-tick hide,
restoration pixels, consent and fault isolation. The injected owned DLL has no
native geometry callback, so its normal lifecycle regression alone does not
prove native hide animation support. The corrected 90-second native witness
passes two hidden pauses and automatic reveals, capture restoration, final
cleanup and settings restoration. Visual checks confirm native background while
expanding, glass after full expansion and final appearance restoration. This is
the intended pause/stability behavior; no claim of glass during the animation is
made. Click and flicker checks remain unconfirmed; the candidate stays experimental
and single-display.

The separate `build.ps1 -OwnedTest -DualDisplay` candidate enables a bounded
two-display experiment on the same exact OS/images. It requires exactly one
primary and one secondary visible full-width bottom taskbar on distinct monitors,
the same UI thread, auto-hide off, and the pipeline's same-adapter SDR checks.
The default build still refuses multiple displays. Run this candidate only with
`run.ps1 -DualDisplayExperiment -RequireSteadyProgress -Mode review`, explicit
existing consent/ownership switches and at most 120 seconds. Capture consent
covers both taskbar HWNDs, including their foreground in recordings. The long
stability runner refuses this experimental build before disrupting the desktop.

Discovery matches root/source XamlRoot COM identity and the source's public
child HWND ancestry. It keeps bounded weak source/root records, retires them on
Remove, and assigns slots by verified primary/secondary host class, not callback
order or geometry. Unknown identity and an unsupported separate UI thread stay
inactive. A duplicate candidate cannot replace a still-bound root.

Rendering uses the source child HWND's verified physical viewport and XamlRoot
size. An aligned inner root may overrun that viewport by up to the observed one
physical pixel (with a small floating-point allowance); the glass plane stays
fixed to the viewport and native content is not resized. Undersized, larger or
misaligned roots fail closed. Source/host geometry, root dimensions and origin
are checked during rendering; a change faults only that surface until explicit
retry. `--runtime-viewport-control` tests the one-pixel case, rejected over/under
sizes, peer progress and recovery using two owned windows.

Channel version 4 retains each slot's state/presents and adds state 6 (suspended).
States 0..5 retain their previous meanings. Keep the reader,
DLL and helper built with this version together; older channels are rejected.
The dual runner requires both slots to pause/resume and continue rendering;
aggregate progress cannot hide a dead peer. A failed progress assertion remains
a failure even when final cleanup succeeds; only an explicit cleanup/Unadvise
acknowledgement clears the connection marker in that failure path.

`inspect-displays.ps1` is a read-only inventory for preparing display tests. It
prints monitor/work rectangles, primary flags, primary/secondary taskbar HWNDs,
their owning PIDs and window DPI, and the current auto-hide flag. The temporary
DPI context belongs only to the calling thread and is restored before return.
It changes no display/shell settings, connects no diagnostic subscriber, and
cannot waive native admission. Enumeration is an observation, not an atomic
topology transaction or proof of HDR, refresh-rate or GPU compatibility. Run it
again after a user-arranged topology/DPI change, before choosing the next test.

The owned reader's `--runtime-display-control $ownedDll $hostExe` requires exactly
two active monitors before creating any fixture/connection. It places one owned
root per monitor and reports window DPIs, then runs the normal TAP lifecycle
checks. Equal DPI values do not count as mixed-DPI coverage. Physical layout and
same-adapter SDR capture guards still apply. Native multi-display admission is
unchanged; passing owned roots alone cannot enable secondary native taskbars.
`--runtime-display-lifecycle-control $ownedDll $hostExe` adds hide/move/resize
and cross-monitor rollback, peer progress while faulted, explicit retry after
returning to the original monitor/DPI, three active root recreations and two
minutes of rendering. Cross-monitor rollback is not seamless DPI migration.

`build.ps1` builds inert binaries. `-OwnedTest` additionally builds
`owned_runtime.dll`, with an owned-window discovery gate and test-only lifetime
observations.
Do not substitute that DLL for the native candidate. Shared rendering, settings,
heartbeat, UI dispatch, cleanup and subscription logic are exercised through it.

`test-owned-successor.ps1 -ProbePath $reader -RuntimeDirectory $build
-SuccessorDll $independentTap -OutputDirectory $freshEvidence` prints an inert
plan. Add `-Run` for two fresh owned processes: initially disabled, then rendering.
Use the default unprofiled `-OwnedTest` runtime, a freshly built real-desktop
reader and `owned_diagnostics_A.dll` from the independent owned diagnostics test
TAP. The wrapper records artifact hashes and stops on failure.

Each case holds the original two XAML roots for a 30-second workload, gracefully
stops through the real controller, and requires an independent cleanup/Unadvise
ACK, controller exit, a signaled handle to the actual worker thread and release
of all RuntimeTap members. It then waits 30 seconds before connecting the
independent consumer. Four new Add/Remove pairs across 90 seconds prove that
consumer's subscription works; mutations before Advise and after Unadvise are
negative controls. Old callback totals must stay unchanged, the original roots
and restored surface properties must remain intact, and the successor's actual
worker must exit. Each child is bounded to 240 seconds. There is no Explorer
connection. These observations do not prove native same-host restoration or
complete disposal of every object created by InitializeXamlDiagnosticsEx.

Lifetime exports exist only in the owned DLLs and validate the caller's buffer
size. The legacy independent TAP stats layout is unchanged; the new lifetime
API has a separate name so older readers cannot receive an enlarged structure.

The runtime holds one diagnostics subscription for its lifetime. Commands change
rendering only. The versioned shared-memory channel contains configuration and
counters, no pixels or pointers. A mutex serializes writers; odd/even revisions
prevent partial configuration from becoming active. Unfinished writes stop the
session after one second. Owner process identity and a two-second heartbeat
bound prevent a lost controller from leaving output active.

Capture-policy restoration can run on the worker while the UI is stalled.
Background/tree cleanup remains on the UI thread and must acknowledge completion
before Unadvise. A newly detected known consumer triggers cleanup **without**
calling stale Unadvise; ownership is marked abandoned and reattachment remains
blocked. This does not preserve an unknown consumer or prove coexistence.

Frames use the unchanged WGC/GPU crop/HLSL path. Original background visibility,
capture affinity and our temporary HWND property are restored. Faulted surfaces
stay disabled until explicit retry or a fresh root generation; there is no
automatic retry loop. Layout/DPI/visibility changes that the current binding
cannot support fail closed. The default single-display four-hour soak passes;
broader physical GPU reset, auto-hide, additional-display and high-refresh
support retain their separate acceptance limits in the roadmap.

Each host slot lazily owns one private D3D device. Disable, consent revocation,
source failure and root replacement still close the capture pool/session, graph,
swapchain and output visuals; a healthy device is reused on the next activation.
Close clears its old context bindings, flushes deferred destruction and drains
the inspected debug messages. These operations occur at close, not per frame.
A removed device is discarded before a later explicit activation. Final session
cleanup releases exclusive bank ownership, but **retains at most two devices**
in the resident DLL until host exit. No device is created while initially disabled.
The bank accepts only one Runtime on the original UI thread. Different runtime
build paths cannot be loaded into the same host; restart before upgrading.
[ADR-0004](../../../docs/decisions/0004-host-device-cache.md) records the lifetime
and memory tradeoff. This removes the observed +4 handles per whole session in
owned controls, but private-memory and physical-reset acceptance remain open.

`control.ps1` adds a local preview entry point. `-Action settings` reads inert
defaults; `-Action save -FramesPerSecond 60 -Seconds 3600` atomically saves only
those preferences. Unknown fields/versions and malformed files are rejected.
`control.ps1` never persists consent, automatic startup, diagnostics ownership or
enabled state. The one exception is `startup.ps1 -Action install` (always-on
stage 2), run manually. It saves the three consents tied to one
build's file hashes and places one Startup-folder shortcut; `-Action remove`
deletes both. The shortcut runs Windows PowerShell, which finds PowerShell 7 at
each sign-in and hands it the launch: the first `pwsh.exe` on PATH, else
`%ProgramFiles%\PowerShell\7`, else the copy that ran the install if it is still there.
Files default to `%LOCALAPPDATA%/LiquidGlassTaskbar/`; tests use their own directories.
This is a development CLI, not the future installed Mod UI.

`-Action start -RuntimeDirectory $build` requires the same three explicit runtime
consent/ownership switches as `run.ps1`. Keep that console open. From another
console, use the same build and `-Action status|disable|enable|revoke-consent|retry|stop`.
Enable again requires `-AllowWholeTaskbarCaptureExclusion`. The command entry
verifies controller PID/start time and helper hash; it never executes a helper
path read from the state file. Successful cleanup removes its session state.
Controller target loss exits promptly without fabricating an Unadvise result.

For the separate dual-display build, pass `-DualDisplayExperiment` to
`control.ps1 -Action start`. This automatically requests per-slot steady-progress
checks and requires a saved or explicitly overridden duration of 30..120 seconds.
The default 3600-second preference is rejected before admission. The experiment
flag and consent are never saved; each start must explicitly supply them. The
runner still checks that the build's dual-display flag matches the invocation.

## Commands

```powershell
& mods/liquid-glass-taskbar/runtime/build.ps1 -OwnedTest
# Read-only admission:
& mods/liquid-glass-taskbar/runtime/run.ps1
```

Native execution requires a separately approved session with the foreign
consumer absent. It temporarily excludes the **entire Taskbar, including icons**,
from supported capture/recording APIs and replaces the original background.
The runtime does not stop third-party apps, restart Explorer, install a service,
or change startup settings.

```powershell
# $build is the absolute directory printed by build.ps1.
& mods/liquid-glass-taskbar/runtime/run.ps1 -RuntimeDirectory $build -Run `
  -Seconds 60 -ExerciseControls -ExclusiveDiagnosticsOwner `
  -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement
# Separately approved loss-of-controller control:
& mods/liquid-glass-taskbar/runtime/run.ps1 -RuntimeDirectory $build -Run `
  -Mode owner-loss -Seconds 30 -ExclusiveDiagnosticsOwner `
  -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement
```

The first command cycles rendering three times, applies the 60-fps setting, then
waits for its automatic stop. The second intentionally terminates only its own
controller and uses an independent observer for cleanup acknowledgement. Both
preserve the diagnostics uncertainty marker unless cleanup and unsubscribe are
confirmed. Never delete the marker merely to retry.

For a separately authorized sustained review, add `-RequireSteadyProgress` with
`-Mode review` and `-Seconds 180`. After any initial toggle sequence, the launcher
samples status every five seconds and requires healthy rendering and increasing
present counts; a stall/fault stops the review through normal cleanup. Samples
are appended immediately to `steady-progress.jsonl` and saved on exit to
`steady-progress.json`, including failed observations. Each sample includes a
schema and monotonic elapsed seconds since controller launch. A partial journal
survives launcher interruption but does not establish successful cleanup or a
passed test. A nonzero final frame count alone is insufficient. This bounded
run is not a long soak or
a guarantee that the requested fps is achieved.

Add `-RequireFullDuration` for a duration-qualified fixed-setting review (at
least 60 seconds, `-RequireSteadyProgress`, no toggle sequence). After clean
controller exit, host continuity and cleanup checks, `stability-summary.json`
records measured coverage, frame rate and whole-Explorer resource deltas. The
offline collector rejects early clean exits, unhealthy/missing samples, frame
or CPU counter resets, and observation gaps over 10 seconds. First and last
healthy observations must be within 10 seconds of their requested endpoints;
the healthy observation span must cover at least requested duration minus 15
seconds. Clean controller exit must be observed between requested minus 2 and
requested plus 20 seconds after launch (the report's `controller_elapsed_seconds`
includes the observation delay). These explicit margins cover polling, startup
and shutdown, not an assertion of uninterrupted pixel observation. UTC changes
do not affect duration.
Final cleanup is mandatory; a terminal shutdown sample is permitted only as a
late, nonfaulted suffix. A short calibration cannot qualify a four-hour soak,
and resource deltas do not close the deferred memory or power acceptance gates.

`-FramesPerSecond 30|60` selects the initial cap (default 30), records it in
`runtime.json`, and sends the setting before enabling output. `-ExerciseControls`
still ends its toggle sequence at 60. Use the explicit initial setting without
toggles for an uninterrupted cadence measurement.

Owned lifecycle coverage uses the same runtime DLL with the owned discovery gate:

```powershell
# $reader, $ownedDll and $hostExe are absolute built-artifact paths.
& $reader --runtime-lifecycle-control $ownedDll $hostExe
```

This performs three host-change rollback/retry checks (hidden, moved, resized),
three active root recreations and 120 seconds of rendering with 30/60-fps settings,
followed by real controller termination and independent cleanup observation.
It proves fail-closed behavior for unsupported host changes, not automatic-hide
or multi-monitor support. Handle samples are diagnostics, not leak certification.

`--runtime-cadence-control $ownedDll $hostExe` instead samples four 10-second
intervals at alternating 30/60 caps. Frame counts are aggregated across two owned
surfaces; dividing by two is an average, not a per-surface or native-host guarantee.
The owned DLL additionally logs tick/fresh/due/busy counts per rate phase. These
trace counters are compiled out of the native DLL. Existing owner-loss and
restore/unsubscribe checks still run; there is no Explorer connection.

While a session is active, the printed ID accepts `session_host.exe --command
SESSION status|disable|revoke-consent|retry|fps|stop`. `fps` takes `30` or `60`.
`enable` additionally requires `--allow-whole-taskbar-capture-exclusion`.
Configuration is per-session; persistence and a settings UI are not implemented.

Quality profiles (`style quality=visual-first|power-saver|custom`,
`style battery_saver=on|off`, and the `quality` status command) and the
always-on keeper (`always_on.ps1 -Action start|status|stop`, sessions without a
time limit) are described in
quality profiles and always-on (development notes, not published).
The keeper takes the three consent switches on every start and saves none of them.

Style profiles (named looks: `style.ps1 profile list|show|save|use|rename|delete`) and the
backdrop switch (`style.ps1 backdrop auto|live|still`, applied in the running session, with
`auto` choosing the still backdrop on a virtual display such as a VDD) are described in
style profiles and backdrop (development notes, not published).
`style.ps1` finds the keeper's session by itself; the same commands are
`session_host.exe --command SESSION style-profile ...|backdrop ...` and, without a session,
`session_host.exe --style-profile ...`.

Current evidence and blockers:
runtime validation (development notes, not published).

The owned static optical regression uses `real_desktop_probe.exe
--optical-centerline-control`. It feeds a generated ramp through the production
HLSL and checks refraction and dispersion independently across a Taskbar-shaped
capsule's centerline. It captures no desktop pixels and connects to no native
host. Passing it does not replace native visual review or source-coverage checks.

The adapter bounds backdrop colors to the native Taskbar rectangle before blur,
refraction and dispersion. A cached GPU pass extends the first valid row into the
capture padding; outside colors cannot enter the optical input. Padding and field
geometry are retained. Rim/specular lighting is fixed-direction lighting, not an
environment reflection. `--optical-edge-source-control` reproduces outside-blue
leakage without the domain and requires bit-identical output with the domain,
while retaining an inside-blue positive control. All input is generated.

`--optical-cost-control` measures 600 generated 2560x124 graph submissions after
60 warmup frames, with asynchronous GPU queries. Capture, presentation and CPU
Flush cost are excluded; these numbers are not end-to-end frame-time acceptance.

`--runtime-soak-control $ownedDll $hostExe` runs two owned surfaces for five
minutes at cap 60, sampling progress, process private/working-set bytes, handles
and CPU every 30 seconds. CPU is the entire fixture's percentage of one logical
core, not an attributable Explorer/runtime measurement. Controller death, stalled
UI capture-policy restoration and unsubscribe checks follow. This bounded test
does not establish leak-free operation or replace a long native soak.

`--runtime-stress-control $ownedDll $hostExe` uses a bounded 600-second controller
lease for 50 enable/disable cycles, three consent revoke/re-enable cycles, three
host-change faults, ten alternating root recreations and 120 seconds of steady
rendering. Every activation requires both roots to suppress their original
background after a successful Present; every stop checks background/tree,
capture affinity and lease-property restoration. Retry/fps changes must not
restart rendering without capture consent. Owner death, stalled UI and final
unsubscribe checks follow. Resource snapshots are diagnostic observations, not
leak acceptance. These are owned roots, not Explorer restarts.

`--runtime-device-resource-control` and `--runtime-capture-resource-control`
isolate 50 cycles of two private D3D devices, without/with WGC respectively.
They do not attach diagnostics, create XAML output or change the Taskbar. Both
sample process handles/private bytes every ten cycles and during a thirty-second
settle, and report whether RTSS is loaded. The capture control requires three
accepted frames per source; no pixels are read back or saved. Their PASS means
the control completed, not that observed resource growth is acceptable.

`--runtime-capture-stage-control` isolates item, device wrapper, frame pool,
session, start and three-frame polling in six successive 30-cycle stages on one
device. The resource variants `--runtime-capture-reuse-device-control`,
`--runtime-capture-flush-control` and `--runtime-capture-queued-control` compare
device reuse, close-time ClearState/Flush, and a fixture-owned dispatcher queue.
Only session device reuse is selected for runtime use; the queued alternative
is a diagnostic control and does not change the runtime's free-threaded pool.

`--runtime-session-resource-control` keeps one process and two owned XAML
fixtures alive while creating and destroying 50 complete Runtime/Policies/Channel
instances. Each session starts disabled, presents at least three frames per
surface in each of two activations, reuses exactly one device per slot, and
checks final cleanup plus restored tree/background/affinity. Resource samples
are taken **after** all per-session objects leave scope, then during a 30-second
settle. Restarting the reader for each cycle would hide process-lifetime growth.
`--runtime-session-soak-control` instead runs one of these sessions for ten
minutes, requiring progress on each surface and sampling resources every thirty
seconds before the same stop/destruction checks. Both modes bind owned roots
directly: no diagnostics connection, subscription coverage or native Taskbar
mutation. Their PASS indicates functional completion, not resource acceptance.
Run the reader hidden with an external watchdog (240 seconds for repetition,
720 seconds for soak); keep the two modes sequential to avoid capture contention.

`--runtime-cached-session-control` repeats the fifty sessions with one bank,
checks overlapping-owner and UI-thread-migration rejection, then releases the
owned bank when its scope ends. `--runtime-reconnect-control $ownedDll $otherDll`
runs fifty actual Initialize/Advise/Unadvise cycles in one process, asserts the
other existing DLL path is rejected, and checks both outputs/restoration.
`--runtime-reconnect-long-control` uses the same arguments for 500 cycles.
Both DLL arguments name existing `owned_runtime.dll` files in distinct build
directories; only the first is loaded. Owned TAP lifetime logging counts live
objects; the native build omits this instrumentation.

Owned memory isolation modes use the same DLL arguments:
`--runtime-reconnect-idle-control` performs 500 connections without enabling
rendering; `--runtime-reconnect-extended-control` performs 2,000 full cycles;
`--runtime-reconnect-trim-control` performs 500 full cycles, waits 30 seconds,
then requests unused LFH-cache decommit in the test process only. The latter
is a diagnostic experiment, not a native runtime fix or a leak-free assertion.
Cycles 1..N are actual sessions; N+1..N+6 are five-second settle samples;
N+7 follows owned target/window teardown and the XAML-manager close request
(fixture device/member objects and the resident bank still exist). The optional
trim samples N+8/N+9 occur before target teardown, immediately/5 seconds after
the request; use log order, not cycle sorting, for that diagnostic.

`--runtime-capture-memory-control` and `--runtime-graph-memory-control` take no
DLL arguments. Both perform 500 capture lifetimes on two retained private
devices, clear/flush bindings, check D3D warnings and wait 30 seconds with the
devices retained. The graph variant also creates/renders/destroys the HLSL
graph each cycle. Neither has XAML, Composition presentation or a diagnostics
subscription. Devices then release, followed by another 30-second settle.
Samples 501..506 retain devices, 507..512 follow release. These modes do not
read back or save desktop pixels. VirtualQuery region totals, thread counts
and process heap counts supplement private bytes; they do not identify live
allocation stacks. Run these controls sequentially. Use a 1,800-second watchdog
for the extended reconnect and 600 seconds for each other mode.

The backdrop-source builder accepts an absolute `-OutputDirectory` so a later
control build need not overwrite an in-use or recorded comparison executable.

`experiments/backdrop-source/trace-memory.ps1` prepares a separate UMDH run.
Required absolute inputs are `-ProbePath`, `-OwnedDll`, `-AlternateDll` and
`-DebuggerDirectory` (containing x64 gflags/umdh). Its default is an inert plan.
`-Run` requires an elevated shell and an unused
`lg_memory_heap_probe.exe` IFEO image key; it refuses existing configuration.
The script copies the probe to that dedicated name, enables UST only for that
image, and sets OANOCACHE and a local symbol-cache path only in its environment.
Two checkpoints pause the test between sessions 5 and 200 for heap snapshots.
After capture or failure, it stops its own child, clears its UST flag, restores
the environment and removes its empty image key. Inspect `cleanup.json` rather
than assuming restoration. If the elevated launcher is forcibly terminated,
inspect the dedicated IFEO key and clear UST with
`gflags /i lg_memory_heap_probe.exe -ust`; never apply this to Explorer.
Raw heap dumps/symbols remain under ignored `out/verify/heap-trace/`.

This stack-traced run changes allocator instrumentation and BSTR-cache policy;
its private-byte totals are not directly comparable with ordinary runs. Unknown
symbols remain module/offset evidence. A UMDH warning about missing allocation
stacks is a failed capture, not proof of an empty heap. The first elevated run
captured both snapshots and restored the image key; online symbol comparison
timed out. Offline comparison of the same snapshots passed. The runner now
uses only the local cache: download/resolve any missing symbols separately
after cleanup. Export-only symbol names plus large offsets must not be treated
as exact function attribution. Checkpoint smoke, parser, plan and rejection of
non-elevated execution also passed.

All three project XAML callbacks own their incoming VisualElement strings via
`visual_element_strings.hpp`. The scope guard frees Type, Name, source FileName
and Hash on normal, ignored-node, stop-requested and exception returns. Deferred
work captures handles/COM objects, not these temporary string pointers.
The fixed 200-cycle heap comparison shows no growing SysAllocString traces;
the 2,000-cycle ordinary run still grows 2.51 MiB in its second thousand cycles
(previously 7.56 MiB). Remaining allocation paths include the GPU driver, so
memory acceptance and automatic native reconnect remain gated. See the runtime
validation report for exact artifacts and the distinction from allocator cache.

`validate-stage.ps1 -RuntimeDirectory $build -Phase controls|restarts|soak`
prints an inert plan with binary hashes. Adding `-Run` requires the three runtime
consent/ownership switches. Controls performs fifty native toggles in five
minutes. Each toggle now requires healthy disabled status, unchanged presents
across two disabled observations 250 ms apart, then healthy running status with
new frames after re-enable. `toggle-progress.json` retains completed witnesses;
command submission alone cannot pass a cycle. Restarts requires `-AllowExplorerRestart` and runs ten fresh Explorer
lifetimes for 45 seconds each; soak runs four hours at cap 60. Soak automatically
enables `-RequireFullDuration`; a nominal four-hour launch without measured
duration coverage cannot pass. After cleanup,
soak also requires 30 seconds of responsiveness from the same taskbar Explorer
PID and birth time. Each phase stops on failure. The runner does not close or
restore third-party apps. Prepare a
clean, dedicated host first. Restart coverage here is clean stop/restart/re-admit,
not unexpected-host-loss automatic recovery. Host-wide handle/private/working-set/
CPU samples are collected by `run.ps1`; they are not attributable runtime costs.

`host_continuity.ps1` provides `Watch-LgTaskbarContinuity` for this delayed check
and for external orchestration that restores a third-party diagnostics consumer.
Supply the original host PID/start time, and optionally the restored consumer's
PID/start time; use a new absolute JSONL journal path. A system-recovered Explorer
or a replacement consumer must fail the original lifetime check. Failure samples
remain in the journal. This is a bounded observation, not a guarantee against
later crashes or a substitute for manual appearance/interaction review. Restoring
a consumer and finding its process once is insufficient acceptance evidence.

Same-host restoration of TranslucentTB is currently unsupported: two recorded
Explorer failures occurred after that consumer restarted, including after a
successful 30-second post-cleanup dwell. Use `consumer_restoration.ps1` for an
explicit process boundary after verified controller exit, clean raw ACK and a
cleared pending marker. Retire the exact used Explorer, verify a fresh clean
host, call `Confirm-LgConsumerRestorationTarget` immediately before restoring the
consumer, observe both process lifetimes, and release the returned lease in
`finally` within the same PowerShell invocation. The helper does not launch a
consumer or reconnect the runtime. The October4 four-hour default soak passed
through this recovery route; it does not establish a fix for same-host recovery.

`build.ps1 -OwnedTest -Profile` builds diagnostic DLLs with bounded timing
histograms; the default build omits instrumentation. Use
`--runtime-profile-control $ownedDll $hostExe` for a one-minute two-surface
control, or `session_host.exe --command SESSION profile` during an approved
session. The controller/watcher also prints the final snapshot. Build metadata
records the profile flag and channel version 4; keep DLL and helper builds paired.

### High-refresh experiment

`build.ps1 -OwnedTest -Profile -HighRefresh` creates a separate single-display
experiment with caps 30/60/120/144/240, XAML `CompositionTarget.Rendering`
callbacks and a requested 4-ms timer for discovery/lifecycle fallback. Both
callbacks run on the UI thread with reentrancy/late-callback guards and are
revoked before acknowledging UI cleanup. Owned reports require participation
and revocation evidence for both callback paths. The timer-only 4-ms candidate
remained below 120 fps in owned tests and is retained as earlier evidence.
The default build retains 30/60 and its 8-ms timer. This does not change system timer
resolution, monitor mode, source freshness, shader quality or Present semantics.
In the original variant only newly acquired captures can render, so the cap is an upper bound rather
than a promise of output cadence. UI scheduling and available captures may limit
the actual rate. Native foreground animation remains owned by Windows.

High-refresh DLL/helper/reader use channel version **6**, while default/auto-hide/
dual versions remain **4**. Wrong-version readers/writers reject before command
mutation. Build the reader with `build-multi-window.ps1 -RealDesktop -HighRefresh`
and use `measure-owned.ps1 -HighRefreshExperiment` for separate 60/120/240-cap
measurements, each with the same disabled baseline and 60-second observation as
below. Report parsing verifies experiment/version/dispatch metadata, separates
requested and measured cadence and leaves performance acceptance OPEN.

The native experiment is available only through `run.ps1
-HighRefreshExperiment -FramesPerSecond 120|144|240 -Seconds 30..120
-RequireSteadyProgress` with a matching Profile build. `-Run` still requires the
existing explicit diagnostics/background/capture consent. Scope combinations
with auto-hide, dual display, control cycling, owner-loss or longer sessions are
rejected. Latest-capture remains excluded; the separately selected pending-frame
variant below uses channel 7. All identity, foreign-consumer and cleanup guards remain in force.
Ordinary `control.ps1` saved settings and starts continue to accept only 30/60;
experimental caps cannot be saved or silently carried into later sessions.
Use the matching helper for status/disable/stop on an active experiment.
Neither an accepted command nor a passing model constitutes real high-refresh
or native visual acceptance.

### Repeatable owned measurements

`measure-owned.ps1 -ProbePath <absolute-reader> -RuntimeDirectory <absolute-build>
-OutputDirectory <fresh-absolute-evidence-directory>` prepares a repeatable
30/60-fps default-policy performance comparison; add `-Run` to execute. It uses
`--runtime-performance-control DLL HELPER 30|60`, never connects to Explorer,
and does not stop TranslucentTB, change display settings or trigger GPU reset.
Both caps run in separate probe lifetimes, each with a ten-second disabled CPU
baseline, a fresh enabled generation, three seconds of scheduling warmup and six
ten-second intervals. Both slots must progress and retain valid output. Existing
toggle/root/owner-loss and cleanup/Unadvise checks remain required. The helper
lease is 120 seconds; the outer watchdog is 150 seconds and stops only its child.

The workload records two 480x270 output surfaces, their 480x334 render/capture
ROIs (including 64 pixels above each fixture at its current position), monitor
mode/DPI, reported refresh rate, AC status and four-level blur. Content is a
static fixture on a live, otherwise uncontrolled desktop. Each slot's frame
rate is measured separately. CPU is the entire owned process as a percentage
of one logical core; its sequential active-minus-disabled difference is an
observation, not runtime-attributed CPU or total-machine utilization. Small CPU
measurements are also subject to process-time accounting resolution.

`performance_report.ps1` parses only the final profile for timing populations.
It rejects failed/truncated/duplicate records, missing cleanup, stalled slots,
negative local durations and invalid GPU accounting. Negative WGC ages within
the existing provider tolerance keep the age result unqualified, while leaving
successful collection separately reportable. Pending GPU queries stay explicit.
Per-cap JSON and a combined result preserve these distinctions: collection PASS
never implies performance acceptance. These small owned surfaces do not qualify
native Taskbar cost, high-refresh rendering, power profiles, visual quality or
physical scanout; the active/default renderer and capture policy are unchanged.

Each surface generation warms up 60 render attempts, and GPU crop timing warms
up 60 accepted captures independently. CPU poll/render-copy/Present, capture age
at poll return, capture age at successful Present return, successful Present
intervals, GPU ROI copy and GPU render-to-swapchain-copy are separate populations.
`poll_to_present` measures local QPC elapsed time from starting the selected
capture poll to successful Present return, independent of the WGC timestamp.
GPU render timing excludes Present; ROI copy excludes the WGC producer's work.
Neither API return nor source age proves DWM consumption or physical scanout.
No GPU wait or Flush is added for measurement. Queries still pending at close
are reported, not drained on the UI thread or counted as valid samples.

Histograms use fixed 2,048 buckets: 10 microseconds for CPU/GPU durations and
100 microseconds for ages/intervals. Reported quantiles are upper bounds (overflow
quantiles use the observed maximum); negative timestamps and overflows are
explicit. Storage is bounded, with no per-frame log or pixels. UI publication
occurs at most once per second while running, and on final stop. Atomic words
plus a revision guard prevent mixed snapshots. Results cover each slot's latest
surface generation, not an aggregate of toggles/recreations; slots stay separate.

Small future WGC timestamps permitted by the existing 10-ms provider tolerance
are not clamped to zero. Their count (`invalid`) and maximum negative magnitude
are reported separately; age quantiles then cover only nonnegative observations
and `profile_age qualified=0` prevents absolute-age acceptance. Successful metric
collection/cleanup does not qualify this provider timestamp behavior. Other
duration metrics use local QPC pairs and still require nonnegative values.

The default provider retains its first-valid-frame policy. The experimental
`build.ps1 -Profile -LatestCapture` instead inspects at most two queued captures
and copies the newest valid one. It reduced owned frame age but the first native
profile run regressed cadence; it is not enabled by default or qualified for
release. Timestamp, epoch, size, device and freshness checks remain; neither path
waits, drains without a bound or synthesizes frames on an empty queue.

`-Profile -PendingFrame` adds a second experimental switch, independently usable
with `-LatestCapture`. It keeps an accepted but unattempted source sequence eligible
until a rate slot becomes due, including a callback with no newly acquired frame.
There is still only one current GPU texture, replaced by newer captures. A
sequence is attempted at most once (including a busy Present), ages over 250 ms
and future timestamps over the existing 10-ms tolerance are rejected. Native
defaults remain unchanged pending native validation.

Owned profile builds now maintain a constant-memory shadow replay for every
post-warmup callback and print `pacing_replay schema=2` on close. Original and
pending models consume identical inputs; mismatch counts compare them against
actual grants. Sequence accounting separates uniquely granted input, input
replaced without a grant and the final unattempted tail. These are attempt
decisions, not GPU or scanout losses. Duplicate grants and invalid identity
transitions are explicit errors. The shadow never changes live decisions and
stores no pixels, titles, pointers or raw timeline; its counters do not truncate.
It adds two small model evaluations per owned profiling callback, so a new
performance comparison must use matching instrumentation in both policies.
Native builds do not include this observer. Counterfactual replay does not model
the timing feedback that a different real render workload causes.

Historical schema-less output covered only the first8,192 callbacks; preserve
its `dropped` count and do not infer full-run equivalence from that prefix.
For new high-refresh measurements use `measure-owned.ps1 -FullPacingReplay`
with a build declaring `pacing_replay_schema=2`. This rejects old builds before
launch and requires full replay evidence after execution. The reporter checks
every replay record and matches the final two generations to full schedule
totals (ticks minus warmup, grants, unique fresh input and pending held grants).
Historical logs remain readable without that flag and expose no qualified replay.

### High-refresh scheduling diagnostics

`build.ps1 -OwnedTest -Profile -HighRefresh` now uses experimental channel 6.
It retains Rendering callbacks, the 4-ms timer and first-valid/fresh-only pacing.
Default builds remain channel 4 with their original 8-ms timer and 30/60 caps.
Use a newly built matching `build-multi-window.ps1 -RealDesktop -HighRefresh`
reader and helper; channel 5 tools are intentionally incompatible with the
extended profile layout. The offline reporter can still read historical v5 logs.

`profile_dispatch` exports session-wide Rendering, timer and reentrant callback
counts and a final `detached` witness. `profile_schedule` exports per-slot,
current-generation polling and decision counts, including startup warmup,
fresh input, no fresh input after warmup, fresh input rejected by the pacer,
granted attempts and poll failures. Source dequeue, empty queue and rejected
epoch/nonmonotonic/old-frame counts distinguish source availability from pacing.
No wait, new frame retention, timestamp tolerance or scheduling change is added.

These counters include startup samples; unlike timing histograms, they do not
discard 60 warmup samples. Counts are not capped by pacing replay storage.
Poll-gap counts (>10 ms, >20 ms), maximum gap and elapsed first-to-last poll span
use local QPC. A gap includes time until the next surface poll, including work
on other surfaces and callbacks; it is not a pure dispatcher-latency measurement.
The gap span excludes time before the first and after the last poll. Session
callback totals also include periods when surfaces are disabled.

All diagnostics share the existing atomic profile snapshot, published at most
once per second plus final cleanup. The owned performance report preserves six
live snapshots and the final snapshot, rejecting missing/duplicate records,
inconsistent partitions, generation resets, callback/log mismatches and missing
final detachment. Snapshot-to-snapshot rates must use their own poll-span delta,
because publication can lag the outer ten-second observer. Final grant counts
must match render attempts; dequeues must partition into accepted and rejected
source frames. Valid collection still does not establish high-refresh support.

### Controlled pending-frame comparison

`build.ps1 -OwnedTest -Profile -HighRefresh -PendingFrame` builds the isolated
channel-7 variant. Pair it with a reader built using `-RealDesktop -HighRefresh
-PendingHighRefresh`; the original high-refresh reader/runtime remain channel6.
This enables the existing pending pacer with first-valid capture: an unattempted
sequence can be presented on a later callback without another fresh frame.
It retains the existing 250-ms age and 10-ms future-timestamp bounds. An attempt
consumes its sequence even when Present is busy. No repeated presentation, extra
pixel queue, changed shader or default-policy promotion is introduced.

Channel7 adds `fresh_grants`, `held_grants` and `duplicate_attempts` to each
schedule record. The reporter checks both grant partitions and rejects duplicate
attempts. A fresh frame classified as `paced` can subsequently become a held
grant; it must not be described as permanently dropped. Timing on such an attempt
starts at the current poll; capture/submit age still uses the retained frame's
source timestamp. Absolute-age qualification remains separate.

`compare-high-refresh.ps1 -OriginalProbe <absolute-v6-reader> -OriginalRuntime
<absolute-v6-build> -PendingProbe <absolute-v7-reader> -PendingRuntime
<absolute-v7-build> -OutputDirectory <fresh-absolute-directory> [-Cap 120]`
validates and hashes both pairs before execution. Add `-Run` for four separate
owned process lifetimes in original/pending/pending/original order. Each run has
a 10-second disabled baseline and six 10-second measured intervals. The source
is a compositor-animated white bar on blue, with a two-second period. Captured
pixel changes before and after each measured run verify motion; they do not
assert a fixed capture delivery rate. Witness readbacks are outside timed
intervals. Source visuals and targets are explicitly detached at teardown.
No Explorer connection, taskbar setting or third-party process change occurs.

Use `-MessageWait` for new high-refresh comparisons and individual measurements to
use a bounded `MsgWaitForMultipleObjectsEx` fixture loop instead of the older
unconditional two-millisecond sleep. It wakes on input and preserves the pump's
deadline; no timer-resolution request or runtime scheduling change is made.
The report checks this selection against workload metadata. Keep the choice
identical across both policies. The old loop remains selectable for comparison;
its requested sleep duration is not a measured wake interval.
The October4 clean-process control reached approximately120 fps with message
waiting and71/69 fps after reverting only the fixture pump. Retain the old mode
for reproducing that limitation, not for qualifying high-refresh runtime capacity.
New motion runs reject a loaded `RTSSHooks64.dll` at startup, after the disabled
baseline, after every measured interval and during teardown. The message-wait
report requires the final environment-check witness. Module presence alone
does not establish active interception; refusal prevents claiming an unhooked
comparison from an ambiguous process. It does not alter RTSS configuration.
Exiting only the RTSS main process is insufficient evidence: an observed
`RTSSHooksLoader64` child survived its parent and loaded the module into a fresh
Explorer. For an explicitly authorized clean-environment test, verify the process
family and the actual target module inventory. Do not equate a saved `None`
profile or an absent tray application with module absence.

Individual runs use `measure-owned.ps1 -HighRefreshExperiment -Motion -Caps 120`,
adding `-PendingHighRefreshExperiment` only for channel7. A future authorized
native run also needs that additional flag in `run.ps1`, alongside all existing
high-refresh scope and explicit consent flags. An owned comparison does not
authorize a native session or qualify native high-refresh behavior.
