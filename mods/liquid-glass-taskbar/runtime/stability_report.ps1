# Drawing-only qualification; ordinary rendering validation remains unchanged.
function Assert-LgDrawingWitness {
    param($Current,$Previous,[bool]$Frozen,[switch]$Terminal)
    if(!$Current){throw 'Drawing witness missing'}
    foreach($key in @('mode','generations','ticks','grants','skips','renders','copies','present_attempts','present_successes','bootstrap_attempts','bootstrap_successes','attached','suppressed','closed')){
        [void](Get-LgStabilityNumber $Current $key -Integer)
    }
    if($Current.mode -ne [int]$Frozen -or $Current.generations -ne 1 -or $Current.bootstrap_attempts -ne 1 -or $Current.bootstrap_successes -ne 1){throw 'Drawing mode/generation/bootstrap mismatch'}
    if($Terminal){if($Current.attached -ne 0 -or $Current.suppressed -ne 0 -or $Current.closed -ne 1){throw 'Drawing terminal graph not retired'}}
    elseif($Current.attached -ne 1 -or $Current.suppressed -ne 1 -or $Current.closed -ne 0){throw 'Drawing graph unhealthy'}
    if($Frozen){
        foreach($key in @('renders','copies','present_attempts','present_successes')){if($Current.$key -ne 1){throw "Frozen drawing $key not exactly one"}}
        if($Current.skips -le 0 -or $Current.grants -ne $Current.skips+1){throw 'Frozen grants/skips mismatch'}
    }elseif($Current.skips -ne 0 -or $Current.present_successes -le 0){throw 'Reference drawing mismatch'}
    if($Previous){
        foreach($key in @('ticks','grants','skips','renders','copies','present_attempts','present_successes')){if($Current.$key -lt $Previous.$key){throw 'Drawing counter regressed'}}
        if(!$Terminal -and ($Current.ticks -le $Previous.ticks -or $Current.grants -le $Previous.grants)){throw 'Drawing pacer not progressing'}
        if(!$Terminal -and $Frozen -and ($Current.skips -le $Previous.skips -or ($Current.grants-$Previous.grants) -ne ($Current.skips-$Previous.skips))){throw 'Frozen skips must grow with grants'}
        if(!$Terminal -and !$Frozen -and $Current.present_successes -le $Previous.present_successes){throw 'Reference presents stalled'}
    }
}

# Offline qualification of a continuous, fixed-setting native review. Timestamps
# are Stopwatch seconds since controller launch; UTC is diagnostic context only.
function Get-LgStabilityNumber($Object,[string]$Name,[switch]$Integer) {
    $property=$Object.PSObject.Properties[$Name]
    if(!$property -or $null -eq $property.Value -or $property.Value -is [bool]){throw "Missing or invalid stability field: $Name"}
    $value=[Convert]::ToString($property.Value,[Globalization.CultureInfo]::InvariantCulture)
    $pattern=if($Integer){'\A[0-9]+\z'}else{'\A[0-9]+(?:\.[0-9]+)?\z'}
    if($value -notmatch $pattern){throw "Invalid stability number: $Name"}
    $number=[double]::Parse($value,[Globalization.CultureInfo]::InvariantCulture)
    if([double]::IsInfinity($number) -or $number -gt 9007199254740991){throw "Stability number out of range: $Name"}
    return $number
}

