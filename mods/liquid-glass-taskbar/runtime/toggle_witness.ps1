# Validate observed transitions, independently of command submission success.
function Assert-LgToggleWitness {
    param([string]$DisabledBefore,[string]$DisabledAfter,[string]$Running,[int]$Cycle,[ValidateRange(1,2)][int]$ExpectedSlots=1)
    $samples=@($DisabledBefore,$DisabledAfter,$Running)
    $frames=@()
    $slotSamples=[Collections.Generic.List[object]]::new()
    for($index=0;$index -lt 3;$index++){
        $match=[regex]::Match($samples[$index].Trim(),'\Astate=(\d+) ready=(\d+) presents=(\d+) cleanup=(\d+) unsubscribed=(\d+) error=(-?\d+) debug_issues=(\d+)(?: slot0_state=(\d+) slot0_presents=(\d+) slot1_state=(\d+) slot1_presents=(\d+))?\z')
        if(!$match.Success){throw "Toggle $Cycle has an invalid status witness"}
        $expected=if($index -lt 2){'0'}else{'2'}
        if($match.Groups[1].Value -ne $expected -or $match.Groups[2].Value -ne '1' -or
            $match.Groups[4].Value -ne '0' -or $match.Groups[5].Value -ne '0' -or
            $match.Groups[6].Value -ne '0' -or $match.Groups[7].Value -ne '0'){
            throw "Toggle $Cycle did not reach a healthy disabled/running state"
        }
        $frames+= [long]$match.Groups[3].Value
        if($ExpectedSlots -eq 2 -and !$match.Groups[8].Success){throw "Toggle $Cycle lacks per-display evidence"}
        if($match.Groups[8].Success){
            $values=@()
            for($slot=0;$slot -lt $ExpectedSlots;$slot++){
                if($match.Groups[8+2*$slot].Value -ne $expected){throw "Toggle $Cycle slot $slot is not healthy"}
                $values+= [long]$match.Groups[9+2*$slot].Value
            }
            $slotSamples.Add($values)
        }
    }
    if($frames[0] -ne $frames[1]){throw "Toggle $Cycle continued presenting while disabled"}
    if($frames[2] -le $frames[1]){throw "Toggle $Cycle did not resume presenting"}
    if($slotSamples.Count -and $slotSamples.Count -ne 3){throw "Toggle $Cycle mixes status versions"}
    if($slotSamples.Count -eq 3){
        for($slot=0;$slot -lt $ExpectedSlots;$slot++){
            if($slotSamples[0][$slot] -ne $slotSamples[1][$slot] -or $slotSamples[2][$slot] -le $slotSamples[1][$slot]){
                throw "Toggle $Cycle slot $slot failed pause/resume"
            }
        }
    }
    [pscustomobject]@{cycle=$Cycle;utc=[datetime]::UtcNow.ToString('o');
        disabled_before=$frames[0];disabled_after=$frames[1];running=$frames[2];slots=@($slotSamples.ToArray())}
}
