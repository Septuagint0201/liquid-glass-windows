# Shell glass for Start and Search (M3 S6) and for Notification Center and Quick Settings (M4):
# builds shell_glass_tap.dll and shell_glass_host.exe into out/verify/shell-glass/<stamp> and
# grants read and execute on that folder to the AppContainer SIDs of Start, Search and
# ShellExperienceHost only (derived from their package family names, so none has to be running). The host reuses the taskbar runtime's capture source, optical glass and generated
# shaders: -RuntimeBuild names a taskbar runtime build folder holding optical_*_ps.hpp.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$RuntimeBuild,[switch]$AdmissionProbe,[switch]$NcDiag,[string]$Compiler)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
. (Join-Path $root 'tools/toolchain.ps1')
$Compiler = Resolve-LiquidGlassClang $Compiler
$shader = Get-LiquidGlassShaderBuild -Root $root
$RuntimeBuild=(Resolve-Path $RuntimeBuild).Path
if(!(Test-Path (Join-Path $RuntimeBuild 'optical_glass_ps.hpp'))){throw 'RuntimeBuild must hold optical_glass_ps.hpp'}
$output=Join-Path $root ('out/verify/shell-glass/'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Force $output | Out-Null
$common=@('--target=x86_64-w64-windows-gnu','-std=c++23','-O2','-Wall','-Wextra','-Werror','-static','-DNOMINMAX')+(Get-LiquidGlassPathMapFlags -Root $root -Compiler $Compiler)+(Get-LiquidGlassReproducibleLinkFlags)
# A VM test build that skips the Windows build and module pins (2026-12-03, lg_runtime::admission_probe).
if($AdmissionProbe){$common+='-DLG_ADMISSION_PROBE'}
# A diagnostics build (2026-12-21): Notification Center's notification plates written to its log, walk by walk and frame
# by frame (shell_glass_tap.cpp, LG_SHELL_NC_DIAG). Run by hand for a look, never released.
if($NcDiag){$common+='-DLG_SHELL_NC_DIAG'}
& $Compiler @common -shared (Join-Path $PSScriptRoot 'shell_glass_tap.cpp') (Join-Path $root 'mods/liquid-glass-taskbar/runtime/exports.def') -o (Join-Path $output 'shell_glass_tap.dll') -lkernel32 -lwindowsapp -lole32 -loleaut32 -luuid -luser32 -lgdi32 -ldwmapi
if($LASTEXITCODE -ne 0){throw 'Shell glass TAP build failed'}
$includes=@(('-I'+(Join-Path $root 'include')),('-I'+(Join-Path $root 'mods/liquid-glass-taskbar/include')),('-I'+(Join-Path $root 'mods/liquid-glass-taskbar/runtime')),
    ('-I'+$shader.Include),('-I'+$RuntimeBuild))
$sources=@('src/renderer/platform/windows/d3d11_backend.cpp','src/renderer/platform/windows/d3d11_graph.cpp','src/renderer/platform/windows/embedded_shaders.cpp','src/core/material.cpp','src/renderer/surface_field.cpp','mods/liquid-glass-taskbar/src/surface_model.cpp') | ForEach-Object {Join-Path $root $_}
& $Compiler @common @includes -municode (Join-Path $PSScriptRoot 'shell_glass_host.cpp') @sources -o (Join-Path $output 'shell_glass_host.exe') -lkernel32 -ld3d11 -ldxgi -ldcomp -ldwmapi -lwindowsapp -lole32 -loleaut32 -luuid -luser32 -lgdi32 -ladvapi32 -lbcrypt -lshell32
if($LASTEXITCODE -ne 0){throw 'Shell glass host build failed'}
Add-Type -Namespace LgShellBuild -Name Native -MemberDefinition @'
[DllImport("userenv.dll", CharSet=CharSet.Unicode)] public static extern int DeriveAppContainerSidFromAppContainerName(string name, out IntPtr sid);
[DllImport("advapi32.dll", CharSet=CharSet.Unicode)] public static extern bool ConvertSidToStringSidW(IntPtr sid, out IntPtr text);
'@
foreach($family in 'microsoft.windows.startmenuexperiencehost_cw5n1h2txyewy','microsoftwindows.client.cbs_cw5n1h2txyewy','microsoft.windows.shellexperiencehost_cw5n1h2txyewy'){
    $sid=[IntPtr]::Zero; if([LgShellBuild.Native]::DeriveAppContainerSidFromAppContainerName($family,[ref]$sid) -ne 0){throw "No AppContainer SID for $family"}
    $text=[IntPtr]::Zero; [void][LgShellBuild.Native]::ConvertSidToStringSidW($sid,[ref]$text); $value=[Runtime.InteropServices.Marshal]::PtrToStringUni($text)
    & icacls $output /grant "*${value}:(OI)(CI)(RX)" | Out-Null
    if($LASTEXITCODE -ne 0){throw "ACL grant failed for $family"}
}
[ordered]@{component='shell-glass';runtime_build=$RuntimeBuild;tap_sha256=(Get-FileHash (Join-Path $output 'shell_glass_tap.dll')).Hash;host_sha256=(Get-FileHash (Join-Path $output 'shell_glass_host.exe')).Hash} | ConvertTo-Json | Set-Content (Join-Path $output 'build.json')
if($AdmissionProbe){Set-Content -LiteralPath (Join-Path $output 'admission-probe.txt') 'A VM test build: the Windows build and module pins are skipped. Never installed.'}
if($NcDiag){Set-Content -LiteralPath (Join-Path $output 'nc-diag.txt') 'A diagnostics build: Notification Center plates written to its log. Run by hand, never released.'}
Write-Output "BUILD PASS: $output"
