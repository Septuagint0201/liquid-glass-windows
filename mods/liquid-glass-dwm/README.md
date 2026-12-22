# Liquid Glass DWM (optional)

The DWM part draws a "fake glass" for File Explorer's windows and classic title bars: it takes DWM's own Acrylic
backdrop for the windows its rules pick and draws the glass in place of Acrylic's last pass. It captures nothing.
It is the highest-risk part, because a fault takes down the desktop compositor until Windows restarts it; it is
off unless installed with `-AllowDwmFakeGlass`.

## Parts

| File | What it is |
|---|---|
| `adapter/adapter.cpp` | `lg_dwm_adapter.dll`, loaded into `dwm.exe`. Checks every pinned byte, then hooks DWM's effect drawing. |
| `adapter/launcher.cpp` | `lg_dwm_launcher.exe` (elevated): checks the files' SHA-256, attaches, detaches, keeps the crash record. |
| `adapter/backdrop_helper.cpp` | `lg_backdrop_helper.exe`: asks DWM for Acrylic on the windows the rules take, and gives them back. |
| `adapter/dwm_startup.ps1` | Install, run at sign-in and after a DWM restart (scheduled task with highest privileges), status and removal. |
| `adapter/pins_table.hpp` | The generated pins: every published build of `dwmcore.dll`, `udwm.dll` and `wuceffects.dll` the pin tool reads cleanly. |
| `pins/` | The pin tool and its pipeline (see below). |

## Pins for a new Windows update

The adapter attaches only to DWM files it has a pin for. After a Windows update, regenerate the table:
`pins/build_list.ps1`, `pins/fetch_modules.ps1` (or `pins/add_shipped.ps1` for files copied from a machine),
`pins/read_all.ps1 -Reuse`, `pins/make_table.ps1`, then `pins/check-table.ps1` and `pins/check-reference.ps1`,
and rebuild (`adapter/build.ps1`). The pin tool reads the files offline with `cdb` and Microsoft's public symbols;
it refuses a build rather than guess, and flags any structure change for a look by hand (`pins/reviewed.txt`).
Winbindex lists some files with only their key (time stamp and image size, sometimes not even the image size): 23H2's
from November 2025 on. `build_list.ps1` keeps them, labelled by the OS build of the first update that shipped them, and
`fetch_modules.ps1` finds a missing image size among the family's sizes for the same file size (2026-12-18).

## Safety rules

- No guessed offsets, no pattern scanning, no partial hooking: a mismatch anywhere means no attach.
- The project never restarts DWM. After a DWM crash with the adapter in, the launcher refuses until
  `lg_dwm_launcher.exe clear-crash`.
- Never run it beside another DWM tool (for example DWMBlurGlass).
