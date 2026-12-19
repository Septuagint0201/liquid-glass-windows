#Requires -Version 7
<#
The release build (docs/release-review-2026-12-04.md, "The build"). From a clean commit (it refuses a tree with
changes unless -AllowDirty, which marks the result as not releasable), it:
  1. builds the taskbar runtime (-Flyouts -NoDebugLayer), the shell glass against it, the DWM adapter and the tray panel, each with
     its own build script (docs/building.md); -Compiler is passed on when given;
  2. runs the DWM pin-table checks when their inputs exist on this PC (out/pins/table.json, the reference module
     copies), and says so when they are skipped;
  3. lays out the package in the folder layout the scripts expect (mods\... for the scripts, out\... for the builds),
     with LICENSE, THIRD-PARTY-NOTICES.txt (checked against the compiler: notices.ps1), README.md, DISCLOSURE.md,
     SECURITY.md, lg_panel.exe at the top and an INSTALL.md naming the exact build folders;
  4. writes manifest.json (version, commit, toolchain, SHA-256 and size of every file) and zips the package as
     out\release\<version>\liquid-glass-<version>.zip, with the SPDX SBOM (sbom.ps1) and SHA256SUMS for both beside it.
     The owner signs SHA256SUMS afterwards (sign.ps1).
Nothing is installed, started, signed or published.
#>
[CmdletBinding()]
param([string]$Version, [string]$Compiler, [switch]$AllowDirty, [switch]$Force)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Push-Location $repo
try {
    $sha = (git rev-parse HEAD).Trim()
    $dirty = @(git status --porcelain --untracked-files=no).Count -gt 0
    if ($dirty -and -not $AllowDirty) { throw 'The tree has uncommitted changes: commit first (or -AllowDirty for a test build that is not releasable).' }
    if (-not $Version) { $Version = (Get-Content -LiteralPath (Join-Path $repo 'VERSION') -Raw).Trim() }
    $root = Join-Path $repo "out\release\$Version"
    $name = "liquid-glass-$Version"
    $pkg = Join-Path $root $name
    if (Test-Path -LiteralPath $pkg) { if (-not $Force) { throw "$pkg exists; -Force replaces it" }; Remove-Item -LiteralPath $pkg -Recurse -Force }
    $compilerArgs = if ($Compiler) { @('-Compiler', $Compiler) } else { @() }
    function Invoke-Build([string]$script, [string[]]$arguments, [string]$pattern) {
        $out = & pwsh -NoProfile -File $script @arguments 2>&1 | ForEach-Object { "$_" }
        if ($LASTEXITCODE) { $out | Select-Object -Last 20; throw "$script failed" }
        $m = @($out | Select-String -Pattern $pattern | Select-Object -Last 1)
        if (-not $m) { $out | Select-Object -Last 20; throw "$script gave no build folder" }
        $m[0].Matches[0].Groups[1].Value.Trim()
    }

    '=== taskbar runtime'
    # -NoLocalDetectors: a local patch on the build PC (streaming_detectors.local.hpp) never ships.
    $taskbar = Invoke-Build (Join-Path $repo 'mods\liquid-glass-taskbar\runtime\build.ps1') (@('-Flyouts', '-NoDebugLayer', '-NoLocalDetectors') + $compilerArgs) '^BUILD PASS: (.+)$'
    $record = Get-Content -Raw -LiteralPath (Join-Path $taskbar 'build.json') | ConvertFrom-Json
    if ($record.local_detectors) { throw 'The taskbar build holds the local streaming detectors; a release never does' }
    "  $taskbar"
    '=== shell glass'
    $shell = Invoke-Build (Join-Path $repo 'mods\liquid-glass-start-menu\runtime\build.ps1') (@('-RuntimeBuild', $taskbar) + $compilerArgs) '^BUILD PASS: (.+)$'
    "  $shell"
    '=== DWM adapter'
    $dwm = Invoke-Build (Join-Path $repo 'mods\liquid-glass-dwm\adapter\build.ps1') $compilerArgs '^([A-Za-z]:\\.+\\out\\m6\\build\\[^\\]+)$'
    "  $dwm"
    '=== tray panel'
    $panel = Invoke-Build (Join-Path $repo 'mods\liquid-glass-panel\build.ps1') $compilerArgs '^BUILD PASS: (.+)$'
    "  $panel"
    '=== DWM pin table'
    $checks = [ordered]@{}
    if (Test-Path -LiteralPath (Join-Path $repo 'out\pins\table.json')) {
        $r = & pwsh -NoProfile -File (Join-Path $repo 'mods\liquid-glass-dwm\pins\check-table.ps1') @compilerArgs 2>&1 | Select-Object -Last 1
        if ($LASTEXITCODE) { throw "check-table failed: $r" }; $checks.check_table = "$r"; "  $r"
        $r = & pwsh -NoProfile -File (Join-Path $repo 'mods\liquid-glass-dwm\pins\check-reference.ps1') -Headers @compilerArgs 2>&1 | Select-Object -Last 1
        if ($LASTEXITCODE) { throw "check-reference failed: $r" }; $checks.check_reference = "$r"; "  $r"
    } else { $checks.check_table = 'skipped: no out\pins\table.json on this PC'; "  $($checks.check_table)" }

    '=== third-party notices'
    # The binaries link the compiler's runtimes statically: their notices ship with them (tools/release/notices.ps1).
    $r = & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'notices.ps1') -Check @compilerArgs 2>&1 | Select-Object -Last 1
    if ($LASTEXITCODE) { throw "$r" }; "  $r"

    '=== package'
    New-Item -ItemType Directory -Force -Path $pkg | Out-Null
    function Put([string]$from, [string]$to) {
        $dest = Join-Path $pkg $to; New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dest) | Out-Null
        Copy-Item -LiteralPath $from -Destination $dest
    }
    foreach ($f in 'LICENSE', 'THIRD-PARTY-NOTICES.txt', 'README.md', 'DISCLOSURE.md', 'SECURITY.md') { Put (Join-Path $repo $f) $f }
    # Scripts, at their repository paths (they find each other and their data relative to themselves).
    foreach ($dir in 'mods\liquid-glass-taskbar\runtime', 'mods\liquid-glass-start-menu\runtime', 'mods\liquid-glass-dwm\adapter') {
        # Not the build scripts (the package holds built files), nor the DWM adapter's development drivers
        # (vm-*.ps1, host-*.ps1), which the public export leaves out too.
        foreach ($f in Get-ChildItem -LiteralPath (Join-Path $repo $dir) -Filter *.ps1 -File | Where-Object { $_.Name -notlike 'build*.ps1' -and $_.Name -notlike 'vm-*' -and $_.Name -notlike 'host-*' }) { Put $f.FullName (Join-Path $dir $f.Name) }
    }
    Put (Join-Path $repo 'mods\liquid-glass-taskbar\taskbar_shell.ps1') 'mods\liquid-glass-taskbar\taskbar_shell.ps1'
    # Builds: binaries and their records (not the generated shader headers).
    $builds = [ordered]@{
        taskbar = @{ from = $taskbar; to = "out\verify\taskbar-runtime\$(Split-Path -Leaf $taskbar)" }
        shell = @{ from = $shell; to = "out\verify\shell-glass\$(Split-Path -Leaf $shell)" }
        dwm = @{ from = $dwm; to = "out\m6\build\$(Split-Path -Leaf $dwm)" } }
    foreach ($b in $builds.Values) {
        foreach ($f in Get-ChildItem -LiteralPath $b.from -File | Where-Object Extension -notin '.hpp', '.log') { Put $f.FullName (Join-Path $b.to $f.Name) }
    }
    # The shell glass's build record names the taskbar build it was made against by its absolute path on the build
    # machine: in the package, by its path in the package.
    $record = Join-Path $pkg (Join-Path $builds.shell.to 'build.json')
    if (Test-Path -LiteralPath $record) {
        $j = Get-Content -LiteralPath $record -Raw | ConvertFrom-Json -AsHashtable
        if ($j.Contains('runtime_build')) { $j.runtime_build = $builds.taskbar.to.Replace('\', '/'); $j | ConvertTo-Json | Set-Content -LiteralPath $record -Encoding utf8 }
    }
    # The DWM part's install copies dwm_startup.ps1 from the adapter build folder: keep it there too.
    Put (Join-Path $repo 'mods\liquid-glass-dwm\adapter\dwm_startup.ps1') (Join-Path $builds.dwm.to 'dwm_startup.ps1')
    # The tray panel at the top of the package, where "extract, run lg_panel.exe" finds it: it takes the folder above
    # it that holds mods\ as its release folder, and reads the builds from manifest.json there.
    Put (Join-Path $panel 'lg_panel.exe') 'lg_panel.exe'

    $install = @"
# Installing Liquid Glass $Version

Read [DISCLOSURE.md](DISCLOSURE.md) first: it lists what runs inside Explorer, the shell hosts and (optionally) DWM.
Windows 11 x64, builds 22631 (23H2), 26100 (24H2), 26200 (25H2) or 26300 (26H2). PowerShell 7 (``pwsh``).

## With the panel

1. Check the zip: ``(Get-FileHash liquid-glass-$Version.zip).Hash`` must match its line in ``SHA256SUMS``, which is
   signed (``SHA256SUMS.sig``; README.md, "Checking a download", says how to verify the signature).
2. Unblock the zip (its Properties, Unblock; or ``Unblock-File liquid-glass-$Version.zip``), then extract it to a
   folder of your own, for example ``%LOCALAPPDATA%\Programs\LiquidGlass``.
3. Run ``lg_panel.exe`` in that folder. Its Set up page shows each consent in DISCLOSURE.md's words; tick the ones
   you give and choose "Set up and start". It runs the steps below for you, with the consents you ticked; the DWM
   part asks for administrator rights. The panel stays in the notification area and starts with the glass at each
   sign-in; the Start menu has a "Liquid Glass" entry.
4. Change the look, pause or resume: the panel (its menu, and its window's pages).
5. Remove: "Remove Liquid Glass…" on the panel's About page takes out the sign-in start, the Start menu entry and the
   DWM part, and stops the glass. Sign out and back in before you delete the folder: Explorer and the shell hosts keep
   the glass's DLLs loaded until they restart. Your settings stay in ``%LOCALAPPDATA%\LiquidGlass`` until you delete it,
   and the DWM part's settings and logs in ``%ProgramData%\LiquidGlass`` (deleting that one needs administrator rights).

## From the command line (scripted installs)

1. In the extracted folder:

       Get-ChildItem -Recurse | Unblock-File
       pwsh -File mods\liquid-glass-start-menu\runtime\grant_access.ps1 -Directory "`$PWD\$($builds.shell.to)"

2. Install the sign-in start and start now (taskbar and shell glass, with the panel):

       pwsh -File mods\liquid-glass-taskbar\runtime\startup.ps1 -Action install -RuntimeDirectory "`$PWD\$($builds.taskbar.to)" -FramesPerSecond 60 -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement -ShellGlassDirectory "`$PWD\$($builds.shell.to)" -AllowShellGlass -AllowShellFlyouts -AllowShellBanners -AllowJumpLists -PanelPath "`$PWD\lg_panel.exe"
       pwsh -File mods\liquid-glass-taskbar\runtime\startup.ps1 -Action launch

   Without ``-PanelPath`` nothing but the glass starts at sign-in. Optional, File Explorer's fake glass through DWM
   (asks for administrator rights once): add ``-DwmDirectory "`$PWD\$($builds.dwm.to)" -AllowDwmFakeGlass`` to the
   install line.

3. Change the look: ``pwsh -File mods\liquid-glass-taskbar\runtime\style.ps1 show`` prints it; ``style.ps1 set``,
   ``profile``, ``backdrop`` and ``surfaces`` change it (the comments at the top of style.ps1 list the keys).

4. Remove: ``pwsh -File mods\liquid-glass-taskbar\runtime\startup.ps1 -Action remove`` takes out the sign-in start,
   the Start menu entry and the DWM part. Then
   ``pwsh -File mods\liquid-glass-taskbar\runtime\always_on.ps1 -Action stop`` stops the glass that is running now
   (the shell glass stops with it), and Quit in the panel's menu closes the panel. Sign out and back in before you
   delete the folder, as above.

Known issues and limits: [README.md](README.md). Third-party notices for the binaries: THIRD-PARTY-NOTICES.txt.
"@
    Set-Content -LiteralPath (Join-Path $pkg 'INSTALL.md') -Value $install -Encoding utf8

    . (Join-Path $repo 'tools\toolchain.ps1')
    $clang = Resolve-LiquidGlassClang $Compiler
    $tool = Get-LiquidGlassToolchainInfo -Compiler $clang
    $files = foreach ($f in Get-ChildItem -LiteralPath $pkg -Recurse -File | Sort-Object FullName) {
        [ordered]@{ path = [IO.Path]::GetRelativePath($pkg, $f.FullName).Replace('\', '/'); size = $f.Length; sha256 = (Get-FileHash -LiteralPath $f.FullName).Hash } }
    # The toolchain (2026-12-20): with the same compiler bundle, the build scripts give the same binaries from this
    # commit (tools/release/verify-build.ps1 compares them with this manifest).
    $manifest = [ordered]@{
        name = 'Liquid Glass'; version = $Version; commit = $sha; releasable = -not $dirty
        built_utc = [DateTime]::UtcNow.ToString('o'); compiler = $tool.compiler
        toolchain = [ordered]@{ clang = $tool.clang; windhawk = $tool.windhawk; mingw_w64 = $tool.mingw_w64; cppwinrt = $tool.cppwinrt; fxc_sdk = $tool.fxc_sdk; target = $tool.target; link = $tool.link }
        builds = [ordered]@{ taskbar = $builds.taskbar.to; shell = $builds.shell.to; dwm = $builds.dwm.to; panel = 'lg_panel.exe' }
        checks = $checks; files = @($files) }
    $manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $pkg 'manifest.json') -Encoding utf8

    # The scrub over the package, binaries included (tools/release/scrub.ps1): no build machine's path or private
    # name may ship.
    . (Join-Path $PSScriptRoot 'scrub.ps1')
    $findings = Find-LgScrubFindings -Root $pkg
    if ($findings.Count) { $findings | Select-Object -First 40; throw "the package holds $($findings.Count) private strings (above): nothing zipped" }
    '  scrub: PASS (text and binaries)'

    $zip = Join-Path $root "$name.zip"
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
    Compress-Archive -Path (Join-Path $pkg '*') -DestinationPath $zip
    $hash = (Get-FileHash -LiteralPath $zip).Hash

    # Beside the zip (2026-12-20): the SBOM, and SHA256SUMS for both, which the owner signs (tools/release/sign.ps1).
    # A rebuild takes the old signature and the old single .sha256 away: they no longer match.
    foreach ($old in "${zip}.sha256", (Join-Path $root 'SHA256SUMS.sig')) { if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old } }
    $sbom = Join-Path $root "$name.spdx.json"
    & (Join-Path $PSScriptRoot 'sbom.ps1') -Package $pkg -Zip $zip -Version $Version -Commit $sha -Out $sbom -Compiler $clang
    $scrubSbom = Join-Path ([IO.Path]::GetTempPath()) "lg-sbom-scrub-$PID"
    try {
        # The MinGW-w64 licence text in it is the one THIRD-PARTY-NOTICES.txt holds, scrubbed there (scrub-allow.txt).
        New-Item -ItemType Directory -Force -Path $scrubSbom | Out-Null
        $j = Get-Content -LiteralPath $sbom -Raw | ConvertFrom-Json -AsHashtable
        foreach ($x in $j.hasExtractedLicensingInfos) { $x.extractedText = '(as in THIRD-PARTY-NOTICES.txt)' }
        $j | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $scrubSbom (Split-Path -Leaf $sbom)) -Encoding utf8
        $findings = Find-LgScrubFindings -Root $scrubSbom
        if ($findings.Count) { $findings | Select-Object -First 40; throw "the SBOM holds $($findings.Count) private strings (above)" }
    } finally { Remove-Item -LiteralPath $scrubSbom -Recurse -Force -ErrorAction SilentlyContinue }
    '  SBOM scrub: PASS'
    $sums = foreach ($f in $zip, $sbom) { '{0}  {1}' -f (Get-FileHash -LiteralPath $f).Hash.ToLowerInvariant(), (Split-Path -Leaf $f) }
    [IO.File]::WriteAllText((Join-Path $root 'SHA256SUMS'), (($sums -join "`n") + "`n"), [Text.UTF8Encoding]::new($false))
    "=== $zip"
    "  {0:N1} MB, SHA-256 {1}, commit {2}{3}" -f ((Get-Item -LiteralPath $zip).Length / 1MB), $hash, $sha.Substring(0, 10), $(if ($dirty) { ' (NOT RELEASABLE: built from a tree with changes)' })
} finally { Pop-Location }
