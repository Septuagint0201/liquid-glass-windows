# Shell glass runtime (Start and Search; Notification Center and Quick Settings)

The taskbar's optical glass on Start's and Search's frames, beside the taskbar's always-on keeper
(`mods/liquid-glass-taskbar/runtime`).

Since M4 S3 it also has a window mode, for Notification Center and Quick Settings
(ShellExperienceHost; targets `notifications` and `quicksettings`):
- one plane per flyout window that never moves;
- the cards drawn as islands, sent on every frame.

Since M4 S7 the supervisor runs them too when started with `-AllowShellFlyouts`: one host each, so
a fault in one leaves the others.

Since 2026-12-26 the menus Start opens over itself (the power button's, its apps') have glass too: `start_menus.hpp`,
docs/start-menus-2026-12-26.md.

Test only: `--fault-test host` makes the host fail at its second opening, and `--fault-test tap`
makes the TAP's thread fail at the second opening after the first connection (M4 S5: a Quick
Settings fault leaves Notification Center, Start and Search running).

Design and checks:
- docs/m3-start-and-search-plan-2026-11-20.md (plan);
- S1 to S7: docs/m3-s1-attach-2026-11-20.md, m3-s2-boundary-2026-11-20.md,
  m3-s3-surface-2026-11-20.md, m3-s4-start-glass-2026-11-20.md,
  m3-s5-search-glass-2026-11-21.md, m3-s6-lifecycle-2026-11-21.md, m3-s7-gate-2026-11-21.md;
- M4: docs/m4-shell-flyouts-plan-2026-11-21.md, m4-s3-window-mode-2026-11-21.md,
  m4-s4-notifications-glass-2026-11-21.md, m4-s5-quick-settings-2026-11-22.md,
  m4-s7-lifecycle-2026-11-22.md.

Build, after a taskbar runtime build:

```powershell
pwsh -NoProfile -File mods\liquid-glass-start-menu\runtime\build.ps1 -RuntimeBuild <taskbar runtime build folder>
```

Run while the keeper runs (it follows the keeper's session and stops with it):

```powershell
pwsh -NoProfile -File mods\liquid-glass-start-menu\runtime\shell_glass.ps1 -Action start -Directory <shell glass build folder> -AllowShellGlass -AllowShellFlyouts
pwsh -NoProfile -File mods\liquid-glass-start-menu\runtime\shell_glass.ps1 -Action status
pwsh -NoProfile -File mods\liquid-glass-start-menu\runtime\shell_glass.ps1 -Action stop
```

Start at sign-in: `startup.ps1 -Action install ... -ShellGlassDirectory <build> -AllowShellGlass
-AllowShellFlyouts` in the taskbar runtime folder.

`-AllowShellGlass` consents to three things for Start and Search, and `-AllowShellFlyouts` to the
same three for Notification Center and Quick Settings:
- diagnostics connections to their process;
- their windows excluded from screen capture while the glass samples the screen (with the
  still backdrop, only until its picture is taken);
- their native acrylic hidden under the glass.

The glass refuses any Windows build other than 22631.6060 and any change in the pinned modules
of each panel (`shell_admission.hpp`). That panel then stays native.

Each host logs one line per opening in `start.log`, `search.log`, `notifications.log` and
`quicksettings.log` under `%LOCALAPPDATA%\LiquidGlass\always-on\shell-glass`: how long it was
shown, its presents and the time to the first present.

The keyboard-layout switcher's glass is not here: it is part of the taskbar runtime built with
`-Flyouts` (M4 S6), and its own modules are pinned there.

`gate.ps1 -Out <dir>` is the Start & Search gate run (2 hours, 100 open/close cycles each); with
`-Flows NotificationCenter,QuickSettings,Switcher` it is the Shell Flyouts gate (M4 S8). It
presses Win, Win+S, Win+N, Win+A or Win held with Space twice. Get the PC user's consent and make
sure the PC is free before starting it. It skips
cycles while a full-screen app or GameViewer is in front, and pauses while someone else uses
the PC.
