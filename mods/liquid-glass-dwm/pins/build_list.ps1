#Requires -Version 7
<#
Lists the published x64 builds of the DWM adapter's modules (2026-12-04), from Winbindex's per-file lists
(https://winbindex.m417z.com/data/by_filename_compressed/<file>.json.gz, downloaded to out/pins/winbindex).
Keeps the two families the adapter supports: 10.0.22621.x from 6060 (23H2) and every 10.0.26100.x (24H2, 25H2, 26H2).
Writes out/pins/builds.json: per build its time stamp and image size (the symbol server's key), SHA-256, and the
Windows updates that shipped it.
#>
[CmdletBinding()]
param([string]$Lists, [string]$Out, [int]$Min22621 = 6060)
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
    $kept = 0; $noKey = 0
    foreach ($sha in $j.Keys) {
        $fi = $j[$sha]['fileInfo']
        if (-not $fi -or $fi['machineType'] -ne 34404 -or -not $fi.ContainsKey('version')) { continue }
        if ("$($fi['version'])" -notmatch '^10\.0\.(?<b>\d+)\.(?<r>\d+)') { continue }
        $b = [int]$Matches.b; $r = [int]$Matches.r
        if (-not (($b -eq 22621 -and $r -ge $Min22621) -or $b -eq 26100)) { continue }
        if (-not $fi.ContainsKey('timestamp') -or -not $fi.ContainsKey('virtualSize')) { ++$noKey; continue }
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
                module = $name; version = "10.0.$b.$r"; family = "$b"; revision = $r
                time_stamp = '0x{0:X8}' -f [uint32]$fi['timestamp']; image_size = '0x{0:X8}' -f [uint32]$fi['virtualSize']
                size = $fi['size']; sha256 = "$sha".ToUpperInvariant()
                first = (@($updates | Where-Object { $_.date } | ForEach-Object { $_.date }) | Sort-Object | Select-Object -First 1)
                updates = @($updates | Sort-Object { $_.date })
            })
        ++$kept
    }
    "{0,-15} {1,4} x64 builds in range{2}" -f $name, $kept, $(if ($noKey) { ", $noKey without a time stamp or image size (cannot be fetched)" })
}
$sorted = @($all | Sort-Object { $_.module }, { [int]$_.family }, { [int]$_.revision })
$sorted | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $Out -Encoding utf8
"written: $Out ($($sorted.Count) builds)"
