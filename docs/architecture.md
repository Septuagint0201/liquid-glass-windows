# Architecture

## Status and authority

This document defines the accepted product and component architecture for the
first implementation. The detailed renderer, configuration, performance, and
validation contracts are normative companions. The C++ headers now include the
M1 reference Renderer contracts; Windows backend ABI details remain private to
the platform adapter until live shader and desktop evidence freezes them.

The reference Renderer and Harness are implemented. Windows D3D11, Desktop
Duplication, and DirectComposition sources are present, and the offline SM5
shader bytecode/embed path is reproducibly built with the recorded `fxc.exe`
baseline. Live shader-backed conformance remains evidence-gated. M2 adds the
Taskbar adapter transaction/model and a probe-only Windhawk source with exact
module and symbol checks. The probe contains no Hook installation or Renderer
bridge, and no functional or packaged Mod exists yet.

## Product objective

Liquid Glass for Windows UI is a Windows 11-only visual customization suite.
Development begins as a private personal/research project. Source or Windhawk
publication may be considered only after the effect and its operational safety
are strong enough, and never without an explicit public-release decision.

The product priority order is:

1. visual quality, with the glass appearance preferred over text-readability
   compromises by default;
2. stability;
3. performance and power use;
4. configurability;
5. surface coverage; and
6. compatibility with future Windows updates.

Users can select more readable presets or accessibility overrides. The default
material direction remains high transparency, low blur, and visible optical
distortion.

## Required visual behavior

An implementation is not Liquid Glass unless all five requirements pass:

| ID | Requirement |
| --- | --- |
| LG-R1 | **Live Background:** sample the real content currently behind the glass. |
| LG-R2 | **Blur:** execute GPU blur on that real backdrop texture. |
| LG-R3 | **Refraction:** observably change backdrop sample coordinates. |
| LG-R4 | **Optical Edge:** derive highlight, Fresnel, darkening, or enhanced refraction from shape and normal data. |
| LG-R5 | **Dynamic Response:** change continuously as backdrop, position, size, or interaction changes. |

Dispersion, rim light, specular response, temporally stable noise, and elastic
motion are product effects built on those requirements. A static translucent
tint, wallpaper approximation, screenshot, or stale frame cannot satisfy
LG-R1 or LG-R5.

Foreground text and icons on the glass remain sharp. Everything behind the
glass is sampled uniformly; the renderer does not detect or protect background
text or icons from blur, refraction, or dispersion.

## User-facing packages

The suite uses a small number of coherent Windhawk Mods instead of exposing
every hook boundary as a separate install:

| Package | User-visible scope | Rollout |
| --- | --- | --- |
| Liquid Glass Taskbar | Bar, tray overflow, taskbar preview, Win+Tab, and Alt+Tab surfaces | First Mod |
| Liquid Glass Start & Search | Start Menu and Search | Second Mod |
| Liquid Glass Shell Flyouts | Notification Center, Control Center, and keyboard-layout switcher | Third Mod |
| Liquid Glass Explorer | Selected Explorer shell surfaces | Fourth Mod |
| Liquid Glass DWM | Feasible DWM-managed third-party top-level windows | Last, opt-in |

Internally, a package is split into adapters by target process, private ABI,
and recovery boundary. One adapter failure disables only its surfaces and does
not disable sibling adapters in the same package. A separate suite manager is
deferred until at least three shipped Mods show that Windhawk settings cannot
provide an adequate experience.

The keyboard-layout switcher is in scope; third-party input method editors and
IME candidate windows are not.

## Layering and deployment

```text
Windhawk package
  build-specific adapters in mods/
    probe -> resolve -> validate -> create renderer -> install hooks -> enable
                       |
                       v
  versioned Core contracts and immutable snapshots
                       |
                       v
  per-host Renderer + backdrop provider + presenter
    sharp backdrop -> Dual Kawase -> Surface Field -> composite -> output
```

Core and Renderer are statically embedded in each Mod. There is no shared
renderer DLL, service, scheduled task, or independent resident process. Each
host process owns its own Renderer instance and D3D11 resources. The standalone
harness embeds the same code without Windhawk.

### Host adapters (`mods/`)

Only adapters may know target processes, Windows builds, private symbols,
offsets, signatures, module identities, hook handles, or Windhawk/MinHook
types. The required startup transaction is:

`Probe -> Resolve -> Validate -> Create Renderer -> Install Hooks -> Enable`

