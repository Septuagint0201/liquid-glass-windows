# Validation and Evidence

## Evidence states

Every check reports exactly one state:

- `PASS`: the named check ran successfully on the recorded target;
- `FAIL`: it ran and violated its contract;
- `NOT RUN`: no attempt/evidence exists for this revision; or
- `BLOCKED`: an attempt could not complete because a named prerequisite was
  unavailable.

Static checks never prove runtime, provider, system-host, or release behavior.
No `NOT RUN` or `BLOCKED` result is converted into a support claim.

### Candidate evidence and formal gates

The M1 source-stage live runner reports its own bounded execution as
`runner_status`, while the callback-driven `ConformanceExecutor` reports
source-stage contract execution. Either may report a technical result for an
explicitly non-gate candidate check, but neither alters the formal
`lg_r1_live_background` gate: every package produced by the runner records
`formal_lg_r1_status: NOT RUN` and requires independent acceptance review of
the exact evidence package, provenance, measured result, and human review.
The package writer rejects a formal LG-R1 `PASS`; a formal result belongs in a
reviewed validation record, never in an unreviewed runner manifest.

## Test layers

1. Core unit and ABI/contract tests.
2. Offline HLSL compilation and bytecode integrity checks.
3. Deterministic Harness render/image tests.
4. LG-R1 through LG-R5 optical conformance.
5. Adapter probe, transaction, rollback, and isolation tests.
6. Device/provider/presenter recovery and fault injection.
7. Performance, power, high-refresh, DPI, display, and soak tests.
8. Exact Windows build/module/symbol integration tests.
9. Packaging, installation, disable, upgrade, rollback, and uninstall tests.
10. Human visual review on representative moving and high-contrast content.

Automated metrics and human review are both required for visual acceptance.

## LG conformance

| Gate | Minimum evidence |
| --- | --- |
| LG-R1 Live Background | Move/change known content behind the surface; prove current provider sequence/timestamp and corresponding output change without persisted or static substitution. |
| LG-R2 Blur | GPU capture/timing identifies the blur passes, and an edge/impulse image shows the expected spread versus the sharp input. |
| LG-R3 Refraction | A calibrated grid demonstrates non-zero, parameter-responsive sample-coordinate displacement distinct from blur. |
| LG-R4 Optical Edge | Shape/normal changes measurably alter the edge band, and capsule/circle/rounded-rectangle cases pass visual review. |
| LG-R5 Dynamic Response | Backdrop, movement, resize, hover, and press sequences remain time-continuous without stale-frame freezes or unexplained jumps. |

M1 freezes numeric image and continuity thresholds after baseline capture. A
surface does not pass by inheriting a result from another provider, host, size,
or fallback mode.

The platform-independent calibration analyzers emit raw measurements for
LG-R2 through LG-R5. `eligible` means only that the declared format, dimensions,
finite values, sample count, and scenario structure permit analysis; it is not
an evidence state and must never be translated to `PASS`. Image pairs rely on
caller-recorded material constants and routing to establish blur-only,
refraction-only, or optical-edge-only isolation. The analyzer reports that this
isolation is not independently verified.

LG-R2 retains 10-90 transition width, second-moment spread, and linear RGB RMS
as parallel candidate measurements. No one of them is the primary acceptance
metric yet. LG-R3 uses a grid-gradient displacement proxy and image difference;
LG-R4 preserves edge, coverage, rim, and normal moments as separate shape
measurements; LG-R5 preserves QPC, content-sequence, frame-difference, rate,
rate-change, resize, and stimulus-group measurements. First live captures and
human review select primary metrics and freeze numeric thresholds.

### M1 conformance-foundation boundary

The source-stage foundation freezes 34 case contracts per routing mode and the
75-frame LG-R5 transcript: five stimuli, each with three baseline frames at
0/16/32 ms, six stimulus frames through 80 ms, and six settle frames through
80 ms. The callback-driven `ConformanceExecutor` executes these contracts in
source-stage tests and validates case identity/order, routing, material/
geometry/input provenance, marker placement, ROI safety, fresh provider
sequences/nonces, readback and resource digests, route traces, and revision
provenance. These checks may report a source-stage `PASS`; the executor owns no
D3D11 graph, DirectComposition presenter, or display and cannot establish an LG
gate.

Its default result is compact: pixel payloads are released after candidate
analysis, so the result retains metadata, digests, and raw measurements rather
than a full image transcript. Explicit diagnostic retention is available through
`retain_output_images`, but both the estimated and actual retained pixel payload
must stay within the 512 MiB hard limit; otherwise execution fails closed. The
executor also applies an independent aggregate 512 MiB hard budget to callback
and retained route/evidence metadata, including string and vector capacities.
This memory policy does not change `NOT RUN` formal LG-gate status or create
runtime evidence.

