# Original process-lifetime connection guard for our bounded diagnostics only.
function Enter-LgDiagnosticsConnection {
    param([Parameter(Mandatory)][string]$Identity)
    if ($Identity -notmatch '^[a-zA-Z0-9-]{1,120}$') { throw 'Invalid diagnostics lease identity' }
    $mutex = [Threading.Mutex]::new($false, "Local\LiquidGlassDiagnostics-$Identity")
    $owned = $false
    try {
        try { $owned = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $owned = $true; throw 'Previous diagnostics controller abandoned the lease; inspect the host before reconnecting.' }
        if (!$owned) { throw 'Another Liquid Glass diagnostic controller owns this host.' }
        $marker = Join-Path ([IO.Path]::GetTempPath()) "LiquidGlassDiagnostics-$Identity.pending"
        if (Test-Path -LiteralPath $marker) { throw 'Previous diagnostics connection has unconfirmed cleanup; reconnect refused.' }
        return [pscustomobject]@{ Mutex=$mutex; Marker=$marker; Begun=$false }
    } catch {
        if ($owned) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
        throw
    }
}
# 0.3.1 (2026-12-20): deletes the pending markers of Explorer instances that no longer exist. A marker is named for
# the session, PID and start time of the Explorer it guarded (run.ps1's identity), so one whose PID is gone, or is now
# a process that started at another time, can never refer to a live Explorer: it only fills %TEMP%. A marker of a live
# Explorer, one whose process cannot be read, and any other name are left. Returns the names deleted.
function Remove-LgStaleDiagnosticsMarkers {
    param([string]$Directory=[IO.Path]::GetTempPath())
    foreach ($file in @(Get-ChildItem -LiteralPath $Directory -Filter 'LiquidGlassDiagnostics-*.pending' -File -ErrorAction SilentlyContinue)) {
        $m = [regex]::Match($file.Name, '^LiquidGlassDiagnostics-(\d{1,5})-(\d{1,10})-(\d{1,20})\.pending$')
        if (!$m.Success) { continue }
        $process = Get-Process -Id ([long]$m.Groups[2].Value) -ErrorAction SilentlyContinue
        $gone = !$process
        if (!$gone) { try { $gone = $process.StartTime.ToUniversalTime().Ticks -ne [long]$m.Groups[3].Value } catch { $gone = $false } }
        if ($gone) { try { Remove-Item -LiteralPath $file.FullName -ErrorAction Stop; $file.Name } catch { } }
    }
}
function Start-LgDiagnosticsConnection {
    param([Parameter(Mandatory)]$Lease)
    # Persist before Initialize: its success may precede asynchronous TAP loading.
    $stream = [IO.File]::Open($Lease.Marker, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    $stream.Dispose(); $Lease.Begun = $true
}
function Complete-LgDiagnosticsConnection {
    param([Parameter(Mandatory)]$Lease)
    if (!$Lease.Begun) { throw 'Diagnostics connection was not started' }
    # Called only after a confirmed cleanup. The marker already gone (a clean-up of %TEMP% during the session, seen
    # 2026-12-24) is what this is for, not a failure of the session.
    try { Remove-Item -LiteralPath $Lease.Marker -ErrorAction Stop }
    catch { if (Test-Path -LiteralPath $Lease.Marker) { throw } }
    $Lease.Begun = $false
}
function Exit-LgDiagnosticsConnection {
    param([Parameter(Mandatory)]$Lease)
    # Never erase an unconfirmed marker merely because the controller exits; one that a clean-up of %TEMP% took during
    # the session is put back, so that this Explorer is still not connected to again.
    if ($Lease.Begun -and !(Test-Path -LiteralPath $Lease.Marker)) { try { [IO.File]::Open($Lease.Marker, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None).Dispose() } catch { } }
    $Lease.Mutex.ReleaseMutex(); $Lease.Mutex.Dispose()
}
