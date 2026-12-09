# Renderer Contract

## Scope

This is the implementation target for M1 and later Mods. It is normative design,
not a claim that the current bootstrap implements the described runtime. The
minimal v1 C++ headers will be revised before their ABI is frozen.

## Runtime topology

- Core and Renderer are statically linked into the Harness or each Windhawk Mod.
- Each host process has an independent Renderer and D3D11 ownership domain.
- No shared DLL, service, scheduled task, watchdog, cloud process, or remote
  renderer is part of the design.
- A Renderer thread owns its private device, immediate context, resource graph,
  timing queries, and device-loss state.
- Hook callbacks publish immutable snapshots to a bounded queue and return;
  they never wait for capture, shader work, present, or device recreation.

The queue is latest-state oriented. Coalescible geometry, pointer, style, and
configuration updates may replace older pending values. Lifecycle transitions
such as create/destroy and device loss are ordered and cannot be silently
dropped. Overflow disables or resynchronizes the affected surface rather than
allowing unbounded memory growth.

## Device ownership

A private D3D11 device is the default. It is created with BGRA support and the
minimum flags required by the selected provider/presenter. Debug-layer use is a
Harness/development option, not a production dependency.

A borrowed host device is an explicit adapter capability. In that mode:

- the adapter proves device and context lifetime;
- every D3D11 state mutated by the Renderer is saved/restored or isolated by an
  equivalent tested mechanism;
- Renderer work cannot run under loader lock or re-enter the hooked call; and
- a host-device loss disables only that Renderer instance.

Cross-device resources use explicit shared handles and synchronization. Raw
COM pointers are never sent across processes.

## Backdrop provider interface

Every provider supplies a current sharp texture plus metadata: device identity,
dimensions, format, color-space/HDR state, source timestamp or sequence,
content validity, and protected/occluded status.

Planned providers are:

| Provider | Use |
| --- | --- |
| Desktop Duplication | Explicit local Harness and hosts where capture is proven safe |
| Host Composition | Preferred when a host exposes a stable composition resource |
| Shared Texture | Adapter-provided local shared resource with explicit synchronization |
| Static Test | Deterministic Harness tests only |

Production LG-R1 requires one of the first three and a current valid frame.
Static Test, wallpaper, screenshots, and cached old frames cannot satisfy it.
Production captured pixels remain GPU-local and transient; they are not logged,
persisted, transmitted, or exposed to configuration/UI code. The standalone
Harness may write an explicit local evidence artifact only under the stricter
owned-calibration and privacy contract in M1 Harness (development notes, not published); that
exception is never available to a Mod or production provider.

When no valid live backdrop exists, rendering switches to the native solid or
system material. Compatibility Blur is an explicit user choice and is labeled
as a fallback; neither path impersonates Liquid Glass conformance.

## Resource graph

The required graph is:

`Sharp Backdrop -> Dual Kawase -> Surface Field/SDF -> Composite -> Output`

The graph is cached by device, dimensions, format, quality revision, and
provider identity. Resize or format changes allocate a replacement graph and
retire the old one only after in-flight GPU use completes.

FP16 working textures are preferred for the backdrop pyramid and composite.
Lower-cost formats are permitted only through a measured quality profile or a
capability fallback. Format downgrades and their visual impact are evidence.

### Surface Field

The logical field contains:

- coverage;
- signed two-dimensional normal;
- edge distance or optical thickness; and
- shape-group identity for interaction and later smooth unions.

Analytic SDFs for capsules, rounded rectangles, and circles are implemented
first. The physical encoding may use one or more textures; it is versioned and
must not be inferred from the bootstrap shader's current RGBA layout.

## Layer composition

**Physical Stack** is the first implementation and visual baseline. Each glass
layer samples the composited result behind it so overlapping layers have real
ordering and optical interaction.

**Shared Backdrop** lets surfaces sample one sharp/blurred backdrop and composite
independently. It is a user-selectable quality mode and the required fallback
when a cross-process Physical Stack is impossible or performance requires it.
Cross-process Physical Stack is not a first-release requirement.

## Optical contract

- Blur is a GPU Dual Kawase chain over the real backdrop.
- Refraction offsets backdrop UVs using shape normal, thickness, material
  parameters, and dynamic state.
- Dispersion separates RGB sample coordinates; Expressive uses stronger
  separation, lower backing opacity, and stronger refraction.
- Optical edge combines Fresnel-like response, highlight, optional dark edge,
  and enhanced refraction from the Surface Field.
- Rim and specular response stay stable under motion and DPI changes.
- The encoded two-dimensional optical normal is a lens slope, not a unit SDF
  gradient. Its magnitude varies continuously from zero on the rounded shape's
  core to one on the contour. Refraction and dispersion preserve this magnitude;
  renormalizing it creates a visible discontinuity across the medial axis.
- Noise is subtle, zero-mean, and temporally stable; it must not shimmer with
  display refresh rate.
- Dynamic deformation uses continuous, time-based spring state rather than
  frame-count-dependent interpolation.