The `0/16/32 ms` and `through 80 ms` labels describe individual phases, not a
global deadline. `minimum_elapsed_us` is a lower bound measured from the QPC
timestamp of the first frame in the full 75-frame sequence. Separately, every
baseline, stimulus, and settle phase must have a first-to-last observed QPC span
at least equal to its `minimum_duration_ms` (32 ms, 80 ms, and 80 ms
respectively). Therefore, 80 ms is not an absolute deadline for the full
sequence.

No LG gate may leave `NOT RUN` merely because the transcript or an analyzer is
valid. A live result requires the exact clean build to execute the relevant
route, bind every captured sample to its QPC-derived elapsed time, fresh
provider nonce/content sequence, resolved renderer-input digest, revision,
route trace, and required readbacks, then pass the named measurement and human
review. Missing, duplicate, out-of-order, stale, or digest-mismatched frames
make the candidate `FAIL`; an unavailable executor/provider or unperformed
scenario is `BLOCKED` or `NOT RUN` as applicable.

## Contract and fault tests

Required automated cases include:

- configuration normalization, precedence, migration, revision ordering, and
  invalid-document rejection;
- bounded snapshot queue overflow, coalescing, destroy ordering, and resync;
- resize/DPI/format/provider changes and safe resource retirement;
- device removal/reset, provider timeout/invalid/protected frame, occlusion,
  presenter loss, and failed recreation;
- symbol service unavailable, cache mismatch, missing symbol, identity mismatch,
  canary failure, partial hook install, and rollback;
- sibling adapter survival after one adapter fails; and
- native fallback versus explicitly selected Compatibility Blur.

Fault injection must show the diagnostic reason and prove that no guessed
offset, stale frame, automatic DWM restart, or partial hook set remains active.

## Runtime evidence record

Every system-host result records:

- source commit and dirty state;
- build type, compiler, SDK, shader compiler/flags, and bytecode hashes;
- Windows edition/version/build/revision and architecture;
- target process and exact relevant module identities;
- Windhawk/Mod versions and symbol source/cache/result;
- GPU, driver, feature level, display topology, refresh, DPI, SDR/HDR, and power
  state;
- provider, layer mode, material, quality, accessibility, conflict mode, and
  `config_revision`;
- test duration/counts, metrics, failures, recovery action, and reviewer; and
- `PASS`, `FAIL`, `NOT RUN`, or `BLOCKED` for every claimed gate.

Captured frames used for local validation are explicit test artifacts, excluded
from Git, reviewed for sensitive content, and never runtime telemetry.

## Stability minimums

| Package | Minimum first-release runtime gate |
| --- | --- |
| Taskbar | 4 hours, 50 enable/disable toggles, 10 Explorer restarts |
| Start & Search | 2 hours, 100 open/close cycles |
| Shell Flyouts | 2 hours, 100 cycles per required flow |
| Explorer | 4 hours |
| DWM | 12 hours plus sleep/resume |

Relevant gates also cover auto-hide, optional second display, mixed DPI,
48-240 Hz operation, device loss, package/host restart, and rollback.

## Milestone gates

M1 is strict: all five LG requirements, Renderer recovery, shader bytecode,
capture safety, and Visual First performance must pass before Taskbar hooks
begin.

M2 is strict: every Taskbar internal adapter must pass its optical, isolation,
restart, toggle, and soak requirements before Start & Search work is considered
integrated.

Review the complete repository after every first-version milestone. After all
first-release packages are complete, run one unified test and review. Later,
dual-use review is mandatory before every public push or release.

## Current capability status

The current source tree contains Core material tests, a deterministic reference
Renderer/Harness, Windows D3D11/DXGI/DirectComposition backend sources, HLSL
source, and the M2 Taskbar model/probe source. The architecture-freeze host is
Windows 11 Pro 23H2 build 22631.6060 x64. This identifies the local evidence
environment and is not a runtime support result.

The only completed VM run so far is historical diagnostic evidence for main
commit `fec1b06db63c02705f066bf7f5abeb90190ede98` on Windows 11 Pro 24H2 build
`26100.4349` (VMware). Its V0 probe/build checks were `PASS`; V1 was `BLOCKED`
because that revision lacked the live conformance driver, and V2 was `NOT RUN`.
This does not create a 24H2 support profile, transfer any result to the current
runner, or replace the formal Tier A target: Windows 11 23H2 x64 build
`22631.6060`.

The current M1 runner/offline audit on 2026-09-04 used CMake 4.3.2, Ninja
1.13.2, and GNU C++ 16.1.0. The earlier M2 source-stage checks used the
Windhawk 1.7.3 compiler based on Clang 20.1.3:

