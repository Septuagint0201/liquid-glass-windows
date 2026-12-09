# Offline, bounded owned-fixture report. Missing evidence never becomes a PASS.
. (Join-Path $PSScriptRoot 'credit_profile_report.ps1')
function ConvertFrom-LgPerformanceLog {
    param([Parameter(Mandatory)][string]$Text,[Parameter(Mandatory)][int]$ExitCode,[switch]$HighRefreshExperiment,[switch]$PendingHighRefreshExperiment,[switch]$Motion,[switch]$MessageWait,[switch]$FullPacingReplay,[switch]$CreditShadow,[switch]$CreditLiveExperiment,[switch]$CreditNativeExperiment)
    if($ExitCode -ne 0){throw "Probe failed with exit code $ExitCode"}
    $lines=@($Text -split '\r?\n')
    function Fields([string]$Line) {
        $result=@{}
        foreach($match in [regex]::Matches($Line,'(?:^|\s)([a-zA-Z0-9_]+)=([^\s]+)')){
            $key=$match.Groups[1].Value
            if($result.ContainsKey($key)){throw "Duplicate field: $key"}
            $result[$key]=$match.Groups[2].Value
        }
        return $result
    }
    function Number($Row,[string]$Key) {
        if(!$Row.ContainsKey($Key)){throw "Missing field: $Key"}
        $value=0.0
        if(![double]::TryParse($Row[$Key],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$value) -or
            [double]::IsNaN($value) -or [double]::IsInfinity($value) -or $value -lt 0){throw "Invalid numeric field: $Key"}
        return $value
    }
    function Counter($Row,[string]$Key) {
        $value=Number $Row $Key
        if($value -ne [math]::Floor($value) -or $value -gt 9007199254740991){throw "Invalid integer counter: $Key"}
        return $value
    }
    function One([string]$Prefix,[object[]]$Rows=$lines) {
        $found=@($Rows | Where-Object { $_.StartsWith($Prefix,[StringComparison]::Ordinal) })
        if($found.Count -ne 1){throw "Expected exactly one $Prefix record"}
        return Fields $found[0]
    }
    $pass=One 'PASS runtime_TAP '
    foreach($key in @('unsubscribed','initialize','advise','owner_termination','cleanup_before_disposition')){
        if((Number $pass $key) -ne 1){throw "Missing cleanup witness: $key"}
    }
    foreach($key in @('native_connections','debug_issues','abandoned','watcher_exit')){
        if((Number $pass $key) -ne 0){throw "Unexpected final state: $key"}
    }
    $workload=One 'performance_workload '
    if($MessageWait -and (!$Motion -or $workload['pump'] -ne 'message_wait')){throw 'Message-driven fixture not witnessed'}
    if(!$MessageWait -and $workload.ContainsKey('pump') -and $workload['pump'] -ne 'sleep_2ms'){throw 'Unexpected fixture pump'}
    if($workload.ContainsKey('high_refresh') -and (Number $workload 'high_refresh') -notin @(0,1)){throw 'Invalid high-refresh flag'}
    $isHigh=$workload.ContainsKey('high_refresh') -and (Number $workload 'high_refresh') -eq 1
    if($isHigh -ne [bool]$HighRefreshExperiment){throw 'Unexpected measurement experiment'}
    $isPending=$workload.ContainsKey('pending_high') -and (Number $workload 'pending_high') -eq 1
    if($workload.ContainsKey('pending_high') -and (Number $workload 'pending_high') -notin @(0,1)){throw 'Invalid pending flag'}
    if($isPending -ne [bool]$PendingHighRefreshExperiment -or ($isPending -and !$isHigh)){throw 'Unexpected pending experiment'}
    $isCredit=$workload.ContainsKey('credit_live') -and (Number $workload 'credit_live') -eq 1
    if($workload.ContainsKey('credit_live') -and (Number $workload 'credit_live') -notin @(0,1)){throw 'Invalid credit live flag'}
    if(($CreditLiveExperiment -and $CreditNativeExperiment) -or $isCredit -ne ([bool]$CreditLiveExperiment -or [bool]$CreditNativeExperiment) -or ($isCredit -and (!$isHigh -or $isPending -or !$CreditShadow -or !$FullPacingReplay -or !$Motion -or !$MessageWait))){throw 'Unexpected credit live experiment'}
    $retained=$isPending -or $isCredit
    # Preserve historical v5 evidence; new launchers isolate original v6 and pending v7.
    if($isHigh -and ((Number $workload 'channel_version') -notin @(5,6,7,8,9) -or (Number $workload 'dispatch_interval_ms') -ne 4 -or
        (((Number $workload 'channel_version') -eq 7) -ne $isPending) -or (((Number $workload 'channel_version') -in @(8,9)) -ne $isCredit) -or (((Number $workload 'channel_version') -eq 9) -ne [bool]$CreditNativeExperiment))){throw 'Unsupported high-refresh workload'}
    if($isHigh -and (Number $workload 'channel_version') -ge 6 -and (Number $workload 'rendering_event') -ne 1){throw 'Missing Rendering callback witness'}
    if($isHigh -and $workload.ContainsKey('rendering_event') -and (Number $workload 'rendering_event') -eq 1){
        $callbacks=One 'high_refresh_callbacks '
        if((Number $callbacks 'detached') -ne 1 -or (Number $callbacks 'rendering_events') -le 0 -or
            (Number $callbacks 'timer_events') -le 0){throw 'Rendering callback participation/cleanup unconfirmed'}
    }
    if(!$isHigh -and $workload.ContainsKey('channel_version') -and
        ((Number $workload 'channel_version') -notin @(4,10,11,12,13,14,15) -or (Number $workload 'dispatch_interval_ms') -ne $(if((Number $workload 'channel_version') -ge 10){4}else{8}))){throw 'Unsupported default workload'}
    $rates=if($HighRefreshExperiment -or ($workload.ContainsKey('channel_version') -and (Number $workload 'channel_version') -ge 10)){@(30,60,120,144,240)}else{@(30,60)}
    if((Number $workload 'surfaces') -ne 2 -or (Number $workload 'native_connections') -ne 0 -or
        (Number $workload 'requested_fps') -notin $rates){throw 'Unsupported workload'}
    foreach($key in @('width','height','roi_width','roi_height','monitor_width','monitor_height','dpi','blur_levels')){
        if((Number $workload $key) -le 0){throw "Empty workload dimension: $key"}
    }
    if((Number $workload 'roi_width') -ne (Number $workload 'width') -or
        (Number $workload 'roi_height') -ne ((Number $workload 'height')+(Number $workload 'padding_top')) -or
        (Number $workload 'padding_top') -gt 64 -or $workload['provider'] -ne 'wgc_monitor' -or
        $workload['content'] -ne $(if($Motion){'compositor_motion'}else{'static_fixture'})){throw 'Unexpected ROI or provider'}
    if($Motion){
        if(!$isHigh -or (Number $workload 'motion_period_ms') -ne 2000 -or $Text -match 'motion_cleanup_failed=1'){throw 'Invalid motion workload'}
        if($MessageWait){
            $environment=One 'motion_environment '
            if((Number $environment 'rtss_module_absent') -ne 1 -or (Number $environment 'checks') -lt 9){throw 'Motion environment not qualified'}
        }
        foreach($slot in 0,1){foreach($phase in @('before','after')){
            $witness=One "motion_witness slot=$slot phase=$phase "
            if((Number $witness 'verified') -ne 1 -or (Number $witness 'changed') -le 1000){throw 'Motion not witnessed'}
        }}
        $cleanup=One 'motion_cleanup '
        if((Number $cleanup 'surfaces') -ne 2 -or (Number $cleanup 'detached') -ne 1){throw 'Motion cleanup missing'}
    }
    $baseline=One 'performance_baseline '
    if((Number $baseline 'elapsed_seconds') -lt 10 -or (Number $baseline 'presents') -ne 0){throw 'Incomplete idle baseline'}
    $baselineCpu=Number $baseline 'cpu_single_core_percent'
    $intervals=@($lines | Where-Object { $_.StartsWith('performance_interval ') })
    if($intervals.Count -ne 6){throw 'Incomplete measurement intervals'}
    $seconds=0.0;$cpuWeighted=0.0;$frames=@(0.0,0.0);$samples=@()
    for($i=0;$i -lt 6;++$i){
        $row=Fields $intervals[$i]
        if((Number $row 'index') -ne $i){throw 'Missing or repeated interval'}
        $elapsed=Number $row 'elapsed_seconds';$cpu=Number $row 'cpu_single_core_percent'
        if($elapsed -lt 10){throw 'Short measurement interval'}
        $rates=@()
        foreach($slot in 0,1){
            $delta=Counter $row "slot${slot}_frames"
            if($delta -le 0){throw 'Slot did not progress'}
            $frames[$slot]+=$delta;$rates+=($delta/$elapsed)
        }
        $seconds+=$elapsed;$cpuWeighted+=$cpu*$elapsed
        $samples+=[pscustomobject]@{seconds=$elapsed;cpu_single_core_percent=$cpu;slot_fps=$rates}
    }
    # Only the snapshot after shutdown accounts for queries still pending at close.
    $markers=@(for($i=0;$i -lt $lines.Count;++$i){if($lines[$i] -eq 'profile_final=1'){$i}})
    if($markers.Count -ne 1){throw 'Missing or repeated final profile'}
    $final=@($lines | Select-Object -Skip ($markers[0]+1))
    $header=One 'profile_enabled=' $final
    if((Number $header 'profile_enabled') -ne 1 -or (Number $header 'warmup') -ne 60 -or
        (Number $header 'actual_scanout_included') -ne 0 -or $header['quantiles'] -ne 'upper_bounds'){throw 'Unsupported profile schema'}
    $names=@('poll_cpu','render_cpu','present_cpu','capture_age','submit_age','present_interval','gpu_crop','gpu_render_copy','poll_to_present')
    $slots=@();$ageQualified=$true
    foreach($slot in 0,1){
        $metrics=[ordered]@{}
        foreach($name in $names){
            $row=One "profile slot=$slot metric=$name " $final
            $metric=[ordered]@{}
            foreach($key in @('samples','p50_us','p95_us','p99_us','max_us','overflow','invalid','negative_max_us')){$metric[$key]=Number $row $key}
            if($metric.samples -le 1000 -or $metric.p50_us -gt $metric.p95_us -or $metric.p95_us -gt $metric.p99_us -or $metric.overflow -gt $metric.samples){throw "Invalid metric: $slot/$name"}
            if($name -in @('capture_age','submit_age')){
                if($metric.negative_max_us -gt 10000){throw 'Capture age exceeds provider tolerance'}
                if($metric.invalid -gt 0){$ageQualified=$false}
            }elseif($metric.invalid -ne 0){throw "Negative local duration: $name"}
            $metrics[$name]=[pscustomobject]$metric
        }
        if($metrics.capture_age.samples+$metrics.capture_age.invalid -ne $metrics.poll_cpu.samples -or
            $metrics.submit_age.samples+$metrics.submit_age.invalid -ne $metrics.poll_to_present.samples){throw 'Age population mismatch'}
        $age=One "profile_age slot=$slot " $final
        $slotAge=($metrics.capture_age.invalid -eq 0 -and $metrics.submit_age.invalid -eq 0)
        if((Number $age 'qualified') -ne [int]$slotAge){throw 'Age qualification mismatch'}
        $counts=One "profile_counts slot=$slot " $final
        $attempts=Counter $counts 'attempts';$presented=Counter $counts 'presented';$busy=Counter $counts 'busy'
        if($attempts -ne $presented+$busy -or (Counter $counts 'query_init_failed') -ne 0){throw 'Present/query accounting failed'}
        # Intervals cover only part of the final, unchanged surface generation.
        # Its final Present total includes warmup and post-measurement work, so
        # equality is not expected; interval deltas must never exceed it.
        if($frames[$slot] -gt $presented){throw 'Measured frame deltas exceed final presented count'}
        $gpu=[ordered]@{}
        foreach($phase in @('crop','render_copy')){
            $row=One "profile_gpu slot=$slot phase=$phase " $final
            $record=[ordered]@{}
            foreach($key in @('submitted','pending','valid','disjoint','failed','dropped')){$record[$key]=Number $row $key}
            if($record.submitted -ne $record.pending+$record.valid -or $record.disjoint -ne 0 -or $record.failed -ne 0 -or $record.dropped -ne 0){throw 'GPU query accounting failed'}
            $gpu[$phase]=[pscustomobject]$record
        }
        $slots+=[pscustomobject]@{slot=$slot;fps=$frames[$slot]/$seconds;metrics=[pscustomobject]$metrics;gpu=[pscustomobject]$gpu;age_qualified=$slotAge}
    }
    $schedule=$null;$scheduleSamples=@()
    if($isHigh -and (Number $workload 'channel_version') -ge 6){
        function Schedule([object[]]$Rows,[bool]$FinalSnapshot){
            $row=One 'profile_dispatch ' $Rows
            if($row.scope -ne 'session'){throw 'Unexpected callback scope'}
            $dispatch=[ordered]@{}
            foreach($key in @('rendering','timer','reentrant','detached')){
                $value=Number $row $key
                if($value -ne [math]::Floor($value)){throw 'Noninteger dispatch counter'}
                $dispatch[$key]=$value
            }
            if($dispatch.rendering -le 0 -or $dispatch.timer -le 0 -or $dispatch.detached -ne [int]$FinalSnapshot -or
                $dispatch.reentrant -gt $dispatch.rendering+$dispatch.timer){throw 'Callback accounting/cleanup failed'}
            $records=@()
            foreach($slot in 0,1){
                $row=One "profile_schedule slot=$slot " $Rows
                if($row.scope -ne 'generation'){throw 'Unexpected schedule scope'}
                $s=[ordered]@{}
                $keys=@('polls','fresh','warmup','fresh_warmup','no_fresh','paced','granted','poll_errors','dequeued','empty','epoch','repeat','old','gap_samples','gap_over_10ms','gap_over_20ms','gap_max_us','elapsed_us')
                if($retained){$keys+=@('fresh_grants','held_grants','duplicate_attempts')}
                foreach($key in $keys){
                    $value=Number $row $key
                    if($value -ne [math]::Floor($value)){throw 'Noninteger schedule counter'}
                    $s[$key]=$value
                }
                $counts=One "profile_counts slot=$slot " $Rows
                $freshGrants=if($retained){$s.fresh_grants}else{$s.granted}
                if($retained -and ($s.duplicate_attempts -ne 0 -or $s.granted -ne $s.fresh_grants+$s.held_grants -or
                    $s.granted -gt $s.fresh-$s.fresh_warmup)){throw 'Pending identity/accounting failed'}
                if($s.poll_errors -ne 0 -or $s.polls -le 0 -or $s.elapsed_us -le 0 -or
                    $s.polls -ne $s.warmup+$s.no_fresh+$s.paced+$s.granted -or
                    $s.fresh -ne $s.fresh_warmup+$s.paced+$freshGrants -or $s.fresh_warmup -gt 2 -or
                    $s.fresh_warmup -gt $s.warmup -or $s.dequeued -ne $s.fresh+$s.epoch+$s.repeat+$s.old -or
                    $s.granted -ne (Number $counts 'attempts') -or $s.empty -gt $s.polls -or
                    $s.gap_samples -ne $s.polls-1 -or $s.gap_over_20ms -gt $s.gap_over_10ms -or
                    $s.gap_over_10ms -gt $s.gap_samples -or
                    ($s.gap_over_10ms -gt 0 -and $s.gap_max_us -le 10000) -or
                    ($s.gap_over_20ms -gt 0 -and $s.gap_max_us -le 20000) -or
                    $s.polls -gt $dispatch.rendering+$dispatch.timer-$dispatch.reentrant){throw 'Schedule partition/accounting failed'}
                $records+=[pscustomobject]$s
            }
            return [pscustomobject]@{dispatch=[pscustomobject]$dispatch;slots=$records}
        }
        $schedule=Schedule $final $true
        $starts=@(for($i=0;$i -lt $markers[0];++$i){if($lines[$i].StartsWith('profile_elapsed_seconds=')){$i}})
        if($starts.Count -ne 6){throw 'Missing schedule snapshots'}
        for($i=0;$i -lt $starts.Count;++$i){
            $stamp=Fields $lines[$starts[$i]]
            if((Number $stamp 'profile_elapsed_seconds') -ne ($i+1)*10){throw 'Schedule snapshot order'}
            $end=if($i+1 -lt $starts.Count){$starts[$i+1]}else{$markers[0]}
            $snapshot=Schedule @($lines | Select-Object -Skip $starts[$i] -First ($end-$starts[$i])) $false
            $scheduleSamples+=$snapshot
        }
        # Snapshots are published at most once per second. Their own poll span,
        # not the outer ten-second observer interval, is the cadence denominator.
        $previous=$null
        foreach($snapshot in @($scheduleSamples)+@($schedule)){
            if($previous){
                foreach($key in @('rendering','timer','reentrant')){
                    if($snapshot.dispatch.$key -lt $previous.dispatch.$key){throw 'Callback counter went backwards'}
                }
                foreach($slot in 0,1){foreach($key in $snapshot.slots[$slot].PSObject.Properties.Name){
                    if($snapshot.slots[$slot].$key -lt $previous.slots[$slot].$key){throw 'Surface generation changed during measurement'}
                }}
                if(!$snapshot.dispatch.detached){foreach($slot in 0,1){
                    if($snapshot.slots[$slot].elapsed_us -le $previous.slots[$slot].elapsed_us -or
                        $snapshot.slots[$slot].polls -le $previous.slots[$slot].polls -or
                        $snapshot.slots[$slot].granted -le $previous.slots[$slot].granted){throw 'Schedule snapshot did not progress'}
                }}
            }
            $previous=$snapshot
        }
        if($schedule.dispatch.rendering -ne (Number $callbacks 'rendering_events') -or
            $schedule.dispatch.timer -ne (Number $callbacks 'timer_events')){throw 'Callback channel/log mismatch'}
    }
    if($CreditShadow -and !$FullPacingReplay){throw 'CreditShadow requires full replay validation'}
    $replay=$null
    $replayLines=@($lines | Where-Object { $_.StartsWith('pacing_replay ') })
    $hasFullReplay=@($replayLines | Where-Object { $_ -match '(?:^|\s)schema=2(?:\s|$)' }).Count -gt 0
    if($FullPacingReplay -and (!$isHigh -or !$hasFullReplay)){throw 'Full high-refresh replay evidence missing'}
    if($isHigh -and $hasFullReplay){
        $records=@(foreach($line in $replayLines){
            $row=Fields $line;$record=[ordered]@{}
            foreach($key in @('schema','ticks','dropped','actual','original','pending','recovered_without_fresh','original_mismatch','pending_mismatch',
                'unique_sequences','actual_unique','replaced_unattempted','tail_unattempted','duplicate_grants','invalid_identity')){
                $value=Number $row $key
                if($value -ne [math]::Floor($value)){throw 'Noninteger replay counter'}
                $record[$key]=$value
            }
            $policy=if($isPending){'pending'}else{'original'}
            if($record.schema -ne 2 -or $record.dropped -ne 0 -or $record.ticks -le 0 -or
                $record.duplicate_grants -ne 0 -or $record.invalid_identity -ne 0 -or
                $record.actual -ne $record.actual_unique -or (!$isCredit -and ($record.actual -ne $record[$policy] -or $record["${policy}_mismatch"] -ne 0)) -or
                $record.unique_sequences -ne $record.actual_unique+$record.replaced_unattempted+$record.tail_unattempted -or
                $record.tail_unattempted -gt 1 -or $record.unique_sequences -gt $record.ticks -or $record.original -gt $record.ticks -or
                $record.pending -gt $record.ticks -or $record.recovered_without_fresh -gt $record.pending){throw 'Full replay identity/accounting failed'}
            if($row.ContainsKey('credit_schema') -and !$CreditShadow){throw 'Credit shadow evidence requires explicit opt-in'}
            if($CreditShadow){
                foreach($key in @('credit_schema','credit_shadow_only','credit_grants','credit_held','credit_unique','credit_replaced','credit_tail',
                    'credit_candidate_only','credit_actual_only','credit_errors','credit_min_gap_100ns')){
                    $value=Number $row $key
                    if($value -ne [math]::Floor($value) -or $value -gt 9007199254740991){throw 'Invalid credit counter'}
                    $record[$key]=$value
                }
                if($record.credit_schema -ne 1 -or $record.credit_shadow_only -ne 1 -or $record.credit_errors -ne 0 -or
                    $record.credit_grants -ne $record.credit_unique -or
                    $record.credit_unique+$record.credit_replaced+$record.credit_tail -ne $record.unique_sequences -or
                    $record.credit_tail -gt 1 -or $record.credit_held -gt $record.credit_grants -or
                    $record.credit_candidate_only -gt $record.credit_grants -or $record.credit_actual_only -gt $record.actual -or
                    $record.credit_grants-$record.credit_candidate_only -ne $record.actual-$record.credit_actual_only -or
                    $record.credit_grants -gt $record.ticks -or
                    ($record.credit_grants -gt 1 -and $record.credit_min_gap_100ns -lt [math]::Ceiling(5000000/[double]$workload.requested_fps)) -or
                    ($record.credit_grants -le 1 -and $record.credit_min_gap_100ns -ne 0)){throw 'Credit shadow identity/budget accounting failed'}
            }
            if($isCredit -and ($record.actual -ne $record.credit_grants -or $record.credit_candidate_only -ne 0 -or $record.credit_actual_only -ne 0)){throw 'Live candidate diverged from audited shadow'}
            [pscustomobject]$record
        })
        if($records.Count -lt 2 -or !$schedule){throw 'Missing final generation replay'}
        # Both final surfaces close before profile_final. Match by complete
        # generation totals rather than assuming their destruction order.
        $unmatched=[Collections.Generic.List[object]]::new()
        foreach($record in @($records | Select-Object -Last 2)){$unmatched.Add($record)}
        $matched=@(foreach($slot in 0,1){
            $s=$schedule.slots[$slot];$match=-1
            for($i=0;$i -lt $unmatched.Count;++$i){$candidate=$unmatched[$i]
                if($candidate.ticks -eq $s.polls-$s.warmup -and $candidate.actual -eq $s.granted -and
                    $candidate.unique_sequences -eq $s.fresh-$s.fresh_warmup -and
                    (!$isPending -or $candidate.recovered_without_fresh -eq $s.held_grants) -and
                    (!$isCredit -or $candidate.credit_held -eq $s.held_grants)){
                    if($match -ge 0){foreach($key in $candidate.PSObject.Properties.Name){
                        if($candidate.$key -ne $unmatched[$match].$key){throw 'Ambiguous final replay slot identity'}
                    }}else{$match=$i}
                }
            }
            if($match -lt 0){throw 'Replay does not cover final schedule generation'}
            $value=$unmatched[$match];$unmatched.RemoveAt($match);$value
        })
        $replay=[pscustomobject]@{schema=2;coverage='FULL';generations=$records.Count;slots=$matched}
    }
    $creditProfile=$null
    if($CreditNativeExperiment){
        $creditProfile=ConvertFrom-LgCreditProfile -Text ($final -join "`n") -ExpectedSlots 2 -Cap ([int]$workload.requested_fps) -ExpectedGeneration 0
        if($creditProfile.slots[0].generation+$creditProfile.slots[1].generation -ne $replay.generations){throw 'Credit transport generation coverage differs from owned replay'}
        foreach($slot in 0,1){foreach($key in @('ticks','actual','unique_sequences','actual_unique','replaced_unattempted','tail_unattempted','duplicate_grants','invalid_identity',
            'credit_grants','credit_held','credit_unique','credit_replaced','credit_tail','credit_candidate_only','credit_actual_only','credit_errors','credit_min_gap_100ns')){
            if($creditProfile.slots[$slot].$key -ne $replay.slots[$slot].$key){throw 'Credit wire profile differs from owned replay'}
        }}
    }
    $activeCpu=$cpuWeighted/$seconds
    return [pscustomobject]@{
        schema=1;collection='PASS';performance_acceptance='OPEN';native_connections=0
        workload=[pscustomobject]$workload;seconds=$seconds;intervals=$samples;slots=$slots
        cpu_scope='whole_owned_fixture_one_logical_core';baseline_cpu_percent=$baselineCpu
        active_cpu_percent=$activeCpu;observed_cpu_difference=$activeCpu-$baselineCpu
        cpu_difference_is_runtime_attribution=$false;age_qualified=$ageQualified
        schedule=$schedule;schedule_samples=$scheduleSamples
        pacing_replay=$replay;credit_profile=$creditProfile;credit_native=[bool]$CreditNativeExperiment;credit_shadow_only=([bool]$CreditShadow -and !$isCredit);credit_live=$isCredit
        limitations=@('Two small owned surfaces; no native/high-refresh qualification',
            'GPU queries exclude WGC producer, Present and scanout; pending queries are not samples',
            'CPU includes fixture, capture and diagnostics; sequential baseline is observational')
    }
}
