# Disclosure: what Liquid Glass runs, where, and what it touches

**Version:** 0.3.1. **Written:** 2026-12-04, updated 2026-12-22, for the exported source and the
builds made from it by `tools/release/build.ps1`.

Liquid Glass draws glass on Windows 11's own shell: the taskbar and its menus, Start, Search, Quick Settings, the
Notification Center, Alt+Tab, Task View and other shell surfaces, and, optionally, File Explorer's windows and
classic title bars through the Desktop Window Manager (DWM). To do that it runs code inside Windows processes. This
page lists every such place, every file it writes and every check it makes, so that you can decide whether to run it.
Run it only on a PC you own or administer.

## What runs where

| Part | Runs as | Inside which process | How it gets there |
|---|---|---|---|
| **Taskbar glass** (`taskbar_runtime.dll`) | your user, medium integrity | `explorer.exe` | `session_host.exe` asks Windows' documented XAML diagnostics interface (`InitializeXamlDiagnosticsEx`) to load it, as a developer tool would. |
| **Session host** (`session_host.exe`) and **keeper** (`always_on.ps1`, PowerShell 7) | your user | their own processes | Started by you, or at sign-in by a shortcut in your Startup folder (it runs Windows PowerShell, which starts PowerShell 7). The keeper starts a new session after Explorer restarts, and after sleep. |
| **Shell glass** (`shell_glass_tap.dll`) | your user | `StartMenuExperienceHost.exe`, `SearchHost.exe`, `ShellExperienceHost.exe`, `ShellHost.exe` | One `shell_glass_host.exe` per panel, through the same XAML diagnostics interface, when the panel is shown. These hosts are app containers: the build folder is made readable by their app-container identities. |
| **DWM fake glass** (`lg_dwm_adapter.dll`), optional | `dwm.exe`'s own account | `dwm.exe` | `lg_dwm_launcher.exe`, run elevated, writes the DLL's path into DWM and starts a thread at `LoadLibraryW` (it takes the debug privilege for that). A scheduled task with highest privileges runs it at sign-in, and again 2 seconds, 1 minute and 5 minutes after Windows records that DWM exited or restarted. |
| **Backdrop helper** (`lg_backdrop_helper.exe`), with the DWM part | your user, or elevated for classic title bars | its own process | Asks DWM for an Acrylic backdrop on the windows the rules take (`DwmSetWindowAttribute`), and gives every window its own type back when it stops. |
| **Tray panel** (`lg_panel.exe`) | your user | its own process; while its settings window is open, a second one (`lg_panel.exe --window`) | Started by you, from its Start menu entry, or at sign-in (below). It loads nothing into other processes: every change goes through the project's own scripts in PowerShell 7 (`startup.ps1`, `always_on.ps1`, `style.ps1`, `grant_access.ps1`) or `session_host.exe`, and a change to the DWM part asks for administrator rights. |

Inside Explorer the taskbar glass also places hooks that stay in Explorer: in-context window-event hooks (to notice
the Win+Space switcher, menus, tooltips and other shell windows as they are made), a style hook on XAML controls
of those surfaces, and subclassing of File Explorer's panes for its glass. Inside DWM the adapter patches a small
number of functions in `dwmcore.dll`, `udwm.dll` and `wuceffects.dll` (DWM's effect drawing) with inline hooks.

## The checks before anything is patched

- **Windows build.** The taskbar and shell glass run only on Windows builds 22631, 26100, 26200 and 26300
  (23H2 to 26H2) and refuse every other build.
- **DWM: exact files only.** The adapter carries a pin for each build of the three DWM files it touches (time stamp,
  size, checksum, SHA-256, the bytes at each hook): every build published by 2026-12-11, 23H2's to its last update. The
  launcher checks the files on disk; the adapter checks every pinned byte in memory before it writes one. Any
  mismatch: it does nothing and unloads. After a Windows update brings files with no pin, the DWM part stays out
  until a release carries their pins; the panel compares the same files with the same pins and says so.
- **No guessing.** Addresses come only from these pins, read offline from Microsoft's public symbols with
  `mods/liquid-glass-dwm/pins/`. Nothing is searched for in memory at run time.
- **After a DWM crash** with the adapter in, the launcher refuses to attach again until you clear the record
  (`lg_dwm_launcher.exe clear-crash`). Windows restarts DWM by itself within about a second. From 0.3.1 the launcher
  first reads why DWM ended from the Application log: an exit for want of memory, or for a lost or reset graphics
  device, with no fault recorded in the adapter, is not a crash of the adapter, and the adapter goes in again.
- **Faults stay local.** A surface that faults goes back to Windows' own look; after three to five faults (by
  surface) it stays native for that Explorer run. The project never restarts Explorer or DWM by itself.

## What it sees on your screen, and what it keeps

- **Capture.** The glass shows what is behind it, so the taskbar and shell glass capture the monitor with Windows'
  screen capture (Windows.Graphics.Capture). Their own windows are excluded from that capture (window display
  affinity), which also hides them from other capture tools and screenshots while the live backdrop is on. The
  frames stay on the GPU and are not written anywhere. With the still backdrop (`style.ps1 backdrop still`, and
  automatically during remote sessions, screen recording or full-screen apps), one picture of the desktop is kept
  in GPU memory instead.
