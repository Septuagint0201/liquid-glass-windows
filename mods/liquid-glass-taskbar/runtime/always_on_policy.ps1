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

# What follows a session that ended without a stop. A session that lasted HealthySeconds puts the
# count of early ends back to zero. The delay before the next session is Delays[early ends so far];
# when the early ends have used all the delays the keeper gives up.
function Get-LgAlwaysOnRetry {
    param([int]$EarlyEnds,[double]$LivedSeconds,[int]$HealthySeconds,[int[]]$Delays)
    if($LivedSeconds -ge $HealthySeconds){$EarlyEnds=0}
    if($EarlyEnds -ge $Delays.Count){return [pscustomobject]@{give_up=$true;early_ends=$EarlyEnds;delay=0}}
    [pscustomobject]@{give_up=$false;early_ends=$EarlyEnds+1;delay=$Delays[$EarlyEnds]}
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
