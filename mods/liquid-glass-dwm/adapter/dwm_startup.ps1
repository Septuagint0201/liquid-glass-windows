# M6 S6 (part): start DWM fake glass at sign-in as part of installation (2026-11-30,
# following decision 4 of docs/m6-dwm-plan-2026-11-28.md: start at sign-in with highest privileges).
#   dwm_startup.ps1 -Action install [-Directory <adapter build>]   elevated: copies the launcher, the adapter
#       and this script into %ProgramFiles%\LiquidGlass\dwm\<build> (administrators only can change it; DWM's
#       Window Manager group may read it) and registers the task "Liquid Glass DWM" at the user's sign-in,
#       with highest privileges, which runs that copy with -Action run.
#   dwm_startup.ps1 -Action remove                                 elevated: takes the adapter out of DWM,
#       removes the task and cleans up the registered copy.
#   dwm_startup.ps1 -Action status                                 the task, the copy, the switch.
#   dwm_startup.ps1 -Action run                                    the task, at sign-in: unless the DWM
#       switch is off (%LOCALAPPDATA%\LiquidGlass\dwm.txt holds "off": style.ps1 surfaces dwm=off), waits for
#       DWM to compose, writes adapter.ini (mode=fake, inactive=keep, class=CabinetWClass) and attaches. At
#       sign-in DWM has made no Acrylic yet, so it is never restarted (the project never restarts DWM); an
#       adapter already in is left as it is. The launcher refuses an unknown build and a build that crashed
#       twice. Log: %ProgramData%\LiquidGlass\dwm\startup-log.txt.
#       Then run the backdrop helper with --title-bars for all classic title bars (2026-12-02), elevated (so it
#       reaches Task Manager), unless %LOCALAPPDATA%\LiquidGlass\dwm-title-bars.txt holds "off" (style.ps1 surfaces
#       title_bars=off); also when the adapter was in already. Its log: %ProgramData%\LiquidGlass\dwm\helper-log.txt.
# Written for Windows PowerShell 5.1 (the task runs powershell.exe, always present).
param([ValidateSet('install','remove','status','run')][string]$Action='status',[string]$Directory)
$ErrorActionPreference='Stop'
$taskName='Liquid Glass DWM'
$installRoot=Join-Path $env:ProgramFiles 'LiquidGlass\dwm'
$data=Join-Path $env:ProgramData 'LiquidGlass\dwm'
$ini=Join-Path $data 'adapter.ini'; $log=Join-Path $data 'startup-log.txt'
$switchFile=Join-Path $env:LOCALAPPDATA 'LiquidGlass\dwm.txt'
$titleFile=Join-Path $env:LOCALAPPDATA 'LiquidGlass\dwm-title-bars.txt'; $helperLog=Join-Path $data 'helper-log.txt'
# M6 S6 (2026-12-02): the fake glass's look (blur=, frost= lines, style.ps1 dwm blur=/frost=), added to adapter.ini at
# each attach, and the rules (style.ps1 dwm except/take), read by the helper as they change.
$lookFile=Join-Path $env:LOCALAPPDATA 'LiquidGlass\dwm-look.txt'; $rulesFile=Join-Path $env:LOCALAPPDATA 'LiquidGlass\dwm-rules.txt'
function Get-TitleBars { if((Test-Path -LiteralPath $titleFile) -and ((Get-Content -LiteralPath $titleFile -Raw).Trim() -eq 'off')){ 'off' } else { 'on' } }
function Get-LgLook { if(Test-Path -LiteralPath $lookFile){ @(Get-Content -LiteralPath $lookFile | Where-Object { $_ -match '^(blur=([1-9]|1[0-9]|2[0-9])(\.\d+)?|frost=(off|([1-9]|1[0-6])(\.\d+)?))$' }) } else { @() } }
function Test-LgTakes { (Test-Path -LiteralPath $rulesFile) -and [bool](Select-String -LiteralPath $rulesFile -Pattern '^\s*take\s' -Quiet) }
# The helper is started through WMI, outside this task's job, so it lives on after the task ends.
function Get-LgHelperProcess([int]$session) {
    Get-CimInstance -ClassName Win32_Process -Filter "Name = 'lg_backdrop_helper.exe' AND SessionId = $session"
}
function Start-LgHelper([string]$at,[int]$session) {
    $titles=(Get-TitleBars) -eq 'on'
    if(!$titles -and !(Test-LgTakes)){ Write-DwmLog 'title bars off and no take rules: no helper'; return }
    $exe=Join-Path $at 'lg_backdrop_helper.exe'
    if(!(Test-Path -LiteralPath $exe -PathType Leaf)){ Write-DwmLog "title bars: no helper in $at"; throw "Missing helper: $exe" }
    $existing=@(Get-LgHelperProcess $session)
    if($existing | Where-Object ExecutablePath -eq $exe){ Write-DwmLog 'title bars: the helper runs already'; return }
    if($existing.Count){ throw "The helper in session $session does not match the installed image: $exe" }
    $arguments="$(if($titles){'--title-bars '})--rules `"$rulesFile`" --log `"$helperLog`""
    $r=Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{CommandLine="`"$exe`" $arguments"}
    Write-DwmLog "helper started (WMI $($r.ReturnValue), pid $($r.ProcessId)): $arguments"
    if(!$r -or $null -eq $r.ReturnValue -or $r.ReturnValue -ne 0 -or !$r.ProcessId){ throw 'Win32_Process.Create did not start the helper' }
    $deadline=[DateTime]::UtcNow.AddSeconds(5)
    do {
        Start-Sleep -Milliseconds 250
        if(Get-LgHelperProcess $session | Where-Object { $_.ProcessId -eq $r.ProcessId -and $_.ExecutablePath -eq $exe }){ return }
    } while([DateTime]::UtcNow -lt $deadline)
    throw "Helper PID $($r.ProcessId) was not verified in session $session at $exe"
}
# The data folders with the permissions the launcher gives them (launcher.cpp, setup_dirs), and that its check
# (safe_dir, code review D1) asks for: owned by Administrators or SYSTEM, and in dwm\ no other account (but DWM's Window
# Manager group, for its log) may add or change anything. Before 2026-12-13 this script made them first, for its log,
# with ProgramData's inherited permissions (Users may add files there): on a PC where the launcher had not run before,
# it then refused every attach and detach ("not safe to use"). Now a missing folder is made with its permissions in one
# step, so no other account can add anything to it first; a folder made that way earlier (owned by Administrators or
# SYSTEM, its permissions inherited, no link) is given them, and what another account put in it is removed. A folder of
# any other owner, or a link, is left as it is: the launcher refuses it and says to delete it. Elevated callers only.
$dataSddl=[ordered]@{
    (Split-Path -Parent $data)='D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FRFX;;;BU)'
    $data='D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;S-1-5-90-0)' }
function Initialize-LgDwmData {
    $trusted={ param($sid) $sid -in 'S-1-5-32-544','S-1-5-18' -or $sid -like 'S-1-5-90-*' }
    foreach($path in $dataSddl.Keys){
        $security=New-Object System.Security.AccessControl.DirectorySecurity
        $security.SetSecurityDescriptorSddlForm($dataSddl[$path],[System.Security.AccessControl.AccessControlSections]::Access)
        if(!(Test-Path -LiteralPath $path)){
            if($PSVersionTable.PSEdition -eq 'Desktop'){ [void][IO.Directory]::CreateDirectory($path,$security) }
            else { [void][IO.FileSystemAclExtensions]::Create([IO.DirectoryInfo]::new($path),$security) }
            continue
        }
        if((Get-Item -LiteralPath $path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){ continue }
        $acl=Get-Acl -LiteralPath $path
        if($acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin 'S-1-5-32-544','S-1-5-18' -or $acl.AreAccessRulesProtected){ continue }
        Set-Acl -LiteralPath $path -AclObject $security
        "permissions of $path set as the launcher makes them (it had ProgramData's inherited ones)"
        foreach($child in @(Get-ChildItem -LiteralPath $path -Force)){
            $owner=(Get-Acl -LiteralPath $child.FullName).GetOwner([Security.Principal.SecurityIdentifier]).Value
            if(& $trusted $owner){ continue }
            # rd does not follow a link inside; a file is deleted as it is.
            if($child.PSIsContainer){ & cmd.exe /d /c rd /s /q "`"$($child.FullName)`"" | Out-Null } else { Remove-Item -LiteralPath $child.FullName -Force }
            "removed $($child.FullName), put there by another account ($owner)"
        }
    }
}
function Write-DwmLog([string]$text) {
    if(!(Test-Path -LiteralPath $data)){ [void](Initialize-LgDwmData) }
    if((Test-Path -LiteralPath $log) -and (Get-Item -LiteralPath $log).Length -gt 65536){ Move-Item -LiteralPath $log -Destination "$log.old" -Force }
    Add-Content -LiteralPath $log -Value ("{0} {1}" -f [DateTime]::Now.ToString('yyyy-MM-dd HH:mm:ss.fff'),$text) -Encoding UTF8
}
function Test-Elevated { ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) }
function Get-DwmSwitch { if((Test-Path -LiteralPath $switchFile) -and ((Get-Content -LiteralPath $switchFile -Raw).Trim() -eq 'off')){ 'off' } else { 'on' } }
function Get-DwmTask { Get-ScheduledTask -TaskPath '\' | Where-Object TaskName -eq $taskName }
function Get-DwmInstalled($task) {
    if(!$task){ return $null }
    $arguments=$task.Actions[0].Arguments
    if($arguments -match '-File "([^"]+)"'){ return Split-Path -Parent $Matches[1] }
    return $null
}

if($Action -eq 'status'){
    $task=Get-DwmTask; $at=Get-DwmInstalled $task
    "task: $(if($task){"$($task.State) ($taskName)"}else{'not installed'})"
    if($at){ "copy: $at"; $meta=Join-Path $at 'install.json'; if(Test-Path -LiteralPath $meta){ $m=Get-Content -LiteralPath $meta -Raw | ConvertFrom-Json; "installed $($m.installed) from $($m.source)" } }
    "switch: dwm=$(Get-DwmSwitch) ($switchFile)"
    "title bars: $(Get-TitleBars) ($titleFile); helper $(if(Get-Process lg_backdrop_helper -ErrorAction SilentlyContinue){'running'}else{'not running'})"
    "look: $(if(@(Get-LgLook).Count){(Get-LgLook) -join ' '}else{'the defaults (blur=4 frost=15)'}) ($lookFile)"
    "rules: $(if(Test-Path -LiteralPath $rulesFile){@(Get-Content -LiteralPath $rulesFile | Where-Object { $_ -match '^\s*(except|take)\s' }).Count}else{0}) ($rulesFile)"
    # The log is readable only elevated.
    try { if(Test-Path -LiteralPath $log -ErrorAction Stop){ 'last sign-in lines:'; Get-Content -LiteralPath $log -Tail 4 -ErrorAction Stop } } catch { 'log: readable only from an elevated PowerShell' }
    return
}

if($Action -eq 'run'){
    $PSNativeCommandUseErrorActionPreference=$false
    try {
        foreach($note in @(Initialize-LgDwmData)){ Write-DwmLog $note }
        if((Get-DwmSwitch) -eq 'off'){ Write-DwmLog 'switch off: not attached'; return }
        $launcher=Join-Path $PSScriptRoot 'lg_dwm_launcher.exe'; $dll=Join-Path $PSScriptRoot 'lg_dwm_adapter.dll'
        if(!(Test-Path -LiteralPath $launcher -PathType Leaf) -or !(Test-Path -LiteralPath $dll -PathType Leaf)){ Write-DwmLog "refused: no launcher or adapter in $PSScriptRoot"; exit 1 }
        Add-Type -Namespace LgDwmStart -Name Native -MemberDefinition '[DllImport("dwmapi.dll")] public static extern int DwmIsCompositionEnabled(out bool e); [DllImport("dwmapi.dll")] public static extern int DwmFlush();'
        $session=(Get-Process -Id $PID).SessionId; $deadline=[DateTime]::UtcNow.AddSeconds(90)
        while($true){
            $d=Get-Process dwm -ErrorAction SilentlyContinue | Where-Object SessionId -eq $session; $on=$false
            if($d){ [void][LgDwmStart.Native]::DwmIsCompositionEnabled([ref]$on) }
            if($d -and $on -and [LgDwmStart.Native]::DwmFlush() -eq 0){ break }
            if([DateTime]::UtcNow -ge $deadline){ Write-DwmLog 'refused: DWM not composing after 90 s'; exit 1 }
            Start-Sleep -Milliseconds 250
        }
        $status=(& $launcher status 2>&1) -join ' '
        $code=$LASTEXITCODE
        if($code -ne 0){ throw "Launcher status failed (exit ${code}): $status" }
        $prefix="^session $session, dwm [1-9][0-9]*, adapter "
        if($status -match ($prefix+'loaded: ')){ Write-DwmLog "already in: $status"; Start-LgHelper $PSScriptRoot $session; return }
        if($status -notmatch ($prefix+'not loaded\b')){ throw "Launcher status did not establish adapter state: $status" }
        Set-Content -LiteralPath $ini -Value (@('mode=fake','inactive=keep','class=CabinetWClass')+(Get-LgLook)) -Encoding ASCII
        $out=(& $launcher attach $dll 2>&1) -join ' '
        $code=$LASTEXITCODE
        Write-DwmLog "attach (exit $code): $out"
        if($code -ne 0){ exit 1 }
        Start-LgHelper $PSScriptRoot $session
    } catch {
        try { Write-DwmLog "run failed: $($_.Exception.Message)" } finally { exit 1 }
    }
    return
}

if(!(Test-Elevated)){ throw "$Action needs administrator rights: run it from an elevated PowerShell" }

function Remove-LgDwm {
    $PSNativeCommandUseErrorActionPreference=$false
    try {
        $task=Get-DwmTask
        if(!$task){ return }
        Disable-ScheduledTask -InputObject $task | Out-Null
        # Let an in-flight attach finish before attempting detach.
        $scheduler=New-Object -ComObject Schedule.Service
        $scheduler.Connect()
        $registered=$scheduler.GetFolder('\').GetTask($taskName)
        $deadline=[DateTime]::UtcNow.AddSeconds(120)
        while($registered.GetInstances(0).Count){
            if([DateTime]::UtcNow -ge $deadline){ throw 'The disabled task is still running or queued' }
            Start-Sleep -Milliseconds 250
        }
        $current=Get-DwmTask
        if(!$current -or $current.State -ne 'Disabled' -or $current.Actions[0].Arguments -ne $task.Actions[0].Arguments){
            throw 'Could not confirm that the installed task is disabled'
        }
        $at=Get-DwmInstalled $task
        if(!$at){ throw 'The task has no installed script path' }
        $launcher=Join-Path $at 'lg_dwm_launcher.exe'
        if(!(Test-Path -LiteralPath $launcher -PathType Leaf)){ throw "Missing installed launcher: $launcher" }
        $out=(& $launcher detach 2>&1) -join ' '
        $code=$LASTEXITCODE
        "detach: $out"
        if($code -ne 0){ throw "Detach was not confirmed (exit $code)" }
        $out=(& $launcher stop-helper 2>&1) -join ' '
        $code=$LASTEXITCODE
        "stop-helper: $out"
        if($code -ne 0){ throw "Helper stop was not confirmed (exit $code)" }
        $session=(Get-Process -Id $PID).SessionId
        if(Get-LgHelperProcess $session){ throw "A backdrop helper is still running in session $session" }
        Unregister-ScheduledTask -InputObject $current -Confirm:$false
        'task removed'
    } catch {
        $message="partial removal: $($_.Exception.Message); deployment files retained"
        Write-Warning $message
        try { Write-DwmLog $message } finally { exit 1 }
    }
    # Generations can outlive a task update. Clean only this deployment's known files.
    try {
        if([IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($at)) -ne $installRoot){ throw 'The registered copy is outside the install root' }
        for($path=$at;$path;$path=[IO.Path]::GetDirectoryName($path)){
            if([IO.File]::GetAttributes($path) -band [IO.FileAttributes]::ReparsePoint){ throw "Reparse point: $path" }
        }
        foreach($f in 'lg_dwm_launcher.exe','lg_dwm_adapter.dll','lg_backdrop_helper.exe','dwm_startup.ps1','install.json'){
            [IO.File]::Delete((Join-Path $at $f))
        }
        [IO.Directory]::Delete($at)
        "removed $at"
    } catch { "kept $at ($($_.Exception.Message))" }
    # Then the install root and Program Files\LiquidGlass, each only once empty (another generation keeps them); the
    # loop above found no reparse point among them, and a non-recursive delete fails on anything added since.
    try {
        foreach($dir in $installRoot,[IO.Path]::GetDirectoryName($installRoot)){
            if(!(Test-Path -LiteralPath $dir -PathType Container) -or @([IO.Directory]::EnumerateFileSystemEntries($dir)).Count){ break }
            [IO.Directory]::Delete($dir)
            "removed $dir (empty)"
        }
    } catch { "kept the empty folders above it ($($_.Exception.Message))" }
    try { Write-DwmLog 'removed' } catch { Write-Warning "Could not write the removal log: $($_.Exception.Message)" }
}

function Install-LgDwm {
    if(!$Directory){
        $root=(Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
        $Directory=(Get-ChildItem (Join-Path $root 'out/m6/build') -Directory | Where-Object { !(Test-Path (Join-Path $_.FullName 'pin-test.txt')) -and (Test-Path (Join-Path $_.FullName 'lg_dwm_adapter.dll')) } | Sort-Object Name | Select-Object -Last 1).FullName
    }
    $Directory=[IO.Path]::GetFullPath($Directory)
    $sources=[ordered]@{}
    foreach($f in 'lg_dwm_launcher.exe','lg_dwm_adapter.dll','lg_backdrop_helper.exe'){ $sources[$f]=Join-Path $Directory $f }
    $sources['dwm_startup.ps1']=$PSCommandPath
    foreach($f in $sources.Keys){ if(!(Test-Path -LiteralPath $sources[$f] -PathType Leaf)){ throw "no $f at $($sources[$f]): build the adapter first (mods/liquid-glass-dwm/adapter/build.ps1)" } }
    if(Test-Path -LiteralPath (Join-Path $Directory 'pin-test.txt')){ throw "$Directory is a pin-test build (build.ps1 -PinTest): never installed" }
    $hashes=[ordered]@{installed=[DateTime]::Now.ToString('o');source=$Directory}
    foreach($f in $sources.Keys){ $hashes[$f]=(Get-FileHash -LiteralPath $sources[$f] -Algorithm SHA256).Hash }
    [IO.Directory]::CreateDirectory($installRoot) | Out-Null
    # Each task points to a complete generation, even when reinstalling the same build.
    $dest=Join-Path $installRoot ("$(Split-Path -Leaf $Directory)-$([guid]::NewGuid().ToString('N'))")
    New-Item -ItemType Directory -Path $dest | Out-Null
    foreach($f in $sources.Keys){ Copy-Item -LiteralPath $sources[$f] -Destination (Join-Path $dest $f) }
    # DWM (its Window Manager group) loads the adapter from here.
    $PSNativeCommandUseErrorActionPreference=$false
    & icacls.exe $dest /grant '*S-1-5-90-0:(OI)(CI)(RX)' | Out-Null
    if($LASTEXITCODE -ne 0){ throw "Could not grant DWM read access to $dest (icacls exit $LASTEXITCODE)" }
    foreach($f in $sources.Keys){
        if((Get-FileHash -LiteralPath (Join-Path $dest $f) -Algorithm SHA256).Hash -ne $hashes[$f]){ throw "Staged file hash mismatch: $f" }
    }
    ($hashes | ConvertTo-Json) | Set-Content -LiteralPath (Join-Path $dest 'install.json') -Encoding UTF8
    $user="$env:USERDOMAIN\$env:USERNAME"
    $taskAction=New-ScheduledTaskAction -Execute (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -Argument "-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$(Join-Path $dest 'dwm_startup.ps1')`" -Action run"
    $trigger=New-ScheduledTaskTrigger -AtLogOn -User $user
    # 0.3.1 (S6): and when DWM starts again within the session. Windows logs "Dwminit" 0 when DWM exits (with its exit
    # code; 23H2 and 26H2) and, on 23H2, "Desktop Window Manager" 9027 ("registered the session port") when it starts
    # again (26H2 logged no 9027 at a restart, 2026-12-22); neither at boot or sign-in. Either starts the task; the run
    # waits for the new DWM to compose. The run attaches only if the launcher allows it: a DWM restart it counts
    # (anything but Windows ending DWM for want of memory or a lost device) still refuses until clear-crash, and another
    # DWM mod in the new DWM still refuses. An event from another session finds this session's adapter already in, and a
    # second event while the task runs is ignored (MultipleInstances IgnoreNew).
    $eventClass=Get-CimClass -ClassName MSFT_TaskEventTrigger -Namespace Root/Microsoft/Windows/TaskScheduler
    $restart=New-CimInstance -CimClass $eventClass -ClientOnly
    $restart.Enabled=$true
    $restart.Subscription='<QueryList><Query Id="0" Path="Application"><Select Path="Application">*[System[Provider[@Name=''Dwminit''] and EventID=0]]</Select><Select Path="Application">*[System[Provider[@Name=''Desktop Window Manager''] and EventID=9027]]</Select></Query></QueryList>'
    $restart.Delay='PT2S'
    # The same events again 1 and 5 minutes later (0.3.1): on 26H2 M (2026-12-22) the run started 2 s after DWM's
    # out-of-memory exit could not start at all (0xC0000142, the guest still out of memory), and the task's
    # restart-on-failure did not run it again. A later run finds the adapter already in, or attaches if the first could
    # not; after a counted restart each refuses, and none counts it again.
    $later=foreach($delay in 'PT1M','PT5M'){ $t=New-CimInstance -CimClass $eventClass -ClientOnly; $t.Enabled=$true; $t.Subscription=$restart.Subscription; $t.Delay=$delay; $t }
    $principal=New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Highest
    $settings=New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 5) -MultipleInstances IgnoreNew
    Register-ScheduledTask -TaskName $taskName -Action $taskAction -Trigger (@($trigger,$restart)+@($later)) -Principal $principal -Settings $settings -Description 'Liquid Glass: attach the DWM fake glass (File Explorer windows) at sign-in, and again after DWM restarts' -Force | Out-Null
    try { Write-DwmLog "installed $dest from $Directory for $user" } catch { Write-Warning "Could not write the install log: $($_.Exception.Message)" }
    "installed: $dest; task '$taskName' at $user's sign-in and after a DWM restart, with highest privileges"
}

# Serialise deployment changes across sign-in sessions.
$deployment=[Threading.Mutex]::new($false,'Global\LiquidGlassDwmDeployment')
$held=$false
try {
    try { $held=$deployment.WaitOne(0) } catch [Threading.AbandonedMutexException] { $held=$true }
    if(!$held){ throw 'A DWM deployment change is already in progress' }
    # Before the launcher runs (remove) or the task can (install): the data folders as it requires them.
    foreach($note in @(Initialize-LgDwmData)){ $note; try { Write-DwmLog $note } catch {} }
    if($Action -eq 'remove'){ Remove-LgDwm } else { Install-LgDwm }
} finally {
    if($held){ $deployment.ReleaseMutex() }
    $deployment.Dispose()
}
