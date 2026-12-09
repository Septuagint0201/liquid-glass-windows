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
function Note([string]$dest, $b, [string]$sha) {
    $script:fetched[$dest] = [pscustomobject]@{ path = $dest; module = $b.module; version = $b.version; time_stamp = $b.time_stamp
        image_size = $b.image_size; sha256_shipped = $b.sha256; sha256_fetched = $sha; resigned = $sha -ne $b.sha256 }
}
foreach ($b in $list) {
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
    Move-Item -LiteralPath $tmp -Destination $dest -Force
    Note $dest $b $sha
    ++$got; $bytes += (Get-Item -LiteralPath $dest).Length
    if ($sha -ne $b.sha256) { ++$resigned; "fetched $($b.module) $($b.version) $key (re-signed copy: SHA-256 $sha, shipped $($b.sha256))" }
    else { "fetched $($b.module) $($b.version) $key" }
}
@($fetched.Values | Sort-Object path) | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath $manifest -Encoding utf8
"done: $got fetched ({0:N0} MB, $resigned of them re-signed copies), $had already there, $bad failed or rejected" -f ($bytes / 1MB)
if ($bad) { exit 1 }
