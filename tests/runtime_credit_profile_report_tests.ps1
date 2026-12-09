$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/credit_profile_report.ps1')
$credit='schema=1 generation=1 closed=1 ticks=600 actual=360 unique_sequences=600 actual_unique=360 replaced_unattempted=240 tail_unattempted=0 duplicate_grants=0 invalid_identity=0 credit_grants=360 credit_held=0 credit_unique=360 credit_replaced=240 credit_tail=0 credit_candidate_only=0 credit_actual_only=0 credit_errors=0 credit_min_gap_100ns=50000'
$schedule='polls=603 fresh=602 warmup=3 fresh_warmup=2 no_fresh=0 paced=240 granted=360 poll_errors=0 fresh_grants=360 held_grants=0 duplicate_attempts=0'
$counts='attempts=360 presented=360 busy=0 query_init_failed=0'
$zeroCredit=[regex]::Replace($credit,'=\d+','=0');$zeroSchedule=[regex]::Replace($schedule,'=\d+','=0');$zeroCounts=[regex]::Replace($counts,'=\d+','=0')
$text="profile_enabled=1`nprofile_dispatch scope=session rendering=500 timer=103 reentrant=0 detached=1`nprofile_credit slot=0 scope=generation $credit`nprofile_credit slot=1 scope=generation $zeroCredit`nprofile_schedule slot=0 scope=generation $schedule`nprofile_schedule slot=1 scope=generation $zeroSchedule`nprofile_counts slot=0 $counts`nprofile_counts slot=1 $zeroCounts"
$checks=0
$r=ConvertFrom-LgCreditProfile $text -Cap 120
if($r.slots.Count -ne 1 -or $r.slots[0].actual -ne 360){throw 'Valid native snapshot rejected'};++$checks
function Reject([string]$value){$caught=$false;try{ConvertFrom-LgCreditProfile $value -Cap 120 | Out-Null}catch{$caught=$true};if(!$caught){throw 'Invalid snapshot accepted'};$script:checks++}
foreach($pair in @(@('schema=1','schema=2'),@('generation=1','generation=2'),@('closed=1','closed=0'),@('ticks=600','ticks=601'),
    @('actual=360','actual=359'),@('unique_sequences=600','unique_sequences=601'),@('actual_unique=360','actual_unique=359'),
    @('replaced_unattempted=240','replaced_unattempted=239'),@('tail_unattempted=0','tail_unattempted=2'),
    @('duplicate_grants=0','duplicate_grants=1'),@('invalid_identity=0','invalid_identity=1'),@('credit_grants=360','credit_grants=359'),
    @('credit_held=0','credit_held=1'),@('credit_unique=360','credit_unique=359'),@('credit_replaced=240','credit_replaced=239'),
    @('credit_tail=0','credit_tail=1'),@('credit_candidate_only=0','credit_candidate_only=1'),@('credit_actual_only=0','credit_actual_only=1'),
    @('credit_errors=0','credit_errors=1'),@('credit_min_gap_100ns=50000','credit_min_gap_100ns=41666'),
    @('detached=1','detached=0'),@('presented=360','presented=359'),@('poll_errors=0','poll_errors=1'),@('profile_enabled=1','profile_enabled=0'))){Reject $text.Replace($pair[0],$pair[1])}
foreach($value in @('-1','1.5','NaN','1e2','9223372036854775808')){Reject $text.Replace('ticks=600',"ticks=$value")}
Reject $text.Replace('credit_errors=0','credit_errors=0 credit_errors=0')
Reject $text.Replace('credit_errors=0','')
Reject ($text+"`nprofile_credit slot=0 scope=generation $credit")
Reject $text.Replace("profile_credit slot=1 scope=generation $zeroCredit","profile_credit slot=1 scope=generation $credit")
Reject $text.Replace("profile_counts slot=1 $zeroCounts","profile_counts slot=1 $counts")
$dual=$text.Replace("profile_credit slot=1 scope=generation $zeroCredit","profile_credit slot=1 scope=generation $credit").Replace("profile_schedule slot=1 scope=generation $zeroSchedule","profile_schedule slot=1 scope=generation $schedule").Replace("profile_counts slot=1 $zeroCounts","profile_counts slot=1 $counts")
$r=ConvertFrom-LgCreditProfile $dual -ExpectedSlots 2 -Cap 120
if($r.slots.Count -ne 2){throw 'Owned parity slots absent'};++$checks
"PASS credit_profile_report checks=$checks native_connections=0"