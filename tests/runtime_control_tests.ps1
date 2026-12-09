[CmdletBinding()]
param([Parameter(Mandatory)][string]$RuntimeDirectory)
$ErrorActionPreference='Stop'
$runtime=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
$helper=Join-Path $RuntimeDirectory 'session_host.exe'
$directory=Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../out/verify'))) ('control-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($directory) | Out-Null
$statePath=Join-Path $directory 'session.json'; $preferencesPath=Join-Path $directory 'preferences.json'
$session=[guid]::NewGuid().ToString('D'); $targetId=[guid]::NewGuid().ToString('D')
$target=$null; $owner=$null
try {
    # Both helpers and their channels belong to this test. No diagnostics load.
    $target=Start-Process -FilePath $helper -ArgumentList @('--owned-lease',$targetId,$PID,60) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $directory 'target.log') -RedirectStandardError (Join-Path $directory 'target.err')
    $owner=Start-Process -FilePath $helper -ArgumentList @('--owned-lease',$session,$target.Id,60) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $directory 'owner.log') -RedirectStandardError (Join-Path $directory 'owner.err')
    $until=[datetime]::UtcNow.AddSeconds(5)
    do {Start-Sleep -Milliseconds 100; $text=Get-Content -Raw (Join-Path $directory 'owner.log')} until($text -match 'session_created=1' -or $owner.HasExited -or [datetime]::UtcNow -ge $until)
    if($text -notmatch 'session_created=1'){throw 'Owned command channel did not open'}
    [pscustomobject]@{schema=1;session=$session;controller_pid=$owner.Id;
        controller_start=$owner.StartTime.ToUniversalTime().ToString('o');host_sha256=(Get-FileHash $helper).Hash} | ConvertTo-Json | Set-Content $statePath
    $common=@{RuntimeDirectory=$RuntimeDirectory;StatePath=$statePath;SettingsPath=$preferencesPath}
    $status=(& (Join-Path $runtime 'control.ps1') @common -Action status) -join "`n"
    if($status -notmatch 'ready=0'){throw 'Expected an uninjected owned channel'}
    foreach($action in @('enable','disable','revoke-consent','retry')){
        $result=(& (Join-Path $runtime 'control.ps1') @common -Action $action -AllowWholeTaskbarCaptureExclusion) -join "`n"
        if($result -notmatch 'command_committed=1'){throw "Control command failed: $action"}
    }
    # Simulate Explorer process exit with the exact disposable target, not Explorer.
    Stop-Process -Id $target.Id
    if(!$owner.WaitForExit(5000)){throw 'Controller outlived its lost target'}
    $owner.Refresh(); $text=Get-Content -Raw (Join-Path $directory 'owner.log')
    if($owner.ExitCode -ne 0 -or $text -notmatch 'target_exited=1 cleanup=0 unsubscribed=0'){throw 'Target loss must exit without fabricating cleanup/Unadvise'}
    "PASS runtime_control status=1 commands=4 target_exit=1 fabricated_cleanup=0 native_connections=0 evidence=$directory"
} finally {
    foreach($process in @($owner,$target)){if($process -and !$process.HasExited){Stop-Process -Id $process.Id}}
}
