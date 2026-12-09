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
function Start-LgDiagnosticsConnection {
    param([Parameter(Mandatory)]$Lease)
    # Persist before Initialize: its success may precede asynchronous TAP loading.
    $stream = [IO.File]::Open($Lease.Marker, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    $stream.Dispose(); $Lease.Begun = $true
}
function Complete-LgDiagnosticsConnection {
    param([Parameter(Mandatory)]$Lease)
    if (!$Lease.Begun) { throw 'Diagnostics connection was not started' }
    Remove-Item -LiteralPath $Lease.Marker -ErrorAction Stop
    $Lease.Begun = $false
}
function Exit-LgDiagnosticsConnection {
    param([Parameter(Mandatory)]$Lease)
    # Never erase an unconfirmed marker merely because the controller exits.
    $Lease.Mutex.ReleaseMutex(); $Lease.Mutex.Dispose()
}