- **Task View** uses your wallpaper file as its backdrop.
- **The DWM part** does not capture: it reshades DWM's own Acrylic.
- **Written to disk only on request:** `session_host --command <session> snapshot` writes a picture of the glass to
  `%TEMP%`. The panel's "Copy a status report" puts its status text on the clipboard only when you choose it: the
  states it shows, and the glass's build folder, whose path can hold your user name.
- **Under a full-screen window** in front, the taskbar ends its live capture and draws nothing until the window goes.

## Files it writes

| Where | What |
|---|---|
| `%LOCALAPPDATA%\LiquidGlass\` | Your style, profiles and switches (`style.txt`, `profiles\`, `surfaces.txt`, `dwm*.txt`); the keeper's state, log and saved consent (`always-on\`); the shell glass logs (`always-on\shell-glass\`). |
| `%LOCALAPPDATA%\LiquidGlass\dumps\` | If the taskbar's thread stops answering for 5 seconds: one minidump of Explorer per session (every thread's stack, the loaded modules and handles; no heap), at most five kept, and `dumps.txt`. They stay on your PC; read and delete them yourself. A stack can hold fragments of what Explorer was doing. |
| `%LOCALAPPDATA%\LiquidGlass\panel-log.txt` | The tray panel's log: each command it ran, its exit code and last line of output, and the DWM files no pin of the release matches. |
| Your Start menu (`Liquid Glass.lnk`) | The panel's entry, made when it is installed with the panel and removed with it. |
| `%TEMP%\LiquidGlass-flyout.txt` | The Explorer surfaces' log: window classes, timings, faults. |
| `%ProgramFiles%\LiquidGlass\dwm\<build>\` | The DWM part's installed copy (administrators may change it; DWM may read it). |
| `%ProgramData%\LiquidGlass\dwm\` | The DWM adapter's settings and logs (administrators only), and in `bin\` the copy of the adapter that DWM loads, named by its hash (DWM may read it). The adapter's log can name the windows it handles, with up to 64 characters of their titles. |

There is no telemetry, no update check and no network access at run time. The pin tool (developer tooling, not
part of a running install) downloads Microsoft's public symbols and DWM's files from Microsoft's symbol server.

## Starting at sign-in, and removing it

- `startup.ps1 -Action install` (with the consent switches) saves your consent, tied to the exact build files, and
  puts one shortcut in your Startup folder. The shortcut runs Windows PowerShell with the execution policy bypassed
  for that one script, `startup.ps1`. At each sign-in, the script finds PowerShell 7 (PATH, then `%ProgramFiles%`,
  then the copy that ran the install) and hands it the start. With the DWM part, install also registers the scheduled task
  "Liquid Glass DWM" (highest privileges, at your sign-in and after a DWM restart) and copies the DWM files to `%ProgramFiles%`. The panel's
  Set up page runs exactly these steps with the consents you tick.
- With the panel (`-PanelPath`), the consent also holds the panel's path and SHA-256, and the Start menu gets its
  entry. At sign-in the Startup shortcut starts the panel first, and only while its file still matches that hash; a
  changed panel is not started until you install again. `startup.ps1 -Action disable` and `enable` turn the sign-in
  start off and on and keep the consent.
- `startup.ps1 -Action remove` (or "Remove Liquid Glass…" on the panel's About page, which then also stops the
  glass) takes the DWM adapter out, removes the task, the copy, the shortcut and the Start menu entry. A keeper
  already running keeps running: `always_on.ps1 -Action stop` stops it, and the shell glass stops with it. Stopping
  now, without removing: `always_on.ps1 -Action stop`, `shell_glass.ps1 -Action stop`, `dwm_startup.ps1 -Action
  remove`. Everything it changed in Explorer goes back when its session ends; Explorer's next start is clean.
- The glass's DLLs stay loaded in Explorer and the shell hosts after it stops, until those processes restart (at the
  latest at your next sign-in). Until then its folder cannot be deleted.
- Your settings in `%LOCALAPPDATA%\LiquidGlass` stay until you delete the folder. The DWM part's settings and logs
  in `%ProgramData%\LiquidGlass` stay too; deleting that folder needs administrator rights.

## Known risks

- A fault in the taskbar glass can freeze or crash the taskbar until Windows restarts Explorer. One such hang is
  open: on 2026-12-04 the taskbar stopped as the Win+Space switcher opened, and Windows closed Explorer
  ([README.md, Known issues](README.md#known-issues)).
- A fault in the DWM adapter can blank the screen for about a second while Windows restarts DWM; the adapter then
  stays out until cleared. DWM pins exist for builds no test machine ran.
- The capture exclusion hides the glass from screenshots and screen sharing while the live backdrop is on.
- Other tools that use the same XAML diagnostics interface must not run at the same time: the taskbar glass
  refuses to start beside the known ones (TranslucentTB's `ExplorerTAP.dll`, Windhawk mods in Explorer) and is
  untested with others. DWM tools such as DWMBlurGlass must not run beside the DWM part.
- The DWM part needs administrator rights to install and runs at sign-in, and after a DWM restart, with highest
  privileges.

## Intended use

Visual customisation of a PC you own or administer. It is not for monitoring, collecting data, bypassing security,
or use on other people's machines. Security reports: [SECURITY.md](SECURITY.md).
