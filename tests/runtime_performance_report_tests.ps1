$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/performance_report.ps1')
$rows=[Collections.Generic.List[string]]::new()
$rows.Add('performance_workload surfaces=2 width=480 height=270 roi_width=480 roi_height=334 padding_top=64 requested_fps=30 monitor_width=2560 monitor_height=1440 refresh_hz=240 dpi=120 ac_line_status=1 blur_levels=4 provider=wgc_monitor content=static_fixture debug_layer=1 native_connections=0')
$rows.Add('performance_baseline elapsed_seconds=10 cpu_single_core_percent=2 presents=0')
foreach($i in 0..5){$rows.Add("performance_interval index=$i elapsed_seconds=10 cpu_single_core_percent=4 slot0_frames=300 slot1_frames=290")}
# An old live snapshot must never substitute for the complete final snapshot.
$rows.Add('profile slot=0 metric=poll_cpu samples=999999 p50_us=999 p95_us=999 p99_us=999 max_us=999 overflow=0 invalid=0 negative_max_us=0')
$rows.Add('profile_final=1')
$rows.Add('profile_enabled=1 warmup=60 quantiles=upper_bounds actual_scanout_included=0')
foreach($slot in 0,1){
    $rows.Add("profile_age slot=$slot qualified=1 quantiles_nonnegative_only=1")
    foreach($name in @('poll_cpu','render_cpu','present_cpu','capture_age','submit_age','present_interval','gpu_crop','gpu_render_copy','poll_to_present')){
        $rows.Add("profile slot=$slot metric=$name samples=1800 p50_us=10 p95_us=20 p99_us=30 max_us=29 overflow=0 invalid=0 negative_max_us=0")
    }
    $rows.Add("profile_counts slot=$slot attempts=1860 presented=1860 busy=0 query_init_failed=0")
    foreach($phase in @('crop','render_copy')){$rows.Add("profile_gpu slot=$slot phase=$phase submitted=1862 pending=2 valid=1860 disjoint=0 failed=0 dropped=0")}
}
$rows.Add('PASS runtime_TAP unsubscribed=1 initialize=1 advise=1 owner_termination=1 cleanup_before_disposition=1 native_connections=0 debug_issues=0 abandoned=0 watcher_exit=0')
$valid=$rows -join "`n";$checks=0
function Reject([string]$Text,[int]$ExitCode=0,[switch]$HighRefreshExperiment,[switch]$PendingHighRefreshExperiment,[switch]$Motion,[switch]$MessageWait,[switch]$FullPacingReplay,[switch]$CreditShadow,[switch]$CreditLiveExperiment){
    $caught=$false
    try{ConvertFrom-LgPerformanceLog -Text $Text -ExitCode $ExitCode -HighRefreshExperiment:$HighRefreshExperiment -PendingHighRefreshExperiment:$PendingHighRefreshExperiment -Motion:$Motion -MessageWait:$MessageWait -FullPacingReplay:$FullPacingReplay -CreditShadow:$CreditShadow -CreditLiveExperiment:$CreditLiveExperiment | Out-Null}catch{$caught=$true}
    if(!$caught){throw 'Invalid evidence accepted'}
}
$result=ConvertFrom-LgPerformanceLog $valid 0
if($result.collection -ne 'PASS' -or $result.performance_acceptance -ne 'OPEN' -or !$result.age_qualified -or
    $result.slots[0].fps -ne 30 -or $result.slots[1].fps -ne 29 -or $result.observed_cpu_difference -ne 2 -or
    $result.slots[0].metrics.poll_cpu.p95_us -ne 20 -or $result.slots[0].gpu.crop.pending -ne 2){throw 'Valid report or conservative quantile/pending semantics lost'};++$checks
