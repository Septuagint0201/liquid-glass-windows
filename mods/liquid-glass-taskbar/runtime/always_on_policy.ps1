# Decisions of the always-on keeper (always_on.ps1), kept apart so they can be tested without a session.

# How a session ended. stop: the keeper ends too (a stop was requested, or the session was stopped
# cleanly by a command). Otherwise reason says why a new session is needed. paused: the runtime let go
# while the session host was paused (more than 2 s without a heartbeat: Modern Standby pauses desktop
# apps), which is not the session's fault, so it does not count as an early end.
function Get-LgAlwaysOnEnd {
    param([bool]$StopRequested,[string]$Failure,[string]$Output)
    if($StopRequested){
        # How the last session ended, so that a stop reports whether its cleanup was confirmed.
        $how=if($Failure){"; the session failed: $Failure"}elseif($Output -match '(?m)^STOPPED before attaching'){'; no session had attached'}elseif($Output -match '(?m)^(STOPPED|PASS|ENDED) '){'; cleanup acknowledged'}else{''}
        return [pscustomobject]@{stop=$true;paused=$false;reason="stop requested$how"}
    }
    if($Failure){
        $reason=if($Failure -match '^Explorer exited'){'Explorer exited'}else{"failed: $Failure"}
        return [pscustomobject]@{stop=$false;paused=$false;reason=$reason}
    }
    if($Output -match '(?m)^REBIND '){
        $first=[regex]::Match($Output,'(?m)^REBIND .*first fault: (.+?)\s*$').Groups[1].Value
        return [pscustomobject]@{stop=$false;paused=$false;reason=$(if($first){"rebind after a fault: $first"}else{'rebind (taskbar set or root changed)'})}
    }
    # A clean end with no stop asked (run.ps1, 2026-12-06): the runtime let go by itself.
    if($Output -match '(?m)^ENDED '){
        $pause=[regex]::Match($Output,'(?m)^ENDED .*longest pause: (\d+) ms').Groups[1].Value
        if($pause -and [long]$pause -gt 2000){
            return [pscustomobject]@{stop=$false;paused=$true;reason="the runtime let go while the session host was paused $([math]::Round([long]$pause/1000)) s (the PC asleep?)"}
        }
        return [pscustomobject]@{stop=$false;paused=$false;reason='the runtime ended the session by itself'}
    }
    if($Output -match '(?m)^PASS '){return [pscustomobject]@{stop=$true;paused=$false;reason='session stopped by a command'}}
    [pscustomobject]@{stop=$false;paused=$false;reason='session ended without a result'}
}

# What the desktop looks like now: the primary display's size, the virtual desktop and the number of displays, as text.
# Empty when it cannot be read. The numbers are only compared with each other.
function Get-LgDisplaySignature {
    try {
        if(!('LgAlwaysOn.Metrics' -as [type])){
            Add-Type -Namespace LgAlwaysOn -Name Metrics -MemberDefinition '[DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);'
        }
        # SM_CXSCREEN, SM_CYSCREEN, SM_XVIRTUALSCREEN, SM_YVIRTUALSCREEN, SM_CXVIRTUALSCREEN, SM_CYVIRTUALSCREEN, SM_CMONITORS
        (@(0,1,76,77,78,79,80) | ForEach-Object { [LgAlwaysOn.Metrics]::GetSystemMetrics($_) }) -join ','
    } catch { '' }
}

# Whether a display change ended the session (2026-12-23). The session cannot outlive one: its capture and its taskbar
# belong to the old geometry. That is not a fault of the glass, so it is not an early end. Either the runtime said so
# (its capture saw the monitor's rectangle change), or a rebind or a failure came with a different desktop after the
# session than before it. An Explorer exit counts as before, whatever the desktop did.
function Test-LgDisplayEnd {
    param([string]$Reason,[string]$Before,[string]$After)
    if($Reason -match '^rebind after a fault: .*monitor geometry changed'){return $true}
    [bool]($Before -and $After -and $Before -ne $After -and $Reason -match '^(rebind|failed: )')
}

# What follows a session that ended without a stop. A session that lasted HealthySeconds puts the
# count of early ends back to zero. The delay before the next session is Delays[early ends so far];
# when the early ends have used all the delays the keeper gives up.
# A session ended by a display change (Display) leaves the early ends alone and never makes the keeper give up. The next
# one starts after the first delay; from the seventh in a row the second, from the thirteenth the third, so a display
# that keeps switching does not restart the glass every few seconds.
function Get-LgAlwaysOnRetry {
    param([int]$EarlyEnds,[double]$LivedSeconds,[int]$HealthySeconds,[int[]]$Delays,[bool]$Display=$false,[int]$DisplayEnds=0)
    if($LivedSeconds -ge $HealthySeconds){$EarlyEnds=0; $DisplayEnds=0}
    if($Display){
        $step=[math]::Min([math]::Min([math]::Floor($DisplayEnds/6),2),$Delays.Count-1)
        return [pscustomobject]@{give_up=$false;early_ends=$EarlyEnds;display_ends=$DisplayEnds+1;delay=$Delays[$step]}
    }
    if($EarlyEnds -ge $Delays.Count){return [pscustomobject]@{give_up=$true;early_ends=$EarlyEnds;display_ends=$DisplayEnds;delay=0}}
    [pscustomobject]@{give_up=$false;early_ends=$EarlyEnds+1;display_ends=$DisplayEnds;delay=$Delays[$EarlyEnds]}
}

