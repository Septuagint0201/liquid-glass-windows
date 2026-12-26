param([switch]$PolicyOnly)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$runtime=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
. (Join-Path $runtime 'always_on_policy.ps1')
$script:checks=0
function Check([bool]$value,[string]$what){ ++$script:checks; if(!$value){throw "FAIL always_on: $what"} }

# ---- how a session ended
$e=Get-LgAlwaysOnEnd -StopRequested $true -Failure 'anything' -Output 'REBIND x'
Check ($e.stop -and $e.reason -eq 'stop requested; the session failed: anything') 'a stop request wins over every other ending and keeps the failure'
$e=Get-LgAlwaysOnEnd -StopRequested $true -Failure '' -Output "x`nSTOPPED on request; cleanup acknowledged"
Check ($e.stop -and $e.reason -eq 'stop requested; cleanup acknowledged') 'a requested stop with confirmed cleanup'
$e=Get-LgAlwaysOnEnd -StopRequested $true -Failure '' -Output 'STOPPED before attaching: a stop was requested'
Check ($e.stop -and $e.reason -eq 'stop requested; no session had attached') 'a stop before attaching ends the keeper'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure 'Explorer exited; the controller stopped. Start a new session after fresh admission.' -Output ''
Check (!$e.stop -and $e.reason -eq 'Explorer exited') 'Explorer exit asks for a new session'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure 'Known diagnostics consumer blocks runtime activation.' -Output ''
Check (!$e.stop -and $e.reason -like 'failed: Known diagnostics consumer*') 'a refused admission is a failure with its message'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output "session_finished cleanup=1`nREBIND session ended for a rebind; first fault: surface lost"
Check (!$e.stop -and $e.reason -eq 'rebind after a fault: surface lost') 'rebind with a fault keeps the fault'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output "x`nREBIND session ended for a rebind"
Check (!$e.stop -and $e.reason -like 'rebind (*') 'rebind without a fault'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output "x`nPASS bounded native runtime rendering and acknowledged cleanup"
Check ($e.stop -and $e.reason -eq 'session stopped by a command') 'a clean stop by command ends the keeper'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output "session_stop_commanded=0`nENDED the runtime ended the session by itself, with no stop asked; the session host's longest pause: 1529384 ms"
Check (!$e.stop -and $e.paused -and $e.reason -like 'the runtime let go while the session host was paused 1529 s*') 'an end while the host was paused (sleep) asks for a new session and is a pause'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output "x`nENDED the runtime ended the session by itself, with no stop asked; the session host's longest pause: 2000 ms"
Check (!$e.stop -and !$e.paused -and $e.reason -eq 'the runtime ended the session by itself') 'an end with no pause over 2 s asks for a new session and counts as early'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output "x`nENDED the runtime ended the session by itself, with no stop asked; the session host's longest pause: ? ms"
Check (!$e.stop -and !$e.paused) 'an end with an unknown pause is not a pause'
$e=Get-LgAlwaysOnEnd -StopRequested $true -Failure '' -Output "x`nENDED the runtime ended the session by itself, with no stop asked; the session host's longest pause: 5000 ms"
Check ($e.stop -and !$e.paused -and $e.reason -eq 'stop requested; cleanup acknowledged') 'a stop request wins over an unasked end'
$e=Get-LgAlwaysOnEnd -StopRequested $false -Failure '' -Output ''
Check (!$e.stop -and $e.reason -eq 'session ended without a result') 'no result is not a stop'

