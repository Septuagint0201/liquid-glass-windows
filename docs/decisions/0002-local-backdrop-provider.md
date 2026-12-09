# ADR-0002: Select the public monitor source for an opt-in Taskbar experiment

- Status: accepted for the next integration experiment; production disabled.
- Date: 2026-09-30
- Scope: close the local background-source feasibility investigation. This is
  not M1/M2 completion or first-release acceptance.

## Decision

Retain the visual/interaction design and existing HLSL renderer. Advance public
monitor WGC with an owned GPU frame copy as the source for the next native
Taskbar integration experiment. It requires explicit whole-host capture
exclusion: the Taskbar sets its own top-level display affinity to 17, so the
captured background omits both glass output and native foreground. Rendering
must stay behind the real native foreground, with unchanged native interaction.

This is a **conditional candidate**, not a silent replacement for the former
affinity-zero source contract. Enabling it changes supported screenshot/recording
behavior: the whole Taskbar disappears from those captures. Future product
activation must disclose that behavior and require explicit opt-in, default off.
Declining opt-in or losing capability leaves the adapter inactive with normal
native appearance; do not silently claim conventional blur as the glass effect.
Approval for this bounded test does not authorize persistent installation or
set product policy. No product setting or installer is introduced by this decision.

Stop developing public-thumbnail or shared multi-window reconstruction as the
default full-desktop source on the tested host. Retain those diagnostic controls
and exact-image resolution for reproducibility. Reopen a rejected source only
for a concrete new semantic difference, not another generic host/style matrix.
Do not guess private flags/offsets or expand into DWM injection to rescue it.

## Evidence

| Candidate | Observed result | Disposition |
| --- | --- | --- |
| Public thumbnail reconstruction | Detail/edge and alpha failures; native visibility 3/3 but fidelity 0/3 | Rejected for full-fidelity source |
| Per-window WGC reconstruction | Real client tests pass; nonclient/edge failures remain | Diagnostic client control only |
| Private shared multi-window visual | Three caption failures remain; native Taskbar inclusion 0/3 | Native affinity-zero admission FAIL |
| Generic style/Composition/child/WinRT/XAML/cross-process controls | Exact matrices pass, including 36/36 cross-process | Do not explain Shell-specific omission |
| Public monitor WGC plus owned exclusion | 6/6 captions/alpha, include/exclude/restore and captured-input HLSL | Owned feasibility PASS |
| Public monitor WGC plus whole native Taskbar exclusion | Authorized retry 3/3 include/exclude/restore/HLSL; debug and cleanup pass | Conditional native integration candidate |

The read-only Taskbar audit still finds one visible wallpaper root and 18
Taskbar children, no separately capturable public child window. It does not
establish the private source's omission cause. The first monitor-native run
failed its third restoration witness after an external foreground transition;
retain it as FAIL without assigning an unproved cause. The retry passes under
stable foreground conditions. This is not concurrency/stability
certification. See the protocol, evidence and limitations (development notes, not published)
and earlier reports linked from the roadmap.

## Next integration package and exit criteria

1. Connect retained GPU source frames to native swapchain output through the
   unchanged HLSL. At decision time the native canary displayed markers and HLSL
   ran in the observer. The subsequent live integration package (development notes, not published)
   passes owned render/screen 3/3 and a native ten-second run with 224 GPU presents.
   Verify device ownership, frame freshness, physical pixel/DPI mapping and
   no CPU reference upload on the actual render path.
2. Make policy activation transactional: exact host identity, existing affinity
   zero, explicit opt-in, source preflight, output attach, then guarded activation.
   Loss of source/identity or disable must restore the original affinity and
   native tree. The live package also passes a real capture-session stop followed
   by the 1.5-second freshness timeout and rollback. Other recovery branches are
   still unverified; do not infer them from this or normal cleanup.
3. Validate visible optics, sharp native foreground and actual mouse/keyboard
   behavior. Obtain visual acceptance on the real desktop; do not infer it from
   marker colors, hit-test identity or shader-reference equality alone.
   The subsequent background replacement package (development notes, not published)
   passes reversible suppression/restoration and source-stop recovery. Visual
   review confirms removal of the native underlay, clear icons, normal Start
   open/close and full restoration. Broader optical/motion and keyboard gates
   are not implied by that bounded observation.
4. Resolve diagnostics-consumer coexistence before a usable adapter. The current
   bounded connector can displace TranslucentTB's subscription and remains a
   diagnostic tool, not a supported persistent attachment mechanism.

Then perform lifecycle/settings, multi-display/DPI, device recovery, performance
and soak. Protected content, HDR, secure desktop and unsupported OS/module
identities must retain explicit capability limits. Related Shell surfaces and
global DWM effects remain later scope. No public distribution is authorized.

## Invariants

All host/symbol/identity/policy integration remains under `mods/`. Core, renderer
and shaders remain independent of Windhawk, Shell private layouts and symbol
resolution. Exact image gates and all earlier failure evidence stay intact.
The old strict LG gates are neither waived nor marked PASS by this decision.