# The wait before the next session, one step a second. Stop and Signature are script blocks: whether a stop was asked,
# and the desktop now. A display change during the wait starts it again at Settle seconds, so a session starts only once
# the desktop has kept still, and a long wait does not outlast the change that may have ended its cause.
# Returns 'stop', 'changed' (the display changed) or 'elapsed'.
function Wait-LgAlwaysOnRetry {
    param([int]$Seconds,[int]$Settle,[string]$Display,[scriptblock]$Stop,[scriptblock]$Signature,[scriptblock]$Step={Start-Sleep -Seconds 1})
    $result='elapsed'; $left=$Seconds
    while($left -gt 0){
        if(& $Stop){return 'stop'}
        & $Step
        --$left
        $now=[string](& $Signature)
        if($now -and $Display -and $now -ne $Display){$result='changed'; $left=$Settle}
        if($now){$Display=$now}
    }
    if(& $Stop){return 'stop'}
    $result
}

# The evidence folder a session reported ("... Evidence: <path>"), or nothing.
function Get-LgAlwaysOnEvidence {
    param([string]$Output)
    $match=[regex]::Match($Output,'(?m)^Runtime active session=.*Evidence: (.+?)\s*$')
    if($match.Success){$match.Groups[1].Value}
}
# The runner writes one direct child of this checkout's evidence root.
function Get-LgAlwaysOnEvidenceFolder([string]$root,[string]$id) {
    if($id -notmatch '^\d{8}-\d{6}-\d{3}$'){return}
    try {
        $root=[IO.Path]::GetFullPath($root)
        $folder=Join-Path $root $id
        $ancestors=[Collections.Generic.Stack[string]]::new()
        for($path=$folder;$path;$path=[IO.Path]::GetDirectoryName($path)){
            $ancestors.Push($path)
        }
        foreach($path in $ancestors){
            $attr=[IO.File]::GetAttributes($path)
            if(!($attr -band [IO.FileAttributes]::Directory) -or ($attr -band [IO.FileAttributes]::ReparsePoint)){return}
        }
        $folder
    } catch [SystemException] { return }
}
function Get-LgAlwaysOnEvidenceMarker([string]$folder) { Join-Path $folder '.liquid-glass-keeper' }
function Set-LgAlwaysOnEvidenceMarker([string]$folder,[string]$owner) {
    $marker=Get-LgAlwaysOnEvidenceMarker $folder
    $stream=[IO.File]::Open($marker,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try {
        $bytes=[Text.Encoding]::UTF8.GetBytes("$owner`n$folder")
        $stream.Write($bytes,0,$bytes.Length)
    } finally { $stream.Dispose() }
}
function Test-LgAlwaysOnEvidenceMarker([string]$folder,[string]$owner) {
    $marker=Get-LgAlwaysOnEvidenceMarker $folder
    try {
        if([IO.File]::GetAttributes($marker) -band ([IO.FileAttributes]::Directory -bor [IO.FileAttributes]::ReparsePoint)){return $false}
        $expected="$owner`n$folder"
        if([IO.FileInfo]::new($marker).Length -ne [Text.Encoding]::UTF8.GetByteCount($expected)){return $false}
        [IO.File]::ReadAllText($marker) -eq $expected
    } catch [SystemException] { $false }
}
# Inspect each child before descending so deletion never intentionally traverses a link.
function Test-LgAlwaysOnPlainTree([string]$folder) {
    $pending=[Collections.Generic.Stack[string]]::new()
    $pending.Push($folder)
    try {
        while($pending.Count){
            $directory=$pending.Pop()
            if([IO.File]::GetAttributes($directory) -band [IO.FileAttributes]::ReparsePoint){return $false}
            foreach($entry in [IO.Directory]::EnumerateFileSystemEntries($directory)){
                $attr=[IO.File]::GetAttributes($entry)
                if($attr -band [IO.FileAttributes]::ReparsePoint){return $false}
                if($attr -band [IO.FileAttributes]::Directory){$pending.Push($entry)}
            }
        }
        $true
    } catch [SystemException] { $false }
}
# Which of the keeper's evidence folders to delete (the oldest) and which to keep (the last Keep).
function Get-LgAlwaysOnPrune {
    param([string[]]$Folders,[int]$Keep)
    $all=@($Folders | Where-Object {$_})
    $cut=[Math]::Max(0,$all.Count-$Keep)
    [pscustomobject]@{delete=@($all | Select-Object -First $cut);keep=@($all | Select-Object -Skip $cut)}
}