# ---- delays
$keeper=Get-Content -Raw -LiteralPath (Join-Path $runtime 'always_on.ps1')
$delays=@(5,15,60,300,900)
$early=0; $seen=@()
foreach($i in 1..5){ $r=Get-LgAlwaysOnRetry -EarlyEnds $early -LivedSeconds 20 -HealthySeconds 600 -Delays $delays; Check (!$r.give_up) "early end $i still retries"; $seen+=$r.delay; $early=$r.early_ends }
Check (($seen -join ',') -eq '5,15,60,300,900') 'delays are used in order'
$r=Get-LgAlwaysOnRetry -EarlyEnds $early -LivedSeconds 20 -HealthySeconds 600 -Delays $delays
Check ($r.give_up -and $r.early_ends -eq 5) 'the sixth early end in a row gives up'
$r=Get-LgAlwaysOnRetry -EarlyEnds $early -LivedSeconds 600 -HealthySeconds 600 -Delays $delays
Check (!$r.give_up -and $r.delay -eq 5 -and $r.early_ends -eq 1) 'a healthy session puts the delay back to the first'
$r=Get-LgAlwaysOnRetry -EarlyEnds 3 -LivedSeconds 599.9 -HealthySeconds 600 -Delays $delays
Check (!$r.give_up -and $r.delay -eq 300 -and $r.early_ends -eq 4) 'just under healthy counts as early'
$r=Get-LgAlwaysOnRetry -EarlyEnds 1 -LivedSeconds 1 -HealthySeconds 600 -Delays @(7)
Check $r.give_up 'a single delay allows one retry'

# ---- display changes (2026-12-23): not early ends
$geometry='rebind after a fault: 0 capture monitor geometry changed'
Check (Test-LgDisplayEnd -Reason $geometry -Before 'a' -After 'a') 'a geometry fault is a display change, also when the mode is back where it was'
Check (Test-LgDisplayEnd -Reason 'rebind (taskbar set or root changed)' -Before 'a' -After 'b') 'a rebind with another desktop after it is a display change'
Check (Test-LgDisplayEnd -Reason 'failed: Runtime exited before readiness: x' -Before 'a' -After 'b') 'a start that failed while the desktop changed is a display change'
Check (!(Test-LgDisplayEnd -Reason 'rebind after a fault: surface lost' -Before 'a' -After 'a')) 'a fault on an unchanged desktop is not'
Check (!(Test-LgDisplayEnd -Reason 'failed: x' -Before '' -After 'b')) 'an unreadable desktop is not a display change'
Check (!(Test-LgDisplayEnd -Reason 'Explorer exited' -Before 'a' -After 'b')) 'an Explorer exit counts whatever the desktop did'
Check ((Get-LgDisplaySignature) -match '^-?\d+(,-?\d+){6}$') 'the desktop can be read'
$early=2; $shown=0; $seen=@()
foreach($i in 1..20){ $r=Get-LgAlwaysOnRetry -EarlyEnds $early -LivedSeconds 8 -HealthySeconds 600 -Delays $delays -Display $true -DisplayEnds $shown; Check (!$r.give_up -and $r.early_ends -eq 2) "display change $i neither counts nor gives up"; $seen+=$r.delay; $shown=$r.display_ends }
Check (($seen -join ',') -eq ((@(5)*6+@(15)*6+@(60)*8) -join ',')) 'many display changes in a row wait longer, up to the third delay'
$r=Get-LgAlwaysOnRetry -EarlyEnds 2 -LivedSeconds 700 -HealthySeconds 600 -Delays $delays -Display $true -DisplayEnds 13
Check ($r.delay -eq 5 -and $r.early_ends -eq 0 -and $r.display_ends -eq 1) 'a healthy session puts both counts back'
$r=Get-LgAlwaysOnRetry -EarlyEnds 1 -LivedSeconds 8 -HealthySeconds 600 -Delays @(7) -Display $true -DisplayEnds 30
Check (!$r.give_up -and $r.delay -eq 7) 'a single delay serves every display change'
$r=Get-LgAlwaysOnRetry -EarlyEnds 5 -LivedSeconds 8 -HealthySeconds 600 -Delays $delays -DisplayEnds 3
Check $r.give_up 'faults still give up after display changes'
# The wait: the desktop read each second from a list, no real sleep.
function Wait-Fake([int]$seconds,[string[]]$desktops,[int]$stopAt=-1){
    $script:tick=0
    $w=Wait-LgAlwaysOnRetry -Seconds $seconds -Settle 5 -Display 'a' -Stop {$stopAt -ge 0 -and $script:tick -ge $stopAt} -Step {++$script:tick} -Signature {if($script:tick -le $desktops.Count){$desktops[$script:tick-1]}else{$desktops[-1]}}
    "$w $script:tick"
}
Check ((Wait-Fake 5 @('a')) -eq 'elapsed 5') 'a still desktop waits the delay'
Check ((Wait-Fake 5 @('a','b','a','c')) -eq 'changed 9') 'each change starts the settling again'
Check ((Wait-Fake 300 @('a','a','b')) -eq 'changed 8') 'a change ends a long wait once the desktop has settled'
Check ((Wait-Fake 5 @('','a','')) -eq 'elapsed 5') 'an unreadable desktop is no change'
Check ((Wait-Fake 300 @('a') 3) -eq 'stop 3') 'a stop request ends the wait'