Reject $valid 1;++$checks
$high=$valid.Replace('requested_fps=30','requested_fps=240 high_refresh=1 channel_version=5 dispatch_interval_ms=4')
Reject $high;++$checks
Reject ($valid.Replace('requested_fps=30','requested_fps=30 high_refresh=2'));++$checks
Reject ($valid.Replace('requested_fps=30','requested_fps=30 high_refresh=0 channel_version=5 dispatch_interval_ms=4'));++$checks
$result=ConvertFrom-LgPerformanceLog $high 0 -HighRefreshExperiment
if($result.workload.requested_fps -ne '240' -or $result.slots[0].fps -ne 30 -or $result.performance_acceptance -ne 'OPEN'){throw 'Requested high cap was treated as achieved cadence'};++$checks
$event=$high.Replace('high_refresh=1','high_refresh=1 rendering_event=1')+"`nhigh_refresh_callbacks detached=1 rendering_events=100 timer_events=10"
$result=ConvertFrom-LgPerformanceLog $event 0 -HighRefreshExperiment
if($result.collection -ne 'PASS'){throw 'Valid event-driven fixture rejected'};++$checks
foreach($bad in @($event.Replace('detached=1','detached=0'),$event.Replace('rendering_events=100','rendering_events=0'),$event.Replace('timer_events=10','timer_events=0'),$high.Replace('high_refresh=1','high_refresh=1 rendering_event=1'))){Reject $bad 0 -HighRefreshExperiment;++$checks}
function DiagnosticRows([int]$Grants,[int]$Elapsed,[int]$Detached){
    "profile_dispatch scope=session rendering=10000 timer=1000 reentrant=0 detached=$Detached"
    foreach($slot in 0,1){
        "profile_schedule slot=$slot scope=generation polls=$($Grants+202) fresh=$($Grants+102) warmup=2 fresh_warmup=2 no_fresh=100 paced=100 granted=$Grants poll_errors=0 dequeued=$($Grants+102) empty=100 epoch=0 repeat=0 old=0 gap_samples=$($Grants+201) gap_over_10ms=3 gap_over_20ms=1 gap_max_us=21000 elapsed_us=$Elapsed"
    }
}
$snapshots=@(foreach($i in 1..6){
    "profile_elapsed_seconds=$($i*10)"
    foreach($slot in 0,1){"profile_counts slot=$slot attempts=$($i*310) presented=$($i*310) busy=0 query_init_failed=0"}
    DiagnosticRows ($i*310) ($i*10000000) 0
}) -join "`n"
$v6=$event.Replace('channel_version=5','channel_version=6').Replace('rendering_events=100 timer_events=10','rendering_events=10000 timer_events=1000').Replace('profile_final=1',($snapshots+"`nprofile_final=1"))+"`n"+((DiagnosticRows 1860 60000000 1)-join "`n")
$result=ConvertFrom-LgPerformanceLog $v6 0 -HighRefreshExperiment
if($result.schedule.slots[0].paced -ne 100 -or $result.schedule_samples.Count -ne 6 -or $result.schedule.dispatch.detached -ne 1){throw 'Missing v6 diagnostics'};++$checks
$v7=[regex]::Replace($v6.Replace('channel_version=6','channel_version=7 pending_high=1').Replace('no_fresh=100 paced=100','no_fresh=90 paced=110'),
    '(?m)^profile_schedule [^\r\n]+', {param($match)
        $grants=[int]([regex]::Match($match.Value,'\bgranted=(\d+)').Groups[1].Value)
        $match.Value+" fresh_grants=$($grants-10) held_grants=10 duplicate_attempts=0"
    })
