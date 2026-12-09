$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/host_continuity.ps1')
$start=[datetime]'2026-10-04T00:00:00Z';$script:checks=0
function Check($Observed){Assert-LgProcessContinuity -ExpectedId 123 -ExpectedStart $start -Observed $Observed}
function Reject([scriptblock]$Action){$failed=$false;try{& $Action}catch{$failed=$true};if(!$failed){throw 'Lost process continuity was accepted'};$script:checks++}
Check ([pscustomobject]@{Id=123;StartTime=$start;Responding=$true});$script:checks++
Check ([pscustomobject]@{Id=123;StartTime=$start.ToLocalTime();Responding=$true});$script:checks++
Reject {Check $null}
Reject {Check ([pscustomobject]@{Id=456;StartTime=$start;Responding=$true})}
Reject {Check ([pscustomobject]@{Id=123;StartTime=$start.AddSeconds(1);Responding=$true})}
Reject {Check ([pscustomobject]@{Id=123;StartTime=$start;Responding=$false})}
Reject {Check ([pscustomobject]@{Id=123;StartTime=$start;Responding='true'})}
Reject {Check ([pscustomobject]@{Id=123;Responding=$true})}
Reject {Check ([pscustomobject]@{Id=123;StartTime=$null;Responding=$true})}
# Simulate an apparently recovered/replaced shell after a previously valid one.
Reject {Check ([pscustomobject]@{Id=123;StartTime=$start;Responding=$true});Check ([pscustomobject]@{Id=124;StartTime=$start.AddSeconds(60);Responding=$true})}
"PASS runtime process continuity: $script:checks checks"
