param([switch]$RemovalOnly)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$runtime=Join-Path $PSScriptRoot '../mods/liquid-glass-taskbar/runtime'
$script=Join-Path $runtime 'startup.ps1'
$script:checks=0
function Check([bool]$value,[string]$what){ ++$script:checks; if(!$value){throw "FAIL startup: $what"} }
# Load only the removal function and stand in for the elevated boundary and filesystem.
function Test-LgStartupRemoval {
    $tokens=$null; $errors=$null
    $ast=[System.Management.Automation.Language.Parser]::ParseFile($script,[ref]$tokens,[ref]$errors)
    Check (!$errors.Count) 'startup parses'
    $remove=$ast.Find({param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Remove-LgStartup'},$false)
    . ([scriptblock]::Create($remove.Extent.Text))
    $shortcutPath='shortcut'; $consentPath='consent'; $menuPath='menu'
    $sim=@{status='task: Ready (Liquid Glass DWM)';exit=1;events=[Collections.Generic.List[string]]::new()}
    $dwmStartup={param($Action) $sim.events.Add($Action); $sim.status}
    function Invoke-LgDwmElevated([string[]]$arguments) { $sim.events.Add($arguments -join ' '); $sim.exit }
    function Test-Path([string]$LiteralPath) { $LiteralPath -in $shortcutPath,$consentPath,$menuPath }
    function Remove-Item([string]$LiteralPath) { $sim.events.Add("delete $LiteralPath") }
    function Write-LgStartupLog([string]$text) { $sim.events.Add($text) }
    # The lock (2026-12-18) is a named mutex shared with a real sign-in launch: stand in for it here.
    function Invoke-LgStartupLocked([scriptblock]$Body,[int]$Seconds=60,[switch]$AnywayAfter) { & $Body }
    $message=$null
    try { Remove-LgStartup | Out-Null } catch { $message=$_.Exception.Message }
    Check ($message -like '*partial removal*exit 1*retained*') 'failed DWM removal reports partial removal'
    Check (($sim.events -join '|') -like 'status|-Action remove|startup: partial removal:*') 'failure stops before deleting local state'
    $sim.events.Clear(); $sim.exit=0
    $out=Remove-LgStartup
    Check ($out -like 'startup: removed*') 'successful DWM removal reports success'
    Check (($sim.events -join '|') -like 'status|-Action remove|delete shortcut|delete menu|delete consent|removed:*') 'DWM removal precedes the local deletions'
    $sim.events.Clear(); $sim.status='task: not installed'
    Remove-LgStartup | Out-Null
    Check (($sim.events -join '|') -like 'status|delete shortcut|delete menu|delete consent|removed:*') 'an absent DWM task skips elevation'
}
Test-LgStartupRemoval
if($RemovalOnly){ "PASS runtime_startup removal checks=$script:checks"; return }
# Everything goes to a scratch tree: a fake build, a fake Startup folder and a fake state folder.
$root=Join-Path ([IO.Path]::GetTempPath()) ('lg-startup-test-'+[guid]::NewGuid().ToString('N'))
$build=Join-Path $root 'build'; $startup=Join-Path $root 'Startup'; $state=Join-Path $root 'state'; $programs=Join-Path $root 'Programs'
New-Item -ItemType Directory -Path $build,$startup | Out-Null
Set-Content -LiteralPath (Join-Path $build 'taskbar_runtime.dll') 'dll v1'; Set-Content -LiteralPath (Join-Path $build 'session_host.exe') 'host v1'
# startup.ps1 runs here as a copy in the scratch tree, beside a stub dwm_startup.ps1. The real one reads and, for
# -Action remove, removes the development PC's DWM fake glass task with elevation. A test run removed the
# live task on 2026-12-03. The stub reports no task and refuses anything else.
$sandRuntime=Join-Path $root 'mods/liquid-glass-taskbar/runtime'; $sandDwm=Join-Path $root 'mods/liquid-glass-dwm/adapter'
New-Item -ItemType Directory -Path $sandRuntime,$sandDwm | Out-Null
Copy-Item -LiteralPath $script -Destination $sandRuntime
Set-Content -LiteralPath (Join-Path $sandDwm 'dwm_startup.ps1') -Value @(
    'param([string]$Action=''status'',[Parameter(ValueFromRemainingArguments)]$Rest)',
    'if($Action -eq ''status''){ ''task: not installed''; ''switch: (test stub)''; return }',
    'throw "test stub: dwm_startup.ps1 -Action $Action is never run by the tests"')
$realScript=$script; $script=Join-Path $sandRuntime 'startup.ps1'
$common=@{StartupDirectory=$startup;StateDirectory=$state;ProgramsDirectory=$programs}   # never the real Start menu
$consent=@{ExclusiveDiagnosticsOwner=$true;AllowWholeTaskbarCaptureExclusion=$true;AllowNativeBackgroundReplacement=$true}
$link=Join-Path $startup 'Liquid Glass Taskbar.lnk'
try {
    $text=Get-Content -Raw -LiteralPath $realScript
    foreach($word in 'schtasks','Register-ScheduledTask','New-Service','sc.exe','CurrentVersion\Run','HKCU:','HKLM:','Set-ItemProperty','New-ItemProperty'){
        Check (!$text.Contains($word)) "startup.ps1 must not contain $word"
    }
    # Refusals write nothing.
    foreach($missing in @(@{},@{ExclusiveDiagnosticsOwner=$true;AllowWholeTaskbarCaptureExclusion=$true})){
        $threw=$false
        try{ & $script -Action install -RuntimeDirectory $build @common @missing | Out-Null }catch{ $threw=$_.Exception.Message -like 'Start at sign-in saves your consent*' }
        Check $threw 'install without all three consent switches is refused'
    }
    Check (!(Test-Path -LiteralPath $link) -and !(Test-Path -LiteralPath $state)) 'a refused install writes nothing'
    $threw=$false; try{ & $script -Action install -RuntimeDirectory (Join-Path $root 'nobuild') @common @consent | Out-Null }catch{ $threw=$true }
    Check $threw 'install without a build is refused'
    # 0.3.1: VM test builds are never installed (build.ps1 -AdmissionProbe, -InventoryFaultTest).
    foreach($marker in 'admission-probe.txt','inventory-fault-test.txt'){
        Set-Content -LiteralPath (Join-Path $build $marker) 'test build'
        $threw=$false; try{ & $script -Action install -RuntimeDirectory $build @common @consent | Out-Null }catch{ $threw=$_.Exception.Message -like '*is never installed*' }
        Remove-Item -LiteralPath (Join-Path $build $marker)
        Check ($threw -and !(Test-Path -LiteralPath $link)) "a build marked $marker is refused and nothing is written"
    }
    Check ((& $script -Action status @common)[1] -eq 'consent: none saved') 'status before install'
    Check ((& $script -Action status @common) -contains '  switch: (test stub)') 'status reads the stub dwm_startup.ps1, never the real one'
    & $script -Action launch @common -DryRun | Out-Null
    Check ((Get-Content -LiteralPath (Join-Path $state 'startup-log.txt') -Raw) -match 'launch refused: no saved consent') 'launch without consent is refused and logged'

    # Install.
    $out=& $script -Action install -RuntimeDirectory $build -FramesPerSecond 60 @common @consent
    Check ($out[0] -like 'startup: installed*') 'install reports success'
    Check (Test-Path -LiteralPath $link) 'shortcut created'
    $shortcut=(New-Object -ComObject WScript.Shell).CreateShortcut($link)
    Check ($shortcut.Arguments -like "*-File `"$script`" -Action launch*" -or $shortcut.Arguments -like "*startup.ps1`" -Action launch*") 'shortcut runs launch'
    Check ($shortcut.Arguments -like '*-WindowStyle Hidden*') 'shortcut runs hidden'
    # 2026-12-19: the shortcut runs Windows PowerShell at its fixed path, never the PowerShell 7 that ran the install.
    $windowsPowerShell=Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    Check ($shortcut.TargetPath -eq $windowsPowerShell) 'shortcut runs Windows PowerShell, not the installing PowerShell 7'
    Check ($shortcut.Arguments -like '*-ExecutionPolicy Bypass*') 'shortcut runs the script under Windows PowerShell''s policy'
    $installingPwsh=(Get-Process -Id $PID).Path
    Check ($shortcut.Arguments -like "*-FallbackPwsh `"$installingPwsh`"*") 'shortcut names the installing PowerShell 7 only as the fallback'
    $saved=Get-Content -Raw -LiteralPath (Join-Path $state 'consent.json') | ConvertFrom-Json
    Check ($saved.exclusive_diagnostics_owner -and $saved.whole_taskbar_capture_exclusion -and $saved.native_background_replacement) 'all three consents saved'
    Check ($saved.dll_sha256 -eq (Get-FileHash (Join-Path $build 'taskbar_runtime.dll')).Hash) 'consent is tied to the build'
    Check ((& $script -Action status @common)[1] -like '*build matches*') 'status after install'
    $dry=& $script -Action launch @common -DryRun
    Check ("$dry" -like 'would start: always_on.ps1*-Action start*-AllowNativeBackgroundReplacement True*-ExclusiveDiagnosticsOwner True*-FramesPerSecond 60*') 'launch would start the keeper with the saved consent'
    # Windows PowerShell hands the launch to PowerShell 7 and refuses every other action.
    $viaWindows=@('-NoProfile','-NonInteractive','-ExecutionPolicy','Bypass','-File',$script,'-StartupDirectory',$startup,'-StateDirectory',$state,'-ProgramsDirectory',$programs)
    $dry=@(& $windowsPowerShell @viaWindows -Action launch -DryRun 2>&1)
    Check ($LASTEXITCODE -eq 0 -and "$dry" -like 'would start: always_on.ps1*-Action start*-FramesPerSecond 60*') 'Windows PowerShell hands the launch to PowerShell 7'
    $refused=@(& $windowsPowerShell @viaWindows -Action status 2>&1)
    Check ($LASTEXITCODE -ne 0 -and "$refused" -like '*needs PowerShell 7*') 'Windows PowerShell refuses every action but launch'
    $savedPath=$env:Path; $savedProgramFiles=$env:ProgramFiles
    try {
        $env:Path=Join-Path $env:SystemRoot 'System32'; $env:ProgramFiles=Join-Path $root 'no-program-files'
        $fallback=@(& $windowsPowerShell @viaWindows -Action launch -DryRun -FallbackPwsh $installingPwsh 2>&1); $fallbackCode=$LASTEXITCODE
        & $windowsPowerShell @viaWindows -Action launch -DryRun -FallbackPwsh (Join-Path $root 'gone\pwsh.exe') 2>&1 | Out-Null
        $code=$LASTEXITCODE
    } finally { $env:Path=$savedPath; $env:ProgramFiles=$savedProgramFiles }
    Check ($fallbackCode -eq 0 -and "$fallback" -like 'would start: always_on.ps1*') 'with no PowerShell 7 on PATH the installing copy is the fallback'
    Check ($code -eq 1 -and (Get-Content -LiteralPath (Join-Path $state 'startup-log.txt') -Raw) -match 'launch refused: PowerShell 7 \(pwsh\.exe\) is not on PATH, at .* or at the install''s .*gone\\pwsh\.exe') 'without any PowerShell 7 the launch is refused and logged'

    # Start at sign-in off and on again (0.2.1, the tray panel's P4): the consent is kept.
    $given=$saved.given_utc
    Check ("$(& $script -Action disable @common)" -like 'startup: start at sign-in off*consent kept*') 'disable reports the shortcut removed and the consent kept'
    Check (!(Test-Path -LiteralPath $link) -and (Test-Path -LiteralPath (Join-Path $state 'consent.json'))) 'disable removes the shortcut only'
    Check ((& $script -Action status @common)[0] -like 'startup shortcut: absent*') 'status after disable'
    Check ("$(& $script -Action disable @common)" -like '*already off*') 'disable twice is harmless'
    Check ("$(& $script -Action enable @common)" -like 'startup: start at sign-in on*') 'enable reports success'
    $shortcut=(New-Object -ComObject WScript.Shell).CreateShortcut($link)
    Check ((Test-Path -LiteralPath $link) -and $shortcut.Arguments -like '*-Action launch*' -and $shortcut.Arguments -like '*-WindowStyle Hidden*') 'enable makes the same hidden launch shortcut'
    Check ((Get-Content -Raw -LiteralPath (Join-Path $state 'consent.json') | ConvertFrom-Json).given_utc -eq $given) 'enable keeps the consent as it was given'

    # A changed build needs consent again.
    Set-Content -LiteralPath (Join-Path $build 'taskbar_runtime.dll') 'dll v2'
    Check ((& $script -Action status @common)[1] -like '*changed or missing*') 'status notices a changed build'
    & $script -Action launch @common -DryRun | Out-Null
    Check ((Get-Content -LiteralPath (Join-Path $state 'startup-log.txt') -Raw) -match 'launch refused: the build .* changed') 'launch refuses a changed build'
    & $script -Action disable @common | Out-Null
    $threw=$false; try{ & $script -Action enable @common | Out-Null }catch{ $threw=$_.Exception.Message -like '*changed or is missing*' }
    Check ($threw -and !(Test-Path -LiteralPath $link)) 'enable refuses a changed build and makes no shortcut'
    Set-Content -LiteralPath (Join-Path $build 'taskbar_runtime.dll') 'dll v1'; & $script -Action enable @common | Out-Null
    Set-Content -LiteralPath (Join-Path $build 'taskbar_runtime.dll') 'dll v2'
    Check (Test-Path -LiteralPath $link) 'enable again once the build matches'

    # Invalid consent.
    Set-Content -LiteralPath (Join-Path $state 'consent.json') '{"schema":1,"exclusive_diagnostics_owner":false}'
    Check ((& $script -Action status @common)[1] -like 'consent: invalid*') 'status reports invalid consent'

    # Remove.
    $out=& $script -Action remove @common
    Check ("$out" -like 'startup: removed shortcut and consent*') 'remove reports what it removed'
    Check (!(Test-Path -LiteralPath $link) -and !(Test-Path -LiteralPath (Join-Path $state 'consent.json'))) 'remove deletes shortcut and consent'
    Check ("$(& $script -Action remove @common)" -like '*nothing (none present)*') 'remove twice is harmless'
    $threw=$false; try{ & $script -Action enable @common | Out-Null }catch{ $threw=$_.Exception.Message -like 'No saved consent*' }
    Check ($threw -and !(Test-Path -LiteralPath $link)) 'enable without consent is refused'
    # The tray panel (0.2.1, S7): in the consent with its hash, a Start menu entry, started by launch while it matches.
    Set-Content -LiteralPath (Join-Path $build 'taskbar_runtime.dll') 'dll v1'
    $panelDir=Join-Path $root 'panel'; New-Item -ItemType Directory -Path $panelDir | Out-Null
    $panelExe=Join-Path $panelDir 'lg_panel.exe'; Set-Content -LiteralPath $panelExe 'panel v1'
    $menu=Join-Path $programs 'Liquid Glass.lnk'
    foreach($bad in 'lg_panel.exe',(Join-Path $panelDir 'missing.exe')){
        $threw=$false; try{ & $script -Action install -RuntimeDirectory $build @common @consent -PanelPath $bad | Out-Null }catch{ $threw=$_.Exception.Message -like 'PanelPath must be*' }
        Check ($threw -and !(Test-Path -LiteralPath $menu)) "install refuses the panel path $bad"
    }
    $out=& $script -Action install -RuntimeDirectory $build -FramesPerSecond 60 @common @consent -PanelPath $panelExe
    Check ("$out" -like '*The tray panel starts with it at sign-in*') 'install with the panel says so'
    $saved=Get-Content -Raw -LiteralPath (Join-Path $state 'consent.json') | ConvertFrom-Json
    Check ($saved.panel_path -eq $panelExe -and $saved.panel_sha256 -eq (Get-FileHash $panelExe).Hash) 'the consent names the panel and its hash'
    $entry=(New-Object -ComObject WScript.Shell).CreateShortcut($menu)
    Check ((Test-Path -LiteralPath $menu) -and $entry.TargetPath -eq $panelExe) 'the Start menu entry runs the panel'
    Check (((& $script -Action status @common) -join "`n") -match 'panel: .*; matches; Start menu entry present') 'status: the panel matches'
    $dry=@(& $script -Action launch @common -DryRun)
    Check ($dry[0] -like 'would start: always_on.ps1*' -and $dry -contains "and before it the panel: $panelExe --sign-in") 'launch would start the panel, then the keeper'
    Set-Content -LiteralPath $panelExe 'panel v2'
    Check (((& $script -Action status @common) -join "`n") -match 'panel: .*changed or missing: not started at sign-in') 'status notices a changed panel'
    $dry=@(& $script -Action launch @common -DryRun)
    Check ($dry[0] -like 'would start: always_on.ps1*' -and $dry -contains 'panel: refused, it changed since consent was given') 'launch refuses a changed panel and still starts the glass'
    Set-Content -LiteralPath $panelExe 'panel v1'
    & $script -Action disable @common | Out-Null
    Check (Test-Path -LiteralPath $menu) 'start at sign-in off keeps the Start menu entry'
    & $script -Action enable @common | Out-Null
    $out=& $script -Action remove @common
    Check ("$out" -like '*Start menu entry*' -and !(Test-Path -LiteralPath $menu)) 'remove deletes the Start menu entry'
    & $script -Action install -RuntimeDirectory $build @common @consent | Out-Null
    Check (((& $script -Action status @common) -contains 'panel: not included') -and !(Test-Path -LiteralPath $menu)) 'an install without the panel makes no entry'
    & $script -Action remove @common | Out-Null
} finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
"PASS runtime_startup checks=$script:checks native_connections=0 real_startup_folder_touched=0"
