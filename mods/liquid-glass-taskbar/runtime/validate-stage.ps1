[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$RuntimeDirectory,
    [ValidateSet('controls','restarts','soak')][string]$Phase='controls',
    [switch]$Run,
    [switch]$AllowExplorerRestart,
    [switch]$ExclusiveDiagnosticsOwner,
    [switch]$AllowWholeTaskbarCaptureExclusion,
    [switch]$AllowNativeBackgroundReplacement
)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'host_continuity.ps1')
. (Join-Path $PSScriptRoot 'refresh_policy.ps1')
if(![IO.Path]::IsPathFullyQualified($RuntimeDirectory)){throw 'RuntimeDirectory must be absolute'}
$dll=Join-Path $RuntimeDirectory 'taskbar_runtime.dll'; $hostExe=Join-Path $RuntimeDirectory 'session_host.exe'
foreach($file in @($dll,$hostExe)){if(!(Test-Path -LiteralPath $file)){throw "Missing runtime artifact: $file"}}
$buildPath=Join-Path $RuntimeDirectory 'build.json'
if(!(Test-Path -LiteralPath $buildPath)){throw 'The stability suite requires a runtime build manifest'}
$build=Get-Content -Raw -LiteralPath $buildPath | ConvertFrom-Json
# Reject unsupported artifacts before inventory/preflight, and especially before
# the restart phase can close Explorer. Profile instrumentation is still allowed.
Assert-LgRefreshBuild -Build $build -HighRefresh $false
foreach($flag in @('dual_display','auto_hide','latest_capture','pending_frame')){
    $property=$build.PSObject.Properties[$flag]
    if(!$property -or $property.Value -isnot [bool] -or $property.Value){throw "The stability suite requires the default runtime policy: $flag"}
}
$seconds=if($Phase -eq 'controls'){300}elseif($Phase -eq 'restarts'){45}else{14400}
$count=if($Phase -eq 'restarts'){10}else{1}
$plan=[ordered]@{phase=$Phase;sessions=$count;seconds_per_session=$seconds;frames_per_second=60;
    full_duration_qualification=($Phase -eq 'soak');
    post_cleanup_observation_seconds=$(if($Phase -eq 'soak'){30}else{0});
    toggles=$(if($Phase -eq 'controls'){50}else{0});explorer_restarts=$(if($Phase -eq 'restarts'){10}else{0});
    whole_taskbar_capture_exclusion=$true;native_background_replacement=$true;
    dll_sha256=(Get-FileHash $dll).Hash;host_sha256=(Get-FileHash $hostExe).Hash;run=[bool]$Run}
if(!$Run){$plan | ConvertTo-Json; return}
if(!$ExclusiveDiagnosticsOwner -or !$AllowWholeTaskbarCaptureExclusion -or !$AllowNativeBackgroundReplacement){throw 'Explicit runtime ownership and capture/background consent are required'}
if($Phase -eq 'restarts' -and !$AllowExplorerRestart){throw 'This phase closes/restarts Explorer ten times; explicit approval is required'}
$sessionId=(Get-Process -Id $PID).SessionId
. (Join-Path $PSScriptRoot '../taskbar_shell.ps1')
function Get-StageShell {
    return Get-LgTaskbarShellProcess
}
# Refuse to disrupt the desktop unless the current host already passes admission.
$initial=Get-StageShell
& $hostExe --preflight $initial.Id
if($LASTEXITCODE -ne 0){throw 'Close foreign diagnostics consumers and prepare a clean Explorer before this suite'}
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$evidence=Join-Path $root ('out/verify/runtime-stage/'+[datetime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
[IO.Directory]::CreateDirectory($evidence) | Out-Null
$plan | ConvertTo-Json | Set-Content (Join-Path $evidence 'plan.json')
$completed=[Collections.Generic.List[object]]::new()
try {
    for($index=1;$index -le $count;$index++){
        $old=Get-StageShell; $oldId=$old.Id; $oldStart=$old.StartTime.ToUniversalTime().ToString('o')
        if($Phase -eq 'restarts'){
            Stop-Process -Id $oldId -ErrorAction Stop
            if(!$old.WaitForExit(10000)){throw 'Explorer did not exit'}
            $deadline=[datetime]::UtcNow.AddSeconds(45); $spawnAfter=[datetime]::UtcNow.AddSeconds(10)
            $spawned=$false; $ready=$false
            do {
                Start-Sleep -Milliseconds 500
                try {$shells=@(Get-StageShell)}catch{$shells=@()}
                if(!$shells.Count -and !$spawned -and [datetime]::UtcNow -ge $spawnAfter){
                    Start-Process -FilePath (Join-Path $env:WINDIR 'explorer.exe') -WindowStyle Hidden; $spawned=$true
                }
                if($shells.Count -eq 1 -and $shells[0].Id -ne $oldId){
                    & $hostExe --preflight $shells[0].Id *> (Join-Path $evidence "readiness-$index.log")
                    $ready=$LASTEXITCODE -eq 0
                }
            }until($ready -or [datetime]::UtcNow -ge $deadline)
            if(!$ready){throw 'New Explorer did not pass exact admission; suite stopped'}
        }
        $current=Get-StageShell
        $arguments=@{RuntimeDirectory=$RuntimeDirectory;Run=$true;Seconds=$seconds;FramesPerSecond=60;
            RequireSteadyProgress=$true;ExclusiveDiagnosticsOwner=$true;AllowWholeTaskbarCaptureExclusion=$true;
            AllowNativeBackgroundReplacement=$true}
        if($Phase -eq 'controls'){$arguments.ExerciseControls=$true;$arguments.ToggleCycles=50}
        if($Phase -eq 'soak'){$arguments.RequireFullDuration=$true}
        & (Join-Path $PSScriptRoot 'run.ps1') @arguments *> (Join-Path $evidence "session-$index.log")
        if($Phase -eq 'soak'){
            Watch-LgTaskbarContinuity -ExpectedHostId $current.Id -ExpectedHostStart $current.StartTime -Seconds 30 `
                -JournalPath (Join-Path $evidence "post-cleanup-$index.jsonl") |
                ConvertTo-Json | Set-Content (Join-Path $evidence "post-cleanup-$index.json")
        }
        $completed.Add([pscustomobject]@{index=$index;previous_pid=$oldId;previous_start=$oldStart;
            shell_pid=$current.Id;shell_start=$current.StartTime.ToUniversalTime().ToString('o');completed_utc=[datetime]::UtcNow.ToString('o')})
        "Completed $Phase session $index/$count; evidence=$evidence"
    }
    "PASS native stage phase=$Phase sessions=$count; manual visual acceptance is separate"
} finally {
    ConvertTo-Json -InputObject @($completed.ToArray()) -Depth 3 | Set-Content (Join-Path $evidence 'completed.json')
}
