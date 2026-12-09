#Requires -Version 7
<#
Checks the pin tool against known pins (2026-12-04): reads the given module copies with pin_tool.ps1, and compares
each reading with
  - reference-2026-12-03.json (default): the pins written by hand and checked in both VMs on 2026-12-03, the fixed
    yardstick for the tool; or
  - with -Headers, the adapter's compiled-in pins (pins_dump.cpp, built from the adapter's own headers), to check that
    the generated table holds what the tool read.

Per module build that ships a pin:
  - identity: image size, checksum and SHA-256 equal;
  - every entry: the same RVA; the shipped bytes are the bytes the tool read there; for a hook, the shipped count of
    moved bytes is one the tool found safe (whole movable instructions, no branch into them);
  - every offset, vtable list (as a set) and route flag equal.
A shipped pin with no copy given is listed as not read. Exit code 1 on any difference.

  pwsh -File check-reference.ps1 [-Path <module files>] [-CacheOnly] [-Headers]
#>
[CmdletBinding()]
param(
    [string[]]$Path,
    [switch]$CacheOnly,
    [switch]$Headers,
    [string]$Compiler
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
. (Join-Path $repo 'tools/toolchain.ps1')
if (-not $Path) {
    # The copies the shipped pins were read from (out/, not tracked).
    $Path = @('out/m6/bin/6060/dwmcore.dll', 'out/m6/bin/6060/udwm.dll', 'out/m6/bin/6060/wuceffects.dll', 'out/m6/bin/6199/udwm.dll',
        'out/m6/24h2-26100/dwmcore.dll', 'out/m6/24h2-26100/udwm.dll', 'out/m6/24h2-26100/wuceffects.dll') | ForEach-Object { Join-Path $repo $_ }
}
$Path = @($Path | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

if ($Headers) {
    $Compiler = Resolve-LiquidGlassClang $Compiler
    $work = Join-Path $repo 'out\pins\work'
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $dump = Join-Path $work 'pins_dump.exe'
    & $Compiler --target=x86_64-w64-windows-gnu -std=c++23 -O1 -Wall -Wextra -Werror -static (Join-Path $PSScriptRoot 'pins_dump.cpp') -o $dump
    if ($LASTEXITCODE) { throw 'pins_dump build failed' }
    $shipped = & $dump | ConvertFrom-Json
    if ($LASTEXITCODE) { throw 'pins_dump failed' }
} else {
    $shipped = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'reference-2026-12-03.json') -Raw | ConvertFrom-Json
}

$toolArgs = @{ Path = $Path; PassThru = $true; OutDir = (Join-Path $repo 'out\pins\reference') }
if ($CacheOnly) { $toolArgs.CacheOnly = $true }
$readings = @(& (Join-Path $PSScriptRoot 'pin_tool.ps1') @toolArgs | Where-Object { $_ -isnot [string] })

$fail = 0; $seen = @{}
function Say-Diff([string]$what) { $script:fail++; "  DIFF $what" }

foreach ($r in $readings) {
    $ts = [Convert]::ToUInt32($r.time_stamp, 16)
    "$($r.module) $($r.version) ($($r.time_stamp))"
    if ($r.refused.Count) { Say-Diff "refused by the tool: $($r.refused -join '; ')"; continue }
    $size = [Convert]::ToUInt32($r.image_size, 16); $sum = [Convert]::ToUInt32($r.checksum, 16)

    $id = @($shipped.identities | Where-Object { $_.module -eq $r.module -and $_.time_stamp -eq $ts })
    $kind = $r.module -replace '\.dll$', ''
    $pin = @($shipped.$kind | Where-Object { $_.time_stamp -eq $ts })
    if (-not $id -and -not $pin) { "  no shipped pin (a new build)"; continue }
    $seen["$kind/$ts"] = $true
    if ($id) {
        # A build can ship as more than one file (a later release of the same code): the copy read must be one of them.
        foreach ($i in $id) { $seen["identity/$($i.module)/$ts"] = $true }
        $i = @($id | Where-Object sha256 -eq $r.sha256)
        if (-not $i) { Say-Diff "SHA-256 $($r.sha256) is none of the listed files ($((@($id | ForEach-Object sha256)) -join ', '))" }
        else {
            $i = $i[0]
            if ($i.image_size -ne $size -or ($i.checksum -ne 0 -and $i.checksum -ne $sum)) { Say-Diff 'image size or checksum' }
            if ($i.version -ne $r.version) { Say-Diff "version: listed $($i.version), read $($r.version)" }
        }
    }
    if ($kind -eq 'wuceffects' -and $pin -and ($pin[0].image_size -ne $size -or ($pin[0].checksum -ne 0 -and $pin[0].checksum -ne $sum))) { Say-Diff 'wuceffects image size or checksum' }
    if (-not $pin) { Say-Diff "an identity pin but no $kind entry pin"; continue }
    $p = $pin[0]; $n = 0

    foreach ($k in @($p.entries.PSObject.Properties | ForEach-Object Name)) {
        $s = $p.entries.$k
        if (-not $r.entries.Contains($k)) { Say-Diff "${k}: not read"; continue }
        $e = $r.entries[$k]
        if ($e.rva -ne $s.rva) { Say-Diff ("{0}: RVA shipped 0x{1:X}, read 0x{2:X}" -f $k, $s.rva, $e.rva); continue }
        if (-not $e.full.StartsWith($s.bytes)) { Say-Diff "${k}: shipped bytes $($s.bytes) are not the bytes read ($($e.full))"; continue }
        if ($e.kind -eq 'hook' -and $s.check -notin $e.valid) { Say-Diff "${k}: shipped hook length $($s.check), safe lengths $($e.valid -join ',')"; continue }
        ++$n
    }
    foreach ($k in @($p.offsets.PSObject.Properties | ForEach-Object Name)) {
        $s = $p.offsets.$k
        if (-not $r.offsets.Contains($k)) { Say-Diff "${k}: not read"; continue }
        $v = $r.offsets[$k]
        if ($k -eq 'effect_brush_vtables') {
            $a = (@($s) | Sort-Object) -join ','; $b = (@($v) | Sort-Object) -join ','
            if ($a -ne $b) { Say-Diff "${k}: shipped $a, read $b" } else { ++$n }
        } elseif ("$s" -ne "$v") { Say-Diff "${k}: shipped $s, read $v" } else { ++$n }
    }
    "  same: $n values"
}

foreach ($i in $shipped.identities) { if (-not $seen["identity/$($i.module)/$($i.time_stamp)"]) { "not read: $($i.module) $($i.version) (no copy given)" } }
foreach ($kind in 'dwmcore', 'udwm', 'wuceffects') {
    foreach ($p in $shipped.$kind) { if (-not $seen["$kind/$($p.time_stamp)"]) { "not read: $kind entry pin {0} (no copy given)" -f ('0x{0:X8}' -f $p.time_stamp) } }
}
if ($fail) { "FAIL: $fail differences"; exit 1 }
'PASS: every shipped pin read from its module agrees'