$result=ConvertFrom-LgPerformanceLog $v7 0 -HighRefreshExperiment -PendingHighRefreshExperiment
if($result.schedule.slots[0].held_grants -ne 10){throw 'Held grants lost'};++$checks
$replayLine='pacing_replay schema=2 ticks=2060 dropped=0 actual=1860 original=1850 pending=1860 recovered_without_fresh=10 original_mismatch=20 pending_mismatch=0 unique_sequences=1960 actual_unique=1860 replaced_unattempted=100 tail_unattempted=0 duplicate_grants=0 invalid_identity=0'
$fullReplay=$v7.Replace('profile_final=1',"$replayLine`n$replayLine`nprofile_final=1")
$result=ConvertFrom-LgPerformanceLog $fullReplay 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay
if($result.pacing_replay.coverage -ne 'FULL' -or $result.pacing_replay.slots[1].replaced_unattempted -ne 100){throw 'Full replay missing'};++$checks
$ambiguous=$v7.Replace('profile_final=1',($replayLine+"`n"+$replayLine.Replace('original=1850','original=1849')+"`nprofile_final=1"))
Reject $ambiguous 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay;++$checks
$originalReplay=$v6.Replace('profile_final=1',($replayLine.Replace('original=1850','original=1860').Replace('original_mismatch=20','original_mismatch=0')+"`n"+$replayLine.Replace('original=1850','original=1860').Replace('original_mismatch=20','original_mismatch=0')+"`nprofile_final=1"))
$result=ConvertFrom-LgPerformanceLog $originalReplay 0 -HighRefreshExperiment -FullPacingReplay
if($result.pacing_replay.coverage -ne 'FULL'){throw 'Original full replay rejected'};++$checks
Reject $v7 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay;++$checks
foreach($bad in @(
    $fullReplay.Replace('ticks=2060','ticks=8192'),
    $fullReplay.Replace('dropped=0 actual=','dropped=1 actual='),
    $fullReplay.Replace('pending_mismatch=0','pending_mismatch=1'),
    $fullReplay.Replace('actual_unique=1860','actual_unique=1859'),
    $fullReplay.Replace('unique_sequences=1960','unique_sequences=1961'),
    $fullReplay.Replace('replaced_unattempted=100','replaced_unattempted=101'),
    $fullReplay.Replace('tail_unattempted=0','tail_unattempted=2'),
    $fullReplay.Replace('duplicate_grants=0','duplicate_grants=1'),
    $fullReplay.Replace('invalid_identity=0','invalid_identity=1'),
    $fullReplay.Replace('recovered_without_fresh=10','recovered_without_fresh=11'),
    $fullReplay.Replace('schema=2','schema=1'),
    $fullReplay.Replace("$replayLine`n$replayLine",$replayLine)
)){Reject $bad 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay;++$checks}
$creditFields=' credit_schema=1 credit_shadow_only=1 credit_grants=1900 credit_held=12 credit_unique=1900 credit_replaced=60 credit_tail=0 credit_candidate_only=50 credit_actual_only=10 credit_errors=0 credit_min_gap_100ns=20834'
$creditLog=$fullReplay.Replace($replayLine,$replayLine+$creditFields)
$result=ConvertFrom-LgPerformanceLog $creditLog 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay -CreditShadow
if(!$result.credit_shadow_only -or $result.pacing_replay.slots[0].credit_grants -ne 1900){throw 'Credit shadow report missing'};++$checks
Reject $creditLog 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay;++$checks
Reject $creditLog 0 -HighRefreshExperiment -PendingHighRefreshExperiment -CreditShadow;++$checks
foreach($bad in @(
    $fullReplay,
    $creditLog.Replace('credit_schema=1','credit_schema=2'),
    $creditLog.Replace('credit_shadow_only=1','credit_shadow_only=0'),
    $creditLog.Replace('credit_errors=0','credit_errors=1'),
    $creditLog.Replace('credit_unique=1900','credit_unique=1899'),
    $creditLog.Replace('credit_replaced=60','credit_replaced=61'),
    $creditLog.Replace('credit_tail=0','credit_tail=2'),
    $creditLog.Replace('credit_held=12','credit_held=1901'),
    $creditLog.Replace('credit_candidate_only=50','credit_candidate_only=51'),
    $creditLog.Replace('credit_actual_only=10','credit_actual_only=11'),
    $creditLog.Replace('credit_min_gap_100ns=20834','credit_min_gap_100ns=20833'),
    $creditLog.Replace('credit_min_gap_100ns=20834','credit_min_gap_100ns=NaN'),
    $creditLog.Replace('credit_errors=0','credit_errors=0.1'),
    $creditLog.Replace('credit_schema=1','credit_schema=1 credit_schema=1'),
    $creditLog.Replace('credit_held=12','credit_held=9007199254740992'),
    $creditLog.Replace('credit_grants=1900','credit_grants=-1'),
    $creditLog.Replace("$replayLine$creditFields`n$replayLine$creditFields","$replayLine$creditFields`n$replayLine"),
    $creditLog.Replace("$replayLine$creditFields`n$replayLine$creditFields",("$replayLine$creditFields`n$replayLine"+$creditFields.Replace('credit_held=12','credit_held=13')))
)){Reject $bad 0 -HighRefreshExperiment -PendingHighRefreshExperiment -FullPacingReplay -CreditShadow;++$checks}
Reject $v7 0 -HighRefreshExperiment;++$checks
Reject $v6 0 -HighRefreshExperiment -PendingHighRefreshExperiment;++$checks
foreach($bad in @($v7.Replace('duplicate_attempts=0','duplicate_attempts=1'),$v7.Replace('held_grants=10','held_grants=11'),$v7.Replace('fresh_grants=1850','fresh_grants=1851'),$v7.Replace('pending_high=1','pending_high=0'))){
    Reject $bad 0 -HighRefreshExperiment -PendingHighRefreshExperiment;++$checks
}
$motion=$v7.Replace('content=static_fixture','content=compositor_motion motion_period_ms=2000')
foreach($slot in 0,1){foreach($phase in @('before','after')){$motion+="`nmotion_witness slot=$slot phase=$phase changed=2000 verified=1"}}
$motion+="`nmotion_cleanup surfaces=2 detached=1"
$result=ConvertFrom-LgPerformanceLog $motion 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion
if($result.collection -ne 'PASS'){throw 'Motion fixture rejected'};++$checks
$eventMotion=$motion.Replace('motion_period_ms=2000','motion_period_ms=2000 pump=message_wait')+"`nmotion_environment rtss_module_absent=1 checks=10"
$result=ConvertFrom-LgPerformanceLog $eventMotion 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion -MessageWait
if($result.workload.pump -ne 'message_wait'){throw 'Pump metadata lost'};++$checks
Reject $eventMotion 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion;++$checks
Reject $motion 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion -MessageWait;++$checks
Reject ($eventMotion.Replace('pump=message_wait','pump=sleep_2ms')) 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion -MessageWait;++$checks
Reject ($eventMotion.Replace('checks=10','checks=8')) 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion -MessageWait;++$checks
Reject ($eventMotion.Replace('rtss_module_absent=1','rtss_module_absent=0')) 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion -MessageWait;++$checks
foreach($bad in @($motion.Replace('changed=2000','changed=0'),$motion.Replace('phase=after','phase=before'),$motion.Replace('motion_period_ms=2000','motion_period_ms=0'),$motion.Replace('motion_cleanup surfaces=2 detached=1','motion_cleanup surfaces=2 detached=0'),($motion+"`nmotion_cleanup_failed=1"))){
    Reject $bad 0 -HighRefreshExperiment -PendingHighRefreshExperiment -Motion;++$checks
}
foreach($bad in @(
    $v6.Replace('polls=2062','polls=2063'),
    $v6.Replace('fresh=1962','fresh=1963'),
    $v6.Replace('dequeued=1962','dequeued=1963'),
    $v6.Replace('fresh_warmup=2','fresh_warmup=3'),
    $v6.Replace('granted=1860','granted=1859'),
    $v6.Replace('poll_errors=0','poll_errors=1'),
    $v6.Replace('gap_over_20ms=1','gap_over_20ms=4'),
    $v6.Replace('gap_samples=2061','gap_samples=2062'),
    $v6.Replace('paced=100','paced=100.5'),
    $v6.Replace('elapsed_us=60000000','elapsed_us=0'),
    $v6.Replace('profile_elapsed_seconds=60','profile_elapsed_seconds=50'),
    $v6.Replace('rendering_events=10000','rendering_events=9999'),
    $v6.Replace('scope=generation','scope=session'),
    $v6.Replace('rendering_event=1','rendering_event=0'),
    $v6.Replace('rendering=10000','rendering=1'),
    $v6.Replace('profile_schedule slot=1','missing_schedule slot=1')
    $v6.Replace('elapsed_us=20000000','elapsed_us=10000000')
    $v6.Replace('gap_max_us=21000','gap_max_us=20000')
)){Reject $bad 0 -HighRefreshExperiment;++$checks}
foreach($bad in @(
    $valid.Replace('profile_final=1',''),
    $valid.Replace('profile_final=1',"profile_final=1`nprofile_final=1"),
    $valid.Replace('unsubscribed=1','unsubscribed=0'),
    $valid.Replace('native_connections=0','native_connections=1'),
    $valid.Replace('slot1_frames=290','slot1_frames=0'),
    $valid.Replace('slot0_frames=300','slot0_frames=30000'),
    $valid.Replace('slot0_frames=300','slot0_frames=9007199254740992'),
    $valid.Replace('attempts=1860 presented=1860','attempts=1860.5 presented=1860.5'),
    $valid.Replace('attempts=1860 presented=1860','attempts=9007199254740992 presented=9007199254740992'),
    $valid.Replace('attempts=1860 presented=1860 busy=0','attempts=1860 presented=0 busy=1860'),
    $valid.Replace('index=5','index=4'),
    $valid.Replace('cpu_single_core_percent=4','cpu_single_core_percent=NaN'),
    $valid.Replace('elapsed_seconds=10','elapsed_seconds=9'),
    $valid.Replace('query_init_failed=0','query_init_failed=1'),
    $valid.Replace('disjoint=0','disjoint=1'),
    $valid.Replace('pending=2','pending=3'),
    $valid.Replace('samples=1800','samples=1000'),
    $valid.Replace('p95_us=20','p95_us=40'),
    $valid.Replace('overflow=0','overflow=1801'),
    $valid.Replace('cpu_single_core_percent=4','cpu_single_core_percent=4 cpu_single_core_percent=5'),
    $valid.Replace('profile_enabled=1','profile_enabled=0'),
    $valid.Replace('roi_height=334','roi_height=270'),
    $valid.Replace('metric=poll_cpu samples=1800','metric=poll_cpu samples=1801')
)){Reject $bad;++$checks}
$boundary=$valid.Replace('attempts=1860 presented=1860','attempts=1800 presented=1800')
if((ConvertFrom-LgPerformanceLog $boundary 0).collection -ne 'PASS'){throw 'Complete interval coverage boundary rejected'};++$checks
$negative=$valid.Replace('metric=capture_age samples=1800 p50_us=10 p95_us=20 p99_us=30 max_us=29 overflow=0 invalid=0 negative_max_us=0',
    'metric=capture_age samples=1799 p50_us=10 p95_us=20 p99_us=30 max_us=29 overflow=0 invalid=1 negative_max_us=15').Replace('qualified=1','qualified=0')
