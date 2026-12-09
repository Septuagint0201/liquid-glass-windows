[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ProbePath,
    [Parameter(Mandatory)][string]$RuntimeDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [switch]$HighRefreshExperiment,
    [switch]$PendingHighRefreshExperiment,
    [switch]$Motion,
    [switch]$MessageWait,
    [switch]$FullPacingReplay,
    [switch]$CreditShadow,
    [switch]$CreditLiveExperiment,
    [switch]$CreditNativeExperiment,
    [ValidateSet(60,120,240)][int[]]$Caps=@(),
    [switch]$Run
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'performance_report.ps1')
. (Join-Path $PSScriptRoot 'refresh_policy.ps1')
foreach($path in @($ProbePath,$RuntimeDirectory,$OutputDirectory)){
    if(![IO.Path]::IsPathFullyQualified($path) -or $path.Contains('"')){throw 'Use absolute paths without quotes'}
}
$dll=Join-Path $RuntimeDirectory 'owned_runtime.dll';$hostExe=Join-Path $RuntimeDirectory 'session_host.exe'
$build=Get-Content -Raw -LiteralPath (Join-Path $RuntimeDirectory 'build.json') | ConvertFrom-Json
Assert-LgRefreshBuild -Build $build -HighRefresh ([bool]$HighRefreshExperiment) -PendingHigh ([bool]$PendingHighRefreshExperiment) -CreditLive ([bool]$CreditLiveExperiment) -CreditNative ([bool]$CreditNativeExperiment)
if(($CreditLiveExperiment -or $CreditNativeExperiment) -and (!$CreditShadow -or !$FullPacingReplay -or !$Motion -or !$MessageWait)){throw 'Credit live measurement requires shadow, full replay and message-driven motion'}
if(($Motion -or $Caps.Count) -and !$HighRefreshExperiment){throw 'Motion and explicit caps require HighRefreshExperiment'}
if($MessageWait -and !$Motion){throw 'MessageWait requires the isolated motion fixture'}
if($FullPacingReplay -and (!$HighRefreshExperiment -or !$build.PSObject.Properties['pacing_replay_schema'] -or $build.pacing_replay_schema -ne 2)){
    throw 'FullPacingReplay requires a new high-refresh owned build with replay schema 2'
}
if($CreditShadow -and (!$FullPacingReplay -or !$build.PSObject.Properties['credit_shadow_schema'] -or $build.credit_shadow_schema -ne 1)){throw 'CreditShadow requires FullPacingReplay and an explicit credit shadow build'}
if($build.PSObject.Properties['credit_shadow_schema'] -and $build.credit_shadow_schema -eq 1 -and !$CreditShadow){throw 'Credit shadow build requires explicit CreditShadow measurement'}
if($Caps.Count -gt 3 -or @($Caps | Select-Object -Unique).Count -ne $Caps.Count){throw 'Caps must be unique and bounded'}
if(!$build.profile -or $build.auto_hide -or $build.dual_display -or $build.latest_capture -or ([bool]$build.pending_frame -ne [bool]$PendingHighRefreshExperiment)){
    throw 'Requires an isolated default-policy owned Profile build'
}
$selectedCaps=if($Caps.Count){$Caps}elseif($HighRefreshExperiment){@(60,120,240)}else{@(30,60)}
$hashes=@($ProbePath,$dll,$hostExe | ForEach-Object {Get-FileHash -LiteralPath $_ -Algorithm SHA256 | Select-Object Path,Hash})
$plan=[ordered]@{scope='owned_windows_only';credit_native=[bool]$CreditNativeExperiment;credit_live=([bool]$CreditLiveExperiment -or [bool]$CreditNativeExperiment);credit_shadow=[bool]$CreditShadow;caps=$selectedCaps;motion=[bool]$Motion;message_wait=[bool]$MessageWait;full_pacing_replay=[bool]$FullPacingReplay;pending_high=[bool]$PendingHighRefreshExperiment;seconds_per_cap=60;disabled_baseline_seconds=10;native_connections=0;hashes=$hashes;build=$build}
if(!$Run){$plan | ConvertTo-Json -Depth 6;return}
if(Test-Path -LiteralPath $OutputDirectory){throw 'Use a fresh output directory to preserve prior evidence'}
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
$plan | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'plan.json')
$reports=@();$process=$null
try {
    foreach($cap in $selectedCaps){
        $log=Join-Path $OutputDirectory "$cap.log";$err=Join-Path $OutputDirectory "$cap.err"
        $mode=if($MessageWait){'--runtime-motion-event-performance-control'}elseif($Motion){'--runtime-motion-performance-control'}else{'--runtime-performance-control'}
        $process=Start-Process -FilePath $ProbePath -ArgumentList @($mode,('"'+$dll+'"'),('"'+$hostExe+'"'),$cap) -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $err
        $deadline=[datetime]::UtcNow.AddSeconds(150)
        while(!$process.HasExited -and [datetime]::UtcNow -lt $deadline){Start-Sleep -Milliseconds 250}
        if(!$process.HasExited){throw "Owned performance cap $cap timed out"}
        $process.WaitForExit();$exitCode=$process.ExitCode
        $report=ConvertFrom-LgPerformanceLog -Text ([IO.File]::ReadAllText($log)) -ExitCode $exitCode -HighRefreshExperiment:$HighRefreshExperiment -PendingHighRefreshExperiment:$PendingHighRefreshExperiment -Motion:$Motion -MessageWait:$MessageWait -FullPacingReplay:$FullPacingReplay -CreditShadow:$CreditShadow -CreditLiveExperiment:$CreditLiveExperiment -CreditNativeExperiment:$CreditNativeExperiment
        if([int]$report.workload.requested_fps -ne $cap){throw 'Requested cap does not match evidence'}
        $report | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $OutputDirectory "$cap.json")
        $reports+=$report
        Write-Output "Owned measurement cap=$cap collection=PASS age_qualified=$($report.age_qualified)"
        $process.Dispose();$process=$null
    }
    [ordered]@{collection='PASS';performance_acceptance='OPEN';completed_utc=[datetime]::UtcNow.ToString('o');runs=$reports} |
        ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json')
}catch {
    [ordered]@{collection='FAIL';error=$_.Exception.Message;completed_runs=$reports.Count;completed_utc=[datetime]::UtcNow.ToString('o')} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutputDirectory 'result.json')
    throw
}finally {
    # Only the exact owned child is stopped. Its lease helper observes target exit.
    if($process){if(!$process.HasExited){$process.Kill();$process.WaitForExit()};$process.Dispose()}
}
