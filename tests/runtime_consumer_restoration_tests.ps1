$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime/consumer_restoration.ps1')
$evidence=Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../out/verify'))) ('consumer-restoration-'+[guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($evidence)
$script:checks=0
function Check([bool]$Value,[string]$Message){if(!$Value){throw $Message};$script:checks++}
function New-Case([string]$Name){
    $script:f=@{Old=[pscustomobject]@{Id=314;StartTime=[datetime]'2026-10-04T02:00:00Z';SessionId=1;Responding=$true;HasExited=$false};
        New=[pscustomobject]@{Id=315;StartTime=[datetime]'2026-10-04T02:01:00Z';SessionId=1;Responding=$true;HasExited=$false};
        Clock=0L;Stopped=$false;BeforeReads=0;AfterReads=0;OldMarker=$false;NewMarker=$false;
        BusyOld=$false;BusyNew=$false;ReplaceBefore=$false;ReplaceAfter=0;NoHost=$false;StopFails=$false;
        OldForeign=$false;FreshForeign='';FreshWindhawk=$false;OldWindhawk=$false;OldInventoryError=$false;
        InventoryErrors=0;Incomplete=0;JournalFault=$false;Malformed=$false;
        Actions=[Collections.Generic.List[string]]::new();Leases=[Collections.Generic.List[object]]::new();
        Journal=(Join-Path $evidence ($Name+'.jsonl'))}
    @{TestedHostId=314;TestedHostStart=$f.Old.StartTime;TestedSessionId=1;ControllerExited=$true;
        FinalLog='session_finished cleanup=1 unsubscribed=1 presents=3600 debug_issues=0 error=0';
        AllowExplorerRestart=$true;TimeoutSeconds=5;JournalPath=$f.Journal}
}
# Every OS and connection boundary is inert and records its order. No process,
# module inventory, mutex, diagnostics connection or desktop state is touched.
function Get-LgRestorationClock {$f.Clock}
function Wait-LgRestorationStep {$f.Clock+=1000}
function Get-LgRestorationHost {
    if(!$f.Stopped){
        $f.BeforeReads++;$f.Actions.Add('discover-old')
        if($f.ReplaceBefore -and $f.BeforeReads -gt 1){return $f.New};return $f.Old
    }
    $f.AfterReads++;$f.Actions.Add('discover-new')
    if($f.NoHost){throw 'fixture taskbar absent'}
    if($f.ReplaceAfter -and $f.AfterReads -ge $f.ReplaceAfter){$f.New.Id=316}
    return $f.New
}
function Initialize-LgRestorationHostHandle($Process){
    $f.Actions.Add("pin:$($Process.Id)")
    if($f.JournalFault -and $Process.Id -eq 314){
        [IO.File]::Delete($f.Journal);[void][IO.Directory]::CreateDirectory($f.Journal)
    }
}
function Stop-LgRestorationHost($Process){
    if(![object]::ReferenceEquals($Process,$f.Old)){throw 'Attempted to stop an unpinned/replacement process'}
    $f.Actions.Add("stop:$($Process.Id)");if($f.StopFails){throw 'fixture retire failure'}
    $Process.HasExited=$true;$f.Stopped=$true
}
function Start-LgRestorationShell {$f.Actions.Add('start-shell')}
function Test-LgRestorationMarker([string]$Identity){if($Identity -like '1-314-*'){$f.OldMarker}else{$f.NewMarker}}
function Get-LgRestorationModules($Process){
    $old=$Process.Id -eq 314
    if($old -and $f.OldInventoryError){throw 'fixture old module failure'}
    if(!$old -and $f.InventoryErrors -gt 0){$f.InventoryErrors--;throw 'fixture transient module failure'}
    if(!$old -and $f.Incomplete -gt 0){$f.Incomplete--;return [pscustomobject]@{complete=$false;names=@();paths=@()}}
    $names=@('Taskbar.dll','Taskbar.View.dll','Windows.UI.Xaml.dll')
    if($old){$names+='taskbar_runtime.dll'}
    if(($old -and $f.OldForeign)){$names+='ExplorerTAP.dll'}
    if(!$old -and $f.FreshForeign){$names+=$f.FreshForeign}
    $paths=@($names | ForEach-Object {Join-Path $env:WINDIR ('System32/'+$_)})
    if(($old -and $f.OldWindhawk) -or (!$old -and $f.FreshWindhawk)){$names+='foreign.dll';$paths+='C:/Windhawk/Engine/Mods/foreign.dll'}
    if($f.Malformed -and !$old){$paths[0]='relative/Taskbar.dll'}
    [pscustomobject]@{complete=$true;names=$names;paths=$paths}
}
function Enter-LgDiagnosticsConnection([string]$Identity){
    $old=$Identity -like '1-314-*';$f.Actions.Add("enter:$Identity")
    if(($old -and $f.BusyOld) -or (!$old -and $f.BusyNew)){throw 'fixture competing project lease'}
    $lease=[pscustomobject]@{Identity=$Identity;Released=$false;Begun=$false};$f.Leases.Add($lease);return $lease
}
function Exit-LgDiagnosticsConnection($Lease){
    if($Lease.Released){throw 'Double lease release'};$Lease.Released=$true;$f.Actions.Add("exit:$($Lease.Identity)")
}
function Reject($Arguments,[string]$Pattern,[bool]$MayRetire=$false){
    $caught='';try{Invoke-LgConsumerRestoration @Arguments | Out-Null}catch{$caught=$_.Exception.Message}
    Check ($caught -match $Pattern) "Wrong rejection: $caught (expected $Pattern)"
    if(!$MayRetire){Check (@($f.Actions | Where-Object {$_ -like 'stop:*'}).Count -eq 0) 'Rejected evidence retired a host'}
    Check (@($f.Leases | Where-Object {!$_.Released}).Count -eq 0) 'Failure leaked a connection lease'
}
$argsForRun=New-Case 'normal';$result=Invoke-LgConsumerRestoration @argsForRun
Check ($result.result -eq 'READY_FOR_EXTERNAL_CONSUMER' -and $result.mode -eq 'fresh_host_boundary' -and !$result.native_reconnect_performed) 'Recovery was mislabeled'
Check ($result.fresh_host.pid -eq 315 -and $result.same_host_restoration -eq 'UNSUPPORTED') 'Fresh identity or unsupported route lost'
Check (($f.Actions -join ',') -match 'discover-old,pin:314,discover-old,stop:314') 'Exact identity was not pinned/rechecked before retirement'
Check ($f.Leases.Count -eq 2 -and $f.Leases[0].Released -and !$f.Leases[1].Released) 'New lease did not transfer to caller'
Confirm-LgConsumerRestorationTarget $result
Release-LgConsumerRestoration $result;Release-LgConsumerRestoration $result
Check (@($f.Leases | Where-Object {!$_.Released}).Count -eq 0) 'Caller release leaked a lease'
Check ((Get-Content -LiteralPath $f.Journal | ForEach-Object {($_ | ConvertFrom-Json).action}) -contains 'fresh_host_ready') 'Identity action journal missing'