# ---- housekeeping
Check ((Get-LgAlwaysOnEvidence -Output "x`nRuntime active session=abc; no time limit. Evidence: C:\out\verify\native-canary\20261117-1`ny") -eq 'C:\out\verify\native-canary\20261117-1') 'evidence folder is read from the session line'
Check ($null -eq (Get-LgAlwaysOnEvidence -Output 'failed before any session')) 'no evidence line, no folder'
$p=Get-LgAlwaysOnPrune -Folders @('a','b','c','d') -Keep 3
Check (($p.delete -join ',') -eq 'a' -and ($p.keep -join ',') -eq 'b,c,d') 'the oldest folder beyond the limit is deleted'
$p=Get-LgAlwaysOnPrune -Folders @('a','b') -Keep 3
Check ($p.delete.Count -eq 0 -and ($p.keep -join ',') -eq 'a,b') 'nothing is deleted under the limit'
$scratch=Join-Path ([IO.Path]::GetTempPath()) ('lg-evidence-test-'+[guid]::NewGuid().ToString('N'))
$root=Join-Path $scratch 'repo/out/verify/native-canary'
$outside=Join-Path $scratch 'other/out/verify/native-canary'
$id='20261203-010203-456'; $unmarked='20261203-010203-457'; $redirect='20261203-010203-458'
$run=Join-Path $root $id; $otherRun=Join-Path $outside $id
$junction=Join-Path $root $redirect; $nested=Join-Path $run 'linked'; $linkedRoot=Join-Path $scratch 'linked-root'
try {
    New-Item -ItemType Directory -Path $run,$otherRun,(Join-Path $root $unmarked) | Out-Null
    Check ((Get-LgAlwaysOnEvidenceFolder $root $id) -eq $run) 'a direct run ID resolves beneath the owned root'
    Check (!(Get-LgAlwaysOnEvidenceFolder $root $otherRun)) 'a ledger path from a different checkout is ignored'
    Check (!(Get-LgAlwaysOnEvidenceFolder $root "../$id")) 'a traversal entry is ignored'
    Check (!(Get-LgAlwaysOnEvidenceFolder $root '20261203-010203-459')) 'a missing run is ignored'
    Check (!(Test-LgAlwaysOnEvidenceMarker (Join-Path $root $unmarked) 'keeper A')) 'an unmarked run cannot be pruned'
    Set-LgAlwaysOnEvidenceMarker $run 'keeper A'
    Check (Test-LgAlwaysOnEvidenceMarker $run 'keeper A') 'a run marked by this keeper is recognised'
    Check (!(Test-LgAlwaysOnEvidenceMarker $run 'keeper B')) 'another keeper cannot prune the run'
    Copy-Item -LiteralPath (Get-LgAlwaysOnEvidenceMarker $run) -Destination (Get-LgAlwaysOnEvidenceMarker $otherRun)
    Check (!(Test-LgAlwaysOnEvidenceMarker $otherRun 'keeper A')) 'copying a marker does not confer ownership'
    Check (Test-LgAlwaysOnPlainTree $run) 'ordinary evidence descendants are accepted'
    New-Item -ItemType Junction -Path $junction,$nested -Target $otherRun | Out-Null
    New-Item -ItemType Junction -Path $linkedRoot -Target $root | Out-Null
    Check (!(Get-LgAlwaysOnEvidenceFolder $root $redirect)) 'a junction run is ignored'
    Check (!(Get-LgAlwaysOnEvidenceFolder $linkedRoot $id)) 'a junction in the evidence root is ignored'
    Check (!(Test-LgAlwaysOnPlainTree $run)) 'a run with a junction inside is ignored'
} finally {
    foreach($path in $nested,$junction,$linkedRoot){if([IO.Directory]::Exists($path)){[IO.Directory]::Delete($path)}}
    if([IO.Directory]::Exists($scratch)){[IO.Directory]::Delete($scratch,$true)}
}
if($PolicyOnly){ "PASS runtime_always_on policy checks=$script:checks"; return }

