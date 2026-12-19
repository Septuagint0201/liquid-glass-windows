#Requires -Version 7
<#
Rebuilds a release's binaries from this source and compares them with the release's manifest.json (2026-12-20).
Check out the release's tag (v<version>), then run this with the manifest.json from its zip. With the same toolchain
(manifest.json's "toolchain": Windhawk's compiler bundle with that clang, and fxc from that Windows SDK), the eight
binaries come out byte for byte the same. The builds go to out\ as usual; nothing is installed or started.
  verify-build.ps1 -Manifest <manifest.json> [-Compiler <clang++.exe>]
Ends with VERIFY PASS, or VERIFY FAIL and the binaries that differ.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Manifest, [string]$Compiler)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $repo 'tools\toolchain.ps1')
$m = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
$clang = Resolve-LiquidGlassClang $Compiler
$tool = Get-LiquidGlassToolchainInfo -Compiler $clang
"release: $($m.version), built from commit $($m.commit)"
$same = $true
if ($m.PSObject.Properties.Name -contains 'toolchain') {
    foreach ($k in 'clang', 'mingw_w64', 'cppwinrt', 'fxc_sdk', 'windhawk') {
        $want = $m.toolchain.$k; $have = $tool[$k]
        "  ${k}: release $want, here $have$(if("$want" -ne "$have"){' (DIFFERENT: the bytes may differ)'})"
        if ("$want" -ne "$have") { $same = $false }
    }
} else { '  the manifest has no toolchain record (a release before 0.3.0): the bytes are expected to differ'; $same = $false }
$compilerArgs = if ($Compiler) { @('-Compiler', $Compiler) } else { @() }
function Invoke-Build([string]$script, [string[]]$arguments, [string]$pattern) {
    $out = & pwsh -NoProfile -File (Join-Path $repo $script) @arguments 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE) { $out | Select-Object -Last 20; throw "$script failed" }
    $hit = @($out | Select-String -Pattern $pattern | Select-Object -Last 1)
    if (-not $hit) { $out | Select-Object -Last 20; throw "$script gave no build folder" }
    $hit[0].Matches[0].Groups[1].Value.Trim()
}
# The release build's own steps and switches (tools/release/build.ps1).
'building (several minutes)...'
$taskbar = Invoke-Build 'mods\liquid-glass-taskbar\runtime\build.ps1' (@('-Flyouts', '-NoDebugLayer', '-NoLocalDetectors') + $compilerArgs) '^BUILD PASS: (.+)$'
$shell = Invoke-Build 'mods\liquid-glass-start-menu\runtime\build.ps1' (@('-RuntimeBuild', $taskbar) + $compilerArgs) '^BUILD PASS: (.+)$'
$dwm = Invoke-Build 'mods\liquid-glass-dwm\adapter\build.ps1' $compilerArgs '^([A-Za-z]:\\.+\\out\\m6\\build\\[^\\]+)$'
$panel = Invoke-Build 'mods\liquid-glass-panel\build.ps1' $compilerArgs '^BUILD PASS: (.+)$'
$built = @{}
foreach ($d in $taskbar, $shell, $dwm, $panel) { foreach ($f in Get-ChildItem -LiteralPath $d -File | Where-Object Extension -in '.exe', '.dll') { $built[$f.Name] = $f.FullName } }
$failed = @()
foreach ($entry in @($m.files | Where-Object { $_.path -match '\.(exe|dll)$' })) {
    $name = Split-Path -Leaf $entry.path
    if (-not $built.ContainsKey($name)) { "  $($entry.path): not built here"; $failed += $name; continue }
    $hash = (Get-FileHash -LiteralPath $built[$name]).Hash
    $ok = $hash -eq $entry.sha256
    "  $($entry.path): $(if($ok){'same'}else{"DIFFERENT (release $($entry.sha256), here $hash)"})"
    if (-not $ok) { $failed += $name }
}
if ($failed) { "VERIFY FAIL: $($failed.Count) binaries differ$(if(-not $same){' (the toolchain differs too, above)'})"; exit 1 }
'VERIFY PASS: every binary in the release is byte for byte the one built here'