function Get-LgStabilityReport {
    param([Parameter(Mandatory)][object[]]$Samples,
        [ValidateRange(60,14400)][int]$RequestedSeconds,
        [ValidateRange(1,2)][int]$ExpectedSlots=1,
        [Parameter(Mandatory)][double]$ControllerElapsedSeconds,
        [Parameter(Mandatory)][string]$FinalLog,[switch]$DrawingAblation,[switch]$FreezeDrawing)
    if($FreezeDrawing -and !$DrawingAblation){throw 'Freeze stability requires drawing mode'}
    if([double]::IsNaN($ControllerElapsedSeconds) -or [double]::IsInfinity($ControllerElapsedSeconds) -or
       $ControllerElapsedSeconds -lt $RequestedSeconds-2 -or $ControllerElapsedSeconds -gt $RequestedSeconds+20){throw 'Controller duration outside qualification bounds'}
    if([regex]::Matches($FinalLog,'(?m)^session_finished ').Count -ne 1){throw 'Exactly one final acknowledgement required'}
    $final=[regex]::Match($FinalLog,'(?m)^session_finished cleanup=1 unsubscribed=1 presents=(\d+) debug_issues=0 error=0\s*$')
    if(!$final.Success){throw 'Clean final acknowledgement required for stability qualification'}
    $finalFrames=Get-LgStabilityNumber ([pscustomobject]@{presents=$final.Groups[1].Value}) 'presents' -Integer
    $healthy=[Collections.Generic.List[object]]::new();$previous=$null;$terminal=$false;$maxGap=0.0
    foreach($sample in $Samples){
        if((Get-LgStabilityNumber $sample 'schema' -Integer) -ne 1){throw 'Unknown stability sample schema'}
        $elapsed=Get-LgStabilityNumber $sample 'elapsed_seconds'
        $frames=Get-LgStabilityNumber $sample 'presents' -Integer
        $state=Get-LgStabilityNumber $sample 'state' -Integer
        $ready=Get-LgStabilityNumber $sample 'ready' -Integer
        $cleanup=Get-LgStabilityNumber $sample 'cleanup' -Integer
        $unsubscribed=Get-LgStabilityNumber $sample 'unsubscribed' -Integer
        if((Get-LgStabilityNumber $sample 'error' -Integer) -ne 0 -or (Get-LgStabilityNumber $sample 'debug_issues' -Integer) -ne 0){throw 'Faulted stability sample'}
        foreach($field in @('host_handles','host_private_bytes','host_working_set_bytes')){[void](Get-LgStabilityNumber $sample $field -Integer)}
        [void](Get-LgStabilityNumber $sample 'host_cpu_seconds')
        if($elapsed -gt $ControllerElapsedSeconds -or ($null -ne $previous -and $elapsed -le $previous.elapsed_seconds)){throw 'Invalid monotonic sample ordering'}
        if($terminal){throw 'Samples after terminal state'}
        if($state -in @(4,5)){
            if($elapsed -lt $RequestedSeconds-10 -or $cleanup -gt 1 -or $unsubscribed -gt 1 -or $ready -gt 1){throw 'Premature or malformed terminal sample'}
            if($null -ne $previous -and $frames -lt $previous.presents){throw 'Terminal frame counter reset'}
            if($finalFrames -lt $frames){throw 'Final frame counter regressed after terminal sample'}
            $terminal=$true;continue
        }
        if($DrawingAblation){Assert-LgDrawingWitness $sample.drawing $(if($previous){$previous.drawing}else{$null}) ([bool]$FreezeDrawing)}
        if($FreezeDrawing -and ($frames -ne 1 -or $finalFrames -ne 1)){throw 'Frozen aggregate presents not one'}
        if($state -ne 2 -or $ready -ne 1 -or $cleanup -ne 0 -or $unsubscribed -ne 0){throw 'Unhealthy rendering sample'}
        if(!$sample.PSObject.Properties['slot_states'] -or !$sample.PSObject.Properties['slot_presents'] -or
           @($sample.slot_states).Count -ne 2 -or @($sample.slot_presents).Count -ne 2){throw 'Missing slot witnesses'}
        $slotTotal=0.0
        for($slot=0;$slot -lt 2;$slot++){
            $item=[pscustomobject]@{state=$sample.slot_states[$slot];frames=$sample.slot_presents[$slot]}
            $slotState=Get-LgStabilityNumber $item 'state' -Integer
            $slotFrames=Get-LgStabilityNumber $item 'frames' -Integer
            $slotTotal+=$slotFrames
            if($slot -lt $ExpectedSlots){
                if($slotState -ne 2 -or $slotFrames -le 0 -or (!$FreezeDrawing -and $null -ne $previous -and $slotFrames -le $previous.slot_presents[$slot])){throw 'Slot progress missing or reset'}
            }elseif($slotState -ne 1 -or $slotFrames -ne 0){throw 'Unexpected active slot'}
        }
        # Runtime publishes cumulative slot counts before their aggregate; the
        # status client reads the aggregate before the slots. A torn observation
        # may therefore have newer slot counts, but never a larger aggregate.
        # Cleanup's stable final count must cover every observed slot count too.
        if($frames -gt $slotTotal -or $slotTotal -gt $finalFrames){throw 'Aggregate and slot frame accounting disagree'}
        if($null -ne $previous){
            $gap=$elapsed-$previous.elapsed_seconds;$maxGap=[Math]::Max($maxGap,$gap)
            if($gap -gt 10 -or (!$FreezeDrawing -and $frames -le $previous.presents) -or [double]$sample.host_cpu_seconds -lt [double]$previous.host_cpu_seconds){throw 'Observation gap or counter reset'}
        }
        $healthy.Add($sample);$previous=$sample
    }
    if($healthy.Count -lt 2){throw 'Insufficient stability samples'}
    $first=$healthy[0];$last=$healthy[$healthy.Count-1];$span=$last.elapsed_seconds-$first.elapsed_seconds
    if($first.elapsed_seconds -gt 10 -or $last.elapsed_seconds -lt $RequestedSeconds-10 -or $span -lt $RequestedSeconds-15){throw 'Requested observation duration not covered'}
    if($finalFrames -lt $last.presents){throw 'Final frame counter regressed'}
    return [pscustomobject]@{schema=1;result='PASS';requested_seconds=$RequestedSeconds;controller_elapsed_seconds=$ControllerElapsedSeconds;
        healthy_samples=$healthy.Count;first_sample_seconds=$first.elapsed_seconds;last_sample_seconds=$last.elapsed_seconds;
        observed_span_seconds=$span;maximum_gap_seconds=$maxGap;coverage_allowance_seconds=15;
        observed_presents=$last.presents-$first.presents;observed_fps=($last.presents-$first.presents)/$span;
        final_presents=[long]$finalFrames;expected_slots=$ExpectedSlots;cleanup_confirmed=$true;
        host_cpu_single_core_percent=100*($last.host_cpu_seconds-$first.host_cpu_seconds)/$span;
        host_private_bytes_delta=$last.host_private_bytes-$first.host_private_bytes;
        host_handles_delta=$last.host_handles-$first.host_handles;
        resource_scope='whole_explorer_observation_not_runtime_attribution';memory_acceptance=$false;
        drawing_ablation=[bool]$DrawingAblation;freeze_drawing=[bool]$FreezeDrawing;visual_review='UNCONFIRMED'}
}