# ---- script boundaries: nothing that starts by itself, consent on every start
$keeper=Get-Content -Raw -LiteralPath (Join-Path $runtime 'always_on.ps1')
foreach($word in 'schtasks','Register-ScheduledTask','New-Service','sc.exe','CurrentVersion\Run','HKCU:','HKLM:',('Programs'+[char]92+'Startup'),"GetFolderPath('Startup')",'.lnk','Set-ItemProperty','New-ItemProperty'){
    Check (!$keeper.Contains($word)) "always_on.ps1 must not contain $word"
}
Check ($keeper -match '-Unbounded -RebindChild') 'the keeper uses the unbounded session'
Check ($keeper -match '-Display \$displayEnd -DisplayEnds \$displayEnds') 'the keeper tells the policy about display changes'
Check ($keeper -match '-StopRequestPath \$stopPath') 'the keeper passes its stop request to the session'
Check ($keeper -match 'if\(\$end\.paused\)\{\[math\]::Max\(\$lived,\$HealthySeconds\)\}') 'an end while the host was paused counts as a healthy session'
$runText=Get-Content -Raw -LiteralPath (Join-Path $runtime 'run.ps1')
Check ($runText -match "\`$Unbounded -and \`$final\.Success -and \`$text -match '\(\?m\)\^session_stop_commanded=0") 'run.ps1 says ENDED only for an unbounded clean end with no stop asked'
foreach($missing in @(@{},@{ExclusiveDiagnosticsOwner=$true;AllowWholeTaskbarCaptureExclusion=$true},@{AllowWholeTaskbarCaptureExclusion=$true;AllowNativeBackgroundReplacement=$true})){
    $state=Join-Path ([IO.Path]::GetTempPath()) ('lg-always-on-test-'+[guid]::NewGuid().ToString('N'))
    $threw=$false
    try{ & (Join-Path $runtime 'always_on.ps1') -Action start -RuntimeDirectory 'C:\nowhere' -StateDirectory $state @missing | Out-Null }catch{ $threw=$_.Exception.Message -like 'Always-on needs the same three consent switches*' }
    Check $threw 'start without all three consent switches is refused'
    Check (!(Test-Path -LiteralPath $state)) 'a refused start writes nothing'
}
$state=Join-Path ([IO.Path]::GetTempPath()) ('lg-always-on-test-'+[guid]::NewGuid().ToString('N'))
Check ((& (Join-Path $runtime 'always_on.ps1') -Action status -StateDirectory $state) -eq 'always-on: never started') 'status without state'
Check ((& (Join-Path $runtime 'always_on.ps1') -Action stop -StateDirectory $state) -eq 'always-on: not running') 'stop without a keeper'
Check (!(Test-Path -LiteralPath $state)) 'status and stop write nothing'

