#Requires -Version 7
<#
Fetches the module files listed in out/pins/builds.json (build_list.ps1) from Microsoft's symbol server
(2026-12-04), into a symbol-store layout: out/pins/modules/<file>/<TIMESTAMP><imagesize>/<file>.
Each file is kept only if its PE time stamp and image size are the key it was fetched by. Its SHA-256 should be the
one Winbindex lists (the file Windows ships). Some of the server's copies were signed again later: the same code, a
different signature and PE checksum (seen on 2026-12-04 for 22621 files: 12 bytes differ, the checksum field and dates
in the signature). Those are kept and marked re-signed: their reading is good, but the pin takes the shipped file's
SHA-256 from Winbindex and cannot take the checksum from them. out/pins/fetched.json lists every file with both hashes.
Files already there are not fetched again. The files are only read afterwards (pin_tool.ps1), never run.
A build listed with no version (Winbindex knows only its key; build_list.ps1) is labelled with the OS build of the first
update that shipped it (Winbindex's release version, 22631.x for 23H2, in the family's number: 10.0.22621.x), which
keeps the family's builds in date order; the fetched file's own version resource must be of the family and is kept as
file_version (a re-signed copy can carry another product's label: 22621.1546 on July 2026's wuceffects.dll) (2026-12-18).
A build listed with no image size tries each candidate size build_list.ps1 gives, and keeps the first one the symbol
server has a file for whose key and length are the build's (its SHA-256 then tells whether it is a re-signed copy).
#>
[CmdletBinding()]
param([string]$Builds, [string]$Store, [string]$Module)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (-not $Builds) { $Builds = Join-Path $repo 'out\pins\builds.json' }
if (-not $Store) { $Store = Join-Path $repo 'out\pins\modules' }

function Read-Key([string]$file) {
    $b = [byte[]]::new(4096)
    $fs = [IO.File]::OpenRead($file); try { $null = $fs.Read($b, 0, $b.Length) } finally { $fs.Dispose() }
    if ($b[0] -ne 0x4D -or $b[1] -ne 0x5A) { return $null }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ($pe -lt 0 -or $pe + 0x60 -gt $b.Length -or [BitConverter]::ToUInt32($b, $pe) -ne 0x4550) { return $null }
    '{0:X8}{1:x}' -f [BitConverter]::ToUInt32($b, $pe + 8), [BitConverter]::ToUInt32($b, $pe + 24 + 56)
}

