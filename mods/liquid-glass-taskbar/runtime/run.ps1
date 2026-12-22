[CmdletBinding()]
param(
    [string]$RuntimeDirectory,
    [string]$SessionStatePath,
    [ValidateRange(15,14400)][int]$Seconds=60,
    [ValidateSet(30,60,120,144,240)][int]$FramesPerSecond=30,
    [ValidateSet('review','owner-loss')][string]$Mode='review',
    [switch]$ExerciseControls,
    [ValidateRange(1,50)][int]$ToggleCycles=3,
    [switch]$RequireSteadyProgress,
    [switch]$RequireFullDuration,
    [switch]$DualDisplayExperiment,
    [switch]$AutoHideExperiment,
    [switch]$HighRefreshExperiment,
    [switch]$PendingHighRefreshExperiment,
    [switch]$CreditNativeExperiment,
    [switch]$Run,
    [switch]$ExclusiveDiagnosticsOwner,
    [switch]$AllowWholeTaskbarCaptureExclusion,
    [switch]$AllowNativeBackgroundReplacement,
    [switch]$StaticSourceAblation,
    [switch]$DrawingAblation,
    [switch]$FreezeDrawing,
    [switch]$CaptureVisibleReview,
    [switch]$SubscribeOnlyExperiment,
    [switch]$EarlyUnadviseExperiment,
    [switch]$ReleaseDiagnosticsExperiment,
    # A session that ends with rebind_required (the released TAP lost its root or the taskbar
    # set changed) is followed by a new admitted session for the remaining time.
    # No time limit: the session runs until it is stopped, Explorer exits, or it ends for a
    # rebind. For always_on.ps1; Seconds is then not used.
    [switch]$Unbounded,
    [switch]$RelaunchOnRebind,
    [ValidateRange(1,20)][int]$MaxRelaunches=5,
    # The keeper's stop request file (always_on.ps1). An unbounded session reads it before it
    # attaches, before it enables the glass and while it runs, so a stop that comes while this
    # session is starting (before it has published its ID) still ends it.
    [string]$StopRequestPath,
    # Set by the relaunch wrapper on each session: a surface fault after the release that ended
    # the session for a rebind is reported, not thrown, so the wrapper can relaunch.
    [switch]$RebindChild
)
$ErrorActionPreference='Stop'
if($Unbounded -and ($RelaunchOnRebind -or $Mode -ne 'review' -or $ExerciseControls -or $RequireSteadyProgress -or $RequireFullDuration -or $DualDisplayExperiment -or $AutoHideExperiment -or
    $HighRefreshExperiment -or $PendingHighRefreshExperiment -or $CreditNativeExperiment -or $StaticSourceAblation -or $DrawingAblation -or $SubscribeOnlyExperiment -or $EarlyUnadviseExperiment)){
    throw 'Unbounded needs a plain review session without experiments'
}
if($RelaunchOnRebind){
    if($RequireFullDuration -or $ExerciseControls -or $Mode -ne 'review' -or $SubscribeOnlyExperiment -or $EarlyUnadviseExperiment){
        throw 'RelaunchOnRebind needs a plain review session'
    }
    $forward=@{}+$PSBoundParameters; [void]$forward.Remove('RelaunchOnRebind'); [void]$forward.Remove('MaxRelaunches'); $forward.RebindChild=$true
    $clock=[Diagnostics.Stopwatch]::StartNew(); $sessions=0
    while($true){
        $remaining=[int]($Seconds-$clock.Elapsed.TotalSeconds)
        if($sessions -and $remaining -lt 15){Write-Output "Relaunch skipped: $remaining s left"; break}
        $forward.Seconds=[Math]::Max(15,$remaining); ++$sessions
        $output=@(& $PSCommandPath @forward)
        $output
        if(!($output -match '(?m)rebind_required=1')){break}
        if($sessions -gt $MaxRelaunches){
            # Say why the effect stops: the last session's own reason, when it gave one.
            $last=@($output -match '^REBIND ')|Select-Object -Last 1
            $why=if("$last" -match 'first fault: (.+)$'){"last fault: $($Matches[1])"}else{'taskbar set or root changed each time, no fault reported'}
            throw "Liquid Glass stopped and the native taskbar is restored: $sessions sessions in a row needed a rebind (limit $MaxRelaunches); $why"
        }
        Write-Output "Rebind required; relaunching session $($sessions+1) after the taskbar settles"
        Start-Sleep -Seconds 5
    }
    Write-Output "Relaunch sessions=$sessions"
    return
}
if($DrawingAblation -and (!$StaticSourceAblation -or !$RequireSteadyProgress)){throw 'Drawing ablation requires static source and continuous witness'}
if($FreezeDrawing -and !$DrawingAblation){throw 'FreezeDrawing requires DrawingAblation'}
if($CaptureVisibleReview -and (!$StaticSourceAblation -or $DrawingAblation)){throw 'Capture-visible review requires the static source alone'}
if($SubscribeOnlyExperiment -and (!$RuntimeDirectory -or $StaticSourceAblation -or $ExerciseControls -or $RequireSteadyProgress -or $DualDisplayExperiment -or $AutoHideExperiment -or $HighRefreshExperiment -or $PendingHighRefreshExperiment -or $CreditNativeExperiment -or $Mode -ne 'review')){throw 'Subscribe-only pilot requires a plain review session'}
. (Join-Path $PSScriptRoot 'refresh_policy.ps1')
. (Join-Path $PSScriptRoot 'credit_profile_report.ps1')
. (Join-Path $PSScriptRoot 'stability_report.ps1')
if($CreditNativeExperiment -and (!$HighRefreshExperiment -or $PendingHighRefreshExperiment)){throw 'Native credit requires exclusive high-refresh experiment scope'}
if($StaticSourceAblation -and (!$RuntimeDirectory -or $ExerciseControls -or $DualDisplayExperiment -or $AutoHideExperiment -or $HighRefreshExperiment -or $PendingHighRefreshExperiment -or $CreditNativeExperiment -or $FramesPerSecond -ne 60 -or $Mode -ne 'review')){throw 'Static source requires fixed single-display native 60fps review'}
# Reject an owned-only candidate before even the read-only Explorer inventory.
if($RuntimeDirectory){
    $earlyManifest=Join-Path $RuntimeDirectory 'build.json'
    if(Test-Path -LiteralPath $earlyManifest){
        $earlyBuild=Get-Content -Raw -LiteralPath $earlyManifest | ConvertFrom-Json
        foreach($pair in @(@('drawing_ablation',[bool]$DrawingAblation),@('freeze_drawing',[bool]$FreezeDrawing),@('capture_visible',[bool]$CaptureVisibleReview),@('subscribe_only',[bool]$SubscribeOnlyExperiment),@('early_unadvise',[bool]$EarlyUnadviseExperiment),@('release_diagnostics',[bool]$ReleaseDiagnosticsExperiment))){
            $value=($earlyBuild.PSObject.Properties[$pair[0]] -and [bool]$earlyBuild.($pair[0]))
            if($value -ne $pair[1]){throw 'Drawing manifest and explicit opt-in must agree'}
        }
        $staticBuild=($earlyBuild.PSObject.Properties['static_source_ablation'] -and [bool]$earlyBuild.static_source_ablation)
        if($staticBuild -ne [bool]$StaticSourceAblation){throw 'Static source manifest and explicit opt-in must agree'}
        if($staticBuild -and $earlyBuild.debug_layer_requested){throw 'Static source must be release'}
        $nativeCreditBuild=($earlyBuild.PSObject.Properties['credit_native'] -and [bool]$earlyBuild.credit_native)
        if($nativeCreditBuild -ne [bool]$CreditNativeExperiment){throw 'Native credit manifest and explicit opt-in must agree before admission'}
        if($CreditNativeExperiment){Assert-LgRefreshBuild $earlyBuild $true $false $false $true}
        if($earlyBuild.PSObject.Properties['credit_live'] -and $earlyBuild.credit_live){throw 'Live credit is owned-only; native launcher refused'}
    }
}
Assert-LgRefreshScope -FramesPerSecond $FramesPerSecond -HighRefresh ([bool]$HighRefreshExperiment) -Seconds $Seconds -Mode $Mode `
    -Steady ([bool]$RequireSteadyProgress) -ExerciseControls ([bool]$ExerciseControls) -DualDisplay ([bool]$DualDisplayExperiment) -AutoHide ([bool]$AutoHideExperiment) -PendingHigh ([bool]$PendingHighRefreshExperiment)
if($SessionStatePath -and ![IO.Path]::IsPathFullyQualified($SessionStatePath)){throw 'SessionStatePath must be absolute'}
if($StopRequestPath -and (!$Unbounded -or ![IO.Path]::IsPathFullyQualified($StopRequestPath))){throw 'StopRequestPath must be absolute and is for unbounded sessions'}
$stopRequested={[bool]($StopRequestPath -and (Test-Path -LiteralPath $StopRequestPath))}
if($ExerciseControls -and $Seconds -lt 30){throw 'ExerciseControls needs at least 30 seconds'}
if($ExerciseControls -and $Seconds -lt (10+4*$ToggleCycles)){throw 'Session is too short for the requested toggle cycles'}
if($RequireSteadyProgress -and ($Mode -ne 'review' -or $Seconds -lt 30)){throw 'Steady progress requires review mode and at least 30 seconds'}
if($RequireFullDuration -and (!$RequireSteadyProgress -or $Mode -ne 'review' -or $Seconds -lt 60 -or $ExerciseControls)){
    throw 'Full-duration qualification requires steady review, at least 60 seconds, and fixed controls'
}
# A VM test build that skips the Windows pins (build.ps1 -AdmissionProbe) has the preflight skip them too.
$probe=[bool]($RuntimeDirectory -and (Test-Path -LiteralPath (Join-Path $RuntimeDirectory 'admission-probe.txt')))
# The Windows build, module and known-consumer audit (preflight.ps1; it was experiments/native-canary's). Read-only.
$audit=@(& (Join-Path $PSScriptRoot 'preflight.ps1') -AdmissionProbe:$probe -StopRequestPath $StopRequestPath)
$evidence=($audit | Where-Object {$_ -is [string] -and $_.StartsWith('Evidence: ')} | Select-Object -Last 1) -replace '^Evidence: ',''
if(!$evidence){throw 'No admission evidence; no runtime connection made'}
$admission=Get-Content -Raw -LiteralPath (Join-Path $evidence 'admission.json') | ConvertFrom-Json
if(!$Run){$audit; return}
if($admission.known_consumer_count -ne 0){throw 'Known diagnostics consumer blocks runtime activation. There is no coexistence override.'}
if(!$ExclusiveDiagnosticsOwner){throw 'A dedicated diagnostics owner must be explicitly confirmed; absence of known modules does not prove exclusivity.'}
if((!$AllowWholeTaskbarCaptureExclusion -and !$CaptureVisibleReview) -or !$AllowNativeBackgroundReplacement){throw 'Runtime needs explicit consent to whole-Taskbar capture exclusion and temporary native background replacement.'}
if(!$RuntimeDirectory -or ![IO.Path]::IsPathFullyQualified($RuntimeDirectory) -or $RuntimeDirectory.Contains('"')){throw 'RuntimeDirectory must be an absolute build directory'}
$dll=Join-Path $RuntimeDirectory 'taskbar_runtime.dll'; $hostExe=Join-Path $RuntimeDirectory 'session_host.exe'
if(!(Test-Path -LiteralPath $dll) -or !(Test-Path -LiteralPath $hostExe)){throw 'Build the runtime before running it'}
$buildPath=Join-Path $RuntimeDirectory 'build.json'
$build=if(Test-Path -LiteralPath $buildPath){Get-Content -Raw -LiteralPath $buildPath | ConvertFrom-Json}else{$null}
Assert-LgRefreshBuild -Build $build -HighRefresh ([bool]$HighRefreshExperiment) -PendingHigh ([bool]$PendingHighRefreshExperiment) -CreditNative ([bool]$CreditNativeExperiment)
if([bool]$build.dual_display -ne [bool]$DualDisplayExperiment){throw 'Dual-display binary and explicit experiment switch must agree'}
if([bool]$build.auto_hide -ne [bool]$AutoHideExperiment){throw 'Auto-hide binary and explicit experiment switch must agree'}
if($AutoHideExperiment -and ($DualDisplayExperiment -or $Seconds -gt 120 -or $Mode -ne 'review' -or $ExerciseControls -or $RequireSteadyProgress)){
    throw 'Auto-hide pilot requires a bounded single-display review with its separate visibility witness'
}
if($DualDisplayExperiment -and (!$RequireSteadyProgress -or $Seconds -gt 120 -or $Mode -ne 'review')){throw 'Dual-display pilot requires steady review evidence and a bound of at most 120 seconds'}
$expectedSlots=if($DualDisplayExperiment){2}else{1}
$shell=Get-Process -Id $admission.shell_pid
# PowerShell versions may deserialize an ISO timestamp to DateTime or string.
# Compare instants, not their locale-dependent string representations.
if($shell.StartTime.ToUniversalTime() -ne ([datetime]$admission.shell_start).ToUniversalTime()){throw 'Host lifetime changed since admission'}
$residentBefore=@($shell.Modules | Where-Object ModuleName -eq 'taskbar_runtime.dll')
foreach($resident in $residentBefore){
    if([IO.Path]::GetFullPath($resident.FileName) -ne [IO.Path]::GetFullPath($dll)){
        throw 'Another runtime build is resident; restart Explorer before upgrading. No connection made.'
    }
}
. (Join-Path $PSScriptRoot 'connection-lease.ps1')
$session=[guid]::NewGuid().ToString('D'); $process=$null; $watcher=$null
$metadata=[ordered]@{session=$session; seconds=$(if($Unbounded){0}else{$Seconds}); initial_fps=$FramesPerSecond; mode=$Mode; exercise_controls=[bool]$ExerciseControls; toggle_cycles=$(if($ExerciseControls){$ToggleCycles}else{0}); steady_progress=[bool]$RequireSteadyProgress; shell_pid=$shell.Id; shell_start=$admission.shell_start;
    dll_sha256=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash; host_sha256=(Get-FileHash -LiteralPath $hostExe -Algorithm SHA256).Hash;
    exclusive_owner_attested=$true; whole_taskbar_capture_exclusion=(!$CaptureVisibleReview); native_background_replacement=$true;expected_slots=$expectedSlots;auto_hide=[bool]$AutoHideExperiment;high_refresh=[bool]$HighRefreshExperiment;pending_high=[bool]$PendingHighRefreshExperiment;credit_native=[bool]$CreditNativeExperiment;channel_version=$build.channel_version}
$metadata.static_source_ablation=[bool]$StaticSourceAblation
$metadata.drawing_ablation=[bool]$DrawingAblation;$metadata.freeze_drawing=[bool]$FreezeDrawing
$metadata.full_duration=[bool]$RequireFullDuration
$metadata.steady_sample_schema=1
$metadata | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $evidence 'runtime.json') -Encoding utf8
$log=Join-Path $evidence 'runtime.log'; $errorLog=Join-Path $evidence 'runtime-error.log'
$observations=[Collections.Generic.List[object]]::new()
$sampleJournal=Join-Path $evidence 'steady-progress.jsonl'
$runtimeClock=$null
$toggleObservations=[Collections.Generic.List[object]]::new()
. (Join-Path $PSScriptRoot 'toggle_witness.ps1')
function Read-LgToggleStatus {
    $value=(& $hostExe --command $session status 2>$null) -join "`n"
    if($LASTEXITCODE -ne 0 -or $process.HasExited){throw 'Toggle status unavailable or controller exited'}
    return $value
}
# Finish fallible metadata/hash setup before acquiring the connection mutex.
# Every operation after successful acquisition is protected by the finalizer.
if(& $stopRequested){'STOPPED before attaching: a stop was requested'; return}
$stopAsked=$null; $taken=$false
$stale=@(Remove-LgStaleDiagnosticsMarkers)
if($stale.Count){"Removed $($stale.Count) connection marker(s) of Explorer instances that no longer exist"}
$lease=Enter-LgDiagnosticsConnection -Identity ("$($shell.SessionId)-$($shell.Id)-$($shell.StartTime.ToUniversalTime().Ticks)")
try {
    Start-LgDiagnosticsConnection $lease
    $argsForHost=@('--run',$shell.Id,('"'+$dll+'"'),$session,$(if($Unbounded){0}else{$Seconds}),'--exclusive-diagnostics-owner')
    if($CreditNativeExperiment){$argsForHost+='--credit-native-experiment'}
    $runtimeClock=[Diagnostics.Stopwatch]::StartNew()
    $process=Start-Process -FilePath $hostExe -ArgumentList $argsForHost -WindowStyle Hidden -PassThru -RedirectStandardOutput $log -RedirectStandardError $errorLog
    $readyDeadline=[DateTime]::UtcNow.AddSeconds(12); $ready=$false
    do {
        Start-Sleep -Milliseconds 200
        $status=& $hostExe --command $session status 2>$null
        if($LASTEXITCODE -eq 0 -and $status -match 'ready=1'){$ready=$true}
    } until($ready -or $process.HasExited -or [DateTime]::UtcNow -ge $readyDeadline)
    if(!$ready){
        # A host that exited first (e.g. admission refused a changed topology) says why on stderr.
        $reason=if($process.HasExited){(Get-Content -LiteralPath $errorLog -ErrorAction SilentlyContinue) -join ' '}
        # Explorer's diagnostics endpoint was not there yet: InitializeXamlDiagnosticsEx answered
        # ERROR_NOT_FOUND (seen 2026-11-19, 30 s after an Explorer restart). Nothing was connected.
        # Kept, the marker refused every later session until Explorer restarted; so it goes when
        # this Explorer had no runtime loaded before and still has none, and a later session may
        # try again. Any other failure keeps the marker as before.
        if($process.HasExited -and !$residentBefore.Count -and ((Get-Content -Raw -LiteralPath $log -ErrorAction SilentlyContinue) -match '(?m)^initialize_failed=-2147023728\s*$')){
            Start-Sleep -Seconds 2
            $after=Get-Process -Id $shell.Id -ErrorAction SilentlyContinue
            if($after -and $after.StartTime -eq $shell.StartTime -and !@($after.Modules | Where-Object ModuleName -eq 'taskbar_runtime.dll').Count){
                Complete-LgDiagnosticsConnection $lease
                throw 'Explorer diagnostics endpoint not ready (ERROR_NOT_FOUND); no connection was made, a later session may try again'
            }
        }
        if($reason){throw "Runtime exited before readiness: $reason"}
        throw 'Runtime did not acknowledge subscription readiness'
    }
    # A stop that came while the session was starting: no glass, straight to its cleanup (the wait below).
    if(& $stopRequested){
        $stopAsked=[Diagnostics.Stopwatch]::StartNew()
        & $hostExe --command $session stop 2>$null | Out-Null; $taken=$LASTEXITCODE -eq 0
    } else {
        & $hostExe --command $session fps $FramesPerSecond
        if($LASTEXITCODE -ne 0){throw 'Initial FPS command failed'}
        & $hostExe --command $session enable --allow-whole-taskbar-capture-exclusion
        if($LASTEXITCODE -ne 0){throw 'Runtime enable command failed'}
        if($SessionStatePath){
            # Atomic publication; the session schema is separate from preferences.
            $state=[ordered]@{schema=1;session=$session;controller_pid=$process.Id;
                controller_start=$process.StartTime.ToUniversalTime().ToString('o');host_sha256=$metadata.host_sha256}
            [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($SessionStatePath)) | Out-Null
            $temporary=$SessionStatePath+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
            try {
                [IO.File]::WriteAllText($temporary,($state | ConvertTo-Json),[Text.UTF8Encoding]::new($false))
                # Readers (the keeper's stop, style.ps1, the tray panel) may hold the file at that moment: try again briefly.
                for($try=1;;++$try){
                    try { if([IO.File]::Exists($SessionStatePath)){[IO.File]::Replace($temporary,$SessionStatePath,[NullString]::Value)}else{[IO.File]::Move($temporary,$SessionStatePath)}; break }
                    catch [IO.IOException],[UnauthorizedAccessException] { if($try -ge 20){ throw }; Start-Sleep -Milliseconds 50 }
                }
            } finally {if([IO.File]::Exists($temporary)){[IO.File]::Delete($temporary)}}
        }
        Write-Output "Runtime active session=$session; $(if($Unbounded){'no time limit'}else{"automatic stop after $Seconds seconds"}). Evidence: $evidence"
    }
    if($ExerciseControls){
        Start-Sleep -Seconds 3
        foreach($cycle in 1..$ToggleCycles){
            & $hostExe --command $session disable
            if($LASTEXITCODE -ne 0){throw 'Disable command failed'}
            Start-Sleep -Milliseconds 750
            $disabledBefore=Read-LgToggleStatus
            Start-Sleep -Milliseconds 250
            $disabledAfter=Read-LgToggleStatus
            & $hostExe --command $session enable --allow-whole-taskbar-capture-exclusion
            if($LASTEXITCODE -ne 0){throw 'Reenable command failed'}
            Start-Sleep -Seconds 3
            $running=Read-LgToggleStatus
            $toggleObservations.Add((Assert-LgToggleWitness -Cycle $cycle -DisabledBefore $disabledBefore -DisabledAfter $disabledAfter -Running $running -ExpectedSlots $expectedSlots))
            Write-Output "Toggle $cycle witnessed disabled pause and resumed frames"
        }
        & $hostExe --command $session fps 60
        if($LASTEXITCODE -ne 0){throw 'FPS setting failed'}
    }
    if($RequireSteadyProgress){
        $watchDeadline=$runtimeClock.Elapsed.TotalSeconds+$Seconds+15
        $previousFrames=$null
        $previousProgress=$null
        $previousSlots=$null
        while(!$process.HasExited -and $runtimeClock.Elapsed.TotalSeconds -lt $watchDeadline){
            Start-Sleep -Seconds 5
            if($process.HasExited){break}
            $snapshot=(& $hostExe --command $session status 2>$null) -join "`n"
            $statusExit=$LASTEXITCODE
            # A clean stop can close the mapping between the process check and read.
            if($process.HasExited){break}
            $match=[regex]::Match($snapshot,'state=(\d+) ready=(\d+) presents=(\d+) cleanup=(\d+) unsubscribed=(\d+) error=(-?\d+) debug_issues=(\d+)')
            if($statusExit -ne 0 -or !$match.Success){throw 'Steady runtime status unavailable'}
            $frames=[long]$match.Groups[3].Value
            $slots=[regex]::Match($snapshot,' slot0_state=(\d+) slot0_presents=(\d+) slot1_state=(\d+) slot1_presents=(\d+)\z')
            $slotFrames=if($slots.Success){@([long]$slots.Groups[2].Value,[long]$slots.Groups[4].Value)}else{@()}
            $sampleShell=Get-Process -Id $shell.Id
            if($sampleShell.StartTime -ne $shell.StartTime){throw 'Host lifetime changed during sampling'}
            $observation=[pscustomobject]@{schema=1;elapsed_seconds=$runtimeClock.Elapsed.TotalSeconds;utc=[DateTime]::UtcNow.ToString('o');state=[int]$match.Groups[1].Value;
                ready=[int]$match.Groups[2].Value;presents=$frames;cleanup=[int]$match.Groups[4].Value;
                unsubscribed=[int]$match.Groups[5].Value;error=[long]$match.Groups[6].Value;debug_issues=[int]$match.Groups[7].Value;
                host_handles=$sampleShell.HandleCount;host_private_bytes=$sampleShell.PrivateMemorySize64;
                host_working_set_bytes=$sampleShell.WorkingSet64;host_cpu_seconds=$sampleShell.TotalProcessorTime.TotalSeconds;slot_presents=$slotFrames;
                slot_states=$(if($slots.Success){@([int]$slots.Groups[1].Value,[int]$slots.Groups[3].Value)}else{@()})}
            $observations.Add($observation)
            # Close the file on every sample so process interruption leaves a
            # readable partial journal. A journal is never itself a PASS report.
            if($DrawingAblation){
                $rawDrawing=& (Join-Path $RuntimeDirectory 'native_memory_reader.exe') --drawing $shell.Id $shell.StartTime.ToFileTimeUtc().ToString()
                if($LASTEXITCODE){throw 'Drawing witness unavailable'}
                $drawing=$rawDrawing|ConvertFrom-Json
                $observation|Add-Member -NotePropertyName drawing -NotePropertyValue $drawing
                if($observation.state -eq 2){Assert-LgDrawingWitness $drawing $previousDrawing ([bool]$FreezeDrawing);$previousDrawing=$drawing}
            }
            [IO.File]::AppendAllText($sampleJournal,($observation | ConvertTo-Json -Depth 3 -Compress)+[Environment]::NewLine,[Text.UTF8Encoding]::new($false))
            if($match.Groups[1].Value -ne '2' -or $match.Groups[2].Value -ne '1' -or
                $match.Groups[6].Value -ne '0' -or $match.Groups[7].Value -ne '0'){
                # Final shutdown can be observed just before the helper exits.
                if($match.Groups[1].Value -in @('4','5') -and $process.WaitForExit(2000)){break}
                throw 'Steady runtime left healthy rendering state'
            }
            # Under a quality profile an unchanged frame is skipped, not presented; both are progress.
            $skipped=if(((& $hostExe --command $session quality 2>$null) -join ' ') -match ' idle_skips=(\d+)'){[long]$Matches[1]}else{0}
            $progress=$frames+$skipped
            if(!$FreezeDrawing -and $null -ne $previousProgress -and $progress -le $previousProgress){throw 'Steady runtime stopped presenting'}
            $previousProgress=$progress
            if($DualDisplayExperiment){
                if(!$slots.Success -or $slots.Groups[1].Value -ne '2' -or $slots.Groups[3].Value -ne '2'){throw 'Both displays must be running'}
                for($slot=0;$slot -lt 2;$slot++){
                    if($slotFrames[$slot] -le 0 -or ($null -ne $previousSlots -and $slotFrames[$slot] -le $previousSlots[$slot])){throw "Display $slot stopped presenting"}
                }
                $previousSlots=$slotFrames
            }
            if($FreezeDrawing -and $frames -ne 1){throw 'Frozen glass presents changed'}
            $previousFrames=$frames
            Write-Output "Steady progress presents=$frames samples=$($observations.Count)"
        }
        if(!$process.HasExited){throw 'Steady runtime exceeded its shutdown deadline'}
        if(@($observations | Where-Object state -eq 2).Count -lt 2){throw 'Insufficient steady runtime observations'}
    }
    if($Mode -eq 'owner-loss'){
        Start-Sleep -Seconds 3
        $watchLog=Join-Path $evidence 'watch.log'
        $watcher=Start-Process -FilePath $hostExe -ArgumentList @('--watch',$session,'20') -WindowStyle Hidden -PassThru -RedirectStandardOutput $watchLog -RedirectStandardError (Join-Path $evidence 'watch-error.log')
        $watchReady=[DateTime]::UtcNow.AddSeconds(3)
        do{Start-Sleep -Milliseconds 100; $watchText=Get-Content -Raw -LiteralPath $watchLog -ErrorAction SilentlyContinue}until($watchText -match 'watch_ready=1' -or $watcher.HasExited -or [DateTime]::UtcNow -ge $watchReady)
        if($watchText -notmatch 'watch_ready=1'){throw 'Independent observer did not become ready'}
        Stop-Process -Id $process.Id
        if(!$watcher.WaitForExit(22000) -or $watcher.ExitCode -ne 0){throw 'Owner-loss cleanup observer failed'}
        $log=$watchLog
    }
    if($Unbounded){
        # The stop request is read while the session runs; the stop command is sent again until the
        # controller takes it, and the session must have ended 30 s after the first request.
        while(!$process.WaitForExit(500)){
            if(!(& $stopRequested)){continue}
            if(!$stopAsked){$stopAsked=[Diagnostics.Stopwatch]::StartNew()}
            if(!$taken){& $hostExe --command $session stop 2>$null | Out-Null; $taken=$LASTEXITCODE -eq 0}
            if($stopAsked.Elapsed.TotalSeconds -gt 30){throw 'Runtime did not stop within 30 s of the stop request'}
        }
    }
    elseif(!$process.WaitForExit(($Seconds+15)*1000)){throw 'Runtime did not acknowledge bounded shutdown'}
    $text=Get-Content -Raw -LiteralPath $log
    if($Mode -ne 'owner-loss' -and $process.ExitCode -eq 3 -and $shell.HasExited -and $text -match 'target_exited=1'){
        # This exact process lifetime is gone, so its connection can no longer
        # affect any later Explorer. Do not claim cleanup/Unadvise occurred.
        Complete-LgDiagnosticsConnection $lease
        throw 'Explorer exited; the controller stopped. Start a new session after fresh admission.'
    }
    if($text -match 'session_finished cleanup=1 unsubscribed=1'){Complete-LgDiagnosticsConnection $lease}
    else {throw 'Runtime cleanup is unconfirmed; retained connection marker blocks reattachment'}
    # 0.3.1 (inventory_watch.hpp): a session with nothing left to unsubscribe ends clean even when it stopped for a
    # foreign tool; say why, so that the keeper records it as an early end with its reason.
    switch([regex]::Match($text,'(?m)^session_inventory .*foreign_reason=(\d)').Groups[1].Value){
        '1' {throw 'Another XAML diagnostics tool loaded into Explorer; the session ended, cleanup acknowledged'}
        '2' {throw "Explorer's module list could not be read for 30 s (Windows short of memory?); the session ended, cleanup acknowledged"}
        '3' {throw 'The diagnostics site was detached by someone else; the session ended, cleanup acknowledged'}
    }
    if($Mode -ne 'owner-loss' -and $process.ExitCode -ne 0){Get-Content $errorLog; throw 'Runtime reported a fault; inspect evidence'}
    if($stopAsked){Get-Content $log; 'STOPPED on request; cleanup acknowledged'; return}
    $final=[regex]::Match($text,'session_finished cleanup=1 unsubscribed=1 presents=(\d+) debug_issues=0 error=0')
    if($SubscribeOnlyExperiment){
        if(!$final.Success -or [int]$final.Groups[1].Value -ne 0){throw 'Subscribe-only session must finish clean with zero presents'}
        Get-Content $log; 'PASS subscribe-only diagnostics session (no glass) and acknowledged cleanup.'; return
    }
    # Under the relaunch wrapper, a clean session that ended for a rebind (topology change or a
    # surface fault the released TAP cannot recover) is reported, not judged on presents/faults.
    if($RebindChild -and $final.Success -and $text -match 'rebind_required=1'){
        Get-Content $log
        $first=[regex]::Match($text,'(?m)^session_first_fault=(.*?)\s*$').Groups[1].Value
        "REBIND session ended for a rebind$(if($first){"; first fault: $first"})"; return
    }
    # An unbounded session that ended cleanly with no stop asked (2026-12-06): the runtime let go by itself, for one when
    # this session host was paused more than 2 s (Modern Standby pauses desktop apps). ENDED, not PASS, so the keeper
    # starts a new session. A session host from before then prints no session_stop_commanded and still ends in PASS.
    if($Unbounded -and $final.Success -and $text -match '(?m)^session_stop_commanded=0\s*$' -and $text -match '(?m)^session_faults=0\s*$'){
        Get-Content $log
        $pause=[regex]::Match($text,'(?m)^session_longest_pause_ms=(\d+)\s*$').Groups[1].Value
        "ENDED the runtime ended the session by itself, with no stop asked; the session host's longest pause: $(if($pause){$pause}else{'?'}) ms"; return
    }
    $finalSkips=[regex]::Match($text,'(?m)^session_idle_skips=(\d+)\s*$')
    $drawnOrSkipped=$(if($final.Success){[long]$final.Groups[1].Value}else{0})+$(if($finalSkips.Success){[long]$finalSkips.Groups[1].Value}else{0})
    if(!$final.Success -or (!$FreezeDrawing -and ($drawnOrSkipped -lt 30 -or [int]$final.Groups[1].Value -lt 1)) -or ($FreezeDrawing -and [int]$final.Groups[1].Value -ne 1)){throw 'Runtime output validation did not pass'}
    # A slot that faults mid-run is retired back to the native taskbar while the
    # session itself stays healthy, so presents/error alone cannot catch it.
    $faultLine=[regex]::Match($text,'(?m)^session_faults=(\d+)\s*$')
    if(!$faultLine.Success){throw 'Runtime fault count unavailable; rebuild with the current session host'}
    if([int]$faultLine.Groups[1].Value -ne 0){
        $firstFault=[regex]::Match($text,'(?m)^session_first_fault=(.*?)\s*$').Groups[1].Value
        throw "Runtime surface faulted $($faultLine.Groups[1].Value) time(s) during the session; the glass fell back to the native taskbar. First fault: $firstFault"
    }
    if($DrawingAblation){
        $terminalDrawing=(& (Join-Path $RuntimeDirectory 'native_memory_reader.exe') --drawing $shell.Id $shell.StartTime.ToFileTimeUtc().ToString())|ConvertFrom-Json
        if($LASTEXITCODE){throw 'Terminal drawing witness unavailable'}
        Assert-LgDrawingWitness $terminalDrawing $previousDrawing ([bool]$FreezeDrawing) -Terminal
        $terminalDrawing|ConvertTo-Json|Set-Content (Join-Path $evidence 'drawing-terminal.json')
    }
    $current=Get-Process -Id $shell.Id
    if($current.StartTime -ne $shell.StartTime -or !$current.Responding){throw 'Native host continuity failed'}
    if($RequireFullDuration){
        Get-LgStabilityReport -Samples $observations.ToArray() -RequestedSeconds $Seconds -ExpectedSlots $expectedSlots `
            -ControllerElapsedSeconds $runtimeClock.Elapsed.TotalSeconds -FinalLog $text -DrawingAblation:$DrawingAblation -FreezeDrawing:$FreezeDrawing |
            ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $evidence 'stability-summary.json') -Encoding utf8
    }
    if($CreditNativeExperiment){
        ConvertFrom-LgCreditProfile -Text $text -ExpectedSlots 1 -ExpectedGeneration 1 -Cap $FramesPerSecond |
            ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $evidence 'credit-profile.json')
    }
    Get-Content $log
    'PASS bounded native runtime rendering and acknowledged cleanup; visual and interaction review remain separate.'
} finally {
    if($process -and !$process.HasExited){
        # Request normal cleanup first; never terminate Explorer or its TAP.
        & $hostExe --command $session stop 2>$null | Out-Null
        if(!$process.WaitForExit(12000)){
            # Stopping only this controller revokes its heartbeat. UI cleanup may
            # still be pending; the marker remains unless explicit ACK exists.
            Stop-Process -Id $process.Id -ErrorAction SilentlyContinue
        }
    }
    # A failed progress assertion may still have completed graceful cleanup in
    # this finalizer. Preserve the failure, but do not retain an uncertainty
    # marker after the exact controller has acknowledged cleanup and Unadvise.
    if($lease.Begun -and $process -and $process.HasExited -and (Test-Path -LiteralPath $log)){
        $cleanupText=Get-Content -Raw -LiteralPath $log
        if($cleanupText -match 'session_finished cleanup=1 unsubscribed=1'){
            Complete-LgDiagnosticsConnection $lease
            Write-Output 'Runtime cleanup acknowledged in finalizer'
        }
    }
    Exit-LgDiagnosticsConnection $lease
    if($watcher -and !$watcher.HasExited){Stop-Process -Id $watcher.Id -ErrorAction SilentlyContinue}
    if($SessionStatePath -and !$lease.Begun -and (Test-Path -LiteralPath $SessionStatePath)){
        $saved=Get-Content -Raw -LiteralPath $SessionStatePath | ConvertFrom-Json
        if($saved.session -eq $session){Remove-Item -LiteralPath $SessionStatePath}
    }
    if($RequireSteadyProgress){ConvertTo-Json -InputObject @($observations.ToArray()) -Depth 3 | Set-Content -LiteralPath (Join-Path $evidence 'steady-progress.json') -Encoding utf8}
    if($ExerciseControls){ConvertTo-Json -InputObject @($toggleObservations.ToArray()) -Depth 3 | Set-Content -LiteralPath (Join-Path $evidence 'toggle-progress.json') -Encoding utf8}
}
