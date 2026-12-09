[CmdletBinding()]
param()
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/reveal_witness.ps1')
$epoch=[datetime]'2026-10-03T00:00:00Z';$checks=0
function Sample([int]$ms,[int]$state,[int]$frames,[int]$bottom,[bool]$restored=$true,[bool]$auto=$true){
    return [pscustomobject]@{utc=$epoch.AddMilliseconds($ms);state=$state;presents=$frames;bottom=$bottom;screen_bottom=1440;capture_restored=$restored;auto_hide=$auto}
}
function Reject([scriptblock]$Action){$caught=$false;try{& $Action}catch{$caught=$true};if(!$caught){throw 'Expected witness refusal'}}
$w=New-LgRevealWitness
Add-LgRevealWitness $w (Sample 0 2 10 1440 $false)
if($w.Cycles){throw 'Unwitnessed initial output counted'};++$checks
foreach($offset in @(0,2000)){
    # Status may precede the HWND animation sample. Then require stable hidden
    # frames and capture restoration before counting an expanded, advanced frame.
    Add-LgRevealWitness $w (Sample ($offset+100) 2 (10+$offset) 1448 $false)
    Add-LgRevealWitness $w (Sample ($offset+200) 6 (10+$offset) 1498)
    Add-LgRevealWitness $w (Sample ($offset+750) 6 (10+$offset) 1498)
    Add-LgRevealWitness $w (Sample ($offset+850) 6 (10+$offset) 1440)
    Add-LgRevealWitness $w (Sample ($offset+1000) 2 (10+$offset) 1440 $false)
    Add-LgRevealWitness $w (Sample ($offset+1200) 2 (11+$offset) 1440 $false)
}
if($w.Cycles -ne 2){throw 'Stable hide/reveal cycles not counted'};++$checks
$w=New-LgRevealWitness
Add-LgRevealWitness $w (Sample 0 2 10 1498 $false)
Reject {Add-LgRevealWitness $w (Sample 1000 2 20 1498 $false)};++$checks
$w=New-LgRevealWitness
Add-LgRevealWitness $w (Sample 0 6 10 1498)
Reject {Add-LgRevealWitness $w (Sample 600 6 11 1498)};++$checks
$w=New-LgRevealWitness
Add-LgRevealWitness $w (Sample 0 6 10 1498 $false)
Reject {Add-LgRevealWitness $w (Sample 1000 6 10 1498 $false)};++$checks
Reject {Add-LgRevealWitness (New-LgRevealWitness) (Sample 0 3 10 1440)};++$checks
Reject {Add-LgRevealWitness (New-LgRevealWitness) (Sample 0 6 10 1498 $true $false)};++$checks
$w=New-LgRevealWitness
Add-LgRevealWitness $w (Sample 0 6 10 1498)
Add-LgRevealWitness $w (Sample 100 6 10 1440)
Add-LgRevealWitness $w (Sample 200 2 11 1440 $false)
if($w.Cycles){throw 'Brief hide accepted without 500ms witness'};++$checks
$w=New-LgRevealWitness
Add-LgRevealWitness $w (Sample 0 6 10 1498)
Add-LgRevealWitness $w (Sample 500 6 10 1498)
Add-LgRevealWitness $w (Sample 600 2 10 1440 $false)
Reject {Add-LgRevealWitness $w (Sample 1600 2 10 1440 $false)};++$checks
"PASS runtime_reveal_witness checks=$checks native_connections=0"
