# Explicit process-boundary recovery, never a diagnostics reconnect or a consumer
# launcher. Prefixed OS boundaries are replaceable by the inert regression tests.
. (Join-Path $PSScriptRoot '../taskbar_shell.ps1')
. (Join-Path $PSScriptRoot 'connection-lease.ps1')
function Get-LgRestorationHost { Get-LgTaskbarShellProcess }
function Initialize-LgRestorationHostHandle($Process) { [void]$Process.Handle; $Process.Refresh() }
function Stop-LgRestorationHost($Process) { $Process.Kill(); if(!$Process.WaitForExit(10000)){throw 'Tested Explorer did not exit'} }
function Start-LgRestorationShell { Start-Process -FilePath (Join-Path $env:WINDIR 'explorer.exe') -WindowStyle Hidden }
function Get-LgRestorationClock { [Environment]::TickCount64 }
function Wait-LgRestorationStep { Start-Sleep -Milliseconds 200 }
function Test-LgRestorationMarker([string]$Identity) {
    Test-Path -LiteralPath (Join-Path ([IO.Path]::GetTempPath()) "LiquidGlassDiagnostics-$Identity.pending")
}
function Get-LgRestorationModules($Process) {
    $modules=@($Process.Modules)
    [pscustomobject]@{complete=($modules.Count -gt 0);names=@($modules | ForEach-Object ModuleName);paths=@($modules | ForEach-Object FileName)}
}
function Get-LgRestorationIdentity($Process) {
    if(!$Process -or $Process.Id -le 0 -or $Process.SessionId -lt 0 -or
        $Process.Responding -isnot [bool] -or $Process.HasExited -isnot [bool] -or $Process.HasExited){throw 'Host identity is unavailable or exited'}
    $start=([datetime]$Process.StartTime).ToUniversalTime()
    if($start -eq [datetime]::MinValue){throw 'Host birth time is unavailable'}
    [pscustomobject]@{pid=[int]$Process.Id;start=$start.ToString('o');session_id=[int]$Process.SessionId;responding=[bool]$Process.Responding}
}
function Get-LgRestorationKey($Identity) { "$($Identity.session_id)-$($Identity.pid)-$(([datetime]$Identity.start).ToUniversalTime().Ticks)" }
function Test-LgRestorationModulesReady($Inventory,[switch]$AllowProjectRuntime) {
    if(!$Inventory -or !$Inventory.PSObject.Properties['complete'] -or $Inventory.complete -isnot [bool] -or !$Inventory.complete){return $false}
    if(!$Inventory.PSObject.Properties['names'] -or !$Inventory.PSObject.Properties['paths'] -or
        !@($Inventory.names).Count -or @($Inventory.names).Count -ne @($Inventory.paths).Count){return $false}
    for($index=0;$index -lt @($Inventory.names).Count;$index++){
        $name=$Inventory.names[$index];$path=$Inventory.paths[$index]
        if($name -isnot [string] -or [string]::IsNullOrWhiteSpace($name) -or $path -isnot [string] -or
            ![IO.Path]::IsPathFullyQualified($path) -or [IO.Path]::GetFileName($path) -ine $name){throw 'Malformed module inventory'}
        if($name -ieq 'ExplorerTAP.dll' -or $path -match 'Windhawk.*Mods'){throw "Host contains an external diagnostics module: $name"}
        if(!$AllowProjectRuntime -and $name -match '^(?:taskbar_runtime|owned_runtime|diagnostics_probe|owned_diagnostics_.+)\.dll$'){
            throw "Fresh Explorer contains a project diagnostics module: $name"
        }
    }
    foreach($required in @('Taskbar.dll','Taskbar.View.dll','Windows.UI.Xaml.dll')){
        if(@($Inventory.names | Where-Object {$_ -ieq $required}).Count -ne 1){return $false}
    }
    return $true
}
function Confirm-LgConsumerRestorationTarget {
    param([Parameter(Mandatory)]$Restoration)
    if(!$Restoration.Lease -or $Restoration.result -ne 'READY_FOR_EXTERNAL_CONSUMER'){throw 'No retained restoration lease'}
    $current=Get-LgRestorationHost
    Initialize-LgRestorationHostHandle $current
    $identity=Get-LgRestorationIdentity $current
    if((Get-LgRestorationKey $identity) -ne (Get-LgRestorationKey $Restoration.fresh_host) -or !$identity.responding){throw 'Fresh restoration host changed or stopped responding'}
    if(Test-LgRestorationMarker (Get-LgRestorationKey $identity)){throw 'Fresh host has an unconfirmed project connection'}
    if(!(Test-LgRestorationModulesReady (Get-LgRestorationModules $current))){throw 'Fresh host module inventory is not ready'}
}
function Release-LgConsumerRestoration {
    param([Parameter(Mandatory)]$Restoration)
    if($Restoration.Lease){Exit-LgDiagnosticsConnection $Restoration.Lease;$Restoration.Lease=$null}
}
function Invoke-LgConsumerRestoration {
    param([Parameter(Mandatory)][int]$TestedHostId,
        [Parameter(Mandatory)][datetime]$TestedHostStart,
        [Parameter(Mandatory)][int]$TestedSessionId,
        [Parameter(Mandatory)][bool]$ControllerExited,
        [Parameter(Mandatory)][string]$FinalLog,
        [Parameter(Mandatory)][string]$JournalPath,
        [switch]$AllowExplorerRestart,[ValidateRange(5,60)][int]$TimeoutSeconds=45)
    if(!$AllowExplorerRestart){throw 'Explicit AllowExplorerRestart is required for process-boundary recovery'}
    if(!$ControllerExited){throw 'The exact project controller must have exited'}
    if($TestedHostId -le 0 -or $TestedSessionId -lt 0 -or $TestedHostStart -eq [datetime]::MinValue){throw 'Complete tested host identity is required'}
    if([regex]::Matches($FinalLog,'(?m)^session_finished ').Count -ne 1 -or
        $FinalLog -notmatch '(?m)^session_finished cleanup=1 unsubscribed=1 presents=\d+ debug_issues=0 error=0\s*$'){
        throw 'Verified clean project cleanup and unsubscribe acknowledgement required'
    }
    if(![IO.Path]::IsPathFullyQualified($JournalPath) -or (Test-Path -LiteralPath $JournalPath)){throw 'Restoration journal must be a new absolute path'}
    $tested=[pscustomobject]@{pid=$TestedHostId;start=$TestedHostStart.ToUniversalTime().ToString('o');session_id=$TestedSessionId}
    $testedKey=Get-LgRestorationKey $tested
    if(Test-LgRestorationMarker $testedKey){throw 'Tested host has an unconfirmed project connection'}
    $begin=Get-LgRestorationClock
    function Journal([string]$Action,$Identity=$null,[string]$Detail='') {
        $record=[ordered]@{schema=1;utc=[datetime]::UtcNow.ToString('o');elapsed_ms=(Get-LgRestorationClock)-$begin;action=$Action;identity=$Identity;detail=$Detail}
        [IO.File]::AppendAllText($JournalPath,($record | ConvertTo-Json -Depth 4 -Compress)+[Environment]::NewLine,[Text.UTF8Encoding]::new($false))
    }
    Journal 'recovery_requested' $tested
    $oldLease=$null;$newLease=$null;$transferred=$false
    try {
        # Lock out our own controllers without creating or clearing any marker.
        $oldLease=Enter-LgDiagnosticsConnection $testedKey
        $old=Get-LgRestorationHost
        Initialize-LgRestorationHostHandle $old
        $pinned=Get-LgRestorationIdentity $old
        $confirmed=Get-LgRestorationIdentity (Get-LgRestorationHost)
        if((Get-LgRestorationKey $pinned) -ne $testedKey -or (Get-LgRestorationKey $confirmed) -ne $testedKey -or !$pinned.responding -or !$confirmed.responding){throw 'Tested taskbar host changed before retirement'}
        if(!(Test-LgRestorationModulesReady (Get-LgRestorationModules $old) -AllowProjectRuntime)){throw 'Tested host module inventory is incomplete'}
        if(Test-LgRestorationMarker $testedKey){throw 'Tested host acquired an unconfirmed connection before retirement'}
        Journal 'retiring_tested_host' $pinned
        Stop-LgRestorationHost $old
        if(!$old.HasExited){throw 'Pinned tested host survived retirement'}
        Journal 'tested_host_exited' $pinned
        $waitStart=Get-LgRestorationClock;$deadline=$waitStart+1000L*$TimeoutSeconds
        $candidateKey=$null;$spawned=$false
        do {
            $candidate=$null
            try{$candidate=Get-LgRestorationHost}catch{Journal 'waiting_for_taskbar' $null $_.Exception.Message}
            if(!$candidate){
                if(!$spawned -and (Get-LgRestorationClock)-$waitStart -ge 5000){
                    Journal 'starting_shell_once';Start-LgRestorationShell;$spawned=$true
                }
            }else{
                $identity=Get-LgRestorationIdentity $candidate;$key=Get-LgRestorationKey $identity
                if($key -eq $testedKey -or $identity.session_id -ne $TestedSessionId -or ([datetime]$identity.start).ToUniversalTime() -le $TestedHostStart.ToUniversalTime()){
                    throw 'Taskbar owner is not a fresh process in the tested session'
                }
                if($candidateKey -and $candidateKey -ne $key){throw 'Fresh taskbar host was unexpectedly replaced during recovery'}
                $candidateKey=$key
                if(Test-LgRestorationMarker $key){throw 'Fresh host has an unconfirmed project connection'}
                if($identity.responding){
                    $inventory=$null
                    try{$inventory=Get-LgRestorationModules $candidate}catch{Journal 'module_inventory_unavailable' $identity $_.Exception.Message}
                    if(Test-LgRestorationModulesReady $inventory){
                        $newLease=Enter-LgDiagnosticsConnection $key
                        $result=[pscustomobject]@{schema=1;result='READY_FOR_EXTERNAL_CONSUMER';mode='fresh_host_boundary';tested_host=$tested;
                            fresh_host=$identity;project_cleanup_confirmed=$true;tested_host_retired=$true;
                            same_host_restoration='UNSUPPORTED';native_reconnect_performed=$false;
                            external_owner_scope='known_modules_observed_not_atomic_exclusivity';Lease=$newLease}
                        Confirm-LgConsumerRestorationTarget $result
                        Journal 'fresh_host_ready' $identity
                        $transferred=$true;return $result
                    }
                    Journal 'waiting_for_complete_modules' $identity
                }
            }
            if((Get-LgRestorationClock) -ge $deadline){break}
            Wait-LgRestorationStep
        }while((Get-LgRestorationClock) -le $deadline)
        throw 'Fresh Explorer readiness timed out; no consumer or project connection was started'
    }catch{
        $failure=$_;try{Journal 'recovery_failed' $null $failure.Exception.Message}catch{};throw $failure
    }finally{
        if($newLease -and !$transferred){Exit-LgDiagnosticsConnection $newLease}
        if($oldLease){Exit-LgDiagnosticsConnection $oldLease}
    }
}