$result=ConvertFrom-LgPerformanceLog $negative 0
if($result.age_qualified -or $result.collection -ne 'PASS'){throw 'Age anomaly hidden or wrongly promoted to complete collection failure'};++$checks
Reject ($negative.Replace('negative_max_us=15','negative_max_us=10001'));++$checks
Reject ($negative.Replace('qualified=0','qualified=1'));++$checks
$culture=[Globalization.CultureInfo]::CurrentCulture
try{
    [Globalization.CultureInfo]::CurrentCulture=[Globalization.CultureInfo]::GetCultureInfo('de-DE')
    $result=ConvertFrom-LgPerformanceLog ($valid.Replace('cpu_single_core_percent=4','cpu_single_core_percent=4.5')) 0
    if($result.active_cpu_percent -ne 4.5){throw 'Log parsing depends on locale'};++$checks
}finally{[Globalization.CultureInfo]::CurrentCulture=$culture}
"PASS runtime_performance_report checks=$checks native_connections=0"

$liveFields=$creditFields.Replace('credit_grants=1900','credit_grants=1860').Replace('credit_unique=1900','credit_unique=1860').Replace('credit_replaced=60','credit_replaced=100').Replace('credit_held=12','credit_held=10').Replace('credit_candidate_only=50','credit_candidate_only=0').Replace('credit_actual_only=10','credit_actual_only=0')
$live=$eventMotion.Replace('channel_version=7 pending_high=1','channel_version=8 pending_high=0 credit_live=1').Replace('profile_final=1',"$replayLine$liveFields`n$replayLine$liveFields`nprofile_final=1")
$liveArgs=@{HighRefreshExperiment=$true;Motion=$true;MessageWait=$true;FullPacingReplay=$true;CreditShadow=$true;CreditLiveExperiment=$true}
$r=ConvertFrom-LgPerformanceLog $live 0 @liveArgs
if(!$r.credit_live -or $r.credit_shadow_only -or $r.pacing_replay.slots[0].credit_grants -ne 1860){throw 'Live credit misclassified'};++$checks
foreach($key in $liveArgs.Keys){$badArgs=$liveArgs.Clone();$badArgs[$key]=$false;Reject $live 0 @badArgs;++$checks}
foreach($bad in @($live.Replace('credit_live=1','credit_live=0'),$live.Replace('credit_live=1','credit_live=2'),
    $live.Replace('channel_version=8','channel_version=7'),$live.Replace('credit_held=10','credit_held=11'),
    $live.Replace('credit_candidate_only=0','credit_candidate_only=1').Replace('credit_actual_only=0','credit_actual_only=1'),
    $live.Replace('credit_errors=0','credit_errors=1'),$live.Replace('credit_grants=1860','credit_grants=1859'))){Reject $bad 0 @liveArgs;++$checks}
Reject $live 0 @liveArgs -PendingHighRefreshExperiment;++$checks
"PASS runtime_performance_report_including_credit_live checks=$checks native_connections=0"