Light/Dark state and slowly filtered local luminance may influence backing tint.
Accent Color is optional and bounded. Foreground content is outside the glass
composite and remains sharp.

## Conformance calibration and readback

The platform-independent calibration module generates controlled edge, impulse,
rule-grid, and neutral inputs and analyzes readback images for LG-R2 through
LG-R5. A result marked `eligible` means only that its inputs were structurally
suitable for measurement. It is not `PASS`, does not establish live-provider or
shader provenance, and does not apply an acceptance threshold.

The live runner records the exact material constants and graph routing for every
pair because image analysis cannot prove parameter isolation by itself:

- LG-R2 uses an opaque, full-coverage, alpha-normalized ROI; only blur changes,
  while refraction, dispersion, rim, specular, noise, and dynamics are zero;
- LG-R3 uses the same rule grid and routing with only refraction changed;
- LG-R4 uses the same backdrop and Surface Field with only optical-edge terms
  changed; and
- LG-R5 records QPC ticks, content sequence, stimulus label, dimensions, format,
  and output for every frame.

Linear-light luminance and RGB measurements convert declared sRGB readbacks to
linear values first. Unknown or mismatched formats, non-finite channels,
unexpected dimensions, and insufficient samples produce an explicit `NOT RUN`
reason. An LG-R4 field may be lower resolution than its readback when its aspect
ratio matches within half a field-pixel of integer resize quantization; analysis
samples it in normalized output UV space.

LG-R2 reports 10-90 transition width, gradient/impulse second-moment spread,
and linear RGB RMS in parallel. LG-R3 reports a gradient-normalized displacement
proxy plus image differences. LG-R4 reports edge weights, rim deltas, coverage
moments, and normal moments without combining them into a pass score. LG-R5
reports QPC cadence, sequence stalls/drops, frame deltas, response rates,
rate changes, and per-stimulus groups. The primary metrics and numeric acceptance
thresholds remain unset until representative live captures are reviewed.

The canonical source-stage plan contains 34 case contracts per routing mode and
a 75-frame LG-R5 transcript: five stimuli, each with three baseline frames at
0/16/32 ms, six stimulus frames through 80 ms, and six settle frames through
80 ms. The transcript freezes expected ordinal, case/group/sequence, phase,
QPC-relative elapsed time, renderer input and digest, and stimulus state. A
live executor must reject a missing, duplicate, reordered, stale, or altered
entry before it publishes evidence. Generating or validating this transcript
offline is contract validation only; it is not D3D11 execution and cannot mark
any LG-R gate `PASS`.

The `0/16/32 ms` and `through 80 ms` labels describe individual phases, not a
global deadline. `minimum_elapsed_us` is a lower bound measured from the QPC
timestamp of the first frame in the full 75-frame sequence. Separately, every
baseline, stimulus, and settle phase must have a first-to-last observed QPC span
at least equal to its `minimum_duration_ms` (32 ms, 80 ms, and 80 ms
respectively). Therefore, 80 ms is not an absolute deadline for the full
sequence.

## Scheduling and presentation

Foreground/host UI animation stays synchronized to Windows and the display
refresh rate. The glass presenter uses vsync. Backdrop acquisition and optical
composite cadence may be lower or adaptive, but stale work must not stall host
animation and motion interpolation must remain continuous.

Dirty tracking distinguishes backdrop content, surface geometry, interaction,
material, and output changes. Unchanged surfaces do no optical work. See
[Quality and Performance](quality-and-performance.md) for downgrade order.

The adapter owns discovery of the host attachment point. The Renderer owns its
private visual/resource subtree or implements an equally isolated presenter
contract. Attachment and detachment are transactional and do not leave an
orphan visual after disable or failure.

## Configuration application

The Renderer receives a fully resolved immutable configuration with a monotonic
`config_revision`. It applies revisions asynchronously at a safe frame boundary.
Resources for a new revision are prepared before swap where feasible. An
invalid revision is rejected without partially changing the active graph.

## Shader delivery

SM5 shaders are compiled offline with `fxc` using warnings-as-errors and strict
syntax. Reviewed bytecode is embedded or packaged with integrity metadata. The
production runtime does not call `D3DCompile`, download shaders, or accept
arbitrary shader source. Source, compiler version, flags, and bytecode hash are
part of release evidence.

## State and failure model

At minimum a Renderer moves through:

`Uninitialized -> Creating -> Ready -> Suspended -> DeviceLost -> Recreating`

and ends in `Disabled` or `Destroyed`. Illegal transitions fail closed.

- Invalid or protected backdrop: do not reuse it; enter the configured native
  fallback.
- Occlusion/minimize: suspend unnecessary work while preserving recoverable
  logical state.
- Device loss: release device-dependent resources on the Renderer thread and
  recreate with bounded retries.
- Repeated GPU/provider/presenter failure: disable the affected surface and
  expose a diagnostic reason.
- Shutdown: stop accepting snapshots, detach output, drain/retire GPU work,
  release resources, then acknowledge adapter teardown.

No failure path may install a new hook, guess an address, restart DWM, persist
desktop pixels, or silently claim LG-R1 through LG-R5.
