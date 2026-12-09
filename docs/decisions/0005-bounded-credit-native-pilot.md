# ADR-0005: Prepare an audited bounded-credit native pilot

- Date: 2026-10-04
- Status: experimental native pilot implemented and short-tested; not promoted
- Scope: taskbar adapter pacing; default runtime and visual design unchanged

## Evidence and decision

The original fresh-frame limiter and anchored pending-frame limiter can replace
captured identities before granting them even when input approaches the cap.
Full callback replay localized this loss before rendering. The bounded-credit
candidate now has separate model, live shadow and actual owned-render evidence.
Select it for the next native pilot, retaining the existing native/default
policies until that pilot is audited and visually reviewed.

The October4 actual channel8 source-stop test passes60/120/144/240: no additional
Presents after stopping the source, rollback in1.509..1.521s, peer progress,
latched fault, explicit rebuild and clean restoration. Three owned measurements
reach59.984/59.984,120.046/120.046 and239.978/239.778fps at60/120/240 settings.
An original/credit/credit/original240-cap comparison then passes all four runs.
Credit produces239.698..239.999fps versus original204.795..226.348fps. All98
performance generations reconcile schedule totals; actual credit decisions
match the independent shadow, with zero budget/identity/duplicate audit errors.
Cleanup, owner loss, stalled-controller rollback and callback removal pass.

This is one sequential comparison with varying capture delivery, including
about234.1inputs/s in its first original run versus239.5 later. It is not a
statistical causal estimate. Same-input shadow accounting supports the loss
diagnosis independently: the last original run replaces1062/990 identities,
while its candidate observer replaces12/40. Actual candidate runs replace
10/26 and12/32. These owned results preceded the native pilot below.

## Integration conditions

- Keep channel8 owned-only. A native experiment needs a distinct version and
  explicit build/launch/report identity; older helpers must refuse it.
- Export constant-memory, generation-scoped audit evidence through the bounded
  local control channel. Do not depend on Explorer stdout or collect raw frame
  timestamps, pixels or process-private data.
- Preserve an independent observer and debt/gap/identity/age audit. Reconcile
  every actual grant, including held grants, against reported schedule totals.
  Missing or inconsistent telemetry fails collection rather than implying PASS.
- Test serialization, generation replacement, closed-generation retention and
  owned parity before the native pilot. Keep known foreign-consumer admission,
  owner heartbeat, restore, explicit retry and source-fault behavior intact.
- Do not merge the experiment into the core renderer or shader interfaces.
  Retain the1.5-frame envelope, half-period minimum grant gap,250ms age and10ms
  lead limits. The envelope is not a strict sliding-window frame cap: at240 a
  one-second window may contain241 grants. No old frame may bypass freshness.

## Remaining qualification

Follow-up channel9 now exports20 scalar words per slot through the versioned
atomic profile snapshot. Owned parity verifies the closed snapshot against all
14 replay generations. Two60-second native runs pass collection and cleanup at
119.950/235.706fps for120/240 settings, with zero credit audit errors and complete
restoration/Unadvise. Static RGBA output matches the original policy at all five
supported caps on both owned fixtures; physical composition and hit tests pass.
This is native feasibility, not full high-refresh acceptance. Channel8 retains
its owned-only refusal and default channel4 remains unchanged.

Six disjoint10-second counting windows each have a bounded initial allowance;
their fps average is observational, while the timestamp-level audit proves the
budget. Generation totals also include startup outside those windows. Neither
count should be reinterpreted as continuous60-second or scanout throughput.

Human dynamic visual review is unconfirmed; the required static image comparison
now passes but cannot establish motion smoothness. Negative capture ages remain unresolved, so
absolute-age quantiles are unqualified. Whole-fixture CPU cannot substantiate
attributable runtime power. Native high-refresh, sparse real-source cadence,
broader host coverage and the four-hour soak remain open. Residual memory and
hardware investigation stay deferred; forced GPU resets stay paused.

Evidence: `captures/credit-live-20261004/` and `captures/credit-native-20261004/`
(ignored local artifacts), especially source logs, owned reports, native summary,
restoration audit and image-comparison-v2.json.
Reproduction commands and hashes are in the runtime validation document.
