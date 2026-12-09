# Observational witness: status and HWND geometry are not an atomic snapshot.
function New-LgRevealWitness {
    return @{Cycles=0;Hidden=$null;Armed=$false;Transition=$null}
}
function Add-LgRevealWitness {
    param([Parameter(Mandatory)][hashtable]$Witness,[Parameter(Mandatory)]$Sample)
    if($Sample.state -notin @(2,6)){throw "Unexpected auto-hide state $($Sample.state)"}
    if(!$Sample.auto_hide){throw 'Auto-hide changed outside review'}
    $time=[datetime]$Sample.utc
    if($Sample.state -eq 6 -and $Sample.bottom -gt $Sample.screen_bottom -and $Sample.capture_restored){
        $Witness.Transition=$null
        if($null -eq $Witness.Hidden){$Witness.Hidden=$Sample}
        elseif($Sample.presents -ne $Witness.Hidden.presents){throw 'Hidden output still advances'}
        elseif(($time-[datetime]$Witness.Hidden.utc).TotalMilliseconds -ge 500){$Witness.Armed=$true}
    } elseif($Sample.state -eq 2 -and $Sample.bottom -eq $Sample.screen_bottom){
        if($Witness.Armed -and $Sample.presents -le $Witness.Hidden.presents){
            if($Sample.presents -lt $Witness.Hidden.presents){throw 'Frame counter regressed'}
            if($null -eq $Witness.Transition){$Witness.Transition=$time}
            elseif(($time-$Witness.Transition).TotalMilliseconds -ge 1000){throw 'Expanded output did not resume frames'}
            return
        }
        $Witness.Transition=$null
        if($Witness.Armed -and $Sample.presents -gt $Witness.Hidden.presents){++$Witness.Cycles}
        $Witness.Hidden=$null;$Witness.Armed=$false
    } else {
        # Do not classify a single read straddling an animation as an output
        # failure. It is neither a hidden nor a resumed acceptance sample.
        if(!$Witness.Armed){$Witness.Hidden=$null}
        if($null -eq $Witness.Transition){$Witness.Transition=$time}
        elseif(($time-$Witness.Transition).TotalMilliseconds -ge 1000){throw 'Auto-hide transition did not settle within one second'}
    }
}
