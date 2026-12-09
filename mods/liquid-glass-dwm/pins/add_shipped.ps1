#Requires -Version 7
<#
Adds module files copied from a running Windows (a VM or this PC) to the pin store (2026-12-04), for an update the
Winbindex lists do not have yet: each file goes to out/pins/modules/<file>/<TIMESTAMP><imagesize>/<file>, as
fetch_modules.ps1 would put it, and into out/pins/fetched.json with its own version, time stamp, image size and
SHA-256 (a copy of the shipped file is the shipped file, so it is not marked re-signed). read_all.ps1 -Reuse then reads
only the new builds, and make_table.ps1 puts them in the table.
A file already in the store under its key must be the same bytes. Only udwm.dll, dwmcore.dll and wuceffects.dll of
10.0.22621.x or 10.0.26100.x are taken. The files are only read, never run.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string[]]$Path, [string]$Store)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $Store) { $Store = Join-Path $repo 'out\pins\modules' }
$manifest = Join-Path (Split-Path -Parent $Store) 'fetched.json'
$fetched = [ordered]@{}
if (Test-Path -LiteralPath $manifest) { foreach ($f in @(Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json)) { $fetched[$f.path] = $f } }

$paths = @($Path | ForEach-Object { $_ -split ',' } | Where-Object { $_ } | ForEach-Object { (Resolve-Path -LiteralPath $_).Path })
$added = 0
foreach ($p in $paths) {
    $name = [IO.Path]::GetFileName($p).ToLowerInvariant()
    if ($name -notin 'udwm.dll', 'dwmcore.dll', 'wuceffects.dll') { throw "${p}: not a module the adapter pins" }
    $b = [IO.File]::ReadAllBytes($p)
    if ($b[0] -ne 0x4D -or $b[1] -ne 0x5A) { throw "${p}: not a PE file" }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ([BitConverter]::ToUInt32($b, $pe) -ne 0x4550 -or [BitConverter]::ToUInt16($b, $pe + 4) -ne 0x8664) { throw "${p}: not an x64 PE file" }
    $ts = [BitConverter]::ToUInt32($b, $pe + 8); $size = [BitConverter]::ToUInt32($b, $pe + 24 + 56)
    $v = [Diagnostics.FileVersionInfo]::GetVersionInfo($p)
    $version = '{0}.{1}.{2}.{3}' -f $v.FileMajorPart, $v.FileMinorPart, $v.FileBuildPart, $v.FilePrivatePart
    if ($version -notmatch '^10\.0\.(22621|26100)\.\d+$') { throw "${p}: version $version is not one the pin tool reads" }
    $sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $p).Hash
    $key = '{0:X8}{1:x}' -f $ts, $size
    $dir = Join-Path $Store "$name\$key"; $dest = Join-Path $dir $name
    if (Test-Path -LiteralPath $dest) {
        $had = (Get-FileHash -Algorithm SHA256 -LiteralPath $dest).Hash
        if ($had -ne $sha) { throw "${p}: the store already holds other bytes under $name $key ($had)" }
    } else {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        Copy-Item -LiteralPath $p -Destination $dest
    }
    $fetched[$dest] = [pscustomobject]@{ path = $dest; module = $name; version = $version; time_stamp = '0x{0:X8}' -f $ts
        image_size = '0x{0:X8}' -f $size; sha256_shipped = $sha; sha256_fetched = $sha; resigned = $false }
    ++$added; "added $name $version $key $sha"
}
@($fetched.Values | Sort-Object path) | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath $manifest -Encoding utf8
"done: $added files in $manifest"