foreach($field in @('AllowExplorerRestart','ControllerExited')){
    $a=New-Case $field;$a[$field]=$false;Reject $a 'required|must have exited'
}
foreach($log in @('missing','session_finished cleanup=0 unsubscribed=1 presents=1 debug_issues=0 error=0',
    'session_finished cleanup=1 unsubscribed=0 presents=1 debug_issues=0 error=0',
    'session_finished cleanup=1 unsubscribed=1 presents=1 debug_issues=1 error=0',
    'session_finished cleanup=1 unsubscribed=1 presents=1 debug_issues=0 error=1',
    ("session_finished cleanup=1 unsubscribed=1 presents=1 debug_issues=0 error=0`n"*2))){
    $a=New-Case ('ack-'+$checks);$a.FinalLog=$log;Reject $a 'acknowledgement required'
}
foreach($field in @('OldMarker','BusyOld','ReplaceBefore','OldForeign','OldWindhawk','OldInventoryError','JournalFault')){
    $a=New-Case $field;$f[$field]=$true
    Reject $a 'unconfirmed|competing|changed|external diagnostics|module failure|denied'
}
$a=New-Case 'retire-failure';$f.StopFails=$true;Reject $a 'retire failure' $true
Check (@($f.Actions | Where-Object {$_ -eq 'start-shell'}).Count -eq 0) 'Retire failure started another shell'
foreach($name in @('taskbar_runtime.dll','owned_runtime.dll','diagnostics_probe.dll','owned_diagnostics_A.dll','ExplorerTAP.dll')){
    $a=New-Case $name;$f.FreshForeign=$name;Reject $a 'diagnostics module' $true
}
foreach($field in @('NewMarker','BusyNew','FreshWindhawk','Malformed')){
    $a=New-Case $field;$f[$field]=$true;Reject $a 'unconfirmed|competing|external diagnostics|Malformed' $true
}
$a=New-Case 'older-host';$f.New.StartTime=[datetime]'2026-10-04T01:00:00Z';Reject $a 'not a fresh process' $true
$a=New-Case 'different-session';$f.New.SessionId=2;Reject $a 'not a fresh process' $true
$a=New-Case 'replacement';$f.ReplaceAfter=2;$f.Incomplete=1;Reject $a 'unexpectedly replaced' $true
$a=New-Case 'post-return-replacement';$result=Invoke-LgConsumerRestoration @a;$f.New.Id=316
$caught='';try{Confirm-LgConsumerRestorationTarget $result}catch{$caught=$_.Exception.Message}finally{Release-LgConsumerRestoration $result}
Check ($caught -like '*changed*') 'Caller confirmation accepted replaced host'
Check (@($f.Leases | Where-Object {!$_.Released}).Count -eq 0) 'Caller failed to release after confirmation failure'
$a=New-Case 'transient-modules';$f.InventoryErrors=1;$f.Incomplete=1;$result=Invoke-LgConsumerRestoration @a
Check ($f.Clock -eq 2000 -and $result.fresh_host.pid -eq 315) 'Startup module readiness was not retried'
Release-LgConsumerRestoration $result
$a=New-Case 'module-timeout';$f.InventoryErrors=100;Reject $a 'timed out' $true
$a=New-Case 'taskbar-timeout';$f.NoHost=$true;Reject $a 'timed out' $true
Check (@($f.Actions | Where-Object {$_ -eq 'start-shell'}).Count -eq 1) 'Shell launch retry was not bounded to one'
Check ($f.Clock -le 5000) 'Readiness loop exceeded fake deadline'
"PASS consumer restoration: $checks checks native_connections=0 desktop_mutations=0 evidence=$evidence"