$list = @(Get-Content -LiteralPath $Builds -Raw | ConvertFrom-Json)
if ($Module) { $list = @($list | Where-Object module -eq $Module) }
$got = 0; $had = 0; $bad = 0; $resigned = 0; $bytes = 0
$manifest = Join-Path (Split-Path -Parent $Store) 'fetched.json'
$fetched = @{}
if (Test-Path -LiteralPath $manifest) { foreach ($f in @(Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json)) { $fetched[$f.path] = $f } }
# The version a fetched file says it is, for a build listed with none; refused (null) unless of the build's family.
function File-Version([string]$file, $b) {
    $v = [Diagnostics.FileVersionInfo]::GetVersionInfo($file)
    if ($v.FileMajorPart -ne 10 -or $v.FileMinorPart -ne 0 -or "$($v.FileBuildPart)" -ne "$($b.family)") { return $null }
    "10.0.$($v.FileBuildPart).$($v.FilePrivatePart)"
}
function Note([string]$dest, $b, [string]$sha) {
    $fileVer = File-Version $dest $b; $ver = $b.version
    if (-not $ver) { $first = @($b.updates | Where-Object { $_.release -and $_.date } | Sort-Object date)[0]; $ver = "10.0.$($b.family).$(($first.release -split '\.')[-1])" }
    $script:fetched[$dest] = [pscustomobject]@{ path = $dest; module = $b.module; version = $ver; file_version = $fileVer; time_stamp = $b.time_stamp
        image_size = $b.image_size; sha256_shipped = $b.sha256; sha256_fetched = $sha; resigned = $sha -ne $b.sha256 }
}
# A build with no image size: the candidate whose fetched file is Winbindex's own (by SHA-256) becomes its image size.
function Find-ImageSize($b) {
    foreach ($c in @($b.image_size_candidates)) {
        $key = '{0:X8}{1:x}' -f [Convert]::ToUInt32($b.time_stamp, 16), [Convert]::ToUInt32($c, 16)
        $dir = Join-Path $Store "$($b.module)\$key"; $dest = Join-Path $dir $b.module
        if ((Test-Path -LiteralPath $dest) -and (Read-Key $dest) -eq $key -and (Get-Item -LiteralPath $dest).Length -eq $b.size) { return $c }
        $tmp = Join-Path ([IO.Path]::GetTempPath()) ("lg-pin-" + [guid]::NewGuid().ToString('N'))
        try { Invoke-WebRequest -Uri "https://msdl.microsoft.com/download/symbols/$($b.module)/$key/$($b.module)" -OutFile $tmp -MaximumRedirection 5 -TimeoutSec 300 | Out-Null } catch { continue }
        $ok = (Read-Key $tmp) -eq $key -and (Get-Item -LiteralPath $tmp).Length -eq $b.size
        $same = $ok -and (Get-FileHash -Algorithm SHA256 -LiteralPath $tmp).Hash -eq $b.sha256
        Remove-Item -LiteralPath $tmp -ErrorAction SilentlyContinue
        if ($ok) { "image size found for $($b.module) $($b.time_stamp): $c ($(if ($same) { 'the fetched file is Winbindex''s' } else { 'its key and length; a re-signed copy' }))" | Out-Host; return $c }
    }
    $null
}
foreach ($b in $list) {
    if (-not $b.image_size) {
        $found = Find-ImageSize $b
        if (-not $found) { ++$bad; "FAILED  $($b.module) $($b.time_stamp): no image size candidate gave Winbindex's file"; continue }
        $b.image_size = $found
    }
    $key = '{0:X8}{1:x}' -f [Convert]::ToUInt32($b.time_stamp, 16), [Convert]::ToUInt32($b.image_size, 16)
    $dir = Join-Path $Store "$($b.module)\$key"; $dest = Join-Path $dir $b.module
    if ((Test-Path -LiteralPath $dest) -and (Read-Key $dest) -eq $key) {
        if (-not $fetched.ContainsKey($dest)) { Note $dest $b (Get-FileHash -Algorithm SHA256 -LiteralPath $dest).Hash }
        ++$had; continue
    }
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $tmp = "$dest.part"
    $url = "https://msdl.microsoft.com/download/symbols/$($b.module)/$key/$($b.module)"
    try {
        Invoke-WebRequest -Uri $url -OutFile $tmp -MaximumRedirection 5 -TimeoutSec 300 | Out-Null
    } catch {
        ++$bad; "FAILED  $($b.module) $($b.version) ${key}: $($_.Exception.Message)"
        Remove-Item -LiteralPath $tmp -ErrorAction SilentlyContinue; continue
    }
    $sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $tmp).Hash
    $k2 = Read-Key $tmp
    if ($k2 -ne $key -or (Get-Item -LiteralPath $tmp).Length -ne $b.size) {
        ++$bad; "REJECTED $($b.module) $($b.version) ${key}: key $k2, $((Get-Item -LiteralPath $tmp).Length) bytes (listed $($b.size))"
        Remove-Item -LiteralPath $tmp; continue
    }
    if (-not $b.version -and -not (File-Version $tmp $b)) {
        ++$bad; "REJECTED $($b.module) (no version listed) ${key}: its version resource is not of the $($b.family) family"
        Remove-Item -LiteralPath $tmp; continue
    }
    Move-Item -LiteralPath $tmp -Destination $dest -Force
    Note $dest $b $sha
    ++$got; $bytes += (Get-Item -LiteralPath $dest).Length
    $ver = $script:fetched[$dest].version; $label = if ($b.version) { $ver } else { "$ver (its first update's OS build; the file says $($script:fetched[$dest].file_version))" }
    if ($sha -ne $b.sha256) { ++$resigned; "fetched $($b.module) $label $key (re-signed copy: SHA-256 $sha, shipped $($b.sha256))" }
    else { "fetched $($b.module) $label $key" }
}
@($fetched.Values | Sort-Object path) | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath $manifest -Encoding utf8
"done: $got fetched ({0:N0} MB, $resigned of them re-signed copies), $had already there, $bad failed or rejected" -f ($bytes / 1MB)
if ($bad) { exit 1 }
