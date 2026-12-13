# Shell glass supervisor (M3 S6, M4 S7): keeps one shell_glass_host.exe per target running while the
# taskbar's always-on keeper runs (mods/liquid-glass-taskbar/runtime/always_on.ps1): Start and
# Search, with -AllowShellFlyouts also Notification Center and Quick Settings, and separately
# with -AllowShellBanners for notification banners and -AllowJumpLists for taskbar jump lists.
# Each has its own host, so a fault in one leaves the others. A host that ends early is started
# again after a growing delay, as the keeper does for its sessions. When the delays are used up
# that one stays native. The supervisor ends and asks every host to give everything back when it
# is stopped or when the keeper is no longer running. For start at sign-in, use
# startup.ps1 -ShellGlassDirectory. Status lists supervised hosts. Stop also asks hand-started
# banner and jump list hosts using this state directory's stop files to exit.
# Consent: -AllowShellGlass (diagnostics connections to Start and Search, their windows excluded
# from capture while the glass samples the screen, their native acrylic hidden under the glass);
# -AllowShellFlyouts, -AllowShellBanners and -AllowJumpLists give the same consent for their
# respective windows in ShellExperienceHost.
[CmdletBinding()]
param(
    [ValidateSet('start','run','status','stop')][string]$Action='status',
    [string]$Directory,
    [string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'LiquidGlass/always-on'),
    [ValidateCount(1,12)][ValidateRange(1,3600)][int[]]$RetryDelaySeconds=@(5,15,60,300,900),
    [ValidateRange(5,86400)][int]$HealthySeconds=600,
    # Test only: the hosts treat one pinned module hash as changed (refusal path).
    [switch]$AdmissionTest,
    [switch]$AllowShellGlass,
    [switch]$AllowShellFlyouts,
    [switch]$AllowShellBanners,
    [switch]$AllowJumpLists
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$StateDirectory=[IO.Path]::GetFullPath($StateDirectory)
$own=Join-Path $StateDirectory 'shell-glass'
$statePath=Join-Path $own 'state.json'; $stopPath=Join-Path $own 'stop.request'; $logPath=Join-Path $own 'log.txt'
$targets=@('start','search')
if($AllowShellFlyouts){$targets+=@('notifications','quicksettings')}
if($AllowShellBanners){$targets+='banners'}
if($AllowJumpLists){$targets+='jumplists'}

function Read-LgJson([string]$path) { if(!(Test-Path -LiteralPath $path)){return $null}; try{Get-Content -Raw -LiteralPath $path | ConvertFrom-Json}catch{$null} }
function Get-LgLiveProcess($id,$start) {
    if(!$id){return $null}
    $process=Get-Process -Id $id -ErrorAction SilentlyContinue
    $same=try{$process -and $process.StartTime -and $process.StartTime.ToUniversalTime() -eq ([datetime]$start).ToUniversalTime()}catch{$false} # a reused ID may hide its start time
    if($same){$process}
}
function Get-LgSupervisor { $s=Read-LgJson $statePath; if($s){Get-LgLiveProcess $s.supervisor_pid $s.supervisor_start} }
function Get-LgKeeper { $k=Read-LgJson (Join-Path $StateDirectory 'state.json'); if($k){Get-LgLiveProcess $k.keeper_pid $k.keeper_start} }

if($Action -eq 'status'){
    $s=Read-LgJson $statePath
    if(!$s){'shell glass: never started'; return}
    "shell glass: supervisor=$(if(Get-LgSupervisor){'running'}else{'not running'}) build=$($s.directory) since=$($s.updated)"
    foreach($t in $s.hosts.PSObject.Properties.Name){ $h=$s.hosts.$t; "  $t`: $($h.phase) runs=$($h.runs) early_ends=$($h.early_ends) last=$($h.last_reason)" }
    "  log: $logPath; host logs: $((@($s.hosts.PSObject.Properties.Name) | ForEach-Object { Join-Path $own "$_.log" }) -join ', ')"
    return
}
if($Action -eq 'stop'){
    $supervisor=Get-LgSupervisor
    $supervisorStart=if($supervisor){$supervisor.StartTime.ToUniversalTime()}
    if($supervisor){[IO.File]::WriteAllText($stopPath,[DateTime]::UtcNow.ToString('o'))}
    # Hand-started hosts have no supervisor record. Match their stop file so other state directories stay alone.
    $extraHosts=@(Get-CimInstance -ClassName Win32_Process -Filter "Name = 'shell_glass_host.exe'")
    $waiting=@(foreach($t in 'banners','jumplists'){
        $file=Join-Path $own "$t.stop"
        $pathPattern=[regex]::Escape($file)
        foreach($hostInfo in $extraHosts){
            if($hostInfo.CommandLine -match ('(?:^|\s)--target\s+(?:"{0}"|{0})(?=\s|$)' -f $t) -and
                $hostInfo.CommandLine -match ('(?:^|\s)--stop-file\s+(?:"{0}"|{0})(?=\s|$)' -f $pathPattern)){
                $process=Get-Process -Id $hostInfo.ProcessId -ErrorAction SilentlyContinue
                if($process){[IO.Directory]::CreateDirectory($own) | Out-Null; [IO.File]::WriteAllText($file,'stop requested'); $process}
            }
        }
    })
    if(!$supervisor -and !$waiting){'shell glass: not running'; return}
    if($supervisor -and !$supervisor.WaitForExit(30000)){throw 'The shell glass supervisor did not stop within 30 seconds; the stop request stays in place'}
    foreach($process in $waiting){if(!$process.HasExited -and !$process.WaitForExit(15000)){throw "Shell glass host $($process.Id) did not stop within 15 seconds; its stop request stays in place"}}
    if($supervisor){
        $finished=Read-LgJson $statePath
        if(!$finished -or $finished.supervisor_pid -ne $supervisor.Id -or
            ([datetime]$finished.supervisor_start).ToUniversalTime() -ne $supervisorStart -or
            @($finished.hosts.PSObject.Properties.Value | Where-Object phase -ne 'stopped').Count){
            throw 'The shell glass supervisor exited without confirming that all its hosts stopped'
        }
        'shell glass: stopped; every shell panel is native'
    }else{'shell glass: hand-started hosts stopped'}
    return
}
if(!$AllowShellGlass){ throw 'Shell glass needs consent: -AllowShellGlass (diagnostics connections to Start and Search, their windows excluded from capture, their native acrylic hidden under the glass). -AllowShellFlyouts adds Notification Center and Quick Settings, -AllowShellBanners adds notification banners, and -AllowJumpLists adds taskbar jump lists' }
if(!$Directory -or ![IO.Path]::IsPathFullyQualified($Directory) -or $Directory.Contains('"')){throw 'Directory must be an absolute shell glass build directory'}
foreach($f in 'shell_glass_host.exe','shell_glass_tap.dll'){ if(!(Test-Path -LiteralPath (Join-Path $Directory $f))){throw "Build the shell glass first ($f missing)"} }
[IO.Directory]::CreateDirectory($own) | Out-Null

if($Action -eq 'start'){
    if(Get-LgSupervisor){throw 'Shell glass is already running; stop it first'}
    if(!(Get-LgKeeper)){throw 'The taskbar keeper is not running; start always-on first (the shell glass follows its session)'}
    $quote={param($text) "'"+([string]$text).Replace("'","''")+"'"}
    $command="& $(& $quote $PSCommandPath) -Action run -Directory $(& $quote $Directory) -StateDirectory $(& $quote $StateDirectory) -RetryDelaySeconds $($RetryDelaySeconds -join ',') -HealthySeconds $HealthySeconds -AllowShellGlass$(if($AllowShellFlyouts){' -AllowShellFlyouts'})$(if($AllowShellBanners){' -AllowShellBanners'})$(if($AllowJumpLists){' -AllowJumpLists'})$(if($AdmissionTest){' -AdmissionTest'})"
    # Outlives whatever started it (as the keeper): made by the WMI process service.
    $line="`"$((Get-Process -Id $PID).Path)`" -NoProfile -WindowStyle Hidden -EncodedCommand $([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command)))"
    $startup=New-CimInstance -ClassName Win32_ProcessStartup -ClientOnly -Property @{ShowWindow=[uint16]0}
    $created=Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{CommandLine=$line;CurrentDirectory=$PSScriptRoot;ProcessStartupInformation=$startup}
    if($created.ReturnValue -ne 0){throw "The shell glass supervisor could not be started (Win32_Process.Create returned $($created.ReturnValue))"}
    "shell glass: supervisor started pid=$($created.ProcessId) for $($targets -join ', '); state and logs in $own"
    return
}

# ---- run: the supervisor loop
$mutex=[Threading.Mutex]::new($false,'Local\LiquidGlassShellGlass'); $held=$false
$self=Get-Process -Id $PID
$record=[ordered]@{schema=1;flyouts=[bool]$AllowShellFlyouts;banners=[bool]$AllowShellBanners;jumplists=[bool]$AllowJumpLists;supervisor_pid=$PID;supervisor_start=$self.StartTime.ToUniversalTime().ToString('o');directory=$Directory;updated='';hosts=[ordered]@{}}
$hosts=@{}
foreach($t in $targets){ $record.hosts[$t]=[ordered]@{phase='starting';runs=0;early_ends=0;last_reason=''}; $hosts[$t]=@{process=$null;started=$null;next=[DateTime]::UtcNow} }
function Write-LgShell([string]$text) {
    $record.updated=[DateTime]::UtcNow.ToString('o')
    $temporary=$statePath+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
    [IO.File]::WriteAllText($temporary,($record | ConvertTo-Json -Depth 4),[Text.UTF8Encoding]::new($false))
    # Readers (status, the tray panel) may hold the file at that moment: try again briefly (2026-12-10).
    for($try=1;;++$try){
        try { [IO.File]::Move($temporary,$statePath,$true); break }
        catch [IO.IOException],[UnauthorizedAccessException] { if($try -ge 20){ Remove-Item -LiteralPath $temporary -ErrorAction SilentlyContinue; throw }; Start-Sleep -Milliseconds 50 }
    }
    if($text){
        if((Test-Path -LiteralPath $logPath) -and (Get-Item -LiteralPath $logPath).Length -gt 262144){[IO.File]::Move($logPath,(Join-Path $own 'log.old.txt'),$true)}
        [IO.File]::AppendAllText($logPath,"$($record.updated) $text$([Environment]::NewLine)",[Text.UTF8Encoding]::new($false))
    }
}
function Start-LgHost([string]$t) {
    Remove-Item -LiteralPath (Join-Path $own "$t.stop") -ErrorAction SilentlyContinue
    $info=[Diagnostics.ProcessStartInfo]::new((Join-Path $Directory 'shell_glass_host.exe'))
    foreach($a in '--target',$t,'--tap',(Join-Path $Directory 'shell_glass_tap.dll'),'--state',$StateDirectory,'--log',(Join-Path $own "$t.log"),'--stop-file',(Join-Path $own "$t.stop")){ $info.ArgumentList.Add($a) }
    if($AdmissionTest){ $info.ArgumentList.Add('--admission-test') }
    $info.UseShellExecute=$false; $info.CreateNoWindow=$true
    $hosts[$t].process=[Diagnostics.Process]::Start($info); $hosts[$t].started=[DateTime]::UtcNow
    ++$record.hosts[$t].runs; $record.hosts[$t].phase='running'
    Write-LgShell "$t host started pid=$($hosts[$t].process.Id)"
}
function Stop-LgHosts([string]$why) {
    $pending=@($targets | Where-Object { $hosts[$_].process })
    foreach($t in $targets){
        if($t -notin $pending){continue}
        try { [IO.File]::WriteAllText((Join-Path $own "$t.stop"),$why) }
        catch { Write-Warning "Could not signal the $t host: $($_.Exception.Message)" -WarningAction Continue }
    }
    $forced=@{}
    $deadline=[DateTime]::UtcNow.AddSeconds(15)
    # Keep the mutex if a host resists both graceful and forced shutdown.
    while($pending.Count){
        foreach($t in @($pending)){
            $p=$hosts[$t].process
            try {
                if($p.HasExited){ $pending=@($pending | Where-Object {$_ -ne $t}); continue }
                if([DateTime]::UtcNow -ge $deadline -and !$forced.ContainsKey($t)){
                    $forced[$t]=$false
                    $p.Kill()
                    $forced[$t]=$true
                }
            } catch { Write-Warning "Could not confirm or force the $t host exit: $($_.Exception.Message)" -WarningAction Continue }
        }
        if($pending.Count){ Start-Sleep -Milliseconds 250 }
    }
    foreach($t in $targets){ $record.hosts[$t].phase='stopped' }
    foreach($t in $targets){ if($forced[$t]){ $t } }
}
$why='supervisor failed'; $stopped='stopped: supervisor failed'
try {
    try{$held=$mutex.WaitOne(0)}catch [Threading.AbandonedMutexException]{$held=$true}
    if(!$held){throw 'Another shell glass supervisor is running'}
    Remove-Item -LiteralPath $stopPath -ErrorAction SilentlyContinue
    Write-LgShell "supervisor started for $($targets -join ', '), build $Directory$(if($AdmissionTest){' (admission test)'})"
    while($true){
        if(Test-Path -LiteralPath $stopPath){ $why='stop requested'; $stopped='stopped: stop requested'; break }
        if(!(Get-LgKeeper)){ $why='keeper gone'; $stopped='stopped: the taskbar keeper is not running'; break }
        foreach($t in $targets){
            $h=$hosts[$t]; $r=$record.hosts[$t]
            if($h.process -and $h.process.HasExited){
                $lived=([DateTime]::UtcNow-$h.started).TotalSeconds; $code=$h.process.ExitCode; $h.process=$null
                # Exit 3: the monitor was in HDR (no glass there, 2026-12-02), not an early end.
                if($lived -ge $HealthySeconds){$r.early_ends=0}elseif($code -ne 3){++$r.early_ends}
                if($r.early_ends -gt $RetryDelaySeconds.Count){ $r.phase='native'; $r.last_reason="exit $code after $([int]$lived) s; gave up after $($r.early_ends-1) early ends"; Write-LgShell "$t host: $($r.last_reason); $t stays native"; continue }
                $delay=if($r.early_ends -gt 0){$RetryDelaySeconds[$r.early_ends-1]}else{$RetryDelaySeconds[0]}
                $h.next=[DateTime]::UtcNow.AddSeconds($delay); $r.phase='waiting'; $r.last_reason="exit $code after $([int]$lived) s"
                Write-LgShell "$t host ended: $($r.last_reason); next in $delay s"
            }
            if(!$h.process -and $r.phase -ne 'native' -and [DateTime]::UtcNow -ge $h.next){ Start-LgHost $t }
        }
        Start-Sleep -Seconds 1
    }
} finally {
    if($held){
        $forced=Stop-LgHosts $why
        try {
            foreach($t in $forced){ Write-LgShell "$t host did not stop in 15 s and was ended (its TAP gives back by itself)" }
            Write-LgShell $stopped
        } finally {
            Remove-Item -LiteralPath $stopPath -ErrorAction SilentlyContinue
            $mutex.ReleaseMutex(); $mutex.Dispose()
        }
    }else{ $mutex.Dispose() }
}
