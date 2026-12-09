$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$runtime=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
. (Join-Path $runtime 'refresh_policy.ps1')
. (Join-Path $runtime 'settings.ps1')
$checks=0
function Reject([scriptblock]$Action){$caught=$false;try{& $Action | Out-Null}catch{$caught=$true};if(!$caught){throw 'Invalid refresh configuration accepted'};$script:checks++}
$valid=@{FramesPerSecond=120;HighRefresh=$true;Seconds=60;Mode='review';Steady=$true;ExerciseControls=$false;DualDisplay=$false;AutoHide=$false}
foreach($fps in @(30,60,120,144,240)){$case=$valid.Clone();$case.FramesPerSecond=$fps;Assert-LgRefreshScope @case;++$checks}
foreach($override in @(@{HighRefresh=$false;FramesPerSecond=90},@{FramesPerSecond=241},@{FramesPerSecond=0},@{Seconds=29},@{Seconds=121},@{Mode='owner-loss'},@{Steady=$false},@{ExerciseControls=$true},@{DualDisplay=$true},@{AutoHide=$true})){
    $case=$valid.Clone();foreach($key in $override.Keys){$case[$key]=$override[$key]};Reject {Assert-LgRefreshScope @case}
}
$high=[pscustomobject]@{high_refresh=$true;rendering_event=$true;profile=$true;channel_version=6;dispatch_interval_ms=4;latest_capture=$false;pending_frame=$false;dual_display=$false;auto_hide=$false}
Assert-LgRefreshBuild $high $true;++$checks
$pending=$high | ConvertTo-Json | ConvertFrom-Json; $pending.channel_version=7; $pending.pending_frame=$true
Assert-LgRefreshBuild $pending $true $true;++$checks
Reject {Assert-LgRefreshBuild $pending $true}
Reject {Assert-LgRefreshBuild $high $true $true}
Reject {Assert-LgRefreshBuild $pending $false $true}
$pendingScope=$valid.Clone();$pendingScope.PendingHigh=$true
Assert-LgRefreshScope @pendingScope;++$checks
$pendingScope.HighRefresh=$false;$pendingScope.FramesPerSecond=60
Reject {Assert-LgRefreshScope @pendingScope}
$old=$high | ConvertTo-Json | ConvertFrom-Json; $old.channel_version=5
Reject {Assert-LgRefreshBuild $old $true}
$legacy=[pscustomobject]@{channel_version=10}
Assert-LgRefreshBuild $legacy $false;++$checks
Reject {Assert-LgRefreshBuild ([pscustomobject]@{channel_version=4}) $false}
$default=@{FramesPerSecond=240;HighRefresh=$false;Seconds=600;Mode='review';Steady=$false;ExerciseControls=$true;DualDisplay=$false;AutoHide=$false}
foreach($fps in @(30,60,120,144,240)){$case=$default.Clone();$case.FramesPerSecond=$fps;Assert-LgRefreshScope @case;++$checks}
$case=$default.Clone();$case.FramesPerSecond=90;Reject {Assert-LgRefreshScope @case}
Reject {Assert-LgRefreshBuild $high $false}
Reject {Assert-LgRefreshBuild $legacy $true}
foreach($key in @('profile','latest_capture','pending_frame','dual_display','auto_hide','channel_version','dispatch_interval_ms','rendering_event')){
    $copy=$high | ConvertTo-Json | ConvertFrom-Json
    $copy.$key=if($key -eq 'channel_version'){4}elseif($key -eq 'dispatch_interval_ms'){8}else{!$copy.$key}
    Reject {Assert-LgRefreshBuild $copy $true}
}
# Production settings accept caps up to 240 and refuse anything else.
# Shadow admission must fail before output creation, shader work or compilation.
foreach($argsForBuild in @(@{CreditShadow=$true},
    @{CreditShadow=$true;Profile=$true;HighRefresh=$true},
    @{CreditShadow=$true;OwnedTest=$true;HighRefresh=$true},
    @{CreditShadow=$true;OwnedTest=$true;Profile=$true})){
    Reject {& (Join-Path $runtime 'build.ps1') @argsForBuild}
}
foreach($fps in @(120,144,240)){Assert-LgPreferences ([pscustomobject]@{schema=1;framesPerSecond=$fps;sessionSeconds=60});++$checks}
foreach($fps in @(90,165,300)){Reject {Assert-LgPreferences ([pscustomobject]@{schema=1;framesPerSecond=$fps;sessionSeconds=60})}}
# These actual launcher invocations must reject scope before even the read-only audit.
foreach($argsForRun in @(@{FramesPerSecond=90},@{FramesPerSecond=240;HighRefreshExperiment=$true;Seconds=121;RequireSteadyProgress=$true},@{FramesPerSecond=144;HighRefreshExperiment=$true;Seconds=60})){
    Reject {& (Join-Path $runtime 'run.ps1') @argsForRun}
}
"PASS runtime_refresh_policy checks=$checks native_connections=0"

