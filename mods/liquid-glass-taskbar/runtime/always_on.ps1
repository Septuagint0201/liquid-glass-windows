# Always-on operation, stage 1 (docs/m2-quality-and-always-on-2026-11-17.md).
# Keeps one session without a time limit running, in a hidden console. When a session ends
# without a stop request (a rebind, an Explorer restart, a fault, a refused admission) a new one
# is started after a delay that grows while sessions keep ending early; when the delays are used
# up the keeper exits and the taskbar stays native. A session ended by a display change does not use
# up a delay (always_on_policy.ps1, Test-LgDisplayEnd). Nothing here starts by itself: no service,
# scheduled task, registry entry or startup item. Consent is given by the three switches on
# every start and is not saved.
[CmdletBinding()]
param(
    [ValidateSet('start','run','status','stop')][string]$Action='status',
    [string]$RuntimeDirectory,
    [ValidateSet(30,60,120,144,240)][int]$FramesPerSecond=60,
    [string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'LiquidGlass/always-on'),
    # Delay before each new session while sessions keep ending early; after the last one the keeper stops.
    [ValidateCount(1,12)][ValidateRange(1,3600)][int[]]$RetryDelaySeconds=@(5,15,60,300,900),
    # A session that lasted this long counts as healthy and puts the delay back to the first one.
    [ValidateRange(5,86400)][int]$HealthySeconds=600,
    # Evidence folders of the keeper's own sessions that are kept; older ones are deleted.
    [ValidateRange(1,1000)][int]$KeepEvidence=20,
    # log.txt is moved to log.old.txt (replacing it) when it passes this size.
    [ValidateRange(4096,104857600)][int]$MaxLogBytes=262144,
    [switch]$ExclusiveDiagnosticsOwner,
    [switch]$AllowWholeTaskbarCaptureExclusion,
    [switch]$AllowNativeBackgroundReplacement
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'always_on_policy.ps1')
$StateDirectory=[IO.Path]::GetFullPath($StateDirectory)
$statePath=Join-Path $StateDirectory 'state.json'; $sessionPath=Join-Path $StateDirectory 'session.json'
$stopPath=Join-Path $StateDirectory 'stop.request'; $logPath=Join-Path $StateDirectory 'log.txt'
$evidencePath=Join-Path $StateDirectory 'evidence.txt'
$evidenceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../../out/verify/native-canary'))

function Read-LgKeeperState {
    if(!(Test-Path -LiteralPath $statePath)){return $null}
    try{Get-Content -Raw -LiteralPath $statePath | ConvertFrom-Json}catch{$null}
}
# The keeper that wrote the state, if that exact process is still alive.
function Get-LgKeeperProcess($state) {
    if(!$state){return $null}
    $process=Get-Process -Id $state.keeper_pid -ErrorAction SilentlyContinue
    # The ID may since belong to a process whose start time cannot be read (2026-12-05, the 24H2 VM): not ours.
    $same=try{$process -and $process.StartTime -and $process.StartTime.ToUniversalTime() -eq ([datetime]$state.keeper_start).ToUniversalTime()}catch{$false}
    if($same){$process}
}
# Sends the stop command to the session named in session.json, once per session ID. The session
# also reads the stop request itself (run.ps1 -StopRequestPath), including one that is still
# starting and has not published its ID yet; the command only makes a running session stop sooner.
function Send-LgSessionStop($state,[hashtable]$sent) {
    if(!$state -or !(Test-Path -LiteralPath $sessionPath)){return}
    $session=try{Get-Content -Raw -LiteralPath $sessionPath | ConvertFrom-Json}catch{return}
    $id=[string]$session.session; $parsed=[guid]::Empty
    if(![guid]::TryParseExact($id,'D',[ref]$parsed) -or $sent.Contains($id)){return}
    $sent[$id]=$true
    $hostExe=Join-Path $state.runtime_directory 'session_host.exe'
    if(Test-Path -LiteralPath $hostExe){& $hostExe --command $id stop 2>$null | Out-Null}
}

