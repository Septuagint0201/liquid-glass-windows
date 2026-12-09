param([Parameter(Mandatory)][string]$LogPath)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/performance_report.ps1')
$text=[IO.File]::ReadAllText($LogPath)
$flags=@{HighRefreshExperiment=$true;CreditNativeExperiment=$true;CreditShadow=$true;FullPacingReplay=$true;Motion=$true;MessageWait=$true}
$r=ConvertFrom-LgPerformanceLog $text 0 @flags
if(!$r.credit_native -or !$r.credit_live -or $r.credit_profile.slots.Count -ne 2){throw 'Native wire parity evidence missing'}
$checks=1
function Reject([string]$value,$argsForReport=$flags){
    $caught=$false;try{ConvertFrom-LgPerformanceLog $value 0 @argsForReport|Out-Null}catch{$caught=$true}
    if(!$caught){throw 'Invalid wire parity accepted'};$script:checks++
}
$cut=$text.LastIndexOf('profile_final=1');if($cut -lt 0){throw 'No final snapshot'}
$head=$text.Substring(0,$cut);$tail=$text.Substring($cut)
foreach($mutation in @(
    [regex]::Replace($tail,'(?m)^profile_credit .*\r?\n',''),
    $tail.Replace('generation=7','generation=8'),
    $tail.Replace('closed=1','closed=0'),
    $tail.Replace('credit_errors=0','credit_errors=1'),
    $tail.Replace('credit_actual_only=0','credit_actual_only=1'),
    [regex]::Replace($tail,'credit_min_gap_100ns=\d+','credit_min_gap_100ns=1'))){Reject ($head+$mutation)}
$bad=$flags.Clone();$bad.CreditNativeExperiment=$false;$bad.CreditLiveExperiment=$true;Reject $text $bad
$bad=$flags.Clone();$bad.CreditLiveExperiment=$true;Reject $text $bad
Reject ($text.Replace('channel_version=9','channel_version=8'))
# A self-consistent wire generation still must match the separately reported actual replay.
$wire=[regex]::Match($tail,'(?m)^profile_credit slot=0 .*').Value
$mutated=[regex]::Replace($wire,'replaced_unattempted=(\d+)',{param($m)'replaced_unattempted='+([int]$m.Groups[1].Value+1)})
$mutated=[regex]::Replace($mutated,'credit_replaced=(\d+)',{param($m)'credit_replaced='+([int]$m.Groups[1].Value+1)})
$mutated=[regex]::Replace($mutated,'unique_sequences=(\d+)',{param($m)'unique_sequences='+([int]$m.Groups[1].Value+1)})
Reject ($head+$tail.Replace($wire,$mutated))
"PASS credit_wire_parity checks=$checks native_connections=0"