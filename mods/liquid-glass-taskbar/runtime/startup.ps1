# Always-on, stage 2 (docs/m2-quality-and-always-on-2026-11-17.md): start the keeper at sign-in.
# Run -Action install once with the three consent switches. That saves the consent,
# tied to the exact build files, and puts one shortcut in the user's Startup folder. At sign-in
# the shortcut runs -Action launch, which starts always_on.ps1 only if the consent still matches
# the build. -Action remove deletes both. No service, scheduled task or registry entry.
# 0.2.1 (2026-12-10, the tray panel's P4): -Action disable removes the shortcut and keeps the consent, so that -Action
# enable makes it again from that consent, with nothing new asked (the build must still match it).
# 0.2.1 (S7): -PanelPath <lg_panel.exe> puts the tray panel in the consent (its path and SHA-256) and makes a Start menu
# entry "Liquid Glass" for it. At sign-in launch starts the panel (lg_panel.exe --sign-in) before the keeper, only while
# its hash still matches: a changed panel is not run. remove deletes the Start menu entry too. A consent without the
# panel (0.2.0) launches as before.
[CmdletBinding()]
param(
    [ValidateSet('status','install','remove','launch','disable','enable')][string]$Action='status',
    [string]$RuntimeDirectory,
    [ValidateSet(30,60,120,144,240)][int]$FramesPerSecond=60,
    [string]$StartupDirectory=[Environment]::GetFolderPath('Startup'),
    # 0.2.1: the tray panel, and the Start menu folder its entry goes to (tests pass their own).
    [string]$PanelPath,
    [string]$ProgramsDirectory=[Environment]::GetFolderPath('Programs'),
    [string]$StateDirectory=(Join-Path $env:LOCALAPPDATA 'LiquidGlass/always-on'),
    # Seconds to wait at sign-in for the taskbar, and then for it to settle.
    [ValidateRange(10,600)][int]$TaskbarWaitSeconds=120,
    [ValidateRange(0,120)][int]$SettleSeconds=15,
    # launch only: print what would be started instead of starting it (tests).
    [switch]$DryRun,
    [switch]$ExclusiveDiagnosticsOwner,
    [switch]$AllowWholeTaskbarCaptureExclusion,
    [switch]$AllowNativeBackgroundReplacement,
    # Optional (M3): the shell glass for Start and Search, started after the keeper at sign-in
    # (mods/liquid-glass-start-menu/runtime/shell_glass.ps1), with its own consent switch, and
    # (M4 S7) with -AllowShellFlyouts also for Notification Center and Quick Settings.
    # (M5b S8) -AllowShellBanners and -AllowJumpLists independently add notification banners and
    # taskbar jump lists. Install saves these choices with the shell glass build for launch.
    [string]$ShellGlassDirectory,
    [switch]$AllowShellGlass,
    [switch]$AllowShellFlyouts,
    [switch]$AllowShellBanners,
    [switch]$AllowJumpLists,
    # Optional (M6): the DWM fake glass for File Explorer windows, attached at sign-in by a scheduled task
    # with highest privileges (mods/liquid-glass-dwm/adapter/dwm_startup.ps1; installing it asks for
    # administrator rights once). Its switch: style.ps1 surfaces dwm=on|off.
    [string]$DwmDirectory,
    [switch]$AllowDwmFakeGlass,
    # launch in Windows PowerShell only (2026-12-19): the PowerShell 7 that ran the install, tried last at sign-in.
    [string]$FallbackPwsh
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$StateDirectory=[IO.Path]::GetFullPath($StateDirectory)
$consentPath=Join-Path $StateDirectory 'consent.json'
$shortcutPath=Join-Path $StartupDirectory 'Liquid Glass Taskbar.lnk'
$menuPath=Join-Path $ProgramsDirectory 'Liquid Glass.lnk'
$logPath=Join-Path $StateDirectory 'startup-log.txt'
$keeper=Join-Path $PSScriptRoot 'always_on.ps1'
$shellGlass=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../liquid-glass-start-menu/runtime/shell_glass.ps1'))
$dwmStartup=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../liquid-glass-dwm/adapter/dwm_startup.ps1'))
# The sign-in shortcut runs Windows PowerShell, which is always at the same path, and this block finds PowerShell 7 at
# each sign-in (2026-12-19). The shortcut used to name the PowerShell 7 that ran the install, so an install run from a
# private copy (another app's bundled pwsh.exe) or from a folder named for one release tied every later sign-in to that
# copy. Everything below this block needs PowerShell 7, so Windows PowerShell only hands the launch over: to the first
# pwsh.exe on PATH, else the standard install's, else the one that ran the install (-FallbackPwsh, for a copy that is
# on no PATH), if it is still there.
$windowsPowerShell=Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
if($PSVersionTable.PSEdition -ne 'Core'){
    if($Action -ne 'launch'){ throw 'startup.ps1 needs PowerShell 7 (pwsh.exe); only the sign-in launch starts in Windows PowerShell' }
    $standard=Join-Path $env:ProgramFiles 'PowerShell\7\pwsh.exe'
    $pwsh=@(Get-Command pwsh.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1 | ForEach-Object Source)
    foreach($candidate in @($standard,$FallbackPwsh)){ if(!$pwsh -and $candidate -and (Test-Path -LiteralPath $candidate -PathType Leaf)){ $pwsh=@($candidate) } }
    if(!$pwsh){
        [IO.Directory]::CreateDirectory($StateDirectory) | Out-Null
        [IO.File]::AppendAllText($logPath,"$([DateTime]::UtcNow.ToString('o')) launch refused: PowerShell 7 (pwsh.exe) is not on PATH, at $standard or at the install's $(if($FallbackPwsh){$FallbackPwsh}else{'(none named)'})$([Environment]::NewLine)",(New-Object Text.UTF8Encoding $false))
        exit 1
    }
    # A quoted path that ends in \ would end its own quoting on the way to pwsh.
    $state=if($StateDirectory.Length -gt 3){ $StateDirectory.TrimEnd('\') } else { $StateDirectory }
    $forward=@('-NoProfile','-NonInteractive','-ExecutionPolicy','Bypass','-File',$PSCommandPath,'-Action','launch','-StateDirectory',$state)
    foreach($name in 'TaskbarWaitSeconds','SettleSeconds'){ if($PSBoundParameters.ContainsKey($name)){ $forward+=@("-$name",$PSBoundParameters[$name]) } }
    if($DryRun){ $forward+='-DryRun' }
    & $pwsh[0] @forward
    exit $LASTEXITCODE
}
# The DWM part's install and remove need administrator rights: run elevated (a UAC prompt) and wait.
function Invoke-LgDwmElevated([string[]]$arguments) {
    $all=@('-NoProfile','-ExecutionPolicy','Bypass','-File',"`"$dwmStartup`"")+$arguments
    $p=Start-Process (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -Verb RunAs -ArgumentList $all -Wait -PassThru -WindowStyle Hidden
    $p.ExitCode
}

function Write-LgStartupLog([string]$text) {
    [IO.Directory]::CreateDirectory($StateDirectory) | Out-Null
    if((Test-Path -LiteralPath $logPath) -and (Get-Item -LiteralPath $logPath).Length -gt 65536){[IO.File]::Move($logPath,"$logPath.old",$true)}
    [IO.File]::AppendAllText($logPath,"$([DateTime]::UtcNow.ToString('o')) $text$([Environment]::NewLine)",[Text.UTF8Encoding]::new($false))
}
# A VM test build that skips the Windows pins (build.ps1 -AdmissionProbe) is never installed or launched.
function Assert-LgNotProbe([string]$directory) {
    if($directory -and (Test-Path -LiteralPath (Join-Path $directory 'admission-probe.txt'))){throw "An admission-probe build (a VM test build that skips the Windows pins) is never installed: $directory"}
    # 0.3.1: nor one whose module inventory can be made unreadable on demand (build.ps1 -InventoryFaultTest).
    if($directory -and (Test-Path -LiteralPath (Join-Path $directory 'inventory-fault-test.txt'))){throw "An inventory-fault test build (a VM test build) is never installed: $directory"}
}
function Get-LgBuildIdentity([string]$directory) {
    Assert-LgNotProbe $directory
    $dll=Join-Path $directory 'taskbar_runtime.dll'; $hostExe=Join-Path $directory 'session_host.exe'
    if(!(Test-Path -LiteralPath $dll) -or !(Test-Path -LiteralPath $hostExe)){return $null}
    [ordered]@{dll_sha256=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash;host_sha256=(Get-FileHash -LiteralPath $hostExe -Algorithm SHA256).Hash}
}
function Get-LgShellIdentity([string]$directory) {
    Assert-LgNotProbe $directory
    $dll=Join-Path $directory 'shell_glass_tap.dll'; $hostExe=Join-Path $directory 'shell_glass_host.exe'
    if(!(Test-Path -LiteralPath $dll) -or !(Test-Path -LiteralPath $hostExe)){return $null}
    [ordered]@{tap_sha256=(Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash;host_sha256=(Get-FileHash -LiteralPath $hostExe -Algorithm SHA256).Hash}
}
function Get-LgPanelHash([string]$path) {
    if(!$path -or !(Test-Path -LiteralPath $path -PathType Leaf)){return $null}
    (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
}
# The consent's panel, if it names one and the file still matches: its path, else $null.
function Get-LgConsentPanel($consent) {
    if(!$consent -or !($consent.PSObject.Properties.Name -contains 'panel_path') -or !$consent.panel_path){return $null}
    if((Get-LgPanelHash $consent.panel_path) -ne $consent.panel_sha256){return $null}
    $consent.panel_path
}
# Read optional consent fields. Older installs do not have the new fields.
function Test-LgFlyoutConsent($consent) { [bool]($consent -and $consent.PSObject.Properties.Name -contains 'shell_flyouts' -and $consent.shell_flyouts) }
function Test-LgBannerConsent($consent) { [bool]($consent -and $consent.PSObject.Properties.Name -contains 'shell_banners' -and $consent.shell_banners) }
function Test-LgJumpListConsent($consent) { [bool]($consent -and $consent.PSObject.Properties.Name -contains 'shell_jumplists' -and $consent.shell_jumplists) }
# Saved shell glass consent that still matches its build, or $null.
function Test-LgShellConsent($consent) {
    if(!$consent -or !($consent.PSObject.Properties.Name -contains 'shell_glass') -or !$consent.shell_glass){return $false}
    $identity=Get-LgShellIdentity $consent.shell_glass_directory
    [bool]($identity -and $identity.tap_sha256 -eq $consent.shell_tap_sha256 -and $identity.host_sha256 -eq $consent.shell_host_sha256)
}
function Read-LgConsent {
    if(!(Test-Path -LiteralPath $consentPath)){return $null}
    if((Get-Item -LiteralPath $consentPath).Length -gt 8192){throw 'Saved consent exceeds size limit'}
    $value=Get-Content -Raw -LiteralPath $consentPath | ConvertFrom-Json
    if($value.schema -ne 1 -or !$value.exclusive_diagnostics_owner -or !$value.whole_taskbar_capture_exclusion -or !$value.native_background_replacement){throw 'Saved consent is not valid'}
    $value
}

if($Action -eq 'status'){
    $consent=$null; $problem=''
    try{$consent=Read-LgConsent}catch{$problem=$_.Exception.Message}
    $runs=''
    if(Test-Path -LiteralPath $shortcutPath){
        $target=(New-Object -ComObject WScript.Shell).CreateShortcut($shortcutPath).TargetPath
        if(!(Test-Path -LiteralPath $target -PathType Leaf)){ $runs="; it runs $target, which is missing: sign-in start will not run until startup.ps1 -Action enable makes it again" }
        elseif($target -ne $windowsPowerShell){ $runs="; made by an earlier version, it runs $target (startup.ps1 -Action enable makes it again)" }
    }
    "startup shortcut: $(if(Test-Path -LiteralPath $shortcutPath){'present'}else{'absent'}) ($shortcutPath)$runs"
    if($problem){"consent: invalid ($problem)"}
    elseif(!$consent){'consent: none saved'}
    else{
        $identity=Get-LgBuildIdentity $consent.runtime_directory
        $match=$identity -and $identity.dll_sha256 -eq $consent.dll_sha256 -and $identity.host_sha256 -eq $consent.host_sha256
        "consent: saved $($consent.given_utc) for $($consent.runtime_directory) at $($consent.frames_per_second) fps; build $(if($match){'matches'}else{'changed or missing: sign-in start will refuse'})"
        if($consent.PSObject.Properties.Name -contains 'shell_glass' -and $consent.shell_glass){
            "shell glass: $($consent.shell_glass_directory) for Start$(if(Test-LgFlyoutConsent $consent){', Search, Notification Center and Quick Settings'}else{' and Search'})$(if(Test-LgBannerConsent $consent){', notification banners'})$(if(Test-LgJumpListConsent $consent){', taskbar jump lists'}); build $(if(Test-LgShellConsent $consent){'matches'}else{'changed or missing: these stay native at sign-in'})"
        } else { 'shell glass: not included (Start and Search stay native)' }
        if($consent.PSObject.Properties.Name -contains 'panel_path' -and $consent.panel_path){
            "panel: $($consent.panel_path); $(if(Get-LgConsentPanel $consent){'matches'}else{'changed or missing: not started at sign-in'}); Start menu entry $(if(Test-Path -LiteralPath $menuPath){'present'}else{'absent'})"
        } else { 'panel: not included' }
    }
    'DWM fake glass:'; & $dwmStartup -Action status | ForEach-Object { "  $_" }
    return
}
# One lock for launch's starts and remove's deletions (2026-12-18). A sign-in launch reads the consent, then waits for the
# taskbar and settles (15 s) before it starts the keeper; a removal in that wait took the consent away, its stop found
# nothing running, and the launch then started the keeper and the shell glass with no consent, until sign-out (seen on a
# 24H2 VM whose own sign-in ran the shortcut the panel's setup had just made). Launch now checks, under this lock, that
# the consent is still the one it read just before each start, and remove deletes it under the same lock.
function Invoke-LgStartupLocked([scriptblock]$Body,[int]$Seconds=60,[switch]$AnywayAfter) {
    $lock=[Threading.Mutex]::new($false,'Local\LiquidGlass.Startup'); $held=$false
    try {
        try { $held=$lock.WaitOne([TimeSpan]::FromSeconds($Seconds)) } catch [Threading.AbandonedMutexException] { $held=$true }
        if(!$held){
            if(!$AnywayAfter){ throw "another Liquid Glass start or removal held the lock for $Seconds s" }
            Write-LgStartupLog "lock not taken in $Seconds s: going on without it"
        }
        & $Body
    } finally { if($held){ $lock.ReleaseMutex() }; $lock.Dispose() }
}
# The consent file's text, exactly, or $null (launch compares it before each start).
function Get-LgConsentText { if(Test-Path -LiteralPath $consentPath){ [IO.File]::ReadAllText($consentPath) } else { $null } }
function Remove-LgStartup {
    $removed=@()
    try {
        $status=& $dwmStartup -Action status | Select-Object -First 1
        if($status -ne 'task: not installed'){
            $code=Invoke-LgDwmElevated @('-Action','remove')
            if($code -ne 0){throw "DWM removal failed (exit $code)"}
            $removed+='DWM fake glass task'
        }
    } catch {
        $message="startup: partial removal: $($_.Exception.Message); shortcut and consent retained"
        try { Write-LgStartupLog $message } finally { throw $message }
    }
    $removed+=@(Invoke-LgStartupLocked -Seconds 120 -AnywayAfter {
        if(Test-Path -LiteralPath $shortcutPath){Remove-Item -LiteralPath $shortcutPath; 'shortcut'}
        if(Test-Path -LiteralPath $menuPath){Remove-Item -LiteralPath $menuPath; 'Start menu entry'}
        if(Test-Path -LiteralPath $consentPath){Remove-Item -LiteralPath $consentPath; 'consent'}
    } | Where-Object { $_ })
    Write-LgStartupLog "removed: $(if($removed){$removed -join ', '}else{'nothing'})"
    "startup: removed $(if($removed){$removed -join ' and '}else{'nothing (none present)'}). A keeper that is running now keeps running; stop it with always_on.ps1 -Action stop."
}
if($Action -eq 'remove'){
    try { Remove-LgStartup } catch { Write-Warning $_.Exception.Message; exit 1 }
    return
}
# The Startup folder's shortcut, which runs -Action launch at sign-in (install and enable).
function New-LgStartupShortcut {
    $shell=New-Object -ComObject WScript.Shell
    $link=$shell.CreateShortcut($shortcutPath)
    # Windows PowerShell, with the PowerShell 7 running now only as the last fallback (see the block at the top).
    $link.TargetPath=$windowsPowerShell
    $link.Arguments="-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$PSCommandPath`" -Action launch -StateDirectory `"$StateDirectory`" -FallbackPwsh `"$((Get-Process -Id $PID).Path)`""
    $link.WorkingDirectory=$PSScriptRoot; $link.WindowStyle=7; $link.Description='Liquid Glass Taskbar: start the always-on keeper at sign-in'
    $link.Save()
}
# The Start menu entry for the tray panel (P2), so a panel that was quit can be opened again.
function New-LgMenuShortcut([string]$panel) {
    [IO.Directory]::CreateDirectory($ProgramsDirectory) | Out-Null
    $shell=New-Object -ComObject WScript.Shell
    $link=$shell.CreateShortcut($menuPath)
    $link.TargetPath=$panel; $link.Arguments=''; $link.WorkingDirectory=(Split-Path -Parent $panel)
    $link.Description='Liquid Glass: the tray panel'; $link.IconLocation="$panel,0"
    $link.Save()
}
if($Action -eq 'disable'){
    if(Test-Path -LiteralPath $shortcutPath){
        Remove-Item -LiteralPath $shortcutPath; Write-LgStartupLog 'disabled: shortcut removed, consent kept'
        'startup: start at sign-in off (the shortcut removed, the consent kept). Turn it on again with: startup.ps1 -Action enable'
    } else { 'startup: start at sign-in is already off (no shortcut)' }
    return
}
if($Action -eq 'enable'){
    $consent=Read-LgConsent
    if(!$consent){throw 'No saved consent: run -Action install first'}
    $identity=Get-LgBuildIdentity $consent.runtime_directory
    if(!$identity -or $identity.dll_sha256 -ne $consent.dll_sha256 -or $identity.host_sha256 -ne $consent.host_sha256){
        throw "The build in $($consent.runtime_directory) changed or is missing since consent was given; run install again"
    }
    if(!(Test-Path -LiteralPath $StartupDirectory)){throw "Startup folder not found: $StartupDirectory"}
    New-LgStartupShortcut
    Write-LgStartupLog "enabled for $($consent.runtime_directory)"
    "startup: start at sign-in on, with the saved consent for $($consent.runtime_directory)."
    return
}
if($Action -eq 'install'){
    if(!$ExclusiveDiagnosticsOwner -or !$AllowWholeTaskbarCaptureExclusion -or !$AllowNativeBackgroundReplacement){
        throw 'Start at sign-in saves your consent, so it needs the same three switches as a session: -ExclusiveDiagnosticsOwner -AllowWholeTaskbarCaptureExclusion -AllowNativeBackgroundReplacement'
    }
    if(!$RuntimeDirectory -or ![IO.Path]::IsPathFullyQualified($RuntimeDirectory) -or $RuntimeDirectory.Contains('"')){throw 'RuntimeDirectory must be an absolute build directory'}
    $identity=Get-LgBuildIdentity $RuntimeDirectory
    if(!$identity){throw 'Build the runtime before installing it'}
    if(!(Test-Path -LiteralPath $StartupDirectory)){throw "Startup folder not found: $StartupDirectory"}
    [IO.Directory]::CreateDirectory($StateDirectory) | Out-Null
    $consent=[ordered]@{schema=1;given_utc=[DateTime]::UtcNow.ToString('o');runtime_directory=[IO.Path]::GetFullPath($RuntimeDirectory);
        dll_sha256=$identity.dll_sha256;host_sha256=$identity.host_sha256;frames_per_second=$FramesPerSecond;
        exclusive_diagnostics_owner=$true;whole_taskbar_capture_exclusion=$true;native_background_replacement=$true}
    if($AllowShellFlyouts -and !$ShellGlassDirectory){throw 'AllowShellFlyouts needs the shell glass: -ShellGlassDirectory <build> -AllowShellGlass'}
    if($AllowShellBanners -and !$ShellGlassDirectory){throw 'AllowShellBanners needs the shell glass: -ShellGlassDirectory <build> -AllowShellGlass'}
    if($AllowJumpLists -and !$ShellGlassDirectory){throw 'AllowJumpLists needs the shell glass: -ShellGlassDirectory <build> -AllowShellGlass'}
    if($ShellGlassDirectory){
        if(!$AllowShellGlass){throw 'The shell glass needs its consent switch: -AllowShellGlass (diagnostics connections to Start and Search, their windows excluded from capture, their native acrylic hidden under the glass)'}
        if(![IO.Path]::IsPathFullyQualified($ShellGlassDirectory) -or $ShellGlassDirectory.Contains('"')){throw 'ShellGlassDirectory must be an absolute build directory'}
        $shell=Get-LgShellIdentity $ShellGlassDirectory
        if(!$shell){throw 'Build the shell glass before installing it (mods/liquid-glass-start-menu/runtime/build.ps1)'}
        $consent.shell_glass=$true; $consent.shell_glass_directory=[IO.Path]::GetFullPath($ShellGlassDirectory)
        $consent.shell_tap_sha256=$shell.tap_sha256; $consent.shell_host_sha256=$shell.host_sha256
        # Diagnostics connections to ShellExperienceHost, these windows excluded from capture,
        # their native acrylic hidden under the glass.
        $consent.shell_flyouts=[bool]$AllowShellFlyouts
        $consent.shell_banners=[bool]$AllowShellBanners
        $consent.shell_jumplists=[bool]$AllowJumpLists
    }
    if($PanelPath){
        if(![IO.Path]::IsPathFullyQualified($PanelPath) -or $PanelPath.Contains('"') -or !(Test-Path -LiteralPath $PanelPath -PathType Leaf)){throw 'PanelPath must be the absolute path of lg_panel.exe'}
        $consent.panel_path=[IO.Path]::GetFullPath($PanelPath); $consent.panel_sha256=Get-LgPanelHash $PanelPath
    }
    if($DwmDirectory -and !$AllowDwmFakeGlass){throw 'The DWM fake glass needs its consent switch: -AllowDwmFakeGlass (an adapter loaded into DWM at each sign-in, and after DWM restarts, by a task with highest privileges)'}
    if($AllowDwmFakeGlass){
        if(!$DwmDirectory -or ![IO.Path]::IsPathFullyQualified($DwmDirectory) -or $DwmDirectory.Contains('"')){throw 'DwmDirectory must be an absolute adapter build directory'}
        if(!(Test-Path -LiteralPath (Join-Path $DwmDirectory 'lg_dwm_adapter.dll'))){throw 'Build the DWM adapter before installing it (mods/liquid-glass-dwm/adapter/build.ps1)'}
        $code=Invoke-LgDwmElevated @('-Action','install','-Directory',"`"$([IO.Path]::GetFullPath($DwmDirectory))`"")
        if($code -ne 0){throw "The DWM fake glass install failed (exit $code); see $(Join-Path $env:ProgramData 'LiquidGlass\dwm\startup-log.txt')"}
        $consent.dwm_fake_glass=$true; $consent.dwm_directory=[IO.Path]::GetFullPath($DwmDirectory)
    }
    $temporary=$consentPath+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
    [IO.File]::WriteAllText($temporary,($consent | ConvertTo-Json),[Text.UTF8Encoding]::new($false)); [IO.File]::Move($temporary,$consentPath,$true)
    New-LgStartupShortcut
    if($PanelPath){ New-LgMenuShortcut $consent.panel_path }
    Write-LgStartupLog "installed for $($consent.runtime_directory)$(if($PanelPath){" with the panel $($consent.panel_path)"})"
    "startup: installed. At the next sign-in the keeper starts with build $($consent.runtime_directory) at $FramesPerSecond fps."
    if($ShellGlassDirectory){"Then the shell glass for Start$(if($AllowShellFlyouts){', Search, Notification Center and Quick Settings'}else{' and Search'})$(if($AllowShellBanners){', notification banners'})$(if($AllowJumpLists){', taskbar jump lists'}) starts with build $($consent.shell_glass_directory)."}
    if($PanelPath){"The tray panel starts with it at sign-in, and the Start menu has an entry for it: $($consent.panel_path)."}
    if($AllowDwmFakeGlass){"The DWM fake glass is attached at each sign-in, and after DWM restarts, from a copy of $($consent.dwm_directory) (switch: style.ps1 surfaces dwm=on|off)."}
    "Saved consent: $consentPath. Undo with: startup.ps1 -Action remove"
    return
}

# ---- launch (from the Startup shortcut)
try {
    $consentText=Get-LgConsentText
    $consent=Read-LgConsent
    if(!$consent){Write-LgStartupLog 'launch refused: no saved consent'; return}
    $identity=Get-LgBuildIdentity $consent.runtime_directory
    if(!$identity -or $identity.dll_sha256 -ne $consent.dll_sha256 -or $identity.host_sha256 -ne $consent.host_sha256){
        Write-LgStartupLog "launch refused: the build in $($consent.runtime_directory) changed or is missing since consent was given; run install again"
        return
    }
    $arguments=@{Action='start';RuntimeDirectory=$consent.runtime_directory;FramesPerSecond=[int]$consent.frames_per_second;StateDirectory=$StateDirectory;
        ExclusiveDiagnosticsOwner=$true;AllowWholeTaskbarCaptureExclusion=$true;AllowNativeBackgroundReplacement=$true}
    $withShell=Test-LgShellConsent $consent
    $namesPanel=$consent.PSObject.Properties.Name -contains 'panel_path' -and $consent.panel_path
    $panel=Get-LgConsentPanel $consent
    if($DryRun){
        "would start: always_on.ps1 $(($arguments.GetEnumerator() | Sort-Object Name | ForEach-Object { "-$($_.Name) $($_.Value)" }) -join ' ')"
        if($panel){"and before it the panel: $panel --sign-in"} elseif($namesPanel){'panel: refused, it changed since consent was given'}
        if($withShell){"then: shell_glass.ps1 -Action start -Directory $($consent.shell_glass_directory) -StateDirectory $StateDirectory -AllowShellGlass$(if(Test-LgFlyoutConsent $consent){' -AllowShellFlyouts'})$(if(Test-LgBannerConsent $consent){' -AllowShellBanners'})$(if(Test-LgJumpListConsent $consent){' -AllowJumpLists'})"}
        elseif($consent.PSObject.Properties.Name -contains 'shell_glass' -and $consent.shell_glass){'shell glass: refused, its build changed since consent was given'}
        return
    }
    Write-LgStartupLog "launch: PowerShell $($PSVersionTable.PSVersion) at $((Get-Process -Id $PID).Path)"
    # Sign-in: wait for the taskbar, then let it settle before the admission audit runs.
    $deadline=[DateTime]::UtcNow.AddSeconds($TaskbarWaitSeconds)
    Add-Type -Namespace LgStartup -Name Native -MemberDefinition '[DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c,string n);'
    while([LgStartup.Native]::FindWindow('Shell_TrayWnd',$null) -eq [IntPtr]::Zero){
        if([DateTime]::UtcNow -ge $deadline){Write-LgStartupLog "launch refused: no taskbar after $TaskbarWaitSeconds s"; return}
        Start-Sleep -Seconds 2
    }
    # The panel first, so its icon shows the glass starting (a second panel exits by itself).
    if($panel){
        try { Start-Process -FilePath $panel -ArgumentList '--sign-in' -WorkingDirectory (Split-Path -Parent $panel) | Out-Null; Write-LgStartupLog "panel started: $panel" }
        catch { Write-LgStartupLog "panel not started: $($_.Exception.Message)" }
    } elseif($namesPanel){ Write-LgStartupLog "panel refused: $($consent.panel_path) changed or is missing since consent was given; run install again" }
    Start-Sleep -Seconds $SettleSeconds
    $started=Invoke-LgStartupLocked {
        if((Get-LgConsentText) -ne $consentText){ Write-LgStartupLog 'launch stopped: the consent was removed or changed while it waited'; return $false }
        $output=& $keeper @arguments 2>&1
        Write-LgStartupLog "launch: $($output -join ' ')"
        $true
    }
    if(!$started){ return }
    if($consent.PSObject.Properties.Name -contains 'shell_glass' -and $consent.shell_glass){
        if(!$withShell){ Write-LgStartupLog 'shell glass refused: its build changed or is missing since consent was given; run install again' }
        else {
            # The supervisor follows the keeper: wait until the keeper has written its state.
            for($i=0;$i -lt 30 -and !(Test-Path -LiteralPath (Join-Path $StateDirectory 'state.json'));++$i){ Start-Sleep -Seconds 1 }
            Start-Sleep -Seconds 3
            Invoke-LgStartupLocked {
                if((Get-LgConsentText) -ne $consentText){ Write-LgStartupLog 'shell glass not started: the consent was removed or changed while launch waited'; return }
                $shellOutput=& $shellGlass -Action start -Directory $consent.shell_glass_directory -StateDirectory $StateDirectory -AllowShellGlass -AllowShellFlyouts:(Test-LgFlyoutConsent $consent) -AllowShellBanners:(Test-LgBannerConsent $consent) -AllowJumpLists:(Test-LgJumpListConsent $consent) 2>&1
                Write-LgStartupLog "shell glass: $($shellOutput -join ' ')"
            }
        }
    }
} catch { Write-LgStartupLog "launch failed: $($_.Exception.Message)" }