if($Action -eq 'status'){
    $state=Read-LgKeeperState
    if(!$state){'always-on: never started'; return}
    $alive=[bool](Get-LgKeeperProcess $state)
    "always-on: keeper=$(if($alive){'running'}else{'not running'}) phase=$($state.phase) sessions=$($state.sessions) early_ends_in_a_row=$($state.early_ends) fps=$($state.frames_per_second)"
    "last: $($state.last_reason)"
    "since: $($state.updated) log: $logPath"
    return
}
if($Action -eq 'stop'){
    $state=Read-LgKeeperState; $keeper=Get-LgKeeperProcess $state
    if(!$keeper){'always-on: not running'; return}
    [IO.File]::WriteAllText($stopPath,[DateTime]::UtcNow.ToString('o'))
    # Stopped is said only once the keeper has exited, which it does after its current session's
    # cleanup was confirmed (or failed); a session that starts meanwhile is reached too.
    $sent=@{}; $clock=[Diagnostics.Stopwatch]::StartNew()
    while(!$keeper.WaitForExit(500)){
        Send-LgSessionStop $state $sent
        if($clock.Elapsed.TotalSeconds -gt 45){throw 'The keeper did not stop within 45 seconds; the stop request stays in place'}
    }
    $after=Read-LgKeeperState
    if($after -and $after.phase -eq 'stopped'){"always-on: stopped ($($after.last_reason)); the taskbar is native"}
    else{"always-on: the keeper exited in phase $(if($after){$after.phase}else{'unknown'}); last: $(if($after){$after.last_reason})"}
    return
}

if(!$ExclusiveDiagnosticsOwner -or !$AllowWholeTaskbarCaptureExclusion -or !$AllowNativeBackgroundReplacement){
    throw 'Always-on needs the same three consent switches as a session: -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement'
}
if(!$RuntimeDirectory -or ![IO.Path]::IsPathFullyQualified($RuntimeDirectory) -or $RuntimeDirectory.Contains('"')){throw 'RuntimeDirectory must be an absolute build directory'}
if(!(Test-Path -LiteralPath (Join-Path $RuntimeDirectory 'session_host.exe'))){throw 'Build the runtime before running it'}
[IO.Directory]::CreateDirectory($StateDirectory) | Out-Null