Every step has rollback. A missing symbol, module-identity mismatch, failed
canary, renderer creation failure, or hook transaction failure installs
nothing and disables only the affected adapter. A guessed offset, nearest-build
fallback, signature scan, generic memory scan, or unvalidated private layout is
forbidden.

Windhawk Hook API is preferred. MinHook is permitted only inside the adapter
when Windhawk cannot express a required hook. Official Microsoft symbols may be
downloaded automatically during probe or maintenance, never by the render
loop. Cached results are bound to exact module identity.

### Core (`include/liquid_glass/core`, `src/core`)

Core owns versioned, platform-shaped but host-independent contracts, material
normalization, configuration schema semantics, and lifecycle state. It has no
Windhawk or symbol-resolution dependency and receives no private object
address. Hook callbacks publish bounded immutable snapshots; they do not render
or block on GPU work.

### Renderer (`src/renderer`)

The Renderer owns the D3D11 resource graph, blur pyramid, Surface Field,
composite passes, timing, and device-loss recreation. A private D3D11 device is
the default. Borrowing a host device is an explicit adapter capability and
requires complete state preservation. Renderer work runs on its owning thread,
outside loader lock and hook callbacks.

Backdrop acquisition is behind a provider interface. The providers are
Desktop Duplication, Host Composition, Shared Texture, and Static Test. The
Static Test provider is Harness-only and cannot support a production surface.
See [Renderer Contract](renderer-contract.md).

## Shape and layout model

Capsules, circles, and large rounded rectangles are the primary shapes.
Analytic signed-distance fields are the first implementation; smooth unions
and merging are later enhancements. The Surface Field stores coverage, signed
normal, edge/thickness information, and a shape-group identity.

The Taskbar starts as a fixed inset capsule. Its left and right bounds may
move inward slightly so the end radii are real; icons may move inward by the
minimum amount required. This is not a promise of zero layout change. Later,
the icon region and tray can become separately content-sized capsules that
expand and merge when space permits.

## Dynamic behavior priorities

Dynamic response is implemented in this order:

1. recompute when background content changes;
2. keep refraction continuous while a surface moves or scales;
3. compress and rebound on press/click;
4. subtly expand or deform on hover;
5. fluidly expand and contract on open/close;
6. add slight inertial highlights for fast pointer movement;
7. optically couple adjacent Taskbar icons; and
8. attract, merge, and separate neighboring glass surfaces.

The last item is an enhancement, not a first-release requirement. Elastic
motion and visible liquid response are required.

## Appearance and accessibility

The material follows Windows Light/Dark mode. Its backing tint adapts slowly to
local backdrop luminance; Windows Accent Color is an optional, subtle tint.
Material presets, quality profiles, and accessibility are independent axes.
System contrast themes activate an accessibility override that increases
backing opacity, blur, and local contrast. See [Configuration](configuration.md).

## Failure and recovery

- Without a valid real backdrop, use the native solid/system material by
  default. An explicit Compatibility Blur profile may use a conventional blur.
- Never reuse a screenshot, wallpaper, protected frame, or stale frame to
  imitate live glass.
- Device loss releases device-dependent state and recreates it off the hook
  path; repeated failure disables the affected surface.
- Explorer restart may be offered with explicit user confirmation. The project
  never automatically restarts DWM.
- Conflict mode is user-selected: Override attempts the full effect and accepts
  conflict risk; Compatible selects the low-risk native/blur path.

## Explicit non-goals for the first release

- Windows 10, non-Windhawk installation, runtime telemetry, cloud config, and
  renderer network access;
- a project-owned service, startup task, watchdog, or scheduled task. One
  exception, approved on 2026-11-16: the local Taskbar runtime has
  a keeper script that the user starts by hand and that restarts an ended
  session (`docs/m2-quality-and-always-on-2026-11-17.md`). It installs nothing
  and does not survive sign-out;
- multi-GPU rendering, complete HDR, or Remote Desktop support;
- ARM64 packages, although periodic ARM64 cross-compilation is required; and
- modifying application-owned UI inside Electron, Chromium, or WinUI 3 apps.

Experimental top-level-window coverage for those frameworks may be researched
later through the DWM package.

## Binding decisions

- [ADR-0001: Isolate Hook Adapters from the Renderer](decisions/0001-hook-renderer-boundary.md)
- [Compatibility Policy](compatibility.md)
- [Quality and Performance](quality-and-performance.md)
- [Validation](validation.md)
