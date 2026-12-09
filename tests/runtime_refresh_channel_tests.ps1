param([Parameter(Mandatory)][string]$DefaultDirectory,[Parameter(Mandatory)][string]$HighDirectory,[string]$LegacyHighDirectory,[string]$PendingHighDirectory,[string]$CreditLiveDirectory,[string]$CreditNativeDirectory)
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$evidence=Join-Path $root ('out/verify/refresh-channel-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($evidence) | Out-Null
$helpers=@((Join-Path $DefaultDirectory 'session_host.exe'),(Join-Path $HighDirectory 'session_host.exe'))
if($LegacyHighDirectory){$helpers+=(Join-Path $LegacyHighDirectory 'session_host.exe')}
if($PendingHighDirectory){$helpers+=(Join-Path $PendingHighDirectory 'session_host.exe')}
if($CreditLiveDirectory){$helpers+=(Join-Path $CreditLiveDirectory 'session_host.exe')}
if($CreditNativeDirectory){$helpers+=(Join-Path $CreditNativeDirectory 'session_host.exe')}
$checks=0;$owner=$null
try {
    foreach($index in 0..($helpers.Count-1)){
        $session=[guid]::NewGuid().ToString('D');$helper=$helpers[$index]
        $log=Join-Path $evidence "$index.log"
        $owner=Start-Process $helper -ArgumentList @('--owned-lease',$session,$PID,60) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError (Join-Path $evidence "$index.err")
        $until=[datetime]::UtcNow.AddSeconds(5)
        do{Start-Sleep -Milliseconds 50;$text=Get-Content $log -Raw}until($text -match 'session_created=1' -or $owner.HasExited -or [datetime]::UtcNow -gt $until)
        if($text -notmatch 'session_created=1'){throw 'Owned channel did not open'}
        foreach($fps in @(30,60,120,144,240,0,61,241)){
            $response=(& $helper --command $session fps $fps 2>&1) -join "`n"
            $expected=$fps -in @(30,60,120,144,240)
            if(($LASTEXITCODE -eq 0) -ne $expected -or ($expected -and $response -notmatch 'command_committed=1')){throw "Wrong command outcome $index/$fps"};++$checks
        }
        foreach($peer in 0..($helpers.Count-1)) { if($peer -eq $index){continue}
        foreach($action in @('status','fps')){
            $arguments=if($action -eq 'fps'){@('--command',$session,'fps',30)}else{@('--command',$session,'status')}
            $response=(& $helpers[$peer] @arguments 2>&1) -join "`n"
            if($LASTEXITCODE -eq 0 -or $response -notmatch 'session version mismatch'){throw 'Cross-build channel was accepted'};++$checks
        }}
        & $helper --command $session stop | Out-Null
        if($LASTEXITCODE -ne 0 -or !$owner.WaitForExit(5000)){throw 'Owned channel did not stop'};++$checks
        $owner.Dispose();$owner=$null
    }
    if($CreditLiveDirectory){
        $helper=Join-Path $CreditLiveDirectory 'session_host.exe'
        foreach($argsForNative in @(@('--preflight',"$PID"),@('--run',"$PID",'unused.dll','unused',60,'--exclusive-diagnostics-owner'))){
            $response=(& $helper @argsForNative 2>&1) -join "`n"
            if($LASTEXITCODE -eq 0 -or $response -notmatch 'owned-only; native entry refused before admission'){throw 'Candidate helper native boundary failed'};++$checks
        }
        $caught=$false
        try{& (Join-Path $root 'mods/liquid-glass-taskbar/runtime/run.ps1') -RuntimeDirectory $CreditLiveDirectory | Out-Null}catch{
            if($_.Exception.Message -notmatch 'owned-only; native launcher refused'){throw};$caught=$true
        }
        if(!$caught){throw 'Native launcher admitted candidate'};++$checks
        if(Test-Path (Join-Path $CreditLiveDirectory 'taskbar_runtime.dll')){throw 'Candidate artifact contains a native DLL'};++$checks
    }
    if($CreditNativeDirectory){
        $helper=Join-Path $CreditNativeDirectory 'session_host.exe'
        foreach($arguments in @(@('--preflight',"$PID"),@('--run',"$PID",'unused.dll','unused',60,'--exclusive-diagnostics-owner'))){
            $response=(& $helper @arguments 2>&1) -join "`n"
            if($LASTEXITCODE -eq 0 -or $response -notmatch 'explicit experiment before admission'){throw 'Native credit helper opt-in missing'};++$checks
        }
        $caught=$false
        try{& (Join-Path $root 'mods/liquid-glass-taskbar/runtime/run.ps1') -RuntimeDirectory $CreditNativeDirectory | Out-Null}catch{
            if($_.Exception.Message -notmatch 'explicit opt-in must agree before admission'){throw};$caught=$true
        }
        if(!$caught){throw 'Native credit launcher opt-in missing'};++$checks
    }
    "PASS runtime_refresh_channel checks=$checks native_connections=0 evidence=$evidence"
}finally{if($owner){if(!$owner.HasExited){$owner.Kill();$owner.WaitForExit()};$owner.Dispose()}}