if($Action -eq 'start'){
    if(Get-LgKeeperProcess (Read-LgKeeperState)){throw 'Always-on is already running; stop it first'}
    # -Command, not -File: -File would pass the delay list as one string.
    $quote={param($text) "'"+([string]$text).Replace("'","''")+"'"}
    $command="& $(& $quote $PSCommandPath) -Action run -RuntimeDirectory $(& $quote $RuntimeDirectory) -FramesPerSecond $FramesPerSecond -StateDirectory $(& $quote $StateDirectory) "+
        "-RetryDelaySeconds $($RetryDelaySeconds -join ',') -HealthySeconds $HealthySeconds -KeepEvidence $KeepEvidence -MaxLogBytes $MaxLogBytes -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement"
    # The keeper must outlive whatever started it. A child of a program that ends its process tree
    # when it closes (seen 2026-11-17: closing Claude Desktop ended the soak's keeper) would go with
    # it, so the keeper is created by the WMI process service in this user's session instead: it
    # then has no parent here and belongs to no job of the caller. Nothing is installed by this.
    $line="`"$((Get-Process -Id $PID).Path)`" -NoProfile -WindowStyle Hidden -EncodedCommand $([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command)))"
    $startup=New-CimInstance -ClassName Win32_ProcessStartup -ClientOnly -Property @{ShowWindow=[uint16]0}
    $created=Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{CommandLine=$line;CurrentDirectory=$PSScriptRoot;ProcessStartupInformation=$startup}
    if($created.ReturnValue -ne 0){throw "The keeper could not be started (Win32_Process.Create returned $($created.ReturnValue))"}
    "always-on: keeper started pid=$($created.ProcessId), independent of this console; state and log in $StateDirectory"
    return
}

# ---- run: the keeper loop
$mutex=[Threading.Mutex]::new($false,'Local\LiquidGlassAlwaysOn')
$held=$false
try{$held=$mutex.WaitOne(0)}catch [Threading.AbandonedMutexException]{$held=$true}
if(!$held){throw 'Another always-on keeper is running'}
$self=Get-Process -Id $PID
$record=[ordered]@{schema=1;keeper_pid=$PID;keeper_start=$self.StartTime.ToUniversalTime().ToString('o');runtime_directory=$RuntimeDirectory;
    frames_per_second=$FramesPerSecond;phase='starting';sessions=0;early_ends=0;last_reason='';updated=''}
function Write-LgKeeper([string]$phase,[string]$reason) {
    $record.phase=$phase; if($reason){$record.last_reason=$reason}; $record.updated=[DateTime]::UtcNow.ToString('o')
    $temporary=$statePath+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
    [IO.File]::WriteAllText($temporary,($record | ConvertTo-Json),[Text.UTF8Encoding]::new($false))
    # The state file is read by others (status, style.ps1, the tray panel from 0.2.1): a reader holding it at the
    # moment of the replace can make it fail, so the replace is tried again briefly before it counts as an error.
    for($try=1;;++$try){
        try { [IO.File]::Move($temporary,$statePath,$true); break }
        catch [IO.IOException],[UnauthorizedAccessException] { if($try -ge 20){ Remove-Item -LiteralPath $temporary -ErrorAction SilentlyContinue; throw }; Start-Sleep -Milliseconds 50 }
    }
    if((Test-Path -LiteralPath $logPath) -and (Get-Item -LiteralPath $logPath).Length -gt $MaxLogBytes){[IO.File]::Move($logPath,(Join-Path $StateDirectory 'log.old.txt'),$true)}
    [IO.File]::AppendAllText($logPath,"$($record.updated) $phase sessions=$($record.sessions) early_ends=$($record.early_ends) $reason$([Environment]::NewLine)",[Text.UTF8Encoding]::new($false))
}
try {
    Remove-Item -LiteralPath $stopPath -ErrorAction SilentlyContinue
    Write-LgKeeper 'starting' "build $RuntimeDirectory"
    $displayEnds=0
    while($true){
        ++$record.sessions
        Write-LgKeeper 'session' ''
        $clock=[Diagnostics.Stopwatch]::StartNew(); $output=@(); $failure=$null; $display=Get-LgDisplaySignature
        try {
            $output=@(& (Join-Path $PSScriptRoot 'run.ps1') -RuntimeDirectory $RuntimeDirectory -Run -Unbounded -RebindChild -FramesPerSecond $FramesPerSecond `
                -SessionStatePath $sessionPath -StopRequestPath $stopPath -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement)
        } catch { $failure=$_.Exception.Message }
        $lived=$clock.Elapsed.TotalSeconds; $displayAfter=Get-LgDisplaySignature
        # Ledger entries are run IDs. Only this keeper's marked runs count toward retention.
        $folder=Get-LgAlwaysOnEvidence -Output ($output -join "`n")
        if($folder -and [IO.Path]::IsPathFullyQualified($folder)){
            $id=[IO.Path]::GetFileName($folder)
            $run=Get-LgAlwaysOnEvidenceFolder $evidenceRoot $id
            if($run -and $run -eq [IO.Path]::GetFullPath($folder)){
                try { Set-LgAlwaysOnEvidenceMarker $run $StateDirectory }
                catch [SystemException] { Write-Warning "Could not mark keeper evidence at ${run}: $($_.Exception.Message)" }
                $known=@(if(Test-Path -LiteralPath $evidencePath){Get-Content -LiteralPath $evidencePath})+$id
                $owned=@(foreach($entry in ($known | Select-Object -Unique)){
                    $candidate=Get-LgAlwaysOnEvidenceFolder $evidenceRoot $entry
                    if($candidate -and (Test-LgAlwaysOnEvidenceMarker $candidate $StateDirectory)){$entry}
                })
                $plan=Get-LgAlwaysOnPrune -Folders $owned -Keep $KeepEvidence
                $retry=@(foreach($entry in $plan.delete){
                    $old=Get-LgAlwaysOnEvidenceFolder $evidenceRoot $entry
                    if(!$old -or !(Test-LgAlwaysOnEvidenceMarker $old $StateDirectory) -or !(Test-LgAlwaysOnPlainTree $old)){continue}
                    try { [IO.Directory]::Delete($old,$true) }
                    catch [SystemException] { $entry }
                })
                Set-Content -LiteralPath $evidencePath -Value ($retry+$plan.keep) -Encoding utf8
            }
        }
        $end=Get-LgAlwaysOnEnd -StopRequested (Test-Path -LiteralPath $stopPath) -Failure $failure -Output ($output -join "`n")
        if($end.stop){ Write-LgKeeper 'stopped' "$($end.reason) after $([int]$lived) s"; break }
        # A session the runtime let go of while its host was paused (sleep) is counted as healthy: sleeps are not early ends.
        $displayEnd=Test-LgDisplayEnd -Reason $end.reason -Before $display -After $displayAfter
        $before=if($lived -ge $HealthySeconds){0}else{$record.early_ends}
        $next=Get-LgAlwaysOnRetry -EarlyEnds $record.early_ends -LivedSeconds $(if($end.paused){[math]::Max($lived,$HealthySeconds)}else{$lived}) -HealthySeconds $HealthySeconds -Delays $RetryDelaySeconds -Display $displayEnd -DisplayEnds $displayEnds
        $record.early_ends=$next.early_ends; $displayEnds=$next.display_ends
        if($next.give_up){
            Write-LgKeeper 'native' "gave up after $($record.early_ends) sessions in a row ended early; last: $($end.reason) after $([int]$lived) s. The taskbar stays native until always-on is started again."
            break
        }
        Write-LgKeeper 'waiting' "$($end.reason) after $([int]$lived) s$(if($displayEnd){'; the display changed, not counted'}); next session in $($next.delay) s"
        $waited=Wait-LgAlwaysOnRetry -Seconds $next.delay -Settle $RetryDelaySeconds[0] -Display $displayAfter -Stop {Test-Path -LiteralPath $stopPath} -Signature {Get-LgDisplaySignature}
        if($waited -eq 'stop'){ Write-LgKeeper 'stopped' 'stop requested while waiting'; break }
        # A retry that a display change brought forward does not use up its delay.
        if($waited -eq 'changed' -and !$displayEnd){ $record.early_ends=$before }
    }
} catch {
    # 2026-12-10 (the tray panel's S3 checks on the 24H2 VM): once in 50 pauses the keeper ended 3 s into a session with
    # its state file still saying "session" and nothing in its log; an error inside the loop ended it unseen. The error
    # is now written down, with a last state, before the keeper ends.
    $problem=$_.Exception.Message
    try { Write-LgKeeper 'failed' "the keeper stopped on an error: $problem" }
    catch { try { [IO.File]::AppendAllText($logPath,"$([DateTime]::UtcNow.ToString('o')) failed $problem (the state file could not be written: $($_.Exception.Message))$([Environment]::NewLine)",[Text.UTF8Encoding]::new($false)) } catch {} }
    throw
} finally {
    Remove-Item -LiteralPath $stopPath -ErrorAction SilentlyContinue
    $mutex.ReleaseMutex(); $mutex.Dispose()
}
