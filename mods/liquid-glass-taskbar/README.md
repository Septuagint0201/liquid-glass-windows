# Liquid Glass Taskbar

First integration package after the standalone Renderer passes M1. User-facing
scope includes:

- the Taskbar itself;
- tray overflow;
- hover window previews;
- Task View opened by its icon or Win+Tab; and
- the Alt+Tab switcher.

Different processes/private ABIs are separate internal adapters with one
settings surface. The initial bar is a fixed inset capsule; its ends may reduce
usable width and move icons inward minimally. Later, icon and tray regions may
become independently content-sized capsules that merge when space permits.

Required coverage includes 48-240 Hz, auto-hide, optional second display, mixed
DPI, Taskbar recreation, Explorer restart, device loss, sibling isolation, and
independent disable. The first-release stability gate is 4 hours, 50 toggles,
and 10 Explorer restarts.

## Current source stage

The M2 source stage includes:

- five independent adapter definitions and one consolidated settings policy;
- an exact Windows 11 23H2 build 22631.6060 module/symbol profile;
- fail-closed activation and reverse-order rollback;
- a bounded/coalescing lifecycle queue with explicit resync;
- fixed-capsule layout, DPI-aware minimal content shifts, time-based elastic
  response, inertial highlight, and icon optical coupling; and
- `liquid-glass-taskbar-probe.wh.cpp`, which validates identity and enumerates
  symbols but contains no Hook installation.

The intended host attachment is a shared D3D surface inserted behind native
foreground content inside the XAML/Windows.UI.Composition visual tree. It is
not implemented while the M1 live Renderer gate is pending. An independent overlay
HWND is excluded because it cannot reliably preserve native foreground
sharpness and ordering.

See M2 Taskbar (development notes, not published) for exact evidence and blockers.

## Active local runtime candidate

The older source-stage description above is historical. The local-first route
now has a bounded native glass proof and a [runtime candidate](runtime/README.md)
with shared GPU capture/rendering, per-session commands, default-off consent,
single diagnostics ownership and acknowledged rollback. Owned integration passes;
native runtime acceptance and full lifecycle/stability gates remain open. Read
the current report (development notes, not published) before
running or treating it as an installable product.
