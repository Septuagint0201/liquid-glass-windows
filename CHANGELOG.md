# Changelog

All notable changes will be documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and version numbers
follow Semantic Versioning.

## [Unreleased]

## [0.3.3] - 2026-12-26

Glass behind Start's menus, and fixes for the window preview's tooltips, for a backdrop held still by an assistant's screen
capture, and for stopping after `%TEMP%` was cleaned.

### Added

- The menu of Start's power button has glass, and so do the menus of the apps in Start (right-click). Start's account
  card keeps Windows' own look.

### Fixed

- The tooltips of the taskbar's window preview (the full title of a window whose name is cut off) were Windows' own flat
  cards. They have glass now, like the taskbar's other tooltips.
- With `backdrop auto`, Codex's computer-use helper, which can keep a screen capture open for hours, was taken for a
  screen recording and held the backdrop still. It no longer counts.
- When `%TEMP%` was cleaned while the glass ran, stopping it reported a failed session, though it had stopped cleanly: its
  marker file there was gone. A missing marker is no longer an error; after a session whose cleanup is not confirmed, the
  marker is put back, so that a new session still does not connect to that Explorer.

## [0.3.2] - 2026-12-23

Fixes for resolution changes and for Notification Center's corners.

### Fixed

- Several display resolution changes within a few minutes left the taskbar glass off, for five minutes after the fourth
  and for good after the sixth. A change can end the glass's session, and each such end counted as a failure. Display
  changes no longer count: the glass starts again once the display has kept still for 5 seconds. A change during a
  longer wait, after real failures, ends that wait.
- Notification Center: in a list longer than the panel, the notification at the panel's bottom edge showed Windows'
  own 4 DIP corner, for example the one that took the place of a notification just closed. Its plate now keeps the
  glass's corner there too.
- Notification Center: after Clear all, the next notifications could have their lower corners cut off by a much larger
  curve. The list kept the corners the glass had given it while the empty panel was short. The list is now trimmed to the
  glass's own outline, whatever its length.
- Notification Center: after closing the last notification of a long list and then Clear all, the panel could drop from
  its corner radius (44 DIP) to a much smaller one (20). It now keeps the radius it had.

## [0.3.1] - 2026-12-22

The glass comes back by itself after a DWM restart.

### Changed

- Notification Center: each notification's plate has a rounder corner, 20 DIP (was 8), at most 0.4 of its height so a
  one-line notification stays a card and does not become a pill.

### Fixed

- The DWM part took a File Explorer window on Mica Alt for one whose Acrylic it could not see, and called itself
  blind a few seconds after File Explorer opened; the backdrop helper then gave every window's title bar back. This
  happened on 24H2 and later (where File Explorer windows stay on Mica Alt) and with a File Explorer window in a
  separate Explorer process. Only windows whose backdrop is Acrylic count now.
- The DWM part now attaches again when DWM restarts within a session (on Windows' record that DWM exited or registered
  its session port again), not only at the next sign-in. A DWM restart it counts as its own crash still keeps it out
  until "Allow it again". The task is made when the DWM part is installed, so an update needs the install run again
  (the panel's Set up page). Coming back after Windows runs out of memory was not seen end to end: on the test VM
  Windows never started DWM again.
- When Windows' capture service was restarted and Explorer could not reach the new one (seen on 23H2), the glass stayed
  off with the reason "runtime activation incomplete". The real reason now reaches the logs, and the panel says the
  glass comes back when Explorer restarts or at the next sign-in.
- Notification Center: when the list reused a notification's container (Clear all, a dismissed notification), its
  plate showed Windows' own 4 DIP corner until the glass next walked the panel. The plates now keep the glass's corner
  on every frame while the panel shows.
- The taskbar glass came back only after a sign-out when Windows briefly ran out of memory. Every 500 ms the taskbar
  runtime lists Explorer's modules to see whether another XAML diagnostics tool has loaded (TranslucentTB, a Windhawk
  taskbar mod). A list that could not be read counted as such a tool, so the session ended and refused to reconnect to
  that Explorer. Now an unreadable list ends the session only after 30 s, and a session that has already released its
  diagnostics ends clean, so the keeper's next session starts. A tool that is really there still stops the glass.
- The DWM part counted a DWM exit for want of memory, or for a lost or reset graphics device, as a crash of its
  own, and refused to attach again until "Allow it again". It now reads why DWM ended from Windows' own record (the
  Application log's Dwminit event) and counts only other exits.
- Right after Windows starts, Explorer can load the taskbar's view minutes after the taskbar appears. The glass
  started, found the view missing, and waited longer and longer between tries. It now waits for the view, up to three
  minutes per try.
