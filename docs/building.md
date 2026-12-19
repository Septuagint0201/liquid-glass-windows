# Build the Windows runtimes

Run these commands from the repository root in PowerShell 7 on Windows 11 x64.
Install the Windows SDK with x64 `fxc.exe`. Install CMake 3.28 or later and
Ninja, and put both on PATH.

Use Windhawk's bundled Clang or another Clang with a MinGW-w64 toolchain that
supports C++23 and the `x86_64-w64-windows-gnu` target.

The scripts look for Clang in this order.

1. The `-Compiler` argument.
2. The `LIQUID_GLASS_CLANG` environment variable.
3. The `clang` field in `tools/toolchain.local.json`. For example, use
   `{"clang":"C:/Toolchains/llvm-mingw/bin/clang++.exe"}`. Git ignores this file.
4. Windhawk's compiler under `C:\Program Files\Windhawk\Compiler\bin`.
5. `clang++` on PATH.

## Build

Build the taskbar runtime first.

```powershell
./mods/liquid-glass-taskbar/runtime/build.ps1 -Flyouts -NoDebugLayer
```

On a fresh checkout, this configures the `shader-validation` CMake preset
with the x64 SDK's `fxc.exe`, then builds `liquid_glass_shaders`.
The generated headers go to `out/build/shader-validation/shaders/compiled`.
A configured `out/verify/technical-validation` tree takes precedence.

Use the folder printed on the taskbar build's `BUILD PASS` line.

```powershell
./mods/liquid-glass-start-menu/runtime/build.ps1 -RuntimeBuild 'out/verify/taskbar-runtime/<stamp>'
./mods/liquid-glass-dwm/adapter/build.ps1
./mods/liquid-glass-panel/build.ps1
```

The shell build uses the same shader tree as the taskbar build. It writes to
`out/verify/shell-glass/<stamp>`. The DWM build writes to `out/m6/build/<stamp>`.
The tray panel writes `lg_panel.exe` to `out/verify/panel/<stamp>`; build it from
the same commit as the taskbar runtime, whose control channel it reads.

`tools/release/build.ps1` runs all four from a clean commit and makes the
release zip, with `lg_panel.exe` at its top. Beside the zip it writes the SPDX
SBOM (`tools/release/sbom.ps1`) and `SHA256SUMS`, which the owner signs with the
release key (`tools/release/sign.ps1`). The zip holds `THIRD-PARTY-NOTICES.txt`;
`tools/release/notices.ps1` writes it from the compiler's own licence files, and
the release build refuses to run when it does not match the compiler in use.

## Reproducible builds

From 0.3.0 the release binaries are reproducible. The same source built with the
same toolchain gives the same bytes in any folder. The build scripts map source
paths to `.` and `toolchain`, and link with `/Brepro`, which writes a hash of the
output where the link time used to go. The release's `manifest.json` records
the toolchain: Windhawk's version, clang, mingw-w64, C++/WinRT and the Windows
SDK whose `fxc.exe` compiled the shaders.

To check a release against its source, check out its tag, then run the release
build's steps and compare the binaries with its `manifest.json`:

```powershell
./tools/release/verify-build.ps1 -Manifest '<extracted zip>/manifest.json'
```

It ends with `VERIFY PASS` when every binary matches. It lists any binary that
differs and any toolchain version that differs from the release's.

## Check the DWM pins

The table check needs a pin table JSON. Supply its path with `-Table`.
The reference check needs the matching DWM module copies and the x64 Windows
SDK Debugging Tools (`cdb.exe`). It uses Microsoft's public symbols.
Use `-Path` to pass the module copies, or place them at the paths listed in
`check-reference.ps1` and run the commands below. These inputs live outside Git.

```powershell
./mods/liquid-glass-dwm/pins/check-table.ps1 -Table 'out/pins/table.json'
./mods/liquid-glass-dwm/pins/check-reference.ps1
```

Use `-Headers` on the reference check to compare against the compiled-in pins.