$credit=$high | ConvertTo-Json | ConvertFrom-Json
$credit.channel_version=8
$credit | Add-Member -NotePropertyName credit_live -NotePropertyValue $true
$credit | Add-Member -NotePropertyName owned_only -NotePropertyValue $true
$credit | Add-Member -NotePropertyName credit_shadow_schema -NotePropertyValue 1
Assert-LgRefreshBuild $credit $true $false $true;++$checks
Reject {Assert-LgRefreshBuild $credit $true}
Reject {Assert-LgRefreshBuild $credit $false}
Reject {Assert-LgRefreshBuild $credit $true $true $true}
Reject {Assert-LgRefreshBuild $high $true $false $true}
foreach($key in @('OwnedTest','Profile','HighRefresh','CreditShadow')){
    $argsForBuild=@{OwnedTest=$true;Profile=$true;HighRefresh=$true;CreditShadow=$true;CreditLive=$true}
    $argsForBuild[$key]=$false;Reject {& (Join-Path $runtime 'build.ps1') @argsForBuild}
}
Reject {& (Join-Path $runtime 'build.ps1') -OwnedTest -Profile -HighRefresh -CreditShadow -CreditLive -PendingFrame}
"PASS runtime_refresh_policy_including_credit_live checks=$checks native_connections=0"

$native=$high | ConvertTo-Json | ConvertFrom-Json
$native.channel_version=9
foreach($pair in @(@('credit_native',$true),@('credit_live',$false),@('owned_only',$false),@('credit_shadow_schema',1),@('credit_profile_schema',1))){$native | Add-Member -NotePropertyName $pair[0] -NotePropertyValue $pair[1]}
Assert-LgRefreshBuild $native $true $false $false $true;++$checks
Reject {Assert-LgRefreshBuild $native $true}
Reject {Assert-LgRefreshBuild $native $true $false $true}
Reject {Assert-LgRefreshBuild $native $true $true $false $true}
Reject {Assert-LgRefreshBuild $credit $true $false $false $true}
foreach($key in @('credit_profile_schema','credit_shadow_schema','channel_version')){
    $bad=$native | ConvertTo-Json | ConvertFrom-Json;$bad.$key=0
    Reject {Assert-LgRefreshBuild $bad $true $false $false $true}
}
foreach($key in @('Profile','HighRefresh','CreditShadow')){
    $argsForBuild=@{Profile=$true;HighRefresh=$true;CreditShadow=$true;CreditNative=$true}
    $argsForBuild[$key]=$false;Reject {& (Join-Path $runtime 'build.ps1') @argsForBuild}
}
foreach($key in @('CreditLive','PendingFrame','LatestCapture','DualDisplay','AutoHide')){
    $argsForBuild=@{Profile=$true;HighRefresh=$true;CreditShadow=$true;CreditNative=$true};$argsForBuild[$key]=$true
    Reject {& (Join-Path $runtime 'build.ps1') @argsForBuild}
}
Reject {& (Join-Path $runtime 'run.ps1') -CreditNativeExperiment}
Reject {& (Join-Path $runtime 'run.ps1') -CreditNativeExperiment -HighRefreshExperiment -PendingHighRefreshExperiment}
"PASS runtime_refresh_policy_including_native_credit checks=$checks native_connections=0"