| Capability | Status |
| --- | --- |
| Debug configure/build/CTest | PASS - 14/14 tests including the source-stage executor; this is not live desktop evidence |
| Release configure/build/CTest | PASS - 14/14 tests including the source-stage executor; this is not live desktop evidence |
| Shader-validation configure/build/CTest | PASS - 14/14 tests including the source-stage executor and offline `fxc`; this is not live GPU evidence |
| HLSL SM5 offline compilation | PASS - four shaders compiled with `fxc.exe 10.0.28000.2526`, `/Ges /WX`; bytecode and embedded-header sizes match; the premultiplied composite is 2,772 bytes, SHA-256 `9B70982D0A21E2845B169DCB00EFAA0F061DCC952404D1242C782320ADE0B87B` |
| Standalone reference Renderer/Harness | PASS - Debug/Release/shader-validation digest `0x82823421d919a389` plus deterministic graph, fallback, and recovery tests |
| Source-stage ConformanceExecutor | PASS - 34 frozen cases and the complete 75-frame schedule in both routing modes, with freshness, QPC, digest, route, provenance, and fail-closed callback tests; no formal LG gate is evaluated |
| Windows D3D11 device negotiation | NOT RUN for the current live-runner revision - the earlier `fec1b06` VM reported feature level `0xb000`, FP16, and query creation; a still earlier authoring-host probe reported `0xb100`, but neither transfers to this revision |
| DirectComposition presenter | NOT RUN for the current premultiplied live-runner revision - the earlier `fec1b06` VM probe initialized the presenter, but that evidence is not transferred |
| DXGI Desktop Duplication output 0 | NOT RUN for the current live-runner revision - the earlier `fec1b06` VM acquired a frame, but did not validate crop/freshness/feedback safety |
| Standalone D3D11 composite runtime | NOT RUN - the bounded runner now has build-time provenance, exact physical-client crop mapping, typed presentation/freshness, full-ROI nonce ownership, premultiplied RGBA checks, typed cleanup failure, a frame-delayed non-blocking timestamp ring, and fail-closed staging readback: command submission, observed GPU completion, and CPU mapping are distinct states; VM execution remains |
| M2 Taskbar model build/tests | PASS - five adapter profiles, rollback, override, sibling, queue, geometry, settings, 48-240 Hz, 50 logical toggles, and 10 simulated recreation cases |
| M2 Hook/Renderer boundary scan | PASS - build-specific details remain in `mods/`; probe has no Hook API and retains a compile-time false Renderer gate |
| Windhawk probe source compile | PASS - Windhawk 1.7.3 x64 compiler produced an ignored private test DLL; no installation or injection occurred |
| ARM64 Taskbar source check | PASS - Windhawk Clang accepted all Taskbar model sources for `aarch64-w64-mingw32`; no ARM64 runtime or release claim |
| Live Windhawk identity/symbol probe | NOT RUN - probe source was not installed into Explorer |
| Real Taskbar Hook transaction/XAML attachment | BLOCKED - M1 Renderer gate is not satisfied; activation implementation is deliberately absent |
| LG-R1 through LG-R5 reference-path behavior | PASS - deterministic backdrop/shape/dynamic tests; this is not a production provider claim |
| LG-R1 through LG-R5 live D3D11 conformance | NOT RUN - the source-stage executor validates callback contracts, but current-revision Windows wiring and VM execution remain; LG-R2 through LG-R5 optical metrics, multi-layer modes, and human review also remain |
| M2 live optical/stability gates | NOT RUN - VM-only probe/canary, auto-hide, mixed DPI host, optional second display, real 50 toggles, 10 Explorer restarts, and 4-hour soak remain |
| Performance and stability gates | NOT RUN - VM shader-backed GPU and Taskbar measurements remain; no local runtime claim |

This table may be updated only with evidence from the exact revision under
review. A live evidence package is exact-build eligible only when build-time
provenance records a known revision and a clean worktree; dirty builds cannot
produce eligible LG-R1 candidate evidence, and no source-stage runner package
can produce a formal LG-R1 `PASS` claim.

The next VM handoff must name the signed exact main revision and record a clean
checkout before execution. Run the 24H2 `26100.4349` VM only as a diagnostic
smoke check, preserving its virtual-GPU limitations. Then run the formal M1
regression on Tier A 23H2 `22631.6060`; do not transfer 24H2 output, GPU timing,
or visual conclusions to Tier A. The source-stage executor is ready for the
Windows callback adapter, but live two-layer Physical Stack/Shared Backdrop
execution, the full LG-R5 transcript, and independent review must still run
before LG-R2 through LG-R5 or the M1 strict exit can be considered.
