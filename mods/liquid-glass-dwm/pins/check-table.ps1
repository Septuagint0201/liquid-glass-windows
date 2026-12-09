#Requires -Version 7
<#
Checks the generated pin table (2026-12-04): builds pins_dump.cpp from the adapter's headers (pins_table.hpp) and
compares what the adapter will compile in with out/pins/table.json (read_all.ps1), build by build: every identity
(version, time stamp, image size, checksum, SHA-256), every entry (RVA, bytes, moved length), every offset, vftable
and route flag. Every build in the table must be compiled in, unless it was refused or its flag was not reviewed.
Exit code 1 on any difference.
#>
[CmdletBinding()]
param([string]$Table, [string]$Compiler)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
. (Join-Path $repo 'tools/toolchain.ps1')
$Compiler = Resolve-LiquidGlassClang $Compiler
if (-not $Table) { $Table = Join-Path $repo 'out\pins\table.json' }
$work = Join-Path $repo 'out\pins\work'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$dump = Join-Path $work 'pins_dump.exe'
& $Compiler --target=x86_64-w64-windows-gnu -std=c++23 -O1 -Wall -Wextra -Werror -static (Join-Path $PSScriptRoot 'pins_dump.cpp') -o $dump
if ($LASTEXITCODE) { throw 'pins_dump build failed' }
$c = & $dump | ConvertFrom-Json
$reviewed = @{}
$rf = Join-Path $PSScriptRoot 'reviewed.txt'
if (Test-Path -LiteralPath $rf) { foreach ($l in Get-Content -LiteralPath $rf) { if ($l -match '^\s*(\S+\.dll) (10\.0\.\d+\.\d+):') { $reviewed["$($Matches[1]) $($Matches[2])"] = $true } } }

$fail = 0; $builds = 0; $values = 0
function Diff([string]$what) { $script:fail++; "DIFF $what" }
function U32($v) { [Convert]::ToUInt32("$v".Replace('0x', ''), 16) }

foreach ($t in @(Get-Content -LiteralPath $Table -Raw | ConvertFrom-Json)) {
    $in = -not $t.refused.Count -and (-not $t.flags.Count -or $reviewed["$($t.module) $($t.version)"])
    $ts = U32 $t.time_stamp; $kind = $t.module -replace '\.dll$', ''
    $pin = @($c.$kind | Where-Object time_stamp -eq $ts)
    if (-not $in) { if ($pin) { Diff "$($t.module) $($t.version): compiled in, but refused or not reviewed" }; continue }
    if ($pin.Count -ne 1) { Diff "$($t.module) $($t.version): $($pin.Count) entry pins for its time stamp"; continue }
    ++$builds; $p = $pin[0]; $tag = "$($t.module) $($t.version)"
    if ($kind -ne 'wuceffects') {
        $ids = @($c.identities | Where-Object { $_.module -eq $t.module -and $_.time_stamp -eq $ts })
        if ($ids.Count -ne @($t.identities).Count) { Diff "${tag}: $($ids.Count) identities compiled, $(@($t.identities).Count) read" }
        foreach ($i in $t.identities) {
            $m = @($ids | Where-Object sha256 -eq $i.sha256)
            $sum = if ($i.checksum) { U32 $i.checksum } else { 0 }
            if (-not $m) { Diff "${tag}: identity $($i.sha256) not compiled in" }
            elseif ($m[0].version -ne $i.version -or $m[0].image_size -ne (U32 $t.image_size) -or $m[0].checksum -ne $sum) { Diff "${tag}: identity $($i.version) differs" }
            else { ++$values }
        }
    } elseif ($p.image_size -ne (U32 $t.image_size)) { Diff "${tag}: image size" }
    foreach ($k in @($p.entries.PSObject.Properties | ForEach-Object Name)) {
        $e = $p.entries.$k; $r = $t.entries.$k
        if ($e.rva -ne $r.rva -or $e.bytes -ne $r.bytes -or $e.check -ne $r.check) { Diff "${tag}: entry $k" } else { ++$values }
    }
    foreach ($k in @($p.offsets.PSObject.Properties | ForEach-Object Name)) {
        $a = $p.offsets.$k; $b = $t.offsets.$k
        if ($k -eq 'effect_brush_vtables') { $a = (@($a) | Sort-Object) -join ','; $b = (@($b) | Sort-Object) -join ',' }
        if ("$a" -ne "$b") { Diff "${tag}: $k compiled $a, read $b" } else { ++$values }
    }
}
$compiled = @($c.dwmcore).Count + @($c.udwm).Count + @($c.wuceffects).Count
if ($compiled -ne $builds) { Diff "$compiled entry pins compiled, $builds builds expected" }
if ($fail) { "FAIL: $fail differences"; exit 1 }
"PASS: $builds builds, $values values, the compiled table holds what the pin tool read"