# ---- launcher: unbounded is a plain session only
$run=Join-Path $runtime 'run.ps1'
foreach($extra in @(@{RelaunchOnRebind=$true},@{RequireSteadyProgress=$true},@{ExerciseControls=$true},@{Mode='owner-loss'},@{AutoHideExperiment=$true},@{DualDisplayExperiment=$true},@{HighRefreshExperiment=$true})){
    $threw=$false
    try{ & $run -Unbounded @extra | Out-Null }catch{ $threw=$_.Exception.Message -eq 'Unbounded needs a plain review session without experiments' }
    Check $threw "Unbounded with $($extra.Keys) is refused before admission"
}
foreach($case in @(@{StopRequestPath='C:\nowhere\stop.request'},@{Unbounded=$true;StopRequestPath='stop.request'})){
    $threw=$false
    try{ & $run @case | Out-Null }catch{ $threw=$_.Exception.Message -eq 'StopRequestPath must be absolute and is for unbounded sessions' }
    Check $threw "a stop request path with $($case.Keys -join ', ') is refused before admission"
}
# ---- 0.3.1: pending markers of Explorer instances that no longer exist (connection-lease.ps1)
. (Join-Path $runtime 'connection-lease.ps1')
$markers=Join-Path ([IO.Path]::GetTempPath()) "lg-markers-$PID"; New-Item -ItemType Directory -Force $markers | Out-Null
try {
    $me=Get-Process -Id $PID; $ticks=$me.StartTime.ToUniversalTime().Ticks
    $live="LiquidGlassDiagnostics-$($me.SessionId)-$PID-$ticks.pending"
    $other="LiquidGlassDiagnostics-$($me.SessionId)-$PID-$($ticks+10000000).pending"
    $gone=$null
    foreach($candidate in 4000000,4000004,4000008){ if(!(Get-Process -Id $candidate -ErrorAction SilentlyContinue)){ $gone="LiquidGlassDiagnostics-1-$candidate-$ticks.pending"; break } }
    $foreign='LiquidGlassDiagnostics-canary-1.pending'
    foreach($name in $live,$other,$gone,$foreign){ Set-Content -LiteralPath (Join-Path $markers $name) '' }
    $removed=@(Remove-LgStaleDiagnosticsMarkers -Directory $markers)
    Check (Test-Path -LiteralPath (Join-Path $markers $live)) "a live process's marker is kept"
    Check (!(Test-Path -LiteralPath (Join-Path $markers $other))) 'a marker whose PID now belongs to a process started at another time is deleted'
    Check (!(Test-Path -LiteralPath (Join-Path $markers $gone))) 'a marker whose process is gone is deleted'
    Check (Test-Path -LiteralPath (Join-Path $markers $foreign)) 'a marker of another identity form is left'
    Check ($removed.Count -eq 2 -and $removed -contains $gone -and $removed -contains $other) 'the deleted names are returned'
    Check (@(Remove-LgStaleDiagnosticsMarkers -Directory $markers).Count -eq 0) 'a second pass deletes nothing'
} finally { Remove-Item -LiteralPath $markers -Recurse -Force -ErrorAction SilentlyContinue }
# ---- a session's own marker taken by a clean-up of %TEMP% while it runs (2026-12-24)
$lease=$null
try {
    $lease=Enter-LgDiagnosticsConnection "test-$([guid]::NewGuid().ToString('N'))"
    Start-LgDiagnosticsConnection $lease
    Check (Test-Path -LiteralPath $lease.Marker) 'a started connection leaves its marker'
    Remove-Item -LiteralPath $lease.Marker
    $threw=$false; try { Complete-LgDiagnosticsConnection $lease } catch { $threw=$true }
    Check (!$threw -and !$lease.Begun) 'a confirmed cleanup with the marker already gone is complete'
    Start-LgDiagnosticsConnection $lease; Complete-LgDiagnosticsConnection $lease
    Check (!(Test-Path -LiteralPath $lease.Marker)) 'a confirmed cleanup deletes the marker'
    Start-LgDiagnosticsConnection $lease
    $held=[IO.File]::Open($lease.Marker,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::None)
    $threw=$false; try { Complete-LgDiagnosticsConnection $lease } catch { $threw=$true } finally { $held.Dispose() }
    Check ($threw -and $lease.Begun) 'a marker that is there and cannot be deleted is still an error'
    Remove-Item -LiteralPath $lease.Marker
    Exit-LgDiagnosticsConnection $lease; $marker=$lease.Marker; $identity=[IO.Path]::GetFileNameWithoutExtension($marker).Substring('LiquidGlassDiagnostics-'.Length)
    Check (Test-Path -LiteralPath $marker) 'an unconfirmed session puts its marker back as its controller exits'
    $threw=$false; try { $again=Enter-LgDiagnosticsConnection $identity; Exit-LgDiagnosticsConnection $again } catch { $threw=$true }
    Check $threw 'and a new connection is refused'
} finally { if($lease){ Remove-Item -LiteralPath $lease.Marker -Force -ErrorAction SilentlyContinue } }
"PASS runtime_always_on checks=$script:checks native_connections=0"
