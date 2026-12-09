# ADR-0001: Isolate Hook Adapters from Core and Renderer

- **Status:** Accepted
- **Date:** 2026-08-12
- **Clarified:** 2026-08-16

## Context

Windows system-UI integration depends on private symbols and host internals that
change across builds and package updates. Windhawk symbol tooling continues to
improve, but it cannot make a private ABI stable. Optical rendering itself does
not require symbol names, target processes, offsets, or hook handles.

These integration techniques are also the project's principal dual-use surface.
A strict boundary reduces both update blast radius and accidental reuse inside
the rendering library.

## Decision

All build-specific symbols, offsets, signatures, module identities, private
layouts, target-process details, hook installation, and Windhawk/MinHook types
belong under `mods/`.

Core and Renderer consume only versioned stable contracts and immutable
snapshots. An adapter converts host state into public geometry, DPI, lifecycle,
interaction, and resource-capability facts. It never exports a private object
layout or unresolved address through those contracts.

Each user-facing Mod may contain multiple internal adapters divided by target
process, ABI, and recovery boundary. Activation is transactional:

`Probe -> Resolve -> Validate -> Create Renderer -> Install Hooks -> Enable`

A missing symbol, identity mismatch, failed canary, Renderer failure, or hook
failure rolls back and disables only that adapter. There is no guessed offset,
nearest-build fallback, signature scan, or generic memory scan. Experimental
Override can waive pending build certification only; it cannot waive any of
these safety failures.

Windhawk Hook API is preferred. MinHook is allowed only inside an adapter when
needed. Core and Renderer are statically embedded per Mod, with an independent
Renderer/device ownership domain per host process.

## Consequences

- Renderer development and tests run in a standalone Harness without Windhawk.
- Windows servicing changes are contained to affected adapters.
- Sibling adapters and Mods can remain enabled after one failure.
- Some host state must be copied and normalized at the boundary.
- Contract/schema evolution is deliberate and versioned.
- Cross-process resources require explicit shared-handle synchronization.
- DWM can remain opt-in and last while safer packages advance.

## Enforcement

Repository review scans `include/liquid_glass/`, `src/`, and `shaders/` for
Windhawk/MinHook, symbols, target-process names, offsets, and scanning logic.
Runtime fault tests prove rollback and sibling isolation. A static scan is
necessary but cannot prove runtime safety.
