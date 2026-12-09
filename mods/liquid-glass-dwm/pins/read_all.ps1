#Requires -Version 7
<#
Reads every module build fetched by fetch_modules.ps1 with pin_tool.ps1 (2026-12-04), then:
  - takes the identities Windows ships for each build: Winbindex's file, and the symbol server's copy where that is a
    later release of the same code (another version resource, checksum and SHA-256);
  - compares each build's offsets, vftable count and route flags with the previous build of its family and module,
    and flags every change for a look by hand (a change is not refused, and not trusted blindly);
  - writes out/pins/table.json (one entry per build: the reading, the shipped identity, its flags) and prints a summary.
PDBs missing from out/m6/symbols are fetched from Microsoft's symbol server by cdb.
#>
[CmdletBinding()]
param([string]$Fetched, [string]$OutDir, [int]$Throttle = 4, [switch]$Reuse,
    # Copies of shipped files (from the development PC and the VMs): a re-signed build whose file is among them gets its
    # real checksum from it.
    [string[]]$RealCopies)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $Fetched) { $Fetched = Join-Path $repo 'out\pins\fetched.json' }
if (-not $OutDir) { $OutDir = Join-Path $repo 'out\pins\read' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$tool = Join-Path $PSScriptRoot 'pin_tool.ps1'
if (-not $RealCopies) {
    $RealCopies = @(Get-ChildItem -LiteralPath (Join-Path $repo 'out\m6\bin'), (Join-Path $repo 'out\m6\24h2-26100') -Recurse -Include 'udwm.dll', 'dwmcore.dll', 'wuceffects.dll' -ErrorAction SilentlyContinue | ForEach-Object FullName)
}
$realSum = @{}
foreach ($c in $RealCopies) {
    $b = [IO.File]::ReadAllBytes($c); $pe = [BitConverter]::ToInt32($b, 0x3C)
    $realSum[(Get-FileHash -Algorithm SHA256 -LiteralPath $c).Hash] = '0x{0:X8}' -f [BitConverter]::ToUInt32($b, $pe + 24 + 64)
}
$files = @(Get-Content -LiteralPath $Fetched -Raw | ConvertFrom-Json)

# Read (or, with -Reuse, take an earlier reading of the same file).
# A reading is found by module and time stamp (its name holds the file's own version, which Winbindex's label can differ
# from: its 22621.6489 is the file version 22621.6493).
$jsonOf = { param($f) @(Get-ChildItem -LiteralPath $OutDir -Filter ('{0}-*-{1}.json' -f ($f.module -replace '\.dll$', ''), $f.time_stamp.Substring(2)) |
        Sort-Object LastWriteTime | Select-Object -Last 1 | ForEach-Object FullName) }
$todo = @($files | Where-Object { -not ($Reuse -and @(& $jsonOf $_).Count) })
"reading $($todo.Count) of $($files.Count) builds, $Throttle at a time"
$todo | ForEach-Object -ThrottleLimit $Throttle -Parallel {
    $out = & pwsh -NoProfile -File $using:tool -Path $_.path -OutDir $using:OutDir 2>&1
    "$($out | Select-Object -First 1)"
} | ForEach-Object { if ($_ -notlike 'ok *') { $_ } }

$fam = { param($v) if ($v -match '^10\.0\.(\d+)\.(\d+)$') { [int]$Matches[1], [int]$Matches[2] } }
$table = [Collections.Generic.List[object]]::new()
foreach ($f in $files) {
    $j = @(& $jsonOf $f)
    if (-not $j) { throw "no reading for $($f.module) $($f.time_stamp)" }
    $p = Get-Content -LiteralPath $j[0] -Raw | ConvertFrom-Json -AsHashtable
    $fb = & $fam $f.version
    # The files Windows ships with this code (one time stamp and image size). Winbindex lists one, labelled with its own
    # version. The symbol server keeps one file per key, the last one released: some 22621 keys were released again
    # under a later version (2026-12-04: the same bytes but the version resource, hence another checksum and SHA-256;
    # the files carry no embedded signature, Windows signs them through catalogs). Such a copy is a shipped file too.
    $ids = @([ordered]@{ version = $f.version; sha256 = $f.sha256_shipped
            checksum = if (-not $f.resigned) { $p.checksum } elseif ($realSum.ContainsKey($f.sha256_shipped)) { $realSum[$f.sha256_shipped] } else { $null } })
    if ($f.resigned) { $ids += [ordered]@{ version = $p.version; sha256 = $f.sha256_fetched; checksum = $p.checksum; source = 'the symbol server''s later release of the same code' } }
    $table.Add([ordered]@{
            module = $p.module; version = $f.version; family = $fb[0]; revision = $fb[1]
            time_stamp = $p.time_stamp; image_size = $p.image_size; identities = $ids; rereleased = [bool]$f.resigned
            refused = @($p.refused); entries = $p.entries; offsets = $p.offsets; notes = @($p.notes); flags = @()
        })
}

# Drift: each value against the previous build read cleanly in the same family and module.
# vftable addresses move with every build: only their count is compared.
$keysOf = { param($o) @($o.Keys | Where-Object { $_ -notin 'effect_brush_vtables', 'brush_rendering_effect_vt' }) }
foreach ($g in ($table | Group-Object { "$($_.module)/$($_.family)" })) {
    $prev = $null
    foreach ($t in @($g.Group | Sort-Object { $_.revision })) {
        if ($t.refused.Count) { continue }
        if ($prev) {
            foreach ($k in (& $keysOf $t.offsets)) {
                if ("$($t.offsets[$k])" -ne "$($prev.offsets[$k])") { $t.flags += "$k $($prev.offsets[$k]) -> $($t.offsets[$k]) (since $($prev.version))" }
            }
            if ($t.offsets.Contains('effect_brush_vtables') -and @($t.offsets.effect_brush_vtables).Count -ne @($prev.offsets.effect_brush_vtables).Count) {
                $t.flags += "CEffectBrush vftables $(@($prev.offsets.effect_brush_vtables).Count) -> $(@($t.offsets.effect_brush_vtables).Count) (since $($prev.version))"
            }
        }
        $prev = $t
    }
}
$sorted = @($table | Sort-Object { $_.module }, { $_.family }, { $_.revision })
$sorted | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path (Split-Path -Parent $OutDir) 'table.json') -Encoding utf8

''
foreach ($g in ($sorted | Group-Object { "$($_.module) $($_.family)" })) {
    $ok = @($g.Group | Where-Object { -not $_.refused.Count -and -not $_.flags.Count }).Count
    $fl = @($g.Group | Where-Object { -not $_.refused.Count -and $_.flags.Count }).Count
    $rf = @($g.Group | Where-Object { $_.refused.Count }).Count
    '{0,-22} {1,3} builds: {2,3} clean, {3,3} flagged, {4,3} refused' -f $g.Name, $g.Count, $ok, $fl, $rf
}
''
foreach ($t in $sorted) {
    if ($t.refused.Count) { "REFUSED $($t.module) $($t.version): $($t.refused -join '; ')" }
    elseif ($t.flags.Count) { "FLAGGED $($t.module) $($t.version): $($t.flags -join '; ')" }
}
