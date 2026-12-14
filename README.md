# Liquid Glass for Windows 11

Real-time liquid glass on Windows 11's own shell: a refractive, blurred, light-catching glass that shows what is
really behind it, drawn on the GPU (C++23, Direct3D 11, DirectComposition, HLSL).

> **Status: public source preview `0.2.3-preview.1` (2026-12-15).** It works and is in daily use on its author's PC,
> but it changes how Windows draws its shell from inside Windows' own processes. Read
> [DISCLOSURE.md](DISCLOSURE.md) before you run it, and [Known issues](#known-issues) below.

## What gets glass

| Part | Surfaces |
|---|---|
| Taskbar | The taskbar and tray (glass islands that follow the buttons), window previews, the taskbar's menus and tooltips, Alt+Tab, Task View, Win+X, the volume and brightness display, Snap layouts and Snap Assist, the Win+Space input switcher, File Explorer's menus, tooltips and (optionally) its windows |
| Shell glass | Start, Search, Quick Settings, the Notification Center, notification banners, taskbar jump lists |
| DWM part (optional) | A "fake glass" for File Explorer's windows and classic title bars, made from DWM's own Acrylic |

The tray panel, `lg_panel.exe`, sets it up, pauses and resumes it, and changes its look (refraction, thickness,
tint, blur, edge light, light or dark) with named profiles. Everything it does can also be done from the command
line with `style.ps1` and `startup.ps1`.

Under a full-screen window in front, a game for example, the taskbar draws nothing and the shell glass reads
nothing, so the game keeps the GPU to itself.

## Windows versions

Windows 11 x64: 23H2 (22631), 24H2 (26100), 25H2 (26200) and 26H2 (26300). Tested on 22631.6060/6199,
26100.4349/9974, 26200.10075 and 26300.10075/10251. The DWM part carries exact pins for the DWM files it touches from
22621.6060 to 26100.10248: every build published by 2026-12-04, and 26100.10248 (26300.10251's), taken off a test
machine. Builds no test machine ran are included (see [DISCLOSURE.md](DISCLOSURE.md)). Windows 10 and ARM64 are not
supported.

## Install

Download the release zip, check its SHA-256 against the `.sha256` file beside it, extract it to a folder of your own
(for example `%LOCALAPPDATA%\Programs\LiquidGlass`) and run `lg_panel.exe` there. Its Set up page shows each consent
in [DISCLOSURE.md](DISCLOSURE.md)'s words and installs what you tick: the glass then starts at each sign-in with the
panel, and the Start menu gets a "Liquid Glass" entry (the DWM part adds an elevated sign-in task and asks for
administrator rights once). `INSTALL.md` in the zip also gives the same steps as command lines, for scripted
installs.

To remove it: "Remove Liquid Glass…" on the panel's About page (or `startup.ps1 -Action remove`, then
`always_on.ps1 -Action stop`).
Sign out and back in before you delete the folder: Explorer and the shell hosts keep the glass's DLLs loaded until
they restart.

Needs PowerShell 7 (`pwsh`).

## Build from source

See [docs/building.md](docs/building.md): Windows SDK (fxc.exe), CMake and Ninja, and a clang with the
`x86_64-w64-windows-gnu` target (Windhawk's bundled clang works). `tools/release/build.ps1` makes the release zip.

## How it works

- **Taskbar and shell glass:** a small host process asks Windows' XAML diagnostics interface (the one developer
  tools use) to load the glass into Explorer, Start, Search and the shell hosts. There it places a swap chain under
  the native content, captures the monitor with Windows' screen capture (its own windows excluded), and draws the
  glass with an optical shader. The native acrylic is hidden under it and comes back when it stops.
- **DWM part:** an elevated launcher loads an adapter into DWM that recognises DWM's Acrylic pass and draws the
  fake glass in its place, only for the windows its rules take. It checks the exact build of every file and every
  byte it patches first, and stays out after a DWM crash.

Design documents: [architecture](docs/architecture.md), [renderer contract](docs/renderer-contract.md),
[configuration](docs/configuration.md), [compatibility](docs/compatibility.md),
[quality and performance](docs/quality-and-performance.md), [validation](docs/validation.md),
[decisions](docs/decisions/). Some describe the design as first planned (as Windhawk mods); the runtime described
above is what ships.

## Known issues

- **A taskbar hang at Win+Space** (seen once, 2026-12-04): the taskbar stopped answering as the input switcher
  opened, and Windows closed Explorer about 15 seconds later; the glass came back with the new Explorer. The cause
  is not known yet. If it happens to you, the glass saves a dump of Explorer in `%LOCALAPPDATA%\LiquidGlass\dumps`:
  please report it.
- **Screenshots and screen sharing do not show the glass** while the live backdrop is on: its windows are excluded
  from capture so that it does not capture itself. `style.ps1 backdrop still` shows them (with a still backdrop).
- The first Notification Center opening after its host starts can stay native.
- HDR: only the taskbar keeps its glass; the other surfaces are native.
- Not supported: an auto-hiding taskbar (the glass refuses it), a display size or scale change while running
  (restart the glass), Remote Desktop into the PC (untested).
- Do not run it beside other tools that load into Explorer through the same interface (TranslucentTB, Windhawk
  mods for the taskbar) or, with the DWM part, beside DWMBlurGlass.
- DWM: after a Windows update the DWM part stays out until a release carries pins for the new files. The panel's
  DWM page names the files with no pin.

## Security and disclosure

[DISCLOSURE.md](DISCLOSURE.md) lists every process it runs in, what it writes and what it checks. Report security
problems privately: [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE). The renderer took [liquidDX11](https://github.com/Pondot/liquidDX11) as a conceptual reference; no
source from it is included ([references](docs/references.md)).
