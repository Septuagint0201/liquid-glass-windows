# Windhawk Mod Adapters

This is the only tree that may contain Windhawk/MinHook code, Microsoft symbol
resolution, target-process names, private symbol names/layouts, module-version
rules, signatures, or offsets.

| User-facing Mod | Planned scope | Rollout |
| --- | --- | --- |
| `liquid-glass-taskbar` | Taskbar, tray overflow, previews, Win+Tab, Alt+Tab | First |
| `liquid-glass-start-menu` | Start Menu and Search | Second |
| `liquid-glass-shell-flyouts` | Notification/Control Center, keyboard-layout switcher | Third |
| `liquid-glass-explorer` | Selected Explorer shell surfaces | Fourth |
| `liquid-glass-dwm` | Feasible third-party top-level windows | Last, opt-in |

A Mod may split into multiple internal adapters by process, ABI, and failure
boundary. It still presents consolidated Windhawk settings. Each adapter owns
its exact identity probe, symbol set, canaries, hook transaction, kill switch,
diagnostics without sensitive data, rollback, and evidence matrix.

Required activation is `Probe -> Resolve -> Validate -> Create Renderer ->
Install Hooks -> Enable`. Failure rolls back and disables only that adapter.
Windhawk Hook API is preferred; MinHook is local fallback only. No shared hook
helper may contain Renderer logic.

M2 now contains a buildable Taskbar adapter model and a probe-only Windhawk
source. The probe performs exact identity and symbol enumeration only; it has a
hard-disabled Renderer gate and no Hook API. No functional or packaged Mod
exists yet.