- A connection whose cleanup was not confirmed leaves a marker file in `%TEMP%` that refuses reconnection to its
  Explorer. Markers of Explorer instances that no longer run stayed there; they are now deleted.

## [0.3.0] - 2026-12-20

The first release after the 0.2 source previews.

### Added

- `THIRD-PARTY-NOTICES.txt`, in the repository and the zip. The binaries are linked statically against the compiler's
  runtime libraries (LLVM's libc++, libc++abi, libunwind and compiler-rt builtins, and the MinGW-w64 runtime), and
  four of them contain C++/WinRT's headers. The MinGW-w64 runtime's licence asks for its notices to ship with such
  binaries; the 0.2 previews shipped without them.
- An SBOM beside the zip (`liquid-glass-<version>.spdx.json`, SPDX 2.3). It lists every file in the zip with its
  hashes and licence, and the third-party parts each binary links.
- `SHA256SUMS` beside the zip, covering the zip and the SBOM, signed with the release key (`SHA256SUMS.sig`, an SSH
  signature; the public key is `release-signing/allowed_signers`). README.md, "Checking a download", shows how to
  verify it. It replaces the single `.sha256` file.
- Reproducible binaries: the same source and toolchain give the same bytes. The link time no longer goes into the
  binaries, and the panel's manifest is embedded with the same line endings whatever the checkout. `manifest.json`
  records the toolchain, and `tools/release/verify-build.ps1` rebuilds a release from its tag and compares.

### Fixed

- The sign-in shortcut ran the exact copy of PowerShell 7 that ran the install. An install from a copy that later
  moves or goes away (another app's bundled `pwsh.exe`, or a folder named for one PowerShell release) stopped the
  glass from starting at sign-in. The shortcut now runs Windows PowerShell, which finds PowerShell 7 at each sign-in:
  the first `pwsh.exe` on PATH, else `%ProgramFiles%\PowerShell\7`, else the copy that ran the install if it is still
  there. Run the install again (or turn "Start at sign-in" off and on in the panel) to remake an existing shortcut.

## [0.2.7-preview.1] - 2026-12-18

The DWM glass behind windows that turn into tool windows, and Bongo Cat.

### Fixed

- A window the DWM part's title-bar glass had taken kept the glass after it turned itself into a tool or child window.
  Bongo Cat (Steam) opens with a title bar, then becomes a see-through overlay over the whole screen, and the glass
  stayed behind it. Such a window now gets its own backdrop back at the next scan (about a second), and Bongo Cat
  (`BongoCat.exe`) is left out from the start. Checked on a 26H2 VM with a window that turns into a tool popup the way
  Bongo Cat's does, and with a window of a process named `BongoCat.exe`.

## [0.2.6-preview.1] - 2026-12-18

Removing Liquid Glass right after signing in.

### Fixed

- Removing Liquid Glass in the first seconds after signing in could leave the glass running until sign-out, with its
  consent already gone: the sign-in start read the consent, waited for the taskbar to settle (15 s), then started the
  glass without looking again, and the removal's stop had found nothing running yet. The sign-in start now checks the
  consent again just before it starts the glass and again before the shell glass, under a lock the removal also
  takes. Reproduced on a 26H2 VM, and checked there with the fix.

## [0.2.5-preview.1] - 2026-12-18

The DWM part on 23H2's last year of updates.

### Fixed

- The DWM part stayed out on 23H2 PCs with an update from November 2025 on (23H2's last servicing year, for
  Enterprise and Education): its pins came from Winbindex's lists, which give those DWM files no version, and the
  pin tool skipped every file without one. It now takes them by their key. The pins cover 23H2 to its last update
  (2026-11-13): 18 more builds of the three DWM files, and four 24H2 builds of 2024 that were listed the same way;
  every one read cleanly by the pin tool (153 builds in all). No test machine ran these builds.

## [0.2.4-preview.1] - 2026-12-16

The window preview and Quick Settings on 24H2 and later.

### Fixed

- On 25H2 and 26H2 the taskbar's window preview had no glass: the newer taskbar shows it through a different window,
  which the glass did not look for. It now has glass there too. That window cannot be kept out of screen captures,
  so the preview stays hidden while the glass captures its backdrop for at least four frames and 80 ms. On the
  25H2 and 26H2 test VMs this took five frames, 156–187 ms from surface startup. The preview then fades in
  over the still backdrop. The existing path also passed on 24H2.
- On 24H2, 25H2 and 26H2, Quick Settings' glass was in the wrong place at every opening but the first after the
  glass attached: it stood above the tiles, cut off straight before the volume row, and the footer had none. Quick
  Settings there slides its whole card grid, and the glass was anchored from where the grid was while slid out of
  view. It now rides the slide with the cards and rests where they do. Checked on 24H2, 25H2 and 26H2 VMs: repeated
  openings, a display mode change while running, 125% scale and a sub-page. 23H2's Quick Settings does not slide
  that way and is unchanged.

## [0.2.3-preview.1] - 2026-12-15

The taskbar's glass with a centred taskbar.

### Fixed

- With a centred taskbar on 23H2, 24H2, 25H2 and 26H2, the taskbar's glass could reach from the screen's left edge to
  the Start button, and could stay so until Explorer restarted. The taskbar keeps the buttons it takes out of its
  row (a closed window's, the widgets button once widgets are turned off) as children that are still visible and
  keep their size, parked about 10,000 DIPs off the screen until it uses them again, and the glass counted them as
  buttons. It now leaves out what lies off the bar. Reproduced on a 26H2 VM by turning widgets off, and checked
  there with the fix; a 24H2 VM and a 23H2 PC showed the taskbar parking buttons the same way. (This entry named
  24H2, 25H2 and 26H2 when 0.2.3-preview.1 was published; 23H2 was seen after.)

## [0.2.2-preview.1] - 2026-12-14

The DWM part on the newest Windows update.

### Fixed

- The DWM fake glass stayed out on Windows whose DWM files are 26100.10248 (26H2 at 26300.10251): 0.2.1's pins were
  made before that update, so the launcher refused the files. The pin table now holds them (131 builds); on a 26H2
  VM the adapter attaches with every hook in, and passed the rollback checks, 100 attach and detach cycles and the
  look.
- The panel said the DWM glass "comes back at the next sign-in" when the launcher had refused Windows' DWM files,
  which no sign-in changes. It now compares those files with the release's pins as the launcher does, and names the
  ones with no pin in its tooltip, on the DWM page and on the Status page.

### Changed

- README and DISCLOSURE say which builds the DWM pins cover, and DISCLOSURE names the adapter's copy in
  `%ProgramData%\LiquidGlass\dwm\bin`.

## [0.2.1-preview.1] - 2026-12-13

A tray control panel, and the glass out of the way of full-screen games. Before it shipped, the panel passed a gate
on a 24H2 VM (200 cycles of its controls through UI Automation, 20 Explorer restarts, sleep and wake, a real sign-in)
and a real sign-in and a Modern Standby sleep on its author's PC.

### Added

- The tray panel, `lg_panel.exe`: an icon in the notification area (a glass tile for classic corners, a bead for
  round ones; on, starting, paused or off, and attention) with a menu for pause and resume, profiles, the backdrop
  and the logs, and a settings window with pages for the status, the surfaces and profiles, the look (each style
  key with its range), the DWM part, and about. The window is system XAML in a process of its own, made only while
  it is open; the tray icon costs about 2 MB and no CPU that shows.
- Setup from the panel: a first start with nothing set up opens its Set up page, with each consent in
  DISCLOSURE.md's words, and runs INSTALL.md's steps from the release folder. Its About page removes Liquid Glass.
- The panel starts the glass at sign-in and has a Start menu entry (`startup.ps1 -PanelPath`; it is started only
  while its SHA-256 matches the one in your consent). `startup.ps1 -Action disable` and `enable` turn the sign-in
  start off and on and keep the consent; `session_host --style` changes the look while the glass is paused.

### Fixed

- Borderless full-screen games had uneven frame times with the glass on (CS2 with G-Sync: 99.9th percentile 28 ms
  against 11 ms paused), though they kept their direct path to the screen. Under a full-screen window in front, the
  taskbar now draws nothing, ends its live capture at once and skips its environment checks, and the shell glass
  stops reading the monitor's colour; on leaving the window the taskbar draws again on its next tick. With the fix,
  on and paused measure the same (about 12 ms).
- Notification Center: the calendar's top could be cut off (the window's region kept the shell's closed layout),
  and a one-line notification's plate was drawn as a capsule.
- The keeper retries replacing its state file, and an error in its loop is logged instead of ending it silently.
- The DWM part on a PC where it had never run before: its install made its data folder
  (`%ProgramData%\LiquidGlass\dwm`) with ProgramData's inherited permissions, which let other accounts add files,
  and the launcher rightly refused that folder, so the fake glass never attached and its removal stopped half way.
  The folder is now made with the launcher's own permissions, and one made the old way is given them at the next
  install, removal or sign-in.
- Removing the DWM part left empty `LiquidGlass\dwm` folders in Program Files; they now go with the last installed
  copy.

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
