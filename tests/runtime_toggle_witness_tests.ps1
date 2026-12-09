$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/toggle_witness.ps1')
$disabled='state=0 ready=1 presents=100 cleanup=0 unsubscribed=0 error=0 debug_issues=0'
$running='state=2 ready=1 presents=160 cleanup=0 unsubscribed=0 error=0 debug_issues=0'
$result=Assert-LgToggleWitness $disabled $disabled $running 1
if($result.disabled_before -ne 100 -or $result.disabled_after -ne 100 -or $result.running -ne 160){throw 'Valid transition rejected'}
$checks=1
foreach($case in @(
    @('command_committed=1',$disabled,$running),
    @($running,$disabled,$running),
    @($disabled,($disabled -replace 'presents=100','presents=101'),$running),
    @($disabled,$disabled,($running -replace 'presents=160','presents=100')),
    @($disabled,$disabled,($running -replace 'state=2','state=3')),
    @($disabled,$disabled,($running -replace 'ready=1','ready=0')),
    @($disabled,($disabled -replace 'cleanup=0','cleanup=1'),$running),
    @($disabled,$disabled,($running -replace 'unsubscribed=0','unsubscribed=1')),
    @($disabled,$disabled,($running -replace 'error=0','error=-1')),
    @($disabled,$disabled,($running -replace 'debug_issues=0','debug_issues=1')),
    @($disabled,$disabled,($running+"`n"+$running))
)){
    $rejected=$false
    try{Assert-LgToggleWitness $case[0] $case[1] $case[2] 1 | Out-Null}catch{$rejected=$true}
    if(!$rejected){throw "Invalid transition accepted: $case"}
    $checks++
}
$dualDisabled=$disabled+' slot0_state=0 slot0_presents=60 slot1_state=0 slot1_presents=40'
$dualRunning=$running+' slot0_state=2 slot0_presents=100 slot1_state=2 slot1_presents=60'
Assert-LgToggleWitness $dualDisabled $dualDisabled $dualRunning 1 2 | Out-Null
$checks++
foreach($case in @(
    @($disabled,$disabled,$running),
    @($dualDisabled,$dualDisabled,($dualRunning -replace 'slot1_state=2','slot1_state=3')),
    @($dualDisabled,$dualDisabled,($dualRunning -replace 'slot1_presents=60','slot1_presents=40')),
    @($dualDisabled,($dualDisabled -replace 'slot1_presents=40','slot1_presents=41'),$dualRunning),
    @($dualDisabled,$dualDisabled,($dualRunning -replace 'slot0_presents=100','slot0_presents=60')),
    @($dualDisabled,$disabled,$dualRunning)
)){
    $rejected=$false
    try{Assert-LgToggleWitness $case[0] $case[1] $case[2] 1 2 | Out-Null}catch{$rejected=$true}
    if(!$rejected){throw 'A dead peer or missing dual-display evidence was accepted'}
    $checks++
}
"PASS runtime_toggle_witness checks=$checks native_connections=0"
