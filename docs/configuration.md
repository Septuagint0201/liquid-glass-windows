# Configuration Contract

## Ownership and transport

Windhawk settings are authoritative for installed Mods. Core owns a versioned
schema and resolution semantics so every package interprets shared settings the
same way. The Harness may use the same schema through local JSON.

Configuration is local-only. Import/export uses versioned JSON and contains no
captured pixels, symbols, credentials, machine identifiers, telemetry, or cloud
state. Unknown schema versions fail validation; migrations are explicit and
preserve the source until the new document validates.

Every accepted change increments a monotonic `config_revision`. Adapters publish
an immutable resolved snapshot, and the Renderer applies it asynchronously at a
safe frame boundary.

## Resolution precedence

Highest priority wins:

1. system and safety override;
2. compatibility/conflict rule;
3. surface override;
4. Mod override;
5. global user profile; and
6. selected preset defaults.

Safety includes missing live backdrop, device/provider failure, unsupported
capability, and mandatory accessibility behavior. A lower layer cannot force a
Liquid Glass path when a higher safety layer disabled it.

## Settings levels

- **Normal:** material preset, quality profile, power behavior, conflict mode,
  enable/disable, and user-visible fallback/status.
- **Advanced:** per-Mod/per-surface overrides, custom material and quality
  profiles, timing diagnostics, and import/export.
- **Experimental:** Pending-validation build override, future DWM rules, HDR,
  and capabilities without a support guarantee.

Experimental controls name the affected adapter and risk. They never weaken
symbol, identity, canary, Renderer, or hook-transaction gates.

## Material presets

Material and performance quality are separate axes. Exact numeric values are
tuned and frozen from M1 evidence, not invented in documentation.

| Preset | Intent |
| --- | --- |
| Clear | Default development direction: highest transparency, least blur, visible refraction |
| Regular | Balanced optical presence and readability |
| Readable | More backing opacity and blur with restrained distortion |
| Expressive | Lower backing opacity, stronger refraction, stronger RGB separation, and more pronounced response |
| Expressive HDR | Future HDR variant using wider dynamic range and controlled high-nit highlights in addition to Expressive behavior |

All presets follow Windows Light/Dark state. A slowly filtered local-luminance
term may adjust backing tint. Accent Color is an optional subtle tint, not the
dominant material color.

## Accessibility Override

**Accessible Overdrive** is orthogonal to material selection. It can augment
Clear, Regular, Readable, or Expressive by increasing backing opacity, blur,
and local contrast while reducing disruptive optical intensity where required.
Windows contrast themes activate the mandatory system form of this override;
it is not represented by silently changing the material preset enum.

The resolved configuration and diagnostics show both axes, for example
`Clear + Accessible Overdrive`.

## Quality profiles

- **Visual First:** Physical Stack first, FP16 preferred, full optical cadence.
- **Balanced:** measured reductions that preserve LG-R1 through LG-R5 where the
  selected provider is available.
- **Power Saver:** aggressive dirty tracking and lower backdrop/composite cost,
  without disguising a fallback as full Liquid Glass.
- **Compatibility Blur:** user-visible conventional blur/native path for weak
  capabilities or compatibility conflicts; it is present in the normal preset
  list and does not pass LG-R1 through LG-R5 as a complete material.
- **Custom:** advanced, separately versioned quality controls.

When running on battery, users can opt into automatic switching to Balanced,
Power Saver, or Compatibility Blur. No automatic battery policy is forced.

## Compatibility controls

An adapter on an untested build displays **Pending validation**. A settings or
command workflow may request Experimental Override only after a second warning
confirmation. The override bypasses build certification alone and cannot
bypass missing symbols, identity mismatch, canary failure, Renderer failure,
or hook-transaction failure.

Conflict handling is explicit:

- **Override mode** requests the full effect and accepts a higher conflict
  risk with other customization software.
- **Compatible mode** selects low-risk system material or Compatibility Blur.

No valid live backdrop defaults to native solid/system material. Compatibility
Blur is used only when selected by policy or user.

## Shape and surface settings

Initial supported shapes are capsule, rounded rectangle, and circle. Surface
configuration can set inset, radius, optical-edge response, interaction
response, and a shape-group identity. Taskbar inset is allowed to move content
inward minimally; configuration must not imply that every radius is achievable
without layout change.

Package settings expose coherent user surfaces while preserving independent
internal adapter enablement and failure state.

## Future DWM rules

Rules first match executable path/name, AUMID, or package identity. Later, the
user may select a specific visible window and optionally persist a title match,
similar to capture software. Broad background title scraping, global input
recording, and generic process/memory scanning are out of scope.

## Suite management

A separate suite manager is not part of the initial architecture. Consolidated
Windhawk settings remain the primary experience. Reconsider a manager only
after at least three shipped Mods demonstrate a concrete cross-Mod workflow
that native settings cannot handle.
