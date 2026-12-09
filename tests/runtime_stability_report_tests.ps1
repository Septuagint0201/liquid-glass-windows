$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/stability_report.ps1')
$script:checks=0
function Fixture([int]$Duration=600){
    @(for($second=5;$second -lt $Duration;$second+=5){
        [pscustomobject]@{schema=1;elapsed_seconds=[double]$second;state=2;ready=1;presents=60*$second;
            cleanup=0;unsubscribed=0;error=0;debug_issues=0;host_handles=100;
            host_private_bytes=100000;host_working_set_bytes=200000;host_cpu_seconds=$second/100;
            slot_states=@(2,1);slot_presents=@((60*$second),0)}
    })
}
function Report($Samples= (Fixture),$Seconds=600,$Elapsed=601,$Log='session_finished cleanup=1 unsubscribed=1 presents=36000 debug_issues=0 error=0'){
    Get-LgStabilityReport -Samples $Samples -RequestedSeconds $Seconds -ControllerElapsedSeconds $Elapsed -FinalLog $Log
}
function Reject([string]$Name,[scriptblock]$Action){
    $rejected=$false;try{& $Action | Out-Null}catch{$rejected=$true}
    if(!$rejected){throw "Did not reject: $Name"};$script:checks++
}
$report=Report
if($report.healthy_samples -ne 119 -or $report.observed_span_seconds -ne 590 -or $report.observed_fps -ne 60){throw 'Wrong measured coverage'};$script:checks++
# Full requested duration and its boundary tolerance must both be explicit.
$long=Get-LgStabilityReport -Samples (Fixture 14400) -RequestedSeconds 14400 -ControllerElapsedSeconds 14401 -FinalLog 'session_finished cleanup=1 unsubscribed=1 presents=864000 debug_issues=0 error=0'
if($long.requested_seconds -ne 14400 -or $long.observed_span_seconds -ne 14390){throw 'Four-hour coverage arithmetic'};$script:checks++
Reject 'early clean exit' {Report -Samples (Fixture 60) -Elapsed 61}
Reject 'late samples cannot hide early exit' {Report -Elapsed 590}
Reject 'timeout' {Report -Elapsed 621}
Reject 'NaN clock' {Report -Elapsed ([double]::NaN)}
Reject 'partial journal' {Report -Samples (Fixture 60)}
Reject 'late first observation' {Report -Samples @((Fixture) | Where-Object elapsed_seconds -ge 15)}
Reject 'early last observation' {Report -Samples @((Fixture) | Where-Object elapsed_seconds -lt 590)}
Reject 'gap' {Report -Samples @((Fixture) | Where-Object { $_.elapsed_seconds -notin @(100,105) })}
Reject 'duplicate timestamp' {$s=Fixture;$s[4].elapsed_seconds=$s[3].elapsed_seconds;Report $s}
Reject 'aggregate reset' {$s=Fixture;$s[4].presents=1;Report $s}
Reject 'aggregate exceeds slot witnesses' {$s=Fixture;foreach($row in $s){$row.presents*=100};Report $s -Log 'session_finished cleanup=1 unsubscribed=1 presents=3600000 debug_issues=0 error=0'}
Reject 'slots exceed clean final total' {$s=Fixture;foreach($row in $s){$row.slot_presents[0]+=36000};Report $s}
Reject 'slot stall' {$s=Fixture;$s[4].slot_presents[0]=$s[3].slot_presents[0];Report $s}
Reject 'slot missing' {$s=Fixture;$s[4].slot_states=@();Report $s}
Reject 'unexpected slot' {$s=Fixture;$s[4].slot_states[1]=2;Report $s}
Reject 'negative error' {$s=Fixture;$s[4].error=-1;Report $s}
Reject 'debug issue' {$s=Fixture;$s[4].debug_issues=1;Report $s}
Reject 'cleanup during rendering' {$s=Fixture;$s[4].cleanup=1;Report $s}
Reject 'unsubscribed while rendering' {$s=Fixture;$s[4].unsubscribed=1;Report $s}
Reject 'not ready' {$s=Fixture;$s[4].ready=0;Report $s}
Reject 'fault state' {$s=Fixture;$s[4].state=3;Report $s}
Reject 'bad schema' {$s=Fixture;$s[4].schema=2;Report $s}
Reject 'null numeric field' {$s=Fixture;$s[4].presents=$null;Report $s}
Reject 'boolean numeric field' {$s=Fixture;$s[4].presents=$true;Report $s}
Reject 'fractional counter' {$s=Fixture;$s[4].presents=1200.5;Report $s}
Reject 'unsafe integer' {$s=Fixture;$s[4].presents='9007199254740992';Report $s}
Reject 'CPU reset' {$s=Fixture;$s[4].host_cpu_seconds=0;Report $s}
Reject 'missing field' {$s=Fixture;$s[4].PSObject.Properties.Remove('host_handles');Report $s}
Reject 'missing acknowledgement' {Report -Log ''}
Reject 'duplicate acknowledgement' {Report -Log (("session_finished cleanup=1 unsubscribed=1 presents=36000 debug_issues=0 error=0`n")*2)}
Reject 'conflicting acknowledgement' {Report -Log "session_finished cleanup=1 unsubscribed=1 presents=36000 debug_issues=0 error=0`nsession_finished cleanup=0 unsubscribed=0 presents=36000 debug_issues=0 error=1"}
Reject 'final frame reset' {Report -Log 'session_finished cleanup=1 unsubscribed=1 presents=1 debug_issues=0 error=0'}
Reject 'unsafe final counter' {Report -Log 'session_finished cleanup=1 unsubscribed=1 presents=9007199254740992 debug_issues=0 error=0'}
# Atomic fields do not form an atomic snapshot: the later slot reads may be
# newer than the aggregate read. Preserve valid one-sided publication skew.
$s=Fixture;foreach($row in $s){$row.slot_presents[0]++}
if((Report $s).result -ne 'PASS'){throw 'Valid non-atomic status skew rejected'};$script:checks++
# A writer paused between slot/aggregate publication can let both read streams
# progress while the next aggregate still trails the prior slot observation.
$s=Fixture;$s[0].slot_presents[0]=302;$s[1].presents=301;$s[1].slot_presents[0]=303
if((Report $s).result -ne 'PASS'){throw 'Valid staggered publication across status reads rejected'};$script:checks++
$s=Fixture;foreach($row in $s){$row.slot_presents=@([string]$row.slot_presents[0],'0')}
if((Report $s).result -ne 'PASS'){throw 'Numeric text slot counters rejected'};$script:checks++
$s=Fixture;foreach($row in $s){$row.slot_states=@(2,2);$row.slot_presents=@($row.presents,($row.presents/2));$row.presents*=1.5}
$dual=Get-LgStabilityReport -Samples $s -RequestedSeconds 600 -ExpectedSlots 2 -ControllerElapsedSeconds 601 -FinalLog 'session_finished cleanup=1 unsubscribed=1 presents=54000 debug_issues=0 error=0'
if($dual.observed_fps -ne 90){throw 'Dual-slot accounting rejected or counted twice'};$script:checks++
$s=Fixture;$terminal=($s[-1]|ConvertTo-Json|ConvertFrom-Json);$terminal.state=4;$terminal.elapsed_seconds=600;$s+= $terminal
if((Report $s).healthy_samples -ne 119){throw 'Clean terminal suffix handling'};$script:checks++
Reject 'faulted terminal' {$terminal.error=1;Report $s};$terminal.error=0
Reject 'terminal followed by running sample' {Report ($s+@($s[-2]))}
Reject 'early terminal' {$s=Fixture;$s[4].state=4;Report $s}
# Admission failures must happen before any native preflight/evidence creation.
$launcher=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/run.ps1'
foreach($extra in @(@{},@{RequireSteadyProgress=$true;Seconds=30},@{RequireSteadyProgress=$true;ExerciseControls=$true})){
    $message='';try{& $launcher -RequireFullDuration @extra | Out-Null}catch{$message=$_.Exception.Message}
    if($message -notmatch 'Full-duration qualification requires'){throw "Wrong admission rejection: $message"};$script:checks++
}
"PASS stability report and admission: $script:checks checks"
