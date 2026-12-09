# Quality and Performance Contract

## Principle

Visual quality has higher product priority than performance, but a public Mod
must expose bounded, predictable GPU and power cost. Performance adaptation is
explicit and diagnosable; it must not silently replace a live effect with a
fake frame.

## Baseline and targets

Initial measurements use a development PC with an RTX 4080 Laptop GPU, 2560 x 1440, 125% DPI,
and dGPU-direct display path. One 48-240 Hz display is normal; a second display
is enabled for focused tests. iGPU execution is a smoke/fallback target, not the
primary performance baseline.

Per-frame Renderer GPU p95 targets on the baseline surface workload are:

| Profile | p95 target |
| --- | --- |
| Visual First | less than 2.0 ms |
| Balanced | less than 1.0 ms |
| Power Saver | less than 0.5 ms |

The evidence must name surface count, pixel coverage, blur radius/pyramid,
display topology, provider, refresh rate, and whether timing includes backdrop
acquisition. A small or static test surface cannot substantiate a full desktop
claim.

## Refresh model

Host UI animation and foreground content follow Windows' native animation
cadence and the active display refresh rate. Presentation is vsync-aligned and
must support high-refresh displays without a fixed 60 Hz assumption.

Backdrop acquisition and optical composite cadence are independently adaptive.
They may run below display refresh when content is unchanged or a quality/power
profile requires it. Time-based interpolation keeps geometry, refraction, and
highlights continuous between optical updates. Adaptation must not resize UI,
stall the host thread, or produce cadence-dependent animation speed.

## Quality profiles

Visual First begins with Physical Stack and FP16 intermediates. Balanced and
Power Saver select measured resource/cadence changes. Compatibility Blur is a
clearly labeled conventional fallback. Advanced users may create custom quality
profiles independently of material presets.

Profile transitions occur at safe frame boundaries and avoid visible resource
tearing. Diagnostics expose active versus requested profile and the reason for
any safety fallback.

## Degradation order

When the budget is missed, apply changes in this order:

1. stop work for unchanged/occluded surfaces;
2. restrict updates to dirty regions/resources;
3. reduce Dual Kawase pyramid cost;
4. switch Physical Stack to Shared Backdrop;
5. reduce optical composite frequency;
6. reduce live-backdrop acquisition frequency; and
7. enter Compatibility Blur or native material according to policy.

The system should try to preserve LG-R1 through LG-R5 through step 6. If a step
no longer satisfies a requirement, diagnostics and validation record that fact.
There is no automatic downgrade solely because a display refresh rate is high;
measured misses drive adaptation.

## Measurement

- Use D3D11 timestamp/disjoint queries for GPU pass timing.
- Report median, p95, p99, sample count, warm-up, and dropped/invalid queries.
- Measure CPU submission, hook callback, queue age, backdrop age, present age,
  memory, and resource recreation separately.
- Record battery/AC state, power profile, GPU/driver clocks where available, and
  display refresh/topology.
- Treat capture/provider wait time separately from GPU shader cost.
- Do not emit network telemetry. Diagnostics remain local and exclude desktop
  pixels, window contents, symbols, raw pointers, and sensitive titles.

## Performance correctness

A profile passes only if visual and stability gates pass at the same settings.
Frame reuse is allowed only for unchanged content and bounded adaptive cadence;
wallpaper, screenshots, or old frames cannot be substituted after backdrop
invalidity. FP16 downgrades, blur changes, and cadence changes require image
comparison plus human review, not timing alone.
