param([Parameter(Mandatory)][string]$OriginalProbe,[Parameter(Mandatory)][string]$OriginalRuntime,
    [Parameter(Mandatory)][string]$PendingProbe,[Parameter(Mandatory)][string]$PendingRuntime,
    [Parameter(Mandatory)][string]$CreditProbe,[Parameter(Mandatory)][string]$CreditRuntime)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$compare=Join-Path $root 'mods/liquid-glass-taskbar/runtime/compare-high-refresh.ps1'
$output=Join-Path $root ('out/verify/credit-compare-dry-'+[guid]::NewGuid().ToString('N'))
$argsForPlan=@{OriginalProbe=$OriginalProbe;OriginalRuntime=$OriginalRuntime;PendingProbe=$CreditProbe;
    PendingRuntime=$CreditRuntime;OutputDirectory=$output;Cap=240;CandidatePolicy='credit';CreditShadow=$true;FullPacingReplay=$true;MessageWait=$true}
$checks=0
$plan=(& $compare @argsForPlan) | ConvertFrom-Json
if(($plan.order -join ',') -ne 'original,credit,credit,original' -or $plan.runs.Count -ne 4){throw 'Credit ABBA order wrong'};++$checks
foreach($index in 0..3){
    $credit=$index -in @(1,2);$r=$plan.runs[$index]
    if($r.plan.build.channel_version -ne $(if($credit){8}else{6}) -or $r.plan.credit_live -ne $credit -or
        !$r.plan.credit_shadow -or !$r.plan.full_pacing_replay -or !$r.plan.message_wait -or $r.plan.pending_high){throw 'Unequal observer or wrong live policy'};++$checks
}
foreach($key in @('CreditShadow','FullPacingReplay','MessageWait')){
    $bad=$argsForPlan.Clone();$bad[$key]=$false;$caught=$false
    try{& $compare @bad | Out-Null}catch{$caught=$true};if(!$caught){throw "Missing comparison requirement accepted: $key"};++$checks
}
$bad=$argsForPlan.Clone();$bad.CandidatePolicy='pending';$caught=$false
try{& $compare @bad | Out-Null}catch{$caught=$true};if(!$caught){throw 'Live credit build mislabeled pending'};++$checks
$pending=$argsForPlan.Clone();$pending.CandidatePolicy='pending';$pending.PendingProbe=$PendingProbe;$pending.PendingRuntime=$PendingRuntime
$plan=(& $compare @pending) | ConvertFrom-Json
if(($plan.order -join ',') -ne 'original,pending,pending,original' -or $plan.runs[1].plan.build.channel_version -ne 7 -or
    !$plan.runs[1].plan.pending_high -or $plan.runs[1].plan.credit_live){throw 'Pending comparison compatibility failed'};++$checks
if(Test-Path -LiteralPath $output){throw 'Dry comparison created output or started work'};++$checks
"PASS credit_comparison_plans checks=$checks native_connections=0 executed_runs=0"
