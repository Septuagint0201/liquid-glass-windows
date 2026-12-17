#Requires -Version 7
<#
Lists the published x64 builds of the DWM adapter's modules (2026-12-04), from Winbindex's per-file lists
(https://winbindex.m417z.com/data/by_filename_compressed/<file>.json.gz, downloaded to out/pins/winbindex).
Keeps the two families the adapter supports: 10.0.22621.x from 6060 (23H2) and every 10.0.26100.x (24H2, 25H2, 26H2).
Writes out/pins/builds.json: per build its time stamp and image size (the symbol server's key), SHA-256, and the
Windows updates that shipped it.
Winbindex lists some files with no version, only the key (2026-12-18: every 23H2 file shipped from November 2025 on, the
updates of 23H2's last servicing year, and a few 24H2 files of 2024). Those of the 22621 family shipped since 22621.6060
(2025-10-14), and those of the 26100 family, are kept with no version: fetch_modules.ps1 labels them. Two of them (dwmcore.dll of 2026-03 and 2026-08) have
no image size either: their candidates are the image sizes of the family's builds with the same file size (and one page
either side), and fetch_modules.ps1 keeps a candidate only if the file it fetches is Winbindex's, by SHA-256.
#>
[CmdletBinding()]
param([string]$Lists, [string]$Out, [int]$Min22621 = 6060, [string]$Since22621 = '2025-10-14')
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $Lists) { $Lists = Join-Path $repo 'out\pins\winbindex' }
if (-not $Out) { $Out = Join-Path $repo 'out\pins\builds.json' }

function Read-GzJson([string]$file) {
    $fs = [IO.File]::OpenRead($file)
    try { $sr = [IO.StreamReader]::new([IO.Compression.GZipStream]::new($fs, [IO.Compression.CompressionMode]::Decompress)); $t = $sr.ReadToEnd() }
    finally { $fs.Dispose() }
    $t | ConvertFrom-Json -AsHashtable
}

$all = [Collections.Generic.List[object]]::new()
foreach ($name in 'dwmcore.dll', 'udwm.dll', 'wuceffects.dll') {
    $j = Read-GzJson (Join-Path $Lists "$name.json.gz")
    $kept = 0; $noKey = 0; $unversioned = 0
    foreach ($sha in $j.Keys) {
        $fi = $j[$sha]['fileInfo']
        if (-not $fi -or $fi['machineType'] -ne 34404) { continue }
        if ($fi.ContainsKey('version')) {
            if ("$($fi['version'])" -notmatch '^10\.0\.(?<b>\d+)\.(?<r>\d+)') { continue }
            $b = [int]$Matches.b; $r = [int]$Matches.r
            if (-not (($b -eq 22621 -and $r -ge $Min22621) -or $b -eq 26100)) { continue }
        } else {
            # No version: the family by its Windows versions (22H2 and 23H2 ship 22621 files; 24H2, 25H2 and 26H2 ship
            # 26100 files), the 22621 family in range by the first update that shipped it. fetch_modules.ps1 labels it.
            $wvs = @($j[$sha]['windowsVersions'].Keys)
            if (-not $wvs.Count) { continue }
            if (-not @($wvs | Where-Object { $_ -notin '11-22H2', '11-23H2' }).Count) { $b = 22621 }
            elseif (-not @($wvs | Where-Object { $_ -notin '11-24H2', '11-25H2', '11-26H2' }).Count) { $b = 26100 }
            else { continue }
            $dates = @(foreach ($wv in $wvs) { foreach ($kb in $j[$sha]['windowsVersions'][$wv].Keys) { $ui = $j[$sha]['windowsVersions'][$wv][$kb]['updateInfo']; if ($ui -and $ui.ContainsKey('releaseDate')) { $ui['releaseDate'] } } })
            if (-not $dates.Count -or ($b -eq 22621 -and ($dates | Sort-Object | Select-Object -First 1) -lt $Since22621)) { continue }
            $r = $null
        }
        if (-not $fi.ContainsKey('timestamp')) { ++$noKey; continue }
        if (-not $fi.ContainsKey('virtualSize') -and ($null -ne $r -or -not $fi.ContainsKey('size'))) { ++$noKey; continue }
        if ($null -eq $r) { ++$unversioned }
        $updates = [Collections.Generic.List[object]]::new()
        foreach ($wv in $j[$sha]['windowsVersions'].Keys) {
            foreach ($kb in $j[$sha]['windowsVersions'][$wv].Keys) {
                $ui = $j[$sha]['windowsVersions'][$wv][$kb]['updateInfo']
                $updates.Add([ordered]@{ windows = $wv; update = $kb
                        release = if ($ui -and $ui.ContainsKey('releaseVersion')) { $ui['releaseVersion'] } else { $null }
                        date = if ($ui -and $ui.ContainsKey('releaseDate')) { $ui['releaseDate'] } else { $null } })
            }
        }
        $all.Add([ordered]@{
                module = $name; version = $(if ($null -ne $r) { "10.0.$b.$r" } else { $null }); family = "$b"; revision = $r
                time_stamp = '0x{0:X8}' -f [uint32]$fi['timestamp']; image_size = $(if ($fi.ContainsKey('virtualSize')) { '0x{0:X8}' -f [uint32]$fi['virtualSize'] } else { $null })
                size = $fi['size']; sha256 = "$sha".ToUpperInvariant()
                first = (@($updates | Where-Object { $_.date } | ForEach-Object { $_.date }) | Sort-Object | Select-Object -First 1)
                updates = @($updates | Sort-Object { $_.date })
            })
        ++$kept
    }
    "{0,-15} {1,4} x64 builds in range{2}{3}" -f $name, $kept, $(if ($unversioned) { " ($unversioned with no version in Winbindex)" }), $(if ($noKey) { ", $noKey without a time stamp or image size (cannot be fetched)" })
}
# No image size: candidates from the same module and family with the same file size, and one page either side.
foreach ($x in @($all | Where-Object { -not $_.image_size })) {
    $same = @($all | Where-Object { $_.module -eq $x.module -and $_.family -eq $x.family -and $_.size -eq $x.size -and $_.image_size } | ForEach-Object { [Convert]::ToUInt32($_.image_size, 16) } | Sort-Object -Unique)
    $x['image_size_candidates'] = @(foreach ($v in $same) { foreach ($d in 0, 0x1000, -0x1000) { '0x{0:X8}' -f [uint32]($v + $d) } }) | Select-Object -Unique
    "{0} {1} (no image size in Winbindex): {2} candidates" -f $x.module, $x.time_stamp, @($x['image_size_candidates']).Count
}
# Builds with no version sort by their first update, after the versioned ones of their family.
$sorted = @($all | Sort-Object { $_.module }, { [int]$_.family }, { if ($null -ne $_.revision) { [int]$_.revision } else { [int]::MaxValue } }, { $_.first })
$sorted | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $Out -Encoding utf8
"written: $Out ($($sorted.Count) builds)"
