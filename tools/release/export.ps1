#Requires -Version 7
<#
The public source export (docs/release-review-2026-12-04.md, L1). Takes the allowlisted files of one commit (never
the working tree, never the history) into out/release/<version>/source, then searches every exported text file for
what must not be published. Any finding fails the export; nothing is published by this script.

What is searched for, and how: tools/release/scrub.ps1 (shared with the release build).
#>
[CmdletBinding()]
param([string]$Commit = 'HEAD', [string]$Version, [string]$Out, [switch]$Force)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Push-Location $repo
try {
    $sha = (git rev-parse --verify "$Commit^{commit}").Trim(); if ($LASTEXITCODE) { throw "no commit $Commit" }
    if (-not $Version) { $Version = (git show "${sha}:VERSION").Trim() }
    if (-not $Out) { $Out = Join-Path $repo "out\release\$Version\source" }
    if (Test-Path -LiteralPath $Out) { if (-not $Force) { throw "$Out exists; -Force replaces it" }; Remove-Item -LiteralPath $Out -Recurse -Force }

    # The allowlist: folders and files of the commit that ship. Folders take everything under them except the
    # excluded parts below.
    $include = @(
        'LICENSE', 'THIRD-PARTY-NOTICES.txt', 'README.md', 'SECURITY.md', 'DISCLOSURE.md', 'CONTRIBUTING.md', 'CHANGELOG.md', 'VERSION',
        'release-signing/',
        '.gitignore', '.gitattributes', '.editorconfig', 'CMakeLists.txt', 'CMakePresets.json',
        'cmake/', 'include/', 'src/', 'shaders/', 'tests/', 'tools/',
        'mods/README.md',
        'mods/liquid-glass-taskbar/',
        'mods/liquid-glass-start-menu/README.md', 'mods/liquid-glass-start-menu/runtime/',
        'mods/liquid-glass-dwm/README.md', 'mods/liquid-glass-dwm/adapter/', 'mods/liquid-glass-dwm/pins/',
        'mods/liquid-glass-panel/',
        'docs/architecture.md', 'docs/building.md', 'docs/compatibility.md', 'docs/configuration.md',
        'docs/quality-and-performance.md', 'docs/references.md', 'docs/renderer-contract.md', 'docs/validation.md',
        'docs/decisions/')
    # Inside the included folders: development-only parts. One experiments header is kept, as a CMake test
    # (tests/bounded_credit_pacer_tests.cpp) includes it.
    # The DWM adapter's vm-*.ps1 drive the development VMs and host-*.ps1 are the developer's one-off attaches; the
    # supported way in is startup.ps1 and dwm_startup.ps1.
    # The tray panel's spikes/ (the XAML islands spike and the icon drafts of 0.2.1's S2 and S3) are development only.
    $exclude = @(
        'mods/liquid-glass-taskbar/experiments/', 'mods/liquid-glass-panel/spikes/',
        'mods/liquid-glass-dwm/adapter/vm-*', 'mods/liquid-glass-dwm/adapter/host-*',
        'mods/liquid-glass-taskbar/runtime/build-own-vector.ps1', # a test-only build that no longer compiles
        'tools/toolchain.local.json', 'tools/release/scrub.local.txt')
    $keep = @('mods/liquid-glass-taskbar/experiments/pacing/bounded_credit_pacer.hpp')

    $all = @(git ls-tree -r --name-only $sha); if ($LASTEXITCODE) { throw 'git ls-tree failed' }
    # A pattern ending in / takes the folder; one with * is a wildcard; any other is one exact path.
    $match = { param($path, $list) foreach ($p in $list) {
            if ($p.EndsWith('/') ? $path.StartsWith($p) : ($p.Contains('*') ? ($path -like $p) : ($path -eq $p))) { return $true } }; $false }
    $files = @($all | Where-Object { ((& $match $_ $include) -and -not (& $match $_ $exclude)) -or (& $match $_ $keep) })
    $missing = @($include | Where-Object { $p = $_; -not @($all | Where-Object { $p.EndsWith('/') ? $_.StartsWith($p) : $_ -eq $p }).Count })
    if ($missing) { throw "allowlisted but not in $($sha.Substring(0,10)): $($missing -join ', ')" }

    # The whole commit goes to a temporary folder (git archive: the committed bytes, never the working tree), and
    # only the allowlisted files are copied out of it.
    New-Item -ItemType Directory -Force -Path $Out | Out-Null
    $stage = Join-Path ([IO.Path]::GetTempPath()) "lg-export-$PID"
    $zip = "$stage.zip"
    try {
        git archive --format=zip -o $zip $sha; if ($LASTEXITCODE) { throw 'git archive failed' }
        Expand-Archive -LiteralPath $zip -DestinationPath $stage
        foreach ($f in $files) {
            $to = Join-Path $Out $f
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $to) | Out-Null
            Copy-Item -LiteralPath (Join-Path $stage $f) -Destination $to
        }
    } finally {
        Remove-Item -LiteralPath $zip -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
    }

    # The scrub (tools/release/scrub.ps1).
    . (Join-Path $PSScriptRoot 'scrub.ps1')
    $findings = Find-LgScrubFindings -Root $Out
    $count = @(Get-ChildItem -LiteralPath $Out -Recurse -File).Count
    $size = (Get-ChildItem -LiteralPath $Out -Recurse -File | Measure-Object Length -Sum).Sum
    "export: $count files ({0:N1} MB) from {1} into {2}" -f ($size / 1MB), $sha.Substring(0, 10), $Out
    if ($findings.Count) {
        $report = Join-Path (Split-Path -Parent $Out) 'scrub-findings.txt'
        $findings | Set-Content -LiteralPath $report -Encoding utf8
        "FAIL: $($findings.Count) findings (all in $report); the first 40:"
        $findings | Select-Object -First 40
        exit 1
    }
    'PASS: no finding'
} finally { Pop-Location }
