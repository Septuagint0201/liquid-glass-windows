# Changelog

All notable changes will be documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and version numbers
will follow Semantic Versioning once distributable artifacts exist.

## [Unreleased]

## [0.2.0-preview.1] - 2026-12-09

The first public source preview, under the MIT licence. Before it shipped, it passed a 12-hour gate on its author's
PC (Windows 11 23H2): the DWM part in throughout, eight glass flows at 200 cycles each, sleep and wake, and a native
hour for comparison.

### Added

- Taskbar glass (taskbar, tray, previews, menus, tooltips, Alt+Tab, Task View, Win+X, volume display, Snap, the
  input switcher, File Explorer's menus, tooltips and windows), shell glass (Start, Search, Quick Settings,
  Notification Center, banners, jump lists) and the optional DWM fake glass for File Explorer and classic title
  bars, with style profiles and per-surface switches.
- One release for Windows 11 23H2, 24H2, 25H2 and 26H2; DWM pins generated for every published build of its files.
- A minidump of Explorer when the taskbar's thread stops answering for 5 seconds.
- The release tools: `tools/release/export.ps1` (the allowlisted public source, with a scrub check) and
  `tools/release/build.ps1` (the release zip with a manifest).

- File Explorer's caption buttons on the glass: minimize, maximize and close are drawn over it, and Windows' own
  buttons underneath still take the clicks.

### Changed

- Less CPU: the glass draws only when its backdrop changes (a GPU comparison of each capture frame with the picture
  last drawn), and File Explorer's file area reads only what it needs while the pointer moves over it.

### Fixed

- 25H2 and 26H2: the tray was cut off (the newer taskbar holds it inside the button row).
- A shell glass host waiting for its panel no longer takes a snapshot of every process every 15 ms.
- Snap Assist's glass no longer switches itself off when it opens while its panel is still being laid out.
- Quick Settings' tinted upper area follows the main page again after the media card goes away.
- File Explorer's title rows keep their glass while the window is resized, and Snap layouts over them shows the
  window behind it.
- File Explorer's title glass no longer stays dark (still backdrop) or flashes dark (live) when a window opens.
- After sleep (Modern Standby) the glass comes back by itself; before, it stayed off until the next sign-in.

## Earlier development

### Added

- M2 Taskbar adapter model with five isolated definitions, exact Tier A module
  identities/symbol requirements, transactional activation, reverse rollback,
  sibling isolation, kill switches, conflict/quality/battery policies, bounded
  lifecycle snapshots, capsule layout, high-refresh response, and optical
  coupling tests.
- Probe-only Windhawk source that verifies Windows/module identity and
  enumerates exact Microsoft symbols while retaining a hard-disabled Renderer
  gate and no Hook API.
- Source-stage conformance executor for the frozen 34-case plans and 75-frame
  LG-R5 schedule, with callback-bound freshness, QPC, route, resource-digest,
  provenance, and fail-closed validation. It is compact by default; explicit
  diagnostic image retention is bounded by a 512 MiB hard limit. It emits
  candidate evidence only and never decides a formal LG gate.

- M1 deterministic reference Renderer/Harness with Static Test backdrop,
  Dual Kawase graph, analytic Surface Fields, optical composite, capture
  digest, and device-loss/recovery tests.
- Windows-only D3D11 device negotiation, DXGI Desktop Duplication,
  DirectComposition presenter, GPU timestamp queries, FP16 resource graph,
  Surface Field upload, and offline shader-bytecode embedding pipeline.
- Normative Renderer, configuration, quality/performance, and validation
  contracts.
- Windows 11 support tiers and Pending-validation override rules.
- Clear, Regular, Readable, Expressive, future Expressive HDR, and orthogonal
  Accessible Overdrive semantics.
- Visual First, Balanced, Power Saver, Compatibility Blur, and custom quality
  profile semantics.
- Shell Flyouts package covering Notification/Control Center and the Windows
  keyboard-layout switcher.
- Exact LG-R1 through LG-R5 conformance and stability gates.

### Changed

- Corrected GPU timestamp polling, transactional D3D11 graph resize, Dual
  Kawase upsample texel sizing, composite initialization cleanup, stable noise,
  native invalid-backdrop fallback, Compatibility Blur capability reduction,
  and the reference capture FNV-1a basis after the M1 audit.

- Clarified per-host Renderer/device ownership, provider abstraction, Physical
  Stack versus Shared Backdrop, bounded snapshot scheduling, and offline shader
  bytecode policy.
- Consolidated user-facing Mods while preserving internal adapter failure
  boundaries.
- Defined native material as the default invalid-backdrop fallback and kept
  Compatibility Blur as an explicit visible choice.
- Expanded dual-use review cadence and prohibited scanning/persistence behavior.

### Existing bootstrap

- Repository metadata and CMake presets.
- Versioned host/Renderer prototypes and normalized material parameters.
- Shader Model 5 sources for blur and initial glass composite passes.
- DWM, Taskbar, Start Menu, and Explorer adapter directories.
